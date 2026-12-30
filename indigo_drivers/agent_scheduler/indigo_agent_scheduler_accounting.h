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

/** INDIGO Scheduler agent project time accounting: the semesters, the projects and their allocations, the start rule, the plan input of a task and the rows of AGENT_SCHEDULER_PROJECTS, see SCHEDULER.md "Project time accounting"
 \file indigo_agent_scheduler_accounting.h
 */

#ifndef agent_scheduler_accounting_h
#define agent_scheduler_accounting_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_task.h"
#include "indigo_agent_scheduler_semesters.h"
#include "indigo_agent_scheduler_projects.h"
#include "indigo_agent_scheduler_ledger.h"

#ifdef __cplusplus
extern "C" {
#endif

// the header of AGENT_SCHEDULER_PROJECTS
#define SCHEDULER_PROJECTS_HEADER				"PROJECT | TITLE | HOURS | RUNS | ADJUSTED | USED | PLANNED | REMAINING | TASKS | STATE"

/** The accounting: whether it is on, the semesters, the projects and their allocations.
 */
typedef struct {
	bool enabled;
	scheduler_semesters semesters;
	scheduler_projects projects;
	scheduler_ledger ledger;
} scheduler_accounting;

/** Why a task may not start while the accounting is on, in the order the start rule checks them.
 */
typedef enum {
	ACCOUNT_OK = 0,
	ACCOUNT_NO_PROJECT,
	ACCOUNT_UNKNOWN_PROJECT,
	ACCOUNT_NO_SEMESTER,
	ACCOUNT_NO_HOURS,
	ACCOUNT_EXHAUSTED,
	ACCOUNT_SEMESTER_ENDS
} scheduler_account_block;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** Accounting off, no semester, no project.
 */
extern void scheduler_accounting_init(scheduler_accounting *acc);

/** The start rule, SCHEDULER.md "Start rule": whether a run of the task of duration seconds may start at now, with the reason when it may not. A task needs @project, a known project, a current semester, hours of the project in it with REMAINING above 0 and, in a semester with an END, a run that ends by the first second after END; the duration need not fit into REMAINING.
 */
extern scheduler_account_block scheduler_accounting_check(const scheduler_accounting *acc, scheduler_task *task, int duration, time_t now, char *reason, size_t size);

/** The FLAGS entry of a block: "no project", "unknown project", "no semester", "no hours", "hours exhausted", "semester ends"; NULL for ACCOUNT_OK.
 */
extern const char *scheduler_account_flag(scheduler_account_block block);

/** Whether a task blocked with block at now only waits for the next semester: "no semester" or "semester ends", and its project has REMAINING above 0 in the first semester that starts after now.
 */
extern bool scheduler_accounting_waits(const scheduler_accounting *acc, scheduler_task *task, scheduler_account_block block, time_t now);

/** The plan input of a task of a project with hours in the current semester at now: the account (project slot + 1), its REMAINING and the first second after the semester END (0 for an open semester); all 0 otherwise.
 */
extern void scheduler_accounting_plan_task(const scheduler_accounting *acc, scheduler_task *task, time_t now, int *account, long long *left, time_t *latest_end);

/** The reason of a task the plan leaves out for the accounting: why 1, the hours of its project are taken by the planned runs; why 2, the current semester ends before the run can finish, with the next semester when one follows.
 */
extern void scheduler_accounting_unplanned_text(const scheduler_accounting *acc, scheduler_task *task, int why, time_t now, char *text, size_t size);

/** The row of a project in AGENT_SCHEDULER_PROJECTS for the semester slot (-1 for none), with the planned seconds and the count of tasks given: "2026B-017 | M31 survey | 20h00 | 3h00 | +0h15 | 3h15 | 2h00 | 16h45 | 4 | active", STATE "active" or "exhausted"; without an allocation "P1 | - | - | - | - | - | - | - | 2 | no allocation".
 */
extern void scheduler_accounting_row(const scheduler_accounting *acc, int project, int semester, long long planned, int tasks, char *row, size_t size);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_accounting_h */
