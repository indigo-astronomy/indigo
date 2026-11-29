# Planner agent

Plans tasks written as `Sequencer.js` programs into timed executions and executes the plan through the Scripting Agent, over one or more nights, with urgent tasks, hooks for the observatory routine and a hold for unsafe weather. Each task is a text with a `// @key value` header followed by a `Sequencer.js` body; every execution of a task has its own UUID and record in the task. The task format and the use of the agent are described in [INDIGO_AGENTS.md](../../indigo_docs/INDIGO_AGENTS.md#planner-agent) and the properties in [PROPERTIES.md](../../indigo_docs/PROPERTIES.md#planner-agent).

## Supported devices

N/A

## Supported platforms

This driver is platform independent.

## License

INDIGO Astronomy open-source license.

## Use

indigo_server indigo_agent_scripting indigo_agent_mount indigo_agent_imager indigo_agent_guider indigo_agent_astrometry indigo_agent_auxiliary indigo_agent_planner ...

## Status: Under development

## Related agents

Relate the agents in `FILTER_RELATED_AGENT_LIST`, at most one per role:

- **Scripting Agent** (required for `EXECUTE_PLAN` and duration estimates). It must be built with the embedded `Sequencer.js` (`indigo_sequencer_source`); an older one ends `EXECUTE_PLAN` with `The Scripting Agent <name> has no embedded Sequencer library; update INDIGO on its host`.
- **Mount Agent** (required): its `GEOGRAPHIC_COORDINATES` are the site; 0° N, 0° E counts as unset and gives `No site: relate a Mount Agent with a valid site`.
- **Auxiliary Agent** (optional): its `AGENT_AUX_SAFETY` is the safety source.
- **Imager Agent**, **Guider Agent** and a solver (**Astrometry Agent**, **ASTAP Agent** or **Platesolver Agent**): the agents the sequencer runs on while the planner owns it. Unrelated roles use the default names `Imager Agent`, `Guider Agent` and `Mount Agent`, and an automatically chosen solver.

The related Imager, Guider, Solver and Mount agents must be on the host of the related Scripting Agent (`Agents must be on the host of the Scripting Agent`); the Auxiliary Agent may be anywhere. The selection is not saved and can't be changed while a process runs.

## Tasks

A task has three kinds, chosen by `@kind`: `ordinary` (planned), `urgent` (runs ahead of the plan, never planned) and `hook` (runs at trigger events). The header keys are `@task`, `@name`, `@kind`, `@enabled`, `@priority`, `@executions`, `@retry`, `@duration`, `@target`, `@altitude`, `@airmass`, `@hour_angle`, `@moon_separation`, `@moon_illumination`, `@twilight`, `@window`, `@interrupt` (urgent tasks) and `@trigger` (hooks); their syntax, defaults and ranges are listed in [INDIGO_AGENTS.md](../../indigo_docs/INDIGO_AGENTS.md#task-format). Every constraint must hold for the whole run of an execution. The agent adds the read-only lines `@created`, `@state`, `@effective_duration`, `@reason`, `@last_event` and one `@execution` line per record.

- **Add** a task by writing its text into `AGENT_PLANNER_ADD_TASK.TASK`; it becomes an item of `AGENT_PLANNER_TASKS` named by its UUID.
- **Edit** it by writing the changed text into its item. The records and read-only lines are kept by the agent; a key left out returns to its default; `@kind` cannot change.
- **Delete** it by writing its item empty. A running task can't be deleted.
- **Enable or disable** it by editing `@enabled`; **run it more** by raising `@executions`.

## Planning and execution

- `AGENT_START_PROCESS.RESCHEDULE` plans the outstanding executions of the enabled ordinary tasks until the later of the next sunrise and the end of the coming night. The strategy is COMPACT (earliest fit by priority), or ALTITUDE with `AGENT_PROCESS_FEATURES.OPTIMIZE_ALTITUDE`, which raises the altitude quality of the plan without planning fewer executions.
- `AGENT_START_PROCESS.EXECUTE_PLAN` takes the sequencer, runs the `STARTUP` hooks and dispatches every planned execution at its time while its constraints still hold; with `AUTO_RESCHEDULE` (default on) it plans again between executions and continues over several nights until every task has ended.
- `AGENT_PAUSE_PROCESS.PAUSE_WAIT` holds the plan and pauses a running sequence; `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks still run and are never paused.
- `AGENT_ABORT_PROCESS.ABORT` stops at once and runs no hook; `AGENT_ABORT_PROCESS.STOP` lets the running execution or hook finish and ends Ok without running any further hook, not even `SHUTDOWN` (after a `STOP`, putting the equipment away is the operator's responsibility); with nothing running it ends at once.
- The duration of a task is its `@duration`, otherwise its last measured run, otherwise an estimate from `Sequence.prototype.estimate()` plus `FRAME_OVERHEAD` and `OPERATION_OVERHEAD`, otherwise 60 min.

Hooks serve the triggers `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE` and `SAFE`; `SHUTDOWN` runs before the automatic stop and the end of the planned horizon, never after `STOP` or `ABORT`. Several hooks of one trigger run by `@priority`, higher first, then oldest first. An unsafe report from the Auxiliary Agent, or missing safety information unless `MISSING_SAFETY_IS_SAFE` is on, starts the unsafe hold: the running execution is aborted without consuming a retry, the `UNSAFE` hooks run, and work continues only after `SAFE_DELAY` minutes of safe conditions: the `SAFE` hooks run during a night with work, otherwise the planner continues in standby, so the `RESUME` hooks run before the next work.

Features, settings and all tasks with their records are saved in the agent's standard configuration file after every change.

## Labelling data

The planner sets nothing on the Imager Agent: no object name, FITS keyword or folder, and it restores nothing after a run. A task or hook body labels its data with its own steps, using the global `planner_task` that the planner defines before it runs the body:

| Field | Value |
| --- | --- |
| `planner_task.task` | the task UUID |
| `planner_task.execution` | the execution UUID; empty while the body runs for a duration estimate |
| `planner_task.name` | `@name`, or the task UUID when it is empty |
| `planner_task.run` | the ordinal of the execution among the task's records, from 1 |
| `planner_task.estimate` | `true` while the body runs for a duration estimate |
| `planner_task.ra`, `planner_task.dec` | the `@target` coordinates (J2000, hours and degrees), only with `@target` |

```js
// @name M42 LRGB
// @priority 10
// @executions 3 every 60
// @retry 1 after 30
// @target 05:35:17.3 -05:23:28
// @altitude 30
// @moon_separation 40 width 7
// @window 2026-12-01T18:00:00Z 2026-12-08T06:00:00Z

var sequence = new Sequence(planner_task.name);
sequence.set_object_name("M42");
sequence.set_directory("/data/M42/" + planner_task.execution + "/");
sequence.set_fits_header("PLTASK", "'" + planner_task.task + "'");
sequence.set_fits_header("PLEXEC", "'" + planner_task.execution + "'");
sequence.precise_goto(5, planner_task.ra, planner_task.dec);
sequence.start_guiding(1.5);
sequence.select_filter("L");
sequence.capture_batch(20, 120);
sequence.select_filter("R");
sequence.capture_batch(10, 300);
sequence.stop_guiding();
sequence.remove_fits_header("PLEXEC");
sequence.start();
```

FITS string values carry their own quotes. A change a body makes stays for the next execution unless the body resets it, so every body sets up the state it relies on. A base folder and the meridian flip are best set once, in a `STARTUP` hook:

```js
// @name Open the observatory
// @kind hook
// @trigger STARTUP NIGHT_START RESUME
// @duration 10

var sequence = new Sequence(planner_task.name);
sequence.set_directory("/data/planner/");
sequence.enable_cooler(-10);
sequence.dome_open();
sequence.unpark();
sequence.enable_meridian_flip(true, 0);
sequence.start();
```

```js
// @name Close the observatory
// @kind hook
// @trigger SHUTDOWN NIGHT_END IDLE UNSAFE
// @duration 5

var sequence = new Sequence(planner_task.name);
sequence.park();
sequence.dome_close();
sequence.disable_cooler();
sequence.start();
```

## Notes

- The body is also run to estimate its duration, with `Sequence.prototype.start()` replaced, so it must only build its sequence before `start()`: no property changes, timers or messages. A body that throws, or never calls `start()`, is a script error and the task is not planned until it is edited.
- The planner loads the `Sequencer.js` embedded in the Scripting Agent into the idle sequencer before every dispatch and estimate, so its sequences always run on that copy, also after a client loaded another version.
- After a server restart `EXECUTE_PLAN` must be started again. An execution that was running is followed until its sequence ends, otherwise it fails with `interrupted by planner restart, outcome unknown`.
- Related-agent selection is not saved.
