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

/** INDIGO Planner agent, Sun and Moon ephemeris, nights, target geometry, observing constraints and reachability
 \file indigo_agent_planner_sky.c
 */

// Pure computation: no bus calls and no shared mutable state, so every function may run on any thread without locking.
// Results depend only on the arguments; nothing reads the wall clock or the local time zone.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigo_align.h>
#include <indigo/indigocat/indigocat_solar_system.h>
#include <indigo/indigocat/indigocat_precession.h>
#include <indigo/indigocat/indigocat_dynamical_time.h>

#include "indigo_agent_planner_internal.h"

// Sun altitudes sampled every PLANNER_SKY_STEP seconds from a start time.
typedef struct {
	const planner_site *site;
	time_t from;
	int count;
	double *altitude;
} sun_scan;

static double radians(double value) {
	return value * DEG2RAD;
}

static double degrees(double value) {
	return value * RAD2DEG;
}

static double epoch_of(double jd) {
	return 2000.0 + (jd - JD2000) / 365.25;
}

// J2000 hours and degrees to the equinox of date, hours and degrees.
static void precess_to_date(double ra, double dec, double jd, double *ra_date, double *dec_date) {
	equatorial_coords_s j2000 = { radians(ra * 15.0), radians(dec) };
	equatorial_coords_s of_date = indigocat_precess(&j2000, 2000.0, epoch_of(jd));
	*ra_date = degrees(of_date.ra) / 15.0;
	*dec_date = degrees(of_date.dec);
}

// Angular distance of two points given in hours and degrees, in degrees.
static double separation(double ra1, double dec1, double ra2, double dec2) {
	double d1 = radians(dec1), d2 = radians(dec2);
	double cosine = sin(d1) * sin(d2) + cos(d1) * cos(d2) * cos(radians((ra1 - ra2) * 15.0));
	if (cosine > 1) {
		cosine = 1;
	} else if (cosine < -1) {
		cosine = -1;
	}
	return degrees(acos(cosine));
}

static double altitude_of(const planner_site *site, double ra, double dec, time_t time, double *azimuth) {
	double altitude, unused;
	indigo_radec_to_altaz(ra, dec, &time, site->latitude, site->longitude, site->elevation, &altitude, azimuth != NULL ? azimuth : &unused);
	if (isnan(altitude)) {
		// At zenith or nadir roundoff can take the asin argument outside [-1, 1].
		// The zenith has RA = LST and Dec = latitude. separation() clamps its cosine.
		return 90.0 - separation(ra, dec, indigo_lst(&time, site->longitude), site->latitude);
	}
	return altitude;
}

// The Moon altitude, elongation, illumination and age from the Sun and Moon positions of date.
static void finish_moon(const planner_site *site, planner_sky_state *state) {
	state->moon_altitude = altitude_of(site, state->moon_ra, state->moon_dec, state->time, NULL);
	state->elongation = separation(state->sun_ra, state->sun_dec, state->moon_ra, state->moon_dec);
	state->illumination = (1.0 - cos(radians(state->elongation))) / 2.0;
	state->moon_age = PLANNER_SKY_SYNODIC_MONTH * (180.0 - state->elongation) / 360.0;
}

// The state at one instant; the Moon needs the Sun for its elongation. Parts not computed stay zero, and a zero
// Moon altitude counts as a Moon that is down.
static void compute_state(const planner_site *site, time_t time, bool sun, bool moon, planner_sky_state *state) {
	memset(state, 0, sizeof(*state));
	state->time = time;
	state->lst = indigo_lst(&time, site->longitude);
	if (!sun && !moon) {
		return;
	}
	double jd = UT2JD(time);
	equatorial_coords_s position;
	indigocat_sun_equatorial_coords(jd, &position);
	precess_to_date(position.ra / 15.0, position.dec, jd, &state->sun_ra, &state->sun_dec);
	state->sun_altitude = altitude_of(site, state->sun_ra, state->sun_dec, time, NULL);
	if (!moon) {
		return;
	}
	// The coarse series stays within about 3.5 arcsec of the full theory and is about 30 times faster, which keeps
	// the grid of a planning run and the exact evaluation of run ends well below the planning time budget.
	indigocat_moon_equatorial_coords_coarse(jd, &position);
	precess_to_date(position.ra / 15.0, position.dec, jd, &state->moon_ra, &state->moon_dec);
	finish_moon(site, state);
}

// The RA of date at fraction f between two grid points, across the 24 h wrap.
static double interpolate_hours(double before, double after, double f) {
	double delta = after - before;
	if (delta > 12.0) {
		delta -= 24.0;
	} else if (delta < -12.0) {
		delta += 24.0;
	}
	double value = fmod(before + f * delta, 24.0);
	return value < 0 ? value + 24.0 : value;
}

// The state between grid points k and k + 1. Sun and Moon are interpolated linearly in RA and Dec of date: over 60 s
// the error is below a milliarcsecond, far below the accuracy of the series themselves, while the LST, the altitudes,
// the elongation and the Moon phase are computed for the instant itself. It costs a small fraction of a series
// evaluation, which made the exact ends of off-grid runs the dominant cost of a planning run.
static void interpolated_state(const planner_sky_grid *grid, int k, time_t time, bool sun, bool moon, planner_sky_state *state) {
	const planner_sky_state *before = grid->state + k, *after = grid->state + k + 1;
	double f = (double)(time - before->time) / (double)PLANNER_SKY_STEP;
	memset(state, 0, sizeof(*state));
	state->time = time;
	state->lst = indigo_lst(&time, grid->site.longitude);
	if (!sun && !moon) {
		return;
	}
	state->sun_ra = interpolate_hours(before->sun_ra, after->sun_ra, f);
	state->sun_dec = before->sun_dec + f * (after->sun_dec - before->sun_dec);
	state->sun_altitude = altitude_of(&grid->site, state->sun_ra, state->sun_dec, time, NULL);
	if (!moon) {
		return;
	}
	state->moon_ra = interpolate_hours(before->moon_ra, after->moon_ra, f);
	state->moon_dec = before->moon_dec + f * (after->moon_dec - before->moon_dec);
	finish_moon(&grid->site, state);
}

