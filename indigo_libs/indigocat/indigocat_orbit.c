// Copyright (c) 2026 Rumen G. Bogdanovski
// All rights reserved.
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
//
//	Two-body orbits of comets and asteroids from heliocentric elements: the MPC one-line
//	formats, a universal variable propagator for every eccentricity and astrometric
//	J2000 positions with light time, topocentric parallax and on-sky rates.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include <indigo/indigocat/indigocat_orbit.h>
#include <indigo/indigocat/indigocat_solar_system.h>
#include <indigo/indigocat/indigocat_dynamical_time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Gaussian gravitational constant (AU, day), mu = k^2 */
#define GAUSS_K						0.01720209895
#define GAUSS_MU					(GAUSS_K * GAUSS_K)
/* speed of light, AU/day */
#define LIGHT_SPEED				173.1446327
/* mean obliquity of J2000, the frame of the MPC and JPL elements */
#define J2000_OBLIQUITY		(84381.448 / 3600.0 * DEG2RAD)
/* WGS84 ellipsoid and the astronomical unit, km */
#define EARTH_RADIUS			6378.137
#define EARTH_FLATTENING	(1 / 298.257223563)
#define ASTRONOMICAL_UNIT	149597870.7
/* half of the interval of the rate difference, days */
#define RATE_STEP					(300.0 / 86400.0)

#define LINE_SIZE					512
#define MAX_TOKENS				40

double indigocat_calendar_to_jd(int year, int month, double day) {
	if (month <= 2) {
		year--;
		month += 12;
	}
	int b = 0;
	if (year > 1582 || (year == 1582 && (month > 10 || (month == 10 && day >= 15)))) {
		int a = (int)floor(year / 100.0);
		b = 2 - a + (int)floor(a / 4.0);
	}
	return floor(365.25 * (year + 4716)) + floor(30.6001 * (month + 1)) + day + b - 1524.5;
}

/* plain decimal numbers only, no exponent, no hexadecimal, no infinity */
static bool parse_decimal(const char *token, double *value) {
	size_t length = strlen(token);
	if (length == 0 || strspn(token, "0123456789+-.") != length || strpbrk(token, "0123456789") == NULL) {
		return false;
	}
	char *end;
	*value = strtod(token, &end);
	return *end == 0 && isfinite(*value);
}

static bool all_digits(const char *token, size_t length) {
	if (strlen(token) != length) {
		return false;
	}
	for (size_t i = 0; i < length; i++) {
		if (!isdigit((unsigned char)token[i])) {
			return false;
		}
	}
	return true;
}

/* the packed date of MPCORB.DAT, e.g. K2669 = 2026-06-09: century I-L (18-21), two digits, month 1-9 A-C, day 1-9 A-V */
static bool parse_packed_date(const char *token, double *jd) {
	if (strlen(token) != 5 || token[0] < 'I' || token[0] > 'L' || !isdigit((unsigned char)token[1]) || !isdigit((unsigned char)token[2])) {
		return false;
	}
	int month, day;
	char m = token[3], d = token[4];
	if (m >= '1' && m <= '9') {
		month = m - '0';
	} else if (m >= 'A' && m <= 'C') {
		month = m - 'A' + 10;
	} else {
		return false;
	}
	if (d >= '1' && d <= '9') {
		day = d - '0';
	} else if (d >= 'A' && d <= 'V') {
		day = d - 'A' + 10;
	} else {
		return false;
	}
	int year = (token[0] - 'I' + 18) * 100 + (token[1] - '0') * 10 + (token[2] - '0');
	*jd = indigocat_calendar_to_jd(year, month, day);
	return true;
}

static void copy_designation(char **tokens, int count, char *designation, size_t size) {
	designation[0] = 0;
	for (int i = 0; i < count; i++) {
		size_t length = strlen(designation);
		snprintf(designation + length, size - length, "%s%s", i ? " " : "", tokens[i]);
	}
}

