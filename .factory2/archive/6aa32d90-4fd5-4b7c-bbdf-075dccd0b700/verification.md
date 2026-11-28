# Verification: ccd_sbig migration

Ticket 6aa32d90-4fd5-4b7c-bbdf-075dccd0b700. Host: macOS 27.2.1 (26B131), arm64 (Apple Silicon),
Apple clang 21.0.0, Rosetta installed. All commands from the ticket worktree root unless stated.

## 1. Baseline (step 1), 2026-11-28 11:10 CET, original driver 2.0.0.19 (0x02000013)

| Command | Result |
| --- | --- |
| `make Makefile.inc && make init && make -j8 -C indigo_libs all && make -j8 -C indigo_tools all` | OK |
| `make -C indigo_drivers/ccd_sbig -f ../../Makefile.drv all` | OK, universal x86_64+arm64 objects; `ld: warning: ignoring file .../build/lib/libsbig.dylib: fat file missing arch 'arm64'` (the bundled SDK is x86_64 only; the arm64 slice is the INDIGO_UNSUPPORTED_ARCH stub) |
| `make -C indigo_test test-ccd-sbig-sdk` (existing suite, 9 AO cases) | 9/9 passed |

## 2. Fake SDK and characterization suite (steps 2-5)

Files: `indigo_test/integration/ccd_sbig_fake_sdk.h` (fake SBIGUnivDrvCommand, state model, fault
injection, gates, discipline counters, command log), `indigo_test/integration/ccd_sbig_sdk_driver.c`
(driver TU, architecture macros hidden around the driver source only, owner decision Q7),
`indigo_test/integration/test_ccd_sbig_sdk.c` (cases, forked per case with
`parallel_case_runner.h`, private HOME per case). The nine former AO cases are ported (`ao_*`).

Fake model decisions and their sources (pdf = bin_externals/sbigudrv/doc/SBIGUDrv.pdf):

- Exposure status bits b1b0 imaging, b3b2 tracking, 10 in progress, 11 complete (pdf p.10-11).
- Relay status bits b3 +X, b2 -X, b1 +Y, b0 -Y (pdf 3.4.1); driver RELAY_* map to them.
- One readout at a time for all cameras (pdf p.9) - counted as `fake_overlapping_readouts`.
- Minimum exposures: the SDK clamps shorter requests (pdf, Start Exposure notes), so exposureTime 0
  is accepted.
- CC_QUERY_USB2 needs no selected driver (Query USB takes no parameters, pdf 3.5.16) and a
  rejected CC_SET_DRIVER_HANDLE leaves no driver selected. Both are modelling assumptions that make
  the original's global-handle reopen path (c:2581-2599) reachable; they are not verified against
  the real SDK (USB is not reachable through EthSim) - recorded as gap H10.
- Only the low 32 bits of OpenDeviceParams.ipAddress are the IPv4 address (pdf 3.1.3 gives the
  address as 0xC0A80001). The original sets garbage above bit 31 on LP64 (D26).
- Legacy CFW-8/CFW-6A answer only their own model, not CFWSEL_AUTO (c:2522-2527 says they cannot be
  auto-detected).
- Failed calls poison their results with 0xA5 (oracle for "no use of invalid outputs").

## 3. Characterization results on the ORIGINAL driver

Run 2026-11-28 11:35-11:43 CET, mode: non-interactive simulator (fake SDK), mac arm64, profile
`-DSBIG_TEST_ORIGINAL`.

| Command | Result |
| --- | --- |
| `make -C indigo_test test-ccd-sbig-sdk` (P and O cases, run twice) | 57 run, 57 passed, 0 failed (both runs) |
| `indigo_test/build/integration/test_ccd_sbig_sdk --known-defects` | 29 run, 0 passed, 29 failed - every reproducer fails as expected (expected baseline failures, section 5) |
| `make -C indigo_test test-ccd-sbig-sdk-sanitize` | 57 run, 39 passed, 18 failed; all 18 failures are the UBSan report `indigo_ccd_sbig.c:943:6: member access ... insufficient space for an object of type 'indigo_fits_keyword'` (D3, every 1x1 exposure of a colour camera) |
| `test_ccd_sbig_sdk_sanitize --known-defects` filtered D1_, D2_, D3_, D9_, D16 | D2: UBSan `index 48 out of bounds for type 'const char *[24]'` (c:2633), `index 30` and `index 42405` (= poison 0xA5A5, uninitialised CFWResults) `out of bounds for type 'const char *[20]'` (c:2415); D3: UBSan c:943; D16: ASan heap-buffer-overflow in `sbig_get_resolution` (c:507, poisoned CCD info used); D1 and D9 fail functionally, ASan reported nothing for the `pds[-1]` store at SHUTDOWN (not detected in this build) |

Scenario-to-test mapping (P = preserved, O = original-only, R = reproducer, N = migrated-only) is in
section 6 below; reproducer names carry the defect id.

## 4. Reference trace (step 7)

`indigo_test/build/integration/test_ccd_sbig_sdk --print-trace` three times: 685 lines, the three
outputs identical. Committed as `indigo_test/fixtures/ccd_sbig/original_reference_trace.txt` and
compared automatically by the `reference_trace` case (owner decision Q9).

Normalisation: handles renamed H1, H2 ... in creation order; no timestamps; per test step the SDK
calls in order, then the property events in order; repeated blocks collapsed (`x<N>`, polls `x*`);
CCD_TEMPERATURE / CCD_COOLER_POWER updates (published by the 3 s poll) and CCD_FPS values (wall
clock) omitted; identical consecutive publications counted once; BLOBs as size:FNV-1a hash. Each
connected session is shorter than the 3 s poll period or waits for the poll explicitly, so the poll
position is deterministic.

