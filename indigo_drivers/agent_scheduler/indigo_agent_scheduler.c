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

// TODO: make it filter agent and add related agents

/** INDIGO Scheduler agent
 \file indigo_agent_scheduler.c
 */

#define DRIVER_VERSION 0x03000033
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

static const char *role_item_names[ROLE_COUNT] = { AGENT_SCHEDULER_AGENTS_SCRIPTING_ITEM_NAME, AGENT_SCHEDULER_AGENTS_IMAGER_ITEM_NAME, AGENT_SCHEDULER_AGENTS_MOUNT_ITEM_NAME, AGENT_SCHEDULER_AGENTS_GUIDER_ITEM_NAME, AGENT_SCHEDULER_AGENTS_AUX_ITEM_NAME, AGENT_SCHEDULER_AGENTS_SOLVER_ITEM_NAME };

static const char *role_item_labels[ROLE_COUNT] = { "Scripting agent", "Imager agent", "Mount agent", "Guider agent", "Auxiliary agent", "Solver agent (empty = automatic)" };

static const char *role_nouns[ROLE_COUNT] = { "scripting agent", "imager agent", "mount agent", "guider agent", "auxiliary agent", "solver agent" };

// today's fixed names, the defaults; the names of a role start with them, optionally followed by " @ host"
static const char *role_defaults[ROLE_COUNT] = { "Scripting Agent", "Imager Agent", "Mount Agent", "Guider Agent", "Auxiliary Agent", "" };

static const char *solver_prefixes[] = { "Astrometry Agent", "Platesolver Agent", "ASTAP Agent" };

static const char *role_list_names[ROLE_COUNT] = { AGENT_SCHEDULER_SCRIPTING_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_IMAGER_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_MOUNT_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_GUIDER_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_AUX_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_SOLVER_AGENT_LIST_PROPERTY_NAME };

static const char *role_list_labels[ROLE_COUNT] = { "Scripting agents", "Imager agents", "Mount agents", "Guider agents", "Auxiliary agents", "Solver agents" };

// the items of SEQUENCER_OWNER of the Scripting Agent
typedef enum {
	OWNER_NAME = 0,
	OWNER_IMAGER,
	OWNER_MOUNT,
	OWNER_GUIDER,
	OWNER_SOLVER,
	OWNER_COUNT
} owner_item;

static const char *owner_item_names[OWNER_COUNT] = { "OWNER", "IMAGER", "MOUNT", "GUIDER", "SOLVER" };

static const agent_role owner_item_roles[OWNER_COUNT] = { ROLE_SCRIPTING, ROLE_IMAGER, ROLE_MOUNT, ROLE_GUIDER, ROLE_SOLVER };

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

static const char *task_state_names[] = { "QUEUED", "WAITING", "RUNNING", "RETRY", "REPEAT", "DONE", "FAILED", "EXPIRED" };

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

static const char *run_result_names[] = { "succeeded", "failed", "preempted", "aborted", "unsafe" };

static const char *run_result_labels[] = { "SUCCEEDED", "FAILED", "PREEMPTED", "ABORTED", "UNSAFE" };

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

static char sequencer_js[] = {
#include "Sequencer.js.dat"
	0
};

static indigo_device *agent_device = NULL;
static indigo_client *agent_client = NULL;

static void process(indigo_device *device);
static void update_plan(indigo_device *device, time_t now);
static int select_planned(indigo_device *device, time_t now, const bool *candidates, int best);
static void set_next_run_reason(indigo_device *device);
static const char *task_priority_text(indigo_device *device, scheduler_task *task, char *text, size_t size);
static const char *plan_hook_name(run_kind kind);

// -------------------------------------------------------------------------------- Helpers

static bool is_urgent(scheduler_task *task) {
	return task->header.priority_class == SCHEDULER_PRIORITY_URGENT;
}

static bool is_selectable_state(task_state state) {
	return state == TASK_QUEUED || state == TASK_WAITING;
}

static bool is_terminal_state(task_state state) {
	return state == TASK_DONE || state == TASK_FAILED || state == TASK_EXPIRED;
}

static bool is_enabled(scheduler_task *task) {
	return task->header.enabled && !task->disabled;
}

// a task that can never run within the altitude limits; a running or finished task keeps its state
static bool is_unreachable(scheduler_task *task) {
	return *task->unreachable && task->state != TASK_RUNNING && !is_terminal_state(task->state);
}

// a task without a run in the latest plan that could run otherwise; a running or finished task keeps its state
static bool is_unplanned(scheduler_task *task) {
	return task->unplanned && is_enabled(task) && !task->script_error && !is_unreachable(task) && task->state != TASK_RUNNING && !is_terminal_state(task->state);
}

// the hook a task serves, RUN_TASK for an ordinary task
static run_kind hook_kind(indigo_device *device, scheduler_task *task) {
	if (*indigo_get_text_item_value(HOOKS_STARTUP_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_STARTUP_ITEM), task->header.name)) {
		return RUN_STARTUP_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_SHUTDOWN_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_SHUTDOWN_ITEM), task->header.name)) {
		return RUN_SHUTDOWN_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_NIGHT_START_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_NIGHT_START_ITEM), task->header.name)) {
		return RUN_NIGHT_START_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_NIGHT_END_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_NIGHT_END_ITEM), task->header.name)) {
		return RUN_NIGHT_END_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_IDLE_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_IDLE_ITEM), task->header.name)) {
		return RUN_IDLE_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_RESUME_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_RESUME_ITEM), task->header.name)) {
		return RUN_RESUME_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_UNSAFE_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_UNSAFE_ITEM), task->header.name)) {
		return RUN_UNSAFE_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_SAFE_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_SAFE_ITEM), task->header.name)) {
		return RUN_SAFE_HOOK;
	}
	return RUN_TASK;
}

// a task named in AGENT_SCHEDULER_HOOKS or of the hook priority class, neither is ever selected as an ordinary task
static bool is_hook(indigo_device *device, scheduler_task *task) {
	return task->header.priority_class == SCHEDULER_PRIORITY_HOOK || hook_kind(device, task) != RUN_TASK;
}

// effective duration in seconds: @duration, the measured duration, the estimate, or the default
static int task_duration(scheduler_task *task, const char **source) {
	int duration;
	const char *from;
	if (task->header.has_duration) {
		duration = task->header.duration * 60;
		from = "set";
	} else if (task->measured > 0) {
		duration = task->measured;
		from = "measured";
	} else if (task->estimated) {
		duration = task->estimate;
		from = "estimated";
	} else {
		duration = SCHEDULER_DEFAULT_DURATION * 60;
		from = "default";
	}
	if (source) {
		*source = from;
	}
	if (duration < 60) {
		duration = 60;
	} else if (duration > MAX_DURATION) {
		duration = MAX_DURATION;
	}
	return duration;
}

static int find_task(indigo_device *device, const char *name) {
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && !strcasecmp(task->header.name, name)) {
			return i;
		}
	}
	return -1;
}

// a name is taken by a task or by the pending rename of a running task
static bool name_taken(indigo_device *device, const char *name, int except) {
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (i == except || !task->used) {
			continue;
		}
		if (!strcasecmp(task->header.name, name) || (task->pending_text && !strcasecmp(task->pending_header.name, name))) {
			return true;
		}
	}
	return false;
}

static int order_index(indigo_device *device, int slot) {
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		if (PRIVATE_DATA->order[i] == slot) {
			return i;
		}
	}
	return -1;
}

static void cut_label(const char *text, char *label, size_t size) {
	// labels are limited to INDIGO_VALUE_SIZE - 1 bytes, do not cut a UTF-8 sequence
	size_t length = strlen(text);
	if (length >= size) {
		length = size - 1;
		while (length > 0 && ((unsigned char)text[length] & 0xC0) == 0x80) {
			length--;
		}
	}
	memcpy(label, text, length);
	label[length] = 0;
}

// light labels of the task list, the night plan and the history: columns joined by " | ", an empty column is "-", the last column is the only one cut
static void join_label(char *label, size_t size, int count, const char **columns) {
	char text[INDIGO_VALUE_SIZE * 2];
	size_t length = 0;
	text[0] = 0;
	for (int i = 0; i < count; i++) {
		const char *column = columns[i] != NULL && *columns[i] ? columns[i] : "-";
		length += snprintf(text + length, sizeof(text) - length, "%s%s", i > 0 ? " | " : "", column);
		if (length >= sizeof(text)) {
			break;
		}
	}
	cut_label(text, label, size);
}

// "YYYY-MM-DD HH:MM-HH:MM" in UTC, dated by the start
static void time_range(time_t start_time, time_t end_time, char *text, size_t size) {
	struct tm start, end;
	indigo_gmtime(&start_time, &start);
	indigo_gmtime(&end_time, &end);
	snprintf(text, size, "%04d-%02d-%02d %02d:%02d-%02d:%02d", start.tm_year + 1900, start.tm_mon + 1, start.tm_mday, start.tm_hour, start.tm_min, end.tm_hour, end.tm_min);
}

// JSON string literal, the result is allocated
static char *json_string(const char *text) {
	size_t length = strlen(text);
	char *result = indigo_safe_malloc(length * 6 + 3);
	char *out = result;
	*out++ = '"';
	for (const unsigned char *in = (const unsigned char *)text; *in; in++) {
		if (*in == '"' || *in == '\\') {
			*out++ = '\\';
			*out++ = *in;
		} else if (*in == '\n') {
			*out++ = '\\';
			*out++ = 'n';
		} else if (*in == '\r') {
			*out++ = '\\';
			*out++ = 'r';
		} else if (*in == '\t') {
			*out++ = '\\';
			*out++ = 't';
		} else if (*in < 0x20 || *in == 0x7f) {
			out += sprintf(out, "\\u%04x", *in);
		} else if (in[0] == 0xE2 && in[1] == 0x80 && (in[2] == 0xA8 || in[2] == 0xA9)) {
			// line and paragraph separators are not allowed in ES5 string literals
			out += sprintf(out, "\\u%04x", in[2] == 0xA8 ? 0x2028 : 0x2029);
			in += 2;
		} else {
			*out++ = *in;
		}
	}
	*out++ = '"';
	*out = 0;
	return result;
}

// -------------------------------------------------------------------------------- Agents

// the configured agent of a role, read by the handler
static const char *agent_name(indigo_device *device, agent_role role) {
	return indigo_get_text_item_value(AGENTS_PROPERTY->items + role);
}

// the name is the prefix, alone or followed by " #<n>" of an additional instance of a filter agent, then optionally by " @ host"
static bool name_has_prefix(const char *name, const char *prefix) {
	size_t length = strlen(prefix);
	if (strncmp(name, prefix, length)) {
		return false;
	}
	const char *rest = name + length;
	if (!strncmp(rest, " #", 2) && isdigit((unsigned char)rest[2])) {
		rest += 2;
		while (isdigit((unsigned char)*rest)) {
			rest++;
		}
	}
	return *rest == 0 || !strncmp(rest, " @ ", 3);
}

// the name follows the naming convention of the role
static bool role_matches(agent_role role, const char *name) {
	if (role != ROLE_SOLVER) {
		return name_has_prefix(name, role_defaults[role]);
	}
	for (int i = 0; i < (int)(sizeof(solver_prefixes) / sizeof(solver_prefixes[0])); i++) {
		if (name_has_prefix(name, solver_prefixes[i])) {
			return true;
		}
	}
	return false;
}

static bool has_control_character(const char *name) {
	for (const unsigned char *c = (const unsigned char *)name; *c; c++) {
		if (*c < 0x20 || *c == 0x7f) {
			return true;
		}
	}
	return false;
}

// the " @ host" suffix of a device name, empty for a local one
static const char *host_suffix(const char *name) {
	const char *at = strstr(name, " @ ");
	return at ? at : "";
}

// the name of an agent as the Scripting Agent knows it: the suffix of the Scripting Agent's own host is stripped, other names stay as they are
static void scripting_view(indigo_device *device, const char *name, char *result) {
	const char *suffix = host_suffix(agent_name(device, ROLE_SCRIPTING));
	const char *own = host_suffix(name);
	int length = *suffix && !strcmp(own, suffix) ? (int)(own - name) : (int)strlen(name);
	snprintf(result, INDIGO_NAME_SIZE, "%.*s", length, name);
}

// the script that runs a task or, in estimation mode, only builds its sequence and reports the counts of estimate()
static char *wrapper_script(indigo_device *device, scheduler_task *task, int token, bool estimate) {
	char view[INDIGO_NAME_SIZE];
	// the script defines its properties under the local name of the Scripting Agent, a JSON string literal like every name sent in a script
	scripting_view(device, agent_name(device, ROLE_SCRIPTING), view);
	char *scripting = json_string(view);
	char *body = json_string(task->text);
	char *name = json_string(task->header.name);
	char target[128] = "";
	if (task->header.has_target) {
		snprintf(target, sizeof(target), " ra: %.8f, dec: %.8f,", task->header.ra, task->header.dec);
	}
	char report[2048];
	snprintf(report, sizeof(report), "var scheduler_report = function(result, message) { indigo_define_text_property(%s, \"%s\", \"%s\", \"Scheduler result\", { TOKEN: \"%d\", RESULT: result, MESSAGE: message }, { TOKEN: { label: \"Token\" }, RESULT: { label: \"Result\" }, MESSAGE: { label: \"Message\" }}, result == \"ok\" ? \"Ok\" : \"Alert\", \"RO\"); };\n", scripting, SCHEDULER_RESULT_PROPERTY, SCHEDULER_GROUP, token);
	char counts[3072] = "";
	char restore[128] = "";
	if (estimate) {
		snprintf(counts, sizeof(counts), "var scheduler_start = Sequence.prototype.start;\nSequence.prototype.start = function() { var e = typeof this.estimate == \"function\" ? this.estimate() : null; indigo_define_number_property(%s, \"%s\", \"%s\", \"Scheduler estimate\", { TOKEN: %d, SUPPORTED: e ? 1 : 0, EXPOSURE: e ? e.exposure : 0, FRAMES: e ? e.frames : 0, OPERATIONS: e ? e.operations : 0, WAITS: e ? e.waits : 0, UNKNOWN: e && e.unknown ? 1 : 0 }, { TOKEN: { label: \"Token\", format: \"%%g\", min: 0, max: 1e12, step: 1 }, SUPPORTED: { label: \"Supported\", format: \"%%g\", min: 0, max: 1, step: 1 }, EXPOSURE: { label: \"Exposure (s)\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, FRAMES: { label: \"Frames\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, OPERATIONS: { label: \"Operations\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, WAITS: { label: \"Waits (s)\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, UNKNOWN: { label: \"Unknown\", format: \"%%g\", min: 0, max: 1, step: 1 }}, \"Ok\", \"RO\"); };\n", scripting, SCHEDULER_ESTIMATE_PROPERTY, SCHEDULER_GROUP, token);
		strcpy(restore, "Sequence.prototype.start = scheduler_start;\n");
	}
	const char *format =
		"(function() {\n"
		"var scheduler_task = { name: %s,%s run: %d, token: %d%s };\n"
		"%s"
		"try {\n"
		"%s"
		"try {\n"
		"(function(scheduler_task) { eval(%s); })(scheduler_task);\n"
		"} finally {\n"
		"%s"
		"}\n"
		"scheduler_report(\"ok\", \"\");\n"
		"} catch (error) {\n"
		"scheduler_report(\"error\", String(error));\n"
		"}\n"
		"})();\n";
	size_t size = strlen(format) + strlen(body) + strlen(name) + strlen(target) + strlen(report) + strlen(counts) + strlen(restore) + 256;
	char *script = indigo_safe_malloc(size);
	snprintf(script, size, format, name, target, task->runs + 1, token, estimate ? ", estimate: true" : "", report, counts, body, restore);
	free(body);
	free(name);
	free(scripting);
	return script;
}

static void status_string(scheduler_task *task, char *status, size_t size) {
	task_state state = task->state;
	if (state == TASK_RUNNING) {
		state = TASK_RETRY;
	} else if (state == TASK_WAITING) {
		state = TASK_QUEUED;
	}
	snprintf(status, size, "state=%s runs=%d retries=%d disabled=%d measured=%d", task_state_names[state], task->runs, task->retries_used, task->disabled ? 1 : 0, task->measured);
}

static bool status_value(const char *status, const char *key, char *value, size_t size) {
	const char *s = status;
	size_t length = strlen(key);
	while ((s = strstr(s, key)) != NULL) {
		if ((s == status || s[-1] == ' ') && s[length] == '=') {
			s += length + 1;
			size_t n = strcspn(s, " ");
			if (n >= size) {
				n = size - 1;
			}
			memcpy(value, s, n);
			value[n] = 0;
			return true;
		}
		s += length;
	}
	return false;
}

static void apply_status(scheduler_task *task, const char *status) {
	char value[32];
	if (status_value(status, "state", value, sizeof(value))) {
		for (int i = 0; i < (int)(sizeof(task_state_names) / sizeof(task_state_names[0])); i++) {
			if (!strcmp(value, task_state_names[i])) {
				task->state = (task_state)i;
			}
		}
	}
	if (status_value(status, "runs", value, sizeof(value))) {
		task->runs = atoi(value);
	}
	if (status_value(status, "retries", value, sizeof(value))) {
		task->retries_used = atoi(value);
	}
	if (status_value(status, "disabled", value, sizeof(value))) {
		task->disabled = atoi(value) != 0;
	}
	if (status_value(status, "measured", value, sizeof(value))) {
		task->measured = atoi(value);
	}
	if (task->state == TASK_RUNNING) {
		task->state = TASK_RETRY;
	} else if (task->state == TASK_WAITING) {
		task->state = TASK_QUEUED;
	}
	task->delay_until = 0;
}

// -------------------------------------------------------------------------------- Run history

// the light of a history entry in the timeline: Ok for a success, Alert for a failure and an interrupted run, so that Busy marks only the running entry
static indigo_property_state history_light(run_result result) {
	return result == RESULT_SUCCEEDED ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
}

// the columns of the night plan: when, name, run, priority, result and reason; a hook and an entry restored without the repeat count have "-" as the run
static void history_label(history_entry *entry, char *label, size_t size) {
	char when[48], run[32] = "";
	time_range(entry->start, entry->end, when, sizeof(when));
	if (entry->repeat > 0) {
		snprintf(run, sizeof(run), "run %d/%d", entry->run, entry->repeat);
	}
	const char *columns[] = { when, entry->task, run, entry->priority, run_result_labels[entry->result], entry->reason };
	join_label(label, size, 6, columns);
}

