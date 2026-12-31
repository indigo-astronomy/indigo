# Design: Projects tab split into Current semester and Allocations

Ticket 996485e8-2c75-4d13-b9ea-b50f18d911d0. Follows 6998efa7 (accounting redesign), whose properties stay as they are.

## 1. Scope

- Changed: `indigo_server/resource/scheduler.html` (Projects tab only), `indigo_test/unit/test_scheduler_page.js`, `indigo_docs/INDIGO_SCHEDULER_GUIDE.md` (The web page).
- Unchanged: the agent, every property, `PROPERTIES.md`, `SCHEDULER.md`, the dialogs (New semester, Semester, Add project, Adjust), the confirmations, the draft mechanism (`settingDraft`, `cellInvalid`, `schedulerCell*`), the answer note (`schedulerAccountingMessage`), the side-panel Semester block, the History tab.
- No new file; nothing for the Xcode project.

## 2. Layout

The common top of the tab stays: the Accounting On/Off switch, the accounting-off note and the answer note. The semester bar moves from the common top into the Current semester view. Below the notes come the two sub-tabs, then the toolbar and the table of the chosen view.

```
[Tasks][Night plan][History][Projects][Hooks][Settings]
 Accounting [On|Off]
 (Accounting is off: all tasks run without limits; ...)            <- only while off
 (answer of the agent ............................................ x)
 [ Current semester ][ Allocations ]                                <- nav-tabs, second row

 Current semester view
 Semester [2026B]  2026-08-01 00:00 – 2027-01-31 23:59 UTC  [██████████░░░░░] 83%  31d 04h left
          next: 2027A from 2027-02-01 00:00 UTC                                              [End now]
 [Add project...] [Adjust...] [Delete]                 Filter [ID or title]  Order by [Name|Remaining|Use]
 Project    Title             Hours    Used   Planned  Remaining  Tasks  Use               State
 Comets     Comet monitoring  [10h00]  10h45  0h00     -0h45      2      [██████████]!     exhausted
 M31-deep   —                 [20h00]  12h30  1h30     7h30       4      [██████▒▒░░░]     active
 Total                        30h00    23h15  1h30     6h45       6      [███████▒░░░]
 1 project has no hours in 2026B; see Allocations.

 Allocations view
 [Add project...] [New semester...] [Delete]           Filter [ID or title]
 Project    Title               2020B         2021A           2099A
                                ended 01-31   current, to ..  from 01-01
 Comets     [Comet monitoring]  [8h00]        [10h00]         [—]
 M31-deep   [—]                 [3h00]        [20h00]         [12h30]
 Survey     [Sky survey]        [—]           [—]             [—]
 Total                          11h00         30h00           12h30
```

A mockup (`mockup.html` and `mockup.png` in this ticket directory, built like the one of 6998efa7) follows once this text is agreed; the full-ui profile needs it approved before implementation.

## 3. Data sources

