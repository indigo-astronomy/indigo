# Design: Guider Agent drives an absolute-deflection AO (AO_ABS_GUIDE_RA / AO_ABS_GUIDE_DEC)

Ticket 33ced782-53a2-4bb3-85a2-f9b39ed33273. Line numbers refer to master at bda29ae74 (`indigo_agent_guider.c` DRIVER_VERSION 0x03000039). The owner delegated the open design questions for this run; the choices are listed in section 10 for review.

## 0. Summary

The whole change sits in a narrow seam of `indigo_drivers/agent_guider/indigo_agent_guider.c`:

- **Detection.** `snoop_changes()` and `agent_delete_property()` record which AO properties the selected AO publishes. A new `ao_update_kind()` decides the kind: absolute when both `AO_ABS_GUIDE_RA` and `AO_ABS_GUIDE_DEC` are defined and neither `AO_GUIDE_RA` nor `AO_GUIDE_DEC` is.
- **Command layer.** `ao_command()` gets one early branch to a new `ao_absolute_command()`. That function keeps the deflection the device confirmed per axis, adds the requested units and sends the sum as the target. A target outside the item limits is not sent and comes back as `AO_LIMIT`. `ao_center()` additionally zeroes the kept deflection.
- **Everything else unchanged.** `ao_move()`, `measure_ao_travel()`, `check_ao_travel_axis()`, `ao_calibration_direction()`, `calibrate_ao()` and `guide_ao()` are not edited. They work on relative units and see the same `AO_OK` / `AO_LIMIT` / `AO_FAILED` results as with a relative device.
- **Relative devices.** They run byte-identical command code. Only the added snoop bookkeeping touches them, and it does not change any value they use.

Tests emulate an absolute AO in the test harness, on top of the CCD simulator's relative AO. No shipped driver changes.

## 1. Facts from the code

### 1.1 Names and items

`indigo_libs/indigo/indigo_names.h`:

| Property | Items | Lines |
| --- | --- | --- |
| `AO_GUIDE_DEC` | NORTH, SOUTH | 333-335 |
| `AO_GUIDE_RA` | EAST, WEST | 337-339 |
| `AO_ABS_GUIDE_DEC` | NORTH, SOUTH | 341-343 |
| `AO_ABS_GUIDE_RA` | EAST, WEST | 345-347 |
| `AO_RESET` | CENTER, UNJAM | 349-351 |

The item names of the absolute properties are the same strings as the relative ones.

### 1.2 AO driver base (`indigo_libs/indigo_ao_driver.c`)

- **Items it creates.** `AO_GUIDE_DEC` / `AO_GUIDE_RA` with items 0..100, step 0 (44-57), and `AO_RESET` ANY_OF_MANY (59-64).
- **Definition.** It defines the three properties when connected and deletes them on disconnect (72-102). It has no implementation of `AO_ABS_GUIDE_*`, which is stated in `indigo_docs/PROPERTIES.md` 313.
- **Change handling.** The base handles no change itself; every change request is driver code. The base guarantees no state transition, no reply and no semantics for either kind.

### 1.3 Framework

- **Range clamping.** `indigo_property_copy_values()` silently clamps a number above `max` (or below `min`) to the limit (`indigo_bus.c` 2209-2215) and ignores non-finite values (2206). A request beyond the range is therefore carried out at the limit and answered OK. It is never refused.
- **Hidden properties.** They are never defined, updated or deleted on the bus (`indigo_bus.c` 1089, 1200, 1373).
- **Undefined properties.** `indigo_property_match_changeable()` refuses a property that is not `defined` (2103).
- **BUSY guard.** `INDIGO_COPY_VALUES_PROCESS_CHANGE` drops a request without any reply while the property is BUSY (`indigo_bus.h` 974).
- **Queue order.** Device handler queues are ordered by due time and run in FIFO order for equal due time (`indigo_timer.c` 853-864).

### 1.4 How the Guider Agent sees the selected AO

The filter mirrors every property of the selected AO under the agent's device name (`indigo_filter.c` 906-1006). Names that already start with `AO_` keep their name (`property_name_prefix` 38, `translate` 977), so the mirrored names are `AO_ABS_GUIDE_RA` / `AO_ABS_GUIDE_DEC`, exactly as for the relative ones. A change request to the agent's copy is forwarded to the device (`indigo_filter_change_property` 641-648).

The agent's own client sees the define, update and delete of its mirror copies:

- define and update: `agent_define_property` 4580-4612 and `agent_update_property` 4614-4666, both calling `snoop_changes`;
- delete: `agent_delete_property` 4668-4675. The filter deletes each copy by name (`clear_device_cache` 451-466, `indigo_filter_delete_property` 1057-1070).

Today the agent snoops `AO_GUIDE_RA` / `AO_GUIDE_DEC` and `AO_RESET` only (3752-3771). From the definition and update of the relative properties it reads `max` and `step` of `WEST` / `NORTH` into `ao_max_*` / `ao_quantum_*`, provided `max > 0`, and their state into `ao_ra_state` / `ao_dec_state`. It ignores deletes of AO properties.

### 1.5 The only absolute-deflection AO in the repository: `indigo_ccd_sbig` (read only)

Code at 2181-2207 and 2268-2335; contract in `PROPERTIES.md` 1139.

