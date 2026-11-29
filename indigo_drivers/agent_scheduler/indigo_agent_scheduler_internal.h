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

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_uni_io.h>

#include "indigo_agent_scheduler.h"
#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_sky.h"
#include "indigo_agent_scheduler_plan.h"
#include "indigo_agent_scheduler_night.h"

#define MAX_TASKS									128
#define SCHEDULER_GROUP						"Scheduler"
#define TASKS_GROUP								"Tasks"
#define AGENTS_GROUP							"Agents"
#define SCHEDULER_RESULT_PROPERTY	"SCHEDULER_RESULT"
#define SCHEDULER_ESTIMATE_PROPERTY	"SCHEDULER_ESTIMATE"
#define MERIDIAN_FLIP_PROPERTY		"MERIDIAN_FLIP"
#define SEQUENCER_OWNER_PROPERTY	"SEQUENCER_OWNER"
// the names of indigo_agent_auxiliary.h, defined here as for the other agents
#define AUX_SAFETY_PROPERTY				"AGENT_AUX_SAFETY"
#define AUX_SAFETY_SAFE_ITEM			"SAFE"
#define MAX_HISTORY								200
// the fields of a saved history entry: task, run, start, end, result, mark, reason, repeat and priority
#define HISTORY_FIELDS						9
#define MAX_URGENT_COUNT					1000000
#define ESTIMATE_TIMEOUT					10
#define MAX_DURATION							86400
#define MAX_PLAN_RUNS							256
#define MAX_PLAN_ITEMS						MAX_PLAN_RUNS
// the timeline lists the history entries inside the window followed by the night plan
#define MAX_TIMELINE_ITEMS				(MAX_HISTORY + MAX_PLAN_ITEMS)
#define LIBRARY_RETRY_INTERVAL		30
#define SAVE_DELAY								2
#define SKY_REFRESH_INTERVAL			3600
#define TICK_INTERVAL							0.5
#define NIGHT_NOTICE_HORIZON			86400
// a run or hook that ends this many seconds or more before or after its planned end changes the plan
#define RUN_END_TOLERANCE					10
// the agents of one role listed by its selector
#define MAX_ROLE_AGENTS						16
// the take or release of the sequencer is sent again after this many seconds while it has no effect
#define OWNER_RETRY_INTERVAL			5
// the takes and releases sent whose effect on SEQUENCER_OWNER is still to be matched
#define MAX_OWNER_SCRIPTS					32

#define AGENT_IMAGER_BUSY					0x01
#define AGENT_MOUNT_BUSY					0x02
#define AGENT_GUIDER_BUSY					0x04
#define AGENT_SOLVER_BUSY					0x08

#define PRIVATE_DATA							((scheduler_private_data *)device->private_data)

