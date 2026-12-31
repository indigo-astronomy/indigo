# INDIGO Guider Agent - Adaptive Optics Guiding

Revision: 30.12.2026 (draft)

Author: **Peter Polakovic**

e-mail: *peter.polakovic@cloudmakers.eu*

## Overview

The Guider Agent can correct guide-camera drift through the mount, an adaptive optics (AO) device, or both. `AGENT_GUIDER_OUTPUT` selects which path runs; the device selections only choose the devices it uses. AO moves the image within its finite optical travel. It does not replace the mount's tracking, polar alignment, or pointing.

This guide describes the delivered agent behavior and its current device and client limitations. AO here means two-axis image displacement, not wavefront correction. Its response rate is limited by guide-camera exposure and readout, image processing, and device commands; it is not an independent high-speed loop running between guide frames.

## Selecting a mode

Select the guide camera with `FILTER_CCD_LIST` and the mode with `AGENT_GUIDER_OUTPUT` on the Guider Agent. Select the devices the mode needs with `FILTER_GUIDER_LIST` and `FILTER_AO_LIST`:

| Mode | `AGENT_GUIDER_OUTPUT` | Devices needed | How corrections are made |
| --- | --- | --- | --- |
| Mount only | `GUIDER` (default) | Guider that drives the mount | The selected RA and Dec correction algorithms calculate mount guide pulses. A selected AO is not used. |
| AO only | `AO` | Compatible AO (relative or absolute deflection) | AO corrects image drift on both axes; no mount correction or offload is sent, and a selected guider is not used. |
| AO and mount | `BOTH` | Guider that drives the mount and compatible AO | AO corrects image drift; mount pulses gradually take over its sustained displacement and perform dithers. |

`AGENT_GUIDER_OUTPUT` is saved with the other agent settings and reset to `GUIDER` by the agent's reset to defaults. A calibration or guiding process starts only when every device its mode needs is selected and connected; otherwise `AGENT_START_PROCESS` ends in ALERT with a message such as **"AO output selected but no AO device is available"** or **"Guider output selected but no guider device is available"**, and no other mode is used instead. The mode is fixed for the whole process: a change of `AGENT_GUIDER_OUTPUT` while a process runs is refused with a warning and the value is kept.

A mount device selected elsewhere is not enough: combined guiding needs a **guider output connected to that mount**. A selected guider may be a mount's logical guider or a camera's wired guide port. Keep normal mount tracking active in every mode. Stop the process before changing its mode or device selection.

Use a client exposing generic INDIGO properties to configure and operate AO. The current built-in Guider web panel has no AO or `AGENT_GUIDER_OUTPUT` selector and requires a selected guider to display its calibration and guiding controls; it does not provide a complete AO-only workflow.

### Device compatibility

The agent drives either an AO with relative `AO_GUIDE_RA` and `AO_GUIDE_DEC` commands, or an AO that publishes the absolute-deflection properties `AO_ABS_GUIDE_RA` and `AO_ABS_GUIDE_DEC` and neither relative property. A device that publishes both kinds is driven through the relative properties. In both cases it requires a repeatable centre through `AO_RESET.CENTER` and reliable completion states. It reads the command maximum and step size from the AO properties. An AO "unit" is the driver's command unit, not seconds or pixels.

* The [Starlight Xpress AO driver](../indigo_drivers/ao_sx/README.md) exposes relative integer steps. Its maximum of 50 units is the maximum **single command**, not the mechanism's measured travel from centre. The agent splits larger corrections into commands and carries fractional step remainders between corrections.
* The current [SBIG driver](../indigo_drivers/ccd_sbig/README.md) hides the relative AO properties and exposes `AO_ABS_GUIDE_RA` and `AO_ABS_GUIDE_DEC` instead. The agent drives these absolute properties: it keeps the deflection the device confirmed since the last confirmed centre and sends that deflection plus each correction as the new target. A target beyond the item maximum is not sent. This path is validated with a simulated absolute AO only; it has not been run with SBIG AO hardware.

