# Design: project time accounting with semester quotas (Scheduler Agent)

Ticket a92858f4-144c-40f4-8393-1a43c9fe812d. Scope: `indigo_drivers/agent_scheduler`, its documents, `indigo_libs/indigo/indigo_names.h`, `indigo_docs/PROPERTIES.md`, `indigo_docs/INDIGO_SCHEDULER_GUIDE.md`, project files and tests. The behaviour and the property set were agreed with the owner on 2026-12-29 (ticket description). This document turns them into an implementation that was checked against the current code. Line numbers refer to the tree at `7a24aeb3d`.

Section 10 lists the points where the agreed design and the code disagree, together with the owner's open questions.

## 1. Behaviour and properties

### 1.1 Behaviour (agreed, restated as contracts)

- **Off by default.** While `AGENT_SCHEDULER_ACCOUNTING` is `DISABLED`, the scheduler behaves exactly as it does today: the same selection and plans, the same headers of the task list and the history, the same history log header, and the same saved configuration when no project and no semester are configured (section 3.4).
- **Project of a task.** It comes from the existing `@project` key (`scheduler_header.project`, `indigo_agent_scheduler_header.c:597`). Both sides are trimmed and compared ASCII case-insensitively, as `scheduler_task_matches()` does (`strcasecmp`). There is no new key, and the task text is never changed.
- **Start rule (accounting on).** A non-hook task, urgent tasks included, may start only if all of these hold:
  1. it has `@project`;
  2. the project is known;
  3. the project's `REMAINING = QUOTA - USED` is greater than 0;
  4. `START` is set and not after now, and `END` is empty or not passed;
  5. `now + task_duration()` is not later than `END`. A run that ends exactly at `END` is allowed, like the urgent rule `indigo_scheduler_run_interrupted()`.

  The duration does not have to fit into `REMAINING`. Example: 2h left and a 3h task, the task runs and REMAINING becomes -1h00.
- **Blocked tasks are deferred, not failed.** The state machine keeps them QUEUED. A WAITING task found deferred becomes QUEUED through the existing `SELECT` transition (WAITING to QUEUED, already listed), so no new transition row is needed. The absolute `@window` expiry still applies (`scheduler_task_tick()` is unchanged). Deferred tasks count as finished for the automatic stop.
- **Charging.** Only `SUCCEEDED` task runs (ordinary and urgent) are charged. The charge is the measured run time from start to end without pauses, the value `finish_task()` already computes, and it goes to the project recorded at the run start. FAILED, PREEMPTED, UNSAFE and ABORTED runs are free. A run is charged when accounting is on at its end and its project is still known. Hooks are never gated and never charged. The task defaults task is never gated and is never a charged run of its own; the defaults steps that run at the start of a task's sequence are part of the measured run and are charged with it (decided, Q3).
- **Quota only gates starts.** A running task is never stopped for quota, for a semester end or for a change of accounting.

### 1.2 New properties (device "Scheduler Agent", group `SCHEDULER_GROUP`)

| Property | Type, perm | Items | Default | Saved |
|---|---|---|---|---|
| `AGENT_SCHEDULER_ACCOUNTING` | switch, RW, one of many | `ENABLED`, `DISABLED` | `DISABLED` | only while `ENABLED` (3.4) |
| `AGENT_SCHEDULER_SEMESTER` | text, RW | `NAME`, `START`, `END` | all empty | only when an item is not empty |
| `AGENT_SCHEDULER_SEMESTER_COMMAND` | switch, RW, at most one | `RESET` (hint `warn_on_set:"Start a new semester? The used time of every project is set to 0";`) | off | no |
| `AGENT_SCHEDULER_PROJECT` | text, RW | `PROJECT`, `QUOTA`, `ADJUST`, `NOTE`, `USED` (label "Used (configuration only)") | all empty | one temporary copy per project |
| `AGENT_SCHEDULER_DELETE_PROJECT` | text, RW | `PROJECT` | empty | no |
| `AGENT_SCHEDULER_PROJECTS` | text, RO | `HEADER`, then one item per project | `HEADER` only | no (read-only) |

Every request follows the existing pattern in `command_handler()`: Busy acknowledgement, then Ok or Alert. The command items (`PROJECT` and `DELETE_PROJECT`) are emptied after each request, as `DELETE_TASK.NAME` is.

**`AGENT_SCHEDULER_ACCOUNTING`.**
- A change takes effect at the next decision and sets `due.dirty`, `plan_dirty` and `plan_changed`.
- It switches the extra columns of the task list and the history (section 3.3) and calls `schedule_save()` unless it comes from the configuration reader.
- Message: `Accounting enabled` or `Accounting disabled`.

**`AGENT_SCHEDULER_SEMESTER`.**
- `NAME`: 0 to 40 bytes, without `|` or control characters. It must not be empty while `START` is set (Alert `Semester rejected: a semester with a start needs a name`).
- `START` and `END`: empty, or exactly `YYYY-MM-DDTHH:MM:SSZ` as parsed by `scheduler_iso_to_time()`. Any other text, or `END <= START` when both are set, is refused with Alert (`Semester rejected: ...`) and the previous values are kept.
- An empty `END` means an open semester.
- A change sets `plan_changed` and saves.
- Message: `Semester '<name>' <start> to <end|open>`.

