#  INDIGO Script based Sequencer
Revision: 22.11.2026 (draft)

Authors: **Peter Polakovic** & **Rumen G. Bogdanovski**

e-mail: *rumenastro@gmail.com*

## License

INDIGO Astronomy open-source license.

## Overview

The Sequencer is a JavaScript library ([Sequencer.js](Sequencer.js)) executed by the INDIGO **Scripting Agent**. It lets you describe an imaging session - device selection, slewing, focusing, guiding, capturing, meridian flips, etc. - as an ordered list of high level steps and then execute it, while the agent publishes live progress and state as INDIGO properties so a GUI can visualize and control the run.

A sequence is built by creating a `Sequence` object and calling helper methods on it. Each helper call does **not** execute anything immediately - it only appends one (or several) *microsteps* to an internal array. The sequence is executed only when `start()` is called. This two phase design (build, then run) is what allows the GUI to render the whole sequence up front and track which step is currently running.

## Use

Before the first sequence is created, the content of [Sequencer.js](Sequencer.js) must be executed as a script by setting it as the value of `AGENT_SCRIPTING_RUN_SCRIPT_ITEM` in the `AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY` of the Scripting Agent. This defines the `Sequence` class and registers the internal event handlers.

The Scripting Agent also embeds the copy of `Sequencer.js` it was built with and offers it to every script as the read-only global string `indigo_sequencer_source`. A script can load that copy instead of sending the whole text:

```js
(0, eval)(indigo_sequencer_source);
```

The indirect `eval` evaluates the library in global scope, exactly as `AGENT_SCRIPTING_RUN_SCRIPT` does. The agent never evaluates the embedded copy itself: until a script loads the library either way, `Sequence` is undefined and no sequencer property is defined. The string can be neither replaced nor deleted, and it can be read, for example to compare it with another version of the library. A Scripting Agent built before the embedded copy was added has no `indigo_sequencer_source`, so a script checks `typeof indigo_sequencer_source === "string"` before it relies on it.

The library may be executed again at any time; clients usually send it before every script they run. A reload keeps a running sequence and an enabled meridian flip, together with their loop and flipper state, and sends the message "Sequencer reloaded, the running sequence continues". Only an idle sequencer is replaced by the reloaded definitions.

## State: under development

## Quick start

```js
var sequence = new Sequence("M42 LRGB");

sequence.load_config("Simulators");
sequence.enable_cooler(-10);
sequence.slew(5.5879, -5.3897);
sequence.wait(5);
sequence.sync_center(10);

sequence.enable_dithering(2, 30, 0);
sequence.enable_meridian_flip(true, 0);

sequence.calibrate_guiding(0.5);
sequence.start_guiding(1.5);
sequence.set_directory("/Users/Shared");

sequence.send_message("capturing luminance frames");
sequence.select_filter("L");
sequence.focus(10);
sequence.capture_batch("M42", 20, 120);

sequence.send_message("capturing red frames");
sequence.select_filter("R");
sequence.focus(10);
sequence.capture_batch("M42", 10, 300);

sequence.send_message("capturing green frames");
sequence.select_filter("G");
sequence.focus(10);
sequence.capture_batch("M42", 10, 300);

sequence.send_message("capturing blue frames");
sequence.select_filter("B");
sequence.focus(10);
sequence.capture_batch("M42", 10, 300);

sequence.send_message("capturing done");
sequence.stop_guiding();
sequence.disable_cooler();
sequence.park();

sequence.start();
```

## Building a sequence

### Creating the sequence

```js
var sequence = new Sequence("Sequence name");
```

The name is optional; if omitted it defaults to an empty string. It is reported to clients in the `SEQUENCE_NAME` property.

### Adding steps

