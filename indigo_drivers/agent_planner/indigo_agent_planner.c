// Copyright (c) 2026 CloudMakers, s. r. o.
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
// 3.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO Planner agent
 \file indigo_agent_planner.c
 */

#define DRIVER_VERSION 0x03000019
#define DRIVER_NAME	"indigo_agent_planner"
#define CONFLICTING_DRIVER	"indigo_agent_scheduler"

#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <time.h>
#include <stdarg.h>
#include <pthread.h>
#include <math.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigo_driver.h>
#include <indigo/indigo_client.h>
#include <indigo/indigo_filter.h>

#include "indigo_agent_planner.h"
#include "indigo_agent_planner_internal.h"

#define DEVICE_PRIVATE_DATA										((planner_agent_private_data *)device->private_data)

#define TASKS_GROUP														"Tasks"
#define SETTINGS_GROUP												"Settings"

#define AGENT_START_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->start_process_property)
#define AGENT_PLANNER_RESCHEDULE_PLAN_ITEM		(AGENT_START_PROCESS_PROPERTY->items + 0)
#define AGENT_PLANNER_EXECUTE_PLAN_ITEM				(AGENT_START_PROCESS_PROPERTY->items + 1)
#define AGENT_PLANNER_RESET_ITEM							(AGENT_START_PROCESS_PROPERTY->items + 2)

#define AGENT_PAUSE_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->pause_process_property)
#define AGENT_PAUSE_PROCESS_WAIT_ITEM					(AGENT_PAUSE_PROCESS_PROPERTY->items + 0)

#define AGENT_ABORT_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->abort_process_property)
#define AGENT_ABORT_PROCESS_ITEM							(AGENT_ABORT_PROCESS_PROPERTY->items + 0)
#define AGENT_PLANNER_STOP_ITEM								(AGENT_ABORT_PROCESS_PROPERTY->items + 1)
#define AGENT_PLANNER_ABORT_TASK_ITEM					(AGENT_ABORT_PROCESS_PROPERTY->items + 2)

#define AGENT_PROCESS_FEATURES_PROPERTY				(DEVICE_PRIVATE_DATA->process_features_property)
#define AGENT_PLANNER_OPTIMIZE_ALTITUDE_ITEM	(AGENT_PROCESS_FEATURES_PROPERTY->items + 0)
#define AGENT_PLANNER_MISSING_SAFETY_ITEM			(AGENT_PROCESS_FEATURES_PROPERTY->items + 1)
#define AGENT_PLANNER_AUTO_RESCHEDULE_ITEM		(AGENT_PROCESS_FEATURES_PROPERTY->items + 2)
#define AGENT_PLANNER_NIGHT_ITEMS							(AGENT_PROCESS_FEATURES_PROPERTY->items + 3)
#define NIGHT_ITEM_COUNT											3

#define AGENT_PLANNER_ADD_TASK_PROPERTY				(DEVICE_PRIVATE_DATA->add_task_property)
#define AGENT_PLANNER_ADD_TASK_ITEM						(AGENT_PLANNER_ADD_TASK_PROPERTY->items + 0)

#define AGENT_PLANNER_TASKS_PROPERTY					(DEVICE_PRIVATE_DATA->tasks_property)

#define AGENT_PLANNER_STATUS_PROPERTY					(DEVICE_PRIVATE_DATA->status_property)

#define AGENT_PLANNER_TASK_PROGRESS_PROPERTY	(DEVICE_PRIVATE_DATA->task_progress_property)
#define AGENT_PLANNER_TASK_PROGRESS_ITEM			(AGENT_PLANNER_TASK_PROGRESS_PROPERTY->items + 0)

#define AGENT_PLANNER_SETTINGS_PROPERTY				(DEVICE_PRIVATE_DATA->settings_property)
#define AGENT_PLANNER_MIN_ALTITUDE_ITEM				(AGENT_PLANNER_SETTINGS_PROPERTY->items + 0)
#define AGENT_PLANNER_MAX_ALTITUDE_ITEM				(AGENT_PLANNER_SETTINGS_PROPERTY->items + 1)

typedef enum {
	SETTING_MIN_ALTITUDE = 0,
	SETTING_MAX_ALTITUDE,
	SETTING_NIGHT_START_OFFSET,
	SETTING_NIGHT_END_OFFSET,
	SETTING_FLIP_PENALTY,
	SETTING_FRAME_OVERHEAD,
	SETTING_OPERATION_OVERHEAD,
	SETTING_SAFE_DELAY,
	SETTING_IDLE_DELAY,
	SETTING_SLIP_TOLERANCE,
	SETTING_CHECK_INTERVAL,
	SETTING_START_TIMEOUT,
	SETTING_STOP_TIMEOUT
} setting_item;

#define SETTING(index)												(AGENT_PLANNER_SETTINGS_PROPERTY->items[index].number.value)

#define AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY	(DEVICE_PRIVATE_DATA->operation_durations_property)

typedef enum {
	STATUS_PHASE = 0,
	STATUS_REASON,
	STATUS_PLAN,
	STATUS_PLANNED_AT,
	STATUS_NIGHT,
	STATUS_LAST_UNSAFE,
	STATUS_COUNT
} status_item;

typedef enum {
	PROCESS_NONE = 0,
	PROCESS_RESCHEDULE,
	PROCESS_EXECUTE
} planner_process;

// The states of EXECUTE_PLAN (7). Each wait is left by an event, by STOP or ABORT, or by its timeout.
typedef enum {
	EXEC_NONE = 0,
	EXEC_PREPARING,				// the prepare script was sent; its answer and SEQUENCER_OWNER are awaited within START_TIMEOUT (2.5)
	EXEC_POSTPONED,				// a foreign sequence ran at the start; the prepare script is sent again when it ends (7.1 step 3)
	EXEC_WAITING,					// the decision loop of 7.2, ticking on events and every CHECK_INTERVAL
	EXEC_STARTING,				// a dispatch was sent; its confirmation is awaited within START_TIMEOUT (7.3)
	EXEC_RUNNING,					// a sequence of this planner runs; its outcome is awaited (7.4)
	EXEC_STOPPING					// the stopping procedure waits for idle agents within STOP_TIMEOUT (7.8)
} exec_state;

// The last GEOGRAPHIC_COORDINATES seen from an agent of the Mount role, related or not (2.8).
typedef struct {
	char device[INDIGO_NAME_SIZE];
	bool valid;
	planner_site site;
} observed_site;

// The last MERIDIAN_FLIP seen from an agent of the Scripting role, related or not (2.4).
typedef struct {
	char device[INDIGO_NAME_SIZE];
	bool enabled;
	double offset;
} observed_flip;

// The last MOUNT_TRACK_RATE_OFFSET seen from an agent of the Mount role, related or not (8.4 of DESIGN.md).
typedef struct {
	char device[INDIGO_NAME_SIZE];
	indigo_property_state state;
	bool has_dec;
	double ra, dec;
} observed_offset;

// The last AGENT_AUX_SAFETY seen from an agent of the Auxiliary role, related or not (2.4, 10).
typedef struct {
	char device[INDIGO_NAME_SIZE];
	bool defined;
	indigo_property_state state;
	indigo_property_state light;
} observed_safety;

#define ROLE_COUNT			6
#define ROLE_SCRIPTING	0
#define ROLE_MOUNT			1
#define ROLE_AUXILIARY	2
#define ROLE_IMAGER			3
#define ROLE_GUIDER			4
#define ROLE_SOLVER			5

#define SITE_SLOTS														8
#define FLIP_SLOTS														8
#define OFFSET_SLOTS													8
#define SCRIPTING_SLOTS												4
#define PROCESS_SLOTS													16
#define SAFETY_SLOTS													4

// What the agent last saw of an agent of the Scripting role (2.4). Owned by the queue.
typedef struct {
	char device[INDIGO_NAME_SIZE];
	bool sequence_defined;
	indigo_property_state sequence_state;
	char failure[INDIGO_VALUE_SIZE];
	bool owner_defined;
	char owner[INDIGO_NAME_SIZE];
	char mount[INDIGO_NAME_SIZE];
	char solver[INDIGO_NAME_SIZE];
	indigo_property_state abort_state;
	planner_dispatch dispatch;
} observed_scripting;

// AGENT_START_PROCESS of an agent of the Imager, Guider, Solver or Mount role (2.4, 7.8).
typedef struct {
	char device[INDIGO_NAME_SIZE];
	bool busy;
} observed_process;

typedef struct {
	indigo_property *start_process_property;
	indigo_property *pause_process_property;
	indigo_property *abort_process_property;
	indigo_property *process_features_property;
	indigo_property *add_task_property;
	indigo_property *tasks_property;
	indigo_property *status_property;
	indigo_property *task_progress_property;
	indigo_property *settings_property;
	indigo_property *operation_durations_property;
	planner_store store;
	// Replayed entries that were refused, kept verbatim and saved again at the end of the file (11.1).
	char **refused;
	int refused_count;
	bool plan_dirty;
	// A run ended off its planned end within SLIP_TOLERANCE: the next planning run keeps the plan and moves the runs after it
	// (6.5, 6.9); progress_end is the planned end of that run.
	bool plan_progress;
	time_t progress_end;
	bool save_suspended;
	bool save_pending;
	bool load_queued;
	// The process, owned by the queue (2.2).
	planner_process process;
	const char *phase;
	unsigned process_generation;		// abort_generation when the running process was requested
	char estimate_task[PLANNER_UUID_SIZE];	// the task whose estimate the planning run awaits, empty without one
	double estimate_deadline;				// indigo_monotonic_time() at which that wait ends
	char plan_failure[INDIGO_VALUE_SIZE];	// the reason of the last planning run that failed, empty after a successful one
	time_t planned_at;
	planner_night night;
	// Related agents and the site, owned by the queue.
	char scripting_agent[INDIGO_NAME_SIZE];
	char mount_agent[INDIGO_NAME_SIZE];
	char role_agent[ROLE_COUNT][INDIGO_NAME_SIZE];		// the related agent of each role, empty when none (2.3)
	observed_scripting scripting[SCRIPTING_SLOTS];
	observed_process processes[PROCESS_SLOTS];
	// Estimation (6.6), owned by the queue: one estimate at a time.
	char estimate_token[INDIGO_VALUE_SIZE];	// the token of the estimate in flight, empty without one
	double estimate_until;									// indigo_monotonic_time() at which it fails without an answer
	// The executor (7), owned by the queue.
	exec_state exec;
	char exec_reason[INDIGO_VALUE_SIZE];		// STATUS.REASON while EXECUTE_PLAN runs (6.8)
	char token[INDIGO_VALUE_SIZE];					// the prepare token awaited
	unsigned prepares;											// counter that makes every prepare token unique
	time_t process_start;
	bool prepare_answered;
	bool owner_taken;
	bool ownership_lost;
	bool stop_requested;										// a STOP is in progress (7.7)
	bool aborting;													// the abort procedure of a user ABORT runs (7.7, 7.8)
	bool cancelling;												// an ABORT_TASK cancelled the record and its sequence is not stopped yet (9.7 of DESIGN.md)
	bool paused;														// AGENT_PAUSE_PROCESS.PAUSE_WAIT (7.6)
	bool adopt_start;												// an adopted orphan runs; the start continues when it ends (11.3)
	char adopted_failure[INDIGO_VALUE_SIZE];	// the stopping failure of an adopted hook: the start ends with it after SHUTDOWN (9.2)
	char record[PLANNER_UUID_SIZE];					// the dispatched or running record, empty without one
	time_t planned_end;											// its planned end (6.9)
	planner_cause cause;										// the cause recorded before the planner aborts the sequence (7.4)
	bool abort_observed;										// the Scripting Agent's AGENT_ABORT_PROCESS turned BUSY while it ran
	bool run_busy;													// SEQUENCE_STATE was seen BUSY since the dispatch of the record
	double deadline;												// indigo_monotonic_time() of the timeout of the current wait
	char defaults_sent[PLANNER_UUID_SIZE];	// the setup in the wrapper of the last run, empty without one (11.3 of DESIGN.md)
	uint32_t defaults_body;									// and the hash of the text that was sent
	char stop_message[INDIGO_VALUE_SIZE];		// the ALERT that ends the process after the stopping procedure
	time_t horizon_end;											// of the last planning run (7.2 step 11)
	char reserved_urgent[PLANNER_UUID_SIZE];	// the urgent task that plan expects to run first, empty without one (6.1)
	time_t reserved_start, reserved_end;		// and its forecast run
	time_t resume_end;											// the end of the RESUME time that plan counted against an urgent start, 0 without (9.2)
	bool held_replanned;										// the plan was made again for the held dispatch (7.2 step 10)
	char urgent[PLANNER_UUID_SIZE];					// the urgent task an URGENT interruption is made for (8.2)
	bool ending;														// SHUTDOWN runs, then the process ends with end_state and end_message (9.2)
	indigo_property_state end_state;
	char end_message[INDIGO_VALUE_SIZE];
	// Hooks (9), owned by the queue.
	unsigned pending;												// pending occurrences, one bit per trigger (9.3)
	unsigned occurrence;										// the trigger of the occurrence in progress, 0 without one
	bool occurrence_failed;									// a hook of the occurrence failed with a rule that stops it
	int occurrence_count, occurrence_next;	// the hooks of the occurrence and the next one to run
	char occurrence_hooks[PLANNER_MAX_TASKS][PLANNER_UUID_SIZE];
	unsigned occurrence_masks[PLANNER_MAX_TASKS];	// the triggers each hook of the occurrence serves (9.1, same task twice)
	int occurrence_declared;								// enabled hooks that declare the trigger of the occurrence
	char hook_failure[INDIGO_VALUE_SIZE];		// the failure that stops the occurrence, the ALERT of the end it causes
	unsigned hook_triggers;									// the triggers of the running hook record
	char served[PLANNER_MAX_TASKS][PLANNER_UUID_SIZE];	// hook tasks that already ran for a pending occurrence
	unsigned served_masks[PLANNER_MAX_TASKS];
	int served_count;
	bool started_up;												// the STARTUP occurrence began, so the start is no longer postponed
	bool startup_done;											// the STARTUP occurrence ended successfully
	bool standby;														// 9.2: after IDLE or NIGHT_END, until NIGHT_START, RESUME or SAFE succeeds or work starts
	planner_night exec_night;								// the current or next planner night, for the night hooks
	planner_sky_settings exec_night_sky;		// the settings it was computed with
	time_t exec_night_at;										// when it was computed, 0 when it must be computed again
	time_t night_start_done;								// start of the night whose NIGHT_START occurred, as last computed
	time_t night_done_end;									// its end; a night overlapping [night_start_done, night_done_end) is that night
	time_t night_end_due;										// end of the night in which a NIGHT_START occurrence began, 0 without one
	time_t night_skip_start;								// start of the night for which the skip of NIGHT_START was reported, as last computed
	time_t night_skip_end;									// its end
	time_t idle_since;											// the last start, the last night hook or the start of the process (9.2 IDLE)
	bool idle_ran;													// IDLE ran in this idle period
	// Safety (10), owned by the queue.
	char safety_agent[INDIGO_NAME_SIZE];		// the Auxiliary Agent whose safety is used, empty when none (NOT_MONITORED)
	bool hold;															// the unsafe hold
	bool hold_reported;											// the postponed start was reported
	bool safety_seen;												// the light was OK or ALERT once since attach
	bool safety_unsafe_before;							// the last evaluation was an unsafe report
	planner_safety safety;
	time_t last_unsafe;											// the time of the last unsafe report, the attach time after a restart (Q8)
	time_t last_unsafe_published;
	// Restart reconciliation (11.3).
	bool reconcile_pending;									// stored RUNNING records wait for the Scripting Agent
	char orphan[PLANNER_UUID_SIZE];					// a stored RUNNING record whose sequence still runs, monitored
	bool orphan_abort_observed;
	double reconcile_until;									// indigo_monotonic_time() up to which the reconciliation waits for the marker, 0 without a wait
	bool release_sent;											// a release was sent while SEQUENCER_OWNER still names this planner (2.5.5)
	bool restored;													// the configuration restore of the attach has ended, so stored RUNNING records are known
	observed_site observed[SITE_SLOTS];
	bool site_valid;
	planner_site site;
	observed_flip flips[FLIP_SLOTS];
	observed_safety safeties[SAFETY_SLOTS];
	// The clearing of the track rate offset of the mount in progress (8.4 of DESIGN.md), owned by the queue.
	observed_offset offsets[OFFSET_SLOTS];
	bool clearing;
	char clear_mount[INDIGO_NAME_SIZE];			// the Mount Agent whose offset is cleared
	bool clear_direct;											// the Scripting Agent is lost, the change is sent to the Mount Agent itself
	bool clear_sent;												// a change was sent to clear_mount and no OK followed, so an ALERT is its refusal
	double clear_since;											// indigo_monotonic_time() of its start
	double clear_until;											// and of its deadline
	double clear_next;											// and from which the change may be sent again
	// The wait of the decision loop for the mount before a dispatch, the only owner of its limits and its outcome: clearings
	// may end and start during it. It is dropped by every decision that does not wait and by the end of the process.
	bool offset_waiting;										// this decision waits
	double offset_since;										// indigo_monotonic_time() of the first decision that waited, 0 without one
	bool flip_enabled;								// MERIDIAN_FLIP.ENABLED of the related Scripting Agent, false without the property
	double flip_offset;								// its OFFSET, hours
	// Locking rule. The device queue is the only writer of the queue-owned properties (AGENT_START_PROCESS,
	// AGENT_PAUSE_PROCESS, AGENT_ABORT_PROCESS, AGENT_PLANNER_ADD_TASK, AGENT_PLANNER_TASKS, AGENT_PLANNER_STATUS,
	// AGENT_PLANNER_TASK_PROGRESS, AGENT_PROCESS_FEATURES, AGENT_PLANNER_SETTINGS) and of the AGENT_PLANNER_TASKS pointer; the bus thread reads them when it enumerates and
	// matches change requests. This lock guards those reads against the queue's writes, and abort_generation, which the
	// bus thread raises for every ABORT request and a planning run reads between its steps:
	// - the queue holds it only while it changes or replaces property memory or reads abort_generation, and never calls
	//   the bus while holding it; every define, update and delete is made after the unlock, and a replaced property
	//   stays allocated until its delete has been sent;
	// - the bus thread takes it only while it already holds the bus mutex (enumeration, change requests), so its defines
	//   re-enter the recursive bus mutex without waiting.
	// The holder of this lock therefore never waits for the bus mutex, and the order bus mutex, then this lock, cannot
	// invert. Requests to other agents (scripts, ABORT, PAUSE_WAIT) are sent from the queue without this lock, and the
	// client callbacks that observe other agents only copy what they need and hand it to the queue.
	pthread_mutex_t property_mutex;
	unsigned abort_generation;
	// Handlers queued with data by the bus thread and the client callbacks (queue_job()) and handlers without data
	// (queue_handler()). stop_jobs() sets shutting_down, after which new ones are ignored, and releases the data of those
	// that never ran.
	pthread_mutex_t job_mutex;
	struct planner_job *jobs;
	bool shutting_down;
} planner_agent_private_data;

#define PROPERTY_LOCK													pthread_mutex_lock(&DEVICE_PRIVATE_DATA->property_mutex)
#define PROPERTY_UNLOCK												pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->property_mutex)

// A copied change request, handled on the device queue (2.2).
typedef struct planner_request planner_request;

struct planner_request {
	indigo_property *property;
	bool replay;
	unsigned generation;		// abort_generation when a start request was made
	void (*handler)(indigo_device *device, planner_request *request);
};

// -------------------------------------------------------------------------------- Roles of related agents (2.3)

static const struct {
	const char *role;
	const char *base[3];
} roles[ROLE_COUNT] = {
	{ "Scripting", { "Scripting Agent", NULL, NULL } },
	{ "Mount", { "Mount Agent", NULL, NULL } },
	{ "Auxiliary", { "Auxiliary Agent", NULL, NULL } },
	{ "Imager", { "Imager Agent", NULL, NULL } },
	{ "Guider", { "Guider Agent", NULL, NULL } },
	{ "Solver", { "Astrometry Agent", "ASTAP Agent", "Platesolver Agent" } }
};

static int agent_role(const char *name) {
	for (int i = 0; i < ROLE_COUNT; i++) {
		for (int j = 0; j < 3 && roles[i].base[j] != NULL; j++) {
			if (!strncmp(name, roles[i].base[j], strlen(roles[i].base[j]))) {
				return i;
			}
		}
	}
	return -1;
}

static bool validate_related_agent(indigo_device *device, indigo_property *info_property, int mask) {
	return agent_role(info_property->device) >= 0;
}

// -------------------------------------------------------------------------------- Jobs

// A handler queued by the bus thread or a client callback. The handler owns and frees its data; the data of a job that
// never ran is freed with release by stop_jobs(), because the queue frees only its own task when it is cancelled.
typedef struct planner_job planner_job;

struct planner_job {
	void (*handler)(indigo_device *device, void *data);
	void *data;
	void (*release)(void *data);
	planner_job *previous;
	planner_job *next;
};

static void run_job(indigo_device *device, void *data) {
	planner_job *job = data;
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->job_mutex);
	if (job->previous != NULL) {
		job->previous->next = job->next;
	} else {
		DEVICE_PRIVATE_DATA->jobs = job->next;
	}
	if (job->next != NULL) {
		job->next->previous = job->previous;
	}
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->job_mutex);
	job->handler(device, job->data);
	indigo_safe_free(job);
}

// The job is listed and queued under the lock, so stop_jobs() either finds it or it was never queued.
static void queue_job(indigo_device *device, int priority, void (*handler)(indigo_device *device, void *data), void *data, void (*release)(void *data)) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->job_mutex);
	if (DEVICE_PRIVATE_DATA->shutting_down) {
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->job_mutex);
		if (release != NULL) {
			release(data);
		}
		return;
	}
	planner_job *job = indigo_safe_malloc(sizeof(planner_job));
	job->handler = handler;
	job->data = data;
	job->release = release;
	job->next = DEVICE_PRIVATE_DATA->jobs;
	if (job->next != NULL) {
		job->next->previous = job;
	}
	DEVICE_PRIVATE_DATA->jobs = job;
	indigo_execute_priority_handler_with_data(device, priority, run_job, job);
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->job_mutex);
}

// A handler without data (the executor tick, the timeouts and the finalizers) is queued under the same lock, so a handler
// that runs while stop_jobs() cancels the queue can't queue another one that runs while the agent is being detached.
static void queue_handler(indigo_device *device, int priority, double delay, indigo_timer_callback handler) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->job_mutex);
	if (!DEVICE_PRIVATE_DATA->shutting_down) {
		indigo_execute_priority_handler_in(device, priority, delay, handler);
	}
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->job_mutex);
}

// Stops the handler queue before the client is detached: new jobs and handlers are ignored, the pending handlers are
// cancelled after a running one has finished, and the data of the jobs that never ran is released.
static void stop_jobs(indigo_device *device) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->job_mutex);
	DEVICE_PRIVATE_DATA->shutting_down = true;
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->job_mutex);
	indigo_cancel_pending_handlers(device);
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->job_mutex);
	while (DEVICE_PRIVATE_DATA->jobs != NULL) {
		planner_job *job = DEVICE_PRIVATE_DATA->jobs;
		DEVICE_PRIVATE_DATA->jobs = job->next;
		if (job->release != NULL) {
			job->release(job->data);
		}
		indigo_safe_free(job);
	}
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->job_mutex);
}

static void free_data(void *data) {
	indigo_safe_free(data);
}

// -------------------------------------------------------------------------------- Requests

static planner_request *copy_request(indigo_property *property, bool replay) {
	planner_request *request = indigo_safe_malloc(sizeof(planner_request));
	request->property = indigo_copy_property(NULL, property);
	request->replay = replay;
	return request;
}

static void release_request(void *data) {
	planner_request *request = data;
	indigo_release_property(request->property);
	indigo_safe_free(request);
}

static void run_request(indigo_device *device, void *data) {
	planner_request *request = data;
	request->handler(device, request);
	release_request(request);
}

static void queue_request(indigo_device *device, indigo_property *property, bool replay, void (*handler)(indigo_device *device, planner_request *request)) {
	planner_request *request = copy_request(property, replay);
	request->handler = handler;
	queue_job(device, INDIGO_TASK_PRIORITY_TIME, run_request, request, release_request);
}

// Sets the state of a queue-owned property under the lock and publishes it after the unlock. A refusal forces every item,
// as indigo_reject_change() does, so the client learns the values to roll back to.
static void publish_property(indigo_device *device, indigo_property *property, indigo_property_state state, bool refusal, const char *format, ...) {
	char message[INDIGO_VALUE_SIZE] = "";
	if (format != NULL) {
		va_list args;
		va_start(args, format);
		vsnprintf(message, sizeof(message), format, args);
		va_end(args);
	}
	PROPERTY_LOCK;
	property->state = state;
	for (int i = 0; refusal && i < property->count; i++) {
		property->items[i].do_update = true;
	}
	PROPERTY_UNLOCK;
	if (format != NULL) {
		indigo_update_property(device, property, "%s", message);
	} else {
		indigo_update_property(device, property, NULL);
	}
}

// The handler of a request publishes the property BUSY first, so every request gets its own answer.
#define SET_BUSY(property) publish_property(device, property, INDIGO_BUSY_STATE, false, NULL)
#define REJECT(property, ...) publish_property(device, property, INDIGO_ALERT_STATE, true, __VA_ARGS__)

static bool is_blank_text(const char *text) {
	for (; *text; text++) {
		if (*text != ' ' && *text != '\t' && *text != '\r' && *text != '\n') {
			return false;
		}
	}
	return true;
}

// -------------------------------------------------------------------------------- Publishing (5.1)

static indigo_property *create_tasks_property(indigo_device *device) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	indigo_property *property = indigo_init_text_property(NULL, device->name, AGENT_PLANNER_TASKS_PROPERTY_NAME, TASKS_GROUP, "Tasks", INDIGO_OK_STATE, INDIGO_RW_PERM, store->count);
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		char *text = planner_task_serialize(task, false);
		indigo_init_text_item_raw(property->items + i, task->uuid, *task->name ? task->name : task->uuid, text);
		indigo_safe_free(text);
	}
	return property;
}

// Applies all task changes of a handler in one update; adding or deleting a task redefines the property. The texts are
// built before the lock; under it only the item values are set or the property pointer is swapped (locking rule above).
static void publish_tasks(indigo_device *device) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	planner_defaults_reasons(store);
	indigo_property *property = AGENT_PLANNER_TASKS_PROPERTY;
	bool same_items = property->count == store->count;
	for (int i = 0; same_items && i < store->count; i++) {
		same_items = !strcmp(property->items[i].name, store->task[i]->uuid);
	}
	if (!same_items) {
		indigo_property *replacement = create_tasks_property(device);
		// Defined in memory already, so a change request matched against it in the swap window is not dropped.
		replacement->defined = true;
		PROPERTY_LOCK;
		AGENT_PLANNER_TASKS_PROPERTY = replacement;
		PROPERTY_UNLOCK;
		// An enumeration that read the old pointer holds the bus mutex, which the delete waits for, so the old
		// property is no longer in use when it is released.
		indigo_delete_property(device, property, NULL);
		indigo_define_property(device, replacement, NULL);
		indigo_release_property(property);
		return;
	}
	char **texts = indigo_safe_malloc((store->count + 1) * sizeof(char *));
	for (int i = 0; i < store->count; i++) {
		texts[i] = planner_task_serialize(store->task[i], false);
	}
	PROPERTY_LOCK;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		indigo_set_text_item_value(property->items + i, texts[i]);
		planner_copy_value(property->items[i].label, sizeof(property->items[i].label), *task->name ? task->name : task->uuid);
	}
	property->state = INDIGO_OK_STATE;
	PROPERTY_UNLOCK;
	for (int i = 0; i < store->count; i++) {
		indigo_safe_free(texts[i]);
	}
	indigo_safe_free(texts);
	indigo_update_property(device, property, NULL);
}

// Called with the lock held.
static void set_status(indigo_device *device, status_item index, const char *value) {
	indigo_set_text_item_value(AGENT_PLANNER_STATUS_PROPERTY->items + index, value);
}

static void compute_status(indigo_device *device) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	bool stale = false;
	time_t now = planner_time();
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		for (int j = 0; j < task->execution_count; j++) {
			planner_execution *execution = task->execution + j;
			if (execution->state == PLANNER_PLANNED) {
				stale = stale || execution->latest < now;
			}
		}
	}
	set_status(device, STATUS_PHASE, DEVICE_PRIVATE_DATA->phase);
	if (DEVICE_PRIVATE_DATA->save_suspended) {
		set_status(device, STATUS_REASON, "automatic saving suspended after an incomplete configuration restore, CONFIG.SAVE resumes it");
	} else if (DEVICE_PRIVATE_DATA->process == PROCESS_EXECUTE) {
		set_status(device, STATUS_REASON, DEVICE_PRIVATE_DATA->exec_reason);
	} else if (*DEVICE_PRIVATE_DATA->estimate_task) {
		set_status(device, STATUS_REASON, "estimating duration");
	} else if (store->count == 0) {
		set_status(device, STATUS_REASON, "no tasks");
	} else {
		set_status(device, STATUS_REASON, "");
	}
	char value[INDIGO_VALUE_SIZE];
	if (*DEVICE_PRIVATE_DATA->plan_failure) {
		snprintf(value, sizeof(value), "FAILED: %s", DEVICE_PRIVATE_DATA->plan_failure);
		set_status(device, STATUS_PLAN, value);
	} else if (DEVICE_PRIVATE_DATA->plan_dirty) {
		set_status(device, STATUS_PLAN, "DIRTY");
	} else if (stale && DEVICE_PRIVATE_DATA->process == PROCESS_NONE) {
		set_status(device, STATUS_PLAN, "STALE");
	} else {
		set_status(device, STATUS_PLAN, "VALID");
	}
	planner_format_timestamp(DEVICE_PRIVATE_DATA->planned_at, value, sizeof(value));
	set_status(device, STATUS_PLANNED_AT, DEVICE_PRIVATE_DATA->planned_at ? value : "");
	if (DEVICE_PRIVATE_DATA->night.found) {
		char start[32], end[32];
		planner_format_timestamp(DEVICE_PRIVATE_DATA->night.start, start, sizeof(start));
		planner_format_timestamp(DEVICE_PRIVATE_DATA->night.end, end, sizeof(end));
		snprintf(value, sizeof(value), "%s %s", start, end);
		set_status(device, STATUS_NIGHT, value);
	} else {
		set_status(device, STATUS_NIGHT, "");
	}
	planner_format_timestamp(DEVICE_PRIVATE_DATA->last_unsafe_published, value, sizeof(value));
	set_status(device, STATUS_LAST_UNSAFE, DEVICE_PRIVATE_DATA->last_unsafe_published ? value : "");
}

static void progress_tick(indigo_device *device);

