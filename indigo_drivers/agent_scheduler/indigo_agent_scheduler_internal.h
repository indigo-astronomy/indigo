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

/** INDIGO Scheduler agent, the private data and the functions shared by its bus-side files
 \file indigo_agent_scheduler_internal.h
 */

#ifndef indigo_agent_scheduler_internal_h
#define indigo_agent_scheduler_internal_h

#define DRIVER_NAME	"indigo_agent_scheduler"

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include <time.h>
#include <ctype.h>
#include <limits.h>

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_uni_io.h>

#include "indigo_agent_scheduler.h"
#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_sky.h"
#include "indigo_agent_scheduler_plan.h"
#include "indigo_agent_scheduler_night.h"
#include "indigo_agent_scheduler_task.h"
#include "indigo_agent_scheduler_records.h"
#include "indigo_agent_scheduler_accounting.h"
#include "indigo_agent_scheduler_history.h"
#include "indigo_agent_scheduler_script.h"
#include "indigo_agent_scheduler_observe.h"
#include "indigo_agent_scheduler_safety.h"
#include "indigo_agent_scheduler_conditions.h"
#include "indigo_agent_scheduler_select.h"
#include "indigo_agent_scheduler_phase.h"

#define TASKS_GROUP								"Tasks"
#define AGENTS_GROUP							"Agents"
#define HISTORY_GROUP							"History"
#define ACCOUNTING_GROUP					"Accounting"
#define SETTINGS_GROUP						"Settings"
#define ESTIMATE_TIMEOUT					10
// the most runs of a plan; a task that could still run after the plan was cut off by this limit, see indigo_scheduler_plan_cut(), is unplanned with PLAN_FULL_REASON
#define MAX_PLAN_RUNS							256
#define PLAN_FULL_REASON					"the plan holds at most 256 runs"
#define LIBRARY_RETRY_INTERVAL		30
#define SAVE_DELAY								2
#define SKY_REFRESH_INTERVAL			3600
#define TICK_INTERVAL							0.5
// the passes wait at most this many seconds for the end of a configuration restore, longer than the restore of indigo_driver.c takes before it gives up
#define RESTORE_LIMIT							180
// while a configuration restore runs, its end is looked for this often
#define RESTORE_CHECK_INTERVAL		0.02
#define NIGHT_NOTICE_HORIZON			86400
// a run or hook that ends this many seconds or more before or after its planned end changes the plan
#define RUN_END_TOLERANCE					10
// the take or release of the sequencer is sent again after this many seconds while it has no effect
#define OWNER_RETRY_INTERVAL			5

#define PRIVATE_DATA							((scheduler_private_data *)device->private_data)

