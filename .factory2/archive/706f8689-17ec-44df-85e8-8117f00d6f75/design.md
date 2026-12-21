# Design: scheduler task defaults

Ticket 706f8689-17ec-44df-85e8-8117f00d6f75. Work branch: `task_defaults` (all follow-up tickets too); the owner merges it to master.

## 1. Problem

A task body leaves camera settings (mode and binning, frame type, gain, offset, ROI, image format, dithering, the selected camera, wheel and focuser) as it set them, and the next task inherits them. `indigo_drivers/agent_scheduler/doc/SCHEDULER.md` "State between tasks" makes each task responsible for setting everything it relies on; in practice this does not happen.

Rejected alternatives:

- Remembering and restoring device state: not viable (which properties, which devices, restore after a crash or a restart).
- A post-task hook: does not run after a failure, an abort, a preemption, `STOP_TIMEOUT`, a server restart or a sequence started by hand, so the next task still inherits the state.
- A pre-task hook as a separate run: a gap between the hook and the task (another client's sequence, an urgent task, the unsafe hold, an expired window), a new run phase, new failure semantics, extra run-history rows, a second start round trip per task.
- Declarative header keys (`@binning`, `@gain`): device logic in the scheduler, against its design principle that device control stays in `Sequencer.js`.
- A Configuration Agent profile: restores whole driver configurations, slow, may reconnect or deselect devices.

## 2. Goals and non-goals

Goals:

- Every scheduled task starts from a known, user-defined state, whatever ran before it.
- Stored task texts never change.
- `SEQUENCE_STATE.STEP` and the `SEQUENCE_STEP_STATE` lights keep matching the task text exactly.
- No new run phase, no second sequence per run, no gap between the defaults and the task.
- Durations, estimates and the night plan include the defaults automatically.
- `Sequencer.js` stays backwards compatible (owner requirement, section 6).

Non-goals:

- Remembering and restoring device state.
- Several cameras at once: under the scheduler the sequencer has one Imager Agent (`indigo_sequencer_apply_owner()`, a body's `select_imager_agent()` is ignored).
- Meridian flip, guiding, solver, mount and dome settings: they stay with the `STARTUP` and `RESUME` hooks.

## 3. Overview

The user writes a **defaults task**: an ordinary complete sequence that builds only setter steps and calls `start()`. It is named in a new item `DEFAULTS` of `AGENT_SCHEDULER_HOOKS`.

For every task run and every estimate the wrapper script:

1. evaluates the defaults text with `start()` patched to capture the built `Sequence` instead of starting it;
2. evaluates the task body with `start()` patched to merge the captured defaults in front of the body's own steps, through a new `Sequencer.js` method;
3. starts the result as one sequence.

In the merged sequence the default steps are hidden sub-steps of step 0, marked as defaults, like the existing internal items (`set_batch` and `set_upload_mode` before `capture_batch` share its step number).

The defaults task is a normal sequence, so it can be edited in any sequence editor and run by hand to reset the equipment, for example also as the `RESUME` hook.

```js
// @task      Defaults
// @priority  hook

var sequence = new Sequence("Defaults");
sequence.select_imager_camera("ZWO ASI2600MM Pro");
sequence.select_camera_mode("RAW 16 1x1");
sequence.reset_frame();
sequence.select_frame_type("LIGHT");
sequence.select_image_format("XISF");
sequence.set_gain(100);
sequence.set_offset(50);
sequence.disable_dithering();
sequence.start();
```

## 4. Scheduler

### 4.1 `AGENT_SCHEDULER_HOOKS.DEFAULTS`

- A ninth item `DEFAULTS`, label "Task defaults" (`HOOKS_DEFAULTS_ITEM`, `AGENT_SCHEDULER_HOOKS_DEFAULTS_ITEM_NAME`).
- It follows every existing rule of a hook item: `#<id>` or a name, renames followed by `replace_text()`, a named task cannot be deleted, `DELETE_ALL` keeps it, the property is Alert while the item names no task (`The defaults 'Defaults' name no task`, combined with the other hook messages as today), the task is never selected as an ordinary task, `@priority hook` is recommended.
- Empty `DEFAULTS` means no defaults. A configuration saved without the item, by an earlier version, behaves exactly as today.
- The same task may also be named as another hook; there it runs as a complete sequence, as any hook does.

### 4.2 Header key `@defaults`

| Value | Meaning |
|---|---|
| `yes` | the run gets the defaults |
| `no` | the run gets no defaults |
| omitted | `yes` for ordinary and urgent tasks, `no` for hooks |

- The defaults task itself never gets defaults, whatever its key says.
- An older scheduler rejects the unknown key (`SCHEDULER.md` "Validation"); documented as a downgrade limitation.

### 4.3 Which runs get the defaults

| Run | Defaults |
|---|---|
| ordinary task: every run, retry and repeat | yes, unless `@defaults no` |
| urgent task | yes, unless `@defaults no` |
| preempted task run again | yes |
| hook | only with `@defaults yes` |
| the defaults task named as a hook | never |
| estimate | as the run it estimates |
| sequence started by hand or by another client | no (outside the scheduler) |

### 4.4 Wrapper script

`scheduler_script_task` (`indigo_agent_scheduler_script.h`) gets `const char *defaults`: the defaults text, or `NULL` for none. When it is not `NULL`, `wrapper_script()` (`indigo_agent_scheduler_script.c`) adds, after the refusal check and before the body:

```js
var scheduler_defaults = null;
var scheduler_unsupported = false;
if (typeof Sequence.prototype.prepend_defaults == "function") {
  var scheduler_start_saved = Sequence.prototype.start;
  Sequence.prototype.start = function() { scheduler_defaults = this; };
  try {
    (function(scheduler_task) { eval(DEFAULTS_JSON); })(scheduler_task);
  } finally {
    Sequence.prototype.start = scheduler_start_saved;
  }
  if (scheduler_defaults == null) {
    throw "the defaults did not build a sequence";
  }
} else {
  scheduler_unsupported = true;   // reported, see 4.7
}
var scheduler_start_merge = Sequence.prototype.start;
if (scheduler_defaults != null) {
  Sequence.prototype.start = function() {
    this.prepend_defaults(scheduler_defaults);
    return scheduler_start_merge.apply(this, arguments);
  };
}
// body evaluated as now; the merge patch restored in finally
```

- In estimation mode the existing estimate patch of `start()` is installed first and the merge patch wraps it, so the estimate is taken from the merged sequence; `estimate_result()` needs no change.
- Every patch is restored in `finally`, in reverse order of installation, also after an exception in the defaults or the body.
- `scheduler_task` is passed to the defaults like to the body. The spec discourages conditional defaults and points to `@defaults no`.
- The exact form of the "unsupported" report is left to the implementation (for example a `DEFAULTS` item in `SCHEDULER_RESULT` or a separate report), as long as the scheduler can tell it once per appearance of the Scripting Agent (4.7).

### 4.5 Validation and estimates

- When `DEFAULTS` is set, its task is edited or renamed, or the Scripting Agent appears, the scheduler sends a validation script: it evaluates the defaults with the capture patch, calls `check_defaults()` (5.1) on the captured sequence and reports through `SCHEDULER_RESULT` under its token.
- An invalid defaults task (script error, no sequence built, a step not allowed) turns `AGENT_SCHEDULER_HOOKS` Alert, for example `The defaults 'Defaults' are invalid: step 'capture_batch' is not allowed`, and `START` is refused as for a hook that names no task. Tasks are not marked with a script error because of the defaults.
- After a successful validation that follows a change, every task that gets the defaults is marked for a new estimate (Busy, as after an edit) and estimated through the existing queue; the night plan is made again afterwards.
- A change of the defaults while a task runs takes effect at the next run, as an edit of a hook does.

### 4.6 Failures

- A failing default step ends the run as a failure through the existing `SEQUENCE_FAILURE` path. `Sequencer.js` prefixes the message with `Defaults: `, so the run history and the messages say where it failed; the scheduler needs no extra logic.
- It counts as a run failure: retries, the failure counters and `@preempted` behave as for any failure.
- A body or defaults error thrown by `prepend_defaults()` during `start()` is reported by the wrapper as an `error` result: a failed start.

### 4.7 Scripting Agent without support (owner decision)

A Scripting Agent whose `Sequencer.js` has no `prepend_defaults` (an older INDIGO on a remote host): tasks run without defaults, and the scheduler says once per appearance of the Scripting Agent: `The Scripting Agent '<name>' does not support task defaults, update INDIGO on its host; tasks run without defaults`. Validation is skipped in that case; `START` is not refused for it.

### 4.8 Task list (owner decision)

A task with `@defaults no` has the flag `no defaults` in the task list. Hooks show nothing (no defaults is their default); a hook with `@defaults yes` may show `defaults`, left to the implementation.

### 4.9 Unchanged

The labelling of the saved data (`OBJECT`, `SUBDIR`, FITS headers before the run, restored after it), the run phase and its transitions, the run history (no extra rows), the unsafe hold, urgent preemption, pause, abort and the ownership of the sequencer.

## 5. `Sequencer.js`

### 5.1 `Sequence.prototype.check_defaults()`

Returns `null` when the sequence is valid as defaults, otherwise the reason. A step is allowed when its `execute` name is on an allowlist kept in the library, next to the builders it names.

Allowed (initial list, owner decision):

| Area | Builders |
|---|---|
| Device selection inside the Imager Agent | `select_imager_camera`, `select_filter_wheel`, `select_focuser`, `select_rotator` |
| Camera | `select_camera_mode`, `select_frame_type`, `select_image_format`, `set_frame`, `reset_frame`, `set_gain`, `set_offset`, `set_gamma` |
| DSLR | `select_program`, `select_aperture`, `select_shutter`, `select_iso` |
| Imager features | `set_imager_feature` and the internal items of `enable_dithering`/`disable_dithering` and of the filter-offset features |
| FITS | `set_fits_header`, `remove_fits_header` |

Rejected: captures and previews; every slow step (goto, sync, park, home, focus, dome, guiding calibration, cooler, filter change, rotator goto); waits and `break_*`; `repeat`, `recovery_point`, `resume_point` and the failure-handling builders; agent selection; `load_config`, `load_driver`; `set_directory`, `set_subdirectory`, `set_object_name`, `set_local_mode`; the meridian flip, `set_pause_after_transit` and the solver settings; `evaluate`. Non-zero frames, exposure or slow counts also fail the check. `select_filter` and the cooler setpoint are excluded on purpose: each would add a slow step to every task and the body sets them anyway.

### 5.2 `Sequence.prototype.prepend_defaults(defaults)`

1. Throws with the reason of `defaults.check_defaults()` when it is not `null`.
2. Copies the defaults' items with `step: 0`, `progress` `0 … n−1`, `exposure: 0` and `defaults: true`, and puts them in front of `this.sequence`.
3. Adds `n` to the `progress` of every body item and to `this.progress`, which `start()` passes as `progress_total`.
4. Adds the defaults' `operations`, `slow` counts and `waits` to the body's; `frames` and `exposure` are zero by the check.
5. Marks the sequence as merged; a second call does nothing.

### 5.3 Runtime

- In `set_switch`, `change_numbers` and `change_texts`, for the current item with `defaults: true`: a missing property, or a switch item that does not exist, is skipped with the message `Defaults: '<property>' is not present on '<device>', skipped`. A Busy device, an Alert answer and a refused value still fail.
- `failure()` prefixes the message with `Defaults: ` when the current item has `defaults: true`.
- Nothing else changes: step lights, loops, recovery and resume points, abort, pause and library reloads.

### 5.4 Resulting behaviour

| | During the defaults | During the body |
|---|---|---|
| `STEP` | 0 | the task's own numbers |
| step light 0 | Busy | as now |
| `PROGRESS` / `PROGRESS_TOTAL` | 0 … n−1 / total including n | n … |
| `EXPOSURE` | 0 | as now |
| failure message | `Defaults: …` | as now |

A failure in the defaults leaves step light 0 Alert although the body's step 0 never ran; accepted as cosmetic.

## 6. Backwards compatibility of `Sequencer.js` (owner requirement)

- All changes are additive. Existing builders, their item format, the runtime and every published property (`SEQUENCE_NAME`, `SEQUENCE_STATE`, `SEQUENCE_STEP_STATE`, `SEQUENCE_FAILURE`, `LOOP_n`, `SEQUENCER_OWNER`, `MERIDIAN_FLIP`, `FLIPPER_STATE` and the rest) behave exactly as before for every sequence without merged defaults, including scripts and clients such as Ain Imager that load the library themselves.
- No existing function changes its signature or meaning. The tolerant handling and the `Defaults: ` prefix apply only to items with `defaults: true`.
- A new scheduler with an older `Sequencer.js` runs tasks without defaults with a warning (4.7). An older scheduler or any other client works unchanged with the new `Sequencer.js`.
- The library-reload rules (a running sequence and an enabled flip survive a reload) are unchanged.

## 7. Caveats to document

1. The body is evaluated before any step runs. Direct property changes or state reads in the body's JavaScript happen before the defaults and are overridden by them; settings belong in `Sequence` steps.
2. A task run by hand outside the scheduler, for example copied to Ain Imager, gets no defaults.
3. Later body settings override the defaults. A mode set twice costs a little on cameras that are slow to change modes; an unchanged value is skipped (`set_switch` same-value handling).
4. A `CCD_MODE` change resets `CCD_FRAME` in many drivers, so the defaults set the mode before the frame; the spec example shows that order.

## 8. Naming (owner decision)

"Task defaults" in the UI and the documents; `DEFAULTS`, `@defaults`, `check_defaults()` and `prepend_defaults()` in the protocol and the library. Chosen over "prologue", which describes the mechanism and suggests that any step may run first.

## 9. User interface (`indigo_server/resource/scheduler.html`)

- A "Task defaults" selector in the hooks editor.
- `@defaults` in the header form of the task editor.
- A `defaults` badge on the task named in `DEFAULTS`.
- The Alert text of invalid defaults.
- The `no defaults` flag in the task list.

## 10. Documentation and versions

| File | Change |
|---|---|
| `indigo_drivers/agent_scheduler/doc/SCHEDULER.md` | new section "Task defaults"; "State between tasks" rewritten; `DEFAULTS` under "Hooks" and "Agent properties"; `@defaults` under "Header keys"; the wrapper under "Running a task"; estimates under "Task duration"; tests |
| `indigo_drivers/agent_scheduler/doc/SCHEDULER_DATA_MODEL.md` | the `DEFAULTS` item and `@defaults` |
| `indigo_drivers/agent_scheduler/doc/SCHEDULER_COMPARISON.md` | state between tasks |
| `indigo_drivers/agent_scripting/library/Sequencer.md` | `check_defaults()`, `prepend_defaults()`, the allowlist, the tolerant runtime |
| `indigo_docs/PROPERTIES.md` | `AGENT_SCHEDULER_HOOKS.DEFAULTS` |

Increment `DRIVER_VERSION` of the Scheduler Agent and of the Scripting Agent, which embeds `Sequencer.js`.

## 11. Tests

`Sequencer.js` (`indigo_test/integration/test_agent_scripting_sequencer.c` and its simulators):

- merged step numbers, progress, `progress_total` and counters; the step lights;
- defaults in front of a body that starts with `repeat()`, `recovery_point()`, `continue_on_failure()` or `break_at()`;
- the allowlist: each allowed builder passes, each rejected class fails;
- a missing property or item skipped with its message; Busy, Alert and a refused value fail with the `Defaults: ` prefix;
- a second merge does nothing; abort and pause during the defaults;
- backwards compatibility: the existing tests pass unchanged, and a sequence without defaults publishes the same states as before.

Scheduler unit (`indigo_test/unit/test_agent_scheduler_script.c`, `test_agent_scheduler_header.c`):

- the wrapper text with and without defaults in both modes; every patch restored after an exception in the defaults or the body; the missing-support path;
- `@defaults` parsing and the default for each run kind.

Scheduler integration (`indigo_test/integration/test_agent_scheduler.c`):

- `DEFAULTS` naming no task, an invalid task and a valid task; `START` refused while the defaults are invalid;
- re-estimation after a change of the defaults; estimates including the defaults' operations;
- a task that changes mode, gain and frame, followed by a task that starts from the defaults;
- a failure in the defaults recorded as `Defaults: …` with a retry used;
- urgent preemption with defaults on both tasks;
- hooks without, and with, `@defaults yes`; the defaults task named as a hook runs without defaults;
- a change of the defaults during a run applied at the next run;
- a Scripting Agent without support: one message per appearance, tasks run without defaults;
- persistence of `DEFAULTS`, and an older configuration without it;
- the `no defaults` flag in the task list.

## 12. Implementation phases

1. `Sequencer.js`: `check_defaults()`, `prepend_defaults()`, the tolerant runtime and their tests.
2. Scheduler: the `DEFAULTS` item, `@defaults`, the wrapper, validation and re-estimation, messages, the task-list flag and their tests.
3. `scheduler.html`.
4. Documentation and the spec's "Implementation phases".

## 13. Open questions

None. The owner decided: tasks run without defaults with a warning on an older Scripting Agent; the allowlist as proposed, without `select_filter` and the cooler; hooks get no defaults unless `@defaults yes`; `no defaults` flag in the task list; the name "Task defaults"; `Sequencer.js` stays backwards compatible.
