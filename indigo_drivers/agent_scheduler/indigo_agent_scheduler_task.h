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

/** INDIGO Scheduler agent task record, its predicates, its state transitions and its saved status
 \file indigo_agent_scheduler_task.h
 */

#ifndef agent_scheduler_task_h
#define agent_scheduler_task_h

#include <stdbool.h>
#include <stddef.h>
#include <limits.h>
#include <time.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_sky.h"
#include "indigo_agent_scheduler_conditions.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_DURATION							86400
// the highest task ID; the next free ID SCHEDULER_MAX_TASK_ID + 1 means that the IDs are used up
#define SCHEDULER_MAX_TASK_ID			(INT_MAX - 1)

typedef enum {
	TASK_QUEUED = 0,
	TASK_WAITING,
	TASK_RUNNING,
	TASK_RETRY,
	TASK_REPEAT,
	TASK_DONE,
	TASK_FAILED,
	TASK_EXPIRED,
	TASK_ABORTED
} task_state;

#define TASK_STATE_COUNT					9

// why the running task or hook is stopped
typedef enum {
	STOP_PREEMPT = 0,
	STOP_ABORT,
	STOP_DELETE,
	STOP_FAILURE,
	STOP_UNSAFE,
	STOP_ABORT_TASK
} stop_reason;

// the triggers of the task state transitions, see SCHEDULER.md "Task state transitions"
typedef enum {
	TASK_EVENT_CREATE = 0,
	TASK_EVENT_RESTORE,
	TASK_EVENT_SELECT,
	TASK_EVENT_EDIT,
	TASK_EVENT_START,
	TASK_EVENT_SUCCESS,
	TASK_EVENT_FAILURE,
	TASK_EVENT_PREEMPT,
	TASK_EVENT_ABORT,
	TASK_EVENT_UNSAFE,
	TASK_EVENT_DELETE,
	TASK_EVENT_DELAY_PASSED,
	TASK_EVENT_EXPIRE,
	TASK_EVENT_RESET,
	TASK_EVENT_CONDITIONS,
	TASK_EVENT_REFUSED,
	TASK_EVENT_ABORT_TASK,
	TASK_EVENT_MISSED
} scheduler_task_event;

// the message the agent sends for a transition; the texts stay with the agent
typedef enum {
	TASK_MESSAGE_NONE = 0,
	TASK_MESSAGE_COMPLETED,
	TASK_MESSAGE_COMPLETED_RUN,
	TASK_MESSAGE_FAILED_RETRIED,
	TASK_MESSAGE_FAILED,
	TASK_MESSAGE_PREEMPTED_FAILED,
	TASK_MESSAGE_PREEMPTED_RETRIED,
	TASK_MESSAGE_ABORTED,
	TASK_MESSAGE_ABORTED_DELETED,
	TASK_MESSAGE_UNSAFE_FAILED,
	TASK_MESSAGE_UNSAFE_RETRIED,
	TASK_MESSAGE_EXPIRED,
	TASK_MESSAGE_CONDITIONS_FAILED,
	TASK_MESSAGE_CONDITIONS_RETRIED,
	TASK_MESSAGE_ABORTED_TASK,
	TASK_MESSAGE_MISSED_CONTINUED,
	TASK_MESSAGE_MISSED_COMPLETED,
	TASK_MESSAGE_MISSED_RESTARTED,
	TASK_MESSAGE_MISSED_FAILED
} scheduler_task_message;

// whether the task leaves the task list after a transition and how a one-off urgent task is counted
typedef enum {
	TASK_KEEP = 0,
	TASK_REMOVE,
	TASK_REMOVE_DONE,
	TASK_REMOVE_FAILED
} scheduler_task_removal;

/** The sky data of a task, about 25 KB: the target grid and the table of failing points. It is allocated only while the task needs it, see SCHEDULER.md "Task limit".
 */
typedef struct {
	scheduler_target_grid target;
	scheduler_task_points points;
	// the runnable nights of indigo_scheduler_lookahead_count() at the last rebuild, -1 when not known
	int good_nights;
	// the lookahead points of a task with a cadence, for its whole-series check, about 12 KB; NULL for a task without one
	scheduler_lookahead_points *lookahead;
} scheduler_task_sky;