**`AGENT_SCHEDULER_SEMESTER_COMMAND.RESET`.**
- Refused with Alert `Semester reset refused: task '<name>' is running` while `phase != RUN_IDLE && kind == RUN_TASK`, so also while a task run is STOPPING. A running hook does not block it.
- Otherwise:
  - `USED` of every project becomes 0 and the quotas are kept;
  - `START` becomes now when it is empty or not after now; a `START` in the future is kept;
  - refused with Alert `Semester reset refused: the semester ended at <ISO>, set a new END or clear it` while `END` is set and not after now (decided, Q2); a new `END` or an empty `END` must be set first;
  - a `semester` event is written (3.2) and the configuration is saved;
  - `due.dirty`, `plan_dirty` and `plan_changed` are set.
- Message: `Semester '<name>' started, the used time of <n> projects was cleared`.

**`AGENT_SCHEDULER_PROJECT`.**
- **`PROJECT`.** Required. It is trimmed and must be 1 to 56 FITS characters, with a quote counting as two as in `parse_fits_text()`, so that every name can also be a `@project`. `|` and control characters are refused. A matching existing project is changed, case-insensitively, and keeps its stored spelling. Otherwise a project is added. More than 256 projects are refused: `Project rejected: at most 256 projects`.
- **`QUOTA`.** Hours as a decimal number (`indigo_atod`, locale independent), 0 to 100000. Empty keeps the current quota. A new project with an empty `QUOTA` is refused (`Project 'X' rejected: a new project needs a QUOTA`).
- **`ADJUST`.** Hours added to USED, -100000 to 100000. Negative is a refund, empty means none. `NOTE` must not be empty when `ADJUST` is set (decided: the audit needs the reason). An adjustment that would make USED negative is refused (decided).
- **`NOTE`.** Free text of at most 511 bytes. Tabs and line breaks become spaces when it is written to the event row.
- **`USED`.** Hours. It is honoured only from the configuration reader (`command->config_reader`), exactly like `ADD_TASK.STATUS`. From any other client it is ignored and emptied.
- **Values.** Times are stored as whole seconds (`long long`, `llround(hours * 3600)`).
- **Messages.**
  - Change: `Project 'X' quota 20h00, used 3h15` (agreed).
  - Change with ADJUST: `Project 'X' adjusted by +1h30 (<note>), used 4h45 of 20h00`, and one `adjust` event (3.2).
  - Restore by the configuration reader: no message, as `add_task()` does.
- A change saves the configuration and sets `plan_changed`.

**`AGENT_SCHEDULER_DELETE_PROJECT`.**
- `PROJECT` names a project (trimmed, case-insensitive). An unknown name gives Alert `Project 'X' not found`.
- The tasks of a deleted project show `unknown project`. A run of the project that is still going on is not charged at its end; a warning names the run and the project.
- Saves and sets `plan_changed`.

**`AGENT_SCHEDULER_PROJECTS`.**
- `HEADER` is `PROJECT | QUOTA | USED | PLANNED | REMAINING | TASKS | STATE`. There is one item per project, sorted by name case-insensitively. The items are named `AGENT_SCHEDULER_PROJECTS_ITEM_NAME` `"%d"` (positions from 1) and labelled with the project name.
- Example row: `M31 survey | 20h00 | 3h15 | 2h00 | 16h45 | 4 | active`.
- `PLANNED` is the sum of `end - start` of the project's task runs in the latest plan, the running run included.
- `TASKS` is the number of non-hook tasks in the list whose `@project` matches, in any state.
- `STATE` is `active` while `REMAINING > 0`, otherwise `exhausted`.
- The property is defined again only when the set of projects changes (add or delete). A change of values is an update, as for `AGENT_SCHEDULER_TASKS`.
- Its state is always Ok: an exhausted project is a normal outcome, like a DONE task, not a fault (decided by the owner, R5). Only a refused change sets the refused command property (`PROJECT`, `DELETE_PROJECT`, `SEMESTER`, `SEMESTER_COMMAND`) to Alert through `reject()`, as for the other commands.

**XhMM format.** `scheduler_hours_text()`:
- `<h>h<MM>`, with the hours unbounded and the minutes rounded half away from zero, for example `-1h00`. The adjustment of an event carries a sign, `+1h30`.
- `STATE` tells exhausted from active where a REMAINING below 30 s rounds to `0h00`.

### 1.3 Changes to existing properties

**`AGENT_SCHEDULER_TASKS`.**
- While accounting is on, a `PROJECT` column stands before `REASON`: `ID | NAME | STATE | FLAGS | PRIORITY | RUNS | RETRIES | DURATION | NEXT | LAST | TARGET_TYPE | PROJECT | REASON`. It holds the `@project` text, and `-` for none and for hooks, as `TARGET_TYPE` does.
- While off, the header stays `SCHEDULER_TASKS_HEADER`. The reason is in 3.3.
- **Status.** `scheduler_task_status()` shows `DEFERRED` for a deferred task. Order: `DISABLED`, `ERROR`, `UNREACHABLE`, `HOOK`, `DEFERRED`, `PLANNED`, `UNPLANNED`, `QUEUED`.
- **Flags.** `no project`, `unknown project`, `quota exhausted`, `no semester` and `semester ended`. A deferred task never has `unplanned`, because the plan input marks it not selectable (4.1).
- **Reasons** (REASON column; precedence after `unreachable`, before `unplanned`):

  | Block | Flag | Reason |
  |---|---|---|
  | no `@project` | `no project` | `no @project, accounting is on` |
  | unknown | `unknown project` | `project 'X' is not known` |
  | exhausted | `quota exhausted` | `project 'X' quota exhausted (-1h00)` (REMAINING) |
  | `START` empty | `no semester` (decided, Q4) | `no semester start set` |
  | `START` in the future | `no semester` (decided, Q4) | `semester starts at <ISO>` |
  | `END` passed | `semester ended` | `semester ended at <ISO>` |
  | the run does not end before `END` | `semester ended` | `semester ends at <ISO>, before the run can finish` |