void planner_sky_state_at(const planner_site *site, time_t time, planner_sky_state *state) {
	compute_state(site, time, true, true, state);
}

double planner_sky_sun_altitude(const planner_site *site, time_t time) {
	planner_sky_state state;
	compute_state(site, time, true, false, &state);
	return state.sun_altitude;
}

double planner_sky_moon_limit(double separation, bool has_width, double width, double moon_age) {
	if (!has_width || width <= 0) {
		return separation;
	}
	double ratio = moon_age / width;
	return separation / (1.0 + ratio * ratio);
}

bool planner_sky_twilight_limit(const planner_task *task, double *limit) {
	switch (task->twilight) {
		case PLANNER_TWILIGHT_CIVIL:
			*limit = PLANNER_SKY_CIVIL;
			return true;
		case PLANNER_TWILIGHT_NAUTICAL:
			*limit = PLANNER_SKY_NAUTICAL;
			return true;
		case PLANNER_TWILIGHT_ASTRONOMICAL:
			*limit = PLANNER_SKY_ASTRONOMICAL;
			return true;
		case PLANNER_TWILIGHT_DEGREES:
			*limit = task->twilight_altitude;
			return true;
		default:
			return false;
	}
}

// -------------------------------------------------------------------------------- Orbits (7.3 of DESIGN.md)

static void earth_at(double jd, cartesian_coords_s *earth) {
	indigocat_earth_heliocentric_j2000(indigocat_jd_to_jde(jd), earth);
}

static void observer_at(const planner_site *site, double jd, cartesian_coords_s *position) {
	indigocat_observer_s observer = { site->latitude, site->longitude, site->elevation };
	indigocat_observer_geocentric(&observer, jd, position);
}

// Makes the hourly positions from start to end, or adds those missing to an ephemeris of the same start; the last point is
// at or after end.
void planner_sky_ephemeris_cover(planner_sky_ephemeris *ephemeris, const planner_site *site, time_t start, time_t end) {
	int needed = end > start ? (int)((end - start + PLANNER_SKY_ORBIT_STEP - 1) / PLANNER_SKY_ORBIT_STEP) + 1 : 1;
	if (ephemeris->count == 0) {
		ephemeris->site = *site;
		ephemeris->start = start;
	}
	if (needed <= ephemeris->count) {
		return;
	}
	ephemeris->earth = indigo_safe_realloc(ephemeris->earth, needed * sizeof(cartesian_coords_s));
	ephemeris->observer = indigo_safe_realloc(ephemeris->observer, needed * sizeof(cartesian_coords_s));
	for (int i = ephemeris->count; i < needed; i++) {
		double jd = UT2JD(ephemeris->start + (time_t)i * PLANNER_SKY_ORBIT_STEP);
		earth_at(jd, ephemeris->earth + i);
		observer_at(&ephemeris->site, jd, ephemeris->observer + i);
	}
	ephemeris->count = needed;
}

void planner_sky_ephemeris_free(planner_sky_ephemeris *ephemeris) {
	indigo_safe_free(ephemeris->earth);
	indigo_safe_free(ephemeris->observer);
	memset(ephemeris, 0, sizeof(*ephemeris));
}

// The topocentric position of date of the task's orbit.
static void orbit_of_date(const planner_task *task, time_t time, const cartesian_coords_s *earth, const cartesian_coords_s *observer, double *ra, double *dec) {
	double jd = UT2JD(time);
	indigocat_orbit_position_s position;
	indigocat_orbit_astrometric(&task->orbit, jd, earth, observer, &position);
	precess_to_date(position.ra / 15.0, position.dec, jd, ra, dec);
}

static void orbit_at_point(const planner_task *task, const planner_sky_ephemeris *ephemeris, int i, double *ra, double *dec) {
	orbit_of_date(task, ephemeris->start + (time_t)i * PLANNER_SKY_ORBIT_STEP, ephemeris->earth + i, ephemeris->observer + i, ra, dec);
}

static void orbit_direct(const planner_task *task, const planner_site *site, time_t time, double *ra, double *dec) {
	cartesian_coords_s observer;
	observer_at(site, UT2JD(time), &observer);
	orbit_of_date(task, time, NULL, &observer, ra, dec);
}

// Extends the culminations of the target by those of a declination that changed from before to after.
static void add_culminations(planner_sky_target *target, double latitude, double before, double after) {
	double upper_before = latitude - before, upper_after = latitude - after, lower_before = latitude + before, lower_after = latitude + after;
	double zenith = (upper_before < 0) != (upper_after < 0) ? 0 : fmin(fabs(upper_before), fabs(upper_after));
	double nadir = (lower_before < 0) != (lower_after < 0) ? 0 : fmin(fabs(lower_before), fabs(lower_after));
	target->transit_altitude = fmax(target->transit_altitude, 90.0 - zenith);
	target->lower_altitude = fmin(target->lower_altitude, nadir - 90.0);
}

// The target at one declination with its two culminations.
static void set_target(planner_sky_target *target, double latitude, double ra, double dec) {
	target->valid = true;
	target->ra = ra;
	target->dec = dec;
	target->transit_altitude = 90.0 - fabs(latitude - dec);
	target->lower_altitude = fabs(latitude + dec) - 90.0;
}

