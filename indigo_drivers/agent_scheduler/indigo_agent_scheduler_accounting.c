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
		snprintf(reason, size, "no project given, the accounting runs only tasks of known projects");
		return ACCOUNT_NO_PROJECT;
	}
	int account = scheduler_accounting_resolve(acc, task);
	if (account == 0) {
		if (acc->next_set && scheduler_accounting_find_next(acc, task->header.project) >= 0) {
			snprintf(reason, size, "project '%s' is not known, it begins with semester '%s'", task->header.project, acc->next_name);
		} else {
			snprintf(reason, size, "project '%s' is not known", task->header.project);
		}
		return ACCOUNT_UNKNOWN_PROJECT;
	}
	const scheduler_project *project = acc->projects + account - 1;
	if (project->expired) {
		snprintf(reason, size, "project '%s' has expired, it has no quota in semester '%s'", project->name, acc->semester_name);
		return ACCOUNT_EXPIRED;
	}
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
	static const char *flags[] = { NULL, "no project", "unknown project", "project expired", "quota exhausted", "no semester", "semester ended" };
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

bool scheduler_project_id_valid(const char *name) {
	char key[SCHEDULER_FITS_TEXT_SIZE + 8];
	trimmed(name != NULL ? name : "", key, sizeof(key));
	size_t length = strlen(key);
	if (length == 0 || length >= SCHEDULER_FITS_TEXT_SIZE) {
		return false;
	}
	// ASCII only, independent of the locale
	for (const char *c = key; *c; c++) {
		if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '-')) {
			return false;
		}
	}
	return true;
}

// the name of a new project: a project ID, with legacy (the configuration) any name of name_valid()
static bool new_name_valid(const char *name, bool legacy, char *error, size_t size) {
	if (legacy) {
		return name_valid(name, error, size);
	}
	if (!scheduler_project_id_valid(name)) {
		snprintf(error, size, "Project '%s' rejected: a project ID is 1 to %d ASCII letters, digits, dots and dashes", name, SCHEDULER_FITS_TEXT_SIZE - 1);
		return false;
	}
	return true;
}

// a title: NULL or empty keeps it, "-" clears it, otherwise 1 to 127 bytes without '|' or control characters, trimmed
static bool title_valid(const char *name, const char *title, char *error, size_t size) {
	char value[INDIGO_VALUE_SIZE];
	trimmed(title != NULL ? title : "", value, sizeof(value));
	bool valid = strlen(value) < SCHEDULER_TITLE_SIZE;
	for (const char *c = value; *c && valid; c++) {
		if ((unsigned char)*c < 0x20 || *c == 0x7f || *c == '|') {
			valid = false;
		}
	}
	if (!valid) {
		snprintf(error, size, "Project '%s' rejected: TITLE has at most %d bytes, without '|' or control characters", name, SCHEDULER_TITLE_SIZE - 1);
	}
	return valid;
}

// the title applied to the stored one: NULL or empty keeps it, "-" clears it
static void title_apply(char *stored, const char *title) {
	char value[SCHEDULER_TITLE_SIZE];
	trimmed(title != NULL ? title : "", value, sizeof(value));
	if (*value == 0) {
		return;
	}
	if (!strcmp(value, "-")) {
		*stored = 0;
		return;
	}
	memcpy(stored, value, strlen(value) + 1);
}

// the next generation of the table, never 0
static void next_generation(scheduler_accounting *acc) {
	acc->generation = acc->generation + 1 == 0 ? 1 : acc->generation + 1;
}

int scheduler_accounting_find_next(const scheduler_accounting *acc, const char *name) {
	char key[SCHEDULER_FITS_TEXT_SIZE + 8];
	trimmed(name != NULL ? name : "", key, sizeof(key));
	if (*key == 0) {
		return -1;
	}
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (acc->next_quotas[i].used && !strcasecmp(acc->next_quotas[i].name, key)) {
			return i;
		}
	}
	return -1;
}

void scheduler_accounting_next_counts(const scheduler_accounting *acc, int *replaced, int *continued, int *expired, int *added) {
	*replaced = *continued = *expired = *added = 0;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (acc->next_quotas[i].used) {
			if (scheduler_accounting_find(acc, acc->next_quotas[i].name) >= 0) {
				(*replaced)++;
			} else {
				(*added)++;
			}
		}
	}
	if (!acc->next_set) {
		return;
	}
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		const scheduler_project *project = acc->projects + i;
		if (!project->used || project->expired || scheduler_accounting_find_next(acc, project->name) >= 0) {
			continue;
		}
		if (project->continues) {
			(*continued)++;
		} else {
			(*expired)++;
		}
	}
}

