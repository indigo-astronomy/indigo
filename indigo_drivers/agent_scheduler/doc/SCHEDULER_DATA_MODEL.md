# Scheduler Agent: task and run identities, views as text tables

Status: implemented. This document describes the data model of the Scheduler Agent as it is: the task, run and event IDs, the record store, the row format, the views and their order, the persistence and the limits. The behaviour of the scheduler around it is described in [SCHEDULER.md](SCHEDULER.md), its use in the [user guide](../../../indigo_docs/INDIGO_SCHEDULER_GUIDE.md), and the properties in [PROPERTIES.md](../../../indigo_docs/PROPERTIES.md#scheduler-agent). The section numbers are referenced from comments in the code. One point is still open, see [section 9](#9-open-point).

## 1. Goals

- The agent publishes ready views: the task list with the attributes of every task, the plan, the timeline and the history. A client never searches or merges lists to build a view.
- Every view is readable by a person in a generic client and with `indigo_prop_tool get -f`.
- The history is a log of runs. It survives the deletion or renaming of a task.
- Tasks and runs have stable identities that people can read, that link the views to each other and to the frames on disk.
- Apart from one text property per task, which changes only with an edit of the task and the estimate of its text, the number of properties does not depend on the number of tasks, so the agent holds up to 1024 tasks.
- The data model does not change the behaviour of scheduling, selection, `COMPACT` and `VISIBILITY`.

Two ideas are taken from the Planner Agent:

1. **One source of truth.** The agent keeps all runs, finished, running and planned, and the events in one internal record store. The run views come from the record store and the task list from the task table; all are built by the same function at the end of each pass, so they cannot contradict each other.
2. **Strict ISO 8601 UTC times** (`2026-12-01T18:02:15Z`) in every view and in the log. They remain readable, and every language parses them without ambiguity.

## 2. Identities

### 2.1 Task ID

- A positive integer that the agent gives a task when it is added (`ADD_TASK`, `URGENT_TASK`). It is written `#42` in the views and in commands and `42` in property and item names.
- It is never given again while the configuration is kept, also not after a delete, `DELETE_ALL` or `CLEAR_HISTORY`. The next free ID is a counter saved with the configuration; at load it never falls below an ID still in use or still in the history log, see the load rule in section 6.1.
- IDs run from 1 to 2147483646. Once the last one is given, the IDs are used up and `ADD_TASK` and `URGENT_TASK` are refused with `Task rejected: the task IDs are used up` (`Urgent task rejected: ...`).
- It never changes. A rename keeps the ID, so the history stays linked.
- The name stays the display name taken from `@task`, 1–40 bytes, unique among stored and urgent tasks, compared without regard to case. `|` and control characters are refused in names. A name starting with `#` is refused, so `#<n>` in a command always means a task ID.
- `AGENT_SCHEDULER_DELETE_TASK`, `AGENT_SCHEDULER_RESET_TASK` and the items of `AGENT_SCHEDULER_HOOKS`, `DEFAULTS` of the [task defaults](SCHEDULER.md#task-defaults) included, accept `#42` or the name.
- **The agent never changes a task text.** It stores the text and returns it byte for byte as the client uploaded or edited it. The ID is not written into the text; it is the number in the name of the task's property, `AGENT_SCHEDULER_TASK_42` (section 5.2), and it appears in the task list and in the saved status. A task copied to another agent or profile therefore carries no ID and simply gets a new one there.
- **The ID is also the tie order.** Where the score, or the value of a `VISIBILITY` plan, ties, the task with the lower ID wins, that is the older task. A preference between tasks is expressed by the priority level (0–100 within a class); there are no commands that move a task.

### 2.2 Run ID

- `#<task ID>.<run number>`, for example `#42.3`. The run number counts every start of the task: successful, failed, preempted, aborted and unsafe runs (runs aborted by the unsafe hold), and hook runs; a missed window of a cadence (`@repeat … tolerance`) takes a number too, for its `MISSED` history row, without a start and without frames. A start the wrapper refused because another sequence was running is no run: its number is given back and it has no history row. The number starts at 1, is taken when the run starts, is saved with the task (`next_run` in `STATUS`, section 6.1) and is never given again.
- A planned run shows the number it gets if it is the next run of its task to start (`#42.4`); when the plan changes, the number goes to whichever run of that task starts next. The history therefore has no gaps.
- The progress towards `@repeat` is a separate column (`REPEAT 2/3`), because a retried run has a new run ID but counts towards the same repeat.
- `SCHRUN` in the FITS headers is the run ID (`#42.3`), and `SCHTASK` is the name. Every frame leads to exactly one history row.
- A run lost in a crash is the exception: it has no history row, its frames lead to none, and its run number may be given again, because the start of a run is not saved (section 6.2).

### 2.3 Event ID

- `E<n>`, for example `E17`, from a counter saved with the configuration, never given again while the configuration or the current history log is kept; at load the counter follows the same rule as the task ID (section 6.1).
- Events are periods without task work that explain gaps in the timeline, and the instantaneous changes of the project time accounting. There are six kinds:
  - `hold`: the unsafe hold, from its start to its end; its reason is `unsafe conditions`, or `no safety information` when missing safety information counts as unsafe;
  - `stopped`: from the stop of a started scheduler (`GRACEFUL_STOP`, `ABORT`, the automatic stop, a failed hook or a stop timeout) to the next `START`; its reason is the message of the stop, such as `Scheduler stopped`, `Scheduler aborted` or `All tasks finished, the scheduler stopped`.
  - `semester`: an added, changed or deleted semester, instantaneous (`START` equal to `END`, never active); its reason is `semester '<sem>' added, <start> to <end|open>` with `, '<open>' now ends at <ISO>` and `, hours of <n> projects copied from '<from>'` when they apply, `semester '<sem>' changed, <start> to <end|open>` or `semester '<sem>' deleted, hours of <n> projects removed`;
  - `allocation`: a change of the hours of a project in a semester, instantaneous; its project is the project and its reason `project '<id>' semester '<sem>' hours 20h00 (was 15h00)`, `... hours 20h00 (new)`, `... hours cleared (was 20h00)`, or `... hours 20h00 (new), copied from '<from>'` for a copy of `COPY_FROM`;
  - `adjust`: an `AGENT_SCHEDULER_ADJUST`, instantaneous; its project is the adjusted project, its charge the signed adjustment and its reason `project '<id>' semester '<sem>' adjusted by +1h30: <note>`;
  - `balance`: the balance of one project with hours in a semester, written at the end of the semester for each such project in ID order, and before a delete of an unbalanced semester or project, instantaneous; its project is the project and its reason `project '<id>' semester '<sem>' ended at <ISO>: hours 20h00, runs 3h00, adjusted +0h15, used 3h15, remaining 16h45`.
- The kind `end` of earlier versions is still read from a log, it is no longer written.
- At most one event of each kind is active at a time; `semester`, `allocation`, `adjust` and `balance` are never active. A stop ends an active hold.

## 3. Record store, the single source of truth

The agent keeps one record store. A record is a run or an event:

| Field | Meaning |
|---|---|
| `task`, `number` | the run ID `#<task>.<number>`, or the event ID `E<number>` with `task` 0 |
| `name` | the task name when the record was made, at the start of the run; it is not changed by a rename; empty for an event |
| `kind` | `task`, `urgent`, `hook`, `hold`, `stopped`, `semester`, `allocation`, `adjust`, `balance`; `end` only in old logs |
| `priority` | the priority column: `normal 50`, `urgent`, `hook night end`; empty for an event |
| `night` | the date of the evening on which the record's night started |
| `start`, `end` | UTC seconds; `end` is the expected end while `PLANNED` or `RUNNING`, and equal to `start` while an event is `ACTIVE` |
| `state` | `PLANNED`, `RUNNING`, `SUCCEEDED`, `FAILED`, `PREEMPTED`, `ABORTED`, `UNSAFE`, `MISSED` (a missed window of a cadence, `START` and `END` the window); for events `ACTIVE`, `ENDED` |
| `done`, `repeat` | `<done>/<repeat>`: the successful runs of the task's repeat count, before a planned or running run and after a finished one; none (`-`) for hooks and events |
| `quality` | the run quality of the strategies in percent: expected for a planned or running run, achieved for a finished one (the expected one when the sky grid no longer covers its start); none (`-`) without `@target` |
| `target_type` | the type of the target of the task when the record was made: `radec` for `@target`, with or without `@motion`, `orbit` for `@orbit`; it is not changed by an edit or a delete of the task; none (`-`) for hooks, also one with a target, events, tasks without a target and rows of a log written before the column |
| `target` | the J2000 position of the run in the `@target` notation, `HH:MM:SS +DD:MM:SS`: `@target`; for `@orbit` the geocentric position of the orbit at the planned start of a planned run, the position the plan's limits use, and the topocentric position given to the script at the run start of a running or finished run; none (`-`) for hooks, events, tasks without a target and rows of a log written before the column |
| `project` | the project of a task run at its start, the stored spelling of a known project or the `@project` text, kept as it is while its row writes each `|` as `/`; the project of an `allocation`, `adjust` or `balance` event; none (`-`) otherwise |
| `charge` | the seconds charged to the project for a SUCCEEDED run while the accounting was on, the signed adjustment of an `adjust` event; none (`-`) otherwise |
| `reason` | the free text: the failure reason, `by <urgent task>`, the failed sky condition of a run aborted by `@conditions abort` such as `transparency: cirrus, task requires clear`, `deleted`, `unsafe conditions`, `did not stop in time`, `agent stopped`, `meridian flip` for a planned run, the reason of an event; at most 511 bytes, tabs and line breaks become spaces |

The store has four parts:

- **Finished records**, the newest `AGENT_SCHEDULER_HISTORY_LENGTH` of them in the order in which they ended. They are read from the log file at every configuration load, and every record that ends is appended to the log file and to them; at the length the oldest one leaves the store, not the log.
- **The running record**, created when a task or hook run starts and finished when it ends.
- **The active events**, at most one `hold` and one `stopped`, created when the event begins and finished when it ends.
- **Planned records**, replaced as a whole by every new plan. They are the runs of the plan that are not running.

`publish_views()` runs once at the end of every pass. It builds the three run views (plan, timeline, history) from the store and the task list from the task table, and publishes those that changed, in a fixed order. No other code writes view text. The run views are built again only when the store changed, the timeline window changed or a record can have left it.

## 4. Row format

The plan, the timeline and the history share one row format, so their rows line up and one parser reads all three. The `HEADER` item of each is:

```text
NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | TARGET_TYPE | TARGET | REASON
```

- Columns are joined by ` | `: space, pipe, space. A row has the 13 columns of the header in this order. An empty column is `-`.
- `REASON` is always the last column. A parser splits a row into as many columns as the header has, and the last column takes the rest, so a reason may contain ` | `.
- `START` and `END` are `YYYY-MM-DDTHH:MM:SSZ`. `NIGHT` is `YYYY-MM-DD`: the UTC date of the local mean solar time at the longitude of the site moved back by 12 hours, so a night from noon to noon has one date; longitude 0 while the site is not known.
- `ID` is `#<task>.<run>` for a run and `E<n>` for an event.
- `REPEAT` is `<done>/<repeat>`, `QUALITY` a whole percentage such as `92%`, `TARGET_TYPE` is `radec`, `orbit` or `-`, `TARGET` a J2000 position in the `@target` notation `HH:MM:SS +DD:MM:SS` such as `07:32:24 +28:19:30`.
- Rows are separated by a line feed, with none after the last.
- New columns are only ever added before `REASON`, and a client finds the columns by name in the header.
- While the project time accounting is on (`AGENT_SCHEDULER_ACCOUNTING`), the history and its log use the accounting layout, 15 columns with `PROJECT` and `CHARGE` before `REASON`:

  ```text
  NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | TARGET_TYPE | TARGET | PROJECT | CHARGE | REASON
  ```

  `CHARGE` is `<h>h<MM>`, the minutes rounded half away from zero, signed for an adjustment (`+1h30`, `-0h45`). The plan and the timeline keep the 13 columns in both modes, so a run has the same values of the base columns in every view; the extra columns are only in the history. For example `2026-12-01 | 2026-12-01T21:00:00Z | 2026-12-01T21:47:12Z | #12.1 | M31 | task | normal 50 | SUCCEEDED | 1/3 | 91% | radec | 00:42:44 +41:16:09 | 2026B-017 | 0h47 | -` and `2026-12-01 | 2026-12-02T08:00:00Z | 2026-12-02T08:00:00Z | E5 | - | adjust | - | ENDED | - | - | - | - | 2026B-017 | +1h30 | project '2026B-017' semester '2026B' adjusted by +1h30: dome fault`.

Example rows of the history, from the agent: a run preempted by a one-off urgent task, the urgent run, the rerun, a second task, a failed run, the shutdown hook and the `stopped` event of the `GRACEFUL_STOP` that ran it. The runs started shortly after midnight UTC at a site near longitude 0, so their night is the date of the evening before:

```text
2026-12-02 | 2026-12-03T00:04:57Z | 2026-12-03T00:04:57Z | #3.1 | Long | task | high 60 | PREEMPTED | 0/2 | - | - | - | by Flash
2026-12-02 | 2026-12-03T00:04:58Z | 2026-12-03T00:05:01Z | #5.1 | Flash | urgent | urgent | SUCCEEDED | 1/1 | - | - | - | -
2026-12-02 | 2026-12-03T00:05:01Z | 2026-12-03T00:05:32Z | #3.2 | Long | task | high 60 | SUCCEEDED | 1/2 | - | - | - | -
2026-12-02 | 2026-12-03T00:05:32Z | 2026-12-03T00:05:42Z | #1.1 | Test | task | normal 50 | SUCCEEDED | 1/1 | - | - | - | -
2026-12-02 | 2026-12-03T00:05:42Z | 2026-12-03T00:05:43Z | #4.1 | Broken | task | normal 50 | FAILED | 0/1 | - | - | - | Error: failed on purpose
2026-12-02 | 2026-12-03T00:06:31Z | 2026-12-03T00:06:32Z | #2.1 | Park | hook | hook shutdown | SUCCEEDED | - | - | - | - | -
2026-12-02 | 2026-12-03T00:06:32Z | 2026-12-03T00:06:35Z | E1 | - | stopped | - | ENDED | - | - | - | - | Scheduler stopped
```

These tasks have no `@target`, so their quality, their target type and their target are `-`. A task with `@target` has all three, and an unsafe hold is an event too:

```text
2026-12-01 | 2026-12-01T19:05:00Z | 2026-12-01T19:40:31Z | #42.1 | Orion Nebula | task | high 50 | UNSAFE | 0/2 | 87% | radec | 05:35:17 -05:23:28 | unsafe conditions
2026-12-01 | 2026-12-01T19:40:31Z | 2026-12-01T20:15:02Z | E17 | - | hold | - | ENDED | - | - | - | - | unsafe conditions
```

## 5. Properties

### 5.1 Task list: `AGENT_SCHEDULER_TASKS` (text, read-only)

One item per row, because single rows change often while the set of tasks rarely does.

| Item | Value |
|---|---|
| `HEADER` | `ID \| NAME \| STATE \| FLAGS \| PRIORITY \| RUNS \| RETRIES \| DURATION \| NEXT \| LAST \| TARGET_TYPE \| REASON`; while the project time accounting is on `... \| TARGET_TYPE \| PROJECT \| REASON` |
| `<task ID>`, one per task in task ID order, label `#<task ID>` | the row of the task |

The rows of the tasks of the example in section 4 after the `GRACEFUL_STOP`, from the agent:

```text
#1 | Test | DONE | - | normal 50 | 1/1 | 0 | 0h01 set | - | #1.1 SUCCEEDED | - | -
#2 | Park | HOOK | hook | hook shutdown | - | - | 0h01 estimated | - | #2.1 SUCCEEDED | - | -
#3 | Long | PLANNED | - | high 60 | 1/2 | 0 | 0h01 measured | 2026-12-03T00:06:34Z | #3.2 SUCCEEDED | - | -
#4 | Broken | RETRY | - | normal 50 | 0/1 | 0 | 0h01 estimated | 2026-12-03T00:07:34Z | #4.1 FAILED | - | -
```

and rows with flags and reasons:

```text
#7 | M42 | UNPLANNED | unplanned | normal 50 | 0/1 | 0 | 1h00 set | - | - | radec | target below the altitude limit
#12 | M31 | PLANNED | - | normal 50 | 1/3 | 2 | 0h45 measured | 2026-12-01T21:55:00Z | #12.1 SUCCEEDED | radec | target below the altitude limit
#15 | NGC 253 | UNREACHABLE | unreachable | normal 50 | 0/1 | 0 | 1h00 set | - | - | radec | culminates at 16.7°, below the minimum altitude 20°
#51 | Dome close | DISABLED | disabled,hook | hook idle | - | - | 0h05 set | - | - | - | -
```

- `STATE` of a task the state machine has `QUEUED` or `WAITING` is the first that applies of `DISABLED`, `ERROR` (script error), `UNREACHABLE`, `HOOK`, `DEFERRED` (the project time accounting keeps it from starting), `PLANNED` (it has a next run in the plan, `NEXT`), `UNPLANNED` (no run in the latest plan) and `QUEUED` (no plan has taken it yet); `WAITING` is never shown. Every other task shows its state: `RUNNING`, `RETRY`, `REPEAT`, `DONE`, `FAILED`, `EXPIRED`, `ABORTED`. The status is derived for the list only and never saved.
- `FLAGS` lists, separated by commas without a space, the conditions that are not states: `disabled` (`@enabled no` in the header, the only enabled state of a task), `script error`, `unreachable`, `hook`, `unplanned`, the block of a deferred task (`no project`, `unknown project`, `no semester`, `no hours`, `hours exhausted`; never together with `unplanned`), `no defaults` (`@defaults no` in the header of a task, which runs without the [task defaults](SCHEDULER.md#task-defaults)), in this order; `-` for none. A hook task never has `unreachable`, `unplanned` or `no defaults`; the task named by `DEFAULTS` of `AGENT_SCHEDULER_HOOKS` is a hook task.
- `PRIORITY` is `<class> <level>`, `urgent`, the first hook the task serves (`hook startup` … `hook safe`), `hook defaults` for the task defaults that no hook names, or `hook` for a task with `@priority hook` that no hook names.
- `RUNS` is `<done>/<repeat>`, `RETRIES` the retries left, both `-` for a hook. `DURATION` is `<h>h<mm>` and its source: `set`, `measured`, `estimated` or `default`.
- `NEXT` is the planned start of the task's next run, from the planned records.
- `LAST` is the ID and the state of its latest finished record in the store, so `-` once the last run has left the history.
- `TARGET_TYPE` is the type of the target of the task as in the row format of section 4: `radec` for `@target`, `orbit` for `@orbit`, `-` for a task without a target and for a hook task, also one with a target.
- `PROJECT`, only while the accounting is on, is the `@project` text with each `|` shown as `/`, `-` for none and for a hook task.
- `REASON` is filled only for an unreachable, deferred or unplanned task, in this order, and for a task whose constraints fail now (the state machine's `WAITING`), which is `PLANNED` or `QUEUED`; the running task shows `paused` while the scheduler is paused; `-` for every other task, a disabled task, a task with a script error and a hook included.
- Property state: Alert while any task is `FAILED` or `EXPIRED`, has a script error or is unreachable (a hook task never is); Busy while a task or a hook runs; Ok otherwise.
- The property is defined again only when a task is added or deleted. Every other change, a rename included, is an update in place.

### 5.2 Task text: `AGENT_SCHEDULER_TASK_<id>` (text, read-write)

One property per stored task, item `TASK`, group "Tasks", label equal to the task name, named by the task ID: `AGENT_SCHEDULER_TASK_42` is task `#42`.

- **Read:** a client reads the property. `TASK` holds the text exactly as uploaded or edited.
- **Edit:** a client writes `TASK`. The new text replaces the old one unchanged, and the ID stays. A rename through `@task` changes the label, so the property is defined again under the same name. An edit of `@enabled yes|no` is the only way to enable or disable a task.
- **Add:** after `ADD_TASK` the agent defines the new property and reports `Task #43 'M31' added`. If two clients add tasks at once, each finds its own by name, because names are unique.
- **State:** Busy from the upload, the restore from the configuration and every accepted edit or reset of a script error until the duration estimate of its text arrives, then Ok, or Alert with the message `Task '<name>' has a script error: ...`; it stays Busy while no Scripting Agent is present, an estimate that times out leaves it Ok. An edit of a running task keeps it Busy until the edit is applied and estimated.
- **Delete:** deleting a task deletes its property. An ID never returns for another task, so a client may cache tasks by property name.
- **One-off urgent tasks** get a task ID and a row in the task list, but no property, and they are never saved.
- **Cost:** the number of properties grows with the number of tasks, but a task property changes only with a request on the task (an edit, also a rejected one, or a reset of a script error) and with the estimate of its text. All the data that changes during the night is in `AGENT_SCHEDULER_TASKS`. The cost is the enumeration at connect: with 1024 tasks of 1–2 KB about 1–2 MB, at most 16 MiB with every text at the 16 KiB limit.

### 5.3 Plan: `AGENT_SCHEDULER_PLAN` (text, read-only)

| Item | Value |
|---|---|
| `HEADER` | the row format of section 4 |
| `NIGHT` | `<night date> \| dusk <time> \| dawn <time> \| plan end <time>`: the scheduler's night of the plan at the night limit, `-` for a time not known (no night at the night limit), empty before the first plan; for example `2026-12-02 \| dusk 2026-12-02T18:46:17Z \| dawn 2026-12-03T05:02:44Z \| plan end 2026-12-03T05:55:00Z` |
| `ENTRIES` | the running record, if any (`RUNNING`), then the planned records in start order (`PLANNED`) |

From the agent, while `Long` waited for its repeat delay:

```text
2026-12-02 | 2026-12-03T00:06:32Z | 2026-12-03T00:07:32Z | #3.3 | Long | task | high 60 | PLANNED | 1/2 | - | - | - | -
2026-12-02 | 2026-12-03T00:07:32Z | 2026-12-03T00:08:32Z | #4.2 | Broken | task | normal 50 | PLANNED | 0/1 | - | - | - | -
```

- `REPEAT` of a planned run is the successful runs before it; `REASON` is `-` or `meridian flip`.
- Only the night hooks are planned ahead; a running hook of any kind is the running record.
- A task without a run in the plan is not listed; it is `UNPLANNED` with the flag `unplanned` and its reason in the task list, or shows `DISABLED`, `ERROR`, `UNREACHABLE` or `HOOK` with its other flags.
- The property is updated in place and never defined again. A kept `VISIBILITY` plan is not sent again.

### 5.4 Timeline: `AGENT_SCHEDULER_TIMELINE` (text, read-only)

| Item | Value |
|---|---|
| `HEADER` | the row format of section 4 |
| `ENTRIES` | the finished records that ended within `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW.HOURS`, the active events, the running record and the planned records |

**Order.** The rows are sorted by their start, **oldest first**, the same direction as the history. The timeline therefore reads like the history and continues below the newest finished run with the running run and then the planned runs. An active event, whose end equals its start, stands where it started. Rows with the same start keep the order finished, active event, running, planned.

From the agent, the whole timeline right after the `GRACEFUL_STOP` of the example in section 4, with the default window of 16 hours: the finished runs, the `stopped` event still active, and the plan that `START` would follow:

```text
2026-12-02 | 2026-12-03T00:04:57Z | 2026-12-03T00:04:57Z | #3.1 | Long | task | high 60 | PREEMPTED | 0/2 | - | - | - | by Flash
2026-12-02 | 2026-12-03T00:04:58Z | 2026-12-03T00:05:01Z | #5.1 | Flash | urgent | urgent | SUCCEEDED | 1/1 | - | - | - | -
2026-12-02 | 2026-12-03T00:05:01Z | 2026-12-03T00:05:32Z | #3.2 | Long | task | high 60 | SUCCEEDED | 1/2 | - | - | - | -
2026-12-02 | 2026-12-03T00:05:32Z | 2026-12-03T00:05:42Z | #1.1 | Test | task | normal 50 | SUCCEEDED | 1/1 | - | - | - | -
2026-12-02 | 2026-12-03T00:05:42Z | 2026-12-03T00:05:43Z | #4.1 | Broken | task | normal 50 | FAILED | 0/1 | - | - | - | Error: failed on purpose
2026-12-02 | 2026-12-03T00:06:31Z | 2026-12-03T00:06:32Z | #2.1 | Park | hook | hook shutdown | SUCCEEDED | - | - | - | - | -
2026-12-02 | 2026-12-03T00:06:32Z | 2026-12-03T00:06:32Z | E1 | - | stopped | - | ACTIVE | - | - | - | - | Scheduler stopped
2026-12-02 | 2026-12-03T00:06:34Z | 2026-12-03T00:07:34Z | #3.3 | Long | task | high 60 | PLANNED | 1/2 | - | - | - | -
2026-12-02 | 2026-12-03T00:07:34Z | 2026-12-03T00:08:34Z | #4.2 | Broken | task | normal 50 | PLANNED | 0/1 | - | - | - | -
```

- `HOURS` is −1 to 8760, default 16: a positive value shows the records that ended within that many hours before now, `0` none, `-1` all finished records of the store. The finished records are those of the history, so the timeline never shows more of them than `AGENT_SCHEDULER_HISTORY_LENGTH`.
- A record belongs to the window while its end falls in it, and leaves the timeline as soon as it falls out, also while a task runs.
- Rows never overlap; the gaps between them are idle time and are not rows.
- The property is updated in place and never defined again.

### 5.5 History: `AGENT_SCHEDULER_HISTORY` (text, read-only)

| Item | Value |
|---|---|
| `HEADER` | the row format of section 4, the accounting layout while the project time accounting is on |
| `ENTRIES` | the finished records of the store: the newest `AGENT_SCHEDULER_HISTORY_LENGTH.LENGTH` runs and events, in the order in which they ended, **oldest first, newest last** |

- It is updated in place when a record ends; at the length the oldest row leaves it.
- A client that follows the history appends the rows that come after the last row it has. When the row it remembers is gone (after `CLEAR_HISTORY` or a shorter length), it reloads `ENTRIES`.
- The examples are in section 4.

### 5.6 History length, timeline window and clearing

| Property | Items | Meaning |
|---|---|---|
| `AGENT_SCHEDULER_HISTORY_LENGTH` (number) | `LENGTH`, 1 to 1024, default 256 | The most finished records the history shows, saved with the configuration. It changes only what the history and the timeline show: a shorter length drops the oldest records of the store at once, a longer one reads the newest rows of the log again. The log is never changed by it, so a change deletes nothing and carries no confirmation hint. The limits keep `ENTRIES` within what clients read as one value: the JSON protocol reads at most 256 KiB, and a row has about 130 to 250 bytes |
| `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW` (number) | `HOURS`, −1 to 8760, default 16 | The window of the timeline, section 5.4, saved with the configuration |
| `AGENT_SCHEDULER_CLEAR_HISTORY` (switch) | `CLEAR` | Keeps the log file under a dated name, starts it again and empties the finished records, section 6.2, and resets the urgent counters of `AGENT_SCHEDULER_STATE`. `CLEAR` carries the hint `warn_on_set:"Clear the history? The old history log is kept in a file";` |

### 5.7 Other properties

| Property | Data model |
|---|---|
| `AGENT_SCHEDULER_CURRENT` | `CURRENT` is the running run by its run ID and name, `#42.2 Orion Nebula`, empty when nothing runs; `STATE` is the scheduler state, not saved, see SCHEDULER.md "Run phase and process transitions" |
| `AGENT_SCHEDULER_TASK_PROGRESS` | `PROGRESS` of the running run, 0 when nothing runs; not saved, see SCHEDULER.md "Progress" |
| `AGENT_SCHEDULER_DELETE_TASK`, `AGENT_SCHEDULER_RESET_TASK`, `AGENT_SCHEDULER_HOOKS` | accept `#42` or a name; the two commands name their task in `NAME` of the same request |
| `AGENT_SCHEDULER_TASK_COMMAND` | `RESET_ALL`, `DELETE_ALL`; ties are broken by the task ID |
| `AGENT_SCHEDULER_ADD_TASK` | `STATUS` carries the saved status with `id` and `next_run`, section 6.1; clients leave it empty |
| `AGENT_SCHEDULER_RESTORE_STATE` | restore-only: the ID counters, the urgent counters, the safety state, section 6.1 |
| `AGENT_SCHEDULER_STATE` | `URGENT_DONE` and `URGENT_FAILED` are saved in `AGENT_SCHEDULER_RESTORE_STATE` and reset by `CLEAR_HISTORY` |
| `AGENT_SCHEDULER_PROJECTS` | one item per project in ID order for the current semester, `PROJECT \| TITLE \| HOURS \| RUNS \| ADJUSTED \| USED \| PLANNED \| REMAINING \| TASKS \| STATE`; `TITLE` is `-` without a title, `ADJUSTED` signed, `STATE` `active`, `exhausted` or `no allocation` (the hour columns `-`); built from the accounting and the planned records only when something it shows changed, defined again only when a project is added or deleted, always Ok |
| `AGENT_SCHEDULER_ACCOUNTING`, `AGENT_SCHEDULER_CURRENT_SEMESTER`, `AGENT_SCHEDULER_ADD_SEMESTER`, `AGENT_SCHEDULER_SEMESTER_<name>`, `AGENT_SCHEDULER_DELETE_SEMESTER`, `AGENT_SCHEDULER_ADD_PROJECT`, `AGENT_SCHEDULER_PROJECT_<id>`, `AGENT_SCHEDULER_DELETE_PROJECT`, `AGENT_SCHEDULER_ADJUST` | the project time accounting, SCHEDULER.md "Project time accounting"; `BALANCED` of `AGENT_SCHEDULER_ADD_SEMESTER` and the allocation items of `AGENT_SCHEDULER_ADD_PROJECT` are restore-only like `STATUS` of `AGENT_SCHEDULER_ADD_TASK`; one `AGENT_SCHEDULER_SEMESTER_<name>` per semester (at most 64) and one `AGENT_SCHEDULER_PROJECT_<id>` per project (at most 256) with one item per semester |

Apart from one text property per stored task, which changes only with an edit of the task and the estimate of its text, and the one item per task of `AGENT_SCHEDULER_TASKS`, the number of properties and items does not depend on the number of tasks.

## 6. Persistence

### 6.1 Configuration

- The configuration file is `Scheduler_Agent.config` in the INDIGO configuration folder, with the usual profile and port suffixes, and everything in it is a saved property change (see [SCHEDULER.md, Persistence](SCHEDULER.md#persistence)). The history is not in it.
- It holds one `AGENT_SCHEDULER_ADD_TASK` change per stored task, in task ID order, with the text in `TASK` and the status in `STATUS`, for example `state=DONE runs=1 retries=0 measured=10 id=1 next_run=2`. A restored task keeps its ID unless another task has it, then it gets a new one.
- Before the tasks it holds `AGENT_SCHEDULER_ACCOUNTING` while it is `ENABLED`, one temporary `AGENT_SCHEDULER_ADD_SEMESTER` per semester in `START` order (`NAME`, `START`, `END` empty while open, and `BALANCED` `yes` only while its balances are written, so a restart does not write them again) and one temporary `AGENT_SCHEDULER_ADD_PROJECT` per project in ID order (`PROJECT`, `TITLE` only with a title, and one item per allocation named by the semester, `<hours> <runs> <adjusted>` in decimal hours, for example `2026B` = `20.000000 3.000000 0.250000`); the semesters come before the projects, so every allocation finds its semester. The dynamic `AGENT_SCHEDULER_SEMESTER_<name>` and `AGENT_SCHEDULER_PROJECT_<id>` are not saved. With the accounting not configured nothing of it is saved.
- The ID counters, the urgent counters and the safety state are saved in the restore-only text property `AGENT_SCHEDULER_RESTORE_STATE`, with the items:
  - `NEXT_TASK_ID` and `NEXT_EVENT_ID`, the next free task and event IDs;
  - `URGENT_DONE` and `URGENT_FAILED`, the urgent counters of `AGENT_SCHEDULER_STATE`; `CLEAR_HISTORY` resets them to 0;
  - `SAFETY`, `safe <ISO time>` or `unsafe <ISO time>`: the safety state at the save and the time of the latest unsafe report (used by `SAFE_DELAY` after a restart), empty when the conditions have never been unsafe;
- `AGENT_SCHEDULER_RESTORE_STATE` is used only to restore these values: it is published with empty values and client changes are rejected. The agent saves a temporary copy of it with every save, and the configuration restore replays it.
- **Load rule for IDs.** At load the next task ID is the largest of the saved counter, the highest ID of a stored task + 1 and the highest task ID in the log file + 1. The next event ID is the larger of the saved counter and the highest event ID in the log file + 1. The result does not depend on the order in which the changes are replayed. An ID that appears in the stored tasks or the log file is therefore never given again, even if the configuration was removed or reset. `CLEAR_HISTORY` starts an empty log but changes no counter, and the counters are saved with the clear, so the IDs given before the clear are not given again either; only clearing the history and also removing the configuration can give them again.

### 6.2 Log file

- **Location:** `<configuration file without extension>.history` beside the configuration of the selected profile, for example `~/.indigo/Scheduler_Agent.history`, so every profile has its own log.
- **Format:** the first line is `# ` followed by the header of section 4; then one row per finished record, each ended by a line feed. A log of an earlier version keeps its header line and rows; the first row appended by a version with another header is preceded by a line `# ` with the current header. Every row has the columns of the nearest header line above it.
- **Writing:**
  - A row is appended and flushed when a record ends. It is never rewritten, and `AGENT_SCHEDULER_HISTORY_LENGTH` does not limit the file: the log keeps every row.
  - At a clean shutdown a run still in progress is written as `ABORTED` with the reason `agent stopped`, and an active event as `ENDED`, both at the time of the shutdown. A run lost in a crash leaves no row.
  - A last line without a line feed, left by a crash, is ended before the next row, so it stays an invalid line that the readers ignore.
- **Reading:** at every configuration load the agent reads the newest rows of the history length from the end of the file into the store, and the highest task and event IDs of the whole file for the load rule. A last line without a line feed and lines that are no valid rows are ignored. The columns of a row are found by the nearest header line above it. CRLF line ends, as an editor may save them, are read as line feeds, in header lines and rows alike.
- **Layouts:** a row of the other layout than that of the last header line, the accounting layout or the base one, is preceded by the header line of its layout, so each switch of the accounting adds one header line.
- **Clearing:** `CLEAR_HISTORY` renames the file to `<log file>.<YYYYMMDD-HHMMSS>`, the time in UTC, for example `Scheduler_Agent.history.20261230-205000`, with `-1`, `-2` and so on added when the name is taken, and creates it again with only the header line of the current layout. The update message names the kept file. The agent never reads or deletes a kept file. A file without rows is not kept, only created again. When the file cannot be renamed or created again, the clear is refused with Alert and the history and its log are kept.
- **Size:** about 200 bytes per run; 30 runs per night make about 2 MB per year, until `CLEAR_HISTORY` starts a new file.
- **Portability:** the file is written and read only through the portable `indigo_uni_*` functions.

## 7. Limits

| Limit | Value | Effect |
|---|---|---|
| Tasks | 1024, counting hook tasks and pending one-off urgent tasks | an upload beyond it is refused with `Task rejected: at most 1024 tasks can be stored`, an urgent submission with `Urgent task rejected: too many tasks` |
| Task text | 16 KiB | a longer text is refused |
| Task name | 40 bytes | a longer name is a header error |
| Task IDs | 1 to 2147483646 | once used up, `ADD_TASK` and `URGENT_TASK` are refused |
| Runs of a plan | 256 | a task that could still start after a plan cut off by the limit is `unplanned` with `the plan holds at most 256 runs` |
| Runs of a `VISIBILITY` plan | 64, and 24 hours from the first possible start to the end of the plan | beyond it the `COMPACT` plan is used, with a message once a night |
| History length | 1 to 1024, default 256 | the history and the timeline show at most this many finished records; the log keeps all |
| Timeline window | −1 to 8760 hours, default 16 | section 5.4 |
| Reason | 511 bytes | longer reasons are cut without splitting a UTF-8 sequence |

At 1024 tasks:

| Area | At 1024 tasks |
|---|---|
| Properties | one per stored task, changed only by edits; the rest constant |
| Enumeration at connect | all task texts: about 1–2 MB with typical texts, at most 16 MiB |
| `AGENT_SCHEDULER_TASKS` update | about 150 bytes per row; a pass publishes it only when a row or its state changed, and defines it again only on an add or a delete |
| Memory | the task table, the task properties and `AGENT_SCHEDULER_TASKS` about 8 MB; about 25 KB of sky data more per task that needs it: an enabled task with `@target` or `@twilight` that is not finished, a task that serves a hook and the task of the current run ([SCHEDULER.md, Task limit](SCHEDULER.md#task-limit)) |
| Configuration | up to about 17 MiB with 16 KiB task texts, 1–2 MiB with typical texts; the restore takes at least 1 ms per saved property, and the agent runs one scheduler pass after the restore instead of one per restored task |

## 8. Decisions

The owner decided these points of the original design:

1. **Property names.** `AGENT_SCHEDULER_PLAN` and `AGENT_SCHEDULER_TIMELINE` kept their names and became text properties. The agent was not released before, so no compatibility layer for the old formats exists.
2. **History in the property.** `AGENT_SCHEDULER_HISTORY` shows the newest `AGENT_SCHEDULER_HISTORY_LENGTH` runs and events, default 256, maximum 1024, not a number of nights. The log file is never trimmed and keeps every row. There is no history query property: the full history is the log file.
3. **Event kinds.** `hold` and `stopped`, and the instantaneous `semester`, `allocation`, `adjust` and `balance` of the project time accounting; agent restarts are not events.
4. **Plan times.** Full ISO times in all three run views, so one parser reads them.
5. **Order of the views.** `AGENT_SCHEDULER_HISTORY` and `AGENT_SCHEDULER_TIMELINE` are oldest first; the timeline continues below the newest finished run with the running run and then the planned runs. The timeline also lists the active event, with `END` equal to `START` until it ends.
6. **Timeline window.** One item, `HOURS`; a record belongs to the window while its end falls in it.
7. **Clearing.** `CLEAR_HISTORY` renames the log file with the time, starts a new one with its header line, and keeps the ID counters.
8. **Task list state.** `AGENT_SCHEDULER_TASKS` is Busy while a task or a hook runs.
9. **Restore.** During the configuration restore of a stopped scheduler with no run going on the agent runs no pass; it runs one pass when the restore ends. While the scheduler is started or a run goes on, every pass runs during the restore as at any other time. The result of a duration estimate is taken as soon as it arrives.
10. **Conditional columns.** The `PROJECT` column of the task list and the `PROJECT` and `CHARGE` columns of the history exist only while the project time accounting is on, so that with it off every view, the log and the configuration are as before; the plan and the timeline never have them.

## 9. Open point

**Task texts as files.** The task texts stay in the configuration. Storing them as files `<config>.tasks/<id>.js`, with only the status in the configuration, remains open until the load time of a configuration with 1024 tasks has been measured on a Raspberry Pi. Either way the agent keeps every task text byte for byte as the client uploaded it.