## 5. Found defects

Reproduced = a dedicated reproducer fails on the original (expected baseline failure).

| ID | Impact | Root cause | Reproducer | Status on original | Fix | Regression |
| --- | --- | --- | --- | --- | --- | --- |
| D1 | 2nd camera of a model named "SBIG STT #-1"; SHUTDOWN writes pds[-1] | `usb_to_index()` returns DEV_USB1 - type (c:2362) | D1_plug_two_cameras_same_model | reproduced (name) | index = type - DEV_USB1 in the plug suffix; generated unplug frees each private data once | D1_plug_two_cameras_same_model |
| D2 | out-of-bounds table reads, crash | camera_type[]/cfw_type[] unchecked, uninitialised CFWResults (c:2415, 2538, 2633) | D2_camera_type_out_of_range, D2_cfw_open_failure_at_plug, D2_cfw_type_out_of_range | reproduced (crash; UBSan) | range-checked `sbig_camera_type()` ("Unknown") and `sbig_cfw_type()` (NULL = no wheel); no CFW probe at plug; CFW results read only after success | D2_camera_type_out_of_range, D2_cfw_open_failure_at_plug, D2_cfw_type_out_of_range |
| D3 | XBAYROFF/YBAYROFF missing, out-of-bounds write | 2-entry keyword array, indexes 1 and 2 written (c:916-943) | D3_bayer_keywords | reproduced (UBSan) | BAYERPAT of the subframe origin (BGGR/GBRG/GRBG/RGGB) only; the framework derives XBAYROFF/YBAYROFF from it (a driver pair would conflict with the framework pair, found while fixing) | D3_bayer_keywords |
| D4 | RA replacement pulse ended early by the stale RA timer | DEC callback clears guider_timer_ra (c:1668) | D4_ra_dec_independent | reproduced | handler + `guider_ra_finalizer` / `guider_dec_finalizer`, no timer pointers | D4_ra_dec_independent |
| D5 | exposure that never completes is read out and published OK after ~18 s | wait_cycles is -1 after the loop (c:704-713) | D5_completion_timeout | reproduced | deadline in `ccd_exposure_finalizer`: END_EXPOSURE, ALERT "Exposure did not complete in time", no readout | D5_completion_timeout |
| D6 | AO command reaches another camera | no SET_HANDLE/lock for AO (c:437-461) | D6_ao_two_cameras | reproduced | AO commands inside `sbig_begin()` / `sbig_end()` (handle selected under the lock) | D6_ao_two_cameras |
| D7 | SDK calls on the client request thread | abort, relays, CFW GOTO, AO in change_property | D7_no_sdk_on_bus_thread (10 calls) | reproduced | all SDK work in queued handlers (generated change branches, finalizers, on_timer) | D7_no_sdk_on_bus_thread |
| D8 | wheel connect failure leaves CONNECTION BUSY and the camera open; AO connect failure reported OK | early returns, final `state = OK` (c:2009-2100, 2215-2263) | D8_wheel_connect_failure, D8_ao_connect_failure | reproduced | generated fallible connection (`connection_result`); `sbig_wheel_open()` releases what it opened | D8_wheel_connect_failure, D8_ao_connect_failure |
| D9 | partial cameras when slots run out; network camera in the last slot never detached | no reservation, `remove_eth_devices` loop bound (c:2669-2711, 2902) | D9_plug_partial_failure, D9_eth_last_slot | reproduced | plug needs 5 free slots; `attach_if = imager_ccd_attached`; network camera in its own 5-slot array, transactional attach, slaves detached first | D9_plug_partial_failure, D9_eth_last_slot |
| D10 | zero request during a pulse leaves relay on and property BUSY | timer cancelled, no relay-off (c:1740-1767) | D10_zero_request_during_pulse | reproduced | zero request releases the axis and ends OK | D10_zero_request_during_pulse |
| D11 | temperature polled during the 4 s before readout | `!a \|\| !b` (c:993, 1025) | D11_poll_suppressed_before_readout (2 queries in the window) | reproduced | `sbig_temperature_suppressed()`: either CCD in its last 4 s suppresses the poll | D11_poll_suppressed_before_readout |
| D12 | aborted exposure's readout timer reads a restarted exposure early | abort does not cancel the timer (c:1423) | D12_abort_then_restart (needs a 30 s second exposure: the completion wait lasts ~18 s here) | reproduced | abort cancels the queued start and `ccd_exposure_finalizer`; phase IDLE | D12_abort_then_restart |
| D13 | ABG property never published on ABG cameras | hidden computed at attach from zero info (c:1068) | D13_abg_visible_on_abg_camera | reproduced | hidden computed from CCD_INFO_EXTENDED at connect | D13_abg_visible_on_abg_camera |
| D14 | TEC stays frozen after a failed readout | early return before unfreeze (c:795-805) | D14_end_readout_failure_unfreezes | reproduced | unfreeze on every readout path | D14_end_readout_failure_unfreezes |
| D15 | failed READOUT_LINE published as OK image | errors only logged (c:785-790) | D15_readout_line_failure | reproduced | line errors end the exposure ALERT after the full sequence | D15_readout_line_failure |
| D16 | failed CCD info request: connection uses invalid geometry (crash with poisoned results) | result ignored (c:1149) | D16_ccd_info_failure | reproduced (crash; ASan) | failed imaging/tracking CCD info refuses the connection; failed extended info zeroed instead of used | D16_ccd_info_failure |
| D17 | driver handle leaked after GET_DRIVER_HANDLE failure | no CLOSE_DRIVER (c:245-252) | D17_open_get_handle_failure | reproduced | CLOSE_DRIVER of the just opened driver in `sbig_open()` | D17_open_get_handle_failure |
| D18 | guider disconnect during a pulse leaves the relay on | no relay-off at disconnect (c:1708) | D18_disconnect_during_pulse | reproduced | guider on_disconnect releases active relays | D18_disconnect_during_pulse |
| D19 | CCD disconnect during an exposure leaves it running in the camera | no END_EXPOSURE (c:1364-1391) | D19_disconnect_during_exposure | reproduced | CCD on_disconnect sends END_EXPOSURE for a running exposure | D19_disconnect_during_exposure |
| D20 | failed CFW query leaves WHEEL_SLOT BUSY forever | early return (c:1968-1973) | D20_wheel_query_failure | reproduced | failed CFWC_QUERY ends WHEEL_SLOT ALERT | D20_wheel_query_failure |
| D21 | image geometry taken from CCD_FRAME at readout | FIXME c:948 | D21_frame_change_during_exposure | reproduced | geometry, bins and bpp snapshot at exposure start | D21_frame_change_during_exposure |
| D22 | removal of the 2nd camera loops forever on the hot-plug thread | slot used as USB index (c:2820) | D22_unplug_second_camera (watchdog 30 s) | reproduced | generated unplug with `unplug_match` by CC_QUERY_USB2 presence | D22_unplug_second_camera |
| D23 | failed relay command publishes BUSY and arms the timer | result ignored (c:1744) | D23_relay_failure | reproduced | relay failure ends ALERT, no finalizer | D23_relay_failure |
| D24 | reversed request energises both directions | relay map OR-ed (c:423-434) | D24_opposite_direction_replacement | reproduced | axis cleared before the new direction in one ACTIVATE_RELAY | D24_opposite_direction_replacement |
| D25 (new) | a BIAS frame is exposed for the requested time instead of the shortest | `exposure` argument read before `indigo_use_shortest_exposure_if_bias()` (c:1097, 574) | D25_bias_uses_shortest_exposure (time=200 instead of 0) | reproduced | `indigo_use_shortest_exposure_if_bias()` before the duration is read | D25_bias_uses_shortest_exposure |
| D26 (new, audit only) | OpenDeviceParams.ipAddress carries garbage above bit 31 on LP64 | `*ip << 24` on 64-bit unsigned long (c:1836) | not observable with the fake (only the low 32 bits are the address); visible in the reference trace (`ip=0x6400a8c0a80064`) | audit | `sbig_resolve()`: `indigo_resolve_host()` + dotted quad, 32-bit value | eth_connect_ip (trace shows ip=0xc0a80064) |
| D27 (new) | after disconnect CCD_IMAGE keeps a pointer into the freed image buffer; the next connect defines CCD_IMAGE with it (heap-use-after-free in an in-process client) | buffer freed at disconnect, CCD_IMAGE_ITEM->blob.value left (c:1373) | D27_image_buffer_released_at_disconnect (blob size 262156 after reconnect on the original; found by ASan in the migrated sanitizer run of `reference_trace`) | reproduced (scratch build of the original, 12:28) | `sbig_ccd_disconnect()` clears CCD_IMAGE value and size (as ccd_ptp) | D27_image_buffer_released_at_disconnect |
| D28 (new, audit only) | the imager waiting for the tracking CCD loops forever under the global mutex if CC_QUERY_COMMAND_STATUS fails (status stays 8) | error of the poll ignored (c:616-619) | not reproduced (would hang every camera) | audit | the wait is a finalizer; a failed query ends the exposure ALERT | covered by start_failures (QUERY_COMMAND_STATUS failure path) only |
| D29 (new, audit only) | a failed SET_HANDLE in the tracking-CCD temperature poll stops the poll for the session | `return` before `indigo_reschedule_timer` (c:1028-1033) | not reproduced | audit | on_timer always reschedules | temperature_query_failure (imager), tracking_temperature_poll |

