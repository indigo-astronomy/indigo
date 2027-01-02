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
#include <errno.h>
#include <sys/stat.h>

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
	COLUMN_TARGET_TYPE,
	COLUMN_TARGET,
	COLUMN_REASON,
	COLUMN_PROJECT,
	COLUMN_CHARGE
};

static const char *column_names[SCHEDULER_RECORD_FIELDS] = { "NIGHT", "START", "END", "ID", "NAME", "KIND", "PRIORITY", "STATE", "REPEAT", "QUALITY", "TARGET_TYPE", "TARGET", "REASON", "PROJECT", "CHARGE" };

// the columns of the fields in the base layout, SCHEDULER_RECORD_HEADER
static const int base_layout[SCHEDULER_RECORD_FIELDS] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, -1, -1 };

const char *scheduler_record_kind_names[] = { "task", "urgent", "hook", "hold", "stopped", "semester", "adjust", "end", "balance", "allocation" };

const char *scheduler_record_state_names[] = { "PLANNED", "RUNNING", "SUCCEEDED", "FAILED", "PREEMPTED", "ABORTED", "UNSAFE", "ACTIVE", "ENDED", "MISSED" };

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

// the seconds by which the local mean solar time at the longitude is ahead of UTC
static time_t solar_offset(double longitude) {
	return (time_t)lround((longitude > 180 ? longitude - 360 : longitude) * 240);
}

bool scheduler_date_noon(const char *text, double longitude, time_t *time) {
	int year, month, day;
	if (!scheduler_date_valid(text) || !parse_date(text, &year, &month, &day)) {
		return false;
	}
	*time = (time_t)days_from_civil(year, month, day) * 86400 + 12 * 3600 - solar_offset(longitude);
	return true;
}

