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

/** INDIGO Scheduler agent task record, its predicates and its saved status
 \file indigo_agent_scheduler_task.h
 */

#ifndef agent_scheduler_task_h
#define agent_scheduler_task_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_sky.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_DURATION							86400

typedef enum {
	TASK_QUEUED = 0,
	TASK_WAITING,
	TASK_RUNNING,
	TASK_RETRY,
	TASK_REPEAT,
	TASK_DONE,
	TASK_FAILED,
	TASK_EXPIRED
} task_state;

typedef struct {
	bool used;
	bool stored;
	char *text;
	scheduler_header header;
	char *pending_text;
	scheduler_header pending_header;
	task_state state;
	int runs;
	int retries_used;
	bool disabled;
	time_t delay_until;
	unsigned long urgent_order;
	int measured;
	bool estimate_needed;
	bool estimated;
	int estimate;
	bool script_error;
	// why the target can never stand within the altitude limits, empty when it can
	char unreachable[INDIGO_VALUE_SIZE];
	// set by the latest plan for a task that could run but has no run in it, with the reason
	bool unplanned;
	char unplanned_reason[INDIGO_VALUE_SIZE];
	// why the task was WAITING at the last selection, shown in the task list only while it is WAITING
	char waiting_reason[128];
	scheduler_target_grid target;
	scheduler_task_points points;
	indigo_property *property;
} scheduler_task;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The names of the task states, the STATE column of the task list and the state of the saved status.
 */
extern const char *task_state_names[];

extern bool is_urgent(scheduler_task *task);
extern bool is_selectable_state(task_state state);
extern bool is_terminal_state(task_state state);
extern bool is_enabled(scheduler_task *task);
extern bool is_unreachable(scheduler_task *task);
extern bool is_unplanned(scheduler_task *task);

/** Effective duration in seconds, clamped to 60 .. MAX_DURATION; source is set to "set", "measured", "estimated" or "default" when not NULL.
 */
extern int task_duration(scheduler_task *task, const char **source);

/** The saved runtime status of a task, the STATUS item of a saved AGENT_SCHEDULER_ADD_TASK: RUNNING is saved as RETRY and WAITING as QUEUED.
 */
extern void status_string(scheduler_task *task, char *status, size_t size);

/** Apply a saved status to a task restored from the configuration; unknown keys and values are ignored, RUNNING becomes RETRY, WAITING becomes QUEUED and the delay is cleared.
 */
extern void apply_status(scheduler_task *task, const char *status);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_task_h */