#define ADD_TASK_PROPERTY					(PRIVATE_DATA->add_task_property)
#define ADD_TASK_TASK_ITEM				(ADD_TASK_PROPERTY->items + 0)
#define ADD_TASK_STATUS_ITEM			(ADD_TASK_PROPERTY->items + 1)
#define DELETE_TASK_PROPERTY			(PRIVATE_DATA->delete_task_property)
#define DELETE_TASK_NAME_ITEM			(DELETE_TASK_PROPERTY->items + 0)
#define URGENT_TASK_PROPERTY			(PRIVATE_DATA->urgent_task_property)
#define URGENT_TASK_TASK_ITEM			(URGENT_TASK_PROPERTY->items + 0)
#define TASKS_PROPERTY						(PRIVATE_DATA->tasks_property)
#define TASKS_HEADER_ITEM					(TASKS_PROPERTY->items + 0)
#define RESET_TASK_PROPERTY				(PRIVATE_DATA->reset_task_property)
#define RESET_TASK_NAME_ITEM			(RESET_TASK_PROPERTY->items + 0)
#define TASK_COMMAND_PROPERTY			(PRIVATE_DATA->task_command_property)
#define TASK_COMMAND_RESET_ALL_ITEM	(TASK_COMMAND_PROPERTY->items + 0)
#define TASK_COMMAND_DELETE_ALL_ITEM	(TASK_COMMAND_PROPERTY->items + 1)
#define START_PROCESS_PROPERTY		(PRIVATE_DATA->start_process_property)
#define START_PROCESS_START_ITEM	(START_PROCESS_PROPERTY->items + 0)
#define ABORT_PROCESS_PROPERTY		(PRIVATE_DATA->abort_process_property)
#define ABORT_PROCESS_ABORT_ITEM	(ABORT_PROCESS_PROPERTY->items + 0)
#define ABORT_PROCESS_GRACEFUL_STOP_ITEM	(ABORT_PROCESS_PROPERTY->items + 1)
#define ABORT_PROCESS_ABORT_TASK_ITEM	(ABORT_PROCESS_PROPERTY->items + 2)
#define PAUSE_PROCESS_PROPERTY		(PRIVATE_DATA->pause_process_property)
#define PAUSE_PROCESS_WAIT_ITEM		(PAUSE_PROCESS_PROPERTY->items + 0)
#define STATE_PROPERTY						(PRIVATE_DATA->state_property)
#define STATE_DONE_ITEM						(STATE_PROPERTY->items + 0)
#define STATE_FAILED_ITEM					(STATE_PROPERTY->items + 1)
#define STATE_URGENT_DONE_ITEM		(STATE_PROPERTY->items + 2)
#define STATE_URGENT_FAILED_ITEM	(STATE_PROPERTY->items + 3)
#define STATE_TOTAL_ITEM					(STATE_PROPERTY->items + 4)
#define CURRENT_PROPERTY					(PRIVATE_DATA->current_property)
#define CURRENT_CURRENT_ITEM			(CURRENT_PROPERTY->items + 0)
#define CURRENT_REASON_ITEM				(CURRENT_PROPERTY->items + 1)
#define CURRENT_STATE_ITEM				(CURRENT_PROPERTY->items + 2)
#define TASK_PROGRESS_PROPERTY		(PRIVATE_DATA->task_progress_property)
#define TASK_PROGRESS_PROGRESS_ITEM	(TASK_PROGRESS_PROPERTY->items + 0)
#define SETTINGS_PROPERTY					(PRIVATE_DATA->settings_property)
#define SETTINGS_IDLE_CHECK_ITEM	(SETTINGS_PROPERTY->items + 0)
#define SETTINGS_STOP_TIMEOUT_ITEM	(SETTINGS_PROPERTY->items + 1)
#define SETTINGS_START_TIMEOUT_ITEM	(SETTINGS_PROPERTY->items + 2)
#define SETTINGS_SETTING_WEIGHT_ITEM	(SETTINGS_PROPERTY->items + 3)
#define SETTINGS_ALTITUDE_WEIGHT_ITEM	(SETTINGS_PROPERTY->items + 4)
#define SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM	(SETTINGS_PROPERTY->items + 5)
#define SETTINGS_IDLE_HOOK_DELAY_ITEM	(SETTINGS_PROPERTY->items + 6)
#define SETTINGS_NIGHT_START_OFFSET_ITEM	(SETTINGS_PROPERTY->items + 7)
#define SETTINGS_NIGHT_END_OFFSET_ITEM	(SETTINGS_PROPERTY->items + 8)
#define SETTINGS_SAFE_DELAY_ITEM	(SETTINGS_PROPERTY->items + 9)
#define SETTINGS_MIN_ALTITUDE_ITEM	(SETTINGS_PROPERTY->items + 10)
#define SETTINGS_MAX_ALTITUDE_ITEM	(SETTINGS_PROPERTY->items + 11)
#define SETTINGS_LOOKAHEAD_WEIGHT_ITEM	(SETTINGS_PROPERTY->items + 12)
#define SETTINGS_LOOKAHEAD_NIGHTS_ITEM	(SETTINGS_PROPERTY->items + 13)
#define SETTINGS_CONDITIONS_HOLD_ITEM	(SETTINGS_PROPERTY->items + 14)
#define SETTINGS_CONDITIONS_STALE_ITEM	(SETTINGS_PROPERTY->items + 15)
#define OPERATION_DURATIONS_PROPERTY	(PRIVATE_DATA->operation_durations_property)
#define OPERATION_DURATIONS_FRAME_OVERHEAD_ITEM	(OPERATION_DURATIONS_PROPERTY->items + ESTIMATE_SLOW_COUNT)
#define OPERATION_DURATIONS_OPERATION_OVERHEAD_ITEM	(OPERATION_DURATIONS_PROPERTY->items + ESTIMATE_SLOW_COUNT + 1)
#define DATA_PROPERTY							(PRIVATE_DATA->data_property)
#define DATA_OBJECT_ITEM					(DATA_PROPERTY->items + 0)
#define DATA_FITS_ITEM						(DATA_PROPERTY->items + 1)
#define DATA_FOLDER_ITEM					(DATA_PROPERTY->items + 2)
#define DATA_PROJECT_ITEM					(DATA_PROPERTY->items + 3)
#define DATA_DIR_PROPERTY					(PRIVATE_DATA->data_dir_property)
#define DATA_DIR_BASE_ITEM				(DATA_DIR_PROPERTY->items + 0)
#define HOOKS_PROPERTY						(PRIVATE_DATA->hooks_property)
#define HOOKS_STARTUP_ITEM				(HOOKS_PROPERTY->items + 0)
#define HOOKS_SHUTDOWN_ITEM				(HOOKS_PROPERTY->items + 1)
#define HOOKS_NIGHT_START_ITEM		(HOOKS_PROPERTY->items + 2)
#define HOOKS_NIGHT_END_ITEM			(HOOKS_PROPERTY->items + 3)
#define HOOKS_IDLE_ITEM						(HOOKS_PROPERTY->items + 4)
#define HOOKS_RESUME_ITEM					(HOOKS_PROPERTY->items + 5)
#define HOOKS_UNSAFE_ITEM					(HOOKS_PROPERTY->items + 6)
#define HOOKS_SAFE_ITEM						(HOOKS_PROPERTY->items + 7)
// not a hook: the task whose steps go in front of every scheduled task, SCHEDULER.md "Task defaults"; the items before it are the hooks in the order of their run kinds
#define HOOKS_DEFAULTS_ITEM				(HOOKS_PROPERTY->items + 8)
#define HOOKS_HOOK_COUNT					8
#define NIGHT_PROPERTY						(PRIVATE_DATA->night_property)
#define NIGHT_CIVIL_ITEM					(NIGHT_PROPERTY->items + 0)
#define NIGHT_NAUTICAL_ITEM				(NIGHT_PROPERTY->items + 1)
#define NIGHT_ASTRONOMICAL_ITEM		(NIGHT_PROPERTY->items + 2)
#define STRATEGY_PROPERTY					(PRIVATE_DATA->strategy_property)
#define STRATEGY_COMPACT_ITEM			(STRATEGY_PROPERTY->items + 0)
#define STRATEGY_VISIBILITY_ITEM	(STRATEGY_PROPERTY->items + 1)
#define SAFETY_MISSING_PROPERTY		(PRIVATE_DATA->safety_missing_property)
#define SAFETY_MISSING_SAFE_ITEM	(SAFETY_MISSING_PROPERTY->items + 0)
#define SAFETY_MISSING_UNSAFE_ITEM	(SAFETY_MISSING_PROPERTY->items + 1)
#define HISTORY_PROPERTY					(PRIVATE_DATA->history_property)
#define HISTORY_HEADER_ITEM				(HISTORY_PROPERTY->items + 0)
#define HISTORY_ENTRIES_ITEM			(HISTORY_PROPERTY->items + 1)
#define HISTORY_LENGTH_PROPERTY		(PRIVATE_DATA->history_length_property)
#define HISTORY_LENGTH_ITEM				(HISTORY_LENGTH_PROPERTY->items + 0)
#define TIMELINE_HISTORY_WINDOW_PROPERTY	(PRIVATE_DATA->timeline_history_window_property)
#define TIMELINE_HISTORY_WINDOW_HOURS_ITEM	(TIMELINE_HISTORY_WINDOW_PROPERTY->items + 0)
#define CLEAR_HISTORY_PROPERTY		(PRIVATE_DATA->clear_history_property)
#define CLEAR_HISTORY_ITEM				(CLEAR_HISTORY_PROPERTY->items + 0)
#define PLAN_PROPERTY							(PRIVATE_DATA->plan_property)
#define PLAN_HEADER_ITEM					(PLAN_PROPERTY->items + 0)
#define PLAN_NIGHT_ITEM						(PLAN_PROPERTY->items + 1)
#define PLAN_ENTRIES_ITEM					(PLAN_PROPERTY->items + 2)
#define TIMELINE_PROPERTY					(PRIVATE_DATA->timeline_property)
#define TIMELINE_HEADER_ITEM			(TIMELINE_PROPERTY->items + 0)
#define TIMELINE_ENTRIES_ITEM			(TIMELINE_PROPERTY->items + 1)
#define RESTORE_STATE_PROPERTY		(PRIVATE_DATA->restore_state_property)
#define RESTORE_STATE_NEXT_TASK_ID_ITEM	(RESTORE_STATE_PROPERTY->items + 0)
#define RESTORE_STATE_NEXT_EVENT_ID_ITEM	(RESTORE_STATE_PROPERTY->items + 1)
#define RESTORE_STATE_URGENT_DONE_ITEM	(RESTORE_STATE_PROPERTY->items + 2)
#define RESTORE_STATE_URGENT_FAILED_ITEM	(RESTORE_STATE_PROPERTY->items + 3)
#define RESTORE_STATE_SAFETY_ITEM	(RESTORE_STATE_PROPERTY->items + 4)
#define RESTORE_STATE_SEMESTER_CLOSED_ITEM	(RESTORE_STATE_PROPERTY->items + 5)
#define AGENTS_PROPERTY						(PRIVATE_DATA->agents_property)
#define AGENT_LIST_PROPERTY(role)	(PRIVATE_DATA->agent_list_properties[role])
#define ACCOUNTING_PROPERTY				(PRIVATE_DATA->accounting_property)
#define ACCOUNTING_ENABLED_ITEM		(ACCOUNTING_PROPERTY->items + 0)
#define ACCOUNTING_DISABLED_ITEM	(ACCOUNTING_PROPERTY->items + 1)
#define SEMESTER_PROPERTY					(PRIVATE_DATA->semester_property)
#define SEMESTER_NAME_ITEM				(SEMESTER_PROPERTY->items + 0)
#define SEMESTER_START_ITEM				(SEMESTER_PROPERTY->items + 1)
#define SEMESTER_END_ITEM					(SEMESTER_PROPERTY->items + 2)
#define SEMESTER_NEXT_NAME_ITEM		(SEMESTER_PROPERTY->items + 3)
#define SEMESTER_NEXT_START_ITEM	(SEMESTER_PROPERTY->items + 4)
#define SEMESTER_NEXT_END_ITEM		(SEMESTER_PROPERTY->items + 5)
#define SEMESTER_COMMAND_PROPERTY	(PRIVATE_DATA->semester_command_property)
#define SEMESTER_COMMAND_RESET_ITEM	(SEMESTER_COMMAND_PROPERTY->items + 0)
#define SEMESTER_COMMAND_END_ITEM	(SEMESTER_COMMAND_PROPERTY->items + 1)
#define PROJECT_PROPERTY					(PRIVATE_DATA->project_property)
#define PROJECT_PROJECT_ITEM			(PROJECT_PROPERTY->items + 0)
#define PROJECT_QUOTA_ITEM				(PROJECT_PROPERTY->items + 1)
#define PROJECT_ADJUST_ITEM				(PROJECT_PROPERTY->items + 2)
#define PROJECT_NOTE_ITEM					(PROJECT_PROPERTY->items + 3)
#define PROJECT_USED_ITEM					(PROJECT_PROPERTY->items + 4)
#define PROJECT_NEXT_QUOTA_ITEM		(PROJECT_PROPERTY->items + 5)
#define PROJECT_TITLE_ITEM				(PROJECT_PROPERTY->items + 6)
#define PROJECT_CONTINUES_ITEM		(PROJECT_PROPERTY->items + 7)
#define DELETE_PROJECT_PROPERTY		(PRIVATE_DATA->delete_project_property)
#define DELETE_PROJECT_PROJECT_ITEM	(DELETE_PROJECT_PROPERTY->items + 0)
#define PROJECTS_PROPERTY					(PRIVATE_DATA->projects_property)
#define PROJECTS_HEADER_ITEM			(PROJECTS_PROPERTY->items + 0)

