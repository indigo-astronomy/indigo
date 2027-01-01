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

/** INDIGO Scheduler agent semesters
 \file indigo_agent_scheduler_semesters.c
 */

#include <stdio.h>
#include <string.h>
#if defined(_WIN32) || defined(_MSC_VER)
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

#include <indigo/indigo_names.h>

#include "indigo_agent_scheduler_semesters.h"
#include "indigo_agent_scheduler_records.h"

// 9999-12-31T23:59:59Z, the last time the texts "YYYY-MM-DDTHH:MM:SSZ" can hold
#define LAST_TIME	253402300799LL

void scheduler_trimmed(const char *text, char *result, size_t size) {
	if (text == NULL) {
		text = "";
	}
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

bool scheduler_id_text_valid(const char *text, size_t max) {
	size_t length = strlen(text);
	if (length == 0 || length > max) {
		return false;
	}
	for (const char *c = text; *c; c++) {
		if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '-')) {
			return false;
		}
	}
	return true;
}

void scheduler_semesters_init(scheduler_semesters *set) {
	memset(set, 0, sizeof(*set));
	set->current = -1;
	set->layout = set->edits = 1;
}

bool scheduler_semester_name_valid(const char *name) {
	char key[SCHEDULER_SEMESTER_NAME_SIZE + 8];
	scheduler_trimmed(name, key, sizeof(key));
	// TITLE and PROJECT are item names of AGENT_SCHEDULER_PROJECT_<id> and of its saved copy
	return scheduler_id_text_valid(key, SCHEDULER_SEMESTER_NAME_SIZE - 1) && strcasecmp(key, "TITLE") && strcasecmp(key, "PROJECT");
}

int scheduler_semesters_find(const scheduler_semesters *set, const char *name) {
	char key[SCHEDULER_SEMESTER_NAME_SIZE + 8];
	scheduler_trimmed(name, key, sizeof(key));
	for (int i = 0; i < set->count && *key; i++) {
		if (!strcasecmp(set->slots[set->order[i]].name, key)) {
			return set->order[i];
		}
	}
	return -1;
}

int scheduler_semesters_by_serial(const scheduler_semesters *set, unsigned serial) {
	for (int i = 0; i < set->count; i++) {
		if (set->slots[set->order[i]].serial == serial) {
			return set->order[i];
		}
	}
	return -1;
}

time_t scheduler_semester_until(const scheduler_semester *semester) {
	return semester->end == 0 ? 0 : semester->end + 1;
}

void scheduler_semester_time_text(time_t time, char *text, size_t size) {
	*text = 0;
	if (time != 0) {
		scheduler_time_to_iso(time, text, size);
	}
}

void scheduler_semester_span_text(const scheduler_semester *semester, char *text, size_t size) {
	char start[SCHEDULER_ISO_SIZE], end[SCHEDULER_ISO_SIZE];
	scheduler_time_to_iso(semester->start, start, sizeof(start));
	if (semester->end == 0) {
		snprintf(end, sizeof(end), "open");
	} else {
		scheduler_time_to_iso(semester->end, end, sizeof(end));
	}
	snprintf(text, size, "%s to %s", start, end);
}

// whether [a_start, a_end] and [b_start, b_end] share a second, an END of 0 is open
static bool overlap(time_t a_start, time_t a_end, time_t b_start, time_t b_end) {
	return (b_end == 0 || a_start <= b_end) && (a_end == 0 || b_start <= a_end);
}

