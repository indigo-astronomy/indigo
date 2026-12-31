# Design: ending a semester, closing balances and a queued next semester (Scheduler Agent)

Ticket e6e132d4-1407-40b8-bcb7-d080de6f2c39, revision 2. It follows the accounting design (archive `a92858f4-...`/design.md) and the web UI design (archive `59476bd9-...`/design.md). Line numbers refer to the ticket worktree at `38d8998b3`.

Revision 1 was returned by the owner (2026-12-29). The owner asked for a queued next semester with its own quotas. The owner's scenario:
- the current semester runs to Jan 15;
- in December the owner defines the next semester, starting Jan 16, with its own quotas;
- the current semester runs on unchanged to its END and then closes by itself: the closing balances are written under its own name, and a task that is running at END finishes and is charged first;
- then the agent switches to the queued semester. NAME, START and END become the queued ones, and the queued quotas replace the current ones. A project without a queued quota keeps its quota, a project named only in the queue is created, and USED becomes 0 for every project.

Closing at END is therefore automatic (old Q5).

What changed from revision 1:

| Kept | Reworked or new |
|---|---|
| `END` item of `AGENT_SCHEDULER_SEMESTER_COMMAND` | The closing is driven by END itself, not only by the `END` command. One rule covers both (2.2) |
| `end` and `balance` record kinds and their row format | The PENDING state is gone. The closing is due whenever END has passed and the semester is not closed, and it is written once no task run is in progress (2.1) |
| A running task finishes and is charged before the balances | A queued next semester in `AGENT_SCHEDULER_SEMESTER` (`NEXT_NAME`, `NEXT_START`, `NEXT_END`) (3.1) |
| `RESET` writes the closing rows first | Queued quotas through a new `NEXT_QUOTA` item of `AGENT_SCHEDULER_PROJECT` (3.2) |
| `AGENT_SCHEDULER_NEW_SEMESTER` for an immediate switch | The automatic switch at END (2.3) |
| | A `NEXT` column in `AGENT_SCHEDULER_PROJECTS` while a semester is queued (3.4) |
| | The web UI shows the queued semester and the next quotas (6) |

## 1. Summary of the decisions

| Topic | Decision |
|---|---|
| Queued semester | Three new items of `AGENT_SCHEDULER_SEMESTER`: `NEXT_NAME`, `NEXT_START`, `NEXT_END`. At most one queued semester. It needs a name and a START. Refusals: the current semester has no END, or the queued START is before the current END (overlap). Cancel by sending the three items empty. Saved with the semester, and only the three current items are saved while nothing is queued (3.1, 5) |
| Queued quotas | A new item `NEXT_QUOTA` of `AGENT_SCHEDULER_PROJECT`, in hours. `-` removes it and empty keeps it. It is accepted only while a semester is queued. It may name a project that does not exist yet (a "next-only" project). Kept in a separate table of the accounting, so that the start rule and the charges never see them. The current projects plus the next-only projects are at most 256 (3.2) |
| Closing | Due when END is set and has passed and the semester is not closed. While the accounting is on, it is written at the first pass in which no task run is in progress. That pass may be the one at END, or the one right after the running task has ended and been charged. While the accounting is off it waits, unless an `END` command asks for it. It writes one `end` event and one `balance` row per project (2.2, 4) |
| Switch | Right after the closing, in the same call, when a semester is queued: the queued NAME/START/END and quotas are applied, USED becomes 0, next-only projects are created, the queue is emptied and a `semester` event is written. The plan is computed again in the same pass (2.3) |
| `END` command | Sets END to now when END is empty or after now, then runs the closing and the switch at once when no task run is in progress, in both accounting modes. With a task running and the accounting on, the closing follows when that run ends (2.4) |
| `RESET` | As in revision 1: it writes the closing block first when the semester has begun and is not closed. It keeps the queue (2.5) |
| `NEW_SEMESTER` | As in revision 1 (close now, set, reset, in one request). Refused when the new semester would overlap the queued one; otherwise the queue is kept (2.6) |
| `DELETE_PROJECT` | Deletes the project together with its queued quota. A next-only project is deleted from the queue (3.3) |
| Closed state | `semester_closed` in private data. It is saved as `RESTORE_STATE.SEMESTER_CLOSED` = `yes` only while it is true, so the configuration does not change while it is unused (5) |
| Plan | The plan does not place runs of the queued semester. Runs that would cross END stay unplanned with the existing reason. The switch makes the plan be computed again at once (2.7) |
| Page | Under the current semester line: the queued semester, or a Queue next semester... button. The queued one has Change... and Cancel. In the Projects table, a Next column while a semester is queued, and next-only projects as rows with STATE `next`. A Next quota field in the project dialog. The End semester button and the New semester... dialog from revision 1 stay. History titles and icons for `end` and `balance` (6) |
| Version | `DRIVER_VERSION` `0x03000065` becomes `0x03000066` (`indigo_agent_scheduler.c:28`) |

## 2. Agent behaviour

### 2.1 State

`scheduler_private_data` gains `bool semester_closed` (`internal.h`, next to `semester_state`, line 331). It is true from the moment the closing block of the current semester has been written until a new semester begins: a switch, `RESET` or `NEW_SEMESTER`.

