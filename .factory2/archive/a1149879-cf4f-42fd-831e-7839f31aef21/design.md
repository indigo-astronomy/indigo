# Design: project IDs, titles and expiry at the semester switch

Revision 2. The owner decided that project IDs are constant: there is no rename and there are no aliases or former IDs. This revision removes the rename part of revision 1.

Ticket a1149879-cf4f-42fd-831e-7839f31aef21 covers `indigo_agent_scheduler` (project time accounting) and `scheduler.html`.

Out of scope:

- `indigo_agent_planner`.
- Uploaded task text, which the scheduler never changes.
- `@semester`, and deriving the semester from the ID.

Settled with the owner:

- The project ID is the `@project` value assigned by the committee. It is constant.
- The ID stays the FITS `PROPID` and the project folder name. The scheduler assigns no ID of its own.
- The tie to a semester is the allocation (`QUOTA` / `NEXT_QUOTA`).
- The title belongs only to the accounting record.
- At the switch, a project expires unless it has `NEXT_QUOTA` or the continues flag. Expiring is the default.

The open questions for the owner are in section 9. Each has a recommendation, and the text assumes that recommendation.

## 1. Current state (code read)

- The data structures in `indigo_agent_scheduler_accounting.h`:
  - `scheduler_project` is { used, name[57], quota, used_time }.
  - `scheduler_next_quota` is { used, name[57], quota }. It is one table for two things: the next quotas of current projects, keyed by the name, and the next-only projects.
- Every lookup goes through `scheduler_accounting_find()`, which trims the name and ignores ASCII case. `resolve()` caches `slot+1` per task by `generation`.
- `name_valid()` today accepts 1 to 56 FITS characters, a quote counting as two, without `|` or control characters. A task `@project` is parsed by `parse_fits_text()` and is not restricted further.
- Configuration (`persist.c:63-97`): the agent saves one temporary `AGENT_SCHEDULER_PROJECT` per row and replays it through `set_project(config_reader = true)`.
  - A current project gets `PROJECT, QUOTA, ADJUST, NOTE, USED[, NEXT_QUOTA]`.
  - A next-only project gets `PROJECT, NEXT_QUOTA`.
  - An item missing from a request reads as `""` (`request_text()`).
  - `indigo_property_match_changeable()` does not check items, so a restore-only item need not be defined in the published property.
- The switch is `scheduler_accounting_switch()`, from e6e132d4 / eaa8f079b:
  - Queued quotas replace the current ones.
  - **Every other project keeps its quota.** This ticket changes that rule.
  - Next-only projects are added.
  - USED becomes 0.

## 2. Project ID rule

| | Rule |
|---|---|
| New ID | `^[A-Za-z0-9.-]{1,56}$` after trimming, e.g. `2027A-001`, `P112.C-0034`. Matching ignores ASCII case, and the first spelling is kept, as today. |
| Applies to | A new project added by `AGENT_SCHEDULER_PROJECT` (QUOTA) and a new next-only project (NEXT_QUOTA alone). |
| Not applied to | A request that names an existing project. A legacy project still takes QUOTA, ADJUST, TITLE and the other items. |
| Configuration restore | An ID that breaks the rule but passes the old `name_valid()` still loads. The agent logs `Project 'M31 survey' does not follow the project ID rule (1 to 56 ASCII letters, digits, dots and dashes)` with INDIGO_DRIVER_LOG. Only an entry that fails the old rule is dropped, as today. Such a project keeps its ID for as long as it exists. To move to a committee ID, the operator adds a new project and deletes the old one. |
| Refusal | Alert `Project '<id>' rejected: a project ID is 1 to 56 ASCII letters, digits, dots and dashes`. It replaces the `'\|'` and control-character messages for client requests. |
| Tasks | `@project` parsing is unchanged: any FITS text is accepted, and PROPID keeps it. A task whose `@project` breaks the rule matches no project unless a legacy project has that spelling. While the accounting is on, such a task is `DEFERRED` with `unknown project`. |

