# Design: scheduler web UI for project time accounting

Ticket 59476bd9-c37c-4180-a81b-8a381a3cfd2d. The owner approved the layout in conversation on 2026-12-29. This file does not change it; it says how the approved layout maps to the properties of the agent. It adds the details the proposal left open and lists what the properties cannot support. The visual mockup is `mockup.html` (rendered as `mockup.png`) in this directory.

Scope: `indigo_server/resource/scheduler.html`, `indigo_test/unit/test_scheduler_page.js` and the paragraph about the web page in `indigo_docs/INDIGO_SCHEDULER_GUIDE.md`. The agent does not change. Grounded in branch `scheduler_accounting` at `8d11582fa`.

## 1. The approved layout (summary)

1. A new **Projects** tab between History and Hooks. It has the accounting switch, the semester fields with Save and New semester..., and the projects table with use bars, Add, Quota, Adjust... and Delete. It is shown also while the accounting is off.
2. **Side panel:** a Semester block while the accounting is on, with the semester name, the days left and a "projects exhausted" tile that opens the Projects tab.
3. **Tasks:** a PROJECT column while the agent publishes it, a project filter, and a project name that opens its row in Projects.
4. **History:** PROJECT and CHARGE columns, an icon for the semester and adjust events, and a project filter.
5. **Task editor:** `@project` suggests the known projects, and while the accounting is on a warning appears under it for an unknown project.

## 2. The properties used

All six are defined by `indigo_agent_scheduler.c` lines 348-397 and always defined (line 496-501), group `SCHEDULER_GROUP`. Item names are from `indigo_libs/indigo/indigo_names.h` 1652-1676.

| Property | Type, perm | Items | The page |
| --- | --- | --- | --- |
| `AGENT_SCHEDULER_ACCOUNTING` | switch, rw, one of many | `ENABLED`, `DISABLED` | reads and writes |
| `AGENT_SCHEDULER_SEMESTER` | text, rw | `NAME`, `START`, `END` | reads and writes |
| `AGENT_SCHEDULER_SEMESTER_COMMAND` | switch, rw, at most one | `RESET` (hint `warn_on_set:"Start a new semester? The used time of every project is set to 0"`) | writes |
| `AGENT_SCHEDULER_PROJECT` | text, rw | `PROJECT`, `QUOTA`, `ADJUST`, `NOTE`, `USED` | writes; the items are emptied after each request |
| `AGENT_SCHEDULER_DELETE_PROJECT` | text, rw | `PROJECT` | writes |
| `AGENT_SCHEDULER_PROJECTS` | text, ro | `HEADER`, `1`..`256`, each labelled with the project name | reads |

Plus, already read by the page: `AGENT_SCHEDULER_TASKS` (with `PROJECT` before `REASON` while the accounting is on), `AGENT_SCHEDULER_HISTORY` (with `PROJECT`, `CHARGE` before `REASON` while on), `AGENT_SCHEDULER_CURRENT` (`CURRENT`, `STATE`) and the per-task `AGENT_SCHEDULER_TASK_<id>`.

The agent never makes these properties read-only (no perm change in `indigo_agent_scheduler_commands.c` or `_publish.c`). The page still checks `schedulerWritable(name)` like every other control, so a read-only property from a remote or future agent disables its control.

Refusals come from `reject()` (`indigo_agent_scheduler_commands.c` 280): the property is updated with `Alert` and the message. A success is `Ok` with a message. The messages are listed in PROPERTIES.md rows 832-837.

## 3. Element → property map: what is read, what is sent

All writes go through the existing `schedulerChange(name, values)`, which calls `changeProperty()` from `indigo.js`. `changeProperty()` picks the vector type from the type of the **last** value, so every value sent to a text property is a string, `""` included. Text values are trimmed.

### 3.1 Projects tab: header row

