// Copyright (c) 2022-2026 Rumen G. Bogdanovski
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
//	Created by Rumen G. Bogdanovski, based on Liam Girdwood's code.

#include <math.h>

#include <indigo/indigocat/indigocat_transform.h>
#include <indigo/indigocat/indigocat_nutation.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void indigocat_heliocentric_to_cartesian_coords(heliocentric_coords_s *object, cartesian_coords_s * position) {
	double sin_e, cos_e;
	double cos_B, sin_B, sin_L, cos_L;

	/* ecliptic J2000 */
	sin_e = 0.397777156;
	cos_e = 0.917482062;

	/* calc common values */
	cos_B = cos(DEG2RAD * object->B);
	cos_L = cos(DEG2RAD * object->L);
	sin_B = sin(DEG2RAD * object->B);
	sin_L = sin(DEG2RAD * object->L);

	position->X = object->R * cos_L * cos_B;
	position->Y = object->R * (sin_L * cos_B * cos_e - sin_B * sin_e);
	position->Z = object->R * (sin_L * cos_B * sin_e + sin_B * cos_e);
}

void indigocat_ecliptical_to_equatorial_coords(lonlat_coords_s * object, double JD, equatorial_coords_s * position)
{
	double ra, declination, longitude, latitude;
	nutation_s nutation;

	indigocat_get_nutation (JD, &nutation);
	nutation.ecliptic = DEG2RAD * nutation.ecliptic;

	longitude = DEG2RAD * object->lon;
	latitude = DEG2RAD * object->lat;

	ra = atan2 ((sin(longitude) * cos(nutation.ecliptic) - tan(latitude) * sin(nutation.ecliptic)), cos(longitude));
	declination = sin(latitude) * cos(nutation.ecliptic) + cos(latitude) * sin(nutation.ecliptic) * sin(longitude);
	declination = asin(declination);

	position->ra = indigocat_range_degrees(RAD2DEG * ra);
	position->dec = RAD2DEG * declination;
}

/* J2000 ecliptic to J2000 equator with the mean obliquity of J2000, 84381.448 arcsec = 23.4392911 deg (IAU 1976) */
void indigocat_ecliptical_to_equatorial_j2000(lonlat_coords_s *object, equatorial_coords_s *position) {
	static const double obliquity = 84381.448 / 3600.0 * DEG2RAD;
	double longitude = DEG2RAD * object->lon;
	double latitude = DEG2RAD * object->lat;
	double ra = atan2(sin(longitude) * cos(obliquity) - tan(latitude) * sin(obliquity), cos(longitude));
	double declination = asin(sin(latitude) * cos(obliquity) + cos(latitude) * sin(obliquity) * sin(longitude));
	position->ra = indigocat_range_degrees(RAD2DEG * ra);
	position->dec = RAD2DEG * declination;
}

/* puts a large angle in the correct range 0 - 360 degrees */
double indigocat_range_degrees(double angle)
{
	double temp;

	if (angle >= 0.0 && angle < 360.0)
		return angle;

	temp = (int)(angle / 360);
	if (angle < 0.0)
		temp --;
	temp *= 360;
	return angle - temp;
}

double range_radians2(double angle) {
	double temp;

	if (angle > (-2.0 * M_PI) && angle < (2.0 * M_PI))
		return angle;

	temp = (int)(angle / (M_PI * 2.0));
	temp *= (M_PI * 2.0);
	return angle - temp;
}
