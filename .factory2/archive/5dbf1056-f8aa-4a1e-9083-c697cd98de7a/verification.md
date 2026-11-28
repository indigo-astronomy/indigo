# Verification

## Environment and baseline

macOS arm64. Worktree-local Makefile.inc and build directories; copied existing external library/header prerequisites only. The framework was rebuilt before production edits. Baseline commands: make -C indigo_test test-ccd-sbig-sdk and normalized --print-trace comparison.

## Found defects

All five findings were reproduced before fixes and now pass their regressions. Safe instrumentation observes and purges pending ownership while device storage remains valid; no stale callback executes on freed storage.

| Defect and observable impact | Root cause and production fix | Regression |
| --- | --- | --- |
| Removal retains connection work or loses cleanup of an actual session | Generated detach skips DISCONNECTED/BUSY; per-interface on_detach purges driver_queue and invokes only the pending disconnect handler | R_pending_* |
| Failed INIT leaves attached callbacks and probing handle | Generated queue/registration failures omitted driver cleanup; opt-in on_init_failure invokes idempotent SBIG cleanup | R_init_queue/register |
| Failed pulse replacement loses software stop deadline | Old finalizer was canceled before SDK success; cancel only after success and preserve replacement error through retained finalizer | R_guide_* |
| Completed exposure discarded when finalizer is delayed | Deadline was checked before hardware status; query completion first, keep timeout for incomplete/failed status | R_late_imager/tracker, D5_completion_timeout, R_status_deadline |
| Image metadata can describe next-exposure bins | Shared formatter read mutable live bins; additive explicit-bin API and SBIG snapshot call, plus SDK mode derived from captured bins | R_bins_*, shared image unit |
| Late Ethernet shutdown request hides established session | NULL-queue rejection changes public state to ALERT; eth_detach also recognizes actual child/private-data ownership while excluding a pending connect with no children | R_ethernet_late_shutdown/pending_connect |


## Baseline results

`make -j8 -C indigo_libs all` rebuilt the universal framework in the ticket worktree. The initial dependency attempt hit a bundled libusb x86_64 link failure; existing compatible external binaries/headers were copied from the primary build and timestamped after worktree creation, then the framework build passed. No vendor source was changed. `make -C indigo_test test-ccd-sbig-sdk`: 101/101 passed on version 20, including normalized reference-trace comparison and pulse timing.

New `INDIGO_TEST_CASE_FILTER=R_ make -C indigo_test test-ccd-sbig-sdk`: 32 run, 1 passed, 31 expected baseline failures. Pending-connect and five pending-disconnect cases detect retained queued ownership before generated free; instrumentation purges violations while storage is valid and never executes stale callbacks. Queue-create and registration failures retain the Ethernet device. All 18 guide axis/replacement/fault combinations fail original-deadline or error visibility contracts. Four FITS BIN/MODE snapshot cases fail metadata. Late tracking completion fails after the readout gate exceeds 12 seconds; late imaging currently passes because its tracker-wait phase defers exposure start (a preservation case).

Lifecycle fixes pass all 8 new ownership/INIT tests. Initial audit also identified a preexisting `CC_GET_DRIVER_HANDLE` failure path that can lose the acquired probing-handle id; this lies inside handwritten on_init rather than either approved generated failure exit and is not changed or claimed fixed. The approved rollback assumes that earlier handle acquisition produced its saved id.

## Implementation checks

The SDK-only hook runs at exactly the two approved generated exits. Its reverse extraction required opt-in SDK transport annotations because legacy extraction misclassified SDK blocks as logical devices/libusb. Annotation emission and parsing are restricted to opted-in definitions; six omitted-hook transport fixtures (virtual, serial, libusb, HID, SDK USB, SDK without USB) generated 18 byte-identical files with old/new generators. Generator token tests: 5/5; architecture suite: 21/21 (including 89 attribute cases).

The driver retires connection tasks in each logical on_detach after bus removal, and completes DISCONNECTED/BUSY sessions via the generated handler. Ethernet pseudo-device owns equivalent cleanup. Both INIT exits and six USB ownership cases passed. Guide replacement now preserves its finalizer until successful application; finalizers retain per-axis replacement ALERT. Transactional requests do not use the blind release fallback; finalizer fallback preserves cached opposite-axis state. All 18 guide replacements passed. Exposure completion now queries hardware first, retaining the deadline for incomplete/failed status. Image conversion uses the captured bins and SDK mode is derived from the same snapshot. Four FITS BIN/MODE cases passed; shared FITS/XISF/TIFF explicit-bin and legacy wrapper checks passed (3 unit cases).

First expanded full run: 136 planned, 133 passed, 3 failed. Two test-harness corrections followed: status fault count became persistent (1000 calls exhausted before the 12-second deadline at 2 ms polling), and pseudo-device removal now runs through the real driver queue before shutdown rather than injecting a new request after queue deletion. The remaining trace difference was only the expected 3.0.0.20 to 3.0.0.21 INFO version. Preserved baseline trace: reference_trace_v20.txt; updated current fixture only for that version. No SDK command ordering changed in the characterization scenario. Subsequent new-regression run: 35/35 passed. Full final run pending.