// the configuration restore as the passes see it, SCHEDULER.md "Persistence": none, CONFIG.LOAD received and not yet passed to indigo_device_change_property(), or the replay of the saved changes, which lasts while CONFIG is Busy
typedef enum {
	RESTORE_NONE = 0,
	RESTORE_STARTING,
	RESTORE_REPLAYING
} restore_phase;

// the outcome of the last validation of the task defaults, SCHEDULER.md "Task defaults"
typedef enum {
	DEFAULTS_NONE = 0,
	DEFAULTS_VALID,
	DEFAULTS_INVALID,
	DEFAULTS_UNSUPPORTED
} defaults_check;

typedef enum {
	NIGHT_NOTICE_NONE = 0,
	NIGHT_NOTICE_OK,
	NIGHT_NOTICE_NO_NIGHT,
	NIGHT_NOTICE_ENDLESS
} night_notice;

// what the passes have to do: a decision now or at the next check, the plan now or at its regular check and the save of the configuration
typedef struct {
	// a decision is due at the next pass, otherwise at next_check
	bool dirty;
	double next_check;
	// the last decision started nothing because an urgent task would interrupt every task that could start
	bool held;
	// the plan is computed at the next pass, otherwise at plan_due
	bool plan_dirty;
	double plan_due;
	// an input of the plan changed since the last plan, not only the time or the progress of the runs: the last VISIBILITY plan seeds the next one but is not kept as it is
	bool plan_changed;
	// the configuration is saved at save_due, 0 when nothing is to be saved; save_now tells that schedule_save_now() asked for the save at the end of the pass, which a later schedule_save() then does not postpone
	double save_due;
	bool save_now;
} scheduler_due;