// the history is the text of all stored runs, one line per run, oldest first and newest last, while the array keeps the newest first; the timeline follows it
static void update_history_property(indigo_device *device) {
	char *text = indigo_safe_malloc(PRIVATE_DATA->history_count * INDIGO_VALUE_SIZE + 1);
	char *out = text;
	*out = 0;
	for (int i = PRIVATE_DATA->history_count - 1; i >= 0; i--) {
		char label[INDIGO_VALUE_SIZE];
		history_label(PRIVATE_DATA->history + i, label, sizeof(label));
		out += sprintf(out, "%s%s", out > text ? "\n" : "", label);
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_set_text_item_value(HISTORY_ENTRIES_ITEM, text);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	free(text);
	indigo_update_property(device, HISTORY_PROPERTY, NULL);
	PRIVATE_DATA->timeline_dirty = true;
}

static void insert_history(indigo_device *device, const char *task, int run, int repeat, const char *priority, time_t start, time_t end, run_result result, char mark, const char *reason) {
	if (PRIVATE_DATA->history_count == MAX_HISTORY) {
		PRIVATE_DATA->history_count--;
	}
	memmove(PRIVATE_DATA->history + 1, PRIVATE_DATA->history, PRIVATE_DATA->history_count * sizeof(history_entry));
	history_entry *entry = PRIVATE_DATA->history;
	memset(entry, 0, sizeof(*entry));
	// the name field is shorter than INDIGO_NAME_SIZE, and a restored name may be longer than a valid one
	snprintf(entry->task, sizeof(entry->task), "%s", task);
	entry->run = run;
	entry->repeat = repeat < 0 ? 0 : repeat;
	snprintf(entry->priority, sizeof(entry->priority), "%s", priority ? priority : "");
	entry->start = start;
	entry->end = end;
	entry->result = result;
	entry->mark = mark;
	// tabs and line breaks would break the saved form, one line per entry
	INDIGO_COPY_VALUE(entry->reason, reason ? reason : "");
	for (char *c = entry->reason; *c; c++) {
		if (*c == '\t' || *c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
	for (char *c = entry->priority; *c; c++) {
		if (*c == '\t' || *c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
	PRIVATE_DATA->history_count++;
}

// records the end of the current run with the run and priority columns the plan shows for it
static void add_history(indigo_device *device, scheduler_task *task, run_result result, const char *reason) {
	char mark = PRIVATE_DATA->kind != RUN_TASK ? 'H' : is_urgent(task) ? 'U' : ' ';
	char priority[48], text[48];
	int repeat = 0;
	if (PRIVATE_DATA->kind != RUN_TASK) {
		snprintf(priority, sizeof(priority), "hook %s", plan_hook_name(PRIVATE_DATA->kind));
	} else {
		snprintf(priority, sizeof(priority), "%s", task_priority_text(device, task, text, sizeof(text)));
		repeat = task->header.repeat;
	}
	insert_history(device, task->header.name, PRIVATE_DATA->run_number, repeat, priority, PRIVATE_DATA->run_start, time(NULL), result, mark, reason);
	update_history_property(device);
}

// appends a whole line to the text of size bytes, of which used are taken; a line that does not fit is left out, the text stays terminated
static void append_line(char *text, size_t size, size_t *used, const char *format, ...) {
	va_list args;
	va_start(args, format);
	int length = vsnprintf(text + *used, size - *used, format, args);
	va_end(args);
	if (length < 0 || (size_t)length >= size - *used) {
		text[*used] = 0;
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "A history line does not fit into the saved history");
		return;
	}
	*used += length;
}

static char *history_text(indigo_device *device) {
	// an entry takes at most the name, the reason, the priority, five numbers, the result, the mark and the separators, well below INDIGO_VALUE_SIZE + 256 bytes
	size_t size = PRIVATE_DATA->history_count * (INDIGO_VALUE_SIZE + 256) + 256;
	size_t used = 0;
	char *text = indigo_safe_malloc(size);
	*text = 0;
	// the urgent counters go first; a version without them skips the line, which has too few fields for an entry
	if (PRIVATE_DATA->urgent_done || PRIVATE_DATA->urgent_failed) {
		append_line(text, size, &used, "#urgent\t%d\t%d\n", PRIVATE_DATA->urgent_done, PRIVATE_DATA->urgent_failed);
	}
	// the safety at the save and the time of the latest unsafe report, so that START waits for SAFE_DELAY after a restart; CLEAR_HISTORY keeps it
	if (PRIVATE_DATA->last_unsafe != 0) {
		// a hold that only awaits the first safety information is no unsafe report, it keeps the saved state
		bool unsafe = PRIVATE_DATA->safety_awaited ? PRIVATE_DATA->saved_unsafe : PRIVATE_DATA->unsafe_now;
		append_line(text, size, &used, "#safety\t%s\t%ld\n", unsafe ? "unsafe" : "safe", (long)PRIVATE_DATA->last_unsafe);
	}
	for (int i = PRIVATE_DATA->history_count - 1; i >= 0; i--) {
		history_entry *entry = PRIVATE_DATA->history + i;
		// the configuration reader trims trailing whitespace, so no field is saved as a space; the repeat count and the priority are appended after the reason, which an older version reads as part of the reason, with the tabs turned into spaces
		append_line(text, size, &used, "%s\t%d\t%ld\t%ld\t%s\t%c\t%s\t%d\t%s\n", entry->task, entry->run, (long)entry->start, (long)entry->end, run_result_names[entry->result], entry->mark == ' ' ? '-' : entry->mark, entry->reason, entry->repeat, entry->priority);
	}
	return text;
}

static void restore_history(indigo_device *device, const char *text) {
	PRIVATE_DATA->history_count = 0;
	PRIVATE_DATA->urgent_done = PRIVATE_DATA->urgent_failed = 0;
	const char *line = text;
	while (line && *line) {
		const char *end = strchr(line, '\n');
		size_t length = end ? (size_t)(end - line) : strlen(line);
		char buffer[INDIGO_VALUE_SIZE + 256];
		if (length < sizeof(buffer)) {
			memcpy(buffer, line, length);
			buffer[length] = 0;
			char *fields[HISTORY_FIELDS];
			int count = 0;
			char *field = buffer;
			while (count < HISTORY_FIELDS) {
				fields[count++] = field;
				char *tab = count < HISTORY_FIELDS ? strchr(field, '\t') : NULL;
				if (tab == NULL) {
					break;
				}
				*tab = 0;
				field = tab + 1;
			}
			// trailing empty fields may have been trimmed, and an entry of an older version has no repeat count and priority
			if (count >= 3 && !strcmp(fields[0], "#urgent")) {
				int done = atoi(fields[1]), failed = atoi(fields[2]);
				PRIVATE_DATA->urgent_done = done < 0 ? 0 : done > MAX_URGENT_COUNT ? MAX_URGENT_COUNT : done;
				PRIVATE_DATA->urgent_failed = failed < 0 ? 0 : failed > MAX_URGENT_COUNT ? MAX_URGENT_COUNT : failed;
			} else if (count >= 3 && !strcmp(fields[0], "#safety")) {
				// the conditions while the server was down are unknown, an unsafe save counts as unsafe until now
				PRIVATE_DATA->saved_unsafe = !strcmp(fields[1], "unsafe");
				PRIVATE_DATA->last_unsafe = PRIVATE_DATA->saved_unsafe ? time(NULL) : (time_t)atol(fields[2]);
			} else if (count >= 5) {
				run_result result = RESULT_FAILED;
				for (int i = 0; i < (int)(sizeof(run_result_names) / sizeof(run_result_names[0])); i++) {
					if (!strcmp(fields[4], run_result_names[i])) {
						result = (run_result)i;
					}
				}
				char mark = count > 5 && (*fields[5] == 'H' || *fields[5] == 'U') ? *fields[5] : ' ';
				insert_history(device, fields[0], atoi(fields[1]), count > 7 ? atoi(fields[7]) : 0, count > 8 ? fields[8] : "", (time_t)atol(fields[2]), (time_t)atol(fields[3]), result, mark, count > 6 ? fields[6] : "");
			}
		}
		line = end ? end + 1 : NULL;
	}
	update_history_property(device);
}

// -------------------------------------------------------------------------------- Persistence

static void save_config(indigo_device *device) {
	if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		PRIVATE_DATA->save_due = indigo_monotonic_time() + SAVE_DELAY;
		return;
	}
	PRIVATE_DATA->save_due = 0;
	if (pthread_mutex_trylock(&DEVICE_CONTEXT->config_mutex) != 0) {
		PRIVATE_DATA->save_due = indigo_monotonic_time() + SAVE_DELAY;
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
	char *entries = history_text(device);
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

static void schedule_save(indigo_device *device) {
	PRIVATE_DATA->save_due = indigo_monotonic_time() + SAVE_DELAY;
}

// -------------------------------------------------------------------------------- Task properties

static void define_task_property(indigo_device *device, int slot) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	indigo_property *property = task->property;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	INDIGO_COPY_VALUE(property->label, task->header.name);
	indigo_set_text_item_value(property->items, task->text);
	property->state = INDIGO_OK_STATE;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	indigo_define_property(device, property, NULL);
}

static const char *task_priority_text(indigo_device *device, scheduler_task *task, char *text, size_t size) {
	static const char *hook_names[] = { "", "hook startup", "hook shutdown", "hook night start", "hook night end", "hook idle", "hook resume", "hook unsafe", "hook safe" };
	run_kind kind = hook_kind(device, task);
	if (kind != RUN_TASK) {
		return hook_names[kind];
	}
	if (task->header.priority_class == SCHEDULER_PRIORITY_HOOK) {
		return "hook";
	}
	if (is_urgent(task)) {
		return "urgent";
	}
	snprintf(text, size, "%s %d", indigo_scheduler_priority_name(task->header.priority_class), task->header.level);
	return text;
}

static void build_task_state_label(indigo_device *device, scheduler_task *task, char *label, size_t size) {
	bool hook = is_hook(device, task);
	const char *state = hook ? is_enabled(task) ? "HOOK" : "DISABLED" : task->script_error ? "SCRIPT ERROR" : is_unreachable(task) ? "UNREACHABLE" : !is_enabled(task) ? "DISABLED" : is_unplanned(task) ? "UNPLANNED" : task_state_names[task->state];
	// the reason column is filled only for an unreachable, unplanned or waiting task
	const char *reason = hook || task->script_error ? "" : is_unreachable(task) ? task->unreachable : !is_enabled(task) ? "" : is_unplanned(task) ? task->unplanned_reason : task->state == TASK_WAITING ? task->waiting_reason : "";
	char priority[48], runs[32] = "", retries[32] = "", duration[48] = "";
	const char *priority_text = task_priority_text(device, task, priority, sizeof(priority));
	if (!hook) {
		const char *source;
		snprintf(runs, sizeof(runs), "run %d/%d", task->runs, task->header.repeat);
		snprintf(retries, sizeof(retries), "retries left %d", task->header.retry - task->retries_used);
		int minutes = (task_duration(task, &source) + 59) / 60;
		snprintf(duration, sizeof(duration), "%dh%02d %s", minutes / 60, minutes % 60, source);
	}
	const char *columns[] = { task->header.name, state, priority_text, runs, retries, duration, reason };
	join_label(label, size, 7, columns);
}

static indigo_property_state task_light_state(indigo_device *device, scheduler_task *task) {
	if (task->script_error || (is_unreachable(task) && !is_hook(device, task))) {
		return INDIGO_ALERT_STATE;
	}
	if (!is_enabled(task) || is_hook(device, task)) {
		return INDIGO_IDLE_STATE;
	}
	switch (task->state) {
		case TASK_RUNNING:
			return INDIGO_BUSY_STATE;
		case TASK_DONE:
			return INDIGO_OK_STATE;
		case TASK_FAILED:
		case TASK_EXPIRED:
			return INDIGO_ALERT_STATE;
		default:
			return INDIGO_IDLE_STATE;
	}
}

// redefines the list only when its items or labels changed
static void update_task_state_property(indigo_device *device) {
	bool redefine = PRIVATE_DATA->task_state_count != PRIVATE_DATA->order_count;
	char (*labels)[INDIGO_VALUE_SIZE] = PRIVATE_DATA->label_buffer;
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		int slot = PRIVATE_DATA->order[i];
		build_task_state_label(device, PRIVATE_DATA->tasks + slot, labels[i], INDIGO_VALUE_SIZE);
		if (!redefine && (PRIVATE_DATA->task_state_slots[i] != slot || strcmp(PRIVATE_DATA->task_state_labels[i], labels[i]))) {
			redefine = true;
		}
	}
	if (redefine) {
		indigo_delete_property(device, TASK_STATE_PROPERTY, NULL);
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
			char name[INDIGO_NAME_SIZE];
			snprintf(name, sizeof(name), AGENT_SCHEDULER_TASK_STATE_ITEM_NAME, PRIVATE_DATA->order[i]);
			indigo_init_light_item(TASK_STATE_PROPERTY->items + i, name, labels[i], task_light_state(device, PRIVATE_DATA->tasks + PRIVATE_DATA->order[i]));
			strcpy(PRIVATE_DATA->task_state_labels[i], labels[i]);
			PRIVATE_DATA->task_state_slots[i] = PRIVATE_DATA->order[i];
		}
		TASK_STATE_PROPERTY->count = PRIVATE_DATA->order_count;
		PRIVATE_DATA->task_state_count = PRIVATE_DATA->order_count;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		indigo_define_property(device, TASK_STATE_PROPERTY, NULL);
	} else {
		bool changed = false;
		for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
			indigo_property_state state = task_light_state(device, PRIVATE_DATA->tasks + PRIVATE_DATA->order[i]);
			if (TASK_STATE_PROPERTY->items[i].light.value != state) {
				pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
				TASK_STATE_PROPERTY->items[i].light.value = state;
				pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
				changed = true;
			}
		}
		if (changed) {
			indigo_update_property(device, TASK_STATE_PROPERTY, NULL);
		}
	}
}

static void update_counters(indigo_device *device) {
	int done = 0, failed = 0;
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->order[i];
		if (task->state == TASK_DONE) {
			done++;
		} else if (task->state == TASK_FAILED || task->state == TASK_EXPIRED) {
			failed++;
		}
	}
	if (STATE_DONE_ITEM->number.value != done || STATE_FAILED_ITEM->number.value != failed || STATE_URGENT_DONE_ITEM->number.value != PRIVATE_DATA->urgent_done || STATE_URGENT_FAILED_ITEM->number.value != PRIVATE_DATA->urgent_failed || STATE_TOTAL_ITEM->number.value != PRIVATE_DATA->order_count) {
		STATE_DONE_ITEM->number.value = done;
		STATE_FAILED_ITEM->number.value = failed;
		STATE_URGENT_DONE_ITEM->number.value = PRIVATE_DATA->urgent_done;
		STATE_URGENT_FAILED_ITEM->number.value = PRIVATE_DATA->urgent_failed;
		STATE_TOTAL_ITEM->number.value = PRIVATE_DATA->order_count;
		indigo_update_property(device, STATE_PROPERTY, NULL);
	}
}

static void set_scheduler_state(indigo_device *device, indigo_property_state state, const char *message) {
	STATE_PROPERTY->state = state;
	indigo_update_property(device, STATE_PROPERTY, message);
}

static void update_current(indigo_device *device) {
	const char *current = PRIVATE_DATA->current >= 0 && PRIVATE_DATA->phase != RUN_IDLE ? PRIVATE_DATA->tasks[PRIVATE_DATA->current].header.name : "";
	if (strcmp(indigo_get_text_item_value(CURRENT_CURRENT_ITEM), current) || strcmp(indigo_get_text_item_value(CURRENT_REASON_ITEM), PRIVATE_DATA->reason)) {
		indigo_set_text_item_value(CURRENT_CURRENT_ITEM, current);
		indigo_set_text_item_value(CURRENT_REASON_ITEM, PRIVATE_DATA->reason);
		indigo_update_property(device, CURRENT_PROPERTY, NULL);
	}
}

static void refresh(indigo_device *device) {
	update_task_state_property(device);
	update_counters(device);
	update_current(device);
}

// -------------------------------------------------------------------------------- Task store

// the global altitude limits of the settings, applied by the sky checks of every task with @target
static void set_altitude_limits(indigo_device *device) {
	PRIVATE_DATA->sky.min_altitude = SETTINGS_MIN_ALTITUDE_ITEM->number.value;
	PRIVATE_DATA->sky.max_altitude = SETTINGS_MAX_ALTITUDE_ITEM->number.value;
}

// marks a task whose target can never stand within the altitude limits, told only when it becomes unreachable or its reason changes; a hook ignores the sky checks and is never marked
static void update_reachability(indigo_device *device, scheduler_task *task) {
	static const char *prefixes[] = { "", "", "the target ", "the target ", "the target is " };
	char reason[INDIGO_VALUE_SIZE] = "";
	scheduler_reachability reachability = is_hook(device, task) ? SCHEDULER_REACHABLE : indigo_scheduler_reachability(&PRIVATE_DATA->sky, &task->header, reason, sizeof(reason));
	if (strcmp(reason, task->unreachable)) {
		if (reachability != SCHEDULER_REACHABLE) {
			indigo_send_message(device, NULL, "Task '%s' can never run: %s%s", task->header.name, prefixes[reachability], reason);
		}
		INDIGO_COPY_VALUE(task->unreachable, reason);
		PRIVATE_DATA->dirty = true;
	}
}

// the target grid, the table of failing points and the reachability of a task
static void build_target(indigo_device *device, scheduler_task *task) {
	if (task->header.has_target && PRIVATE_DATA->sky.valid) {
		indigo_scheduler_target_build(&PRIVATE_DATA->sky, &task->header, &task->target);
	} else {
		task->target.valid = false;
	}
	indigo_scheduler_points_build(&PRIVATE_DATA->sky, &task->target, &task->header, &task->points);
	update_reachability(device, task);
	PRIVATE_DATA->plan_dirty = true;
}

static int create_task(indigo_device *device, const char *text, scheduler_header *header, bool stored) {
	int slot = -1;
	for (int i = 0; i < MAX_TASKS; i++) {
		if (!PRIVATE_DATA->tasks[i].used) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		return -1;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	indigo_property *property = task->property;
	memset(task, 0, sizeof(*task));
	task->property = property;
	task->used = true;
	task->stored = stored;
	task->text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
	task->header = *header;
	task->state = TASK_QUEUED;
	task->urgent_order = ++PRIVATE_DATA->urgent_counter;
	task->estimate_needed = true;
	build_target(device, task);
	PRIVATE_DATA->order[PRIVATE_DATA->order_count++] = slot;
	if (stored) {
		define_task_property(device, slot);
	}
	return slot;
}

static void remove_task(indigo_device *device, int slot) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	if (task->stored) {
		indigo_delete_property(device, task->property, NULL);
	}
	free(task->text);
	free(task->pending_text);
	indigo_property *property = task->property;
	memset(task, 0, sizeof(*task));
	task->property = property;
	int index = order_index(device, slot);
	if (index >= 0) {
		memmove(PRIVATE_DATA->order + index, PRIVATE_DATA->order + index + 1, (PRIVATE_DATA->order_count - index - 1) * sizeof(int));
		PRIVATE_DATA->order_count--;
	}
	if (PRIVATE_DATA->estimate_slot == slot) {
		PRIVATE_DATA->estimate_slot = -1;
	}
}

static void replace_text(indigo_device *device, int slot, const char *text, scheduler_header *header) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	bool renamed = strcmp(task->header.name, header->name) != 0;
	free(task->text);
	task->text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
	task->header = *header;
	// the measured and estimated durations belong to the old text
	task->measured = 0;
	task->estimated = false;
	task->estimate_needed = true;
	task->script_error = false;
	// an edited task that still cannot run is told again
	task->unreachable[0] = 0;
	// the new text waits for its estimate as QUEUED, its constraints are checked at the next selection
	if (task->state == TASK_WAITING) {
		task->state = TASK_QUEUED;
	}
	task->waiting_reason[0] = 0;
	// a result of the old text is ignored
	if (PRIVATE_DATA->estimate_slot == slot) {
		PRIVATE_DATA->estimate_slot = -1;
	}
	build_target(device, task);
	if (renamed) {
		indigo_delete_property(device, task->property, NULL);
		define_task_property(device, slot);
	} else {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		indigo_set_text_item_value(task->property->items, task->text);
		task->property->state = INDIGO_OK_STATE;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
		indigo_update_property(device, task->property, NULL);
	}
}

// -------------------------------------------------------------------------------- Sequencer owner

// removes the oldest scripts; called with the mutex locked
static void remove_owner_scripts(scheduler_observed *observed, int count) {
	observed->owner_script_count -= count;
	memmove(observed->owner_scripts, observed->owner_scripts + count, observed->owner_script_count);
	memmove(observed->owner_script_tokens, observed->owner_script_tokens + count, observed->owner_script_count * sizeof(int));
}

// SEQUENCER_OWNER names the scheduler and the configured agents as the Scripting Agent knows them; the solver counts only when one is configured
static bool owner_matches(indigo_device *device, char owner[OWNER_COUNT][INDIGO_NAME_SIZE]) {
	if (strcmp(owner[OWNER_NAME], device->name)) {
		return false;
	}
	for (int i = OWNER_IMAGER; i < OWNER_COUNT; i++) {
		agent_role role = owner_item_roles[i];
		if (role == ROLE_SOLVER && *agent_name(device, ROLE_SOLVER) == 0) {
			continue;
		}
		char expected[INDIGO_NAME_SIZE];
		scripting_view(device, agent_name(device, role), expected);
		if (strcmp(owner[i], expected)) {
			return false;
		}
	}
	return true;
}

static bool owner_is_current(indigo_device *device) {
	char owner[OWNER_COUNT][INDIGO_NAME_SIZE];
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	memcpy(owner, PRIVATE_DATA->observed.owner, sizeof(owner));
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	return owner_matches(device, owner);
}

// takes the sequencer for the scheduler with the configured agents, or releases it; a Scripting Agent with an older Sequencer.js ignores both
static void send_owner_script(indigo_device *device, bool take) {
	char script[8192];
	char *name = json_string(device->name);
	int token = ++PRIVATE_DATA->token;
	char view[INDIGO_NAME_SIZE];
	scripting_view(device, agent_name(device, ROLE_SCRIPTING), view);
	char *scripting = json_string(view);
	// the report follows the effect of the script on SEQUENCER_OWNER, both are published by the Scripting Agent in this order
	char report[1024];
	snprintf(report, sizeof(report), " indigo_define_text_property(%s, \"%s\", \"%s\", \"Scheduler result\", { TOKEN: \"%d\", RESULT: \"ok\", MESSAGE: \"\" }, { TOKEN: { label: \"Token\" }, RESULT: { label: \"Result\" }, MESSAGE: { label: \"Message\" }}, \"Ok\", \"RO\");", scripting, SCHEDULER_RESULT_PROPERTY, SCHEDULER_GROUP, token);
	free(scripting);
	if (take) {
		char *names[OWNER_COUNT] = { NULL };
		for (int i = OWNER_IMAGER; i < OWNER_COUNT; i++) {
			char view[INDIGO_NAME_SIZE];
			scripting_view(device, agent_name(device, owner_item_roles[i]), view);
			names[i] = json_string(view);
		}
		snprintf(script, sizeof(script), "if (typeof indigo_sequencer_take == \"function\") { indigo_sequencer_take({ name: %s, imager: %s, mount: %s, guider: %s, solver: %s }); }%s", name, names[OWNER_IMAGER], names[OWNER_MOUNT], names[OWNER_GUIDER], names[OWNER_SOLVER], report);
		for (int i = OWNER_IMAGER; i < OWNER_COUNT; i++) {
			free(names[i]);
		}
	} else {
		snprintf(script, sizeof(script), "if (typeof indigo_sequencer_release == \"function\") { indigo_sequencer_release(%s); }%s", name, report);
	}
	free(name);
	// recorded before it is sent, so that its effect always finds it; a script like the last one recorded adds nothing to match, it only extends that one to its token
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	char kind = take ? 'T' : 'R';
	pthread_mutex_lock(&observed->mutex);
	if (observed->owner_script_count == 0 || observed->owner_scripts[observed->owner_script_count - 1] != kind) {
		if (observed->owner_script_count == MAX_OWNER_SCRIPTS) {
			remove_owner_scripts(observed, 1);
		}
		observed->owner_scripts[observed->owner_script_count++] = kind;
	}
	observed->owner_script_tokens[observed->owner_script_count - 1] = token;
	pthread_mutex_unlock(&observed->mutex);
	PRIVATE_DATA->owner_sent = indigo_monotonic_time();
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "%s the sequencer of %s", take ? "Taking" : "Releasing", agent_name(device, ROLE_SCRIPTING));
	const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
	const char *values[] = { script };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
}

// the release at the end of a run; a release by hand lasts until the next START, the scheduler then releases nothing
static void release_owner(indigo_device *device) {
	if (PRIVATE_DATA->owner_held && !PRIVATE_DATA->owner_released) {
		pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
		bool present = PRIVATE_DATA->observed.scripting_present;
		pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
		if (present) {
			send_owner_script(device, false);
		}
	}
	PRIVATE_DATA->owner_held = false;
}

// -------------------------------------------------------------------------------- Running tasks

static void set_reason(indigo_device *device, const char *reason) {
	INDIGO_COPY_VALUE(PRIVATE_DATA->reason, reason ? reason : "");
	PRIVATE_DATA->reason_follows_plan = false;
}

static void apply_pending_edit(indigo_device *device, scheduler_task *task, int slot) {
	if (task->pending_text) {
		char *text = task->pending_text;
		task->pending_text = NULL;
		replace_text(device, slot, text, &task->pending_header);
		free(text);
	}
}

static void request_stop(indigo_device *device, indigo_property_state state, const char *text) {
	PRIVATE_DATA->stop_requested = true;
	PRIVATE_DATA->automatic_stop = false;
	PRIVATE_DATA->stop_state = state;
	INDIGO_COPY_VALUE(PRIVATE_DATA->stop_text, text);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

// -------------------------------------------------------------------------------- Observation data

// the Imager Agent as it is before the scheduler labels a run, so that all folders hang off the same base
static void capture_original(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	PRIVATE_DATA->original_valid = observed->imager_known;
	INDIGO_COPY_VALUE(PRIVATE_DATA->original_dir, observed->imager_dir);
	INDIGO_COPY_VALUE(PRIVATE_DATA->original_object, observed->imager_object);
	pthread_mutex_unlock(&observed->mutex);
}

// the characters the CCD driver keeps in a file name, anything else becomes an underscore
static void sanitize_folder(const char *name, char *folder, size_t size) {
	size_t length = 0;
	for (; *name && length < size - 1; name++) {
		unsigned char c = (unsigned char)*name;
		folder[length++] = isalnum(c) || strchr("-_. ()[]{}+=@#$%&!~^", c) ? (char)c : '_';
	}
	folder[length] = 0;
	if (!strcmp(folder, ".") || !strcmp(folder, "..")) {
		strcpy(folder, "_");
	}
}

// the folder of the task: the @folder key decides, the FOLDER setting gives every task its own folder named after it; a hook gets a folder only from @folder
static bool data_directory(indigo_device *device, scheduler_task *task, bool hook, char *directory, size_t size) {
	const char *name = task->header.name;
	if (task->header.folder_none) {
		return false;
	} else if (*task->header.folder) {
		name = task->header.folder;
	} else if (hook || !DATA_FOLDER_ITEM->sw.value) {
		return false;
	}
	const char *base = indigo_get_text_item_value(DATA_DIR_BASE_ITEM);
	if (*base == 0) {
		base = PRIVATE_DATA->original_dir;
	}
	char folder[SCHEDULER_TASK_NAME_SIZE];
	sanitize_folder(name, folder, sizeof(folder));
	size_t length = strlen(base);
	bool terminated = length == 0 || base[length - 1] == '/' || base[length - 1] == INDIGO_PATH_SEPATATOR;
	snprintf(directory, size, "%s%s%s%c", base, terminated ? "" : (char[]){ INDIGO_PATH_SEPATATOR, 0 }, folder, INDIGO_PATH_SEPATATOR);
	return true;
}

// a FITS string value is quoted, a quote inside it is doubled, the whole value is at most 58 characters long
static void fits_string(const char *text, char *value, size_t size) {
	size_t length = 0;
	value[length++] = '\'';
	for (; *text; text++) {
		size_t needed = *text == '\'' ? 2 : 1;
		if (length + needed > 57 || length + needed + 2 > size) {
			break;
		}
		while (needed--) {
			value[length++] = *text;
		}
	}
	value[length++] = '\'';
	value[length] = 0;
}

static void set_fits_header(indigo_device *device, const char *keyword, const char *value) {
	const char *items[] = { CCD_SET_FITS_HEADER_KEYWORD_ITEM_NAME, CCD_SET_FITS_HEADER_VALUE_ITEM_NAME };
	const char *values[] = { keyword, value };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_IMAGER), CCD_SET_FITS_HEADER_PROPERTY_NAME, 2, items, values);
}

// the data headers a task can set, the bit of each one is its index
static const struct {
	const char *keyword;
	size_t offset;
} data_headers[] = {
	{ "OBSERVER", offsetof(scheduler_header, observer) },
	{ "PI_NAME", offsetof(scheduler_header, pi) },
	{ "PROPID", offsetof(scheduler_header, project) }
};

// labels the data of a run with its task, before the script runs; nothing is applied when the Imager Agent is not known
// a hook may deselect the camera, which takes CCD_LOCAL_MODE from the Imager Agent and loses the restore, so a hook is not labelled; only its @folder sets the folder
static void apply_context(indigo_device *device, scheduler_task *task, int run_number) {
	bool hook = PRIVATE_DATA->kind != RUN_TASK;
	PRIVATE_DATA->context_applied = PRIVATE_DATA->context_fits = false;
	PRIVATE_DATA->context_headers = 0;
	if (!PRIVATE_DATA->original_valid) {
		capture_original(device);
	}
	if (!PRIVATE_DATA->original_valid) {
		return;
	}
	const char *items[2];
	const char *values[2];
	int count = 0;
	char directory[INDIGO_VALUE_SIZE];
	if (DATA_OBJECT_ITEM->sw.value && !hook) {
		items[count] = CCD_LOCAL_MODE_OBJECT_ITEM_NAME;
		values[count++] = task->header.name;
	}
	if (data_directory(device, task, hook, directory, sizeof(directory))) {
		items[count] = CCD_LOCAL_MODE_DIR_ITEM_NAME;
		values[count++] = directory;
	}
	if (count > 0) {
		indigo_change_text_property(agent_client, agent_name(device, ROLE_IMAGER), CCD_LOCAL_MODE_PROPERTY_NAME, count, items, values);
		PRIVATE_DATA->context_applied = true;
	}
	if (DATA_FITS_ITEM->sw.value && !hook) {
		char value[INDIGO_VALUE_SIZE];
		char night[32];
		fits_string(task->header.name, value, sizeof(value));
		set_fits_header(device, "SCHTASK", value);
		snprintf(value, sizeof(value), "%d", run_number);
		set_fits_header(device, "SCHRUN", value);
		indigo_timetoisolocal(time(NULL) - 12 * 3600, night, sizeof(night));
		night[10] = 0;
		fits_string(night, value, sizeof(value));
		set_fits_header(device, "SCHNIGHT", value);
		for (int i = 0; i < 3; i++) {
			const char *text = (const char *)&task->header + data_headers[i].offset;
			if (*text) {
				fits_string(text, value, sizeof(value));
				set_fits_header(device, data_headers[i].keyword, value);
				PRIVATE_DATA->context_headers |= 1 << i;
			}
		}
		PRIVATE_DATA->context_applied = PRIVATE_DATA->context_fits = true;
	}
}

