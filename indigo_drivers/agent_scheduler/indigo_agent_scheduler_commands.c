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

// the lookahead grid from the start and the site of the sky grid, over LOOKAHEAD_NIGHTS nights
void build_lookahead(indigo_device *device) {
	scheduler_sky_grid *sky = &PRIVATE_DATA->sky;
	indigo_scheduler_lookahead_build(&PRIVATE_DATA->lookahead, sky->start, sky->latitude, sky->longitude, sky->elevation, (int)SETTINGS_LOOKAHEAD_NIGHTS_ITEM->number.value);
}

// the Earth samples of the sky and the lookahead grids, built only once a task with @orbit needs them after each rebuild of the grids
static void ensure_orbit_earth(indigo_device *device) {
	if (PRIVATE_DATA->sky.valid && !PRIVATE_DATA->sky.earth_valid) {
		indigo_scheduler_sky_earth_build(&PRIVATE_DATA->sky);
	}
	if (PRIVATE_DATA->sky.valid && PRIVATE_DATA->lookahead.valid && !PRIVATE_DATA->lookahead.earth_valid) {
		indigo_scheduler_lookahead_earth_build(&PRIVATE_DATA->lookahead);
	}
}

// marks a task whose target can never stand within the altitude limits, told only when it becomes unreachable or its reason changes; a hook ignores the sky checks and is never marked
static void update_reachability(indigo_device *device, scheduler_task *task) {
	static const char *prefixes[] = { "", "", "the target ", "the target ", "the target is " };
	char reason[INDIGO_VALUE_SIZE] = "";
	scheduler_reachability reachability = SCHEDULER_REACHABLE;
	if (is_hook(device, task)) {
		// a hook ignores the sky checks
	} else if (task->header.has_orbit) {
		// an orbit is judged over the nights of the lookahead grid
		ensure_orbit_earth(device);
		reachability = indigo_scheduler_orbit_reachability(&PRIVATE_DATA->lookahead, &PRIVATE_DATA->sky, &task->header, reason, sizeof(reason));
	} else {
		reachability = indigo_scheduler_reachability(&PRIVATE_DATA->sky, &task->header, reason, sizeof(reason));
	}
	if (strcmp(reason, task->unreachable)) {
		if (reachability != SCHEDULER_REACHABLE) {
			indigo_send_message(device, NULL, "Task '%s' can never run: %s%s", task->header.name, prefixes[reachability], reason);
		}
		INDIGO_COPY_VALUE(task->unreachable, reason);
		PRIVATE_DATA->due.dirty = true;
	}
}

// SCHEDULER.md "Task limit": a task with @target or a twilight limit needs its sky data while it is enabled and not finished or serves a hook, and while it is the task of the current run; no other task's sky data is read
static bool sky_data_needed(indigo_device *device, scheduler_task *task) {
	if (!task->header.has_target && task->header.twilight == SCHEDULER_TWILIGHT_NONE) {
		return false;
	}
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == (int)(task - PRIVATE_DATA->tasks)) {
		return true;
	}
	return is_enabled(task) && (!is_terminal_state(task->state) || is_hook(device, task));
}

// the target grid and the table of failing points of a task that needs them, built on the sky grid and the altitude limits only, so their values do not depend on when they are built; a task that does not need them releases them
static void build_sky_data(indigo_device *device, scheduler_task *task) {
	if (!sky_data_needed(device, task)) {
		free(task->sky);
		task->sky = NULL;
		return;
	}
	if (task->sky == NULL) {
		task->sky = indigo_safe_malloc(sizeof(scheduler_task_sky));
	}
	if (task->header.has_orbit) {
		ensure_orbit_earth(device);
	}
	if (task->header.has_target && PRIVATE_DATA->sky.valid) {
		indigo_scheduler_target_build(&PRIVATE_DATA->sky, &task->header, &task->sky->target);
	} else {
		task->sky->target.valid = false;
	}
	indigo_scheduler_points_build(&PRIVATE_DATA->sky, &task->sky->target, &task->header, &task->sky->points);
	// counted with the duration known now; a new estimate counts at the next rebuild
	task->sky->good_nights = PRIVATE_DATA->sky.valid ? indigo_scheduler_lookahead_count(&PRIVATE_DATA->lookahead, &PRIVATE_DATA->sky, &task->header, task_duration(task, NULL)) : -1;
}

// tells when the elements of an @orbit task become stale or fresh again, at the start of the sky grid or now without one
static void update_orbit_stale(indigo_device *device, scheduler_task *task) {
	int days;
	bool stale = indigo_scheduler_orbit_stale(&task->header, PRIVATE_DATA->sky.valid ? PRIVATE_DATA->sky.start : time(NULL), &days);
	if (stale != task->orbit_stale) {
		task->orbit_stale = stale;
		if (stale) {
			char epoch[16];
			time_t t = (time_t)((task->header.orbit.elements.epoch - 2440587.5) * 86400);
			struct tm tm;
			indigo_gmtime(&t, &tm);
			strftime(epoch, sizeof(epoch), "%Y-%m-%d", &tm);
			INDIGO_DRIVER_LOG(DRIVER_NAME, "Task '%s': its orbital elements are for %s, %d days from now; the computed positions may be off, update the elements", task->header.name, epoch, days);
			indigo_send_message(device, NULL, "Task '%s': its orbital elements are for %s, %d days from now; the computed positions may be off, update the elements", task->header.name, epoch, days);
		}
	}
}

// the target grid, the table of failing points and the reachability of a task
void build_target(indigo_device *device, scheduler_task *task) {
	build_sky_data(device, task);
	update_reachability(device, task);
	update_orbit_stale(device, task);
	PRIVATE_DATA->due.plan_dirty = true;
}

// at every pass before the sky data is read: a task that came to need it, enabled, reset or named as a hook, gets it, and one that no longer needs it, disabled or finished, releases it; the plan is not touched, the change that caused it already asked for a plan
void update_sky_data(indigo_device *device) {
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
		if ((task->sky != NULL) != sky_data_needed(device, task)) {
			build_sky_data(device, task);
		}
	}
}

// a new task in a free slot, with the ID given or, for 0, the next free ID; -1 when every slot is taken, -2 when the task IDs are used up
static int create_task(indigo_device *device, const char *text, scheduler_header *header, bool stored, int id) {
	int slot = -1;
	// a slot whose property still owes the bus a delete under the name of its former task is not taken
	for (int i = 0; i < MAX_TASKS; i++) {
		if (!PRIVATE_DATA->tasks[i].used && PRIVATE_DATA->publication.tasks[i] == 0) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		return -1;
	}
	if (id <= 0 || id > SCHEDULER_MAX_TASK_ID) {
		// the counter is never above SCHEDULER_MAX_TASK_ID + 1, which means used up
		if (PRIVATE_DATA->next_task_id > SCHEDULER_MAX_TASK_ID) {
			return -2;
		}
		id = PRIVATE_DATA->next_task_id;
	}
	// an ID is never given twice while the configuration is kept
	if (id >= PRIVATE_DATA->next_task_id) {
		PRIVATE_DATA->next_task_id = id + 1;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	indigo_property *property = task->property;
	// a client enumeration reads the slot under the mutex: the name, the label and the text are those of the new task before the slot is used
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	memset(task, 0, sizeof(*task));
	task->property = property;
	snprintf(property->name, sizeof(property->name), AGENT_SCHEDULER_TASK_PROPERTY_NAME, id);
	INDIGO_COPY_VALUE(property->label, header->name);
	indigo_set_text_item_value(property->items, text);
	// Busy until the estimate of the text arrives
	property->state = INDIGO_BUSY_STATE;
	// the text is the client's value, the agent never alters it
	scheduler_task_create(task, text, header, stored, ++PRIVATE_DATA->urgent_counter);
	task->id = id;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	build_target(device, task);
	// the slots stay in task ID order, the tie order of the selection and the plan
	int index = PRIVATE_DATA->slot_count;
	while (index > 0 && PRIVATE_DATA->tasks[PRIVATE_DATA->slots[index - 1]].id > id) {
		PRIVATE_DATA->slots[index] = PRIVATE_DATA->slots[index - 1];
		index--;
	}
	PRIVATE_DATA->slots[index] = slot;
	PRIVATE_DATA->slot_count++;
	if (stored) {
		define_task_property(device, slot);
	}
	// a hook item may name the new task
	PRIVATE_DATA->hooks_dirty = true;
	return slot;
}

void remove_task(indigo_device *device, int slot) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	if (task->stored) {
		publish_task_property(device, slot, TASK_PUBLISH_DELETE);
	}
	free(task->text);
	free(task->pending_text);
	free(task->sky);
	indigo_property *property = task->property;
	// the name stays until the delete is published, the text of the deleted task goes at once
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	memset(task, 0, sizeof(*task));
	task->property = property;
	indigo_set_text_item_value(property->items, "");
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		if (PRIVATE_DATA->slots[i] == slot) {
			memmove(PRIVATE_DATA->slots + i, PRIVATE_DATA->slots + i + 1, (PRIVATE_DATA->slot_count - i - 1) * sizeof(int));
			PRIVATE_DATA->slot_count--;
			break;
		}
	}
	if (PRIVATE_DATA->estimate_slot == slot) {
		PRIVATE_DATA->estimate_slot = -1;
	}
	// a hook item may have named the removed task
	PRIVATE_DATA->hooks_dirty = true;
}