#define ADD_TASK_PROPERTY					(PRIVATE_DATA->add_task_property)
#define ADD_TASK_TASK_ITEM				(ADD_TASK_PROPERTY->items + 0)
#define ADD_TASK_STATUS_ITEM			(ADD_TASK_PROPERTY->items + 1)
#define DELETE_TASK_PROPERTY			(PRIVATE_DATA->delete_task_property)
#define DELETE_TASK_NAME_ITEM			(DELETE_TASK_PROPERTY->items + 0)
#define URGENT_TASK_PROPERTY			(PRIVATE_DATA->urgent_task_property)
#define URGENT_TASK_TASK_ITEM			(URGENT_TASK_PROPERTY->items + 0)
#define TASK_STATE_PROPERTY				(PRIVATE_DATA->task_state_property)
#define TASK_NAME_PROPERTY				(PRIVATE_DATA->task_name_property)
#define TASK_NAME_NAME_ITEM				(TASK_NAME_PROPERTY->items + 0)
#define TASK_COMMAND_PROPERTY			(PRIVATE_DATA->task_command_property)
#define TASK_COMMAND_RESET_ITEM		(TASK_COMMAND_PROPERTY->items + 0)
#define TASK_COMMAND_ENABLE_ITEM	(TASK_COMMAND_PROPERTY->items + 1)
#define TASK_COMMAND_DISABLE_ITEM	(TASK_COMMAND_PROPERTY->items + 2)
#define TASK_COMMAND_UP_ITEM			(TASK_COMMAND_PROPERTY->items + 3)
#define TASK_COMMAND_DOWN_ITEM		(TASK_COMMAND_PROPERTY->items + 4)
#define TASK_COMMAND_RESET_ALL_ITEM	(TASK_COMMAND_PROPERTY->items + 5)
#define TASK_COMMAND_DELETE_ALL_ITEM	(TASK_COMMAND_PROPERTY->items + 6)
#define CONTROL_PROPERTY					(PRIVATE_DATA->control_property)
#define CONTROL_START_ITEM				(CONTROL_PROPERTY->items + 0)
#define CONTROL_STOP_ITEM					(CONTROL_PROPERTY->items + 1)
#define CONTROL_ABORT_ITEM				(CONTROL_PROPERTY->items + 2)
#define STATE_PROPERTY						(PRIVATE_DATA->state_property)
#define STATE_DONE_ITEM						(STATE_PROPERTY->items + 0)
#define STATE_FAILED_ITEM					(STATE_PROPERTY->items + 1)
#define STATE_URGENT_DONE_ITEM		(STATE_PROPERTY->items + 2)
#define STATE_URGENT_FAILED_ITEM	(STATE_PROPERTY->items + 3)
#define STATE_TOTAL_ITEM					(STATE_PROPERTY->items + 4)
#define CURRENT_PROPERTY					(PRIVATE_DATA->current_property)
#define CURRENT_CURRENT_ITEM			(CURRENT_PROPERTY->items + 0)
#define CURRENT_REASON_ITEM				(CURRENT_PROPERTY->items + 1)
#define SETTINGS_PROPERTY					(PRIVATE_DATA->settings_property)
#define SETTINGS_IDLE_CHECK_ITEM	(SETTINGS_PROPERTY->items + 0)
#define SETTINGS_STOP_TIMEOUT_ITEM	(SETTINGS_PROPERTY->items + 1)
#define SETTINGS_START_TIMEOUT_ITEM	(SETTINGS_PROPERTY->items + 2)
#define SETTINGS_SETTING_WEIGHT_ITEM	(SETTINGS_PROPERTY->items + 3)
#define SETTINGS_ALTITUDE_WEIGHT_ITEM	(SETTINGS_PROPERTY->items + 4)
#define SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM	(SETTINGS_PROPERTY->items + 5)
#define SETTINGS_IDLE_HOOK_DELAY_ITEM	(SETTINGS_PROPERTY->items + 6)
#define SETTINGS_FRAME_OVERHEAD_ITEM	(SETTINGS_PROPERTY->items + 7)
#define SETTINGS_OPERATION_OVERHEAD_ITEM	(SETTINGS_PROPERTY->items + 8)
#define SETTINGS_NIGHT_START_OFFSET_ITEM	(SETTINGS_PROPERTY->items + 9)
#define SETTINGS_NIGHT_END_OFFSET_ITEM	(SETTINGS_PROPERTY->items + 10)
#define SETTINGS_SAFE_DELAY_ITEM	(SETTINGS_PROPERTY->items + 11)
#define SETTINGS_MIN_ALTITUDE_ITEM	(SETTINGS_PROPERTY->items + 12)
#define SETTINGS_MAX_ALTITUDE_ITEM	(SETTINGS_PROPERTY->items + 13)
#define DATA_PROPERTY							(PRIVATE_DATA->data_property)
#define DATA_OBJECT_ITEM					(DATA_PROPERTY->items + 0)
#define DATA_FITS_ITEM						(DATA_PROPERTY->items + 1)
#define DATA_FOLDER_ITEM					(DATA_PROPERTY->items + 2)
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
#define HISTORY_ENTRIES_ITEM			(HISTORY_PROPERTY->items + 0)
#define TIMELINE_HISTORY_WINDOW_PROPERTY	(PRIVATE_DATA->timeline_history_window_property)
#define TIMELINE_HISTORY_WINDOW_HOURS_ITEM	(TIMELINE_HISTORY_WINDOW_PROPERTY->items + 0)
#define CLEAR_HISTORY_PROPERTY		(PRIVATE_DATA->clear_history_property)
#define CLEAR_HISTORY_ITEM				(CLEAR_HISTORY_PROPERTY->items + 0)
#define RESTORE_HISTORY_PROPERTY	(PRIVATE_DATA->restore_history_property)
#define PLAN_PROPERTY							(PRIVATE_DATA->plan_property)
#define TIMELINE_PROPERTY					(PRIVATE_DATA->timeline_property)
#define RESTORE_HISTORY_ITEM			(RESTORE_HISTORY_PROPERTY->items + 0)
#define AGENTS_PROPERTY						(PRIVATE_DATA->agents_property)
#define AGENT_LIST_PROPERTY(role)	(PRIVATE_DATA->agent_list_properties[role])