/* MPCORB.DAT: designation, H and G (optional), packed epoch, M, peri, node, incl, e, n, a, ... */
static bool parse_mpcorb(char **tokens, int count, int anchor, indigocat_orbit_elements_s *elements) {
	double epoch, values[7];
	if (anchor + 7 >= count) {
		return false;
	}
	for (int i = 1; i < anchor; i++) {
		if (!parse_decimal(tokens[i], values)) {
			return false;
		}
	}
	if (!parse_packed_date(tokens[anchor], &epoch)) {
		return false;
	}
	for (int i = 0; i < 7; i++) {
		if (!parse_decimal(tokens[anchor + 1 + i], values + i)) {
			return false;
		}
	}
	/* values: M, peri, node, incl, e, n (not used, the motion follows from a), a */
	if (!indigocat_orbit_from_mean_anomaly(values[6], values[4], values[3], values[2], values[1], values[0], epoch, elements)) {
		return false;
	}
	copy_designation(tokens, 1, elements->designation, sizeof(elements->designation));
	indigocat_orbit_s orbit;
	return indigocat_orbit_prepare(elements, &orbit);
}

/* CometEls.txt: designation, perihelion year, month, day.dddd, q, e, peri, node, incl, epoch YYYYMMDD (optional), H, G, name, reference */
static bool parse_comet(char **tokens, int count, indigocat_orbit_elements_s *elements) {
	for (int anchor = 1; anchor + 7 < count; anchor++) {
		if (!all_digits(tokens[anchor], 4)) {
			continue;
		}
		int year = atoi(tokens[anchor]);
		size_t month_length = strlen(tokens[anchor + 1]);
		if (year < 1000 || year > 2999 || month_length < 1 || month_length > 2 || !all_digits(tokens[anchor + 1], month_length) || strchr(tokens[anchor + 2], '.') == NULL) {
			continue;
		}
		int month = atoi(tokens[anchor + 1]);
		double day, values[5];
		if (month < 1 || month > 12 || !parse_decimal(tokens[anchor + 2], &day) || day < 1 || day >= 32) {
			return false;
		}
		for (int i = 0; i < 5; i++) {
			if (!parse_decimal(tokens[anchor + 3 + i], values + i)) {
				return false;
			}
		}
		memset(elements, 0, sizeof(*elements));
		elements->tp = indigocat_calendar_to_jd(year, month, day);
		elements->q = values[0];
		elements->e = values[1];
		elements->peri = values[2];
		elements->node = values[3];
		elements->i = values[4];
		if (anchor + 8 < count && all_digits(tokens[anchor + 8], 8)) {
			int date = atoi(tokens[anchor + 8]);
			int epoch_month = date / 100 % 100, epoch_day = date % 100;
			if (epoch_month < 1 || epoch_month > 12 || epoch_day < 1 || epoch_day > 31) {
				return false;
			}
			elements->epoch = indigocat_calendar_to_jd(date / 10000, epoch_month, epoch_day);
		}
		copy_designation(tokens, anchor, elements->designation, sizeof(elements->designation));
		indigocat_orbit_s orbit;
		return indigocat_orbit_prepare(elements, &orbit);
	}
	return false;
}

bool indigocat_orbit_parse_mpc(const char *line, indigocat_orbit_elements_s *elements) {
	char buffer[LINE_SIZE];
	char *tokens[MAX_TOKENS];
	int count = 0;
	if (line == NULL || strlen(line) >= LINE_SIZE) {
		return false;
	}
	strcpy(buffer, line);
	for (char *s = buffer; *s && count < MAX_TOKENS;) {
		while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
			*s++ = 0;
		}
		if (*s == 0) {
			break;
		}
		tokens[count++] = s;
		while (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') {
			s++;
		}
	}
	if (count < 8) {
		return false;
	}
	/* the packed epoch of MPCORB.DAT follows the designation and the optional H and G; a comet line has none there */
	for (int anchor = 1; anchor <= 3; anchor++) {
		double epoch;
		if (parse_packed_date(tokens[anchor], &epoch)) {
			memset(elements, 0, sizeof(*elements));
			return parse_mpcorb(tokens, count, anchor, elements);
		}
	}
	return parse_comet(tokens, count, elements);
}