bool scheduler_semesters_check(const scheduler_semesters *set, int slot, time_t start, time_t end, bool fix_open, char *error, size_t size) {
	char iso[SCHEDULER_ISO_SIZE], span[2 * SCHEDULER_ISO_SIZE + 8];
	if (end != 0 && end < start) {
		snprintf(error, size, "END must be after START");
		return false;
	}
	if (end == 0) {
		for (int i = 0; i < set->count; i++) {
			const scheduler_semester *other = set->slots + set->order[i];
			if (set->order[i] != slot && other->start > start) {
				scheduler_time_to_iso(other->start, iso, sizeof(iso));
				snprintf(error, size, "only the last semester can be open, '%s' starts at %s", other->name, iso);
				return false;
			}
		}
	}
	for (int i = 0; i < set->count; i++) {
		const scheduler_semester *other = set->slots + set->order[i];
		if (set->order[i] == slot) {
			continue;
		}
		time_t other_end = other->end;
		// the open semester before the new one ends one second before it
		if (fix_open && other_end == 0 && other->start < start) {
			other_end = start - 1;
		}
		if (overlap(start, end, other->start, other_end)) {
			scheduler_semester_span_text(other, span, sizeof(span));
			snprintf(error, size, "it overlaps '%s', %s", other->name, span);
			return false;
		}
	}
	return true;
}

// the used slots sorted by START again, layout changes when the order did
static void sort_order(scheduler_semesters *set) {
	bool changed = false;
	for (int i = 1; i < set->count; i++) {
		int slot = set->order[i];
		int k = i;
		while (k > 0 && set->slots[set->order[k - 1]].start > set->slots[slot].start) {
			set->order[k] = set->order[k - 1];
			k--;
			changed = true;
		}
		set->order[k] = slot;
	}
	if (changed) {
		set->layout++;
	}
}

int scheduler_semesters_add(scheduler_semesters *set, const char *name, time_t start, time_t end, int *fixed, char *error, size_t size) {
	*fixed = -1;
	if (set->count >= SCHEDULER_MAX_SEMESTERS) {
		snprintf(error, size, "at most %d semesters", SCHEDULER_MAX_SEMESTERS);
		return -1;
	}
	if (!scheduler_semester_name_valid(name)) {
		snprintf(error, size, "a semester name is 1 to %d ASCII letters, digits, dots and dashes, not TITLE or PROJECT", SCHEDULER_SEMESTER_NAME_SIZE - 1);
		return -1;
	}
	if (scheduler_semesters_find(set, name) >= 0) {
		snprintf(error, size, "it exists");
		return -1;
	}
	if (!scheduler_semesters_check(set, -1, start, end, true, error, size)) {
		return -1;
	}
	int slot = -1;
	for (int i = 0; i < SCHEDULER_MAX_SEMESTERS && slot < 0; i++) {
		if (!set->slots[i].used) {
			slot = i;
		}
	}
	for (int i = 0; i < set->count; i++) {
		scheduler_semester *other = set->slots + set->order[i];
		if (other->end == 0 && other->start < start) {
			other->end = start - 1;
			*fixed = set->order[i];
		}
	}
	scheduler_semester *semester = set->slots + slot;
	memset(semester, 0, sizeof(*semester));
	semester->used = true;
	scheduler_trimmed(name, semester->name, sizeof(semester->name));
	semester->start = start;
	semester->end = end;
	semester->serial = ++set->serial;
	set->order[set->count++] = slot;
	sort_order(set);
	set->layout++;
	set->edits++;
	return slot;
}

bool scheduler_semesters_edit(scheduler_semesters *set, int slot, time_t start, time_t end, char *error, size_t size) {
	if (!scheduler_semesters_check(set, slot, start, end, false, error, size)) {
		return false;
	}
	set->slots[slot].start = start;
	set->slots[slot].end = end;
	sort_order(set);
	set->edits++;
	return true;
}

void scheduler_semesters_delete(scheduler_semesters *set, int slot) {
	for (int i = 0; i < set->count; i++) {
		if (set->order[i] == slot) {
			memmove(set->order + i, set->order + i + 1, (set->count - i - 1) * sizeof(int));
			set->count--;
			break;
		}
	}
	memset(set->slots + slot, 0, sizeof(scheduler_semester));
	set->layout++;
	set->edits++;
}