- The flags buffer `flags[64]` in `scheduler_task_row()` grows to 96. A deferred flag is shown only for a task that is otherwise selectable (enabled, no script error, reachable, not a hook, not finished), so the longest combination is `unknown project,no defaults` (`quota exhausted,no defaults` is as long).
- The property state stays as today: deferral, an unknown project included, does not turn the list Alert, and `scheduler_tasks_state()` gets no new case. `AGENT_SCHEDULER_PROJECTS` stays Ok too (R5).

**`AGENT_SCHEDULER_HISTORY` and the history log.**
- While accounting is on, `PROJECT` and `CHARGE` stand before `REASON`.
- `PROJECT` is the project of a task run at its start: the stored spelling when the project was known, otherwise the raw `@project`, and `-` without one. Hooks and the `hold`, `stopped` and `semester` events have `-`. The project of an `adjust` event is the adjusted project.
- `CHARGE` is the XhMM charged for a SUCCEEDED run that was charged, the signed adjustment for an `adjust` event, and `-` for every other row (deviation from "only SUCCEEDED rows" for `adjust`, see 10.E).
- The new event kinds are `semester` and `adjust` (3.2).
- `AGENT_SCHEDULER_PLAN` and `AGENT_SCHEDULER_TIMELINE` keep their format in both modes.

**`AGENT_SCHEDULER_CURRENT.REASON`.**
- `idle_all_finished()` sets `all tasks deferred by accounting` when at least one task is deferred and no other task can run.
- The stop message, which is also the reason of the `stopped` event, then is `All remaining tasks are deferred by accounting, the scheduler stopped`, and otherwise stays unchanged.

**`AGENT_SCHEDULER_URGENT_TASK`.** While accounting is on, an urgent task that is deferred at submission is accepted with the warning `Urgent task '<name>' accepted, it is deferred: <reason>`. This covers the agreed "without a known project" case and every other block.

## 2. Data structures

### 2.1 New pure module `indigo_agent_scheduler_accounting.c/.h`

The module has no device and no properties, and every time is a parameter, as for the other pure modules (SCHEDULER.md "Modules"). It includes `indigo_agent_scheduler_task.h`.

```c
#define SCHEDULER_MAX_PROJECTS		256	// == SCHEDULER_PLAN_MAX_ACCOUNTS, checked by a static assert in the .c
#define SCHEDULER_SEMESTER_NAME_SIZE	41

typedef struct {
	bool used;
	char name[SCHEDULER_FITS_TEXT_SIZE];	// stored spelling, trimmed
	long long quota, used_time;		// seconds
} scheduler_project;

typedef struct {
	bool enabled;
	char semester_name[SCHEDULER_SEMESTER_NAME_SIZE];
	time_t start, end;			// 0 = not set
	scheduler_project projects[SCHEDULER_MAX_PROJECTS];
	unsigned generation;			// raised by add/delete, never 0
} scheduler_accounting;

typedef enum { ACCOUNT_OK = 0, ACCOUNT_NO_PROJECT, ACCOUNT_UNKNOWN_PROJECT, ACCOUNT_EXHAUSTED, ACCOUNT_NO_SEMESTER, ACCOUNT_SEMESTER_ENDED } scheduler_account_block;
```

Functions:
- `scheduler_accounting_find(acc, name)`: returns the slot or -1, trimmed and case-insensitive.
- `scheduler_accounting_resolve(acc, task)`: the project slot + 1 of the task, cached (2.2); 0 for none or unknown.
- `scheduler_accounting_check(acc, task, duration, now, char *reason, size_t)`: returns the block with its reason.
- `scheduler_account_flag(block)`.
- `scheduler_accounting_remaining(project)`.
- `scheduler_accounting_set(acc, name, has_quota, quota, has_adjust, adjust, has_used, used, char *error, size_t)`: add or change, with every validation of 1.2.
- `scheduler_accounting_delete()`.
- `scheduler_accounting_charge(acc, name, seconds)`: returns the slot or -1.
- `scheduler_accounting_reset(acc, now)`: returns the count.
- `scheduler_accounting_set_semester(acc, name, start_text, end_text, error)`.
- `scheduler_hours_parse(text, min, max, long long *seconds)` and `scheduler_hours_text(seconds, signed, text, size)`.
- `scheduler_accounting_row(acc, slot, planned, tasks, row, size)` and `scheduler_accounting_order(acc, int *slots)`: the rows of `AGENT_SCHEDULER_PROJECTS` and their sort order.

The table lives in `scheduler_private_data` as `scheduler_accounting accounting` (about 21 KB).

### 2.2 Per-task block and cache

- `scheduler_task` (task.h) gains `int account; unsigned account_generation;`.
- `scheduler_accounting_resolve()` looks the name up again only when `task->account_generation != acc->generation`. `scheduler_task_create()`, `scheduler_task_edit()` and the application of a pending edit set `account_generation = 0`, because the header changed.
- The cache keeps the lookups out of the inner loops: there are up to 1024 tasks times 256 projects, and the check is called from about eight functions per pass.
- The block itself is not stored. It depends on now, REMAINING and the semester, and is computed on demand, unlike `task->unreachable`, which changes only with the site or the altitude limits.
- `scheduler_model` (select.h) gains:
  - `const scheduler_accounting *accounting`: NULL while accounting is off, so the existing unit tests, which `memset` the model, stay unaffected;
  - `time_t now`, set by `build_model()` to `time(NULL)` and used only by the accounting checks of `scheduler_task_row/flags/status/tasks_state` and `scheduler_all_tasks_finished()`, which have no `now` parameter.

