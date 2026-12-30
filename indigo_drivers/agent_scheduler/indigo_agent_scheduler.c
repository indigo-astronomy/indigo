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

// TODO: make it filter agent and add related agents

/** INDIGO Scheduler agent
 \file indigo_agent_scheduler.c
 */

#define DRIVER_VERSION 0x03000069
#define CONFLICTING_DRIVER "indigo_agent_planner"

#include <indigo/indigo_client.h>

#include "indigo_agent_scheduler_internal.h"

const char *role_item_names[ROLE_COUNT] = { AGENT_SCHEDULER_AGENTS_SCRIPTING_ITEM_NAME, AGENT_SCHEDULER_AGENTS_IMAGER_ITEM_NAME, AGENT_SCHEDULER_AGENTS_MOUNT_ITEM_NAME, AGENT_SCHEDULER_AGENTS_GUIDER_ITEM_NAME, AGENT_SCHEDULER_AGENTS_AUX_ITEM_NAME, AGENT_SCHEDULER_AGENTS_SOLVER_ITEM_NAME };

const char *role_item_labels[ROLE_COUNT] = { "Scripting agent", "Imager agent", "Mount agent", "Guider agent", "Auxiliary agent", "Solver agent (empty = automatic)" };

static const char *role_list_names[ROLE_COUNT] = { AGENT_SCHEDULER_SCRIPTING_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_IMAGER_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_MOUNT_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_GUIDER_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_AUX_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_SOLVER_AGENT_LIST_PROPERTY_NAME };

static const char *role_list_labels[ROLE_COUNT] = { "Scripting agents", "Imager agents", "Mount agents", "Guider agents", "Auxiliary agents", "Solver agents" };

const agent_role owner_item_roles[OWNER_COUNT] = { ROLE_SCRIPTING, ROLE_IMAGER, ROLE_MOUNT, ROLE_GUIDER, ROLE_SOLVER };

static indigo_device *agent_device = NULL;
indigo_client *agent_client = NULL;

// -------------------------------------------------------------------------------- Helpers

// the model the selection reads: the tasks, the hook names, the settings and the run in progress
void build_model(indigo_device *device, scheduler_model *model) {
	model->tasks = PRIVATE_DATA->tasks;
	model->slots = PRIVATE_DATA->slots;
	model->slot_count = PRIVATE_DATA->slot_count;
	model->hooks[RUN_TASK] = NULL;
	model->hooks[RUN_STARTUP_HOOK] = indigo_get_text_item_value(HOOKS_STARTUP_ITEM);
	model->hooks[RUN_SHUTDOWN_HOOK] = indigo_get_text_item_value(HOOKS_SHUTDOWN_ITEM);
	model->hooks[RUN_NIGHT_START_HOOK] = indigo_get_text_item_value(HOOKS_NIGHT_START_ITEM);
	model->hooks[RUN_NIGHT_END_HOOK] = indigo_get_text_item_value(HOOKS_NIGHT_END_ITEM);
	model->hooks[RUN_IDLE_HOOK] = indigo_get_text_item_value(HOOKS_IDLE_ITEM);
	model->hooks[RUN_RESUME_HOOK] = indigo_get_text_item_value(HOOKS_RESUME_ITEM);
	model->hooks[RUN_UNSAFE_HOOK] = indigo_get_text_item_value(HOOKS_UNSAFE_ITEM);
	model->hooks[RUN_SAFE_HOOK] = indigo_get_text_item_value(HOOKS_SAFE_ITEM);
	model->defaults = indigo_get_text_item_value(HOOKS_DEFAULTS_ITEM);
	model->sky = &PRIVATE_DATA->sky;
	model->setting_weight = SETTINGS_SETTING_WEIGHT_ITEM->number.value;
	model->altitude_weight = SETTINGS_ALTITUDE_WEIGHT_ITEM->number.value;
	model->lookahead_weight = SETTINGS_LOOKAHEAD_WEIGHT_ITEM->number.value;
	model->visibility = STRATEGY_VISIBILITY_ITEM->sw.value;
	model->estimate_slot = PRIVATE_DATA->estimate_slot;
	model->phase = PRIVATE_DATA->phase;
	model->kind = PRIVATE_DATA->kind;
	model->current = PRIVATE_DATA->current;
	model->run_start = PRIVATE_DATA->run_start;
	model->run_to_end = !preemption_allowed(device);
	model->paused = PRIVATE_DATA->paused;
	model->conditions = &PRIVATE_DATA->conditions;
	model->conditions_hold = SETTINGS_CONDITIONS_HOLD_ITEM->number.value * 60;
	model->accounting = PRIVATE_DATA->accounting.enabled ? &PRIVATE_DATA->accounting : NULL;
	model->now = time(NULL);
}

// a task named in AGENT_SCHEDULER_HOOKS, also as the task defaults, or of the hook priority class, neither is ever selected as an ordinary task
bool is_hook(indigo_device *device, scheduler_task *task) {
	scheduler_model model;
	build_model(device, &model);
	return scheduler_is_hook(&model, task);
}

// the slot of the task a command or a hook names by "#<id>" or by its name, -1 if none
int find_task(indigo_device *device, const char *reference) {
	if (*reference == '#') {
		int id = scheduler_reference_id(reference);
		return id > 0 ? task_slot(device, id) : -1;
	}
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
		if (scheduler_task_matches(task, reference)) {
			return PRIVATE_DATA->slots[i];
		}
	}
	return -1;
}

// the slot of the task with the ID, -1 if none; the slots are kept in task ID order
int task_slot(indigo_device *device, int id) {
	int low = 0, high = PRIVATE_DATA->slot_count - 1;
	while (low <= high) {
		int middle = (low + high) / 2;
		int found = PRIVATE_DATA->tasks[PRIVATE_DATA->slots[middle]].id;
		if (found == id) {
			return PRIVATE_DATA->slots[middle];
		}
		if (found < id) {
			low = middle + 1;
		} else {
			high = middle - 1;
		}
	}
	return -1;
}

// a name is taken by a task or by the pending rename of a running task
bool name_taken(indigo_device *device, const char *name, int except) {
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (i == except || !task->used) {
			continue;
		}
		if (!strcasecmp(task->header.name, name) || (task->pending_text && !strcasecmp(task->pending_header.name, name))) {
			return true;
		}
	}
	return false;
}

// -------------------------------------------------------------------------------- Agents

// the configured agent of a role, read by the handler
const char *agent_name(indigo_device *device, agent_role role) {
	return indigo_get_text_item_value(AGENTS_PROPERTY->items + role);
}