// The culminations over the hourly positions of an orbit from start to end, interpolated at the end.
static void set_orbit_target(planner_sky_target *target, double latitude, const double *ra, const double *dec, int count, time_t start, time_t end) {
	set_target(target, latitude, ra[0], dec[0]);
	for (int i = 0; i + 1 < count && start + (time_t)i * PLANNER_SKY_ORBIT_STEP < end; i++) {
		double f = fmin((double)(end - start - (time_t)i * PLANNER_SKY_ORBIT_STEP) / PLANNER_SKY_ORBIT_STEP, 1.0);
		add_culminations(target, latitude, dec[i], dec[i] + f * (dec[i + 1] - dec[i]));
	}
}

// The target of an @orbit at the start of the ephemeris, with its culminations from there to end.
void planner_sky_orbit_prepare(const planner_task *task, const planner_sky_ephemeris *ephemeris, time_t end, planner_sky_target *target) {
	double *ra = indigo_safe_malloc(ephemeris->count * sizeof(double)), *dec = indigo_safe_malloc(ephemeris->count * sizeof(double));
	memset(target, 0, sizeof(*target));
	for (int i = 0; i < ephemeris->count; i++) {
		orbit_at_point(task, ephemeris, i, ra + i, dec + i);
	}
	set_orbit_target(target, ephemeris->site.latitude, ra, dec, ephemeris->count, ephemeris->start, end);
	indigo_safe_free(ra);
	indigo_safe_free(dec);
}

// The J2000 position a run of the task gets at the time, and its motion: the header values of @target and @motion, or the
// astrometric position and the rates of the orbit, topocentric with a site and geocentric without one. The
// rates of an orbit cost more than its position and are left out without rates.
void planner_sky_position(const planner_task *task, const planner_site *site, time_t time, bool rates, planner_position *position) {
	memset(position, 0, sizeof(*position));
	if (task->has_target) {
		position->valid = true;
		position->ra = task->ra;
		position->dec = task->dec;
		position->has_rates = task->has_motion;
		position->ra_rate = task->ra_rate;
		position->dec_rate = task->dec_rate;
		position->rate_unit = task->rate_unit;
	} else if (task->has_orbit) {
		indigocat_observer_s observer = { 0 };
		indigocat_orbit_position_s orbit;
		if (site != NULL) {
			observer.latitude = site->latitude;
			observer.longitude = site->longitude;
			observer.elevation = site->elevation;
		}
		if (rates) {
			indigocat_orbit_motion(&task->orbit, UT2JD(time), site != NULL ? &observer : NULL, &orbit);
		} else {
			cartesian_coords_s place;
			indigocat_observer_geocentric(&observer, UT2JD(time), &place);
			indigocat_orbit_astrometric(&task->orbit, UT2JD(time), NULL, site != NULL ? &place : NULL, &orbit);
		}
		position->valid = true;
		position->has_rates = rates;
		position->ra = orbit.ra / 15.0;
		position->dec = orbit.dec;
		position->ra_rate = orbit.ra_rate;
		position->dec_rate = orbit.dec_rate;
		position->rate_unit = "h";
	}
}

void planner_sky_target_prepare(const planner_task *task, const planner_site *site, time_t time, planner_sky_target *target) {
	memset(target, 0, sizeof(*target));
	if (!planner_task_has_position(task)) {
		return;
	}
	double ra, dec;
	if (task->has_orbit) {
		orbit_direct(task, site, time, &ra, &dec);
	} else {
		precess_to_date(task->ra, task->dec, UT2JD(time), &ra, &dec);
	}
	set_target(target, site->latitude, ra, dec);
}

void planner_sky_sample_at(const planner_site *site, const planner_sky_target *target, const planner_sky_state *state, planner_sky_sample *sample) {
	sample->altitude = altitude_of(site, target->ra, target->dec, state->time, &sample->azimuth);
	sample->airmass = indigo_airmass(sample->altitude);
	double hour_angle = fmod(state->lst - target->ra, 24.0);
	if (hour_angle > 12.0) {
		hour_angle -= 24.0;
	} else if (hour_angle <= -12.0) {
		hour_angle += 24.0;
	}
	sample->hour_angle = hour_angle;
	sample->moon_separation = separation(target->ra, target->dec, state->moon_ra, state->moon_dec);
}

bool planner_sky_in_nightly_window(const planner_task *task, time_t time) {
	long second = (long)(((time % PLANNER_SKY_DAY) + PLANNER_SKY_DAY) % PLANNER_SKY_DAY);
	long start = task->nightly_start * 60L, end = task->nightly_end * 60L;
	if (start < end) {
		return second >= start && second <= end;
	}
	return second >= start || second <= end;
}

static double minimum_altitude(const planner_task *task, const planner_sky_settings *settings) {
	return task->has_altitude ? fmax(settings->min_altitude, task->altitude_min) : settings->min_altitude;
}

static double maximum_altitude(const planner_task *task, const planner_sky_settings *settings) {
	return task->has_altitude_max ? fmin(settings->max_altitude, task->altitude_max) : settings->max_altitude;
}

