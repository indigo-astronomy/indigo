# Design: accounting with semesters, projects and allocations

Ticket 6998efa7-c624-4f38-999f-f1d2a7ce7b93, `indigo_agent_scheduler`. The model and the ten properties are those of the ticket description. This document makes them implementable. It does not reopen them.

**Revision 2**, after the owner's approval. Five changes: (1) a run must still be able to end by a closed `END` before it starts, as today; (2) `.` is written as `_` in the dynamic property names of projects and semesters alike, and semester names take the characters of project IDs; (3) `AGENT_SCHEDULER_SEMESTER_<name>` and `AGENT_SCHEDULER_PROJECT_<id>` share the group "Semesters and Projects"; (4) `AGENT_SCHEDULER_CURRENT_SEMESTER` is Idle while the accounting is off, Ok while it is on, and Alert only while it is on and no semester is current; (5) the one-time reading of today's configuration is dropped. The open questions are answered.

Read with: `indigo_drivers/agent_scheduler/indigo_agent_scheduler_accounting.[ch]` as it is now, `SCHEDULER.md` "Project time accounting" and "Persistence", and `indigo_libs/indigo_driver.c` `config_restore_handler()` (the restore replays only defined properties).

## 1. Summary

| Concept | Definition |
|---|---|
| Semester | A named period, `START` to `END` inclusive. An empty `END` makes the semester open. The second after `END` is the first one outside it. |
| Current semester | The semester that contains now. There is at most one, because semesters do not overlap. |
| Project | A constant ID, a title and the tasks whose `@project` names it. |
| Allocation | The hours of one project in one semester. It keeps its own `RUNS` (charged runs) and `ADJUSTED` (signed adjustments). `USED = RUNS + ADJUSTED` and `REMAINING = HOURS − USED`. |
| Start rule | A task of a project starts only when the project has an allocation in the current semester with `REMAINING > 0`. |
| Balance | When a semester ends, every project with an allocation in it gets one `balance` row in the history. |

No switch, no reset and no carry-over. At a boundary the current semester changes by the clock alone.

## 2. Module structure

### 2.1 Layout

Today, accounting logic lives in `_accounting.c` and also in `_commands.c` (450 lines), `_exec.c` (`semester_boundary()`, `charge_run()`), `_persist.c`, `_publish.c` (`build_projects()`, the unplanned reasons) and `_select.c`. After the change it lives in four pure units and one bus-side file. The rest of the agent reaches it through about a dozen calls.

| File | Kind | Owns |
|---|---|---|
| `indigo_agent_scheduler_semesters.c/.h` | pure, new | the semester table: the name rule, add, edit and delete with the overlap and open-last rules, the order by `START`, the cached current semester, the next boundary, the due balances, the time and `LEFT` texts |
| `indigo_agent_scheduler_projects.c/.h` | pure, new | the project table: the ID and title rules, the sorted index with binary search, add, delete, title, the task resolve cache, the property name of a project |
| `indigo_agent_scheduler_ledger.c/.h` | pure, new | the allocations (hours, runs, adjusted), set and clear hours, charge, adjust, copy, delete a row or a column, the hours parse and format helpers moved from `_accounting.c`, the encoding of an allocation for the configuration, the texts of the `allocation`, `adjust` and `balance` events |
| `indigo_agent_scheduler_accounting.c/.h` | pure, rewritten | the facade `scheduler_accounting` (enabled flag, semesters, projects, ledger), the start rule, the plan input of a task, the unplanned reasons of the accounting, the rows of `AGENT_SCHEDULER_PROJECTS` |
| `indigo_agent_scheduler_accounting_props.c/.h` | bus-side, new | every accounting property: init, define, enumerate, delete; the requests; the dynamic `SEMESTER_<name>` and `PROJECT_<id>` properties; publication of `CURRENT_SEMESTER` and `PROJECTS`; the pass step (cache, boundary timer, balances); binding a run at its start and charging it at its end; the save |

The pure units follow the rules of SCHEDULER.md "Modules". They have no `indigo_device`, no properties and no messages, and every time is a parameter. Units depend in one direction only: `semesters`, `projects` → `ledger` → `accounting` → `accounting_props`. Selection and plan include only `_accounting.h`.

### 2.2 Pure interfaces

```c
/* indigo_agent_scheduler_semesters.h */
#define SCHEDULER_MAX_SEMESTERS			64
#define SCHEDULER_SEMESTER_NAME_SIZE	33
typedef struct {
	bool used;
	char name[SCHEDULER_SEMESTER_NAME_SIZE];
	time_t start, end;			// end inclusive, 0 = open
	bool balanced;				// its balance rows are written
	unsigned serial;			// never given twice, binds a run to its semester
} scheduler_semester;
typedef struct {
	scheduler_semester slots[SCHEDULER_MAX_SEMESTERS];
	int order[SCHEDULER_MAX_SEMESTERS];	// slots by START
	int count;
	unsigned serial;			// the last serial given
	unsigned layout;			// changes on add, delete or a change of the order: the items of every PROJECT_<id>
	unsigned edits;				// changes on every add, edit and delete: invalidates the cache
	int current;				// the cache: slot or -1, valid for now in [valid_from, valid_until) while edits == cached_edits
	time_t valid_from, valid_until;
	unsigned cached_edits;
} scheduler_semesters;
void scheduler_semesters_init(scheduler_semesters *set);
bool scheduler_semester_name_valid(const char *name);
int scheduler_semesters_find(const scheduler_semesters *set, const char *name);
int scheduler_semesters_add(scheduler_semesters *set, const char *name, time_t start, time_t end, int *fixed, char *error, size_t size);
bool scheduler_semesters_edit(scheduler_semesters *set, int slot, time_t start, time_t end, char *error, size_t size);
void scheduler_semesters_delete(scheduler_semesters *set, int slot);
int scheduler_semesters_refresh(scheduler_semesters *set, time_t now);
int scheduler_semesters_at(const scheduler_semesters *set, time_t now);
int scheduler_semesters_next(const scheduler_semesters *set, time_t now);
int scheduler_semesters_due(const scheduler_semesters *set, time_t now, int *slots);
bool scheduler_semester_time_parse(const char *text, bool optional, time_t *time);
void scheduler_semester_time_text(time_t time, char *text, size_t size);
void scheduler_semester_left_text(const scheduler_semester *semester, time_t now, char *text, size_t size);
void scheduler_semester_property_name(const char *name, char *property, size_t size);
```

- `scheduler_semesters_add()` returns the new slot, or −1 with the error. In `fixed` it returns the slot of the open semester whose `END` it set, or −1.
- `scheduler_semesters_refresh()` brings the cache up to date and returns the current slot. It is O(1) while the cache holds, otherwise a binary search over `order`.
- `scheduler_semesters_at()` is the const lookup that selection uses. It reads the cache when the cache holds for `now`, and searches otherwise.
- `scheduler_semester_property_name()` builds `AGENT_SCHEDULER_SEMESTER_` followed by the name with each `.` written as `_`, see 4.1.
- `scheduler_semesters_due()` returns the semesters that ended (`end + 1 <= now`), have begun and are not yet balanced, in `START` order.

