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

/** INDIGO Scheduler agent ledger
 \file indigo_agent_scheduler_ledger.c
 */

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_ledger.h"
#include "indigo_agent_scheduler_records.h"

long long scheduler_allocation_used(const scheduler_allocation *allocation) {
	return allocation->runs + allocation->adjusted;
}

long long scheduler_allocation_remaining(const scheduler_allocation *allocation) {
	return allocation->hours - scheduler_allocation_used(allocation);
}

bool scheduler_ledger_set_hours(scheduler_ledger *ledger, int project, int semester, bool set, long long hours, char *error, size_t size) {
	scheduler_allocation *cell = &ledger->cells[project][semester];
	if (!set) {
		if (cell->runs != 0 || cell->adjusted != 0) {
			snprintf(error, size, "the allocation has used time, set 0 instead");
			return false;
		}
		memset(cell, 0, sizeof(*cell));
		return true;
	}
	cell->set = true;
	cell->hours = hours;
	return true;
}

bool scheduler_ledger_charge(scheduler_ledger *ledger, int project, int semester, long long seconds) {
	scheduler_allocation *cell = &ledger->cells[project][semester];
	if (!cell->set) {
		return false;
	}
	cell->runs += seconds;
	return true;
}

bool scheduler_ledger_adjust(scheduler_ledger *ledger, int project, int semester, long long seconds, char *error, size_t size) {
	scheduler_allocation *cell = &ledger->cells[project][semester];
	if (!cell->set) {
		snprintf(error, size, "no allocation");
		return false;
	}
	if (scheduler_allocation_used(cell) + seconds < 0) {
		snprintf(error, size, "USED would be negative");
		return false;
	}
	cell->adjusted += seconds;
	return true;
}

int scheduler_ledger_copy(scheduler_ledger *ledger, int from, int to, int *projects) {
	int count = 0;
	for (int project = 0; project < SCHEDULER_MAX_PROJECTS; project++) {
		const scheduler_allocation *source = &ledger->cells[project][from];
		if (source->set) {
			scheduler_allocation *cell = &ledger->cells[project][to];
			memset(cell, 0, sizeof(*cell));
			cell->set = true;
			cell->hours = source->hours;
			projects[count++] = project;
		}
	}
	return count;
}

void scheduler_ledger_clear_project(scheduler_ledger *ledger, int project) {
	memset(ledger->cells[project], 0, sizeof(ledger->cells[project]));
}

void scheduler_ledger_clear_semester(scheduler_ledger *ledger, int semester) {
	for (int project = 0; project < SCHEDULER_MAX_PROJECTS; project++) {
		memset(&ledger->cells[project][semester], 0, sizeof(scheduler_allocation));
	}
}

bool scheduler_hours_parse(const char *text, double min, double max, long long *seconds) {
	char value[64];
	scheduler_trimmed(text, value, sizeof(value));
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

void scheduler_hours_value(long long seconds, char *text, size_t size) {
	char decimal[64];
	scheduler_hours_decimal(seconds, decimal, sizeof(decimal));
	size_t length = strlen(decimal);
	while (length > 0 && decimal[length - 1] == '0') {
		length--;
	}
	if (length > 0 && decimal[length - 1] == '.') {
		length--;
	}
	decimal[length] = 0;
	snprintf(text, size, "%s", decimal);
}

void scheduler_hours_signed(long long seconds, char *text, size_t size) {
	scheduler_hours_text(seconds, llround((double)seconds / 60.0) != 0, text, size);
}

void scheduler_allocation_encode(const scheduler_allocation *allocation, char *text, size_t size) {
	char hours[32], runs[32], adjusted[32];
	scheduler_hours_decimal(allocation->hours, hours, sizeof(hours));
	scheduler_hours_decimal(allocation->runs, runs, sizeof(runs));
	scheduler_hours_decimal(allocation->adjusted, adjusted, sizeof(adjusted));
	snprintf(text, size, "%s %s %s", hours, runs, adjusted);
}

bool scheduler_allocation_decode(const char *text, scheduler_allocation *allocation) {
	char fields[3][32];
	int count = 0;
	const char *c = text != NULL ? text : "";
	while (count < 4) {
		while (*c == ' ' || *c == '\t') {
			c++;
		}
		if (*c == 0) {
			break;
		}
		size_t length = strcspn(c, " \t");
		if (count == 3 || length >= sizeof(fields[0])) {
			return false;
		}
		memcpy(fields[count], c, length);
		fields[count++][length] = 0;
		c += length;
	}
	scheduler_allocation value = { 0 };
	value.set = true;
	// the used time of a project has no bound of its own, its adjustments are bounded by the hours limit each
	if (count != 3 || !scheduler_hours_parse(fields[0], 0, SCHEDULER_HOURS_LIMIT, &value.hours) || !scheduler_hours_parse(fields[1], 0, 1e9, &value.runs) || !scheduler_hours_parse(fields[2], -1e9, 1e9, &value.adjusted) || scheduler_allocation_used(&value) < 0) {
		return false;
	}
	*allocation = value;
	return true;
}

void scheduler_ledger_allocation_text(const char *project, const char *semester, const scheduler_allocation *before, const scheduler_allocation *after, const char *copied_from, char *text, size_t size) {
	char hours[32], was[32];
	int length;
	if (!after->set) {
		scheduler_hours_text(before->hours, false, was, sizeof(was));
		length = snprintf(text, size, "project '%s' semester '%s' hours cleared (was %s)", project, semester, was);
	} else if (!before->set) {
		scheduler_hours_text(after->hours, false, hours, sizeof(hours));
		length = snprintf(text, size, "project '%s' semester '%s' hours %s (new)", project, semester, hours);
	} else {
		scheduler_hours_text(after->hours, false, hours, sizeof(hours));
		scheduler_hours_text(before->hours, false, was, sizeof(was));
		length = snprintf(text, size, "project '%s' semester '%s' hours %s (was %s)", project, semester, hours, was);
	}
	if (copied_from != NULL && length >= 0 && (size_t)length < size) {
		snprintf(text + length, size - length, ", copied from '%s'", copied_from);
	}
}

void scheduler_ledger_adjust_text(const char *project, const char *semester, long long seconds, const char *note, char *text, size_t size) {
	char hours[32];
	scheduler_hours_text(seconds, true, hours, sizeof(hours));
	snprintf(text, size, "project '%s' semester '%s' adjusted by %s: %s", project, semester, hours, note);
}

void scheduler_ledger_balance_text(const char *project, const char *semester, time_t ended, const scheduler_allocation *allocation, char *text, size_t size) {
	char iso[SCHEDULER_ISO_SIZE], hours[32], runs[32], adjusted[32], used[32], remaining[32];
	scheduler_time_to_iso(ended, iso, sizeof(iso));
	scheduler_hours_text(allocation->hours, false, hours, sizeof(hours));
	scheduler_hours_text(allocation->runs, false, runs, sizeof(runs));
	scheduler_hours_signed(allocation->adjusted, adjusted, sizeof(adjusted));
	scheduler_hours_text(scheduler_allocation_used(allocation), false, used, sizeof(used));
	scheduler_hours_text(scheduler_allocation_remaining(allocation), false, remaining, sizeof(remaining));
	snprintf(text, size, "project '%s' semester '%s' ended at %s: hours %s, runs %s, adjusted %s, used %s, remaining %s", project, semester, iso, hours, runs, adjusted, used, remaining);
}