// the hook items that refer to a renamed task by its old name get the new name, published and saved like any hooks change; an item that refers to it by "#<id>" is left as it is
static void rename_hooks(indigo_device *device, scheduler_task *task, const char *new_name) {
	bool changed = false;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	for (int i = 0; i < HOOKS_PROPERTY->count; i++) {
		indigo_item *item = HOOKS_PROPERTY->items + i;
		const char *reference = indigo_get_text_item_value(item);
		if (*reference != '#' && scheduler_task_matches(task, reference)) {
			indigo_set_text_item_value(item, new_name);
			changed = true;
		}
	}
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	// the state of AGENT_SCHEDULER_HOOKS is left to check_hooks()
	if (changed) {
		indigo_update_property(device, HOOKS_PROPERTY, NULL);
		schedule_save(device);
	}
}

void replace_text(indigo_device *device, int slot, const char *text, scheduler_header *header, bool keep_aborted) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	bool renamed = strcmp(task->header.name, header->name) != 0;
	if (renamed) {
		rename_hooks(device, task, header->name);
		// a hook item that names the task by its new name now names a task
		PRIVATE_DATA->hooks_dirty = true;
	}
	// the text is the client's value, the agent never alters it; the durations of the old text are forgotten and WAITING becomes QUEUED, ABORTED too unless keep_aborted
	scheduler_task_edit(task, text, header, keep_aborted);
	// a result of the old text is ignored
	if (PRIVATE_DATA->estimate_slot == slot) {
		PRIVATE_DATA->estimate_slot = -1;
	}
	build_target(device, task);
	if (renamed) {
		publish_task_property(device, slot, TASK_PUBLISH_DELETE);
		define_task_property(device, slot);
	} else {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		indigo_set_text_item_value(task->property->items, task->text);
		// the new text is Busy until its estimate arrives
		task->property->state = INDIGO_BUSY_STATE;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		publish_task_property(device, slot, TASK_PUBLISH_UPDATE);
	}
}

// -------------------------------------------------------------------------------- Commands

static void reject(indigo_device *device, indigo_property *property, const char *format, ...) {
	char message[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(message, sizeof(message), format, args);
	va_end(args);
	// only a request is rejected, outside a pass nothing waits for publication
	assert(!PRIVATE_DATA->publication.deferred);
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
		observed->track_offset_defined = observed->track_offset_dec = false;
		observed->agents_busy &= ~AGENT_MOUNT_BUSY;
	}
	if (changed[ROLE_GUIDER]) {
		observed->agents_busy &= ~AGENT_GUIDER_BUSY;
	}
	if (changed[ROLE_AUX]) {
		observed->safety_defined = false;
		observed->safety_light = INDIGO_IDLE_STATE;
		observed->safety_seen = false;
		memset(&observed->conditions, 0, sizeof(observed->conditions));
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
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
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

// a change of the altitude limits or of the lookahead nights rebuilds the sky checks of all tasks; a minimum at or above the maximum, compared after the values are clamped to the item ranges, refuses the whole change
static void change_settings(indigo_device *device, indigo_property *request, bool config_reader) {
	double min_altitude = SETTINGS_MIN_ALTITUDE_ITEM->number.value, max_altitude = SETTINGS_MAX_ALTITUDE_ITEM->number.value;
	int lookahead_nights = (int)SETTINGS_LOOKAHEAD_NIGHTS_ITEM->number.value;
	indigo_property *candidate = indigo_copy_property(NULL, SETTINGS_PROPERTY);
	indigo_property_copy_values(candidate, request, false);
	double new_min = indigo_get_item(candidate, SETTINGS_MIN_ALTITUDE_ITEM->name)->number.value, new_max = indigo_get_item(candidate, SETTINGS_MAX_ALTITUDE_ITEM->name)->number.value;
	indigo_release_property(candidate);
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
	bool nights_changed = (int)SETTINGS_LOOKAHEAD_NIGHTS_ITEM->number.value != lookahead_nights;
	if (nights_changed && PRIVATE_DATA->sky.valid) {
		build_lookahead(device);
	}
	if (SETTINGS_MIN_ALTITUDE_ITEM->number.value != min_altitude || SETTINGS_MAX_ALTITUDE_ITEM->number.value != max_altitude || nights_changed) {
		set_altitude_limits(device);
		for (int i = 0; i < MAX_TASKS; i++) {
			if (PRIVATE_DATA->tasks[i].used) {
				build_target(device, PRIVATE_DATA->tasks + i);
			}
		}
	}
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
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
	const char *status = config_reader && status_item ? indigo_get_text_item_value(status_item) : "";
	// a restored task keeps its saved ID unless another task has it
	int id = scheduler_status_id(status);
	if (id > 0 && task_slot(device, id) >= 0) {
		id = 0;
	}
	int slot = create_task(device, text, &header, true, id);
	if (slot == -2) {
		reject(device, ADD_TASK_PROPERTY, "Task rejected: the task IDs are used up");
		return;
	}
	if (slot < 0) {
		reject(device, ADD_TASK_PROPERTY, "Task rejected: at most %d tasks can be stored", MAX_TASKS);
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	if (*status) {
		apply_status(task, status);
	} else {
		schedule_save(device);
	}
	ADD_TASK_PROPERTY->state = INDIGO_OK_STATE;
	if (config_reader) {
		indigo_update_property(device, ADD_TASK_PROPERTY, NULL);
	} else {
		indigo_update_property(device, ADD_TASK_PROPERTY, "Task #%d '%s' added", task->id, task->header.name);
	}
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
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
	replace_text(device, slot, text, &header, false);
	schedule_save(device);
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
}

static void delete_task(indigo_device *device, indigo_property *request) {
	indigo_item *item = indigo_get_item(request, AGENT_SCHEDULER_DELETE_TASK_NAME_ITEM_NAME);
	const char *name = item ? indigo_get_text_item_value(item) : "";
	indigo_set_text_item_value(DELETE_TASK_NAME_ITEM, "");
	// "#<id>" or the name
	int slot = find_task(device, name);
	if (slot < 0) {
		reject(device, DELETE_TASK_PROPERTY, "Task '%s' not found", name);
		return;
	}
	// a task named by a hook item or as the task defaults, by its name or by "#<id>", stays until the hooks no longer name it
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	scheduler_model model;
	build_model(device, &model);
	run_kind kinds[RUN_KIND_COUNT];
	int count = 0;
	for (int kind = RUN_STARTUP_HOOK; kind < RUN_KIND_COUNT; kind++) {
		if (model.hooks[kind] != NULL && scheduler_task_matches(task, model.hooks[kind])) {
			kinds[count++] = (run_kind)kind;
		}
	}
	if (count > 0) {
		char roles[INDIGO_VALUE_SIZE] = "";
		for (int i = 0; i < count; i++) {
			size_t length = strlen(roles);
			snprintf(roles + length, sizeof(roles) - length, "%s%s", i == 0 ? "" : i == count - 1 ? " and " : ", ", plan_hook_name(kinds[i]));
		}
		reject(device, DELETE_TASK_PROPERTY, "Task '%s' is the %s hook, clear the %s first", task->header.name, roles, count == 1 ? "hook" : "hooks");
		return;
	}
	if (model.defaults != NULL && *model.defaults && scheduler_task_matches(task, model.defaults)) {
		reject(device, DELETE_TASK_PROPERTY, "Task '%s' is the restore defaults task, clear it first", task->header.name);
		return;
	}
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot) {
		if (PRIVATE_DATA->phase == RUN_STOPPING) {
			set_stop_reason(device, STOP_DELETE);
		} else {
			begin_stop(device, STOP_DELETE);
		}
	} else {
		remove_task(device, slot);
		schedule_save(device);
	}
	DELETE_TASK_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, DELETE_TASK_PROPERTY, NULL);
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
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
	int slot = create_task(device, text, &header, false, 0);
	if (slot == -2) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: the task IDs are used up");
		return;
	}
	if (slot < 0) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: too many tasks");
		return;
	}
	// the urgent task is not saved, but the next task ID it advanced is
	schedule_save(device);
	URGENT_TASK_PROPERTY->state = INDIGO_OK_STATE;
	// an urgent task the accounting keeps from starting, without a known project for example, is accepted with a warning
	scheduler_model model;
	build_model(device, &model);
	char reason[INDIGO_VALUE_SIZE];
	if (scheduler_task_deferred(&model, PRIVATE_DATA->tasks + slot, model.now, reason, sizeof(reason)) != ACCOUNT_OK) {
		indigo_update_property(device, URGENT_TASK_PROPERTY, "Urgent task '%s' accepted, it is deferred: %s", header.name, reason);
	} else {
		indigo_update_property(device, URGENT_TASK_PROPERTY, PRIVATE_DATA->started ? NULL : "Urgent task queued, but the scheduler is not running");
	}
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
}

