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

/** INDIGO Scheduler agent record store, the row format of the run views and the history log file
 \file indigo_agent_scheduler_records.c
 */

#define DRIVER_NAME	"indigo_agent_scheduler"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>
#include <math.h>

#include <indigo/indigo_driver.h>
#include <indigo/indigo_uni_io.h>

#include "indigo_agent_scheduler_records.h"
#include "indigo_agent_scheduler_task.h"

#define SEPARATOR		" | "

enum {
	COLUMN_NIGHT = 0,
	COLUMN_START,
	COLUMN_END,
	COLUMN_ID,
	COLUMN_NAME,
	COLUMN_KIND,
	COLUMN_PRIORITY,
	COLUMN_STATE,
	COLUMN_REPEAT,
	COLUMN_QUALITY,
	COLUMN_REASON
};

static const char *column_names[SCHEDULER_RECORD_COLUMNS] = { "NIGHT", "START", "END", "ID", "NAME", "KIND", "PRIORITY", "STATE", "REPEAT", "QUALITY", "REASON" };

static const int current_layout[SCHEDULER_RECORD_COLUMNS] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };

const char *scheduler_record_kind_names[] = { "task", "urgent", "hook", "hold", "stopped" };

const char *scheduler_record_state_names[] = { "PLANNED", "RUNNING", "SUCCEEDED", "FAILED", "PREEMPTED", "ABORTED", "UNSAFE", "ACTIVE", "ENDED" };

// -------------------------------------------------------------------------------- Times

static long days_from_civil(int year, int month, int day) {
	year -= month <= 2 ? 1 : 0;
	long era = (year >= 0 ? year : year - 399) / 400;
	long year_of_era = year - era * 400;
	long day_of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
	long day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
	return era * 146097 + day_of_era - 719468;
}

static int days_in_month(int year, int month) {
	static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
	return month == 2 && leap ? 29 : days[month - 1];
}

// the decimal number of exactly count digits at text
static bool digits(const char *text, int count, int *value) {
	*value = 0;
	for (int i = 0; i < count; i++) {
		if (!isdigit((unsigned char)text[i])) {
			return false;
		}
		*value = *value * 10 + (text[i] - '0');
	}
	return true;
}

static bool parse_date(const char *text, int *year, int *month, int *day) {
	if (!digits(text, 4, year) || text[4] != '-' || !digits(text + 5, 2, month) || text[7] != '-' || !digits(text + 8, 2, day)) {
		return false;
	}
	return *year >= 1970 && *month >= 1 && *month <= 12 && *day >= 1 && *day <= days_in_month(*year, *month);
}

void scheduler_time_to_iso(time_t time, char *text, size_t size) {
	struct tm tm;
	char buffer[64];
	indigo_gmtime(&time, &tm);
	snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
	snprintf(text, size, "%s", buffer);
}

bool scheduler_iso_to_time(const char *text, time_t *time) {
	int year, month, day, hour, minute, second;
	if (text == NULL || strlen(text) != SCHEDULER_ISO_SIZE - 1 || !parse_date(text, &year, &month, &day)) {
		return false;
	}
	if (text[10] != 'T' || !digits(text + 11, 2, &hour) || text[13] != ':' || !digits(text + 14, 2, &minute) || text[16] != ':' || !digits(text + 17, 2, &second) || text[19] != 'Z') {
		return false;
	}
	if (hour > 23 || minute > 59 || second > 59) {
		return false;
	}
	*time = (time_t)(days_from_civil(year, month, day) * 86400L + hour * 3600L + minute * 60L + second);
	return true;
}

bool scheduler_date_valid(const char *text) {
	int year, month, day;
	return text != NULL && strlen(text) == SCHEDULER_DATE_SIZE - 1 && parse_date(text, &year, &month, &day);
}

void scheduler_night_date(time_t time, double longitude, char *text, size_t size) {
	if (longitude > 180) {
		longitude -= 360;
	}
	time_t local = time + (time_t)lround(longitude * 240) - 12 * 3600;
	struct tm tm;
	char buffer[64];
	indigo_gmtime(&local, &tm);
	snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
	snprintf(text, size, "%s", buffer);
}

void scheduler_window_start(time_t time, double longitude, int nights, char *text, size_t size) {
	scheduler_night_date(time - (time_t)(nights > 1 ? nights - 1 : 0) * 86400, longitude, text, size);
}