A "task run in progress" is the condition `RESET` already uses: `phase != RUN_IDLE && kind == RUN_TASK && current >= 0` (`commands.c:1070`). It becomes the helper `task_run_in_progress(device)` (`internal.h`/`exec.c`). A running hook never holds back a closing.

Revision 1 needed a PENDING state, because only the `END` command closed a semester. Now "END passed and not closed" means that the closing is due. That condition is derived from the semester itself, so there is nothing more to save, and a restart in the middle of it needs no special case: the first pass after the restore writes the block (2.2).

### 2.2 The closing: `close_semester(device, time_t ended)` and when it runs

`close_semester()` (in `commands.c`, next to the other accounting requests) writes the block, sets `semester_closed`, and calls `schedule_save_now()`. The block:
1. `write_event(device, RECORD_KIND_END, "", false, 0, reason)`, with the reason `semester '<name>' ended at <ISO ended>, balances of <n> projects follow`.
2. For each current project, in `scheduler_accounting_order()` order, one `write_event(device, RECORD_KIND_BALANCE, project->name, false, 0, reason)`. The reason is built by a new pure function `scheduler_accounting_balance_text()` (accounting.c), for example `project 'M31 survey' semester '2026B' closed: quota 20h00, used 21h00, remaining -1h00`. The values are in the XhMM form of `AGENT_SCHEDULER_PROJECTS`, REMAINING may be negative, and the end can be parsed with `/quota (-?\d+h\d\d), used (-?\d+h\d\d), remaining (-?\d+h\d\d)$/`.

Next-only projects get no `balance` row: they had no quota in the closing semester. With no project, only the `end` event is written.

**The boundary step.** A new function `semester_boundary(device, now, bool requested)` in `exec.c` is called from `step_accounting()` (`exec.c:1900`) at every pass, and from the `END` command (2.4). It does, in this order:

| # | Condition | Action |
|---|---|---|
| 1 | a configuration restore is going on (`PRIVATE_DATA->restore != RESTORE_NONE`, read under `command_mutex` as in `tell_missing_defaults()`, `exec.c:1398`) | nothing. Passes run during a restore while the scheduler is started (`restore_holds_passes()`, `exec.c:2008`), and the queue or the closed flag may not be replayed yet |
| 2 | not `requested` and the accounting is off | nothing (Q-A) |
| 3 | END is empty, or END > now | nothing |
| 4 | a task run is in progress, and the accounting is on | nothing yet. The run is charged when it ends (`charge_run()` does not look at END, `exec.c:701`), and the next pass, at most `TICK_INTERVAL` (0.5 s, `internal.h:70`) later, comes back here. With the accounting off no run is charged, so there is nothing to wait for |
| 5 | not `semester_closed` | `close_semester(device, END)` |
| 6 | a semester is queued | `switch_semester(device)` (2.3), then back to 3 once: a queued semester whose own END has already passed (an agent that was down for a long time) is closed in the same call. There is only one queue, so this ends |

Nothing else changes in `step_accounting()`. Its `semester_state` and `check_at_start()` logic stays, so a check is already scheduled for the second before END (`exec.c:1908`). `semester_boundary()` runs first in that step, so the `semester_state` computed after it sees the new semester.

The run's row comes first in the history, because `finish_task()` and `finish_stopped_run()` write it when the run ends, and the block follows at the next pass. Rows in order:
1. `#12.3` SUCCEEDED with its CHARGE;
2. `end`;
3. the `balance` rows;
4. `semester` (when a switch follows).

**No new task starts in the gap.** After END, the start rule defers every accounted task with `semester ended` (`accounting.c:121`), so no new task run can begin between END and the closing. A paused run keeps the closing waiting until the run ends or is aborted. This is documented.

**Messages.** The closing sends `indigo_send_message(device, NULL, "Semester '<name>' ended at <ISO>, the balances of <n> projects were written")`, unless a switch follows. In that case one message covers both (2.3).

### 2.3 The switch: `switch_semester(device)`

It is called only from `semester_boundary()`, after a closing (`semester_closed` true). The pure part is `scheduler_accounting_switch(acc, int *replaced, int *added)` in accounting.c. It returns the number of projects:
1. For each entry of the queued quota table: a current project of that name gets the queued quota (counted in `replaced`). Otherwise a new project is created with that quota (counted in `added`). This cannot fail, because the limit of 3.2 keeps the union at 256 or fewer. The code still checks it: an entry without room is reported with the message `Project '<name>' of semester '<new>' was not created: at most 256 projects`.
2. `USED = 0` for every project.
3. `semester_name`/`start`/`end` = the queued values. The queue and the queued quota table are emptied. `generation` is raised, because projects were added and the `PROJECTS` layout changes (3.4).

Then `commands.c`/`exec.c`:
- `semester_closed = false`.
- `AGENT_SCHEDULER_SEMESTER` is updated with all six items (NEXT_* now empty), without a message.
- `write_event(device, RECORD_KIND_SEMESTER, "", false, 0, reason)`, with the reason `semester '<new>' follows '<old>', <START> to <END|open>, used time of <n> projects cleared, <q> quotas replaced, <a> projects added`. The kind is unchanged, so the page and the history project filter treat it like a `RESET` event.
- The message `Semester '<old>' closed, the balances of <m> projects were written; semester '<new>' <START> to <END|open> follows, <q> quotas replaced, <a> projects added, the used time of <n> projects was cleared`.
- `schedule_save_now()`, `semester_state = 0`, and `accounting_changed()`. That sets `dirty`, `plan_dirty` and `plan_changed` (`commands.c:994`). The pass that runs the step computes the plan again (`exec.c:1992`), and its `step_idle` already decides with the new semester.