The agent estimates position by accumulating confirmed relative moves from a confirmed centre, or for an absolute AO from the last confirmed target since a confirmed centre; it does not read an encoder position. Do not move or centre the AO from another client while the agent is using it. For a relative AO, reliable travel calibration also depends on the driver reporting travel limits through ALERT, and the agent cannot independently distinguish a persistent transport fault reported as ALERT from a physical limit. For an absolute AO the item maximum is the limit, an ALERT is always treated as a failure, and after a failed or unconfirmed request the position is unknown until the next confirmed centre.

## Calibration and starting a run

Use **Calibrate** to measure the outputs of the selected mode, **Calibrate and guide** to measure and then start guiding, or **Guide** to reuse valid calibration:

| Mode | Calibration sequence | Calibration needed to guide |
| --- | --- | --- |
| Mount only | Mount backlash clearing and directional guide pulses | Mount angle and guide speeds |
| AO only | AO travel and image response | AO angle, both scales and all four directional travel values |
| AO and mount | AO first, then mount | Both AO and mount calibration |

AO calibration is separate from mount calibration. It does not use the mount calibration step in seconds. It first centres and searches for travel in west, east, north and south, counting confirmed moves. For a relative AO two consecutive ALERT replies establish a limit. For an absolute AO the limit is reached when two consecutive targets would exceed the item maximum; they are not sent, so the measured travel is the item range rounded down to whole search steps. Suspect measurements are retried; substantially asymmetric travel is measured again to check repeatability. A limit that cannot be found, zero travel, failed centring or unconfirmed movement fails calibration.

After measuring travel, the agent takes a centred reference image and then measures west, east, north and south in turn, each series ending with a fresh centred image: centre, west, centre, east, centre, north, centre, south, centre. A series starts with a small probe of 3 % of that direction's travel (at least one AO step), enlarged fourfold until the star moves at least 1.5 px, which estimates the image shift per AO unit. Three points at one, two and three equal steps follow. A step is a whole number of AO steps and at most a sixth of the direction's travel, so the points stay within half of it; with Selection or Weighted selection detection it also moves the star at most half of the selection radius, so a large image response no longer loses the star. The star position at each point is corrected by the drift interpolated between the centred images before and after the series at the middle of its exposure, which removes linear tracking drift and most of a slowly varying periodic error; the selection is reset to the star of the previous centred image before each centred image. The corrected points are used to fit the image displacement per AO unit; the full measured travel is still saved for guiding. It checks for sufficient movement, approximately linear response and agreement between opposite directions. It also requires the unsigned angle between the two fitted AO image-response vectors to be within **90° ± 10°**, accepting **80° through 100° inclusive**. This check is independent of image rotation, mirroring and the two response scales. An angle outside this range fails calibration with **"AO axes are not perpendicular: &lt;angle&gt;° (expected 80° to 100°)"**, reporting the measured angle from 0° to 180° to two decimal places, and follows the failed-calibration cleanup described below. Successful calibration saves:

* `AO_ANGLE`: AO orientation relative to the guide image, in degrees.
* `AO_SCALE_RA` and `AO_SCALE_DEC`: pixels per AO unit; the Dec scale can be negative for a mirrored image.
* `AO_TRAVEL_NORTH`, `AO_TRAVEL_SOUTH`, `AO_TRAVEL_EAST` and `AO_TRAVEL_WEST`: confirmed travel from centre in each direction, in AO units.

These items are in `AGENT_GUIDER_SETTINGS`. A successful AO calibration finishes by centring, then saves the measured values. A failure or abort before this final acceptance leaves the calibration values cleared and requests a centre without waiting for its confirmation; recalibrate before guiding. An abort received during a successful final centre does not prevent the measured values from being saved. In that case, calibration-only completes with OK; if another phase was requested, the pending abort stops that next phase.

Allow enough guide-camera field and selection radius for calibration movement. If the star leaves its search area or a centred image does not find it, calibration fails with a message naming the series; increase the selection radius or choose a suitable full-frame detection mode. [Detection Modes](INDIGO_GUIDER_DETECTION_MODES.md) explains the choices: Centroid is intended for bright extended targets, not ordinary star fields. Drift is compensated only as far as it is smooth between two centred images; keep it small compared with the selection radius over one series.

Every AO guiding start centres the AO before taking its new reference and resets dithering offsets. This can shift the image. Start guiding and let it settle before starting science exposures. Recalibrate after changing the camera/AO orientation, binning, optical configuration or AO device; saved numbers are not proof that they still describe the current setup.

