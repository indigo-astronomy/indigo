# Design: AO calibration and guiding in the Guider Agent

Ticket 4cd4ad04-48e6-4bcf-9e62-1eb4a16e3aeb. Line numbers refer to master at db2229084.

All AO behaviour is new code in `indigo_drivers/agent_guider/indigo_agent_guider.c`. `pulse_guide()` (1291-1319), `calibrate()` (1601-1870) and `guide()` (1909-2375) are not edited at all. `guide_ao()` carries its own copies of the `guide()` logic it needs (section 5.5); by owner decision, this duplication is deliberate. The only other driver touched is `ao_sx`, which gets a one-line change to the step it advertises (owner decision 2). Nothing under `indigo_libs/` changes, and the CCD simulator does not change either.

## 1. What the agent assumes of an AO driver

Contract as implemented by `ccd_simulator` (`indigo_ccd_simulator.c` 2492-2527) and `ao_sx` (`indigo_ao_sx.driver` 100-148), on top of the base class (`indigo_ao_driver.c` 44-64):

- `AO_GUIDE_RA` (WEST, EAST) and `AO_GUIDE_DEC` (NORTH, SOUTH) are relative moves in device units. One request goes BUSY and then OK when it has been carried out, or ALERT when the device hit a limit or failed. The agent only reads the final state. It does not assume that an ALERT move did nothing: the simulator moves part of the way and stops at ±100 (2497-2499).
- The framework silently clamps a value above the item `max` (`indigo_bus.c` 2213-2215), so the agent never sends more than `max` in one request (simulator 100, SX 50). Larger moves are split into several requests.
- The item `step` gives the command quantum. `step > 0` means whole multiples of `step`; `step == 0` means fractional values are carried out. SX truncates to whole steps but advertises the base class step of 0, so this ticket makes it advertise `step = 1` (owner decision 2). The simulator keeps step 0 and fractional moves.
- `AO_RESET.CENTER` returns the mechanism to a repeatable centre. OK confirms it.
- The device reports no absolute position. The agent works out the position from the moves the device confirmed, counted from the last confirmed centre.
- The AO is fixed relative to the guide camera, so the AO calibration does not depend on the side of the pier: `AO_ANGLE` is never flipped. Mount bumps still use `get_rotation_angle()` and `get_dec_speed()` (587-605), which do take the pier side into account.

## 2. Modes and process sequencing

```c
#define OUTPUT_GUIDER 1
#define OUTPUT_AO     2
#define OUTPUT_BOTH   3
static int selected_outputs(indigo_device *device) // (INDIGO_FILTER_GUIDER_SELECTED ? 1 : 0) | (INDIGO_FILTER_AO_SELECTED ? 2 : 0)
```

The process function reads the mode once, when the process starts, and stores it in `DEVICE_PRIVATE_DATA->outputs`. It resets the field to 0 when the process ends. Changing a device selection is already refused while a process runs (`indigo_filter.c` 628).

| Process | Guider only | AO only | Guider and AO |
| --- | --- | --- | --- |
| `calibrate_process` | `reset_ao_stats()` → `calibrate()` | `calibrate_ao(d, true)` | `calibrate_ao(d, false)` → `abort_before_next_phase(d, true)` → `calibrate()` |
| `calibrate_and_guide_process` | `reset_ao_stats()` → existing code (2385-2390) | `calibrate_ao(d, false)` → `abort_before_next_phase(d, false)` → BUSY with the GUIDING item → `guide_ao()` | `calibrate_ao(d, false)` → abort check → `calibrate()` → on success BUSY with the GUIDING item (the existing pattern) → `guide_ao()` |
| `guide_process` | `reset_ao_stats()` → `guide()` | `guide_ao()` | `guide_ao()` |

- **AO statistics in guider-only mode.** The process function resets them, which avoids editing `calibrate()` and `guide()`. Both functions publish AGENT_GUIDER_STATS right after their own reset (1608, 1925), so the zeroed AO items go out with that update. The AO paths reset them themselves: `calibrate_ao()` and `guide_ao()` call `reset_ao_stats()` next to their own statistics reset, and in Guider and AO mode `calibrate()` runs after `calibrate_ao()` has already reset them.

- `calibrate_ao(device, last_phase)`. When it succeeds and `last_phase` is false, it leaves `AGENT_START_PROCESS` BUSY with its items unchanged and does not publish it, so the process stays BUSY between `calibrate_ao` and the next phase. In every other outcome it ends the process the way `calibrate()` does (1856-1869).
- `abort_before_next_phase(device, calibration_follows)` does nothing unless `AGENT_ABORT_PROCESS` is BUSY. If it is, it sets the abort property back to OK, clears the start items and ends the process: ALERT with "Calibration aborted" before a calibration, OK with "Guiding aborted" before guiding. It returns true in that case. Guiding starts only after every requested calibration succeeded.
- The exception is `calibrate()` followed by guiding in the Guider and AO mode. `calibrate()` publishes OK with its items cleared at its end (1865-1866), and the process then goes BUSY again, exactly as in guider-only calibrate-and-guide today. The owner accepted that brief OK so that `calibrate()` stays unedited (owner decision 1).

## 3. Properties (`agent_device_attach`, 2620 and 2711)

`FILTER_AO_LIST_PROPERTY->hidden = false;` goes next to the guider list (2534).

`AGENT_GUIDER_SETTINGS` grows from 43 to 53 items, appended so that the existing indexes stay where they are. The property is saved whole by `save_config()` (386), so the new items are saved too. Factory reset restores the defaults (2437).

| # | Item | Label | min | max | step | default |
| --- | --- | --- | --- | --- | --- | --- |
| 43 | AO_ANGLE | AO angle (°) | -180 | 180 | 0.1 | 0 |
| 44 | AO_SCALE_RA | AO RA scale (px/unit) | -100 | 100 | 0.001 | 0 |
| 45 | AO_SCALE_DEC | AO Dec scale (px/unit) | -100 | 100 | 0.001 | 0 |
| 46 | AO_TRAVEL_NORTH | AO travel north (units) | 0 | 10000 | 1 | 0 |
| 47 | AO_TRAVEL_SOUTH | AO travel south (units) | 0 | 10000 | 1 | 0 |
| 48 | AO_TRAVEL_EAST | AO travel east (units) | 0 | 10000 | 1 | 0 |
| 49 | AO_TRAVEL_WEST | AO travel west (units) | 0 | 10000 | 1 | 0 |
| 50 | AO_AGGRESSIVITY | AO aggressiveness (%) | 0 | 150 | 5 | 80 |
| 51 | AO_MIN_ERROR | AO min error (px) | 0 | 5 | 0.05 | 0.1 |
| 52 | AO_BUMP_THRESHOLD | AO bump threshold (% of travel) | 5 | 95 | 5 | 50 |

