// Copyright (c) 2021-2026 CloudMakers, s. r. o.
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
// 2.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>
// 3.0 refactoring by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO ASCOM ALPACA bridge agent
 \file alpaca_mount.c
 */

#include <math.h>

#include <indigo/indigo_mount_driver.h>
#include <indigo/indigo_align.h>

#include "indigo_alpaca_common.h"

// MOUNT_TRACK_RATE_OFFSET.RA ["/s] per RightAscensionRate (seconds of RA per sidereal second)
#define ALPACA_RA_RATE_SCALE	(15.0 / 0.9972695663)

// MOUNT_EQUATORIAL_COORDINATES is J2000 on the INDIGO bus, and MOUNT_EPOCH tells the equinox of the telescope, which is what
// EquatorialSystem reports; RightAscension, Declination and the targets are in that system on the Alpaca side.
static void to_indigo(indigo_alpaca_device *device, double *ra, double *dec) {
	indigo_eq_to_j2k(device->mount.epochknown ? device->mount.epoch : 2000, ra, dec);
}

static void from_indigo(indigo_alpaca_device *device, double *ra, double *dec) {
	indigo_j2k_to_eq(device->mount.epochknown ? device->mount.epoch : 2000, ra, dec);
}

static indigo_alpaca_error alpaca_get_interfaceversion(indigo_alpaca_device *device, int version, int *value) {
	*value = 3;
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_cansetguiderates(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.cansetguiderates;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_guideratedeclination(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.cansetguiderates) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	*value = device->mount.guideratedeclination * ALPACA_SIDEREAL_RATE / 100;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_guideraterightascension(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.cansetguiderates) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	*value = device->mount.guideraterightascension * ALPACA_SIDEREAL_RATE / 100;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_cansetrightascensionrate(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.cansetrightascensionrate;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_cansetdeclinationrate(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.cansetdeclinationrate;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

// The offsets apply to the sidereal rate only (ITelescopeV4), they read 0 while another rate is selected or without MOUNT_TRACK_RATE_OFFSET.
static indigo_alpaca_error alpaca_get_rightascensionrate(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.trackingrate == 0 ? device->mount.rightascensionrate / ALPACA_RA_RATE_SCALE : 0;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_declinationrate(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.trackingrate == 0 ? device->mount.declinationrate : 0;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_canpulseguide(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->guider_device != NULL && device->guider_device->guider.canpulseguide;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_ispulseguiding(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (device->guider_device == NULL || !device->guider_device->guider.canpulseguide) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	*value = device->guider_device->guider.ispulseguiding;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_pulseguide(indigo_alpaca_device *device, int version, int direction, int duration) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	indigo_alpaca_device *guider = device->guider_device;
	pthread_mutex_unlock(&device->mutex);
	// as CanPulseGuide: a guider that has no guide properties (not connected) can not guide
	if (guider == NULL || !guider->guider.canpulseguide) {
		return indigo_alpaca_error_NotImplemented;
	}
	if (device->mount.atpark) {
		return indigo_alpaca_error_InvalidWhileParked;
	}
	return indigo_alpaca_guider_pulseguide(guider, direction, duration);
}

static indigo_alpaca_error alpaca_get_athome(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.athome;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_atpark(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.atpark;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_canpark(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.canpark;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_canslew(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.canslew;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_cansync(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.cansync;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_cansettracking(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.cansettracking;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_siderealtime(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.siderealtime;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_equatorialsystem(indigo_alpaca_device *device, int version, int *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.equatorialsystem;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_declination(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.declination;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_rightascension(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.rightascension;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_altitude(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.altitude;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_azimuth(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.azimuth;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_targetdeclination(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.targetdeclinationset) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidOperation;
	}
	*value = device->mount.targetdeclination;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_targetrightascension(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.targetrightascensionset) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidOperation;
	}
	*value = device->mount.targetrightascension;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_slewing(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.slewing;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_tracking(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.tracking;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_trackingrate(indigo_alpaca_device *device, int version, int *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->mount.trackingrate;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_trackingrates(indigo_alpaca_device *device, int version, bool *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	value[0] = device->mount.trackingrates[0];
	value[1] = device->mount.trackingrates[1];
	value[2] = device->mount.trackingrates[2];
	value[3] = device->mount.trackingrates[3];
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_sideofpier(indigo_alpaca_device *device, int version, int *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (device->mount.sideofpier == 0) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	*value = device->mount.sideofpier - 1;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_destinationsideofpier(indigo_alpaca_device *device, int version, double ra, double dec, int *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (device->mount.sideofpier == 0) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	if (ra < 0 || ra >= 24 || dec < -90 || dec > 90) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	// same prediction as the INDIGO mount core: hour angle >= 0 -> OTA on the east side of the pier (pierEast = 0)
	double ha = fmod(device->mount.siderealtime - ra + 48, 24);
	if (ha >= 12) {
		ha -= 24;
	}
	*value = ha >= 0 ? 0 : 1;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

long indigo_alpaca_mount_get_destinationsideofpier(indigo_alpaca_device *alpaca_device, int version, double ra, double dec, char *buffer, long buffer_length) {
	int value = 0;
	indigo_alpaca_error result = alpaca_get_destinationsideofpier(alpaca_device, version, ra, dec, &value);
	return indigo_alpaca_append_value_int(buffer, buffer_length, value, result);
}

static indigo_alpaca_error alpaca_get_alignmentmode(indigo_alpaca_device *device, int version, int *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (device->mount.sideofpier == 0) {
		*value = 1;
	} else {
		*value = 2;
	}
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_set_guideratedeclination(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.cansetguiderates) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	double percent = round(value * 100 / ALPACA_SIDEREAL_RATE);
	if (percent < 1 || percent > 100) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	indigo_change_number_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_GUIDE_RATE_PROPERTY_NAME, MOUNT_GUIDE_RATE_DEC_ITEM_NAME, percent);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_wait_for_double(&device->mount.guideratedeclination, percent, 30);
}

static indigo_alpaca_error alpaca_set_guideraterightascension(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.cansetguiderates) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	double percent = round(value * 100 / ALPACA_SIDEREAL_RATE);
	if (percent < 1 || percent > 100) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	indigo_change_number_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_GUIDE_RATE_PROPERTY_NAME, MOUNT_GUIDE_RATE_RA_ITEM_NAME, percent);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_wait_for_double(&device->mount.guideraterightascension, percent, 30);
}

// an offset change is complete only when the driver has processed it; drivers quantize the value, so the state is watched, not the value
static indigo_alpaca_error wait_for_track_rate_offset(indigo_alpaca_device *device) {
	for (int i = 0; i < 100; i++) {
		if (!device->mount.trackrateoffset_busy) {
			return device->mount.trackrateoffset_failed ? indigo_alpaca_error_ValueNotSet : indigo_alpaca_error_OK;
		}
		indigo_usleep(100000);
	}
	return indigo_alpaca_error_ValueNotSet;
}

// Called with device->mutex locked, which it unlocks; value is in "/s.
static indigo_alpaca_error alpaca_set_track_rate_offset(indigo_alpaca_device *device, bool can_set, const char *item_name, double value, double min, double max) {
	if (!can_set) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	if (!isfinite(value) || value < min || value > max) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	if (value != 0 && device->mount.trackingrate != 0) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidOperation;
	}
	device->mount.trackrateoffset_busy = true;
	indigo_change_number_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME, item_name, value);
	pthread_mutex_unlock(&device->mutex);
	return wait_for_track_rate_offset(device);
}

static indigo_alpaca_error alpaca_set_rightascensionrate(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	return alpaca_set_track_rate_offset(device, device->mount.cansetrightascensionrate, MOUNT_TRACK_RATE_OFFSET_RA_ITEM_NAME, value * ALPACA_RA_RATE_SCALE, device->mount.rightascensionrate_min, device->mount.rightascensionrate_max);
}

static indigo_alpaca_error alpaca_set_declinationrate(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	return alpaca_set_track_rate_offset(device, device->mount.cansetdeclinationrate, MOUNT_TRACK_RATE_OFFSET_DEC_ITEM_NAME, value, device->mount.declinationrate_min, device->mount.declinationrate_max);
}

static indigo_alpaca_error alpaca_set_targetdeclination(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (value < -90 || value > 90) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	device->mount.targetdeclinationset = true;
	device->mount.targetdeclination = value;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_set_targetrightascension(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (value < 0 || value > 24) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	device->mount.targetrightascensionset = true;
	device->mount.targetrightascension = value;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_set_tracking(indigo_alpaca_device *device, int version, bool value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_TRACKING_PROPERTY_NAME, value ? MOUNT_TRACKING_ON_ITEM_NAME : MOUNT_TRACKING_OFF_ITEM_NAME, true);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_wait_for_bool(&device->mount.tracking, value, 30);
}

static indigo_alpaca_error alpaca_set_trackingrate(indigo_alpaca_device *device, int version, int value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	switch (value) {
		case 0:
			indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_TRACK_RATE_PROPERTY_NAME, MOUNT_TRACK_RATE_SIDEREAL_ITEM_NAME, true);
			break;
		case 1:
			indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_TRACK_RATE_PROPERTY_NAME, MOUNT_TRACK_RATE_LUNAR_ITEM_NAME, true);
			break;
		case 2:
			indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_TRACK_RATE_PROPERTY_NAME, MOUNT_TRACK_RATE_SOLAR_ITEM_NAME, true);
			break;
		case 3:
			indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_TRACK_RATE_PROPERTY_NAME, MOUNT_TRACK_RATE_KING_ITEM_NAME, true);
			break;
		default:
			pthread_mutex_unlock(&device->mutex);
			return indigo_alpaca_error_InvalidValue;
	}
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_wait_for_int32(&device->mount.trackingrate, value, 30);
}

static indigo_alpaca_error alpaca_park(indigo_alpaca_device *device, int version) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.canpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	// Park of a parked telescope is harmless in Alpaca; a driver may keep MOUNT_PARK busy for it and ignore an Unpark sent meanwhile
	if (device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_OK;
	}
	// set before the request, a driver may publish the end of the park from within it
	device->mount.parkbusy = true;
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_PARKED_ITEM_NAME, true);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_unpark(indigo_alpaca_device *device, int version) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.canpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotImplemented;
	}
	if (!device->mount.canunpark) {
		device->mount.atpark = false;
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_OK;
	}
	// An Unpark right after a Park found the mount not parked yet and was a no-op, so the mount ended parked; the driver refuses
	// a change of the busy MOUNT_PARK, so the park is let finish first and then undone.
	if (device->mount.parkbusy) {
		pthread_mutex_unlock(&device->mutex);
		indigo_alpaca_wait_for_bool(&device->mount.parkbusy, false, 300);
		pthread_mutex_lock(&device->mutex);
		if (!device->connected) {
			pthread_mutex_unlock(&device->mutex);
			return indigo_alpaca_error_NotConnected;
		}
	}
	if (!device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_OK;
	}
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_UNPARKED_ITEM_NAME, true);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_slewtotarget(indigo_alpaca_device *device, int version) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.targetdeclinationset || !device->mount.targetrightascensionset) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidOperation;
	}
	if (device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidWhileParked;
	}
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_TRACK_ITEM_NAME, true);
	static const char *names[] = { MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME };
	double values[] = { device->mount.targetrightascension, device->mount.targetdeclination };
	to_indigo(device, values, values + 1);
	device->mount.slewing = true;
	indigo_change_number_property(indigo_agent_alpaca_client, device->indigo_device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME, 2, names, values);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_wait_for_bool(&device->mount.slewing, false, 300);
}

static indigo_alpaca_error alpaca_slewtotargetasync(indigo_alpaca_device *device, int version) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.targetdeclinationset || !device->mount.targetrightascensionset) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidOperation;
	}
	if (device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidWhileParked;
	}
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_TRACK_ITEM_NAME, true);
	static const char *names[] = { MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME };
	double values[] = { device->mount.targetrightascension, device->mount.targetdeclination };
	to_indigo(device, values, values + 1);
	device->mount.slewing = true;
	indigo_change_number_property(indigo_agent_alpaca_client, device->indigo_device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME, 2, names, values);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

// a sync is complete when the driver has processed it and published the position read after it
static indigo_alpaca_error wait_for_sync(indigo_alpaca_device *device) {
	indigo_alpaca_error result = indigo_alpaca_wait_for_bool(&device->mount.slewing, false, 60);
	if (result != indigo_alpaca_error_OK) {
		return result;
	}
	if (device->mount.coordinates_failed) {
		return indigo_alpaca_error_UnspecifiedError;
	}
	// a driver that completes the sync before reading the position back publishes it with the next position update
	unsigned updates = device->mount.coordinates_updates;
	for (int i = 0; i < 30 && device->mount.coordinates_updates == updates; i++) {
		if (fabs(device->mount.rightascension - device->mount.targetrightascension) < 1.0 / 3600 && fabs(device->mount.declination - device->mount.targetdeclination) < 10.0 / 3600) {
			break;
		}
		indigo_usleep(100000);
	}
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_synctotarget(indigo_alpaca_device *device, int version) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (!device->mount.targetdeclinationset || !device->mount.targetrightascensionset) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidOperation;
	}
	if (device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidWhileParked;
	}
	// a sync sent while the mount is slewing is refused by the driver and its wait would end with the slew, so it is refused here
	if (device->mount.slewing) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidOperation;
	}
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_SYNC_ITEM_NAME, true);
	static const char *names[] = { MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME };
	double values[] = { device->mount.targetrightascension, device->mount.targetdeclination };
	to_indigo(device, values, values + 1);
	device->mount.slewing = true;
	indigo_change_number_property(indigo_agent_alpaca_client, device->indigo_device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME, 2, names, values);
	pthread_mutex_unlock(&device->mutex);
	return wait_for_sync(device);
}

static indigo_alpaca_error alpaca_slewtocoordinates(indigo_alpaca_device *device, int version, double rightascension, double declination) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidWhileParked;
	}
	if (rightascension < 0 || rightascension > 24) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	if (declination < -90 || declination > 90) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	device->mount.targetrightascension = rightascension;
	device->mount.targetdeclination = declination;
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_TRACK_ITEM_NAME, true);
	static const char *names[] = { MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME };
	double values[] = { rightascension, declination };
	to_indigo(device, values, values + 1);
	device->mount.slewing = true;
	indigo_change_number_property(indigo_agent_alpaca_client, device->indigo_device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME, 2, names, values);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_wait_for_bool(&device->mount.slewing, false, 300);
}