A queued START later than the old END (a gap) is allowed. After the switch the semester "starts at <ISO>", and tasks are deferred with `semester starts at ...` until then. `check_at_start()` schedules the check for START (`exec.c:1906`).

### 2.4 `AGENT_SCHEDULER_SEMESTER_COMMAND.END`

The property gets a second item, as in revision 1: count 1 → 2, `INDIGO_AT_MOST_ONE_RULE` (`indigo_agent_scheduler.c:364-369`). The item is `END`, labelled "End the semester now", with the hint `warn_on_set:"End the semester now? No task of any project starts until the next semester";`. `semester_command()` (`commands.c:1060`) clears both items and dispatches.

| Condition | Result |
|---|---|
| `START` empty | Alert `Semester end refused: no semester start set` |
| `START` at or after now | Alert `Semester end refused: the semester starts at <ISO>` (`END = now` must stay after START) |
| closed and `END` not after now | Ok, nothing changes, `Semester '<name>' already ended at <ISO>` |
| END passed, not closed, task run in progress, accounting on | Ok, nothing changes, `Semester '<name>' ended at <ISO>, the balances are written when task '<task>' ends` |
| otherwise | accepted |

When accepted:
1. If END is empty or after now, `END = now` (pure `scheduler_accounting_end()`, as in revision 1). The queue stays valid: its START is at or after the old END, so it is also after the new one.
2. If the semester is closed and END was after now (an extended closed semester, see Q-D), `semester_closed = false`, so that this explicit request writes a new block.
3. `AGENT_SCHEDULER_SEMESTER` is updated without a message, then `semester_boundary(device, now, true)` runs.
4. The answer depends on what happened:
   - closed now and switched: the switch message (2.3);
   - closed now, nothing queued: `Semester '<name>' ended at <ISO>, the balances of <n> projects were written`;
   - waiting for a run: `Semester '<name>' ended at <ISO>, the balances are written when task '<task>' ends`. The switch, when one is queued, follows with the closing. The message adds `, then semester '<next>' follows`.
5. `schedule_save_now()`, `semester_state = 0`, `accounting_changed()`.

With the accounting off, the request is accepted (proposed default for old Q2), the block is written at once, and a queued semester follows at once. Revision 1's "pure helper" and its tests stay.

### 2.5 `RESET`

The refusals stay in this order (`commands.c:1069-1083`): a task running, END passed, no name. After they pass:
- if the semester is not closed and START is set and `<= now`, `close_semester(device, now)` runs;
- then the existing reset (`scheduler_accounting_reset()`, the `semester` event, the message), and `semester_closed = false`.

The queue is not touched. RESET never changes END, so the no-overlap rule still holds. A first setup (START empty or in the future) writes no block.

### 2.6 `AGENT_SCHEDULER_NEW_SEMESTER`

Kept from revision 1 (section 2.5 there): text, RW, not saved, items `NAME`, `START`, `END`, emptied after every request. It closes the current semester when that is due, sets the new values, sets USED to 0, and writes the `semester` event, all in one request. The queue adds one refusal, checked after the other validations:

| Condition | Alert |
|---|---|
| a semester is queued, and the new END is empty or after the queued START | `New semester refused: it overlaps the next semester '<next>' starting at <ISO>; change or cancel the next semester first` |

Without an overlap the queue is kept, and its quotas apply at the new END. NEW_SEMESTER does not apply the queued quotas. It is the immediate switch with the current quotas, which is what revision 1 defined. An immediate switch to the queued semester is the `END` command (2.4). See Q-B for whether NEW_SEMESTER is still needed.

### 2.7 Plans near the boundary

Today the plan gets one balance per account and `latest_end = acc->end` per task (`select.c:132-137`). Runs that would end after END are not planned, with the reason `semester ends at <ISO>, before the run can finish` (`publish.c:614-618`). This design keeps that rule: **no run of the queued semester is placed in a plan made before the switch**. The remaining night after END is therefore empty of accounted runs in a plan computed before END. The switch marks the plan dirty, and a new plan with the new semester, quotas and USED 0 is computed in the same pass (2.3).

Placing the next semester's runs would need a second account phase per task in the planner: the switch time, a second balance and a second latest end. That touches the COMPACT start rule (`plan.c:229-265`, `433`, `498`) and the VISIBILITY budget feasibility (`plan.c:1127-1160`, `indigo_scheduler_plan_account_full()` `plan.c:1731`). This is out of scope and proposed as a follow-up (Q-C).

The unplanned reason gets one clause while a semester is queued: `semester ends at <ISO>, before the run can finish; semester '<next>' follows at <ISO>`. This is the only change to the plan reasons (publish.c:617).

## 3. Properties

### 3.1 `AGENT_SCHEDULER_SEMESTER`: three new items

