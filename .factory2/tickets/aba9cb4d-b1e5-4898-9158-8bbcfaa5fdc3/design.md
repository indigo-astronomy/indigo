# Design: Guider Agent streaming acquisition and dark frame subtraction

Ticket: aba9cb4d-b1e5-4898-9158-8bbcfaa5fdc3

This document proposes how the Guider Agent acquires guide frames from a camera
stream (`CCD_STREAMING`) instead of single exposures, and how it removes
fixed-pattern sensor defects (hot and warm pixels) with a master dark or a
defect map before star detection and drift measurement. It also covers the CCD
simulator changes needed to test the feature, documentation, versions and the
test plan. Decisions that need the owner are collected in the last section;
every one has a recommendation. Line numbers refer to the files as of commit
544259471.

Abbreviations: "agent" = `indigo_drivers/agent_guider/indigo_agent_guider.c`;
"ccd" = `indigo_libs/indigo_ccd_driver.c`; "raw" = `indigo_libs/indigo_raw_utils.c`;
"sim" = `indigo_drivers/ccd_simulator/indigo_ccd_simulator.c` (generated) and
"sim.driver" = its generator input `indigo_ccd_simulator.driver`;
"test" = `indigo_test/integration/test_agent_guider.c`.

## 1. Current state (verified)

### 1.1 Frame acquisition

- `capture_frame()` (agent 933-1020) starts every frame by changing
  `CCD_EXPOSURE`, then polls the snooped `exposure_state` every 1 ms until BUSY
  (bounded by `BUSY_TIMEOUT`), then sleeps 200 ms / 10 ms while BUSY, and finally
  takes the copy left by `agent_update_property()`. When no copy exists it
  downloads the BLOB from `last_image_url` (agent 974-982). It retries up to 3
  times, validates the RAW header (983-1008) and equalizes Bayer data
  (1012-1015).
- The copy is made in `agent_update_property()` (agent 4966-4990) under
  `pthread_mutex_trylock(&last_image_mutex)`; when the lock is held by the
  worker, the frame is silently dropped (agent 4972). With single exposures this
  is harmless because the worker waits for the next state change; with a stream
  it would lose frames unpredictably.
- Per-frame overhead with single exposures: one property round trip to start the
  exposure, exposure start latency of the camera, the 1 ms / 10 ms polling
  granularity, readout, upload and the agent's processing. In streaming mode the
  camera exposes the next frame while the agent processes the current one.
- `preview_1_process` (agent 1809-1837) and `preview_process` (1839-1866) save
  and restore `CCD_UPLOAD_MODE`=CLIENT and `CCD_IMAGE_FORMAT`=RAW with
  `indigo_save_switch_state()`; guiding and calibration rely on the same
  settings.
- `abort_process()` (agent 3937-3939) only sends `CCD_ABORT_EXPOSURE`. The CCD
  base driver aborts streaming through the same property: ccd 566-574 handles
  `CCD_STREAMING` BUSY, and the simulator's abort turns `CCD_STREAMING` ALERT.
- `snoop_changes()` (agent 3979-4084) tracks `CCD_EXPOSURE` state/remaining time,
  `CCD_FRAME` (3997-4031) and guider/AO states. `CCD_STREAMING`,
  `CCD_STREAMING_SETTINGS`, `CCD_FRAME_TYPE`, `CCD_TEMPERATURE` and `CCD_MODE` are
  not snooped today. `agent_delete_property()` (agent 5020+) clears `has_camera`
  when `CCD_EXPOSURE` disappears.

### 1.2 Streaming in the CCD framework

- `CCD_STREAMING` (ccd 266-281) has items `EXPOSURE` (0-10000 s) and `COUNT`
  (-1 = unlimited, default -1) and is hidden by default; drivers that support
  streaming unhide it. The simulator unhides it for all its cameras (sim 1020).
- Each streamed frame goes through `indigo_process_image()`; for upload mode
  CLIENT it publishes `CCD_IMAGE` OK with `blob.value` set (ccd 2505-2523). RAW
  stays RAW in streaming.
- `CCD_STREAMING_SETTINGS.UPDATE_LIMIT` (fps) sets `device->dont_update` and
  suppresses `CCD_IMAGE` updates above the limit (ccd 1906-1930). The agent must
  not run with a limit lower than its frame rate, or it will see gaps.
- The simulator rejects `CCD_EXPOSURE` while `CCD_STREAMING` is BUSY and vice
  versa (sim 1376-1384). `streaming_finalizer` (sim 908-940) advances the deadline
  by the exposure, creates the frame at the end, decrements `COUNT` and ends OK
  at zero; abort ends ALERT (sim 963+).
- The Imager Agent already drives streams: `streaming_batch()` (indigo_agent_imager.c
  1704-1735) changes `CCD_STREAMING` EXPOSURE+COUNT, waits for BUSY within
  `BUSY_TIMEOUT` and polls 20 ms; it snoops `CCD_STREAMING` (3721-3733) and turns
  ALERT when the property is deleted (4145-4147). The guider design reuses this
  pattern.

### 1.3 AO and mount corrections

- `guide_ao()` (agent 3441-3790) moves the AO synchronously: `ao_move()`
  (agent 1682) / `ao_command()` (1639-1679) wait up to `AO_MOVE_TIMEOUT` (5 s)
  for the AO request to complete. Mount offload pulses are non-blocking
  (`ao_bump` 1515-1533, `ao_bump_poll` 1543-1568); `bump_next_frame = ao_frames + 1`
  identifies the first frame exposed entirely after a pulse.
- `guide()` (agent 2760-3233) for GUIDER output sends `pulse_guide()`
  (agent 1483-1511), which blocks for the pulse duration and then polls the
  guider state, and waits `DELAY` (3174-3195) before the next exposure.
  `nominal_guide_cycle_time` (2723-2758) uses exposure + delay as the controller
  time step.
- Consequence for streaming: a frame whose exposure overlaps an AO move or a
  mount pulse contains a smeared star and a wrong position. Single exposures avoid
  that by construction; a stream does not.

### 1.4 Hot and warm pixels in the current pipeline

- `clear_hot_pixel_16/8` (raw 241-300) replaces a pixel with the median of its
  diagonal 3x3 neighbours only when it is the maximum and more than twice the
  second maximum, in absolute ADU. With a background of 500 ADU a warm pixel of
  900 ADU is not removed. A 2x2 cluster is not removed either, because its
  diagonal neighbour is part of the cluster. It is used in the selection digest
  (raw 709/723, 815/828) and in the donuts digest (around raw 1283/1293). The
  centroid digest (raw 914-990) has no hot pixel filter.
- Star detection (`indigo_find_stars_precise_threshold`, raw 2681+) requires a
  local maximum above the cell median + 4.5 sigma and at least 6 of 8 neighbours
  above the local background + 5 sigma (raw 2941), then refines the position with
  the selection digest and rejects HFD <= 1.5 (raw 2997-3019). Isolated and 2x2
  hot pixels are therefore already rejected as stars; 3x3 warm clusters and
  amp-glow areas are not.
- Correction to the coordinator note: the main measurable damage of warm pixels
  is not false star detection but (a) bias of the selection/centroid digest when
  a warm pixel lies inside the selection radius or in the centroid frame, and
  (b) the donuts FFT correlation, where a fixed pattern correlates at zero shift
  and pulls the measured drift toward zero. Tests must target these paths.