planner_sky_check planner_sky_check_point(const planner_task *task, const planner_sky_settings *settings, const planner_sky_state *state, const planner_sky_sample *sample) {
	time_t time = state->time;
	if (task->window_nightly) {
		if (!planner_sky_in_nightly_window(task, time)) {
			return PLANNER_SKY_OUTSIDE_NIGHTLY_WINDOW;
		}
	} else {
		if (task->has_window_start && time < task->window_start) {
			return PLANNER_SKY_WINDOW_NOT_OPEN;
		}
		if (task->has_window_end && time > task->window_end) {
			return PLANNER_SKY_WINDOW_ENDS;
		}
	}
	double limit;
	if (planner_sky_twilight_limit(task, &limit) && state->sun_altitude >= limit) {
		return PLANNER_SKY_SUN_ABOVE;
	}
	bool positioned = planner_task_has_position(task) && sample != NULL;
	if (positioned) {
		if (sample->altitude <= 0) {
			return PLANNER_SKY_BELOW_HORIZON;
		}
		double minimum = minimum_altitude(task, settings);
		if (sample->altitude < minimum) {
			return PLANNER_SKY_BELOW_ALTITUDE;
		}
		double maximum = maximum_altitude(task, settings);
		if (sample->altitude > maximum) {
			return PLANNER_SKY_ABOVE_ALTITUDE;
		}
		if (task->has_airmass && sample->airmass > task->airmass) {
			return PLANNER_SKY_AIRMASS;
		}
		if (task->has_hour_angle) {
			double from = task->hour_angle_from, to = task->hour_angle_to, hour_angle = sample->hour_angle;
			bool inside = from <= to ? (hour_angle >= from && hour_angle <= to) : (hour_angle >= from || hour_angle <= to);
			if (!inside) {
				return PLANNER_SKY_HOUR_ANGLE;
			}
		}
	}
	bool moon_up = state->moon_altitude > 0;
	if (moon_up && positioned && task->has_moon_separation) {
		if (sample->moon_separation < planner_sky_moon_limit(task->moon_separation, task->has_moon_width, task->moon_width, state->moon_age)) {
			return PLANNER_SKY_MOON_SEPARATION;
		}
	}
	if (moon_up && task->has_moon_illumination && state->illumination * 100.0 > task->moon_illumination) {
		return PLANNER_SKY_MOON_ILLUMINATION;
	}
	return PLANNER_SKY_OK;
}

void planner_sky_check_text(planner_sky_check check, const planner_task *task, time_t horizon_end, bool later, char *buffer, size_t size) {
	char text[INDIGO_VALUE_SIZE];
	double limit = 0;
	bool point = true;
	switch (check) {
		case PLANNER_SKY_OK:
			snprintf(buffer, size, "-");
			return;
		case PLANNER_SKY_HORIZON: {
			char timestamp[32];
			planner_format_timestamp(horizon_end, timestamp, sizeof(timestamp));
			snprintf(text, sizeof(text), "no time left before %s", timestamp);
			point = false;
			break;
		}
		case PLANNER_SKY_WINDOW_NOT_OPEN:
			snprintf(text, sizeof(text), "window not open yet");
			point = false;
			break;
		case PLANNER_SKY_WINDOW_ENDS:
			snprintf(text, sizeof(text), "window ends before the run can finish");
			point = false;
			break;
		case PLANNER_SKY_OUTSIDE_NIGHTLY_WINDOW:
			snprintf(text, sizeof(text), "outside of the nightly window");
			break;
		case PLANNER_SKY_SUN_ABOVE:
			planner_sky_twilight_limit(task, &limit);
			snprintf(text, sizeof(text), "sun above %g°", limit);
			break;
		case PLANNER_SKY_BELOW_HORIZON:
			snprintf(text, sizeof(text), "target below the horizon");
			break;
		case PLANNER_SKY_BELOW_ALTITUDE:
			snprintf(text, sizeof(text), "target below the altitude limit");
			break;
		case PLANNER_SKY_ABOVE_ALTITUDE:
			snprintf(text, sizeof(text), "target above the altitude limit");
			break;
		case PLANNER_SKY_AIRMASS:
			snprintf(text, sizeof(text), "airmass too high");
			break;
		case PLANNER_SKY_HOUR_ANGLE:
			snprintf(text, sizeof(text), "hour angle out of range");
			break;
		case PLANNER_SKY_MOON_SEPARATION:
			snprintf(text, sizeof(text), "too close to the moon");
			break;
		case PLANNER_SKY_MOON_ILLUMINATION:
			snprintf(text, sizeof(text), "moon too bright");
			break;
		default:
			snprintf(text, sizeof(text), "-");
			point = false;
			break;
	}
	snprintf(buffer, size, "%s%s", text, later && point ? " before the end of the run" : "");
}

// One decimal for computed altitudes, never "-0.0".
static double tenths(double value) {
	double rounded = round(value * 10.0) / 10.0;
	return rounded == 0 ? 0 : rounded;
}

bool planner_sky_reachable(const planner_task *task, const planner_sky_target *target, const planner_sky_settings *settings, double latitude, char *reason, size_t size) {
	if (reason != NULL && size > 0) {
		reason[0] = 0;
	}
	if (!planner_task_has_position(task) || target == NULL || !target->valid) {
		return true;
	}
	double minimum = minimum_altitude(task, settings);
	double maximum = maximum_altitude(task, settings);
	// An orbit has the highest upper and the lowest lower culmination of its horizon.
	double upper = task->has_orbit ? target->transit_altitude : 90.0 - fabs(latitude - target->dec);
	double lower = task->has_orbit ? target->lower_altitude : fabs(latitude + target->dec) - 90.0;
	if (maximum <= minimum) {
		if (reason != NULL) {
			snprintf(reason, size, "unreachable: the maximum altitude %g° is not above the minimum altitude %g°", maximum, minimum);
		}
		return false;
	}
	if (upper < minimum || upper <= 0) {
		if (reason != NULL) {
			snprintf(reason, size, "unreachable: culminates at %.1f°, below the minimum altitude %g°", tenths(upper), minimum);
		}
		return false;
	}
	if (lower > maximum) {
		if (reason != NULL) {
			snprintf(reason, size, "unreachable: lower culmination at %.1f°, above the maximum altitude %g°", tenths(lower), maximum);
		}
		return false;
	}
	return true;
}