// a reset that estimates a script error again makes the task property Busy until the new estimate arrives
static void reset_task(indigo_device *device, int slot) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	scheduler_task_reset(task);
	if (task->stored && task->estimate_needed && task->property->state != INDIGO_BUSY_STATE) {
		update_task_property_state(device, slot, INDIGO_BUSY_STATE, NULL);
	}
}

static bool task_is_running(indigo_device *device, int slot) {
	return PRIVATE_DATA->tasks[slot].state == TASK_RUNNING || (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot);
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
		reset_task(device, i);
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

// AGENT_SCHEDULER_RESET_TASK names its task in the request itself, so the resets of several clients never reach a task another client named
static void reset_task_command(indigo_device *device, indigo_property *request) {
	indigo_item *item = indigo_get_item(request, AGENT_SCHEDULER_RESET_TASK_NAME_ITEM_NAME);
	const char *name = item ? indigo_get_text_item_value(item) : "";
	indigo_set_text_item_value(RESET_TASK_NAME_ITEM, "");
	// "#<id>" or the name
	int slot = find_task(device, name);
	if (slot < 0) {
		reject(device, RESET_TASK_PROPERTY, "Task '%s' not found", name);
		return;
	}
	if (task_is_running(device, slot)) {
		reject(device, RESET_TASK_PROPERTY, "Task '%s' is running and cannot be reset", name);
		return;
	}
	reset_task(device, slot);
	PRIVATE_DATA->tasks[slot].urgent_order = ++PRIVATE_DATA->urgent_counter;
	RESET_TASK_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, RESET_TASK_PROPERTY, NULL);
	schedule_save(device);
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
}

// RESET_ALL and DELETE_ALL, a request with neither switched on changes nothing
static void all_tasks_command(indigo_device *device, indigo_property *request) {
	indigo_property_copy_values(TASK_COMMAND_PROPERTY, request, false);
	bool reset_all = TASK_COMMAND_RESET_ALL_ITEM->sw.value, delete_all = TASK_COMMAND_DELETE_ALL_ITEM->sw.value;
	for (int i = 0; i < TASK_COMMAND_PROPERTY->count; i++) {
		TASK_COMMAND_PROPERTY->items[i].sw.value = false;
	}
	if (!reset_all && !delete_all) {
		TASK_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, TASK_COMMAND_PROPERTY, NULL);
		return;
	}
	if (reset_all) {
		reset_all_tasks(device);
	} else {
		delete_all_tasks(device);
	}
	schedule_save(device);
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
}

// a saved counter, clamped to 0 .. limit; -1 when the item is missing or empty
static long saved_counter(indigo_property *request, const char *name, long limit) {
	indigo_item *item = indigo_get_item(request, name);
	const char *value = item ? indigo_get_text_item_value(item) : "";
	if (*value == 0) {
		return -1;
	}
	long counter = atol(value);
	return counter < 0 ? 0 : counter > limit ? limit : counter;
}

// the saved ID counters, urgent counters and safety; an ID counter never goes back, so the next task ID is the larger of the saved counter and the highest stored task ID + 1 whatever the order in which the configuration restores them
static void restore_state(indigo_device *device, indigo_property *request) {
	long next_task_id = saved_counter(request, AGENT_SCHEDULER_RESTORE_STATE_NEXT_TASK_ID_ITEM_NAME, (long)SCHEDULER_MAX_TASK_ID + 1);
	if (next_task_id > PRIVATE_DATA->next_task_id) {
		PRIVATE_DATA->next_task_id = (int)next_task_id;
	}
	long next_event_id = saved_counter(request, AGENT_SCHEDULER_RESTORE_STATE_NEXT_EVENT_ID_ITEM_NAME, INT_MAX);
	if (next_event_id > PRIVATE_DATA->next_event_id) {
		PRIVATE_DATA->next_event_id = (int)next_event_id;
	}
	long urgent_done = saved_counter(request, AGENT_SCHEDULER_RESTORE_STATE_URGENT_DONE_ITEM_NAME, MAX_URGENT_COUNT);
	if (urgent_done >= 0) {
		PRIVATE_DATA->urgent_done = (int)urgent_done;
	}
	long urgent_failed = saved_counter(request, AGENT_SCHEDULER_RESTORE_STATE_URGENT_FAILED_ITEM_NAME, MAX_URGENT_COUNT);
	if (urgent_failed >= 0) {
		PRIVATE_DATA->urgent_failed = (int)urgent_failed;
	}
	indigo_item *safety = indigo_get_item(request, AGENT_SCHEDULER_RESTORE_STATE_SAFETY_ITEM_NAME);
	if (safety != NULL) {
		scheduler_safety_restore(indigo_get_text_item_value(safety), time(NULL), &PRIVATE_DATA->saved_unsafe, &PRIVATE_DATA->safety.last_unsafe);
	}
	// saved only while the semester is closed, a missing item is an open semester
	indigo_item *closed = indigo_get_item(request, AGENT_SCHEDULER_RESTORE_STATE_SEMESTER_CLOSED_ITEM_NAME);
	PRIVATE_DATA->semester_closed = closed != NULL && !strcmp(indigo_get_text_item_value(closed), "yes");
}

// AGENT_START_PROCESS: START starts the scheduler, also during a graceful stop, which it cancels; the property shows the scheduler, see publish_start_process()
static void start_process(indigo_device *device, indigo_property *request) {
	scheduler_process_state from = process_state(device);
	indigo_property_copy_values(START_PROCESS_PROPERTY, request, false);
	bool start = START_PROCESS_START_ITEM->sw.value;
	if (start && !PRIVATE_DATA->started) {
		// a hook item that names no task would leave its equipment unattended when the hook is due, and with a DEFAULTS that names no task or invalid task defaults the tasks would run without defaults, so the scheduler does not start; a START while started changes nothing about the hooks
		char unmatched[INDIGO_VALUE_SIZE];
		if (hooks_problems(device, unmatched, sizeof(unmatched))) {
			START_PROCESS_START_ITEM->sw.value = false;
			reject(device, START_PROCESS_PROPERTY, "Start refused: %s", unmatched);
			return;
		}
	}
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
			// the stopped period ends, a postponed start begins the unsafe hold
			end_event(device, RECORD_KIND_STOPPED);
			if (postponed) {
				begin_event(device, RECORD_KIND_HOLD, PRIVATE_DATA->safety.unsafe_missing ? "no safety information" : "unsafe conditions");
			}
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
		// a START before the end of an abort or a graceful stop keeps the scheduler running, so they end here, GRACEFUL_STOP goes off with the update by set_scheduler_state(); ABORT_TASK ends with the stop of its task
		if (ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE && !PRIVATE_DATA->abort_task_pending) {
			ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		}
		set_scheduler_state(device, INDIGO_BUSY_STATE, postponed ? "Unsafe conditions, the start waits for safe conditions" : "Scheduler started");
	}
	publish_start_process(device);
	check_process_transition(device, from);
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
}

