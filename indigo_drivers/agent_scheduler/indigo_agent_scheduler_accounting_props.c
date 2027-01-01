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

/** INDIGO Scheduler agent, the properties of the project time accounting
 \file indigo_agent_scheduler_accounting_props.c
 */

#include "indigo_agent_scheduler_internal.h"

#define ACC													(&PRIVATE_DATA->accounting)
#define MODEL												(&PRIVATE_DATA->accounting.model)
#define SEMESTERS										(&PRIVATE_DATA->accounting.model.semesters)
#define PROJECTS										(&PRIVATE_DATA->accounting.model.projects)
#define LEDGER											(&PRIVATE_DATA->accounting.model.ledger)

#define ACCOUNTING_PROPERTY					(ACC->accounting_property)
#define ACCOUNTING_ENABLED_ITEM			(ACCOUNTING_PROPERTY->items + 0)
#define ACCOUNTING_DISABLED_ITEM		(ACCOUNTING_PROPERTY->items + 1)
#define CURRENT_SEMESTER_PROPERTY		(ACC->current_semester_property)
#define CURRENT_SEMESTER_NAME_ITEM	(CURRENT_SEMESTER_PROPERTY->items + 0)
#define CURRENT_SEMESTER_START_ITEM	(CURRENT_SEMESTER_PROPERTY->items + 1)
#define CURRENT_SEMESTER_END_ITEM		(CURRENT_SEMESTER_PROPERTY->items + 2)
#define CURRENT_SEMESTER_LEFT_ITEM	(CURRENT_SEMESTER_PROPERTY->items + 3)
#define CURRENT_SEMESTER_NEXT_ITEM	(CURRENT_SEMESTER_PROPERTY->items + 4)
#define ADD_SEMESTER_PROPERTY				(ACC->add_semester_property)
#define DELETE_SEMESTER_PROPERTY		(ACC->delete_semester_property)
#define DELETE_SEMESTER_NAME_ITEM		(DELETE_SEMESTER_PROPERTY->items + 0)
#define ADD_PROJECT_PROPERTY				(ACC->add_project_property)
#define DELETE_PROJECT_PROPERTY			(ACC->delete_project_property)
#define ADJUST_PROPERTY							(ACC->adjust_property)
#define PROJECTS_PROPERTY						(ACC->projects_property)
#define PROJECTS_HEADER_ITEM				(PROJECTS_PROPERTY->items + 0)

#define NO_CURRENT_SEMESTER					"no current semester"

// -------------------------------------------------------------------------------- Helpers