static indigo_alpaca_error alpaca_slewtocoordinatesasync(indigo_alpaca_device *device, int version, double rightascension, double declination) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidWhileParked;
	}
	if (rightascension < 0 || rightascension > 24) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	if (declination < -90 || declination > 90) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	device->mount.targetrightascension = rightascension;
	device->mount.targetdeclination = declination;
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_TRACK_ITEM_NAME, true);
	static const char *names[] = { MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME };
	double values[] = { rightascension, declination };
	to_indigo(device, values, values + 1);
	device->mount.slewing = true;
	indigo_change_number_property(indigo_agent_alpaca_client, device->indigo_device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME, 2, names, values);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_synctocoordinates(indigo_alpaca_device *device, int version, double rightascension, double declination) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidWhileParked;
	}
	// a sync sent while the mount is slewing is refused by the driver and its wait would end with the slew, so it is refused here
	if (device->mount.slewing) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidOperation;
	}
	if (rightascension < 0 || rightascension > 24) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	if (declination < -90 || declination > 90) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	device->mount.targetrightascension = rightascension;
	device->mount.targetdeclination = declination;
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_SYNC_ITEM_NAME, true);
	static const char *names[] = { MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME };
	double values[] = { rightascension, declination };
	to_indigo(device, values, values + 1);
	device->mount.slewing = true;
	indigo_change_number_property(indigo_agent_alpaca_client, device->indigo_device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME, 2, names, values);
	pthread_mutex_unlock(&device->mutex);
	return wait_for_sync(device);
}