// the agents the scheduler works with, the items of AGENT_SCHEDULER_AGENTS in this order
typedef enum {
	ROLE_SCRIPTING = 0,
	ROLE_IMAGER,
	ROLE_MOUNT,
	ROLE_GUIDER,
	ROLE_AUX,
	ROLE_SOLVER,
	ROLE_COUNT
} agent_role;

// the items of SEQUENCER_OWNER of the Scripting Agent
typedef enum {
	OWNER_NAME = 0,
	OWNER_IMAGER,
	OWNER_MOUNT,
	OWNER_GUIDER,
	OWNER_SOLVER,
	OWNER_COUNT
} owner_item;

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

typedef enum {
	NIGHT_NOTICE_NONE = 0,
	NIGHT_NOTICE_OK,
	NIGHT_NOTICE_NO_NIGHT,
	NIGHT_NOTICE_ENDLESS
} night_notice;

typedef enum {
	RESULT_SUCCEEDED = 0,
	RESULT_FAILED,
	RESULT_PREEMPTED,
	RESULT_ABORTED,
	RESULT_UNSAFE
} run_result;

typedef struct {
	char task[SCHEDULER_TASK_NAME_SIZE];
	int run;
	time_t start, end;
	run_result result;
	char mark;
	char reason[INDIGO_VALUE_SIZE];
	// the repeat count of the task (0 for a hook and a restored entry without it) and the priority column of the plan
	int repeat;
	char priority[48];
} history_entry;

typedef enum {
	STOP_PREEMPT = 0,
	STOP_ABORT,
	STOP_DELETE,
	STOP_FAILURE,
	STOP_UNSAFE
} stop_reason;

// the unsafe hold: none, a START postponed until the conditions are safe, or entered while the scheduler runs
typedef enum {
	HOLD_NONE = 0,
	HOLD_START,
	HOLD_RUN
} hold_kind;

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