`AGENT_GUIDER_STATS` (read-only) grows from 31 to 37 items: 31 AO_CORR_RA "AO correction RA (units)", 32 AO_CORR_DEC, 33 AO_OFFSET_RA "AO offset RA (units)", 34 AO_OFFSET_DEC (all four -10000..10000), 35 AO_TRAVEL_RA "AO travel used RA (%)", 36 AO_TRAVEL_DEC (both 0..100).

- **Signs.** Positive means WEST or NORTH, as for CORR_RA (+ = WEST pulse) and CORR_DEC (+ = NORTH pulse) in `pulse_guide()` (1295, 1301).
- **AO_TRAVEL_RA.** Defined as `100 * |AO_OFFSET_RA| / (AO_OFFSET_RA >= 0 ? AO_TRAVEL_WEST : AO_TRAVEL_EAST)`. AO_TRAVEL_DEC is the same with north and south.
- **What AO_SCALE_RA and AO_SCALE_DEC mean.** AO_ANGLE is measured on the RA axis, so AO_SCALE_RA is always positive after a calibration. The sign of AO_SCALE_DEC records mirroring, exactly as the sign of SPEED_DEC does in `calibrate()` (1768-1772). 0 means not calibrated.
- **Name macros.** The new item name macros, for example `#define AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM_NAME "AO_ANGLE"` and `#define AGENT_GUIDER_STATS_AO_CORR_RA_ITEM_NAME "AO_CORR_RA"`, are defined in `indigo_agent_guider.c` next to the item macros at 132-234, not in `indigo_names.h` (owner decision 3).
- **`reset_ao_stats(device)`.** It sets the six AO statistics to 0 and is called wherever the existing statistics are reset:
  - inside `preview_1_process()` and `preview_process()`, one added line after their reset statement (1325, 1353);
  - inside `calibrate_ao()` and `guide_ao()`;
  - in the process functions before `calibrate()` and `guide()` (section 2).

  `calibrate()` and `guide()` themselves are not edited.

`indigo_docs/PROPERTIES.md` changes in the "Guider agent" table (600-629):
- a `FILTER_AO_LIST` row: "Exposes the common AO selector. Selecting an AO device enables AO calibration and guiding; with a guider also selected the mount takes over the AO displacement";
- the new items appended to the AGENT_GUIDER_SETTINGS and AGENT_GUIDER_STATS rows;
- one paragraph on the three modes, the units and signs above, the rule that the RA and Dec correction modes apply only in guider-only mode, and the rejection of dithering in AO-only mode.

The source note stays as it is.

`DRIVER_VERSION` goes from 0x03000037 to 0x03000038, because the agent gains new behaviour.

## 4. State added to `guider_agent_private_data` (289-361)

```c
int outputs;                                        // selected_outputs() of the running process, 0 when idle
indigo_property_state ao_ra_state, ao_dec_state, ao_reset_state; // snooped like guide_ra_state
double ao_max_ra, ao_max_dec;                       // item max of AO_GUIDE_RA/DEC (largest single request)
double ao_quantum_ra, ao_quantum_dec;               // item step, 0 = fractional
bool ao_position_known;                             // false until a confirmed centre; false after an unconfirmed move
double ao_offset_ra, ao_offset_dec;                 // confirmed displacement from centre (units)
double ao_remainder_ra, ao_remainder_dec;           // whole-step remainder carried between cycles
bool ao_travel_exhausted;                           // AO-only report given for the current episode
bool bump_active, bump_ra, bump_dec, bumping;       // bump in flight / axes sent / hysteresis state
double bump_deadline;                               // indigo_monotonic_time() limit of the active bump
double bump_next_frame;                             // first AGENT_GUIDER_STATS_FRAME value a new bump may use
double ao_selection[2 * INDIGO_MAX_MULTISTAR_COUNT];// selection X/Y saved at the AO reference frame
```

`snoop_changes()` (2454-2517) gains four branches, after the guider ones:
- **FILTER_AO_LIST.** If `!INDIGO_FILTER_AO_SELECTED`, the three AO states become IDLE and `ao_position_known` becomes false. This also covers an AO that disconnects, because the filter's `fail_selection()` (`indigo_filter.c` 469-487) publishes the list with NONE selected.
- **AO_GUIDE_RA and AO_GUIDE_DEC.** The branch stores the state and reads `max` and `step` from the WEST and NORTH items of the proxied property.
- **AO_RESET.** The branch stores the state.

The filter publishes the AO properties under their own names (`indigo_filter.c` 977), so the agent sends them exactly as it sends `GUIDER_GUIDE_RA` today: `indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, AO_GUIDE_RA_PROPERTY_NAME, ...)`.

## 5. New functions

### 5.1 AO primitives

```c
typedef enum { AO_OK, AO_LIMIT, AO_FAILED } ao_result;
static ao_result ao_command(indigo_device *device, bool ra, double units);
static ao_result ao_move(indigo_device *device, bool ra, double units, double *confirmed);
static bool ao_center(indigo_device *device);
static void ao_request_center(indigo_device *device);
static double ao_quantize(double units, double quantum, double *remainder);
static void ao_image_offset(indigo_device *device, double ra_units, double dec_units, double *x, double *y);
static void ao_axes(indigo_device *device, double *ra_x, double *ra_y, double *dec_x, double *dec_y);
static bool ao_calibrated(indigo_device *device);
```

- **`ao_command`** sends one request of at most `ao_max_*` units.
  1. Return AO_FAILED if `!INDIGO_FILTER_AO_SELECTED`.
  2. Wait up to `AO_MOVE_TIMEOUT` (5 s) for the axis state to leave BUSY.
  3. Set the local state to BUSY, then send `{WEST: u > 0 ? u : 0, EAST: u < 0 ? -u : 0}`, or NORTH/SOUTH for Dec.
  4. Poll every 1 ms, for at most `AO_MOVE_TIMEOUT`, until the state is no longer BUSY.
  5. OK gives AO_OK and ALERT gives AO_LIMIT. A timeout or IDLE gives AO_FAILED.

  Setting BUSY before the request goes out makes sure that an earlier final state is never taken for this request's result. The wait is not interrupted by an abort: it is bounded, and finishing it keeps the position known. Callers check for an abort before each command.
- **`ao_move`** splits `units` into requests of at most `max`; for a whole-step device that is `q * floor(max / q)`. It adds every AO_OK chunk to `*confirmed` and stops at the first result that is not OK.
- **`ao_center`**
  1. Wait up to `AO_MOVE_TIMEOUT` for both guide states to leave BUSY. If they do not, continue anyway: a centre replaces any outstanding move.
  2. Set `ao_reset_state` to BUSY and send `AO_RESET.CENTER = true`.
  3. Wait up to `AO_CENTER_TIMEOUT` (20 s; SX reads the reply to `K` with a 15 s timeout, `ao_sx.driver` 44). This wait is not abortable either.
  4. On OK: `ao_position_known = true` and the offsets and remainders are set to 0. Return true.
  5. On anything else: `ao_position_known = false`. Return false.
