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
// the largest QUOTA and ADJUST in hours
#define SCHEDULER_HOURS_LIMIT						100000
// the header of AGENT_SCHEDULER_PROJECTS
#define SCHEDULER_PROJECTS_HEADER				"PROJECT | QUOTA | USED | PLANNED | REMAINING | TASKS | STATE"

/** A project: its name as it was first given, trimmed, its quota and the time used in the semester, in seconds.
 */
typedef struct {
	bool used;
	char name[SCHEDULER_FITS_TEXT_SIZE];
	long long quota;
	long long used_time;
} scheduler_project;

/** The accounting: whether it is on, the semester (start and end 0 when not set) and the projects; generation changes with every add and delete of a project and is never 0.
 */
typedef struct {
	bool enabled;
	char semester_name[SCHEDULER_SEMESTER_NAME_SIZE];
	time_t start, end;
	scheduler_project projects[SCHEDULER_MAX_PROJECTS];
	unsigned generation;
} scheduler_accounting;

/** Why a task may not start while the accounting is on, in the order the start rule checks them.
 */
typedef enum {
	ACCOUNT_OK = 0,
	ACCOUNT_NO_PROJECT,
	ACCOUNT_UNKNOWN_PROJECT,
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

/** The start rule: whether a run of the task of duration seconds may start at now, with the reason when it may not. A task needs @project, a known project with REMAINING above 0, a semester START at or before now, an END that has not passed and a run that ends at or before END; the duration need not fit into REMAINING.
 */
extern scheduler_account_block scheduler_accounting_check(const scheduler_accounting *acc, scheduler_task *task, int duration, time_t now, char *reason, size_t size);

/** The FLAGS entry of a block: "no project", "unknown project", "quota exhausted", "no semester", "semester ended"; NULL for ACCOUNT_OK.
 */
extern const char *scheduler_account_flag(scheduler_account_block block);

/** Parse hours as a decimal number, an optional sign, digits and an optional fraction, locale independent, within min to max hours; the result in whole seconds. False for any other text, an empty one included.
 */
extern bool scheduler_hours_parse(const char *text, double min, double max, long long *seconds);

/** The hours of seconds as "<h>.<6 digits>", locale independent, as the configuration saves QUOTA and USED.
 */
extern void scheduler_hours_decimal(long long seconds, char *text, size_t size);

/** Add a project or change a known one, matched as scheduler_accounting_find() does, which keeps its spelling: a QUOTA (has_quota), an ADJUST added to USED with its note (has_adjust) and a USED that replaces the used time (has_used, from the configuration only). The name is trimmed and must be 1 to 56 FITS characters, a quote counting as two, without '|' or control characters; a new project needs a QUOTA, an ADJUST needs a note and must not make USED negative, at most SCHEDULER_MAX_PROJECTS projects. Returns the slot, or -1 with the reason in error and the table unchanged.
 */
extern int scheduler_accounting_set(scheduler_accounting *acc, const char *name, bool has_quota, long long quota, bool has_adjust, long long adjust, const char *note, bool has_used, long long used, char *error, size_t size);

/** Delete the project of the name; returns its former slot, -1 when it is not known.
 */
extern int scheduler_accounting_delete(scheduler_accounting *acc, const char *name);

/** Charge seconds to the project of the name; returns the slot, -1 when the project is not known.
 */
extern int scheduler_accounting_charge(scheduler_accounting *acc, const char *name, long long seconds);

/** Start a new semester: USED of every project becomes 0 and the quotas are kept, START becomes now when it is empty or not after now. Returns the count of projects, -1 with the table unchanged while END is set and not after now.
 */
extern int scheduler_accounting_reset(scheduler_accounting *acc, time_t now);

/** Set the semester from the texts of AGENT_SCHEDULER_SEMESTER: a name of 0 to 40 bytes without '|' or control characters, not empty while START is set; START and END empty or "YYYY-MM-DDTHH:MM:SSZ", END after START when both are set. False with the reason in error and the semester unchanged.
 */
extern bool scheduler_accounting_set_semester(scheduler_accounting *acc, const char *name, const char *start, const char *end, char *error, size_t size);

/** The slots of the projects sorted by name without regard to ASCII case; returns their count.
 */
extern int scheduler_accounting_order(const scheduler_accounting *acc, int *slots);

/** The row of a project in AGENT_SCHEDULER_PROJECTS, SCHEDULER_PROJECTS_HEADER, with the planned seconds and the count of tasks given: "M31 survey | 20h00 | 3h15 | 2h00 | 16h45 | 4 | active".
 */
extern void scheduler_accounting_row(const scheduler_accounting *acc, int slot, long long planned, int tasks, char *row, size_t size);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_accounting_h */
