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

/** INDIGO Scheduler agent selection: hook kinds, urgent and ordinary selection, the all-finished rule, the plan input and the task list rows, flags and list state
 \file indigo_agent_scheduler_select.c
 */

#include <stdio.h>
#include <string.h>

#include <indigo/indigo_timer.h>

#include "indigo_agent_scheduler_select.h"
#include "indigo_agent_scheduler_records.h"

// the hook a task serves, RUN_TASK for an ordinary task
run_kind scheduler_hook_kind(const scheduler_model *model, scheduler_task *task) {
	for (int kind = RUN_STARTUP_HOOK; kind < RUN_KIND_COUNT; kind++) {
		const char *reference = model->hooks[kind];
		if (reference != NULL && *reference && scheduler_task_matches(task, reference)) {
			return (run_kind)kind;
		}
	}
	return RUN_TASK;
}

// the hooks that put the equipment away are never paused
bool scheduler_pause_exempt(run_kind kind) {
	return kind == RUN_UNSAFE_HOOK || kind == RUN_NIGHT_END_HOOK || kind == RUN_SHUTDOWN_HOOK;
}

bool scheduler_is_defaults(const scheduler_model *model, scheduler_task *task) {
	return model->defaults != NULL && *model->defaults && scheduler_task_matches(task, model->defaults);
}

// a task named in AGENT_SCHEDULER_HOOKS, also as the task defaults, or of the hook priority class, neither is ever selected as an ordinary task
bool scheduler_is_hook(const scheduler_model *model, scheduler_task *task) {
	return task->header.priority_class == SCHEDULER_PRIORITY_HOOK || scheduler_hook_kind(model, task) != RUN_TASK || scheduler_is_defaults(model, task);
}

scheduler_account_block scheduler_task_deferred(const scheduler_model *model, scheduler_task *task, time_t now, char *reason, size_t size) {
	char buffer[INDIGO_VALUE_SIZE];
	if (model->accounting == NULL || scheduler_is_hook(model, task)) {
		if (reason != NULL) {
			*reason = 0;
		}
		return ACCOUNT_OK;
	}
	return scheduler_accounting_check(model->accounting, task, now, reason != NULL ? reason : buffer, reason != NULL ? size : sizeof(buffer));
}

static bool deferred(const scheduler_model *model, scheduler_task *task, time_t now) {
	return model->accounting != NULL && scheduler_task_deferred(model, task, now, NULL, 0) != ACCOUNT_OK;
}

// the task can run from now for its duration; later tells whether the sky constraints hold now and fail only later in the run; the measured sky conditions are checked after them, at now only, and their reason is written to buffer
static bool eligible_now(const scheduler_model *model, scheduler_task *task, time_t now, const char **reason, bool *later, char *buffer, size_t size) {
	int duration = task_duration(task, NULL);
	if (!indigo_scheduler_points_check(model->sky, task_points(task), &task->header, now, now + duration, reason, later)) {
		return false;
	}
	if (model->conditions != NULL && !scheduler_conditions_met(&task->conditions, model->conditions_hold, now, buffer, size)) {
		*reason = buffer;
		*later = false;
		return false;
	}
	// the first run of a cadence starts only when every later run of the series has a start in its window
	if (indigo_scheduler_header_cadence(&task->header) && task->runs == 0 && task->cadence_missed == 0) {
		int run = 0;
		time_t from = 0, until = 0;
		if (!indigo_scheduler_series_fits(model->sky, task_points(task), model->lookahead, task_lookahead_points(task), &task->header, now, duration, task->header.repeat - 1, &run, &from, &until)) {
			char window[64];
			scheduler_cadence_window_text(from, until, window, sizeof(window));
			snprintf(buffer, size, "the series does not fit, run %d cannot start in %s", run, window);
			*reason = buffer;
			*later = false;
			return false;
		}
	}
	return true;
}

// the score, with the pull of an open cadence window
static double score(const scheduler_model *model, scheduler_task *task, time_t now) {
	return indigo_scheduler_score(model->sky, task_target(task), task_points(task), &task->header, now, model->setting_weight, model->altitude_weight, indigo_scheduler_lookahead_bonus(task_good_nights(task), model->lookahead_weight)) + indigo_scheduler_cadence_pull(task->cadence_from, task->cadence_until, now);
}