// puts the Imager Agent back as it was found, after a run of any outcome
static void restore_context(indigo_device *device) {
	if (!PRIVATE_DATA->context_applied) {
		return;
	}
	PRIVATE_DATA->context_applied = false;
	const char *items[] = { CCD_LOCAL_MODE_DIR_ITEM_NAME, CCD_LOCAL_MODE_OBJECT_ITEM_NAME };
	const char *values[] = { PRIVATE_DATA->original_dir, PRIVATE_DATA->original_object };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_IMAGER), CCD_LOCAL_MODE_PROPERTY_NAME, 2, items, values);
	if (PRIVATE_DATA->context_fits) {
		static const char *keywords[] = { "SCHTASK", "SCHRUN", "SCHNIGHT" };
		for (int i = 0; i < 3; i++) {
			indigo_change_text_property_1(agent_client, agent_name(device, ROLE_IMAGER), CCD_REMOVE_FITS_HEADERS_PROPERTY_NAME, CCD_REMOVE_FITS_HEADER_KEYWORD_ITEM_NAME, "%s", keywords[i]);
		}
		for (int i = 0; i < 3; i++) {
			if (PRIVATE_DATA->context_headers & (1 << i)) {
				indigo_change_text_property_1(agent_client, agent_name(device, ROLE_IMAGER), CCD_REMOVE_FITS_HEADERS_PROPERTY_NAME, CCD_REMOVE_FITS_HEADER_KEYWORD_ITEM_NAME, "%s", data_headers[i].keyword);
			}
		}
		PRIVATE_DATA->context_headers = 0;
		PRIVATE_DATA->context_fits = false;
	}
	// a stopped scheduler takes the Imager Agent as it is the next time
	if (!PRIVATE_DATA->started) {
		PRIVATE_DATA->original_valid = false;
	}
}

static void stop_scheduler(indigo_device *device, indigo_property_state state, const char *message) {
	release_owner(device);
	PRIVATE_DATA->started = false;
	if (!PRIVATE_DATA->context_applied) {
		PRIVATE_DATA->original_valid = false;
	}
	PRIVATE_DATA->stop_requested = false;
	PRIVATE_DATA->startup_pending = false;
	PRIVATE_DATA->shutdown_ran = false;
	// last_unsafe stays, a later START waits again if needed
	PRIVATE_DATA->hold = HOLD_NONE;
	// the last reason stays, a stopped scheduler does not follow the plan
	PRIVATE_DATA->reason_follows_plan = false;
	set_scheduler_state(device, state, message);
}

// a run or hook that ends RUN_END_TOLERANCE or more before or after its planned end changes the plan, which is computed anew from its end; one that ends on time keeps it
static void check_run_end(indigo_device *device, scheduler_task *task, time_t now) {
	time_t planned = PRIVATE_DATA->run_start + task_duration(task, NULL);
	if (labs((long)(now - planned)) >= RUN_END_TOLERANCE) {
		PRIVATE_DATA->plan_changed = true;
	}
}

// a hook runs outside the state machine of its task
static void finish_hook(indigo_device *device, run_result result, const char *message) {
	int slot = PRIVATE_DATA->current;
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	run_kind kind = PRIVATE_DATA->kind;
	check_run_end(device, task, time(NULL));
	restore_context(device);
	add_history(device, task, result, message);
	PRIVATE_DATA->phase = RUN_IDLE;
	PRIVATE_DATA->current = -1;
	PRIVATE_DATA->kind = RUN_TASK;
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = true;
	if (result == RESULT_UNSAFE) {
		indigo_send_message(device, NULL, "Hook '%s' aborted by unsafe conditions", task->header.name);
	} else if (result != RESULT_SUCCEEDED) {
		indigo_send_message(device, NULL, "Hook '%s' %s%s%s", task->header.name, run_result_names[result], message && *message ? ": " : "", message ? message : "");
	} else {
		indigo_send_message(device, NULL, "Hook '%s' completed", task->header.name);
	}
	switch (kind) {
		case RUN_STARTUP_HOOK:
			if (result == RESULT_UNSAFE) {
				// interrupted by the unsafe hold, the startup hook runs again after it
				PRIVATE_DATA->startup_pending = true;
			} else if (result != RESULT_SUCCEEDED && !PRIVATE_DATA->stop_requested) {
				// an ABORT during the startup hook already requested the stop, which runs the shutdown hook
				stop_scheduler(device, INDIGO_ALERT_STATE, "The startup hook failed, the scheduler stopped");
			}
			break;
		case RUN_SHUTDOWN_HOOK:
			if (PRIVATE_DATA->stop_requested) {
				stop_scheduler(device, result == RESULT_SUCCEEDED ? PRIVATE_DATA->stop_state : INDIGO_ALERT_STATE, PRIVATE_DATA->stop_text);
			} else {
				// START during the shutdown hook continues scheduling, after the startup hook prepares again
				PRIVATE_DATA->shutdown_ran = false;
				PRIVATE_DATA->startup_pending = *indigo_get_text_item_value(HOOKS_STARTUP_ITEM) != 0;
			}
			break;
		case RUN_IDLE_HOOK:
			PRIVATE_DATA->idle_hook_done = true;
			break;
		case RUN_NIGHT_START_HOOK:
		case RUN_RESUME_HOOK:
		case RUN_SAFE_HOOK:
			if (result == RESULT_SUCCEEDED) {
				PRIVATE_DATA->standby = false;
			} else if (result != RESULT_UNSAFE && !PRIVATE_DATA->stop_requested) {
				// the equipment is half prepared, the shutdown hook puts it away; an unsafe hold leaves the standby as it is, the safe or resume hook prepares later
				request_stop(device, INDIGO_ALERT_STATE, kind == RUN_NIGHT_START_HOOK ? "The night start hook failed, the scheduler stopped" : kind == RUN_RESUME_HOOK ? "The resume hook failed, the scheduler stopped" : "The safe hook failed, the scheduler stopped");
			}
			break;
		case RUN_UNSAFE_HOOK:
			if (result == RESULT_FAILED && !PRIVATE_DATA->stop_requested) {
				request_stop(device, INDIGO_ALERT_STATE, "The unsafe hook failed, the scheduler stopped");
			}
			break;
		case RUN_NIGHT_END_HOOK:
		case RUN_TASK:
			break;
	}
	// a hook interrupted by the unsafe hold ends no chain, a following hook naming the same task runs again
	PRIVATE_DATA->chain_slot = result == RESULT_UNSAFE ? -1 : slot;
	PRIVATE_DATA->chain_ok = result == RESULT_SUCCEEDED;
	apply_pending_edit(device, task, slot);
	schedule_save(device);
}

// a one-off urgent task that ends leaves the task list, its outcome is counted apart
static void count_urgent(indigo_device *device, bool success) {
	if (success) {
		if (PRIVATE_DATA->urgent_done < MAX_URGENT_COUNT) {
			PRIVATE_DATA->urgent_done++;
		}
	} else if (PRIVATE_DATA->urgent_failed < MAX_URGENT_COUNT) {
		PRIVATE_DATA->urgent_failed++;
	}
}

static void finish_task(indigo_device *device, bool success, const char *message) {
	if (PRIVATE_DATA->kind != RUN_TASK) {
		finish_hook(device, success ? RESULT_SUCCEEDED : RESULT_FAILED, message);
		return;
	}
	int slot = PRIVATE_DATA->current;
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	time_t now = time(NULL);
	check_run_end(device, task, now);
	restore_context(device);
	add_history(device, task, success ? RESULT_SUCCEEDED : RESULT_FAILED, message);
	if (success) {
		task->runs++;
		// the real duration includes what the estimate cannot know: flips, focusing retries, downloads
		task->measured = (int)(now - PRIVATE_DATA->run_start);
		if (task->runs >= task->header.repeat) {
			task->state = TASK_DONE;
			indigo_send_message(device, NULL, "Task '%s' completed", task->header.name);
		} else {
			task->state = TASK_REPEAT;
			task->delay_until = now + task->header.repeat_every * 60;
			indigo_send_message(device, NULL, "Task '%s' completed run %d of %d", task->header.name, task->runs, task->header.repeat);
		}
	} else if (task->retries_used < task->header.retry) {
		task->retries_used++;
		task->state = TASK_RETRY;
		task->delay_until = now + task->header.retry_after * 60;
		indigo_send_message(device, NULL, "Task '%s' failed%s%s, it will be retried", task->header.name, message && *message ? ": " : "", message ? message : "");
	} else {
		task->state = TASK_FAILED;
		indigo_send_message(device, NULL, "Task '%s' failed%s%s", task->header.name, message && *message ? ": " : "", message ? message : "");
	}
	PRIVATE_DATA->phase = RUN_IDLE;
	PRIVATE_DATA->current = -1;
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = true;
	if (!task->stored) {
		count_urgent(device, success);
		remove_task(device, slot);
	} else {
		apply_pending_edit(device, task, slot);
	}
	schedule_save(device);
}

static void finish_stop(indigo_device *device) {
	int slot = PRIVATE_DATA->current;
	if (slot < 0) {
		PRIVATE_DATA->phase = RUN_IDLE;
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	if (PRIVATE_DATA->stop == STOP_FAILURE) {
		// the sequence the failed body had started was aborted, the failure follows the retry rules
		finish_task(device, false, PRIVATE_DATA->stop_message);
		return;
	}
	if (PRIVATE_DATA->kind != RUN_TASK) {
		if (PRIVATE_DATA->stop == STOP_UNSAFE) {
			finish_hook(device, RESULT_UNSAFE, "unsafe conditions");
			return;
		}
		bool deleted = PRIVATE_DATA->stop == STOP_DELETE;
		finish_hook(device, RESULT_ABORTED, deleted ? "deleted" : "");
		if (deleted) {
			remove_task(device, slot);
		}
		return;
	}
	restore_context(device);
	PRIVATE_DATA->phase = RUN_IDLE;
	PRIVATE_DATA->current = -1;
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	switch (PRIVATE_DATA->stop) {
		case STOP_DELETE:
			add_history(device, task, RESULT_ABORTED, "deleted");
			indigo_send_message(device, NULL, "Task '%s' aborted and deleted", task->header.name);
			remove_task(device, slot);
			break;
		case STOP_PREEMPT:
			add_history(device, task, RESULT_PREEMPTED, PRIVATE_DATA->stop_message);
			if (task->header.preempted_fail) {
				task->state = TASK_FAILED;
				indigo_send_message(device, NULL, "Task '%s' preempted by an urgent task and failed", task->header.name);
			} else {
				task->state = TASK_RETRY;
				task->delay_until = time(NULL) + task->header.retry_after * 60;
				indigo_send_message(device, NULL, "Task '%s' preempted by an urgent task, it will be retried", task->header.name);
			}
			break;
		case STOP_ABORT:
			add_history(device, task, RESULT_ABORTED, PRIVATE_DATA->stop_message);
			task->state = TASK_RETRY;
			task->delay_until = 0;
			indigo_send_message(device, NULL, "Task '%s' aborted", task->header.name);
			break;
		case STOP_UNSAFE:
			// @preempted applies as after a preemption, but a retried task uses no retry and waits for no retry delay
			add_history(device, task, RESULT_UNSAFE, "unsafe conditions");
			if (task->header.preempted_fail) {
				task->state = TASK_FAILED;
				indigo_send_message(device, NULL, "Task '%s' aborted by unsafe conditions and failed", task->header.name);
			} else {
				task->state = TASK_RETRY;
				task->delay_until = 0;
				indigo_send_message(device, NULL, "Task '%s' aborted by unsafe conditions, it will be retried", task->header.name);
			}
			break;
		case STOP_FAILURE:
			break;
	}
	if (task->used) {
		// a one-off urgent task retried after the unsafe hold stays in the list and runs after it
		if (!task->stored && PRIVATE_DATA->stop == STOP_UNSAFE && task->state == TASK_FAILED) {
			count_urgent(device, false);
			remove_task(device, slot);
		} else if (!task->stored && PRIVATE_DATA->stop != STOP_UNSAFE) {
			remove_task(device, slot);
		} else {
			apply_pending_edit(device, task, slot);
		}
	}
	schedule_save(device);
}

// the abort requests are sent from the handler without holding any lock of the agent
static void send_abort(indigo_device *device) {
	indigo_change_switch_property_1(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
	indigo_change_switch_property_1(agent_client, agent_name(device, ROLE_GUIDER), AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
}

static void begin_stop(indigo_device *device, stop_reason reason) {
	if (PRIVATE_DATA->phase == RUN_STARTING) {
		// the Busy update of the sequence may still be queued in the Scripting Agent
		pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
		PRIVATE_DATA->stop_waits_for_start = PRIVATE_DATA->observed.busy_events == PRIVATE_DATA->busy_baseline;
		pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	} else {
		PRIVATE_DATA->stop_waits_for_start = false;
	}
	PRIVATE_DATA->stop = reason;
	PRIVATE_DATA->phase = RUN_STOPPING;
	PRIVATE_DATA->deadline = indigo_monotonic_time() + SETTINGS_STOP_TIMEOUT_ITEM->number.value;
	set_reason(device, "stopping the running sequence");
	send_abort(device);
}

static void start_task(indigo_device *device, int slot, run_kind kind) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	int token = ++PRIVATE_DATA->token;
	char *script = wrapper_script(device, task, token, false);
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	PRIVATE_DATA->busy_baseline = PRIVATE_DATA->observed.busy_events;
	PRIVATE_DATA->finish_baseline = PRIVATE_DATA->observed.finish_events;
	PRIVATE_DATA->observed.failure_message[0] = 0;
	PRIVATE_DATA->observed.run_token = token;
	PRIVATE_DATA->observed.run_received = false;
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	PRIVATE_DATA->result_received = false;
	PRIVATE_DATA->current = slot;
	PRIVATE_DATA->kind = kind;
	PRIVATE_DATA->run_start = time(NULL);
	PRIVATE_DATA->run_number = kind == RUN_TASK ? task->runs + 1 : 1;
	apply_context(device, task, PRIVATE_DATA->run_number);
	PRIVATE_DATA->phase = RUN_STARTING;
	PRIVATE_DATA->deadline = indigo_monotonic_time() + SETTINGS_START_TIMEOUT_ITEM->number.value;
	PRIVATE_DATA->plan_dirty = true;
	set_reason(device, "");
	if (kind == RUN_TASK) {
		task->state = TASK_RUNNING;
		PRIVATE_DATA->idle_since = 0;
		PRIVATE_DATA->idle_hook_done = false;
		PRIVATE_DATA->idle_hook_reported = false;
		// a task start ends the standby, after the resume hook when there is one
		PRIVATE_DATA->standby = false;
		PRIVATE_DATA->chain_slot = -1;
		indigo_send_message(device, NULL, "Starting task '%s'", task->header.name);
	} else {
		if (kind == RUN_IDLE_HOOK || kind == RUN_NIGHT_END_HOOK) {
			PRIVATE_DATA->standby = true;
		}
		if (kind == RUN_NIGHT_START_HOOK || kind == RUN_NIGHT_END_HOOK) {
			// the night hooks begin a new idle period
			PRIVATE_DATA->idle_since = 0;
			PRIVATE_DATA->idle_hook_done = false;
			PRIVATE_DATA->idle_hook_reported = false;
		}
		indigo_send_message(device, NULL, "Starting hook '%s'", task->header.name);
	}
	refresh(device);
	// the Scripting Agent runs the scripts in the order they are sent, the take comes before the task when the tick has not sent it yet
	if (PRIVATE_DATA->started && !PRIVATE_DATA->owner_released && !owner_is_current(device)) {
		send_owner_script(device, true);
	}
	const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
	const char *values[] = { script };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
	free(script);
}

static void load_library(indigo_device *device) {
	PRIVATE_DATA->library_sent = indigo_monotonic_time();
	INDIGO_DRIVER_LOG(DRIVER_NAME, "Loading Sequencer.js into %s", agent_name(device, ROLE_SCRIPTING));
	const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
	const char *values[] = { sequencer_js };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
}

// -------------------------------------------------------------------------------- Selection

// a VISIBILITY plan is kept from one plan to the next while nothing changes, see process()
static bool visibility_plan_kept(indigo_device *device) {
	return STRATEGY_VISIBILITY_ITEM->sw.value && PRIVATE_DATA->visibility_count > 0;
}

static void refresh_sky(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool known = observed->site_known;
	double latitude = observed->latitude, longitude = observed->longitude, elevation = observed->elevation;
	pthread_mutex_unlock(&observed->mutex);
	scheduler_sky_grid *sky = &PRIVATE_DATA->sky;
	if (!known) {
		if (sky->valid) {
			sky->valid = false;
			for (int i = 0; i < MAX_TASKS; i++) {
				PRIVATE_DATA->tasks[i].target.valid = false;
				PRIVATE_DATA->tasks[i].points.valid = false;
			}
			PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		}
		return;
	}
	if (sky->valid && sky->latitude == latitude && sky->longitude == longitude && sky->elevation == elevation && now - sky->start < SKY_REFRESH_INTERVAL) {
		return;
	}
	// a new site changes the plan; the hourly rebuild only moves the grid, so it keeps a VISIBILITY plan, see process()
	bool moved = !sky->valid || sky->latitude != latitude || sky->longitude != longitude || sky->elevation != elevation;
	bool plan_dirty = PRIVATE_DATA->plan_dirty;
	indigo_scheduler_sky_build(sky, now, latitude, longitude, elevation);
	set_altitude_limits(device);
	for (int i = 0; i < MAX_TASKS; i++) {
		if (PRIVATE_DATA->tasks[i].used) {
			build_target(device, PRIVATE_DATA->tasks + i);
		}
	}
	if (!moved && visibility_plan_kept(device)) {
		PRIVATE_DATA->plan_dirty = plan_dirty;
	}
	if (moved) {
		PRIVATE_DATA->plan_changed = true;
	}
}

// the task can run from now for its duration; later tells whether the sky constraints hold now and fail only later in the run
static bool eligible_now(indigo_device *device, scheduler_task *task, time_t now, const char **reason, bool *later) {
	int duration = task_duration(task, NULL);
	return indigo_scheduler_points_check(&PRIVATE_DATA->sky, &task->points, &task->header, now, now + duration, reason, later);
}

static double score(indigo_device *device, scheduler_task *task, time_t now) {
	return indigo_scheduler_score(&PRIVATE_DATA->sky, &task->target, &task->points, &task->header, now, SETTINGS_SETTING_WEIGHT_ITEM->number.value, SETTINGS_ALTITUDE_WEIGHT_ITEM->number.value);
}

// a task waits for its estimate, which also finds script errors before the first run
static bool estimate_pending(indigo_device *device, int slot) {
	return PRIVATE_DATA->tasks[slot].estimate_needed || PRIVATE_DATA->estimate_slot == slot;
}

// updates delays and expiry of all tasks
static void update_task_states(indigo_device *device, time_t now) {
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		int slot = PRIVATE_DATA->order[i];
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		if (is_hook(device, task)) {
			continue;
		}
		if ((task->state == TASK_RETRY || task->state == TASK_REPEAT) && now >= task->delay_until) {
			task->state = TASK_QUEUED;
			task->urgent_order = ++PRIVATE_DATA->urgent_counter;
			PRIVATE_DATA->plan_dirty = true;
		}
		if (task->state != TASK_RUNNING && !is_terminal_state(task->state) && indigo_scheduler_window_expired(&task->header, now)) {
			task->state = TASK_EXPIRED;
			PRIVATE_DATA->plan_dirty = true;
			indigo_send_message(device, NULL, "Task '%s' expired", task->header.name);
			schedule_save(device);
			if (!task->stored) {
				count_urgent(device, false);
				remove_task(device, slot);
				i--;
			}
		}
	}
}

// selects the eligible urgent task submitted first, -1 if none
static int select_urgent(indigo_device *device, time_t now) {
	int best = -1;
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		int slot = PRIVATE_DATA->order[i];
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		const char *reason;
		bool later;
		if (is_urgent(task) && !is_hook(device, task) && !task->script_error && !is_unreachable(task) && !estimate_pending(device, slot) && is_selectable_state(task->state) && is_enabled(task) && eligible_now(device, task, now, &reason, &later)) {
			if (best < 0 || task->urgent_order < PRIVATE_DATA->tasks[best].urgent_order) {
				best = slot;
			}
		}
	}
	return best;
}

// selects the task to run now, -1 if none; keeps why each task waits and publishes why nothing can run
static int select_task(indigo_device *device, time_t now) {
	int best = select_urgent(device, now);
	double best_score = 0;
	bool estimating = false, waiting = false;
	// the eligible tasks without urgency, by slot, which may start when the VISIBILITY plan names them
	bool candidates[MAX_TASKS] = { false };
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		int slot = PRIVATE_DATA->order[i];
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		if (!is_selectable_state(task->state) || !is_enabled(task) || task->script_error || is_unreachable(task) || is_hook(device, task)) {
			continue;
		}
		const char *reason = NULL;
		bool later = false;
		if (estimate_pending(device, slot)) {
			estimating = true;
			PRIVATE_DATA->dirty = true;
			continue;
		}
		if (!eligible_now(device, task, now, &reason, &later)) {
			// the task list shows the change at the next refresh
			task->state = TASK_WAITING;
			snprintf(task->waiting_reason, sizeof(task->waiting_reason), "%s%s", reason, later ? " before the end of the run" : "");
			waiting = true;
			continue;
		}
		task->state = TASK_QUEUED;
		task->waiting_reason[0] = 0;
		if (best >= 0 && is_urgent(PRIVATE_DATA->tasks + best)) {
			continue;
		}
		candidates[slot] = true;
		double value = score(device, task, now);
		if (best < 0 || value > best_score) {
			best = slot;
			best_score = value;
		}
	}
	// a task still waiting for its estimate may outrank the best one, only an urgent task starts before the estimates are known
	if (estimating && best >= 0 && !is_urgent(PRIVATE_DATA->tasks + best)) {
		best = -1;
	}
	// VISIBILITY starts the plan's first run at its planned time; urgent tasks never wait for it
	if (best >= 0 && !is_urgent(PRIVATE_DATA->tasks + best) && STRATEGY_VISIBILITY_ITEM->sw.value) {
		best = select_planned(device, now, candidates, best);
		if (best < 0) {
			// the reason names the planned run
			return -1;
		}
	}
	if (best >= 0) {
		set_reason(device, "");
		return best;
	}
	if (PRIVATE_DATA->order_count == 0) {
		set_reason(device, "no tasks");
	} else if (estimating) {
		set_reason(device, "estimating the task duration");
	} else if (waiting) {
		// the tasks wait for their constraints, their reasons are in the task list; the plan made with the latest changes names the next run
		if (PRIVATE_DATA->plan_dirty) {
			update_plan(device, now);
			PRIVATE_DATA->plan_dirty = false;
			PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
		}
		set_next_run_reason(device);
	} else {
		set_reason(device, "no task is ready");
	}
	return -1;
}

// an empty list keeps the scheduler running, ready for urgent tasks
static bool all_tasks_finished(indigo_device *device) {
	if (PRIVATE_DATA->order_count == 0) {
		return false;
	}
	bool any = false;
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->order[i];
		if (is_hook(device, task)) {
			continue;
		}
		any = true;
		if (is_enabled(task) && !is_terminal_state(task->state) && !task->script_error && !is_unreachable(task)) {
			return false;
		}
	}
	return any;
}

// -------------------------------------------------------------------------------- State machine

static void process_starting(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool result = observed->run_received;
	bool result_ok = observed->run_ok;
	char message[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(message, observed->run_message);
	bool started = observed->busy_events != PRIVATE_DATA->busy_baseline;
	pthread_mutex_unlock(&observed->mutex);
	if (result) {
		PRIVATE_DATA->result_received = true;
		if (!result_ok) {
			if (started) {
				// the body threw after starting its sequence, which must not keep running unowned
				INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, message);
				begin_stop(device, STOP_FAILURE);
			} else {
				finish_task(device, false, message);
			}
			return;
		}
	}
	if (PRIVATE_DATA->result_received && started) {
		PRIVATE_DATA->phase = RUN_RUNNING;
		return;
	}
	if (indigo_monotonic_time() > PRIVATE_DATA->deadline) {
		if (started) {
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "no result from the Scripting Agent");
			begin_stop(device, STOP_FAILURE);
		} else {
			finish_task(device, false, PRIVATE_DATA->result_received ? "the sequence was not started" : "no result from the Scripting Agent");
		}
	}
}

