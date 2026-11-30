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

/** INDIGO Scheduler agent, task properties, selectors, night plan and timeline
 \file indigo_agent_scheduler_publish.c
 */

#include "indigo_agent_scheduler_internal.h"

// -------------------------------------------------------------------------------- Task properties

void define_task_property(indigo_device *device, int slot) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	indigo_property *property = task->property;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	INDIGO_COPY_VALUE(property->label, task->header.name);
	indigo_set_text_item_value(property->items, task->text);
	property->state = INDIGO_OK_STATE;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	indigo_define_property(device, property, NULL);
}

const char *task_priority_text(indigo_device *device, scheduler_task *task, char *text, size_t size) {
	static const char *hook_names[] = { "", "hook startup", "hook shutdown", "hook night start", "hook night end", "hook idle", "hook resume", "hook unsafe", "hook safe" };
	run_kind kind = hook_kind(device, task);
	if (kind != RUN_TASK) {
		return hook_names[kind];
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

static void build_task_state_label(indigo_device *device, scheduler_task *task, char *label, size_t size) {
	bool hook = is_hook(device, task);
	const char *state = hook ? is_enabled(task) ? "HOOK" : "DISABLED" : task->script_error ? "SCRIPT ERROR" : is_unreachable(task) ? "UNREACHABLE" : !is_enabled(task) ? "DISABLED" : is_unplanned(task) ? "UNPLANNED" : task_state_names[task->state];
	// the reason column is filled only for an unreachable, unplanned or waiting task
	const char *reason = hook || task->script_error ? "" : is_unreachable(task) ? task->unreachable : !is_enabled(task) ? "" : is_unplanned(task) ? task->unplanned_reason : task->state == TASK_WAITING ? task->waiting_reason : "";
	char priority[48], runs[32] = "", retries[32] = "", duration[48] = "";
	const char *priority_text = task_priority_text(device, task, priority, sizeof(priority));
	if (!hook) {
		const char *source;
		snprintf(runs, sizeof(runs), "run %d/%d", task->runs, task->header.repeat);
		snprintf(retries, sizeof(retries), "retries left %d", task->header.retry - task->retries_used);
		int minutes = (task_duration(task, &source) + 59) / 60;
		snprintf(duration, sizeof(duration), "%dh%02d %s", minutes / 60, minutes % 60, source);
	}
	const char *columns[] = { task->header.name, state, priority_text, runs, retries, duration, reason };
	join_label(label, size, 7, columns);
}

static indigo_property_state task_light_state(indigo_device *device, scheduler_task *task) {
	if (task->script_error || (is_unreachable(task) && !is_hook(device, task))) {
		return INDIGO_ALERT_STATE;
	}
	if (!is_enabled(task) || is_hook(device, task)) {
		return INDIGO_IDLE_STATE;
	}
	switch (task->state) {
		case TASK_RUNNING:
			return INDIGO_BUSY_STATE;
		case TASK_DONE:
			return INDIGO_OK_STATE;
		case TASK_FAILED:
		case TASK_EXPIRED:
			return INDIGO_ALERT_STATE;
		default:
			return INDIGO_IDLE_STATE;
	}
}

// redefines the list only when its items or labels changed
static void update_task_state_property(indigo_device *device) {
	bool redefine = PRIVATE_DATA->task_state_count != PRIVATE_DATA->order_count;
	char (*labels)[INDIGO_VALUE_SIZE] = PRIVATE_DATA->label_buffer;
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		int slot = PRIVATE_DATA->order[i];
		build_task_state_label(device, PRIVATE_DATA->tasks + slot, labels[i], INDIGO_VALUE_SIZE);
		if (!redefine && (PRIVATE_DATA->task_state_slots[i] != slot || strcmp(PRIVATE_DATA->task_state_labels[i], labels[i]))) {
			redefine = true;
		}
	}
	if (redefine) {
		indigo_delete_property(device, TASK_STATE_PROPERTY, NULL);
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
			char name[INDIGO_NAME_SIZE];
			snprintf(name, sizeof(name), AGENT_SCHEDULER_TASK_STATE_ITEM_NAME, PRIVATE_DATA->order[i]);
			indigo_init_light_item(TASK_STATE_PROPERTY->items + i, name, labels[i], task_light_state(device, PRIVATE_DATA->tasks + PRIVATE_DATA->order[i]));
			strcpy(PRIVATE_DATA->task_state_labels[i], labels[i]);
			PRIVATE_DATA->task_state_slots[i] = PRIVATE_DATA->order[i];
		}
		TASK_STATE_PROPERTY->count = PRIVATE_DATA->order_count;
		PRIVATE_DATA->task_state_count = PRIVATE_DATA->order_count;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		indigo_define_property(device, TASK_STATE_PROPERTY, NULL);
	} else {
		bool changed = false;
		for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
			indigo_property_state state = task_light_state(device, PRIVATE_DATA->tasks + PRIVATE_DATA->order[i]);
			if (TASK_STATE_PROPERTY->items[i].light.value != state) {
				pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
				TASK_STATE_PROPERTY->items[i].light.value = state;
				pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
				changed = true;
			}
		}
		if (changed) {
			indigo_update_property(device, TASK_STATE_PROPERTY, NULL);
		}
	}
}