// a task waits for its estimate, which also finds script errors before the first run
bool scheduler_estimate_pending(const scheduler_model *model, int slot) {
	return model->tasks[slot].estimate_needed || model->estimate_slot == slot;
}

// selects the eligible urgent task submitted first, -1 if none
int scheduler_select_urgent(const scheduler_model *model, time_t now) {
	int best = -1;
	for (int i = 0; i < model->slot_count; i++) {
		int slot = model->slots[i];
		scheduler_task *task = model->tasks + slot;
		const char *reason;
		bool later;
		char buffer[SCHEDULER_CONDITIONS_REASON_SIZE];
		if (is_urgent(task) && !scheduler_is_hook(model, task) && !task->script_error && !is_unreachable(task) && !scheduler_estimate_pending(model, slot) && is_selectable_state(task->state) && is_enabled(task) && !deferred(model, task, now) && eligible_now(model, task, now, &reason, &later, buffer, sizeof(buffer))) {
			if (best < 0 || task->urgent_order < model->tasks[best].urgent_order) {
				best = slot;
			}
		}
	}
	return best;
}

// a task selectable as an ordinary task, a task waiting for its estimate included
static bool selectable(const scheduler_model *model, scheduler_task *task) {
	return is_selectable_state(task->state) && is_enabled(task) && !task->script_error && !is_unreachable(task) && !scheduler_is_hook(model, task);
}

// a task as the plan sees it, see scheduler_plan_input()
static void plan_task_input(const scheduler_model *model, int slot, time_t now, time_t hold_end, scheduler_plan_task *plan_task) {
	scheduler_task *task = model->tasks + slot;
	bool running = model->phase != RUN_IDLE && model->current == slot && model->kind == RUN_TASK;
	plan_task->header = &task->header;
	plan_task->target = task_target(task);
	plan_task->points = task_points(task);
	plan_task->selectable = is_enabled(task) && !task->script_error && !is_unreachable(task) && !deferred(model, task, now);
	// an accounted task that may start, and the running task, whose time is reserved against its project; the plan starts the runs of a project while its balance is above 0
	plan_task->account = 0;
	plan_task->account_left = 0;
	plan_task->start_until = 0;
	plan_task->running_uncharged = false;
	if (model->accounting != NULL && (plan_task->selectable || running)) {
		scheduler_accounting_plan_task(model->accounting, task, now, &plan_task->account, &plan_task->account_left, &plan_task->start_until);
		// a run that goes on after the END of its semester is charged to that semester, not to the current one
		plan_task->running_uncharged = running && model->run_serial != 0 && scheduler_semesters_by_serial(&model->accounting->semesters, model->run_serial) != scheduler_semesters_at(&model->accounting->semesters, now);
	}
	plan_task->duration = task_duration(task, NULL);
	plan_task->runs_left = task_runs_left(task);
	plan_task->cadence_from = task->cadence_from;
	plan_task->cadence_until = task->cadence_until;
	plan_task->missed = task->cadence_missed;
	plan_task->lookahead_grid = model->lookahead;
	plan_task->lookahead_points = task_lookahead_points(task);
	plan_task->available_from = (task->state == TASK_RETRY || task->state == TASK_REPEAT) ? task->delay_until : 0;
	if (plan_task->available_from < hold_end) {
		plan_task->available_from = hold_end;
	}
	// the measured sky conditions are assumed to persist: they block the task for the whole plan or limit the airmass of its target at the start, and it can start once they have passed for CONDITIONS_HOLD
	plan_task->conditions_blocked = false;
	plan_task->seeing_airmass = 0;
	if (model->conditions != NULL && scheduler_conditions_needed(&task->header)) {
		char reason[SCHEDULER_CONDITIONS_REASON_SIZE];
		plan_task->conditions_blocked = !scheduler_conditions_sky_ok(model->conditions, &task->header, false, reason, sizeof(reason)) || (!task->header.has_target && !scheduler_conditions_seeing_ok(model->conditions, &task->header, 0, false, reason, sizeof(reason)));
		plan_task->seeing_airmass = scheduler_conditions_seeing_airmass(model->conditions, &task->header);
		if (plan_task->seeing_airmass > 0 && plan_task->seeing_airmass < 1) {
			plan_task->conditions_blocked = true;
		}
		const scheduler_conditions_track *track = &task->conditions;
		time_t hold_from = track->failing ? now + (time_t)model->conditions_hold : (track->since == 0 ? 0 : track->since + (time_t)model->conditions_hold);
		if (plan_task->available_from < hold_from) {
			plan_task->available_from = hold_from;
		}
	}
	plan_task->urgent_order = task->urgent_order;
	plan_task->lookahead = indigo_scheduler_lookahead_bonus(task_good_nights(task), model->lookahead_weight);
	plan_task->running = running;
	plan_task->running_start = model->run_start;
	plan_task->running_end = model->run_start + plan_task->duration;
	plan_task->running_to_end = running && model->run_to_end;
	if (running && plan_task->running_end < now + 60) {
		plan_task->running_end = now + 60;
	}
}

