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

/** INDIGO Scheduler agent run history, its saved form and the light labels
 \file indigo_agent_scheduler_history.c
 */

#define DRIVER_NAME	"indigo_agent_scheduler"

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#include <indigo/indigo_driver.h>
#include <indigo/indigo_uni_io.h>

#include "indigo_agent_scheduler_history.h"

const char *run_result_names[] = { "succeeded", "failed", "preempted", "aborted", "unsafe" };

static const char *run_result_labels[] = { "SUCCEEDED", "FAILED", "PREEMPTED", "ABORTED", "UNSAFE" };

// -------------------------------------------------------------------------------- Labels

static void cut_label(const char *text, char *label, size_t size) {
	// labels are limited to INDIGO_VALUE_SIZE - 1 bytes, do not cut a UTF-8 sequence
	size_t length = strlen(text);
	if (length >= size) {
		length = size - 1;
		while (length > 0 && ((unsigned char)text[length] & 0xC0) == 0x80) {
			length--;
		}
	}
	memcpy(label, text, length);
	label[length] = 0;
}

// light labels of the task list, the night plan and the history: columns joined by " | ", an empty column is "-", the last column is the only one cut
void join_label(char *label, size_t size, int count, const char **columns) {
	char text[INDIGO_VALUE_SIZE * 2];
	size_t length = 0;
	text[0] = 0;
	for (int i = 0; i < count; i++) {
		const char *column = columns[i] != NULL && *columns[i] ? columns[i] : "-";
		length += snprintf(text + length, sizeof(text) - length, "%s%s", i > 0 ? " | " : "", column);
		if (length >= sizeof(text)) {
			break;
		}
	}
	cut_label(text, label, size);
}

// "YYYY-MM-DD HH:MM-HH:MM" in UTC, dated by the start
void time_range(time_t start_time, time_t end_time, char *text, size_t size) {
	struct tm start, end;
	indigo_gmtime(&start_time, &start);
	indigo_gmtime(&end_time, &end);
	snprintf(text, size, "%04d-%02d-%02d %02d:%02d-%02d:%02d", start.tm_year + 1900, start.tm_mon + 1, start.tm_mday, start.tm_hour, start.tm_min, end.tm_hour, end.tm_min);
}

// -------------------------------------------------------------------------------- Run history

// the light of a history entry in the timeline: Ok for a success, Alert for a failure and an interrupted run, so that Busy marks only the running entry
indigo_property_state history_light(run_result result) {
	return result == RESULT_SUCCEEDED ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
}

// the columns of the night plan: when, name, run, priority, result and reason; a hook and an entry restored without the repeat count have "-" as the run
void history_label(const history_entry *entry, char *label, size_t size) {
	char when[48], run[32] = "";
	time_range(entry->start, entry->end, when, sizeof(when));
	if (entry->repeat > 0) {
		snprintf(run, sizeof(run), "run %d/%d", entry->run, entry->repeat);
	}
	const char *columns[] = { when, entry->task, run, entry->priority, run_result_labels[entry->result], entry->reason };
	join_label(label, size, 6, columns);
}

void scheduler_history_clear(scheduler_history *history) {
	history->count = 0;
	history->urgent_done = history->urgent_failed = 0;
}