typedef struct {
	bool used;
	bool stored;
	// the task ID, given when the task is added and never reused, and the number the next run of the task gets, see SCHEDULER.md "Task and run IDs"
	int id;
	int next_run;
	char *text;
	scheduler_header header;
	char *pending_text;
	scheduler_header pending_header;
	task_state state;
	int runs;
	int retries_used;
	time_t delay_until;
	// the cadence window of the next run of a series, @repeat ... tolerance: its earliest and its latest start, both 0 while no window is pending; the windows missed with missed continue, which count toward @repeat as the runs made
	time_t cadence_from, cadence_until;
	int cadence_missed;
	unsigned long urgent_order;
	int measured;
	bool estimate_needed;
	bool estimated;
	int estimate;
	bool script_error;
	// why the target can never stand within the altitude limits, empty when it can
	char unreachable[INDIGO_VALUE_SIZE];
	// the elements of @orbit are more than SCHEDULER_ORBIT_STALE_DAYS from the planning time, told only when it changes
	bool orbit_stale;
	// set by the latest plan for a task that could run but has no run in it, with the reason
	bool unplanned;
	char unplanned_reason[INDIGO_VALUE_SIZE];
	// why the task was WAITING at the last selection, shown in the task list only while it is WAITING
	char waiting_reason[128];
	// the verdict of the measured sky conditions over the passes, not saved; a new task has passed them since before the first observation
	scheduler_conditions_track conditions;
	// the project of @project in the project table, see scheduler_projects_resolve(): the slot + 1, 0 for none or unknown, valid while account_generation equals the generation of the table; account_generation 0 means not looked up, after a create or an edit
	int account;
	unsigned account_generation;
	// the sky data, NULL while the task does not need it
	scheduler_task_sky *sky;
	indigo_property *property;
} scheduler_task;

/** The result of a transition: the new state, the message that applies and whether the task leaves the list; requeued is set when a delay passed and the task got a new urgent order.
 */
typedef struct {
	task_state state;
	scheduler_task_message message;
	scheduler_task_removal removal;
	bool requeued;
	// a missed cadence window: the number of the run in the series (runs and missed windows before it + 1), the successful runs before it and its earliest and latest start
	int missed_run, missed_done;
	time_t missed_from, missed_until;
} scheduler_task_outcome;

/** A row of the task state transition table: the event, the states it applies to as a mask of 1 << state (0 for a new record), the new state, the message and the removal of a stored and of a one-off (urgent) task.
 */
typedef struct {
	scheduler_task_event event;
	unsigned from;
	task_state to;
	scheduler_task_message message;
	scheduler_task_removal stored_removal;
	scheduler_task_removal one_off_removal;
} scheduler_task_transition;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The names of the task states, the STATE column of the task list and the state of the saved status.
 */
extern const char *task_state_names[];

extern bool is_urgent(scheduler_task *task);
extern bool is_selectable_state(task_state state);
extern bool is_terminal_state(task_state state);
extern bool is_enabled(scheduler_task *task);
extern bool is_unreachable(scheduler_task *task);
extern bool is_unplanned(scheduler_task *task);

/** The target grid and the table of failing points of a task; without sky data an invalid grid and table, which the sky checks treat as not known.
 */
extern const scheduler_target_grid *task_target(const scheduler_task *task);
extern const scheduler_task_points *task_points(const scheduler_task *task);
extern int task_good_nights(const scheduler_task *task);

/** The lookahead points of a task with a cadence, NULL without them.
 */
extern const scheduler_lookahead_points *task_lookahead_points(const scheduler_task *task);

/** Release the sky data of a task, the pointer is set to NULL.
 */
extern void task_sky_release(scheduler_task *task);

/** The runs of the series left to make: @repeat less the successful runs and the cadence windows missed with missed continue.
 */
extern int task_runs_left(const scheduler_task *task);

/** The cadence window as a text: "HH:MM-HH:MM UTC", or with the dates "YYYY-MM-DD HH:MM-YYYY-MM-DD HH:MM UTC" for a window of a day or more.
 */
extern void scheduler_cadence_window_text(time_t from, time_t until, char *text, size_t size);

/** Effective duration in seconds, clamped to 60 .. MAX_DURATION; source is set to "set", "measured", "estimated" or "default" when not NULL.
 */
extern int task_duration(scheduler_task *task, const char **source);

/** The task state transition table; every transition the functions below make is listed, checked by assert().
 */
extern const scheduler_task_transition scheduler_task_transitions[];
extern const int scheduler_task_transition_count;

/** Whether the table lists the transition; one without a change of state, message and removal is always listed.
 */
extern bool scheduler_task_transition_listed(scheduler_task_event event, task_state from, task_state to, scheduler_task_message message, scheduler_task_removal removal, bool stored);

/** A new task, QUEUED with the urgent order given, waiting for its estimate and with 1 as its next run number; the record is expected cleared and the agent gives the task ID. The text is a copy of the client's value and is never altered by the agent.
 */
extern void scheduler_task_create(scheduler_task *task, const char *text, const scheduler_header *header, bool stored, unsigned long urgent_order);

