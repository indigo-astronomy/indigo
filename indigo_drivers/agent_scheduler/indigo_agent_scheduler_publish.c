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

/** INDIGO Scheduler agent, task properties, selectors, night plan and the views
 \file indigo_agent_scheduler_publish.c
 */

#include "indigo_agent_scheduler_internal.h"

// -------------------------------------------------------------------------------- Publication

// a message-less publication: the values are already in the property, the bus learns them at the end of the pass or, outside a pass, at once
static void publish(indigo_device *device, unsigned bits) {
	PRIVATE_DATA->publication.mask |= bits;
	if (!PRIVATE_DATA->publication.deferred) {
		publish_pending(device);
	}
}

// a task property defined, deleted or updated: a delete of a definition the bus has not seen drops it, a define carries the values of an update.
// The drop is defensive: no known path deletes a task property within the pass that defined it.
void publish_task_property(indigo_device *device, int slot, task_publish_bit bit) {
	unsigned char *pending = PRIVATE_DATA->publication.tasks + slot;
	switch (bit) {
		case TASK_PUBLISH_DELETE:
			*pending = *pending == TASK_PUBLISH_DEFINE ? 0 : TASK_PUBLISH_DELETE;
			break;
		case TASK_PUBLISH_DEFINE:
			*pending = (*pending & TASK_PUBLISH_DELETE) | TASK_PUBLISH_DEFINE;
			break;
		case TASK_PUBLISH_UPDATE:
			if (!(*pending & TASK_PUBLISH_DEFINE)) {
				*pending |= TASK_PUBLISH_UPDATE;
			}
			break;
	}
	publish(device, PUBLISH_TASKS);
}

static void publish_selector(indigo_device *device, indigo_property *property, unsigned define_bit, unsigned update_bit) {
	if (PRIVATE_DATA->publication.mask & define_bit) {
		indigo_delete_property(device, property, NULL);
		indigo_define_property(device, property, NULL);
	} else if (PRIVATE_DATA->publication.mask & update_bit) {
		indigo_update_property(device, property, NULL);
	}
}

// each pending property once, in the order of SCHEDULER.md "Publishing"; the task list is deleted and defined again only when a task was added or deleted, the run views are only updated
void publish_pending(indigo_device *device) {
	unsigned mask = PRIVATE_DATA->publication.mask;
	if (mask == 0) {
		return;
	}
	if (mask & PUBLISH_TASKS) {
		for (int slot = 0; slot < MAX_TASKS; slot++) {
			unsigned char pending = PRIVATE_DATA->publication.tasks[slot];
			indigo_property *property = PRIVATE_DATA->tasks[slot].property;
			PRIVATE_DATA->publication.tasks[slot] = 0;
			if (pending & TASK_PUBLISH_DELETE) {
				indigo_delete_property(device, property, NULL);
			}
			if (pending & TASK_PUBLISH_DEFINE) {
				indigo_define_property(device, property, NULL);
			} else if (pending & TASK_PUBLISH_UPDATE) {
				indigo_update_property(device, property, NULL);
			}
		}
	}
	if (mask & PUBLISH_TASK_LIST_DEFINE) {
		indigo_delete_property(device, TASKS_PROPERTY, NULL);
		indigo_define_property(device, TASKS_PROPERTY, NULL);
	} else if (mask & PUBLISH_TASK_LIST_UPDATE) {
		indigo_update_property(device, TASKS_PROPERTY, NULL);
	}
	if (mask & PUBLISH_STATE) {
		indigo_update_property(device, STATE_PROPERTY, NULL);
	}
	if (mask & PUBLISH_CURRENT) {
		indigo_update_property(device, CURRENT_PROPERTY, NULL);
	}
	if (mask & PUBLISH_TASK_PROGRESS) {
		indigo_update_property(device, TASK_PROGRESS_PROPERTY, NULL);
	}
	if (mask & PUBLISH_HISTORY) {
		indigo_update_property(device, HISTORY_PROPERTY, NULL);
	}
	if (mask & PUBLISH_PLAN) {
		indigo_update_property(device, PLAN_PROPERTY, NULL);
	}
	if (mask & PUBLISH_TIMELINE) {
		indigo_update_property(device, TIMELINE_PROPERTY, NULL);
	}
	if (mask & PUBLISH_PROJECTS_DEFINE) {
		indigo_delete_property(device, PROJECTS_PROPERTY, NULL);
		indigo_define_property(device, PROJECTS_PROPERTY, NULL);
	} else if (mask & PUBLISH_PROJECTS_UPDATE) {
		indigo_update_property(device, PROJECTS_PROPERTY, NULL);
	}
	for (int role = 0; role < ROLE_COUNT; role++) {
		publish_selector(device, AGENT_LIST_PROPERTY(role), PUBLISH_SELECTOR_DEFINE(role), PUBLISH_SELECTOR_UPDATE(role));
	}
	PRIVATE_DATA->publication.mask = 0;
}

// -------------------------------------------------------------------------------- Task properties

