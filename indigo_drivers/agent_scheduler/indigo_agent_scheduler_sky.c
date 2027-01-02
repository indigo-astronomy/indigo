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
 \file indigo_agent_scheduler_sky.c
 */

#include <stdio.h>
#include <string.h>
#include <math.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigo_align.h>
#include <indigo/indigocat/indigocat_solar_system.h>
#include <indigo/indigocat/indigocat_transform.h>
#include <indigo/indigocat/indigocat_dynamical_time.h>
#include <indigo/indigocat/indigocat_orbit.h>

#include "indigo_agent_scheduler_sky.h"

#define SYNODIC_HALF_MONTH	14.765
#define DAY									86400

static double angular_distance(double ra1, double dec1, double ra2, double dec2) {
	// RA in hours, Dec in degrees, result in degrees
	double d1 = dec1 * DEG2RAD, d2 = dec2 * DEG2RAD;
	double dra = (ra1 - ra2) * 15 * DEG2RAD;
	double c = sin(d1) * sin(d2) + cos(d1) * cos(d2) * cos(dra);
	if (c > 1) {
		c = 1;
	} else if (c < -1) {
		c = -1;
	}
	return acos(c) * RAD2DEG;
}

static double normalize_hour_angle(double ha) {
	ha = fmod(ha, 24);
	if (ha < -12) {
		ha += 24;
	} else if (ha >= 12) {
		ha -= 24;
	}
	return ha;
}

// the Moon theory is expensive, so the Sun and the Moon are computed every SOLAR_SYSTEM_STEP grid points
// and interpolated linearly; the Moon moves about 0.5 degrees in an hour, the error is far below the limits
#define SOLAR_SYSTEM_STEP	12

static double interpolate_ra(double ra1, double ra2, double fraction) {
	double delta = ra2 - ra1;
	if (delta > 12) {
		delta -= 24;
	} else if (delta < -12) {
		delta += 24;
	}
	double ra = ra1 + delta * fraction;
	if (ra < 0) {
		ra += 24;
	} else if (ra >= 24) {
		ra -= 24;
	}
	return ra;
}

static void solar_system(time_t t, double *sun_ra, double *sun_dec, double *moon_ra, double *moon_dec) {
	double jd = UT2JD(t);
	equatorial_coords_s sun, moon;
	indigocat_sun_equatorial_coords(jd, &sun);
	// the full ELP2000/82 theory dominates the grid build; the coarse call is within about 3.5 arcsec and about 50x faster
	indigocat_moon_equatorial_coords_coarse(jd, &moon);
	// indigocat returns J2000 coordinates, indigo_radec_to_altaz() needs coordinates of date
	double eq = indigo_eq_of_date(jd);
	indigo_spherical_point_t sun_j2000 = { sun.ra * DEG2RAD, sun.dec * DEG2RAD, 1 };
	indigo_spherical_point_t sun_date = indigo_precess(&sun_j2000, 2000.0, eq);
	indigo_spherical_point_t moon_j2000 = { moon.ra * DEG2RAD, moon.dec * DEG2RAD, 1 };
	indigo_spherical_point_t moon_date = indigo_precess(&moon_j2000, 2000.0, eq);
	*sun_ra = sun_date.a * RAD2DEG / 15.0;
	*sun_dec = sun_date.d * RAD2DEG;
	*moon_ra = moon_date.a * RAD2DEG / 15.0;
	*moon_dec = moon_date.d * RAD2DEG;
}

// the Sun and Moon altitudes, the Moon position, phase and illumination and the sidereal time on count points every step seconds from start, the Sun and the Moon computed every solar_step points and interpolated
static void solar_system_fill(time_t start, int step, int count, int solar_step, double latitude, double longitude, double elevation, double *sun_altitude, double *moon_altitude, double *moon_ra_out, double *moon_dec_out, double *moon_days_from_full, double *moon_illumination, double *lst) {
	double sun_ra[2] = { 0, 0 }, sun_dec[2] = { 0, 0 }, moon_ra[2] = { 0, 0 }, moon_dec[2] = { 0, 0 };
	solar_system(start, sun_ra + 1, sun_dec + 1, moon_ra + 1, moon_dec + 1);
	for (int i = 0; i < count; i++) {
		time_t t = start + (time_t)i * step;
		int phase = i % solar_step;
		if (phase == 0) {
			sun_ra[0] = sun_ra[1];
			sun_dec[0] = sun_dec[1];
			moon_ra[0] = moon_ra[1];
			moon_dec[0] = moon_dec[1];
			solar_system(t + solar_step * step, sun_ra + 1, sun_dec + 1, moon_ra + 1, moon_dec + 1);
		}
		double fraction = (double)phase / solar_step;
		double sun_ra_t = interpolate_ra(sun_ra[0], sun_ra[1], fraction);
		double sun_dec_t = sun_dec[0] + (sun_dec[1] - sun_dec[0]) * fraction;
		moon_ra_out[i] = interpolate_ra(moon_ra[0], moon_ra[1], fraction);
		moon_dec_out[i] = moon_dec[0] + (moon_dec[1] - moon_dec[0]) * fraction;
		double az;
		indigo_radec_to_altaz(sun_ra_t, sun_dec_t, &t, latitude, longitude, elevation, sun_altitude + i, &az);
		indigo_radec_to_altaz(moon_ra_out[i], moon_dec_out[i], &t, latitude, longitude, elevation, moon_altitude + i, &az);
		double elongation = angular_distance(sun_ra_t, sun_dec_t, moon_ra_out[i], moon_dec_out[i]);
		// the elongation is symmetric about full moon, which is all the constraints need
		moon_days_from_full[i] = (180 - elongation) / 180 * SYNODIC_HALF_MONTH;
		moon_illumination[i] = (1 - cos(elongation * DEG2RAD)) / 2 * 100;
		lst[i] = indigo_lst(&t, longitude);
	}
}