static void update_counters(indigo_device *device) {
	int done = 0, failed = 0;
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->order[i];
		if (task->state == TASK_DONE) {
			done++;
		} else if (task->state == TASK_FAILED || task->state == TASK_EXPIRED) {
			failed++;
		}
	}
	if (STATE_DONE_ITEM->number.value != done || STATE_FAILED_ITEM->number.value != failed || STATE_URGENT_DONE_ITEM->number.value != PRIVATE_DATA->history.urgent_done || STATE_URGENT_FAILED_ITEM->number.value != PRIVATE_DATA->history.urgent_failed || STATE_TOTAL_ITEM->number.value != PRIVATE_DATA->order_count) {
		STATE_DONE_ITEM->number.value = done;
		STATE_FAILED_ITEM->number.value = failed;
		STATE_URGENT_DONE_ITEM->number.value = PRIVATE_DATA->history.urgent_done;
		STATE_URGENT_FAILED_ITEM->number.value = PRIVATE_DATA->history.urgent_failed;
		STATE_TOTAL_ITEM->number.value = PRIVATE_DATA->order_count;
		indigo_update_property(device, STATE_PROPERTY, NULL);
	}
}

void set_scheduler_state(indigo_device *device, indigo_property_state state, const char *message) {
	STATE_PROPERTY->state = state;
	indigo_update_property(device, STATE_PROPERTY, message);
}

static void update_current(indigo_device *device) {
	const char *current = PRIVATE_DATA->current >= 0 && PRIVATE_DATA->phase != RUN_IDLE ? PRIVATE_DATA->tasks[PRIVATE_DATA->current].header.name : "";
	if (strcmp(indigo_get_text_item_value(CURRENT_CURRENT_ITEM), current) || strcmp(indigo_get_text_item_value(CURRENT_REASON_ITEM), PRIVATE_DATA->reason)) {
		indigo_set_text_item_value(CURRENT_CURRENT_ITEM, current);
		indigo_set_text_item_value(CURRENT_REASON_ITEM, PRIVATE_DATA->reason);
		indigo_update_property(device, CURRENT_PROPERTY, NULL);
	}
}

// the history is published as one line per run, oldest first; the timeline follows it
void update_history_property(indigo_device *device) {
	char *text = scheduler_history_lines(&PRIVATE_DATA->history);
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_set_text_item_value(HISTORY_ENTRIES_ITEM, text);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	free(text);
	indigo_update_property(device, HISTORY_PROPERTY, NULL);
	PRIVATE_DATA->timeline_dirty = true;
}

void refresh(indigo_device *device) {
	update_task_state_property(device);
	update_counters(device);
	update_current(device);
}

int compare_names(const void *a, const void *b) {
	return strcmp((const char *)a, (const char *)b);
}