| Shown | From |
|---|---|
| Switch | `AGENT_SCHEDULER_ACCOUNTING` `ENABLED` / `DISABLED` (unchanged) |
| Semester badge, START–END, time left, next | `AGENT_SCHEDULER_CURRENT_SEMESTER` `NAME`, `START`, `END`, `LEFT`, `NEXT`, its state for the badge colour; the start of the next one from `AGENT_SCHEDULER_SEMESTER_<NEXT>.START` (`schedulerSemesterBar()`, unchanged) |
| Elapsed progress bar | computed by the page: (`schedulerView.minute` × 60 − `START`) / (`END` − `START`), clamped to 0–100 %; not shown for an open semester or with no current semester |
| End now | `AGENT_SCHEDULER_SEMESTER_<NAME>` writable (`schedulerCanEndNow()`, unchanged) |
| Current view rows | the rows of `AGENT_SCHEDULER_PROJECTS` whose `STATE` is not `no allocation` (`row.allocated`) |
| Hours (Current) | the input edits item `<current NAME>` of `AGENT_SCHEDULER_PROJECT_<id>` through `schedulerCell(row, NAME)`; the value is that item, the same as `PROJECTS.HOURS` |
| Used, Planned, Remaining, Tasks, State | `PROJECTS` `USED`, `PLANNED`, `REMAINING`, `TASKS`, `STATE`; `RUNS` and `ADJUSTED` go into the tooltip of Used |
| Use bar | `PROJECTS` `HOURS`, `USED`, `PLANNED` (section 4.3) |
| Totals footer (Current) | sums of the rows shown |
| Footnote count | projects of `PROJECTS` that match the filter and have `no allocation` |
| Allocations rows | every row of `PROJECTS` (ID order of the agent), filtered |
| Title (Allocations) | item `TITLE` of `AGENT_SCHEDULER_PROJECT_<id>` (`schedulerCell(row, 'TITLE')`) |
| Semester columns | the `AGENT_SCHEDULER_SEMESTER_*` properties in `START` order (`schedulerSemesters()`, unchanged); current by `CURRENT_SEMESTER.NAME`, ended by the page clock |
| Hours cells (Allocations) | item `<semester>` of `AGENT_SCHEDULER_PROJECT_<id>` |
| Total row (Allocations) | per semester, sum of the cells of the rows shown |
| Side-panel tile | `STATE == exhausted` count (unchanged) |

## 4. Current semester view

### 4.1 Semester bar

The existing bar plus a progress bar: `<div class="progress" role="progressbar" aria-label="Elapsed part of the semester" aria-valuenow aria-valuemin="0" aria-valuemax="100">`, about 10rem wide, with the percentage as text and as tooltip (`elapsed 152d 01h of 183d 23h`). It is updated with `schedulerView.minute`, as the other times of the page. `LEFT` is shown as the agent writes it. New semester... moves to the Allocations toolbar; End now stays here.

### 4.2 Table

Columns: Project, Title (read-only text, `—` when empty, truncated with the full text as tooltip), Hours (input), Used, Planned, Remaining (red below 0), Tasks, Use, State (badge as today). Runs and Adjusted are not columns; Used carries the tooltip `runs 3h00, adjusted +0h15` and is the link to the project history (`schedulerShowProjectHistory`), which the Adjusted value was until now. An exhausted row stays red.

Hours: the existing cell behaviour, with the current semester as the item: decimal or `18h30`, Enter or blur sends that item alone, pale yellow until the answer, an Alert or local refusal marked red with the reason, `set 0 instead` when it is emptied while Used is not 0. Emptying it with nothing used is sent; after the answer the row leaves the view and the footnote count grows by one.

Totals footer: Hours, Used, Planned, Remaining, Tasks and a Use bar of the sums.

Footnote, below the table when the count is above 0: `<n> project(s) have no hours in <NAME>; see Allocations.`, where `Allocations` is a link that switches the view.

### 4.3 Use bar

The look of the pre-redesign bar (4d75fa6f2, `.scheduler-use*` CSS and `schedulerProjectBar`), with Hours in place of the quota: the width is Hours, a solid green segment is Used, a lighter hatched segment is Planned up to Hours. Over 100 % (Used > Hours, or Hours 0 with Used > 0) the used segment fills the bar in red (`--scheduler-failed`) and the red `!` tip of the old bar follows. Tooltip and `aria-label`: `used 12h30 + planned 1h30 of 20h00`, with `, used over the hours by 0h45` and `, the plan may overrun by 1h00` when they apply; the element has `role="img"`.

### 4.4 Order

Order by Name (agent order), Remaining (ascending, exhausted first), Use (Used / Hours descending, `schedulerProjectUse` of the old page). It is stored in `localStorage` `scheduler_project_order` as now; the values become `name`, `remaining`, `use`; any other stored value, the current `used` included, reads as `name`. The Allocations view is always in Name order.

### 4.5 Toolbar

Add project..., Adjust..., Delete, Filter, Order by. Adjust and Delete act on the selected project (section 7).

## 5. Allocations view

