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

// the columns of a row of the base layout, SCHEDULER_DATA_MODEL.md section 4; REASON is always the last one and takes the rest of the line
#define SCHEDULER_RECORD_COLUMNS			13
#define SCHEDULER_RECORD_HEADER				"NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | TARGET_TYPE | TARGET | REASON"
// the layout of the history and its log while the project time accounting is on: PROJECT and CHARGE before REASON
#define SCHEDULER_RECORD_ACCOUNTING_HEADER	"NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | TARGET_TYPE | TARGET | PROJECT | CHARGE | REASON"
// the fields a layout of scheduler_record_fields() locates, the columns of both layouts
#define SCHEDULER_RECORD_FIELDS				15
// a row is at most about 850 bytes: the reason of INDIGO_VALUE_SIZE - 1 bytes, the name, the priority, the target and its type, the project, the charge, the times and the separators
#define SCHEDULER_ROW_SIZE						1024
// "YYYY-MM-DDTHH:MM:SSZ" and "YYYY-MM-DD" with their terminating NUL
#define SCHEDULER_ISO_SIZE						21
#define SCHEDULER_DATE_SIZE						11
#define SCHEDULER_PRIORITY_SIZE				48
// the TARGET column, "HH:MM:SS +DD:MM:SS" with its terminating NUL and room for a longer text of a hand-edited log file
#define SCHEDULER_TARGET_SIZE					32
// AGENT_SCHEDULER_HISTORY_LENGTH: the default and the limits of the count of finished records the history shows; the log file keeps all
#define SCHEDULER_HISTORY_LENGTH			256
#define SCHEDULER_HISTORY_LENGTH_MIN	1
#define SCHEDULER_HISTORY_LENGTH_MAX	1024

typedef enum {
	RECORD_KIND_TASK = 0,
	RECORD_KIND_URGENT,
	RECORD_KIND_HOOK,
	RECORD_KIND_HOLD,
	RECORD_KIND_STOPPED,
	// the instantaneous events of the accounting, never active: a semester added, changed or deleted, an adjustment of the used time of a project, the end of a semester (no longer written, still read from older logs), the balance of a project at the end of a semester and a change of the hours of a project in a semester
	RECORD_KIND_SEMESTER,
	RECORD_KIND_ADJUST,
	RECORD_KIND_END,
	RECORD_KIND_BALANCE,
	RECORD_KIND_ALLOCATION
} scheduler_record_kind;

#define RECORD_KIND_COUNT							10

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
	RECORD_ENDED,
	// a cadence window of @repeat ... tolerance that passed without its run: START and END are the earliest and the latest start of the window
	RECORD_MISSED
} scheduler_record_state;

#define RECORD_STATE_COUNT						10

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
	// the type of the target of the task when the record was made, also after an edit or a delete of the task; none for hooks and events
	scheduler_target_type target_type;
	// the J2000 position of the run in the @target notation, see scheduler_target_text(): of @target, or of @orbit at the planned start of a planned run and as given to the run at its start otherwise; empty is "-" (hooks, events, tasks without a target)
	char target[SCHEDULER_TARGET_SIZE];
	// the project of a task run at its start, the stored spelling of a known project or the @project text, empty is "-" and each '|' shown as '/' in a row; the adjusted project of an adjust event
	char project[SCHEDULER_FITS_TEXT_SIZE];
	// the time charged to the project in seconds, set for a SUCCEEDED run that was charged and for an adjust event (signed); charged false is "-"
	bool charged;
	long long charge;
	char reason[INDIGO_VALUE_SIZE];
} scheduler_record;

/** The record store, the single source of the run views: the newest finished records, at most limit of them, oldest first, the running run, the active events, one per event kind, and the planned records of the last plan in start order.
 */
typedef struct {
	scheduler_record *finished;
	int count, capacity;
	// the most finished records kept, the oldest is dropped when another one is added; 0 keeps all
	int limit;
	bool running_valid;
	scheduler_record running;
	bool event_valid[RECORD_EVENT_KINDS];
	scheduler_record events[RECORD_EVENT_KINDS];
	scheduler_record *planned;
	int planned_count, planned_capacity;
	// changed with every change of the store, so the views are built again only when it changed
	unsigned generation;
} scheduler_records;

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

/** The local mean solar noon of the date "YYYY-MM-DD" at the longitude (degrees east, as above), the first second whose scheduler_night_date() is the date; false for any other text, *time unchanged.
 */
extern bool scheduler_date_noon(const char *text, double longitude, time_t *time);

/** The ID of a record: "#<task>.<number>" or "E<number>".
 */
extern void scheduler_record_id(const scheduler_record *record, char *text, size_t size);

/** The TARGET column of a J2000 position, RA in hours and Dec in degrees, in the @target notation rounded to whole seconds: "07:32:24 +28:19:30".
 */
extern void scheduler_target_text(double ra, double dec, char *text, size_t size);

/** Fill the text fields of a record: tabs and line breaks in the name, the priority and the reason become spaces and every field is cut to its size.
 */
extern void scheduler_record_set_text(scheduler_record *record, const char *name, const char *priority, const char *reason);

/** A project name for a column of a " | " separated row: each '|' becomes '/', so a @project with '|', which no known project has, keeps the columns; "-" for an empty name. The record keeps the name as it is, only its row shows the replacement.
 */
extern void scheduler_project_column(const char *project, char *text, size_t size);

/** Time in seconds as "<h>h<MM>", the hours unbounded and the minutes rounded half away from zero, "-1h00" for an overrun; with sign a positive time gets "+", as an adjustment.
 */