void indigo_scheduler_sky_build(scheduler_sky_grid *sky, time_t start, double latitude, double longitude, double elevation) {
	sky->latitude = latitude;
	sky->longitude = longitude;
	sky->elevation = elevation;
	sky->min_altitude = 0;
	sky->max_altitude = 90;
	sky->start = start - start % SCHEDULER_GRID_STEP;
	solar_system_fill(sky->start, SCHEDULER_GRID_STEP, SCHEDULER_GRID_POINTS, SOLAR_SYSTEM_STEP, latitude, longitude, elevation, sky->sun_altitude, sky->moon_altitude, sky->moon_ra, sky->moon_dec, sky->moon_days_from_full, sky->moon_illumination, sky->lst);
	sky->earth_valid = false;
	sky->valid = true;
}

// the Earth of the sample s of a grid starting at start with samples every step seconds
static void earth_sample(time_t start, int step, int s, cartesian_coords_s *earth) {
	indigocat_earth_heliocentric_j2000(indigocat_jd_to_jde(UT2JD(start + (time_t)s * step)), earth);
}

void indigo_scheduler_sky_earth_build(scheduler_sky_grid *sky) {
	if (!sky->valid) {
		return;
	}
	for (int s = 0; s < SCHEDULER_ORBIT_SAMPLES; s++) {
		earth_sample(sky->start, SCHEDULER_ORBIT_STEP * SCHEDULER_GRID_STEP, s, sky->earth + s);
	}
	sky->earth_valid = true;
}

// the geocentric astrometric position of the orbit at the sample s, precessed to the equinox eq; RA in hours
static void orbit_sample(const scheduler_header *header, time_t start, int step, int s, const cartesian_coords_s *earth, double eq, double *ra, double *dec) {
	indigocat_orbit_position_s position;
	indigocat_orbit_astrometric(&header->orbit, UT2JD(start + (time_t)s * step), earth, NULL, &position);
	*ra = position.ra / 15.0;
	*dec = position.dec;
	indigo_j2k_to_eq(eq, ra, dec);
}

// the target grid of a task with @orbit: the positions on the orbit samples, interpolated linearly between them like the Moon
static void orbit_target_build(const scheduler_sky_grid *sky, const scheduler_header *header, scheduler_target_grid *target) {
	if (!sky->earth_valid) {
		return;
	}
	double ra[SCHEDULER_ORBIT_SAMPLES], dec[SCHEDULER_ORBIT_SAMPLES];
	// coordinates of the date of the grid, as for a fixed target
	double eq = indigo_eq_of_date(UT2JD(sky->start));
	target->transit_altitude = -90;
	for (int s = 0; s < SCHEDULER_ORBIT_SAMPLES; s++) {
		orbit_sample(header, sky->start, SCHEDULER_ORBIT_STEP * SCHEDULER_GRID_STEP, s, sky->earth + s, eq, ra + s, dec + s);
		double culmination = 90 - fabs(sky->latitude - dec[s]);
		if (culmination > target->transit_altitude) {
			target->transit_altitude = culmination;
		}
	}
	for (int i = 0; i < SCHEDULER_GRID_POINTS; i++) {
		int s = i / SCHEDULER_ORBIT_STEP;
		if (s > SCHEDULER_ORBIT_SAMPLES - 2) {
			s = SCHEDULER_ORBIT_SAMPLES - 2;
		}
		double fraction = (double)(i - s * SCHEDULER_ORBIT_STEP) / SCHEDULER_ORBIT_STEP;
		double ra_i = interpolate_ra(ra[s], ra[s + 1], fraction);
		double dec_i = dec[s] + (dec[s + 1] - dec[s]) * fraction;
		time_t t = sky->start + (time_t)i * SCHEDULER_GRID_STEP;
		double az;
		indigo_radec_to_altaz(ra_i, dec_i, &t, sky->latitude, sky->longitude, sky->elevation, target->altitude + i, &az);
		target->hour_angle[i] = normalize_hour_angle(sky->lst[i] - ra_i);
		target->moon_separation[i] = angular_distance(ra_i, dec_i, sky->moon_ra[i], sky->moon_dec[i]);
	}
	target->start = sky->start;
	target->valid = true;
}

void indigo_scheduler_target_build(const scheduler_sky_grid *sky, const scheduler_header *header, scheduler_target_grid *target) {
	target->valid = false;
	if (!sky->valid || !header->has_target) {
		return;
	}
	if (header->has_orbit) {
		orbit_target_build(sky, header, target);
		return;
	}
	double ra = header->ra, dec = header->dec;
	// coordinates of the date of the grid, not of the wall clock, so a plan depends only on its inputs
	indigo_j2k_to_eq(indigo_eq_of_date(UT2JD(sky->start)), &ra, &dec);
	target->transit_altitude = 90 - fabs(sky->latitude - dec);
	for (int i = 0; i < SCHEDULER_GRID_POINTS; i++) {
		time_t t = sky->start + (time_t)i * SCHEDULER_GRID_STEP;
		double az;
		indigo_radec_to_altaz(ra, dec, &t, sky->latitude, sky->longitude, sky->elevation, target->altitude + i, &az);
		target->hour_angle[i] = normalize_hour_angle(sky->lst[i] - ra);
		target->moon_separation[i] = angular_distance(ra, dec, sky->moon_ra[i], sky->moon_dec[i]);
	}
	target->start = sky->start;
	target->valid = true;
}

