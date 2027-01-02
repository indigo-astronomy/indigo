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

/** INDIGO Scheduler agent ephemeris grid and constraints
 \file indigo_agent_scheduler_sky.h
 */

#ifndef agent_scheduler_sky_h
#define agent_scheduler_sky_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include "indigo_agent_scheduler_header.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SCHEDULER_GRID_STEP				300
#define SCHEDULER_GRID_POINTS			577
#define SCHEDULER_SETTING_HORIZON	(12 * 3600)

#define SCHEDULER_LOOKAHEAD_STEP				1800
#define SCHEDULER_LOOKAHEAD_MAX_NIGHTS	60
// the nights, a step for the alignment of the first one and 12 hours after the last one for the runs that end in its morning
#define SCHEDULER_LOOKAHEAD_POINTS			(SCHEDULER_LOOKAHEAD_MAX_NIGHTS * 48 + 1 + 24 + 1)

// the positions of an @orbit task are computed on samples every SCHEDULER_ORBIT_STEP sky grid points (1 hour) and every SCHEDULER_LOOKAHEAD_ORBIT_STEP lookahead grid points (3 hours) and interpolated between
#define SCHEDULER_ORBIT_STEP								12
#define SCHEDULER_ORBIT_SAMPLES							((SCHEDULER_GRID_POINTS - 1) / SCHEDULER_ORBIT_STEP + 1)
#define SCHEDULER_LOOKAHEAD_ORBIT_STEP			6
// the last sample at or after the last point
#define SCHEDULER_LOOKAHEAD_ORBIT_SAMPLES		((SCHEDULER_LOOKAHEAD_POINTS - 2) / SCHEDULER_LOOKAHEAD_ORBIT_STEP + 2)

/** Sun, Moon and sidereal time for 48 hours at SCHEDULER_GRID_STEP intervals, and the global altitude limits of the tasks with @target.
 */
typedef struct {
	bool valid;
	double latitude, longitude, elevation;
	// the global minimum and maximum target altitude in degrees, 0 and 90 (no limits) after indigo_scheduler_sky_build()
	double min_altitude, max_altitude;
	time_t start;
	double sun_altitude[SCHEDULER_GRID_POINTS];
	double moon_altitude[SCHEDULER_GRID_POINTS];
	double moon_ra[SCHEDULER_GRID_POINTS];
	double moon_dec[SCHEDULER_GRID_POINTS];
	double moon_days_from_full[SCHEDULER_GRID_POINTS];
	double moon_illumination[SCHEDULER_GRID_POINTS];
	double lst[SCHEDULER_GRID_POINTS];
	// the heliocentric J2000 Earth on the orbit samples, built by indigo_scheduler_sky_earth_build() only when a task has @orbit
	bool earth_valid;
	cartesian_coords_s earth[SCHEDULER_ORBIT_SAMPLES];
} scheduler_sky_grid;

/** Target altitude, hour angle and moon separation on the points of a sky grid, and the altitude at the upper culmination.
 */
typedef struct {
	bool valid;
	time_t start;
	double transit_altitude;
	double altitude[SCHEDULER_GRID_POINTS];
	double hour_angle[SCHEDULER_GRID_POINTS];
	double moon_separation[SCHEDULER_GRID_POINTS];
} scheduler_target_grid;

/** Where the sky constraints of a task fail on the points of a sky grid: next_bad[i] is the first failing point at or after i, SCHEDULER_GRID_POINTS when none.
 */
typedef struct {
	bool valid;
	time_t start;
	int next_bad[SCHEDULER_GRID_POINTS + 1];
	// the first passing point at or after i, SCHEDULER_GRID_POINTS when none
	int next_good[SCHEDULER_GRID_POINTS + 1];
	const char *reason[SCHEDULER_GRID_POINTS];
	// with a time window: the first grid step k' at or after k (from point k' to k' + 1) over which the constraints fail, SCHEDULER_GRID_POINTS when none
	int next_bad_step[SCHEDULER_GRID_POINTS + 1];
} scheduler_task_points;

/** The Sun, the Moon and the sidereal time on a coarse grid (SCHEDULER_LOOKAHEAD_STEP) over the coming nights, for indigo_scheduler_lookahead_count(). Night n is the stretch from the local mean noon of the site's longitude to the next one, night 0 the one containing start; the grid points of night n are night_start[n] to night_start[n + 1] - 1.
 */
typedef struct {
	bool valid;
	double latitude, longitude, elevation;
	time_t start;
	int nights;
	int points;
	int night_start[SCHEDULER_LOOKAHEAD_MAX_NIGHTS + 1];
	double sun_altitude[SCHEDULER_LOOKAHEAD_POINTS];
	double moon_altitude[SCHEDULER_LOOKAHEAD_POINTS];
	double moon_ra[SCHEDULER_LOOKAHEAD_POINTS];
	double moon_dec[SCHEDULER_LOOKAHEAD_POINTS];
	double moon_days_from_full[SCHEDULER_LOOKAHEAD_POINTS];
	double moon_illumination[SCHEDULER_LOOKAHEAD_POINTS];
	double lst[SCHEDULER_LOOKAHEAD_POINTS];
	// the heliocentric J2000 Earth on the orbit samples, built by indigo_scheduler_lookahead_earth_build() only when a task has @orbit
	bool earth_valid;
	cartesian_coords_s earth[SCHEDULER_LOOKAHEAD_ORBIT_SAMPLES];
} scheduler_lookahead_grid;

