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

/** INDIGO Scheduler agent, task store and request handlers
 \file indigo_agent_scheduler_commands.c
 */

#include "indigo_agent_scheduler_internal.h"

// -------------------------------------------------------------------------------- Task store

// the global altitude limits of the settings, applied by the sky checks of every task with @target
void set_altitude_limits(indigo_device *device) {
	PRIVATE_DATA->sky.min_altitude = SETTINGS_MIN_ALTITUDE_ITEM->number.value;
	PRIVATE_DATA->sky.max_altitude = SETTINGS_MAX_ALTITUDE_ITEM->number.value;
}

// marks a task whose target can never stand within the altitude limits, told only when it becomes unreachable or its reason changes; a hook ignores the sky checks and is never marked
static void update_reachability(indigo_device *device, scheduler_task *task) {
	static const char *prefixes[] = { "", "", "the target ", "the target ", "the target is " };
	char reason[INDIGO_VALUE_SIZE] = "";
	scheduler_reachability reachability = is_hook(device, task) ? SCHEDULER_REACHABLE : indigo_scheduler_reachability(&PRIVATE_DATA->sky, &task->header, reason, sizeof(reason));
	if (strcmp(reason, task->unreachable)) {
		if (reachability != SCHEDULER_REACHABLE) {
			indigo_send_message(device, NULL, "Task '%s' can never run: %s%s", task->header.name, prefixes[reachability], reason);
		}
		INDIGO_COPY_VALUE(task->unreachable, reason);
		PRIVATE_DATA->dirty = true;
	}
}

// the target grid, the table of failing points and the reachability of a task
void build_target(indigo_device *device, scheduler_task *task) {
	if (task->header.has_target && PRIVATE_DATA->sky.valid) {
		indigo_scheduler_target_build(&PRIVATE_DATA->sky, &task->header, &task->target);
	} else {
		task->target.valid = false;
	}
	indigo_scheduler_points_build(&PRIVATE_DATA->sky, &task->target, &task->header, &task->points);
	update_reachability(device, task);
	PRIVATE_DATA->plan_dirty = true;
}

static int create_task(indigo_device *device, const char *text, scheduler_header *header, bool stored) {
	int slot = -1;
	for (int i = 0; i < MAX_TASKS; i++) {
		if (!PRIVATE_DATA->tasks[i].used) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		return -1;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	indigo_property *property = task->property;
	memset(task, 0, sizeof(*task));
	task->property = property;
	task->used = true;
	task->stored = stored;
	task->text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
	task->header = *header;
	task->state = TASK_QUEUED;
	task->urgent_order = ++PRIVATE_DATA->urgent_counter;
	task->estimate_needed = true;
	build_target(device, task);
	PRIVATE_DATA->order[PRIVATE_DATA->order_count++] = slot;
	if (stored) {
		define_task_property(device, slot);
	}
	return slot;
}

void remove_task(indigo_device *device, int slot) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	if (task->stored) {
		indigo_delete_property(device, task->property, NULL);
	}
	free(task->text);
	free(task->pending_text);
	indigo_property *property = task->property;
	memset(task, 0, sizeof(*task));
	task->property = property;
	int index = order_index(device, slot);
	if (index >= 0) {
		memmove(PRIVATE_DATA->order + index, PRIVATE_DATA->order + index + 1, (PRIVATE_DATA->order_count - index - 1) * sizeof(int));
		PRIVATE_DATA->order_count--;
	}
	if (PRIVATE_DATA->estimate_slot == slot) {
		PRIVATE_DATA->estimate_slot = -1;
	}
}