// -------------------------------------------------------------------------------- Rows

void scheduler_record_id(const scheduler_record *record, char *text, size_t size) {
	if (record->task > 0) {
		snprintf(text, size, "#%d.%d", record->task, record->number);
	} else {
		snprintf(text, size, "E%d", record->number);
	}
}

// a field of one line: tabs and line breaks become spaces, the text is cut to size without splitting a UTF-8 sequence
static void copy_field(char *field, size_t size, const char *text) {
	size_t length = text ? strlen(text) : 0;
	if (length >= size) {
		length = size - 1;
		while (length > 0 && ((unsigned char)text[length] & 0xC0) == 0x80) {
			length--;
		}
	}
	if (length > 0) {
		memcpy(field, text, length);
	}
	field[length] = 0;
	for (char *c = field; *c; c++) {
		if (*c == '\t' || *c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
}

void scheduler_record_set_text(scheduler_record *record, const char *name, const char *priority, const char *reason) {
	copy_field(record->name, sizeof(record->name), name);
	copy_field(record->priority, sizeof(record->priority), priority);
	copy_field(record->reason, sizeof(record->reason), reason);
}

void scheduler_record_row(const scheduler_record *record, char *row, size_t size) {
	char start[SCHEDULER_ISO_SIZE], end[SCHEDULER_ISO_SIZE], id[32], repeat[32] = "-", quality[16] = "-";
	scheduler_time_to_iso(record->start, start, sizeof(start));
	scheduler_time_to_iso(record->end, end, sizeof(end));
	scheduler_record_id(record, id, sizeof(id));
	if (record->repeat > 0) {
		snprintf(repeat, sizeof(repeat), "%d/%d", record->done, record->repeat);
	}
	if (record->quality >= 0) {
		snprintf(quality, sizeof(quality), "%d%%", record->quality);
	}
	snprintf(row, size, "%s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s", record->night, start, end, id, *record->name ? record->name : "-", scheduler_record_kind_names[record->kind], *record->priority ? record->priority : "-", scheduler_record_state_names[record->state], repeat, quality, *record->reason ? record->reason : "-");
}

bool scheduler_record_layout(const char *header, int *columns, int *count) {
	for (int i = 0; i < SCHEDULER_RECORD_COLUMNS; i++) {
		columns[i] = -1;
	}
	*count = 0;
	const char *column = header;
	const char *last = header;
	while (column != NULL) {
		const char *separator = strstr(column, SEPARATOR);
		size_t length = separator ? (size_t)(separator - column) : strlen(column);
		for (int i = 0; i < SCHEDULER_RECORD_COLUMNS; i++) {
			if (strlen(column_names[i]) == length && !strncmp(column, column_names[i], length) && columns[i] < 0) {
				columns[i] = *count;
			}
		}
		last = column;
		(*count)++;
		column = separator ? separator + strlen(SEPARATOR) : NULL;
	}
	return columns[COLUMN_NIGHT] >= 0 && columns[COLUMN_START] >= 0 && columns[COLUMN_END] >= 0 && columns[COLUMN_ID] >= 0 && columns[COLUMN_STATE] >= 0 && columns[COLUMN_REASON] == *count - 1 && !strcmp(last, "REASON");
}

// a positive decimal number of at most ten digits, up to INT_MAX, that takes the whole text
static bool positive_number(const char *text, int *value) {
	size_t length = strlen(text);
	if (length == 0 || length > 10) {
		return false;
	}
	long long result = 0;
	for (size_t i = 0; i < length; i++) {
		if (!isdigit((unsigned char)text[i])) {
			return false;
		}
		result = result * 10 + (text[i] - '0');
	}
	if (result < 1 || result > INT_MAX) {
		return false;
	}
	*value = (int)result;
	return true;
}

static bool parse_id(char *text, scheduler_record *record) {
	if (*text == 'E') {
		record->task = 0;
		return positive_number(text + 1, &record->number);
	}
	char *dot = strchr(text, '.');
	if (*text != '#' || dot == NULL) {
		return false;
	}
	*dot = 0;
	bool valid = positive_number(text + 1, &record->task) && record->task <= SCHEDULER_MAX_TASK_ID && positive_number(dot + 1, &record->number);
	*dot = '.';
	return valid;
}

static int find_name(const char *text, const char **names, int count) {
	for (int i = 0; i < count; i++) {
		if (!strcmp(text, names[i])) {
			return i;
		}
	}
	return -1;
}

bool scheduler_record_parse(const char *row, const int *columns, int count, scheduler_record *record) {
	if (columns == NULL) {
		columns = current_layout;
		count = SCHEDULER_RECORD_COLUMNS;
	}
	if (count < 1 || count > 64 || strlen(row) >= SCHEDULER_ROW_SIZE) {
		return false;
	}
	char buffer[SCHEDULER_ROW_SIZE];
	strcpy(buffer, row);
	char *fields[64];
	char *field = buffer;
	for (int i = 0; i < count; i++) {
		fields[i] = field;
		if (i < count - 1) {
			char *separator = strstr(field, SEPARATOR);
			if (separator == NULL) {
				return false;
			}
			*separator = 0;
			field = separator + strlen(SEPARATOR);
		}
	}
	const char *values[SCHEDULER_RECORD_COLUMNS];
	for (int i = 0; i < SCHEDULER_RECORD_COLUMNS; i++) {
		values[i] = columns[i] >= 0 && columns[i] < count ? fields[columns[i]] : "-";
	}
	memset(record, 0, sizeof(*record));
	if (!scheduler_date_valid(values[COLUMN_NIGHT]) || !scheduler_iso_to_time(values[COLUMN_START], &record->start) || !scheduler_iso_to_time(values[COLUMN_END], &record->end)) {
		return false;
	}
	strcpy(record->night, values[COLUMN_NIGHT]);
	if (!parse_id(fields[columns[COLUMN_ID]], record)) {
		return false;
	}
	int state = find_name(values[COLUMN_STATE], scheduler_record_state_names, RECORD_ENDED + 1);
	if (state < 0) {
		return false;
	}
	record->state = (scheduler_record_state)state;
	int kind = find_name(values[COLUMN_KIND], scheduler_record_kind_names, RECORD_KIND_STOPPED + 1);
	if (kind < 0) {
		// an unknown kind is refused; a header without KIND: a run is a task, an event is a hold
		if (columns[COLUMN_KIND] >= 0 && columns[COLUMN_KIND] < count) {
			return false;
		}
		kind = record->task > 0 ? RECORD_KIND_TASK : RECORD_KIND_HOLD;
	}
	record->kind = (scheduler_record_kind)kind;
	if ((record->task > 0) != (record->kind < RECORD_KIND_HOLD)) {
		return false;
	}
	const char *name = values[COLUMN_NAME];
	if (strlen(name) >= sizeof(record->name)) {
		return false;
	}
	strcpy(record->name, record->task == 0 && !strcmp(name, "-") ? "" : name);
	const char *priority = values[COLUMN_PRIORITY];
	if (strlen(priority) >= sizeof(record->priority)) {
		return false;
	}
	strcpy(record->priority, strcmp(priority, "-") ? priority : "");
	const char *repeat = values[COLUMN_REPEAT];
	if (strcmp(repeat, "-")) {
		char done[16], total[16];
		const char *slash = strchr(repeat, '/');
		if (slash == NULL || (size_t)(slash - repeat) >= sizeof(done) || strlen(slash + 1) >= sizeof(total)) {
			return false;
		}
		memcpy(done, repeat, slash - repeat);
		done[slash - repeat] = 0;
		strcpy(total, slash + 1);
		if (!strcmp(done, "0")) {
			record->done = 0;
		} else if (!positive_number(done, &record->done)) {
			return false;
		}
		if (!positive_number(total, &record->repeat)) {
			return false;
		}
	}
	record->quality = -1;
	const char *quality = values[COLUMN_QUALITY];
	if (strcmp(quality, "-")) {
		size_t length = strlen(quality);
		char number[8];
		if (length < 2 || length > 4 || quality[length - 1] != '%') {
			return false;
		}
		memcpy(number, quality, length - 1);
		number[length - 1] = 0;
		if (!strcmp(number, "0")) {
			record->quality = 0;
		} else if (!positive_number(number, &record->quality) || record->quality > 100) {
			return false;
		}
	}
	const char *reason = values[COLUMN_REASON];
	if (strlen(reason) >= sizeof(record->reason)) {
		return false;
	}
	strcpy(record->reason, strcmp(reason, "-") ? reason : "");
	return true;
}

// -------------------------------------------------------------------------------- Record store

bool scheduler_record_in_window(const scheduler_record *record, const char *first, double longitude) {
	char night[SCHEDULER_DATE_SIZE];
	scheduler_night_date(record->end, longitude, night, sizeof(night));
	return strcmp(night, first) >= 0;
}

static void append_record(scheduler_record **list, int *count, int *capacity, const scheduler_record *record) {
	if (*count == *capacity) {
		*capacity = *capacity ? *capacity * 2 : 64;
		*list = indigo_safe_realloc(*list, *capacity * sizeof(scheduler_record));
	}
	(*list)[(*count)++] = *record;
}

void scheduler_records_touch(scheduler_records *records) {
	records->generation++;
}

void scheduler_records_add(scheduler_records *records, const scheduler_record *record) {
	records->generation++;
	append_record(&records->finished, &records->count, &records->capacity, record);
}

bool scheduler_records_prune(scheduler_records *records, const char *first, double longitude) {
	int kept = 0;
	for (int i = 0; i < records->count; i++) {
		if (scheduler_record_in_window(records->finished + i, first, longitude)) {
			records->finished[kept++] = records->finished[i];
		}
	}
	bool removed = kept != records->count;
	records->count = kept;
	if (removed) {
		records->generation++;
	}
	return removed;
}

void scheduler_records_clear(scheduler_records *records) {
	records->generation++;
	records->count = 0;
}

void scheduler_records_clear_planned(scheduler_records *records) {
	records->generation++;
	records->planned_count = 0;
}

void scheduler_records_add_planned(scheduler_records *records, const scheduler_record *record) {
	records->generation++;
	append_record(&records->planned, &records->planned_count, &records->planned_capacity, record);
}

void scheduler_records_free(scheduler_records *records) {
	free(records->finished);
	records->finished = NULL;
	records->count = records->capacity = 0;
	free(records->planned);
	records->planned = NULL;
	records->planned_count = records->planned_capacity = 0;
}

const scheduler_record *scheduler_records_last(const scheduler_records *records, int task) {
	for (int i = records->count - 1; i >= 0; i--) {
		if (records->finished[i].task == task) {
			return records->finished + i;
		}
	}
	return NULL;
}

const scheduler_record *scheduler_records_next(const scheduler_records *records, int task) {
	const scheduler_record *next = NULL;
	for (int i = 0; i < records->planned_count; i++) {
		if (records->planned[i].task == task && (next == NULL || records->planned[i].start < next->start)) {
			next = records->planned + i;
		}
	}
	return next;
}

// a record of a view and its place in the order it was collected, which breaks the ties of the start order
typedef struct {
	const scheduler_record *record;
	int order;
} view_entry;

static int compare_starts(const void *a, const void *b) {
	const view_entry *first = a, *second = b;
	if (first->record->start != second->record->start) {
		return first->record->start < second->record->start ? -1 : 1;
	}
	return first->order - second->order;
}

// the rows of the entries separated by line feeds, none after the last; sorted by start first when sorted is set
static char *entries_text(view_entry *entries, int count, bool sorted) {
	if (sorted && count > 1) {
		qsort(entries, count, sizeof(view_entry), compare_starts);
	}
	char *text = indigo_safe_malloc((size_t)count * SCHEDULER_ROW_SIZE + 1);
	size_t used = 0;
	text[0] = 0;
	for (int i = 0; i < count; i++) {
		char row[SCHEDULER_ROW_SIZE];
		scheduler_record_row(entries[i].record, row, sizeof(row));
		used += sprintf(text + used, "%s%s", i > 0 ? "\n" : "", row);
	}
	return text;
}

static void add_entry(view_entry *entries, int *count, const scheduler_record *record) {
	entries[*count].record = record;
	entries[*count].order = *count;
	(*count)++;
}

char *scheduler_records_text(const scheduler_records *records) {
	view_entry *entries = indigo_safe_malloc((size_t)(records->count + 1) * sizeof(view_entry));
	int count = 0;
	for (int i = 0; i < records->count; i++) {
		add_entry(entries, &count, records->finished + i);
	}
	char *text = entries_text(entries, count, false);
	free(entries);
	return text;
}

char *scheduler_records_plan_text(const scheduler_records *records) {
	view_entry *entries = indigo_safe_malloc((size_t)(records->planned_count + 1) * sizeof(view_entry));
	int count = 0;
	if (records->running_valid) {
		add_entry(entries, &count, &records->running);
	}
	for (int i = 0; i < records->planned_count; i++) {
		add_entry(entries, &count, records->planned + i);
	}
	char *text = entries_text(entries, count, false);
	free(entries);
	return text;
}

char *scheduler_records_timeline_text(const scheduler_records *records, time_t now, double hours) {
	view_entry *entries = indigo_safe_malloc((size_t)(records->count + records->planned_count + RECORD_EVENT_KINDS + 1) * sizeof(view_entry));
	int count = 0;
	for (int i = 0; i < records->count && hours != 0; i++) {
		if (hours < 0 || (double)records->finished[i].end >= (double)now - hours * 3600) {
			add_entry(entries, &count, records->finished + i);
		}
	}
	for (int i = 0; i < RECORD_EVENT_KINDS; i++) {
		if (records->event_valid[i]) {
			add_entry(entries, &count, records->events + i);
		}
	}
	if (records->running_valid) {
		add_entry(entries, &count, &records->running);
	}
	for (int i = 0; i < records->planned_count; i++) {
		add_entry(entries, &count, records->planned + i);
	}
	char *text = entries_text(entries, count, true);
	free(entries);
	return text;
}

time_t scheduler_records_timeline_expiry(const scheduler_records *records, time_t now, double hours) {
	time_t expiry = 0;
	if (hours <= 0) {
		return 0;
	}
	// a record is in the window while end >= now - hours * 3600, it leaves at the first second after end + hours * 3600
	for (int i = 0; i < records->count; i++) {
		double edge = (double)records->finished[i].end + hours * 3600;
		if (edge >= (double)now) {
			time_t leaves = (time_t)floor(edge) + 1;
			if (expiry == 0 || leaves < expiry) {
				expiry = leaves;
			}
		}
	}
	return expiry;
}

// -------------------------------------------------------------------------------- Log file

// the size of a file, -1 when it cannot be opened
static long file_size(const char *path) {
	if (!indigo_uni_is_readable(path)) {
		return -1;
	}
	indigo_uni_handle *handle = indigo_uni_open_file(path, INDIGO_LOG_TRACE);
	if (handle == NULL) {
		return -1;
	}
	long size = indigo_uni_seek(handle, 0, SEEK_END);
	indigo_uni_close(&handle);
	return size;
}

bool scheduler_log_append(const char *path, const scheduler_record *record) {
	long size = file_size(path);
	char last = '\n';
	if (size > 0) {
		indigo_uni_handle *handle = indigo_uni_open_file(path, INDIGO_LOG_TRACE);
		if (handle != NULL) {
			if (indigo_uni_seek(handle, size - 1, SEEK_SET) != size - 1 || indigo_uni_read(handle, &last, 1) != 1) {
				last = '\n';
			}
			indigo_uni_close(&handle);
		}
	}
	char text[SCHEDULER_ROW_SIZE + 256];
	size_t used = 0;
	if (size <= 0) {
		used += snprintf(text + used, sizeof(text) - used, "# %s\n", SCHEDULER_RECORD_HEADER);
	} else if (last != '\n') {
		// the partial line of a crash is ended, it stays an invalid line that the readers ignore
		used += snprintf(text + used, sizeof(text) - used, "\n");
	}
	if (record != NULL) {
		char row[SCHEDULER_ROW_SIZE];
		scheduler_record_row(record, row, sizeof(row));
		used += snprintf(text + used, sizeof(text) - used, "%s\n", row);
	}
	if (used == 0) {
		return true;
	}
	indigo_uni_handle *handle = indigo_uni_append_file(path, INDIGO_LOG_TRACE);
	if (handle == NULL) {
		return false;
	}
	bool written = indigo_uni_write(handle, text, (long)used) == (long)used;
	indigo_uni_sync_file(handle);
	indigo_uni_close(&handle);
	if (!written) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to write the history log %s", path);
	}
	return written;
}

// the complete lines of a mapped log file: its text up to the last line feed and the layout of its header line
typedef struct {
	const char *data;
	size_t mapped;
	size_t size;
	int columns[SCHEDULER_RECORD_COLUMNS];
	int count;
	// the offset of the first line after the header
	size_t first;
} log_text;

static bool open_log(const char *path, log_text *log) {
	memset(log, 0, sizeof(*log));
	memcpy(log->columns, current_layout, sizeof(current_layout));
	log->count = SCHEDULER_RECORD_COLUMNS;
	if (file_size(path) <= 0) {
		return false;
	}
	log->data = indigo_uni_map_file(path, &log->mapped);
	if (log->data == NULL) {
		return false;
	}
	// a last line without a line feed is ignored
	size_t size = log->mapped;
	while (size > 0 && log->data[size - 1] != '\n') {
		size--;
	}
	log->size = size;
	if (size > 2 && log->data[0] == '#' && log->data[1] == ' ') {
		const char *end = memchr(log->data, '\n', size);
		size_t length = (size_t)(end - log->data) - 2;
		if (length < SCHEDULER_ROW_SIZE) {
			char header[SCHEDULER_ROW_SIZE];
			memcpy(header, log->data + 2, length);
			header[length] = 0;
			int columns[SCHEDULER_RECORD_COLUMNS], count;
			if (scheduler_record_layout(header, columns, &count)) {
				memcpy(log->columns, columns, sizeof(columns));
				log->count = count;
			}
		}
		log->first = (size_t)(end - log->data) + 1;
	}
	return true;
}

static void close_log(log_text *log) {
	indigo_uni_unmap_file(log->data, log->mapped);
	log->data = NULL;
}

// the line from offset to its line feed; false for a comment, a line too long or one that is not a valid row
static bool log_record(const log_text *log, size_t offset, size_t length, scheduler_record *record) {
	if (length == 0 || length >= SCHEDULER_ROW_SIZE || log->data[offset] == '#') {
		return false;
	}
	char line[SCHEDULER_ROW_SIZE];
	memcpy(line, log->data + offset, length);
	line[length] = 0;
	if (length > 0 && line[length - 1] == '\r') {
		line[length - 1] = 0;
	}
	return scheduler_record_parse(line, log->columns, log->count, record);
}

int scheduler_log_read_window(const char *path, const char *first, double longitude, scheduler_records *records) {
	scheduler_records_clear(records);
	log_text log;
	if (!open_log(path, &log)) {
		return 0;
	}
	// the rows are appended when their records end, so the window is read from the end of the file back to the first row that ended before it; a record of an older night that ends inside it, a long event, belongs to it
	scheduler_records window = { 0 };
	size_t end = log.size;
	while (end > log.first) {
		size_t start = end - 1;
		while (start > log.first && log.data[start - 1] != '\n') {
			start--;
		}
		scheduler_record record;
		if (log_record(&log, start, end - 1 - start, &record)) {
			if (!scheduler_record_in_window(&record, first, longitude)) {
				break;
			}
			scheduler_records_add(&window, &record);
		}
		end = start;
	}
	close_log(&log);
	for (int i = window.count - 1; i >= 0; i--) {
		scheduler_records_add(records, window.finished + i);
	}
	scheduler_records_free(&window);
	return records->count;
}

void scheduler_log_max_ids(const char *path, int *task_id, int *event_id) {
	*task_id = *event_id = 0;
	log_text log;
	if (!open_log(path, &log)) {
		return;
	}
	size_t start = log.first;
	while (start < log.size) {
		const char *line_end = memchr(log.data + start, '\n', log.size - start);
		size_t length = (size_t)(line_end - (log.data + start));
		scheduler_record record;
		if (log_record(&log, start, length, &record)) {
			if (record.task > *task_id) {
				*task_id = record.task;
			}
			if (record.task == 0 && record.number > *event_id) {
				*event_id = record.number;
			}
		}
		start += length + 1;
	}
	close_log(&log);
}

bool scheduler_log_rename(const char *path, time_t time, char *renamed, size_t size) {
	*renamed = 0;
	if (!indigo_uni_is_readable(path)) {
		return true;
	}
	char iso[SCHEDULER_ISO_SIZE], stamp[SCHEDULER_ISO_SIZE];
	scheduler_time_to_iso(time, iso, sizeof(iso));
	// a file name without the colons, which Windows refuses
	int used = 0;
	for (const char *c = iso; *c; c++) {
		if (*c != '-' && *c != ':') {
			stamp[used++] = *c;
		}
	}
	stamp[used] = 0;
	snprintf(renamed, size, "%s.%s", path, stamp);
	for (int i = 2; indigo_uni_is_readable(renamed) && i < 1000; i++) {
		snprintf(renamed, size, "%s.%s-%d", path, stamp, i);
	}
	if (indigo_uni_is_readable(renamed) || !indigo_uni_replace_file(path, renamed)) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to rename the history log %s", path);
		*renamed = 0;
		return false;
	}
	return true;
}