// 6.1: AGENT_PLANNER_TASK_PROGRESS is Busy while a record of the planner runs, also while it is paused, with
// min(99, 100 × elapsed / expected) in whole percent, where elapsed leaves out the time it was paused
// (planner_exec_elapsed()) and expected is the duration it was dispatched with; otherwise Ok with 0. It is published
// only when the percent or the state changes. While the record runs unpaused, progress_tick() comes back when the next
// whole percent is reached.
static void update_progress(indigo_device *device) {
	indigo_cancel_pending_handler(device, progress_tick);
	const char *uuid = *DEVICE_PRIVATE_DATA->record ? DEVICE_PRIVATE_DATA->record : DEVICE_PRIVATE_DATA->orphan;
	planner_task *task = NULL;
	int index = *uuid ? planner_exec_find(&DEVICE_PRIVATE_DATA->store, uuid, &task) : -1;
	indigo_property_state state = INDIGO_OK_STATE;
	double progress = 0;
	if (index >= 0 && task->execution[index].state == PLANNER_RUNNING) {
		planner_execution *execution = task->execution + index;
		double expected = execution->end > execution->start ? (double)(execution->end - execution->start) : planner_task_duration(task, NULL);
		double elapsed = (double)planner_exec_elapsed(execution, planner_time());
		state = INDIGO_BUSY_STATE;
		progress = fmin(99, floor(100 * elapsed / expected));
		if (execution->pause_start == 0 && progress < 99) {
			queue_handler(device, INDIGO_TASK_PRIORITY_TIME, fmax(1, ceil((progress + 1) * expected / 100) - elapsed), progress_tick);
		}
	}
	if (AGENT_PLANNER_TASK_PROGRESS_PROPERTY->state == state && AGENT_PLANNER_TASK_PROGRESS_ITEM->number.value == progress) {
		return;
	}
	PROPERTY_LOCK;
	AGENT_PLANNER_TASK_PROGRESS_PROPERTY->state = state;
	AGENT_PLANNER_TASK_PROGRESS_ITEM->number.value = progress;
	PROPERTY_UNLOCK;
	indigo_update_property(device, AGENT_PLANNER_TASK_PROGRESS_PROPERTY, NULL);
}

static void progress_tick(indigo_device *device) {
	update_progress(device);
}

// The status, then the progress of the running record, which changes with the same events.
static void publish_status(indigo_device *device) {
	PROPERTY_LOCK;
	compute_status(device);
	AGENT_PLANNER_STATUS_PROPERTY->state = INDIGO_OK_STATE;
	PROPERTY_UNLOCK;
	indigo_update_property(device, AGENT_PLANNER_STATUS_PROPERTY, NULL);
	update_progress(device);
}

// Additions and changes publish the tasks first, removals the status first, so the status never names a record
// the client has not received or that is already deleted (5.1).
static void publish(indigo_device *device, bool removal) {
	if (removal) {
		publish_status(device);
		publish_tasks(device);
	} else {
		publish_tasks(device);
		publish_status(device);
	}
}

// A planning run may remove some records and add others in one handler: on a removal the status goes first, then all
// task changes in one update, then the status again (5.1).
static void publish_plan(indigo_device *device, bool removal) {
	if (removal) {
		publish_status(device);
	}
	publish_tasks(device);
	publish_status(device);
}

// -------------------------------------------------------------------------------- Executor and estimation, defined below (6.6, 7, 11.3)

static void estimator_kick(indigo_device *device);
static void scripting_appeared(indigo_device *device);
static void scripting_lost(indigo_device *device);
static void reconcile(indigo_device *device, bool unresolved);
static void try_reconcile(indigo_device *device);
static void release_stale(indigo_device *device);
static void estimate_timeout(indigo_device *device);
static void update_safety_agent(indigo_device *device);
static void executor_event(indigo_device *device);
static planner_task *current_task(indigo_device *device, int *index);

// The current AGENT_PLANNER_OPERATION_DURATIONS, in the order of planner_slow_step (6.6).
static void operation_durations(indigo_device *device, double durations[PLANNER_SLOW_COUNT]) {
	for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
		durations[i] = AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY->items[i].number.value;
	}
}

// -------------------------------------------------------------------------------- Persistence (11.1)

static void save_config(indigo_device *device, bool forced) {
	if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		DEVICE_PRIVATE_DATA->save_pending = true;
		return;
	}
	if (DEVICE_PRIVATE_DATA->save_suspended && !forced) {
		return;
	}
	DEVICE_PRIVATE_DATA->save_pending = false;
	indigo_save_property(device, NULL, AGENT_PROCESS_FEATURES_PROPERTY);
	indigo_save_property(device, NULL, AGENT_PLANNER_SETTINGS_PROPERTY);
	indigo_save_property(device, NULL, AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY);
	// Each task is a replayed ADD carrying its store form; AGENT_PLANNER_TASKS itself is never saved.
	indigo_property *add = indigo_init_text_property(NULL, device->name, AGENT_PLANNER_ADD_TASK_PROPERTY_NAME, TASKS_GROUP, "Add task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
	indigo_init_text_item(add->items, AGENT_PLANNER_ADD_TASK_ITEM_NAME, "Task", "%s", "");
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		char *text = planner_task_serialize(task, true);
		size_t size = strlen(text);
		// A stored form the restore would cut is not written at all, so the rest of the file stays restorable (13.1);
		// the condition is reported once until the task fits again.
		if (size > PLANNER_STORED_TASK_LIMIT) {
			if (!task->not_saved) {
				task->not_saved = true;
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "Task %s is not saved: its stored form of %zu bytes exceeds the configuration limit of %d bytes", task->uuid, size, PLANNER_STORED_TASK_LIMIT);
				indigo_send_message(device, NULL, "Task %s is not saved: its stored form of %zu bytes exceeds the configuration limit of %d bytes, it will be missing after a restart", task->uuid, size, PLANNER_STORED_TASK_LIMIT);
			}
			indigo_safe_free(text);
			continue;
		}
		task->not_saved = false;
		indigo_set_text_item_value(add->items, text);
		indigo_safe_free(text);
		indigo_save_property(device, NULL, add);
	}
	for (int i = 0; i < DEVICE_PRIVATE_DATA->refused_count; i++) {
		indigo_set_text_item_value(add->items, DEVICE_PRIVATE_DATA->refused[i]);
		indigo_save_property(device, NULL, add);
	}
	indigo_release_property(add);
	if (DEVICE_CONTEXT->property_save_file_handle != NULL) {
		indigo_uni_close(&DEVICE_CONTEXT->property_save_file_handle);
		CONFIG_PROPERTY->state = INDIGO_OK_STATE;
		if (CONFIG_PROPERTY->count != 3) {
			indigo_delete_property(device, CONFIG_PROPERTY, NULL);
			CONFIG_PROPERTY->count = 3;
			indigo_define_property(device, CONFIG_PROPERTY, NULL);
		}
	} else {
		// The file could not be opened or the configuration was locked by a restore; the next mutation tries again.
		DEVICE_PRIVATE_DATA->save_pending = true;
		CONFIG_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	CONFIG_SAVE_ITEM->sw.value = false;
	indigo_update_property(device, CONFIG_PROPERTY, NULL);
}

static void clear_refused(indigo_device *device) {
	for (int i = 0; i < DEVICE_PRIVATE_DATA->refused_count; i++) {
		indigo_safe_free(DEVICE_PRIVATE_DATA->refused[i]);
	}
	indigo_safe_free(DEVICE_PRIVATE_DATA->refused);
	DEVICE_PRIVATE_DATA->refused = NULL;
	DEVICE_PRIVATE_DATA->refused_count = 0;
}

static void keep_refused(indigo_device *device, const char *text) {
	DEVICE_PRIVATE_DATA->refused = indigo_safe_realloc(DEVICE_PRIVATE_DATA->refused, (DEVICE_PRIVATE_DATA->refused_count + 1) * sizeof(char *));
	DEVICE_PRIVATE_DATA->refused[DEVICE_PRIVATE_DATA->refused_count++] = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
}

// Polls the base restore on the queue; CONFIG is hidden, so its end is not observable as an update.
static void config_load_finalizer(indigo_device *device) {
	if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		queue_handler(device, INDIGO_TASK_PRIORITY_NORMAL, 0.1, config_load_finalizer);
		return;
	}
	if (CONFIG_PROPERTY->state == INDIGO_ALERT_STATE) {
		DEVICE_PRIVATE_DATA->save_suspended = true;
		indigo_send_message(device, NULL, "The planner configuration was not restored completely, automatic saving is suspended until CONFIG.SAVE");
	}
	bool changed = false;
	time_t now = planner_time();
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	for (int i = 0; i < store->count; i++) {
		changed = planner_task_apply_expiry(store->task[i], now) || changed;
	}
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	// Stored RUNNING records are resolved when the Scripting Agent can be asked (11.3).
	for (int i = 0; i < store->count && !DEVICE_PRIVATE_DATA->reconcile_pending; i++) {
		DEVICE_PRIVATE_DATA->reconcile_pending = planner_task_is_running(store->task[i]);
	}
	// Replayed tasks are published once, here, when the restore has ended.
	publish(device, false);
	if (changed || DEVICE_PRIVATE_DATA->save_pending) {
		save_config(device, false);
	}
	DEVICE_PRIVATE_DATA->restored = true;
	try_reconcile(device);
	// A release deferred during the restore is sent now when no RUNNING record waits for its reconciliation.
	release_stale(device);
	// 6.6: a task without an estimate of its current body is estimated after the attach.
	estimator_kick(device);
}

static void config_handler(indigo_device *device, void *data) {
	planner_request *request = data;
	indigo_property *property = request->property;
	bool load = indigo_switch_match(CONFIG_LOAD_ITEM, property);
	// CONFIG is kept BUSY from the LOAD request on until the restore runs, so nothing is saved and no replay is
	// mistaken meanwhile; it leaves BUSY only right before the base handler starts the restore, or when the load is refused.
	bool queued_load = load && DEVICE_PRIVATE_DATA->load_queued;
	DEVICE_PRIVATE_DATA->load_queued = DEVICE_PRIVATE_DATA->load_queued && !queued_load;
	if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE && !queued_load) {
		// Only a restore started below keeps CONFIG BUSY here, and its finalizer writes a save that is pending meanwhile.
		indigo_send_message(device, NULL, "Configuration restore is in progress");
	} else if (indigo_switch_match(CONFIG_SAVE_ITEM, property)) {
		DEVICE_PRIVATE_DATA->save_suspended = false;
		save_config(device, true);
		publish_status(device);
	} else if (load) {
		bool running = FILTER_DEVICE_CONTEXT->running_process;
		planner_store *store = &DEVICE_PRIVATE_DATA->store;
		for (int i = 0; i < store->count && !running; i++) {
			running = planner_task_is_running(store->task[i]);
		}
		if (running) {
			CONFIG_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, NULL, "The planner configuration can't be loaded while a process or a task is running");
			// A change queued while CONFIG was BUSY for this load is written now.
			if (DEVICE_PRIVATE_DATA->save_pending) {
				save_config(device, false);
			}
		} else {
			// A load replaces the task list.
			bool removal = store->count > 0;
			planner_store_clear(store);
			clear_refused(device);
			DEVICE_PRIVATE_DATA->save_pending = false;
			if (removal) {
				publish(device, true);
			}
			CONFIG_PROPERTY->state = INDIGO_OK_STATE;
			indigo_device_change_property(device, NULL, property);
			config_load_finalizer(device);
		}
	} else if (indigo_switch_match(CONFIG_REMOVE_ITEM, property)) {
		indigo_device_change_property(device, NULL, property);
	}
	release_request(request);
}

// PROFILE stays hidden as in every filter agent, and the base handler ignores a request to a property it never defined,
// so the planner selects the profile itself: the selected profile chooses the file of the next save and load (11.1).
static void profile_handler(indigo_device *device, planner_request *request) {
	if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		indigo_send_message(device, NULL, "Configuration restore is in progress");
		return;
	}
	indigo_property_copy_values(PROFILE_PROPERTY, request->property, false);
	int profile = 0;
	for (int i = 0; i < PROFILE_PROPERTY->count; i++) {
		if (PROFILE_PROPERTY->items[i].sw.value) {
			profile = i;
			break;
		}
	}
	indigo_uni_handle *handle = indigo_open_config_file(device->name, profile, false, ".config");
	int count = handle != NULL ? 3 : 1;
	if (handle != NULL) {
		indigo_uni_close(&handle);
	}
	if (CONFIG_PROPERTY->count != count) {
		indigo_delete_property(device, CONFIG_PROPERTY, NULL);
		CONFIG_PROPERTY->count = count;
		indigo_define_property(device, CONFIG_PROPERTY, NULL);
	}
	PROFILE_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, PROFILE_PROPERTY, NULL);
}

// -------------------------------------------------------------------------------- AGENT_PLANNER_ADD_TASK (3.7)

static void add_task_handler(indigo_device *device, planner_request *request) {
	SET_BUSY(AGENT_PLANNER_ADD_TASK_PROPERTY);
	indigo_item *item = indigo_get_item(request->property, AGENT_PLANNER_ADD_TASK_ITEM_NAME);
	const char *text = item ? indigo_get_text_item_value(item) : "";
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	planner_task *task = planner_task_new();
	char error[INDIGO_VALUE_SIZE];
	bool ok = planner_task_parse(text, request->replay ? PLANNER_PARSE_STORE : PLANNER_PARSE_CLIENT, task, error, sizeof(error));
	// A replayed text longer than any saved one was cut by the XML parser (13.2); it is not kept, since it is not the
	// stored text.
	bool cut = request->replay && strlen(text) > PLANNER_STORED_TASK_LIMIT;
	if (cut) {
		snprintf(error, sizeof(error), "the stored text reaches the configuration limit of %d bytes and was cut", PLANNER_CONFIG_VALUE_LIMIT);
		ok = false;
	}
	if (ok) {
		if (*task->uuid == 0) {
			do {
				planner_new_uuid(task->uuid);
			} while (planner_store_uuid_used(store, task->uuid));
		} else if (planner_store_find(store, task->uuid) != NULL) {
			snprintf(error, sizeof(error), "duplicate task %s", task->uuid);
			ok = false;
		}
	}
	if (ok && store->count >= PLANNER_MAX_TASKS) {
		snprintf(error, sizeof(error), "task limit (%d) reached", PLANNER_MAX_TASKS);
		ok = false;
	}
	if (!ok) {
		if (request->replay) {
			if (!cut) {
				keep_refused(device, text);
			}
			if (*task->uuid) {
				REJECT(AGENT_PLANNER_ADD_TASK_PROPERTY, "Stored task %s was not restored: %s", task->uuid, error);
			} else {
				REJECT(AGENT_PLANNER_ADD_TASK_PROPERTY, "A stored task was not restored: %s", error);
			}
		} else {
			REJECT(AGENT_PLANNER_ADD_TASK_PROPERTY, "%s", error);
		}
		planner_task_free(task);
		return;
	}
	if (!request->replay || task->created == 0) {
		task->created = planner_time();
	}
	// A stored known estimate takes its duration from its counts, the current overheads and operation durations (6.6).
	double durations[PLANNER_SLOW_COUNT];
	operation_durations(device, durations);
	planner_estimate_overheads(task, SETTING(SETTING_FRAME_OVERHEAD), SETTING(SETTING_OPERATION_OVERHEAD), durations);
	planner_store_insert(store, task);
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	// A replayed task is published by the load finalizer, once for the whole restore.
	if (!request->replay) {
		save_config(device, false);
		publish(device, false);
	}
	PROPERTY_LOCK;
	indigo_set_text_item_value(AGENT_PLANNER_ADD_TASK_ITEM, "");
	PROPERTY_UNLOCK;
	publish_property(device, AGENT_PLANNER_ADD_TASK_PROPERTY, INDIGO_OK_STATE, false, "Task %s added", task->uuid);
	// 6.6: an estimate is requested at ADD.
	if (!request->replay) {
		if (task->kind == PLANNER_URGENT && DEVICE_PRIVATE_DATA->process != PROCESS_EXECUTE) {
			indigo_send_message(device, NULL, "Urgent task queued, but EXECUTE_PLAN is not running");
		}
		estimator_kick(device);
		executor_event(device);
	}
}

// -------------------------------------------------------------------------------- AGENT_PLANNER_TASKS edit and delete (3.7)

static void tasks_handler(indigo_device *device, planner_request *request) {
	SET_BUSY(AGENT_PLANNER_TASKS_PROPERTY);
	indigo_property *property = request->property;
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	planner_task **edited = indigo_safe_malloc((property->count + 1) * sizeof(planner_task *));
	planner_task **targets = indigo_safe_malloc((property->count + 1) * sizeof(planner_task *));
	char error[INDIGO_VALUE_SIZE] = "";
	// The write is applied as a whole or not at all: everything is validated first.
	for (int i = 0; i < property->count && !*error; i++) {
		indigo_item *item = property->items + i;
		const char *text = indigo_get_text_item_value(item);
		planner_task *task = planner_store_find(store, item->name);
		if (task == NULL) {
			snprintf(error, sizeof(error), "unknown task %s", item->name);
			break;
		}
		for (int j = 0; j < i; j++) {
			if (targets[j] == task) {
				snprintf(error, sizeof(error), "task %s is written twice", task->uuid);
				break;
			}
		}
		if (*error) {
			break;
		}
		targets[i] = task;
		if (is_blank_text(text)) {
			// The sequence of a cancelled execution still runs until it is stopped.
			int current;
			if (planner_task_is_running(task) || (DEVICE_PRIVATE_DATA->cancelling && current_task(device, &current) == task)) {
				snprintf(error, sizeof(error), "task %s is running", task->uuid);
			}
			continue;
		}
		planner_task *edit = planner_task_new();
		edited[i] = edit;
		char parse_error[INDIGO_VALUE_SIZE];
		if (!planner_task_parse(text, PLANNER_PARSE_CLIENT, edit, parse_error, sizeof(parse_error))) {
			snprintf(error, sizeof(error), "task %s: %s", task->uuid, parse_error);
		} else if (*edit->uuid && strcmp(edit->uuid, task->uuid)) {
			snprintf(error, sizeof(error), "task %s: line %d: @task: must equal the edited task", task->uuid, edit->task_line);
		} else if (edit->kind != task->kind) {
			snprintf(error, sizeof(error), "task %s: line %d: @kind: cannot change after ADD", task->uuid, edit->kind_line ? edit->kind_line : 1);
		}
	}
	if (*error) {
		for (int i = 0; i < property->count; i++) {
			planner_task_free(edited[i]);
		}
		indigo_safe_free(edited);
		indigo_safe_free(targets);
		REJECT(AGENT_PLANNER_TASKS_PROPERTY, "%s", error);
		return;
	}
	bool removal = false;
	time_t now = planner_time();
	for (int i = 0; i < property->count; i++) {
		if (edited[i] == NULL) {
			planner_store_remove(store, targets[i]);
			planner_task_free(targets[i]);
			removal = true;
			DEVICE_PRIVATE_DATA->plan_dirty = true;
		} else {
			int records = targets[i]->execution_count;
			unsigned result = planner_task_edit(targets[i], edited[i], now);
			if (result & PLANNER_EDIT_PLAN_AFFECTING) {
				DEVICE_PRIVATE_DATA->plan_dirty = true;
			}
			// A withdrawn planned time without data removes its record.
			if (targets[i]->execution_count < records) {
				removal = true;
			}
			planner_task_free(edited[i]);
		}
	}
	indigo_safe_free(edited);
	indigo_safe_free(targets);
	save_config(device, false);
	publish(device, removal);
	// 6.6: a body edit, or any edit of a task with a script error or a failed estimate, requests an estimate.
	estimator_kick(device);
	executor_event(device);
}

// -------------------------------------------------------------------------------- AGENT_PROCESS_FEATURES and AGENT_PLANNER_SETTINGS (5.2)

static void features_handler(indigo_device *device, planner_request *request) {
	SET_BUSY(AGENT_PROCESS_FEATURES_PROPERTY);
	bool before[NIGHT_ITEM_COUNT];
	int previous = 1;
	for (int i = 0; i < NIGHT_ITEM_COUNT; i++) {
		before[i] = AGENT_PLANNER_NIGHT_ITEMS[i].sw.value;
		if (before[i]) {
			previous = i;
		}
	}
	bool optimize = AGENT_PLANNER_OPTIMIZE_ALTITUDE_ITEM->sw.value;
	PROPERTY_LOCK;
	indigo_property_copy_values(AGENT_PROCESS_FEATURES_PROPERTY, request->property, false);
	// Exactly one night item is on: the first newly turned on wins, and turning the only one off is undone.
	int newly_on = -1;
	int on = -1;
	for (int i = 0; i < NIGHT_ITEM_COUNT; i++) {
		if (AGENT_PLANNER_NIGHT_ITEMS[i].sw.value) {
			if (on < 0) {
				on = i;
			}
			if (!before[i] && newly_on < 0) {
				newly_on = i;
			}
		}
	}
	int selected = newly_on >= 0 ? newly_on : on >= 0 ? on : previous;
	for (int i = 0; i < NIGHT_ITEM_COUNT; i++) {
		AGENT_PLANNER_NIGHT_ITEMS[i].sw.value = i == selected;
	}
	PROPERTY_UNLOCK;
	if (optimize != AGENT_PLANNER_OPTIMIZE_ALTITUDE_ITEM->sw.value || selected != previous) {
		DEVICE_PRIVATE_DATA->plan_dirty = true;
	}
	publish_property(device, AGENT_PROCESS_FEATURES_PROPERTY, INDIGO_OK_STATE, false, NULL);
	publish_status(device);
	if (!request->replay) {
		save_config(device, false);
	}
	// 5.2, 10: a change of MISSING_SAFETY_IS_SAFE re-evaluates the safety state at once.
	update_safety_agent(device);
	executor_event(device);
}

// 6.6: the known estimates follow the overheads and the operation durations at once; their counts are kept. Returns whether an estimate changed.
static bool estimates_follow_overheads(indigo_device *device) {
	bool estimates_changed = false;
	double durations[PLANNER_SLOW_COUNT];
	operation_durations(device, durations);
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	for (int i = 0; i < store->count; i++) {
		estimates_changed |= planner_estimate_overheads(store->task[i], SETTING(SETTING_FRAME_OVERHEAD), SETTING(SETTING_OPERATION_OVERHEAD), durations);
	}
	return estimates_changed;
}

static void settings_handler(indigo_device *device, planner_request *request) {
	SET_BUSY(AGENT_PLANNER_SETTINGS_PROPERTY);
	indigo_property *candidate = indigo_copy_property(NULL, AGENT_PLANNER_SETTINGS_PROPERTY);
	indigo_property_copy_values(candidate, request->property, false);
	double min_altitude = candidate->items[0].number.value;
	double max_altitude = candidate->items[1].number.value;
	indigo_release_property(candidate);
	if (min_altitude >= max_altitude) {
		REJECT(AGENT_PLANNER_SETTINGS_PROPERTY, "MIN_ALTITUDE must be below MAX_ALTITUDE");
		return;
	}
	PROPERTY_LOCK;
	indigo_property_copy_values(AGENT_PLANNER_SETTINGS_PROPERTY, request->property, false);
	PROPERTY_UNLOCK;
	publish_property(device, AGENT_PLANNER_SETTINGS_PROPERTY, INDIGO_OK_STATE, false, NULL);
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	if (estimates_follow_overheads(device) && !request->replay) {
		publish(device, false);
	}
	publish_status(device);
	if (!request->replay) {
		save_config(device, false);
	}
}

// 6.6: a change of AGENT_PLANNER_OPERATION_DURATIONS applies to the known estimates at once, as a change of the overheads does.
static void operation_durations_handler(indigo_device *device, planner_request *request) {
	SET_BUSY(AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY);
	PROPERTY_LOCK;
	indigo_property_copy_values(AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY, request->property, false);
	PROPERTY_UNLOCK;
	publish_property(device, AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY, INDIGO_OK_STATE, false, NULL);
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	if (estimates_follow_overheads(device) && !request->replay) {
		publish(device, false);
	}
	publish_status(device);
	if (!request->replay) {
		save_config(device, false);
	}
}

// AGENT_START_PROCESS.RESET: the features and settings return to their defaults and are saved; the tasks are user data
// and are kept, as are their records. The plan is dirty, the estimates follow the overheads and safety is evaluated again,
// as after the same changes made one by one.
static void reset_features_and_settings(indigo_device *device) {
	PROPERTY_LOCK;
	for (int i = 0; i < AGENT_PROCESS_FEATURES_PROPERTY->count; i++) {
		indigo_item *item = AGENT_PROCESS_FEATURES_PROPERTY->items + i;
		item->sw.value = item->sw.default_value;
	}
	for (int i = 0; i < AGENT_PLANNER_SETTINGS_PROPERTY->count; i++) {
		indigo_item *item = AGENT_PLANNER_SETTINGS_PROPERTY->items + i;
		item->number.value = item->number.target = item->number.default_value;
	}
	for (int i = 0; i < AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY->count; i++) {
		indigo_item *item = AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY->items + i;
		item->number.value = item->number.target = item->number.default_value;
	}
	PROPERTY_UNLOCK;
	publish_property(device, AGENT_PROCESS_FEATURES_PROPERTY, INDIGO_OK_STATE, false, NULL);
	publish_property(device, AGENT_PLANNER_SETTINGS_PROPERTY, INDIGO_OK_STATE, false, NULL);
	publish_property(device, AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY, INDIGO_OK_STATE, false, NULL);
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	if (estimates_follow_overheads(device)) {
		publish(device, false);
	}
	publish_status(device);
	save_config(device, false);
	update_safety_agent(device);
}

// -------------------------------------------------------------------------------- Binding (2.3)

// -------------------------------------------------------------------------------- Site (2.8)

// A GEOGRAPHIC_COORDINATES report of an agent of the Mount role, copied by a client callback.
typedef struct {
	char device[INDIGO_NAME_SIZE];
	bool deleted;
	bool has_latitude, has_longitude, has_elevation;
	planner_site site;
} site_report;

// The site of the related Mount Agent. 0° N, 0° E is an unset site, as for the Mount Agent itself. While a process runs
// the last valid site stays in use when the Mount Agent disappears. Returns whether the site in use changed.
static bool update_site(indigo_device *device) {
	observed_site *observed = NULL;
	for (int i = 0; i < SITE_SLOTS && *DEVICE_PRIVATE_DATA->mount_agent; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->observed[i].device, DEVICE_PRIVATE_DATA->mount_agent)) {
			observed = DEVICE_PRIVATE_DATA->observed + i;
			break;
		}
	}
	bool valid = observed != NULL && observed->valid;
	if (!valid && DEVICE_PRIVATE_DATA->process != PROCESS_NONE) {
		return false;
	}
	if (valid == DEVICE_PRIVATE_DATA->site_valid && (!valid || !memcmp(&observed->site, &DEVICE_PRIVATE_DATA->site, sizeof(planner_site)))) {
		return false;
	}
	DEVICE_PRIVATE_DATA->site_valid = valid;
	if (valid) {
		DEVICE_PRIVATE_DATA->site = observed->site;
	}
	// 6.9: a change of the site makes the plan dirty.
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	return true;
}

// A device keeps its slot until its property is deleted; a new device takes a free slot only, never the slot of another
// agent, also not of one that reported 0° N, 0° E. Reports of a device beyond the slots are ignored.
static void site_handler(indigo_device *device, void *data) {
	site_report *report = data;
	observed_site *slot = NULL;
	for (int i = 0; i < SITE_SLOTS && slot == NULL; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->observed[i].device, report->device)) {
			slot = DEVICE_PRIVATE_DATA->observed + i;
		}
	}
	for (int i = 0; i < SITE_SLOTS && slot == NULL && !report->deleted; i++) {
		if (!*DEVICE_PRIVATE_DATA->observed[i].device) {
			slot = DEVICE_PRIVATE_DATA->observed + i;
			memset(slot, 0, sizeof(observed_site));
			INDIGO_COPY_NAME(slot->device, report->device);
		}
	}
	if (slot != NULL) {
		if (report->deleted) {
			memset(slot, 0, sizeof(observed_site));
		} else {
			if (report->has_latitude) {
				slot->site.latitude = report->site.latitude;
			}
			if (report->has_longitude) {
				slot->site.longitude = report->site.longitude;
			}
			if (report->has_elevation) {
				slot->site.elevation = report->site.elevation;
			}
			slot->valid = slot->site.latitude != 0 || slot->site.longitude != 0;
		}
		if (update_site(device)) {
			publish_status(device);
		}
	}
	indigo_safe_free(report);
}

// -------------------------------------------------------------------------------- Meridian flip (2.4, 6.3)

// A MERIDIAN_FLIP report of an agent of the Scripting role, copied by a client callback.
typedef struct {
	char device[INDIGO_NAME_SIZE];
	bool deleted;
	bool has_enabled, has_offset;
	bool enabled;
	double offset;
} flip_report;

// MERIDIAN_FLIP of the related Scripting Agent; without the property no run flips. A change of what planning uses, the
// enabled flag or the offset of an enabled flip, makes the plan dirty (6.9). Returns whether it changed.
static bool update_flip(indigo_device *device) {
	observed_flip *observed = NULL;
	for (int i = 0; i < FLIP_SLOTS && *DEVICE_PRIVATE_DATA->scripting_agent; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->flips[i].device, DEVICE_PRIVATE_DATA->scripting_agent)) {
			observed = DEVICE_PRIVATE_DATA->flips + i;
			break;
		}
	}
	bool enabled = observed != NULL && observed->enabled;
	double offset = observed != NULL ? observed->offset : 0;
	if (enabled == DEVICE_PRIVATE_DATA->flip_enabled && (!enabled || offset == DEVICE_PRIVATE_DATA->flip_offset)) {
		return false;
	}
	DEVICE_PRIVATE_DATA->flip_enabled = enabled;
	DEVICE_PRIVATE_DATA->flip_offset = offset;
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	return true;
}

// The slots follow the rule of site_handler().
static void flip_handler(indigo_device *device, void *data) {
	flip_report *report = data;
	observed_flip *slot = NULL;
	for (int i = 0; i < FLIP_SLOTS && slot == NULL; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->flips[i].device, report->device)) {
			slot = DEVICE_PRIVATE_DATA->flips + i;
		}
	}
	for (int i = 0; i < FLIP_SLOTS && slot == NULL && !report->deleted; i++) {
		if (!*DEVICE_PRIVATE_DATA->flips[i].device) {
			slot = DEVICE_PRIVATE_DATA->flips + i;
			memset(slot, 0, sizeof(observed_flip));
			INDIGO_COPY_NAME(slot->device, report->device);
		}
	}
	if (slot != NULL) {
		if (report->deleted) {
			memset(slot, 0, sizeof(observed_flip));
		} else {
			if (report->has_enabled) {
				slot->enabled = report->enabled;
			}
			if (report->has_offset) {
				slot->offset = report->offset;
			}
		}
		if (update_flip(device)) {
			publish_status(device);
		}
	}
	indigo_safe_free(report);
}

// -------------------------------------------------------------------------------- Binding (2.3)

// The related Scripting Agent changed from previous to the current one (empty when none).
static void scripting_changed(indigo_device *device, const char *previous) {
	// 7.10: the Scripting Agent is gone: a running EXECUTE_PLAN ends, and a monitored orphan can no longer be observed.
	if (*previous) {
		scripting_lost(device);
	}
	// An estimate sent to the previous agent is not answered any more; it is sent again to the next one (6.6).
	if (*DEVICE_PRIVATE_DATA->estimate_token) {
		DEVICE_PRIVATE_DATA->estimate_token[0] = 0;
		indigo_cancel_pending_handler(device, estimate_timeout);
	}
	DEVICE_PRIVATE_DATA->reconcile_until = 0;
	DEVICE_PRIVATE_DATA->release_sent = false;
	planner_defaults_forget(&DEVICE_PRIVATE_DATA->store);
	if (*DEVICE_PRIVATE_DATA->scripting_agent) {
		scripting_appeared(device);
	}
}