static void process_running(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool finished = observed->finish_events != PRIVATE_DATA->finish_baseline;
	bool success = observed->finish_state == INDIGO_OK_STATE;
	bool present = observed->scripting_present && observed->sequencer_present;
	char message[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(message, observed->finish_message);
	pthread_mutex_unlock(&observed->mutex);
	if (finished) {
		finish_task(device, success, message);
		return;
	}
	if (!present) {
		finish_task(device, false, "the Scripting Agent or Sequencer.js disappeared");
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->current;
	if (PRIVATE_DATA->kind == RUN_TASK && !is_urgent(task) && (PRIVATE_DATA->dirty || indigo_monotonic_time() >= PRIVATE_DATA->next_check)) {
		PRIVATE_DATA->dirty = false;
		PRIVATE_DATA->next_check = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
		int urgent = PRIVATE_DATA->started && !PRIVATE_DATA->stop_requested ? select_urgent(device, now) : -1;
		if (urgent >= 0) {
			snprintf(PRIVATE_DATA->stop_message, sizeof(PRIVATE_DATA->stop_message), "by %s", PRIVATE_DATA->tasks[urgent].header.name);
			begin_stop(device, STOP_PREEMPT);
		}
	}
}

static void process_stopping(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool started = observed->busy_events != PRIVATE_DATA->busy_baseline;
	bool finished = observed->finish_events != PRIVATE_DATA->finish_baseline;
	bool result = observed->run_received;
	bool sequence_idle = observed->sequence_state != INDIGO_BUSY_STATE;
	bool agents_idle = observed->agents_busy == 0;
	pthread_mutex_unlock(&observed->mutex);
	if (PRIVATE_DATA->current >= 0) {
		if (started) {
			// the state of the sequence may be stale, its end is counted
			sequence_idle = finished;
		} else if (PRIVATE_DATA->stop_waits_for_start && !result) {
			// the body has not reported yet, its sequence may still start
			sequence_idle = false;
		}
	}
	if (sequence_idle && agents_idle) {
		finish_stop(device);
		return;
	}
	if (indigo_monotonic_time() > PRIVATE_DATA->deadline) {
		if (PRIVATE_DATA->stop != STOP_FAILURE) {
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "did not stop in time");
		}
		finish_stop(device);
		// another task or hook cannot start while the old sequence runs
		stop_scheduler(device, INDIGO_ALERT_STATE, "The sequence or an agent did not stop in time, the scheduler stopped");
	}
}

// the slot of a configured hook, -1 if it is not set, names no task or names a disabled task
static int hook_slot(indigo_device *device, indigo_item *item) {
	const char *name = indigo_get_text_item_value(item);
	int slot = *name ? find_task(device, name) : -1;
	return slot >= 0 && is_enabled(PRIVATE_DATA->tasks + slot) ? slot : -1;
}

// tells why a configured hook has no task to run
static void send_hook_notice(indigo_device *device, const char *role, indigo_item *item) {
	const char *name = indigo_get_text_item_value(item);
	if (find_task(device, name) < 0) {
		indigo_send_message(device, NULL, "The %s hook '%s' names no task", role, name);
	} else {
		indigo_send_message(device, NULL, "The %s hook '%s' is disabled, skipped", role, name);
	}
}

// -------------------------------------------------------------------------------- Night hooks

static double night_limit(indigo_device *device) {
	if (NIGHT_CIVIL_ITEM->sw.value) {
		return -6;
	}
	if (NIGHT_ASTRONOMICAL_ITEM->sw.value) {
		return -18;
	}
	return -12;
}

static bool night_hooks_named(indigo_device *device) {
	return *indigo_get_text_item_value(HOOKS_NIGHT_START_ITEM) || *indigo_get_text_item_value(HOOKS_NIGHT_END_ITEM);
}

// the nights follow the site, the night limit and the offsets, and are computed again every hour
static void refresh_nights(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool known = observed->site_known;
	double latitude = observed->latitude, longitude = observed->longitude, elevation = observed->elevation;
	pthread_mutex_unlock(&observed->mutex);
	scheduler_nights *nights = &PRIVATE_DATA->nights;
	if (!known) {
		if (nights->valid) {
			nights->valid = false;
			PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		}
		return;
	}
	double limit = night_limit(device);
	int start_offset = (int)SETTINGS_NIGHT_START_OFFSET_ITEM->number.value, end_offset = (int)SETTINGS_NIGHT_END_OFFSET_ITEM->number.value;
	// a new site, limit or offset changes the plan; the hourly rebuild only moves the time, so it keeps a VISIBILITY plan, see process()
	bool changed = indigo_scheduler_nights_changed(nights, latitude, longitude, elevation, limit, start_offset, end_offset);
	if (!changed && now - nights->built < SKY_REFRESH_INTERVAL) {
		return;
	}
	indigo_scheduler_nights_build(nights, now, latitude, longitude, elevation, limit, start_offset, end_offset);
	if (changed || !visibility_plan_kept(device)) {
		PRIVATE_DATA->plan_dirty = true;
		PRIVATE_DATA->plan_changed = PRIVATE_DATA->plan_changed || changed;
	}
}

// tells once when the coming day has no night or the night does not end, on START and when it changes
static void night_notice_check(indigo_device *device, time_t now) {
	if (!night_hooks_named(device)) {
		// the notice is given when a night hook is named later
		PRIVATE_DATA->notice = NIGHT_NOTICE_NONE;
		return;
	}
	const scheduler_night *night = indigo_scheduler_night_next(&PRIVATE_DATA->nights, now);
	night_notice notice = NIGHT_NOTICE_OK;
	if (night == NULL || night->start >= now + NIGHT_NOTICE_HORIZON) {
		notice = NIGHT_NOTICE_NO_NIGHT;
	} else if (!night->end_known) {
		notice = NIGHT_NOTICE_ENDLESS;
	}
	if (notice != PRIVATE_DATA->notice) {
		if (notice == NIGHT_NOTICE_NO_NIGHT) {
			indigo_send_message(device, NULL, "The Sun does not go below the night limit within a day, the night hooks do not run");
		} else if (notice == NIGHT_NOTICE_ENDLESS) {
			indigo_send_message(device, NULL, "The Sun does not rise above the night limit, the night does not end");
		}
	}
	PRIVATE_DATA->notice = notice;
}

// runs the hook of a night boundary; false when the item is empty or names no task, or when its task has just run
static bool start_night_hook(indigo_device *device, indigo_item *item, run_kind kind) {
	const char *name = indigo_get_text_item_value(item);
	if (*name == 0) {
		return false;
	}
	int slot = hook_slot(device, item);
	if (slot < 0) {
		send_hook_notice(device, kind == RUN_NIGHT_START_HOOK ? "night start" : kind == RUN_NIGHT_END_HOOK ? "night end" : "resume", item);
		return false;
	}
	if (slot == PRIVATE_DATA->chain_slot) {
		// the task has just run as the previous hook, it runs once
		if (PRIVATE_DATA->chain_ok && (kind == RUN_NIGHT_START_HOOK || kind == RUN_RESUME_HOOK)) {
			PRIVATE_DATA->standby = false;
		} else if (kind == RUN_NIGHT_END_HOOK) {
			PRIVATE_DATA->standby = true;
		}
		return false;
	}
	start_task(device, slot, kind);
	return true;
}

// handles the night boundaries at a decision; true when a hook was started
static bool process_night(indigo_device *device, time_t now, int slot) {
	if (!PRIVATE_DATA->nights.valid) {
		return false;
	}
	// whether the night has work comes from the plan, which must include the latest changes
	if (PRIVATE_DATA->plan_dirty) {
		update_plan(device, now);
		PRIVATE_DATA->plan_dirty = false;
		PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	}
	night_notice_check(device, now);
	// at most an end and a start can be due at one decision
	for (int i = 0; i < 3; i++) {
		const scheduler_night *night = indigo_scheduler_night_at(&PRIVATE_DATA->nights, now);
		bool has_work = slot >= 0 || (night != NULL && PRIVATE_DATA->plan_first_run > 0 && PRIVATE_DATA->plan_first_run < night->end);
		scheduler_night_action action = indigo_scheduler_night_decide(&PRIVATE_DATA->night_state, &PRIVATE_DATA->nights, now, has_work);
		switch (action) {
			case SCHEDULER_NIGHT_NONE:
				return false;
			case SCHEDULER_NIGHT_SKIP:
				if (night_hooks_named(device)) {
					indigo_send_message(device, NULL, "No task can run tonight, the night start hook is skipped");
				} else {
					// told when a night hook is named later in the night
					PRIVATE_DATA->night_state.skip_reported = false;
				}
				return false;
			case SCHEDULER_NIGHT_END:
				PRIVATE_DATA->plan_dirty = true;
				if (start_night_hook(device, HOOKS_NIGHT_END_ITEM, RUN_NIGHT_END_HOOK)) {
					return true;
				}
				break;
			case SCHEDULER_NIGHT_START:
				PRIVATE_DATA->plan_dirty = true;
				if (start_night_hook(device, HOOKS_NIGHT_START_ITEM, RUN_NIGHT_START_HOOK)) {
					return true;
				}
				break;
		}
	}
	return false;
}

// -------------------------------------------------------------------------------- Unsafe hold

// reduces AGENT_AUX_SAFETY of the Auxiliary Agent to safe or unsafe and keeps the time of the latest unsafe report; runs at every pass, also while the scheduler is stopped
static void evaluate_safety(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool defined = observed->safety_defined;
	bool seen = observed->safety_seen;
	indigo_property_state light = observed->safety_light;
	unsigned alerts = observed->safety_alerts;
	pthread_mutex_unlock(&observed->mutex);
	// IDLE is no information, BUSY is no safety value; both count as missing like an absent property
	bool missing = !defined || light == INDIGO_IDLE_STATE || light == INDIGO_BUSY_STATE;
	// an ALERT reverted to OK between two passes still counts
	bool alerted = light == INDIGO_ALERT_STATE || alerts != PRIVATE_DATA->safety_alerts_seen;
	bool unsafe = alerted || (missing && SAFETY_MISSING_UNSAFE_ITEM->sw.value);
	PRIVATE_DATA->safety_alerts_seen = alerts;
	// before the first Ok or Alert since the attach, e.g. after a restart, the scheduler holds until the safety is available, but the wait starts no SAFE_DELAY
	bool awaited = unsafe && !alerted && !seen;
	if (unsafe && !awaited) {
		PRIVATE_DATA->last_unsafe = now;
	}
	bool unsafe_missing = unsafe && !alerted;
	if (unsafe != PRIVATE_DATA->unsafe_now || unsafe_missing != PRIVATE_DATA->unsafe_missing || awaited != PRIVATE_DATA->safety_awaited) {
		PRIVATE_DATA->unsafe_now = unsafe;
		PRIVATE_DATA->unsafe_missing = unsafe_missing;
		PRIVATE_DATA->safety_awaited = awaited;
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		schedule_save(device);
	}
}

// the seconds until the hold may end, SAFE_DELAY after the latest unsafe report
static double hold_remaining(indigo_device *device, time_t now) {
	double remaining = (double)(PRIVATE_DATA->last_unsafe - now) + SETTINGS_SAFE_DELAY_ITEM->number.value * 60;
	return remaining > 0 ? remaining : 0;
}

// the conditions have been safe for SAFE_DELAY
static bool hold_safe(indigo_device *device, time_t now) {
	return !PRIVATE_DATA->unsafe_now && hold_remaining(device, now) <= 0;
}

// enters the hold while the scheduler runs: everything that runs is aborted except the hooks that put the equipment away
static void enter_hold(indigo_device *device) {
	if (PRIVATE_DATA->unsafe_missing) {
		indigo_send_message(device, NULL, "No safety information, treated as unsafe, the scheduler holds");
	} else {
		indigo_send_message(device, NULL, "Unsafe conditions, the scheduler holds");
	}
	PRIVATE_DATA->hold = HOLD_RUN;
	PRIVATE_DATA->unsafe_hook_done = false;
	// the Scripting Agent runs one sequence, a sequence started by hand can run only while the scheduler runs nothing
	PRIVATE_DATA->hand_abort_done = PRIVATE_DATA->phase != RUN_IDLE;
	// the hold is not an idle period
	PRIVATE_DATA->idle_since = 0;
	PRIVATE_DATA->idle_hook_done = false;
	PRIVATE_DATA->idle_hook_reported = false;
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	schedule_save(device);
	if (PRIVATE_DATA->phase == RUN_STARTING || PRIVATE_DATA->phase == RUN_RUNNING) {
		run_kind kind = PRIVATE_DATA->kind;
		if (kind != RUN_SHUTDOWN_HOOK && kind != RUN_NIGHT_END_HOOK && kind != RUN_UNSAFE_HOOK) {
			begin_stop(device, STOP_UNSAFE);
		}
	} else if (PRIVATE_DATA->phase == RUN_STOPPING && PRIVATE_DATA->stop == STOP_PREEMPT) {
		// the preempting urgent task cannot start during the hold, the run counts as unsafe and its @preempted applies
		PRIVATE_DATA->stop = STOP_UNSAFE;
	}
}

// ends the hold at a decision; true when the safe hook was started
static bool end_hold(indigo_device *device, time_t now) {
	hold_kind kind = PRIVATE_DATA->hold;
	PRIVATE_DATA->hold = HOLD_NONE;
	PRIVATE_DATA->idle_since = 0;
	PRIVATE_DATA->idle_hook_done = false;
	PRIVATE_DATA->idle_hook_reported = false;
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	schedule_save(device);
	if (PRIVATE_DATA->startup_pending || kind == HOLD_START) {
		// a postponed start or a startup hook interrupted by the hold: the startup hook prepares, then the night start hook
		indigo_send_message(device, NULL, "Safe conditions, the scheduler starts");
		return false;
	}
	// whether the night has work comes from the plan made without the hold
	update_plan(device, now);
	PRIVATE_DATA->plan_dirty = false;
	PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	int slot = select_task(device, now);
	const scheduler_night *night = PRIVATE_DATA->nights.valid ? indigo_scheduler_night_at(&PRIVATE_DATA->nights, now) : NULL;
	// without a site there is no night, the whole time counts as night
	bool in_night = !PRIVATE_DATA->nights.valid || night != NULL;
	bool has_work = slot >= 0 || (night != NULL && PRIVATE_DATA->plan_first_run > 0 && PRIVATE_DATA->plan_first_run < night->end);
	if (in_night && has_work) {
		int safe = hook_slot(device, HOOKS_SAFE_ITEM);
		if (safe >= 0) {
			indigo_send_message(device, NULL, "Safe conditions, the unsafe hold ends");
			start_task(device, safe, RUN_SAFE_HOOK);
			return true;
		}
		if (*indigo_get_text_item_value(HOOKS_SAFE_ITEM)) {
			send_hook_notice(device, "safe", HOOKS_SAFE_ITEM);
		}
	}
	// the night start or the resume hook prepares the equipment when it is needed
	PRIVATE_DATA->standby = true;
	indigo_send_message(device, NULL, "Safe conditions, the unsafe hold ends, the scheduler continues in standby");
	return false;
}

// a decision during the hold; true when it is taken, false when the hold ended and the normal decision follows
static bool process_hold(indigo_device *device, time_t now, bool occupied) {
	if (occupied) {
		if (PRIVATE_DATA->hold == HOLD_RUN && !PRIVATE_DATA->hand_abort_done) {
			PRIVATE_DATA->hand_abort_done = true;
			PRIVATE_DATA->current = -1;
			PRIVATE_DATA->kind = RUN_TASK;
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
			indigo_send_message(device, NULL, "A sequence started by hand was aborted by unsafe conditions");
			begin_stop(device, STOP_UNSAFE);
			return true;
		}
		// a sequence started by hand during the hold may be the operator closing the roof, it is left alone
		set_reason(device, "another sequence is running");
		return true;
	}
	PRIVATE_DATA->hand_abort_done = true;
	if (PRIVATE_DATA->hold == HOLD_RUN && !PRIVATE_DATA->unsafe_hook_done) {
		// once per hold; a task that has just run as the previous hook does not run again
		PRIVATE_DATA->unsafe_hook_done = true;
		int slot = hook_slot(device, HOOKS_UNSAFE_ITEM);
		if (slot < 0 && *indigo_get_text_item_value(HOOKS_UNSAFE_ITEM)) {
			send_hook_notice(device, "unsafe", HOOKS_UNSAFE_ITEM);
		} else if (slot >= 0 && !(slot == PRIVATE_DATA->chain_slot && PRIVATE_DATA->chain_ok)) {
			start_task(device, slot, RUN_UNSAFE_HOOK);
			return true;
		}
	}
	// the night end hook puts the equipment away at its boundary; a night start waits for the end of the hold
	if (PRIVATE_DATA->nights.valid && PRIVATE_DATA->night_state.handled && PRIVATE_DATA->night_state.started) {
		if (indigo_scheduler_night_decide(&PRIVATE_DATA->night_state, &PRIVATE_DATA->nights, now, false) == SCHEDULER_NIGHT_END) {
			PRIVATE_DATA->plan_dirty = true;
			if (start_night_hook(device, HOOKS_NIGHT_END_ITEM, RUN_NIGHT_END_HOOK)) {
				return true;
			}
		}
	}
	if (hold_safe(device, now)) {
		return end_hold(device, now);
	}
	if (PRIVATE_DATA->unsafe_now) {
		set_reason(device, PRIVATE_DATA->unsafe_missing ? "no safety information, treated as unsafe" : "unsafe conditions");
	} else {
		double remaining = hold_remaining(device, now);
		char reason[INDIGO_VALUE_SIZE];
		snprintf(reason, sizeof(reason), "unsafe hold ends in %d min", (int)ceil(remaining / 60));
		set_reason(device, reason);
		// the next check comes when the delay ends
		double check = indigo_monotonic_time() + remaining;
		if (check < PRIVATE_DATA->next_check) {
			PRIVATE_DATA->next_check = check;
		}
	}
	// a decision without a hook ends a chain of hooks
	PRIVATE_DATA->chain_slot = -1;
	return true;
}

static void process_idle(indigo_device *device, time_t now) {
	if (!PRIVATE_DATA->started) {
		return;
	}
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool scripting = observed->scripting_present;
	bool sequencer = observed->sequencer_present;
	bool occupied = observed->sequence_state == INDIGO_BUSY_STATE;
	pthread_mutex_unlock(&observed->mutex);
	bool ready = scripting && sequencer && !occupied;
	// a task added before the automatic stop completed cancels it
	if (PRIVATE_DATA->stop_requested && PRIVATE_DATA->automatic_stop && !PRIVATE_DATA->shutdown_ran && !all_tasks_finished(device)) {
		PRIVATE_DATA->stop_requested = false;
		PRIVATE_DATA->automatic_stop = false;
	}
	if (PRIVATE_DATA->stop_requested) {
		// every stop runs the shutdown hook once, when it can run
		int slot = hook_slot(device, HOOKS_SHUTDOWN_ITEM);
		if (slot >= 0 && slot == PRIVATE_DATA->chain_slot && PRIVATE_DATA->chain_ok) {
			// the task has just run as the night end or idle hook, it runs once
			PRIVATE_DATA->shutdown_ran = true;
		}
		if (slot >= 0 && !PRIVATE_DATA->shutdown_ran && ready) {
			PRIVATE_DATA->shutdown_ran = true;
			start_task(device, slot, RUN_SHUTDOWN_HOOK);
		} else {
			if (slot < 0 && *indigo_get_text_item_value(HOOKS_SHUTDOWN_ITEM)) {
				send_hook_notice(device, "shutdown", HOOKS_SHUTDOWN_ITEM);
			} else if (slot >= 0 && !PRIVATE_DATA->shutdown_ran) {
				indigo_send_message(device, NULL, "The shutdown hook '%s' could not run, %s", PRIVATE_DATA->tasks[slot].header.name, occupied ? "another sequence is running" : "the Scripting Agent or Sequencer.js is missing");
			}
			stop_scheduler(device, PRIVATE_DATA->stop_state, PRIVATE_DATA->stop_text);
		}
		return;
	}
	if (!PRIVATE_DATA->dirty && indigo_monotonic_time() < PRIVATE_DATA->next_check) {
		return;
	}
	PRIVATE_DATA->dirty = false;
	PRIVATE_DATA->next_check = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	if (!scripting) {
		set_reason(device, "waiting for the Scripting Agent");
		return;
	}
	if (!sequencer) {
		set_reason(device, "loading Sequencer.js");
		PRIVATE_DATA->dirty = true;
		return;
	}
	// during the unsafe hold no task, urgent task or hook other than the unsafe and night end hooks starts
	if (PRIVATE_DATA->hold != HOLD_NONE && process_hold(device, now, occupied)) {
		return;
	}
	if (PRIVATE_DATA->startup_pending) {
		if (occupied) {
			set_reason(device, "another sequence is running");
			return;
		}
		PRIVATE_DATA->startup_pending = false;
		int slot = hook_slot(device, HOOKS_STARTUP_ITEM);
		if (slot >= 0) {
			start_task(device, slot, RUN_STARTUP_HOOK);
			return;
		}
		send_hook_notice(device, "startup", HOOKS_STARTUP_ITEM);
	}
	if (all_tasks_finished(device)) {
		set_reason(device, "all tasks finished");
		request_stop(device, INDIGO_OK_STATE, "All tasks finished, the scheduler stopped");
		PRIVATE_DATA->automatic_stop = true;
		return;
	}
	int slot = select_task(device, now);
	if (occupied) {
		// a sequence started by hand occupies the Scripting Agent, only an urgent task may abort it
		if (slot >= 0 && is_urgent(PRIVATE_DATA->tasks + slot)) {
			PRIVATE_DATA->current = -1;
			PRIVATE_DATA->kind = RUN_TASK;
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
			begin_stop(device, STOP_PREEMPT);
		} else {
			set_reason(device, "another sequence is running");
		}
		return;
	}
	if (process_night(device, now, slot)) {
		return;
	}
	if (slot >= 0) {
		// the resume hook prepares what the idle or night end hook put away; the task is selected again after it
		if (PRIVATE_DATA->standby && start_night_hook(device, HOOKS_RESUME_ITEM, RUN_RESUME_HOOK)) {
			return;
		}
		start_task(device, slot, RUN_TASK);
		return;
	}
	// a decision without a hook or a task ends a chain of hooks
	PRIVATE_DATA->chain_slot = -1;
	// the idle hook runs once per idle period, for example to park and close; waiting for estimates is not idle
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		if (estimate_pending(device, PRIVATE_DATA->order[i])) {
			PRIVATE_DATA->idle_since = 0;
			return;
		}
	}
	if (PRIVATE_DATA->idle_since == 0) {
		PRIVATE_DATA->idle_since = now;
	}
	int idle = hook_slot(device, HOOKS_IDLE_ITEM);
	// in standby the equipment is already put away; with VISIBILITY a planned run within the idle time keeps it out
	bool run_soon = STRATEGY_VISIBILITY_ITEM->sw.value && PRIVATE_DATA->plan_first_run > 0 && PRIVATE_DATA->plan_first_run - now <= SETTINGS_IDLE_HOOK_DELAY_ITEM->number.value * 60;
	if (*indigo_get_text_item_value(HOOKS_IDLE_ITEM) && !PRIVATE_DATA->idle_hook_done && !PRIVATE_DATA->standby && !run_soon && now - PRIVATE_DATA->idle_since >= SETTINGS_IDLE_HOOK_DELAY_ITEM->number.value * 60) {
		if (idle >= 0) {
			start_task(device, idle, RUN_IDLE_HOOK);
		} else if (!PRIVATE_DATA->idle_hook_reported) {
			PRIVATE_DATA->idle_hook_reported = true;
			send_hook_notice(device, "idle", HOOKS_IDLE_ITEM);
		}
	}
}