// the count of the next-only projects
static int next_only_count(const scheduler_accounting *acc) {
	int count = 0;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (acc->next_quotas[i].used && scheduler_accounting_find(acc, acc->next_quotas[i].name) < 0) {
			count++;
		}
	}
	return count;
}

// the count of the projects and the next-only projects
static int project_count(const scheduler_accounting *acc) {
	int count = 0;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (acc->projects[i].used) {
			count++;
		}
	}
	return count + next_only_count(acc);
}

int scheduler_accounting_set(scheduler_accounting *acc, const char *name, bool legacy, bool has_quota, long long quota, bool has_adjust, long long adjust, const char *note, bool has_used, long long used, const char *title, int continues, char *error, size_t size) {
	char key[INDIGO_VALUE_SIZE];
	trimmed(name != NULL ? name : "", key, sizeof(key));
	int slot = scheduler_accounting_find(acc, key);
	// the project ID rule applies to a new name only, a project of the next semester alone is not new
	if (slot < 0 && scheduler_accounting_find_next(acc, key) < 0 && !new_name_valid(key, legacy, error, size)) {
		return -1;
	}
	if (slot < 0 && !has_quota) {
		snprintf(error, size, "Project '%s' rejected: a new project needs a QUOTA", key);
		return -1;
	}
	if (!title_valid(slot >= 0 ? acc->projects[slot].name : key, title, error, size)) {
		return -1;
	}
	if (slot >= 0 && has_adjust && !has_quota && acc->projects[slot].expired) {
		snprintf(error, size, "Project '%s' rejected: it has expired, give it a QUOTA first", acc->projects[slot].name);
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
		// a next-only project of the name becomes a current one and is counted once, with its title and flag
		int next = scheduler_accounting_find_next(acc, key);
		if (next < 0 && project_count(acc) >= SCHEDULER_MAX_PROJECTS) {
			snprintf(error, size, "Project rejected: at most %d projects, the next semester included", SCHEDULER_MAX_PROJECTS);
			return -1;
		}
		scheduler_project *project = acc->projects + slot;
		memset(project, 0, sizeof(*project));
		project->used = true;
		// the name rules keep the name below the size; a next-only project keeps its ID as it was given
		memcpy(project->name, next >= 0 ? acc->next_quotas[next].name : key, strlen(next >= 0 ? acc->next_quotas[next].name : key) + 1);
		if (next >= 0) {
			memcpy(project->title, acc->next_quotas[next].title, sizeof(project->title));
			project->continues = acc->next_quotas[next].continues;
		}
		next_generation(acc);
	}
	scheduler_project *project = acc->projects + slot;
	if (has_quota) {
		project->quota = quota;
		project->expired = false;
	}
	project->used_time = used_time + (has_adjust ? adjust : 0);
	title_apply(project->title, title);
	if (continues >= 0) {
		project->continues = continues > 0;
	}
	return slot;
}

int scheduler_accounting_delete(scheduler_accounting *acc, const char *name) {
	int slot = scheduler_accounting_find(acc, name);
	if (slot >= 0) {
		memset(acc->projects + slot, 0, sizeof(scheduler_project));
		int next = scheduler_accounting_find_next(acc, name);
		if (next >= 0) {
			memset(acc->next_quotas + next, 0, sizeof(scheduler_next_quota));
		}
		next_generation(acc);
	}
	return slot;
}