- **Properties.** It hides `AO_GUIDE_*` and publishes `AO_ABS_GUIDE_DEC` (NORTH, SOUTH) and `AO_ABS_GUIDE_RA` (EAST, WEST), each item 0..100 with step 0. The units are 1/100 of the half range of `CC_AO_TIP_TILT`, and fractional values are accepted.
- **Request handling.** The value of WEST (or NORTH) is the positive deflection and takes precedence over EAST (or SOUTH), which is the negative one. All zero centres that axis, and the other axis is kept. The items are cleared after each request, so the property never reports the current deflection.
- **Reply.** There is no BUSY phase: the reply is OK, or ALERT when the SDK fails, sent synchronously on the requesting thread. On failure the driver has already stored the new deflection in its private data (2287-2294). After an ALERT the real deflection is therefore unknown.
- **`AO_RESET`.** CENTER or UNJAM centres both axes. The driver publishes both `AO_ABS_GUIDE_*` as OK first and then `AO_RESET` as OK or ALERT (2316-2329).
- **Range.** A request above 100 is clamped by the framework (1.3), not refused. The driver asserts |deflection| ≤ 1 (437-439), which the clamp guarantees.
- **Centring.** The AO is centred at plug only (2548). Nothing guarantees the deflection after a reconnect.
- **Migration.** Ticket 6aa32d90 is migrating this driver and will run AO commands as queued handlers, BUSY then OK/ALERT. The agent only waits for the final state, so both behaviours are covered.

### 1.6 The relative AO the tests use (`indigo_ccd_simulator.c` 2492-2563)

- **Moves.** `AO_GUIDE_RA`: `ao_ra_offset += EAST - WEST`. `AO_GUIDE_DEC`: `ao_dec_offset += NORTH - SOUTH`.
- **Limit.** The offset is clamped at ±100, and a clamp ends the request in ALERT.
- **`AO_RESET.CENTER`.** Zeroes both offsets.
- **Execution.** All three are queued through `INDIGO_COPY_VALUES_PROCESS_CHANGE`.
- **Image.** The offsets move the image along `SIMULATION_SETUP.AO_ANGLE` (738-741) at 1 px per unit.

### 1.7 What the code does not guarantee (and the design does not rely on)

- That an absolute device reports a request beyond its range. It does not: the framework clamps it.
- A BUSY phase, or any reply for a request sent while the property is BUSY.
- That item `min` is 0. The standard implies it, since an all-zero request centres; the agent ignores `min`.
- The deflection after (re)connection.
- That an absolute device has `AO_RESET`. `PROPERTIES.md` marks it required; the agent requires it, as it does today.
- That `step` of EAST/SOUTH equals that of WEST/NORTH. The agent uses WEST/NORTH, as it does for relative devices.
- Any read-back of the current deflection.

## 2. Detection and mode selection

### 2.1 New fields in `guider_agent_private_data` (after 430)

```c
bool ao_rel_ra, ao_rel_dec;                          /* AO_GUIDE_RA / AO_GUIDE_DEC of the selected AO are defined */
bool ao_abs_ra, ao_abs_dec;                          /* AO_ABS_GUIDE_RA / AO_ABS_GUIDE_DEC of the selected AO are defined */
bool ao_absolute;                                    /* AO driven with absolute targets, see ao_update_kind() */
double ao_abs_west, ao_abs_east, ao_abs_north, ao_abs_south; /* item max of AO_ABS_GUIDE_*, the deflection range per direction */
double ao_abs_quantum_ra, ao_abs_quantum_dec;        /* item step of AO_ABS_GUIDE_RA.WEST / AO_ABS_GUIDE_DEC.NORTH, 0 = fractional */
double ao_deflection_ra, ao_deflection_dec;          /* deflection the absolute AO confirmed (+ = west/north), valid while ao_position_known */
```

All of them start zeroed and false, through the existing `indigo_safe_malloc` of the private data.

### 2.2 Rule: `ao_update_kind()`

New, placed before `snoop_changes()` at 3690:

```c
/* An AO is driven with absolute targets when it publishes AO_ABS_GUIDE_RA and AO_ABS_GUIDE_DEC and neither relative
   property; any AO that publishes AO_GUIDE_RA or AO_GUIDE_DEC keeps the relative requests. A change of the kind makes the
   position unknown, the kept deflection and the snooped request states belonged to the other properties. */
static void ao_update_kind(indigo_device *device) {
	bool absolute = DEVICE_PRIVATE_DATA->ao_abs_ra && DEVICE_PRIVATE_DATA->ao_abs_dec && !DEVICE_PRIVATE_DATA->ao_rel_ra && !DEVICE_PRIVATE_DATA->ao_rel_dec;
	if (absolute != DEVICE_PRIVATE_DATA->ao_absolute) {
		DEVICE_PRIVATE_DATA->ao_absolute = absolute;
		DEVICE_PRIVATE_DATA->ao_position_known = false;
		DEVICE_PRIVATE_DATA->ao_ra_state = DEVICE_PRIVATE_DATA->ao_dec_state = INDIGO_IDLE_STATE;
	}
	if (absolute) {
		DEVICE_PRIVATE_DATA->ao_max_ra = fmax(DEVICE_PRIVATE_DATA->ao_abs_west, DEVICE_PRIVATE_DATA->ao_abs_east);
		DEVICE_PRIVATE_DATA->ao_max_dec = fmax(DEVICE_PRIVATE_DATA->ao_abs_north, DEVICE_PRIVATE_DATA->ao_abs_south);
		DEVICE_PRIVATE_DATA->ao_quantum_ra = DEVICE_PRIVATE_DATA->ao_abs_quantum_ra;
		DEVICE_PRIVATE_DATA->ao_quantum_dec = DEVICE_PRIVATE_DATA->ao_abs_quantum_dec;
	}
}
```

In absolute mode `ao_max_*` and `ao_quantum_*` (the fields that `ao_move()`, `ao_travel_step()`, `ao_calibration_direction()` and `guide_ao()` read) carry the largest deflection of the axis and its step. A single absolute request is never larger than the range, so `ao_move()` keeps splitting correctly. In relative mode these fields are written only by the existing relative snoop code, exactly as today.

### 2.3 Snoop and delete handling

