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
 \file indigo_agent_scheduler_observe.c
 */

#define DRIVER_NAME	"indigo_agent_scheduler"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>

#include <indigo/indigo_driver.h>

#include "indigo_agent_scheduler_observe.h"

const char *role_nouns[ROLE_COUNT] = { "scripting agent", "imager agent", "mount agent", "guider agent", "auxiliary agent", "solver agent" };

// today's fixed names, the defaults; the names of a role start with them, optionally followed by " @ host"
const char *role_defaults[ROLE_COUNT] = { "Scripting Agent", "Imager Agent", "Mount Agent", "Guider Agent", "Auxiliary Agent", "" };

static const char *solver_prefixes[] = { "Astrometry Agent", "Platesolver Agent", "ASTAP Agent" };

static const char *owner_item_names[OWNER_COUNT] = { "OWNER", "IMAGER", "MOUNT", "GUIDER", "SOLVER" };

// the levels of AUX_CLOUD, best first, in the order of scheduler_transparency
static const char *cloud_level_names[] = { AUX_CLOUD_PHOTOMETRIC_ITEM_NAME, AUX_CLOUD_CLEAR_ITEM_NAME, AUX_CLOUD_CLOUDY_ITEM_NAME, AUX_CLOUD_OVERCAST_ITEM_NAME };