Additional lifecycle regression found in the approved shutdown audit: after generated shutdown deletes driver_queue, a late rejected Ethernet CONNECTION changes state to ALERT while its real child/session ownership remains. IS_CONNECTED alone then skipped the serial-port disconnect. eth_detach now also recognizes its existing eth_private_data ownership; an unexecuted CONNECTED/BUSY request with no children is canceled without treating it as established. Four Ethernet queue/late-shutdown cases pass, including safe pending connect. This is covered by R_ethernet_late_shutdown, R_ethernet_pending_connect, R_ethernet_child and R_ethernet_pseudo.

A subsequent full 136-case runner preview was 134/136: newly strengthened next-frame pixel assertions incorrectly assumed CCD_MODE retained ROI. The framework intentionally restores full-frame dimensions on CCD_MODE, so expected next-frame geometry was corrected to full sensor dimensions; acquisition snapshot assertions remain unchanged. The current suite has 138 cases. All unsuccessful attempts remain recorded here.

## SDK audit and acceptance mapping

Read the bundled SBIGUDrv.pdf using PDFKit text extraction. The fake SDK's relevant contracts agree with pp. 9–13 and 20: handle selection precedes per-camera commands/close; only one readout may run across cameras/CCDs; START_EXPOSURE2 dimensions are binned pixels; imaging completion occupies status bits 1:0 and tracking 3:2; START_READOUT geometry must agree with READOUT_LINE; relay durations are hundredths of seconds and zero cancels the selected direction. No fake-device behavioral change was needed. Fault/ownership controls are confined to test translation units and use real queues, bus detach and real image processing.

| Acceptance area | Concrete evidence |
| --- | --- |
| Pending USB connect/disconnect, each logical cleanup branch, active exposure/pulse, second-camera survival and reacquire | R_pending_connect, R_pending_disconnect_imager/tracker/guider/wheel/ao; pre-free pending-task count, real handle count, no updates after detach, sibling image and replug image |
| Ethernet child/pseudo cancellation, pending connect, late request after queue deletion | R_ethernet_child, R_ethernet_pseudo, R_ethernet_pending_connect, R_ethernet_late_shutdown |
| Failed queue allocation/USB registration and fresh recovery | R_init_queue, R_init_register; no bus devices/handles/callback/queue before any retry, harmless shutdown, fresh init/connect/image |
| Failed same-direction/reversal/zero guide replacement on both axes, each selection/status/write fault | R_guide_0_0_0 through R_guide_1_2_2; original OFF deadline, preserved ALERT/opposite-axis pulse, successful next pulse |
| Late completed imaging/tracking exposures | R_late_imager, R_late_tracker; real readout gate held 13 seconds, status accepted, exactly two readouts/images and deterministic pixels |
| Incomplete/status-error deadline and recovery | D5_completion_timeout and R_status_deadline; no readout/image on failure, END_EXPOSURE, fresh exposure after persistent status fault removed |
| Acquisition metadata and accepted next settings | R_bins_0_0, R_bins_0_1, R_bins_1_0, R_bins_1_1; one FITS card per bin/pixel-size key, dimensions/payload, SDK start mode, next RAW image, BIN and MODE separately on both CCDs |
| Shared-image compatibility | explicit_binning_and_legacy_wrapper in test_ccd_fits_header: FITS/XISF/TIFF encode explicit asymmetric bins and pixel sizes while live properties remain unchanged; old wrapper uses live bins |
| Generator compatibility | SDK hook parse/invalid non-SDK/round-trip for USB and startup-only SDK; architecture suite; omitted-hook 18-file byte comparison; regenerated SBIG output |
| Preserved capabilities | Existing 101-case suite retains discovery/capacity/multiple identities, shared connection orders, USB/Ethernet, cooling/ABG/TEC, CCD geometry/Bayer/fractional countdown/abort, wheel model/persistence/motion/failures, AO reset/corrections/failures, normalized SDK/property trace and guiding timing |

Unsupported streaming, gain/offset and other unexposed controls are outside SBIG's supported capability set. No serial-motion helper applies to this SDK camera. Hardware, physical relay accuracy, EthSim2, Linux and Windows were not tested. The production macOS build includes real x86_64 SDK code and the established arm64 unsupported fallback; fake-SDK execution is native arm64.

## Final recorded results