// every item is sent, so that a client learns the kept values it has to roll back to
static void refuse(indigo_device *device, indigo_property *property, const char *format, ...) {
	char message[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(message, sizeof(message), format, args);
	va_end(args);
	for (int i = 0; i < property->count; i++) {
		property->items[i].do_update = true;
	}
	property->state = INDIGO_ALERT_STATE;
	indigo_update_property(device, property, "%s", message);
}

// every item of a request property is emptied, the request is answered
static void clear_items(indigo_property *property) {
	for (int i = 0; i < property->count; i++) {
		indigo_set_text_item_value(property->items + i, "");
	}
}

// the trimmed value of an item of a request, empty when the request lacks it; has tells whether it has it
static void request_value(indigo_property *request, const char *name, char *value, size_t size, bool *has) {
	indigo_item *item = indigo_get_item(request, name);
	if (has != NULL) {
		*has = item != NULL;
	}
	scheduler_trimmed(item != NULL ? indigo_get_text_item_value(item) : "", value, size);
}

// a change of the accounting changes the next decision, the plan and the view of the projects
static void accounting_changed(indigo_device *device) {
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	ACC->projects_dirty = true;
}

static bool restoring(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	bool result = PRIVATE_DATA->restore != RESTORE_NONE;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	return result;
}

// the run in progress is bound to the project and the semester of the slots
static bool run_bound_to(indigo_device *device, int project, int semester) {
	if (!ACC->run_bound || !task_run_in_progress(device)) {
		return false;
	}
	bool bound_project = project < 0 || scheduler_projects_find(PROJECTS, ACC->run_project) == project;
	return bound_project && SEMESTERS->slots[semester].serial == ACC->run_serial;
}

// the balance rows of the allocations of a semester, in ID order, for the projects of only (-1 for all); returns their count
static int write_balances(indigo_device *device, int semester, int only, time_t ended) {
	const scheduler_semester *entry = SEMESTERS->slots + semester;
	char reason[INDIGO_VALUE_SIZE];
	int count = 0;
	for (int i = 0; i < PROJECTS->count; i++) {
		int project = PROJECTS->order[i];
		const scheduler_allocation *allocation = &LEDGER->cells[project][semester];
		if (!allocation->set || (only >= 0 && project != only)) {
			continue;
		}
		scheduler_ledger_balance_text(PROJECTS->slots[project].id, entry->name, ended, allocation, reason, sizeof(reason));
		write_event(device, RECORD_KIND_BALANCE, PROJECTS->slots[project].id, false, 0, reason);
		count++;
	}
	return count;
}

// a semester or project deleted before the balance of a begun, unbalanced semester gets its balance rows now
static void balance_before_delete(indigo_device *device, int semester, int only, time_t now) {
	const scheduler_semester *entry = SEMESTERS->slots + semester;
	if (entry->balanced || entry->start > now) {
		return;
	}
	write_balances(device, semester, only, entry->end != 0 && entry->end < now ? entry->end : now);
}

// -------------------------------------------------------------------------------- Dynamic properties

// the value of an hours item: empty for no allocation
static void hours_item_value(const scheduler_allocation *allocation, char *text, size_t size) {
	*text = 0;
	if (allocation->set) {
		scheduler_hours_value(allocation->hours, text, size);
	}
}

static void project_label(const scheduler_project *project, char *label, size_t size) {
	if (*project->title) {
		snprintf(label, size, "%s %s", project->id, project->title);
	} else {
		snprintf(label, size, "%s", project->id);
	}
}

static void define_property(indigo_device *device, indigo_property *property) {
	indigo_define_property(device, property, NULL);
}

// the items of a project property, TITLE and the hours of every semester in START order; called under the property mutex
static indigo_property *fill_project_property(indigo_device *device, indigo_property *property, int project) {
	const scheduler_project *entry = PROJECTS->slots + project;
	char name[INDIGO_NAME_SIZE], label[INDIGO_VALUE_SIZE], value[32];
	scheduler_project_property_name(entry->id, name, sizeof(name));
	project_label(entry, label, sizeof(label));
	if (property == NULL) {
		property = indigo_init_text_property(NULL, device->name, name, SEMESTERS_AND_PROJECTS_GROUP, label, INDIGO_OK_STATE, INDIGO_RW_PERM, 1 + SEMESTERS->count);
	} else {
		property = indigo_resize_property(property, 1 + SEMESTERS->count);
		INDIGO_COPY_VALUE(property->label, label);
	}
	indigo_init_text_item(property->items + 0, AGENT_SCHEDULER_PROJECT_TITLE_ITEM_NAME, "Title", "%s", entry->title);
	for (int i = 0; i < SEMESTERS->count; i++) {
		const scheduler_semester *semester = SEMESTERS->slots + SEMESTERS->order[i];
		char item_label[INDIGO_VALUE_SIZE];
		snprintf(item_label, sizeof(item_label), "Hours in %s", semester->name);
		hours_item_value(&LEDGER->cells[project][SEMESTERS->order[i]], value, sizeof(value));
		indigo_init_text_item(property->items + 1 + i, semester->name, item_label, "%s", value);
	}
	property->state = INDIGO_OK_STATE;
	return property;
}

static void define_project_property(indigo_device *device, int project) {
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	ACC->project_properties[project] = fill_project_property(device, ACC->project_properties[project], project);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	define_property(device, ACC->project_properties[project]);
}

static void delete_project_property(indigo_device *device, int project) {
	indigo_property *property = ACC->project_properties[project];
	if (property == NULL) {
		return;
	}
	indigo_delete_property(device, property, NULL);
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	ACC->project_properties[project] = NULL;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	indigo_release_property(property);
}

// the items of every project property follow the semesters: defined again only when a semester was added or deleted or the order changed
static void follow_layout(indigo_device *device) {
	if (ACC->project_layout == SEMESTERS->layout) {
		return;
	}
	ACC->project_layout = SEMESTERS->layout;
	for (int i = 0; i < PROJECTS->count; i++) {
		int project = PROJECTS->order[i];
		if (ACC->project_properties[project] != NULL) {
			indigo_delete_property(device, ACC->project_properties[project], NULL);
		}
		define_project_property(device, project);
	}
}

// the values of a defined project property, TITLE and the hours of every semester, set so that the next update sends the changed ones; called under the property mutex
static void set_project_values(indigo_device *device, indigo_property *property, int project) {
	char value[32];
	indigo_set_text_item_value(property->items + 0, PROJECTS->slots[project].title);
	for (int i = 0; i < SEMESTERS->count && 1 + i < property->count; i++) {
		hours_item_value(&LEDGER->cells[project][SEMESTERS->order[i]], value, sizeof(value));
		indigo_set_text_item_value(property->items + 1 + i, value);
	}
}

static void fill_semester_items(indigo_property *property, const scheduler_semester *semester) {
	char start[SCHEDULER_ISO_SIZE], end[SCHEDULER_ISO_SIZE];
	scheduler_semester_time_text(semester->start, start, sizeof(start));
	scheduler_semester_time_text(semester->end, end, sizeof(end));
	indigo_set_text_item_value(property->items + 0, start);
	indigo_set_text_item_value(property->items + 1, end);
}

static void define_semester_property(indigo_device *device, int slot) {
	const scheduler_semester *semester = SEMESTERS->slots + slot;
	char name[INDIGO_NAME_SIZE], label[INDIGO_VALUE_SIZE];
	scheduler_semester_property_name(semester->name, name, sizeof(name));
	snprintf(label, sizeof(label), "Semester %s", semester->name);
	indigo_property *property = indigo_init_text_property(NULL, device->name, name, SEMESTERS_AND_PROJECTS_GROUP, label, INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
	indigo_init_text_item(property->items + 0, AGENT_SCHEDULER_SEMESTER_START_ITEM_NAME, "Start (UTC)", "");
	indigo_init_text_item(property->items + 1, AGENT_SCHEDULER_SEMESTER_END_ITEM_NAME, "End (UTC, empty = open)", "");
	fill_semester_items(property, semester);
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	ACC->semester_properties[slot] = property;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	define_property(device, property);
}

static void delete_semester_property(indigo_device *device, int slot) {
	indigo_property *property = ACC->semester_properties[slot];
	if (property == NULL) {
		return;
	}
	indigo_delete_property(device, property, NULL);
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	ACC->semester_properties[slot] = NULL;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	indigo_release_property(property);
}

// -------------------------------------------------------------------------------- Lifecycle

bool accounting_attach(indigo_device *device) {
	memset(ACC, 0, sizeof(*ACC));
	scheduler_accounting_init(MODEL);
	ACC->project_layout = SEMESTERS->layout;
	// -------------------------------------------------------------------------------- AGENT_SCHEDULER_ACCOUNTING
	ACCOUNTING_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_ACCOUNTING_PROPERTY_NAME, ACCOUNTING_GROUP, "Project time accounting", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
	if (ACCOUNTING_PROPERTY == NULL) {
		return false;
	}
	indigo_init_switch_item(ACCOUNTING_ENABLED_ITEM, AGENT_SCHEDULER_ACCOUNTING_ENABLED_ITEM_NAME, "Enabled", false);
	indigo_init_switch_item(ACCOUNTING_DISABLED_ITEM, AGENT_SCHEDULER_ACCOUNTING_DISABLED_ITEM_NAME, "Disabled", true);
	// -------------------------------------------------------------------------------- AGENT_SCHEDULER_CURRENT_SEMESTER
	CURRENT_SEMESTER_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_CURRENT_SEMESTER_PROPERTY_NAME, ACCOUNTING_GROUP, "Current semester", INDIGO_IDLE_STATE, INDIGO_RO_PERM, 5);
	if (CURRENT_SEMESTER_PROPERTY == NULL) {
		return false;
	}
	indigo_init_text_item(CURRENT_SEMESTER_NAME_ITEM, AGENT_SCHEDULER_CURRENT_SEMESTER_NAME_ITEM_NAME, "Name", "");
	indigo_init_text_item(CURRENT_SEMESTER_START_ITEM, AGENT_SCHEDULER_CURRENT_SEMESTER_START_ITEM_NAME, "Start (UTC)", "");
	indigo_init_text_item(CURRENT_SEMESTER_END_ITEM, AGENT_SCHEDULER_CURRENT_SEMESTER_END_ITEM_NAME, "End (UTC)", "");
	indigo_init_text_item(CURRENT_SEMESTER_LEFT_ITEM, AGENT_SCHEDULER_CURRENT_SEMESTER_LEFT_ITEM_NAME, "Time left", NO_CURRENT_SEMESTER);
	indigo_init_text_item(CURRENT_SEMESTER_NEXT_ITEM, AGENT_SCHEDULER_CURRENT_SEMESTER_NEXT_ITEM_NAME, "Next semester", "");
	// -------------------------------------------------------------------------------- AGENT_SCHEDULER_ADD_SEMESTER
	ADD_SEMESTER_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADD_SEMESTER_PROPERTY_NAME, ACCOUNTING_GROUP, "Add semester", INDIGO_OK_STATE, INDIGO_RW_PERM, 4);
	if (ADD_SEMESTER_PROPERTY == NULL) {
		return false;
	}
	indigo_init_text_item(ADD_SEMESTER_PROPERTY->items + 0, AGENT_SCHEDULER_ADD_SEMESTER_NAME_ITEM_NAME, "Name", "");
	indigo_init_text_item(ADD_SEMESTER_PROPERTY->items + 1, AGENT_SCHEDULER_ADD_SEMESTER_START_ITEM_NAME, "Start (YYYY-MM-DDTHH:MM:SSZ, or the date of the first night)", "");
	indigo_init_text_item(ADD_SEMESTER_PROPERTY->items + 2, AGENT_SCHEDULER_ADD_SEMESTER_END_ITEM_NAME, "End (YYYY-MM-DDTHH:MM:SSZ, or the date of the last night, empty = open)", "");
	indigo_init_text_item(ADD_SEMESTER_PROPERTY->items + 3, AGENT_SCHEDULER_ADD_SEMESTER_COPY_FROM_ITEM_NAME, "Copy hours from (semester, optional)", "");
	// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DELETE_SEMESTER
	DELETE_SEMESTER_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DELETE_SEMESTER_PROPERTY_NAME, ACCOUNTING_GROUP, "Delete semester", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
	if (DELETE_SEMESTER_PROPERTY == NULL) {
		return false;
	}
	indigo_init_text_item(DELETE_SEMESTER_NAME_ITEM, AGENT_SCHEDULER_DELETE_SEMESTER_NAME_ITEM_NAME, "Name", "");
	INDIGO_COPY_VALUE(DELETE_SEMESTER_NAME_ITEM->hints, "warn_on_set:\"Delete the semester? The hours of every project in it are deleted, the history keeps the balances\";");
	// -------------------------------------------------------------------------------- AGENT_SCHEDULER_ADD_PROJECT
	ADD_PROJECT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADD_PROJECT_PROPERTY_NAME, ACCOUNTING_GROUP, "Add project", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
	if (ADD_PROJECT_PROPERTY == NULL) {
		return false;
	}
	indigo_init_text_item(ADD_PROJECT_PROPERTY->items + 0, AGENT_SCHEDULER_ADD_PROJECT_PROJECT_ITEM_NAME, "Project ID", "");
	indigo_init_text_item(ADD_PROJECT_PROPERTY->items + 1, AGENT_SCHEDULER_ADD_PROJECT_TITLE_ITEM_NAME, "Title (optional)", "");
	// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DELETE_PROJECT
	DELETE_PROJECT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DELETE_PROJECT_PROPERTY_NAME, ACCOUNTING_GROUP, "Delete project", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
	if (DELETE_PROJECT_PROPERTY == NULL) {
		return false;
	}
	indigo_init_text_item(DELETE_PROJECT_PROPERTY->items + 0, AGENT_SCHEDULER_DELETE_PROJECT_PROJECT_ITEM_NAME, "Project", "");
	// -------------------------------------------------------------------------------- AGENT_SCHEDULER_ADJUST
	ADJUST_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADJUST_PROPERTY_NAME, ACCOUNTING_GROUP, "Adjust used time", INDIGO_OK_STATE, INDIGO_RW_PERM, 4);
	if (ADJUST_PROPERTY == NULL) {
		return false;
	}
	indigo_init_text_item(ADJUST_PROPERTY->items + 0, AGENT_SCHEDULER_ADJUST_PROJECT_ITEM_NAME, "Project", "");
	indigo_init_text_item(ADJUST_PROPERTY->items + 1, AGENT_SCHEDULER_ADJUST_SEMESTER_ITEM_NAME, "Semester (empty = current)", "");
	indigo_init_text_item(ADJUST_PROPERTY->items + 2, AGENT_SCHEDULER_ADJUST_HOURS_ITEM_NAME, "Hours (+ charge, - refund)", "");
	indigo_init_text_item(ADJUST_PROPERTY->items + 3, AGENT_SCHEDULER_ADJUST_NOTE_ITEM_NAME, "Note (required)", "");
	// -------------------------------------------------------------------------------- AGENT_SCHEDULER_PROJECTS
	PROJECTS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_PROJECTS_PROPERTY_NAME, ACCOUNTING_GROUP, "Projects", INDIGO_OK_STATE, INDIGO_RO_PERM, 1 + SCHEDULER_MAX_PROJECTS);
	if (PROJECTS_PROPERTY == NULL) {
		return false;
	}
	indigo_init_text_item(PROJECTS_HEADER_ITEM, AGENT_SCHEDULER_PROJECTS_HEADER_ITEM_NAME, "Header", SCHEDULER_PROJECTS_HEADER);
	for (int i = 1; i <= SCHEDULER_MAX_PROJECTS; i++) {
		char name[INDIGO_NAME_SIZE];
		snprintf(name, sizeof(name), AGENT_SCHEDULER_PROJECTS_ITEM_NAME, i);
		indigo_init_text_item(PROJECTS_PROPERTY->items + i, name, "", "");
	}
	PROJECTS_PROPERTY->count = 1;
	ACC->projects_listed = PROJECTS->generation;
	return true;
}