// -------------------------------------------------------------------------------- Role names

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
bool role_matches(agent_role role, const char *name) {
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

bool has_control_character(const char *name) {
	for (const unsigned char *c = (const unsigned char *)name; *c; c++) {
		if (*c < 0x20 || *c == 0x7f) {
			return true;
		}
	}
	return false;
}

// -------------------------------------------------------------------------------- Reducers

// removes the oldest scripts; called with the mutex locked
void remove_owner_scripts(scheduler_observed *observed, int count) {
	observed->owner_script_count -= count;
	memmove(observed->owner_scripts, observed->owner_scripts + count, observed->owner_script_count);
	memmove(observed->owner_script_tokens, observed->owner_script_tokens + count, observed->owner_script_count * sizeof(int));
}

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

// a reading of the measured sky conditions: valid now or not, and the worst valid value since the handler took the readings; called with the mutex locked
static void observe_reading(scheduler_reading_input *reading, bool valid, double value, bool higher_is_worse) {
	reading->valid = valid;
	if (!valid) {
		return;
	}
	reading->worst = !reading->reported ? value : (higher_is_worse ? fmax(reading->worst, value) : fmin(reading->worst, value));
	reading->value = value;
	reading->reported = true;
}

// AUX_CLOUD: the worst level lit Ok, none while the property is Alert, which the Auxiliary Agent sets when its sources are stale or lost
static void observe_cloud(scheduler_observed *observed, indigo_property *property) {
	int level = -1;
	if (property->type == INDIGO_LIGHT_VECTOR && property->state != INDIGO_ALERT_STATE) {
		for (int i = 0; i < (int)(sizeof(cloud_level_names) / sizeof(cloud_level_names[0])); i++) {
			indigo_item *item = indigo_get_item(property, cloud_level_names[i]);
			if (item != NULL && item->light.value == INDIGO_OK_STATE) {
				level = i;
			}
		}
	}
	observe_reading(&observed->conditions.transparency, level >= 0, level, true);
}

// AUX_WEATHER: SKY_BRIGHTNESS and SEEING, none while the property is Alert, which the Auxiliary Agent sets when a value comes only from a stale source
static void observe_weather(scheduler_observed *observed, indigo_property *property) {
	bool valid = property->type == INDIGO_NUMBER_VECTOR && property->state != INDIGO_ALERT_STATE;
	indigo_item *sky = valid ? indigo_get_item(property, AUX_WEATHER_SKY_BRIGHTNESS_ITEM_NAME) : NULL;
	indigo_item *seeing = valid ? indigo_get_item(property, AUX_WEATHER_SEEING_ITEM_NAME) : NULL;
	observe_reading(&observed->conditions.sky, sky != NULL, sky ? sky->number.value : 0, false);
	observe_reading(&observed->conditions.seeing, seeing != NULL, seeing ? seeing->number.value : 0, true);
}

static void take_reading(scheduler_reading_input *reading, scheduler_reading_input *input) {
	*input = *reading;
	reading->reported = reading->valid;
	reading->worst = reading->value;
}

// the readings since the last pass, and the next interval starts with the current ones; called with the mutex locked
void scheduler_observe_take_conditions(scheduler_observed *observed, scheduler_conditions_input *input) {
	take_reading(&observed->conditions.transparency, &input->transparency);
	take_reading(&observed->conditions.sky, &input->sky);
	take_reading(&observed->conditions.seeing, &input->seeing);
}

// records a definition or an update of a property of another device; called with the mutex locked
void scheduler_observe_property(scheduler_observed *observed, indigo_property *property, const char *own_name) {
	if (!strcmp(property->name, INFO_PROPERTY_NAME)) {
		add_present_agent(observed, property->device);
	}
	if (!strcmp(property->device, observed->agents[ROLE_SCRIPTING])) {
		if (!strcmp(property->name, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME)) {
			if (!observed->scripting_present) {
				observed->scripting_appearances++;
			}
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
				if (observed->library_token != 0 && value == observed->library_token) {
					// a loaded library answers with SEQUENCE_STATE, only a Scripting Agent without the embedded one reports
					observed->library_token = 0;
					if (!ok) {
						observed->library_missing = observed->scripting_appearances;
					}
				} else if (value == observed->run_token) {
					observed->run_received = true;
					observed->run_ok = ok;
					INDIGO_COPY_VALUE(observed->run_message, text);
					// the wrapper refuses the run while a sequence runs, so after an ok or error result a Busy sequence is the body's own
					observed->run_refused = !strcmp(indigo_get_text_item_value(result), SCHEDULER_RESULT_BUSY);
					observed->run_started = ok || (!observed->run_refused && observed->sequence_state == INDIGO_BUSY_STATE);
					observed->run_finish_events = observed->finish_events;
				} else if (value == observed->estimate_token) {
					observed->estimate_received = true;
					observed->estimate_ok = ok;
					INDIGO_COPY_VALUE(observed->estimate_message, text);
				}
			}
		} else if (!strcmp(property->name, SCHEDULER_ESTIMATE_PROPERTY)) {
			indigo_item *token = indigo_get_item(property, "TOKEN");
			if (token && (int)token->number.value == observed->estimate_token) {
				for (int i = 0; i < ESTIMATE_VALUE_COUNT; i++) {
					indigo_item *item = indigo_get_item(property, estimate_value_names[i]);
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
			bool was_ours = !strcmp(observed->owner[OWNER_NAME], own_name);
			if (!was_ours && !strcmp(values[OWNER_NAME], own_name)) {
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
	} else if (!strcmp(property->device, observed->agents[ROLE_AUX]) && !strcmp(property->name, AUX_CLOUD_PROPERTY_NAME)) {
		observe_cloud(observed, property);
	} else if (!strcmp(property->device, observed->agents[ROLE_AUX]) && !strcmp(property->name, AUX_WEATHER_PROPERTY_NAME)) {
		observe_weather(observed, property);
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
	} else if (!strcmp(property->device, observed->agents[ROLE_MOUNT]) && !strcmp(property->name, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME)) {
		observed->track_offset_defined = property->type == INDIGO_NUMBER_VECTOR && indigo_get_item(property, MOUNT_TRACK_RATE_OFFSET_RA_ITEM_NAME) != NULL;
		observed->track_offset_dec = observed->track_offset_defined && indigo_get_item(property, MOUNT_TRACK_RATE_OFFSET_DEC_ITEM_NAME) != NULL;
	}
	if (!strcmp(property->device, observed->agents[ROLE_IMAGER]) && !strcmp(property->name, CCD_LOCAL_MODE_PROPERTY_NAME)) {
		indigo_item *dir = indigo_get_item(property, CCD_LOCAL_MODE_DIR_ITEM_NAME);
		indigo_item *object = indigo_get_item(property, CCD_LOCAL_MODE_OBJECT_ITEM_NAME);
		indigo_item *subdir = indigo_get_item(property, CCD_LOCAL_MODE_SUBDIR_ITEM_NAME);
		if (dir && object) {
			INDIGO_COPY_VALUE(observed->imager_dir, indigo_get_text_item_value(dir));
			INDIGO_COPY_VALUE(observed->imager_object, indigo_get_text_item_value(object));
			INDIGO_COPY_VALUE(observed->imager_subdir, subdir ? indigo_get_text_item_value(subdir) : "");
			observed->imager_has_subdir = subdir != NULL;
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
}

// records the deletion of a property of another device, of all its properties when the name is empty; called with the mutex locked
void scheduler_observe_delete(scheduler_observed *observed, indigo_property *property) {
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
	} else if (!strcmp(property->device, observed->agents[ROLE_MOUNT])) {
		if (*property->name == 0 || !strcmp(property->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME)) {
			observed->site_known = false;
		}
		if (*property->name == 0 || !strcmp(property->name, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME)) {
			observed->track_offset_defined = observed->track_offset_dec = false;
		}
	} else if (!strcmp(property->device, observed->agents[ROLE_AUX])) {
		if (*property->name == 0 || !strcmp(property->name, AUX_SAFETY_PROPERTY)) {
			observed->safety_defined = false;
			observed->safety_light = INDIGO_IDLE_STATE;
		}
		// a deleted reading is missing; the scheduler keeps its last value until it is stale
		if (*property->name == 0 || !strcmp(property->name, AUX_CLOUD_PROPERTY_NAME)) {
			observed->conditions.transparency.valid = false;
		}
		if (*property->name == 0 || !strcmp(property->name, AUX_WEATHER_PROPERTY_NAME)) {
			observed->conditions.sky.valid = false;
			observed->conditions.seeing.valid = false;
		}
	}
	if (!strcmp(property->device, observed->agents[ROLE_IMAGER]) && (*property->name == 0 || !strcmp(property->name, CCD_LOCAL_MODE_PROPERTY_NAME))) {
		observed->imager_known = false;
	}
	if (*property->name == 0 || !strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
		observed->agents_busy &= ~agent_busy_bit(observed, property->device);
	}
}