- The simulator's hot pixels are 0xFFFF at fixed positions drawn at attach
  (sim 1051-1054), mapped through bin and frame (sim 854-874); they appear in all
  frame types, independent of exposure. Noise (`IMAGE_NOISE_FIX` default 500,
  `IMAGE_NOISE_VAR` default 100) is added independently of exposure (sim 843-848).
  There are no warm pixels with exposure-dependent level.

### 1.5 Subframes

ROI already exists: `AGENT_GUIDER_SELECTION.SUBFRAME` (agent 4273) makes
`select_subframe()` (agent 1399-1453) set `CCD_FRAME` to a 32-pixel-aligned window
around the star and `restore_subframe()` (1455-1481) restore it. No new ROI work
is needed; darks must however be cropped to whatever `CCD_FRAME` and `CCD_BIN`
are in effect (`frame[]`, `bin_x`, `bin_y` are already tracked in the private
data, agent 351-453, and updated in snoop_changes 3997-4031).

## 2. Properties: existing ones extended, no new property

Owner rule: no new property unless absolutely necessary. Every control below is
an item appended to an existing guider agent property, so existing item indices,
config files and clients stay valid. No new property remains in this design.
Item names go into `indigo_libs/indigo/indigo_names.h` next to the other guider
agent names (around lines 1125-1360).

| Need | Where | Why it fits |
| --- | --- | --- |
| Streaming on/off | `AGENT_PROCESS_FEATURES` item | Persistent boolean process option, like the 8 existing items |
| Frames skipped after correction | `AGENT_GUIDER_SETTINGS` item | Persistent numeric guiding parameter |
| Dark frame count | `AGENT_GUIDER_SETTINGS` item | Persistent numeric parameter |
| Apply dark (subtract / defect map) | `AGENT_PROCESS_FEATURES` items | Persistent boolean options |
| Capture dark | `AGENT_START_PROCESS` item `CAPTURE_DARK` | It is a process |
| Clear dark | `AGENT_START_PROCESS` item `CLEAR_DARK` | Instant action, same pattern as `CLEAR_SELECTION` (agent 3905-3912) |
| Dark state and description | No item: `CAPTURE_DARK` ends with a message describing the master; a start of any frame-analysing process with an unusable dark fails with a message naming the reason | Owner decisions |
| Cover request for cameras without DARK | No property: `indigo_send_message()` (indigo_bus.h:580) plus a private flag | Owner decision |
| Stream stall timeout | No property: `#define STREAM_FRAME_TIMEOUT 10` next to `BUSY_TIMEOUT` | Not a user setting |
| Defect threshold | No property: `#define DARK_DEFECT_SIGMA 5` | Exposing it is Q16 |

### 2.1 `AGENT_PROCESS_FEATURES` (switch, ANY_OF_MANY, items 0-7 at agent 323-331)

Appended items (count 8 -> 11 at the init, agent 4174):

| Index | Item | Label | Default |
| --- | --- | --- | --- |
| 8 | `USE_STREAMING` | Guide from camera stream | off |
| 9 | `SUBTRACT_DARK` | Subtract dark frame | off |
| 10 | `USE_DARK_DEFECT_MAP` | Use dark frame as defect map | off |

Verified semantics of the existing property:

- Persistence: saved by `save_config()` (agent 533) and restored at attach by
  `indigo_load_properties()` (agent 4385) through the same change handler. The
  new items are restored as saved; no validation happens there (owner decision,
  see the dark items below).
- Reset: agent 3923 is `factory_reset()`, run only by the `RESET` item of
  `AGENT_START_PROCESS` (agent 4719-4722), not at every process start. It resets
  the new items to their defaults (off). No process start touches
  `AGENT_PROCESS_FEATURES`.
- Defaults off keep existing behaviour and tests unchanged.
- Busy guard: the change handler (agent 4815-4841) has none; features can be
  changed while a process runs. It enforces mutual exclusion between items by
  comparing old and new values (4817-4837). The new items:
  - `SUBTRACT_DARK` and `USE_DARK_DEFECT_MAP` are mutually exclusive, using the
    same old/new comparison (the only change to this handler). Both off = master
    kept but not applied. Owner decision: they are always accepted, also on
    config restore; there is no refusal and no automatic turn-off. Starting
    any process that analyses frames fails when the selected item has no
    usable master (section 4.4).
  - `USE_STREAMING` needs no handler code. It is read when the acquisition hook
    decides whether to stream (section 3.2), so a change during a run takes
    effect at the next frame request that starts or stops a stream; in practice
    the hook re-checks only at stream start, so a change applies to the next
    process (Q15).
- `USE_STREAMING` is a request; it is used only where section 3.1 says so and
  only when the camera publishes a visible `CCD_STREAMING`. Otherwise the agent
  falls back to single exposures and says so once per process.

### 2.2 `AGENT_GUIDER_SETTINGS` (number, 53 items, last `AO_BUMP_THRESHOLD` at agent 215)

Appended items (indices 53, 54):

| Item | Label | Range | Default | Meaning |
| --- | --- | --- | --- | --- |
| `STREAM_SKIP_FRAMES` | Frames skipped after correction | 0-10, step 1 | 1 | Frames discarded after a correction completes, in addition to frames that started before it completed (section 3.4) |
| `DARK_FRAMES` | Dark frames | 1-100, step 1 | 10 | Frames combined into the master (per-pixel median) |

The settings handler (agent 4618-4632) is not changed: the new items are
declared with step 1 and the framework validates the step before the handler
runs (root AGENTS.md, C conventions), so the explicit rounding of older items
(4621-4623) is not extended. Changes are saved and reset like the other items
(agent 522, 3924).
`DARK_FRAMES` changes do not invalidate an existing master.

### 2.3 `AGENT_START_PROCESS` (switch, AT_MOST_ONE, items 0-6 at agent 145-152, count 7 at 4156)

Appended items (count 7 -> 9):

| Index | Item | Label |
| --- | --- | --- |
| 7 | `CAPTURE_DARK` (`AGENT_GUIDER_START_CAPTURE_DARK_ITEM_NAME`) | Capture dark frame |
| 8 | `CLEAR_DARK` (`AGENT_GUIDER_START_CLEAR_DARK_ITEM_NAME`) | Clear dark frame |

- `CAPTURE_DARK` needs a selected camera and is dispatched in the camera branch
  of the start handler (agent 4729-4739); the "No guider camera is selected"
  branch (4740-4743) also clears the new item.
- `CLEAR_DARK` is dispatched next to `CLEAR_SELECTION` (agent 4725) and does not
  need a camera: it frees the master and defect map, removes the persisted file
  (section 4.2) and ends OK immediately. The dark feature items keep their state; a
  later start of a frame-analysing process then fails as in section 4.4.
- The cover-request flag (section 4.1) is reset in the start handler whenever an
  item other than `CAPTURE_DARK` is started (including `RESET`,
  `CLEAR_SELECTION` and `CLEAR_DARK`).

### 2.4 `AGENT_GUIDER_STATS` (number, RO, 37 items, last `AO_TRAVEL_DEC` at agent 291, init 4297)

One appended item (index 37):

| Item | Meaning |
| --- | --- |
| `SKIPPED_FRAMES` | Stream frames discarded in the current process (reset at process start with the other counters, agent 1813, 1842, 2098) |