- **`ao_request_center`** sends the centre request without waiting and sets `ao_position_known = false`. Calibration exits that did not succeed use it.
- **`ao_quantize`** works with `c = units + *remainder` and a quantum `q`:
  - `q > 0`: it returns `q * round(c / q)` and leaves `*remainder = c - sent`;
  - `q == 0`: it returns `round(1000 * c) / 1000` and sets `*remainder = 0`.
- **`ao_axes`** computes the unit vectors in image coordinates (x to the right, y down) from `θ = AO_ANGLE`, using the same angle convention as ANGLE (`atan2(-dy, dx)`, 1693):
  - RA axis: `u_ra = (cos θ, -sin θ)`;
  - Dec axis: `u_dec = (-sin θ, -cos θ)`, which is θ + 90° in the y-up frame.
- **`ao_image_offset`** returns `D = ra·AO_SCALE_RA·u_ra + dec·AO_SCALE_DEC·u_dec` in px.
- **`ao_calibrated`** returns `AO_SCALE_RA != 0 && AO_SCALE_DEC != 0 && all four AO_TRAVEL_* > 0`.

### 5.2 Calibration: `static bool calibrate_ao(indigo_device *device, bool last_phase)`

**Constants**

| Name | Value | Meaning |
| --- | --- | --- |
| AO_TRAVEL_STEP_FRACTION | 0.02 | Travel search step as a fraction of the item max (simulator: 2 units, SX: 1 unit), rounded to the quantum and never below it. |
| AO_TRAVEL_MAX_MOVES | 1000 | Most search moves per direction. |
| AO_LIMIT_CONFIRMATIONS | 2 | Consecutive ALERT moves that establish a limit. |
| AO_TRAVEL_RETRIES | 2 | Repeats of a suspect direction. |
| AO_TRAVEL_ASYMMETRY | 0.2 | Opposite directions are suspect when they differ by more than this fraction of the larger, plus one step. |
| AO_TRAVEL_REPEATABILITY | 0.05 | A repeat agrees when it is within one step plus this fraction of the first measurement. |
| AO_SAFE_RANGE_FRACTION | 0.5 | Safe range as a fraction of the travel measured in that direction. |
| AO_LINEARITY_ABS | 0.5 px | Linearity tolerance, fixed part. |
| AO_LINEARITY_REL | 0.1 | Linearity tolerance, part of the displacement at the 3/3 point. |
| AO_AGREEMENT_REL | 0.2 | Allowed difference between the per-unit responses of opposite directions. |
| AO_MIN_CALIBRATION_MOVE | 1.0 px | Smallest displacement allowed at the 3/3 point. |

The function is a phase loop, like `calibrate()`. It runs `while (phase != DONE && phase != FAILED)` instead of watching `AGENT_START_PROCESS`, so that it can end without publishing.

**Prologue** (as in `calibrate()` 1604-1624):
- `silence_warnings = false`;
- the statistics reset statement of 1606, then `reset_ao_stats()`, and the dithering offsets reset;
- the message "AO calibration started";
- `allow_abort_by_mount_agent(true)`;
- the log, opened with `open_log()` and `write_log_header(device, "AO Calibration")` when logging is enabled;
- the upload mode and image format, saved as at 1617-1618;
- `check_selection()` unless Donuts is selected;
- `first_frame = true`;
- AO_ANGLE, AO_SCALE_* and AO_TRAVEL_* set to 0 and AGENT_GUIDER_SETTINGS updated. `calibrate()` clears ANGLE and SPEED_* at 1632 in the same way, so a failed or aborted AO calibration leaves the agent not calibrated, unsaved, just like a failed or aborted guider calibration.

**Phase INITIALIZING** has two steps.

*(a) Travel measurement*, only if it has not been done in this call. Directions are measured in the order W, E, N, S:

```
measure direction d (axis, sign):
  for attempt = 0 .. AO_TRAVEL_RETRIES:
    if abort: FAILED
    if !ao_center(): FAILED "AO centre failed"
    ok = 0, alerts = 0, suspect = false
    for move = 0 .. AO_TRAVEL_MAX_MOVES-1:
      if abort: FAILED
      r = ao_command(axis, sign * step)
      if r == AO_OK:     if alerts > 0 { suspect = true }  alerts = 0;  ok++
      if r == AO_LIMIT:  alerts++;  if alerts >= AO_LIMIT_CONFIRMATIONS { limit found, break }
      if r == AO_FAILED: suspect = true; break          // timeout or disconnect: position unknown
    if no limit and !suspect: FAILED "AO travel limit not found in AO_TRAVEL_MAX_MOVES moves"
    if !suspect: travel[d] = ok * step; break
    message "Suspect AO travel measurement (<d>), repeating"
  if still suspect: FAILED "AO travel measurement failed (<d>)"
  if travel[d] == 0: FAILED "AO does not move (<d>)"
```

- **What establishes a limit.** A limit is established only by two consecutive ALERT moves. An ALERT followed by an OK move makes that direction suspect, and it is measured again. Only confirmed OK moves count.
- **Why the travel is a lower bound.** The ALERT move may have moved part of the way, as the simulator's clamp does, so the measured travel is a lower bound that is off by less than one step. On the simulator it is exactly 100: 50 moves of 2 units, then 102 > 100 raises ALERT twice.
- **Comparing opposite directions.** For each axis, if `|t+ − t−| > AO_TRAVEL_ASYMMETRY·max(t+, t−) + step`, both directions of that axis are measured once more.
  - If each repeat agrees with its first measurement within `step + AO_TRAVEL_REPEATABILITY·t`, the asymmetry is real (an off-centre mechanism). The smaller value of each pair is kept and the message "AO travel is asymmetric: ..." is sent.
  - Otherwise the phase is FAILED with "AO travel measurement is not repeatable".
- The message "AO travel: N = %g, S = %g, E = %g, W = %g units" reports the result.

*(b) Reference frame.*
1. `ao_center()`; if it fails, FAILED.
2. `FRAME = 0`, then `guide_and_capture_frame(device, 0, 0, "AO reference frame")` (1399). Its existing first-frame and star-loss handling may set the phase to INITIALIZING; the loop then repeats only step (b).
3. In Selection and Weighted selection modes, the selection X/Y items are saved into `ao_selection`.
4. Phase MOVING_WEST.

**Phases MOVING_WEST, MOVING_EAST, MOVING_NORTH, MOVING_SOUTH** reuse the existing phase values, so `indigo_names.h` stays unchanged. For direction d with travel t:

```
S  = AO_SAFE_RANGE_FRACTION * t, rounded down to the quantum
k_i = quantized (i * S / 3), i = 1..3;  k_0 = 0;  fail "AO travel too small" if k_1 == 0
ao_center(); restore the selection items from ao_selection (selection modes) and update AGENT_GUIDER_SELECTION
for i = 1..3:
  if abort: FAILED
  ao_move(axis, sign * (k_i - k_{i-1})); not AO_OK → FAILED "AO move failed during calibration"
  write_log_record(); capture_and_process_frame() → p_i = (drift_x, drift_y)
     failure → FAILED "Guide star left the selection during AO calibration, increase the selection radius or use Donuts or Centroid detection"
  update AGENT_GUIDER_STATS with "AO calibration <d> i/3"
```