void scheduler_interrupted_reason(const char *name, time_t start, char *reason, size_t size) {
	struct tm at;
	indigo_gmtime(&start, &at);
	snprintf(reason, size, "would be interrupted by %s at %02d:%02d UTC", name, at.tm_hour, at.tm_min);
}

// the forecast start of the first urgent task that can run, by the plan input of the task, and its slot; 0 for none
static time_t next_urgent_start(const scheduler_model *model, time_t now, int *urgent_slot) {
	time_t result = 0;
	for (int i = 0; i < model->slot_count; i++) {
		int slot = model->slots[i];
		scheduler_task *task = model->tasks + slot;
		if (!is_urgent(task) || task->state == TASK_RUNNING || is_terminal_state(task->state) || scheduler_is_hook(model, task)) {
			continue;
		}
		scheduler_plan_task plan_task;
		plan_task_input(model, slot, now, 0, &plan_task);
		time_t start = indigo_scheduler_next_start(model->sky, &plan_task, now);
		if (start > 0 && (result == 0 || start < result)) {
			result = start;
			*urgent_slot = slot;
		}
	}
	return result;
}

// the time the pending cadence window of each task keeps free from now on, by slot (0 for none); false when no task has one
static bool cadence_reservations(const scheduler_model *model, time_t now, time_t *reserved) {
	bool any = false;
	for (int i = 0; i < model->slot_count; i++) {
		int slot = model->slots[i];
		scheduler_task *task = model->tasks + slot;
		reserved[slot] = 0;
		// a task waiting for its repeat or retry delay keeps its window too
		bool waiting = task->state == TASK_REPEAT || task->state == TASK_RETRY;
		if (task->cadence_until == 0 || is_urgent(task) || !(selectable(model, task) || (waiting && is_enabled(task) && !task->script_error && !is_unreachable(task))) || deferred(model, task, now) || scheduler_estimate_pending(model, slot)) {
			continue;
		}
		scheduler_plan_task plan_task;
		plan_task_input(model, slot, now, 0, &plan_task);
		reserved[slot] = indigo_scheduler_cadence_reservation(model->sky, &plan_task, now);
		any = any || reserved[slot] > 0;
	}
	return any;
}

// the task whose pending window a run of task from now on would make it miss, -1 for none
static int cadence_holder(const scheduler_model *model, scheduler_task *task, time_t now, const time_t *reserved) {
	if (reserved == NULL || is_urgent(task)) {
		return -1;
	}
	int self = (int)(task - model->tasks);
	int duration = task_duration(task, NULL);
	for (int i = 0; i < model->slot_count; i++) {
		int slot = model->slots[i];
		scheduler_task *other = model->tasks + slot;
		if (slot != self && reserved[slot] > 0 && indigo_scheduler_run_interrupted(now, duration, reserved[slot]) && indigo_scheduler_cadence_outranks(&other->header, reserved[slot], &task->header, reserved[self], other->id < task->id)) {
			return slot;
		}
	}
	return -1;
}

typedef enum {
	SELECT_WAITING,
	SELECT_HELD,
	SELECT_ELIGIBLE
} select_verdict;

