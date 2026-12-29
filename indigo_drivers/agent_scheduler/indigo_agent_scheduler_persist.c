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
	PRIVATE_DATA->due.save_now = false;
	if (pthread_mutex_trylock(&DEVICE_CONTEXT->config_mutex) != 0) {
		PRIVATE_DATA->due.save_due = indigo_monotonic_time() + SAVE_DELAY;
		return;
	}
	pthread_mutex_unlock(&DEVICE_CONTEXT->config_mutex);
	// the agents are restored first; the settings, the operation durations and the hooks are restored before the tasks, which are then judged by the saved altitude limits and hook names
	indigo_save_property(device, NULL, AGENTS_PROPERTY);
	indigo_save_property(device, NULL, SETTINGS_PROPERTY);
	indigo_save_property(device, NULL, OPERATION_DURATIONS_PROPERTY);
	indigo_save_property(device, NULL, HOOKS_PROPERTY);
	// the accounting only while it is on, the semester only when it is set, and the projects with their used time before the tasks; with nothing configured the file is as without the accounting
	if (ACCOUNTING_ENABLED_ITEM->sw.value) {
		indigo_save_property(device, NULL, ACCOUNTING_PROPERTY);
	}
	// the queued next semester only while it is set, so the semester line is as without it otherwise; the semester is restored before the projects, which need it for their quotas of the next semester
	scheduler_accounting *acc = &PRIVATE_DATA->accounting;
	if (acc->next_set) {
		indigo_save_property(device, NULL, SEMESTER_PROPERTY);
	} else if (*indigo_get_text_item_value(SEMESTER_NAME_ITEM) || *indigo_get_text_item_value(SEMESTER_START_ITEM) || *indigo_get_text_item_value(SEMESTER_END_ITEM)) {
		indigo_property *property = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_SEMESTER_PROPERTY_NAME, ACCOUNTING_GROUP, "Semester", INDIGO_OK_STATE, INDIGO_RW_PERM, 3);
		indigo_init_text_item(property->items + 0, AGENT_SCHEDULER_SEMESTER_NAME_ITEM_NAME, "Name", indigo_get_text_item_value(SEMESTER_NAME_ITEM));
		indigo_init_text_item(property->items + 1, AGENT_SCHEDULER_SEMESTER_START_ITEM_NAME, "Start", indigo_get_text_item_value(SEMESTER_START_ITEM));
		indigo_init_text_item(property->items + 2, AGENT_SCHEDULER_SEMESTER_END_ITEM_NAME, "End", indigo_get_text_item_value(SEMESTER_END_ITEM));
		indigo_save_property(device, NULL, property);
		indigo_release_property(property);
	}
	// a project with its quota of the next semester only while it has one, its title only when it has one, CONTINUES and EXPIRED only when they are set; a next-only project with its quota of the next semester, its title and CONTINUES alone. A configuration without these is as before them
	int order[SCHEDULER_MAX_PROJECTS];
	int projects = scheduler_accounting_listing(acc, order);
	for (int i = 0; i < projects; i++) {
		char next[32] = "";
		indigo_property *property = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_PROJECT_PROPERTY_NAME, ACCOUNTING_GROUP, "Project", INDIGO_OK_STATE, INDIGO_RW_PERM, 9);
		int count = 0;
		const char *title;
		bool continues, expired = false;
		if (order[i] < 0) {
			scheduler_next_quota *entry = acc->next_quotas - 1 - order[i];
			scheduler_hours_decimal(entry->quota, next, sizeof(next));
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_PROJECT_ITEM_NAME, "Project", entry->name);
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_NEXT_QUOTA_ITEM_NAME, "Next quota (h)", next);
			title = entry->title;
			continues = entry->continues;
		} else {
			scheduler_project *project = acc->projects + order[i];
			char quota[32], used[32];
			scheduler_hours_decimal(project->quota, quota, sizeof(quota));
			scheduler_hours_decimal(project->used_time, used, sizeof(used));
			int index = acc->next_set ? scheduler_accounting_find_next(acc, project->name) : -1;
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_PROJECT_ITEM_NAME, "Project", project->name);
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_QUOTA_ITEM_NAME, "Quota (h)", quota);
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_ADJUST_ITEM_NAME, "Adjust (h)", "");
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_NOTE_ITEM_NAME, "Note", "");
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_USED_ITEM_NAME, "Used (h)", used);
			if (index >= 0) {
				scheduler_hours_decimal(acc->next_quotas[index].quota, next, sizeof(next));
				indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_NEXT_QUOTA_ITEM_NAME, "Next quota (h)", next);
			}
			title = project->title;
			continues = project->continues;
			expired = project->expired;
		}
		if (*title) {
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_TITLE_ITEM_NAME, "Title", title);
		}
		if (continues) {
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_CONTINUES_ITEM_NAME, "Continues", "yes");
		}
		if (expired) {
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_PROJECT_EXPIRED_ITEM_NAME, "Expired", "yes");
		}
		property->count = count;
		indigo_save_property(device, NULL, property);
		indigo_release_property(property);
	}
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
	indigo_save_property(device, NULL, HISTORY_LENGTH_PROPERTY);
	// the ID counters, the urgent counters and the safety; a hold that only awaits the first safety information is no unsafe report, it keeps the saved state
	bool unsafe = PRIVATE_DATA->safety.safety_awaited ? PRIVATE_DATA->saved_unsafe : PRIVATE_DATA->safety.unsafe_now;
	char next_task_id[32], next_event_id[32], urgent_done[32], urgent_failed[32], safety[64];
	snprintf(next_task_id, sizeof(next_task_id), "%d", PRIVATE_DATA->next_task_id);
	snprintf(next_event_id, sizeof(next_event_id), "%d", PRIVATE_DATA->next_event_id);
	snprintf(urgent_done, sizeof(urgent_done), "%d", PRIVATE_DATA->urgent_done);
	snprintf(urgent_failed, sizeof(urgent_failed), "%d", PRIVATE_DATA->urgent_failed);
	scheduler_safety_text(PRIVATE_DATA->safety.last_unsafe, unsafe, safety, sizeof(safety));
	// the closed semester only while it is closed
	indigo_property *state = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_RESTORE_STATE_PROPERTY_NAME, ADVANCED_GROUP, "Restore state", INDIGO_OK_STATE, INDIGO_RW_PERM, PRIVATE_DATA->semester_closed ? 6 : 5);
	indigo_init_text_item(state->items + 0, AGENT_SCHEDULER_RESTORE_STATE_NEXT_TASK_ID_ITEM_NAME, "Next task ID", next_task_id);
	indigo_init_text_item(state->items + 1, AGENT_SCHEDULER_RESTORE_STATE_NEXT_EVENT_ID_ITEM_NAME, "Next event ID", next_event_id);
	indigo_init_text_item(state->items + 2, AGENT_SCHEDULER_RESTORE_STATE_URGENT_DONE_ITEM_NAME, "Urgent done", urgent_done);
	indigo_init_text_item(state->items + 3, AGENT_SCHEDULER_RESTORE_STATE_URGENT_FAILED_ITEM_NAME, "Urgent failed or expired", urgent_failed);
	indigo_init_text_item(state->items + 4, AGENT_SCHEDULER_RESTORE_STATE_SAFETY_ITEM_NAME, "Safety", safety);
	if (PRIVATE_DATA->semester_closed) {
		indigo_init_text_item(state->items + 5, AGENT_SCHEDULER_RESTORE_STATE_SEMESTER_CLOSED_ITEM_NAME, "Semester closed", "yes");
	}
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
	// an immediate save asked for in this pass is not postponed; otherwise the changes in quick succession are written once, SAVE_DELAY after the last of them
	if (PRIVATE_DATA->due.save_now) {
		return;
	}
	PRIVATE_DATA->due.save_due = indigo_monotonic_time() + SAVE_DELAY;
}