// ABORT_TASK is refused with a message: the item goes off, an abort or a graceful stop on its way keeps AGENT_ABORT_PROCESS Busy, otherwise it turns Alert
static void refuse_abort_task(indigo_device *device, const char *format, ...) {
	char message[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(message, sizeof(message), format, args);
	va_end(args);
	ABORT_PROCESS_ABORT_TASK_ITEM->sw.value = false;
	ABORT_PROCESS_GRACEFUL_STOP_ITEM->sw.value = graceful_stop_pending(device);
	if (ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
		ABORT_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, ABORT_PROCESS_PROPERTY, "%s", message);
}

// AGENT_ABORT_PROCESS.ABORT_TASK: aborts only the task running now through the stopping procedure, the task becomes ABORTED and the scheduler goes on, paused if it was;
// the property is Busy until the stop of the task has ended, see end_abort_task(), and stays Busy with GRACEFUL_STOP on while a graceful stop is on its way. Hooks, sequences started by hand and runs a stop already owns are not aborted
static void abort_task(indigo_device *device) {
	scheduler_task *task = PRIVATE_DATA->current >= 0 ? PRIVATE_DATA->tasks + PRIVATE_DATA->current : NULL;
	// AGENT_ABORT_PROCESS is Busy for an abort, an ABORT_TASK or a graceful stop on its way, and an abort excludes a graceful stop
	if (ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE && !PRIVATE_DATA->abort_task_pending && !graceful_stop_pending(device)) {
		refuse_abort_task(device, "The scheduler is being aborted, ABORT_TASK changes nothing");
		return;
	}
	if (!PRIVATE_DATA->started) {
		refuse_abort_task(device, "The scheduler is not running, no task to abort");
		return;
	}
	if (PRIVATE_DATA->hold != HOLD_NONE) {
		refuse_abort_task(device, "The unsafe hold stops the running work, no task to abort");
		return;
	}
	if (PRIVATE_DATA->phase == RUN_IDLE || task == NULL) {
		pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
		bool sequence_busy = PRIVATE_DATA->observed.sequence_state == INDIGO_BUSY_STATE;
		pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
		if (task == NULL && (PRIVATE_DATA->phase != RUN_IDLE || sequence_busy)) {
			refuse_abort_task(device, "A sequence started by hand runs, it is not a task of the scheduler");
		} else {
			refuse_abort_task(device, "No task is running");
		}
		return;
	}
	if (PRIVATE_DATA->kind != RUN_TASK) {
		refuse_abort_task(device, "Hook '%s' runs, ABORT_TASK aborts only a task", task->header.name);
		return;
	}
	if (PRIVATE_DATA->phase == RUN_STOPPING) {
		refuse_abort_task(device, "Task '%s' is already being stopped", task->header.name);
		return;
	}
	ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
	indigo_update_property(device, ABORT_PROCESS_PROPERTY, NULL);
	ABORT_PROCESS_ABORT_TASK_ITEM->sw.value = false;
	ABORT_PROCESS_GRACEFUL_STOP_ITEM->sw.value = graceful_stop_pending(device);
	PRIVATE_DATA->abort_task_pending = true;
	INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
	begin_stop(device, STOP_ABORT_TASK);
	indigo_update_property(device, ABORT_PROCESS_PROPERTY, NULL);
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
}

// AGENT_ABORT_PROCESS.GRACEFUL_STOP stops the scheduler after the running task and the shutdown hook; it is ignored while the scheduler is stopped and does not replace a pending abort or the stop after a failed hook.
// The property is Busy with GRACEFUL_STOP on until the scheduler has stopped, see set_scheduler_state(), or a START or an ABORT ends the graceful stop
static void graceful_stop(indigo_device *device) {
	if (PRIVATE_DATA->started && request_stop(device, INDIGO_OK_STATE, "Scheduler stopped")) {
		if (PRIVATE_DATA->phase != RUN_IDLE) {
			indigo_send_message(device, NULL, "The scheduler stops after the running task");
		}
	}
	ABORT_PROCESS_GRACEFUL_STOP_ITEM->sw.value = graceful_stop_pending(device);
	if (ABORT_PROCESS_GRACEFUL_STOP_ITEM->sw.value) {
		ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
	}
	indigo_update_property(device, ABORT_PROCESS_PROPERTY, NULL);
}

// AGENT_ABORT_PROCESS: ABORT aborts the running task and stops the scheduler, the property is Busy until the scheduler has stopped; GRACEFUL_STOP stops it after the running task, see graceful_stop();
// ABORT_TASK aborts only the running task, see abort_task(); ABORT wins. GRACEFUL_STOP is on while a graceful stop is on its way, a request without it keeps it as it is
static void abort_process(indigo_device *device, indigo_property *request) {
	scheduler_process_state from = process_state(device);
	indigo_property_copy_values(ABORT_PROCESS_PROPERTY, request, false);
	if (!ABORT_PROCESS_ABORT_ITEM->sw.value) {
		if (ABORT_PROCESS_ABORT_TASK_ITEM->sw.value) {
			abort_task(device);
		} else if (ABORT_PROCESS_GRACEFUL_STOP_ITEM->sw.value) {
			graceful_stop(device);
		} else {
			ABORT_PROCESS_GRACEFUL_STOP_ITEM->sw.value = graceful_stop_pending(device);
			indigo_update_property(device, ABORT_PROCESS_PROPERTY, NULL);
		}
		return;
	}
	ABORT_PROCESS_ABORT_TASK_ITEM->sw.value = false;
	ABORT_PROCESS_GRACEFUL_STOP_ITEM->sw.value = false;
	ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
	indigo_update_property(device, ABORT_PROCESS_PROPERTY, NULL);
	ABORT_PROCESS_ABORT_ITEM->sw.value = false;
	// the abort takes the Busy state of an ABORT_TASK on its way over
	PRIVATE_DATA->abort_task_pending = false;
	if (PRIVATE_DATA->phase != RUN_STOPPING || PRIVATE_DATA->stop != STOP_FAILURE) {
		INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
	}
	if (PRIVATE_DATA->phase == RUN_STARTING || PRIVATE_DATA->phase == RUN_RUNNING) {
		begin_stop(device, STOP_ABORT);
	} else if (PRIVATE_DATA->phase == RUN_STOPPING && (PRIVATE_DATA->stop == STOP_PREEMPT || PRIVATE_DATA->stop == STOP_ABORT_TASK)) {
		set_stop_reason(device, STOP_ABORT);
	}
	if (PRIVATE_DATA->started) {
		request_stop(device, INDIGO_ALERT_STATE, "Scheduler aborted");
	} else {
		stop_scheduler(device, INDIGO_ALERT_STATE, "Scheduler aborted");
	}
	// an abort replaces a graceful stop on its way, GRACEFUL_STOP is off
	ABORT_PROCESS_PROPERTY->state = PRIVATE_DATA->started ? INDIGO_BUSY_STATE : INDIGO_OK_STATE;
	indigo_update_property(device, ABORT_PROCESS_PROPERTY, NULL);
	publish_start_process(device);
	check_process_transition(device, from);
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
}

// AGENT_PAUSE_PROCESS: PAUSE_WAIT pauses the scheduler from START to the stop and the running sequence with it, it is refused while the scheduler is stopped; every answer carries a message.
// A sequence that ends during the pause is recorded and the scheduler stays paused; GRACEFUL_STOP waits for the paused sequence, ABORT aborts it
static void pause_process(indigo_device *device, indigo_property *request) {
	indigo_item *item = indigo_get_item(request, AGENT_PAUSE_PROCESS_WAIT_ITEM_NAME);
	if (item == NULL) {
		indigo_update_property(device, PAUSE_PROCESS_PROPERTY, "Nothing to change");
		return;
	}
	bool pause = item->sw.value;
	if (pause && !PRIVATE_DATA->started) {
		reject(device, PAUSE_PROCESS_PROPERTY, "The scheduler is not running");
		return;
	}
	if (pause == PRIVATE_DATA->paused) {
		set_paused(device, pause, pause ? "The scheduler is already paused" : "The scheduler is not paused");
		return;
	}
	set_paused(device, pause, pause ? "Scheduler paused" : "Scheduler resumed");
	if ((PRIVATE_DATA->phase == RUN_STARTING || PRIVATE_DATA->phase == RUN_RUNNING) && !scheduler_pause_exempt(PRIVATE_DATA->kind)) {
		set_reason(device, pause ? "paused" : "");
	}
	forward_pause(device);
	PRIVATE_DATA->due.dirty = true;
}

// -------------------------------------------------------------------------------- Project time accounting

// a change of the accounting changes the next decision and the plan
static void accounting_changed(indigo_device *device) {
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
}

// the text value of an item of a request, empty when the request lacks it
static const char *request_text(indigo_property *request, const char *name) {
	indigo_item *item = indigo_get_item(request, name);
	return item != NULL ? indigo_get_text_item_value(item) : "";
}

// AGENT_SCHEDULER_ACCOUNTING: the extra columns of the task list and the history follow the switch, the next decision and the plan too
static void set_accounting(indigo_device *device, indigo_property *request, bool config_reader) {
	indigo_property_copy_values(ACCOUNTING_PROPERTY, request, false);
	bool enabled = ACCOUNTING_ENABLED_ITEM->sw.value;
	ACCOUNTING_DISABLED_ITEM->sw.value = !enabled;
	bool changed = enabled != PRIVATE_DATA->accounting.enabled;
	PRIVATE_DATA->accounting.enabled = enabled;
	ACCOUNTING_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, ACCOUNTING_PROPERTY, config_reader || !changed ? NULL : enabled ? "Accounting enabled" : "Accounting disabled");
	if (!config_reader) {
		schedule_save(device);
	}
	if (changed) {
		// the history is shown in the layout of the mode
		scheduler_records_touch(&PRIVATE_DATA->records);
		PRIVATE_DATA->semester_state = 0;
		accounting_changed(device);
	}
}