bool scheduler_accounting_set_next_quota(scheduler_accounting *acc, const char *name, bool legacy, bool has_quota, bool clear, long long quota, const char *title, int continues, char *error, size_t size) {
	char key[INDIGO_VALUE_SIZE];
	trimmed(name != NULL ? name : "", key, sizeof(key));
	if (!acc->next_set) {
		snprintf(error, size, "Project '%s' rejected: no next semester is queued", key);
		return false;
	}
	int index = scheduler_accounting_find_next(acc, key);
	bool current = scheduler_accounting_find(acc, key) >= 0;
	if (!current && index < 0) {
		if (!new_name_valid(key, legacy, error, size)) {
			return false;
		}
		if (!has_quota && !clear) {
			snprintf(error, size, "Project '%s' rejected: a new project needs a QUOTA", key);
			return false;
		}
	}
	if (!title_valid(index >= 0 ? acc->next_quotas[index].name : key, title, error, size)) {
		return false;
	}
	if (clear) {
		if (index >= 0) {
			memset(acc->next_quotas + index, 0, sizeof(scheduler_next_quota));
			if (!current) {
				next_generation(acc);
			}
		}
		return true;
	}
	if (index < 0 && has_quota) {
		if (!current && project_count(acc) >= SCHEDULER_MAX_PROJECTS) {
			snprintf(error, size, "Project rejected: at most %d projects, the next semester included", SCHEDULER_MAX_PROJECTS);
			return false;
		}
		// the entries are at most the projects and the next-only projects, so one is free
		for (int i = 0; i < SCHEDULER_MAX_PROJECTS && index < 0; i++) {
			if (!acc->next_quotas[i].used) {
				index = i;
			}
		}
		if (index < 0) {
			snprintf(error, size, "Project rejected: at most %d projects, the next semester included", SCHEDULER_MAX_PROJECTS);
			return false;
		}
		scheduler_next_quota *entry = acc->next_quotas + index;
		memset(entry, 0, sizeof(*entry));
		entry->used = true;
		memcpy(entry->name, key, strlen(key) + 1);
		if (!current) {
			next_generation(acc);
		}
	}
	if (index < 0) {
		return true;
	}
	scheduler_next_quota *entry = acc->next_quotas + index;
	if (has_quota) {
		entry->quota = quota;
	}
	// a current project keeps its own title and flag
	if (!current) {
		title_apply(entry->title, title);
		if (continues >= 0) {
			entry->continues = continues > 0;
		}
	}
	return true;
}

bool scheduler_accounting_delete_next(scheduler_accounting *acc, const char *name) {
	int index = scheduler_accounting_find_next(acc, name);
	if (index < 0 || scheduler_accounting_find(acc, name) >= 0) {
		return false;
	}
	memset(acc->next_quotas + index, 0, sizeof(scheduler_next_quota));
	next_generation(acc);
	return true;
}

int scheduler_accounting_cancel_next(scheduler_accounting *acc) {
	int count = 0;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (acc->next_quotas[i].used) {
			count++;
		}
	}
	if (acc->next_set || count > 0) {
		next_generation(acc);
	}
	memset(acc->next_quotas, 0, sizeof(acc->next_quotas));
	acc->next_set = false;
	acc->next_name[0] = 0;
	acc->next_start = acc->next_end = 0;
	return count;
}

int scheduler_accounting_end(scheduler_accounting *acc, time_t now, char *error, size_t size) {
	if (acc->start == 0) {
		snprintf(error, size, "Semester end refused: no semester start set");
		return -1;
	}
	if (acc->start >= now) {
		char iso[SCHEDULER_ISO_SIZE];
		scheduler_time_to_iso(acc->start, iso, sizeof(iso));
		snprintf(error, size, "Semester end refused: the semester starts at %s", iso);
		return -1;
	}
	if (acc->end != 0 && acc->end <= now) {
		return 0;
	}
	acc->end = now;
	return 1;
}

void scheduler_accounting_balance_text(const scheduler_accounting *acc, int slot, char *text, size_t size) {
	const scheduler_project *project = acc->projects + slot;
	char quota[32], used[32], remaining[32];
	scheduler_hours_text(project->quota, false, quota, sizeof(quota));
	scheduler_hours_text(project->used_time, false, used, sizeof(used));
	scheduler_hours_text(scheduler_accounting_remaining(project), false, remaining, sizeof(remaining));
	snprintf(text, size, "project '%s' semester '%s' closed: quota %s, used %s, remaining %s", project->name, acc->semester_name, quota, used, remaining);
}

