# Scheduler Agent: task and run identities, views as text tables

Status: implemented. It describes the change of the Scheduler Agent in four steps; the current behaviour is described in [SCHEDULER.md](SCHEDULER.md). Implemented: step 1, the task, run and event IDs of section 2, `AGENT_SCHEDULER_TASK_<id>` (5.2), the removal of `MOVE_UP` and `MOVE_DOWN`, the commands and hooks by `#<id>` (5.7), and `AGENT_SCHEDULER_RESTORE_STATE` with the `STATUS` fields; step 2, the record store of section 3 with the finished records, the running run and the `hold` and `stopped` events, the row format of section 4, `AGENT_SCHEDULER_HISTORY` with `HEADER` and the window of `NIGHTS` (5.5), `AGENT_SCHEDULER_HISTORY_QUERY` and `AGENT_SCHEDULER_HISTORY_RESULT` (5.6), the load rule of 6.1 with the log file, and the log file of 6.2; `AGENT_SCHEDULER_RESTORE_HISTORY` is removed; step 3, the planned records, `publish_views()`, `AGENT_SCHEDULER_TASKS` (5.1), which replaces `AGENT_SCHEDULER_TASK_STATE`, the text properties `AGENT_SCHEDULER_PLAN` and `AGENT_SCHEDULER_TIMELINE` (5.3, 5.4), which replace the light lists, and `CURRENT` with the run ID (5.7); step 4, the task limit of 1024 of section 7, with the sky data only for the tasks that need it ([SCHEDULER.md, Task limit](SCHEDULER.md#task-limit)). Open decision 4 stays open: the task texts stay in the configuration until the load time has been measured on a Raspberry Pi. Decided in step 3: the timeline lists the active event (`ACTIVE`, `END` equal to `START` until it ends) beside the running run; `AGENT_SCHEDULER_TASKS` is Busy while a task or a hook runs; a record belongs to the history window when its end falls in it. Dropped by the owner on 2026-12-03: `AGENT_SCHEDULER_HISTORY_QUERY` and `AGENT_SCHEDULER_HISTORY_RESULT` (5.6) and the `NIGHTS` item of `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW` with the history window of nights (5.5); instead `AGENT_SCHEDULER_HISTORY` shows the newest `AGENT_SCHEDULER_HISTORY_LENGTH` entries, default 256, while the log file keeps every row, and `CLEAR_HISTORY` empties the log without a renamed copy, see [SCHEDULER.md, Run history](SCHEDULER.md#run-history) and [History log](SCHEDULER.md#history-log). The text below keeps the original design.

## 1. Goals

- The agent publishes ready views: the task list with the attributes of every task, the plan, the timeline and the history. A client never searches or merges lists to build a view.
- Every view is readable by a person in a generic client and with `indigo_prop_tool get -f`.
- History is a log of runs. It survives the deletion or renaming of a task.
- Tasks and runs have stable identities that people can read, that link the views to each other and to the frames on disk.
- Apart from one text property per task, which changes only when the task is edited, the number of properties does not depend on the number of tasks, so that the task limit can be raised from 128 to 1024.
- The behaviour of scheduling, selection, COMPACT and VISIBILITY does not change.

Two ideas are taken from the Planner Agent:

1. **One source of truth.** The agent keeps all runs, finished, running and planned, in one internal record store. The run views come from the record store and the task list from the task table; all are built by the same function at the end of each pass, so they cannot contradict each other.
2. **Strict ISO 8601 UTC times** (`2026-12-01T18:02:15Z`) in every view and in the log. They remain readable, and every language parses them without ambiguity.

## 2. Identities

### 2.1 Task ID

- A positive integer assigned by the agent when a task is added (`ADD_TASK`, `URGENT_TASK`). It is written `#42` in the views and `42` as an item name.
- It is never reused, also after a delete, `DELETE_ALL` or `CLEAR_HISTORY`, while the configuration is kept. The next free ID is a counter saved with the configuration; at load it never falls below an ID already in use (section 6.1).
- It never changes. A rename keeps the ID, so the history stays linked.
- The name stays the display name taken from `@task`, 1–40 bytes. Names stay unique among stored and urgent tasks, compared without regard to case, as now; `|` and control characters remain refused in names, as now. A name starting with `#` is refused, so `#<n>` in a command always means a task ID.
- Commands accept `#42` or the name wherever they accept a task today, so existing clients keep working with names.
- **The task text is never changed by the agent.** It is stored and returned byte for byte as the client uploaded it. The ID is not written into the text; it is the number in the name of the task's property, `AGENT_SCHEDULER_TASK_42` (section 5.2), and it appears in the task list and in the saved status. A task copied to another agent or profile therefore carries no ID and simply gets a new one there.
- **The ID is also the tie order.** Where the score, or the value of a VISIBILITY plan, ties, the task with the lower ID wins, that is the older task. `MOVE_UP` and `MOVE_DOWN` are removed: a preference between tasks is expressed by the priority level (0–100 within a class).

### 2.2 Run ID

- `#<task ID>.<run number>`, for example `#42.3`. The run number counts every start of the task, also failed, preempted, aborted and unsafe runs (runs aborted by the unsafe hold) and hook runs. It starts at 1, is saved with the task and is never reused.
- A run gets its number when it starts. A planned run shows the number it will get if it is the next run of its task to start (`#42.4`); when the plan changes, the number goes to whichever run of that task starts next. The history therefore has no gaps.
- The progress towards `@repeat` is a separate column (`REPEAT 2/3`), because a retried run has a new run ID but counts towards the same repeat.
- `SCHRUN` in the FITS headers becomes the run ID (`#42.3`), and `SCHTASK` stays the name. Every frame leads to exactly one history line.
- A run lost in a crash is the exception: it has no history line, its frames lead to none, and its run number may be given again, because the start of a run is not saved (section 6.2).

### 2.3 Event ID

- `E<n>`, for example `E17`, from a counter saved with the configuration, never reused while the configuration is kept; at load the counter follows the same rule as the task ID (section 6.1).
- Events are periods without task work that explain gaps in the timeline: `hold` (the unsafe hold, from its start to its end) and `stopped` (from `STOP`, `ABORT` or the automatic stop to the next `START`).

## 3. Record store, the single source of truth

The agent keeps one array of records:

| Field | Meaning |
|---|---|
| `id` | run ID or event ID |
| `task` | task ID, 0 for an event |
| `name` | task name when the record was created; it is not updated by a rename |
| `kind` | `task`, `urgent`, `hook`, `hold`, `stopped` |
| `priority` | the priority column, as now: `normal 50`, `urgent`, `hook night end` |
| `night` | date of the evening on which the record's night started |
| `start`, `end` | UTC seconds; `end` is the expected end while `PLANNED` or `RUNNING` |
| `state` | `PLANNED`, `RUNNING`, `SUCCEEDED`, `FAILED`, `PREEMPTED`, `ABORTED`, `UNSAFE`; for events `ACTIVE`, `ENDED` |
| `repeat` | `<done>/<repeat>` when the record was made, `-` for hooks and events |
| `quality` | the run quality of the strategies: expected for a planned run, achieved for a finished one; `-` without `@target` |
| `reason` | as the reason column today |

- **Finished records** are kept for the history window, loaded from the log file at startup, and appended to the log file when they end.
- **The running record** is created at the start of a run or event.
- **Planned records** are replaced as a whole by every new plan.

`publish_views()` runs once at the end of a pass. It builds the three run views (plan, timeline, history) from the store and the task list from the tasks, and publishes those that changed, in a fixed order. No other code writes view text.

## 4. Row format

The plan, the timeline and the history share one row format, so their lines line up and one parser reads all three:

```text
NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | REASON
```

- Columns are separated by ` | `. Empty columns are `-`.
- `REASON` is always the last column. A parser splits a line into as many columns as the header has, and the last column takes the rest, so a reason may contain `|`.
- Times are `YYYY-MM-DDTHH:MM:SSZ`. `NIGHT` is `YYYY-MM-DD`.
- Lines are separated by a line feed, with none after the last.
- The `HEADER` item gives the column names. New columns are only ever added before `REASON`, and a client finds columns by name in the header.

Example rows:

```text
2026-12-01 | 2026-12-01T18:02:00Z | 2026-12-01T18:49:12Z | #12.1 | M31 | task | normal 50 | SUCCEEDED | 1/3 | 91% | -
2026-12-01 | 2026-12-01T19:05:00Z | 2026-12-01T19:40:31Z | #42.1 | Orion Nebula | task | high 50 | UNSAFE | 0/2 | 87% | the unsafe hold aborted the run
2026-12-01 | 2026-12-01T19:40:31Z | 2026-12-01T20:15:02Z | E17 | - | hold | - | ENDED | - | - | clouds
2026-12-01 | 2026-12-01T20:15:02Z | 2026-12-01T21:46:00Z | #42.2 | Orion Nebula | task | high 50 | RUNNING | 0/2 | 89% | -
2026-12-01 | 2026-12-01T21:55:00Z | 2026-12-01T22:40:00Z | #12.2 | M31 | task | normal 50 | PLANNED | 1/3 | 92% | meridian flip
```

## 5. Properties

### 5.1 Task list: `AGENT_SCHEDULER_TASKS` (text, read-only)

One item per row, because single rows change often while the set of tasks rarely does.

| Item | Value |
|---|---|
| `HEADER` | `ID \| NAME \| STATE \| FLAGS \| PRIORITY \| RUNS \| RETRIES \| DURATION \| NEXT \| LAST \| REASON` |
| `<task ID>`, one per task in ID order, label = task ID | one row |

```text
#7 | Refocus | QUEUED | hook | hook idle | - | - | 0h05 set | - | #7.4 SUCCEEDED | -
#12 | M31 | WAITING | - | normal 50 | 1/3 | 2 | 0h45 measured | 2026-12-01T21:55:00Z | #12.1 SUCCEEDED | target below the altitude limit
#42 | Orion Nebula | RUNNING | - | high 50 | 0/2 | 0 | 0h31 measured | - | #42.1 UNSAFE | -
#51 | NGC 7000 | QUEUED | disabled,unplanned | low 10 | 0/1 | 1 | 1h00 set | - | - | no time left tonight
```

- `STATE` is the state of the state machine only: `QUEUED`, `WAITING`, `RETRY`, `REPEAT`, `RUNNING`, `DONE`, `FAILED`, `EXPIRED`.
- `FLAGS` lists, separated by commas, the conditions that are not states and that today replace the state in the label: `disabled`, `script error`, `unreachable`, `hook`, `unplanned`; `-` for none. The state machine is unchanged, and a client sees both the state and why the task does not run.
- `RUNS` is `<done>/<repeat>`. `RETRIES` is the number of retries left. `DURATION` is as now.
- `NEXT` is the planned start of the task's next run, from the plan.
- `LAST` is the ID and result of its latest finished run.
- `REASON` is as the reason column today.
- Property state:
  - Alert while any task is `FAILED`, `EXPIRED`, `script error` or `unreachable`;
  - Busy while a task runs;
  - Ok otherwise.
- The property is defined again only when a task is added or deleted. Every other change is an update in place.

### 5.2 Task text: `AGENT_SCHEDULER_TASK_<id>` (text, read-write)

The task properties stay as they are today: one property per stored task, item `TASK`, group "Tasks", label equal to the task name. The only change is that `<id>` is the task ID instead of a slot number, so `AGENT_SCHEDULER_TASK_42` is task `#42`.

- **Read:** a client reads the property. `TASK` holds the text exactly as uploaded.
- **Edit:** a client writes `TASK`. The new text replaces the old one unchanged, and the ID stays. A rename through `@task` changes the label, so the property is defined again under the same name.
- **Add:** after `ADD_TASK` the agent defines the new property and reports `Task #43 'M31' added`. If two clients add tasks at once, each finds its own by name, because names are unique.
- **Delete:** deleting a task deletes its property. An ID never returns for another task, so a client may cache tasks by property name.
- **Cost:** the number of properties grows with the number of tasks, but a task property changes only when the task is edited. All the data that changes during the night is in `AGENT_SCHEDULER_TASKS`. The cost is the enumeration at connect: with 1024 tasks of 1–2 KB about 1–2 MB, at most 16 MiB with every text at the 16 KiB limit.

### 5.3 Plan: `AGENT_SCHEDULER_PLAN` (text, read-only)

The plan is replaced as a whole by every new plan, so its rows are one item, `ENTRIES`.

| Item | Value |
|---|---|
| `HEADER` | the row format of section 4 |
| `NIGHT` | `2026-12-01 \| dusk 2026-12-01T16:41:18Z \| dawn 2026-12-02T03:46:05Z \| plan end 2026-12-02T05:23:46Z` |
| `ENTRIES` | the running record, if any, then the planned records in start order |

It is updated in place and never defined again. A kept VISIBILITY plan is not sent again.

### 5.4 Timeline: `AGENT_SCHEDULER_TIMELINE` (text, read-only)

| Item | Value |
|---|---|
| `HEADER` | the row format |
| `ENTRIES` | the finished records within `TIMELINE_HISTORY_WINDOW.HOURS`, the running record, the planned records, in start order |

- Rows never overlap. The gaps between them are idle time and are not rows.
- It is updated in place and never defined again.

### 5.5 History: `AGENT_SCHEDULER_HISTORY` (text, read-only)

| Item | Value |
|---|---|
| `HEADER` | the row format |
| `ENTRIES` | the finished records of the last `HISTORY_WINDOW.NIGHTS` nights, oldest first |

- It is updated in place when a record ends.
- A client that follows the log appends the lines that come after the last line it has. When the line it remembers is gone (after `CLEAR_HISTORY`), it reloads `ENTRIES`.

### 5.6 History query: `AGENT_SCHEDULER_HISTORY_QUERY` (text, read-write)

Items `FROM` (date or time), `TO` (date or time), `TASK` (`#42`, a name, or empty for all).

The answer is `AGENT_SCHEDULER_HISTORY_RESULT` (text, read-only): `HEADER` and `ENTRIES`, read from the log file. It holds at most 10 000 lines; when more match, it ends with the oldest lines missing and the property is Alert with a message.

### 5.7 Changes to other properties

| Property | Change |
|---|---|
| `AGENT_SCHEDULER_TASK_<n>` | unchanged, except that `<n>` is the task ID |
| `AGENT_SCHEDULER_TASK_STATE` | removed, replaced by `AGENT_SCHEDULER_TASKS` |
| `AGENT_SCHEDULER_TASK_NAME`, `AGENT_SCHEDULER_DELETE_TASK` | accept `#42` or a name |
| `AGENT_SCHEDULER_TASK_COMMAND` | `MOVE_UP` and `MOVE_DOWN` removed; ties are broken by the task ID |
| `AGENT_SCHEDULER_PLAN`, `AGENT_SCHEDULER_TIMELINE` | light lists become text properties with the same names |
| `AGENT_SCHEDULER_HISTORY` | gets `HEADER`; `ENTRIES` holds the window instead of the last 200 lines |
| `AGENT_SCHEDULER_RESTORE_HISTORY` | removed: the history comes from the log file |
| `AGENT_SCHEDULER_RESTORE_STATE` | new, restore-only: the ID counters, the urgent counters and the safety state, saved in the configuration and replayed at load (it takes over the `#urgent` and `#safety` lines of `AGENT_SCHEDULER_RESTORE_HISTORY`) |
| `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW` | gets a second item, `NIGHTS`, the history window, default 7 |
| `AGENT_SCHEDULER_CURRENT` | `CURRENT` shows the run ID and name, `#42.2 Orion Nebula` |
| `AGENT_SCHEDULER_STATE`, settings, hooks, control | unchanged; hooks accept `#42` or a name |

Apart from one text property per task, which changes only when the task is edited, the number of properties no longer depends on the number of tasks.

## 6. Persistence

### 6.1 Configuration

- The configuration keeps one `ADD_TASK` change per task. `STATUS` gains `id=42 next_run=4`.
- The configuration file stays `Scheduler_Agent.config`, and everything in it is a saved property change (see [SCHEDULER.md, Persistence](SCHEDULER.md#persistence)).
- The ID counters, the urgent counters and the safety state are saved in a new restore-only text property, `AGENT_SCHEDULER_RESTORE_STATE`, with the items:
  - `NEXT_TASK_ID` and `NEXT_EVENT_ID`, the next free task and event IDs;
  - `URGENT_DONE` and `URGENT_FAILED`, the urgent counters of `AGENT_SCHEDULER_STATE`; `CLEAR_HISTORY` resets them to 0, as today;
  - `SAFETY`, `safe <ISO time>` or `unsafe <ISO time>`: the safety state and the time of the latest unsafe report (used by `SAFE_DELAY` after a restart).
- `AGENT_SCHEDULER_RESTORE_STATE` is used only to restore these values, the same way as `AGENT_SCHEDULER_RESTORE_HISTORY` today: it is published with empty values and client changes are rejected; the agent saves a temporary copy whenever one of the values changes (adding a task already triggers a save), and the configuration restore replays it.
- **Load rule for IDs.** At load the next task ID is the largest of the saved counter, the highest ID of a stored task + 1 and the highest task ID in the log file + 1. The next event ID is the larger of the saved counter and the highest event ID in the log file + 1. An ID that appears in the stored tasks or the current log file is therefore never given again, even if the configuration was removed or reset. The load rule reads only the current log file, not the copies that `CLEAR_HISTORY` renames (section 6.2): clearing the history and also removing the configuration can give IDs from before the clear again.
- The task history no longer goes into the configuration.

### 6.2 Log file

- **Location:** `<configuration file without extension>.history` beside the configuration of the profile, so every profile has its own log.
- **Format:** the first line is `# ` followed by the header; then one row per finished record, in the format of section 4.
- **Writing:**
  - A row is appended and flushed when a record ends. It is never rewritten.
  - An event that is still active at shutdown is written as ended at the time of the shutdown.
  - A run still in progress when the agent shuts down is written as `ABORTED` with the reason `agent stopped` at the time of the shutdown. A run lost in a crash leaves no history line.
  - `CLEAR_HISTORY` renames the file to `.history.<timestamp>` and starts a new one. Nothing is deleted.
- **Reading at startup:** only the history window is read, from the end of the file. A last line without a line feed, left by a crash, is ignored.
- **Size:** about 200 bytes per run. 30 runs per night make about 2 MB per year.

## 7. Up to 1024 tasks

This is a separate step after sections 2–6.

| Area | At 1024 tasks | Measure |
|---|---|---|
| Properties | one per task, changed only by edits; the rest constant | sections 5.1–5.2 |
| Enumeration at connect | all task texts: about 1–2 MB with typical texts, at most 16 MiB | none; measure with real task sets |
| `AGENT_SCHEDULER_TASKS` update | about 150 bytes per row, about 150 KB per update | at most one update per pass; a pass changes it only when a row changes |
| Memory | about 26 KB of sky data per task (13.9 KB target grid, 11.6 KB points): about 26 MB | build the sky data only for enabled tasks with `@target` (or `@twilight`, whose table of failing points needs it) that are not finished, for tasks that serve a hook and for the task of the current run |
| Hourly sky rebuild | about 0.1 ms per task: about 0.1 s | none |
| Configuration | up to 16 MiB with 16 KiB task texts | measure loading on a Raspberry Pi; if it is too slow, store the task texts as files `<config>.tasks/<id>.js` and keep only the status in the configuration |
| VISIBILITY | unchanged: more than 64 runs fall back to COMPACT | none |
| Fixed arrays of `MAX_TASKS` | labels and buffers of 512 bytes per task today | removed with the light lists |

## 8. Implementation steps

1. Record store, `publish_views()`, task, run and event IDs, the row format, `AGENT_SCHEDULER_TASK_<id>`, the removal of `MOVE_UP` and `MOVE_DOWN`, and the new `TASKS`, `PLAN`, `TIMELINE` and `HISTORY` properties. Also `indigo_names.h`, `PROPERTIES.md`, `SCHEDULER.md`, the scheduler guide and the client side of `indigo_prop_tool` examples.
2. Log file, history window, and `HISTORY_QUERY`.
3. `MAX_TASKS` 1024, the sky data only for active tasks, and the measurement of the configuration size.

Tests for each step:
- IDs never reused after delete, `DELETE_ALL` and restart;
- run numbers for failed, preempted and hook runs;
- a planned run's number moving to the run that starts;
- rows parsed back from every view;
- views consistent within a pass;
- the history surviving a delete and a rename;
- the log file after a simulated crash;
- the number of redefinitions of `AGENT_SCHEDULER_TASKS` (only add and delete);
- ties broken by the lower ID;
- the next task and event IDs after a restart with the configuration removed, taken from the log file;
- the text of `AGENT_SCHEDULER_TASK_<id>` identical, byte for byte, to the uploaded text after add, edit and restart.

## 9. Open decisions

1. **Property names:** keep `AGENT_SCHEDULER_PLAN` and `AGENT_SCHEDULER_TIMELINE` with the new type, or use new names so that old clients fail visibly instead of receiving a different type. Proposed: keep the names, because the API changes in one release anyway.
2. **History window in the property:** the last N nights (proposed, default 7) or the last N runs.
3. **Event kinds:** `hold` and `stopped` only (proposed), or also agent restarts.
4. **Task texts as files** at 1024 tasks: decided by the measurement in step 3.
5. **Plan times:** full ISO times as in the other views (proposed, one parser for all three), or `HH:MM` with the date from `NIGHT`.