```c
/* indigo_agent_scheduler_projects.h */
#define SCHEDULER_MAX_PROJECTS			256
#define SCHEDULER_TITLE_SIZE			128
typedef struct {
	bool used;
	char id[SCHEDULER_FITS_TEXT_SIZE];
	char title[SCHEDULER_TITLE_SIZE];
} scheduler_project;
typedef struct {
	scheduler_project slots[SCHEDULER_MAX_PROJECTS];
	int order[SCHEDULER_MAX_PROJECTS];	// slots by ID, ASCII case folded
	int count;
	unsigned generation;		// changes on add and delete, never 0: the task cache
} scheduler_projects;
void scheduler_projects_init(scheduler_projects *table);
bool scheduler_project_id_valid(const char *id);
bool scheduler_project_title_valid(const char *title);
int scheduler_projects_find(const scheduler_projects *table, const char *id);
int scheduler_projects_resolve(const scheduler_projects *table, scheduler_task *task);
int scheduler_projects_add(scheduler_projects *table, const char *id, const char *title, char *error, size_t size);
void scheduler_projects_delete(scheduler_projects *table, int slot);
bool scheduler_projects_set_title(scheduler_projects *table, int slot, const char *title, char *error, size_t size);
void scheduler_project_property_name(const char *id, char *name, size_t size);
```

- `scheduler_projects_find()` trims the ID and runs a binary search. It returns the slot or −1.
- `scheduler_projects_resolve()` returns the slot + 1, or 0. The result is cached in the task while the generation stays the same.
- `scheduler_project_property_name()` builds `AGENT_SCHEDULER_PROJECT_` followed by the ID with each `.` written as `_`, see 4.1.

```c
/* indigo_agent_scheduler_ledger.h */
#define SCHEDULER_HOURS_LIMIT			100000
typedef struct {
	bool set;
	long long hours, runs, adjusted;	// seconds
} scheduler_allocation;
typedef struct {
	scheduler_allocation cells[SCHEDULER_MAX_PROJECTS][SCHEDULER_MAX_SEMESTERS];
} scheduler_ledger;
long long scheduler_allocation_used(const scheduler_allocation *allocation);
long long scheduler_allocation_remaining(const scheduler_allocation *allocation);
bool scheduler_ledger_set_hours(scheduler_ledger *ledger, int project, int semester, bool set, long long hours, char *error, size_t size);
void scheduler_ledger_charge(scheduler_ledger *ledger, int project, int semester, long long seconds);
bool scheduler_ledger_adjust(scheduler_ledger *ledger, int project, int semester, long long seconds, char *error, size_t size);
int scheduler_ledger_copy(scheduler_ledger *ledger, int from, int to, int *projects);
void scheduler_ledger_clear_project(scheduler_ledger *ledger, int project);
void scheduler_ledger_clear_semester(scheduler_ledger *ledger, int semester);
bool scheduler_hours_parse(const char *text, double min, double max, long long *seconds);
void scheduler_hours_decimal(long long seconds, char *text, size_t size);
void scheduler_allocation_encode(const scheduler_allocation *allocation, char *text, size_t size);
bool scheduler_allocation_decode(const char *text, scheduler_allocation *allocation);
void scheduler_ledger_allocation_text(const char *project, const char *semester, const scheduler_allocation *before, const scheduler_allocation *after, const char *copied_from, char *text, size_t size);
void scheduler_ledger_adjust_text(const char *project, const char *semester, long long seconds, const char *note, char *text, size_t size);
void scheduler_ledger_balance_text(const char *project, const char *semester, const scheduler_allocation *allocation, char *text, size_t size);
```

- `scheduler_ledger_set_hours()` refuses `set == false` while `runs != 0 || adjusted != 0`.
- `scheduler_ledger_adjust()` needs an allocation and refuses a result with `USED < 0`.
- `scheduler_ledger_copy()` copies the hours of every project that has an allocation in `from` into `to`, with `runs` and `adjusted` set to 0. It returns the count and fills `projects`.
- `scheduler_hours_parse()` and `scheduler_hours_decimal()` move here unchanged.
- `scheduler_allocation_encode()` writes `"<hours> <runs> <adjusted>"` in decimal hours.

```c
/* indigo_agent_scheduler_accounting.h (rewritten) */
typedef struct {
	bool enabled;
	scheduler_semesters semesters;
	scheduler_projects projects;
	scheduler_ledger ledger;
} scheduler_accounting;
typedef enum {
	ACCOUNT_OK = 0,
	ACCOUNT_NO_PROJECT,
	ACCOUNT_UNKNOWN_PROJECT,
	ACCOUNT_NO_SEMESTER,
	ACCOUNT_NO_HOURS,
	ACCOUNT_EXHAUSTED,
	ACCOUNT_SEMESTER_ENDS
} scheduler_account_block;
void scheduler_accounting_init(scheduler_accounting *acc);
scheduler_account_block scheduler_accounting_check(const scheduler_accounting *acc, scheduler_task *task, int duration, time_t now, char *reason, size_t size);
const char *scheduler_account_flag(scheduler_account_block block);
void scheduler_accounting_plan_task(const scheduler_accounting *acc, scheduler_task *task, time_t now, int *account, long long *left, time_t *latest_end);
void scheduler_accounting_unplanned_text(const scheduler_accounting *acc, scheduler_task *task, int why, time_t now, char *text, size_t size);
void scheduler_accounting_row(const scheduler_accounting *acc, int project, int semester, long long planned, int tasks, char *row, size_t size);
```

- `scheduler_accounting_check()` keeps today's signature, so `scheduler_task_deferred()` and its callers do not change.
- `scheduler_accounting_plan_task()` fills today's plan fields `account`, `account_left` and `latest_end`. The plan module and its tests stay as they are.
- `scheduler_accounting_unplanned_text()` replaces the text building in `_publish.c` (`why`: 1 is hours taken, 2 is the semester end).

### 2.3 Bus-side interface (`indigo_agent_scheduler_accounting_props.h`)

```c
void accounting_attach(indigo_device *device);
void accounting_detach(indigo_device *device);
void accounting_enumerate(indigo_device *device, indigo_client *client, indigo_property *property);
indigo_property *accounting_target(indigo_device *device, indigo_client *client, indigo_property *property);
bool accounting_request(indigo_device *device, indigo_property *target, indigo_property *request, bool config_reader);
void accounting_save(indigo_device *device);
void accounting_step(indigo_device *device, time_t now);
void accounting_publish(indigo_device *device, const scheduler_model *model);
void accounting_run_started(indigo_device *device, scheduler_task *task, scheduler_record *run);
void accounting_run_finished(indigo_device *device, scheduler_task *task, bool success, long long measured);
const scheduler_accounting *accounting_model(indigo_device *device);
```

- `accounting_attach()` initialises the fixed properties and the table. `accounting_detach()` deletes and releases every accounting property, the dynamic ones included.
- `accounting_target()` returns the property a request changes, fixed or dynamic. It returns NULL for other properties.
- `accounting_request()` returns true when it handled the request.
- `accounting_save()` writes the configuration block of section 6.1.
- `accounting_step()` is the pass step that replaces `step_accounting()` and `semester_boundary()`.
- `accounting_publish()` publishes `PROJECTS` and `CURRENT_SEMESTER` when they are dirty.
- `accounting_model()` returns NULL while the accounting is off, for `build_model()`.