#define FIXED_PROPERTIES	8

// the fixed properties in the order generic clients show them, into the array of the caller, so concurrent callers share nothing
static void fixed_properties(indigo_device *device, indigo_property *list[FIXED_PROPERTIES]) {
	list[0] = ACCOUNTING_PROPERTY;
	list[1] = CURRENT_SEMESTER_PROPERTY;
	list[2] = PROJECTS_PROPERTY;
	list[3] = ADD_SEMESTER_PROPERTY;
	list[4] = DELETE_SEMESTER_PROPERTY;
	list[5] = ADD_PROJECT_PROPERTY;
	list[6] = DELETE_PROJECT_PROPERTY;
	list[7] = ADJUST_PROPERTY;
}

void accounting_define(indigo_device *device) {
	indigo_property *list[FIXED_PROPERTIES];
	fixed_properties(device, list);
	for (int i = 0; i < FIXED_PROPERTIES; i++) {
		indigo_define_property(device, list[i], NULL);
	}
}

void accounting_detach(indigo_device *device) {
	for (int i = 0; i < SCHEDULER_MAX_SEMESTERS; i++) {
		delete_semester_property(device, i);
	}
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		delete_project_property(device, i);
	}
	indigo_property *list[FIXED_PROPERTIES];
	fixed_properties(device, list);
	for (int i = 0; i < FIXED_PROPERTIES; i++) {
		indigo_release_property(list[i]);
	}
}

// a copy taken under the property mutex: the handler changes the values, and frees or moves a dynamic property in its slot meanwhile,
// so the slot is read under the mutex too
static void define_copy(indigo_device *device, indigo_client *client, indigo_property **slot, indigo_property *selector) {
	indigo_property *copy = NULL;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_property *property = *slot;
	if (property != NULL && indigo_property_match(property, selector)) {
		copy = indigo_copy_property(NULL, property);
	}
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (copy == NULL) {
		return;
	}
	if (client != NULL) {
		indigo_define_property_to_client(device, client, copy, NULL);
	} else {
		indigo_define_property(device, copy, NULL);
	}
	indigo_release_property(copy);
}

void accounting_enumerate(indigo_device *device, indigo_client *client, indigo_property *property) {
	indigo_property *list[FIXED_PROPERTIES];
	fixed_properties(device, list);
	for (int i = 0; i < FIXED_PROPERTIES; i++) {
		define_copy(device, client, list + i, property);
	}
	for (int i = 0; i < SCHEDULER_MAX_SEMESTERS; i++) {
		define_copy(device, client, ACC->semester_properties + i, property);
	}
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		define_copy(device, client, ACC->project_properties + i, property);
	}
}

indigo_property *accounting_target(indigo_device *device, indigo_property *property) {
	indigo_property *list[FIXED_PROPERTIES];
	fixed_properties(device, list);
	for (int i = 0; i < FIXED_PROPERTIES; i++) {
		if (indigo_property_match_changeable(list[i], property)) {
			return list[i];
		}
	}
	// the dynamic properties come and go on the handler, read under the mutex; only their names are compared
	const char *prefix_semester = "AGENT_SCHEDULER_SEMESTER_", *prefix_project = "AGENT_SCHEDULER_PROJECT_";
	bool semester = !strncmp(property->name, prefix_semester, strlen(prefix_semester));
	bool project = !semester && !strncmp(property->name, prefix_project, strlen(prefix_project));
	indigo_property *target = NULL;
	if (!semester && !project) {
		return NULL;
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	for (int i = 0; semester && i < SCHEDULER_MAX_SEMESTERS && target == NULL; i++) {
		if (indigo_property_match_changeable(ACC->semester_properties[i], property)) {
			target = ACC->semester_properties[i];
		}
	}
	for (int i = 0; project && i < SCHEDULER_MAX_PROJECTS && target == NULL; i++) {
		if (indigo_property_match_changeable(ACC->project_properties[i], property)) {
			target = ACC->project_properties[i];
		}
	}
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	return target;
}

const scheduler_accounting *accounting_model(indigo_device *device) {
	return MODEL->enabled ? MODEL : NULL;
}

// -------------------------------------------------------------------------------- Requests

// AGENT_SCHEDULER_ACCOUNTING: the extra columns of the task list and the history follow the switch, the next decision and the plan too
static void set_accounting(indigo_device *device, indigo_property *request, bool config_reader) {
	indigo_property_copy_values(ACCOUNTING_PROPERTY, request, false);
	bool enabled = ACCOUNTING_ENABLED_ITEM->sw.value;
	ACCOUNTING_DISABLED_ITEM->sw.value = !enabled;
	bool changed = enabled != MODEL->enabled;
	MODEL->enabled = enabled;
	ACCOUNTING_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, ACCOUNTING_PROPERTY, config_reader || !changed ? NULL : enabled ? "Accounting enabled" : "Accounting disabled");
	if (!config_reader) {
		schedule_save(device);
	}
	if (changed) {
		// the history is shown in the layout of the mode
		scheduler_records_touch(&PRIVATE_DATA->records);
		accounting_changed(device);
	}
}

// why the text of START or END is refused
static void time_error(const char *item, const char *text, bool known, char *error, size_t size) {
	if (known && scheduler_date_valid(text)) {
		snprintf(error, size, "%s '%s' as local noon is after 9999-12-31T23:59:59Z; give an earlier date", item, text);
	} else if (scheduler_date_valid(text)) {
		snprintf(error, size, "%s '%s' without a time is local noon at the site, which is not known; give YYYY-MM-DDTHH:MM:SSZ", item, text);
	} else {
		snprintf(error, size, "%s '%s' is not YYYY-MM-DD or YYYY-MM-DDTHH:MM:SSZ", item, text);
	}
}

// the START and END texts of a request, both "YYYY-MM-DDTHH:MM:SSZ" or, while the site is known, "YYYY-MM-DD", see scheduler_semester_time_parse(); START required, END empty for an open semester
static bool parse_times(indigo_device *device, const char *start_text, const char *end_text, time_t *start, time_t *end, char *error, size_t size) {
	double longitude;
	bool known = site_known(device, &longitude);
	if (*start_text == 0) {
		snprintf(error, size, "START is required");
		return false;
	}
	if (!scheduler_semester_time_parse(start_text, false, known ? &longitude : NULL, start)) {
		time_error("START", start_text, known, error, size);
		return false;
	}
	if (!scheduler_semester_time_parse(end_text, true, known ? &longitude : NULL, end)) {
		time_error("END", end_text, known, error, size);
		return false;
	}
	return true;
}