Implementation: add `project_id_valid(name, error)` next to `name_valid()`. `scheduler_accounting_set()` and `set_next_quota()` get a `bool legacy` parameter. It is true only from the config reader, and it selects which rule a *new* entry must pass.

## 3. TITLE

- **Item.** A new item `TITLE` of `AGENT_SCHEDULER_PROJECT`, labelled `Title (empty = keep, - = clear)`, macro `AGENT_SCHEDULER_PROJECT_TITLE_ITEM_NAME "TITLE"`.
- **Value.** Trimmed UTF-8 of 1 to 127 bytes (`SCHEDULER_TITLE_SIZE 128`), without `|` or control characters. Tabs and line feeds are refused, not replaced. An invalid title gets `Project '<id>' rejected: TITLE has at most 127 bytes, without '|' or control characters`. Empty keeps the title, `-` clears it.
- **Combinations.** TITLE may come with any other item, or alone for an existing project. A new project still needs QUOTA. A new next-only project needs NEXT_QUOTA; it keeps the title in its `scheduler_next_quota` entry and carries it through the switch.
- **Storage and configuration.** The title is stored in `scheduler_project.title` and `scheduler_next_quota.title`. The configuration saves it only when it is not empty, so a configuration without titles stays byte-identical to today's.
- **Where it shows.** Column `TITLE`, right after `PROJECT` in `AGENT_SCHEDULER_PROJECTS`, `-` for none. It is not written to tasks, FITS headers, history rows, balances or messages; messages use the ID. NOTE stays the reason of ADJUST.
- **Messages.** A request that only changes the title answers `Project '<id>' title '<title>'` or `Project '<id>' title cleared`. The other messages do not change.

## 4. Expiry at the switch and the continues flag

### 4.1 Flag

- A new text item `CONTINUES` of `AGENT_SCHEDULER_PROJECT`, labelled `Continues into the next semester (yes/no, empty = keep)`, macro `AGENT_SCHEDULER_PROJECT_CONTINUES_ITEM_NAME "CONTINUES"`. The name is open as Q4.
- It takes `yes` or `no`, ignoring case. Empty keeps the value, and the default is `no`. Any other value gets `Project '<id>' rejected: CONTINUES must be 'yes' or 'no'`.
- It is allowed on current and next-only projects and is carried through the switch. It stays set until it is set to `no`, so a long programme sets it once.
- The configuration saves `CONTINUES` `yes` only when it is set.

### 4.2 The switch, per current project

| Project has | At the switch |
|---|---|
| a `NEXT_QUOTA` | QUOTA becomes the queued quota. An expired project becomes active again. Counted as **replaced**. |
| no NEXT_QUOTA, `CONTINUES yes`, not expired | QUOTA is kept, which is today's behaviour (Q1). Counted as **continued**. |
| no NEXT_QUOTA, `CONTINUES no` | It **expires**: QUOTA becomes 0 and STATE `expired`. Counted as **expired**. |
| already expired, no NEXT_QUOTA | It stays expired and is not counted again. |
| next-only entry | It becomes a project with its quota, title and flag, as today. Counted as **added**. |

USED becomes 0 for every project, as today. `AGENT_SCHEDULER_SEMESTER_COMMAND.RESET` expires nothing: it is not a switch and has no next quotas (Q3).

### 4.3 The expired project (Q2: it keeps its row)

- **Stored state.** `scheduler_project.expired = true`, QUOTA 0, USED 0. The title and flag stay, and the project still counts toward the 256 projects.
- **Start rule.**
  - A new block `ACCOUNT_EXPIRED` is checked after `ACCOUNT_UNKNOWN_PROJECT` and before `ACCOUNT_EXHAUSTED`.
  - FLAGS gets `project expired`, and the reason is `project '<id>' has expired, it has no quota in semester '<name>'`.
  - The project's tasks are `DEFERRED` and keep their text.
  - The plan gets `account_left` 0, so none of its runs are planned.