| Item | Label | Rule |
|---|---|---|
| `NEXT_NAME` | Next name | 0 to 40 bytes, no `\|` or control characters (as NAME), not equal to NAME without regard to ASCII case |
| `NEXT_START` | Next start (UTC, YYYY-MM-DDTHH:MM:SSZ) | `YYYY-MM-DDTHH:MM:SSZ` |
| `NEXT_END` | Next end (UTC, empty = open) | empty or `YYYY-MM-DDTHH:MM:SSZ`, after NEXT_START |

The three items empty means nothing is queued. Any of them set means a queue, which needs `NEXT_NAME` and `NEXT_START`.

**Why these are extra items and not a new property.** The no-overlap rule ties the current END to the queued START.
- In one property, a request that moves both (for example "extend the current semester by a week and shift the next one") is validated and applied atomically. With two properties, one of the two orders is always refused halfway.
- The existing rule "an item the request lacks keeps its value" (`commands.c:1024`) keeps every current client working. Today's page Save sends only NAME/START/END, and the queue stays.
- The switch is one update of one property, and the configuration stays one saved line.
- The cost is three more fields in the control panel's Semester group.

**Validation.** `scheduler_accounting_set_semester()` gets the three next texts and checks them on the merged values. Today's rules come first, then:

| Condition | Alert (`Semester rejected: ...`) |
|---|---|
| a NEXT item set, but NEXT_NAME or NEXT_START empty | `the next semester needs a name and a START` |
| NEXT_NAME breaks the name rules | as for NAME, with "next" |
| NEXT_NAME equals NAME | `the next semester needs a name other than '<name>'`: the balances are labelled by name |
| NEXT_START or NEXT_END not ISO, or NEXT_END ≤ NEXT_START | as for START/END, with "next" |
| a queue, and START empty | `the next semester needs a current semester with a START` |
| a queue, and END empty | `the next semester needs an END of the current semester` (the owner's "no END" case: an open semester never ends, so it never switches, Q-E) |
| a queue, and NEXT_START < END | `the next semester '<next>' starts at <ISO>, before the END <ISO> of '<name>'` |

NEXT_START equal to END is allowed. END is the first second outside the current semester (`accounting.c:124`: END passed when `end <= now`), and START is the first second inside the next one (`start <= now`). This rule also refuses a change of the current semester that would clear END, or move it after the queued START, while a queue exists.

None of these rules depend on now. A restore therefore accepts a queue whose dates have passed while the agent was down, and the first pass after the restore then closes and switches. A queued START in the past is likewise accepted: when the current END has passed too, the switch follows at the next pass.

**Cancel.** A request with the three NEXT items empty cancels the queue and discards the queued quota table. The message is `Next semester '<next>' cancelled, the next quotas of <k> projects were discarded`.

**Messages.** When a queue is set or changed: `Semester '<name>' <start> to <end|open>, then '<next>' <next start> to <next end|open>`. Otherwise today's message.

### 3.2 `AGENT_SCHEDULER_PROJECT.NEXT_QUOTA` and the queued quota table

- **Item.** A 6th item, `NEXT_QUOTA`, labelled "Quota of the next semester (h, empty = keep, - = none)". Count 5 → 6 (`indigo_agent_scheduler.c:371-379`). The items are emptied after every request as today (`commands.c:1107`).
- **Values.**
  - Empty: no change.
  - `-`: the queued quota is removed, and the project keeps its quota at the switch.
  - A number from 0 to `SCHEDULER_HOURS_LIMIT`, parsed like QUOTA: the queued quota.
- **Refusals**, after the existing QUOTA/ADJUST checks:
  - no queue: `Project '<name>' rejected: no next semester is queued`;
  - a number out of range: `Project '<name>' rejected: NEXT_QUOTA '<text>' is not a number of hours from 0 to 100000`.
- **New project or not.** A request for an unknown project with only NEXT_QUOTA creates a **next-only** project, not a current one. Today's "a new project needs a QUOTA" applies only when NEXT_QUOTA is empty. A request with QUOTA and NEXT_QUOTA for an unknown project creates both. An ADJUST for a next-only project is refused: `Project '<name>' rejected: it begins with the next semester, an ADJUST needs a current project`.
- **Storage.** In `scheduler_accounting` (accounting.h), a separate table: `bool next_set; char next_name[41]; time_t next_start, next_end;` and `scheduler_next_quota next_quotas[SCHEDULER_MAX_PROJECTS]` (`used`, `name[SCHEDULER_FITS_TEXT_SIZE]`, `quota`). Name matching is as in `scheduler_accounting_find()`, and a next-only name keeps its spelling. A separate table means `scheduler_accounting_find()`/`resolve()`, the start rule, the charges and the plan never see next-only projects. A task with `@project` of a next-only project stays `DEFERRED` with `project '<name>' is not known`. Its REASON gets `, it begins with semester '<next>'` (select.c reason building), so the owner sees why.
- **The 256 limit.** The current projects plus the next-only names (entries whose name is not a current project) are at most `SCHEDULER_MAX_PROJECTS`. It is checked when a current project is added (`scheduler_accounting_set()`) and when a next-only entry is added, both with `Project rejected: at most 256 projects, the next semester included`. The rows of `AGENT_SCHEDULER_PROJECTS` (1 + 256 items, `indigo_agent_scheduler.c:387`) and the switch can then never run out of room.
- **Pure functions** (accounting.c): `scheduler_accounting_set_next_quota(acc, name, has, quota, clear, error, size)`, `scheduler_accounting_find_next(acc, name)`, `scheduler_accounting_cancel_next(acc)` (returns the count), and the switch (2.3). Adding or removing a next-only entry raises `generation`, so `PROJECTS` is defined again (`publish.c:897`).
- **Messages.**
  - `Project '<name>' quota <q>, used <u>, next quota <n>`;
  - `Project '<name>' next quota <n>` (next-only);
  - `Project '<name>' keeps its quota in the next semester` (`-`).

### 3.3 `AGENT_SCHEDULER_DELETE_PROJECT`

- **A current project** is deleted together with its queued quota: `Project '<name>' deleted, also from the next semester` when it had one.
- **A next-only project** is removed from the queue: `Project '<name>' deleted from the next semester`.
- **To keep a project only for the next semester**, the owner deletes it and then sets its NEXT_QUOTA. This is documented.

### 3.4 `AGENT_SCHEDULER_PROJECTS`

- **While nothing is queued**, it is unchanged.
- **While a semester is queued**, HEADER becomes `PROJECT | QUOTA | USED | PLANNED | REMAINING | TASKS | STATE | NEXT` (`SCHEDULER_PROJECTS_NEXT_HEADER`).
  - Each current row gets NEXT, the queued quota in XhMM, or `-` when it keeps its quota.
  - The next-only projects follow in the same sorted order, merged by name: `Lunar 2027 | - | - | - | - | 2 | next | 10h00`. TASKS counts the tasks whose `@project` names them, hooks excluded. STATE is `next`.
- `scheduler_accounting_row()` gets the queued quota (or none). A new row function serves the next-only rows.
- A queue set or cancelled raises `generation` (3.2), so the property is defined again with the new header. That is the existing redefinition path (`publish.c:897-919`), used today for the project set.

## 4. Records and the history log

As in revision 1, section 3:
- `RECORD_KIND_END` and `RECORD_KIND_BALANCE` are added after `RECORD_KIND_ADJUST` (`records.h:59-67`), `RECORD_KIND_COUNT` 7 → 9, with the names `"end"` and `"balance"` (`records.c:66`).
- Both are instantaneous events: state `ENDED`, `START == END`, no task.
- The columns do not change, so both layouts and the header switching stay.
- `balance` carries PROJECT and CHARGE `-`, so that the CHARGE sum per semester stays its USED, with the values in REASON.
- An older agent drops these rows, as it drops `semester`/`adjust`.

The switch adds no new kind. Its `semester` event has the new reason of 2.3. A block has at most 257 rows.

## 5. Persistence

`save_config()` (`persist.c:30`), keeping "with nothing configured the file is as without the accounting" (`persist.c:47`):
- **`AGENT_SCHEDULER_SEMESTER`** is saved while any of its six items is set, at its place before the projects. While nothing is queued, a temporary 3-item copy is saved (NAME, START, END), built like the project lines (`persist.c:59-66`), so today's line stays byte for byte. While a semester is queued, all six items are saved. The restore replays it through `set_semester()` with `config_reader` before the projects, so the queue exists when the NEXT_QUOTA lines arrive.
- **Project lines** get the item `NEXT_QUOTA` only when that project has a queued quota. A next-only project is saved as a line with PROJECT and NEXT_QUOTA and nothing else (no QUOTA, no USED), which the restore turns back into a next-only entry (3.2). Today's lines are unchanged.
- **`AGENT_SCHEDULER_RESTORE_STATE`** gets the 6th item `SEMESTER_CLOSED` = `yes` only while `semester_closed` is true. The property is then built with 6 items instead of 5 (`persist.c:98-103`), which follows the proposed default for old Q3. `restore_state()` (`commands.c:758`) sets the flag from the item. An empty or missing item means open. RESTORE_STATE is saved last, after SEMESTER, and `set_semester()` does not touch the flag, so a restore keeps it.
- **Saves.** The `END` command, a closing, a switch, `RESET`, `NEW_SEMESTER`, and setting or cancelling a queue use `schedule_save_now()`. Next quotas use `schedule_save()`, like QUOTA.
- **A restore replays on top of the running state.** This is the existing behaviour for projects. An older configuration without NEXT items therefore keeps a queue that is already in memory (lacking items keep their values). This only matters for a CONFIG LOAD of another profile while running, and it is documented rather than changed.

## 6. Web page (`indigo_server/resource/scheduler.html`)

### 6.1 Semester block of the Projects tab (lines 811-837)

- **Unchanged**: the current semester inputs, Save, and the status line.
- **New buttons**:
  - End semester, from revision 1 section 5.1, sends `END` with its `warn_on_set` hint.
  - New semester..., the dialog from revision 1 section 5.2. It is disabled while a semester is queued and its END would overlap. The dialog shows the agent's refusal as is, and its text names the queued semester.
- **New line below the status line**, shown only when `AGENT_SCHEDULER_SEMESTER` has the item `NEXT_NAME`, so an older agent shows nothing:
  - with a queue: `Next: '<next>' <start> → <end|open>` (dates as in `schedulerSemesterStatus()`), then the text `quotas of <q> projects change, <a> projects are added`, then the buttons Change... and Cancel;
  - without a queue: the button Queue next semester.... It is enabled while SEMESTER is writable and END is set (otherwise its title says `the current semester needs an END first`).
- **Dialog `#scheduler-next-semester`**, built like `#scheduler-project` (line 1045): Name, Start, End.
  - Dates are expanded with `schedulerSemesterDate()` (line 2020).
  - The form checks name rules, date syntax, END > START, START ≥ the current END (by the expanded ISO texts), and a name different from the current one. OK is disabled until they pass.
  - OK sends `schedulerChange("AGENT_SCHEDULER_SEMESTER", { NEXT_NAME, NEXT_START, NEXT_END })`. Only these three items are sent, so a current-semester draft is not sent with them.
  - Change... opens the dialog with the queued values.
- **Cancel** asks first with `schedulerConfirm("Cancel the next semester '<next>'?", "Its quotas for <k> projects are discarded.", "Cancel semester", ...)`, then sends the three items empty.
- The semester draft logic (`schedulerView.semester`, lines 1997-2062) is not changed. Save keeps sending NAME/START/END only.

### 6.2 Projects table (lines 864-905)

- **Next column.** While the HEADER has `NEXT` (`schedulerHasColumn('AGENT_SCHEDULER_PROJECTS', 'NEXT')`), a Next column follows Remaining. A value shows as is. `-` shows the current QUOTA muted, with the title `keeps its quota`.
- **Totals.** The footer total of Next sums the effective next quotas.
- **Next-only rows** (STATE `next`) show `-` in the current columns and an `idle-state` badge `next`.
  - They are excluded from the current totals, `schedulerExhausted()`, the use bar and the editor's "known project" test (`schedulerEditorProjectWarning()`, line 2200).
  - A new helper `schedulerCurrentProjects()` serves those callers. `schedulerProjects()` keeps all rows for the table and the filters.
  - The editor warning for a next-only project reads `project '<name>' begins with the next semester '<next>': the task will not run before <start>`.
- **Buttons.** Adjust... is disabled for a next-only row. Quota on it opens the dialog in quota mode, which creates the current project too.

### 6.3 Project dialog (lines 1045-1076, 2131-2183)

- **While a queue exists** (and the item `NEXT_QUOTA` exists), the add and quota modes get the field "Next semester quota (h)", with the placeholder `empty = keeps the quota`. The field opens with the row's NEXT value in decimal hours, or empty.
- **What is sent** as NEXT_QUOTA:
  - the number, when one is entered;
  - `-`, when the field was emptied and the row had a queued quota;
  - `""` otherwise.
- **Add mode** accepts an empty Quota when a Next quota is given. That makes a next-only project, and the dialog says `'<name>' begins with the next semester`.
- **A request without a queue** never sends NEXT_QUOTA, so the older agent is unaffected.

### 6.4 History

As in revision 1, section 5.3:
- `end` → "Semester end" (`glyphicons-flag`);
- `balance` → "Closing balance" (`glyphicons-calculator`);
- the project filter keeps `semester` and `end` rows for any project and filters `balance` rows by PROJECT, with the tooltip updated.

The switch's `semester` row needs no change.

### 6.5 Side panel (lines 569-576)

The semester tile's title (tooltip) adds `, then '<next>' from <start>` while a semester is queued. Nothing else changes.

`schedulerAccountingNames` (line 1775) gains `AGENT_SCHEDULER_NEW_SEMESTER`. Switch messages are sent with `indigo_send_message()` by the device, not as a property answer, so they are shown like other device messages. The switch also updates SEMESTER, and the page shows it.

## 7. Names, documents, project files

- **`indigo_names.h`** (after lines 1650, 1659, 1662, 1669, 1676):
  - `AGENT_SCHEDULER_SEMESTER_NEXT_NAME_ITEM_NAME "NEXT_NAME"`, `_NEXT_START_ITEM_NAME "NEXT_START"`, `_NEXT_END_ITEM_NAME "NEXT_END"`;
  - `AGENT_SCHEDULER_SEMESTER_COMMAND_END_ITEM_NAME "END"`;
  - `AGENT_SCHEDULER_PROJECT_NEXT_QUOTA_ITEM_NAME "NEXT_QUOTA"`;
  - `AGENT_SCHEDULER_RESTORE_STATE_SEMESTER_CLOSED_ITEM_NAME "SEMESTER_CLOSED"`;
  - the `AGENT_SCHEDULER_NEW_SEMESTER` property and its three items.
- **`internal.h`, `indigo_agent_scheduler.c`.**
  - SEMESTER count 3 → 6 (line 356), SEMESTER_COMMAND 1 → 2, PROJECT 5 → 6, RESTORE_STATE 5 → 6 (the last item is published empty and saved only while set).
  - `NEW_SEMESTER` is defined, listed in `properties[]` (line 593) and released, as in revision 1.
  - `semester_closed`, `task_run_in_progress()`, `semester_boundary()`, `close_semester()`.
  - `DRIVER_VERSION 0x03000066`.
- **`indigo_docs/PROPERTIES.md`.**
  - Row 833 SEMESTER: NEXT items, rules, cancel, saving.
  - Row 834 SEMESTER_COMMAND: `END`, the automatic closing and switch, and RESET's block.
  - A new NEW_SEMESTER row.
  - Row 835 PROJECT: NEXT_QUOTA, next-only projects, the limit.
  - Row 836 DELETE_PROJECT.
  - Row 837 PROJECTS: the NEXT column and STATE `next`.
  - Row 838 RESTORE_STATE: `SEMESTER_CLOSED`.
  - Row 828 HISTORY: `end`, `balance`, the switch's `semester` reason.
  - Row 809 TASKS: the next-only reason clause.
  - The source notes are unchanged (same files).
- **`doc/SCHEDULER.md`.**
  - The properties table (555-561) and the run history kinds (1275).
  - Persistence (695): the variable lines, the closed flag.
  - "When a decision is made" (1072): the boundary step in `step_accounting`.
  - "Project time accounting" (1439): new subsections "End of a semester and closing balances" and "The next semester", covering the order of events, the gap, the paused run, the plan before the boundary and the restore.
  - The modules row of accounting.c (135).
- **`doc/SCHEDULER_DATA_MODEL.md`.**
  - 2.3 events: `end`, `balance`, the switch reason.
  - 3 kinds.
  - 5.7/6.1 RESTORE_STATE and the semester line.
  - 8, decision 3.
- **`indigo_docs/INDIGO_SCHEDULER_GUIDE.md`.**
  - The worked example (1123) becomes the owner's scenario: queue 2027A in December with quotas, let 2026B close at its END. NEW_SEMESTER is kept for an immediate change.
  - The web page bullets (207-208) and the reference tables (1639, 2140).
- **Not changed.** No README. No new persistent files, so the Xcode and VS projects are unchanged.

## 8. Test plan

| Scenario | Test |
|---|---|
| `scheduler_accounting_end()`: refusals, END → now, a passed END kept | `unit/test_agent_scheduler_accounting.c` `test_end` |
| `scheduler_accounting_balance_text()`: positive/zero/negative REMAINING, fixed format | accounting unit |
| `set_semester` with NEXT items: each refusal of 3.1 leaves all six values unchanged; NEXT_START == END accepted; a partial request keeps the other items; cancel discards the next quotas (count); a current END cleared or moved after NEXT_START refused while queued, accepted after cancel | accounting unit `test_next_semester` |
| Next quotas: set/keep/`-`; refused without a queue; next-only creation; QUOTA + NEXT_QUOTA for a new name; ADJUST on next-only refused; the 256 union limit from both sides; delete current removes its next quota; delete next-only | accounting unit `test_next_quotas` |
| `scheduler_accounting_switch()`: replaced/kept/added counts, USED 0, queue emptied, generation raised, spelling of a next-only name kept; `find()`/`check()` do not see next-only entries before the switch | accounting unit `test_switch` |
| Row functions: NEXT column values, next-only row | accounting unit `test_rows` (extend) |
| `end`/`balance` names, both layouts, parse round trip, older logs | `unit/test_agent_scheduler_records.c` (as revision 1) |
| Automatic closing at END, without a queue: END a few seconds ahead; at END, `end` + one `balance` per project in name order with values; tasks `semester ended`; no second block on later passes; `SEMESTER_CLOSED=yes` saved | integration `accounting_semester_closes_at_its_end` |
| Owner scenario: current END in a few seconds, queue set with quotas for one existing and one new project; at END: block under the old name, then the `semester` event with the new reason, SEMESTER shows the next values and NEXT_* empty, quotas replaced/kept/added, USED 0, PROJECTS without NEXT, a task of the new project starts after the next START | integration `accounting_queued_semester_switches_at_end` |
| A task running across END: it finishes and is charged, its row comes before `end`, its charge is in the balance, the switch follows after it; no task starts in between | integration `accounting_switch_waits_for_the_running_task` |
| A gap: next START after END; after the switch tasks are `semester starts at ...`, then start | integration (same test or a case of it) |
| Restore: a queue and next quotas (incl. next-only) survive a restart; a configuration without a queue is byte-identical to today's (no NEXT items, no NEXT_QUOTA, no SEMESTER_CLOSED); END passed while down → first pass after the restore closes and switches; no closing while the restore replays with the scheduler started | integration `accounting_queue_is_saved_and_restored` (`restart_with_tasks()`, `saved_configuration_contains()`) |
| END command: refusals; Ok no-op when closed; with a queue switches at once; while a task runs gives the waiting message and closes after the run; while off closes and switches at once | integration `accounting_end_semester` |
| Accounting off: END passing does nothing until the accounting is turned on, then closes with the old END and switches; `accounting_off_leaves_views_and_configuration_unchanged` stays green | integration `accounting_boundary_waits_while_off` |
| RESET writes the block, keeps the queue; NEW_SEMESTER refused on overlap with the queue, accepted otherwise with the queue kept | integration `accounting_reset_writes_closing_balances`, `accounting_new_semester` |
| Plan: a run that would cross END is unplanned with the reason naming the next semester; after the switch the plan contains runs of the new semester | integration (switch test) |
| Page: next line hidden on an older agent; queue dialog checks (overlap, name equal, dates), sends only NEXT_*; Cancel confirm sends empty items; Next column and next-only rows; totals and exhausted exclude next-only; project dialog NEXT_QUOTA (`-` when cleared, not sent without a queue, add-mode next-only); End semester and New semester dialog (revision 1 cases); history titles/icons and filter | `unit/test_scheduler_page.js` |

Checks: `flow check` unit (`make -C indigo_test test-unit`), the page tests through `ELECTRON_RUN_AS_NODE=1 /usr/share/code/code --test indigo_test/unit/test_scheduler_page.js`, and the scheduler integration test. The integration tests use short semesters, with END a few seconds ahead of the agent's clock. They need no clock mocking, because the step checks every 0.5 s and `check_at_start()` wakes the pass. No hardware.

## 9. Threads

All new state (the queue, the next quota table, `semester_closed`) is read and written on the device's handler queue only: command handlers and passes. `restore` is read under `command_mutex`, as elsewhere. No new lock.

## 10. Conflicts with the existing code and documents

- **A. `RESET` is refused after END** (accounting design Q2). Kept. The automatic switch and `NEW_SEMESTER` cover the "ended semester needs no separate date edit" request.
- **B. The guide's flow** (`INDIGO_SCHEDULER_GUIDE.md:1123`, "set the new START and END and press RESET") would label the old balances with the new name. It is replaced by the queue flow (7).
- **C. "With accounting off nothing changes"** (ticket) against automatic closing. Resolved by not closing or switching automatically while off. The explicit `END`, `RESET` and `NEW_SEMESTER` act while off, as RESET and ADJUST already do (Q-A).
- **D. The accounting design's "the file unchanged while nothing is configured"** (`persist.c:47`). Kept by saving the NEXT items, NEXT_QUOTA and SEMESTER_CLOSED only while they are set (5). The cost is variable-count temporary properties in `save_config()`, as the project lines already are.
- **E. The ticket description says "a RESET without a prior END writes the closing rows".** This design also writes the `end` event before them, so every block looks the same (old Q4, proposed default).
- **F. Revision 1's PENDING state** is dropped. With automatic closing it is implied by "END passed and not closed".
- **G. The web design (3.4)** made New semester a `warn_on_set` RESET. It becomes the dialog (revision 1) and gains a sibling, Queue next semester....

## 11. Proposed defaults (the coordinator's recommendations, to be confirmed)

| Old question | Proposed default in this design |
|---|---|
| Q1 One-step new semester | New property `AGENT_SCHEDULER_NEW_SEMESTER` (2.6) |
| Q2 Commands while the accounting is off | `END`, `RESET` and `NEW_SEMESTER` are accepted and write their rows. Automatic closing and switching wait for the accounting to be on (Q-A) |
| Q3 Saving the closed state | Saved only while it is set (`SEMESTER_CLOSED=yes`) |
| Q4 `end` row on every closing | Yes, an `end` event and the `balance` rows, whichever way the closing happens |
| Q5 Automatic closing at END | Yes, which the owner decided: closing at END, then the switch when a semester is queued |
| Q6 A closed semester whose END moves later | Stays closed, and the automatic closing at the new END writes nothing. An explicit `END` writes a new block (2.4 step 2). See Q-D for the consequence under automatic closing |

## 12. Open questions for the owner

1. **Q-A. Boundary while the accounting is off.** The default: END passing while off does nothing, and the closing and the switch happen at the first pass after the accounting is turned on, with the old END as the end time. USED does not change while off, so the balances are the same. Alternatively, close and switch at END in both modes. The semester would then follow the calendar even while the accounting is off, but "with the accounting off nothing changes" would no longer hold.
2. **Q-B. Is `AGENT_SCHEDULER_NEW_SEMESTER` still needed?** With the queue, an immediate change can be done in two requests that are valid on their own: `END` (closes now), then queue the next semester, whose START is at or after the passed END, so the next pass switches. Dropping NEW_SEMESTER removes one property, its dialog and its tests. The cost is an extra step on the page and a short window in which the semester is ended with nothing queued. The default keeps it, as the brief asked.
3. **Q-C. Plans across the boundary.** The default does not place runs of the queued semester before the switch (2.7), so a night that spans END shows no accounted runs after END until the switch, at which point it is planned again. Should the planner model the next semester (second balance and latest end per task)? If yes, that would be a separate follow-up ticket: it changes the COMPACT and VISIBILITY budget rules.
4. **Q-D. A closed semester whose END is moved later** (old Q6, reopened by the automatic closing). With "stays closed", the tasks start again until the new END, and their charges never get a balance row unless the owner sends `END` again. The alternative is that moving END after now reopens the semester, and the automatic closing then writes a second, final block. That brings back revision 1's problem only for a client that renames the semester and then sends RESET. Which do you want?
5. **Q-E. A current semester without END.** The default refuses a queue while END is empty (`the next semester needs an END of the current semester`). The alternative is that queuing sets the current END to the queued START. That is one step less for the owner, but it changes the current semester as a side effect.
6. **Q-F. Deleting a current project that has a queued quota.** The default deletes both (3.3). The alternative is to keep the queued quota, so that the project leaves the current semester and comes back in the next.