Defects reproduced: 26 (D1-D25, D27), audit-only: 3 (D26, D28, D29). All 29 dedicated reproducer cases
failed on the original driver (`--known-defects`, 2026-11-28 12:13 CET: 29 run, 0 passed; D27 run
separately 12:28: failed) and pass on the generated driver.

## 6. Scenario-to-test mapping

Suite `test_ccd_sbig_sdk` (98 cases). Kinds: P = preserved (passed on the original and the generated
driver), N = generated driver only, R = defect regression (failed on the original), O = original only
(removed with the profile: `add_wheel_add_ao`).

| Class checklist area | Cases |
| --- | --- |
| Identity and lifecycle | driver_info_interfaces, init_shutdown_repeated, init_open_driver_failure, shutdown_rejected_while_usb_connected (P); shutdown_with_network_camera_connected (P on both; original BUSY, generated per Q1) |
| Discovery and ownership | plug_dual_ccd_camera, plug_single_ccd_camera, unplug_camera, duplicate_arrival, plug_probe_failures, global_handle_reopen (P); arrival_before_sdk_ready, capacity_four_cameras, unplug_query_failure (N); D1, D2 x3, D9 x2, D22 (R) |
| Initialization failures | open_failures (P); D8 x2, D16, D17 (R); wheel_none (N) |
| Property contract | imager_properties, tracking_ccd_properties, frame_rules, bin_entanglement (P); custom_property_names (N); D13 (R) |
| Cooling and temperature | cooler_on_setpoint_off, temperature_query_failure, tracking_temperature_poll, disconnect_with_poll_pending (P); D11 (R) |
| Image contract | light_exposure_payload, frame_types_shutter, roi_and_bins (P); D3, D21, D25 (R) |
| Acquisition | exposure_completes, abort_during_exposure, abort_idle, start_failures, freeze_tec (P); abort_overtakes_queued_start (N); D5, D12, D14, D15, D19, D27 (R) |
| Dual CCD / interlock | tracking_during_imaging_shutter, imaging_waits_for_tracking, external_tracker (P) |
| Guider | pulse_each_direction, same_axis_replacement, pulse_during_exposure, guide_timing (P); D4, D10, D18, D23, D24 (R) |
| Wheel | wheel_moves, wheel_goto_failure, wheel_without_position_report (P); wheel_none, wheel_legacy_models, wheel_model_change_connected, wheel_model_persistence, wheel_busy_request, wheel_move_timeout (N); D2_cfw_type_out_of_range, D20 (R) |
| AO | ao_* (9, the former suite, P); D6, D7 (R) |
| Ethernet | eth_connect_ip, eth_connect_hostname, eth_connect_failure, eth_disconnect_connected_camera, eth_name_unique (P); D9_eth_last_slot (R) |
| Queue and races | two_cameras_lock_discipline, removal_with_work_pending (P); shutdown_with_queued_discovery, abort_overtakes_queued_start (N); D7 (R) |
| Configuration | config_roundtrip (P, X_SBIG_FREEZE_TEC); wheel_model_persistence (N) |
| Reference trace | reference_trace (compares with the committed fixture) |