// the selector of a role lists the agents of the role on the bus with the configured one on; it is defined again when its items change
void update_selector(indigo_device *device, agent_role role) {
	indigo_property *property = AGENT_LIST_PROPERTY(role);
	int first = role == ROLE_SOLVER ? 1 : 0;
	int count = PRIVATE_DATA->listed_count[role];
	bool redefine = property->count != first + count;
	for (int i = 0; i < count && !redefine; i++) {
		redefine = strcmp(property->items[first + i].name, PRIVATE_DATA->listed[role][i]) != 0;
	}
	if (redefine) {
		indigo_delete_property(device, property, NULL);
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		for (int i = 0; i < count; i++) {
			indigo_init_switch_item(property->items + first + i, PRIVATE_DATA->listed[role][i], PRIVATE_DATA->listed[role][i], false);
		}
		property->count = first + count;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	}
	const char *configured = agent_name(device, role);
	bool changed = property->state != INDIGO_OK_STATE;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	for (int i = 0; i < property->count; i++) {
		// AUTOMATIC is on when no solver is configured
		bool value = i < first ? *configured == 0 : !strcmp(property->items[i].name, configured);
		if (property->items[i].sw.value != value) {
			property->items[i].sw.value = value;
			changed = true;
		}
	}
	property->state = INDIGO_OK_STATE;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (redefine) {
		indigo_define_property(device, property, NULL);
	} else if (changed) {
		indigo_update_property(device, property, NULL);
	}
}

// -------------------------------------------------------------------------------- Night plan

// the plan column of a hook kind
const char *plan_hook_name(run_kind kind) {
	switch (kind) {
		case RUN_STARTUP_HOOK:
			return "startup";
		case RUN_SHUTDOWN_HOOK:
			return "shutdown";
		case RUN_NIGHT_START_HOOK:
			return "night start";
		case RUN_NIGHT_END_HOOK:
			return "night end";
		case RUN_IDLE_HOOK:
			return "idle";
		case RUN_RESUME_HOOK:
			return "resume";
		case RUN_UNSAFE_HOOK:
			return "unsafe";
		case RUN_SAFE_HOOK:
			return "safe";
		default:
			return "";
	}
}

static void plan_hook_label(indigo_device *device, scheduler_plan_run *run, char *label, size_t size) {
	scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->plan_hook_slots[run->hook];
	char when[48], priority[32];
	time_range(run->start, run->end, when, sizeof(when));
	snprintf(priority, sizeof(priority), "hook %s", PRIVATE_DATA->plan_hook_names[run->hook]);
	const char *columns[] = { when, task->header.name, "-", priority, run->running ? "RUNNING" : "PLANNED", "-" };
	join_label(label, size, 6, columns);
}

// adds the expected run of a night hook when its item names a task
static int add_plan_hook(indigo_device *device, int count, indigo_item *item, const char *name, time_t time, time_t now) {
	int slot = hook_slot(device, item);
	if (slot < 0) {
		return count;
	}
	// a hook of the running hook's task that is due when it ends does not run again, as in start_night_hook()
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->kind != RUN_TASK && PRIVATE_DATA->current == slot) {
		time_t expected_end = PRIVATE_DATA->run_start + task_duration(PRIVATE_DATA->tasks + slot, NULL);
		if (expected_end < now + 60) {
			expected_end = now + 60;
		}
		if (time <= expected_end) {
			return count;
		}
	}
	// nor does a hook due now whose task has just run as the previous hook, start_night_hook() skips it at this decision
	if (slot == PRIVATE_DATA->chain_slot && time <= now) {
		return count;
	}
	PRIVATE_DATA->plan_hooks[count].time = time;
	PRIVATE_DATA->plan_hooks[count].duration = task_duration(PRIVATE_DATA->tasks + slot, NULL);
	PRIVATE_DATA->plan_hooks[count].running = false;
	PRIVATE_DATA->plan_hook_slots[count] = slot;
	PRIVATE_DATA->plan_hook_names[count] = name;
	return count + 1;
}