The bus-side state is one struct `scheduler_accounting_agent` in `scheduler_private_data`, replacing `accounting`, `semester_state`, `semester_closed`, `projects_listed` and the six property pointers. It holds:

- the `scheduler_accounting`;
- the fixed property pointers;
- `indigo_property *semester_properties[64]` and `*project_properties[256]`, indexed by slot;
- the run binding (project ID and semester serial);
- the dirty flags (`projects_dirty`, `current_dirty`);
- the layout the project properties were defined for.

`scheduler_accounting_agent` is about 560 KiB. Most of it is the dense ledger: 256 × 64 × 32 bytes. The private data is heap-allocated at attach, so this costs nothing per pass.

### 2.4 What leaves the other files

| File | Removed | Replaced by |
|---|---|---|
| `indigo_agent_scheduler.c` | init of `ACCOUNTING`, `SEMESTER`, `SEMESTER_COMMAND`, `PROJECT`, `DELETE_PROJECT`, `PROJECTS` and `RESTORE_STATE.SEMESTER_CLOSED`; their define, enumerate and release lines; their entries in `own_property()` | `accounting_attach()`, `accounting_enumerate()`, `accounting_target()`, `accounting_detach()`; `build_model()` uses `accounting_model()` |
| `indigo_agent_scheduler_commands.c` | the section "Project time accounting" (`set_accounting()` … `delete_project()`), its five dispatch branches, `SEMESTER_CLOSED` in `restore_state()` | one `accounting_request()` branch; `restore_state()` no longer reads `SEMESTER_CLOSED` |
| `indigo_agent_scheduler_exec.c` | `semester_boundary()`, the body of `step_accounting()`, `charge_run()`, the project lookup in `begin_run_record()` | `accounting_step()`, `accounting_run_finished()`, `accounting_run_started()`; `task_run_in_progress()` stays and is used by the accounting |
| `indigo_agent_scheduler_persist.c` | the accounting block of `save_config()`, `SEMESTER_CLOSED` of `RESTORE_STATE` | `accounting_save()`; `write_event()` stays as the generic event writer |
| `indigo_agent_scheduler_publish.c` | `build_projects()`, the text of the accounting reasons in the unplanned loop | `accounting_publish()`, `scheduler_accounting_unplanned_text()` |
| `indigo_agent_scheduler_select.c` | the accounting block of `plan_task_input()` | `scheduler_accounting_plan_task()` |
| `indigo_agent_scheduler_internal.h` | the accounting property macros and fields, `close_semester()`, `switch_semester()`, `semester_boundary()` | one `scheduler_accounting_agent accounting;` field and `#include "indigo_agent_scheduler_accounting_props.h"` |
| `indigo_agent_scheduler_records.c/.h` | none | the kind `allocation` added; `end` is no longer written but is still read from old logs |

### 2.5 Project files

| Project | Change |
|---|---|
| `indigo.xcodeproj/project.pbxproj` | add the 8 new files to the agent_scheduler group: `_semesters.c/.h`, `_projects.c/.h`, `_ledger.c/.h`, `_accounting_props.c/.h`. Add the 4 new `.c` files to both Sources build phases that build `indigo_agent_scheduler_accounting.c` today. Add the new unit tests `test_agent_scheduler_semesters.c`, `test_agent_scheduler_projects.c` and `test_agent_scheduler_ledger.c` to the group of `test_agent_scheduler_accounting.c`. |
| `indigo_agent_scheduler.vcxproj` | `ClCompile` for the 4 new `.c` files and `ClInclude` for the 4 new headers |
| `indigo_agent_scheduler.vcxproj.filters` | the same 8 entries in the source and header filters |
| `indigo_test/Makefile` | three new unit targets in `UNIT_TESTS`, with header dependencies like `test_agent_scheduler_accounting` |

The driver Makefile compiles every `.c` file of the directory, so it does not change. `DRIVER_VERSION` goes from `0x03000069` to `0x0300006A`.

## 3. Data structures and efficiency

| Need | Structure | Cost |
|---|---|---|
| 1024 tasks, 256 projects, 64 semesters | fixed slot arrays; the ledger is dense, `cells[project][semester]` | O(1) cell access; about 512 KiB, allocated once |
| Project of a task | the task cache `account`/`account_generation` (kept) over `scheduler_projects_find()`, a binary search on `order` | O(1) per task per pass; O(log 256) after a project is added or deleted |
| Project from a request or a run | `scheduler_projects_find()` | O(log n) |
| Current semester | cache `current`, `[valid_from, valid_until)`, `cached_edits` | O(1) per check; recomputed only at a boundary (`valid_until`) or after an edit; `check_at_start()` wakes the pass at `valid_until` |
| Semester by name | linear search over at most 64 | requests only, never per task |
| RUNS, ADJUSTED, USED, REMAINING | stored per allocation, changed by charge, adjust and hours edits; USED and REMAINING computed in O(1) | never recomputed from the history |
| PLANNED and TASKS per project | computed from the plan runs and the task slots only when `projects_dirty` is set (new plan, task added, deleted or edited, charge, adjust, hours, semester change, current semester change) | O(runs + tasks) per change, not per pass |
| `PROJECTS` rows | built only when dirty; each row is compared with its item and set only if it differs; redefined only when the project set changes (generation) | one update per change |
| `PROJECT_<id>` | values updated in place; one property redefined when its title (label) changes; all redefined only when `semesters.layout` changes (semester added, deleted or reordered) | |
| `SEMESTER_<name>` | updated in place on edit; defined on add, deleted on delete | |
| `CURRENT_SEMESTER` | updated when a value changes: `LEFT` has a resolution of an hour, and a minute in the last day | at most one update per minute |
| Configuration | one copy per semester and one per project with only its allocations (section 6.1) | about 50 bytes per allocation |

Memory of the dynamic properties: a text item is about 2.2 KiB. Each project property has `1 + semester count` items and is resized with `indigo_resize_property()` when a semester is added, so memory grows with what is actually configured. 20 projects in 6 semesters take about 300 KiB. The bound of 256 × 65 items would take about 37 MiB. That is only possible in theory, and it is why the semester bound is 64 and not more.

## 4. Properties

Group `Accounting` for the fixed properties. The dynamic `SEMESTER_<name>` and `PROJECT_<id>` share the group `Semesters and Projects` (`SEMESTERS_AND_PROJECTS_GROUP` in `_internal.h`, next to `ACCOUNTING_GROUP`). `rw` properties answer every request Busy, then Ok or Alert. A refusal is Alert with the message and changes nothing, the request is atomic. Item values are trimmed.