// a time of the semester as AGENT_SCHEDULER_SEMESTER shows it, empty for 0
static void semester_time_text(time_t time, char *text, size_t size) {
	*text = 0;
	if (time != 0) {
		scheduler_time_to_iso(time, text, size);
	}
}

// AGENT_SCHEDULER_SEMESTER shows the semester and the queued next semester of the accounting
static void publish_semester(indigo_device *device, const char *message) {
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	char text[SCHEDULER_ISO_SIZE];
	indigo_set_text_item_value(SEMESTER_NAME_ITEM, acc->semester_name);
	semester_time_text(acc->start, text, sizeof(text));
	indigo_set_text_item_value(SEMESTER_START_ITEM, text);
	semester_time_text(acc->end, text, sizeof(text));
	indigo_set_text_item_value(SEMESTER_END_ITEM, text);
	indigo_set_text_item_value(SEMESTER_NEXT_NAME_ITEM, acc->next_set ? acc->next_name : "");
	semester_time_text(acc->next_set ? acc->next_start : 0, text, sizeof(text));
	indigo_set_text_item_value(SEMESTER_NEXT_START_ITEM, text);
	semester_time_text(acc->next_set ? acc->next_end : 0, text, sizeof(text));
	indigo_set_text_item_value(SEMESTER_NEXT_END_ITEM, text);
	SEMESTER_PROPERTY->state = INDIGO_OK_STATE;
	if (message != NULL) {
		indigo_update_property(device, SEMESTER_PROPERTY, "%s", message);
	} else {
		indigo_update_property(device, SEMESTER_PROPERTY, NULL);
	}
}

// the value of an item of the request, the published value when the request lacks it
static void semester_value(indigo_property *request, const char *name, indigo_item *published, char *value, size_t size) {
	indigo_item *item = indigo_get_item(request, name);
	snprintf(value, size, "%s", indigo_get_text_item_value(item != NULL ? item : published));
}

// AGENT_SCHEDULER_SEMESTER: an item the request lacks keeps its value; a refused semester keeps the previous one and the queue.
// A closed semester whose END is moved after now, or cleared, is open again and closes again at its END; a next semester queued after the closing of the current one follows at once, also while the accounting is off
static void set_semester(indigo_device *device, indigo_property *request, bool config_reader) {
	char name[INDIGO_VALUE_SIZE], start[INDIGO_VALUE_SIZE], end[INDIGO_VALUE_SIZE], next_name[INDIGO_VALUE_SIZE], next_start[INDIGO_VALUE_SIZE], next_end[INDIGO_VALUE_SIZE], error[INDIGO_VALUE_SIZE];
	semester_value(request, AGENT_SCHEDULER_SEMESTER_NAME_ITEM_NAME, SEMESTER_NAME_ITEM, name, sizeof(name));
	semester_value(request, AGENT_SCHEDULER_SEMESTER_START_ITEM_NAME, SEMESTER_START_ITEM, start, sizeof(start));
	semester_value(request, AGENT_SCHEDULER_SEMESTER_END_ITEM_NAME, SEMESTER_END_ITEM, end, sizeof(end));
	semester_value(request, AGENT_SCHEDULER_SEMESTER_NEXT_NAME_ITEM_NAME, SEMESTER_NEXT_NAME_ITEM, next_name, sizeof(next_name));
	semester_value(request, AGENT_SCHEDULER_SEMESTER_NEXT_START_ITEM_NAME, SEMESTER_NEXT_START_ITEM, next_start, sizeof(next_start));
	semester_value(request, AGENT_SCHEDULER_SEMESTER_NEXT_END_ITEM_NAME, SEMESTER_NEXT_END_ITEM, next_end, sizeof(next_end));
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	bool was_queued = acc->next_set;
	char old_next[SCHEDULER_SEMESTER_NAME_SIZE];
	snprintf(old_next, sizeof(old_next), "%s", acc->next_name);
	int replaced, continued, expired, added;
	scheduler_accounting_next_counts(acc, &replaced, &continued, &expired, &added);
	if (!scheduler_accounting_set_semester(acc, name, start, end, next_name, next_start, next_end, error, sizeof(error))) {
		reject(device, SEMESTER_PROPERTY, "%s", error);
		return;
	}
	time_t now = time(NULL);
	bool reopened = !config_reader && PRIVATE_DATA->semester_closed && (acc->end == 0 || acc->end > now);
	if (reopened) {
		PRIVATE_DATA->semester_closed = false;
	}
	char start_text[SCHEDULER_ISO_SIZE], end_text[SCHEDULER_ISO_SIZE], message[INDIGO_VALUE_SIZE];
	semester_time_text(acc->start, start_text, sizeof(start_text));
	semester_time_text(acc->end, end_text, sizeof(end_text));
	if (was_queued && !acc->next_set) {
		snprintf(message, sizeof(message), "Next semester '%s' cancelled, the next quotas of %d projects were discarded", old_next, replaced + added);
	} else if (acc->next_set) {
		char next_start_text[SCHEDULER_ISO_SIZE], next_end_text[SCHEDULER_ISO_SIZE];
		semester_time_text(acc->next_start, next_start_text, sizeof(next_start_text));
		semester_time_text(acc->next_end, next_end_text, sizeof(next_end_text));
		snprintf(message, sizeof(message), "Semester '%s' %s to %s, then '%s' %s to %s", acc->semester_name, *start_text ? start_text : "-", *end_text ? end_text : "open", acc->next_name, next_start_text, *next_end_text ? next_end_text : "open");
	} else {
		snprintf(message, sizeof(message), "Semester '%s' %s to %s", acc->semester_name, *start_text ? start_text : "-", *end_text ? end_text : "open");
	}
	publish_semester(device, config_reader ? NULL : message);
	if (!config_reader) {
		// the queue and the closed state are saved at once, as the closing and the switch they decide
		if (was_queued || acc->next_set || reopened) {
			schedule_save_now(device);
		} else {
			schedule_save(device);
		}
	}
	PRIVATE_DATA->semester_state = 0;
	accounting_changed(device);
	// the message of the switch goes with this property, so a client shows it as the answer
	if (!config_reader && acc->next_set && PRIVATE_DATA->semester_closed && semester_boundary(device, now, true, message, sizeof(message)) > 0) {
		indigo_send_message(device, SEMESTER_PROPERTY, "%s", message);
	}
}

void close_semester(indigo_device *device, time_t ended, char *message, size_t size) {
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	int order[SCHEDULER_MAX_PROJECTS];
	int count = scheduler_accounting_order(acc, order);
	char iso[SCHEDULER_ISO_SIZE], reason[INDIGO_VALUE_SIZE];
	scheduler_time_to_iso(ended, iso, sizeof(iso));
	snprintf(reason, sizeof(reason), "semester '%s' ended at %s, balances of %d projects follow", acc->semester_name, iso, count);
	write_event(device, RECORD_KIND_END, "", false, 0, reason);
	for (int i = 0; i < count; i++) {
		scheduler_accounting_balance_text(acc, order[i], reason, sizeof(reason));
		write_event(device, RECORD_KIND_BALANCE, acc->projects[order[i]].name, false, 0, reason);
	}
	PRIVATE_DATA->semester_closed = true;
	schedule_save_now(device);
	snprintf(message, size, "Semester '%s' ended at %s, the balances of %d projects were written", acc->semester_name, iso, count);
	INDIGO_DRIVER_LOG(DRIVER_NAME, "%s", message);
	PRIVATE_DATA->semester_state = 0;
	accounting_changed(device);
}

