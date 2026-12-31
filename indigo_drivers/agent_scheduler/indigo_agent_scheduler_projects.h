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

/** INDIGO Scheduler agent projects: the project table with its ID and title rules and its index sorted by ID, see SCHEDULER.md "Projects and allocations"
 \file indigo_agent_scheduler_projects.h
 */

#ifndef agent_scheduler_projects_h
#define agent_scheduler_projects_h

#include <stdbool.h>
#include <stddef.h>

#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_task.h"

#ifdef __cplusplus
extern "C" {
#endif

// the most projects, also the most accounts of a plan (SCHEDULER_PLAN_MAX_ACCOUNTS)
#define SCHEDULER_MAX_PROJECTS					256
// a title, at most 127 bytes with its terminating NUL
#define SCHEDULER_TITLE_SIZE						128

/** A project: its ID as it was added, trimmed, and its title, empty for none.
 */
typedef struct {
	bool used;
	char id[SCHEDULER_FITS_TEXT_SIZE];
	char title[SCHEDULER_TITLE_SIZE];
} scheduler_project;

/** The projects: the slots, the used slots sorted by ID without regard to ASCII case, and a generation that changes with every add and delete and is never 0, the key of the project cache of the tasks.
 */
typedef struct {
	scheduler_project slots[SCHEDULER_MAX_PROJECTS];
	int order[SCHEDULER_MAX_PROJECTS];
	int count;
	unsigned generation;
} scheduler_projects;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** No project, generation 1.
 */
extern void scheduler_projects_init(scheduler_projects *table);

/** Whether the ID, trimmed, is a project ID: 1 to 56 ASCII letters, digits, dots and dashes.
 */
extern bool scheduler_project_id_valid(const char *id);

/** Whether the title, trimmed, is at most 127 bytes without '|' or control characters; empty is no title.
 */
extern bool scheduler_project_title_valid(const char *title);

/** The slot of the project of the ID, trimmed and compared without regard to ASCII case, by a binary search; -1 when none.
 */
extern int scheduler_projects_find(const scheduler_projects *table, const char *id);

/** The slot + 1 of the project of the task's @project, 0 for none or an unknown project; cached in the task while the generation stays.
 */
extern int scheduler_projects_resolve(const scheduler_projects *table, scheduler_task *task);

/** Add a project of a new valid ID with a valid title (NULL or empty for none). Returns the slot, or -1 with the message in error and the table unchanged.
 */
extern int scheduler_projects_add(scheduler_projects *table, const char *id, const char *title, char *error, size_t size);

/** Delete the project of the slot.
 */
extern void scheduler_projects_delete(scheduler_projects *table, int slot);

/** Set the title of the project of the slot, trimmed, empty for none; false with the message in error and the title unchanged.
 */
extern bool scheduler_projects_set_title(scheduler_projects *table, int slot, const char *title, char *error, size_t size);

/** The name of the property of a project: AGENT_SCHEDULER_PROJECT_ followed by the ID with each '.' written as '_'.
 */
extern void scheduler_project_property_name(const char *id, char *name, size_t size);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_projects_h */