void scheduler_history_insert(scheduler_history *history, const char *task, int run, int repeat, const char *priority, time_t start, time_t end, run_result result, char mark, const char *reason) {
	if (history->count == MAX_HISTORY) {
		history->count--;
	}
	memmove(history->entries + 1, history->entries, history->count * sizeof(history_entry));
	history_entry *entry = history->entries;
	memset(entry, 0, sizeof(*entry));
	// the name field is shorter than INDIGO_NAME_SIZE, and a restored name may be longer than a valid one
	snprintf(entry->task, sizeof(entry->task), "%s", task);
	entry->run = run;
	entry->repeat = repeat < 0 ? 0 : repeat;
	snprintf(entry->priority, sizeof(entry->priority), "%s", priority ? priority : "");
	entry->start = start;
	entry->end = end;
	entry->result = result;
	entry->mark = mark;
	// tabs and line breaks would break the saved form, one line per entry
	INDIGO_COPY_VALUE(entry->reason, reason ? reason : "");
	for (char *c = entry->reason; *c; c++) {
		if (*c == '\t' || *c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
	for (char *c = entry->priority; *c; c++) {
		if (*c == '\t' || *c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
	history->count++;
}

// the history is the text of all stored runs, one line per run, oldest first and newest last, while the array keeps the newest first
char *scheduler_history_lines(const scheduler_history *history) {
	char *text = indigo_safe_malloc(history->count * INDIGO_VALUE_SIZE + 1);
	char *out = text;
	*out = 0;
	for (int i = history->count - 1; i >= 0; i--) {
		char label[INDIGO_VALUE_SIZE];
		history_label(history->entries + i, label, sizeof(label));
		out += sprintf(out, "%s%s", out > text ? "\n" : "", label);
	}
	return text;
}

// the history entries whose run ended inside the window, oldest first
int scheduler_history_timeline(const scheduler_history *history, time_t now, double window, char (*labels)[INDIGO_VALUE_SIZE], indigo_property_state *states) {
	int count = 0;
	if (window != 0) {
		for (int i = history->count - 1; i >= 0; i--) {
			const history_entry *entry = history->entries + i;
			if (window > 0 && (double)entry->end < (double)now - window * 3600) {
				continue;
			}
			history_label(entry, labels[count], INDIGO_VALUE_SIZE);
			states[count++] = history_light(entry->result);
		}
	}
	return count;
}

// appends a whole line to the text of size bytes, of which used are taken; a line that does not fit is left out, the text stays terminated
static void append_line(char *text, size_t size, size_t *used, const char *format, ...) {
	va_list args;
	va_start(args, format);
	int length = vsnprintf(text + *used, size - *used, format, args);
	va_end(args);
	if (length < 0 || (size_t)length >= size - *used) {
		text[*used] = 0;
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "A history line does not fit into the saved history");
		return;
	}
	*used += length;
}

char *scheduler_history_text(const scheduler_history *history, time_t last_unsafe, bool unsafe) {
	// an entry takes at most the name, the reason, the priority, five numbers, the result, the mark and the separators, well below INDIGO_VALUE_SIZE + 256 bytes
	size_t size = history->count * (INDIGO_VALUE_SIZE + 256) + 256;
	size_t used = 0;
	char *text = indigo_safe_malloc(size);
	*text = 0;
	// the urgent counters go first; a version without them skips the line, which has too few fields for an entry
	if (history->urgent_done || history->urgent_failed) {
		append_line(text, size, &used, "#urgent\t%d\t%d\n", history->urgent_done, history->urgent_failed);
	}
	// the safety at the save and the time of the latest unsafe report, so that START waits for SAFE_DELAY after a restart; CLEAR_HISTORY keeps it
	if (last_unsafe != 0) {
		append_line(text, size, &used, "#safety\t%s\t%ld\n", unsafe ? "unsafe" : "safe", (long)last_unsafe);
	}
	for (int i = history->count - 1; i >= 0; i--) {
		const history_entry *entry = history->entries + i;
		// the configuration reader trims trailing whitespace, so no field is saved as a space; the repeat count and the priority are appended after the reason, which an older version reads as part of the reason, with the tabs turned into spaces
		append_line(text, size, &used, "%s\t%d\t%ld\t%ld\t%s\t%c\t%s\t%d\t%s\n", entry->task, entry->run, (long)entry->start, (long)entry->end, run_result_names[entry->result], entry->mark == ' ' ? '-' : entry->mark, entry->reason, entry->repeat, entry->priority);
	}
	return text;
}

void scheduler_history_restore(scheduler_history *history, const char *text, time_t now, bool *saved_unsafe, time_t *last_unsafe) {
	scheduler_history_clear(history);
	const char *line = text;
	while (line && *line) {
		const char *end = strchr(line, '\n');
		size_t length = end ? (size_t)(end - line) : strlen(line);
		char buffer[INDIGO_VALUE_SIZE + 256];
		if (length < sizeof(buffer)) {
			memcpy(buffer, line, length);
			buffer[length] = 0;
			char *fields[HISTORY_FIELDS];
			int count = 0;
			char *field = buffer;
			while (count < HISTORY_FIELDS) {
				fields[count++] = field;
				char *tab = count < HISTORY_FIELDS ? strchr(field, '\t') : NULL;
				if (tab == NULL) {
					break;
				}
				*tab = 0;
				field = tab + 1;
			}
			// trailing empty fields may have been trimmed, and an entry of an older version has no repeat count and priority
			if (count >= 3 && !strcmp(fields[0], "#urgent")) {
				int done = atoi(fields[1]), failed = atoi(fields[2]);
				history->urgent_done = done < 0 ? 0 : done > MAX_URGENT_COUNT ? MAX_URGENT_COUNT : done;
				history->urgent_failed = failed < 0 ? 0 : failed > MAX_URGENT_COUNT ? MAX_URGENT_COUNT : failed;
			} else if (count >= 3 && !strcmp(fields[0], "#safety")) {
				// the conditions while the server was down are unknown, an unsafe save counts as unsafe until now
				*saved_unsafe = !strcmp(fields[1], "unsafe");
				*last_unsafe = *saved_unsafe ? now : (time_t)atol(fields[2]);
			} else if (count >= 5) {
				run_result result = RESULT_FAILED;
				for (int i = 0; i < (int)(sizeof(run_result_names) / sizeof(run_result_names[0])); i++) {
					if (!strcmp(fields[4], run_result_names[i])) {
						result = (run_result)i;
					}
				}
				char mark = count > 5 && (*fields[5] == 'H' || *fields[5] == 'U') ? *fields[5] : ' ';
				scheduler_history_insert(history, fields[0], atoi(fields[1]), count > 7 ? atoi(fields[7]) : 0, count > 8 ? fields[8] : "", (time_t)atol(fields[2]), (time_t)atol(fields[3]), result, mark, count > 6 ? fields[6] : "");
			}
		}
		line = end ? end + 1 : NULL;
	}
}