- **Revival.** A `QUOTA` request clears `expired` and answers with the ordinary quota message. So does a `NEXT_QUOTA`, at the following switch.
- **ADJUST** on an expired project is refused: `Project '<id>' rejected: it has expired, give it a QUOTA first`.
- **Delete.** `AGENT_SCHEDULER_DELETE_PROJECT` removes it.
- **Configuration.** A restore-only item `EXPIRED` `yes` is saved only while the project is expired. Macro `AGENT_SCHEDULER_PROJECT_EXPIRED_ITEM_NAME "EXPIRED"`.

### 4.4 NEXT_QUOTA "-" and messages

- `-` still removes a queued quota. The reply changes from `keeps its quota` to one of:
  - `Project '<id>' has no quota in the next semester, it continues with its quota` (CONTINUES yes);
  - `Project '<id>' has no quota in the next semester, it expires at the switch` (otherwise).
- The `semester` event reason becomes `semester '<next>' follows '<name>', <start> to <end|open>, used time of <n> projects cleared, <r> quotas replaced, <c> quotas continued, <e> projects expired, <a> projects added`.
- The switch message becomes `Semester '<next>' <start> to <end> follows '<name>', <r> quotas replaced, <c> quotas continued, <e> projects expired, <a> projects added, the used time of <n> projects was cleared`.
- There is no per-project `expire` event kind. The closing `balance` events written just before the switch name each project's final state.

### 4.5 API

`scheduler_accounting_switch(acc, &replaced, &continued, &expired, &added)` and `scheduler_accounting_next_counts()` gain the `continued` and `expired` counts. The page also uses the expected counts, see section 6.

## 5. Properties, configuration and migration

| Property | Change |
|---|---|
| `AGENT_SCHEDULER_PROJECT` | The published items go from 6 to 8: `PROJECT, QUOTA, ADJUST, NOTE, USED, NEXT_QUOTA, TITLE, CONTINUES`. The restore-only `EXPIRED` is read only from the configuration and is not published (Q3). New macros: `..._TITLE_ITEM_NAME`, `..._CONTINUES_ITEM_NAME`, `..._EXPIRED_ITEM_NAME`. |
| `AGENT_SCHEDULER_DELETE_PROJECT` | Unchanged. |
| `AGENT_SCHEDULER_PROJECTS` | See the header and values below this table. `SCHEDULER_PROJECTS_HEADER` and `_NEXT_HEADER` change. Clients find columns by name in HEADER, as documented. |
| `AGENT_SCHEDULER_HISTORY` | No new kind. The `semester` reason gets the continued and expired counts. |
| Tasks FLAGS | A new block `project expired` (select.h and the FLAGS docs). |

The new `AGENT_SCHEDULER_PROJECTS` header is `PROJECT | TITLE | QUOTA | USED | PLANNED | REMAINING | TASKS | STATE | CONTINUES`. While a semester is queued, `| NEXT` is appended. The new and changed values:

- TITLE is the title, or `-` for none.
- STATE is `active`, `exhausted`, `expired` or `next`.
- CONTINUES is `yes` or `no`.
- NEXT is the queued quota, `continues` (the project keeps its quota), `expires`, or `-` for a project that has already expired.

Examples:

```text
2027A-001 | M31 deep survey | 20h00 | 3h15 | 2h00 | 16h45 | 4 | active | no | expires
2027A-014 | Lunar occultations | - | - | - | - | 2 | next | no | 10h00
```

`DRIVER_VERSION` goes from `0x03000067` to `0x03000068`.

Configuration, per project, in listing order as today. Items in brackets are written only when not empty or not the default:

```text
current:   PROJECT, QUOTA, ADJUST, NOTE, USED, [NEXT_QUOTA], [TITLE], [CONTINUES=yes], [EXPIRED=yes]
next-only: PROJECT, NEXT_QUOTA, [TITLE], [CONTINUES=yes]
```