bool indigocat_orbit_from_mean_anomaly(double a, double e, double i, double node, double peri, double m, double epoch, indigocat_orbit_elements_s *elements) {
	if (!isfinite(a) || !isfinite(e) || !isfinite(m) || !isfinite(epoch) || a <= 0 || e < 0 || e >= 1) {
		return false;
	}
	/* the perihelion nearest to the epoch */
	m = fmod(m, 360.0);
	if (m > 180) {
		m -= 360;
	} else if (m <= -180) {
		m += 360;
	}
	double n = GAUSS_K / (a * sqrt(a));
	memset(elements, 0, sizeof(*elements));
	elements->q = a * (1 - e);
	elements->e = e;
	elements->i = i;
	elements->node = node;
	elements->peri = peri;
	elements->tp = epoch - m * DEG2RAD / n;
	elements->epoch = epoch;
	return true;
}

bool indigocat_orbit_prepare(const indigocat_orbit_elements_s *elements, indigocat_orbit_s *orbit) {
	const indigocat_orbit_elements_s *el = elements;
	if (!isfinite(el->q) || !isfinite(el->e) || !isfinite(el->i) || !isfinite(el->node) || !isfinite(el->peri) || !isfinite(el->tp) || !isfinite(el->epoch)) {
		return false;
	}
	if (el->q <= 0 || el->e < 0 || el->e >= 100 || el->i < 0 || el->i > 180) {
		return false;
	}
	memset(orbit, 0, sizeof(*orbit));
	orbit->elements = *el;
	double cos_node = cos(el->node * DEG2RAD), sin_node = sin(el->node * DEG2RAD);
	double cos_peri = cos(el->peri * DEG2RAD), sin_peri = sin(el->peri * DEG2RAD);
	double cos_i = cos(el->i * DEG2RAD), sin_i = sin(el->i * DEG2RAD);
	/* the orbit plane in the J2000 ecliptic */
	double p[3] = { cos_peri * cos_node - sin_peri * sin_node * cos_i, cos_peri * sin_node + sin_peri * cos_node * cos_i, sin_peri * sin_i };
	double q[3] = { -sin_peri * cos_node - cos_peri * sin_node * cos_i, -sin_peri * sin_node + cos_peri * cos_node * cos_i, cos_peri * sin_i };
	/* rotated to the J2000 equator */
	double cos_e = cos(J2000_OBLIQUITY), sin_e = sin(J2000_OBLIQUITY);
	orbit->p[0] = p[0];
	orbit->p[1] = p[1] * cos_e - p[2] * sin_e;
	orbit->p[2] = p[1] * sin_e + p[2] * cos_e;
	orbit->q[0] = q[0];
	orbit->q[1] = q[1] * cos_e - q[2] * sin_e;
	orbit->q[2] = q[1] * sin_e + q[2] * cos_e;
	orbit->alpha = (1 - el->e) / el->q;
	orbit->vp = sqrt(GAUSS_MU * (1 + el->e) / el->q);
	orbit->period = el->e < 1 ? 2 * M_PI / (GAUSS_K * orbit->alpha * sqrt(orbit->alpha)) : 0;
	return true;
}

/* Stumpff functions c2 and c3, from their series near z = 0 where the closed forms cancel */
static void stumpff(double z, double *c2, double *c3) {
	if (fabs(z) < 1e-3) {
		*c2 = 1.0 / 2 - z * (1.0 / 24 - z * (1.0 / 720 - z * (1.0 / 40320 - z * (1.0 / 3628800 - z / 479001600))));
		*c3 = 1.0 / 6 - z * (1.0 / 120 - z * (1.0 / 5040 - z * (1.0 / 362880 - z * (1.0 / 39916800 - z / 6227020800.0))));
	} else if (z > 0) {
		double s = sqrt(z);
		*c2 = (1 - cos(s)) / z;
		*c3 = (s - sin(s)) / (z * s);
	} else {
		double s = sqrt(-z);
		*c2 = (cosh(s) - 1) / -z;
		*c3 = (sinh(s) - s) / (-z * s);
	}
}