### 2.3 Records

- `scheduler_record` (records.h) gains `char project[SCHEDULER_FITS_TEXT_SIZE]; bool charged; long long charge;` (seconds, signed for `adjust`).
- The row then grows by about 70 bytes, about 850 bytes at most, which stays below `SCHEDULER_ROW_SIZE` 1024.
- `scheduler_record_kind` gains `RECORD_KIND_SEMESTER` and `RECORD_KIND_ADJUST` after `RECORD_KIND_STOPPED`, and `scheduler_record_kind_names[]` gains `semester` and `adjust`.
- `scheduler_record_parse()` currently searches the names with `RECORD_KIND_STOPPED + 1` (records.c:318) and must use the new count.
- `RECORD_EVENT_KINDS` stays 2. The new events are never active: they are finished at once and never stored in `records.events[]`, which `begin_event()` and `end_event()` index with `kind - RECORD_KIND_HOLD` (persist.c:173,192).
- `begin_run_record()` (exec.c:493) copies the project at the run start into `run->project`: the stored spelling when known, otherwise the `@project` text. It does this for task runs only, whatever the accounting mode, so the charge goes to the project the run started with even after an edit made during the run (the pending edit is applied after the run).

## 3. Integration points

### 3.1 Selection and the task list (`indigo_agent_scheduler_select.c`)

`deferred(model, task, now)` returns false when `model->accounting == NULL` or the task is a hook. Otherwise it returns `scheduler_accounting_check(...) != ACCOUNT_OK`, with `task_duration(task, NULL)` as the duration.

| Place | Change |
|---|---|
| `scheduler_select_urgent()` (~90) | `&& !deferred(model, task, now)` |
| `selectable()` (~101) | gets `now` and `&& !deferred(...)`. Its three callers in the selection and the refresh pass `now`. A deferred WAITING task is set QUEUED there with `scheduler_task_select(task, true, NULL, false)` |
| `plan_task_input()` (~111) | `selectable &= !deferred(now)`. Sets `account`, `account_left` and `latest_end` (4.1) |
| `next_urgent_start()` | unchanged: it goes through `plan_task_input()`, so a deferred urgent task has no forecast start and holds nothing back |
| `scheduler_all_tasks_finished()` (~323) | a deferred task counts as finished |
| `scheduler_task_flags()` (~382), `scheduler_task_status()`, `scheduler_task_row()` (~428) | flag, `DEFERRED` and reason as in 1.3. The row gets the `PROJECT` column when `model->accounting != NULL` |
| `scheduler_tasks_state()` (~445) | unchanged (1.3) |
| new `scheduler_any_deferred(model)` | for the `CURRENT.REASON` of 1.3 |

`indigo_agent_scheduler.c` `build_model()` sets `model->accounting = PRIVATE_DATA->accounting.enabled ? &PRIVATE_DATA->accounting : NULL` and `model->now`.

### 3.2 Execution, events and commands

- **`exec.c` `finish_task()` (~697).** The measured time is computed before `add_history()`, so that the history row carries the charge: `measured = now - (run_start + paused)`. On success, when accounting is on, `slot = scheduler_accounting_charge(acc, run->project, measured)`. When a slot is found, the function sets `run->charged`, `run->charge = measured`, logs the charge at debug level, sends `Project 'X' quota exhausted (<REMAINING>)` when the charge makes REMAINING reach or pass 0, and sets `plan_changed` on that change of state. When the project is no longer known, it sends `Run #t.n of 'NAME' was not charged: project 'X' is not known`. Then `add_history()` follows as today. `schedule_save()` already follows.
- **Other run ends.** `finish_stopped_run()` and `finish_hook()` and the failure path through `finish_task(false)` charge nothing and need no change.
- **`exec.c` `idle_all_finished()` (~1709).** Reason and stop message as in 1.3.
- **`exec.c` pass step.** A new `step_accounting` runs before `step_task_timers`. It computes the semester state (not started, active, ended) at now and, when it changed since the last pass, sets `due.dirty`, `plan_dirty` and `plan_changed`. It calls `check_at_start()` for the next `START` or `END`, so the boundary is handled on time also by a kept VISIBILITY plan.
- **`persist.c`.**
  - New `write_event(device, kind, project, charge, charged, reason)`. It takes `next_event_id++` (saved), sets state `ENDED`, `start = end = now`, `quality = -1` and the night date, calls `finish_record()` and `schedule_save()`.
  - The reasons are complete on their own, so a row of a log written while accounting is off is still complete: `semester '<name>' started at <ISO>, used time of <n> projects cleared` and `project 'X' adjusted by +1h30: <note>`.
  - `finish_record()`, `write_shutdown_records()` and `clear_history()` pass the accounting mode to the log functions (3.3).
- **`commands.c`.** Handlers `set_accounting`, `set_semester`, `semester_command`, `set_project` (with `config_reader`) and `delete_project`, dispatched like the other requests. `urgent_task()` adds the warning of 1.3.
- **`indigo_agent_scheduler.c`.**
  - The attach initialises the six properties (`indigo_init_*_property()` calls, `PROJECTS` with `1 + SCHEDULER_MAX_PROJECTS` items and `count = 1`).
  - `agent_enumerate_properties()` calls `define_copy()` for each.
  - The detach releases them. `own_property()` routes them to `command_handler()`.