int scheduler_accounting_switch(scheduler_accounting *acc, int *replaced, int *continued, int *expired, int *added) {
	*replaced = *continued = *expired = *added = 0;
	if (!acc->next_set) {
		return -1;
	}
	// the current projects first, so a next-only project added below is not judged as a current one
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		scheduler_project *project = acc->projects + i;
		if (!project->used) {
			continue;
		}
		int index = scheduler_accounting_find_next(acc, project->name);
		if (index >= 0) {
			project->quota = acc->next_quotas[index].quota;
			project->expired = false;
			(*replaced)++;
		} else if (project->expired) {
			continue;
		} else if (project->continues) {
			(*continued)++;
		} else {
			project->quota = 0;
			project->expired = true;
			(*expired)++;
		}
	}
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		scheduler_next_quota *entry = acc->next_quotas + i;
		if (!entry->used) {
			continue;
		}
		int slot = scheduler_accounting_find(acc, entry->name);
		if (slot >= 0) {
			continue;
		}
		for (int k = 0; k < SCHEDULER_MAX_PROJECTS && slot < 0; k++) {
			if (!acc->projects[k].used) {
				slot = k;
			}
		}
		// the limit of the next-only projects leaves room for each of them
		if (slot < 0) {
			continue;
		}
		scheduler_project *project = acc->projects + slot;
		memset(project, 0, sizeof(*project));
		project->used = true;
		memcpy(project->name, entry->name, sizeof(project->name));
		memcpy(project->title, entry->title, sizeof(project->title));
		project->quota = entry->quota;
		project->continues = entry->continues;
		(*added)++;
	}
	int count = 0;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (acc->projects[i].used) {
			acc->projects[i].used_time = 0;
			count++;
		}
	}
	memcpy(acc->semester_name, acc->next_name, sizeof(acc->semester_name));
	acc->start = acc->next_start;
	acc->end = acc->next_end;
	scheduler_accounting_cancel_next(acc);
	return count;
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

// a semester name of 0 to 40 bytes without '|' or control characters
static bool semester_name_valid(const char *name, const char *which, char *error, size_t size) {
	if (strlen(name) >= SCHEDULER_SEMESTER_NAME_SIZE) {
		snprintf(error, size, "Semester rejected: the %sname has at most %d characters", which, SCHEDULER_SEMESTER_NAME_SIZE - 1);
		return false;
	}
	for (const char *c = name; *c; c++) {
		if ((unsigned char)*c < 0x20 || *c == 0x7f || *c == '|') {
			snprintf(error, size, "Semester rejected: the %sname must not contain '|' or control characters", which);
			return false;
		}
	}
	return true;
}

// an empty time or "YYYY-MM-DDTHH:MM:SSZ"; an empty one is 0
static bool semester_time(const char *text, const char *item, time_t *time, char *error, size_t size) {
	*time = 0;
	if (*text && !scheduler_iso_to_time(text, time)) {
		snprintf(error, size, "Semester rejected: %s '%s' is not YYYY-MM-DDTHH:MM:SSZ", item, text);
		return false;
	}
	return true;
}