bool indigo_scheduler_sky_covers(const scheduler_sky_grid *sky, time_t from, time_t to) {
	return sky->valid && from >= sky->start && to <= sky->start + (time_t)(SCHEDULER_GRID_POINTS - 1) * SCHEDULER_GRID_STEP;
}

double indigo_scheduler_moon_limit(double separation, double width, double days_from_full) {
	if (width <= 0) {
		return separation;
	}
	double x = days_from_full / width;
	return separation / (1 + x * x);
}

static bool needs_sky(const scheduler_header *header) {
	return header->has_target || header->twilight != SCHEDULER_TWILIGHT_NONE;
}

// the sky constraints of a task at one point of a sky or lookahead grid, from the values there; the target values are read only for a task with @target
static bool point_ok(const scheduler_header *header, double min_altitude, double max_altitude, double sun_altitude, double moon_altitude, double moon_days_from_full, double moon_illumination, double altitude, double hour_angle, double moon_separation, const char **reason) {
	static const double twilight_limit[] = { 90, -6, -12, -18 };
	static const char *twilight_reason[] = { "", "sun above -6°", "sun above -12°", "sun above -18°" };
	if (header->twilight != SCHEDULER_TWILIGHT_NONE && sun_altitude >= twilight_limit[header->twilight]) {
		*reason = twilight_reason[header->twilight];
		return false;
	}
	if (!header->has_target) {
		return true;
	}
	if (altitude <= 0) {
		*reason = "target below the horizon";
		return false;
	}
	if (altitude < min_altitude || (header->has_min_altitude && altitude < header->min_altitude)) {
		*reason = "target below the altitude limit";
		return false;
	}
	if (altitude > max_altitude) {
		*reason = "target above the altitude limit";
		return false;
	}
	if (header->has_max_airmass && indigo_airmass(altitude) > header->max_airmass) {
		*reason = "airmass too high";
		return false;
	}
	if (header->has_ha) {
		double ha = hour_angle;
		bool inside = header->ha_from <= header->ha_to ? (ha >= header->ha_from && ha <= header->ha_to) : (ha >= header->ha_from || ha <= header->ha_to);
		if (!inside) {
			*reason = "hour angle out of range";
			return false;
		}
	}
	// the moon brightens the sky only above the horizon
	if (moon_altitude > 0) {
		if (header->has_moon && moon_separation < indigo_scheduler_moon_limit(header->moon_separation, header->moon_width, moon_days_from_full)) {
			*reason = "too close to the moon";
			return false;
		}
		if (header->has_illumination && moon_illumination > header->max_illumination) {
			*reason = "moon too bright";
			return false;
		}
	}
	return true;
}

bool indigo_scheduler_sky_point_ok(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, int index, const char **reason) {
	bool known = header->has_target;
	return point_ok(header, sky->min_altitude, sky->max_altitude, sky->sun_altitude[index], sky->moon_altitude[index], sky->moon_days_from_full[index], sky->moon_illumination[index], known ? target->altitude[index] : 0, known ? target->hour_angle[index] : 0, known ? target->moon_separation[index] : 0, reason);
}

// the verdict on the altitudes at the upper and the lower culmination; nights is the span of the culminations of an orbit, 0 for a fixed target
static scheduler_reachability reachability_verdict(const scheduler_sky_grid *sky, const scheduler_header *header, double upper, double lower, int nights, char *reason, size_t size) {
	bool own_floor = header->has_min_altitude && header->min_altitude > sky->min_altitude;
	double minimum = own_floor ? header->min_altitude : sky->min_altitude;
	if (upper <= 0) {
		if (nights > 0) {
			snprintf(reason, size, "stays below the horizon in the next %d nights", nights);
		} else {
			snprintf(reason, size, "never rises above the horizon");
		}
		return SCHEDULER_UNREACHABLE_HORIZON;
	}
	if (upper < minimum) {
		if (nights > 0) {
			snprintf(reason, size, "culminates at most at %.1f° in the next %d nights, below the %s %g°", upper, nights, own_floor ? "task's @altitude" : "minimum altitude", minimum);
		} else {
			snprintf(reason, size, "culminates at %.1f°, below the %s %g°", upper, own_floor ? "task's @altitude" : "minimum altitude", minimum);
		}
		return SCHEDULER_UNREACHABLE_LOW;
	}
	if (lower > sky->max_altitude) {
		if (nights > 0) {
			snprintf(reason, size, "never below %.1f° in the next %d nights, above the maximum altitude %g°", lower, nights, sky->max_altitude);
		} else {
			snprintf(reason, size, "never below %.1f°, above the maximum altitude %g°", lower, sky->max_altitude);
		}
		return SCHEDULER_UNREACHABLE_HIGH;
	}
	return SCHEDULER_REACHABLE;
}

scheduler_reachability indigo_scheduler_reachability(const scheduler_sky_grid *sky, const scheduler_header *header, char *reason, size_t size) {
	if (!header->has_target) {
		return SCHEDULER_REACHABLE;
	}
	if (header->has_min_altitude && sky->max_altitude <= header->min_altitude) {
		snprintf(reason, size, "maximum altitude %g° is not above the task's @altitude %g°", sky->max_altitude, header->min_altitude);
		return SCHEDULER_UNREACHABLE_RANGE;
	}
	if (!sky->valid) {
		return SCHEDULER_REACHABLE;
	}
	double ra = header->ra, dec = header->dec;
	// coordinates of the date of the grid, not of the wall clock, so a plan depends only on its inputs
	indigo_j2k_to_eq(indigo_eq_of_date(UT2JD(sky->start)), &ra, &dec);
	// the altitudes at the upper and the lower culmination, in both hemispheres
	double upper = 90 - fabs(sky->latitude - dec);
	double lower = fabs(sky->latitude + dec) - 90;
	return reachability_verdict(sky, header, upper, lower, 0, reason, size);
}