- **Per-direction fit.** With signed `k_i` (positive for W and N), `v = Σ k_i·p_i / Σ k_i²`. Then:
  - `|k_3·v| ≥ AO_MIN_CALIBRATION_MOVE`, else FAILED with "AO moves the star too little";
  - `max_i |p_i − k_i·v| ≤ AO_LINEARITY_ABS + AO_LINEARITY_REL·|k_3·v|`, else FAILED with "AO response is not linear (<d>): %.2f px off the line, %.2f px allowed".
- **Exposure count.** These points use `capture_and_process_frame()` directly rather than `guide_and_capture_frame()`, so a lost star fails at once instead of entering the reset-and-wait loop at 1418-1431. The optical part therefore takes exactly 1 + 4·3 exposures, with none between the points.
- **Before each direction.** Restoring the reference selection means that every exposure starts its search no more than S/3 from where the star is.

**Phase DONE**:
1. Agreement: `|v_W − v_E| ≤ AO_AGREEMENT_REL·(|v_W| + |v_E|)/2`, and the same for N and S. Otherwise FAILED with "AO response differs between W and E" (or N and S).
2. Axis vectors from all 6 points of each axis, with signed k: `v_ra = Σ k·p / Σ k²` and the same for `v_dec`.
3. `θ_r = atan2(−v_ra.y, v_ra.x)` and `θ_d = atan2(−v_dec.y, v_dec.x)`.
4. `cross = v_ra.x·(−v_dec.y) − (−v_ra.y)·v_dec.x`, and `s = cross >= 0 ? 1 : −1`.
5. `θ_d' = θ_d − s·90°`.
6. AO_ANGLE = circular mean of θ_r and θ_d', normalised to (−180, 180] and rounded to 0.1° (as at 1774).
7. AO_SCALE_RA = |v_ra| and AO_SCALE_DEC = s·|v_dec|, rounded to 0.0001.
8. The measured AO_TRAVEL_* values are stored.
9. `ao_center()`; if it fails, FAILED. The calibration is accepted only after both parts succeeded and the AO is centred.
10. Update AGENT_GUIDER_SETTINGS, `write_log_ao_calibration()`, "AO calibration complete", `save_config()`.

**Epilogue**:
1. Restore the upload mode and image format.
2. If an abort is pending, set the abort property back to OK and treat the calibration as not accepted.
3. Not accepted: `ao_request_center()`, the message "AO calibration failed" (ALERT), START_PROCESS ALERT, the CALIBRATION and CALIBRATION_AND_GUIDING items cleared, update.
4. Accepted with `last_phase`: START_PROCESS OK, the same two items cleared, update.
5. Accepted otherwise: nothing is published.
6. Update STATS, `close_log()`, `allow_abort_by_mount_agent(false)`. Return the result.

Calibration of the simulator with `AO_ANGLE = α` (738-741; its West move lowers `ao_ra_offset`, 2495) is expected to give AO_ANGLE ≈ 180 − α, AO_SCALE_RA ≈ 1 and AO_SCALE_DEC ≈ +1. With FLIPPED_STARS it gives AO_ANGLE ≈ α − 180 and AO_SCALE_DEC ≈ −1. The guider's IMAGE_ROTATION_ANGLE has no effect on these values.

### 5.3 Mount bump: `static void ao_bump(indigo_device *device, double ra, double dec)`

It sits right after `pulse_guide()` and is a separate function, as the ticket requires. For each non-zero axis it:
1. sets `guide_ra_state` (or `guide_dec_state`) to BUSY;
2. sends the same `GUIDER_GUIDE_RA` (WEST/EAST) or `GUIDER_GUIDE_DEC` (NORTH/SOUTH) request as 1294-1303;
3. sets `bump_active = true`, `bump_ra` or `bump_dec`, and `bump_deadline = now + max(|ra|, |dec|) + BUMP_TIMEOUT_MARGIN`. The margin is 10 s, the same total wait as the 200 × 50 ms at 1307.

It returns at once.

`static int ao_bump_poll(indigo_device *device)` returns BUMP_NONE, BUMP_ACTIVE, BUMP_DONE or BUMP_FAILED:
- an axis that was sent is still BUSY: BUMP_ACTIVE, or BUMP_FAILED once `now > bump_deadline`;
- otherwise BUMP_DONE if every sent axis is OK, and BUMP_FAILED if not.

On DONE or FAILED, `bump_active` becomes false and `bump_next_frame = FRAME + 1`. A FAILED poll sends "Guide pulse failed or timed out" (ALERT), the message `pulse_guide()` uses today (1315).

### 5.4 Guiding: `static bool guide_ao(indigo_device *device)`

**Preconditions.** guide_ao fails exactly as `guide()` does (1910-1920): START ALERT, the CALIBRATION_AND_GUIDING and GUIDING items cleared, and "Guiding failed (not calibrated)" when:
- `!ao_calibrated()`, or
- in Guider and AO mode, `SPEED_RA == 0`.

In Guider and AO mode it also fails with "Guiding failed (too close to the pole)" when |DEC| > 89.

**Prologue.** A copy of `guide()` 1921-1947 and 1968-1973, written out in `guide_ao()`, without the PPEC and Multi Kernel GP model handling: statistics reset plus `reset_ao_stats()`, RMSE and correction-response resets, dithering offsets reset, logging. In addition:
1. `bump_active = bumping = false`, `bump_next_frame = 0`, `ao_travel_exhausted = false`;
2. `ao_center()` before `check_selection()`. If the centre fails, guiding ends with "AO centre failed" and START ALERT.

**Cycle** (`while START BUSY`):