bool scheduler_accounting_set_semester(scheduler_accounting *acc, const char *name, const char *start, const char *end, const char *next_name, const char *next_start, const char *next_end, char *error, size_t size) {
	char semester[INDIGO_VALUE_SIZE], start_text[INDIGO_VALUE_SIZE], end_text[INDIGO_VALUE_SIZE];
	char next[INDIGO_VALUE_SIZE], next_start_text[INDIGO_VALUE_SIZE], next_end_text[INDIGO_VALUE_SIZE];
	time_t start_time, end_time, next_start_time, next_end_time;
	trimmed(name != NULL ? name : "", semester, sizeof(semester));
	trimmed(start != NULL ? start : "", start_text, sizeof(start_text));
	trimmed(end != NULL ? end : "", end_text, sizeof(end_text));
	trimmed(next_name != NULL ? next_name : "", next, sizeof(next));
	trimmed(next_start != NULL ? next_start : "", next_start_text, sizeof(next_start_text));
	trimmed(next_end != NULL ? next_end : "", next_end_text, sizeof(next_end_text));
	if (!semester_name_valid(semester, "", error, size)) {
		return false;
	}
	if (!semester_time(start_text, "START", &start_time, error, size) || !semester_time(end_text, "END", &end_time, error, size)) {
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
	if (!semester_name_valid(next, "next ", error, size)) {
		return false;
	}
	if (!semester_time(next_start_text, "NEXT_START", &next_start_time, error, size) || !semester_time(next_end_text, "NEXT_END", &next_end_time, error, size)) {
		return false;
	}
	bool queued = *next || *next_start_text || *next_end_text;
	if (queued) {
		char iso[SCHEDULER_ISO_SIZE], end_iso[SCHEDULER_ISO_SIZE];
		if (*next == 0 || next_start_time == 0) {
			snprintf(error, size, "Semester rejected: the next semester needs a name and a START");
			return false;
		}
		if (next_end_time != 0 && next_end_time <= next_start_time) {
			snprintf(error, size, "Semester rejected: NEXT_END must be after NEXT_START");
			return false;
		}
		// the closing balances are labelled by the name
		if (!strcasecmp(next, semester)) {
			snprintf(error, size, "Semester rejected: the next semester needs a name other than '%s'", semester);
			return false;
		}
		if (start_time == 0) {
			snprintf(error, size, "Semester rejected: the next semester needs a current semester with a START");
			return false;
		}
		if (end_time == 0) {
			snprintf(error, size, "Semester rejected: the next semester needs an END of the current semester");
			return false;
		}
		// END is the first second after the semester, NEXT_START the first one of the next semester
		if (next_start_time < end_time) {
			scheduler_time_to_iso(next_start_time, iso, sizeof(iso));
			scheduler_time_to_iso(end_time, end_iso, sizeof(end_iso));
			snprintf(error, size, "Semester rejected: the next semester '%s' starts at %s, before the END %s of '%s'", next, iso, end_iso, semester);
			return false;
		}
	}
	snprintf(acc->semester_name, sizeof(acc->semester_name), "%s", semester);
	acc->start = start_time;
	acc->end = end_time;
	if (queued) {
		if (!acc->next_set) {
			next_generation(acc);
		}
		acc->next_set = true;
		snprintf(acc->next_name, sizeof(acc->next_name), "%s", next);
		acc->next_start = next_start_time;
		acc->next_end = next_end_time;
	} else if (acc->next_set) {
		scheduler_accounting_cancel_next(acc);
	}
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

int scheduler_accounting_listing(const scheduler_accounting *acc, int *entries) {
	int count = scheduler_accounting_order(acc, entries);
	if (!acc->next_set) {
		return count;
	}
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		const scheduler_next_quota *entry = acc->next_quotas + i;
		if (!entry->used || scheduler_accounting_find(acc, entry->name) >= 0) {
			continue;
		}
		int k = count++;
		while (k > 0) {
			const char *name = entries[k - 1] >= 0 ? acc->projects[entries[k - 1]].name : acc->next_quotas[-1 - entries[k - 1]].name;
			if (strcasecmp(name, entry->name) <= 0) {
				break;
			}
			entries[k] = entries[k - 1];
			k--;
		}
		entries[k] = -1 - i;
	}
	return count;
}

void scheduler_accounting_row(const scheduler_accounting *acc, int slot, long long planned, int tasks, char *row, size_t size) {
	const scheduler_project *project = acc->projects + slot;
	long long remaining = scheduler_accounting_remaining(project);
	char quota[32], used[32], planned_text[32], remaining_text[32], next[32] = "-";
	scheduler_hours_text(project->quota, false, quota, sizeof(quota));
	scheduler_hours_text(project->used_time, false, used, sizeof(used));
	scheduler_hours_text(planned, false, planned_text, sizeof(planned_text));
	scheduler_hours_text(remaining, false, remaining_text, sizeof(remaining_text));
	const char *state = project->expired ? "expired" : remaining > 0 ? "active" : "exhausted";
	int length = snprintf(row, size, "%s | %s | %s | %s | %s | %s | %d | %s | %s", project->name, *project->title ? project->title : "-", quota, used, planned_text, remaining_text, tasks, state, project->continues ? "yes" : "no");
	if (!acc->next_set || length < 0 || (size_t)length >= size) {
		return;
	}
	int index = scheduler_accounting_find_next(acc, project->name);
	if (index >= 0) {
		scheduler_hours_text(acc->next_quotas[index].quota, false, next, sizeof(next));
	} else if (!project->expired) {
		snprintf(next, sizeof(next), "%s", project->continues ? "continues" : "expires");
	}
	snprintf(row + length, size - length, " | %s", next);
}

void scheduler_accounting_next_row(const scheduler_accounting *acc, int index, int tasks, char *row, size_t size) {
	const scheduler_next_quota *entry = acc->next_quotas + index;
	char next[32];
	scheduler_hours_text(entry->quota, false, next, sizeof(next));
	snprintf(row, size, "%s | %s | - | - | - | - | %d | next | %s | %s", entry->name, *entry->title ? entry->title : "-", tasks, entry->continues ? "yes" : "no", next);
}