/** Where the constraints of a task fail on the points of a lookahead grid, for the whole-series check of a cadence (indigo_scheduler_series_fits()): next_bad[k] is the first grid point at or after k at which a sky constraint fails (indigo_scheduler_sky_point_ok() with the altitude limits of the sky grid) or which lies outside of the window, points when none.
 */
typedef struct {
	bool valid;
	time_t start;
	int points;
	int next_bad[SCHEDULER_LOOKAHEAD_POINTS + 1];
} scheduler_lookahead_points;

/** Why a task with @target can never run within the altitude limits.
 */
typedef enum {
	SCHEDULER_REACHABLE = 0,
	SCHEDULER_UNREACHABLE_RANGE,
	SCHEDULER_UNREACHABLE_HORIZON,
	SCHEDULER_UNREACHABLE_LOW,
	SCHEDULER_UNREACHABLE_HIGH
} scheduler_reachability;

/** Build the sky grid starting at the grid step at or before start.
 */
extern void indigo_scheduler_sky_build(scheduler_sky_grid *sky, time_t start, double latitude, double longitude, double elevation);

/** Build the Earth on the orbit samples of a valid sky grid, needed by the tasks with @orbit.
 */
extern void indigo_scheduler_sky_earth_build(scheduler_sky_grid *sky);

/** Build the target grid of a task with @target or @orbit on a sky grid. The positions of an orbit are computed on the orbit samples, which need the Earth of indigo_scheduler_sky_earth_build(), and interpolated linearly between them; the transit altitude is then the highest upper culmination of the samples.
 */
extern void indigo_scheduler_target_build(const scheduler_sky_grid *sky, const scheduler_header *header, scheduler_target_grid *target);

/** Return true if the grid covers the time range.
 */
extern bool indigo_scheduler_sky_covers(const scheduler_sky_grid *sky, time_t from, time_t to);

/** Required moon separation in degrees for days from full moon, Lorentzian when width is not 0.
 */
extern double indigo_scheduler_moon_limit(double separation, double width, double days_from_full);

/** Return true if the sky constraints of the task hold at the grid point index. Otherwise sets reason.
 */
extern bool indigo_scheduler_sky_point_ok(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, int index, const char **reason);

/** Whether the target of a task can ever stand within the altitude limits of the sky grid: SCHEDULER_UNREACHABLE_RANGE when the maximum altitude is not above the task's @altitude, SCHEDULER_UNREACHABLE_HORIZON when the upper culmination is at or below the horizon, SCHEDULER_UNREACHABLE_LOW when the upper culmination is below the effective minimum (the larger of the global minimum and @altitude), SCHEDULER_UNREACHABLE_HIGH when the lower culmination is above the maximum. The culminations need a valid sky grid. Writes the reason with the numbers to reason unless the task is reachable.
 */
extern scheduler_reachability indigo_scheduler_reachability(const scheduler_sky_grid *sky, const scheduler_header *header, char *reason, size_t size);

/** Return true if the task window contains the whole interval from - to. Otherwise sets reason.
 */
extern bool indigo_scheduler_window_ok(const scheduler_header *header, time_t from, time_t to, const char **reason);

/** Return true if the absolute window of the task ended before now.
 */
extern bool indigo_scheduler_window_expired(const scheduler_header *header, time_t now);

/** Return true if all constraints of the task hold over the interval from - to. Otherwise sets reason.
 */
extern bool indigo_scheduler_interval_ok(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t from, time_t to, const char **reason);

/** Return the first time at or after from when the task is eligible for its duration, 0 if there is none up to the end of the grid, for a task without sky constraints within two days. A window opening between two grid points is found. Sets reason of the first failure.
 */
extern time_t indigo_scheduler_next_eligible(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t from, int duration, const char **reason);

/** Return the number of seconds after from for which the constraints of the task keep holding, at most SCHEDULER_SETTING_HORIZON.
 */
extern int indigo_scheduler_time_to_set(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t from);

/** Evaluate the sky constraints of a task once on every grid point.
 */
extern void indigo_scheduler_points_build(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, scheduler_task_points *points);

/** Same result as indigo_scheduler_interval_ok(), in constant time.
 */
extern bool indigo_scheduler_points_ok(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_header *header, time_t from, time_t to, const char **reason);

/** Same result and reason as indigo_scheduler_points_ok(); on a failure later is true when the sky constraints hold on the first grid point of the interval and fail only on a later one, false when the first point or the window, site or forecast checks fail.
 */
extern bool indigo_scheduler_points_check(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_header *header, time_t from, time_t to, const char **reason, bool *later);