scheduler_reachability indigo_scheduler_orbit_reachability(const scheduler_lookahead_grid *grid, const scheduler_sky_grid *sky, const scheduler_header *header, char *reason, size_t size) {
	if (!header->has_orbit) {
		return SCHEDULER_REACHABLE;
	}
	if (header->has_min_altitude && sky->max_altitude <= header->min_altitude) {
		snprintf(reason, size, "maximum altitude %g° is not above the task's @altitude %g°", sky->max_altitude, header->min_altitude);
		return SCHEDULER_UNREACHABLE_RANGE;
	}
	if (!sky->valid || !grid->valid || !grid->earth_valid) {
		return SCHEDULER_REACHABLE;
	}
	// the extreme culminations of the samples over the nights of the grid
	double eq = indigo_eq_of_date(UT2JD(grid->start));
	double upper = -90, lower = 90;
	int samples = (grid->points - 1) / SCHEDULER_LOOKAHEAD_ORBIT_STEP + 1;
	for (int s = 0; s < samples; s++) {
		double ra, dec;
		orbit_sample(header, grid->start, SCHEDULER_LOOKAHEAD_ORBIT_STEP * SCHEDULER_LOOKAHEAD_STEP, s, grid->earth + s, eq, &ra, &dec);
		double sample_upper = 90 - fabs(grid->latitude - dec);
		double sample_lower = fabs(grid->latitude + dec) - 90;
		if (sample_upper > upper) {
			upper = sample_upper;
		}
		if (sample_lower < lower) {
			lower = sample_lower;
		}
	}
	return reachability_verdict(sky, header, upper, lower, grid->nights, reason, size);
}

// the occurrence of a nightly window containing t, false if t is outside of the window
static bool nightly_occurrence(const scheduler_header *header, time_t t, time_t *occurrence_end) {
	int start = header->has_window_start ? header->window_start_minute : 0;
	int end = header->has_window_end ? header->window_end_minute : 1440;
	time_t day = t - (t % DAY);
	double minute = (double)(t % DAY) / 60;
	if (start < end) {
		if (minute >= start && minute < end) {
			*occurrence_end = day + end * 60;
			return true;
		}
		return false;
	}
	if (minute >= start) {
		*occurrence_end = day + DAY + end * 60;
		return true;
	}
	if (minute < end) {
		*occurrence_end = day + end * 60;
		return true;
	}
	return false;
}

bool indigo_scheduler_window_ok(const scheduler_header *header, time_t from, time_t to, const char **reason) {
	switch (header->window_kind) {
		case SCHEDULER_WINDOW_NONE:
			return true;
		case SCHEDULER_WINDOW_ABSOLUTE:
			if (header->has_window_start && from < header->window_start) {
				*reason = "window not open yet";
				return false;
			}
			if (header->has_window_end && to > header->window_end) {
				*reason = "window ends before the task can finish";
				return false;
			}
			return true;
		case SCHEDULER_WINDOW_NIGHTLY: {
			time_t occurrence_end;
			if (!nightly_occurrence(header, from, &occurrence_end)) {
				*reason = "outside of the nightly window";
				return false;
			}
			if (to > occurrence_end) {
				*reason = "nightly window ends before the task can finish";
				return false;
			}
			return true;
		}
	}
	return true;
}

bool indigo_scheduler_window_expired(const scheduler_header *header, time_t now) {
	return header->window_kind == SCHEDULER_WINDOW_ABSOLUTE && header->has_window_end && now >= header->window_end;
}

bool indigo_scheduler_interval_ok(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t from, time_t to, const char **reason) {
	if (!indigo_scheduler_window_ok(header, from, to, reason)) {
		return false;
	}
	if (!needs_sky(header)) {
		return true;
	}
	if (!sky->valid || (header->has_target && (!target->valid || target->start != sky->start))) {
		*reason = "site coordinates unknown";
		return false;
	}
	if (!indigo_scheduler_sky_covers(sky, from, to)) {
		*reason = "beyond the forecast";
		return false;
	}
	int first = (int)((from - sky->start) / SCHEDULER_GRID_STEP);
	int last = (int)((to - sky->start + SCHEDULER_GRID_STEP - 1) / SCHEDULER_GRID_STEP);
	if (last >= SCHEDULER_GRID_POINTS) {
		last = SCHEDULER_GRID_POINTS - 1;
	}
	for (int i = first; i <= last; i++) {
		if (!indigo_scheduler_sky_point_ok(sky, target, header, i, reason)) {
			return false;
		}
	}
	return true;
}

// the end of the forecast that limits a search for the next start: the sky grid, or two days for a task without sky constraints
static time_t search_end(const scheduler_sky_grid *sky, const scheduler_header *header, time_t from) {
	return needs_sky(header) && sky->valid ? sky->start + (time_t)(SCHEDULER_GRID_POINTS - 1) * SCHEDULER_GRID_STEP : from + 2 * DAY;
}

time_t indigo_scheduler_search_end(const scheduler_sky_grid *sky, const scheduler_header *header, time_t from) {
	return search_end(sky, header, from);
}

