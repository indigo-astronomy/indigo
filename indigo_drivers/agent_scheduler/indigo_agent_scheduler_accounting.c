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

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32) || defined(_MSC_VER)
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_accounting.h"
#include "indigo_agent_scheduler_plan.h"
#include "indigo_agent_scheduler_records.h"

// every project is an account of the plan
typedef char projects_fit_accounts[SCHEDULER_MAX_PROJECTS == SCHEDULER_PLAN_MAX_ACCOUNTS ? 1 : -1];

void scheduler_accounting_init(scheduler_accounting *acc) {
	memset(acc, 0, sizeof(*acc));
	acc->generation = 1;
}

// the text without the leading and trailing spaces, cut to size
static void trimmed(const char *text, char *result, size_t size) {
	while (*text == ' ' || *text == '\t') {
		text++;
	}
	size_t length = strlen(text);
	while (length > 0 && (text[length - 1] == ' ' || text[length - 1] == '\t')) {
		length--;
	}
	if (length >= size) {
		length = size - 1;
	}
	memcpy(result, text, length);
	result[length] = 0;
}

int scheduler_accounting_find(const scheduler_accounting *acc, const char *name) {
	char key[SCHEDULER_FITS_TEXT_SIZE + 8];
	trimmed(name != NULL ? name : "", key, sizeof(key));
	if (*key == 0) {
		return -1;
	}
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (acc->projects[i].used && !strcasecmp(acc->projects[i].name, key)) {
			return i;
		}
	}
	return -1;
}

int scheduler_accounting_resolve(const scheduler_accounting *acc, scheduler_task *task) {
	if (acc->generation != 0 && task->account_generation == acc->generation) {
		return task->account;
	}
	int slot = scheduler_accounting_find(acc, task->header.project);
	task->account = slot + 1;
	task->account_generation = acc->generation;
	return task->account;
}

long long scheduler_accounting_remaining(const scheduler_project *project) {
	return project->quota - project->used_time;
}

scheduler_account_block scheduler_accounting_check(const scheduler_accounting *acc, scheduler_task *task, int duration, time_t now, char *reason, size_t size) {
	char iso[SCHEDULER_ISO_SIZE], hours[32];
	if (*task->header.project == 0) {
		snprintf(reason, size, "no @project, accounting is on");
		return ACCOUNT_NO_PROJECT;
	}
	int account = scheduler_accounting_resolve(acc, task);
	if (account == 0) {
		snprintf(reason, size, "project '%s' is not known", task->header.project);
		return ACCOUNT_UNKNOWN_PROJECT;
	}
	const scheduler_project *project = acc->projects + account - 1;
	long long remaining = scheduler_accounting_remaining(project);
	if (remaining <= 0) {
		scheduler_hours_text(remaining, false, hours, sizeof(hours));
		snprintf(reason, size, "project '%s' quota exhausted (%s)", project->name, hours);
		return ACCOUNT_EXHAUSTED;
	}
	if (acc->start == 0) {
		snprintf(reason, size, "no semester start set");
		return ACCOUNT_NO_SEMESTER;
	}
	if (acc->start > now) {
		scheduler_time_to_iso(acc->start, iso, sizeof(iso));
		snprintf(reason, size, "semester starts at %s", iso);
		return ACCOUNT_NO_SEMESTER;
	}
	if (acc->end != 0 && acc->end <= now) {
		scheduler_time_to_iso(acc->end, iso, sizeof(iso));
		snprintf(reason, size, "semester ended at %s", iso);
		return ACCOUNT_SEMESTER_ENDED;
	}
	// a run that ends exactly at END is allowed
	if (acc->end != 0 && now + duration > acc->end) {
		scheduler_time_to_iso(acc->end, iso, sizeof(iso));
		snprintf(reason, size, "semester ends at %s, before the run can finish", iso);
		return ACCOUNT_SEMESTER_ENDED;
	}
	*reason = 0;
	return ACCOUNT_OK;
}

const char *scheduler_account_flag(scheduler_account_block block) {
	static const char *flags[] = { NULL, "no project", "unknown project", "quota exhausted", "no semester", "semester ended" };
	return flags[block];
}