static indigo_alpaca_error alpaca_abortslew(indigo_alpaca_device *device, int version) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (device->mount.atpark) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidWhileParked;
	}
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, MOUNT_ABORT_MOTION_PROPERTY_NAME, MOUNT_ABORT_MOTION_ITEM_NAME, true);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_wait_for_bool(&device->mount.slewing, false, 30);
}

void indigo_alpaca_mount_update_property(indigo_alpaca_device *alpaca_device, indigo_property *property) {
	if (!strcmp(property->name, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME)) {
		// also the definition: a hidden property is never defined, so both flags stay false
		alpaca_device->mount.trackrateoffset_busy = property->state == INDIGO_BUSY_STATE;
		alpaca_device->mount.trackrateoffset_failed = property->state == INDIGO_ALERT_STATE;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, MOUNT_TRACK_RATE_OFFSET_RA_ITEM_NAME)) {
				alpaca_device->mount.cansetrightascensionrate = property->perm == INDIGO_RW_PERM;
				if (property->state != INDIGO_BUSY_STATE) {
					alpaca_device->mount.rightascensionrate = item->number.value;
					alpaca_device->mount.rightascensionrate_min = item->number.min;
					alpaca_device->mount.rightascensionrate_max = item->number.max;
				}
			} else if (!strcmp(item->name, MOUNT_TRACK_RATE_OFFSET_DEC_ITEM_NAME)) {
				alpaca_device->mount.cansetdeclinationrate = property->perm == INDIGO_RW_PERM;
				if (property->state != INDIGO_BUSY_STATE) {
					alpaca_device->mount.declinationrate = item->number.value;
					alpaca_device->mount.declinationrate_min = item->number.min;
					alpaca_device->mount.declinationrate_max = item->number.max;
				}
			}
		}
	} else if (!strcmp(property->name, MOUNT_GUIDE_RATE_PROPERTY_NAME)) {
		alpaca_device->mount.cansetguiderates = true;
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, MOUNT_GUIDE_RATE_DEC_ITEM_NAME)) {
					alpaca_device->mount.guideratedeclination = item->number.value;
				} else if (!strcmp(item->name, MOUNT_GUIDE_RATE_RA_ITEM_NAME)) {
					alpaca_device->mount.guideraterightascension = item->number.value;
					if (property->count == 1) {
						alpaca_device->mount.guideratedeclination = item->number.value;
					}
				}
			}
		}
	} else if (!strcmp(property->name, MOUNT_PARK_PROPERTY_NAME)) {
		alpaca_device->mount.canpark = true;
		alpaca_device->mount.parkbusy = property->state == INDIGO_BUSY_STATE;
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, MOUNT_PARK_PARKED_ITEM_NAME)) {
					alpaca_device->mount.atpark = item->sw.value;
					alpaca_device->mount.canpark = true;
				} else if (!strcmp(item->name, MOUNT_PARK_UNPARKED_ITEM_NAME)) {
					alpaca_device->mount.canunpark = true;
				}
			}
		}
	} else if (!strcmp(property->name, MOUNT_LST_TIME_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, MOUNT_LST_TIME_ITEM_NAME)) {
				alpaca_device->mount.siderealtime = item->number.value;
			}
		}
	} else if (!strcmp(property->name, MOUNT_EPOCH_PROPERTY_NAME)) {
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, MOUNT_EPOCH_ITEM_NAME)) {
					alpaca_device->mount.epoch = item->number.value;
					alpaca_device->mount.epochknown = true;
					switch ((int)item->number.value) {
						case 0:
							alpaca_device->mount.equatorialsystem = 1;
							break;
						case 2000:
							alpaca_device->mount.equatorialsystem = 2;
							break;
						case 2050:
							alpaca_device->mount.equatorialsystem = 3;
							break;
						case 1950:
							alpaca_device->mount.equatorialsystem = 4;
							break;
						default:
							alpaca_device->mount.equatorialsystem = 0;
							break;
					}
				}
			}
		}
	} else if (!strcmp(property->name, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, MOUNT_ON_COORDINATES_SET_TRACK_ITEM_NAME)) {
				alpaca_device->mount.canslew = true;
			} else if (!strcmp(item->name, MOUNT_ON_COORDINATES_SET_SYNC_ITEM_NAME)) {
				alpaca_device->mount.cansync = true;
			}
		}
	} else if (!strcmp(property->name, MOUNT_TRACKING_PROPERTY_NAME)) {
		alpaca_device->mount.cansettracking = property->perm == INDIGO_RW_PERM;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, MOUNT_TRACKING_ON_ITEM_NAME)) {
				alpaca_device->mount.tracking = item->sw.value;
			}
		}
	} else if (!strcmp(property->name, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME)) {
		alpaca_device->mount.slewing = property->state == INDIGO_BUSY_STATE;
		alpaca_device->mount.coordinates_failed = property->state == INDIGO_ALERT_STATE;
		alpaca_device->mount.coordinates_updates++;
		double ra = alpaca_device->mount.rightascension, dec = alpaca_device->mount.declination;
		to_indigo(alpaca_device, &ra, &dec);
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME)) {
				ra = item->number.value;
			} else if (!strcmp(item->name, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME)) {
				dec = item->number.value;
			}
		}
		from_indigo(alpaca_device, &ra, &dec);
		alpaca_device->mount.rightascension = ra;
		alpaca_device->mount.declination = dec;
	} else if (!strcmp(property->name, MOUNT_HORIZONTAL_COORDINATES_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, MOUNT_HORIZONTAL_COORDINATES_ALT_ITEM_NAME)) {
				alpaca_device->mount.altitude = item->number.value;
			} else if (!strcmp(item->name, MOUNT_HORIZONTAL_COORDINATES_AZ_ITEM_NAME)) {
				alpaca_device->mount.azimuth = item->number.value;
			}
		}
	} else if (!strcmp(property->name, MOUNT_TRACK_RATE_PROPERTY_NAME)) {
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, MOUNT_TRACK_RATE_SIDEREAL_ITEM_NAME)) {
					if (item->sw.value) {
						alpaca_device->mount.trackingrate = 0;
					}
					alpaca_device->mount.trackingrates[0] = true;
				} else if (!strcmp(item->name, MOUNT_TRACK_RATE_LUNAR_ITEM_NAME)) {
					if (item->sw.value) {
						alpaca_device->mount.trackingrate = 1;
					}
					alpaca_device->mount.trackingrates[1] = true;
				} else if (!strcmp(item->name, MOUNT_TRACK_RATE_SOLAR_ITEM_NAME)) {
					if (item->sw.value) {
						alpaca_device->mount.trackingrate = 2;
					}
					alpaca_device->mount.trackingrates[2] = true;
				} else if (!strcmp(item->name, MOUNT_TRACK_RATE_KING_ITEM_NAME)) {
					if (item->sw.value) {
						alpaca_device->mount.trackingrate = 3;
					}
					alpaca_device->mount.trackingrates[3] = true;
				}
			}
		}
	} else if (!strcmp(property->name, MOUNT_SIDE_OF_PIER_PROPERTY_NAME)) {
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, MOUNT_SIDE_OF_PIER_WEST_ITEM_NAME)) {
					alpaca_device->mount.sideofpier = item->sw.value ? 2 : 1;
				}
			}
		}
	}
}