Columns: Project, Title (input, section 8), one column per semester in `START` order. The header is the existing `role="button" tabindex="0"` cell with the name and the short line (`schedulerSemesterColumn`); click, Enter or Space opens the Semester dialog (dates, Save, Delete with its confirmation, unchanged). The current column is highlighted (`scheduler-current`) and its line starts with `current`; an ended column and its cells are greyed (`scheduler-muted`) but stay editable, as the agent allows. Cells keep the existing behaviour; for the current semester the `set 0 instead` rule applies as today. Total row: per semester the sum of the rows shown. No figures of use: past used and remaining stay in the History balance rows.

Toolbar: Add project..., New semester... (the existing dialog), Delete, Filter (shared with the Current view).

The table scrolls horizontally; the Project column stays visible (`position: sticky; left: 0`) so wide matrices remain readable.

## 6. Sub-tab state

- `schedulerView.projectView`: `"current"` (default) or `"allocations"`, stored in `localStorage` `scheduler_project_view` like the project order; an unknown stored value reads as `"current"`. Switching the main tab or the agent keeps it.
- `schedulerSetProjectView(view)` sets and stores it.
- `schedulerShowProjects()` (side-panel tile) opens the Projects tab in the Current view.
- `schedulerShowProject(name)` (Project link of the task list) opens the Current view when the project has hours in the current semester, Allocations otherwise, selects the row and scrolls to it (`schedulerProjectRowId`, one table at a time, so the IDs stay unique).
- `schedulerCheckTab()` is unchanged.

## 7. Selection and Delete

- One selection, `schedulerView.project`, shared by both views and kept across a switch. Click on a row, or focus on one of its inputs (`@focusin`), selects it, so the keyboard can select.
- A button acts only on a selected project that is a row of the view shown (filter included); otherwise it is disabled. Delete therefore never deletes a project the user cannot see.
- Delete uses the existing confirmation and `DELETE_PROJECT` in both views. Adjust (Current view) is enabled when the selected row is shown and `schedulerAdjustSemesters()` is not empty, as today; the dialog still offers every semester where the project has hours.

## 8. Where Title is edited

In Allocations only; the Current view shows it read-only. Allocations lists every project, also those without hours in the current semester, so one place reaches every title; the Current view stays a table of figures with one input per row, the hours, as the owner listed. The Add project dialog still takes a title.

## 9. States

| Case | Current semester view | Allocations view |
|---|---|---|
| Accounting off | everything shown; badge Idle (grey), as `CURRENT_SEMESTER` is Idle; the off note above the sub-tabs | unchanged, editable |
| No current semester (accounting on) | bar: red `none`, `no current semester`, next if any, no progress bar, End now disabled; instead of the table: `No semester is current. Hours are given per semester in Allocations.` with the link; Adjust and Delete disabled (no row) | no column highlighted |
| No semesters | as above, the text says `No semesters yet. Add one with New semester... in Allocations.` | Project and Title columns only, a row `No semesters. Add one with New semester.` spanning the table; no Total row |
| No projects | `No projects. Add one with Add project.` | same text |
| Filter matches nothing | `No project matches the filter.`; footnote counts filtered projects only | same text |
| All projects without current hours | empty-table text `No project has hours in <NAME>.` plus the footnote | normal |
| Accounting property missing | Projects tab not listed (unchanged) | same |

## 10. Keyboard and accessibility

- Sub-tabs: `ul.nav.nav-tabs` with `role="tablist"`, links with `role="tab"`, `aria-selected`, `aria-controls` the view container (`role="tabpanel"`); Enter activates as on the main tabs. No arrow-key roving, to match the main tabs.
- Semester headers: Enter and Space open the dialog (Space is added).
- Inputs keep their `aria-label`s: `Hours of <id> in <semester>`, `Title of <id>` (now named by the project).
- Progress bar and Use bar have labels (4.1, 4.3); colour is never the only signal: exhausted has the badge, over 100 % the `!` tip and the tooltip.
- Footnote and empty-state links are real `<a href="#">` elements.