void replace_text(indigo_device *device, int slot, const char *text, scheduler_header *header) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	bool renamed = strcmp(task->header.name, header->name) != 0;
	free(task->text);
	task->text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
	task->header = *header;
	// the measured and estimated durations belong to the old text
	task->measured = 0;
	task->estimated = false;
	task->estimate_needed = true;
	task->script_error = false;
	// an edited task that still cannot run is told again
	task->unreachable[0] = 0;
	// the new text waits for its estimate as QUEUED, its constraints are checked at the next selection
	if (task->state == TASK_WAITING) {
		task->state = TASK_QUEUED;
	}
	task->waiting_reason[0] = 0;
	// a result of the old text is ignored
	if (PRIVATE_DATA->estimate_slot == slot) {
		PRIVATE_DATA->estimate_slot = -1;
	}
	build_target(device, task);
	if (renamed) {
		indigo_delete_property(device, task->property, NULL);
		define_task_property(device, slot);
	} else {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		indigo_set_text_item_value(task->property->items, task->text);
		task->property->state = INDIGO_OK_STATE;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		indigo_update_property(device, task->property, NULL);
	}
}

// -------------------------------------------------------------------------------- Commands

static void reject(indigo_device *device, indigo_property *property, const char *format, ...) {
	char message[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(message, sizeof(message), format, args);
	va_end(args);
	property->state = INDIGO_ALERT_STATE;
	indigo_update_property(device, property, "%s", message);
}

// the observed state of a replaced agent is forgotten as if the old one had been deleted, and the bus is enumerated again to learn the new one
static void apply_agent_changes(indigo_device *device, const bool *changed) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	for (int role = 0; role < ROLE_COUNT; role++) {
		if (changed[role]) {
			INDIGO_COPY_NAME(observed->agents[role], agent_name(device, (agent_role)role));
		}
	}
	if (changed[ROLE_SCRIPTING]) {
		observed->scripting_present = false;
		observed->sequencer_present = false;
		observed->library_token = 0;
		observed->sequence_state = INDIGO_IDLE_STATE;
		observed->owner_defined = false;
		memset(observed->owner, 0, sizeof(observed->owner));
		observed->owner_script_count = 0;
		observed->agents_busy &= ~AGENT_SOLVER_BUSY;
		if (observed->flip_enabled) {
			observed->flip_enabled = false;
			observed->flip_generation++;
		}
	}
	if (changed[ROLE_IMAGER]) {
		observed->imager_known = false;
		observed->agents_busy &= ~AGENT_IMAGER_BUSY;
	}
	if (changed[ROLE_MOUNT]) {
		observed->site_known = false;
		observed->agents_busy &= ~AGENT_MOUNT_BUSY;
	}
	if (changed[ROLE_GUIDER]) {
		observed->agents_busy &= ~AGENT_GUIDER_BUSY;
	}
	if (changed[ROLE_AUX]) {
		observed->safety_defined = false;
		observed->safety_light = INDIGO_IDLE_STATE;
		observed->safety_seen = false;
	}
	if (changed[ROLE_SOLVER]) {
		observed->agents_busy &= ~AGENT_SOLVER_BUSY;
	}
	pthread_mutex_unlock(&observed->mutex);
	if (changed[ROLE_SCRIPTING]) {
		PRIVATE_DATA->library_sent = 0;
	}
	if (changed[ROLE_IMAGER]) {
		PRIVATE_DATA->original_valid = false;
	}
	if (agent_client != NULL) {
		indigo_property all_properties;
		memset(&all_properties, 0, sizeof(all_properties));
		indigo_enumerate_properties(agent_client, &all_properties);
	}
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

// a change of AGENT_SCHEDULER_AGENTS, typed or made by a selector, which is answered with Alert when the change is refused; nothing is applied then
static bool change_agents(indigo_device *device, indigo_property *request, bool config_reader, indigo_property *selector) {
	indigo_property *answer = selector != NULL ? selector : AGENTS_PROPERTY;
	char values[ROLE_COUNT][INDIGO_VALUE_SIZE];
	for (int role = 0; role < ROLE_COUNT; role++) {
		INDIGO_COPY_VALUE(values[role], agent_name(device, (agent_role)role));
	}
	for (int i = 0; i < request->count; i++) {
		for (int role = 0; role < ROLE_COUNT; role++) {
			if (!strcmp(request->items[i].name, role_item_names[role])) {
				INDIGO_COPY_VALUE(values[role], indigo_get_text_item_value(request->items + i));
			}
		}
	}
	// the owner, the context of the running task, the busy agents and the abort belong to the agents at START; the scheduler always attaches stopped
	if (!config_reader && (PRIVATE_DATA->started || PRIVATE_DATA->phase != RUN_IDLE)) {
		reject(device, answer, "The agents cannot be changed while the scheduler runs, stop it first");
		return false;
	}
	for (int role = 0; role < ROLE_COUNT; role++) {
		if (*values[role] == 0) {
			if (role != ROLE_SOLVER) {
				reject(device, answer, "Agents rejected: the %s must be given", role_nouns[role]);
				return false;
			}
		} else if (strlen(values[role]) >= INDIGO_NAME_SIZE || !role_matches((agent_role)role, values[role]) || has_control_character(values[role])) {
			reject(device, answer, "Agents rejected: '%s' is not a valid %s name", values[role], role_nouns[role]);
			return false;
		}
	}
	bool changed[ROLE_COUNT];
	bool any = false;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	for (int role = 0; role < ROLE_COUNT; role++) {
		changed[role] = strcmp(values[role], agent_name(device, (agent_role)role)) != 0;
		if (changed[role]) {
			indigo_set_text_item_value(AGENTS_PROPERTY->items + role, values[role]);
			any = true;
		}
	}
	AGENTS_PROPERTY->state = INDIGO_OK_STATE;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	indigo_update_property(device, AGENTS_PROPERTY, NULL);
	if (!config_reader) {
		schedule_save(device);
	}
	if (any) {
		apply_agent_changes(device, changed);
	}
	for (int role = 0; role < ROLE_COUNT; role++) {
		update_selector(device, (agent_role)role);
	}
	return true;
}

// a selected item writes its agent into AGENT_SCHEDULER_AGENTS, AUTOMATIC clears the solver; a request that selects no listed item changes nothing
static void select_agent(indigo_device *device, agent_role role, indigo_property *request, bool config_reader) {
	indigo_property *selector = AGENT_LIST_PROPERTY(role);
	char chosen[INDIGO_NAME_SIZE] = "";
	bool found = false;
	for (int i = 0; i < request->count && !found; i++) {
		if (!request->items[i].sw.value) {
			continue;
		}
		for (int j = 0; j < selector->count && !found; j++) {
			if (!strcmp(request->items[i].name, selector->items[j].name)) {
				found = true;
				INDIGO_COPY_NAME(chosen, role == ROLE_SOLVER && j == 0 ? "" : selector->items[j].name);
			}
		}
		break;
	}
	if (!found) {
		reject(device, selector, "Select one of the listed agents");
		return;
	}
	indigo_property *change = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_AGENTS_PROPERTY_NAME, AGENTS_GROUP, "Agents", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
	indigo_init_text_item(change->items, role_item_names[role], role_item_labels[role], chosen);
	change_agents(device, change, config_reader, selector);
	indigo_release_property(change);
}

// a change of the altitude limits rebuilds the sky checks of all tasks; a minimum at or above the maximum refuses the whole change
static void change_settings(indigo_device *device, indigo_property *request, bool config_reader) {
	double min_altitude = SETTINGS_MIN_ALTITUDE_ITEM->number.value, max_altitude = SETTINGS_MAX_ALTITUDE_ITEM->number.value;
	double new_min = min_altitude, new_max = max_altitude;
	for (int i = 0; i < request->count; i++) {
		if (!strcmp(request->items[i].name, SETTINGS_MIN_ALTITUDE_ITEM->name)) {
			new_min = request->items[i].number.value;
		} else if (!strcmp(request->items[i].name, SETTINGS_MAX_ALTITUDE_ITEM->name)) {
			new_max = request->items[i].number.value;
		}
	}
	if (new_min >= new_max) {
		reject(device, SETTINGS_PROPERTY, "Settings rejected: the minimum altitude %g° must be lower than the maximum altitude %g°", new_min, new_max);
		return;
	}
	indigo_property_copy_values(SETTINGS_PROPERTY, request, false);
	SETTINGS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, SETTINGS_PROPERTY, NULL);
	if (!config_reader) {
		schedule_save(device);
	}
	if (SETTINGS_MIN_ALTITUDE_ITEM->number.value != min_altitude || SETTINGS_MAX_ALTITUDE_ITEM->number.value != max_altitude) {
		set_altitude_limits(device);
		for (int i = 0; i < MAX_TASKS; i++) {
			if (PRIVATE_DATA->tasks[i].used) {
				build_target(device, PRIVATE_DATA->tasks + i);
			}
		}
	}
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void add_task(indigo_device *device, indigo_property *request, bool config_reader) {
	indigo_item *text_item = indigo_get_item(request, AGENT_SCHEDULER_ADD_TASK_TASK_ITEM_NAME);
	indigo_item *status_item = indigo_get_item(request, AGENT_SCHEDULER_ADD_TASK_STATUS_ITEM_NAME);
	const char *text = text_item ? indigo_get_text_item_value(text_item) : "";
	indigo_set_text_item_value(ADD_TASK_TASK_ITEM, "");
	indigo_set_text_item_value(ADD_TASK_STATUS_ITEM, "");
	scheduler_header header;
	char error[INDIGO_VALUE_SIZE];
	if (!indigo_scheduler_parse_header(text, &header, NULL, error, sizeof(error))) {
		if (config_reader) {
			if (*header.name) {
				indigo_send_message(device, NULL, "The saved task '%s' was skipped: %s", header.name, error);
			} else {
				indigo_send_message(device, NULL, "A saved task was skipped: %s", error);
			}
		}
		reject(device, ADD_TASK_PROPERTY, "Task rejected: %s", error);
		return;
	}
	if (name_taken(device, header.name, -1)) {
		reject(device, ADD_TASK_PROPERTY, "Task rejected: a task named '%s' already exists", header.name);
		return;
	}
	int slot = create_task(device, text, &header, true);
	if (slot < 0) {
		reject(device, ADD_TASK_PROPERTY, "Task rejected: at most %d tasks can be stored", MAX_TASKS);
		return;
	}
	if (config_reader && status_item && *indigo_get_text_item_value(status_item)) {
		apply_status(PRIVATE_DATA->tasks + slot, indigo_get_text_item_value(status_item));
	} else {
		schedule_save(device);
	}
	ADD_TASK_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, ADD_TASK_PROPERTY, NULL);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void edit_task(indigo_device *device, int slot, indigo_property *request) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	indigo_item *text_item = indigo_get_item(request, AGENT_SCHEDULER_TASK_TASK_ITEM_NAME);
	const char *text = text_item ? indigo_get_text_item_value(text_item) : "";
	scheduler_header header;
	char error[INDIGO_VALUE_SIZE];
	if (!indigo_scheduler_parse_header(text, &header, NULL, error, sizeof(error))) {
		reject(device, task->property, "Edit rejected: %s", error);
		return;
	}
	if (name_taken(device, header.name, slot)) {
		reject(device, task->property, "Edit rejected: a task named '%s' already exists", header.name);
		return;
	}
	if (task->state == TASK_RUNNING || (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot)) {
		free(task->pending_text);
		task->pending_text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
		task->pending_header = header;
		task->property->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, task->property, "The edit of '%s' takes effect after the task ends", task->header.name);
		return;
	}
	replace_text(device, slot, text, &header);
	schedule_save(device);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void delete_task(indigo_device *device, indigo_property *request) {
	indigo_item *item = indigo_get_item(request, AGENT_SCHEDULER_DELETE_TASK_NAME_ITEM_NAME);
	const char *name = item ? indigo_get_text_item_value(item) : "";
	indigo_set_text_item_value(DELETE_TASK_NAME_ITEM, "");
	int slot = find_task(device, name);
	if (slot < 0) {
		reject(device, DELETE_TASK_PROPERTY, "Task '%s' not found", name);
		return;
	}
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot) {
		if (PRIVATE_DATA->phase == RUN_STOPPING) {
			PRIVATE_DATA->stop = STOP_DELETE;
		} else {
			begin_stop(device, STOP_DELETE);
		}
	} else {
		remove_task(device, slot);
		schedule_save(device);
	}
	DELETE_TASK_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, DELETE_TASK_PROPERTY, NULL);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void urgent_task(indigo_device *device, indigo_property *request) {
	indigo_item *text_item = indigo_get_item(request, AGENT_SCHEDULER_URGENT_TASK_TASK_ITEM_NAME);
	const char *text = text_item ? indigo_get_text_item_value(text_item) : "";
	indigo_set_text_item_value(URGENT_TASK_TASK_ITEM, "");
	scheduler_header header;
	char error[INDIGO_VALUE_SIZE];
	if (!indigo_scheduler_parse_header(text, &header, NULL, error, sizeof(error))) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: %s", error);
		return;
	}
	if (name_taken(device, header.name, -1)) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: a task named '%s' already exists", header.name);
		return;
	}
	if (header.priority_class == SCHEDULER_PRIORITY_HOOK) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: an urgent task cannot be a hook");
		return;
	}
	header.priority_class = SCHEDULER_PRIORITY_URGENT;
	int slot = create_task(device, text, &header, false);
	if (slot < 0) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: too many tasks");
		return;
	}
	URGENT_TASK_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, URGENT_TASK_PROPERTY, PRIVATE_DATA->started ? NULL : "Urgent task queued, but the scheduler is not running");
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static bool task_is_running(indigo_device *device, int slot) {
	return PRIVATE_DATA->tasks[slot].state == TASK_RUNNING || (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot);
}