// the next start tried after t: the time window is exact, so its opening between t and next is a candidate of its own
static time_t next_candidate(const scheduler_header *header, time_t t, time_t next) {
	if (!header->has_window_start) {
		// a nightly window without a start opens at midnight, a grid point
		return next;
	}
	time_t opening = header->window_start;
	if (header->window_kind == SCHEDULER_WINDOW_NIGHTLY) {
		opening = t - t % DAY + header->window_start_minute * 60;
		if (opening <= t) {
			opening += DAY;
		}
	}
	return opening > t && opening < next ? opening : next;
}

time_t indigo_scheduler_next_eligible(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t from, int duration, const char **reason) {
	const char *first_reason = NULL;
	time_t limit = search_end(sky, header, from);
	time_t t = from;
	while (t + duration <= limit) {
		const char *candidate_reason = NULL;
		if (indigo_scheduler_interval_ok(sky, target, header, t, t + duration, &candidate_reason)) {
			if (reason) {
				*reason = first_reason;
			}
			return t;
		}
		if (first_reason == NULL) {
			first_reason = candidate_reason;
		}
		t = next_candidate(header, t, t - t % SCHEDULER_GRID_STEP + SCHEDULER_GRID_STEP);
	}
	if (reason) {
		*reason = first_reason;
	}
	return 0;
}

int indigo_scheduler_time_to_set(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t from) {
	const char *reason;
	time_t t = from;
	while (t - from < SCHEDULER_SETTING_HORIZON) {
		time_t next = t - t % SCHEDULER_GRID_STEP + SCHEDULER_GRID_STEP;
		if (!indigo_scheduler_interval_ok(sky, target, header, t, next, &reason)) {
			return (int)(t - from);
		}
		t = next;
	}
	return SCHEDULER_SETTING_HORIZON;
}

void indigo_scheduler_points_build(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, scheduler_task_points *points) {
	points->valid = false;
	if (!sky->valid || (header->has_target && (target == NULL || !target->valid || target->start != sky->start))) {
		return;
	}
	points->next_bad[SCHEDULER_GRID_POINTS] = SCHEDULER_GRID_POINTS;
	points->next_good[SCHEDULER_GRID_POINTS] = SCHEDULER_GRID_POINTS;
	for (int i = SCHEDULER_GRID_POINTS - 1; i >= 0; i--) {
		const char *reason = NULL;
		if (needs_sky(header) && !indigo_scheduler_sky_point_ok(sky, target, header, i, &reason)) {
			points->next_bad[i] = i;
			points->next_good[i] = points->next_good[i + 1];
			points->reason[i] = reason;
		} else {
			points->next_bad[i] = points->next_bad[i + 1];
			points->next_good[i] = i;
			points->reason[i] = NULL;
		}
	}
	points->start = sky->start;
	points->valid = true;
	// the steps of the time to set of a task with a window, the same checks as the step loop of indigo_scheduler_points_time_to_set()
	points->next_bad_step[SCHEDULER_GRID_POINTS] = SCHEDULER_GRID_POINTS;
	if (header->window_kind != SCHEDULER_WINDOW_NONE && needs_sky(header)) {
		for (int k = SCHEDULER_GRID_POINTS - 1; k >= 0; k--) {
			const char *reason;
			time_t t = sky->start + (time_t)k * SCHEDULER_GRID_STEP;
			points->next_bad_step[k] = indigo_scheduler_points_ok(sky, points, header, t, t + SCHEDULER_GRID_STEP, &reason) ? points->next_bad_step[k + 1] : k;
		}
	}
}

bool indigo_scheduler_points_ok(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_header *header, time_t from, time_t to, const char **reason) {
	bool later;
	return indigo_scheduler_points_check(sky, points, header, from, to, reason, &later);
}

bool indigo_scheduler_points_check(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_header *header, time_t from, time_t to, const char **reason, bool *later) {
	*later = false;
	if (!indigo_scheduler_window_ok(header, from, to, reason)) {
		return false;
	}
	if (!needs_sky(header)) {
		return true;
	}
	if (!sky->valid || !points->valid || points->start != sky->start) {
		*reason = "site coordinates unknown";
		return false;
	}
	if (!indigo_scheduler_sky_covers(sky, from, to)) {
		*reason = "beyond the forecast";
		return false;
	}
	int first = (int)((from - sky->start) / SCHEDULER_GRID_STEP);
	int last = (int)((to - sky->start + SCHEDULER_GRID_STEP - 1) / SCHEDULER_GRID_STEP);
	if (last >= SCHEDULER_GRID_POINTS) {
		last = SCHEDULER_GRID_POINTS - 1;
	}
	int bad = points->next_bad[first];
	if (bad <= last) {
		*reason = points->reason[bad];
		*later = bad > first;
		return false;
	}
	return true;
}

time_t indigo_scheduler_points_next(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_header *header, time_t from, int duration, time_t limit, const char **reason) {
	const char *first_reason = NULL;
	time_t end = search_end(sky, header, from);
	if (limit == 0 || limit > end) {
		limit = end;
	}
	time_t t = from;
	while (t + duration <= limit) {
		const char *candidate_reason = NULL;
		if (indigo_scheduler_points_ok(sky, points, header, t, t + duration, &candidate_reason)) {
			if (reason) {
				*reason = first_reason;
			}
			return t;
		}
		if (first_reason == NULL) {
			first_reason = candidate_reason;
		}
		time_t next = t - t % SCHEDULER_GRID_STEP + SCHEDULER_GRID_STEP;
		// a failing sky point is skipped at once, the interval cannot contain it
		if (needs_sky(header) && sky->valid && points->valid && points->start == sky->start && t >= sky->start) {
			int first = (int)((t - sky->start) / SCHEDULER_GRID_STEP);
			int last = (int)((t + duration - sky->start + SCHEDULER_GRID_STEP - 1) / SCHEDULER_GRID_STEP);
			int bad = first < SCHEDULER_GRID_POINTS ? points->next_bad[first] : SCHEDULER_GRID_POINTS;
			if (bad <= last && bad < SCHEDULER_GRID_POINTS) {
				// every start up to the next passing point contains a failing point
				int good = points->next_good[bad];
				time_t after = sky->start + (time_t)good * SCHEDULER_GRID_STEP;
				if (after > next) {
					next = after;
				}
			}
		}
		t = next_candidate(header, t, next);
	}
	if (reason) {
		*reason = first_reason;
	}
	return 0;
}