| Element | Reads | Sends |
| --- | --- | --- |
| Accounting `On` / `Off` (a two-button group like the timeline range buttons, `ok-state` on the selected one) | `ACCOUNTING.ENABLED.value` | On: `AGENT_SCHEDULER_ACCOUNTING { ENABLED: true }`; Off: `{ DISABLED: true }`. Nothing when the button is already selected. |
| Note while off | `ENABLED == false` | – Text: "Accounting is off: all tasks run without limits; the table only shows the configured values." |
| Semester Name / Start / End inputs | `SEMESTER.NAME/START/END` into a draft (`schedulerView.semester`) | – |
| Save | draft | `AGENT_SCHEDULER_SEMESTER { NAME, START, END }`, all three as strings, so one request carries the whole semester (the agent keeps an item the request lacks, `set_semester()` line 1025, so sending all three avoids a mix of old and new values) |
| Days-left line | `SEMESTER.START/END`, the clock of the page (`schedulerView.minute`) | – |
| New semester... | `SEMESTER_COMMAND.RESET.hints`, `CURRENT` | `AGENT_SCHEDULER_SEMESTER_COMMAND { RESET: true }` through the existing `schedulerCommand()` (see 3.4) |

**Semester draft.** The draft is copied from the agent while it is not dirty. Typing makes it dirty, and Save is enabled only while it is dirty. An `Ok` update of `AGENT_SCHEDULER_SEMESTER` after a Save clears the dirty flag and copies the normalized values back. An `Alert` keeps the draft, so the user can fix it, and shows the refusal (section 5). A separate Discard button is not added (not in the proposal); switching the agent or reloading drops the draft.

**Date entry.** START and END are text inputs showing the agent's form `YYYY-MM-DDTHH:MM:SSZ`. As a convenience the page also accepts a bare date `YYYY-MM-DD` and expands it before sending: START to `T00:00:00Z`, END to `T23:59:59Z` of that day (see open question 1). Any other text is sent as typed, and the agent refuses it with `Semester rejected: ...`. The page does not check the name length, `|` or END after START itself; the agent's message covers them.

**Days-left line** (the "same flags as the agent" of the proposal), the first that applies:

| Condition | Text |
| --- | --- |
| START empty | `no semester: no start set` |
| START after now | `no semester: starts YYYY-MM-DD HH:MM UTC` |
| END set and not after now | `semester ended YYYY-MM-DD HH:MM UTC` (alert colour) |
| END empty | `open semester, no end` |
| otherwise | `N days left, ends YYYY-MM-DD HH:MM UTC`, N = ceil((END − now) / 86400) |

The words `no semester` and `semester ended` are the agent's flag names (`scheduler_account_flag()`, SCHEDULER.md start rule 4-5). The line is computed in the browser from the published times with the browser clock, so it can differ from the agent's own check by the clock offset of the two machines. That is good enough for a display; the agent alone decides.

### 3.2 Projects tab: table and toolbar

Rows are the items of `AGENT_SCHEDULER_PROJECTS` other than `HEADER`. Columns are found by name in `HEADER` with the existing `schedulerColumns()` / `schedulerParseRow()`, so the columns `PROJECT, QUOTA, USED, PLANNED, REMAINING, TASKS, STATE` and the dash-is-empty rule are the same as for the other views. A new `schedulerProjects()` returns `[{ PROJECT, QUOTA, USED, PLANNED, REMAINING, TASKS, STATE, quota, used, planned, remaining }]`, where the lower-case fields are minutes from `schedulerHours()`.

`schedulerHours(text)`: `/^(-?)(\d+)h(\d{2})$/` → signed minutes, `null` for anything else. The agent writes `<h>h<MM>` with a leading `-` only for negative values in this property (`scheduler_hours_text(..., false, ...)`, `indigo_agent_scheduler_records.c` 199), and a `+` only in the history CHARGE of an adjustment. The parser also accepts a leading `+`, so the same function serves the CHARGE column. `schedulerHoursText(minutes, sign)` formats back the same way, for the Total row and the Adjust preview.

| Column | Shown |
| --- | --- |
| Project | `PROJECT`, the stored spelling |
| Quota, Used, Planned, Remaining | as published (`20h00`); Remaining below 0 in the alert colour |
| Tasks | `TASKS` |
| Use | bar, see below |
| State | badge `active` (`ok-state`) or `exhausted` (`alert-state`) |

**Total row** (a `tfoot` row, not selectable): the sums of quota, used, planned, remaining (minutes, formatted with `schedulerHoursText`) and of tasks. A task names at most one project, so the task sum counts no task twice.

