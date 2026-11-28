# Plan: ccd_sbig migration

Ticket 6aa32d90-4fd5-4b7c-bbdf-075dccd0b700. Atomic steps from `design.md` section 11. State is one of
pending, in progress, done, blocked, deviated. Evidence details are in `verification.md`.

| # | Step | State | Result |
| --- | --- | --- | --- |
| 1 | Baseline build and existing `test-ccd-sbig-sdk` (9 AO cases) on mac arm64 | done | Driver builds (universal; arm64 slice is the stub, libsbig.dylib is x86_64 only, linker warns and ignores it for arm64). Existing suite 9/9 pass. |
| 2 | Fake SDK skeleton + native wrapper TU, port the nine AO cases | done | `ccd_sbig_fake_sdk.h`, `ccd_sbig_sdk_driver.c`; nine AO cases ported as `ao_*`, pass on the original. |
| 3 | Fake extended to exposure/readout/temperature/relays/CFW/AO and discipline checks | done | Whole command set modelled in one step with step 2 (deviation: no separate fake self-test cases; the fake is exercised by the 57 P/O cases, model decisions in verification.md section 2). |
| 4 | P and O cases against the original | done | 57 run, 57 passed, twice. |
| 5 | R cases (D1-D24) against the original, recorded as expected baseline failures | done | 29 reproducers (`--known-defects`), 29 fail as expected; new defects D25 (bias exposure time) and D26 (ipAddress high bits, audit) found. |
| 6 | Sanitizer target | done | `test-ccd-sbig-sdk-sanitize`: D2, D3, D16 reported by UBSan/ASan; D1 and D9 fail functionally only (ASan did not flag D1 `pds[-1]`). 18 P cases fail in the sanitizer build only through D3. |
| 7 | Reference trace of the original (committed fixture) | done | `fixtures/ccd_sbig/original_reference_trace.txt`, 685 lines, three identical runs. |
| 8 | EthSim baseline on the original | partly done (13:50: 3 cases passed, then D30 deadlock) | libsbig.dylib crashes (SIGBUS in CFBundleCreate) at the first SBIGUnivDrvCommand under Rosetta; TCP 5000 of the EthSim2 machine: "No route to host". Evidence in verification.md section 7. |
| 9 | `.driver` written, generated, built, Xcode entry | deviated | `indigo_ccd_sbig.driver` written by hand (no reverse extraction: the source had no annotations) directly with the target structure of design section 3, so steps 9-16 were one implementation pass instead of eight; generator clean (two known hidden warnings), reproducible, builds; Xcode entries added. |
| 10 | Low-level layer (plain mutex, begin/end, transactional open/close) | done (in step 9) | `sbig_mutex`, `sbig_begin/end`, transactional `sbig_open`/`sbig_close`; open_failures, D17, two_cameras_lock_discipline pass. |
| 11 | Exposure state machine | done (in step 9) | finalizer, abort, interlock, TEC; CCD/dual-CCD/acquisition cases, D5, D12, D14, D15, D19, D21, D25 pass; new D27 found by ASan and fixed. |
| 12 | Temperature on_timer | done (in step 9) | cooling cases and D11 pass. |
| 13 | Guider | done (in step 9) | guider cases, D4, D10, D18, D23, D24 pass; timing in verification.md 6c. |
| 14 | Wheel (X_SBIG_WHEEL_MODEL) and AO | done (in step 9) | wheel N cases (Q5, Q6) and AO cases, D2, D6, D7, D8, D20 pass. |
| 15 | Hot-plug (plug/unplug_match, reservation, retries, names) | done (in step 9) | discovery cases, D1, D9, D22, capacity_four_cameras, arrival_before_sdk_ready pass. |
| 16 | Ethernet pseudo device, on_init/on_shutdown; remove original profile | done | Ethernet and shutdown cases pass; SBIG_TEST_ORIGINAL profile, the O case and `--known-defects` mode removed, reproducers are regular cases; suite 98/98. |
| 17 | Final trace comparison, `trace-differences.md` | done | generated fixture committed, every difference justified in trace-differences.md. |
| 18 | EthSim repeat on the migrated driver | done (14:05, 10/10 recorded) | suite `test_ccd_sbig_ethsim` built (x86_64, Rosetta); one run: CE_SERVER_NOT_FOUND from CC_OPEN_DEVICE, EthSim2 not reachable. Pending owner (network). |
| 19 | Documentation, MIGRATION_STATUS, Xcode, version, reproducibility | done | PROPERTIES.md, MIGRATION_STATUS.md status columns (Comment untouched), Xcode, version 0x03000014, regeneration identical; README notes proposal in readme_proposal.md (not applied); CHANGELOG list as ticket note. |
| 20 | Recorded run `tools/run_driver_test.py ccd_sbig`, AGENTS.md lists | done | 98/98 OK recorded; ccd_sbig removed from both off-limits lists, EthSim paragraph added; `run_driver_test.py --architecture`. Commits are made by Factory at close. |
| R1 | Review round 1: M1, S1, N2, N3, fake-SDK snprintf; N1 recorded as limitation | done | 3 new cases (failed before, pass after); suite and sanitizer 101/101; recorded run 101/101; verification.md section 11. |
| E1 | EthSim after the owner reported it reachable | blocked | nc succeeded at 13:38; the SDK at 13:40 got no answer (SYN_SENT, CE_SERVER_NOT_FOUND), python and nc timed out at 13:42-13:43; original EthSim build prepared in scratch; verification.md section 12. |
| E2 | EthSim after the owner restart | partly done | generated 10/10 (13:48); original hung in abort (D30, original only) and was killed; the recorded run then crashed in libsbig (stack overflow) because EthSim2 was stuck: recorded `EthSim2 10/0 Failed`; owner restart needed for the recorded rerun. verification.md section 13. |
| E3 | Recorded EthSim2 run after the second restart | done | `EthSim2 10/10 OK` (14:05) replaces the Failed line; wheel 5 positions (Auto), AO answers; verification.md section 14a. |