// whether another semester has the property name of the name, without regard to case; names never contain '_', so this follows from the name, it guards the mapping
static bool property_name_taken(indigo_device *device, const char *name) {
	char mapped[INDIGO_NAME_SIZE], other[INDIGO_NAME_SIZE];
	scheduler_semester_property_name(name, mapped, sizeof(mapped));
	for (int i = 0; i < SEMESTERS->count; i++) {
		scheduler_semester_property_name(SEMESTERS->slots[SEMESTERS->order[i]].name, other, sizeof(other));
		if (!strcasecmp(mapped, other)) {
			return true;
		}
	}
	return false;
}

static void semester_event(indigo_device *device, const char *format, ...) {
	char reason[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(reason, sizeof(reason), format, args);
	va_end(args);
	write_event(device, RECORD_KIND_SEMESTER, "", false, 0, reason);
}

// a refused saved semester or project is told once more, apart from the answer of the request
static void skipped(indigo_device *device, bool config_reader, const char *kind, const char *name, const char *error) {
	if (config_reader) {
		indigo_send_message(device, NULL, "The saved %s '%s' was skipped: %s", kind, name, error);
	}
}

// AGENT_SCHEDULER_ADD_SEMESTER, SCHEDULER.md "Semesters": a later semester fixes the END of the open one; COPY_FROM copies the hours of every project; BALANCED only from the configuration
static void add_semester(indigo_device *device, indigo_property *request, bool config_reader) {
	char name[INDIGO_VALUE_SIZE], start_text[INDIGO_VALUE_SIZE], end_text[INDIGO_VALUE_SIZE], from[INDIGO_VALUE_SIZE], balanced[INDIGO_VALUE_SIZE];
	char error[INDIGO_VALUE_SIZE] = "", span[2 * SCHEDULER_ISO_SIZE + 8], fixed_iso[SCHEDULER_ISO_SIZE] = "", message[INDIGO_VALUE_SIZE];
	request_value(request, AGENT_SCHEDULER_ADD_SEMESTER_NAME_ITEM_NAME, name, sizeof(name), NULL);
	request_value(request, AGENT_SCHEDULER_ADD_SEMESTER_START_ITEM_NAME, start_text, sizeof(start_text), NULL);
	request_value(request, AGENT_SCHEDULER_ADD_SEMESTER_END_ITEM_NAME, end_text, sizeof(end_text), NULL);
	request_value(request, AGENT_SCHEDULER_ADD_SEMESTER_COPY_FROM_ITEM_NAME, from, sizeof(from), NULL);
	request_value(request, AGENT_SCHEDULER_ADD_SEMESTER_BALANCED_ITEM_NAME, balanced, sizeof(balanced), NULL);
	clear_items(ADD_SEMESTER_PROPERTY);
	if (SEMESTERS->count >= SCHEDULER_MAX_SEMESTERS) {
		skipped(device, config_reader, "semester", name, "at most 64 semesters");
		refuse(device, ADD_SEMESTER_PROPERTY, "Semester rejected: at most %d semesters", SCHEDULER_MAX_SEMESTERS);
		return;
	}
	time_t start = 0, end = 0;
	int source = -1;
	if (!scheduler_semester_name_valid(name)) {
		snprintf(error, sizeof(error), "a semester name is 1 to %d ASCII letters, digits, dots and dashes, not TITLE or PROJECT", SCHEDULER_SEMESTER_NAME_SIZE - 1);
	} else if (scheduler_semesters_find(SEMESTERS, name) >= 0 || property_name_taken(device, name)) {
		snprintf(error, sizeof(error), "it exists");
	} else if (parse_times(device, start_text, end_text, &start, &end, error, sizeof(error)) && scheduler_semesters_check(SEMESTERS, -1, start, end, true, error, sizeof(error)) && *from && (source = scheduler_semesters_find(SEMESTERS, from)) < 0) {
		snprintf(error, sizeof(error), "COPY_FROM '%.64s' is not a semester", from);
	}
	int fixed = -1, slot = -1;
	if (*error == 0) {
		slot = scheduler_semesters_add(SEMESTERS, name, start, end, &fixed, error, sizeof(error));
	}
	if (slot < 0) {
		skipped(device, config_reader, "semester", name, error);
		refuse(device, ADD_SEMESTER_PROPERTY, "Semester '%s' rejected: %s", name, error);
		return;
	}
	scheduler_semester *semester = SEMESTERS->slots + slot;
	semester->balanced = config_reader && !strcasecmp(balanced, "yes");
	define_semester_property(device, slot);
	if (fixed >= 0) {
		indigo_property *property = ACC->semester_properties[fixed];
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		fill_semester_items(property, SEMESTERS->slots + fixed);
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		indigo_update_property(device, property, NULL);
		scheduler_time_to_iso(SEMESTERS->slots[fixed].end, fixed_iso, sizeof(fixed_iso));
	}
	int projects[SCHEDULER_MAX_PROJECTS], copied = 0;
	if (source >= 0) {
		copied = scheduler_ledger_copy(LEDGER, source, slot, projects);
	}
	follow_layout(device);
	scheduler_semester_span_text(semester, span, sizeof(span));
	int length = snprintf(message, sizeof(message), "Semester '%s' added, %s", semester->name, span);
	if (fixed >= 0) {
		length += snprintf(message + length, sizeof(message) - length, "; semester '%s' now ends at %s", SEMESTERS->slots[fixed].name, fixed_iso);
	}
	if (source >= 0) {
		snprintf(message + length, sizeof(message) - length, "; the hours of %d projects were copied from '%s'", copied, SEMESTERS->slots[source].name);
	}
	if (!config_reader) {
		char reason[INDIGO_VALUE_SIZE], extra[INDIGO_VALUE_SIZE] = "";
		length = 0;
		if (fixed >= 0) {
			length = snprintf(extra, sizeof(extra), ", '%s' now ends at %s", SEMESTERS->slots[fixed].name, fixed_iso);
		}
		if (source >= 0) {
			snprintf(extra + length, sizeof(extra) - length, ", hours of %d projects copied from '%s'", copied, SEMESTERS->slots[source].name);
		}
		semester_event(device, "semester '%s' added, %s%s", semester->name, span, extra);
		scheduler_allocation none = { 0 };
		for (int i = 0; i < copied; i++) {
			scheduler_ledger_allocation_text(PROJECTS->slots[projects[i]].id, semester->name, &none, &LEDGER->cells[projects[i]][slot], SEMESTERS->slots[source].name, reason, sizeof(reason));
			write_event(device, RECORD_KIND_ALLOCATION, PROJECTS->slots[projects[i]].id, false, 0, reason);
		}
		schedule_save(device);
	}
	ADD_SEMESTER_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, ADD_SEMESTER_PROPERTY, config_reader ? NULL : "%s", message);
	accounting_changed(device);
}