```
if abort: break
r = ao_capture_guiding_frame(device)         // copy of guide() 1979-2050, section 5.5; STOP → break, RETRY → continue
if !INDIGO_FILTER_AO_SELECTED: message "AO is not available"; break
both  = outputs == OUTPUT_BOTH
if both && bump_active: ao_bump_poll(); a FAILED poll follows the pulse-failure policy of guide() 2206-2220
        (CONTINUE_ON_GUIDING_ERROR → carry on, otherwise START ALERT and break)
if !ao_position_known:
    message "AO position is uncertain, centring the AO"
    D_old = ao_image_offset(ao_offset_ra, ao_offset_dec)
    if ao_center(): shift every selection item by −D_old (selection modes); the reference frame is kept
    else: policy as above
    publish statistics; continue                       // no correction from a frame taken before the centre
stats projection: both → angle = −π·get_rotation_angle()/180 (ANGLE, flip aware), AO-only → angle = −π·AO_ANGLE/180;
    drift_ra, drift_dec, drift_*_s computed with the formulas of 2061-2078
dithering = IS_DITHERING
corr_ra = corr_dec = pulse_ra = pulse_dec = 0
if !dithering:
    e_ra = drift·u_ra, e_dec = drift·u_dec            // ao_axes()
    per axis:
      if |e| < AO_MIN_ERROR: c = 0, remainder = 0
      else:
        px = −(AO_AGGRESSIVITY / 100)·e, clipped to ±SAFE_RADIUS_FACTOR·RADIUS in selection modes (as 2091, 2132)
        c  = px / AO_SCALE_axis (the signed Dec scale handles mirroring)
        clamp offset + c to [−AO_TRAVEL_EAST, AO_TRAVEL_WEST] (Dec: [−SOUTH, NORTH]); a clamp sets the remainder to 0 and,
          in AO-only mode, sends the message
          "AO travel exhausted, the requested correction exceeds the available travel" once until an unclamped cycle
        sent = ao_quantize(c, quantum, &remainder)
      if abort: break
      ao_move(axis, sent, &confirmed): ao_offset += confirmed; AO_CORR_axis = sent
      result != AO_OK → ao_position_known = false, remainder = 0, message "AO correction failed",
                       policy as above (the next cycle centres the AO)
if both:
    if dithering: mount move m = −drift                // AO held; the mount makes the requested field shift
    else: travel% per axis as in section 3; bumping = true when max ≥ AO_BUMP_THRESHOLD,
          bumping = false when max ≤ AO_BUMP_RELEASE_FRACTION·AO_BUMP_THRESHOLD (0.5);
          when bumping: m = D_before − drift            // D_before = ao_image_offset() before this cycle's AO move
    if (dithering || bumping) && !bump_active && FRAME >= bump_next_frame && ao_position_known:
        m_ra  = m.x·cos(angle) + m.y·sin(angle); m_dec = m.x·sin(angle) − m.y·cos(angle)   // mount axes, as 2069-2070
        clip both to ±SAFE_RADIUS_FACTOR·RADIUS (selection modes)
        pulse_ra  = m_ra / (SPEED_RA·max(cos_dec, MIN_COS_DEC)); pulse_dec = m_dec / get_dec_speed()
        clip to ±MAX_PULSE, drop |pulse| < MIN_PULSE; apply DEC_MODE (NONE → 0, NORTH only → no negative,
        SOUTH only → no positive) and drop Dec when SPEED_DEC == 0
        if pulse_ra || pulse_dec: ao_bump(pulse_ra, pulse_dec)
CORR_RA = pulse_ra, CORR_DEC = pulse_dec (rounded to 0.001; 0 when no pulse was sent; always 0 in AO-only mode)
AO_OFFSET_*, AO_TRAVEL_* from the tracked offsets; DRIFT_* statistics as in guide()
ao_update_guiding_statistics(device, dithering, drift_ra, drift_dec, drift_ra_s, drift_dec_s, cos_a, sin_a, scale_x, scale_y)   // section 5.5
ao_wait_guiding_delay(device); update STATS; write_log_record()                                                                  // section 5.5
```

**Epilogue.** As `guide()` 2343-2374, without the GP session stop. The AO is left where it is and not centred, so that stopping guiding does not shift the main image. The next AO process centres it at its start. A bump still in flight is not waited for.

**Mount takeover (bump).**
- *Why `m = D_before − drift`.* The star position is the sky drift plus the mount moves plus the AO displacement D. To move the AO back to centre while the star stays at the reference, the mount has to move the star by `−(drift − D)`.
- *What the AO does about it.* The AO sees the star motion the bump causes as ordinary drift and corrects it, which brings its offset back toward the centre. That is the takeover.
- *Waiting between bumps.* After a bump has finished, the next one uses only a frame that was exposed entirely after it (`bump_next_frame`), so a motion the AO has not yet absorbed is never counted twice. Nothing else waits for a bump.
- *Abort.* An abort exits at the top of the cycle even while a bump is active.

**Dithering with both outputs.** `do_dither()` and the AGENT_GUIDER_DITHERING_OFFSETS handler (2951-3011) are reused unchanged. While IS_DITHERING is set, the AO is held: no AO commands and no bumps. The mount moves the field through `ao_bump()` from the residual drift. Settling is decided by `ao_update_guiding_statistics()`, the AO-side copy of the RMSE logic in `guide()` 2242-2293. It uses `stack_x/y` and the thresholds set at 3000-3001. AO corrections resume after the dither has settled.

**AO-only dithering is rejected** in `do_dither()` (section 6).

### 5.5 AO-side copies of `guide()` logic

Duplicating this logic is deliberate, by owner decision: it guarantees that the guider-only path is not touched. The three functions are static, sit right after `guide()`, and are called only by `guide_ao()`. Apart from the differences listed, each one is a verbatim copy of its source lines.

| Function | Copied from `guide()` | Intentional differences |
| --- | --- | --- |
| `typedef enum { AO_FRAME_OK, AO_FRAME_RETRY, AO_FRAME_STOP } ao_frame_result;` `static ao_frame_result ao_capture_guiding_frame(indigo_device *device)` | 1979-2050: frame capture, the star-loss policy (first frame, fail, continue, reset with or without waiting for all stars), auto-subframe after frame 1, and the "Guiding recovered" message | (1) Each `break` of the loop becomes `return AO_FRAME_STOP` and each `continue` becomes `return AO_FRAME_RETRY`; falling through returns `AO_FRAME_OK`. (2) `cycle_start` (1978) is not copied, because `guide_ao()` does not use the guide-cycle estimate. Nothing else differs, including the messages and the `phase` and `silence_warnings` handling. |
| `static void ao_update_guiding_statistics(indigo_device *device, int dithering_active, double drift_ra, double drift_dec, double drift_ra_s, double drift_dec_s, double cos_angle, double sin_angle, double pix_scale_x, double pix_scale_y)` | 2221-2315: RMSE sums, the correction-response ring buffers, short-term RMSE, the dither settle test and the STATS_DITHERING update | (1) The `IS_DITHERING` snapshot (2225) is taken by the caller and passed in, so the same snapshot drives both the AO hold and the settle test. (2) The caller's `drift_*` and `cos_angle`/`sin_angle` come from ANGLE through `get_rotation_angle()` in Guider and AO mode, and from AO_ANGLE in AO-only mode; inside the function the stack re-projection at 2259-2268 uses those same values. |
| `static void ao_wait_guiding_delay(indigo_device *device)` | 2316-2337: the DELAY countdown with abort | none |

Not copied, on purpose:
- the PPEC and Multi Kernel GP model handling (1948-1967, 2051-2060, 2344-2348);
- `update_guide_cycle_time()` (2341);
- the RA and Dec correction-mode code (2079-2205), because the AO modes use the AO control law.

## 6. Edits to existing code (complete list)