| # | Name | Label | Type, perm | Items (name: label) | State |
|---|---|---|---|---|---|
| 1 | `AGENT_SCHEDULER_ACCOUNTING` | Project time accounting | switch rw, one of many | `ENABLED`: Enabled, `DISABLED`: Disabled | unchanged |
| 2 | `AGENT_SCHEDULER_CURRENT_SEMESTER` | Current semester | text ro | `NAME`: Name, `START`: Start (UTC), `END`: End (UTC), `LEFT`: Time left, `NEXT`: Next semester | Idle while the accounting is off; while it is on, Ok while a semester is current and Alert otherwise |
| 3 | `AGENT_SCHEDULER_ADD_SEMESTER` | Add semester | text rw | `NAME`: Name, `START`: Start (UTC, YYYY-MM-DDTHH:MM:SSZ), `END`: End (UTC, empty = open), `COPY_FROM`: Copy hours from (semester, optional) | emptied after every request |
| 4 | `AGENT_SCHEDULER_SEMESTER_<name>` | Semester `<name>` | text rw | `START`: Start (UTC), `END`: End (UTC, empty = open) | values kept; Alert after a refusal shows the kept values |
| 5 | `AGENT_SCHEDULER_DELETE_SEMESTER` | Delete semester | text rw | `NAME`: Name, item hint `warn_on_set:"Delete the semester? The hours of every project in it are deleted, the history keeps the balances";` | emptied |
| 6 | `AGENT_SCHEDULER_ADD_PROJECT` | Add project | text rw | `PROJECT`: Project ID, `TITLE`: Title (optional) | emptied |
| 7 | `AGENT_SCHEDULER_PROJECT_<id>` | `<id> <title>` (`<id>` alone without a title) | text rw | `TITLE`: Title, then one item per semester in `START` order, named by the semester: Hours in `<semester>`; empty = no allocation | values kept |
| 8 | `AGENT_SCHEDULER_DELETE_PROJECT` | Delete project | text rw | `PROJECT`: Project | emptied |
| 9 | `AGENT_SCHEDULER_ADJUST` | Adjust used time | text rw | `PROJECT`: Project, `SEMESTER`: Semester (empty = current), `HOURS`: Hours (+ charge, - refund), `NOTE`: Note (required) | emptied |
| 10 | `AGENT_SCHEDULER_PROJECTS` | Projects | text ro | `HEADER`, then `%d` per project in ID order | always Ok |

Definition order at attach, which generic clients show: 1, 2, 10, 3, 5, 6, 8, 9. The dynamic properties are defined after them.

### 4.1 Names and their rules

- `INDIGO_NAME_SIZE` is 128. `AGENT_SCHEDULER_PROJECT_` (24) + an ID of at most 56 is 80. `AGENT_SCHEDULER_SEMESTER_` (25) + a name of at most 32 is 57. Both fit.
- **Property names.** `indigo_prop_tool` splits `device.property.item` at the first two dots, so a dot in a property name would make it unreachable. In `AGENT_SCHEDULER_SEMESTER_<name>` and `AGENT_SCHEDULER_PROJECT_<id>` each `.` is written as `_`: `P112.C-0034` gives `AGENT_SCHEDULER_PROJECT_P112_C-0034`, `2026.2` gives `AGENT_SCHEDULER_SEMESTER_2026_2`. The label, the items, the requests, the configuration and every message keep the real name. Neither names nor IDs may contain `_`, so the mapping is one to one; two names that differ only in ASCII case are already the same semester or project. The add requests still compare the mapped property names without regard to case, as a guard (`Semester '<name>' rejected: it exists`, `Project '<id>' rejected: it exists`).
- **Semester name**: 1 to 32 ASCII letters, digits, dots and dashes, the characters of project IDs. It is trimmed, unique without regard to ASCII case, and is not `TITLE` or `PROJECT` in any case, because those are item names of `PROJECT_<id>` and of its saved copy. The name is constant, there is no rename. Examples: `2026B`, `2027A`, `P112`, `2026.2`, `2027-spring`. As an item name of the project properties it keeps its dots: item names are not split by `indigo_prop_tool` (`set` and `get` read them after the second dot up to `=` or `;`), and the INDIGO XML and JSON protocols carry them as plain strings.
- **Project ID**: as today, 1 to 56 ASCII letters, digits, dots and dashes. It is matched trimmed and without regard to ASCII case, and keeps the spelling it was added with. Its property name follows the rule above.
- **Title**: as today, at most 127 bytes of UTF-8 without `|` or control characters. Empty means no title, the `-` convention is gone because the item now holds the value itself.
- **Hours**: decimal hours from 0 to 100000, locale independent (`scheduler_hours_parse()`). `ADJUST.HOURS` goes from −100000 to 100000 and is not 0. Shown as `20h00`, signed as `+1h30`.
- **Times**: `YYYY-MM-DDTHH:MM:SSZ` (UTC), as today.

### 4.2 indigo_names.h

Added:

```
AGENT_SCHEDULER_CURRENT_SEMESTER_PROPERTY_NAME		"AGENT_SCHEDULER_CURRENT_SEMESTER"
AGENT_SCHEDULER_CURRENT_SEMESTER_NAME_ITEM_NAME	"NAME"
AGENT_SCHEDULER_CURRENT_SEMESTER_START_ITEM_NAME	"START"
AGENT_SCHEDULER_CURRENT_SEMESTER_END_ITEM_NAME	"END"
AGENT_SCHEDULER_CURRENT_SEMESTER_LEFT_ITEM_NAME	"LEFT"
AGENT_SCHEDULER_CURRENT_SEMESTER_NEXT_ITEM_NAME	"NEXT"
AGENT_SCHEDULER_ADD_SEMESTER_PROPERTY_NAME		"AGENT_SCHEDULER_ADD_SEMESTER"
AGENT_SCHEDULER_ADD_SEMESTER_NAME_ITEM_NAME		"NAME"
AGENT_SCHEDULER_ADD_SEMESTER_START_ITEM_NAME		"START"
AGENT_SCHEDULER_ADD_SEMESTER_END_ITEM_NAME		"END"
AGENT_SCHEDULER_ADD_SEMESTER_COPY_FROM_ITEM_NAME	"COPY_FROM"
AGENT_SCHEDULER_ADD_SEMESTER_BALANCED_ITEM_NAME	"BALANCED"		// configuration only
AGENT_SCHEDULER_DELETE_SEMESTER_PROPERTY_NAME		"AGENT_SCHEDULER_DELETE_SEMESTER"
AGENT_SCHEDULER_DELETE_SEMESTER_NAME_ITEM_NAME	"NAME"
AGENT_SCHEDULER_ADD_PROJECT_PROPERTY_NAME		"AGENT_SCHEDULER_ADD_PROJECT"
AGENT_SCHEDULER_ADD_PROJECT_PROJECT_ITEM_NAME		"PROJECT"
AGENT_SCHEDULER_ADD_PROJECT_TITLE_ITEM_NAME		"TITLE"
AGENT_SCHEDULER_ADJUST_PROPERTY_NAME			"AGENT_SCHEDULER_ADJUST"
AGENT_SCHEDULER_ADJUST_PROJECT_ITEM_NAME		"PROJECT"
AGENT_SCHEDULER_ADJUST_SEMESTER_ITEM_NAME		"SEMESTER"
AGENT_SCHEDULER_ADJUST_HOURS_ITEM_NAME			"HOURS"
AGENT_SCHEDULER_ADJUST_NOTE_ITEM_NAME			"NOTE"
```

Changed:

- `AGENT_SCHEDULER_SEMESTER_PROPERTY_NAME` becomes `"AGENT_SCHEDULER_SEMESTER_%s"`, keeping `_START_ITEM_NAME` and `_END_ITEM_NAME`.
- `AGENT_SCHEDULER_PROJECT_PROPERTY_NAME` becomes `"AGENT_SCHEDULER_PROJECT_%s"`, keeping `_TITLE_ITEM_NAME`.
- These follow the pattern of `AGENT_SCHEDULER_TASK_PROPERTY_NAME`; `%s` is the mapped name of 4.1, built only by `scheduler_semester_property_name()` and `scheduler_project_property_name()`.