**Use bar** (an inline `div` group, no SVG). The width is the quota. The used part is solid, `min(used, quota)`. The planned part is hatched (`repeating-linear-gradient`), `min(planned, quota − used)` when that is above 0. While used > quota, a red tip of fixed width (0.5 rem) with `!` marks the overrun. For quota 0 the bar is empty, plus the tip when used > 0. The tooltip reads `used 12h30 + planned 1h30 of 20h00`. Planned time beyond the quota is not drawn; the tooltip says `the plan may overrun by 0h30`, because a run may overrun (PROPERTIES.md 832).

**Exhausted row:** `STATE == "exhausted"` gets the class `scheduler-exhausted` (alert-coloured background, like `--bs-table-bg-state` for the selection). The property itself stays Ok, as the agent publishes it.

**Order by** select: `Name` (the agent's order: by name without regard to case), `Remaining` (ascending, so exhausted projects come first) and `Use` (used / quota, descending). It is kept in `localStorage` key `scheduler_project_order`, like `scheduler_order`. Default `Name`.

**Selection:** a click selects a row (`schedulerView.project`, the stored name, matched without regard to case on later updates). A double click opens Quota. Quota, Adjust... and Delete need a selected row.

| Button | Enabled | Opens / sends |
| --- | --- | --- |
| `+ Add` | `schedulerWritable('AGENT_SCHEDULER_PROJECT')` | dialog mode `add` |
| `Quota` | selection and writable `PROJECT` | dialog mode `quota`, prefilled with the quota in decimal hours (`quota / 60`, up to 4 decimals, trailing zeros removed) |
| `Adjust...` | selection and writable `PROJECT` | dialog mode `adjust` |
| `Delete` | selection and writable `DELETE_PROJECT` | confirmation (`schedulerConfirm`) |

### 3.3 The project dialog (Add / Quota / Adjust)

There is one new modal `#scheduler-project`, built like `#scheduler-confirm` (`modal-content bg-light scheduler-text-color`, buttons on the right, the action button `ok-state`). State: `schedulerView.projectDialog = { mode, name, quota, hours, note }`.

| Mode | Fields | OK enabled when | Sends `AGENT_SCHEDULER_PROJECT` |
| --- | --- | --- | --- |
| add | Project, Quota (h) | name valid, quota a decimal number 0-100000 | `{ PROJECT: name, QUOTA: quota, ADJUST: "", NOTE: "" }` |
| quota | Project (read-only), Quota (h) | quota valid | `{ PROJECT: stored name, QUOTA: quota, ADJUST: "", NOTE: "" }` |
| adjust | Project (read-only), Hours (+/−), Note, preview | hours a signed decimal −100000..100000 and not 0, note not empty and at most 511 bytes | `{ PROJECT: stored name, QUOTA: "", ADJUST: hours, NOTE: note }` |

`USED` is never sent (the agent ignores it from a client, `set_project()` line 1106).

- **Name check (add).** The input is trimmed. A name with `|` shows under the field, in the form, the agent's own text `Project rejected: the name must not contain '|'`, and OK stays disabled. An empty name disables OK. The other rules of `name_valid()` (56 FITS characters, control characters) are left to the agent's message; the page has no FITS character counter, and the editor's `@project` field already limits by bytes (`schedulerTextField(..., 56)`). Add with the name of an existing project (matched without regard to case) shows the hint `'<stored name>' exists: its quota is changed` and sends the same request, which the agent treats as a quota change.
- **Number check.** The same decimal syntax as `scheduler_hours_parse()`: `/^[+-]?(\d+\.?\d*|\.\d+)$/`, then the range. The value is sent as typed (trimmed), not reformatted.
- **Adjust preview.** `Used 12h30 → 14h00, remaining 7h30 → 6h00`, computed in minutes from the row and `round(hours × 60)`. A preview that makes USED negative is shown in the alert colour with `the agent refuses an adjustment that makes USED negative`. OK stays enabled, because the page knows USED only to the minute and the agent decides (`scheduler_accounting_set()`, accounting.c 220).
- **Closing.** OK sends and closes the dialog. The answer of the agent then appears in the Projects tab message line (section 5). Cancel closes without sending.

### 3.4 Delete and New semester

- **Delete**: `schedulerConfirm("Delete the project '<name>'?", text, "Delete", ...)`, where text is `Its used time and quota are removed. While the accounting is on, its <TASKS> tasks will not run: they are DEFERRED as 'unknown project'.` (the second sentence is shown when `TASKS > 0`). It sends `AGENT_SCHEDULER_DELETE_PROJECT { PROJECT: stored name }`.
- **New semester...**: through `schedulerCommand("AGENT_SCHEDULER_SEMESTER_COMMAND", "RESET", title, text, "New semester")`, the pattern of Clear history and Reset all tasks. Because the agent gives `RESET` a `warn_on_set` hint, `changeProperty()` itself asks with the browser's `confirm()` and the agent's text `Start a new semester? The used time of every project is set to 0`. The page's own modal is used only when the hint is missing, with title `Start a new semester?` and the approved text `Used time of all projects is set to 0, quotas are kept, a semester event is written to the history.` See section 8, item 1.
- **Disabled** while `schedulerWritable('AGENT_SCHEDULER_SEMESTER_COMMAND')` is false, and while a **task** runs: `CURRENT.CURRENT != ""` and `CURRENT.STATE` is not `HOOK` or `IDLE` (the agent refuses only a running task, a hook does not block it; `semester_command()` line 1070). That is the condition `schedulerCanAbortTask()` already uses. The refusals for an ended semester or a missing NAME are not prevented by the page; the agent's message is shown (section 5), as the proposal says.

### 3.5 Side panel

Inside the first card, between the counter tiles and "Task progress", shown only while `ACCOUNTING.ENABLED` is on:

- a `scheduler-heading` "Semester" with a badge of the NAME (`ok-state` while the semester runs, `alert-state` once it has ended, `idle-state` for no semester / not started; text `none` without a NAME);
- a row like the status rows: the days-left line of 3.1 on the left and, on the right, one tile in the `scheduler-tile` style: value N, caption `projects exhausted`, red (`failed`) while N > 0. N is the count of rows with `STATE == "exhausted"`. A click (and Enter, `role="button" tabindex="0"`) sets `schedulerView.tab = "projects"`, closes nothing else, and keeps the editor open if it is open.

### 3.6 Tasks tab

- **PROJECT column** while `"PROJECT"` is in the columns of `AGENT_SCHEDULER_TASKS` (`schedulerColumns()`), placed before Reason, as the agent orders it. The `colspan` of the group and empty rows becomes `schedulerTaskColumns().length` instead of the fixed 12.
- The cell shows `row.PROJECT`. When it names a known project (case-insensitive), it is a link (`<a href="#">`) that sets `schedulerView.tab = "projects"` and `schedulerView.project = stored name`, and the Projects tab scrolls the row into view. An unknown project is plain text; its DEFERRED reason already says `project 'X' is not known`. The DEFERRED state is already in the "Held back" group (`schedulerGroups`, line 1050) with its reason; nothing changes there.
- **Project filter**, an `input-group` select left of "Order by", shown only while the PROJECT column exists. The options are `All projects` (value `""`), every known project, `No project` (rows with an empty PROJECT), and every other PROJECT value found in the task rows, as `<value> (not known)`. The filter applies to both orderings, and an empty group is dropped as now. It is kept in `schedulerView.taskProject`; it is not stored, and it resets to All when the column goes away.

### 3.7 History tab

- **PROJECT and CHARGE columns** while they are in the columns of `AGENT_SCHEDULER_HISTORY`, before Reason. The `colspan` is computed. CHARGE is shown as published (`0h47`, `+1h30`); a negative adjustment is in the alert colour.
- **Events:** the agent writes `semester` and `adjust` events with an empty NAME (`write_event()`, persist.c 226). `schedulerRowTitle()` returns `New semester` for `KIND == "semester"` and `Adjustment` for `KIND == "adjust"`, with a glyphicon before the title, `glyphicons-calendar` for semester and `glyphicons-adjust-alt` for adjust. Hold and stopped events stay as they are. The REASON column already carries `semester '2027A' started at ..., used time of 3 projects cleared` and `project 'X' adjusted by +1h30: <note>`.
- **Project filter**, a select beside the text filter, shown while the PROJECT column exists, with the same options as the Tasks filter. A selected project keeps the rows whose PROJECT matches it without regard to case, and always the `semester` events, because a reset changes every project. It combines with the text filter (both must match).

### 3.8 Task editor

- The `project` field gets `suggest: "projects"`. In the field template, a text part of a field with `suggest` gets `list="scheduler-project-list"`, and one `<datalist id="scheduler-project-list">` with the PROJECT names of `AGENT_SCHEDULER_PROJECTS` is placed once in the editor. The datalist is offered also while the accounting is off, because the names still help consistent `PROPID` values.
- **Warning** under the field (`small text-warning` in the `scheduler-field` row, also an `alert alert-warning` line at the top of the Extra page, like `schedulerUnmetKeys()`) while all of these hold:
  - `ACCOUNTING.ENABLED` is on;
  - the editor's `@project` value, trimmed, is not empty;
  - it matches no project name without regard to ASCII case;
  - the task is not a hook (`@priority hook` in the text, or the edited task's FLAGS contain `hook`); a hook is never deferred.

  Text: `project 'X' is not known: the task will not run while the accounting is on`. The proposal's wording is extended with "while the accounting is on", because the warning is only shown then. A `|` in `@project` is already rejected by the field (`schedulerTextField` refuses `|`). Since the Scheduling page is the default, the warning is also repeated as a line in the Scheduling page alerts, so it is seen without opening Extra.

### 3.9 Tabs

`schedulerTabs` gets `{ id: "projects", title: "Projects" }` after History. The tab is listed only while the agent defines `AGENT_SCHEDULER_ACCOUNTING`, so an older agent shows no empty tab. The template iterates with `<template v-for>` and filters with `schedulerTabList()`. When the selected tab disappears (another agent selected), the page falls back to `tasks`.

## 4. Where it goes in scheduler.html

| Part | Location |
| --- | --- |
| CSS: `.scheduler-use` (bar), `.scheduler-use-used`, `.scheduler-use-planned` (hatched), `.scheduler-use-over`, `.scheduler-exhausted` row, `.scheduler-semester` row | the `<style>` block, after `.scheduler-progress-label` (around line 120); the colours use the existing `--scheduler-failed`, `--scheduler-accent` and `#5cb85c`, so the dark theme follows |
| Side panel Semester block | after the `scheduler-tiles` div (line 488-493), before "Task progress" (494) |
| Tabs list | `schedulerTabs` (849) and the `v-for` of the tabs (532) |
| Tasks filter and PROJECT column | the toolbar before "Order by" (565); the `<th>` row (578) and `<td>` cells (598) by a `v-if` on `schedulerHasColumn('AGENT_SCHEDULER_TASKS', 'PROJECT')`; the colspans 584, 602 |
| History filter, PROJECT/CHARGE columns, event icons | the toolbar (665-673), the header row (678), the cells (687, 695), colspan 698 |
| Projects tab template | a new `<template v-else-if="window.schedulerView.tab == 'projects'">` after the History template (ends line 703), before the settings `v-else` (704) |
| Project dialog | a new `#scheduler-project` modal after `#scheduler-confirm` (819-832) |
| Editor datalist and warning | the field template (765-778); the alerts at 758-759 |
| Script: view state | `schedulerView` (865-879): `project`, `projectOrder`, `taskProject`, `historyProject`, `semester: { name, start, end, dirty, saving }`, `projectDialog`, `accountingNote: { name, text, ok }` |
| Script: functions | a new section `/* ---- Project time accounting ---- */` after "Task commands" (around line 1470): `schedulerAccountingOn`, `schedulerHours`, `schedulerHoursText`, `schedulerProjects`, `schedulerProjectRows` (ordered, with bar segments), `schedulerProjectTotal`, `schedulerFindProject`, `schedulerSetAccounting`, `schedulerSemesterDraft`, `schedulerSemesterSave`, `schedulerSemesterStatus`, `schedulerCanResetSemester`, `schedulerResetSemester`, `schedulerOpenProjectDialog`, `schedulerProjectDialogCheck`, `schedulerProjectDialogSend`, `schedulerConfirmDeleteProject`, `schedulerShowProject`, `schedulerProjectOptions`, `schedulerEditorProjectWarning`, `schedulerTabList`, `schedulerHasColumn` |
| Script: message capture | `onUpdateProperty` (2934) and `onBusMessage` (2952), see section 5 |
| `schedulerRowTitle` / `schedulerHistoryRows` / `schedulerTaskGroups` | extended in place (2367, 2378, 1072) |

## 5. Errors and answers

The agent answers each accounting request with an update of the same property, `Ok` with a message or `Alert` with the refusal (`reject()`). The INDIGO JSON protocol puts that message inside the `set*Vector`, and `indigo.js` stores it as `property.message` before it calls `onUpdateProperty(savedProperty)` (`processUpdateProperty`, indigo.js 440-471). A separate `{ message, device, name }` object, the only kind `onBusMessage()` receives, is sent only by `indigo_send_message()`.

So the page takes the answer in `onUpdateProperty`. For the names `AGENT_SCHEDULER_ACCOUNTING`, `_SEMESTER`, `_SEMESTER_COMMAND`, `_PROJECT` and `_DELETE_PROJECT`, when `property.message` is set, it stores `accountingNote = { name, text: property.message, ok: property.state != "Alert" }`. `onBusMessage` stores a message for the same names the same way, so the test fixture's `f.message()` and any `indigo_send_message()` also reach it. Messages from any client are shown, because the table is shared.

Display: one line under the Projects toolbar, `alert alert-success` or `alert alert-danger`, `py-1 small text-break`, with a close (×) button. The next request from the page clears it. The semester inputs get `is-invalid` while `AGENT_SCHEDULER_SEMESTER` is Alert, like `schedulerRowState()` does for settings. The global status bar of the page shows the same message, as it does today.

Examples of what the line shows: `Semester rejected: ...`, `Semester reset refused: task 'M31' is running`, `Semester reset refused: the semester ended at 2027-06-30T23:59:59Z, set a new END or clear it`, `Project 'X' rejected: an ADJUST needs a NOTE`, `Project 'X' not found`, `Project 'M31-deep' adjusted by +1h30 (guider failure), used 14h00 of 20h00`.

## 6. Tests to add to indigo_test/unit/test_scheduler_page.js

They use the existing `fixture()`. They publish the six properties with `f.agent(...)` / `f.publish(..., extra)` (for example `{ message: '...' }` as `extra` for an update with a message) and check `f.changes`, the returned rows and `f.view`. A constant `PROJECTS = 'PROJECT | QUOTA | USED | PLANNED | REMAINING | TASKS | STATE'` sits next to `ROW` and `TASKS`. **Node is not installed on this machine**, so the suite cannot run here; the implementer must say so in the ticket and record a check reservation if `flow check` cannot run it.

1. `schedulerHours` / `schedulerHoursText`: `20h00` → 1200, `-0h45` → −45, `+1h30` → 90, `0h00` → 0, `12h5`, `1.5`, `` → null; −45 → `-0h45`, 90 with sign → `+1h30`, 0 → `0h00`.
2. The projects table parses by HEADER, also with the columns reordered. Totals: quota, used, planned, remaining (negative sum formatted) and tasks. The exhausted row is flagged. The bar segments for a normal row (used and planned in percent), a row with planned beyond the quota (capped, tooltip), an overrun row (tip) and quota 0.
3. Order by Name, Remaining and Use, and the stored order.
4. Accounting On/Off sends `{ ENABLED: true }` / `{ DISABLED: true }`, nothing when already selected; the note appears only while off.
5. Semester Save sends `{ NAME, START, END }` as strings. A bare date expands (START `T00:00:00Z`, END `T23:59:59Z`). The draft is not overwritten by an update while dirty. An Ok update after Save clears dirty. An Alert update with a message keeps the draft, marks the inputs and sets the note.
6. Days-left line for: no START, START in the future, END passed, open END, N days left (fixed `f.view.minute`).
7. New semester: disabled while `CURRENT` names a task with STATE `RUNNING`; enabled while STATE is `HOOK` or nothing runs. With the `warn_on_set` hint it sends `{ RESET: true }` straight to `changeProperty` and opens no page modal. Without the hint it opens the modal, and confirming sends.
8. Add: a name with `|` gives the agent's text in the form and sends nothing. An empty quota disables OK. A valid one sends `{ PROJECT, QUOTA, ADJUST: '', NOTE: '' }`. An existing name (other case) gives the exists hint.
9. Quota sends the stored spelling and the new quota with empty ADJUST and NOTE.
10. Adjust: the preview of used/remaining, the negative-USED warning, OK disabled without a note or with hours 0. It sends `{ PROJECT, QUOTA: '', ADJUST: '-0.75', NOTE }`.
11. Delete: the confirmation text names the task count, and confirming sends `AGENT_SCHEDULER_DELETE_PROJECT { PROJECT }`.
12. Answers: an `Alert` update of `AGENT_SCHEDULER_PROJECT` with a message gives an error note, an `Ok` one a success note, a bus message for these names too, a message of another property none.
13. Side panel: the Semester block is absent while off. The exhausted count, and a click on the tile selecting the Projects tab.
14. Tasks: no PROJECT column or filter without the column. With it, the filter options (known, No project, not known), the filtering in both orders, and a click on a known project switching the tab and selecting the row case-insensitively.
15. History: PROJECT/CHARGE columns by header. The titles and icons of the semester and adjust rows. The project filter keeps the matching rows and the semester events and combines with the text filter.
16. Editor: datalist names. The unknown-project warning while on (case-insensitive and trimmed match counts as known), none while off, none for `@priority hook`, none for an empty `@project`.
17. Tabs: Projects is listed only while `AGENT_SCHEDULER_ACCOUNTING` exists, and the selected `projects` tab falls back to `tasks` when it goes away.

## 7. Other files

- **Xcode / project files:** none. No new persistent repository file is added (`scheduler.html` and the test file exist already; `design.md`, `mockup.html` and `mockup.png` stay under `.factory2/`, which Xcode must not reference). The Visual Studio projects are not affected.
- **Documentation:** `indigo_docs/INDIGO_SCHEDULER_GUIDE.md`, section "The web page" (line 194): one bullet **Projects** after **History**, a sentence each for the Tasks/History filters and the editor warning, and one sentence for the side-panel Semester block. PROPERTIES.md does not change (no property changes). SCHEDULER.md does not change (it describes the agent).
- **README.md:** not touched.
- **indigo_server version:** the page is a resource, so no driver version applies.

## 8. What the properties cannot support, or support differently

1. **The New semester confirmation text.** `RESET` carries the agent's `warn_on_set` hint, so `changeProperty()` always shows the browser's own `confirm()` with `Start a new semester? The used time of every project is set to 0`. The approved text (quotas kept, a semester event written) can be shown only by adding the page modal first, which means two confirmations in a row. Alternatively the page could bypass `changeProperty()` and send the switch itself, which would be the only place in the page that does so. The design follows the existing `schedulerCommand()` pattern: the agent's text, one confirmation. See open question 2.
2. **The days left** come from the browser clock, not from the agent. No property publishes the agent's semester state (`PRIVATE_DATA->semester_state` is internal).
3. **Adjust preview precision:** USED is published to the minute only, so the preview and the negative-USED warning are approximate; the agent's check is the authority.
4. **The project name rule** "56 FITS characters, a quote counting as two" is not checked by the page; only `|` and empty are checked in the form, as the proposal asks for `|`.
5. **The Tasks PROJECT column** shows `|` of `@project` as `/`. Such a task's project is never known anyway, so it is plain text, not a link.
6. Everything else in the proposal maps onto existing properties without agent changes.

## 9. Observation outside the scope (for the coordinator)

`schedulerView.hooksMessage` (scheduler.html 2952-2955) and the editor's "takes effect" handling (`schedulerPendingMessage`, 2022) take messages only from `onBusMessage`. The agent sends those messages with `indigo_update_property(device, property, "...")` (for example `indigo_agent_scheduler_commands.c` 538). The JSON adapter puts such a message inside the `setTextVector` (`indigo_json.c` 949-1042), and `indigo.js` calls `onBusMessage` only for a standalone `message` object (indigo.js 321-327). Read from the code, the hooks note and the "takes effect" result therefore would not appear in a real browser; the unit tests feed them through `onBusMessage`, so they pass. This is based on reading the code only, not checked in a browser. This design avoids the problem for the accounting messages (section 5). Whether to fix the existing two is a separate decision.

## 10. Open questions for the owner

1. **Semester dates:** should START/END be entered as full UTC times (`2027-01-01T00:00:00Z`), with a bare date `2027-01-01` accepted and expanded to 00:00:00Z for START and 23:59:59Z for END (the design default)? Or should the page offer date-only inputs?
2. **New semester confirmation:** keep the single browser confirmation with the agent's `warn_on_set` text (the design default, as for the other commands with a hint)? Or show the page dialog with the approved longer text, either as a second confirmation or by sending without `changeProperty()`? A third option is to change the agent's hint text, which would be a separate agent ticket.