extern void scheduler_hours_text(long long seconds, bool sign, char *text, size_t size);

/** The row of a record in the base layout, SCHEDULER_DATA_MODEL.md section 4, without a line feed.
 */
extern void scheduler_record_row(const scheduler_record *record, char *row, size_t size);

/** The row of a record in the layout of the history: the accounting layout with PROJECT and CHARGE while the accounting is on, the base layout otherwise.
 */
extern void scheduler_record_row_mode(const scheduler_record *record, bool accounting, char *row, size_t size);

/** The column of each field of the base layout in a header ("NIGHT | START | ..."), SCHEDULER_RECORD_COLUMNS of them, -1 for a field the header does not name, and the count of columns of the header; false when the header lacks NIGHT, START, END, ID or STATE, or ends with another column than REASON.
 */
extern bool scheduler_record_layout(const char *header, int *columns, int *count);

/** As scheduler_record_layout(), with SCHEDULER_RECORD_FIELDS columns, PROJECT and CHARGE after the base fields.
 */
extern bool scheduler_record_fields(const char *header, int *columns, int *count);

/** Parse a row of a header with the layout of scheduler_record_layout() (NULL for the base header); false for a row that is not valid. The reason takes the rest of the row, so it may contain " | ". A column the header does not name is "-", so a row of an older header without TARGET has no target, and one without TARGET_TYPE no type even when it has a TARGET; it has no project and no charge.
 */
extern bool scheduler_record_parse(const char *row, const int *columns, int count, scheduler_record *record);

/** As scheduler_record_parse(), with the layout of scheduler_record_fields(), so PROJECT and CHARGE are read too.
 */
extern bool scheduler_record_parse_fields(const char *row, const int *columns, int count, scheduler_record *record);

/** Append a finished record to the store, oldest first; with a limit the oldest record is dropped when the store holds limit records.
 */
extern void scheduler_records_add(scheduler_records *records, const scheduler_record *record);

/** Set the limit of the finished records (0 for none) and drop the oldest records beyond it; returns whether any was dropped.
 */
extern bool scheduler_records_limit(scheduler_records *records, int limit);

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

/** The latest finished record of the task, NULL when the history has none.
 */
extern const scheduler_record *scheduler_records_last(const scheduler_records *records, int task);

/** The first planned record of the task, NULL when the plan has none.
 */
extern const scheduler_record *scheduler_records_next(const scheduler_records *records, int task);

/** The ENTRIES of the history: the rows of the finished records, oldest first, separated by line feeds, none after the last; the result is allocated.
 */
extern char *scheduler_records_text(const scheduler_records *records);

/** As scheduler_records_text(), in the layout of the history of scheduler_record_row_mode().
 */
extern char *scheduler_records_text_mode(const scheduler_records *records, bool accounting);

/** The ENTRIES of the plan: the row of the running run, if any, then the rows of the planned records in start order; the result is allocated.
 */
extern char *scheduler_records_plan_text(const scheduler_records *records);

/** The ENTRIES of the timeline: the finished records that end within hours before now (all with a negative hours, none with 0), the active events, the running run and the planned records, in start order; the result is allocated.
 */
extern char *scheduler_records_timeline_text(const scheduler_records *records, time_t now, double hours);

/** Append the row of a record to the log file and flush it; NULL appends nothing. A new or empty file gets the header line "# " SCHEDULER_RECORD_HEADER first, and a last line without a line feed, left by a crash, is ended first, so the new row starts on its own line. A file whose last header line is not the current one, written by an earlier version, gets the current header line before the row, so its older rows keep their columns.
 */
extern bool scheduler_log_append(const char *path, const scheduler_record *record);

/** As scheduler_log_append(), with the header of the mode, SCHEDULER_RECORD_ACCOUNTING_HEADER while the accounting is on: a file whose last header line is the other one gets the header of the mode before the row.
 */
extern bool scheduler_log_append_mode(const char *path, const scheduler_record *record, bool accounting);

/** The first time after now at which a finished record leaves the timeline window of hours, 0 when none will (hours not positive or no record inside the window); until then scheduler_records_timeline_text() at any time gives the same text as at now while the store does not change.
 */
extern time_t scheduler_records_timeline_expiry(const scheduler_records *records, time_t now, double hours);

/** Replace the finished records by the newest rows of the log file, at most the limit of the store (all with no limit), read from the end of the file, oldest first; a last line without a line feed and lines that are not valid rows are ignored. A row has the columns of the nearest header line above it. Returns the count read, 0 when the file is missing or empty.
 */
extern int scheduler_log_read_newest(const char *path, scheduler_records *records);

/** The highest task ID and event number in the log file, 0 when there is none.
 */
extern void scheduler_log_max_ids(const char *path, int *task_id, int *event_id);

/** Empty the log file: it is created again, or created, with only the header line "# " SCHEDULER_RECORD_HEADER; false when it could not be written.
 */
extern bool scheduler_log_clear(const char *path);

/** As scheduler_log_clear(), with the header line of the mode.
 */
extern bool scheduler_log_clear_mode(const char *path, bool accounting);

/** Start the log file again with only the header line of the mode and keep the old one: it is renamed to "<path>.<YYYYMMDD-HHMMSS>", the time now in UTC, with "-1", "-2", ... added when the name is taken. The path of the renamed file goes to archive, which is empty when the log had nothing but header lines and was not kept. False when the log could not be renamed or started again; the old log is then in its place.
 */
extern bool scheduler_log_archive(const char *path, bool accounting, time_t now, char *archive, size_t size);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_records_h */