Kept because it is the only way for the user (and the tests) to see what
`STREAM_SKIP_FRAMES` costs; without it the effect of the setting is invisible.
Alternative: log only (Q20).

No dark items. The master description (exposure, binning, frames,
temperature, defect count) is needed at two moments only, after capture and when
a start fails because the dark does not match, and both carry a message with it.
Dropped as not clearly useful as live values (owner rule: no new items unless
necessary).

## 3. Streaming acquisition

Owner constraint: the calibration and guiding code is well debugged and must not
change. Streaming is therefore a separate acquisition path behind one dispatch at
the point where every process obtains a frame. With `USE_STREAMING` off the
single-exposure path, including `capture_frame()`'s polling, the `trylock`
hand-off in `agent_update_property()`, `bump_next_frame`, the calibration and
guiding state machines and the controllers, behaves exactly as today. The
earlier proposal to replace polling and `trylock` for all paths is withdrawn.

### 3.1 Where streaming is used

Recommendation (Q1): streaming is used in the guiding phase when the output is
`AO` or `BOTH` and `AGENT_PROCESS_FEATURES.USE_STREAMING` is on. For `GUIDER`
output frames stay single exposures, because every mount correction is a
blocking pulse plus `DELAY` (agent 3065, 3174-3195) and the PI controller step
assumes exposure + delay (agent 2723-2758).

| Process | Acquisition |
| --- | --- |
| `PREVIEW_1` | Single exposure always |
| `PREVIEW` | Stream when `USE_STREAMING` is on (Q3); no skip logic |
| `CALIBRATION` (mount and AO) | Single exposures always |
| `CALIBRATION_AND_GUIDING` | Calibration single; guiding phase as `GUIDING` |
| `GUIDING`, output AO/BOTH | Stream |
| `GUIDING`, output GUIDER | Single exposures (Q1 alternative: stream as well) |
| `CAPTURE_DARK` | Single exposures (calls the single-exposure function directly) |
| Find stars (agent 3886) | Single exposure |

The hook decides from state the existing code already publishes, without
changing it: `AGENT_START_PROCESS` items (`PREVIEW`, `GUIDING`,
`CALIBRATION_AND_GUIDING`), `AGENT_GUIDER_STATS.PHASE` ==
`INDIGO_GUIDER_PHASE_GUIDING` (set by `guide()` at agent 2774 and `guide_ao()` at
3457, never during calibration phases), and the `AGENT_GUIDER_OUTPUT` items.

### 3.2 The acquisition hook

All frame requests of all processes go through `capture_frame()`: call sites at
agent 1164, 1176, 1474, 1821, 1850, 1918, 2876, 3290, 3890, and indirectly
`capture_and_process_frame()` (1174) used by calibration (2517), `guide()`
(2830, 2862) and `ao_capture_guiding_frame()` (3244, 3276). This is the single
point for both features:

```c
static bool capture_single_frame(indigo_device *device) {
	/* body of today's capture_frame(), unchanged */
}

static bool capture_frame(indigo_device *device) {
	bool result = stream_wanted(device) ? stream_capture_frame(device) : (stream_stop_if_running(device), capture_single_frame(device));
	if (result) {
		dark_apply(device);
	}
	return result;
}
```

(The final code keeps the INDIGO formatting rules; the sketch only shows the
structure.) The existing function is renamed, its body is untouched; none of the
call sites change. With `USE_STREAMING` off `stream_wanted()` is false and
`stream_stop_if_running()` returns at once, so the path is today's
`capture_frame()` plus `dark_apply()`, which returns at once when both dark items
are off.

### 3.3 Frame hand-off for the stream (alongside the existing one)

New fields in the private data (agent 351-453): a stream slot (buffer, size,
URL, sequence number, arrival time from `indigo_monotonic_time()`), its own mutex
and condition variable, `stream_active`, and the stream geometry/exposure it was
started with.

- `agent_update_property()` (agent 4966-4990) gets one early branch: while
  `stream_active`, an OK `CCD_IMAGE` is stored in the stream slot (blocking lock,
  latest frame wins, sequence incremented, condition broadcast) and the function
  returns; `validate_include_region()` is called as in the existing branch. When
  `stream_active` is false the existing `trylock` code runs unchanged.
- `stream_capture_frame()` waits with `pthread_cond_timedwait` (used in
  `indigo_libs/indigo_timer.c`) in steps of 100 ms, checking `capture_aborted()`
  (agent 929) each step, so abort needs no new code in the abort path. It copies
  the slot into `last_image`/`last_image_size` (the buffer the analysis already
  reads), validates the RAW header and equalizes Bayer data with the same checks
  as the single path (agent 983-1015; duplicated in new code or factored into a
  new helper called only by the stream path, so the single path is not edited).
- Remote cameras (URL only, agent 974-982): the slot keeps the newest URL and the
  stream path downloads it; intermediate frames are skipped (Q12).

### 3.4 Stream control (new code)

Modelled on `streaming_batch()` (indigo_agent_imager.c 1704-1735). Camera
properties are read with `indigo_filter_cached_property()` (indigo_filter.h:300),
so `snoop_changes()` is not changed.

- `stream_start()`: if `CCD_STREAMING` is missing or hidden, send a one-time
  message and return false (the hook then uses `capture_single_frame()`). Save
  and set `CCD_STREAMING_SETTINGS.UPDATE_LIMIT` to 0 when present (Q13), set
  `CCD_UPLOAD_MODE` CLIENT and `CCD_IMAGE_FORMAT` RAW, start `CCD_STREAMING` with
  `EXPOSURE` = `AGENT_GUIDER_SETTINGS.EXPOSURE`, `COUNT` = -1, wait for BUSY within
  `BUSY_TIMEOUT`, set `stream_active`.
- `stream_stop_if_running()`: when `stream_active`, send `CCD_ABORT_EXPOSURE`,
  wait until `CCD_STREAMING` is not BUSY (bounded), clear `stream_active`, restore
  saved settings.
- Restart: on each call the hook compares the guiding exposure, the snooped
  `frame[]`/`bin_x`/`bin_y` (already tracked, agent 3997-4031) and `CCD_MODE` with
  the values the stream was started with; a difference stops and restarts the
  stream and discards older slot frames by sequence. This covers subframe
  selection and restore inside the guiding code (agent 3287, 3305) without
  touching them.
- End of process: the stream must be stopped when the process function returns.
  `PREVIEW`, `GUIDING` and `CALIBRATION_AND_GUIDING` are dispatched through new
  wrappers (`preview_process_stream`, `guide_process_stream`,
  `calibrate_and_guide_process_stream`) that call the existing process function
  and then `stream_stop_if_running()`. Only the three `indigo_set_timer` targets
  in the start handler change (agent 4730-4738).

### 3.5 Stale frames after a correction (stream path only)

Recommendation (Q2). The stream path detects corrections by reading state the
guiding code already maintains, without changing it: a "correction fingerprint"
of `ao_offset_ra`/`ao_offset_dec` (confirmed AO displacement, private data 438,
updated after every completed AO move and centring), the dithering target
(`AGENT_GUIDER_DITHERING_OFFSETS` X/Y, agent 305-307), and the offload pulse
state `bump_active`/`bump_end` (agent 1528-1531, 1562).

