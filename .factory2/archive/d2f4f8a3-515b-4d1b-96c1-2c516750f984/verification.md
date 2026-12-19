# Verification

Baseline command: MAKEFLAGS=BUILD_LIB=/tmp/atik53-build/lib python3 tools/run_driver_test.py ccd_atik --no-record. Existing root framework/dependency build libraries and headers copied to ignored isolated build paths; driver and fake-SDK sources rebuilt in ticket worktree. Short build alias avoids SDK dylib load-command path capacity. No vendor sources changed.

## Found defects

Non-Infinity serial probes are the intended pre-fix reproducer; same regression will verify physical identity matching and topology stability.

## Final test summary

After review correction: 54 simulated tests executed, 54 passed; hardware tests executed/passed: 0/0. Final command: MAKEFLAGS=BUILD_LIB=/tmp/atik53-build/lib python3 tools/run_driver_test.py ccd_atik. Log: /tmp/atik53-review-final.log. Recorded result: 3.0.0.53 mac arm64 fake SDK 54/54 OK. Driver rebuilt universally for macOS arm64/x86_64; generation reproducible. Physical verification deferred under reservation 311e8a2a-fcea-4f3b-8897-638a9620196a. Linux/Windows runtime and sanitizer testing remain unperformed.

Final guider timing, same 80-sample method below: signed error min/mean/median/p95/p99/max = 0.063/6.244/7.375/10.028/10.049/10.049 ms; standard deviation 3.334 ms, max absolute error 10.049 ms. Per-sample values in final log; host software timing only.

Pre-review recorder: 51 executed, 51 passed. Physical tests executed/passed: 0/0 (owner deferred).

Command: MAKEFLAGS=BUILD_LIB=/tmp/atik53-build/lib python3 tools/run_driver_test.py ccd_atik. Log: /tmp/atik53-final.log. Recorded README/TEST_SUMMARY result: 3.0.0.53 mac arm64 fake SDK 51/51 OK. Includes all 49 preserved cases plus USB identity/topology and no-topology fallback regressions.

Baseline: original 49 cases passed. New non-Infinity USB regression fails on version 52 with expected serial probes 0, observed 1. Baseline log /tmp/atik53-baseline.log; reproducer /tmp/atik53-repro.log.

Updated old characterization: malformed serial-string case explicitly uses unsupported USB transport so it still exercises serial validation. Capacity recovery now sends notifications for previously unattached cameras rather than relying on duplicate notifications attaching arbitrary other cameras. New regression explicitly requires duplicates to leave attachment count unchanged.

Focused post-fix usb_models_identity_and_topology passes: identical non-Infinity models attach in event order, duplicate notifications attach nothing else, a fallback entry cannot steal a USB event, all three camera/guider/wheel interfaces share one handle, reordered SDK indices reconnect correctly, physical replug with new USB address preserves the topology suffix, and delayed SDK disappearance does not prevent physical detach. A test-observer naming issue for unique guider/wheel names was corrected during test development; production behavior was unaffected.

Topology choice: use existing indigo_get_usb_path, accepting only a nonempty bus-plus-port path, with bus/address fallback. No USB handle is opened for descriptor serials. First model name remains unsuffixed, so attachment order may still change names; README states this limitation.

Native driver build: universal x86_64/arm64 macOS library, version 3.0.0.53. Repeating unchanged generator produced identical .c/.h/_main.c hashes. SDK deployment-target linker warnings persist (SDK built for 10.15, project target 10.10); no new compiler warnings. Windows API absence is preserved with the same WIN32 guards; Windows and Linux execution were unavailable; sanitizer testing was not performed. No SDK or generator changes.

Guider timing in pre-review suite: fake-SDK relay ON/OFF endpoints, all four directions at 20/50/100/250/500 ms, idle and during acquisition, 80 samples excluding warmups. Signed error min/mean/median/p95/p99/max = 0.038/2.902/3.041/5.036/5.051/5.051 ms; standard deviation 1.724 ms, max absolute error 5.051 ms. Per-sample requested/measured values and percent errors in /tmp/atik53-final.log. These are host software measurements, not physical relay validation.

## Review correction: delayed mixed discovery

Reviewer reproduced an arrival consumed by an unrelated fallback entry before the USB camera became SDK-visible. Successful fallback attachment cancelled the event retry, leaving the USB camera absent. The permanent Infinity/non-Infinity regressions fail before the correction with unexpected early fallback attachment. They use an immediate queue marker rather than draining all future retries, so SDK visibility is delayed within the existing retry window. The review probe drained that window; after the correction such a drain deliberately waits its full three seconds.

Correction: read the existing generated retry state in sdk.plug and defer serial fallback until its final attempt (six retries at 0.5 seconds). Every attempt still gives a matching USB entry priority. Windows keeps immediate serial behavior. No generator code or reference ownership is changed. Identification remains bounded by the existing discovery window; enumeration arriving only after that window requires another event, as with other exhausted discovery retries. Legacy-only discovery can now take approximately three seconds on Linux/macOS.

The three focused review regressions passed after correction (/tmp/atik53-review-focused.log); before correction both mixed-discovery cases failed at early attachment count (expected 3, observed 4), /tmp/atik53-review-repro.log. No test expectations were weakened. Repeated generation remains byte-identical.
