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
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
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
	// the ID counters, the urgent counters and the safety; a hold that only awaits the first safety information is no unsafe report, it keeps the saved state
	bool unsafe = PRIVATE_DATA->safety.safety_awaited ? PRIVATE_DATA->saved_unsafe : PRIVATE_DATA->safety.unsafe_now;
	char next_task_id[32], next_event_id[32], urgent_done[32], urgent_failed[32], safety[64];
	snprintf(next_task_id, sizeof(next_task_id), "%d", PRIVATE_DATA->next_task_id);
	snprintf(next_event_id, sizeof(next_event_id), "%d", PRIVATE_DATA->next_event_id);
	snprintf(urgent_done, sizeof(urgent_done), "%d", PRIVATE_DATA->urgent_done);
	snprintf(urgent_failed, sizeof(urgent_failed), "%d", PRIVATE_DATA->urgent_failed);
	scheduler_safety_text(PRIVATE_DATA->safety.last_unsafe, unsafe, safety, sizeof(safety));
	indigo_property *state = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_RESTORE_STATE_PROPERTY_NAME, SCHEDULER_GROUP, "Restore state", INDIGO_OK_STATE, INDIGO_RW_PERM, 5);
	indigo_init_text_item(state->items + 0, AGENT_SCHEDULER_RESTORE_STATE_NEXT_TASK_ID_ITEM_NAME, "Next task ID", next_task_id);
	indigo_init_text_item(state->items + 1, AGENT_SCHEDULER_RESTORE_STATE_NEXT_EVENT_ID_ITEM_NAME, "Next event ID", next_event_id);
	indigo_init_text_item(state->items + 2, AGENT_SCHEDULER_RESTORE_STATE_URGENT_DONE_ITEM_NAME, "Urgent done", urgent_done);
	indigo_init_text_item(state->items + 3, AGENT_SCHEDULER_RESTORE_STATE_URGENT_FAILED_ITEM_NAME, "Urgent failed or expired", urgent_failed);
	indigo_init_text_item(state->items + 4, AGENT_SCHEDULER_RESTORE_STATE_SAFETY_ITEM_NAME, "Safety", safety);
	indigo_save_property(device, NULL, state);
	indigo_release_property(state);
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

// -------------------------------------------------------------------------------- History log

// the selected profile, as the configuration restore takes it
static int selected_profile(indigo_device *device) {
	for (int i = 0; i < PROFILE_COUNT; i++) {
		if (PROFILE_PROPERTY->items[i].sw.value) {
			return i;
		}
	}
	return 0;
}

// "<configuration file without extension>.history" of the selected profile, SCHEDULER_DATA_MODEL.md section 6.2
bool history_log_path(indigo_device *device, char *path, size_t size) {
	return indigo_config_file_path(device->name, selected_profile(device), ".history", path, (int)size);
}

// the longitude of the site that dates the nights, 0 while the site is not known
double site_longitude(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	double longitude = observed->site_known ? observed->longitude : 0;
	pthread_mutex_unlock(&observed->mutex);
	return longitude;
}

// the history window from the end of the log of the profile, read again when NIGHTS changes
void read_history_window(indigo_device *device) {
	char path[512], first[SCHEDULER_DATE_SIZE];
	if (!history_log_path(device, path, sizeof(path))) {
		return;
	}
	double longitude = site_longitude(device);
	scheduler_window_start(time(NULL), longitude, (int)TIMELINE_HISTORY_WINDOW_NIGHTS_ITEM->number.value, first, sizeof(first));
	scheduler_log_read_window(path, first, longitude, &PRIVATE_DATA->records);
}

// at every configuration load: the history window, and the ID counters raised above every ID of the log, SCHEDULER_DATA_MODEL.md section 6.1
void load_history(indigo_device *device) {
	char path[512];
	read_history_window(device);
	if (!history_log_path(device, path, sizeof(path))) {
		return;
	}
	int task_id, event_id;
	scheduler_log_max_ids(path, &task_id, &event_id);
	if (task_id >= PRIVATE_DATA->next_task_id) {
		PRIVATE_DATA->next_task_id = task_id + 1;
	}
	if (event_id < INT_MAX && event_id >= PRIVATE_DATA->next_event_id) {
		PRIVATE_DATA->next_event_id = event_id + 1;
	}
}

// a record that ends: appended to the log and to the history; the active record it came from is the caller's
void finish_record(indigo_device *device, scheduler_record *record) {
	char path[512];
	if (!history_log_path(device, path, sizeof(path)) || !scheduler_log_append(path, record)) {
		indigo_send_message(device, NULL, "The history log could not be written");
	}
	scheduler_records_add(&PRIVATE_DATA->records, record);
}