// the message-less publications a pass collects, SCHEDULER.md "Publishing": the values are applied to the properties where they change, the bus learns them once at the end of the pass in the order of the bits
typedef enum {
	PUBLISH_TASKS = 1 << 0,
	PUBLISH_TASK_LIST_DEFINE = 1 << 1,
	PUBLISH_TASK_LIST_UPDATE = 1 << 2,
	PUBLISH_STATE = 1 << 3,
	PUBLISH_CURRENT = 1 << 4,
	PUBLISH_TASK_PROGRESS = 1 << 5,
	PUBLISH_HISTORY = 1 << 6,
	PUBLISH_PLAN = 1 << 7,
	PUBLISH_TIMELINE = 1 << 8,
	PUBLISH_PROJECTS_DEFINE = 1 << 9,
	PUBLISH_PROJECTS_UPDATE = 1 << 10,
	// two bits per role, define and update, from PUBLISH_SELECTORS on
	PUBLISH_SELECTORS = 1 << 11
} publish_bit;

#define PUBLISH_SELECTOR_DEFINE(role)	(PUBLISH_SELECTORS << (2 * (role)))
#define PUBLISH_SELECTOR_UPDATE(role)	(PUBLISH_SELECTORS << (2 * (role) + 1))

// what a task property still owes the bus, in this order
typedef enum {
	TASK_PUBLISH_DELETE = 1 << 0,
	TASK_PUBLISH_DEFINE = 1 << 1,
	TASK_PUBLISH_UPDATE = 1 << 2
} task_publish_bit;

