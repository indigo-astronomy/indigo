# SBIG lifecycle, guiding and exposure corrections

Ticket: `5dbf1056-f8aa-4a1e-9083-c697cd98de7a`

Status: design for owner review; no implementation or test execution authorized by this document alone.

## Scope and evidence

Correct the five findings in the ticket while preserving supported USB/Ethernet cameras, both CCDs, guider, wheel and AO behavior. Keep the generated `.driver` source authoritative. No new public properties, generator-wide lifecycle rewrite, unrelated driver changes, or hardware operations are proposed.

This design comes from read-only inspection of the clean ticket worktree at driver version `3.0.0.20`, including the SBIG source/generated output, fake SDK and suite, generator, bus detach, queues and CCD image processing. The existing README records 101/101 fake-SDK tests and 10/10 EthSim2 cases; those are historical records, not verification of these findings or this proposed change. No builds, driver tests, sanitizer runs, or hardware tests were executed for this design. All five findings still require baseline regression evidence before fixes.

Recommended implementation: driver-only changes for findings 1, 3 and 4; one explicitly opt-in generator failure hook for finding 2; one additive shared CCD function for finding 5. The latter two are concrete approval choices below. Approval of this design must not be interpreted as implicit approval of an unspecified generator or framework diff.

## 1. Removal must retire pending connection work and the real session

### Evidence

`indigo_tools/indigo_generator.c:2486` emits removal through `indigo_detach_device(device)` followed by free. `sdk.unplug` runs **before** that detach. `indigo_libs/indigo_bus.c:931` removes the device from the bus under `device_mutex` before calling its detach callback. Bus property dispatch uses the same mutex, so entry into the detach callback is the appropriate boundary after existing bus dispatch has finished and future bus requests cannot find the device.

The generator's `write_c_detach()` at line 2184 already supports per-device `on_detach`, after its normal connected-session disconnect and before base-class detach. This is sufficient for SBIG: no generator removal hook is needed. A purge only in `sdk.unplug` would leave a request-enqueue window before bus unregister.

`IS_CONNECTED` requires CONNECTED and OK. A queued disconnect already has DISCONNECTED/BUSY, so generated normal detach skips its session cleanup. Generated connection handlers decrement the shared session count and close the last reference; calling them indiscriminately for a pending connect would be wrong. The connection-request guard rejects changes while BUSY and duplicate requests, making DISCONNECTED/BUSY the pending-disconnect case under this serialized lifecycle.

### Proposed change

Add `on_detach` to all five SBIG logical device blocks. First remove that logical device's pending tasks from `driver_queue`. Then, only if its public connection is DISCONNECTED/BUSY, invoke its own generated connection handler to complete the disconnect. Normal connected detach has already run that handler and changed the state to OK; an unexecuted CONNECTED/BUSY request must be canceled without decrementing the session count.

Use the existing generated handlers: `imager_ccd_connection_handler`, `guider_connection_handler`, `guider_ccd_connection_handler`, `wheel_connection_handler` and `ao_connection_handler`. Each is defined before its corresponding detach callback in current generated output. Keep their generated cancellation, property cleanup, reference counting and final low-level close. Do not add an `opened` flag, manually adjust `PRIVATE_DATA->count`, or duplicate per-interface cleanup.

These hooks also cover the logical Ethernet camera devices, which use the same templates. Its existing post-detach purge in `sbig_eth_remove_cameras()` becomes redundant and should move into the shared hook location. The handwritten Ethernet pseudo-device `eth_detach()` needs the equivalent purge and pending-disconnect handling using `eth_connection_handler()`. Preserve its existing removal of child devices, which run the shared logical-device hooks. No extra SDK close belongs to the pseudo-device.

Preserve slave-before-master detach and one private-data/USB-reference release per physical camera. `indigo_queue_remove()` supports removal from its own worker without waiting for that worker. Do not drain the queue from a removal callback or wait while holding a mutex needed by queued work. Audit the existing generated shutdown route together with the new hooks, including a NULL queue in late Ethernet cleanup.

### Acceptance evidence