1. **`FILTER_AO_LIST` branch (3752-3756).** Inside the existing `!INDIGO_FILTER_AO_SELECTED` block, add `ao_rel_ra = ao_rel_dec = ao_abs_ra = ao_abs_dec = ao_absolute = false` (one statement). The block already sets the states IDLE and the position unknown.
2. **Relative branch (3757-3768).** Before the item loop add two statements: set `ao_rel_ra` or `ao_rel_dec` to true, then `ao_update_kind(device)`. The existing loop and the state assignment stay as they are. For a relative device `ao_update_kind()` never changes anything: `ao_absolute` stays false.
3. **New branch for `AO_ABS_GUIDE_RA` / `AO_ABS_GUIDE_DEC`**, after the relative branch:
   - set `ao_abs_ra` or `ao_abs_dec` to true;
   - for each item with `max > 0`, store it into the matching `ao_abs_west/east/north/south`, keeping the earlier value when an update carries no limits, like the relative branch;
   - store `step` of WEST/NORTH into `ao_abs_quantum_*`;
   - call `ao_update_kind(device)`;
   - only `if (ao_absolute)`, copy `property->state` into `ao_ra_state` / `ao_dec_state`.

   So a device that publishes both kinds never lets the absolute properties drive the states that the relative requests wait on.
4. **`agent_delete_property()` (4668-4675).** Inside `device == FILTER_CLIENT_CONTEXT->device`, call a new `ao_forget_property(device, property)` after the existing camera check. It clears the matching flag (all four flags for an empty name) and calls `ao_update_kind()`; for any other name it does nothing.

### 2.4 Cases

| Situation | Result |
| --- | --- |
| SX AO, CCD simulator: only `AO_GUIDE_*` | relative. The relative code is unchanged and `ao_absolute` stays false |
| SBIG: only `AO_ABS_GUIDE_*` | absolute |
| Both kinds published | relative (decision D1). The absolute limits are still stored but not used |
| Only one absolute property, no relative ones | not absolute. It falls back to today's behaviour, where requests to the missing relative property time out and calibration reports "AO does not report its range" |
| Properties deleted or defined at run time (reconnection, a driver redefining them) | the kind follows the published set. Each change of `ao_absolute` makes the position unknown, so the next AO process or guiding frame centres first. A reconnection of an absolute AO goes through delete (absolute → false) and define (false → absolute), so its position is always unknown afterwards |
| A new AO selected in the filter | the list goes BUSY (`!INDIGO_FILTER_AO_SELECTED`, flags cleared), the old copies are deleted and the new device's copies are defined. A selection change is refused while a process runs (`indigo_filter.c` 626-629) |

## 3. Command layer

### 3.1 Conventions

- **Sign.** + = west (RA) and north (Dec), as in `ao_directions` (2218-2223) and for the relative requests. A target `t > 0` is sent as `WEST = t, EAST = 0` (`NORTH = t, SOUTH = 0`); `t < 0` as `WEST = 0, EAST = -t`; `t == 0` as both zero, which centres that axis.
- **Range of an axis.** `[-ao_abs_east, ao_abs_west]` for RA and `[-ao_abs_south, ao_abs_north]` for Dec.
- **Kept deflection.** `ao_deflection_ra/dec` is the target of the last confirmed request since the last confirmed centre. It is valid only while `ao_position_known`.

### 3.2 New `ao_absolute_command()` (placed before `ao_command()` at 1492)

```c
#define AO_ABS_TOLERANCE (1e-6)  /* AO units by which a rounded absolute target may pass its item limit and still be sent, clamped */

/* One absolute AO request: the confirmed deflection plus units, + = west (RA) or north (Dec). A target outside the item
   limits is not sent; it is AO_LIMIT and leaves the deflection and the position as they are. An ALERT or a missing reply
   leaves the position unknown until the next confirmed centre, and without a known position no target is formed. */
static ao_result ao_absolute_command(indigo_device *device, bool ra, double units) {
	if (!DEVICE_PRIVATE_DATA->ao_position_known) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "AO_ABS_GUIDE_%s request of %g units without a known deflection", ra ? "RA" : "DEC", units);
		return AO_FAILED;
	}
	double *deflection = ra ? &DEVICE_PRIVATE_DATA->ao_deflection_ra : &DEVICE_PRIVATE_DATA->ao_deflection_dec;
	double quantum = ra ? DEVICE_PRIVATE_DATA->ao_quantum_ra : DEVICE_PRIVATE_DATA->ao_quantum_dec;
	double high = ra ? DEVICE_PRIVATE_DATA->ao_abs_west : DEVICE_PRIVATE_DATA->ao_abs_north;
	double low = -(ra ? DEVICE_PRIVATE_DATA->ao_abs_east : DEVICE_PRIVATE_DATA->ao_abs_south);
	double target = *deflection + units;
	if (quantum > 0) {
		target = quantum * round(target / quantum);
	}
	if (target > high + AO_ABS_TOLERANCE || target < low - AO_ABS_TOLERANCE) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "AO_ABS_GUIDE_%s target %g outside %g..%g not sent", ra ? "RA" : "DEC", target, low, high);
		return AO_LIMIT;
	}
	target = fmax(low, fmin(high, target));
	// ... wait while *state is BUSY (AO_MOVE_TIMEOUT), *state = BUSY, send, wait for the reply (AO_MOVE_TIMEOUT), as in ao_command()
	if (*state == INDIGO_OK_STATE) {
		*deflection = target;
		return AO_OK;
	}
	DEVICE_PRIVATE_DATA->ao_position_known = false;
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "AO_ABS_GUIDE_%s target %g %s", ra ? "RA" : "DEC", target, *state == INDIGO_ALERT_STATE ? "failed" : "not confirmed");
	return AO_FAILED;
}
```

The send is `indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, AO_ABS_GUIDE_RA_PROPERTY_NAME, 2, names, values)` with `names = { AO_ABS_GUIDE_WEST_ITEM_NAME, AO_ABS_GUIDE_EAST_ITEM_NAME }`, and the Dec equivalent with NORTH and SOUTH. `state` is `&ao_ra_state` or `&ao_dec_state`, the same fields as for relative requests, so `ao_center()` keeps waiting for, and clearing, a request left BUSY by a lost reply.

