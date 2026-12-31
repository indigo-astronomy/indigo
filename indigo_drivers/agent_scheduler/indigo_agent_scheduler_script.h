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

/** INDIGO Scheduler agent scripting protocol: the scripts sent to the Scripting Agent and the reading of an estimate
 \file indigo_agent_scheduler_script.h
 */

#ifndef agent_scheduler_script_h
#define agent_scheduler_script_h

#include <stdbool.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_header.h"

#ifdef __cplusplus
extern "C" {
#endif

// the group of the scheduling properties of the agent and of the properties the scripts define on the Scripting Agent
#define SCHEDULER_GROUP						"Scheduler"
#define SCHEDULER_RESULT_PROPERTY	"SCHEDULER_RESULT"
// the RESULT of a run the wrapper refused because another sequence was running; the body was not evaluated
#define SCHEDULER_RESULT_BUSY			"busy"
// the MESSAGE of an ok RESULT of a run or a validation of the task defaults when the Sequencer.js of the Scripting Agent has no prepend_defaults(): the run went on without the defaults
#define SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED	"defaults unsupported"
#define SCHEDULER_ESTIMATE_PROPERTY	"SCHEDULER_ESTIMATE"

/** What a wrapper script needs to know of a task.
 */
typedef struct {
	const char *name;
	const char *text;
	bool has_target;
	double ra;
	double dec;
	int run;
	// @motion as the header writes it, ra_rate is dRA*cos(dec), both in arcsec per rate_unit, the set_object_motion() unit "s", "min" or "h"
	bool has_motion;
	double ra_rate;
	double dec_rate;
	const char *rate_unit;
	// the text of the task defaults put in front of the body's sequence, NULL for none
	const char *defaults;
} scheduler_script_task;

/** The items of SCHEDULER_ESTIMATE after TOKEN, in the order of estimate_result()'s values; the counts of the slow steps follow from ESTIMATE_SLOW_FIRST in the order of the items of AGENT_SCHEDULER_OPERATION_DURATIONS.
 */
typedef enum {
	ESTIMATE_SUPPORTED = 0,
	ESTIMATE_EXPOSURE,
	ESTIMATE_FRAMES,
	ESTIMATE_OPERATIONS,
	ESTIMATE_WAITS,
	ESTIMATE_UNKNOWN,
	ESTIMATE_FOCUS,
	ESTIMATE_PRECISE_GOTO,
	ESTIMATE_SLEW,
	ESTIMATE_SYNC_CENTER,
	ESTIMATE_PARK,
	ESTIMATE_HOME,
	ESTIMATE_DOME_SLEW,
	ESTIMATE_DOME_PARK,
	ESTIMATE_DOME_OPEN,
	ESTIMATE_DOME_CLOSE,
	ESTIMATE_CALIBRATE_GUIDING,
	ESTIMATE_COOLER,
	ESTIMATE_FILTER_CHANGE,
	ESTIMATE_ROTATOR_GOTO,
	ESTIMATE_VALUE_COUNT
} estimate_value;

#define ESTIMATE_SLOW_FIRST	ESTIMATE_FOCUS
#define ESTIMATE_SLOW_COUNT	(ESTIMATE_VALUE_COUNT - ESTIMATE_SLOW_FIRST)

/** What an estimate answer means for the task.
 */
typedef enum {
	ESTIMATE_NONE = 0,
	ESTIMATE_DURATION,
	ESTIMATE_SCRIPT_ERROR
} estimate_outcome;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The names of the items of SCHEDULER_ESTIMATE after TOKEN, indexed by estimate_value; the slow step counts are named like the items of AGENT_SCHEDULER_OPERATION_DURATIONS and like the keys of estimate().slow.
 */
extern const char *estimate_value_names[ESTIMATE_VALUE_COUNT];

/** JSON string literal of text with the quotes, ES5 safe (U+2028 and U+2029 escaped); the result is allocated.
 */
extern char *json_string(const char *text);

/** The " @ host" suffix of a device name, empty for a local one.
 */
extern const char *host_suffix(const char *name);

/** The name of an agent as the Scripting Agent named scripting knows it: the " @ host" suffix of the Scripting Agent's own host is stripped, other names stay as they are; result has INDIGO_NAME_SIZE bytes.
 */
extern void scripting_view(const char *scripting, const char *name, char *result);

/** The script that runs a task or, in estimation mode, only builds its sequence and reports the counts of estimate(); scripting_agent is the configured Scripting Agent, the result is allocated. With task->defaults a run evaluates the defaults first with start() patched to capture their sequence, and the body's start() puts them in front of its sequence through prepend_defaults(), see SCHEDULER.md "Task defaults"; a Sequencer.js without prepend_defaults() runs the body without them and the ok result says SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED. An estimate ignores task->defaults: the steps the defaults allow take no estimated time.
 */
extern char *wrapper_script(const char *scripting_agent, const scheduler_script_task *task, int token, bool estimate);

/** The target of a task with @orbit for a run or an estimate starting at now: ra (hours) and dec the astrometric J2000 position, topocentric at the site when site_known, geocentric otherwise, and ra_rate (dRA*cos(dec)) and dec_rate its on-sky rates in arcsec/h with rate_unit "h". The rates are clamped to SCHEDULER_MAX_MOTION_RATE arcsec/s; returns true when they had to be clamped.
 */
extern bool scheduler_orbit_script_target(const scheduler_header *header, time_t now, bool site_known, double latitude, double longitude, double elevation, scheduler_script_task *task);

/** The script that validates the task defaults: it evaluates text, named name, with start() patched to capture its sequence and reports under the token in SCHEDULER_RESULT RESULT "ok" when check_defaults() accepts it, "error" with the reason otherwise, and "ok" with MESSAGE SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED when Sequencer.js has no prepend_defaults(); the result is allocated.
 */
extern char *defaults_script(const char *scripting_agent, const char *name, const char *text, int token);

/** The script that takes the sequencer for the scheduler name with the configured agents and reports the token; the result is allocated.
 */
extern char *take_script(const char *scripting_agent, const char *name, const char *imager, const char *mount, const char *guider, const char *solver, int token);

/** The script that releases the sequencer of the scheduler name and reports the token; the result is allocated.
 */
extern char *release_script(const char *scripting_agent, const char *name, int token);

/** The script that loads the Sequencer.js embedded in the Scripting Agent (indigo_sequencer_source) or, when it has none, reports RESULT "error" with the token; the result is allocated.
 */
extern char *load_script(const char *scripting_agent, int token);

/** The outcome of an estimate: a script error when the result says so, a duration in seconds, clamped to 0 .. MAX_DURATION, when the counts are supported, known and finite, and no estimate otherwise, also when no result came. The duration is exposure + frames * frame_overhead + the sum of each slow step count times its duration of durations (in the order from ESTIMATE_SLOW_FIRST) + operations * operation_overhead + waits.
 */
extern estimate_outcome estimate_result(bool received, bool ok, bool counted, const double values[ESTIMATE_VALUE_COUNT], double frame_overhead, double operation_overhead, const double durations[ESTIMATE_SLOW_COUNT], int *duration);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_script_h */