- At each `stream_capture_frame()` call: if the fingerprint differs from the
  previous call, or an offload pulse ended since then (`bump_active` went false
  or `bump_end` changed while not active), a correction happened. Because AO
  moves are synchronous (`ao_move` waits for completion, agent 1682), the
  correction is complete when `capture_frame()` is called.
- Then a frame is accepted only if its arrival time is at least one exposure
  after the call (it started after the correction) and at least
  `STREAM_SKIP_FRAMES` further frames have arrived; earlier frames are discarded
  and counted in `AGENT_GUIDER_STATS.SKIPPED_FRAMES`.
- Without a correction the newest frame not yet used is accepted.
- Offload pulses in flight (`bump_active`) do not delay frames, matching what
  single exposures do today (they may overlap a pulse as well). The existing
  `bump_next_frame = ao_frames + 1` rule (agent 1563) is unchanged; because the
  stream path delivers, after a finished pulse, only a frame started after the
  call, "the next frame" still means a frame exposed entirely after the pulse.
- Settle and dither logic (agent 3084-3173 for `guide()`, the dithering part of
  `guide_ao()`) is not changed and still counts frames and time as it does; it
  merely receives frames faster. With `USE_STREAMING` off nothing in this
  section runs.
- Camera timestamps are not used: RAW frames carry no reliable start time across
  drivers, and camera clocks are not synchronised with the agent's monotonic
  clock.

### 3.6 Loop behaviour

- The AO/BOTH loops are unchanged code. `DELAY` is honoured as today
  (`ao_wait_guiding_delay`, agent 3414); frames arriving during the delay are
  overwritten in the slot. Users who stream should set `DELAY` 0 (Q14).
- The cycle time statistics stay as they are (computed by the existing code).

### 3.7 Abort, disconnect and failures

| Event | Behaviour |
| --- | --- |
| `AGENT_ABORT_PROCESS` | `abort_process()` already sends `CCD_ABORT_EXPOSURE` (agent 3937), which stops the stream (ccd 566-574). The stream wait sees `capture_aborted()` within 100 ms and returns false like an aborted single exposure; the process wrapper restores the stream settings. |
| Camera disconnect / `CCD_STREAMING` deleted / stream ends OK or ALERT without agent request | Stream wait returns false with a message ("Camera stream ended"); the existing code handles the failed capture as for single exposures (retry/ALERT paths unchanged). |
| No frame within `exposure + STREAM_FRAME_TIMEOUT` | One restart of the stream, then return false. |
| `CCD_STREAMING` not available | Single exposures with a one-time message. |
| Output change while running | Already refused (agent 4523). |

### 3.8 Measuring the loop rate

Plan for evidence, not an acceptance assertion (timing varies by host):

- Add a benchmark case to `indigo_test/benchmark` (pattern exists:
  `bench_ccd_simulator_guider_timing`, indigo_test/Makefile 502) that runs AO
  guiding against the simulator for N frames with exposure 0.05 s, 0.1 s and
  0.5 s, single vs streaming, and prints frames/s and mean latency from frame
  arrival to AO request. Numbers are recorded in the ticket notes.
- The integration tests assert only qualitative facts: with streaming the camera
  spy sees no `CCD_EXPOSURE` request during guiding and one `CCD_STREAMING`
  start per stream geometry.

## 4. Dark / defect map acquisition

### 4.1 Process

`CAPTURE_DARK` process (new `capture_dark_process`, same structure as
`calibrate_process` agent 3814). A private flag `dark_cover_requested` (bool in
the device private data, agent 351-453) implements the owner's two-step flow for
cameras that cannot take darks.

1. Requires a camera; refused while another process runs (AT_MOST_ONE rule and
   the BUSY check of the start handler, agent 4707).
2. Camera can take darks = `CCD_FRAME_TYPE` is defined and has a `DARK` item:
   capture starts immediately (step 4); the flag is not used.
3. Camera cannot take darks:
   - Flag false: send `indigo_send_message(device, ..., "Cover the guide camera
     and start CAPTURE_DARK again")`, set the flag, clear the item and end the
     process OK at once. Nothing is captured.
   - Flag true: clear the flag and capture (step 4) with the current frame type.
   - The flag is cleared whenever another `AGENT_START_PROCESS` item is started
     (section 2.3). Recommendation (Q18): the flag also stores the camera name,
     and a `CAPTURE_DARK` start with a different selected camera treats the flag
     as false; this needs no change outside the new code.
4. Saves `CCD_FRAME`, switches to the full frame (`restore_subframe` logic,
   agent 1455-1481, without its capture) and, for cameras with `DARK`, saves
   `CCD_FRAME_TYPE` and selects `DARK`.
5. Captures `AGENT_GUIDER_SETTINGS.DARK_FRAMES` single exposures with the current
   guiding exposure and binning, calling `capture_single_frame()` directly
   (section 3.2), so neither streaming nor dark application is involved; no star
   detection; updating
   `AGENT_GUIDER_STATS.FRAME`.
6. Builds the master (per-pixel median, uint16/uint8 depending on RAW type;
   colour RAW is processed on the Bayer mosaic as stored), computes the defect
   map, records exposure, bin, size, frames and the `CCD_TEMPERATURE` value when
   the camera publishes it (0 otherwise).
7. Restores `CCD_FRAME_TYPE` and `CCD_FRAME` and ends the process OK with a
   message describing the master (frames, exposure, binning, temperature,
   defect count). The dark feature items are not touched. For cameras
   without `DARK` the final message reminds the user to uncover the camera.

Abort at any point restores the saved camera properties and leaves the previous
master untouched. A failed capture ends ALERT and keeps the previous master.

### 4.2 Storage and validity

- In memory: one master per agent instance (full chip at its binning) plus the
  defect map (bit array or sorted index list).
- Persistence (owner decision, Q4): files in the `darks` subfolder of the INDIGO
  configuration folder.
  - Base folder: `indigo_uni_config_folder()` (indigo_uni_io.h:381-383,
    indigo_uni_io.c:2559-2575), the same helper `make_config_file_name()` uses
    for saved properties (indigo_driver.c:424-447). It resolves to
    `$HOME/.indigo` on Linux and macOS and `%APPDATA%\indigo` (fallback
    `%USERPROFILE%\.indigo`) on Windows, so nothing is hard-coded.
  - Folder: base + `INDIGO_PATH_SEPATATOR` (indigo_uni_io.h:37/45, spelled so in
    the source) + `darks`; created with `indigo_uni_mkdir()`
    (indigo_uni_io.h:388, creates missing parents) before every write. A failure
    to create or write sends a warning; the master stays usable in memory.
  - File name: `<agent>__<camera>__<exposure ms>ms_<bin x>x<bin y>[_<mode>].dark`,
    e.g. `Guider_Agent__CCD_Guider_Simulator__2000ms_1x1.dark`; the mode part is
    the selected `CCD_MODE` item name when the camera has `CCD_MODE`. Spaces are
    replaced by `_` as in `make_config_file_name()` (indigo_driver.c:440-444);
    path separators and other characters not valid in Windows file names
    (`\ / : * ? " < > |`) are replaced by `_` too. Exposure in whole
    milliseconds keeps the name free of decimal separators.
  - Content: binary header (magic, format version, width, height, bytes per
    pixel, RAW type, exposure, bin, mode, temperature, frames) + master pixels.
    The defect map is recomputed on load (cheap), not stored.
  - Writing: to `<name>.tmp` with `indigo_uni_create_file()` (indigo_uni_io.h:155),
    then `indigo_uni_replace_file()` (indigo_uni_io.h:373), so a crash never
    leaves a truncated master.
  - Loading: lazily by `dark_usable()` (section 4.4) when no master for the
    current camera/exposure/bin/mode is in memory; the header must match the
    name and the current RAW type, otherwise the file is ignored with a warning.
  - One master is kept in memory at a time; files for other exposures or
    binnings stay on disk and are loaded when the settings match again.
  - `CLEAR_DARK` frees the master in memory and deletes its file with
    `indigo_uni_remove()` (indigo_uni_io.h:392). With no master in memory but a
    camera selected, it deletes the file matching the current settings, if any.
    Files for other settings are kept.