Use isolated fake USB lifecycle cases with controlled scheduling boundaries. Cover a pending connect, an established session with pending disconnect, and a connection request accepted before bus unregister. Cover the master and each distinct logical cleanup branch, an active exposure/pulse, Ethernet children, a surviving sibling/second camera, and reconnect. Assert actual fake-SDK handle/ref counts and stop/end operations, bus disappearance, no calls or publications after detach/free, and no lost cleanup or negative shared counts. Run the same cases under address/undefined sanitizers. A test-only observer may expose scheduling barriers; production detach, bus routing and queues must execute normally.

## 2. INIT must roll back driver-owned resources before failure returns

### Evidence and limitation

SBIG `on_init` opens the global probing driver handle and attaches the Ethernet pseudo-device before generated SDK initialization creates `driver_queue` and registers USB callbacks. The queue-creation and callback-registration failure branches at generator lines 2734–2750 return FAILED with `last_action = SHUTDOWN`, without running SBIG cleanup. A subsequent shutdown can therefore be a no-op. Relying on a later INIT is insufficient.

There is no existing hook at those failure exits. Replacing generated entry points, wrapping allocation/libusb functions with driver macros, or maintaining handwritten hot-plug code would obscure ownership. A narrow opt-in generator addition is preferable.

### Concrete generator proposal requiring separate approval

Introduce driver-level `on_init_failure { ... }`, valid only for `sdk` drivers in this change. Omission emits exactly the existing output. Add its code-block pointer to `driver_type`, parse it at driver scope, validate its SDK-only applicability after parsing, retain its annotation on reverse extraction, and emit it in the reverse-extracted definition when present. Do not change the execution position or meaning of `on_init` or `on_shutdown`.

Emit the supplied block at exactly these existing SDK INIT exits:

1. Queue creation failed: after the error log, before `last_action = SHUTDOWN` and FAILED return; `driver_queue` is NULL.
2. USB hot-plug registration failed: after existing `indigo_queue_delete(&driver_queue)`, before `last_action = SHUTDOWN` and FAILED return.

The effective generated change at each exit is the insertion of the owner's rollback block. The block has driver-entry scope (`action`, `info`, driver globals), performs only driver-owned cleanup, and must not create new asynchronous work or return early. It is not automatically invoked by a return written inside `on_init`; that block remains responsible for failures of its own acquisitions. It must not run on successful INIT, repeat INIT, or normal shutdown.

SBIG opts in with a call to one shared, idempotent driver cleanup helper used also by `on_shutdown`: detach/free the pseudo-device and any child resources, close the acquired global probing handle under `sbig_mutex`, then invalidate/reset its owned pointers and handle. Generated queue/callback ownership stays generated. Ensure the helper tolerates the failure stage's NULL queue and unconnected pseudo-device. Preserve normal Ethernet shutdown behavior and do not close another camera's selected SDK handle accidentally. Check all acquisition/cleanup branches touched by extracting this helper; any additional defect outside the two specified failure exits must be reported rather than silently widening this ticket.

Compatibility: drivers omitting this hook generate byte-for-byte identical output. Only SBIG opts in. No automatic regeneration of other drivers or change to their shutdown order is proposed. Add a concise hook contract to `indigo_docs/DRIVER_GENERATOR_MIGRATION.md` and generator regression fixtures covering omission, SDK use, invalid non-SDK use and extraction/regeneration.

### Acceptance evidence

Add fail-once controls for the driver queue creation and libusb registration test boundaries. Each failed INIT must return with no attached SBIG devices, retained probing handle, registered callback or live driver queue. Assert zero stale bus properties/callback ownership without requiring another INIT. Then verify harmless shutdown and successful fresh INIT/connect/shutdown. Exercise the ordinary driver-loader removal path, or a faithful lifecycle harness that observes its cleanup contract, so success is not merely eventual recovery through the driver's entry point. Keep fault controls confined to the test translation unit and retain real queue/deletion behavior whenever creation succeeds.

## 3. Failed guider replacement must retain a stop obligation

### Evidence and proposed change

Both RA and DEC handlers cancel their active finalizer before `sbig_relays_update()` succeeds. A failed handle selection, relay-status query or activation leaves the old hardware pulse active with no software deadline, despite the public ALERT result. The SDK command's 50-second timeout is only the existing fallback.

Make replacement transactional on the serialized camera queue: retain the old finalizer while attempting the replacement, and cancel it only after the relay change succeeds. Successful nonzero replacement schedules its new finalizer; successful zero/stop cancels the old one and completes. Failure publishes ALERT while the original finalizer remains responsible for releasing the prior pulse at its original deadline. Do not reschedule that deadline relative to the failed request or reset the opposite axis.