For combined guiding, supply current mount coordinates and side of pier through the related Mount Agent as for mount-only guiding. These affect mount pulse conversion and meridian-flip handling. AO image response has its own calibration and is not adjusted by the mount declination factor. Combined calibration and combined guiding refuse to start above an absolute declination of 89 degrees; a calibration refused at its start keeps the stored AO and mount calibrations. If the mount passes the limit during the AO calibration, that one is completed and saved and the mount calibration is refused; if it is beyond the limit at the end of the mount calibration, that one fails and the previous mount calibration is put back. AO-only calibration and guiding do not apply that mount limit.

## How the correction loop differs

### Mount only

The existing mount-guiding path uses the chosen RA and Dec algorithms, such as PI, Hysteresis, Linear Trend, Predictive PEC, Multi Kernel GP or Resist Switch where supported. Their gains, history and prediction settings apply to this path. See [Correction Modes](INDIGO_GUIDER_CORRECTION_MODES.md).

### AO only

AO correction uses a proportional controller on the measured image error projected onto the AO's calibrated axes. It has its own aggressiveness and minimum error; the mount RA/Dec correction algorithms, their integral or predictive settings, and mount pulse limits do not control AO movement.

| AO setting | Default | Meaning |
| --- | --- | --- |
| `AO_AGGRESSIVITY` | 80% | Fraction of the measured axis error requested as an AO correction; range 0–150%. |
| `AO_MIN_ERROR` | 0.1 px | Axis errors below this value produce no AO correction; range 0–5 px. |
| `AO_BUMP_THRESHOLD` | 50% | Combined-mode mount offload threshold; has no effect in AO-only mode. |