### 3.3 Edit to `ao_command()` (1492-1529)

Insert after the `units == 0` check (1497-1499):

```c
	if (DEVICE_PRIVATE_DATA->ao_absolute) {
		return ao_absolute_command(device, ra, units);
	}
```

The relative part below it is unchanged, byte for byte.

### 3.4 Edit to `ao_center()` (1555-1586)

Add `DEVICE_PRIVATE_DATA->ao_deflection_ra = DEVICE_PRIVATE_DATA->ao_deflection_dec = 0;` next to the offset reset at 1582-1584. `AO_RESET.CENTER` is the agent's reference for both kinds. `ao_request_center()` (1589-1594) is not changed: it already makes the position unknown, and the deflection is then not used until a confirmed centre.

### 3.5 Quantisation and remainder

- **Unchanged.** `guide_ao()` keeps quantising each correction with `ao_quantize()` and carrying the remainder (3407). Calibration points and travel search steps are already whole quanta (2227-2232, 2322-2328).
- **Targets stay on the grid.** For a whole-step device the kept deflection is a sum of whole steps, so the target is one too. The rounding in 3.2 only removes floating-point noise and never moves a target by more than that.
- **Fractional devices.** Corrections are rounded to 0.001 units as today. The deflection is the sum of the rounded corrections, and the 1e-6 tolerance covers its floating-point error against an integral limit.

### 3.6 Outcomes

| Outcome | Sent | Kept deflection | `ao_position_known` | Result |
| --- | --- | --- | --- | --- |
| OK | target | = target | unchanged (true) | `AO_OK` |
| Target outside the item range | nothing | unchanged | unchanged (true) | `AO_LIMIT` |
| Device ALERT | target | unchanged (last confirmed, no longer trusted) | false | `AO_FAILED` (decision D4) |
| No final state within `AO_MOVE_TIMEOUT` | target | unchanged | false | `AO_FAILED` |
| AO deselected or gone | nothing | unchanged | false (existing check at 1493-1496) | `AO_FAILED` |
| Position unknown when called | nothing | unchanged | false | `AO_FAILED` |
| `AO_RESET.CENTER` OK (`ao_center`) | AO_RESET | 0, 0 | true | – |
| `AO_RESET` not OK or not confirmed | AO_RESET | unchanged | false | – |

### 3.7 Functions not changed by the seam

`ao_move()`, `ao_quantize()`, `ao_axes()`, `ao_image_offset()`, `ao_calibrated()`, `ao_travel_used()`, `ao_offload_part()`, `update_ao_offset_stats()`, `ao_travel_step()`, `measure_ao_travel()`, `check_ao_travel_axis()`, `ao_calibration_direction()`, `calibrate_ao()`, `guide_ao()`, `ao_bump()`, `ao_bump_poll()`, `ao_request_center()` and the process functions.

## 4. Calibration with an absolute AO

- **Travel search, unchanged (`measure_ao_travel()`, decision D5).**
  - *Step.* The search step is 2 % of `ao_max_*`, which for an absolute AO is the larger item max of the axis (SBIG: 2 units).
  - *Requests.* After each centre the search sends targets ±step, ±2·step, and so on, each one confirmed by the device.
  - *End.* The first target beyond the item limit is not sent and returns `AO_LIMIT`. Since the target only grows, the next one does too, and the two consecutive results satisfy `AO_LIMIT_CONFIRMATIONS`.
  - *Result.* The travel is the confirmed steps times the step: the item limit of that direction, rounded down to whole search steps (SBIG: 100 in every direction, 50 confirmed requests per direction).
  - *Faults.* A device ALERT or a lost reply makes the search suspect, through `AO_FAILED`, and it is repeated as today. The device never produces a limit by an ALERT, because the agent never sends a target beyond the range.
  - *Asymmetric limits.* `check_ao_travel_axis()` re-measures, gets the same values and reports "AO travel is asymmetric", as for a relative AO with a real asymmetry.
- **Meaning of `AO_TRAVEL_*`.** Unchanged: the deflection from centre that the device confirmed in that direction. For an absolute AO it is at most the item max of that direction.
- **Linearity exposures, stored settings and centring: unchanged.**
  - *Linearity.* `ao_calibration_direction()` centres, so the deflection is 0, and moves to the points at 1/3, 2/3 and 3/3 of half the travel. Through `ao_move()` and `ao_command()` these become the targets ±p1, ±p2, ±p3.
  - *Fit.* The fit, the agreement test and the saved items (`AO_ANGLE`, `AO_SCALE_*`, `AO_TRAVEL_*`) are the same as for a relative AO.
  - *Exits.* The final `ao_center()` and the failure exit `ao_request_center()` work unchanged.
- **Reuse of a stored calibration.** A calibration made with one kind of device and reused with another is not detected, as is the case today between two relative devices. If `AO_TRAVEL_*` exceeds the item limits, guiding reports the refused correction (section 5).

## 5. Guiding with an absolute AO (AO only and Both; `guide_ao()` not edited)