Files changed:
- `indigo_drivers/agent_guider/indigo_agent_guider.c`;
- `indigo_docs/PROPERTIES.md`;
- `indigo_test/integration/test_agent_guider.c`;
- `indigo_drivers/ao_sx/indigo_ao_sx.driver`, plus the regenerated `indigo_ao_sx.c`, `indigo_ao_sx.h` and `indigo_ao_sx_main.c`;
- `indigo_test/integration/test_ao_sx_simulator.c`, one assertion;
- the run record that `run_driver_test.py` writes (`README.md` `## Testing` and `TEST_SUMMARY.md`), and nothing else in any README.

No new files.

| # | Where | Edit | Reason |
| --- | --- | --- | --- |
| 1 | 28 | `DRIVER_VERSION 0x03000038` | new behaviour |
| 2 | 54-83, 132-234 | new constants (sections 5.2-5.4) and the item and name macros | new items |
| 3 | 289-361 | fields of section 4 | AO state |
| 4 | `write_log_header` 464, 486-492, 542 | when `outputs & OUTPUT_AO`: after the Camera line `AO: '<FILTER_DEVICE_CONTEXT->device_name[INDIGO_FILTER_AO_INDEX]>'`; after the Guider Settings line `AO Settings: Aggr = %.1f %%, Min Error = %.3f px, Bump Threshold = %.0f %%`; for "Guiding" `write_log_ao_calibration()`; the column line with `,"AO RA Corr","AO Dec Corr","AO RA Offset","AO Dec Offset"` appended after `"Dither"`. Guider-only output is unchanged | log |
| 5 | `write_log_record` 551-568 | when `outputs & OUTPUT_AO`, the same record with `,%.3f,%.3f,%.3f,%.3f` (AO_CORR_RA, AO_CORR_DEC, AO_OFFSET_RA, AO_OFFSET_DEC) appended | log |
| 6 | `do_dither` after 653 | if guiding with `outputs == OUTPUT_AO`: TRIGGER and RESET cleared, DITHER ALERT, `indigo_update_property(..., "Dithering needs a guider, it is not available with AO only")`, return. The offsets, the reference and the AO stay untouched and guiding continues | AO-only rejection |
| 7 | `preview_1_process` after 1325, `preview_process` after 1353 | `reset_ao_stats(device);`, one added line after each existing statistics reset statement, outside any loop | ticket: reset where the statistics are reset |
| 8 | `calibrate_process`, `calibrate_and_guide_process`, `guide_process` 2377-2398 | dispatch of section 2. The guider-only branches call `reset_ao_stats(device);` and then the existing `calibrate()` / `guide()` code unchanged | mode selection; AO statistics reset without editing `calibrate()` or `guide()` |
| 9 | `snoop_changes` 2507-2516 | AO branches of section 4 | AO state |
| 10 | `agent_device_attach` 2534, 2620, 2711 | FILTER_AO_LIST shown; counts 43→53 and 31→37; item inits | properties |
| 11 | `agent_change_property` 3126 | `else if (INDIGO_FILTER_GUIDER_SELECTED || INDIGO_FILTER_AO_SELECTED)`; the message "No guider is selected" stays the same (it is still true when neither is selected) | AO-only start |

New functions in the agent: those of sections 5.1-5.5, plus `selected_outputs()`, `abort_before_next_phase()`, `reset_ao_stats()` and `write_log_ao_calibration()`.

**Not edited at all:** `pulse_guide()`, `calibrate()`, `guide()`, `capture_and_process_frame()`, `guide_and_capture_frame()` and every other function not listed above. `calibrate()` and `guide()` are byte-for-byte unchanged. The guider-only regression argument is therefore direct: guider-only processes run the unchanged `calibrate()` and `guide()`. The only additions on their path are the `reset_ao_stats()` call in the process function and the `outputs & OUTPUT_AO` branches in the log writers, which are false in guider-only mode.

**Change to `ao_sx` (owner decision 2).** It is one line in the `ao` `on_attach` of `indigo_drivers/ao_sx/indigo_ao_sx.driver` (95): `AO_GUIDE_NORTH_ITEM->number.step = AO_GUIDE_SOUTH_ITEM->number.step = AO_GUIDE_EAST_ITEM->number.step = AO_GUIDE_WEST_ITEM->number.step = 1;`, written as a single line.
- **Rules.** The root `AGENTS.md` and `indigo_drivers/AGENTS.md` both apply:
  - `version` in the `.driver` goes from 16 to 17;
  - `indigo_generator` is run unchanged and the regenerated `indigo_ao_sx.c`, `.h` and `_main.c` are checked in;
  - the generated diff must show only the new line and the version.
- **PROPERTIES.md.** No property or item is added or removed, so `indigo_docs/PROPERTIES.md` does not change for SX.
- **Tests and status files.** No new SX test case is added: a step assertion goes into an existing case of `indigo_test/integration/test_ao_sx_simulator.c`. The `Automated Tests (Sim / HW)` count of SX in `MIGRATION_STATUS.md` (11 / 16) therefore stays the same, and the SX row does not change.
- **Not a refactoring.** This is a metadata fix, not a driver refactoring, so the refactoring record in `indigo_drivers/AGENTS.md` (specification, plan and verification per step) does not apply. The ticket records the reason and the hardware gap: SX whole-step operation is not verified on hardware.
- **Recorded run.** Under the commit rule of one driver per commit for recorded runs, a recorded SX run (`run_driver_test.py ao_sx`) would be a separate commit unit from the agent's. The coordinator decides whether to record one (section 10).

## 7. Decisions the ticket left open

- **Safe range: 0.5 of the travel measured in each direction.**
  - *Clear of the limit.* It leaves half the travel as margin, far more than the under one step of measurement error or the repeatability of a mechanical centre.
  - *Same range as guiding.* Linearity is verified over the same range that both-outputs guiding uses up to the default bump threshold of 50 %.
  - *What it means for the selection.* In Selection and Weighted selection modes, each exposure finds the star at most S/3 from where its search starts, which is `travel_px / 6`. The scale is not known before the first point, so no fraction alone can guarantee this. The agent therefore detects a violation instead: a lost star fails at once, and a partly tracked star breaks the linearity test. Either way the calibration fails with advice to increase the radius or use Donuts or Centroid. A real AO with ±10-30 px of travel needs a radius of 2-6 px, within the default of 8. The simulator's ±100 px needs 19 px, so the tests use a radius of 20. The owner accepted detect-and-fail with advice (owner decision 4).
- **Linearity tolerance.**
  - *Points on the line.* Every point must lie within `0.5 px + 10 % of the displacement at 3/3` of the least-squares line through the centre.
  - *Opposite directions.* The per-unit responses of opposite directions must agree within 20 %.
  - *Smallest signal.* The 3/3 displacement must be at least 1 px.
  - *Why these values.* The fixed part covers centroid noise: about 0.1 px on the simulator and 0.2-0.5 px with real seeing at short exposures. The 10 % catches a lost or partly tracked star or a saturating mechanism. For the simulator the tolerance is 5.5 px against a measured scatter of about 0.2 px. 20 % between directions allows for real step asymmetry but not for a broken axis.
