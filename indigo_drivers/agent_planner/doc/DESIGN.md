# INDIGO Planner Agent - Design

Revision: 26.12.2026

Author: **Peter Polakovic**

e-mail: *peter.polakovic@cloudmakers.eu*

This document describes the implementation of the INDIGO Planner Agent (`indigo_agent_planner`, driver version `0x03000019`) as it is. It is the technical counterpart of the [Planner User Guide](../../../indigo_docs/INDIGO_PLANNER_GUIDE.md); the properties are listed in [PROPERTIES.md](../../../indigo_docs/PROPERTIES.md#planner-agent).

The agent was built from the design of Factory ticket 94dee890-f1df-46de-9cc7-cc6132f31fc9, in eight sub-tickets, with later adjustments in ticket 952741b9-c891-4b66-8ad5-5ed9d3b214b4. This document merges that design with the deviations accepted during implementation and with the later owner decisions. Where the code differs from the original design, the code is described and the difference is listed in [Differences from the original design](#16-differences-from-the-original-design). Code is cited as `file`, `function()`; paths are relative to `indigo_drivers/agent_planner/` unless stated otherwise.

## 1. Purpose and main choices

The planner keeps a list of tasks. A task is a `Sequencer.js` program with a `// @key value` header that says how often, when and under which sky conditions it may run. The agent turns the outstanding work into a plan of timed executions and executes that plan through the Scripting Agent over one or more nights.

1. **One filter agent device**, `Planner Agent`. All mutations of the model, planning and executor steps run serialized on the device handler queue. Bus callbacks copy data and enqueue work.
2. **Roles from related agents.** `FILTER_RELATED_AGENT_LIST` gives the Scripting, Mount, Auxiliary, Imager, Guider and Solver roles, at most one agent each.
3. **A task is text.** Editable header keys, read-only lines written by the agent, one `@execution` line per record, an empty line, the body. A client edit replaces only the editable keys and the body; records are owned by the agent.
4. **Per-execution identity.** Every execution that has data is a record with its own UUID. Executions that are only owed have no record; their number is derived.
5. **The task item is the single source of truth.** The item of a task in `AGENT_PLANNER_TASKS` carries its attributes, derived state and counts, effective duration, reason, latest event and every record. The plan is the set of `PLANNED` records; there is no separate plan, history or state property.
6. **Durations** come from `@duration`, the measured run of the same body, an estimate produced by running the body in estimation mode on the Scripting Agent, or a 60 min default.
7. **Two strategies**: COMPACT (earliest fit by absolute priority) and ALTITUDE (whole-horizon local search for altitude quality with a meridian-flip penalty, never fewer executions than COMPACT). Every constraint holds for the whole run.
8. **Execution through sequencer ownership.** `EXECUTE_PLAN` loads the `Sequencer.js` embedded in the Scripting Agent, takes the sequencer for the planner's agents, dispatches each execution through a wrapper script that confirms the start, and reads the outcome from `SEQUENCE_STATE` and `SEQUENCE_FAILURE`.
9. **Urgent tasks, hooks and safety.** Urgent tasks run out of plan order with a per-task interruption policy; the plan keeps the time of their predictable runs free; hooks declare their trigger events in their own header; unsafe conditions start a hold.
10. **Standard persistence.** Features, settings and every task with its records are saved in the device `.config` as replayed requests; the replay is recognised, so records are accepted only from it.

## 2. Sources

| File | Content |
| --- | --- |
| `indigo_agent_planner.h` | public header: entry point `indigo_agent_planner()`, `PLANNER_AGENT_NAME`, property and item names |
| `indigo_agent_planner_internal.h` | internal types, limits, consumed property names and the `planner_*` module API |
| `indigo_agent_planner.c` | device and client callbacks, properties, process control, executor decisions (`decide()`), event intake, persistence (`save_config()`, `config_handler()`) |
| `indigo_agent_planner_task.c` | task and record model, parser and serializer (published and store form), merge of edits, derived counts and state, UUIDs, timestamps, hashing, replay test |
| `indigo_agent_planner_sky.c` | Sun and Moon ephemeris, nights, horizon, target geometry, point and run constraints, latest start, quality, reachability |
| `indigo_agent_planner_plan.c` | candidates, COMPACT and ALTITUDE, flip rule, reasons of unplaced executions, write-back to records |
| `indigo_agent_planner_exec.c` | scripting protocol (wrapper, prepare, release, dispatch marker), estimation, record transitions of the executor, urgent selection, hooks and triggers, safety helpers |

The pure modules (`_task.c`, `_sky.c`, `_plan.c`, most of `_exec.c`) have no bus dependency and are linked by the unit tests through the driver archive. The planner includes no header of another agent; consumed names such as `AGENT_AUX_SAFETY`, `SEQUENCE_STATE`, `SEQUENCE_FAILURE`, `SEQUENCER_OWNER`, `MERIDIAN_FLIP`, `AGENT_SCRIPTING_RUN_SCRIPT` and `AGENT_PLANNER_DISPATCH` are local constants of the internal header. It uses `indigocat` for ephemeris and precession (`Makefile.inc`: `-lindigocat`) and `indigo_align` for coordinate transforms.

Limits (internal header):

| Constant | Value | Meaning |
| --- | --- | --- |
| `PLANNER_MAX_TASKS` | 128 | stored tasks |
| `PLANNER_MAX_TASK_TEXT` | 16384 | bytes of the task text as the planner writes it: editable header lines, empty line, body |
| `PLANNER_CONFIG_VALUE_LIMIT` | 524288 | bytes of a text value the XML parser keeps (`indigo_libs/indigo_xml.c`), 13.1 |
| `PLANNER_STORED_TASK_LIMIT` | 523264 | bytes of a stored task form that is saved and restored, 13.1 and 15 |
| `PLANNER_MAX_NAME_LENGTH` | 127 | bytes of `@name` |
| `PLANNER_DEFAULT_DURATION` | 3600 s | default duration |
| `PLANNER_HOOK_RECORDS` | 16 | terminal records kept per hook |
| `PLANNER_SKY_STEP` | 60 s | grid and scan step |
| `PLANNER_ESTIMATE_WAIT` | 10 s | wait for one estimate |
| `PLANNER_ALTITUDE_BUDGET` | 20,000,000 | evaluated starts of one ALTITUDE search |
| `PLANNER_RUN_END_TOLERANCE` | 10 s | run end that does not change the plan |
| `PLANNER_TRIGGERS_DIRTY` | `STARTUP`, `NIGHT_START`, `SHUTDOWN` | hook occurrences whose end dirties the plan |
| `PLANNER_MAX_ORBIT_LENGTH` | 511 | bytes of an `@orbit` value, the limit of the MPC parser |
| `PLANNER_MAX_RATE` | 3600 arcsec/s | largest rate of `@motion`, the range of `MOUNT_TRACK_RATE_OFFSET` |
| `PLANNER_ORBIT_MAX_AGE` | 120 days | age of orbital elements that is reported |
| `PLANNER_SKY_ORBIT_STEP` | 3600 s | step of the positions of moving targets in planning (7.13) |
| `PLANNER_SIDEREAL_RATE` | 1.0027379 | sidereal hours per solar hour |

## 3. Architecture

### 3.1 Device and client

The agent follows the structure of the small filter agents: `agent_device_attach()` creates the device with `indigo_filter_device_attach()` (interface `INDIGO_INTERFACE_AGENT`), a client is attached with `client_context = device->device_context`, and `agent_define_property()`, `agent_update_property()` and `agent_delete_property()` wrap the filter callbacks and add the planner's own observation of other agents (`observe_remote()`, `observe_site()`, `observe_flip()`, `observe_safety()`).

`indigo_filter_device_attach()` hides `CONFIG` and `PROFILE` and creates the related-agent list hidden. The planner makes `FILTER_RELATED_AGENT_LIST` visible, hides `CONNECTION`, and selects no device. `CONFIG` and `PROFILE` stay hidden but are handled (`config_handler()`, `profile_handler()`).

The Scheduler Agent drives the same Scripting Agent sequencer, so `indigo_agent_planner()` refuses `INDIGO_DRIVER_INIT` with an error and `INDIGO_FAILED`, attaching nothing, while `indigo_driver_initialized("indigo_agent_scheduler")` is true in the same process, and the scheduler refuses to load with the planner the same way (`test_agent_scheduler_planner_exclusion.c`); agents in different servers are not detected.

### 3.2 Queue and threads

- **The model owner is the device queue.** Every handler that changes tasks, records, plan or process state runs on the device queue. A planning run never sees a concurrent mutation; requests that arrive meanwhile wait.
- **`agent_change_property()`** matches the request, copies it (`copy_request()`), sets the property Busy and queues the handler with the copy (`queue_request()`). ABORT, STOP, ABORT_TASK and PAUSE are queued with `INDIGO_TASK_PRIORITY_URGENT`.
- **Client callbacks** copy the few remote values the planner needs into the private data under a mutex and queue `executor_event()`. No bus call is made under that mutex.
- **Jobs.** The handlers that `agent_change_property()` and the client callbacks queue, with their copied data, go through `queue_job()`, which lists them under `job_mutex`; `run_job()` takes a job off the list before its handler runs. The handlers without data (the executor tick, the estimate and reconcile timeouts and the finalizers) go through `queue_handler()`, which queues them under the same lock unless `shutting_down` is set, so a handler that runs while the queue is cancelled can't queue another one that would run while the agent's and the filter's properties are released. `stop_jobs()` sets `shutting_down`, after which new jobs are ignored and their data freed, cancels the pending handlers, which waits for a running one, and frees the data of the listed jobs that never ran, because a cancelled queue task does not free its data. `INDIGO_DRIVER_SHUTDOWN` calls it before the client is detached, since the handlers use the client, and frees the client only after the device, and with it the queue, is detached; `agent_device_detach()` calls it as well.
- **No blocking wait.** Planned starts, timeouts, the safe delay, the stop wait and the periodic check are delayed handlers. `executor_tick()` is the decision point; every event cancels the pending tick and schedules an immediate one (`schedule_tick()`). The longest handler is one planning run, bounded by its counted budget.
- **Related agents** can't change while a process runs: the filter base checks `running_process` only for device lists, so `agent_change_property()` refuses `FILTER_RELATED_AGENT_LIST` itself (`related_agents_refused()`).

### 3.3 Related agents and roles

`validate_related_agent()` accepts agents whose name starts with a role's base name; a remote `<base> @ <host>` matches as well (`agent_role()`).

| Role | Base names | Read | Written |
| --- | --- | --- | --- |
| Scripting | `Scripting Agent` | `SEQUENCE_STATE`, `SEQUENCE_FAILURE`, `SEQUENCER_OWNER`, `MERIDIAN_FLIP`, `AGENT_ABORT_PROCESS`, `AGENT_PAUSE_PROCESS`, `AGENT_PLANNER_DISPATCH` | `AGENT_SCRIPTING_RUN_SCRIPT`, `AGENT_ABORT_PROCESS`, `AGENT_PAUSE_PROCESS` |
| Mount | `Mount Agent` | `GEOGRAPHIC_COORDINATES`, `AGENT_START_PROCESS` | `MOUNT_TRACK_RATE_OFFSET` (8.4) |
| Auxiliary | `Auxiliary Agent` | `AGENT_AUX_SAFETY` | |
| Imager | `Imager Agent` | `AGENT_START_PROCESS` | |
| Guider | `Guider Agent` | `AGENT_START_PROCESS` | `AGENT_ABORT_PROCESS` |
| Solver | `Astrometry Agent`, `ASTAP Agent`, `Platesolver Agent` | `AGENT_START_PROCESS` | |

- **One agent per role.** A change that would relate a second agent of a role is refused: `Only one <role> agent can be related`.
- **Defaults.** An unrelated Imager, Guider or Mount role uses the default name (`Imager Agent`, `Guider Agent`, `Mount Agent`) on the host of the Scripting Agent, which are the defaults of `Sequence.start()` without an owner; the planner observes and writes them only while they exist on the bus. An unrelated Solver passes an empty solver, the sequencer's automatic choice (`agent_in_use()`, `local_name()`).
- **Namespaces.** The ownership names agents in the Scripting Agent's own namespace. For a remote `Scripting Agent @ H` every related Imager, Guider, Solver and Mount agent must be on `H` and is passed without ` @ H`; otherwise `EXECUTE_PLAN` is refused with `Agents must be on the host of the Scripting Agent` (`namespaces_consistent()`). The Auxiliary Agent may be anywhere.
- **Not persisted**, as for every filter agent.

### 3.4 Observed remote state

- **Scripting:** whether `SEQUENCER_OWNER` is defined and its items; the `SEQUENCE_STATE` state; the last `SEQUENCE_FAILURE.MESSAGE`; `MERIDIAN_FLIP.ENABLED` and `OFFSET`; the `AGENT_ABORT_PROCESS` state (Busy means an abort was requested while a sequence runs); the `AGENT_PLANNER_DISPATCH` items.
- **Mount:** `GEOGRAPHIC_COORDINATES` values; 0° N, 0° E counts as no site. The last valid site stays in use when the agent disappears.
- **Imager, Guider, Solver, Mount:** the `AGENT_START_PROCESS` state, for the stop wait.
- **Auxiliary:** the `AGENT_AUX_SAFETY.SAFE` light and the property state.

`SEQUENCE_FAILURE` is updated before the `SEQUENCE_STATE` update that ends a sequence with Alert, so the cached message is current when the Alert arrives.

### 3.5 Time

All times are UTC `time_t` from `planner_time()`, which the unit tests replace through `planner_test_clock`. Timeouts use the queue's delayed handlers. A remote Scripting Agent is assumed to have a synchronized clock.

## 4. Task format

### 4.1 Layout and parsing

`planner_task_parse()` reads:

- **The header**: the maximal run of leading lines that are `// @key value` lines or empty comment lines. A key is separated from its value by blanks (`malformed key` otherwise), keys are case-insensitive, trailing blanks are trimmed.
- **One empty line**, then **the body**. CRLF becomes LF, a leading UTF-8 byte-order mark is dropped, and trailing white space of the body is dropped, because the XML adapters and the configuration reader trim text values.
- **Errors**, first one wins, as `line <n>: @<key>: <problem>`: an unknown key, a duplicated key other than `@execution` and, in store mode, `@position` and `@record`, which repeat for every record, a key not allowed for the kind, a target constraint without a position (`requires @target or @orbit`), `@motion` without `@target` (`requires @target`), `@orbit` together with `@target` or `@motion` (at the later of the two lines), a malformed or out-of-range value, `line <n>: body: empty body`, and `line 1: task: header and body longer than 16384 bytes`. The size is that of the task text as the planner writes it (`text_size()`): the editable header lines in their written form (4.3: `@task`, `@name`, `@kind`, `@enabled` and, for an ordinary or urgent task, `@executions` always, the other keys when they differ from their default, values in canonical form), each with its line feed, the empty line and the body without its trailing white space. Keys the client omitted count with their written defaults, and a task without `@task` counts the 36 characters of the UUID it gets. The read-only lines, the records and the store lines do not count, so a published item with a long history can exceed 16 KiB. The size is computed the same way in client and store mode, so every task that ADD or an edit accepts is accepted again from its stored form at the restore (`largest_task_text_is_stored_and_restored` in `test_agent_planner_config.c`).

### 4.2 Keys

| Key | Syntax | Default | Validation | Kinds |
| --- | --- | --- | --- | --- |
| `@task` | UUID | new version-4 UUID at ADD | canonical 8-4-4-4-12, stored lowercase, unique | O U H |
| `@name` | text | empty | at most 127 bytes, no control characters; label only | O U H |
| `@kind` | `ordinary`, `urgent`, `hook` | `ordinary` | fixed after ADD | O U H |
| `@enabled` | `yes`, `no` | `yes` | | O U H |
| `@priority` | integer | 0 | −1000..1000 | O U H |
| `@executions` | `<N> [every <minutes>]` | 1 | N 1..1000; spacing ≥ 0 between starts | O U |
| `@retry` | `<count> [after <minutes>]` | 0 | 0..100 per task; delay after a retried failure | O U |
| `@duration` | minutes or `HH:MM[:SS]` | derived | > 0, ≤ 24 h | O U H |
| `@target` | `<ra> <dec>` | none | J2000, RA hours, Dec degrees; sexagesimal through `indigo_stod()` | O U |
| `@motion` | `<ra_rate> <dec_rate> <unit>` | none | constant rates in `arcsec/s`, `arcsec/min` or `arcsec/h`, the RA rate multiplied by cos(Dec), at most 3600 arcsec/s, 6 decimals; needs `@target` (`parse_motion()`) | O U |
| `@orbit` | one line of `MPCORB.DAT` or `CometEls.txt`, `q <AU> e <ecc> i <deg> node <deg> peri <deg> T <date> [epoch <date>]` or `a <AU> e <ecc> i <deg> node <deg> peri <deg> M <deg> epoch <date>` | none | at most 511 bytes; excludes `@target` and `@motion` (4.7) | O U |
| `@altitude` | `<min> [<max>]` | none | degrees; needs a position | O U |
| `@airmass` | `<max>` | none | ≥ 1; needs a position | O U |
| `@hour_angle` | `<from> <to>` | none | −12..12 h, `from > to` wraps; needs a position | O U |
| `@moon_separation` | `<deg> [width <days>]` | none | 0..180, width 0.5..30; needs a position | O U |
| `@moon_illumination` | `<max>` | none | 0..100 % | O U |
| `@twilight` | `civil`, `nautical`, `astronomical`, `none`, degrees | `astronomical` with `@target` or `@orbit`, else `none` | degrees −90..90 | O U |
| `@window` | `<start\|-> <end\|->` or `HH:MM HH:MM` | open | absolute end after start; nightly UTC window, `HH:MM` only, ends not equal, `end < start` crosses midnight; both ends of the same form | O U |
| `@interrupt` | `after_current`, `abort_current` | `after_current` | | U |
| `@defaults` | `yes`, `no` | `yes` | `no` runs the task without the task defaults (11.3) | O U |
| `@trigger` | trigger list | none | `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE`, `SAFE`, `DEFAULTS` (11.3); unknown or repeated names refused; written uppercase in this order | H |

### 4.3 Published form

`planner_task_serialize(task, false)` writes, in this order:

1. `@task`, `@name` (also when empty, as a bare `// @name`), `@kind`, `@enabled`;
2. the planning, constraint and trigger keys that differ from their default, `@executions` always, `@duration` when set; RA as `HH:MM:SS.s`, Dec as `±DD:MM:SS`, durations as `HH:MM:SS`, other numbers as the shortest decimal with at most 6 decimals that reads back to the same value (`format_number()`);
3. the read-only lines `@created`, `@state`, `@effective_duration`, `@reason`, `@last_event` (`-` when there is none);
4. one `@execution` line per record, in creation order;
5. one `@position` line per record that has a position, in the same order;
6. an empty line and the body.

```text
// @execution <uuid> <timestamp> <STATE> <start> <end> <latest> <flags> <description>
```

`// @position <uuid> <ra> <dec>` is the position of an execution in the format of `@target` (J2000, RA to 0.1 s, Dec to 1″): the predicted one of a `PLANNED` record, the one its script got for a started record (5.7). It is a line of its own because the last field of `@execution` is free text and clients split that line by position.

Timestamps are `YYYY-MM-DDTHH:MM:SSZ`, written with `indigo_timetoisogm()` plus `Z` and parsed strictly (`planner_format_timestamp()`, `planner_parse_timestamp()`); `-` is none. The timestamp is the planned start for `PLANNED`, the start for `RUNNING`, the end for `SUCCEEDED` and `FAILED`, and the last return for `UNPLANNED`. `flags` is `flip` or `-`. A description is one line, control characters become blanks, and it is cut to 511 bytes at a UTF-8 character boundary (`copy_description()`): a partial character at the end is dropped. The status texts, messages and reasons the agent copies into fixed buffers (`STATUS.REASON`, the end, stop and failure messages, the dispatch answer, the texts of observed properties) are cut the same way by `planner_copy_value()`, which keeps control characters.

### 4.4 Store form

`planner_task_serialize(task, true)` adds store-only lines:

```text
// @record <uuid> disposition=<none|final|retried|pending|expired|cancelled> started=<ts|-> latest=<ts|-> returned=<ts|-> returns=<n> ran=<seconds|-> body=<fnv1a32>
// @estimate <body hash> <seconds> exposure=<s> frames=<n> operations=<n> waits=<s> slow=<-|TYPE:<n>[,TYPE:<n>...]>
// @estimate <body hash> <unknown|error> <message>
```

A `@position` line of an unknown UUID, a second one for the same UUID and an invalid position are refused. The planner writes them before the `@record` lines, but accepts them after those as well. A file of an earlier version has none: its records come back without a position, which is not filled in from the present `@target`, since that may have been edited since. An earlier version of the planner refuses a stored task with a `@position` line as an unknown key; it keeps the text, suspends automatic saving, and the task returns with the next upgrade.

All `@record` lines follow all `@execution` lines (`after a @record line` otherwise). `@estimate` is written only for a known estimate, `unknown` or a script error; an environment failure is not stored, so it is retried after a restart, and neither is the validation of task defaults (11.3). A known estimate keeps the counts of `estimate()`; `slow=` holds the counts of the slow steps by type (the items of `AGENT_PLANNER_OPERATION_DURATIONS`), `-` when there are none. Its seconds are informative, the duration is computed again from the counts, the current overheads and the operation durations when the task is restored (7.9). A known estimate without counts, or without `slow=`, written by an earlier version whose `operations` included the slow steps, is read as no estimate, so the body is estimated again.

### 4.5 Parse modes

- **Client mode** (ADD and edit) ignores the read-only lines and rejects `@record` and `@estimate` as unknown keys.
- **Store mode** accepts every line and rebuilds the records. It is used only for an ADD of the configuration replay (`planner_is_replay()`, 11.1).

### 4.6 ADD, edit, delete

`add_task_handler()`:

- parses in client mode (store mode for a replay); a missing `@task` gets a new UUID, a given one must be unused (`duplicate task <uuid>`); at most 128 tasks (`task limit (128) reached`);
- sets `@created`, requests an estimate, marks the plan dirty, inserts the task in `@created` order, redefines `AGENT_PLANNER_TASKS` and answers Ok with `Task <uuid> added` and an empty `TASK` item;
- an urgent task added while `EXECUTE_PLAN` does not run gets `Urgent task queued, but EXECUTE_PLAN is not running`.

`tasks_handler()` handles a write of `AGENT_PLANNER_TASKS`, as a whole or not at all:

- an item that is empty or only blanks, tabs, CR and LF deletes the task; deleting a running task is refused (`task <uuid> is running`);
- any other item is an edit, parsed in client mode: `@task`, when present, must equal the item (`@task: must equal the edited task`), and the parsed `@kind` must equal the stored one (`@kind: cannot change after ADD`). Because a missing key returns to its default, an edit of an urgent task or a hook must repeat `@kind`;
- an unknown item or an item written twice refuses the write (`unknown task <uuid>`, `task <uuid> is written twice`); an edit error is prefixed with `task <uuid>: `;
- a refused write republishes the current items with Alert through `indigo_reject_change()`;
- `planner_task_edit()` replaces the editable attributes and the body and keeps the records and read-only lines. It returns `PLANNER_EDIT_PLAN_AFFECTING`, `PLANNER_EDIT_BODY_CHANGED` and `PLANNER_EDIT_ESTIMATE_REQUESTED`. Only an edit of `@name`, or of a hook's `@priority`, is not plan-affecting (`same_plan_attributes()`), and neither is one of `@motion`, because planning does not use the rates. A plan-affecting edit withdraws the task's `PLANNED` records and dirties the plan; a body change requests an estimate; any edit of a task with a script error or a failed estimate requests one.

### 4.7 Orbital elements (`parse_orbit()`)

The value is one of three forms: a line of the Minor Planet Center (`indigocat_orbit_parse_mpc()`, which splits a line of `MPCORB.DAT` or `CometEls.txt` at its blanks and recognizes the format by its dates, not by its columns), or pairs of a name and a value that start with `q` or `a` (`parse_orbit_pairs()`). The pairs after the first may be in any order, each once, in any letter case.

- `q` and `a` are above 0 and at most 1000000 AU, `e` from 0 to below 100 with `q` and to below 1 with `a`, `i` 0..180°, `node`, `peri` and `M` −360..360°, plain decimals without an exponent. A date is `YYYY-MM-DD.ddd` (TT, years 1000 to 2999) or a JD (TT) 2000000..4000000. The angles refer to the ecliptic and equinox J2000.
- The published and the store form hold the text as written, without blanks at both ends (`orbit_text`): 6 decimals of `format_number()` are too few for some elements, and an MPC line stays usable elsewhere, in programs that read it by its columns.
- The parser of the pairs is the planner's own; the positions come from the shared `indigocat_orbit_*()` functions, and the planner has no orbit mathematics of its own.

## 5. Data model

### 5.1 Structures

`planner_execution` (one record): UUID, state (`PLANNER_UNPLANNED`, `PLANNER_PLANNED`, `PLANNER_RUNNING`, `PLANNER_SUCCEEDED`, `PLANNER_FAILED`), disposition of a failure (`PLANNER_NONE`, `PLANNER_FINAL`, `PLANNER_RETRIED`, `PLANNER_PENDING`, `PLANNER_EXPIRED`, `PLANNER_CANCELLED`), timestamp, first start (`started`), latest admissible start, last return (`returned`), number of returns, run length (`ran`, without the time it was paused), hash of the body it ran or was planned with, description, position (`has_position`, `ra`, `dec`, 5.7); while it runs, also the start of a pause in progress (`pause_start`) and the seconds it was paused before (`paused`), which are not stored.

`planner_task`: identity, kind, enabled, priority, executions, spacing, retry count and delay, set duration, target with its motion or orbital elements, constraints, window, interrupt policy, trigger mask, created time, last event, body and its hash, estimate (value, state, message), derived reason, and the array of records. `planner_store` holds up to 128 tasks in `@created` order.

### 5.2 Records and derived executions

An execution is a record when it has data: it ran (`started`), was returned to `UNPLANNED` (`returns > 0`), has a terminal outcome, or is `PLANNED`. A recorded `UNPLANNED` execution keeps its UUID after a missed window, a refused dispatch or a confirmed urgent or unsafe interruption. Executions without data are derived: new tasks, increases of N and allowed retries add derived executions, never records.

`planner_task_counts()` computes, for an ordinary or urgent task:

- S `SUCCEEDED`, C `FAILED` that count towards N (`final`, `retry pending`, `window expired`, `cancelled`; a `retried` failure does not count), P `PLANNED`, R `RUNNING`, Uᵣ recorded `UNPLANNED`;
- outstanding `O = max(0, N − S − C − P − R)`, made of recorded `UNPLANNED` records first and derived executions for the rest, `D = O − min(Uᵣ, O)`. Surplus recorded `UNPLANNED` records after a decrease of N stay, are never planned, and their description ends with `not required`.

**Placing and withdrawing.** Planning assigns a slot to existing `PLANNED` records (same UUID, new time), then required recorded `UNPLANNED` records, then new records for derived executions. Withdrawing a `PLANNED` record (`planner_task_withdraw()`) deletes it when it has no other data, or returns it to recorded `UNPLANNED` with its UUID, timestamp and reason. A decrease of N withdraws surplus `PLANNED` records, latest first (`planner_task_withdraw_surplus()`).

### 5.3 Transitions

| From | To | Trigger | Code |
| --- | --- | --- | --- |
| derived / recorded UNPLANNED | PLANNED | a planning run places it | `_plan.c` `assign()`, `commit()` |
| PLANNED | PLANNED (new time) | a planning run moves it | `commit()` |
| PLANNED | deleted or recorded UNPLANNED | no slot in a re-plan, plan-affecting edit, disabled, surplus | `planner_task_withdraw()` |
| PLANNED | recorded UNPLANNED, `returns + 1` | missed window, constraints fail at dispatch, stale at start | `planner_exec_missed()` |
| PLANNED (ordinary); derived or recorded UNPLANNED (urgent) | RUNNING | dispatch; saved before the wrapper is sent | `planner_exec_run()`, `planner_urgent_record()` |
| none | RUNNING | a hook occurrence | `planner_hook_add_record()` |
| RUNNING | SUCCEEDED | `SEQUENCE_STATE` Ok | `planner_exec_outcome()` |
| RUNNING | FAILED `retried` / `final` | automatic failure | `planner_exec_fail()`, `planner_task_fail()` |
| RUNNING | FAILED `retry pending` | user ABORT | `planner_task_abort_by_user()` |
| RUNNING | FAILED `cancelled` | user ABORT_TASK (9.7); terminal | `planner_task_cancel()` |
| FAILED `retry pending` | FAILED `retried` / `final` | next planning run | `planner_task_settle_pending()` |
| RUNNING | recorded UNPLANNED, `returns + 1` | confirmed urgent or unsafe interruption, dispatch refused by the environment | `planner_exec_return()` |
| derived / recorded UNPLANNED | FAILED `window expired` | absolute window ended | `planner_task_apply_expiry()` |
| FAILED `window expired` | deleted or recorded UNPLANNED | an edit reopens the window | `planner_task_apply_expiry()` |

Hook tasks keep their last 16 terminal records; other records stay until the task is deleted.

### 5.4 Derived state

`planner_task_state()`, the first that applies:

1. `RUNNING` when R > 0;
2. `SUCCEEDED` when S ≥ N;
3. `FAILED` when O = 0, P = 0, R = 0 and S < N;
4. `PLANNED` when P > 0;
5. `UNPLANNED` otherwise (O > 0, P = 0).

A `PLANNED` record exists only while `S + C + R < N`, because surplus records are withdrawn at once, so rules 2 and 3 never meet a planned execution. A hook is `RUNNING` while an occurrence runs, otherwise the state of its last `SUCCEEDED` or `FAILED` record (an `UNPLANNED` `aborted: unsafe` record is skipped), otherwise `UNPLANNED`. Disabled, unreachable and script error are attributes in `@reason`, not states.

### 5.5 Retries and expiry

- **Budget per task.** `@retry count` is the number of FAILED records that may be `retried`. An automatic failure (sequence failure, external abort, script error, unconfirmed start, lost Scripting Agent, stop timeout, restart with unknown outcome) is `retried` while fewer than `count` records are and the window can still host an execution, otherwise `final`. A user ABORT records `retry pending`, settled by the next planning run. A user ABORT_TASK records `cancelled`, which is not a failure of the task: it uses no budget, is never settled or retried, and starts no delay. It counts towards N, because otherwise the execution the user cancelled would be owed again and start at once; the user gets it back by raising `@executions`. The state stays `FAILED`, so clients that know the five states show the record unchanged, and a task with nothing else owed is `FAILED` and finished by the rules of 5.4.
- **Delay.** `after M` delays the task's next execution until M minutes after its latest `retried` failure; the delay belongs to the task because the owed execution has no record.
- **No budget** is used by missed windows, refused dispatches and confirmed interruptions.
- **Expiry.** A task with an absolute window end has expired when `end − effective duration < now` (`planner_task_window_expired()`). Its outstanding executions become FAILED `window expired` (a PLANNED record is first unplanned as a missed window); checked at each planning run, at executor decisions and at attach; reversed by an edit that moves the end into the future. A nightly window never expires.

### 5.6 Reasons and events

- An event that concerns a record goes into its description and timestamp; repeated interruptions keep the UUID, count `returns` and keep the first `started`.
- An event that concerns no record goes into `@last_event` and an agent message.
- `@reason` (`planner_task_reason()`) is `-`, `disabled`, `script error: <message>`, `no trigger` for a hook, or the reason the last planning run derived for an unplaced execution (6.8).

### 5.7 Position of an execution (`planner_execution_set_position()`)

| Event | Position |
| --- | --- |
| planned or planned again (`assign()`) | predicted for the planned start; for a fixed target `@target` |
| withdrawn, or its window expired before a start | cleared |
| started (`dispatch()`, `planner_exec_run()`) | replaced by the position its script gets |
| succeeded, failed, cancelled by ABORT_TASK | kept, never changed again |
| returned to the plan after a refused start or an interruption (`planner_exec_return()`) | cleared together with its start; the next start sets a new one |
| edit of the task | started records keep theirs; planned ones are withdrawn when the edit affects the plan |
| hook, or a task without a position | never set |

The record holds the position rounded as it is written, so a restart does not change it; the script gets the unrounded one. An urgent task is not planned and gets its position at the start.

## 6. Properties and publishing

### 6.1 Properties

| Property | Type, perm, rule | Items | Group |
| --- | --- | --- | --- |
| `FILTER_RELATED_AGENT_LIST` | switch, RW, any of many | agent names | standard |
| `AGENT_START_PROCESS` | switch, RW, at most one | `RESCHEDULE_PLAN`, `EXECUTE_PLAN`, `RESET` | Agent |
| `AGENT_PAUSE_PROCESS` | switch, RW, any of many | `PAUSE_WAIT` | Agent |
| `AGENT_ABORT_PROCESS` | switch, RW, at most one | `ABORT`, `STOP`, `ABORT_TASK` | Agent |
| `AGENT_PROCESS_FEATURES` | switch, RW, any of many | `OPTIMIZE_ALTITUDE`, `MISSING_SAFETY_IS_SAFE`, `AUTO_RESCHEDULE`, `NIGHT_CIVIL`, `NIGHT_NAUTICAL`, `NIGHT_ASTRONOMICAL` | Agent |
| `AGENT_PLANNER_STATUS` | text, RO | `PHASE`, `REASON`, `PLAN`, `PLANNED_AT`, `NIGHT`, `LAST_UNSAFE` | Agent |
| `AGENT_PLANNER_TASK_PROGRESS` | number, RO | `PROGRESS` (0 to 100, step 1) | Agent |
| `AGENT_PLANNER_ADD_TASK` | text, RW | `TASK` | Tasks |
| `AGENT_PLANNER_TASKS` | text, RW | one per task, named by UUID, labelled `@name` or the UUID | Tasks |
| `AGENT_PLANNER_SETTINGS` | number, RW | 13 items | Settings |
| `AGENT_PLANNER_OPERATION_DURATIONS` | number, RW | 14 items, one per slow step type | Approximate average durations of the slow steps for the estimate (7.9) |

The planner's own properties are named `AGENT_PLANNER_*`, following the agent convention of `AGENT_AUX_SAFETY` and `AGENT_SCRIPTING_*`, by owner decision. `STOP` and `ABORT_TASK` are planner-specific items of the standard `AGENT_ABORT_PROCESS` (the name of `ABORT_TASK` is shared with the Scheduler Agent, where it keeps the whole task `ABORTED` until a reset; here it cancels one execution), so a client that sets `ABORT` on any agent works unchanged. Settings, features and status items with their defaults, ranges and texts are listed in the [User Guide](../../../indigo_docs/INDIGO_PLANNER_GUIDE.md#reference) and in PROPERTIES.md.

**Features.** `features_handler()` keeps exactly one night item on: after the copy, the first newly-on night item in the order civil, nautical, astronomical stays on; if none is on, the previous one is turned on again. The rule also normalizes the replay. A change of the strategy or the night dirties the plan; a change of `MISSING_SAFETY_IS_SAFE` re-evaluates safety.

**Settings.** `settings_handler()` refuses `MIN_ALTITUDE` at or above `MAX_ALTITUDE` (`MIN_ALTITUDE must be below MAX_ALTITUDE`). Every accepted change dirties the plan, also for items that do not enter planning.

**Reset.** `AGENT_START_PROCESS.RESET` (`AGENT_PLANNER_RESET_ITEM_NAME`, an alias of `AGENT_RESET_ITEM_NAME` as for the Imager, Guider, Mount and Platesolver agents) is handled by `start_handler()`: while a process runs it gets the answer of any start request, Busy with `A process is already running`, and changes nothing. Otherwise `reset_features_and_settings()` sets every item of `AGENT_PROCESS_FEATURES`, `AGENT_PLANNER_SETTINGS` and `AGENT_PLANNER_OPERATION_DURATIONS` to its default under the lock, publishes the three properties Ok, dirties the plan, lets the known estimates follow the default overheads (`estimates_follow_overheads()`, shared with `settings_handler()`), saves the configuration (`save_config()`, so a suspended save stays suspended) and re-evaluates safety; `AGENT_START_PROCESS` then ends Ok with `Reset to defaults` and every item off. The tasks and their records are user data and are kept, as the Imager Agent keeps its sequences.

**Task progress.** `update_progress()` publishes `AGENT_PLANNER_TASK_PROGRESS` after every status publication and from `progress_tick()`: Busy while the current record (`record`, or the reconciled `orphan`) is `RUNNING`, also while it is paused, with `PROGRESS` = min(99, ⌊100 × elapsed / expected⌋), where elapsed is `planner_exec_elapsed()` (the time since `start` without the paused time) and expected is `end − start` of the record, the duration it was dispatched with (`planner_task_duration()` when that is empty); otherwise Ok with 0. It publishes only when the percent or the state changes, and while the record runs unpaused below 99 it queues `progress_tick()` for the time the next percent is reached. Owner decision: a separate property, not an item of `AGENT_PLANNER_STATUS`, as in the Scheduler Agent's `AGENT_SCHEDULER_TASK_PROGRESS`.

**Abort, stop, pause.** `abort_handler()` reads the request items itself: of several items the first of ABORT, STOP and ABORT_TASK counts. During `EXECUTE_PLAN` it calls `execute_abort()`, `execute_stop()` or `execute_cancel()`; a request that changes nothing is answered with the current state and a message (`The abort is already in progress`, `The abort is in progress, STOP changes nothing`, `The abort is in progress, ABORT_TASK changes nothing`, `The stop is already in progress`, `The execution is already being cancelled`, `Nothing to abort or stop`). `publish_abort_state()` sets `ABORT_TASK` while the property is Busy without ABORT and STOP. Outside `EXECUTE_PLAN`, `ABORT` stops a running `RESCHEDULE_PLAN` and is answered Ok, also without a process; `STOP` without a process is refused with `No process is running`, `ABORT_TASK` without `EXECUTE_PLAN` with `No execution is running`. `pause_handler()` refuses a pause without `EXECUTE_PLAN` (`No plan execution is running`) and answers redundant requests with `The plan execution is already paused` or `... is not paused`.

### 6.2 Publishing rules

- **One update per handler.** A handler that changes several tasks, above all a planning run, applies all changes and then publishes `AGENT_PLANNER_TASKS` once (`publish_tasks()`, `publish_plan()`). INDIGO sends only the changed items, so the single list is cheap.
- **Order.** Additions and changes: `AGENT_PLANNER_TASKS` first, then `AGENT_PLANNER_STATUS`. Removals of a task or a record: `STATUS` first. A planning run that removes records publishes the status before and after the task update. No UUID in a status text names a task or record a client has not received or that is already gone.
- **Add and delete** change the item count, so the property is deleted and defined again in the same handler (`create_tasks_property()`), with no other planner update in between.
- `compute_status()` derives `PHASE`, `REASON` and `PLAN`; `set_phase()` and `set_status()` publish them.

## 7. Planning

### 7.1 Inputs

- the candidates (`planner_plan_is_candidate()`): enabled ordinary tasks with outstanding or `PLANNED` executions, not unreachable and without a script error;
- their records, effective durations, spacing, retry delays and windows;
- the site, now (`t0`), the settings, the strategy, `MERIDIAN_FLIP`;
- a `RUNNING` execution, which occupies `[started, max(started + duration, t0 + 60 s)]`: one that has run past its expected end, for example an adopted orphan after a restart, has not ended and keeps the time until a minute after `t0` (`occupy_fixed()`, `overrunning_execution_occupies_until_after_t0` in `test_agent_planner_plan.c`);
- the reservation of night hooks: the summed explicit `@duration` of the enabled hooks that declare `NIGHT_START`, at the night start, and `NIGHT_END`, at its end. A hook without `@duration` reserves nothing. In `EXECUTE_PLAN` the `NIGHT_START` reservation follows the executor (`plan_settings()` passes `executing`, `night_start_done` and `night_done_end`, `occupy_fixed()`): once the `NIGHT_START` occurrence of the night has begun, the night being the one that overlaps `[night_start_done, night_done_end)` (`planner_sky_same_night()`, 7.2), nothing is reserved at its start, since a running hook occupies its own time as a `RUNNING` record and an ended one needs none. An occurrence still pending has not begun (`night_start_done` is passed only while `NIGHT_START` is not pending): at a start during a night in which the stored plan has work, `NIGHT_START` becomes pending before the planning that precedes `STARTUP`, and its hooks run after that planning (`pending_night_start_is_reserved_before_startup` in `test_agent_planner_hooks.c`). In a night that started before `t0` without a begun occurrence the reservation is `[t0, t0 + reserve]`, because the hooks run right after `STARTUP` or as soon as the night has work. The executor starts hooks only between executions, so in `EXECUTE_PLAN` the reservation, at the night start or at `t0`, starts no earlier than the end of the time the `RUNNING` executions occupy (`reserved_night_hook_time_follows_a_running_execution` in `test_agent_planner_plan.c`). The `NIGHT_END` reservation is unchanged. `RESCHEDULE_PLAN` outside `EXECUTE_PLAN` always reserves at the night start.

- the forecast runs of the urgent tasks (`prepare_urgent()`, `reserve_urgent()`), which occupy their time as the night hooks do, so both strategies place ordinary executions around them: an exact fit before an urgent start is allowed, a shorter execution is preferred to a gap, and an execution that would still run at the urgent start is planned after it. Only a task the executor would start reserves time (`planner_urgent_possible()`): enabled, O > 0, the window not over, the duration known and no script error, and a reachable target. `reserve_urgent()` simulates the horizon from `t0`: each run starts at the earliest second at which the retry delay and the spacing have passed (`planner_plan_earliest()`) and window and constraints hold for the whole run, but not during a `RUNNING` execution or a reserved night hook (`urgent_start()`); of several tasks the earliest start goes first, equal starts by the order of 10. Every run is assumed to succeed and to last its effective duration. Free time between urgent runs that is shorter than every ordinary execution is occupied as well, which keeps the number of intervals small. The first forecast run is returned in `reserved_urgent`, `reserved_start` and `reserved_end` for the executor; without an ordinary candidate nothing is forecast. `RESCHEDULE_PLAN` outside `EXECUTE_PLAN` reserves in the same way;
- in `EXECUTE_PLAN` in standby, the `RESUME` time counts against the first forecast urgent start only and occupies nothing (`resume_lead`, `resume_end()`, `clear_urgent()`): an execution dispatched before the hooks are over begins at `t0` plus their summed `@duration`, but no later than its latest start, and when it would still run at the urgent start it is placed after the urgent run, so a shorter one takes the time. The hooks may take less, so they never cost an execution its place (`place_executions()`): the complete plan of the strategy is made without the `RESUME` time first. Only when an execution of it would meet the urgent start with that time (`resume_matters()`), a second complete plan is made with it, and it is taken only when every task has at least as many executions as in the first one (`places_all()`); otherwise the first plan stays unchanged and the dispatch decides (9.2 step 10). `resume_time_never_costs_an_execution` in `test_agent_planner_plan.c` checks this on pseudo-random task sets. With 128 tasks of 1000 executions the second plan adds about 40 ms (`bench_planner_plan`, Apple M3 Pro). `NIGHT_START` hooks still to come in the night end the standby themselves, so the time reaches at most to the start of that night.

Urgent tasks and hooks are never planned, they only occupy time. `RESCHEDULE_PLAN` first waits for pending estimates of its candidates and of the urgent tasks with outstanding executions (`planner_plan_estimate_pending()`), at most 10 s each (`await_estimates()`, PHASE `ESTIMATING`), then calls `planner_plan()` once (`run_planning()`). A stored `RUNNING` record that is still unresolved after a restart is failed first (`reconcile_at_start()`).

### 7.2 Night and horizon (`_sky.c`)

- **Night**: the Sun below −6°, −12° or −18° by the night feature, shifted by `NIGHT_START_OFFSET` and `NIGHT_END_OFFSET`. Crossings are found by a 60 s scan and bisection to 1 s; nights that overlap after the offsets are merged (`planner_sky_find_night()`). A night computed again is the same night when it overlaps the earlier one (`planner_sky_same_night()`, as the Scheduler Agent's `same_night()`): its ends may have moved, after a change of the offsets or, in a polar night, because a night that does not start or end within the scan (`open_start`, `open_end`) has the scan ends as its ends, and these move with the time it is computed at (`polar_night_is_one_night_by_overlap` in `test_agent_planner_sky.c`).
- **Horizon** (`planner_sky_horizon()`): from `t0` to the later of the next sunrise (Sun at −0.833°) and the end of the coming night. Planned between the end of a night and sunrise, the coming night is the following one. Without a night within 24 h the horizon is `[t0, t0 + 24 h]` and the message `No night starts within 24 h, the night hooks do not run` is sent; a night lasting more than 24 h also ends the horizon after 24 h. A night that does not end within the scan is reported with `The Sun does not rise above the night limit, the night does not end`, the wording of the Scheduler Agent.

### 7.3 Grid and samples

- `planner_sky_grid_new()` builds points every 60 s from `t0` to the horizon end plus the longest duration. Per point: Sun altitude, Moon RA/Dec of date and altitude, elongation ψ, illumination `(1 − cos ψ) / 2`, days from full Moon `A = 29.53 × (180° − ψ) / 360°`, and LST. Sun and Moon come from `indigocat_sun_equatorial_coords()` and `indigocat_moon_equatorial_coords_coarse()`; the Moon altitude is geocentric.
- `planner_sky_track_new()` precesses a task's J2000 `@target` to the equinox of date once (`indigocat_precess()`), or interpolates the position of date of an `@orbit` for every time (7.13), and computes per point the altitude (`indigo_radec_to_altaz()`), airmass (`indigo_airmass()`), hour angle normalized to (−12, 12], and Moon separation. Between points Sun and Moon positions are interpolated linearly. If roundoff at the zenith or nadir makes the altitude calculation return NaN, `altitude_of()` uses 90° minus the distance from the zenith, with the cosine clamped to [−1, 1]. This applies to the target, Sun and Moon.

### 7.4 Constraints (`planner_sky_check_point()`)

- altitude above 0, at or above `max(MIN_ALTITUDE, @altitude min)`, at or below `min(MAX_ALTITUDE, @altitude max)`;
- airmass at or below the limit; hour angle in range with wrap-around;
- Sun below the twilight limit (`planner_sky_twilight_limit()`);
- while the Moon is up: separation at least `D / (1 + (A / W)²)` with `width W`, or D (`planner_sky_moon_limit()`), and illumination at most the limit;
- absolute window, or nightly UTC window (`planner_sky_in_nightly_window()`).

A start `s` for duration `d` is feasible when `[s, s + d]` lies in the horizon and the window, every constraint holds at each integer second including both ends (`planner_sky_check_run()`), and `s` is at or after the retry delay and the previous start plus the spacing.

The span search, run check and latest-start search share `next_sample()`. They use the 60 s grid and check every second of any cell that `refine_cell()` selects, even when both grid points give the same result. The decision uses the left grid point also for runs starting between grid points.

- An absolute window selects the cell containing the opening or the first second after the inclusive end. A nightly window selects cells touching either UTC limit, including across midnight.
- For a linearly interpolated position, the shorter RA arc in degrees plus the absolute change in Dec bounds the angular travel. The calculation adds 0.00001° for rounding near coincident and antipodal points. Each orbit cell uses its fraction of the hourly travel. A fixed target has zero travel. Cells without two grid points always get one-second checks.
- Altitude can change by at most that travel plus the sidereal rotation (allowing 1.01 h per hour). This bounds target altitude even at culmination, Sun altitude at twilight and Moon altitude at the horizon. Hour angle uses the same bound on the 24 h circle. Above the horizon, airmass decreases with altitude, so the altitude range bounds it too.
- While the Moon is up, the sum of the two bodies’ travels bounds the change in each angular separation. Sun–Moon elongation bounds the illumination change (at most 50 percentage points per radian) and the range of Moon ages. The separation limit decreases with age when a width is given. A cell needs refinement if the distance and limit ranges overlap.

The search checks each second whenever any of these boundaries is within reach. This makes the first changed sample the transition second, even for multiple changes in a minute. `planner_sky_track_spans()` includes the horizon as the final sample even in a partial cell. A span still open there includes the last second. `planner_sky_latest_start()` extends a feasible run to the end of its span and subtracts the duration, so even a short run cannot jump over a forbidden gap.

**Quality** of a run (`planner_sky_quality()`): the mean over its grid points of `100 × max(0, alt) / alt_transit`, clamped to 0..100, with `alt_transit = 90° − |φ − δ|`, for an `@orbit` the highest culmination from `t0` to the end of the horizon; 0 without a position.

**Reachability** (`planner_sky_reachable()`): unreachable when the upper culmination `90° − |φ − δ|` is at or below 0 or below the effective minimum, when the lower culmination `|φ + δ| − 90°` is above the effective maximum, or when the maximum is not above the minimum. The reason gives the numbers (`unreachable: culminates at 15.3°, below the minimum altitude 20°`, `unreachable: lower culmination at ...`, `unreachable: the maximum altitude ... is not above the minimum altitude ...`), and a message `Task <uuid> is <reason>` is sent when it appears or changes.

### 7.5 Meridian flip (`planner_plan_flip()`)

With `MERIDIAN_FLIP.ENABLED` on, a run flips when its hour angle at the start is negative and `HA_start + d × 1.0027379 / 3600 ≥ OFFSET`. Its loss is `FLIP_PENALTY` minutes plus, under a negative offset, the pause before the meridian, `−max(HA_start, OFFSET)` hours. The record gets the flag `flip`. For an `@orbit` the hour angle at the end is reduced by the change of the RA during the run.

### 7.6 Ordering

Priority first and absolute. Among equal priorities (`compare_candidates()`):

1. the end of the candidate's current feasible run, earlier first;
2. altitude quality at the candidate start, higher first;
3. slack, the feasible start minutes left in the horizon, fewer first;
4. `@created`, earlier first;
5. UUID.

Within a task, executions are taken in record order: `PLANNED`, recorded `UNPLANNED`, derived.

### 7.7 COMPACT (`place_compact()`)

For each priority level from the highest, time is simulated from `t0` over the time the higher levels left free. At each instant the level's candidates that can start without overlap are compared by the criteria, the first is placed, and time moves to its end; otherwise time advances to the next instant at which one can start or to the end of the next occupied interval. A higher level is never displaced by a lower one.

### 7.8 ALTITUDE (`place_altitude()`)

- **Value** of a run: `quality × d / 3600 − 100 × flip loss in hours` (`run_value()`); J is the sum.
- **Seed**: the COMPACT plan (`seed_compact()`).
- **Moves**, in a fixed scan order (plan order, ties by UUID), kept when the plan stays feasible and J rises by more than 10⁻⁶ (`search_run()`): move one execution to its best-value start in free time (`move_execution()`), exchange two adjacent executions (`exchange_executions()`), insert an outstanding execution COMPACT left unplaced, by criteria 1–6 (`insert_outstanding()`).
- **Feasibility of a move**: whole-run constraints, spacing and retry delays, no execution COMPACT placed is dropped, reserved hook time and forecast urgent runs respected (`item_feasible()`, `chain_holds()`).
- **Budget**: at most 20,000,000 evaluated starts (`count_evaluation()`), not timed; the same inputs give the same plan.
- **Fallback**: when the search result does not beat COMPACT's J, COMPACT is used.
- **Stability**: when the plan is not dirty (only time and the executor's progress passed, 7.12), the existing `PLANNED` times are kept while still feasible, each with its own record, as fixed items; the search may only insert outstanding executions around them (`seed_kept()`). In start order, a record that starts before `t0`, before the end of the record kept before it (the successor of a run that ended late, or the run after a task whose measured duration grew: the kept records are checked with the current effective duration, 7.9), before the earliest start of its task or within the spacing after a kept record of its task that moved (`kept_from()`), follows at the earliest such time when it moves by at most `shift_limit` (`SLIP_TOLERANCE`, `plan_settings()`), so the chain behind a late run moves as far as it must and the next gap absorbs the delay; after a run that ended early, the record that started at its planned end (`progress_end`) starts at `t0` when it is feasible there. The order is never searched again. A record that is not feasible at its shifted start, or would move by more than `shift_limit`, is left to the search (`late_end_moves_the_chain`, `early_end_starts_the_next_run`, `infeasible_shift_left_to_the_search`, `shift_keeps_the_spacing`, `kept_order_after_a_late_end`, `measured_duration_rechecked` in `test_agent_planner_altitude.c`). The kept plan is committed whenever it holds at least as many executions of every task as COMPACT placed (`holds_compact()`), without comparing its J with COMPACT's: stability takes precedence over the fallback, so a plan does not drift while the executor waits, even when passed time has made the COMPACT plan's J higher (for example after an execution ended on time and freed earlier time, or when a kept start is feasible but lower than COMPACT's would be; `kept_plan_used_below_compact_value` in `test_agent_planner_altitude.c`). Only when the kept plan drops a COMPACT placement, or the search is aborted, is the plan searched anew from the COMPACT seed, where the fallback applies.

Both strategies set each record's start, end (start plus effective duration), latest start and flag (`commit()`, `write_back()`). Executions not placed get a reason (`unplaced_reason()`, `derive_reason()`).

### 7.9 Durations and estimation

`planner_task_duration()` returns the first of: `@duration` (`set`); the run length of the latest `SUCCEEDED` record whose body hash equals the current body, without the time it was paused (`measured`, 9.6); the estimate of the current body (`estimated`); 3600 s (`default`).

Estimates (`estimator_kick()`, `planner_estimate_needed()`) run one at a time whenever a Scripting Agent is related, also during a running sequence, because an urgent task added then needs its duration at once (the marker keeps the run in `RUN`, 8.2): at ADD and body edit, at any edit of a task with a script error or a failed estimate, after the configuration restore for a task without an estimate of its body, and, for environment failures, when a Scripting Agent appears (`planner_estimate_retry_environment()`). Hooks get none; the estimate of a hook with `DEFAULTS` is its validation (11.3), is sent before the others and is never a duration.

`planner_estimate_apply()` keeps the counts of `Sequence.prototype.estimate()` and `planner_estimate_overheads()` turns them into

```text
duration = max(1, round(exposure + frames × FRAME_OVERHEAD + Σ slow_i × duration_i + operations × OPERATION_OVERHEAD + waits))
```

`slow_i` is the count of a slow step type from `estimate().slow` (`FOCUS`, `PRECISE_GOTO`, `SLEW`, `SYNC_CENTER`, `PARK`, `HOME`, `DOME_SLEW`, `DOME_PARK`, `DOME_OPEN`, `DOME_CLOSE`, `CALIBRATE_GUIDING`, `COOLER`, `FILTER_CHANGE`, `ROTATOR_GOTO`, `planner_slow_step`) and `duration_i` its item of `AGENT_PLANNER_OPERATION_DURATIONS` (defaults 180, 150, 120, 30, 120, 120, 180, 180, 60, 60, 180, 300, 5 and 60 s); `operations` counts the other equipment steps (unpark, dome unpark, guiding start) and `OPERATION_OVERHEAD` defaults to 5 s. A library whose `estimate()` has no `slow` gives empty slow items, so its slow steps, which it counts in `operations`, get `OPERATION_OVERHEAD`.

The duration follows the overheads and the operation durations: `settings_handler()` and `operation_durations_handler()` compute it again for every known estimate when `AGENT_PLANNER_SETTINGS` or `AGENT_PLANNER_OPERATION_DURATIONS` changes, and a restored task gets it from its stored counts and the current overheads (`add_task_handler()`), so a change of `FRAME_OVERHEAD` or `OPERATION_OVERHEAD` applies at once, also across a restart, without estimating the body again.

`UNKNOWN` gives the default with a message; `SUPPORTED` false (a library without `estimate()`), no answer within 10 s (`estimate_timeout()`) or a missing embedded library are environment failures (default, retried later). A body that throws, or never calls `start()`, is a script error: the task is excluded from planning until an edit. The duration is a planning value, not a time limit.

### 7.10 Reasons (`planner_sky_check_text()`)

`window not open yet`, `window ends before the run can finish`, `outside of the nightly window`, `sun above <limit>`, `target below the horizon`, `target below the altitude limit`, `target above the altitude limit`, `airmass too high`, `hour angle out of range`, `too close to the moon`, `moon too bright`, each with ` before the end of the run` when it fails only later in the run, and `no time left before <horizon end>`. An execution that would have a slot without the forecast urgent runs gets `would be interrupted by urgent task <uuid> at HH:MM UTC` instead of the last one (`blocking_reservation()`, `planner_urgent_text()`). The run end is rounded to the 60 s grid for the reason, so it may name a constraint where only free time was missing.

### 7.11 Results

A manual run ends `AGENT_START_PROCESS` Ok with `Planned <p> of <q> outstanding executions until <horizon end>` or Alert (`No site: relate a Mount Agent with a valid site`); `ABORT` is checked between placement steps (`run_aborted()`), the records are restored from snapshots (`take_snapshots()`, `restore_snapshots()`) and the run ends `Planning aborted`. An automatic run during `EXECUTE_PLAN` reports through `STATUS.PLAN`, `PLANNED_AT` and `NIGHT`. The `.config` is saved after every run.

### 7.12 Dirty plan

The plan is dirty after: a task added, deleted or edited in a plan-affecting way (every edit of a hook except `@priority` counts); O grows or a record returns to `UNPLANNED`; an ABORT_TASK cancels an execution (the rest of its time is free); an urgent task ends; a hook occurrence that serves `STARTUP`, `NIGHT_START` or `SHUTDOWN` ends (`end_dirties()`, `PLANNER_TRIGGERS_DIRTY`: the plan made before `STARTUP` did not know its run time, the `NIGHT_START` reservation ends with its occurrence so the first execution may start at once, and a process ended by `SHUTDOWN` starts the next one from a new search); a change of the strategy, the night, any setting, the site or `MERIDIAN_FLIP` (`ENABLED`, or `OFFSET` while enabled); an ordinary run ending farther than `SLIP_TOLERANCE` away from its planned end; a start slipping beyond `SLIP_TOLERANCE`; reaching the horizon end of the last plan, which is how a new night is detected; the end of the unsafe hold (12), whether or not it interrupted work; any hook aborted by the hold (its outcome is an interruption); and after the configuration load. A dirty plan is planned with `keep_planned` false and STATUS.PLAN shows `DIRTY`.

Every end of the standby goes through `end_standby()`: `RESUME`, `SAFE` or `NIGHT_START` hooks that succeeded, an ordinary or urgent dispatch, and every end and start of the process (`reset_hooks()`: `STOP`, `ABORT`, a failed hook, a lost agent). While the `RESUME` time the plan counted from `t0` against a forecast urgent start (7.1, `resume_end`) is not over, it makes the plan dirty, because an execution placed after the urgent run may fit before it now; the next plan is made without the standby and counts none, so this plans again once (`resume_hook_shorter_than_its_duration`, `stopped_resume_hook_frees_its_time` in `test_agent_planner_hooks.c`, `safe_hook_frees_the_resume_time` in `test_agent_planner_safety.c`). After a restart the plan is dirty anyway. With `AUTO_RESCHEDULE` off the plan stays dirty and its starts stand until `RESCHEDULE_PLAN`, which is refused while `EXECUTE_PLAN` runs, so it never plans in standby. Any other end of an `IDLE`, `RESUME`, `SAFE`, `UNSAFE` or `NIGHT_END` occurrence that ran to its end changes no planning input and leaves the plan as it is: nothing is planned again, so the next execution keeps its start (`idle_hook_keeps_the_altitude_plan` in `test_agent_planner_hooks.c`). An ordinary run that ends 10 s or more away from its planned end, but at most `SLIP_TOLERANCE` (and was neither retried nor interrupted), is progress (`plan_progress`, `progress_end` = its planned end): with `AUTO_RESCHEDULE` the next decision plans with the plan kept (`keep_planned`, `progress_end`, `shift_limit`, 7.8; `late_end_progress_replan_starts_the_successor` in `test_agent_planner_hooks.c`), without it nothing is planned and the late dispatch or the planned start applies; STATUS.PLAN stays `VALID`. A slip at the dispatch is not progress: within `SLIP_TOLERANCE` it changes nothing, and the end of that run is then progress or not by the same rule; beyond it the plan is dirty, since the executor is farther off the plan than any shift it keeps.

### 7.13 Moving targets (`planner_sky_position()`, `planner_sky_ephemeris_cover()`)

- **Definition.** The position of an `@orbit` is the astrometric J2000 position of `indigocat_orbit_astrometric()`: two-body motion with light time, without aberration, the frame of `@target`. It is topocentric when the site is known, else geocentric; planning always has a site, so only an estimate can be made without one. The rates come from `indigocat_orbit_motion()`, topocentric as well, in arcsec/h. They need no limit: the function takes the difference of two positions 600 s apart, so no rate can exceed 180° in that time, 1080 arcsec/s, which is within the range of the mount property.
- **In planning** the grid holds hourly positions of the Earth and the site, common to all orbits (`planner_sky_ephemeris`). A track has hourly positions of the body precessed to date and interpolates RA and Dec linearly between them, so altitude, airmass, hour angle and Moon separation follow the motion, also at the exact ends of runs. The largest error of the interpolation was 0.04″ for Vesta and 12P (1.6 to 1.7 AU), 0.25″ for Eros (0.21 AU), 2.8″ for Phaethon (0.07 AU) and 20″ for 1994 PC1 (0.013 AU), compared with 15′ of sky rotation in one 60 s grid step.
- **Reachability** and the divisor of the quality use the highest upper and the lowest lower culmination between `t0` and the end of the horizon (`planner_sky_orbit_prepare()`). `unreachable` therefore holds for this horizon only; the next planning run judges the task again.
- **The coordinates** of a record and of `planner_task` are computed directly for their time, not interpolated.
- **`@motion`** does not enter planning: its `@target` is the position at the start of a run, whenever that is.
- **Old elements.** Elements whose epoch is more than 120 days from the start of the plan (`PLANNER_ORBIT_MAX_AGE`) are reported once, `Task <uuid>: its orbital elements are for <date>, <n> days from now; the computed positions may be off, update the elements` (`report_old_elements()`), again after an edit of them or a restart. An epoch outside the years 1970 to 3000 is written as `JD <number>`, because not every C library converts it. Elements without an epoch give no message, and the task runs in any case.
- **Cost.** 128 orbits instead of fixed targets add about 11 ms to the worst case of 137 ms under COMPACT (`bench_planner_plan`, Apple M3 Pro).
- **Fixed targets** use the same code with one position for all times and get the same numbers as before.

## 8. Scripting protocol

### 8.1 Embedded library

`indigo_drivers/agent_scripting/indigo_agent_scripting.c` includes the generated `library/Sequencer.js.dat` (`indigo_hexdump` in `Makefile.inc` and in all four `PreBuildEvent`s of the `.vcxproj`, checked in like `boot.js.dat`) and, right after `boot.js`, defines the global string `indigo_sequencer_source` with `duk_def_prop()` as not writable and not configurable. It is never evaluated by the Scripting Agent; any script may load it with `(0, eval)(indigo_sequencer_source)`.

The planner never relies on a library loaded by a client. It loads the embedded copy in the prepare script and in every dispatch and estimate wrapper while no sequence runs, so its sequences always run on the version it was built with. It never reloads under a running sequence. A Scripting Agent without the global ends `EXECUTE_PLAN` with `The Scripting Agent <name> has no embedded Sequencer library; update INDIGO on its host`, and an estimate fails as an environment failure.

### 8.2 Wrapper and dispatch marker

`planner_script_run()` builds the script sent through `AGENT_SCRIPTING_RUN_SCRIPT.SCRIPT` of the device `Scripting Agent` (in its own namespace). In one evaluation under the interpreter mutex it:

1. checks `indigo_sequencer_source` (`The Scripting Agent has no embedded Sequencer library`);
2. for a run, refuses when `indigo_sequencer.sequence` is not null (`Another sequence is running`);
3. loads the embedded library when no sequence runs;
4. defines the global `planner_task` (`task`, `execution`, `name`, `run`, `estimate`, `ra`, `dec` with `@target` or `@orbit`, and `ra_rate`, `dec_rate`, `rate_unit` with `@motion` or `@orbit`; strings as JSON literals, `planner_script_json()`); an estimate restores the previous value, or deletes it, when it ends, also after a throw;
5. for a run with task defaults, builds and checks their sequence and puts it in front of the one of the body (11.3); without them the script is the same as before they existed;
6. evaluates the escaped body with indirect `eval` in global scope; for an estimate `Sequence.prototype.start` is replaced by a function that stores `this.estimate()` and restored afterwards;
7. for a run, reports `The task did not start a sequence` when `indigo_sequencer.sequence` is still null, or the script error;
8. defines or updates `AGENT_PLANNER_DISPATCH` (text, RO, group `Planner`) with `OWNER`, `TOKEN`, `RUN`, `KIND` (`run`, `estimate`, `prepare`), `RESULT`, `WARNING`, `EXPOSURE`, `FRAMES`, `OPERATIONS`, `WAITS`, `UNKNOWN`, `SUPPORTED` and one item per slow step type with its count of `estimate().slow`.

Tokens: the execution UUID for a run, `estimate:<task uuid>:<body hash %08x>` for an estimate, `prepare:<process start>#<n>` for the start (the counter keeps a late answer of an earlier attempt from confirming a later one). `TOKEN` names the last answer, so an estimate during a run replaces it. `RUN` names the run whose sequence is the current one at every answer, also of an estimate: a confirmed run keeps its token together with its `indigo_sequencer.sequence` in the global `indigo_planner_run`, and `RUN` is empty while no sequence or another one runs. The property outlives library reloads and planner restarts, which reconciliation needs. The planner relies on `indigo_sequencer.sequence` being non-null exactly while a sequence runs; an integration test pins this.

### 8.3 Ownership

- **Prepare** (`send_prepare()`, `planner_script_prepare()`): checks the library, that no sequence runs and that no other owner holds the sequencer (`The sequencer is owned by <owner>`), loads the embedded library and calls `indigo_sequencer_take({ name, imager, mount, guider, solver })`. The take is confirmed by the marker and by `SEQUENCER_OWNER.OWNER`, both within `START_TIMEOUT` (`prepare_answer()`, `prepare_check()`; `The sequencer ownership was not confirmed within START_TIMEOUT`).
- **Hold** for the whole process.
- **Loss** (`ownership_check()`): a different owner during the process lets a running execution finish and then ends the process Alert `Sequencer ownership lost`.
- **Release** (`send_release()`, `planner_script_release()`) at every process end.
- **Stale ownership** after a restart is released only when no process runs, no orphan is monitored, the configuration restore has ended and `CONFIG` is not Busy (`release_stale()`): `The stale sequencer ownership of the planner is released`.

### 8.4 Track rate offset

A run that sets `MOUNT_TRACK_RATE_OFFSET`, for example with `set_object_motion()`, and ends before its `reset_track_rate_offset()` would make the next target drift. The planner therefore observes the property (`observe_offset()`) of the Mount Agent the sequencer was taken with (`offset_mount()`, from `SEQUENCER_OWNER`, also when that agent has disappeared; without an ownership the one in use) and clears it around every run of a task or a hook:

- **after** a run, whatever ended it: `clear_offset_start()` is called by `after_execution()`, by `finish_execute()` while a record is still set (a user ABORT, a stop timeout) and by `orphan_outcome()`. The next decision, the release of the sequencer and the end of the process do not wait for it;
- **before** a run: `offset_step()` lets `dispatch()` follow only when the property is not Busy and the offset is 0. Otherwise it starts a clearing, or waits for the one in progress, with the reason `waiting for the mount to clear its track rate offset`. The wait is part of the decision loop (9.2), so ABORT and STOP end it at once, and a pause, the unsafe hold, an urgent task and a foreign sequence act as in any other wait. An estimate changes nothing.

A mount driver drops a change that arrives while the property is Busy, for example with the change of the run that was just aborted. So `clear_offset_step()` sends the change only when the property is not Busy, and again, at most once a second, until the mount shows an offset of 0 (below 0.001 "/s) and has not answered with Alert. It runs on every change of the property and as a delayed handler, never as a blocking wait. An offset that is 0 already causes no change, `DEC` is sent only when the property has it, and a mount without the property has nothing to clear.

The change is sent by a script of its own (`planner_script_clear_offset()`), which does nothing while a sequence runs or another client owns the sequencer; the clearing then ends, and the offset belongs to the other client. When the Scripting Agent is lost during a run, `scripting_lost()` makes the planner send the change to the Mount Agent itself.

A clearing ends at the latest after `STOP_TIMEOUT` with the message `The track rate offset of <mount> was not cleared within STOP_TIMEOUT`. This alone has no further effect: the limits and the outcome of a wait belong to the decision loop (`offset_since`). They count from the first decision that waited, whatever clearings end or start meanwhile, and the wait is dropped by every decision that does not wait (a pause, the unsafe hold, a foreign sequence, nothing to run) and by the end of the process, so the next dispatch gets a fresh attempt with the full time. A clearing left by the previous process does not shorten it: on the same mount it goes on with the full time of the new wait, and when another Mount Agent is in use now, the clearing of that one replaces it. A run that still waits after `STOP_TIMEOUT` is not started, its record stays as it is, and the process ends Alert with `The track rate offset of the mount was not cleared` after the `SHUTDOWN` hooks. `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks close and park, so they wait at most 5 s and then start with an offset that is not cleared, with a message.

## 9. Executor

### 9.1 Start (`execute_start()`, `execute_started()`)

1. Refused at once: `No Scripting Agent is related`, `Agents must be on the host of the Scripting Agent`, `No site: relate a Mount Agent with a valid site`, `The task defaults <uuid> are invalid: <reason>` (11.3), `A process is already running`.
2. An orphan of a restart (9.11) is adopted first (`Plan execution started, the running execution <uuid> is adopted`); prepare follows when its sequence ends.
3. Prepare and take (8.3). A foreign sequence postpones the start: PHASE `STARTING`, REASON `another sequence is running`, prepare again when `SEQUENCE_STATE` leaves Busy. `The sequencer is taken, the plan is executed` confirms.
4. Stale `PLANNED` records become missed windows and window expiry is applied; reachability is applied by the next planning run.
5. With `AUTO_RESCHEDULE` and a dirty or empty plan, planning runs.
6. Unsafe conditions, or safe for less than `SAFE_DELAY`, postpone the work: `Unsafe conditions, the start waits for safe conditions`. Otherwise `STARTUP`, then `NIGHT_START` during a night with work.

### 9.2 Decision point (`decide()`)

Called from `executor_tick()`; the first step that applies acts:

1. a sequence of this planner runs: wait; `running_checks()` decides an urgent or unsafe interruption;
2. a foreign sequence runs: REASON `another sequence is running`; an eligible `abort_current` urgent task aborts it;
3. an abort is stopping: wait (9.8);
4. hooks due: run the next occurrence by precedence (`hook_step()`); never during a sequence;
5. STOP requested: end (9.7);
6. paused or in the unsafe hold: wait;
7. an urgent task is eligible: `RESUME` first in standby, then dispatch;
8. an estimate of a candidate or of an urgent task is pending: wait, at most 10 s each; only urgent tasks start;
9. `AUTO_RESCHEDULE` on and the plan dirty, or a progress replan pending (7.12): plan. The plan also becomes dirty here when the time of its first forecast urgent run has begun and no urgent task runs (a pause, a changed constraint), so the rest of that time is used;
10. the earliest `PLANNED` record (`planner_exec_earliest()`): its latest start passed → missed window (`missed_window()`), repeat; `planned start ≤ now ≤ latest` and the constraints hold on `[now, now + d]` with fresh ephemeris (`planner_exec_runnable()`) → `RESUME` first in standby, then dispatch; a late dispatch is allowed when its run overlaps the next record, which is then delayed, not failed. Before the dispatch, and before `RESUME`, the urgent starts are forecast again with fresh ephemeris (`planner_urgent_next()`), because the start may be late, the duration may have changed or the plan may be older than an urgent task: when one lies after now and before the end of the run, the run does not start. With `AUTO_RESCHEDULE` the plan is made again, once per dispatch (`held_replanned`); otherwise, and when the new plan gives the same, another record that is due and ends by the urgent start runs (`planner_exec_fitting()`), or the executor waits with REASON `<task uuid> would be interrupted by urgent task <uuid> at HH:MM UTC`. An urgent start that is not after now holds nothing, since step 7 has just refused it, so a task that is never found eligible cannot starve the others. In standby the run is taken to begin after the `RESUME` lead here, in the plan and in the REASON (`resume_lead()`), but no later than its latest start (`planner_exec_begin()`). An execution that fits without the lead is not given up for it: a plan made in standby keeps it before the urgent run only when work would be lost otherwise (7.1), and without `AUTO_RESCHEDULE` its planned start is the only one, so the dispatch does not judge that again: when no other due record fits, `RESUME` runs at once, which the urgent run needs too, and the check follows out of the standby. Otherwise wait, run `IDLE` when due (`idle_due()`), and schedule the next tick at the earliest of the planned start minus the `RESUME` lead (in standby), the forecast urgent start, the next night boundary and `CHECK_INTERVAL` (`wait_delay()`). REASON is the same text for the first ordinary task that could run now but not end by the forecast urgent start, when no other one could (`reserved_reason()`, `planner_exec_held()`), else `<uuid> starts at HH:MM UTC, as planned`;
11. no `PLANNED` record: the automatic stop when every ordinary and urgent task is finished or disabled (`planner_exec_finished()`; `SHUTDOWN`, then `All tasks finished`); with `AUTO_RESCHEDULE` the next night is planned at the horizon end; without it the process ends at the horizon end after `SHUTDOWN` (`The plan ended at <time>; with AUTO_RESCHEDULE off only RESCHEDULE_PLAN assigns new times`); otherwise wait, REASON as in step 10 while a task waits for a forecast urgent start, else `nothing can run before <horizon end>`.

### 9.3 Dispatch (`dispatch()`)

Before an ordinary or urgent dispatch the executor waits for a pending validation of the task defaults (`defaults_step()`, 11.3) and for the track rate offset (8.4). The record becomes `RUNNING` (`planner_exec_run()`; an urgent dispatch takes or creates its record), the position of the task at that time (`script_position()`, 7.13) is stored in it, the `.config` is saved, the task item and the status are published, and the wrapper is sent with `START_TIMEOUT` (`start_timed_out()`). A slip beyond `SLIP_TOLERANCE` dirties the plan.

**Values of the script.** `planner_task` gets the position the record holds, from the same computation: with `@target` the header value, with `@motion` also the rates and the unit of the header, with `@orbit` the position and the rates, in arcsec/h, at the time of the dispatch. They are computed again for every first start, repeat, retry, urgent start and start after an interruption, after the waits above. The slew and the default steps still pass before the body applies the rates; the object then stands off by rate × delay, which is a constant pointing error and no trailing. The planner does not predict the end of the slew, because it does not know what the body does first. An estimate gets the values for its own time and stores nothing; it needs the rates, because `set_object_motion()` throws without them when the sequence is built.

### 9.4 Outcome (`dispatch_answer()`, `sequence_event()`, `sequence_outcome()`, `planner_exec_outcome()`)

- **`RESULT` non-empty**: `The Scripting Agent has no embedded Sequencer library` returns the record to `UNPLANNED` (`dispatch refused: ...`) and ends the process Alert; `Another sequence is running` returns it to `UNPLANNED` (a hook dispatch is retried at the next decision); any other result fails the record by the retry rules (`dispatch_refused()`).
- **No confirmation** within `START_TIMEOUT`: any late start is aborted, the record fails `Sequence start not confirmed`, the process ends Alert (`Plan execution aborted` when an ABORT waited for the answer, 9.7).
- **Started**: the outcome is the first `SEQUENCE_STATE` that is no longer Busy after it was seen Busy since the dispatch (`run_busy`), or after the confirmation when the Busy update was missed. The planner records its abort cause (`PLANNER_CAUSE_USER`, `_URGENT`, `_UNSAFE`, `_CANCEL`) before it requests an abort.

| `SEQUENCE_STATE` | `SEQUENCE_FAILURE.MESSAGE` | Cause | Result |
| --- | --- | --- | --- |
| Ok | | any but USER | `SUCCEEDED` with `ran` |
| Alert | non-empty | any but USER | FAILED with the message, retry rules |
| any | | USER | already FAILED `retry pending: aborted by user` at the ABORT, or at the confirmation of a start the ABORT waited for (9.7); not revised |
| any | | CANCEL, or any after an ABORT_TASK | already FAILED `cancelled: aborted by user` (9.7); not revised |
| Alert | empty | URGENT, UNSAFE | recorded `UNPLANNED`, `returns + 1`, no retry used (`interrupted by urgent task <uuid>`, `interrupted: unsafe`) |
| Alert | empty | none | FAILED `aborted externally` when the Scripting Agent's abort was observed (the planner then turns `PAUSE_WAIT` on: `Execution <uuid> was aborted by another client, the planner is paused`), else `Sequence failed` |

Afterwards the `.config` is saved, the task item and the status are published, and the next tick is scheduled (`after_execution()`).

### 9.5 Missed windows

A `PLANNED` record whose latest start has passed, or whose constraints fail at the dispatch check, returns to `UNPLANNED` with the same UUID, `returns + 1` and `missed window, latest start <HH:MM>`; no retry is used, the plan is dirty, and `Execution <e> of task <t> missed its window` is sent. Records made stale at the start are converted without that message.

### 9.6 Pause (`pause_handler()`, `set_paused()`, `forward_pause()`)

While waiting, dispatch is held. While a sequence runs, `PAUSE_WAIT` is forwarded to the Scripting Agent and the record shows `paused`; a resume continues the same execution. A sequence that ends during a pause is recorded and the planner stays paused. Hooks of `UNSAFE`, `NIGHT_END` and `SHUTDOWN` start while paused and are never paused (`pause_exempt()`, `PLANNER_TRIGGERS_NOT_PAUSED`). Unsafe transitions are handled while paused. `forward_pause()` also marks the start and the end of the pause on the record (`planner_exec_pause()`), also when a dispatch is confirmed while paused, so the paused time is left out of `ran`, of the measured duration (7.9) and of `AGENT_PLANNER_TASK_PROGRESS`; a pause still in progress when the record ends counts up to the end. The time of an exempt hook counts, since it is not paused.

### 9.7 STOP, ABORT and ABORT_TASK

- **STOP** (`execute_stop()`, `finish_stop()`): no new dispatch; the record that runs (ordinary, urgent or hook, also a `SHUTDOWN` hook of the automatic stop) finishes with its outcome; then the process ends at once, without any hook, Ok `Plan execution stopped`. With nothing running it ends at once, also during a process start that is not confirmed yet (`EXEC_PREPARING`) or postponed. During a dispatch that is not answered yet (`EXEC_STARTING`) it only sets `stop_requested` and waits: a confirmed run finishes as above, a refused dispatch is handled by `dispatch_refused()` and `after_execution()` then ends the process (`finish_stop()`; a missing embedded library ends it with the library message), and `start_timed_out()` ends it Alert `Sequence start not confirmed`. PHASE is `STOPPING` while the record finishes. A stopping failure of the hook that ran when STOP arrived ends Alert with that failure; a STOP during the `SHUTDOWN` of the automatic stop keeps that end's message. Urgent tasks do not interrupt the execution STOP lets finish.
- **ABORT** (`execute_abort()`, `abort_running()`): pending hooks are dropped; a running execution fails `retry pending: aborted by user` at once, a hook `<triggers>: aborted by user`; the stopping procedure runs; the ownership is released and the process ends Alert `Plan execution aborted`. No hook runs. An ABORT between executions fails nothing.
- **ABORT during a start** (`EXEC_STARTING`, the dispatch not answered yet): the wrapper may still refuse the run with `Another sequence is running`, a sequence of another client that the planner must not abort, and a refused run never ran. The ABORT is published Busy and waits for the answer: a refused dispatch is handled as always (`dispatch_refused()`, the record returns to `UNPLANNED` or fails by its result) without aborting anything, and `after_execution()` ends the process Alert `Plan execution aborted`, except after a refusal for a missing embedded library, which ends it with the library message (`finish_execute()` in `dispatch_refused()`, before `after_execution()`); a confirmed start is aborted as a running execution in `dispatch_answer()`; without an answer `start_timed_out()` fails the record `Sequence start not confirmed` and stops the late start with the abort's message. The wait is at most `START_TIMEOUT`.
- **ABORT_TASK** (`execute_cancel()`): an execution is eligible when the record of `EXECUTE_PLAN` is `RUNNING` and belongs to an ordinary or urgent task, also an adopted orphan. The record is cancelled (5.5), saved and published at once, so neither a restart nor a late outcome revises it, and the flag `cancelling` stays set until its sequence is stopped; meanwhile the task can't be deleted. What follows depends on the state:
  - running: the stopping procedure (9.8) with the cause `PLANNER_CAUSE_CANCEL`, then `after_execution()` makes the next decision and answers the request Ok with `The execution is cancelled, the plan execution continues`;
  - dispatch not answered yet: nothing is sent before the answer, for the reason given above for ABORT. A confirmed start is stopped in `dispatch_answer()`, a refused one goes on with `after_execution()` without aborting anything; a missing embedded library and a missing answer end the process as always;
  - being stopped for an urgent task or the unsafe hold, its sequence not ended yet: that procedure goes on with its cause, but the record is not returned to `UNPLANNED`. Once the outcome has returned the record, nothing runs and the request is refused;
  - during a STOP: `STOP` stays on, and `after_execution()` ends the process as stopped.

  A STOP or an ABORT during the cancellation keeps its own effect and answers the request at the end of the process, and so do a stop timeout, a lost Scripting Agent and an ownership loss; the record stays cancelled. The planner stays paused; the sequencer itself drops the pause of the aborted sequence. Refused with Alert and all items off, or Busy with `STOP` on during a STOP: `ABORT_TASK does not abort a hook`, and `No execution is running` for every other state (waiting, preparing, postponed, the wait for the track rate offset, a foreign sequence, an orphan that is not adopted, `RESCHEDULE_PLAN`, no process). A request that waits behind a planning run acts on what runs after it. `cancelling` is cleared by `after_execution()`, `finish_execute()` and the next start.
- ABORT escalates a STOP in progress; a STOP during an ABORT changes nothing; an Alert end requested while an Ok end is pending overrides it (`request_end()`).

### 9.8 Stopping a sequence (`stop_sequence()`, `stop_check()`, `agents_idle()`)

For user ABORT and ABORT_TASK, urgent and unsafe interruptions, aborted foreign sequences and late starts: set `AGENT_ABORT_PROCESS.ABORT` on the Scripting Agent; set it on the Guider Agent in use, because the sequencer deliberately leaves guiding active; wait at most `STOP_TIMEOUT` until `SEQUENCE_STATE` and `AGENT_START_PROCESS` of the Imager, Mount, Guider and solver agents in use are not Busy (PHASE `STOPPING_SEQUENCE`, REASON `stopping the running sequence`). On timeout the record fails `did not stop in time` (or keeps its ABORT or ABORT_TASK failure), `The sequence or the agents did not stop within STOP_TIMEOUT` is sent, `SHUTDOWN` is not run, and the process ends Alert `The running sequence did not stop in time`.

### 9.9 Loss of agents

- Scripting Agent lost (`scripting_lost()`): a running record fails `Scripting Agent lost`, the track rate offset is cleared (8.4), the process ends Alert.
- Mount Agent lost: the last valid site stays.
- Auxiliary Agent lost: safety information is missing.
- Imager, Guider, Solver lost: left out of the stop wait; their steps fail in the sequence.

### 9.10 State between executions

The planner itself sets nothing on the Imager Agent and resets nothing between executions except the track rate offset of the mount (8.4); quick settings that every task should start from belong in the task defaults (11.3). Bodies label their data (`set_object_name()`, `set_fits_header()`, `remove_fits_header()`, `set_subdirectory()`) and set up the state they need; shared settings such as the storage root (`set_directory()`) and the meridian flip belong in a `STARTUP` hook. While the planner owns the sequencer, `Sequencer.js` sends a warning for a `set_directory()` step that changes the storage root, because the images under the previous root drop out of `AGENT_IMAGER_DOWNLOAD_FILES`; the folder of a task or execution is chosen with `set_subdirectory()`, relative to the root.

### 9.11 Restart reconciliation (`reconcile()`, `try_reconcile()`, `orphan_outcome()`)

A stored `RUNNING` record is resolved when the Scripting Agent appears:

| `AGENT_PLANNER_DISPATCH` | `SEQUENCE_STATE` | Resolution |
| --- | --- | --- |
| `RUN` = the record, or this planner with `TOKEN` = the record and `RESULT` empty (`planner_dispatch_runs()`) | Busy | orphan: kept `RUNNING` and monitored (`... still runs after the restart and is monitored`); a later `EXECUTE_PLAN` adopts it; ownership kept until it ends |
| the same | not Busy | FAILED `interrupted by planner restart, outcome unknown`, retry rules |
| absent or another run | any | the same |

`TOKEN` alone counts for a marker that a planner before version 3.0.0.23 defined: the property has no `RUN` until the Scripting Agent restarts, and there an estimate during a run still hides the run from a restarted planner. The marker is as old as the last answer: when the run ended while the planner was down and another sequence was started by hand since, that sequence is taken for the run.

`RESCHEDULE_PLAN` and `EXECUTE_PLAN` (`reconcile_at_start()`) resolve the records at once by the same rows, also when they come before `config_load_finalizer()` has noticed the end of the restore; a record that cannot be resolved then, for example without a Scripting Agent, gets the last row. An adopted hook record takes its triggers back from its description (`planner_trigger_parse()`), or from the task when the description names none.

## 10. Urgent tasks (`_exec.c` `planner_urgent_*`, `urgent_candidate()`)

- An urgent task is a stored task with `@kind urgent`; it has records and persistence and is not deleted when it ends.
- **Eligible** (`planner_urgent_eligible()`) when enabled, O > 0, the retry delay and the `every` spacing since its previous start have passed, its duration is known (`planner_urgent_estimate_known()`: set, measured, estimated, or the default after an `unknown` or environment failure, never after a script error), and window and constraints hold on `[now, now + d]`.
- **Order**: priority, then criteria 1–5 of 7.6 (`planner_urgent_select()`). Whether the running work is aborted is decided by the first eligible task only.
- **Cost**: the selection runs on every decision and every `CHECK_INTERVAL` of a run, on the device queue. It decides eligibility cheapest first, with the result of `planner_urgent_eligible()` for every task: the checks without the sky, then the absolute window and the point check at `now` with one Sun and Moon state for all tasks (`runnable_at_now()`), then the run check of the tasks of the highest priority left on one grid shared by them (`runnable_on()`, each track on a view of the grid's first points, the points of its own grid), a lower priority only when no task of a higher one is runnable. A task waiting for its target or window costs one target sample instead of a grid of its run. Measured with `bench_planner_plan` (Apple M3 Pro, 128 enabled urgent tasks of 10 h): 2.2 s per selection before, 0.2 ms when every target is below the limit, 27 ms when every target is up but sets during the run and 44 ms with a ranking of two runnable tasks after. `urgent_selection_matches_full_checks` in `test_agent_planner_exec.c` compares the selection with `planner_urgent_eligible()` on seeded stores.
- **Forecast**: planning keeps the time of the predictable runs free (7.1) and the dispatch checks it again (9.2 step 10), so an ordinary execution that would be running at an urgent start does not begin. The comparison is exact, without a tolerance: a run may end at the second of the urgent start. A run that overruns its duration, an urgent task added or changed while an execution runs, and a start the forecast did not know are left to `@interrupt` below. The check runs once per dispatch, and every tick while a due record is held: 52 ms with 128 urgent tasks of 10 h before a run of 10 h (`bench_planner_plan`, Apple M3 Pro); without an urgent task that can run it computes nothing.
- **When**: only during `EXECUTE_PLAN`, not while paused, in the hold, or during the execution STOP lets finish.
- **`after_current`** lets the running execution or hook finish. **`abort_current`** stops a running ordinary execution with cause URGENT (it returns to `UNPLANNED`, no retry used) or a foreign sequence (`A sequence started by hand was aborted for urgent task <uuid>`). An urgent task never interrupts another urgent task or a hook.

## 11. Hooks

### 11.1 Declaration and records

A hook is a task with `@kind hook` and a `@trigger` list. Without `@trigger` it is inert (`no trigger`). All enabled hooks that declare a trigger run for its occurrence, ordered by `@priority` (higher first), then `@created`, then UUID (`planner_hook_select()`, `compare_hooks()`); a disabled one is skipped with `<TRIGGER> hook <uuid> is disabled`. Each run is a new record, directly `RUNNING`, whose description names its triggers; `SUCCEEDED` keeps them, `FAILED` is `<triggers>: <reason>`. Hooks have no retries; a dispatch refused because another sequence runs is retried at the next decision. A hook that declares two occurrences due one after the other runs once for both (`hook_served()`, `hook_serve()`). Hooks never interrupt a running execution.

### 11.2 Triggers (`evaluate_triggers()`, `begin_occurrence()`, `complete_occurrence()`, `hook_outcome()`)

| Trigger | Runs | If a hook fails |
| --- | --- | --- |
| `STARTUP` | at the start, before any work; after a postponed start once it is safe | `SHUTDOWN`, end Alert |
| `SHUTDOWN` | before the automatic stop, at the horizon end without `AUTO_RESCHEDULE`, after a stopping hook failure; never after STOP, ABORT, a stop timeout, or while a foreign sequence runs (`The SHUTDOWN hooks are not run: another sequence is running`) | end Alert |
| `NIGHT_START` | once per night with work, at its start or right after `STARTUP`; without work `No task can run tonight, the night start hook is skipped`, and later in the night if work appears. A recomputed night that overlaps the night of the occurrence (or of the skip) is that night (`night_start_done`, `night_done_end`, 7.2): a polar night and a night whose offsets change during it get one occurrence | `SHUTDOWN`, end Alert |
| `NIGHT_END` | when that night ends, once a `NIGHT_START` occurrence began in it, also when no enabled hook declares `NIGHT_START` or its hook was aborted by the hold (`night_end_due`, set in `begin_occurrence()`). The night has ended when the current night no longer overlaps it, so its end follows a changed `NIGHT_END_OFFSET`, an end moved before now ends it at once, and the scan end of a polar night is not its end; without a night (no site) it ends at its last computed end | reported |
| `IDLE` | once per idle period, `IDLE_DELAY` after the last start, night hook or process start; not while the next planned or forecast urgent start is within `IDLE_DELAY`, the latter forecast afresh (`idle_due()`), so also without an ordinary task and with a dirty plan; not in standby | reported |
| `RESUME` | before an ordinary or urgent dispatch in standby; ahead of the start by the summed explicit `@duration` of its hooks (`planner_hook_lead()`) | `SHUTDOWN`, end Alert |
| `UNSAFE` | once per unsafe hold, after the work was stopped | `SHUTDOWN`, end Alert |
| `SAFE` | when the hold ends during a night with work | `SHUTDOWN`, end Alert |

A failure of a stopping trigger (`planner_trigger_stops()`) skips the remaining hooks of the occurrence and ends the process Alert `The <triggers> hook <uuid> failed`, after `SHUTDOWN` unless a STOP is pending; a failing `SHUTDOWN` ends at once. A hook record adopted at the start (9.1, 9.11) has no occurrence but follows the same rule: with a STOP pending or for `SHUTDOWN` the process ends at once (`finish_stop()`, `after_execution()`); otherwise the failure is kept in `adopted_failure`, and once the sequencer is taken `execute_started()` queues `SHUTDOWN` through `request_end()` instead of `STARTUP`.

- **Standby** starts when an `IDLE` or `NIGHT_END` occurrence of a trigger that an enabled hook declares runs, and when the hold ends outside a night with work; it ends when a `NIGHT_START`, `RESUME` or `SAFE` occurrence succeeds or work starts.
- **Precedence**: `UNSAFE`, `NIGHT_END`, `SHUTDOWN`, `SAFE`, `STARTUP`, `NIGHT_START`, `RESUME`, `IDLE` (`planner_trigger_next()`); at most one pending occurrence per trigger; `UNSAFE` cancels pending `SAFE`, `STARTUP`, `NIGHT_START`, `RESUME` and `IDLE` (`PLANNER_TRIGGERS_UNSAFE_CANCELS`).
- **In the hold** only `UNSAFE` and `NIGHT_END` occurrences start, plus `SHUTDOWN` (`PLANNER_TRIGGERS_IN_HOLD`, `hold_spares()`). A hook aborted by the hold becomes `UNPLANNED` with `<triggers>: aborted: unsafe`, no failure; an aborted `STARTUP` runs again after the hold, an aborted `NIGHT_START` does not.

### 11.3 Task defaults (`planner_defaults_*`, `defaults_step()`)

A common equipment setup in front of every ordinary and urgent execution. It is a hook with the trigger `DEFAULTS`, so storage, edit, `@enabled`, `@priority`, the restore and `RESET`, which keeps the tasks, are those of every hook. `DEFAULTS` is not an event: it is never pending and has no precedence, it is not in the triggers of an adopted hook, and a hook that declares it together with events runs as a whole, without the defaults, for the events only.

- **Selection** (`planner_defaults_select()`): the first enabled hook with `DEFAULTS` in the order of 11.1. The others get the `@reason` `defaults not used: task <uuid> provides them` (`planner_defaults_reasons()`, at every publication of the tasks). They are not concatenated, because `prepend_defaults()` merges once.
- **Validation**: the estimate channel (7.9) with a wrapper that captures the sequence in `start()` and reports `check_defaults()`; `SUPPORTED` says whether the library has `prepend_defaults()`. `ESTIMATE_KNOWN` is valid, `ESTIMATE_SCRIPT_ERROR` invalid with the reason in `estimate_message`, `ESTIMATE_FAILED` not validated. It is requested at ADD, at an edit of the body and after the restore, and again when another Scripting Agent is related (`planner_defaults_forget()`).
- **Run**: `planner_script_run()` gets the text of the setup. The wrapper builds and checks it once more. When it is invalid, the run goes on without it and `WARNING` starts with the line `Defaults: invalid: <reason>`; an error of the body follows on the next line. Otherwise it replaces `Sequence.prototype.start` by one that calls `prepend_defaults()` first, evaluates the body and restores `start`. `planner_task` is that of the run. The run has one sequence, one dispatch marker and one record, so `RUN`, ABORT_TASK and the reconciliation after a restart (9.11) also hold while the default steps run.
- **Verdict of a run** (`planner_defaults_verdict()`, `planner_defaults_refute()`): `dispatch_answer()` reports the run without defaults and keeps the verdict like that of a validation: `ESTIMATE_SCRIPT_ERROR` with the reason, `@last_event`, the message and the refusal of the next `EXECUTE_PLAN`. It is read whatever `RESULT` is. It applies only to the setup and body hash that were sent, so a setup edited or deleted in the meantime is not marked, and only without a finished validation: a setup that was validated and is unusable for one run, because it reads `planner_task`, stays valid. The execution uses no retry for it. The validation is not repeated before the first run, that would delay it by up to 10 s for the same result.
- **Waiting** (`defaults_step()`): an execution that gets the defaults waits for a validation that is due or in flight, REASON `validating the task defaults`, at most 10 s per estimate. Hooks and `@defaults no` do not wait.

| Setup | `EXECUTE_PLAN` | A run during the process |
| --- | --- | --- |
| none, or all disabled | starts | without defaults, unchanged script |
| valid | starts | with the defaults |
| invalid | refused with Alert, `The task defaults <uuid> are invalid: <reason>` | without the defaults, `Execution <uuid> of task <uuid> runs without the task defaults, they are invalid: <reason>` |
| not validated, no answer | starts | the wrapper checks: valid ones are applied, invalid ones are left out with the same message as above, and the setup becomes invalid |
| not supported by the library | starts | without the defaults, with a warning |

As in the Scheduler Agent, an edit during the night does not stop the observatory, and a start with a setup that is known to be wrong does not begin. A default step that fails fails the execution with `Defaults: <message>` and the rules of 5.5; a property or item the equipment does not have is skipped by `Sequencer.js` with a message.

`@defaults` is not plan-affecting: no duration counts the defaults.

The form of `indigo_server/resource/planner.html` sets the trigger with a switch of its own, apart from the events, and `@defaults` with a switch that writes only `no`; triggers it does not know are kept behind the known ones (`test_planner_page.js`).

## 12. Safety (`safety_update()`, `enter_hold()`, `leave_hold()`, `planner_safety_*`)

- **Source**: `AGENT_AUX_SAFETY.SAFE` of the related Auxiliary Agent. States: `NOT_MONITORED` (no agent; safe), `SAFE`, `UNSAFE`, `MISSING` (no property, Idle or Busy light, or the property in Alert). `MISSING` is unsafe unless `MISSING_SAFETY_IS_SAFE`, and counts as an unsafe report only after the light was Ok or Alert once since attach (`planner_safety_report()`).
- **Hold**: every unsafe report during `EXECUTE_PLAN` starts or prolongs it at once (`Unsafe conditions, the unsafe hold starts`): a running ordinary or urgent execution is stopped with cause UNSAFE; a running hook other than `SHUTDOWN`, `NIGHT_END` and `UNSAFE` is stopped (`PLANNER_TRIGGERS_SPARED`); a foreign sequence running at that moment is aborted (`A sequence started by hand was aborted by unsafe conditions`), one started during the hold is left alone; `UNSAFE` runs once.
- **End**: at the first decision after the conditions have been safe for `SAFE_DELAY` (`planner_hold_remaining()`, REASON `unsafe hold ends in <n> min`): the plan becomes dirty, since the hold changed the timeline whether or not it interrupted work (7.12), and with `AUTO_RESCHEDULE` planning runs first (`hold_end_plans_again` in `test_agent_planner_safety.c`); then `STARTUP` when it has not run, `SAFE` during a night with work, otherwise standby; that plan is still made in standby when the hold began in it, but the `RESUME` time leaves no execution without a record (7.1), so it hides no work (`hold_in_standby_keeps_a_closing_window`) (`The conditions are safe, the unsafe hold ends`).
- **After a restart** the attach time counts as the last unsafe report while safety is monitored. `STATUS.LAST_UNSAFE` publishes when a report last began or ended, empty before the first.
- Outside `EXECUTE_PLAN` safety is only published.

## 13. Persistence

### 13.1 Save (`save_config()`)

The model is saved in the device's standard `.config` with `indigo_save_property()`; the planner has no files of its own. Order: `AGENT_PROCESS_FEATURES`, `AGENT_PLANNER_SETTINGS`, `AGENT_PLANNER_OPERATION_DURATIONS`, then each task as a temporary copy of `AGENT_PLANNER_ADD_TASK` whose `TASK` holds the store form, in `@created` order, then the verbatim texts of stored tasks that were refused at the last load (`keep_refused()`). A task whose store form is longer than `PLANNER_STORED_TASK_LIMIT`, 1 KiB below the 512 KiB the XML parser reads of a value (`indigo_libs/indigo_xml.c`, `BUFFER_SIZE`), is left out, because the restore would cut it: nothing is written for it, so the rest of the file stays restorable, and the task is missing after a restart. The first save that leaves it out sends `Task <uuid> is not saved: its stored form of <n> bytes exceeds the configuration limit of 523264 bytes, it will be missing after a restart` and logs an error; the report repeats only after the task fitted again (`not_saved`, `oversized_task_is_not_saved_and_reported` in `test_agent_planner_config.c`). `AGENT_PLANNER_TASKS` is never saved. The file is rewritten synchronously after every mutation and record transition; `RUNNING` is written before the dispatch. Nothing is saved while `CONFIG` is Busy, and after a restore that ended Alert automatic saving is suspended (`The planner configuration was not restored completely, automatic saving is suspended until CONFIG.SAVE`) until an explicit `CONFIG.SAVE`.

### 13.2 Load

The bus sends `CONFIG.LOAD` right after attach; the base handler replays the file through the client `CONFIG_READER` on a background handler, waiting up to 5 s for each answer and 120 s in total. The planner does not call `indigo_load_properties()` itself.

- **Replay test** (`planner_is_replay()`): the client is not NULL, not remote, named `CONFIG_READER`, and the planner's `CONFIG` is Busy. A network client can choose its name but is marked remote by the server adapters.
- A replayed ADD is parsed in store mode and answered Ok, or Alert for a refused entry (`Stored task <uuid> was not restored: <error>` or `A stored task was not restored: <error>`); the refused text is kept and saved again.
- A replayed text longer than `PLANNER_STORED_TASK_LIMIT` was cut by the parser (a file written by an earlier version or by hand): it is refused with `the stored text reaches the configuration limit of 524288 bytes and was cut` instead of the error of the cut text, and it is not kept, since it is not the stored text. The other entries are restored. As for any refused entry the restore ends Alert and automatic saving is suspended, so the file keeps the whole entry until an explicit `CONFIG.SAVE`, which writes the restored tasks without it (`cut_stored_task_is_reported_at_the_restore`).
- When `CONFIG` leaves Busy (`config_load_finalizer()`), the derived state is recomputed, the plan is dirty, missing estimates are requested, reconciliation runs when the Scripting Agent appears, and stale ownership may be released.

### 13.3 CONFIG and PROFILE

`CONFIG.SAVE` writes the automatic content and resumes suspended saving. `CONFIG.LOAD` is refused while a process runs or a task is running (`The planner configuration can't be loaded while a process or a task is running`); otherwise all tasks are deleted and the base restore replays the file. `CONFIG.REMOVE` removes the file and keeps the tasks in memory. The selected profile chooses the file; a `PROFILE` change during a restore is refused (`Configuration restore is in progress`).

### 13.4 What restarts

The process state is not persisted: after a restart the agent is `IDLE`, `EXECUTE_PLAN` must be started again, `PLANNED` records stay, standby is not kept, the plan is dirty, the last unsafe report is the attach time.

## 14. Tests

The [Planner Agent Lean proofs](../proofs/PROOFS.md) cover discrete planning, time, record and executor models. The guide maps each theorem to its C functions, lists assumptions and explains how to replay the suite.

| Suite | Scope |
| --- | --- |
| `indigo_test/unit/test_agent_planner_task.c` | parser, serializer, store form, edit merge, counts and state, retries, cancelled executions, expiry, `@motion`, the forms of `@orbit`, `@position` lines |
| `indigo_test/unit/test_agent_planner_sky.c` | ephemeris against independent reference values (Sun of date, Moon of Meeus ch. 47, a target precessed to the grid date), nights at southern sites and across the date line, reference times around 00:00 UTC, offsets that remove the night, horizon, constraints, short nightly gaps and one-second openings, reachability, positions and rates of moving targets against JPL Horizons values, an orbit through the Moon and altitude limits |
| `indigo_test/unit/test_agent_planner_plan.c` | candidates, COMPACT, short windows and hour-angle gaps, ordering, reasons, the forecast of urgent runs under both strategies, orbits reachable only late or flipping by their own motion, positions of the records |
| `indigo_test/unit/test_agent_planner_altitude.c` | ALTITUDE, flip rule, stability, budget, forecast urgent runs left free |
| `indigo_test/unit/test_agent_planner_exec.c` | wrapper scripts, estimates, outcomes, paused time in the run length, urgent selection, the next urgent start and the tasks it holds, hooks, selection, validation and wrapper of the task defaults, safety helpers |
| `indigo_test/integration/test_agent_planner_config.c` | properties, ADD/edit/delete, persistence and replay, CONFIG and PROFILE, `RESET` |
| `indigo_test/integration/test_agent_planner_reschedule.c` | `RESCHEDULE_PLAN` on the bus, `RESET` refused while it runs, `MERIDIAN_FLIP` changed or deleted |
| `indigo_test/integration/test_agent_planner_scripting.c` | the real Scripting Agent: embedded library, ownership, dispatch, outcome, abort, pause, reconciliation, also after an estimate during a run, edits of a running task, the track rate offset cleared around runs with a stand-in Mount Agent (slow, refusing, disappearing, interrupted while Busy, a pause, a STOP and a foreign sequence during the wait), library reloads by a client, the Scripting Agent restarted after its loss; a stand-in Scripting Agent: ABORT while a dispatch is unanswered (confirmed, refused, never answered), the position and the rates of an orbit in the script and the record at a repeat, a retry, an urgent start and a restart, ABORT_TASK (both strategies, the next execution and the restart, without `AUTO_RESCHEDULE`, paused, an unanswered dispatch, before, after and together with STOP and ABORT, a stop timeout, a lost agent, an interruption in progress, an adopted execution, the track rate offset, refusals), paused time left out of the measured duration, `AGENT_PLANNER_TASK_PROGRESS`, related-agent roles, instances and namespaces of a remote `Scripting Agent @ host`, the stop wait for a remote solver, a dispatch that waits for the validation of the task defaults |
| `indigo_test/integration/test_agent_planner_hooks.c` | urgent tasks, their predictable starts kept free (both strategies, a delayed dispatch with and without `AUTO_RESCHEDULE`, a missed urgent start, `IDLE`), an urgent execution cancelled by ABORT_TASK, hooks left alone by it, hooks and their failures, standby, STOP |
| `indigo_test/integration/test_agent_planner_defaults.c` | task defaults with the gain of a stand-in Imager Agent: consecutive tasks with different settings, `@defaults no`, a disabled setup, repeats, a retry, urgent tasks, event hooks, estimates, invalid defaults at the start and during the process, several setups, a failing default step, a library without support, a restart with `RESET`, a restart and an ABORT_TASK while the default steps run |
| `indigo_test/integration/test_agent_planner_safety.c` | unsafe hold with a stand-in Auxiliary Agent publishing `AGENT_AUX_SAFETY`, an urgent execution interrupted by the hold, a failing `SAFE` hook |
| `indigo_test/integration/run_planner_simulators.py` | opt-in (`make -C indigo_test test-planner-simulators`): a private `indigo_server` with the real Scripting, Imager, Mount, Guider and Auxiliary agents and the CCD, mount and aux simulators; the embedded library loaded by the planner, guider calibration and a guided capture with the pointing in the frames, an `abort_current` urgent task interrupting a guided capture that then runs again, and the unsafe hold driven by the wind of the weather station with `UNSAFE` and `SAFE` hooks |
| `indigo_test/integration/run_planner_two_servers.py` | opt-in (`make -C indigo_test test-planner-two-servers`): the planner on one server, the Scripting, Imager and Mount agents and the CCD simulator on a second one reached through a relay as `<agent> @ localhost:<relay>`; a queue of captures, and the link cut during an execution (`Scripting Agent lost`, the process ends Alert, the retry runs after the reconnection once the cut-off sequence, which goes on in the second server, has ended); both servers exit cleanly |
| `indigo_test/benchmark/bench_planner_plan.c` | measurement only (`make -C indigo_test benchmark`): the urgent selection and the next urgent start with 128 long urgent tasks, and the worst case of planning, 128 tasks with `@executions 1000 every 1` on a 24 h polar horizon under COMPACT and ALTITUDE, with the ABORT latency, also with every second task urgent and with a `RESUME` time that needs the second plan (7.1) and with 128 orbits instead of fixed targets |

The shared integration helpers are in `indigo_test/integration/planner_test_common.h`. The opt-in scripts reuse the client, relay and server helpers of the Scheduler Agent's scripts. The recorded run is made with `python3 tools/run_driver_test.py agent_planner`; it includes the two opt-in scripts, which need `indigo_server` and the dynamic drivers they load.

**Time limits of the unit tests.** `plan_128_tasks_well_under_a_second` and `worst_case_polar_horizon` in `test_agent_planner_plan.c` do not compare the planning time with a fixed number of seconds, which fails on a slow CI host such as a Raspberry Pi. They measure the machine first: the shortest of three builds of a 24 h sky grid with a track of every task, the fixed ephemeris work of the same run. The run must stay within 4 times that reference (10 times in the worst case), and its deterministic work is bounded as well (COMPACT evaluations, and in the worst case at least one ABORT check per placed run, with fewer than 100 evaluations between two checks). On an Apple M3 Pro the 128-task run takes 78 ms, 1.3 times its 59 ms reference; the worst case places 1440 of 128,000 requested executions in 150 ms under COMPACT and 160 ms under ALTITUDE at the full budget (1524 evaluated starts; the night is full, so the search has nothing to exchange), and an ABORT returns within 0.02 ms. `abort_interrupts_the_search` in `test_agent_planner_altitude.c` holds its ABORT latency in the same way: the run stops at the first check that asks for it, and returns within a quarter of the same reference (0.03 ms against 59 ms on the M3 Pro) instead of a fixed 50 ms.

## 15. Limitations

- An offset of a run that is not cleared after the end of the process, for example because the mount refused it, the planner was unloaded, another sequence started at once or the next run already uses another Mount Agent, stays until the planner clears it before its next run with that mount. The same holds for an orphan whose Scripting Agent is unrelated or lost, or whose end was not observed.
- After an ownership loss the offset of the interrupted run is left to the new owner of the sequencer.
- The planner relies on the state the mount publishes. With a mount driver on another INDIGO server than the Mount Agent, a change that was sent just before an abort and is not yet shown as Busy is seen only once the mount publishes it.
- The wrapper depends on the documented internal `indigo_sequencer.sequence` and on `Sequence.prototype.estimate()`; both are pinned by integration tests.
- Estimates run user code up to `start()`; a body that acts before `start()` has side effects at ADD and edit. This is documented, not enforced.
- No duration estimate and no reservation counts the time of the task defaults, only a measured run length contains it; an execution planned to end right at a predictable urgent start, or at the end of its window, can overrun it by that time. The defaults hold quick settings only, so this is a few seconds; a longer time belongs in `@duration`.
- `check_defaults()` of `Sequencer.js` refuses the object name, the folders, the filter, the cooler and the agent selections, some of them for reasons of the Scheduler Agent, which sets them for every run. The planner does not set them, so these still carry over between its executions and belong in the bodies.
- The checks in §7.4 resolve integer seconds on the interpolated track. A crossing between consecutive seconds can go undetected. The Moon altitude is geocentric, without parallax (about 0.2° at the horizon, about 1° in separation).
- ALTITUDE is a deterministic local search with a budget, not an optimum; tasks without `@target` or `@orbit` (quality 0) are placed by COMPACT only and never inserted by the search.
- The forecast of urgent runs is as good as their durations and the `CHECK_INTERVAL`: it assumes that every run succeeds and lasts its effective duration, and it does not add the `RESUME` hooks an urgent dispatch in standby runs first, only those before an ordinary execution. The `RESUME` lead is the sum of the explicit `@duration`s; hooks that take longer delay the start, which the dispatch checks again. In standby the plan compares each execution before the first urgent start with it on its own, as if it were the first after the `RESUME` hooks, so of several short ones planned in a row the last ones may not fit any more when the hooks take their whole time; the dispatch holds those, and they are planned again. An urgent start beyond the horizon of the plan is only seen by the check at dispatch.
- **Moving targets.** Orbits are two-body orbits: compared with JPL Horizons they are within 2″ at the epoch for objects farther than about 0.07 AU, within 17″ 60 days from it for Eros and Phaethon, within about 2′ for 1994 PC1 (0.013 AU), and useless around a grazing approach. The rates given to the script are those of the start and stay constant during the run. The User Guide has the table of the resulting drift; the remedy is several short executions. Whether a mount applies the offset exactly as sent was not measured.
- Related-agent selection is not persisted. `RESCHEDULE_PLAN` needs a site even for tasks without `@target`.
- A task is saved as one replayed ADD, whose text the restore reads into the XML parser's value buffer of 512 KiB (`BUFFER_SIZE`, `indigo_libs/indigo_xml.c`), which cuts a longer value. A task whose store form exceeds `PLANNER_STORED_TASK_LIMIT` (512 KiB less 1 KiB) is therefore not saved and is missing after a restart (13.1, 13.2). A record takes about 280 bytes in the store form, 351 with its `@position` line, plus its description of up to 511 bytes, so about 610 records with descriptions of the longest length fit; `@executions 1000` with `@retry 100` could produce 1100, which the owner considers unrealistic, so the limit is reported, not lifted.
- Persistence through the standard `.config` has no protection against an interrupted write; every save rewrites the whole file; a restore slower than 120 s, or an entry that misses its 5 s acknowledgement, leaves the restore incomplete and suspends saving until `CONFIG.SAVE`.
- The replay test trusts in-process code that names itself `CONFIG_READER`.
- Two copies of `Sequencer.js` can differ: the embedded one and one a client loads. Each reload by the planner replaces the client's idle definitions and enumerates the sequencer's properties again.
- `indigo_prop_tool set_script` loads a file only into `SCRIPT` and `TASK` items, so it can't edit a task item of `AGENT_PLANNER_TASKS`.
- Not covered compared with other schedulers: goals counted in accepted frames, measured sky-condition constraints, a horizon profile, per-filter constraints, mosaics, slew and filter-change costs, a per-run time limit.
- Windows and Linux builds were not verified when the agent was added; all recorded runs were on macOS.

## 16. Differences from the original design

The original design is kept in the archive of ticket 94dee890. The implementation differs from it as follows.

**Owner decisions after the design:**

- `AGENT_START_PROCESS.RESCHEDULE` is named `RESCHEDULE_PLAN`.
- `AGENT_PLANNER_STATUS` has no `EXECUTION`, `NEXT`, `SITE`, `SAFETY` and `BINDING` items. The running and the next execution are the `RUNNING` and earliest `PLANNED` records in `AGENT_PLANNER_TASKS` (and REASON `<uuid> starts at HH:MM UTC, as planned`), the site is the Mount Agent's `GEOGRAPHIC_COORDINATES`, the binding is `FILTER_RELATED_AGENT_LIST`, and safety is the Auxiliary Agent's `AGENT_AUX_SAFETY`, reflected in `PHASE`, `REASON` and `LAST_UNSAFE`.
- STOP runs no hook, not even `SHUTDOWN`.
- Hooks accept `@priority` and run by it within an occurrence; a hook's `@priority` edit keeps the plan.

**Accepted during implementation** (recorded in the archived `design-deviations.md`): the Mount Agent of the site must also be on the Scripting Agent's host; the prepare token carries a counter; stale release waits for the end of the restore; `planner_task` is a global restored after an estimate; `run` of an estimate is the number of records plus 1; a body without `start()` is a script error in estimation; the outcome waits for a Busy `SEQUENCE_STATE`; trailing white space of the body is dropped; numbers have at most 6 decimals; edit errors name the task; a SUCCEEDED hook record names its triggers; extra STATUS.REASON texts and messages for requests that change nothing; start checks refuse the request instead of ending a started process; the horizon between a night end and sunrise reaches the following night; geocentric Moon; kept ALTITUDE times stay with their records; hooks get no estimate; reasons round the run end to the grid; a new night is the horizon end; an adopted orphan is awaited before prepare; a late dispatch may delay the next record; the FAILED outcome of a user ABORT is not revised by a late Ok; an Alert end overrides a pending Ok end; urgent eligibility includes the spacing and only the first eligible urgent task decides an abort; standby changes only for declared triggers; `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks are never paused; adopted hooks take their triggers from their description; a hook aborted by the hold is `UNPLANNED` without a return count; a refused hook dispatch is retried; the hold end plans a dirty plan first; the safety tests use a stand-in Auxiliary Agent.

**Found when this document was written** (code compared with the design and the deviations list):

| Design | Code |
| --- | --- |
| 3.1: header plus body at most 16 KiB | the task text as the planner writes it is counted: the written editable header lines with their line feeds, the empty line and the body; the read-only lines and records are not |
| 3.2: `@name` at most 127 characters | 127 bytes; the message still says characters |
| 3.4: descriptions cut to 512 bytes | 511 bytes, at a UTF-8 character boundary |
| 3.5: `@record` fields | adds `returned=`; `@record` lines follow all `@execution` lines; environment failures are not stored in `@estimate` |
| 3.7: missing keys return to defaults | so an edit must repeat `@kind` of an urgent task or a hook |
| 4.4: a hook shows the state of its last occurrence | the last `SUCCEEDED` or `FAILED` one; an `aborted: unsafe` record is skipped |
| 6.1, deviation 6.6: a hook's duration defaults to 60 min | only an explicit `@duration` reserves night time and gives the `RESUME` lead |
| 6.3: `indigocat_moon_equatorial_coords()` | the coarse series `indigocat_moon_equatorial_coords_coarse()`, within about 3.5″ |
| 6.5: COMPACT is used when ALTITUDE does not beat its J | on the stability path a kept plan that holds every COMPACT placement is used without comparing J, also when its J is below COMPACT's: the stability rule of 6.5 (no drift while waiting) takes precedence over the fallback (7.8) |
| 6.8: reasons `site coordinates unknown`, `estimating duration` | not produced: planning without a site fails as a whole, and estimating is a STATUS.REASON only |
| 6.9: hooks of NIGHT_START, NIGHT_END, RESUME dirty the plan through `@trigger` and `@duration` | every edit of any hook except `@priority`, every delete and every settings change dirty it |
| 6.9: the end of a hook and a run ending 10 s or more off its planned end dirty the plan | only `STARTUP`, `NIGHT_START` and `SHUTDOWN` occurrences dirty it; a run end within `SLIP_TOLERANCE` is progress, planned with the plan kept and the following runs shifted (owner decision of 2026-11-30, ticket 9e698670, 7.12) |
| 7.1 step 6: reachability applied at start | applied by the next planning run; stale records at start send no missed-window message |
| 7.7: STOP after an ABORT ended the process is answered Ok | refused Alert `No process is running`; ABORT without a process is answered Ok without a message |
| 9.2: NIGHT_END only if NIGHT_START ran | intended rule (owner decision of 2026-11-29): NIGHT_END runs once a NIGHT_START occurrence began in that night, also when no enabled hook declares NIGHT_START or the NIGHT_START hook was aborted by the hold |
| 9.2: SHUTDOWN not run with a message when the embedded library is missing | the SHUTDOWN dispatch is refused and the process ends Alert with the library message |