// what the run views were last built from: the generation of the record store, the HOURS window, the time of the timeline and the first time a finished record leaves it (0 for none)
typedef struct {
	bool valid;
	unsigned generation;
	double hours;
	time_t timeline_time;
	time_t timeline_expiry;
} scheduler_views_built;

typedef struct {
	// inside a pass the publications wait for its end; outside, every publication is made at once
	bool deferred;
	unsigned mask;
	unsigned char tasks[MAX_TASKS];
} scheduler_publication;

typedef struct {
	indigo_property *add_task_property;
	indigo_property *delete_task_property;
	indigo_property *urgent_task_property;
	indigo_property *tasks_property;
	indigo_property *reset_task_property;
	indigo_property *task_command_property;
	indigo_property *start_process_property;
	indigo_property *abort_process_property;
	indigo_property *pause_process_property;
	indigo_property *state_property;
	indigo_property *current_property;
	indigo_property *task_progress_property;
	indigo_property *settings_property;
	indigo_property *operation_durations_property;
	indigo_property *data_property;
	indigo_property *data_dir_property;
	indigo_property *hooks_property;
	indigo_property *history_property;
	indigo_property *timeline_history_window_property;
	indigo_property *clear_history_property;
	indigo_property *history_length_property;
	indigo_property *restore_state_property;
	indigo_property *plan_property;
	indigo_property *timeline_property;
	indigo_property *night_property;
	indigo_property *strategy_property;
	indigo_property *safety_missing_property;
	indigo_property *agents_property;
	indigo_property *agent_list_properties[ROLE_COUNT];
	indigo_property *accounting_property;
	indigo_property *semester_property;
	indigo_property *semester_command_property;
	indigo_property *project_property;
	indigo_property *delete_project_property;
	indigo_property *projects_property;
	// the project time accounting, SCHEDULER.md "Project time accounting": the switch, the semester and the projects; read and written on the handler only
	scheduler_accounting accounting;
	// the semester state the last pass found (0 not judged, 1 not started, 2 active, 3 ended), so a boundary is followed at once
	int semester_state;
	// the closing balances of the current semester were written, SCHEDULER.md "End of a semester and closing balances"; false again when a new semester begins or END is moved after now
	bool semester_closed;
	// the generation of the project table AGENT_SCHEDULER_PROJECTS was last defined for, 0 before the first one
	unsigned projects_listed;
	// the agents listed by the selectors, sorted, and the generation of the observed agents they were taken from
	char listed[ROLE_COUNT][MAX_ROLE_AGENTS][INDIGO_NAME_SIZE];
	int listed_count[ROLE_COUNT];
	unsigned agents_generation;
	// the ownership of the sequencer: held from START to the stop, the last take or release sent and a release by hand that lasts until the next START
	bool owner_held;
	double owner_sent;
	bool owner_released;
	unsigned manual_release_baseline;
	// the input and the runs of the last plan and the hooks it was made with
	scheduler_plan_task plan_tasks[MAX_TASKS];
	int plan_slots[MAX_TASKS];
	scheduler_plan_run plan_runs[MAX_PLAN_RUNS];
	scheduler_plan_hook plan_hooks[3];
	int plan_run_count;
	int plan_hook_slots[3];
	const char *plan_hook_names[3];
	// the NIGHT item of the plan: the night the last plan was made for, its start and end (0 when not known) and the end of the plan
	char plan_night_date[SCHEDULER_DATE_SIZE];
	time_t plan_night_start, plan_night_end, plan_end;
	scheduler_observed observed;
	// the directory, the subfolder and the object name of the Imager Agent before the first run, restored after every run
	bool original_valid;
	bool original_has_subdir;
	char original_dir[INDIGO_VALUE_SIZE];
	char original_subdir[INDIGO_VALUE_SIZE];
	char original_object[INDIGO_VALUE_SIZE];
	// what the running task or hook has set on the Imager Agent
	bool context_applied;
	bool context_fits;
	// bit i set when the data header i of data_headers was set for the run
	int context_headers;
	// the record store, SCHEDULER_DATA_MODEL.md section 3: the newest AGENT_SCHEDULER_HISTORY_LENGTH finished records of the log, which keeps all, the running run, the active events and the planned runs of the last plan; the history log file is read at every configuration load
	scheduler_records records;
	// the finished one-off urgent tasks, which leave the task list; cleared with the history, saved in AGENT_SCHEDULER_RESTORE_STATE
	int urgent_done;
	int urgent_failed;
	scheduler_task tasks[MAX_TASKS];
	// the slots of the used tasks in ascending task ID order, the tie order of the selection and the plan, and the next free task and event IDs
	int slots[MAX_TASKS];
	int slot_count;
	int next_task_id;
	int next_event_id;
	// guards the task texts and the task list against client enumerations, never held while calling the bus
	pthread_mutex_t property_mutex;
	// the task IDs of the items of AGENT_SCHEDULER_TASKS as clients have them; the list is defined again only when they change, on an add or a delete
	int listed_ids[MAX_TASKS];
	int listed_id_count;
	unsigned long urgent_counter;
	bool shutting_down;
	// requests queued for the handler and not yet taken by it, released at shutdown
	pthread_mutex_t command_mutex;
	struct scheduler_command *commands;
	// under command_mutex: no pass runs while a configuration restore replays the saved changes, one pass follows its end; the passes wait at most until restore_limit; restore_watched while watch_restore() has a check queued
	restore_phase restore;
	double restore_limit;
	bool restore_watched;
	// a pass is queued on the handler and has not started yet, and whether an estimate result asked for it
	bool pass_queued;
	bool pass_for_estimate;
	bool started;
	// AGENT_PAUSE_PROCESS.PAUSE_WAIT, a flag next to the run phase from START to the stop, and whether it is set on the Scripting Agent for the running sequence
	bool paused;
	bool pause_forwarded;
	bool stop_requested;
	bool automatic_stop;
	indigo_property_state stop_state;
	char stop_text[INDIGO_VALUE_SIZE];
	bool startup_pending;
	bool shutdown_ran;
	bool idle_hook_done;
	// an idle hook that names no task is reported once per idle period, without keeping the hook from starting once it does
	bool idle_hook_reported;
	time_t idle_since;
	// the night hooks: the computed nights, the state of the current night, and whether a hook has put the equipment away
	scheduler_nights nights;
	scheduler_night_state night_state;
	// the state of the current night before the decision that started a night hook, put back when the wrapper refuses the hook
	scheduler_night_state night_decided;
	bool standby;
	// the standby before the current run started, put back when the wrapper refuses the run
	bool start_standby;
	night_notice notice;
	// hooks that run back to back: a task serving two of them runs once
	int chain_slot;
	bool chain_ok;
	// start of the first task run of the last plan, 0 if none
	time_t plan_first_run;
	// the rest of the last VISIBILITY plan as the slots of its task runs in order, which seeds the next plan; empty with COMPACT
	int visibility_slots[SCHEDULER_VISIBILITY_MAX_RUNS];
	time_t visibility_starts[SCHEDULER_VISIBILITY_MAX_RUNS];
	int visibility_count;
	// the plan end for which a VISIBILITY plan too large to arrange was told
	time_t visibility_notice;
	// the meridian flip the current plan was made with and the generation of MERIDIAN_FLIP it was read from
	scheduler_flip plan_flip;
	unsigned plan_flip_generation;
	run_phase phase;
	run_kind kind;
	time_t run_start;
	// AGENT_SCHEDULER_TASK_PROGRESS and the measured duration leave out the pauses of the current run: the seconds of the pauses that ended and the start of the pause in progress, 0 for none
	time_t run_paused;
	time_t run_pause_start;
	// the run number of the run ID "#<task ID>.<run>" of the current run, taken from the task's next run number at the start
	int run_id;
	int current;
	stop_reason stop;
	char stop_message[INDIGO_VALUE_SIZE];
	// a stop that began while the run was starting, without the wrapper's result confirming the body's own sequence, sends the abort only once the result confirms it, see process_stopping()
	bool stop_awaits_result;
	// AGENT_ABORT_PROCESS is Busy for ABORT_TASK until the stop of the task ends, see end_abort_task(); an ABORT takes the Busy state over
	bool abort_task_pending;
	int token;
	double deadline;
	unsigned busy_baseline;
	unsigned finish_baseline;
	int estimate_slot;
	double estimate_deadline;
	double library_sent;
	// the appearance of the Scripting Agent for which the missing library was told
	unsigned library_missing_told;
	scheduler_due due;
	scheduler_publication publication;
	scheduler_views_built views_built;
	scheduler_sky_grid sky;
	// the Sun and the Moon over LOOKAHEAD_NIGHTS nights from the sky grid start, rebuilt with the sky grid, for the runnable nights of the tasks
	scheduler_lookahead_grid lookahead;
	char reason[INDIGO_VALUE_SIZE];
	// the reason names the plan's next task run and follows every new plan until another reason replaces it
	bool reason_follows_plan;
	// the safety evaluation, whose time of the latest unsafe report is saved, and whether the saved state was unsafe, which the wait for the first safety information keeps when it saves
	scheduler_safety safety;
	bool saved_unsafe;
	// the unsafe hold, whether its UNSAFE hook was handled and whether a sequence started by hand was aborted when it began
	hold_kind hold;
	bool unsafe_hook_done;
	bool hand_abort_done;
	// AGENT_SCHEDULER_HOOKS is checked again at the next pass after a task was added, deleted or renamed or the hooks were restored; the message it was last published with
	bool hooks_dirty;
	char hooks_message[INDIGO_VALUE_SIZE];
	// the task defaults: the text last validated or being validated (NULL for none), the appearance of the Scripting Agent it was validated for (0 after a lost answer), the outcome and the reason of an invalid outcome, which count only while the configured text and the appearance are still these, see defaults_answered(); a validation shares the token and the deadline of the estimates
	char *defaults_text;
	unsigned defaults_appearance;
	defaults_check defaults_state;
	bool defaults_validating;
	// the last validation got no answer in ESTIMATE_TIMEOUT, it is sent again after the pending estimates
	bool defaults_unanswered;
	// the text changed since the last answer
	bool defaults_changed;
	char defaults_error[INDIGO_VALUE_SIZE];
	// the value of DEFAULTS told to name no task while the scheduler runs, empty for none
	char defaults_missing_told[INDIGO_VALUE_SIZE];
	// the appearance of the Scripting Agent for which the missing support of the task defaults was told
	unsigned defaults_unsupported_told;
	// the measured sky conditions of AUX_CLOUD and AUX_WEATHER as the tasks compare them, and whether the running task is stopped as a preemption by its @conditions abort
	scheduler_conditions conditions;
	bool stop_conditions;
} scheduler_private_data;