Unchanged: `ACCOUNTING_*`, `DELETE_PROJECT_*`, `PROJECTS_*`.

Removed:

- `SEMESTER_NAME`, `SEMESTER_NEXT_*`;
- `SEMESTER_COMMAND_*`;
- `PROJECT_PROJECT`, `_QUOTA`, `_ADJUST`, `_NOTE`, `_USED`, `_NEXT_QUOTA`, `_CONTINUES`, `_EXPIRED`;
- `RESTORE_STATE_SEMESTER_CLOSED`.

### 4.3 Values and messages

`<ISO>` is a UTC time and `<open>` stands for the text `open`.

**CURRENT_SEMESTER**

- `NAME`, `START`, `END` (empty while open).
- `LEFT`: `12d 05h`, `5h12` in the last day, `open`, or `no current semester`.
- `NEXT`: the name of the first semester that starts after now, empty for none.
- With no current semester `NAME`, `START` and `END` are empty.
- State: Idle while `ACCOUNTING` is `DISABLED`, with the same values; while it is `ENABLED`, Ok while a semester is current and Alert while none is. Turning the accounting on or off republishes the state.
- A change at a boundary is published with a message: `Semester '<name>' is current, <start> to <end|open>` or `No semester is current`.

**ADD_SEMESTER** is refused (Alert) with `Semester '<name>' rejected: <reason>`. The reasons, in the order they are checked:

| Check | Reason |
|---|---|
| name | `a semester name is 1 to 32 ASCII letters, digits, dots and dashes, not TITLE or PROJECT` |
| duplicate | `it exists` |
| start missing | `START is required` |
| start format | `START '<text>' is not YYYY-MM-DDTHH:MM:SSZ` (the same for `END`) |
| order | `END must be after START` |
| open semester | `only the last semester can be open, '<later>' starts at <ISO>` |
| overlap | `it overlaps '<other>', <start> to <end\|open>` |
| copy source | `COPY_FROM '<from>' is not a semester` |

At the limit the message is `Semester rejected: at most 64 semesters`.

Success: `Semester '<name>' added, <start> to <end|open>`, followed by `; semester '<open>' now ends at <ISO>` when an open semester was closed, and by `; the hours of <n> projects were copied from '<from>'`.

**SEMESTER_<name>**

- A missing item keeps its value. Refused with `Semester '<name>' rejected: <reason>`, the same reasons without the name check and the duplicate check.
- Success: `Semester '<name>' <start> to <end|open>`.
- Appended when it applies: `; it has ended, its balances follow`, or `; it is current again, its balances are written again when it ends` (a balanced semester whose `END` moved after now).

**DELETE_SEMESTER**

- `Semester '<name>' not found`.
- Success: `Semester '<name>' deleted, the hours of <n> projects were removed`.
- For the current semester, appended: `; no task of a project starts until a semester is current`.

**ADD_PROJECT**

- Refused with `Project '<id>' rejected: a project ID is 1 to 56 ASCII letters, digits, dots and dashes` (unchanged), `Project '<id>' rejected: it exists`, `Project '<id>' rejected: TITLE has at most 127 bytes, without '|' or control characters` (unchanged), or `Project rejected: at most 256 projects`.
- Success: `Project '<id>' added`.

**PROJECT_<id>** changes only the items the request names. An item that is neither `TITLE` nor a semester, matched without regard to case, refuses the request.

| Case | Message |
|---|---|
| not a semester | `Project '<id>' rejected: '<item>' is not a semester` |
| hours | `Project '<id>' rejected: the hours '<text>' of semester '<sem>' are not a number from 0 to 100000` |
| clearing used hours | `Project '<id>' rejected: it used <USED> in semester '<sem>', set 0 instead` |
| clearing with a run going on | `Project '<id>' rejected: the run of task '<task>' is charged to semester '<sem>', set 0 instead` |
| title | the TITLE text of ADD_PROJECT |
| success | the parts that changed, joined by `; `: `Project '<id>' hours in '<sem>' 20h00 (was 15h00)`, `... (new)`, `... cleared (was 20h00)`, `Project '<id>' title '<title>'`, `Project '<id>' title cleared`; with no change, Ok without a message |

**DELETE_PROJECT**

- `Project '<id>' not found` (unchanged).
- Success: `Project '<id>' deleted`, with `, its <n> tasks are deferred` when it has tasks.

**ADJUST** is refused with `Adjustment rejected: <reason>`:

| Case | Reason |
|---|---|
| unknown project | `project '<id>' not found` |
| unknown semester | `semester '<sem>' not found` |
| empty `SEMESTER` with no current semester | `no current semester, give SEMESTER` |
| no allocation | `project '<id>' has no hours in semester '<sem>'` |
| hours | `HOURS '<text>' is not a number from -100000 to 100000, other than 0` |
| note | `a NOTE is required` |
| result below zero | `it would make USED of project '<id>' in '<sem>' negative` |

Success: `Project '<id>' semester '<sem>' adjusted by +1h30 (<note>), used 4h45 of 20h00`.

**PROJECTS**

- `HEADER` `PROJECT | TITLE | HOURS | RUNS | ADJUSTED | USED | PLANNED | REMAINING | TASKS | STATE`.
- Row with an allocation in the current semester: `2026B-017 | M31 survey | 20h00 | 3h00 | +0h15 | 3h15 | 2h00 | 16h45 | 4 | active`.
- `STATE` is `active` while `REMAINING > 0` and `exhausted` otherwise.
- Without an allocation, or with no current semester: `P1 | - | - | - | - | - | - | - | 2 | no allocation`.
- `TITLE` is `-` for none and `ADJUSTED` is signed (`+0h15`, `-1h00`, `0h00`).

**Charge messages**

- `Project '<id>' hours exhausted in semester '<sem>' (<REMAINING>)` when a charge brings `REMAINING` from above 0 to 0 or below.
- `Run <id> of '<task>' was not charged: project '<id>' is not known` (unchanged).
- `Run <id> of '<task>' was not charged: semester '<sem>' was deleted`.

**Boundary message**: `Semester '<sem>' ended at <ISO>, the balances of <n> projects were written` (as today).

## 5. Semantics

### 5.1 Semesters

- **Containment.** `START <= t <= END`. `until = END + 1`. An open semester contains every t from `START`.
- **Open semesters.** At most one semester is open, and it is the last one by `START`. An open semester sets no end limit for the start rule or the plan (`latest_end = 0`).
- **Adding a later semester.** When the last semester is open and its `START` is before the new `START`, its `END` becomes new `START − 1 s`. The message says so and the `semester` event records it. When the open semester starts at or after the new `START`, the request is an overlap and is refused.
- **Overlap.** Two semesters A and B overlap when `A.START <= B.END' and B.START <= A.END'`, where `END'` is infinity for an open semester. Adding and editing both check this against every other semester. Gaps are allowed, and in a gap no semester is current.
- **Ending a semester early.** Set `END` to now through `SEMESTER_<name>.END`. The page sends the current second. An `END` in the past is accepted if it is not before `START`: the semester has then ended, and runs already charged to it stay charged.
- **Editing.** `START` and `END` of any semester can change, ended semesters included, within the rules above. An edit that changes the order by `START` changes `layout` and redefines the project properties. An edit of a balanced semester that moves its `END` after now clears `balanced`. A later end then writes its balances again.
- **Deleting.**
  - A semester that has begun and is not balanced gets its balance rows first, at now. A future semester gets none.
  - Then its allocations are cleared, the `SEMESTER_<name>` property is deleted, every project property is redefined, and a `semester` event is written.
  - The history keeps every balance row.
  - Deleting the current semester leaves no current semester until another one contains now. A run in progress that started in it is not charged at its end, and a message says so.
  - The page confirms the deletion, with stronger wording for the current semester.
