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

/** INDIGO Planner agent, internal types and the planner_* module API
 \file indigo_agent_planner_internal.h
 */

#ifndef agent_planner_internal_h
#define agent_planner_internal_h

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigocat/indigocat_orbit.h>

#ifdef __cplusplus
extern "C" {
#endif

// -------------------------------------------------------------------------------- Limits

#define PLANNER_UUID_SIZE								37
#define PLANNER_MAX_TASKS								128
#define PLANNER_MAX_TASK_TEXT						16384
#define PLANNER_MAX_NAME_LENGTH					127
#define PLANNER_DEFAULT_DURATION				3600.0
#define PLANNER_MAX_ORBIT_LENGTH				511				// the limit of indigocat_orbit_parse_mpc()
#define PLANNER_ORBIT_MAX_AGE						120.0			// days from the epoch of the elements of an @orbit without a message
#define PLANNER_MAX_RATE								3600.0		// arcsec/s, the range of MOUNT_TRACK_RATE_OFFSET
#define PLANNER_TRIGGER_COUNT						9
// The XML parser reads a text value into a buffer of 512 KiB and cuts a longer one (BUFFER_SIZE in
// indigo_libs/indigo_xml.c:49; entities are decoded before the buffer, so the limit counts the unescaped text). A task is
// saved as one replayed ADD (13.1), so its stored form is written only up to PLANNER_STORED_TASK_LIMIT, and a replayed
// text longer than that was cut by the parser (13.2). The margin keeps a cut text above the limit also after the parser
// trims trailing white space.
#define PLANNER_CONFIG_VALUE_LIMIT			524288
#define PLANNER_STORED_TASK_LIMIT				(PLANNER_CONFIG_VALUE_LIMIT - 1024)

// -------------------------------------------------------------------------------- Properties of other agents (2.1)

#define PLANNER_AUX_SAFETY_PROPERTY_NAME					"AGENT_AUX_SAFETY"
#define PLANNER_AUX_SAFETY_SAFE_ITEM_NAME					"SAFE"
#define PLANNER_SEQUENCE_STATE_PROPERTY_NAME			"SEQUENCE_STATE"
#define PLANNER_SEQUENCE_FAILURE_PROPERTY_NAME		"SEQUENCE_FAILURE"
#define PLANNER_SEQUENCER_OWNER_PROPERTY_NAME			"SEQUENCER_OWNER"
#define PLANNER_MERIDIAN_FLIP_PROPERTY_NAME				"MERIDIAN_FLIP"
#define PLANNER_RUN_SCRIPT_PROPERTY_NAME					"AGENT_SCRIPTING_RUN_SCRIPT"
#define PLANNER_DISPATCH_PROPERTY_NAME						"AGENT_PLANNER_DISPATCH"

// -------------------------------------------------------------------------------- Model (4.1)

typedef enum {
	PLANNER_ORDINARY = 0,
	PLANNER_URGENT,
	PLANNER_HOOK
} planner_task_kind;

typedef enum {
	PLANNER_UNPLANNED = 0,
	PLANNER_PLANNED,
	PLANNER_RUNNING,
	PLANNER_SUCCEEDED,
	PLANNER_FAILED
} planner_execution_state;

// FAILED records only
typedef enum {
	PLANNER_NONE = 0,
	PLANNER_FINAL,
	PLANNER_RETRIED,
	PLANNER_PENDING,
	PLANNER_EXPIRED,
	PLANNER_CANCELLED									// by ABORT_TASK: counts towards N and is never retried
} planner_disposition;

typedef enum {
	PLANNER_ESTIMATE_NONE = 0,				// no estimate of the current body, one is requested
	PLANNER_ESTIMATE_KNOWN,						// the estimated duration of the body is known
	PLANNER_ESTIMATE_UNKNOWN,					// the body has steps of unknown length
	PLANNER_ESTIMATE_SCRIPT_ERROR,		// the body throws during the estimate
	PLANNER_ESTIMATE_FAILED						// the environment failed (timeout, no embedded library), not persisted
} planner_estimate_state;

// The slow steps that estimate() counts per type in its slow object, in the order of the items of AGENT_PLANNER_OPERATION_DURATIONS (6.6).
typedef enum {
	PLANNER_SLOW_FOCUS = 0,
	PLANNER_SLOW_PRECISE_GOTO,
	PLANNER_SLOW_SLEW,
	PLANNER_SLOW_SYNC_CENTER,
	PLANNER_SLOW_PARK,
	PLANNER_SLOW_HOME,
	PLANNER_SLOW_DOME_SLEW,
	PLANNER_SLOW_DOME_PARK,
	PLANNER_SLOW_DOME_OPEN,
	PLANNER_SLOW_DOME_CLOSE,
	PLANNER_SLOW_CALIBRATE_GUIDING,
	PLANNER_SLOW_COOLER,
	PLANNER_SLOW_FILTER_CHANGE,
	PLANNER_SLOW_ROTATOR_GOTO,
	PLANNER_SLOW_COUNT
} planner_slow_step;

// The names of the slow step types: the keys of estimate().slow, the items of AGENT_PLANNER_DISPATCH and of AGENT_PLANNER_OPERATION_DURATIONS.
extern const char *planner_slow_names[PLANNER_SLOW_COUNT];

typedef enum {
	PLANNER_TWILIGHT_NONE = 0,
	PLANNER_TWILIGHT_CIVIL,
	PLANNER_TWILIGHT_NAUTICAL,
	PLANNER_TWILIGHT_ASTRONOMICAL,
	PLANNER_TWILIGHT_DEGREES
} planner_twilight;

typedef enum {
	PLANNER_INTERRUPT_AFTER_CURRENT = 0,
	PLANNER_INTERRUPT_ABORT_CURRENT
} planner_interrupt;

// Trigger order is the canonical order of the @trigger line (3.2).
typedef enum {
	PLANNER_TRIGGER_STARTUP = 0,
	PLANNER_TRIGGER_SHUTDOWN,
	PLANNER_TRIGGER_NIGHT_START,
	PLANNER_TRIGGER_NIGHT_END,
	PLANNER_TRIGGER_IDLE,
	PLANNER_TRIGGER_RESUME,
	PLANNER_TRIGGER_UNSAFE,
	PLANNER_TRIGGER_SAFE,
	PLANNER_TRIGGER_DEFAULTS		// not an event: the body goes in front of ordinary and urgent runs (11.3 of DESIGN.md)
} planner_trigger;

typedef enum {
	PLANNER_DURATION_SET = 0,
	PLANNER_DURATION_MEASURED,
	PLANNER_DURATION_ESTIMATED,
	PLANNER_DURATION_DEFAULT
} planner_duration_source;

typedef enum {
	PLANNER_PARSE_CLIENT = 0,	// ADD and edit: read-only lines skipped, @record and @estimate rejected
	PLANNER_PARSE_STORE				// configuration replay only: every key accepted
} planner_parse_mode;

// Times are UTC time_t; 0 means none ("-" in the text form).
typedef struct {
	char uuid[PLANNER_UUID_SIZE];
	planner_execution_state state;
	planner_disposition disposition;
	time_t timestamp;		// 3.4: planned start, actual start, completion or last return, depending on the state
	time_t start, end;	// start and end of the planned or actual run
	time_t latest;			// latest admissible start while PLANNED
	time_t started;			// first actual start
	time_t returned;		// time of the last return to UNPLANNED
	bool flip;					// the planned or running run is expected to flip
	bool has_position;		// @position: predicted for the planned start, then the one supplied to the script
	double ra, dec;				// J2000, hours and degrees
	int returns;				// returns to UNPLANNED
	double ran;					// run length of a SUCCEEDED record without the time it was paused, seconds
	time_t pause_start;	// while a RUNNING record is paused, the start of the pause, otherwise 0; not stored
	time_t paused;			// seconds a RUNNING record was paused before pause_start; not stored
	uint32_t body;			// hash of the body the record ran or was planned with
	char description[INDIGO_VALUE_SIZE];	// reason without the disposition prefix and the return count
} planner_execution;

typedef struct {
	char uuid[PLANNER_UUID_SIZE];
	char name[INDIGO_NAME_SIZE];
	planner_task_kind kind;
	bool enabled;
	int priority;
	int executions;
	int retry;
	double spacing;				// minutes between the starts of consecutive executions
	double retry_after;		// minutes after the latest retried failure
	double duration_set;	// seconds, 0 when @duration is not set
	bool has_target;
	double ra, dec;				// J2000, hours and degrees
	bool has_motion;			// with has_target only
	double ra_rate, dec_rate;	// dRA*cos(Dec) and dDec in arcsec per rate_unit
	char rate_unit[4];		// "s", "min" or "h", as Sequence.set_object_motion() takes it
	bool has_orbit;				// excludes has_target and has_motion
	indigocat_orbit_s orbit;
	char orbit_text[PLANNER_MAX_ORBIT_LENGTH + 1];	// the value of @orbit as written
	bool orbit_reported;	// the message about old elements was sent; not stored
	bool has_altitude, has_altitude_max;
	double altitude_min, altitude_max;
	bool has_airmass;
	double airmass;
	bool has_hour_angle;
	double hour_angle_from, hour_angle_to;
	bool has_moon_separation, has_moon_width;
	double moon_separation, moon_width;
	bool has_moon_illumination;
	double moon_illumination;
	planner_twilight twilight;
	double twilight_altitude;	// PLANNER_TWILIGHT_DEGREES only
	bool window_nightly;
	bool has_window_start, has_window_end;
	time_t window_start, window_end;
	int nightly_start, nightly_end;	// minutes after UTC midnight
	planner_interrupt interrupt;
	bool defaults;				// ordinary and urgent: the runs start from the task defaults (11.3 of DESIGN.md)
	bool has_trigger;
	unsigned trigger_mask;	// 1 << planner_trigger
	time_t created;
	time_t last_event_time;
	char last_event[INDIGO_VALUE_SIZE];
	uint32_t body_hash;
	planner_estimate_state estimate_state;
	uint32_t estimate_body;
	double estimate;			// seconds, from the counts and the current overheads
	double estimate_exposure, estimate_frames, estimate_operations, estimate_waits;	// the counts of a known estimate
	double estimate_slow[PLANNER_SLOW_COUNT];	// the counts of the slow steps of a known estimate, by planner_slow_step
	char estimate_message[INDIGO_VALUE_SIZE];
	char reason[INDIGO_VALUE_SIZE];	// derived by the last planning run or check (6.8), "-" without one
	char *body;
	planner_execution *execution;
	int execution_count, execution_allocated;
	int task_line, kind_line;	// lines of @task and @kind in the parsed text, 0 when absent
	bool not_saved;						// the last save left the task out, its stored form exceeds PLANNER_STORED_TASK_LIMIT
} planner_task;

// The position and the motion of a task for its script and its record.
typedef struct {
	bool valid;													// the task has @target or @orbit
	double ra, dec;											// J2000, hours and degrees; topocentric for an orbit, as the header has it for @target
	bool has_rates;											// @motion or @orbit
	double ra_rate, dec_rate;						// dRA*cos(Dec) and dDec in arcsec per rate_unit
	const char *rate_unit;							// "s", "min" or "h"
} planner_position;

// Counts of an ordinary or urgent task (4.2).
typedef struct {
	int succeeded;		// S
	int counting_failed;	// C
	int planned;			// P
	int running;			// R
	int unplanned;		// recorded UNPLANNED
	int outstanding;	// O
	int derived;			// D
	int retried;			// FAILED records with disposition retried
} planner_counts;

typedef struct {
	planner_task *task[PLANNER_MAX_TASKS];
	int count;
} planner_store;

// Result flags of planner_task_edit().
#define PLANNER_EDIT_PLAN_AFFECTING			0x01
#define PLANNER_EDIT_BODY_CHANGED				0x02
#define PLANNER_EDIT_ESTIMATE_REQUESTED	0x04

// -------------------------------------------------------------------------------- Identity, hashing and timestamps

extern void planner_new_uuid(char *uuid);
extern bool planner_parse_uuid(const char *text, char *uuid);
extern uint32_t planner_hash(const char *text);
extern bool planner_parse_timestamp(const char *text, time_t *time);
extern void planner_format_timestamp(time_t time, char *buffer, size_t size);

// -------------------------------------------------------------------------------- Task lifecycle, parser and serializer (3)

extern planner_task *planner_task_new(void);
extern void planner_task_free(planner_task *task);
extern bool planner_task_parse(const char *text, planner_parse_mode mode, planner_task *task, char *error, size_t error_size);
extern char *planner_task_serialize(const planner_task *task, bool store);
extern void planner_copy_text(char *target, const char *source);
extern void planner_copy_value(char *target, size_t size, const char *source);

// -------------------------------------------------------------------------------- Derived counts, state, duration and reason (4.2, 4.4, 6.6, 6.8)

extern void planner_task_counts(const planner_task *task, planner_counts *counts);
extern planner_execution_state planner_task_state(const planner_task *task);
extern double planner_task_duration(const planner_task *task, planner_duration_source *source);
extern void planner_task_reason(const planner_task *task, char *buffer, size_t size);
extern bool planner_task_is_running(const planner_task *task);
extern void planner_execution_set_position(planner_execution *execution, const planner_position *position);
extern bool planner_task_has_position(const planner_task *task);
extern bool planner_record_has_data(const planner_execution *execution);
extern const char *planner_state_text(planner_execution_state state);

// -------------------------------------------------------------------------------- Record transitions (4.2-4.8)

extern planner_execution *planner_task_add_execution(planner_task *task, planner_execution_state state);
extern void planner_task_remove_execution(planner_task *task, int index);
extern void planner_task_withdraw(planner_task *task, int index);
extern void planner_task_withdraw_surplus(planner_task *task);
extern void planner_task_fail(planner_task *task, int index, const char *reason, time_t now, bool window_can_host);
extern void planner_task_abort_by_user(planner_task *task, int index, time_t now);
extern void planner_task_cancel(planner_task *task, int index, time_t now);
extern void planner_task_settle_pending(planner_task *task, bool window_can_host);
extern bool planner_task_window_expired(const planner_task *task, time_t now);
extern bool planner_task_apply_expiry(planner_task *task, time_t now);
extern unsigned planner_task_edit(planner_task *task, planner_task *edited, time_t now);

// -------------------------------------------------------------------------------- Task store

extern planner_task *planner_store_find(const planner_store *store, const char *uuid);
extern bool planner_store_insert(planner_store *store, planner_task *task);
extern void planner_store_remove(planner_store *store, planner_task *task);
extern void planner_store_clear(planner_store *store);
extern bool planner_store_uuid_used(const planner_store *store, const char *uuid);

// -------------------------------------------------------------------------------- Configuration replay (11.1)

extern bool planner_is_replay(const indigo_client *client, bool config_busy);

// -------------------------------------------------------------------------------- Sky: ephemeris, nights, constraints, reachability (6.2, 6.3, 4.7)

// The sky module is pure computation: no bus calls and no shared mutable state. All times are UTC time_t.

#define PLANNER_SKY_STEP								60					// grid and scan step, seconds
#define PLANNER_SKY_DAY									86400				// seconds
#define PLANNER_SKY_ORBIT_STEP					3600				// step of the positions of an orbit interpolated by a track, seconds
#define PLANNER_SKY_CIVIL								-6.0				// Sun altitudes, degrees
#define PLANNER_SKY_NAUTICAL						-12.0
#define PLANNER_SKY_ASTRONOMICAL				-18.0
#define PLANNER_SKY_SUNRISE							-0.833			// Sun altitude of the sunrise that can end the horizon
#define PLANNER_SKY_SYNODIC_MONTH				29.53				// days
#define PLANNER_SKY_MAX_NIGHT_OFFSET		240					// minutes, the range of NIGHT_START_OFFSET and NIGHT_END_OFFSET

typedef struct {
	double latitude;		// degrees, north-positive
	double longitude;		// degrees, east-positive
	double elevation;		// metres
} planner_site;

// The values of AGENT_PLANNER_SETTINGS and AGENT_PROCESS_FEATURES the sky module uses.
typedef struct {
	double min_altitude, max_altitude;							// MIN_ALTITUDE, MAX_ALTITUDE, degrees
	double night_limit;															// Sun altitude of the night item (PLANNER_SKY_CIVIL, _NAUTICAL or _ASTRONOMICAL)
	double night_start_offset, night_end_offset;		// NIGHT_START_OFFSET, NIGHT_END_OFFSET, minutes, negative is earlier
} planner_sky_settings;

// Sun and Moon at one instant, of date (6.3).
typedef struct {
	time_t time;
	double lst;													// local mean sidereal time, hours
	double sun_ra, sun_dec;							// hours, degrees
	double sun_altitude;								// degrees
	double moon_ra, moon_dec;						// hours, degrees
	double moon_altitude;								// degrees, geocentric
	double elongation;									// psi, degrees 0..180
	double illumination;								// (1 - cos psi) / 2, 0..1
	double moon_age;										// A, days from full moon, 29.53 * (180 - psi) / 360
} planner_sky_state;

// The hourly positions of the Earth and of the site from start on, common to every orbit computed on them. Without points
// it is empty, and a position is computed with an Earth of its own.
typedef struct {
	planner_site site;
	time_t start;
	int count;
	cartesian_coords_s *earth;					// heliocentric, J2000 equatorial, AU
	cartesian_coords_s *observer;				// the site, geocentric, J2000 equatorial, AU
} planner_sky_ephemeris;

// The target of a task in coordinates of date. A fixed @target is precessed once from J2000; the position of an @orbit is
// that of the time it was prepared for, and its culminations are the extremes over the time given then.
typedef struct {
	bool valid;													// the task has @target or @orbit
	double ra, dec;											// of date, hours and degrees
	double transit_altitude;						// the highest upper culmination, 90 - |latitude - dec|, degrees
	double lower_altitude;							// the lowest lower culmination, |latitude + dec| - 90, degrees
} planner_sky_target;

// The target at one instant.
typedef struct {
	double altitude, azimuth;						// degrees
	double airmass;
	double hour_angle;									// LST - RA normalized to (-12, 12], hours
	double moon_separation;							// degrees
} planner_sky_sample;

// The checks of a point or a run, in the order of the reasons of 6.8.
typedef enum {
	PLANNER_SKY_OK = 0,
	PLANNER_SKY_HORIZON,								// the run does not lie in the horizon
	PLANNER_SKY_WINDOW_NOT_OPEN,				// window not open yet
	PLANNER_SKY_WINDOW_ENDS,						// window ends before the run can finish
	PLANNER_SKY_OUTSIDE_NIGHTLY_WINDOW,	// outside of the nightly window
	PLANNER_SKY_SUN_ABOVE,							// sun above <limit>
	PLANNER_SKY_BELOW_HORIZON,					// target below the horizon
	PLANNER_SKY_BELOW_ALTITUDE,					// target below the altitude limit
	PLANNER_SKY_ABOVE_ALTITUDE,					// target above the altitude limit
	PLANNER_SKY_AIRMASS,								// airmass too high
	PLANNER_SKY_HOUR_ANGLE,							// hour angle out of range
	PLANNER_SKY_MOON_SEPARATION,				// too close to the moon
	PLANNER_SKY_MOON_ILLUMINATION				// moon too bright
} planner_sky_check;

// The planner's night: the Sun below the night limit, shifted by the offsets (6.2).
typedef struct {
	bool found;													// a night contains the reference time or starts within 24 h after it
	time_t start, end;									// with the offsets
	bool open_start;										// the Sun was below the limit from the start of the scan, start is the scan start
	bool open_end;											// the Sun stays below the limit until the end of the scan, end is the scan end
} planner_night;

typedef struct {
	time_t start, end;									// [t0, horizon end]
	planner_night night;								// the current or coming night
	time_t sunrise;											// the next sunrise after t0, 0 when none was found
	bool no_night;											// no night starts within 24 h: the horizon is 24 h and the night hooks do not run
	bool polar_night;										// the night does not end within 24 h: the horizon ends at t0 + 24 h
} planner_horizon;

// Sun and Moon states at g_k = start + 60 k, computed once (6.3).
typedef struct {
	planner_site site;
	time_t start;
	int count;
	planner_sky_state *state;
	time_t horizon_end;									// the end of the time whose culminations count for the quality of an orbit
	planner_sky_ephemeris ephemeris;		// made by planner_sky_grid_orbits() for the orbits of a planning run
} planner_sky_grid;

// A task on a grid: its target samples and the point check of each grid point.
typedef struct {
	const planner_sky_grid *grid;
	const planner_task *task;
	planner_sky_settings settings;
	planner_sky_target target;
	double *orbit_ra, *orbit_dec;				// @orbit: hourly positions of date from the grid start, NULL otherwise
	int orbit_count;
	planner_sky_sample *sample;					// NULL without @target and @orbit
	unsigned char *check;								// planner_sky_check of each grid point
} planner_sky_track;

// A maximal interval of a track in which the point check passes at every second from start to end (6.3).
typedef struct {
	time_t start, end;
} planner_sky_span;

extern void planner_sky_state_at(const planner_site *site, time_t time, planner_sky_state *state);
extern double planner_sky_sun_altitude(const planner_site *site, time_t time);
extern double planner_sky_moon_limit(double separation, bool has_width, double width, double moon_age);
extern bool planner_sky_twilight_limit(const planner_task *task, double *limit);
extern void planner_sky_target_prepare(const planner_task *task, const planner_site *site, time_t time, planner_sky_target *target);
extern void planner_sky_orbit_prepare(const planner_task *task, const planner_sky_ephemeris *ephemeris, time_t end, planner_sky_target *target);
extern void planner_sky_position(const planner_task *task, const planner_site *site, time_t time, bool rates, planner_position *position);
extern void planner_sky_ephemeris_cover(planner_sky_ephemeris *ephemeris, const planner_site *site, time_t start, time_t end);
extern void planner_sky_ephemeris_free(planner_sky_ephemeris *ephemeris);
extern void planner_sky_sample_at(const planner_site *site, const planner_sky_target *target, const planner_sky_state *state, planner_sky_sample *sample);
extern bool planner_sky_in_nightly_window(const planner_task *task, time_t time);
extern planner_sky_check planner_sky_check_point(const planner_task *task, const planner_sky_settings *settings, const planner_sky_state *state, const planner_sky_sample *sample);
extern void planner_sky_check_text(planner_sky_check check, const planner_task *task, time_t horizon_end, bool later, char *buffer, size_t size);
extern bool planner_sky_reachable(const planner_task *task, const planner_sky_target *target, const planner_sky_settings *settings, double latitude, char *reason, size_t size);
extern bool planner_sky_find_night(const planner_site *site, const planner_sky_settings *settings, time_t time, planner_night *night);
extern bool planner_sky_same_night(const planner_night *night, time_t start, time_t end);
extern void planner_sky_horizon(const planner_site *site, const planner_sky_settings *settings, time_t t0, planner_horizon *horizon);
extern planner_sky_grid *planner_sky_grid_new(const planner_site *site, time_t start, time_t end);
extern void planner_sky_grid_orbits(planner_sky_grid *grid);
extern void planner_sky_grid_free(planner_sky_grid *grid);
extern planner_sky_track *planner_sky_track_new(const planner_sky_grid *grid, const planner_task *task, const planner_sky_settings *settings);
extern void planner_sky_track_position(const planner_sky_track *track, time_t time, double *ra, double *dec);
extern void planner_sky_track_free(planner_sky_track *track);
extern planner_sky_check planner_sky_check_run(const planner_sky_track *track, time_t start, time_t end, time_t horizon_end, bool *later);
extern time_t planner_sky_latest_start(const planner_sky_track *track, time_t start, time_t duration, time_t horizon_end);
extern double planner_sky_quality(const planner_sky_track *track, time_t start, time_t end);
extern int planner_sky_track_spans(const planner_sky_track *track, time_t horizon_end, planner_sky_span **spans);

// -------------------------------------------------------------------------------- Planning (6)

// Planning runs on the device queue and works on the task store directly. It touches only ordinary and urgent tasks,
// never the bus, and depends on nothing but its arguments: the same store, settings and t0 give the same plan.

#define PLANNER_ESTIMATE_WAIT						10.0				// seconds a planning run waits for one pending estimate (6.1, 6.6)
#define PLANNER_ALTITUDE_BUDGET					20000000L		// evaluated starts of one ALTITUDE search at most (6.5)
#define PLANNER_SIDEREAL_RATE						1.0027379		// sidereal hours per solar hour (6.3)

// The inputs of a planning run besides the tasks and t0 (6.1).
typedef struct {
	planner_site site;
	planner_sky_settings sky;
	bool optimize_altitude;								// OPTIMIZE_ALTITUDE: the ALTITUDE strategy instead of COMPACT (6.5)
	bool meridian_flip;										// MERIDIAN_FLIP.ENABLED of the related Scripting Agent, false without the property (6.3)
	double meridian_offset;								// MERIDIAN_FLIP.OFFSET, hours, negative before the meridian
	double flip_penalty;									// FLIP_PENALTY, minutes
	bool keep_planned;										// nothing but time changed since the last plan: ALTITUDE keeps the PLANNED times still feasible (6.5)
	long budget;													// evaluated starts of the ALTITUDE search, 0 is PLANNER_ALTITUDE_BUDGET
	bool executing;												// the run plans for EXECUTE_PLAN, whose executor runs the NIGHT_START hooks (9.2)
	time_t night_start_done;							// EXECUTE_PLAN: start of the night whose NIGHT_START occurrence has begun, 0 for none
	time_t night_done_end;								// EXECUTE_PLAN: its end; a night overlapping [night_start_done, night_done_end) is that night
	time_t resume_lead;										// EXECUTE_PLAN in standby: seconds the RESUME hooks take before the first execution, 0 for none (9.2)
	time_t progress_end;									// keep_planned after a run ended off its planned end: that planned end, 0 for none (6.5, 6.9)
	time_t shift_limit;										// keep_planned: seconds a kept start may move later to follow the run before it (6.5)
} planner_plan_settings;

// Checked between placement steps; true stops the run, which then restores every record it changed (6.7).
typedef bool (*planner_plan_abort)(void *context);

typedef struct {
	bool aborted;													// the run was aborted and the store is as it was before the run
	int placed;														// executions with a planned start after the run
	int requested;												// executions the enabled ordinary tasks needed planned (P + O before the run)
	planner_horizon horizon;
	bool records_removed;									// a record was deleted, so the status is published before the tasks (5.1)
	char reserved_urgent[PLANNER_UUID_SIZE];	// the urgent task forecast to run first, empty without one (6.1)
	time_t reserved_start, reserved_end;	// and its forecast run
	long evaluations;											// feasibility evaluations of the COMPACT placement, the work the run did (6.7)
	long altitude_evaluations;						// starts evaluated by the ALTITUDE search, at most its budget
	bool budget_exhausted;								// the ALTITUDE search stopped at its budget
	bool altitude_used;										// the ALTITUDE plan was committed, not the COMPACT plan (6.5 fallback)
	bool kept;														// the ALTITUDE plan started from the kept PLANNED times (6.5 stability)
	long long compact_value;							// J of the COMPACT plan, in millionths (ALTITUDE only)
	long long plan_value;									// J of the committed plan, in millionths (ALTITUDE only)
	char **messages;											// agent messages, for example when a task becomes unreachable
	int message_count;
} planner_plan_result;

// The meridian flip of a run (6.3): whether a run that starts at the hour angle ha_start (hours) and lasts duration seconds
// flips, and its loss in hours, the penalty plus the pause before the meridian under a negative offset. Hour angles and
// offsets are compared in millionths of an hour.
extern bool planner_plan_flip(double ha_start, double duration, double offset, double penalty, double *loss);
extern bool planner_plan_is_candidate(const planner_task *task);
extern bool planner_plan_estimate_pending(const planner_task *task);
extern time_t planner_plan_earliest(const planner_task *task, time_t t0);
extern bool planner_plan(planner_store *store, const planner_plan_settings *settings, time_t t0, planner_plan_abort aborted, void *context, planner_plan_result *result);
extern void planner_plan_result_free(planner_plan_result *result);

// -------------------------------------------------------------------------------- Clock (2.8, test seam)

// The UTC clock of the agent. It is the host clock unless a test points planner_test_clock at its own clock, which places
// the agent at any time of day and date (nights, windows, missed windows, slip). It is a test seam, not a property.
extern time_t (*planner_test_clock)(void);
extern time_t planner_time(void);

// -------------------------------------------------------------------------------- Scripting protocol (2.5, 2.6, 7.11)

// The scripts are pure text; sending them and reading AGENT_PLANNER_DISPATCH is the job of the agent's queue.

#define PLANNER_RUN_SCRIPT_ITEM_NAME							"SCRIPT"
#define PLANNER_SCRIPTING_DEVICE_NAME							"Scripting Agent"	// the Scripting Agent in its own namespace
#define PLANNER_RESULT_NO_LIBRARY									"The Scripting Agent has no embedded Sequencer library"
#define PLANNER_RESULT_ANOTHER_SEQUENCE						"Another sequence is running"
#define PLANNER_RESULT_NO_SEQUENCE								"The task did not start a sequence"
#define PLANNER_RESULT_OWNED_BY										"The sequencer is owned by "
#define PLANNER_RESULT_SCRIPT_ERROR								"Script error: "
#define PLANNER_RESULT_DEFAULTS										"Defaults: "
#define PLANNER_WARNING_DEFAULTS_INVALID					"Defaults: invalid: "	// the verdict of a run, one line in front of its other warning
#define PLANNER_TOKEN_PREPARE											"prepare:"
#define PLANNER_TOKEN_ESTIMATE										"estimate:"

// The items of AGENT_PLANNER_DISPATCH as the agent last saw them; an update carries only the changed items, so they are
// merged into this copy (2.6).
typedef struct {
	bool defined;
	char owner[INDIGO_NAME_SIZE];
	char token[INDIGO_VALUE_SIZE];
	char run[INDIGO_VALUE_SIZE];					// the run whose sequence the sequencer ran at the last answer, also of an estimate
	char kind[INDIGO_NAME_SIZE];
	char result[INDIGO_VALUE_SIZE];
	char warning[INDIGO_VALUE_SIZE];
	char exposure[INDIGO_NAME_SIZE];
	char frames[INDIGO_NAME_SIZE];
	char operations[INDIGO_NAME_SIZE];
	char waits[INDIGO_NAME_SIZE];
	char unknown[INDIGO_NAME_SIZE];
	char supported[INDIGO_NAME_SIZE];
	char slow[PLANNER_SLOW_COUNT][INDIGO_NAME_SIZE];
} planner_dispatch;

extern char *planner_script_json(const char *text);
extern char *planner_script_run(const planner_task *task, int index, const char *owner, const char *token, const char *defaults, const planner_position *position);
extern char *planner_script_prepare(const char *owner, const char *token, const char *imager, const char *mount, const char *guider, const char *solver);
extern char *planner_script_clear_offset(const char *owner, const char *mount, bool has_dec);
extern char *planner_script_release(const char *owner);
extern void planner_dispatch_set(planner_dispatch *dispatch, const char *item, const char *value);
extern bool planner_dispatch_runs(const planner_dispatch *dispatch, const char *owner, const char *uuid);

// -------------------------------------------------------------------------------- Estimation (6.6)

typedef enum {
	PLANNER_ESTIMATED = 0,								// known counts: the formula's duration
	PLANNER_ESTIMATED_UNKNOWN,						// steps of unknown length: the default duration
	PLANNER_ESTIMATED_SCRIPT_ERROR,				// the body throws or starts no sequence: the task is not planned
	PLANNER_ESTIMATED_ENVIRONMENT					// no embedded library or no estimate(): retried when a Scripting Agent appears
} planner_estimate_result;

extern bool planner_estimate_needed(const planner_task *task);
extern void planner_estimate_token(const planner_task *task, char *token, size_t size);
extern planner_estimate_result planner_estimate_apply(planner_task *task, const planner_dispatch *dispatch, double frame_overhead, double operation_overhead, const double durations[PLANNER_SLOW_COUNT]);
extern bool planner_estimate_overheads(planner_task *task, double frame_overhead, double operation_overhead, const double durations[PLANNER_SLOW_COUNT]);
extern void planner_estimate_fail(planner_task *task, const char *reason);
extern int planner_estimate_retry_environment(planner_store *store);

// -------------------------------------------------------------------------------- Executor record transitions (7.3-7.5, 11.3)

// Why the planner aborted a running sequence, recorded before the abort is requested (7.4, 7.8).
typedef enum {
	PLANNER_CAUSE_NONE = 0,
	PLANNER_CAUSE_USER,
	PLANNER_CAUSE_URGENT,
	PLANNER_CAUSE_UNSAFE,
	PLANNER_CAUSE_CANCEL
} planner_cause;

typedef enum {
	PLANNER_OUTCOME_SUCCEEDED = 0,				// SEQUENCE_STATE OK
	PLANNER_OUTCOME_FAILED,								// a failure with its message, or a sequence that failed without one: retry rules
	PLANNER_OUTCOME_EXTERNAL,							// aborted by another client: retry rules, and the executor pauses (Q4)
	PLANNER_OUTCOME_INTERRUPTED,					// a confirmed urgent or unsafe interruption: UNPLANNED, no retry consumed
	PLANNER_OUTCOME_KEPT									// a user ABORT or ABORT_TASK already recorded the outcome
} planner_outcome;

#define PLANNER_RUN_END_TOLERANCE				10					// seconds a run may end away from its planned end without making the plan dirty (6.5, 6.9)

extern int planner_exec_find(const planner_store *store, const char *uuid, planner_task **task);
extern int planner_exec_earliest(const planner_store *store, planner_task **task);
extern bool planner_exec_has_planned(const planner_store *store);
extern bool planner_exec_finished(const planner_store *store);
extern void planner_exec_run(planner_task *task, int index, time_t now);
extern void planner_exec_pause(planner_task *task, int index, bool paused, time_t now);
extern time_t planner_exec_elapsed(const planner_execution *execution, time_t now);
extern void planner_exec_return(planner_task *task, int index, const char *reason, time_t now);
extern void planner_exec_missed(planner_task *task, int index, time_t now);
extern bool planner_exec_fail(planner_task *task, int index, const char *reason, time_t now);
extern planner_outcome planner_exec_outcome(planner_task *task, int index, bool ok, const char *message, planner_cause cause, bool abort_observed, const char *urgent, time_t now);
extern bool planner_exec_runnable(const planner_task *task, const planner_site *site, const planner_sky_settings *settings, time_t now);

// -------------------------------------------------------------------------------- Urgent tasks (8)

extern bool planner_urgent_estimate_known(const planner_task *task);
extern bool planner_urgent_possible(const planner_task *task, time_t now);
extern bool planner_urgent_eligible(const planner_task *task, const planner_site *site, const planner_sky_settings *settings, time_t now);
extern planner_task *planner_urgent_select(const planner_store *store, const planner_site *site, const planner_sky_settings *settings, time_t now);
extern planner_task *planner_urgent_next(const planner_store *store, const planner_site *site, const planner_sky_settings *settings, time_t now, time_t until, time_t *start);
extern void planner_urgent_text(const planner_task *urgent, time_t start, char *buffer, size_t size);
extern time_t planner_exec_begin(const planner_execution *execution, time_t now, time_t lead);
extern int planner_exec_fitting(const planner_store *store, const planner_site *site, const planner_sky_settings *settings, time_t now, time_t lead, time_t until, planner_task **task);
extern planner_task *planner_exec_held(const planner_store *store, const planner_site *site, const planner_sky_settings *settings, time_t begin, time_t until);
extern int planner_urgent_record(planner_task *task);

// -------------------------------------------------------------------------------- Hooks (9)

#define PLANNER_HOOK_RECORDS						16					// terminal records kept per hook task (4.3, 9.1)
#define PLANNER_TRIGGER_BIT(trigger)		(1u << (trigger))
#define PLANNER_TRIGGERS_ALL						((1u << PLANNER_TRIGGER_COUNT) - 1)

// The triggers that a pending UNSAFE occurrence cancels (9.3).
#define PLANNER_TRIGGERS_UNSAFE_CANCELS	(PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SAFE) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_STARTUP) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_START) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_RESUME) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_IDLE))
// The triggers whose hooks may start in the unsafe hold (10): UNSAFE and NIGHT_END at dawn.
#define PLANNER_TRIGGERS_IN_HOLD				(PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_UNSAFE) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_END))
// The hooks that the unsafe hold does not stop (10).
#define PLANNER_TRIGGERS_SPARED					(PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SHUTDOWN) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_END) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_UNSAFE))
// The hooks that the planner never pauses (7.6, 10): a pause is not forwarded to their sequences, so putting the equipment
// away is not held by a user pause. A hook record serving several triggers is exempt when one of them is in this set.
#define PLANNER_TRIGGERS_NOT_PAUSED			(PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SHUTDOWN) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_END) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_UNSAFE))
// The hook occurrences whose end makes the plan dirty (6.9): STARTUP and SHUTDOWN begin and end a process, NIGHT_START
// ends the reservation at the night start. IDLE, RESUME, SAFE, UNSAFE and NIGHT_END change no planning input.
#define PLANNER_TRIGGERS_DIRTY					(PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_STARTUP) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_START) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_SHUTDOWN))

extern const char *planner_trigger_name(planner_trigger trigger);
extern void planner_trigger_text(unsigned mask, char *buffer, size_t size);
extern unsigned planner_trigger_parse(const char *text);
extern int planner_trigger_next(unsigned pending, unsigned allowed);
extern bool planner_trigger_stops(unsigned mask);
extern int planner_hook_select(const planner_store *store, planner_trigger trigger, bool enabled, planner_task **hooks, int size);
extern bool planner_hook_declared(const planner_store *store, planner_trigger trigger);
extern double planner_hook_lead(const planner_store *store, planner_trigger trigger);
extern int planner_hook_add_record(planner_task *task);

// -------------------------------------------------------------------------------- Task defaults (11.3 of DESIGN.md)

extern bool planner_defaults_declared(const planner_task *task);
extern bool planner_defaults_invalid(const planner_task *task);
extern bool planner_defaults_verdict(const char *warning, char reason[INDIGO_VALUE_SIZE], char rest[INDIGO_VALUE_SIZE]);
extern planner_task *planner_defaults_refute(const planner_store *store, const char *uuid, uint32_t body, const char *reason);
extern planner_task *planner_defaults_select(const planner_store *store);
extern void planner_defaults_forget(planner_store *store);
extern void planner_defaults_reasons(planner_store *store);

// -------------------------------------------------------------------------------- Safety (10)

typedef enum {
	PLANNER_SAFETY_NOT_MONITORED = 0,			// no Auxiliary Agent related: counts as safe
	PLANNER_SAFETY_SAFE,
	PLANNER_SAFETY_UNSAFE,
	PLANNER_SAFETY_MISSING								// no property, an IDLE or BUSY light, or the property in ALERT
} planner_safety;

extern planner_safety planner_safety_state(bool monitored, bool defined, indigo_property_state property_state, indigo_property_state light);
extern bool planner_safety_unsafe(planner_safety safety, bool missing_is_safe);
extern bool planner_safety_report(planner_safety safety, bool missing_is_safe, bool seen);
extern double planner_hold_remaining(planner_safety safety, bool missing_is_safe, time_t last_unsafe, double safe_delay, time_t now);

#ifdef __cplusplus
}
#endif

#endif /* agent_planner_internal_h */