// WAITING with the reason or QUEUED as the task can run from now or not, the task list shows the change at the next refresh; a run that the urgent task urgent_slot would interrupt at urgent_start (0 for none) is held back, and one that would make a task that outranks it miss its pending cadence window, by the reservations reserved (NULL for none)
static select_verdict select_state(const scheduler_model *model, scheduler_task *task, time_t now, int urgent_slot, time_t urgent_start, const time_t *reserved) {
	const char *reason = NULL;
	bool later = false;
	char buffer[SCHEDULER_CONDITIONS_REASON_SIZE];
	select_verdict result = SELECT_ELIGIBLE;
	if (!eligible_now(model, task, now, &reason, &later, buffer, sizeof(buffer))) {
		result = SELECT_WAITING;
	} else if (!is_urgent(task) && indigo_scheduler_run_interrupted(now, task_duration(task, NULL), urgent_start)) {
		scheduler_interrupted_reason(model->tasks[urgent_slot].header.name, urgent_start, buffer, sizeof(buffer));
		reason = buffer;
		result = SELECT_HELD;
	} else {
		int holder = cadence_holder(model, task, now, reserved);
		if (holder >= 0) {
			struct tm at;
			time_t kept = reserved[holder];
			indigo_gmtime(&kept, &at);
			snprintf(buffer, sizeof(buffer), "would run over the window of %s at %02d:%02d UTC", model->tasks[holder].header.name, at.tm_hour, at.tm_min);
			reason = buffer;
			result = SELECT_HELD;
		}
	}
	scheduler_task_select(task, result == SELECT_ELIGIBLE, reason, later);
	return result;
}

// selects the task to run now, -1 if none; keeps why each task waits and tells why nothing can run
void scheduler_select_task(const scheduler_model *model, time_t now, scheduler_selection *selection) {
	int best = scheduler_select_urgent(model, now);
	double best_score = 0, held_score = 0;
	int held = -1, urgent_slot = -1;
	// an urgent task that starts now goes first, the others wait for a start still to come
	time_t urgent_start = best < 0 ? next_urgent_start(model, now, &urgent_slot) : 0;
	time_t reserved[MAX_TASKS];
	bool cadence = cadence_reservations(model, now, reserved);
	bool estimating = false, waiting = false;
	// the eligible tasks without urgency, by slot, which may start when the VISIBILITY plan names them
	bool *candidates = selection->candidates;
	memset(selection->candidates, 0, sizeof(selection->candidates));
	for (int i = 0; i < model->slot_count; i++) {
		int slot = model->slots[i];
		scheduler_task *task = model->tasks + slot;
		if (!selectable(model, task)) {
			continue;
		}
		// a task the accounting keeps from starting is QUEUED and waits for nothing
		if (deferred(model, task, now)) {
			if (task->state == TASK_WAITING) {
				scheduler_task_select(task, true, NULL, false);
			}
			continue;
		}
		if (scheduler_estimate_pending(model, slot)) {
			estimating = true;
			continue;
		}
		select_verdict verdict = select_state(model, task, now, urgent_slot, urgent_start, cadence ? reserved : NULL);
		if (verdict == SELECT_WAITING) {
			waiting = true;
			continue;
		}
		if (verdict == SELECT_HELD) {
			double value = score(model, task, now);
			if (held < 0 || indigo_scheduler_score_better(task->header.priority_class, value, model->tasks[held].header.priority_class, held_score)) {
				held = slot;
				held_score = value;
			}
			continue;
		}
		if (best >= 0 && is_urgent(model->tasks + best)) {
			continue;
		}
		candidates[slot] = true;
		double value = score(model, task, now);
		if (best < 0 || indigo_scheduler_score_better(task->header.priority_class, value, model->tasks[best].header.priority_class, best_score)) {
			best = slot;
			best_score = value;
		}
	}
	// a task still waiting for its estimate may outrank the best one, only an urgent task starts before the estimates are known
	if (estimating && best >= 0 && !is_urgent(model->tasks + best)) {
		best = -1;
	}
	selection->slot = best;
	selection->held = held;
	selection->urgent_start = urgent_start;
	selection->estimating = estimating;
	// VISIBILITY starts the plan's first run at its planned time; urgent tasks never wait for it
	if (best >= 0 && !is_urgent(model->tasks + best) && model->visibility) {
		selection->reason = SELECTION_PLANNED;
	} else if (best >= 0) {
		selection->reason = SELECTION_TASK;
	} else if (model->slot_count == 0) {
		selection->reason = SELECTION_NO_TASKS;
	} else if (estimating) {
		selection->reason = SELECTION_ESTIMATING;
	} else if (held >= 0) {
		selection->reason = SELECTION_HELD;
	} else if (waiting) {
		// the tasks wait for their constraints, their reasons are in the task list; the plan made with the latest changes names the next run
		selection->reason = SELECTION_WAITING;
	} else {
		selection->reason = SELECTION_NOT_READY;
	}
}

