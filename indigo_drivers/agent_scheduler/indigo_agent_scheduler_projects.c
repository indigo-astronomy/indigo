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

/** INDIGO Scheduler agent projects
 \file indigo_agent_scheduler_projects.c
 */

#include <stdio.h>
#include <string.h>
#if defined(_WIN32) || defined(_MSC_VER)
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

#include <indigo/indigo_bus.h>
#include <indigo/indigo_names.h>

#include "indigo_agent_scheduler_projects.h"
#include "indigo_agent_scheduler_semesters.h"

void scheduler_projects_init(scheduler_projects *table) {
	memset(table, 0, sizeof(*table));
	table->generation = 1;
}

bool scheduler_project_id_valid(const char *id) {
	char key[SCHEDULER_FITS_TEXT_SIZE + 8];
	scheduler_trimmed(id, key, sizeof(key));
	return scheduler_id_text_valid(key, SCHEDULER_FITS_TEXT_SIZE - 1);
}

bool scheduler_project_title_valid(const char *title) {
	char value[INDIGO_VALUE_SIZE];
	scheduler_trimmed(title, value, sizeof(value));
	if (strlen(value) >= SCHEDULER_TITLE_SIZE) {
		return false;
	}
	for (const char *c = value; *c; c++) {
		if ((unsigned char)*c < 0x20 || *c == 0x7f || *c == '|') {
			return false;
		}
	}
	return true;
}

// the position in the order of the ID, or where it would be inserted with found false
static int position(const scheduler_projects *table, const char *key, bool *found) {
	int low = 0, high = table->count - 1;
	*found = false;
	while (low <= high) {
		int middle = (low + high) / 2;
		int compared = strcasecmp(table->slots[table->order[middle]].id, key);
		if (compared == 0) {
			*found = true;
			return middle;
		}
		if (compared < 0) {
			low = middle + 1;
		} else {
			high = middle - 1;
		}
	}
	return low;
}

int scheduler_projects_find(const scheduler_projects *table, const char *id) {
	char key[SCHEDULER_FITS_TEXT_SIZE + 8];
	scheduler_trimmed(id, key, sizeof(key));
	if (*key == 0) {
		return -1;
	}
	bool found;
	int index = position(table, key, &found);
	return found ? table->order[index] : -1;
}

int scheduler_projects_resolve(const scheduler_projects *table, scheduler_task *task) {
	if (task->account_generation == table->generation) {
		return task->account;
	}
	task->account = scheduler_projects_find(table, task->header.project) + 1;
	task->account_generation = table->generation;
	return task->account;
}

// the next generation, never 0
static void next_generation(scheduler_projects *table) {
	table->generation = table->generation + 1 == 0 ? 1 : table->generation + 1;
}

int scheduler_projects_add(scheduler_projects *table, const char *id, const char *title, char *error, size_t size) {
	char key[INDIGO_VALUE_SIZE], value[INDIGO_VALUE_SIZE];
	scheduler_trimmed(id, key, sizeof(key));
	scheduler_trimmed(title, value, sizeof(value));
	if (!scheduler_project_id_valid(key)) {
		snprintf(error, size, "Project '%s' rejected: a project ID is 1 to %d ASCII letters, digits, dots and dashes", key, SCHEDULER_FITS_TEXT_SIZE - 1);
		return -1;
	}
	bool found;
	int index = position(table, key, &found);
	if (found) {
		snprintf(error, size, "Project '%s' rejected: it exists", key);
		return -1;
	}
	if (!scheduler_project_title_valid(value)) {
		snprintf(error, size, "Project '%s' rejected: TITLE has at most %d bytes, without '|' or control characters", key, SCHEDULER_TITLE_SIZE - 1);
		return -1;
	}
	if (table->count >= SCHEDULER_MAX_PROJECTS) {
		snprintf(error, size, "Project rejected: at most %d projects", SCHEDULER_MAX_PROJECTS);
		return -1;
	}
	int slot = -1;
	for (int i = 0; i < SCHEDULER_MAX_PROJECTS && slot < 0; i++) {
		if (!table->slots[i].used) {
			slot = i;
		}
	}
	scheduler_project *project = table->slots + slot;
	memset(project, 0, sizeof(*project));
	project->used = true;
	snprintf(project->id, sizeof(project->id), "%.*s", (int)sizeof(project->id) - 1, key);
	snprintf(project->title, sizeof(project->title), "%.*s", (int)sizeof(project->title) - 1, value);
	memmove(table->order + index + 1, table->order + index, (table->count - index) * sizeof(int));
	table->order[index] = slot;
	table->count++;
	next_generation(table);
	return slot;
}

void scheduler_projects_delete(scheduler_projects *table, int slot) {
	for (int i = 0; i < table->count; i++) {
		if (table->order[i] == slot) {
			memmove(table->order + i, table->order + i + 1, (table->count - i - 1) * sizeof(int));
			table->count--;
			break;
		}
	}
	memset(table->slots + slot, 0, sizeof(scheduler_project));
	next_generation(table);
}

bool scheduler_projects_set_title(scheduler_projects *table, int slot, const char *title, char *error, size_t size) {
	scheduler_project *project = table->slots + slot;
	if (!scheduler_project_title_valid(title)) {
		snprintf(error, size, "Project '%s' rejected: TITLE has at most %d bytes, without '|' or control characters", project->id, SCHEDULER_TITLE_SIZE - 1);
		return false;
	}
	scheduler_trimmed(title, project->title, sizeof(project->title));
	return true;
}

void scheduler_project_property_name(const char *id, char *name, size_t size) {
	char key[SCHEDULER_FITS_TEXT_SIZE + 8];
	scheduler_trimmed(id, key, sizeof(key));
	for (char *c = key; *c; c++) {
		if (*c == '.') {
			*c = '_';
		}
	}
	snprintf(name, size, AGENT_SCHEDULER_PROJECT_PROPERTY_NAME, key);
}