typedef struct scheduler_command {
	indigo_property *property;
	indigo_property *target;
	bool config_reader;
	struct scheduler_command *previous, *next;
} scheduler_command;

// the shared functions and data are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

extern const char *role_item_names[ROLE_COUNT];
extern const char *role_item_labels[ROLE_COUNT];
extern const agent_role owner_item_roles[OWNER_COUNT];
extern indigo_client *agent_client;

// indigo_agent_scheduler.c
extern void build_model(indigo_device *device, scheduler_model *model);
extern bool is_hook(indigo_device *device, scheduler_task *task);
extern int find_task(indigo_device *device, const char *reference);
extern int task_slot(indigo_device *device, int id);
extern bool name_taken(indigo_device *device, const char *name, int except);
extern const char *agent_name(indigo_device *device, agent_role role);

// indigo_agent_scheduler_persist.c
extern void save_config(indigo_device *device);
extern void schedule_save(indigo_device *device);
extern void schedule_save_now(indigo_device *device);
extern void write_event(indigo_device *device, scheduler_record_kind kind, const char *project, bool charged, long long charge, const char *reason);
extern bool history_log_path(indigo_device *device, char *path, size_t size);
extern double site_longitude(indigo_device *device);
extern void load_history(indigo_device *device);
extern void set_history_length(indigo_device *device, int length);
extern void finish_record(indigo_device *device, scheduler_record *record);
extern void begin_event(indigo_device *device, scheduler_record_kind kind, const char *reason);
extern void end_event(indigo_device *device, scheduler_record_kind kind);
extern void write_shutdown_records(indigo_device *device);
extern bool clear_history(indigo_device *device);