// -------------------------------------------------------------------------------- Nights and horizon (6.2)

static void scan_init(sun_scan *scan, const planner_site *site, time_t from, time_t to) {
	scan->site = site;
	scan->from = from;
	scan->count = (int)((to - from) / PLANNER_SKY_STEP) + 1;
	scan->altitude = indigo_safe_malloc(scan->count * sizeof(double));
	for (int k = 0; k < scan->count; k++) {
		scan->altitude[k] = planner_sky_sun_altitude(site, from + (time_t)k * PLANNER_SKY_STEP);
	}
}

static time_t scan_time(const sun_scan *scan, int k) {
	return scan->from + (time_t)k * PLANNER_SKY_STEP;
}

// The first second after scan point k - 1 at which the Sun is on the side of the limit it is on at scan point k.
static time_t scan_crossing(const sun_scan *scan, int k, double limit) {
	time_t before = scan_time(scan, k - 1), after = scan_time(scan, k);
	bool below = scan->altitude[k] < limit;
	while (after - before > 1) {
		time_t middle = before + (after - before) / 2;
		if ((planner_sky_sun_altitude(scan->site, middle) < limit) == below) {
			after = middle;
		} else {
			before = middle;
		}
	}
	return after;
}

// The nights of a scan, with the offsets applied and overlapping nights merged; returns their count.
static int scan_nights(const sun_scan *scan, const planner_sky_settings *settings, planner_night *nights, int size) {
	int count = 0;
	bool inside = false;
	planner_night night = { 0 };
	for (int k = 0; k < scan->count; k++) {
		bool below = scan->altitude[k] < settings->night_limit;
		if (below && !inside) {
			memset(&night, 0, sizeof(night));
			night.found = true;
			if (k == 0) {
				night.start = scan->from;
				night.open_start = true;
			} else {
				night.start = scan_crossing(scan, k, settings->night_limit);
			}
			inside = true;
		} else if (!below && inside) {
			night.end = scan_crossing(scan, k, settings->night_limit);
			inside = false;
			if (count < size) {
				nights[count++] = night;
			}
		}
	}
	if (inside && count < size) {
		night.end = scan_time(scan, scan->count - 1);
		night.open_end = true;
		nights[count++] = night;
	}
	int merged = 0;
	for (int i = 0; i < count; i++) {
		planner_night shifted = nights[i];
		if (!shifted.open_start) {
			shifted.start += (time_t)lround(settings->night_start_offset * 60.0);
		}
		if (!shifted.open_end) {
			shifted.end += (time_t)lround(settings->night_end_offset * 60.0);
		}
		if (shifted.end <= shifted.start) {
			continue;
		}
		if (merged > 0 && shifted.start <= nights[merged - 1].end) {
			if (shifted.end > nights[merged - 1].end) {
				nights[merged - 1].end = shifted.end;
				nights[merged - 1].open_end = shifted.open_end;
			}
			continue;
		}
		nights[merged++] = shifted;
	}
	return merged;
}

static bool night_of_scan(const sun_scan *scan, const planner_sky_settings *settings, time_t time, planner_night *night) {
	int size = scan->count / 2 + 2;
	planner_night *nights = indigo_safe_malloc(size * sizeof(planner_night));
	int count = scan_nights(scan, settings, nights, size);
	memset(night, 0, sizeof(*night));
	for (int i = 0; i < count; i++) {
		if (nights[i].end > time) {
			if (nights[i].start <= time + PLANNER_SKY_DAY) {
				*night = nights[i];
			}
			break;
		}
	}
	indigo_safe_free(nights);
	return night->found;
}

// The scan covers the current night, which may have started up to a day before the reference time, and a night that
// starts within a day after it, with the largest offsets on both sides.
static void scan_around(sun_scan *scan, const planner_site *site, time_t time) {
	time_t margin = PLANNER_SKY_MAX_NIGHT_OFFSET * 60 + PLANNER_SKY_STEP;
	scan_init(scan, site, time - PLANNER_SKY_DAY - margin, time + 2 * PLANNER_SKY_DAY + margin);
}

bool planner_sky_find_night(const planner_site *site, const planner_sky_settings *settings, time_t time, planner_night *night) {
	sun_scan scan;
	scan_around(&scan, site, time);
	bool found = night_of_scan(&scan, settings, time, night);
	indigo_safe_free(scan.altitude);
	return found;
}

// A night computed again is the same night as [start, end) when they overlap: the ends of a night recomputed later, after
// a change of the offsets or of an open night whose ends are the ends of its scan, move, but it is still that night.
bool planner_sky_same_night(const planner_night *night, time_t start, time_t end) {
	return night->found && start < end && night->start < end && start < night->end;
}

void planner_sky_horizon(const planner_site *site, const planner_sky_settings *settings, time_t t0, planner_horizon *horizon) {
	memset(horizon, 0, sizeof(*horizon));
	horizon->start = t0;
	sun_scan scan;
	scan_around(&scan, site, t0);
	night_of_scan(&scan, settings, t0, &horizon->night);
	int first = (int)((t0 - scan.from) / PLANNER_SKY_STEP) + 1;
	for (int k = first; k < scan.count; k++) {
		if (scan.altitude[k - 1] < PLANNER_SKY_SUNRISE && scan.altitude[k] >= PLANNER_SKY_SUNRISE) {
			time_t sunrise = scan_crossing(&scan, k, PLANNER_SKY_SUNRISE);
			if (sunrise > t0) {
				horizon->sunrise = sunrise;
				break;
			}
		}
	}
	indigo_safe_free(scan.altitude);
	planner_night *night = &horizon->night;
	if (!night->found) {
		horizon->no_night = true;
		horizon->end = t0 + PLANNER_SKY_DAY;
		return;
	}
	time_t from = night->start > t0 ? night->start : t0;
	if (night->open_end || night->end - from > PLANNER_SKY_DAY) {
		horizon->polar_night = true;
		horizon->end = t0 + PLANNER_SKY_DAY;
		return;
	}
	horizon->end = night->end;
	if (horizon->sunrise > horizon->end) {
		horizon->end = horizon->sunrise;
	}
}

