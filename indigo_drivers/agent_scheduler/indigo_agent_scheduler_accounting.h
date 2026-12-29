// Copyright (c) 2026 Rumen G. Bogdanovski
// All rights reserved.
//
// You can use this software under the terms of 'INDIGO Astronomy
// open-source license' (see LICENSE.md).
//
// THIS SOFTWARE IS PROVIDED BY THE AUTHORS 'AS IS' AND ANY EXPRESS
// OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
// DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
// GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
// WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// version history
// 3.0 by Rumen G. Bogdanovski <rumenastro@gmail.com>

/** INDIGO Scheduler agent project time accounting: the project table with the quotas and the used time of the semester, the start rule, the charge and the rows of AGENT_SCHEDULER_PROJECTS, see SCHEDULER.md "Project time accounting"
 \file indigo_agent_scheduler_accounting.h
 */

#ifndef agent_scheduler_accounting_h
#define agent_scheduler_accounting_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_task.h"

#ifdef __cplusplus
extern "C" {
#endif

// the most projects, also the most accounts of a plan (SCHEDULER_PLAN_MAX_ACCOUNTS)
#define SCHEDULER_MAX_PROJECTS					256
// AGENT_SCHEDULER_SEMESTER.NAME, 0 to 40 bytes with its terminating NUL
#define SCHEDULER_SEMESTER_NAME_SIZE		41
// AGENT_SCHEDULER_PROJECT.NOTE, at most 511 bytes with its terminating NUL
#define SCHEDULER_NOTE_SIZE							512
// AGENT_SCHEDULER_PROJECT.TITLE, at most 127 bytes with its terminating NUL
#define SCHEDULER_TITLE_SIZE						128
// the largest QUOTA and ADJUST in hours
#define SCHEDULER_HOURS_LIMIT						100000
// the header of AGENT_SCHEDULER_PROJECTS
#define SCHEDULER_PROJECTS_HEADER				"PROJECT | TITLE | QUOTA | USED | PLANNED | REMAINING | TASKS | STATE | CONTINUES"
// the header of AGENT_SCHEDULER_PROJECTS while a next semester is queued
#define SCHEDULER_PROJECTS_NEXT_HEADER	"PROJECT | TITLE | QUOTA | USED | PLANNED | REMAINING | TASKS | STATE | CONTINUES | NEXT"

/** A project: its ID as it was first given, trimmed, its title, empty for none, its quota and the time used in the semester, in seconds, whether it continues into the next semester without a quota of the next semester, and whether it has expired at a switch, with QUOTA 0 until a new QUOTA.
 */
typedef struct {
	bool used;
	char name[SCHEDULER_FITS_TEXT_SIZE];
	char title[SCHEDULER_TITLE_SIZE];
	long long quota;
	long long used_time;
	bool continues;
	bool expired;
} scheduler_project;

/** A quota of the queued next semester, in seconds, for the project of the name: a current project or a next-only one, which begins with the next semester; the title and the continues flag are those of a next-only project, a current project keeps its own.
 */
typedef struct {
	bool used;
	char name[SCHEDULER_FITS_TEXT_SIZE];
	char title[SCHEDULER_TITLE_SIZE];
	long long quota;
	bool continues;
} scheduler_next_quota;

/** The accounting: whether it is on, the semester (start and end 0 when not set), the projects and the queued next semester with its quotas, kept apart from the projects, so the start rule and the charges never see them; generation changes with every add and delete of a project or a next-only project and when a next semester is queued or no longer queued, and is never 0.
 */
typedef struct {
	bool enabled;
	char semester_name[SCHEDULER_SEMESTER_NAME_SIZE];
	time_t start, end;
	scheduler_project projects[SCHEDULER_MAX_PROJECTS];
	bool next_set;
	char next_name[SCHEDULER_SEMESTER_NAME_SIZE];
	time_t next_start, next_end;
	scheduler_next_quota next_quotas[SCHEDULER_MAX_PROJECTS];
	unsigned generation;
} scheduler_accounting;

/** Why a task may not start while the accounting is on, in the order the start rule checks them.
 */
typedef enum {
	ACCOUNT_OK = 0,
	ACCOUNT_NO_PROJECT,
	ACCOUNT_UNKNOWN_PROJECT,
	ACCOUNT_EXPIRED,
	ACCOUNT_EXHAUSTED,
	ACCOUNT_NO_SEMESTER,
	ACCOUNT_SEMESTER_ENDED
} scheduler_account_block;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** An empty table: accounting off, no semester and no project, generation 1.
 */
extern void scheduler_accounting_init(scheduler_accounting *acc);

/** The slot of the project of the name, trimmed and compared without regard to ASCII case; -1 when none.
 */
extern int scheduler_accounting_find(const scheduler_accounting *acc, const char *name);

/** The slot + 1 of the project of the task's @project, 0 for none or an unknown project; the result is cached in the task while the generation of the table stays.
 */
extern int scheduler_accounting_resolve(const scheduler_accounting *acc, scheduler_task *task);

/** REMAINING of a project, QUOTA - USED in seconds, negative after an overrun.
 */
extern long long scheduler_accounting_remaining(const scheduler_project *project);

/** The start rule: whether a run of the task of duration seconds may start at now, with the reason when it may not. A task needs @project, a known project that has not expired, with REMAINING above 0, a semester START at or before now, an END that has not passed and a run that ends at or before END; the duration need not fit into REMAINING. The reason for a next-only project tells the next semester it begins with.
 */
extern scheduler_account_block scheduler_accounting_check(const scheduler_accounting *acc, scheduler_task *task, int duration, time_t now, char *reason, size_t size);

/** The FLAGS entry of a block: "no project", "unknown project", "project expired", "quota exhausted", "no semester", "semester ended"; NULL for ACCOUNT_OK.
 */
extern const char *scheduler_account_flag(scheduler_account_block block);

/** Parse hours as a decimal number, an optional sign, digits and an optional fraction, locale independent, within min to max hours; the result in whole seconds. False for any other text, an empty one included.
 */
extern bool scheduler_hours_parse(const char *text, double min, double max, long long *seconds);

/** The hours of seconds as "<h>.<6 digits>", locale independent, as the configuration saves QUOTA and USED.
 */
extern void scheduler_hours_decimal(long long seconds, char *text, size_t size);

/** Whether the name, trimmed, is a project ID: 1 to 56 ASCII letters, digits, dots and dashes.
 */
extern bool scheduler_project_id_valid(const char *name);

/** Add a project or change a known one, matched as scheduler_accounting_find() does, which keeps its spelling: a QUOTA (has_quota), which also revives an expired project, an ADJUST added to USED with its note (has_adjust), a USED that replaces the used time (has_used, from the configuration only), a title (NULL or empty keeps it, "-" clears it, otherwise 1 to 127 bytes without '|' or control characters, trimmed) and the continues flag (-1 keeps it, 0 no, 1 yes). The name of a new project is trimmed and must be a project ID, see scheduler_project_id_valid(); with legacy (the configuration) also 1 to 56 FITS characters, a quote counting as two, without '|' or control characters. A known project is changed whatever its name. A new project needs a QUOTA and takes the title and the flag of a next-only project of the name unless they are given; an ADJUST needs a note, is refused for an expired project without a QUOTA and must not make USED negative, at most SCHEDULER_MAX_PROJECTS projects with the next-only projects. Returns the slot, or -1 with the reason in error and the table unchanged.
 */
extern int scheduler_accounting_set(scheduler_accounting *acc, const char *name, bool legacy, bool has_quota, long long quota, bool has_adjust, long long adjust, const char *note, bool has_used, long long used, const char *title, int continues, char *error, size_t size);

/** Delete the project of the name together with its quota of the next semester; returns its former slot, -1 when it is not known.
 */
extern int scheduler_accounting_delete(scheduler_accounting *acc, const char *name);

/** The index of the quota of the next semester of the name, matched as scheduler_accounting_find() does; -1 when none.
 */
extern int scheduler_accounting_find_next(const scheduler_accounting *acc, const char *name);

/** Set (has_quota) or remove (clear) the quota of the next semester of the project of the name, a current project or a next-only one, and the title and the continues flag of a next-only project, as scheduler_accounting_set() takes them; a new next-only project needs a quota and a name that scheduler_accounting_set() accepts for a new project. Refused while no next semester is queued, for an invalid name or title and for a next-only project beyond SCHEDULER_MAX_PROJECTS projects with the current ones. Removing a quota that is not set changes nothing. False with the reason in error and the table unchanged.
 */
extern bool scheduler_accounting_set_next_quota(scheduler_accounting *acc, const char *name, bool legacy, bool has_quota, bool clear, long long quota, const char *title, int continues, char *error, size_t size);

/** Delete the next-only project of the name from the next semester; false when there is none.
 */
extern bool scheduler_accounting_delete_next(scheduler_accounting *acc, const char *name);

/** What the switch to the queued next semester does, see scheduler_accounting_switch(): the count of the quotas of the next semester of current projects (replaced) and of next-only projects (added), and of the current projects without one that continue (continued) or expire (expired), 0 while no next semester is queued.
 */
extern void scheduler_accounting_next_counts(const scheduler_accounting *acc, int *replaced, int *continued, int *expired, int *added);

/** Cancel the queued next semester and discard its quotas; returns the count of the quotas discarded.
 */
extern int scheduler_accounting_cancel_next(scheduler_accounting *acc);

/** End the semester now, SCHEDULER.md "End of a semester and closing balances": END becomes now when it is empty or after now, an END that has passed is kept. Returns 1 when END became now, 0 when it was kept, -1 with the reason in error and the table unchanged without a START or with a START at or after now.
 */
extern int scheduler_accounting_end(scheduler_accounting *acc, time_t now, char *error, size_t size);

/** The REASON of the closing balance of a project: "project '2026B-017' semester '2026B' closed: quota 20h00, used 21h00, remaining -1h00".
 */
extern void scheduler_accounting_balance_text(const scheduler_accounting *acc, int slot, char *text, size_t size);

/** Switch to the queued next semester, SCHEDULER.md "The next semester": its quotas replace those of the current projects, which revives an expired one, a current project without one keeps its quota when it continues and has not expired, otherwise it expires with QUOTA 0, an expired one is not counted again; a next-only project is added with its title and flag (when there is room), USED of every project becomes 0, NAME, START and END become the queued ones and the queue is emptied. Returns the count of projects, the quotas replaced, the quotas continued, the projects expired and the projects added; -1 with the table unchanged while no next semester is queued.
 */
extern int scheduler_accounting_switch(scheduler_accounting *acc, int *replaced, int *continued, int *expired, int *added);

/** Charge seconds to the project of the name; returns the slot, -1 when the project is not known.
 */
extern int scheduler_accounting_charge(scheduler_accounting *acc, const char *name, long long seconds);

/** Start a new semester: USED of every project becomes 0 and the quotas are kept, START becomes now when it is empty or not after now. Returns the count of projects, -1 with the table unchanged while END is set and not after now.
 */
extern int scheduler_accounting_reset(scheduler_accounting *acc, time_t now);

/** Set the semester and the queued next semester from the texts of AGENT_SCHEDULER_SEMESTER: a name of 0 to 40 bytes without '|' or control characters, not empty while START is set; START and END empty or "YYYY-MM-DDTHH:MM:SSZ", END after START when both are set. The next semester is queued while any of its texts is set: it needs a name other than NAME, with the rules of NAME, and a START, NEXT_END is empty or after NEXT_START, and it needs a current semester with a START and an END at or before NEXT_START. With all three next texts empty the queue is cancelled and its quotas are discarded. False with the reason in error and the semester and the queue unchanged.
 */
extern bool scheduler_accounting_set_semester(scheduler_accounting *acc, const char *name, const char *start, const char *end, const char *next_name, const char *next_start, const char *next_end, char *error, size_t size);

/** The slots of the projects sorted by name without regard to ASCII case; returns their count.
 */
extern int scheduler_accounting_order(const scheduler_accounting *acc, int *slots);

/** The rows of AGENT_SCHEDULER_PROJECTS in name order without regard to ASCII case: the projects (the slot) and, while a next semester is queued, the next-only projects (-1 - the index of the quota); returns their count.
 */
extern int scheduler_accounting_listing(const scheduler_accounting *acc, int *entries);

/** The row of a project in AGENT_SCHEDULER_PROJECTS, SCHEDULER_PROJECTS_HEADER, with the planned seconds and the count of tasks given: "2026B-017 | M31 survey | 20h00 | 3h15 | 2h00 | 16h45 | 4 | active | no", the title "-" for none, STATE "active", "exhausted" or "expired"; while a next semester is queued, SCHEDULER_PROJECTS_NEXT_HEADER, with its quota of the next semester, "continues" when the project keeps its quota, "expires" when it expires at the switch and "-" when it has expired.
 */
extern void scheduler_accounting_row(const scheduler_accounting *acc, int slot, long long planned, int tasks, char *row, size_t size);

/** The row of the next-only project of the quota index in AGENT_SCHEDULER_PROJECTS, SCHEDULER_PROJECTS_NEXT_HEADER, with the count of tasks given: "2027A-014 | Lunar occultations | - | - | - | - | 2 | next | no | 10h00".
 */
extern void scheduler_accounting_next_row(const scheduler_accounting *acc, int index, int tasks, char *row, size_t size);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_accounting_h */