- **Start.** `ao_center()` runs at the start (3286); its success makes the position known with deflection 0. `ao_offset_*` and the kept deflection then grow by the same confirmed amounts (3415-3416), so during guiding `AO_OFFSET_*` equals the kept deflection.
- **Corrections.** They are clamped to `AO_TRAVEL_*` before quantisation (3396-3406). With a calibration made on the same device the target therefore never leaves the item range, and the AO-only exhaustion message (3430-3437) works unchanged.
- **Travel statistics.** `AO_TRAVEL_*` statistics and the travel used come from `ao_offset_*` and `AO_TRAVEL_*` (1650-1655), unchanged.
- **Target outside the range.** This happens only with `AO_TRAVEL_*` above the item limits, for example a hand-edited or foreign calibration or limits that shrank. The correction is not sent and returns `AO_LIMIT`, and `guide_ao()` treats it like any failed AO move (3417-3423): "AO correction failed", position uncertain, centre on the next frame, and a stop unless continue-on-error is set (decision D2).
- **Mount offload (Both).** Unchanged.
  - *What it follows.* The smoothed position `ao_average_*`, restarted after a centre, an uncertain position, a dither or the first frame after a pulse (3450-3456); the threshold hysteresis; the cap at the actual position (`ao_offload_part`); the urgent branch at `AO_BUMP_URGENT` (3472-3476). All of these use `ao_offset_*`, which equals the confirmed deflection.
  - *Interaction with the AO.* The offload never commands the AO. It moves the star, and the next absolute targets follow through the ordinary corrections.
  - *Offload warning.* The warning that e08dbde3 adds in `guide_ao()` uses the travel used and the pulse results only, so it applies to both kinds without change. Its reset "when the AO position becomes uncertain" also covers the new causes of an unknown position (kind change in the snoop). The implementer checks that this reset keys on `ao_position_known` in `guide_ao()` and not on a specific call site.
- **Dithering, star loss, uncertain position and stopping.** Unchanged.
  - *Dithering.* With Both, the mount dithers while the AO holds and no AO request is sent. AO-only dither requests are rejected.
  - *Star loss.* `ao_capture_guiding_frame()` sends no AO request.
  - *Uncertain position.* `guide_ao()` centres and shifts the selection by `ao_image_offset(ao_offset)`, which for an absolute AO is the image jump of returning from the kept deflection to 0.
  - *Stopping.* The AO stays where it is; the next process centres.
- **Restoring the reference.**
  - *After `AO_RESET`.* `ao_center()` zeroes the kept deflection.
  - *After connection.* Every (re)definition flips the kind, so the position is unknown and the next process or frame centres.
  - *After a failed request.* The position is unknown, and the next guiding frame centres before any further target (decision D3).

## 6. Simulator support for tests

**What exists.** The CCD simulator publishes only the relative AO (1.6), and there is no absolute AO simulator. The tests need a device that publishes only `AO_ABS_GUIDE_*` with configurable limits and step, follows the SBIG contract (1.5) and moves the simulated image.

**Choice: an emulation in the test harness (decision D9).** It lives in `indigo_test/integration/test_agent_guider.c` and is built on the existing `ao_spy` (553-595), on the simulator's AO device. No shipped driver changes, so there is no `PROPERTIES.md` entry, version bump or Xcode change for the simulator.

**New helper `make_ao_absolute(west, east, north, south, step, keep_relative)`**, called after `connect_ao()` and before any process:

1. Unless `keep_relative`:
   - delete `AO_GUIDE_RA_PROPERTY` and `AO_GUIDE_DEC_PROPERTY` from the bus;
   - mark them `hidden = true` and `defined = true` in memory only. Hidden properties are never broadcast (1.3), and `defined` lets the simulator's own change handler accept the spy's internal relative requests;
   - raise their items' `max` to 1000, so one internal request carries any delta. The simulator's ±100 offset clamp stays.
2. Create `AO_ABS_GUIDE_RA` (EAST, WEST) and `AO_ABS_GUIDE_DEC` (NORTH, SOUTH) on the AO device, as in SBIG: items `min` 0, `max` as given, `step` as given.
3. Set `ao_abs_kept[2] = { 0 }` and `ao_abs_active = true`.
4. Wrap `ao_device->enumerate_properties` so that a re-enumeration defines the two properties first while connected, then calls the original.
5. Define the two properties.
6. Wait until the agent shows `AO_ABS_GUIDE_RA.WEST` and, unless `keep_relative`, no longer shows `AO_GUIDE_RA`.

**Spy additions, active while `ao_abs_active`:**

- **`AO_ABS_GUIDE_RA` / `AO_ABS_GUIDE_DEC` requests.**
  1. Record the raw item values in `ao_abs_raw[4]` (the largest value seen per direction, before clamping).
  2. `indigo_property_copy_values()` into the emulated property, which applies the framework clamp a real driver gets.
  3. Work out the target with SBIG precedence (WEST/NORTH > 0, else -EAST/-SOUTH, else 0). Record a new `EVENT_AO_ABS_RA` / `EVENT_AO_ABS_DEC` event whose value is the target.
  4. Apply the existing faults (`ao_timeout_once`, `ao_alert_once`, `ao_alert_at_move` through `ao_moves`). On a fault, reply BUSY or ALERT without moving.
  5. Otherwise publish BUSY. Set `delta = target - kept` and `kept = target`. Forward the relative request `{ WEST/NORTH: max(delta, 0), EAST/SOUTH: max(-delta, 0) }` through `ao_change`.
  6. Queue `ao_abs_ra_done` / `ao_abs_dec_done` with `indigo_execute_handler()`. It runs after the simulator's handler (FIFO, 1.3), clears the items and publishes OK, or ALERT if the simulator clamped.
- **`AO_RESET`.**
  1. Record the event and honour `ao_hold_request` as today.
  2. Publish `AO_RESET` BUSY. Forward a relative request of `-kept` on each axis with a non-zero kept deflection, and zero the kept deflection.
  3. Queue `ao_abs_reset_done`. It clears CENTER/UNJAM, publishes both absolute properties OK and then `AO_RESET` OK, in the SBIG order.

  The simulator's own `AO_RESET` handler is not used in this mode, so no `AO_RESET` OK can be published before the absolute properties settle (it would race with the agent's next request).
- **Disconnect.** A `CONNECTION` request to disconnect deletes the two properties before it is forwarded.
- **Helpers to remove and restore.** `remove_ao_absolute()` and `restore_ao_absolute()` delete and define the two properties at run time.
- **Cleanup.** The test's cleanup deletes and releases the emulated properties and restores `enumerate_properties` before the simulator is shut down.

