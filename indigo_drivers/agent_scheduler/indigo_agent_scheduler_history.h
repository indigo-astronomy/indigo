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
 \file indigo_agent_scheduler_history.h
 */

#ifndef agent_scheduler_history_h
#define agent_scheduler_history_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_header.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_HISTORY								200
// the fields of a saved history entry: task, run, start, end, result, mark, reason, repeat and priority
#define HISTORY_FIELDS						9
#define MAX_URGENT_COUNT					1000000

typedef enum {
	RESULT_SUCCEEDED = 0,
	RESULT_FAILED,
	RESULT_PREEMPTED,
	RESULT_ABORTED,
	RESULT_UNSAFE
} run_result;

typedef struct {
	char task[SCHEDULER_TASK_NAME_SIZE];
	int run;
	time_t start, end;
	run_result result;
	char mark;
	char reason[INDIGO_VALUE_SIZE];
	// the repeat count of the task (0 for a hook and a restored entry without it) and the priority column of the plan
	int repeat;
	char priority[48];
} history_entry;

/** The run history, newest entry first, and the counters of the finished one-off urgent tasks, which leave the task list; saved and cleared with the history.
 */
typedef struct {
	history_entry entries[MAX_HISTORY];
	int count;
	int urgent_done;
	int urgent_failed;
} scheduler_history;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The names of the run results, used in messages and in the saved history.
 */
extern const char *run_result_names[];

/** Light label of the task list, the night plan and the history: columns joined by " | ", an empty or NULL column is "-", the last column is the only one cut, the label is cut to size - 1 bytes without splitting a UTF-8 sequence.
 */
extern void join_label(char *label, size_t size, int count, const char **columns);

/** "YYYY-MM-DD HH:MM-HH:MM" in UTC, dated by the start.
 */
extern void time_range(time_t start_time, time_t end_time, char *text, size_t size);

/** The light of a history entry in the timeline.
 */
extern indigo_property_state history_light(run_result result);

/** The label of a history entry: when, name, run, priority, result and reason.
 */
extern void history_label(const history_entry *entry, char *label, size_t size);

/** Remove all entries and clear the urgent counters.
 */
extern void scheduler_history_clear(scheduler_history *history);

/** Insert an entry as the newest one; the oldest entry is dropped at MAX_HISTORY. Tabs and line breaks in the reason and the priority become spaces, a negative repeat count becomes 0.
 */
extern void scheduler_history_insert(scheduler_history *history, const char *task, int run, int repeat, const char *priority, time_t start, time_t end, run_result result, char mark, const char *reason);

/** The value of AGENT_SCHEDULER_HISTORY: one label per entry, oldest first, separated by line breaks; the result is allocated.
 */
extern char *scheduler_history_lines(const scheduler_history *history);

/** The labels and lights of the timeline entries whose run ended inside the window of hours before now, oldest first; a negative window takes every entry, 0 none. Returns the count, at most MAX_HISTORY.
 */
extern int scheduler_history_timeline(const scheduler_history *history, time_t now, double window, char (*labels)[INDIGO_VALUE_SIZE], indigo_property_state *states);

/** The saved form, the value of RESTORE_HISTORY.ENTRIES: the "#urgent" line when a counter is not 0, the "#safety" line when last_unsafe is not 0, and one tab-separated line per entry, oldest first; the result is allocated.
 */
extern char *scheduler_history_text(const scheduler_history *history, time_t last_unsafe, bool unsafe);

/** Replace the history by a saved form, including the entries of older versions with 5 to 8 fields. A "#safety" line sets saved_unsafe and last_unsafe, which an unsafe save sets to now; without it both stay unchanged.
 */
extern void scheduler_history_restore(scheduler_history *history, const char *text, time_t now, bool *saved_unsafe, time_t *last_unsafe);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_history_h */