void indigocat_orbit_heliocentric(const indigocat_orbit_s *orbit, double JDE, cartesian_coords_s *position) {
	double q = orbit->elements.q, e = orbit->elements.e, alpha = orbit->alpha;
	double dt = JDE - orbit->elements.tp;
	/* whole revolutions are removed, so that many of them lose no precision */
	if (orbit->period > 0) {
		dt = fmod(dt, orbit->period);
		if (dt > orbit->period / 2) {
			dt -= orbit->period;
		} else if (dt < -orbit->period / 2) {
			dt += orbit->period;
		}
	}
	/* the universal Kepler equation from the perihelion (r0 = q, r0 . v0 = 0): F(x) = e x^3 c3(alpha x^2) + q x - k |dt| = 0, F' = r > 0, so the root is bracketed by 0 and k |dt| / q,
	   and for an ellipse by the aphelion at pi / sqrt(alpha); Laguerre-Conway steps that leave the bracket are replaced by bisection */
	double target = GAUSS_K * fabs(dt);
	double low = 0, high = target / q;
	if (alpha > 0 && M_PI / sqrt(alpha) < high) {
		high = M_PI / sqrt(alpha);
	}
	/* for a hyperbola e sinh(H) - H = M bounds the hyperbolic anomaly by asinh(M / (e - 1)), with x = H / sqrt(-alpha); far from the perihelion this bound keeps
	   the iteration out of the exponential growth of the Stumpff functions, where its steps would be short */
	if (alpha < 0) {
		double root = sqrt(-alpha);
		double bound = asinh(GAUSS_K * root * root * root * fabs(dt) / (e - 1)) / root;
		if (bound < high) {
			high = bound;
		}
	}
	double x = high, z = 0, c2 = 0.5, c3 = 1.0 / 6;
	if (target > 0) {
		for (int iteration = 0; iteration < 100; iteration++) {
			z = alpha * x * x;
			stumpff(z, &c2, &c3);
			double f = e * x * x * x * c3 + q * x - target;
			if (!isfinite(f)) {
				high = x;
				x = (low + high) / 2;
				continue;
			}
			if (f == 0) {
				break;
			}
			if (f > 0) {
				high = x;
			} else {
				low = x;
			}
			double f1 = e * x * x * c2 + q;
			double f2 = e * x * (1 - z * c3);
			double step = 5 * f / (f1 + sqrt(fabs(16 * f1 * f1 - 20 * f * f2)));
			if (fabs(step) < 1e-12 * (x > 1 ? x : 1)) {
				x -= step;
				break;
			}
			double next = x - step;
			if (!isfinite(next) || next <= low || next >= high) {
				next = (low + high) / 2;
			}
			x = next;
			if (high - low < 1e-15 * (x > 1 ? x : 1)) {
				break;
			}
		}
		z = alpha * x * x;
		stumpff(z, &c2, &c3);
	} else {
		x = 0;
	}
	if (dt < 0) {
		x = -x;
	}
	double f = 1 - x * x * c2 / q;
	double g = dt - x * x * x * c3 / GAUSS_K;
	double r0 = f * q, v0 = g * orbit->vp;
	position->X = r0 * orbit->p[0] + v0 * orbit->q[0];
	position->Y = r0 * orbit->p[1] + v0 * orbit->q[1];
	position->Z = r0 * orbit->p[2] + v0 * orbit->q[2];
}

void indigocat_observer_geocentric(const indigocat_observer_s *observer, double JD, cartesian_coords_s *position) {
	/* geodetic to geocentric, Meeus chapter 11, in Earth radii */
	double latitude = observer->latitude * DEG2RAD;
	double ratio = 1 - EARTH_FLATTENING;
	double u = atan(ratio * tan(latitude));
	double height = observer->elevation / 1000.0 / EARTH_RADIUS;
	double rho_sin = ratio * sin(u) + height * sin(latitude);
	double rho_cos = cos(u) + height * cos(latitude);
	/* the mean sidereal time, Meeus 12.4; the equation of the equinoxes (at most 1.2 s) is ignored */
	double d = JD - 2451545.0, t = d / 36525.0;
	double gmst = 280.46061837 + 360.98564736629 * d + t * t * (0.000387933 - t / 38710000.0);
	double theta = fmod(gmst + observer->longitude, 360.0) * DEG2RAD;
	double scale = EARTH_RADIUS / ASTRONOMICAL_UNIT;
	double v[3] = { rho_cos * cos(theta) * scale, rho_cos * sin(theta) * scale, rho_sin * scale };
	/* from the mean equator and equinox of date back to J2000 with the transposed IAU 1976 precession matrix */
	double zeta = (2306.2181 + (0.30188 + 0.017998 * t) * t) * t / 3600.0 * DEG2RAD;
	double zed = (2306.2181 + (1.09468 + 0.018203 * t) * t) * t / 3600.0 * DEG2RAD;
	double th = (2004.3109 - (0.42665 + 0.041833 * t) * t) * t / 3600.0 * DEG2RAD;
	double cz = cos(zeta), sz = sin(zeta), cZ = cos(zed), sZ = sin(zed), ct = cos(th), st = sin(th);
	double m[3][3] = {
		{ cz * ct * cZ - sz * sZ, -sz * ct * cZ - cz * sZ, -st * cZ },
		{ cz * ct * sZ + sz * cZ, -sz * ct * sZ + cz * cZ, -st * sZ },
		{ cz * st, -sz * st, ct }
	};
	position->X = m[0][0] * v[0] + m[1][0] * v[1] + m[2][0] * v[2];
	position->Y = m[0][1] * v[0] + m[1][1] * v[1] + m[2][1] * v[2];
	position->Z = m[0][2] * v[0] + m[1][2] * v[1] + m[2][2] * v[2];
}