// AGENT_SCHEDULER_SEMESTER_<name>: START and END, a missing item keeps its value; a refusal shows the kept values
static void edit_semester(indigo_device *device, int slot, indigo_property *request) {
	scheduler_semester *semester = SEMESTERS->slots + slot;
	indigo_property *property = ACC->semester_properties[slot];
	char start_text[INDIGO_VALUE_SIZE], end_text[INDIGO_VALUE_SIZE], error[INDIGO_VALUE_SIZE] = "", span[2 * SCHEDULER_ISO_SIZE + 8];
	bool has_start, has_end;
	request_value(request, AGENT_SCHEDULER_SEMESTER_START_ITEM_NAME, start_text, sizeof(start_text), &has_start);
	request_value(request, AGENT_SCHEDULER_SEMESTER_END_ITEM_NAME, end_text, sizeof(end_text), &has_end);
	if (!has_start) {
		scheduler_semester_time_text(semester->start, start_text, sizeof(start_text));
	}
	if (!has_end) {
		scheduler_semester_time_text(semester->end, end_text, sizeof(end_text));
	}
	time_t start, end, now = time(NULL);
	bool unchanged = false;
	if (parse_times(device, start_text, end_text, &start, &end, error, sizeof(error))) {
		unchanged = start == semester->start && end == semester->end;
	}
	if (*error || (!unchanged && !scheduler_semesters_edit(SEMESTERS, slot, start, end, error, sizeof(error)))) {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		fill_semester_items(property, semester);
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		refuse(device, property, "Semester '%s' rejected: %s", semester->name, error);
		return;
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	fill_semester_items(property, semester);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	property->state = INDIGO_OK_STATE;
	if (unchanged) {
		indigo_update_property(device, property, NULL);
		return;
	}
	scheduler_semester_span_text(semester, span, sizeof(span));
	const char *note = "";
	time_t until = scheduler_semester_until(semester);
	if (semester->balanced && (until == 0 || until > now)) {
		semester->balanced = false;
		note = "; it is current again, its balances are written again when it ends";
	} else if (!semester->balanced && until != 0 && until <= now && semester->start <= now) {
		note = "; it has ended, its balances follow";
	}
	indigo_update_property(device, property, "Semester '%s' %s%s", semester->name, span, note);
	semester_event(device, "semester '%s' changed, %s", semester->name, span);
	follow_layout(device);
	schedule_save(device);
	accounting_changed(device);
}

// AGENT_SCHEDULER_DELETE_SEMESTER: the balances of a begun semester first, then its allocations and its property
static void delete_semester(indigo_device *device, indigo_property *request) {
	char name[INDIGO_VALUE_SIZE];
	request_value(request, AGENT_SCHEDULER_DELETE_SEMESTER_NAME_ITEM_NAME, name, sizeof(name), NULL);
	clear_items(DELETE_SEMESTER_PROPERTY);
	int slot = scheduler_semesters_find(SEMESTERS, name);
	if (slot < 0) {
		refuse(device, DELETE_SEMESTER_PROPERTY, "Semester '%s' not found", name);
		return;
	}
	time_t now = time(NULL);
	char stored[SCHEDULER_SEMESTER_NAME_SIZE];
	snprintf(stored, sizeof(stored), "%s", SEMESTERS->slots[slot].name);
	bool current = scheduler_semesters_at(SEMESTERS, now) == slot;
	balance_before_delete(device, slot, -1, now);
	int count = 0;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
		if (LEDGER->cells[i][slot].set) {
			count++;
		}
	}
	scheduler_ledger_clear_semester(LEDGER, slot);
	delete_semester_property(device, slot);
	scheduler_semesters_delete(SEMESTERS, slot);
	follow_layout(device);
	semester_event(device, "semester '%s' deleted, hours of %d projects removed", stored, count);
	DELETE_SEMESTER_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, DELETE_SEMESTER_PROPERTY, "Semester '%s' deleted, the hours of %d projects were removed%s", stored, count, current ? "; no task of a project starts until a semester is current" : "");
	schedule_save_now(device);
	accounting_changed(device);
}

// AGENT_SCHEDULER_ADD_PROJECT: the ID and the title; from the configuration also the allocations, one item per semester
static void add_project(indigo_device *device, indigo_property *request, bool config_reader) {
	char id[INDIGO_VALUE_SIZE], title[INDIGO_VALUE_SIZE], error[INDIGO_VALUE_SIZE];
	request_value(request, AGENT_SCHEDULER_ADD_PROJECT_PROJECT_ITEM_NAME, id, sizeof(id), NULL);
	request_value(request, AGENT_SCHEDULER_ADD_PROJECT_TITLE_ITEM_NAME, title, sizeof(title), NULL);
	clear_items(ADD_PROJECT_PROPERTY);
	char mapped[INDIGO_NAME_SIZE];
	scheduler_project_property_name(id, mapped, sizeof(mapped));
	bool taken = false;
	for (int i = 0; i < PROJECTS->count && !taken; i++) {
		char other[INDIGO_NAME_SIZE];
		scheduler_project_property_name(PROJECTS->slots[PROJECTS->order[i]].id, other, sizeof(other));
		taken = !strcasecmp(mapped, other);
	}
	int slot = -1;
	if (taken && scheduler_project_id_valid(id)) {
		snprintf(error, sizeof(error), "Project '%.64s' rejected: it exists", id);
	} else {
		slot = scheduler_projects_add(PROJECTS, id, title, error, sizeof(error));
	}
	if (slot < 0) {
		skipped(device, config_reader, "project", id, error);
		refuse(device, ADD_PROJECT_PROPERTY, "%s", error);
		return;
	}
	scheduler_ledger_clear_project(LEDGER, slot);
	if (config_reader) {
		for (int i = 0; i < request->count; i++) {
			const char *item = request->items[i].name;
			if (!strcmp(item, AGENT_SCHEDULER_ADD_PROJECT_PROJECT_ITEM_NAME) || !strcmp(item, AGENT_SCHEDULER_ADD_PROJECT_TITLE_ITEM_NAME)) {
				continue;
			}
			int semester = scheduler_semesters_find(SEMESTERS, item);
			scheduler_allocation allocation;
			if (semester < 0) {
				INDIGO_DRIVER_LOG(DRIVER_NAME, "Saved hours of project '%s' in unknown semester '%s' were skipped", PROJECTS->slots[slot].id, item);
			} else if (!scheduler_allocation_decode(indigo_get_text_item_value(request->items + i), &allocation)) {
				INDIGO_DRIVER_LOG(DRIVER_NAME, "Saved hours '%s' of project '%s' in semester '%s' were skipped", indigo_get_text_item_value(request->items + i), PROJECTS->slots[slot].id, item);
			} else {
				LEDGER->cells[slot][semester] = allocation;
			}
		}
	} else {
		schedule_save(device);
	}
	define_project_property(device, slot);
	ADD_PROJECT_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, ADD_PROJECT_PROPERTY, config_reader ? NULL : "Project '%s' added", PROJECTS->slots[slot].id);
	accounting_changed(device);
}

// the tasks of the project of the slot that are not hooks
static int project_tasks(indigo_device *device, int project) {
	int count = 0;
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
		if (scheduler_projects_resolve(PROJECTS, task) == project + 1 && !is_hook(device, task)) {
			count++;
		}
	}
	return count;
}

// AGENT_SCHEDULER_DELETE_PROJECT: the balances of its allocations in begun semesters first; its tasks then show "unknown project", a run of it still going on is not charged
static void delete_project(indigo_device *device, indigo_property *request) {
	char id[INDIGO_VALUE_SIZE];
	request_value(request, AGENT_SCHEDULER_DELETE_PROJECT_PROJECT_ITEM_NAME, id, sizeof(id), NULL);
	clear_items(DELETE_PROJECT_PROPERTY);
	int slot = scheduler_projects_find(PROJECTS, id);
	if (slot < 0) {
		refuse(device, DELETE_PROJECT_PROPERTY, "Project '%s' not found", id);
		return;
	}
	time_t now = time(NULL);
	char stored[SCHEDULER_FITS_TEXT_SIZE];
	snprintf(stored, sizeof(stored), "%s", PROJECTS->slots[slot].id);
	int tasks = project_tasks(device, slot);
	for (int i = 0; i < SEMESTERS->count; i++) {
		if (LEDGER->cells[slot][SEMESTERS->order[i]].set) {
			balance_before_delete(device, SEMESTERS->order[i], slot, now);
		}
	}
	delete_project_property(device, slot);
	scheduler_ledger_clear_project(LEDGER, slot);
	scheduler_projects_delete(PROJECTS, slot);
	DELETE_PROJECT_PROPERTY->state = INDIGO_OK_STATE;
	if (tasks > 0) {
		indigo_update_property(device, DELETE_PROJECT_PROPERTY, "Project '%s' deleted, its %d tasks are deferred", stored, tasks);
	} else {
		indigo_update_property(device, DELETE_PROJECT_PROPERTY, "Project '%s' deleted", stored);
	}
	schedule_save_now(device);
	accounting_changed(device);
}

// the parts of a message joined by "; ", cut at the size
static void append_part(char *message, size_t size, const char *part) {
	size_t length = strlen(message);
	if (length > 0 && length + 2 < size) {
		memcpy(message + length, "; ", 3);
		length += 2;
	}
	size_t count = strlen(part);
	if (length + count >= size) {
		count = size - length - 1;
	}
	memcpy(message + length, part, count);
	message[length + count] = 0;
}