// -------------------------------------------------------------------------------- INDIGO agent device implementation

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result agent_device_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_AGENT) == INDIGO_OK) {
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_ADD_TASK
		ADD_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADD_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Add task", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (ADD_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(ADD_TASK_TASK_ITEM, AGENT_SCHEDULER_ADD_TASK_TASK_ITEM_NAME, "Task", "");
		indigo_init_text_item(ADD_TASK_STATUS_ITEM, AGENT_SCHEDULER_ADD_TASK_STATUS_ITEM_NAME, "Status (configuration only)", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DELETE_TASK
		DELETE_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DELETE_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Delete task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (DELETE_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(DELETE_TASK_NAME_ITEM, AGENT_SCHEDULER_DELETE_TASK_NAME_ITEM_NAME, "Name", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_URGENT_TASK
		URGENT_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_URGENT_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Submit urgent task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (URGENT_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(URGENT_TASK_TASK_ITEM, AGENT_SCHEDULER_URGENT_TASK_TASK_ITEM_NAME, "Task", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASKS
		TASKS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_TASKS_PROPERTY_NAME, SCHEDULER_GROUP, "Tasks", INDIGO_OK_STATE, INDIGO_RO_PERM, 1 + MAX_TASKS);
		if (TASKS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(TASKS_HEADER_ITEM, AGENT_SCHEDULER_TASKS_HEADER_ITEM_NAME, "Header", SCHEDULER_TASKS_HEADER);
		TASKS_PROPERTY->count = 1;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_RESET_TASK
		RESET_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_RESET_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Reset task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (RESET_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(RESET_TASK_NAME_ITEM, AGENT_SCHEDULER_RESET_TASK_NAME_ITEM_NAME, "Name", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_COMMAND
		TASK_COMMAND_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_TASK_COMMAND_PROPERTY_NAME, SCHEDULER_GROUP, "Task command", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 2);
		if (TASK_COMMAND_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(TASK_COMMAND_RESET_ALL_ITEM, AGENT_SCHEDULER_TASK_COMMAND_RESET_ALL_ITEM_NAME, "Reset all", false);
		indigo_init_switch_item(TASK_COMMAND_DELETE_ALL_ITEM, AGENT_SCHEDULER_TASK_COMMAND_DELETE_ALL_ITEM_NAME, "Delete all", false);
		INDIGO_COPY_VALUE(TASK_COMMAND_RESET_ALL_ITEM->hints, "warn_on_set:\"Reset the progress of all tasks?\";");
		INDIGO_COPY_VALUE(TASK_COMMAND_DELETE_ALL_ITEM->hints, "warn_on_set:\"Delete all tasks except the hooks?\";");
		// -------------------------------------------------------------------------------- AGENT_START_PROCESS
		START_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_MAIN_GROUP, "Start process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (START_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(START_PROCESS_START_ITEM, AGENT_SCHEDULER_START_ITEM_NAME, "Start", false);
		// -------------------------------------------------------------------------------- AGENT_ABORT_PROCESS
		ABORT_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_MAIN_GROUP, "Abort process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 3);
		if (ABORT_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(ABORT_PROCESS_ABORT_ITEM, AGENT_ABORT_PROCESS_ITEM_NAME, "Abort", false);
		indigo_init_switch_item(ABORT_PROCESS_GRACEFUL_STOP_ITEM, AGENT_SCHEDULER_GRACEFUL_STOP_ITEM_NAME, "Stop after the running task", false);
		indigo_init_switch_item(ABORT_PROCESS_ABORT_TASK_ITEM, AGENT_SCHEDULER_ABORT_TASK_ITEM_NAME, "Abort task", false);
		// -------------------------------------------------------------------------------- AGENT_PAUSE_PROCESS
		PAUSE_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_PAUSE_PROCESS_PROPERTY_NAME, AGENT_MAIN_GROUP, "Pause process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 1);
		if (PAUSE_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(PAUSE_PROCESS_WAIT_ITEM, AGENT_PAUSE_PROCESS_WAIT_ITEM_NAME, "Pause", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_STATE
		STATE_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_STATE_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduler state", INDIGO_IDLE_STATE, INDIGO_RO_PERM, 5);
		if (STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(STATE_DONE_ITEM, AGENT_SCHEDULER_STATE_DONE_ITEM_NAME, "Done", 0, MAX_TASKS, 1, 0);
		indigo_init_number_item(STATE_FAILED_ITEM, AGENT_SCHEDULER_STATE_FAILED_ITEM_NAME, "Failed or expired", 0, MAX_TASKS, 1, 0);
		indigo_init_number_item(STATE_URGENT_DONE_ITEM, AGENT_SCHEDULER_STATE_URGENT_DONE_ITEM_NAME, "Urgent done", 0, MAX_URGENT_COUNT, 1, 0);
		indigo_init_number_item(STATE_URGENT_FAILED_ITEM, AGENT_SCHEDULER_STATE_URGENT_FAILED_ITEM_NAME, "Urgent failed or expired", 0, MAX_URGENT_COUNT, 1, 0);
		indigo_init_number_item(STATE_TOTAL_ITEM, AGENT_SCHEDULER_STATE_TOTAL_ITEM_NAME, "Total", 0, MAX_TASKS, 1, 0);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_CURRENT
		CURRENT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_CURRENT_PROPERTY_NAME, SCHEDULER_GROUP, "Current task", INDIGO_OK_STATE, INDIGO_RO_PERM, 3);
		if (CURRENT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(CURRENT_CURRENT_ITEM, AGENT_SCHEDULER_CURRENT_CURRENT_ITEM_NAME, "Running task", "");
		indigo_init_text_item(CURRENT_REASON_ITEM, AGENT_SCHEDULER_CURRENT_REASON_ITEM_NAME, "Waiting because", "");
		indigo_init_text_item(CURRENT_STATE_ITEM, AGENT_SCHEDULER_CURRENT_STATE_ITEM_NAME, "Scheduler state", "IDLE");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_PROGRESS
		TASK_PROGRESS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_TASK_PROGRESS_PROPERTY_NAME, SCHEDULER_GROUP, "Task progress", INDIGO_OK_STATE, INDIGO_RO_PERM, 1);
		if (TASK_PROGRESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(TASK_PROGRESS_PROGRESS_ITEM, AGENT_SCHEDULER_TASK_PROGRESS_PROGRESS_ITEM_NAME, "Progress (%)", 0, 100, 1, 0);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_SETTINGS
		SETTINGS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_SETTINGS_PROPERTY_NAME, SETTINGS_GROUP, "Scheduler settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 16);
		if (SETTINGS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(SETTINGS_IDLE_CHECK_ITEM, AGENT_SCHEDULER_SETTINGS_IDLE_CHECK_INTERVAL_ITEM_NAME, "Check interval (s)", 1, 3600, 1, 30);
		indigo_init_number_item(SETTINGS_STOP_TIMEOUT_ITEM, AGENT_SCHEDULER_SETTINGS_STOP_TIMEOUT_ITEM_NAME, "Stop timeout (s)", 1, 3600, 1, 60);
		indigo_init_number_item(SETTINGS_START_TIMEOUT_ITEM, AGENT_SCHEDULER_SETTINGS_START_TIMEOUT_ITEM_NAME, "Start timeout (s)", 1, 600, 1, 10);
		indigo_init_number_item(SETTINGS_SETTING_WEIGHT_ITEM, AGENT_SCHEDULER_SETTINGS_SETTING_WEIGHT_ITEM_NAME, "Setting soonest weight", 0, 4, 0.1, 1);
		indigo_init_number_item(SETTINGS_ALTITUDE_WEIGHT_ITEM, AGENT_SCHEDULER_SETTINGS_ALTITUDE_WEIGHT_ITEM_NAME, "Altitude weight", 0, 4, 0.1, 1);
		indigo_init_number_item(SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM, AGENT_SCHEDULER_SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM_NAME, "Meridian flip penalty (min)", 0, 120, 1, 10);
		indigo_init_number_item(SETTINGS_IDLE_HOOK_DELAY_ITEM, AGENT_SCHEDULER_SETTINGS_IDLE_HOOK_DELAY_ITEM_NAME, "Idle hook delay (min)", 0, 1440, 1, 30);
		indigo_init_number_item(SETTINGS_NIGHT_START_OFFSET_ITEM, AGENT_SCHEDULER_SETTINGS_NIGHT_START_OFFSET_ITEM_NAME, "Night start offset (min)", -SCHEDULER_NIGHT_OFFSET_LIMIT, SCHEDULER_NIGHT_OFFSET_LIMIT, 1, 0);
		indigo_init_number_item(SETTINGS_NIGHT_END_OFFSET_ITEM, AGENT_SCHEDULER_SETTINGS_NIGHT_END_OFFSET_ITEM_NAME, "Night end offset (min)", -SCHEDULER_NIGHT_OFFSET_LIMIT, SCHEDULER_NIGHT_OFFSET_LIMIT, 1, 0);
		indigo_init_number_item(SETTINGS_SAFE_DELAY_ITEM, AGENT_SCHEDULER_SETTINGS_SAFE_DELAY_ITEM_NAME, "Safe delay (min)", 0, 1440, 0.1, 10);
		indigo_init_number_item(SETTINGS_MIN_ALTITUDE_ITEM, AGENT_SCHEDULER_SETTINGS_MIN_ALTITUDE_ITEM_NAME, "Minimum altitude (°)", 0, 90, 1, 20);
		indigo_init_number_item(SETTINGS_MAX_ALTITUDE_ITEM, AGENT_SCHEDULER_SETTINGS_MAX_ALTITUDE_ITEM_NAME, "Maximum altitude (°)", 0, 90, 1, 90);
		indigo_init_number_item(SETTINGS_LOOKAHEAD_WEIGHT_ITEM, AGENT_SCHEDULER_SETTINGS_LOOKAHEAD_WEIGHT_ITEM_NAME, "Few runnable nights weight", 0, 4, 0.1, 1);
		indigo_init_number_item(SETTINGS_LOOKAHEAD_NIGHTS_ITEM, AGENT_SCHEDULER_SETTINGS_LOOKAHEAD_NIGHTS_ITEM_NAME, "Nights checked for task runnability", 1, SCHEDULER_LOOKAHEAD_MAX_NIGHTS, 1, 30);
		indigo_init_number_item(SETTINGS_CONDITIONS_HOLD_ITEM, AGENT_SCHEDULER_SETTINGS_CONDITIONS_HOLD_ITEM_NAME, "Sky conditions hold (min)", 0, 60, 0.1, 10);
		indigo_init_number_item(SETTINGS_CONDITIONS_STALE_ITEM, AGENT_SCHEDULER_SETTINGS_CONDITIONS_STALE_ITEM_NAME, "Sky conditions stale after (min)", 1, 120, 1, 10);
		set_altitude_limits(device);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_OPERATION_DURATIONS
		// the items follow the slow step counts of SCHEDULER_ESTIMATE from ESTIMATE_SLOW_FIRST, then the two estimate overheads
		OPERATION_DURATIONS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_OPERATION_DURATIONS_PROPERTY_NAME, SETTINGS_GROUP, "Estimate durations and overheads", INDIGO_OK_STATE, INDIGO_RW_PERM, ESTIMATE_SLOW_COUNT + 2);
		if (OPERATION_DURATIONS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		static const char *duration_labels[ESTIMATE_SLOW_COUNT] = { "Focus (s)", "Precise goto (s)", "Slew (s)", "Sync and center (s)", "Mount park (s)", "Mount home (s)", "Dome slew (s)", "Dome park (s)", "Dome open (s)", "Dome close (s)", "Guiding calibration (s)", "Cooler (s)", "Filter change (s)", "Rotator goto (s)" };
		static const double duration_defaults[ESTIMATE_SLOW_COUNT] = { 180, 70, 60, 30, 80, 80, 180, 180, 60, 60, 180, 300, 5, 60 };
		for (int i = 0; i < ESTIMATE_SLOW_COUNT; i++) {
			indigo_init_number_item(OPERATION_DURATIONS_PROPERTY->items + i, estimate_value_names[ESTIMATE_SLOW_FIRST + i], duration_labels[i], 0, 3600, 1, duration_defaults[i]);
		}
		indigo_init_number_item(OPERATION_DURATIONS_FRAME_OVERHEAD_ITEM, AGENT_SCHEDULER_OPERATION_DURATIONS_FRAME_OVERHEAD_ITEM_NAME, "Estimate overhead per frame (s)", 0, 600, 1, 1);
		indigo_init_number_item(OPERATION_DURATIONS_OPERATION_OVERHEAD_ITEM, AGENT_SCHEDULER_OPERATION_DURATIONS_OPERATION_OVERHEAD_ITEM_NAME, "Estimate overhead per operation (s)", 0, 3600, 1, 1);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DATA
		DATA_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_DATA_PROPERTY_NAME, SETTINGS_GROUP, "Observation data", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 4);
		if (DATA_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(DATA_OBJECT_ITEM, AGENT_SCHEDULER_DATA_OBJECT_ITEM_NAME, "Task name as object", true);
		indigo_init_switch_item(DATA_FITS_ITEM, AGENT_SCHEDULER_DATA_FITS_ITEM_NAME, "Task FITS keywords", true);
		indigo_init_switch_item(DATA_FOLDER_ITEM, AGENT_SCHEDULER_DATA_FOLDER_ITEM_NAME, "Folder per task", false);
		indigo_init_switch_item(DATA_PROJECT_ITEM, AGENT_SCHEDULER_DATA_PROJECT_ITEM_NAME, "Folder per project", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DATA_DIR
		DATA_DIR_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DATA_DIR_PROPERTY_NAME, SETTINGS_GROUP, "Observation data folder", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (DATA_DIR_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(DATA_DIR_BASE_ITEM, AGENT_SCHEDULER_DATA_DIR_BASE_ITEM_NAME, "Base subfolder (relative to the Imager Agent folder)", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_HOOKS
		HOOKS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_HOOKS_PROPERTY_NAME, SETTINGS_GROUP, "Hooks", INDIGO_OK_STATE, INDIGO_RW_PERM, 9);
		if (HOOKS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(HOOKS_STARTUP_ITEM, AGENT_SCHEDULER_HOOKS_STARTUP_ITEM_NAME, "Startup task", "");
		indigo_init_text_item(HOOKS_SHUTDOWN_ITEM, AGENT_SCHEDULER_HOOKS_SHUTDOWN_ITEM_NAME, "Shutdown task", "");
		indigo_init_text_item(HOOKS_NIGHT_START_ITEM, AGENT_SCHEDULER_HOOKS_NIGHT_START_ITEM_NAME, "Night start task", "");
		indigo_init_text_item(HOOKS_NIGHT_END_ITEM, AGENT_SCHEDULER_HOOKS_NIGHT_END_ITEM_NAME, "Night end task", "");
		indigo_init_text_item(HOOKS_IDLE_ITEM, AGENT_SCHEDULER_HOOKS_IDLE_ITEM_NAME, "Idle task", "");
		indigo_init_text_item(HOOKS_RESUME_ITEM, AGENT_SCHEDULER_HOOKS_RESUME_ITEM_NAME, "Resume task", "");
		indigo_init_text_item(HOOKS_UNSAFE_ITEM, AGENT_SCHEDULER_HOOKS_UNSAFE_ITEM_NAME, "Unsafe task", "");
		indigo_init_text_item(HOOKS_SAFE_ITEM, AGENT_SCHEDULER_HOOKS_SAFE_ITEM_NAME, "Safe task", "");
		indigo_init_text_item(HOOKS_DEFAULTS_ITEM, AGENT_SCHEDULER_HOOKS_DEFAULTS_ITEM_NAME, "Restore defaults task", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_NIGHT
		NIGHT_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_NIGHT_PROPERTY_NAME, SETTINGS_GROUP, "Night limit", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 3);
		if (NIGHT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(NIGHT_CIVIL_ITEM, AGENT_SCHEDULER_NIGHT_CIVIL_ITEM_NAME, "Civil (Sun below -6°)", false);
		indigo_init_switch_item(NIGHT_NAUTICAL_ITEM, AGENT_SCHEDULER_NIGHT_NAUTICAL_ITEM_NAME, "Nautical (Sun below -12°)", true);
		indigo_init_switch_item(NIGHT_ASTRONOMICAL_ITEM, AGENT_SCHEDULER_NIGHT_ASTRONOMICAL_ITEM_NAME, "Astronomical (Sun below -18°)", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_STRATEGY
		STRATEGY_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_STRATEGY_PROPERTY_NAME, SETTINGS_GROUP, "Scheduling strategy", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (STRATEGY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(STRATEGY_COMPACT_ITEM, AGENT_SCHEDULER_STRATEGY_COMPACT_ITEM_NAME, "Compact (prefer earlier start)", true);
		indigo_init_switch_item(STRATEGY_VISIBILITY_ITEM, AGENT_SCHEDULER_STRATEGY_VISIBILITY_ITEM_NAME, "Best visibility (prefer higher altitude)", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_SAFETY_MISSING
		SAFETY_MISSING_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_SAFETY_MISSING_PROPERTY_NAME, SETTINGS_GROUP, "Missing safety information", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (SAFETY_MISSING_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(SAFETY_MISSING_SAFE_ITEM, AGENT_SCHEDULER_SAFETY_MISSING_SAFE_ITEM_NAME, "Treat as safe", true);
		indigo_init_switch_item(SAFETY_MISSING_UNSAFE_ITEM, AGENT_SCHEDULER_SAFETY_MISSING_UNSAFE_ITEM_NAME, "Treat as unsafe", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_HISTORY
		HISTORY_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_HISTORY_PROPERTY_NAME, HISTORY_GROUP, "Run history", INDIGO_OK_STATE, INDIGO_RO_PERM, 2);
		if (HISTORY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(HISTORY_HEADER_ITEM, AGENT_SCHEDULER_HISTORY_HEADER_ITEM_NAME, "Header", SCHEDULER_RECORD_HEADER);
		indigo_init_text_item_raw(HISTORY_ENTRIES_ITEM, AGENT_SCHEDULER_HISTORY_ENTRIES_ITEM_NAME, "Entries", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_HISTORY_LENGTH
		HISTORY_LENGTH_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_HISTORY_LENGTH_PROPERTY_NAME, HISTORY_GROUP, "History length", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (HISTORY_LENGTH_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(HISTORY_LENGTH_ITEM, AGENT_SCHEDULER_HISTORY_LENGTH_LENGTH_ITEM_NAME, "Entries shown in the history", SCHEDULER_HISTORY_LENGTH_MIN, SCHEDULER_HISTORY_LENGTH_MAX, 1, SCHEDULER_HISTORY_LENGTH);
		scheduler_records_limit(&PRIVATE_DATA->records, SCHEDULER_HISTORY_LENGTH);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW
		TIMELINE_HISTORY_WINDOW_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW_PROPERTY_NAME, SCHEDULER_GROUP, "Timeline history window", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (TIMELINE_HISTORY_WINDOW_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(TIMELINE_HISTORY_WINDOW_HOURS_ITEM, AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW_HOURS_ITEM_NAME, "History in the timeline (h, -1 = all)", -1, 8760, 1, 16);
		CLEAR_HISTORY_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_CLEAR_HISTORY_PROPERTY_NAME, HISTORY_GROUP, "Clear history", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (CLEAR_HISTORY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(CLEAR_HISTORY_ITEM, AGENT_SCHEDULER_CLEAR_HISTORY_CLEAR_ITEM_NAME, "Clear", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_ACCOUNTING
		ACCOUNTING_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_ACCOUNTING_PROPERTY_NAME, ACCOUNTING_GROUP, "Project time accounting", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (ACCOUNTING_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(ACCOUNTING_ENABLED_ITEM, AGENT_SCHEDULER_ACCOUNTING_ENABLED_ITEM_NAME, "Enabled", false);
		indigo_init_switch_item(ACCOUNTING_DISABLED_ITEM, AGENT_SCHEDULER_ACCOUNTING_DISABLED_ITEM_NAME, "Disabled", true);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_SEMESTER
		SEMESTER_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_SEMESTER_PROPERTY_NAME, ACCOUNTING_GROUP, "Semester", INDIGO_OK_STATE, INDIGO_RW_PERM, 6);
		if (SEMESTER_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(SEMESTER_NAME_ITEM, AGENT_SCHEDULER_SEMESTER_NAME_ITEM_NAME, "Name", "");
		indigo_init_text_item(SEMESTER_START_ITEM, AGENT_SCHEDULER_SEMESTER_START_ITEM_NAME, "Start (UTC, YYYY-MM-DDTHH:MM:SSZ)", "");
		indigo_init_text_item(SEMESTER_END_ITEM, AGENT_SCHEDULER_SEMESTER_END_ITEM_NAME, "End (UTC, empty = open)", "");
		indigo_init_text_item(SEMESTER_NEXT_NAME_ITEM, AGENT_SCHEDULER_SEMESTER_NEXT_NAME_ITEM_NAME, "Next name", "");
		indigo_init_text_item(SEMESTER_NEXT_START_ITEM, AGENT_SCHEDULER_SEMESTER_NEXT_START_ITEM_NAME, "Next start (UTC, YYYY-MM-DDTHH:MM:SSZ)", "");
		indigo_init_text_item(SEMESTER_NEXT_END_ITEM, AGENT_SCHEDULER_SEMESTER_NEXT_END_ITEM_NAME, "Next end (UTC, empty = open)", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_SEMESTER_COMMAND
		SEMESTER_COMMAND_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_SEMESTER_COMMAND_PROPERTY_NAME, ACCOUNTING_GROUP, "Semester command", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 2);
		if (SEMESTER_COMMAND_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(SEMESTER_COMMAND_RESET_ITEM, AGENT_SCHEDULER_SEMESTER_COMMAND_RESET_ITEM_NAME, "Start a new semester", false);
		INDIGO_COPY_VALUE(SEMESTER_COMMAND_RESET_ITEM->hints, "warn_on_set:\"Start a new semester? The used time of every project is set to 0\";");
		indigo_init_switch_item(SEMESTER_COMMAND_END_ITEM, AGENT_SCHEDULER_SEMESTER_COMMAND_END_ITEM_NAME, "End the semester now", false);
		INDIGO_COPY_VALUE(SEMESTER_COMMAND_END_ITEM->hints, "warn_on_set:\"End the semester now? No task of any project starts until the next semester\";");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_PROJECT
		PROJECT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_PROJECT_PROPERTY_NAME, ACCOUNTING_GROUP, "Add or change project", INDIGO_OK_STATE, INDIGO_RW_PERM, 8);
		if (PROJECT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(PROJECT_PROJECT_ITEM, AGENT_SCHEDULER_PROJECT_PROJECT_ITEM_NAME, "Project", "");
		indigo_init_text_item(PROJECT_QUOTA_ITEM, AGENT_SCHEDULER_PROJECT_QUOTA_ITEM_NAME, "Quota (h, empty = keep)", "");
		indigo_init_text_item(PROJECT_ADJUST_ITEM, AGENT_SCHEDULER_PROJECT_ADJUST_ITEM_NAME, "Adjust used time (h, negative = refund)", "");
		indigo_init_text_item(PROJECT_NOTE_ITEM, AGENT_SCHEDULER_PROJECT_NOTE_ITEM_NAME, "Note (reason of the adjustment)", "");
		indigo_init_text_item(PROJECT_USED_ITEM, AGENT_SCHEDULER_PROJECT_USED_ITEM_NAME, "Used (configuration only)", "");
		indigo_init_text_item(PROJECT_NEXT_QUOTA_ITEM, AGENT_SCHEDULER_PROJECT_NEXT_QUOTA_ITEM_NAME, "Quota of the next semester (h, empty = keep, - = none)", "");
		indigo_init_text_item(PROJECT_TITLE_ITEM, AGENT_SCHEDULER_PROJECT_TITLE_ITEM_NAME, "Title (empty = keep, - = clear)", "");
		indigo_init_text_item(PROJECT_CONTINUES_ITEM, AGENT_SCHEDULER_PROJECT_CONTINUES_ITEM_NAME, "Continues into the next semester (yes/no, empty = keep)", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DELETE_PROJECT
		DELETE_PROJECT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DELETE_PROJECT_PROPERTY_NAME, ACCOUNTING_GROUP, "Delete project", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (DELETE_PROJECT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(DELETE_PROJECT_PROJECT_ITEM, AGENT_SCHEDULER_DELETE_PROJECT_PROJECT_ITEM_NAME, "Project", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_PROJECTS
		PROJECTS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_PROJECTS_PROPERTY_NAME, ACCOUNTING_GROUP, "Projects", INDIGO_OK_STATE, INDIGO_RO_PERM, 1 + SCHEDULER_MAX_PROJECTS);
		if (PROJECTS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(PROJECTS_HEADER_ITEM, AGENT_SCHEDULER_PROJECTS_HEADER_ITEM_NAME, "Header", SCHEDULER_PROJECTS_HEADER);
		for (int i = 1; i <= SCHEDULER_MAX_PROJECTS; i++) {
			char name[INDIGO_NAME_SIZE];
			snprintf(name, sizeof(name), AGENT_SCHEDULER_PROJECTS_ITEM_NAME, i);
			indigo_init_text_item(PROJECTS_PROPERTY->items + i, name, "", "");
		}
		PROJECTS_PROPERTY->count = 1;
		scheduler_accounting_init(&PRIVATE_DATA->accounting);
		INDIGO_COPY_VALUE(CLEAR_HISTORY_ITEM->hints, "warn_on_set:\"Clear the history? All history entries are deleted permanently\";");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_RESTORE_STATE
		// used only by the configuration restore, so it is published empty
		RESTORE_STATE_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_RESTORE_STATE_PROPERTY_NAME, ADVANCED_GROUP, "Restore state", INDIGO_OK_STATE, INDIGO_RW_PERM, 6);
		if (RESTORE_STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(RESTORE_STATE_NEXT_TASK_ID_ITEM, AGENT_SCHEDULER_RESTORE_STATE_NEXT_TASK_ID_ITEM_NAME, "Next task ID", "");
		indigo_init_text_item(RESTORE_STATE_NEXT_EVENT_ID_ITEM, AGENT_SCHEDULER_RESTORE_STATE_NEXT_EVENT_ID_ITEM_NAME, "Next event ID", "");
		indigo_init_text_item(RESTORE_STATE_URGENT_DONE_ITEM, AGENT_SCHEDULER_RESTORE_STATE_URGENT_DONE_ITEM_NAME, "Urgent done", "");
		indigo_init_text_item(RESTORE_STATE_URGENT_FAILED_ITEM, AGENT_SCHEDULER_RESTORE_STATE_URGENT_FAILED_ITEM_NAME, "Urgent failed or expired", "");
		indigo_init_text_item(RESTORE_STATE_SAFETY_ITEM, AGENT_SCHEDULER_RESTORE_STATE_SAFETY_ITEM_NAME, "Safety", "");
		indigo_init_text_item(RESTORE_STATE_SEMESTER_CLOSED_ITEM, AGENT_SCHEDULER_RESTORE_STATE_SEMESTER_CLOSED_ITEM_NAME, "Semester closed", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_PLAN
		PLAN_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_PLAN_PROPERTY_NAME, SCHEDULER_GROUP, "Night plan", INDIGO_OK_STATE, INDIGO_RO_PERM, 3);
		if (PLAN_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(PLAN_HEADER_ITEM, AGENT_SCHEDULER_PLAN_HEADER_ITEM_NAME, "Header", SCHEDULER_RECORD_HEADER);
		indigo_init_text_item(PLAN_NIGHT_ITEM, AGENT_SCHEDULER_PLAN_NIGHT_ITEM_NAME, "Night", "");
		indigo_init_text_item_raw(PLAN_ENTRIES_ITEM, AGENT_SCHEDULER_PLAN_ENTRIES_ITEM_NAME, "Entries", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TIMELINE
		TIMELINE_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_TIMELINE_PROPERTY_NAME, SCHEDULER_GROUP, "Timeline", INDIGO_OK_STATE, INDIGO_RO_PERM, 2);
		if (TIMELINE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(TIMELINE_HEADER_ITEM, AGENT_SCHEDULER_TIMELINE_HEADER_ITEM_NAME, "Header", SCHEDULER_RECORD_HEADER);
		indigo_init_text_item_raw(TIMELINE_ENTRIES_ITEM, AGENT_SCHEDULER_TIMELINE_ENTRIES_ITEM_NAME, "Entries", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_AGENTS
		AGENTS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_AGENTS_PROPERTY_NAME, AGENTS_GROUP, "Agents", INDIGO_OK_STATE, INDIGO_RW_PERM, ROLE_COUNT);
		if (AGENTS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		for (int role = 0; role < ROLE_COUNT; role++) {
			indigo_init_text_item(AGENTS_PROPERTY->items + role, role_item_names[role], role_item_labels[role], role_defaults[role]);
			INDIGO_COPY_NAME(PRIVATE_DATA->observed.agents[role], role_defaults[role]);
		}
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_<role>_AGENT_LIST
		for (int role = 0; role < ROLE_COUNT; role++) {
			AGENT_LIST_PROPERTY(role) = indigo_init_switch_property(NULL, device->name, role_list_names[role], AGENTS_GROUP, role_list_labels[role], INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, MAX_ROLE_AGENTS + 1);
			if (AGENT_LIST_PROPERTY(role) == NULL) {
				return INDIGO_FAILED;
			}
			AGENT_LIST_PROPERTY(role)->count = 0;
		}
		indigo_init_switch_item(AGENT_LIST_PROPERTY(ROLE_SOLVER)->items, AGENT_SCHEDULER_SOLVER_AGENT_LIST_AUTOMATIC_ITEM_NAME, "Automatic", true);
		AGENT_LIST_PROPERTY(ROLE_SOLVER)->count = 1;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_<id>
		// one property per slot, named by the ID of the task that takes the slot when the task is created
		for (int i = 0; i < MAX_TASKS; i++) {
			indigo_property *property = indigo_init_text_property(NULL, device->name, "", TASKS_GROUP, "", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (property == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_text_item_raw(property->items, AGENT_SCHEDULER_TASK_TASK_ITEM_NAME, "Task", "");
			PRIVATE_DATA->tasks[i].property = property;
		}
		// --------------------------------------------------------------------------------
		CONNECTION_PROPERTY->hidden = true;
		CONFIG_PROPERTY->hidden = true;
		PROFILE_PROPERTY->hidden = true;
		pthread_mutex_init(&PRIVATE_DATA->observed.mutex, NULL);
		pthread_mutex_init(&PRIVATE_DATA->property_mutex, NULL);
		pthread_mutex_init(&PRIVATE_DATA->command_mutex, NULL);
		PRIVATE_DATA->observed.sequence_state = INDIGO_IDLE_STATE;
		PRIVATE_DATA->observed.safety_light = INDIGO_IDLE_STATE;
		// a result left on the Scripting Agent by an earlier instance never matches a new token
		PRIVATE_DATA->token = (int)(time(NULL) % 100000) * 1000;
		PRIVATE_DATA->current = -1;
		PRIVATE_DATA->estimate_slot = -1;
		PRIVATE_DATA->chain_slot = -1;
		PRIVATE_DATA->next_task_id = PRIVATE_DATA->next_event_id = 1;
		PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
		// the live properties are defined here, before any handler can change them
		indigo_define_property(device, START_PROCESS_PROPERTY, NULL);
		indigo_define_property(device, PAUSE_PROCESS_PROPERTY, NULL);
		indigo_define_property(device, ABORT_PROCESS_PROPERTY, NULL);
		indigo_define_property(device, STATE_PROPERTY, NULL);
		indigo_define_property(device, CURRENT_PROPERTY, NULL);
		indigo_define_property(device, TASK_PROGRESS_PROPERTY, NULL);
		indigo_define_property(device, TASKS_PROPERTY, NULL);
		indigo_define_property(device, ADD_TASK_PROPERTY, NULL);
		indigo_define_property(device, URGENT_TASK_PROPERTY, NULL);
		indigo_define_property(device, RESET_TASK_PROPERTY, NULL);
		indigo_define_property(device, DELETE_TASK_PROPERTY, NULL);
		indigo_define_property(device, TASK_COMMAND_PROPERTY, NULL);
		indigo_define_property(device, PLAN_PROPERTY, NULL);
		indigo_define_property(device, TIMELINE_PROPERTY, NULL);
		indigo_define_property(device, TIMELINE_HISTORY_WINDOW_PROPERTY, NULL);
		indigo_define_property(device, HISTORY_PROPERTY, NULL);
		indigo_define_property(device, HISTORY_LENGTH_PROPERTY, NULL);
		indigo_define_property(device, CLEAR_HISTORY_PROPERTY, NULL);
		indigo_define_property(device, ACCOUNTING_PROPERTY, NULL);
		indigo_define_property(device, SEMESTER_PROPERTY, NULL);
		indigo_define_property(device, SEMESTER_COMMAND_PROPERTY, NULL);
		indigo_define_property(device, PROJECTS_PROPERTY, NULL);
		indigo_define_property(device, PROJECT_PROPERTY, NULL);
		indigo_define_property(device, DELETE_PROJECT_PROPERTY, NULL);
		indigo_define_property(device, SETTINGS_PROPERTY, NULL);
		indigo_define_property(device, STRATEGY_PROPERTY, NULL);
		indigo_define_property(device, NIGHT_PROPERTY, NULL);
		indigo_define_property(device, OPERATION_DURATIONS_PROPERTY, NULL);
		indigo_define_property(device, SAFETY_MISSING_PROPERTY, NULL);
		indigo_define_property(device, DATA_PROPERTY, NULL);
		indigo_define_property(device, DATA_DIR_PROPERTY, NULL);
		indigo_define_property(device, HOOKS_PROPERTY, NULL);
		indigo_define_property(device, AGENTS_PROPERTY, NULL);
		for (int role = 0; role < ROLE_COUNT; role++) {
			indigo_define_property(device, AGENT_LIST_PROPERTY(role), NULL);
		}
		indigo_define_property(device, RESTORE_STATE_PROPERTY, NULL);
		indigo_execute_handler_in(device, TICK_INTERVAL, tick_handler);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return indigo_device_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

// clients get copies, the handler may change a task text or the task list at the same time
static void define_copy(indigo_device *device, indigo_client *client, indigo_property *property, indigo_property *selector) {
	if (!indigo_property_match(property, selector)) {
		return;
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_property *copy = indigo_copy_property(NULL, property);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (client != NULL) {
		indigo_define_property_to_client(device, client, copy, NULL);
	} else {
		indigo_define_property(device, copy, NULL);
	}
	indigo_release_property(copy);
}

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	define_copy(device, client, START_PROCESS_PROPERTY, property);
	define_copy(device, client, PAUSE_PROCESS_PROPERTY, property);
	define_copy(device, client, ABORT_PROCESS_PROPERTY, property);
	define_copy(device, client, STATE_PROPERTY, property);
	define_copy(device, client, CURRENT_PROPERTY, property);
	define_copy(device, client, TASK_PROGRESS_PROPERTY, property);
	define_copy(device, client, TASKS_PROPERTY, property);
	define_copy(device, client, ADD_TASK_PROPERTY, property);
	define_copy(device, client, URGENT_TASK_PROPERTY, property);
	define_copy(device, client, RESET_TASK_PROPERTY, property);
	define_copy(device, client, DELETE_TASK_PROPERTY, property);
	define_copy(device, client, TASK_COMMAND_PROPERTY, property);
	define_copy(device, client, PLAN_PROPERTY, property);
	define_copy(device, client, TIMELINE_PROPERTY, property);
	define_copy(device, client, TIMELINE_HISTORY_WINDOW_PROPERTY, property);
	define_copy(device, client, HISTORY_PROPERTY, property);
	define_copy(device, client, HISTORY_LENGTH_PROPERTY, property);
	define_copy(device, client, CLEAR_HISTORY_PROPERTY, property);
	define_copy(device, client, ACCOUNTING_PROPERTY, property);
	define_copy(device, client, SEMESTER_PROPERTY, property);
	define_copy(device, client, SEMESTER_COMMAND_PROPERTY, property);
	define_copy(device, client, PROJECTS_PROPERTY, property);
	define_copy(device, client, PROJECT_PROPERTY, property);
	define_copy(device, client, DELETE_PROJECT_PROPERTY, property);
	define_copy(device, client, SETTINGS_PROPERTY, property);
	define_copy(device, client, STRATEGY_PROPERTY, property);
	define_copy(device, client, NIGHT_PROPERTY, property);
	define_copy(device, client, OPERATION_DURATIONS_PROPERTY, property);
	define_copy(device, client, SAFETY_MISSING_PROPERTY, property);
	define_copy(device, client, DATA_PROPERTY, property);
	define_copy(device, client, DATA_DIR_PROPERTY, property);
	define_copy(device, client, HOOKS_PROPERTY, property);
	define_copy(device, client, AGENTS_PROPERTY, property);
	for (int role = 0; role < ROLE_COUNT; role++) {
		define_copy(device, client, AGENT_LIST_PROPERTY(role), property);
	}
	define_copy(device, client, RESTORE_STATE_PROPERTY, property);
	// the handler creates and deletes tasks meanwhile: a slot is read and copied under the mutex, so a copy has the name and the text of one task
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		indigo_property *copy = NULL;
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		if (task->used && task->stored && indigo_property_match(task->property, property)) {
			copy = indigo_copy_property(NULL, task->property);
		}
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		if (copy != NULL) {
			if (client != NULL) {
				indigo_define_property_to_client(device, client, copy, NULL);
			} else {
				indigo_define_property(device, copy, NULL);
			}
			indigo_release_property(copy);
		}
	}
	return indigo_device_enumerate_properties(device, client, property);
}

// returns the property of the agent the request changes, NULL for other properties
static indigo_property *own_property(indigo_device *device, indigo_property *property) {
	indigo_property *properties[] = { ADD_TASK_PROPERTY, DELETE_TASK_PROPERTY, URGENT_TASK_PROPERTY, RESET_TASK_PROPERTY, TASK_COMMAND_PROPERTY, START_PROCESS_PROPERTY, ABORT_PROCESS_PROPERTY, PAUSE_PROCESS_PROPERTY, SETTINGS_PROPERTY, OPERATION_DURATIONS_PROPERTY, DATA_PROPERTY, DATA_DIR_PROPERTY, HOOKS_PROPERTY, NIGHT_PROPERTY, STRATEGY_PROPERTY, SAFETY_MISSING_PROPERTY, TIMELINE_HISTORY_WINDOW_PROPERTY, HISTORY_LENGTH_PROPERTY, CLEAR_HISTORY_PROPERTY, RESTORE_STATE_PROPERTY, ACCOUNTING_PROPERTY, SEMESTER_PROPERTY, SEMESTER_COMMAND_PROPERTY, PROJECT_PROPERTY, DELETE_PROJECT_PROPERTY, AGENTS_PROPERTY, AGENT_LIST_PROPERTY(ROLE_SCRIPTING), AGENT_LIST_PROPERTY(ROLE_IMAGER), AGENT_LIST_PROPERTY(ROLE_MOUNT), AGENT_LIST_PROPERTY(ROLE_GUIDER), AGENT_LIST_PROPERTY(ROLE_AUX), AGENT_LIST_PROPERTY(ROLE_SOLVER) };
	for (int i = 0; i < (int)(sizeof(properties) / sizeof(properties[0])); i++) {
		if (indigo_property_match_changeable(properties[i], property)) {
			return properties[i];
		}
	}
	// the names of the task properties change when a slot is taken by a new task, read under the mutex
	indigo_property *target = NULL;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	for (int i = 0; i < MAX_TASKS && target == NULL; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && task->stored && indigo_property_match_changeable(task->property, property)) {
			target = task->property;
		}
	}
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	return target;
}

static indigo_result agent_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	indigo_property *target = own_property(device, property);
	if (target != NULL) {
		// the request is queued and acknowledged by the handler, which alone changes the properties,
		// so a caller holding another agent's lock never waits for the scheduler
		pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
		if (!PRIVATE_DATA->shutting_down) {
			scheduler_command *command = indigo_safe_malloc(sizeof(scheduler_command));
			command->property = indigo_copy_property(NULL, property);
			command->target = target;
			command->config_reader = client != NULL && !strcmp(client->name, CONFIG_READER);
			command->previous = NULL;
			command->next = PRIVATE_DATA->commands;
			if (command->next != NULL) {
				command->next->previous = command;
			}
			PRIVATE_DATA->commands = command;
			indigo_execute_handler_with_data(device, command_handler, command);
		}
		pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
		return INDIGO_OK;
	}
	if (indigo_property_match(CONFIG_PROPERTY, property)) {
		indigo_item *load = indigo_get_item(property, CONFIG_LOAD_ITEM_NAME);
		bool restore = false;
		if (load != NULL && load->sw.value) {
			// the history log of the profile is read on the handler before the changes the restore replays, and the passes wait for the end of the restore
			pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
			if (!PRIVATE_DATA->shutting_down) {
				restore = true;
				PRIVATE_DATA->restore = RESTORE_STARTING;
				PRIVATE_DATA->restore_limit = indigo_monotonic_time() + RESTORE_LIMIT;
				indigo_execute_handler(device, load_history);
			}
			pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
		}
		indigo_result result = indigo_device_change_property(device, client, property);
		if (restore) {
			// from here CONFIG is Busy until the restore ends, unless it has already ended or was refused
			pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
			if (PRIVATE_DATA->restore == RESTORE_STARTING) {
				PRIVATE_DATA->restore = RESTORE_REPLAYING;
			}
			pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
			watch_restore(device);
		}
		return result;
	}
	return indigo_device_change_property(device, client, property);
}

static indigo_result agent_device_detach(indigo_device *device) {
	assert(device != NULL);
	stop_commands(device);
	// the running run and the active events end in the log, a run lost in a crash leaves no line
	write_shutdown_records(device);
	// a change made less than SAVE_DELAY before the shutdown is still written
	if (PRIVATE_DATA->due.save_due > 0) {
		save_config(device);
	}
	indigo_release_property(ADD_TASK_PROPERTY);
	indigo_release_property(DELETE_TASK_PROPERTY);
	indigo_release_property(URGENT_TASK_PROPERTY);
	indigo_release_property(TASKS_PROPERTY);
	indigo_release_property(RESET_TASK_PROPERTY);
	indigo_release_property(TASK_COMMAND_PROPERTY);
	indigo_release_property(START_PROCESS_PROPERTY);
	indigo_release_property(ABORT_PROCESS_PROPERTY);
	indigo_release_property(PAUSE_PROCESS_PROPERTY);
	indigo_release_property(STATE_PROPERTY);
	indigo_release_property(CURRENT_PROPERTY);
	indigo_release_property(TASK_PROGRESS_PROPERTY);
	indigo_release_property(SETTINGS_PROPERTY);
	indigo_release_property(OPERATION_DURATIONS_PROPERTY);
	indigo_release_property(DATA_PROPERTY);
	indigo_release_property(DATA_DIR_PROPERTY);
	indigo_release_property(HOOKS_PROPERTY);
	indigo_release_property(NIGHT_PROPERTY);
	indigo_release_property(STRATEGY_PROPERTY);
	indigo_release_property(SAFETY_MISSING_PROPERTY);
	indigo_release_property(HISTORY_PROPERTY);
	indigo_release_property(HISTORY_LENGTH_PROPERTY);
	indigo_release_property(TIMELINE_HISTORY_WINDOW_PROPERTY);
	indigo_release_property(CLEAR_HISTORY_PROPERTY);
	indigo_release_property(ACCOUNTING_PROPERTY);
	indigo_release_property(SEMESTER_PROPERTY);
	indigo_release_property(SEMESTER_COMMAND_PROPERTY);
	indigo_release_property(PROJECT_PROPERTY);
	indigo_release_property(DELETE_PROJECT_PROPERTY);
	indigo_release_property(PROJECTS_PROPERTY);
	indigo_release_property(RESTORE_STATE_PROPERTY);
	indigo_release_property(PLAN_PROPERTY);
	indigo_release_property(TIMELINE_PROPERTY);
	indigo_release_property(AGENTS_PROPERTY);
	for (int role = 0; role < ROLE_COUNT; role++) {
		indigo_release_property(AGENT_LIST_PROPERTY(role));
	}
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && task->stored) {
			indigo_delete_property(device, task->property, NULL);
		}
		free(task->text);
		free(task->pending_text);
		free(task->sky);
		indigo_release_property(task->property);
	}
	scheduler_records_free(&PRIVATE_DATA->records);
	free(PRIVATE_DATA->defaults_text);
	pthread_mutex_destroy(&PRIVATE_DATA->observed.mutex);
	pthread_mutex_destroy(&PRIVATE_DATA->property_mutex);
	pthread_mutex_destroy(&PRIVATE_DATA->command_mutex);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_device_detach(device);
}

// -------------------------------------------------------------------------------- INDIGO agent client implementation

static void observe_property(indigo_property *property) {
	if (agent_device == NULL || !strcmp(property->device, agent_device->name)) {
		return;
	}
	indigo_device *device = agent_device;
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool received_before = observed->estimate_received;
	scheduler_observe_property(observed, property, device->name);
	bool estimate_arrived = !received_before && observed->estimate_received;
	pthread_mutex_unlock(&observed->mutex);
	// the result of the estimate is taken by a pass queued at once, not at the next tick; a repeated result for the same token queues nothing
	if (estimate_arrived) {
		queue_pass(device, true);
	}
}

static indigo_result agent_client_attach(indigo_client *client) {
	assert(client != NULL);
	indigo_property all_properties;
	memset(&all_properties, 0, sizeof(all_properties));
	indigo_enumerate_properties(client, &all_properties);
	return INDIGO_OK;
}

static indigo_result agent_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	observe_property(property);
	return INDIGO_OK;
}

static indigo_result agent_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	observe_property(property);
	return INDIGO_OK;
}

static indigo_result agent_delete_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (agent_device == NULL || !strcmp(property->device, agent_device->name)) {
		return INDIGO_OK;
	}
	indigo_device *scheduler = agent_device;
	scheduler_observed *observed = &((scheduler_private_data *)scheduler->private_data)->observed;
	pthread_mutex_lock(&observed->mutex);
	scheduler_observe_delete(observed, property);
	pthread_mutex_unlock(&observed->mutex);
	return INDIGO_OK;
}

static indigo_result agent_client_detach(indigo_client *client) {
	assert(client != NULL);
	return INDIGO_OK;
}

// -------------------------------------------------------------------------------- Initialization

static scheduler_private_data *private_data = NULL;

indigo_result indigo_agent_scheduler(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device agent_device_template = INDIGO_DEVICE_INITIALIZER(SCHEDULER_AGENT_NAME, agent_device_attach, agent_enumerate_properties, agent_change_property, NULL, agent_device_detach);
	static indigo_client agent_client_template = { SCHEDULER_AGENT_NAME, false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL, agent_client_attach, agent_define_property, agent_update_property, agent_delete_property, NULL, agent_client_detach };
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	SET_DRIVER_INFO(info, SCHEDULER_AGENT_NAME, __FUNCTION__, DRIVER_VERSION, false, last_action);
	if (action == last_action) {
		return INDIGO_OK;
	}
	switch (action) {
		case INDIGO_DRIVER_INIT:
			// the Planner Agent drives the same Scripting Agent sequencer, last_action stays SHUTDOWN so a later INIT is retried
			if (indigo_driver_initialized(CONFLICTING_DRIVER)) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s is loaded, %s cannot be loaded with it", CONFLICTING_DRIVER, DRIVER_NAME);
				return INDIGO_FAILED;
			}
			last_action = action;
			private_data = indigo_safe_malloc(sizeof(scheduler_private_data));
			agent_device = indigo_safe_malloc_copy(sizeof(indigo_device), &agent_device_template);
			agent_device->private_data = private_data;
			indigo_attach_device(agent_device);
			agent_client = indigo_safe_malloc_copy(sizeof(indigo_client), &agent_client_template);
			agent_client->client_context = agent_device->device_context;
			indigo_attach_client(agent_client);
			break;
		case INDIGO_DRIVER_SHUTDOWN:
			last_action = action;
			// the handlers use the client, so they stop before it is detached; the sequencer is released while the client can still send
			if (agent_device != NULL) {
				stop_commands(agent_device);
				release_owner(agent_device);
			}
			if (agent_client != NULL) {
				indigo_detach_client(agent_client);
			}
			if (agent_device != NULL) {
				indigo_device *device = agent_device;
				agent_device = NULL;
				indigo_detach_device(device);
				free(device);
			}
			// freed only after the device queue is deleted, so no handler can use freed memory
			if (agent_client != NULL) {
				free(agent_client);
				agent_client = NULL;
			}
			if (private_data != NULL) {
				free(private_data);
				private_data = NULL;
			}
			break;
		case INDIGO_DRIVER_INFO:
			break;
	}
	return INDIGO_OK;
}
