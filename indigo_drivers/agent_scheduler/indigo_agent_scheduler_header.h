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

/** INDIGO Scheduler agent task header parser
 \file indigo_agent_scheduler_header.h
 */

#ifndef agent_scheduler_header_h
#define agent_scheduler_header_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include <indigo/indigocat/indigocat_orbit.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCHEDULER_TASK_NAME_SIZE	41
#define SCHEDULER_FITS_TEXT_SIZE	57
// the folder of a run below the data base folder, "<project>/<name>" at most
#define SCHEDULER_RUN_FOLDER_SIZE	(SCHEDULER_FITS_TEXT_SIZE + SCHEDULER_TASK_NAME_SIZE)
#define SCHEDULER_TASK_TEXT_LIMIT	16384
#define SCHEDULER_DEFAULT_DURATION	60
// the largest @motion rate in arcsec/s, the range of MOUNT_TRACK_RATE_OFFSET
#define SCHEDULER_MAX_MOTION_RATE	3600
// the elements of @orbit are reported stale this many days from the planning time
#define SCHEDULER_ORBIT_STALE_DAYS	120

typedef enum {
	SCHEDULER_PRIORITY_LOW = 0,
	SCHEDULER_PRIORITY_NORMAL,
	SCHEDULER_PRIORITY_HIGH,
	SCHEDULER_PRIORITY_URGENT,
	SCHEDULER_PRIORITY_HOOK
} scheduler_priority_class;

// the target of a task, the TARGET_TYPE column of the views: none, @target (with or without @motion) or @orbit
typedef enum {
	SCHEDULER_TARGET_NONE = 0,
	SCHEDULER_TARGET_RADEC,
	SCHEDULER_TARGET_ORBIT
} scheduler_target_type;

typedef enum {
	SCHEDULER_TWILIGHT_NONE = 0,
	SCHEDULER_TWILIGHT_CIVIL,
	SCHEDULER_TWILIGHT_NAUTICAL,
	SCHEDULER_TWILIGHT_ASTRONOMICAL
} scheduler_twilight;

// the transparency levels, best first: the worst level @transparency accepts, ANY accepting every level, and the level of AUX_CLOUD, where ANY is OVERCAST
typedef enum {
	SCHEDULER_TRANSPARENCY_PHOTOMETRIC = 0,
	SCHEDULER_TRANSPARENCY_CLEAR,
	SCHEDULER_TRANSPARENCY_CIRRUS,
	SCHEDULER_TRANSPARENCY_ANY
} scheduler_transparency;

// what a missed cadence window of @repeat ... tolerance does: the series continues as if the run had started at the latest start, starts again from run 1, or the task fails
typedef enum {
	SCHEDULER_MISSED_CONTINUE = 0,
	SCHEDULER_MISSED_RESTART,
	SCHEDULER_MISSED_FAIL
} scheduler_missed;

// the largest @repeat ... tolerance in minutes, as the largest pause of @repeat ... every
#define SCHEDULER_MAX_TOLERANCE	100000

typedef enum {
	SCHEDULER_WINDOW_NONE = 0,
	SCHEDULER_WINDOW_ABSOLUTE,
	SCHEDULER_WINDOW_NIGHTLY
} scheduler_window_kind;

