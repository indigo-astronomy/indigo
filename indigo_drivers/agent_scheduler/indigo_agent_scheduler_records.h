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
 \file indigo_agent_scheduler_records.h
 */

#ifndef agent_scheduler_records_h
#define agent_scheduler_records_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_header.h"

#ifdef __cplusplus
extern "C" {
#endif

// the columns of a row, SCHEDULER_DATA_MODEL.md section 4; REASON is always the last one and takes the rest of the line
#define SCHEDULER_RECORD_COLUMNS			11
#define SCHEDULER_RECORD_HEADER				"NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | REASON"
// a row is at most about 750 bytes: the reason of INDIGO_VALUE_SIZE - 1 bytes, the name, the priority, the times and the separators
#define SCHEDULER_ROW_SIZE						1024
// "YYYY-MM-DDTHH:MM:SSZ" and "YYYY-MM-DD" with their terminating NUL
#define SCHEDULER_ISO_SIZE						21
#define SCHEDULER_DATE_SIZE						11
#define SCHEDULER_PRIORITY_SIZE				48
// the most lines of AGENT_SCHEDULER_HISTORY_RESULT
#define SCHEDULER_QUERY_MAX_LINES			10000

typedef enum {
	RECORD_KIND_TASK = 0,
	RECORD_KIND_URGENT,
	RECORD_KIND_HOOK,
	RECORD_KIND_HOLD,
	RECORD_KIND_STOPPED
} scheduler_record_kind;

#define RECORD_EVENT_KINDS						2

typedef enum {
	RECORD_PLANNED = 0,
	RECORD_RUNNING,
	RECORD_SUCCEEDED,
	RECORD_FAILED,
	RECORD_PREEMPTED,
	RECORD_ABORTED,
	RECORD_UNSAFE,
	RECORD_ACTIVE,
	RECORD_ENDED
} scheduler_record_state;

/** One run or event, SCHEDULER_DATA_MODEL.md section 3. The ID is "#<task>.<number>" for a run and "E<number>" for an event (task 0).
 */
typedef struct {
	int task;
	int number;
	// the task name when the record was made, never updated by a rename; empty for an event
	char name[SCHEDULER_TASK_NAME_SIZE];
	scheduler_record_kind kind;
	char priority[SCHEDULER_PRIORITY_SIZE];
	// the date of the evening on which the night of the record started, "YYYY-MM-DD"
	char night[SCHEDULER_DATE_SIZE];
	time_t start, end;
	scheduler_record_state state;
	// "<done>/<repeat>" when the record was made; repeat 0 is "-" (hooks and events)
	int done, repeat;
	// the run quality in percent, -1 is "-"
	int quality;
	char reason[INDIGO_VALUE_SIZE];
} scheduler_record;

/** The record store, the single source of the run views: the finished records of the history window, oldest first, the running run, the active events, one per event kind, and the planned records of the last plan in start order.
 */
typedef struct {
	scheduler_record *finished;
	int count, capacity;
	bool running_valid;
	scheduler_record running;
	bool event_valid[RECORD_EVENT_KINDS];
	scheduler_record events[RECORD_EVENT_KINDS];
	scheduler_record *planned;
	int planned_count, planned_capacity;
	// changed with every change of the store, so the views are built again only when it changed
	unsigned generation;
} scheduler_records;

/** The filter of AGENT_SCHEDULER_HISTORY_QUERY: a bound is a night date ("YYYY-MM-DD", compared with NIGHT) or a time (compared with START), empty when open; the task is an ID (task_id > 0) or a name compared without regard to case, empty for all.
 */
typedef struct {
	char from_date[SCHEDULER_DATE_SIZE], to_date[SCHEDULER_DATE_SIZE];
	time_t from_time, to_time;
	bool has_from_time, has_to_time;
	int task_id;
	char task_name[SCHEDULER_TASK_NAME_SIZE];
} scheduler_query;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The names of the record kinds and states, as written in the rows.
 */
extern const char *scheduler_record_kind_names[];
extern const char *scheduler_record_state_names[];

/** "YYYY-MM-DDTHH:MM:SSZ" of a UTC time; one of the two conversions between time_t and the ISO text of the agent.
 */
extern void scheduler_time_to_iso(time_t time, char *text, size_t size);

/** The UTC time of exactly "YYYY-MM-DDTHH:MM:SSZ"; false for any other text or an invalid date, *time unchanged. The other one of the two conversions.
 */
extern bool scheduler_iso_to_time(const char *text, time_t *time);

/** Whether text is exactly a valid "YYYY-MM-DD".
 */
extern bool scheduler_date_valid(const char *text);

/** The date of the evening on which the night containing time started: the UTC date of the local mean solar time at the longitude (degrees east, 0 to 360 or -180 to 180) moved back by 12 hours, so a night from noon to noon has one date.
 */
extern void scheduler_night_date(time_t time, double longitude, char *text, size_t size);

/** The first night of a history window of nights nights at time: the night date of time moved back by nights - 1 days.
 */
extern void scheduler_window_start(time_t time, double longitude, int nights, char *text, size_t size);

/** The ID of a record: "#<task>.<number>" or "E<number>".
 */
extern void scheduler_record_id(const scheduler_record *record, char *text, size_t size);

/** Fill the text fields of a record: tabs and line breaks in the name, the priority and the reason become spaces and every field is cut to its size.
 */
extern void scheduler_record_set_text(scheduler_record *record, const char *name, const char *priority, const char *reason);

/** The row of a record, SCHEDULER_DATA_MODEL.md section 4, without a line feed.
 */
extern void scheduler_record_row(const scheduler_record *record, char *row, size_t size);

/** The column of each field of the row format in a header ("NIGHT | START | ..."), -1 for a field the header does not name, and the count of columns of the header; false when the header lacks NIGHT, START, END, ID or STATE, or ends with another column than REASON.
 */
extern bool scheduler_record_layout(const char *header, int *columns, int *count);

/** Parse a row of a header with the layout of scheduler_record_layout() (NULL for the current header); false for a row that is not valid. The reason takes the rest of the row, so it may contain " | ".
 */
extern bool scheduler_record_parse(const char *row, const int *columns, int count, scheduler_record *record);

/** Whether a record belongs to a history window that starts with the night first: its span reaches into the window, that is, the night date of its end at the longitude is first or later.
 */
extern bool scheduler_record_in_window(const scheduler_record *record, const char *first, double longitude);

/** Append a finished record to the store, oldest first.
 */
extern void scheduler_records_add(scheduler_records *records, const scheduler_record *record);

/** Remove the finished records that are not in the history window starting with the night first, see scheduler_record_in_window(); returns whether any was removed.
 */
extern bool scheduler_records_prune(scheduler_records *records, const char *first, double longitude);

/** Remove the finished records, the running run, the active events and the planned records are kept.
 */
extern void scheduler_records_clear(scheduler_records *records);

/** Mark the store changed after a change of the running run or an active event made directly in their fields.
 */
extern void scheduler_records_touch(scheduler_records *records);

/** Remove the planned records, before the records of a new plan are added.
 */
extern void scheduler_records_clear_planned(scheduler_records *records);

/** Append a planned record; the records of a plan are added in start order.
 */
extern void scheduler_records_add_planned(scheduler_records *records, const scheduler_record *record);

/** Release the finished and the planned records.
 */
extern void scheduler_records_free(scheduler_records *records);

/** The latest finished record of the task, NULL when the history window has none.
 */
extern const scheduler_record *scheduler_records_last(const scheduler_records *records, int task);

/** The first planned record of the task, NULL when the plan has none.
 */
extern const scheduler_record *scheduler_records_next(const scheduler_records *records, int task);

/** The ENTRIES of the history: the rows of the finished records, oldest first, separated by line feeds, none after the last; the result is allocated.
 */
extern char *scheduler_records_text(const scheduler_records *records);

/** The ENTRIES of the plan: the row of the running run, if any, then the rows of the planned records in start order; the result is allocated.
 */
extern char *scheduler_records_plan_text(const scheduler_records *records);

/** The ENTRIES of the timeline: the finished records that end within hours before now (all with a negative hours, none with 0), the active events, the running run and the planned records, in start order; the result is allocated.
 */
extern char *scheduler_records_timeline_text(const scheduler_records *records, time_t now, double hours);

/** Append the row of a record to the log file and flush it; NULL appends nothing. A new or empty file gets the header line "# " SCHEDULER_RECORD_HEADER first, and a last line without a line feed, left by a crash, is ended first, so the new row starts on its own line.
 */
extern bool scheduler_log_append(const char *path, const scheduler_record *record);

/** The first time after now at which a finished record leaves the timeline window of hours, 0 when none will (hours not positive or no record inside the window); until then scheduler_records_timeline_text() at any time gives the same text as at now while the store does not change.
 */
extern time_t scheduler_records_timeline_expiry(const scheduler_records *records, time_t now, double hours);

/** Replace the finished records by the rows of the log file in the history window starting with the night first, see scheduler_record_in_window(), read from the end of the file; a last line without a line feed and lines that are not valid rows are ignored. Returns the count read, 0 when the file is missing or empty.
 */
extern int scheduler_log_read_window(const char *path, const char *first, double longitude, scheduler_records *records);

/** The highest task ID and event number in the log file, 0 when there is none.
 */
extern void scheduler_log_max_ids(const char *path, int *task_id, int *event_id);

/** Rename the log file to "<path>.<YYYYMMDDTHHMMSSZ>" of time, with "-<n>" appended when that name is taken; renamed gets the new name. True also when there is no file to rename (renamed is then empty).
 */
extern bool scheduler_log_rename(const char *path, time_t time, char *renamed, size_t size);

/** Parse the items of AGENT_SCHEDULER_HISTORY_QUERY; false with the error for an invalid bound or task ID.
 */
extern bool scheduler_query_parse(const char *from, const char *to, const char *task, scheduler_query *query, char *error, size_t size);

/** The rows of the log file that match the query, oldest first, at most max_lines; when more match, the oldest are left out and truncated is set. Count gets the number of rows returned; the result is allocated.
 */
extern char *scheduler_log_query(const char *path, const scheduler_query *query, int max_lines, int *count, bool *truncated);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_records_h */