// the current semester at now and the times it holds for; the semesters do not overlap, so the last one that starts at or before now is the only candidate
static int search(const scheduler_semesters *set, time_t now, time_t *valid_from, time_t *valid_until) {
	int low = 0, high = set->count - 1, found = -1;
	while (low <= high) {
		int middle = (low + high) / 2;
		if (set->slots[set->order[middle]].start <= now) {
			found = middle;
			low = middle + 1;
		} else {
			high = middle - 1;
		}
	}
	const scheduler_semester *before = found >= 0 ? set->slots + set->order[found] : NULL;
	const scheduler_semester *after = found + 1 < set->count ? set->slots + set->order[found + 1] : NULL;
	if (before != NULL && (before->end == 0 || now <= before->end)) {
		*valid_from = before->start;
		*valid_until = scheduler_semester_until(before);
		return set->order[found];
	}
	// a gap: from the end of the semester before to the start of the one after
	*valid_from = before != NULL ? scheduler_semester_until(before) : 0;
	*valid_until = after != NULL ? after->start : 0;
	return -1;
}

static bool cache_holds(const scheduler_semesters *set, time_t now) {
	return set->cached_edits == set->edits && now >= set->valid_from && (set->valid_until == 0 || now < set->valid_until);
}

int scheduler_semesters_refresh(scheduler_semesters *set, time_t now) {
	if (!cache_holds(set, now)) {
		set->current = search(set, now, &set->valid_from, &set->valid_until);
		set->cached_edits = set->edits;
	}
	return set->current;
}

int scheduler_semesters_at(const scheduler_semesters *set, time_t now) {
	if (cache_holds(set, now)) {
		return set->current;
	}
	time_t from, until;
	return search(set, now, &from, &until);
}

int scheduler_semesters_next(const scheduler_semesters *set, time_t now) {
	int low = 0, high = set->count - 1, found = -1;
	while (low <= high) {
		int middle = (low + high) / 2;
		if (set->slots[set->order[middle]].start > now) {
			found = middle;
			high = middle - 1;
		} else {
			low = middle + 1;
		}
	}
	return found >= 0 ? set->order[found] : -1;
}

int scheduler_semesters_due(const scheduler_semesters *set, time_t now, int *slots) {
	int count = 0;
	for (int i = 0; i < set->count; i++) {
		const scheduler_semester *semester = set->slots + set->order[i];
		if (!semester->balanced && semester->end != 0 && semester->end + 1 <= now) {
			slots[count++] = set->order[i];
		}
	}
	return count;
}

bool scheduler_semester_time_parse(const char *text, bool end, const double *longitude, time_t *time) {
	char value[64];
	scheduler_trimmed(text, value, sizeof(value));
	if (*value == 0) {
		*time = 0;
		return end;
	}
	if (longitude != NULL && scheduler_date_noon(value, *longitude, time)) {
		// the night of the END date lasts until the following noon
		*time += end ? 86400 - 1 : 0;
		// the noon of the last dates of the year 9999 can lie in the year 10000
		return *time <= LAST_TIME;
	}
	return scheduler_iso_to_time(value, time);
}

void scheduler_semester_left_text(const scheduler_semester *semester, time_t now, char *text, size_t size) {
	if (semester->end == 0) {
		snprintf(text, size, "open");
		return;
	}
	long long left = (long long)(scheduler_semester_until(semester) - now);
	if (left < 0) {
		left = 0;
	}
	if (left >= 86400) {
		snprintf(text, size, "%lldd %02lldh", left / 86400, left % 86400 / 3600);
	} else {
		snprintf(text, size, "%lldh%02lld", left / 3600, left % 3600 / 60);
	}
}

void scheduler_semester_property_name(const char *name, char *property, size_t size) {
	char key[SCHEDULER_SEMESTER_NAME_SIZE + 8];
	scheduler_trimmed(name, key, sizeof(key));
	for (char *c = key; *c; c++) {
		if (*c == '.') {
			*c = '_';
		}
	}
	snprintf(property, size, AGENT_SCHEDULER_SEMESTER_PROPERTY_NAME, key);
}