static void plan_run_label(indigo_device *device, scheduler_plan_run *run, char *label, size_t size) {
	if (run->task < 0) {
		plan_hook_label(device, run, label, size);
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->plan_slots[run->task];
	char when[48], runs[32], priority[48];
	time_range(run->start, run->end, when, sizeof(when));
	snprintf(runs, sizeof(runs), "run %d/%d", run->run, task->header.repeat);
	bool flips = indigo_scheduler_run_flips(&PRIVATE_DATA->sky, &task->target, &task->header, run->start, PRIVATE_DATA->plan_tasks[run->task].duration, &PRIVATE_DATA->plan_flip);
	const char *columns[] = { when, task->header.name, runs, task_priority_text(device, task, priority, sizeof(priority)), run->running ? "RUNNING" : "PLANNED", flips ? "meridian flip" : "-" };
	join_label(label, size, 6, columns);
}

// publishes a light list: redefined only when its items or labels change, updated in place when only the lights change; published holds what clients have
static void publish_list(indigo_device *device, indigo_property *property, const char *item_format, char (*published)[INDIGO_VALUE_SIZE], indigo_property_state *published_states, int *published_count, char (*labels)[INDIGO_VALUE_SIZE], indigo_property_state *states, int count) {
	bool redefine = count != *published_count;
	bool changed = false;
	for (int i = 0; i < count && !redefine; i++) {
		if (strcmp(labels[i], published[i])) {
			redefine = true;
		} else if (states[i] != published_states[i]) {
			changed = true;
		}
	}
	if (redefine) {
		indigo_delete_property(device, property, NULL);
	}
	if (redefine || changed) {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		for (int i = 0; i < count; i++) {
			if (redefine) {
				char name[INDIGO_NAME_SIZE];
				snprintf(name, sizeof(name), item_format, i);
				indigo_init_light_item(property->items + i, name, labels[i], states[i]);
			} else {
				// the bus sends an update only for a value that differs from the previous one, which init would overwrite
				property->items[i].light.value = states[i];
			}
			strcpy(published[i], labels[i]);
			published_states[i] = states[i];
		}
		property->count = count;
		*published_count = count;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	}
	if (redefine) {
		indigo_define_property(device, property, NULL);
	} else if (changed) {
		indigo_update_property(device, property, NULL);
	}
}

static void publish_plan(indigo_device *device, char (*labels)[INDIGO_VALUE_SIZE], indigo_property_state *states, int count) {
	publish_list(device, PLAN_PROPERTY, AGENT_SCHEDULER_PLAN_ITEM_NAME, PRIVATE_DATA->plan_labels, PRIVATE_DATA->plan_states, &PRIVATE_DATA->plan_count, labels, states, count);
	PRIVATE_DATA->timeline_dirty = true;
}

// the history entries whose run ended inside the window, oldest first, followed by the published night plan; called after a change of either and on every check, when entries leave the window
void update_timeline(indigo_device *device) {
	char (*labels)[INDIGO_VALUE_SIZE] = PRIVATE_DATA->timeline_build_labels;
	indigo_property_state *states = PRIVATE_DATA->timeline_build_states;
	double window = TIMELINE_HISTORY_WINDOW_HOURS_ITEM->number.value;
	time_t now = time(NULL);
	int count = scheduler_history_timeline(&PRIVATE_DATA->history, now, window, labels, states);
	for (int i = 0; i < PRIVATE_DATA->plan_count; i++) {
		strcpy(labels[count], PRIVATE_DATA->plan_labels[i]);
		states[count++] = PRIVATE_DATA->plan_states[i];
	}
	PRIVATE_DATA->timeline_dirty = false;
	publish_list(device, TIMELINE_PROPERTY, AGENT_SCHEDULER_TIMELINE_ITEM_NAME, PRIVATE_DATA->timeline_labels, PRIVATE_DATA->timeline_states, &PRIVATE_DATA->timeline_count, labels, states, count);
}

// whether a planned task run starts within from and end
static bool plan_has_work(indigo_device *device, int runs, time_t from, time_t end) {
	for (int i = 0; i < runs; i++) {
		if (!PRIVATE_DATA->plan_runs[i].running && PRIVATE_DATA->plan_runs[i].task >= 0 && PRIVATE_DATA->plan_runs[i].start >= from && PRIVATE_DATA->plan_runs[i].start < end) {
			return true;
		}
	}
	return false;
}

// the index of the first planned task run that is not running, -1 if none
static int plan_first_task_run(indigo_device *device, int runs) {
	for (int i = 0; i < runs; i++) {
		if (!PRIVATE_DATA->plan_runs[i].running && PRIVATE_DATA->plan_runs[i].task >= 0) {
			return i;
		}
	}
	return -1;
}

// the rest of the last VISIBILITY plan with the task indexes of this plan, for its seed, and its starts while no input changed, which keep it
static int visibility_previous(indigo_device *device, int count, scheduler_plan_run *previous) {
	int result = 0;
	for (int k = 0; k < PRIVATE_DATA->visibility_count; k++) {
		for (int i = 0; i < count; i++) {
			if (PRIVATE_DATA->plan_slots[i] == PRIVATE_DATA->visibility_slots[k]) {
				memset(previous + result, 0, sizeof(scheduler_plan_run));
				previous[result].task = i;
				previous[result].hook = -1;
				previous[result].start = PRIVATE_DATA->plan_changed ? 0 : PRIVATE_DATA->visibility_starts[k];
				result++;
				break;
			}
		}
	}
	return result;
}

// the VISIBILITY plan, seeded with the rest of the last one
static int plan_visibility(indigo_device *device, int count, int hook_count, time_t now, time_t end) {
	scheduler_plan_run previous[SCHEDULER_VISIBILITY_MAX_RUNS];
	int previous_count = visibility_previous(device, count, previous);
	scheduler_plan_info info;
	int runs = indigo_scheduler_plan_visibility(&PRIVATE_DATA->sky, PRIVATE_DATA->plan_tasks, count, PRIVATE_DATA->plan_hooks, hook_count, now, end, SETTINGS_SETTING_WEIGHT_ITEM->number.value, SETTINGS_ALTITUDE_WEIGHT_ITEM->number.value, &PRIVATE_DATA->plan_flip, previous, previous_count, PRIVATE_DATA->plan_runs, MAX_PLAN_RUNS, &info);
	static const char *results[] = { "planned", "COMPACT is not worse", "no arrangement, COMPACT", "too large, COMPACT" };
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "VISIBILITY plan: %s, %d runs %.2f (COMPACT %d runs %.2f), work %ld, %.0f ms", results[info.result], info.runs, info.value, info.compact_runs, info.compact_value, info.work, info.seconds * 1000);
	// told once a night
	if (info.result == SCHEDULER_VISIBILITY_TOO_LARGE && labs((long)(end - PRIVATE_DATA->visibility_notice)) > 12 * 3600) {
		PRIVATE_DATA->visibility_notice = end;
		indigo_send_message(device, NULL, "The night has too many task runs or lasts too long for the VISIBILITY strategy, the COMPACT plan is used");
	}
	PRIVATE_DATA->visibility_count = 0;
	for (int i = 0; i < runs && PRIVATE_DATA->visibility_count < SCHEDULER_VISIBILITY_MAX_RUNS; i++) {
		if (!PRIVATE_DATA->plan_runs[i].running && PRIVATE_DATA->plan_runs[i].task >= 0) {
			PRIVATE_DATA->visibility_starts[PRIVATE_DATA->visibility_count] = PRIVATE_DATA->plan_runs[i].start;
			PRIVATE_DATA->visibility_slots[PRIVATE_DATA->visibility_count++] = PRIVATE_DATA->plan_slots[PRIVATE_DATA->plan_runs[i].task];
		}
	}
	return runs;
}