// the same states and reasons as a selection at now, without selecting: the task list is not stale while a task runs or the scheduler is stopped
void scheduler_refresh_waiting(const scheduler_model *model, time_t now) {
	int urgent_slot = -1;
	time_t urgent_start = scheduler_select_urgent(model, now) < 0 ? next_urgent_start(model, now, &urgent_slot) : 0;
	time_t reserved[MAX_TASKS];
	bool cadence = cadence_reservations(model, now, reserved);
	for (int i = 0; i < model->slot_count; i++) {
		int slot = model->slots[i];
		scheduler_task *task = model->tasks + slot;
		if (!selectable(model, task)) {
			continue;
		}
		if (deferred(model, task, now)) {
			if (task->state == TASK_WAITING) {
				scheduler_task_select(task, true, NULL, false);
			}
		} else if (!scheduler_estimate_pending(model, slot)) {
			select_state(model, task, now, urgent_slot, urgent_start, cadence ? reserved : NULL);
		}
	}
}

// the measured sky conditions of the tasks at now; the plan follows a verdict that differs from the one it was made with once the verdict has lasted CONDITIONS_HOLD
int scheduler_track_conditions(const scheduler_model *model, time_t now) {
	int result = 0;
	if (model->conditions == NULL) {
		return result;
	}
	for (int i = 0; i < model->slot_count; i++) {
		scheduler_task *task = model->tasks + model->slots[i];
		if (scheduler_is_hook(model, task) || is_terminal_state(task->state)) {
			continue;
		}
		scheduler_conditions_track *track = &task->conditions;
		if (!scheduler_conditions_needed(&task->header)) {
			if (track->failing && result == 0) {
				result = -1;
			}
			track->failing = false;
			track->since = 0;
			track->reason[0] = 0;
		} else {
			double airmass = scheduler_conditions_airmass(model->sky, task_target(task), &task->header, now);
			if (scheduler_conditions_track_update(track, model->conditions, &task->header, airmass, now) && result == 0) {
				result = -1;
			}
		}
		int settled = scheduler_conditions_settled(track, model->conditions_hold, now);
		if ((settled > 0 && track->planned_failing) || (settled < 0 && !track->planned_failing)) {
			result = 1;
		}
	}
	return result;
}

// a deferred task counts as finished, unless it only waits for the next semester, in which its project has hours
static bool deferred_for_good(const scheduler_model *model, scheduler_task *task) {
	scheduler_account_block block = scheduler_task_deferred(model, task, model->now, NULL, 0);
	return block != ACCOUNT_OK && !scheduler_accounting_waits(model->accounting, task, block, model->now);
}

// an empty list keeps the scheduler running, ready for urgent tasks
bool scheduler_all_tasks_finished(const scheduler_model *model) {
	if (model->slot_count == 0) {
		return false;
	}
	bool any = false;
	for (int i = 0; i < model->slot_count; i++) {
		scheduler_task *task = model->tasks + model->slots[i];
		if (scheduler_is_hook(model, task)) {
			continue;
		}
		any = true;
		if (is_enabled(task) && !is_terminal_state(task->state) && !task->script_error && !is_unreachable(task) && (task->state == TASK_RUNNING || !deferred_for_good(model, task))) {
			return false;
		}
	}
	return any;
}

// the accounting block of a task that is otherwise selectable: enabled, without a script error, reachable, not a hook, neither finished nor running
static scheduler_account_block shown_block(const scheduler_model *model, scheduler_task *task, char *reason, size_t size) {
	if (reason != NULL) {
		*reason = 0;
	}
	if (model->accounting == NULL || !is_enabled(task) || task->script_error || is_unreachable(task) || is_terminal_state(task->state) || task->state == TASK_RUNNING || scheduler_is_hook(model, task)) {
		return ACCOUNT_OK;
	}
	return scheduler_task_deferred(model, task, model->now, reason, size);
}