/** The end of the forecast that limits a search for the next start from from: the end of the sky grid for a task with sky constraints, from + 2 days for one without; indigo_scheduler_points_next() with limit 0 searches up to it.
 */
extern time_t indigo_scheduler_search_end(const scheduler_sky_grid *sky, const scheduler_header *header, time_t from);

/** Same result as indigo_scheduler_next_eligible(), for a run that ends by limit (0 for no limit of its own).
 */
extern time_t indigo_scheduler_points_next(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_header *header, time_t from, int duration, time_t limit, const char **reason);

/** Same result as indigo_scheduler_time_to_set().
 */
extern int indigo_scheduler_points_time_to_set(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_header *header, time_t from);

/** Return the end of the night after now: the next sunrise, or now + 24 hours when the sun does not set within the grid.
 */
extern time_t indigo_scheduler_night_end(const scheduler_sky_grid *sky, time_t now);

/** Build the lookahead grid of nights nights (clamped to 1..SCHEDULER_LOOKAHEAD_MAX_NIGHTS) from the grid step at or before start.
 */
extern void indigo_scheduler_lookahead_build(scheduler_lookahead_grid *grid, time_t start, double latitude, double longitude, double elevation, int nights);

/** Build the Earth on the orbit samples of a valid lookahead grid, needed by the tasks with @orbit.
 */
extern void indigo_scheduler_lookahead_earth_build(scheduler_lookahead_grid *grid);

/** Whether the orbit of a task with @orbit can stand within the altitude limits in the nights of the lookahead grid, with the verdicts of indigo_scheduler_reachability() from the highest upper and the lowest lower culmination on the orbit samples of the grid. SCHEDULER_REACHABLE when the grids or the Earth of the lookahead grid are not valid.
 */
extern scheduler_reachability indigo_scheduler_orbit_reachability(const scheduler_lookahead_grid *grid, const scheduler_sky_grid *sky, const scheduler_header *header, char *reason, size_t size);

/** The runnable nights of a task with @target on the lookahead grid: the nights in which duration / SCHEDULER_LOOKAHEAD_STEP (at least 1) consecutive grid points, the first in the night with the Sun below the horizon at it or at the grid point before it, pass every constraint of the task (the sky constraints of indigo_scheduler_sky_point_ok() with the altitude limits of sky, and the window). A task with @orbit is evaluated at its position interpolated between the orbit samples, which need the Earth of indigo_scheduler_lookahead_earth_build(). A run that is eligible at any start contains that many grid points, so the count errs on the loose side: it never misses a night in which a run of the duration is eligible with a start in the dark, except a run shorter than 30 minutes that falls between two grid points; it may count a night whose constraints hold up to an hour less than the duration; and with @twilight none it may also count a night whose run can start only up to 30 minutes after sunrise. -1 for a task without @target or @orbit or an invalid grid.
 */
extern int indigo_scheduler_lookahead_count(const scheduler_lookahead_grid *grid, const scheduler_sky_grid *sky, const scheduler_header *header, int duration);

/** Build the lookahead points of a task with @target, @orbit or @twilight on a valid lookahead grid; an @orbit task needs the Earth of indigo_scheduler_lookahead_earth_build(). Not valid for an invalid grid or an @orbit task without that Earth.
 */
extern void indigo_scheduler_lookahead_points_build(const scheduler_lookahead_grid *grid, const scheduler_sky_grid *sky, const scheduler_header *header, scheduler_lookahead_points *points);

/** The first start from from to until, the cadence window of a run, at which the constraints of the task hold for its duration (the sky constraints, @twilight and the window of the task; the measured sky conditions, other tasks and the weather are not considered), 0 when there is none. It is exact on the sky grid and for a task without sky constraints; beyond the sky grid the lookahead grid (lookahead and its points, may be NULL) is used as indigo_scheduler_lookahead_count() uses it, erring on the loose side: duration / SCHEDULER_LOOKAHEAD_STEP (at least 1) consecutive passing grid points from the first one after a start in the window. Where neither grid covers the window, or the site is not known, known is set to false and from is returned, the run is assumed to fit.
 */
extern time_t indigo_scheduler_cadence_start(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_lookahead_grid *lookahead, const scheduler_lookahead_points *lookahead_points, const scheduler_header *header, time_t from, time_t until, int duration, bool *known);

/** The whole-series rule of a cadence: whether, for a first run starting at start, each of the runs later runs (at most @repeat - 1) has a start in its cadence window at which its constraints hold, by indigo_scheduler_cadence_start(), each run taken to start at the first such start and to last duration. Windows beyond the grids are assumed to fit. On false, failed_run is the number of the run in the series that cannot start (2 for the run after the first) and failed_from and failed_until its window; they may be NULL. True for a header without a cadence.
 */
extern bool indigo_scheduler_series_fits(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_lookahead_grid *lookahead, const scheduler_lookahead_points *lookahead_points, const scheduler_header *header, time_t start, int duration, int runs, int *failed_run, time_t *failed_from, time_t *failed_until);

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_sky_h */