// bus state observed by the client callbacks, guarded by its own mutex
typedef struct {
	pthread_mutex_t mutex;
	bool scripting_present;
	bool sequencer_present;
	indigo_property_state sequence_state;
	unsigned busy_events;
	unsigned finish_events;
	indigo_property_state finish_state;
	char finish_message[INDIGO_VALUE_SIZE];
	// SEQUENCE_FAILURE.MESSAGE of the Scripting Agent, the reason of the failure that ended the sequence Alert, which Sequencer.js publishes before that update
	char failure_message[INDIGO_VALUE_SIZE];
	// results of the run and of the estimate are kept apart by their tokens
	int run_token;
	bool run_received;
	bool run_ok;
	char run_message[INDIGO_VALUE_SIZE];
	int estimate_token;
	bool estimate_received;
	bool estimate_ok;
	char estimate_message[INDIGO_VALUE_SIZE];
	bool estimate_counts;
	double estimate_values[6];
	bool site_known;
	double latitude, longitude, elevation;
	unsigned agents_busy;
	// CCD_LOCAL_MODE of the Imager Agent
	bool imager_known;
	char imager_dir[INDIGO_VALUE_SIZE];
	char imager_object[INDIGO_VALUE_SIZE];
	// MERIDIAN_FLIP of the Scripting Agent (Sequencer.js); disabled until defined and after its deletion
	bool flip_enabled;
	double flip_offset;
	// incremented when flip_enabled or flip_offset changes
	unsigned flip_generation;
	// AGENT_AUX_SAFETY of the Auxiliary Agent: whether it is defined, the light of its SAFE item (IDLE when the item is absent) and the count of ALERT reports, which keeps an ALERT shorter than a tick
	bool safety_defined;
	indigo_property_state safety_light;
	unsigned safety_alerts;
	// AGENT_AUX_SAFETY has reported Ok or Alert at least once since the agent attached; until then the missing information is awaited, not reported as unsafe
	bool safety_seen;
	// the configured agents, written by the handler
	char agents[ROLE_COUNT][INDIGO_NAME_SIZE];
	// the agents of each role on the bus, recognised by their INFO; agents_generation changes with them
	char present[ROLE_COUNT][MAX_ROLE_AGENTS][INDIGO_NAME_SIZE];
	int present_count[ROLE_COUNT];
	bool present_full[ROLE_COUNT];
	unsigned agents_generation;
	// SEQUENCER_OWNER of the Scripting Agent (Sequencer.js), all empty until defined and after its deletion
	bool owner_defined;
	char owner[OWNER_COUNT][INDIGO_NAME_SIZE];
	// the takes ('T') and releases ('R') the scheduler sent and their tokens, oldest first, written by the handler before it sends them; the Scripting Agent runs them
	// in this order and reports each token in SCHEDULER_RESULT after its effect on SEQUENCER_OWNER, so a reported token ends the scripts up to it; the end of the
	// scheduler's ownership is its own release when a release is the next script not ended, otherwise a release by hand
	char owner_scripts[MAX_OWNER_SCRIPTS];
	int owner_script_tokens[MAX_OWNER_SCRIPTS];
	int owner_script_count;
	unsigned manual_releases;
} scheduler_observed;

