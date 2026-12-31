# INDIGO Scheduler

Revision: 30.12.2026

Author: **Rumen G. Bogdanovski**

e-mail: *rumenastro@gmail.com*

This document is the design of the INDIGO Scheduler Agent. The agent decides which imaging task runs next, when it runs and under which sky conditions, and it can interrupt the running task for an urgent one. It is a design document. The agent is implemented as described here, except for the parts marked as planned, see [Implementation phases](#implementation-phases). How to use the scheduler is described in the [Scheduler User Guide](../../../indigo_docs/INDIGO_SCHEDULER_GUIDE.md).

## Motivation

INDIGO already runs imaging sequences. `Sequencer.js` executes a sequence inside the Scripting Agent (`indigo_drivers/agent_scripting/library/Sequencer.js`). It handles device selection, slewing, centering, focusing, guiding, capture and meridian flips. Only one sequence runs at a time, and the client starts it by hand.

The following are missing:

- a list of tasks that a client can create, store, download and edit;
- automatic selection of the next task from sky constraints and priorities;
- a way to stop the running task for an urgent target such as a supernova, a GRB alert or a new comet.

## Survey of existing schedulers

The last column shows the INDIGO scheduler for comparison.

| Feature | Ekos | SGP | N.I.N.A. Target Scheduler | Voyager RoboTarget | ACP Scheduler | INDIGO |
|---|---|---|---|---|---|---|
| Job unit | target + `.esq` sequence, job list `.esl` | target with events, sequence file | project → target → exposure plan (database) | set → target → shots | project → plan → observation (plan text files) | task text: `// @key` header + `Sequencer.js` body, stored in agent properties |
| Selection | greedy, re-planned every second | list order | weighted score, re-planned per step | priority order | weighted efficiency score | score, selected only between tasks; a switch between COMPACT (greedy, start the best task now) and VISIBILITY (a night plan that places the runs where their targets stand highest relative to their culmination altitude, without planning fewer runs than COMPACT) |
| Priority | row order | none | one weighted rule | Very Low … First | per-user, normalized | urgent, high, normal, low class + level 0–100 |
| Constraints | altitude, horizon, moon separation, twilight, weather | start/end time or altitude | altitude, horizon, meridian window, moon (Lorentzian), twilight per filter, minimum time span | altitude, HA window, moon phase and distance, Lorentzian | air mass, horizon, moon, dark time, checked at start and end | altitude, airmass, HA, moon separation (Lorentzian), moon illumination, twilight, time window, checked over the whole duration |
| Completion | repeat N, until a time, loop | events done or end time | accepted frames reached | shots done | plan done, "best efforts" | sequence ends Ok; repeat N with interval |
| Preempts a running job | yes (greedy) | no | no (at boundaries only) | no | by priority no; Target of Opportunity (ToO) API yes | urgent tasks only; the preempted task is retried or failed |
| Weather and safety | warning suspends, alert parks | safety monitor and recovery | N.I.N.A. triggers | yes | weather script, failed plan re-queued | unsafe hold from the Auxiliary Agent's safety: everything is aborted, the `UNSAFE` hook runs, the `SAFE` hook prepares again after a safe delay |
| Night start and end | startup and shutdown procedures; a per-job twilight limit aborts jobs at dawn; preemptive shutdown when the next job is hours away, startup again before it | end-of-sequence options (warm up, park); no nightly cycle | start and end areas of a sequence run each night, waits until dusk or dawn; Before Wait / After Wait instructions around idle waits | DragScript waits for dusk or astronomical night and loops until the night ends | `StartupObs` every evening, `ShutdownObs` every morning, at a Sun-down altitude (−12° by default); runs 24/7 | startup, shutdown and idle hooks; night start, night end and resume hooks at a scheduler-wide twilight limit, see [Night hooks](#night-hooks) |
| Observing time per project | none | none | targets grouped into projects, no time budget | targets grouped into sets, no time budget | plans grouped into projects, no time budget | optional: hours per project and semester that gate the starts, limit the plan and are charged for successful runs, see [Project time accounting](#project-time-accounting) |
| Extras | startup and shutdown queues, mosaic, retry policy | recovery mode | image grading | maximum time slot | retry bonus, VOEvent receiver | startup, shutdown and idle hooks, retry policy, night plan preview, run history |

Professional systems handle urgent observations as an interrupt that is separate from normal priorities. Las Cumbres Observatory rapid-response requests abort the observation in progress. ACP's ToO interface halts acquisition, fails the running plan and re-queues it.

ACP plan files and Ekos `.esl`/`.esq` files show that tasks are most useful as editable, shareable text documents.

The INDIGO scheduler adopts:

- an urgent interrupt that is separate from normal priorities, with the preempted task failed or re-queued (ACP ToO model);
- scoring between tasks;
- a constraint check over the whole expected task duration, so that a task is started only if it can finish;
- altitude, airmass, hour angle, moon separation (optionally Lorentzian), moon illumination, twilight and time-window constraints;
- repeat and retry;
- startup, shutdown and idle hooks;
- night start, night end and resume hooks for unattended runs over several nights, run every evening and morning at a twilight limit (ACP model);
- an unsafe hold driven by the safety of the Auxiliary Agent, with `UNSAFE` and `SAFE` hooks and a hysteresis before it ends.

It adds an optional account of the observing time awarded to projects per semester, see [Project time accounting](#project-time-accounting); a time budget was not found in the documentation of the schedulers of the table.

It deliberately leaves out continuous greedy preemption, anti-thrashing settings and frame-level resume. Image grading and mosaics are possible later extensions.

## Design principles

- **Tasks are not preemptible, except by urgent tasks and their own sky conditions.** An urgent task interrupts a running non-urgent task, and a task with `@conditions abort` is interrupted when its measured sky conditions fail, see [Sky condition constraints](#sky-condition-constraints). All other scheduling decisions are made between tasks.
- **A preempted task is failed or re-queued.** The task's header chooses which. A re-queued task reruns its sequence from the beginning.
- **A task is one human-readable text.** It consists of a header with the scheduling fields followed by an ordinary `Sequencer.js` body.
- **The agent stores tasks like the Scripting Agent stores scripts.** Tasks live in agent properties and in the agent's INDIGO configuration. The agent never reads or writes task files; clients load, save and edit files and transfer them through properties.
- **Project hours gate starts only.** The optional [project time accounting](#project-time-accounting) decides whether a task may start. It never stops a running task and does not change the priority of a project. While it is off, the scheduler behaves as without it.
- **Device control stays in `Sequencer.js`.** The scheduler does not duplicate any device logic. It uses the `Sequencer.js` embedded in the Scripting Agent (`indigo_sequencer_source`) and requires three small additions to it: a load that does not replace a running sequence, see [Running a task](#running-a-task), the `estimate()` method, see [Task duration](#task-duration), and the `SEQUENCE_FAILURE` property, which gives the reason of a failed run, see [Running a task](#running-a-task). The only device actions the scheduler performs itself are aborts and the labelling of the saved data, see [Observation data](#observation-data).

## Architecture

| Concern | Owner |
|---|---|
| Task store and persistence, header parsing, constraints, selection, urgent preemption, ephemeris, project time accounting | Scheduler Agent (`indigo_agent_scheduler`, C) |
| Device control inside a task: slew, center, focus, guide, capture, meridian flip | the task body, executed by `Sequencer.js` in the Scripting Agent |

The scheduler is a separate C agent rather than a JavaScript library, for these reasons:

- The Scripting Agent has one shared Duktape heap, and the sequencer is a singleton. A C agent watches and aborts the sequence from outside it.
- The agent keeps its task list in its own configuration and is not affected by script errors.
- Constraints use the C ephemeris functions directly:
  - `indigo_j2k_to_eq()` converts the J2000 `@target` to the equinox of the start of the sky grid, not of the wall clock, so the same inputs give the same grid whenever it is built;
  - `indigo_radec_to_altaz()` and `indigo_airmass()` give the altitude and airmass;
  - `indigo_raise_set()` gives the rise, transit and set times;
  - `indigocat_sun_equatorial_coords()` and `indigocat_moon_equatorial_coords_coarse()` (`indigocat/indigocat_solar_system.h`) give the Sun and Moon positions in J2000, which the agent precesses to the equinox of the evaluated time with `indigo_precess()`. The coarse Moon call truncates the ELP2000/82 series at 1e-6 rad per term; it stays within about 3.5 arcsec of the full theory and is about 50 times faster.

  No moon phase helper exists yet. The moon illumination and the number of days from full moon are derived from the Sun–Moon elongation. The elongation does not distinguish a waxing from a waning moon, which the constraints do not need, because the Lorentzian limit is symmetric about full moon.
- Any client can submit an urgent task with a single property change. This includes the INDIGO clients, MCP clients and a future GCN/VOEvent bridge.

The Scheduler Agent is a device with its own client, like the Scripting Agent. It does not select hardware devices, so it is not a filter agent.

### Agent dependencies

The Scheduler Agent depends directly on these agents, named by `AGENT_SCHEDULER_AGENTS` (see [Agent configuration](#agent-configuration)); the table gives the default names:

| Agent | Needed | Properties the scheduler uses | Without it |
|---|---|---|---|
| "Scripting Agent" | always | changes `AGENT_SCRIPTING_RUN_SCRIPT` to load `Sequencer.js`, estimate durations and run tasks; observes `SEQUENCE_STATE`, `SEQUENCE_FAILURE`, and the `SCHEDULER_RESULT` and `SCHEDULER_ESTIMATE` properties that the wrapper script defines there; changes `AGENT_ABORT_PROCESS` to abort a sequence | no task starts and no duration is estimated; `REASON` is `waiting for the Scripting Agent` |
| "Mount Agent" | for tasks with `@target` or `@twilight` | observes `GEOGRAPHIC_COORDINATES` for the site; observes `AGENT_START_PROCESS` to wait until the agent is idle after an abort | these tasks wait with `site coordinates unknown`; tasks with only time windows still run |
| "Guider Agent" | optional | changes `AGENT_ABORT_PROCESS` on `ABORT` and preemption, because the sequencer's abort leaves guiding running; observes `AGENT_START_PROCESS` | nothing to stop |
| "Imager Agent", the solver agent | optional | observe `AGENT_START_PROCESS`, to wait until they are idle after an abort before the next task starts; the Imager Agent also gets the [observation data](#observation-data). The solver is the configured one, otherwise the one `SEQUENCER_OWNER.SOLVER` names, e.g. "ASTAP Agent"; a name without a host suffix there gets the suffix of a remote Scripting Agent | nothing to wait for |
| "Auxiliary Agent" | for the weather and safety: the unsafe hold and the `UNSAFE` and `SAFE` hooks; for the measured sky conditions of the tasks | observes the light `AGENT_AUX_SAFETY`, item `SAFE`: Ok is safe, Alert is unsafe, Idle is no information; observes `AUX_CLOUD` and `SKY_BRIGHTNESS` and `SEEING` of `AUX_WEATHER`, see [Sky condition constraints](#sky-condition-constraints) | no safety information, which counts as safe by default or as unsafe with `AGENT_SCHEDULER_SAFETY_MISSING.UNSAFE`, see [Unsafe hold](#unsafe-hold); no sky condition readings, the transparency counts as clear and `@sky` and `@seeing` pass |

An unconfigured Mount Agent reports 0° latitude and 0° longitude, which the scheduler cannot tell from a real site, so the site must be configured in the Mount Agent: set directly with the default `AGENT_SITE_DATA_SOURCE` `HOST`, or taken from the mount, dome or GPS selected there. The sky tables are rebuilt with a new site at the next selection check.

The task bodies depend on more: the agents and devices their `Sequencer.js` steps use, by default the "Imager Agent", "Mount Agent" and "Guider Agent" and a plate solver agent selected for the Imager Agent. The scheduler does not check these; a missing one makes the run fail. Weather and other safety conditions reach the scheduler only through the Auxiliary Agent's `AGENT_AUX_SAFETY`, see [Unsafe hold](#unsafe-hold), and the measured sky conditions only through its `AUX_CLOUD` and `AUX_WEATHER`, see [Sky condition constraints](#sky-condition-constraints).

For the native Platesolver Agent used by a sequence, see the [native INDIGO solver reference](../../agent_platesolver/doc/PLATESOLVER.md).

### Agent configuration

`AGENT_SCHEDULER_AGENTS` (text, group "Agents", saved first in the configuration) has the items `SCRIPTING`, `IMAGER`, `MOUNT`, `GUIDER`, `AUX` and `SOLVER`. The defaults are the names of the table above and an empty `SOLVER`, which leaves the solver to the automatic choice of `Sequencer.js`, so an old configuration loads unchanged. A value is the device name as the scheduler sees it, ` @ host` included; it must follow the naming convention of its role, contain no control characters (`Imager Agent`, or an additional instance of the agent such as `Imager Agent #2`, each optionally followed by ` @ ...`; for the solver `Astrometry Agent`, `Platesolver Agent` or `ASTAP Agent`, the same way), be shorter than `INDIGO_NAME_SIZE`, and only `SOLVER` may be empty. A request is merged into the current values and rejected with Alert, without applying anything, when a value breaks these rules or when the scheduler runs (`START` until the stop, or a run still in progress); the configuration reader is never refused for running. The agent does not have to be on the bus.

The six switch properties `AGENT_SCHEDULER_<role>_AGENT_LIST` (group "Agents", at most one on, not saved) list the devices on the bus whose name follows the convention of the role, recognised by the definition and deletion of their `INFO`, at most 16 per list, sorted by name; the solver list starts with `AUTOMATIC`. The item of the configured agent is on, `AUTOMATIC` when `SOLVER` is empty, none when the configured agent is not on the bus. Selecting an item is a change of `AGENT_SCHEDULER_AGENTS` that writes the name into the item of the role, with the same rules; a refused selection leaves the selector with Alert and its previous value, and a request that selects no listed item changes nothing. The client callbacks only record the present agents; the handler rebuilds the lists at its next pass and defines a list again when its items change.

After an accepted change the observed state of a replaced agent is forgotten as if it had been deleted (presence, owner, flip, site, safety, data context and its busy bit), the library is loaded again into a new Scripting Agent, and the bus is enumerated again.

**A remote Scripting Agent.** The scripts run on the server of the Scripting Agent, where the agents of that server have no suffix. The scheduler therefore strips the Scripting Agent's own ` @ host` suffix from the configured names with the same suffix before it sends them in the take script (below), and the task and estimate scripts define `SCHEDULER_RESULT` and `SCHEDULER_ESTIMATE` under the local name of the Scripting Agent. Names with another suffix or none are sent unchanged. All names are sent as JSON string literals.

### Ownership of the sequencer

From `START` until the stop, also while the scheduler is idle, in standby or in a postponed start, the scheduler owns the sequencer of the configured Scripting Agent (`SCHEDULER_AGENT_NAME` is the owner name). It sends `indigo_sequencer_take({ name, imager, mount, guider, solver })` through `AGENT_SCRIPTING_RUN_SCRIPT` when the Scripting Agent and `Sequencer.js` are present and `SEQUENCER_OWNER` does not name it with the configured agents (the solver only when one is configured), at most every 5 seconds, and also right before a task or hook script when the tick has not sent it yet; the Scripting Agent runs the two scripts in the order they are sent. Both scripts check that the function exists, so an older `Sequencer.js` simply has no owner. `Sequencer.js` then runs every sequence on the owner's agents, see [Sequencer.md](../../agent_scripting/library/Sequencer.md#agents-of-an-owner).

The scheduler sends `indigo_sequencer_release(name)` when it stops (`GRACEFUL_STOP`, `ABORT`, all tasks finished, stop timeout, failed hooks) and when the driver shuts down, before its client is detached. A stopped scheduler that finds itself named in `SEQUENCER_OWNER`, for example after a restart, releases it, at most every 5 seconds. The take and release scripts end with a `SCHEDULER_RESULT` report of their token, which the Scripting Agent publishes after their effect on `SEQUENCER_OWNER`; the scheduler keeps the takes and releases it sent in order until a report of the same or a later token ends them, matches a change of `OWNER` to the scheduler with the first take still open and a change from the scheduler to empty with the next open release, with the takes before it. When `SEQUENCER_OWNER.OWNER` changes from the scheduler to empty while the Scripting Agent stayed present and no release of its own is open, the sequencer was released by hand (`SEQUENCER_RELEASE`) or by another script: the scheduler says so once and does not take the sequencer again until the next `START`; it keeps using its configured agents for the abort, the busy tracking, the safety, the site and the data, and its stop sends no release. A restart of the Scripting Agent deletes `SEQUENCER_OWNER` first, so it is no release; the library is loaded again and the sequencer taken again. Two Scheduler Agents with the same name that use one Scripting Agent are not supported.

The Planner Agent drives the same sequencer, so `indigo_agent_scheduler()` refuses `INDIGO_DRIVER_INIT` with an error and `INDIGO_FAILED`, attaching nothing, while `indigo_driver_initialized("indigo_agent_planner")` is true in the same process, and the planner refuses to load with the scheduler the same way (`test_agent_scheduler_planner_exclusion.c`); agents in different servers are not detected.

### Implementation

This section describes the code in `indigo_drivers/agent_scheduler/` as it is. The property API, the behaviour and the saved configuration are those of the other sections.

#### Modules

The pure modules contain no `indigo_device`, no client, no property definition, update or message and no private data of the agent; they may use libindigo helpers such as `indigo_safe_malloc()` and `indigo_gmtime()`, and every time is a parameter. Their headers are included by the bus-side files and by the unit tests, which link the driver archive and pull only these objects.

| Pure module | Owns |
|---|---|
| `indigo_agent_scheduler_header.c` | the task header parser and its validation (`scheduler_header`) |
| `indigo_agent_scheduler_sky.c` | the [ephemeris grid](#ephemeris-grid), the per-task constraint tables and the reachability within the altitude limits |
| `indigo_agent_scheduler_plan.c` | the score and the [night plan](#night-plan-preview) of both [strategies](#strategies) |
| `indigo_agent_scheduler_night.c` | the nights at the night limit and the decisions of the [night hooks](#night-hooks) |
| `indigo_agent_scheduler_records.c` | the record store (`scheduler_record`, `scheduler_records`, see [SCHEDULER_DATA_MODEL.md](SCHEDULER_DATA_MODEL.md) section 3): the newest finished records up to the history length, the running run, the active events and the planned records of the last plan, and the texts of the run views built from it (`scheduler_records_text()`, `scheduler_records_plan_text()`, `scheduler_records_timeline_text()`); the two conversions between `time_t` and ISO 8601 UTC (`scheduler_time_to_iso()`, `scheduler_iso_to_time()`), the night date (`scheduler_night_date()`), the row format (`scheduler_record_row()`, `scheduler_record_layout()`, `scheduler_record_parse()`, `scheduler_target_text()` for the TARGET column, and the layout with `PROJECT` and `CHARGE` of the accounting, `scheduler_record_row_mode()`, `scheduler_record_fields()`, `scheduler_record_parse_fields()`, `scheduler_hours_text()`) and the [history log](#history-log) (`scheduler_log_append()`, `scheduler_log_read_newest()`, `scheduler_log_max_ids()`, `scheduler_log_clear()`, `scheduler_log_archive()`). It does file I/O only through the portable `indigo_uni_*` functions |
| `indigo_agent_scheduler_semesters.c` | the semesters of the [project time accounting](#project-time-accounting) (`scheduler_semesters`, `scheduler_semester`, in `START` order): the name rule (`scheduler_semester_name_valid()`), the lookup by name and by serial (`scheduler_semesters_find()`, `scheduler_semesters_by_serial()`), the checks of an add or an edit (`scheduler_semesters_check()`: order, the one open semester, overlap), the changes (`scheduler_semesters_add()`, which ends an open semester before a later one, `scheduler_semesters_edit()`, `scheduler_semesters_delete()`), the current semester cached until the next boundary (`scheduler_semesters_refresh()`, `scheduler_semesters_at()` by binary search, `scheduler_semesters_next()`), the semesters whose balances are due (`scheduler_semesters_due()`), the times and their texts (`scheduler_semester_time_parse()`, `scheduler_semester_span_text()`, `scheduler_semester_left_text()`) and the property name (`scheduler_semester_property_name()`) |
| `indigo_agent_scheduler_projects.c` | the projects (`scheduler_projects`, `scheduler_project`, kept in ID order for a binary search): the ID and title rules (`scheduler_project_id_valid()`, `scheduler_project_title_valid()`), the lookup without regard to case (`scheduler_projects_find()`, `scheduler_projects_resolve()`, which caches the project of a task by a generation), the changes (`scheduler_projects_add()`, `scheduler_projects_delete()`, `scheduler_projects_set_title()`) and the property name (`scheduler_project_property_name()`) |
| `indigo_agent_scheduler_ledger.c` | the allocations, one per project and semester (`scheduler_ledger`, `scheduler_allocation` with `HOURS`, `RUNS` and `ADJUSTED`): `USED` and `REMAINING` (`scheduler_allocation_used()`, `scheduler_allocation_remaining()`), the changes (`scheduler_ledger_set_hours()`, which refuses to clear used hours, `scheduler_ledger_charge()`, `scheduler_ledger_adjust()`, `scheduler_ledger_copy()`, `scheduler_ledger_clear_project()`, `scheduler_ledger_clear_semester()`), the hours in decimal form (`scheduler_hours_parse()`, `scheduler_hours_decimal()`, `scheduler_hours_value()`, `scheduler_hours_signed()`), the saved form `<hours> <runs> <adjusted>` (`scheduler_allocation_encode()`, `scheduler_allocation_decode()`) and the event texts (`scheduler_ledger_allocation_text()`, `scheduler_ledger_adjust_text()`, `scheduler_ledger_balance_text()`) |
| `indigo_agent_scheduler_accounting.c` | the facade over the three: `scheduler_accounting` (the semesters, the projects, the ledger and the switch), the start rule (`scheduler_accounting_check()`, `scheduler_account_flag()`), the plan input of a task (`scheduler_accounting_plan_task()`), the reasons of an unplanned task (`scheduler_accounting_unplanned_text()`) and the rows of `AGENT_SCHEDULER_PROJECTS` (`scheduler_accounting_row()`) |
| `indigo_agent_scheduler_history.c` | `run_result` and its record state, and the `SAFETY` item of `RESTORE_STATE` (`scheduler_safety_text()`, `scheduler_safety_restore()`) |
| `indigo_agent_scheduler_task.c` | the task record `scheduler_task`, `task_state`, `stop_reason`, the predicates, `task_duration()`, the [task state transitions](#task-state-transitions) (`scheduler_task_create()`, `scheduler_task_edit()`, `scheduler_task_select()`, `scheduler_task_start()`, `scheduler_task_finish_run()`, `scheduler_task_finish_stop()`, `scheduler_task_finish_conditions()`, `scheduler_task_tick()`, `scheduler_task_reset()`) the saved `STATUS` (`status_string()`, `apply_status()`, `scheduler_status_id()`) and the task references `#<id>` or a name (`scheduler_reference_id()`, `scheduler_task_matches()`). A transition returns a `scheduler_task_outcome`: the new state, the message that applies and whether the task leaves the list. The message texts, the history entries and the removal stay with the agent |
| `indigo_agent_scheduler_script.c` | the scripting protocol as text: `json_string()`, `host_suffix()` and `scripting_view()` (an agent name as the Scripting Agent knows it), `wrapper_script()` for a task and its estimate, `take_script()`, `release_script()`, `load_script()` (the library from `indigo_sequencer_source`) and `estimate_result()`, which turns the estimate counts into a duration, `UNKNOWN`, unsupported or a script error |
| `indigo_agent_scheduler_observe.c` | `scheduler_observed`, the bus state seen by the client callbacks, and its reducers `scheduler_observe_property()` and `scheduler_observe_delete()`: the sequence transitions and their counters, the result and estimate tokens, the library load and the missing library, `MERIDIAN_FLIP`, `SEQUENCER_OWNER` and the matching of the takes and releases sent, the busy bits of the agents, the present agents per role (at most `MAX_ROLE_AGENTS`, 16), the readings of `AUX_CLOUD` and `AUX_WEATHER` with the worst value since the handler took them (`scheduler_observe_take_conditions()`), whether the Mount Agent has `MOUNT_TRACK_RATE_OFFSET` and its `DEC` item, and the naming rules of the roles (`role_matches()`, `has_control_character()`). The reducers take a non-const `indigo_property *`, because `indigo_get_item()` does |
| `indigo_agent_scheduler_safety.c` | `scheduler_safety_evaluate()`, which reduces the observed `AGENT_AUX_SAFETY` (`scheduler_safety_input`) to safe or unsafe in `scheduler_safety` (`last_unsafe`, `unsafe_now`, `unsafe_missing`, `safety_awaited`, `safety_alerts_seen`), and the timing of the hold, `scheduler_safety_hold_remaining()` and `scheduler_safety_hold_safe()` |
| `indigo_agent_scheduler_conditions.c` | the [sky condition constraints](#sky-condition-constraints): `scheduler_conditions_update()`, which turns the readings of `AUX_CLOUD` and `AUX_WEATHER` observed since the last pass (`scheduler_conditions_input`) into the readings the tasks compare (`scheduler_conditions`, a reading known while valid and up to `CONDITIONS_STALE` after it was last valid), the checks `scheduler_conditions_sky_ok()` (`@transparency`, `@sky`) and `scheduler_conditions_seeing_ok()` (`@seeing` at an airmass) with their reasons, the airmass of a target at a time `scheduler_conditions_airmass()`, the airmass limit of the plan `scheduler_conditions_seeing_airmass()`, and the verdict of a task over the passes, `scheduler_conditions_track` with `scheduler_conditions_track_update()`, `scheduler_conditions_met()` (the hold) and `scheduler_conditions_settled()` |
| `indigo_agent_scheduler_select.c` | the selection over a `scheduler_model` (the tasks, the slots in task ID order, the hook references by `run_kind`, the sky, the weights, the strategy, the run in progress and the sky conditions with `CONDITIONS_HOLD`): `scheduler_hook_kind()`, `scheduler_is_hook()`, `scheduler_estimate_pending()`, `scheduler_select_urgent()`, `scheduler_select_task()`, which fills a `scheduler_selection` with a slot and a `scheduler_selection_reason` and neither plans nor publishes, `scheduler_track_conditions()`, which updates the verdict of the sky conditions of every task and tells when the plan must follow, `scheduler_refresh_waiting()`, which gives the selectable tasks the states and reasons of a selection without selecting, `scheduler_all_tasks_finished()`, `scheduler_task_deferred()` and `scheduler_any_deferred()` (the start rule of the accounting for a task of the model), `scheduler_plan_input()` and the rows and the state of the task list (`scheduler_task_row()`, `scheduler_task_status()`, `scheduler_task_flags()`, `scheduler_tasks_state()`). Its header also defines `MAX_TASKS`, `run_phase`, `run_kind` and `RUN_KIND_COUNT` |
| `indigo_agent_scheduler_phase.c` | the tables of the [run phase and process transitions](#run-phase-and-process-transitions), the checks `scheduler_phase_transition_listed()` and `scheduler_process_transition_listed()`, `scheduler_process_state_of()` and `scheduler_current_state_of()`, the value of `AGENT_SCHEDULER_CURRENT.STATE` |

| Bus-side file | Owns |
|---|---|
| `indigo_agent_scheduler_internal.h` | `scheduler_private_data`, the property macros, `scheduler_due`, the publication mask and the prototypes shared by the bus-side files; they are hidden, so the driver library neither exports nor interposes them |
| `indigo_agent_scheduler.c` | the entry point, the attach with every `indigo_init_*_property()` call, the enumeration of copies, the queuing of requests in `agent_change_property()`, the detach, the client callbacks and `build_model()`, which fills the `scheduler_model` of the selection, and `find_task()` and `task_slot()`, which find the slot of a task named by `#<id>` or by its name |
| `indigo_agent_scheduler_commands.c` | `command_handler()` and every request: tasks and task commands, control, settings, agents and selectors, hooks, history, night, strategy and data; the task store (`create_task()`, which gives the task ID, `remove_task()`, `replace_text()`) and the restore paths of the configuration reader (a task with `STATUS`, `RESTORE_STATE`) |
| `indigo_agent_scheduler_persist.c` | `save_config()` and `schedule_save()`, which saves `SAVE_DELAY` seconds after the last change, `schedule_save_now()`, which saves at the end of the pass, and `write_event()`, the instantaneous events of the accounting; the accounting block of the file comes from `accounting_save()` |
| `indigo_agent_scheduler_accounting_props.c` | the properties of the [project time accounting](#project-time-accounting) (`scheduler_accounting_agent`): the eight fixed ones and the dynamic `AGENT_SCHEDULER_SEMESTER_<name>` and `AGENT_SCHEDULER_PROJECT_<id>` (`accounting_attach()`, `accounting_define()`, `accounting_enumerate()`, `accounting_target()`, `accounting_detach()`), every accounting request (`accounting_request()`), the saved block (`accounting_save()`), the boundary and the balances of a pass (`accounting_step()`), the publication of `AGENT_SCHEDULER_CURRENT_SEMESTER` and `AGENT_SCHEDULER_PROJECTS` (`accounting_publish()`, `accounting_publish_pending()`), and the binding and charge of a run (`accounting_run_started()`, `accounting_run_finished()`) |
| `indigo_agent_scheduler_exec.c` | the pass and the idle decision, the handlers that run it (`tick_handler()`, `pass_handler()` queued by `queue_pass()`, `pass_unless_restoring()`, which holds the passes back during the configuration restore, and `watch_restore()`, which looks for its end), the run phase (`start_task()`, the starting, running and stopping steps, `finish_task()`, `finish_hook()`, `finish_stop()`, `begin_stop()`), the stop of the scheduler (`request_stop()`, `stop_scheduler()`), the estimates, the library load, the ownership of the sequencer, the [observation data](#observation-data) and the track rate offset cleared around every run (`clear_track_rate_offset()`, see [Moving targets](#moving-targets)) |
| `indigo_agent_scheduler_hooks.c` | `hook_slot()`, the hook notices, the night hooks (`refresh_nights()`, `start_night_hook()`, `process_night()`) and the actions of the unsafe hold (`evaluate_safety()`, `enter_hold()`, `process_hold()`) on top of the safety module |
| `indigo_agent_scheduler_publish.c` | the task properties, the night plan (`update_plan()`) and its planned records, `publish_views()`, the only writer of the view texts (the task list, the counters, `CURRENT`, the history, the plan and the timeline), the agent selectors, the VISIBILITY selection (`select_planned()`) and the publication described below |

#### Threads and locks

Everything that reads or writes the model, the tasks, the slots in task ID order, the history, the run phase, the process flags, the plan and the published values, runs on the handler queue of the device: `command_handler()` for every request, `tick_handler()`, which runs a pass and queues itself again after `TICK_INTERVAL` (0.5 s), and `pass_handler()`, a pass queued by `queue_pass()` when it should not wait for the tick. The project table and the semester of the accounting are read and changed only there too. No wait blocks the queue: every timeout and delay is a monotonic deadline that a later pass checks, such as `START_TIMEOUT`, `STOP_TIMEOUT`, the estimate timeout, the library and ownership retries and the save delay.

- `agent_change_property()` only copies the request into a list guarded by `command_mutex` and queues `command_handler()`; the list is released at shutdown by `stop_commands()`. For `CONFIG.LOAD` it also marks the configuration restore under the same mutex, see [Persistence](#persistence). The run phase, which decides whether the marked restore holds the passes back, is read and changed only on the handler.
- `queue_pass()` queues `pass_handler()` under `command_mutex` unless one is queued and has not started yet; every request made before it starts shares that pass, so a burst of requests runs one pass. The flags of the queued pass and of the configuration restore are guarded by `command_mutex`.
- `agent_enumerate_properties()` only defines copies under `property_mutex`, which guards the task texts and the task list; it is never held while calling the bus. A slot's task property is renamed to the ID of the task that takes it: `create_task()` sets the name, the label and the text and marks the slot used under the mutex, `remove_task()` clears the slot and the text under it, and the enumeration and `own_property()` read the slots under it, so a client never gets a slot under the name of a deleted task.
- The client callbacks lock `observed.mutex`, call one reducer of the observation module and unlock; they make no bus call. When the result of the pending duration estimate arrives, the callback also calls `queue_pass()` after unlocking, which only queues a handler, so the result is taken at once and not at the next tick; a repeated result for the same token queues nothing. The reducers stay in the callbacks because the handler would otherwise miss transitions between two passes, such as a short Busy sequence, an Alert shorter than a pass, or a take followed by a release. The handler reads `scheduler_observed` under the same mutex where it needs it, and writes there only the configured agents and the tokens and owner scripts it is about to send.

#### The decision point

`scheduler_pass()` in `indigo_agent_scheduler_exec.c` is the only decision point. `command_handler()` runs it after every request, `tick_handler()` at every tick and `pass_handler()` when an estimate result has arrived or the pass that took one should send the next estimate. None of them runs it while the configuration restore replays the saved changes and the scheduler is stopped with no run going on; the first of them after the end of the restore runs one pass for all of them. While the scheduler is started, or a run goes on, they run it during the restore as at any other time, see [Persistence](#persistence). It runs the steps of `pass_steps[]` in this order:

1. `step_flip`: a changed `MERIDIAN_FLIP` makes the plan dirty; the plan is due when it is dirty or at its regular check;
2. `step_sky`, `step_nights`: the sky grid and the nights are rebuilt every hour and when the site, or for the nights the night limit or an offset, changes;
3. `step_agents`, `step_library`, `step_owner`: the agent selectors from the agents on the bus, the library load and the take or release of the sequencer;
4. `step_estimation`: the validation of the [task defaults](#task-defaults) when it is due, and the duration estimate of the next task without one;
5. `step_accounting` (`accounting_step()`): the current semester is refreshed from the clock, a change of it while the accounting is on is told with a message and makes the plan and the decision due; then, while the accounting is on and no restore replays, every semester whose `END` passed and that is not balanced gets its balances, see [End of a semester and balances](#end-of-a-semester-and-balances); the next boundary is the time of the next check;
6. `step_task_timers`: delays and expiry (`scheduler_task_tick()`), at every idle pass and at the checks while a task runs;
7. `step_conditions`: the readings of the sky conditions and the verdict of every task, see [Sky condition constraints](#sky-condition-constraints);
8. `step_safety`: the safety evaluation, and the start of the unsafe hold;
9. `step_phase`: the starting, running or stopping run, with the abort of a run by `@conditions abort`;
10. `step_idle`: the idle decision, unless a run is in progress or a stop finished in this pass.

The idle decision runs the steps of `idle_steps[]` in this order, and the first that decides ends it: `idle_not_started`, `idle_cancel_automatic_stop`, `idle_stop_requested` (the shutdown hook and the stop), `idle_throttle` (nothing to decide before the next `IDLE_CHECK_INTERVAL` unless something changed), `idle_scripting_missing`, `idle_library_missing`, `idle_hold`, `idle_paused` (while [paused](#pause) only the night end hook starts), `idle_startup_hook`, `idle_all_finished`, `idle_select`, `idle_foreign_sequence`, `idle_night_hooks`, `idle_task` (with the resume hook first in standby) and `idle_hook`.

After the steps the pass computes the plan when it is due (a valid VISIBILITY plan is kept instead), builds the views in `publish_views()`, publishes, and saves the configuration when the save is due. What is due is kept in `scheduler_due`: a decision at the next pass or at `next_check`, the plan at the next pass or at `plan_due`, whether an input of the plan changed and the time of the save. Every computation of the plan goes through `plan_now()`, which clears `plan_dirty` and sets the next regular check; it is called at the end of the pass, by the selection when the tasks wait for their constraints, by the VISIBILITY selection, by the night hooks, and at the end of the unsafe hold.

#### Publishing

A request is answered at once: `command_handler()` publishes Busy for the changed property and its handler Ok or Alert, and the properties it changes before the pass that follows are published where they change. Messages, and updates that carry a message such as `AGENT_SCHEDULER_STATE` with `Scheduler started`, are sent where the event happens, so the message log keeps its order.

The views are built in one place, `publish_views()` at the end of every pass: `AGENT_SCHEDULER_TASKS` from the task table, `AGENT_SCHEDULER_HISTORY`, `AGENT_SCHEDULER_PLAN` and `AGENT_SCHEDULER_TIMELINE` from the record store, `AGENT_SCHEDULER_PROJECTS` and `AGENT_SCHEDULER_CURRENT_SEMESTER` from the accounting and the plan (`accounting_publish()`), together with the counters of `AGENT_SCHEDULER_STATE`, `AGENT_SCHEDULER_CURRENT` and `AGENT_SCHEDULER_TASK_PROGRESS`. No other code writes view text, so a run has the same values in every view of a pass. A view is published only when its text or its state changed. The row of a run that ends therefore arrives after the message of its end, at the end of the same pass.

Inside a pass the updates without a message are collected in a mask, and the values are set in the properties where they change. At the end of the pass each property is published at most once, in this order: the task properties `AGENT_SCHEDULER_TASK_<id>` (delete, define or update), `AGENT_SCHEDULER_TASKS`, the counters of `AGENT_SCHEDULER_STATE`, `AGENT_SCHEDULER_CURRENT`, `AGENT_SCHEDULER_TASK_PROGRESS`, `AGENT_SCHEDULER_HISTORY`, `AGENT_SCHEDULER_PLAN`, `AGENT_SCHEDULER_TIMELINE`, `AGENT_SCHEDULER_PROJECTS` and the agent selectors. Within a pass they may therefore arrive after a message sent during it. `AGENT_SCHEDULER_TASKS` is deleted and defined again only when a task was added or deleted, the run views are only updated, and a selector whose items changed is defined again; a define carries the values of a pending update. An update with a message carries the current values of its property.

#### Task state transitions

`scheduler_task_transitions[]` in `indigo_agent_scheduler_task.c` lists every transition, and every transition function checks with `assert()` that the one it made is listed; a call that changes neither the state nor sends a message nor removes the task needs no row. Hooks run outside this machine: `finish_hook()` changes no task state. `disabled`, `script error`, `unreachable`, `unplanned`, `hook` and the blocks of the accounting are flags of the task list (its `FLAGS` column), not states. The removal column gives the stored task first, then the one-off urgent task; a removed one-off urgent task is counted in `URGENT_DONE` (done) or `URGENT_FAILED` (failed).

| Event | From | To | Message | Removal |
|---|---|---|---|---|
| `CREATE`: upload, urgent submission, restore without `STATUS` | new record | QUEUED | — | kept / kept |
| `RESTORE`: restore with `STATUS` (RUNNING saved as RETRY, WAITING as QUEUED, the delay cleared) | any | QUEUED, RETRY, REPEAT, DONE, FAILED, EXPIRED or ABORTED | — | kept / kept |
| `SELECT`: constraints fail at a selection, or at the refresh of each plan check (`scheduler_refresh_waiting()`, which selects nothing) | QUEUED | WAITING | — | kept / kept |
| `SELECT`: constraints hold at a selection, or at the refresh of each plan check; also a task the [project time accounting](#project-time-accounting) defers | WAITING | QUEUED | — | kept / kept |
| `EDIT`: new text, the counters kept; an edit made while the task ran and applied after its `ABORT_TASK` leaves it ABORTED | WAITING, ABORTED | QUEUED | — | kept / kept |
| `START`: started as an ordinary task | QUEUED, WAITING | RUNNING | — | kept / kept |
| `REFUSED`: the wrapper refused the start, another sequence was running | RUNNING | QUEUED | — | kept / kept |
| `SUCCESS`, no runs left | RUNNING | DONE | `Task '<name>' completed` | kept / done |
| `SUCCESS`, runs left | RUNNING | REPEAT | `Task '<name>' completed run <n> of <m>` | kept / done |
| `FAILURE`, also after the start through `STOP_FAILURE`, retries left | RUNNING | RETRY | `Task '<name>' failed: <reason>, it will be retried` | kept / failed |
| `FAILURE`, no retries left | RUNNING | FAILED | `Task '<name>' failed: <reason>` | kept / failed |
| `PREEMPT`, `@preempted retry` | RUNNING | RETRY | `Task '<name>' preempted by an urgent task, it will be retried` | kept / removed |
| `PREEMPT`, `@preempted fail` | RUNNING | FAILED | `Task '<name>' preempted by an urgent task and failed` | kept / removed |
| `CONDITIONS`: `@conditions abort`, `@preempted retry` | RUNNING | RETRY | `Task '<name>' aborted by the sky conditions, it will be retried` | kept / kept |
| `CONDITIONS`: `@conditions abort`, `@preempted fail` | RUNNING | FAILED | `Task '<name>' aborted by the sky conditions and failed` | kept / failed |
| `ABORT` | RUNNING | RETRY | `Task '<name>' aborted` | kept / removed |
| `ABORT_TASK`: the counters and the delay kept | RUNNING | ABORTED | `Task '<name>' aborted, it runs again after a reset or an edit` | kept / kept |
| `UNSAFE`, `@preempted retry` | RUNNING | RETRY | `Task '<name>' aborted by unsafe conditions, it will be retried` | kept / kept |
| `UNSAFE`, `@preempted fail` | RUNNING | FAILED | `Task '<name>' aborted by unsafe conditions and failed` | kept / failed |
| `DELETE` of the running task | RUNNING | (removed) | `Task '<name>' aborted and deleted` | removed / removed |
| `DELAY_PASSED`, with a new urgent order | RETRY, REPEAT | QUEUED | — | kept / kept |
| `EXPIRE`: the absolute window ended | QUEUED, WAITING, RETRY, REPEAT | EXPIRED | `Task '<name>' expired` | kept / failed |
| `AGENT_SCHEDULER_RESET_TASK`, `RESET_ALL`: counters cleared, a script error estimated again | any but RUNNING | QUEUED | — | kept / kept |

A retry delay (`@retry after`) follows a failure, a preemption and `CONDITIONS`, a repeat delay (`@repeat every`) a success with runs left; `ABORT`, `ABORT_TASK` and `UNSAFE` set no delay, and only a failure uses a retry. ABORTED is no outcome of the task: it is not counted in `DONE` or `FAILED` and does not turn the task list Alert, but like DONE, FAILED and EXPIRED (`is_terminal_state()`) it is never selected, planned or expired, and it counts as finished for the automatic stop, until a reset or an edit makes it QUEUED.

#### Run phase and process transitions

`indigo_agent_scheduler_phase.c` holds both tables. The executor checks every change of the run phase and of the stop reason of a STOPPING run (`set_phase()`, `set_stop_reason()`, `begin_stop()`), and every change of the process state, with `assert()` against them; a change that changes nothing needs no row.

**Run phase** of a task or hook run (`run_phase`), with the stop reason (`stop_reason`) of the STOPPING phase:

| From | To | Trigger |
|---|---|---|
| IDLE | STARTING | a task or hook is started |
| IDLE | STOPPING `PREEMPT` or `UNSAFE`, no current task | an eligible urgent task while a sequence started by hand runs; the hold begins while one runs |
| STARTING | RUNNING | the `ok` result |
| STARTING | IDLE | the `busy` result; the `error` result before a start; the deadline without a start |
| STARTING | STOPPING `FAILURE` | the `error` result after the start; the deadline after a Busy transition |
| STARTING, RUNNING | STOPPING `ABORT`, `ABORT_TASK`, `DELETE` or `UNSAFE` | `ABORT`; `ABORT_TASK` of a running task; the delete of the running task; the hold (not for the `SHUTDOWN`, `NIGHT_END` and `UNSAFE` hooks) |
| RUNNING | IDLE | the sequence ended, Ok as a success and Alert as a failure; the Scripting Agent or the library is gone |
| RUNNING | STOPPING `PREEMPT` | an eligible urgent task preempts a task that is not urgent |
| STOPPING `PREEMPT` | STOPPING `ABORT` or `UNSAFE` | `ABORT`; the hold |
| STOPPING `ABORT_TASK` | STOPPING `ABORT` | `ABORT`; the hold does not change this stop |
| STOPPING, any reason | STOPPING `DELETE` | the delete of the running task |
| STOPPING, any reason | IDLE | the sequence and the agents are idle; the `busy` result of a run that was starting, which ends the stop without a run; the deadline, after which the scheduler stops with Alert |

**Process state** (`scheduler_process_state`), derived by `scheduler_process_state_of()` from whether the scheduler is started, a stop is requested, the stop is automatic, and the hold: STOPPED when not started, otherwise STOP_REQUESTED or AUTOMATIC_STOP while a stop is requested, otherwise HOLD_START or HOLD_RUN during the hold, otherwise RUNNING.

| From | To | Trigger |
|---|---|---|
| STOPPED | RUNNING | `START`, safe for `SAFE_DELAY` |
| STOPPED | HOLD_START | `START` otherwise, the start waits for safe conditions |
| RUNNING | HOLD_RUN | unsafe at a pass |
| HOLD_START, HOLD_RUN | RUNNING | safe for `SAFE_DELAY` at a decision |
| RUNNING, HOLD_START, HOLD_RUN, AUTOMATIC_STOP | STOP_REQUESTED | `GRACEFUL_STOP`, `ABORT`, a failed `NIGHT_START`, `RESUME`, `SAFE` or `UNSAFE` hook |
| RUNNING | AUTOMATIC_STOP | all tasks finished |
| AUTOMATIC_STOP | RUNNING, HOLD_RUN | a task becomes runnable before the shutdown hook ran, also after the hold began |
| STOP_REQUESTED, AUTOMATIC_STOP | RUNNING, HOLD_START, HOLD_RUN | `START` before the stop completed, for example while the shutdown hook runs |
| any started state | STOPPED | the shutdown hook finished or none can run; a failed `STARTUP` hook; the stop timeout |

**Scheduler state** (`scheduler_current_state`), the value of `AGENT_SCHEDULER_CURRENT.STATE` for clients, is derived by `scheduler_current_state_of()` from the process state, the pause, the run phase and `run_kind` of the run in progress, whether the Scripting Agent and `Sequencer.js` are present, and the standby flag; there is no state machine of its own. The first that applies: IDLE when the process is STOPPED; STOPPING when the run phase is STOPPING or the process is STOP_REQUESTED or AUTOMATIC_STOP (a stop that waits for the running task or runs the shutdown hook); PAUSED while [paused](#pause); STARTING in the STARTING phase, and in the IDLE phase while the Scripting Agent or `Sequencer.js` is missing; RUNNING or HOOK in the RUNNING phase, by `run_kind`; UNSAFE_HOLD in HOLD_START or HOLD_RUN; STANDBY in standby; WAITING otherwise. `update_current()` publishes it at the end of every pass with `CURRENT` and `REASON`, only when one of the three changed; every input changes only in a request or a pass, and every request ends with a pass.

## Task format

A task is a JavaScript text. It starts with a header of `// @key value` comment lines, followed by the body. Because the header consists only of comments, the whole task is valid JavaScript, and existing sequence editors can open it.

```js
// @task       M31 LRGB
// @priority   normal 50
// @target     00:42:44.3 +41:16:09
// @altitude   > 30
// @airmass    < 2.0
// @moon       > 40 width 7
// @twilight   astronomical
// @window     2026-11-12 20:00 .. 2026-11-13 04:00
// @repeat     1
// @retry      2 after 15
// @preempted  retry

var sequence = new Sequence(scheduler_task.name);
sequence.precise_goto(5, scheduler_task.ra, scheduler_task.dec);
sequence.start_guiding();
sequence.select_filter("L");
sequence.capture_batch(20, 300);
sequence.stop_guiding();
sequence.start();
```

An urgent task has the same form:

```js
// @task       SN 2026abc
// @priority   urgent
// @target     13:29:52.7 +47:11:43
// @altitude   > 20
// @duration   30

var sequence = new Sequence(scheduler_task.name);
sequence.precise_goto(5, scheduler_task.ra, scheduler_task.dec);
sequence.select_filter("L");
sequence.capture_batch(10, 60);
sequence.start();
```

### The `scheduler_task` object

The wrapper script that runs a task (see [Running a task](#running-a-task)) defines a `scheduler_task` object from the validated header before it evaluates the task text:

```js
var scheduler_task = { name: "M31 LRGB", ra: 0.712306, dec: 41.269167, run: 1, token: 17 };
```

- `ra` is in hours and `dec` in degrees, both J2000. They are defined only when `@target` or `@orbit` is present. For `@orbit` the scheduler computes them from the orbit when the run or the estimate starts: the astrometric J2000 position seen from the site (topocentric), or from the centre of the Earth while the site is unknown.
- `ra_rate` and `dec_rate` are the rates of `@motion` as the header writes them: `ra_rate` is the on-sky rate dRA·cos(dec), `dec_rate` the declination rate. `rate_unit` is their unit as `set_object_motion()` names it: `"s"` for `arcsec/s`, `"min"` for `arcsec/min` and `"h"` for `arcsec/h`. The three are defined only when `@motion` or `@orbit` is present and are meant for `set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit)`, see [Moving targets](#moving-targets). `// @motion -12.4 3.1 arcsec/min` gives `ra_rate: -12.4, dec_rate: 3.1, rate_unit: "min"`. For `@orbit` the scheduler computes the rates at the start of the run or estimate together with `ra` and `dec`, in arcsec/h (`rate_unit: "h"`), each clamped to 3600 arcsec/s.
- `run` is the number of the run, starting at 1.
- `token` identifies this run or estimate in the results the wrapper reports.
- `estimate` is defined only while the agent estimates the task duration, see [Task duration](#task-duration).

String values are JSON-encoded, so that quotes or backslashes in a task name cannot break or alter the script. The body uses these values, so the name and the coordinates are written only once, in the header. Naming the sequence after the task also shows in clients which task the running sequence belongs to; the scheduler itself does not read the sequence name. A task run by hand outside the scheduler must define `scheduler_task` itself or use literal values.

### Lexical rules

- The text is UTF-8. A leading byte-order mark is ignored, and CRLF line endings are accepted.
- A **header line** is `//`, optional spaces or tabs, `@`, a key, then at least one space or tab and the value. Trailing whitespace is ignored. A header line is at most 255 bytes long; trailing whitespace and the CR of a CRLF line ending count.
- An **empty comment line** (`//` with only whitespace after it) is allowed inside the header.
- The header starts at the first line and ends at the first line that is neither a header line nor an empty comment line. A blank line ends the header.
- `// @key` lines after the end of the header belong to the body and are ignored by the scheduler.
- Keys and keywords are case-insensitive. Every key except `@task` is optional, and each key appears at most once.
- Comparison operators are mandatory where shown: `>` or `>=` for a minimum and `<` or `<=` for a maximum. The two forms mean the same.

### Header keys

| Key | Syntax | Meaning | Default |
|---|---|---|---|
| `@task` | `name` | Display name, 1–40 bytes, no control characters and no `\|`, not starting with `#` (`#<n>` names a task ID), unique among stored and urgent tasks, compared case-insensitively | required |
| `@priority` | `urgent` \| `high` \| `normal` \| `low` [`level`] \| `hook` | Priority class and level 0–100 within the class. The level is ignored for `urgent`. `hook` takes no level; it marks a hook-only task that is never selected as an ordinary task, and rejects `@repeat`, `@retry`, `@window`, `@altitude`, `@airmass`, `@ha`, `@moon`, `@illumination`, `@twilight`, `@preempted`, `@transparency`, `@sky`, `@seeing`, `@conditions` and `@defaults`; it accepts `@enabled`, and `@enabled no` disables the hook task | `normal 50` |
| `@target` | `ra dec` | J2000 coordinates. RA in hours (`hh:mm:ss.s` or decimal) and Dec in degrees (`±dd:mm:ss` or decimal). Exclusive with `@orbit` | none |
| `@orbit` | MPC line \| `q AU e ecc i deg node deg peri deg T date [epoch date]` \| `a AU e ecc i deg node deg peri deg M deg epoch date` | Heliocentric J2000 orbital elements of a comet or an asteroid: one line of `MPCORB.DAT` or `CometEls.txt` of the Minor Planet Center pasted as is, or the elements by keyword, case-insensitive, the value starting with `q` or `a` and the other pairs following in any order, each once: perihelion distance `q`, or semi-major axis `a` with mean anomaly `M` at `epoch`, eccentricity `e`, inclination `i`, longitude of the ascending node `node`, argument of perihelion `peri`, perihelion time `T`; a date is `YYYY-MM-DD.ddd` in TT or a Julian date. The scheduler computes the target position from it, so it acts as a `@target` that moves, see [Moving targets](#moving-targets). Exclusive with `@target` and `@motion` | none |
| `@motion` | `ra_rate dec_rate unit` | Motion of a moving target (comet, asteroid) as ephemerides list it: `ra_rate` is the on-sky rate dRA·cos(dec), `dec_rate` the declination rate, decimal numbers with an optional sign; `unit` is `arcsec/s`, `arcsec/min` or `arcsec/h`; each rate at most 3600 arcsec/s. Requires `@target`, exclusive with `@orbit`. The body applies it, see [Moving targets](#moving-targets) | none |
| `@altitude` | `> degrees` | Minimum target altitude, 0–90 | off |
| `@airmass` | `< value` | Maximum target airmass, 1–100 | off |
| `@ha` | `from .. to` | Allowed hour-angle range in hours, −12 to +12. `from` greater than `to` wraps across 12h | off |
| `@moon` | `> degrees` [`width days`] | Minimum moon separation, 0–180, with a width of 0.5–30 days, see [Lorentzian moon avoidance](#lorentzian-moon-avoidance); ignored while the moon is below the horizon | off |
| `@illumination` | `< percent` | Maximum moon illumination, 0–100; ignored while the moon is below the horizon | off |
| `@twilight` | `none` \| `civil` \| `nautical` \| `astronomical` | No limit, or the Sun must be below −6°, −12° or −18° | `astronomical` with `@target`, otherwise `none` |
| `@window` | `[start] .. [end]` | UTC time window, see below | open |
| `@duration` | `minutes` | Expected run time, 1–1440; all constraints must hold for this whole interval before the task starts | estimated, see [Task duration](#task-duration) |
| `@repeat` | `count` [`every minutes`] | Number of successful runs, 1–10000, with an optional pause of 0–100000 minutes between them | `1` |
| `@retry` | `count` [`after minutes`] | Number of reruns after a failure, 0–100, with an optional delay of 0–100000 minutes | `0` |
| `@preempted` | `retry` \| `fail` | What happens to the task when an urgent task preempts it or the [unsafe hold](#unsafe-hold) aborts it | `retry` |
| `@enabled` | `yes` \| `no` | A disabled task is kept but never selected | `yes` |
| `@defaults` | `yes` \| `no` | Whether a run starts from the [task defaults](#task-defaults). Hooks and the task named as the task defaults never do: a task with `@priority hook` rejects the key, and in any other task named in `AGENT_SCHEDULER_HOOKS` it has no effect | `yes` |
| `@folder` | `name` \| `none` | The subfolder under the data base folder where the frames of the task are saved, 1-40 bytes: `name` forces it, also when `FOLDER` of `AGENT_SCHEDULER_DATA` is off, and lets several tasks share it; with `PROJECT` on and `@project` set it is below the project folder, `<project>/<name>`; `none` disables the folder of the task, also the project folder, which leaves `SUBDIR` of the Imager Agent untouched, see [Observation data](#observation-data) | by `FOLDER` |
| `@observer` | text | Observer name, written as the FITS header `OBSERVER` of the frames of the task when `FITS` of `AGENT_SCHEDULER_DATA` is on, 1-56 characters without control characters, a quote counts as two (it is doubled in the FITS value), see [Observation data](#observation-data) | no header |
| `@pi` | text | Principal investigator, written as the FITS header `PI_NAME` under the same rules as `@observer` | no header |
| `@project` | text | Project or proposal identifier, written as the FITS header `PROPID` under the same rules as `@observer`; with `PROJECT` of `AGENT_SCHEDULER_DATA` on it also names the project folder of the task, see [Observation data](#observation-data) | no header, no project folder |
| `@transparency` | `photometric` \| `clear` \| `cirrus` \| `any` | Worst measured transparency the task accepts, see [Sky condition constraints](#sky-condition-constraints) | `clear` |
| `@sky` | `> mag` | Minimum measured sky brightness in mag/arcsec², 0–25 | off |
| `@seeing` | `< arcsec` | Maximum seeing FWHM in arcseconds, 0–5, scaled to the airmass of the target when the task has `@target` | off |
| `@conditions` | `continue` \| `abort` | What happens when a measured constraint fails during a run | `continue` |


The constraints `@altitude`, `@airmass`, `@ha`, `@moon` and `@illumination` require `@target`. A header that uses them without `@target` is invalid. `@orbit` counts as `@target` everywhere in this document: for these constraints, the default `@twilight`, the altitude limits, the score and the plans, with the position of the moving target at each time. `@motion` requires `@target` too (`@motion requires @target`). A task with `@target` also requires the target above the horizon, with or without `@altitude`, and within the global `MIN_ALTITUDE` and `MAX_ALTITUDE` of `AGENT_SCHEDULER_SETTINGS` (reasons `target below the altitude limit` and `target above the altitude limit`).

`@window` takes two endpoints, and either may be empty:

- `YYYY-MM-DD HH:MM` is an absolute UTC time.
- `HH:MM` alone is a nightly window that repeats every day. If `end` is earlier than `start`, the window crosses midnight.
- Both endpoints must use the same form.
- A nightly window and an open end never expire. An absolute end expires the task.

### Lorentzian moon avoidance

Without `width`, `@moon > D` requires a separation of at least D degrees.

With `width W`, the required separation depends on the moon age A in days, from 0 at new moon to 29.53:

```
limit = D / (1 + ((A − 14.77) / W)²)
```

The full limit D applies at full moon and falls off towards new moon. W is the half-width in days: W days before or after full moon, the limit is D / 2.

A fixed separation is too strict near new moon, when a thin crescent hardly brightens the sky, and too lax near full moon. The Lorentzian limit follows the brightness of the moon. A small W suits narrowband filters, which tolerate moonlight; a large W keeps the limit high for most of the month, which suits broadband imaging.

Example for `@moon > 40 width 7`:

| Moon | Days from full moon | Required separation |
|---|---|---|
| Full | 0 | 40° |
| Gibbous | 3 | 34° |
| First or last quarter | 7 | 20° |
| Crescent | 11 | 12° |
| New | 14.8 | 7° |

With or without `width`, the separation limit is ignored while the moon is below the horizon, because it does not brighten the sky then.

### Validation

Task text comes from clients and is untrusted input. Only the header is validated; the body is arbitrary JavaScript with the same trust level as `AGENT_SCRIPTING_RUN_SCRIPT`.

The agent validates the header on every upload and edit:

- `@task` is required and must be unique.
- Unknown keys, repeated keys, malformed values and out-of-range values are errors.
- The body must not be empty.
- `@orbit` with elements that do not describe an orbit (an eccentricity below 0 or of 100 or more, a perihelion distance or semi-major axis not above 0, an inclination outside 0–180°, an elliptic `a` with an eccentricity of 1 or more) is rejected with the same message as a malformed value: `line <n>: @orbit: expected an MPC one-line orbit (MPCORB.DAT or CometEls.txt) or 'q AU e ecc i deg node deg peri deg T date [epoch date]' or 'a AU e ecc i deg node deg peri deg M deg epoch date' with dates YYYY-MM-DD.ddd TT or JD`. A header with `@orbit` and `@target` is rejected with `@orbit and @target are exclusive`, one with `@orbit` and `@motion` with `@orbit and @motion are exclusive: the scheduler computes the motion from the orbit`.
- The task text is limited to 16 KiB.
- At most 1024 tasks are stored, counting hook tasks and pending urgent tasks, see [Task limit](#task-limit).

An invalid task is rejected. The property goes to the Alert state and the message names the line and the problem, for example `line 4: @altitude: expected '> degrees'`. The stored task list is not changed.

After an upload or an edit, the agent runs the body once to estimate its duration, see [Task duration](#task-duration). The estimate runs after the property change is answered, because it needs the Scripting Agent. A body that throws an error during the estimate, including a syntax error, gets the flag `script error`: the message names the error, the task list shows the flag and is Alert, and the task is not scheduled until it is edited or reset. The task's own property `AGENT_SCHEDULER_TASK_<id>` is Busy while the estimate is pending and then shows its outcome: Alert with the message for a script error, Ok otherwise, including an estimate that gives no duration or times out. An edit of a running task keeps the property Busy until it is applied and estimated. A script error during a run counts as a task failure. A body can tell the two apart through `scheduler_task.estimate`.

Uploading therefore executes the body up to its `start()` call. This is consistent with the trust level above: anyone who can upload a task can also run a script.

### Task duration

The scheduler needs the duration of a run to check the constraints before a start and to build the night plan. The effective duration is the first of these that is available:

1. `@duration` from the header, when the user sets it;
2. the **measured** duration of the last successful run of the same task text;
3. the **estimated** duration computed from the sequence;
4. 60 minutes, while no estimate is available.

Elsewhere in this document, `@duration` means this effective duration. The `DURATION` column of the task in `AGENT_SCHEDULER_TASKS` shows the duration and its source: `set`, `measured`, `estimated` or `default`.

The duration is a planning value, not a limit. The scheduler never stops a run because it exceeds its duration. A task keeps within its limits through its header constraints and a sequence sized to fit them. Checkpoint steps in the body (`break_at()`, `break_at_ha()`, `break_if_…()`, `resume_point()`) and waits (`wait_until…()`) are not recommended: a run that ends at an unpredictable point makes the estimated and measured durations wrong, and a wait cannot be estimated and leaves the choice of time to the task instead of the scheduler. A limit enforced by the agent is the planned `@timeout` key, see [Implementation phases](#implementation-phases).

**Estimate in `Sequencer.js`.** The sequencer gets one addition, `Sequence.prototype.estimate()`. While a sequence is built, the builder methods add to counters on the `Sequence` object, as `capture_batch()` and `capture_stream()` already add to the total exposure. `estimate()` returns these counters:

| Field | Meaning |
|---|---|
| `exposure` | Total exposure time in seconds of all `capture_batch()` and `capture_stream()` steps |
| `frames` | Number of frames these steps capture |
| `operations` | Number of the other steps that move or start equipment: `unpark()`, `dome_unpark()`, `start_guiding()` and `start_guiding_exposure()` |
| `slow` | Number of the slow steps per type, an object with the keys `FOCUS` (`focus()`, `focus_ignore_failure()`), `PRECISE_GOTO` (`precise_goto()`), `SLEW` (`slew()`), `SYNC_CENTER` (`sync_center()`), `PARK` (`park()`), `HOME` (`home()`), `DOME_SLEW` (`dome_slew()`), `DOME_PARK` (`dome_park()`), `DOME_OPEN` (`dome_open()`), `DOME_CLOSE` (`dome_close()`), `CALIBRATE_GUIDING` (`calibrate_guiding()`), `COOLER` (`enable_cooler()`), `FILTER_CHANGE` (`select_filter()`) and `ROTATOR_GOTO` (`set_rotator_angle()`); a slow step is not counted in `operations` |
| `waits` | Sum of fixed `wait()` delays in seconds |
| `unknown` | `true` when the sequence contains a step whose duration cannot be known in advance: `wait_until()`, `wait_until_solar_altitude_below()` or `wait_until_target_altitude_above()` |

Steps inside `repeat()` are counted once per iteration, because `repeat()` runs its block for every iteration. The method only reports counts and reads no scheduler property. Converting them to a duration with the agent's overhead settings and operation durations remains the scheduler's job. Every builder method that is added later must update the counters it affects, and the sequencer documentation and tests cover `estimate()` like any other part of the `Sequence` API.

**Estimation.** The agent estimates a task when it is uploaded, edited, reset after a script error or loaded from the configuration. Estimates run one at a time, also while another task runs, because they never start a sequence. A pass is queued as soon as the result of an estimate arrives, and the pass that takes it queues the next one, which sends the next estimate; neither waits for the tick. The agent loads `Sequencer.js` for them even when the scheduler is stopped. A task is not selected while its estimate is pending, so that script errors are found before the first run and the constraints are checked against the right duration. While any selectable task waits for its estimate, no other ordinary task starts either, because the waiting task may have the higher priority; only an eligible urgent task starts. The estimate timeout bounds this wait.

1. The agent sends the body to the Scripting Agent in estimation mode, inside the wrapper script described in [Running a task](#running-a-task). In this mode, the wrapper temporarily replaces `Sequence.prototype.start()` with a function that calls `this.estimate()` and publishes the result instead of starting the sequence, and restores `start()` afterwards. The estimate is made without the [task defaults](#task-defaults): the steps they allow take no estimated time.
2. The result is published in the `SCHEDULER_ESTIMATE` property of the Scripting Agent. Its items are `TOKEN`, `SUPPORTED`, `EXPOSURE`, `FRAMES`, `OPERATIONS`, `WAITS`, `UNKNOWN` and one item per slow step type with the count of `estimate().slow`, named like the keys of `slow` and the items of `AGENT_SCHEDULER_OPERATION_DURATIONS`: `FOCUS`, `PRECISE_GOTO`, `SLEW`, `SYNC_CENTER`, `PARK`, `HOME`, `DOME_SLEW`, `DOME_PARK`, `DOME_OPEN`, `DOME_CLOSE`, `CALIBRATE_GUIDING`, `COOLER`, `FILTER_CHANGE` and `ROTATOR_GOTO`. `SUPPORTED` is 0 when the loaded `Sequencer.js` has no `estimate()`, and the other counts are then 0. An older `Sequencer.js` whose `estimate()` has no `slow` gives 0 for every slow step item; it counts its slow steps in `operations`, so each of them gets `OPERATION_OVERHEAD`. An error in the body is reported in `SCHEDULER_RESULT` instead.
3. The agent matches the token and computes the duration:

   ```
   duration = exposure + frames * FRAME_OVERHEAD + sum(count_i * duration_i) + operations * OPERATION_OVERHEAD + waits
   ```

   `FRAME_OVERHEAD` covers download, saving, dithering and settling of one frame. `count_i` is the count of a slow step type and `duration_i` its approximate average duration in `AGENT_SCHEDULER_OPERATION_DURATIONS`. `OPERATION_OVERHEAD` is a typical time for one of the other equipment steps. Both overheads are items of `AGENT_SCHEDULER_OPERATION_DURATIONS` as well. The agent keeps the computed duration, so a change of `FRAME_OVERHEAD`, `OPERATION_OVERHEAD` or an operation duration does not recompute existing estimates; it applies to the estimates made after it, for example after an upload or an edit.

An estimation can run while another sequence is executing, because nothing is started.

**When no estimate is possible.** A task is marked unknown when:

- `estimate()` reports `unknown`;
- the loaded `Sequencer.js` is an older version without `estimate()`, for example one loaded by a client.

Its upload succeeds with a warning that recommends an explicit `@duration`. The agent uses the measured duration once a run has succeeded, and the 60-minute default until then.

**Measurement.** After every successful run, the agent records the actual time from start to end, without the time the run was paused by `AGENT_PAUSE_PROCESS`, as the measured duration. Meridian flips, autofocus retries and slow downloads are not in the model, but they are part of the measured duration, so the scheduler learns the real duration after the first run. An edit of the task text discards the measured duration. Failed and preempted runs do not change it.

**Body requirement.** For estimation, the body runs up to its `start()` call, on every upload and edit. It must only build the sequence before `start()`: it must not change properties, set timers or send messages directly. Everything that acts on devices belongs in sequence steps. The agent cannot enforce this rule.

## Task states

| State | Meaning |
|---|---|
| QUEUED | Ready for selection |
| WAITING | Its constraints do not hold for the whole `@duration` now; the agent computes when they will. The `REASON` column of its row says why, see [Waiting reasons](#waiting-reasons) |
| RUNNING | The task's sequence is executing |
| RETRY | Failed, preempted or aborted by the unsafe hold; returns to QUEUED after the retry delay, at once after an abort by the unsafe hold |
| REPEAT | Completed a run with more runs to go; returns to QUEUED after the repeat interval |
| DONE | All runs completed |
| FAILED | Failed with no retries left, or preempted or aborted by the unsafe hold with `@preempted fail` |
| EXPIRED | The end of its `@window` passed before it completed |
| ABORTED | Aborted by `ABORT_TASK`, see [Scheduler control](#scheduler-control); never selected until `AGENT_SCHEDULER_RESET_TASK` or an edit makes it QUEUED |

The `STATE` column of the task list shows these states, except for a task the state machine has QUEUED or WAITING: `scheduler_task_status()` shows it as the first that applies of `DISABLED`, `ERROR` (script error), `UNREACHABLE`, `HOOK`, `DEFERRED` (the [project time accounting](#project-time-accounting) keeps it from starting), `PLANNED` (it has a next run in the latest [night plan](#night-plan-preview), the `NEXT` column), `UNPLANNED` (the latest plan has no run of it) and `QUEUED` (no plan has taken it yet), so WAITING is never shown. The status is derived for the list only: the state machine, the selection and the saved status keep QUEUED and WAITING. The conditions that are not states are in the `FLAGS` column, separated by commas: `disabled` (`@enabled no`, see [Enabling and disabling](#enabling-and-disabling)), `script error` (see [Task duration](#task-duration)), `unreachable` (see `MAX_ALTITUDE` in [Agent properties](#agent-properties)), `hook` (see [Hooks](#hooks); also the task named as the [task defaults](#task-defaults)), `unplanned`, one flag of the [project time accounting](#start-rule) for a task it keeps from starting (`no project`, `unknown project`, `no semester`, `no hours`, `hours exhausted` or `semester ends`, which replaces `unplanned`; a RETRY or REPEAT task keeps its state and has the flag too) and `no defaults` (`@defaults no`, see [Task defaults](#task-defaults)). An enabled task without a script error that is reachable, not running, not finished and not a hook is `unplanned` when the latest [night plan](#night-plan-preview) has no run of it; the `REASON` column says why. The flags do not change the state machine or the selection.

### Waiting reasons

The selection finds why a task is WAITING and the `REASON` column of its row shows it while the task is WAITING (`PLANNED` or `QUEUED` in the list); an `unplanned`, `unreachable` or deferred task shows its own reason instead (unreachable first, then the reason of the [accounting](#project-time-accounting), then unplanned), a disabled task, a task with a script error and a hook show `-`, the running task shows `paused` while the scheduler is paused, and every other row shows `-`. The reason is the first check that fails for the interval from now to now + `@duration`:

- a window: `window not open yet`, `window ends before the task can finish`, `outside of the nightly window`, `nightly window ends before the task can finish`;
- the site and the sky grid: `site coordinates unknown`, `beyond the forecast`;
- the sky constraints: `sun above -6°`, `sun above -12°`, `sun above -18°`, `target below the horizon`, `target below the altitude limit`, `target above the altitude limit`, `airmass too high`, `hour angle out of range`, `too close to the moon`, `moon too bright`;
- the measured sky conditions, checked at now only: `transparency: <level>, task requires <level>`, `transparency: no data, assumed clear`, `sky <mag> below <limit> mag/arcsec2`, `seeing <arcsec>" above <limit>"`, `conditions hold <n> min`, see [Sky condition constraints](#sky-condition-constraints).

A sky constraint that fails already on the first point of the interval is shown as it is. One that holds now and fails only later in the interval gets ` before the end of the run`, for example `target below the horizon before the end of the run` for a target that sets during the run, or `sun above -12° before the end of the run` for a run that would reach the dawn. A task that has no later run in the night plan either, such as a run reaching the dawn when the plan ends at sunrise, is `unplanned` and shows the reason of the plan instead.

The reason, like the WAITING and QUEUED states, is the one found at the last selection or plan. Selections run every `IDLE_CHECK_INTERVAL` seconds while the scheduler runs nothing, and not while a task or hook runs; every new plan, and every regular plan check that keeps a valid VISIBILITY plan, evaluates the selectable tasks again with `scheduler_refresh_waiting()`, also while a task runs or the scheduler is stopped. The refresh gives the same states and reasons as a selection at that time, but selects and starts nothing. A selection or refresh that changes a state or a reason republishes the task list. An edit, `AGENT_SCHEDULER_RESET_TASK` or `RESET_ALL` clears the reason; an edited WAITING task is QUEUED while its duration is estimated, and a task restored from the configuration starts QUEUED without one.

```
             upload / RESET
                   |
                   v
   +-------> QUEUED <------> WAITING
   |            |               |
   |            +------+--------+
   |                   | selected
   |                   v
   |               RUNNING ---- success, runs left ----> REPEAT --+
   |                |  |  \                                       |
   |                |  |   +-- success, no runs left --> DONE     |
   |                |  |                                          |
   |                |  +-- failure, retries left --> RETRY ----+  |
   |                |  +-- preempted, @preempted retry --> RETRY  |
   |                |                                          |  |
   |                +-- failure, no retries left --> FAILED    |  |
   |                +-- preempted, @preempted fail --> FAILED  |  |
   |                +-- ABORT_TASK --> ABORTED                 |  |
   |                                                           |  |
   +---------------- delay elapsed ----------------------------+--+

   QUEUED, WAITING, RETRY, REPEAT -- window end passed --> EXPIRED
   any state -- edit to @enabled no --> as after any edit (WAITING and ABORTED become QUEUED), flag disabled -- edit to @enabled yes --> the flag cleared
   any state but RUNNING -- RESET --> QUEUED, counters cleared
   ABORTED -- edit / RESET --> QUEUED, an edit keeps the counters, RESET clears them (an edit made while the task ran, applied after its ABORT_TASK, keeps it ABORTED)
   RUNNING -- unsafe hold --> as preempted, RETRY without a retry delay
```

Further rules:

- An edit to `@enabled no` does not stop a RUNNING task: like every edit of a running task it takes effect after the run, whose result is applied, and the task is not selected again until it is enabled.
- A preemption, an abort by the unsafe hold and an abort by `@conditions abort` do not consume a retry, because the task did not fail on its own.
- A sequence that ends Ok counts as a successful run, even if it ended early. This includes a `break_if_target_altitude_below()` or `break_at()` without a resume point, and failures skipped by `continue_on_failure()`. A body that must not count a shortened run as a success has to end with a failing step.
- A reset of a RUNNING task is rejected.

## Agent properties

All properties belong to the device "Scheduler Agent". Task storage follows the Scripting Agent's pattern of `AGENT_SCRIPTING_ADD_SCRIPT` and `AGENT_SCRIPTING_SCRIPT_<n>`. Agent properties are standard INDIGO properties: their names are added to `indigo_names.h` and documented in `PROPERTIES.md`.

The groups, in the order a generic client shows them: "Agent" (`AGENT_START_PROCESS`, `AGENT_PAUSE_PROCESS`, `AGENT_ABORT_PROCESS`), "Scheduler" (`STATE`, `CURRENT`, `TASK_PROGRESS`, `TASKS`, `ADD_TASK`, `URGENT_TASK`, `RESET_TASK`, `DELETE_TASK`, `TASK_COMMAND`, `PLAN`, `TIMELINE`, `TIMELINE_HISTORY_WINDOW`), "History" (`HISTORY`, `HISTORY_LENGTH`, `CLEAR_HISTORY`), "Accounting" (`ACCOUNTING`, `CURRENT_SEMESTER`, `PROJECTS`, `ADD_SEMESTER`, `DELETE_SEMESTER`, `ADD_PROJECT`, `DELETE_PROJECT`, `ADJUST`), "Semesters and Projects" (the `AGENT_SCHEDULER_SEMESTER_<name>` and `AGENT_SCHEDULER_PROJECT_<id>` properties), "Settings" (`SETTINGS`, `STRATEGY`, `NIGHT`, `OPERATION_DURATIONS`, `SAFETY_MISSING`, `DATA`, `DATA_DIR`, `HOOKS`), "Agents" (`AGENTS` and the six `<role>_AGENT_LIST`), "Advanced" (`RESTORE_STATE`) and "Tasks" (the `AGENT_SCHEDULER_TASK_<id>` properties); all names but the three `AGENT_*_PROCESS` start with `AGENT_SCHEDULER_`. The group is a display label only. `SCHEDULER_RESULT` and `SCHEDULER_ESTIMATE`, which the scripts define on the Scripting Agent, are in the group "Scheduler" there.

| Property | Type | Items | Purpose |
|---|---|---|---|
| `AGENT_SCHEDULER_ADD_TASK` | text | `TASK`, `STATUS` | Upload a task. The name is taken from `@task`. The agent gives the task its [ID](#task-and-run-ids), creates `AGENT_SCHEDULER_TASK_<id>` and answers with the message `Task #<id> '<name>' added`. Clients leave `STATUS` empty; it is used only when the configuration is restored, see [Persistence](#persistence) |
| `AGENT_SCHEDULER_TASK_<id>` | text | `TASK` | One stored task, named by its task ID, group "Tasks", label equal to the task name. `TASK` holds the text exactly as uploaded. Clients download a task by reading it and edit it by writing it. The property is Busy from the upload, the restore from the configuration and every accepted edit or reset of a script error until the duration estimate of its text arrives, then Ok, or Alert with the message `Task '<name>' has a script error: ...`; it stays Busy while no Scripting Agent is present, an estimate that times out leaves it Ok |
| `AGENT_SCHEDULER_DELETE_TASK` | text | `NAME` | Delete a stored or urgent task, named by `#<id>` or by its name. A running task is aborted first, as with `ABORT`. A task named by an item of `AGENT_SCHEDULER_HOOKS` is not deleted, see [Editing tasks](#editing-tasks) |
| `AGENT_SCHEDULER_URGENT_TASK` | text | `TASK` | Submit a task as urgent, regardless of its `@priority` |
| `AGENT_SCHEDULER_TASKS` | text, read-only | `HEADER`, then one item per task in task ID order, named by the task ID | The task list as a text table, see [Task states](#task-states) and [Views](#agent-properties). `HEADER` is `ID \| NAME \| STATE \| FLAGS \| PRIORITY \| RUNS \| RETRIES \| DURATION \| NEXT \| LAST \| TARGET_TYPE \| REASON`, with `PROJECT` before `REASON` while the [project time accounting](#project-time-accounting) is on, and each task item, labelled `#<id>`, holds the row of the task, for example `#12 \| M31 \| PLANNED \| - \| normal 50 \| 1/3 \| 2 \| 0h45 measured \| 2026-12-01T21:55:00Z \| #12.1 SUCCEEDED \| radec \| target below the altitude limit`. The property is Alert while a task is FAILED or EXPIRED, has a script error or is unreachable, Busy while a task or a hook runs, Ok otherwise. See [Views](../../../indigo_docs/INDIGO_SCHEDULER_GUIDE.md#views) |
| `AGENT_SCHEDULER_RESET_TASK` | text | `NAME` | Reset a stored or urgent task, named by `#<id>` or by its name, see [Task states](#task-states); a running task is not reset (Alert `Task '<name>' is running and cannot be reset`) |
| `AGENT_SCHEDULER_TASK_COMMAND` | switch | `RESET_ALL`, `DELETE_ALL` | Commands for all tasks, see [Commands for all tasks](#commands-for-all-tasks). The lower task ID breaks score ties |
| `AGENT_START_PROCESS` | switch | `START` | Scheduler control, see [Scheduler control](#scheduler-control) |
| `AGENT_ABORT_PROCESS` | switch | `ABORT`, `GRACEFUL_STOP`, `ABORT_TASK` | Scheduler control, see [Scheduler control](#scheduler-control) |
| `AGENT_PAUSE_PROCESS` | switch | `PAUSE_WAIT` | Pause and resume of the running scheduler, see [Pause](#pause) |
| `AGENT_SCHEDULER_STATE` | number | `DONE`, `FAILED`, `URGENT_DONE`, `URGENT_FAILED`, `TOTAL` | Task counters: `DONE` and `FAILED` (failed or expired) count the tasks of the list; `URGENT_DONE` and `URGENT_FAILED` count the one-off urgent tasks, which leave the list when they end; a deleted or aborted one-off task is not counted. The urgent counters are saved in `AGENT_SCHEDULER_RESTORE_STATE` and reset with the history. `TOTAL` counts the tasks of the list. The property state is Idle before the first `START`, Busy while scheduling, Ok after `GRACEFUL_STOP` and the automatic stop, and Alert after `ABORT` (also while stopped), a failed `STARTUP`, `NIGHT_START`, `RESUME`, `UNSAFE`, `SAFE` or `SHUTDOWN` hook, or a `STOP_TIMEOUT` stop |
| `AGENT_SCHEDULER_CURRENT` | text | `CURRENT`, `REASON`, `STATE` | The run in progress, a task or a hook, by its run ID and name (`#42.2 Orion Nebula`), and why nothing starts when the scheduler waits. `REASON` gives the reasons of the scheduler itself (the unsafe hold, the Scripting Agent, `Sequencer.js` or another sequence, the stop, `no tasks`, `all tasks finished`, `estimating the task duration`, `validating the restore defaults task`, `no task is ready`). When the tasks only wait for their constraints, or the [VISIBILITY](#strategies) plan waits for its next run, it names the next task run of the [night plan](#night-plan-preview), `<task> starts at HH:MM UTC, as planned`, in both strategies, and follows every new plan; it is `no task can run tonight` when the plan has no task run. When every task that could start is held back for an urgent one, it is `<task> would be interrupted by <urgent task> at HH:MM UTC`, see [Selection](#selection). Why each task waits is in the `REASON` column of `AGENT_SCHEDULER_TASKS`. `STATE` is the [scheduler state](#run-phase-and-process-transitions) as a fixed value, `IDLE`, `STARTING`, `RUNNING`, `HOOK`, `STOPPING`, `PAUSED`, `UNSAFE_HOLD`, `STANDBY` or `WAITING`, so a client need not read the text of `REASON` |
| `AGENT_SCHEDULER_TASK_PROGRESS` | number | `PROGRESS` | The progress of the run in progress, a task or a hook, see [Progress](#progress) |
| `AGENT_SCHEDULER_PLAN` | text, read-only | `HEADER`, `NIGHT`, `ENTRIES` | The forecast of the rest of the night in expected run order, see [Night plan preview](#night-plan-preview) |
| `AGENT_SCHEDULER_TIMELINE` | text, read-only | `HEADER`, `ENTRIES` | The finished runs and events of the history inside the hours of the timeline, the active event, the running run and the night plan, sorted by start, oldest first: below the newest finished run follow the running run and the planned runs, see [Timeline](#timeline) |
| `AGENT_SCHEDULER_HISTORY` | text, read-only | `HEADER`, `ENTRIES` | The newest `AGENT_SCHEDULER_HISTORY_LENGTH` finished runs and events, one row per record, in the order in which they ended, oldest first, newest last, see [Run history](#run-history) |
| `AGENT_SCHEDULER_HISTORY_LENGTH` | number | `LENGTH` | The most finished runs and events shown in `AGENT_SCHEDULER_HISTORY`, 1 to 1024, default 256, saved with the configuration. It changes only what the history shows: the [history log](#history-log) keeps every row, a longer length reads older rows from it again, see [Run history](#run-history) |
| `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW` | number | `HOURS` | How much of the history the timeline shows, the runs that ended within that many hours before now, −1 to 8760, default 16; −1 shows all runs of the history (at most `AGENT_SCHEDULER_HISTORY_LENGTH`), 0 none, see [Timeline](#timeline) |
| `AGENT_SCHEDULER_ACCOUNTING` | switch | `ENABLED`, `DISABLED` | The [project time accounting](#project-time-accounting), one of many, default `DISABLED`; saved only while `ENABLED` |
| `AGENT_SCHEDULER_CURRENT_SEMESTER` | text, read-only | `NAME`, `START`, `END`, `LEFT`, `NEXT` | The semester that contains now, its time left (`12d 05h`, `5h12` in the last day, `open` or `no current semester`) and the first semester that starts after now; Idle while the accounting is off, Ok while a semester is current and Alert while none is, see [Semesters](#semesters) |
| `AGENT_SCHEDULER_ADD_SEMESTER` | text | `NAME`, `START`, `END`, `COPY_FROM` | Add a semester; `START` and `END` are `YYYY-MM-DDTHH:MM:SSZ`, an empty `END` is open; `COPY_FROM` copies the hours of every project from a semester; emptied after every request; `BALANCED` only from the configuration |
| `AGENT_SCHEDULER_SEMESTER_<name>` | text | `START`, `END` | One per semester, group "Semesters and Projects", label `Semester <name>`: change the times of the semester in place; each `.` of the name is written `_` in the property name |
| `AGENT_SCHEDULER_DELETE_SEMESTER` | text | `NAME` | Delete a semester with the hours of every project in it; the item carries the hint `warn_on_set:"Delete the semester? The hours of every project in it are deleted, the history keeps the balances";` |
| `AGENT_SCHEDULER_ADD_PROJECT` | text | `PROJECT`, `TITLE` | Add a project; the allocation items, named by the semesters, only from the configuration; emptied after every request |
| `AGENT_SCHEDULER_PROJECT_<id>` | text | `TITLE`, then one item per semester in `START` order, named by the semester | One per project, group "Semesters and Projects", label `<id> <title>`: the title and the hours of the project in each semester in decimal hours, empty for no allocation; a request changes only the items it names; each `.` of the ID is written `_` in the property name |
| `AGENT_SCHEDULER_DELETE_PROJECT` | text | `PROJECT` | Delete a project with its allocations |
| `AGENT_SCHEDULER_ADJUST` | text | `PROJECT`, `SEMESTER`, `HOURS`, `NOTE` | Add signed hours with a note to `ADJUSTED` of an allocation, the current semester for an empty `SEMESTER`; emptied after every request |
| `AGENT_SCHEDULER_PROJECTS` | text, read-only | `HEADER`, then one item per project in ID order | The projects in the current semester, `PROJECT \| TITLE \| HOURS \| RUNS \| ADJUSTED \| USED \| PLANNED \| REMAINING \| TASKS \| STATE`; always Ok |
| `AGENT_SCHEDULER_CLEAR_HISTORY` | switch | `CLEAR` | Rename the history log with the time and start it again with its header line, remove all rows from `AGENT_SCHEDULER_HISTORY` and from the timeline and reset the urgent counters; the old log is kept, see [History log](#history-log). The item carries the hint `warn_on_set:"Clear the history? The old history log is kept in a file";` |
| `AGENT_SCHEDULER_RESTORE_STATE` | text | `NEXT_TASK_ID`, `NEXT_EVENT_ID`, `URGENT_DONE`, `URGENT_FAILED`, `SAFETY` | Used only to restore the ID counters, the urgent counters, the safety state from the configuration; published with empty values, and changes from clients are rejected, see [Persistence](#persistence) |
| `AGENT_SCHEDULER_SETTINGS` | number | see below | Scheduler settings |
| `AGENT_SCHEDULER_OPERATION_DURATIONS` | number | see below | Approximate average durations of the slow steps and the overheads for the duration estimate, saved with the configuration |
| `AGENT_SCHEDULER_DATA` | switch | `OBJECT`, `FITS`, `FOLDER`, `PROJECT` | What the agent sets on the Imager Agent for a run, any of many: the task name as object, the task FITS keywords, a folder per task and a folder per project, see [Observation data](#observation-data) |
| `AGENT_SCHEDULER_DATA_DIR` | text | `BASE` | Parent subfolder of the task folders, relative to `CCD_LOCAL_MODE.DIR` of the Imager Agent, with the placeholders of `SUBDIR` such as `scheduler/%N`; empty puts the task folders directly in `DIR`. A relative value that `SUBDIR` refuses (a `.` or `..` folder, `%nS`, `%I`, `%M`) is refused with Alert; an absolute value, as an earlier version used, is still accepted and is migrated or used in `DIR` with a warning, see [Observation data](#observation-data) |
| `AGENT_SCHEDULER_HOOKS` | text | `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE`, `SAFE`, `DEFAULTS` | Stored tasks used as hooks, each named by `#<id>` or by its name, see [Hooks](#hooks), [Night hooks](#night-hooks) and [Unsafe hold](#unsafe-hold), and with `DEFAULTS` (label "Restore defaults task") the task whose setter steps go in front of every scheduled task, see [Task defaults](#task-defaults); empty means no task defaults. Any value is accepted; the property is Alert while a non-empty item names no task or the task defaults are invalid, and `START` is refused then |
| `AGENT_SCHEDULER_NIGHT` | switch | `CIVIL`, `NAUTICAL`, `ASTRONOMICAL` | The Sun altitude that bounds the scheduler's night for the night hooks |
| `AGENT_SCHEDULER_STRATEGY` | switch | `COMPACT`, `VISIBILITY` | How the next task is chosen: `COMPACT` (default) starts the best eligible task at once, `VISIBILITY` follows a night plan that places the runs where the mean altitude of their targets, relative to the culmination altitude, is highest, see [Strategies](#strategies) |
| `AGENT_SCHEDULER_AGENTS` | text | `SCRIPTING`, `IMAGER`, `MOUNT`, `GUIDER`, `AUX`, `SOLVER` | The agents the scheduler works with, see [Agent configuration](#agent-configuration) |
| `AGENT_SCHEDULER_<role>_AGENT_LIST` | switch | device names, `AUTOMATIC` first for the solver | Selectors of the agents of each role on the bus, which fill `AGENT_SCHEDULER_AGENTS`; `<role>` is `SCRIPTING`, `IMAGER`, `MOUNT`, `GUIDER`, `AUX` or `SOLVER` |
| `AGENT_SCHEDULER_SAFETY_MISSING` | switch | `SAFE`, `UNSAFE` | How missing safety information counts, one of many: as safe (`SAFE`, default) or as unsafe, see [Unsafe hold](#unsafe-hold) |

`AGENT_SCHEDULER_SETTINGS` items:

| Item | Unit | Default | Meaning |
|---|---|---|---|
| `IDLE_CHECK_INTERVAL` | s | 30 | Interval of constraint checks while waiting, and of urgent-task checks while a task runs |
| `IDLE_HOOK_DELAY` | min | 30 | Time without an eligible task before the `IDLE` hook runs |
| `STOP_TIMEOUT` | s | 60 | Time allowed for an aborted sequence and its agents to stop, and for the wrapper's result of a run stopped while it is starting |
| `START_TIMEOUT` | s | 10 | Time allowed for the result of a started task's wrapper |
| `SETTING_WEIGHT` | — | 1 | Weight of the setting-soonest score term, 0–4 |
| `ALTITUDE_WEIGHT` | — | 1 | Weight of the altitude score term (the altitude relative to the target's culmination), 0–4 |
| `VISIBILITY_FLIP_PENALTY` | min | 10 | `VISIBILITY` (Best visibility) only: cost of one meridian flip in minutes of full-quality imaging, 0–120, 0 = off; ignored under COMPACT and while `MERIDIAN_FLIP.ENABLED` is 0 or missing, see [Meridian flips](#meridian-flips) |
| `NIGHT_START_OFFSET` | min | 0 | Shift of the night start, −240 to 240, negative is earlier |
| `NIGHT_END_OFFSET` | min | 0 | Shift of the night end, −240 to 240, negative is earlier |
| `SAFE_DELAY` | min | 10 | Time the conditions must have been safe without interruption before the [unsafe hold](#unsafe-hold) ends or a postponed `START` begins, 0–1440 in steps of 0.1 |
| `MIN_ALTITUDE` | ° | 20 | Global minimum altitude of every task with `@target`, 0–90; the effective minimum is the larger of it and the task's `@altitude` |
| `MAX_ALTITUDE` | ° | 90 | Global maximum altitude of every task with `@target`, 0–90, 90 = no ceiling; a change with `MIN_ALTITUDE` at or above it, compared after both values are clamped to 0–90, is rejected with Alert and the old values are kept, also when restored from the configuration. A task whose target can never stand within the limits (`MAX_ALTITUDE` not above `@altitude`, upper culmination `90 − \|latitude − declination\|` below the effective minimum, lower culmination `\|latitude + declination\| − 90` above `MAX_ALTITUDE`; for `@orbit` the highest upper and the lowest lower culmination in the next `LOOKAHEAD_NIGHTS` nights, see [Moving targets](#moving-targets)) has the flag `unreachable` in the task list (the list is Alert, the reason is in its `REASON` column; a hook task never has it), is not in the night plan, is skipped, and is reported once by the message `Task 'NAME' can never run: ...` when it becomes unreachable or its reason changes |
| `LOOKAHEAD_WEIGHT` | — | 1 | Few runnable nights weight: weight of the lookahead score term (fewest runnable nights left), 0–4; 0 gives the plans and the selection without the lookahead, see [Selection](#selection) |
| `LOOKAHEAD_NIGHTS` | nights | 30 | Nights checked for task runnability: the nights over which the runnable nights of a task are counted, 1–60 |
| `CONDITIONS_HOLD` | min | 10 | Time a measured sky condition must meet a limit without interruption before it counts, also before the night plan follows a change and before a run with `@conditions abort` is aborted, 0–60 in steps of 0.1, see [Sky condition constraints](#sky-condition-constraints) |
| `CONDITIONS_STALE` | min | 10 | Age after which a reading of `AUX_CLOUD` or `AUX_WEATHER` that is no longer valid counts as missing, 1–120 |

`AGENT_SCHEDULER_OPERATION_DURATIONS` items, each 0–3600 s (`FRAME_OVERHEAD` 0–600 s), user-set approximate averages that the agent does not learn from runs; a change applies to the estimates made after it:

| Item | Default (s) | Step of `Sequencer.js` |
|---|---|---|
| `FOCUS` | 180 | `focus()`, `focus_ignore_failure()` |
| `PRECISE_GOTO` | 70 | `precise_goto()` |
| `SLEW` | 60 | `slew()` |
| `SYNC_CENTER` | 30 | `sync_center()` |
| `PARK` | 80 | `park()` of the mount |
| `HOME` | 80 | `home()` of the mount |
| `DOME_SLEW` | 180 | `dome_slew()` |
| `DOME_PARK` | 180 | `dome_park()` |
| `DOME_OPEN` | 60 | `dome_open()` |
| `DOME_CLOSE` | 60 | `dome_close()` |
| `CALIBRATE_GUIDING` | 180 | `calibrate_guiding()` |
| `COOLER` | 300 | `enable_cooler()` |
| `FILTER_CHANGE` | 5 | `select_filter()` |
| `ROTATOR_GOTO` | 60 | `set_rotator_angle()` |
| `FRAME_OVERHEAD` | 1 | Time added per captured frame |
| `OPERATION_OVERHEAD` | 1 | Time added per unpark, dome unpark or guiding start, the steps without their own duration |

**Requests.** Every change of a writable property is queued. The agent's handler acknowledges it with the property in the Busy state and completes it with Ok or Alert. Only the handler changes the properties; client enumerations receive copies. INDIGO does not publish an update that changes neither values nor state, so without the Busy state a client, and the configuration restore, would not see the result.

A command for one task names the task in the same request: `AGENT_SCHEDULER_DELETE_TASK` and `AGENT_SCHEDULER_RESET_TASK` each have one item `NAME`, `#<id>` or a task name. INDIGO has no transactions across properties, so a selection stored in one property and a command in another would let the command of one client reach the task another client selected meanwhile. The agent empties `NAME` after each request and answers with Alert and the message `Task '<name>' not found` when no task matches.

**Views.** The task list, the plan, the timeline and the history are text tables, see [SCHEDULER_DATA_MODEL.md](SCHEDULER_DATA_MODEL.md) section 4: a `HEADER` item names the columns, separated by ` | `, a row has as many columns, `-` for an empty one, and `REASON` is always the last column, which takes the rest of the row and may contain ` | `. A client finds a column by its name in `HEADER`; new columns are only ever added before `REASON`. Times are ISO 8601 UTC (`2026-12-01T18:02:15Z`), the night is the date of the evening. The plan, the timeline and the history share the row format `NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | TARGET_TYPE | TARGET | REASON`, and their rows are lines of their `ENTRIES` item, separated by a line feed, none after the last; a run has the same row in every view. Task names are limited to 40 bytes and a reason to 511 bytes. The views are defined and updated without a message; a full failure reason reaches the client in the agent's own message, such as `Task '<name>' failed: <reason>`.

Changing the number of items of a property requires deleting and defining it again, which clients see as the property being rebuilt. The agent therefore defines `AGENT_SCHEDULER_TASKS`, which has an item per task, again only when a task is added or deleted; every other change, a rename included, updates its rows in place. `AGENT_SCHEDULER_PLAN`, `AGENT_SCHEDULER_TIMELINE` and `AGENT_SCHEDULER_HISTORY` have a fixed set of items and are only ever updated. `indigo_prop_tool get -f "Scheduler Agent.AGENT_SCHEDULER_HISTORY.ENTRIES"` prints a long value in whole; without `-f` the tool shows only the first 80 characters of a text.

**Publishing.** Requests are answered at once; how the updates of a decision reach the bus is described in [Publishing](#publishing).

### Editing tasks

- An edit is validated like an upload. An invalid edit leaves the stored task unchanged.
- An edit may change `@task`, which renames the task, as long as the new name is unique. The task keeps its ID.
- An edit turns a WAITING or ABORTED task into QUEUED and keeps the other states and the counters. To run a completed, failed or expired task again, the client uses `AGENT_SCHEDULER_RESET_TASK`.
- An edit of a running task takes effect after the task ends. When the run ended by `ABORT_TASK`, the new text replaces the old one, but the task stays ABORTED until a later edit or a reset. Only that run keeps it ABORTED: a task left ABORTED earlier still runs as a hook, and an edit made during that hook run makes it QUEUED like every edit.
- An edit of a task that was deleted after the edit was received, before the agent handled it, is answered with the Alert message `Task #<id> no longer exists`. The edit is dropped, and a new task that has meanwhile taken over the internal slot of the deleted one is not touched.
- A rename by an edit changes every item of `AGENT_SCHEDULER_HOOKS` that names the task by its old name, compared without regard to case, to the new name in `replace_text()`; the agent updates the property and saves the configuration as after a change of the hooks. The pending edit of a running task renames the items when it is applied, after the run. An item that names the task by `#<id>` is not changed.
- `AGENT_SCHEDULER_DELETE_TASK` of a task that an item of `AGENT_SCHEDULER_HOOKS` names, by its name or by `#<id>`, is rejected with Alert and the message `Task '<name>' is the <roles> hook, clear the hook first` (`..., clear the hooks first` for several roles, for example `the startup and idle hook`). The task and a running hook run are not touched. A task with `@priority hook` that no item names can be deleted. The task that `DEFAULTS` names is refused the same way with `Task '<name>' is the restore defaults task, clear it first`, unless a hook item names it too, whose message comes first.
- `AGENT_SCHEDULER_HOOKS` accepts any value, so the configuration restore, which replays the hooks before the tasks, always works. While a non-empty item names no task, the property is Alert with a message naming those hooks, for example `The unsafe hook 'Close dome' names no task` or `The startup hook 'Prepare' and the unsafe hook 'Close dome' name no task`, and it is Ok again once every item names a task. `DEFAULTS` is named `the restore defaults task '<name>'`, for example `The restore defaults task 'Defaults' names no task`; invalid [task defaults](#task-defaults) add `the restore defaults task '<name>' is invalid: <reason>`, after a `; ` when a hook names no task too. A write of the hooks is answered with that state at once; after a task is added, deleted or renamed, and after the restore, the state is checked again in the next pass (`check_hooks()`, called from `publish_views()` only when one of these happened) and published only when it or the message changes. During the restore the hooks are answered Ok and checked in the first pass after it, so hooks restored before their tasks never turn Alert.
- `START` of a stopped scheduler is refused while a non-empty hook item names no task or the task defaults are invalid: `AGENT_START_PROCESS` turns Alert with `START` off and a message listing every such hook, for example `Start refused: the unsafe hook 'Close dome' names no task` or `Start refused: the restore defaults task 'Defaults' is invalid: step 'capture_batch' is not allowed`, and the scheduler stays stopped. A hook naming a disabled task names a task: it does not block `START` and is skipped with a notice when it is due. `START` while the scheduler is already started is not checked and keeps its meaning (it cancels a graceful stop on its way); a hook written while the scheduler runs is accepted, makes `AGENT_SCHEDULER_HOOKS` Alert, and is skipped with the warning `The <role> hook '<name>' names no task, skipped` when it is due, which the `, skipped` tells apart from the Alert message of `AGENT_SCHEDULER_HOOKS`.
- Clients should name hooks by `#<id>`. An ID never moves to another task and is never given again, and a task named by a hook cannot be deleted, so an `#<id>` item always names its task, whatever renames happen meanwhile. A name item follows a rename through `replace_text()`, but a hooks write by name that crosses a concurrent rename restores the old name, which then names no task (Alert, `START` refused), or names another task that has meanwhile taken that name, which no check can detect. Names stay accepted for hand-written configurations.

### Commands for all tasks

`RESET_ALL` and `DELETE_ALL` in `AGENT_SCHEDULER_TASK_COMMAND` apply to all tasks. Both items carry a `warn_on_set` hint, so clients that follow the hints ask for a confirmation before sending them. The hint is advisory; the agent does not wait for a confirmation.

- `RESET_ALL` resets every task, stored or urgent, hooks included, as `AGENT_SCHEDULER_RESET_TASK` does: state QUEUED, run and retry counters cleared, script errors cleared. A running task is left alone, and the update message gives the number of reset tasks and the name of the running one. Unlike `AGENT_SCHEDULER_RESET_TASK`, it keeps the relative order of pending urgent tasks. A task with `@enabled no` stays disabled.
- `DELETE_ALL` deletes every stored and urgent task except the tasks named in `AGENT_SCHEDULER_HOOKS`, the task defaults included, and the tasks with `@priority hook`, so that the preparation and the shutdown of the equipment stay configured. It is rejected with Alert unless the scheduler is stopped and no task or hook runs. Deleted tasks get no history entry. The update message gives the number of deleted and kept tasks.

The other schedulers keep start and end actions apart from targets (SGP sequence events, N.I.N.A. Target Scheduler instructions, ACP startup and shutdown scripts) and also offer resetting all targets at once.

### Enabling and disabling

A task is selectable only when its header has `@enabled yes`, the default. A client enables or disables a task by editing `@enabled` in its text, `AGENT_SCHEDULER_TASK_<id>.TASK`; there is no command for it, and the agent never changes the text itself. Enabling and disabling are ordinary edits, see [Editing tasks](#editing-tasks): the state becomes what any edit gives, WAITING becomes QUEUED and the other states and the counters stay, and an edit of a running task takes effect after the run. A disabled task has the flag `disabled` in the task list, the selection skips it, the night plan does not plan it, and a hook that names it is skipped, see [Hooks](#hooks). This holds for a task with `@priority hook` too.

### Urgent tasks

A task submitted through `AGENT_SCHEDULER_URGENT_TASK` is not stored:

- It appears in `AGENT_SCHEDULER_TASKS` while it is pending or running.
- It can be cancelled by name or by `#<id>` with `AGENT_SCHEDULER_DELETE_TASK`.
- It is removed when it ends or expires, and it is not persisted, so a server restart drops it. It is removed after its first run whatever the result, so `@repeat` and `@retry` have no effect on it.

A stored task with `@priority urgent` behaves the same way while it is pending, but it remains stored and follows the normal state rules.

An urgent task submitted while the scheduler is stopped is accepted and queued. It runs when the scheduler is started. The agent sends a message that the scheduler is not running.

### Task store

In memory, the agent keeps a table of up to 1024 task slots. A slot holds:

- the task ID and the number of the task's next run, see [Task and run IDs](#task-and-run-ids);
- the task text exactly as uploaded;
- the parsed and validated header;
- the runtime status: state, completed runs, retries used, the time of the next possible start, and the submission order of urgent tasks;
- the sky data of the task, its target grid and table of failing points (see [Ephemeris grid](#ephemeris-grid)), only while the task needs it, see [Task limit](#task-limit).

The slot is only the internal storage index. A list of the used slots kept in task ID order serves as the lookup from a task ID to its slot and as the order of the selection, the plan and the items of `AGENT_SCHEDULER_TASKS`. Each stored task is published as the property `AGENT_SCHEDULER_TASK_<id>`, named by its task ID, whose `TASK` item holds the text.

Urgent tasks submitted through `AGENT_SCHEDULER_URGENT_TASK` use the same slots and get a task ID, but they get no `AGENT_SCHEDULER_TASK_<id>` property and are never saved.

### Task limit

The agent stores up to 1024 tasks. An upload beyond the limit is refused with `Task rejected: at most 1024 tasks can be stored`, an urgent submission with `Urgent task rejected: too many tasks`.

- **Plan.** The night plan takes every task, whatever its place in the list (`SCHEDULER_PLAN_MAX_TASKS` of the plan module is the task limit). A plan holds at most 256 runs; a task that the limit leaves out, one that could still start after the last planned task run of a plan cut off by the limit, is `unplanned` with the reason `the plan holds at most 256 runs`, never dropped silently. A plan of 1024 tasks takes a fraction of a millisecond with COMPACT and some tens of milliseconds with VISIBILITY on a desktop computer.
- **Sky data.** The target grid and the table of failing points of a task take about 25 KB. A task has them only while something can read them: while it has `@target` or a `@twilight` limit and is enabled and not finished (DONE, FAILED, EXPIRED or ABORTED) or serves a hook, and while it is the task of the current run. The agent allocates them when a task comes to need them (an upload, an edit, also to `@enabled yes`, `AGENT_SCHEDULER_RESET_TASK`, `RESET_ALL`, a task named as a hook) and releases them when it no longer does (an edit to `@enabled no`, the end of its last run, an expiry, a delete), at the start of the next decision, before anything reads them. Their values depend only on the sky grid, the altitude limits and the header, so a task that gets them again has the same values it would have kept, and the plans do not change. A task without them is never selected or planned; its checks would answer as with an unknown site.
- **Properties.** Every stored task has its property `AGENT_SCHEDULER_TASK_<id>`, whose text changes only when the task is edited; its state is Busy until the estimate of the text arrives and then Ok or Alert, see [Task duration](#task-duration), Alert after a rejected edit and Busy while an edit waits for the end of a run; every other property has a fixed number of items, except `AGENT_SCHEDULER_TASKS` with one item per task. A client receives all task texts at connect, up to 16 MiB with every text at the 16 KiB limit. An update of `AGENT_SCHEDULER_TASKS` carries only the rows that changed; the list is defined again, with all its rows, when a task is added or deleted.
- **Memory.** The task table, the task properties and `AGENT_SCHEDULER_TASKS` take about 8 MB with 1024 tasks, the sky data about 25 KB more per task that needs it.

### Task and run IDs

- **Task ID.** A positive integer the agent gives a task when it is added (`ADD_TASK`, `URGENT_TASK`). It is written `#42` in commands and `42` in property and item names. It never changes, also not when the task is renamed, and it is never given again while the configuration is kept, also not after a delete, `DELETE_ALL` or `CLEAR_HISTORY`. The next free ID is saved in `AGENT_SCHEDULER_RESTORE_STATE`. IDs run from 1 to 2147483646; once that one is given, the IDs are used up and `ADD_TASK` and `URGENT_TASK` are refused with `Task rejected: the task IDs are used up` (`Urgent task rejected: ...`). A saved status whose ID is out of range or already in use gives the restored task a new ID.
- **Names.** The name stays the display name taken from `@task`. A name starting with `#` is refused at upload and edit, so `#<n>` always means a task ID. `AGENT_SCHEDULER_DELETE_TASK`, `AGENT_SCHEDULER_RESET_TASK` and the items of `AGENT_SCHEDULER_HOOKS` accept `#42` or a name, compared without regard to case.
- **The text.** The agent never changes a task text: `AGENT_SCHEDULER_TASK_<id>.TASK` holds it byte for byte as uploaded or edited, and the ID is not written into it. A task copied to another agent carries no ID and gets a new one there. The INDIGO XML reader drops whitespace before and after a whole text value, so a text that starts or ends with whitespace loses it when it is restored from the configuration or sent by an XML client.
- **Tie order.** Where two tasks have the same score, or two VISIBILITY plans the same value, the lower task ID wins, that is the older task. A preference between tasks is expressed by the priority level.
- **Run ID.** `#<task ID>.<run>`, for example `#42.3`. The run number counts every start of the task: failed, preempted, aborted and unsafe runs and hook runs included; a start the wrapper refused because another sequence was running is no run and gives its number back, see [Running a task](#running-a-task). It starts at 1, is taken when the run starts and is saved with the task (`next_run` in `STATUS`), so it is never given again; a run lost in a crash may give its number again, because the start of a run is not saved. `SCHRUN` in the FITS headers carries the run ID.
- **Event ID.** `E<n>`, from a counter saved in `AGENT_SCHEDULER_RESTORE_STATE`, never given again while the configuration or the current history log is kept. An event is a period without task work that explains a gap: `hold`, the [unsafe hold](#unsafe-hold) from its start to its end, and `stopped`, from `GRACEFUL_STOP`, `ABORT` or the automatic stop to the next `START`. It is a row of the [run history](#run-history) once it ended.

### Persistence

The agent persists its tasks in its own INDIGO configuration file, the same way as the Scripting Agent persists its scripts. It uses the standard `indigo_save_property()` mechanism. The only other file it writes is the [history log](#history-log).

The configuration file is `Scheduler_Agent.config` in the INDIGO configuration folder: `~/.indigo` on Linux and macOS, and the INDIGO folder under `%APPDATA%` on Windows. The usual profile and port suffixes apply.

Two rules of the INDIGO configuration restore shape the format:

- `indigo_save_property()` does not save hidden or read-only properties, and light properties are never restored.
- The restore replays only properties the device defines. It looks each saved property up first and skips it if the device does not define it, and it waits for the device to answer each replayed change with an update.

Everything the agent restores therefore goes through a defined, writable text property, and every replayed change is answered with an update.

**Saving.** The agent rewrites the whole file after a change that affects persisted data:

- a task added, edited or deleted;
- a reset of a task and a `TASK_COMMAND`;
- a change of `AGENTS`, `SETTINGS`, `OPERATION_DURATIONS`, `HOOKS`, `DATA`, `DATA_DIR`, `NIGHT`, `STRATEGY`, `SAFETY_MISSING`, `TIMELINE_HISTORY_WINDOW` or `HISTORY_LENGTH`;
- a task state transition, the end of a run, or the start of an event, which takes the next event ID;
- a change between safe and unsafe conditions, and the start and end of an [unsafe hold](#unsafe-hold);
- a history clear;
- a change of `ACCOUNTING`, of a semester, of a project, of its title or of its hours; a charge, an adjustment, the balances at the end of a semester and the delete of a semester or a project are saved at the end of the same pass.

Changes that come in quick succession are written once, two seconds after the last of them. A charge, an adjustment, the balances and a delete of a semester or a project are written at the end of their pass instead (`schedule_save_now()`), and a change later in the same pass does not postpone that save. Nothing is saved while the configuration is being restored. The file contains, in this order:

1. `AGENT_SCHEDULER_AGENTS`, `AGENT_SCHEDULER_SETTINGS`, `AGENT_SCHEDULER_OPERATION_DURATIONS` and `AGENT_SCHEDULER_HOOKS`, so the restored tasks are judged by the saved agents, altitude limits and hook names, then `AGENT_SCHEDULER_ACCOUNTING` while it is `ENABLED`, one temporary `AGENT_SCHEDULER_ADD_SEMESTER` per semester in `START` order with `NAME`, `START`, `END` (empty while open) and `BALANCED` `yes` only while its balances are written, and one temporary `AGENT_SCHEDULER_ADD_PROJECT` per project in ID order with `PROJECT`, `TITLE` only while it is set, and one item per allocation named by the semester, `<hours> <runs> <adjusted>` in decimal hours (`2026B` = `20.000000 3.000000 0.250000`); the dynamic `AGENT_SCHEDULER_SEMESTER_<name>` and `AGENT_SCHEDULER_PROJECT_<id>` are never saved, so the restore does not depend on their definition, and without the accounting configured the file is as before;
2. one `AGENT_SCHEDULER_ADD_TASK` change per stored task, in task ID order. The agent saves a temporary copy of the property with two items:
   - `TASK`, the task text;
   - `STATUS`, the runtime status in a compact form with the task ID and the number of the next run, for example `state=DONE runs=2 retries=0 measured=3540 id=42 next_run=4`.
3. `AGENT_SCHEDULER_DATA`, `AGENT_SCHEDULER_DATA_DIR`, `AGENT_SCHEDULER_NIGHT`, `AGENT_SCHEDULER_STRATEGY`, `AGENT_SCHEDULER_SAFETY_MISSING`, `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW` and `AGENT_SCHEDULER_HISTORY_LENGTH`;
4. one `AGENT_SCHEDULER_RESTORE_STATE` change. The agent saves a temporary copy with the items `NEXT_TASK_ID` and `NEXT_EVENT_ID`, the next free task and event IDs; `URGENT_DONE` and `URGENT_FAILED`, the urgent counters of `AGENT_SCHEDULER_STATE`; and `SAFETY`, `unsafe <time>` when the conditions were unsafe at the save and `safe <time>` otherwise, with the time of the latest unsafe report in ISO 8601 UTC (`2026-12-01T18:02:15Z`), empty when the conditions have never been unsafe. `AGENT_SCHEDULER_CLEAR_HISTORY` resets the urgent counters and keeps the rest.

With a task text of at most 16 KiB and 1024 tasks, the file stays below about 17 MiB; with typical texts of 1 to 2 KB it is 1 to 2 MiB.

**Loading.** The agent makes no load call itself. Its attach callback initialises the task store and defines its properties; right after the attach callback returns, the bus (`indigo_attach_device()`) sends the device a `CONFIG.LOAD` change, which the agent passes to `indigo_device_change_property()`. That starts the standard configuration restore of `indigo_driver.c`, which parses the file and replays the saved changes in file order. Each saved change is replayed through the agent's change handler, with the configuration reader as the client:

- An `AGENT_SCHEDULER_ADD_TASK` change validates the header and creates the task, as an upload does. A non-empty `STATUS` restores the task's state and counters, its task ID (unless another task has it, then the task gets a new one) and the number of its next run. `STATUS` from any other client is ignored.
- A replayed task that fails validation, for example after a grammar change in a newer version, is skipped. The agent sends a message with the validation error, `The saved task '<name>' was skipped: <error>`, which names the task when its `@task` line could be read before the error, and `A saved task was skipped: <error>` otherwise. The rest of the configuration still loads.
- The `CONFIG.LOAD` change itself first queues the read of the [history log](#history-log) of the selected profile, so it runs on the handler before the replayed changes: the newest rows of the log, at most the current history length, become the history, and the next task and event IDs are raised above the highest IDs of the log.
- An `AGENT_SCHEDULER_HISTORY_LENGTH` change sets the length of the history: a longer one reads the newest rows of the log again, a shorter one drops the oldest records of the history. The log is never changed by it.
- An `AGENT_SCHEDULER_RESTORE_STATE` change restores the urgent counters and the safety state, and raises the ID counters to the saved values. A restored task raises the next task ID above its own ID. The next task ID after the load is therefore the largest of the saved counter, the highest stored task ID + 1 and the highest task ID in the current history log + 1, and the next event ID the larger of the saved counter and the highest event ID in the log + 1, whatever the order in which the changes are replayed. `CLEAR_HISTORY` starts an empty log, so it no longer names the IDs given before the clear; the counters are not changed by the clear, which saves the configuration, so the saved counters keep those IDs from being given again. Only clearing the history and also removing the configuration can give IDs from before the clear again.
- The `AGENT_SCHEDULER_ADD_SEMESTER` and `AGENT_SCHEDULER_ADD_PROJECT` changes restore the semesters with `BALANCED` and the projects with their allocations, `RUNS` and `ADJUSTED` included, which only the configuration reader may set; a saved semester or project that breaks a rule is skipped with the message `The saved semester '<name>' was skipped: <reason>` or `The saved project '<id>' was skipped: <reason>`, and the hours of a project in an unknown semester are skipped with a log line. The current semester follows from the clock at the first pass, which also writes the balances of every semester that ended while the agent was not running, oldest first. A charge is saved at the end of the pass of the run end; a crash before that loses only that charge.
- The duration estimates of the restored tasks are requested when the Scripting Agent appears.

No pass runs while the restore replays the saved changes and the scheduler is stopped with no run going on, which is always the case for the restore at the attach, because the scheduler always starts stopped: `CONFIG.LOAD` marks the restore before it is passed to `indigo_device_change_property()`, and every request, tick or queued pass that would run a pass first checks whether the restore has ended. A `CONFIG.LOAD` can come from a client at any time; while the scheduler is started, or a run goes on, every pass runs during the restore as without it, so the safety evaluation, the unsafe hold and its hooks, the end of a run, a stop and the decision after it, an urgent preemption and the night hooks never wait for the restore. A stopped scheduler starts no run, so none starts while the passes are held back; a `START` during the restore runs its pass at once, and every pass after it. It has ended when `CONFIG` is no longer Busy. `CONFIG` is hidden, so its end reaches no client; while the restore runs, `watch_restore()` queues a check every `RESTORE_CHECK_INTERVAL` (20 ms), which runs the pass only while the passes are held back, and the first check, request or tick after the end finds it. That handler runs one pass for all replayed changes: it plans, builds and publishes the views, defines `AGENT_SCHEDULER_TASKS` once with every task and starts the estimates. A replayed change is answered as before, by its own update, so the restore does not wait for the pass. The restore of `indigo_driver.c` gives up after 120 s; the agent waits at most `RESTORE_LIMIT` (180 s) whatever `CONFIG` says, logs an error and goes on. A request of a client during the restore is answered at once as usual, its effect on the plan, the views and the decision follows with the pass after the restore.

The load time is set by the restore of `indigo_driver.c`: it waits for the answer to each replayed change and looks again every 1 ms (`CONFIG_RESTORE_POLL_INTERVAL`), so the restore takes at least 1 ms per saved property, whatever the agent does with it.

**After a restart:**

- Finished work is not repeated: DONE, FAILED, EXPIRED and ABORTED tasks keep their state, and the counters are kept.
- A task that was RUNNING when the server stopped is restored as RETRY without consuming a retry.
- Repeat and retry delays are not saved: a RETRY or REPEAT task returns to QUEUED without waiting for the rest of its delay.
- WAITING tasks are restored as QUEUED and re-evaluated.
- Pending urgent tasks submitted through `AGENT_SCHEDULER_URGENT_TASK` are lost. A stored task with `@priority urgent` is kept.
- The scheduler itself always starts stopped. Scheduling resumes only after `START`.
- A save made while the conditions were unsafe counts as an unsafe report at the time of the restore, because the conditions while the server was down are unknown; a `safe` value keeps the time of the latest unsafe report. `START` therefore waits until the conditions have been safe for `SAFE_DELAY` after it, see [Unsafe hold](#unsafe-hold). The hold itself and the standby are not saved.

**Moving tasks between systems.** Clients export a task by reading `AGENT_SCHEDULER_TASK_<id>.TASK` and saving the text to a file, and import one by sending a file's text to `AGENT_SCHEDULER_ADD_TASK`. The configuration file is internal to the agent and is not an exchange format.

## Scheduling

All scheduler work runs on the agent's handler queue, so it is serialised without a lock. Property changes are copied and queued, and the agent never sends a request to another agent while holding a lock. This matters because the Scripting Agent calls into other agents while holding its JavaScript lock. Updates from other agents, such as `SEQUENCE_STATE`, arrive on client threads and are recorded under a small mutex of their own. At shutdown the queue stops first: requests and the periodic scheduling pass are no longer queued, pending ones are dropped, and the agent's client is freed only after the device and its queue are gone.

### Ephemeris grid

Eligibility checks over whole task durations, the setting-soonest score and the night plan all evaluate the sky at many times. Computing the Moon's position at every one of them would be too slow on small computers such as a Raspberry Pi.

The constraint engine therefore works on a grid:

- At every refresh, it computes the Sun and Moon altitudes, the moon illumination and the local sidereal time for the next 48 hours at 5-minute steps (577 points). The 48 hours cover a 24-hour task duration and the 12-hour look-ahead of the score.
- The Sun and Moon positions themselves are computed once per hour and interpolated linearly between. The Moon moves about half a degree per hour, so the interpolation error is far below any limit. The Moon position comes from the coarse ELP2000/82 call, so the Sun and Moon samples take a few milliseconds per refresh instead of most of the build time.
- For each task with `@target`, it computes the target's altitude, airmass and hour angle on the same grid. These values only change when the task is edited, apart from the precession to the date, which is negligible within a night.
- For each task with `@orbit`, it computes the geocentric astrometric position from the orbit every hour (every 12th grid point, 49 samples, `indigocat_orbit_astrometric()` with light time) and interpolates it linearly between them; the altitude, airmass and hour angle then follow as for `@target`. The heliocentric position of the Earth that the samples need is computed once per refresh for all orbit tasks together (`indigo_scheduler_sky_earth_build()`), and only while at least one task has `@orbit`. The interpolation error stays below a few arcseconds for a near-Earth asteroid at 0.05 AU and the position is that of the centre of the Earth, up to about 9 arcseconds off at 1 AU and more for close approaches; the topocentric position is used only at the start of a run, see [Moving targets](#moving-targets). The culmination altitude used by the score and the run quality is the highest one over the samples. The cost per orbit task is about 0.15 ms per refresh on top of a fixed target, and about 0.7 ms per refresh for the shared Earth samples.
- For each task with `@target` or `@twilight`, it also records for every grid point the first point at or after it where a sky constraint fails, with the reason. An interval check is then a single lookup, and the search for the next start skips over a failing stretch in one step instead of testing every start time. The time windows are checked separately, because a nightly window does not depend on the grid.
- The table also records for every grid point the first passing point at or after it, so the search for the next start jumps over a whole failing stretch at once.
- Eligibility, the setting-soonest term and the night plan are lookups in these tables. The time until the constraints of a task stop holding, which the setting-soonest term needs, is a single lookup too for a task with `@target` or a `@twilight` limit: without a time window in the table of failing points, with a window in a table of the first failing five-minute step at or after every grid point, which is built with the other tables. For a task with neither of them it is always the whole 12 hours without a window, and with a window its five-minute steps are checked one by one.
- The night plan remembers for every task the stretch of start times in which it was found unable to start, up to its next possible start, and its nested simulations share it, so a task is not searched again at every simulated decision. A task with a nightly window is searched every time, because its window may open at any minute. The search for the next start in the night plan ends at the end of the plan.
- These shortcuts give exactly the same results as the step-by-step evaluation; the unit test `points_match_reference` in `test_agent_scheduler_sky` compares the next-start search and the time to set, windows included, with the step-by-step reference.

The grid and the task tables are rebuilt when the site coordinates change and every hour. A task's tables are also rebuilt when it is edited. They are built only for the tasks that need them, see [Task limit](#task-limit).


### Scheduler control

The scheduler is controlled by the standard agent properties: `START` is the item of `AGENT_START_PROCESS`, `ABORT`, `GRACEFUL_STOP` and `ABORT_TASK` are the items of `AGENT_ABORT_PROCESS`. As in the other agents, `AGENT_START_PROCESS` shows the process: Busy with `START` on while the scheduler runs, also while a graceful stop is on its way, and `START` off with Ok, or Alert like `AGENT_SCHEDULER_STATE`, once it has stopped. A request that changes nothing, such as `GRACEFUL_STOP` of a stopped scheduler, gets no update. `AGENT_ABORT_PROCESS` is published with `ABORT` on and Busy, then with `ABORT` off: Busy until the aborted scheduler has stopped, then Ok; an `ABORT` of a stopped scheduler, or a `START` before the aborted scheduler has stopped, ends it with Ok at once. While a graceful stop is on its way `AGENT_ABORT_PROCESS` is Busy with `GRACEFUL_STOP` on; `GRACEFUL_STOP` goes off and the property is Ok when the scheduler has stopped or a `START` cancels the graceful stop, and an `ABORT` takes the graceful stop over with `GRACEFUL_STOP` off.

- `START` runs the `STARTUP` hook, then begins scheduling. If the hook fails, the scheduler stops and its state becomes Alert. `START` of a stopped scheduler is refused with Alert while an item of `AGENT_SCHEDULER_HOOKS` names no task, see [Hooks](#hooks). While the conditions are unsafe, or have been safe for less than `SAFE_DELAY`, the start is postponed, see [Unsafe hold](#unsafe-hold).
- `GRACEFUL_STOP` lets the running task finish, then runs the `SHUTDOWN` hook and stops. While an `ABORT` or the stop after a failed hook is on its way, `GRACEFUL_STOP` changes nothing: the scheduler still stops with Alert and the message of that stop, and `GRACEFUL_STOP` stays off.
- `ABORT` aborts the running task as described in [Aborting a sequence](#aborting-a-sequence) and marks it RETRY without consuming a retry. It then runs the `SHUTDOWN` hook and stops. `ABORT` while the scheduler is stopped sets its state to Alert.
- `ABORT_TASK` aborts only the running task, in the same way, and the scheduler goes on: it selects the next task and stays [paused](#pause) when it was paused. The task becomes ABORTED with the message `Task '<name>' aborted, it runs again after a reset or an edit`, keeps its counters and its delay, uses no retry, and is never selected again until `AGENT_SCHEDULER_RESET_TASK` or `RESET_ALL` (which clear the counters) or an edit of its text (which keeps them) makes it QUEUED; a one-off urgent task is kept. The run history records the run `ABORTED`. `AGENT_ABORT_PROCESS` is published with `ABORT_TASK` on and Busy, then with it off and Busy until the task's sequence stopped, then Ok. A run refused by the wrapper because another sequence runs makes the task ABORTED without a history row. `ABORT_TASK` is refused with Alert and a message when the scheduler is not running, no task runs, a hook runs, a sequence started by hand runs, the [unsafe hold](#unsafe-hold) is on, or a stop (preemption, `CONDITIONS`, a delete or an earlier `ABORT_TASK`) already owns the task; a refusal while `AGENT_ABORT_PROCESS` is Busy leaves it Busy. `ABORT` wins: `ABORT` during an `ABORT_TASK` stop turns it into an `ABORT` (the task becomes RETRY and the scheduler stops), both items in one request count as an `ABORT`, and `ABORT_TASK` during an `ABORT` changes nothing. `ABORT_TASK` during a graceful stop aborts the task and the graceful stop continues with the `SHUTDOWN` hook; `AGENT_ABORT_PROCESS` is published with `ABORT_TASK` on, then Busy with `GRACEFUL_STOP` on until the scheduler has stopped.
- When there is at least one task other than a hook task and every such task is DONE, FAILED, EXPIRED or ABORTED, is disabled, has a script error, is unreachable or is deferred by the [project time accounting](#project-time-accounting) and does not wait for the next semester, the scheduler runs the `SHUTDOWN` hook and stops (`scheduler_all_tasks_finished()`). With no tasks at all, or only hook tasks, it keeps running, ready for urgent tasks. A task added or reset, or a deferred task that may start again or now waits for the next semester, before the shutdown hook of this automatic stop starts cancels the stop. After the stop nothing starts until the next `START`, see [Start rule](#start-rule).

### Pause

`AGENT_PAUSE_PROCESS.PAUSE_WAIT` pauses the scheduler, as the Planner Agent and `Sequencer.js` on the Scripting Agent use the standard property. The pause is a flag next to the run phase, not a run phase of its own, so the transition tables are unchanged. It is accepted from `START` to the stop, also while a graceful stop or the unsafe hold is on its way; turning it on while the scheduler is stopped is refused with Alert `The scheduler is not running`. The property is Busy with `PAUSE_WAIT` on while the scheduler is paused and Ok with it off, every answer has a message (`Scheduler paused`, `Scheduler resumed`, `The scheduler is already paused`, `The scheduler is not paused`); it is not saved, and the stop clears it.

- While paused, no task, urgent task or `STARTUP`, `NIGHT_START`, `RESUME`, `IDLE` or `SAFE` hook starts, and the automatic stop waits for the resume. The `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks still start and are never paused. Duration estimates, expiry, the plan, the safety evaluation and the [unsafe hold](#unsafe-hold) go on: the hold aborts a paused run as any other, and its end, which may start the `SAFE` hook, waits for the resume. `AGENT_SCHEDULER_CURRENT.REASON` shows `paused` (the reasons of the unsafe hold while it is unsafe).
- When the pause starts while a task or a hook other than those three runs, and when such a run reaches the running phase while paused, the scheduler sets `AGENT_PAUSE_PROCESS.PAUSE_WAIT` on the configured Scripting Agent: `Sequencer.js` pauses before the next operation of the sequence, also before its end, and forwards `PAUSE_WAIT` to the Imager Agent during a batch. The resume turns it off there and the same run continues. While a task is paused, `REASON` and the task's `REASON` in the task list show `paused`.
- A sequence that ends during the pause, for example aborted on the Scripting Agent, is recorded as usual and the scheduler stays paused. `Sequencer.js` clears its own pause at the end of a sequence and on an abort.
- `GRACEFUL_STOP` lets a paused run finish, which needs the resume, then runs the `SHUTDOWN` hook; with nothing running it runs the `SHUTDOWN` hook and stops at once. `ABORT` aborts a paused run as usual, the `SHUTDOWN` hook runs unpaused and the stop clears the pause. `ABORT_TASK` aborts a paused task and keeps the pause, so the next task waits for the resume.
- An urgent task submitted during the pause waits for the resume, which may then preempt the running task. The [night plan](#night-plan-preview) shows this preemption already during the pause, as if the resume came now.
- `@conditions abort` does not abort a paused run. When its measured sky conditions are still failing at the resume, and have failed for `CONDITIONS_HOLD`, the run is aborted then, see [Sky condition constraints](#sky-condition-constraints).
- A pause set on the Scripting Agent directly by another client is not observed by the scheduler.

### Progress

`AGENT_SCHEDULER_TASK_PROGRESS` shows how far the run in progress, a task or a hook, has come, in its one item `PROGRESS`. It is Busy while the run lasts, from its start to its end, and Ok with 0 when nothing runs.

- The elapsed time is the time since the start of the run in whole seconds, from `run_start`, without the time the run was paused by [AGENT_PAUSE_PROCESS](#pause): it stands still during a pause, also one that begins while the run is starting. The time of an `UNSAFE`, `NIGHT_END` or `SHUTDOWN` hook, which is never paused, always counts.
- The expected duration is `task_duration()`, the `DURATION` of the task list: the `@duration` of the header, otherwise the measured duration of the last successful run, otherwise the estimate, otherwise the default of 60 min, limited to 1 min .. 24 h.
- `PROGRESS = min(99, floor(100 × elapsed / expected))` in whole percent: a run longer than expected stays at 99 until it ends.

The value is computed in `publish_views()` in every pass and published only when the whole percent or the state changes, in the order of [Publishing](#publishing). `PROGRESS` is only as good as the duration estimate or measurement of the task, as it compares the time with the expected duration and does not follow the steps of the sequence: a set or measured duration gives a close figure, an estimate one as good as the estimate, and the default duration only a rough one.

### Hooks

The `STARTUP`, `SHUTDOWN` and `IDLE` hooks name stored tasks.

- A hook task runs outside the state machine. Its constraints, state and counters are not evaluated or changed, so it can run every night. The task list shows it with the flag `hook` (and `disabled` while the task is disabled), the state `HOOK` (`DISABLED` or `ERROR` before it, see [Task states](#task-states)) while its state is QUEUED or WAITING, other states unchanged, no runs and retries, and a priority such as `hook startup`, `hook shutdown` or `hook idle`; a task with `@priority hook` that no hook names shows the priority `hook`.
- A task named as a hook, or with `@priority hook`, is never selected as an ordinary task and does not count when deciding that all tasks have finished. It is not planned in the night plan, never has the flag `unplanned` in the task list, and `DELETE_ALL` keeps it. A task uploaded for use as a hook therefore does not run at once as an ordinary task before it is named in `AGENT_SCHEDULER_HOOKS`; with `@priority hook` it also stays hook-only when it is removed from the hooks. The header does not name the hook role, only `AGENT_SCHEDULER_HOOKS` does. An urgent submission with `@priority hook` is rejected with Alert.
- Hook runs appear in the run history, marked as hooks.
- A hook run does not label the data: no object name, no FITS headers and no folder from `FOLDER` or `PROJECT`; only `@folder <name>` sets the folder, below the project folder when `PROJECT` is on and the hook task has `@project`, see [Observation data](#observation-data).
- A hook that fails is reported by a message. A failed `STARTUP` hook stops the scheduler with Alert; a failed `SHUTDOWN` hook still stops it, with Alert.
- The `SHUTDOWN` hook runs once for every stop: `GRACEFUL_STOP` after the running task, `ABORT` after the running task or startup hook was aborted, and the automatic stop when all tasks finished. It does not run after a `STOP_TIMEOUT`, because the old sequence still occupies the Scripting Agent. When it cannot run because a sequence started by hand occupies the Scripting Agent or `Sequencer.js` is missing, the agent says so in a message and stops without it.
- `START` while the `SHUTDOWN` hook runs cancels the stop: after the hook, the `STARTUP` hook runs again and scheduling continues.
- A hook runs whatever the state of its task; an edit of a hook while it runs takes effect after it ends.
- The `IDLE` hook runs once per idle period, `IDLE_HOOK_DELAY` minutes after the scheduler last found nothing to start. Waiting for the next run of a [VISIBILITY](#strategies) plan is idle time like waiting for a constraint, but the hook does not start while that run starts within `IDLE_HOOK_DELAY` minutes. The same applies with both strategies while tasks are held back for an urgent one. A task that starts begins a new idle period.
- A hook that names no task (possible only for a hook written while the scheduler runs, see [Hooks](#hooks)), or a disabled task (`@enabled no`, also on a task with `@priority hook`), is reported by a message (`The idle hook 'Park' names no task, skipped`, `The idle hook 'Park' is disabled, skipped`) and skipped, and scheduling continues as without that hook. The disabled hook is not planned in the night plan, and an edit to `@enabled yes` makes it run again from the next occasion.

The `STARTUP`, `SHUTDOWN` and `IDLE` hooks follow `START`, the stop and idle periods, not the night. The [night hooks](#night-hooks) run at the start and the end of every night.

Tasks get the [task defaults](#task-defaults), hooks do not. A hook that takes images must set the camera settings it needs itself; the task of the task defaults can also be named as a hook, for example `STARTUP`, where it runs as a complete sequence. The item `DEFAULTS` of `AGENT_SCHEDULER_HOOKS` is not a hook: its task never runs by itself, but it follows the rules of a hook task above, with the priority `hook defaults` in the task list.

### Night hooks

**Motivation.** With the startup, shutdown and idle hooks alone, a scheduler that runs over several nights has no point at which the equipment is prepared for the night or put away in the morning. At dawn the `IDLE` hook usually parks the equipment. The Mount Agent unparks the mount before the next slew, and the dome when dome slaving is enabled, but nothing restores what else a hook switched off, such as the camera cooler, a flat cover or the dome shutter. ACP Scheduler solves this with a startup script every evening and a shutdown script every morning, and N.I.N.A.'s Target Scheduler with instructions run before and after each wait. The night hooks combine both.

**Night limit.** The scheduler gets one night for all tasks. A new switch property `AGENT_SCHEDULER_NIGHT` selects the Sun altitude that bounds it:

| Item | Sun altitude |
|---|---|
| `CIVIL` | below −6° |
| `NAUTICAL` | below −12° (default) |
| `ASTRONOMICAL` | below −18° |

Two new `AGENT_SCHEDULER_SETTINGS` items move its ends:

| Item | Unit | Default | Range | Meaning |
|---|---|---|---|---|
| `NIGHT_START_OFFSET` | min | 0 | −240–240 | Shift of the night start; negative is earlier, for example −30 to start cooling the camera half an hour before the night |
| `NIGHT_END_OFFSET` | min | 0 | −240–240 | Shift of the night end; negative is earlier |

- A night lasts from the time the Sun goes below the limit, plus `NIGHT_START_OFFSET`, until the time it rises above it, plus `NIGHT_END_OFFSET`. The agent samples the Sun's altitude every five minutes from 36 hours before to 36 hours after now, from Sun positions computed once per hour, and interpolates the crossings. It computes the nights again every hour and after a change of the site, the limit or the offsets. A night recomputed with slightly different ends, or for a new site, counts as the same night when the two overlap.
- When the offsets make one night end at or after the start of the next, the two are one night.
- When the Sun does not go below the limit, for example in summer at high latitude with `ASTRONOMICAL`, or the offsets leave no time, there is no night. When the Sun does not rise above the limit, as in polar winter, the night does not end. When a night hook is named, the agent says so in a message after `START`, after a hook is named and whenever this changes.
- The night limit times only the night hooks. It does not constrain tasks: every task keeps its own `@twilight`. A task with `@target` defaults to `@twilight astronomical`; a task without `@target` and without `@twilight` may also run outside the scheduler's night.

**New hooks.** `AGENT_SCHEDULER_HOOKS` gets three more items. Like the current hooks, they name stored tasks:

| Item | When the task runs | Example |
|---|---|---|
| `NIGHT_START` | When the night starts, if the night plan has work for the night; once per night and `START` | cool the camera, open the dome, open the flat cover |
| `NIGHT_END` | When the night ends, if `NIGHT_START` ran in that night; once per night and `START` | park, close the dome, warm up the camera |
| `RESUME` | Before a task that starts while the equipment is in standby, see below | unpark and cool the camera again after the `IDLE` hook |

**Night state and standby.** The agent keeps two flags, which are not visible as properties:

- *Night* says whether `NIGHT_START` has run in the current night. A night start runs `NIGHT_START` and sets the flag, unless the night has no work, see below. A night end runs `NIGHT_END` only when the flag is set, and clears it. On `START` during the night, the night start is handled right after the `STARTUP` hook. A `GRACEFUL_STOP` and `START` within one night therefore runs `NIGHT_START` again, and `NIGHT_END` always follows a `NIGHT_START` of the same night.
- *Standby* says that a hook has put the equipment away and nothing has prepared it since. A named `IDLE` or `NIGHT_END` hook sets it when it runs, whatever its result. A named `RESUME` or `NIGHT_START` hook clears it when it succeeds. Any task start also clears it; the resume hook, when it is named, runs before that start. `START` clears it.

**Rules.**

- **Night hooks never interrupt a task.** They run only when no task runs, at the next decision after the boundary: when the running task ends, or at the next `IDLE_CHECK_INTERVAL` check while the scheduler waits. A task that must stop at dawn does so through its twilight limit (`@twilight`, by default `astronomical` for a task with `@target`) and a duration that fits the night.
- **Nights without work.** At the night start, the agent looks at the [night plan](#night-plan-preview). When it has no task run that starts before the end of the night, `NIGHT_START` does not run, the night flag stays clear, and the agent says so in a message when a night hook is named, also when it is named later in that night: `No task can run tonight, the night start hook is skipped`. The equipment is not prepared, and `NIGHT_END` does not run at the end of that night. When the plan gains a run later in the night, `NIGHT_START` runs at the next decision, and at the latest before that run starts. This covers an uploaded or reset task, an urgent task, or a constraint that clears earlier than forecast. The equipment then gets less lead time than the offset gives, for example for cooling.
- **Order.** At one decision, the agent first runs `NIGHT_END`, then `NIGHT_START`, when they are due. It then selects a task. If it starts one in standby, `RESUME` runs first. If nothing is eligible, the `IDLE` rules apply. A task that runs from before the end of one night until after the start of the next is followed by both night hooks.
- **Idle periods.** `NIGHT_START` and `NIGHT_END` begin a new idle period when they run, as a task start does. `IDLE` does not run in standby. So after `NIGHT_START`, `IDLE` can put the equipment away again while the scheduler waits for the first target. After `NIGHT_END` it does not run during the day.
- **One task, several hooks.** One task may serve several hooks, for example a Park task as `SHUTDOWN`, `NIGHT_END` and `IDLE`. When two hooks that name the same task are due one right after the other, the task runs once. This includes `STARTUP` and `NIGHT_START` on `START` during the night, and `NIGHT_END` and `SHUTDOWN` when `GRACEFUL_STOP` arrives while the night end hook runs. The task list shows the first hook in the order `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE`, `SAFE`.
- **Unnamed hooks.** A night hook item that is empty, or that names no stored task, is skipped; a missing task is reported by a message, as for the current hooks. The night flag changes as if the hook had run, but the standby does not. An empty `NIGHT_START` therefore leaves a standby set by `IDLE` to `RESUME`. Without `RESUME`, a task in standby starts directly. A configuration without the night hooks behaves exactly as before them.
- **Failures.** A failed `NIGHT_START` or `RESUME` leaves the equipment half prepared, for example with the roof open, and the next task would run on equipment that is not ready. The agent therefore runs the `SHUTDOWN` hook and stops with Alert. This differs from a failed `STARTUP`, which stops without `SHUTDOWN` because the scheduler has not started. A failed `NIGHT_END` or `IDLE` is reported by a message and scheduling continues.
- **Stopping.** `GRACEFUL_STOP`, `ABORT` and the automatic stop run only the `SHUTDOWN` hook, also during the night; `NIGHT_END` does not run then.
- **Night plan.** The [night plan](#night-plan-preview) ends at the later of the next sunrise and the end of the scheduler's night. `NIGHT_START` and `NIGHT_END` appear in it at their expected times, marked as hooks; on a night without work, neither appears. The simulation reserves their [duration](#task-duration) like a run. A night hook that names the task of the running hook and is due when that hook is expected to end is not planned again, nor is a night hook due now that names the task that has just run as the previous hook, for example `NIGHT_START` after `STARTUP` of the same task on `START` during the night, because the task runs once, see **One task, several hooks**; the first run then starts right after that hook. `RESUME` depends on idle periods that the plan does not forecast, so it is shown only while it runs, like the other hooks that the plan does not forecast (`STARTUP`, `SHUTDOWN` and `IDLE`). The plan is also recomputed after a change of `AGENT_SCHEDULER_NIGHT` or `AGENT_SCHEDULER_HOOKS`.
- **History.** Night hook runs are recorded in the [run history](#run-history) and marked as hooks, like the current hooks.
- **Persistence.** `AGENT_SCHEDULER_NIGHT`, the offsets and the hook items are saved, see [Persistence](#persistence). The night and standby flags are not saved: the scheduler starts stopped after a restart, and `START` sets them again.

**Example.** An observatory that cools the camera and opens the roof half an hour before nautical dusk, parks when clouds come and closes at dawn:

```
AGENT_SCHEDULER_NIGHT.NAUTICAL = ON
AGENT_SCHEDULER_SETTINGS.NIGHT_START_OFFSET = -30
AGENT_SCHEDULER_HOOKS: NIGHT_START = Evening, RESUME = Evening, IDLE = Park, NIGHT_END = Morning, SHUTDOWN = Morning
```

`Evening` cools the camera, opens the roof and unparks; `Park` parks the mount; `Morning` parks, closes the roof and warms the camera up.

### Unsafe hold

**Safety.** The agent observes the light property `AGENT_AUX_SAFETY` of the Auxiliary Agent named in `AGENT_SCHEDULER_AGENTS.AUX` (default "Auxiliary Agent") all the time, also while it is stopped. Only the light of its item `SAFE` counts, not the property state: Ok is safe and Alert is unsafe. The information is missing when the Auxiliary Agent or the property is absent, or when the light is Idle (no information) or Busy. The switch `AGENT_SCHEDULER_SAFETY_MISSING` decides how missing information counts: as safe (`SAFE`, the default, so a setup without the Auxiliary Agent behaves as before) or as unsafe (`UNSAFE`). The Auxiliary Agent computes `AGENT_AUX_SAFETY` from `AUX_WEATHER_SAFETY` of the aux devices selected in its `FILTER_AUX_1_LIST` to `FILTER_AUX_4_LIST`, see the Auxiliary agent section of [PROPERTIES.md](../../../indigo_docs/PROPERTIES.md#auxiliary-agent); until a weather source is selected, and again after every source is lost, its light is Idle, so `AGENT_SCHEDULER_SAFETY_MISSING` decides, and with `UNSAFE` the scheduler holds until a source reports safe conditions. The agent keeps the time of the latest unsafe report. Every update with an Alert light counts, also one that reverts to Ok before the agent's next evaluation half a second later. Missing information counted as unsafe is an unsafe report only after the light has been Ok or Alert once since the agent attached. Before that, for example right after a server restart while the Auxiliary Agent is still Idle, or while it is not loaded yet, the agent holds, but does not refresh the time of the latest unsafe report and keeps the saved safety state when it saves; the first Ok then ends the wait at once, while a saved unsafe state still counts until the restart.

**Hooks.** `AGENT_SCHEDULER_HOOKS` gets two more items, which name stored tasks like the other hooks:

| Item | When the task runs | Example |
|---|---|---|
| `UNSAFE` | Once per hold, after everything that ran has been aborted | park, close the roof, close the flat cover |
| `SAFE` | When the hold ends in the night with work to do | open the roof, unpark, cool the camera again |

**Entering the hold.** When the conditions become unsafe while the scheduler runs, it enters the unsafe hold at once, without debounce, and says so (`Unsafe conditions, the scheduler holds`, or `No safety information, treated as unsafe, the scheduler holds`):

- A running task is aborted as described in [Aborting a sequence](#aborting-a-sequence), also an urgent task. Its history entry has the result `unsafe` and the reason `unsafe conditions`. Its `@preempted` key applies as after a preemption: with `retry`, the default, it returns to RETRY without consuming a retry and without a retry delay, and a one-off urgent task stays in the list and runs after the hold, subject to its window; with `fail` it becomes FAILED (`Task '<name>' aborted by unsafe conditions and failed`), and a one-off urgent task leaves the list and is counted in `URGENT_FAILED`. A preemption in progress is recorded as unsafe instead of preempted, with the same `@preempted` rules.
- A running `STARTUP`, `NIGHT_START`, `IDLE`, `RESUME` or `SAFE` hook is aborted, with the result `unsafe`; this is not a hook failure. An interrupted `STARTUP` hook runs again after the hold, an interrupted `NIGHT_START` hook does not, because the night counts as started, and the `SAFE` or `RESUME` hook prepares the equipment instead. A running `SHUTDOWN`, `NIGHT_END` or `UNSAFE` hook finishes.
- A sequence started by hand that runs when the hold begins is aborted (`A sequence started by hand was aborted by unsafe conditions`), without a history entry. A sequence started by hand during the hold is left alone, since it may be the operator closing the roof; the `UNSAFE` hook waits for it with the reason `another sequence is running`.
- Then the `UNSAFE` hook runs, once per hold. When it names a task that has just run successfully as the previous hook, for example `NIGHT_END`, the task does not run again.

**During the hold** no task, urgent task, `STARTUP`, `NIGHT_START`, `RESUME` or `IDLE` hook starts, and the automatic stop waits for the end of the hold. The `NIGHT_END` hook still runs at the night end when the night has started; a night that starts during the hold is decided after it. Duration estimates, expiry and the night plan continue. `AGENT_SCHEDULER_CURRENT.REASON` shows `unsafe conditions`, `no safety information, treated as unsafe`, or, once the conditions are safe again, `unsafe hold ends in <n> min`. `GRACEFUL_STOP`, `ABORT` and the automatic stop work as usual and run the `SHUTDOWN` hook; the `UNSAFE` hook is then not started. Every unsafe report, including a short one, restarts the delay; a report during the `UNSAFE` hook only moves the delay.

**Ending the hold.** The hold ends at a decision once the conditions have been safe for `SAFE_DELAY` minutes without interruption:

- During the scheduler's night with work to do (an eligible task, or a planned run before the night ends; without a known site the whole time counts as night, so a run planned within the next 24 hours counts), the `SAFE` hook runs (`Safe conditions, the unsafe hold ends`). When it succeeds, the standby ends and normal selection resumes; a night start that passed during the hold runs its `NIGHT_START` hook next, once when both items name one task.
- Otherwise, outside the night, without work, or with `SAFE` empty or naming no task (reported by a message), the `SAFE` hook does not run. The hold is lifted into standby (`Safe conditions, the unsafe hold ends, the scheduler continues in standby`), so the `NIGHT_START` or `RESUME` hook prepares the equipment when it is needed; without `RESUME`, a task in standby starts directly.
- When the `STARTUP` hook has not run yet, `Safe conditions, the scheduler starts` is said, and the `STARTUP` hook prepares instead of the `SAFE` hook.

**Postponed start.** `START` while the conditions are unsafe, or have been safe for less than `SAFE_DELAY`, starts the scheduler in a hold: its state is Busy with the message `Unsafe conditions, the start waits for safe conditions`, and the `STARTUP` hook and the first tasks wait until the conditions have been safe for `SAFE_DELAY`. No `UNSAFE` hook runs for it, because this start has prepared nothing. The time of the latest unsafe report is kept while the scheduler is stopped and across a restart, see [Persistence](#persistence).

**Failures.** A failed `UNSAFE` hook stops the scheduler with Alert (`The unsafe hook failed, the scheduler stopped`), after the `SHUTDOWN` hook. A failed `SAFE` hook does the same (`The safe hook failed, the scheduler stopped`), as a failed `RESUME` hook does. An `UNSAFE` or `SAFE` item that names no task or a disabled task is reported by a message and skipped, which is not a failure. A `SAFE` hook interrupted by a new unsafe report starts a new hold with its own `UNSAFE` hook.

**Night plan.** During the hold, no task run is planned before the earliest end of the hold: `SAFE_DELAY` after the latest unsafe report, or after now while the conditions are unsafe. A running `UNSAFE` hook is the Busy first item; `UNSAFE` and `SAFE` are not forecast otherwise.

**Remote agents.** The observed agent is the one named in `AGENT_SCHEDULER_AGENTS.AUX`, by default the local "Auxiliary Agent". An Auxiliary Agent on another server is used when that item names it with its host suffix, for example `Auxiliary Agent @ obs2`; one that the item does not name is not observed, see [Agent configuration](#agent-configuration).

### Sky condition constraints

Phases 9a and 9b of [Implementation phases](#implementation-phases) are implemented: `@transparency`, `@sky`, `@seeing` and `@conditions`.

**Motivation.** The constraints of [Header keys](#header-keys) depend only on the ephemeris: they are known in advance for every night. A run can still be wasted by thin clouds, a sky brightened by city light or haze, or poor seeing. Professional schedulers therefore also constrain the measured conditions:

- **ESO VLT service mode:** an observation block names limits on image quality, transparency (photometric, clear, thin cirrus, thick cirrus), the Moon, the turbulence category and the precipitable water vapour.
- **Gemini queue:** each observation names a percentile bin for image quality, cloud cover, sky background and water vapour, and the queue takes the observations whose bins the current conditions meet.
- **SALT and CFHT queues** select from the queue by the current seeing, transparency and sky brightness, with the night astronomer in the loop.
- **LCO** requests carry an airmass and a lunar limit and run only where a site reports usable weather.
- **Rubin and ZTF** rank pointings by the expected depth, which they compute from the seeing, the sky brightness and the cloud cover.
- **N.I.N.A. Target Scheduler** grades every frame after it is taken and counts only the accepted frames; **Voyager RoboTarget** can require a minimum sky quality (SQM).

They share these principles, which this design follows:

- Quality is separate from safety. A quality limit decides which task runs; only safety parks or closes the equipment.
- A constraint is an upper limit in ordered categories: a task that needs clear sky also runs in photometric sky.
- A seeing limit refers to the target: the zenith seeing of the station is scaled by X^0.6, where X is the airmass of the target, as Rubin and ESO do.
- Measured conditions are not a forecast. The scheduler assumes that the current conditions persist (persistence assumption) and plans again when they change category.
- A reading must be stable before it counts (hysteresis), and an old reading counts as missing.
- Each task chooses what happens when the conditions deteriorate during its run.

**Keys.** Four header keys, all optional:

| Key | Syntax | Meaning | Default |
|---|---|---|---|
| `@transparency` | `photometric` \| `clear` \| `cirrus` \| `any` | The worst transparency the task accepts. The levels are ordered from best to worst, and a level accepts every better level: `clear` accepts photometric and clear sky, `any` accepts every sky the safety allows | `clear` |
| `@sky` | `> mag` | Minimum measured sky brightness in mag/arcsec², 0–25, from `SKY_BRIGHTNESS` of `AUX_WEATHER` (an SQM, measured at the zenith). A missing reading passes | off |
| `@seeing` | `< arcsec` | Maximum seeing FWHM in arcseconds, 0–5, from `SEEING` of `AUX_WEATHER`, scaled to the airmass of the task's target, see Seeing at the target below. A missing reading passes | off |
| `@conditions` | `continue` \| `abort` | What happens when a measured constraint of the task fails during its run | `continue` |

- `@priority hook` rejects all four keys, like the other constraints.
- `@sky` and `@seeing` have no default value: a key that is not given is off, and a given key applies its value, for example `@sky > 20.5` or `@seeing < 1.5`.
- `@seeing` does not require `@target`: a task without `@target` compares the zenith seeing as reported.
- There is no `@wind` and no `@humidity`. Wind and dew are safety matters and stay with the [unsafe hold](#unsafe-hold).

**Transparency.** The transparency comes only from `AUX_CLOUD` of the Auxiliary Agent, which combines `AUX_CLOUD` of the aux devices selected in it; the light shows the current level of the cloud sensors. Its levels are, best first, `PHOTOMETRIC`, `CLEAR`, `CLOUDY` (labelled "Cloudy (cirrus)") and `OVERCAST`, classified by `AUX_CLOUD_THRESHOLDS` in the device's units, which the aux base class keeps in the order `PHOTOMETRIC` < `CLEAR` < `CLOUDY`, see the Auxiliary properties section of [PROPERTIES.md](../../../indigo_docs/PROPERTIES.md#auxiliary-properties):

| `AUX_CLOUD` | Transparency | Accepted by |
|---|---|---|
| no data: no sensor, all lights Idle, or a stale reading | clear (assumed) | `clear`, `cirrus`, `any` |
| `PHOTOMETRIC` | photometric | `photometric`, `clear`, `cirrus`, `any` |
| `CLEAR` | clear | `clear`, `cirrus`, `any` |
| `CLOUDY` | cirrus | `cirrus`, `any` |
| `OVERCAST` | worse than cirrus | `any` |

`photometric` needs a cloud sensor that reports photometric sky: the `PHOTOMETRIC` level of `AUX_CLOUD`, set by the `PHOTOMETRIC` threshold of `AUX_CLOUD_THRESHOLDS`, available in `indigo_aux_cloudwatcher`, `indigo_aux_skyalert` and the Weather Station Simulator of `indigo_aux_simulator`.

Missing data is assumed clear, not photometric.

**Consequences of the default.** The default `clear` and the assumption that missing data is clear have these effects:

- Without a cloud sensor nothing changes: every task without the keys runs as today.
- With a cloud sensor, a task without `@transparency` waits while the sky is `CLOUDY` or `OVERCAST`. A task that should run through thin clouds needs `@transparency cirrus` or `any`.
- A `photometric` task runs only while a cloud sensor reports `PHOTOMETRIC`; without a cloud sensor it never runs. Its reason is `transparency: no data, assumed clear` while there is no reading, and `transparency: <level>, task requires photometric`, for example `transparency: clear, task requires photometric`, while a cloud sensor reports a level.

**Data path.** The Auxiliary Agent publishes `AUX_CLOUD` and `AUX_WEATHER` next to `AGENT_AUX_SAFETY`, combined from the aux devices selected in its `FILTER_AUX_1_LIST` to `FILTER_AUX_4_LIST`, see the Auxiliary agent section of [PROPERTIES.md](../../../indigo_docs/PROPERTIES.md#auxiliary-agent): `AUX_CLOUD` is the worst level of the sources, and `AUX_WEATHER` is the union of their readings, with the lowest `SKY_BRIGHTNESS` (the brightest sky) and the highest `SEEING` (the worst seeing) of the sources. The scheduler observes only these two properties of the agent named in `AGENT_SCHEDULER_AGENTS.AUX`, never the aux devices themselves: the transparency from `AUX_CLOUD`, and the sky brightness and the seeing from `SKY_BRIGHTNESS` and `SEEING` (FWHM in arcseconds, the standard item of a seeing monitor) of `AUX_WEATHER`. All measured conditions come from these two properties; the scheduler does not measure the conditions in the frames of the imager. `AUX_WEATHER` is not defined while no selected device reports it, which counts as a missing reading. The Weather Station Simulator of `indigo_aux_simulator` reports all four `AUX_CLOUD` levels, `SKY_BRIGHTNESS` and `SEEING` of `AUX_WEATHER`, set through `X_SIMULATION_PARAMETERS`, and can serve as the source in tests.

**Seeing at the target.** The scheduler assumes that `SEEING` of `AUX_WEATHER` is the seeing at the zenith, as reported by the seeing station. At every decision it is scaled to the airmass of the task's target at that time, `FWHM_target = SEEING × X_target^0.6`, where `X_target` is the same airmass that the scheduler computes for `@airmass`. `@seeing` compares `FWHM_target` with its limit. A target low in the sky therefore needs better seeing than one near the zenith. A task without `@target` compares `SEEING` as is. A missing reading passes.

**Eligibility.** The measured constraints are checked at the decision, against the readings of now, not over the whole `@duration` like the sky constraints, because a measurement says nothing about the next hours. They are not part of the [sky grid](#ephemeris-grid) or of the table of failing points of a task. Step 3 of the [selection](#selection) adds them to the constraints that must hold. A measured constraint is on or off: a task meets it or waits, and the score has no term for the measured conditions.

- A reading meets a limit only after it has met it without interruption for `CONDITIONS_HOLD` minutes. Until then the task waits with the reason `conditions hold <n> min`.
- A reading older than `CONDITIONS_STALE` minutes counts as missing: a missing transparency is clear, a missing sky brightness or seeing passes.

**Readings and their age.** A reading is valid while its property is defined and not Alert, with a level lit Ok in `AUX_CLOUD` and with the item in `AUX_WEATHER`; the Auxiliary Agent sets Alert when its sources are stale or lost. It publishes a combined property only when it changes, so a valid reading is current however long ago its value changed. When a reading stops being valid, because its property goes Alert, loses its item or lit level or is deleted, or the Auxiliary Agent goes away or is replaced in `AGENT_SCHEDULER_AGENTS.AUX`, the scheduler keeps its last valid value, and the age of the reading counts from the last pass at which it was valid; it counts as missing once the age exceeds `CONDITIONS_STALE`. `AUX_WEATHER` in Alert makes both of its readings invalid, also when one of them still comes from a fresh source, because the property state does not say which value is stale. The readings and the verdicts of the tasks are not saved.

**Verdict and hold.** At every pass, every 0.5 s and also while the scheduler is stopped, the agent evaluates the measured constraints of every task that is neither a hook nor finished (`step_conditions`); a task with `@transparency any` and without `@sky` and `@seeing` always passes. The client callbacks keep the worst value of each reading between two passes, and a failure of the worst values counts as a failure at the pass, so a dip shorter than a pass restarts the hold. A failure counts at once. A task that has passed since before the first reading, for example without a cloud sensor, after a restart or when it is added while the conditions are met, needs no hold; the hold starts when a task that failed passes again. A changed verdict makes a decision due; a task whose hold ends is selected at the next check, at most `IDLE_CHECK_INTERVAL` later. Urgent tasks wait for their measured constraints like any other task.

**Night plan.** The [night plan](#night-plan-preview) applies the persistence assumption: it evaluates the measured constraints with the current readings at every simulated decision, with the current zenith seeing scaled to the airmass of each target at the simulated time. The plan is computed again when a condition changes category, after `CONDITIONS_HOLD`: the transparency changes level, the sky brightness crosses a limit of a stored task, or the seeing scaled to the target of a stored task crosses its limit. The [lookahead](#selection) count of runnable nights ignores the measured constraints, because they cannot be known for the coming nights.

In the plan (`scheduler_plan_input()`, `indigo_scheduler_plan*()`):

- A task whose transparency or sky brightness fails now, whose seeing fails without `@target`, or whose zenith seeing fails at every altitude (`(limit / SEEING)^(1/0.6)` below airmass 1) has no run in the plan; it has the flag `unplanned` with the failure as its reason.
- The seeing of a task with `@target` limits the airmass of the target at the start of each run to `(limit / SEEING)^(1/0.6)`; the simulation advances in the five-minute steps of the sky grid until a start meets it, and VISIBILITY checks it at every start minute it considers.
- A task whose constraints pass but have passed for less than `CONDITIONS_HOLD` starts no earlier than the end of the hold; one that fails now, which can be only its scaled seeing, starts no earlier than `CONDITIONS_HOLD` from now.

The replanning trigger: every task keeps the verdict at now (failing or passing) with which the last plan was made. When its verdict has differed from that for `CONDITIONS_HOLD` without interruption, the plan is computed again as after a change of its inputs, so a kept VISIBILITY plan is replaced (`scheduler_track_conditions()`). This covers a new transparency level and a sky brightness that crosses the limit of a task. For `@seeing` with `@target` the verdict is that of the seeing scaled to the airmass of the target now, so the plan is also computed again when a rising or setting target crosses the limit under an unchanged zenith seeing, once per crossing. COMPACT plans again at every `IDLE_CHECK_INTERVAL` anyway; for it the trigger only makes sure that the plan follows.

**Waiting reasons.** A task that fails a measured constraint is WAITING, and the `REASON` column of its row says why, after the reasons of [Waiting reasons](#waiting-reasons); one that the plan leaves out, see above, also has the flag `unplanned` with the same reason. The readings are formatted to one decimal and the limits as given, for example:

- `transparency: cirrus, task requires clear`
- `transparency: no data, assumed clear`, for a `photometric` task without a reading
- `transparency: clear, task requires photometric`, for a `photometric` task while the cloud sensor reports `CLEAR`
- `sky 19.6 below 20.8 mag/arcsec2`
- `seeing 3.1" above 2.5"`
- `conditions hold 4 min`

**Settings.** `AGENT_SCHEDULER_SETTINGS` has two items for them:

| Item | Unit | Default | Range | Meaning |
|---|---|---|---|---|
| `CONDITIONS_HOLD` | min | 10 | 0–60, step 0.1 | Time a reading must meet a limit without interruption before it counts, also before the night plan follows a change of category and before a run with `@conditions abort` is aborted |
| `CONDITIONS_STALE` | min | 10 | 1–120 | Age after which a reading counts as missing |

**During a run.** `@conditions` decides what happens when a measured constraint of the running task fails:

- `continue`, the default, keeps the behaviour of today: the run goes on, and limits inside the run remain the body's job.
- `abort` aborts the run like a [preemption](#urgent-preemption), and `@preempted` decides whether the task is retried or failed. The run is aborted only after the constraint has failed without interruption for `CONDITIONS_HOLD` minutes, the same hold as at a decision.

The check is made at every pass while the run is in its running phase and the scheduler is not [paused](#pause); a paused run is aborted at the resume when the failure still lasts. The agent says `Task '<name>' fails its sky conditions, <reason>, the run is aborted` and stops the run with the stop reason `PREEMPT`; the history records it `PREEMPTED` with the failed condition as its reason. The end of the stop is the task transition `CONDITIONS` (`scheduler_task_finish_conditions()`): the task becomes RETRY after its `@retry after` delay without a used retry (`Task '<name>' aborted by the sky conditions, it will be retried`) or FAILED with `@preempted fail` (`Task '<name>' aborted by the sky conditions and failed`). It then waits for its conditions like any other task. Urgent tasks are aborted by their own `@conditions abort` like the other tasks: a one-off urgent task retried stays in the list and runs again when its conditions are met, one that fails leaves the list and is counted in `URGENT_FAILED`, as after the unsafe hold. An `ABORT`, a delete or the unsafe hold during the stop takes it over as during a preemption.

Grading a run by the conditions measured during it, so that a run outside the limits does not count toward `@repeat`, is a possible later extension. So is the predicted sky brightness of the Moon (Krisciunas–Schaefer model) in the sky grid, so that `@sky` could be planned like the sky constraints. It is not needed now: `@moon` and `@illumination` already plan the Moon in advance, and `@sky` is the measured check at the decision. Without the prediction, `@sky` follows the persistence assumption: around moonrise a planned `@sky` task waits and the plan is made again, around moonset a task is planned only once the sky is dark.

**Safety stays separate.** Quality limits never park the mount or close the roof, and they never start the `UNSAFE` or `SAFE` hook. When no task meets its limits, nothing is eligible, and the `IDLE` hook runs after `IDLE_HOOK_DELAY` as for any other wait. Clouds that make observing unsafe remain the job of `AGENT_AUX_SAFETY` and the [unsafe hold](#unsafe-hold).

**Phases.**

1. Phase 9a, implemented: `@transparency` and `@sky` from `AUX_CLOUD` and `AUX_WEATHER` of the Auxiliary Agent, `@conditions` with `continue` and `abort`, `CONDITIONS_HOLD` and `CONDITIONS_STALE`.
2. Phase 9b, implemented: `@seeing` from `SEEING` of `AUX_WEATHER` of the Auxiliary Agent, scaled to the airmass of the target.

**Examples.** Only the headers are shown; the body is an ordinary sequence.

Photometry of standard stars, which needs photometric sky, reported by a cloud sensor as `PHOTOMETRIC` of `AUX_CLOUD`:

```js
// @task          SA 98 photometry
// @priority      high 50
// @target        06:52:00 -00:20:00
// @airmass       < 1.5
// @transparency  photometric
// @seeing        < 3
// @conditions    abort
// @preempted     retry
```

Narrowband nebula, which tolerates moonlight and thin clouds:

```js
// @task          NGC 7000 Ha OIII
// @target        20:59:17 +44:31:44
// @altitude      > 30
// @transparency  cirrus
```

Broadband galaxy, which needs clear, dark sky and good seeing:

```js
// @task          M51 LRGB
// @target        13:29:52.7 +47:11:43
// @altitude      > 40
// @moon          > 60 width 7
// @transparency  clear
// @sky           > 20.5
// @seeing        < 2.5
// @conditions    abort
```

### When a decision is made

While no task is running, the agent selects the next task:

- after the previous task ends;
- after a task is uploaded, edited, enabled or reset;
- on `START`;
- every `IDLE_CHECK_INTERVAL` while it waits for constraints.

While a task is running, the agent checks every `IDLE_CHECK_INTERVAL` whether an urgent task is pending and eligible, see [Urgent preemption](#urgent-preemption), and at every pass whether a task with `@conditions abort` has failed its measured sky conditions for `CONDITIONS_HOLD`, see [Sky condition constraints](#sky-condition-constraints). It makes no other scheduling decisions. Limits such as the target setting below the horizon are kept by the header constraints, which must hold until the expected end of the run; checkpoint steps in the body are not recommended, see [Task duration](#task-duration).

In the code every decision is made by one pass of the agent's handler, see [The decision point](#the-decision-point).

### Selection

At every decision the agent goes through the following steps. The [night plan](#night-plan-preview) applies the same steps at every simulated decision, through the same functions in `indigo_agent_scheduler_plan.c`.

1. **Delays.** RETRY and REPEAT tasks whose delay has elapsed return to QUEUED.
2. **Expiry.** Tasks whose absolute `@window` end has passed become EXPIRED, also when some of their `@repeat` runs completed. The task list and the run history show how many runs succeeded.
3. **Eligibility.** A QUEUED or WAITING task is eligible when all its constraints hold over the whole interval from now to now + `@duration`. The interval is sampled every five minutes and at its end. The measured [sky condition constraints](#sky-condition-constraints) are checked after them, at now only. A task that is not eligible becomes WAITING. Eligibility alone decides whether a task can run; the score below only orders the eligible tasks.
   With the [project time accounting](#project-time-accounting) on, a task that is not a hook is eligible only when the accounting lets it start; a deferred task is QUEUED and not considered further, also when it is urgent.
4. **Urgent tasks first.** Eligible urgent tasks run in the order they were submitted. They never wait for a planned run.
5. **Urgent starts kept free.** When no urgent task is eligible, a task without urgency starts only when its expected end, now + `@duration`, is not later than the first forecast start of an urgent task (`indigo_scheduler_run_interrupted()`); a run that ends exactly then is allowed, there is no margin. The forecast start (`indigo_scheduler_next_start()`) is the first time from now, after the repeat or retry delay and the `CONDITIONS_HOLD`, at which the constraints of the urgent task hold over its whole duration, computed from the same input as the night plan. Only urgent tasks that can run count: enabled, reachable, without a script error, with runs left, not a hook and not blocked by the measured sky conditions, which are assumed to persist. A task held back becomes WAITING with the reason `would be interrupted by <urgent task> at HH:MM UTC`. A shorter task that ends in time is selected instead. When nothing else can start, the scheduler stays idle, `REASON` is the name of the best task held back with its reason, and the next check comes at the urgent start.
6. **Estimates.** While the duration of a task is still being estimated, no other task without urgency starts, because the waiting task may outrank it.
7. **Score.** The other eligible tasks that are not held back are ranked by:

   ```
   score = class_base + level + SETTING_WEIGHT * setting + ALTITUDE_WEIGHT * altitude + LOOKAHEAD_WEIGHT * lookahead
   ```

   - `class_base` is 2000 for `high`, 1000 for `normal` and 0 for `low`. The class is compared first (`indigo_scheduler_score_better()`), so any high task outranks any normal task whatever the other terms, which add at most 1300 with weights of at most 4. Without the lookahead term they add at most 900, so the scores alone give the same order.
   - `level` is the `@priority` level, 0–100.
   - `setting` is `100 * (1 − min(T, 12 h) / 12 h)`, where T is the time until the task's constraints stop holding. It favours tasks that become unobservable soonest.
   - `lookahead` is `100 / max(1, N)`, where N is the number of runnable nights left (`indigo_scheduler_lookahead_count()`) among the next `LOOKAHEAD_NIGHTS` nights, counting the current one. A *runnable night* of a task is a night in which at least one full run of the task can start in the dark with all its constraints met for the whole run: altitude or airmass (`@altitude`/`@airmass`), hour angle (`@ha`), twilight (`@twilight`), Moon (`@moon`/`@illumination`), nightly window, `@window` and the altitude limits (`MIN_ALTITUDE`/`MAX_ALTITUDE`). A night is the stretch from one local mean noon (at the site's longitude) to the next. The count uses a 30-minute grid: a night counts when `duration / 30 min` (at least 1) consecutive grid points pass every constraint, the first of them in that night with the Sun below the horizon at it or at the grid point before it. A run that is eligible at any start, also between grid points, contains that many passing grid points, so the count errs on the loose side: it never misses a night in which the exact check of the scheduler finds a start in the dark, except for a run shorter than 30 minutes whose whole constraint span falls between two grid points, and it may count a night whose constraints hold for up to an hour less than the duration; with `@twilight none` it may also count a night whose run can start only up to 30 minutes after sunrise. A task with one runnable night left, or none found on the coarse grid, gets 100, one that can run on all 30 nights 3.3. It favours the tasks whose chances run out soonest. It is 0 without `@target` and while the site is unknown. The counts are cached with the sky data of the tasks: they are made again at the hourly rebuild of the sky grid, when the site, the altitude limits or `LOOKAHEAD_NIGHTS` change and when a task is uploaded or edited, with the duration known then, never at a decision. The Sun and the Moon for the count are computed every 3 hours on the 30-minute grid and interpolated (`indigo_scheduler_lookahead_build()`).
   - `altitude` is `100 * max(0, alt_now) / alt_transit`, clamped to 0–100, where `alt_now` is the target altitude at the current time and `alt_transit = 90 − |latitude − declination|` is its altitude at upper culmination. It is 100 at transit and lower on either side, so every target scores best near its own transit, whatever its declination. It is 0 without `@target` or when the target never rises. A 0 only means no bonus: whether a task can run is decided by its constraints (eligibility), so an eligible task with a 0 altitude term, such as one without `@target`, still runs when it scores highest or is the only eligible task.

   Ties go to the task higher in the list.

   The score has no aging term: nothing grows for a task that keeps waiting. When the tasks need more dark time than the nights give, a task that loses at every start gets no runs at all. An example is a high-declination target past the meridian at dusk next to lower-declination targets at the same RA, which set sooner and have higher relative altitude. Its `@priority` must be raised for it to run. The season simulation of `indigo_test/benchmark/bench_scheduler_plan.c` reports such tasks as `no run`.
8. **Strategy.** With `COMPACT`, the default, the best task starts. The selection is then greedy: it never leaves the equipment idle while a task is eligible and not held back, and the score only compares the tasks that are eligible at the same moment. A lone task starts as soon as it is eligible, however far it is from its culmination. With `VISIBILITY` the first run of the night plan starts at its planned time, see [Strategies](#strategies); until then the tasks stay QUEUED, `PLANNED` in the task list.
9. **Run.** The agent starts the selected task and waits until it ends.
   - Success: the run counter increases. The task becomes DONE or REPEAT.
   - Failure: the task becomes RETRY while retries remain, otherwise FAILED.
10. **Nothing to start.** When nothing is eligible, the eligible tasks are held back for an urgent one, or the VISIBILITY plan waits for its next run, the agent publishes `REASON`; when the tasks only wait for their constraints it names the next task run of the night plan, or says that no task can run tonight, and each WAITING task has its own reason in the task list. After `IDLE_HOOK_DELAY` minutes it runs the `IDLE` hook, for example to park the mount and close the dome, unless the equipment is already in [standby](#night-hooks).

### Strategies

`AGENT_SCHEDULER_STRATEGY` selects how the selection of step 8 chooses among the eligible tasks. It is a switch, one of many, saved with the configuration. A change takes effect at the next decision and does not stop a running task.

**Motivation.** The greedy selection fills the night from dusk. When the queue is shorter than the night, every task still runs back to back from dusk, often hours before its culmination, and the equipment is idle for the rest of the night. VISIBILITY plans the whole night first and moves the runs to the times where their targets stand highest, waiting where that gains more than it costs.

**COMPACT** (the default) is the greedy selection: the best eligible task starts at once, and the night plan is the greedy simulation of the [night plan preview](#night-plan-preview). It never leaves the equipment idle while a task can run, except to keep the start of an urgent task free.

**VISIBILITY** computes a night plan with `indigo_scheduler_plan_visibility()` and follows it: at a decision, the first planned task run that is not running starts at its planned time.

**Quality of a run.** The quality `q(X, s)` of task X started at time s is the mean relative altitude over the run: the mean of `100 * max(0, alt) / alt_transit`, each clamped to 0–100, over the grid points s, s + 5 min, … up to s + `@duration` (`indigo_scheduler_run_quality()`). A task without `@target`, or with a target that never rises, has quality 0.

**Objective.** The plan maximises the summed quality weighted by the run duration, `J = Σ (q(X, s) + b(X)) × d / 3600` (percent × hours), over the planned runs that are not running, less the cost of the [meridian flips](#meridian-flips) of the runs that are not urgent. `b(X)` is the lookahead term of the task, `LOOKAHEAD_WEIGHT * lookahead` of the [score](#selection), added as quality points to every run of the task. It is the same at every start, so it does not move runs; it decides which runs fill the night when not all fit, in favour of the tasks with the fewest runnable nights left. It changes neither the rule that a plan with more task runs wins nor the fallback to COMPACT, which compare run counts first, so VISIBILITY still never plans fewer runs than COMPACT. With `LOOKAHEAD_WEIGHT` 0 every value is the same as without it, bit for bit. Between two plans, more task runs is better, then a higher `J`; on a tie (a difference of at most 10⁻⁶) the earlier candidate of the search wins, the previous plan first. The previous plan is kept unless a plan with more task runs is found: a higher `J` alone does not replace it, see the algorithm.

**Constraints.** A plan is a run order with a start for every run within `[t0, end)`, where `t0` is now or the end of the running task or hook, and `end` is the end of the night plan. The dynamic programme places the starts on whole UTC minutes, which windows and the sky grid share, from `t0` rounded up to the minute; a run placed less than a minute after `t0` or the end of the previous run or hook starts at `t0` or that end instead, when all its constraints still hold there and its [meridian flip](#meridian-flips) cost does not rise, so the plan starts at once like COMPACT and no time is lost between runs. A run that waits for a better start starts on a whole minute. It is feasible when:

1. every run is eligible over its whole duration (`indigo_scheduler_points_ok()`: `@window`, nightly windows, `@ha`, `@twilight`, `@altitude`, the Moon) and starts before `end`;
2. runs do not overlap; a hook due after the start of a run and up to the start of the next one runs after the first one ends and delays the next one, as in the greedy simulation, so a run delays a hook and is never blocked by it;
3. the first run of a task starts at or after its repeat or retry delay, and after the running run of the same task;
4. two runs of a task keep the repeat spacing `@repeat … every`, also when other runs lie between them;
5. runs of urgent tasks keep their COMPACT start, or start at the end of the run or hook before them when that is later;
6. no other run is in progress at the forecast start of an urgent run, the starts of the COMPACT plan and the first start after the plan, by the same `indigo_scheduler_run_interrupted()`; a previous plan that breaks this is not kept;
7. the plan has in total at least as many task runs as the COMPACT plan, and per task at most the runs left. It starts from the runs of the COMPACT plan, which priority decides, rearranges them and adds the runs COMPACT leaves out. Only the seed from the previous plan (see the algorithm) may leave out a COMPACT run, and only one whose priority class is not above the class of a run it keeps; a run of a higher class, or an urgent run, is never dropped for it.
8. with the [project time accounting](#project-time-accounting) on, for every project the planned task runs less the shortest of them stay below its balance after the running run (R1, the safe set rule, which holds in every order of the runs), and no run of a project ends after the `END` of the current semester; an `EXACT` previous plan is kept only when it still meets the rule.

**Algorithm.**

1. The COMPACT plan is computed first. With more than `SCHEDULER_VISIBILITY_MAX_RUNS` = 64 task runs, or more than 24 hours from the first minute a run may start to the end of the plan, it is the plan (one message per night). The first minute is the earliest whole minute, from now or from the end of the running task run or hook, at which a task with runs left is past its repeat or retry delay and its constraints hold for its duration, or the COMPACT start of an urgent run; a plan made by day to the end of the next night therefore starts its minutes at dusk. A COMPACT plan without task runs leaves nothing to arrange: it is the plan without the message, however long the night.
2. For every task, whether its run may start and its weighted quality are tabulated for every minute from the first minute to the end of the plan.
3. Three seeds are searched, in this order: the rest of the previous VISIBILITY plan with the COMPACT runs it lacks inserted where they fit best; the COMPACT order; and the COMPACT runs ordered by the minute of their best quality. A run the previous plan lacks that fits nowhere is left out when its priority class is not above the class of a run of the previous plan, so the runs a plan promised are kept; otherwise that seed is dropped.
4. In each seed the runs COMPACT left out are inserted, one at a time, each where `J` is highest, as long as one fits. Then a local search moves one run to another position, first improvement in a fixed scan order, and keeps a move when the order is feasible and `J` rises; urgent runs are not moved.
5. The previous plan is first classified by what it means now (`vis_previous` in `indigo_agent_scheduler_plan.c`):

   | Previous plan | When | Treatment |
   | --- | --- | --- |
   | `NONE` | no previous plan, or a COMPACT run of a higher class or an urgent run it lacks fits nowhere (step 3) | no candidate |
   | `SEED` | passed as an order alone, none of its runs with a start (an input changed) | the first seed of the search, searched like the others (step 4) |
   | `EXACT` | passed with its starts (no input changed), no run inserted, the same runs in the same order, and all previous starts still valid, checked in seconds | kept at its previous starts, not searched; a run less than a minute late (after now, the run or hook before it, its delay or its repeat spacing) starts at that time instead, so a plan computed at the start of a run or a second after it keeps the run; this holds also where a start is not on a whole minute and the dynamic programme could not place it |
   | `REPAIRED` | passed with its starts, but a run was inserted, a run has no start or a start is no longer valid | the runs it lacks inserted (step 3) and the runs COMPACT leaves out added (step 4), without the local search, so its order stays |

   The candidates (the previous plan unless `NONE`, then the two searched seeds) are compared by the precedence above: feasible, then more task runs, then a higher `J`, a tie to the earlier candidate. A feasible `EXACT` or `REPAIRED` previous plan is kept unless a candidate has more task runs; otherwise the best candidate is chosen. The first row that applies to the chosen plan decides:

   | Chosen plan | Result | Plan returned |
   | --- | --- | --- |
   | no task runs, and COMPACT has none | `NOT_BETTER` | COMPACT |
   | infeasible, or fewer task runs than COMPACT | `NO_ARRANGEMENT` | COMPACT |
   | not kept, the same task runs as COMPACT and a `J` not above COMPACT's | `NOT_BETTER` | COMPACT |
   | otherwise | `PLANNED` | the chosen plan |

   VISIBILITY therefore never plans fewer runs than COMPACT, and a new plan never has a lower `J` at the same runs; a kept plan is not compared with COMPACT's `J`. The greedy COMPACT plan, and with it the order and value of the other seeds, changes when now moves by a few seconds; without the kept rows a plan computed again while nothing changed could move its first run, by up to an hour. Hooks due after the last run follow it, as in COMPACT.

**Start times for a fixed order.** A dynamic programme over the start minute of each run gives the exact best starts: `F_k(g)` is the best `J` of the runs 0 to k with run k at minute g, the maximum over the feasible starts of run k − 1 plus the value of run k at g. The predecessors of a start form one range per stretch between hook minutes, so a run costs time linear in the minutes of the plan. Two adjacent runs of a task need a minimal gap. When other runs separate two runs of a task, the gaps of that span must add up to the spacing the runs between do not fill; the state of the runs of the span is extended by the remaining spacing r, which falls by every gap, and the second run accepts only r = 0. Maxima along the diagonals start + r keep each transition constant in time. Spacings above 120 minutes are counted in units of several minutes, rounded to the safe side. Orders with two overlapping spans or a gap within a span, or with more than 2 000 000 states, are not arranged; an arrangement with a hook due within a span is checked in seconds afterwards and refused. The arrangement of every order is checked against all constraints in seconds before it is used, so a plan never breaks one.

**Budget.** The search counts the cell updates of the dynamic programme and stops at `SCHEDULER_VISIBILITY_BUDGET` = 20 000 000 per plan: the previous plan gets a third, the COMPACT order half of what remains, the last seed the rest. The work is counted, not timed, so a plan is the same on every machine, and there is no randomness.

**At run time.**

- At a decision without an urgent task, when the best task is eligible, the plan is computed if something changed and its first task run that is not running is taken. Before its planned start nothing starts, `REASON` is `<task> starts at HH:MM UTC, as planned`, and the next check comes at the planned start, so the run starts on time. At its start the task starts, before the plan is computed again, unless an input of the plan changed since it was computed. When it cannot start then (a constraint changed, the start was missed), the plan is computed once more; when its first run still cannot start, the best task starts, as in COMPACT. Without a planned task run the best task starts.
- An urgent task starts at once, also during a wait, and preempts a running task as in COMPACT. A task held back for an urgent one is no candidate, also not when the best task starts instead of the planned one.
- The plan is computed again after every run, seeded with the rest of the previous plan, and after every change (a task uploaded, edited, also enabled or disabled by `@enabled`, deleted or reset, a window that expires, a change of the settings, the hooks, the night limit, the site or the strategy). While no input of the plan changed (only the time passed, runs and hooks started, became due or ended less than 10 seconds before or after their planned end, or the night started or ended), the rest of the previous plan is passed with its starts and kept, see the algorithm; after a change of a task, the settings, the hooks, the night limit, the site, the strategy, the meridian flip, the safety state, a hold, a duration estimate or the scheduler control, and after a run or hook that ended 10 seconds or more before or after its planned end (its start plus its duration as planned), it is passed as an order alone and a better plan replaces it. After an early end the next run therefore starts at once when that is best for its visibility, otherwise it waits for its better start; after an overrun the rest of the night is planned from the real end, and a run that no longer fits is left out by its priority. While nothing changes, the periodic refresh keeps the plan as long as its first planned run starts at or after now and after the expected end of the running task or hook; the hourly rebuild of the sky and the nights does not count as a change. A long wait therefore costs one plan, not one per check.
- Waiting is idle time. The `IDLE` hook does not start while the next planned run starts within `IDLE_HOOK_DELAY` minutes, which holds for COMPACT too while tasks are held back for an urgent one; when the idle time is reached and the next run is further away, `IDLE` runs, and `RESUME` runs before the planned run.
- `GRACEFUL_STOP`, `ABORT` and the automatic stop are unchanged. During a wait nothing runs, so `GRACEFUL_STOP` runs `SHUTDOWN` at once. A planned task is QUEUED, not finished, so it keeps the scheduler running.
- The first plan of a decision, which tells whether the night has work for the [night hooks](#night-hooks), stays a COMPACT plan; when VISIBILITY moves a run into a night without COMPACT work, the night hooks are added and the plan is computed once more.
- Priority classes decide which runs are in the plan; within the plan a high-priority run may come after a normal one when that raises `J`. COMPACT keeps its priority order.
- The debug log has one line per VISIBILITY plan with its result, the runs and `J` of both plans, the work and the time taken.

**Cost.** Measured on an Intel Core i5-9400 with `bench_scheduler_plan` over 1000 random nights of 3 to 10 tasks, planning again after every run: about 3 ms per plan on average, 27 ms at the 99th percentile and 39 ms at most; the largest work of one plan is the budget. A Raspberry Pi 4 is estimated, not measured, at four to ten times slower, about 0.5 s at most.

**Results.** On the same 1000 nights COMPACT makes 5626 runs with a mean quality of 68.7 % (69.7 % weighted by the run duration), VISIBILITY 5879 runs with 79.6 % weighted; no night has fewer runs than COMPACT and no executed run breaks a constraint. The worked example is the night of 19 November 2026 at 42° N, 23° E with six tasks, see the [user guide](../../../indigo_docs/INDIGO_SCHEDULER_GUIDE.md#choosing-a-strategy): COMPACT runs them from dusk at a mean quality of 73.1 %, VISIBILITY at 97.3 %.

#### Meridian flips

**Input.** `Sequencer.js` publishes the meridian flip as `MERIDIAN_FLIP` on the Scripting Agent (`ENABLED` 0 or 1, `USE_SOLVER`, `OFFSET` in hours, −2 to 2), defined when the library is loaded and updated by `set_meridian_flip()`, the last step of `enable_meridian_flip()` and `disable_meridian_flip()`. The agent's client caches `ENABLED` and `OFFSET` (clamped to −2..2) on define and update; before the first one and after the property or the device is deleted the flip counts as disabled. A change of either value increments a generation, and a plan made with an older generation is replaced at the next pass; an update with the same values changes nothing. Every plan copies the cached values once and assumes they hold for the rest of the night, so the flip should be set once, in the `STARTUP` hook, not by the tasks. `USE_SOLVER` is not used because durations stay fixed.

**Rule.** The Imager Agent pauses the batch before the first exposure that would end at an hour angle of `OFFSET` or more, and the flipper flips once the Mount Agent reports `FLIP_REQUIRED` at hour angle 0; a target reached west of the meridian is not paused. A run therefore flips if and only if its hour angle at the start, `HA_start` (from the target grid, advanced at the sidereal rate and normalised to −12..12), is below 0 and `HA_start + d × 1.0027379 / 3600 ≥ OFFSET` (`indigo_scheduler_run_flips()`). With `OFFSET < 0` the capture also idles from `max(HA_start, OFFSET)` until the meridian. Exposure granularity is ignored.

**Cost of a flip.** For a run that flips, `indigo_scheduler_flip_loss()` returns `VISIBILITY_FLIP_PENALTY / 60` hours plus, for `OFFSET < 0`, the wait `−max(HA_start, OFFSET)` hours; it returns 0 without a flip or with the penalty 0, which switches the whole cost off, the wait included. `indigo_scheduler_plan_visibility()` takes it through its `scheduler_flip` argument (`enabled`, `offset` in hours, `penalty` in hours; NULL = none) and subtracts `100 × loss` from the value of every run that is not urgent: an hour lost counts as an hour of full-quality imaging. The same cost is subtracted from the `J` of the COMPACT plan that VISIBILITY compares itself with, so VISIBILITY is not measured against a COMPACT plan that flips for free; the COMPACT plan and the COMPACT selection are unchanged. Urgent runs keep their COMPACT start and are not charged. Run durations do not include the flip; the measured duration of a task already includes past flips.

**Mark.** Under both strategies, while `MERIDIAN_FLIP.ENABLED` is 1, a task run of the plan that flips has `meridian flip` as its reason in [`AGENT_SCHEDULER_PLAN`](#night-plan-preview); the running run is evaluated with its actual start, hooks are never marked. The mark does not depend on the penalty.

**Results.** On the 1000 random nights of `bench_scheduler_plan` with the flip enabled at `OFFSET` 0, the executed runs flip 645 times under COMPACT and 1436 times under VISIBILITY; with the default penalty of 10 minutes VISIBILITY flips 269 times (−81 %), at 78.9 % instead of 79.6 % weighted quality and the same 5879 runs. In the worked example of the user guide the penalty removes all three flips of VISIBILITY for 1.3 points of weighted quality.

### Night plan preview

`AGENT_SCHEDULER_TASKS` lists the tasks in task ID order, which only breaks score ties. `AGENT_SCHEDULER_CURRENT` shows only the running run. To show the user the expected order of the whole night, the agent publishes a forecast in `AGENT_SCHEDULER_PLAN`.

**Computation.** The agent simulates scheduling from now until the end of the night:

- At night, the night ends at the next sunrise. During the day, it ends at the sunrise that follows the next sunset, so that the plan shows the coming night. It ends 24 hours from now if the sun does not rise or set within the grid. When the scheduler's night for the [night hooks](#night-hooks) ends later, the plan lasts until its end.
- The simulation starts with the running task or [hook](#hooks), assumed to end at its start time plus its [duration](#task-duration), but not earlier than one minute from now. The runs that follow are simulated from that end. When an urgent task can start before that end and the running task is not urgent, its run ends at the urgent start. With `@preempted retry` and runs left the task is planned again after its retry delay, the interrupted run not counted; with `@preempted fail` it is not planned again. The run ends early only when the scheduler would preempt it: `preemption_allowed()` decides this for the plan and for the check of the running task alike. Once a stop is requested, by `GRACEFUL_STOP` for example, the run goes on to its end, the plan shows that end and the urgent task follows it; a `START` that cancels the stop brings the interruption back. A [pause](#pause) only delays the preemption: the plan shows what follows a resume now, so with an urgent task that is already eligible the run ends now in the plan, and this end moves with the clock until the resume.
- At each simulated time, the agent applies the [selection](#selection) rules of COMPACT exactly as at run time: delays, expiry, eligibility over the task duration, urgent tasks first, no other run across the forecast start of an urgent task, then score. A task queued again after a repeat or retry delay waits behind the urgent tasks queued before it. With `VISIBILITY` this simulation is the COMPACT plan from which the plan of the [strategy](#strategies) is computed, and the plan shows the VISIBILITY plan.
- The selected task is assumed to run for its duration and succeed. Its simulated run counter increases, and `@repeat` intervals are applied.
- When nothing starts, the simulation advances to the time the next task becomes eligible or a hook is due; tasks held back for an urgent one are tried again at its start.
- A run that starts before the end of the night is planned even when it lasts beyond it.

The simulation works on a copy of the runtime status and never changes the real task states. It uses only ephemeris arithmetic and runs on the agent's handler queue.

**Rows.** `AGENT_SCHEDULER_PLAN` is a text table in the row format of the [run history](#run-history), `HEADER`, `NIGHT` and `ENTRIES`:

- `NIGHT` is `<night date> | dusk <time> | dawn <time> | plan end <time>`: the scheduler's night the plan was made for, at the night limit of [Night hooks](#night-hooks), and the end of the plan, in ISO 8601 UTC, `-` for a time that is not known (no night at the night limit), empty before the first plan.
- `ENTRIES` holds the running run, if any, with the state `RUNNING`, then one row per planned run in expected run order, with the state `PLANNED`, for example `2026-11-12 | 2026-11-12T20:15:00Z | 2026-11-12T23:15:00Z | #12.2 | M31 LRGB | task | normal 50 | PLANNED | 1/3 | 92% | radec | 00:42:44 +41:16:09 | -`. The planned runs are the planned records of the record store, replaced as a whole by every new plan; the running run is the running record, so it has the same row as in the [timeline](#timeline).
- A planned run has the run ID it gets if it is the next run of its task to start; when the plan changes, the number goes to whichever run of the task starts next. A task that repeats appears once per planned run. `REPEAT` is the successful runs before it, `QUALITY` the expected quality of the run, `TARGET_TYPE` `radec` for `@target`, `orbit` for `@orbit` or `-` without a target, `TARGET` the `@target` of the task or, for an `@orbit` task, the geocentric J2000 position of the orbit at the planned start of the run, the position the plan's limits are computed from (the running run shows the position it was given, see [Run history](#run-history)), and `REASON` is `-`, or `meridian flip` for a run that is expected to [flip](#meridian-flips); the gaps of a VISIBILITY plan show as idle time between the runs. A hook has the kind `hook`, `-` as `REPEAT` and `hook startup`, `hook shutdown`, `hook night start`, `hook night end`, `hook idle`, `hook resume`, `hook unsafe` or `hook safe` as the priority; only the night hooks are planned ahead, the others appear only as the running run.
- A running hook is the first row and disappears when the hook ends. A running night hook replaces its planned row, so it is never listed twice.
- The plan lists only the planned runs. Tasks without a run before the end of the plan are not listed:
  - An enabled task without a script error that is reachable, not deferred by the [project time accounting](#project-time-accounting), not running and not finished is `UNPLANNED` with the flag `unplanned` in `AGENT_SCHEDULER_TASKS`, with the reason in its `REASON` column, for example `#7 | M42 | UNPLANNED | unplanned | normal 50 | 0/1 | 1 | 1h00 set | - | - | radec | target below the altitude limit`. The reason is the first constraint that keeps the task from running before the end of the plan, such as `target below the altitude limit`, `sun above -18°` or `window not open yet`, or `no time left tonight` for a task that could run but finds no room after the planned runs, or `would be interrupted by <urgent task> at HH:MM UTC` for a task that every planned urgent run left to it would interrupt. A plan holds at most 256 runs. When the limit ends the plan before its end (the final hooks at the end of the plan do not count), a task that could still start between the end of the last planned task run and the end of the plan has the reason `the plan holds at most 256 runs`; a task whose time was taken by the planned runs keeps `no time left tonight`. With the [project time accounting](#project-time-accounting) on, a task whose project has no budget left for another run after the planned runs has the reason `the hours of project '<id>' in semester '<sem>' are taken by the planned runs`, before every other reason except that of a failing sky condition, and one whose run could not end before the `END` of the current semester the reason `semester '<sem>' ends at <ISO>, before the run can finish`, followed by `; semester '<next>' starts at <ISO>` when a semester follows. A deferred task is `DEFERRED`, never `UNPLANNED`. The flag is computed again with every plan.
  - Disabled tasks, tasks with a script error and unreachable tasks keep their flags and show `DISABLED`, `ERROR` or `UNREACHABLE`; a deferred task shows `DEFERRED` with the flag and the reason of the [start rule](#start-rule). The reason of an unreachable task carries the numbers: `never rises above the horizon`, `culminates at 15.3°, below the minimum altitude 20°` (or `below the task's @altitude 40°`), `never below 50.2°, above the maximum altitude 45°` or `maximum altitude 30° is not above the task's @altitude 40°`.
  - DONE, FAILED, EXPIRED and ABORTED tasks and hook tasks are never `unplanned`. A day without night at the night limit is reported by its message only, see [Night hooks](#night-hooks).
- `NEXT` of the task list is the start of the first planned run of the task.

**Updates.** The plan is recomputed:

- whenever a task or a hook starts or ends;
- after a task is uploaded, edited, deleted, reset, enabled or disabled, a `TASK_COMMAND`, an urgent submission and a change of `SETTINGS`, `HOOKS` or `NIGHT`;
- when a night hook starts or ends a night;
- on `START`, `GRACEFUL_STOP` and `ABORT`;
- when the site coordinates change;
- every `IDLE_CHECK_INTERVAL`, so that the times follow the clock, except with a valid [VISIBILITY](#strategies) plan, which is kept while nothing changes.

It is also published while the scheduler is stopped, as the plan that `START` would follow.

**Limits.** The plan is a forecast, not a commitment:

- Failures, retries, tasks that end earlier or later than their duration, urgent tasks submitted later and the [unsafe hold](#unsafe-hold) change the real order. The plan is recomputed when they happen. During the hold no run is planned before its earliest end.
- The forecast assumes that the constraints and the site do not change.
- Only the interruption of the run in progress is simulated; the planned runs are kept clear of the urgent starts. A hook is never interrupted, so an urgent task that becomes eligible during a hook is listed after it. The rule does not simulate the `RESUME` hook and the length of a pause: a run that starts after them starts later than planned and is checked again then.
- A task whose duration is still being estimated is planned with the duration known so far, although the scheduler does not start it before the estimate is known.
- With COMPACT, while nothing runs, the first run starts now, so the times change every minute and the plan is updated with them. A kept VISIBILITY plan does not change and is not sent again. The plan is only ever updated, never defined again.

### Run history

`AGENT_SCHEDULER_TASKS` shows only the current state of each task and, in `LAST`, the ID and state of its latest finished run. To show what actually happened, the agent keeps a record store, see [SCHEDULER_DATA_MODEL.md](SCHEDULER_DATA_MODEL.md) section 3: the newest finished runs and events up to the history length, the running run, the active events and the planned runs of the last plan. The finished records are published in `AGENT_SCHEDULER_HISTORY`, a read-only text property, written to the [history log](#history-log) and shown in part in the [timeline](#timeline).

**Records.** A run record is created when a task or hook run starts and finished when it ends, including hook runs and urgent tasks. Its state follows the result:

| State | Meaning |
|---|---|
| `SUCCEEDED` | The sequence ended Ok |
| `FAILED` | The sequence ended Alert, or the task failed to start |
| `PREEMPTED` | An urgent task interrupted the run, or the task's `@conditions abort`; the reason is `by <urgent task>` or the failed condition |
| `ABORTED` | `ABORT`, `ABORT_TASK`, a delete of the running task, or the shutdown of the agent (`agent stopped`) |
| `UNSAFE` | The [unsafe hold](#unsafe-hold) aborted the run |

While it runs, a run has the state `RUNNING` and its expected end in the plan and the timeline; a planned run has the state `PLANNED`.

A run that does not stop within `STOP_TIMEOUT` keeps the result of what caused the stop: `PREEMPTED`, `ABORTED` or `FAILED`. The reason of a task run preempted or aborted by `ABORT` or `ABORT_TASK` is then `did not stop in time`; a deleted task keeps `deleted` and a failed run its failure reason.

An event record (`E<n>`) is created when the unsafe hold begins (`hold`, reason `unsafe conditions` or `no safety information`) or the scheduler stops after it ran (`stopped`, reason the message of the stop such as `Scheduler stopped`, `Scheduler aborted` or `All tasks finished, the scheduler stopped`), and finished with the state `ENDED` when the hold ends or the scheduler is started again. While it is active it has the state `ACTIVE` and its `END` equals its `START`; it is a row of the timeline then, and of the history and the timeline once it ended.

**Rows.** `HEADER` names the columns, `ENTRIES` holds one row per finished record in the order in which the records ended, oldest first, newest last, separated by a line feed with none after the last. The columns are joined by ` | `, an empty column is `-`:

```text
NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | TARGET_TYPE | TARGET | REASON
```

- `NIGHT`, the date of the evening on which the night of the record started: the UTC date of the local mean solar time at the longitude of the site moved back by 12 hours, so a night from noon to noon has one date; longitude 0 while the site is not known;
- `START` and `END` in ISO 8601 UTC, `YYYY-MM-DDTHH:MM:SSZ`; inside the agent the times are `time_t` and only the two conversions of the records module turn them into text and back;
- `ID`, the run ID `#<task ID>.<run>` or the event ID `E<n>`, see [Task and run IDs](#task-and-run-ids);
- `NAME`, the task name when the record was made; a later rename or delete does not change it;
- `KIND`: `task`, `urgent` or `hook` for a run, `hold` or `stopped` for an event, and `semester`, `allocation`, `adjust` or `balance` for the instantaneous events of the [project time accounting](#project-time-accounting), whose `START` and `END` are the same: `semester` for an added, changed or deleted semester, `allocation` for a change of the hours of a project in a semester, `adjust` for an adjustment and `balance` for the balance of each project at the end of a semester; `end`, written by earlier versions, is still read from a log;
- `PRIORITY` as the plan shows it: `<class> <level>` such as `normal 50` for a task, `urgent` for an urgent task, and `hook startup`, `hook shutdown`, `hook night start`, `hook night end`, `hook idle`, `hook resume`, `hook unsafe` or `hook safe` for a hook;
- `STATE`, the result above or `ENDED` for an event;
- `REPEAT`, `<done>/<repeat>`: the successful runs of the task's repeat count after this run, `-` for a hook and an event;
- `QUALITY`, the run quality in percent: the mean altitude of the target relative to its culmination over the run, as the VISIBILITY strategy computes it; `-` without `@target` or when the sky grid does not cover the run;
- `TARGET_TYPE`, `radec` for a task with `@target`, with or without `@motion`, and `orbit` for one with `@orbit`, as the task was when the run started; it is kept with the record like the name, so an edit or a delete of the task does not change it. `-` for a hook (also one with a target), an event, a task without a target and a row of a log written before the column, also when the row has a `TARGET`. `AGENT_SCHEDULER_TASKS` has the same column for the current header of each task, `-` for a hook task;
- `TARGET`, the J2000 position given to the run in the `@target` notation, `HH:MM:SS +DD:MM:SS` rounded to whole seconds, for example `07:32:24 +28:19:30`: the `@target` of the task, or for an `@orbit` task the topocentric position computed from the orbit at the run start, which the run got in `scheduler_task.ra` and `scheduler_task.dec`; it is kept with the running record and written to the [history log](#history-log), so it survives a restart. `-` for a hook (also one with `@target`), an event, a task without a target and a row of a log written before the column;
- `REASON`, always the last column; a parser splits a row into as many columns as the header has, and the last column takes the rest, so a reason may contain ` | `. For a failure it is, for a sequence that ended Alert, `SEQUENCE_FAILURE.MESSAGE` of the Scripting Agent, which is the failure message of the step when a step failed and empty when the sequence was aborted by hand outside the scheduler, see [Running a task](#running-a-task); the script error message, for a failed start `the task did not start a sequence` or `no result from the Scripting Agent`, or `the Scripting Agent or Sequencer.js disappeared` when either disappears during the run. It is limited to 511 bytes; tabs and line breaks become spaces.

For example: `2026-11-12 | 2026-11-12T20:15:00Z | 2026-11-12T21:02:31Z | #12.3 | M31 LRGB | task | normal 50 | PREEMPTED | 0/1 | 91% | radec | 00:42:44 +41:16:09 | by SN 2026abc` or `2026-11-12 | 2026-11-13T05:40:00Z | 2026-11-13T05:42:10Z | E4 | - | stopped | - | ENDED | - | - | - | - | Scheduler stopped`. New columns are only ever added before `REASON`, so a client finds the columns by name in `HEADER`.

While the [project time accounting](#project-time-accounting) is on, `PROJECT` and `CHARGE` stand before `REASON`: `PROJECT` is the project of a task run at its start (the stored spelling of a known project, otherwise the `@project` text with each `|` written as `/`) and the adjusted project of an `adjust` event; `CHARGE` is the time charged for a SUCCEEDED run and the signed adjustment of an `adjust` event, `<h>h<MM>` (`0h47`, `+1h30`), `-` otherwise. The plan and the timeline keep the layout without them.

Expiry is not a run, so an expired task gets no row; its state remains visible in `AGENT_SCHEDULER_TASKS`.

**Length.** `AGENT_SCHEDULER_HISTORY` holds the newest `AGENT_SCHEDULER_HISTORY_LENGTH.LENGTH` finished records, default 256, whatever their nights, in the order in which they ended. When a record ends at the length, the oldest record leaves the history. The length changes only what the history shows: a reduction shows fewer records at once, a longer length reads older rows from the [history log](#history-log) again, which keeps every row, so a reduction deletes nothing and asks for no confirmation. The limits 1 to 1024 keep the text of `ENTRIES` within what clients read as one value: the JSON protocol reads at most 256 KiB, and a typical row has 130 to 250 bytes.

- The history survives a restart, a delete and a rename of a task: it is read from the log, not from the configuration.
- Deleting or resetting a task does not remove its rows.
- `AGENT_SCHEDULER_CLEAR_HISTORY` keeps the log under a dated name and starts an empty one, removes all rows, also from the timeline, and resets the urgent counters of `AGENT_SCHEDULER_STATE`. It is the only action that removes history from the agent, so its `CLEAR` item carries a `warn_on_set` hint and clients ask for a confirmation.


### History log

- **Location.** `<configuration file without extension>.history` beside the configuration of the selected profile, for example `~/.indigo/Scheduler_Agent.history`, with the same profile and port suffixes as the configuration, so every profile has its own log.
- **Format.** The first line is `# ` followed by the header; then one row per finished record, in the format of the [run history](#run-history), each ended by a line feed. A log written by an earlier version without the `TARGET` or the `TARGET_TYPE` column, or by a development version with a `FOLDER` column before `REASON`, has that header; the first row this version appends to it is preceded by a line with `# ` and the current header, so the older rows keep their columns, and a row without `TARGET` or `TARGET_TYPE` has `-` there. A row has the columns of the nearest header line above it.
- **Layouts.** While the [project time accounting](#project-time-accounting) is on, the rows have `PROJECT` and `CHARGE` before `REASON`. A row written in the other layout than that of the last header line of the file is preceded by the header line of its layout, so a switch of the accounting adds one header line and every row keeps the columns of its header line; `CLEAR_HISTORY` writes the header line of the current layout.
- **Writing.** A row is appended and flushed when a record ends; it is never rewritten, and `AGENT_SCHEDULER_HISTORY_LENGTH` does not limit the file. A run still in progress at a clean shutdown of the agent is written as `ABORTED` with the reason `agent stopped` at the time of the shutdown, and an active event is written as `ENDED` at that time. A run lost in a crash leaves no row; its frames lead to no row, and its run number may be given again. A last line without a line feed, left by a crash, is ended before the next row, so it stays an invalid line that the readers ignore.
- **Reading.** At every configuration load the agent reads the newest rows of the history length from the end of the file, each by the columns of the nearest header line above it, ignoring a last line without a line feed and lines that are no valid rows, and the highest task and event IDs of the whole file for the [load rule](#persistence).
- **Clearing.** `CLEAR_HISTORY` renames the file to `<log file>.<YYYYMMDD-HHMMSS>`, the time in UTC, for example `Scheduler_Agent.history.20261230-205000`, with `-1`, `-2` and so on added when the name is taken, and creates it again with only the header line. The update message names the kept file. The agent never reads or deletes a kept file; there is no other rotation, by size or by date. A file without rows is not kept, only created again. When the file cannot be renamed or created again, the clear is refused with Alert and the history and its log are kept.
- **Size.** About 200 bytes per run; 30 runs per night make about 2 MB per year, until `CLEAR_HISTORY` starts a new file.
- **Portability.** The file is opened, appended, created, mapped and renamed only through the portable `indigo_uni_*` functions (`indigo_uni_append_file()`, `indigo_uni_create_file()`, `indigo_uni_map_file()`, `indigo_uni_replace_file()`), on Linux, macOS and Windows.

### Timeline

`AGENT_SCHEDULER_TIMELINE` shows what happened and what comes next in one table, `HEADER` and `ENTRIES` in the row format of the [run history](#run-history): the finished runs and events of the history that ended inside the hours of the timeline, the active event, the running run and the planned runs of [`AGENT_SCHEDULER_PLAN`](#night-plan-preview). A run has the same row in the timeline as in the history or the plan; the gaps between the rows are idle time.

- **Order.** The rows are sorted by their start, oldest first, the same direction as the history; rows with the same start keep the order finished, active event, running, planned. The timeline therefore continues below the newest finished run with the running run and then the planned runs. An active event, which has its start as its end, stands where it started: the `stopped` event after the last run of a stopped scheduler, before the plan that `START` would follow.
- `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW.HOURS` selects the finished records: with a positive value those that ended within that many hours before now, with `0` none and with `-1` all records of the history. The default is 16 hours, which covers the previous night; the value is saved with the configuration. The finished records come from the record store, which holds the newest records of `AGENT_SCHEDULER_HISTORY_LENGTH`, so the timeline never shows more finished records than the history, also with `-1`.
- The timeline is built at the end of every pass from the record store, also while a task runs, so that a record leaves it as soon as its end falls out of the window; it is published only when it changed.
- It is only ever updated, never defined again.

### State between tasks

Without [task defaults](#task-defaults), the scheduler does not reset the agents between tasks. Settings made by one task body persist into the next one, for example the camera mode, the gain, the frame or the frame type, and also the meridian flip, which stays enabled after a sequence ends, HA limits, filter offsets and the solver filter. With task defaults, every scheduled task starts from the settings they make; the settings they do not make still persist.

The exceptions are the object name, the folder and the FITS keywords that the agent labels a run with, see [Observation data](#observation-data), and the track rate offset of the mount, which the agent clears around every run, see [Moving targets](#moving-targets). Each task body must therefore set up the state it relies on that the task defaults do not set. The meridian flip is the exception: set it once with `enable_meridian_flip()` or `disable_meridian_flip()` in the `STARTUP` hook and leave it unchanged in the tasks, because the night plan uses the current `MERIDIAN_FLIP` for all runs, see [Meridian flips](#meridian-flips). Tasks that change it make the plan approximate, and every change makes the agent plan the night again.

### Task defaults

The task defaults are an ordinary stored task, named by `DEFAULTS` of `AGENT_SCHEDULER_HOOKS` like a hook and shown to the user as the restore defaults task (the item label `Restore defaults task`, the row `Restore defaults` after the event hooks in `scheduler.html` and the badge `restore defaults` of the task), whose body builds a sequence of setter steps and calls `start()`. Their steps go in front of the sequence of every scheduled run that gets them, as the first steps of the same sequence, so that each task starts from the same equipment state whatever the task before it left behind:

```js
// @task Defaults
// @priority hook
var sequence = new Sequence("Defaults");
sequence.select_camera_mode("RAW 16 1x1");
sequence.select_frame_type("Light");
sequence.reset_frame();
sequence.set_gain(100);
sequence.set_offset(10);
sequence.disable_dithering();
sequence.start();
```

- **Which runs.** Every run of an ordinary or urgent task, its retries, repeats and a preempted task run again get the defaults unless the task has `@defaults no`. Tasks get the defaults, hooks do not, and never wait for their validation: a hook that takes images must set the camera settings it needs. The task named as the task defaults never gets them; it can itself be named as a hook, where it runs as a complete sequence. An estimate never gets them, see the Estimates item below. A sequence started by hand or by another client is outside the scheduler and gets none.
- **Allowed steps.** Only the setters and `send_message()`, as `Sequence.prototype.check_defaults()` of `Sequencer.js` accepts them: the selection of the camera, wheel and focuser of the Imager Agent, of the mount, dome, GPS and rotator of the Mount Agent and of the camera and guider of the Guider Agent, the camera mode, the frame type, the image format, the frame and its reset, gain, offset, gamma, the program, aperture, shutter and ISO of a DSLR, the imager features, the dithering settings of the Imager and Guider Agents, `enable_dithering()`, `disable_dithering()`, the file name template, the track rate of the mount, `enable_tracking()` and `disable_tracking()`, the filter for plate solving, the FITS headers and `enable_verbose()`/`disable_verbose()`, which also stay in effect for the hooks and later sequences, until another `enable_verbose()`/`disable_verbose()` or a new load of `Sequencer.js` while no sequence runs. A message of `send_message()` is sent in order with the other default steps in every run that gets the defaults, not by the validation or an estimate. Captures, waits, slews, focusing, the filter (slow) and the cooler (slow), loops and every other step are refused: the object name and the folders because the agent sets them for every run before the defaults run, see [Observation data](#observation-data), the agent selections because the agent's own agents are used, and the track rate offset because the agent clears it around every run; the park, unpark and homing of the mount and the park, unpark, opening and closing of the dome are refused, `step 'start_mount_process' is not allowed`, although they share the internal step of the tracking steps. The defaults run before an `unpark()` of the task: on a parked mount `enable_tracking()` fails the run with `Defaults: AGENT_START_PROCESS reports alert`, with a mount that publishes `MOUNT_STATE` only after the Mount Agent's wait of about 3 minutes, see [Sequencer.md](../../agent_scripting/library/Sequencer.md#task-defaults).
- **Validation.** When `DEFAULTS` is set, its task is edited or renamed, or the Scripting Agent appears, the agent sends a validation script that evaluates the defaults with `start()` capturing their sequence and checks it with `check_defaults()`. Invalid defaults (a script error, no sequence built, a step that is not allowed) make `AGENT_SCHEDULER_HOOKS` Alert, for example `The restore defaults task 'Defaults' is invalid: step 'capture_batch' is not allowed`, and `START` of a stopped scheduler is refused while they are invalid, see [Editing tasks](#editing-tasks). The other tasks are not marked with a script error because of the defaults. An empty `DEFAULTS` or one naming a disabled task means no defaults.
- **Unusable defaults.** Defaults that cannot be used give runs without defaults, whatever the cause; a text that is invalid or not validated never reaches a run:

  | `DEFAULTS` | Runs of the tasks that get the defaults | `AGENT_SCHEDULER_HOOKS` | `START` of a stopped scheduler | Message |
  |---|---|---|---|---|
  | names a valid task | start from its present text | Ok | accepted | none |
  | names a task whose validation is not answered | wait for the answer | Ok | accepted | none, `REASON` is `validating the restore defaults task` |
  | names an invalid task | without defaults | Alert | refused | `The restore defaults task '<name>' is invalid: <reason>; no defaults are restored` |
  | names no task | without defaults | Alert | refused | while the scheduler runs, `The restore defaults task '<name>' names no task; no defaults are restored` |
  | names a disabled task, or is empty | without defaults | Ok | accepted | none |

  Each message is sent once per change.
- **Waiting for the validation.** A run of an ordinary or urgent task that gets the defaults does not start before the present Scripting Agent has answered the validation of their present text, at first and after every edit; `REASON` is `validating the restore defaults task`. Hooks and tasks without defaults are not held, but the order of the selection stays: a task held at the top is not overtaken by a lower one. A held urgent task does not preempt the running task yet. The answer ends the wait: with valid defaults the run starts from them, with invalid ones it starts without defaults, and with a Scripting Agent without support too. A validation without an answer in 10 seconds is sent again, after the pending estimates. Stops, aborts and the unsafe hold work during the wait.
- **Estimates.** The estimates are made without the defaults, as the steps they allow take no estimated time, so a change of the defaults, of `@defaults` or of the hooks estimates no task again, see [Task duration](#task-duration).
- **Changes.** A change of the defaults, also a correction of invalid ones, takes effect at the next run; a run in progress is not affected.
- **Failures.** A default step that fails ends the run as a failure through `SEQUENCE_FAILURE`, with the message prefixed by `Defaults: `, so the run history and the messages tell where it failed; retries, the failure counters and `@preempted` apply as to any failure. A setting whose property the equipment does not have (a camera without `CCD_MODE`, a DSLR item, a missing guider) is skipped with the message `Defaults: '<property>' is not present on '<device>', skipped` of the Scripting Agent. Defaults that `check_defaults()` refuses only at the run, for example a step added only outside the estimate, fail the start with `Defaults: <reason>`.
- **Older Scripting Agent.** A Scripting Agent whose `Sequencer.js` has no `prepend_defaults()`, an older INDIGO on a remote host, runs the tasks without the defaults. The agent says once per appearance of the Scripting Agent: `The Scripting Agent '<name>' does not support the restore defaults task, update INDIGO on its host; tasks run without it`. `START` is not refused for it. This holds only for that appearance: when the Scripting Agent appears again, for example updated, the defaults are validated anew, and the runs wait for the answer.
- **Task list.** A task with `@defaults no` has the flag `no defaults`; a hook has no flag for it.
- **Persistence.** `DEFAULTS` is saved with the hooks. A configuration saved by an earlier version without the item has no task defaults. An earlier version rejects a task with `@defaults` as an unknown key, see [Validation](#validation).

Caveats:

1. The body is evaluated before any step runs. Direct property changes or state reads in the body's JavaScript happen before the defaults and are overridden by them; settings belong in `Sequence` steps.
2. A task run by hand outside the scheduler, for example copied to Ain Imager, gets no defaults.
3. Later settings of the body override the defaults. A mode set twice costs a little on cameras that are slow to change modes; a switch already in the requested state is not changed again.
4. A `CCD_MODE` change resets `CCD_FRAME` in many drivers, so the defaults set the mode before the frame, as in the example.
5. `scheduler_task` is passed to the defaults like to the body, but defaults that depend on the task are discouraged; a task that must not start from the defaults uses `@defaults no`.

### Moving targets

A comet or an asteroid moves against the stars. The recommended way to observe one is the header key `@orbit` with its orbital elements, and the track rate steps of `Sequencer.js` in the body, see [Tracking moving objects](../../agent_scripting/library/Sequencer.md#tracking-moving-objects):

```js
// @task       12P/Pons-Brooks
// @orbit      0012P         2024 04 21.2225  0.782051  0.954755  199.0392  255.8698   74.1364  20261221   5.0  6.0  12P/Pons-Brooks                                          MPEC 2026-TI5
// @altitude   > 30
// @duration   45

var sequence = new Sequence(scheduler_task.name);
sequence.unpark();
sequence.enable_tracking();
sequence.slew(scheduler_task.ra, scheduler_task.dec);
sequence.set_track_rate("SIDEREAL");
sequence.set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit);
sequence.capture_batch(30, 60);
sequence.reset_track_rate_offset();
sequence.start();
```

**The elements.** `@orbit` takes one line of the Minor Planet Center files as it is, `MPCORB.DAT` for asteroids or `CometEls.txt` for comets, or the elements by keyword: `q AU e ecc i deg node deg peri deg T date [epoch date]` for an orbit given by its perihelion, `a AU e ecc i deg node deg peri deg M deg epoch date` for an elliptic orbit given by its mean anomaly, as JPL Horizons lists the osculating elements (`QR`, `EC`, `IN`, `OM`, `W`, `Tp` or `A`, `MA` and the epoch). The value starts with `q` or `a`, which selects the form; the other pairs may follow in any order. The angles are referred to the J2000 ecliptic and equinox, a date is `YYYY-MM-DD.ddd` in TT or a Julian date. Elliptic, parabolic and hyperbolic orbits are accepted.

**Planning follows the orbit.** The scheduler computes the position from the elements as a two-body orbit around the Sun with light time: on the hourly samples of the sky grid for the night plan, the constraints, the score and the run quality (see [Ephemeris grid](#ephemeris-grid)), and every 3 hours on the grid of the runnable nights of the `lookahead` term, so the count follows the motion of the target over the next `LOOKAHEAD_NIGHTS` nights. The reachability of an orbit task (`unreachable`) is judged over the same nights from the highest and the lowest culmination of the target in them, and its reason names the span, for example `culminates at most at 12.3° in the next 30 nights, below the task's @altitude 20°`; while the site is unknown it is not judged. The planning positions are those seen from the centre of the Earth, which is accurate enough for the constraints except for a close approach of a near-Earth asteroid.

**The run gets the position and the rates.** At the start of each run and estimate the scheduler computes the position seen from the site (topocentric, with the parallax), or from the centre of the Earth while the site is unknown, and the rates from the same computation 5 minutes before and after, and passes them to the body in `scheduler_task.ra`, `dec`, `ra_rate`, `dec_rate` and `rate_unit` (always `"h"`), so the body above needs no change between nights. The rates are clamped to 3600 arcsec/s, the limit of `@motion`, with a message in the log; only an object passing very close to the Earth moves faster. They stay constant for the whole run, as with `@motion`: the curvature of the path of a fast near-Earth object during a long run is not followed. A run by hand has no orbit: its `scheduler_task` takes the position and the rates from an ephemeris.

**Old elements.** The elements are osculating at their epoch, and the planets perturb the real orbit away from them. When the epoch of the elements of a task is more than 120 days from the start of the sky grid (`SCHEDULER_ORBIT_STALE_DAYS`), the scheduler tells it once, when the task is uploaded, edited or restored or when an hourly rebuild crosses the limit: `Task 'NAME': its orbital elements are for YYYY-MM-DD, N days from now; the computed positions may be off, update the elements`. The task still runs. A comet line without an epoch gets no warning. Update such a task with a new line from the Minor Planet Center.

**Accuracy.** Measured against JPL Horizons for five near-Earth asteroids (`test_indigocat_orbit`), with one set of osculating elements each. At the epoch the position is off only by the error of the VSOP87 Earth, 4e-7 AU seen from the distance of the object: 0.4" at 0.2 AU, 3" at 0.013 AU, 13" at 0.0058 AU, 100" at 0.0008 AU. Farther than about 0.05 AU from the Earth the neglected planets add a few arcseconds a month: 433 Eros at 0.21-0.36 AU and 3200 Phaethon at 0.07-1.5 AU stay within 7.5" and 17" up to 60 days from the epoch, and the rates within 0.4 %. A close approach bends the path: 7482 (1994 PC1) at 0.013 AU is 1-2' off from 5 to 60 days from the encounter, and its elements of 5 to 30 days before it are 2-6' off at the encounter; 2024 YR4 at 0.0055 AU is 1-3.5' off a day from the encounter and 4.5-10.5' off 5 to 60 days from it; 367943 Duende (2012 DA14) at 0.00023 AU is 12° off at the encounter, 4.6 hours from the epoch, and 0.4-30° off a day or more from it. For a close approach the elements must be osculating within hours of the run, or the task uses `@target` and `@motion` from an ephemeris. The topocentric parallax matches Horizons within 0.7" down to 0.0055 AU (up to 25' for 2024 YR4); for Duende at 0.0008 AU its 3° differ by 12".

**Out of scope.** The scheduler does not fetch elements, apply the perturbations of the planets or the nongravitational forces of comets. `Sequencer.js` and the Mount Agent cannot slew to an orbit outside the scheduler.

**Without elements.** When only an ephemeris is at hand, a task can give the position of the target at a chosen time with `@target` and its rates with `@motion`; `@orbit` is exclusive with both:

```js
// @task       C/2025 A1
// @target     10:25:55.6 +35:07:23
// @motion     45.2 -12.8 arcsec/h
// @window     2026-12-18 19:00 .. 2026-12-18 21:00
// @altitude   > 30
// @duration   45

var sequence = new Sequence(scheduler_task.name);
sequence.unpark();
sequence.enable_tracking();
sequence.slew(scheduler_task.ra, scheduler_task.dec);
sequence.set_track_rate("SIDEREAL");
sequence.set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit);
sequence.capture_batch(30, 60);
sequence.reset_track_rate_offset();
sequence.start();
```

For a solver-assisted precise goto use `precise_goto(5, scheduler_task.ra, scheduler_task.dec)` instead of `slew()`; it slews by itself, so the body needs only one of them.

**The rates.** `@motion ra_rate dec_rate unit` takes the rates as JPL Horizons (`dRA*cosD`, `d(DEC)/dt`) and the Minor Planet Center list them: `ra_rate` is the on-sky rate in the RA direction, dRA·cos(dec), not the rate of the RA coordinate, and `dec_rate` the declination rate, in arcseconds per second, minute or hour (`arcsec/s`, `arcsec/min`, `arcsec/h`, compared without regard to case). The parser accepts decimal numbers with an optional sign, as for the other keys, and at most 3600 arcsec/s in each unit, the range of `MOUNT_TRACK_RATE_OFFSET`; an unknown unit, a malformed number or a larger rate rejects the header with `line <n>: @motion: expected ...`. The body gets the rates as written, still as the on-sky rate, in `scheduler_task.ra_rate` and `scheduler_task.dec_rate`, and their unit in `scheduler_task.rate_unit` (`"s"`, `"min"` or `"h"`), so it passes all three to `set_object_motion()`. That step converts them to the rate of the RA coordinate at the mount's declination when it runs, so it belongs after the slew to the target; select the sidereal rate before it, as the example does.

**The body applies the motion, not the scheduler.** The scheduler only passes the rates. The body knows which mount it uses, when its slew and its centering are done and in which order its track rate steps must come for its mount, and a body that applies the motion itself also runs by hand with a `scheduler_task` of its own. A body that ignores `scheduler_task.ra_rate` tracks the target at the sidereal rate. A mount without a track rate offset fails the step `set_object_motion()` with `The mount does not support a track rate offset`, and the run fails, see the support notes of [Tracking moving objects](../../agent_scripting/library/Sequencer.md#tracking-moving-objects).

**Planning uses the fixed `@target`.** For a task with `@target` and `@motion`, the night plan, the constraints `@altitude`, `@airmass`, `@ha`, `@moon` and `@seeing` at the target, the score and the reachability use the J2000 position of `@target` as given; `@motion` does not move it, and the body slews to that position too. A fast target soon leaves it: at 1 arcmin/min it moves 1° in an hour. Keep the `@window` of a fast-moving target short, an hour or two around the time for which `@target` was computed (best its middle), so that `@target` stays valid during the whole window, and edit `@target`, `@motion` and `@window` from a new ephemeris for the next night. The scheduler never changes the task text itself.

**The offset is cleared between runs.** A track rate offset that a run leaves on the mount would make the next target drift, so the scheduler sets `MOUNT_TRACK_RATE_OFFSET` of the configured Mount Agent to 0, `RA` and `DEC` (`RA` alone for a mount whose offset has no `DEC` item):

- before every run of a task or a hook, right before its wrapper script is sent, so that an offset left by a client or by a sequence started by hand does not carry into the run;
- after every run of a task or a hook, whatever ended it: success, failure, a failed start, a preemption by an urgent task, `@conditions abort`, `ABORT`, `ABORT_TASK`, the delete of the running task and the [unsafe hold](#unsafe-hold), at the same point where the Imager Agent is restored, see [Observation data](#observation-data).

The scheduler sends the change for every run, with or without `@motion` and whatever value the property shows, so that it also follows a change of the run still on its way to the mount when the run was aborted. It does not wait for the answer, and an Alert of the mount is not a failure of the run. A mount without a track rate offset has no `MOUNT_TRACK_RATE_OFFSET` (the mount driver hides it, so the Mount Agent has no copy): nothing is sent, and that is no error. A start the wrapper refuses because another sequence runs is no run, see [Running a task](#running-a-task): nothing is cleared after it. The clear before the run has already been sent by then, so an offset that the other sequence set in the short time between the scheduler seeing the sequencer idle and the refusal is reset to 0. The duration estimate never changes the offset, and the scheduler does not change `MOUNT_TRACK_RATE`, which each body selects itself, see [State between tasks](#state-between-tasks). A hook cannot leave an offset for the next task, and a sequence that is still running after `STOP_TIMEOUT` (see [Aborting a sequence](#aborting-a-sequence)) is out of the scheduler's hands. End a body that sets an offset with `reset_track_rate_offset()` anyway, so that it also leaves the mount clean when it runs by hand.

### Project time accounting

An observatory awards observing time to projects for each semester, as hours. `AGENT_SCHEDULER_ACCOUNTING` turns the accounting of that time on. It is `DISABLED` by default, and while it is off the scheduler behaves exactly as without it: the same selection and plans, the same headers of the task list and the history, the same history log and, with no semester and no project set, the same saved configuration. The semesters, the projects and their hours can be edited in both modes; while the accounting is off nothing is gated, charged or balanced.

The model is three tables: the semesters, the projects, and one allocation per project and semester. They are kept in three pure modules (`_semesters.c`, `_projects.c`, `_ledger.c`) behind the facade `_accounting.c`; `_accounting_props.c` owns their properties, see [Modules](#modules).

#### Semesters

A semester has a name, a `START` and an `END`, both `YYYY-MM-DDTHH:MM:SSZ` in UTC. It contains every second from `START` to `END` inclusive; an empty `END` is an open semester, which contains every second from `START` on.

- **Name.** 1 to 32 ASCII letters, digits, dots and dashes, trimmed, unique without regard to ASCII case, and not `TITLE` or `PROJECT`, which are item names of the project properties. Examples: `2026B`, `2027A`, `2026.2`, `2027-spring`. The name never changes.
- **Order and overlap.** The semesters are kept in `START` order. Two semesters may not share a second, gaps are allowed: in a gap no semester is current. Only the last semester may be open.
- **Adding** with `AGENT_SCHEDULER_ADD_SEMESTER`. When the last semester is open and starts before the new one, its `END` becomes the new `START` less one second, and the answer says so. The refusals are checked in this order: the name, `it exists`, `START is required`, the time format (`START '<text>' is not YYYY-MM-DDTHH:MM:SSZ`, the same for `END`), `END must be after START`, `only the last semester can be open, '<later>' starts at <ISO>`, `it overlaps '<other>', <start> to <end|open>`, `COPY_FROM '<from>' is not a semester`; each as `Semester '<name>' rejected: <reason>`. At 64 semesters the answer is `Semester rejected: at most 64 semesters`. The answer of a success is `Semester '<name>' added, <start> to <end|open>`, followed by `; semester '<open>' now ends at <ISO>` and `; the hours of <n> projects were copied from '<from>'` when they apply.
- **COPY_FROM** copies the hours of every project with an allocation in that semester into the new one, with `RUNS` and `ADJUSTED` 0; each copy is an `allocation` event. Nothing else is copied.
- **Editing** with `AGENT_SCHEDULER_SEMESTER_<name>`: `START` and `END` of any semester, ended ones included, change in place under the same rules; a missing item keeps its value, and a refused request leaves the property Alert with the kept values. The answer is `Semester '<name>' <start> to <end|open>`, with `; it has ended, its balances follow` for an `END` set in the past, and `; it is current again, its balances are written again when it ends` for a balanced semester whose `END` moved after now. A request that changes nothing is answered Ok without a message. A semester is ended early by setting its `END` to now.
- **Deleting** with `AGENT_SCHEDULER_DELETE_SEMESTER`. A semester that has begun and is not balanced gets its balance rows first, at now. Then its allocations are removed, its property is deleted and the project properties are defined again without its item. The answer is `Semester '<name>' deleted, the hours of <n> projects were removed`, for the current semester with `; no task of a project starts until a semester is current`. A run in progress that started in it is not charged.
- **The current semester** is the one that contains now, cached until the next boundary. `AGENT_SCHEDULER_CURRENT_SEMESTER` shows its `NAME`, `START`, `END` (empty while open), `LEFT` (`12d 05h`, `5h12` in the last day, `open`, or `no current semester`) and `NEXT`, the first semester that starts after now. It is Idle while the accounting is off; while it is on, Ok while a semester is current and Alert while none is. While the accounting is on, a change at a boundary is told with `Semester '<name>' is current, <start> to <end|open>` or `No semester is current`.
- **Property names.** In `AGENT_SCHEDULER_SEMESTER_<name>` and `AGENT_SCHEDULER_PROJECT_<id>` each `.` is written as `_`, because a client such as `indigo_prop_tool` splits names at dots: `2026.2` gives `AGENT_SCHEDULER_SEMESTER_2026_2`. The label, the items, the requests, the configuration and every message keep the real name. Names and IDs never contain `_`, so the mapping is one to one.

#### Projects and allocations

`AGENT_SCHEDULER_ADD_PROJECT` adds a project with its ID and an optional `TITLE`. The project of a task is its `@project`, trimmed and matched without regard to ASCII case, so the task text is never changed; the project keeps the spelling it was added with.

- **ID.** 1 to 56 ASCII letters, digits, dots and dashes (`scheduler_project_id_valid()`, for example `2026B-017`), otherwise `Project '<id>' rejected: a project ID is 1 to 56 ASCII letters, digits, dots and dashes`; a second project of the same ID is refused with `it exists`, and at 256 projects the answer is `Project rejected: at most 256 projects`. `@project` itself may contain any text, such a task names an unknown project.
- **Title.** At most 127 bytes of UTF-8 without `|` or control characters, empty for none (`Project '<id>' rejected: TITLE has at most 127 bytes, without '|' or control characters`). It is only shown and saved, a task is matched by the ID alone. The label of the project property is `<id> <title>`, `<id>` alone without a title.
- **Hours.** `AGENT_SCHEDULER_PROJECT_<id>` has `TITLE` and one item per semester in `START` order, named by the semester, with the hours of the project in it in decimal hours from 0 to 100000, empty for no allocation. A request changes only the items it names, and is refused whole when an item is not `TITLE` or a semester (`Project '<id>' rejected: '<item>' is not a semester`) or the hours are not a number (`Project '<id>' rejected: the hours '<text>' of semester '<sem>' are not a number from 0 to 100000`). The hours of current, future and ended semesters can change. The answer names the parts that changed, joined by `; `: `Project '<id>' hours in '<sem>' 20h00 (was 15h00)`, `... (new)`, `... cleared (was 20h00)`, `Project '<id>' title '<title>'`, `Project '<id>' title cleared`. Every change of hours is an `allocation` event. A change of the semesters defines the project properties again; a change of hours updates the item in place.
- **An allocation** has `HOURS`, `RUNS` (the charged runs) and `ADJUSTED` (the adjustments); `USED = RUNS + ADJUSTED` and `REMAINING = HOURS − USED`. Hours below `USED` leave `REMAINING` negative. Clearing an allocation is refused while `USED` is not 0 (`Project '<id>' rejected: it used <USED> in semester '<sem>', set 0 instead`) and while the run in progress is charged to it (`Project '<id>' rejected: the run of task '<task>' is charged to semester '<sem>', set 0 instead`).
- **Deleting** with `AGENT_SCHEDULER_DELETE_PROJECT` writes the balance rows of its allocations in begun, unbalanced semesters, then removes the allocations and the property. Its tasks become `DEFERRED` with `unknown project`; the answer is `Project '<id>' deleted`, with `, its <n> tasks are deferred` when it has tasks.

#### Start rule

While the accounting is on, a task that is not a hook, urgent tasks included, starts a run only when all of these hold, checked in this order; the first that fails gives the flag and the reason:

1. it has `@project` (flag `no project`, reason `no project given, the accounting runs only tasks of known projects`);
2. the project is known (`unknown project`, `project '<id>' is not known`);
3. a semester is current (`no semester`, `no current semester`, or `no current semester, '<next>' starts at <ISO>`);
4. the project has hours in it (`no hours`, `project '<id>' has no hours in semester '<sem>'`);
5. `REMAINING` is above 0 (`hours exhausted`, `project '<id>' hours exhausted in semester '<sem>' (<REMAINING>)`);
6. for a semester with an `END`, the run ends by it (`semester ends`, `semester '<sem>' ends at <ISO>, before the run can finish`).

The duration need not fit into `REMAINING`: with 2 h left a 3 h task runs, and `REMAINING` becomes `-1h00`. A task that fails the rule is `DEFERRED` in the task list with its flag and reason; the state machine keeps it QUEUED (a WAITING one becomes QUEUED through the `SELECT` transition), its `@window` still expires, and it counts as finished for the automatic stop, except as described below. A stop with deferred tasks left reports `All remaining tasks are deferred by accounting, the scheduler stopped` and the reason `all tasks deferred by accounting`. An urgent task deferred at its submission is accepted with the warning `Urgent task '<name>' accepted, it is deferred: <reason>`. Hooks and the restore defaults task are never deferred and never charged. The hours only gate starts: a running task is never stopped by the accounting. A change of hours, of the semesters or of the projects makes the decision due, so a deferred task starts at the next pass once it may, while the scheduler runs.

A task deferred with `no semester` or `semester ends` whose project has `REMAINING` above 0 in the next semester, the first one that starts after now, only waits for it (`scheduler_accounting_waits()`). It does not count as finished, so the scheduler keeps running over the end of a semester or a gap and the task can start once that semester is current. Hours only in a semester after the next one do not count, as the task would become `no hours` at the next boundary. A task deferred with `no hours` or `hours exhausted` counts as finished also when its project has hours in the next semester: that semester can be months away.

#### Charge

At its start a task run is bound to its project and to the semester current at that moment (`accounting_run_started()`), while the accounting is on and both exist. A SUCCEEDED run, ordinary or urgent, is charged at its end its run time from start to end without the time it was [paused](#pause), the steps of the task defaults included, into `RUNS` of that allocation (`accounting_run_finished()`): the charge goes to the semester the run started in, also when it ended after its `END`, and to the project it had at its start (an edit during the run does not move it). Failed, preempted, unsafe and aborted runs are free. A run whose project or semester was deleted while it ran is not charged, a message names it: `Run <id> of '<task>' was not charged: project '<id>' is not known` or `... semester '<sem>' was deleted`. The run that brings `REMAINING` from above 0 to 0 or below sends `Project '<id>' hours exhausted in semester '<sem>' (<REMAINING>)`. The history row of the run carries the charge (`CHARGE`), and it is saved at the end of the same pass.

#### Adjustments

`AGENT_SCHEDULER_ADJUST` adds `HOURS` with a `NOTE` to `ADJUSTED` of the allocation of `PROJECT` in `SEMESTER`, the current semester when it is empty; a negative value is a refund. It is refused with `Adjustment rejected: <reason>` for an unknown project or semester, an empty `SEMESTER` with no current semester (`no current semester, give SEMESTER`), a project without hours in the semester, `HOURS` that is 0 or not a number from −100000 to 100000, a missing `NOTE`, and a result that would make `USED` negative. The answer is `Project '<id>' semester '<sem>' adjusted by +1h30 (<note>), used 4h45 of 20h00`, and each adjustment is an `adjust` event with the project and the signed charge, `project '<id>' semester '<sem>' adjusted by +1h30: <note>`. Ended semesters take adjustments too.

#### Plans

The task of a project that may start gets the `REMAINING` of its allocation in the current semester (`account_left`) and the end of the current semester (`latest_end`, 0 while it is open) in the plan input (`scheduler_accounting_plan_task()`). COMPACT starts a run of a project only while the balance of the project after the runs before it is above 0, the running run reserved at its duration unless an urgent task interrupts it, and plans no run that would end after `latest_end`. VISIBILITY plans a set of runs of a project only when their total less the shortest of them stays below the balance, which holds in every order of the runs; a COMPACT plan that breaks this rule, because its last run may overrun, leaves no arrangement and is kept as it is (`NO_ARRANGEMENT`). With budgets that never run out both plans are those without the accounting. No run is planned into the next semester: at the boundary the plan is built again with the new semester and its allocations. A task left out by the end of the semester gets the reason `semester '<sem>' ends at <ISO>, before the run can finish`, with `; semester '<next>' starts at <ISO>` when a semester follows; a task left out by its budget gets `the hours of project '<id>' in semester '<sem>' are taken by the planned runs`.

#### Views

While the accounting is on, `AGENT_SCHEDULER_TASKS` has a `PROJECT` column and `AGENT_SCHEDULER_HISTORY` the columns `PROJECT` and `CHARGE` before `REASON`; in both a `|` of `@project` is shown as `/` (`scheduler_project_column()`), so the columns stay in place and a row of the log reads back; the history log gets the header line of the layout at each switch, see [History log](#history-log). The plan and the timeline keep their layout.

`AGENT_SCHEDULER_PROJECTS` lists every project in ID order for the current semester, in both modes: `PROJECT | TITLE | HOURS | RUNS | ADJUSTED | USED | PLANNED | REMAINING | TASKS | STATE`, for example `2026B-017 | M31 survey | 20h00 | 3h00 | +0h15 | 3h15 | 2h00 | 16h45 | 4 | active`. `PLANNED` is the time of the runs of the project in the latest plan, the running one included; `TITLE` is `-` for none; `ADJUSTED` is signed; `STATE` is `active` while `REMAINING` is above 0 and `exhausted` otherwise. A project without hours in the current semester, or with no current semester, shows `P1 | - | - | - | - | - | - | - | 2 | no allocation`. The property is always Ok, an exhausted project is a normal outcome. It is built only when something it shows changed, and defined again only when the set of projects changed.

#### End of a semester and balances

A semester ends when its `END` passes. From then on no task of a project starts in it, the start rule looks at the semester that is current next.

While the accounting is on and no restore replays, the first pass after `END` writes the balances of the semester (`accounting_step()`): one `balance` event per project with an allocation in it, in ID order, with the project in `PROJECT`, `project '<id>' semester '<sem>' ended at <ISO>: hours 20h00, runs 3h00, adjusted +0h15, used 3h15, remaining 16h45`; then it marks the semester balanced, saves the configuration at once and sends `Semester '<sem>' ended at <ISO>, the balances of <n> projects were written`. Several semesters that ended are balanced oldest first, each once. A task that runs at `END` is never stopped: the balances wait for the end of a run charged to that semester, so its charge is in them; a running hook does not hold them. A balanced semester whose `END` is moved after now is current again, and its balances are written again when the new `END` passes.

While the accounting is off nothing is balanced; when it is turned on, the semesters that ended meanwhile are balanced at the next pass. A semester added already ended is balanced at the next pass, with the allocations it has then. The balanced flag is saved with each semester (`BALANCED`), so a restart writes no balance twice, and the first pass after a restart balances the semesters that ended while the agent was not running.

## Urgent preemption

An urgent task is one submitted through `AGENT_SCHEDULER_URGENT_TASK`, or a stored task with `@priority urgent`.

1. The agent queues a handler immediately on submission, and checks pending urgent tasks every `IDLE_CHECK_INTERVAL` while a task runs.
2. An urgent task preempts only if it is **eligible now** over its whole `@duration`. Otherwise it waits like any other task, and the running task is not touched.
3. If no task is running, or the running task is itself urgent or a hook, the eligible urgent task waits at the head of the queue. Urgent tasks never preempt each other, and they never preempt a running hook.
4. If a non-urgent task is running, the agent aborts it as described in [Aborting a sequence](#aborting-a-sequence).
5. The agent marks the preempted task RETRY or FAILED according to its `@preempted` key.
6. The agent starts the urgent task. The urgent task performs its own slew, centering, guiding and capture.
7. When the urgent task ends, normal selection resumes.

An urgent task never bypasses its own constraints. An urgent task below `@altitude` waits until it rises or its window ends. With the [project time accounting](#project-time-accounting) on it does not bypass the [start rule](#start-rule) either: a deferred urgent task does not start, preempts nothing and holds no other task back.

An urgent task whose start is known in advance interrupts nothing that ends on time: step 5 of the [selection](#selection) starts no run that would still be in progress at that start, and the [night plan](#night-plan-preview) follows the same rule. A preemption remains for an urgent task that is submitted, enabled or reset during a run, or whose measured sky conditions become good then, and for a run that takes longer than its duration. While the plan has the run in progress end at the start of an urgent task, a VISIBILITY plan counts from that earlier end, so it stays valid. Once a stop is requested, no urgent task preempts the run.

Frames that the preempted task saved stay on disk. The scheduler does not count them, and a rerun captures its full sequence again.

The [unsafe hold](#unsafe-hold) outranks urgent tasks: it aborts a running urgent task too, and no urgent task starts during the hold.

### Aborting a sequence

Preemption, `ABORT`, `ABORT_TASK`, deleting a running task and the [unsafe hold](#unsafe-hold) all stop the sequence the same way:

1. Set the Scripting Agent's `AGENT_ABORT_PROCESS.ABORT`. The sequencer aborts the Imager, Mount and solver agents.
2. Abort the related Guider Agent explicitly. The sequencer's abort intentionally leaves active guiding running.
3. Wait, for at most `STOP_TIMEOUT` seconds, until:
   - `SEQUENCE_STATE` is no longer Busy;
   - the `AGENT_START_PROCESS` property of the related Imager, Mount, Guider and solver agents is no longer Busy.
4. If the sequence or an agent is still Busy after `STOP_TIMEOUT`, the agent sends an alert message. It does not start another task: the Scripting Agent refuses a new sequence while the old one runs. The scheduler stops, and its state becomes Alert.

**A stop while the run is starting** first waits for the wrapper's result, for at most `STOP_TIMEOUT` seconds, before anything is aborted. The wrapper may have refused the run because a sequence of another client runs, which the stop must not abort, and a Busy transition before the result may be that sequence, so only the result tells. A `busy` result ends the stop as a [refused start](#running-a-task): no history row, the run number given back, no retry used, also not with `@preempted fail`, and a deleted task is removed; the scheduler then goes on as after a refused start (after `ABORT` it stops, during the hold the other sequence counts as one started by hand before the hold and is aborted once). The abort is sent only for a sequence the result confirms as the run's own: after an `ok` result, or an `error` result of a body that threw after starting its sequence, the steps above follow, and `STOP_TIMEOUT` counts from the result. After an `error` result of a body that started no sequence the run has nothing to stop: the stop ends at once, without an abort, since a sequence or an agent that runs then belongs to another client. Without a result by the deadline nothing is aborted, because whose a running sequence is stays unknown: it may be another client's, or the run's own with its result lost. The run ends as its stop does: a task run `ABORTED` by `ABORT`, `PREEMPTED` or `FAILED` has the reason `no result from the Scripting Agent`, a hook run `FAILED` the same reason; an `UNSAFE` run has the reason `unsafe conditions`, a deleted task the reason `deleted` and is removed, and a hook run `ABORTED` otherwise has no reason; a later end of that sequence is not counted for it, and the scheduler stops with Alert and `No result from the Scripting Agent, a running sequence was not aborted, the scheduler stopped`, leaving the sequence to the operator; while it runs, the wrapper of a later run refuses to start. A failure of the start after an `error` result of a body that threw after starting its sequence aborts at once. The failure at `START_TIMEOUT` after a Busy transition without a result is a stop while the run is starting: it waits for the late result as above, so a late `busy` result accounts the run as refused, and the sequence that became Busy is never aborted before a result confirms it.

### Observation data

The agent relates the frames to the task that produced them by changing `CCD_LOCAL_MODE` and the FITS headers of the "Imager Agent", the same properties `set_object_name()`, `set_directory()`, `set_subdirectory()` and `set_fits_header()` of `Sequencer.js` change. It does so itself, not in the wrapper script, because `Sequence.start()` returns immediately: nothing in the script could restore the state after a failure or an abort, while the agent observes the bus and knows when a run ends.

- The agent observes `DIR`, `SUBDIR` and `OBJECT` of `CCD_LOCAL_MODE` of the Imager Agent. When the scheduler starts, it keeps them as the original. The scheduler does not set the folder of a task in `DIR`: it sets it in `SUBDIR`, the subfolder template below `DIR` (see [Subfolders](../../../indigo_docs/CCD_DRIVER_SAVED_IMAGES.md#subfolders)), so the frames of every run stay in the tree that the Imager Agent lists for download and delete; `DIR` is only put back to the original after every run.
- The Imager Agent lists the files in the folders at most 4 levels below `DIR` (`AGENT_IMAGER_DOWNLOAD_FILES`, depth limit of the Imager Agent), so `<base>/<folder>` should stay within 4 levels. The folder of a run is one level, `<name>` or `<project>`, or two, `<project>/<name>`: with one level a `BASE` of up to 3 levels keeps the frames in the list (`scheduler/%N` has 2, the frames are in `DIR/scheduler/<night>/<name>/`, 3 levels below `DIR`), with two levels a `BASE` of up to 2 levels (`scheduler/%N/<project>/<name>` is exactly 4 levels below `DIR`); a deeper `BASE` puts them out of it, and so does a further subfolder that would make more than 4 levels in all. The frames are saved in any case, only the Imager Agent does not offer them for download and delete.
- The folder of a task is `<base>/<folder>` in `SUBDIR`, where `<base>` is `AGENT_SCHEDULER_DATA_DIR.BASE`, a subfolder prefix relative to `DIR` that may use the placeholders of `SUBDIR`, for example `scheduler/%N` (a folder per night); an empty `BASE` puts the task folders directly below `DIR`. The value replaces the original `SUBDIR` for the run, so folders never nest.
- `<folder>` follows the `FOLDER` (folder per task) and `PROJECT` (folder per project) items of `AGENT_SCHEDULER_DATA`: `<name>` with `FOLDER` only, `<project>` with `PROJECT` only, `<project>/<name>` with both, and no folder with neither, which leaves `SUBDIR` untouched. `<name>` is the task name, `<project>` the `@project` value of the task. A task without `@project` has no project level: with both items on it gets `<name>`, with `PROJECT` only no folder. `@folder <name>` replaces the task name and forces the task level also with `FOLDER` off, so with `PROJECT` on and `@project` set it is `<project>/<name>`; `@folder none` gives no folder at all, also with `PROJECT` on. `PROJECT` is off by default, and a configuration saved without it, by an earlier version, keeps it off. The `BASE` item keeps the value as it was set; in the `SUBDIR` prefix the scheduler sends, its separators become `/`, repeated and trailing separators are dropped and the characters that the CCD driver does not allow in a folder name are replaced by `_`; a relative `BASE` that `SUBDIR` refuses, with a `.` or `..` folder or with `%nS`, `%I` or `%M`, is refused with Alert and the previous value is kept.
- An absolute `BASE`, as an earlier version used, is still accepted when it is set, without the checks of a relative one (`/data/../x` too), and is migrated when a task folder is set: when it is `DIR` or below it and the part after `DIR` is a valid relative `BASE`, that part becomes the new `BASE`, which is published with a message and saved (`/data/archive/` with `DIR` `/data/` becomes `archive`); otherwise the folder is set in `DIR` as before `SUBDIR`, `<BASE>/<name>/`, with a warning that the frames are not listed by the Imager Agent, and `DIR` is restored after the run.
- A camera without `SUBDIR` (a driver older than `SUBDIR`) gets the folder in `DIR` as before (the placeholders of `BASE` are not expanded there), with a warning for every run, and `DIR` is restored after the run: `<DIR>/<BASE>/<name>/` for a relative `BASE`, `<DIR>/<name>/` for an empty `BASE` and `<BASE>/<name>/` for an absolute `BASE`, which is not migrated without `SUBDIR`.
- Before a task is sent to the Scripting Agent, in this order and on the same client connection: `OBJECT` is set to the task name (`OBJECT` item on), `SUBDIR` to `<base>/<folder>` (`FOLDER` or `PROJECT` item on, or `@folder`; `@folder none` suppresses it and leaves `SUBDIR` untouched; the base applies only when a folder is used), and the FITS headers `SCHTASK` (task name), `SCHRUN` (the [run ID](#task-and-run-ids), for example `'#42.3'`) and `SCHNIGHT` (date of the session night, the `NIGHT` column of the record of the run in the [history](#history-log), dated at the start of the run: the UTC date of the local mean solar time at the longitude of the site moved back by 12 hours, longitude 0 while the site is not known; `%N` of the file name template uses the time zone of the server instead and differs when it does not match the site) are set (`FITS` item on). The name of the task folder is the `@folder` value or the task name, the name of the project folder the `@project` value, each with the characters that the CCD driver does not allow in a file name replaced by `_`, `/` and `\` among them, so each is one folder level; `%` is replaced too, so a name never forms a placeholder of `SUBDIR` (`50% M%I` becomes `50_ M_I`), and a name `.` or `..` becomes `_`. The task folder name has at most 40 characters and the project folder name at most 56, as the keys allow, so `<project>/<name>` has at most 97 characters; a folder whose `<base>/<folder>` does not fit in the 511 characters of `SUBDIR` is not set. If the task has `@observer`, `@pi` or `@project`, the FITS headers `OBSERVER`, `PI_NAME` and `PROPID` are set with them in the same step (`FITS` item on); a key the task does not give sets no header and leaves an existing header of that name alone. After the run the scheduler removes exactly the headers it set. String values carry the FITS quotes, a quote in the value is doubled; the limit of 56 characters keeps the quoted value within the 58 characters that the CCD driver accepts.
- A hook is not labelled: it gets no `OBJECT`, no folder from the `FOLDER` or `PROJECT` item and no FITS headers, whatever `AGENT_SCHEDULER_DATA` and its header keys say. A hook may deselect or disconnect the camera, for example a shutdown hook with `select_imager_camera("NONE")`. That removes `CCD_LOCAL_MODE` from the Imager Agent while the camera keeps its values, so a restore at the end of the hook could not reach it, and the next start would take the folder of the hook as the original. Only an explicit `@folder <name>` in the header of the hook task sets `SUBDIR` to `<base>/<name>` for the hook run, or to `<base>/<project>/<name>` when `PROJECT` is on and the hook task has `@project`, and it is restored after the run as for a task; such a hook must not deselect or disconnect the camera. `@folder none` and a hook without `@folder` leave `SUBDIR` alone.
- Steps of the script (`set_object_name()`, `set_directory()`, `set_subdirectory()`, `set_fits_header()`) run later and win for the rest of the run; a `set_subdirectory()` step replaces the task folder of the scheduler; a `DIR` set by `set_directory()` keeps the `SUBDIR` of the scheduler below it.
- After every task run, whatever its outcome (succeeded, failed, preempted or aborted), including a stop that aborts it, `DIR`, `SUBDIR` and `OBJECT` return to the original captured at the start (for a camera without `SUBDIR` `DIR` and `OBJECT`) and `SCHTASK`, `SCHRUN`, `SCHNIGHT` and the headers set from `@observer`, `@pi` and `@project` are removed with `CCD_REMOVE_FITS_HEADER`. A directory or subfolder set by a script therefore does not outlive the run. A hook run with `@folder <name>` has `DIR`, `SUBDIR` and `OBJECT` returned in the same way; any other hook run sets nothing, so nothing is restored.
- Nothing is set or restored when the Imager Agent or its `CCD_LOCAL_MODE` is not known. The duration estimate never sets anything. A script that works with another imager agent gets no labels, as for the busy check on the "Imager Agent".
- `AGENT_SCHEDULER_DATA` and `AGENT_SCHEDULER_DATA_DIR` are saved with the other settings; a configuration saved without the `PROJECT` item keeps it off.

## Running a task

The scheduler has no copy of `Sequencer.js`. It uses the library embedded in the configured Scripting Agent, which publishes `indigo_drivers/agent_scripting/library/Sequencer.js` to scripts as the read-only global string `indigo_sequencer_source`, see [Sequencer.md](../../agent_scripting/library/Sequencer.md#use) and [MAKEFILES.md](../../../indigo_docs/MAKEFILES.md#embedded-files). A remote Scripting Agent therefore runs the library of its own INDIGO version.

The scheduler starts no task until the Scripting Agent is present. When the Scripting Agent does not yet define `SEQUENCE_STATE`, and the scheduler runs or a task needs an estimate, the scheduler loads the library through `AGENT_SCRIPTING_RUN_SCRIPT` with a short script that evaluates `indigo_sequencer_source` in global scope, `(0, eval)(indigo_sequencer_source)`, which has the same effect as sending the text. It sends the script at once after a change of the Scripting Agent and then at most every 30 seconds until `SEQUENCE_STATE` is defined. As long as `SEQUENCE_STATE` is defined it sends nothing, so it never loads the library under a running sequence. A library that a client loaded already, possibly of another version, is used as it is.

A Scripting Agent of an older INDIGO has no `indigo_sequencer_source`. The load script then reports `RESULT` `error` under its token in `SCHEDULER_RESULT`, and the scheduler says once for every appearance of the Scripting Agent: `The Scripting Agent '<name>' has no embedded Sequencer.js, update INDIGO on its host or load Sequencer.js from a client`. `REASON` stays `loading Sequencer.js`, and the load is retried every 30 seconds, so a library loaded later by a client, or the updated Scripting Agent, is used.

**Library reloads.** Some clients send the whole library again before every script they run. A reload keeps the `indigo_sequencer` object while it has a sequence running, and the flipper while a flip is enabled; only an idle sequencer is replaced. A client that runs a script during a scheduled task therefore does not disturb it.

**Wrapper script.** To estimate or run a task, the agent sends one wrapper script through `AGENT_SCRIPTING_RUN_SCRIPT`. The wrapper:

- defines `scheduler_task` with a unique token, see [The `scheduler_task` object](#the-scheduler_task-object);
- carries the task text as JSON-encoded string literals, one per line of the text joined with `+`, and evaluates it with `eval()` inside a function, so that the body's variables do not collide with other scripts in the shared interpreter;
- is formatted for people, since the Scripting Agent shows and logs it: tab indentation, short comments naming its parts and long property definitions split over lines; the take, release, load and validation scripts are formatted the same way;
- catches every error, including syntax errors;
- in estimation mode, replaces `Sequence.prototype.start()` as described in [Task duration](#task-duration);
- for a run that gets the [task defaults](#task-defaults), evaluates their text first, with `start()` replaced by a function that captures their sequence, then replaces `start()` for the body by a function that calls `this.prepend_defaults(defaults)` and the `start()` it replaced; every replacement is restored in `finally`, in the reverse order, also after an error in the defaults or the body. Defaults that build no sequence give the error `the defaults did not build a sequence`. When `Sequencer.js` has no `prepend_defaults()`, the body runs without the defaults and the `ok` result carries the message `defaults unsupported`; an estimate, which never includes the defaults, and a run without defaults have no defaults code: no merge patch and no `scheduler_unsupported`, and such a run has no inner `try`/`finally` around the body, as it has nothing to restore;
- to run a task or hook, checks `indigo_sequencer.sequence` in the same evaluation as the body, so that no other script can come in between: when a sequence runs already, it reports `busy` with the message `another sequence is running` without evaluating the body, and when the body leaves it null, that is starts no sequence, it reports the error `the task did not start a sequence`; a Scripting Agent without `Sequencer.js` gives the error `Sequencer.js is not loaded`;
- reports the outcome in the `SCHEDULER_RESULT` property of the Scripting Agent, with the items `TOKEN`, `RESULT` (`ok`, `busy` or `error`) and `MESSAGE`.

The agent relies on its token, not on the state of `AGENT_SCRIPTING_RUN_SCRIPT`. That property is shared by all clients, so its state cannot tell whose script failed.

**Result of a run.** The agent watches:

- `SCHEDULER_RESULT` with its token: `error` means the task failed to start, and `MESSAGE` becomes the failure reason in the run history. When `SEQUENCE_STATE` is Busy at an `error` result, the body threw after it started its sequence, which is aborted before the run ends as a failure.
- The `ok` result marks the start: the wrapper confirmed that the body started its own sequence, whose Busy update `Sequencer.js` publishes before the result and whose end after it. A Busy transition before the result is not taken as the start, since it may belong to a sequence another client started after the scheduler decided to start the run. If no result arrives within `START_TIMEOUT` seconds, the start fails with `no result from the Scripting Agent`; when a sequence became Busy meanwhile, the failure is a [stop while the run is starting](#aborting-a-sequence), which aborts that sequence only after a late result confirms it as the run's own.
- The `busy` result means that another client's sequence was started after the scheduler decided to start the run and before the wrapper was evaluated. No run took place: the task is QUEUED again (`REFUSED` in [Task state transitions](#task-state-transitions)) without a retry used, a hook is due again as before its start, the run number is given back and the running record is dropped, so the [run history](#run-history) has neither a row nor a gap for it. The agent says `Task '<name>' not started, another sequence is running` (`Hook '<name>' ...` for a hook), `REASON` is `another sequence is running`, and the task or hook runs at a later decision once that sequence ended. A refused `SAFE` hook is not run again: the hold has ended, and the scheduler continues in standby as without one, so the `RESUME` hook prepares before the next task. A refused `SHUTDOWN` hook cannot run while the other sequence runs, which is told as for a sequence started by hand.
- After the start, Busy → Ok means success.
- Busy → Alert means failure, unless the agent itself aborted the sequence. The reason of the failure is `SEQUENCE_FAILURE.MESSAGE`, which `Sequencer.js` publishes before that update: the failure message of the step that ended the sequence, or empty after an abort by hand. The agent forgets the value at the start of a task and at every transition to Busy, so a reason from an earlier run is never reused.

A failed start counts as a task failure; a refused one does not.

A sequence started by hand, outside the scheduler, keeps `SEQUENCE_STATE` Busy. The scheduler does not start a task while such a sequence runs. An eligible urgent task aborts it like a preempted task, and the [unsafe hold](#unsafe-hold) aborts one that runs when the hold begins.

## Implementation phases

Phases 1 to 6, 8, 9a, 9b, 10 and 11 are implemented. Phase 7 is planned.

1. This design document.
2. Scheduler Agent core in `indigo_drivers/agent_scheduler/`, built in this order:
   1. header parser and validation;
   2. task store, properties and persistence;
   3. wrapper script, run, abort and urgent preemption, including the `Sequencer.js` change that keeps a running sequence on a library reload. This is the riskiest part and gets the most extensive tests;
   4. ephemeris grid and constraint engine;
   5. selection and scheduler control.

   The agent is registered in the server, the build and the project files, and documented in `PROPERTIES.md`.
3. Phase 3, in two parts:
   - 3a: startup, shutdown and idle hooks, run history, duration estimate and measurement, including `Sequence.prototype.estimate()` in `Sequencer.js` with its documentation in `Sequencer.md` and its tests. Scoring weights, repeat and retry and the Lorentzian moon limit came with phase 2.
   - 3b: night plan preview, with the per-task constraint tables that make the next-start search cheap.
4. Configurable agents: `AGENT_SCHEDULER_AGENTS` with the per-role selectors replaces the fixed agent names, and the scheduler owns the sequencer from `START` to the stop, see [Agent configuration](#agent-configuration) and [Ownership of the sequencer](#ownership-of-the-sequencer). It replaces the earlier plan of a filter agent with `FILTER_RELATED_AGENT_LIST`.
5. Night hooks: the night limit, the `NIGHT_START`, `NIGHT_END` and `RESUME` hooks and the standby state in the module `indigo_agent_scheduler_night.c`, as described in [Night hooks](#night-hooks).
6. Safety: the unsafe hold driven by `AGENT_AUX_SAFETY` of the Auxiliary Agent, with the `UNSAFE` and `SAFE` hooks, `SAFE_DELAY` and `AGENT_SCHEDULER_SAFETY_MISSING`, as described in [Unsafe hold](#unsafe-hold). It replaces the earlier plan of a warning and an alert level with debounce and grace period.
7. Optional extensions:
   - `@timeout minutes`: a hard limit on the length of one run, independent of `@duration`, which stays a planning value. When a run exceeds it, the agent aborts the run the same way as `ABORT` (the sequence, then the Guider Agent, waiting at most `STOP_TIMEOUT`) and counts it as a failure: the history records `timed out`, and `@retry` decides whether the task runs again. Hook tasks and urgent tasks obey it too. Without the key, runs are not limited, as now;
   - `@window` times in a local time zone;
   - image grading;
   - mosaics;
   - a GCN/VOEvent bridge that writes `AGENT_SCHEDULER_URGENT_TASK`.
8. Internal structure: the agent split into pure, unit-tested modules and bus-side files, with one decision point, the publication at the end of a pass and the transition tables in the code, and the library taken from the Scripting Agent's embedded `Sequencer.js`, as described in [Implementation](#implementation). The property API, the behaviour and the saved configuration did not change.
9. Sky condition constraints, as described in [Sky condition constraints](#sky-condition-constraints):
   - 9a: `@transparency` and `@sky` from the combined `AUX_CLOUD` and `AUX_WEATHER` of the Auxiliary Agent, `@conditions` with `continue` and `abort`, `CONDITIONS_HOLD` and `CONDITIONS_STALE`;
   - 9b: `@seeing` from `SEEING` of `AUX_WEATHER` of the Auxiliary Agent, scaled to the airmass of the target.
10. [Task defaults](#task-defaults): `DEFAULTS` of `AGENT_SCHEDULER_HOOKS`, `@defaults`, the merge in the wrapper and the validation, with `Sequence.prototype.check_defaults()`, `prepend_defaults()` and the tolerant run of the default steps in `Sequencer.js`, and the `Restore defaults` row among the event hooks, the `@defaults` field, the badge and the Alert text in `scheduler.html`.
11. [Project time accounting](#project-time-accounting): the semesters, the projects and their allocations in the modules `_semesters.c`, `_projects.c`, `_ledger.c`, `_accounting.c` and `_accounting_props.c`, the start rule in the selection, the balances in both plans, the charge at the end of a run, the adjustments, the balances at the end of a semester, the added columns of the task list and the history, and the Projects tab of `scheduler.html`.

## Testing

- Unit tests for the header parser (`test_agent_scheduler_header`) cover:
  - every key and its defaults;
  - case-insensitivity, whitespace, CRLF and byte-order mark handling;
  - every invalid input, among them a task name starting with `#`, a header line of 256 characters or more, `@` without a key or a key with another character, `@ha` without `..`, sexagesimal values with 60 minutes or seconds, a fraction before the last part, four parts or a trailing colon, and absolute `@window` dates that do not exist;
  - RA `24:00:00` normalised to 0;
  - `@defaults`: `yes` and `no` in any case, the default `yes`, the rejection with `@priority hook`, a wrong or missing value and a repeated key;
  - `@motion`: the three units in any case, the rates kept as written with the matching `set_object_motion()` unit, signed and zero rates, the limit of 3600 arcsec/s in every unit, an unknown or missing unit, malformed numbers (words, exponents, hexadecimal, infinity, sexagesimal), a repeated key and `@motion` without `@target`;
  - the folder of a run (`indigo_scheduler_run_folder()`): the four combinations of `FOLDER` and `PROJECT`, a task without `@project`, `@folder <name>` and `@folder none` with `PROJECT`, a hook with and without `@folder`, each level sanitized and the longest names fitting.
- Unit tests for the constraint engine (`test_agent_scheduler_sky`) use fixed dates and sites with known sun, moon and target positions, including the Lorentzian limit, a polar site and nightly windows across midnight.
- Unit tests of the global altitude limits (`test_agent_scheduler_sky`): the global minimum beating a lower `@altitude` and the reverse, the maximum rejecting points, tasks without `@target` unaffected, and the reachability cases (horizon, empty range, upper culmination below the effective minimum, lower culmination above the maximum) in both hemispheres and without a site.
- Unit tests (`test_agent_scheduler_sky`) compare the per-task constraint tables with a direct evaluation of the constraints for random tasks and times, including the failure reasons.
- Unit tests for the night plan simulation (`test_agent_scheduler_plan`) cover the score, the order and times, ties, urgent tasks first, the running task first, repeats with intervals, unschedulable tasks, windows, the end of the night and the run limit. The runs kept clear of urgent starts, for both strategies: an urgent window, one that opens between two grid points, a rising target, a seeing limit, repeat and retry delays, hooks, a filler task that is ready or becomes eligible later, a run ending exactly at and a second after the urgent start, nothing fitting, urgent tasks that cannot run, the running task interrupted with `@preempted retry` and `fail` and not interrupted when a stop is requested, a previous VISIBILITY plan made before the urgent task was added, and 100 random queues in which no run is in progress at an urgent start and COMPACT never waits without need.
- Unit tests of the [strategies](#strategies) (`test_agent_scheduler_plan`): the run quality; the COMPACT plan equal, run for run, to an independent greedy reference on random queues of 4 to 128 tasks; the owner's night of 19 November 2026 planned for visibility with all six runs, each at least 90 % and a mean of at least 95 %, and Jellyfish centred on its transit within half an hour; 250 seeded random queues (200 of 3 to 10 tasks, 50 crowded ones of 12 to 20) never planning fewer runs per task than COMPACT nor a lower `J` at the same runs; on the same queues every run eligible over its whole duration, after its delay, without overlap and with the repeat spacing; the dynamic programme equal to the enumeration of all start minutes for an implied spacing, adjacent runs, a span across another run and a hook within a gap; urgent runs at their COMPACT starts; a plan with odd-second durations and start time starting each run either at the end of the previous one or on a whole minute at least a minute later, a plan computed at odd seconds through the night starting its first run exactly now, and on 400 random nights with the flip enabled no run moved before its whole minute flipping where the whole minute does not; an absolute window, a nightly window and `@ha` bounding the starts; night hooks and a running hook; the running task first and its repeat delay; a task without `@target` at its earliest start in its place; on 60 seeded queues a plan computed again after every planned run keeping the rest of the plan unless it finds more runs; on 60 seeded queues with every priority class, a plan computed again every 1003 s while the scheduler waits, at the planned start and a second after it, keeping its first run and start (the start becomes now once it is due); the 39th of these queues, at the moment its COMPACT plan has a higher `J`, keeping its plan when passed with starts and replacing it when passed as an order alone; a kept plan in a worse order than the best one keeping its order and starts; a kept plan whose run fits only at a start 30 s past a minute keeping that run; the owner's night with a running task that ends 6 minutes early or 2 minutes late, planned again from the order alone, starting the next run at the real end; the same plan for the same inputs and the previous plan winning a tie; more than 64 runs giving the COMPACT plan and an order with two overlapping spans not arranged; and 64 targets of 5 minutes with and without windows, 128 tasks and the random queues within the work budget and two seconds; a full table of 1024 tasks in which only the last can run planning it with both strategies, and a call with one task more taking only the first 1024; the run limit cutting a plan of 256 runs off at the end of its last task run, a task able to start after it left out by the limit and one whose window was taken by the planned runs not, and 255 runs with the night end hook as the 256th entry not cut. A unit test of the night computation checks that a rebuild with the same site, limit and offsets counts as no change, which keeps a VISIBILITY plan over the hourly rebuild. The dynamic programme of VISIBILITY equals the enumeration of all start minutes also for a repeat spacing of more than 120 minutes across a span with another run between, which is counted in units of several minutes.
- The benchmark `bench_scheduler_plan` (`make -C indigo_test benchmark`) executes 1000 seeded random nights with both strategies, planning again after every run, and reports the runs, the mean and weighted quality, the nights with fewer runs than COMPACT, the constraint violations of the executed runs, the plan changes and the plan time. It then executes a night of a full table of 1024 random tasks with COMPACT and VISIBILITY, once with every task able to run and once with 64 of them spread over the table, and reports the tasks able to run, the tasks that ran and the highest index among them, the runs, the violations and the plan times. With `--weather clear|variable|bad [nights]` the random nights and the full table are executed with measured [sky condition constraints](#sky-condition-constraints) in a seeded weather scenario: the tasks keep the targets of the clear benchmark and get `@transparency`, `@sky`, `@seeing` and `@conditions abort` from a generator of their own, and the weather of every 5 minutes is a Markov chain of the cloud level (photometric, clear, cirrus, overcast) with the seeing, the sky brightness and, in variable and bad weather, sensor gaps. The night follows the agent: the plan input of `scheduler_plan_input()`, the verdicts of `scheduler_track_conditions()`, a new plan when a settled verdict differs from the planned one, a start only when `scheduler_conditions_met()` allows it, overcast as unsafe weather aborting every run, `@conditions abort` after `CONDITIONS_HOLD` and an aborted run retried. It reports per strategy the runs and hours, the weighted quality, the violations, the runs aborted by unsafe weather and by `@conditions abort`, the hours lost in aborted runs and completed under failing conditions, the refused starts, the plans made again for the weather and the plan changes, the plan time of every plan (mean, median, p95, p99, max) and the cost of the per-pass tracking of the conditions. `--weather-season clear|variable|bad [nights]` executes the season of the benchmark in the same weather. The task tables of the benchmark are allocated on the heap, so the plan time does not depend on the static layout of the program.
- Unit tests of the task record (`test_agent_scheduler_task`): the saved `STATUS` format and its round trip, `RUNNING` saved and restored as `RETRY` and `WAITING` as `QUEUED`, unknown keys and values ignored, the duration sources in order (`@duration`, measured, estimated, default) and the clamp to 1 minute and 24 hours, the state predicates, and every transition of [Task states](#task-states): creation with a copy of the text, an edit, a selection, a start, a start the wrapper refused keeping the runs and retries, a success with and without runs left, a failure with and without retries left, each stop reason with and without `@preempted fail`, the delays and the retry counting, the expiry at the end of an absolute window, `RESET`, the removal and counting of a one-off urgent task, the task ID and the next run number in `STATUS` (an invalid ID or a run number below 1 ignored, both kept by `RESET`), the task references `#<id>` and names, and that the transition table in `indigo_agent_scheduler_task.c` lists exactly the transitions the functions make.
- Unit tests of the run results (`test_agent_scheduler_history`): the record state of each result, and the `SAFETY` item of `RESTORE_STATE` with its ISO time, the unsafe save counting until now and invalid values ignored. The views built from the record store are tested with it (`test_agent_scheduler_records`): the plan (the running run, then the planned records), the timeline (the finished records of the window of hours, the active event, the running run and the planned records in start order, every row parsed back), `NEXT` and `LAST`, a new plan replacing only the planned records, and an unknown `KIND` or `TARGET_TYPE` refused when the header names the column, and the three values of `TARGET_TYPE`.
- Unit tests of the record store (`test_agent_scheduler_records`): the two ISO conversions and their strict format, the night date at eastern and western longitudes, the golden rows of a run, a hook and an event, the round trip of a row with ` | ` in the reason and of the longest fields, tabs and line breaks replaced, invalid rows refused, the layout of a header with a column added before `REASON`, the store with its limit, which drops the oldest records, and the log file: the header of a new file, the newest rows of the limit read from the end, a partial last line ignored and ended before the next row, the highest IDs, and the clear, which leaves only the header line, also after a partial last line, with the next row following it, and the log kept by a clear (`log_archive`): its dated name, the numbers of a taken name, a log without rows not kept, a partial last line and a log that cannot be read kept, and the old log left in place when it cannot be renamed or the new one cannot be written; a log of an earlier version with a `FOLDER` column (`log_of_an_earlier_version`): its rows kept, the current header line written once before the first new row, every row read by the columns of the nearest header line above it, and a partial last line ended before that header line; a log with CRLF line ends in any of its lines read as one with LF, in both layouts (`log_with_crlf_line_ends`); 40 changes of the layout, 1 MB of random bytes between two rows and 100000 rows (`log_with_many_header_lines`, `log_with_random_bytes`, `log_with_many_rows`).
- Unit tests of the scripting protocol (`test_agent_scheduler_script`): the task and estimate wrapper scripts, the wrappers with [task defaults](#task-defaults) and the order in which they replace and restore `start()`, the wrappers without defaults and the estimate wrapper of a task with defaults free of defaults code, the task and the defaults given back byte for byte by their string literals, the validation script of the defaults, the task wrapper with its checks of `indigo_sequencer.sequence` before and after the body, and the take and release scripts of the sequencer, byte for byte, with a local Scripting Agent and with one on another host, agents on its host, on a third host and local, and task names and texts with quotes, backslashes, tabs, line breaks and U+2028 and U+2029; the JSON string literals with their escapes; the agent names as the Scripting Agent knows them, its own host suffix stripped and every other kept; and the reading of an estimate: unsupported, unknown, the frame and operation overheads added, the clamp to 0 and to 24 hours, a result that is not finite, a script error, and no result or no counts.
- Unit tests of the observation (`test_agent_scheduler_observe`), the reducers the client callbacks call for every definition, update and deletion of another device's property: a Busy sequence and its end counted, also a sequence shorter than a pass, with the failure message of an Alert end; the appearances of the Scripting Agent and what its restart loses; results and estimate counts of an earlier token ignored; what a run result tells: a `busy` result started no sequence, after `ok` the Busy sequence is the body's own, after `error` only one still Busy, and the ends counted before the result are not its own; the token of the library load and the missing library; the takes and releases of the sequencer matched to `SEQUENCER_OWNER`, takes that changed nothing, a release by hand and a reported token ending the scripts up to it; the busy bits of the agents, with the solver selected by `Sequencer.js` on the host of a remote Scripting Agent, another solver and a configured one; at most 16 present agents per role; the naming rules of the roles; and the meridian flip, the site, the imager context and the safety light.
- Unit tests of the [sky condition constraints](#sky-condition-constraints): the keys, their defaults, ranges and case, the rejected values and the rejection with `@priority hook` (`test_agent_scheduler_header`); the readings of `AUX_CLOUD` and `AUX_WEATHER`, the worst lit level, no reading while Alert, the worst value between two passes, the deletions and a remote Auxiliary Agent (`test_agent_scheduler_observe`); the age of a reading and `CONDITIONS_STALE`, every transparency level against every `@transparency` with the missing transparency assumed clear and the reasons, `@sky`, `@seeing` as it is and scaled by airmass^0.6, the airmass interpolated on the target grid, the verdict over the passes with the hold, a dip shorter than a pass and the settled verdict, the WAITING reasons after the sky reasons, urgent tasks, the replanning trigger and the plan input (`test_agent_scheduler_select`); a blocked task and the airmass limit of the seeing in COMPACT and VISIBILITY plans and a blocked running task (`test_agent_scheduler_plan`); the verdict kept by an edit and a reset and not saved, and the `CONDITIONS` transition of `@conditions abort` with `@preempted`, a one-off urgent task kept when retried and removed when failed (`test_agent_scheduler_task`).
- Unit tests of the safety evaluation (`test_agent_scheduler_safety`): the first Ok after the attach safe at once and the wait before it starting no `SAFE_DELAY`, an Alert shorter than a pass counted once, an Alert unsafe while it lasts, missing information (Idle, Busy, no property) with and without `Treat as unsafe`, and the `SAFE_DELAY` timing of the hold.
- Unit tests of the selection (`test_agent_scheduler_select`): the hook kinds and their order, the task named as the task defaults being a hook with the priority `hook defaults` that is never selected, the flag `no defaults` of a task with `@defaults no` and none for a hook, hooks named by `#<id>`, a score tie and the plan input going to the lower task ID whatever the slots, hooks never selected, the urgent task submitted first, the best score and the VISIBILITY plan deciding among the candidates, pending estimates (nothing but an urgent task starts), the WAITING reasons with " before the end of the run" when the constraints fail only later in the run, "no tasks" and "no task is ready", the tasks held back for an urgent one by its window, its delays, its rising target and its measured sky conditions with their reason, the shorter task selected instead, urgent tasks that cannot run holding nothing back, the all-finished rule, the task list rows (`STATE`, `FLAGS`, `REASON`, `NEXT`, `LAST`, `TARGET_TYPE`) and the state of the list, the `REASON` `paused` of the running task while paused and the hooks exempt from the pause, the input of the night plan compared field by field with the rules of [Night plan preview](#night-plan-preview), a task without sky data checked as with an unknown site while a task without sky constraints stays eligible, and a seeded regression of 500 random task sets and times recorded from the first version of the module (its hash covers the task list rows since the text tables; the selection values are those of the first version, except four cases in which a task is now held back for an urgent one; the random sets use the 128 slots of that version and draw every random value in a statement of its own, so they do not depend on the order in which a compiler evaluates function arguments).
- Unit tests of the run phase and process transitions (`test_agent_scheduler_phase`): the transition tables the executor checks every change of the run phase, the stop reason and the process state against, row by row and compared with every pair of states; every state reachable and the idle phase and the stopped process reachable from every state; and the process state derived from the started, stop requested and automatic stop flags and the hold.
- Unit tests of the [project time accounting](#project-time-accounting), one program per module:
  - `test_agent_scheduler_semesters`: the name rule, the order by `START`, the overlap and open semester rules, the current and the next semester, the semesters due for their balances and the texts;
  - `test_agent_scheduler_projects`: the ID and title rules, the order and the matching without regard to case, the limit of 256 projects and the project of a task;
  - `test_agent_scheduler_ledger`: the hours parsed and written, an allocation with its charges and adjustments, the copy and the removal of allocations, the saved form and the texts of the history events;
  - `test_agent_scheduler_accounting`: the flags, the start rule, the plan input of a task, the reasons of an unplanned task and the rows of `AGENT_SCHEDULER_PROJECTS`;
  - `test_agent_scheduler_select`: deferred tasks in the selection, urgent tasks and hooks, and the automatic stop with only deferred tasks left and with a task that waits for the next semester.
- The page tests (`test_scheduler_page.js`) cover the accounting in `scheduler.html`: the Projects tab with its two views, the hours cells, the dialogs, the answers of the agent, and the project in the task list, the history and the task editor.
- The [night hooks](#night-hooks) are tested in three layers:
  - Unit tests of the night computation (`test_agent_scheduler_night`) on fixed dates and sites: night ends that lie on the civil, nautical and astronomical limits; the three limits nested; both offsets, negative and positive and clamped at ±240 minutes; offsets that leave no night and offsets that merge nights; a summer without astronomical night, polar day and polar night; the night ends at every longitude at the March equinox, when the right ascension of the Sun passes 0h; and the lookups.
  - Unit tests of the hook decisions over synthetic nights: `NIGHT_START` and `NIGHT_END` once per night over three nights; `START` during the day and the night, and `GRACEFUL_STOP` and `START` within one night; night boundaries passing while a task runs, a task spanning the end of one night and the start of the next, and a task covering a whole night; a night without work; work that appears late; a night that loses its work; nights recomputed with moved ends or for a new site; the polar night; and three real nights with hourly recomputation, where every hook falls within a degree of the limit.
  - A unit test of the plan simulation with hook runs: a hook before a run delays it, a hook due during a run follows it, a hook at the end is planned and a hook after it is not.
  - Integration tests move the stand-in site's longitude so that dusk or dawn falls a few seconds ahead, using the agent's own night computation. They cover: the night hooks at dusk and dawn with their order around the task, the night hooks in the plan, `IDLE` before the night, again after the task and not after `NIGHT_END`; a night without work skipping both hooks with the message, and a task uploaded later in that night running `NIGHT_START` first and `NIGHT_END` at dawn; a night without work and without night hooks staying silent; `RESUME` after `IDLE` and only in standby; `IDLE` without `RESUME` running once per idle period as before; a failed `NIGHT_START` and a failed `RESUME` running `SHUTDOWN` and stopping with Alert; `STARTUP` and `NIGHT_START` naming one task that runs once; with `VISIBILITY`, `START` during the night, a shared `STARTUP` and `NIGHT_START` task ending a minute before its `@duration` and a setting target, the target starting right after the hook with no night start hook in the plan, and different `STARTUP` and `NIGHT_START` tasks both running in order before the target; a night hook naming a missing task; a day without astronomical night near the pole with the message and without a plan item; a running startup hook and a running night start hook shown as the Busy first item of the plan, without a duplicate planned item and with the following run starting at the hook's expected end; a running startup hook that shares its task with the night start hook keeping tonight's planned night start item during the day, and listed once when started at night; a running night end hook without a planned duplicate; and the night limit, offsets and hook items across a restart.
  - The server acceptance test also runs device tasks: an LRGB sequence on the wheel of the simulated camera with named filters, checking the frames per filter and their `FILTER`, `IMAGETYP`, `EXPTIME` and mount position (`OBJCTRA`, `OBJCTDEC`) keywords, a dark and a bias frame; two targets uploaded in the reverse of their priority order, run in priority order with each frame pointing at its own target and a repeated task capturing in every run; and a missing filter and a missing camera failing their tasks, with one retry, no frames and the next task running.
  - The server acceptance test runs the [unsafe hold](#unsafe-hold) with the Weather Station Simulator of the aux simulator selected in the Auxiliary Agent: wind above the `AUX_WIND_THRESHOLDS` `STRONG` threshold during a capture turns `AUX_WEATHER_SAFETY` and `AGENT_AUX_SAFETY` Alert with the wind reason, the scheduler holds, the capture is aborted with an `UNSAFE` history entry and the `UNSAFE` hook runs once; after calm wind and a gust shorter than the evaluation interval, which restarts the delay, the hold ends no earlier than `SAFE_DELAY`, the `SAFE` hook runs, and the task runs again without a used retry and completes, with consistent counters and history.
  - The server acceptance test adds one night with the simulators: a night without work does not run `NIGHT_START`; a task uploaded in the night makes `NIGHT_START` turn the CCD cooler on at 20 °C and unpark the mount; moving the site to noon ends the night, and `NIGHT_END` turns the cooler off and parks the mount.
  - The server acceptance test runs a task with `@folder` and the base `scheduler/%-N` with the camera simulator: its frames are saved in `DIR/scheduler/<night>/<folder>/`, `DIR` stays unchanged during the run, `SUBDIR` is restored after it and the history row is `SUCCEEDED`.
- A two-server stress test (`make -C indigo_test test-scheduler-two-servers`, `integration/run_scheduler_two_servers.py`) runs the Scheduler Agent in one private `indigo_server` and the Imager Agent and the CCD simulator in a second one, connected with the remote-server option through a relay of the test, once with the Scripting Agent on the second server and once on the first. The agents are configured in `AGENT_SCHEDULER_AGENTS` with their ` @ host` names. Each topology sets `DIR` of the Imager Agent and the relative `AGENT_SCHEDULER_DATA_DIR.BASE` `scheduler`, and runs a queue of 12 short capture tasks to completion, with one start, one completion, one `SUCCEEDED` history entry and the expected frames in each task folder `DIR/scheduler/<task>/`, which the scheduler sets in `SUBDIR`, whose `SCHTASK` keyword names the task, and with `DIR` and `SUBDIR` of the Imager Agent back to their values after the queue; starts and aborts the queue four times during captures, without a used retry, and then completes it; and cuts the link during a run: a remote Scripting Agent fails the run with `the Scripting Agent or Sequencer.js disappeared` and the retry runs after the reconnection, once the cut-off run, which goes on in the second server where nothing can abort it, has captured all its frames, so the task folder holds the frames of both runs, while a local Scripting Agent keeps the run, which completes with the batch that went on in the second server. Both servers must exit with 0 and leave no process, bound port or partial file.
- A performance test computes the night plan for 128 tasks and checks that it completes within one second on a Raspberry Pi 4.
- Unit tests of the [moving targets](#moving-targets): `scheduler_task.ra_rate`, `dec_rate` and `rate_unit` in the task and estimate wrappers, absent without `@motion` (`test_agent_scheduler_script`); `MOUNT_TRACK_RATE_OFFSET` of the configured Mount Agent observed with and without its `DEC` item, not that of another device, and forgotten when it or all properties of the Mount Agent are deleted (`test_agent_scheduler_observe`).
- Unit tests of `@orbit`: the orbit code of `indigocat` against reference vectors and positions of JPL Horizons for an asteroid, a periodic, a near-parabolic and a hyperbolic comet, the topocentric parallax of a close approach, five near-Earth asteroids from 0.21 to 0.0008 AU, Eros and Phaethon up to 60 days from the epoch of their elements, the three close approaches at the encounter, the rates and the Minor Planet Center line formats (`test_indigocat_orbit`); the key forms, the errors, the exclusivity with `@target` and `@motion` and the epoch warning (`test_agent_scheduler_header`); the target grid against direct positions, the culmination, the runnable nights and the reachability of a moving target, and a fixed target bit-identical with and without the Earth samples (`test_agent_scheduler_sky`); the position and the rates passed to the body (`test_agent_scheduler_script`). The integration test runs an `@orbit` task and compares the position and the rates its body receives with the topocentric values at the start of the run.
- Integration tests (`test_agent_scheduler`, 402 cases, also built with AddressSanitizer as `test_agent_scheduler_asan`) run the Scheduler Agent with the Scripting Agent and stand-in Mount and Guider Agents; a server acceptance test runs it in `indigo_server` with the Imager, Mount, Guider and Auxiliary Agents and the CCD, mount and aux simulators. Together they cover:
  - upload, download, edit, rename and persistence across restarts, including restored counters, measured durations and history, a saved task that no longer validates, a `disabled=` key in a saved status ignored as an unknown key, and an edit queued behind the delete of its task, also when a new task takes the slot, answered with `Task #<id> no longer exists` without touching the new task;
  - task and run IDs: commands, deletes and hooks by `#<id>` and by name, `NAME` of the reset command emptied after each request and `Task '<name>' not found` for an unknown or malformed name, the resets and deletes of two clients interleaved in the agent's queue each reaching the task named in its own request, the task list items in ID order, names starting with `#` refused at upload, urgent submission and edit, IDs never given again after a delete, `DELETE_ALL` and a restart, a saved counter below a stored ID raised at the load, the IDs used up (uploads and urgent submissions refused, also after a restart, and a saved ID out of range replaced), `AGENT_SCHEDULER_RESTORE_STATE` published empty and refused to clients, the text of `AGENT_SCHEDULER_TASK_<id>` byte for byte after an add, an edit and a restart, a score tie going to the lower ID when the newer task takes the slot of a deleted one, and the run numbers in `SCHRUN` and in the saved status counting preempted, failed and hook runs and continuing after a restart and a reset;
  - a body that throws or has a syntax error being flagged `script error` by its estimate and never run;
  - the state of `AGENT_SCHEDULER_TASK_<id>` following the estimate: Busy after an upload while no Scripting Agent is present and Ok after its estimate, a Busy task edited (still Busy with the new text) and deleted, Busy and then Alert with the message after an edit introducing a syntax error and after a reset of it, Busy and then Ok after the fix, and Busy after a restore without the Scripting Agent;
  - a task name containing quotes and backslashes reaching the body unchanged;
  - the task folders: the folder of a task set in `SUBDIR` as `<BASE>/<folder>` with `DIR` unchanged, `SUBDIR` restored after the run and no warning; a relative `BASE` with placeholders used as the subfolder prefix, its separators sent as `/` with repeated and trailing ones dropped, and the values that `SUBDIR` refuses (`../up`, `a/./b`, `a/%I`, `a/%3S`, `a/%M`) refused with Alert, the previous value kept; an absolute `BASE` below `DIR` migrated to the part after `DIR` with a message and saved; an absolute `BASE` outside `DIR` setting `<BASE>/<name>/` in `DIR` with a warning, `DIR` restored after the run and `SUBDIR` untouched; and a camera without `SUBDIR` getting `<DIR>/<BASE>/<name>/` with a warning, `DIR` and `OBJECT` restored; the folder per project: the four combinations of `FOLDER` and `PROJECT`, each folder restored after its run, a task without `@project`, `@folder <name>` below the project folder, `@folder none`, sanitized names and `<BASE>/<project>/<name>` 4 levels below `DIR`, a hook with `@folder <name>` below the project folder and a hook without `@folder` unlabelled, `<DIR>/<BASE>/<project>/<name>/` for a camera without `SUBDIR`, `PROJECT` off by default, saved and kept off by a configuration saved without it;
  - a client loading `Sequencer.js` and running a script while a scheduled sequence runs, without disturbing it;
  - the library loaded from the Scripting Agent's embedded `Sequencer.js`, and a Scripting Agent of an older INDIGO without it: the message told once per appearance of the agent, `REASON` staying `loading Sequencer.js` and the load retried every 30 seconds;
  - task ordering, and a task uploaded during a run not interrupting it;
  - a task waiting for its window, and a task not started when its duration does not fit;
  - urgent preemption, with the simulators for both `@preempted retry` and `@preempted fail`: the exposure is aborted, guiding stops, the agents become idle, the urgent task runs, and the preempted task becomes RETRY and later reruns, or becomes FAILED and never runs again;
  - an urgent task inserted while one task runs and another of higher priority, uploaded during the run, waits: the urgent task runs first and is shown running in the night plan; then the normal rules apply, so the waiting task runs before the retried one, and a failed task leaves the plan and never runs again; the preemption uses no retry;
  - an urgent task that is not yet eligible not preempting the running task;
  - an urgent task known in advance interrupting no run: with a window that opens later, for both strategies, the short task runs before it, the long one waits with its reason in the task list and in `REASON`, and the urgent task starts when its window opens; with a repeat delay the long task waits for the last urgent run;
  - an urgent task with a window submitted during a run that lasts beyond it: the plan ends the run at the urgent start and lists its retry, and the preemption follows; with `VISIBILITY` no plan is computed while nothing changes until then;
  - `GRACEFUL_STOP` during such a run, with both strategies: the plan shows the run to its end without a retry, also with an urgent task that is ready, a `START` that cancels the stop brings the interruption back, no plan is computed with `VISIBILITY` while nothing changes, and the run completes;
  - the reason `would be interrupted by …` of an `UNPLANNED` task that fits nowhere between the runs of a repeating urgent task, and `no time left tonight` when other runs took the time;
  - the `IDLE` hook not running with `COMPACT` while tasks are held back for an urgent task due within `IDLE_HOOK_DELAY`;
  - a second urgent task waiting for the first;
  - an urgent task submitted while the scheduler is stopped;
  - expiry, including a repeating task with some runs completed;
  - the night plan preview: expected order and times of several tasks with different windows and priorities, repeats, only planned runs listed with the run numbers they get, `unplanned` tasks with the reason in the task list, set when a task finds no room and cleared when it is planned again, never for a hook, a running or a finished task, and recomputation after an upload, an urgent submission and a task ending early;
  - `Sequence.prototype.estimate()` in the sequencer tests: every counted builder, the per-type counts of the slow steps, `repeat()` and the `unknown` flag;
  - the duration: estimates for bodies with `repeat()`, captures, slow steps, operations and fixed waits; `AGENT_SCHEDULER_OPERATION_DURATIONS` with its defaults, a changed duration applying to the next estimate and saved with the configuration, `FRAME_OVERHEAD` and `OPERATION_OVERHEAD` 1 s; a `Sequencer.js` without per-type counts counting all its operations with `OPERATION_OVERHEAD`; `UNKNOWN` for time and sky waits and for a loaded `Sequencer.js` without `estimate()`; a set `@duration` taking precedence; the measured duration replacing the estimate after a successful run and being discarded after an edit; no sequence started during estimation, also while another sequence runs;
  - the run history: one row per finished run with the correct state and reason for success, failure, failed start, preemption and abort, the run ID, kind, priority and repeat columns for tasks, urgent tasks and hooks, the ISO times and the night, the same night in `SCHNIGHT` at a site longitude far from the time zone of the server, the rows written to the log, the history read from the log after a restart, the `stopped` event ended by the clean shutdown and the `hold` event of the unsafe hold, the newest rows of older nights with a partial last line of the log, `AGENT_SCHEDULER_HISTORY_LENGTH` with its default of 256, its limits and no `warn_on_change` hint, a reduction showing fewer entries with the log unchanged, a run at the length dropping the oldest entry while the log keeps every row, the length saved, a longer length reading the log again, the removed `HISTORY_QUERY`, `HISTORY_RESULT` and `NIGHTS` absent, 200 rows with the longest fields, the history surviving a delete and a rename, a run in progress written as `ABORTED` `agent stopped` at a clean shutdown, the next task and event IDs taken from the log after a restart with the configuration removed, and clearing, which starts the log again and keeps the old one unchanged in a dated file named in the message, keeps no file when the log has no rows, carries its `warn_on_set` hint and keeps the IDs of the cleared rows from being given again after a restart;
  - a row that cannot be written to the log told with `The history log could not be written` and kept in the history, a `CLEAR_HISTORY` that fails refused with Alert and the history and the log kept, a log with CRLF line ends keeping the projects, the charges and the balances, and the clock of the server stepping back two hours during a run;
  - the timeline: the history rows followed by the active event and the running and planned runs of the plan, the window of 16 hours by default, `-1`, `0` and a saved value, an entry leaving the window while a task runs, and clearing;
  - the views as text tables: every view parsed back by its `HEADER` (a row by its ID or name, a value by the name of its column, a helper of the test), a reason with ` | ` cut to 511 bytes in the last column only, a run with the same row in the plan, the timeline and the history and `NEXT`, `LAST` and `CURRENT` naming it, `AGENT_SCHEDULER_TASKS` defined again only on an add and a delete and the plan, the timeline and the history never;
  - `TARGET_TYPE` in every view: `radec`, `orbit` and `-`, a one-off urgent task, a hook with `@target`, a log written before the column, and finished runs whose task was edited or deleted, also after a restart;
  - a body that fails only when it runs, and a body without `start()`, counting as failures;
  - a `STOP_TIMEOUT` expiry stopping the scheduler without starting another task;
  - `RESET_ALL` and `DELETE_ALL`: their hints, the item order, a running task left alone, the order of pending urgent tasks kept, `DELETE_ALL` rejected while the scheduler runs, the hook tasks kept, also a `@priority hook` task with `@enabled no` whether a hook names it or not, and both results across a restart;
  - the delete of a task named by hooks refused, by name and by `#<id>`, for the startup, shutdown, idle and night end hooks and for a hook item naming the task by `#<id>`, with the roles in the message; the delete accepted after the hook items are cleared; the delete of a running hook refused while the hook completes; a rename updating the hook items that name the task, in any case, saved and kept across a restart, the hooks running the renamed tasks, an item naming a task by `#<id>` unchanged; and the pending rename of a running hook updating its item when the run ends;
  - hooks that name no task: `AGENT_SCHEDULER_HOOKS` Alert with every such hook in its message after a typo, an unknown `#<id>` and a stale name written after a rename, Ok again after the task is added or renamed and after the items are cleared; `DELETE_ALL` keeping the tasks the hooks name, so the hooks stay Ok, and a hook naming no task staying Alert without a new publication; hook items naming a running one-off urgent task by its name and by `#<id>` Ok, and Alert naming both once the finished urgent task has left the list; `START` refused with Alert and the list of those hooks, the scheduler not started, and accepted once the tasks exist; a hook written while the scheduler runs accepted, `START` while started not refused, and the hook told with `, skipped` when due, apart from the Alert message; a hook naming a disabled task not blocking `START`; a `@priority hook` task with `@enabled no`, named as the startup and night start hook, skipped with its message and left out of the night plan, and run as the night start hook after an edit enables it; disabled tasks named as the unsafe, safe and resume hooks skipped with the message of each role and not run, the hold ending in standby; hooks restored before their tasks never Alert and the scheduler starting, and a saved hook naming no task Alert after the restore with `START` refused;
  - `RESET_ALL` on finished work: repeat and retry counters cleared, a script error checked again, a disabled task kept disabled, an empty list, and the work run again after `START`;
  - `DELETE_ALL` rejected while a stop waits for the running task and while the shutdown hook runs, a hook name in a different case protecting its task, the deleted task's property removed, the history unchanged, the name free again and the ID of the deleted task not given again;
  - eligibility end to end, each constraint with a task that waits with its exact reason in the task list, ` before the end of the run` for a target that sets during the run, `REASON` naming the next planned run or `no task can run tonight`, the reason gone once the task is QUEUED, and one that runs, and the waiting task starting by itself when the stand-in site is moved: `@altitude` and `@airmass` with targets placed at a computed altitude, `@ha` including a range wrapped across 12h, `@twilight` at noon and midnight, `@moon` with and without `width` and `@illumination` with the site under the moon, both ignored with the moon below the horizon, nightly windows outside, too short and across midnight, a `@duration` that does not fit before the target sets, an unknown site blocking only tasks with sky constraints, and `@enabled no` keeping a task out until an edit enables it;
  - the score: a setting target overtaking a rising one of a higher level, the level deciding without the setting term, the lower task ID deciding without both terms, and the altitude term preferring the target closer to its own culmination;
  - the strategies, with a target two hours before its culmination: `COMPACT` by default starting it at once and the settings without `DEFER`; `VISIBILITY` keeping it QUEUED with the reason `… starts at HH:MM UTC, as planned` and the plan listing it at that start near the culmination, unchanged when the clock passes the next minute; a run planned at the next point of the sky grid starting within two seconds of it; the `IDLE` hook running during a wait longer than `IDLE_HOOK_DELAY` and `RESUME` before the planned task, and not running when the planned run is due within `IDLE_HOOK_DELAY`; an urgent task running at once during the wait and a task without `@target` starting at once in the free time before the planned run, not at the next whole minute; two tasks whose runs end long before their `@duration` running one right after the other; a task ending 30 seconds before its planned end and the next task starting at once; `GRACEFUL_STOP` during the wait running `SHUTDOWN`; switching back to `COMPACT` starting the task; a failed run planned again after its retry delay while the other runs keep their starts; and the strategy across a restart;
  - the global altitude limits: `WAITING` with `target below the altitude limit` and `target above the altitude limit` and the run after relaxing them, `unplanned` with the reason and the planned run after relaxing, a minimum at or above the maximum refused with the old values kept, also when out-of-range values meet only after clamping to 0 to 90, from a client or from the saved configuration, the limits saved and restored, and `unreachable` for each case with its message told once, re-told on an edit, its reason in the task list updated with the message and absent from the plan, skipped by `START`, cleared by a change of the limits or the site, and never for a hook task;
  - the limits through the agent: a 16 KiB task text stored, restored and run, one byte more rejected, 1024 tasks and the 1025th upload and an urgent task rejected;
  - a full table of 1024 tasks, most of them disabled or waiting for a window two days ahead, half of those with `@target`: added, deleted by ID and by name with the IDs not given again, restored after a restart with every task, ID and text, task #1020 planned, and a shortened night in which the eight tasks that can run run once each and no other task starts;
  - the configuration restore: 100 restored tasks define `AGENT_SCHEDULER_TASKS` once more than the attach does, with every task, IDs and states, and the plan and the run views follow; a delete and an urgent task sent while 1023 tasks are restored are answered before the restore ends, and the list after it holds the urgent task and not the deleted one; a `CONFIG.LOAD` sent while the scheduler is started, each with 1024 saved tasks and the event caused only after the first replayed task: a run that ends, an unsafe report that aborts a running task and starts the `UNSAFE` hook, and an unsafe report while the started scheduler is idle that starts the `UNSAFE` hook, each handled before the last replayed task;
  - the estimates without the tick: 40 tasks restored after a restart are estimated in less than five seconds, and a stand-in Scripting Agent that answers each of five estimates with twenty results makes the agent run one pass per estimate result;
  - the plan taking every task: 299 tasks of a minute and a 300th of high priority, which is planned first and runs, while the tasks without a place before the limit of 256 runs are `unplanned` with `the plan holds at most 256 runs`;
  - the pauses of `@repeat … every` and `@retry … after`, each start seen when it happens;
  - `START` right after uploads starting the task of the highest priority;
  - stops already in progress: `ABORT` while a preemption stop waits for the guider turning the stop into an abort, without the preemption and without starting the urgent task; an unsafe report during that wait making the run unsafe with `@preempted fail` applied and the urgent task waiting for the end of the hold; `DELETE` of a task whose abort or preemption stop waits, aborted and deleted when the stop completes; `GRACEFUL_STOP` during the `SHUTDOWN` hook of an `ABORT` and of a failed `NIGHT_START` hook, ending with Alert and the message of that stop and `AGENT_START_PROCESS` Busy with `START` on and `AGENT_ABORT_PROCESS` without `GRACEFUL_STOP` until then; `AGENT_ABORT_PROCESS` Busy with `GRACEFUL_STOP` on during a graceful stop and Ok with it off after it, `ABORT` during a graceful stop turning it Busy with `GRACEFUL_STOP` off, and `ABORT_TASK` during a graceful stop leaving it Busy with `GRACEFUL_STOP` on while the `SHUTDOWN` hook runs; `AGENT_START_PROCESS` with `START` on during a graceful stop, after `START` during it, which turns `AGENT_ABORT_PROCESS` Ok with `GRACEFUL_STOP` off, and during the automatic stop;
  - Scripting Agent failures with a stand-in Scripting Agent that answers as each case needs: a sequence Busy without a result before `START_TIMEOUT` not aborted, also after its end, and after `STOP_TIMEOUT` the task failed with `no result from the Scripting Agent` and the scheduler stopped with Alert; a sequence of another client Busy before `START_TIMEOUT` not aborted, and the late `busy` result accounting the run as refused, without a history row or a used retry; `ABORT` before the body reported and an `error` result of a body that started no sequence ending the run at once, with no abort of the Scripting or Guider Agent while a sequence of another client runs; `SEQUENCE_STATE` disappearing while a task runs failing it; `ABORT` before the body reported, the abort waiting for the result, a Busy transition before it not aborted, and after the late `ok` result the sequence aborted and its end waited for;
  - a sequence started by hand keeping the startup hook waiting with `another sequence is running` and keeping the shutdown hook from running at `GRACEFUL_STOP`, which is told, and a shutdown hook that names no task told;
  - a sequence another client starts after the scheduler decided to start a task or the startup, night start, night end or unsafe hook and before the wrapper is evaluated, started by a handler in the Scripting Agent on the `Starting ...` message: the wrapper refuses the run, the task or hook is not run on that sequence, uses no retry and no run number and has no history row, and runs after the sequence ended with run number 1; `ABORT`, the delete of the task and the unsafe hold (with `@preempted fail`) requested while such a run is starting, from the observer on the `Starting ...` message, ending without a history row of the run, without a used retry or run number and without aborting the other sequence by `ABORT` or the delete, the task deleted, or QUEUED and run as run 1 later; a body that starts no sequence failing at once with `the task did not start a sequence`;
  - rejected requests: an edit renaming a task to the name of another one, an urgent task with an invalid header or the name of a stored task, and `AGENT_SCHEDULER_RESET_TASK` of the running task; a reset stored urgent task queued behind the urgent tasks reset before it;
  - VISIBILITY limits: more than 64 runs using the COMPACT plan, told once a night, and a run moved by VISIBILITY into a night without COMPACT work bringing the night hooks into the plan;
  - the notice of a night that does not end at the pole in its winter (the notice of a day without night near an equinox), a night end hook naming the task that has just run as the idle hook not running again, and a safe hook that names no task told when the hold ends;
  - another Scripting Agent forgetting the meridian flip of the previous one, a hook task with a script error flagged in the task list, which turns Alert, and a configuration that cannot be written logged and saved again with the next change;
  - the [sky condition constraints](#sky-condition-constraints), with the stand-in Auxiliary Agent publishing `AUX_CLOUD` and `AUX_WEATHER`: every transparency level against `photometric`, `clear`, `cirrus` and `any`, no data without the agent, the waiting tasks never started and no hold; `@sky` and `@seeing` without a target; the seeing scaled to a target low in the east, which waits, has its run in the plan where it stands higher and runs after the site is moved; `CONDITIONS_HOLD` with the reason `conditions hold 1 min` and the start after it, and a stale `AUX_CLOUD` counting with its last level until `CONDITIONS_STALE`, then as clear; `@conditions abort` with `@preempted retry` (history `PREEMPTED` with the condition, no retry used, the run again once the sky is clear) and `@preempted fail`, a dip within the hold not aborting, a paused run aborted only after the resume, and a one-off urgent task kept and run again with `@preempted retry` and removed and counted in `URGENT_FAILED` with `@preempted fail`; `@conditions continue` keeping the run; a kept VISIBILITY plan dropping and taking back a task after a change of the transparency; the keys in the restored text and the settings across a restart;
  - the [unsafe hold](#unsafe-hold), with a stand-in Auxiliary Agent that defines `AGENT_AUX_SAFETY` and is attached only by these cases: a running task, a one-off urgent task and a sequence started by hand aborted, the task kept in RETRY without a used retry with `@preempted retry`, the urgent task kept and run after the hold, a task and a one-off urgent task with `@preempted fail` failed and not run after the hold, the urgent one removed and counted in `URGENT_FAILED`, and a sequence started by hand during the hold left alone; a running `SHUTDOWN` and `NIGHT_END` hook finishing; a running `STARTUP`, `IDLE`, `NIGHT_START`, `RESUME` and `SAFE` hook aborted with the result `UNSAFE` and without a stop, the startup hook run again and an aborted `SAFE` hook followed by a new hold with its own `UNSAFE` hook; `NIGHT_END` at dawn during the hold and `NIGHT_START` of a night that started during the hold waiting for its end; `SAFE_DELAY` restarted by an ALERT shorter than the evaluation interval; the `SAFE` hook only in the night with work, also without a site for a task aborted by the hold and for a planned run without a running task, standby by day with `NIGHT_START` at dusk, and standby without work with `RESUME` before a later task; failed `UNSAFE` and `SAFE` hooks running `SHUTDOWN` and stopping with Alert, and a missing `UNSAFE` task reported without a stop; missing safety information counted as safe by default and as unsafe when selected (no agent, Idle light, deleted property); missing safety information before the first Ok or Alert (no agent, then an Idle light) awaited without `SAFE_DELAY`, and a property deleted after an Ok counted as an unsafe report again; a postponed `START` without `UNSAFE` and `STARTUP` after `SAFE_DELAY`; `GRACEFUL_STOP` and `ABORT` during the hold; the hold across a restart with the restored settings, and a saved safe state older than the delay not postponing `START`; and the labels `hook unsafe` and `hook safe`.
  - `ABORT_TASK`: the running task ABORTED with its message and a history row `ABORTED`, the scheduler going on with the next task and never selecting it again, also not when nothing else runs; a reset and an edit making it QUEUED and running it, the reset clearing the counters and the edit keeping them; an edit made while the task ran applied after the `ABORT_TASK` with the task kept ABORTED until a second edit or a reset; a one-off urgent task kept; the ABORTED state across a restart; a paused scheduler staying paused; `AGENT_ABORT_PROCESS` Busy until the task's sequence stopped; the refusals with nothing running, a stopped scheduler, a hook, a sequence started by hand, the unsafe hold and a preemption stop; `ABORT` during an `ABORT_TASK` stop and both items in one request making the task RETRY and stopping the scheduler, `ABORT_TASK` during an `ABORT` changing nothing; `ABORT_TASK` during a graceful stop; and a refused start without a history row;
  - the [pause](#pause): refused with Alert while stopped; a running task paused on the Scripting Agent with `REASON` `paused`, held before the end of its sequence and continuing as the same run after the resume; a pause requested while the run is starting, before its sequence started, set on the Scripting Agent when the run reaches the running phase, the sequence holding its step until the resume; nothing started while paused during a wait and the task started after the resume; a sequence aborted on the Scripting Agent during the pause recorded with the scheduler still paused; the unsafe hold aborting a paused run, its `UNSAFE` hook running unpaused and its end waiting for the resume; the `NIGHT_END` and `SHUTDOWN` hooks running unpaused; `GRACEFUL_STOP` waiting for the resume of a paused task; `ABORT` of a paused task with the pause cleared at the stop and a new `START` unpaused; and an urgent task held during the pause and preempting after the resume.
  - the [task defaults](#task-defaults): `DEFAULTS` naming no task, invalid defaults (a step not allowed, a script error, no sequence) and valid ones with the Alert messages, the message that no defaults are restored and `START` refused and accepted; an edit that breaks them during a run, whose next task runs without defaults with one message and the Alert, and the corrected text used by the task after it; `DEFAULTS` naming no task during a run told once, cleared during a run and naming a disabled task with `START` accepted; the delete of the defaults task refused and `DELETE_ALL` keeping it; the defaults in front of every task, a task changing a setting followed by a task that gets the defaults again, `@defaults no` with its flag, hooks without them, also a task with `@defaults yes` named as a hook, the rejection of the key with `@priority hook`, the defaults task named as a hook running as a complete sequence; a missing property skipped with its message; a `send_message()` step sent once per run with the defaults and not by the validation or an estimate; a failing default step failing the run with `Defaults: ` and a retry used, and defaults refused only at the run failing the start; the estimates without the defaults, and no task estimated again or Busy when the defaults are set, edited, made invalid or cleared, or when a task is named as a hook; urgent preemption with the defaults on both tasks and a change during a run applied at the next run; a Scripting Agent without `prepend_defaults()` told once per appearance with `START` not refused, and replaced by one with support, whose first run waits for the validation and never gets an unvalidated text; a validation without an answer holding the runs with the defaults and not those without, the lost answer asked for again, a held urgent task not preempting, and during the wait the unsafe, night end and shutdown hooks running at once, the unsafe hold ending, an abort and a stop; `DEFAULTS` saved and restored and a configuration without the item;
  - the [moving targets](#moving-targets), with a stand-in Mount Agent that defines `MOUNT_TRACK_RATE_OFFSET` and `MOUNT_EQUATORIAL_COORDINATES` at DEC 60 and logs every change of the offset: a leftover offset cleared before the first run, the body applying `@motion` through `scheduler_task.ra_rate`, `dec_rate` and `rate_unit` with `set_object_motion()` (the RA rate doubled at DEC 60, the offset in arcsec/s for rates written in arcsec/s, arcsec/min and arcsec/h), and the offset cleared after that run and before and after the next one; the offset of a run cleared after a preemption by an urgent task, after `ABORT` and after a failing step; `RA` alone for a mount without the `DEC` item; and no change at all, no failure, for a mount without the property. The server acceptance test runs a comet task with the Mount Simulator: a leftover offset cleared, the motion of a header in arcsec/h applied as `RA = ra_rate / cos(dec)` at the mount's declination and `DEC = dec_rate` in arcsec/s on the Mount Agent and the Mount Simulator, and the offset back at 0 after a preemption by an urgent task and after `ABORT`;
  - the [project time accounting](#project-time-accounting): off, the views, the history log and the saved configuration as without it; the deferred tasks with their flags and reasons, an urgent one accepted with a warning, hooks never deferred, and the automatic stop with only deferred tasks left; the charge without pauses, an overrun, a run across the end of a semester, a task that waits for the next semester over a gap without an automatic stop, and a run whose project was deleted; the semesters added, copied, edited, ended now and deleted, with their refusals and the limit of 64; the project IDs, titles and hours as the clients receive them; the adjustments; the balances at the end of a semester, after a running task and after a restart; the plan reason that names the end of the semester; and the configuration saved and restored.