// estimates run one at a time, also while a task runs, because they never start a sequence
static void process_estimation(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool ready = observed->scripting_present && observed->sequencer_present;
	bool result = observed->estimate_received;
	bool ok = observed->estimate_ok;
	bool counted = observed->estimate_counts;
	double values[6];
	memcpy(values, observed->estimate_values, sizeof(values));
	char message[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(message, observed->estimate_message);
	pthread_mutex_unlock(&observed->mutex);
	int slot = PRIVATE_DATA->estimate_slot;
	if (slot >= 0) {
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		if (!result && indigo_monotonic_time() < PRIVATE_DATA->estimate_deadline) {
			return;
		}
		PRIVATE_DATA->estimate_slot = -1;
		if (result && !ok) {
			// the body cannot run, the task stays out of the schedule until it is edited or reset
			task->script_error = true;
			task->estimated = false;
			indigo_send_message(device, NULL, "Task '%s' has a script error: %s", task->header.name, message);
		} else if (result && counted && values[0] > 0 && values[5] == 0 && isfinite(values[1] + values[2] * SETTINGS_FRAME_OVERHEAD_ITEM->number.value + values[3] * SETTINGS_OPERATION_OVERHEAD_ITEM->number.value + values[4])) {
			double estimate = values[1] + values[2] * SETTINGS_FRAME_OVERHEAD_ITEM->number.value + values[3] * SETTINGS_OPERATION_OVERHEAD_ITEM->number.value + values[4];
			task->script_error = false;
			task->estimated = true;
			task->estimate = (int)(estimate < 0 ? 0 : estimate > MAX_DURATION ? MAX_DURATION : estimate);
		} else {
			task->script_error = false;
			task->estimated = false;
			if (!task->header.has_duration && !is_hook(device, task)) {
				indigo_send_message(device, NULL, "The duration of task '%s' cannot be estimated, %d minutes are assumed until it has run; set @duration", task->header.name, SCHEDULER_DEFAULT_DURATION);
			}
		}
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		return;
	}
	if (!ready) {
		return;
	}
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->order[i];
		if (task->estimate_needed && task->state != TASK_RUNNING) {
			task->estimate_needed = false;
			int token = ++PRIVATE_DATA->token;
			char *script = wrapper_script(device, task, token, true);
			pthread_mutex_lock(&observed->mutex);
			observed->estimate_token = token;
			observed->estimate_received = false;
			observed->estimate_counts = false;
			pthread_mutex_unlock(&observed->mutex);
			PRIVATE_DATA->estimate_slot = PRIVATE_DATA->order[i];
			PRIVATE_DATA->estimate_deadline = indigo_monotonic_time() + ESTIMATE_TIMEOUT;
			const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
			const char *values[] = { script };
			indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
			free(script);
			return;
		}
	}
}

// the library is loaded when the scheduler runs or a task needs an estimate
static void process_library(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool scripting = observed->scripting_present;
	bool sequencer = observed->sequencer_present;
	pthread_mutex_unlock(&observed->mutex);
	if (!scripting || sequencer) {
		return;
	}
	bool needed = PRIVATE_DATA->started;
	for (int i = 0; i < PRIVATE_DATA->order_count && !needed; i++) {
		needed = PRIVATE_DATA->tasks[PRIVATE_DATA->order[i]].estimate_needed;
	}
	if (needed && (PRIVATE_DATA->library_sent == 0 || indigo_monotonic_time() - PRIVATE_DATA->library_sent > LIBRARY_RETRY_INTERVAL)) {
		load_library(device);
	}
}

static int compare_names(const void *a, const void *b) {
	return strcmp((const char *)a, (const char *)b);
}

// the selector of a role lists the agents of the role on the bus with the configured one on; it is defined again when its items change
static void update_selector(indigo_device *device, agent_role role) {
	indigo_property *property = AGENT_LIST_PROPERTY(role);
	int first = role == ROLE_SOLVER ? 1 : 0;
	int count = PRIVATE_DATA->listed_count[role];
	bool redefine = property->count != first + count;
	for (int i = 0; i < count && !redefine; i++) {
		redefine = strcmp(property->items[first + i].name, PRIVATE_DATA->listed[role][i]) != 0;
	}
	if (redefine) {
		indigo_delete_property(device, property, NULL);
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		for (int i = 0; i < count; i++) {
			indigo_init_switch_item(property->items + first + i, PRIVATE_DATA->listed[role][i], PRIVATE_DATA->listed[role][i], false);
		}
		property->count = first + count;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	}
	const char *configured = agent_name(device, role);
	bool changed = property->state != INDIGO_OK_STATE;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	for (int i = 0; i < property->count; i++) {
		// AUTOMATIC is on when no solver is configured
		bool value = i < first ? *configured == 0 : !strcmp(property->items[i].name, configured);
		if (property->items[i].sw.value != value) {
			property->items[i].sw.value = value;
			changed = true;
		}
	}
	property->state = INDIGO_OK_STATE;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (redefine) {
		indigo_define_property(device, property, NULL);
	} else if (changed) {
		indigo_update_property(device, property, NULL);
	}
}

// the selectors follow the agents recorded by the client callbacks
static void process_agents(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool changed = observed->agents_generation != PRIVATE_DATA->agents_generation;
	if (changed) {
		PRIVATE_DATA->agents_generation = observed->agents_generation;
		memcpy(PRIVATE_DATA->listed, observed->present, sizeof(PRIVATE_DATA->listed));
		memcpy(PRIVATE_DATA->listed_count, observed->present_count, sizeof(PRIVATE_DATA->listed_count));
	}
	pthread_mutex_unlock(&observed->mutex);
	if (changed) {
		for (int role = 0; role < ROLE_COUNT; role++) {
			qsort(PRIVATE_DATA->listed[role], PRIVATE_DATA->listed_count[role], INDIGO_NAME_SIZE, compare_names);
			update_selector(device, (agent_role)role);
		}
	}
}

// from START to the stop the scheduler owns the sequencer, taken again when it is lost; a stale ownership is released while the scheduler is stopped
static void process_owner(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	char owner[OWNER_COUNT][INDIGO_NAME_SIZE];
	pthread_mutex_lock(&observed->mutex);
	bool present = observed->scripting_present && observed->sequencer_present;
	unsigned manual = observed->manual_releases;
	memcpy(owner, observed->owner, sizeof(owner));
	pthread_mutex_unlock(&observed->mutex);
	bool ours = !strcmp(owner[OWNER_NAME], device->name);
	bool due = PRIVATE_DATA->owner_sent == 0 || indigo_monotonic_time() - PRIVATE_DATA->owner_sent >= OWNER_RETRY_INTERVAL;
	if (PRIVATE_DATA->started) {
		if (manual != PRIVATE_DATA->manual_release_baseline) {
			PRIVATE_DATA->manual_release_baseline = manual;
			if (!PRIVATE_DATA->owner_released) {
				PRIVATE_DATA->owner_released = true;
				indigo_send_message(device, NULL, "The sequencer was released on the Scripting Agent, the scheduler leaves the agents to the tasks until the next START");
			}
		}
		if (!PRIVATE_DATA->owner_released && present && due && !owner_matches(device, owner)) {
			send_owner_script(device, true);
		}
	} else if (present && ours && due) {
		send_owner_script(device, false);
	}
}

// -------------------------------------------------------------------------------- Night plan

static scheduler_plan_task plan_tasks[MAX_TASKS];
static int plan_slots[MAX_TASKS];
static scheduler_plan_run plan_runs[MAX_PLAN_RUNS];
static scheduler_plan_hook plan_hooks[3];
static int plan_run_count;
static int plan_hook_slots[3];
static const char *plan_hook_names[3];

// the plan column of a hook kind
static const char *plan_hook_name(run_kind kind) {
	switch (kind) {
		case RUN_STARTUP_HOOK:
			return "startup";
		case RUN_SHUTDOWN_HOOK:
			return "shutdown";
		case RUN_NIGHT_START_HOOK:
			return "night start";
		case RUN_NIGHT_END_HOOK:
			return "night end";
		case RUN_IDLE_HOOK:
			return "idle";
		case RUN_RESUME_HOOK:
			return "resume";
		case RUN_UNSAFE_HOOK:
			return "unsafe";
		case RUN_SAFE_HOOK:
			return "safe";
		default:
			return "";
	}
}

static void plan_hook_label(indigo_device *device, scheduler_plan_run *run, char *label, size_t size) {
	scheduler_task *task = PRIVATE_DATA->tasks + plan_hook_slots[run->hook];
	char when[48], priority[32];
	time_range(run->start, run->end, when, sizeof(when));
	snprintf(priority, sizeof(priority), "hook %s", plan_hook_names[run->hook]);
	const char *columns[] = { when, task->header.name, "-", priority, run->running ? "RUNNING" : "PLANNED", "-" };
	join_label(label, size, 6, columns);
}

// adds the expected run of a night hook when its item names a task
static int add_plan_hook(indigo_device *device, int count, indigo_item *item, const char *name, time_t time, time_t now) {
	int slot = hook_slot(device, item);
	if (slot < 0) {
		return count;
	}
	// a hook of the running hook's task that is due when it ends does not run again, as in start_night_hook()
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->kind != RUN_TASK && PRIVATE_DATA->current == slot) {
		time_t expected_end = PRIVATE_DATA->run_start + task_duration(PRIVATE_DATA->tasks + slot, NULL);
		if (expected_end < now + 60) {
			expected_end = now + 60;
		}
		if (time <= expected_end) {
			return count;
		}
	}
	// nor does a hook due now whose task has just run as the previous hook, start_night_hook() skips it at this decision
	if (slot == PRIVATE_DATA->chain_slot && time <= now) {
		return count;
	}
	plan_hooks[count].time = time;
	plan_hooks[count].duration = task_duration(PRIVATE_DATA->tasks + slot, NULL);
	plan_hooks[count].running = false;
	plan_hook_slots[count] = slot;
	plan_hook_names[count] = name;
	return count + 1;
}

static void plan_run_label(indigo_device *device, scheduler_plan_run *run, char *label, size_t size) {
	if (run->task < 0) {
		plan_hook_label(device, run, label, size);
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + plan_slots[run->task];
	char when[48], runs[32], priority[48];
	time_range(run->start, run->end, when, sizeof(when));
	snprintf(runs, sizeof(runs), "run %d/%d", run->run, task->header.repeat);
	bool flips = indigo_scheduler_run_flips(&PRIVATE_DATA->sky, &task->target, &task->header, run->start, plan_tasks[run->task].duration, &PRIVATE_DATA->plan_flip);
	const char *columns[] = { when, task->header.name, runs, task_priority_text(device, task, priority, sizeof(priority)), run->running ? "RUNNING" : "PLANNED", flips ? "meridian flip" : "-" };
	join_label(label, size, 6, columns);
}

// publishes a light list: redefined only when its items or labels change, updated in place when only the lights change; published holds what clients have
static void publish_list(indigo_device *device, indigo_property *property, const char *item_format, char (*published)[INDIGO_VALUE_SIZE], indigo_property_state *published_states, int *published_count, char (*labels)[INDIGO_VALUE_SIZE], indigo_property_state *states, int count) {
	bool redefine = count != *published_count;
	bool changed = false;
	for (int i = 0; i < count && !redefine; i++) {
		if (strcmp(labels[i], published[i])) {
			redefine = true;
		} else if (states[i] != published_states[i]) {
			changed = true;
		}
	}
	if (redefine) {
		indigo_delete_property(device, property, NULL);
	}
	if (redefine || changed) {
		pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
		for (int i = 0; i < count; i++) {
			if (redefine) {
				char name[INDIGO_NAME_SIZE];
				snprintf(name, sizeof(name), item_format, i);
				indigo_init_light_item(property->items + i, name, labels[i], states[i]);
			} else {
				// the bus sends an update only for a value that differs from the previous one, which init would overwrite
				property->items[i].light.value = states[i];
			}
			strcpy(published[i], labels[i]);
			published_states[i] = states[i];
		}
		property->count = count;
		*published_count = count;
		pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	}
	if (redefine) {
		indigo_define_property(device, property, NULL);
	} else if (changed) {
		indigo_update_property(device, property, NULL);
	}
}

static void publish_plan(indigo_device *device, char (*labels)[INDIGO_VALUE_SIZE], indigo_property_state *states, int count) {
	publish_list(device, PLAN_PROPERTY, AGENT_SCHEDULER_PLAN_ITEM_NAME, PRIVATE_DATA->plan_labels, PRIVATE_DATA->plan_states, &PRIVATE_DATA->plan_count, labels, states, count);
	PRIVATE_DATA->timeline_dirty = true;
}

// the history entries whose run ended inside the window, oldest first, followed by the published night plan; called after a change of either and on every check, when entries leave the window
static void update_timeline(indigo_device *device) {
	static char labels[MAX_TIMELINE_ITEMS][INDIGO_VALUE_SIZE];
	static indigo_property_state states[MAX_TIMELINE_ITEMS];
	double window = TIMELINE_HISTORY_WINDOW_HOURS_ITEM->number.value;
	time_t now = time(NULL);
	int count = 0;
	if (window != 0) {
		for (int i = PRIVATE_DATA->history_count - 1; i >= 0; i--) {
			history_entry *entry = PRIVATE_DATA->history + i;
			if (window > 0 && (double)entry->end < (double)now - window * 3600) {
				continue;
			}
			history_label(entry, labels[count], INDIGO_VALUE_SIZE);
			states[count++] = history_light(entry->result);
		}
	}
	for (int i = 0; i < PRIVATE_DATA->plan_count; i++) {
		strcpy(labels[count], PRIVATE_DATA->plan_labels[i]);
		states[count++] = PRIVATE_DATA->plan_states[i];
	}
	PRIVATE_DATA->timeline_dirty = false;
	publish_list(device, TIMELINE_PROPERTY, AGENT_SCHEDULER_TIMELINE_ITEM_NAME, PRIVATE_DATA->timeline_labels, PRIVATE_DATA->timeline_states, &PRIVATE_DATA->timeline_count, labels, states, count);
}

// whether a planned task run starts within from and end
static bool plan_has_work(int runs, time_t from, time_t end) {
	for (int i = 0; i < runs; i++) {
		if (!plan_runs[i].running && plan_runs[i].task >= 0 && plan_runs[i].start >= from && plan_runs[i].start < end) {
			return true;
		}
	}
	return false;
}

// the index of the first planned task run that is not running, -1 if none
static int plan_first_task_run(int runs) {
	for (int i = 0; i < runs; i++) {
		if (!plan_runs[i].running && plan_runs[i].task >= 0) {
			return i;
		}
	}
	return -1;
}

// the rest of the last VISIBILITY plan with the task indexes of this plan, for its seed, and its starts while no input changed, which keep it
static int visibility_previous(indigo_device *device, int count, scheduler_plan_run *previous) {
	int result = 0;
	for (int k = 0; k < PRIVATE_DATA->visibility_count; k++) {
		for (int i = 0; i < count; i++) {
			if (plan_slots[i] == PRIVATE_DATA->visibility_slots[k]) {
				memset(previous + result, 0, sizeof(scheduler_plan_run));
				previous[result].task = i;
				previous[result].hook = -1;
				previous[result].start = PRIVATE_DATA->plan_changed ? 0 : PRIVATE_DATA->visibility_starts[k];
				result++;
				break;
			}
		}
	}
	return result;
}

// the VISIBILITY plan, seeded with the rest of the last one
static int plan_visibility(indigo_device *device, int count, int hook_count, time_t now, time_t end) {
	scheduler_plan_run previous[SCHEDULER_VISIBILITY_MAX_RUNS];
	int previous_count = visibility_previous(device, count, previous);
	scheduler_plan_info info;
	int runs = indigo_scheduler_plan_visibility(&PRIVATE_DATA->sky, plan_tasks, count, plan_hooks, hook_count, now, end, SETTINGS_SETTING_WEIGHT_ITEM->number.value, SETTINGS_ALTITUDE_WEIGHT_ITEM->number.value, &PRIVATE_DATA->plan_flip, previous, previous_count, plan_runs, MAX_PLAN_RUNS, &info);
	static const char *results[] = { "planned", "COMPACT is not worse", "no arrangement, COMPACT", "too large, COMPACT" };
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "VISIBILITY plan: %s, %d runs %.2f (COMPACT %d runs %.2f), work %ld, %.0f ms", results[info.result], info.runs, info.value, info.compact_runs, info.compact_value, info.work, info.seconds * 1000);
	// told once a night
	if (info.result == SCHEDULER_VISIBILITY_TOO_LARGE && labs((long)(end - PRIVATE_DATA->visibility_notice)) > 12 * 3600) {
		PRIVATE_DATA->visibility_notice = end;
		indigo_send_message(device, NULL, "The night has too many task runs or lasts too long for the VISIBILITY strategy, the COMPACT plan is used");
	}
	PRIVATE_DATA->visibility_count = 0;
	for (int i = 0; i < runs && PRIVATE_DATA->visibility_count < SCHEDULER_VISIBILITY_MAX_RUNS; i++) {
		if (!plan_runs[i].running && plan_runs[i].task >= 0) {
			PRIVATE_DATA->visibility_starts[PRIVATE_DATA->visibility_count] = plan_runs[i].start;
			PRIVATE_DATA->visibility_slots[PRIVATE_DATA->visibility_count++] = plan_slots[plan_runs[i].task];
		}
	}
	return runs;
}

// the forecast of the rest of the night: the runs the scheduler would make if every run took its duration and succeeded
static void update_plan(indigo_device *device, time_t now) {
	static char labels[MAX_PLAN_ITEMS][INDIGO_VALUE_SIZE];
	static indigo_property_state states[MAX_PLAN_ITEMS];
	// the meridian flip is assumed not to change during the night, planning reads only this copy
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	PRIVATE_DATA->plan_flip.enabled = observed->flip_enabled;
	PRIVATE_DATA->plan_flip.offset = observed->flip_offset;
	PRIVATE_DATA->plan_flip_generation = observed->flip_generation;
	pthread_mutex_unlock(&observed->mutex);
	PRIVATE_DATA->plan_flip.penalty = SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM->number.value / 60.0;
	// no run is planned inside the unsafe hold, which ends SAFE_DELAY after the latest unsafe report at the earliest
	time_t hold_end = 0;
	if (PRIVATE_DATA->started && PRIVATE_DATA->hold != HOLD_NONE) {
		hold_end = (PRIVATE_DATA->unsafe_now ? now : PRIVATE_DATA->last_unsafe) + (time_t)(SETTINGS_SAFE_DELAY_ITEM->number.value * 60);
	}
	int count = 0;
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		int slot = PRIVATE_DATA->order[i];
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		if (is_hook(device, task) || is_terminal_state(task->state)) {
			continue;
		}
		bool running = PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot && PRIVATE_DATA->kind == RUN_TASK;
		scheduler_plan_task *plan_task = plan_tasks + count;
		plan_slots[count] = slot;
		plan_task->header = &task->header;
		plan_task->target = &task->target;
		plan_task->points = &task->points;
		plan_task->selectable = is_enabled(task) && !task->script_error && !is_unreachable(task);
		plan_task->duration = task_duration(task, NULL);
		plan_task->runs_left = task->header.repeat - task->runs;
		plan_task->available_from = (task->state == TASK_RETRY || task->state == TASK_REPEAT) ? task->delay_until : 0;
		if (plan_task->available_from < hold_end) {
			plan_task->available_from = hold_end;
		}
		plan_task->urgent_order = task->urgent_order;
		plan_task->running = running;
		plan_task->running_start = PRIVATE_DATA->run_start;
		plan_task->running_end = PRIVATE_DATA->run_start + plan_task->duration;
		if (running && plan_task->running_end < now + 60) {
			plan_task->running_end = now + 60;
		}
		count++;
	}
	time_t end = indigo_scheduler_night_end(&PRIVATE_DATA->sky, now);
	// the scheduler's night now, or the coming one; the plan lasts until its end when that is later than sunrise
	const scheduler_night *night = indigo_scheduler_night_next(&PRIVATE_DATA->nights, now);
	if (night != NULL && night->start >= now + NIGHT_NOTICE_HORIZON) {
		night = NULL;
	}
	if (night != NULL && night->end_known && night->end > end) {
		end = night->end;
	}
	double setting_weight = SETTINGS_SETTING_WEIGHT_ITEM->number.value, altitude_weight = SETTINGS_ALTITUDE_WEIGHT_ITEM->number.value;
	// a running hook starts the plan, the runs after it are simulated from its end
	int hook_count = 0;
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->kind != RUN_TASK && PRIVATE_DATA->current >= 0) {
		plan_hooks[0].time = PRIVATE_DATA->run_start;
		plan_hooks[0].duration = task_duration(PRIVATE_DATA->tasks + PRIVATE_DATA->current, NULL);
		plan_hooks[0].running = true;
		plan_hook_slots[0] = PRIVATE_DATA->current;
		plan_hook_names[0] = plan_hook_name(PRIVATE_DATA->kind);
		hook_count = 1;
	}
	int running_hooks = hook_count;
	// the first plan, COMPACT in both strategies, decides whether the night has work
	int runs = indigo_scheduler_plan_with_hooks(&PRIVATE_DATA->sky, plan_tasks, count, plan_hooks, hook_count, now, end, setting_weight, altitude_weight, plan_runs, MAX_PLAN_RUNS);
	PRIVATE_DATA->plan_first_run = 0;
	for (int i = 0; i < runs; i++) {
		if (!plan_runs[i].running) {
			PRIVATE_DATA->plan_first_run = plan_runs[i].start;
			break;
		}
	}
	// the night hooks: the end of a night whose start hook ran, or both for a night that has work
	time_t from = 0;
	bool night_pending = false;
	if (night != NULL) {
		scheduler_night_state *state = &PRIVATE_DATA->night_state;
		bool night_started = PRIVATE_DATA->started && state->handled && state->started && night->start < state->night.end && state->night.start < night->end;
		if (night_started) {
			if (night->end_known) {
				hook_count = add_plan_hook(device, hook_count, HOOKS_NIGHT_END_ITEM, "night end", night->end, now);
			}
		} else {
			from = night->start > now ? night->start : now;
			if (plan_has_work(runs, from, night->end)) {
				hook_count = add_plan_hook(device, hook_count, HOOKS_NIGHT_START_ITEM, "night start", from, now);
				if (night->end_known) {
					hook_count = add_plan_hook(device, hook_count, HOOKS_NIGHT_END_ITEM, "night end", night->end, now);
				}
			} else {
				night_pending = true;
			}
		}
	}
	if (STRATEGY_VISIBILITY_ITEM->sw.value) {
		runs = plan_visibility(device, count, hook_count, now, end);
		// a run moved into a night that has no COMPACT work brings the night hooks, the plan follows them
		if (night_pending && plan_has_work(runs, from, night->end)) {
			int night_hooks = add_plan_hook(device, hook_count, HOOKS_NIGHT_START_ITEM, "night start", from, now);
			if (night->end_known) {
				night_hooks = add_plan_hook(device, night_hooks, HOOKS_NIGHT_END_ITEM, "night end", night->end, now);
			}
			if (night_hooks > hook_count) {
				hook_count = night_hooks;
				runs = plan_visibility(device, count, hook_count, now, end);
			}
		}
		int first = plan_first_task_run(runs);
		PRIVATE_DATA->plan_first_run = first >= 0 ? plan_runs[first].start : 0;
	} else {
		PRIVATE_DATA->visibility_count = 0;
		if (hook_count > running_hooks) {
			runs = indigo_scheduler_plan_with_hooks(&PRIVATE_DATA->sky, plan_tasks, count, plan_hooks, hook_count, now, end, setting_weight, altitude_weight, plan_runs, MAX_PLAN_RUNS);
		}
	}
	plan_run_count = runs;
	bool planned[MAX_TASKS] = { false };
	int items = 0;
	for (int i = 0; i < runs && items < MAX_PLAN_ITEMS; i++) {
		plan_run_label(device, plan_runs + i, labels[items], INDIGO_VALUE_SIZE);
		states[items++] = plan_runs[i].running ? INDIGO_BUSY_STATE : INDIGO_IDLE_STATE;
		if (plan_runs[i].task >= 0) {
			planned[plan_runs[i].task] = true;
		}
	}
	// the plan lists only the planned runs, a task that could run without a run in it is UNPLANNED in the task list with the reason
	bool unplanned[MAX_TASKS] = { false };
	const char *reasons[MAX_TASKS] = { NULL };
	for (int i = 0; i < count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + plan_slots[i];
		if (planned[i] || !plan_tasks[i].selectable || task->state == TASK_RUNNING) {
			continue;
		}
		time_t from = plan_tasks[i].available_from > now ? plan_tasks[i].available_from : now;
		const char *reason = NULL;
		time_t start = indigo_scheduler_points_next(&PRIVATE_DATA->sky, &task->points, &task->header, from, plan_tasks[i].duration, end, &reason);
		if (start > 0 || reason == NULL) {
			reason = "no time left tonight";
		}
		unplanned[plan_slots[i]] = true;
		reasons[plan_slots[i]] = reason;
	}
	bool tasks_changed = false;
	for (int slot = 0; slot < MAX_TASKS; slot++) {
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		const char *reason = unplanned[slot] ? reasons[slot] : "";
		if (task->unplanned != unplanned[slot] || strcmp(task->unplanned_reason, reason)) {
			task->unplanned = unplanned[slot];
			INDIGO_COPY_VALUE(task->unplanned_reason, reason);
			tasks_changed = true;
		}
	}
	PRIVATE_DATA->plan_changed = false;
	publish_plan(device, labels, states, items);
	if (tasks_changed) {
		update_task_state_property(device);
	}
	if (PRIVATE_DATA->reason_follows_plan) {
		set_next_run_reason(device);
	}
	update_current(device);
}