void indigocat_orbit_astrometric(const indigocat_orbit_s *orbit, double JD, const cartesian_coords_s *earth, const cartesian_coords_s *observer, indigocat_orbit_position_s *position) {
	double jde = indigocat_jd_to_jde(JD);
	cartesian_coords_s own_earth;
	if (earth == NULL) {
		indigocat_earth_heliocentric_j2000(jde, &own_earth);
		earth = &own_earth;
	}
	double origin[3] = { earth->X, earth->Y, earth->Z };
	if (observer != NULL) {
		origin[0] += observer->X;
		origin[1] += observer->Y;
		origin[2] += observer->Z;
	}
	/* the observer at the time of observation, the body at the time of emission: two light-time iterations converge far below a millisecond */
	double tau = 0, distance = 0, d[3] = { 0, 0, 0 };
	cartesian_coords_s body = { 0, 0, 0 };
	for (int iteration = 0; iteration < 3; iteration++) {
		indigocat_orbit_heliocentric(orbit, jde - tau, &body);
		d[0] = body.X - origin[0];
		d[1] = body.Y - origin[1];
		d[2] = body.Z - origin[2];
		distance = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		tau = distance / LIGHT_SPEED;
	}
	double ra = atan2(d[1], d[0]) * RAD2DEG;
	position->ra = ra < 0 ? ra + 360 : ra;
	position->dec = atan2(d[2], sqrt(d[0] * d[0] + d[1] * d[1])) * RAD2DEG;
	position->distance = distance;
	position->r = sqrt(body.X * body.X + body.Y * body.Y + body.Z * body.Z);
	position->ra_rate = 0;
	position->dec_rate = 0;
}

static void position_at(const indigocat_orbit_s *orbit, double JD, const indigocat_observer_s *observer, indigocat_orbit_position_s *position) {
	cartesian_coords_s earth, site;
	indigocat_earth_heliocentric_j2000(indigocat_jd_to_jde(JD), &earth);
	if (observer != NULL) {
		indigocat_observer_geocentric(observer, JD, &site);
	}
	indigocat_orbit_astrometric(orbit, JD, &earth, observer != NULL ? &site : NULL, position);
}

void indigocat_orbit_motion(const indigocat_orbit_s *orbit, double JD, const indigocat_observer_s *observer, indigocat_orbit_position_s *position) {
	indigocat_orbit_position_s before, after;
	position_at(orbit, JD - RATE_STEP, observer, &before);
	position_at(orbit, JD + RATE_STEP, observer, &after);
	position_at(orbit, JD, observer, position);
	double dra = after.ra - before.ra;
	if (dra > 180) {
		dra -= 360;
	} else if (dra < -180) {
		dra += 360;
	}
	/* arcsec per hour from degrees per 2 * RATE_STEP */
	double scale = 3600.0 / (2 * RATE_STEP * 24);
	position->ra_rate = dra * cos(position->dec * DEG2RAD) * scale;
	position->dec_rate = (after.dec - before.dec) * scale;
}