- **COPY_FROM.** After a successful add, the hours of every project with an allocation in `COPY_FROM` become allocations in the new semester with `RUNS = ADJUSTED = 0`. Each copied allocation writes one `allocation` event (`, copied from '<from>'`). Nothing else is copied.

### 5.2 Allocations

- **Changing hours.** The hours of current, future and ended semesters can be changed. Hours below `USED` make `REMAINING` negative and `STATE` `exhausted`.
- **Clearing.** Emptying the item removes the allocation. That is refused while `RUNS != 0` or `ADJUSTED != 0` (`set 0 instead`), and while the run in progress is bound to that project and semester.
- **History.** Every change of hours writes one `allocation` event.
- **Deleting a project.** It works like deleting a semester: balance rows for its allocations in begun, unbalanced semesters, then the allocations and the property are removed. Its tasks become `DEFERRED` with `unknown project`.
- **A project without hours in the current semester** keeps its tasks, `DEFERRED` with `no hours`. They become eligible at the first pass after it gets hours, because the hours edit sets `plan_dirty`.

### 5.3 Start rule

The start rule applies while the accounting is on, to every task that is not a hook. The checks run in this order, and the first that fails gives the flag and the reason. The texts that still apply are kept.

| # | Condition | Flag | Reason |
|---|---|---|---|
| 1 | `@project` given | `no project` | `no project given, the accounting runs only tasks of known projects` (kept) |
| 2 | project known | `unknown project` | `project '<id>' is not known` (kept) |
| 3 | a semester is current | `no semester` | `no current semester`, or `no current semester, '<next>' starts at <ISO>` |
| 4 | the project has hours in it | `no hours` | `project '<id>' has no hours in semester '<sem>'` |
| 5 | `REMAINING > 0` | `hours exhausted` | `project '<id>' hours exhausted in semester '<sem>' (<REMAINING>)` |
| 6 | the run ends by `until` (closed semesters only) | `semester ends` | `semester '<sem>' ends at <ISO>, before the run can finish` (kept, with the name); the owner kept this rule |

The duration need not fit into `REMAINING`, as today. Everything else about deferral stays: `DEFERRED` in the task list, deferred tasks count as finished for the automatic stop, the urgent warning, hooks are never deferred, and a running task is never stopped. The flags `project expired`, `quota exhausted` and `semester ended` are gone.

### 5.4 Charge, and runs crossing a boundary

- At a run start, `accounting_run_started()` binds the run to the stored project ID and to the `serial` of the semester current at the start. This is done only while the accounting is on, the task is not a hook, and both exist.
- At a SUCCEEDED end, `accounting_run_finished()` looks up the project by ID and the semester by serial, and charges the measured time without pauses into `RUNS`.
- The charge goes to the semester the run started in, even when the run ended after that semester's `END`. That is the owner's decision.
- Failed, preempted, unsafe and aborted runs stay free.
- A deleted project or semester leaves the run uncharged, with a message. A cleared allocation cannot happen, because clearing is refused during a bound run.
- The history row carries `CHARGE` as today. The configuration is saved at the end of the pass (`schedule_save_now()`).

### 5.5 The plan near a semester end

- The plan input of a task of a project that may start has three fields:
  - `account` = project slot + 1;
  - `account_left` = `REMAINING` of its allocation in the current semester;
  - `latest_end` = `until` of the current semester, or 0 while it is open.
- The plan module is unchanged, so it plans no run that ends after a closed `END` and does not plan into the next semester.
- At the boundary the pass refreshes the cache and sets `plan_dirty`. The plan is rebuilt with the new semester and its allocations, so the preview continues after the boundary from then on. Execution loses nothing, only the preview before the boundary is shorter.
- A task left out by the end gets the reason `semester '<sem>' ends at <ISO>, before the run can finish`, with `; semester '<next>' starts at <ISO>` when a semester follows.
- A task left out by its budget gets `the hours of project '<id>' in semester '<sem>' are taken by the planned runs`.

### 5.6 Balance rows

- **When.** In `accounting_step()`, while the accounting is on and no restore is replaying:
  - every semester returned by `scheduler_semesters_due()` is balanced, in `START` order;
  - balancing waits while a task run in progress is bound to that semester, so its charge is in the balance (a hook does not hold it);
  - for each project with an allocation in the semester, in ID order, one `balance` event is written;
  - then `balanced` is set, the configuration is saved at once, and the boundary message is sent.
- **Accounting off.** Nothing is balanced. When the accounting is turned on, the semesters that ended meanwhile are balanced at the next pass, as today.
- **Ended during a restore, or while the agent was not running.**
  - The restore replays `BALANCED` with each semester, and the pass is held back during the restore as today.
  - The first pass after the restore therefore balances every semester that ended while the agent was down, each exactly once, oldest first. The row time is now and the text names the `END`.
  - A semester added already ended is balanced at the next pass, which records its hours.
- **Events.** Kind `allocation` is new. `adjust` and `balance` are kept with new texts, and `semester` is kept for structural changes. `end` is no longer written but is still parsed in old logs. The `PROJECT` column holds the project, or `-` for `semester`. `CHARGE` holds the signed seconds for `adjust`, and `-` otherwise. The `REASON` texts:

| Kind | REASON |
|---|---|
| `allocation` | `project '<id>' semester '<sem>' hours 20h00 (new)`, `... hours 20h00 (was 15h00)`, `... hours cleared (was 20h00)`, `... hours 20h00 (new), copied from '<from>'` |
| `adjust` | `project '<id>' semester '<sem>' adjusted by +1h30: <note>` |
| `balance` | `project '<id>' semester '<sem>' ended at <ISO>: hours 20h00, runs 3h00, adjusted +0h15, used 3h15, remaining 16h45` |
| `semester` | `semester '<sem>' added, <start> to <end\|open>[, '<open>' now ends at <ISO>][, hours of <n> projects copied from '<from>']`, `semester '<sem>' changed, <start> to <end\|open>`, `semester '<sem>' deleted, hours of <n> projects removed` |

## 6. Persistence

### 6.1 New format

The block is written where today's accounting block is, after `HOOKS` and before the tasks:

1. `AGENT_SCHEDULER_ACCOUNTING`, only while `ENABLED` (unchanged).
2. One temporary `AGENT_SCHEDULER_ADD_SEMESTER` per semester, in `START` order: `NAME`, `START`, `END` (empty while open), and `BALANCED` `yes` only while balanced.
3. One temporary `AGENT_SCHEDULER_ADD_PROJECT` per project, in ID order: `PROJECT`, `TITLE` only while set, and one item per allocation named by the semester. The value is `"<hours> <runs> <adjusted>"` in decimal hours, for example `2026B` = `20.000000 3.000000 0.250000`.