The image geometry equals the relative case (the same signs and 1 px per unit), so `AO_AGENT_ANGLE`, `AO_SELECTION_RADIUS`, `preset_ao_calibration()` and `preset_guider_calibration()` apply unchanged.

## 7. Permitted edits

### 7.1 `indigo_drivers/agent_guider/indigo_agent_guider.c`

| # | Where | Edit |
| --- | --- | --- |
| 1 | 28 | `DRIVER_VERSION` one above the value on master when implementation starts: 0x0300003A today, 0x0300003B if e08dbde3 has landed with 0x0300003A |
| 2 | constants 87-102 | `AO_ABS_TOLERANCE` |
| 3 | private data 418-430 | the fields of 2.1 |
| 4 | before 1492 | new `ao_absolute_command()` (3.2) |
| 5 | `ao_command()` after 1499 | the three-line branch (3.3) |
| 6 | `ao_center()` 1582-1584 | the kept deflection reset (3.4) |
| 7 | before 3690 | new `ao_update_kind()` and `ao_forget_property()` |
| 8 | `snoop_changes()` 3752-3771 | the edits of 2.3 items 1-3 |
| 9 | `agent_delete_property()` 4668-4675 | the call of 2.3 item 4 |

No new property, item, message or log column.

### 7.2 Other files

- `indigo_test/integration/test_agent_guider.c`: the harness of section 6 and the cases of section 8.
  - The `position_lost()` helper (3757-3787) also counts `EVENT_AO_ABS_*` as AO moves. Those events never occur in the relative cases, so their behaviour is unchanged.
  - New cases are appended to `tests[]` with names that start with "AO ", which gives them the 240 s alarm (4068).
- `indigo_docs/PROPERTIES.md`: section 9.
- Run record written by `tools/run_driver_test.py agent_guider` (`README.md` `## Testing` and `TEST_SUMMARY.md`) and nothing else in any README.

No new repository files, so `project.pbxproj` does not change.

### 7.3 Must not change

- `pulse_guide()` (1401), `calibrate()` (1939), `guide()` (2584), `capture_and_process_frame()` (1092) and `guide_and_capture_frame()` (1737): byte-identical, nothing extracted or shared.
- `guide_ao()`, `calibrate_ao()`, `measure_ao_travel()`, `check_ao_travel_axis()`, `ao_calibration_direction()`, `ao_move()` and the other functions of 3.7.
- The relative part of `ao_command()`.
- `indigo_drivers/ccd_sbig/` (its worktree belongs to 6aa32d90), `indigo_drivers/ccd_simulator/`, `indigo_drivers/ao_sx/`, `indigo_libs/` (including `indigo_ao_driver.c` and `indigo_names.h`), `indigo_tools/indigo_generator`, and the off-limits drivers.
- The e08dbde3 worktree.

## 8. Test plan (`make -C indigo_test test-agent-guider`, simulator only)

Shared settings for the absolute cases:
- `ao_only()` or `ao_both()`, then `make_ao_absolute(...)`;
- limits 100 in every direction and step 0, unless stated otherwise;
- `preset_ao_calibration(100)` where guiding is started without a calibration.

"Fails against" names an implementation variant the case must reject.

| Case | What it proves | Main settings and assertions | Fails against |
| --- | --- | --- | --- |
| `AO absolute calibration and guiding` | an absolute AO calibrates and guides (AO only) | CALIBRATION_AND_GUIDING reaches guiding frame 4 within `AO_CALIBRATION_TIME`; AO_TRAVEL_* = 100; AO_ANGLE ≈ `AO_AGENT_ANGLE` ±1°; AO_SCALE_RA ≈ 1 ±3 %; ABS events > 0; every `ao_abs_raw` ≤ 100; START BUSY | master (calibration fails with "AO does not report its range") |
| `AO absolute travel from item limits` | travel ends at the item limit without relying on a device ALERT; the deflection restarts at every centre | limits W 60, E 48, N 80, S 40 (multiples of the search steps 1.2 and 1.6); CALIBRATION OK; AO_TRAVEL_WEST/EAST/NORTH/SOUTH = 60/48/80/40 ±1e-6; `ao_abs_raw` ≤ the limit of each direction; "AO travel is asymmetric" seen for Dec; the first ABS event after each AO_RESET of the search is ± one search step | sending beyond the limit and waiting for an ALERT ("AO travel limit not found" or raw > limit); clamping to the limit and sending (no limit is ever found); not zeroing the deflection on a centre (first target ≠ ± step) |
| `AO absolute targets follow the corrections` | each target is the kept deflection plus the correction, and drift is held | guiding; 5 s W and 3 s N pulses to the simulator guider (as `ao_only_reduces_drift`); within 10 frames \|DRIFT_X\|, \|DRIFT_Y\| < 0.5 px and `ao_offset_px()` ≈ injected ±0.5; after abort the last ABS target per axis = AO_OFFSET_* ±1e-3 | sending the correction itself as the target; sending the deflection without the correction |
| `AO absolute whole-step targets` | the step of the absolute items is honoured | step 1; IMAGE_RA_OFFSET 5.3 (as `ao_whole_step_commands`); every ABS target and AO_OFFSET_* integral; drift < 1 px | not snooping the absolute `step` (fractional targets) |
| `AO absolute travel exhausted` | the AO_TRAVEL clamp maps to targets | preset travel 10; IMAGE_RA_OFFSET 15; exhaustion message; AO_TRAVEL_RA or _DEC statistic 100; every ABS target \|v\| ≤ 10; START BUSY | targets formed from anything other than the confirmed deflection |
| `AO absolute target outside the range not sent` | an out-of-range correction is refused, not clamped by the framework | limits 30, preset travel 100; IMAGE_RA_OFFSET raised in 10 px steps every 2 frames up to 60; "AO correction failed"; every `ao_abs_raw` ≤ 30; the next AO event after the last ABS event before the failure is AO_RESET; START BUSY (continue on error, the default) | sending the target (raw > 30); clamping and reporting OK (no failure message, AO_OFFSET > 30) |
| `AO absolute position lost after a failed request` | ALERT and a lost reply make the position unknown; the reference is restored by a centre | guiding; `position_lost(&ao_timeout_once, 5)` and `position_lost(&ao_alert_once, 10)` with ABS events; then after 3 frames the last ABS target per axis = AO_OFFSET_* ±1e-3 | keeping the pre-failure deflection or taking the unconfirmed target as reached (target ≠ offset); correcting before a centre (next AO event is not AO_RESET) |
| `AO absolute both mount offload` | the mount offload works with an absolute AO | `ao_both()`, preset guider and AO calibration, as `ao_both_bump_offload`; offload pulses sent; travel used falls below half the threshold within 60 s; last ABS target per axis = AO_OFFSET_* ±1e-3 | kept deflection diverging from AO_OFFSET when pulses move the star |
| `AO absolute and relative published drives relative` | a device with both kinds keeps the relative path (D1) | `make_ao_absolute(..., keep_relative = true)`; guiding with IMAGE_RA_OFFSET 5; relative EVENT_AO_RA/DEC > 0 and no EVENT_AO_ABS_* | preferring the absolute properties |
| `AO absolute properties removed and defined again` | a run-time change of the published kind makes the position unknown and a re-definition is picked up | guiding; `remove_ao_absolute()`, IMAGE_RA_OFFSET 5; "AO position is uncertain, centring the AO" appears before "AO correction failed"; no ABS event after the removal; abort; `restore_ao_absolute()`; GUIDING reaches 3 frames; the first AO event of that run is AO_RESET and ABS events follow | not resetting the position on a kind change (failure message first); not picking up the new definition (no ABS events) |