- **`internal.h`.** The property and item macros and the publication bits `PUBLISH_PROJECTS_DEFINE` and `PUBLISH_PROJECTS_UPDATE`. They go before `PUBLISH_SELECTORS`, which moves to `1 << 11`; the selectors use two bits per role, so all bits still fit in `unsigned`.
- **`publish.c`.**
  - `publish_views()` builds `AGENT_SCHEDULER_PROJECTS` after the timeline, from the table, the plan runs (PLANNED) and the task list (TASKS), under `property_mutex` as `build_task_list()` does: items renamed and relabelled when the set changes, `count` set, define or update bit.
  - `publish_pending()` publishes the property in that place of the order.
  - `update_plan()` gives a selectable, unplanned task whose project budget is taken by the plan the reason `the quota of project 'X' is taken by the planned runs` (4.4).

### 3.3 Accounting off stays identical; headers and old logs

- **Decision: the new columns appear only while accounting is on.** This applies to the `PROJECT` column of the task list and to `PROJECT` and `CHARGE` of the history property and the log.
- **Justification.** The agreed principle requires the same history content and files while off. The rows of the plan, the timeline and the history share `scheduler_record_row()`, and the plan and the timeline must keep their format. Columns that were always present would therefore either change every view or split the shared row format even while off.
- **Clients.** Clients find columns by name in `HEADER`; SCHEDULER.md "Views" and SCHEDULER_DATA_MODEL.md section 4 already require that, and `scheduler.html` parses by header (`schedulerRows`, line ~957). A changing header is therefore allowed by the existing contract.
- **`records.c`.**
  - `column_names[]` gains `PROJECT` and `CHARGE`, so `SCHEDULER_RECORD_COLUMNS` becomes 15.
  - There are two layouts: the base layout, which equals today's `SCHEDULER_RECORD_HEADER`, and the accounting layout, defined as `SCHEDULER_RECORD_ACCOUNTING_HEADER`.
  - `scheduler_record_row(record, bool accounting, ...)`, `scheduler_records_text(records, accounting)` and `scheduler_log_append(path, record, accounting)` take the mode, and so does `scheduler_log_clear()`. `scheduler_records_plan_text()` and `scheduler_records_timeline_text()` always use the base layout.
  - `scheduler_record_layout()` accepts both headers and any older one. A header without `PROJECT` or `CHARGE` gives `-` there, as for `TARGET` today. `open_log()` marks a layout current when it equals the header of the mode passed.
- **Old logs.** The existing rule stays: "a file whose last header line is not the current one gets the current header line before the row". Turning accounting on or off therefore inserts one header line before the next row, and every row keeps the columns of the nearest header above it. Old logs are read as today.
- **Records keep the data in both modes.** `project` and `charge` are filled whatever the mode, and only the rendering differs. A history shown while accounting is on shows `-` for rows of a section without the columns.
- **Plan.** All accounting fields of `scheduler_plan_task` are zero while off (4.1), and with zero fields every plan function behaves bit for bit as today. `test_agent_scheduler_plan_differential` keeps checking this without change, because its tasks are memset.
- **Behaviour while off.** Every check above is guarded by `model->accounting == NULL`, by `!PRIVATE_DATA->accounting.enabled` in `finish_task()`, or by zero plan fields.
- **Off with projects configured.** The projects are still saved and shown in `AGENT_SCHEDULER_PROJECTS` (the owner prepares them). ADJUST and RESET are accepted and write their events while off, because the owner issues them on purpose.

### 3.4 Configuration file

- Order in `save_config()` (persist.c): `AGENTS`, `SETTINGS`, `OPERATION_DURATIONS`, `HOOKS`, then **`ACCOUNTING`** (only while `ENABLED`), **`SEMESTER`** (only when an item is set), and **one `AGENT_SCHEDULER_PROJECT` per project** (a temporary copy with `PROJECT`, `QUOTA` and `USED` as hours `%.6f`, and `ADJUST` and `NOTE` empty). The tasks and everything after them follow unchanged.
- **Round trip.** `%.6f` keeps the seconds exact through `llround(h * 3600)`: the error is below 0.5 s, because 1e-6 h is 3.6 ms.
- **Unchanged file.** With accounting off and nothing configured, nothing new is written, so the file is byte for byte as today.
- **Restore order.** Projects are replayed before the tasks. No pass runs during the restore, so the order only matters for a restore while the scheduler is started, and then the projects exist before the tasks that need them.
- **Old configuration.** A configuration without `ACCOUNTING` leaves accounting off. A `CONFIG.LOAD` that replays `USED` sets it to the saved value, which is the current value unless a charge came less than `SAVE_DELAY` before (see R4).

## 4. Plan budgets (`indigo_agent_scheduler_plan.c/.h`)

### 4.1 Input

`scheduler_plan_task` gains three fields. With 0 in all of them the task is not accounted:

```c
int account;		// 0 = not accounted, k = project slot + 1
long long account_left;	// REMAINING of the project in seconds, the same in every task of the account
time_t latest_end;	// 0 = none; a run must end at or before it (semester END)
```

`SCHEDULER_PLAN_MAX_ACCOUNTS 256` is defined in plan.h. The fields keep the public signatures of `indigo_scheduler_plan*()`, so the unit tests and the benchmark need no change. `plan_task_input()` sets the fields only for an accounted task that is not deferred, which means `account_left > 0`.

### 4.2 COMPACT (exact, the same rule as at run time)

