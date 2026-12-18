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

/** INDIGO Scheduler agent observation: the bus state seen by the client callbacks and the reducers that record it
 \file indigo_agent_scheduler_observe.h
 */

#ifndef agent_scheduler_observe_h
#define agent_scheduler_observe_h

#include <stdbool.h>
#include <pthread.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_script.h"
#include "indigo_agent_scheduler_conditions.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MERIDIAN_FLIP_PROPERTY		"MERIDIAN_FLIP"
#define SEQUENCER_OWNER_PROPERTY	"SEQUENCER_OWNER"
// the names of indigo_agent_auxiliary.h, defined here as for the other agents
#define AUX_SAFETY_PROPERTY				"AGENT_AUX_SAFETY"
#define AUX_SAFETY_SAFE_ITEM			"SAFE"
// the agents of one role listed by its selector
#define MAX_ROLE_AGENTS						16
// the takes and releases sent whose effect on SEQUENCER_OWNER is still to be matched
#define MAX_OWNER_SCRIPTS					32

#define AGENT_IMAGER_BUSY					0x01
#define AGENT_MOUNT_BUSY					0x02
#define AGENT_GUIDER_BUSY					0x04
#define AGENT_SOLVER_BUSY					0x08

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

// bus state observed by the client callbacks, guarded by its own mutex
typedef struct {
	pthread_mutex_t mutex;
	bool scripting_present;
	// incremented whenever the configured Scripting Agent appears, that is when its AGENT_SCRIPTING_RUN_SCRIPT is defined after it was not
	unsigned scripting_appearances;
	bool sequencer_present;
	// the token of the last load script, 0 once its result is read; library_missing is the appearance of the Scripting Agent that reported no embedded library, 0 for none
	int library_token;
	unsigned library_missing;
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
	// read at the run result: whether the wrapper refused the run because another sequence was running, whether the body started its own sequence, and the ends of sequences counted so far, which are not its own; Sequencer.js publishes the Busy of the body's sequence before the result and its end after it
	bool run_refused;
	bool run_started;
	unsigned run_finish_events;
	int estimate_token;
	bool estimate_received;
	bool estimate_ok;
	char estimate_message[INDIGO_VALUE_SIZE];
	bool estimate_counts;
	double estimate_values[ESTIMATE_VALUE_COUNT];
	bool site_known;
	double latitude, longitude, elevation;
	// MOUNT_TRACK_RATE_OFFSET of the Mount Agent, defined only while its mount supports a track rate offset; track_offset_dec is false for a mount with an RA offset only
	bool track_offset_defined;
	bool track_offset_dec;
	unsigned agents_busy;
	// CCD_LOCAL_MODE of the Imager Agent; imager_has_subdir is false for the camera of an older driver without SUBDIR
	bool imager_known;
	bool imager_has_subdir;
	char imager_dir[INDIGO_VALUE_SIZE];
	char imager_subdir[INDIGO_VALUE_SIZE];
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
	// AUX_CLOUD and AUX_WEATHER of the Auxiliary Agent: the transparency, the sky brightness and the seeing reported since the handler last took them, see scheduler_observe_take_conditions()
	scheduler_conditions_input conditions;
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

// the functions and data are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The default agent of each role, the prefix its name starts with (empty for the solver), and the noun used in messages.
 */
extern const char *role_defaults[ROLE_COUNT];
extern const char *role_nouns[ROLE_COUNT];

/** The name follows the naming convention of the role: the role's default name or, for the solver, the name of a plate solver agent, alone, followed by " #<n>" of an additional instance, then optionally by " @ host".
 */
extern bool role_matches(agent_role role, const char *name);

/** The name contains an ASCII control character.
 */
extern bool has_control_character(const char *name);

/** Removes the count oldest takes and releases still to be matched.
 */
extern void remove_owner_scripts(scheduler_observed *observed, int count);

/** Records a definition or an update of a property of another device; own_name is the scheduler's device name, which SEQUENCER_OWNER names while the scheduler owns the sequencer. Called by the client callbacks with observed->mutex locked; reads the property only.
 */
extern void scheduler_observe_property(scheduler_observed *observed, indigo_property *property, const char *own_name);

/** Copies the readings of the measured sky conditions to input and starts the next interval: the worst value is the current one again, and only a valid reading counts as reported. Called by the handler with observed->mutex locked.
 */
extern void scheduler_observe_take_conditions(scheduler_observed *observed, scheduler_conditions_input *input);

/** Records a deletion of a property of another device, of all its properties when the name is empty. Called by the client callback with observed->mutex locked; reads the property only.
 */
extern void scheduler_observe_delete(scheduler_observed *observed, indigo_property *property);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_observe_h */