- **Restore.** An item that is present replaces the value; an item that is missing keeps it. This is today's rule that a restore replays on top of the running state. `EXPIRED yes` sets expired.
- **Migration.** A configuration from today has none of the new items, so it loads with no titles, no continues flags and nothing expired. Legacy IDs load with the warning from section 2. A configuration that uses no new feature saves byte-identical to today's, so the existing check that unconfigured accounting leaves the file as before still holds.
- **Downgrade.** An older agent ignores the unknown items. Expired projects then load as projects with quota 0, which shows them as `exhausted`.
- **Semesters queued by the e6e132d4 code.** A semester queued and saved by that code will now expire the projects that have no NEXT_QUOTA. That code is committed only on this branch and has not been released, so no migration step is planned. The NEXT column and the messages show the effect before the switch.

## 6. Web page (`scheduler.html`)

- **Projects table.**
  - A Title column after Project, a muted `—` when empty.
  - A `continues` badge next to STATE.
  - An `expired` STATE badge, idle-state, with the title `no quota in this semester`.
  - The Next column shows the quota, `continues` (muted, with the current quota) or `expires` (warning colour).
  - A text **filter** input in the button row matches the ID or the title, ignoring case. The Total row sums only the rows shown.
- **Buttons.** `Quota` becomes `Edit`: the same dialog, now with Title, Quota, Next quota (while a semester is queued) and a "Continues into the next semester" checkbox. It sends TITLE and CONTINUES as well.
- **Add dialog.**
  - It checks the ID rule with the agent's message text, and has a Title field.
  - The ID is read-only in the Edit dialog, because IDs are constant.
  - The next-quota placeholder is `empty = expires` or `empty = continues`, depending on the checkbox.
- **Filters.** The Tasks and History project filters label their options `ID — Title` when there is a title.
- **Queued semester.** The summary line gives the counts of projects that will expire and continue, taken from the rows.

## 7. Documentation

- **`indigo_libs/indigo/indigo_names.h`:** the macros from sections 3 to 5.
- **`indigo_docs/PROPERTIES.md`:**
  - The rows `AGENT_SCHEDULER_PROJECT` (ID rule, TITLE, CONTINUES, restore-only EXPIRED, the `-` messages) and `AGENT_SCHEDULER_PROJECTS` (header and values).
  - `AGENT_SCHEDULER_SEMESTER_COMMAND`: the switch text, with expiry and continues.
  - `AGENT_SCHEDULER_HISTORY`: the `semester` reason.
  - `AGENT_SCHEDULER_ACCOUNTING`: the start rule, with expired.
- **`SCHEDULER.md`:** "Project time accounting" (ID rule, title, the expired block of the start rule) and "The next semester" (expiry, continues, the NEXT values).
- **`SCHEDULER_DATA_MODEL.md`:** the reason of the `semester` event, the PROJECTS row of the published properties, section 6 (configuration items, restore-only `EXPIRED`) and the FLAGS list.
- **`INDIGO_SCHEDULER_GUIDE.md`,** "Projects and quotas" and "Accounting rules":
  - The examples move from `M31 survey` to committee IDs, e.g. `2026B-017` with the title `M31 survey`.
  - A new paragraph "Long programmes (continues)".
  - The next-semester paragraph changes from "keeps its quota" to "expires unless it continues".
- **`README.md` files** are not touched.

## 8. Tests

Unit, `indigo_test/unit/test_agent_scheduler_accounting.c`:

- **ID rule.** Valid IDs. Refused: a space, `_`, `'`, `|`, non-ASCII and the empty ID. Lengths 56 and 57. The legacy flag accepts old names, and an existing legacy project can be changed.
- **TITLE.** Set, keep, clear (`-`), 127 and 128 bytes, `|` refused. A next-only project carries its title through the switch.
- **Switch.**
  - The replaced, continued, expired and added counts.
  - An expired project has QUOTA 0, and its block and reason are as specified.
  - A QUOTA revives an expired project, and so does a NEXT_QUOTA at the switch.
  - An already expired project is not counted again.
  - With both CONTINUES and NEXT_QUOTA, NEXT_QUOTA wins.
  - A next-only project carries its flag.