bool scheduler_any_deferred(const scheduler_model *model) {
	for (int i = 0; i < model->slot_count; i++) {
		if (shown_block(model, model->tasks + model->slots[i], NULL, 0) != ACCOUNT_OK) {
			return true;
		}
	}
	return false;
}

// the tasks the plan arranges, in task ID order
int scheduler_plan_input(const scheduler_model *model, time_t now, time_t hold_end, scheduler_plan_task *plan_tasks, int *plan_slots) {
	int count = 0;
	for (int i = 0; i < model->slot_count; i++) {
		int slot = model->slots[i];
		scheduler_task *task = model->tasks + slot;
		if (scheduler_is_hook(model, task) || is_terminal_state(task->state)) {
			continue;
		}
		plan_slots[count] = slot;
		plan_task_input(model, slot, now, hold_end, plan_tasks + count);
		count++;
	}
	return count;
}

const char *scheduler_task_priority_text(const scheduler_model *model, scheduler_task *task, char *text, size_t size) {
	static const char *hook_texts[] = { "", "hook startup", "hook shutdown", "hook night start", "hook night end", "hook idle", "hook resume", "hook unsafe", "hook safe" };
	run_kind kind = scheduler_hook_kind(model, task);
	if (kind != RUN_TASK) {
		return hook_texts[kind];
	}
	if (scheduler_is_defaults(model, task)) {
		return "hook defaults";
	}
	if (task->header.priority_class == SCHEDULER_PRIORITY_HOOK) {
		return "hook";
	}
	if (is_urgent(task)) {
		return "urgent";
	}
	snprintf(text, size, "%s %d", indigo_scheduler_priority_name(task->header.priority_class), task->header.level);
	return text;
}

// a flag appended to the comma-separated list
static void add_flag(char *text, size_t size, const char *flag) {
	size_t length = strlen(text);
	snprintf(text + length, size - length, "%s%s", length > 0 ? "," : "", flag);
}

void scheduler_task_flags(const scheduler_model *model, scheduler_task *task, char *text, size_t size) {
	bool hook = scheduler_is_hook(model, task);
	*text = 0;
	if (!is_enabled(task)) {
		add_flag(text, size, "disabled");
	}
	if (task->script_error) {
		add_flag(text, size, "script error");
	}
	// a hook never runs as a task, its altitude limits do not apply
	if (is_unreachable(task) && !hook) {
		add_flag(text, size, "unreachable");
	}
	if (hook) {
		add_flag(text, size, "hook");
	}
	scheduler_account_block block = shown_block(model, task, NULL, 0);
	if (is_unplanned(task) && !hook && block == ACCOUNT_OK) {
		add_flag(text, size, "unplanned");
	}
	if (block != ACCOUNT_OK) {
		add_flag(text, size, scheduler_account_flag(block));
	}
	// no hook gets the defaults, so only a task says that it runs without them
	if (!hook && !indigo_scheduler_header_defaults(&task->header)) {
		add_flag(text, size, "no defaults");
	}
	if (*text == 0) {
		snprintf(text, size, "-");
	}
}

const char *scheduler_task_status(const scheduler_model *model, scheduler_task *task, bool planned) {
	if (!is_selectable_state(task->state)) {
		return task_state_names[task->state];
	}
	bool hook = scheduler_is_hook(model, task);
	if (!is_enabled(task)) {
		return "DISABLED";
	}
	if (task->script_error) {
		return "ERROR";
	}
	// a hook never runs as a task, its altitude limits do not apply
	if (is_unreachable(task) && !hook) {
		return "UNREACHABLE";
	}
	if (hook) {
		return "HOOK";
	}
	if (shown_block(model, task, NULL, 0) != ACCOUNT_OK) {
		return "DEFERRED";
	}
	if (planned) {
		return "PLANNED";
	}
	// QUEUED while no plan has taken the task yet, as before the first plan or after an add or an edit
	return is_unplanned(task) ? "UNPLANNED" : "QUEUED";
}