// A request deselected the related Scripting Agent. It is handled before the binding is computed again, so a deselection
// and a new selection in quick succession, which the binding alone would not tell apart, still end the old binding.
static void scripting_unbound_handler(indigo_device *device, void *data) {
	char *name = data;
	if (*name && !strcmp(name, DEVICE_PRIVATE_DATA->scripting_agent)) {
		DEVICE_PRIVATE_DATA->scripting_agent[0] = 0;
		DEVICE_PRIVATE_DATA->role_agent[ROLE_SCRIPTING][0] = 0;
		scripting_changed(device, name);
	}
	indigo_safe_free(name);
}

static void binding_handler(indigo_device *device) {
	char previous[INDIGO_NAME_SIZE];
	INDIGO_COPY_NAME(previous, DEVICE_PRIVATE_DATA->scripting_agent);
	indigo_property *list = FILTER_RELATED_AGENT_LIST_PROPERTY;
	DEVICE_PRIVATE_DATA->scripting_agent[0] = DEVICE_PRIVATE_DATA->mount_agent[0] = 0;
	for (int role = 0; role < ROLE_COUNT; role++) {
		DEVICE_PRIVATE_DATA->role_agent[role][0] = 0;
		for (int i = 0; i < list->count; i++) {
			if (list->items[i].sw.value && agent_role(list->items[i].name) == role) {
				INDIGO_COPY_NAME(DEVICE_PRIVATE_DATA->role_agent[role], list->items[i].name);
				if (role == ROLE_SCRIPTING) {
					INDIGO_COPY_NAME(DEVICE_PRIVATE_DATA->scripting_agent, list->items[i].name);
				} else if (role == ROLE_MOUNT) {
					INDIGO_COPY_NAME(DEVICE_PRIVATE_DATA->mount_agent, list->items[i].name);
				}
				break;
			}
		}
	}
	update_site(device);
	update_flip(device);
	publish_status(device);
	update_safety_agent(device);
	if (strcmp(previous, DEVICE_PRIVATE_DATA->scripting_agent)) {
		scripting_changed(device, previous);
	}
	try_reconcile(device);
	release_stale(device);
}

static void binding_job(indigo_device *device, void *data) {
	binding_handler(device);
}

// -------------------------------------------------------------------------------- Processes (5.2)

// Ends RESCHEDULE_PLAN or EXECUTE_PLAN. Only a planning run that failed sets STATUS.PLAN to FAILED.
static void end_process(indigo_device *device, indigo_property_state state, const char *message, bool plan_failed) {
	DEVICE_PRIVATE_DATA->process = PROCESS_NONE;
	DEVICE_PRIVATE_DATA->phase = "IDLE";
	DEVICE_PRIVATE_DATA->estimate_task[0] = 0;
	DEVICE_PRIVATE_DATA->exec_reason[0] = 0;
	FILTER_DEVICE_CONTEXT->running_process = false;
	if (plan_failed) {
		planner_copy_value(DEVICE_PRIVATE_DATA->plan_failure, sizeof(DEVICE_PRIVATE_DATA->plan_failure), message);
	}
	// The site and the Auxiliary Agent kept while the process ran follow the related agents again.
	update_site(device);
	update_safety_agent(device);
	publish_status(device);
	PROPERTY_LOCK;
	AGENT_PLANNER_RESCHEDULE_PLAN_ITEM->sw.value = AGENT_PLANNER_EXECUTE_PLAN_ITEM->sw.value = false;
	PROPERTY_UNLOCK;
	publish_property(device, AGENT_START_PROCESS_PROPERTY, state, false, "%s", message);
	release_stale(device);
}

// Checked by the planning computation between its placement steps, and by the waits before it.
static bool process_aborted(void *context) {
	indigo_device *device = context;
	PROPERTY_LOCK;
	bool aborted = DEVICE_PRIVATE_DATA->abort_generation != DEVICE_PRIVATE_DATA->process_generation;
	PROPERTY_UNLOCK;
	return aborted;
}

static void sky_settings(indigo_device *device, planner_sky_settings *sky) {
	static const double night_limits[NIGHT_ITEM_COUNT] = { PLANNER_SKY_CIVIL, PLANNER_SKY_NAUTICAL, PLANNER_SKY_ASTRONOMICAL };
	sky->min_altitude = SETTING(SETTING_MIN_ALTITUDE);
	sky->max_altitude = SETTING(SETTING_MAX_ALTITUDE);
	sky->night_start_offset = SETTING(SETTING_NIGHT_START_OFFSET);
	sky->night_end_offset = SETTING(SETTING_NIGHT_END_OFFSET);
	sky->night_limit = PLANNER_SKY_NAUTICAL;
	for (int i = 0; i < NIGHT_ITEM_COUNT; i++) {
		if (AGENT_PLANNER_NIGHT_ITEMS[i].sw.value) {
			sky->night_limit = night_limits[i];
		}
	}
}

// RESUME runs before an ordinary or urgent dispatch in standby when an enabled hook declares it (9.2).
static bool resume_first(indigo_device *device) {
	return DEVICE_PRIVATE_DATA->standby && planner_hook_declared(&DEVICE_PRIVATE_DATA->store, PLANNER_TRIGGER_RESUME);
}

// The time those hooks take before a dispatch, for the plan and for the check at the dispatch.
static time_t resume_lead(indigo_device *device) {
	return resume_first(device) ? (time_t)llround(planner_hook_lead(&DEVICE_PRIVATE_DATA->store, PLANNER_TRIGGER_RESUME)) : 0;
}

static void plan_settings(indigo_device *device, planner_plan_settings *settings) {
	memset(settings, 0, sizeof(planner_plan_settings));
	settings->site = DEVICE_PRIVATE_DATA->site;
	sky_settings(device, &settings->sky);
	settings->optimize_altitude = AGENT_PLANNER_OPTIMIZE_ALTITUDE_ITEM->sw.value;
	settings->flip_penalty = SETTING(SETTING_FLIP_PENALTY);
	settings->meridian_flip = DEVICE_PRIVATE_DATA->flip_enabled;
	settings->meridian_offset = DEVICE_PRIVATE_DATA->flip_offset;
	// 6.5 stability: a plan that is not dirty changed by nothing but time and the progress of the executor; a run that ended
	// off its planned end within SLIP_TOLERANCE moves the runs after it (progress_end, shift_limit). The executor makes the
	// plan dirty when a planning input changes, among others when a new night begins (6.9).
	settings->keep_planned = !DEVICE_PRIVATE_DATA->plan_dirty && DEVICE_PRIVATE_DATA->planned_at != 0;
	settings->progress_end = DEVICE_PRIVATE_DATA->plan_progress ? DEVICE_PRIVATE_DATA->progress_end : 0;
	settings->shift_limit = (time_t)llround(SETTING(SETTING_SLIP_TOLERANCE) * 60);
	// 7.1: the NIGHT_START reservation follows the executor; RESCHEDULE_PLAN outside EXECUTE_PLAN reserves at the night start.
	// An occurrence still pending has not begun: its hooks run after the planning before STARTUP or after a pause.
	settings->executing = DEVICE_PRIVATE_DATA->process == PROCESS_EXECUTE;
	bool begun = settings->executing && !(DEVICE_PRIVATE_DATA->pending & PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_START));
	settings->night_start_done = begun ? DEVICE_PRIVATE_DATA->night_start_done : 0;
	settings->night_done_end = begun ? DEVICE_PRIVATE_DATA->night_done_end : 0;
	// 9.2: only the executor is ever in standby; its planning never falls into an occurrence, so all RESUME hooks are to come.
	settings->resume_lead = resume_lead(device);
}

// -------------------------------------------------------------------------------- Observed remote state (2.4)

static observed_scripting *scripting_slot(indigo_device *device, const char *name) {
	for (int i = 0; i < SCRIPTING_SLOTS && *name; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->scripting[i].device, name)) {
			return DEVICE_PRIVATE_DATA->scripting + i;
		}
	}
	return NULL;
}

// The observed state of the related Scripting Agent, NULL before it defined a property.
static observed_scripting *related_scripting(indigo_device *device) {
	return scripting_slot(device, DEVICE_PRIVATE_DATA->scripting_agent);
}

static bool remote_busy(indigo_device *device, const char *name) {
	for (int i = 0; i < PROCESS_SLOTS && *name; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->processes[i].device, name)) {
			return DEVICE_PRIVATE_DATA->processes[i].busy;
		}
	}
	return false;
}

static bool remote_present(indigo_device *device, const char *name) {
	for (int i = 0; i < PROCESS_SLOTS && *name; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->processes[i].device, name)) {
			return true;
		}
	}
	return false;
}

// " @ host" of an agent name, "" for a local agent.
static const char *agent_host(const char *name) {
	const char *at = strstr(name, " @ ");
	return at != NULL ? at : "";
}

// The name of an agent in the namespace of the Scripting Agent: without the host of a remote Scripting Agent (2.3).
static void local_name(const char *name, char *buffer, size_t size) {
	snprintf(buffer, size, "%s", name);
	char *at = strstr(buffer, " @ ");
	if (at != NULL) {
		*at = 0;
	}
}

// The agent of a role in use, in this planner's namespace: the related one, otherwise the default name on the host of
// the Scripting Agent (2.3); "" for an unselected Solver, which is taken from SEQUENCER_OWNER.SOLVER.
static void agent_in_use(indigo_device *device, int role, char *buffer, size_t size) {
	static const char *defaults[ROLE_COUNT] = { NULL, "Mount Agent", NULL, "Imager Agent", "Guider Agent", NULL };
	const char *host = agent_host(DEVICE_PRIVATE_DATA->scripting_agent);
	if (*DEVICE_PRIVATE_DATA->role_agent[role]) {
		snprintf(buffer, size, "%s", DEVICE_PRIVATE_DATA->role_agent[role]);
	} else if (role == ROLE_SOLVER) {
		observed_scripting *slot = related_scripting(device);
		snprintf(buffer, size, "%s%s", slot != NULL && *slot->solver ? slot->solver : "", slot != NULL && *slot->solver ? host : "");
	} else if (defaults[role] != NULL) {
		snprintf(buffer, size, "%s%s", defaults[role], host);
	} else {
		buffer[0] = 0;
	}
}

static void send_script(indigo_device *device, const char *script) {
	if (*DEVICE_PRIVATE_DATA->scripting_agent) {
		indigo_change_text_property_1_raw(FILTER_DEVICE_CONTEXT->client, DEVICE_PRIVATE_DATA->scripting_agent, PLANNER_RUN_SCRIPT_PROPERTY_NAME, PLANNER_RUN_SCRIPT_ITEM_NAME, script);
	}
}

static void send_release(indigo_device *device) {
	char *script = planner_script_release(device->name);
	send_script(device, script);
	indigo_safe_free(script);
	DEVICE_PRIVATE_DATA->release_sent = true;
}

// -------------------------------------------------------------------------------- Track rate offset (8.4 of DESIGN.md)

// A track rate offset a run set, for example by set_object_motion(), never carries into another run. The clearing starts
// after every run and before a dispatch that finds an offset, and it is over only when the mount shows an offset of 0 that
// is not BUSY: a mount drops a change while it still processes another one, so the change is sent when the property is no
// longer BUSY and sent again until the offset is 0. It ends at the latest after STOP_TIMEOUT. The clearing never waits in a
// handler and is independent of the process, so it also continues after the end of EXECUTE_PLAN.
#define CLEAR_RETRY_DELAY											1
#define CLEAR_HOOK_WAIT												5			// the longest wait of an UNSAFE, NIGHT_END or SHUTDOWN hook
#define CLEAR_DEFINE_WAIT											2			// the longest wait for the property of a Mount Agent that is not related
#define CLEAR_TOLERANCE												0.001	// "/s

static void executor_event(indigo_device *device);

static observed_offset *offset_slot(indigo_device *device, const char *name) {
	for (int i = 0; i < OFFSET_SLOTS && *name; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->offsets[i].device, name)) {
			return DEVICE_PRIVATE_DATA->offsets + i;
		}
	}
	return NULL;
}

// The mount whose offset is checked and cleared: the one the sequencer was taken with, also when it is not related any
// more or has disappeared, otherwise the one in use.
static void offset_mount(indigo_device *device, char *buffer) {
	observed_scripting *scripting = related_scripting(device);
	if (scripting != NULL && *scripting->mount && !strcmp(scripting->owner, device->name)) {
		snprintf(buffer, INDIGO_NAME_SIZE, "%s%s", scripting->mount, agent_host(DEVICE_PRIVATE_DATA->scripting_agent));
	} else {
		agent_in_use(device, ROLE_MOUNT, buffer, INDIGO_NAME_SIZE);
	}
}

// A mount without the property has no offset. A mount that answered the clearing with ALERT still has it, whatever value
// it shows.
static bool offset_is_clear(indigo_device *device, const char *mount) {
	observed_offset *slot = offset_slot(device, mount);
	if (slot == NULL) {
		return true;
	}
	bool refused = slot->state == INDIGO_ALERT_STATE && DEVICE_PRIVATE_DATA->clear_sent && !strcmp(mount, DEVICE_PRIVATE_DATA->clear_mount);
	return slot->state != INDIGO_BUSY_STATE && !refused && fabs(slot->ra) < CLEAR_TOLERANCE && fabs(slot->dec) < CLEAR_TOLERANCE;
}

static void clear_offset_step(indigo_device *device);

static void clear_offset_end(indigo_device *device) {
	indigo_cancel_pending_handler(device, clear_offset_step);
	DEVICE_PRIVATE_DATA->clearing = DEVICE_PRIVATE_DATA->clear_direct = false;
	executor_event(device);
}

// One step of the clearing, on every change of the observed offset, at the time of a retry and at the deadline.
static void clear_offset_step(indigo_device *device) {
	if (!DEVICE_PRIVATE_DATA->clearing) {
		return;
	}
	const char *mount = DEVICE_PRIVATE_DATA->clear_mount;
	observed_scripting *scripting = related_scripting(device);
	double now = indigo_monotonic_time();
	// A sequence that runs now, or the sequencer of another owner: the offset is no longer this planner's.
	if (scripting != NULL ? (scripting->sequence_defined && scripting->sequence_state == INDIGO_BUSY_STATE) || (scripting->owner_defined && *scripting->owner && strcmp(scripting->owner, device->name)) : !DEVICE_PRIVATE_DATA->clear_direct) {
		clear_offset_end(device);
		return;
	}
	observed_offset *slot = offset_slot(device, mount);
	double next = DEVICE_PRIVATE_DATA->clear_until;
	if (slot == NULL && strcmp(mount, DEVICE_PRIVATE_DATA->mount_agent) && now < DEVICE_PRIVATE_DATA->clear_since + CLEAR_DEFINE_WAIT) {
		next = DEVICE_PRIVATE_DATA->clear_since + CLEAR_DEFINE_WAIT;
	} else if (offset_is_clear(device, mount)) {
		clear_offset_end(device);
		return;
	} else if (now >= DEVICE_PRIVATE_DATA->clear_until) {
		indigo_send_message(device, NULL, "The track rate offset of %s was not cleared within STOP_TIMEOUT", mount);
		clear_offset_end(device);
		return;
	} else if (slot->state != INDIGO_BUSY_STATE) {
		if (now >= DEVICE_PRIVATE_DATA->clear_next) {
			DEVICE_PRIVATE_DATA->clear_sent = true;
			DEVICE_PRIVATE_DATA->clear_next = now + CLEAR_RETRY_DELAY;
			if (scripting != NULL) {
				char name[INDIGO_NAME_SIZE];
				local_name(mount, name, sizeof(name));
				char *script = planner_script_clear_offset(device->name, name, slot->has_dec);
				send_script(device, script);
				indigo_safe_free(script);
			} else {
				static const char *items[] = { MOUNT_TRACK_RATE_OFFSET_RA_ITEM_NAME, MOUNT_TRACK_RATE_OFFSET_DEC_ITEM_NAME };
				static const double values[] = { 0, 0 };
				indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, mount, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME, slot->has_dec ? 2 : 1, items, values);
			}
		}
		next = fmin(next, DEVICE_PRIVATE_DATA->clear_next);
	}
	indigo_cancel_pending_handler(device, clear_offset_step);
	queue_handler(device, INDIGO_TASK_PRIORITY_TIME, fmax(next - now, 0), clear_offset_step);
}

// With direct the Scripting Agent is lost.
static void clear_offset_start(indigo_device *device, bool direct) {
	char mount[INDIGO_NAME_SIZE];
	offset_mount(device, mount);
	if (strcmp(mount, DEVICE_PRIVATE_DATA->clear_mount)) {
		INDIGO_COPY_NAME(DEVICE_PRIVATE_DATA->clear_mount, mount);
		DEVICE_PRIVATE_DATA->clear_sent = false;
	}
	DEVICE_PRIVATE_DATA->clearing = true;
	DEVICE_PRIVATE_DATA->clear_direct = direct;
	DEVICE_PRIVATE_DATA->clear_since = indigo_monotonic_time();
	DEVICE_PRIVATE_DATA->clear_until = DEVICE_PRIVATE_DATA->clear_since + SETTING(SETTING_STOP_TIMEOUT);
	DEVICE_PRIVATE_DATA->clear_next = 0;
	if (offset_slot(device, DEVICE_PRIVATE_DATA->clear_mount) == NULL && strcmp(DEVICE_PRIVATE_DATA->clear_mount, DEVICE_PRIVATE_DATA->mount_agent)) {
		indigo_property property = { 0 };
		INDIGO_COPY_NAME(property.device, DEVICE_PRIVATE_DATA->clear_mount);
		INDIGO_COPY_NAME(property.name, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME);
		indigo_enumerate_properties(FILTER_DEVICE_CONTEXT->client, &property);
	}
	clear_offset_step(device);
}

typedef enum {
	OFFSET_CLEAR = 0,		// the run may start
	OFFSET_PENDING,			// the mount has not cleared the offset yet; the end of the clearing makes the next decision
	OFFSET_FAILED				// it did not within STOP_TIMEOUT
} offset_result;

static void offset_wait_end(indigo_device *device) {
	DEVICE_PRIVATE_DATA->offset_waiting = false;
	DEVICE_PRIVATE_DATA->offset_since = 0;
}

// The state of the offset before a dispatch. A hook that closes or parks (closing) is not held longer than
// CLEAR_HOOK_WAIT and runs also with an offset that was not cleared. Both limits count from the first decision that
// waited, whatever happens to the clearings meanwhile.
static offset_result offset_before_run(indigo_device *device, bool closing) {
	char mount[INDIGO_NAME_SIZE];
	offset_mount(device, mount);
	double now = indigo_monotonic_time();
	offset_result result = OFFSET_PENDING;
	if (DEVICE_PRIVATE_DATA->offset_since == 0) {
		DEVICE_PRIVATE_DATA->offset_since = now;
		// A clearing in progress, for example one left by the previous process, gets the full time of the wait.
		DEVICE_PRIVATE_DATA->clear_until = now + SETTING(SETTING_STOP_TIMEOUT);
	}
	if (offset_is_clear(device, mount)) {
		result = OFFSET_CLEAR;
	} else if (closing && now >= DEVICE_PRIVATE_DATA->offset_since + CLEAR_HOOK_WAIT) {
		indigo_send_message(device, NULL, "The hook starts although the track rate offset of %s is not cleared", mount);
		result = OFFSET_CLEAR;
	} else if (!closing && now >= DEVICE_PRIVATE_DATA->offset_since + SETTING(SETTING_STOP_TIMEOUT)) {
		result = OFFSET_FAILED;
	}
	if (result == OFFSET_PENDING) {
		DEVICE_PRIVATE_DATA->offset_waiting = true;
		if (!DEVICE_PRIVATE_DATA->clearing || strcmp(mount, DEVICE_PRIVATE_DATA->clear_mount)) {
			clear_offset_start(device, false);
		}
	} else {
		offset_wait_end(device);
		if (DEVICE_PRIVATE_DATA->clearing) {
			clear_offset_end(device);
		}
	}
	return result;
}

// 2.5.5: SEQUENCER_OWNER of the related Scripting Agent names this planner while no process runs, no orphan is monitored
// and no stored RUNNING record waits for its reconciliation, for example after a restart during EXECUTE_PLAN: the stale
// ownership is released, once until the owner changes. Nothing is released before the restore of the attach has ended or
// while a restore runs, because a stored RUNNING record may still arrive and be an orphan that keeps the ownership (11.3).
static void release_stale(indigo_device *device) {
	if (!DEVICE_PRIVATE_DATA->restored || CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		return;
	}
	observed_scripting *slot = related_scripting(device);
	if (slot == NULL || !slot->owner_defined) {
		return;
	}
	if (strcmp(slot->owner, device->name)) {
		DEVICE_PRIVATE_DATA->release_sent = false;
		return;
	}
	if (DEVICE_PRIVATE_DATA->process == PROCESS_NONE && !*DEVICE_PRIVATE_DATA->orphan && !DEVICE_PRIVATE_DATA->reconcile_pending && !DEVICE_PRIVATE_DATA->release_sent) {
		indigo_send_message(device, NULL, "The stale sequencer ownership of the planner is released");
		send_release(device);
	}
}

// -------------------------------------------------------------------------------- Estimation (6.6)

static void executor_tick(indigo_device *device);

static void schedule_tick(indigo_device *device, double delay) {
	indigo_cancel_pending_handler(device, executor_tick);
	queue_handler(device, INDIGO_TASK_PRIORITY_TIME, delay > 0 ? delay : 0, executor_tick);
}

// An event that may change a decision: an immediate tick while the executor waits or a sequence of the planner runs,
// whose checks see urgent tasks and safety (7.2 step 1).
static void executor_event(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->process == PROCESS_EXECUTE && (DEVICE_PRIVATE_DATA->exec == EXEC_WAITING || DEVICE_PRIVATE_DATA->exec == EXEC_RUNNING)) {
		schedule_tick(device, 0);
	}
}

// Estimates run whenever a Scripting Agent is related, also outside of EXECUTE_PLAN and during a sequence.
static bool estimator_available(indigo_device *device) {
	return *DEVICE_PRIVATE_DATA->scripting_agent != 0;
}

// The position and the rates the script of a task gets at a time, topocentric when the site is known.
static void script_position(indigo_device *device, const planner_task *task, time_t time, planner_position *position) {
	planner_sky_position(task, DEVICE_PRIVATE_DATA->site_valid ? &DEVICE_PRIVATE_DATA->site : NULL, time, true, position);
}

// Sends the estimate of the next task that needs one, one at a time; its answer or its timeout sends the next one. The
// validation of task defaults goes first, because the runs wait for it (11.3 of DESIGN.md).
static void estimator_kick(indigo_device *device) {
	if (*DEVICE_PRIVATE_DATA->estimate_token || !estimator_available(device) || CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		return;
	}
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	planner_task *task = NULL;
	for (int i = 0; i < store->count && task == NULL; i++) {
		if (planner_defaults_declared(store->task[i]) && planner_estimate_needed(store->task[i])) {
			task = store->task[i];
		}
	}
	for (int i = 0; i < store->count && task == NULL; i++) {
		if (planner_estimate_needed(store->task[i])) {
			task = store->task[i];
		}
	}
	if (task == NULL) {
		return;
	}
	planner_estimate_token(task, DEVICE_PRIVATE_DATA->estimate_token, sizeof(DEVICE_PRIVATE_DATA->estimate_token));
	DEVICE_PRIVATE_DATA->estimate_until = indigo_monotonic_time() + PLANNER_ESTIMATE_WAIT;
	indigo_cancel_pending_handler(device, estimate_timeout);
	queue_handler(device, INDIGO_TASK_PRIORITY_TIME, PLANNER_ESTIMATE_WAIT, estimate_timeout);
	planner_position position;
	script_position(device, task, planner_time(), &position);
	char *script = planner_script_run(task, -1, device->name, DEVICE_PRIVATE_DATA->estimate_token, NULL, &position);
	send_script(device, script);
	indigo_safe_free(script);
}

// The task the estimate in flight belongs to, while it still has the body that was estimated.
static planner_task *estimated_task(indigo_device *device) {
	char uuid[PLANNER_UUID_SIZE] = "";
	unsigned hash = 0;
	const char *token = DEVICE_PRIVATE_DATA->estimate_token + strlen(PLANNER_TOKEN_ESTIMATE);
	if (strlen(token) < PLANNER_UUID_SIZE || sscanf(token + PLANNER_UUID_SIZE, "%x", &hash) != 1) {
		return NULL;
	}
	memcpy(uuid, token, PLANNER_UUID_SIZE - 1);
	uuid[PLANNER_UUID_SIZE - 1] = 0;
	planner_task *task = planner_store_find(&DEVICE_PRIVATE_DATA->store, uuid);
	return task != NULL && task->body_hash == hash && planner_estimate_needed(task) ? task : NULL;
}

static void estimate_event(indigo_device *device, planner_task *task, const char *event) {
	task->last_event_time = planner_time();
	planner_copy_text(task->last_event, event);
}

// The task defaults were found invalid, by their validation or by a run.
static void defaults_event(indigo_device *device, planner_task *task) {
	char event[INDIGO_VALUE_SIZE];
	snprintf(event, sizeof(event), "invalid defaults: %s", task->estimate_message);
	estimate_event(device, task, event);
	indigo_send_message(device, NULL, "The task defaults %s are invalid: %s", task->uuid, task->estimate_message);
}

// The estimate is over: what changed is saved and published at once, also when a planning run waiting for it is then
// aborted, and the next estimate is sent.
static void estimate_done(indigo_device *device, planner_task *task, double duration_before) {
	DEVICE_PRIVATE_DATA->estimate_token[0] = 0;
	indigo_cancel_pending_handler(device, estimate_timeout);
	if (task != NULL) {
		if (planner_task_duration(task, NULL) != duration_before || (task->kind != PLANNER_HOOK && task->estimate_state == PLANNER_ESTIMATE_SCRIPT_ERROR)) {
			DEVICE_PRIVATE_DATA->plan_dirty = true;
		}
		save_config(device, false);
		publish(device, false);
	}
	estimator_kick(device);
	executor_event(device);
}

static void estimate_answer(indigo_device *device, const planner_dispatch *dispatch) {
	planner_task *task = estimated_task(device);
	double before = task != NULL ? planner_task_duration(task, NULL) : 0;
	if (task != NULL) {
		char event[INDIGO_VALUE_SIZE];
		double durations[PLANNER_SLOW_COUNT];
		operation_durations(device, durations);
		switch (planner_estimate_apply(task, dispatch, SETTING(SETTING_FRAME_OVERHEAD), SETTING(SETTING_OPERATION_OVERHEAD), durations)) {
			case PLANNER_ESTIMATED:
				break;
			case PLANNER_ESTIMATED_UNKNOWN:
				estimate_event(device, task, "estimate unknown: the body has steps of unknown length");
				indigo_send_message(device, NULL, "Task %s: the body has steps of unknown length, the default of 60 min is used; set @duration in its header", task->uuid);
				break;
			case PLANNER_ESTIMATED_SCRIPT_ERROR:
				if (task->kind == PLANNER_HOOK) {
					defaults_event(device, task);
					break;
				}
				snprintf(event, sizeof(event), "estimate failed: script error: %s", task->estimate_message);
				estimate_event(device, task, event);
				indigo_send_message(device, NULL, "Task %s: script error: %s; the task is not planned until an edit", task->uuid, task->estimate_message);
				break;
			case PLANNER_ESTIMATED_ENVIRONMENT:
				if (task->kind == PLANNER_HOOK) {
					snprintf(event, sizeof(event), "defaults not validated: %s", task->estimate_message);
					estimate_event(device, task, event);
					indigo_send_message(device, NULL, "The task defaults %s are not validated: %s", task->uuid, task->estimate_message);
					break;
				}
				snprintf(event, sizeof(event), "estimate failed: %s", task->estimate_message);
				estimate_event(device, task, event);
				indigo_send_message(device, NULL, "Task %s: no duration estimate, %s; the default of 60 min is used; set @duration in its header", task->uuid, task->estimate_message);
				break;
		}
	}
	estimate_done(device, task, before);
}

static void estimate_timeout(indigo_device *device) {
	if (!*DEVICE_PRIVATE_DATA->estimate_token || indigo_monotonic_time() < DEVICE_PRIVATE_DATA->estimate_until - 0.05) {
		return;
	}
	planner_task *task = estimated_task(device);
	double before = task != NULL ? planner_task_duration(task, NULL) : 0;
	if (task != NULL) {
		planner_estimate_fail(task, "no answer within 10 s");
		if (task->kind == PLANNER_HOOK) {
			estimate_event(device, task, "defaults not validated: no answer within 10 s");
			indigo_send_message(device, NULL, "The task defaults %s are not validated: no answer within 10 s", task->uuid);
		} else {
			estimate_event(device, task, "estimate failed: no answer within 10 s");
			indigo_send_message(device, NULL, "Task %s: no duration estimate within 10 s, the default of 60 min is used; set @duration in its header", task->uuid);
		}
	}
	estimate_done(device, task, before);
}

// A Scripting Agent appeared: estimates that failed because of the environment are retried (6.6).
static void scripting_appeared(indigo_device *device) {
	if (planner_estimate_retry_environment(&DEVICE_PRIVATE_DATA->store) > 0) {
		publish(device, false);
	}
	estimator_kick(device);
}

// 6.1, 6.6: before computing, planning waits for the pending estimates of its candidates, each answered or failed within
// PLANNER_ESTIMATE_WAIT seconds by the estimator. Returns true while it waits; the wait is a poll on the queue, so requests
// that arrive meanwhile are handled.
static bool await_estimates(indigo_device *device) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	planner_task *pending = NULL;
	for (int i = 0; i < store->count && pending == NULL && estimator_available(device); i++) {
		if (planner_plan_estimate_pending(store->task[i])) {
			pending = store->task[i];
		}
	}
	if (pending != NULL) {
		estimator_kick(device);
	}
	if (pending == NULL || !*DEVICE_PRIVATE_DATA->estimate_token) {
		if (*DEVICE_PRIVATE_DATA->estimate_task) {
			DEVICE_PRIVATE_DATA->estimate_task[0] = 0;
			publish_status(device);
		}
		return false;
	}
	if (strcmp(DEVICE_PRIVATE_DATA->estimate_task, pending->uuid)) {
		snprintf(DEVICE_PRIVATE_DATA->estimate_task, sizeof(DEVICE_PRIVATE_DATA->estimate_task), "%s", pending->uuid);
		DEVICE_PRIVATE_DATA->phase = "ESTIMATING";
		if (DEVICE_PRIVATE_DATA->process == PROCESS_EXECUTE) {
			planner_copy_value(DEVICE_PRIVATE_DATA->exec_reason, sizeof(DEVICE_PRIVATE_DATA->exec_reason), "estimating duration");
		}
		publish_status(device);
	}
	return true;
}

