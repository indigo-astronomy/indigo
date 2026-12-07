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
 \file indigo_agent_scheduler_conditions.h
 */

#ifndef agent_scheduler_conditions_h
#define agent_scheduler_conditions_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_sky.h"

#ifdef __cplusplus
extern "C" {
#endif

// the zenith seeing is scaled to the target as SEEING x airmass^SCHEDULER_SEEING_EXPONENT
#define SCHEDULER_SEEING_EXPONENT				0.6
#define SCHEDULER_CONDITIONS_REASON_SIZE	128

/** One reading as the observation recorded it since the last pass: whether the property reports a valid value now, whether a valid value was reported since the last pass (also one that has become invalid since), the latest valid value and the worst valid value since the last pass, the current one included.
 */
typedef struct {
	bool valid;
	bool reported;
	double value;
	double worst;
} scheduler_reading_input;

/** The readings of AUX_CLOUD and AUX_WEATHER as observed: the transparency as a scheduler_transparency level (SCHEDULER_TRANSPARENCY_ANY for OVERCAST), the sky brightness in mag/arcsec2 and the zenith seeing in arcseconds.
 */
typedef struct {
	scheduler_reading_input transparency;
	scheduler_reading_input sky;
	scheduler_reading_input seeing;
} scheduler_conditions_input;

/** One reading as the scheduler counts it: known while it is valid and up to CONDITIONS_STALE after the last pass at which it was valid (seen), with the last valid value and the worst value since the previous pass.
 */
typedef struct {
	bool known;
	double value;
	double worst;
	time_t seen;
} scheduler_reading;

typedef struct {
	scheduler_reading transparency;
	scheduler_reading sky;
	scheduler_reading seeing;
} scheduler_conditions;

/** The verdict of the measured constraints of one task over the passes: failing or passing since a time, 0 when it has passed since before the first observation, the reason of the failure, and the verdict the last plan was made with.
 */
typedef struct {
	bool failing;
	time_t since;
	char reason[SCHEDULER_CONDITIONS_REASON_SIZE];
	bool planned_failing;
} scheduler_conditions_track;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** Takes the readings observed since the last pass at now: a reading that is valid or was reported is known with its value, one that is not stays known with its last value until stale_minutes after the last pass at which it was valid. Returns true when a reading became known or missing or changed its value.
 */
extern bool scheduler_conditions_update(scheduler_conditions *conditions, const scheduler_conditions_input *input, double stale_minutes, time_t now);

/** The task has a measured constraint: @transparency other than any, @sky or @seeing.
 */
extern bool scheduler_conditions_needed(const scheduler_header *header);

/** The transparency and the sky brightness, which do not depend on the target: true when they meet @transparency and @sky, with the current readings or with the worst ones since the previous pass; otherwise writes the reason. A missing transparency counts as clear, a missing sky brightness passes.
 */
extern bool scheduler_conditions_sky_ok(const scheduler_conditions *conditions, const scheduler_header *header, bool worst, char *reason, size_t size);

/** The seeing scaled to airmass, the zenith value as it is for airmass 0 (no target, or its airmass not known): true when it meets @seeing or the seeing is missing; otherwise writes the reason.
 */
extern bool scheduler_conditions_seeing_ok(const scheduler_conditions *conditions, const scheduler_header *header, double airmass, bool worst, char *reason, size_t size);

/** The airmass of the target of a task at t, from the altitude interpolated on the target grid; 0 without a target, outside the grid or below the horizon.
 */
extern double scheduler_conditions_airmass(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t t);

/** The largest airmass at which the current zenith seeing meets @seeing of a task with @target, 0 for no limit (no @seeing, no seeing reading, no target); a value below 1 fails at every altitude.
 */
extern double scheduler_conditions_seeing_airmass(const scheduler_conditions *conditions, const scheduler_header *header);

/** Evaluates the measured constraints of a task at now with the airmass of its target then and updates its track: a failure of the worst readings since the previous pass is a failure at now, the current readings decide from now on, so a failure shorter than a pass restarts the hold. Returns true when the track changed between failing and passing.
 */
extern bool scheduler_conditions_track_update(scheduler_conditions_track *track, const scheduler_conditions *conditions, const scheduler_header *header, double airmass, time_t now);

/** The measured constraints count as met at now: they pass and have passed for hold seconds. Otherwise writes the reason, the failure or "conditions hold <n> min".
 */
extern bool scheduler_conditions_met(const scheduler_conditions_track *track, double hold, time_t now, char *reason, size_t size);

/** The verdict at now once it has lasted hold seconds: 1 passing, -1 failing, 0 while it has lasted less.
 */
extern int scheduler_conditions_settled(const scheduler_conditions_track *track, double hold, time_t now);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_conditions_h */