- **Travel limit rule.** Two consecutive ALERT moves establish a limit. An isolated ALERT makes the direction suspect, and it is measured again, up to 2 times.
- **Position uncertainty.** `ao_position_known` is false:
  - at the start of every AO process;
  - after a move that timed out, ended in ALERT or IDLE, or was not confirmed;
  - after the AO is deselected or disconnected;
  - after a failed centre.

  No correction is sent while it is false. Guiding centres the AO first and, in selection modes, moves the selection by the predicted image jump.
- **Control law.** A proportional correction `−AO_AGGRESSIVITY·e/scale` per AO axis, with a dead band of AO_MIN_ERROR px, a clip to the selection-safe size in px, and clamping to the measured travel.
  - *Rounding.* Commands are rounded to the advertised quantum, and the remainder is carried to the next cycle while the error stays above the dead band.
  - *Why carry the remainder.* A whole-step device can then correct sub-step errors on average. The dead band resets the remainder, which stops the ±1-step limit cycle once the star is on target.
- **How the agent knows a device works in whole steps.** From the `step` of the proxied AO_GUIDE_* items. SX is made to advertise step 1 (owner decision 2).
- **Bump.**
  - *When.* It starts when the travel used on either axis reaches AO_BUMP_THRESHOLD (default 50 %) and continues until both axes are below half of that.
  - *Size and direction.* `m = D_ao − drift`, converted to mount axes with the guider calibration (ANGLE, SPEED_*, cos dec, flip aware), clipped to the selection-safe size, MAX_PULSE and MIN_PULSE, and honouring DEC_MODE.
  - *Order.* One bump at a time, and the next one only after a frame exposed entirely after its predecessor finished.
  - *Timeout.* The pulse length plus 10 s.

## 8. Feasibility on the CCD simulator (no simulator change needed)

- **Scale and noise.** The simulator scale is 1 px per unit with a range of ±100 and an ALERT at the clamp. The offset noise is uniform in [−0.1, 0] px (740-741).
- **Calibration on the simulator.**
  - travel: 100 units in each direction;
  - S: 50 px;
  - points: 16.7, 33.3 and 50 px;
  - linearity scatter: about 0.2 px against a 5.5 px tolerance;
  - selection radius needed: 18.5 px.
- **Image size.** The default 1600x1200 frame is kept. Its 60 px include margin (880-884) keeps the star 50 px from the centre without wrapping (745-758). The 400x300 frame used by the synthetic cases would wrap.
- **Guider speed.** With GUIDER_RATE 90 the guider moves the image `0.9·15.041/3600·300` = 1.128 px/s (1191, 1202-1213) times cos(38.75°) in RA.
  - Preset calibration: ANGLE 36 (IMAGE_ROTATION_ANGLE), SPEED_RA 1.128, SPEED_DEC −1.128 (mirrored per the rule at 1768-1772), and AGENT_GUIDER_MOUNT_COORDINATES DEC 38.75.
  - The implementer checks these values once against a real `calibrate()` run.
- **Injecting drift.**
  - AO-only mode: test-side pulses to the simulator guider, which the agent does not use in that mode.
  - Both-outputs mode, before bumps are enabled: writes of SIMULATION_SETUP IMAGE_RA_OFFSET. Their side effects (CCD_FRAME and CCD_MODE republished, 1479-1505) do not reset the selection, because the frame values do not change.
- **Time budget.** Each AO case is estimated at under 90 s, against the 120 s watchdog (main):
  - travel search: about 210 queued moves;
  - exposures: 13;
  - guider calibration, in the one full both-outputs case: tuned to about 30 s with STEP0 1, MIN_BL_DRIFT 1, MIN_CALIBRATION_DRIFT 3 and GUIDER_RATE 90;
  - bump scenario: about 25 s with MAX_PULSE 3.

  If a case exceeds the budget, the watchdog for `ao_` cases is raised to 240 s. That is a test-only change.

## 9. Tests (`indigo_test/integration/test_agent_guider.c`, real simulator frames)

Additions to the harness, all inside the test file:
- `#define AO "CCD Guider Simulator (AO)"`;
- `connect_ao()`, which selects FILTER_AO_LIST;
- `real_camera()`: `connect_camera()` with `synthetic = false`, RADIUS 20 and EXPOSURE 0.2;
- `ao_spy` wrapping the AO device's `change_property`, the way `guider_spy` does. It records an ordered event log of AO_GUIDE_* moves with values, AO_RESET and CCD_EXPOSURE; `camera_spy` adds the exposure events. Injectable faults:
  - TIMEOUT_ONCE: reply BUSY, no move;
  - ALERT_ONCE: reply ALERT, no move;
  - SCALE_MOVE n factor: the n-th move is scaled;
  - HOLD_CENTER: the next AO_RESET is held until the test releases it;
- the guider spy also records the time of each command, and `observe()` the time of each GUIDER_GUIDE_RA/DEC OK;
- cleanup disconnects the AO and restores the spy.