- `flow check --command 'python3 tools/run_driver_test.py ccd_sbig'`: **138/138 passed**, macOS arm64 fake SDK, SBIG **3.0.0.21**. README and generated TEST_SUMMARY updated. Historical EthSim2 version-20 record preserved.
- `flow check --command 'make -C indigo_test test-ccd-sbig-sdk-sanitize'`: **138/138 passed**, AddressSanitizer/UBSan, no reported errors. The existing target instruments the driver and harness, links the normal worktree framework, and disables LeakSanitizer because Apple Clang does not provide it. No whole-framework sanitizer claim is made.
- Generator architecture **21/21 passed**, including 89 attribute cases; token/hook regressions **6/6 passed**.
- Shared image unit **3/3 passed**, including six explicit-bin/legacy codec combinations. Canonical driver-directory regeneration produced byte-identical `.c`, `.h`, `_main.c`. Omitted-hook comparison produced 18 byte-identical outputs across six transport fixtures. Both image API symbols are exported.
- Final configured `whitespace`: passed. Configured `unit`: **failed in an untouched scheduler baseline**, `test_visibility_kept_only_with_starts`, `indigo_test/unit/test_agent_scheduler_plan.c:1394`, `info.compact_value > info.value`. Isolated worktree execution fails identically. The unchanged primary source compiled into `/tmp/sbig-scheduler-baseline` against the primary pre-ticket scheduler archive and libindigo also fails identically. No scheduler edits or test weakening were made. The configured gate remains unresolved and the ticket is not ready for closure.

The targeted checks ran at tree `b7205471219d1bd59ab94dc5a5a42b61617de256`; the subsequent configured checks ran at `8c20e8d2e72ea96e0c1660e43a0c90f94f4e0575`, differing only in generated README/TEST_SUMMARY run records. There were no production/test-source changes between those check snapshots. Exact commands, durations and temporary logs are retained by Factory.

## Guiding timing

Measured at fake-SDK relay ON/OFF edges with monotonic time, all four directions, requests 20/50/100/200/500 ms, two warm-ups discarded and five samples per direction/duration. Each workload has 100 measured samples; workloads are idle and concurrent camera exposure. These are software timing measurements, not physical relay accuracy. Functional checks require correct directions and finite bounded completion independently of these statistics.

```text
GUIDE_TIMING idle 20ms n=20 error_ms min=0.26 mean=3.25 median=3.69 p95=4.98 p99=5.04 max=5.04 sd=1.56 max_abs=5.04
GUIDE_TIMING idle 50ms n=20 error_ms min=0.27 mean=4.00 median=4.41 p95=5.03 p99=5.04 max=5.04 sd=1.13 max_abs=5.04
GUIDE_TIMING idle 100ms n=20 error_ms min=0.13 mean=3.16 median=3.55 p95=5.05 p99=5.05 max=5.05 sd=1.76 max_abs=5.05
GUIDE_TIMING idle 200ms n=20 error_ms min=0.49 mean=3.72 median=4.33 p95=5.04 p99=5.07 max=5.07 sd=1.59 max_abs=5.07
GUIDE_TIMING idle 500ms n=20 error_ms min=0.56 mean=2.86 median=2.75 p95=5.01 p99=5.04 max=5.04 sd=1.43 max_abs=5.04
GUIDE_TIMING idle all n=100 error_ms min=0.13 mean=3.40 median=3.91 p95=5.04 p99=5.05 max=5.07 sd=1.56 max_abs=5.07
GUIDE_TIMING exposing 20ms n=20 error_ms min=1.28 mean=3.63 median=3.95 p95=5.04 p99=5.04 max=5.04 sd=1.12 max_abs=5.04
GUIDE_TIMING exposing 50ms n=20 error_ms min=0.37 mean=3.77 median=4.49 p95=5.05 p99=5.06 max=5.06 sd=1.59 max_abs=5.06
GUIDE_TIMING exposing 100ms n=20 error_ms min=1.05 mean=3.68 median=4.41 p95=5.05 p99=5.05 max=5.05 sd=1.49 max_abs=5.05
GUIDE_TIMING exposing 200ms n=20 error_ms min=0.81 mean=2.90 median=3.06 p95=5.04 p99=5.05 max=5.05 sd=1.42 max_abs=5.05
GUIDE_TIMING exposing 500ms n=20 error_ms min=1.31 mean=3.91 median=4.15 p95=5.05 p99=5.07 max=5.07 sd=1.00 max_abs=5.07
GUIDE_TIMING exposing all n=100 error_ms min=0.37 mean=3.58 median=4.06 p95=5.05 p99=5.06 max=5.07 sd=1.39 max_abs=5.07
```

| Workload | Requested ms | Mean actual ms | Mean signed error % |
| --- | ---: | ---: | ---: |
| idle | 20 | 23.25 | 16.25 |
| idle | 50 | 54.00 | 8.00 |
| idle | 100 | 103.16 | 3.16 |
| idle | 200 | 203.72 | 1.86 |
| idle | 500 | 502.86 | 0.57 |
| exposing | 20 | 23.63 | 18.15 |
| exposing | 50 | 53.77 | 7.54 |
| exposing | 100 | 103.68 | 3.68 |
| exposing | 200 | 202.90 | 1.45 |
| exposing | 500 | 503.91 | 0.78 |

## Final test summary

Final simulated driver executions: **276 run, 276 passed** (138 normal plus 138 sanitizer). Baseline and intermediate unsuccessful attempts are listed above and are not included in that final total. Hardware: **0 run, 0 passed**. No EthSim2 run. The configured native unit check failed on the independently reproduced scheduler baseline; it is not counted as passing. Independent code review and that unresolved configured gate remain for the coordinator.
