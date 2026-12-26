# Planner Agent

**DRAFT — source-inspected operating manual. Examples have not been run by this documentation task; they were checked against the agent source, its user guide and design notes, not against simulators or hardware.**

Module `indigo_agent_planner`; device `Planner Agent`; behavior below applies to driver version 3.0.0.22. The planner keeps a list of tasks. Each task is one text: a header of `// @key value` lines, one empty line, then a `Sequencer.js` program. `RESCHEDULE_PLAN` turns the outstanding work into a plan of timed executions; `EXECUTE_PLAN` runs that plan through the Scripting Agent, night after night, until every task is done. Each execution has its own UUID and a record line inside its task, so the plan and the history are read from the task texts.

What it does not do: it never sets anything on the Imager Agent (no object name, folder or FITS keyword, nothing restored after a run); task and hook bodies label their own data. It moves equipment only through the bodies it runs, so parking, closing and warming happen only if hooks do them. It does not limit a run to its planned duration, does not learn operation durations, and does not resume `EXECUTE_PLAN` after a server restart. The related-agent selection is not saved.

The planner loads the `Sequencer.js` copy embedded in the Scripting Agent (global `indigo_sequencer_source`) itself, in every dispatch and estimate. The native Sequencer bootstrap described in the [Sequencer guide](sequencer.md) is therefore not needed for planner tasks, but the Scripting Agent must come from an INDIGO version that embeds the library. Task bodies use the builder methods listed in that guide.

## Function inventory