// -------------------------------------------------------------------------------- Query

static bool parse_bound(const char *text, char *date, time_t *time, bool *has_time) {
	*date = 0;
	*has_time = false;
	if (*text == 0) {
		return true;
	}
	if (scheduler_date_valid(text)) {
		strcpy(date, text);
		return true;
	}
	if (scheduler_iso_to_time(text, time)) {
		*has_time = true;
		return true;
	}
	return false;
}

bool scheduler_query_parse(const char *from, const char *to, const char *task, scheduler_query *query, char *error, size_t size) {
	memset(query, 0, sizeof(*query));
	if (!parse_bound(from, query->from_date, &query->from_time, &query->has_from_time)) {
		snprintf(error, size, "FROM '%s' is neither a date YYYY-MM-DD nor a time YYYY-MM-DDTHH:MM:SSZ", from);
		return false;
	}
	if (!parse_bound(to, query->to_date, &query->to_time, &query->has_to_time)) {
		snprintf(error, size, "TO '%s' is neither a date YYYY-MM-DD nor a time YYYY-MM-DDTHH:MM:SSZ", to);
		return false;
	}
	if (*task == '#') {
		query->task_id = scheduler_reference_id(task);
		if (query->task_id <= 0) {
			snprintf(error, size, "TASK '%s' is not a task ID", task);
			return false;
		}
	} else if (strlen(task) >= sizeof(query->task_name)) {
		snprintf(error, size, "TASK '%s' is not a task name", task);
		return false;
	} else {
		strcpy(query->task_name, task);
	}
	return true;
}