// indigo_agent_scheduler_publish.c
extern void define_task_property(indigo_device *device, int slot);
extern void publish_task_property(indigo_device *device, int slot, task_publish_bit bit);
extern void update_task_property_state(indigo_device *device, int slot, indigo_property_state state, const char *format, ...);
extern void publish_pending(indigo_device *device);
extern const char *task_priority_text(indigo_device *device, scheduler_task *task, char *text, size_t size);
extern void set_scheduler_state(indigo_device *device, indigo_property_state state, const char *message);
extern void publish_start_process(indigo_device *device);
extern bool graceful_stop_pending(indigo_device *device);
extern bool preemption_allowed(indigo_device *device);
extern void publish_views(indigo_device *device, time_t now);
extern int compare_names(const void *a, const void *b);
extern void update_selector(indigo_device *device, agent_role role);
extern const char *plan_hook_name(run_kind kind);
extern int run_quality(indigo_device *device, scheduler_task *task, time_t start, time_t end);
extern void update_plan(indigo_device *device, time_t now);
extern void set_next_run_reason(indigo_device *device);
extern int select_planned(indigo_device *device, time_t now, const bool *candidates, int best);
extern void check_at_start(indigo_device *device, time_t now, time_t start);
extern bool visibility_plan_valid(indigo_device *device, time_t now);
extern time_t planned_run_end(indigo_device *device);