long indigo_alpaca_mount_get_command(indigo_alpaca_device *alpaca_device, int version, char *command, char *buffer, long buffer_length) {
	if (!strcmp(command, "supportedactions")) {
		return snprintf(buffer, buffer_length, "\"Value\": [ ], \"ErrorNumber\": 0, \"ErrorMessage\": \"\"");
	}
	if (!strcmp(command, "interfaceversion")) {
		int value;
		indigo_alpaca_error result = alpaca_get_interfaceversion(alpaca_device, version, &value);
	return indigo_alpaca_append_value_int(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "canpulseguide")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_canpulseguide(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "ispulseguiding")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_ispulseguiding(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "cansetguiderates")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_cansetguiderates(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "guideratedeclination")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_guideratedeclination(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "guideraterightascension")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_guideraterightascension(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "athome")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_athome(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "atpark")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_atpark(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "canpark") || !strcmp(command, "canunpark")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_canpark(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "canslew") || !strcmp(command, "canslewasync")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_canslew(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "cansync")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_cansync(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "cansettracking")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_cansettracking(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "siderealtime")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_siderealtime(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "equatorialsystem")) {
		int value = 0;
		indigo_alpaca_error result = alpaca_get_equatorialsystem(alpaca_device, version, &value);
	return indigo_alpaca_append_value_int(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "declination")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_declination(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "rightascension")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_rightascension(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "altitude")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_altitude(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "azimuth")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_azimuth(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "targetdeclination")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_targetdeclination(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "targetrightascension")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_targetrightascension(alpaca_device, version, &value);
	return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "slewing")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_slewing(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "tracking")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_tracking(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "trackingrate")) {
		int value = false;
		indigo_alpaca_error result = alpaca_get_trackingrate(alpaca_device, version, &value);
	return indigo_alpaca_append_value_int(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "trackingrates")) {
		bool value[4] = { false };
		indigo_alpaca_error result = alpaca_get_trackingrates(alpaca_device, version, value);
		if (value[0]) {
			return snprintf(buffer, buffer_length, "\"Value\": [ 0%s%s%s ], \"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", value[0] ? ", 1" : "", value[1] ? ", 2" : "", value[3] ? ", 3" : "", result, indigo_alpaca_error_string(result));
		}
		return snprintf(buffer, buffer_length, "\"Value\": [ ], \"ErrorNumber\": 0, \"ErrorMessage\": \"\"");
	}
	if (!strcmp(command, "sideofpier")) {
		int value = false;
		indigo_alpaca_error result = alpaca_get_sideofpier(alpaca_device, version, &value);
	return indigo_alpaca_append_value_int(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "alignmentmode")) {
		int value = false;
		indigo_alpaca_error result = alpaca_get_alignmentmode(alpaca_device, version, &value);
	return indigo_alpaca_append_value_int(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "cansetrightascensionrate")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_cansetrightascensionrate(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "cansetdeclinationrate")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_cansetdeclinationrate(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "rightascensionrate")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_rightascensionrate(alpaca_device, version, &value);
		return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "declinationrate")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_declinationrate(alpaca_device, version, &value);
		return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