Keep failure visible when the retained finalizer later releases the old pulse: its successful release must not erase the failed replacement's ALERT. A small per-axis replacement-error latch, cleared on a successfully applied new request, is preferable to deriving operation ownership from a property that a newer queued request may already have marked BUSY. Preserve failures of the release itself as ALERT and preserve the existing finite SDK fallback if communication remains unavailable. This ticket does not introduce indefinite retries or promise a hardware stop when all SDK commands fail.

### Acceptance evidence

For both axes, exercise a running pulse followed by a failed same-direction replacement, reversal and zero request. Inject each relevant SDK failure independently, allow communication to recover, and verify the original relay OFF edge by the original software deadline (with a functional scheduling allowance), ALERT visibility, independent other-axis behavior and successful next pulse. Distinguish original-deadline completion from the SDK's 50-second auto-expiration. Retain successful replacement/cross-axis cases and normal pulse timing measurement at fake SDK ON/OFF edges, with the existing all-direction 20–500 ms idle/acquisition sampling and statistics. These are software timing results, not physical relay accuracy.

## 4. Query completion before applying the exposure deadline

The current finalizer tests `complete_deadline` before querying hardware. The shared camera queue and process-global SDK lock can delay a completed exposure's finalizer behind another readout.

Move the existing completion-status query ahead of the timeout decision. A successful complete status proceeds to the existing readout even if the callback is late. If incomplete or status cannot be obtained, sample monotonic time after the bounded query: before the deadline retain the existing retry behavior; at/after the deadline retain the existing end-exposure/failure cleanup and ALERT. Do not extend/reset the deadline, remove it, change shutter ordering or infer completion from time alone. The tracker-wait phase retains its current behavior.

Use fake-SDK gates to delay one completed CCD behind another legitimate readout until its deadline has passed. Verify status is consulted, exactly one readout occurs, actual pixels and the client image are delivered, and the exposure ends OK. Include both CCD roles as applicable to their shared-queue branches. Retain a truly incomplete exposure at the deadline and a status-query failure through the deadline: both must end ALERT, stop/clean up correctly, publish no success image and permit recovery. Check abort/disconnect after delayed work, without enlarging the suite into an unrelated timing benchmark.

## 5. Image binning metadata must describe the acquisition snapshot

### Evidence and alternatives

SBIG already snapshots frame, binning, bit depth and SDK readout parameters in `sbig_ccd`. `indigo_process_image()` at `indigo_libs/indigo_ccd_driver.c:1725` takes geometry explicitly but reads binning from live properties at line 1750; FITS, XISF and TIFF paths derive pixel sizes from those bins. `CCD_MODE` also updates binning in the base driver. D21 currently changes only CCD_FRAME and checks RAW output.

Appending XBINNING/YBINNING/XPIXSZ/YPIXSZ as extra FITS keywords is not a correct fix: the formatter appends them after standard cards, leaving duplicate contradictory values, and this would not fix the other image formats. Temporarily replacing live bin values or pointers around image processing races the synchronous CCD_BIN/CCD_MODE handlers and can overwrite an accepted next-exposure setting. Rejecting all mid-exposure bin changes is a behavior change and is not the preferred solution.

### Concrete framework proposal requiring scope approval

Add `indigo_process_image_with_binning()` in the existing CCD public header and implementation, with the same parameters as `indigo_process_image()` plus explicit integer horizontal/vertical binning. Move the existing implementation into that new entry point; keep `indigo_process_image()` as an ABI-compatible wrapper that reads live bins and forwards them, preserving all existing callers. Pass those explicit bins to private `raw_to_tiff()` as well. FITS and XISF already use local bin variables and should use these arguments consistently. Preserve current pixel-width/height information from the connected CCD's read-only sensor properties; only the bin factor is mutable in the identified case.

SBIG alone calls the new function using `ccd->bin_x` and `ccd->bin_y`. The image and its metadata then share the same acquisition snapshot while live CCD_BIN/CCD_MODE settings remain accepted for the next exposure. Do not add a general metadata object, change property definitions, mutate the live device, or alter user FITS-header override behavior. This is an additive symbol and a narrowly parameterized internal conversion change, not a new required API for other drivers. Check platform export conventions before implementation; keep any required export update limited to that symbol.