// indigo_agent_scheduler_commands.c
extern void set_altitude_limits(indigo_device *device);
extern void build_lookahead(indigo_device *device);
extern void build_target(indigo_device *device, scheduler_task *task);
extern void update_sky_data(indigo_device *device);
extern void remove_task(indigo_device *device, int slot);
extern void replace_text(indigo_device *device, int slot, const char *text, scheduler_header *header, bool keep_aborted);
extern void stop_commands(indigo_device *device);
extern void close_semester(indigo_device *device, time_t ended, char *message, size_t size);
extern void switch_semester(indigo_device *device, char *message, size_t size);
extern void command_handler(indigo_device *device, void *data);

// indigo_agent_scheduler_exec.c
extern void set_stop_reason(indigo_device *device, stop_reason reason);
extern scheduler_process_state process_state(indigo_device *device);
extern void check_process_transition(indigo_device *device, scheduler_process_state from);
extern void release_owner(indigo_device *device);
extern void set_reason(indigo_device *device, const char *reason);
extern bool task_run_in_progress(indigo_device *device);
extern int semester_boundary(indigo_device *device, time_t now, bool requested, char *message, size_t size);
extern bool request_stop(indigo_device *device, indigo_property_state state, const char *text);
extern void capture_original(indigo_device *device);
// whether AGENT_SCHEDULER_DATA_DIR.BASE is accepted: a relative SUBDIR prefix without a '.' or '..' folder and without %nS, %I or %M, or any absolute folder
// (as an earlier version used, '..' included), which is migrated below DIR or used in DIR with a warning when a task folder is set
extern bool scheduler_base_valid(const char *base);
extern void stop_scheduler(indigo_device *device, indigo_property_state state, const char *message);
extern void set_paused(indigo_device *device, bool paused, const char *message);
extern void forward_pause(indigo_device *device);
extern void begin_stop(indigo_device *device, stop_reason reason);
extern void start_task(indigo_device *device, int slot, run_kind kind);
extern bool visibility_plan_kept(indigo_device *device);
extern int select_task(indigo_device *device, time_t now);
extern void plan_now(indigo_device *device, time_t now);
extern void scheduler_pass(indigo_device *device);
extern void pass_unless_restoring(indigo_device *device);
extern void watch_restore(indigo_device *device);
extern void queue_pass(indigo_device *device, bool estimate);
extern void tick_handler(indigo_device *device);

// indigo_agent_scheduler_hooks.c
extern int hook_slot(indigo_device *device, indigo_item *item);
extern void send_hook_notice(indigo_device *device, const char *role, indigo_item *item);
extern bool hooks_problems(indigo_device *device, char *text, size_t size);
extern const char *configured_defaults(indigo_device *device);
extern const char *run_defaults(indigo_device *device, scheduler_task *task);
extern bool gets_defaults(indigo_device *device, scheduler_task *task);
extern bool defaults_answered(indigo_device *device);
extern bool defaults_need_validation(indigo_device *device, unsigned appearance);
extern bool defaults_awaited(indigo_device *device, scheduler_task *task);
extern bool hold_for_defaults(indigo_device *device, int slot);
extern void check_hooks(indigo_device *device);
extern void refresh_nights(indigo_device *device, time_t now);
extern bool start_night_hook(indigo_device *device, indigo_item *item, run_kind kind);
extern bool process_night_end(indigo_device *device, time_t now);
extern bool process_night(indigo_device *device, time_t now, int slot);
extern void evaluate_safety(indigo_device *device, time_t now);
extern bool hold_safe(indigo_device *device, time_t now);
extern void enter_hold(indigo_device *device);
extern bool process_hold(indigo_device *device, time_t now, bool occupied);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#endif /* indigo_agent_scheduler_internal_h */