// a charge or an adjustment of the used time is saved at the end of the same pass, SCHEDULER.md "Persistence"
void schedule_save_now(indigo_device *device) {
	PRIVATE_DATA->due.save_due = indigo_monotonic_time();
	PRIVATE_DATA->due.save_now = true;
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

// the newest rows of the log of the profile, at most the history length, become the history; the file itself is not changed
static void read_history(indigo_device *device) {
	char path[512];
	if (!history_log_path(device, path, sizeof(path))) {
		return;
	}
	scheduler_log_read_newest(path, &PRIVATE_DATA->records);
}

// at every configuration load: the newest rows of the log, and the ID counters raised above every ID of the log, SCHEDULER_DATA_MODEL.md section 6.1
void load_history(indigo_device *device) {
	char path[512];
	read_history(device);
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

// AGENT_SCHEDULER_HISTORY_LENGTH: a shorter history shows fewer of the newest records, a longer one reads the older rows from the log again; the log itself keeps every row
void set_history_length(indigo_device *device, int length) {
	int previous = PRIVATE_DATA->records.limit;
	if (length < previous) {
		scheduler_records_limit(&PRIVATE_DATA->records, length);
	} else if (length > previous) {
		PRIVATE_DATA->records.limit = length;
		read_history(device);
	}
}

// a record that ends: appended to the log and to the history, where it takes the place of the oldest record at the history length
void finish_record(indigo_device *device, scheduler_record *record) {
	char path[512];
	if (!history_log_path(device, path, sizeof(path)) || !scheduler_log_append_mode(path, record, PRIVATE_DATA->accounting.enabled)) {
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

// an instantaneous event of the accounting, a new semester or an adjustment: ended at once, appended to the log and the history, never active
void write_event(indigo_device *device, scheduler_record_kind kind, const char *project, bool charged, long long charge, const char *reason) {
	if (PRIVATE_DATA->next_event_id == INT_MAX) {
		return;
	}
	scheduler_record event;
	memset(&event, 0, sizeof(event));
	event.number = PRIVATE_DATA->next_event_id++;
	event.kind = kind;
	event.state = RECORD_ENDED;
	event.quality = -1;
	event.start = event.end = time(NULL);
	scheduler_night_date(event.start, site_longitude(device), event.night, sizeof(event.night));
	scheduler_record_set_text(&event, "", "", reason);
	snprintf(event.project, sizeof(event.project), "%s", project != NULL ? project : "");
	event.charged = charged;
	event.charge = charge;
	finish_record(device, &event);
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
		scheduler_log_append_mode(path, run, PRIVATE_DATA->accounting.enabled);
		PRIVATE_DATA->records.running_valid = false;
	}
	for (int i = 0; i < RECORD_EVENT_KINDS; i++) {
		if (PRIVATE_DATA->records.event_valid[i]) {
			scheduler_record *event = PRIVATE_DATA->records.events + i;
			event->end = now;
			event->state = RECORD_ENDED;
			scheduler_log_append_mode(path, event, PRIVATE_DATA->accounting.enabled);
			PRIVATE_DATA->records.event_valid[i] = false;
		}
	}
}

// CLEAR_HISTORY: the log is emptied to its header line at once and the history removed; the ID counters are kept and saved, so no ID is given again; false when the log could not be cleared
bool clear_history(indigo_device *device) {
	char path[512];
	if (history_log_path(device, path, sizeof(path)) && !scheduler_log_clear_mode(path, PRIVATE_DATA->accounting.enabled)) {
		return false;
	}
	scheduler_records_clear(&PRIVATE_DATA->records);
	PRIVATE_DATA->urgent_done = PRIVATE_DATA->urgent_failed = 0;
	return true;
}