// -------------------------------------------------------------------------------- Planning runs (6.7, 6.9)

// One planning run on the queue: compute, save, publish (6.7). Returns false when it was aborted, with every record as it
// was before; the message is the result of 5.2 either way.
static bool run_planning(indigo_device *device, char *message, size_t size) {
	planner_plan_settings settings;
	plan_settings(device, &settings);
	planner_plan_result result;
	time_t now = planner_time();
	double started = indigo_monotonic_time();
	bool completed = planner_plan(&DEVICE_PRIVATE_DATA->store, &settings, now, process_aborted, device, &result);
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Planning run %s in %.3f s, %ld evaluations, %ld ALTITUDE evaluations%s, %s plan", completed ? "completed" : "aborted", indigo_monotonic_time() - started, result.evaluations, result.altitude_evaluations, result.budget_exhausted ? " (budget spent)" : "", !settings.optimize_altitude ? "COMPACT" : result.kept ? "kept ALTITUDE" : result.altitude_used ? "ALTITUDE" : "COMPACT fallback");
	if (!completed) {
		snprintf(message, size, "Planning aborted");
		planner_plan_result_free(&result);
		return false;
	}
	char end[32];
	planner_format_timestamp(result.horizon.end, end, sizeof(end));
	snprintf(message, size, "Planned %d of %d outstanding executions until %s", result.placed, result.requested, end);
	DEVICE_PRIVATE_DATA->plan_dirty = DEVICE_PRIVATE_DATA->plan_progress = false;
	DEVICE_PRIVATE_DATA->progress_end = 0;
	DEVICE_PRIVATE_DATA->plan_failure[0] = 0;
	DEVICE_PRIVATE_DATA->planned_at = now;
	DEVICE_PRIVATE_DATA->night = result.horizon.night;
	DEVICE_PRIVATE_DATA->horizon_end = result.horizon.end;
	planner_copy_value(DEVICE_PRIVATE_DATA->reserved_urgent, sizeof(DEVICE_PRIVATE_DATA->reserved_urgent), result.reserved_urgent);
	DEVICE_PRIVATE_DATA->reserved_start = result.reserved_start;
	DEVICE_PRIVATE_DATA->reserved_end = result.reserved_end;
	DEVICE_PRIVATE_DATA->resume_end = settings.resume_lead > 0 && result.reserved_start > 0 ? now + settings.resume_lead : 0;
	if (result.horizon.no_night) {
		indigo_send_message(device, NULL, "No night starts within 24 h, the night hooks do not run");
	} else if (result.horizon.night.open_end) {
		indigo_send_message(device, NULL, "The Sun does not rise above the night limit, the night does not end");
	}
	save_config(device, false);
	publish_plan(device, result.records_removed);
	for (int i = 0; i < result.message_count; i++) {
		indigo_send_message(device, NULL, "%s", result.messages[i]);
	}
	planner_plan_result_free(&result);
	return true;
}

// -------------------------------------------------------------------------------- Restart reconciliation (11.3)

static void orphan_end(indigo_device *device) {
	DEVICE_PRIVATE_DATA->orphan[0] = 0;
	DEVICE_PRIVATE_DATA->orphan_abort_observed = false;
	release_stale(device);
}

// A stored RUNNING record whose sequence still runs on the Scripting Agent, confirmed by its dispatch marker, is an orphan
// monitored until its sequence ends; every other one, and with unresolved every one but the orphan, failed with an
// unknown outcome. A stale ownership of this planner is released when no process runs and no orphan is monitored.
static void reconcile(indigo_device *device, bool unresolved) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	observed_scripting *slot = related_scripting(device);
	time_t now = planner_time();
	bool changed = false;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		for (int j = 0; j < task->execution_count; j++) {
			planner_execution *execution = task->execution + j;
			if (execution->state != PLANNER_RUNNING || !strcmp(execution->uuid, DEVICE_PRIVATE_DATA->orphan) || !strcmp(execution->uuid, DEVICE_PRIVATE_DATA->record)) {
				continue;
			}
			bool orphan = !unresolved && !*DEVICE_PRIVATE_DATA->orphan && slot != NULL && slot->dispatch.defined && planner_dispatch_runs(&slot->dispatch, device->name, execution->uuid) && slot->sequence_defined && slot->sequence_state == INDIGO_BUSY_STATE;
			if (orphan) {
				snprintf(DEVICE_PRIVATE_DATA->orphan, sizeof(DEVICE_PRIVATE_DATA->orphan), "%s", execution->uuid);
				DEVICE_PRIVATE_DATA->orphan_abort_observed = false;
				indigo_send_message(device, NULL, "Execution %s of task %s still runs after the restart and is monitored", execution->uuid, task->uuid);
				continue;
			}
			planner_exec_fail(task, j, "interrupted by planner restart, outcome unknown", now);
			indigo_send_message(device, NULL, "Execution %s of task %s was interrupted by the planner restart, its outcome is unknown", execution->uuid, task->uuid);
			changed = true;
		}
	}
	if (!unresolved) {
		DEVICE_PRIVATE_DATA->reconcile_pending = false;
	}
	if (changed) {
		DEVICE_PRIVATE_DATA->plan_dirty = true;
		save_config(device, false);
		publish(device, false);
	}
	release_stale(device);
}

static void reconcile_timer(indigo_device *device) {
	try_reconcile(device);
}

// 11.3 needs AGENT_PLANNER_DISPATCH and SEQUENCE_STATE of the related Scripting Agent. A remote agent may be related
// during its enumeration, so the reconciliation waits until both were observed, at most START_TIMEOUT after the first
// attempt, through a delayed handler; an agent that defines neither meanwhile has no marker (the last row of 11.3).
static void try_reconcile(indigo_device *device) {
	if (!DEVICE_PRIVATE_DATA->reconcile_pending || !*DEVICE_PRIVATE_DATA->scripting_agent || CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		return;
	}
	observed_scripting *slot = related_scripting(device);
	bool observed = slot != NULL && slot->dispatch.defined && slot->sequence_defined;
	double now = indigo_monotonic_time();
	if (!observed && DEVICE_PRIVATE_DATA->reconcile_until == 0) {
		DEVICE_PRIVATE_DATA->reconcile_until = now + SETTING(SETTING_START_TIMEOUT);
		indigo_cancel_pending_handler(device, reconcile_timer);
		queue_handler(device, INDIGO_TASK_PRIORITY_TIME, SETTING(SETTING_START_TIMEOUT), reconcile_timer);
		return;
	}
	if (!observed && now < DEVICE_PRIVATE_DATA->reconcile_until - 0.05) {
		return;
	}
	indigo_cancel_pending_handler(device, reconcile_timer);
	DEVICE_PRIVATE_DATA->reconcile_until = 0;
	reconcile(device, false);
}

// Resolves the stored RUNNING records before a RESCHEDULE_PLAN or an EXECUTE_PLAN: with the Scripting Agent first by the
// dispatch marker, then the last row of 11.3 for every one still unresolved. The marker is read also while reconcile_pending
// is not set: config_load_finalizer() sets it up to 0.1 s after the end of the restore, and the start may come before.
static void reconcile_at_start(indigo_device *device) {
	if (*DEVICE_PRIVATE_DATA->scripting_agent) {
		reconcile(device, false);
	}
	reconcile(device, true);
	DEVICE_PRIVATE_DATA->reconcile_pending = false;
}

// -------------------------------------------------------------------------------- RESCHEDULE_PLAN (5.2, 6)

// Polls the waits of a RESCHEDULE_PLAN on the queue and then runs the planning computation.
static void reschedule_finalizer(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->process != PROCESS_RESCHEDULE) {
		return;
	}
	if (process_aborted(device)) {
		end_process(device, INDIGO_ALERT_STATE, "Planning aborted", true);
		return;
	}
	if (!DEVICE_PRIVATE_DATA->site_valid) {
		end_process(device, INDIGO_ALERT_STATE, "No site: relate a Mount Agent with a valid site", true);
		return;
	}
	if (await_estimates(device)) {
		queue_handler(device, INDIGO_TASK_PRIORITY_NORMAL, 0.1, reschedule_finalizer);
		return;
	}
	DEVICE_PRIVATE_DATA->phase = "PLANNING";
	char message[INDIGO_VALUE_SIZE];
	bool completed = run_planning(device, message, sizeof(message));
	end_process(device, completed ? INDIGO_OK_STATE : INDIGO_ALERT_STATE, message, !completed);
}

// -------------------------------------------------------------------------------- EXECUTE_PLAN (7)

static void set_phase(indigo_device *device, const char *phase, const char *reason) {
	DEVICE_PRIVATE_DATA->phase = phase;
	planner_copy_value(DEVICE_PRIVATE_DATA->exec_reason, sizeof(DEVICE_PRIVATE_DATA->exec_reason), reason);
	publish_status(device);
}

// A message makes an update that changes nothing reach the clients, so every request gets its answer. BUSY without ABORT
// and STOP is an ABORT_TASK in progress.
static void publish_abort_state(indigo_device *device, indigo_property_state state, bool abort, bool stop, const char *message) {
	PROPERTY_LOCK;
	AGENT_ABORT_PROCESS_ITEM->sw.value = abort;
	AGENT_PLANNER_STOP_ITEM->sw.value = stop;
	AGENT_PLANNER_ABORT_TASK_ITEM->sw.value = state == INDIGO_BUSY_STATE && !abort && !stop;
	PROPERTY_UNLOCK;
	if (message != NULL) {
		publish_property(device, AGENT_ABORT_PROCESS_PROPERTY, state, false, "%s", message);
	} else {
		publish_property(device, AGENT_ABORT_PROCESS_PROPERTY, state, false, NULL);
	}
}

static void set_paused(indigo_device *device, bool paused, const char *message) {
	DEVICE_PRIVATE_DATA->paused = paused;
	PROPERTY_LOCK;
	AGENT_PAUSE_PROCESS_WAIT_ITEM->sw.value = paused;
	PROPERTY_UNLOCK;
	if (message != NULL) {
		publish_property(device, AGENT_PAUSE_PROCESS_PROPERTY, paused ? INDIGO_BUSY_STATE : INDIGO_OK_STATE, false, "%s", message);
	} else {
		publish_property(device, AGENT_PAUSE_PROCESS_PROPERTY, paused ? INDIGO_BUSY_STATE : INDIGO_OK_STATE, false, NULL);
	}
}

// The running record is a hook of UNSAFE, NIGHT_END or SHUTDOWN (one of its current triggers suffices): the planner never
// pauses it. A pause requested while it runs, or before it is dispatched, is not forwarded to its sequence and its record
// does not show it; the planner itself still becomes paused and holds everything else (7.6, 10).
static bool pause_exempt(indigo_device *device) {
	planner_task *task;
	int index = planner_exec_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->record, &task);
	return index >= 0 && task->kind == PLANNER_HOOK && (DEVICE_PRIVATE_DATA->hook_triggers & PLANNER_TRIGGERS_NOT_PAUSED) != 0;
}

// The phase of a running record: PAUSED while the pause reaches its sequence, STOPPING while a STOP lets the record
// dispatched before it finish, otherwise HOOK (also for the SHUTDOWN hooks of the automatic stop) or RUNNING.
static const char *running_phase(indigo_device *device) {
	planner_task *task;
	int index = planner_exec_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->record, &task);
	if (DEVICE_PRIVATE_DATA->paused && !pause_exempt(device)) {
		return "PAUSED";
	}
	if (DEVICE_PRIVATE_DATA->stop_requested) {
		return "STOPPING";
	}
	return index >= 0 && task->kind == PLANNER_HOOK ? "HOOK" : "RUNNING";
}

// 7.6: PAUSE_WAIT is forwarded to the running sequence, and its record says so; a hook record keeps its triggers (9.1).
// The time the record is paused is left out of its run length and its progress (planner_exec_pause()). Nothing is
// forwarded to a hook that pause_exempt() exempts, and its time counts.
static void forward_pause(indigo_device *device, bool paused) {
	if (pause_exempt(device)) {
		return;
	}
	planner_task *task;
	int index = planner_exec_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->record, &task);
	if (index >= 0 && task->execution[index].state == PLANNER_RUNNING) {
		planner_exec_pause(task, index, paused, planner_time());
		if (task->kind == PLANNER_HOOK) {
			char text[INDIGO_VALUE_SIZE + 16];
			planner_trigger_text(DEVICE_PRIVATE_DATA->hook_triggers, text, INDIGO_VALUE_SIZE);
			if (paused) {
				strcat(text, ", paused");
			}
			planner_copy_text(task->execution[index].description, text);
		} else {
			planner_copy_text(task->execution[index].description, paused ? "paused" : "");
		}
		publish(device, false);
	}
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, DEVICE_PRIVATE_DATA->scripting_agent, AGENT_PAUSE_PROCESS_PROPERTY_NAME, AGENT_PAUSE_PROCESS_WAIT_ITEM_NAME, paused);
}

// Every end of the standby: an execution the plan kept from an urgent start because of the RESUME hooks may fit now (6.9),
// whether they ran, were stopped or are not needed any more. A plan made without the standby counts no such time, so this
// plans again once.
static void end_standby(indigo_device *device) {
	if (planner_time() < DEVICE_PRIVATE_DATA->resume_end) {
		DEVICE_PRIVATE_DATA->plan_dirty = true;
	}
	DEVICE_PRIVATE_DATA->resume_end = 0;
	DEVICE_PRIVATE_DATA->standby = false;
}

// The hook and hold state of a process (9, 10); the time of the last unsafe report is kept (Q8). A progress replan belongs
// to the process whose run ended (7.12): the next process does not shift its plan for it.
static void reset_hooks(indigo_device *device) {
	end_standby(device);
	DEVICE_PRIVATE_DATA->ending = false;
	DEVICE_PRIVATE_DATA->plan_progress = false;
	DEVICE_PRIVATE_DATA->progress_end = 0;
	DEVICE_PRIVATE_DATA->urgent[0] = 0;
	DEVICE_PRIVATE_DATA->pending = DEVICE_PRIVATE_DATA->occurrence = DEVICE_PRIVATE_DATA->hook_triggers = 0;
	DEVICE_PRIVATE_DATA->occurrence_count = DEVICE_PRIVATE_DATA->occurrence_next = DEVICE_PRIVATE_DATA->occurrence_declared = DEVICE_PRIVATE_DATA->served_count = 0;
	DEVICE_PRIVATE_DATA->occurrence_failed = DEVICE_PRIVATE_DATA->started_up = DEVICE_PRIVATE_DATA->startup_done = DEVICE_PRIVATE_DATA->idle_ran = DEVICE_PRIVATE_DATA->held_replanned = false;
	DEVICE_PRIVATE_DATA->hold = DEVICE_PRIVATE_DATA->hold_reported = false;
	DEVICE_PRIVATE_DATA->night_start_done = DEVICE_PRIVATE_DATA->night_done_end = DEVICE_PRIVATE_DATA->night_end_due = 0;
	DEVICE_PRIVATE_DATA->night_skip_start = DEVICE_PRIVATE_DATA->night_skip_end = 0;
	DEVICE_PRIVATE_DATA->exec_night_at = 0;
	DEVICE_PRIVATE_DATA->hook_failure[0] = 0;
}

// Every end of EXECUTE_PLAN releases the sequencer (2.5.4), clears the pause and leaves AGENT_ABORT_PROCESS OK with both
// items off. SHUTDOWN, which runs before the automatic stop or the horizon end (never before an end by STOP), has run
// before this.
static void finish_execute(indigo_device *device, indigo_property_state state, const char *message) {
	indigo_cancel_pending_handler(device, executor_tick);
	if (*DEVICE_PRIVATE_DATA->record) {
		clear_offset_start(device, false);
	}
	if (DEVICE_PRIVATE_DATA->exec != EXEC_NONE && !*DEVICE_PRIVATE_DATA->orphan) {
		send_release(device);
	}
	DEVICE_PRIVATE_DATA->exec = EXEC_NONE;
	offset_wait_end(device);
	DEVICE_PRIVATE_DATA->record[0] = 0;
	DEVICE_PRIVATE_DATA->token[0] = 0;
	DEVICE_PRIVATE_DATA->owner_taken = DEVICE_PRIVATE_DATA->ownership_lost = DEVICE_PRIVATE_DATA->stop_requested = DEVICE_PRIVATE_DATA->aborting = DEVICE_PRIVATE_DATA->cancelling = DEVICE_PRIVATE_DATA->adopt_start = false;
	DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_NONE;
	DEVICE_PRIVATE_DATA->adopted_failure[0] = 0;
	reset_hooks(device);
	if (DEVICE_PRIVATE_DATA->paused || AGENT_PAUSE_PROCESS_PROPERTY->state != INDIGO_OK_STATE) {
		set_paused(device, false, NULL);
	}
	publish_abort_state(device, INDIGO_OK_STATE, false, false, NULL);
	if (state == INDIGO_ALERT_STATE) {
		indigo_send_message(device, NULL, "%s", message);
	}
	end_process(device, state, message, false);
}

static planner_task *current_task(indigo_device *device, int *index) {
	planner_task *task;
	*index = planner_exec_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->record, &task);
	return *index >= 0 ? task : NULL;
}

static void record_changed(indigo_device *device) {
	save_config(device, false);
	publish(device, false);
}

static void send_prepare(indigo_device *device);

// The end by STOP (owner decision of 2026-11-29, superseding design 7.7 and 9): no hook runs, not even SHUTDOWN, and
// nothing pending is served. The process ends OK with "Plan execution stopped"; an end already in progress (the SHUTDOWN
// of the automatic stop) keeps its state and message, and a stopping failure of the hook that ran when the STOP arrived
// ends it ALERT with that failure, as an ALERT end overrides an OK one.
static void finish_stop(indigo_device *device) {
	char message[INDIGO_VALUE_SIZE];
	indigo_property_state state = INDIGO_OK_STATE;
	planner_copy_value(message, sizeof(message), "Plan execution stopped");
	if (DEVICE_PRIVATE_DATA->ending) {
		state = DEVICE_PRIVATE_DATA->end_state;
		planner_copy_value(message, sizeof(message), DEVICE_PRIVATE_DATA->end_message);
	}
	if (DEVICE_PRIVATE_DATA->occurrence_failed && state != INDIGO_ALERT_STATE) {
		state = INDIGO_ALERT_STATE;
		planner_copy_value(message, sizeof(message), DEVICE_PRIVATE_DATA->hook_failure);
	}
	finish_execute(device, state, message);
}

// After the outcome of an execution or a hook: an ownership loss ends the process, so do an ABORT and a STOP (also for an adopted
// orphan, whose start has not happened yet), an adopted orphan continues the start, otherwise the next decision follows
// at once. An adopted SHUTDOWN hook that failed with a stopping failure ends the process ALERT at once; the failure of
// any other adopted hook is kept for execute_started(), which runs SHUTDOWN and ends with it (9.2).
static void after_execution(indigo_device *device) {
	unsigned triggers = DEVICE_PRIVATE_DATA->hook_triggers;
	bool cancelled = DEVICE_PRIVATE_DATA->cancelling;
	DEVICE_PRIVATE_DATA->cancelling = false;
	if (*DEVICE_PRIVATE_DATA->record) {
		clear_offset_start(device, false);
	}
	DEVICE_PRIVATE_DATA->record[0] = 0;
	DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_NONE;
	DEVICE_PRIVATE_DATA->abort_observed = false;
	DEVICE_PRIVATE_DATA->urgent[0] = 0;
	DEVICE_PRIVATE_DATA->hook_triggers = 0;
	if (DEVICE_PRIVATE_DATA->ownership_lost) {
		finish_execute(device, INDIGO_ALERT_STATE, "Sequencer ownership lost");
	} else if (DEVICE_PRIVATE_DATA->aborting) {
		// An ABORT that waited for the answer of a dispatch that started no sequence (execute_abort()).
		finish_execute(device, INDIGO_ALERT_STATE, "Plan execution aborted");
	} else if (DEVICE_PRIVATE_DATA->stop_requested) {
		finish_stop(device);
	} else if (DEVICE_PRIVATE_DATA->adopt_start && DEVICE_PRIVATE_DATA->occurrence_failed && (triggers & PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SHUTDOWN))) {
		char message[INDIGO_VALUE_SIZE];
		planner_copy_value(message, sizeof(message), DEVICE_PRIVATE_DATA->hook_failure);
		finish_execute(device, INDIGO_ALERT_STATE, message);
	} else if (DEVICE_PRIVATE_DATA->adopt_start) {
		DEVICE_PRIVATE_DATA->adopt_start = false;
		if (DEVICE_PRIVATE_DATA->occurrence_failed) {
			planner_copy_value(DEVICE_PRIVATE_DATA->adopted_failure, sizeof(DEVICE_PRIVATE_DATA->adopted_failure), DEVICE_PRIVATE_DATA->hook_failure);
		}
		send_prepare(device);
	} else {
		DEVICE_PRIVATE_DATA->exec = EXEC_WAITING;
		schedule_tick(device, 0);
	}
	if (cancelled && DEVICE_PRIVATE_DATA->process == PROCESS_EXECUTE) {
		// The end of an ABORT_TASK; an end of the process has answered it in finish_execute().
		publish_abort_state(device, INDIGO_OK_STATE, false, false, "The execution is cancelled, the plan execution continues");
	}
}

// 7.8: abort the sequence and the Guider Agent in use, then wait for idle agents within STOP_TIMEOUT.
static void stop_sequence(indigo_device *device, const char *message) {
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, DEVICE_PRIVATE_DATA->scripting_agent, AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
	char guider[INDIGO_NAME_SIZE];
	agent_in_use(device, ROLE_GUIDER, guider, sizeof(guider));
	if (remote_present(device, guider)) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, guider, AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
	}
	DEVICE_PRIVATE_DATA->exec = EXEC_STOPPING;
	DEVICE_PRIVATE_DATA->deadline = indigo_monotonic_time() + SETTING(SETTING_STOP_TIMEOUT);
	planner_copy_value(DEVICE_PRIVATE_DATA->stop_message, sizeof(DEVICE_PRIVATE_DATA->stop_message), message);
	set_phase(device, "STOPPING_SEQUENCE", "stopping the running sequence");
	// The first check runs at once: agents that are idle already end the wait without an event.
	schedule_tick(device, 0);
}

static bool agents_idle(indigo_device *device) {
	observed_scripting *slot = related_scripting(device);
	if (slot != NULL && slot->sequence_defined && slot->sequence_state == INDIGO_BUSY_STATE) {
		return false;
	}
	static const int roles_in_use[] = { ROLE_IMAGER, ROLE_MOUNT, ROLE_GUIDER, ROLE_SOLVER };
	for (int i = 0; i < 4; i++) {
		char name[INDIGO_NAME_SIZE];
		agent_in_use(device, roles_in_use[i], name, sizeof(name));
		if (remote_busy(device, name)) {
			return false;
		}
	}
	return true;
}

// 7.8 step 3: a user ABORT and the abort of a late start end the process once the agents are idle; an urgent or unsafe
// interruption (8.2, 10) and an ABORT_TASK continue it with the next decision.
static void stop_check(indigo_device *device) {
	int index;
	planner_task *task = current_task(device, &index);
	// The SEQUENCE_STATE of a dispatched run may arrive after its confirmation, so an interrupted run is idle only after
	// its BUSY was seen; a state observed before is that of the idle sequencer.
	bool interrupted = DEVICE_PRIVATE_DATA->cause == PLANNER_CAUSE_URGENT || DEVICE_PRIVATE_DATA->cause == PLANNER_CAUSE_UNSAFE || DEVICE_PRIVATE_DATA->cause == PLANNER_CAUSE_CANCEL;
	bool unseen = interrupted && !DEVICE_PRIVATE_DATA->aborting && task != NULL && (task->execution[index].state == PLANNER_RUNNING || DEVICE_PRIVATE_DATA->cancelling) && !DEVICE_PRIVATE_DATA->run_busy;
	if (!unseen && agents_idle(device)) {
		if (DEVICE_PRIVATE_DATA->aborting || DEVICE_PRIVATE_DATA->cause == PLANNER_CAUSE_NONE || DEVICE_PRIVATE_DATA->cause == PLANNER_CAUSE_USER) {
			finish_execute(device, INDIGO_ALERT_STATE, DEVICE_PRIVATE_DATA->stop_message);
			return;
		}
		observed_scripting *slot = related_scripting(device);
		if (task != NULL && task->execution[index].state == PLANNER_RUNNING && planner_exec_outcome(task, index, slot != NULL && slot->sequence_state == INDIGO_OK_STATE, slot != NULL ? slot->failure : "", DEVICE_PRIVATE_DATA->cause, DEVICE_PRIVATE_DATA->abort_observed, DEVICE_PRIVATE_DATA->urgent, planner_time()) != PLANNER_OUTCOME_KEPT) {
			DEVICE_PRIVATE_DATA->plan_dirty = true;
			record_changed(device);
		}
		after_execution(device);
		return;
	}
	double remaining = DEVICE_PRIVATE_DATA->deadline - indigo_monotonic_time();
	if (remaining > 0) {
		schedule_tick(device, remaining);
		return;
	}
	if (task != NULL && task->execution[index].state == PLANNER_RUNNING) {
		planner_exec_fail(task, index, "did not stop in time", planner_time());
		DEVICE_PRIVATE_DATA->plan_dirty = true;
		record_changed(device);
	}
	indigo_send_message(device, NULL, "The sequence or the agents did not stop within STOP_TIMEOUT");
	// SHUTDOWN is not run after a stop timeout: the old sequence still occupies the Scripting Agent (9.2).
	finish_execute(device, INDIGO_ALERT_STATE, "The running sequence did not stop in time");
}

// -------------------------------------------------------------------------------- Hooks (9)

static bool hook_served(indigo_device *device, const char *uuid, unsigned bit, bool consume) {
	for (int i = 0; i < DEVICE_PRIVATE_DATA->served_count; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->served[i], uuid) && (DEVICE_PRIVATE_DATA->served_masks[i] & bit)) {
			if (consume) {
				DEVICE_PRIVATE_DATA->served_masks[i] &= ~bit;
			}
			return true;
		}
	}
	return false;
}

static void hook_serve(indigo_device *device, const char *uuid, unsigned mask) {
	for (int i = 0; i < DEVICE_PRIVATE_DATA->served_count; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->served[i], uuid)) {
			DEVICE_PRIVATE_DATA->served_masks[i] |= mask;
			return;
		}
	}
	if (DEVICE_PRIVATE_DATA->served_count < PLANNER_MAX_TASKS) {
		snprintf(DEVICE_PRIVATE_DATA->served[DEVICE_PRIVATE_DATA->served_count], PLANNER_UUID_SIZE, "%s", uuid);
		DEVICE_PRIVATE_DATA->served_masks[DEVICE_PRIVATE_DATA->served_count++] = mask;
	}
}

// Pending occurrences of the mask are dropped, and so is what their hooks already ran for them.
static void cancel_triggers(indigo_device *device, unsigned mask) {
	DEVICE_PRIVATE_DATA->pending &= ~mask;
	for (int i = 0; i < DEVICE_PRIVATE_DATA->served_count; i++) {
		DEVICE_PRIVATE_DATA->served_masks[i] &= ~mask;
	}
}

static void cancel_occurrence(indigo_device *device) {
	DEVICE_PRIVATE_DATA->occurrence = 0;
	DEVICE_PRIVATE_DATA->occurrence_count = DEVICE_PRIVATE_DATA->occurrence_next = 0;
	DEVICE_PRIVATE_DATA->occurrence_failed = false;
}

// 9.2: SHUTDOWN runs, then the process ends with the state and message; an end by STOP never comes here (finish_stop()).
// The first end wins, except that an ALERT end overrides an OK one. The occurrences that run before SHUTDOWN by
// precedence (UNSAFE, NIGHT_END) stay pending; every other one is dropped.
static void request_end(indigo_device *device, indigo_property_state state, const char *message) {
	if (DEVICE_PRIVATE_DATA->ending) {
		// An ALERT end overrides a pending OK end, for example a failing UNSAFE hook before the SHUTDOWN of the automatic
		// stop; never the reverse.
		if (state == INDIGO_ALERT_STATE && DEVICE_PRIVATE_DATA->end_state != INDIGO_ALERT_STATE) {
			DEVICE_PRIVATE_DATA->end_state = state;
			planner_copy_value(DEVICE_PRIVATE_DATA->end_message, sizeof(DEVICE_PRIVATE_DATA->end_message), message);
		}
		return;
	}
	unsigned keep = PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_UNSAFE) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_END);
	DEVICE_PRIVATE_DATA->ending = true;
	DEVICE_PRIVATE_DATA->end_state = state;
	planner_copy_value(DEVICE_PRIVATE_DATA->end_message, sizeof(DEVICE_PRIVATE_DATA->end_message), message);
	cancel_triggers(device, ~keep);
	if (DEVICE_PRIVATE_DATA->occurrence & ~keep) {
		cancel_occurrence(device);
	}
	DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SHUTDOWN);
}

// The start of an occurrence: the enabled hooks that declare the trigger, in @priority (higher first), @created, UUID order, each once; a hook that
// also declares another pending occurrence runs once for both, and its record names both (9.1).
static void begin_occurrence(indigo_device *device, planner_trigger trigger, time_t now) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	unsigned bit = PLANNER_TRIGGER_BIT(trigger);
	planner_task **hooks = indigo_safe_malloc((PLANNER_MAX_TASKS + 1) * sizeof(planner_task *));
	DEVICE_PRIVATE_DATA->pending &= ~bit;
	int disabled = planner_hook_select(store, trigger, false, hooks, PLANNER_MAX_TASKS);
	for (int i = 0; i < disabled; i++) {
		indigo_send_message(device, NULL, "%s hook %s is disabled", planner_trigger_name(trigger), hooks[i]->uuid);
	}
	int count = planner_hook_select(store, trigger, true, hooks, PLANNER_MAX_TASKS);
	cancel_occurrence(device);
	DEVICE_PRIVATE_DATA->occurrence = bit;
	DEVICE_PRIVATE_DATA->occurrence_declared = count;
	unsigned following = DEVICE_PRIVATE_DATA->pending;
	for (int i = 0; i < count; i++) {
		if (hook_served(device, hooks[i]->uuid, bit, true)) {
			continue;
		}
		unsigned mask = bit | (hooks[i]->trigger_mask & following);
		if (mask != bit) {
			hook_serve(device, hooks[i]->uuid, mask & ~bit);
		}
		int n = DEVICE_PRIVATE_DATA->occurrence_count++;
		snprintf(DEVICE_PRIVATE_DATA->occurrence_hooks[n], PLANNER_UUID_SIZE, "%s", hooks[i]->uuid);
		DEVICE_PRIVATE_DATA->occurrence_masks[n] = mask;
	}
	indigo_safe_free(hooks);
	if (trigger == PLANNER_TRIGGER_STARTUP) {
		DEVICE_PRIVATE_DATA->started_up = true;
	} else if (trigger == PLANNER_TRIGGER_NIGHT_START) {
		// NIGHT_END runs when this night ends (9.2).
		DEVICE_PRIVATE_DATA->night_end_due = DEVICE_PRIVATE_DATA->exec_night.found ? DEVICE_PRIVATE_DATA->exec_night.end : 0;
	}
	if (count > 0) {
		indigo_send_message(device, NULL, "%s: %d hook%s", planner_trigger_name(trigger), count, count == 1 ? "" : "s");
	}
}

