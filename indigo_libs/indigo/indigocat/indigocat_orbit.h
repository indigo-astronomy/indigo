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
//	Two-body orbits of comets and asteroids from heliocentric elements.

#ifndef __ORBIT_H
#define __ORBIT_H

#include <stdbool.h>

#include <indigo/indigocat/indigocat_transform.h>

#if defined(INDIGO_WINDOWS)
#if defined(INDIGO_WINDOWS_DLL)
#define INDIGO_EXTERN __declspec(dllexport)
#else
#define INDIGO_EXTERN __declspec(dllimport)
#endif
#else
#define INDIGO_EXTERN extern
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Heliocentric osculating elements referred to the J2000 ecliptic and equinox, in perihelion form */
typedef struct {
	char designation[16];	/* as found in the MPC line (packed or readable), informative only */
	double q;							/* perihelion distance, AU */
	double e;							/* eccentricity, 0 <= e */
	double i;							/* inclination, degrees */
	double node;					/* longitude of the ascending node, degrees */
	double peri;					/* argument of perihelion, degrees */
	double tp;						/* time of perihelion passage, JDE (TT) */
	double epoch;					/* osculation epoch, JDE (TT), 0 when the source has none */
} indigocat_orbit_elements_s;

/* Elements prepared for propagation by indigocat_orbit_prepare() */
typedef struct {
	indigocat_orbit_elements_s elements;
	double p[3], q[3];		/* unit vectors to the perihelion and 90 degrees ahead in the orbit plane, J2000 equatorial */
	double alpha;					/* 1 / a = (1 - e) / q, 1/AU (0 parabolic, < 0 hyperbolic) */
	double vp;						/* speed at the perihelion, AU/day */
	double period;				/* days, 0 for e >= 1 */
} indigocat_orbit_s;

/* An observer on the Earth */
typedef struct {
	double latitude;			/* geodetic, degrees */
	double longitude;			/* east, degrees */
	double elevation;			/* above the WGS84 ellipsoid, metres */
} indigocat_observer_s;

/* Astrometric position of a body */
typedef struct {
	double ra, dec;				/* astrometric J2000, degrees (as equatorial_coords_s) */
	double distance;			/* observer to the body at the light-time corrected time, AU */
	double r;							/* Sun to the body, AU */
	double ra_rate;				/* dRA * cos(dec), arcsec/hour; set only by indigocat_orbit_motion() */
	double dec_rate;			/* dDec, arcsec/hour; set only by indigocat_orbit_motion() */
} indigocat_orbit_position_s;

/* Julian day of a calendar date (Gregorian after 1582-10-15), day with a fraction; Meeus 7.1 */
INDIGO_EXTERN double indigocat_calendar_to_jd(int year, int month, double day);

/* One line of MPCORB.DAT or of CometEls.txt, with or without leading and trailing blanks; false when it is neither or its elements are invalid */
INDIGO_EXTERN bool indigocat_orbit_parse_mpc(const char *line, indigocat_orbit_elements_s *elements);

/* Elliptic elements with the semi-major axis a (AU) and the mean anomaly m (degrees) at epoch (JDE) to the perihelion form, with an empty designation; false unless 0 <= e < 1 and a > 0 */
INDIGO_EXTERN bool indigocat_orbit_from_mean_anomaly(double a, double e, double i, double node, double peri, double m, double epoch, indigocat_orbit_elements_s *elements);

/* Validate (finite values, q > 0, 0 <= e < 100, 0 <= i <= 180) and precompute the orbit; false on invalid elements */
INDIGO_EXTERN bool indigocat_orbit_prepare(const indigocat_orbit_elements_s *elements, indigocat_orbit_s *orbit);

/* Heliocentric position, J2000 equatorial, AU, at JDE (TT). All coordinates are NaN if the solver
 * cannot obtain a finite bracket or usable residual, or reaches its 100-iteration limit without meeting a stopping test. */
INDIGO_EXTERN void indigocat_orbit_heliocentric(const indigocat_orbit_s *orbit, double JDE, cartesian_coords_s *position);

/* Geocentric position of an observer, J2000 equatorial, AU, at JD (UT) */
INDIGO_EXTERN void indigocat_observer_geocentric(const indigocat_observer_s *observer, double JD, cartesian_coords_s *position);

/* Astrometric J2000 position (light time applied, no aberration, deflection or nutation) at JD (UT).
 * earth: indigocat_earth_heliocentric_j2000(indigocat_jd_to_jde(JD)) precomputed by the caller, or NULL to compute it.
 * observer: geocentric observer from indigocat_observer_geocentric() at JD, or NULL for the geocentric position. ra_rate and dec_rate are set to 0.
 */
INDIGO_EXTERN void indigocat_orbit_astrometric(const indigocat_orbit_s *orbit, double JD, const cartesian_coords_s *earth, const cartesian_coords_s *observer, indigocat_orbit_position_s *position);

/* indigocat_orbit_astrometric() with its own Earth, topocentric when observer is not NULL, with the on-sky rates by a central difference over +-300 s */
INDIGO_EXTERN void indigocat_orbit_motion(const indigocat_orbit_s *orbit, double JD, const indigocat_observer_s *observer, indigocat_orbit_position_s *position);

#ifdef __cplusplus
};
#endif

#endif