- Valid when: same camera device name, same exposure (exact), same bin, same
  `CCD_MODE` selection when the camera has one, RAW pixel type matches. When the
  camera publishes `CCD_TEMPERATURE` and the difference exceeds 2 C, the master
  stays applied but a message warns (temperature mismatch is a quality issue, not
  a correctness one).
- A master that stops matching is kept (changing back makes it usable again);
  section 4.4 says what happens at process start and during a run. `CCD_FRAME`
  changes inside the chip do not matter; the master is cropped.

### 4.3 Application

- Single point: `dark_apply()` in the `capture_frame()` wrapper (section 3.2),
  after a frame was received and validated by either path and before any caller
  analyses it. It modifies `last_image` in place, exactly like the existing
  Bayer equalization at the end of today's `capture_frame()` (agent 1012-1015),
  so `find_stars` (agent 1046), the digests (1192-1339) and drift computation
  read the corrected pixels without any change. Calibration frames are corrected
  too, since they use the same function.
- Applied whenever `SUBTRACT_DARK` or `USE_DARK_DEFECT_MAP` is on and a master
  exists. Usability is checked only when a process starts (section 4.4); there is
  no per-frame validity check (documented limitation, section 4.5).
- Cropping: the frame's offset/size in binned master coordinates is
  `frame[0] / bin_x`, `frame[1] / bin_y`, image width/height from the RAW header.
  The only per-frame check is a bounds check for memory safety: a frame that
  does not fit inside the master (size from the RAW header, e.g. after a binning
  change mid-run) is left uncorrected, without a message. This is not validity
  handling; it only prevents reading outside the master buffer.
- `SUBTRACT_DARK`: `out = max(0, in - dark + pedestal)`, pedestal = median of the
  master so the background level stays comparable (the digests' thresholds such
  as centroid 1.2 x average, raw 914-990, work better without a near-zero
  background). Clamp to the type range.
- `USE_DARK_DEFECT_MAP`: pixels above master median + `DARK_DEFECT_SIGMA` sigma
  replaced by the median of their non-flagged 8-neighbours. The map does not
  depend on exposure; Q6 asks whether it may be used for other exposures.
- Clients see the camera's original image (`CCD_IMAGE` of the camera is not
  touched). Q8 asks whether the agent should publish the corrected frame
  additionally.

### 4.4 Validity check at process start

Owner decisions: `SUBTRACT_DARK` and `USE_DARK_DEFECT_MAP` are always accepted,
also on config restore. Every process that analyses frames fails at start
(ALERT with a message naming the reason) when the selected item has no usable
master or defect map for the current camera, exposure, binning and frame.

- New helper `dark_usable(device, char *reason)`: true when a master (or, for
  `USE_DARK_DEFECT_MAP`, its defect map) exists and matches the selected camera,
  the current `AGENT_GUIDER_SETTINGS.EXPOSURE`, `CCD_BIN`, `CCD_MODE` (when
  present) and RAW pixel type, and the current `CCD_FRAME` lies inside it.
- Processes checked: `PREVIEW_1`, `PREVIEW`, `CALIBRATION`,
  `CALIBRATION_AND_GUIDING`, `GUIDING` (all in the `AGENT_START_PROCESS` branch),
  and the find-stars refresh (`AGENT_GUIDER_STARS.REFRESH`, which dispatches
  `find_stars_process` at agent 4643-4647). Not checked: `CAPTURE_DARK`,
  `CLEAR_DARK`, `CLEAR_SELECTION`, `RESET` (they do not analyse frames).