/** A new text from the client: the text is replaced by a copy of the client's value, the measured and estimated durations, the script error, the unreachability and the waiting reason are cleared and WAITING and ABORTED become QUEUED; with keep_aborted, for an edit made while the task ran and applied after its ABORT_TASK, ABORTED stays ABORTED.
 */
extern scheduler_task_outcome scheduler_task_edit(scheduler_task *task, const char *text, const scheduler_header *header, bool keep_aborted);

/** A selection: a task whose constraints fail becomes WAITING with the reason (" before the end of the run" appended when later is set), one whose constraints hold becomes QUEUED.
 */
extern scheduler_task_outcome scheduler_task_select(scheduler_task *task, bool eligible, const char *reason, bool later);

/** A start as an ordinary task: RUNNING.
 */
extern scheduler_task_outcome scheduler_task_start(scheduler_task *task);

/** A start the wrapper refused because another sequence was running: no run took place, the task is QUEUED again without a retry used and is selected at a later decision.
 */
extern scheduler_task_outcome scheduler_task_refuse(scheduler_task *task);

/** The end of a run: a success counts the run and measures it from run_start, which the caller shifts by the paused seconds of the run, then DONE or REPEAT after @repeat every, with the cadence window of the next run from the end of this one for @repeat ... tolerance; a failure uses a retry and becomes RETRY after @retry after, or FAILED without retries left. A one-off urgent task leaves the list and is counted.
 */
extern scheduler_task_outcome scheduler_task_finish_run(scheduler_task *task, bool success, time_t run_start, time_t now);

/** The end of a stopped run: PREEMPT is RETRY after @retry after without a retry used, or FAILED with @preempted fail; ABORT is RETRY without a delay; ABORT_TASK is ABORTED, kept also as a one-off urgent task; UNSAFE is as PREEMPT without a delay, a one-off urgent task retried stays in the list; DELETE removes the task; FAILURE follows the retry rules of a failed run.
 */
extern scheduler_task_outcome scheduler_task_finish_stop(scheduler_task *task, stop_reason reason, time_t now);

/** The end of a run stopped by its own @conditions abort, as a preemption: RETRY after @retry after without a retry used, or FAILED with @preempted fail; a one-off urgent task retried stays in the list, one that fails leaves it and is counted as failed.
 */
extern scheduler_task_outcome scheduler_task_finish_conditions(scheduler_task *task, time_t now);

/** The delay and the window at now: a task neither RUNNING nor finished whose cadence window has passed, or whose retry or repeat delay ends after its latest start, misses the window (MISSED, one window per call) by @repeat ... missed: continue counts the window and waits for the next one as if the run had started at the latest start (REPEAT, or DONE when it was the last run), restart starts the series again from run 1 (QUEUED, runs and missed windows cleared), fail fails the task; otherwise RETRY and REPEAT whose delay passed become QUEUED with the next urgent order from urgent_counter, a task neither RUNNING nor finished whose absolute window ended becomes EXPIRED, a one-off urgent task leaves the list and counts as failed.
 */
extern scheduler_task_outcome scheduler_task_tick(scheduler_task *task, time_t now, unsigned long *urgent_counter);

/** RESET: QUEUED with cleared counters, delay, cadence window and waiting reason; a script error is cleared and the task estimated again.
 */
extern scheduler_task_outcome scheduler_task_reset(scheduler_task *task);

/** The saved runtime status of a task, the STATUS item of a saved AGENT_SCHEDULER_ADD_TASK, with its task ID and next run number: RUNNING is saved as RETRY and WAITING as QUEUED; a pending cadence window and the missed windows are saved too (cadence_from, cadence_until, missed), only when there are any.
 */
extern void status_string(scheduler_task *task, char *status, size_t size);

/** Apply a saved status to a task restored from the configuration; unknown keys and values are ignored, RUNNING becomes RETRY, WAITING becomes QUEUED and the delay is cleared; for a task with a cadence (indigo_scheduler_header_cadence()) the saved missed windows are restored, also for a finished task, and, unless it is finished, the saved window, a REPEAT task waits again for the earliest start of its window. The task ID is not applied, the agent reads it with scheduler_status_id() before it creates the task; a next run number below 1 is ignored.
 */
extern void apply_status(scheduler_task *task, const char *status);

/** The task ID of a saved status, 0 when it names none or a value that is not a number from 1 to SCHEDULER_MAX_TASK_ID.
 */
extern int scheduler_status_id(const char *status);

/** The task ID of a reference "#<id>", 0 when the reference is not '#' followed by a decimal number from 1 to SCHEDULER_MAX_TASK_ID; a task name never starts with '#'.
 */
extern int scheduler_reference_id(const char *reference);

/** Whether a reference of a command or a hook, "#<id>" or a name compared without regard to case, names the task.
 */
extern bool scheduler_task_matches(const scheduler_task *task, const char *reference);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_task_h */