// -------------------------------------------------------------------------------- Grid, tracks and runs (6.3)

planner_sky_grid *planner_sky_grid_new(const planner_site *site, time_t start, time_t end) {
	planner_sky_grid *grid = indigo_safe_malloc(sizeof(planner_sky_grid));
	grid->site = *site;
	grid->start = start;
	grid->count = end > start ? (int)((end - start) / PLANNER_SKY_STEP) + 1 : 1;
	grid->horizon_end = end;
	grid->state = indigo_safe_malloc(grid->count * sizeof(planner_sky_state));
	for (int k = 0; k < grid->count; k++) {
		planner_sky_state_at(site, start + (time_t)k * PLANNER_SKY_STEP, grid->state + k);
	}
	return grid;
}

// Makes the hourly positions of the Earth and the site for the whole grid, which the tracks of all its orbits share.
void planner_sky_grid_orbits(planner_sky_grid *grid) {
	planner_sky_ephemeris_cover(&grid->ephemeris, &grid->site, grid->start, grid->start + (time_t)(grid->count - 1) * PLANNER_SKY_STEP);
}

void planner_sky_grid_free(planner_sky_grid *grid) {
	if (grid != NULL) {
		planner_sky_ephemeris_free(&grid->ephemeris);
		indigo_safe_free(grid->state);
		indigo_safe_free(grid);
	}
}

static bool track_needs_moon(const planner_sky_track *track) {
	return track->task->has_moon_separation || track->task->has_moon_illumination;
}

static bool track_needs_sun(const planner_sky_track *track) {
	double limit;
	return planner_sky_twilight_limit(track->task, &limit) || track_needs_moon(track);
}

// The hourly positions of the track's orbit over the grid, with the shared ephemeris of the grid or, when it does not cover
// the grid, with one of its own.
static void track_orbit(planner_sky_track *track) {
	const planner_sky_grid *grid = track->grid;
	time_t end = grid->start + (time_t)(grid->count - 1) * PLANNER_SKY_STEP;
	int count = (int)((end - grid->start + PLANNER_SKY_ORBIT_STEP - 1) / PLANNER_SKY_ORBIT_STEP) + 1;
	planner_sky_ephemeris own = { 0 };
	const planner_sky_ephemeris *ephemeris = &grid->ephemeris;
	if (ephemeris->count < count) {
		planner_sky_ephemeris_cover(&own, &grid->site, grid->start, end);
		ephemeris = &own;
	}
	track->orbit_ra = indigo_safe_malloc(count * sizeof(double));
	track->orbit_dec = indigo_safe_malloc(count * sizeof(double));
	track->orbit_count = count;
	for (int i = 0; i < count; i++) {
		orbit_at_point(track->task, ephemeris, i, track->orbit_ra + i, track->orbit_dec + i);
	}
	planner_sky_ephemeris_free(&own);
	set_orbit_target(&track->target, grid->site.latitude, track->orbit_ra, track->orbit_dec, count, grid->start, grid->horizon_end);
}

// The position of date of the track's target at a time: constant for @target, for an orbit interpolated linearly between
// the hourly positions and computed outside of them.
void planner_sky_track_position(const planner_sky_track *track, time_t time, double *ra, double *dec) {
	*ra = track->target.ra;
	*dec = track->target.dec;
	if (track->orbit_ra == NULL) {
		return;
	}
	time_t offset = time - track->grid->start;
	int i = (int)(offset / PLANNER_SKY_ORBIT_STEP);
	double f = (double)(offset % PLANNER_SKY_ORBIT_STEP) / PLANNER_SKY_ORBIT_STEP;
	if (offset < 0 || i >= track->orbit_count || (i == track->orbit_count - 1 && f > 0)) {
		orbit_direct(track->task, &track->grid->site, time, ra, dec);
	} else if (f == 0) {
		*ra = track->orbit_ra[i];
		*dec = track->orbit_dec[i];
	} else {
		*ra = interpolate_hours(track->orbit_ra[i], track->orbit_ra[i + 1], f);
		*dec = track->orbit_dec[i] + f * (track->orbit_dec[i + 1] - track->orbit_dec[i]);
	}
}

static void track_sample(const planner_sky_track *track, const planner_sky_state *state, planner_sky_sample *sample) {
	planner_sky_target target = track->target;
	planner_sky_track_position(track, state->time, &target.ra, &target.dec);
	planner_sky_sample_at(&track->grid->site, &target, state, sample);
}

planner_sky_track *planner_sky_track_new(const planner_sky_grid *grid, const planner_task *task, const planner_sky_settings *settings) {
	planner_sky_track *track = indigo_safe_malloc(sizeof(planner_sky_track));
	track->grid = grid;
	track->task = task;
	track->settings = *settings;
	if (task->has_orbit) {
		track_orbit(track);
	} else {
		planner_sky_target_prepare(task, &grid->site, grid->start, &track->target);
	}
	if (track->target.valid) {
		track->sample = indigo_safe_malloc(grid->count * sizeof(planner_sky_sample));
	}
	track->check = indigo_safe_malloc(grid->count);
	for (int k = 0; k < grid->count; k++) {
		planner_sky_sample *sample = NULL;
		if (track->sample != NULL) {
			sample = track->sample + k;
			track_sample(track, grid->state + k, sample);
		}
		track->check[k] = (unsigned char)planner_sky_check_point(task, settings, grid->state + k, sample);
	}
	return track;
}