Dynamic properties are not saved, so the restore never depends on their definition order. The configuration reader takes `BALANCED` and the allocation items only from the configuration, as `ADD_TASK.STATUS` is taken. From a client, `ADD_PROJECT` ignores extra items and `ADD_SEMESTER` ignores `BALANCED`.

An allocation item for an unknown semester is skipped, with the log line `Saved hours of project '<id>' in unknown semester '<sem>' were skipped`. A saved semester or project that breaks a rule is skipped with a message: `The saved semester '<name>' was skipped: <reason>` and `The saved project '<id>' was skipped: <reason>`.

Saving: hours, title and semester edits use `schedule_save()`. A charge, an adjustment, a balance and a delete use `schedule_save_now()`.

### 6.2 Restart behaviour

- Semesters, projects and allocations come back with their `RUNS`, `ADJUSTED` and `BALANCED`.
- The current semester follows from the clock at the first pass.
- A charge is saved at the end of its pass, so a crash loses at most that charge (as today).
- A run that was going on at a shutdown is aborted and free (as today).
- Missing balance rows are written by the first pass after the restore (5.6).
- Today's format is not read: this part is unreleased. A configuration saved by the current branch loses its semester and projects. The restore skips the saved `AGENT_SCHEDULER_SEMESTER` and `AGENT_SCHEDULER_PROJECT` silently, because the agent no longer defines them, and `RESTORE_STATE.SEMESTER_CLOSED` is ignored. The next save writes the new format.


## 7. Web page (`indigo_server/resource/scheduler.html`)

The page finds the semesters by the prefix `AGENT_SCHEDULER_SEMESTER_` and the projects by the prefix `AGENT_SCHEDULER_PROJECT_`. `AGENT_SCHEDULER_PROJECTS` does not match that prefix. The ID of a project comes from its row in `AGENT_SCHEDULER_PROJECTS` or from the label up to the first space, and its property name comes from the same mapping as in the agent. `schedulerAccountingNames` lists the new fixed properties and the two prefixes.

| Part | Behaviour |
|---|---|
| Semester bar (top of the Projects tab and the side panel block) | from `CURRENT_SEMESTER`: a badge with `NAME` styled by the property state (idle while the accounting is off, alert while none is current), `START`–`END` or `open`, `LEFT`, and `next: <NEXT> from <START of SEMESTER_<NEXT>>`. Buttons: New semester…, End now (current, closed or open: confirms, then sends `SEMESTER_<name>.END` = now). The side-panel "projects exhausted" tile stays, from `STATE`. |
| Grid | rows are projects (filter and order as today); columns: Project, Title (editable), one column per semester in `START` order (ended ones muted, the current one highlighted), then for the current semester Runs, Adjusted, Used, Planned, Remaining, Tasks, State from `PROJECTS`. A semester column header opens the Semester dialog. The table scrolls horizontally. |
| Hours cell | an input with the hours, empty = no allocation; Enter or blur sends `PROJECT_<id>` with that item only; invalid input is marked and not sent; clearing a current-semester cell whose Used is not 0 shows the hint `set 0 instead` and is not sent; for other semesters the agent's refusal is shown. |
| Draft behaviour | the cells and the title use the mechanism of e53f510e9 and 5efe782a3 (`settingDraft`): the typed value is shown from the input until the first update of that property that is not Busy after the send; a re-render does not reset it; Alert drops the draft and shows the agent's kept value marked invalid; leaving the cell without a change drops the draft. Drafts are keyed by property and item, and are dropped when another agent is selected. |
| Adjusted | a link that opens the History tab filtered by the project (`schedulerHistoryProject(id)`), so the adjustments, the allocations and the balances of the project are listed. |
| New semester dialog | Name, Start (a date alone is expanded to `T00:00:00Z` as today), End (empty = open; a date alone becomes `T23:59:59Z`), Copy hours from (a select with `none` and the semesters, the latest first; default `none`). It checks the name rule and the overlap locally and warns `'<open>' will end at <ISO>` when the last semester is open. It sends `ADD_SEMESTER`. |
| Semester dialog | Start and End of `SEMESTER_<name>`, Save, and Delete with a confirmation; for the current semester the text is `Delete the current semester '<name>'? No task of a project starts until a semester is current.` |
| Adjust dialog | Project (the selected row), Semester (a select, default the current one), Hours (+ charge, − refund), Note (required). It sends `ADJUST`. |
| Add project / Delete project | `ADD_PROJECT` with ID and title; delete after a confirmation that names its tasks (as today). |
| Answers | the Ok message or Alert refusal of every accounting property is shown in the tab's note, as today (`schedulerAccountingMessage`), the dynamic ones included. |

Removed from the page: the semester inputs, End semester, Queue or Cancel next semester, the Next column, next-only rows, continues, expired, and the quota and next-quota fields of the project dialog.

## 8. Documentation

| Document | Sections to rewrite |
|---|---|
| `indigo_drivers/agent_scheduler/doc/SCHEDULER.md` | `Revision` (date of the change); Implementation › Modules (the accounting row becomes four pure rows) and the bus-side table (new `_accounting_props.c`, the trimmed rows of `_commands.c`, `_persist.c`, `_exec.c`, `_publish.c`); Agent properties (the groups line and the accounting rows); Persistence (the saving list, item 1 of the file contents, item 4 without `SEMESTER_CLOSED`, the loading bullet of the projects, after a restart); Project time accounting rewritten with the subsections Semesters, Projects and allocations, Start rule, Charge, Adjustments, Plans, Views, End of a semester and balances (replacing "End of a semester and closing balances" and "The next semester"); the accounting cases in Testing if listed |
| `indigo_docs/PROPERTIES.md` | Scheduler agent: the rows of `ACCOUNTING` (start rule text), the 9 new or changed rows replacing `SEMESTER`, `SEMESTER_COMMAND`, `PROJECT`; `DELETE_PROJECT`, `PROJECTS`; `RESTORE_STATE` without `SEMESTER_CLOSED`; the event list of `HISTORY`; the groups line; the source note (the new files) |
| `indigo_drivers/agent_scheduler/doc/SCHEDULER_DATA_MODEL.md` | 2.3 Event ID (the event kinds), 3 the record kind table, 4 the accounting layout, 5.7 Other properties, 6.1 Configuration, 8 Decisions items 3 and 10 |
| `indigo_docs/INDIGO_SCHEDULER_GUIDE.md` | the contents line; The web page (the Semester block and the Projects tab); "Projects and quotas" becomes "Projects, semesters and hours" (anchor and links updated) with a new walk-through (add semesters, add projects, hours in the grid, adjust, the end of a semester); Accounting rules; Messages; Reasons; What happens when the server restarts; Property reference |

The `PROPERTIES.md` update goes in the same change as the code, as the repository rules require.

## 9. Tests

### 9.1 Replaced or changed

