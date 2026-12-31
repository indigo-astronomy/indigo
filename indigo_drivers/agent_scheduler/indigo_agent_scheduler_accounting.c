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

/** INDIGO Scheduler agent project time accounting
 \file indigo_agent_scheduler_accounting.c
 */

#include <stdio.h>
#include <string.h>

#include "indigo_agent_scheduler_accounting.h"
#include "indigo_agent_scheduler_plan.h"
#include "indigo_agent_scheduler_records.h"

// every project is an account of the plan
typedef char projects_fit_accounts[SCHEDULER_MAX_PROJECTS == SCHEDULER_PLAN_MAX_ACCOUNTS ? 1 : -1];

void scheduler_accounting_init(scheduler_accounting *acc) {
	memset(acc, 0, sizeof(*acc));
	scheduler_semesters_init(&acc->semesters);
	scheduler_projects_init(&acc->projects);
}

scheduler_account_block scheduler_accounting_check(const scheduler_accounting *acc, scheduler_task *task, int duration, time_t now, char *reason, size_t size) {
	char iso[SCHEDULER_ISO_SIZE], hours[32];
	if (*task->header.project == 0) {
		snprintf(reason, size, "no project given, the accounting runs only tasks of known projects");
		return ACCOUNT_NO_PROJECT;
	}
	int account = scheduler_projects_resolve(&acc->projects, task);
	if (account == 0) {
		snprintf(reason, size, "project '%s' is not known", task->header.project);
		return ACCOUNT_UNKNOWN_PROJECT;
	}
	const scheduler_project *project = acc->projects.slots + account - 1;
	int current = scheduler_semesters_at(&acc->semesters, now);
	if (current < 0) {
		int next = scheduler_semesters_next(&acc->semesters, now);
		if (next >= 0) {
			scheduler_time_to_iso(acc->semesters.slots[next].start, iso, sizeof(iso));
			snprintf(reason, size, "no current semester, '%s' starts at %s", acc->semesters.slots[next].name, iso);
		} else {
			snprintf(reason, size, "no current semester");
		}
		return ACCOUNT_NO_SEMESTER;
	}
	const scheduler_semester *semester = acc->semesters.slots + current;
	const scheduler_allocation *allocation = &acc->ledger.cells[account - 1][current];
	if (!allocation->set) {
		snprintf(reason, size, "project '%s' has no hours in semester '%s'", project->id, semester->name);
		return ACCOUNT_NO_HOURS;
	}
	long long remaining = scheduler_allocation_remaining(allocation);
	if (remaining <= 0) {
		scheduler_hours_text(remaining, false, hours, sizeof(hours));
		snprintf(reason, size, "project '%s' hours exhausted in semester '%s' (%s)", project->id, semester->name, hours);
		return ACCOUNT_EXHAUSTED;
	}
	// a run that ends exactly at the first second after END is allowed
	if (semester->end != 0 && now + duration > scheduler_semester_until(semester)) {
		scheduler_time_to_iso(semester->end, iso, sizeof(iso));
		snprintf(reason, size, "semester '%s' ends at %s, before the run can finish", semester->name, iso);
		return ACCOUNT_SEMESTER_ENDS;
	}
	*reason = 0;
	return ACCOUNT_OK;
}

const char *scheduler_account_flag(scheduler_account_block block) {
	static const char *flags[] = { NULL, "no project", "unknown project", "no semester", "no hours", "hours exhausted", "semester ends" };
	return flags[block];
}

bool scheduler_accounting_waits(const scheduler_accounting *acc, scheduler_task *task, scheduler_account_block block, time_t now) {
	if (block != ACCOUNT_NO_SEMESTER && block != ACCOUNT_SEMESTER_ENDS) {
		return false;
	}
	int account = scheduler_projects_resolve(&acc->projects, task);
	int next = scheduler_semesters_next(&acc->semesters, now);
	if (account == 0 || next < 0) {
		return false;
	}
	const scheduler_allocation *allocation = &acc->ledger.cells[account - 1][next];
	return allocation->set && scheduler_allocation_remaining(allocation) > 0;
}

void scheduler_accounting_plan_task(const scheduler_accounting *acc, scheduler_task *task, time_t now, int *account, long long *left, time_t *latest_end) {
	*account = 0;
	*left = 0;
	*latest_end = 0;
	int slot = scheduler_projects_resolve(&acc->projects, task);
	int current = scheduler_semesters_at(&acc->semesters, now);
	if (slot == 0 || current < 0 || !acc->ledger.cells[slot - 1][current].set) {
		return;
	}
	*account = slot;
	*left = scheduler_allocation_remaining(&acc->ledger.cells[slot - 1][current]);
	*latest_end = scheduler_semester_until(acc->semesters.slots + current);
}

void scheduler_accounting_unplanned_text(const scheduler_accounting *acc, scheduler_task *task, int why, time_t now, char *text, size_t size) {
	int current = scheduler_semesters_at(&acc->semesters, now);
	const char *semester = current >= 0 ? acc->semesters.slots[current].name : "";
	if (why == 1) {
		int slot = scheduler_projects_resolve(&acc->projects, task);
		snprintf(text, size, "the hours of project '%s' in semester '%s' are taken by the planned runs", slot > 0 ? acc->projects.slots[slot - 1].id : task->header.project, semester);
		return;
	}
	char iso[SCHEDULER_ISO_SIZE] = "", next_iso[SCHEDULER_ISO_SIZE];
	if (current >= 0) {
		scheduler_time_to_iso(acc->semesters.slots[current].end, iso, sizeof(iso));
	}
	int length = snprintf(text, size, "semester '%s' ends at %s, before the run can finish", semester, iso);
	int next = scheduler_semesters_next(&acc->semesters, now);
	if (next >= 0 && length >= 0 && (size_t)length < size) {
		scheduler_time_to_iso(acc->semesters.slots[next].start, next_iso, sizeof(next_iso));
		snprintf(text + length, size - length, "; semester '%s' starts at %s", acc->semesters.slots[next].name, next_iso);
	}
}

void scheduler_accounting_row(const scheduler_accounting *acc, int project, int semester, long long planned, int tasks, char *row, size_t size) {
	const scheduler_project *entry = acc->projects.slots + project;
	const char *title = *entry->title ? entry->title : "-";
	const scheduler_allocation *allocation = semester >= 0 ? &acc->ledger.cells[project][semester] : NULL;
	if (allocation == NULL || !allocation->set) {
		snprintf(row, size, "%s | %s | - | - | - | - | - | - | %d | no allocation", entry->id, title, tasks);
		return;
	}
	char hours[32], runs[32], adjusted[32], used[32], planned_text[32], remaining_text[32];
	long long remaining = scheduler_allocation_remaining(allocation);
	scheduler_hours_text(allocation->hours, false, hours, sizeof(hours));
	scheduler_hours_text(allocation->runs, false, runs, sizeof(runs));
	scheduler_hours_signed(allocation->adjusted, adjusted, sizeof(adjusted));
	scheduler_hours_text(scheduler_allocation_used(allocation), false, used, sizeof(used));
	scheduler_hours_text(planned, false, planned_text, sizeof(planned_text));
	scheduler_hours_text(remaining, false, remaining_text, sizeof(remaining_text));
	snprintf(row, size, "%s | %s | %s | %s | %s | %s | %s | %s | %d | %s", entry->id, title, hours, runs, adjusted, used, planned_text, remaining_text, tasks, remaining > 0 ? "active" : "exhausted");
}