| Ticket verification item | Case | Main settings and assertions |
| --- | --- | --- |
| AO properties present | `ao_metadata` | FILTER_AO_LIST defined; new SETTINGS and STATS items with their defaults |
| Mode: AO only | `ao_only_calibration_and_guiding` | CALIBRATION_AND_GUIDING; START never leaves BUSY between the phases (state log); AO_SCALE_RA ≈ 1; phase GUIDING; CORR_RA = CORR_DEC = 0 |
| Mode: guider and AO | `ao_both_calibration_and_guiding` | the sequence calibrate_ao → calibrate → guide_ao (event log: travel search, 13 exposures, then pulses); START BUSY across calibrate_ao → calibrate; the mount receives only bumps while guiding |
| Mode: guider only, regression | all existing cases unchanged, plus `logging` strengthened | `guide()` and `calibrate()` are unchanged, so the existing cases exercise exactly the shipped guider-only code. With FILTER_AO_LIST NONE: the column line is byte-equal to today's, the records have 14 fields, there is no "AO" in the file, and no AO commands are sent |
| Drift reduced with rotated axes | `ao_only_reduces_drift` | AO_ANGLE 120 and IMAGE_ROTATION 36; 5 s W and 3 s N pulses sent directly to the simulator guider; within 10 frames \|DRIFT_X\|, \|DRIFT_Y\| < 0.5 px and \|AO offset\|·scale ≈ injected px ±0.5 |
| Rotated and mirrored coordinates | `ao_calibration_mirrored` | AO_ANGLE ≈ 180 − α with AO_SCALE_DEC > 0 unflipped; with FLIPPED_STARS, AO_ANGLE ≈ α − 180 with AO_SCALE_DEC < 0 (±1°, ±3 %) |
| Offload reduces AO displacement, star near reference | `ao_both_bump_offload` | preset guider calibration; threshold 90; IMAGE_RA_OFFSET +12 twice; then threshold set just below the travel used. Bumps are sent; the travel used falls below half the threshold within 60 s; \|DRIFT\| ≤ 5 px in every frame; IMAGE_RA_OFFSET back by ≥ 50 %; logging on: some records have non-zero "RA Corr" and all have 18 fields |
| Exposures and AO corrections continue while a bump is active; the second bump waits | `ao_both_bump_nonblocking` | guider spy pulse_timeout and MAX_PULSE 1. While the bump stays BUSY: FRAME +≥5, ≥1 AO move after a further +5 px injection, exactly 1 guider command; then "Guide pulse failed or timed out" after about 11 s, guiding still BUSY. Injection cleared: every guider command n ≥ 2 comes after the OK time of command n−1 |
| Log columns in AO modes | `ao_logging_columns` | AO-only log: the header contains the AO line, the "AO Calibration:" line, the "AO Settings:" line and the extended column line; records have 18 fields; RA and Dec Corr are 0.000 |
| AO calibration stored and reused | `ao_calibration_reuse` | after CALIBRATION the items are set; agent SHUTDOWN and INIT (as in `configuration_reload`) restores them; GUIDING then runs without a travel search (event log: centre, then corrections only); a recalibration overwrites a hand-edited AO_ANGLE |
| Start guiding not calibrated | `ao_guiding_not_calibrated` | AO only with AO_SCALE_RA 0; both with SPEED_RA 0; both with AO_SCALE_RA 0. Each gives START ALERT, items cleared and the exact message |
| Calibration repeatability and exposure pattern | `ao_calibration_repeatability` | two runs: angle within 1°, scales within 3 %, travels equal; selection preset; 13 exposures in the pattern centre, ref, 4 × (centre, move, exp × 3); final centre |
| Calibration abort | `ao_calibration_abort` | abort during the travel search, and in a second run after the 4th exposure: START ALERT, abort OK, AO_SCALE_RA 0, AO_RESET sent after the abort |
| Abort between phases | `ao_both_abort_between_phases` | HOLD_CENTER on the final centre, abort, release: START ALERT "Calibration aborted", AO calibration saved, no guider pulse sent |
| Isolated ALERT | `ao_travel_isolated_alert` | ALERT_ONCE in the middle of the W search: "Suspect" message, W measured again, AO_TRAVEL_WEST 100 |
| Non-linear response | `ao_calibration_nonlinear` | SCALE_MOVE 3 0.5: "not linear", START ALERT, AO_SCALE_RA 0 |
| Travel exhaustion | `ao_only_travel_exhausted` | after calibrating, AO_TRAVEL_* set to 10; inject 15 px: the exhaustion message, the travel used reaches 100 on one axis, guiding stays BUSY |
| Loss of position after a failed command | `ao_position_lost_after_failure` | TIMEOUT_ONCE, then in the same case ALERT_ONCE: "uncertain" message; the next AO event is AO_RESET before any AO_GUIDE_*; AO_OFFSET goes to 0; guiding continues |
| Loss of position after a disconnect | `ao_disconnect_fails_guiding` | AO CONNECTION off during guiding: "AO is not available", START ALERT |
| Dithering with both outputs | `ao_both_dithering` | DITHERING_MAX_AMOUNT 3: DITHER BUSY → OK; guider commands during the dither; no AO_GUIDE_* while dithering; REFERENCE shifted by the offsets; AO_OFFSET unchanged (±0.5) |
| Dithering rejected in AO-only mode | `ao_only_dither_rejected` | DITHER ALERT, TRIGGER cleared, message, DITHERING_OFFSETS 0, AO_OFFSET unchanged, START BUSY |
| SX advertises whole steps | existing case in `test_ao_sx_simulator.c` | AO_GUIDE_NORTH/SOUTH/EAST/WEST items have `step == 1` |
| Whole-step rounding (agent side only) | `ao_whole_step_commands` | the test sets `step = 1` on the simulator's AO_GUIDE_* items and redefines them: every AO command value is an integer, AO_OFFSET is integral, drift is still reduced |

**Hardware-only gaps, recorded in the ticket and not covered here:**
- SX whole-step operation with the new step 1 and its limit replies;
- SBIG relative moves (6b684846, not done);
- real AO centre repeatability;
- the tolerances under real seeing;
- the bump scale on a real mount.

## 10. Verification

- `make -C indigo_test test-agent-guider`, which runs all existing cases and the new ones.
- Regression runs of the other suites that drive the Guider Agent: `test_agent_guider_cleanup`, `test_agent_imager_guider_mount`, `test_agent_imager`, `test_agent_scripting_sequencer`.
- After the SX regeneration, build and run the integration binary `test_ao_sx_simulator` (rule at `indigo_test/Makefile` 1408; there is no dedicated `test-` target for it).
- The final recorded run is `python3 tools/run_driver_test.py agent_guider`, as a non-interactive simulator run (owner decision 5). If SX is also recorded (`run_driver_test.py ao_sx`, non-interactive simulator), it is a separate per-driver commit unit under the root `AGENTS.md`, so the coordinator has to reconcile it with the single change commit of `flow close`.
- Factory checks:
  - `whitespace` applies.
  - `unit` is not selected, because nothing under `indigo_libs/`, `indigo_server/`, `indigo_test/unit/`, `indigo_test/test_runner.h` or `indigo_test/Makefile` changes; the tests extend the existing file.
  - The item names stay in the agent `.c` file (owner decision 3). If anything under `indigo_libs/` were changed after all, `unit` would be selected and would fail on the unrelated `test_agent_scheduler_plan`, which already fails on master.
- No new repository files, so `project.pbxproj` does not change. No README changes beyond the run record that `run_driver_test.py` writes.

## 11. Owner decisions

The owner approved the design with one change: no code is extracted from `guide()`, and `guide_ao()` carries its own copies (section 5.5). All recommendations were accepted:

1. **The brief OK after `calibrate()`** in Guider and AO calibrate-and-guide is accepted, as in guider-only mode today. `calibrate()` stays unedited. calibrate_ao → calibrate and calibrate_ao → guide_ao stay BUSY.
2. **SX advertises `step = 1`** in its `on_attach`. It is regenerated and its version goes from 16 to 17 in this ticket (section 6). SX whole-step operation is recorded in the ticket as a hardware-only gap.
3. **The new item-name macros stay local** to `indigo_agent_guider.c`; `indigo_names.h` is not changed.
4. **In Selection modes, AO calibration detects a star that left the selection and fails with advice.** The safe range stays at 0.5.
5. **The final recorded run** of `run_driver_test.py agent_guider` is a non-interactive simulator run.
6. **Direct AGENT_GUIDER_DITHERING_OFFSETS writes stay unchanged in AO-only mode.** Only AGENT_GUIDER_DITHER requests are rejected.