int indigo_scheduler_points_time_to_set(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_header *header, time_t from) {
	const char *reason;
	// the same result in constant time when only the sky points can fail: the step from grid point k to k + 1 fails when point k or k + 1 fails
	if (header->window_kind == SCHEDULER_WINDOW_NONE && needs_sky(header) && sky->valid && points->valid && points->start == sky->start && from >= sky->start && from < sky->start + (time_t)(SCHEDULER_GRID_POINTS - 1) * SCHEDULER_GRID_STEP) {
		int first = (int)((from - sky->start) / SCHEDULER_GRID_STEP);
		int bad = points->next_bad[first];
		// without a failing point (bad is SCHEDULER_GRID_POINTS) the step from the last grid point fails, it leaves the grid
		int failing = bad <= first + 1 ? first : bad - 1;
		time_t fails_at = failing == first ? from : sky->start + (time_t)failing * SCHEDULER_GRID_STEP;
		return fails_at - from < SCHEDULER_SETTING_HORIZON ? (int)(fails_at - from) : SCHEDULER_SETTING_HORIZON;
	}
	// with a window the steps from grid points are looked up: the first step from from to the next grid point is checked, the following ones start at grid points
	if (header->window_kind != SCHEDULER_WINDOW_NONE && needs_sky(header) && sky->valid && points->valid && points->start == sky->start && from >= sky->start && from < sky->start + (time_t)(SCHEDULER_GRID_POINTS - 1) * SCHEDULER_GRID_STEP) {
		time_t next = from - from % SCHEDULER_GRID_STEP + SCHEDULER_GRID_STEP;
		if (!indigo_scheduler_points_ok(sky, points, header, from, next, &reason)) {
			return 0;
		}
		int k = (int)((next - sky->start) / SCHEDULER_GRID_STEP);
		int bad = points->next_bad_step[k];
		// past the grid every step fails, beyond the forecast
		time_t fails_at = sky->start + (time_t)bad * SCHEDULER_GRID_STEP;
		return fails_at - from < SCHEDULER_SETTING_HORIZON ? (int)(fails_at - from) : SCHEDULER_SETTING_HORIZON;
	}
	// without a window and without the sky no step can fail
	if (header->window_kind == SCHEDULER_WINDOW_NONE && !needs_sky(header)) {
		return SCHEDULER_SETTING_HORIZON;
	}
	time_t t = from;
	while (t - from < SCHEDULER_SETTING_HORIZON) {
		time_t next = t - t % SCHEDULER_GRID_STEP + SCHEDULER_GRID_STEP;
		if (!indigo_scheduler_points_ok(sky, points, header, t, next, &reason)) {
			return (int)(t - from);
		}
		t = next;
	}
	return SCHEDULER_SETTING_HORIZON;
}

time_t indigo_scheduler_night_end(const scheduler_sky_grid *sky, time_t now) {
	if (sky->valid && indigo_scheduler_sky_covers(sky, now, now)) {
		int i = (int)((now - sky->start) / SCHEDULER_GRID_STEP);
		// during the day, the night ends at the sunrise after the next sunset
		while (i < SCHEDULER_GRID_POINTS && sky->sun_altitude[i] >= 0) {
			i++;
		}
		while (i < SCHEDULER_GRID_POINTS && sky->sun_altitude[i] < 0) {
			i++;
		}
		if (i < SCHEDULER_GRID_POINTS) {
			return sky->start + (time_t)i * SCHEDULER_GRID_STEP;
		}
	}
	return now + DAY;
}

// the Sun and the Moon every 3 hours of the lookahead grid, interpolated between; the Moon moves about 1.5 degrees in that time, a coarse count needs no more
#define LOOKAHEAD_SOLAR_STEP	(3 * 3600 / SCHEDULER_LOOKAHEAD_STEP)

void indigo_scheduler_lookahead_build(scheduler_lookahead_grid *grid, time_t start, double latitude, double longitude, double elevation, int nights) {
	if (nights < 1) {
		nights = 1;
	} else if (nights > SCHEDULER_LOOKAHEAD_MAX_NIGHTS) {
		nights = SCHEDULER_LOOKAHEAD_MAX_NIGHTS;
	}
	grid->latitude = latitude;
	grid->longitude = longitude;
	grid->elevation = elevation;
	grid->nights = nights;
	grid->start = start - start % SCHEDULER_LOOKAHEAD_STEP;
	// the nights are separated by the local mean noons, at UTC 12 h minus the longitude in hours
	time_t noon_offset = (time_t)(43200 - longitude * 240);
	time_t from = grid->start - noon_offset;
	time_t noon = from - ((from % DAY) + DAY) % DAY + noon_offset;
	grid->night_start[0] = 0;
	for (int n = 1; n <= nights; n++) {
		time_t boundary = noon + (time_t)n * DAY;
		grid->night_start[n] = (int)((boundary - grid->start + SCHEDULER_LOOKAHEAD_STEP - 1) / SCHEDULER_LOOKAHEAD_STEP);
	}
	// 12 hours after the last night for the runs that end in its morning
	grid->points = grid->night_start[nights] + 12 * 3600 / SCHEDULER_LOOKAHEAD_STEP + 1;
	if (grid->points > SCHEDULER_LOOKAHEAD_POINTS) {
		grid->points = SCHEDULER_LOOKAHEAD_POINTS;
	}
	solar_system_fill(grid->start, SCHEDULER_LOOKAHEAD_STEP, grid->points, LOOKAHEAD_SOLAR_STEP, latitude, longitude, elevation, grid->sun_altitude, grid->moon_altitude, grid->moon_ra, grid->moon_dec, grid->moon_days_from_full, grid->moon_illumination, grid->lst);
	grid->earth_valid = false;
	grid->valid = true;
}