// an event begins: the unsafe hold or a stopped scheduler, at most one of each kind
void begin_event(indigo_device *device, scheduler_record_kind kind, const char *reason) {
	int index = kind - RECORD_KIND_HOLD;
	if (PRIVATE_DATA->records.event_valid[index] || PRIVATE_DATA->next_event_id == INT_MAX) {
		return;
	}
	scheduler_record *event = PRIVATE_DATA->records.events + index;
	memset(event, 0, sizeof(*event));
	event->number = PRIVATE_DATA->next_event_id++;
	event->kind = kind;
	event->state = RECORD_ACTIVE;
	event->quality = -1;
	event->start = event->end = time(NULL);
	scheduler_night_date(event->start, site_longitude(device), event->night, sizeof(event->night));
	scheduler_record_set_text(event, "", "", reason);
	PRIVATE_DATA->records.event_valid[index] = true;
	scheduler_records_touch(&PRIVATE_DATA->records);
	schedule_save(device);
}

void end_event(indigo_device *device, scheduler_record_kind kind) {
	int index = kind - RECORD_KIND_HOLD;
	if (!PRIVATE_DATA->records.event_valid[index]) {
		return;
	}
	PRIVATE_DATA->records.event_valid[index] = false;
	scheduler_records_touch(&PRIVATE_DATA->records);
	scheduler_record *event = PRIVATE_DATA->records.events + index;
	event->end = time(NULL);
	event->state = RECORD_ENDED;
	finish_record(device, event);
}

// a clean shutdown: the run in progress ends ABORTED "agent stopped", an active event ends now; a crash writes neither
void write_shutdown_records(indigo_device *device) {
	char path[512];
	if (!history_log_path(device, path, sizeof(path))) {
		return;
	}
	time_t now = time(NULL);
	if (PRIVATE_DATA->records.running_valid) {
		scheduler_record *run = &PRIVATE_DATA->records.running;
		run->end = now;
		run->state = RECORD_ABORTED;
		scheduler_record_set_text(run, run->name, run->priority, "agent stopped");
		scheduler_log_append(path, run);
		PRIVATE_DATA->records.running_valid = false;
	}
	for (int i = 0; i < RECORD_EVENT_KINDS; i++) {
		if (PRIVATE_DATA->records.event_valid[i]) {
			scheduler_record *event = PRIVATE_DATA->records.events + i;
			event->end = now;
			event->state = RECORD_ENDED;
			scheduler_log_append(path, event);
			PRIVATE_DATA->records.event_valid[i] = false;
		}
	}
}

// the records that ended before the history window leave the history, checked at the regular check
void prune_history(indigo_device *device, time_t now) {
	char first[SCHEDULER_DATE_SIZE];
	double longitude = site_longitude(device);
	scheduler_window_start(now, longitude, (int)TIMELINE_HISTORY_WINDOW_NIGHTS_ITEM->number.value, first, sizeof(first));
	scheduler_records_prune(&PRIVATE_DATA->records, first, longitude);
}

// CLEAR_HISTORY: the log is renamed and a new one started, nothing is deleted; false when the log could not be renamed
bool clear_history(indigo_device *device) {
	char path[512], renamed[600];
	if (history_log_path(device, path, sizeof(path))) {
		if (!scheduler_log_rename(path, time(NULL), renamed, sizeof(renamed))) {
			return false;
		}
		scheduler_log_append(path, NULL);
	}
	scheduler_records_clear(&PRIVATE_DATA->records);
	PRIVATE_DATA->urgent_done = PRIVATE_DATA->urgent_failed = 0;
	return true;
}

// AGENT_SCHEDULER_HISTORY_QUERY: the matching rows of the log file in AGENT_SCHEDULER_HISTORY_RESULT, at most SCHEDULER_QUERY_MAX_LINES, the newest
void query_history(indigo_device *device, indigo_property *request) {
	indigo_property_copy_values(HISTORY_QUERY_PROPERTY, request, false);
	scheduler_query query;
	char error[INDIGO_VALUE_SIZE];
	if (!scheduler_query_parse(indigo_get_text_item_value(HISTORY_QUERY_FROM_ITEM), indigo_get_text_item_value(HISTORY_QUERY_TO_ITEM), indigo_get_text_item_value(HISTORY_QUERY_TASK_ITEM), &query, error, sizeof(error))) {
		HISTORY_QUERY_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, HISTORY_QUERY_PROPERTY, "%s", error);
		return;
	}
	char path[512];
	int count = 0;
	bool truncated = false;
	char *text = NULL;
	if (history_log_path(device, path, sizeof(path))) {
		text = scheduler_log_query(path, &query, SCHEDULER_QUERY_MAX_LINES, &count, &truncated);
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_set_text_item_value(HISTORY_RESULT_ENTRIES_ITEM, text ? text : "");
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	free(text);
	if (truncated) {
		HISTORY_RESULT_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, HISTORY_RESULT_PROPERTY, "More than %d rows match, the oldest are left out", SCHEDULER_QUERY_MAX_LINES);
	} else {
		HISTORY_RESULT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, HISTORY_RESULT_PROPERTY, NULL);
	}
	HISTORY_QUERY_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, HISTORY_QUERY_PROPERTY, "Rows found: %d", count);
}
