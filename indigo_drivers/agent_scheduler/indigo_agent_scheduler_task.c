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
 \file indigo_agent_scheduler_task.c
 */

#include <assert.h>
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32) || defined(_MSC_VER)
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

#include <indigo/indigo_timer.h>

#include "indigo_agent_scheduler_task.h"

const char *task_state_names[] = { "QUEUED", "WAITING", "RUNNING", "RETRY", "REPEAT", "DONE", "FAILED", "EXPIRED", "ABORTED" };

// -------------------------------------------------------------------------------- Predicates

bool is_urgent(scheduler_task *task) {
	return task->header.priority_class == SCHEDULER_PRIORITY_URGENT;
}

bool is_selectable_state(task_state state) {
	return state == TASK_QUEUED || state == TASK_WAITING;
}

// ABORTED is no outcome of the task, but as the finished states it is never selected, planned or expired until a reset or an edit
bool is_terminal_state(task_state state) {
	return state == TASK_DONE || state == TASK_FAILED || state == TASK_EXPIRED || state == TASK_ABORTED;
}

bool is_enabled(scheduler_task *task) {
	return task->header.enabled;
}

// a task that can never run within the altitude limits; a running or finished task keeps its state
bool is_unreachable(scheduler_task *task) {
	return *task->unreachable && task->state != TASK_RUNNING && !is_terminal_state(task->state);
}

// a task without a run in the latest plan that could run otherwise; a running or finished task keeps its state
bool is_unplanned(scheduler_task *task) {
	return task->unplanned && is_enabled(task) && !task->script_error && !is_unreachable(task) && task->state != TASK_RUNNING && !is_terminal_state(task->state);
}

// the sky data of a task without it, all zero: the grid and the table are not valid
static const scheduler_task_sky no_sky;

const scheduler_target_grid *task_target(const scheduler_task *task) {
	return task->sky != NULL ? &task->sky->target : &no_sky.target;
}

const scheduler_task_points *task_points(const scheduler_task *task) {
	return task->sky != NULL ? &task->sky->points : &no_sky.points;
}

const scheduler_lookahead_points *task_lookahead_points(const scheduler_task *task) {
	return task->sky != NULL ? task->sky->lookahead : NULL;
}

void task_sky_release(scheduler_task *task) {
	if (task->sky != NULL) {
		free(task->sky->lookahead);
		free(task->sky);
		task->sky = NULL;
	}
}

// the runnable nights of a task with sky data, -1 without
int task_good_nights(const scheduler_task *task) {
	return task->sky != NULL ? task->sky->good_nights : -1;
}

int task_runs_left(const scheduler_task *task) {
	return task->header.repeat - task->runs - task->cadence_missed;
}

void scheduler_cadence_window_text(time_t from, time_t until, char *text, size_t size) {
	struct tm a, b;
	indigo_gmtime(&from, &a);
	indigo_gmtime(&until, &b);
	if (until - from < 86400) {
		snprintf(text, size, "%02d:%02d-%02d:%02d UTC", a.tm_hour, a.tm_min, b.tm_hour, b.tm_min);
	} else {
		snprintf(text, size, "%04d-%02d-%02d %02d:%02d-%04d-%02d-%02d %02d:%02d UTC", a.tm_year + 1900, a.tm_mon + 1, a.tm_mday, a.tm_hour, a.tm_min, b.tm_year + 1900, b.tm_mon + 1, b.tm_mday, b.tm_hour, b.tm_min);
	}
}

// effective duration in seconds: @duration, the measured duration, the estimate, or the default
int task_duration(scheduler_task *task, const char **source) {
	int duration;
	const char *from;
	if (task->header.has_duration) {
		duration = task->header.duration * 60;
		from = "set";
	} else if (task->measured > 0) {
		duration = task->measured;
		from = "measured";
	} else if (task->estimated) {
		duration = task->estimate;
		from = "estimated";
	} else {
		duration = SCHEDULER_DEFAULT_DURATION * 60;
		from = "default";
	}
	if (source) {
		*source = from;
	}
	if (duration < 60) {
		duration = 60;
	} else if (duration > MAX_DURATION) {
		duration = MAX_DURATION;
	}
	return duration;
}

// -------------------------------------------------------------------------------- Transitions

#define STATE_BIT(state)					(1u << (state))
#define ANY_STATE									(STATE_BIT(TASK_STATE_COUNT) - 1)