void planner_sky_track_free(planner_sky_track *track) {
	if (track != NULL) {
		indigo_safe_free(track->orbit_ra);
		indigo_safe_free(track->orbit_dec);
		indigo_safe_free(track->sample);
		indigo_safe_free(track->check);
		indigo_safe_free(track);
	}
}

// The grid index of a time on the grid, or -1.
static int grid_index(const planner_sky_grid *grid, time_t time) {
	time_t offset = time - grid->start;
	if (offset < 0 || offset % PLANNER_SKY_STEP != 0 || offset / PLANNER_SKY_STEP >= grid->count) {
		return -1;
	}
	return (int)(offset / PLANNER_SKY_STEP);
}

// The point check at any time: from the grid on a grid point, otherwise evaluated for the instant, with the Sun and the
// Moon interpolated between the neighbouring grid points inside the grid and from the series outside of it.
static planner_sky_check track_check_at(const planner_sky_track *track, time_t time, double *altitude) {
	const planner_sky_grid *grid = track->grid;
	int k = grid_index(grid, time);
	if (k >= 0) {
		if (altitude != NULL) {
			*altitude = track->sample != NULL ? track->sample[k].altitude : 0;
		}
		return (planner_sky_check)track->check[k];
	}
	planner_sky_state state;
	time_t offset = time - grid->start;
	if (offset > 0 && offset / PLANNER_SKY_STEP + 1 < grid->count) {
		interpolated_state(grid, (int)(offset / PLANNER_SKY_STEP), time, track_needs_sun(track), track_needs_moon(track), &state);
	} else {
		compute_state(&grid->site, time, track_needs_sun(track), track_needs_moon(track), &state);
	}
	planner_sky_sample sample = { 0 };
	if (track->target.valid) {
		track_sample(track, &state, &sample);
	}
	if (altitude != NULL) {
		*altitude = sample.altitude;
	}
	return planner_sky_check_point(track->task, &track->settings, &state, track->target.valid ? &sample : NULL);
}

// The angular distance along a linear RA/Dec interpolation is bounded by the sum of its
// shorter RA arc and its Dec change. Allow for roundoff in separations near 0 and 180 degrees.
static double angular_travel(double ra1, double dec1, double ra2, double dec2) {
	return 15.0 * fabs(remainder(ra2 - ra1, 24.0)) + fabs(dec2 - dec1) + 0.00001;
}

// Even equal checks at both ends can hide a gap or an opening. Skip the interior only if
// no active constraint can change, using the same left grid point for off-grid run starts.
static bool refine_cell(const planner_sky_track *track, time_t base) {
	const planner_task *task = track->task;
	if (task->window_nightly) {
		long second = (long)(((base % PLANNER_SKY_DAY) + PLANNER_SKY_DAY) % PLANNER_SKY_DAY);
		long opening = (task->nightly_start * 60L - second + PLANNER_SKY_DAY) % PLANNER_SKY_DAY;
		long closing = (task->nightly_end * 60L - second + PLANNER_SKY_DAY) % PLANNER_SKY_DAY;
		if (opening <= PLANNER_SKY_STEP || closing <= PLANNER_SKY_STEP) {
			return true;
		}
	} else if ((task->has_window_start && base < task->window_start && task->window_start <= base + PLANNER_SKY_STEP) || (task->has_window_end && base <= task->window_end && task->window_end < base + PLANNER_SKY_STEP)) {
		return true;
	}
	const planner_sky_grid *grid = track->grid;
	time_t k = (base - grid->start) / PLANNER_SKY_STEP;
	if (k + 1 >= grid->count) {
		// Direct ephemerides outside the grid have no interpolation bound.
		return true;
	}
	// LST advances less than 1.01 hours per hour. Altitude can change by at most
	// this rotation plus the motion of the body itself, even at culmination.
	const double rotation = 15.0 * 1.01 * PLANNER_SKY_STEP / 3600.0;
	double motion = 0;
	if (task->has_orbit) {
		// Each minute lies wholly within one hourly interpolation segment.
		time_t i = (base - grid->start) / PLANNER_SKY_ORBIT_STEP;
		motion = angular_travel(track->orbit_ra[i], track->orbit_dec[i], track->orbit_ra[i + 1], track->orbit_dec[i + 1]) * PLANNER_SKY_STEP / PLANNER_SKY_ORBIT_STEP;
	}
	const planner_sky_sample *sample = track->sample != NULL ? track->sample + k : NULL;
	if (sample != NULL) {
		double reach = rotation + motion;
		double altitude = sample->altitude;
		if (fabs(altitude) <= reach || fabs(altitude - minimum_altitude(task, &track->settings)) <= reach || fabs(altitude - maximum_altitude(task, &track->settings)) <= reach) {
			return true;
		}
		// Airmass decreases on [0, 90]. A cell below the horizon fails regardless of airmass.
		if (task->has_airmass && altitude > 0 && indigo_airmass(fmin(90, altitude + reach)) <= task->airmass && task->airmass <= indigo_airmass(altitude - reach)) {
			return true;
		}
		if (task->has_hour_angle && (fabs(remainder(sample->hour_angle - task->hour_angle_from, 24.0)) <= reach / 15.0 || fabs(remainder(sample->hour_angle - task->hour_angle_to, 24.0)) <= reach / 15.0)) {
			return true;
		}
	}
	const planner_sky_state *left = grid->state + k, *right = left + 1;
	double limit;
	bool twilight = planner_sky_twilight_limit(task, &limit);
	if (!twilight && !track_needs_moon(track)) {
		return false;
	}
	double sun = angular_travel(left->sun_ra, left->sun_dec, right->sun_ra, right->sun_dec);
	if (twilight && fabs(left->sun_altitude - limit) <= rotation + sun) {
		return true;
	}
	if (track_needs_moon(track)) {
		double moon = angular_travel(left->moon_ra, left->moon_dec, right->moon_ra, right->moon_dec);
		if (fabs(left->moon_altitude) <= rotation + moon) {
			return true;
		}
		if (left->moon_altitude <= 0) {
			return false;
		}
		// Elongation changes by at most both motions combined. Illumination changes
		// by at most 50 percentage points per radian and the separation limit falls with age.
		double elongation = sun + moon;
		if (task->has_moon_illumination && fabs(100.0 * left->illumination - task->moon_illumination) <= 50.0 * radians(elongation)) {
			return true;
		}
		if (sample != NULL && task->has_moon_separation) {
			double age = PLANNER_SKY_SYNODIC_MONTH * elongation / 360.0;
			double low = planner_sky_moon_limit(task->moon_separation, task->has_moon_width, task->moon_width, left->moon_age + age);
			double high = planner_sky_moon_limit(task->moon_separation, task->has_moon_width, task->moon_width, fmax(0, left->moon_age - age));
			return sample->moon_separation + moon + motion >= low && sample->moon_separation - moon - motion <= high;
		}
	}
	return false;
}

