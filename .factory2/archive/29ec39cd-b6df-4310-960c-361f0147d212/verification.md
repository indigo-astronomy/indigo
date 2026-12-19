# Verification

Baseline: macOS arm64, native universal build. Commands: make Makefile.inc; make init; make -j8 -C indigo_libs all; make -C indigo_drivers/ccd_atik -f ../../Makefile.drv all; make -C indigo_test test-ccd-atik-sdk.

Fresh dependency build encountered libusb undefined internal symbols and missing libftd2xx extraction output. Reused primary checkout built libusb/libftd2xx dependencies and headers in ignored worktree build paths, rebuilt framework/driver from ticket sources. SDK install_name_tool hit long worktree path load-command capacity; shorter build alias used. No dependency source edits.

## Found defects

Infinity serial probing and out-of-order discovery reproduced before the fix. USB identity and event matching fix both, proven by the same regression after regeneration.

## Final test summary

Final non-interactive fake-SDK run: 49 executed, 49 passed. Physical tests: 0 executed, 0 passed; owner deferred.

Final command: MAKEFLAGS=BUILD_LIB=/tmp/atik29-build/lib python3 tools/run_driver_test.py ccd_atik. Log: /tmp/atik-final-run.log. Runner rebuilt the driver, ran all 49 cases and recorded 3.0.0.52 mac arm64 49/49 in README and TEST_SUMMARY. Native driver is universal arm64/x86_64; tests executed arm64 only. SDK minimum deployment-version linker warnings remain (SDK 10.15 versus project 10.10); no new compiler warnings. Generation repeated with identical C/header/main hashes; git diff --check passed.

Guider software timing: fake SDK relay ON/OFF endpoints, all four directions at 20/50/100/250/500 ms, idle and during acquisition, 80 samples excluding warmups. Signed error min/mean/median/p95/p99/max = 0.087/3.406/3.831/5.043/5.053/5.053 ms; standard deviation 1.651 ms, maximum absolute error 5.053 ms. Per-sample requested/measured values and percentage errors are in final log. This is host software timing, not physical relay accuracy.

Coverage limits: no physical Infinity or other hardware tests, Linux/Windows execution, or sanitizer run. Windows API exclusion reviewed against WIN32 SDK header guard. Existing shared CCD/guider/wheel behavior covered by all original tests. No vendor SDK/generator/property changes. Initial internal SDK race cannot be proven eliminated by fake SDK; the physical retest reservation remains necessary.

Baseline result: all 47 existing cases passed. New Infinity regression failed: notification for physical camera 2 attached camera 1; focused serial assertion expected 0 but observed 1. The same regression passes after USB identity change. Baseline stdout retained at /tmp/atik-baseline-test.log; focused before/after at /tmp/atik-repro.log and /tmp/atik-fixed-focus.log.

SDK API inspected in bundled macOS arm64 disassembly: DeviceGetLibUSBDevice returns 0 on success and 1/null for unsupported transport categories, so those legacy entries retain serial fallback. No SDK code changes. Windows branch excludes the API. Intentional behavior difference: Infinity serial probes replaced by USB metadata queries and notification-matched attachment; generated sharing/lifecycle unchanged.

Bundled arm64 RawDevice accessor loads the stored pointer and returns without taking a reference; the driver treats it as borrowed. Unsupported SDK transport categories return error/null and retain serial fallback, covered by legacy_without_usb_identity.