// the forecast of the rest of the night: the runs the scheduler would make if every run took its duration and succeeded
void update_plan(indigo_device *device, time_t now) {
	char (*labels)[INDIGO_VALUE_SIZE] = PRIVATE_DATA->plan_build_labels;
	indigo_property_state *states = PRIVATE_DATA->plan_build_states;
	// the meridian flip is assumed not to change during the night, planning reads only this copy
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	PRIVATE_DATA->plan_flip.enabled = observed->flip_enabled;
	PRIVATE_DATA->plan_flip.offset = observed->flip_offset;
	PRIVATE_DATA->plan_flip_generation = observed->flip_generation;
	pthread_mutex_unlock(&observed->mutex);
	PRIVATE_DATA->plan_flip.penalty = SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM->number.value / 60.0;
	// no run is planned inside the unsafe hold, which ends SAFE_DELAY after the latest unsafe report at the earliest
	time_t hold_end = 0;
	if (PRIVATE_DATA->started && PRIVATE_DATA->hold != HOLD_NONE) {
		hold_end = (PRIVATE_DATA->safety.unsafe_now ? now : PRIVATE_DATA->safety.last_unsafe) + (time_t)(SETTINGS_SAFE_DELAY_ITEM->number.value * 60);
	}
	int count = 0;
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		int slot = PRIVATE_DATA->order[i];
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		if (is_hook(device, task) || is_terminal_state(task->state)) {
			continue;
		}
		bool running = PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot && PRIVATE_DATA->kind == RUN_TASK;
		scheduler_plan_task *plan_task = PRIVATE_DATA->plan_tasks + count;
		PRIVATE_DATA->plan_slots[count] = slot;
		plan_task->header = &task->header;
		plan_task->target = &task->target;
		plan_task->points = &task->points;
		plan_task->selectable = is_enabled(task) && !task->script_error && !is_unreachable(task);
		plan_task->duration = task_duration(task, NULL);
		plan_task->runs_left = task->header.repeat - task->runs;
		plan_task->available_from = (task->state == TASK_RETRY || task->state == TASK_REPEAT) ? task->delay_until : 0;
		if (plan_task->available_from < hold_end) {
			plan_task->available_from = hold_end;
		}
		plan_task->urgent_order = task->urgent_order;
		plan_task->running = running;
		plan_task->running_start = PRIVATE_DATA->run_start;
		plan_task->running_end = PRIVATE_DATA->run_start + plan_task->duration;
		if (running && plan_task->running_end < now + 60) {
			plan_task->running_end = now + 60;
		}
		count++;
	}
	time_t end = indigo_scheduler_night_end(&PRIVATE_DATA->sky, now);
	// the scheduler's night now, or the coming one; the plan lasts until its end when that is later than sunrise
	const scheduler_night *night = indigo_scheduler_night_next(&PRIVATE_DATA->nights, now);
	if (night != NULL && night->start >= now + NIGHT_NOTICE_HORIZON) {
		night = NULL;
	}
	if (night != NULL && night->end_known && night->end > end) {
		end = night->end;
	}
	double setting_weight = SETTINGS_SETTING_WEIGHT_ITEM->number.value, altitude_weight = SETTINGS_ALTITUDE_WEIGHT_ITEM->number.value;
	// a running hook starts the plan, the runs after it are simulated from its end
	int hook_count = 0;
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->kind != RUN_TASK && PRIVATE_DATA->current >= 0) {
		PRIVATE_DATA->plan_hooks[0].time = PRIVATE_DATA->run_start;
		PRIVATE_DATA->plan_hooks[0].duration = task_duration(PRIVATE_DATA->tasks + PRIVATE_DATA->current, NULL);
		PRIVATE_DATA->plan_hooks[0].running = true;
		PRIVATE_DATA->plan_hook_slots[0] = PRIVATE_DATA->current;
		PRIVATE_DATA->plan_hook_names[0] = plan_hook_name(PRIVATE_DATA->kind);
		hook_count = 1;
	}
	int running_hooks = hook_count;
	// the first plan, COMPACT in both strategies, decides whether the night has work
	int runs = indigo_scheduler_plan_with_hooks(&PRIVATE_DATA->sky, PRIVATE_DATA->plan_tasks, count, PRIVATE_DATA->plan_hooks, hook_count, now, end, setting_weight, altitude_weight, PRIVATE_DATA->plan_runs, MAX_PLAN_RUNS);
	PRIVATE_DATA->plan_first_run = 0;
	for (int i = 0; i < runs; i++) {
		if (!PRIVATE_DATA->plan_runs[i].running) {
			PRIVATE_DATA->plan_first_run = PRIVATE_DATA->plan_runs[i].start;
			break;
		}
	}
	// the night hooks: the end of a night whose start hook ran, or both for a night that has work
	time_t from = 0;
	bool night_pending = false;
	if (night != NULL) {
		scheduler_night_state *state = &PRIVATE_DATA->night_state;
		bool night_started = PRIVATE_DATA->started && state->handled && state->started && night->start < state->night.end && state->night.start < night->end;
		if (night_started) {
			if (night->end_known) {
				hook_count = add_plan_hook(device, hook_count, HOOKS_NIGHT_END_ITEM, "night end", night->end, now);
			}
		} else {
			from = night->start > now ? night->start : now;
			if (plan_has_work(device, runs, from, night->end)) {
				hook_count = add_plan_hook(device, hook_count, HOOKS_NIGHT_START_ITEM, "night start", from, now);
				if (night->end_known) {
					hook_count = add_plan_hook(device, hook_count, HOOKS_NIGHT_END_ITEM, "night end", night->end, now);
				}
			} else {
				night_pending = true;
			}
		}
	}
	if (STRATEGY_VISIBILITY_ITEM->sw.value) {
		runs = plan_visibility(device, count, hook_count, now, end);
		// a run moved into a night that has no COMPACT work brings the night hooks, the plan follows them
		if (night_pending && plan_has_work(device, runs, from, night->end)) {
			int night_hooks = add_plan_hook(device, hook_count, HOOKS_NIGHT_START_ITEM, "night start", from, now);
			if (night->end_known) {
				night_hooks = add_plan_hook(device, night_hooks, HOOKS_NIGHT_END_ITEM, "night end", night->end, now);
			}
			if (night_hooks > hook_count) {
				hook_count = night_hooks;
				runs = plan_visibility(device, count, hook_count, now, end);
			}
		}
		int first = plan_first_task_run(device, runs);
		PRIVATE_DATA->plan_first_run = first >= 0 ? PRIVATE_DATA->plan_runs[first].start : 0;
	} else {
		PRIVATE_DATA->visibility_count = 0;
		if (hook_count > running_hooks) {
			runs = indigo_scheduler_plan_with_hooks(&PRIVATE_DATA->sky, PRIVATE_DATA->plan_tasks, count, PRIVATE_DATA->plan_hooks, hook_count, now, end, setting_weight, altitude_weight, PRIVATE_DATA->plan_runs, MAX_PLAN_RUNS);
		}
	}
	PRIVATE_DATA->plan_run_count = runs;
	bool planned[MAX_TASKS] = { false };
	int items = 0;
	for (int i = 0; i < runs && items < MAX_PLAN_ITEMS; i++) {
		plan_run_label(device, PRIVATE_DATA->plan_runs + i, labels[items], INDIGO_VALUE_SIZE);
		states[items++] = PRIVATE_DATA->plan_runs[i].running ? INDIGO_BUSY_STATE : INDIGO_IDLE_STATE;
		if (PRIVATE_DATA->plan_runs[i].task >= 0) {
			planned[PRIVATE_DATA->plan_runs[i].task] = true;
		}
	}
	// the plan lists only the planned runs, a task that could run without a run in it is UNPLANNED in the task list with the reason
	bool unplanned[MAX_TASKS] = { false };
	const char *reasons[MAX_TASKS] = { NULL };
	for (int i = 0; i < count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->plan_slots[i];
		if (planned[i] || !PRIVATE_DATA->plan_tasks[i].selectable || task->state == TASK_RUNNING) {
			continue;
		}
		time_t from = PRIVATE_DATA->plan_tasks[i].available_from > now ? PRIVATE_DATA->plan_tasks[i].available_from : now;
		const char *reason = NULL;
		time_t start = indigo_scheduler_points_next(&PRIVATE_DATA->sky, &task->points, &task->header, from, PRIVATE_DATA->plan_tasks[i].duration, end, &reason);
		if (start > 0 || reason == NULL) {
			reason = "no time left tonight";
		}
		unplanned[PRIVATE_DATA->plan_slots[i]] = true;
		reasons[PRIVATE_DATA->plan_slots[i]] = reason;
	}
	bool tasks_changed = false;
	for (int slot = 0; slot < MAX_TASKS; slot++) {
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		const char *reason = unplanned[slot] ? reasons[slot] : "";
		if (task->unplanned != unplanned[slot] || strcmp(task->unplanned_reason, reason)) {
			task->unplanned = unplanned[slot];
			INDIGO_COPY_VALUE(task->unplanned_reason, reason);
			tasks_changed = true;
		}
	}
	PRIVATE_DATA->plan_changed = false;
	publish_plan(device, labels, states, items);
	if (tasks_changed) {
		update_task_state_property(device);
	}
	if (PRIVATE_DATA->reason_follows_plan) {
		set_next_run_reason(device);
	}
	update_current(device);
}