//--------------- unfinished
	if (!strncmp(command, "can", 3)) {
		return snprintf(buffer, buffer_length, "\"Value\": false, \"ErrorNumber\": 0, \"ErrorMessage\": \"\"");
	}
	if (!strcmp(command, "axisrates")) {
		return snprintf(buffer, buffer_length, "\"Value\": [ ], \"ErrorNumber\": 0, \"ErrorMessage\": \"\"");
	}
	return snprintf(buffer, buffer_length, "\"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", indigo_alpaca_error_NotImplemented, indigo_alpaca_error_string(indigo_alpaca_error_NotImplemented));
}

long indigo_alpaca_mount_set_command(indigo_alpaca_device *alpaca_device, int version, char *command, char *buffer, long buffer_length, char *param_1, char *param_2) {
	if (!strcmp(command, "pulseguide")) {
		int direction = 0;
		int duration = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "Direction=%d", &direction) == 1 && sscanf(param_2, "Duration=%d", &duration) == 1) {
			result = alpaca_pulseguide(alpaca_device, version, direction, duration);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "guideratedeclination")) {
		double value = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "GuideRateDeclination=%lf", &value) == 1) {
			result = alpaca_set_guideratedeclination(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "guideraterightascension")) {
		double value = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "GuideRateRightAscension=%lf", &value) == 1) {
			result = alpaca_set_guideraterightascension(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "rightascensionrate")) {
		double value = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "RightAscensionRate=%lf", &value) == 1) {
			result = alpaca_set_rightascensionrate(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "declinationrate")) {
		double value = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "DeclinationRate=%lf", &value) == 1) {
			result = alpaca_set_declinationrate(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "tracking")) {
		bool value = !strcasecmp(param_1, "Tracking=true");
		indigo_alpaca_error result = alpaca_set_tracking(alpaca_device, version, value);
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "trackingrate")) {
		int value = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "TrackingRate=%d", &value) == 1) {
			result = alpaca_set_trackingrate(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "targetdeclination")) {
		double value = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "TargetDeclination=%lf", &value) == 1) {
			result = alpaca_set_targetdeclination(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "targetrightascension")) {
		double value = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "TargetRightAscension=%lf", &value) == 1) {
			result = alpaca_set_targetrightascension(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "park")) {
		indigo_alpaca_error result = alpaca_park(alpaca_device, version);
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "unpark")) {
		indigo_alpaca_error result = alpaca_unpark(alpaca_device, version);
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "abortslew")) {
		indigo_alpaca_error result = alpaca_abortslew(alpaca_device, version);
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "slewtotarget")) {
		indigo_alpaca_error result = alpaca_slewtotarget(alpaca_device, version);
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "slewtotargetasync")) {
		indigo_alpaca_error result = alpaca_slewtotargetasync(alpaca_device, version);
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "synctotarget")) {
		indigo_alpaca_error result = alpaca_synctotarget(alpaca_device, version);
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "slewtocoordinates")) {
		double rightascension = 0;
		double declination = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "Declination=%lf", &declination) == 1 && sscanf(param_2, "RightAscension=%lf", &rightascension) == 1) {
			result = alpaca_slewtocoordinates(alpaca_device, version, rightascension, declination);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "slewtocoordinatesasync")) {
		double rightascension = 0;
		double declination = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "Declination=%lf", &declination) == 1 && sscanf(param_2, "RightAscension=%lf", &rightascension) == 1) {
			result = alpaca_slewtocoordinatesasync(alpaca_device, version, rightascension, declination);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "synctocoordinates")) {
		double rightascension = 0;
		double declination = 0;
		indigo_alpaca_error result;
		if (sscanf(param_1, "Declination=%lf", &declination) == 1 && sscanf(param_2, "RightAscension=%lf", &rightascension) == 1) {
			result = alpaca_synctocoordinates(alpaca_device, version, rightascension, declination);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	return snprintf(buffer, buffer_length, "\"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", indigo_alpaca_error_NotImplemented, indigo_alpaca_error_string(indigo_alpaca_error_NotImplemented));
}