typedef struct {
	indigo_property *add_task_property;
	indigo_property *delete_task_property;
	indigo_property *urgent_task_property;
	indigo_property *task_state_property;
	indigo_property *task_name_property;
	indigo_property *task_command_property;
	indigo_property *control_property;
	indigo_property *state_property;
	indigo_property *current_property;
	indigo_property *settings_property;
	indigo_property *data_property;
	indigo_property *data_dir_property;
	indigo_property *hooks_property;
	indigo_property *history_property;
	indigo_property *timeline_history_window_property;
	indigo_property *clear_history_property;
	indigo_property *restore_history_property;
	indigo_property *plan_property;
	indigo_property *timeline_property;
	indigo_property *night_property;
	indigo_property *strategy_property;
	indigo_property *safety_missing_property;
	indigo_property *agents_property;
	indigo_property *agent_list_properties[ROLE_COUNT];
	// the agents listed by the selectors, sorted, and the generation of the observed agents they were taken from
	char listed[ROLE_COUNT][MAX_ROLE_AGENTS][INDIGO_NAME_SIZE];
	int listed_count[ROLE_COUNT];
	unsigned agents_generation;
	// the ownership of the sequencer: held from START to the stop, the last take or release sent and a release by hand that lasts until the next START
	bool owner_held;
	double owner_sent;
	bool owner_released;
	unsigned manual_release_baseline;
	char plan_labels[MAX_PLAN_ITEMS][INDIGO_VALUE_SIZE];
	indigo_property_state plan_states[MAX_PLAN_ITEMS];
	int plan_count;
	bool plan_dirty;
	// the published timeline, and whether the history or the plan changed since it was published
	char timeline_labels[MAX_TIMELINE_ITEMS][INDIGO_VALUE_SIZE];
	indigo_property_state timeline_states[MAX_TIMELINE_ITEMS];
	int timeline_count;
	bool timeline_dirty;
	double plan_due;
	// the input and the runs of the last plan, the hooks it was made with and the labels built for the plan and the timeline before they are published
	scheduler_plan_task plan_tasks[MAX_TASKS];
	int plan_slots[MAX_TASKS];
	scheduler_plan_run plan_runs[MAX_PLAN_RUNS];
	scheduler_plan_hook plan_hooks[3];
	int plan_run_count;
	int plan_hook_slots[3];
	const char *plan_hook_names[3];
	char plan_build_labels[MAX_PLAN_ITEMS][INDIGO_VALUE_SIZE];
	indigo_property_state plan_build_states[MAX_PLAN_ITEMS];
	char timeline_build_labels[MAX_TIMELINE_ITEMS][INDIGO_VALUE_SIZE];
	indigo_property_state timeline_build_states[MAX_TIMELINE_ITEMS];
	scheduler_observed observed;
	// the directory and the object name of the Imager Agent before the first run, restored after every run
	bool original_valid;
	char original_dir[INDIGO_VALUE_SIZE];
	char original_object[INDIGO_VALUE_SIZE];
	// what the running task or hook has set on the Imager Agent
	bool context_applied;
	bool context_fits;
	// bit i set when the data header i of data_headers was set for the run
	int context_headers;
	history_entry history[MAX_HISTORY];
	int history_count;
	// finished one-off urgent tasks, which leave the task list; saved and cleared with the history
	int urgent_done;
	int urgent_failed;
	scheduler_task tasks[MAX_TASKS];
	int order[MAX_TASKS];
	int order_count;
	// guards the task texts and the task list against client enumerations, never held while calling the bus
	pthread_mutex_t property_mutex;
	char task_state_labels[MAX_TASKS][INDIGO_VALUE_SIZE];
	char label_buffer[MAX_TASKS][INDIGO_VALUE_SIZE];
	int task_state_slots[MAX_TASKS];
	int task_state_count;
	unsigned long urgent_counter;
	bool shutting_down;
	// requests queued for the handler and not yet taken by it, released at shutdown
	pthread_mutex_t command_mutex;
	struct scheduler_command *commands;
	bool started;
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
	bool standby;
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
	// an input of the plan changed since the last plan, not only the time or the progress of the runs: the last VISIBILITY plan seeds the next one but is not kept as it is
	bool plan_changed;
	// the plan end for which a VISIBILITY plan too large to arrange was told
	time_t visibility_notice;
	// the meridian flip the current plan was made with and the generation of MERIDIAN_FLIP it was read from
	scheduler_flip plan_flip;
	unsigned plan_flip_generation;
	run_phase phase;
	run_kind kind;
	time_t run_start;
	int run_number;
	int current;
	stop_reason stop;
	char stop_message[INDIGO_VALUE_SIZE];
	bool stop_waits_for_start;
	int token;
	double deadline;
	unsigned busy_baseline;
	unsigned finish_baseline;
	bool result_received;
	int estimate_slot;
	double estimate_deadline;
	double library_sent;
	bool dirty;
	double next_check;
	double save_due;
	scheduler_sky_grid sky;
	char reason[INDIGO_VALUE_SIZE];
	// the reason names the plan's next task run and follows every new plan until another reason replaces it
	bool reason_follows_plan;
	// the safety: the time of the latest unsafe report (0 = never, saved), the last evaluation and the baseline of the ALERT count
	time_t last_unsafe;
	bool unsafe_now;
	bool unsafe_missing;
	// the first safety information since the attach is awaited, and whether the saved state was unsafe, which the wait keeps when it saves
	bool safety_awaited;
	bool saved_unsafe;
	unsigned safety_alerts_seen;
	// the unsafe hold, whether its UNSAFE hook was handled and whether a sequence started by hand was aborted when it began
	hold_kind hold;
	bool unsafe_hook_done;
	bool hand_abort_done;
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
extern const char *role_nouns[ROLE_COUNT];
extern const agent_role owner_item_roles[OWNER_COUNT];
extern const char *task_state_names[];
extern const char *run_result_names[];
extern char sequencer_js[];
extern indigo_client *agent_client;

// indigo_agent_scheduler.c
extern bool is_urgent(scheduler_task *task);
extern bool is_selectable_state(task_state state);
extern bool is_terminal_state(task_state state);
extern bool is_enabled(scheduler_task *task);
extern bool is_unreachable(scheduler_task *task);
extern bool is_unplanned(scheduler_task *task);
extern run_kind hook_kind(indigo_device *device, scheduler_task *task);
extern bool is_hook(indigo_device *device, scheduler_task *task);
extern int task_duration(scheduler_task *task, const char **source);
extern int find_task(indigo_device *device, const char *name);
extern bool name_taken(indigo_device *device, const char *name, int except);
extern int order_index(indigo_device *device, int slot);
extern void join_label(char *label, size_t size, int count, const char **columns);
extern void time_range(time_t start_time, time_t end_time, char *text, size_t size);
extern char *json_string(const char *text);
extern const char *agent_name(indigo_device *device, agent_role role);
extern bool role_matches(agent_role role, const char *name);
extern bool has_control_character(const char *name);
extern void scripting_view(indigo_device *device, const char *name, char *result);
extern char *wrapper_script(indigo_device *device, scheduler_task *task, int token, bool estimate);
extern void status_string(scheduler_task *task, char *status, size_t size);
extern void apply_status(scheduler_task *task, const char *status);
extern indigo_property_state history_light(run_result result);
extern void history_label(history_entry *entry, char *label, size_t size);
extern void update_history_property(indigo_device *device);
extern void add_history(indigo_device *device, scheduler_task *task, run_result result, const char *reason);
extern char *history_text(indigo_device *device);
extern void restore_history(indigo_device *device, const char *text);

// indigo_agent_scheduler_persist.c
extern void save_config(indigo_device *device);
extern void schedule_save(indigo_device *device);

// indigo_agent_scheduler_publish.c
extern void define_task_property(indigo_device *device, int slot);
extern const char *task_priority_text(indigo_device *device, scheduler_task *task, char *text, size_t size);
extern void set_scheduler_state(indigo_device *device, indigo_property_state state, const char *message);
extern void refresh(indigo_device *device);
extern int compare_names(const void *a, const void *b);
extern void update_selector(indigo_device *device, agent_role role);
extern const char *plan_hook_name(run_kind kind);
extern void update_timeline(indigo_device *device);
extern void update_plan(indigo_device *device, time_t now);
extern void set_next_run_reason(indigo_device *device);
extern int select_planned(indigo_device *device, time_t now, const bool *candidates, int best);
extern bool visibility_plan_valid(indigo_device *device, time_t now);

// indigo_agent_scheduler_commands.c
extern void set_altitude_limits(indigo_device *device);
extern void build_target(indigo_device *device, scheduler_task *task);
extern void remove_task(indigo_device *device, int slot);
extern void replace_text(indigo_device *device, int slot, const char *text, scheduler_header *header);
extern void stop_commands(indigo_device *device);
extern void command_handler(indigo_device *device, void *data);

// indigo_agent_scheduler_exec.c
extern void remove_owner_scripts(scheduler_observed *observed, int count);
extern void release_owner(indigo_device *device);
extern void set_reason(indigo_device *device, const char *reason);
extern void request_stop(indigo_device *device, indigo_property_state state, const char *text);
extern void capture_original(indigo_device *device);
extern void stop_scheduler(indigo_device *device, indigo_property_state state, const char *message);
extern void begin_stop(indigo_device *device, stop_reason reason);
extern void start_task(indigo_device *device, int slot, run_kind kind);
extern bool visibility_plan_kept(indigo_device *device);
extern int select_task(indigo_device *device, time_t now);
extern void process(indigo_device *device);
extern void tick_handler(indigo_device *device);

// indigo_agent_scheduler_hooks.c
extern int hook_slot(indigo_device *device, indigo_item *item);
extern void send_hook_notice(indigo_device *device, const char *role, indigo_item *item);
extern void refresh_nights(indigo_device *device, time_t now);
extern bool start_night_hook(indigo_device *device, indigo_item *item, run_kind kind);
extern bool process_night(indigo_device *device, time_t now, int slot);
extern void evaluate_safety(indigo_device *device, time_t now);
extern bool hold_safe(indigo_device *device, time_t now);
extern void enter_hold(indigo_device *device);
extern bool process_hold(indigo_device *device, time_t now, bool occupied);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#endif /* indigo_agent_scheduler_internal_h */