// The end of an occurrence; returns false when the process ended. A trigger that no enabled hook declares does nothing,
// except that STARTUP and SHUTDOWN still mark the start and the end (9.1, 9.2).
static bool complete_occurrence(indigo_device *device, time_t now) {
	unsigned bit = DEVICE_PRIVATE_DATA->occurrence;
	bool failed = DEVICE_PRIVATE_DATA->occurrence_failed;
	bool declared = DEVICE_PRIVATE_DATA->occurrence_declared > 0;
	cancel_occurrence(device);
	if (bit == PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SHUTDOWN)) {
		// finish_execute() resets the hook state, so the message is copied first.
		char message[INDIGO_VALUE_SIZE];
		planner_copy_value(message, sizeof(message), failed ? DEVICE_PRIVATE_DATA->hook_failure : DEVICE_PRIVATE_DATA->end_message);
		finish_execute(device, failed ? INDIGO_ALERT_STATE : DEVICE_PRIVATE_DATA->end_state, message);
		return false;
	}
	if (failed) {
		request_end(device, INDIGO_ALERT_STATE, DEVICE_PRIVATE_DATA->hook_failure);
		return true;
	}
	if (bit == PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_STARTUP)) {
		DEVICE_PRIVATE_DATA->startup_done = true;
		DEVICE_PRIVATE_DATA->idle_since = now;
		DEVICE_PRIVATE_DATA->idle_ran = false;
	} else if (declared) {
		switch (bit) {
			case PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_START):
				end_standby(device);
				DEVICE_PRIVATE_DATA->idle_since = now;
				DEVICE_PRIVATE_DATA->idle_ran = false;
				break;
			case PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_END):
				DEVICE_PRIVATE_DATA->standby = true;
				DEVICE_PRIVATE_DATA->idle_since = now;
				DEVICE_PRIVATE_DATA->idle_ran = false;
				break;
			case PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_IDLE):
				DEVICE_PRIVATE_DATA->standby = true;
				break;
			case PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_RESUME):
			case PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SAFE):
				end_standby(device);
				break;
			default:
				break;
		}
	}
	return true;
}

// The outcome of a hook record: a failure is reported, and under a rule that stops the occurrence its remaining hooks
// are not started (9.2). A hook adopted after a restart has no occurrence; its stopping failure ends the process ALERT
// as after a fresh hook: at once while a STOP is pending (finish_stop()) or for SHUTDOWN, otherwise after SHUTDOWN
// (after_execution(), execute_started()). A hook stopped by the unsafe hold is not a failure.
static void hook_outcome(indigo_device *device, planner_task *task, int index, planner_outcome outcome) {
	if (outcome != PLANNER_OUTCOME_FAILED && outcome != PLANNER_OUTCOME_EXTERNAL) {
		return;
	}
	char triggers[INDIGO_VALUE_SIZE], message[INDIGO_VALUE_SIZE];
	planner_trigger_text(DEVICE_PRIVATE_DATA->hook_triggers, triggers, sizeof(triggers));
	snprintf(message, sizeof(message), "The %s hook %s failed", triggers, task->uuid);
	if (!planner_trigger_stops(DEVICE_PRIVATE_DATA->hook_triggers) || (DEVICE_PRIVATE_DATA->occurrence == 0 && !DEVICE_PRIVATE_DATA->stop_requested && !DEVICE_PRIVATE_DATA->adopt_start)) {
		indigo_send_message(device, NULL, "%s: %s", message, task->execution[index].description);
		return;
	}
	DEVICE_PRIVATE_DATA->occurrence_failed = true;
	if (DEVICE_PRIVATE_DATA->occurrence != 0) {
		DEVICE_PRIVATE_DATA->occurrence_next = DEVICE_PRIVATE_DATA->occurrence_count;
	}
	planner_copy_value(DEVICE_PRIVATE_DATA->hook_failure, sizeof(DEVICE_PRIVATE_DATA->hook_failure), message);
}

// -------------------------------------------------------------------------------- Safety (10)

static observed_safety *safety_slot(indigo_device *device, const char *name) {
	for (int i = 0; i < SAFETY_SLOTS && *name; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->safeties[i].device, name)) {
			return DEVICE_PRIVATE_DATA->safeties + i;
		}
	}
	return NULL;
}

static bool missing_is_safe(indigo_device *device) {
	return AGENT_PLANNER_MISSING_SAFETY_ITEM->sw.value;
}

static planner_safety safety_now(indigo_device *device) {
	observed_safety *slot = safety_slot(device, DEVICE_PRIVATE_DATA->safety_agent);
	return planner_safety_state(*DEVICE_PRIVATE_DATA->safety_agent != 0, slot != NULL && slot->defined, slot != NULL ? slot->state : INDIGO_IDLE_STATE, slot != NULL ? slot->light : INDIGO_IDLE_STATE);
}

static void dispatch(indigo_device *device, planner_task *task, int index, time_t now);
static void running_checks(indigo_device *device);
static void abort_running(indigo_device *device);

// 10: the unsafe hold starts at once. It cancels the pending occurrences that UNSAFE cancels and an occurrence in progress
// that it does not spare, queues UNSAFE once per hold (not for a postponed start, 7.1 step 8), stops a running execution
// or hook through running_checks() and a foreign sequence that runs at this moment.
static void enter_hold(indigo_device *device) {
	DEVICE_PRIVATE_DATA->hold = true;
	cancel_triggers(device, PLANNER_TRIGGERS_UNSAFE_CANCELS);
	if (DEVICE_PRIVATE_DATA->occurrence & ~PLANNER_TRIGGERS_SPARED) {
		cancel_occurrence(device);
	}
	if (DEVICE_PRIVATE_DATA->started_up) {
		DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_UNSAFE);
		indigo_send_message(device, NULL, "Unsafe conditions, the unsafe hold starts");
	} else if (!DEVICE_PRIVATE_DATA->hold_reported) {
		DEVICE_PRIVATE_DATA->hold_reported = true;
		publish_property(device, AGENT_START_PROCESS_PROPERTY, INDIGO_BUSY_STATE, false, "Unsafe conditions, the start waits for safe conditions");
	}
	if (DEVICE_PRIVATE_DATA->exec == EXEC_RUNNING) {
		running_checks(device);
	} else if (DEVICE_PRIVATE_DATA->exec == EXEC_WAITING) {
		observed_scripting *slot = related_scripting(device);
		if (slot != NULL && slot->sequence_defined && slot->sequence_state == INDIGO_BUSY_STATE) {
			indigo_send_message(device, NULL, "A sequence started by hand was aborted by unsafe conditions");
			DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_UNSAFE;
			stop_sequence(device, "A sequence started by hand was aborted by unsafe conditions");
		}
	}
}

// The safety state from the observed AGENT_AUX_SAFETY, the time of the last unsafe report, STATUS.SAFETY and
// STATUS.LAST_UNSAFE, and the start of the unsafe hold during EXECUTE_PLAN (10). Every unsafe report, also a short one
// between two evaluations, refreshes the time of the last unsafe report, so the hold ends only after SAFE_DELAY without one.
static void safety_update(indigo_device *device) {
	observed_safety *slot = safety_slot(device, DEVICE_PRIVATE_DATA->safety_agent);
	planner_safety safety = safety_now(device);
	if (slot != NULL && slot->defined && slot->state != INDIGO_ALERT_STATE && (slot->light == INDIGO_OK_STATE || slot->light == INDIGO_ALERT_STATE)) {
		DEVICE_PRIVATE_DATA->safety_seen = true;
	}
	time_t now = planner_time();
	bool report = planner_safety_report(safety, missing_is_safe(device), DEVICE_PRIVATE_DATA->safety_seen);
	if (report || DEVICE_PRIVATE_DATA->safety_unsafe_before) {
		DEVICE_PRIVATE_DATA->last_unsafe = now;
	}
	bool changed = safety != DEVICE_PRIVATE_DATA->safety || report != DEVICE_PRIVATE_DATA->safety_unsafe_before;
	if (report != DEVICE_PRIVATE_DATA->safety_unsafe_before) {
		DEVICE_PRIVATE_DATA->last_unsafe_published = now;
	}
	DEVICE_PRIVATE_DATA->safety_unsafe_before = report;
	DEVICE_PRIVATE_DATA->safety = safety;
	if (changed) {
		publish_status(device);
	}
	exec_state exec = DEVICE_PRIVATE_DATA->exec;
	if (DEVICE_PRIVATE_DATA->process == PROCESS_EXECUTE && DEVICE_PRIVATE_DATA->owner_taken && !DEVICE_PRIVATE_DATA->hold && !DEVICE_PRIVATE_DATA->aborting && exec != EXEC_NONE && exec != EXEC_PREPARING && exec != EXEC_POSTPONED && planner_safety_unsafe(safety, missing_is_safe(device))) {
		enter_hold(device);
	}
}

// The Auxiliary Agent whose safety is used: the related one; while a process runs a lost one stays in use, so its safety
// counts as missing (7.10).
static void update_safety_agent(indigo_device *device) {
	if (*DEVICE_PRIVATE_DATA->role_agent[ROLE_AUXILIARY] || DEVICE_PRIVATE_DATA->process == PROCESS_NONE) {
		INDIGO_COPY_NAME(DEVICE_PRIVATE_DATA->safety_agent, DEVICE_PRIVATE_DATA->role_agent[ROLE_AUXILIARY]);
	}
	safety_update(device);
}

// -------------------------------------------------------------------------------- Running work (7.2 step 1, 8.2, 10)

// The hooks the unsafe hold does not stop (10).
static bool hold_spares(indigo_device *device, planner_task *task) {
	return task->kind == PLANNER_HOOK && (DEVICE_PRIVATE_DATA->hook_triggers & PLANNER_TRIGGERS_SPARED) != 0;
}

static planner_task *urgent_candidate(indigo_device *device, time_t now) {
	planner_sky_settings sky;
	sky_settings(device, &sky);
	return planner_urgent_select(&DEVICE_PRIVATE_DATA->store, &DEVICE_PRIVATE_DATA->site, &sky, now);
}

// A sequence of this planner runs: only an abort with cause UNSAFE (a running execution or a hook the hold does not spare)
// or URGENT (an ordinary execution, for the first eligible urgent task with abort_current) is possible, checked on events
// and every CHECK_INTERVAL. Urgent tasks never interrupt an urgent task, a hook, or the execution a STOP lets finish.
static void running_checks(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->exec != EXEC_RUNNING) {
		return;
	}
	int index;
	planner_task *task = current_task(device, &index);
	if (task != NULL && DEVICE_PRIVATE_DATA->hold && !hold_spares(device, task)) {
		DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_UNSAFE;
		indigo_send_message(device, NULL, "Execution %s of task %s is interrupted by unsafe conditions", task->execution[index].uuid, task->uuid);
		stop_sequence(device, "Interrupted by unsafe conditions");
		return;
	}
	if (task != NULL && task->kind == PLANNER_ORDINARY && !DEVICE_PRIVATE_DATA->stop_requested && !DEVICE_PRIVATE_DATA->ending && !DEVICE_PRIVATE_DATA->paused && !DEVICE_PRIVATE_DATA->hold) {
		planner_task *urgent = urgent_candidate(device, planner_time());
		if (urgent != NULL && urgent->interrupt == PLANNER_INTERRUPT_ABORT_CURRENT) {
			DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_URGENT;
			snprintf(DEVICE_PRIVATE_DATA->urgent, PLANNER_UUID_SIZE, "%s", urgent->uuid);
			indigo_send_message(device, NULL, "Execution %s of task %s is interrupted by urgent task %s", task->execution[index].uuid, task->uuid, urgent->uuid);
			stop_sequence(device, "Interrupted by an urgent task");
			return;
		}
	}
	schedule_tick(device, SETTING(SETTING_CHECK_INTERVAL));
}

// 6.9: the end of an urgent task, or of a hook occurrence that serves STARTUP, NIGHT_START or SHUTDOWN, makes the plan
// dirty; the other hook occurrences change no planning input.
static bool end_dirties(indigo_device *device, planner_task *task) {
	if (task->kind == PLANNER_HOOK) {
		return (DEVICE_PRIVATE_DATA->hook_triggers & PLANNER_TRIGGERS_DIRTY) != 0;
	}
	return task->kind == PLANNER_URGENT;
}

static void defaults_left_out(indigo_device *device, planner_task *task, int index, const char *reason) {
	indigo_send_message(device, NULL, "Execution %s of task %s runs without the task defaults, they are invalid: %s", task->execution[index].uuid, task->uuid, reason);
}

// 7.4: a dispatch answered with a result that started no sequence.
static void dispatch_refused(indigo_device *device, planner_task *task, int index, const char *result) {
	time_t now = planner_time();
	char reason[INDIGO_VALUE_SIZE];
	snprintf(reason, sizeof(reason), "dispatch refused: %s", result);
	if (!strcmp(result, PLANNER_RESULT_NO_LIBRARY)) {
		if (!DEVICE_PRIVATE_DATA->cancelling) {
			planner_exec_return(task, index, reason, now);
			DEVICE_PRIVATE_DATA->plan_dirty = true;
			record_changed(device);
		}
		DEVICE_PRIVATE_DATA->record[0] = 0;
		char message[INDIGO_VALUE_SIZE];
		snprintf(message, sizeof(message), "The Scripting Agent %s has no embedded Sequencer library; update INDIGO on its host", DEVICE_PRIVATE_DATA->scripting_agent);
		finish_execute(device, INDIGO_ALERT_STATE, message);
		return;
	}
	if (DEVICE_PRIVATE_DATA->cancelling) {
		// An ABORT_TASK already recorded the execution, and there is no sequence of the planner to stop.
		indigo_send_message(device, NULL, "Execution %s of task %s was not started: %s", task->execution[index].uuid, task->uuid, result);
		after_execution(device);
		return;
	}
	if (!strcmp(result, PLANNER_RESULT_ANOTHER_SEQUENCE)) {
		planner_exec_return(task, index, reason, now);
		DEVICE_PRIVATE_DATA->plan_dirty = true;
		record_changed(device);
		indigo_send_message(device, NULL, "Execution %s of task %s was not started: %s", task->execution[index].uuid, task->uuid, result);
		// A hook is not at fault: it runs again for its occurrence once the foreign sequence has ended.
		if (task->kind == PLANNER_HOOK && DEVICE_PRIVATE_DATA->occurrence && DEVICE_PRIVATE_DATA->occurrence_next > 0) {
			DEVICE_PRIVATE_DATA->occurrence_next--;
		}
		after_execution(device);
		return;
	}
	// Any other result: the task is at fault and the retry rules apply.
	if (planner_exec_fail(task, index, result, now) || end_dirties(device, task)) {
		DEVICE_PRIVATE_DATA->plan_dirty = true;
	}
	record_changed(device);
	indigo_send_message(device, NULL, "Execution %s of task %s failed: %s", task->execution[index].uuid, task->uuid, result);
	if (task->kind == PLANNER_HOOK) {
		hook_outcome(device, task, index, PLANNER_OUTCOME_FAILED);
	}
	after_execution(device);
}

static void dispatch_answer(indigo_device *device, const planner_dispatch *dispatch) {
	int index;
	planner_task *task = current_task(device, &index);
	char reason[INDIGO_VALUE_SIZE], warning[INDIGO_VALUE_SIZE];
	if (planner_defaults_verdict(dispatch->warning, reason, warning)) {
		// 11.3 of DESIGN.md: the wrapper left the invalid defaults out; the verdict stays with the text that was sent.
		if (task != NULL) {
			defaults_left_out(device, task, index, reason);
		}
		planner_task *defaults = planner_defaults_refute(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->defaults_sent, DEVICE_PRIVATE_DATA->defaults_body, reason);
		if (defaults != NULL) {
			defaults_event(device, defaults);
			save_config(device, false);
			publish(device, false);
		}
	}
	if (task == NULL) {
		after_execution(device);
		return;
	}
	if (*dispatch->result) {
		dispatch_refused(device, task, index, dispatch->result);
		return;
	}
	if (*warning) {
		indigo_send_message(device, NULL, "Task %s: %s", task->uuid, warning);
	}
	if (DEVICE_PRIVATE_DATA->aborting) {
		// The ABORT waited for this answer (execute_abort()): the run started and is aborted now.
		abort_running(device);
		return;
	}
	if (DEVICE_PRIVATE_DATA->cancelling) {
		// So did an ABORT_TASK (execute_cancel()).
		DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_CANCEL;
		stop_sequence(device, "Cancelled by the user");
		return;
	}
	DEVICE_PRIVATE_DATA->exec = EXEC_RUNNING;
	if (DEVICE_PRIVATE_DATA->paused) {
		forward_pause(device, true);
	}
	set_phase(device, running_phase(device), "");
	running_checks(device);
}

// 7.4: the first SEQUENCE_STATE that is no longer BUSY after the confirmation is the outcome, applied once.
static void sequence_outcome(indigo_device *device, observed_scripting *slot) {
	int index;
	planner_task *task = current_task(device, &index);
	if (task == NULL) {
		after_execution(device);
		return;
	}
	time_t now = planner_time();
	planner_execution *execution = task->execution + index;
	planner_outcome outcome = planner_exec_outcome(task, index, slot->sequence_state == INDIGO_OK_STATE, slot->failure, DEVICE_PRIVATE_DATA->cause, DEVICE_PRIVATE_DATA->abort_observed, DEVICE_PRIVATE_DATA->urgent, now);
	if (outcome == PLANNER_OUTCOME_KEPT) {
		after_execution(device);
		return;
	}
	// 6.9: a retried failure or an interruption makes O grow, and the end of an urgent task or of a STARTUP, NIGHT_START or
	// SHUTDOWN hook makes the plan dirty. An ordinary run that ends 10 s or more away from its planned end, but within
	// SLIP_TOLERANCE, is progress: the plan is kept and the runs after it move; farther away the plan is dirty.
	long long off = llabs((long long)(now - DEVICE_PRIVATE_DATA->planned_end));
	if (end_dirties(device, task) || outcome == PLANNER_OUTCOME_INTERRUPTED || execution->disposition == PLANNER_RETRIED || (task->kind == PLANNER_ORDINARY && DEVICE_PRIVATE_DATA->planned_end == 0)) {
		DEVICE_PRIVATE_DATA->plan_dirty = true;
	} else if (task->kind == PLANNER_ORDINARY && off >= PLANNER_RUN_END_TOLERANCE) {
		if (off <= llround(SETTING(SETTING_SLIP_TOLERANCE) * 60)) {
			DEVICE_PRIVATE_DATA->plan_progress = true;
			DEVICE_PRIVATE_DATA->progress_end = DEVICE_PRIVATE_DATA->planned_end;
		} else {
			DEVICE_PRIVATE_DATA->plan_dirty = true;
		}
	}
	record_changed(device);
	if (outcome == PLANNER_OUTCOME_SUCCEEDED) {
		indigo_send_message(device, NULL, "Execution %s of task %s succeeded", execution->uuid, task->uuid);
	} else if (outcome == PLANNER_OUTCOME_INTERRUPTED) {
		indigo_send_message(device, NULL, "Execution %s of task %s was interrupted", execution->uuid, task->uuid);
	} else {
		indigo_send_message(device, NULL, "Execution %s of task %s failed: %s", execution->uuid, task->uuid, execution->description);
	}
	if (outcome == PLANNER_OUTCOME_EXTERNAL && !DEVICE_PRIVATE_DATA->paused) {
		// Q4: after an external abort the executor pauses until the user resumes.
		char message[INDIGO_VALUE_SIZE];
		snprintf(message, sizeof(message), "Execution %s was aborted by another client, the planner is paused", execution->uuid);
		set_paused(device, true, message);
	}
	if (task->kind == PLANNER_HOOK) {
		hook_outcome(device, task, index, outcome);
	}
	after_execution(device);
}

// 7.3: RUNNING is saved before the wrapper is sent, and published in the order of 5.1. An ordinary or urgent start ends
// the standby and the idle period (9.2); a hook record names the triggers it runs for (9.1).
static void dispatch(indigo_device *device, planner_task *task, int index, time_t now) {
	planner_execution *execution = task->execution + index;
	time_t planned_start = execution->start;
	DEVICE_PRIVATE_DATA->planned_end = execution->end;
	DEVICE_PRIVATE_DATA->held_replanned = false;
	planner_exec_run(task, index, now);
	// The record and the script get the same position; the record is saved with it before the script is sent.
	planner_position position;
	script_position(device, task, now, &position);
	planner_execution_set_position(execution, &position);
	if (task->kind == PLANNER_HOOK) {
		planner_trigger_text(DEVICE_PRIVATE_DATA->hook_triggers, execution->description, sizeof(execution->description));
	} else {
		end_standby(device);
		DEVICE_PRIVATE_DATA->idle_since = now;
		DEVICE_PRIVATE_DATA->idle_ran = false;
	}
	snprintf(DEVICE_PRIVATE_DATA->record, sizeof(DEVICE_PRIVATE_DATA->record), "%s", execution->uuid);
	DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_NONE;
	DEVICE_PRIVATE_DATA->abort_observed = false;
	DEVICE_PRIVATE_DATA->run_busy = false;
	DEVICE_PRIVATE_DATA->exec = EXEC_STARTING;
	DEVICE_PRIVATE_DATA->deadline = indigo_monotonic_time() + SETTING(SETTING_START_TIMEOUT);
	// 7.3 step 4, 6.9: a start that slips beyond SLIP_TOLERANCE makes the plan dirty.
	if (task->kind == PLANNER_ORDINARY && now - planned_start > (time_t)llround(SETTING(SETTING_SLIP_TOLERANCE) * 60)) {
		DEVICE_PRIVATE_DATA->plan_dirty = true;
	}
	DEVICE_PRIVATE_DATA->phase = "STARTING";
	DEVICE_PRIVATE_DATA->exec_reason[0] = 0;
	record_changed(device);
	planner_task *defaults = task->kind != PLANNER_HOOK && task->defaults ? planner_defaults_select(&DEVICE_PRIVATE_DATA->store) : NULL;
	if (defaults != NULL && planner_defaults_invalid(defaults)) {
		defaults_left_out(device, task, index, defaults->estimate_message);
		defaults = NULL;
	}
	snprintf(DEVICE_PRIVATE_DATA->defaults_sent, sizeof(DEVICE_PRIVATE_DATA->defaults_sent), "%s", defaults != NULL ? defaults->uuid : "");
	DEVICE_PRIVATE_DATA->defaults_body = defaults != NULL ? defaults->body_hash : 0;
	char *script = planner_script_run(task, index, device->name, execution->uuid, defaults != NULL ? defaults->body : NULL, &position);
	send_script(device, script);
	indigo_safe_free(script);
	schedule_tick(device, SETTING(SETTING_START_TIMEOUT));
}

// 7.3: no confirmation within START_TIMEOUT; a late start is aborted and the process ends ALERT.
static void start_timed_out(indigo_device *device) {
	int index;
	planner_task *task = current_task(device, &index);
	if (task != NULL && task->execution[index].state == PLANNER_RUNNING) {
		if (planner_exec_fail(task, index, "Sequence start not confirmed", planner_time())) {
			DEVICE_PRIVATE_DATA->plan_dirty = true;
		}
		record_changed(device);
	}
	DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_NONE;
	// An ABORT that waited for the answer ends with its own message once the late start is stopped (execute_abort()).
	stop_sequence(device, DEVICE_PRIVATE_DATA->aborting ? "Plan execution aborted" : "Sequence start not confirmed");
}

// 7.5: the record returns to UNPLANNED with the same UUID and the plan becomes dirty.
static void missed_window(indigo_device *device, planner_task *task, int index, time_t now) {
	planner_exec_missed(task, index, now);
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	record_changed(device);
	indigo_send_message(device, NULL, "Execution %s of task %s missed its window", task->execution[index].uuid, task->uuid);
}

static bool ordinary_tasks(indigo_device *device) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	for (int i = 0; i < store->count; i++) {
		if (store->task[i]->kind != PLANNER_HOOK) {
			return true;
		}
	}
	return false;
}

// -------------------------------------------------------------------------------- Decision point (7.2)

// The current or next planner night for the night hooks (6.2, 9.2), computed again when it has passed, after 10 min
// without a night, and when the night settings changed.
static const planner_night *exec_night(indigo_device *device, time_t now) {
	planner_sky_settings sky;
	sky_settings(device, &sky);
	planner_night *night = &DEVICE_PRIVATE_DATA->exec_night;
	time_t at = DEVICE_PRIVATE_DATA->exec_night_at;
	if (at == 0 || now < at || memcmp(&sky, &DEVICE_PRIVATE_DATA->exec_night_sky, sizeof(sky)) || (night->found ? now >= night->end : now >= at + 600)) {
		memset(night, 0, sizeof(planner_night));
		if (DEVICE_PRIVATE_DATA->site_valid) {
			planner_sky_find_night(&DEVICE_PRIVATE_DATA->site, &sky, now, night);
		}
		DEVICE_PRIVATE_DATA->exec_night_sky = sky;
		DEVICE_PRIVATE_DATA->exec_night_at = now;
	}
	return night;
}

// A night with work: the plan has an execution in it (9.2).
static bool work_in_night(indigo_device *device, const planner_night *night) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	for (int i = 0; night->found && i < store->count; i++) {
		planner_task *task = store->task[i];
		for (int j = 0; j < task->execution_count; j++) {
			planner_execution *execution = task->execution + j;
			if (execution->state == PLANNER_PLANNED && execution->start < night->end && execution->end > night->start) {
				return true;
			}
		}
	}
	return false;
}

static bool in_night(const planner_night *night, time_t now) {
	return night->found && now >= night->start && now < night->end;
}

// 9.2: NIGHT_START when a night with work starts, once per night, also right after STARTUP at a start during the night;
// NIGHT_END when that night ends. Nothing is evaluated before the start (a postponed start), and NIGHT_START not in the
// unsafe hold or while the process ends.
static void evaluate_triggers(indigo_device *device, time_t now) {
	if (!DEVICE_PRIVATE_DATA->startup_done && !(DEVICE_PRIVATE_DATA->pending & PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_STARTUP))) {
		return;
	}
	const planner_night *night = exec_night(device, now);
	// The handled night computed again, with moved ends, is the same night (6.2): it keeps its NIGHT_START, and NIGHT_END
	// follows its end. It is over when the current night is another one, also after an offset moved its end before now, and
	// without a night (no site) at its last end.
	bool handled = planner_sky_same_night(night, DEVICE_PRIVATE_DATA->night_start_done, DEVICE_PRIVATE_DATA->night_done_end);
	if (handled) {
		DEVICE_PRIVATE_DATA->night_start_done = night->start;
		DEVICE_PRIVATE_DATA->night_done_end = night->end;
		if (DEVICE_PRIVATE_DATA->night_end_due) {
			DEVICE_PRIVATE_DATA->night_end_due = night->end;
		}
	} else if (DEVICE_PRIVATE_DATA->night_end_due && (night->found || now >= DEVICE_PRIVATE_DATA->night_end_due)) {
		DEVICE_PRIVATE_DATA->night_end_due = 0;
		DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_END);
	}
	if (planner_sky_same_night(night, DEVICE_PRIVATE_DATA->night_skip_start, DEVICE_PRIVATE_DATA->night_skip_end)) {
		DEVICE_PRIVATE_DATA->night_skip_start = night->start;
		DEVICE_PRIVATE_DATA->night_skip_end = night->end;
	}
	if (DEVICE_PRIVATE_DATA->hold || DEVICE_PRIVATE_DATA->ending || !in_night(night, now) || handled) {
		return;
	}
	if (work_in_night(device, night)) {
		DEVICE_PRIVATE_DATA->night_start_done = night->start;
		DEVICE_PRIVATE_DATA->night_done_end = night->end;
		DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_START);
	} else if ((!DEVICE_PRIVATE_DATA->plan_dirty || !AGENT_PLANNER_AUTO_RESCHEDULE_ITEM->sw.value) && !planner_sky_same_night(night, DEVICE_PRIVATE_DATA->night_skip_start, DEVICE_PRIVATE_DATA->night_skip_end) && planner_hook_declared(&DEVICE_PRIVATE_DATA->store, PLANNER_TRIGGER_NIGHT_START)) {
		DEVICE_PRIVATE_DATA->night_skip_start = night->start;
		DEVICE_PRIVATE_DATA->night_skip_end = night->end;
		indigo_send_message(device, NULL, "No task can run tonight, the night start hook is skipped");
	}
}

// 9.2 IDLE: once per idle period, IDLE_DELAY after the last start, the last night hook or the start of the process; not
// while the next planned start (0 without one) or a forecast urgent start is within IDLE_DELAY, and not in standby. The
// urgent starts are forecast here, because a plan may be dirty and reserves nothing without an ordinary task to place.
static bool idle_due(indigo_device *device, time_t now, time_t next_start) {
	double delay = SETTING(SETTING_IDLE_DELAY) * 60.0;
	if (DEVICE_PRIVATE_DATA->standby || DEVICE_PRIVATE_DATA->idle_ran || !DEVICE_PRIVATE_DATA->startup_done || (double)(now - DEVICE_PRIVATE_DATA->idle_since) < delay) {
		return false;
	}
	if (next_start != 0 && (double)(next_start - now) <= delay) {
		return false;
	}
	bool declared = planner_hook_declared(&DEVICE_PRIVATE_DATA->store, PLANNER_TRIGGER_IDLE);
	if (declared) {
		planner_sky_settings sky;
		sky_settings(device, &sky);
		time_t urgent_start = 0;
		if (planner_urgent_next(&DEVICE_PRIVATE_DATA->store, &DEVICE_PRIVATE_DATA->site, &sky, now, now + (time_t)llround(delay) + 1, &urgent_start) != NULL) {
			return false;
		}
	}
	DEVICE_PRIVATE_DATA->idle_ran = true;
	return declared;
}

// The delay of the next tick while waiting: at most CHECK_INTERVAL, and no later than the next night boundary, the end of
// the night of NIGHT_END and the end of the idle delay.
static double wait_delay(indigo_device *device, time_t now, double delay) {
	const planner_night *night = &DEVICE_PRIVATE_DATA->exec_night;
	time_t times[4] = { night->found ? night->start : 0, night->found ? night->end : 0, DEVICE_PRIVATE_DATA->night_end_due, 0 };
	if (!DEVICE_PRIVATE_DATA->idle_ran && !DEVICE_PRIVATE_DATA->standby && planner_hook_declared(&DEVICE_PRIVATE_DATA->store, PLANNER_TRIGGER_IDLE)) {
		times[3] = DEVICE_PRIVATE_DATA->idle_since + (time_t)llround(SETTING(SETTING_IDLE_DELAY) * 60.0);
	}
	double check = SETTING(SETTING_CHECK_INTERVAL);
	if (delay > check) {
		delay = check;
	}
	for (int i = 0; i < 4; i++) {
		if (times[i] > now && (double)(times[i] - now) < delay) {
			delay = (double)(times[i] - now);
		}
	}
	return delay;
}

static const char *waiting_phase(indigo_device *device) {
	return DEVICE_PRIVATE_DATA->standby ? "STANDBY" : "WAITING";
}