Not applicable: streaming (the driver has no CCD_STREAMING), gain/offset/read modes (not exposed),
fan/heater. Hardware-only gaps (not covered, see design 12.2): H1 USB hot-plug and index stability
with the real SDK, H2 firmware download and re-enumeration timing, H3 physical relays, H4 CFW-8 /
CFW-6A and real CFW auto detection, H5 CFW-6A Goto parameter, H6 AO-7 / AO-8, H7 the real dual-CCD
shutter interlock, H8 several opened cameras with the real SDK, H9 Linux builds and runs (no Linux
host), H10 the SDK behaviour assumed by the fake for CC_QUERY_USB2 without a selected driver and
for a rejected CC_SET_DRIVER_HANDLE.

## 6a. Generated driver (steps 9-16)

Written by hand from the design (Approach 1, no reverse extraction - deviation, the hand-written
source had no annotations), generated with the unchanged generator, 2026-11-28 11:52-12:30 CET.

| Command | Result |
| --- | --- |
| `build/bin/indigo_generator indigo_ccd_sbig.driver` | OK; warnings `CCD_COOLER_PROPERTY->hidden set to false`, `CCD_TEMPERATURE_PROPERTY->hidden set to false` (generator unhides declared inherited properties at attach; the CCD sections are defined only while connected and connect sets them) |
| regenerate and `cmp` | identical (reproducible) |
| `make -C indigo_drivers/ccd_sbig -f ../../Makefile.drv all` | OK, no warning except the known `ignoring file libsbig.dylib ... missing arch arm64` |
| `DRIVER_VERSION` | 0x03000014 (3.0.0.20) > 0x02000013; `MAX_DEVICES 20` from `max_devices`, no `#undef` |
| `make -C indigo_test test-ccd-sbig-sdk` (12:19-12:21) | 97 run, 97 passed (before D27) |
| `test-ccd-sbig-sdk-sanitize` (12:23) | ASan heap-use-after-free in `reference_trace` -> D27 found and fixed |
| `test-ccd-sbig-sdk-sanitize` after D27 (12:31) | 98 run, 98 passed, no sanitizer report |
| `make -C indigo_test test-ccd-sbig-sdk` after D27 | 98 run, 98 passed |
| `make -C indigo_test test-driver-test-recording` | 27 tests OK (2 new for `--architecture`) |

The SBIG_TEST_ORIGINAL profile and the `--known-defects` mode were removed after the generated driver
passed; the reproducers are regular cases named D<n>_. The original driver is still buildable for
re-checks from `git show master:indigo_drivers/ccd_sbig/indigo_ccd_sbig.c` (not committed).

## 6b. Reference trace comparison (step 17)

See `trace-differences.md`. Original fixture regenerated with the final scenario from a scratch build
of the master source: identical to the committed `original_reference_trace.txt`; generated fixture
`generated_reference_trace.txt` 717 lines. 3 sequential and 6 concurrent runs of each binary gave
identical traces. Every difference is listed and justified there; no difference in exposure,
readout, interlock, cooler, relay or CFW move SDK sequences.

## 6c. Guide pulse timing (fake SDK entry, software timing)

Measured 2026-11-28 12:21 CET with `INDIGO_TEST_JOBS=1 INDIGO_TEST_CASE_FILTER=guide_timing`,
mac arm64. Endpoints: the ON and OFF edges of the same relay bit recorded by the fake
CC_ACTIVATE_RELAY (monotonic clock); error = (OFF - ON) - requested. All four directions, 20, 50,
100, 200, 500 ms, 2 warm-ups discarded, 5 samples per direction (20 per duration), idle and during a
running 2 s imaging exposure. This is software timing at the SDK entry, not relay accuracy.

| Driver | Workload | n | min | mean | median | p95 | p99 | max | sd | max abs (ms) |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| generated | idle | 100 | 0.09 | 6.15 | 6.34 | 10.06 | 10.07 | 10.08 | 3.58 | 10.08 |
| generated | exposing | 100 | 0.16 | 6.17 | 6.25 | 10.06 | 10.08 | 10.08 | 3.23 | 10.08 |
| original | idle | 100 | 0.11 | 6.59 | 6.95 | 10.23 | 10.26 | 10.28 | 3.25 | 10.28 |
| original | exposing | 100 | 0.20 | 6.70 | 7.31 | 10.21 | 10.25 | 10.30 | 3.37 | 10.30 |