// REASON while the scheduler waits for the plan: its first task run that is not running, or that no task can run tonight; every new plan updates it until another reason replaces it
static void set_next_run_reason(indigo_device *device) {
	int first = plan_first_task_run(plan_run_count);
	if (first < 0) {
		set_reason(device, "no task can run tonight");
	} else {
		char reason[INDIGO_VALUE_SIZE];
		struct tm at;
		time_t start = plan_runs[first].start;
		indigo_gmtime(&start, &at);
		snprintf(reason, sizeof(reason), "%s starts at %02d:%02d UTC, as planned", PRIVATE_DATA->tasks[plan_slots[plan_runs[first].task]].header.name, at.tm_hour, at.tm_min);
		set_reason(device, reason);
	}
	PRIVATE_DATA->reason_follows_plan = true;
}

// VISIBILITY at a decision: the plan's first task run starts at its planned time; returns the slot to start, or -1 with the reason while the plan waits
static int select_planned(indigo_device *device, time_t now, const bool *candidates, int best) {
	// a planned run that is due starts when its task can start and no input of the plan changed, before the plan is computed again: a plan computed at its start or a second after it may move it later
	int due = plan_first_task_run(plan_run_count);
	if (!PRIVATE_DATA->plan_changed && due >= 0 && now >= plan_runs[due].start && candidates[plan_slots[plan_runs[due].task]]) {
		return plan_slots[plan_runs[due].task];
	}
	// a planned run that cannot start when it is due, for example after a missed start, is planned once more; without a startable plan the best task starts
	for (int attempt = 0; attempt < 2; attempt++) {
		if (PRIVATE_DATA->plan_dirty) {
			update_plan(device, now);
			PRIVATE_DATA->plan_dirty = false;
			PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
		}
		int first = plan_first_task_run(plan_run_count);
		if (first < 0) {
			return best;
		}
		int slot = plan_slots[plan_runs[first].task];
		time_t start = plan_runs[first].start;
		if (now < start) {
			set_next_run_reason(device);
			// the next check comes at the planned start, so the run starts on time
			double check = indigo_monotonic_time() + (double)(start - now);
			if (check < PRIVATE_DATA->next_check) {
				PRIVATE_DATA->next_check = check;
			}
			return -1;
		}
		if (candidates[slot]) {
			return slot;
		}
		PRIVATE_DATA->plan_dirty = true;
	}
	return best;
}

// the VISIBILITY plan stays while nothing changes and its first run starts after the running task or hook is expected to end
static bool visibility_plan_valid(indigo_device *device, time_t now) {
	if (PRIVATE_DATA->plan_dirty || !visibility_plan_kept(device) || PRIVATE_DATA->plan_first_run == 0) {
		return false;
	}
	time_t from = now;
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current >= 0) {
		time_t end = PRIVATE_DATA->run_start + task_duration(PRIVATE_DATA->tasks + PRIVATE_DATA->current, NULL);
		if (end > from) {
			from = end;
		}
	}
	return PRIVATE_DATA->plan_first_run >= from;
}

static void process(indigo_device *device) {
	time_t now = time(NULL);
	// a changed MERIDIAN_FLIP replans
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	if (observed->flip_generation != PRIVATE_DATA->plan_flip_generation) {
		PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	}
	pthread_mutex_unlock(&observed->mutex);
	bool plan = PRIVATE_DATA->plan_dirty || indigo_monotonic_time() >= PRIVATE_DATA->plan_due;
	refresh_sky(device, now);
	refresh_nights(device, now);
	process_agents(device);
	process_library(device);
	process_owner(device);
	process_estimation(device);
	if (PRIVATE_DATA->phase == RUN_IDLE || PRIVATE_DATA->dirty || indigo_monotonic_time() >= PRIVATE_DATA->next_check) {
		update_task_states(device, now);
	}
	evaluate_safety(device, now);
	if (PRIVATE_DATA->started && PRIVATE_DATA->hold == HOLD_NONE && PRIVATE_DATA->unsafe_now) {
		enter_hold(device);
	}
	// a stop finished in this pass lets late updates of the aborted sequence arrive before the next start
	bool stopped_now = false;
	switch (PRIVATE_DATA->phase) {
		case RUN_STARTING:
			process_starting(device);
			break;
		case RUN_RUNNING:
			process_running(device, now);
			break;
		case RUN_STOPPING:
			process_stopping(device);
			stopped_now = PRIVATE_DATA->phase == RUN_IDLE;
			break;
		case RUN_IDLE:
			break;
	}
	if (PRIVATE_DATA->phase == RUN_IDLE && !stopped_now) {
		process_idle(device, now);
	}
	refresh(device);
	// a valid VISIBILITY plan is kept, it is not computed again at every check
	if (plan && !PRIVATE_DATA->plan_dirty && visibility_plan_valid(device, now)) {
		PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	} else if (plan || PRIVATE_DATA->plan_dirty) {
		update_plan(device, now);
		PRIVATE_DATA->plan_dirty = false;
		PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	}
	// history entries leave the window of the timeline at the regular check, also while a task runs
	if (plan || PRIVATE_DATA->timeline_dirty) {
		update_timeline(device);
	}
	if (PRIVATE_DATA->save_due > 0 && indigo_monotonic_time() >= PRIVATE_DATA->save_due) {
		save_config(device);
	}
}

// the next tick is queued under command_mutex like a request, so stop_commands() either removes it or it is not queued at all
static void tick_handler(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	bool shutting_down = PRIVATE_DATA->shutting_down;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	if (shutting_down) {
		return;
	}
	process(device);
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	if (!PRIVATE_DATA->shutting_down) {
		indigo_execute_handler_in(device, TICK_INTERVAL, tick_handler);
	}
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
}

// -------------------------------------------------------------------------------- Commands

static void reject(indigo_device *device, indigo_property *property, const char *format, ...) {
	char message[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(message, sizeof(message), format, args);
	va_end(args);
	property->state = INDIGO_ALERT_STATE;
	indigo_update_property(device, property, "%s", message);
}

// the observed state of a replaced agent is forgotten as if the old one had been deleted, and the bus is enumerated again to learn the new one
static void apply_agent_changes(indigo_device *device, const bool *changed) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	for (int role = 0; role < ROLE_COUNT; role++) {
		if (changed[role]) {
			INDIGO_COPY_NAME(observed->agents[role], agent_name(device, (agent_role)role));
		}
	}
	if (changed[ROLE_SCRIPTING]) {
		observed->scripting_present = false;
		observed->sequencer_present = false;
		observed->sequence_state = INDIGO_IDLE_STATE;
		observed->owner_defined = false;
		memset(observed->owner, 0, sizeof(observed->owner));
		observed->owner_script_count = 0;
		observed->agents_busy &= ~AGENT_SOLVER_BUSY;
		if (observed->flip_enabled) {
			observed->flip_enabled = false;
			observed->flip_generation++;
		}
	}
	if (changed[ROLE_IMAGER]) {
		observed->imager_known = false;
		observed->agents_busy &= ~AGENT_IMAGER_BUSY;
	}
	if (changed[ROLE_MOUNT]) {
		observed->site_known = false;
		observed->agents_busy &= ~AGENT_MOUNT_BUSY;
	}
	if (changed[ROLE_GUIDER]) {
		observed->agents_busy &= ~AGENT_GUIDER_BUSY;
	}
	if (changed[ROLE_AUX]) {
		observed->safety_defined = false;
		observed->safety_light = INDIGO_IDLE_STATE;
		observed->safety_seen = false;
	}
	if (changed[ROLE_SOLVER]) {
		observed->agents_busy &= ~AGENT_SOLVER_BUSY;
	}
	pthread_mutex_unlock(&observed->mutex);
	if (changed[ROLE_SCRIPTING]) {
		PRIVATE_DATA->library_sent = 0;
	}
	if (changed[ROLE_IMAGER]) {
		PRIVATE_DATA->original_valid = false;
	}
	if (agent_client != NULL) {
		indigo_property all_properties;
		memset(&all_properties, 0, sizeof(all_properties));
		indigo_enumerate_properties(agent_client, &all_properties);
	}
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

// a change of AGENT_SCHEDULER_AGENTS, typed or made by a selector, which is answered with Alert when the change is refused; nothing is applied then
static bool change_agents(indigo_device *device, indigo_property *request, bool config_reader, indigo_property *selector) {
	indigo_property *answer = selector != NULL ? selector : AGENTS_PROPERTY;
	char values[ROLE_COUNT][INDIGO_VALUE_SIZE];
	for (int role = 0; role < ROLE_COUNT; role++) {
		INDIGO_COPY_VALUE(values[role], agent_name(device, (agent_role)role));
	}
	for (int i = 0; i < request->count; i++) {
		for (int role = 0; role < ROLE_COUNT; role++) {
			if (!strcmp(request->items[i].name, role_item_names[role])) {
				INDIGO_COPY_VALUE(values[role], indigo_get_text_item_value(request->items + i));
			}
		}
	}
	// the owner, the context of the running task, the busy agents and the abort belong to the agents at START; the scheduler always attaches stopped
	if (!config_reader && (PRIVATE_DATA->started || PRIVATE_DATA->phase != RUN_IDLE)) {
		reject(device, answer, "The agents cannot be changed while the scheduler runs, stop it first");
		return false;
	}
	for (int role = 0; role < ROLE_COUNT; role++) {
		if (*values[role] == 0) {
			if (role != ROLE_SOLVER) {
				reject(device, answer, "Agents rejected: the %s must be given", role_nouns[role]);
				return false;
			}
		} else if (strlen(values[role]) >= INDIGO_NAME_SIZE || !role_matches((agent_role)role, values[role]) || has_control_character(values[role])) {
			reject(device, answer, "Agents rejected: '%s' is not a valid %s name", values[role], role_nouns[role]);
			return false;
		}
	}
	bool changed[ROLE_COUNT];
	bool any = false;
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	for (int role = 0; role < ROLE_COUNT; role++) {
		changed[role] = strcmp(values[role], agent_name(device, (agent_role)role)) != 0;
		if (changed[role]) {
			indigo_set_text_item_value(AGENTS_PROPERTY->items + role, values[role]);
			any = true;
		}
	}
	AGENTS_PROPERTY->state = INDIGO_OK_STATE;
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	indigo_update_property(device, AGENTS_PROPERTY, NULL);
	if (!config_reader) {
		schedule_save(device);
	}
	if (any) {
		apply_agent_changes(device, changed);
	}
	for (int role = 0; role < ROLE_COUNT; role++) {
		update_selector(device, (agent_role)role);
	}
	return true;
}

// a selected item writes its agent into AGENT_SCHEDULER_AGENTS, AUTOMATIC clears the solver; a request that selects no listed item changes nothing
static void select_agent(indigo_device *device, agent_role role, indigo_property *request, bool config_reader) {
	indigo_property *selector = AGENT_LIST_PROPERTY(role);
	char chosen[INDIGO_NAME_SIZE] = "";
	bool found = false;
	for (int i = 0; i < request->count && !found; i++) {
		if (!request->items[i].sw.value) {
			continue;
		}
		for (int j = 0; j < selector->count && !found; j++) {
			if (!strcmp(request->items[i].name, selector->items[j].name)) {
				found = true;
				INDIGO_COPY_NAME(chosen, role == ROLE_SOLVER && j == 0 ? "" : selector->items[j].name);
			}
		}
		break;
	}
	if (!found) {
		reject(device, selector, "Select one of the listed agents");
		return;
	}
	indigo_property *change = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_AGENTS_PROPERTY_NAME, AGENTS_GROUP, "Agents", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
	indigo_init_text_item(change->items, role_item_names[role], role_item_labels[role], chosen);
	change_agents(device, change, config_reader, selector);
	indigo_release_property(change);
}

// a change of the altitude limits rebuilds the sky checks of all tasks; a minimum at or above the maximum refuses the whole change
static void change_settings(indigo_device *device, indigo_property *request, bool config_reader) {
	double min_altitude = SETTINGS_MIN_ALTITUDE_ITEM->number.value, max_altitude = SETTINGS_MAX_ALTITUDE_ITEM->number.value;
	double new_min = min_altitude, new_max = max_altitude;
	for (int i = 0; i < request->count; i++) {
		if (!strcmp(request->items[i].name, SETTINGS_MIN_ALTITUDE_ITEM->name)) {
			new_min = request->items[i].number.value;
		} else if (!strcmp(request->items[i].name, SETTINGS_MAX_ALTITUDE_ITEM->name)) {
			new_max = request->items[i].number.value;
		}
	}
	if (new_min >= new_max) {
		reject(device, SETTINGS_PROPERTY, "Settings rejected: the minimum altitude %g° must be lower than the maximum altitude %g°", new_min, new_max);
		return;
	}
	indigo_property_copy_values(SETTINGS_PROPERTY, request, false);
	SETTINGS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, SETTINGS_PROPERTY, NULL);
	if (!config_reader) {
		schedule_save(device);
	}
	if (SETTINGS_MIN_ALTITUDE_ITEM->number.value != min_altitude || SETTINGS_MAX_ALTITUDE_ITEM->number.value != max_altitude) {
		set_altitude_limits(device);
		for (int i = 0; i < MAX_TASKS; i++) {
			if (PRIVATE_DATA->tasks[i].used) {
				build_target(device, PRIVATE_DATA->tasks + i);
			}
		}
	}
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void add_task(indigo_device *device, indigo_property *request, bool config_reader) {
	indigo_item *text_item = indigo_get_item(request, AGENT_SCHEDULER_ADD_TASK_TASK_ITEM_NAME);
	indigo_item *status_item = indigo_get_item(request, AGENT_SCHEDULER_ADD_TASK_STATUS_ITEM_NAME);
	const char *text = text_item ? indigo_get_text_item_value(text_item) : "";
	indigo_set_text_item_value(ADD_TASK_TASK_ITEM, "");
	indigo_set_text_item_value(ADD_TASK_STATUS_ITEM, "");
	scheduler_header header;
	char error[INDIGO_VALUE_SIZE];
	if (!indigo_scheduler_parse_header(text, &header, NULL, error, sizeof(error))) {
		if (config_reader) {
			if (*header.name) {
				indigo_send_message(device, NULL, "The saved task '%s' was skipped: %s", header.name, error);
			} else {
				indigo_send_message(device, NULL, "A saved task was skipped: %s", error);
			}
		}
		reject(device, ADD_TASK_PROPERTY, "Task rejected: %s", error);
		return;
	}
	if (name_taken(device, header.name, -1)) {
		reject(device, ADD_TASK_PROPERTY, "Task rejected: a task named '%s' already exists", header.name);
		return;
	}
	int slot = create_task(device, text, &header, true);
	if (slot < 0) {
		reject(device, ADD_TASK_PROPERTY, "Task rejected: at most %d tasks can be stored", MAX_TASKS);
		return;
	}
	if (config_reader && status_item && *indigo_get_text_item_value(status_item)) {
		apply_status(PRIVATE_DATA->tasks + slot, indigo_get_text_item_value(status_item));
	} else {
		schedule_save(device);
	}
	ADD_TASK_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, ADD_TASK_PROPERTY, NULL);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void edit_task(indigo_device *device, int slot, indigo_property *request) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	indigo_item *text_item = indigo_get_item(request, AGENT_SCHEDULER_TASK_TASK_ITEM_NAME);
	const char *text = text_item ? indigo_get_text_item_value(text_item) : "";
	scheduler_header header;
	char error[INDIGO_VALUE_SIZE];
	if (!indigo_scheduler_parse_header(text, &header, NULL, error, sizeof(error))) {
		reject(device, task->property, "Edit rejected: %s", error);
		return;
	}
	if (name_taken(device, header.name, slot)) {
		reject(device, task->property, "Edit rejected: a task named '%s' already exists", header.name);
		return;
	}
	if (task->state == TASK_RUNNING || (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot)) {
		free(task->pending_text);
		task->pending_text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
		task->pending_header = header;
		task->property->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, task->property, "The edit of '%s' takes effect after the task ends", task->header.name);
		return;
	}
	replace_text(device, slot, text, &header);
	schedule_save(device);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void delete_task(indigo_device *device, indigo_property *request) {
	indigo_item *item = indigo_get_item(request, AGENT_SCHEDULER_DELETE_TASK_NAME_ITEM_NAME);
	const char *name = item ? indigo_get_text_item_value(item) : "";
	indigo_set_text_item_value(DELETE_TASK_NAME_ITEM, "");
	int slot = find_task(device, name);
	if (slot < 0) {
		reject(device, DELETE_TASK_PROPERTY, "Task '%s' not found", name);
		return;
	}
	if (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot) {
		if (PRIVATE_DATA->phase == RUN_STOPPING) {
			PRIVATE_DATA->stop = STOP_DELETE;
		} else {
			begin_stop(device, STOP_DELETE);
		}
	} else {
		remove_task(device, slot);
		schedule_save(device);
	}
	DELETE_TASK_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, DELETE_TASK_PROPERTY, NULL);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void urgent_task(indigo_device *device, indigo_property *request) {
	indigo_item *text_item = indigo_get_item(request, AGENT_SCHEDULER_URGENT_TASK_TASK_ITEM_NAME);
	const char *text = text_item ? indigo_get_text_item_value(text_item) : "";
	indigo_set_text_item_value(URGENT_TASK_TASK_ITEM, "");
	scheduler_header header;
	char error[INDIGO_VALUE_SIZE];
	if (!indigo_scheduler_parse_header(text, &header, NULL, error, sizeof(error))) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: %s", error);
		return;
	}
	if (name_taken(device, header.name, -1)) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: a task named '%s' already exists", header.name);
		return;
	}
	if (header.priority_class == SCHEDULER_PRIORITY_HOOK) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: an urgent task cannot be a hook");
		return;
	}
	header.priority_class = SCHEDULER_PRIORITY_URGENT;
	int slot = create_task(device, text, &header, false);
	if (slot < 0) {
		reject(device, URGENT_TASK_PROPERTY, "Urgent task rejected: too many tasks");
		return;
	}
	URGENT_TASK_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, URGENT_TASK_PROPERTY, PRIVATE_DATA->started ? NULL : "Urgent task queued, but the scheduler is not running");
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static bool task_is_running(indigo_device *device, int slot) {
	return PRIVATE_DATA->tasks[slot].state == TASK_RUNNING || (PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current == slot);
}

static void reset_task(scheduler_task *task) {
	task->state = TASK_QUEUED;
	task->waiting_reason[0] = 0;
	task->runs = 0;
	task->retries_used = 0;
	task->delay_until = 0;
	if (task->script_error) {
		task->script_error = false;
		task->estimate_needed = true;
	}
}

// every task but a running one, the order of the urgent tasks is kept
static void reset_all_tasks(indigo_device *device) {
	int count = 0;
	const char *running = NULL;
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (!task->used) {
			continue;
		}
		if (task_is_running(device, i)) {
			running = task->header.name;
			continue;
		}
		reset_task(task);
		count++;
	}
	TASK_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
	if (running) {
		indigo_update_property(device, TASK_COMMAND_PROPERTY, "Tasks reset: %d, '%s' is running and was not reset", count, running);
	} else {
		indigo_update_property(device, TASK_COMMAND_PROPERTY, "Tasks reset: %d", count);
	}
}

// every stored and urgent task but the hook tasks (named as hooks or of the hook class), only while the scheduler is stopped
static void delete_all_tasks(indigo_device *device) {
	if (PRIVATE_DATA->started || PRIVATE_DATA->phase != RUN_IDLE) {
		reject(device, TASK_COMMAND_PROPERTY, "Tasks can be deleted all at once only while the scheduler is stopped");
		return;
	}
	int count = 0, kept = 0;
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (!task->used) {
			continue;
		}
		if (is_hook(device, task)) {
			kept++;
			continue;
		}
		remove_task(device, i);
		count++;
	}
	TASK_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
	if (kept) {
		indigo_update_property(device, TASK_COMMAND_PROPERTY, "Tasks deleted: %d, hook tasks kept: %d", count, kept);
	} else {
		indigo_update_property(device, TASK_COMMAND_PROPERTY, "Tasks deleted: %d", count);
	}
}

static void task_command(indigo_device *device, indigo_property *request) {
	indigo_property_copy_values(TASK_COMMAND_PROPERTY, request, false);
	const char *name = indigo_get_text_item_value(TASK_NAME_NAME_ITEM);
	bool reset = TASK_COMMAND_RESET_ITEM->sw.value, enable = TASK_COMMAND_ENABLE_ITEM->sw.value, disable = TASK_COMMAND_DISABLE_ITEM->sw.value, up = TASK_COMMAND_UP_ITEM->sw.value, down = TASK_COMMAND_DOWN_ITEM->sw.value, reset_all = TASK_COMMAND_RESET_ALL_ITEM->sw.value, delete_all = TASK_COMMAND_DELETE_ALL_ITEM->sw.value;
	for (int i = 0; i < TASK_COMMAND_PROPERTY->count; i++) {
		TASK_COMMAND_PROPERTY->items[i].sw.value = false;
	}
	if (reset_all || delete_all) {
		if (reset_all) {
			reset_all_tasks(device);
		} else {
			delete_all_tasks(device);
		}
		schedule_save(device);
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		return;
	}
	int slot = find_task(device, name);
	if (slot < 0) {
		reject(device, TASK_COMMAND_PROPERTY, "Task '%s' not found", name);
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	int index = order_index(device, slot);
	if (reset) {
		if (task_is_running(device, slot)) {
			reject(device, TASK_COMMAND_PROPERTY, "Task '%s' is running and cannot be reset", name);
			return;
		}
		reset_task(task);
		task->urgent_order = ++PRIVATE_DATA->urgent_counter;
	} else if (enable) {
		task->disabled = false;
	} else if (disable) {
		task->disabled = true;
	} else if (up && index > 0) {
		PRIVATE_DATA->order[index] = PRIVATE_DATA->order[index - 1];
		PRIVATE_DATA->order[index - 1] = slot;
	} else if (down && index >= 0 && index < PRIVATE_DATA->order_count - 1) {
		PRIVATE_DATA->order[index] = PRIVATE_DATA->order[index + 1];
		PRIVATE_DATA->order[index + 1] = slot;
	}
	TASK_COMMAND_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, TASK_COMMAND_PROPERTY, NULL);
	schedule_save(device);
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

static void control(indigo_device *device, indigo_property *request) {
	indigo_property_copy_values(CONTROL_PROPERTY, request, false);
	bool start = CONTROL_START_ITEM->sw.value, stop = CONTROL_STOP_ITEM->sw.value, abort = CONTROL_ABORT_ITEM->sw.value;
	CONTROL_START_ITEM->sw.value = CONTROL_STOP_ITEM->sw.value = CONTROL_ABORT_ITEM->sw.value = false;
	CONTROL_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, CONTROL_PROPERTY, NULL);
	if (start) {
		bool postponed = false;
		if (!PRIVATE_DATA->started) {
			// the startup hook runs once per start, before the first task
			PRIVATE_DATA->startup_pending = *indigo_get_text_item_value(HOOKS_STARTUP_ITEM) != 0;
			PRIVATE_DATA->shutdown_ran = false;
			PRIVATE_DATA->idle_since = 0;
			PRIVATE_DATA->idle_hook_done = false;
			PRIVATE_DATA->idle_hook_reported = false;
			// START finds the night anew and begins without standby
			indigo_scheduler_night_reset(&PRIVATE_DATA->night_state);
			PRIVATE_DATA->standby = false;
			PRIVATE_DATA->chain_slot = -1;
			PRIVATE_DATA->notice = NIGHT_NOTICE_NONE;
			// the Imager Agent as it is now is where the runs come back to
			if (PRIVATE_DATA->phase == RUN_IDLE) {
				capture_original(device);
			}
			// the start waits until the conditions have been safe for SAFE_DELAY; it has prepared nothing, so no unsafe hook runs
			time_t now = time(NULL);
			evaluate_safety(device, now);
			PRIVATE_DATA->hold = hold_safe(device, now) ? HOLD_NONE : HOLD_START;
			PRIVATE_DATA->unsafe_hook_done = PRIVATE_DATA->hand_abort_done = true;
			postponed = PRIVATE_DATA->hold == HOLD_START;
		}
		PRIVATE_DATA->started = true;
		PRIVATE_DATA->stop_requested = false;
		// the sequencer is taken at once, also after a release by hand, which lasts until this START
		PRIVATE_DATA->owner_held = true;
		PRIVATE_DATA->owner_released = false;
		PRIVATE_DATA->owner_sent = 0;
		pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
		PRIVATE_DATA->manual_release_baseline = PRIVATE_DATA->observed.manual_releases;
		pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
		set_scheduler_state(device, INDIGO_BUSY_STATE, postponed ? "Unsafe conditions, the start waits for safe conditions" : "Scheduler started");
	} else if (stop) {
		if (PRIVATE_DATA->started) {
			request_stop(device, INDIGO_OK_STATE, "Scheduler stopped");
			if (PRIVATE_DATA->phase != RUN_IDLE) {
				indigo_send_message(device, NULL, "The scheduler stops after the running task");
			}
		}
	} else if (abort) {
		if (PRIVATE_DATA->phase != RUN_STOPPING || PRIVATE_DATA->stop != STOP_FAILURE) {
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
		}
		if (PRIVATE_DATA->phase == RUN_STARTING || PRIVATE_DATA->phase == RUN_RUNNING) {
			begin_stop(device, STOP_ABORT);
		} else if (PRIVATE_DATA->phase == RUN_STOPPING && PRIVATE_DATA->stop == STOP_PREEMPT) {
			PRIVATE_DATA->stop = STOP_ABORT;
		}
		if (PRIVATE_DATA->started) {
			request_stop(device, INDIGO_ALERT_STATE, "Scheduler aborted");
		} else {
			stop_scheduler(device, INDIGO_ALERT_STATE, "Scheduler aborted");
		}
	}
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
}