Call helper methods (documented in [Step reference](#step-reference) below) in the order you want them executed:

```js
sequence.select_filter("R");
sequence.focus(10);
sequence.capture_batch("M42", 10, 300);
```

Remember that calling a helper only records the step - nothing is sent to the hardware until `start()` is called.

### Loops

`repeat(count, block)` records a loop. The `block` is an anonymous function containing the loop body; it is expanded (unrolled) `count` times when the sequence is built, so the GUI shows the full progress. Loops may be nested.

```js
sequence.repeat(3, function() {
	sequence.send_message("capturing red frames");
	sequence.select_filter("R");
	sequence.focus(10);
	sequence.capture_batch("M42", 10, 300);
	sequence.send_message("capturing green frames");
	sequence.select_filter("G");
	sequence.focus(10);
	sequence.capture_batch("M42", 10, 300);
	sequence.send_message("capturing blue frames");
	sequence.select_filter("B");
	sequence.focus(10);
	sequence.capture_batch("M42", 10, 300);
});
```

By default the per-step state of the loop body is reset on each iteration so the GUI reflags the steps as they run again. This can be turned off with `disable_reset_loop_content_state()` (and back on with `enable_reset_loop_content_state()`).

### Executing the sequence

```js
sequence.start();
```

`start(imager_agent, mount_agent, guider_agent)` optionally accepts the device names of the agents to drive. When omitted they default to `"Imager Agent"`, `"Mount Agent"` and `"Guider Agent"` respectively:

```js
sequence.start("Imager Agent @ observatory", "Mount Agent @ observatory", "Guider Agent @ observatory");
```

`start()` also selects the solver agent automatically. Solver agents are mutually exclusive on one server, so the `"Platesolver Agent"`, `"Astrometry Agent"` or `"ASTAP Agent"` loaded on the host of the imager agent given to `start()` is used, otherwise the local one, otherwise one loaded on another host. An imager agent which is not loaded does not count, its host is not used. With no solver agent `"Astrometry Agent"` is assumed, on the host of the loaded imager agent, otherwise local. A `select_imager_agent()` step does not change the solver agent. Use the `select_solver_agent()` step to choose another solver agent or one loaded later by the sequence. Every `start()` selects the solver agent again. The selected solver agent is used while it is loaded, also when the imager agent or a solver agent on its host appears later; when it is replaced during the sequence, the solver steps, the abort and the meridian flip select a loaded one again in the same way, and the sequence keeps using the new one.

#### Agents of an owner

A client that controls the sequencer, e.g. the Scheduler Agent from its START to its stop, makes itself its *owner* by calling `indigo_sequencer_take({ name, imager, mount, guider, solver })` in a script on the Scripting Agent; `solver` empty means the automatic choice described above. It is published by `SEQUENCER_OWNER`, see [Properties published during execution](#properties-published-during-execution). While the sequencer has an owner:

- every `start()`, whoever calls it, runs the sequence on the agents of the owner; the agents given to `start()` are ignored, and when any of them differs from the owner's agent one message names each ignored agent and the agent used, see [Sequence messages](#sequence-messages). No sequence is refused. A `start()` while another sequence runs changes nothing, the running sequence keeps its agents.
- the `select_*_agent()` steps do not change the agents; a step naming another agent sends a warning and the sequence continues. `select_solver_agent()` is ignored also when the owner leaves the solver to the automatic choice, and is then compared with the solver selected.
- a solver set by the owner is used without a fallback to another loaded solver agent: when it is not loaded, the solver steps fail and the meridian flip fails with `Meridian flip failed (no solver agent is loaded)`.
- the meridian flip uses the agents of the owner, also when it was enabled by an earlier sequence and starts while the sequencer is idle.
- a `set_directory()` step that changes the storage root sends a warning that the images saved in the new storage root are not listed for download once it changes again, see [FITS headers & file naming](#fits-headers--file-naming). A script tells that the sequencer has an owner from `indigo_sequencer_owner`, which is `null` without one.

The owner is kept when clients send the library again; a restart of the Scripting Agent clears it. `indigo_sequencer_release(name)` releases the sequencer only when `name` is the owner, and `SEQUENCER_RELEASE` releases it by hand, e.g. after the Scheduler Agent that owned it has gone. The agents a sequence runs on are not changed by a release; sequences started afterwards use the agents they ask for. The ownership is cooperative: any script on the Scripting Agent can call these functions.

`estimate()` returns counts of the built sequence for a duration estimate, without starting anything: `{ exposure, frames, operations, slow, waits, unknown }`. `exposure` is the total exposure time and `frames` the number of frames of the capture steps, `slow` the number of slow steps per type, an object with the keys `FOCUS` (`focus()`, `focus_ignore_failure()`), `PRECISE_GOTO` (`precise_goto()`), `SLEW` (`slew()`), `SYNC_CENTER` (`sync_center()`), `PARK` (`park()`), `HOME` (`home()`), `DOME_SLEW` (`dome_slew()`), `DOME_PARK` (`dome_park()`), `DOME_OPEN` (`dome_open()`), `DOME_CLOSE` (`dome_close()`), `CALIBRATE_GUIDING` (`calibrate_guiding()`), `COOLER` (`enable_cooler()`), `FILTER_CHANGE` (`select_filter()`) and `ROTATOR_GOTO` (`set_rotator_angle()`), `operations` the number of the other equipment steps, `unpark()`, `dome_unpark()`, `start_guiding()` and `start_guiding_exposure()`, `waits` the sum of fixed `wait()` delays in seconds, and `unknown` is true when a `wait_until()` or a sky wait makes the duration unknowable. A slow step is counted only in `slow`. Steps inside `repeat()` count once per iteration. `estimate()` only counts; the Scheduler Agent and the Planner Agent each multiply every slow count by the average duration of its type, from their own `AGENT_SCHEDULER_OPERATION_DURATIONS` and `AGENT_PLANNER_OPERATION_DURATIONS` properties, and add their overheads per frame and per operation.

#### Task defaults

A sequence of setters can be put in front of another sequence, so that the other sequence starts from a known equipment state whatever ran before it. The Scheduler Agent does this for every scheduled task with its *task defaults*, see `AGENT_SCHEDULER_HOOKS.DEFAULTS` in [SCHEDULER.md](../../agent_scheduler/doc/SCHEDULER.md#task-defaults); a sequence started by hand or by another client gets no defaults.

- `check_defaults()` returns `null` when the sequence can serve as task defaults, otherwise the reason, for example `step 'capture_batch' is not allowed` (a step that builds several internal steps is named by the last of them, a loop by `repeat`). Every step must be one of `select_imager_camera()`, `select_filter_wheel()`, `select_focuser()`, `select_rotator()`, `select_mount()`, `select_dome()`, `select_gps()`, `select_guider_camera()`, `select_guider()`, `select_camera_mode()`, `select_frame_type()`, `select_image_format()`, `set_frame()`, `reset_frame()`, `set_gain()`, `set_offset()`, `set_gamma()`, `select_program()`, `select_aperture()`, `select_shutter()`, `select_iso()`, `enable_dithering()`, `disable_dithering()`, `enable_filter_offsets()`, `disable_filter_offsets()`, `set_file_template()`, `set_track_rate()`, `enable_tracking()`, `disable_tracking()`, `set_solver_filter()`, `set_fits_header()`, `remove_fits_header()`, `send_message()`, `enable_verbose()` and `disable_verbose()`; the list is `Sequence.defaults_allowed`, by the names of the internal steps, and `Sequence.defaults_allowed_steps`, by the whole text of the internal step, for `enable_tracking()` and `disable_tracking()`: their internal step `start_mount_process()` also runs `slew()`, `park()`, `unpark()`, `home()`, `dome_park()`, `dome_unpark()`, `dome_open()` and `dome_close()`, which stay rejected as `step 'start_mount_process' is not allowed`. Captures, previews, every slow step, waits, breaks, loops, recovery and resume points, the failure handling, agent selection, configurations and drivers, the folders and the object name, the meridian flip, the park, unpark and homing of the mount and the dome, the track rate offset, plate solving and `evaluate()` are rejected, and so are sequences with frames, exposure or slow steps. `select_filter()` and the cooler are left out on purpose, each would add a slow step to every task. The default steps run before the steps of the sequence, so before its `unpark()`: on a parked mount `enable_tracking()` fails, as the mount refuses tracking while parked, and a mount that publishes `MOUNT_STATE` lets the Mount Agent report the failure only at the end of its wait for the tracking state, about 3 minutes; put `enable_tracking()` among the defaults only when the mount is unparked before the tasks run.
- `prepend_defaults(defaults)` puts the steps of `defaults`, a sequence `check_defaults()` accepts, in front of the steps of this sequence and throws `Defaults: <reason>` when it does not accept it. The default steps become hidden steps of step 0, so `STEP` and the step lights of `SEQUENCE_STEP_STATE` keep the numbers of this sequence; during the defaults `STEP` is 0, light 0 is **Busy**, without turning **Ok** between the default steps and the first step of this sequence, and `EXPOSURE` is 0. The progress of every step of this sequence and the `PROGRESS_TOTAL` passed by `start()` grow by the number of default steps, and the counts of `estimate()` include those of the defaults. A second call does nothing.
- While a default step runs, a property or a switch item the equipment does not have is skipped with the message `Defaults: '<property>' is not present on '<device>', skipped` (`Defaults: '<item>' of '<property>' is not present on '<device>', skipped` for an item). A busy property, an **Alert** answer or a refused value fails the step as any other step, and the failure message starts with `Defaults: `. A failing default step ends the sequence under the default `abort_on_failure()`.
- A sequence without merged defaults behaves exactly as before: the tolerant handling and the prefix apply only to the default steps, which carry `defaults: true`.

## Step reference

All methods below are called on a `Sequence` instance and append one or more steps. Times/exposures are in **seconds**, coordinates in the units used by the corresponding agent (RA in hours, Dec in degrees), unless noted otherwise.

### Flow control & timing

| Method | Description |
|---|---|
| `repeat(count, block)` | Repeat the steps recorded by `block` `count` times (see [Loops](#loops)). |
| `wait(delay)` | Pause the sequence for `delay` seconds. |
| `wait_until(time)` | Block until `time`. If `time` is a string it is treated as a UTC time; otherwise as a local time value. Warns once if the wait would exceed 12 hours. |
| `wait_for_gps()` | Block until the selected GPS device has a fix. |
| `break_at(time)` | Checkpoint: when execution reaches it, if `time` has already passed, skip forward to the next `resume_point()`; otherwise continue. `time` is a UTC time string or a local time number. Typically placed inside a loop to stop capturing after a cutoff time. Warns once if `time` is more than 12 hours ahead. |
| `break_at_ha(limit)` | Checkpoint: if the mount's hour angle is past `limit`, skip forward to the next `resume_point()`; otherwise continue. `limit` is a sexagesimal string or a number in hours. |
| `wait_until_solar_altitude_below(limit)` | Wait until the Sun is below `limit` degrees at the selected site. |
| `wait_until_target_altitude_above(limit, ra, dec)` | Wait until the target at `ra`/`dec` (J2000, RA in hours, Dec in degrees, as `@target` and `slew()`) is above `limit` degrees at the selected site. |
| `break_if_solar_altitude_above(limit)` | Skip to the next `resume_point()` when the Sun is above `limit` degrees. |
| `break_if_target_altitude_below(limit, ra, dec)` | Skip to the next `resume_point()` when the target at `ra`/`dec` (J2000) is below `limit` degrees. |
| `send_message(message)` | Broadcast a human readable message to all clients. |
| `evaluate(code)` | Evaluate an arbitrary snippet of scripting `code` as a step. |
| `enable_verbose()` / `disable_verbose()` | Turn verbose messages on/off, today the `is already selected` message. Off by default; the setting stays for later sequences, until another of these steps or a new load of `Sequencer.js`. |
| `enable_reset_loop_content_state()` / `disable_reset_loop_content_state()` | Control whether loop body step states are reset on each iteration. |

### Failure handling & recovery

By default a failing step aborts the sequence. These steps change that behavior for the steps that follow them:

| Method | Description |
|---|---|
| `abort_on_failure()` | On failure, abort the sequence (the default). |
| `continue_on_failure()` | On failure, log it and continue with the next step. |
| `recover_on_failure()` | On failure, skip **forward** to the next `recovery_point()`, discarding the steps in between. If no recovery point follows the failed step, the sequence ends in the **Alert** state ("no recovery point found"). |
| `recovery_point()` | Mark a point where execution resumes after a failure while `recover_on_failure()` is active. Recovery only ever skips forward, so a recovery point must be placed *after* the steps it is meant to protect. |
| `resume_point()` | Mark a point where execution continues after a `break_at()` / `break_at_ha()` break fires; the steps between the break and this point are skipped. If no resume point follows, the sequence simply finishes ("no resume point found"). |

Every failure is reported by a message. When a failure ends the sequence in the **Alert** state, its reason is also published in `SEQUENCE_FAILURE.MESSAGE`, before the `SEQUENCE_STATE` update that ends the sequence: the reason of the failed step under `abort_on_failure()`, including a failed meridian flip, and the reason of the failure that started the skip under `recover_on_failure()` when no recovery point follows. A failure the sequence continues after, under `continue_on_failure()`, `focus_ignore_failure()` or at a recovery point, leaves `MESSAGE` empty. A sequence aborted by `AGENT_ABORT_PROCESS` also ends in the **Alert** state, with `MESSAGE` empty.

### Configuration & drivers

| Method | Description |
|---|---|
| `load_config(name)` | Load a saved server configuration by `name`. |
| `load_driver(name)` / `unload_driver(name)` | Load / unload a driver by `name`. |

### Selecting agents & devices

The `select_*_agent` methods pick which agent drives each role; the remaining `select_*` methods pick the concrete device each agent should use.

| Method | Description |
|---|---|
| `select_imager_agent(agent)` | Select the imager agent. |
| `select_mount_agent(agent)` | Select the mount agent. |
| `select_guider_agent(agent)` | Select the guider agent. |
| `select_solver_agent(agent)` | Select the solver agent instead of the one selected automatically by `start()`. |
| `select_imager_camera(camera)` | Select the imaging camera. |
| `select_filter_wheel(wheel)` | Select the filter wheel. |
| `select_focuser(focuser)` | Select the focuser. |
| `select_rotator(rotator)` | Select the rotator. |
| `select_mount(mount)` | Select the mount. |
| `select_dome(dome)` | Select the dome. |
| `select_gps(gps)` | Select the GPS device. |
| `select_guider_camera(camera)` | Select the guider camera. |
| `select_guider(guider)` | Select the guiding device (e.g. ST4 / pulse guide output). |

With an owner of the sequencer the four `select_*_agent()` steps change nothing and warn when they name another agent, see [Agents of an owner](#agents-of-an-owner).

### Camera & exposure setup

| Method | Description |
|---|---|
| `select_frame_type(type)` | Select the frame type (e.g. `"Light"`, `"Dark"`, `"Flat"`, `"Bias"`). |
| `select_image_format(format)` | Select the image format (e.g. `"FITS"`, `"RAW"`, `"XISF"`). |
| `set_frame(left, top, width, height)` | Set a sub-frame (ROI). |
| `reset_frame()` | Reset the frame to full sensor size. |
| `select_camera_mode(mode)` | Select a camera readout/binning mode. |
| `set_gain(value)` | Set camera gain. |
| `set_offset(value)` | Set camera offset. |
| `set_gamma(value)` | Set camera gamma. |
| `enable_cooler(temperature)` | Turn the cooler on and set the target `temperature` (°C). |
| `disable_cooler()` | Turn the cooler off. |

DSLR specific:

| Method | Description |
|---|---|
| `select_program(program)` | Select the DSLR program mode. |
| `select_aperture(aperture)` | Select the DSLR aperture. |
| `select_shutter(shutter)` | Select the DSLR shutter speed. |
| `select_iso(iso)` | Select the DSLR ISO. |

### FITS headers & file naming

| Method | Description |
|---|---|
| `set_fits_header(keyword, value)` | Add or set a custom FITS header `keyword`/`value`. |
| `remove_fits_header(keyword)` | Remove a previously set custom FITS header. |
| `set_directory(directory)` | Set `CCD_LOCAL_MODE.DIR`, the storage root where captured images are saved. The Imager Agent lists the images under the current storage root for download, so images saved under an earlier one drop out of that list; use `set_subdirectory()` for a folder per target. While the sequencer has an owner, e.g. the Scheduler Agent, a step that changes the storage root sends a warning, see [Sequence messages](#sequence-messages); setting the current root again is silent. Only `DIR` is changed: a `SUBDIR` set earlier stays in effect, so images are saved in that subfolder of the new storage root; `set_subdirectory("")` saves into the storage root again. |
| `set_subdirectory(template)` | Set `CCD_LOCAL_MODE.SUBDIR`, a folder relative to the storage root where captured images are saved, e.g. `"targets/%o"` for a folder per object name; `""` saves into the storage root again. The camera expands the placeholders of the file name template in it, except `%nS`, `%I` and `%M`, which are refused, and refuses an absolute path, `.` or `..`, see [Subfolders](../../../indigo_docs/CCD_DRIVER_SAVED_IMAGES.md#subfolders). A camera without `SUBDIR` (an older driver) gets the folder appended to `DIR` instead, without expanding placeholders, and the step sends a warning; a folder that is not relative (a leading separator, a drive letter, a `.` or `..` folder name) then fails the step; the next `set_subdirectory()` appends its folder to the same storage root again, unless `DIR` was changed in the meantime. A sandboxed build has `SUBDIR` but creates no folders: the camera clears it with a message, the step succeeds and the images stay in the storage root. |
| `set_file_template(template)` | Set the file name template for saved images. |
| `set_object_name(name)` | Set the object name used in file naming / headers. |

### Filters

| Method | Description |
|---|---|
| `select_filter(filter)` | Move the filter wheel to the given `filter`. Either the filter **name** (e.g. `"R"`) or the **slot number** (e.g. `"2"`) may be passed. |
| `enable_filter_offsets()` / `disable_filter_offsets()` | Enable/disable automatic application of per-filter focus offsets. |

### Capture

| Method | Description |
|---|---|
| `capture_batch(count, exposure)` | Capture a batch of `count` frames of `exposure` seconds each. |
| `capture_batch(name_template, count, exposure)` | As above, but also set the file name template. Not recommended: the template stays set after the batch and changes the file names of every later capture; set it with `set_file_template()` and use `capture_batch(count, exposure)`. |
| `capture_stream(count, exposure)` | Capture `count` frames in streaming mode, `exposure` seconds each. |
| `capture_stream(name_template, count, exposure)` | As above with a file name template. Not recommended, for the same reason; set the template with `set_file_template()` and use `capture_stream(count, exposure)`. |
| `start_preview(exposure)` | Start a continuous preview with the given `exposure`. |
| `stop_preview()` | Stop the preview. |

Frames captured by `capture_batch` / `capture_stream` contribute to the `EXPOSURE_TOTAL` estimate reported in the `SEQUENCE_STATE` property.

### Focusing

| Method | Description |
|---|---|
| `set_manual_focuser_mode()` / `set_automatic_focuser_mode()` | Switch the focuser between manual and automatic (autofocus) mode. |
| `focus(exposure)` | Run autofocus using `exposure` second frames. Fails the sequence if focusing fails. |
| `focus_ignore_failure(exposure)` | Same as `focus()` but continues even if focusing fails. |
| `set_focuser_position(position)` | Move the focuser to an absolute `position`. |
| `clear_focuser_selection()` | Clear the focuser star selection. |

### Mount

| Method | Description |
|---|---|
| `slew(ra, dec)` | Slew the mount to the given coordinates (RA in hours, Dec in degrees). |
| `park()` / `unpark()` | Park / unpark the mount. |
| `home()` | Send the mount to its home position. |
| `enable_tracking()` / `disable_tracking()` | Turn sidereal tracking on/off. |
| `set_track_rate(rate)` | Select the mount track rate `MOUNT_TRACK_RATE`: `"SIDEREAL"`, `"SOLAR"`, `"LUNAR"` or `"KING"`, or the item label (e.g. `"Lunar rate"`). A rate that is already selected passes silently. Which rates a mount offers depends on its driver. |
| `set_track_rate_offset(ra, dec)` | Set the track rate offset `MOUNT_TRACK_RATE_OFFSET` in **arcsec per second**, added to the selected track rate. `ra` is the rate of the RA **coordinate** (not multiplied by cos(dec)), `dec` the rate of the declination; `dec` may be omitted and defaults to 0. |
| `reset_track_rate_offset()` | Set the track rate offset back to 0, 0. Passes on a mount without the offset. |
| `set_object_motion(ra_rate, dec_rate, unit)` | Track a moving object (comet, asteroid) from its **ephemeris rates**: `ra_rate` is the on-sky rate dRA·cos(dec), `dec_rate` the declination rate, both in arcsec per `unit`, `"s"`, `"min"` or `"h"`. Sets the track rate offset converted to the coordinate rate at the mount's current declination, see [Tracking moving objects](#tracking-moving-objects). |
| `enable_ha_limit()` / `disable_ha_limit()` | Enable/disable the Mount Agent hour-angle limit. |
| `enable_time_limit()` / `disable_time_limit()` | Enable/disable the Mount Agent process time limit. |
| `enable_joystick_control()` / `disable_joystick_control()` | Enable/disable Mount Agent joystick control. |

#### Tracking moving objects

The track rate steps use the Mount Agent copies of the mount's `MOUNT_TRACK_RATE` and `MOUNT_TRACK_RATE_OFFSET` properties. Each step completes when the property returns to **Ok**; when the driver rejects the change with **Alert** (e.g. a mount that accepts an offset only on top of the sidereal rate), the step fails with `MOUNT_TRACK_RATE_OFFSET reports alert` and the failure policy applies.

**Coordinate rate and on-sky rate.** `MOUNT_TRACK_RATE_OFFSET.RA` is the rate at which the RA coordinate changes, in arcsec of RA per second (15 arcsec of RA is one second of time). Ephemeris services such as JPL Horizons and the Minor Planet Center publish the RA rate as an on-sky rate instead, the angle the object moves along the sky in the RA direction, dRA·cos(dec) (Horizons labels it `dRA*cosD`). Near the equator both are the same; at a declination of 60° an object moving 30 arcsec/h on the sky changes its RA coordinate by 60 arcsec/h. So:

- use `set_track_rate_offset(ra, dec)` when you have the coordinate rate in arcsec per second, e.g. computed from two RA values of an ephemeris;
- use `set_object_motion(ra_rate, dec_rate, unit)` with the rates exactly as the ephemeris lists them, in arcsec per second, minute or hour.

`set_object_motion()` converts when the step runs, not when the sequence is built: it reads the mount's current declination from the Mount Agent copy of `MOUNT_EQUATORIAL_COORDINATES` and sets `RA = ra_rate / cos(dec) / unit seconds` and `DEC = dec_rate / unit seconds`. Put it after the goto to the object (`slew()` or `precise_goto()`), so that the mount's declination is the object's one. The step fails with `The mount coordinates are not available` when no mount is selected, and when the mount is closer than 1° to a pole (|dec| > 89°), where 1/cos(dec) grows without limit and a coordinate rate is meaningless. Further range checks are left to the driver.

The arguments are checked when the sequence is built, before `start()`: a missing or unknown unit, or a rate that is not a finite number, makes `set_object_motion()` throw an error, e.g. `set_object_motion(): unknown object motion unit 'deg', use 's', 'min' or 'h'` or `set_object_motion(): ra_rate 'NaN' is not a finite number`, so the script stops and no sequence starts. A script run with `AGENT_SCRIPTING_RUN_SCRIPT` then ends in the **Alert** state with the message `Failed to execute script '<name>' (<error>)`; a Scheduler Agent task fails with the error.

**Order.** Select the track rate first, then set the offset: some drivers (e.g. iOptron) reset the offset to 0 when a non-sidereal track rate is selected, so `set_track_rate()` after `set_object_motion()` could undo it, and some accept a non-zero offset only with `"SIDEREAL"`, which is the rate to select for comets and asteroids.

**Lifetime.** The offset is not saved in the mount configuration and the drivers start a new connection without it (a mount that still runs a custom rate may report it back). Within a session it stays set until it is changed: the sequencer never resets it by itself, neither at the end of a sequence nor on abort, failure or park. End a sequence that set it with `reset_track_rate_offset()`, otherwise the next target is tracked with the motion of the previous one.

**Support.** Not every mount supports a track rate offset, and some support it in RA only. On a mount without the offset (the property is hidden, so the Mount Agent has no copy) `set_track_rate_offset()` and `set_object_motion()` with a non-zero rate fail with `The mount does not support a track rate offset`, while a zero request, such as `reset_track_rate_offset()`, passes. On a mount whose offset has no DEC item a non-zero DEC rate fails with `The mount does not support a DEC rate offset` instead of being ignored; the RA rate alone is set when the DEC rate is 0.

A comet, with the rates as JPL Horizons lists them for the time of the observation (`dRA*cosD` = 45.2 arcsec/h, `d(DEC)/dt` = -12.8 arcsec/h):

```js
var sequence = new Sequence("C/2025 A1");
sequence.select_mount("Mount Simulator");
sequence.unpark();
sequence.slew(10.4321, 35.123);
sequence.set_track_rate("SIDEREAL");
sequence.set_object_motion(45.2, -12.8, "h");
sequence.capture_batch("C2025A1", 20, 60);
sequence.reset_track_rate_offset();
sequence.park();
sequence.start();
```

With the slew first the mount is already at the comet's declination when `set_object_motion()` runs, and the offset is active during the batch. For a solver-assisted precise goto use `precise_goto(5, 10.4321, 35.123)` instead of `slew()`, 5 is the exposure in seconds; it slews by itself, so do not use both.

### Dome

| Method | Description |
|---|---|
| `dome_slew(az)` | Slew the dome to the given azimuth in degrees. This step waits until the dome stops moving. |
| `dome_park()` / `dome_unpark()` | Park / unpark the dome. |
| `dome_open()` / `dome_close()` | Open / close the dome shutter. |
| `enable_dome_slaving()` / `disable_dome_slaving()` | Make the dome follow the mount, or stop following it. |
| `make_dome_slaving_persistent()` / `make_dome_slaving_not_persistent()` | Keep dome slaving on across mount processes, or only while one is running. |

### Plate solving & centering

Configure the selected backend using the [solver operating manual](../../../indigo_docs/mcp/agents/platesolver.md). For native algorithms, WCS and indexes, see the [native INDIGO solver reference](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/agent_platesolver/doc/PLATESOLVER.md).

| Method | Description |
|---|---|
| `sync_center(exposure)` | Plate solve using `exposure` second frames and center the current pointing. |
| `set_solver_filter(filter)` | Set the filter the solver selects for its exposures (e.g. in `sync_center()` or `precise_goto()`); the wheel is not moved now, and returns to the previous filter after each solver exposure. Either the filter **name** (e.g. `"L"`) or the **slot number** (e.g. `"1"`) may be passed, `"CURRENT"` or `"0"` solves through whatever filter is selected. |
| `precise_goto(exposure, ra, dec)` | Iteratively slew and plate-solve to precisely reach the target `ra`/`dec`. |

### Guiding

| Method | Description |
|---|---|
| `calibrate_guiding(exposure, step)` | Calibrate the guider. `exposure` and `step` are optional; if given they set the guider exposure and the initial calibration step (s) first. |
| `start_guiding(exposure)` | Start guiding. `exposure` is optional (sets the guider exposure first if given). |
| `stop_guiding()` | Stop guiding. |
| `clear_guider_selection()` | Clear the guide star selection. |

> `start_guiding_exposure(exposure)` is **deprecated** - use `start_guiding(exposure)` instead.

### Dithering

| Method | Description |
|---|---|
| `enable_dithering(amount, time_limit, skip_frames)` | Enable dithering: `amount` in pixels, `time_limit` seconds to wait for settling, `skip_frames` frames to skip between dithers. |
| `disable_dithering()` | Disable dithering. |

### Meridian flip

| Method | Description |
|---|---|
| `enable_meridian_flip(use_solver, time)` | Enable automatic meridian flip. `use_solver` selects whether plate solving is used to recenter after the flip: a number greater than zero is the solver exposure in seconds, which the flip sets on the solver agent's `AGENT_PLATESOLVER_EXPOSURE.EXPOSURE` before it recenters, `true` recenters with the exposure the solver agent has at that time, and `false` or `0` does not recenter; `time` is the pause after transit in hours (for example, `0.25` for 15 minutes; a negative value pauses before transit), passed unchanged to Imager Agent `AGENT_IMAGER_BATCH.PAUSE_AFTER_TRANSIT`. The flip stays enabled after the sequence finishes and recenters with the solver agent loaded at the time of the flip, see `start()`; with no solver agent loaded the flip fails. A failed flip (slew, recentering or guiding) restores the HA limit it disabled and follows the failure policy: the step during which it ran fails, a capture paused by the flip is aborted first, and `continue_on_failure()` or `recover_on_failure()` continue the sequence; under `abort_on_failure()` the sequence and the agents are aborted. After the sequence ended only the agents are aborted, and `SEQUENCE_STATE` and `SEQUENCE_STEP_STATE` keep the result of the sequence, the failure is reported by its message and by `FLIPPER_STATE`. Guiding stopped by the flip is not restarted after a failure, so the steps after a recovery point should start it again. The settings are published by `MERIDIAN_FLIP` when the step executes. |
| `disable_meridian_flip()` | Disable automatic meridian flip. `MERIDIAN_FLIP.ENABLED` becomes `0`, `USE_SOLVER` and `OFFSET` keep the values of the last `enable_meridian_flip()`. |

#### How the meridian flip works

`enable_meridian_flip()` turns on the Imager Agent `AGENT_PROCESS_FEATURES.PAUSE_AFTER_TRANSIT` feature and sets the pause time in `AGENT_IMAGER_BATCH.PAUSE_AFTER_TRANSIT`. The flip itself is then driven by the agents selected for the sequence (see `start()` and the `select_*_agent()` steps), whether a sequence is running or not:

1. The Imager Agent pauses a capture batch before an exposure that would end after the transit shifted by `time`, and reports it by `AGENT_PAUSE_PROCESS` in the **Busy** state with `PAUSE_AFTER_TRANSIT` on. The flip starts: "Meridian flip waits for transit" is sent and `FLIPPER_STATE` becomes **Busy** with `WAITING_FOR_TRANSIT` on.
2. The flip waits until the Mount Agent reports `FLIP_REQUIRED` in `AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY`. Then "Meridian flip started" is sent.
3. It remembers whether the Guider Agent was guiding (`AGENT_START_PROCESS.CALIBRATION_AND_GUIDING` or `GUIDING` on), which is shown by `FLIPPER_STATE.RESUME_GUIDING`.
4. If the Mount Agent hour-angle limit (`AGENT_PROCESS_FEATURES.ENABLE_HA_LIMIT`) is on, it is turned off for the flip.
5. The mount slews with Mount Agent `AGENT_START_PROCESS.SLEW` (`WAITING_FOR_SLEW`).
6. When recentering with the solver is enabled (`FLIPPER_STATE.USE_SOLVER`), the solver agent loaded at that time is used (see `start()`): when the solver exposure is greater than zero, it is set in `AGENT_PLATESOLVER_EXPOSURE.EXPOSURE`, and the solver agent's `AGENT_START_PROCESS.CENTER` recenters the target (`WAITING_FOR_SYNC_AND_CENTER`).
7. Only when guiding ran before the flip, it is started again with Guider Agent `AGENT_START_PROCESS.GUIDING` (`WAITING_FOR_GUIDING`). When the guider process becomes **Busy**, "Settling down..." is sent, and the flip waits until `AGENT_GUIDER_STATS.FRAME` is greater than 3 (`WAITING_FOR_SETTLE_DOWN`).
8. The HA limit is turned on again if the flip turned it off, the Imager Agent pause is released (`AGENT_PAUSE_PROCESS.PAUSE_AFTER_TRANSIT` off), so the paused batch continues, `FLIPPER_STATE` becomes **Ok** and "Meridian flip finished" is sent.

A failed slew, recentering or guiding start, or a missing solver agent, ends the flip with `FLIPPER_STATE` in the **Alert** state and a "Meridian flip failed (...)" message (see [Meridian flip messages](#meridian-flip-messages)); what happens to the sequence and the agents then is described for `enable_meridian_flip()` above.

### Rotator

| Method | Description |
|---|---|
| `set_rotator_angle(value)` | Rotate the field rotator to the given angle. |
| `enable_field_derotation()` / `disable_field_derotation()` | Enable/disable field derotation in the Mount Agent. |
| `make_field_derotation_persistent()` / `make_field_derotation_not_persistent()` | Keep field derotation enabled across mount processes, or limit it to the current process. |

## Properties published during execution

Once `start()` is called, the sequencer defines the following properties on the **Scripting Agent** device. A GUI reads them to visualize progress and can write to the read-write ones to control the run.

| Property | Type / Perm | Items | Purpose |
|---|---|---|---|
| `SEQUENCE_NAME` | Text, RO | `NAME` | Name of the currently executed sequence (from the `Sequence` constructor), or empty if none/unset. |
| `SEQUENCE_STATE` | Number, RO | `STEP`, `PROGRESS`, `PROGRESS_TOTAL`, `EXPOSURE`, `EXPOSURE_TOTAL` | Overall execution state (see below). |
| `SEQUENCE_FAILURE` | Text, RO | `MESSAGE` | Reason of the failure that ended the sequence in the **Alert** state, published before that `SEQUENCE_STATE` update, see [Failure handling & recovery](#failure-handling--recovery). Updated, empty, by `start()` before the `SEQUENCE_STATE` update that starts a sequence. Empty while a sequence runs, after it finished, after an abort by `AGENT_ABORT_PROCESS` and after `SEQUENCE_RESET`. |
| `SEQUENCE_STEP_STATE` | Light, RO | one item per step | Per-step state, letting the GUI flag each step as idle / busy / ok / alert individually. |
| `LOOP_x` | Number, RO | `STEP`, `COUNT` | One property per currently executing loop, where `x` is the zero-based nesting level. `STEP` is the index of the loop command, `COUNT` the number of completed iterations. |
| `AGENT_ABORT_PROCESS` | Switch, RW | `ABORT` | Setting `ABORT` aborts the running sequence. |
| `AGENT_PAUSE_PROCESS` | Switch, RW | `PAUSE_WAIT` | Pause the sequence before the next operation. |
| `SEQUENCE_RESET` | Switch, RW | `RESET` | Reset the state of `SEQUENCE_STATE` (e.g. while the sequence is being edited in the GUI). |
| `FLIPPER_STATE` | Switch, RO | `WAITING_FOR_TRANSIT`, `WAITING_FOR_SLEW`, `WAITING_FOR_SYNC_AND_CENTER`, `WAITING_FOR_GUIDING`, `WAITING_FOR_SETTLE_DOWN`, `RESUME_GUIDING`, `USE_SOLVER` | Progress of the automatic meridian flip, see [How the meridian flip works](#how-the-meridian-flip-works). `WAITING_FOR_TRANSIT`, `WAITING_FOR_SLEW`, `WAITING_FOR_SYNC_AND_CENTER`, `WAITING_FOR_GUIDING` and `WAITING_FOR_SETTLE_DOWN` show the phase the flip is waiting in: for `FLIP_REQUIRED` from the Mount Agent, for the slew, for recentering with the solver, for the guider process to start and for guiding to settle down. `RESUME_GUIDING` is set when the flip starts the slew ("Meridian flip started"): on when guiding ran then and will be restarted after the flip; before that, also while waiting for transit, it keeps the value of the previous flip. `USE_SOLVER` is on when the flip recenters with the solver. The state is **Busy** during the flip, including the wait for transit, **Ok** when it finished, and **Alert** after a failure; then the `WAITING_FOR_*` item still on shows the phase that failed (slew, recentering or guiding), none is on when no solver agent was loaded. |
| `SEQUENCER_OWNER` | Text, RO | `OWNER`, `IMAGER`, `MOUNT`, `GUIDER`, `SOLVER` | The owner of the sequencer and its agents, see [Agents of an owner](#agents-of-an-owner); `SOLVER` is the solver set by the owner or, when it set none, the solver currently selected automatically. All items are empty while the sequencer has no owner. Defined when the library is loaded and kept when clients send it again. |
| `SEQUENCER_RELEASE` | Switch, RW | `RELEASE` | Releases the owner by hand; a running sequence keeps its agents. Without an owner the switch ends in the **Alert** state. |
| `MERIDIAN_FLIP` | Number, RO | `ENABLED`, `USE_SOLVER`, `OFFSET` | Meridian flip settings, changed only when the steps of `enable_meridian_flip()` and `disable_meridian_flip()` execute. `ENABLED` is `1` when the flip is enabled, `0` otherwise (also before the first of these steps). `USE_SOLVER` is `0` when the flip does not recenter with the solver, otherwise the solver exposure in seconds: the given number, or for `true` the exposure the loaded solver agent had when the step executed, `1` when no solver agent was loaded or its exposure was not positive; it is limited to 0..60 s like the solver agents' `AGENT_PLATESOLVER_EXPOSURE.EXPOSURE`, and a larger number is also set as 60 s by the flip. `OFFSET` is the `time` in hours relative to the meridian (transit): negative before the meridian, positive after it, `0` at the meridian; it is limited to -2..2 h like Imager Agent `AGENT_IMAGER_BATCH.PAUSE_AFTER_TRANSIT`, which uses it. `disable_meridian_flip()` keeps `USE_SOLVER` and `OFFSET` of the last `enable_meridian_flip()`. The settings, including those used by the flip, are kept when clients send the library again, and the property disappears with the Scripting Agent like `FLIPPER_STATE`. |

### Interpreting `SEQUENCE_STATE`

- `STEP` - zero-based index of the currently executing step. On failure (property in **Alert** state) it holds the index of the failed step.
- `PROGRESS` / `PROGRESS_TOTAL` - number of executed microsteps and total number of microsteps in the sequence (with loops unrolled). A single helper call can expand to several microsteps.
- `EXPOSURE` / `EXPOSURE_TOTAL` - elapsed and total exposure time (seconds) across all `capture_batch()` / `capture_stream()` steps.
- Property **state** reflects the sequence: **Ok** = finished, **Busy** = executing, **Alert** = failed or aborted; `SEQUENCE_FAILURE.MESSAGE` holds the reason of a failure and is empty after an abort by `AGENT_ABORT_PROCESS`.

A GUI can use `STEP` together with the property state to flag steps: those with index `< STEP` as done, those with index `> STEP` as idle, and the one equal to `STEP` as either executing (Busy) or failed (Alert). `SEQUENCE_STEP_STATE` provides the same information per step directly.

## Messages

The sequencer reports its progress by messages sent to all clients. In the tables, `<...>` stands for a value filled in when the message is sent.

### Sequence messages

| Message | When |
|---|---|
| `Sequencer installed` | [Sequencer.js](Sequencer.js) is executed for the first time in the Scripting Agent. |
| `Sequencer reloaded, the running sequence continues` | [Sequencer.js](Sequencer.js) is executed again while a sequence runs, see [Use](#use). |
| `Sequence started` | `start()` starts a sequence. |
| `Other sequence is executed` | `start()` is called while another sequence runs; the new sequence is not started. |
| `Sequence '<name>': <role> agent '<requested>' ignored, '<used>' is used (agents of <owner>)` | `start()` asks for agents other than those of the owner of the sequencer; one message names every ignored imager, mount or guider agent, joined by `; `. |
| `Step select_<role>_agent('<agent>') ignored, '<used>' of <owner> is used` | A `select_*_agent()` step names another agent than that of the owner; the sequence continues. |
| `The sequencer is controlled by <owner>` | `indigo_sequencer_take()` gives the sequencer an owner it did not have. |
| `The sequencer is released by <owner>` | `indigo_sequencer_release()` releases the sequencer. |
| `The sequencer was released from <owner> by hand` / `The sequencer has no owner` | `SEQUENCER_RELEASE` is set with / without an owner. |
| `Sequence finished` | The last step of the sequence completed. |
| `Sequence paused` / `Sequence resumed` | `AGENT_PAUSE_PROCESS.PAUSE_WAIT` of the Scripting Agent is turned on / off while a sequence runs. |
| `<message>` | A `send_message(message)` step executes. |
| `Warning: the storage root is changed to '<directory>' while <owner> controls the sequencer, frames saved there are not listed for download once it changes again, use set_subdirectory()` | A `set_directory()` step changes the storage root while the sequencer has an owner; the step continues. |
| `Warning: <imager agent> has no subfolder setting, the storage root is changed to '<directory>' instead, frames saved there are not listed for download once it changes again` | A `set_subdirectory()` step executes with a camera without `CCD_LOCAL_MODE.SUBDIR`; the step changes `DIR` instead. |
| `'<device> -> <property> -> <item>' is already selected` / `... is already unselected` | A step selects or deselects a switch item that already has that value; sent only while verbose messages are on (off by default, see `enable_verbose()` / `disable_verbose()`), and the step succeeds. |

### Break and wait messages

| Message | When |
|---|---|
| `Possible error - 'wait_until' will block for more than 12 hours!` | Building the sequence, the first `wait_until()` whose time is more than 12 hours ahead. |
| `Possible error - 'break_at' will fire in more than 12 hours!` | Building the sequence, the first `break_at()` whose time is more than 12 hours ahead. |
| `Suspended for <delay>s` | A `wait()` step starts waiting. |
| `Suspended until <time> UTC` | A `wait_until()` step starts waiting. |
| `Target time has passed` | A `wait_until()` step executes after its time; it does not wait. |
| `Waiting for GPS` | A `wait_for_gps()` step finds the GPS coordinates busy and waits for them. |
| `Waiting for solar altitude to drop below <limit>° (currently <altitude>°)` | A `wait_until_solar_altitude_below()` step starts waiting. |
| `Solar altitude <altitude>°, waiting for < <limit>°` | Every 60 s while that step waits. |
| `Solar altitude <altitude>° is already below <limit>°` | That step executes with the Sun already below the limit; it does not wait. |
| `Waiting for target altitude to rise above <limit>° (currently <altitude>°)` | A `wait_until_target_altitude_above()` step starts waiting. |
| `Target altitude <altitude>°, waiting for > <limit>°` | Every 60 s while that step waits. |
| `Target altitude <altitude>° is already above <limit>°` | That step executes with the target already above the limit; it does not wait. |
| `Break executed` | A `break_at()` step executes after its time. |
| `Break executed: HA <ha> past limit <limit>` | A `break_at_ha()` step finds the hour angle past the limit. |
| `Break executed: solar altitude <altitude>° above <limit>°` | A `break_if_solar_altitude_above()` step breaks. |
| `Break executed: target altitude <altitude>° below <limit>°` | A `break_if_target_altitude_below()` step breaks. |
| `Resumed from break at resume point #<index>` | After a break, execution continues at a `resume_point()`. |
| `Sequence finished, no resume point found` | After a break, no `resume_point()` followed; the sequence ends in the **Ok** state. |

### Failure and recovery messages

Each failure sends its reason as a message, whatever the failure policy, see [Failure handling & recovery](#failure-handling--recovery):

| Message | When |
|---|---|
| `<property> reports alert` | A property the step waits for turns to the **Alert** state. |
| `Step failed: <error>` | Executing the step throws an error. |
| `Failed to set '<property>' on '<device>'` | A switch step names a property the device does not have. |
| `There is no <property> on <device>` | A text or number step names a property the device does not have. |
| `Subfolder '<template>' must be relative to the directory, without '.' or '..'` | A `set_subdirectory()` step with a camera without `CCD_LOCAL_MODE.SUBDIR` names a folder with a leading separator, a drive letter or a `.` or `..` folder name. |
| `Failed to set '<property>', '<device>' is busy` | The property to change is busy and the step does not allow that. |
| `Failed to set non-existent option '<item>' for '<device> -> <property>'` | A switch step names an item which is neither an item name nor an item label of the property. |
| `There is no AGENT_START_PROCESS on <agent>` | `stop_preview()` or `stop_guiding()` finds no `AGENT_START_PROCESS` on the agent. |
| `The mount does not support a track rate offset` | `set_track_rate_offset()` or `set_object_motion()` requests a non-zero rate and the Mount Agent has no `MOUNT_TRACK_RATE_OFFSET`. |
| `The mount does not support a DEC rate offset` | `set_track_rate_offset()` or `set_object_motion()` requests a non-zero DEC rate and `MOUNT_TRACK_RATE_OFFSET` has no `DEC` item. |
| `The mount coordinates are not available` | `set_object_motion()` finds no `MOUNT_EQUATORIAL_COORDINATES` on the Mount Agent. |
| `The object motion can't be converted at DEC <dec>, closer than 1 degree to the pole` | `set_object_motion()` runs with the mount at \|dec\| > 89°. |
| `Unknown object motion unit '<unit>', use 's', 'min' or 'h'` | A `set_object_motion()` step names another unit; `set_object_motion()` itself already rejects it when the sequence is built, so only a step added to the sequence by other means gets here. |
| `Can't wait for GPS` | `wait_for_gps()` finds no `GPS_GEOGRAPHIC_COORDINATES` on the Mount Agent. |
| `Can't save batch` | The Imager Agent has no `AGENT_IMAGER_BATCH` to save. |
| `Can't schedule timer in <delay>s` / `Can't schedule timer at <time> UTC` | The timer of a `wait()` / `wait_until()` step can't be scheduled. |
| `Recovered from failure at recovery point #<index>` | Under `recover_on_failure()`, execution continues at a `recovery_point()` after a failure. |
| `Sequence failed, no recovery point found` | Under `recover_on_failure()`, no `recovery_point()` followed the failure; the sequence ends in the **Alert** state. |
| `Defaults: <message>` | A step of the task defaults put in front of the sequence by `prepend_defaults()` fails, see [Task defaults](#task-defaults). |
| `Defaults: '<property>' is not present on '<device>', skipped` | A step of the task defaults names a property, or a switch item, the device does not have; the step is skipped. |

Two `SEQUENCE_STATE` updates to the **Alert** state also carry a message: `Sequence failed` when a step fails under `abort_on_failure()`, and `Sequence aborted` when a running sequence is aborted by `AGENT_ABORT_PROCESS` or by a failed meridian flip under `abort_on_failure()`. The **Alert** update after `recover_on_failure()` finds no recovery point carries none.

### Meridian flip messages

| Message | When |
|---|---|
| `Meridian flip waits for transit` | The Imager Agent paused the batch for transit and the flip starts waiting for `FLIP_REQUIRED`. |
| `Meridian flip started` | The Mount Agent reports `FLIP_REQUIRED`; the flip slews. |
| `Settling down...` | Guiding restarted after the flip; the flip waits for it to settle down. |
| `Meridian flip finished` | The flip completed and the Imager Agent pause is released. |
| `Meridian flip failed (due to slew failure)` | The Mount Agent slew ends in the **Alert** state. |
| `Meridian flip failed (no solver agent is loaded)` | Recentering is enabled but no solver agent is loaded after the slew. |
| `Meridian flip failed (due to sync & center failure)` | Recentering with the solver ends in the **Alert** state. |
| `Meridian flip failed (due to guiding failure)` | Restarting guiding ends in the **Alert** state. |

A `Meridian flip failed (...)` message is also the failure reason handled by the failure policy, see `enable_meridian_flip()` in [Meridian flip](#meridian-flip). Under `continue_on_failure()` or `recover_on_failure()` with a running sequence, it is sent when the step during which the flip ran ends, or at once when that step is a `wait()`, `wait_until()` or altitude wait.

## Internal implementation

Besides the public `Sequence` class, [Sequencer.js](Sequencer.js) contains two internal singletons that users normally do not call directly:

- `indigo_sequencer` - the execution engine. It interprets the recorded microsteps one by one, waits for the relevant agent properties to reach the expected state, updates the progress properties, and handles abort/pause/failure logic.
- `indigo_flipper` - the meridian-flip state machine. `indigo_sequencer` starts it when the Imager Agent pauses for transit; it performs the steps described in [How the meridian flip works](#how-the-meridian-flip-works), reports progress via `FLIPPER_STATE`, and hands a failure to `indigo_sequencer`, which applies the failure policy.

These are wired into the agent through `indigo_event_handlers` and respond to `on_update` / `on_enumerate_properties` events. Refer to [Sequencer.js](Sequencer.js) for the details.

## Examples of visual representation of a sequence in GUI (pre-release of INDIGO A1v5)

 ![](Sequencer_screenshot_2.jpg)

 ![](Sequencer_screenshot_1.jpg)