- Narrowest places:
  - `AGENT_START_PROCESS` branch (already touched for `CAPTURE_DARK`, agent
    4729-4739): one check before the existing dispatch of the five analysing
    items; on failure clear the start item, set `AGENT_START_PROCESS` ALERT with
    the reason ("Dark frame not usable: captured for exposure 1.0 s, current
    2.0 s") and do not dispatch.
  - `AGENT_GUIDER_STARS` branch (agent 4639-4660): the same check before
    `indigo_set_timer(..., find_stars_process, ...)` (4647); on failure clear
    `REFRESH`, set `AGENT_GUIDER_STARS` ALERT with the reason.
  - The process functions are not changed.
- The persisted master for the selected camera (section 4.2) is loaded lazily by
  `dark_usable()` when none is in memory, so a restored item works after a
  restart once the same camera and settings are in use.
- A temperature difference above 2 C produces a warning only, at start.

### 4.5 Documented limitation: dark becoming unusable during a run

Owner decision: a dark that becomes unusable while a process runs (for example
the guiding exposure, binning, mode or camera changed mid-run) is ignored in this
ticket. The master stays applied as long as the frame fits inside it; there is no
per-frame validity check, no warning and no failure. The next process start
checks again (section 4.4). This limitation is stated in the PROPERTIES.md
description of the dark items and in `indigo_docs/AO_GUIDING.md` /
`indigo_docs/mcp/agents/guider.md`.

## 5. CCD simulator changes

### 5.1 Warm pixels

Add to `SIMULATION_SETUP` in sim.driver (items at 1031-1058; append after
`IMAGE_AGE`, the current last item, index 23):

| Item | Range | Default | Meaning |
| --- | --- | --- | --- |
| `IMAGE_WARMPIXELS` | 0-1500 | 0 | Number of warm pixels |
| `IMAGE_WARMPIXEL_RATE` | 0-10000 | 200 | Dark current of a warm pixel, ADU per second |

- Positions are drawn at attach next to the hot pixels (sim 1051-1054), a quarter
  of them as 2x2 and a quarter as 3x3 clusters, so the guider sees the cases that
  survive `clear_hot_pixel` and star detection (section 1.4).
- Level = `IMAGE_NOISE_FIX` + rate x exposure, scaled by binning like the star
  flux, added before noise in LIGHT, FLAT and DARK frames (hot pixels are added
  after noise at sim 854-874; warm pixels are added in the same place but with a
  level, not 0xFFFF).
- Default 0 keeps existing simulator images and existing tests unchanged.
- `persistent = true` on `SIMULATION_SETUP` (sim.driver) already saves the new
  items.
- Simulator noise independent of exposure (sim 843-848) is unchanged; the dark
  test relies only on the warm pixel level.
- Version: sim.driver `version = 47` (line 23) -> 48, regenerate
  `indigo_ccd_simulator.c/.h/_main.c`; generated `DRIVER_VERSION` becomes
  0x03000030.
- `test_ccd_simulator.c` gets one case (warm pixel level grows with exposure,
  appears in DARK frames, respects subframe/bin like
  `simulator_hot_pixels_respect_subframe_edges`, test_ccd_simulator.c 824-846) and
  a helper in `ccd_simulator_test_driver.c` to place warm pixels at known
  positions. The recorded run for ccd_simulator is a separate commit unit.

### 5.2 Stream end and AO smear

The simulator applies AO offsets instantly at frame creation (sim 740-741), so it
cannot render smear. The stale-frame rule is tested through frame counting in the
agent's event log and the camera spy (section 8), not through image content.
Rendering smear would be a larger simulator change and is not proposed.

## 6. Documentation, versions, projects

- `indigo_docs/PROPERTIES.md` guider agent section (613-645): no new rows. Extend
  the item lists of existing rows: `AGENT_START_PROCESS` (row at 627) with
  `CAPTURE_DARK`, `CLEAR_DARK`; `AGENT_PROCESS_FEATURES` (629) with
  `USE_STREAMING`, `SUBTRACT_DARK`, `USE_DARK_DEFECT_MAP`; `AGENT_GUIDER_SETTINGS`
  (631) with `STREAM_SKIP_FRAMES`, `DARK_FRAMES`; `AGENT_GUIDER_STATS` (635) with
  `SKIPPED_FRAMES`; update the description columns accordingly (cover-request
  flow; dark items always accepted, the start of any frame-analysing process
  fails when the selected dark is not usable; the mid-run limitation of
  section 4.5). PROPERTIES.md has no `SIMULATION_SETUP` section
  today; Q10 asks whether to add one.
- `indigo_docs/AO_GUIDING.md` (sections "How the correction loop differs" 66-97,
  "States, failures and stopping" 106-115) and `indigo_docs/mcp/agents/guider.md`
  (inventory 24-52, "Guiding" 137-144, "Abort and recovery" 302-307) describe the
  agent's processes and must mention streaming and darks. These are ordinary
  documentation files (not README.md), so no extra approval is needed.
- Agent `DRIVER_VERSION` 0x03000045 (agent 28) -> 0x03000046.
- No new persistent files except optional test helpers; if any file is added
  (e.g. a dark storage helper split out of the agent), it is registered in
  `indigo.xcodeproj/project.pbxproj`. Recommendation: keep the code in
  `indigo_agent_guider.c` and `indigo_raw_utils.c` (generic master/defect
  helpers, if the owner wants them reusable), so no new file is needed.
- `MIGRATION_STATUS.md` test counts for agent_guider (line 10) and ccd_simulator
  (line 71) are updated by the recorded runs.

## 7. Changes to existing code

Owner constraint: minimize changes to the existing calibration and guiding
code. Everything not listed here is new code (new functions, new private-data
fields, new item macros and names, new tests). Line numbers refer to
`indigo_agent_guider.c` at commit 544259471.

| Existing function | Change | Size | Why a smaller change is not possible |
| --- | --- | --- | --- |
| `capture_frame()` (933-1020) | Renamed to `capture_single_frame()`; body unchanged. A new `capture_frame()` wrapper (new code) dispatches to it or to the stream path and calls `dark_apply()` | 1 line | It is the only point every process uses to obtain a frame (call sites listed in section 3.2). Renaming keeps the body byte-identical and all call sites untouched; inserting the dispatch inside the body would edit tested code. |
| `agent_update_property()` (4966-4990) | One early branch: while `stream_active`, store an OK `CCD_IMAGE` in the stream slot and return | about 6 lines | Frames reach the agent only here. The existing `trylock` copy drops frames that arrive while the worker holds the lock, which is acceptable for single exposures but loses stream frames. The existing branch runs unchanged when no stream is active. |
| `agent_change_property()`, `AGENT_START_PROCESS` branch (4705-4745) | Dispatch `CAPTURE_DARK` (camera branch) and `CLEAR_DARK` (next to `CLEAR_SELECTION`, 4725); reset the cover-request flag when another item starts; dark validity check before dispatching `PREVIEW_1`, `PREVIEW`, `CALIBRATION`, `CALIBRATION_AND_GUIDING`, `GUIDING`; three `indigo_set_timer` targets changed to stream-cleanup wrappers (4730-4738); clear the new item in the no-camera branch (4741) | about 25 lines | Processes are started only here, and the owner requires starts to fail for an unusable dark and the cover flag to reset on other starts. The wrappers are the narrowest way to stop the stream when a process returns without editing the process functions. |
| `agent_change_property()`, `AGENT_GUIDER_STARS` branch (4639-4660) | Dark validity check before dispatching `find_stars_process` (4647); on failure `REFRESH` cleared and `AGENT_GUIDER_STARS` ALERT with the reason | about 6 lines | Find stars analyses frames and is started only here (owner: it must fail like the other analysing processes). |
| `agent_change_property()`, `AGENT_PROCESS_FEATURES` branch (4815-4841) | Mutual exclusion of `SUBTRACT_DARK` and `USE_DARK_DEFECT_MAP` with the existing old/new comparison | about 6 lines | Needed only if the owner wants the two items exclusive (Q6). Alternative with no change: allow both and apply the defect map first, then subtraction. |
| `agent_device_attach()` (4090-4390) | Property item counts: `AGENT_START_PROCESS` 7 -> 9 (4156), `AGENT_PROCESS_FEATURES` 8 -> 11 (4174), `AGENT_GUIDER_SETTINGS` 53 -> 55 (4196), `AGENT_GUIDER_STATS` 37 -> 38 (4297); `indigo_init_*_item` lines for the new items; init of the stream mutex and condition variable (next to 4384) | about 20 lines | Items exist only after initialisation. |
| `agent_device_detach()` (4890-4928) | Free the stream slot, master and defect map; destroy the new mutex and condition variable (next to 4918-4919) | about 6 lines | Otherwise the new resources leak (checked by `test_agent_guider_cleanup`). |

Also additive, outside functions: item macros next to agent 145-152, 214-215,
291 and 331; private-data fields (351-453); `DRIVER_VERSION` (28);
item names in `indigo_libs/indigo/indigo_names.h`.

Not changed: `capture_and_process_frame`, `find_stars`, `select_stars`, digests
and drift code, `select_subframe`, `restore_subframe`, `pulse_guide`, all `ao_*`
helpers including `ao_bump`/`ao_bump_poll` and `bump_next_frame`, `do_dither`,
`calibrate`, `calibrate_ao`, `guide`, `guide_ao`, `ao_capture_guiding_frame`,
the controllers, all `*_process` functions, `abort_process`, `snoop_changes`,
`agent_define_property`, `agent_delete_property`, the settings handler,
`save_config`, `factory_reset`.

The CCD simulator changes (section 5) are separate driver work in
`indigo_ccd_simulator.driver`; with the new items at their default 0 the
simulator renders the same images as today.

## 8. Test plan

All agent cases go into `test_agent_guider.c` (tests[] list 5869+), use the
existing harness (setup 877-889, `connect_camera` 891-902, `run`, `abort_running`,
camera spy 576-604, event log) and the forked-case runner. Cases with "AO " in
the name get the 240 s alarm.

Requirement: all existing cases of `test_agent_guider.c` and
`test_agent_guider_cleanup.c` pass unchanged. No existing test needs an edit for
the new item counts: no case asserts the item count of `AGENT_START_PROCESS`,
`AGENT_PROCESS_FEATURES`, `AGENT_GUIDER_SETTINGS` or `AGENT_GUIDER_STATS`
(checked by grep), and the property-name list in `test_agent_guider_cleanup.c`
(line 1060) is unchanged because no property is added. If the implementation
finds an existing case that must change, the implementer stops and reports it
instead of editing it. The full existing suite is run with `USE_STREAMING` and
the dark items at their defaults (off), which is the regression check for the
untouched single-exposure path; case 37 runs a representative existing subset
with the hook active but streaming off.

Isolation of dark files: `main()` of `test_agent_guider.c` already creates a
private home per case with `indigo_test_mkdtemp_home()` (test 6056-6060, sets
`HOME` through `indigo_test_set_private_home()`, test_runner.h:151-165) before it
forks the case, so `indigo_uni_config_folder()` in the child resolves to
`<private home>/.indigo` and the dark files go to
`<private home>/.indigo/darks/`; the folder is removed with the private home.
`indigo_uni_config_folder()` caches its result on first use
(indigo_uni_io.c:2560-2561), which is safe because every case runs in a fresh
child that sets nothing before `HOME` is overridden. Case 24 asserts that the
resolved folder lies inside the private home, so a broken override fails the
test instead of writing into the user's `~/.indigo`. `test_agent_guider_cleanup`
uses `indigo_test_use_private_home()` (test_runner.h:180) for the same purpose.
The simulator tests write no dark files.

No case tests a dark becoming unusable during a run: the owner decided this is
ignored in this ticket (section 4.5).

| # | Case | Scenario and assertions |
| --- | --- | --- |
| 1 | `streaming feature default off` | `USE_STREAMING` default off, survives save/reload, reset by `RESET`; AO guiding issues `CCD_EXPOSURE` per frame, no `CCD_STREAMING` change |
| 2 | `streaming feature change while running` | Toggle `USE_STREAMING` during GUIDING: accepted (no busy guard), the running stream continues until the process ends, the next process uses the new value; other feature items still editable (Q15 alternative: refused) |
| 3 | `AO streaming guiding` | `USE_STREAMING` + AO: one stream start, no `CCD_EXPOSURE` requests during guiding, drift corrected (existing AO assertions), accepted frames advance |
| 4 | `AO both streaming offload` | `USE_STREAMING` + BOTH: offload pulses issued, first accepted frame after a pulse is after pulse end + skip (event log order) |
| 5 | `AO streaming skip frames` | `STREAM_SKIP_FRAMES` 0/1/3: frames received between AO move end and next accepted frame >= skip, `STATS.SKIPPED_FRAMES` grows; setting rounded to integer |
| 6 | `guider output keeps single exposures` | `USE_STREAMING` + GUIDER: per-frame `CCD_EXPOSURE` (or stream, per Q1) |
| 7 | `streaming preview` | PREVIEW with `USE_STREAMING`: stream started, images arrive, abort stops stream, settings restored (UPLOAD_MODE, IMAGE_FORMAT, UPDATE_LIMIT) |
| 8 | `streaming fallback without CCD_STREAMING` | Spy hides/deletes `CCD_STREAMING` towards the agent; guiding falls back to single exposures with message |
| 9 | `AO streaming abort` | Abort during stream: `CCD_STREAMING` not BUSY afterwards, process state as for single exposure abort, worker returns within 1 s |
| 10 | `AO streaming camera disconnect` | Disconnect during stream -> ALERT, phase FAILED, reconnect + restart works (mirror of `camera_disconnect`, test 1979) |
| 11 | `AO streaming ended by camera` | Spy ends stream (ALERT): message "Camera stream ended", the failed capture is handled by the existing guiding failure path (same final state as an exposure failure under the same `AGENT_PROCESS_FEATURES` error items) |
| 12 | `AO streaming stall` | Spy suppresses `CCD_IMAGE`: one stream restart, then the capture fails and the existing failure path applies |
| 13 | `AO streaming exposure change restarts` | Change `AGENT_GUIDER_SETTINGS.EXPOSURE` while guiding -> stream restarted with new exposure, frames of old exposure not used |
| 14 | `AO streaming subframe` | SUBFRAME > 0: stream stopped, `CCD_FRAME` changed, restarted; restore on end |
| 15 | `AO streaming dither` | Dither in BOTH mode: target moves, settle from accepted frames, DITHER OK |
| 16 | `update limit overridden` | UPDATE_LIMIT 1 fps before start -> 0 during stream, restored after |
| 17 | `frame hand-off no drop` | Burst of camera frames: sequence counter equals CCD_IMAGE OK count, no lost wakeups (replaces trylock) |
| 18 | `capture dark` | `CAPTURE_DARK` with `DARK_FRAMES` 3 on the simulator (has `DARK`): starts capturing at once, no cover message; `CCD_FRAME_TYPE` DARK during capture, restored after; 3 exposures seen by the spy; completion message describes the master; full frame used even with subframe selected and restored afterwards |
| 19 | `capture dark cover request` | Spy hides `CCD_FRAME_TYPE`: first `CAPTURE_DARK` captures nothing (camera spy sees no `CCD_EXPOSURE`), sends the cover message, process ends OK; second `CAPTURE_DARK` captures `DARK_FRAMES` frames; third start asks again |
| 20 | `capture dark cover request reset` | Without `CCD_FRAME_TYPE`: first `CAPTURE_DARK`, then each of PREVIEW_1 / CLEAR_SELECTION / CLEAR_DARK (one per sub-run), then `CAPTURE_DARK` asks again instead of capturing; per Q18 also after camera change |
| 21 | `capture dark abort` | Abort during capture: frame type and frame restored, previous master kept |
| 22 | `dark start fails without master` | `SUBTRACT_DARK` on is accepted (OK) without a master; starting PREVIEW_1, PREVIEW, CALIBRATION, CALIBRATION_AND_GUIDING and GUIDING (one per sub-run) -> `AGENT_START_PROCESS` ALERT, message names the reason, no `CCD_EXPOSURE` request reaches the camera; find-stars `REFRESH` -> `AGENT_GUIDER_STARS` ALERT with the reason; same for `USE_DARK_DEFECT_MAP` |
| 23 | `dark start fails on mismatch` | Master captured at 1 s; guiding exposure 2 s -> GUIDING and PREVIEW starts fail with the exposure reason; same for bin, mode and camera change (separate sub-runs); back to 1 s -> starts succeed and the dark is applied |
| 24 | `dark persistence` | Capture at 1 s: file `<private home>/.indigo/darks/<agent>__<camera>__1000ms_1x1.dark` exists (folder created by the agent); detach/attach the agent, select the same camera -> GUIDING with `SUBTRACT_DARK` starts without a new capture; capture at 2 s adds a second file, the first is kept; a truncated file is ignored with a warning and the start fails |
| 25 | `dark subtract warm pixels` | Warm pixels (3x3 clusters) near the guide star, selection digest: drift error with both dark features off exceeds bound, with `SUBTRACT_DARK` within bound |
| 26 | `dark donuts warm pixels` | Donuts detection with warm pattern: measured drift biased toward zero without dark, correct with `SUBTRACT_DARK` |
| 27 | `dark defect map warm pixels` | Same scene with `USE_DARK_DEFECT_MAP`: within bound; defect count in the capture message equals placed warm pixels (tolerance) |
| 28 | `dark features exclusive` | Turning on `USE_DARK_DEFECT_MAP` turns off `SUBTRACT_DARK` and vice versa; changing them during GUIDING applies from the next frame |
| 29 | `dark cropped to subframe` | Subframe + bin 2: subtraction aligned (no residual pattern at known warm positions) |
| 30 | `dark temperature` | Guider simulator has no `CCD_TEMPERATURE` (sim 1061-1063): capture message says temperature unknown, no warning; imager camera (kind 0) has it -> value recorded, mismatch warns |
| 31 | `client image unchanged` | Camera `CCD_IMAGE` received by the test client still contains warm pixels when `SUBTRACT_DARK` is applied (per Q8) |
| 32 | `dark features survive process start` | Dark items and the master are unchanged by PREVIEW/CALIBRATION/GUIDING starts; `SKIPPED_FRAMES` is reset; `RESET` turns dark items off |
| 33 | `dark not checked for non-analysing items` | `SUBTRACT_DARK` on without master: `CAPTURE_DARK`, `CLEAR_DARK`, `CLEAR_SELECTION` and `RESET` start normally |
| 34 | `dark items restored` | `SUBTRACT_DARK` on, config saved; detach/attach (private home): item on after attach, no ALERT; with the persisted master and same settings GUIDING starts and applies it; without it the start fails |
| 35 | `clear dark` | `CLEAR_DARK` without camera works; with a master in memory its file is deleted and files for other exposures stay; items keep their state; next GUIDING start with `SUBTRACT_DARK` on fails |
| 36 | `preview with usable dark` | Master captured; PREVIEW with `SUBTRACT_DARK` on starts and frames are corrected (warm pixel positions at background level in the agent's analysed frame, via the existing selection/star results) |
| 37 | `single path unchanged with features off` | Calibration + guiding (GUIDER, AO, BOTH) with all new items off: camera spy sees exactly the same sequence of `CCD_EXPOSURE` requests and event log order as the existing equivalent cases; no `CCD_STREAMING` change |

Test infrastructure: the warm-pixel cases use the simulator with
`IMAGE_WARMPIXELS` and a test hook to place clusters at known offsets from the
synthetic star (or the existing `synthetic_frame` 430+ extended with a fixed
warm pattern, which keeps the agent test independent of simulator randomness;
recommended). Never assert exact DRIVER_VERSION (indigo_test/DRIVER_TESTING_RULES.md).
`test_agent_guider_cleanup.c` gets a case that frees the master, defect map and
condition variable on detach.

Recorded runs: `python3 tools/run_driver_test.py agent_guider` and
`python3 tools/run_driver_test.py ccd_simulator`, non-interactive simulator mode,
one commit per driver.

## 9. Implementation order

If the owner accepts the split (Q9), two sub-tickets:

1. Darks and defect map (simulator warm pixels, dark process, application,
   properties, docs, cases 18-36). Independent of streaming and immediately
   useful for single exposures.
2. Streaming (stream path and slot, stream control, skip logic, cases 1-17,
   benchmark).

Sub-ticket 1 introduces the `capture_frame()` wrapper (section 3.2) with
`dark_apply()` only; sub-ticket 2 adds the stream dispatch to the same wrapper.

## 10. Open questions for the owner

Answered by the owner and incorporated: Q4 (masters persisted in the `darks`
subfolder of the INDIGO configuration folder, section 4.2), Q5 (dark capture is the
`AGENT_START_PROCESS` item `CAPTURE_DARK`), Q7 (cameras without `DARK`: first
start sends a cover request, next start captures, no confirm property), Q17 and
Q19 (dark items always accepted, also on restore; no dark state item),
Q21 (preview, find stars and any frame-analysing process fail at start like
calibration and guiding), Q22 (a dark becoming unusable mid-run is ignored in
this ticket, documented limitation in section 4.5), no new properties,
streaming as an `AGENT_PROCESS_FEATURES` item,
`STREAM_SKIP_FRAMES` in `AGENT_GUIDER_SETTINGS`, and minimal changes to the
existing calibration/guiding code (section 7). The remaining numbers are kept
for traceability.

| # | Question | Recommendation |
| --- | --- | --- |
| Q1 | Which outputs use streaming? | AO and BOTH. GUIDER keeps single exposures because pulses block and the PI step assumes exposure + delay. Alternative: stream for GUIDER too with skip; little gain. |
| Q2 | How are frames exposed during a correction recognised? | In the stream path only: detect a correction from state the guiding code already keeps (AO offset, dithering target, end of offload pulse), then accept only frames started after the request plus `STREAM_SKIP_FRAMES` (default 1). Camera timestamps are not reliable across drivers. |
| Q3 | May `PREVIEW` stream? | Yes, when `USE_STREAMING` is on; `PREVIEW_1`, calibration and `CAPTURE_DARK` always single exposures. |
| Q6 | Dark subtraction, defect map, or both? | Both, as `SUBTRACT_DARK` and `USE_DARK_DEFECT_MAP`, default off, mutually exclusive (about 6 lines in the features handler). Alternative without touching the handler: allow both, apply the defect map first, then subtraction. Same validity rules for the defect map for simplicity. |
| Q8 | Should clients see the corrected image? | No: the camera's `CCD_IMAGE` stays original; the agent works on an internal copy. |
| Q9 | Split into two sub-tickets? | Yes: darks first, streaming second (section 9). |
| Q10 | Document the new `SIMULATION_SETUP` items in PROPERTIES.md? | No; PROPERTIES.md has no simulator section. Describe them in `indigo_drivers/ccd_simulator/README.md` only if the owner approves a README change, otherwise only in the `.driver` labels. |
| Q11 | Is there a target loop rate? | No hard target; record benchmark numbers (section 3.7) in the ticket. |
| Q12 | Support streaming from remote cameras (URL BLOBs)? | Yes, best effort: latest URL downloaded, intermediate frames skipped. |
| Q13 | Override `CCD_STREAMING_SETTINGS.UPDATE_LIMIT`? | Yes, set 0 for the duration of the stream and restore; otherwise the camera silently withholds frames. |
| Q14 | `DELAY` in streaming mode | Honoured as today, because the guiding code is not changed; frames arriving during the delay are overwritten. Document that users who stream should set `DELAY` 0. |
| Q15 | `USE_STREAMING` changed while a process runs | `AGENT_PROCESS_FEATURES` has no busy guard (agent 4815-4841). Recommendation: accept; the running stream continues and the change applies to the next process. Alternative: refuse this item while running, like `AGENT_GUIDER_OUTPUT` (agent 4523), which adds code to the features handler. |
| Q16 | Expose the defect-map threshold? | No: constant `DARK_DEFECT_SIGMA 5`. Alternative: one more `AGENT_GUIDER_SETTINGS` item. |
| Q18 | Does a camera change also cancel the cover request? | Yes: the flag stores the camera name and is ignored for another camera; checked inside the new `CAPTURE_DARK` code, so no existing snoop/selection code changes. |
| Q20 | Keep `AGENT_GUIDER_STATS.SKIPPED_FRAMES`? | Yes, it is the only visible effect of `STREAM_SKIP_FRAMES`. Alternative: debug log only, no new item. |