// stops the handler queue; requests that never ran are released and new ones are ignored
static void stop_commands(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	PRIVATE_DATA->shutting_down = true;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	// returns after a running handler has finished
	indigo_cancel_pending_handlers(device);
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	while (PRIVATE_DATA->commands != NULL) {
		scheduler_command *command = PRIVATE_DATA->commands;
		PRIVATE_DATA->commands = command->next;
		indigo_release_property(command->property);
		free(command);
	}
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
}

static void command_handler(indigo_device *device, void *data) {
	scheduler_command *command = data;
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	if (command->previous != NULL) {
		command->previous->next = command->next;
	} else {
		PRIVATE_DATA->commands = command->next;
	}
	if (command->next != NULL) {
		command->next->previous = command->previous;
	}
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	indigo_property *request = command->property;
	// INDIGO publishes only updates that change something, so the request is acknowledged as Busy first
	if (command->target->defined) {
		command->target->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, command->target, NULL);
	}
	if (indigo_property_match_changeable(ADD_TASK_PROPERTY, request)) {
		add_task(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(DELETE_TASK_PROPERTY, request)) {
		delete_task(device, request);
	} else if (indigo_property_match_changeable(URGENT_TASK_PROPERTY, request)) {
		urgent_task(device, request);
	} else if (indigo_property_match_changeable(TASK_NAME_PROPERTY, request)) {
		indigo_property_copy_values(TASK_NAME_PROPERTY, request, false);
		TASK_NAME_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, TASK_NAME_PROPERTY, NULL);
	} else if (indigo_property_match_changeable(TASK_COMMAND_PROPERTY, request)) {
		task_command(device, request);
	} else if (indigo_property_match_changeable(CONTROL_PROPERTY, request)) {
		control(device, request);
	} else if (indigo_property_match_changeable(HOOKS_PROPERTY, request)) {
		indigo_property_copy_values(HOOKS_PROPERTY, request, false);
		HOOKS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, HOOKS_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		// a task named as a hook, or no longer named, is judged again
		for (int i = 0; i < MAX_TASKS; i++) {
			if (PRIVATE_DATA->tasks[i].used) {
				update_reachability(device, PRIVATE_DATA->tasks + i);
			}
		}
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	} else if (indigo_property_match_changeable(CLEAR_HISTORY_PROPERTY, request)) {
		PRIVATE_DATA->history_count = 0;
		PRIVATE_DATA->urgent_done = PRIVATE_DATA->urgent_failed = 0;
		update_history_property(device);
		CLEAR_HISTORY_ITEM->sw.value = false;
		CLEAR_HISTORY_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CLEAR_HISTORY_PROPERTY, NULL);
		schedule_save(device);
	} else if (indigo_property_match_changeable(TIMELINE_HISTORY_WINDOW_PROPERTY, request)) {
		indigo_property_copy_values(TIMELINE_HISTORY_WINDOW_PROPERTY, request, false);
		TIMELINE_HISTORY_WINDOW_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, TIMELINE_HISTORY_WINDOW_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->timeline_dirty = true;
	} else if (indigo_property_match_changeable(RESTORE_HISTORY_PROPERTY, request)) {
		if (command->config_reader) {
			indigo_item *item = indigo_get_item(request, AGENT_SCHEDULER_RESTORE_HISTORY_ENTRIES_ITEM_NAME);
			restore_history(device, item ? indigo_get_text_item_value(item) : "");
			RESTORE_HISTORY_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, RESTORE_HISTORY_PROPERTY, NULL);
		} else {
			reject(device, RESTORE_HISTORY_PROPERTY, "The history is restored only from the configuration");
		}
	} else if (indigo_property_match_changeable(NIGHT_PROPERTY, request)) {
		indigo_property_copy_values(NIGHT_PROPERTY, request, false);
		NIGHT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, NIGHT_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	} else if (indigo_property_match_changeable(STRATEGY_PROPERTY, request)) {
		indigo_property_copy_values(STRATEGY_PROPERTY, request, false);
		STRATEGY_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, STRATEGY_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->visibility_count = 0;
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	} else if (indigo_property_match_changeable(SAFETY_MISSING_PROPERTY, request)) {
		indigo_property_copy_values(SAFETY_MISSING_PROPERTY, request, false);
		SAFETY_MISSING_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, SAFETY_MISSING_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	} else if (indigo_property_match_changeable(SETTINGS_PROPERTY, request)) {
		change_settings(device, request, command->config_reader);
	} else if (indigo_property_match_changeable(DATA_PROPERTY, request)) {
		indigo_property_copy_values(DATA_PROPERTY, request, false);
		DATA_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, DATA_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
	} else if (indigo_property_match_changeable(DATA_DIR_PROPERTY, request)) {
		indigo_property_copy_values(DATA_DIR_PROPERTY, request, false);
		DATA_DIR_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, DATA_DIR_PROPERTY, NULL);
		if (!command->config_reader) {
			schedule_save(device);
		}
	} else if (indigo_property_match_changeable(AGENTS_PROPERTY, request)) {
		change_agents(device, request, command->config_reader, NULL);
	} else {
		bool selected = false;
		for (int role = 0; role < ROLE_COUNT && !selected; role++) {
			if (indigo_property_match_changeable(AGENT_LIST_PROPERTY(role), request)) {
				select_agent(device, (agent_role)role, request, command->config_reader);
				selected = true;
			}
		}
		for (int i = 0; i < MAX_TASKS && !selected; i++) {
			scheduler_task *task = PRIVATE_DATA->tasks + i;
			if (task->used && task->stored && indigo_property_match_changeable(task->property, request)) {
				edit_task(device, i, request);
				break;
			}
		}
	}
	indigo_release_property(request);
	free(command);
	process(device);
}