| Test | Change |
|---|---|
| `unit/test_agent_scheduler_accounting.c` | rewritten for the facade: start rule order, flags and texts; plan input; the PROJECTS rows; unplanned texts. Its next-semester, switch, reset and end cases are deleted. |
| `unit/test_agent_scheduler_select.c` | the `accounting_on()` helper builds semesters and allocations; the existing six accounting cases are kept with the new flags and texts |
| `unit/test_agent_scheduler_plan.c` | unchanged (the plan interface is unchanged) |
| `unit/test_agent_scheduler_records.c` | `test_accounting_rows` adds the kind `allocation`, and an old `end` row still parses |
| `integration/test_agent_scheduler.c` | the 23 accounting cases are replaced by those of 9.2, `accounting_legacy_project_loads_from_configuration` among them; helpers `add_semester()`, `edit_semester()`, `delete_semester()`, `add_project()`, `set_hours()`, `adjust()`; the old helpers are deleted |
| `unit/test_scheduler_page.js` | the about 25 accounting tests are replaced by those of 9.2; the task-list and history project filters are kept |

### 9.2 New

**Unit: `test_agent_scheduler_semesters.c`**

- name rule;
- add in order and out of order;
- overlap refused;
- open semester only last;
- adding after an open semester fixes its `END`;
- edit, including the order change (`layout`);
- delete;
- current cache: hit, boundary, `valid_until`, and invalidation by edits;
- `due` order;
- `LEFT` texts;
- the 64 limit.

**Unit: `test_agent_scheduler_projects.c`**

- ID and title rules;
- binary search without regard to case and with trimming;
- insert and delete keep the order;
- the 256 limit;
- resolve cache and generation;
- property name mapping.

**Unit: `test_agent_scheduler_ledger.c`**

- hours parse, decimal and text;
- set and clear, with clearing refused while used;
- charge;
- adjust: limits and `USED < 0`;
- remaining below 0;
- copy;
- clearing a row or a column;
- encode and decode;
- the three event texts.

**Integration:**

1. `accounting_off_leaves_views_and_configuration_unchanged`
2. `accounting_defers_tasks_without_a_known_project`
3. `accounting_defers_without_current_semester_or_hours`
4. `accounting_overrun_makes_remaining_negative`
5. `accounting_charge_excludes_pauses`
6. `accounting_add_semester_fixes_the_open_end_and_refuses_overlap`
7. `accounting_copy_from_copies_hours_and_writes_events`
8. `accounting_semester_property_is_edited_in_place`
9. `accounting_project_properties_follow_the_semesters`: redefined on add and delete, updated in place on an hours edit
10. `accounting_clearing_used_hours_is_refused`
11. `accounting_adjust_writes_an_event_and_changes_adjusted`
12. `accounting_ended_semester_stays_editable`
13. `accounting_balances_at_the_semester_end`
14. `accounting_balance_waits_for_the_running_task`
15. `accounting_run_across_a_boundary_is_charged_to_its_start_semester`
16. `accounting_delete_current_semester`
17. `accounting_delete_project_defers_its_tasks`
18. `accounting_deleted_project_is_not_charged`
19. `accounting_configuration_is_saved_and_restored`: totals and `BALANCED`
20. `accounting_charge_is_saved_at_once`
21. `accounting_balances_after_restart_for_a_semester_that_ended_while_down`
22. `accounting_current_semester_follows_the_clock`: `LEFT`, `NEXT`, Idle while off, Ok and Alert while on, the boundary message
23. `accounting_unplanned_reason_names_the_semester_end`
24. `accounting_new_project_id_rule`
25. `accounting_title_is_published_saved_and_restored`
26. `accounting_dotted_names_map_to_underscores`: a project ID and a semester name with dots, their property names, their item names and their labels

Short semesters (seconds) drive the boundaries, as today's cases do.

**Page:**

- the semester bar from `CURRENT_SEMESTER`;
- the grid is read from the dynamic properties and `PROJECTS`;
- a cell edit sends one item, keeps its draft until the answer, and drops it on Alert;
- clearing a used cell is held back;
- the title is edited in place;
- the New semester dialog: date expansion, overlap and open-end warning, Copy hours from;
- the Semester dialog: edit, and delete with the current-semester confirmation;
- the Adjust dialog: required note and default semester;
- the Adjusted link opens the history filtered by the project;
- the Projects tab is listed only with the accounting;
- the property-name mapping for an ID with a dot.

The final verdict of the unit and page suites comes from `flow check` (`unit`), and the integration cases from `make -C indigo_test test-integration` scoped to `test_agent_scheduler`.

## 10. Risks, size and split

| Risk | Mitigation |
|---|---|
| Restore order with dynamic properties | only `ADD_SEMESTER` and `ADD_PROJECT` copies are saved; semesters come before projects |
| A configuration of the current branch loses its accounting | accepted by the owner: the part is unreleased (6.2) |
| Many dynamic properties in generic clients (up to 320) | their own group, "Semesters and Projects"; the agent defines them under the property mutex like the task properties |
| Enumerate size and memory at the bounds | resize with the semester count; bound 64 (section 3) |
| Boundary and timer correctness | cache with `valid_until`, `check_at_start()`, unit tests of the cache, integration 13–16 and 21 |
| A large page change | built on the existing draft and dialog code; page tests per dialog |

Size estimate:

| Part | Lines |
|---|---|
| Pure units | about 1100 new, minus 800 old |
| Bus-side unit | about 1150 new, minus about 900 from the other files |
| Unit tests | about 1100 |
| Integration tests | about 1400, replacing about 1100 |
| Page | about 800 changed |
| Page tests | about 700 |
| Docs | about 400 lines rewritten |

**Recommended split**: two sub-tickets of this ticket. Their commits land on its branch, so the parent closes when both have.

1. **Agent.** Everything in `indigo_drivers/agent_scheduler`:
   - the pure units and the façade;
   - `_accounting_props.c`, with the removals of 2.4;
   - `indigo_names.h`, the persistence and `DRIVER_VERSION`;
   - the project files;
   - the unit and integration tests;
   - `SCHEDULER.md`, `PROPERTIES.md` and `SCHEDULER_DATA_MODEL.md`.

   It is testable through the unit suite, the integration suite and `indigo_prop_tool`. The implementer should commit it in reviewable steps: pure units with their tests first, then the façade with select and plan, then the bus side. The page's Projects tab does not work until part 2 lands. That is acceptable on the unreleased branch.
2. **Page.** `scheduler.html`, `test_scheduler_page.js` and `INDIGO_SCHEDULER_GUIDE.md`. It is testable with the page suite against the property contract of part 1.

A separate "pure core" sub-ticket would not build next to today's `_accounting.c`, because both define `scheduler_project`, `scheduler_hours_parse()` and `scheduler_project_id_valid()`. So the pure units and the façade swap go in together. The mockup stage of the ticket precedes part 2 and can run in parallel with part 1.

## 11. Decisions

Answered by the owner (revision 2): the start rule of 5.3 row 6 stays; `.` becomes `_` in the dynamic property names (4.1); one group "Semesters and Projects"; `CURRENT_SEMESTER` Idle while the accounting is off; no reading of today's configuration (6.2).

Taken in this design and standing:

- `END` is inclusive, which follows from "one second before its START".
- The semester name rule of 4.1, with the characters of project IDs.
- The bound of 64 semesters.
- Balance rows are written before a begun, unbalanced semester or project is deleted.
- `semester` events record the structural changes.
- An `end` event is no longer written.
- `CURRENT_SEMESTER.NEXT` is a name only.