void scheduler_task_row(const scheduler_model *model, scheduler_task *task, const char *next, const char *last, char *row, size_t size) {
	bool hook = scheduler_is_hook(model, task);
	bool planned = next != NULL && *next;
	// the reason column is filled only for an unreachable, unplanned or waiting task, a task waiting for a cadence window, a finished series that missed windows, and for a running task while the scheduler is paused
	char account_reason[INDIGO_VALUE_SIZE];
	bool account_blocked = shown_block(model, task, account_reason, sizeof(account_reason)) != ACCOUNT_OK;
	const char *reason = hook ? "" : task->state == TASK_RUNNING && model->paused ? "paused" : task->script_error ? "" : is_unreachable(task) ? task->unreachable : !is_enabled(task) ? "" : account_blocked ? account_reason : is_unplanned(task) ? task->unplanned_reason : task->state == TASK_WAITING ? task->waiting_reason : "";
	// a task waiting for the window of its next run of a cadence says when it is, and how many windows the series missed
	char window[128];
	if (!hook && *reason == 0 && task->cadence_until > 0 && task->state != TASK_RUNNING && !is_terminal_state(task->state)) {
		char text[64];
		scheduler_cadence_window_text(task->cadence_from, task->cadence_until, text, sizeof(text));
		if (task->cadence_missed > 0) {
			snprintf(window, sizeof(window), "next window %s, %d missed", text, task->cadence_missed);
		} else {
			snprintf(window, sizeof(window), "next window %s", text);
		}
		reason = window;
	} else if (!hook && *reason == 0 && task->cadence_missed > 0 && is_terminal_state(task->state) && indigo_scheduler_header_cadence(&task->header)) {
		// a finished series keeps telling how many windows it missed, RUNS counts the runs made only
		snprintf(window, sizeof(window), "%d missed", task->cadence_missed);
		reason = window;
	}
	// another reason of a series that missed windows, such as why it cannot fit tonight, keeps the count after it
	char with_missed[INDIGO_VALUE_SIZE];
	if (!hook && *reason && reason != window && task->cadence_missed > 0 && indigo_scheduler_header_cadence(&task->header)) {
		snprintf(with_missed, sizeof(with_missed), "%s, %d missed", reason, task->cadence_missed);
		reason = with_missed;
	}
	char flags[96], priority[48], runs[32] = "-", retries[32] = "-", duration[48];
	const char *source;
	scheduler_task_flags(model, task, flags, sizeof(flags));
	const char *priority_text = scheduler_task_priority_text(model, task, priority, sizeof(priority));
	if (!hook) {
		snprintf(runs, sizeof(runs), "%d/%d", task->runs, task->header.repeat);
		snprintf(retries, sizeof(retries), "%d", task->header.retry - task->retries_used);
	}
	int minutes = (task_duration(task, &source) + 59) / 60;
	snprintf(duration, sizeof(duration), "%dh%02d %s", minutes / 60, minutes % 60, source);
	if (model->accounting != NULL) {
		char project[SCHEDULER_FITS_TEXT_SIZE];
		scheduler_project_column(hook ? "" : task->header.project, project, sizeof(project));
		snprintf(row, size, "#%d | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s", task->id, task->header.name, scheduler_task_status(model, task, planned), flags, priority_text, runs, retries, duration, planned ? next : "-", last && *last ? last : "-", indigo_scheduler_target_type_name(hook ? SCHEDULER_TARGET_NONE : indigo_scheduler_header_target_type(&task->header)), project, *reason ? reason : "-");
		return;
	}
	snprintf(row, size, "#%d | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s", task->id, task->header.name, scheduler_task_status(model, task, planned), flags, priority_text, runs, retries, duration, planned ? next : "-", last && *last ? last : "-", indigo_scheduler_target_type_name(hook ? SCHEDULER_TARGET_NONE : indigo_scheduler_header_target_type(&task->header)), *reason ? reason : "-");
}

indigo_property_state scheduler_tasks_state(const scheduler_model *model) {
	for (int i = 0; i < model->slot_count; i++) {
		scheduler_task *task = model->tasks + model->slots[i];
		if (task->state == TASK_FAILED || task->state == TASK_EXPIRED || task->script_error || (is_unreachable(task) && !scheduler_is_hook(model, task))) {
			return INDIGO_ALERT_STATE;
		}
	}
	return model->phase != RUN_IDLE && model->current >= 0 ? INDIGO_BUSY_STATE : INDIGO_OK_STATE;
}