static time_t next_sample(const planner_sky_track *track, time_t time, time_t end) {
	time_t base = time - (time - track->grid->start) % PLANNER_SKY_STEP;
	if (refine_cell(track, base)) {
		return time + 1;
	}
	time_t next = base + PLANNER_SKY_STEP;
	return next < end ? next : end;
}

planner_sky_check planner_sky_check_run(const planner_sky_track *track, time_t start, time_t end, time_t horizon_end, bool *later) {
	const planner_sky_grid *grid = track->grid;
	const planner_task *task = track->task;
	if (later != NULL) {
		*later = false;
	}
	if (start < grid->start || end < start || end > horizon_end) {
		return PLANNER_SKY_HORIZON;
	}
	if (!task->window_nightly) {
		if (task->has_window_start && start < task->window_start) {
			return PLANNER_SKY_WINDOW_NOT_OPEN;
		}
		if (task->has_window_end && end > task->window_end) {
			return PLANNER_SKY_WINDOW_ENDS;
		}
	}
	planner_sky_check check = track_check_at(track, start, NULL);
	if (check != PLANNER_SKY_OK) {
		return check;
	}
	time_t time = start;
	while (time < end && check == PLANNER_SKY_OK) {
		time = next_sample(track, time, end);
		check = track_check_at(track, time, NULL);
	}
	if (check != PLANNER_SKY_OK && later != NULL) {
		*later = true;
	}
	return check;
}

// Extend the known feasible run to its first failing second. Probing disjoint short runs could skip a gap.
time_t planner_sky_latest_start(const planner_sky_track *track, time_t start, time_t duration, time_t horizon_end) {
	time_t end = start + duration;
	while (end < horizon_end) {
		time_t next = next_sample(track, end, horizon_end);
		if (track_check_at(track, next, NULL) != PLANNER_SKY_OK) {
			return next - 1 - duration;
		}
		end = next;
	}
	return end - duration;
}

static void append_span(planner_sky_span **spans, int *count, int *allocated, time_t start, time_t end) {
	if (*count == *allocated) {
		*allocated = *allocated ? 2 * *allocated : 8;
		*spans = indigo_safe_realloc(*spans, *allocated * sizeof(planner_sky_span));
	}
	(*spans)[(*count)++] = (planner_sky_span){ start, end };
}

// Use the same samples as the run check. In any cell that can change, the samples are one second apart.
int planner_sky_track_spans(const planner_sky_track *track, time_t horizon_end, planner_sky_span **spans) {
	time_t time = track->grid->start;
	*spans = NULL;
	if (horizon_end < time) {
		return 0;
	}
	int count = 0, allocated = 0;
	bool inside = track->check[0] == PLANNER_SKY_OK;
	time_t start = time;
	while (time < horizon_end) {
		time = next_sample(track, time, horizon_end);
		bool good = track_check_at(track, time, NULL) == PLANNER_SKY_OK;
		if (good != inside) {
			if (good) {
				start = time;
			} else {
				append_span(spans, &count, &allocated, start, time - 1);
			}
			inside = good;
		}
	}
	if (inside) {
		append_span(spans, &count, &allocated, start, horizon_end);
	}
	return count;
}

static double point_quality(const planner_sky_track *track, double altitude) {
	double transit = track->target.transit_altitude;
	if (transit <= 0 || altitude <= 0) {
		return 0;
	}
	double quality = 100.0 * altitude / transit;
	return quality > 100.0 ? 100.0 : quality;
}

double planner_sky_quality(const planner_sky_track *track, time_t start, time_t end) {
	if (!track->target.valid) {
		return 0;
	}
	const planner_sky_grid *grid = track->grid;
	time_t first = start > grid->start ? (start - grid->start + PLANNER_SKY_STEP - 1) / PLANNER_SKY_STEP : 0;
	time_t last = end >= grid->start ? (end - grid->start) / PLANNER_SKY_STEP : -1;
	double sum = 0, altitude;
	int count = 0;
	for (time_t k = first; k <= last; k++) {
		track_check_at(track, grid->start + k * PLANNER_SKY_STEP, &altitude);
		sum += point_quality(track, altitude);
		count++;
	}
	if (count == 0) {
		track_check_at(track, start, &altitude);
		return point_quality(track, altitude);
	}
	return sum / count;
}