The agent checks calibrated directional travel before and after rounding each correction. With a positive AO step it carries the rounding remainder to the next correction. Devices with continuous movement receive commands rounded to 0.001 units without a carried remainder. If rounding would exceed the available travel, the agent sends only whole steps that fit and clears the remainder. The deadband and a failed movement also clear the remainder. For Selection and Weighted Selection the [selection margin](INDIGO_GUIDER_DETECTION_MODES.md#mode-1-selection) applies per calibrated axis. AO acts on both axes even if mount Dec guiding is disabled or restricted to one direction.

A steady tracking error eventually uses up AO travel because no mount offload is available. The agent reports **"AO travel exhausted"** when a requested correction exceeds the available travel, clamps the correction, and keeps guiding. This warning is not an automatic failure or an automatic recenter. Residual drift can grow until the star is lost. Improve tracking, reduce sustained drift, or use combined guiding if the AO repeatedly approaches its limits.

### AO and mount

AO runs the same proportional correction loop. The mount takes over the slower, sustained AO displacement through **offload** or **bump** pulses. It does not independently run the selected mount correction algorithms on each guide frame. Selecting Predictive PEC, for example, does not add a predictive mount controller to combined mode. The offload path uses calibrated mount speeds, angle, current declination and side of pier, minimum/maximum pulse lengths, and the mount Dec direction restriction; it does not apply the normal mount-controller gains. With **Apply Dec backlash** enabled, a Dec mount pulse opposite to the previous one is extended by the calibrated Backlash divided by the Dec speed, as in classic mount guiding; the extension is not limited by the maximum pulse length, is not shown in the Dec correction statistics, and the next offload pulse waits until the extended pulse has ended.

Ordinary offload uses a smoothed AO position with 20% weight for the latest position. It starts when either axis reaches `AO_BUMP_THRESHOLD` of its directional travel and stops when smoothed travel falls to half that threshold. With the default 50% threshold, the release level is 25%. The threshold is configurable from 5% to 95%.

At 90% actual travel used, an urgent offload takes account of actual AO displacement and residual image drift instead of waiting for the smoothed threshold. Ordinary offload requests only the displacement the AO still holds on each axis. As the mount takes over, subsequent AO corrections bring the AO back toward centre; normal offload does not issue an AO centre command.

The agent continues exposures and AO corrections throughout a mount pulse. A successful pulse is complete only after the requested duration has elapsed and every commanded axis reports OK; a prompt command acknowledgement cannot end the pulse early. The agent then waits for a frame exposed entirely after completion before judging the offload or issuing the next pulse. A BUSY axis remains subject to the normal completion timeout. If the guider reports a failure early, no commanded axis remains BUSY, and Continue is selected, the error is reported without waiting for the requested duration, but no new mount pulse is sent before that duration has elapsed because another commanded axis may still be moving.

The message **"AO mount offload does not keep up with the drift"** appears once per offload episode after three completed offload pulses without a fall in actual travel used, or immediately at 90% actual travel. It is a warning: guiding and offload continue. Check polar alignment, actual mount guide rate, mount calibration, permitted Dec directions and pulse limits. A one-direction or disabled mount Dec output may be unable to offload the displacement that the AO can correct.

### Dark frame and defect map

Warm pixels and clusters near the guide star shift its measured position and make AO corrections chase a fixed pattern. Capture a master dark with `AGENT_START_PROCESS.CAPTURE_DARK` at the guiding exposure, binning and mode, and turn on `SUBTRACT_DARK` or `USE_DARK_DEFECT_MAP` in `AGENT_PROCESS_FEATURES`. The correction applies to every frame the agent analyses, in all outputs, including AO calibration. A process does not start (ALERT with the reason) while the selected item has no master for the current camera, exposure, binning, mode and frame. A master that stops matching while guiding runs, for example after an exposure change, stays applied until the next start checks it again. On one-shot-colour cameras the agent equalises the Bayer channels before the dark is applied, so `SUBTRACT_DARK` may leave part of a warm pixel; use `USE_DARK_DEFECT_MAP` with such cameras. See the guider agent section of [PROPERTIES.md](PROPERTIES.md) for the capture and storage details.

### Camera stream

With single exposures every AO frame pays the camera's exposure start and readout overhead, so short exposures leave the AO idle for much of each cycle. Turn on `AGENT_PROCESS_FEATURES.USE_STREAMING` to take the AO and BOTH guiding frames from the camera's `CCD_STREAMING` instead. The item is read when a process starts; changing it during a run takes effect at the next start. Calibration, mount-only guiding and dark capture always use single exposures; PREVIEW also streams when the item is on.

The stream runs with the guiding `EXPOSURE` and endless count, and the agent sets `CCD_STREAMING_SETTINGS.UPDATE_LIMIT` to 0 for the run so that no frame is held back, restoring the previous value afterwards. The agent always analyses the newest frame. A frame that was exposing while the AO or the mount moved would show a smeared or displaced star, so after each AO correction, offload pulse or dither move the agent waits for the first frame that arrives one exposure after the move and then discards `AGENT_GUIDER_SETTINGS.STREAM_SKIP_FRAMES` more (0-10, default 1). This wait also applies when two successive dither changes return to the same offset between frames. Raise the skip count for cameras that deliver frames from an internal queue; 0 suits cameras whose frame arrival matches the exposure end. `AGENT_GUIDER_STATS.SKIPPED_FRAMES` counts the stream frames of the run that the agent did not analyse: those discarded after moves and those replaced by a newer frame while the agent was still busy with the previous one. Set `DELAY` to 0 when streaming: the stream already provides the settling time.

A change of the guiding exposure, frame (including the agent's own subframe), binning or camera mode restarts the stream. A camera without a writable `CCD_STREAMING` falls back to single exposures with the message **"The camera has no CCD_STREAMING, using single exposures"**. If the camera ends the stream or disconnects, the capture fails with **"Camera stream ended"**; if no frame arrives within the exposure plus ten seconds, the stream is restarted once, and a second silence fails the capture with **"No frame from the camera stream"**. A failed capture follows the existing failure handling. The stream is stopped through `CCD_ABORT_EXPOSURE` whenever the process ends, fails or is aborted. Known limitation: the stream is stopped a few milliseconds after `AGENT_START_PROCESS` reports the end of the process, so a `CAPTURE_DARK` or another use of the camera started immediately after a streamed process may meet a stream that is still running. With a remote camera that sends only image URLs, the agent downloads the newest frame and skips the rest, as a best effort.

## Dithering

Mount-only and combined guiding support the normal dither trigger and its settling process. The strategy, amount and settling controls remain those described in [Dithering](INDIGO_GUIDER_DITHERING.md). With combined guiding, the AO **holds its current position during the active dither** and mount pulses move the field to the new reference. AO correction resumes when dithering finishes. This prevents AO from absorbing the requested field shift instead of moving the mount.

The normal `AGENT_GUIDER_DITHER.TRIGGER` request is **rejected in AO-only mode** with ALERT and the message **"Dithering needs a guider, it is not available with AO only"**. Disable automated imager dithering when using AO only.

Direct writes to `AGENT_GUIDER_DITHERING_OFFSETS` are a separate low-level interface: the current handler still accepts them in AO-only mode, and AO then follows the changed reference within its available travel. This is not the supported trigger/timeout workflow and does not move the mount. The handler also retains the mount Dec-mode projection rules, so these writes should not be treated as a general AO-only dithering facility. Use combined guiding for normal imaging dithers.

## States, failures and stopping

The process property `AGENT_START_PROCESS` is BUSY while calibration or guiding runs, and statistics report the current phase. In combined **Calibrate and guide**, the process stays BUSY from the calibrations into guiding, and the switch moves from calibration and guiding to guiding when guiding starts; an abort that arrives between calibration and guiding ends the process with OK before guiding starts. Wait for the guiding switch and guiding phase before treating that sequence as active guiding. Successful calibration-only ends with OK; an unhandled failure ends with ALERT and a failed phase. Aborting an active guiding run ends with OK and a done phase. The AO remains at its last position when guiding stops, so stopping itself does not deliberately shift the image; the next AO process centres it.

The existing guiding-error policy also governs lost-star handling: fail stops, continue waits for stars, and reset waits and establishes a new reference. Resetting a reference may change the framing being held. Camera or image-processing errors that are not a lost-star condition stop the loop; this includes a camera stream that ended or stopped delivering frames (see [Camera stream](#camera-stream)).

An AO move that fails or is not confirmed makes its position uncertain. Without **Continue on guiding error**, the run stops. With Continue selected, the next usable frame causes a centre attempt before further corrections, and that pre-centre frame is not used to correct. Failed centring is retried on later usable frames. The agent adjusts selected-star search positions by the known displacement, but unknown partial motion can still make reacquisition difficult. Centre recovery can visibly shift the image.

An AO command has a five-second completion wait, and a centre request has a twenty-second completion wait. A centre wait completes even if an abort arrives, to retain a known position if possible. Startup centring failure prevents the run from starting. A failed or timed-out mount offload pulse stops combined guiding unless Continue is selected. There is no automatic fallback from AO operation to mount-only guiding.

## Reading statistics and logs

`AGENT_GUIDER_STATS` separates mount pulses from AO movement:

| Item | Meaning |
| --- | --- |
| `CORR_RA`, `CORR_DEC` | Requested mount correction pulses in seconds; zero in AO-only guiding. |
| `AO_CORR_RA`, `AO_CORR_DEC` | AO correction command values in AO units. A failed command is not proof of actual movement. |
| `AO_OFFSET_RA`, `AO_OFFSET_DEC` | Estimated offset from centre accumulated from confirmed commands, in AO units. |
| `AO_TRAVEL_RA`, `AO_TRAVEL_DEC` | Percentage of calibrated travel used in the current direction, capped at 100%. |

Positive AO offsets mean west and north; negative offsets mean east and south. These axes are the AO's calibrated axes, which need not align with the mount. Drift and RMSE use mount-calibrated axes in combined mode and AO-calibrated axes in AO-only mode. Arcsecond values require a valid guide-camera pixel scale. Watch residual drift together with AO travel: a quiet guide graph can coexist with an AO nearing its limit.

When guider logging is enabled, AO runs include the selected AO, its settings and calibration in the log header, and add **AO RA Corr**, **AO Dec Corr**, **AO RA Offset** and **AO Dec Offset** columns to the existing CSV data. Mount-only logs retain their existing columns. Selected mount-controller settings may still appear in an AO log header; they do not mean those algorithms run in the AO correction/offload path.

## Implementation references

The behavior above is defined by the [Guider Agent source](../indigo_drivers/agent_guider/indigo_agent_guider.c), the [SX AO source](../indigo_drivers/ao_sx/indigo_ao_sx.driver), and the [SBIG source](../indigo_drivers/ccd_sbig/indigo_ccd_sbig.driver). Property names and units are also listed in the [properties reference](PROPERTIES.md).