void scheduler_night_date(time_t time, double longitude, char *text, size_t size) {
	time_t local = time + solar_offset(longitude) - 12 * 3600;
	struct tm tm;
	char buffer[64];
	indigo_gmtime(&local, &tm);
	snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
	snprintf(text, size, "%s", buffer);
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

void scheduler_target_text(double ra, double dec, char *text, size_t size) {
	long ra_seconds = lround(fmod(fmod(ra, 24) + 24, 24) * 3600) % 86400;
	long dec_seconds = lround(fabs(dec) * 3600);
	char buffer[64];
	snprintf(buffer, sizeof(buffer), "%02ld:%02ld:%02ld %c%02ld:%02ld:%02ld", ra_seconds / 3600, ra_seconds / 60 % 60, ra_seconds % 60, dec < 0 && dec_seconds > 0 ? '-' : '+', dec_seconds / 3600, dec_seconds / 60 % 60, dec_seconds % 60);
	snprintf(text, size, "%s", buffer);
}

void scheduler_record_set_text(scheduler_record *record, const char *name, const char *priority, const char *reason) {
	copy_field(record->name, sizeof(record->name), name);
	copy_field(record->priority, sizeof(record->priority), priority);
	copy_field(record->reason, sizeof(record->reason), reason);
}

void scheduler_project_column(const char *project, char *text, size_t size) {
	snprintf(text, size, "%s", *project ? project : "-");
	for (char *c = text; *c; c++) {
		if (*c == '|') {
			*c = '/';
		}
	}
}

void scheduler_hours_text(long long seconds, bool sign, char *text, size_t size) {
	long long minutes = llround((double)seconds / 60.0);
	long long magnitude = minutes < 0 ? -minutes : minutes;
	snprintf(text, size, "%s%lldh%02lld", minutes < 0 ? "-" : sign ? "+" : "", magnitude / 60, magnitude % 60);
}

// the CHARGE column: "-" when nothing was charged, signed for an adjustment
static void charge_text(const scheduler_record *record, char *text, size_t size) {
	if (!record->charged) {
		snprintf(text, size, "-");
	} else {
		scheduler_hours_text(record->charge, record->kind == RECORD_KIND_ADJUST, text, size);
	}
}

void scheduler_record_row_mode(const scheduler_record *record, bool accounting, char *row, size_t size) {
	if (!accounting) {
		scheduler_record_row(record, row, size);
		return;
	}
	char start[SCHEDULER_ISO_SIZE], end[SCHEDULER_ISO_SIZE], id[32], repeat[32] = "-", quality[16] = "-", charge[32];
	scheduler_time_to_iso(record->start, start, sizeof(start));
	scheduler_time_to_iso(record->end, end, sizeof(end));
	scheduler_record_id(record, id, sizeof(id));
	if (record->repeat > 0) {
		snprintf(repeat, sizeof(repeat), "%d/%d", record->done, record->repeat);
	}
	if (record->quality >= 0) {
		snprintf(quality, sizeof(quality), "%d%%", record->quality);
	}
	charge_text(record, charge, sizeof(charge));
	char project[SCHEDULER_FITS_TEXT_SIZE];
	scheduler_project_column(record->project, project, sizeof(project));
	snprintf(row, size, "%s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s", record->night, start, end, id, *record->name ? record->name : "-", scheduler_record_kind_names[record->kind], *record->priority ? record->priority : "-", scheduler_record_state_names[record->state], repeat, quality, indigo_scheduler_target_type_name(record->target_type), *record->target ? record->target : "-", project, charge, *record->reason ? record->reason : "-");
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
	snprintf(row, size, "%s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s", record->night, start, end, id, *record->name ? record->name : "-", scheduler_record_kind_names[record->kind], *record->priority ? record->priority : "-", scheduler_record_state_names[record->state], repeat, quality, indigo_scheduler_target_type_name(record->target_type), *record->target ? record->target : "-", *record->reason ? record->reason : "-");
}

bool scheduler_record_fields(const char *header, int *columns, int *count) {
	for (int i = 0; i < SCHEDULER_RECORD_FIELDS; i++) {
		columns[i] = -1;
	}
	*count = 0;
	const char *column = header;
	const char *last = header;
	while (column != NULL) {
		const char *separator = strstr(column, SEPARATOR);
		size_t length = separator ? (size_t)(separator - column) : strlen(column);
		for (int i = 0; i < SCHEDULER_RECORD_FIELDS; i++) {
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

bool scheduler_record_layout(const char *header, int *columns, int *count) {
	int fields[SCHEDULER_RECORD_FIELDS];
	bool valid = scheduler_record_fields(header, fields, count);
	memcpy(columns, fields, SCHEDULER_RECORD_COLUMNS * sizeof(int));
	return valid;
}

// a signed "<h>h<MM>" of the CHARGE column
static bool parse_charge(const char *text, long long *seconds) {
	const char *c = text;
	bool negative = *c == '-';
	if (*c == '-' || *c == '+') {
		c++;
	}
	long long hours = 0;
	int digits = 0;
	while (isdigit((unsigned char)*c) && digits < 12) {
		hours = hours * 10 + (*c++ - '0');
		digits++;
	}
	if (digits == 0 || *c != 'h' || !isdigit((unsigned char)c[1]) || !isdigit((unsigned char)c[2]) || c[3] != 0) {
		return false;
	}
	int minutes = (c[1] - '0') * 10 + (c[2] - '0');
	if (minutes > 59) {
		return false;
	}
	*seconds = (hours * 60 + minutes) * 60 * (negative ? -1 : 1);
	return true;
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

// the target type of a name of indigo_scheduler_target_type_name(); false for any other text
static bool parse_target_type(const char *text, scheduler_target_type *type) {
	for (int i = SCHEDULER_TARGET_NONE; i <= SCHEDULER_TARGET_ORBIT; i++) {
		if (!strcmp(text, indigo_scheduler_target_type_name((scheduler_target_type)i))) {
			*type = (scheduler_target_type)i;
			return true;
		}
	}
	return false;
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
		return scheduler_record_parse_fields(row, NULL, 0, record);
	}
	int fields[SCHEDULER_RECORD_FIELDS];
	memcpy(fields, base_layout, sizeof(fields));
	memcpy(fields, columns, SCHEDULER_RECORD_COLUMNS * sizeof(int));
	return scheduler_record_parse_fields(row, fields, count, record);
}

bool scheduler_record_parse_fields(const char *row, const int *columns, int count, scheduler_record *record) {
	if (columns == NULL) {
		columns = base_layout;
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
	const char *values[SCHEDULER_RECORD_FIELDS];
	for (int i = 0; i < SCHEDULER_RECORD_FIELDS; i++) {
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
	int state = find_name(values[COLUMN_STATE], scheduler_record_state_names, RECORD_STATE_COUNT);
	if (state < 0) {
		return false;
	}
	record->state = (scheduler_record_state)state;
	int kind = find_name(values[COLUMN_KIND], scheduler_record_kind_names, RECORD_KIND_COUNT);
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
	if (!parse_target_type(values[COLUMN_TARGET_TYPE], &record->target_type)) {
		return false;
	}
	const char *target = values[COLUMN_TARGET];
	if (strlen(target) >= sizeof(record->target)) {
		return false;
	}
	strcpy(record->target, strcmp(target, "-") ? target : "");
	const char *project = values[COLUMN_PROJECT];
	if (strlen(project) >= sizeof(record->project)) {
		return false;
	}
	strcpy(record->project, strcmp(project, "-") ? project : "");
	const char *charge = values[COLUMN_CHARGE];
	if (strcmp(charge, "-")) {
		if (!parse_charge(charge, &record->charge)) {
			return false;
		}
		record->charged = true;
	}
	const char *reason = values[COLUMN_REASON];
	if (strlen(reason) >= sizeof(record->reason)) {
		return false;
	}
	strcpy(record->reason, strcmp(reason, "-") ? reason : "");
	return true;
}

// -------------------------------------------------------------------------------- Record store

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

// the oldest finished records beyond keep are dropped
static bool drop_oldest(scheduler_records *records, int keep) {
	if (keep < 0 || records->count <= keep) {
		return false;
	}
	int dropped = records->count - keep;
	memmove(records->finished, records->finished + dropped, (size_t)keep * sizeof(scheduler_record));
	records->count = keep;
	records->generation++;
	return true;
}

void scheduler_records_add(scheduler_records *records, const scheduler_record *record) {
	records->generation++;
	if (records->limit > 0) {
		drop_oldest(records, records->limit - 1);
	}
	append_record(&records->finished, &records->count, &records->capacity, record);
}

bool scheduler_records_limit(scheduler_records *records, int limit) {
	records->limit = limit > 0 ? limit : 0;
	return records->limit > 0 && drop_oldest(records, records->limit);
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
static char *entries_text(view_entry *entries, int count, bool sorted, bool accounting) {
	if (sorted && count > 1) {
		qsort(entries, count, sizeof(view_entry), compare_starts);
	}
	char *text = indigo_safe_malloc((size_t)count * SCHEDULER_ROW_SIZE + 1);
	size_t used = 0;
	text[0] = 0;
	for (int i = 0; i < count; i++) {
		char row[SCHEDULER_ROW_SIZE];
		scheduler_record_row_mode(entries[i].record, accounting, row, sizeof(row));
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
	return scheduler_records_text_mode(records, false);
}

char *scheduler_records_text_mode(const scheduler_records *records, bool accounting) {
	view_entry *entries = indigo_safe_malloc((size_t)(records->count + 1) * sizeof(view_entry));
	int count = 0;
	for (int i = 0; i < records->count; i++) {
		add_entry(entries, &count, records->finished + i);
	}
	char *text = entries_text(entries, count, false, accounting);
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
	char *text = entries_text(entries, count, false, false);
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
	char *text = entries_text(entries, count, true, false);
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

// a header line of a log file and the layout of the rows below it, up to the next header line
typedef struct {
	// the offset of the first line after the header line
	size_t offset;
	int columns[SCHEDULER_RECORD_FIELDS];
	int count;
	// the header line is "# " followed by the header of the mode the file was opened for
	bool current;
} log_layout;

// the complete lines of a mapped log file: its text up to the last line feed and the layouts of its header lines in file order;
// the first layout, at offset 0, is the current one for rows before any header line
typedef struct {
	const char *data;
	size_t mapped;
	size_t size;
	log_layout *layouts;
	int layout_count;
} log_text;

static void close_log(log_text *log) {
	if (log->data != NULL) {
		indigo_uni_unmap_file(log->data, log->mapped);
		log->data = NULL;
	}
	free(log->layouts);
	log->layouts = NULL;
	log->layout_count = 0;
}

// every line "# <header>" with a valid header starts a layout; the header line of a file written by an earlier version is followed by the current one when a later version appends to it
static bool open_log(const char *path, bool accounting, log_text *log) {
	memset(log, 0, sizeof(*log));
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
	int capacity = 4;
	log->layouts = indigo_safe_malloc(capacity * sizeof(log_layout));
	log->layout_count = 1;
	log->layouts[0].offset = 0;
	memcpy(log->layouts[0].columns, base_layout, sizeof(base_layout));
	log->layouts[0].count = SCHEDULER_RECORD_COLUMNS;
	log->layouts[0].current = !accounting;
	for (size_t offset = 0; offset < size;) {
		const char *line = log->data + offset;
		const char *end = memchr(line, '\n', size - offset);
		size_t length = (size_t)(end - line);
		// the CR of a CRLF line end is not a part of the header, as in log_record()
		size_t text = length > 0 && line[length - 1] == '\r' ? length - 1 : length;
		if (text > 2 && line[0] == '#' && line[1] == ' ' && text - 2 < SCHEDULER_ROW_SIZE) {
			char header[SCHEDULER_ROW_SIZE];
			memcpy(header, line + 2, text - 2);
			header[text - 2] = 0;
			int columns[SCHEDULER_RECORD_FIELDS], count;
			if (scheduler_record_fields(header, columns, &count)) {
				if (log->layout_count == capacity) {
					capacity *= 2;
					log->layouts = indigo_safe_realloc(log->layouts, capacity * sizeof(log_layout));
				}
				log_layout *layout = log->layouts + log->layout_count++;
				layout->offset = offset + length + 1;
				memcpy(layout->columns, columns, sizeof(columns));
				layout->count = count;
				layout->current = !strcmp(header, accounting ? SCHEDULER_RECORD_ACCOUNTING_HEADER : SCHEDULER_RECORD_HEADER);
			}
		}
		offset += length + 1;
	}
	return true;
}

// the layout of the line at offset: that of the nearest header line above it
static const log_layout *layout_at(const log_text *log, size_t offset) {
	int i = log->layout_count - 1;
	while (i > 0 && log->layouts[i].offset > offset) {
		i--;
	}
	return log->layouts + i;
}

bool scheduler_log_append(const char *path, const scheduler_record *record) {
	return scheduler_log_append_mode(path, record, false);
}

bool scheduler_log_append_mode(const char *path, const scheduler_record *record, bool accounting) {
	long size = file_size(path);
	char last = '\n';
	bool header = size <= 0;
	if (size > 0) {
		indigo_uni_handle *handle = indigo_uni_open_file(path, INDIGO_LOG_TRACE);
		if (handle != NULL) {
			if (indigo_uni_seek(handle, size - 1, SEEK_SET) != size - 1 || indigo_uni_read(handle, &last, 1) != 1) {
				last = '\n';
			}
			indigo_uni_close(&handle);
		}
		// a file of an earlier version gets the current header line, its older rows keep the columns of their header line
		log_text log;
		if (record != NULL && open_log(path, accounting, &log)) {
			header = !log.layouts[log.layout_count - 1].current;
			close_log(&log);
		}
	}
	char text[SCHEDULER_ROW_SIZE + 256];
	size_t used = 0;
	if (size > 0 && last != '\n') {
		// the partial line of a crash is ended, it stays an invalid line that the readers ignore
		used += snprintf(text + used, sizeof(text) - used, "\n");
	}
	if (header) {
		used += snprintf(text + used, sizeof(text) - used, "# %s\n", accounting ? SCHEDULER_RECORD_ACCOUNTING_HEADER : SCHEDULER_RECORD_HEADER);
	}
	if (record != NULL) {
		char row[SCHEDULER_ROW_SIZE];
		scheduler_record_row_mode(record, accounting, row, sizeof(row));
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

// the line from offset to its line feed; false for a comment or a header line, a line too long or one that is not a valid row of its layout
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
	const log_layout *layout = layout_at(log, offset);
	return scheduler_record_parse_fields(line, layout->columns, layout->count, record);
}

// the newest length valid rows (all with length 0), read from the end of the file, newest first
static void newest_rows(const log_text *log, int length, scheduler_records *records) {
	size_t end = log->size;
	while (end > 0 && (length <= 0 || records->count < length)) {
		size_t start = end - 1;
		while (start > 0 && log->data[start - 1] != '\n') {
			start--;
		}
		scheduler_record record;
		if (log_record(log, start, end - 1 - start, &record)) {
			append_record(&records->finished, &records->count, &records->capacity, &record);
		}
		end = start;
	}
}

int scheduler_log_read_newest(const char *path, scheduler_records *records) {
	scheduler_records_clear(records);
	log_text log;
	if (!open_log(path, false, &log)) {
		return 0;
	}
	// the rows are appended when their records end, so the newest are read from the end of the file, newest first, and turned around
	scheduler_records newest = { 0 };
	newest_rows(&log, records->limit, &newest);
	close_log(&log);
	for (int i = newest.count - 1; i >= 0; i--) {
		scheduler_records_add(records, newest.finished + i);
	}
	scheduler_records_free(&newest);
	return records->count;
}

void scheduler_log_max_ids(const char *path, int *task_id, int *event_id) {
	*task_id = *event_id = 0;
	log_text log;
	if (!open_log(path, false, &log)) {
		return;
	}
	size_t start = 0;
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

bool scheduler_log_clear(const char *path) {
	return scheduler_log_clear_mode(path, false);
}

bool scheduler_log_clear_mode(const char *path, bool accounting) {
	char header[SCHEDULER_ROW_SIZE + 4];
	long used = snprintf(header, sizeof(header), "# %s\n", accounting ? SCHEDULER_RECORD_ACCOUNTING_HEADER : SCHEDULER_RECORD_HEADER);
	indigo_uni_handle *handle = indigo_uni_create_file(path, INDIGO_LOG_TRACE);
	if (handle == NULL) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to clear the history log %s", path);
		return false;
	}
	bool written = indigo_uni_write(handle, header, used) == used;
	indigo_uni_sync_file(handle);
	indigo_uni_close(&handle);
	if (!written) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to clear the history log %s", path);
	}
	return written;
}

// a log with anything but header lines and empty lines, also one with only the partial line of a crash; only a missing file and one known to be empty have no rows, a log that cannot be read counts as one with rows
static bool log_has_rows(const char *path) {
	struct stat status;
	if (stat(path, &status) != 0) {
		return errno != ENOENT;
	}
	if (status.st_size == 0) {
		return false;
	}
	if (!indigo_uni_is_readable(path)) {
		return true;
	}
	size_t size = 0;
	const char *data = indigo_uni_map_file(path, &size);
	if (data == NULL) {
		return true;
	}
	bool rows = false;
	for (size_t offset = 0; offset < size && !rows;) {
		const char *end = memchr(data + offset, '\n', size - offset);
		size_t length = end != NULL ? (size_t)(end - data) - offset : size - offset;
		rows = length > 0 && data[offset] != '#' && data[offset] != '\r';
		offset += length + 1;
	}
	indigo_uni_unmap_file(data, size);
	return rows;
}

bool scheduler_log_archive(const char *path, bool accounting, time_t now, char *archive, size_t size) {
	*archive = 0;
	if (!log_has_rows(path)) {
		return scheduler_log_clear_mode(path, accounting);
	}
	struct tm tm;
	indigo_gmtime(&now, &tm);
	char name[1024];
	int length = snprintf(name, sizeof(name), "%s.%04d%02d%02d-%02d%02d%02d", path, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
	// room for the number of a taken name
	if (length < 0 || length + 12 >= (int)sizeof(name) || length + 12 >= (int)size) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "The path of the history log %s is too long", path);
		return false;
	}
	// indigo_uni_replace_file() would overwrite an older log
	struct stat status;
	for (int i = 1; stat(name, &status) == 0; i++) {
		snprintf(name + length, sizeof(name) - length, "-%d", i);
	}
	if (!indigo_uni_replace_file(path, name)) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to rename the history log %s to %s", path, name);
		return false;
	}
	if (!scheduler_log_clear_mode(path, accounting)) {
		if (!indigo_uni_replace_file(name, path)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to rename the history log %s back to %s", name, path);
		}
		return false;
	}
	snprintf(archive, size, "%s", name);
	return true;
}