void define_task_property(indigo_device *device, int slot) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	indigo_property *property = task->property;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	INDIGO_COPY_VALUE(property->label, task->header.name);
	indigo_set_text_item_value(property->items, task->text);
	// a new or renamed text is Busy until its estimate arrives
	property->state = INDIGO_BUSY_STATE;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	publish_task_property(device, slot, TASK_PUBLISH_DEFINE);
}

// a new state of a task property: without a message it is published like any message-less update, at the end of a pass; with a message it is published at once and carries a pending update of the slot,
// unless the bus has not seen the definition yet, which then carries the state while the message is sent alone
void update_task_property_state(indigo_device *device, int slot, indigo_property_state state, const char *format, ...) {
	indigo_property *property = PRIVATE_DATA->tasks[slot].property;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	property->state = state;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (format == NULL) {
		publish_task_property(device, slot, TASK_PUBLISH_UPDATE);
		return;
	}
	char message[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(message, sizeof(message), format, args);
	va_end(args);
	unsigned char *pending = PRIVATE_DATA->publication.tasks + slot;
	if (*pending & TASK_PUBLISH_DEFINE) {
		indigo_send_message(device, NULL, "%s", message);
		return;
	}
	*pending &= ~TASK_PUBLISH_UPDATE;
	indigo_update_property(device, property, "%s", message);
}

const char *task_priority_text(indigo_device *device, scheduler_task *task, char *text, size_t size) {
	scheduler_model model;
	build_model(device, &model);
	return scheduler_task_priority_text(&model, task, text, size);
}

// the update with the message stays where the state changes; it carries the counters, which then owe the bus nothing more
void set_scheduler_state(indigo_device *device, indigo_property_state state, const char *message) {
	STATE_PROPERTY->state = state;
	indigo_update_property(device, STATE_PROPERTY, message);
	PRIVATE_DATA->publication.mask &= ~PUBLISH_STATE;
	// AGENT_START_PROCESS follows the scheduler; GRACEFUL_STOP of AGENT_ABORT_PROCESS shows a graceful stop on its way, an abort or a graceful stop ends when the scheduler has stopped
	publish_start_process(device);
	ABORT_PROCESS_GRACEFUL_STOP_ITEM->sw.value = graceful_stop_pending(device);
	if (!PRIVATE_DATA->started && ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_update_property(device, ABORT_PROCESS_PROPERTY, NULL);
}

// a graceful stop is on its way: only GRACEFUL_STOP requests a stop with Ok that is not the automatic stop; an abort or a failed hook requests it with Alert.
// AGENT_ABORT_PROCESS is Busy with GRACEFUL_STOP on while it is; the graceful stop ends with the stop of the scheduler, a START or an ABORT
bool graceful_stop_pending(indigo_device *device) {
	return PRIVATE_DATA->started && PRIVATE_DATA->stop_requested && !PRIVATE_DATA->automatic_stop && PRIVATE_DATA->stop_state == INDIGO_OK_STATE;
}

// an urgent task may preempt a running task that is not urgent: not once a stop is requested, which lets the run finish. process_running() and the plan share this condition; a pause only holds the preemption until the resume, so the plan keeps it
bool preemption_allowed(indigo_device *device) {
	return PRIVATE_DATA->started && !PRIVATE_DATA->stop_requested;
}

// like the other agents, AGENT_START_PROCESS is Busy with START on while the scheduler runs, also while a graceful stop is on its way;
// a stopped scheduler has START off and Ok, or Alert after an abort or a failure; an update that changes nothing is not sent
void publish_start_process(indigo_device *device) {
	START_PROCESS_START_ITEM->sw.value = PRIVATE_DATA->started;
	if (PRIVATE_DATA->started) {
		START_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
	} else {
		START_PROCESS_PROPERTY->state = STATE_PROPERTY->state == INDIGO_ALERT_STATE ? INDIGO_ALERT_STATE : INDIGO_OK_STATE;
	}
	indigo_update_property(device, START_PROCESS_PROPERTY, NULL);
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
		publish(device, PUBLISH_SELECTOR_DEFINE(role));
	} else if (changed) {
		publish(device, PUBLISH_SELECTOR_UPDATE(role));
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

// the quality of a run of the task from start to end in percent, -1 when it is not known
int run_quality(indigo_device *device, scheduler_task *task, time_t start, time_t end) {
	double quality = indigo_scheduler_run_quality(&PRIVATE_DATA->sky, task_target(task), &task->header, start, (int)(end - start));
	return quality < 0 ? -1 : (int)lround(quality);
}

// the TARGET column of a planned run of a task starting at start: @target, or the geocentric J2000 position of @orbit at the start, the position the target grid of the plan's limits is built from; empty without a target
static void planned_target(scheduler_task *task, time_t start, char *text, size_t size) {
	*text = 0;
	if (task->header.has_orbit) {
		scheduler_script_task position = { 0 };
		scheduler_orbit_script_target(&task->header, start, false, 0, 0, 0, &position);
		scheduler_target_text(position.ra, position.dec, text, size);
	} else if (task->header.has_target) {
		scheduler_target_text(task->header.ra, task->header.dec, text, size);
	}
}

// the planned records of a new plan, SCHEDULER_DATA_MODEL.md section 3: every run that is not running, with the run number it gets when it is the next run of its task to start, the expected quality and the target with its type; the running run is the running record
static void plan_records(indigo_device *device, int runs) {
	double longitude = site_longitude(device);
	int taken[MAX_TASKS] = { 0 };
	scheduler_records_clear_planned(&PRIVATE_DATA->records);
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current >= 0 && PRIVATE_DATA->records.running_valid) {
		// the running run ends at the start of an urgent task when that comes first
		PRIVATE_DATA->records.running.end = planned_run_end(device);
	}
	for (int i = 0; i < runs; i++) {
		scheduler_plan_run *run = PRIVATE_DATA->plan_runs + i;
		if (run->running) {
			continue;
		}
		int slot = run->task >= 0 ? PRIVATE_DATA->plan_slots[run->task] : PRIVATE_DATA->plan_hook_slots[run->hook];
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		scheduler_record record;
		char priority[SCHEDULER_PRIORITY_SIZE], text[SCHEDULER_PRIORITY_SIZE];
		const char *reason = "";
		memset(&record, 0, sizeof(record));
		record.task = task->id;
		record.number = task->next_run + taken[slot]++;
		record.start = run->start;
		record.end = run->end;
		record.state = RECORD_PLANNED;
		record.quality = -1;
		if (run->task >= 0) {
			record.kind = is_urgent(task) ? RECORD_KIND_URGENT : RECORD_KIND_TASK;
			snprintf(priority, sizeof(priority), "%s", task_priority_text(device, task, text, sizeof(text)));
			// the successful runs before this one
			record.done = run->run - 1;
			record.repeat = task->header.repeat;
			record.quality = run_quality(device, task, run->start, run->end);
			record.target_type = indigo_scheduler_header_target_type(&task->header);
			planned_target(task, run->start, record.target, sizeof(record.target));
			if (indigo_scheduler_run_flips(&PRIVATE_DATA->sky, task_target(task), &task->header, run->start, PRIVATE_DATA->plan_tasks[run->task].duration, &PRIVATE_DATA->plan_flip)) {
				reason = "meridian flip";
			}
		} else {
			record.kind = RECORD_KIND_HOOK;
			snprintf(priority, sizeof(priority), "hook %s", PRIVATE_DATA->plan_hook_names[run->hook]);
		}
		scheduler_night_date(record.start, longitude, record.night, sizeof(record.night));
		scheduler_record_set_text(&record, task->header.name, priority, reason);
		scheduler_records_add_planned(&PRIVATE_DATA->records, &record);
	}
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
				previous[result].start = PRIVATE_DATA->due.plan_changed ? 0 : PRIVATE_DATA->visibility_starts[k];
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

// why a task that could start is not in the plan because of the urgent runs planned: each of its starts would be interrupted by one of them, the first one is returned; -1 when a run fits between them, so other runs took its time
static int plan_interrupting_run(indigo_device *device, int i, int runs, time_t start, time_t end) {
	scheduler_plan_task *task = PRIVATE_DATA->plan_tasks + i;
	int result = -1;
	for (int k = 0; k < runs; k++) {
		const scheduler_plan_run *run = PRIVATE_DATA->plan_runs + k;
		if (run->task < 0 || run->end <= start || !is_urgent(PRIVATE_DATA->tasks + PRIVATE_DATA->plan_slots[run->task])) {
			continue;
		}
		if (!indigo_scheduler_run_interrupted(start, task->duration, run->start)) {
			break;
		}
		if (result < 0 && run->start > start) {
			result = k;
		}
		start = indigo_scheduler_points_next(&PRIVATE_DATA->sky, task->points, task->header, run->end, task->duration, end, NULL);
		if (start == 0) {
			return result;
		}
	}
	return -1;
}

// the forecast of the rest of the night: the runs the scheduler would make if every run took its duration and succeeded
void update_plan(indigo_device *device, time_t now) {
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
	scheduler_model model;
	build_model(device, &model);
	// the task list shows the waiting reasons as of the plan, also while a task runs or the scheduler is stopped; the selection evaluates them again
	scheduler_refresh_waiting(&model, now);
	int count = scheduler_plan_input(&model, now, hold_end, PRIVATE_DATA->plan_tasks, PRIVATE_DATA->plan_slots);
	// the plan follows a change of the measured sky conditions once the new verdict has lasted CONDITIONS_HOLD, see scheduler_track_conditions()
	for (int i = 0; i < count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->plan_slots[i];
		task->conditions.planned_failing = task->conditions.failing;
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
	plan_records(device, runs);
	// the NIGHT item: the scheduler's night the plan was made for and the end of the plan
	PRIVATE_DATA->plan_night_start = night != NULL && night->start_known ? night->start : 0;
	PRIVATE_DATA->plan_night_end = night != NULL && night->end_known ? night->end : 0;
	PRIVATE_DATA->plan_end = end;
	scheduler_night_date(PRIVATE_DATA->plan_night_start > 0 ? PRIVATE_DATA->plan_night_start : now, site_longitude(device), PRIVATE_DATA->plan_night_date, sizeof(PRIVATE_DATA->plan_night_date));
	bool planned[MAX_TASKS] = { false };
	for (int i = 0; i < runs; i++) {
		if (PRIVATE_DATA->plan_runs[i].task >= 0) {
			planned[PRIVATE_DATA->plan_runs[i].task] = true;
		}
	}
	// the plan lists only the planned runs, a task that could run without a run in it has the flag unplanned in the task list with the reason
	bool unplanned[MAX_TASKS] = { false };
	const char *reasons[MAX_TASKS] = { NULL };
	int interrupted[MAX_TASKS];
	// the accounting reasons, formatted below: 1 the quota of the project is taken by the planned runs, 2 the semester ends before the run can finish
	unsigned char account_reasons[MAX_TASKS] = { 0 };
	// where the run limit cut the plan off, 0 when it did not
	time_t cut = indigo_scheduler_plan_cut(PRIVATE_DATA->plan_runs, runs, MAX_PLAN_RUNS, end);
	for (int i = 0; i < count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->plan_slots[i];
		interrupted[PRIVATE_DATA->plan_slots[i]] = -1;
		if (planned[i] || !PRIVATE_DATA->plan_tasks[i].selectable || task->state == TASK_RUNNING) {
			continue;
		}
		if (PRIVATE_DATA->plan_tasks[i].conditions_blocked) {
			// the measured sky conditions as they are now keep the task out of the plan; they fail now, so the track has the reason
			unplanned[PRIVATE_DATA->plan_slots[i]] = true;
			reasons[PRIVATE_DATA->plan_slots[i]] = task->conditions.reason;
			continue;
		}
		if (indigo_scheduler_plan_account_full(PRIVATE_DATA->plan_tasks, count, PRIVATE_DATA->plan_runs, runs, i, STRATEGY_VISIBILITY_ITEM->sw.value)) {
			unplanned[PRIVATE_DATA->plan_slots[i]] = true;
			account_reasons[PRIVATE_DATA->plan_slots[i]] = 1;
			continue;
		}
		time_t from = PRIVATE_DATA->plan_tasks[i].available_from > now ? PRIVATE_DATA->plan_tasks[i].available_from : now;
		const char *reason = NULL;
		time_t start = indigo_scheduler_points_next(&PRIVATE_DATA->sky, task_points(task), &task->header, from, PRIVATE_DATA->plan_tasks[i].duration, end, &reason);
		time_t latest_end = PRIVATE_DATA->plan_tasks[i].latest_end;
		if (latest_end > 0 && (start > 0 ? start : from) + PRIVATE_DATA->plan_tasks[i].duration > latest_end) {
			unplanned[PRIVATE_DATA->plan_slots[i]] = true;
			account_reasons[PRIVATE_DATA->plan_slots[i]] = 2;
			continue;
		}
		if (start > 0 && cut > 0 && indigo_scheduler_points_next(&PRIVATE_DATA->sky, task_points(task), &task->header, from > cut ? from : cut, PRIVATE_DATA->plan_tasks[i].duration, end, NULL) > 0) {
			// the task could run after the plan ended at its run limit
			reason = PLAN_FULL_REASON;
		} else if (start > 0 || reason == NULL) {
			reason = "no time left tonight";
			if (start > 0 && !is_urgent(task)) {
				interrupted[PRIVATE_DATA->plan_slots[i]] = plan_interrupting_run(device, i, runs, start, end);
			}
		}
		unplanned[PRIVATE_DATA->plan_slots[i]] = true;
		reasons[PRIVATE_DATA->plan_slots[i]] = reason;
	}
	for (int slot = 0; slot < MAX_TASKS; slot++) {
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		task->unplanned = unplanned[slot];
		INDIGO_COPY_VALUE(task->unplanned_reason, unplanned[slot] && reasons[slot] != NULL ? reasons[slot] : "");
		if (unplanned[slot] && account_reasons[slot] == 1) {
			int account = scheduler_accounting_resolve(&PRIVATE_DATA->accounting, task);
			snprintf(task->unplanned_reason, sizeof(task->unplanned_reason), "the quota of project '%s' is taken by the planned runs", account > 0 ? PRIVATE_DATA->accounting.projects[account - 1].name : task->header.project);
		} else if (unplanned[slot] && account_reasons[slot] == 2) {
			char iso[SCHEDULER_ISO_SIZE];
			scheduler_time_to_iso(PRIVATE_DATA->accounting.end, iso, sizeof(iso));
			if (PRIVATE_DATA->accounting.next_set) {
				char next[SCHEDULER_ISO_SIZE];
				scheduler_time_to_iso(PRIVATE_DATA->accounting.next_start, next, sizeof(next));
				snprintf(task->unplanned_reason, sizeof(task->unplanned_reason), "semester ends at %s, before the run can finish; semester '%s' follows at %s", iso, PRIVATE_DATA->accounting.next_name, next);
			} else {
				snprintf(task->unplanned_reason, sizeof(task->unplanned_reason), "semester ends at %s, before the run can finish", iso);
			}
		}
		if (unplanned[slot] && interrupted[slot] >= 0) {
			const scheduler_plan_run *run = PRIVATE_DATA->plan_runs + interrupted[slot];
			scheduler_interrupted_reason(PRIVATE_DATA->tasks[PRIVATE_DATA->plan_slots[run->task]].header.name, run->start, task->unplanned_reason, sizeof(task->unplanned_reason));
		}
	}
	PRIVATE_DATA->due.plan_changed = false;
	if (PRIVATE_DATA->reason_follows_plan) {
		set_next_run_reason(device);
	}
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

// the next check comes at a start still to come, so the run starts on time; the time is known in whole seconds, so the passes of the last second before it check too
void check_at_start(indigo_device *device, time_t now, time_t start) {
	double check = indigo_monotonic_time() + (double)(start - now) - 1;
	if (check < PRIVATE_DATA->due.next_check) {
		PRIVATE_DATA->due.next_check = check;
	}
}

// VISIBILITY at a decision: the plan's first task run starts at its planned time; returns the slot to start, or -1 with the reason while the plan waits
int select_planned(indigo_device *device, time_t now, const bool *candidates, int best) {
	// a planned run that is due starts when its task can start and no input of the plan changed, before the plan is computed again: a plan computed at its start or a second after it may move it later
	int due = plan_first_task_run(device, PRIVATE_DATA->plan_run_count);
	if (!PRIVATE_DATA->due.plan_changed && due >= 0 && now >= PRIVATE_DATA->plan_runs[due].start && candidates[PRIVATE_DATA->plan_slots[PRIVATE_DATA->plan_runs[due].task]]) {
		return PRIVATE_DATA->plan_slots[PRIVATE_DATA->plan_runs[due].task];
	}
	// a planned run that cannot start when it is due, for example after a missed start, is planned once more; without a startable plan the best task starts
	for (int attempt = 0; attempt < 2; attempt++) {
		if (PRIVATE_DATA->due.plan_dirty) {
			plan_now(device, now);
		}
		int first = plan_first_task_run(device, PRIVATE_DATA->plan_run_count);
		if (first < 0) {
			return best;
		}
		int slot = PRIVATE_DATA->plan_slots[PRIVATE_DATA->plan_runs[first].task];
		time_t start = PRIVATE_DATA->plan_runs[first].start;
		if (now < start) {
			set_next_run_reason(device);
			check_at_start(device, now, start);
			return -1;
		}
		if (candidates[slot]) {
			return slot;
		}
		PRIVATE_DATA->due.plan_dirty = true;
	}
	return best;
}

// the expected end of the running task or hook: after its duration, or at the start of an urgent task when the last plan has it interrupted
time_t planned_run_end(indigo_device *device) {
	time_t end = PRIVATE_DATA->run_start + task_duration(PRIVATE_DATA->tasks + PRIVATE_DATA->current, NULL);
	for (int i = 0; i < PRIVATE_DATA->plan_run_count; i++) {
		const scheduler_plan_run *run = PRIVATE_DATA->plan_runs + i;
		if (run->running && run->task >= 0 && PRIVATE_DATA->kind == RUN_TASK && PRIVATE_DATA->plan_slots[run->task] == PRIVATE_DATA->current && run->end < end) {
			end = run->end;
		}
	}
	return end;
}

// the VISIBILITY plan stays while nothing changes and its first run starts after the running task or hook is expected to end
bool visibility_plan_valid(indigo_device *device, time_t now) {
	if (PRIVATE_DATA->due.plan_dirty || !visibility_plan_kept(device) || PRIVATE_DATA->plan_first_run == 0) {
		return false;
	}
	time_t from = now;
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current >= 0) {
		time_t end = planned_run_end(device);
		if (end > from) {
			from = end;
		}
	}
	return PRIVATE_DATA->plan_first_run >= from;
}

// -------------------------------------------------------------------------------- Views

// a text item set to a new value; returns whether the value changed
static bool set_view_text(indigo_device *device, indigo_item *item, const char *text) {
	if (!strcmp(indigo_get_text_item_value(item), text)) {
		return false;
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_set_text_item_value(item, text);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	return true;
}

// AGENT_SCHEDULER_TASKS, SCHEDULER_DATA_MODEL.md section 5.1: a row per task in task ID order, item named by the task ID; defined again only when the IDs change, on an add or a delete, otherwise updated in place. The rows are built first, the items are then changed in one section under property_mutex, so a client enumeration copies either the old or the new list
static void build_task_list(indigo_device *device, const scheduler_model *model) {
	int count = PRIVATE_DATA->slot_count;
	bool redefine = PRIVATE_DATA->listed_id_count != count;
	for (int i = 0; i < count && !redefine; i++) {
		redefine = PRIVATE_DATA->listed_ids[i] != PRIVATE_DATA->tasks[PRIVATE_DATA->slots[i]].id;
	}
	indigo_property_state state = scheduler_tasks_state(model);
	// the PROJECT column is shown while the accounting is on
	const char *header = model->accounting != NULL ? SCHEDULER_TASKS_ACCOUNTING_HEADER : SCHEDULER_TASKS_HEADER;
	bool changed = TASKS_PROPERTY->state != state || strcmp(indigo_get_text_item_value(TASKS_HEADER_ITEM), header);
	char (*rows)[SCHEDULER_ROW_SIZE] = indigo_safe_malloc((size_t)(count + 1) * SCHEDULER_ROW_SIZE);
	for (int i = 0; i < count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
		char next[SCHEDULER_ISO_SIZE] = "", last[64] = "", id[32];
		const scheduler_record *planned = scheduler_records_next(&PRIVATE_DATA->records, task->id);
		const scheduler_record *finished = scheduler_records_last(&PRIVATE_DATA->records, task->id);
		if (planned != NULL) {
			scheduler_time_to_iso(planned->start, next, sizeof(next));
		}
		if (finished != NULL) {
			scheduler_record_id(finished, id, sizeof(id));
			snprintf(last, sizeof(last), "%s %s", id, scheduler_record_state_names[finished->state]);
		}
		scheduler_task_row(model, task, next, last, rows[i], SCHEDULER_ROW_SIZE);
		if (!redefine && !changed && strcmp(indigo_get_text_item_value(TASKS_PROPERTY->items + 1 + i), rows[i])) {
			changed = true;
		}
	}
	if (redefine || changed) {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		if (strcmp(indigo_get_text_item_value(TASKS_HEADER_ITEM), header)) {
			indigo_set_text_item_value(TASKS_HEADER_ITEM, header);
		}
		for (int i = 0; i < count; i++) {
			indigo_item *item = TASKS_PROPERTY->items + 1 + i;
			int id = PRIVATE_DATA->tasks[PRIVATE_DATA->slots[i]].id;
			if (redefine) {
				char name[INDIGO_NAME_SIZE], label[INDIGO_NAME_SIZE];
				snprintf(name, sizeof(name), AGENT_SCHEDULER_TASKS_ITEM_NAME, id);
				snprintf(label, sizeof(label), "#%d", id);
				INDIGO_COPY_NAME(item->name, name);
				INDIGO_COPY_VALUE(item->label, label);
				PRIVATE_DATA->listed_ids[i] = id;
			}
			if (strcmp(indigo_get_text_item_value(item), rows[i])) {
				indigo_set_text_item_value(item, rows[i]);
			}
		}
		if (redefine) {
			// the items no longer listed release their long values
			for (int i = count; i < PRIVATE_DATA->listed_id_count; i++) {
				indigo_set_text_item_value(TASKS_PROPERTY->items + 1 + i, "");
			}
			TASKS_PROPERTY->count = 1 + count;
			PRIVATE_DATA->listed_id_count = count;
		}
		TASKS_PROPERTY->state = state;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		publish(device, redefine ? PUBLISH_TASK_LIST_DEFINE : PUBLISH_TASK_LIST_UPDATE);
	}
	free(rows);
}

static void update_counters(indigo_device *device) {
	int done = 0, failed = 0;
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
		if (task->state == TASK_DONE) {
			done++;
		} else if (task->state == TASK_FAILED || task->state == TASK_EXPIRED) {
			failed++;
		}
	}
	if (STATE_DONE_ITEM->number.value != done || STATE_FAILED_ITEM->number.value != failed || STATE_URGENT_DONE_ITEM->number.value != PRIVATE_DATA->urgent_done || STATE_URGENT_FAILED_ITEM->number.value != PRIVATE_DATA->urgent_failed || STATE_TOTAL_ITEM->number.value != PRIVATE_DATA->slot_count) {
		STATE_DONE_ITEM->number.value = done;
		STATE_FAILED_ITEM->number.value = failed;
		STATE_URGENT_DONE_ITEM->number.value = PRIVATE_DATA->urgent_done;
		STATE_URGENT_FAILED_ITEM->number.value = PRIVATE_DATA->urgent_failed;
		STATE_TOTAL_ITEM->number.value = PRIVATE_DATA->slot_count;
		publish(device, PUBLISH_STATE);
	}
}

// CURRENT names the running run by its ID and the task name, "#42.2 Orion Nebula"; STATE is derived from the process state, the pause, the run in progress, the Scripting Agent as observed and the standby, which change only in a request or a pass, each followed by this update
static void update_current(indigo_device *device) {
	char current[INDIGO_VALUE_SIZE] = "";
	if (PRIVATE_DATA->records.running_valid && PRIVATE_DATA->phase != RUN_IDLE) {
		char id[32];
		scheduler_record_id(&PRIVATE_DATA->records.running, id, sizeof(id));
		snprintf(current, sizeof(current), "%s %s", id, PRIVATE_DATA->records.running.name);
	}
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool scripting_ready = observed->scripting_present && observed->sequencer_present;
	pthread_mutex_unlock(&observed->mutex);
	const char *state = scheduler_current_state_names[scheduler_current_state_of(process_state(device), PRIVATE_DATA->paused, PRIVATE_DATA->phase, PRIVATE_DATA->kind, scripting_ready, PRIVATE_DATA->standby)];
	if (strcmp(indigo_get_text_item_value(CURRENT_CURRENT_ITEM), current) || strcmp(indigo_get_text_item_value(CURRENT_REASON_ITEM), PRIVATE_DATA->reason) || strcmp(indigo_get_text_item_value(CURRENT_STATE_ITEM), state)) {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		indigo_set_text_item_value(CURRENT_CURRENT_ITEM, current);
		indigo_set_text_item_value(CURRENT_REASON_ITEM, PRIVATE_DATA->reason);
		indigo_set_text_item_value(CURRENT_STATE_ITEM, state);
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		publish(device, PUBLISH_CURRENT);
	}
}

// SCHEDULER.md "Progress": Busy with the time since the start of the running task or hook, without its pauses, in whole percent of its expected duration, at most 99; Ok with 0 when nothing runs; published only when the percent or the state changes
static void update_task_progress(indigo_device *device, time_t now) {
	indigo_property_state state = INDIGO_OK_STATE;
	double progress = 0;
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current >= 0) {
		state = INDIGO_BUSY_STATE;
		time_t paused = PRIVATE_DATA->run_paused + (PRIVATE_DATA->run_pause_start != 0 ? now - PRIVATE_DATA->run_pause_start : 0);
		double elapsed = fmax(0, (double)(now - PRIVATE_DATA->run_start - paused));
		progress = fmin(99, floor(100 * elapsed / task_duration(PRIVATE_DATA->tasks + PRIVATE_DATA->current, NULL)));
	}
	if (TASK_PROGRESS_PROPERTY->state != state || TASK_PROGRESS_PROGRESS_ITEM->number.value != progress) {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		TASK_PROGRESS_PROPERTY->state = state;
		TASK_PROGRESS_PROGRESS_ITEM->number.value = progress;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		publish(device, PUBLISH_TASK_PROGRESS);
	}
}

// the NIGHT item of the plan: "<night date> | dusk <time> | dawn <time> | plan end <time>", a time not known is "-"; empty before the first plan
static void plan_night_text(indigo_device *device, char *text, size_t size) {
	char start[SCHEDULER_ISO_SIZE] = "-", end[SCHEDULER_ISO_SIZE] = "-", plan_end[SCHEDULER_ISO_SIZE];
	if (PRIVATE_DATA->plan_end == 0) {
		*text = 0;
		return;
	}
	if (PRIVATE_DATA->plan_night_start > 0) {
		scheduler_time_to_iso(PRIVATE_DATA->plan_night_start, start, sizeof(start));
	}
	if (PRIVATE_DATA->plan_night_end > 0) {
		scheduler_time_to_iso(PRIVATE_DATA->plan_night_end, end, sizeof(end));
	}
	scheduler_time_to_iso(PRIVATE_DATA->plan_end, plan_end, sizeof(plan_end));
	snprintf(text, size, "%s | dusk %s | dawn %s | plan end %s", PRIVATE_DATA->plan_night_date, start, end, plan_end);
}

// AGENT_SCHEDULER_PROJECTS, SCHEDULER.md "Project time accounting": a row per project sorted by name with the time planned for it in the latest plan, the running run included, and its tasks; defined again only when the set of projects changes, always Ok
static void build_projects(indigo_device *device, const scheduler_model *model) {
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	int order[SCHEDULER_MAX_PROJECTS];
	// the projects and, while a next semester is queued, the next-only projects
	int count = scheduler_accounting_listing(acc, order);
	long long planned[SCHEDULER_MAX_PROJECTS] = { 0 };
	int tasks[SCHEDULER_MAX_PROJECTS] = { 0 }, next_tasks[SCHEDULER_MAX_PROJECTS] = { 0 };
	int replaced, continued, expired, added;
	scheduler_accounting_next_counts(acc, &replaced, &continued, &expired, &added);
	for (int i = 0; i < PRIVATE_DATA->plan_run_count; i++) {
		const scheduler_plan_run *run = PRIVATE_DATA->plan_runs + i;
		if (run->task < 0) {
			continue;
		}
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->plan_slots[run->task];
		int account = task->used ? scheduler_accounting_resolve(acc, task) : 0;
		if (account > 0) {
			planned[account - 1] += run->end - run->start;
		}
	}
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
		int account = scheduler_accounting_resolve(acc, task);
		if (scheduler_is_hook(model, task)) {
			continue;
		}
		if (account > 0) {
			tasks[account - 1]++;
		} else if (added > 0 && *task->header.project) {
			int next = scheduler_accounting_find_next(acc, task->header.project);
			if (next >= 0) {
				next_tasks[next]++;
			}
		}
	}
	bool redefine = PRIVATE_DATA->projects_listed != acc->generation;
	bool changed = redefine;
	char (*rows)[SCHEDULER_ROW_SIZE] = indigo_safe_malloc((size_t)(count + 1) * SCHEDULER_ROW_SIZE);
	for (int i = 0; i < count; i++) {
		if (order[i] >= 0) {
			scheduler_accounting_row(acc, order[i], planned[order[i]], tasks[order[i]], rows[i], SCHEDULER_ROW_SIZE);
		} else {
			scheduler_accounting_next_row(acc, -1 - order[i], next_tasks[-1 - order[i]], rows[i], SCHEDULER_ROW_SIZE);
		}
		if (!changed && strcmp(indigo_get_text_item_value(PROJECTS_PROPERTY->items + 1 + i), rows[i])) {
			changed = true;
		}
	}
	if (changed) {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		for (int i = 0; i < count; i++) {
			indigo_item *item = PROJECTS_PROPERTY->items + 1 + i;
			if (redefine) {
				INDIGO_COPY_VALUE(item->label, order[i] >= 0 ? acc->projects[order[i]].name : acc->next_quotas[-1 - order[i]].name);
			}
			if (strcmp(indigo_get_text_item_value(item), rows[i])) {
				indigo_set_text_item_value(item, rows[i]);
			}
		}
		if (redefine) {
			for (int i = count; i < PROJECTS_PROPERTY->count - 1; i++) {
				indigo_set_text_item_value(PROJECTS_PROPERTY->items + 1 + i, "");
			}
			PROJECTS_PROPERTY->count = 1 + count;
			// the queue is set or cancelled with a new generation, the header follows it
			indigo_set_text_item_value(PROJECTS_HEADER_ITEM, acc->next_set ? SCHEDULER_PROJECTS_NEXT_HEADER : SCHEDULER_PROJECTS_HEADER);
			PRIVATE_DATA->projects_listed = acc->generation;
		}
		PROJECTS_PROPERTY->state = INDIGO_OK_STATE;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		// the first definition at the attach already shows the empty table
		if (redefine && PRIVATE_DATA->projects_listed == 1 && count == 0) {
			free(rows);
			return;
		}
		publish(device, redefine ? PUBLISH_PROJECTS_DEFINE : PUBLISH_PROJECTS_UPDATE);
	}
	free(rows);
}

// SCHEDULER_DATA_MODEL.md section 3: the only writer of the view texts, at the end of every pass. The task list comes from the task table, the history, the plan and the timeline from the record store, so a run has the same values in every view; a view is published only when it changed, in the order of publish_pending(). The run views are built again only when the store changed, the HOURS window changed or a record can have left it, otherwise their texts would be the same
void publish_views(indigo_device *device, time_t now) {
	// AGENT_SCHEDULER_HOOKS follows the tasks only when a task was added, deleted or renamed or the hooks were restored
	if (PRIVATE_DATA->hooks_dirty) {
		check_hooks(device);
	}
	scheduler_model model;
	build_model(device, &model);
	build_task_list(device, &model);
	update_counters(device);
	update_current(device);
	update_task_progress(device, now);
	char night[INDIGO_VALUE_SIZE];
	plan_night_text(device, night, sizeof(night));
	if (set_view_text(device, PLAN_NIGHT_ITEM, night)) {
		publish(device, PUBLISH_PLAN);
	}
	double hours = TIMELINE_HISTORY_WINDOW_HOURS_ITEM->number.value;
	scheduler_views_built *built = &PRIVATE_DATA->views_built;
	bool store_changed = !built->valid || built->generation != PRIVATE_DATA->records.generation;
	// a clock set back can bring a record back into the window
	bool window_changed = !built->valid || built->hours != hours || now < built->timeline_time || (built->timeline_expiry != 0 && now >= built->timeline_expiry);
	if (store_changed) {
		bool accounting = PRIVATE_DATA->accounting.enabled;
		bool header = set_view_text(device, HISTORY_HEADER_ITEM, accounting ? SCHEDULER_RECORD_ACCOUNTING_HEADER : SCHEDULER_RECORD_HEADER);
		char *text = scheduler_records_text_mode(&PRIVATE_DATA->records, accounting);
		if (set_view_text(device, HISTORY_ENTRIES_ITEM, text) || header) {
			publish(device, PUBLISH_HISTORY);
		}
		free(text);
		text = scheduler_records_plan_text(&PRIVATE_DATA->records);
		if (set_view_text(device, PLAN_ENTRIES_ITEM, text)) {
			publish(device, PUBLISH_PLAN);
		}
		free(text);
	}
	if (store_changed || window_changed) {
		char *text = scheduler_records_timeline_text(&PRIVATE_DATA->records, now, hours);
		if (set_view_text(device, TIMELINE_ENTRIES_ITEM, text)) {
			publish(device, PUBLISH_TIMELINE);
		}
		free(text);
		built->timeline_expiry = scheduler_records_timeline_expiry(&PRIVATE_DATA->records, now, hours);
		built->timeline_time = now;
	}
	built->valid = true;
	built->generation = PRIVATE_DATA->records.generation;
	built->hours = hours;
	build_projects(device, &model);
}