static void reset_task(scheduler_task *task) {
	task->state = TASK_QUEUED;
	task->waiting_reason[0] = 0;
	task->runs = 0;
	task->retries_used = 0;
	task->delay_until = 0;
	if (task->script_error) {
		task->script_error = false;
		task->estimate_needed = true;
	}
}

// every task but a running one, the order of the urgent tasks is kept
static void reset_all_tasks(indigo_device *device) {
	int count = 0;
	const char *running = NULL;
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (!task->used) {
			continue;
		}
		if (task_is_running(device, i)) {
			running = task->header.name;
			continue;
		}
		reset_task(task);
		count++;
	}
	TASK_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
	if (running) {
		indigo_update_property(device, TASK_COMMAND_PROPERTY, "Tasks reset: %d, '%s' is running and was not reset", count, running);
	} else {
		indigo_update_property(device, TASK_COMMAND_PROPERTY, "Tasks reset: %d", count);
	}
}

// every stored and urgent task but the hook tasks (named as hooks or of the hook class), only while the scheduler is stopped
static void delete_all_tasks(indigo_device *device) {
	if (PRIVATE_DATA->started || PRIVATE_DATA->phase != RUN_IDLE) {
		reject(device, TASK_COMMAND_PROPERTY, "Tasks can be deleted all at once only while the scheduler is stopped");
		return;
	}
	int count = 0, kept = 0;
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (!task->used) {
			continue;
		}
		if (is_hook(device, task)) {
			kept++;
			continue;
		}
		remove_task(device, i);
		count++;
	}
	TASK_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
	if (kept) {
		indigo_update_property(device, TASK_COMMAND_PROPERTY, "Tasks deleted: %d, hook tasks kept: %d", count, kept);
	} else {
		indigo_update_property(device, TASK_COMMAND_PROPERTY, "Tasks deleted: %d", count);
	}
}