void switch_semester(indigo_device *device, char *message, size_t size) {
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	char old[SCHEDULER_SEMESTER_NAME_SIZE];
	snprintf(old, sizeof(old), "%s", acc->semester_name);
	int replaced, continued, expired, added, expected_replaced, expected_continued, expected_expired, expected_added;
	scheduler_accounting_next_counts(acc, &expected_replaced, &expected_continued, &expected_expired, &expected_added);
	int count = scheduler_accounting_switch(acc, &replaced, &continued, &expired, &added);
	if (count < 0) {
		return;
	}
	PRIVATE_DATA->semester_closed = false;
	publish_semester(device, NULL);
	char start[SCHEDULER_ISO_SIZE], end[SCHEDULER_ISO_SIZE], reason[INDIGO_VALUE_SIZE];
	semester_time_text(acc->start, start, sizeof(start));
	semester_time_text(acc->end, end, sizeof(end));
	snprintf(reason, sizeof(reason), "semester '%s' follows '%s', %s to %s, used time of %d projects cleared, %d quotas replaced, %d quotas continued, %d projects expired, %d projects added", acc->semester_name, old, start, *end ? end : "open", count, replaced, continued, expired, added);
	write_event(device, RECORD_KIND_SEMESTER, "", false, 0, reason);
	if (added < expected_added) {
		indigo_send_message(device, NULL, "%d projects of semester '%s' were not created: at most %d projects", expected_added - added, acc->semester_name, SCHEDULER_MAX_PROJECTS);
	}
	snprintf(message, size, "Semester '%s' %s to %s follows '%s', %d quotas replaced, %d quotas continued, %d projects expired, %d projects added, the used time of %d projects was cleared", acc->semester_name, start, *end ? end : "open", old, replaced, continued, expired, added, count);
	INDIGO_DRIVER_LOG(DRIVER_NAME, "%s", message);
	schedule_save_now(device);
	PRIVATE_DATA->semester_state = 0;
	accounting_changed(device);
}

// AGENT_SCHEDULER_SEMESTER_COMMAND.END: END becomes now when it is empty or after now, then the semester closes at once, or after the running task run while the accounting is on, and a queued next semester follows; also while the accounting is off
static void end_semester(indigo_device *device) {
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	time_t now = time(NULL);
	char error[INDIGO_VALUE_SIZE], iso[SCHEDULER_ISO_SIZE];
	int ended = scheduler_accounting_end(acc, now, error, sizeof(error));
	if (ended < 0) {
		reject(device, SEMESTER_COMMAND_PROPERTY, "%s", error);
		return;
	}
	scheduler_time_to_iso(acc->end, iso, sizeof(iso));
	SEMESTER_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
	if (ended == 0 && PRIVATE_DATA->semester_closed && !acc->next_set) {
		indigo_update_property(device, SEMESTER_COMMAND_PROPERTY, "Semester '%s' already ended at %s", acc->semester_name, iso);
		return;
	}
	if (ended > 0) {
		// a closed semester whose END was after now is closed again by this request
		PRIVATE_DATA->semester_closed = false;
		publish_semester(device, NULL);
		schedule_save_now(device);
	}
	char name[SCHEDULER_SEMESTER_NAME_SIZE], next[SCHEDULER_SEMESTER_NAME_SIZE], message[INDIGO_VALUE_SIZE];
	snprintf(name, sizeof(name), "%s", acc->semester_name);
	snprintf(next, sizeof(next), "%s", acc->next_set ? acc->next_name : "");
	int result = semester_boundary(device, now, true, message, sizeof(message));
	if (result == 3) {
		indigo_update_property(device, SEMESTER_COMMAND_PROPERTY, "Semester '%s' ended at %s, the balances are written when task '%s' ends%s%s%s", name, iso, PRIVATE_DATA->tasks[PRIVATE_DATA->current].header.name, *next ? ", then semester '" : "", next, *next ? "' follows" : "");
	} else if (result > 0) {
		indigo_update_property(device, SEMESTER_COMMAND_PROPERTY, "%s", message);
	} else {
		indigo_update_property(device, SEMESTER_COMMAND_PROPERTY, "Semester '%s' ended at %s", name, iso);
	}
	PRIVATE_DATA->semester_state = 0;
	accounting_changed(device);
}

// AGENT_SCHEDULER_SEMESTER_COMMAND: RESET starts a new semester, refused while a task runs and after the END of the semester; a semester that has begun is closed first. END ends the semester now
static void semester_command(indigo_device *device, indigo_property *request) {
	indigo_item *item = indigo_get_item(request, AGENT_SCHEDULER_SEMESTER_COMMAND_RESET_ITEM_NAME);
	indigo_item *end_item = indigo_get_item(request, AGENT_SCHEDULER_SEMESTER_COMMAND_END_ITEM_NAME);
	SEMESTER_COMMAND_RESET_ITEM->sw.value = SEMESTER_COMMAND_END_ITEM->sw.value = false;
	if (end_item != NULL && end_item->sw.value) {
		end_semester(device);
		return;
	}
	if (item == NULL || !item->sw.value) {
		SEMESTER_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, SEMESTER_COMMAND_PROPERTY, NULL);
		return;
	}
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	time_t now = time(NULL);
	if (task_run_in_progress(device)) {
		reject(device, SEMESTER_COMMAND_PROPERTY, "Semester reset refused: task '%s' is running", PRIVATE_DATA->tasks[PRIVATE_DATA->current].header.name);
		return;
	}
	if (acc->end != 0 && acc->end <= now) {
		char end[SCHEDULER_ISO_SIZE];
		scheduler_time_to_iso(acc->end, end, sizeof(end));
		reject(device, SEMESTER_COMMAND_PROPERTY, "Semester reset refused: the semester ended at %s, set a new END or clear it", end);
		return;
	}
	if (*acc->semester_name == 0) {
		reject(device, SEMESTER_COMMAND_PROPERTY, "Semester reset refused: the semester needs a name");
		return;
	}
	if (!PRIVATE_DATA->semester_closed && acc->start != 0 && acc->start <= now) {
		char message[INDIGO_VALUE_SIZE];
		close_semester(device, now, message, sizeof(message));
		indigo_send_message(device, NULL, "%s", message);
	}
	int count = scheduler_accounting_reset(acc, now);
	PRIVATE_DATA->semester_closed = false;
	char start[SCHEDULER_ISO_SIZE], reason[INDIGO_VALUE_SIZE];
	scheduler_time_to_iso(acc->start, start, sizeof(start));
	indigo_set_text_item_value(SEMESTER_START_ITEM, start);
	SEMESTER_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, SEMESTER_PROPERTY, NULL);
	snprintf(reason, sizeof(reason), "semester '%s' started at %s, used time of %d projects cleared", acc->semester_name, start, count);
	write_event(device, RECORD_KIND_SEMESTER, "", false, 0, reason);
	schedule_save_now(device);
	SEMESTER_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, SEMESTER_COMMAND_PROPERTY, "Semester '%s' started, the used time of %d projects was cleared", acc->semester_name, count);
	PRIVATE_DATA->semester_state = 0;
	accounting_changed(device);
}

// the CONTINUES value of a request, "yes" or "no" without regard to ASCII case and the spaces around: -1 for empty (keep), 0 for "no", 1 for "yes", -2 for any other text
static int continues_value(const char *text) {
	char value[8];
	while (*text == ' ' || *text == '\t') {
		text++;
	}
	size_t end = strlen(text);
	while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
		end--;
	}
	if (end == 0) {
		return -1;
	}
	if (end >= sizeof(value)) {
		return -2;
	}
	for (size_t i = 0; i < end; i++) {
		value[i] = (text[i] >= 'A' && text[i] <= 'Z') ? (char)(text[i] - 'A' + 'a') : text[i];
	}
	value[end] = 0;
	return !strcmp(value, "yes") ? 1 : !strcmp(value, "no") ? 0 : -2;
}

