# Reference trace differences: original 2.0.0.19 vs generated 3.0.0.20

Ticket 6aa32d90-4fd5-4b7c-bbdf-075dccd0b700. Fixtures (committed, compared automatically by the
`reference_trace` case of `test_ccd_sbig_sdk`):

- `indigo_test/fixtures/ccd_sbig/original_reference_trace.txt` - hand-written driver (git master),
  685 lines, produced by the same scenario with the characterization profile `-DSBIG_TEST_ORIGINAL`.
- `indigo_test/fixtures/ccd_sbig/generated_reference_trace.txt` - generated driver, 712 lines (after review round 1).

Both are stable: 3 sequential runs each and 6 concurrent runs each gave identical output.

Command: `diff original_reference_trace.txt generated_reference_trace.txt`. Every difference, by step:

| Step | Difference | Reason | Id |
| --- | --- | --- | --- |
| INIT | no `CFW` OPEN/GET_INFO/CLOSE, `GET_CCD_INFO request=4` and `AO_CENTER` on the probing handle | wheel and AO are not probed at plug (approved design item 3); the wheel probe moved to the wheel connect, the AO is never centred at plug (Q4) | T-plug |
| INIT | `A 'SBIG STT (wheel)'` instead of `A 'SBIG STT (FW8-STT)'`; `SBIG_ADD_WHEEL`, `SBIG_ADD_AO` not defined; `X_SBIG_WHEEL_MODEL` defined on the wheel | renamed device (Q3) and properties (design item 6) | T-names |
| every connect / disconnect | `M "... Connected to <device>"` / `"Disconnected from <device>"` | messages of the generated connection handler | T-messages |
| connect imager | `INFO` DEVICE_VERSION 3.0.0.20; `X_SBIG_FREEZE_TEC` instead of `SBIG_FREEZE_TEC` | version 20 (Q12), X_ prefix | T-names |
| subframe, bin 2 | `CCD_FRAME Busy`, `CCD_BIN Busy` before their Ok | synchronous generated change branch publishes BUSY first | T-busy |
| abort | `CCD_ABORT_EXPOSURE Busy` before Ok | urgent generated change branch publishes BUSY first | T-busy |
| abort, tracking | `CCD_IMAGE Busy IMAGE=0:00000000` instead of `IMAGE=16396:<hash>` on the second and later sessions | D27 fix: CCD_IMAGE no longer points into the image buffer freed at disconnect (the original hash was computed over freed memory) | D27 |
| cooler | message text without the trailing `", "` | message cleanup; the message is sent separately because the generated handler owns the property update | T-messages |
| wheel connect | `CFW model=6 command=4/3/5` (open Auto, GET_INFO, close) before `CFW model=18 command=4` | Auto detection at wheel connect (design 5.5) | T-plug |
| wheel move | `WHEEL_SLOT Busy SLOT=3` first; the repeated request for slot 3 publishes `Busy SLOT=3` then `Ok SLOT=3` (the original's Ok without change was not published) | generated change branch publishes BUSY first | T-busy |
| AO | no `SET_DRIVER_HANDLE` at AO connect; `SET_DRIVER_HANDLE H8` before every `AO_TIP_TILT` / `AO_CENTER`; one `SET_DRIVER_HANDLE` at AO disconnect instead of two | D6 fix (AO commands on the camera's handle under the lock); Q4 (nothing sent at AO connect); the lone SET_HANDLE of the original AO connect/disconnect selected a handle without a command and every later command selects its own handle | D6, T-ao |
| AO | `AO_ABS_GUIDE_RA Busy`, `AO_ABS_GUIDE_DEC Busy`, `AO_RESET Busy` before Ok | generated change branches | T-busy |
| network connect | `OPEN_DEVICE ip=0xc0a80064` instead of `ip=0x6400a8c0a80064` | D26 fix: the address is built from the resolved dotted form, no garbage above bit 31 | D26 |
| network connect | no `GET_CCD_INFO request=4`, no CFW probe; `A 'SBIG STF-8300 (wheel)'`, `A 'SBIG STF-8300 (AO)'` | wheel and AO always attached (design item 3) | T-plug |
| network connect | message "Connecting" instead of "Conneting" | typo | T-messages |
| network disconnect | detach order AO, wheel, guider, imager (slaves first) | transactional network lifecycle, the master stays valid until last (design 6) | T-detach |
| unplug | one `QUERY_USB2` per camera and removal event instead of `x2`; detach from the last logical device to the first | generated unplug with `unplug_match`; since review round 1 the decision is made once per camera and event (M1), before it was one query per logical device (`x5`) | T-query, T-detach |

No difference in any exposure, readout, interlock (SC_LEAVE_SHUTTER, END_SKIP_DELAY), temperature
poll, cooler, relay or CFW move sequence: those SDK command sequences are identical, including the
temperature-poll positions of this scenario (the D11 fix changes polls only in the last 4 s before a
readout, which the trace scenario does not reach).

Differences not visible in this scenario but covered by dedicated cases: the D1-D27 fixes
(verification.md section 5), T-handle (the imager waiting for the tracking CCD releases the lock and
selects the handle once per poll; `imaging_waits_for_tracking`), T-capacity (four USB cameras;
`capacity_four_cameras`), T-hotplug (bounded discovery retries instead of the "hotplug is broken"
alert; `arrival_before_sdk_ready`), T-shutdown (Q1; `shutdown_with_network_camera_connected`).

Not visible in this scenario (its wheel reports its position): a wheel without position report is
published Busy at connect until the move to slot 1 ends (review N2, `wheel_initial_move_busy`); the
original published Ok and accepted a second move during the first one.

EthSim2 (verification.md section 13): with the same suite, the original deadlocked when aborting an
exposure (D30, abort handled on the client thread under the bus lock); the generated driver passed all
10 cases. The real SDK reported the same camera identity to both.
