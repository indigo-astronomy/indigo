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

/** INDIGO Scheduler agent, saving the configuration
 \file indigo_agent_scheduler_persist.c
 */

#include "indigo_agent_scheduler_internal.h"

// -------------------------------------------------------------------------------- Persistence

void save_config(indigo_device *device) {
	if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		PRIVATE_DATA->due.save_due = indigo_monotonic_time() + SAVE_DELAY;
		return;
	}
	PRIVATE_DATA->due.save_due = 0;
	if (pthread_mutex_trylock(&DEVICE_CONTEXT->config_mutex) != 0) {
		PRIVATE_DATA->due.save_due = indigo_monotonic_time() + SAVE_DELAY;
		return;
	}
	pthread_mutex_unlock(&DEVICE_CONTEXT->config_mutex);
	// the agents are restored first; the settings and the hooks are restored before the tasks, which are then judged by the saved altitude limits and hook names
	indigo_save_property(device, NULL, AGENTS_PROPERTY);
	indigo_save_property(device, NULL, SETTINGS_PROPERTY);
	indigo_save_property(device, NULL, HOOKS_PROPERTY);
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->order[i];
		if (!task->stored) {
			continue;
		}
		char status[INDIGO_VALUE_SIZE];
		status_string(task, status, sizeof(status));
		indigo_property *property = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADD_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Add task", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		indigo_init_text_item_raw(property->items + 0, AGENT_SCHEDULER_ADD_TASK_TASK_ITEM_NAME, "Task", task->text);
		indigo_init_text_item(property->items + 1, AGENT_SCHEDULER_ADD_TASK_STATUS_ITEM_NAME, "Status", status);
		indigo_save_property(device, NULL, property);
		indigo_release_property(property);
	}
	indigo_save_property(device, NULL, DATA_PROPERTY);
	indigo_save_property(device, NULL, DATA_DIR_PROPERTY);
	indigo_save_property(device, NULL, NIGHT_PROPERTY);
	indigo_save_property(device, NULL, STRATEGY_PROPERTY);
	indigo_save_property(device, NULL, SAFETY_MISSING_PROPERTY);
	indigo_save_property(device, NULL, TIMELINE_HISTORY_WINDOW_PROPERTY);
	// a hold that only awaits the first safety information is no unsafe report, it keeps the saved state
	bool unsafe = PRIVATE_DATA->safety.safety_awaited ? PRIVATE_DATA->saved_unsafe : PRIVATE_DATA->safety.unsafe_now;
	char *entries = scheduler_history_text(&PRIVATE_DATA->history, PRIVATE_DATA->safety.last_unsafe, unsafe);
	indigo_property *history = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_RESTORE_HISTORY_PROPERTY_NAME, SCHEDULER_GROUP, "Restore history", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
	indigo_init_text_item_raw(history->items, AGENT_SCHEDULER_RESTORE_HISTORY_ENTRIES_ITEM_NAME, "Entries", entries);
	indigo_save_property(device, NULL, history);
	indigo_release_property(history);
	free(entries);
	if (DEVICE_CONTEXT->property_save_file_handle != NULL) {
		indigo_uni_close(&DEVICE_CONTEXT->property_save_file_handle);
		// With a saved file LOAD and REMOVE apply, a later CONFIG.LOAD reads the file only with them.
		if (CONFIG_PROPERTY->count != 3) {
			indigo_delete_property(device, CONFIG_PROPERTY, NULL);
			CONFIG_PROPERTY->count = 3;
			indigo_define_property(device, CONFIG_PROPERTY, NULL);
		}
	} else {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to save the configuration");
	}
}

void schedule_save(indigo_device *device) {
	PRIVATE_DATA->due.save_due = indigo_monotonic_time() + SAVE_DELAY;
}