// AGENT_SCHEDULER_PROJECT_<id>: TITLE and the hours of the semesters the request names, checked together before any is applied
static void edit_project(indigo_device *device, int slot, indigo_property *request) {
	scheduler_project *project = PROJECTS->slots + slot;
	indigo_property *property = ACC->project_properties[slot];
	char error[INDIGO_VALUE_SIZE] = "", title[INDIGO_VALUE_SIZE] = "", text[INDIGO_VALUE_SIZE], used[32];
	bool has_title = false;
	bool set[SCHEDULER_MAX_SEMESTERS] = { false }, named[SCHEDULER_MAX_SEMESTERS] = { false };
	long long hours[SCHEDULER_MAX_SEMESTERS] = { 0 };
	for (int i = 0; i < request->count && *error == 0; i++) {
		const char *item = request->items[i].name;
		scheduler_trimmed(indigo_get_text_item_value(request->items + i), text, sizeof(text));
		if (!strcasecmp(item, AGENT_SCHEDULER_PROJECT_TITLE_ITEM_NAME)) {
			has_title = true;
			snprintf(title, sizeof(title), "%s", text);
			if (!scheduler_project_title_valid(title)) {
				snprintf(error, sizeof(error), "Project '%s' rejected: TITLE has at most %d bytes, without '|' or control characters", project->id, SCHEDULER_TITLE_SIZE - 1);
			}
			continue;
		}
		int semester = scheduler_semesters_find(SEMESTERS, item);
		if (semester < 0) {
			snprintf(error, sizeof(error), "Project '%s' rejected: '%s' is not a semester", project->id, item);
			continue;
		}
		const scheduler_allocation *cell = &LEDGER->cells[slot][semester];
		named[semester] = true;
		set[semester] = *text != 0;
		if (set[semester] && !scheduler_hours_parse(text, 0, SCHEDULER_HOURS_LIMIT, hours + semester)) {
			snprintf(error, sizeof(error), "Project '%s' rejected: the hours '%.64s' of semester '%s' are not a number from 0 to %d", project->id, text, SEMESTERS->slots[semester].name, SCHEDULER_HOURS_LIMIT);
		} else if (!set[semester] && cell->set && (cell->runs != 0 || cell->adjusted != 0)) {
			scheduler_hours_text(scheduler_allocation_used(cell), false, used, sizeof(used));
			snprintf(error, sizeof(error), "Project '%s' rejected: it used %s in semester '%s', set 0 instead", project->id, used, SEMESTERS->slots[semester].name);
		} else if (!set[semester] && cell->set && run_bound_to(device, slot, semester)) {
			snprintf(error, sizeof(error), "Project '%s' rejected: the run of task '%s' is charged to semester '%s', set 0 instead", project->id, PRIVATE_DATA->tasks[PRIVATE_DATA->current].header.name, SEMESTERS->slots[semester].name);
		}
	}
	if (*error) {
		// the kept values
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		set_project_values(device, property, slot);
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		refuse(device, property, "%s", error);
		return;
	}
	char message[INDIGO_VALUE_SIZE] = "", reason[INDIGO_VALUE_SIZE], part[INDIGO_VALUE_SIZE];
	bool hours_changed = false;
	for (int i = 0; i < SEMESTERS->count; i++) {
		int semester = SEMESTERS->order[i];
		scheduler_allocation before = LEDGER->cells[slot][semester];
		if (!named[semester] || (before.set == set[semester] && (!set[semester] || before.hours == hours[semester]))) {
			continue;
		}
		scheduler_ledger_set_hours(LEDGER, slot, semester, set[semester], hours[semester], error, sizeof(error));
		const scheduler_allocation *after = &LEDGER->cells[slot][semester];
		scheduler_ledger_allocation_text(project->id, SEMESTERS->slots[semester].name, &before, after, NULL, reason, sizeof(reason));
		write_event(device, RECORD_KIND_ALLOCATION, project->id, false, 0, reason);
		// "project '<id>' semester '<sem>' hours ..." becomes "Project '<id>' hours in '<sem>' ..."
		char now_text[32], was[32];
		scheduler_hours_text(after->hours, false, now_text, sizeof(now_text));
		scheduler_hours_text(before.hours, false, was, sizeof(was));
		if (!after->set) {
			snprintf(part, sizeof(part), "Project '%s' hours in '%s' cleared (was %s)", project->id, SEMESTERS->slots[semester].name, was);
		} else if (!before.set) {
			snprintf(part, sizeof(part), "Project '%s' hours in '%s' %s (new)", project->id, SEMESTERS->slots[semester].name, now_text);
		} else {
			snprintf(part, sizeof(part), "Project '%s' hours in '%s' %s (was %s)", project->id, SEMESTERS->slots[semester].name, now_text, was);
		}
		append_part(message, sizeof(message), part);
		hours_changed = true;
	}
	bool title_changed = has_title && strcmp(title, project->title);
	if (title_changed) {
		scheduler_projects_set_title(PROJECTS, slot, title, error, sizeof(error));
		if (*project->title) {
			snprintf(part, sizeof(part), "Project '%s' title '%s'", project->id, project->title);
		} else {
			snprintf(part, sizeof(part), "Project '%s' title cleared", project->id);
		}
		append_part(message, sizeof(message), part);
	}
	if (title_changed) {
		// the label follows the title, so the property is defined again
		indigo_delete_property(device, property, NULL);
		define_project_property(device, slot);
		property = ACC->project_properties[slot];
	} else {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		set_project_values(device, property, slot);
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	}
	property->state = INDIGO_OK_STATE;
	indigo_update_property(device, property, *message ? "%s" : NULL, message);
	if (hours_changed || title_changed) {
		schedule_save(device);
		accounting_changed(device);
	}
}

// AGENT_SCHEDULER_ADJUST: a signed adjustment of USED of a project in a semester, with its note, written to the history
static void adjust(indigo_device *device, indigo_property *request) {
	char id[INDIGO_VALUE_SIZE], name[INDIGO_VALUE_SIZE], hours_text[INDIGO_VALUE_SIZE], note[INDIGO_VALUE_SIZE];
	request_value(request, AGENT_SCHEDULER_ADJUST_PROJECT_ITEM_NAME, id, sizeof(id), NULL);
	request_value(request, AGENT_SCHEDULER_ADJUST_SEMESTER_ITEM_NAME, name, sizeof(name), NULL);
	request_value(request, AGENT_SCHEDULER_ADJUST_HOURS_ITEM_NAME, hours_text, sizeof(hours_text), NULL);
	request_value(request, AGENT_SCHEDULER_ADJUST_NOTE_ITEM_NAME, note, sizeof(note), NULL);
	clear_items(ADJUST_PROPERTY);
	int project = scheduler_projects_find(PROJECTS, id);
	if (project < 0) {
		refuse(device, ADJUST_PROPERTY, "Adjustment rejected: project '%s' not found", id);
		return;
	}
	const char *stored = PROJECTS->slots[project].id;
	int semester = *name ? scheduler_semesters_find(SEMESTERS, name) : scheduler_semesters_at(SEMESTERS, time(NULL));
	if (semester < 0) {
		if (*name) {
			refuse(device, ADJUST_PROPERTY, "Adjustment rejected: semester '%s' not found", name);
		} else {
			refuse(device, ADJUST_PROPERTY, "Adjustment rejected: no current semester, give SEMESTER");
		}
		return;
	}
	const char *semester_name = SEMESTERS->slots[semester].name;
	scheduler_allocation *cell = &LEDGER->cells[project][semester];
	long long seconds;
	if (!cell->set) {
		refuse(device, ADJUST_PROPERTY, "Adjustment rejected: project '%s' has no hours in semester '%s'", stored, semester_name);
		return;
	}
	if (!scheduler_hours_parse(hours_text, -SCHEDULER_HOURS_LIMIT, SCHEDULER_HOURS_LIMIT, &seconds) || seconds == 0) {
		refuse(device, ADJUST_PROPERTY, "Adjustment rejected: HOURS '%s' is not a number from -%d to %d, other than 0", hours_text, SCHEDULER_HOURS_LIMIT, SCHEDULER_HOURS_LIMIT);
		return;
	}
	if (*note == 0) {
		refuse(device, ADJUST_PROPERTY, "Adjustment rejected: a NOTE is required");
		return;
	}
	char error[INDIGO_VALUE_SIZE];
	if (!scheduler_ledger_adjust(LEDGER, project, semester, seconds, error, sizeof(error))) {
		refuse(device, ADJUST_PROPERTY, "Adjustment rejected: it would make USED of project '%s' in '%s' negative", stored, semester_name);
		return;
	}
	char reason[INDIGO_VALUE_SIZE], signed_hours[32], used[32], total[32];
	scheduler_ledger_adjust_text(stored, semester_name, seconds, note, reason, sizeof(reason));
	write_event(device, RECORD_KIND_ADJUST, stored, true, seconds, reason);
	scheduler_hours_text(seconds, true, signed_hours, sizeof(signed_hours));
	scheduler_hours_text(scheduler_allocation_used(cell), false, used, sizeof(used));
	scheduler_hours_text(cell->hours, false, total, sizeof(total));
	ADJUST_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, ADJUST_PROPERTY, "Project '%s' semester '%s' adjusted by %s (%s), used %s of %s", stored, semester_name, signed_hours, note, used, total);
	schedule_save_now(device);
	accounting_changed(device);
}