Per duration (generated, idle / exposing, mean ms): 20 ms 7.06 / 5.23, 50 ms 5.67 / 6.40, 100 ms
6.59 / 5.92, 200 ms 6.35 / 6.63, 500 ms 5.06 / 6.66. Signed errors are all positive (no early
release); in percent the mean error is about 35 % at 20 ms and 1 % at 500 ms. The 0-10 ms spread
matches the 10 ms timer coalescing of the host. The functional bound of the case (-2 ms < error <
1000 ms) held for every sample.

## 7. EthSim2 (step 8)

Owner gave the EthSim2 address at run time (not written to any committed file) and allowed
unattended runs. 2026-11-28 11:44-11:47 CET:

- `nc -v -z -G 3 <address> 5000` (SBIG SRV_SERVICE_PORT 5000, sbigudrv.h): `connectx ... failed: No
  route to host`; ICMP ping: 100 % loss; ARP resolves the address on bridge100 (Parallels shared
  network of this host), so the VM exists but TCP 5000 is not reachable from this host
  (Windows firewall, EthSim2 not listening, or macOS Local Network permission of the calling
  process - not determined).
- `arch -x86_64 build/bin/indigo_server -p 7699 -b- -u- -v indigo_ccd_sbig` (worktree build of the
  ORIGINAL driver 2.0.0.19, private HOME): the server child crashes immediately after
  "Driver indigo_ccd_sbig 2.0.0.19 loaded" and is restarted every 2 s. Crash report
  `~/Library/Logs/DiagnosticReports/indigo_server-2026-11-28-114702.ips`: EXC_BAD_ACCESS / SIGBUS
  KERN_PROTECTION_FAILURE in `os_log_type_enabled` <- `_CFBundleCreate` <- `CFBundleCreate` <-
  libsbig.dylib <- `SBIGUnivDrvCommand` <- `indigo_ccd_sbig` (INIT, CC_OPEN_DRIVER). The bundled
  x86_64 vendor library crashes at its first call under Rosetta on macOS 27.2.1, before any network
  traffic. The server was stopped; no retry loop was attempted.
- Result: no EthSim baseline could be taken. EthSim is pending on (a) a vendor library that runs on
  this host (or an x86_64 Linux/Windows host) and (b) reachability of TCP 5000 of the EthSim2
  machine. No EthSim result is claimed.

### EthSim2 on the generated driver (step 18)

2026-11-28 12:34 CET: `CCD_SBIG_ETHSIM_HW_PORT=<address> arch -x86_64
indigo_test/build/hardware/test_ccd_sbig_ethsim` (generated driver 3.0.0.20, real libsbig.dylib
x86_64 under Rosetta). Unlike indigo_server earlier, this process did not crash: the SDK ran and
`CC_OPEN_DEVICE` of the network probe returned error 34 `CE_SERVER_NOT_FOUND` ("Server Not Found")
after about 90 s, so the EthSim2 server is not reachable from this host. The run was stopped after
that result (no retry). Result: EthSim pending (network reachability of the EthSim2 machine, TCP 5000;
and the indigo_server crash of the original under Rosetta remains unexplained - it may be specific to
the server process). No EthSim baseline and no EthSim result is claimed; the suite is in place
(`make -C indigo_test test-ccd-sbig-ethsim`, SKIP without an address).

## 8. Configured flow checks

- `whitespace`: passed.
- `unit`: failed in `test_agent_scheduler_plan` `visibility_kept_only_with_starts` - an unrelated
  baseline failure: the same case fails in a clean build of `git archive master` (2026-11-28 12:45
  CET), and the ticket changes none of the sources that test builds from. Recorded as a ticket note.
- `--command "make -C indigo_test test-driver-test-recording test-ccd-sbig-sdk"`: passed on the same
  tree.
- Final tree d088cd4f (after removing the unused test profile variable from indigo_test/Makefile):
  `--check whitespace` passed, `--command "make -C indigo_test test-driver-test-recording
  test-ccd-sbig-sdk"` passed; `unit` not rerun on it (known baseline failure above). After the
  checks `make -C indigo_test test-clean`; no test or server process left.

## 9. Recorded run (step 20)

`python3 tools/run_driver_test.py ccd_sbig` (mode: non-interactive simulator, fake SDK), 2026-11-28
12:38 CET: `ccd_sbig: 98/98 OK`, recorded `- 2026-11-28 12:38 3.0.0.20 mac arm64 fake SDK 98/98 OK` in
`indigo_drivers/ccd_sbig/README.md` and regenerated `TEST_SUMMARY.md`.

## 10. Final test summary

Simulated (hardware-free, fake SDK) runs:

| Run | Driver | Run | Passed |
| --- | --- | --- | --- |
| existing suite baseline (step 1) | original | 9 | 9 |
| characterization P/O, final scenario (12:13) | original | 57 | 57 |
| reproducers `--known-defects` (12:13) + D27 (12:28) | original | 30 | 0 (all expected failures) |
| sanitizer build (11:35) | original | 57 | 39 (18 fail only through D3) |
| full suite (12:19, before D27) | generated | 97 | 97 |
| full suite after D27 | generated | 98 | 98 |
| sanitizer build after D27 | generated | 98 | 98 |
| recorded run `run_driver_test.py ccd_sbig` (12:38) | generated | 98 | 98 |