static bool query_matches(const scheduler_query *query, const scheduler_record *record) {
	if ((*query->from_date && strcmp(record->night, query->from_date) < 0) || (*query->to_date && strcmp(record->night, query->to_date) > 0)) {
		return false;
	}
	if ((query->has_from_time && record->start < query->from_time) || (query->has_to_time && record->start > query->to_time)) {
		return false;
	}
	if (query->task_id > 0 && record->task != query->task_id) {
		return false;
	}
	return *query->task_name == 0 || (record->task > 0 && !strcasecmp(record->name, query->task_name));
}

char *scheduler_log_query(const char *path, const scheduler_query *query, int max_lines, int *count, bool *truncated) {
	*count = 0;
	*truncated = false;
	log_text log;
	if (max_lines < 1 || !open_log(path, &log)) {
		char *empty = indigo_safe_malloc(1);
		*empty = 0;
		return empty;
	}
	// the newest max_lines matches in a ring of their offsets
	size_t *offsets = indigo_safe_malloc((size_t)max_lines * sizeof(size_t));
	size_t *lengths = indigo_safe_malloc((size_t)max_lines * sizeof(size_t));
	long matches = 0;
	size_t start = log.first;
	while (start < log.size) {
		const char *line_end = memchr(log.data + start, '\n', log.size - start);
		size_t length = (size_t)(line_end - (log.data + start));
		scheduler_record record;
		if (log_record(&log, start, length, &record) && query_matches(query, &record)) {
			offsets[matches % max_lines] = start;
			lengths[matches % max_lines] = length;
			matches++;
		}
		start += length + 1;
	}
	int returned = matches > max_lines ? max_lines : (int)matches;
	*truncated = matches > max_lines;
	char *text = indigo_safe_malloc((size_t)returned * SCHEDULER_ROW_SIZE + 1);
	size_t used = 0;
	text[0] = 0;
	for (int i = 0; i < returned; i++) {
		long index = (matches - returned + i) % max_lines;
		scheduler_record record;
		char row[SCHEDULER_ROW_SIZE];
		log_record(&log, offsets[index], lengths[index], &record);
		scheduler_record_row(&record, row, sizeof(row));
		used += sprintf(text + used, "%s%s", i > 0 ? "\n" : "", row);
	}
	*count = returned;
	free(offsets);
	free(lengths);
	close_log(&log);
	return text;
}