bool accounting_request(indigo_device *device, indigo_property *target, indigo_property *request, bool config_reader) {
	if (target == ACCOUNTING_PROPERTY) {
		set_accounting(device, request, config_reader);
	} else if (target == ADD_SEMESTER_PROPERTY) {
		add_semester(device, request, config_reader);
	} else if (target == DELETE_SEMESTER_PROPERTY) {
		delete_semester(device, request);
	} else if (target == ADD_PROJECT_PROPERTY) {
		add_project(device, request, config_reader);
	} else if (target == DELETE_PROJECT_PROPERTY) {
		delete_project(device, request);
	} else if (target == ADJUST_PROPERTY) {
		adjust(device, request);
	} else {
		for (int i = 0; i < SCHEDULER_MAX_SEMESTERS; i++) {
			if (target != NULL && target == ACC->semester_properties[i]) {
				edit_semester(device, i, request);
				return true;
			}
		}
		for (int i = 0; i < SCHEDULER_MAX_PROJECTS; i++) {
			if (target != NULL && target == ACC->project_properties[i]) {
				edit_project(device, i, request);
				return true;
			}
		}
		return false;
	}
	return true;
}

// -------------------------------------------------------------------------------- Persistence

void accounting_save(indigo_device *device) {
	if (ACCOUNTING_ENABLED_ITEM->sw.value) {
		indigo_save_property(device, NULL, ACCOUNTING_PROPERTY);
	}
	// the semesters before the projects, whose allocations name them; nothing of a table that is empty
	char start[SCHEDULER_ISO_SIZE], end[SCHEDULER_ISO_SIZE], value[128];
	for (int i = 0; i < SEMESTERS->count; i++) {
		const scheduler_semester *semester = SEMESTERS->slots + SEMESTERS->order[i];
		scheduler_semester_time_text(semester->start, start, sizeof(start));
		scheduler_semester_time_text(semester->end, end, sizeof(end));
		indigo_property *property = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADD_SEMESTER_PROPERTY_NAME, ACCOUNTING_GROUP, "Add semester", INDIGO_OK_STATE, INDIGO_RW_PERM, semester->balanced ? 4 : 3);
		indigo_init_text_item(property->items + 0, AGENT_SCHEDULER_ADD_SEMESTER_NAME_ITEM_NAME, "Name", "%s", semester->name);
		indigo_init_text_item(property->items + 1, AGENT_SCHEDULER_ADD_SEMESTER_START_ITEM_NAME, "Start", "%s", start);
		indigo_init_text_item(property->items + 2, AGENT_SCHEDULER_ADD_SEMESTER_END_ITEM_NAME, "End", "%s", end);
		if (semester->balanced) {
			indigo_init_text_item(property->items + 3, AGENT_SCHEDULER_ADD_SEMESTER_BALANCED_ITEM_NAME, "Balanced", "yes");
		}
		indigo_save_property(device, NULL, property);
		indigo_release_property(property);
	}
	for (int i = 0; i < PROJECTS->count; i++) {
		int slot = PROJECTS->order[i];
		const scheduler_project *project = PROJECTS->slots + slot;
		indigo_property *property = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADD_PROJECT_PROPERTY_NAME, ACCOUNTING_GROUP, "Add project", INDIGO_OK_STATE, INDIGO_RW_PERM, 2 + SEMESTERS->count);
		int count = 0;
		indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_ADD_PROJECT_PROJECT_ITEM_NAME, "Project", "%s", project->id);
		if (*project->title) {
			indigo_init_text_item(property->items + count++, AGENT_SCHEDULER_ADD_PROJECT_TITLE_ITEM_NAME, "Title", "%s", project->title);
		}
		for (int k = 0; k < SEMESTERS->count; k++) {
			const scheduler_allocation *allocation = &LEDGER->cells[slot][SEMESTERS->order[k]];
			if (allocation->set) {
				scheduler_allocation_encode(allocation, value, sizeof(value));
				indigo_init_text_item(property->items + count++, SEMESTERS->slots[SEMESTERS->order[k]].name, "Hours", "%s", value);
			}
		}
		property->count = count;
		indigo_save_property(device, NULL, property);
		indigo_release_property(property);
	}
}

// -------------------------------------------------------------------------------- Pass

// the balances of every semester that ended, oldest first; a semester waits for a task run bound to it, whose charge belongs in its balance
static void balance_due(indigo_device *device, time_t now) {
	int due[SCHEDULER_MAX_SEMESTERS];
	int count = scheduler_semesters_due(SEMESTERS, now, due);
	for (int i = 0; i < count; i++) {
		scheduler_semester *semester = SEMESTERS->slots + due[i];
		if (run_bound_to(device, -1, due[i])) {
			continue;
		}
		int written = write_balances(device, due[i], -1, semester->end);
		semester->balanced = true;
		schedule_save_now(device);
		char iso[SCHEDULER_ISO_SIZE];
		scheduler_time_to_iso(semester->end, iso, sizeof(iso));
		indigo_send_message(device, NULL, "Semester '%s' ended at %s, the balances of %d projects were written", semester->name, iso, written);
		INDIGO_DRIVER_LOG(DRIVER_NAME, "Semester '%s' ended at %s, the balances of %d projects were written", semester->name, iso, written);
	}
}

void accounting_step(indigo_device *device, time_t now) {
	int current = scheduler_semesters_refresh(SEMESTERS, now);
	unsigned serial = current >= 0 ? SEMESTERS->slots[current].serial : 0;
	if (!ACC->current_judged || serial != ACC->current_serial) {
		if (ACC->current_judged && MODEL->enabled) {
			if (current >= 0) {
				char span[2 * SCHEDULER_ISO_SIZE + 8];
				scheduler_semester_span_text(SEMESTERS->slots + current, span, sizeof(span));
				snprintf(ACC->current_message, sizeof(ACC->current_message), "Semester '%s' is current, %s", SEMESTERS->slots[current].name, span);
			} else {
				snprintf(ACC->current_message, sizeof(ACC->current_message), "No semester is current");
			}
		}
		ACC->current_judged = true;
		ACC->current_serial = serial;
		accounting_changed(device);
	}
	// the pass follows the next boundary at once
	if (SEMESTERS->valid_until != 0) {
		check_at_start(device, now, SEMESTERS->valid_until);
	}
	if (MODEL->enabled && !restoring(device)) {
		balance_due(device, now);
	}
}

void accounting_touch(indigo_device *device) {
	ACC->projects_dirty = true;
}

// a publication of the accounting views, at the end of the pass inside one
static void publish_bits(indigo_device *device, unsigned bits) {
	PRIVATE_DATA->publication.mask |= bits;
	if (!PRIVATE_DATA->publication.deferred) {
		publish_pending(device);
	}
}

// sets a text item to a value that differs, true when it did
static bool set_item(indigo_item *item, const char *value) {
	if (!strcmp(indigo_get_text_item_value(item), value)) {
		return false;
	}
	indigo_set_text_item_value(item, value);
	return true;
}