Total simulated tests in the final recorded run: 98 run, 98 passed. EthSim2 simulator: 0 run to
completion, 0 passed (blocked, section 7). Hardware tests: 0 run, 0 passed (no hardware, owner
decision).

## 11. Review round 1 (2026-11-28 12:55-13:12 CET)

Reviewer verdict `changes` on tree d088cd4f. Each item was reproduced by a new case that failed on
d088cd4f (13:04: `unplug_one_query_fails` - imager left attached; `countdown_after_tracker_wait_abort`
- value 2.5 instead of 1, no countdown; `wheel_initial_move_busy` - 2 CFWC_GOTO instead of 1) and
passes after the fix.

| Item | Fix (indigo_ccd_sbig.driver) | Regression case |
| --- | --- | --- |
| M1 (must) removal decided per logical device: disagreeing answers detached part of a camera and the generated handler freed the shared private data under the kept imager | `unplug_match` (line 1286) decides once per camera and removal event: the generated handler visits devices from the highest slot down, a visit at a slot not below the previous one starts a new event (`sbig_unplug_event`, `sbig_unplug_slot`, shared code); the camera's first visited device queries CC_QUERY_USB2 and stores the decision in `private_data->unplug_event/unplug_absent` (data block); the others reuse it. An inconclusive first query keeps the whole camera. A stale decision cannot be reused: a camera that survived an event has a device at or above the lowest slot visited in it, so the next event starts a new number; the decision is not keyed on the libusb_device pointer | `unplug_one_query_fails`: only the 5th query of the event fails (the imager's under the old code), only the 1st fails (whole camera kept and still works), a later event with the same device pointer is decided anew; clean in `test-ccd-sbig-sdk-sanitize` |
| S1 (should) countdown left suspended after leaving the tracker wait by abort/failure/disconnect | `sbig_leave_tracker_wait()` (before `sbig_ccd_abort`, line 617) resumes the countdown and ends the wait; called from `sbig_ccd_abort` (abort and disconnect), `sbig_exposure_failed` (failed `sbig_begin` / status query while waiting, line 778) and after the delayed START_EXPOSURE2 (line 815) | `countdown_after_tracker_wait_abort` |
| N2 real: a slot request before the first position report of a wheel without report sent a second CFWC_GOTO and started a second finalizer chain | `sbig_wheel_open` records the queried position and `fw_initial_move` (line 1184); `on_connect` publishes WHEEL_SLOT Busy during the initial move (line 1674), so the existing `reject_change` answers a request with the busy message; WHEEL_SLOT `on_change` cancels a pending `wheel_move_finalizer` (the initial report chain, line 1701) | `wheel_initial_move_busy` |
| N3 queued CONNECTION task of a network-camera device running after eth disconnect freed it | `sbig_eth_remove_cameras` removes every task of a detached network device from the driver queue before freeing it (`indigo_queue_remove(driver_queue, device, NULL)`, line 1012; the remover runs on the driver queue itself, so it does not wait for itself). During SHUTDOWN the generated code drains the driver queue before `on_shutdown` detaches the network devices, so no task is left there | not separately reproduced (needs a request racing the eth disconnect); covered functionally by `eth_disconnect_connected_camera`, `shutdown_with_network_camera_connected` |
| N1 on_init leaves the Ethernet device attached and the SDK driver open when the generated queue creation or libusb registration fails afterwards | not fixed: no generator-owned block runs after those failures, and changing that order needs a generator change (excluded). Known limitation (design risk R6): the next INIT reuses the open probing handle and the attached Ethernet device (`global_handle` / `eth_device` guards), a CONNECTION of the Ethernet device in that window is refused by the `driver_queue == NULL` check | - |
| fake SDK sprintf deprecation warnings | `ccd_sbig_fake_sdk.h:227,231` use snprintf | build without warnings |

Runs after the fixes (no version change, 3.0.0.20 is unreleased; outputs regenerated, regeneration
identical):

| Command | Result |
| --- | --- |
| `make -C indigo_test test-ccd-sbig-sdk` (13:07) | 101 run, 101 passed |
| `make -C indigo_test test-ccd-sbig-sdk-sanitize` (13:09) | 101 run, 101 passed, no sanitizer report |
| trace: 3 sequential and 6 concurrent `--print-trace` | identical; `generated_reference_trace.txt` updated (one QUERY_USB2 at unplug, the `x5` line removed) |
| `python3 tools/run_driver_test.py ccd_sbig` (13:10) | `ccd_sbig: 101/101 OK`; README record replaced (same os/architecture/type): `- 2026-11-28 13:10 3.0.0.20 mac arm64 fake SDK 101/101 OK`; TEST_SUMMARY.md regenerated |

MIGRATION_STATUS.md: `101 / 0`. Final test summary (supersedes section 10 for the final tree):
simulated (fake SDK) 101 run, 101 passed in the recorded run; EthSim2 0 completed (not retried);
hardware 0 run, 0 passed.

Checks on the final tree 80dddfe5: `flow check --check whitespace` passed; `flow check --command "make -C indigo_test test-driver-test-recording test-ccd-sbig-sdk"` passed. `unit` not run on it (master baseline failure, section 8). `make -C indigo_test test-clean` afterwards; no test process left.

## 12. EthSim2 after the owner reported it reachable (steps 8 and 18), 2026-11-28 13:38-13:45 CET

Address passed at run time only (`CCD_SBIG_ETHSIM_HW_PORT`); `git grep` of the worktree finds it in no
tracked file.