### Acceptance evidence

Extend the SBIG suite to change CCD_BIN and, separately, CCD_MODE after acquisition starts. Capture the actual client BLOB and parse FITS cards: assert one standard card for each of XBINNING, YBINNING, XPIXSZ and YPIXSZ, correct snapshot values, NAXIS1/2 and pixel payload. Compare against recorded START_EXPOSURE/START_READOUT mode and dimensions, so correct metadata cannot hide incorrect acquisition. Verify accepted live settings remain visible and the next exposure uses them. Cover imaging and tracking CCDs and representative binned/unbinned transitions; preserve D21 RAW geometry coverage and Bayer behavior.

Add narrow shared-image tests for the new explicit-bin function versus the unchanged wrapper, including XISF and TIFF metadata because their common plumbing is touched. Do not rely only on a unit test of formatting: the SBIG integration case must use the real image processor and client BLOB. No new properties are proposed, so `PROPERTIES.md` needs no property addition/removal; update existing authoritative API documentation as needed for the new function contract.

## Implementation and verification sequence

1. Obtain the decisions below, including an explicit test-run mode. Before production edits, record the baseline, supported-platform limitations, hardware decision and atomic implementation plan in the ticket's required records. Keep this design as the single design-stage artifact.
2. Extend only the SBIG fake SDK/harness and relevant shared/generator regression fixtures. Run the existing SBIG scope against version 20 and capture normalized SDK/property traces; record new regressions as expected baseline failures without weakening assertions. No physical devices, remote EthSim2 or external services are needed for these five regression contracts.
3. Implement driver detach and rollback changes, including only the separately approved generator hook. Regenerate SBIG and inspect all lifecycle differences. Verify the lifecycle regressions before proceeding.
4. Implement guider and completion ordering changes; verify actual SDK events and public results. Implement the separately approved image API and SBIG snapshot call; verify the BLOB contracts and old-call compatibility. Increment SBIG `version` above 20 once for the completed fix and regenerate its checked-in `.c`, `.h` and `_main.c`.
5. Run the full requested SBIG fake-SDK scope after fixes, including existing wheel/AO and trace cases, plus its address/undefined sanitizer target. Run generator regressions and shared CCD unit tests appropriate to approved changes. Inspect reproducible generation, source whitespace, property counts/visibility, custom X_ names, finalizer-generated state/update ownership and version increase. Do not regenerate or test off-limits drivers.
6. Record the final driver run through `python3 tools/run_driver_test.py ccd_sbig`, in the ticket worktree, under the explicitly approved simulator mode. Use `flow check` for the actual check commands and final-tree results; the configured unit check applies if the framework, unit tests or test Makefile changes. Keep the full repository suite outside this ticket. Record baseline/final counts, expected failures resolved, simulator limitations and unavailable platforms. Update the driver README testing record and generated TEST_SUMMARY through the established recording tools. No hardware validation is claimed. Obtain independent review before Factory closure.

Existing focused targets include `make -C indigo_test test-ccd-sbig-sdk` and `make -C indigo_test test-ccd-sbig-sdk-sanitize`. These are planned commands, not executed evidence. Existing macOS fake-SDK tests compile the production SDK branch natively, while the real bundled macOS SDK is x86_64; a native fake result does not certify the real SDK or other platforms. If a generator fixture adds a persistent file, register it in the appropriate project group; never add this ticket or `.factory2` to Xcode.

## Owner decisions

1. Approve or reject the exact opt-in `on_init_failure` generator extension described in section 2, separately from ordinary SBIG implementation. If rejected, stop the dependent INIT fix and discuss an alternative; do not work around it by editing generated C or replacing generator-owned lifecycle code.
2. Approve or reject the additive `indigo_process_image_with_binning()` framework scope in section 5. Recommended: approve to retain accepted mid-exposure settings without races. If rejected, decide explicitly whether a changed policy that refuses bin/mode changes during exposure is acceptable; that alternative is not silently authorized.
3. Confirm the intended execution mode for the implementation's driver runs. Recommended: non-interactive simulator using the fake SDK, with no physical-hardware or EthSim2 run for this ticket. This design stage has run no driver tests.
