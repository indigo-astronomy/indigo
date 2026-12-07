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

/** INDIGO Scheduler agent sky conditions: AUX_CLOUD and AUX_WEATHER of the Auxiliary Agent reduced to the readings the measured constraints of the tasks compare, and the hold of their verdicts
 \file indigo_agent_scheduler_conditions.c
 */

#include <stdio.h>
#include <string.h>
#include <math.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigo_align.h>

#include "indigo_agent_scheduler_conditions.h"

// the transparency of AUX_CLOUD by level, and the level @transparency requires
static const char *reading_names[] = { "photometric", "clear", "cirrus", "overcast" };
static const char *requirement_names[] = { "photometric", "clear", "cirrus", "any" };

// a reading valid now or reported since the last pass is known; one that is not keeps its last value until it is older than stale_minutes
static bool update_reading(scheduler_reading *reading, const scheduler_reading_input *input, double stale_minutes, time_t now) {
	bool known = reading->known;
	double value = reading->value;
	if (input->valid || input->reported) {
		reading->known = true;
		reading->value = input->value;
		reading->worst = input->worst;
		reading->seen = now;
	} else {
		reading->worst = reading->value;
		if (reading->known && (double)(now - reading->seen) > stale_minutes * 60) {
			reading->known = false;
		}
	}
	return known != reading->known || (reading->known && value != reading->value);
}

bool scheduler_conditions_update(scheduler_conditions *conditions, const scheduler_conditions_input *input, double stale_minutes, time_t now) {
	bool changed = update_reading(&conditions->transparency, &input->transparency, stale_minutes, now);
	changed = update_reading(&conditions->sky, &input->sky, stale_minutes, now) || changed;
	changed = update_reading(&conditions->seeing, &input->seeing, stale_minutes, now) || changed;
	return changed;
}

bool scheduler_conditions_needed(const scheduler_header *header) {
	return header->transparency != SCHEDULER_TRANSPARENCY_ANY || header->has_sky || header->has_seeing;
}

static double reading_value(const scheduler_reading *reading, bool worst) {
	return worst ? reading->worst : reading->value;
}

bool scheduler_conditions_sky_ok(const scheduler_conditions *conditions, const scheduler_header *header, bool worst, char *reason, size_t size) {
	if (header->transparency != SCHEDULER_TRANSPARENCY_ANY) {
		// a missing transparency is assumed clear, never photometric
		int level = SCHEDULER_TRANSPARENCY_CLEAR;
		if (conditions->transparency.known) {
			level = (int)reading_value(&conditions->transparency, worst);
			level = level < SCHEDULER_TRANSPARENCY_PHOTOMETRIC ? SCHEDULER_TRANSPARENCY_PHOTOMETRIC : (level > SCHEDULER_TRANSPARENCY_ANY ? SCHEDULER_TRANSPARENCY_ANY : level);
		}
		if (level > (int)header->transparency) {
			if (conditions->transparency.known) {
				snprintf(reason, size, "transparency: %s, task requires %s", reading_names[level], requirement_names[header->transparency]);
			} else {
				snprintf(reason, size, "transparency: no data, assumed clear");
			}
			return false;
		}
	}
	if (header->has_sky && conditions->sky.known) {
		double sky = reading_value(&conditions->sky, worst);
		if (sky < header->min_sky) {
			snprintf(reason, size, "sky %.1f below %g mag/arcsec2", sky, header->min_sky);
			return false;
		}
	}
	return true;
}

bool scheduler_conditions_seeing_ok(const scheduler_conditions *conditions, const scheduler_header *header, double airmass, bool worst, char *reason, size_t size) {
	if (!header->has_seeing || !conditions->seeing.known) {
		return true;
	}
	double seeing = reading_value(&conditions->seeing, worst);
	if (airmass > 0) {
		seeing *= pow(airmass, SCHEDULER_SEEING_EXPONENT);
	}
	if (seeing > header->max_seeing) {
		snprintf(reason, size, "seeing %.1f\" above %g\"", seeing, header->max_seeing);
		return false;
	}
	return true;
}

double scheduler_conditions_airmass(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t t) {
	if (!header->has_target || target == NULL || !target->valid || !indigo_scheduler_sky_covers(sky, t, t) || target->start != sky->start) {
		return 0;
	}
	double position = (double)(t - sky->start) / SCHEDULER_GRID_STEP;
	int index = (int)position;
	double altitude = target->altitude[index];
	if (index + 1 < SCHEDULER_GRID_POINTS) {
		altitude += (target->altitude[index + 1] - altitude) * (position - index);
	}
	return altitude > 0 ? indigo_airmass(altitude) : 0;
}

double scheduler_conditions_seeing_airmass(const scheduler_conditions *conditions, const scheduler_header *header) {
	if (!header->has_seeing || !header->has_target || !conditions->seeing.known || conditions->seeing.value <= 0) {
		return 0;
	}
	return pow(header->max_seeing / conditions->seeing.value, 1 / SCHEDULER_SEEING_EXPONENT);
}

// the measured constraints with the current or the worst readings, the first failure as the reason
static bool constraints_ok(const scheduler_conditions *conditions, const scheduler_header *header, double airmass, bool worst, char *reason, size_t size) {
	return scheduler_conditions_sky_ok(conditions, header, worst, reason, size) && scheduler_conditions_seeing_ok(conditions, header, airmass, worst, reason, size);
}

bool scheduler_conditions_track_update(scheduler_conditions_track *track, const scheduler_conditions *conditions, const scheduler_header *header, double airmass, time_t now) {
	char reason[SCHEDULER_CONDITIONS_REASON_SIZE] = "";
	bool failing = track->failing;
	bool ok_now = constraints_ok(conditions, header, airmass, false, reason, sizeof(reason));
	char worst_reason[SCHEDULER_CONDITIONS_REASON_SIZE] = "";
	bool ok_worst = constraints_ok(conditions, header, airmass, true, worst_reason, sizeof(worst_reason));
	// a failure between two passes ends the passing time at now
	if (!ok_worst && !track->failing) {
		track->failing = true;
		track->since = now;
		snprintf(track->reason, sizeof(track->reason), "%s", worst_reason);
	}
	if (!ok_now) {
		if (!track->failing) {
			track->failing = true;
			track->since = now;
		}
		snprintf(track->reason, sizeof(track->reason), "%s", reason);
	} else if (track->failing) {
		track->failing = false;
		track->since = now;
		track->reason[0] = 0;
	}
	return failing != track->failing;
}

bool scheduler_conditions_met(const scheduler_conditions_track *track, double hold, time_t now, char *reason, size_t size) {
	if (track->failing) {
		snprintf(reason, size, "%s", track->reason);
		return false;
	}
	double remaining = track->since == 0 ? 0 : (double)track->since + hold - (double)now;
	if (remaining > 0) {
		snprintf(reason, size, "conditions hold %d min", (int)ceil(remaining / 60));
		return false;
	}
	return true;
}

int scheduler_conditions_settled(const scheduler_conditions_track *track, double hold, time_t now) {
	if (track->since != 0 && (double)(now - track->since) < hold) {
		return 0;
	}
	return track->failing ? -1 : 1;
}