| Time | Process | Result |
| --- | --- | --- |
| 13:38 | `nc -vz -G 3 <address> 5000` (Apple `/usr/bin/nc`) | connection succeeded |
| 13:40 | `arch -x86_64 indigo_test/build/hardware/test_ccd_sbig_ethsim` (generated driver 3.0.0.20, real libsbig.dylib x86_64 under Rosetta) | the SDK opened TCP `<host>:55919 -> <address>:5000` (seen with `lsof -i -p`), the socket stayed in SYN_SENT, `CC_OPEN_DEVICE` returned 34 `CE_SERVER_NOT_FOUND` ("Server Not Found"); 10 run, 0 passed |
| 13:42 | `/usr/bin/python3` socket connect to `<address>:5000`, 3 s timeout | timed out |
| 13:43 | `nc -vz -G 5 <address> 5000` | `connectx ... failed: Operation timed out`; ARP still resolves the VM |

Note on the 13:40 run: the suite reported 10 run, 0 passed (every case needs the network camera). The
SDK reached the right address and port in the right protocol (TCP 5000, address 0x0AD33703 form is
the low 32 bits of the original's value too), so the failure is not the driver's address encoding: from
13:40 on the EthSim2 machine answered no TCP SYN on port 5000 for any process, nc included. It is not a
per-process macOS Local Network restriction (nc, which succeeded at 13:38, failed the same way at 13:43).
A possible cause, not verified: EthSim2 stops accepting after a client that connects and closes without
the SBIG protocol (the nc probes of 13:38 and of the coordinator shortly before). Recommendation for the
owner: restart EthSim2 and do not probe port 5000 with nc before a run.

Per the instruction not to retry in a loop, no further attempt was made.

Step 8 (original via EthSim): prepared but not run. The EthSim suite builds against the original source
(`git show master:indigo_drivers/ccd_sbig/indigo_ccd_sbig.c`) in a scratch directory outside the worktree
(x86_64, the original's SDK code path), with the wheel and AO devices optional because the original
attaches them only when detected at plug; the binary starts and SKIPs without an address. Not run
because EthSim2 stopped answering. No EthSim result exists for either driver, so no original/generated
EthSim comparison and no check of the H10 assumptions (they concern USB, which EthSim cannot exercise
anyway) were possible.

Capabilities EthSim2 simulates or not: not established (no session reached the simulator).
EthSim counts: original 0 run, generated 10 run / 0 passed (blocked at the first case, not recorded).
No record line was written (a run that never reached the simulator is not an EthSim2 result).

Checks on the final tree deb4bbd0 (no worktree change in this round): `flow check --check whitespace` passed; `flow check --command "make -C indigo_test test-driver-test-recording test-ccd-sbig-sdk"` passed. Driver and tests unchanged since the 13:10 record, so no new fake-SDK record. No test, probe or server process left; worktree clean after test-clean.

## 13. EthSim2 after the owner's restart (steps 8 and 18), 2026-11-28 13:47-13:59 CET

Mode: non-interactive simulator (EthSim2 = SBIG Ethernet camera simulator, real libsbig.dylib x86_64
under Rosetta, through "SBIG Ethernet Device"). No probe of port 5000 before or between runs (ARP only);
one process at a time. Address passed at run time only; `git grep -F` of the worktree finds it in no
tracked file.

| Time | Run | Result |
| --- | --- | --- |
| 13:48:03-13:49:51 | step 18: `CCD_SBIG_ETHSIM_HW_PORT=<address> arch -x86_64 indigo_test/build/hardware/test_ccd_sbig_ethsim`, generated driver 3.0.0.20 | **10 run, 10 passed**, ended with a clean disconnect (pseudo device disconnected, SHUTDOWN) |
| 13:50:33-13:58:22 | step 8: same suite built in a scratch directory against `git show master:indigo_drivers/ccd_sbig/indigo_ccd_sbig.c` (original 2.0.0.19; wheel and AO optional) | connect, identity and exposures passed (3 cases), then **hung in "abort and restart"** (defect D30 below); after 7 min with 0 % CPU the process was killed (unclean end of the SDK session) |
| 13:58:38-13:58:51 | recorded run `python3 tools/run_driver_test.py ccd_sbig --hw --target test-ccd-sbig-ethsim --port <address> --type EthSim2 --architecture x64` (generated driver, the suite with the stronger wheel/AO checks) | the suite crashed at its first SDK command: SIGBUS, `KERN_PROTECTION_FAILURE`, "Could not determine thread index for stack guard region", the crashing stack is `SBIGUnivDrvCommand` recursing inside libsbig.dylib (crash report `test_ccd_sbig_ethsim-2026-11-28-135852.ips`) - a stack overflow in the vendor library; the script recorded `- 2026-11-28 13:58 3.0.0.20 mac x64 EthSim2 10/0 Failed` |

Interpretation: EthSim2 worked for the first two sessions and became unusable right after the killed
original-driver session (unclean disconnect while the original was deadlocked). The vendor library then
overflowed its stack at the next open. The indigo_server crash of 11:46 (SIGBUS in libsbig under
CFBundleCreate) has the same signature and may have had the same cause. Per the instruction, no further
attempt was made; EthSim2 needs a restart by the owner, after which the recorded run (command above) can
replace the Failed line.

### Defect found on EthSim2

| ID | Impact | Root cause | Reproducer | Fix |
| --- | --- | --- | --- | --- |
| D30 (original only) | aborting an exposure of 1 s or more can deadlock the whole INDIGO bus (the original hung for good on EthSim2) | the original handles CCD_ABORT_EXPOSURE synchronously in `ccd_change_property` on the client thread, which holds the bus lock; `indigo_ccd_abort_exposure_cleanup()` -> `stop_countdown()` waits for the running countdown task, which waits in `indigo_update_property()` for the bus lock (stack sample of the hung process: main thread `ccd_change_property` c:1585 -> `indigo_ccd_abort_exposure_cleanup` -> countdown cancel waiting; countdown thread and `imager_ccd_temperature_callback` blocked in `indigo_update_property` on the bus mutex) | not reproducible hardware-free in a deterministic way: it needs the countdown task to start running in the microseconds before the abort takes the bus lock (the fake-SDK abort cases passed on the original every time); recorded from the EthSim2 observation | already absent in the generated driver: the abort runs as an urgent handler on the camera queue, not on the client thread (D7 fix), so no bus lock is held while the countdown is cancelled; the generated driver passed the same EthSim2 abort case (13:48) and `D7_no_sdk_on_bus_thread` checks that abort sends no SDK call on the client thread |

### What EthSim2 simulates (from the 13:48 generated run and the original run)

- Camera "SBIG ST-7 3 CCD Camera", device type ST-7, firmware 2.42, serial EthSim002, imaging CCD
  765 x 510 (783360-byte RAW image = 765 x 510 x 2 + header), tracking CCD present.
- Light, dark and 2x2 exposures (0.1 s, 2.5 s), abort and restart: work.
- Cooler: regulation on/off and setpoint accepted, temperature and power change (-0.23 C to -1.91 C,
  power 73.7 within 7 s in the generated run).
- Tracking CCD exposure, also during an imaging exposure (interlock path): works.
- Guide relays N/S/E/W 200 ms: accepted (no physical output, timing not observable).
- Filter wheel: the wheel connects with Auto and accepts moves (the 13:48 run of the older suite
  version moved to slots 2 and 1 and ended OK; model and position count were not printed by that
  version, so they are not established).
- AO: CC_AO_CENTER and CC_AO_TIP_TILT accepted (AO_RESET OK); EthSim2 does not tell whether an AO-8
  is simulated or the commands are only accepted.
- Not exercisable through EthSim2: USB hot-plug, CC_QUERY_USB2 (gap H10 stays open), firmware
  download, several cameras, physical relay timing, CFW-8/CFW-6A.

### Original vs generated on EthSim2

Same camera identity, the same exposures passed on both. Difference: the original deadlocked in the
abort case (D30); the generated driver passed it. No other case of the original ran.

### Counts

EthSim2: generated 10 run / 10 passed (13:48, not through the script); recorded run 10 planned / 0
passed (13:58, SDK crash, simulator stuck); original 4 run / 3 passed, then hung and killed. EthSim
counts are not part of MIGRATION_STATUS.md. Fake SDK unchanged since the 13:10 record (101/101): the
driver and the fake-SDK suite were not changed in this round; only the EthSim suite
(`indigo_test/hardware/test_ccd_sbig_ethsim.c`: wheel waits for the first report and checks the
reached slot, AO also moves DEC, prints wheel positions, AO answer and image size).

Checks on the final tree 1f157df2: `flow check --check whitespace` passed; `flow check --command "make -C indigo_test test-driver-test-recording test-ccd-sbig-sdk"` passed (fake SDK 101/101 inside it). test-clean afterwards, no process left.

## 14a. Recorded EthSim2 run after the second restart, 2026-11-28 14:05-14:07 CET

`python3 tools/run_driver_test.py ccd_sbig --hw --target test-ccd-sbig-ethsim --port <address> --type
EthSim2 --architecture x64` (mode: non-interactive simulator; generated driver 3.0.0.20; the
strengthened suite; no port probe before; one process): **`ccd_sbig: 10/10 OK`**, recorded
`- 2026-11-28 14:05 3.0.0.20 mac x64 EthSim2 10/10 OK`, replacing the 13:58 Failed line (same os,
architecture and type); TEST_SUMMARY.md regenerated. The session ended with a clean disconnect and
SHUTDOWN. No case failed, so no driver or suite change was needed. The original-driver baseline was not
repeated (owner decision: its 3 passed cases and D30 are the baseline).

Capabilities established by this run (in addition to section 13):

- Filter wheel: detected with Auto (so it is an auto-detectable model, not a CFW-8/CFW-6A), 5
  positions; moves to slots 2 and 1 reached the requested slot. The exact model is only in the driver
  log (`Filter wheel <model> with 5 positions`), which the suite does not capture, so the model name is
  not recorded. The suite printed "at slot 0": it reads the value right after connect, before the first
  position report 0.5 s later (the suite's wait ends on the OK state the wheel is defined with); the
  driver behaves as the original here (WHEEL_SLOT carries its previous value until the first report).
- AO: CC_AO_CENTER answers OK, AO_ABS_GUIDE_RA (WEST 20) and AO_ABS_GUIDE_DEC (SOUTH 20) answer OK.

Final EthSim2 counts: generated 10 run / 10 passed (recorded); original 4 run / 3 passed, then
deadlocked (D30). Not part of MIGRATION_STATUS.md (which stays `101 / 0`). README `## Testing` holds
exactly the two records (fake SDK 101/101 OK, EthSim2 10/10 OK) after the owner-approved notes text.
`git grep -F` of the worktree finds the address in no tracked file.

Final summary: simulated (fake SDK) 101 run, 101 passed; simulator EthSim2 10 run, 10 passed;
hardware 0 run, 0 passed.

Checks on the final tree 3d14ddef: `flow check --check whitespace` passed; `flow check --command "make -C indigo_test test-driver-test-recording test-ccd-sbig-sdk"` passed. test-clean afterwards, no process left.
