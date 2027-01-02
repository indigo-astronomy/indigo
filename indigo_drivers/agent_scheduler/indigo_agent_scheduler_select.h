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

/** INDIGO Scheduler agent selection: hook kinds, urgent and ordinary selection, the all-finished rule, the plan input and the task list rows, flags and list state
 \file indigo_agent_scheduler_select.h
 */

#ifndef agent_scheduler_select_h
#define agent_scheduler_select_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_sky.h"
#include "indigo_agent_scheduler_plan.h"
#include "indigo_agent_scheduler_task.h"
#include "indigo_agent_scheduler_accounting.h"

#ifdef __cplusplus
extern "C" {
#endif

// the task limit, also the most tasks a plan takes, so every task is planned
#define MAX_TASKS									SCHEDULER_PLAN_MAX_TASKS
// the columns of AGENT_SCHEDULER_TASKS, SCHEDULER_DATA_MODEL.md section 5.1; REASON is always the last one
#define SCHEDULER_TASKS_HEADER		"ID | NAME | STATE | FLAGS | PRIORITY | RUNS | RETRIES | DURATION | NEXT | LAST | TARGET_TYPE | REASON"
// the columns while the project time accounting is on: PROJECT before REASON
#define SCHEDULER_TASKS_ACCOUNTING_HEADER	"ID | NAME | STATE | FLAGS | PRIORITY | RUNS | RETRIES | DURATION | NEXT | LAST | TARGET_TYPE | PROJECT | REASON"

typedef enum {
	RUN_IDLE = 0,
	RUN_STARTING,
	RUN_RUNNING,
	RUN_STOPPING
} run_phase;

typedef enum {
	RUN_TASK = 0,
	RUN_STARTUP_HOOK,
	RUN_SHUTDOWN_HOOK,
	RUN_NIGHT_START_HOOK,
	RUN_NIGHT_END_HOOK,
	RUN_IDLE_HOOK,
	RUN_RESUME_HOOK,
	RUN_UNSAFE_HOOK,
	RUN_SAFE_HOOK
} run_kind;

#define RUN_KIND_COUNT						9

/** What the selection reads: the task records by slot, the slots of the tasks in ascending task ID order, the tasks of AGENT_SCHEDULER_HOOKS by kind as "#<id>" or a name (empty or NULL when not set, the RUN_TASK entry unused), the task defaults of AGENT_SCHEDULER_HOOKS.DEFAULTS the same way, the sky, the settings, the task being estimated, the run in progress, whether urgent tasks preempt it (preemption_allowed() of the agent) and whether AGENT_PAUSE_PROCESS.PAUSE_WAIT pauses the scheduler.
 */
typedef struct {
	scheduler_task *tasks;
	const int *slots;
	int slot_count;
	const char *hooks[RUN_KIND_COUNT];
	const char *defaults;
	const scheduler_sky_grid *sky;
	// the lookahead grid the whole series of a cadence is checked on beyond the sky grid, NULL for none
	const scheduler_lookahead_grid *lookahead;
	double setting_weight;
	double altitude_weight;
	double lookahead_weight;
	bool visibility;
	int estimate_slot;
	run_phase phase;
	run_kind kind;
	int current;
	time_t run_start;
	bool run_to_end;
	// the serial of the semester the run in progress is charged to, 0 when it is charged to none
	unsigned run_serial;
	bool paused;
	// the measured sky conditions, NULL for none, and CONDITIONS_HOLD in seconds
	const scheduler_conditions *conditions;
	double conditions_hold;
	// the project time accounting, NULL while it is off, and the time of the model, which the accounting checks of the functions without a time parameter use
	const scheduler_accounting *accounting;
	time_t now;
} scheduler_model;

/** The outcome of a selection; the agent sets the reason that each one names.
 */
typedef enum {
	// slot starts now, the reason is cleared
	SELECTION_TASK = 0,
	// VISIBILITY: the plan decides whether slot, another candidate or nothing starts now
	SELECTION_PLANNED,
	// "no tasks"
	SELECTION_NO_TASKS,
	// "estimating the task duration"
	SELECTION_ESTIMATING,
	// the tasks wait for their constraints: the agent plans when the plan is dirty, then names the plan's next run
	SELECTION_WAITING,
	// "no task is ready"
	SELECTION_NOT_READY,
	// slot is -1 and the tasks that could start now would be interrupted by an urgent task: held is the best of them, its waiting reason names the urgent task
	SELECTION_HELD
} scheduler_selection_reason;

/** A selection: the slot selected, -1 if none; the best task held back for an urgent task, -1 if none; the forecast start of the first urgent task, 0 if none or when an urgent task is selected; the reason; whether a task waits for its estimate; the eligible tasks without urgency by slot, which may start when the VISIBILITY plan names them.
 */
typedef struct {
	int slot;
	int held;
	time_t urgent_start;
	scheduler_selection_reason reason;
	bool estimating;
	bool candidates[MAX_TASKS];
} scheduler_selection;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The hook a task serves, RUN_TASK for an ordinary task; the first kind in the order of run_kind whose reference is the task ID or matches the task name, ignoring case.
 */
extern run_kind scheduler_hook_kind(const scheduler_model *model, scheduler_task *task);

/** The hooks of the unsafe hold, the night end and the stop put the equipment away: AGENT_PAUSE_PROCESS.PAUSE_WAIT neither holds their start nor is forwarded to their sequence.
 */
extern bool scheduler_pause_exempt(run_kind kind);

/** The task named in AGENT_SCHEDULER_HOOKS.DEFAULTS, the task defaults.
 */
extern bool scheduler_is_defaults(const scheduler_model *model, scheduler_task *task);

/** A task named in AGENT_SCHEDULER_HOOKS, also as the task defaults, or of the hook priority class, neither is ever selected as an ordinary task.
 */
extern bool scheduler_is_hook(const scheduler_model *model, scheduler_task *task);

/** A task waits for its estimate, which also finds script errors before the first run.
 */
extern bool scheduler_estimate_pending(const scheduler_model *model, int slot);

/** The eligible urgent task submitted first, -1 if none; tasks are visited in task ID order, so every tie goes to the lower task ID.
 */
extern int scheduler_select_urgent(const scheduler_model *model, time_t now);

/** Why a run waits: "would be interrupted by <name> at <HH:MM> UTC" for the urgent task name with its forecast start.
 */
extern void scheduler_interrupted_reason(const char *name, time_t start, char *reason, size_t size);

/** Selects the task to run now: every selectable task that is not waiting for its estimate becomes WAITING with the reason or QUEUED; the first run of a cadence waits until its whole series fits (indigo_scheduler_series_fits()); a task that is not urgent and whose run would be interrupted by the first forecast start of an urgent task (indigo_scheduler_run_interrupted()) waits, and so does one whose run would still be in progress at the time a pending cadence window of a task that outranks it keeps free (indigo_scheduler_cadence_reservation(), indigo_scheduler_cadence_outranks()); the urgent task submitted first wins, otherwise the best score with ties to the lower task ID, nothing while an estimate is pending. Plans nothing and publishes nothing.
 */
extern void scheduler_select_task(const scheduler_model *model, time_t now, scheduler_selection *selection);

/** Every selectable task that is not waiting for its estimate becomes WAITING with the reason or QUEUED at now, as at a selection; selects nothing, so the task list is not stale while a task runs or the scheduler is stopped.
 */
extern void scheduler_refresh_waiting(const scheduler_model *model, time_t now);

/** Evaluates the measured sky conditions of every task that is neither a hook nor finished at now, see scheduler_conditions_track_update(); a task without a measured constraint passes them. Returns 1 when a verdict has changed since the last plan and has lasted CONDITIONS_HOLD, so the plan follows it, -1 when only a verdict changed between failing and passing, 0 otherwise.
 */
extern int scheduler_track_conditions(const scheduler_model *model, time_t now);

/** Whether the project time accounting keeps a task that is not a hook from starting a run at now, see scheduler_accounting_check(); with the reason when reason is not NULL. Never while the accounting is off.
 */
extern scheduler_account_block scheduler_task_deferred(const scheduler_model *model, scheduler_task *task, time_t now, char *reason, size_t size);

/** Every task that is not a hook is finished, disabled, has a script error, is unreachable or is deferred by the accounting at model->now and does not only wait for the next semester, see scheduler_accounting_waits(); an empty list or a list of hooks keeps the scheduler running, ready for urgent tasks.
 */
extern bool scheduler_all_tasks_finished(const scheduler_model *model);

/** A task that is not a hook, not finished, enabled, without a script error and reachable is deferred by the accounting at model->now.
 */
extern bool scheduler_any_deferred(const scheduler_model *model);

/** The input of the plan: the tasks in task ID order that are neither hooks nor finished, with the slots they come from; no run is available before hold_end, and none before its measured sky conditions can have passed for CONDITIONS_HOLD, which are assumed to persist. Returns the count.
 */
extern int scheduler_plan_input(const scheduler_model *model, time_t now, time_t hold_end, scheduler_plan_task *plan_tasks, int *plan_slots);

/** The PRIORITY column of the task list and the plan: the hook served, "hook defaults" for the task defaults, "hook", "urgent" or the class and level written into text.
 */
extern const char *scheduler_task_priority_text(const scheduler_model *model, scheduler_task *task, char *text, size_t size);

/** The FLAGS column of the task list: the conditions that are not states, "disabled", "script error", "unreachable", "hook", "unplanned", the block of the accounting ("no project", "unknown project", "no semester", "no hours", "hours exhausted", for a task that is otherwise selectable, never with "unplanned") and "no defaults" (a task with @defaults no), separated by commas, "-" for none.
 */
extern void scheduler_task_flags(const scheduler_model *model, scheduler_task *task, char *text, size_t size);

/** The STATE column of the task list: for a task the state machine has QUEUED or WAITING the first that applies of "DISABLED", "ERROR" (script error), "UNREACHABLE", "HOOK", "DEFERRED" (the accounting keeps it from starting), "PLANNED" (planned tells it has a next run in the plan), "UNPLANNED" (no run in the latest plan) and "QUEUED" (no plan has taken it yet); the name of every other state.
 */
extern const char *scheduler_task_status(const scheduler_model *model, scheduler_task *task, bool planned);

/** The row of the task in AGENT_SCHEDULER_TASKS, SCHEDULER_TASKS_HEADER, without a line feed; STATE is scheduler_task_status(), planned when next is set; next is the NEXT column (the planned start in ISO 8601 UTC) and last the LAST column (the ID and the state of the latest finished run), NULL or empty for "-". TARGET_TYPE is the type of the target of the task, "-" for a hook. While the accounting is on, SCHEDULER_TASKS_ACCOUNTING_HEADER: PROJECT is the @project text with each '|' shown as '/', "-" for none and for a hook, and REASON the reason of a deferred task. The REASON of a running task is "paused" while the scheduler is paused.
 */
extern void scheduler_task_row(const scheduler_model *model, scheduler_task *task, const char *next, const char *last, char *row, size_t size);

/** The state of AGENT_SCHEDULER_TASKS: Alert while a task is FAILED, EXPIRED, has a script error or is unreachable, Busy while a task or a hook runs, Ok otherwise.
 */
extern indigo_property_state scheduler_tasks_state(const scheduler_model *model);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_select_h */