| Function ID | Exact interface | Meaning / result |
| --- | --- | --- |
| `planner.load` | Server `DRIVERS.indigo_agent_planner`, plus `indigo_agent_scripting` and `indigo_agent_mount` | Load the planner and the agents it needs; see [Bootstrap](#bootstrap-and-operating-workflow). |
| `planner.relate` | `FILTER_RELATED_AGENT_LIST.<exact agent name>` | Relate at most one agent per role; frozen while a process runs; not saved. |
| `planner.add-task` | `AGENT_PLANNER_ADD_TASK.TASK` | Add one task text; Ok with `Task <uuid> added` or Alert with the first error. |
| `planner.inspect` | `AGENT_PLANNER_TASKS.<task uuid>` | Read a task with its derived state, reason and execution records; the plan is the set of `PLANNED` records. |
| `planner.edit-task` | `AGENT_PLANNER_TASKS.<task uuid> = <changed text>` | Replace editable keys and body; records are kept. |
| `planner.delete-task` | `AGENT_PLANNER_TASKS.<task uuid> = ""` | Delete; refused for a running task. |
| `planner.plan` | `AGENT_START_PROCESS.RESCHEDULE_PLAN` | Plan only; ends Ok with `Planned <p> of <q> outstanding executions until <time>` or Alert. |
| `planner.execute` | `AGENT_START_PROCESS.EXECUTE_PLAN` | Plan when needed and run the plan; Busy for the whole run, possibly over several nights. |
| `planner.pause` | `AGENT_PAUSE_PROCESS.PAUSE_WAIT` | Pause/resume `EXECUTE_PLAN`; forwarded to the running sequence. |
| `planner.stop` | `AGENT_ABORT_PROCESS.STOP` | Let the running record finish, then end without any hook. |
| `planner.abort` | `AGENT_ABORT_PROCESS.ABORT` | Abort the running sequence and the Guider Agent at once; no hook runs. |
| `planner.abort-execution` | `AGENT_ABORT_PROCESS.ABORT_TASK` | Cancel only the running ordinary or urgent execution; the plan execution continues (driver version 3.0.0.23 and later). |
| `planner.features` | `AGENT_PROCESS_FEATURES` | Strategy, missing-safety policy, automatic replanning, night definition. |
| `planner.settings` | `AGENT_PLANNER_SETTINGS`, `AGENT_PLANNER_OPERATION_DURATIONS` | Altitude band, night offsets, overheads, delays, timeouts, slow-step durations. |
| `planner.reset` | `AGENT_START_PROCESS.RESET` | Features, settings and operation durations back to defaults; tasks kept. |
| `planner.monitor` | `AGENT_PLANNER_STATUS`, `AGENT_PLANNER_TASK_PROGRESS`, `AGENT_PLANNER_TASKS`, `get_messages` | Observe phase, reasons, progress, outcomes and failures. |

## Bootstrap and operating workflow

1. Read `Server.DRIVERS` and load `indigo_agent_planner`, `indigo_agent_scripting` and `indigo_agent_mount` when they are offered, plus the agents the task bodies use (Imager, Guider, a solver such as `indigo_agent_astrometry`, optionally `indigo_agent_auxiliary` for safety) and the hardware drivers; follow [server/device preparation](../server-and-devices.md). Select cameras, mount, guider and other devices in those agents as their manuals describe. Verify with `list_devices` that `Planner Agent` exists; `find_properties({"query":"AGENT_PLANNER"})` lists its properties.
2. Make sure the Mount Agent has a site: its `GEOGRAPHIC_COORDINATES` (`LATITUDE`, `LONGITUDE`, `ELEVATION`). Planning needs a site even for tasks without a target; 0° N, 0° E counts as no site.
3. Relate the agents in one partial write, using names exactly as offered in `FILTER_RELATED_AGENT_LIST`, for example `{"device":"Planner Agent","property":"FILTER_RELATED_AGENT_LIST","items":{"Scripting Agent":true,"Mount Agent":true,"Imager Agent":true,"Guider Agent":true}}`. Relate them again after every server restart.
4. Add each task with `set_property` on `AGENT_PLANNER_ADD_TASK.TASK` and `wait`. Read the task back from `AGENT_PLANNER_TASKS` and check `@reason` and `@effective_duration`; an estimate runs on the Scripting Agent after the add, so the duration may change a few seconds later.
5. Optionally preview the plan with `RESCHEDULE_PLAN`, then read the `@execution ... PLANNED ...` lines of each task and `AGENT_PLANNER_STATUS`.
6. Start `EXECUTE_PLAN`. It is a long process: monitor it as in [Execution, completion and failure](#execution-completion-and-failure) instead of waiting for it to finish.
7. End it with `STOP` (graceful) or `ABORT` (immediate) when needed, then check the equipment yourself: neither runs a hook, so nothing is parked or closed by the planner.

A minimal test task, which uses no equipment:

```text
// @name Test
// @duration 1

var sequence = new Sequence(planner_task.name);
sequence.wait(10);
sequence.start();
```

Send it as one JSON string with `\n` line breaks. Without `@target` it has no twilight limit and can run at any time.

## Task text

- The header is the run of `// @key value` lines at the top (keys case-insensitive, empty `//` lines allowed); one empty line separates the body. The body builds a `Sequence` and calls `start()` once.
- Limits: at most 16 KiB of header (as the planner writes it) and body, a non-empty body, at most 128 tasks. Only the first error is reported, as `line <n>: @<key>: <problem>`; an edit error starts with `task <uuid>: `.
- The body also runs for the duration estimate with `start()` replaced. Before `start()` it must only build the sequence: no property changes, timers or messages. A body that throws or never calls `start()` is a script error (`@reason script error: ...`) and is not planned until edited.
- The global `planner_task` gives the body `task` (task UUID), `execution` (execution UUID, empty during an estimate), `name`, `run` (number from 1), `estimate` (boolean), with `@target` or `@orbit`, `ra` (hours) and `dec` (degrees), J2000, and, with `@motion` or `@orbit`, `ra_rate`, `dec_rate` and `rate_unit` (`s`, `min` or `h`) for `set_object_motion()`. State such as folder, filter, object name or cooling carries over between executions: every body sets up what it relies on. Quick equipment settings that every task should start from (gain, frame, dithering and the like) belong in the task defaults, a `DEFAULTS` hook, see below. Only the track rate offset of the mount does not (driver version 3.0.0.21 and later): `MOUNT_TRACK_RATE_OFFSET` of the Mount Agent is set to 0 after every task or hook run of the planner, whatever ended it, and the next run starts only when the mount shows 0. If the mount does not clear it within `STOP_TIMEOUT`, `EXECUTE_PLAN` ends with Alert after the `SHUTDOWN` hooks.

| Key | Syntax and default | Kinds |
| --- | --- | --- |
| `@task` | UUID; new at add; must equal the edited item | all |
| `@name` | label only, at most 127 bytes; default empty | all |
| `@kind` | `ordinary` (default), `urgent` or `hook`; cannot change after add | all |
| `@enabled` | `yes` (default) or `no` | all |
| `@priority` | −1000..1000, default 0; absolute, higher planned first | all |
| `@executions` | `<N> [every <minutes>]`, N 1..1000, default 1 | ordinary, urgent |
| `@retry` | `<count> [after <minutes>]`, count 0..100, default 0 | ordinary, urgent |
| `@duration` | minutes or `HH:MM[:SS]`, above 0, at most 24 h; otherwise measured, estimated or 60 min | all |
| `@target` | `<ra> <dec>`, J2000, RA hours, Dec degrees, sexagesimal or decimal | ordinary, urgent |
| `@motion` | `<ra_rate> <dec_rate> <unit>`, constant rates, RA multiplied by cos(Dec), unit `arcsec/s`, `arcsec/min` or `arcsec/h`, at most 3600 arcsec/s; needs `@target` | ordinary, urgent |
| `@orbit` | orbital elements, J2000 ecliptic, dates TT: one line of `MPCORB.DAT` or `CometEls.txt`, `q <AU> e <ecc> i <deg> node <deg> peri <deg> T <date> [epoch <date>]` or `a <AU> e <ecc> i <deg> node <deg> peri <deg> M <deg> epoch <date>`; not with `@target` or `@motion` | ordinary, urgent |
| `@altitude` | `<min> [<max>]`, degrees 0..90; needs `@target` or `@orbit` | ordinary, urgent |
| `@airmass` | `<max>`, at least 1; needs `@target` or `@orbit` | ordinary, urgent |
| `@hour_angle` | `<from> <to>`, hours −12..12, `from` above `to` wraps through 12 h; needs `@target` or `@orbit` | ordinary, urgent |
| `@moon_separation` | `<degrees> [width <days>]`, 0..180, width 0.5..30; needs `@target` or `@orbit` | ordinary, urgent |
| `@moon_illumination` | percent 0..100, while the Moon is up | ordinary, urgent |
| `@twilight` | `civil`, `nautical`, `astronomical`, `none` or a Sun altitude −90..90; default `astronomical` with a target, else `none` | ordinary, urgent |
| `@window` | `<start> <end>` as UTC `YYYY-MM-DDTHH:MM:SSZ` or `-`, or daily `HH:MM HH:MM` UTC | ordinary, urgent |
| `@interrupt` | `after_current` (default) or `abort_current` | urgent |
| `@defaults` | `yes` (default) or `no`: run without the task defaults | ordinary, urgent |
| `@trigger` | `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE`, `SAFE`; `DEFAULTS` for the task defaults | hook |

**Moving targets** (driver version 3.0.0.25 and later). With `@orbit` the planner computes the position for every time it plans, and gives each start its own position and rates; the fields of an MPC line are separated by blanks. With `@motion`, `@target` is the position at the start of the run and is never moved, so it must be updated for another night. The body slews to `planner_task.ra`, `planner_task.dec` and right after that calls `set_object_motion(planner_task.ra_rate, planner_task.dec_rate, planner_task.rate_unit)`; the mount needs `MOUNT_TRACK_RATE_OFFSET`. Orbits are two-body orbits: within 2″ at the epoch, up to 17″ 60 days from it for near-Earth asteroids, worse or useless at a very close approach. The planner reports an epoch more than 120 days away. The rates are constant during a run: the drift after 1 h / 4 h was 0.1″ / 2.3″ for a comet at 1.6 AU, 1″ / 16″ at 0.21 AU, 11″ / 178″ at 0.07 AU and 82″ / 1342″ at 0.013 AU. Prefer several short executions (`@executions`) with `@orbit` to one long run.

Constraints must hold for the whole run, checked every minute. Every target must also stay within `MIN_ALTITUDE`..`MAX_ALTITUDE`; `@altitude` only narrows that band. The published task adds read-only lines that the planner ignores when the text is written back: `@created`, `@state <STATE> succeeded <S>/<N> planned <P> outstanding <O>`, `@effective_duration <HH:MM:SS> <set|measured|estimated|default>`, `@reason`, `@last_event` and one `// @execution <uuid> <time> <STATE> <start> <end> <latest> <flags> <description>` line per record, and one `// @position <uuid> <ra> <dec>` line per record with a position: J2000, predicted for the planned start of a `PLANNED` record, otherwise what its script got. The derived task state is the first that applies of `RUNNING`, `SUCCEEDED`, `FAILED`, `PLANNED`, `UNPLANNED`; an execution record is `PLANNED`, `RUNNING`, `SUCCEEDED`, `FAILED` or `UNPLANNED`. An edit replaces every editable key and the body, and an omitted key returns to its default, including `@kind`: edit the published text, not a fragment. An edit other than of `@name` or `@motion` withdraws the task's planned executions. A write to several items is applied as a whole or not at all. To run a finished task again, raise `@executions`.

## Properties

All properties are on device `Planner Agent`. `CONNECTION` is hidden; the agent works as soon as it is loaded. All are defined at load and stay defined; `AGENT_PLANNER_TASKS` is deleted and defined again whenever a task is added or deleted.

| Property | Type, perm, rule | Items and meaning |
| --- | --- | --- |
| `FILTER_RELATED_AGENT_LIST` | switch, RW, any of many | Agent names. Roles by name prefix: `Scripting Agent`, `Mount Agent`, `Auxiliary Agent`, `Imager Agent`, `Guider Agent`, solver (`Astrometry Agent`, `ASTAP Agent`, `Platesolver Agent`). A second agent of a role is refused with `Only one <role> agent can be related`; changes during a process are refused. |
| `AGENT_START_PROCESS` | switch, RW, at most one | `RESCHEDULE_PLAN`, `EXECUTE_PLAN`, `RESET`. Busy while a process runs. |
| `AGENT_PAUSE_PROCESS` | switch, RW, any of many | `PAUSE_WAIT`; Busy while paused. |
| `AGENT_ABORT_PROCESS` | switch, RW, at most one | `ABORT`, `STOP`, `ABORT_TASK`; Busy while an abort, a stop or the cancellation of an execution is in progress. |
| `AGENT_PROCESS_FEATURES` | switch, RW, any of many | `OPTIMIZE_ALTITUDE` (off: COMPACT, as early as possible; on: ALTITUDE, higher in the sky with `FLIP_PENALTY` per expected meridian flip), `MISSING_SAFETY_IS_SAFE` (off), `AUTO_RESCHEDULE` (on), `NIGHT_CIVIL` / `NIGHT_NAUTICAL` (default) / `NIGHT_ASTRONOMICAL` (Sun below −6°, −12°, −18°; exactly one stays on). |
| `AGENT_PLANNER_ADD_TASK` | text, RW | `TASK`: the task text; cleared after an accepted add. |
| `AGENT_PLANNER_TASKS` | text, RW | One item per task, named by its UUID, labelled with `@name` or the UUID; the value is the published task text. |
| `AGENT_PLANNER_STATUS` | text, RO | `PHASE` (`IDLE`, `PLANNING`, `ESTIMATING`, `STARTING`, `WAITING`, `STANDBY`, `RUNNING`, `HOOK`, `PAUSED`, `UNSAFE_HOLD`, `STOPPING`, `STOPPING_SEQUENCE`), `REASON` (why nothing runs, for example `<execution uuid> starts at HH:MM UTC, as planned` or `<task uuid> would be interrupted by urgent task <uuid> at HH:MM UTC`), `PLAN` (`VALID`, `DIRTY`, `STALE`, `FAILED: <reason>`), `PLANNED_AT`, `NIGHT` (`<start> <end>`), `LAST_UNSAFE`. Always Ok. |
| `AGENT_PLANNER_TASK_PROGRESS` | number, RO | `PROGRESS` 0..100 %, step 1: time since the running record started, without paused time, as a share of its dispatched duration; Busy while a record runs, Ok with 0 otherwise; stays at 99 while a run overruns. |
| `AGENT_PLANNER_SETTINGS` | number, RW | `MIN_ALTITUDE` ° 0..90 (20), `MAX_ALTITUDE` ° 0..90 (90), `NIGHT_START_OFFSET` and `NIGHT_END_OFFSET` min −240..240 (0), `FLIP_PENALTY` min 0..120 (10), `FRAME_OVERHEAD` s 0..600 (10), `OPERATION_OVERHEAD` s 0..3600 (5), `SAFE_DELAY` min 0..1440 (10), `IDLE_DELAY` min 0..1440 (30), `SLIP_TOLERANCE` min 0..120 (5), `CHECK_INTERVAL` s 1..3600 (30), `START_TIMEOUT` s 5..600 (30), `STOP_TIMEOUT` s 1..3600 (60). `MIN_ALTITUDE` at or above `MAX_ALTITUDE` is refused. |
| `AGENT_PLANNER_OPERATION_DURATIONS` | number, RW | Seconds 0..3600 per slow step for estimates: `FOCUS` 180, `PRECISE_GOTO` 150, `SLEW` 120, `SYNC_CENTER` 30, `PARK` 120, `HOME` 120, `DOME_SLEW` 180, `DOME_PARK` 180, `DOME_OPEN` 60, `DOME_CLOSE` 60, `CALIBRATE_GUIDING` 180, `COOLER` 300, `FILTER_CHANGE` 5, `ROTATOR_GOTO` 60. |

Features, settings, operation durations and all tasks with their records are saved in the agent's configuration after every change. A change of the strategy, the night, a setting or a duration makes the plan dirty but never stops a running execution. `RESET` is refused with `A process is already running` while a process runs.

## Execution, completion and failure

Every planner write is handled on the agent queue: the property goes Busy, then Ok or Alert. Use `set_property` with `wait` (at most 50 s) for short requests, `wait_property` (repeat for longer ones) and `get_messages({"device":"Planner Agent"})` for the reason; most outcomes are reported as messages, not as item values.

| Request | Completion seen by `set_property` with `wait` |
| --- | --- |
| `AGENT_PLANNER_ADD_TASK.TASK` | Ok (`Task <uuid> added`) or Alert with the first error. An urgent task added without `EXECUTE_PLAN` gives `Urgent task queued, but EXECUTE_PLAN is not running`. |
| `AGENT_PLANNER_TASKS.<uuid>` | Ok after an edit; Alert with the first error. A delete redefines the property, so the wait can report `deleted`: read the property again. |
| `RESCHEDULE_PLAN` | Ok with `Planned ...`, or Alert with `No site: relate a Mount Agent with a valid site`, `Planning aborted` or a planning failure. It first waits for pending estimates; repeat `wait_property` until not Busy. |
| `EXECUTE_PLAN` | Alert at once when refused: `No Scripting Agent is related`, `Agents must be on the host of the Scripting Agent`, `No site: ...`, `The task defaults <uuid> are invalid: ...`. Otherwise it stays Busy and the wait times out; that is the normal running state. A start while any process runs stays Busy with `A process is already running`. |

While `EXECUTE_PLAN` runs, the planner takes the Scripting Agent's sequencer (`Plan execution started`, then `The sequencer is taken, the plan is executed`); a sequencer owned by another client, such as the Scheduler Agent, ends the start with `The sequencer is owned by <owner>`, and a Scripting Agent without the embedded library ends it with an Alert naming that agent. It runs `STARTUP` hooks, waits for each planned start (`PHASE` `WAITING`, `REASON` names the next execution), checks the constraints again, dispatches the execution (`STARTING`, then `RUNNING`) and records `SUCCEEDED` with its run length or `FAILED` with a reason (`Execution <uuid> of task <uuid> succeeded`, `... failed: <reason>`, `... missed its window`). With `AUTO_RESCHEDULE` it plans again between executions and night after night. Poll `AGENT_PLANNER_STATUS`, `AGENT_PLANNER_TASK_PROGRESS` and the task records; `wait_property` with `until` `revision` on `AGENT_PLANNER_STATUS` waits for the next change. The process ends when `AGENT_START_PROCESS` leaves Busy:

- Ok: `All tasks finished` (every ordinary and urgent task succeeded, failed or is disabled, after the `SHUTDOWN` hooks), `Plan execution stopped`, or the end of the planned horizon with `AUTO_RESCHEDULE` off. With no task at all the process keeps running, ready for urgent tasks.
- Alert: `Plan execution aborted`, a failed `STARTUP`, `NIGHT_START`, `RESUME`, `UNSAFE`, `SAFE` or `SHUTDOWN` hook (after `SHUTDOWN` where it applies), `Sequencer ownership lost`, `The running sequence did not stop in time`, or a start refusal.

For the detail of a failed execution, read its `@execution` description (`final: ...`, `retried: ...`, `retry pending: aborted by user`, `cancelled: aborted by user`, `window expired`), the Scripting Agent's `SEQUENCE_FAILURE.MESSAGE` and `SEQUENCE_STATE`, and the messages of the agents the body used. A missed window, a refused dispatch, an urgent interruption and an unsafe interruption return the execution to `UNPLANNED` without using the retry budget.

## Pause, stop and abort

- **Pause** `PAUSE_WAIT=true`: nothing new starts and a running sequence is paused; `false` resumes the same execution. Refused with `No plan execution is running` outside `EXECUTE_PLAN`. `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks still run during a pause. Windows can pass while paused. If another client aborts the planner's sequence, the execution fails with `aborted externally` and the planner pauses itself; turn `PAUSE_WAIT` off to continue.
- **Stop** `STOP=true`: the running execution or hook finishes and is recorded, then the process ends Ok with `Plan execution stopped`; with nothing running it ends at once. `AGENT_ABORT_PROCESS` stays Busy until then, which may be long. Refused with `No process is running` when no process runs. No hook runs afterwards.
- **Abort** `ABORT=true`: the running sequence and the Guider Agent are aborted; the execution fails as `retry pending: aborted by user`. The planner waits up to `STOP_TIMEOUT` for the Scripting, Imager, Mount, Guider and solver agents to become idle, then the process ends Alert with `Plan execution aborted`; `AGENT_ABORT_PROCESS` returns to Ok at that end. During `RESCHEDULE_PLAN` it ends planning with `Planning aborted` and keeps every record. `ABORT` during a `STOP` escalates it. Set one item per request.
- **Abort one execution** `ABORT_TASK=true`: the running ordinary or urgent execution is aborted and its record ends `FAILED` with `cancelled: aborted by user`; the process goes on with the next execution, which may belong to the same task. `AGENT_ABORT_PROCESS` is Busy until the agents are idle, then Ok with `The execution is cancelled, the plan execution continues`. The cancelled execution counts towards `@executions`, is not retried and uses no retry; the task is not disabled. To run it again raise `@executions`; to skip the rest of the task set `@enabled no` first. A pause stays on. Refused with Alert when no execution runs (`No execution is running`) or while a hook runs (`ABORT_TASK does not abort a hook`); foreign sequences are never aborted. It acts on whatever execution runs when the agent handles it, so read the running record before the request.

Abort and stop are not an equipment shutdown: check mount, dome, camera cooling and guiding afterwards and stop them through their own agents if needed.

## Urgent tasks, hooks and safety

- **Urgent** (`@kind urgent`) tasks are never planned; while `EXECUTE_PLAN` runs, the first one that may run (constraints hold for the whole run) starts ahead of the plan by `@priority`. The plan keeps the time of predictable urgent runs free: an ordinary execution starts only when it ends by the next urgent start that window, constraints, spacing and retry delay allow, a shorter one that fits is preferred, otherwise the planner waits and `REASON` names both tasks. `@interrupt abort_current` aborts a running ordinary execution, which returns to `UNPLANNED` and starts again later from the beginning. Urgent tasks never interrupt another urgent task or a hook, and do not start while paused, in the unsafe hold or during a `STOP`.
- **Hooks** (`@kind hook`) run at the events named in `@trigger`, only during `EXECUTE_PLAN`, never interrupting a running execution; several hooks of one event run by priority. A hook without `@trigger` never runs (`@reason no trigger`). Only a hook with `@duration` reserves time at the night ends or before `RESUME`. Typical use: `STARTUP NIGHT_START RESUME` hooks open and prepare, `SHUTDOWN NIGHT_END IDLE UNSAFE` hooks park and close. Set the storage root (`set_directory()`) and meridian flip once in a `STARTUP` hook.
- **Task defaults** (driver version 3.0.0.24 and later): a hook with `@trigger DEFAULTS` never runs on its own; the steps of its sequence are put in front of the body of every ordinary and urgent execution, also of repeats and retries, except of tasks with `@defaults no`. Only quick settings are allowed (device selection, frame, gain, offset, dithering, imager features, tracking, FITS headers), no capture, wait, slew, filter change, cooling, folder or object name. After adding or editing it read its `@reason`: `invalid defaults: <reason>` refuses `EXECUTE_PLAN` with `The task defaults <uuid> are invalid: <reason>`; `defaults not used: ...` means that another `DEFAULTS` hook comes first. A failed default step fails the execution with `Defaults: ...`. Event hooks run without the defaults, and no duration includes them.
- **Safety**: with an Auxiliary Agent related, its `AGENT_AUX_SAFETY.SAFE` light drives the unsafe hold; missing information (no property, Idle/Busy light, Alert property) is unsafe unless `MISSING_SAFETY_IS_SAFE` is on. Without an Auxiliary Agent safety is not monitored. An unsafe report aborts the running execution (`interrupted: unsafe`) and non-exempt hooks, runs `UNSAFE` hooks and holds (`PHASE` `UNSAFE_HOLD`) until conditions have been safe for `SAFE_DELAY`. A start in unsafe conditions waits for safe conditions.

## Interactions with other agents

- **Scripting Agent** (required for `EXECUTE_PLAN` and estimates): runs every body through `AGENT_SCRIPTING_RUN_SCRIPT`; the planner observes its `SEQUENCE_STATE`, `SEQUENCE_FAILURE`, `SEQUENCER_OWNER` and `MERIDIAN_FLIP`, and defines on it the read-only text property `AGENT_PLANNER_DISPATCH` (group `Planner`; `OWNER`, `TOKEN`, `RUN`, `KIND`, `RESULT`, `WARNING`, counts). `AGENT_PLANNER_DISPATCH.TOKEN` is a correlation id and MCP returns it unmasked; the planner does not need a client to read it. Do not run, pause or abort sequences on the Scripting Agent directly while the planner owns it: a hand-started sequence postpones the start, a foreign abort pauses the planner, and `@interrupt abort_current` or unsafe conditions abort a hand-started sequence.
- **Mount Agent** (required for planning): its `GEOGRAPHIC_COORDINATES` are the site; it is the mount of the sequencer.
- **Imager, Guider and solver agents**: passed to the sequencer when it is taken; the planner waits for them to stop after an abort and aborts the Guider Agent when an execution is interrupted. An unrelated Imager, Guider or Mount role uses the default-named agent on the Scripting Agent's host. Related Imager, Guider, solver and Mount agents must be on the Scripting Agent's host (`<name> @ <host>` names); the Auxiliary Agent may be anywhere.
- **Auxiliary Agent** (optional): safety source, see above.
- **Scheduler Agent** or another client holding the same sequencer blocks `EXECUTE_PLAN`; run one owner at a time.

## Limitations and safety notes

- All times are UTC, `YYYY-MM-DDTHH:MM:SSZ`; nightly windows are UTC too. Read the clock and the `NIGHT` item rather than assuming local time.
- Durations are planning values only. A task with the default 60 min duration plans and reports progress poorly; set `@duration` when the estimate falls back to the default (a message asks for it).
- Constraints are sampled every 60 s; ALTITUDE is a bounded local search, not an optimum. There is no horizon profile, measured sky condition, mosaic or per-run time limit.
- A task whose stored form with records exceeds 512 KiB less 1 KiB is not saved and is missing after a restart (message `Task <uuid> is not saved: ...`). If the configuration could not be restored completely, automatic saving is suspended until `CONFIG.SAVE`; `REASON` says so.
- After a server restart, relate the agents again and start `EXECUTE_PLAN` again; an execution that was running is followed until it ends or fails with `interrupted by planner restart, outcome unknown`.
- Starting `EXECUTE_PLAN` commands real equipment through the task bodies, unattended and possibly for several nights. Confirm the tasks, hooks, site and safety source with the user before starting it, and keep a working shutdown hook.

Maintainer evidence: [agent source](../../../indigo_drivers/agent_planner/indigo_agent_planner.c), [design](../../../indigo_drivers/agent_planner/doc/DESIGN.md), [Planner User Guide](../../INDIGO_PLANNER_GUIDE.md), [property reference](../../PROPERTIES.md#planner-agent). These links support review; the embedded manual is usable without them.