// AGENT_SCHEDULER_PROJECT: adds or changes a project; USED and EXPIRED are honoured only from the configuration, like ADD_TASK.STATUS, which also restores a project whose ID breaks the project ID rule
static void set_project(indigo_device *device, indigo_property *request, bool config_reader) {
	char name[INDIGO_VALUE_SIZE], quota_text[INDIGO_VALUE_SIZE], adjust_text[INDIGO_VALUE_SIZE], note[INDIGO_VALUE_SIZE], used_text[INDIGO_VALUE_SIZE], next_text[INDIGO_VALUE_SIZE], title[INDIGO_VALUE_SIZE], continues_text[INDIGO_VALUE_SIZE], expired_text[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(name, request_text(request, AGENT_SCHEDULER_PROJECT_PROJECT_ITEM_NAME));
	INDIGO_COPY_VALUE(next_text, request_text(request, AGENT_SCHEDULER_PROJECT_NEXT_QUOTA_ITEM_NAME));
	INDIGO_COPY_VALUE(quota_text, request_text(request, AGENT_SCHEDULER_PROJECT_QUOTA_ITEM_NAME));
	INDIGO_COPY_VALUE(adjust_text, request_text(request, AGENT_SCHEDULER_PROJECT_ADJUST_ITEM_NAME));
	INDIGO_COPY_VALUE(note, request_text(request, AGENT_SCHEDULER_PROJECT_NOTE_ITEM_NAME));
	INDIGO_COPY_VALUE(used_text, config_reader ? request_text(request, AGENT_SCHEDULER_PROJECT_USED_ITEM_NAME) : "");
	INDIGO_COPY_VALUE(title, request_text(request, AGENT_SCHEDULER_PROJECT_TITLE_ITEM_NAME));
	INDIGO_COPY_VALUE(continues_text, request_text(request, AGENT_SCHEDULER_PROJECT_CONTINUES_ITEM_NAME));
	INDIGO_COPY_VALUE(expired_text, config_reader ? request_text(request, AGENT_SCHEDULER_PROJECT_EXPIRED_ITEM_NAME) : "");
	for (int i = 0; i < PROJECT_PROPERTY->count; i++) {
		indigo_set_text_item_value(PROJECT_PROPERTY->items + i, "");
	}
	// the note is one line of the history
	for (char *c = note; *c; c++) {
		if (*c == '\t' || *c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
	long long quota = 0, adjust = 0, used = 0;
	bool has_quota = *quota_text != 0, has_adjust = *adjust_text != 0, has_used = *used_text != 0;
	if (has_quota && !scheduler_hours_parse(quota_text, 0, SCHEDULER_HOURS_LIMIT, &quota)) {
		reject(device, PROJECT_PROPERTY, "Project '%s' rejected: QUOTA '%s' is not a number of hours from 0 to %d", name, quota_text, SCHEDULER_HOURS_LIMIT);
		return;
	}
	if (has_adjust && !scheduler_hours_parse(adjust_text, -SCHEDULER_HOURS_LIMIT, SCHEDULER_HOURS_LIMIT, &adjust)) {
		reject(device, PROJECT_PROPERTY, "Project '%s' rejected: ADJUST '%s' is not a number of hours from -%d to %d", name, adjust_text, SCHEDULER_HOURS_LIMIT, SCHEDULER_HOURS_LIMIT);
		return;
	}
	if (has_used && !scheduler_hours_parse(used_text, 0, 1e9, &used)) {
		reject(device, PROJECT_PROPERTY, "Project '%s' rejected: USED '%s' is not a number of hours", name, used_text);
		return;
	}
	int continues = continues_value(continues_text);
	if (continues == -2) {
		reject(device, PROJECT_PROPERTY, "Project '%s' rejected: CONTINUES must be 'yes' or 'no'", name);
		return;
	}
	bool has_title = *title != 0 && strspn(title, " \t") < strlen(title), has_continues = continues >= 0, expired = continues_value(expired_text) == 1;
	// NEXT_QUOTA: a quota of the queued next semester, "-" removes it
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	long long next_quota = 0;
	bool has_next = *next_text != 0, clear_next = !strcmp(next_text, "-");
	if (has_next && !clear_next && !scheduler_hours_parse(next_text, 0, SCHEDULER_HOURS_LIMIT, &next_quota)) {
		reject(device, PROJECT_PROPERTY, "Project '%s' rejected: NEXT_QUOTA '%s' is not a number of hours from 0 to %d", name, next_text, SCHEDULER_HOURS_LIMIT);
		return;
	}
	if (has_next && !acc->next_set) {
		reject(device, PROJECT_PROPERTY, "Project '%s' rejected: no next semester is queued", name);
		return;
	}
	char error[INDIGO_VALUE_SIZE];
	if (scheduler_accounting_find(acc, name) < 0 && !has_quota) {
		int next = scheduler_accounting_find_next(acc, name);
		if (has_adjust && next >= 0) {
			reject(device, PROJECT_PROPERTY, "Project '%s' rejected: it begins with the next semester, an ADJUST needs a current project", name);
			return;
		}
		// a next-only project begins with the next semester; its title and flag change without a quota
		if (!has_adjust && !has_used && ((has_next && (!clear_next || next >= 0)) || (!has_next && next >= 0 && (has_title || has_continues)))) {
			char stored[INDIGO_VALUE_SIZE];
			INDIGO_COPY_VALUE(stored, next >= 0 ? acc->next_quotas[next].name : "");
			if (!scheduler_accounting_set_next_quota(acc, name, config_reader, has_next && !clear_next, clear_next, next_quota, title, continues, error, sizeof(error))) {
				reject(device, PROJECT_PROPERTY, "%s", error);
				return;
			}
			if (config_reader && !scheduler_project_id_valid(name)) {
				INDIGO_DRIVER_LOG(DRIVER_NAME, "Project '%s' does not follow the project ID rule (1 to %d ASCII letters, digits, dots and dashes)", name, SCHEDULER_FITS_TEXT_SIZE - 1);
			}
			PROJECT_PROPERTY->state = INDIGO_OK_STATE;
			accounting_changed(device);
			if (config_reader) {
				indigo_update_property(device, PROJECT_PROPERTY, NULL);
				return;
			}
			schedule_save(device);
			if (clear_next) {
				indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' deleted from the next semester", stored);
			} else {
				scheduler_next_quota *entry = acc->next_quotas + scheduler_accounting_find_next(acc, name);
				char next_hours[32];
				scheduler_hours_text(entry->quota, false, next_hours, sizeof(next_hours));
				if (!has_next && has_title && !has_continues && *entry->title) {
					indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' title '%s'", entry->name, entry->title);
				} else if (!has_next && has_title && !has_continues) {
					indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' title cleared", entry->name);
				} else {
					indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' next quota %s", entry->name, next_hours);
				}
			}
			return;
		}
	}
	int slot = scheduler_accounting_set(acc, name, config_reader, has_quota, quota, has_adjust, adjust, note, has_used, used, title, continues, error, sizeof(error));
	if (slot < 0) {
		reject(device, PROJECT_PROPERTY, "%s", error);
		return;
	}
	scheduler_project *project = acc->projects + slot;
	if (expired) {
		project->expired = true;
	}
	if (config_reader && !scheduler_project_id_valid(project->name)) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "Project '%s' does not follow the project ID rule (1 to %d ASCII letters, digits, dots and dashes)", project->name, SCHEDULER_FITS_TEXT_SIZE - 1);
	}
	// a current project and a queued semester: the quota is set or removed without a refusal
	if (has_next && !scheduler_accounting_set_next_quota(acc, project->name, true, !clear_next, clear_next, next_quota, NULL, -1, error, sizeof(error))) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s", error);
	}
	PROJECT_PROPERTY->state = INDIGO_OK_STATE;
	accounting_changed(device);
	if (config_reader) {
		indigo_update_property(device, PROJECT_PROPERTY, NULL);
		return;
	}
	char quota_hours[32], used_hours[32];
	scheduler_hours_text(project->quota, false, quota_hours, sizeof(quota_hours));
	scheduler_hours_text(project->used_time, false, used_hours, sizeof(used_hours));
	if (has_adjust) {
		char adjust_hours[32], reason[INDIGO_VALUE_SIZE];
		scheduler_hours_text(adjust, true, adjust_hours, sizeof(adjust_hours));
		snprintf(reason, sizeof(reason), "project '%s' adjusted by %s: %s", project->name, adjust_hours, note);
		write_event(device, RECORD_KIND_ADJUST, project->name, true, adjust, reason);
		schedule_save_now(device);
		indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' adjusted by %s (%s), used %s of %s", project->name, adjust_hours, note, used_hours, quota_hours);
	} else if (has_next && clear_next) {
		schedule_save(device);
		indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' has no quota in the next semester, it %s", project->name, project->continues ? "continues with its quota" : "expires at the switch");
	} else if (has_next) {
		char next_hours[32];
		scheduler_hours_text(next_quota, false, next_hours, sizeof(next_hours));
		schedule_save(device);
		indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' quota %s, used %s, next quota %s", project->name, quota_hours, used_hours, next_hours);
	} else if (has_title && !has_quota && !has_continues && *project->title) {
		schedule_save(device);
		indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' title '%s'", project->name, project->title);
	} else if (has_title && !has_quota && !has_continues) {
		schedule_save(device);
		indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' title cleared", project->name);
	} else {
		schedule_save(device);
		indigo_update_property(device, PROJECT_PROPERTY, "Project '%s' quota %s, used %s", project->name, quota_hours, used_hours);
	}
}