**Regression for relative AO devices.**
- *Existing cases.* Every existing case passes unchanged, including all "AO ..." cases: travel search counts, the isolated-ALERT case, the exposure pattern, whole-step commands, offload and disconnect. They run the same relative code; only the snoop bookkeeping is added, and it keeps `ao_absolute` false.
- *Untouched functions.* `git diff` shows no hunk inside the functions of 7.3.

**Wider checks.** The suites `test_agent_guider_cleanup`, `test_agent_imager_guider_mount`, `test_agent_imager` and `test_agent_scripting_sequencer` that drive the Guider Agent are run once. The final recorded run is `python3 tools/run_driver_test.py agent_guider`, as a non-interactive simulator run.

## 9. Documentation, risks, gaps

### 9.1 `indigo_docs/PROPERTIES.md`

- **547 (filter AO paragraph).** "so `AO_GUIDE_DEC`, `AO_GUIDE_RA` and `AO_RESET` keep their standard names" becomes "so `AO_GUIDE_DEC`, `AO_GUIDE_RA`, `AO_ABS_GUIDE_DEC`, `AO_ABS_GUIDE_RA` and `AO_RESET` keep their standard names".
- **622 (`AGENT_GUIDER_SETTINGS` comment).** After "AO_TRAVEL_* in AO units from centre" add ", for an absolute-deflection AO at most the item maximum of that direction".
- **634 (agent AO paragraph).** After the sentence ending "the mount takes over the AO displacement.", insert:

  > An AO that publishes `AO_GUIDE_RA` and `AO_GUIDE_DEC` is driven with relative requests. An AO that publishes `AO_ABS_GUIDE_RA` and `AO_ABS_GUIDE_DEC` and neither relative property is driven with absolute targets: the agent keeps the deflection the device confirmed on each axis since the last confirmed `AO_RESET` `CENTER` and sends that deflection plus each correction; a device that publishes both kinds is driven with the relative properties. A target beyond the item maximum of its direction is not sent and ends the travel search, so the measured `AO_TRAVEL_*` of such an AO is its item range in whole search steps. In guiding a target outside the range, a failed or an unconfirmed request is a failed AO correction, and the AO is centred before the next one; a change of the published properties, such as a reconnection, also leaves the AO position uncertain until it is centred.

- **1139 (SBIG section).** Remove the sentence "The Guider Agent does not drive `AO_ABS_GUIDE_DEC` / `AO_ABS_GUIDE_RA` yet." (decision D10).

No property or item is added or removed. `indigo_drivers/agent_guider/README.md` does not describe the AO and is not changed.

### 9.2 Risks

- **Concurrent edits.** e08dbde3 edits `guide_ao()`, `DRIVER_VERSION`, PROPERTIES.md 634 and `tests[]`; 6aa32d90 edits the SBIG section of PROPERTIES.md.
  - Implementation starts after e08dbde3 has landed, on a worktree from the master of that moment.
  - This ticket does not touch `guide_ao()`. Its PROPERTIES.md edits are single sentences that are re-applied on top of whatever wording has landed.
- **External `AO_RESET`.** A client pressing `AO_RESET` during guiding is not detected (D8). An absolute AO then returns to the kept deflection with the next correction, whereas a relative one keeps a wrong offset, as today.
- **Test emulation.** The emulation sets `defined` on hidden simulator properties in memory, which is test-only coupling to framework behaviour (1.3). If the framework changes, the harness breaks visibly; it cannot pass silently.
- **Calibration time.** The travel search sends about 200 short requests on an absolute AO, as for a relative one. On SBIG each is one `CC_AO_TIP_TILT`.

### 9.3 Hardware-only gaps

These are recorded in the ticket and not covered:
- the real SBIG AO-7/AO-8 response, linearity and settling time after a tip-tilt command (the agent exposes right after OK);
- SDK failures in practice;
- centre repeatability;
- the migrated SBIG driver (6aa32d90) against real hardware;
- seeing-limited tolerances and the offload on a real mount.

### 9.4 Cannot be decided from the repository