typedef struct {
	char name[SCHEDULER_TASK_NAME_SIZE];
	scheduler_priority_class priority_class;
	int level;
	bool has_target;
	double ra, dec;
	// @motion: the ephemeris rates of a moving target as the header writes them, ra_rate the on-sky rate dRA*cos(dec) and dec_rate dDEC, in arcsec per rate_unit, the set_object_motion() unit "s", "min" or "h"
	bool has_motion;
	double ra_rate, dec_rate;
	char rate_unit[4];
	// @orbit: the prepared heliocentric orbit of a comet or an asteroid, its position is computed for every time; has_target is set and ra, dec stay 0
	bool has_orbit;
	indigocat_orbit_s orbit;
	bool has_min_altitude;
	double min_altitude;
	bool has_max_airmass;
	double max_airmass;
	bool has_ha;
	double ha_from, ha_to;
	bool has_moon;
	double moon_separation;
	double moon_width;
	bool has_illumination;
	double max_illumination;
	scheduler_twilight twilight;
	scheduler_window_kind window_kind;
	bool has_window_start, has_window_end;
	time_t window_start, window_end;
	int window_start_minute, window_end_minute;
	bool has_duration;
	int duration;
	int repeat;
	int repeat_every;
	// @repeat ... tolerance: the next run of the series starts within [end + repeat_every, end + repeat_every + repeat_tolerance] minutes of the end of the previous one, has_tolerance false keeps the pause a minimum only
	bool has_tolerance;
	int repeat_tolerance;
	scheduler_missed repeat_missed;
	int retry;
	int retry_after;
	bool preempted_fail;
	bool enabled;
	// @folder: a name forces the data folder of the task, none disables it, both unset leave it to the settings
	bool folder_none;
	char folder[SCHEDULER_TASK_NAME_SIZE];
	// @observer, @pi and @project: the values of the OBSERVER, PI_NAME and PROPID FITS headers, empty when the task does not set them
	char observer[SCHEDULER_FITS_TEXT_SIZE];
	char pi[SCHEDULER_FITS_TEXT_SIZE];
	char project[SCHEDULER_FITS_TEXT_SIZE];
	// the measured sky conditions: @transparency (clear by default), @sky > mag/arcsec2, @seeing < arcsec at the target and @conditions abort
	scheduler_transparency transparency;
	bool has_sky;
	double min_sky;
	bool has_seeing;
	double max_seeing;
	bool conditions_abort;
	// @defaults yes or no: whether a run of the task gets the task defaults, has_defaults false when the key is omitted
	bool has_defaults;
	bool defaults;
} scheduler_header;

/** Parse and validate the header of a task text. On success fills header, stores the offset of the body and returns true. On failure writes a message naming the line to error and returns false.
 */
extern bool indigo_scheduler_parse_header(const char *text, scheduler_header *header, size_t *body_offset, char *error, size_t error_size);

/** Whether the elements of the @orbit of the header are more than SCHEDULER_ORBIT_STALE_DAYS from the time t; days is set to the whole number of days between them. False for a header without @orbit or elements without an epoch.
 */
extern bool indigo_scheduler_orbit_stale(const scheduler_header *header, time_t t, int *days);

/** Whether the runs of the task form a cadence: @repeat with more than one run and a tolerance.
 */
extern bool indigo_scheduler_header_cadence(const scheduler_header *header);

/** Return the effective duration of the task in minutes.
 */
extern int indigo_scheduler_header_duration(const scheduler_header *header);

/** Whether a run of the task gets the task defaults by its @defaults key: yes or no as written, yes when omitted. Hooks and the task named as the task defaults never get them, which the caller decides.
 */
extern bool indigo_scheduler_header_defaults(const scheduler_header *header);

/** Return the type of the target of the header.
 */
extern scheduler_target_type indigo_scheduler_header_target_type(const scheduler_header *header);

/** Return the name of the target type as written in the views: "-", "radec" or "orbit".
 */
extern const char *indigo_scheduler_target_type_name(scheduler_target_type type);

/** Return the name of the priority class.
 */
extern const char *indigo_scheduler_priority_name(scheduler_priority_class priority_class);

/** Write the folder of a run below the data base folder to folder: "<project>/<name>", "<project>" or "<name>", each level sanitized as a folder name. The name is the @folder value, or for a task with per_task the task name; @folder none gives no folder, and a hook gets the name only from @folder. With per_project the @project value of the header adds the project level, a header without @project has none. Return false when the run gets no folder or it does not fit in size.
 */
extern bool indigo_scheduler_run_folder(const scheduler_header *header, bool hook, bool per_task, bool per_project, char *folder, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_header_h */