// the task state transitions, SCHEDULER.md "Task state transitions"; hooks run outside this machine
const scheduler_task_transition scheduler_task_transitions[] = {
	// upload, urgent submission, restore without STATUS
	{ TASK_EVENT_CREATE, 0, TASK_QUEUED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	// restore with STATUS: RUNNING is restored as RETRY, WAITING as QUEUED
	{ TASK_EVENT_RESTORE, ANY_STATE, TASK_QUEUED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_RESTORE, ANY_STATE, TASK_RETRY, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_RESTORE, ANY_STATE, TASK_REPEAT, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_RESTORE, ANY_STATE, TASK_DONE, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_RESTORE, ANY_STATE, TASK_FAILED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_RESTORE, ANY_STATE, TASK_EXPIRED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_RESTORE, ANY_STATE, TASK_ABORTED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	// constraints fail or hold at a selection, or at the refresh of each plan check
	{ TASK_EVENT_SELECT, STATE_BIT(TASK_QUEUED), TASK_WAITING, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_SELECT, STATE_BIT(TASK_WAITING), TASK_QUEUED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	// edit of the text, which also returns an aborted task to the selection
	{ TASK_EVENT_EDIT, STATE_BIT(TASK_WAITING) | STATE_BIT(TASK_ABORTED), TASK_QUEUED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	// started as an ordinary task
	{ TASK_EVENT_START, STATE_BIT(TASK_QUEUED) | STATE_BIT(TASK_WAITING), TASK_RUNNING, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	// the wrapper refused the start, another sequence was running
	{ TASK_EVENT_REFUSED, STATE_BIT(TASK_RUNNING), TASK_QUEUED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	// success, no runs left or runs left
	{ TASK_EVENT_SUCCESS, STATE_BIT(TASK_RUNNING), TASK_DONE, TASK_MESSAGE_COMPLETED, TASK_KEEP, TASK_REMOVE_DONE },
	{ TASK_EVENT_SUCCESS, STATE_BIT(TASK_RUNNING), TASK_REPEAT, TASK_MESSAGE_COMPLETED_RUN, TASK_KEEP, TASK_REMOVE_DONE },
	// failure, also after the start through STOP_FAILURE, with or without retries left
	{ TASK_EVENT_FAILURE, STATE_BIT(TASK_RUNNING), TASK_RETRY, TASK_MESSAGE_FAILED_RETRIED, TASK_KEEP, TASK_REMOVE_FAILED },
	{ TASK_EVENT_FAILURE, STATE_BIT(TASK_RUNNING), TASK_FAILED, TASK_MESSAGE_FAILED, TASK_KEEP, TASK_REMOVE_FAILED },
	// urgent preemption, @preempted retry or fail
	{ TASK_EVENT_PREEMPT, STATE_BIT(TASK_RUNNING), TASK_RETRY, TASK_MESSAGE_PREEMPTED_RETRIED, TASK_KEEP, TASK_REMOVE },
	{ TASK_EVENT_PREEMPT, STATE_BIT(TASK_RUNNING), TASK_FAILED, TASK_MESSAGE_PREEMPTED_FAILED, TASK_KEEP, TASK_REMOVE },
	// ABORT
	{ TASK_EVENT_ABORT, STATE_BIT(TASK_RUNNING), TASK_RETRY, TASK_MESSAGE_ABORTED, TASK_KEEP, TASK_REMOVE },
	// ABORT_TASK, also of a run the wrapper refused; a one-off urgent task stays in the list
	{ TASK_EVENT_ABORT_TASK, STATE_BIT(TASK_RUNNING), TASK_ABORTED, TASK_MESSAGE_ABORTED_TASK, TASK_KEEP, TASK_KEEP },
	// unsafe hold, @preempted retry or fail; a one-off urgent task retried stays and runs after the hold
	{ TASK_EVENT_UNSAFE, STATE_BIT(TASK_RUNNING), TASK_RETRY, TASK_MESSAGE_UNSAFE_RETRIED, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_UNSAFE, STATE_BIT(TASK_RUNNING), TASK_FAILED, TASK_MESSAGE_UNSAFE_FAILED, TASK_KEEP, TASK_REMOVE_FAILED },
	// DELETE of the running task
	{ TASK_EVENT_DELETE, STATE_BIT(TASK_RUNNING), TASK_RUNNING, TASK_MESSAGE_ABORTED_DELETED, TASK_REMOVE, TASK_REMOVE },
	// the delay passed, a new urgent order
	{ TASK_EVENT_DELAY_PASSED, STATE_BIT(TASK_RETRY) | STATE_BIT(TASK_REPEAT), TASK_QUEUED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	// the absolute window ended
	{ TASK_EVENT_EXPIRE, STATE_BIT(TASK_QUEUED) | STATE_BIT(TASK_WAITING) | STATE_BIT(TASK_RETRY) | STATE_BIT(TASK_REPEAT), TASK_EXPIRED, TASK_MESSAGE_EXPIRED, TASK_KEEP, TASK_REMOVE_FAILED },
	// RESET and RESET_ALL, counters cleared
	{ TASK_EVENT_RESET, ANY_STATE & ~STATE_BIT(TASK_RUNNING), TASK_QUEUED, TASK_MESSAGE_NONE, TASK_KEEP, TASK_KEEP },
	// a missed cadence window of @repeat ... tolerance: missed continue with runs left or for the last run, restart, fail; a one-off urgent task never has a window, it leaves the list after its first run
	{ TASK_EVENT_MISSED, STATE_BIT(TASK_QUEUED) | STATE_BIT(TASK_WAITING) | STATE_BIT(TASK_RETRY) | STATE_BIT(TASK_REPEAT), TASK_REPEAT, TASK_MESSAGE_MISSED_CONTINUED, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_MISSED, STATE_BIT(TASK_QUEUED) | STATE_BIT(TASK_WAITING) | STATE_BIT(TASK_RETRY) | STATE_BIT(TASK_REPEAT), TASK_DONE, TASK_MESSAGE_MISSED_COMPLETED, TASK_KEEP, TASK_REMOVE_DONE },
	{ TASK_EVENT_MISSED, STATE_BIT(TASK_QUEUED) | STATE_BIT(TASK_WAITING) | STATE_BIT(TASK_RETRY) | STATE_BIT(TASK_REPEAT), TASK_QUEUED, TASK_MESSAGE_MISSED_RESTARTED, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_MISSED, STATE_BIT(TASK_QUEUED) | STATE_BIT(TASK_WAITING) | STATE_BIT(TASK_RETRY) | STATE_BIT(TASK_REPEAT), TASK_FAILED, TASK_MESSAGE_MISSED_FAILED, TASK_KEEP, TASK_REMOVE_FAILED },
	// @conditions abort, @preempted retry or fail; a one-off urgent task retried stays and runs again
	{ TASK_EVENT_CONDITIONS, STATE_BIT(TASK_RUNNING), TASK_RETRY, TASK_MESSAGE_CONDITIONS_RETRIED, TASK_KEEP, TASK_KEEP },
	{ TASK_EVENT_CONDITIONS, STATE_BIT(TASK_RUNNING), TASK_FAILED, TASK_MESSAGE_CONDITIONS_FAILED, TASK_KEEP, TASK_REMOVE_FAILED },
};

const int scheduler_task_transition_count = (int)(sizeof(scheduler_task_transitions) / sizeof(scheduler_task_transitions[0]));

bool scheduler_task_transition_listed(scheduler_task_event event, task_state from, task_state to, scheduler_task_message message, scheduler_task_removal removal, bool stored) {
	if (from == to && message == TASK_MESSAGE_NONE && removal == TASK_KEEP) {
		return true;
	}
	for (int i = 0; i < scheduler_task_transition_count; i++) {
		const scheduler_task_transition *transition = scheduler_task_transitions + i;
		if (transition->event == event && (transition->from & STATE_BIT(from)) && transition->to == to && transition->message == message && (stored ? transition->stored_removal : transition->one_off_removal) == removal) {
			return true;
		}
	}
	return false;
}

// the debug check that the transition made is listed; it has no side effect
static scheduler_task_outcome outcome_of(scheduler_task *task, scheduler_task_event event, task_state from, scheduler_task_message message, scheduler_task_removal removal) {
	scheduler_task_outcome outcome = { task->state, message, removal, false, 0, 0, 0, 0 };
	assert(scheduler_task_transition_listed(event, from, task->state, message, removal, task->stored));
	(void)event;
	(void)from;
	return outcome;
}

// the task text is assigned only here and in scheduler_task_edit(), always as a copy of the client's value; the agent never alters it
void scheduler_task_create(scheduler_task *task, const char *text, const scheduler_header *header, bool stored, unsigned long urgent_order) {
	task->used = true;
	task->stored = stored;
	task->text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
	task->header = *header;
	task->state = TASK_QUEUED;
	task->urgent_order = urgent_order;
	task->estimate_needed = true;
	task->next_run = 1;
}

scheduler_task_outcome scheduler_task_edit(scheduler_task *task, const char *text, const scheduler_header *header, bool keep_aborted) {
	task_state from = task->state;
	free(task->text);
	task->text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
	task->header = *header;
	// @project may have changed, the project is looked up again
	task->account_generation = 0;
	// the measured and estimated durations belong to the old text
	task->measured = 0;
	task->estimated = false;
	task->estimate_needed = true;
	task->script_error = false;
	// an edited task that still cannot run, or whose orbital elements are still stale, is told again
	task->unreachable[0] = 0;
	task->orbit_stale = false;
	// a pending cadence window and the missed windows belong to a series, the new text without a cadence has none
	if (!indigo_scheduler_header_cadence(header)) {
		task->cadence_from = task->cadence_until = 0;
		task->cadence_missed = 0;
	}
	// the new text waits for its estimate as QUEUED, its constraints are checked at the next selection; an aborted task is selected again, unless the edit was made while it ran
	if (task->state == TASK_WAITING || (task->state == TASK_ABORTED && !keep_aborted)) {
		task->state = TASK_QUEUED;
	}
	task->waiting_reason[0] = 0;
	return outcome_of(task, TASK_EVENT_EDIT, from, TASK_MESSAGE_NONE, TASK_KEEP);
}

scheduler_task_outcome scheduler_task_select(scheduler_task *task, bool eligible, const char *reason, bool later) {
	task_state from = task->state;
	if (!eligible) {
		task->state = TASK_WAITING;
		snprintf(task->waiting_reason, sizeof(task->waiting_reason), "%s%s", reason, later ? " before the end of the run" : "");
	} else {
		task->state = TASK_QUEUED;
		task->waiting_reason[0] = 0;
	}
	return outcome_of(task, TASK_EVENT_SELECT, from, TASK_MESSAGE_NONE, TASK_KEEP);
}

scheduler_task_outcome scheduler_task_start(scheduler_task *task) {
	task_state from = task->state;
	task->state = TASK_RUNNING;
	return outcome_of(task, TASK_EVENT_START, from, TASK_MESSAGE_NONE, TASK_KEEP);
}

scheduler_task_outcome scheduler_task_refuse(scheduler_task *task) {
	task_state from = task->state;
	task->state = TASK_QUEUED;
	return outcome_of(task, TASK_EVENT_REFUSED, from, TASK_MESSAGE_NONE, TASK_KEEP);
}

scheduler_task_outcome scheduler_task_finish_run(scheduler_task *task, bool success, time_t run_start, time_t now) {
	task_state from = task->state;
	scheduler_task_message message;
	if (success) {
		task->runs++;
		// the real duration includes what the estimate cannot know: flips, focusing retries, downloads
		task->measured = (int)(now - run_start);
		if (task_runs_left(task) <= 0) {
			task->state = TASK_DONE;
			task->cadence_from = task->cadence_until = 0;
			message = TASK_MESSAGE_COMPLETED;
		} else {
			task->state = TASK_REPEAT;
			task->delay_until = now + task->header.repeat_every * 60;
			// the next run of a cadence starts within the tolerance after the pause
			if (indigo_scheduler_header_cadence(&task->header)) {
				task->cadence_from = task->delay_until;
				task->cadence_until = task->delay_until + (time_t)task->header.repeat_tolerance * 60;
			}
			message = TASK_MESSAGE_COMPLETED_RUN;
		}
	} else if (task->retries_used < task->header.retry) {
		task->retries_used++;
		task->state = TASK_RETRY;
		task->delay_until = now + task->header.retry_after * 60;
		message = TASK_MESSAGE_FAILED_RETRIED;
	} else {
		task->state = TASK_FAILED;
		message = TASK_MESSAGE_FAILED;
	}
	// a one-off urgent task that ends leaves the task list, its outcome is counted apart
	scheduler_task_removal removal = task->stored ? TASK_KEEP : success ? TASK_REMOVE_DONE : TASK_REMOVE_FAILED;
	return outcome_of(task, success ? TASK_EVENT_SUCCESS : TASK_EVENT_FAILURE, from, message, removal);
}

scheduler_task_outcome scheduler_task_finish_stop(scheduler_task *task, stop_reason reason, time_t now) {
	task_state from = task->state;
	scheduler_task_event event = TASK_EVENT_DELETE;
	scheduler_task_message message = TASK_MESSAGE_NONE;
	scheduler_task_removal removal = TASK_KEEP;
	switch (reason) {
		case STOP_FAILURE:
			// the sequence the failed body had started was aborted, the failure follows the retry rules
			return scheduler_task_finish_run(task, false, 0, now);
		case STOP_DELETE:
			event = TASK_EVENT_DELETE;
			message = TASK_MESSAGE_ABORTED_DELETED;
			removal = TASK_REMOVE;
			break;
		case STOP_PREEMPT:
			event = TASK_EVENT_PREEMPT;
			if (task->header.preempted_fail) {
				task->state = TASK_FAILED;
				message = TASK_MESSAGE_PREEMPTED_FAILED;
			} else {
				task->state = TASK_RETRY;
				task->delay_until = now + task->header.retry_after * 60;
				message = TASK_MESSAGE_PREEMPTED_RETRIED;
			}
			removal = task->stored ? TASK_KEEP : TASK_REMOVE;
			break;
		case STOP_ABORT:
			event = TASK_EVENT_ABORT;
			task->state = TASK_RETRY;
			task->delay_until = 0;
			message = TASK_MESSAGE_ABORTED;
			removal = task->stored ? TASK_KEEP : TASK_REMOVE;
			break;
		case STOP_ABORT_TASK:
			// the operator's decision, not a failure: no retry is used, the counters and the delay stay for a later edit, a reset clears them
			event = TASK_EVENT_ABORT_TASK;
			task->state = TASK_ABORTED;
			message = TASK_MESSAGE_ABORTED_TASK;
			break;
		case STOP_UNSAFE:
			// @preempted applies as after a preemption, but a retried task uses no retry and waits for no retry delay
			event = TASK_EVENT_UNSAFE;
			if (task->header.preempted_fail) {
				task->state = TASK_FAILED;
				message = TASK_MESSAGE_UNSAFE_FAILED;
				removal = task->stored ? TASK_KEEP : TASK_REMOVE_FAILED;
			} else {
				task->state = TASK_RETRY;
				task->delay_until = 0;
				message = TASK_MESSAGE_UNSAFE_RETRIED;
				// a one-off urgent task retried after the unsafe hold stays in the list and runs after it
				removal = TASK_KEEP;
			}
			break;
	}
	return outcome_of(task, event, from, message, removal);
}

scheduler_task_outcome scheduler_task_finish_conditions(scheduler_task *task, time_t now) {
	task_state from = task->state;
	scheduler_task_message message;
	scheduler_task_removal removal = TASK_KEEP;
	// @preempted applies as after a preemption, but a one-off urgent task retried stays in the list
	if (task->header.preempted_fail) {
		task->state = TASK_FAILED;
		message = TASK_MESSAGE_CONDITIONS_FAILED;
		removal = task->stored ? TASK_KEEP : TASK_REMOVE_FAILED;
	} else {
		task->state = TASK_RETRY;
		task->delay_until = now + task->header.retry_after * 60;
		message = TASK_MESSAGE_CONDITIONS_RETRIED;
	}
	return outcome_of(task, TASK_EVENT_CONDITIONS, from, message, removal);
}

// a missed cadence window: the run of the window is not made, missed decides what follows
static scheduler_task_outcome task_missed(scheduler_task *task, time_t now, unsigned long *urgent_counter) {
	task_state from = task->state;
	scheduler_task_message message;
	scheduler_task_removal removal = TASK_KEEP;
	int run = task->runs + task->cadence_missed + 1, done = task->runs;
	time_t missed_from = task->cadence_from, missed_until = task->cadence_until;
	bool requeued = false;
	switch (task->header.repeat_missed) {
		case SCHEDULER_MISSED_RESTART:
			// the series starts again from run 1, whose start waits until the whole series fits; the runs made stay in the history
			task->runs = 0;
			task->cadence_missed = 0;
			task->cadence_from = task->cadence_until = 0;
			task->delay_until = 0;
			task->state = TASK_QUEUED;
			task->urgent_order = ++*urgent_counter;
			requeued = true;
			message = TASK_MESSAGE_MISSED_RESTARTED;
			break;
		case SCHEDULER_MISSED_FAIL:
			// the window is counted for the task list of the finished series
			task->cadence_missed++;
			task->cadence_from = task->cadence_until = 0;
			task->state = TASK_FAILED;
			message = TASK_MESSAGE_MISSED_FAILED;
			removal = task->stored ? TASK_KEEP : TASK_REMOVE_FAILED;
			break;
		default:
			// the window counts as a run of the series that started at the latest start and took its duration
			task->cadence_missed++;
			if (task_runs_left(task) <= 0) {
				task->cadence_from = task->cadence_until = 0;
				task->state = TASK_DONE;
				message = TASK_MESSAGE_MISSED_COMPLETED;
				removal = task->stored ? TASK_KEEP : TASK_REMOVE_DONE;
			} else {
				task->delay_until = missed_until + task_duration(task, NULL) + (time_t)task->header.repeat_every * 60;
				task->cadence_from = task->delay_until;
				task->cadence_until = task->delay_until + (time_t)task->header.repeat_tolerance * 60;
				task->state = TASK_REPEAT;
				message = TASK_MESSAGE_MISSED_CONTINUED;
			}
			break;
	}
	scheduler_task_outcome outcome = outcome_of(task, TASK_EVENT_MISSED, from, message, removal);
	outcome.requeued = requeued;
	outcome.missed_run = run;
	outcome.missed_done = done;
	outcome.missed_from = missed_from;
	outcome.missed_until = missed_until;
	(void)now;
	return outcome;
}

// the cadence window is missed once it has passed, or once the delay of the task ends after it
static bool window_missed(const scheduler_task *task, time_t now) {
	if (task->cadence_until == 0 || task->state == TASK_RUNNING || is_terminal_state(task->state)) {
		return false;
	}
	return now > task->cadence_until || ((task->state == TASK_RETRY || task->state == TASK_REPEAT) && task->delay_until > task->cadence_until);
}

scheduler_task_outcome scheduler_task_tick(scheduler_task *task, time_t now, unsigned long *urgent_counter) {
	bool requeued = false;
	scheduler_task_outcome outcome;
	if (window_missed(task, now)) {
		return task_missed(task, now, urgent_counter);
	}
	if ((task->state == TASK_RETRY || task->state == TASK_REPEAT) && now >= task->delay_until) {
		task_state from = task->state;
		task->state = TASK_QUEUED;
		task->urgent_order = ++*urgent_counter;
		outcome_of(task, TASK_EVENT_DELAY_PASSED, from, TASK_MESSAGE_NONE, TASK_KEEP);
		requeued = true;
	}
	if (task->state != TASK_RUNNING && !is_terminal_state(task->state) && indigo_scheduler_window_expired(&task->header, now)) {
		task_state from = task->state;
		task->state = TASK_EXPIRED;
		outcome = outcome_of(task, TASK_EVENT_EXPIRE, from, TASK_MESSAGE_EXPIRED, task->stored ? TASK_KEEP : TASK_REMOVE_FAILED);
	} else {
		outcome = (scheduler_task_outcome){ task->state, TASK_MESSAGE_NONE, TASK_KEEP, false, 0, 0, 0, 0 };
	}
	outcome.requeued = requeued;
	return outcome;
}

scheduler_task_outcome scheduler_task_reset(scheduler_task *task) {
	task_state from = task->state;
	task->state = TASK_QUEUED;
	task->waiting_reason[0] = 0;
	task->runs = 0;
	task->retries_used = 0;
	task->delay_until = 0;
	task->cadence_from = task->cadence_until = 0;
	task->cadence_missed = 0;
	if (task->script_error) {
		task->script_error = false;
		task->estimate_needed = true;
	}
	return outcome_of(task, TASK_EVENT_RESET, from, TASK_MESSAGE_NONE, TASK_KEEP);
}

// -------------------------------------------------------------------------------- Saved status

void status_string(scheduler_task *task, char *status, size_t size) {
	task_state state = task->state;
	if (state == TASK_RUNNING) {
		state = TASK_RETRY;
	} else if (state == TASK_WAITING) {
		state = TASK_QUEUED;
	}
	int length = snprintf(status, size, "state=%s runs=%d retries=%d measured=%d id=%d next_run=%d", task_state_names[state], task->runs, task->retries_used, task->measured, task->id, task->next_run);
	// a task without a cadence saves what it saved before
	if (length > 0 && (size_t)length < size && (task->cadence_until > 0 || task->cadence_missed > 0)) {
		snprintf(status + length, size - length, " missed=%d cadence_from=%lld cadence_until=%lld", task->cadence_missed, (long long)task->cadence_from, (long long)task->cadence_until);
	}
}

static bool status_value(const char *status, const char *key, char *value, size_t size) {
	const char *s = status;
	size_t length = strlen(key);
	while ((s = strstr(s, key)) != NULL) {
		if ((s == status || s[-1] == ' ') && s[length] == '=') {
			s += length + 1;
			size_t n = strcspn(s, " ");
			if (n >= size) {
				n = size - 1;
			}
			memcpy(value, s, n);
			value[n] = 0;
			return true;
		}
		s += length;
	}
	return false;
}

void apply_status(scheduler_task *task, const char *status) {
	task_state from = task->state;
	char value[32];
	if (status_value(status, "state", value, sizeof(value))) {
		for (int i = 0; i < (int)(sizeof(task_state_names) / sizeof(task_state_names[0])); i++) {
			if (!strcmp(value, task_state_names[i])) {
				task->state = (task_state)i;
			}
		}
	}
	if (status_value(status, "runs", value, sizeof(value))) {
		task->runs = atoi(value);
	}
	if (status_value(status, "retries", value, sizeof(value))) {
		task->retries_used = atoi(value);
	}
	if (status_value(status, "measured", value, sizeof(value))) {
		task->measured = atoi(value);
	}
	if (status_value(status, "next_run", value, sizeof(value)) && atoi(value) >= 1) {
		task->next_run = atoi(value);
	}
	if (task->state == TASK_RUNNING) {
		task->state = TASK_RETRY;
	} else if (task->state == TASK_WAITING) {
		task->state = TASK_QUEUED;
	}
	task->delay_until = 0;
	// the missed windows of a series survive a restart, also of a finished one, whose task list row tells them
	if (indigo_scheduler_header_cadence(&task->header) && status_value(status, "missed", value, sizeof(value)) && atoi(value) > 0) {
		task->cadence_missed = atoi(value);
	}
	// the window of a waiting run of a series survives a restart, a repeat delay waits again for the earliest start of the window; a window missed meanwhile is told at the next pass
	if (indigo_scheduler_header_cadence(&task->header) && !is_terminal_state(task->state)) {
		time_t window_from = status_value(status, "cadence_from", value, sizeof(value)) ? (time_t)atoll(value) : 0;
		time_t window_until = status_value(status, "cadence_until", value, sizeof(value)) ? (time_t)atoll(value) : 0;
		if (window_from > 0 && window_until >= window_from) {
			task->cadence_from = window_from;
			task->cadence_until = window_until;
			if (task->state == TASK_REPEAT) {
				task->delay_until = window_from;
			}
		}
	}
	outcome_of(task, TASK_EVENT_RESTORE, from, TASK_MESSAGE_NONE, TASK_KEEP);
}

int scheduler_status_id(const char *status) {
	char value[32];
	if (!status_value(status, "id", value, sizeof(value))) {
		return 0;
	}
	char reference[34];
	snprintf(reference, sizeof(reference), "#%s", value);
	return scheduler_reference_id(reference);
}

// -------------------------------------------------------------------------------- References

int scheduler_reference_id(const char *reference) {
	if (reference == NULL || reference[0] != '#' || !isdigit((unsigned char)reference[1])) {
		return 0;
	}
	long id = 0;
	for (const char *c = reference + 1; *c; c++) {
		if (!isdigit((unsigned char)*c)) {
			return 0;
		}
		id = id * 10 + (*c - '0');
		if (id > SCHEDULER_MAX_TASK_ID) {
			return 0;
		}
	}
	return (int)id;
}

bool scheduler_task_matches(const scheduler_task *task, const char *reference) {
	if (reference == NULL || *reference == 0) {
		return false;
	}
	if (*reference == '#') {
		int id = scheduler_reference_id(reference);
		return id > 0 && id == task->id;
	}
	return !strcasecmp(task->header.name, reference);
}