void indigo_scheduler_lookahead_earth_build(scheduler_lookahead_grid *grid) {
	if (!grid->valid) {
		return;
	}
	// up to the sample at or after the last point
	int samples = (grid->points - 1) / SCHEDULER_LOOKAHEAD_ORBIT_STEP + 2;
	if (samples > SCHEDULER_LOOKAHEAD_ORBIT_SAMPLES) {
		samples = SCHEDULER_LOOKAHEAD_ORBIT_SAMPLES;
	}
	for (int s = 0; s < samples; s++) {
		earth_sample(grid->start, SCHEDULER_LOOKAHEAD_ORBIT_STEP * SCHEDULER_LOOKAHEAD_STEP, s, grid->earth + s);
	}
	grid->earth_valid = true;
}

// next_bad[k] of a valid lookahead grid: the first grid point at or after k on which a sky constraint fails or which lies outside of the window; the target is computed only for a task with @target
static void lookahead_fill(const scheduler_lookahead_grid *grid, const scheduler_sky_grid *sky, const scheduler_header *header, int *next_bad) {
	double ra = header->ra, dec = header->dec;
	// coordinates of the date of the grid, as on the target grid
	indigo_j2k_to_eq(indigo_eq_of_date(UT2JD(grid->start)), &ra, &dec);
	double sin_latitude = sin(grid->latitude * DEG2RAD), cos_latitude = cos(grid->latitude * DEG2RAD);
	double sin_dec = sin(dec * DEG2RAD), cos_dec = cos(dec * DEG2RAD);
	next_bad[grid->points] = grid->points;
	// an orbit is computed on the two samples around the point, the loop goes backwards so the earlier sample of one window is the later one of the next
	double eq = indigo_eq_of_date(UT2JD(grid->start));
	double sample_ra[2] = { 0, 0 }, sample_dec[2] = { 0, 0 };
	int sample = -1;
	for (int k = grid->points - 1; k >= 0; k--) {
		if (header->has_orbit) {
			int s = k / SCHEDULER_LOOKAHEAD_ORBIT_STEP;
			if (s != sample) {
				if (sample == s + 1) {
					sample_ra[1] = sample_ra[0];
					sample_dec[1] = sample_dec[0];
				} else {
					orbit_sample(header, grid->start, SCHEDULER_LOOKAHEAD_ORBIT_STEP * SCHEDULER_LOOKAHEAD_STEP, s + 1, grid->earth + s + 1, eq, sample_ra + 1, sample_dec + 1);
				}
				orbit_sample(header, grid->start, SCHEDULER_LOOKAHEAD_ORBIT_STEP * SCHEDULER_LOOKAHEAD_STEP, s, grid->earth + s, eq, sample_ra, sample_dec);
				sample = s;
			}
			double fraction = (double)(k - s * SCHEDULER_LOOKAHEAD_ORBIT_STEP) / SCHEDULER_LOOKAHEAD_ORBIT_STEP;
			ra = interpolate_ra(sample_ra[0], sample_ra[1], fraction);
			dec = sample_dec[0] + (sample_dec[1] - sample_dec[0]) * fraction;
			sin_dec = sin(dec * DEG2RAD);
			cos_dec = cos(dec * DEG2RAD);
		}
		double ha = header->has_target ? normalize_hour_angle(grid->lst[k] - ra) : 0;
		double sin_altitude = sin_latitude * sin_dec + cos_latitude * cos_dec * cos(ha * 15 * DEG2RAD);
		double altitude = !header->has_target ? 0 : asin(sin_altitude > 1 ? 1 : sin_altitude < -1 ? -1 : sin_altitude) * RAD2DEG;
		double separation = header->has_target && header->has_moon ? angular_distance(ra, dec, grid->moon_ra[k], grid->moon_dec[k]) : 0;
		const char *reason;
		time_t t = grid->start + (time_t)k * SCHEDULER_LOOKAHEAD_STEP;
		bool ok = point_ok(header, sky->min_altitude, sky->max_altitude, grid->sun_altitude[k], grid->moon_altitude[k], grid->moon_days_from_full[k], grid->moon_illumination[k], altitude, ha, separation, &reason) && indigo_scheduler_window_ok(header, t, t, &reason);
		next_bad[k] = ok ? next_bad[k + 1] : k;
	}
}