// AGENT_SCHEDULER_CURRENT_SEMESTER: published when a value or the state changes, LEFT in hours and in the last day in minutes
static void build_current(indigo_device *device, time_t now) {
	int current = scheduler_semesters_at(SEMESTERS, now);
	int next = scheduler_semesters_next(SEMESTERS, now);
	char start[SCHEDULER_ISO_SIZE] = "", end[SCHEDULER_ISO_SIZE] = "", left[32];
	const scheduler_semester *semester = current >= 0 ? SEMESTERS->slots + current : NULL;
	if (semester != NULL) {
		scheduler_semester_time_text(semester->start, start, sizeof(start));
		scheduler_semester_time_text(semester->end, end, sizeof(end));
		scheduler_semester_left_text(semester, now, left, sizeof(left));
	} else {
		snprintf(left, sizeof(left), NO_CURRENT_SEMESTER);
	}
	indigo_property_state state = !MODEL->enabled ? INDIGO_IDLE_STATE : semester != NULL ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	bool changed = set_item(CURRENT_SEMESTER_NAME_ITEM, semester != NULL ? semester->name : "");
	changed = set_item(CURRENT_SEMESTER_START_ITEM, start) || changed;
	changed = set_item(CURRENT_SEMESTER_END_ITEM, end) || changed;
	changed = set_item(CURRENT_SEMESTER_LEFT_ITEM, left) || changed;
	changed = set_item(CURRENT_SEMESTER_NEXT_ITEM, next >= 0 ? SEMESTERS->slots[next].name : "") || changed;
	changed = changed || CURRENT_SEMESTER_PROPERTY->state != state;
	CURRENT_SEMESTER_PROPERTY->state = state;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (changed || *ACC->current_message) {
		publish_bits(device, PUBLISH_CURRENT_SEMESTER);
	}
}

// AGENT_SCHEDULER_PROJECTS, SCHEDULER.md "Views": a row per project in ID order for the current semester, with the time planned for it in the latest plan, the running run included unless it is charged to an earlier semester, and its tasks; built only when something it shows changed, defined again only when the set of projects changes, always Ok
static void build_projects(indigo_device *device, const scheduler_model *model, time_t now) {
	if (!ACC->projects_dirty) {
		return;
	}
	ACC->projects_dirty = false;
	long long planned[SCHEDULER_MAX_PROJECTS] = { 0 };
	int tasks[SCHEDULER_MAX_PROJECTS] = { 0 };
	for (int i = 0; i < PRIVATE_DATA->plan_run_count; i++) {
		const scheduler_plan_run *run = PRIVATE_DATA->plan_runs + i;
		if (run->task < 0 || (run->running && PRIVATE_DATA->plan_tasks[run->task].running_uncharged)) {
			continue;
		}
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->plan_slots[run->task];
		int account = task->used ? scheduler_projects_resolve(PROJECTS, task) : 0;
		if (account > 0) {
			planned[account - 1] += run->end - run->start;
		}
	}
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
		int account = scheduler_projects_resolve(PROJECTS, task);
		if (account > 0 && !scheduler_is_hook(model, task)) {
			tasks[account - 1]++;
		}
	}
	int current = scheduler_semesters_at(SEMESTERS, now);
	bool redefine = ACC->projects_listed != PROJECTS->generation;
	bool changed = redefine;
	char row[SCHEDULER_ROW_SIZE];
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	for (int i = 0; i < PROJECTS->count; i++) {
		int project = PROJECTS->order[i];
		indigo_item *item = PROJECTS_PROPERTY->items + 1 + i;
		scheduler_accounting_row(MODEL, project, current, planned[project], tasks[project], row, sizeof(row));
		if (redefine) {
			INDIGO_COPY_VALUE(item->label, PROJECTS->slots[project].id);
		}
		changed = set_item(item, row) || changed;
	}
	if (redefine) {
		for (int i = PROJECTS->count; i < PROJECTS_PROPERTY->count - 1; i++) {
			indigo_set_text_item_value(PROJECTS_PROPERTY->items + 1 + i, "");
		}
		PROJECTS_PROPERTY->count = 1 + PROJECTS->count;
		ACC->projects_listed = PROJECTS->generation;
	}
	PROJECTS_PROPERTY->state = INDIGO_OK_STATE;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (changed) {
		publish_bits(device, redefine ? PUBLISH_PROJECTS_DEFINE : PUBLISH_PROJECTS_UPDATE);
	}
}

void accounting_publish(indigo_device *device, const scheduler_model *model, time_t now) {
	build_current(device, now);
	build_projects(device, model, now);
}

void accounting_publish_pending(indigo_device *device, unsigned mask) {
	if (mask & PUBLISH_CURRENT_SEMESTER) {
		if (*ACC->current_message) {
			indigo_update_property(device, CURRENT_SEMESTER_PROPERTY, "%s", ACC->current_message);
			ACC->current_message[0] = 0;
		} else {
			indigo_update_property(device, CURRENT_SEMESTER_PROPERTY, NULL);
		}
	}
	if (mask & PUBLISH_PROJECTS_DEFINE) {
		indigo_delete_property(device, PROJECTS_PROPERTY, NULL);
		indigo_define_property(device, PROJECTS_PROPERTY, NULL);
	} else if (mask & PUBLISH_PROJECTS_UPDATE) {
		indigo_update_property(device, PROJECTS_PROPERTY, NULL);
	}
}

// -------------------------------------------------------------------------------- Runs

void accounting_run_started(indigo_device *device, scheduler_task *task, scheduler_record *run) {
	int account = scheduler_projects_resolve(PROJECTS, task);
	snprintf(run->project, sizeof(run->project), "%s", account > 0 ? PROJECTS->slots[account - 1].id : task->header.project);
	ACC->run_bound = false;
	// the semester the decision of this pass was made in, see accounting_step(); the clock may have passed its END since
	int current = scheduler_semesters_by_serial(SEMESTERS, ACC->current_serial);
	if (!MODEL->enabled || account == 0 || current < 0 || is_hook(device, task)) {
		return;
	}
	ACC->run_bound = true;
	snprintf(ACC->run_project, sizeof(ACC->run_project), "%s", PROJECTS->slots[account - 1].id);
	snprintf(ACC->run_semester, sizeof(ACC->run_semester), "%s", SEMESTERS->slots[current].name);
	ACC->run_serial = SEMESTERS->slots[current].serial;
}

void accounting_run_finished(indigo_device *device, scheduler_task *task, scheduler_record *run, bool success, long long measured) {
	bool bound = ACC->run_bound;
	ACC->run_bound = false;
	if (!success || !MODEL->enabled || !bound) {
		return;
	}
	if (measured < 0) {
		measured = 0;
	}
	char id[32];
	scheduler_record_id(run, id, sizeof(id));
	int project = scheduler_projects_find(PROJECTS, ACC->run_project);
	if (project < 0) {
		indigo_send_message(device, NULL, "Run %s of '%s' was not charged: project '%s' is not known", id, run->name, ACC->run_project);
		return;
	}
	int semester = scheduler_semesters_by_serial(SEMESTERS, ACC->run_serial);
	if (semester < 0) {
		indigo_send_message(device, NULL, "Run %s of '%s' was not charged: semester '%s' was deleted", id, run->name, ACC->run_semester);
		return;
	}
	const scheduler_allocation *cell = &LEDGER->cells[project][semester];
	bool active = scheduler_allocation_remaining(cell) > 0;
	if (!scheduler_ledger_charge(LEDGER, project, semester, measured)) {
		return;
	}
	run->charged = true;
	run->charge = measured;
	char hours[32];
	scheduler_hours_text(measured, false, hours, sizeof(hours));
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Run %s charged %s to project '%s' in semester '%s'", id, hours, PROJECTS->slots[project].id, SEMESTERS->slots[semester].name);
	long long remaining = scheduler_allocation_remaining(cell);
	if (active && remaining <= 0) {
		scheduler_hours_text(remaining, false, hours, sizeof(hours));
		indigo_send_message(device, NULL, "Project '%s' hours exhausted in semester '%s' (%s)", PROJECTS->slots[project].id, SEMESTERS->slots[semester].name, hours);
		PRIVATE_DATA->due.plan_changed = true;
	}
	ACC->projects_dirty = true;
	schedule_save_now(device);
}