bool scheduler_hours_parse(const char *text, double min, double max, long long *seconds) {
	char value[64];
	trimmed(text != NULL ? text : "", value, sizeof(value));
	const char *c = value;
	if (*c == '+' || *c == '-') {
		c++;
	}
	int digits = 0;
	while (isdigit((unsigned char)*c)) {
		c++;
		digits++;
	}
	if (*c == '.') {
		c++;
		while (isdigit((unsigned char)*c)) {
			c++;
			digits++;
		}
	}
	if (digits == 0 || *c != 0) {
		return false;
	}
	double hours = indigo_atod(value);
	if (!isfinite(hours) || hours < min || hours > max) {
		return false;
	}
	*seconds = llround(hours * 3600);
	return true;
}

void scheduler_hours_decimal(long long seconds, char *text, size_t size) {
	// micro-hours, so 3.6 ms per unit keeps every whole second through llround(hours * 3600)
	long long micro = llround((double)seconds * 1000000.0 / 3600.0);
	long long magnitude = micro < 0 ? -micro : micro;
	snprintf(text, size, "%s%lld.%06lld", micro < 0 ? "-" : "", magnitude / 1000000, magnitude % 1000000);
}

// a project name: 1 to 56 FITS characters, a quote counting as two, no '|' and no control characters
static bool name_valid(const char *name, char *error, size_t size) {
	size_t length = 0;
	for (const char *c = name; *c; c++) {
		if ((unsigned char)*c < 0x20 || *c == 0x7f) {
			snprintf(error, size, "Project rejected: the name must not contain control characters");
			return false;
		}
		if (*c == '|') {
			snprintf(error, size, "Project rejected: the name must not contain '|'");
			return false;
		}
		length += *c == '\'' ? 2 : 1;
	}
	if (length == 0 || length >= SCHEDULER_FITS_TEXT_SIZE) {
		snprintf(error, size, "Project rejected: the name must be 1 to %d characters, a quote counting as two", SCHEDULER_FITS_TEXT_SIZE - 1);
		return false;
	}
	return true;
}

int scheduler_accounting_set(scheduler_accounting *acc, const char *name, bool has_quota, long long quota, bool has_adjust, long long adjust, const char *note, bool has_used, long long used, char *error, size_t size) {
	char key[INDIGO_VALUE_SIZE];
	trimmed(name != NULL ? name : "", key, sizeof(key));
	if (!name_valid(key, error, size)) {
		return -1;
	}
	int slot = scheduler_accounting_find(acc, key);
	if (slot < 0 && !has_quota) {
		snprintf(error, size, "Project '%s' rejected: a new project needs a QUOTA", key);
		return -1;
	}
	if (has_adjust && (note == NULL || *note == 0)) {
		snprintf(error, size, "Project '%s' rejected: an ADJUST needs a NOTE", key);
		return -1;
	}
	if (has_used && used < 0) {
		snprintf(error, size, "Project '%s' rejected: USED must not be negative", key);
		return -1;
	}
	long long used_time = has_used ? used : slot >= 0 ? acc->projects[slot].used_time : 0;
	if (has_adjust && used_time + adjust < 0) {
		snprintf(error, size, "Project '%s' rejected: the adjustment would make USED negative", key);
		return -1;
	}
	if (slot < 0) {
		for (int i = 0; i < SCHEDULER_MAX_PROJECTS && slot < 0; i++) {
			if (!acc->projects[i].used) {
				slot = i;
			}
		}
		if (slot < 0) {
			snprintf(error, size, "Project rejected: at most %d projects", SCHEDULER_MAX_PROJECTS);
			return -1;
		}
		scheduler_project *project = acc->projects + slot;
		memset(project, 0, sizeof(*project));
		project->used = true;
		// name_valid() keeps the name below the size
		memcpy(project->name, key, strlen(key) + 1);
		acc->generation = acc->generation + 1 == 0 ? 1 : acc->generation + 1;
	}
	scheduler_project *project = acc->projects + slot;
	if (has_quota) {
		project->quota = quota;
	}
	project->used_time = used_time + (has_adjust ? adjust : 0);
	return slot;
}