// REASON while the scheduler waits for the plan: its first task run that is not running, or that no task can run tonight; every new plan updates it until another reason replaces it
void set_next_run_reason(indigo_device *device) {
	int first = plan_first_task_run(device, PRIVATE_DATA->plan_run_count);
	if (first < 0) {
		set_reason(device, "no task can run tonight");
	} else {
		char reason[INDIGO_VALUE_SIZE];
		struct tm at;
		time_t start = PRIVATE_DATA->plan_runs[first].start;
		indigo_gmtime(&start, &at);
		snprintf(reason, sizeof(reason), "%s starts at %02d:%02d UTC, as planned", PRIVATE_DATA->tasks[PRIVATE_DATA->plan_slots[PRIVATE_DATA->plan_runs[first].task]].header.name, at.tm_hour, at.tm_min);
		set_reason(device, reason);
	}
	PRIVATE_DATA->reason_follows_plan = true;
}

// VISIBILITY at a decision: the plan's first task run starts at its planned time; returns the slot to start, or -1 with the reason while the plan waits
int select_planned(indigo_device *device, time_t now, const bool *candidates, int best) {
	// a planned run that is due starts when its task can start and no input of the plan changed, before the plan is computed again: a plan computed at its start or a second after it may move it later
	int due = plan_first_task_run(device, PRIVATE_DATA->plan_run_count);
	if (!PRIVATE_DATA->plan_changed && due >= 0 && now >= PRIVATE_DATA->plan_runs[due].start && candidates[PRIVATE_DATA->plan_slots[PRIVATE_DATA->plan_runs[due].task]]) {
		return PRIVATE_DATA->plan_slots[PRIVATE_DATA->plan_runs[due].task];
	}
	// a planned run that cannot start when it is due, for example after a missed start, is planned once more; without a startable plan the best task starts
	for (int attempt = 0; attempt < 2; attempt++) {
		if (PRIVATE_DATA->plan_dirty) {
			update_plan(device, now);
			PRIVATE_DATA->plan_dirty = false;
			PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
		}
		int first = plan_first_task_run(device, PRIVATE_DATA->plan_run_count);
		if (first < 0) {
			return best;
		}
		int slot = PRIVATE_DATA->plan_slots[PRIVATE_DATA->plan_runs[first].task];
		time_t start = PRIVATE_DATA->plan_runs[first].start;
		if (now < start) {
			set_next_run_reason(device);
			// the next check comes at the planned start, so the run starts on time
			double check = indigo_monotonic_time() + (double)(start - now);
			if (check < PRIVATE_DATA->next_check) {
				PRIVATE_DATA->next_check = check;
			}
			return -1;
		}
		if (candidates[slot]) {
			return slot;
		}
		PRIVATE_DATA->plan_dirty = true;
	}
	return best;
}

// the VISIBILITY plan stays while nothing changes and its first run starts after the running task or hook is expected to end
bool visibility_plan_valid(indigo_device *device, time_t now) {
	if (PRIVATE_DATA->plan_dirty || !visibility_plan_kept(device) || PRIVATE_DATA->plan_first_run == 0) {
		return false;
	}
	time_t from = now;
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current >= 0) {
		time_t end = PRIVATE_DATA->run_start + task_duration(PRIVATE_DATA->tasks + PRIVATE_DATA->current, NULL);
		if (end > from) {
			from = end;
		}
	}
	return PRIVATE_DATA->plan_first_run >= from;
}