## 11. Page code (sketch)

- Split `schedulerProjectRows()` into `schedulerCurrentRows()` (allocated, filtered, ordered) and `schedulerAllocationRows()` (all, filtered, Name order); `schedulerOmittedCount()`.
- Split `schedulerProjectTotal()` into `schedulerCurrentTotal()` (HOURS, USED, PLANNED, REMAINING, TASKS, bar) and `schedulerAllocationTotal()` (per semester).
- Bring back `schedulerProjectBar(row)` and `schedulerProjectUse(row)` with Hours; `schedulerSemesterProgress()`; `schedulerSetProjectView()`.
- Bring back the `.scheduler-use*` CSS; add the sticky first column of the matrix.
- Remove the two-row grouped header and the Runs / Adjusted columns.
- `schedulerExhausted()`, the dialogs and the draft functions stay.

## 12. Page tests (`indigo_test/unit/test_scheduler_page.js`)

Changed:
- `the projects table is read by its header, ...`: totals split into the Current totals and the per-semester Allocation totals; the history link is on Used, not Adjusted.
- `the projects are ordered by name, remaining time or used time, ...`: orders `name` / `remaining` / `use` (by Used / Hours); stored `used` reads as `name`; `use` is kept.
- `the title is edited inline and sent as TITLE`: asserts the Title input only in the Allocations template; Current shows text.
- `the semester bar and the side panel follow ...`: the tile opens the Current view.
- `a project row has an id of its own, ...`: unchanged IDs, one table rendered.

New:
- The Current rows hold only allocated projects; the footnote count follows the filter; clearing the current hours with Used 0 is sent and the row leaves.
- The sub-tab defaults to Current, is stored in `scheduler_project_view`, an unknown value reads as Current; `schedulerShowProject` picks the view by the allocation.
- The Use bar: percentages, planned capped at Hours, over 100 % red with the tooltip texts, Hours 0.
- The elapsed progress: a mid value, clamped at 0 and 100, none for open or no current semester.
- Selection: Adjust and Delete disabled when the selected project is not a row of the shown view; focus on an input selects the row.
- Template checks: `role="tab"` / `aria-selected`, the semester header answers Enter and Space, the empty-state texts of section 9.

Unchanged: the cell draft tests, the dialog tests, End now, Add project, Adjust, Delete, the answer note, the tab listing.

## 13. Guide (`indigo_docs/INDIGO_SCHEDULER_GUIDE.md`)

- The web page, side panel bullet: the tile opens the Current semester view of the Projects tab.
- Tasks bullet: a known project opens its row in the Projects tab, in the view where it is listed.
- Projects bullet rewritten in two parts: the common top (switch, notes); **Current semester** (bar with progress and End now, the table, the Use bar, order, Adjust and Delete, the footnote); **Allocations** (matrix, Title, column headers and the Semester dialog, ended and current columns, Total row, New semester..., Delete, that past use is in the History balance rows). The cell rules (decimal or `18h30`, pale yellow, red, `set 0 instead`) are written once and referred to.
- The section "Projects, semesters and hours" names properties only and needs no change.

## 14. Open questions (recommended default in brackets)

1. Should the chosen sub-tab survive a reload? [Yes, stored in `localStorage` like the project order; a fresh browser starts in Current.]
2. Title edited only in Allocations, read-only in Current? [Yes, for the reason in section 8.]
3. Adjust only in the Current view, as listed? A project with hours only in an ended semester then cannot be adjusted from the page. [Add Adjust... to the Allocations toolbar as well, same dialog; this is a small addition beyond the listed buttons and needs your approval.]
4. Runs and Adjusted dropped as columns, shown in the tooltip of Used, with Used as the history link? [Yes.]
5. Planned segment of the Use bar: hatched as the old bar, or a plain lighter green? [Hatched, the old look.]
6. Over 100 %: the old red `!` tip only, or the used segment turned red too? [Both: the segment red and the tip.]
7. Sticky Project column in the Allocations matrix? [Yes; it is a small CSS rule.]