`plan_state` gains `long long balance[SCHEDULER_PLAN_MAX_ACCOUNTS + 1]` (2 KB; `plan_state` is malloc'ed and already about 20 KB).

- **`init_state()`.** Sets `balance[a]` from the first task of account `a`. The running task reserves its time: when it is not interrupted in the plan, `balance[a] -= tasks[i].duration`. An interrupted run is a preemption and therefore free.
- **`simulate()`.**
  - A candidate with `account > 0` needs `balance[account] > 0` and, when `latest_end > 0`, `t + duration <= latest_end`. Otherwise it is skipped.
  - When it is selected, `balance -= duration`.
  - The "next start" search skips the same tasks.
- **`next_urgent()`.** Skips urgent tasks whose balance is 0 or less.
- **`indigo_scheduler_next_start()`.** Returns 0 when `latest_end > 0` and `start + duration > latest_end`, which covers urgent forecasts and the runtime `next_urgent_start()`.
- **`start_ok()`.** Gets the `latest_end` check, which covers `vis_table()`, `vis_starts()` and `vis_exact_starts()`.

### 4.3 VISIBILITY (agreed safe-set rule)

Rule: per account, the total planned duration minus its shortest planned run must be below `vc->state->balance[a]`, the REMAINING after the running reservation.

- The rule depends only on the set of runs, not on their order or their starts. A move or swap in `vis_improve()`, a start shift in `vis_starts()` or a changed order at run time can therefore never break it.
- Which runs are added:
  - every run set reaches `vis_arrange()` through `vis_evaluate()`, which makes the COMPACT seed, the best-quality seed, `vis_insert_best()` and `vis_add_left_out()` each run set;
  - in addition there are `vis_previous_plan()` with `VIS_PREVIOUS_EXACT` (it uses `vis_exact_starts()` and `vis_exact_value()`, never `vis_evaluate()`) and the test helper `indigo_scheduler_plan_order()`.
- **Placement.**
  - A new `vis_budget_ok(vc, runs, count)` is called at the top of `vis_evaluate()`, before `vis_arrange()`. On failure it gives `VIS_NONE` without dynamic-programme work, so the work count and the budget split stay deterministic.
  - It is also called in the `EXACT` condition (`same && vis_exact_starts(...) && vis_budget_ok(...)`). A kept plan that a charge or an adjustment pushed over the rule therefore falls to `REPAIRED`, which is evaluated and turns infeasible, and the seeds decide.
  - It is called in `indigo_scheduler_plan_order()` too.
- **Cost.** With `count <= 64` an O(count²) pair loop or a 257-entry accumulator is negligible. With every `account == 0` it returns true at once, so while off the plan is unchanged bit for bit.
- **Urgent runs.** They count, as they are charged. In `vis_reserve_urgent()` the copy `after` must also subtract the durations of the urgent runs from the balance, as it does for `runs_left`.
- **Risk R1 (precise).** The COMPACT rule is exact in COMPACT order, so the COMPACT run set can break the safe rule when one project has runs of different lengths. Example: REMAINING 1h00, runs of 0h30 and then 3h00. COMPACT runs both, but `3h30 - 0h30 = 3h00 >= 1h00`.
  - Then every VISIBILITY candidate that keeps all COMPACT runs fails `vis_budget_ok()`.
  - The decision table (plan.c ~1593) gives `NO_ARRANGEMENT`, and the COMPACT plan is used for the whole night, all projects included.
  - The guarantee "VISIBILITY never plans fewer runs than COMPACT" holds, but the night loses VISIBILITY's ordering.
  - With equal durations, for example repeats of one task, the two rules agree, so the case needs one project with tasks of different durations whose last run starts close to the end of the quota.
  - The alternative is Q1.

### 4.4 Plan views

- `update_plan()` skips tasks that are not selectable when it marks unplanned tasks (publish.c ~565). Deferred tasks therefore show `DEFERRED` and never `UNPLANNED`.
- A selectable accounted task without a run gets a reason when one more run would break the rule given the runs of its account in the plan. COMPACT: the balance after all planned runs is 0 or less. VISIBILITY: the safe rule with one more run of that duration. The reason is `the quota of project 'X' is taken by the planned runs` and takes precedence over `no time left tonight`.
- A new pure helper `indigo_scheduler_plan_account_full(tasks, count, runs, stored, i, visibility)` in plan.c computes this.
- When a semester END cuts a run off, the reason is `semester ends at <ISO>, before the run can finish`.

### 4.5 When the plan follows accounting changes

`plan_changed` is set by `ACCOUNTING`, `SEMESTER`, `PROJECT`/`ADJUST`, `DELETE_PROJECT` and `RESET`, by a charge that changes a project between active and exhausted, and by a semester boundary (`step_accounting`). After any of them the previous VISIBILITY plan is passed as an order alone. An ordinary charge keeps the existing tolerance logic (`check_run_end()`), and the `EXACT` budget check covers its small deviation from the planned duration.

## 5. Semester END, START and RESET

- **Selection.** Rule 4 and rule 5 of 1.1 are checked at every decision and refresh through `deferred()`.
- **Plan.**
  - `latest_end` is END for every accounted task.
  - Before START the task is deferred, and therefore not selectable in the plan. The plan does not show runs after a START later tonight until START has passed. Then `step_accounting` makes the plan follow.
  - After END every project task is deferred.
- **Auto-stop.** Deferred tasks count as finished, so a scheduler whose remaining tasks are all deferred, also by the semester, stops automatically (agreed). `idle_cancel_automatic_stop()` uses the same predicate, so a RESET, a quota raise or a new semester END before the shutdown hook cancels the stop.
- **RESET.** As in 1.2. The `semester` event row has `KIND semester`, `NAME -` and `PROJECT -`. Its reason and its event ID are taken from the saved counter. `CHARGE` is `-`.

## 6. Persistence and crash behaviour

- **Saves after a charge are immediate (decided, Q5).** A charge (and an ADJUST, which also changes `USED`) sets `due.save_due` to now instead of now + `SAVE_DELAY`, through a new `schedule_save_now()` beside `schedule_save()` in persist.c, so the save is written at the end of the same pass by the existing save path. Nothing is saved while the configuration is restored, as today. The other saves go through the existing `schedule_save()` (`SAVE_DELAY` 2 s): quota edit, adjust, delete, semester change, accounting change and reset, and after every event, because of the event ID.
- **`USED` restore** happens only through `set_project()` with `config_reader` (3.4). `RESTORE_STATE` is not extended.
- **A run lost in a crash** has no history row and no charge (agreed).
- **Risk R4 (reduced by Q5).** The history row is flushed by `scheduler_log_append()` and `USED` is saved at the end of the same pass, so only a crash inside that pass leaves a CHARGE row whose time is missing from `USED`. A charge made while a restore runs is saved after the restore, as every save is.

## 7. Threads and locks

- **Handler only.** The project table, the semester and the accounting switch are read and written only on the device's handler queue: `command_handler()` for the requests, and the passes (`tick_handler()`, `pass_handler()`) for the checks, the charge in `finish_task()`, `step_accounting` and the plan.
- **No new mutex.** No client callback touches them, and the observation module is not involved, so `observed.mutex` and `command_mutex` gain no new users.
- **`property_mutex`.** `AGENT_SCHEDULER_PROJECTS` items are written under `property_mutex` in `publish_views()`, because `agent_enumerate_properties()` defines copies under it. This covers the renamed items and the new `count`, exactly as `build_task_list()` does.
- **Writable properties** (`ACCOUNTING`, `SEMESTER`, `PROJECT`, `DELETE_PROJECT`, `SEMESTER_COMMAND`) are changed only by their handlers, so client enumerations see copies.
- **Planning** is pure and runs on the handler. The model points to the table without copying it, which is safe because nothing writes the table during a pass.

## 8. Documentation, names, project files, version

- **`indigo_libs/indigo/indigo_names.h`.** After the scheduler block (~1643), the property and item names of 1.2, including `AGENT_SCHEDULER_PROJECTS_HEADER_ITEM_NAME "HEADER"` and `AGENT_SCHEDULER_PROJECTS_ITEM_NAME "%d"`.
- **`indigo_docs/PROPERTIES.md`, "Scheduler agent" (~801).** The six properties, the conditional columns of `AGENT_SCHEDULER_TASKS` and `AGENT_SCHEDULER_HISTORY`, the `DEFERRED` status and flags, the new events and the source note.
- **`doc/SCHEDULER.md`.**
  - Agent properties table.
  - Task states: `DEFERRED` and the flags.
  - Waiting reasons: deferral reasons and their precedence.
  - Selection: a new step "Accounting" between eligibility and urgent.
  - Strategies: the VISIBILITY budget rule and R1.
  - Night plan preview: the reason for a taken quota, `latest_end`.
  - Run history: PROJECT and CHARGE, the `semester` and `adjust` events.
  - History log: headers switched by the mode.
  - Persistence: saving order, `USED` restore and the crash window.
  - Modules: the accounting module.
  - Threads and locks: one sentence.
  - The decision point: `step_accounting`.
  - Task state transitions: the deferred WAITING to QUEUED uses the existing `SELECT` row.
  - A new section "Project time accounting".
- **`doc/SCHEDULER_DATA_MODEL.md`.** Section 2.3 (events: four kinds, two of them instantaneous), section 3 (fields `project` and `charge`), section 4 (the two layouts, and "a run has the same row in every view" restricted to the base columns), section 5.1 (the `PROJECT` column), section 5.7, section 6.1 (configuration) and section 8 (decision on conditional columns).
- **`indigo_docs/INDIGO_SCHEDULER_GUIDE.md`.** A concept section "Projects and quotas" with a worked example (quota 2h, a 3h task, -1h00) and reference rules.
- **`doc/SCHEDULER_COMPARISON.md`.** Lines 257, 274, 277, 285 and 355 list time allocation as out of scope. Change them to say that per-project semester quotas exist (a time allocation committee's award entered as hours) while fairness between users and multi-telescope allocation remain out of scope. Whether to re-score the "Programmes, time allocation" row is the owner's decision; the memory note says that this file is the owner's personal status note and may be edited directly.
- **Xcode (`indigo.xcodeproj/project.pbxproj`).** Add `indigo_agent_scheduler_accounting.c/.h` to the agent_scheduler group and to both targets that build the scheduler sources, as `indigo_agent_scheduler_task.c` is (two `PBXBuildFile` entries, lines ~197 and ~200), and `indigo_test/unit/test_agent_scheduler_accounting.c` where the other scheduler unit tests are referenced. Nothing under `.factory2`.
- **Visual Studio.** `indigo_agent_scheduler.vcxproj` (`ClCompile`, `ClInclude`) and `.vcxproj.filters`.
- **Build.** `Makefile.inc` needs no change: `Makefile.drv` compiles every `*.c` of the directory (`SOURCES = $(wildcard *.c) ...`).
- **Version.** `DRIVER_VERSION` `0x03000064` becomes `0x03000065` (`indigo_agent_scheduler.c:28`).
- **`scheduler.html`.** `DEFERRED` is added to the "Held back" group of `schedulerGroups` (line ~1046), so deferred tasks stay visible on the web page (decided, Q6). Showing the new properties on the page is not part of this ticket.

## 9. Test plan

The tests follow `indigo_test/AGENTS.md`. Unit tests are linked against `indigo_agent_scheduler.a` (Makefile line ~54 list and rules ~609); integration tests go in `integration/test_agent_scheduler.c` (382 cases, helpers `saved_configuration_contains()`, `restart_with_tasks()`, `write_history_log_with_header()`, `view_lines()`, `history_row()`).

| Acceptance scenario | Test |
|---|---|
| XhMM text (negative, rounding, signed), decimal hours parsing, limits | new `unit/test_agent_scheduler_accounting.c` |
| Name matching: trim, case, unknown, 256 limit, `\|` refused, FITS length | accounting unit |
| Start rule incl. REMAINING 2h with a 3h task allowed, `REMAINING <= 0` blocked, semester START empty, in the future, END passed, a run ending after END, and exactly at END | accounting unit (`scheduler_accounting_check`) and `unit/test_agent_scheduler_select.c` (selection, urgent selection, status, flags, reason, auto-stop, WAITING made QUEUED) |
| Hooks and the task defaults never gated | select unit (a hook with an unknown project still `HOOK`, selected as a hook) and integration |
| Charge only on SUCCEEDED, pauses excluded, project at the run start after an edit during the run, deleted project not charged | integration (`finish_task` path) and the accounting unit for `charge` |
| ADJUST with NOTE, refund, refusal without NOTE or of a negative USED; `adjust` event row | accounting unit and integration (history row with PROJECT and CHARGE) |
| RESET: USED 0, quotas kept, START rules, `semester` event, refused while a task runs, allowed during a hook | accounting unit and integration |
| COMPACT budget exact: overrun to negative, a second run blocked, running reservation, a preempted running run free, urgent run counted, latest_end | `unit/test_agent_scheduler_plan.c` |
| VISIBILITY safe set rule: accepted set, rejected set, EXACT path checked, R1 fallback to COMPACT (`NO_ARRANGEMENT`) | plan unit |
| Accounting fields zero gives the same plan, bit for bit; very large budgets give the same plan as no accounting | plan unit; the differential test unchanged |
| Rows and layouts: two headers, a log switching headers, old logs, parsing of a row without PROJECT/CHARGE, new kinds parsed | `unit/test_agent_scheduler_records.c` |
| Gating of no or unknown project, urgent included (accepted with the warning) | integration |
| Overrun to negative, then deferred with `quota exhausted (-1h00)`, PROJECTS row `exhausted` | integration (short tasks with `@duration`, a quota of minutes in decimal hours) |
| History columns and events while on; header line inserted at a toggle | integration |
| Configuration save and restore: order, `USED` restored only from the config reader, ignored from a client | integration (`saved_configuration_contains`, restart) |
| Accounting off identical: saved configuration without new properties, history header and log header unchanged, task list header unchanged | integration, plus the whole existing suite unchanged |
| `scheduler.html` DEFERRED in the "Held back" group (Q6) | `unit/test_scheduler_page.js` |

Checks: `flow check` unit (`make -C indigo_test test-unit`) and the scheduler integration test. No hardware.

## 10. Conflicts with the code, risks and open questions

**Conflicts found between the agreed design and the code**

- **A. Shared row format.** The plan, the timeline and the history share one row format (`scheduler_record_row()`; SCHEDULER_DATA_MODEL.md section 4, "a run has the same row in every view"). "History gets PROJECT/CHARGE, plan/timeline unchanged, off identical" can only hold together with conditional columns that are rendered per view (3.3). The documented invariant has to be weakened to the base columns.
- **B. VISIBILITY safe rule against "never fewer runs than COMPACT".** Decided (Q1): keep the safe-set rule and accept R1.
- **C. Task defaults "never charged".** The defaults steps run as the first steps of the same sequence as the task (SCHEDULER.md "Task defaults"), so the measured run time includes them and the agent cannot separate them. Decided (Q3): they are charged as part of the run.
- **D. Accounting off with projects configured.** Saving projects while off changes the configuration compared with today. Decided: the file stays identical only when nothing is configured. This is the only reading under which the owner can prepare projects before enabling accounting.
- **E. CHARGE of `adjust` events.** The agreed text says CHARGE only for SUCCEEDED rows, while the adjust event must carry hours. Decided: the signed adjustment goes into CHARGE, and the reason repeats it, so a log written while off still has it.
- **F. Web page.** `scheduler.html` would hide `DEFERRED` tasks. Decided (Q6): add `DEFERRED` to the "Held back" group.

**Risks**

- R1: the VISIBILITY fallback to the COMPACT plan for a whole night (4.3).
- R2: the plan does not show runs after a START later tonight until START passes (5).
- R3: a project name with `|` can never be known, so its tasks stay `unknown project`. The message of a refused project tells why.
- R4: the crash window between the flushed history row and the `USED` save, reduced to one pass by the immediate save (6).
- R5: decided by the owner: neither `AGENT_SCHEDULER_PROJECTS` nor `AGENT_SCHEDULER_TASKS` turns Alert for an exhausted project or a deferred task, following the existing rule that Alert marks faults (FAILED, EXPIRED, script error, unreachable) and refused requests only.

**Owner decisions (2026-12-29)**

1. **Q1.** Keep the safe-set rule for VISIBILITY and accept R1; the run-time start rule stays authoritative.
2. **Q2.** RESET is refused while `END` is set and not after now, until a new `END` is set or `END` is cleared.
3. **Q3.** The whole measured run time is charged, the task-defaults steps at its start included.
4. **Q4.** A fifth flag `no semester` covers an empty `START` and a `START` in the future; `semester ended` covers `END` passed and a run that cannot finish before `END`.
5. **Q5.** A charge and an ADJUST save the configuration at the end of the same pass (`schedule_save_now()`), not after `SAVE_DELAY`.
6. **Q6.** `scheduler.html` gets `DEFERRED` in the "Held back" group, with a `test_scheduler_page.js` case.
7. **R5.** `AGENT_SCHEDULER_PROJECTS` is always Ok; only refused requests are Alert, on the refused property.