int scheduler_accounting_delete(scheduler_accounting *acc, const char *name) {
	int slot = scheduler_accounting_find(acc, name);
	if (slot >= 0) {
		memset(acc->projects + slot, 0, sizeof(scheduler_project));
		acc->generation = acc->generation + 1 == 0 ? 1 : acc->generation + 1;
	}
	return slot;
}

int scheduler_accounting_charge(scheduler_accounting *acc, const char *name, long long seconds) {
	int slot = scheduler_accounting_find(acc, name);
	if (slot >= 0) {
		acc->projects[slot].used_time += seconds;
	}
	return slot;
}

int scheduler_accounting_reset(scheduler_accounting *acc, time_t now) {
	if (acc->end != 0 && acc->end <= now) {
		return -1;
	}
	int count = 0;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (acc->projects[i].used) {
			acc->projects[i].used_time = 0;
			count++;
		}
	}
	if (acc->start == 0 || acc->start <= now) {
		acc->start = now;
	}
	return count;
}

bool scheduler_accounting_set_semester(scheduler_accounting *acc, const char *name, const char *start, const char *end, char *error, size_t size) {
	char semester[INDIGO_VALUE_SIZE], start_text[INDIGO_VALUE_SIZE], end_text[INDIGO_VALUE_SIZE];
	time_t start_time = 0, end_time = 0;
	trimmed(name != NULL ? name : "", semester, sizeof(semester));
	trimmed(start != NULL ? start : "", start_text, sizeof(start_text));
	trimmed(end != NULL ? end : "", end_text, sizeof(end_text));
	if (strlen(semester) >= SCHEDULER_SEMESTER_NAME_SIZE) {
		snprintf(error, size, "Semester rejected: the name has at most %d characters", SCHEDULER_SEMESTER_NAME_SIZE - 1);
		return false;
	}
	for (const char *c = semester; *c; c++) {
		if ((unsigned char)*c < 0x20 || *c == 0x7f || *c == '|') {
			snprintf(error, size, "Semester rejected: the name must not contain '|' or control characters");
			return false;
		}
	}
	if (*start_text && !scheduler_iso_to_time(start_text, &start_time)) {
		snprintf(error, size, "Semester rejected: START '%s' is not YYYY-MM-DDTHH:MM:SSZ", start_text);
		return false;
	}
	if (*end_text && !scheduler_iso_to_time(end_text, &end_time)) {
		snprintf(error, size, "Semester rejected: END '%s' is not YYYY-MM-DDTHH:MM:SSZ", end_text);
		return false;
	}
	if (start_time != 0 && end_time != 0 && end_time <= start_time) {
		snprintf(error, size, "Semester rejected: END must be after START");
		return false;
	}
	if (start_time != 0 && *semester == 0) {
		snprintf(error, size, "Semester rejected: a semester with a start needs a name");
		return false;
	}
	snprintf(acc->semester_name, sizeof(acc->semester_name), "%s", semester);
	acc->start = start_time;
	acc->end = end_time;
	return true;
}

int scheduler_accounting_order(const scheduler_accounting *acc, int *slots) {
	int count = 0;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (!acc->projects[i].used) {
			continue;
		}
		int k = count++;
		while (k > 0 && strcasecmp(acc->projects[slots[k - 1]].name, acc->projects[i].name) > 0) {
			slots[k] = slots[k - 1];
			k--;
		}
		slots[k] = i;
	}
	return count;
}

void scheduler_accounting_row(const scheduler_accounting *acc, int slot, long long planned, int tasks, char *row, size_t size) {
	const scheduler_project *project = acc->projects + slot;
	long long remaining = scheduler_accounting_remaining(project);
	char quota[32], used[32], planned_text[32], remaining_text[32];
	scheduler_hours_text(project->quota, false, quota, sizeof(quota));
	scheduler_hours_text(project->used_time, false, used, sizeof(used));
	scheduler_hours_text(planned, false, planned_text, sizeof(planned_text));
	scheduler_hours_text(remaining, false, remaining_text, sizeof(remaining_text));
	snprintf(row, size, "%s | %s | %s | %s | %s | %d | %s", project->name, quota, used, planned_text, remaining_text, tasks, remaining > 0 ? "active" : "exhausted");
}