// 10: the hold ends at the first decision after the conditions have been safe for SAFE_DELAY. STARTUP runs when it has not
// run yet, SAFE in a night with work, otherwise the executor continues in standby.
static void leave_hold(indigo_device *device, time_t now) {
	DEVICE_PRIVATE_DATA->hold = false;
	DEVICE_PRIVATE_DATA->hold_reported = false;
	indigo_send_message(device, NULL, "The conditions are safe, the unsafe hold ends");
	if (!DEVICE_PRIVATE_DATA->startup_done) {
		DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_STARTUP);
		return;
	}
	const planner_night *night = exec_night(device, now);
	if (in_night(night, now) && work_in_night(device, night) && planner_hook_declared(&DEVICE_PRIVATE_DATA->store, PLANNER_TRIGGER_SAFE)) {
		DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SAFE);
	} else {
		DEVICE_PRIVATE_DATA->standby = true;
		// The plan may have been made before the standby, so a dispatch held in it plans again.
		DEVICE_PRIVATE_DATA->held_replanned = false;
	}
}

// The start of the forecast urgent run the current plan leaves time for, 0 without one ahead. A dirty plan, which waits
// for RESCHEDULE_PLAN with AUTO_RESCHEDULE off, says nothing about it.
static time_t reserved_start(indigo_device *device, time_t now) {
	return !DEVICE_PRIVATE_DATA->plan_dirty && DEVICE_PRIVATE_DATA->reserved_start > now ? DEVICE_PRIVATE_DATA->reserved_start : 0;
}

// 6.8: names the ordinary task that could run now but waits because of a forecast urgent start. Returns false without one.
static bool reserved_reason(indigo_device *device, time_t now, time_t start, char *reason, size_t size) {
	planner_task *urgent = start != 0 ? planner_store_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->reserved_urgent) : NULL;
	if (urgent == NULL) {
		return false;
	}
	planner_sky_settings sky;
	sky_settings(device, &sky);
	planner_task *held = planner_exec_held(&DEVICE_PRIVATE_DATA->store, &DEVICE_PRIVATE_DATA->site, &sky, now + resume_lead(device), start);
	if (held == NULL) {
		return false;
	}
	char text[INDIGO_VALUE_SIZE];
	planner_urgent_text(urgent, start, text, sizeof(text));
	snprintf(reason, size, "%s %s", held->uuid, text);
	return true;
}

typedef enum {
	STEP_ON = 0,		// nothing acted, the next steps follow
	STEP_DONE,			// the step acted or waits; the decision ends
	STEP_AGAIN			// the state changed; the decision starts over
} step_result;

// Before every dispatch: the run starts only when the mount has no track rate offset. The wait is part of the decision
// loop, so ABORT, STOP, a pause, the unsafe hold and a foreign sequence act during it. An offset that is not cleared
// within STOP_TIMEOUT would make every further target drift: the run is not started, its record stays as it is, and the
// process ends ALERT after the SHUTDOWN hooks.
static step_result offset_step(indigo_device *device, bool closing) {
	switch (offset_before_run(device, closing)) {
		case OFFSET_CLEAR:
			return STEP_ON;
		case OFFSET_PENDING: {
			double check = SETTING(SETTING_CHECK_INTERVAL);
			set_phase(device, waiting_phase(device), "waiting for the mount to clear its track rate offset");
			double limit = closing ? CLEAR_HOOK_WAIT : SETTING(SETTING_STOP_TIMEOUT);
			schedule_tick(device, fmin(check, fmax(DEVICE_PRIVATE_DATA->offset_since + limit - indigo_monotonic_time(), 0)));
			return STEP_DONE;
		}
		default:
			request_end(device, INDIGO_ALERT_STATE, "The track rate offset of the mount was not cleared");
			return STEP_AGAIN;
	}
}

// 11.3 of DESIGN.md: a run that gets the task defaults starts only when their present text was validated, at most 10 s after
// the validation was sent. Hooks and tasks with @defaults no never wait.
static step_result defaults_step(indigo_device *device, planner_task *task) {
	planner_task *defaults = task->defaults ? planner_defaults_select(&DEVICE_PRIVATE_DATA->store) : NULL;
	if (defaults == NULL || !planner_estimate_needed(defaults)) {
		return STEP_ON;
	}
	estimator_kick(device);
	if (!*DEVICE_PRIVATE_DATA->estimate_token) {
		return STEP_ON;
	}
	set_phase(device, waiting_phase(device), "validating the task defaults");
	schedule_tick(device, SETTING(SETTING_CHECK_INTERVAL));
	return STEP_DONE;
}

// 7.2 step 4: the occurrence in progress continues, otherwise the next pending one by precedence starts. In the unsafe
// hold and while paused only UNSAFE and NIGHT_END start; while the process ends only UNSAFE, NIGHT_END and SHUTDOWN. A
// STOP never reaches this step: it ends the process when the running record ends (finish_stop()).
static step_result hook_step(indigo_device *device, time_t now) {
	unsigned allowed = PLANNER_TRIGGERS_ALL;
	if (DEVICE_PRIVATE_DATA->ending) {
		allowed = PLANNER_TRIGGERS_IN_HOLD | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SHUTDOWN);
	} else if (DEVICE_PRIVATE_DATA->hold || DEVICE_PRIVATE_DATA->paused) {
		allowed = PLANNER_TRIGGERS_IN_HOLD;
	}
	if (DEVICE_PRIVATE_DATA->occurrence == 0) {
		int trigger = planner_trigger_next(DEVICE_PRIVATE_DATA->pending, allowed);
		if (trigger < 0) {
			return STEP_ON;
		}
		begin_occurrence(device, (planner_trigger)trigger, now);
	} else if (!(DEVICE_PRIVATE_DATA->occurrence & allowed)) {
		// A pause holds the rest of an occurrence.
		return STEP_ON;
	}
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	while (DEVICE_PRIVATE_DATA->occurrence_next < DEVICE_PRIVATE_DATA->occurrence_count) {
		int n = DEVICE_PRIVATE_DATA->occurrence_next;
		planner_task *hook = planner_store_find(store, DEVICE_PRIVATE_DATA->occurrence_hooks[n]);
		// A hook deleted or disabled meanwhile is skipped.
		if (hook == NULL || hook->kind != PLANNER_HOOK || !hook->enabled) {
			DEVICE_PRIVATE_DATA->occurrence_next++;
			continue;
		}
		step_result step = offset_step(device, (DEVICE_PRIVATE_DATA->occurrence_masks[n] & PLANNER_TRIGGERS_NOT_PAUSED) != 0);
		if (step != STEP_ON) {
			return step;
		}
		DEVICE_PRIVATE_DATA->occurrence_next++;
		DEVICE_PRIVATE_DATA->hook_triggers = DEVICE_PRIVATE_DATA->occurrence_masks[n];
		int index = planner_hook_add_record(hook);
		dispatch(device, hook, index, now);
		return STEP_DONE;
	}
	return complete_occurrence(device, now) ? STEP_AGAIN : STEP_DONE;
}

// 7.2: the decision point while nothing of this planner runs. The first step that applies acts; a step that changes the
// state starts the decision over, a bounded number of times.
static void decide(indigo_device *device) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	double check = SETTING(SETTING_CHECK_INTERVAL);
	bool automatic = AGENT_PLANNER_AUTO_RESCHEDULE_ITEM->sw.value;
	time_t now = planner_time();
	// 4.7: window expiry is checked at each executor decision.
	bool expired = false;
	for (int i = 0; i < store->count; i++) {
		expired = planner_task_apply_expiry(store->task[i], now) || expired;
	}
	if (expired) {
		DEVICE_PRIVATE_DATA->plan_dirty = true;
		record_changed(device);
	}
	for (int pass = 0; pass < 32; pass++) {
		if (DEVICE_PRIVATE_DATA->exec != EXEC_WAITING) {
			return;
		}
		now = planner_time();
		evaluate_triggers(device, now);
		// Step 2: a foreign sequence runs. It blocks SHUTDOWN at an end; an eligible urgent task with abort_current aborts
		// it (8.2), and so does the start of the unsafe hold (10).
		observed_scripting *slot = related_scripting(device);
		if (slot != NULL && slot->sequence_defined && slot->sequence_state == INDIGO_BUSY_STATE) {
			if (DEVICE_PRIVATE_DATA->ending) {
				if (planner_hook_declared(store, PLANNER_TRIGGER_SHUTDOWN)) {
					indigo_send_message(device, NULL, "The SHUTDOWN hooks are not run: another sequence is running");
				}
				char message[INDIGO_VALUE_SIZE];
				planner_copy_value(message, sizeof(message), DEVICE_PRIVATE_DATA->end_message);
				finish_execute(device, DEVICE_PRIVATE_DATA->end_state, message);
				return;
			}
			if (!DEVICE_PRIVATE_DATA->paused && !DEVICE_PRIVATE_DATA->hold) {
				planner_task *urgent = urgent_candidate(device, now);
				if (urgent != NULL && urgent->interrupt == PLANNER_INTERRUPT_ABORT_CURRENT) {
					DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_URGENT;
					snprintf(DEVICE_PRIVATE_DATA->urgent, PLANNER_UUID_SIZE, "%s", urgent->uuid);
					indigo_send_message(device, NULL, "A sequence started by hand was aborted for urgent task %s", urgent->uuid);
					stop_sequence(device, "Interrupted by an urgent task");
					return;
				}
			}
			set_phase(device, waiting_phase(device), "another sequence is running");
			schedule_tick(device, check);
			return;
		}
		// 7.1 steps 7 and 8: at the start, a dirty or empty plan is planned before STARTUP, so NIGHT_START knows the work.
		if ((DEVICE_PRIVATE_DATA->pending & PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_STARTUP)) && DEVICE_PRIVATE_DATA->occurrence == 0 && automatic && !DEVICE_PRIVATE_DATA->ending && (DEVICE_PRIVATE_DATA->plan_dirty || now >= DEVICE_PRIVATE_DATA->horizon_end)) {
			if (await_estimates(device)) {
				schedule_tick(device, check);
				return;
			}
			set_phase(device, "PLANNING", "");
			char message[INDIGO_VALUE_SIZE];
			if (!run_planning(device, message, sizeof(message))) {
				return;
			}
			indigo_send_message(device, NULL, "%s", message);
			continue;
		}
		// Step 4: hooks due.
		step_result step = hook_step(device, now);
		if (step == STEP_DONE) {
			return;
		}
		if (step == STEP_AGAIN) {
			continue;
		}
		// Step 5: the end follows once no occurrence of the end remains; a STOP has ended the process before (finish_stop()).
		if (DEVICE_PRIVATE_DATA->ending) {
			char message[INDIGO_VALUE_SIZE];
			planner_copy_value(message, sizeof(message), DEVICE_PRIVATE_DATA->end_message);
			finish_execute(device, DEVICE_PRIVATE_DATA->end_state, message);
			return;
		}
		// Step 6: paused, or in the unsafe hold.
		if (DEVICE_PRIVATE_DATA->paused) {
			set_phase(device, "PAUSED", "paused");
			schedule_tick(device, check);
			return;
		}
		if (DEVICE_PRIVATE_DATA->hold) {
			// 10: the automatic stop works in the hold as usual, also during a postponed start, and runs SHUTDOWN.
			if (planner_exec_finished(store)) {
				request_end(device, INDIGO_OK_STATE, "All tasks finished");
				continue;
			}
			double remaining = planner_hold_remaining(DEVICE_PRIVATE_DATA->safety, missing_is_safe(device), DEVICE_PRIVATE_DATA->last_unsafe, SETTING(SETTING_SAFE_DELAY), now);
			if (remaining != 0) {
				char reason[INDIGO_VALUE_SIZE];
				if (remaining > 0) {
					snprintf(reason, sizeof(reason), "unsafe hold ends in %d min", (int)ceil(remaining / 60.0));
				} else {
					snprintf(reason, sizeof(reason), "%s", DEVICE_PRIVATE_DATA->safety == PLANNER_SAFETY_UNSAFE ? "unsafe conditions" : "no safety information, treated as unsafe");
				}
				set_phase(device, "UNSAFE_HOLD", reason);
				schedule_tick(device, remaining > 0 && remaining < check ? remaining : check);
				return;
			}
			// The hold changed the timeline, whether or not it interrupted work, so its end makes the plan dirty (7.12). A night
			// with work is known from a plan that is not dirty, so the plan is planned first (10).
			DEVICE_PRIVATE_DATA->plan_dirty = true;
			if (automatic && DEVICE_PRIVATE_DATA->startup_done) {
				if (await_estimates(device)) {
					schedule_tick(device, check);
					return;
				}
				set_phase(device, "PLANNING", "");
				char message[INDIGO_VALUE_SIZE];
				if (!run_planning(device, message, sizeof(message))) {
					return;
				}
				indigo_send_message(device, NULL, "%s", message);
			}
			leave_hold(device, now);
			continue;
		}
		// Step 7: an eligible urgent task, after RESUME in standby.
		planner_task *urgent = urgent_candidate(device, now);
		if (urgent != NULL) {
			if (resume_first(device)) {
				DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_RESUME);
				continue;
			}
			step = defaults_step(device, urgent);
			if (step == STEP_ON) {
				step = offset_step(device, false);
			}
			if (step == STEP_ON) {
				dispatch(device, urgent, planner_urgent_record(urgent), now);
			}
			if (step != STEP_AGAIN) {
				return;
			}
			continue;
		}
		// Step 8: an estimate of a candidate is pending.
		if (await_estimates(device)) {
			schedule_tick(device, check);
			return;
		}
		// Step 9: automatic planning when the plan is dirty; the end of the horizon of the last plan begins a new night (6.9).
		if (automatic && now >= DEVICE_PRIVATE_DATA->horizon_end) {
			DEVICE_PRIVATE_DATA->plan_dirty = true;
		}
		// The forecast urgent run did not start or is over early (a pause, a changed constraint): its time is free again.
		if (automatic && now >= DEVICE_PRIVATE_DATA->reserved_start && now < DEVICE_PRIVATE_DATA->reserved_end && DEVICE_PRIVATE_DATA->planned_at < DEVICE_PRIVATE_DATA->reserved_start) {
			DEVICE_PRIVATE_DATA->plan_dirty = true;
		}
		if (automatic && (DEVICE_PRIVATE_DATA->plan_dirty || DEVICE_PRIVATE_DATA->plan_progress)) {
			set_phase(device, "PLANNING", "");
			char message[INDIGO_VALUE_SIZE];
			if (!run_planning(device, message, sizeof(message))) {
				// An ABORT stopped the run; its handler, queued with urgent priority, ends the process.
				return;
			}
			indigo_send_message(device, NULL, "%s", message);
			// The new plan may start a night with work (NIGHT_START) before its first execution.
			continue;
		}
		// Step 10: the earliest PLANNED record.
		planner_sky_settings sky;
		sky_settings(device, &sky);
		bool missed = false;
		planner_task *task;
		int index;
		while ((index = planner_exec_earliest(store, &task)) >= 0) {
			planner_execution *execution = task->execution + index;
			if (execution->latest < now || (execution->start <= now && !planner_exec_runnable(task, &DEVICE_PRIVATE_DATA->site, &sky, now))) {
				missed_window(device, task, index, now);
				missed = true;
				continue;
			}
			break;
		}
		if (index >= 0) {
			planner_execution *execution = task->execution + index;
			bool resume = resume_first(device);
			time_t lead = resume_lead(device);
			// The dispatch is checked again against the urgent tasks: a late start, a longer duration or a new urgent task may
			// have taken away the time the plan left. The plan is made again once, which may find a shorter execution; otherwise
			// another due one that is over by then runs, or the executor waits for the urgent start.
			if (execution->start - lead > now) {
				DEVICE_PRIVATE_DATA->held_replanned = false;
			} else {
				time_t begin = planner_exec_begin(execution, now, lead), urgent_start = 0;
				urgent = planner_urgent_next(store, &DEVICE_PRIVATE_DATA->site, &sky, now, begin + (time_t)llround(planner_task_duration(task, NULL)), &urgent_start);
				if (urgent != NULL && automatic && !DEVICE_PRIVATE_DATA->held_replanned) {
					DEVICE_PRIVATE_DATA->held_replanned = true;
					DEVICE_PRIVATE_DATA->plan_dirty = true;
					continue;
				}
				planner_task *held = task;
				if (urgent != NULL && (index = planner_exec_fitting(store, &DEVICE_PRIVATE_DATA->site, &sky, now, lead, urgent_start, &task)) < 0) {
					// The RESUME hooks may take less than their @duration. A plan made in standby keeps an execution that fits only
					// without them before the urgent run when work would be lost otherwise (7.1), and without AUTO_RESCHEDULE the
					// planned start is the only one, so it is not given up: the hooks run now, which the urgent run needs as well, and
					// the check follows without them.
					time_t duration = (time_t)llround(planner_task_duration(held, NULL)), start = execution->start > now ? execution->start : now;
					if (resume && start + duration <= urgent_start) {
						DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_RESUME);
						continue;
					}
					if (idle_due(device, now, urgent_start)) {
						DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_IDLE);
						continue;
					}
					char text[INDIGO_VALUE_SIZE], reason[INDIGO_VALUE_SIZE];
					planner_urgent_text(urgent, urgent_start, text, sizeof(text));
					snprintf(reason, sizeof(reason), "%s %s", held->uuid, text);
					set_phase(device, waiting_phase(device), reason);
					schedule_tick(device, wait_delay(device, now, (double)(urgent_start - now)));
					return;
				}
				execution = task->execution + index;
			}
			// 7.9: a late dispatch is allowed while now <= latest, also when its run overlaps the next PLANNED record. That
			// record is not failed but delayed: it is dispatched after this run while its own latest start has not passed,
			// and the end of this run beyond its planned end makes the plan dirty beyond SLIP_TOLERANCE, or within it is progress
			// that shifts the delayed record (7.12), so with AUTO_RESCHEDULE the next decision plans it again before it runs.
			if (execution->start - lead <= now && resume) {
				DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_RESUME);
				continue;
			}
			if (execution->start <= now) {
				step = defaults_step(device, task);
				if (step == STEP_ON) {
					step = offset_step(device, false);
				}
				if (step == STEP_ON) {
					dispatch(device, task, index, now);
				}
				if (step != STEP_AGAIN) {
					return;
				}
				continue;
			}
			time_t reserved = reserved_start(device, now);
			if (idle_due(device, now, execution->start)) {
				DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_IDLE);
				continue;
			}
			char reason[INDIGO_VALUE_SIZE];
			long day_seconds = (long)(execution->start % 86400);
			if (reserved > execution->start || !reserved_reason(device, now, reserved, reason, sizeof(reason))) {
				snprintf(reason, sizeof(reason), "%s starts at %02ld:%02ld UTC, as planned", execution->uuid, day_seconds / 3600, (day_seconds / 60) % 60);
			}
			set_phase(device, waiting_phase(device), reason);
			double delay = (double)(execution->start - lead - now);
			if (reserved != 0 && (double)(reserved - now) < delay) {
				delay = (double)(reserved - now);
			}
			if (DEVICE_PRIVATE_DATA->horizon_end > now && (double)(DEVICE_PRIVATE_DATA->horizon_end - now) < delay) {
				delay = (double)(DEVICE_PRIVATE_DATA->horizon_end - now);
			}
			schedule_tick(device, wait_delay(device, now, delay));
			return;
		}
		// Step 11: no PLANNED record. The automatic stop and the horizon end without AUTO_RESCHEDULE run SHUTDOWN first.
		if (planner_exec_finished(store)) {
			request_end(device, INDIGO_OK_STATE, "All tasks finished");
			continue;
		}
		char end[32];
		planner_format_timestamp(DEVICE_PRIVATE_DATA->horizon_end, end, sizeof(end));
		if (!automatic && now >= DEVICE_PRIVATE_DATA->horizon_end) {
			char message[INDIGO_VALUE_SIZE];
			snprintf(message, sizeof(message), "The plan ended at %s; with AUTO_RESCHEDULE off only RESCHEDULE_PLAN assigns new times", DEVICE_PRIVATE_DATA->horizon_end ? end : "its horizon end");
			request_end(device, INDIGO_OK_STATE, message);
			continue;
		}
		time_t reserved = reserved_start(device, now);
		if (idle_due(device, now, 0)) {
			DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_IDLE);
			continue;
		}
		if (!ordinary_tasks(device)) {
			set_phase(device, waiting_phase(device), "no tasks");
		} else {
			char reason[INDIGO_VALUE_SIZE];
			if (!reserved_reason(device, now, reserved, reason, sizeof(reason))) {
				snprintf(reason, sizeof(reason), "nothing can run before %s", end);
			}
			set_phase(device, waiting_phase(device), reason);
		}
		double delay = DEVICE_PRIVATE_DATA->horizon_end > now ? (double)(DEVICE_PRIVATE_DATA->horizon_end - now) : check;
		if (reserved != 0 && (double)(reserved - now) < delay) {
			delay = (double)(reserved - now);
		}
		delay = wait_delay(device, now, delay);
		// A missed window makes the plan dirty; the next decision plans again soon, but never in a busy loop.
		if (missed && automatic && delay > 1) {
			delay = 1;
		}
		schedule_tick(device, delay);
		return;
	}
	// The state changed on every pass; the next decision follows on the queue, so requests are served in between.
	schedule_tick(device, 0);
}

// The single delayed handler of the executor: every wait of the state machine is checked here, and every event that
// matters cancels the pending tick and schedules an immediate one. The safety state is evaluated first (10).
static void executor_tick(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->process != PROCESS_EXECUTE) {
		return;
	}
	safety_update(device);
	double remaining = DEVICE_PRIVATE_DATA->deadline - indigo_monotonic_time();
	switch (DEVICE_PRIVATE_DATA->exec) {
		case EXEC_PREPARING:
			if (remaining > 0) {
				schedule_tick(device, remaining);
			} else {
				finish_execute(device, INDIGO_ALERT_STATE, "The sequencer ownership was not confirmed within START_TIMEOUT");
			}
			break;
		case EXEC_POSTPONED: {
			observed_scripting *slot = related_scripting(device);
			if (slot == NULL || !slot->sequence_defined || slot->sequence_state != INDIGO_BUSY_STATE) {
				send_prepare(device);
			} else {
				schedule_tick(device, SETTING(SETTING_CHECK_INTERVAL));
			}
			break;
		}
		case EXEC_STARTING:
			if (remaining > 0) {
				schedule_tick(device, remaining);
			} else {
				start_timed_out(device);
			}
			break;
		case EXEC_RUNNING:
			running_checks(device);
			break;
		case EXEC_STOPPING:
			stop_check(device);
			break;
		case EXEC_WAITING:
			DEVICE_PRIVATE_DATA->offset_waiting = false;
			decide(device);
			if (!DEVICE_PRIVATE_DATA->offset_waiting) {
				// The decision left the wait for the mount (a pause, the unsafe hold, a foreign sequence, nothing to run).
				offset_wait_end(device);
			}
			break;
		default:
			break;
	}
}

// 2.5, 7.1 step 3: load the embedded library and take the sequencer in one evaluation.
static void send_prepare(indigo_device *device) {
	char start[32], imager[INDIGO_NAME_SIZE], mount[INDIGO_NAME_SIZE], guider[INDIGO_NAME_SIZE], solver[INDIGO_NAME_SIZE];
	planner_format_timestamp(DEVICE_PRIVATE_DATA->process_start, start, sizeof(start));
	snprintf(DEVICE_PRIVATE_DATA->token, sizeof(DEVICE_PRIVATE_DATA->token), "%s%s#%u", PLANNER_TOKEN_PREPARE, start, ++DEVICE_PRIVATE_DATA->prepares);
	local_name(*DEVICE_PRIVATE_DATA->role_agent[ROLE_IMAGER] ? DEVICE_PRIVATE_DATA->role_agent[ROLE_IMAGER] : "Imager Agent", imager, sizeof(imager));
	local_name(*DEVICE_PRIVATE_DATA->role_agent[ROLE_MOUNT] ? DEVICE_PRIVATE_DATA->role_agent[ROLE_MOUNT] : "Mount Agent", mount, sizeof(mount));
	local_name(*DEVICE_PRIVATE_DATA->role_agent[ROLE_GUIDER] ? DEVICE_PRIVATE_DATA->role_agent[ROLE_GUIDER] : "Guider Agent", guider, sizeof(guider));
	local_name(DEVICE_PRIVATE_DATA->role_agent[ROLE_SOLVER], solver, sizeof(solver));
	DEVICE_PRIVATE_DATA->exec = EXEC_PREPARING;
	DEVICE_PRIVATE_DATA->prepare_answered = false;
	DEVICE_PRIVATE_DATA->deadline = indigo_monotonic_time() + SETTING(SETTING_START_TIMEOUT);
	set_phase(device, "STARTING", "");
	char *script = planner_script_prepare(device->name, DEVICE_PRIVATE_DATA->token, imager, mount, guider, solver);
	send_script(device, script);
	indigo_safe_free(script);
	schedule_tick(device, SETTING(SETTING_START_TIMEOUT));
}

// 7.1 steps 5-8 once the sequencer is taken.
static void execute_started(indigo_device *device) {
	planner_store *store = &DEVICE_PRIVATE_DATA->store;
	time_t now = planner_time();
	DEVICE_PRIVATE_DATA->owner_taken = true;
	indigo_send_message(device, NULL, "The sequencer is taken, the plan is executed");
	// Step 6: stale PLANNED records become missed windows; window expiry. Reachability is applied by the next planning run.
	bool changed = false;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		for (int j = 0; j < task->execution_count; j++) {
			if (task->execution[j].state == PLANNER_PLANNED && task->execution[j].latest < now) {
				planner_exec_missed(task, j, now);
				changed = true;
			}
		}
		changed = planner_task_apply_expiry(task, now) || changed;
	}
	// Step 7: with AUTO_RESCHEDULE on, a dirty or empty plan is planned at the first decision, before STARTUP.
	if (changed || !planner_exec_has_planned(store)) {
		DEVICE_PRIVATE_DATA->plan_dirty = true;
	}
	if (changed) {
		record_changed(device);
	}
	// Step 8: while the conditions are unsafe, or safe for less than SAFE_DELAY, the start is postponed and no UNSAFE hook
	// runs for it; otherwise STARTUP runs, then NIGHT_START during a night with work (9.2).
	reset_hooks(device);
	DEVICE_PRIVATE_DATA->idle_since = now;
	DEVICE_PRIVATE_DATA->exec = EXEC_WAITING;
	safety_update(device);
	if (!DEVICE_PRIVATE_DATA->hold && planner_hold_remaining(DEVICE_PRIVATE_DATA->safety, missing_is_safe(device), DEVICE_PRIVATE_DATA->last_unsafe, SETTING(SETTING_SAFE_DELAY), now) != 0) {
		enter_hold(device);
	}
	if (*DEVICE_PRIVATE_DATA->adopted_failure) {
		// The stopping failure of an adopted hook: SHUTDOWN runs instead of STARTUP, then the process ends ALERT with it.
		request_end(device, INDIGO_ALERT_STATE, DEVICE_PRIVATE_DATA->adopted_failure);
		DEVICE_PRIVATE_DATA->adopted_failure[0] = 0;
	} else if (!DEVICE_PRIVATE_DATA->hold) {
		DEVICE_PRIVATE_DATA->pending |= PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_STARTUP);
	}
	schedule_tick(device, 0);
}

static void prepare_check(indigo_device *device) {
	observed_scripting *slot = related_scripting(device);
	if (DEVICE_PRIVATE_DATA->prepare_answered && slot != NULL && slot->owner_defined && !strcmp(slot->owner, device->name)) {
		execute_started(device);
	}
}

static void prepare_answer(indigo_device *device, const planner_dispatch *dispatch) {
	if (!*dispatch->result) {
		DEVICE_PRIVATE_DATA->prepare_answered = true;
		prepare_check(device);
	} else if (!strcmp(dispatch->result, PLANNER_RESULT_NO_LIBRARY)) {
		char message[INDIGO_VALUE_SIZE];
		snprintf(message, sizeof(message), "The Scripting Agent %s has no embedded Sequencer library; update INDIGO on its host", DEVICE_PRIVATE_DATA->scripting_agent);
		finish_execute(device, INDIGO_ALERT_STATE, message);
	} else if (!strcmp(dispatch->result, PLANNER_RESULT_ANOTHER_SEQUENCE)) {
		// 7.1 step 3: the foreign sequence is left alone; the prepare script is sent again when it ends.
		DEVICE_PRIVATE_DATA->exec = EXEC_POSTPONED;
		set_phase(device, "STARTING", "another sequence is running");
		schedule_tick(device, SETTING(SETTING_CHECK_INTERVAL));
	} else {
		finish_execute(device, INDIGO_ALERT_STATE, dispatch->result);
	}
}

// 7.10: the Scripting Agent is gone. A running execution fails with the retry rules and the process ends ALERT.
static void scripting_lost(indigo_device *device) {
	time_t now = planner_time();
	planner_task *task;
	// No script can clear the offset of the lost run any more. An orphan's sequence may still run after its agent was
	// unrelated, so its offset is left to the clearing before the next run.
	bool direct = DEVICE_PRIVATE_DATA->process == PROCESS_EXECUTE && (*DEVICE_PRIVATE_DATA->record || DEVICE_PRIVATE_DATA->clearing);
	if (*DEVICE_PRIVATE_DATA->orphan) {
		int index = planner_exec_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->orphan, &task);
		if (index >= 0 && task->execution[index].state == PLANNER_RUNNING) {
			planner_exec_fail(task, index, "Scripting Agent lost", now);
			DEVICE_PRIVATE_DATA->plan_dirty = true;
			record_changed(device);
		}
		DEVICE_PRIVATE_DATA->orphan[0] = 0;
	}
	if (DEVICE_PRIVATE_DATA->process != PROCESS_EXECUTE) {
		return;
	}
	int index;
	task = current_task(device, &index);
	if (task != NULL && task->execution[index].state == PLANNER_RUNNING) {
		planner_exec_fail(task, index, "Scripting Agent lost", now);
		DEVICE_PRIVATE_DATA->plan_dirty = true;
		record_changed(device);
	}
	finish_execute(device, INDIGO_ALERT_STATE, "Scripting Agent lost");
	if (direct) {
		clear_offset_start(device, true);
	}
}

// 2.5.3: a different owner while the process runs: a running execution finishes and is recorded first.
static void ownership_check(indigo_device *device, observed_scripting *slot) {
	if (DEVICE_PRIVATE_DATA->process != PROCESS_EXECUTE || !DEVICE_PRIVATE_DATA->owner_taken || DEVICE_PRIVATE_DATA->ownership_lost || !strcmp(slot->owner, device->name)) {
		return;
	}
	DEVICE_PRIVATE_DATA->ownership_lost = true;
	indigo_send_message(device, NULL, "The sequencer ownership was lost to '%s'", slot->owner);
	if (DEVICE_PRIVATE_DATA->exec == EXEC_WAITING || DEVICE_PRIVATE_DATA->exec == EXEC_POSTPONED || DEVICE_PRIVATE_DATA->exec == EXEC_PREPARING) {
		finish_execute(device, INDIGO_ALERT_STATE, "Sequencer ownership lost");
	}
}