- **Rows.** The new header with and without NEXT. The TITLE, CONTINUES and NEXT values (`continues`, `expires`, `-`).

Unit, `test_agent_scheduler_select.c`: the `project expired` flag and its reason.

Integration, `indigo_test/integration/test_agent_scheduler.c`:

- `accounting_new_project_id_rule`: invalid new IDs get Alert with the message, and an existing legacy project still takes changes.
- `accounting_legacy_project_loads_from_configuration`: a hand-written configuration with `M31 survey` restores, keeps USED and charges a task.
- `accounting_title_is_published_saved_and_restored`.
- `accounting_switch_expires_projects_without_next_quota`:
  - A task of the expired project is `DEFERRED` with `project expired`.
  - A continuing project keeps its quota.
  - A QUOTA revives the expired project.
  - EXPIRED and CONTINUES survive a restart.
  - The counts appear in the event and the message.
  - It updates the expectations of `accounting_queued_semester_switches_at_end`.
- The byte-identity checks of `accounting_configuration_is_saved_and_restored` and `accounting_off_leaves_views_and_configuration_unchanged` stay. Their expected PROJECTS header changes.
- Existing cases whose project names break the rule are adjusted.

Page, `indigo_test/unit/test_scheduler_page.js`:

- The Title column, the filter and the Total.
- Add-dialog ID validation.
- The Edit dialog: ID read-only, sends TITLE and CONTINUES.
- The Next column `continues` and `expires`.
- The expired badge.
- The filter option labels.
- The existing NEXT fixtures move to the new header.

Checks: the `unit` flow check (accounting, select, page) and `make -C indigo_test test-integration` for the scheduler suite. No hardware is needed.

## 9. Open questions for the owner

1. **What "continues" carries.** Does it keep the QUOTA and reset USED to 0, giving a full quota again as today? Or does it carry over the REMAINING time? *Recommendation: keep the QUOTA*, as decided. Carrying over unused time can be a later option.
2. **The expired project.** Keep its row as `expired` (QUOTA 0, revived by QUOTA, removed by Delete), or delete it at the switch? *Recommendation: keep the row*, so a forgotten NEXT_QUOTA or CONTINUES is fixed with one QUOTA request without losing the title. The cost: expired rows count toward the 256 projects until deleted.
3. **The restore-only item `EXPIRED`.** Leave it unpublished, or publish it like `USED` with the label "configuration only"? *Recommendation: unpublished.* PROJECTS already shows the state, and a generic client would show a field that does nothing.
4. **Expiry and RESET.** Should `SEMESTER_COMMAND.RESET` also expire projects? *Recommendation: no.* RESET has no next quotas, and the decision named only the switch.
5. **The flag name.** `CONTINUES`, or `CARRY_OVER` / `KEEP_QUOTA`? *Recommendation: `CONTINUES`*. It says what happens to the programme and is the owner's own word.

## 10. Risks and size

- **The switch changes behaviour.** Expiry is the default, so a forgotten NEXT_QUOTA stops a programme. Mitigations: the NEXT column shows `expires` before the switch, the switch message counts the expired projects, and QUOTA revives a project (Q2).
- **Legacy IDs stay.** A project saved with a legacy ID keeps it, because IDs are constant. Moving it to a committee ID means adding a new project and deleting the old one, which loses its USED for the semester unless an ADJUST carries the used time over. This is documented in the guide.
- **The AGENT_SCHEDULER_PROJECTS header changes.** It breaks only clients that read columns by position; the documented contract is by name.
- **Size: medium.** About 250 to 350 lines of C (accounting.c/.h, commands.c, persist.c, publish.c, select.c, scheduler.c, names.h), about 120 lines of page code, about 300 lines of tests and 5 documents. One implementer is enough. Difficulty: medium to high, because the restore path and the committed switch semantics change.