- whether absolute devices other than SBIG exist with item `min` > 0, asymmetric limits or a different EAST/WEST step;
- whether any absolute AO needs a settling delay after a request;
- whether the migrated SBIG driver will keep the exact reply order of 1.5. The agent depends only on the final states.

## 10. Decisions taken on the owner's behalf

**D1. Telling the kinds apart; a device that publishes both.**
- *Options:* (a) decide per axis; (b) prefer the absolute properties; (c) refuse AO processes; (d) prefer the relative properties.
- *Chosen:* (d). Absolute only when both `AO_ABS_GUIDE_*` are published and no `AO_GUIDE_*`.
- *Rationale:* Anything that publishes `AO_GUIDE_*` runs exactly today's code, which satisfies "no behaviour change for relative devices" by construction. The documented contract says an absolute AO hides the relative properties, so a device publishing both is non-conforming, and the existing behaviour is the safest one for it. Per-axis mixing would need a second state machine for an imaginary device.

**D2. A correction that would leave the range.**
- *Options:* (a) clamp the target to the limit and report success; (b) send it and let the framework clamp silently; (c) do not send it and report `AO_LIMIT`.
- *Chosen:* (c).
- *Rationale:* (a) and (b) leave the device at a deflection the agent did not account for, because `guide_ao()` adds the requested amount to `ao_offset`; fixing that would mean editing `guide_ao()`. (c) never lets the kept deflection lie. It is exactly the limit signal the unchanged travel search needs. In guiding it only occurs with a calibration whose travel exceeds the device's range, and there the existing failed-correction path (message, centre) makes the misconfiguration visible.

**D3. A failed or unconfirmed request and the kept deflection.**
- *Options:* (a) assume the unsent or unconfirmed target was reached; (b) re-send the kept deflection to restore the position; (c) keep the last confirmed deflection as untrusted, make the position unknown, form no target until a confirmed centre.
- *Chosen:* (c).
- *Rationale:* The SBIG driver updates its own deflection even when the SDK fails (1.5), so after an ALERT nothing is known. (b) would avoid one image jump, but it would trust a device that just failed and add a second recovery path that relative devices lack. (c) restores the reference with `AO_RESET.CENTER`, as the ticket asks, and reuses the existing uncertain-position handling of `guide_ao()`.

**D4. A device ALERT on an absolute request.**
- *Options:* (a) `AO_LIMIT`; (b) `AO_FAILED`.
- *Chosen:* (b).
- *Rationale:* For an absolute AO the agent never sends a target beyond the range, so an ALERT is a device failure, not a limit. Reporting it as a failure makes the travel search treat it as suspect and repeat it instead of counting it towards a limit. Guiding and calibration treat both results the same way.

**D5. Travel measurement.**
- *Options:* (a) read `AO_TRAVEL_*` from the item limits without moving; (b) keep the stepwise search, with the agent-side refusal as the limit.
- *Chosen:* (b).
- *Rationale:* It leaves `calibrate_ao()`, `measure_ao_travel()` and `check_ao_travel_axis()` unedited, and `AO_TRAVEL_*` keeps a single meaning: the range the device confirmed. It also exercises the whole range once per direction before guiding relies on it. The cost is about 200 fast requests per calibration. (a) remains a later optimisation.

**D6. Fit with the mount offload (cce80b63, e08dbde3).**
- *Options:* (a) feed the offload from a separate absolute position; (b) leave it on `ao_offset_*`.
- *Chosen:* (b). The offload, its smoothing, cap, urgent branch and warning stay as they are and keep using `ao_offset_*`.
- *Rationale:* During guiding `ao_offset_*` equals the confirmed deflection (section 5), so the offload already uses the AO position. Nothing in `guide_ao()` needs to change, which also avoids conflicts with e08dbde3.

**D7. Run-time changes of the published properties.**
- *Options:* (a) keep the position when the same kind is redefined; (b) make the position unknown on every change of the kind, which a reconnection always causes.
- *Chosen:* (b).
- *Rationale:* After a reconnection or a redefinition the deflection is not guaranteed (1.7), and the only reference the agent can trust is a confirmed centre.

**D8. An `AO_RESET` sent by another client.**
- *Options:* (a) detect it and re-centre the agent's accounting; (b) do not detect it.
- *Chosen:* (b).
- *Rationale:* This is the relative behaviour today, and detecting it would need request ownership tracking that is outside the ticket. An absolute AO recovers by itself with the next target.

**D9. Simulating an absolute AO for the tests.**
- *Options:* (a) change the shipped CCD simulator; (b) emulate it in the test harness on top of the simulator's relative AO.
- *Chosen:* (b).
- *Rationale:* (a) would need a new `X_` property or device, a version bump, regeneration, PROPERTIES.md and simulator tests. (b) changes no shipped driver, follows the SBIG contract exactly and reuses the existing fault injection and image geometry.

**D10. The stale SBIG sentence.**
- *Options:* (a) leave it to 6aa32d90; (b) remove it here.
- *Chosen:* (b). Remove "The Guider Agent does not drive `AO_ABS_GUIDE_DEC` / `AO_ABS_GUIDE_RA` yet." from the SBIG section here, and re-apply it on whatever wording 6aa32d90 has landed. No other SBIG text changes.
- *Rationale:* Leaving it would be wrong as soon as this ticket lands.

**D11. No new agent properties, messages or log columns.**
- *Chosen:* none are added.
- *Rationale:* `AO_OFFSET_*` already shows the kept deflection during guiding, and the existing messages describe every outcome. A visible kind indicator would be a scope expansion.

**D12. Item metadata.**
- *Chosen:*
  - item `min` is ignored, because the standard's all-zero centre implies 0;
  - the step is taken from WEST and NORTH, as for relative devices;
  - a rounded target up to 1e-6 units past a limit is sent clamped to it, so floating-point sums of 0.001-unit corrections never refuse a correction that is exactly at the travel.
- *Rationale:* These keep the absolute path consistent with the relative one and with the published contract.