static void task_command(indigo_device *device, indigo_property *request) {
	indigo_property_copy_values(TASK_COMMAND_PROPERTY, request, false);
	const char *name = indigo_get_text_item_value(TASK_NAME_NAME_ITEM);
	bool reset = TASK_COMMAND_RESET_ITEM->sw.value, enable = TASK_COMMAND_ENABLE_ITEM->sw.value, disable = TASK_COMMAND_DISABLE_ITEM->sw.value, up = TASK_COMMAND_UP_ITEM->sw.value, down = TASK_COMMAND_DOWN_ITEM->sw.value, reset_all = TASK_COMMAND_RESET_ALL_ITEM->sw.value, delete_all = TASK_COMMAND_DELETE_ALL_ITEM->sw.value;
	for (int i = 0; i < TASK_COMMAND_PROPERTY->count; i++) {
		TASK_COMMAND_PROPERTY->items[i].sw.value = false;
	}
	if (reset_all || delete_all) {
		if (reset_all) {
			reset_all_tasks(device);
		} else {
			delete_all_tasks(device);
		}
		schedule_save(device);
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		return;
	}
	int slot = find_task(device, name);
	if (slot < 0) {
		reject(device, TASK_COMMAND_PROPERTY, "Task '%s' not found", name);
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	int index = order_index(device, slot);
	if (reset) {
		if (task_is_running(device, slot)) {
			reject(device, TASK_COMMAND_PROPERTY, "Task '%s' is running and cannot be reset", name);
			return;
		}
		reset_task(task);
		task->urgent_order = ++PRIVATE_DATA->urgent_counter;
	} else if (enable) {
		task->disabled = false;
	} else if (disable) {
		task->disabled = true;
	} else if (up && index > 0) {
		PRIVATE_DATA->order[index] = PRIVATE_DATA->order[index - 1];
		PRIVATE_DATA->order[index - 1] = slot;
	} else if (down && index >= 0 && index < PRIVATE_DATA->order_count - 1) {
		PRIVATE_DATA->order[index] = PRIVATE_DATA->order[index + 1];
		PRIVATE_DATA->order[index + 1] = slot;
	}
	TASK_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, TASK_COMMAND_PROPERTY, NULL);
	schedule_save(device);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void control(indigo_device *device, indigo_property *request) {
	indigo_property_copy_values(CONTROL_PROPERTY, request, false);
	bool start = CONTROL_START_ITEM->sw.value, stop = CONTROL_STOP_ITEM->sw.value, abort = CONTROL_ABORT_ITEM->sw.value;
	CONTROL_START_ITEM->sw.value = CONTROL_STOP_ITEM->sw.value = CONTROL_ABORT_ITEM->sw.value = false;
	CONTROL_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, CONTROL_PROPERTY, NULL);
	if (start) {
		bool postponed = false;
		if (!PRIVATE_DATA->started) {
			// the startup hook runs once per start, before the first task
			PRIVATE_DATA->startup_pending = *indigo_get_text_item_value(HOOKS_STARTUP_ITEM) != 0;
			PRIVATE_DATA->shutdown_ran = false;
			PRIVATE_DATA->idle_since = 0;
			PRIVATE_DATA->idle_hook_done = false;
			PRIVATE_DATA->idle_hook_reported = false;
			// START finds the night anew and begins without standby
			indigo_scheduler_night_reset(&PRIVATE_DATA->night_state);
			PRIVATE_DATA->standby = false;
			PRIVATE_DATA->chain_slot = -1;
			PRIVATE_DATA->notice = NIGHT_NOTICE_NONE;
			// the Imager Agent as it is now is where the runs come back to
			if (PRIVATE_DATA->phase == RUN_IDLE) {
				capture_original(device);
			}
			// the start waits until the conditions have been safe for SAFE_DELAY; it has prepared nothing, so no unsafe hook runs
			time_t now = time(NULL);
			evaluate_safety(device, now);
			PRIVATE_DATA->hold = hold_safe(device, now) ? HOLD_NONE : HOLD_START;
			PRIVATE_DATA->unsafe_hook_done = PRIVATE_DATA->hand_abort_done = true;
			postponed = PRIVATE_DATA->hold == HOLD_START;
		}
		PRIVATE_DATA->started = true;
		PRIVATE_DATA->stop_requested = false;
		// the sequencer is taken at once, also after a release by hand, which lasts until this START
		PRIVATE_DATA->owner_held = true;
		PRIVATE_DATA->owner_released = false;
		PRIVATE_DATA->owner_sent = 0;
		pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
		PRIVATE_DATA->manual_release_baseline = PRIVATE_DATA->observed.manual_releases;
		pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
		set_scheduler_state(device, INDIGO_BUSY_STATE, postponed ? "Unsafe conditions, the start waits for safe conditions" : "Scheduler started");
	} else if (stop) {
		if (PRIVATE_DATA->started) {
			request_stop(device, INDIGO_OK_STATE, "Scheduler stopped");
			if (PRIVATE_DATA->phase != RUN_IDLE) {
				indigo_send_message(device, NULL, "The scheduler stops after the running task");
			}
		}
	} else if (abort) {
		if (PRIVATE_DATA->phase != RUN_STOPPING || PRIVATE_DATA->stop != STOP_FAILURE) {
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
		}
		if (PRIVATE_DATA->phase == RUN_STARTING || PRIVATE_DATA->phase == RUN_RUNNING) {
			begin_stop(device, STOP_ABORT);
		} else if (PRIVATE_DATA->phase == RUN_STOPPING && PRIVATE_DATA->stop == STOP_PREEMPT) {
			PRIVATE_DATA->stop = STOP_ABORT;
		}
		if (PRIVATE_DATA->started) {
			request_stop(device, INDIGO_ALERT_STATE, "Scheduler aborted");
		} else {
			stop_scheduler(device, INDIGO_ALERT_STATE, "Scheduler aborted");
		}
	}
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

// stops the handler queue; requests that never ran are released and new ones are ignored
void stop_commands(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	PRIVATE_DATA->shutting_down = true;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	// returns after a running handler has finished
	indigo_cancel_pending_handlers(device);
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	while (PRIVATE_DATA->commands != NULL) {
		scheduler_command *command = PRIVATE_DATA->commands;
		PRIVATE_DATA->commands = command->next;
		indigo_release_property(command->property);
		free(command);
	}
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
}

void command_handler(indigo_device *device, void *data) {
	scheduler_command *command = data;
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	if (command->previous != NULL) {
		command->previous->next = command->next;
	} else {
		PRIVATE_DATA->commands = command->next;
	}
	if (command->next != NULL) {
		command->next->previous = command->previous;
	}
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	indigo_property *request = command->property;
	// INDIGO publishes only updates that change something, so the request is acknowledged as Busy first
	if (command->target->defined) {
		command->target->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, command->target, NULL);
	}
	if (indigo_property_match_changeable(ADD_TASK_PROPERTY, request)) {
		add_task(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(DELETE_TASK_PROPERTY, request)) {
		delete_task(device, request);
	} else if (indigo_property_match_changeable(URGENT_TASK_PROPERTY, request)) {
		urgent_task(device, request);
	} else if (indigo_property_match_changeable(TASK_NAME_PROPERTY, request)) {
		indigo_property_copy_values(TASK_NAME_PROPERTY, request, false);
		TASK_NAME_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, TASK_NAME_PROPERTY, NULL);
	} else if (indigo_property_match_changeable(TASK_COMMAND_PROPERTY, request)) {
		task_command(device, request);
	} else if (indigo_property_match_changeable(CONTROL_PROPERTY, request)) {
		control(device, request);
	} else if (indigo_property_match_changeable(HOOKS_PROPERTY, request)) {
		indigo_property_copy_values(HOOKS_PROPERTY, request, false);
		HOOKS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, HOOKS_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		// a task named as a hook, or no longer named, is judged again
		for (int i = 0; i < MAX_TASKS; i++) {
			if (PRIVATE_DATA->tasks[i].used) {
				update_reachability(device, PRIVATE_DATA->tasks + i);
			}
		}
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	} else if (indigo_property_match_changeable(CLEAR_HISTORY_PROPERTY, request)) {
		scheduler_history_clear(&PRIVATE_DATA->history);
		update_history_property(device);
		CLEAR_HISTORY_ITEM->sw.value = false;
		CLEAR_HISTORY_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CLEAR_HISTORY_PROPERTY, NULL);
		schedule_save(device);
	} else if (indigo_property_match_changeable(TIMELINE_HISTORY_WINDOW_PROPERTY, request)) {
		indigo_property_copy_values(TIMELINE_HISTORY_WINDOW_PROPERTY, request, false);
		TIMELINE_HISTORY_WINDOW_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, TIMELINE_HISTORY_WINDOW_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->timeline_dirty = true;
	} else if (indigo_property_match_changeable(RESTORE_HISTORY_PROPERTY, request)) {
		if (command->config_reader) {
			indigo_item *item = indigo_get_item(request, AGENT_SCHEDULER_RESTORE_HISTORY_ENTRIES_ITEM_NAME);
			scheduler_history_restore(&PRIVATE_DATA->history, item ? indigo_get_text_item_value(item) : "", time(NULL), &PRIVATE_DATA->saved_unsafe, &PRIVATE_DATA->last_unsafe);
			update_history_property(device);
			RESTORE_HISTORY_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, RESTORE_HISTORY_PROPERTY, NULL);
		} else {
			reject(device, RESTORE_HISTORY_PROPERTY, "The history is restored only from the configuration");
		}
	} else if (indigo_property_match_changeable(NIGHT_PROPERTY, request)) {
		indigo_property_copy_values(NIGHT_PROPERTY, request, false);
		NIGHT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, NIGHT_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	} else if (indigo_property_match_changeable(STRATEGY_PROPERTY, request)) {
		indigo_property_copy_values(STRATEGY_PROPERTY, request, false);
		STRATEGY_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, STRATEGY_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->visibility_count = 0;
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	} else if (indigo_property_match_changeable(SAFETY_MISSING_PROPERTY, request)) {
		indigo_property_copy_values(SAFETY_MISSING_PROPERTY, request, false);
		SAFETY_MISSING_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, SAFETY_MISSING_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	} else if (indigo_property_match_changeable(SETTINGS_PROPERTY, request)) {
		change_settings(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(DATA_PROPERTY, request)) {
		indigo_property_copy_values(DATA_PROPERTY, request, false);
		DATA_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, DATA_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
	} else if (indigo_property_match_changeable(DATA_DIR_PROPERTY, request)) {
		indigo_property_copy_values(DATA_DIR_PROPERTY, request, false);
		DATA_DIR_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, DATA_DIR_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
	} else if (indigo_property_match_changeable(AGENTS_PROPERTY, request)) {
		change_agents(device, request, command->config_reader, NULL);
	} else {
		bool selected = false;
		for (int role = 0; role < ROLE_COUNT && !selected; role++) {
			if (indigo_property_match_changeable(AGENT_LIST_PROPERTY(role), request)) {
				select_agent(device, (agent_role)role, request, command->config_reader);
				selected = true;
			}
		}
		for (int i = 0; i < MAX_TASKS && !selected; i++) {
			scheduler_task *task = PRIVATE_DATA->tasks + i;
			if (task->used && task->stored && indigo_property_match_changeable(task->property, request)) {
				edit_task(device, i, request);
				break;
			}
		}
	}
	indigo_release_property(request);
	free(command);
	process(device);
}