// An orphan's sequence ended after a restart: the outcome rules of 7.4 apply with no cause, then ownership is released.
static void orphan_outcome(indigo_device *device, observed_scripting *slot) {
	planner_task *task;
	int index = planner_exec_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->orphan, &task);
	if (index >= 0) {
		planner_outcome outcome = planner_exec_outcome(task, index, slot->sequence_state == INDIGO_OK_STATE, slot->failure, PLANNER_CAUSE_NONE, DEVICE_PRIVATE_DATA->orphan_abort_observed, NULL, planner_time());
		if (outcome != PLANNER_OUTCOME_KEPT) {
			DEVICE_PRIVATE_DATA->plan_dirty = true;
			record_changed(device);
			indigo_send_message(device, NULL, "Execution %s of task %s ended after the restart: %s", task->execution[index].uuid, task->uuid, task->execution[index].state == PLANNER_SUCCEEDED ? "succeeded" : task->execution[index].description);
		}
	}
	clear_offset_start(device, false);
	orphan_end(device);
}

// -------------------------------------------------------------------------------- Remote events (2.2, 2.4)

typedef enum {
	REMOTE_SEQUENCE_STATE = 0,
	REMOTE_SEQUENCE_FAILURE,
	REMOTE_OWNER,
	REMOTE_ABORT,
	REMOTE_DISPATCH,
	REMOTE_PROCESS,
	REMOTE_DEVICE
} remote_kind;

// the items of AGENT_PLANNER_DISPATCH, the largest observed property: 12 and one per slow step type
#define REMOTE_ITEMS													(12 + PLANNER_SLOW_COUNT)

// A copy of what a client callback saw of another agent, handled on the queue in arrival order.
typedef struct {
	remote_kind kind;
	char device[INDIGO_NAME_SIZE];
	bool deleted;
	bool define;
	indigo_property_state state;
	int count;
	char names[REMOTE_ITEMS][INDIGO_NAME_SIZE];
	char values[REMOTE_ITEMS][INDIGO_VALUE_SIZE];
} remote_event;

static const char *event_item(const remote_event *event, const char *name) {
	for (int i = 0; i < event->count; i++) {
		if (!strcmp(event->names[i], name)) {
			return event->values[i];
		}
	}
	return NULL;
}

static observed_scripting *take_scripting_slot(indigo_device *device, const char *name, bool *created) {
	observed_scripting *slot = scripting_slot(device, name);
	*created = false;
	for (int i = 0; i < SCRIPTING_SLOTS && slot == NULL; i++) {
		if (!*DEVICE_PRIVATE_DATA->scripting[i].device) {
			slot = DEVICE_PRIVATE_DATA->scripting + i;
			memset(slot, 0, sizeof(observed_scripting));
			INDIGO_COPY_NAME(slot->device, name);
			*created = true;
		}
	}
	return slot;
}

static void process_event(indigo_device *device, const remote_event *event) {
	observed_process *slot = NULL;
	for (int i = 0; i < PROCESS_SLOTS && slot == NULL; i++) {
		if (!strcmp(DEVICE_PRIVATE_DATA->processes[i].device, event->device)) {
			slot = DEVICE_PRIVATE_DATA->processes + i;
		}
	}
	if (event->deleted) {
		if (slot != NULL) {
			memset(slot, 0, sizeof(observed_process));
		}
	} else {
		for (int i = 0; i < PROCESS_SLOTS && slot == NULL; i++) {
			if (!*DEVICE_PRIVATE_DATA->processes[i].device) {
				slot = DEVICE_PRIVATE_DATA->processes + i;
				INDIGO_COPY_NAME(slot->device, event->device);
			}
		}
		if (slot != NULL) {
			slot->busy = event->state == INDIGO_BUSY_STATE;
		}
	}
	if (DEVICE_PRIVATE_DATA->exec == EXEC_STOPPING) {
		stop_check(device);
	}
}

static void dispatch_event(indigo_device *device, observed_scripting *slot) {
	planner_dispatch *dispatch = &slot->dispatch;
	if (strcmp(dispatch->owner, device->name)) {
		return;
	}
	if (*DEVICE_PRIVATE_DATA->estimate_token && !strcmp(dispatch->token, DEVICE_PRIVATE_DATA->estimate_token)) {
		estimate_answer(device, dispatch);
	} else if (DEVICE_PRIVATE_DATA->exec == EXEC_PREPARING && !strcmp(dispatch->token, DEVICE_PRIVATE_DATA->token)) {
		prepare_answer(device, dispatch);
	} else if (DEVICE_PRIVATE_DATA->exec == EXEC_STARTING && !strcmp(dispatch->token, DEVICE_PRIVATE_DATA->record)) {
		dispatch_answer(device, dispatch);
	}
}

static void sequence_event(indigo_device *device, observed_scripting *slot) {
	if (slot->sequence_state == INDIGO_BUSY_STATE) {
		if (DEVICE_PRIVATE_DATA->exec == EXEC_WAITING) {
			schedule_tick(device, 0);
		}
		return;
	}
	switch (DEVICE_PRIVATE_DATA->exec) {
		case EXEC_RUNNING:
			// The run's SEQUENCE_STATE may arrive after its confirmation; a state before its BUSY is the idle sequencer's.
			if (DEVICE_PRIVATE_DATA->run_busy) {
				sequence_outcome(device, slot);
			}
			return;
		case EXEC_STOPPING: {
			// An urgent or unsafe interruption is confirmed by this outcome (8.2, 10); a user ABORT is already recorded.
			int index;
			planner_task *task = current_task(device, &index);
			if (task != NULL && DEVICE_PRIVATE_DATA->run_busy && task->execution[index].state == PLANNER_RUNNING && planner_exec_outcome(task, index, slot->sequence_state == INDIGO_OK_STATE, slot->failure, DEVICE_PRIVATE_DATA->cause, DEVICE_PRIVATE_DATA->abort_observed, DEVICE_PRIVATE_DATA->urgent, planner_time()) != PLANNER_OUTCOME_KEPT) {
				DEVICE_PRIVATE_DATA->plan_dirty = true;
				record_changed(device);
			}
			stop_check(device);
			return;
		}
		case EXEC_POSTPONED:
		case EXEC_WAITING:
			schedule_tick(device, 0);
			break;
		default:
			break;
	}
	if (*DEVICE_PRIVATE_DATA->orphan && DEVICE_PRIVATE_DATA->exec != EXEC_RUNNING) {
		orphan_outcome(device, slot);
	}
}

static void remote_handler(indigo_device *device, void *data) {
	remote_event *event = data;
	int role = agent_role(event->device);
	if (role != ROLE_SCRIPTING) {
		process_event(device, event);
		indigo_safe_free(event);
		return;
	}
	bool related = !strcmp(event->device, DEVICE_PRIVATE_DATA->scripting_agent);
	if (event->kind == REMOTE_DEVICE) {
		observed_scripting *slot = scripting_slot(device, event->device);
		if (slot != NULL) {
			memset(slot, 0, sizeof(observed_scripting));
		}
		if (related) {
			scripting_lost(device);
		}
		indigo_safe_free(event);
		return;
	}
	bool created = false;
	observed_scripting *slot = event->deleted ? scripting_slot(device, event->device) : take_scripting_slot(device, event->device, &created);
	if (slot == NULL) {
		indigo_safe_free(event);
		return;
	}
	const char *value;
	switch (event->kind) {
		case REMOTE_SEQUENCE_STATE:
			slot->sequence_defined = !event->deleted;
			slot->sequence_state = event->deleted ? INDIGO_IDLE_STATE : event->state;
			if (related && slot->sequence_state == INDIGO_BUSY_STATE && *DEVICE_PRIVATE_DATA->record) {
				DEVICE_PRIVATE_DATA->run_busy = true;
			}
			if (related && !event->deleted) {
				sequence_event(device, slot);
			}
			break;
		case REMOTE_SEQUENCE_FAILURE:
			if ((value = event_item(event, "MESSAGE")) != NULL) {
				planner_copy_value(slot->failure, sizeof(slot->failure), value);
			}
			break;
		case REMOTE_OWNER:
			slot->owner_defined = !event->deleted;
			if ((value = event_item(event, "OWNER")) != NULL) {
				INDIGO_COPY_NAME(slot->owner, value);
			}
			if ((value = event_item(event, "MOUNT")) != NULL) {
				INDIGO_COPY_NAME(slot->mount, value);
			}
			if ((value = event_item(event, "SOLVER")) != NULL) {
				INDIGO_COPY_NAME(slot->solver, value);
			}
			if (event->deleted) {
				slot->owner[0] = slot->mount[0] = slot->solver[0] = 0;
			}
			if (related && slot->owner_defined) {
				if (DEVICE_PRIVATE_DATA->exec == EXEC_PREPARING) {
					prepare_check(device);
				} else {
					ownership_check(device, slot);
				}
				release_stale(device);
			}
			break;
		case REMOTE_ABORT:
			slot->abort_state = event->state;
			if (related && event->state == INDIGO_BUSY_STATE) {
				if (DEVICE_PRIVATE_DATA->exec == EXEC_RUNNING) {
					DEVICE_PRIVATE_DATA->abort_observed = true;
				}
				if (*DEVICE_PRIVATE_DATA->orphan) {
					DEVICE_PRIVATE_DATA->orphan_abort_observed = true;
				}
			}
			break;
		case REMOTE_DISPATCH:
			if (event->deleted) {
				memset(&slot->dispatch, 0, sizeof(planner_dispatch));
				break;
			}
			if (event->define) {
				memset(&slot->dispatch, 0, sizeof(planner_dispatch));
			}
			slot->dispatch.defined = true;
			for (int i = 0; i < event->count; i++) {
				planner_dispatch_set(&slot->dispatch, event->names[i], event->values[i]);
			}
			if (related) {
				dispatch_event(device, slot);
			}
			break;
		default:
			break;
	}
	// A Scripting Agent that appears again after it was gone retries the estimates that failed because of the environment.
	if (created && related) {
		scripting_appeared(device);
	}
	if (related && (event->kind == REMOTE_DISPATCH || event->kind == REMOTE_SEQUENCE_STATE)) {
		try_reconcile(device);
	}
	indigo_safe_free(event);
}

// -------------------------------------------------------------------------------- Process requests

static bool namespaces_consistent(indigo_device *device) {
	const char *host = agent_host(DEVICE_PRIVATE_DATA->scripting_agent);
	static const int bound_roles[] = { ROLE_IMAGER, ROLE_GUIDER, ROLE_SOLVER, ROLE_MOUNT };
	for (int i = 0; i < 4; i++) {
		const char *name = DEVICE_PRIVATE_DATA->role_agent[bound_roles[i]];
		if (*name && strcmp(agent_host(name), host)) {
			return false;
		}
	}
	return true;
}

// 7.1: the checks of steps 1 and 2, then the load and take of step 3; an orphan of a restart is adopted first (11.3).
static void execute_start(indigo_device *device, planner_request *request) {
	if (!*DEVICE_PRIVATE_DATA->scripting_agent) {
		REJECT(AGENT_START_PROCESS_PROPERTY, "No Scripting Agent is related");
		return;
	}
	if (!namespaces_consistent(device)) {
		REJECT(AGENT_START_PROCESS_PROPERTY, "Agents must be on the host of the Scripting Agent");
		return;
	}
	if (!DEVICE_PRIVATE_DATA->site_valid) {
		REJECT(AGENT_START_PROCESS_PROPERTY, "No site: relate a Mount Agent with a valid site");
		return;
	}
	planner_task *defaults = planner_defaults_select(&DEVICE_PRIVATE_DATA->store);
	if (defaults != NULL && planner_defaults_invalid(defaults)) {
		REJECT(AGENT_START_PROCESS_PROPERTY, "The task defaults %s are invalid: %s", defaults->uuid, defaults->estimate_message);
		return;
	}
	PROPERTY_LOCK;
	AGENT_PLANNER_RESCHEDULE_PLAN_ITEM->sw.value = false;
	AGENT_PLANNER_EXECUTE_PLAN_ITEM->sw.value = true;
	PROPERTY_UNLOCK;
	publish_property(device, AGENT_START_PROCESS_PROPERTY, INDIGO_BUSY_STATE, false, NULL);
	DEVICE_PRIVATE_DATA->process = PROCESS_EXECUTE;
	DEVICE_PRIVATE_DATA->process_generation = request->generation;
	DEVICE_PRIVATE_DATA->process_start = planner_time();
	DEVICE_PRIVATE_DATA->estimate_task[0] = 0;
	DEVICE_PRIVATE_DATA->exec_reason[0] = 0;
	DEVICE_PRIVATE_DATA->record[0] = 0;
	DEVICE_PRIVATE_DATA->owner_taken = DEVICE_PRIVATE_DATA->ownership_lost = DEVICE_PRIVATE_DATA->stop_requested = DEVICE_PRIVATE_DATA->aborting = DEVICE_PRIVATE_DATA->cancelling = DEVICE_PRIVATE_DATA->adopt_start = DEVICE_PRIVATE_DATA->paused = false;
	FILTER_DEVICE_CONTEXT->running_process = true;
	if (process_aborted(device)) {
		finish_execute(device, INDIGO_ALERT_STATE, "Plan execution aborted");
		return;
	}
	reconcile_at_start(device);
	observed_scripting *slot = related_scripting(device);
	if (*DEVICE_PRIVATE_DATA->orphan && (slot == NULL || !slot->sequence_defined || slot->sequence_state != INDIGO_BUSY_STATE)) {
		// The orphan's sequence no longer runs and its end was not observed: the outcome is unknown (11.3).
		planner_task *task;
		int index = planner_exec_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->orphan, &task);
		if (index >= 0 && task->execution[index].state == PLANNER_RUNNING) {
			planner_exec_fail(task, index, "interrupted by planner restart, outcome unknown", planner_time());
			DEVICE_PRIVATE_DATA->plan_dirty = true;
			record_changed(device);
		}
		DEVICE_PRIVATE_DATA->orphan[0] = 0;
		DEVICE_PRIVATE_DATA->orphan_abort_observed = false;
	}
	if (*DEVICE_PRIVATE_DATA->orphan) {
		// The orphan's sequence is this planner's: its outcome is awaited first, then the start continues with step 3.
		planner_task *task;
		int index = planner_exec_find(&DEVICE_PRIVATE_DATA->store, DEVICE_PRIVATE_DATA->orphan, &task);
		snprintf(DEVICE_PRIVATE_DATA->record, sizeof(DEVICE_PRIVATE_DATA->record), "%s", DEVICE_PRIVATE_DATA->orphan);
		DEVICE_PRIVATE_DATA->abort_observed = DEVICE_PRIVATE_DATA->orphan_abort_observed;
		DEVICE_PRIVATE_DATA->planned_end = index >= 0 ? task->execution[index].end : 0;
		if (index >= 0 && task->kind == PLANNER_HOOK) {
			// The triggers of an adopted hook come back from its record, which dispatch() wrote, so pause_exempt(),
			// running_phase() and the unsafe hold treat it as a freshly dispatched hook. A record that names no trigger (an
			// edited store) takes the task's declared triggers: one exempt trigger among them keeps the hook unpaused.
			DEVICE_PRIVATE_DATA->hook_triggers = planner_trigger_parse(task->execution[index].description);
			if (DEVICE_PRIVATE_DATA->hook_triggers == 0) {
				DEVICE_PRIVATE_DATA->hook_triggers = task->trigger_mask & ~PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_DEFAULTS);
			}
		}
		DEVICE_PRIVATE_DATA->orphan[0] = 0;
		DEVICE_PRIVATE_DATA->owner_taken = true;
		DEVICE_PRIVATE_DATA->adopt_start = true;
		DEVICE_PRIVATE_DATA->run_busy = true;
		DEVICE_PRIVATE_DATA->exec = EXEC_RUNNING;
		indigo_send_message(device, NULL, "Plan execution started, the running execution %s is adopted", DEVICE_PRIVATE_DATA->record);
		set_phase(device, running_phase(device), "");
		schedule_tick(device, SETTING(SETTING_CHECK_INTERVAL));
		return;
	}
	indigo_send_message(device, NULL, "Plan execution started");
	send_prepare(device);
}

static void start_handler(indigo_device *device, planner_request *request) {
	bool reschedule = indigo_switch_match(AGENT_PLANNER_RESCHEDULE_PLAN_ITEM, request->property);
	bool execute = indigo_switch_match(AGENT_PLANNER_EXECUTE_PLAN_ITEM, request->property);
	bool reset = indigo_switch_match(AGENT_PLANNER_RESET_ITEM, request->property);
	if (DEVICE_PRIVATE_DATA->process != PROCESS_NONE) {
		// The running process keeps the property BUSY; the message makes the update that answers the request, also a RESET.
		publish_property(device, AGENT_START_PROCESS_PROPERTY, INDIGO_BUSY_STATE, false, "A process is already running");
		return;
	}
	SET_BUSY(AGENT_START_PROCESS_PROPERTY);
	if (reset) {
		reset_features_and_settings(device);
		publish_property(device, AGENT_START_PROCESS_PROPERTY, INDIGO_OK_STATE, false, "Reset to defaults");
		return;
	}
	if (!reschedule) {
		if (execute) {
			execute_start(device, request);
		} else {
			publish_property(device, AGENT_START_PROCESS_PROPERTY, INDIGO_OK_STATE, false, NULL);
		}
		return;
	}
	PROPERTY_LOCK;
	AGENT_PLANNER_RESCHEDULE_PLAN_ITEM->sw.value = true;
	AGENT_PLANNER_EXECUTE_PLAN_ITEM->sw.value = false;
	PROPERTY_UNLOCK;
	publish_property(device, AGENT_START_PROCESS_PROPERTY, INDIGO_BUSY_STATE, false, NULL);
	DEVICE_PRIVATE_DATA->process = PROCESS_RESCHEDULE;
	DEVICE_PRIVATE_DATA->process_generation = request->generation;
	DEVICE_PRIVATE_DATA->estimate_task[0] = 0;
	DEVICE_PRIVATE_DATA->phase = "PLANNING";
	FILTER_DEVICE_CONTEXT->running_process = true;
	// 11.3: a stored RUNNING record still unresolved at the next RESCHEDULE_PLAN fails with an unknown outcome.
	reconcile_at_start(device);
	publish_status(device);
	reschedule_finalizer(device);
}

// 7.7: the ABORT of a running record: it fails with retry pending at once and the stopping procedure runs.
static void abort_running(indigo_device *device) {
	int index;
	planner_task *task = current_task(device, &index);
	exec_state exec = DEVICE_PRIVATE_DATA->exec;
	if (task != NULL && task->execution[index].state == PLANNER_RUNNING) {
		planner_task_abort_by_user(task, index, planner_time());
		DEVICE_PRIVATE_DATA->plan_dirty = true;
		record_changed(device);
		indigo_send_message(device, NULL, "Execution %s of task %s was aborted by the user", task->execution[index].uuid, task->uuid);
	}
	DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_USER;
	if (exec == EXEC_STOPPING) {
		planner_copy_value(DEVICE_PRIVATE_DATA->stop_message, sizeof(DEVICE_PRIVATE_DATA->stop_message), "Plan execution aborted");
		stop_check(device);
	} else {
		stop_sequence(device, "Plan execution aborted");
	}
}

// 7.7: ABORT of EXECUTE_PLAN. A running execution is aborted (abort_running()); between executions nothing fails and the
// process ends at once. While a dispatch is unanswered the wrapper may still refuse the run because a sequence of another
// client runs, which the abort must not hit, and the run of a refused start never ran: the abort waits for the answer.
// A refused start records nothing but its return to UNPLANNED and ends the process (after_execution()), a confirmed one
// is aborted as a running record (dispatch_answer()), and without an answer the late start is stopped at START_TIMEOUT
// (start_timed_out()). A second ABORT changes nothing.
static void execute_abort(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->aborting) {
		publish_abort_state(device, INDIGO_BUSY_STATE, true, false, "The abort is already in progress");
		return;
	}
	DEVICE_PRIVATE_DATA->aborting = true;
	DEVICE_PRIVATE_DATA->stop_requested = false;
	exec_state exec = DEVICE_PRIVATE_DATA->exec;
	publish_abort_state(device, INDIGO_BUSY_STATE, true, false, NULL);
	if (exec != EXEC_STARTING && exec != EXEC_RUNNING && exec != EXEC_STOPPING) {
		finish_execute(device, INDIGO_ALERT_STATE, "Plan execution aborted");
	} else if (exec != EXEC_STARTING) {
		abort_running(device);
	}
}

// 7.7 as changed by the owner decision of 2026-11-29: STOP of EXECUTE_PLAN. The record that runs (an execution, an urgent
// execution or a hook, also a SHUTDOWN hook of the automatic stop) finishes and is recorded, then the process ends without
// any hook (finish_stop()); with nothing running (waiting, standby, unsafe hold, a postponed or unconfirmed process start
// in EXEC_PREPARING, paused) it ends at once. During a dispatch that is not answered yet (EXEC_STARTING) it waits for the
// answer: a confirmed run finishes as above, a refused one is handled as always and after_execution() ends the process.
// A record held by a forwarded pause stays paused until the pause is released or ABORT escalates the STOP. STOP during an
// ABORT and a second STOP change nothing.
static void execute_stop(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->aborting) {
		publish_abort_state(device, INDIGO_BUSY_STATE, true, false, "The abort is in progress, STOP changes nothing");
		return;
	}
	exec_state exec = DEVICE_PRIVATE_DATA->exec;
	if (exec == EXEC_STARTING || exec == EXEC_RUNNING || exec == EXEC_STOPPING) {
		bool again = DEVICE_PRIVATE_DATA->stop_requested;
		DEVICE_PRIVATE_DATA->stop_requested = true;
		publish_abort_state(device, INDIGO_BUSY_STATE, false, true, again ? "The stop is already in progress" : "The running execution finishes, then the plan execution stops");
		if (exec != EXEC_STOPPING) {
			set_phase(device, "STOPPING", "");
		}
		return;
	}
	publish_abort_state(device, INDIGO_BUSY_STATE, false, true, NULL);
	finish_stop(device);
}

// 9.7 of DESIGN.md: ABORT_TASK of EXECUTE_PLAN cancels the ordinary or urgent execution that runs and goes on with the plan.
// The record is cancelled at once, so a restart during the stopping procedure can't bring the execution back. A running
// sequence is stopped; one that is being stopped for an urgent task or the unsafe hold goes on stopping, and its record
// is not returned any more (planner_exec_outcome()). While a dispatch is unanswered the answer is awaited, as by an
// ABORT: a confirmed run is stopped then (dispatch_answer()), a refused one has nothing to stop (dispatch_refused()).
// after_execution() ends the request, or the end of the process does. ABORT and STOP keep their effect before and after
// it. Without such an execution, and for a hook or a foreign sequence, it is refused.
static void execute_cancel(indigo_device *device) {
	bool stop = DEVICE_PRIVATE_DATA->stop_requested;
	if (DEVICE_PRIVATE_DATA->aborting) {
		publish_abort_state(device, INDIGO_BUSY_STATE, true, false, "The abort is in progress, ABORT_TASK changes nothing");
		return;
	}
	if (DEVICE_PRIVATE_DATA->cancelling) {
		publish_abort_state(device, INDIGO_BUSY_STATE, false, stop, "The execution is already being cancelled");
		return;
	}
	int index;
	planner_task *task = current_task(device, &index);
	if (task == NULL || task->kind == PLANNER_HOOK || task->execution[index].state != PLANNER_RUNNING) {
		const char *message = task != NULL && task->kind == PLANNER_HOOK ? "ABORT_TASK does not abort a hook" : "No execution is running";
		if (stop) {
			publish_abort_state(device, INDIGO_BUSY_STATE, false, true, message);
		} else {
			REJECT(AGENT_ABORT_PROCESS_PROPERTY, "%s", message);
		}
		return;
	}
	DEVICE_PRIVATE_DATA->cancelling = true;
	publish_abort_state(device, INDIGO_BUSY_STATE, false, stop, stop ? "The running execution is cancelled, then the plan execution stops" : "The running execution is cancelled");
	planner_task_cancel(task, index, planner_time());
	DEVICE_PRIVATE_DATA->plan_dirty = true;
	record_changed(device);
	indigo_send_message(device, NULL, "Execution %s of task %s was cancelled by the user", task->execution[index].uuid, task->uuid);
	if (DEVICE_PRIVATE_DATA->exec == EXEC_RUNNING) {
		DEVICE_PRIVATE_DATA->cause = PLANNER_CAUSE_CANCEL;
		stop_sequence(device, "Cancelled by the user");
	}
}

// An ABORT ends a planning run at its next step or poll, which ends RESCHEDULE_PLAN with ALERT and restores the records; the
// bus thread has already raised abort_generation. A STOP lets a planning run finish (7.7) and is refused without a process.
// Of several items in one request the first of ABORT, STOP and ABORT_TASK counts. ABORT_TASK is refused outside EXECUTE_PLAN.
static void abort_handler(indigo_device *device, planner_request *request) {
	bool abort = indigo_switch_match(AGENT_ABORT_PROCESS_ITEM, request->property);
	bool stop = indigo_switch_match(AGENT_PLANNER_STOP_ITEM, request->property);
	bool cancel = indigo_switch_match(AGENT_PLANNER_ABORT_TASK_ITEM, request->property);
	if (DEVICE_PRIVATE_DATA->process == PROCESS_EXECUTE) {
		if (abort) {
			execute_abort(device);
		} else if (stop) {
			execute_stop(device);
		} else if (cancel) {
			execute_cancel(device);
		} else {
			// A request that turns every item off changes nothing; the current state answers it.
			publish_abort_state(device, DEVICE_PRIVATE_DATA->aborting || DEVICE_PRIVATE_DATA->stop_requested || DEVICE_PRIVATE_DATA->cancelling ? INDIGO_BUSY_STATE : INDIGO_OK_STATE, DEVICE_PRIVATE_DATA->aborting, DEVICE_PRIVATE_DATA->stop_requested, "Nothing to abort or stop");
		}
		return;
	}
	SET_BUSY(AGENT_ABORT_PROCESS_PROPERTY);
	PROPERTY_LOCK;
	AGENT_ABORT_PROCESS_ITEM->sw.value = AGENT_PLANNER_STOP_ITEM->sw.value = AGENT_PLANNER_ABORT_TASK_ITEM->sw.value = false;
	PROPERTY_UNLOCK;
	if (!abort && stop && DEVICE_PRIVATE_DATA->process == PROCESS_NONE) {
		REJECT(AGENT_ABORT_PROCESS_PROPERTY, "No process is running");
	} else if (!abort && !stop && cancel) {
		REJECT(AGENT_ABORT_PROCESS_PROPERTY, "No execution is running");
	} else {
		publish_property(device, AGENT_ABORT_PROCESS_PROPERTY, INDIGO_OK_STATE, false, NULL);
	}
}

// 7.6: PAUSE_WAIT holds dispatch during EXECUTE_PLAN and is forwarded to a running sequence; it is refused without
// EXECUTE_PLAN. A sequence that ends during a pause is recorded normally and the planner stays paused.
static void pause_handler(indigo_device *device, planner_request *request) {
	// Every answer carries a message, so a request that changes nothing is answered as well.
	indigo_item *item = indigo_get_item(request->property, AGENT_PAUSE_PROCESS_WAIT_ITEM_NAME);
	if (item == NULL) {
		publish_property(device, AGENT_PAUSE_PROCESS_PROPERTY, AGENT_PAUSE_PROCESS_PROPERTY->state, false, "Nothing to change");
		return;
	}
	bool pause = item->sw.value;
	if (pause && DEVICE_PRIVATE_DATA->process != PROCESS_EXECUTE) {
		REJECT(AGENT_PAUSE_PROCESS_PROPERTY, "No plan execution is running");
		return;
	}
	if (pause == DEVICE_PRIVATE_DATA->paused) {
		set_paused(device, pause, pause ? "The plan execution is already paused" : "The plan execution is not paused");
		return;
	}
	set_paused(device, pause, pause ? "Plan execution paused" : "Plan execution resumed");
	if (DEVICE_PRIVATE_DATA->exec == EXEC_RUNNING) {
		forward_pause(device, pause);
		set_phase(device, running_phase(device), "");
	} else if (DEVICE_PRIVATE_DATA->exec == EXEC_WAITING) {
		schedule_tick(device, 0);
	}
}