// AGENT_SCHEDULER_DELETE_PROJECT: the tasks of the project then show "unknown project", a run of it still going on is not charged
static void delete_project(indigo_device *device, indigo_property *request) {
	char name[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(name, request_text(request, AGENT_SCHEDULER_DELETE_PROJECT_PROJECT_ITEM_NAME));
	indigo_set_text_item_value(DELETE_PROJECT_PROJECT_ITEM, "");
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	int slot = scheduler_accounting_find(acc, name);
	int next = scheduler_accounting_find_next(acc, name);
	if (slot < 0 && next < 0) {
		reject(device, DELETE_PROJECT_PROPERTY, "Project '%s' not found", name);
		return;
	}
	char stored[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(stored, slot >= 0 ? acc->projects[slot].name : acc->next_quotas[next].name);
	DELETE_PROJECT_PROPERTY->state = INDIGO_OK_STATE;
	// the quota of the next semester goes with the project
	if (slot >= 0) {
		scheduler_accounting_delete(acc, name);
		indigo_update_property(device, DELETE_PROJECT_PROPERTY, next >= 0 ? "Project '%s' deleted, also from the next semester" : "Project '%s' deleted", stored);
	} else {
		scheduler_accounting_delete_next(acc, name);
		indigo_update_property(device, DELETE_PROJECT_PROPERTY, "Project '%s' deleted from the next semester", stored);
	}
	schedule_save(device);
	accounting_changed(device);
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
	// a task deleted after the request was queued leaves its slot free or to a new task, whose property is the same object under another name
	bool task_target = false, task_found = false;
	for (int i = 0; i < MAX_TASKS && !task_target; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->property == command->target) {
			task_target = true;
			task_found = task->used && task->stored && indigo_property_match_changeable(task->property, request);
		}
	}
	if (task_target && !task_found) {
		int id = 0;
		sscanf(request->name, AGENT_SCHEDULER_TASK_PROPERTY_NAME, &id);
		indigo_send_message(device, ALERT_PROPERTY, "Task #%d no longer exists", id);
		indigo_release_property(request);
		free(command);
		pass_unless_restoring(device);
		return;
	}
	// INDIGO publishes only updates that change something, so the request is acknowledged as Busy first
	// the process properties publish the request themselves, with its switch on
	if (command->target->defined && command->target != START_PROCESS_PROPERTY && command->target != ABORT_PROCESS_PROPERTY && command->target != PAUSE_PROCESS_PROPERTY) {
		command->target->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, command->target, NULL);
	}
	if (indigo_property_match_changeable(ADD_TASK_PROPERTY, request)) {
		add_task(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(DELETE_TASK_PROPERTY, request)) {
		delete_task(device, request);
	} else if (indigo_property_match_changeable(URGENT_TASK_PROPERTY, request)) {
		urgent_task(device, request);
	} else if (indigo_property_match_changeable(RESET_TASK_PROPERTY, request)) {
		reset_task_command(device, request);
	} else if (indigo_property_match_changeable(TASK_COMMAND_PROPERTY, request)) {
		all_tasks_command(device, request);
	} else if (indigo_property_match_changeable(START_PROCESS_PROPERTY, request)) {
		start_process(device, request);
	} else if (indigo_property_match_changeable(ABORT_PROCESS_PROPERTY, request)) {
		abort_process(device, request);
	} else if (indigo_property_match_changeable(PAUSE_PROCESS_PROPERTY, request)) {
		pause_process(device, request);
	} else if (indigo_property_match_changeable(HOOKS_PROPERTY, request)) {
		// any value is accepted; AGENT_SCHEDULER_HOOKS is Alert while an item names no task or the task defaults are invalid, see check_hooks(); the next pass validates changed task defaults
		indigo_property_copy_values(HOOKS_PROPERTY, request, false);
		if (command->config_reader) {
			// the restore replays the hooks before the tasks, they are checked at the first pass after the restore
			HOOKS_PROPERTY->state = INDIGO_OK_STATE;
			INDIGO_COPY_VALUE(PRIVATE_DATA->hooks_message, "");
			PRIVATE_DATA->hooks_dirty = true;
			indigo_update_property(device, HOOKS_PROPERTY, NULL);
		} else {
			check_hooks(device);
			schedule_save(device);
		}
		// a task named as a hook, or no longer named, is judged again
		for (int i = 0; i < MAX_TASKS; i++) {
			if (PRIVATE_DATA->tasks[i].used) {
				update_reachability(device, PRIVATE_DATA->tasks + i);
			}
		}
		PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	} else if (indigo_property_match_changeable(ACCOUNTING_PROPERTY, request)) {
		set_accounting(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(SEMESTER_PROPERTY, request)) {
		set_semester(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(SEMESTER_COMMAND_PROPERTY, request)) {
		semester_command(device, request);
	} else if (indigo_property_match_changeable(PROJECT_PROPERTY, request)) {
		set_project(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(DELETE_PROJECT_PROPERTY, request)) {
		delete_project(device, request);
	} else if (indigo_property_match_changeable(CLEAR_HISTORY_PROPERTY, request)) {
		CLEAR_HISTORY_ITEM->sw.value = false;
		if (clear_history(device)) {
			CLEAR_HISTORY_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, CLEAR_HISTORY_PROPERTY, NULL);
			schedule_save(device);
		} else {
			reject(device, CLEAR_HISTORY_PROPERTY, "The history log could not be cleared, the history is kept");
		}
	} else if (indigo_property_match_changeable(TIMELINE_HISTORY_WINDOW_PROPERTY, request)) {
		indigo_property_copy_values(TIMELINE_HISTORY_WINDOW_PROPERTY, request, false);
		TIMELINE_HISTORY_WINDOW_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, TIMELINE_HISTORY_WINDOW_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
	} else if (indigo_property_match_changeable(HISTORY_LENGTH_PROPERTY, request)) {
		indigo_property_copy_values(HISTORY_LENGTH_PROPERTY, request, false);
		set_history_length(device, (int)HISTORY_LENGTH_ITEM->number.value);
		HISTORY_LENGTH_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, HISTORY_LENGTH_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
	} else if (indigo_property_match_changeable(RESTORE_STATE_PROPERTY, request)) {
		if (command->config_reader) {
			restore_state(device, request);
			RESTORE_STATE_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, RESTORE_STATE_PROPERTY, NULL);
		} else {
			reject(device, RESTORE_STATE_PROPERTY, "The state is restored only from the configuration");
		}
	} else if (indigo_property_match_changeable(NIGHT_PROPERTY, request)) {
		indigo_property_copy_values(NIGHT_PROPERTY, request, false);
		NIGHT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, NIGHT_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	} else if (indigo_property_match_changeable(STRATEGY_PROPERTY, request)) {
		indigo_property_copy_values(STRATEGY_PROPERTY, request, false);
		STRATEGY_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, STRATEGY_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->visibility_count = 0;
		PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	} else if (indigo_property_match_changeable(SAFETY_MISSING_PROPERTY, request)) {
		indigo_property_copy_values(SAFETY_MISSING_PROPERTY, request, false);
		SAFETY_MISSING_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, SAFETY_MISSING_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	} else if (indigo_property_match_changeable(SETTINGS_PROPERTY, request)) {
		change_settings(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(OPERATION_DURATIONS_PROPERTY, request)) {
		// the durations and overheads apply to the estimates made after the change
		indigo_property_copy_values(OPERATION_DURATIONS_PROPERTY, request, false);
		OPERATION_DURATIONS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, OPERATION_DURATIONS_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
	} else if (indigo_property_match_changeable(DATA_PROPERTY, request)) {
		indigo_property_copy_values(DATA_PROPERTY, request, false);
		DATA_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, DATA_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
	} else if (indigo_property_match_changeable(DATA_DIR_PROPERTY, request)) {
		// BASE is the SUBDIR prefix of the task folders; any absolute BASE (as an earlier version used) is accepted and migrated or used in DIR when a task runs,
		// only a relative BASE with a '.' or '..' folder or with %nS, %I or %M is refused
		indigo_item *base = indigo_get_item(request, AGENT_SCHEDULER_DATA_DIR_BASE_ITEM_NAME);
		if (base != NULL && !scheduler_base_valid(indigo_get_text_item_value(base))) {
			DATA_DIR_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, DATA_DIR_PROPERTY, "The relative base folder '%s' must not have a '.' or '..' folder or %%nS, %%I or %%M", indigo_get_text_item_value(base));
		} else {
			indigo_property_copy_values(DATA_DIR_PROPERTY, request, false);
			DATA_DIR_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, DATA_DIR_PROPERTY, NULL);
			if (!command->config_reader) {
				schedule_save(device);
			}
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
	pass_unless_restoring(device);
}