// -------------------------------------------------------------------------------- INDIGO agent device implementation

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result agent_device_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_AGENT) == INDIGO_OK) {
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_ADD_TASK
		ADD_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADD_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Add task", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (ADD_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(ADD_TASK_TASK_ITEM, AGENT_SCHEDULER_ADD_TASK_TASK_ITEM_NAME, "Task", "");
		indigo_init_text_item(ADD_TASK_STATUS_ITEM, AGENT_SCHEDULER_ADD_TASK_STATUS_ITEM_NAME, "Status (configuration only)", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DELETE_TASK
		DELETE_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DELETE_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Delete task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (DELETE_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(DELETE_TASK_NAME_ITEM, AGENT_SCHEDULER_DELETE_TASK_NAME_ITEM_NAME, "Name", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_URGENT_TASK
		URGENT_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_URGENT_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Submit urgent task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (URGENT_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(URGENT_TASK_TASK_ITEM, AGENT_SCHEDULER_URGENT_TASK_TASK_ITEM_NAME, "Task", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_STATE
		TASK_STATE_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_SCHEDULER_TASK_STATE_PROPERTY_NAME, SCHEDULER_GROUP, "Tasks", INDIGO_OK_STATE, MAX_TASKS);
		if (TASK_STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		TASK_STATE_PROPERTY->count = 0;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_NAME
		TASK_NAME_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_TASK_NAME_PROPERTY_NAME, SCHEDULER_GROUP, "Selected task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (TASK_NAME_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(TASK_NAME_NAME_ITEM, AGENT_SCHEDULER_TASK_NAME_NAME_ITEM_NAME, "Name", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_COMMAND
		TASK_COMMAND_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_TASK_COMMAND_PROPERTY_NAME, SCHEDULER_GROUP, "Task command", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 7);
		if (TASK_COMMAND_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(TASK_COMMAND_RESET_ITEM, AGENT_SCHEDULER_TASK_COMMAND_RESET_ITEM_NAME, "Reset", false);
		indigo_init_switch_item(TASK_COMMAND_ENABLE_ITEM, AGENT_SCHEDULER_TASK_COMMAND_ENABLE_ITEM_NAME, "Enable", false);
		indigo_init_switch_item(TASK_COMMAND_DISABLE_ITEM, AGENT_SCHEDULER_TASK_COMMAND_DISABLE_ITEM_NAME, "Disable", false);
		indigo_init_switch_item(TASK_COMMAND_UP_ITEM, AGENT_SCHEDULER_TASK_COMMAND_MOVE_UP_ITEM_NAME, "Move up", false);
		indigo_init_switch_item(TASK_COMMAND_DOWN_ITEM, AGENT_SCHEDULER_TASK_COMMAND_MOVE_DOWN_ITEM_NAME, "Move down", false);
		indigo_init_switch_item(TASK_COMMAND_RESET_ALL_ITEM, AGENT_SCHEDULER_TASK_COMMAND_RESET_ALL_ITEM_NAME, "Reset all", false);
		indigo_init_switch_item(TASK_COMMAND_DELETE_ALL_ITEM, AGENT_SCHEDULER_TASK_COMMAND_DELETE_ALL_ITEM_NAME, "Delete all", false);
		INDIGO_COPY_VALUE(TASK_COMMAND_RESET_ALL_ITEM->hints, "warn_on_set:\"Reset the progress of all tasks?\";");
		INDIGO_COPY_VALUE(TASK_COMMAND_DELETE_ALL_ITEM->hints, "warn_on_set:\"Delete all tasks except the hooks?\";");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_CONTROL
		CONTROL_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_CONTROL_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduler control", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 3);
		if (CONTROL_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(CONTROL_START_ITEM, AGENT_SCHEDULER_CONTROL_START_ITEM_NAME, "Start", false);
		indigo_init_switch_item(CONTROL_STOP_ITEM, AGENT_SCHEDULER_CONTROL_STOP_ITEM_NAME, "Stop after the running task", false);
		indigo_init_switch_item(CONTROL_ABORT_ITEM, AGENT_SCHEDULER_CONTROL_ABORT_ITEM_NAME, "Abort", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_STATE
		STATE_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_STATE_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduler state", INDIGO_IDLE_STATE, INDIGO_RO_PERM, 5);
		if (STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(STATE_DONE_ITEM, AGENT_SCHEDULER_STATE_DONE_ITEM_NAME, "Done", 0, MAX_TASKS, 1, 0);
		indigo_init_number_item(STATE_FAILED_ITEM, AGENT_SCHEDULER_STATE_FAILED_ITEM_NAME, "Failed or expired", 0, MAX_TASKS, 1, 0);
		indigo_init_number_item(STATE_URGENT_DONE_ITEM, AGENT_SCHEDULER_STATE_URGENT_DONE_ITEM_NAME, "Urgent done", 0, MAX_URGENT_COUNT, 1, 0);
		indigo_init_number_item(STATE_URGENT_FAILED_ITEM, AGENT_SCHEDULER_STATE_URGENT_FAILED_ITEM_NAME, "Urgent failed or expired", 0, MAX_URGENT_COUNT, 1, 0);
		indigo_init_number_item(STATE_TOTAL_ITEM, AGENT_SCHEDULER_STATE_TOTAL_ITEM_NAME, "Total", 0, MAX_TASKS, 1, 0);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_CURRENT
		CURRENT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_CURRENT_PROPERTY_NAME, SCHEDULER_GROUP, "Current task", INDIGO_OK_STATE, INDIGO_RO_PERM, 2);
		if (CURRENT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(CURRENT_CURRENT_ITEM, AGENT_SCHEDULER_CURRENT_CURRENT_ITEM_NAME, "Running task", "");
		indigo_init_text_item(CURRENT_REASON_ITEM, AGENT_SCHEDULER_CURRENT_REASON_ITEM_NAME, "Waiting because", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_SETTINGS
		SETTINGS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_SETTINGS_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduler settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 14);
		if (SETTINGS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(SETTINGS_IDLE_CHECK_ITEM, AGENT_SCHEDULER_SETTINGS_IDLE_CHECK_INTERVAL_ITEM_NAME, "Check interval (s)", 1, 3600, 1, 30);
		indigo_init_number_item(SETTINGS_STOP_TIMEOUT_ITEM, AGENT_SCHEDULER_SETTINGS_STOP_TIMEOUT_ITEM_NAME, "Stop timeout (s)", 1, 3600, 1, 60);
		indigo_init_number_item(SETTINGS_START_TIMEOUT_ITEM, AGENT_SCHEDULER_SETTINGS_START_TIMEOUT_ITEM_NAME, "Start timeout (s)", 1, 600, 1, 10);
		indigo_init_number_item(SETTINGS_SETTING_WEIGHT_ITEM, AGENT_SCHEDULER_SETTINGS_SETTING_WEIGHT_ITEM_NAME, "Setting soonest weight", 0, 4, 0.1, 1);
		indigo_init_number_item(SETTINGS_ALTITUDE_WEIGHT_ITEM, AGENT_SCHEDULER_SETTINGS_ALTITUDE_WEIGHT_ITEM_NAME, "Altitude weight", 0, 4, 0.1, 1);
		indigo_init_number_item(SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM, AGENT_SCHEDULER_SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM_NAME, "Best visibility: meridian flip penalty (min)", 0, 120, 1, 10);
		indigo_init_number_item(SETTINGS_IDLE_HOOK_DELAY_ITEM, AGENT_SCHEDULER_SETTINGS_IDLE_HOOK_DELAY_ITEM_NAME, "Idle hook delay (min)", 0, 1440, 1, 30);
		indigo_init_number_item(SETTINGS_FRAME_OVERHEAD_ITEM, AGENT_SCHEDULER_SETTINGS_FRAME_OVERHEAD_ITEM_NAME, "Estimate overhead per frame (s)", 0, 600, 1, 10);
		indigo_init_number_item(SETTINGS_OPERATION_OVERHEAD_ITEM, AGENT_SCHEDULER_SETTINGS_OPERATION_OVERHEAD_ITEM_NAME, "Estimate overhead per operation (s)", 0, 3600, 1, 120);
		indigo_init_number_item(SETTINGS_NIGHT_START_OFFSET_ITEM, AGENT_SCHEDULER_SETTINGS_NIGHT_START_OFFSET_ITEM_NAME, "Night start offset (min)", -SCHEDULER_NIGHT_OFFSET_LIMIT, SCHEDULER_NIGHT_OFFSET_LIMIT, 1, 0);
		indigo_init_number_item(SETTINGS_NIGHT_END_OFFSET_ITEM, AGENT_SCHEDULER_SETTINGS_NIGHT_END_OFFSET_ITEM_NAME, "Night end offset (min)", -SCHEDULER_NIGHT_OFFSET_LIMIT, SCHEDULER_NIGHT_OFFSET_LIMIT, 1, 0);
		indigo_init_number_item(SETTINGS_SAFE_DELAY_ITEM, AGENT_SCHEDULER_SETTINGS_SAFE_DELAY_ITEM_NAME, "Safe delay (min)", 0, 1440, 0.1, 10);
		indigo_init_number_item(SETTINGS_MIN_ALTITUDE_ITEM, AGENT_SCHEDULER_SETTINGS_MIN_ALTITUDE_ITEM_NAME, "Minimum altitude (°)", 0, 90, 1, 20);
		indigo_init_number_item(SETTINGS_MAX_ALTITUDE_ITEM, AGENT_SCHEDULER_SETTINGS_MAX_ALTITUDE_ITEM_NAME, "Maximum altitude (°)", 0, 90, 1, 90);
		set_altitude_limits(device);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DATA
		DATA_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_DATA_PROPERTY_NAME, SCHEDULER_GROUP, "Observation data", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 3);
		if (DATA_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(DATA_OBJECT_ITEM, AGENT_SCHEDULER_DATA_OBJECT_ITEM_NAME, "Task name as object", true);
		indigo_init_switch_item(DATA_FITS_ITEM, AGENT_SCHEDULER_DATA_FITS_ITEM_NAME, "Task FITS keywords", true);
		indigo_init_switch_item(DATA_FOLDER_ITEM, AGENT_SCHEDULER_DATA_FOLDER_ITEM_NAME, "Folder per task", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DATA_DIR
		DATA_DIR_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DATA_DIR_PROPERTY_NAME, SCHEDULER_GROUP, "Observation data folder", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (DATA_DIR_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(DATA_DIR_BASE_ITEM, AGENT_SCHEDULER_DATA_DIR_BASE_ITEM_NAME, "Base folder (empty = Imager Agent folder)", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_HOOKS
		HOOKS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_HOOKS_PROPERTY_NAME, SCHEDULER_GROUP, "Hooks", INDIGO_OK_STATE, INDIGO_RW_PERM, 8);
		if (HOOKS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(HOOKS_STARTUP_ITEM, AGENT_SCHEDULER_HOOKS_STARTUP_ITEM_NAME, "Startup task", "");
		indigo_init_text_item(HOOKS_SHUTDOWN_ITEM, AGENT_SCHEDULER_HOOKS_SHUTDOWN_ITEM_NAME, "Shutdown task", "");
		indigo_init_text_item(HOOKS_NIGHT_START_ITEM, AGENT_SCHEDULER_HOOKS_NIGHT_START_ITEM_NAME, "Night start task", "");
		indigo_init_text_item(HOOKS_NIGHT_END_ITEM, AGENT_SCHEDULER_HOOKS_NIGHT_END_ITEM_NAME, "Night end task", "");
		indigo_init_text_item(HOOKS_IDLE_ITEM, AGENT_SCHEDULER_HOOKS_IDLE_ITEM_NAME, "Idle task", "");
		indigo_init_text_item(HOOKS_RESUME_ITEM, AGENT_SCHEDULER_HOOKS_RESUME_ITEM_NAME, "Resume task", "");
		indigo_init_text_item(HOOKS_UNSAFE_ITEM, AGENT_SCHEDULER_HOOKS_UNSAFE_ITEM_NAME, "Unsafe task", "");
		indigo_init_text_item(HOOKS_SAFE_ITEM, AGENT_SCHEDULER_HOOKS_SAFE_ITEM_NAME, "Safe task", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_NIGHT
		NIGHT_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_NIGHT_PROPERTY_NAME, SCHEDULER_GROUP, "Night limit", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 3);
		if (NIGHT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(NIGHT_CIVIL_ITEM, AGENT_SCHEDULER_NIGHT_CIVIL_ITEM_NAME, "Civil (Sun below -6°)", false);
		indigo_init_switch_item(NIGHT_NAUTICAL_ITEM, AGENT_SCHEDULER_NIGHT_NAUTICAL_ITEM_NAME, "Nautical (Sun below -12°)", true);
		indigo_init_switch_item(NIGHT_ASTRONOMICAL_ITEM, AGENT_SCHEDULER_NIGHT_ASTRONOMICAL_ITEM_NAME, "Astronomical (Sun below -18°)", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_STRATEGY
		STRATEGY_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_STRATEGY_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduling strategy", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (STRATEGY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(STRATEGY_COMPACT_ITEM, AGENT_SCHEDULER_STRATEGY_COMPACT_ITEM_NAME, "Compact (start tasks as soon as they can run)", true);
		indigo_init_switch_item(STRATEGY_VISIBILITY_ITEM, AGENT_SCHEDULER_STRATEGY_VISIBILITY_ITEM_NAME, "Best visibility (plan runs nearer their culmination)", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_SAFETY_MISSING
		SAFETY_MISSING_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_SAFETY_MISSING_PROPERTY_NAME, SCHEDULER_GROUP, "Missing safety information", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (SAFETY_MISSING_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(SAFETY_MISSING_SAFE_ITEM, AGENT_SCHEDULER_SAFETY_MISSING_SAFE_ITEM_NAME, "Treat as safe", true);
		indigo_init_switch_item(SAFETY_MISSING_UNSAFE_ITEM, AGENT_SCHEDULER_SAFETY_MISSING_UNSAFE_ITEM_NAME, "Treat as unsafe", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_HISTORY
		HISTORY_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_HISTORY_PROPERTY_NAME, SCHEDULER_GROUP, "Run history", INDIGO_OK_STATE, INDIGO_RO_PERM, 1);
		if (HISTORY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(HISTORY_ENTRIES_ITEM, AGENT_SCHEDULER_HISTORY_ENTRIES_ITEM_NAME, "Entries", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW
		TIMELINE_HISTORY_WINDOW_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW_PROPERTY_NAME, SCHEDULER_GROUP, "Timeline history window", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (TIMELINE_HISTORY_WINDOW_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(TIMELINE_HISTORY_WINDOW_HOURS_ITEM, AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW_HOURS_ITEM_NAME, "History in the timeline (h, -1 = all)", -1, 8760, 1, 16);
		CLEAR_HISTORY_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_CLEAR_HISTORY_PROPERTY_NAME, SCHEDULER_GROUP, "Clear history", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (CLEAR_HISTORY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(CLEAR_HISTORY_ITEM, AGENT_SCHEDULER_CLEAR_HISTORY_CLEAR_ITEM_NAME, "Clear", false);
		// used only by the configuration restore, so it is published empty
		RESTORE_HISTORY_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_RESTORE_HISTORY_PROPERTY_NAME, SCHEDULER_GROUP, "Restore history", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (RESTORE_HISTORY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(RESTORE_HISTORY_ITEM, AGENT_SCHEDULER_RESTORE_HISTORY_ENTRIES_ITEM_NAME, "Entries", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_PLAN
		PLAN_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_SCHEDULER_PLAN_PROPERTY_NAME, SCHEDULER_GROUP, "Night plan", INDIGO_OK_STATE, MAX_PLAN_ITEMS);
		if (PLAN_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		PLAN_PROPERTY->count = 0;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TIMELINE
		TIMELINE_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_SCHEDULER_TIMELINE_PROPERTY_NAME, SCHEDULER_GROUP, "Timeline", INDIGO_OK_STATE, MAX_TIMELINE_ITEMS);
		if (TIMELINE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		TIMELINE_PROPERTY->count = 0;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_AGENTS
		AGENTS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_AGENTS_PROPERTY_NAME, AGENTS_GROUP, "Agents", INDIGO_OK_STATE, INDIGO_RW_PERM, ROLE_COUNT);
		if (AGENTS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		for (int role = 0; role < ROLE_COUNT; role++) {
			indigo_init_text_item(AGENTS_PROPERTY->items + role, role_item_names[role], role_item_labels[role], role_defaults[role]);
			INDIGO_COPY_NAME(PRIVATE_DATA->observed.agents[role], role_defaults[role]);
		}
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_<role>_AGENT_LIST
		for (int role = 0; role < ROLE_COUNT; role++) {
			AGENT_LIST_PROPERTY(role) = indigo_init_switch_property(NULL, device->name, role_list_names[role], AGENTS_GROUP, role_list_labels[role], INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, MAX_ROLE_AGENTS + 1);
			if (AGENT_LIST_PROPERTY(role) == NULL) {
				return INDIGO_FAILED;
			}
			AGENT_LIST_PROPERTY(role)->count = 0;
		}
		indigo_init_switch_item(AGENT_LIST_PROPERTY(ROLE_SOLVER)->items, AGENT_SCHEDULER_SOLVER_AGENT_LIST_AUTOMATIC_ITEM_NAME, "Automatic", true);
		AGENT_LIST_PROPERTY(ROLE_SOLVER)->count = 1;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_<n>
		for (int i = 0; i < MAX_TASKS; i++) {
			char name[INDIGO_NAME_SIZE];
			snprintf(name, sizeof(name), AGENT_SCHEDULER_TASK_PROPERTY_NAME, i);
			indigo_property *property = indigo_init_text_property(NULL, device->name, name, TASKS_GROUP, "", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (property == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_text_item_raw(property->items, AGENT_SCHEDULER_TASK_TASK_ITEM_NAME, "Task", "");
			PRIVATE_DATA->tasks[i].property = property;
		}
		// --------------------------------------------------------------------------------
		CONNECTION_PROPERTY->hidden = true;
		CONFIG_PROPERTY->hidden = true;
		PROFILE_PROPERTY->hidden = true;
		pthread_mutex_init(&PRIVATE_DATA->observed.mutex, NULL);
		pthread_mutex_init(&PRIVATE_DATA->property_mutex, NULL);
		pthread_mutex_init(&PRIVATE_DATA->command_mutex, NULL);
		PRIVATE_DATA->observed.sequence_state = INDIGO_IDLE_STATE;
		PRIVATE_DATA->observed.safety_light = INDIGO_IDLE_STATE;
		// a result left on the Scripting Agent by an earlier instance never matches a new token
		PRIVATE_DATA->token = (int)(time(NULL) % 100000) * 1000;
		PRIVATE_DATA->current = -1;
		PRIVATE_DATA->estimate_slot = -1;
		PRIVATE_DATA->chain_slot = -1;
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		// the live properties are defined here, before any handler can change them
		indigo_define_property(device, ADD_TASK_PROPERTY, NULL);
		indigo_define_property(device, DELETE_TASK_PROPERTY, NULL);
		indigo_define_property(device, URGENT_TASK_PROPERTY, NULL);
		indigo_define_property(device, TASK_STATE_PROPERTY, NULL);
		indigo_define_property(device, TASK_NAME_PROPERTY, NULL);
		indigo_define_property(device, TASK_COMMAND_PROPERTY, NULL);
		indigo_define_property(device, CONTROL_PROPERTY, NULL);
		indigo_define_property(device, STATE_PROPERTY, NULL);
		indigo_define_property(device, CURRENT_PROPERTY, NULL);
		indigo_define_property(device, SETTINGS_PROPERTY, NULL);
		indigo_define_property(device, DATA_PROPERTY, NULL);
		indigo_define_property(device, DATA_DIR_PROPERTY, NULL);
		indigo_define_property(device, HOOKS_PROPERTY, NULL);
		indigo_define_property(device, NIGHT_PROPERTY, NULL);
		indigo_define_property(device, STRATEGY_PROPERTY, NULL);
		indigo_define_property(device, SAFETY_MISSING_PROPERTY, NULL);
		indigo_define_property(device, HISTORY_PROPERTY, NULL);
		indigo_define_property(device, TIMELINE_HISTORY_WINDOW_PROPERTY, NULL);
		indigo_define_property(device, CLEAR_HISTORY_PROPERTY, NULL);
		indigo_define_property(device, RESTORE_HISTORY_PROPERTY, NULL);
		indigo_define_property(device, PLAN_PROPERTY, NULL);
		indigo_define_property(device, TIMELINE_PROPERTY, NULL);
		indigo_define_property(device, AGENTS_PROPERTY, NULL);
		for (int role = 0; role < ROLE_COUNT; role++) {
			indigo_define_property(device, AGENT_LIST_PROPERTY(role), NULL);
		}
		indigo_execute_handler_in(device, TICK_INTERVAL, tick_handler);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return indigo_device_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

// clients get copies, the handler may change a task text or the task list at the same time
static void define_copy(indigo_device *device, indigo_client *client, indigo_property *property, indigo_property *selector) {
	if (!indigo_property_match(property, selector)) {
		return;
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_property *copy = indigo_copy_property(NULL, property);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (client != NULL) {
		indigo_define_property_to_client(device, client, copy, NULL);
	} else {
		indigo_define_property(device, copy, NULL);
	}
	indigo_release_property(copy);
}

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	define_copy(device, client, ADD_TASK_PROPERTY, property);
	define_copy(device, client, DELETE_TASK_PROPERTY, property);
	define_copy(device, client, URGENT_TASK_PROPERTY, property);
	define_copy(device, client, TASK_STATE_PROPERTY, property);
	define_copy(device, client, TASK_NAME_PROPERTY, property);
	define_copy(device, client, TASK_COMMAND_PROPERTY, property);
	define_copy(device, client, CONTROL_PROPERTY, property);
	define_copy(device, client, STATE_PROPERTY, property);
	define_copy(device, client, CURRENT_PROPERTY, property);
	define_copy(device, client, SETTINGS_PROPERTY, property);
	define_copy(device, client, DATA_PROPERTY, property);
	define_copy(device, client, DATA_DIR_PROPERTY, property);
	define_copy(device, client, HOOKS_PROPERTY, property);
	define_copy(device, client, NIGHT_PROPERTY, property);
	define_copy(device, client, STRATEGY_PROPERTY, property);
	define_copy(device, client, SAFETY_MISSING_PROPERTY, property);
	define_copy(device, client, HISTORY_PROPERTY, property);
	define_copy(device, client, TIMELINE_HISTORY_WINDOW_PROPERTY, property);
	define_copy(device, client, CLEAR_HISTORY_PROPERTY, property);
	define_copy(device, client, RESTORE_HISTORY_PROPERTY, property);
	define_copy(device, client, PLAN_PROPERTY, property);
	define_copy(device, client, TIMELINE_PROPERTY, property);
	define_copy(device, client, AGENTS_PROPERTY, property);
	for (int role = 0; role < ROLE_COUNT; role++) {
		define_copy(device, client, AGENT_LIST_PROPERTY(role), property);
	}
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && task->stored) {
			define_copy(device, client, task->property, property);
		}
	}
	return indigo_device_enumerate_properties(device, client, property);
}

// returns the property of the agent the request changes, NULL for other properties
static indigo_property *own_property(indigo_device *device, indigo_property *property) {
	indigo_property *properties[] = { ADD_TASK_PROPERTY, DELETE_TASK_PROPERTY, URGENT_TASK_PROPERTY, TASK_NAME_PROPERTY, TASK_COMMAND_PROPERTY, CONTROL_PROPERTY, SETTINGS_PROPERTY, DATA_PROPERTY, DATA_DIR_PROPERTY, HOOKS_PROPERTY, NIGHT_PROPERTY, STRATEGY_PROPERTY, SAFETY_MISSING_PROPERTY, TIMELINE_HISTORY_WINDOW_PROPERTY, CLEAR_HISTORY_PROPERTY, RESTORE_HISTORY_PROPERTY, AGENTS_PROPERTY, AGENT_LIST_PROPERTY(ROLE_SCRIPTING), AGENT_LIST_PROPERTY(ROLE_IMAGER), AGENT_LIST_PROPERTY(ROLE_MOUNT), AGENT_LIST_PROPERTY(ROLE_GUIDER), AGENT_LIST_PROPERTY(ROLE_AUX), AGENT_LIST_PROPERTY(ROLE_SOLVER) };
	for (int i = 0; i < (int)(sizeof(properties) / sizeof(properties[0])); i++) {
		if (indigo_property_match_changeable(properties[i], property)) {
			return properties[i];
		}
	}
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && task->stored && indigo_property_match_changeable(task->property, property)) {
			return task->property;
		}
	}
	return NULL;
}

static indigo_result agent_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	indigo_property *target = own_property(device, property);
	if (target != NULL) {
		// the request is queued and acknowledged by the handler, which alone changes the properties,
		// so a caller holding another agent's lock never waits for the scheduler
		pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
		if (!PRIVATE_DATA->shutting_down) {
			scheduler_command *command = indigo_safe_malloc(sizeof(scheduler_command));
			command->property = indigo_copy_property(NULL, property);
			command->target = target;
			command->config_reader = client != NULL && !strcmp(client->name, CONFIG_READER);
			command->previous = NULL;
			command->next = PRIVATE_DATA->commands;
			if (command->next != NULL) {
				command->next->previous = command;
			}
			PRIVATE_DATA->commands = command;
			indigo_execute_handler_with_data(device, command_handler, command);
		}
		pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
		return INDIGO_OK;
	}
	return indigo_device_change_property(device, client, property);
}

static indigo_result agent_device_detach(indigo_device *device) {
	assert(device != NULL);
	stop_commands(device);
	// a change made less than SAVE_DELAY before the shutdown is still written
	if (PRIVATE_DATA->save_due > 0) {
		save_config(device);
	}
	indigo_release_property(ADD_TASK_PROPERTY);
	indigo_release_property(DELETE_TASK_PROPERTY);
	indigo_release_property(URGENT_TASK_PROPERTY);
	indigo_release_property(TASK_STATE_PROPERTY);
	indigo_release_property(TASK_NAME_PROPERTY);
	indigo_release_property(TASK_COMMAND_PROPERTY);
	indigo_release_property(CONTROL_PROPERTY);
	indigo_release_property(STATE_PROPERTY);
	indigo_release_property(CURRENT_PROPERTY);
	indigo_release_property(SETTINGS_PROPERTY);
	indigo_release_property(DATA_PROPERTY);
	indigo_release_property(DATA_DIR_PROPERTY);
	indigo_release_property(HOOKS_PROPERTY);
	indigo_release_property(NIGHT_PROPERTY);
	indigo_release_property(STRATEGY_PROPERTY);
	indigo_release_property(SAFETY_MISSING_PROPERTY);
	indigo_release_property(HISTORY_PROPERTY);
	indigo_release_property(TIMELINE_HISTORY_WINDOW_PROPERTY);
	indigo_release_property(CLEAR_HISTORY_PROPERTY);
	indigo_release_property(RESTORE_HISTORY_PROPERTY);
	indigo_release_property(PLAN_PROPERTY);
	indigo_release_property(TIMELINE_PROPERTY);
	indigo_release_property(AGENTS_PROPERTY);
	for (int role = 0; role < ROLE_COUNT; role++) {
		indigo_release_property(AGENT_LIST_PROPERTY(role));
	}
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && task->stored) {
			indigo_delete_property(device, task->property, NULL);
		}
		free(task->text);
		free(task->pending_text);
		indigo_release_property(task->property);
	}
	pthread_mutex_destroy(&PRIVATE_DATA->observed.mutex);
	pthread_mutex_destroy(&PRIVATE_DATA->property_mutex);
	pthread_mutex_destroy(&PRIVATE_DATA->command_mutex);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_device_detach(device);
}

// -------------------------------------------------------------------------------- INDIGO agent client implementation

// the solver is the configured one, otherwise the one Sequencer.js selected for the scheduler; called with the mutex locked
static unsigned agent_busy_bit(scheduler_observed *observed, const char *device_name) {
	if (!strcmp(device_name, observed->agents[ROLE_IMAGER])) {
		return AGENT_IMAGER_BUSY;
	}
	if (!strcmp(device_name, observed->agents[ROLE_MOUNT])) {
		return AGENT_MOUNT_BUSY;
	}
	if (!strcmp(device_name, observed->agents[ROLE_GUIDER])) {
		return AGENT_GUIDER_BUSY;
	}
	if (*observed->agents[ROLE_SOLVER]) {
		return !strcmp(device_name, observed->agents[ROLE_SOLVER]) ? AGENT_SOLVER_BUSY : 0;
	}
	// SEQUENCER_OWNER names the solver as the Scripting Agent knows it, a name without a suffix is on the host of the Scripting Agent
	const char *solver = observed->owner[OWNER_SOLVER];
	if (*solver == 0) {
		return 0;
	}
	char name[INDIGO_NAME_SIZE];
	snprintf(name, sizeof(name), "%s%s", solver, *host_suffix(solver) ? "" : host_suffix(observed->agents[ROLE_SCRIPTING]));
	return !strcmp(device_name, name) ? AGENT_SOLVER_BUSY : 0;
}

// the scripts up to the reported token have run and had their effect; called with the mutex locked
static void end_owner_scripts(scheduler_observed *observed, int token) {
	int count = 0;
	while (count < observed->owner_script_count && observed->owner_script_tokens[count] <= token) {
		count++;
	}
	remove_owner_scripts(observed, count);
}

// the scheduler became the owner: this is the first take not matched yet, the releases recorded before it changed nothing; called with the mutex locked
static void match_owner_take(scheduler_observed *observed) {
	for (int i = 0; i < observed->owner_script_count; i++) {
		if (observed->owner_scripts[i] == 'T') {
			remove_owner_scripts(observed, i + 1);
			return;
		}
	}
}

// the scheduler's ownership ended: takes before the next release changed nothing, as the scheduler already owned the sequencer; that release is the end, without one the sequencer was released by hand or by another script; called with the mutex locked
static void match_owner_release(scheduler_observed *observed) {
	int i = 0;
	while (i < observed->owner_script_count && observed->owner_scripts[i] == 'T') {
		i++;
	}
	if (i < observed->owner_script_count) {
		remove_owner_scripts(observed, i + 1);
	} else {
		observed->manual_releases++;
	}
}

// the agents on the bus are recognised by their INFO; called with the mutex locked
static void add_present_agent(scheduler_observed *observed, const char *name) {
	for (int role = 0; role < ROLE_COUNT; role++) {
		if (!role_matches((agent_role)role, name)) {
			continue;
		}
		for (int i = 0; i < observed->present_count[role]; i++) {
			if (!strcmp(observed->present[role][i], name)) {
				return;
			}
		}
		if (observed->present_count[role] < MAX_ROLE_AGENTS) {
			snprintf(observed->present[role][observed->present_count[role]++], INDIGO_NAME_SIZE, "%s", name);
			observed->agents_generation++;
		} else if (!observed->present_full[role]) {
			observed->present_full[role] = true;
			INDIGO_DRIVER_LOG(DRIVER_NAME, "At most %d %ss are listed, '%s' and further ones are not", MAX_ROLE_AGENTS, role_nouns[role], name);
		}
	}
}

static void remove_present_agent(scheduler_observed *observed, const char *name) {
	for (int role = 0; role < ROLE_COUNT; role++) {
		for (int i = 0; i < observed->present_count[role]; i++) {
			if (!strcmp(observed->present[role][i], name)) {
				memmove(observed->present[role] + i, observed->present[role] + i + 1, (observed->present_count[role] - i - 1) * INDIGO_NAME_SIZE);
				observed->present_count[role]--;
				observed->agents_generation++;
				break;
			}
		}
	}
}

static void observe_property(indigo_property *property) {
	if (agent_device == NULL || !strcmp(property->device, agent_device->name)) {
		return;
	}
	indigo_device *device = agent_device;
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	if (!strcmp(property->name, INFO_PROPERTY_NAME)) {
		add_present_agent(observed, property->device);
	}
	if (!strcmp(property->device, observed->agents[ROLE_SCRIPTING])) {
		if (!strcmp(property->name, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME)) {
			observed->scripting_present = true;
		} else if (!strcmp(property->name, "SEQUENCE_STATE")) {
			observed->sequencer_present = true;
			if (property->state == INDIGO_BUSY_STATE && observed->sequence_state != INDIGO_BUSY_STATE) {
				observed->busy_events++;
				observed->failure_message[0] = 0;
			} else if (property->state != INDIGO_BUSY_STATE && observed->sequence_state == INDIGO_BUSY_STATE) {
				observed->finish_events++;
				observed->finish_state = property->state;
				INDIGO_COPY_VALUE(observed->finish_message, property->state == INDIGO_ALERT_STATE ? observed->failure_message : "");
			}
			observed->sequence_state = property->state;
		} else if (!strcmp(property->name, "SEQUENCE_FAILURE")) {
			indigo_item *item = indigo_get_item(property, "MESSAGE");
			if (item) {
				INDIGO_COPY_VALUE(observed->failure_message, indigo_get_text_item_value(item));
			}
		} else if (!strcmp(property->name, SCHEDULER_RESULT_PROPERTY)) {
			indigo_item *token = indigo_get_item(property, "TOKEN");
			indigo_item *result = indigo_get_item(property, "RESULT");
			indigo_item *result_message = indigo_get_item(property, "MESSAGE");
			if (token && result) {
				int value = atoi(indigo_get_text_item_value(token));
				bool ok = !strcmp(indigo_get_text_item_value(result), "ok");
				// every script, also a task or an estimate, runs after the scripts sent before it
				end_owner_scripts(observed, value);
				const char *text = result_message ? indigo_get_text_item_value(result_message) : "";
				if (value == observed->run_token) {
					observed->run_received = true;
					observed->run_ok = ok;
					INDIGO_COPY_VALUE(observed->run_message, text);
				} else if (value == observed->estimate_token) {
					observed->estimate_received = true;
					observed->estimate_ok = ok;
					INDIGO_COPY_VALUE(observed->estimate_message, text);
				}
			}
		} else if (!strcmp(property->name, SCHEDULER_ESTIMATE_PROPERTY)) {
			static const char *names[] = { "SUPPORTED", "EXPOSURE", "FRAMES", "OPERATIONS", "WAITS", "UNKNOWN" };
			indigo_item *token = indigo_get_item(property, "TOKEN");
			if (token && (int)token->number.value == observed->estimate_token) {
				for (int i = 0; i < 6; i++) {
					indigo_item *item = indigo_get_item(property, names[i]);
					observed->estimate_values[i] = item ? item->number.value : 0;
				}
				observed->estimate_counts = true;
			}
		} else if (!strcmp(property->name, MERIDIAN_FLIP_PROPERTY)) {
			indigo_item *enabled_item = indigo_get_item(property, "ENABLED");
			indigo_item *offset_item = indigo_get_item(property, "OFFSET");
			if (enabled_item && offset_item) {
				bool enabled = enabled_item->number.value > 0.5;
				double offset = offset_item->number.value;
				offset = offset < -2 ? -2 : (offset > 2 ? 2 : offset);
				if (enabled != observed->flip_enabled || offset != observed->flip_offset) {
					observed->flip_enabled = enabled;
					observed->flip_offset = offset;
					observed->flip_generation++;
				}
			}
		} else if (!strcmp(property->name, SEQUENCER_OWNER_PROPERTY)) {
			char values[OWNER_COUNT][INDIGO_NAME_SIZE];
			for (int i = 0; i < OWNER_COUNT; i++) {
				indigo_item *item = indigo_get_item(property, owner_item_names[i]);
				INDIGO_COPY_NAME(values[i], item ? indigo_get_text_item_value(item) : "");
			}
			bool was_ours = !strcmp(observed->owner[OWNER_NAME], device->name);
			if (!was_ours && !strcmp(values[OWNER_NAME], device->name)) {
				match_owner_take(observed);
			} else if (was_ours && *values[OWNER_NAME] == 0) {
				match_owner_release(observed);
			}
			// another solver starts with its own Busy update
			if (strcmp(values[OWNER_SOLVER], observed->owner[OWNER_SOLVER])) {
				observed->agents_busy &= ~AGENT_SOLVER_BUSY;
			}
			memcpy(observed->owner, values, sizeof(values));
			observed->owner_defined = true;
		}
	} else if (!strcmp(property->device, observed->agents[ROLE_AUX]) && !strcmp(property->name, AUX_SAFETY_PROPERTY)) {
		// only the light of the SAFE item counts, not the property state
		indigo_item *item = property->type == INDIGO_LIGHT_VECTOR ? indigo_get_item(property, AUX_SAFETY_SAFE_ITEM) : NULL;
		observed->safety_defined = true;
		observed->safety_light = item ? item->light.value : INDIGO_IDLE_STATE;
		if (observed->safety_light == INDIGO_OK_STATE || observed->safety_light == INDIGO_ALERT_STATE) {
			observed->safety_seen = true;
		}
		if (observed->safety_light == INDIGO_ALERT_STATE) {
			observed->safety_alerts++;
		}
	} else if (!strcmp(property->device, observed->agents[ROLE_MOUNT]) && !strcmp(property->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME)) {
		indigo_item *latitude = indigo_get_item(property, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME);
		indigo_item *longitude = indigo_get_item(property, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME);
		indigo_item *elevation = indigo_get_item(property, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME);
		if (latitude && longitude) {
			observed->latitude = latitude->number.value;
			observed->longitude = longitude->number.value;
			observed->elevation = elevation ? elevation->number.value : 0;
			observed->site_known = true;
		}
	}
	if (!strcmp(property->device, observed->agents[ROLE_IMAGER]) && !strcmp(property->name, CCD_LOCAL_MODE_PROPERTY_NAME)) {
		indigo_item *dir = indigo_get_item(property, CCD_LOCAL_MODE_DIR_ITEM_NAME);
		indigo_item *object = indigo_get_item(property, CCD_LOCAL_MODE_OBJECT_ITEM_NAME);
		if (dir && object) {
			INDIGO_COPY_VALUE(observed->imager_dir, indigo_get_text_item_value(dir));
			INDIGO_COPY_VALUE(observed->imager_object, indigo_get_text_item_value(object));
			observed->imager_known = true;
		}
	}
	if (!strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
		unsigned bit = agent_busy_bit(observed, property->device);
		if (property->state == INDIGO_BUSY_STATE) {
			observed->agents_busy |= bit;
		} else {
			observed->agents_busy &= ~bit;
		}
	}
	pthread_mutex_unlock(&observed->mutex);
}

static indigo_result agent_client_attach(indigo_client *client) {
	assert(client != NULL);
	indigo_property all_properties;
	memset(&all_properties, 0, sizeof(all_properties));
	indigo_enumerate_properties(client, &all_properties);
	return INDIGO_OK;
}

static indigo_result agent_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	observe_property(property);
	return INDIGO_OK;
}

static indigo_result agent_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	observe_property(property);
	return INDIGO_OK;
}

static indigo_result agent_delete_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (agent_device == NULL || !strcmp(property->device, agent_device->name)) {
		return INDIGO_OK;
	}
	indigo_device *scheduler = agent_device;
	scheduler_observed *observed = &((scheduler_private_data *)scheduler->private_data)->observed;
	pthread_mutex_lock(&observed->mutex);
	if (*property->name == 0 || !strcmp(property->name, INFO_PROPERTY_NAME)) {
		remove_present_agent(observed, property->device);
	}
	if (!strcmp(property->device, observed->agents[ROLE_SCRIPTING])) {
		if (*property->name == 0 || !strcmp(property->name, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME)) {
			observed->scripting_present = false;
			observed->sequencer_present = false;
		} else if (!strcmp(property->name, "SEQUENCE_STATE")) {
			observed->sequencer_present = false;
		}
		// a restart of the Scripting Agent loses the owner and the releases on their way
		if (*property->name == 0 || !strcmp(property->name, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME) || !strcmp(property->name, SEQUENCER_OWNER_PROPERTY)) {
			if (*observed->owner[OWNER_SOLVER]) {
				observed->agents_busy &= ~AGENT_SOLVER_BUSY;
			}
			observed->owner_defined = false;
			memset(observed->owner, 0, sizeof(observed->owner));
			observed->owner_script_count = 0;
		}
		// the plan then assumes no meridian flip
		if ((*property->name == 0 || !strcmp(property->name, MERIDIAN_FLIP_PROPERTY)) && observed->flip_enabled) {
			observed->flip_enabled = false;
			observed->flip_generation++;
		}
	} else if (!strcmp(property->device, observed->agents[ROLE_MOUNT]) && (*property->name == 0 || !strcmp(property->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME))) {
		observed->site_known = false;
	} else if (!strcmp(property->device, observed->agents[ROLE_AUX]) && (*property->name == 0 || !strcmp(property->name, AUX_SAFETY_PROPERTY))) {
		observed->safety_defined = false;
		observed->safety_light = INDIGO_IDLE_STATE;
	}
	if (!strcmp(property->device, observed->agents[ROLE_IMAGER]) && (*property->name == 0 || !strcmp(property->name, CCD_LOCAL_MODE_PROPERTY_NAME))) {
		observed->imager_known = false;
	}
	if (*property->name == 0 || !strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
		observed->agents_busy &= ~agent_busy_bit(observed, property->device);
	}
	pthread_mutex_unlock(&observed->mutex);
	return INDIGO_OK;
}

static indigo_result agent_client_detach(indigo_client *client) {
	assert(client != NULL);
	return INDIGO_OK;
}

// -------------------------------------------------------------------------------- Initialization

static scheduler_private_data *private_data = NULL;

indigo_result indigo_agent_scheduler(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device agent_device_template = INDIGO_DEVICE_INITIALIZER(SCHEDULER_AGENT_NAME, agent_device_attach, agent_enumerate_properties, agent_change_property, NULL, agent_device_detach);
	static indigo_client agent_client_template = { SCHEDULER_AGENT_NAME, false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL, agent_client_attach, agent_define_property, agent_update_property, agent_delete_property, NULL, agent_client_detach };
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	SET_DRIVER_INFO(info, SCHEDULER_AGENT_NAME, __FUNCTION__, DRIVER_VERSION, false, last_action);
	if (action == last_action) {
		return INDIGO_OK;
	}
	switch (action) {
		case INDIGO_DRIVER_INIT:
			last_action = action;
			private_data = indigo_safe_malloc(sizeof(scheduler_private_data));
			agent_device = indigo_safe_malloc_copy(sizeof(indigo_device), &agent_device_template);
			agent_device->private_data = private_data;
			indigo_attach_device(agent_device);
			agent_client = indigo_safe_malloc_copy(sizeof(indigo_client), &agent_client_template);
			agent_client->client_context = agent_device->device_context;
			indigo_attach_client(agent_client);
			break;
		case INDIGO_DRIVER_SHUTDOWN:
			last_action = action;
			// the handlers use the client, so they stop before it is detached; the sequencer is released while the client can still send
			if (agent_device != NULL) {
				stop_commands(agent_device);
				release_owner(agent_device);
			}
			if (agent_client != NULL) {
				indigo_detach_client(agent_client);
			}
			if (agent_device != NULL) {
				indigo_device *device = agent_device;
				agent_device = NULL;
				indigo_detach_device(device);
				free(device);
			}
			// freed only after the device queue is deleted, so no handler can use freed memory
			if (agent_client != NULL) {
				free(agent_client);
				agent_client = NULL;
			}
			if (private_data != NULL) {
				free(private_data);
				private_data = NULL;
			}
			break;
		case INDIGO_DRIVER_INFO:
			break;
	}
	return INDIGO_OK;
}