// -------------------------------------------------------------------------------- INDIGO agent device implementation

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result agent_device_attach(indigo_device *device) {
	assert(device != NULL);
	assert(DEVICE_PRIVATE_DATA != NULL);
	if (indigo_filter_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_AGENT) == INDIGO_OK) {
		pthread_mutexattr_t attributes;
		pthread_mutexattr_init(&attributes);
		pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->property_mutex, &attributes);
		pthread_mutexattr_destroy(&attributes);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->job_mutex, NULL);
		DEVICE_PRIVATE_DATA->jobs = NULL;
		DEVICE_PRIVATE_DATA->shutting_down = false;
		FILTER_DEVICE_CONTEXT->validate_related_agent = validate_related_agent;
		FILTER_RELATED_AGENT_LIST_PROPERTY->hidden = false;
		// -------------------------------------------------------------------------------- Process properties
		AGENT_START_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_MAIN_GROUP, "Start process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 3);
		if (AGENT_START_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_PLANNER_RESCHEDULE_PLAN_ITEM, AGENT_PLANNER_RESCHEDULE_PLAN_ITEM_NAME, "Reschedule plan", false);
		indigo_init_switch_item(AGENT_PLANNER_EXECUTE_PLAN_ITEM, AGENT_PLANNER_EXECUTE_PLAN_ITEM_NAME, "Execute plan", false);
		indigo_init_switch_item(AGENT_PLANNER_RESET_ITEM, AGENT_PLANNER_RESET_ITEM_NAME, "Reset to defaults", false);
		AGENT_PAUSE_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_PAUSE_PROCESS_PROPERTY_NAME, AGENT_MAIN_GROUP, "Pause process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 1);
		if (AGENT_PAUSE_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_PAUSE_PROCESS_WAIT_ITEM, AGENT_PAUSE_PROCESS_WAIT_ITEM_NAME, "Pause", false);
		AGENT_ABORT_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_MAIN_GROUP, "Abort process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 3);
		if (AGENT_ABORT_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_ABORT_PROCESS_ITEM, AGENT_ABORT_PROCESS_ITEM_NAME, "Abort", false);
		indigo_init_switch_item(AGENT_PLANNER_STOP_ITEM, AGENT_PLANNER_STOP_ITEM_NAME, "Stop", false);
		indigo_init_switch_item(AGENT_PLANNER_ABORT_TASK_ITEM, AGENT_PLANNER_ABORT_TASK_ITEM_NAME, "Abort execution", false);
		// -------------------------------------------------------------------------------- AGENT_PROCESS_FEATURES
		AGENT_PROCESS_FEATURES_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_PROCESS_FEATURES_PROPERTY_NAME, AGENT_MAIN_GROUP, "Process features", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 6);
		if (AGENT_PROCESS_FEATURES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_PLANNER_OPTIMIZE_ALTITUDE_ITEM, AGENT_PLANNER_OPTIMIZE_ALTITUDE_FEATURE_ITEM_NAME, "Optimize altitude", false);
		indigo_init_switch_item(AGENT_PLANNER_MISSING_SAFETY_ITEM, AGENT_PLANNER_MISSING_SAFETY_IS_SAFE_FEATURE_ITEM_NAME, "Missing safety information is safe", false);
		indigo_init_switch_item(AGENT_PLANNER_AUTO_RESCHEDULE_ITEM, AGENT_PLANNER_AUTO_RESCHEDULE_FEATURE_ITEM_NAME, "Reschedule automatically", true);
		indigo_init_switch_item(AGENT_PLANNER_NIGHT_ITEMS + 0, AGENT_PLANNER_NIGHT_CIVIL_FEATURE_ITEM_NAME, "Night is Sun below -6°", false);
		indigo_init_switch_item(AGENT_PLANNER_NIGHT_ITEMS + 1, AGENT_PLANNER_NIGHT_NAUTICAL_FEATURE_ITEM_NAME, "Night is Sun below -12°", true);
		indigo_init_switch_item(AGENT_PLANNER_NIGHT_ITEMS + 2, AGENT_PLANNER_NIGHT_ASTRONOMICAL_FEATURE_ITEM_NAME, "Night is Sun below -18°", false);
		// -------------------------------------------------------------------------------- Tasks
		AGENT_PLANNER_ADD_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_PLANNER_ADD_TASK_PROPERTY_NAME, TASKS_GROUP, "Add task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (AGENT_PLANNER_ADD_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(AGENT_PLANNER_ADD_TASK_ITEM, AGENT_PLANNER_ADD_TASK_ITEM_NAME, "Task", "%s", "");
		AGENT_PLANNER_TASKS_PROPERTY = create_tasks_property(device);
		// -------------------------------------------------------------------------------- AGENT_PLANNER_STATUS
		AGENT_PLANNER_STATUS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_PLANNER_STATUS_PROPERTY_NAME, AGENT_MAIN_GROUP, "Status", INDIGO_OK_STATE, INDIGO_RO_PERM, STATUS_COUNT);
		if (AGENT_PLANNER_STATUS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(AGENT_PLANNER_STATUS_PROPERTY->items + STATUS_PHASE, AGENT_PLANNER_STATUS_PHASE_ITEM_NAME, "Phase", "%s", "IDLE");
		indigo_init_text_item(AGENT_PLANNER_STATUS_PROPERTY->items + STATUS_REASON, AGENT_PLANNER_STATUS_REASON_ITEM_NAME, "Reason", "%s", "no tasks");
		indigo_init_text_item(AGENT_PLANNER_STATUS_PROPERTY->items + STATUS_PLAN, AGENT_PLANNER_STATUS_PLAN_ITEM_NAME, "Plan", "%s", "DIRTY");
		indigo_init_text_item(AGENT_PLANNER_STATUS_PROPERTY->items + STATUS_PLANNED_AT, AGENT_PLANNER_STATUS_PLANNED_AT_ITEM_NAME, "Planned at", "%s", "");
		indigo_init_text_item(AGENT_PLANNER_STATUS_PROPERTY->items + STATUS_NIGHT, AGENT_PLANNER_STATUS_NIGHT_ITEM_NAME, "Night", "%s", "");
		indigo_init_text_item(AGENT_PLANNER_STATUS_PROPERTY->items + STATUS_LAST_UNSAFE, AGENT_PLANNER_STATUS_LAST_UNSAFE_ITEM_NAME, "Last unsafe report", "%s", "");
		// -------------------------------------------------------------------------------- AGENT_PLANNER_TASK_PROGRESS
		AGENT_PLANNER_TASK_PROGRESS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_PLANNER_TASK_PROGRESS_PROPERTY_NAME, AGENT_MAIN_GROUP, "Task progress", INDIGO_OK_STATE, INDIGO_RO_PERM, 1);
		if (AGENT_PLANNER_TASK_PROGRESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_PLANNER_TASK_PROGRESS_ITEM, AGENT_PLANNER_TASK_PROGRESS_PROGRESS_ITEM_NAME, "Progress (%)", 0, 100, 1, 0);
		// -------------------------------------------------------------------------------- AGENT_PLANNER_SETTINGS
		AGENT_PLANNER_SETTINGS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_PLANNER_SETTINGS_PROPERTY_NAME, SETTINGS_GROUP, "Settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 13);
		if (AGENT_PLANNER_SETTINGS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_item *settings = AGENT_PLANNER_SETTINGS_PROPERTY->items;
		indigo_init_number_item(settings + 0, AGENT_PLANNER_SETTINGS_MIN_ALTITUDE_ITEM_NAME, "Minimum altitude (°)", 0, 90, 1, 20);
		indigo_init_number_item(settings + 1, AGENT_PLANNER_SETTINGS_MAX_ALTITUDE_ITEM_NAME, "Maximum altitude (°)", 0, 90, 1, 90);
		indigo_init_number_item(settings + 2, AGENT_PLANNER_SETTINGS_NIGHT_START_OFFSET_ITEM_NAME, "Night start offset (min)", -240, 240, 1, 0);
		indigo_init_number_item(settings + 3, AGENT_PLANNER_SETTINGS_NIGHT_END_OFFSET_ITEM_NAME, "Night end offset (min)", -240, 240, 1, 0);
		indigo_init_number_item(settings + 4, AGENT_PLANNER_SETTINGS_FLIP_PENALTY_ITEM_NAME, "Meridian flip penalty (min)", 0, 120, 1, 10);
		indigo_init_number_item(settings + 5, AGENT_PLANNER_SETTINGS_FRAME_OVERHEAD_ITEM_NAME, "Overhead per frame (s)", 0, 600, 1, 10);
		indigo_init_number_item(settings + 6, AGENT_PLANNER_SETTINGS_OPERATION_OVERHEAD_ITEM_NAME, "Overhead per operation (s)", 0, 3600, 1, 5);
		indigo_init_number_item(settings + 7, AGENT_PLANNER_SETTINGS_SAFE_DELAY_ITEM_NAME, "Safe delay (min)", 0, 1440, 1, 10);
		indigo_init_number_item(settings + 8, AGENT_PLANNER_SETTINGS_IDLE_DELAY_ITEM_NAME, "Idle delay (min)", 0, 1440, 1, 30);
		indigo_init_number_item(settings + 9, AGENT_PLANNER_SETTINGS_SLIP_TOLERANCE_ITEM_NAME, "Slip tolerance (min)", 0, 120, 1, 5);
		indigo_init_number_item(settings + 10, AGENT_PLANNER_SETTINGS_CHECK_INTERVAL_ITEM_NAME, "Check interval (s)", 1, 3600, 1, 30);
		indigo_init_number_item(settings + 11, AGENT_PLANNER_SETTINGS_START_TIMEOUT_ITEM_NAME, "Start timeout (s)", 5, 600, 1, 30);
		indigo_init_number_item(settings + 12, AGENT_PLANNER_SETTINGS_STOP_TIMEOUT_ITEM_NAME, "Stop timeout (s)", 1, 3600, 1, 60);
		// -------------------------------------------------------------------------------- AGENT_PLANNER_OPERATION_DURATIONS
		// one item per slow step type of estimate(), in the order of planner_slow_step (6.6)
		AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY_NAME, SETTINGS_GROUP, "Operation durations", INDIGO_OK_STATE, INDIGO_RW_PERM, PLANNER_SLOW_COUNT);
		if (AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		static const char *duration_labels[PLANNER_SLOW_COUNT] = { "Focus (s)", "Precise goto (s)", "Slew (s)", "Sync and center (s)", "Mount park (s)", "Mount home (s)", "Dome slew (s)", "Dome park (s)", "Dome open (s)", "Dome close (s)", "Guiding calibration (s)", "Cooler (s)", "Filter change (s)", "Rotator goto (s)" };
		static const double duration_defaults[PLANNER_SLOW_COUNT] = { 180, 150, 120, 30, 120, 120, 180, 180, 60, 60, 180, 300, 5, 60 };
		for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
			indigo_init_number_item(AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY->items + i, planner_slow_names[i], duration_labels[i], 0, 3600, 1, duration_defaults[i]);
		}
		DEVICE_PRIVATE_DATA->plan_dirty = true;
		DEVICE_PRIVATE_DATA->phase = "IDLE";
		// Q8: the time of the last unsafe report is not persisted; the attach counts as one while safety is monitored.
		DEVICE_PRIVATE_DATA->last_unsafe = planner_time();
		DEVICE_PRIVATE_DATA->safety = PLANNER_SAFETY_NOT_MONITORED;
		// --------------------------------------------------------------------------------
		CONNECTION_PROPERTY->hidden = true;
		// --------------------------------------------------------------------------------
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return agent_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (client != NULL && client == FILTER_DEVICE_CONTEXT->client) {
		return INDIGO_OK;
	}
	// Called only with the bus mutex held (indigo_enumerate_properties(), attach), see the locking rule.
	PROPERTY_LOCK;
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_START_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PAUSE_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_ABORT_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PROCESS_FEATURES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PLANNER_ADD_TASK_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PLANNER_TASKS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PLANNER_STATUS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PLANNER_TASK_PROGRESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PLANNER_SETTINGS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY);
	PROPERTY_UNLOCK;
	return indigo_filter_enumerate_properties(device, client, property);
}

static indigo_result agent_device_detach(indigo_device *device) {
	assert(device != NULL);
	stop_jobs(device);
	indigo_cancel_all_timers(device);
	indigo_result result = indigo_filter_device_detach(device);
	indigo_release_property(AGENT_START_PROCESS_PROPERTY);
	indigo_release_property(AGENT_PAUSE_PROCESS_PROPERTY);
	indigo_release_property(AGENT_ABORT_PROCESS_PROPERTY);
	indigo_release_property(AGENT_PROCESS_FEATURES_PROPERTY);
	indigo_release_property(AGENT_PLANNER_ADD_TASK_PROPERTY);
	indigo_release_property(AGENT_PLANNER_TASKS_PROPERTY);
	indigo_release_property(AGENT_PLANNER_STATUS_PROPERTY);
	indigo_release_property(AGENT_PLANNER_TASK_PROGRESS_PROPERTY);
	indigo_release_property(AGENT_PLANNER_SETTINGS_PROPERTY);
	indigo_release_property(AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY);
	planner_store_clear(&DEVICE_PRIVATE_DATA->store);
	clear_refused(device);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->property_mutex);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->job_mutex);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return result;
}

// The one-agent-per-role rule (2.3) and the freeze while a process runs (2.2).
static bool related_agents_refused(indigo_device *device, indigo_property *property) {
	indigo_property *list = FILTER_RELATED_AGENT_LIST_PROPERTY;
	if (FILTER_DEVICE_CONTEXT->running_process) {
		indigo_reject_change(device, list, "The related agents can't be changed while a process runs");
		return true;
	}
	int count[ROLE_COUNT] = { 0 };
	for (int i = 0; i < list->count; i++) {
		bool selected = list->items[i].sw.value;
		for (int j = 0; j < property->count; j++) {
			if (!strcmp(property->items[j].name, list->items[i].name)) {
				selected = property->items[j].sw.value;
				break;
			}
		}
		int role = agent_role(list->items[i].name);
		if (selected && role >= 0 && ++count[role] > 1) {
			indigo_reject_change(device, list, "Only one %s agent can be related", roles[role].role);
			return true;
		}
	}
	return false;
}

static indigo_result agent_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	// The bus mutex is held here, so taking the lock follows the locking rule; the queue may swap AGENT_PLANNER_TASKS.
	PROPERTY_LOCK;
	bool add_request = indigo_property_match_changeable(AGENT_PLANNER_ADD_TASK_PROPERTY, property);
	bool tasks_request = indigo_property_match_changeable(AGENT_PLANNER_TASKS_PROPERTY, property);
	bool features_request = indigo_property_match_changeable(AGENT_PROCESS_FEATURES_PROPERTY, property);
	bool settings_request = indigo_property_match_changeable(AGENT_PLANNER_SETTINGS_PROPERTY, property);
	bool durations_request = indigo_property_match_changeable(AGENT_PLANNER_OPERATION_DURATIONS_PROPERTY, property);
	bool start_request = indigo_property_match_changeable(AGENT_START_PROCESS_PROPERTY, property);
	bool abort_request = indigo_property_match_changeable(AGENT_ABORT_PROCESS_PROPERTY, property);
	bool pause_request = indigo_property_match_changeable(AGENT_PAUSE_PROCESS_PROPERTY, property);
	PROPERTY_UNLOCK;
	if (indigo_property_match(CONFIG_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CONFIG
		if (property->type == INDIGO_SWITCH_VECTOR && (indigo_switch_match(CONFIG_SAVE_ITEM, property) || indigo_switch_match(CONFIG_LOAD_ITEM, property) || indigo_switch_match(CONFIG_REMOVE_ITEM, property))) {
			if (indigo_switch_match(CONFIG_LOAD_ITEM, property) && CONFIG_PROPERTY->state != INDIGO_BUSY_STATE) {
				DEVICE_PRIVATE_DATA->load_queued = true;
				CONFIG_PROPERTY->state = INDIGO_BUSY_STATE;
			}
			queue_job(device, INDIGO_TASK_PRIORITY_TIME, config_handler, copy_request(property, false), release_request);
			return INDIGO_OK;
		}
	} else if (indigo_property_match(PROFILE_PROPERTY, property) && PROFILE_PROPERTY->hidden) {
		// -------------------------------------------------------------------------------- PROFILE
		queue_request(device, property, false, profile_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(FILTER_RELATED_AGENT_LIST_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- FILTER_RELATED_AGENT_LIST
		if (related_agents_refused(device, property)) {
			return INDIGO_OK;
		}
		// The bus thread only copies the name of a Scripting Agent the request deselects and hands it to the queue.
		indigo_property *list = FILTER_RELATED_AGENT_LIST_PROPERTY;
		for (int i = 0; i < list->count; i++) {
			if (list->items[i].sw.value && agent_role(list->items[i].name) == ROLE_SCRIPTING) {
				for (int j = 0; j < property->count; j++) {
					if (!strcmp(property->items[j].name, list->items[i].name) && !property->items[j].sw.value) {
						queue_job(device, INDIGO_TASK_PRIORITY_TIME, scripting_unbound_handler, indigo_safe_malloc_copy(strlen(list->items[i].name) + 1, list->items[i].name), free_data);
					}
				}
			}
		}
		indigo_result result = indigo_filter_change_property(device, client, property);
		queue_job(device, INDIGO_TASK_PRIORITY_TIME, binding_job, NULL, NULL);
		return result;
	} else if (add_request) {
		// -------------------------------------------------------------------------------- AGENT_PLANNER_ADD_TASK
		queue_request(device, property, planner_is_replay(client, CONFIG_PROPERTY->state == INDIGO_BUSY_STATE), add_task_handler);
		return INDIGO_OK;
	} else if (tasks_request) {
		// -------------------------------------------------------------------------------- AGENT_PLANNER_TASKS
		queue_request(device, property, false, tasks_handler);
		return INDIGO_OK;
	} else if (features_request) {
		// -------------------------------------------------------------------------------- AGENT_PROCESS_FEATURES
		queue_request(device, property, planner_is_replay(client, CONFIG_PROPERTY->state == INDIGO_BUSY_STATE), features_handler);
		return INDIGO_OK;
	} else if (settings_request) {
		// -------------------------------------------------------------------------------- AGENT_PLANNER_SETTINGS
		queue_request(device, property, planner_is_replay(client, CONFIG_PROPERTY->state == INDIGO_BUSY_STATE), settings_handler);
		return INDIGO_OK;
	} else if (durations_request) {
		// -------------------------------------------------------------------------------- AGENT_PLANNER_OPERATION_DURATIONS
		queue_request(device, property, planner_is_replay(client, CONFIG_PROPERTY->state == INDIGO_BUSY_STATE), operation_durations_handler);
		return INDIGO_OK;
	} else if (start_request) {
		// -------------------------------------------------------------------------------- AGENT_START_PROCESS
		// The request remembers the ABORT requests made before it, so an ABORT made after it aborts the process it starts,
		// even when the abort handler, queued with urgent priority, runs before the start handler.
		planner_request *request = copy_request(property, false);
		PROPERTY_LOCK;
		request->generation = DEVICE_PRIVATE_DATA->abort_generation;
		PROPERTY_UNLOCK;
		request->handler = start_handler;
		queue_job(device, INDIGO_TASK_PRIORITY_TIME, run_request, request, release_request);
		return INDIGO_OK;
	} else if (abort_request) {
		// -------------------------------------------------------------------------------- AGENT_ABORT_PROCESS
		// The planning computation runs on the queue and sees the raised generation between its steps (6.7).
		if (indigo_switch_match(AGENT_ABORT_PROCESS_ITEM, property)) {
			PROPERTY_LOCK;
			DEVICE_PRIVATE_DATA->abort_generation++;
			PROPERTY_UNLOCK;
		}
		planner_request *request = copy_request(property, false);
		request->handler = abort_handler;
		queue_job(device, INDIGO_TASK_PRIORITY_URGENT, run_request, request, release_request);
		return INDIGO_OK;
	} else if (pause_request) {
		// -------------------------------------------------------------------------------- AGENT_PAUSE_PROCESS
		planner_request *request = copy_request(property, false);
		request->handler = pause_handler;
		queue_job(device, INDIGO_TASK_PRIORITY_URGENT, run_request, request, release_request);
		return INDIGO_OK;
	}
	return indigo_filter_change_property(device, client, property);
}

// -------------------------------------------------------------------------------- INDIGO agent client implementation

// Related agents appear and disappear with their INFO property; the binding follows the related agent list.
static void schedule_binding(indigo_client *client, indigo_device *device, indigo_property *property) {
	if ((!*property->name || !strcmp(property->name, INFO_PROPERTY_NAME)) && agent_role(property->device) >= 0) {
		queue_job(FILTER_CLIENT_CONTEXT->device, INDIGO_TASK_PRIORITY_TIME, binding_job, NULL, NULL);
	}
}

// GEOGRAPHIC_COORDINATES of every agent of the Mount role is copied and handed to the queue, which uses the one of the
// related Mount Agent (2.8); a callback only copies data and enqueues work (2.2).
static void observe_site(indigo_client *client, indigo_property *property, bool deleted) {
	if (agent_role(property->device) != ROLE_MOUNT) {
		return;
	}
	if (deleted ? (*property->name && strcmp(property->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME)) : (strcmp(property->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME) || property->type != INDIGO_NUMBER_VECTOR)) {
		return;
	}
	site_report *report = indigo_safe_malloc(sizeof(site_report));
	INDIGO_COPY_NAME(report->device, property->device);
	report->deleted = deleted;
	for (int i = 0; i < property->count && !deleted; i++) {
		indigo_item *item = property->items + i;
		if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME)) {
			report->has_latitude = true;
			report->site.latitude = item->number.value;
		} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME)) {
			report->has_longitude = true;
			report->site.longitude = item->number.value;
		} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME)) {
			report->has_elevation = true;
			report->site.elevation = item->number.value;
		}
	}
	queue_job(FILTER_CLIENT_CONTEXT->device, INDIGO_TASK_PRIORITY_TIME, site_handler, report, free_data);
}

// MERIDIAN_FLIP of every agent of the Scripting role is copied and handed to the queue, which uses the one of the related
// Scripting Agent (2.4).
static void observe_flip(indigo_client *client, indigo_property *property, bool deleted) {
	if (agent_role(property->device) != ROLE_SCRIPTING) {
		return;
	}
	if (deleted ? (*property->name && strcmp(property->name, PLANNER_MERIDIAN_FLIP_PROPERTY_NAME)) : (strcmp(property->name, PLANNER_MERIDIAN_FLIP_PROPERTY_NAME) || property->type != INDIGO_NUMBER_VECTOR)) {
		return;
	}
	flip_report *report = indigo_safe_malloc(sizeof(flip_report));
	INDIGO_COPY_NAME(report->device, property->device);
	report->deleted = deleted;
	for (int i = 0; i < property->count && !deleted; i++) {
		indigo_item *item = property->items + i;
		if (!strcmp(item->name, "ENABLED")) {
			report->has_enabled = true;
			report->enabled = item->number.value != 0;
		} else if (!strcmp(item->name, "OFFSET")) {
			report->has_offset = true;
			report->offset = item->number.value;
		}
	}
	queue_job(FILTER_CLIENT_CONTEXT->device, INDIGO_TASK_PRIORITY_TIME, flip_handler, report, free_data);
}

// AGENT_AUX_SAFETY of every agent of the Auxiliary role, copied by a client callback (10).
typedef struct {
	char device[INDIGO_NAME_SIZE];
	bool deleted;
	indigo_property_state state;
	bool has_light;
	indigo_property_state light;
} safety_report;

// An agent that disappears loses its slot, so its safety is missing. When the slots are full, a new agent takes the slot
// of one that is not in use, so the Auxiliary Agent in use always keeps its slot, and an agent that is related later
// gets one, because the filter enumerates its properties when it is selected.
static void safety_handler(indigo_device *device, void *data) {
	safety_report *report = data;
	observed_safety *slot = safety_slot(device, report->device);
	for (int i = 0; i < SAFETY_SLOTS && slot == NULL && !report->deleted; i++) {
		if (!*DEVICE_PRIVATE_DATA->safeties[i].device) {
			slot = DEVICE_PRIVATE_DATA->safeties + i;
		}
	}
	for (int i = 0; i < SAFETY_SLOTS && slot == NULL && !report->deleted; i++) {
		const char *name = DEVICE_PRIVATE_DATA->safeties[i].device;
		if (strcmp(name, DEVICE_PRIVATE_DATA->safety_agent) && strcmp(name, DEVICE_PRIVATE_DATA->role_agent[ROLE_AUXILIARY])) {
			slot = DEVICE_PRIVATE_DATA->safeties + i;
		}
	}
	if (slot != NULL && strcmp(slot->device, report->device)) {
		memset(slot, 0, sizeof(observed_safety));
		INDIGO_COPY_NAME(slot->device, report->device);
	}
	if (slot != NULL) {
		if (report->deleted) {
			memset(slot, 0, sizeof(observed_safety));
		} else {
			slot->defined = true;
			slot->state = report->state;
			if (report->has_light) {
				slot->light = report->light;
			}
		}
		if (!strcmp(report->device, DEVICE_PRIVATE_DATA->safety_agent)) {
			safety_update(device);
			executor_event(device);
		}
	}
	indigo_safe_free(report);
}

// AGENT_AUX_SAFETY of every agent of the Auxiliary role is copied and handed to the queue, which uses the one of the
// related Auxiliary Agent; the callback touches no model state (2.2, 10).
static void observe_safety(indigo_client *client, indigo_property *property, bool deleted) {
	if (agent_role(property->device) != ROLE_AUXILIARY) {
		return;
	}
	if (deleted ? (*property->name && strcmp(property->name, PLANNER_AUX_SAFETY_PROPERTY_NAME)) : (strcmp(property->name, PLANNER_AUX_SAFETY_PROPERTY_NAME) || property->type != INDIGO_LIGHT_VECTOR)) {
		return;
	}
	safety_report *report = indigo_safe_malloc(sizeof(safety_report));
	INDIGO_COPY_NAME(report->device, property->device);
	report->deleted = deleted;
	report->state = property->state;
	for (int i = 0; i < property->count && !deleted; i++) {
		if (!strcmp(property->items[i].name, PLANNER_AUX_SAFETY_SAFE_ITEM_NAME)) {
			report->has_light = true;
			report->light = property->items[i].light.value;
		}
	}
	queue_job(FILTER_CLIENT_CONTEXT->device, INDIGO_TASK_PRIORITY_TIME, safety_handler, report, free_data);
}

// MOUNT_TRACK_RATE_OFFSET of an agent of the Mount role, copied by a client callback (8.4 of DESIGN.md).
typedef struct {
	bool deleted;
	observed_offset offset;
} offset_report;

// The slots follow the rule of site_handler().
static void offset_handler(indigo_device *device, void *data) {
	offset_report *report = data;
	observed_offset *slot = offset_slot(device, report->offset.device);
	for (int i = 0; i < OFFSET_SLOTS && slot == NULL && !report->deleted; i++) {
		if (!*DEVICE_PRIVATE_DATA->offsets[i].device) {
			slot = DEVICE_PRIVATE_DATA->offsets + i;
		}
	}
	if (slot != NULL) {
		if (report->deleted) {
			memset(slot, 0, sizeof(observed_offset));
		} else {
			*slot = report->offset;
		}
		if (!strcmp(report->offset.device, DEVICE_PRIVATE_DATA->clear_mount) && slot->state != INDIGO_BUSY_STATE && slot->state != INDIGO_ALERT_STATE) {
			DEVICE_PRIVATE_DATA->clear_sent = false;
		}
		if (!strcmp(report->offset.device, DEVICE_PRIVATE_DATA->clear_mount)) {
			clear_offset_step(device);
		}
	}
	indigo_safe_free(report);
}

static void observe_offset(indigo_client *client, indigo_property *property, bool deleted) {
	if (agent_role(property->device) != ROLE_MOUNT) {
		return;
	}
	if (deleted ? (*property->name && strcmp(property->name, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME)) : (strcmp(property->name, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME) || property->type != INDIGO_NUMBER_VECTOR)) {
		return;
	}
	offset_report *report = indigo_safe_malloc(sizeof(offset_report));
	report->deleted = deleted;
	INDIGO_COPY_NAME(report->offset.device, property->device);
	report->offset.state = property->state;
	for (int i = 0; i < property->count && !deleted; i++) {
		indigo_item *item = property->items + i;
		if (!strcmp(item->name, MOUNT_TRACK_RATE_OFFSET_RA_ITEM_NAME)) {
			report->offset.ra = item->number.value;
		} else if (!strcmp(item->name, MOUNT_TRACK_RATE_OFFSET_DEC_ITEM_NAME)) {
			report->offset.has_dec = true;
			report->offset.dec = item->number.value;
		}
	}
	queue_job(FILTER_CLIENT_CONTEXT->device, INDIGO_TASK_PRIORITY_TIME, offset_handler, report, free_data);
}

// The properties of the Scripting role and AGENT_START_PROCESS of the Imager, Guider, Solver and Mount roles that the
// executor observes (2.4) are copied and handed to the queue in arrival order; the callback touches no model state.
static void observe_remote(indigo_client *client, indigo_property *property, bool deleted, bool define) {
	int role = agent_role(property->device);
	if (role < 0 || role == ROLE_AUXILIARY) {
		return;
	}
	remote_kind kind;
	if (deleted && !*property->name) {
		kind = REMOTE_DEVICE;
	} else if (role == ROLE_SCRIPTING) {
		if (!strcmp(property->name, PLANNER_SEQUENCE_STATE_PROPERTY_NAME)) {
			kind = REMOTE_SEQUENCE_STATE;
		} else if (!strcmp(property->name, PLANNER_SEQUENCE_FAILURE_PROPERTY_NAME)) {
			kind = REMOTE_SEQUENCE_FAILURE;
		} else if (!strcmp(property->name, PLANNER_SEQUENCER_OWNER_PROPERTY_NAME)) {
			kind = REMOTE_OWNER;
		} else if (!strcmp(property->name, AGENT_ABORT_PROCESS_PROPERTY_NAME)) {
			kind = REMOTE_ABORT;
		} else if (!strcmp(property->name, PLANNER_DISPATCH_PROPERTY_NAME)) {
			kind = REMOTE_DISPATCH;
		} else {
			return;
		}
	} else if (!strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
		kind = REMOTE_PROCESS;
	} else {
		return;
	}
	remote_event *event = indigo_safe_malloc(sizeof(remote_event));
	event->kind = kind;
	INDIGO_COPY_NAME(event->device, property->device);
	event->deleted = deleted;
	event->define = define;
	event->state = property->state;
	for (int i = 0; i < property->count && !deleted && property->type == INDIGO_TEXT_VECTOR && event->count < REMOTE_ITEMS; i++) {
		INDIGO_COPY_NAME(event->names[event->count], property->items[i].name);
		planner_copy_value(event->values[event->count], sizeof(event->values[event->count]), indigo_get_text_item_value(property->items + i));
		event->count++;
	}
	queue_job(FILTER_CLIENT_CONTEXT->device, INDIGO_TASK_PRIORITY_TIME, remote_handler, event, free_data);
}

static indigo_result agent_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	indigo_result result = indigo_filter_define_property(client, device, property, message);
	observe_remote(client, property, false, true);
	schedule_binding(client, device, property);
	observe_site(client, property, false);
	observe_flip(client, property, false);
	observe_safety(client, property, false);
	observe_offset(client, property, false);
	return result;
}

static indigo_result agent_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	observe_remote(client, property, false, false);
	observe_site(client, property, false);
	observe_flip(client, property, false);
	observe_safety(client, property, false);
	observe_offset(client, property, false);
	return indigo_filter_update_property(client, device, property, message);
}

static indigo_result agent_delete_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	indigo_result result = indigo_filter_delete_property(client, device, property, message);
	observe_remote(client, property, true, false);
	schedule_binding(client, device, property);
	observe_site(client, property, true);
	observe_flip(client, property, true);
	observe_safety(client, property, true);
	observe_offset(client, property, true);
	return result;
}

// -------------------------------------------------------------------------------- Initialization

static planner_agent_private_data *private_data = NULL;

static indigo_device *agent_device = NULL;
static indigo_client *agent_client = NULL;

indigo_result indigo_agent_planner(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device agent_device_template = INDIGO_DEVICE_INITIALIZER(
		PLANNER_AGENT_NAME,
		agent_device_attach,
		agent_enumerate_properties,
		agent_change_property,
		NULL,
		agent_device_detach
	);
	static indigo_client agent_client_template = {
		PLANNER_AGENT_NAME, false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL,
		indigo_filter_client_attach,
		agent_define_property,
		agent_update_property,
		agent_delete_property,
		NULL,
		indigo_filter_client_detach
	};
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	SET_DRIVER_INFO(info, PLANNER_AGENT_NAME, __FUNCTION__, DRIVER_VERSION, false, last_action);
	if (action == last_action) {
		return INDIGO_OK;
	}
	switch (action) {
		case INDIGO_DRIVER_INIT:
			// the Scheduler Agent drives the same Scripting Agent sequencer, last_action stays SHUTDOWN so a later INIT is retried
			if (indigo_driver_initialized(CONFLICTING_DRIVER)) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s is loaded, %s cannot be loaded with it", CONFLICTING_DRIVER, DRIVER_NAME);
				return INDIGO_FAILED;
			}
			last_action = action;
			private_data = indigo_safe_malloc(sizeof(planner_agent_private_data));
			agent_device = indigo_safe_malloc_copy(sizeof(indigo_device), &agent_device_template);
			agent_device->private_data = private_data;
			indigo_attach_device(agent_device);
			agent_client = indigo_safe_malloc_copy(sizeof(indigo_client), &agent_client_template);
			agent_client->client_context = agent_device->device_context;
			indigo_attach_client(agent_client);
			break;
		case INDIGO_DRIVER_SHUTDOWN:
			last_action = action;
			// The handlers use the client, so they stop before it is detached. The client is freed only after the device
			// queue is deleted, so a delayed handler that a handler running during stop_jobs() queued never uses freed memory.
			if (agent_device != NULL) {
				stop_jobs(agent_device);
			}
			if (agent_client != NULL) {
				indigo_detach_client(agent_client);
			}
			if (agent_device != NULL) {
				indigo_detach_device(agent_device);
				free(agent_device);
				agent_device = NULL;
			}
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