int indigo_scheduler_lookahead_count(const scheduler_lookahead_grid *grid, const scheduler_sky_grid *sky, const scheduler_header *header, int duration) {
	if (!grid->valid || !header->has_target || (header->has_orbit && !grid->earth_valid)) {
		return -1;
	}
	int next_bad[SCHEDULER_LOOKAHEAD_POINTS + 1];
	lookahead_fill(grid, sky, header, next_bad);
	// a run of duration seconds starting anywhere after grid point k - 1 and not after k contains at least duration / SCHEDULER_LOOKAHEAD_STEP grid points from k on, all of them passing when the run is eligible, and its start is in the night only when the Sun is below the horizon at k (in the evening) or at k - 1 (in the morning); so a night is good when that many consecutive grid points pass from such a k on: the count never misses a night the exact check finds, except a run shorter than 30 minutes that falls between two grid points; it may count a night whose constraints hold up to an hour less than the duration; and with @twilight none it may also count a night whose run can start only up to 30 minutes after sunrise
	int need = duration / SCHEDULER_LOOKAHEAD_STEP;
	if (need < 1) {
		need = 1;
	}
	int good = 0;
	for (int n = 0; n < grid->nights; n++) {
		for (int k = grid->night_start[n]; k < grid->night_start[n + 1] && k + need <= grid->points; k++) {
			if (next_bad[k] - k >= need && (grid->sun_altitude[k] < 0 || (k > 0 && grid->sun_altitude[k - 1] < 0))) {
				good++;
				break;
			}
		}
	}
	return good;
}

void indigo_scheduler_lookahead_points_build(const scheduler_lookahead_grid *grid, const scheduler_sky_grid *sky, const scheduler_header *header, scheduler_lookahead_points *points) {
	points->valid = false;
	if (!grid->valid || (header->has_orbit && !grid->earth_valid)) {
		return;
	}
	lookahead_fill(grid, sky, header, points->next_bad);
	points->start = grid->start;
	points->points = grid->points;
	points->valid = true;
}

// the first start from from to until at which only the window of a task without sky constraints allows a run of duration, 0 when there is none: from, or the next opening of a nightly window
static time_t window_start(const scheduler_header *header, time_t from, time_t until, int duration) {
	const char *reason;
	if (indigo_scheduler_window_ok(header, from, from + duration, &reason)) {
		return from;
	}
	time_t t = next_candidate(header, from, until + 1);
	return t > from && t <= until && indigo_scheduler_window_ok(header, t, t + duration, &reason) ? t : 0;
}

time_t indigo_scheduler_cadence_start(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_lookahead_grid *lookahead, const scheduler_lookahead_points *lookahead_points, const scheduler_header *header, time_t from, time_t until, int duration, bool *known) {
	*known = true;
	if (!needs_sky(header)) {
		return window_start(header, from, until, duration);
	}
	// the starts the sky grid has checked are not checked again on the coarse grid
	time_t coarse_from = from;
	if (sky->valid && points->valid && points->start == sky->start && from >= sky->start) {
		time_t grid_end = sky->start + (time_t)(SCHEDULER_GRID_POINTS - 1) * SCHEDULER_GRID_STEP;
		if (from + duration <= grid_end) {
			time_t limit = until + duration < grid_end ? until + duration : grid_end;
			time_t start = indigo_scheduler_points_next(sky, points, header, from, duration, limit, NULL);
			if (start > 0 || until + duration <= grid_end) {
				return start;
			}
			coarse_from = grid_end - duration + 1;
		}
	}
	// beyond the sky grid the coarse lookahead grid decides
	if (lookahead == NULL || lookahead_points == NULL || !lookahead->valid || !lookahead_points->valid || lookahead_points->start != lookahead->start) {
		*known = false;
		return from;
	}
	int need = duration / SCHEDULER_LOOKAHEAD_STEP;
	if (need < 1) {
		need = 1;
	}
	// point k is the first one after a start in (t(k - 1), t(k)], so a start in the window has k with t(k) >= from and t(k - 1) < until
	long first = coarse_from <= lookahead->start ? 0 : (long)((coarse_from - lookahead->start + SCHEDULER_LOOKAHEAD_STEP - 1) / SCHEDULER_LOOKAHEAD_STEP);
	for (long k = first; lookahead->start + (time_t)(k - 1) * SCHEDULER_LOOKAHEAD_STEP < until; k++) {
		if (k + need > lookahead_points->points) {
			*known = false;
			return from;
		}
		if (lookahead_points->next_bad[k] - k >= need) {
			time_t start = k > 0 ? lookahead->start + (time_t)(k - 1) * SCHEDULER_LOOKAHEAD_STEP + 1 : lookahead->start;
			return start > coarse_from ? start : coarse_from;
		}
	}
	return 0;
}

bool indigo_scheduler_series_fits(const scheduler_sky_grid *sky, const scheduler_task_points *points, const scheduler_lookahead_grid *lookahead, const scheduler_lookahead_points *lookahead_points, const scheduler_header *header, time_t start, int duration, int runs, int *failed_run, time_t *failed_from, time_t *failed_until) {
	if (!indigo_scheduler_header_cadence(header) || (!needs_sky(header) && header->window_kind == SCHEDULER_WINDOW_NONE)) {
		return true;
	}
	if (runs > header->repeat - 1) {
		runs = header->repeat - 1;
	}
	time_t previous = start;
	for (int k = 0; k < runs; k++) {
		time_t from = previous + duration + (time_t)header->repeat_every * 60;
		time_t until = from + (time_t)header->repeat_tolerance * 60;
		bool known;
		time_t next = indigo_scheduler_cadence_start(sky, points, lookahead, lookahead_points, header, from, until, duration, &known);
		if (next == 0) {
			if (failed_run != NULL) {
				*failed_run = k + 2;
			}
			if (failed_from != NULL) {
				*failed_from = from;
			}
			if (failed_until != NULL) {
				*failed_until = until;
			}
			return false;
		}
		// the rest of the series lies beyond the grids
		if (!known) {
			return true;
		}
		previous = next;
	}
	return true;
}
