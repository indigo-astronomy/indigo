// Copyright (c) 2018-2026 CloudMakers, s. r. o.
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
// Sexagesimal buffer handling refactored by OpenAI Codex (2026).

// version history
// 2.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>
// 3.0 refactoring by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO Mount control agent
 \file indigo_agent_mount.c
 */

#define DRIVER_VERSION 0x03000021
#define DRIVER_NAME	"indigo_agent_mount"

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include <errno.h>
#include <sys/types.h>

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_filter.h>
#include <indigo/indigo_mount_driver.h>
#include <indigo/indigo_ccd_driver.h>
#include <indigo/indigo_rotator_driver.h>
#include <indigo/indigo_align.h>
#include <indigo/indigo_dome_azimuth.h>

#include "indigo_agent_mount.h"

/* A slew or a sync has reached its target when the mount reports a position within this angle (degrees) of it. Generous on purpose:
   mounts round their coordinates (low precision LX200: 6 s of RA, 1'), apply refraction or a pointing model, and keep tracking after the
   end of the slew, while a mount that did not move at all is degrees away in every practical case. Both positions are the J2000
   coordinates of MOUNT_EQUATORIAL_COORDINATES on the bus, so no conversion of the epoch is involved. */
#define TARGET_TOLERANCE																0.25

/* A position that changed by less than this angle (degrees) is unchanged. */
#define POSITION_UNCHANGED															(1.0 / 3600)

#define DEVICE_PRIVATE_DATA														((mount_agent_private_data *)device->private_data)
#define CLIENT_PRIVATE_DATA														((mount_agent_private_data *)FILTER_CLIENT_CONTEXT->device->private_data)

#define AGENT_GEOGRAPHIC_COORDINATES_PROPERTY					(DEVICE_PRIVATE_DATA->agent_geographic_property)
#define AGENT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM  	(AGENT_GEOGRAPHIC_COORDINATES_PROPERTY->items+0)
#define AGENT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM  	(AGENT_GEOGRAPHIC_COORDINATES_PROPERTY->items+1)
#define AGENT_GEOGRAPHIC_COORDINATES_ELEVATION_ITEM  	(AGENT_GEOGRAPHIC_COORDINATES_PROPERTY->items+2)

#define AGENT_SITE_DATA_SOURCE_PROPERTY								(DEVICE_PRIVATE_DATA->agent_site_data_source_property)
#define AGENT_SITE_DATA_SOURCE_HOST_ITEM  						(AGENT_SITE_DATA_SOURCE_PROPERTY->items+0)
#define AGENT_SITE_DATA_SOURCE_MOUNT_ITEM  						(AGENT_SITE_DATA_SOURCE_PROPERTY->items+1)
#define AGENT_SITE_DATA_SOURCE_DOME_ITEM  						(AGENT_SITE_DATA_SOURCE_PROPERTY->items+2)
#define AGENT_SITE_DATA_SOURCE_GPS_ITEM  							(AGENT_SITE_DATA_SOURCE_PROPERTY->items+3)

#define AGENT_SET_HOST_TIME_PROPERTY									(DEVICE_PRIVATE_DATA->agent_set_host_time_property)
#define AGENT_SET_HOST_TIME_MOUNT_ITEM  							(AGENT_SET_HOST_TIME_PROPERTY->items+0)
#define AGENT_SET_HOST_TIME_DOME_ITEM  								(AGENT_SET_HOST_TIME_PROPERTY->items+1)

#define AGENT_ABORT_RELATED_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->agent_related_processes_property)
#define AGENT_ABORT_IMAGER_ITEM  											(AGENT_ABORT_RELATED_PROCESS_PROPERTY->items+0)
#define AGENT_ABORT_GUIDER_ITEM  											(AGENT_ABORT_RELATED_PROCESS_PROPERTY->items+1)

#define AGENT_LX200_SERVER_PROPERTY										(DEVICE_PRIVATE_DATA->agent_lx200_server_property)
#define AGENT_LX200_SERVER_STOPPED_ITEM								(AGENT_LX200_SERVER_PROPERTY->items+0)
#define AGENT_LX200_SERVER_STARTED_ITEM								(AGENT_LX200_SERVER_PROPERTY->items+1)

#define AGENT_LX200_CONFIGURATION_PROPERTY						(DEVICE_PRIVATE_DATA->agent_lx200_configuration_property)
#define AGENT_LX200_CONFIGURATION_PORT_ITEM						(AGENT_LX200_CONFIGURATION_PROPERTY->items+0)
#define AGENT_LX200_CONFIGURATION_EPOCH_ITEM					(AGENT_LX200_CONFIGURATION_PROPERTY->items+1)

#define AGENT_LIMITS_PROPERTY													(DEVICE_PRIVATE_DATA->agent_limits_property)
#define AGENT_HA_TRACKING_LIMIT_ITEM									(AGENT_LIMITS_PROPERTY->items+0)
#define AGENT_LOCAL_TIME_LIMIT_ITEM										(AGENT_LIMITS_PROPERTY->items+1)
#define AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM		(AGENT_LIMITS_PROPERTY->items+2)

#define AGENT_MOUNT_FOV_PROPERTY											(DEVICE_PRIVATE_DATA->agent_fov_property)
#define AGENT_MOUNT_FOV_ANGLE_ITEM										(AGENT_MOUNT_FOV_PROPERTY->items+0)
#define AGENT_MOUNT_FOV_WIDTH_ITEM										(AGENT_MOUNT_FOV_PROPERTY->items+1)
#define AGENT_MOUNT_FOV_HEIGHT_ITEM										(AGENT_MOUNT_FOV_PROPERTY->items+2)

#define AGENT_MOUNT_TARGET_COORDINATES_PROPERTY				(DEVICE_PRIVATE_DATA->agent_target_coordinates_property)
#define AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM				(AGENT_MOUNT_TARGET_COORDINATES_PROPERTY->items+0)
#define AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM				(AGENT_MOUNT_TARGET_COORDINATES_PROPERTY->items+1)

#define AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY			(DEVICE_PRIVATE_DATA->agent_display_coordinates_property)
#define AGENT_MOUNT_DISPLAY_COORDINATES_RA_JNOW_ITEM	(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+0)
#define AGENT_MOUNT_DISPLAY_COORDINATES_DEC_JNOW_ITEM	(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+1)
#define AGENT_MOUNT_DISPLAY_COORDINATES_ALT_ITEM			(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+2)
#define AGENT_MOUNT_DISPLAY_COORDINATES_AZ_ITEM				(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+3)
#define AGENT_MOUNT_DISPLAY_COORDINATES_AIRMASS_ITEM	(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+4)
#define AGENT_MOUNT_DISPLAY_COORDINATES_HA_ITEM				(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+5)
#define AGENT_MOUNT_DISPLAY_COORDINATES_RISE_ITEM			(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+6)
#define AGENT_MOUNT_DISPLAY_COORDINATES_TRANSIT_ITEM	(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+7)
#define AGENT_MOUNT_DISPLAY_COORDINATES_SET_ITEM			(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+8)
#define AGENT_MOUNT_DISPLAY_COORDINATES_TIME_TO_TRANSIT_ITEM			(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+9)
#define AGENT_MOUNT_DISPLAY_COORDINATES_FLIP_REQUIRED_ITEM			(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+10)
#define AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM			(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+11)
#define AGENT_MOUNT_DISPLAY_COORDINATES_DEROTATION_RATE_ITEM			(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items+12)

#define AGENT_ABORT_PROCESS_PROPERTY									(DEVICE_PRIVATE_DATA->agent_abort_process_property)
#define AGENT_ABORT_PROCESS_ITEM      								(AGENT_ABORT_PROCESS_PROPERTY->items+0)

#define AGENT_START_PROCESS_PROPERTY									(DEVICE_PRIVATE_DATA->agent_start_process_property)
#define AGENT_MOUNT_START_SLEW_ITEM  									(AGENT_START_PROCESS_PROPERTY->items+0)
#define AGENT_MOUNT_START_SYNC_ITEM  									(AGENT_START_PROCESS_PROPERTY->items+1)
#define AGENT_MOUNT_START_PARK_ITEM  									(AGENT_START_PROCESS_PROPERTY->items+2)
#define AGENT_MOUNT_START_UNPARK_ITEM  								(AGENT_START_PROCESS_PROPERTY->items+3)
#define AGENT_MOUNT_START_HOME_ITEM  									(AGENT_START_PROCESS_PROPERTY->items+4)
#define AGENT_MOUNT_START_TRACKING_ON_ITEM  					(AGENT_START_PROCESS_PROPERTY->items+5)
#define AGENT_MOUNT_START_TRACKING_OFF_ITEM  					(AGENT_START_PROCESS_PROPERTY->items+6)
#define AGENT_DOME_START_PARK_ITEM  									(AGENT_START_PROCESS_PROPERTY->items+7)
#define AGENT_DOME_START_UNPARK_ITEM  								(AGENT_START_PROCESS_PROPERTY->items+8)
#define AGENT_DOME_START_OPEN_ITEM  									(AGENT_START_PROCESS_PROPERTY->items+9)
#define AGENT_DOME_START_CLOSE_ITEM 									(AGENT_START_PROCESS_PROPERTY->items+10)
#define AGENT_RESET_ITEM 															(AGENT_START_PROCESS_PROPERTY->items+11)

#define AGENT_PROCESS_FEATURES_PROPERTY								(DEVICE_PRIVATE_DATA->agent_process_features_property)
#define AGENT_MOUNT_ENABLE_HA_LIMIT_FEATURE_ITEM			(AGENT_PROCESS_FEATURES_PROPERTY->items+0)
#define AGENT_MOUNT_ENABLE_TIME_LIMIT_FEATURE_ITEM		(AGENT_PROCESS_FEATURES_PROPERTY->items+1)
#define AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM					(AGENT_PROCESS_FEATURES_PROPERTY->items+2)
#define AGENT_MOUNT_MAKE_DOME_SLAVING_PERSISTENT_ITEM	(AGENT_PROCESS_FEATURES_PROPERTY->items+3)
#define AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM						(AGENT_PROCESS_FEATURES_PROPERTY->items+4)
#define AGENT_MOUNT_MAKE_FIELD_DEROTATION_PERSISTENT_ITEM		(AGENT_PROCESS_FEATURES_PROPERTY->items+5)
#define AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM			(AGENT_PROCESS_FEATURES_PROPERTY->items+6)

#define AGENT_MOUNT_STATE_PROPERTY										(DEVICE_PRIVATE_DATA->agent_mount_state_property)
#define AGENT_MOUNT_STATE_SLEW_ITEM										(AGENT_MOUNT_STATE_PROPERTY->items+0)
#define AGENT_MOUNT_STATE_PARK_ITEM										(AGENT_MOUNT_STATE_PROPERTY->items+1)
#define AGENT_MOUNT_STATE_HOME_ITEM										(AGENT_MOUNT_STATE_PROPERTY->items+2)
#define AGENT_MOUNT_STATE_TRACKING_ITEM								(AGENT_MOUNT_STATE_PROPERTY->items+3)
#define AGENT_MOUNT_STATE_DOME_SLAVING_ITEM						(AGENT_MOUNT_STATE_PROPERTY->items+4)
#define AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM					(AGENT_MOUNT_STATE_PROPERTY->items+5)

#define AGENT_DOME_STATE_PROPERTY											(DEVICE_PRIVATE_DATA->agent_dome_state_property)
#define AGENT_DOME_STATE_SLEW_ITEM										(AGENT_DOME_STATE_PROPERTY->items+0)
#define AGENT_DOME_STATE_PARK_ITEM										(AGENT_DOME_STATE_PROPERTY->items+1)
#define AGENT_DOME_STATE_OPEN_ITEM										(AGENT_DOME_STATE_PROPERTY->items+2)

#define AGENT_MOUNT_FEATURES_PROPERTY									(DEVICE_PRIVATE_DATA->agent_mount_features_property)
#define AGENT_MOUNT_FEATURES_CAN_SLEW_ITEM						(AGENT_MOUNT_FEATURES_PROPERTY->items+0)
#define AGENT_MOUNT_FEATURES_CAN_SYNC_ITEM						(AGENT_MOUNT_FEATURES_PROPERTY->items+1)
#define AGENT_MOUNT_FEATURES_CAN_PARK_ITEM						(AGENT_MOUNT_FEATURES_PROPERTY->items+2)
#define AGENT_MOUNT_FEATURES_CAN_HOME_ITEM						(AGENT_MOUNT_FEATURES_PROPERTY->items+3)
#define AGENT_MOUNT_FEATURES_CAN_TRACK_ITEM						(AGENT_MOUNT_FEATURES_PROPERTY->items+4)

#define AGENT_DOME_FEATURES_PROPERTY									(DEVICE_PRIVATE_DATA->agent_dome_features_property)
#define AGENT_DOME_FEATURES_CAN_SLEW_ITEM							(AGENT_DOME_FEATURES_PROPERTY->items+0)
#define AGENT_DOME_FEATURES_CAN_SYNC_ITEM							(AGENT_DOME_FEATURES_PROPERTY->items+1)
#define AGENT_DOME_FEATURES_CAN_PARK_ITEM							(AGENT_DOME_FEATURES_PROPERTY->items+2)
#define AGENT_DOME_FEATURES_CAN_OPEN_ITEM							(AGENT_DOME_FEATURES_PROPERTY->items+3)

typedef struct {
	indigo_property *agent_geographic_property;
	indigo_property *agent_site_data_source_property;
	indigo_property *agent_set_host_time_property;
	indigo_property *agent_related_processes_property;
	indigo_property *agent_lx200_server_property;
	indigo_property *agent_lx200_configuration_property;
	indigo_property *agent_limits_property;
	indigo_property *agent_fov_property;
	indigo_property *agent_target_coordinates_property;
	indigo_property *agent_display_coordinates_property;
	indigo_property *agent_abort_process_property;
	indigo_property *agent_start_process_property;
	indigo_property *agent_process_features_property;
	indigo_property *agent_mount_state_property;
	indigo_property *agent_dome_state_property;
	indigo_property *agent_mount_features_property;
	indigo_property *agent_dome_features_property;
	bool show_negative_time_past_transit;
	int selected_mount_index;
	indigo_property_state mount_eq_coordinates_state;
	int mount_side_of_pier;
	double mount_ra, mount_dec;
	double mount_requested_ra, mount_requested_dec;
	double mount_latitude, mount_longitude, mount_elevation;
	bool mount_state_defined;
	bool mount_parking, mount_parked, mount_unparked;
	indigo_property_state mount_park_state;
	bool mount_park_unparked_item;
	unsigned mount_park_updates;
	double mount_goto_ra, mount_goto_dec;
	bool mount_goto_pending, mount_goto_accepted, mount_goto_sync;
	bool mount_tracking, mount_stopped;
	bool mount_homing, mount_homed;
	double mount_target_ra, mount_target_dec;
	bool equatorial_coordinates_defined;
	int selected_dome_index;
	bool dome_state_defined;
	double dome_latitude, dome_longitude, dome_elevation;
	bool dome_parking, dome_parked, dome_unparked, dome_opened, dome_shutter_moving, dome_closed;
	indigo_property_state dome_horizontal_coordinates_state;
	double dome_azimuth;
	double dome_slaving_threshold;
	double dome_radius, dome_shutter_width, dome_mount_pivot_offset_ew, dome_mount_pivot_offset_ns, dome_mount_pivot_ota_offset, dome_mount_pivot_vertical_offset;
	int selected_gps_index;
	double gps_latitude, gps_longitude, gps_elevation;
	bool site_unset_warned;
	int selected_rotator_index;
	indigo_property_state rotator_position_state;
	double rotator_position;
	double initial_frame_rotation;
	indigo_uni_handle *server_handle;
	pthread_mutex_t mutex;
	bool restoring;
} mount_agent_private_data;

typedef struct {
	indigo_uni_handle *handle;
	indigo_device *device;
} handler_data;

// Returns false when the configuration is locked by a load or another save and nothing was saved.
static bool save_config(indigo_device *device) {
	// A configuration load replays the saved files property by property, the common file first; saving its intermediate state
	// would overwrite the configuration file being loaded.
	if (DEVICE_PRIVATE_DATA->restoring) {
		return true;
	}
	if (pthread_mutex_trylock(&DEVICE_CONTEXT->config_mutex) == 0) {
		pthread_mutex_unlock(&DEVICE_CONTEXT->config_mutex);
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
		indigo_save_property(device, NULL, AGENT_GEOGRAPHIC_COORDINATES_PROPERTY);
		indigo_save_property(device, NULL, AGENT_SITE_DATA_SOURCE_PROPERTY);
		indigo_save_property(device, NULL, AGENT_LX200_CONFIGURATION_PROPERTY);
		indigo_save_property(device, NULL, AGENT_MOUNT_FOV_PROPERTY);
		indigo_save_property(device, NULL, AGENT_SET_HOST_TIME_PROPERTY);
		indigo_save_property(device, NULL, ADDITIONAL_INSTANCES_PROPERTY);
		if (!AGENT_MOUNT_MAKE_DOME_SLAVING_PERSISTENT_ITEM->sw.value) {
			AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value = false;
		}
		if (!AGENT_MOUNT_MAKE_FIELD_DEROTATION_PERSISTENT_ITEM->sw.value) {
			AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value = false;
		}
		indigo_save_property(device, NULL, AGENT_PROCESS_FEATURES_PROPERTY);
		AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value = AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.previous_value;
		AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value = AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.previous_value;
		double tmp_ha_tracking_limit = AGENT_HA_TRACKING_LIMIT_ITEM->number.value;
		AGENT_HA_TRACKING_LIMIT_ITEM->number.value = AGENT_HA_TRACKING_LIMIT_ITEM->number.target;
		double tmp_local_time_limit = AGENT_LOCAL_TIME_LIMIT_ITEM->number.value;
		AGENT_LOCAL_TIME_LIMIT_ITEM->number.value = AGENT_LOCAL_TIME_LIMIT_ITEM->number.target;
		indigo_save_property(device, NULL, AGENT_LIMITS_PROPERTY);
		AGENT_HA_TRACKING_LIMIT_ITEM->number.value = tmp_ha_tracking_limit;
		 AGENT_LOCAL_TIME_LIMIT_ITEM->number.value = tmp_local_time_limit;
		bool saved = DEVICE_CONTEXT->property_save_file_handle != NULL;
		if (saved) {
			indigo_uni_close(&DEVICE_CONTEXT->property_save_file_handle);
			// With a saved file LOAD and REMOVE apply, a later CONFIG.LOAD reads the file only with them.
			if (CONFIG_PROPERTY->count != 3) {
				indigo_delete_property(device, CONFIG_PROPERTY, NULL);
				CONFIG_PROPERTY->count = 3;
				indigo_define_property(device, CONFIG_PROPERTY, NULL);
			}
		}
		// A running configuration load keeps CONFIG BUSY until it ends.
		if (CONFIG_PROPERTY->state != INDIGO_BUSY_STATE) {
			CONFIG_PROPERTY->state = saved ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
			CONFIG_SAVE_ITEM->sw.value = false;
			indigo_update_property(device, CONFIG_PROPERTY, NULL);
		}
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		return true;
	}
	return false;
}

static bool validate_related_agent(indigo_device *device, indigo_property *info_property, int mask) {
	if (!strncmp(info_property->device, "Imager Agent", 12)) {
		return true;
	}
	if (!strncmp(info_property->device, "Guider Agent", 12)) {
		return true;
	}
	if (!strncmp(info_property->device, "Astrometry Agent", 16)) {
		return true;
	}
	if (!strncmp(info_property->device, "ASTAP Agent", 11)) {
		return true;
	}
	if (!strncmp(info_property->device, "Platesolver Agent", sizeof("Platesolver Agent") - 1)) {
		return true;
	}
	if (!strncmp(info_property->device, "INDIGO Solver Agent", 19)) {
		return true;
	}
	// the Solver Agent of older INDIGO servers
	if (!strncmp(info_property->device, "Solver Agent", 12)) {
		return true;
	}
	return false;
}

static bool fix_dome_azimuth(indigo_device *device, double ra, double dec, int side_of_pier, double *az) {
	time_t utc = time(NULL);
	double lst = indigo_lst(&utc, AGENT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value);
	double ha = indigo_map24(lst - ra);
	*az = indigo_dome_solve_azimuth(ha, dec, AGENT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value, DEVICE_PRIVATE_DATA->dome_radius, DEVICE_PRIVATE_DATA->dome_mount_pivot_vertical_offset, DEVICE_PRIVATE_DATA->dome_mount_pivot_ota_offset, DEVICE_PRIVATE_DATA->dome_mount_pivot_offset_ns, DEVICE_PRIVATE_DATA->dome_mount_pivot_offset_ew, side_of_pier);
	*az = round(*az * 100) / 100;
	double diff = indigo_azimuth_distance(DEVICE_PRIVATE_DATA->dome_azimuth, *az);
	return diff >= DEVICE_PRIVATE_DATA->dome_slaving_threshold;
}


static void abort_process(indigo_device *device) {
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_ABORT_MOTION_PROPERTY_NAME, MOUNT_ABORT_MOTION_ITEM_NAME, true);
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_ABORT_MOTION_PROPERTY_NAME, DOME_ABORT_MOTION_ITEM_NAME, true);
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, ROTATOR_ABORT_MOTION_PROPERTY_NAME, ROTATOR_ABORT_MOTION_ITEM_NAME, true);
}

typedef enum {
	MOUNT_DOME_CONTROL_SLEW,
	MOUNT_DOME_CONTROL_SYNC
} control_operation;

static void abort_imager_process(indigo_device *device, char *reason);
static void abort_guider_process(indigo_device *device, char *reason);
static void reset_star_selection(indigo_device *device, char *reason);

/* Both lights report a mode and not an operation, so they are IDLE when not slaved or
   derotated, OK while slaved or derotated and ALERT on error, never BUSY.
   Set only the lights this operation is actually driving, leave the others as they are. */
static void set_slaving_lights(indigo_device *device, bool control_dome, bool control_rotator, indigo_property_state dome_slaving, indigo_property_state field_derotation) {
	if (control_dome) {
		AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = dome_slaving;
	}
	if (control_rotator) {
		AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM->light.value = field_derotation;
	}
	if (control_dome || control_rotator) {
		indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
	}
}

/* The mount is unparked only when MOUNT_PARK has finished: OK with UNPARKED. A mount may report "not parked" in MOUNT_STATE while MOUNT_PARK
   is still BUSY, and a coordinates request sent then may be refused or dropped by the mount driver. */
static bool mount_unpark_finished(indigo_device *device) {
	return DEVICE_PRIVATE_DATA->mount_unparked && DEVICE_PRIVATE_DATA->mount_park_state == INDIGO_OK_STATE && DEVICE_PRIVATE_DATA->mount_park_unparked_item;
}

static bool unpark_before_coordinates(indigo_device *device, bool control_dome) {
	bool unpark_mount = AGENT_MOUNT_FEATURES_CAN_PARK_ITEM->sw.value && !DEVICE_PRIVATE_DATA->mount_unparked;
	bool unpark_dome = control_dome && AGENT_DOME_FEATURES_CAN_PARK_ITEM->sw.value && !DEVICE_PRIVATE_DATA->dome_unparked;
	unsigned park_updates = DEVICE_PRIVATE_DATA->mount_park_updates;
	if (unpark_mount) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_UNPARKED_ITEM_NAME, true);
	}
	if (unpark_dome) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_PARK_PROPERTY_NAME, DOME_PARK_UNPARKED_ITEM_NAME, true);
	}
	for (int i = 0; i < 180000; i++) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE || !INDIGO_FILTER_MOUNT_SELECTED || (control_dome && !INDIGO_FILTER_DOME_SELECTED)) {
			return false;
		}
		bool mount_park_failed = DEVICE_PRIVATE_DATA->mount_park_updates != park_updates && DEVICE_PRIVATE_DATA->mount_park_state == INDIGO_ALERT_STATE;
		if ((unpark_mount && (!AGENT_MOUNT_FEATURES_CAN_PARK_ITEM->sw.value || AGENT_MOUNT_STATE_PARK_ITEM->light.value == INDIGO_ALERT_STATE || mount_park_failed)) || (unpark_dome && (!AGENT_DOME_FEATURES_CAN_PARK_ITEM->sw.value || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_ALERT_STATE))) {
			return false;
		}
		if ((!unpark_mount || mount_unpark_finished(device)) && (!unpark_dome || DEVICE_PRIVATE_DATA->dome_unparked)) {
			return true;
		}
		indigo_usleep(1000);
	}
	return false;
}

/* Angle between two equatorial positions in degrees, right ascensions in hours (haversine, exact for small angles). */
static double angular_distance(double ra1, double dec1, double ra2, double dec2) {
	double d_ra = (ra1 - ra2) * 15 * M_PI / 180, d_dec = (dec1 - dec2) * M_PI / 180;
	double h = sin(d_dec / 2) * sin(d_dec / 2) + cos(dec1 * M_PI / 180) * cos(dec2 * M_PI / 180) * sin(d_ra / 2) * sin(d_ra / 2);
	return 2 * asin(fmin(1, sqrt(h))) * 180 / M_PI;
}

static void mount_dome_control(indigo_device *device, bool control_dome, bool control_rotator, control_operation operation) {
	const char *mount_operation = operation == MOUNT_DOME_CONTROL_SYNC ? MOUNT_ON_COORDINATES_SET_SYNC_ITEM_NAME : MOUNT_ON_COORDINATES_SET_TRACK_ITEM_NAME;
	const char *rotator_operation = operation == MOUNT_DOME_CONTROL_SYNC ? ROTATOR_ON_POSITION_SET_SYNC_ITEM_NAME : ROTATOR_ON_POSITION_SET_GOTO_ITEM_NAME;
	if (!unpark_before_coordinates(device, control_dome)) {
		AGENT_MOUNT_START_SLEW_ITEM->sw.value = AGENT_MOUNT_START_SYNC_ITEM->sw.value = false;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Unpark failed or was interrupted");
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		}
		set_slaving_lights(device, control_dome, control_rotator, INDIGO_IDLE_STATE, INDIGO_IDLE_STATE);
		return;
	}
	time_t utc = time(NULL);
	double lst = indigo_lst(&utc, AGENT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value);
	double target_ha = fmod((lst - AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.target + 24), 24);
	double parallactic_angle = indigo_parallactic_angle(target_ha * 15, AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.target, AGENT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value);
	if (control_dome) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_ON_COORDINATES_SET_PROPERTY_NAME, DOME_ON_COORDINATES_SET_GOTO_ITEM_NAME, true);
	}
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, mount_operation, true);
	if (control_rotator) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, ROTATOR_ON_POSITION_SET_PROPERTY_NAME, rotator_operation, true);
	}
	if (control_dome) {
		double az;
		if (fix_dome_azimuth(device, AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.target,  AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.target, 0, &az)) {
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_HORIZONTAL_COORDINATES_PROPERTY_NAME, DOME_HORIZONTAL_COORDINATES_AZ_ITEM_NAME, az);
			AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
		}
	}
	double target_ra = AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.target, target_dec = AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.target;
	double start_ra = DEVICE_PRIVATE_DATA->mount_ra, start_dec = DEVICE_PRIVATE_DATA->mount_dec;
	{
		static const char *names[] = { MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME };
		double values[] = { target_ra, target_dec };
		DEVICE_PRIVATE_DATA->mount_goto_ra = target_ra;
		DEVICE_PRIVATE_DATA->mount_goto_dec = target_dec;
		DEVICE_PRIVATE_DATA->mount_goto_accepted = false;
		DEVICE_PRIVATE_DATA->mount_goto_sync = operation == MOUNT_DOME_CONTROL_SYNC;
		DEVICE_PRIVATE_DATA->mount_goto_pending = true;
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME, 2, names, values);
	}
	if (control_rotator) {
		double target_rotator_position = parallactic_angle + DEVICE_PRIVATE_DATA->initial_frame_rotation;
		if (target_rotator_position < 0) {
			target_rotator_position += 360;
		} else if (target_rotator_position >= 360) {
			target_rotator_position -= 360;
		}
		double rotation_diff = fabs(indigo_angle_difference(DEVICE_PRIVATE_DATA->rotator_position, target_rotator_position));
		if (rotation_diff >= 0.005) {
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, ROTATOR_POSITION_PROPERTY_NAME, ROTATOR_POSITION_ITEM_NAME, target_rotator_position);
			AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM->light.value = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
		} else {
			control_rotator = false;
		}
	}
	bool mount_busy_seen = false;
	bool dome_busy_seen = false;
	bool rotator_busy_seen = false;
	for (int i = 0; i < 3000; i++) {
		if (DEVICE_PRIVATE_DATA->mount_eq_coordinates_state == INDIGO_BUSY_STATE) {
			mount_busy_seen = true;
		}
		if (control_dome && DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state == INDIGO_BUSY_STATE) {
			dome_busy_seen = true;
		}
		if (control_rotator && DEVICE_PRIVATE_DATA->rotator_position_state == INDIGO_BUSY_STATE) {
			rotator_busy_seen = true;
		}
		if (mount_busy_seen && (!control_dome || dome_busy_seen) && (!control_rotator || rotator_busy_seen)) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && !mount_busy_seen && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state != INDIGO_BUSY_STATE) {
		indigo_debug("MOUNT_EQUATORIAL_COORDINATES didn't become BUSY in 3s");
	}
	if (control_dome && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && !dome_busy_seen && DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state != INDIGO_BUSY_STATE) {
		indigo_debug("DOME_HORIZONTAL_COORDINATES didn't become BUSY in 3s");
	}
	if (control_rotator && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && !rotator_busy_seen && DEVICE_PRIVATE_DATA->rotator_position_state != INDIGO_BUSY_STATE) {
		indigo_debug("ROTATOR_POSITION didn't become BUSY in 3s");
	}
	for (int i = 0; i < 180000; i++) {
		bool mount_busy = DEVICE_PRIVATE_DATA->mount_eq_coordinates_state == INDIGO_BUSY_STATE;
		bool dome_busy = control_dome && DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state == INDIGO_BUSY_STATE;
		bool rotator_busy = control_rotator && DEVICE_PRIVATE_DATA->rotator_position_state == INDIGO_BUSY_STATE;
		if (!mount_busy && !dome_busy && !rotator_busy) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	// 10s for ramp down after abort
	for (int i = 0; i < 10000; i++) {
		bool mount_busy = DEVICE_PRIVATE_DATA->mount_eq_coordinates_state == INDIGO_BUSY_STATE;
		bool dome_busy = control_dome && DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state == INDIGO_BUSY_STATE;
		bool rotator_busy = control_rotator && DEVICE_PRIVATE_DATA->rotator_position_state == INDIGO_BUSY_STATE;
		if (!mount_busy && !dome_busy && !rotator_busy) {
			break;
		}
		indigo_usleep(1000);
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state == INDIGO_BUSY_STATE) {
		indigo_error("MOUNT_EQUATORIAL_COORDINATES didn't become OK in 180s");
	}
	if (control_dome && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state == INDIGO_BUSY_STATE) {
		indigo_error("DOME_HORIZONTAL_COORDINATES didn't become OK in 180s");
	}
	if (control_rotator && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->rotator_position_state == INDIGO_BUSY_STATE) {
		indigo_error("ROTATOR_POSITION didn't become OK in 180s");
	}
	DEVICE_PRIVATE_DATA->mount_goto_pending = false;
	/* A mount that reports OK is believed only when it is where it was sent: a request that was dropped (e.g. while the mount was BUSY with
	   an unpark) and a slew that stopped short end OK as well. A slew that was never accepted (no BUSY with its target) and did not move the
	   mount failed even when the target is within the tolerance, unless the mount was at the target already. A sync that was never accepted
	   (no publication with its coordinates as targets) failed: the OK is that of another operation, e.g. a slew that refused the sync. */
	char failure[INDIGO_VALUE_SIZE] = { 0 };
	if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state == INDIGO_OK_STATE) {
		double distance = angular_distance(DEVICE_PRIVATE_DATA->mount_ra, DEVICE_PRIVATE_DATA->mount_dec, target_ra, target_dec);
		if (operation == MOUNT_DOME_CONTROL_SYNC && !DEVICE_PRIVATE_DATA->mount_goto_accepted) {
			snprintf(failure, sizeof(failure), "Mount did not accept the sync");
		} else if (distance > TARGET_TOLERANCE) {
			snprintf(failure, sizeof(failure), "Mount did not reach the target, it is %.1f' away", distance * 60);
		} else if (operation == MOUNT_DOME_CONTROL_SLEW && !DEVICE_PRIVATE_DATA->mount_goto_accepted && angular_distance(DEVICE_PRIVATE_DATA->mount_ra, DEVICE_PRIVATE_DATA->mount_dec, start_ra, start_dec) < POSITION_UNCHANGED && angular_distance(start_ra, start_dec, target_ra, target_dec) >= POSITION_UNCHANGED) {
			snprintf(failure, sizeof(failure), "Mount did not start the slew");
		}
	}
	AGENT_MOUNT_START_SLEW_ITEM->sw.value = AGENT_MOUNT_START_SYNC_ITEM->sw.value = false;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		set_slaving_lights(device, control_dome, control_rotator, INDIGO_IDLE_STATE, INDIGO_IDLE_STATE);
	} else if (*failure || DEVICE_PRIVATE_DATA->mount_eq_coordinates_state != INDIGO_OK_STATE || (control_dome && DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state != INDIGO_OK_STATE) || (control_rotator && DEVICE_PRIVATE_DATA->rotator_position_state != INDIGO_OK_STATE)) {
		if (!*failure && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state != INDIGO_OK_STATE && operation == MOUNT_DOME_CONTROL_SLEW) {
			snprintf(failure, sizeof(failure), "Mount slew failed");
		}
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		if (*failure) {
			indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "%s", failure);
		} else {
			indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		}
		/* Only the subsystem that failed raises its light, a failed mount slew is not a slaving failure */
		set_slaving_lights(
			device,
			control_dome,
			control_rotator,
			DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state == INDIGO_OK_STATE ? INDIGO_IDLE_STATE : INDIGO_ALERT_STATE,
			DEVICE_PRIVATE_DATA->rotator_position_state == INDIGO_OK_STATE ? INDIGO_IDLE_STATE : INDIGO_ALERT_STATE
		);
	} else {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		set_slaving_lights(device, control_dome, control_rotator, INDIGO_IDLE_STATE, INDIGO_IDLE_STATE);
	}
}

static void park_dome_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_PARK_PROPERTY_NAME, DOME_PARK_PARKED_ITEM_NAME, true);
	for (int i = 0; i < 180000; i++) {
		if (AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_OK_STATE || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_ALERT_STATE) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_DOME_START_PARK_ITEM->sw.value = false;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_OK_STATE ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void unpark_dome_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_PARK_PROPERTY_NAME, DOME_PARK_UNPARKED_ITEM_NAME, true);
	for (int i = 0; i < 180000; i++) {
		if (AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_IDLE_STATE || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_ALERT_STATE) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_DOME_START_UNPARK_ITEM->sw.value = false;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_IDLE_STATE ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void open_dome_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_SHUTTER_PROPERTY_NAME, DOME_SHUTTER_OPENED_ITEM_NAME, true);
	for (int i = 0; i < 180000; i++) {
		if (AGENT_DOME_STATE_OPEN_ITEM->light.value == INDIGO_OK_STATE || AGENT_DOME_STATE_OPEN_ITEM->light.value == INDIGO_ALERT_STATE) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_DOME_START_OPEN_ITEM->sw.value = false;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_DOME_STATE_OPEN_ITEM->light.value == INDIGO_OK_STATE ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void close_dome_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_SHUTTER_PROPERTY_NAME, DOME_SHUTTER_CLOSED_ITEM_NAME, true);
	for (int i = 0; i < 180000; i++) {
		if (AGENT_DOME_STATE_OPEN_ITEM->light.value == INDIGO_IDLE_STATE || AGENT_DOME_STATE_OPEN_ITEM->light.value == INDIGO_ALERT_STATE) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_DOME_START_CLOSE_ITEM->sw.value = false;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_DOME_STATE_OPEN_ITEM->light.value == INDIGO_IDLE_STATE ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void slew_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	abort_imager_process(device, "slew");
	abort_guider_process(device, "slew");
	reset_star_selection(device, "slew");
	bool control_dome = AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value && INDIGO_FILTER_DOME_SELECTED;
	if (control_dome) {
		if (AGENT_DOME_FEATURES_CAN_OPEN_ITEM->sw.value && AGENT_DOME_STATE_OPEN_ITEM->light.value != INDIGO_OK_STATE) {
			indigo_send_message(device, ALERT_PROPERTY, "Shutter is closed");
		}
	}
	bool control_rotator = AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value && INDIGO_FILTER_ROTATOR_SELECTED;
	mount_dome_control(device, control_dome, control_rotator, MOUNT_DOME_CONTROL_SLEW);
	if (AGENT_MOUNT_ENABLE_HA_LIMIT_FEATURE_ITEM->sw.value) {
		indigo_send_message(device, IDLE_PROPERTY, "HA limit is active");
	}
	if (AGENT_MOUNT_ENABLE_TIME_LIMIT_FEATURE_ITEM->sw.value) {
		indigo_send_message(device, IDLE_PROPERTY, "Time limit is active");
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void sync_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	bool control_rotator = AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value && INDIGO_FILTER_ROTATOR_SELECTED;
	mount_dome_control(device, false, control_rotator, MOUNT_DOME_CONTROL_SYNC);
	if (AGENT_START_PROCESS_PROPERTY->state == INDIGO_OK_STATE) {
		indigo_send_message(device, IDLE_PROPERTY, "Synced");
	} else {
		indigo_send_message(device, ALERT_PROPERTY, "Sync failed");
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void park_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	bool control_dome = AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value && INDIGO_FILTER_DOME_SELECTED;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_PARKED_ITEM_NAME, true);
	if (control_dome) {
		AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_PARK_PROPERTY_NAME, DOME_PARK_PARKED_ITEM_NAME, true);
	}
	for (int i = 0; i < 180000; i++) {
		bool mount_done = AGENT_MOUNT_STATE_PARK_ITEM->light.value == INDIGO_OK_STATE || AGENT_MOUNT_STATE_PARK_ITEM->light.value == INDIGO_ALERT_STATE;
		bool dome_done = !control_dome || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_OK_STATE || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_ALERT_STATE;
		if (mount_done && dome_done) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_MOUNT_START_PARK_ITEM->sw.value = false;
	bool dome_ok = !control_dome || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_OK_STATE;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		set_slaving_lights(device, control_dome, false, INDIGO_IDLE_STATE, INDIGO_IDLE_STATE);
	} else {
		bool mount_ok = AGENT_MOUNT_STATE_PARK_ITEM->light.value == INDIGO_OK_STATE;
		AGENT_START_PROCESS_PROPERTY->state = (mount_ok && dome_ok) ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		set_slaving_lights(device, control_dome, false, dome_ok ? INDIGO_IDLE_STATE : INDIGO_ALERT_STATE, INDIGO_IDLE_STATE);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void unpark_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	bool control_dome = AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value && INDIGO_FILTER_DOME_SELECTED;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_UNPARKED_ITEM_NAME, true);
	if (control_dome) {
		AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_PARK_PROPERTY_NAME, DOME_PARK_UNPARKED_ITEM_NAME, true);
	}
	for (int i = 0; i < 180000; i++) {
		bool mount_done = AGENT_MOUNT_STATE_PARK_ITEM->light.value == INDIGO_IDLE_STATE || AGENT_MOUNT_STATE_PARK_ITEM->light.value == INDIGO_ALERT_STATE;
		bool dome_done = !control_dome || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_IDLE_STATE || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_ALERT_STATE;
		if (mount_done && dome_done) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_MOUNT_START_UNPARK_ITEM->sw.value = false;
	bool dome_ok = !control_dome || AGENT_DOME_STATE_PARK_ITEM->light.value == INDIGO_IDLE_STATE;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		set_slaving_lights(device, control_dome, false, INDIGO_IDLE_STATE, INDIGO_IDLE_STATE);
	} else {
		bool mount_ok = AGENT_MOUNT_STATE_PARK_ITEM->light.value == INDIGO_IDLE_STATE;
		AGENT_START_PROCESS_PROPERTY->state = (mount_ok && dome_ok) ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		set_slaving_lights(device, control_dome, false, dome_ok ? INDIGO_IDLE_STATE : INDIGO_ALERT_STATE, INDIGO_IDLE_STATE);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void tracking_on_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_TRACKING_PROPERTY_NAME, MOUNT_TRACKING_ON_ITEM_NAME, true);
	for (int i = 0; i < 180000; i++) {
		if (AGENT_MOUNT_STATE_TRACKING_ITEM->light.value == INDIGO_OK_STATE || AGENT_MOUNT_STATE_TRACKING_ITEM->light.value == INDIGO_ALERT_STATE) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_MOUNT_START_TRACKING_ON_ITEM->sw.value = false;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_MOUNT_STATE_TRACKING_ITEM->light.value == INDIGO_OK_STATE ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void tracking_off_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_TRACKING_PROPERTY_NAME, MOUNT_TRACKING_OFF_ITEM_NAME, true);
	for (int i = 0; i < 180000; i++) {
		if (AGENT_MOUNT_STATE_TRACKING_ITEM->light.value == INDIGO_IDLE_STATE || AGENT_MOUNT_STATE_TRACKING_ITEM->light.value == INDIGO_ALERT_STATE) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_MOUNT_START_TRACKING_OFF_ITEM->sw.value = false;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_MOUNT_STATE_TRACKING_ITEM->light.value == INDIGO_IDLE_STATE ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void home_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_HOME_PROPERTY_NAME, MOUNT_HOME_ITEM_NAME, true);
	for (int i = 0; i < 180000; i++) {
		if (AGENT_MOUNT_STATE_HOME_ITEM->light.value == INDIGO_OK_STATE || AGENT_MOUNT_STATE_HOME_ITEM->light.value == INDIGO_ALERT_STATE) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		indigo_usleep(1000);
	}
	AGENT_MOUNT_START_HOME_ITEM->sw.value = false;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_MOUNT_STATE_HOME_ITEM->light.value == INDIGO_OK_STATE ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

// length of the separator after the declination degrees: '*' (Meade documentation), 0xDF (degree sign of the Meade handset
// character set), UTF-8 degree sign, ':' and '?' (sent by clients that fail to encode the degree sign), 0 if there is none
static int lx200_degree_separator(const char *text) {
	unsigned char c = (unsigned char)*text;
	if (c == '*' || c == 0xDF || c == ':' || c == '?') {
		return 1;
	}
	if (c == 0xC2 && (unsigned char)text[1] == 0xB0) {
		return 2;
	}
	return 0;
}

static bool lx200_parse_coordinates(const char *text, bool declination, double *value) {
	bool negative = false;
	if (declination) {
		if (*text != '+' && *text != '-') {
			return false;
		}
		negative = *text++ == '-';
	}
	if (strspn(text, "0123456789") != 2) {
		return false;
	}
	int separator = declination ? lx200_degree_separator(text + 2) : (text[2] == ':' ? 1 : 0);
	if (separator == 0 || strspn(text + 2 + separator, "0123456789") != 2) {
		return false;
	}
	int major = (text[0] - '0') * 10 + text[1] - '0';
	int minutes = (text[2 + separator] - '0') * 10 + text[3 + separator] - '0';
	if (major > (declination ? 90 : 23) || minutes >= 60) {
		return false;
	}
	text += 4 + separator;
	bool seconds = *text == ':';
	double component = minutes;
	if (seconds) {
		text++;
		if (strspn(text, "0123456789") != 2) {
			return false;
		}
		component = (text[0] - '0') * 10 + text[1] - '0';
		text += 2;
	}
	// Meade short RA uses decimal minutes; retain fractional-second precision too.
	if (*text == '.' && (!declination || seconds)) {
		text++;
		if (*text < '0' || *text > '9') {
			return false;
		}
		double scale = 0.1;
		while (*text >= '0' && *text <= '9') {
			component += (*text++ - '0') * scale;
			scale *= 0.1;
		}
	}
	if (*text || component >= 60) {
		return false;
	}
	double coordinate = major + (seconds ? minutes / 60.0 + component / 3600.0 : component / 60.0);
	if ((declination && major == 90 && (minutes != 0 || component != 0)) || (!declination && coordinate >= 24)) {
		return false;
	}
	*value = negative ? -coordinate : coordinate;
	return true;
}

static void lx200_server_worker_thread(indigo_uni_worker_data *data) {
	indigo_rename_thread("LX200 worker");
	indigo_device *device = data->data;
	char buffer_in[129] = { 0 };
	char buffer_out[129] = { 0 };
	long result = 1;
	indigo_uni_set_socket_read_timeout(data->handle, INDIGO_DELAY(5));
	INDIGO_DRIVER_TRACE(MOUNT_AGENT_NAME, "%d: CONNECTED", data->handle->index);
	while (true) {
		*buffer_in = 0;
		*buffer_out = 0;
		result = indigo_uni_read_available(data->handle, buffer_in, 1);
		if (result <= 0) {
			break;
		}
		if (*buffer_in == 6) {
			indigo_uni_write(data->handle, "P", 1);
		} else if (*buffer_in == '#') {
			continue;
		} else if (*buffer_in == ':') {
			int i = 0;
			bool command_complete = false;
			while (i < sizeof(buffer_in)) {
				result = indigo_uni_read_available(data->handle, buffer_in + i, 1);
				if (result <= 0) {
					break;
				}
				if (buffer_in[i] == '#') {
					buffer_in[i] = 0;
					command_complete = true;
					break;
				}
				i++;
			}
			if (!command_complete) {
				break;
			}
			if (strcmp(buffer_in, "GVP") == 0) {
				strcpy(buffer_out, "indigo#");
			} else if (strcmp(buffer_in, "GR") == 0) {
				double ra = DEVICE_PRIVATE_DATA->mount_ra;
				double dec = DEVICE_PRIVATE_DATA->mount_dec;
				indigo_j2k_to_eq(AGENT_LX200_CONFIGURATION_EPOCH_ITEM->number.value, &ra, &dec);
				indigo_dtos_r(ra, "%02d:%02d:%02d#", buffer_out, sizeof(buffer_out));
			} else if (strcmp(buffer_in, "GD") == 0) {
				double ra = DEVICE_PRIVATE_DATA->mount_ra;
				double dec = DEVICE_PRIVATE_DATA->mount_dec;
				indigo_j2k_to_eq(AGENT_LX200_CONFIGURATION_EPOCH_ITEM->number.value, &ra, &dec);
				indigo_dtos_r(dec, "%+03d*%02d'%02d#", buffer_out, sizeof(buffer_out));
			} else if (strncmp(buffer_in, "Sr", 2) == 0) {
				strcpy(buffer_out, lx200_parse_coordinates(buffer_in + 2, false, &DEVICE_PRIVATE_DATA->mount_requested_ra) ? "1" : "0");
			} else if (strncmp(buffer_in, "Sd", 2) == 0) {
				strcpy(buffer_out, lx200_parse_coordinates(buffer_in + 2, true, &DEVICE_PRIVATE_DATA->mount_requested_dec) ? "1" : "0");
			} else if (strncmp(buffer_in, "MS", 2) == 0) {
				double ra = DEVICE_PRIVATE_DATA->mount_requested_ra;
				double dec = DEVICE_PRIVATE_DATA->mount_requested_dec;
				indigo_eq_to_j2k(AGENT_LX200_CONFIGURATION_EPOCH_ITEM->number.value, &ra, &dec);
				AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.target = AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.value = ra;
				AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.target = AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.value = dec;
				indigo_update_property(device, AGENT_MOUNT_TARGET_COORDINATES_PROPERTY, NULL);
				if (INDIGO_FILTER_MOUNT_SELECTED && AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state != INDIGO_BUSY_STATE) {
					AGENT_MOUNT_START_SLEW_ITEM->sw.value = true;
					AGENT_START_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
					indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
					indigo_execute_handler(device, slew_process);
				}
				strcpy(buffer_out, "0");
			} else if (strncmp(buffer_in, "CM", 2) == 0) {
				double ra = DEVICE_PRIVATE_DATA->mount_requested_ra;
				double dec = DEVICE_PRIVATE_DATA->mount_requested_dec;
				indigo_eq_to_j2k(AGENT_LX200_CONFIGURATION_EPOCH_ITEM->number.value, &ra, &dec);
				AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.target = AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.value = ra;
				AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.target = AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.value = dec;
				indigo_update_property(device, AGENT_MOUNT_TARGET_COORDINATES_PROPERTY, NULL);
				if (INDIGO_FILTER_MOUNT_SELECTED && AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state != INDIGO_BUSY_STATE) {
					AGENT_MOUNT_START_SYNC_ITEM->sw.value = true;
					AGENT_START_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
					indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
					indigo_execute_handler(device, sync_process);
				}
				strcpy(buffer_out, "OK#");
			} else if (strcmp(buffer_in, "RG") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_GUIDE_ITEM_NAME, true);
			} else if (strcmp(buffer_in, "RC") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_CENTERING_ITEM_NAME, true);
			} else if (strcmp(buffer_in, "RM") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_FIND_ITEM_NAME, true);
			} else if (strcmp(buffer_in, "RS") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_MAX_ITEM_NAME, true);
			} else if (strcmp(buffer_in, "Sw1") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_GUIDE_ITEM_NAME, true);
				strcpy(buffer_out, "1");
			} else if (strcmp(buffer_in, "Sw2") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_CENTERING_ITEM_NAME, true);
				strcpy(buffer_out, "1");
			} else if (strcmp(buffer_in, "Sw3") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_FIND_ITEM_NAME, true);
				strcpy(buffer_out, "1");
			} else if (strcmp(buffer_in, "Sw4") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_MAX_ITEM_NAME, true);
				strcpy(buffer_out, "1");
			} else if (strcmp(buffer_in, "Mn") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_UNPARKED_ITEM_NAME, true);
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_MOTION_DEC_PROPERTY_NAME, MOUNT_MOTION_NORTH_ITEM_NAME, true);
			} else if (strcmp(buffer_in, "Qn") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_MOTION_DEC_PROPERTY_NAME, MOUNT_MOTION_NORTH_ITEM_NAME, false);
			} else if (strcmp(buffer_in, "Ms") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_UNPARKED_ITEM_NAME, true);
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_MOTION_DEC_PROPERTY_NAME, MOUNT_MOTION_SOUTH_ITEM_NAME, true);
			} else if (strcmp(buffer_in, "Qs") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_MOTION_DEC_PROPERTY_NAME, MOUNT_MOTION_SOUTH_ITEM_NAME, false);
			} else if (strcmp(buffer_in, "Mw") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_UNPARKED_ITEM_NAME, true);
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_MOTION_RA_PROPERTY_NAME, MOUNT_MOTION_WEST_ITEM_NAME, true);
			} else if (strcmp(buffer_in, "Qw") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_MOTION_RA_PROPERTY_NAME, MOUNT_MOTION_WEST_ITEM_NAME, false);
			} else if (strcmp(buffer_in, "Me") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_UNPARKED_ITEM_NAME, true);
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_MOTION_RA_PROPERTY_NAME, MOUNT_MOTION_EAST_ITEM_NAME, true);
			} else if (strcmp(buffer_in, "Qe") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_MOTION_RA_PROPERTY_NAME, MOUNT_MOTION_EAST_ITEM_NAME, false);
			} else if (strcmp(buffer_in, "Q") == 0) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_ABORT_MOTION_PROPERTY_NAME, MOUNT_ABORT_MOTION_ITEM_NAME, true);
			} else if (strncmp(buffer_in, "SC", 2) == 0) {
				// http://www.dv-fansler.com/FTP%20Files/Astronomy/LX200%20Hand%20Controller%20Communications.pdf
				strcpy(buffer_out, "1Updating        planetary data. #                                #");
			} else if (strncmp(buffer_in, "S", 1) == 0) {
				strcpy(buffer_out, "1");
			}
			if (*buffer_out) {
				indigo_uni_write(data->handle, buffer_out, (long)strlen(buffer_out));
				INDIGO_DRIVER_DEBUG(MOUNT_AGENT_NAME, "%d: '%s' -> '%s'", data->handle->index, buffer_in, buffer_out);
			} else {
				INDIGO_DRIVER_DEBUG(MOUNT_AGENT_NAME, "%d: '%s' -> ", data->handle->index, buffer_in);
			}
		}
	}
	INDIGO_DRIVER_TRACE(MOUNT_AGENT_NAME, "%d: DISCONNECTED", data->handle->index);
	indigo_uni_close(&data->handle);
	free(data);
}

typedef struct {
	indigo_device *device;
	int port;
	bool started;
} lx200_server_context;

static void lx200_server_started(int result, void *data) {
	lx200_server_context *context = data;
	indigo_device *device = context->device;
	context->started = true;
	AGENT_LX200_SERVER_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_LX200_SERVER_PROPERTY, "Server started on %d", context->port);
}

static void start_lx200_server(indigo_device *device) {
	indigo_rename_thread("LX200 listener");
	lx200_server_context context = { device, (int)AGENT_LX200_CONFIGURATION_PORT_ITEM->number.value, false };
	indigo_uni_open_tcp_server_socket_with_callback(&context.port, &DEVICE_PRIVATE_DATA->server_handle, lx200_server_worker_thread, device, lx200_server_started, &context, INDIGO_LOG_DEBUG);
	AGENT_LX200_SERVER_PROPERTY->state = context.started ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	indigo_set_switch(AGENT_LX200_SERVER_PROPERTY, AGENT_LX200_SERVER_STOPPED_ITEM, true);
	indigo_update_property(device, AGENT_LX200_SERVER_PROPERTY, context.started ? "Server finished" : "Failed to start server on %d", context.port);
}

static void stop_lx200_server(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->server_handle != NULL) {
		AGENT_LX200_SERVER_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_LX200_SERVER_PROPERTY, NULL);
		indigo_uni_close(&DEVICE_PRIVATE_DATA->server_handle);
	} else {
		indigo_set_switch(AGENT_LX200_SERVER_PROPERTY, AGENT_LX200_SERVER_STOPPED_ITEM, true);
		AGENT_LX200_SERVER_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_LX200_SERVER_PROPERTY, NULL);
	}
}

static void abort_imager_process(indigo_device *device, char *reason) {
	if (!AGENT_ABORT_IMAGER_ITEM->sw.value) {
		return;
	}
	indigo_send_message(device, ALERT_PROPERTY, "Aborting Imager agent process due to %s", reason);
	char *related_agent_name = indigo_filter_first_related_agent(device, "Imager Agent");
	if (related_agent_name) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
	}
}

static void abort_guider_process(indigo_device *device, char *reason) {
	if (!AGENT_ABORT_GUIDER_ITEM->sw.value) {
		return;
	}
	indigo_send_message(device, ALERT_PROPERTY, "Aborting Guider agent process due to %s", reason);
	char *related_agent_name = indigo_filter_first_related_agent(device, "Guider Agent");
	if (related_agent_name) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
	}
}

static void reset_star_selection(indigo_device *device, char *reason) {
	// indigo_send_message(device, ALERT_PROPERTY, "Clearing star selection due to %s", reason);
	char *related_agent_name = indigo_filter_first_related_agent(device, "Imager Agent");
	if (related_agent_name) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_IMAGER_CLEAR_SELECTION_ITEM_NAME, true);
	}
	related_agent_name = indigo_filter_first_related_agent(device, "Guider Agent");
	if (related_agent_name) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_GUIDER_CLEAR_SELECTION_ITEM_NAME, true);
	}
}

static void factory_reset(indigo_device *device) {
	indigo_reset_property(device, AGENT_SITE_DATA_SOURCE_PROPERTY);
	indigo_reset_property(device, AGENT_SET_HOST_TIME_PROPERTY);
	indigo_reset_property(device, AGENT_PROCESS_FEATURES_PROPERTY);
	indigo_reset_property(device, AGENT_LIMITS_PROPERTY);
	if (DEVICE_PRIVATE_DATA->server_handle == NULL) {
		indigo_reset_property(device, AGENT_LX200_CONFIGURATION_PROPERTY);
	}
	save_config(device);
}

static void handle_mount_change(indigo_device *device) {
	char sexagesimal[128];
	if (!DEVICE_PRIVATE_DATA->equatorial_coordinates_defined) {
		return;
	}
	time_t utc = time(NULL);
	double ra = DEVICE_PRIVATE_DATA->mount_ra;
	double dec = DEVICE_PRIVATE_DATA->mount_dec;
	double longitude = AGENT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value;
	double latitude = AGENT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value;
	double elevation = AGENT_GEOGRAPHIC_COORDINATES_ELEVATION_ITEM->number.value;
	double lst = indigo_lst(&utc, longitude);
	double current_radec[] = { ra, dec, DEVICE_PRIVATE_DATA->mount_side_of_pier };
	// update target coordinates
	AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.value = ra;
	AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.value = dec;
	AGENT_MOUNT_TARGET_COORDINATES_PROPERTY->state = DEVICE_PRIVATE_DATA->mount_eq_coordinates_state;
	indigo_update_property(device, AGENT_MOUNT_TARGET_COORDINATES_PROPERTY, NULL);
	// update display coordinates
	indigo_j2k_to_jnow(&ra, &dec);
	AGENT_MOUNT_DISPLAY_COORDINATES_RA_JNOW_ITEM->number.value = ra;
	AGENT_MOUNT_DISPLAY_COORDINATES_DEC_JNOW_ITEM->number.value = dec;
	indigo_radec_to_altaz(ra, dec, &utc, latitude, longitude, elevation, &AGENT_MOUNT_DISPLAY_COORDINATES_ALT_ITEM->number.value, &AGENT_MOUNT_DISPLAY_COORDINATES_AZ_ITEM->number.value);
	AGENT_MOUNT_DISPLAY_COORDINATES_HA_ITEM->number.value = fmod((lst - ra + 24), 24);
	indigo_raise_set(UT2JD(utc), latitude, longitude, ra, dec, &AGENT_MOUNT_DISPLAY_COORDINATES_RISE_ITEM->number.value, &AGENT_MOUNT_DISPLAY_COORDINATES_TRANSIT_ITEM->number.value, &AGENT_MOUNT_DISPLAY_COORDINATES_SET_ITEM->number.value);
	AGENT_MOUNT_DISPLAY_COORDINATES_AIRMASS_ITEM->number.value = indigo_airmass(AGENT_MOUNT_DISPLAY_COORDINATES_ALT_ITEM->number.value);

	AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->state = DEVICE_PRIVATE_DATA->mount_eq_coordinates_state;
	/* Do not show negative time past transit if the mount is flipped.
	   However if we are close to transit the time becomes positive again
	   and we need to re-enable showing negative time to indicate that the mount needs to flip.
	*/
	double time_to_transit = indigo_time_to_transit(ra, lst, true);
	if (time_to_transit > 0) {
		DEVICE_PRIVATE_DATA->show_negative_time_past_transit = true;
	}
	if (DEVICE_PRIVATE_DATA->mount_eq_coordinates_state == INDIGO_BUSY_STATE && time_to_transit <= 0) {
		DEVICE_PRIVATE_DATA->show_negative_time_past_transit = false;
		AGENT_MOUNT_DISPLAY_COORDINATES_FLIP_REQUIRED_ITEM->number.value = 0.0;
	} else {
		AGENT_MOUNT_DISPLAY_COORDINATES_TIME_TO_TRANSIT_ITEM->number.value = indigo_time_to_transit(ra, lst, DEVICE_PRIVATE_DATA->show_negative_time_past_transit);
		AGENT_MOUNT_DISPLAY_COORDINATES_FLIP_REQUIRED_ITEM->number.value = (AGENT_MOUNT_DISPLAY_COORDINATES_TIME_TO_TRANSIT_ITEM->number.value <= 0 ? 1.0 : 0.0);
	}
	AGENT_MOUNT_DISPLAY_COORDINATES_DEROTATION_RATE_ITEM->number.value = indigo_derotation_rate(AGENT_MOUNT_DISPLAY_COORDINATES_ALT_ITEM->number.value, AGENT_MOUNT_DISPLAY_COORDINATES_AZ_ITEM->number.value, latitude);
	AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM->number.value = indigo_parallactic_angle(AGENT_MOUNT_DISPLAY_COORDINATES_HA_ITEM->number.value * 15, dec, latitude);
	if (!DEVICE_PRIVATE_DATA->mount_tracking && AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->state == INDIGO_OK_STATE) {
		AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->state = INDIGO_IDLE_STATE;
	} else {
		AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->state = DEVICE_PRIVATE_DATA->mount_eq_coordinates_state;
	}
	indigo_update_property(device, AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY, NULL);
	// check limits
	double ha = fmod(lst - ra + 24, 24);
	time_t timer;
	time(&timer);
	struct tm *info = localtime(&timer);
	double now = info->tm_hour + info->tm_min / 60.0 + info->tm_sec / 3600.0;
	AGENT_HA_TRACKING_LIMIT_ITEM->number.value = ha;
	AGENT_LOCAL_TIME_LIMIT_ITEM->number.value = now;
	indigo_update_property(device, AGENT_LIMITS_PROPERTY, NULL);
	if (INDIGO_FILTER_MOUNT_SELECTED && DEVICE_PRIVATE_DATA->mount_unparked) {
		bool park = false;
		if (AGENT_MOUNT_ENABLE_HA_LIMIT_FEATURE_ITEM->sw.value) {
			double target = AGENT_HA_TRACKING_LIMIT_ITEM->number.target;
			if (fabs(ha - target) < 12) {
				// Both are on same side of meridian.
				// Larger value is ahead of the smaller one.
				park = ha > target;
			} else {
				// One is east of meridian, one is west.
				// Smaller value is ahead of the larger one.
				park = ha < target;
			}
			if (park) {
				indigo_send_message(device, ALERT_PROPERTY, "Hour angle tracking limit reached");
			}
		}
		if (AGENT_MOUNT_ENABLE_TIME_LIMIT_FEATURE_ITEM->sw.value) {
			double target = AGENT_LOCAL_TIME_LIMIT_ITEM->number.target;
			if (now < 12 && target < 12 && now > target) {
				park = true;
			}
			if (now > 12 && target > 12 && now > target) {
				park = true;
			}
			if (park) {
				indigo_send_message(device, ALERT_PROPERTY, "Time limit reached");
			}
		}
		if (park) {
			abort_imager_process(device, "hitting limits");
			abort_guider_process(device, "hitting limits");
			indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_PARK_PROPERTY_NAME, MOUNT_PARK_PARKED_ITEM_NAME, true);
		}
	}
	if (!FILTER_DEVICE_CONTEXT->running_process) {
	// slave dome
		if (AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value && INDIGO_FILTER_DOME_SELECTED && INDIGO_FILTER_MOUNT_SELECTED && DEVICE_PRIVATE_DATA->dome_unparked && DEVICE_PRIVATE_DATA->mount_unparked && DEVICE_PRIVATE_DATA->mount_tracking) {
			if (DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state == INDIGO_ALERT_STATE) {
				AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = INDIGO_ALERT_STATE;
			} else {
				if (DEVICE_PRIVATE_DATA->dome_horizontal_coordinates_state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state != INDIGO_BUSY_STATE) {
					double az;
					if (fix_dome_azimuth(device, ra, dec, DEVICE_PRIVATE_DATA->mount_side_of_pier, &az)) {
						indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_HORIZONTAL_COORDINATES_PROPERTY_NAME, DOME_HORIZONTAL_COORDINATES_AZ_ITEM_NAME, az);
					}
				}
				AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = INDIGO_OK_STATE;
			}
		} else {
			AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = INDIGO_IDLE_STATE;
		}
		indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
		// derotate field
		if (AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value && INDIGO_FILTER_ROTATOR_SELECTED && INDIGO_FILTER_MOUNT_SELECTED && DEVICE_PRIVATE_DATA->mount_unparked && DEVICE_PRIVATE_DATA->mount_tracking) {
			if (DEVICE_PRIVATE_DATA->rotator_position_state == INDIGO_ALERT_STATE) {
				AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM->light.value = INDIGO_ALERT_STATE;
			} else if (DEVICE_PRIVATE_DATA->rotator_position_state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state != INDIGO_BUSY_STATE) {
				double target_rotator_position = AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM->number.value + DEVICE_PRIVATE_DATA->initial_frame_rotation;
				if (target_rotator_position < 0) {
					target_rotator_position += 360;
				} else if (target_rotator_position >= 360) {
					target_rotator_position -= 360;
				}
				double rotation_diff = fabs(indigo_angle_difference(DEVICE_PRIVATE_DATA->rotator_position, target_rotator_position));
				if (rotation_diff >= 0.005) {
					indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, ROTATOR_ON_POSITION_SET_PROPERTY_NAME, ROTATOR_ON_POSITION_SET_GOTO_ITEM_NAME, true);
					indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, ROTATOR_POSITION_PROPERTY_NAME, ROTATOR_POSITION_ITEM_NAME, target_rotator_position);
				}
				AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM->light.value = INDIGO_OK_STATE;
			}
		} else {
			AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM->light.value = INDIGO_IDLE_STATE;
		}
	}
	indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
	// set eq coordinates and airmass to FITS headers of related imager agent
	char *related_agent_name = indigo_filter_first_related_agent(device, "Imager Agent");
	if (related_agent_name) {
		if (AGENT_MOUNT_DISPLAY_COORDINATES_AIRMASS_ITEM->number.value >= 1.0) {
			indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "AIRMASS", "%20.6f / air mass at DATE-OBS", AGENT_MOUNT_DISPLAY_COORDINATES_AIRMASS_ITEM->number.value);
		} else {
			indigo_remove_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "AIRMASS");
		}
		indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "OBJCTRA", "'%s'", indigo_dtos_r(DEVICE_PRIVATE_DATA->mount_ra, "%d %02d %02d", sexagesimal, sizeof(sexagesimal)));
		indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "OBJCTDEC", "'%s'", indigo_dtos_r(DEVICE_PRIVATE_DATA->mount_dec, "%d %02d %02d", sexagesimal, sizeof(sexagesimal)));
	}
	// set eq coordinates to related guider agent
	related_agent_name = indigo_filter_first_related_agent(device, "Guider Agent");
	if (related_agent_name) {
		static const char *names[] = { AGENT_GUIDER_MOUNT_COORDINATES_RA_ITEM_NAME, AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM_NAME, AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM_NAME };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY_NAME, 3, names, current_radec);
		indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "OBJCTRA", "'%s'", indigo_dtos_r(DEVICE_PRIVATE_DATA->mount_ra, "%d %02d %02d", sexagesimal, sizeof(sexagesimal)));
		indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "OBJCTDEC", "'%s'", indigo_dtos_r(DEVICE_PRIVATE_DATA->mount_dec, "%d %02d %02d", sexagesimal, sizeof(sexagesimal)));
		indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "PIERSIDE", "%d", (int)(DEVICE_PRIVATE_DATA->mount_side_of_pier == 1 ? 1 : 0));
	}
}

static void handle_site_change(indigo_device *device) {
	char sexagesimal[128];
	static const char *names[] = { GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME };
	double latitude = 0, longitude = 0, elevation = 0;
	bool write_mount = false, write_dome = false;
	// select coordinates source
	if (INDIGO_FILTER_MOUNT_SELECTED && AGENT_SITE_DATA_SOURCE_MOUNT_ITEM->sw.value) {
		latitude = DEVICE_PRIVATE_DATA->mount_latitude;
		longitude = DEVICE_PRIVATE_DATA->mount_longitude;
		elevation = DEVICE_PRIVATE_DATA->mount_elevation;
		write_dome = true;
	} else if (INDIGO_FILTER_DOME_SELECTED && AGENT_SITE_DATA_SOURCE_DOME_ITEM->sw.value) {
		latitude = DEVICE_PRIVATE_DATA->dome_latitude;
		longitude = DEVICE_PRIVATE_DATA->dome_longitude;
		elevation = DEVICE_PRIVATE_DATA->dome_elevation;
		write_mount = true;
	} else if (INDIGO_FILTER_GPS_SELECTED && AGENT_SITE_DATA_SOURCE_GPS_ITEM->sw.value) {
		latitude = DEVICE_PRIVATE_DATA->gps_latitude;
		longitude = DEVICE_PRIVATE_DATA->gps_longitude;
		elevation = DEVICE_PRIVATE_DATA->gps_elevation;
		write_mount = write_dome = true;
	} else {
		latitude = AGENT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.target;
		longitude = AGENT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.target;
		elevation = AGENT_GEOGRAPHIC_COORDINATES_ELEVATION_ITEM->number.target;
		write_mount = write_dome = true;
	}
	// A site of 0° N, 0° E is an unset site, writing it would overwrite a valid site of the mount or the dome.
	if (latitude == 0 && longitude == 0) {
		if (((write_mount && INDIGO_FILTER_MOUNT_SELECTED) || (write_dome && INDIGO_FILTER_DOME_SELECTED)) && !DEVICE_PRIVATE_DATA->site_unset_warned) {
			DEVICE_PRIVATE_DATA->site_unset_warned = true;
			indigo_send_message(device, ALERT_PROPERTY, "The site is 0° N, 0° E, most likely not set; it is not written to the mount or the dome");
		}
	} else {
		DEVICE_PRIVATE_DATA->site_unset_warned = false;
		double values[] = { latitude, longitude, elevation };
		if (write_mount) {
			indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, "MOUNT_" GEOGRAPHIC_COORDINATES_PROPERTY_NAME, 3, names, values);
		}
		if (write_dome) {
			indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, "DOME_" GEOGRAPHIC_COORDINATES_PROPERTY_NAME, 3, names, values);
		}
	}
	// set host time if needed
	if (AGENT_SET_HOST_TIME_MOUNT_ITEM->sw.value) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SET_HOST_TIME_PROPERTY_NAME, MOUNT_SET_HOST_TIME_ITEM_NAME, true);
	}
	if (AGENT_SET_HOST_TIME_DOME_ITEM->sw.value) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_SET_HOST_TIME_PROPERTY_NAME, DOME_SET_HOST_TIME_ITEM_NAME, true);
	}
	AGENT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value = latitude;
	AGENT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value = longitude;
	AGENT_GEOGRAPHIC_COORDINATES_ELEVATION_ITEM->number.value = elevation;
	AGENT_GEOGRAPHIC_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_GEOGRAPHIC_COORDINATES_PROPERTY, NULL);
	// set site coordinates to FITS headers of related imager agent
	char *related_agent_name = indigo_filter_first_related_agent(device, "Imager Agent");
	if (related_agent_name) {
		indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "SITELAT", "'%s'", indigo_dtos_r(AGENT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value, "%d %02d %02d", sexagesimal, sizeof(sexagesimal)));
		indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, related_agent_name, "SITELONG", "'%s'", indigo_dtos_r(AGENT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value, "%d %02d %02d", sexagesimal, sizeof(sexagesimal)));
	}
	// update display coordinates
	handle_mount_change(device);
}

static void snoop_changes(indigo_client *client, indigo_device *device, indigo_property *property) {
	if (!strcmp(property->name, FILTER_MOUNT_LIST_PROPERTY_NAME)) { // Snoop mount
		if (INDIGO_FILTER_MOUNT_SELECTED) {
			for (int i = 1; i < property->count; i++) {
				if (property->items[i].sw.value) {
					if (CLIENT_PRIVATE_DATA->selected_mount_index != i) {
						if (INDIGO_FILTER_DOME_SELECTED && AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value) {
							indigo_send_message(device, IDLE_PROPERTY, "Dome slaving is active");
						}
						if (INDIGO_FILTER_ROTATOR_SELECTED && AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value) {
							DEVICE_PRIVATE_DATA->initial_frame_rotation = DEVICE_PRIVATE_DATA->rotator_position - AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM->number.value;
							indigo_send_message(device, IDLE_PROPERTY, "Field derotation is active");
						}
						CLIENT_PRIVATE_DATA->selected_mount_index = i;
						indigo_update_property(device, AGENT_MOUNT_FEATURES_PROPERTY, NULL);
						handle_site_change(device);
					}
					break;
				}
			}
		} else if (CLIENT_PRIVATE_DATA->selected_mount_index != 0) { // Mount deselected
			CLIENT_PRIVATE_DATA->selected_mount_index = 0;
			CLIENT_PRIVATE_DATA->mount_eq_coordinates_state = INDIGO_IDLE_STATE;
			if (INDIGO_FILTER_DOME_SELECTED && AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value) {
				indigo_send_message(device, IDLE_PROPERTY, "Dome slaving is inactive");
			}
			if (INDIGO_FILTER_ROTATOR_SELECTED && AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value) {
				indigo_send_message(device, IDLE_PROPERTY, "Field derotation is inactive");
			}
			CLIENT_PRIVATE_DATA->mount_side_of_pier = 0;
			CLIENT_PRIVATE_DATA->equatorial_coordinates_defined = false;
			CLIENT_PRIVATE_DATA->show_negative_time_past_transit = false;
			CLIENT_PRIVATE_DATA->mount_parking = CLIENT_PRIVATE_DATA->mount_parked = CLIENT_PRIVATE_DATA->mount_unparked = CLIENT_PRIVATE_DATA->mount_tracking = CLIENT_PRIVATE_DATA->mount_stopped = false;
			CLIENT_PRIVATE_DATA->mount_park_state = INDIGO_IDLE_STATE;
			CLIENT_PRIVATE_DATA->mount_park_unparked_item = false;
			CLIENT_PRIVATE_DATA->mount_homing = CLIENT_PRIVATE_DATA->mount_homed = false;
			CLIENT_PRIVATE_DATA->mount_state_defined = false;
			CLIENT_PRIVATE_DATA->mount_eq_coordinates_state = INDIGO_IDLE_STATE;
			AGENT_MOUNT_STATE_SLEW_ITEM->light.value = AGENT_MOUNT_STATE_PARK_ITEM->light.value = AGENT_MOUNT_STATE_HOME_ITEM->light.value = AGENT_MOUNT_STATE_TRACKING_ITEM->light.value = AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM->light.value = INDIGO_IDLE_STATE;
			indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
			AGENT_MOUNT_FEATURES_CAN_SLEW_ITEM->sw.value = AGENT_MOUNT_FEATURES_CAN_SYNC_ITEM->sw.value = AGENT_MOUNT_FEATURES_CAN_PARK_ITEM->sw.value = AGENT_MOUNT_FEATURES_CAN_HOME_ITEM->sw.value = AGENT_MOUNT_FEATURES_CAN_TRACK_ITEM->sw.value = false;
			indigo_update_property(device, AGENT_MOUNT_FEATURES_PROPERTY, NULL);
			for (int i = 0; i < AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->count; i++) {
				AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->items[i].number.value = 0.0;
			}
			AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY->state = INDIGO_IDLE_STATE;
			indigo_update_property(device, AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY, NULL);
		}
	} else if (!strcmp(property->name, "MOUNT_" GEOGRAPHIC_COORDINATES_PROPERTY_NAME)) {
		bool changed = false;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME)) {
				changed = changed || fabs(CLIENT_PRIVATE_DATA->mount_latitude - item->number.value) > AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM->number.value;
				if (changed) {
					CLIENT_PRIVATE_DATA->mount_latitude = item->number.value;
				}
			} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME)) {
				changed = changed || fabs(CLIENT_PRIVATE_DATA->mount_longitude - item->number.value) > AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM->number.value;
				if (changed) {
					CLIENT_PRIVATE_DATA->mount_longitude = item->number.value;
				}
			} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME)) {
				changed = changed || CLIENT_PRIVATE_DATA->mount_elevation != item->number.value;
				CLIENT_PRIVATE_DATA->mount_elevation = item->number.value;
			}
		}
		if (changed && AGENT_SITE_DATA_SOURCE_MOUNT_ITEM->sw.value) {
			handle_site_change(device);
		}
	} else if (!strcmp(property->name, MOUNT_SIDE_OF_PIER_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (item->sw.value && !strcmp(item->name, MOUNT_SIDE_OF_PIER_EAST_ITEM_NAME) && CLIENT_PRIVATE_DATA->mount_side_of_pier != -1) {
				CLIENT_PRIVATE_DATA->mount_side_of_pier = -1;
				indigo_send_message(device, IDLE_PROPERTY, "Telescope is on east side of pier");
				handle_mount_change(device);
				break;
			} else if (item->sw.value && !strcmp(item->name, MOUNT_SIDE_OF_PIER_WEST_ITEM_NAME) && CLIENT_PRIVATE_DATA->mount_side_of_pier != 1) {
				CLIENT_PRIVATE_DATA->mount_side_of_pier = 1;
				indigo_send_message(device, IDLE_PROPERTY, "Telescope is on west side of pier");
				handle_mount_change(device);
				break;
			}
		}
	} else if (!strcmp(property->name, MOUNT_STATE_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, MOUNT_STATE_SLEW_ITEM_NAME)) {
				if (AGENT_MOUNT_STATE_SLEW_ITEM->light.value != item->light.value || !CLIENT_PRIVATE_DATA->mount_state_defined) {
					AGENT_MOUNT_STATE_SLEW_ITEM->light.value = item->light.value;
					if (item->light.value == INDIGO_IDLE_STATE) {
							indigo_send_message(device, IDLE_PROPERTY, "Mount is not slewing");
					} else if (item->light.value == INDIGO_ALERT_STATE) {
						indigo_send_message(device, ALERT_PROPERTY, "Mount slew failed");
					} else {
						if (!AGENT_MOUNT_START_SLEW_ITEM->sw.value) {
							abort_imager_process(device, "slew");
							abort_guider_process(device, "slew");
							reset_star_selection(device, "slew");
						}
						indigo_send_message(device, IDLE_PROPERTY, "Mount is slewing");
					}
				}
			} else if (!strcmp(item->name, MOUNT_STATE_TRACKING_ITEM_NAME)) {
				if (AGENT_MOUNT_STATE_TRACKING_ITEM->light.value != item->light.value || !CLIENT_PRIVATE_DATA->mount_state_defined) {
					AGENT_MOUNT_STATE_TRACKING_ITEM->light.value = item->light.value;
					CLIENT_PRIVATE_DATA->mount_tracking = (item->light.value == INDIGO_OK_STATE);
					if (item->light.value == INDIGO_IDLE_STATE) {
						indigo_send_message(device, IDLE_PROPERTY, "Mount is not tracking");
					} else if (item->light.value == INDIGO_ALERT_STATE) {
						indigo_send_message(device, ALERT_PROPERTY, "Mount tracking failed");
					} else {
						indigo_send_message(device, IDLE_PROPERTY, "Mount is tracking");
					}
					handle_mount_change(device);
				}
			} else if (!strcmp(item->name, MOUNT_STATE_PARK_ITEM_NAME)) {
				CLIENT_PRIVATE_DATA->mount_parking = (item->light.value == INDIGO_BUSY_STATE);
				CLIENT_PRIVATE_DATA->mount_parked = (item->light.value == INDIGO_OK_STATE);
				// not parked is not unparked yet while MOUNT_PARK is BUSY: some mounts clear AtPark before the unpark is over
				CLIENT_PRIVATE_DATA->mount_unparked = (item->light.value == INDIGO_IDLE_STATE) && CLIENT_PRIVATE_DATA->mount_park_state != INDIGO_BUSY_STATE;
				if (AGENT_MOUNT_STATE_PARK_ITEM->light.value != item->light.value || !CLIENT_PRIVATE_DATA->mount_state_defined) {
					AGENT_MOUNT_STATE_PARK_ITEM->light.value = item->light.value;
					if (item->light.value == INDIGO_IDLE_STATE) {
						indigo_send_message(device, IDLE_PROPERTY, "Mount is unparked");
					} else if (item->light.value == INDIGO_BUSY_STATE) {
						abort_imager_process(device, "parking");
						abort_guider_process(device, "parking");
					} else if (item->light.value == INDIGO_ALERT_STATE) {
						indigo_send_message(device, ALERT_PROPERTY, "Mount failed to park");
					} else {
						indigo_send_message(device, IDLE_PROPERTY, "Mount is parked");
					}
				}
			} else if (!strcmp(item->name, MOUNT_STATE_HOME_ITEM_NAME)) {
				CLIENT_PRIVATE_DATA->mount_homing = (item->light.value == INDIGO_BUSY_STATE);
				CLIENT_PRIVATE_DATA->mount_homed = (item->light.value == INDIGO_OK_STATE);
				if (AGENT_MOUNT_STATE_HOME_ITEM->light.value != item->light.value || !CLIENT_PRIVATE_DATA->mount_state_defined) {
					AGENT_MOUNT_STATE_HOME_ITEM->light.value = item->light.value;
					if (item->light.value == INDIGO_IDLE_STATE) {
						indigo_send_message(device, IDLE_PROPERTY, "Mount not at home position");
					} else if (item->light.value == INDIGO_BUSY_STATE) {
						indigo_send_message(device, IDLE_PROPERTY, "Mount is going to home position...");
						abort_imager_process(device, "homing");
						abort_guider_process(device, "homing");
					} else if (item->light.value == INDIGO_ALERT_STATE) {
						indigo_send_message(device, ALERT_PROPERTY, "Mount failed to go home");
					} else {
						indigo_send_message(device, IDLE_PROPERTY, "Mount is at home position");
					}
				}
			}
		}
		indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
		CLIENT_PRIVATE_DATA->mount_state_defined = true;
	} else if (!strcmp(property->name, MOUNT_TRACKING_PROPERTY_NAME)) {
		if (!CLIENT_PRIVATE_DATA->mount_state_defined) {
			if (property->state == INDIGO_OK_STATE) {
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (item->sw.value && !strcmp(item->name, MOUNT_TRACKING_ON_ITEM_NAME) && !CLIENT_PRIVATE_DATA->mount_tracking) {
						CLIENT_PRIVATE_DATA->mount_tracking = true;
						CLIENT_PRIVATE_DATA->mount_stopped = false;
						AGENT_MOUNT_STATE_TRACKING_ITEM->light.value = INDIGO_OK_STATE;
						indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
						indigo_send_message(device, IDLE_PROPERTY, "Mount is tracking");
						handle_mount_change(device);
						break;
					} else if (item->sw.value && !strcmp(item->name, MOUNT_TRACKING_OFF_ITEM_NAME) && !CLIENT_PRIVATE_DATA->mount_stopped) {
						CLIENT_PRIVATE_DATA->mount_tracking = false;
						CLIENT_PRIVATE_DATA->mount_stopped = true;
						AGENT_MOUNT_STATE_TRACKING_ITEM->light.value = INDIGO_IDLE_STATE;
						indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
						indigo_send_message(device, IDLE_PROPERTY, "Mount is not tracking");
						handle_mount_change(device);
						break;
					}
				}
			} else {
				CLIENT_PRIVATE_DATA->mount_tracking = false;
				CLIENT_PRIVATE_DATA->mount_stopped = false;
				AGENT_MOUNT_STATE_TRACKING_ITEM->light.value = property->state;
				indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
			}
		}
	} else if (!strcmp(property->name, MOUNT_PARK_PROPERTY_NAME)) {
		// MOUNT_PARK itself is tracked for every mount, unpark_before_coordinates() waits for its end
		CLIENT_PRIVATE_DATA->mount_park_state = property->state;
		CLIENT_PRIVATE_DATA->mount_park_updates++;
		for (int i = 0; i < property->count; i++) {
			if (!strcmp(property->items[i].name, MOUNT_PARK_UNPARKED_ITEM_NAME)) {
				CLIENT_PRIVATE_DATA->mount_park_unparked_item = property->items[i].sw.value;
			}
		}
		if (CLIENT_PRIVATE_DATA->mount_state_defined) {
			CLIENT_PRIVATE_DATA->mount_unparked = AGENT_MOUNT_STATE_PARK_ITEM->light.value == INDIGO_IDLE_STATE && property->state != INDIGO_BUSY_STATE;
		} else {
			if (property->state == INDIGO_ALERT_STATE) {
				if (CLIENT_PRIVATE_DATA->mount_parking || CLIENT_PRIVATE_DATA->mount_parked || CLIENT_PRIVATE_DATA->mount_unparked) {
					CLIENT_PRIVATE_DATA->mount_parking = false;
					CLIENT_PRIVATE_DATA->mount_parked = false;
					CLIENT_PRIVATE_DATA->mount_unparked = false;
					AGENT_MOUNT_STATE_PARK_ITEM->light.value = INDIGO_ALERT_STATE;
					indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
					indigo_send_message(device, ALERT_PROPERTY, "Uncertain mount park state");
				}
			} else {
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (!strcmp(item->name, MOUNT_PARK_PARKED_ITEM_NAME)) {
						if (property->state == INDIGO_BUSY_STATE && item->sw.value && !CLIENT_PRIVATE_DATA->mount_parking) {
							CLIENT_PRIVATE_DATA->mount_parking = true;
							CLIENT_PRIVATE_DATA->mount_parked = false;
							CLIENT_PRIVATE_DATA->mount_unparked = false;
							AGENT_MOUNT_STATE_PARK_ITEM->light.value = INDIGO_BUSY_STATE;
							indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
							abort_imager_process(device, "parking");
							abort_guider_process(device, "parking");
							reset_star_selection(device, "parking dome");
						} else if (property->state == INDIGO_OK_STATE) {
							if (item->sw.value && !CLIENT_PRIVATE_DATA->mount_parked) {
								CLIENT_PRIVATE_DATA->mount_parking = false;
								CLIENT_PRIVATE_DATA->mount_parked = true;
								CLIENT_PRIVATE_DATA->mount_unparked = false;
								AGENT_MOUNT_STATE_PARK_ITEM->light.value = INDIGO_OK_STATE;
								indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
								indigo_send_message(device, IDLE_PROPERTY, "Mount is parked");
							} else if (!item->sw.value && !CLIENT_PRIVATE_DATA->mount_unparked) {
								CLIENT_PRIVATE_DATA->mount_parking = false;
								CLIENT_PRIVATE_DATA->mount_parked = false;
								CLIENT_PRIVATE_DATA->mount_unparked = true;
								AGENT_MOUNT_STATE_PARK_ITEM->light.value = INDIGO_IDLE_STATE;
								indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
								indigo_send_message(device, IDLE_PROPERTY, "Mount is unparked");
							}
						}
						break;
					}
				}
			}
		}
	} else if (!strcmp(property->name, MOUNT_HOME_PROPERTY_NAME)) {
		if (!CLIENT_PRIVATE_DATA->mount_state_defined) {
			if (property->state == INDIGO_ALERT_STATE) {
				if (CLIENT_PRIVATE_DATA->mount_homing || CLIENT_PRIVATE_DATA->mount_homed) {
					CLIENT_PRIVATE_DATA->mount_homing = false;
					CLIENT_PRIVATE_DATA->mount_homed = false;
					AGENT_MOUNT_STATE_HOME_ITEM->light.value = INDIGO_ALERT_STATE;
					indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
					indigo_send_message(device, ALERT_PROPERTY, "Uncertain mount home state");
				}
			} else {
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (!strcmp(item->name, MOUNT_HOME_ITEM_NAME)) {
						if (property->state == INDIGO_BUSY_STATE && !CLIENT_PRIVATE_DATA->mount_homing) {
							CLIENT_PRIVATE_DATA->mount_homing = true;
							CLIENT_PRIVATE_DATA->mount_homed = false;
							AGENT_MOUNT_STATE_HOME_ITEM->light.value = INDIGO_BUSY_STATE;
							indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
							indigo_send_message(device, IDLE_PROPERTY, "Mount is going to home position...");
							abort_imager_process(device, "going home");
							abort_guider_process(device, "going home");
						} else if (property->state == INDIGO_OK_STATE) {
							if (item->sw.value && !CLIENT_PRIVATE_DATA->mount_homed) {
								CLIENT_PRIVATE_DATA->mount_homing = false;
								CLIENT_PRIVATE_DATA->mount_homed = true;
								AGENT_MOUNT_STATE_HOME_ITEM->light.value = INDIGO_OK_STATE;
								indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
								indigo_send_message(device, IDLE_PROPERTY, "Mount is at home position");
							} else if (CLIENT_PRIVATE_DATA->mount_homing) {
								CLIENT_PRIVATE_DATA->mount_homing = false;
								CLIENT_PRIVATE_DATA->mount_homed = true;
								AGENT_MOUNT_STATE_HOME_ITEM->light.value = INDIGO_OK_STATE;
								indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
							}
						}
						break;
					}
				}
			}
		}
	} else if (!strcmp(property->name, MOUNT_EQUATORIAL_COORDINATES_PROPERTY_NAME)) {
		CLIENT_PRIVATE_DATA->equatorial_coordinates_defined = true;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, MOUNT_EQUATORIAL_COORDINATES_RA_ITEM_NAME)) {
				CLIENT_PRIVATE_DATA->mount_ra = item->number.value;
				CLIENT_PRIVATE_DATA->mount_target_ra = item->number.target;
			} else if (!strcmp(item->name, MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM_NAME)) {
				CLIENT_PRIVATE_DATA->mount_dec = item->number.value;
				CLIENT_PRIVATE_DATA->mount_target_dec = item->number.target;
			}
		}
		// the mount accepted the request of mount_dome_control(): BUSY with its target (a BUSY of an earlier operation has other targets); a
		// sync is also accepted by an OK with its target, from a driver that publishes its result without BUSY
		if (CLIENT_PRIVATE_DATA->mount_goto_pending && (property->state == INDIGO_BUSY_STATE || (CLIENT_PRIVATE_DATA->mount_goto_sync && property->state == INDIGO_OK_STATE)) && fabs(CLIENT_PRIVATE_DATA->mount_target_ra - CLIENT_PRIVATE_DATA->mount_goto_ra) < 1e-6 && fabs(CLIENT_PRIVATE_DATA->mount_target_dec - CLIENT_PRIVATE_DATA->mount_goto_dec) < 1e-6) {
			CLIENT_PRIVATE_DATA->mount_goto_accepted = true;
		}
		if (!CLIENT_PRIVATE_DATA->mount_state_defined) {
			if (CLIENT_PRIVATE_DATA->mount_eq_coordinates_state != INDIGO_BUSY_STATE && property->state == INDIGO_BUSY_STATE) {
				if (CLIENT_PRIVATE_DATA->mount_homed) {
					CLIENT_PRIVATE_DATA->mount_homing = false;
					CLIENT_PRIVATE_DATA->mount_homed = false;
					AGENT_MOUNT_STATE_HOME_ITEM->light.value = INDIGO_IDLE_STATE;
					indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
				}
				if (!AGENT_MOUNT_START_SLEW_ITEM->sw.value) {
					abort_imager_process(device, "slewing");
					abort_guider_process(device, "slewing");
					reset_star_selection(device, "slewing");
				}
			}
			AGENT_MOUNT_STATE_SLEW_ITEM->light.value = property->state == INDIGO_OK_STATE ? INDIGO_IDLE_STATE : property->state;
		}
		CLIENT_PRIVATE_DATA->mount_eq_coordinates_state = property->state;
		handle_mount_change(device);
	} else if (!strcmp(property->name, MOUNT_LST_TIME_PROPERTY_NAME)) {
		handle_mount_change(device);
	} else if (!strcmp(property->name, FILTER_DOME_LIST_PROPERTY_NAME)) { // Snoop dome
		if (INDIGO_FILTER_DOME_SELECTED) {
			for (int i = 1; i < property->count; i++) {
				if (property->items[i].sw.value) {
					if (CLIENT_PRIVATE_DATA->selected_dome_index != i) {
						if (INDIGO_FILTER_MOUNT_SELECTED && AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value) {
							indigo_send_message(device, IDLE_PROPERTY, "Dome slaving is active");
						}
						CLIENT_PRIVATE_DATA->selected_dome_index = i;
						indigo_update_property(device, AGENT_DOME_FEATURES_PROPERTY, NULL);
						handle_site_change(device);
					}
					break;
				}
			}
		} else if (CLIENT_PRIVATE_DATA->selected_dome_index != 0) {
			if (INDIGO_FILTER_MOUNT_SELECTED && AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value) {
				indigo_send_message(device, IDLE_PROPERTY, "Dome slaving is inactive");
			}
			CLIENT_PRIVATE_DATA->selected_dome_index = 0;
			CLIENT_PRIVATE_DATA->dome_latitude = CLIENT_PRIVATE_DATA->dome_longitude = CLIENT_PRIVATE_DATA->dome_elevation = 0;
			CLIENT_PRIVATE_DATA->dome_parking = CLIENT_PRIVATE_DATA->dome_parked = CLIENT_PRIVATE_DATA->dome_unparked = false;
			CLIENT_PRIVATE_DATA->dome_opened = CLIENT_PRIVATE_DATA->dome_closed = CLIENT_PRIVATE_DATA->dome_shutter_moving = false;
			CLIENT_PRIVATE_DATA->dome_state_defined = false;
			CLIENT_PRIVATE_DATA->dome_horizontal_coordinates_state = INDIGO_IDLE_STATE;
			AGENT_DOME_STATE_SLEW_ITEM->light.value = AGENT_DOME_STATE_PARK_ITEM->light.value = AGENT_DOME_STATE_OPEN_ITEM->light.value = INDIGO_IDLE_STATE;
			indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
			AGENT_DOME_FEATURES_CAN_SLEW_ITEM->sw.value = AGENT_DOME_FEATURES_CAN_SYNC_ITEM->sw.value = AGENT_DOME_FEATURES_CAN_PARK_ITEM->sw.value = AGENT_DOME_FEATURES_CAN_OPEN_ITEM->sw.value = false;
			indigo_update_property(device, AGENT_DOME_FEATURES_PROPERTY, NULL);
			/* No dome - no slave */
			AGENT_MOUNT_STATE_DOME_SLAVING_ITEM->light.value = INDIGO_IDLE_STATE;
			indigo_update_property(device, AGENT_MOUNT_STATE_PROPERTY, NULL);
		}
	} else if (!strcmp(property->name, "DOME_" GEOGRAPHIC_COORDINATES_PROPERTY_NAME)) {
		bool changed = false;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME)) {
				changed = changed || fabs(CLIENT_PRIVATE_DATA->dome_latitude - item->number.value) > AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM->number.value;
				if (changed) {
					CLIENT_PRIVATE_DATA->dome_latitude = item->number.value;
				}
			} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME)) {
				changed = changed || fabs(CLIENT_PRIVATE_DATA->dome_longitude - item->number.value) > AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM->number.value;
				if (changed) {
					CLIENT_PRIVATE_DATA->dome_longitude = item->number.value;
				}
			} else if (!strcmp(property->items[i].name, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME)) {
				changed = changed || CLIENT_PRIVATE_DATA->dome_elevation != item->number.value;
				CLIENT_PRIVATE_DATA->dome_elevation = item->number.value;
			}
		}
		if (changed && AGENT_SITE_DATA_SOURCE_DOME_ITEM->sw.value) {
			handle_site_change(device);
		}
	} else if (!strcmp(property->name, DOME_STATE_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, DOME_STATE_SLEW_ITEM_NAME)) {
				if (AGENT_DOME_STATE_SLEW_ITEM->light.value != item->light.value || !CLIENT_PRIVATE_DATA->dome_state_defined) {
					AGENT_DOME_STATE_SLEW_ITEM->light.value = item->light.value;
					if (item->light.value == INDIGO_IDLE_STATE) {
							indigo_send_message(device, IDLE_PROPERTY, "Dome is not slewing");
					} else if (item->light.value == INDIGO_ALERT_STATE) {
						indigo_send_message(device, ALERT_PROPERTY, "Dome slew failed");
					} else {
							indigo_send_message(device, IDLE_PROPERTY, "Dome is slewing");
					}
				}
			} else if (!strcmp(item->name, DOME_STATE_PARK_ITEM_NAME)) {
				CLIENT_PRIVATE_DATA->dome_parking = (item->light.value == INDIGO_BUSY_STATE);
				CLIENT_PRIVATE_DATA->dome_parked = (item->light.value == INDIGO_OK_STATE);
				CLIENT_PRIVATE_DATA->dome_unparked = (item->light.value == INDIGO_IDLE_STATE);
				if (AGENT_DOME_STATE_PARK_ITEM->light.value != item->light.value || !CLIENT_PRIVATE_DATA->dome_state_defined) {
					AGENT_DOME_STATE_PARK_ITEM->light.value = item->light.value;
					if (item->light.value == INDIGO_IDLE_STATE) {
						indigo_send_message(device, IDLE_PROPERTY, "Dome is unparked");
					} else if (item->light.value == INDIGO_BUSY_STATE) {
						abort_imager_process(device, "parking dome");
						abort_guider_process(device, "parking dome");
					} else if (item->light.value == INDIGO_OK_STATE) {
						indigo_send_message(device, IDLE_PROPERTY, "Dome is parked");
					} else if (item->light.value == INDIGO_ALERT_STATE) {
						indigo_send_message(device, ALERT_PROPERTY, "Dome failed to park");
					}
				}
			} else if (!strcmp(item->name, DOME_STATE_OPEN_ITEM_NAME)) {
				CLIENT_PRIVATE_DATA->dome_shutter_moving = (item->light.value == INDIGO_BUSY_STATE);
				CLIENT_PRIVATE_DATA->dome_opened = (item->light.value == INDIGO_OK_STATE);
				CLIENT_PRIVATE_DATA->dome_closed = (item->light.value == INDIGO_IDLE_STATE);
				if (AGENT_DOME_STATE_OPEN_ITEM->light.value != item->light.value || !CLIENT_PRIVATE_DATA->dome_state_defined) {
					AGENT_DOME_STATE_OPEN_ITEM->light.value = item->light.value;
					if (item->light.value == INDIGO_IDLE_STATE) {
						indigo_send_message(device, IDLE_PROPERTY, "Dome is closed");
					} else if (item->light.value == INDIGO_BUSY_STATE) {
						abort_imager_process(device, "moving dome shutter");
						abort_guider_process(device, "moving dome shutter");
						indigo_send_message(device, IDLE_PROPERTY, "Dome shutter is moving...");
					} else if (item->light.value == INDIGO_ALERT_STATE) {
						indigo_send_message(device, ALERT_PROPERTY, "Dome shutter operation failed");
					} else {
						indigo_send_message(device, IDLE_PROPERTY, "Dome is opened");
					}
				}
			}
		}
		CLIENT_PRIVATE_DATA->dome_state_defined = true;
		indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
	} else if (!strcmp(property->name, DOME_PARK_PROPERTY_NAME)) {
		if (!CLIENT_PRIVATE_DATA->dome_state_defined) {
			if (property->state == INDIGO_ALERT_STATE) {
				if (CLIENT_PRIVATE_DATA->dome_parking || CLIENT_PRIVATE_DATA->dome_parked || CLIENT_PRIVATE_DATA->dome_unparked) {
					CLIENT_PRIVATE_DATA->dome_parking = false;
					CLIENT_PRIVATE_DATA->dome_parked = false;
					CLIENT_PRIVATE_DATA->dome_unparked = false;
					AGENT_DOME_STATE_PARK_ITEM->light.value = INDIGO_ALERT_STATE;
					indigo_send_message(device, ALERT_PROPERTY, "Uncertain dome park state");
				}
			} else {
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (!strcmp(item->name, DOME_PARK_PARKED_ITEM_NAME)) {
						if (property->state == INDIGO_BUSY_STATE && item->sw.value && !CLIENT_PRIVATE_DATA->dome_parking) {
							CLIENT_PRIVATE_DATA->dome_parking = true;
							CLIENT_PRIVATE_DATA->dome_parked = false;
							CLIENT_PRIVATE_DATA->dome_unparked = false;
							AGENT_DOME_STATE_PARK_ITEM->light.value = INDIGO_BUSY_STATE;
							indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
							abort_imager_process(device, "parking dome");
							abort_guider_process(device, "parking dome");
							reset_star_selection(device, "parking dome");
						} else if (property->state == INDIGO_OK_STATE) {
							if (item->sw.value && !CLIENT_PRIVATE_DATA->dome_parked) {
								CLIENT_PRIVATE_DATA->dome_parking = false;
								CLIENT_PRIVATE_DATA->dome_parked = true;
								CLIENT_PRIVATE_DATA->dome_unparked = false;
								AGENT_DOME_STATE_PARK_ITEM->light.value = INDIGO_OK_STATE;
								indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
								indigo_send_message(device, IDLE_PROPERTY, "Dome is parked");
							} else if (!item->sw.value && !CLIENT_PRIVATE_DATA->dome_unparked) {
								CLIENT_PRIVATE_DATA->dome_parking = false;
								CLIENT_PRIVATE_DATA->dome_parked = false;
								CLIENT_PRIVATE_DATA->dome_unparked = true;
								AGENT_DOME_STATE_PARK_ITEM->light.value = INDIGO_IDLE_STATE;
								indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
								indigo_send_message(device, IDLE_PROPERTY, "Dome is unparked");
							}
						}
						break;
					}
				}
			}
		}
	} else if (!strcmp(property->name, DOME_SHUTTER_PROPERTY_NAME)) {
		if (!CLIENT_PRIVATE_DATA->dome_state_defined) {
			if (property->state == INDIGO_ALERT_STATE) {
				CLIENT_PRIVATE_DATA->dome_opened = false;
				CLIENT_PRIVATE_DATA->dome_closed = false;
				CLIENT_PRIVATE_DATA->dome_shutter_moving = false;
				AGENT_DOME_STATE_OPEN_ITEM->light.value = INDIGO_ALERT_STATE;
				indigo_send_message(device, ALERT_PROPERTY, "Uncertain dome open state");
			} else {
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (!strcmp(item->name, DOME_SHUTTER_OPENED_ITEM_NAME)) {
						if (property->state == INDIGO_BUSY_STATE && !CLIENT_PRIVATE_DATA->dome_shutter_moving) {
							CLIENT_PRIVATE_DATA->dome_opened = false;
							CLIENT_PRIVATE_DATA->dome_closed = false;
							CLIENT_PRIVATE_DATA->dome_shutter_moving = true;
							AGENT_DOME_STATE_OPEN_ITEM->light.value = INDIGO_BUSY_STATE;
							indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
							indigo_send_message(device, IDLE_PROPERTY, "Dome shutter is moving...");
							abort_imager_process(device, "moving dome shutter");
							abort_guider_process(device, "moving dome shutter");
						} else if (property->state == INDIGO_OK_STATE) {
							if (item->sw.value && !CLIENT_PRIVATE_DATA->dome_opened) {
								CLIENT_PRIVATE_DATA->dome_opened = true;
								CLIENT_PRIVATE_DATA->dome_closed = false;
								CLIENT_PRIVATE_DATA->dome_shutter_moving = false;
								AGENT_DOME_STATE_OPEN_ITEM->light.value = INDIGO_OK_STATE;
								indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
								indigo_send_message(device, IDLE_PROPERTY, "Dome is opened");
							} else if (!item->sw.value && !CLIENT_PRIVATE_DATA->dome_closed) {
								CLIENT_PRIVATE_DATA->dome_opened = false;
								CLIENT_PRIVATE_DATA->dome_closed = true;
								CLIENT_PRIVATE_DATA->dome_shutter_moving = false;
								AGENT_DOME_STATE_OPEN_ITEM->light.value = INDIGO_IDLE_STATE;
								indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
								indigo_send_message(device, IDLE_PROPERTY, "Dome is closed");
							}
						}
						break;
					}
				}
			}
		}
	} else if (!strcmp(property->name, DOME_HORIZONTAL_COORDINATES_PROPERTY_NAME)) {
		if (!CLIENT_PRIVATE_DATA->dome_state_defined) {
			AGENT_DOME_STATE_SLEW_ITEM->light.value = property->state == INDIGO_OK_STATE ? INDIGO_IDLE_STATE : property->state;
			indigo_update_property(device, AGENT_DOME_STATE_PROPERTY, NULL);
		}
		CLIENT_PRIVATE_DATA->dome_horizontal_coordinates_state = property->state;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, DOME_HORIZONTAL_COORDINATES_AZ_ITEM_NAME)) {
				CLIENT_PRIVATE_DATA->dome_azimuth = item->number.value;
				break;
			}
		}
		/*
		 Unlike ROTATOR_POSITION this does not call handle_mount_change() to refresh
		 AGENT_MOUNT_STATE immediately, so DOME_SLAVING follows with the next mount
		 coordinates or LST update (up to about a second later). This is not crucial -
		 the delay only affects the reported state, not the slaving itself, so no frames
		 are ruined and the telescope keeps looking through the slit.
		*/
	} else if (!strcmp(property->name, DOME_DIMENSION_PROPERTY_NAME)) {
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, DOME_RADIUS_ITEM_NAME)) {
					CLIENT_PRIVATE_DATA->dome_radius = item->number.value;
				} else if (!strcmp(item->name, DOME_SHUTTER_WIDTH_ITEM_NAME)) {
					CLIENT_PRIVATE_DATA->dome_shutter_width = item->number.value;
				} else if (!strcmp(item->name, DOME_MOUNT_PIVOT_OFFSET_NS_ITEM_NAME)) {
					CLIENT_PRIVATE_DATA->dome_mount_pivot_offset_ns = item->number.value;
				} else if (!strcmp(item->name, DOME_MOUNT_PIVOT_OFFSET_EW_ITEM_NAME)) {
					CLIENT_PRIVATE_DATA->dome_mount_pivot_offset_ew = item->number.value;
				} else if (!strcmp(item->name, DOME_MOUNT_PIVOT_VERTICAL_OFFSET_ITEM_NAME)) {
					CLIENT_PRIVATE_DATA->dome_mount_pivot_vertical_offset = item->number.value;
				} else if (!strcmp(item->name, DOME_MOUNT_PIVOT_OTA_OFFSET_ITEM_NAME)) {
					CLIENT_PRIVATE_DATA->dome_mount_pivot_ota_offset = item->number.value;
				}
			}
		}
	} else if (!strcmp(property->name, DOME_SLAVING_PARAMETERS_PROPERTY_NAME)) {
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, DOME_SLAVING_THRESHOLD_ITEM_NAME)) {
					CLIENT_PRIVATE_DATA->dome_slaving_threshold = item->number.value;
					break;
				}
			}
		}
	} else if (!strcmp(property->name, FILTER_GPS_LIST_PROPERTY_NAME)) { // Snoop GPS
		if (INDIGO_FILTER_GPS_SELECTED) {
			for (int i = 1; i < property->count; i++) {
				if (property->items[i].sw.value) {
					if (CLIENT_PRIVATE_DATA->selected_gps_index != i) {
						CLIENT_PRIVATE_DATA->selected_gps_index = i;
						handle_site_change(device);
					}
					break;
				}
			}
		} else if (CLIENT_PRIVATE_DATA->selected_gps_index != 0) {
			CLIENT_PRIVATE_DATA->selected_gps_index = 0;
			CLIENT_PRIVATE_DATA->gps_latitude = CLIENT_PRIVATE_DATA->gps_longitude = CLIENT_PRIVATE_DATA->gps_elevation = 0;
		}
	} else if (!strcmp(property->name, "GPS_" GEOGRAPHIC_COORDINATES_PROPERTY_NAME)) {
		bool changed = false;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME)) {
				changed = changed || fabs(CLIENT_PRIVATE_DATA->gps_latitude - item->number.value) > AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM->number.value;
				if (changed) {
					CLIENT_PRIVATE_DATA->gps_latitude = property->items[i].number.value;
				}
			} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME)) {
				changed = changed || fabs(CLIENT_PRIVATE_DATA->gps_longitude - item->number.value) > AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM->number.value;
				if (changed) {
					CLIENT_PRIVATE_DATA->gps_longitude = item->number.value;
				}
			} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME)) {
				changed = changed || CLIENT_PRIVATE_DATA->gps_elevation != item->number.value;
				CLIENT_PRIVATE_DATA->gps_elevation = item->number.value;
			}
		}
		if (changed && AGENT_SITE_DATA_SOURCE_GPS_ITEM->sw.value) {
			handle_site_change(device);
		}
	} else if (!strcmp(property->name, FILTER_ROTATOR_LIST_PROPERTY_NAME)) { // Snoop rotator
		if (INDIGO_FILTER_ROTATOR_SELECTED) {
			for (int i = 1; i < property->count; i++) {
				if (property->items[i].sw.value) {
					if (CLIENT_PRIVATE_DATA->selected_rotator_index != i) {
						CLIENT_PRIVATE_DATA->selected_rotator_index = i;
						if (INDIGO_FILTER_MOUNT_SELECTED && AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value) {
							DEVICE_PRIVATE_DATA->initial_frame_rotation = DEVICE_PRIVATE_DATA->rotator_position - AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM->number.value;
							indigo_send_message(device, IDLE_PROPERTY, "Field derotation is active");
						} else {
							indigo_send_message(device, IDLE_PROPERTY, "Field derotation is inactive");
						}
					}
					break;
				}
			}
		} else if (CLIENT_PRIVATE_DATA->selected_rotator_index != 0) {
			if (INDIGO_FILTER_MOUNT_SELECTED && AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value) {
				indigo_send_message(device, IDLE_PROPERTY, "Field derotation is inactive");
			}
			CLIENT_PRIVATE_DATA->selected_rotator_index = 0;
			CLIENT_PRIVATE_DATA->rotator_position_state = INDIGO_IDLE_STATE;
			set_slaving_lights(device, false, true, INDIGO_IDLE_STATE, INDIGO_IDLE_STATE);
		}
	} else if (!strcmp(property->name, ROTATOR_POSITION_PROPERTY_NAME)) {
		indigo_property_state previous_state = CLIENT_PRIVATE_DATA->rotator_position_state;
		CLIENT_PRIVATE_DATA->rotator_position_state = property->state;
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, ROTATOR_POSITION_ITEM_NAME)) {
					CLIENT_PRIVATE_DATA->rotator_position = item->number.value;
					DEVICE_PRIVATE_DATA->initial_frame_rotation = DEVICE_PRIVATE_DATA->rotator_position - AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM->number.value;
					break;
				}
			}
		}
		/* update AGENT_MOUNT_STATE immediately to keep Rotator state in sync */
		if (previous_state != CLIENT_PRIVATE_DATA->rotator_position_state) {
			handle_mount_change(device);
		}
	} else if (property->state == INDIGO_OK_STATE && AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM->sw.value && !strcmp(property->name, "JOYSTICK_" MOUNT_PARK_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (item->sw.value && !strcmp(item->name, MOUNT_PARK_PARKED_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_MOUNT_START_PARK_ITEM_NAME, true);
				break;
			} else if (item->sw.value && !strcmp(item->name, MOUNT_PARK_UNPARKED_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_MOUNT_START_UNPARK_ITEM_NAME, true);
				break;
			}
		}
	} else if (property->state == INDIGO_OK_STATE && AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM->sw.value && !strcmp(property->name, "JOYSTICK_" MOUNT_TRACKING_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (item->sw.value && !strcmp(item->name, MOUNT_TRACKING_ON_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_MOUNT_START_TRACKING_ON_ITEM_NAME, true);
				break;
			} else if (item->sw.value && !strcmp(item->name, MOUNT_TRACKING_OFF_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_MOUNT_START_TRACKING_OFF_ITEM_NAME, true);
				break;
			}
		}
	} else if (property->state == INDIGO_OK_STATE && AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM->sw.value && !strcmp(property->name, "JOYSTICK_" MOUNT_HOME_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (item->sw.value && !strcmp(item->name, MOUNT_HOME_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_MOUNT_START_HOME_ITEM_NAME, true);
				break;
			}
		}
	} else if (property->state == INDIGO_OK_STATE && AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM->sw.value && !strcmp(property->name, "JOYSTICK_" MOUNT_SLEW_RATE_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (item->sw.value && !strcmp(item->name, MOUNT_SLEW_RATE_GUIDE_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_GUIDE_ITEM_NAME, true);
				break;
			} else if (item->sw.value && !strcmp(item->name, MOUNT_SLEW_RATE_CENTERING_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_CENTERING_ITEM_NAME, true);
				break;
			} else if (item->sw.value && !strcmp(item->name, MOUNT_SLEW_RATE_FIND_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_FIND_ITEM_NAME, true);
				break;
			} else if (item->sw.value && !strcmp(item->name, MOUNT_SLEW_RATE_MAX_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, MOUNT_SLEW_RATE_PROPERTY_NAME, MOUNT_SLEW_RATE_MAX_ITEM_NAME, true);
				break;
			}
		}
	} else if (property->state == INDIGO_OK_STATE && AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM->sw.value && (!strcmp(property->name, "JOYSTICK_" MOUNT_MOTION_DEC_PROPERTY_NAME) || !strcmp(property->name, "JOYSTICK_" MOUNT_MOTION_RA_PROPERTY_NAME))) {
		bool dec = !strcmp(property->name, "JOYSTICK_" MOUNT_MOTION_DEC_PROPERTY_NAME);
		const char *directions[] = { dec ? MOUNT_MOTION_NORTH_ITEM_NAME : MOUNT_MOTION_WEST_ITEM_NAME, dec ? MOUNT_MOTION_SOUTH_ITEM_NAME : MOUNT_MOTION_EAST_ITEM_NAME };
		const char *items[2];
		bool values[2];
		int count = 0;
		for (int i = 0; i < 2; i++) {
			indigo_item *item = indigo_get_item(property, directions[i]);
			if (item != NULL) {
				items[count] = item->name;
				values[count++] = item->sw.value;
			}
		}
		if (count > 0) {
			// AT_MOST_ONE resets the whole axis on each request, including false items.
			indigo_change_switch_property(client, device->name, dec ? MOUNT_MOTION_DEC_PROPERTY_NAME : MOUNT_MOTION_RA_PROPERTY_NAME, count, items, values);
		}
	} else if (property->state == INDIGO_OK_STATE && AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM->sw.value && !strcmp(property->name, "JOYSTICK_" MOUNT_ABORT_MOTION_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (item->sw.value && !strcmp(item->name, MOUNT_ABORT_MOTION_ITEM_NAME)) {
				indigo_change_switch_property_1(client, device->name, MOUNT_ABORT_MOTION_PROPERTY_NAME, MOUNT_ABORT_MOTION_ITEM_NAME, true);
				break;
			}
		}
	}
}

// -------------------------------------------------------------------------------- INDIGO agent device implementation

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result agent_device_attach(indigo_device *device) {
	assert(device != NULL);
	assert(DEVICE_PRIVATE_DATA != NULL);
	if (indigo_filter_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_MOUNT | INDIGO_INTERFACE_DOME | INDIGO_INTERFACE_GPS | INDIGO_INTERFACE_AUX_JOYSTICK) == INDIGO_OK) {
		// -------------------------------------------------------------------------------- Device properties
		FILTER_MOUNT_LIST_PROPERTY->hidden = false;
		FILTER_DOME_LIST_PROPERTY->hidden = false;
		FILTER_ROTATOR_LIST_PROPERTY->hidden = false;
		FILTER_GPS_LIST_PROPERTY->hidden = false;
		FILTER_JOYSTICK_LIST_PROPERTY->hidden = false;
		FILTER_DEVICE_CONTEXT->validate_related_agent = validate_related_agent;
		FILTER_RELATED_AGENT_LIST_PROPERTY->hidden = false;
		// -------------------------------------------------------------------------------- GEOGRAPHIC_COORDINATES
		AGENT_GEOGRAPHIC_COORDINATES_PROPERTY = indigo_init_number_property(NULL, device->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME, "Agent", "Location", INDIGO_OK_STATE, INDIGO_RW_PERM, 3);
		if (AGENT_GEOGRAPHIC_COORDINATES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_sexagesimal_number_item(AGENT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME, "Latitude (-90 to +90° +N)", -90, 90, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME, "Longitude (0 to 360° +E)", -180, 360, 0, 0);
		indigo_init_number_item(AGENT_GEOGRAPHIC_COORDINATES_ELEVATION_ITEM, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME, "Elevation (m)", -400, 8000, 0, 0);
		// -------------------------------------------------------------------------------- AGENT_SITE_DATA_SOURCE
		AGENT_SITE_DATA_SOURCE_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SITE_DATA_SOURCE_PROPERTY_NAME, "Agent", "Location coordinates source", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 4);
		if (AGENT_SITE_DATA_SOURCE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_SITE_DATA_SOURCE_HOST_ITEM, AGENT_SITE_DATA_SOURCE_HOST_ITEM_NAME, "Use agent coordinates", true);
		indigo_init_switch_item(AGENT_SITE_DATA_SOURCE_MOUNT_ITEM, AGENT_SITE_DATA_SOURCE_MOUNT_ITEM_NAME, "Use mount coordinates", false);
		indigo_init_switch_item(AGENT_SITE_DATA_SOURCE_DOME_ITEM, AGENT_SITE_DATA_SOURCE_DOME_ITEM_NAME, "Use dome coordinates", false);
		indigo_init_switch_item(AGENT_SITE_DATA_SOURCE_GPS_ITEM, AGENT_SITE_DATA_SOURCE_GPS_ITEM_NAME, "Use GPS coordinates", false);
		// -------------------------------------------------------------------------------- AGENT_SET_HOST_TIME
		AGENT_SET_HOST_TIME_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SET_HOST_TIME_PROPERTY_NAME, "Agent", "Use host time", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 2);
		if (AGENT_SET_HOST_TIME_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_SET_HOST_TIME_MOUNT_ITEM, AGENT_SET_HOST_TIME_MOUNT_ITEM_NAME, "Use host time for mount", true);
		indigo_init_switch_item(AGENT_SET_HOST_TIME_DOME_ITEM, AGENT_SET_HOST_TIME_DOME_ITEM_NAME, "Use host time for dome", true);
		// -------------------------------------------------------------------------------- AGENT_ABORT_RELATED_PROCESS
		AGENT_ABORT_RELATED_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_ABORT_RELATED_PROCESS_PROPERTY_NAME, "Agent", "Allow to abort related process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 2);
		if (AGENT_ABORT_RELATED_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_ABORT_IMAGER_ITEM, AGENT_ABORT_IMAGER_ITEM_NAME, "Imaging", false);
		indigo_init_switch_item(AGENT_ABORT_GUIDER_ITEM, AGENT_ABORT_GUIDER_ITEM_NAME, "Guiding", false);
		// -------------------------------------------------------------------------------- AGENT_LX200_SERVER
		AGENT_LX200_SERVER_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_LX200_SERVER_PROPERTY_NAME, "Agent", "LX200 Server state", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (AGENT_LX200_SERVER_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_LX200_SERVER_STARTED_ITEM, AGENT_LX200_SERVER_STARTED_ITEM_NAME, "Start LX200 server", false);
		indigo_init_switch_item(AGENT_LX200_SERVER_STOPPED_ITEM, AGENT_LX200_SERVER_STOPPED_ITEM_NAME, "Stop LX200 server", true);
		AGENT_LX200_CONFIGURATION_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_LX200_CONFIGURATION_PROPERTY_NAME, "Agent", "LX200 Server configuration", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (AGENT_LX200_CONFIGURATION_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_LX200_CONFIGURATION_PORT_ITEM, AGENT_LX200_CONFIGURATION_PORT_ITEM_NAME, "Server port", 0, 0xFFFF, 0, 4030);
		indigo_init_number_item(AGENT_LX200_CONFIGURATION_EPOCH_ITEM, AGENT_LX200_CONFIGURATION_EPOCH_ITEM_NAME, "Epoch (0=JNow, 2000=J2k)", 0, 2050, 0, 0);
		// -------------------------------------------------------------------------------- AGENT_LIMITS
		AGENT_LIMITS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_LIMITS_PROPERTY_NAME, "Agent", "Limits", INDIGO_OK_STATE, INDIGO_RW_PERM, 3);
		if (AGENT_LIMITS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_sexagesimal_number_item(AGENT_HA_TRACKING_LIMIT_ITEM, AGENT_HA_TRACKING_LIMIT_ITEM_NAME, "HA tracking limit (0 to 24 hrs)", 0, 24, 0, 24);
		indigo_init_sexagesimal_number_item(AGENT_LOCAL_TIME_LIMIT_ITEM, AGENT_LOCAL_TIME_LIMIT_ITEM_NAME, "Time limit (0 to 24 hrs)", 0, 24, 0, 12);
		indigo_init_sexagesimal_number_item(AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM, AGENT_COORDINATES_PROPAGATE_THRESHOLD_ITEM_NAME, "Coordinate propagation threshold (°)", 0, 360, 0, 5.0/3600.0);
		// -------------------------------------------------------------------------------- AGENT_MOUNT_FOV
		AGENT_MOUNT_FOV_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_MOUNT_FOV_PROPERTY_NAME, "Agent", "FOV", INDIGO_OK_STATE, INDIGO_RW_PERM, 3);
		if (AGENT_MOUNT_FOV_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_FOV_ANGLE_ITEM, AGENT_MOUNT_FOV_ANGLE_ITEM_NAME, "Angle (°)", -360, 360, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_FOV_WIDTH_ITEM, AGENT_MOUNT_FOV_WIDTH_ITEM_NAME, "Width (°)", 0, 360, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_FOV_HEIGHT_ITEM, AGENT_MOUNT_FOV_HEIGHT_ITEM_NAME, "Height (°)", 0, 360, 0, 0);
		// -------------------------------------------------------------------------------- AGENT_MOUNT_TARGET_COORDINATES
		AGENT_MOUNT_TARGET_COORDINATES_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_MOUNT_TARGET_COORDINATES_PROPERTY_NAME, "Agent", "Target coordinates", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (AGENT_MOUNT_TARGET_COORDINATES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM, AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM_NAME, "Right ascension (0 to 24 hrs)", 0, 24, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM, AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM_NAME, "Declination (-90° to +90°)", -90, 90, 0, 0);
		// -------------------------------------------------------------------------------- AGENT_MOUNT_DISPLAY_COORDINATES
		AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY_NAME, "Agent", "Display coordinates", INDIGO_IDLE_STATE, INDIGO_RO_PERM, 13);
		if (AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_RA_JNOW_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_RA_JNOW_ITEM_NAME, "Right ascension JNow (0 to 24 hrs)", 0, 24, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_DEC_JNOW_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_DEC_JNOW_ITEM_NAME, "Declination JNow (-90° to +90°)", -90, 90, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_ALT_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_ALT_ITEM_NAME, "Altitude (0 to 180°)", 0, 180, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_AZ_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_AZ_ITEM_NAME, "Azimuth (0° to 360°)", -90, 360, 0, 0);
		indigo_init_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_AIRMASS_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_AIRMASS_ITEM_NAME, "Airmass (1 to ∞)", 1, 10, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_HA_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_HA_ITEM_NAME, "Hour angle (0 to 24 hrs)", 0, 24, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_RISE_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_RISE_ITEM_NAME, "Raise time (0 to 24 hrs)", 0, 24, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_TRANSIT_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_TRANSIT_ITEM_NAME, "Transit time (0 to 24 hrs)", 0, 24, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_SET_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_SET_ITEM_NAME, "Set time (0 to 24 hrs)", 0, 24, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_TIME_TO_TRANSIT_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_TIME_TO_TRANSIT_ITEM_NAME, "Time to transit (-12 to 12 hrs)", -12, 12, 0, 0);
		indigo_init_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_FLIP_REQUIRED_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_FLIP_REQUIRED_ITEM_NAME, "Flip required (0 to 1)", 0, 1, 0, 0);
		indigo_init_sexagesimal_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM_NAME, "Parallactic angle (-180 to 180°)", -180, 180, 0, 0);
		indigo_init_number_item(AGENT_MOUNT_DISPLAY_COORDINATES_DEROTATION_RATE_ITEM, AGENT_MOUNT_DISPLAY_COORDINATES_DEROTATION_RATE_ITEM_NAME, "Derotation rate (\"/s)", -1000, 1000, 0, 0);
		// -------------------------------------------------------------------------------- AGENT_START_PROCESS
		AGENT_START_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_START_PROCESS_PROPERTY_NAME, "Agent", "Start process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 12);
		if (AGENT_START_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_MOUNT_START_SLEW_ITEM, AGENT_MOUNT_START_SLEW_ITEM_NAME, "Slew", false);
		indigo_init_switch_item(AGENT_MOUNT_START_SYNC_ITEM, AGENT_MOUNT_START_SYNC_ITEM_NAME, "Sync", false);
		indigo_init_switch_item(AGENT_MOUNT_START_PARK_ITEM, AGENT_MOUNT_START_PARK_ITEM_NAME, "Park", false);
		indigo_init_switch_item(AGENT_MOUNT_START_UNPARK_ITEM, AGENT_MOUNT_START_UNPARK_ITEM_NAME, "Unpark", false);
		indigo_init_switch_item(AGENT_MOUNT_START_HOME_ITEM, AGENT_MOUNT_START_HOME_ITEM_NAME, "Home", false);
		indigo_init_switch_item(AGENT_MOUNT_START_TRACKING_ON_ITEM, AGENT_MOUNT_START_TRACKING_ON_ITEM_NAME, "Tracking on", false);
		indigo_init_switch_item(AGENT_MOUNT_START_TRACKING_OFF_ITEM, AGENT_MOUNT_START_TRACKING_OFF_ITEM_NAME, "Tracking off", false);
		indigo_init_switch_item(AGENT_DOME_START_PARK_ITEM, AGENT_DOME_START_PARK_ITEM_NAME, "Park dome", false);
		indigo_init_switch_item(AGENT_DOME_START_UNPARK_ITEM, AGENT_DOME_START_UNPARK_ITEM_NAME, "Unpark dome", false);
		indigo_init_switch_item(AGENT_DOME_START_OPEN_ITEM, AGENT_DOME_START_OPEN_ITEM_NAME, "Open dome", false);
		indigo_init_switch_item(AGENT_DOME_START_CLOSE_ITEM, AGENT_DOME_START_CLOSE_ITEM_NAME, "Close dome", false);
		indigo_init_switch_item(AGENT_RESET_ITEM, AGENT_RESET_ITEM_NAME, "Reset to defaults", false);
		AGENT_ABORT_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_ABORT_PROCESS_PROPERTY_NAME, "Agent", "Abort", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (AGENT_ABORT_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_ABORT_PROCESS_ITEM, AGENT_ABORT_PROCESS_ITEM_NAME, "Abort", false);
		AGENT_PROCESS_FEATURES_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_PROCESS_FEATURES_PROPERTY_NAME, "Agent", "Process features", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 7);
		if (AGENT_PROCESS_FEATURES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_MOUNT_ENABLE_HA_LIMIT_FEATURE_ITEM, AGENT_MOUNT_ENABLE_HA_LIMIT_FEATURE_ITEM_NAME, "Enable HA limit", false);
		indigo_init_switch_item(AGENT_MOUNT_ENABLE_TIME_LIMIT_FEATURE_ITEM, AGENT_MOUNT_ENABLE_TIME_LIMIT_FEATURE_ITEM_NAME, "Enable time limit", false);
		indigo_init_switch_item(AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM, AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM_NAME, "Enable dome slaving", false);
		indigo_init_switch_item(AGENT_MOUNT_MAKE_DOME_SLAVING_PERSISTENT_ITEM, AGENT_MOUNT_MAKE_DOME_SLAVING_PERSISTENT_ITEM_NAME, "Make dome slaving persistent", false);
		indigo_init_switch_item(AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM, AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM_NAME, "Enable field derotation", false);
		indigo_init_switch_item(AGENT_MOUNT_MAKE_FIELD_DEROTATION_PERSISTENT_ITEM, AGENT_MOUNT_MAKE_FIELD_DEROTATION_PERSISTENT_ITEM_NAME, "Make field derotation persistent", false);
		indigo_init_switch_item(AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM, AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL_ITEM_NAME, "Enable joystick control", false);
		// -------------------------------------------------------------------------------- AGENT_MOUNT_STATE
		AGENT_MOUNT_STATE_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_MOUNT_STATE_PROPERTY_NAME, "Agent", "Mount state", INDIGO_OK_STATE, 6);
		if (AGENT_MOUNT_STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_light_item(AGENT_MOUNT_STATE_SLEW_ITEM, AGENT_MOUNT_STATE_SLEW_ITEM_NAME, "Slew", INDIGO_IDLE_STATE);
		indigo_init_light_item(AGENT_MOUNT_STATE_PARK_ITEM, AGENT_MOUNT_STATE_PARK_ITEM_NAME, "Park", INDIGO_IDLE_STATE);
		indigo_init_light_item(AGENT_MOUNT_STATE_HOME_ITEM, AGENT_MOUNT_STATE_HOME_ITEM_NAME, "Home", INDIGO_IDLE_STATE);
		indigo_init_light_item(AGENT_MOUNT_STATE_TRACKING_ITEM, AGENT_MOUNT_STATE_TRACKING_ITEM_NAME, "Tracking", INDIGO_IDLE_STATE);
		indigo_init_light_item(AGENT_MOUNT_STATE_DOME_SLAVING_ITEM, AGENT_MOUNT_STATE_DOME_SLAVING_ITEM_NAME, "Dome slaving", INDIGO_IDLE_STATE);
		indigo_init_light_item(AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM, AGENT_MOUNT_STATE_FIELD_DEROTATION_ITEM_NAME, "Field derotation", INDIGO_IDLE_STATE);
		// -------------------------------------------------------------------------------- AGENT_DOME_STATE
		AGENT_DOME_STATE_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_DOME_STATE_PROPERTY_NAME, "Agent", "Dome state", INDIGO_OK_STATE, 3);
		if (AGENT_DOME_STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_light_item(AGENT_DOME_STATE_SLEW_ITEM, AGENT_DOME_STATE_SLEW_ITEM_NAME, "Dome slew", INDIGO_IDLE_STATE);
		indigo_init_light_item(AGENT_DOME_STATE_PARK_ITEM, AGENT_DOME_STATE_PARK_ITEM_NAME, "Dome park", INDIGO_IDLE_STATE);
		indigo_init_light_item(AGENT_DOME_STATE_OPEN_ITEM, AGENT_DOME_STATE_OPEN_ITEM_NAME, "Dome open", INDIGO_IDLE_STATE);
		// -------------------------------------------------------------------------------- AGENT_MOUNT_FEATURES
		AGENT_MOUNT_FEATURES_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_MOUNT_FEATURES_PROPERTY_NAME, "Agent", "Mount features", INDIGO_OK_STATE, INDIGO_RO_PERM, INDIGO_ANY_OF_MANY_RULE, 5);
		if (AGENT_MOUNT_FEATURES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_MOUNT_FEATURES_CAN_SLEW_ITEM, AGENT_MOUNT_FEATURES_CAN_SLEW_ITEM_NAME, "Can slew", false);
		indigo_init_switch_item(AGENT_MOUNT_FEATURES_CAN_SYNC_ITEM, AGENT_MOUNT_FEATURES_CAN_SYNC_ITEM_NAME, "Can sync", false);
		indigo_init_switch_item(AGENT_MOUNT_FEATURES_CAN_PARK_ITEM, AGENT_MOUNT_FEATURES_CAN_PARK_ITEM_NAME, "Can park", false);
		indigo_init_switch_item(AGENT_MOUNT_FEATURES_CAN_HOME_ITEM, AGENT_MOUNT_FEATURES_CAN_HOME_ITEM_NAME, "Can home", false);
		indigo_init_switch_item(AGENT_MOUNT_FEATURES_CAN_TRACK_ITEM, AGENT_MOUNT_FEATURES_CAN_TRACK_ITEM_NAME, "Can track", false);
		// -------------------------------------------------------------------------------- AGENT_DOME_FEATURES
		AGENT_DOME_FEATURES_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_DOME_FEATURES_PROPERTY_NAME, "Agent", "Dome features", INDIGO_OK_STATE, INDIGO_RO_PERM, INDIGO_ANY_OF_MANY_RULE, 4);
		if (AGENT_DOME_FEATURES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_DOME_FEATURES_CAN_SLEW_ITEM, AGENT_DOME_FEATURES_CAN_SLEW_ITEM_NAME, "Can slew", false);
		indigo_init_switch_item(AGENT_DOME_FEATURES_CAN_SYNC_ITEM, AGENT_DOME_FEATURES_CAN_SYNC_ITEM_NAME, "Can sync", false);
		indigo_init_switch_item(AGENT_DOME_FEATURES_CAN_PARK_ITEM, AGENT_DOME_FEATURES_CAN_PARK_ITEM_NAME, "Can park", false);
		indigo_init_switch_item(AGENT_DOME_FEATURES_CAN_OPEN_ITEM, AGENT_DOME_FEATURES_CAN_OPEN_ITEM_NAME, "Can open", false);
		// --------------------------------------------------------------------------------
		CONNECTION_PROPERTY->hidden = true;
		ADDITIONAL_INSTANCES_PROPERTY->hidden = device->base_device != NULL;
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->mutex, NULL);
		indigo_load_properties(device, false);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return agent_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (client != NULL && client == FILTER_DEVICE_CONTEXT->client) {
		return INDIGO_OK;
	}
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GEOGRAPHIC_COORDINATES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_SITE_DATA_SOURCE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_SET_HOST_TIME_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_ABORT_RELATED_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_LX200_SERVER_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_LX200_CONFIGURATION_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_LIMITS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_MOUNT_FOV_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_MOUNT_TARGET_COORDINATES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_START_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_ABORT_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PROCESS_FEATURES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_MOUNT_STATE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_DOME_STATE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_MOUNT_FEATURES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_DOME_FEATURES_PROPERTY);
	return indigo_filter_enumerate_properties(device, client, property);
}

static indigo_result agent_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match(AGENT_SITE_DATA_SOURCE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_SITE_DATA_SOURCE
		indigo_property_copy_values(AGENT_SITE_DATA_SOURCE_PROPERTY, property, false);
		handle_site_change(device);
		AGENT_SITE_DATA_SOURCE_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_SITE_DATA_SOURCE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_SET_HOST_TIME_PROPERTY, property)) {
	// -------------------------------------------------------------------------------- AGENT_SET_HOST_TIME
		indigo_property_copy_values(AGENT_SET_HOST_TIME_PROPERTY, property, false);
		if (AGENT_SET_HOST_TIME_MOUNT_ITEM->sw.value && INDIGO_FILTER_MOUNT_SELECTED) {
			indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, MOUNT_SET_HOST_TIME_PROPERTY_NAME, MOUNT_SET_HOST_TIME_ITEM_NAME, true);
		}
		if (AGENT_SET_HOST_TIME_DOME_ITEM->sw.value && INDIGO_FILTER_DOME_SELECTED) {
			indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, DOME_SET_HOST_TIME_PROPERTY_NAME, DOME_SET_HOST_TIME_ITEM_NAME, true);
		}
		AGENT_SET_HOST_TIME_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_SET_HOST_TIME_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_ABORT_RELATED_PROCESS_PROPERTY, property)) {
	// -------------------------------------------------------------------------------- AGENT_ABORT_RELATED_PROCESS
		indigo_property_copy_values(AGENT_ABORT_RELATED_PROCESS_PROPERTY, property, false);
		indigo_update_property(device, AGENT_ABORT_RELATED_PROCESS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GEOGRAPHIC_COORDINATES_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_GEOGRAPHIC_COORDINATES
		indigo_property_copy_values(AGENT_GEOGRAPHIC_COORDINATES_PROPERTY, property, false);
		handle_site_change(device);
		AGENT_GEOGRAPHIC_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_GEOGRAPHIC_COORDINATES_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_LX200_SERVER_PROPERTY, property)) {
			// -------------------------------------------------------------------------------- LX200_SERVER
		indigo_property_copy_values(AGENT_LX200_SERVER_PROPERTY, property, false);
		AGENT_LX200_SERVER_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_LX200_SERVER_PROPERTY, NULL);
		if (AGENT_LX200_SERVER_STARTED_ITEM->sw.value) {
			indigo_set_timer(device, 0, start_lx200_server, NULL);
		} else {
			indigo_execute_handler(device, stop_lx200_server);
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_LX200_CONFIGURATION_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_LX200_CONFIGURATION
		indigo_property_copy_values(AGENT_LX200_CONFIGURATION_PROPERTY, property, false);
		if (AGENT_LX200_CONFIGURATION_EPOCH_ITEM->number.target != 0 && AGENT_LX200_CONFIGURATION_EPOCH_ITEM->number.target != 2000) {
			AGENT_LX200_CONFIGURATION_EPOCH_ITEM->number.value = AGENT_LX200_CONFIGURATION_EPOCH_ITEM->number.target = 0;
			indigo_send_message(device, BUSY_PROPERTY, "Warning! Valid values are 0 or 2000 only, value adjusted to 0");
		}
		AGENT_LX200_CONFIGURATION_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_LX200_CONFIGURATION_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_LIMITS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_LIMITS
		indigo_property_copy_values(AGENT_LIMITS_PROPERTY, property, false);
		AGENT_LIMITS_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_LIMITS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_MOUNT_FOV_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_MOUNT_FOV
		indigo_property_copy_values(AGENT_MOUNT_FOV_PROPERTY, property, false);
		AGENT_MOUNT_FOV_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_MOUNT_FOV_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_MOUNT_TARGET_COORDINATES_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_MOUNT_TARGET_COORDINATES
		double ra = AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.value;
		double dec = AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.value;
		indigo_property_copy_values(AGENT_MOUNT_TARGET_COORDINATES_PROPERTY, property, false);
		AGENT_MOUNT_TARGET_COORDINATES_RA_ITEM->number.value = ra;
		AGENT_MOUNT_TARGET_COORDINATES_DEC_ITEM->number.value = dec;
		if (AGENT_MOUNT_TARGET_COORDINATES_PROPERTY->state != INDIGO_BUSY_STATE) {
			AGENT_MOUNT_TARGET_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
		}
		indigo_update_property(device, AGENT_MOUNT_TARGET_COORDINATES_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_START_PROCESS_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_START_PROCESS
		INDIGO_REJECT_CHANGE_IF(AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->mount_eq_coordinates_state == INDIGO_BUSY_STATE, AGENT_START_PROCESS_PROPERTY, "Mount is busy");
		if (AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
			indigo_property_copy_values(AGENT_START_PROCESS_PROPERTY, property, false);
			bool operation_selected = false;
			for (int i = 0; i < AGENT_START_PROCESS_PROPERTY->count; i++) {
				operation_selected |= AGENT_START_PROCESS_PROPERTY->items[i].sw.value;
			}
			if (!operation_selected) {
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
				return INDIGO_OK;
			}
			AGENT_START_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
			indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
			if (AGENT_RESET_ITEM->sw.value) {
				factory_reset(device);
				AGENT_RESET_ITEM->sw.value = false;
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Reset to defaults");
				return INDIGO_OK;
			} else if (AGENT_MOUNT_START_SLEW_ITEM->sw.value || AGENT_MOUNT_START_SYNC_ITEM->sw.value || AGENT_MOUNT_START_PARK_ITEM->sw.value || AGENT_MOUNT_START_UNPARK_ITEM->sw.value || AGENT_MOUNT_START_HOME_ITEM->sw.value || AGENT_MOUNT_START_TRACKING_ON_ITEM->sw.value || AGENT_MOUNT_START_TRACKING_OFF_ITEM->sw.value) {
				if (INDIGO_FILTER_MOUNT_SELECTED) {
					/* Do not start a process the selected mount has no property for, it would only time out. */
					const char *unsupported = NULL;
					if (AGENT_MOUNT_START_SLEW_ITEM->sw.value) {
						unsupported = AGENT_MOUNT_FEATURES_CAN_SLEW_ITEM->sw.value ? NULL : "slew";
					} else if (AGENT_MOUNT_START_SYNC_ITEM->sw.value) {
						unsupported = AGENT_MOUNT_FEATURES_CAN_SYNC_ITEM->sw.value ? NULL : "sync";
					} else if (AGENT_MOUNT_START_PARK_ITEM->sw.value || AGENT_MOUNT_START_UNPARK_ITEM->sw.value) {
						unsupported = AGENT_MOUNT_FEATURES_CAN_PARK_ITEM->sw.value ? NULL : "park";
					} else if (AGENT_MOUNT_START_HOME_ITEM->sw.value) {
						unsupported = AGENT_MOUNT_FEATURES_CAN_HOME_ITEM->sw.value ? NULL : "home";
					} else if (AGENT_MOUNT_START_TRACKING_ON_ITEM->sw.value || AGENT_MOUNT_START_TRACKING_OFF_ITEM->sw.value) {
						unsupported = AGENT_MOUNT_FEATURES_CAN_TRACK_ITEM->sw.value ? NULL : "tracking";
					}
					if (unsupported) {
						AGENT_MOUNT_START_SLEW_ITEM->sw.value = AGENT_MOUNT_START_SYNC_ITEM->sw.value = AGENT_MOUNT_START_PARK_ITEM->sw.value = AGENT_MOUNT_START_UNPARK_ITEM->sw.value = AGENT_MOUNT_START_HOME_ITEM->sw.value = AGENT_MOUNT_START_TRACKING_ON_ITEM->sw.value = AGENT_MOUNT_START_TRACKING_OFF_ITEM->sw.value = false;
						AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
						indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Selected mount does not support %s", unsupported);
					} else if (AGENT_MOUNT_START_SLEW_ITEM->sw.value) {
						indigo_set_timer(device, 0, slew_process, NULL);
					} else if (AGENT_MOUNT_START_SYNC_ITEM->sw.value) {
						indigo_set_timer(device, 0, sync_process, NULL);
					} else if (AGENT_MOUNT_START_PARK_ITEM->sw.value) {
						indigo_set_timer(device, 0, park_process, NULL);
					} else if (AGENT_MOUNT_START_UNPARK_ITEM->sw.value) {
						indigo_set_timer(device, 0, unpark_process, NULL);
					} else if (AGENT_MOUNT_START_HOME_ITEM->sw.value) {
						indigo_set_timer(device, 0, home_process, NULL);
					} else if (AGENT_MOUNT_START_TRACKING_ON_ITEM->sw.value) {
						indigo_set_timer(device, 0, tracking_on_process, NULL);
					} else if (AGENT_MOUNT_START_TRACKING_OFF_ITEM->sw.value) {
						indigo_set_timer(device, 0, tracking_off_process, NULL);
					}
				} else {
					AGENT_MOUNT_START_SLEW_ITEM->sw.value = AGENT_MOUNT_START_SYNC_ITEM->sw.value = AGENT_MOUNT_START_PARK_ITEM->sw.value = AGENT_MOUNT_START_UNPARK_ITEM->sw.value = AGENT_MOUNT_START_HOME_ITEM->sw.value = AGENT_MOUNT_START_TRACKING_ON_ITEM->sw.value = AGENT_MOUNT_START_TRACKING_OFF_ITEM->sw.value = false;
					AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
					indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "No mount is selected");
				}
			} else if (AGENT_DOME_START_PARK_ITEM->sw.value || AGENT_DOME_START_UNPARK_ITEM->sw.value || AGENT_DOME_START_OPEN_ITEM->sw.value || AGENT_DOME_START_CLOSE_ITEM->sw.value) {
				if (INDIGO_FILTER_DOME_SELECTED) {
					/* Do not start a process the selected dome has no property for, it would only time out. */
					const char *unsupported = NULL;
					if (AGENT_DOME_START_PARK_ITEM->sw.value || AGENT_DOME_START_UNPARK_ITEM->sw.value) {
						unsupported = AGENT_DOME_FEATURES_CAN_PARK_ITEM->sw.value ? NULL : "park";
					} else if (AGENT_DOME_START_OPEN_ITEM->sw.value || AGENT_DOME_START_CLOSE_ITEM->sw.value) {
						unsupported = AGENT_DOME_FEATURES_CAN_OPEN_ITEM->sw.value ? NULL : "shutter";
					}
					if (unsupported) {
						AGENT_DOME_START_PARK_ITEM->sw.value = AGENT_DOME_START_UNPARK_ITEM->sw.value = AGENT_DOME_START_OPEN_ITEM->sw.value = AGENT_DOME_START_CLOSE_ITEM->sw.value = false;
						AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
						indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Selected dome does not support %s", unsupported);
					} else if (AGENT_DOME_START_PARK_ITEM->sw.value) {
						indigo_set_timer(device, 0, park_dome_process, NULL);
					} else if (AGENT_DOME_START_UNPARK_ITEM->sw.value) {
						indigo_set_timer(device, 0, unpark_dome_process, NULL);
					} else if (AGENT_DOME_START_OPEN_ITEM->sw.value) {
						indigo_set_timer(device, 0, open_dome_process, NULL);
					} else if (AGENT_DOME_START_CLOSE_ITEM->sw.value) {
						indigo_set_timer(device, 0, close_dome_process, NULL);
					}
				} else {
					AGENT_DOME_START_PARK_ITEM->sw.value = AGENT_DOME_START_UNPARK_ITEM->sw.value = AGENT_DOME_START_OPEN_ITEM->sw.value = AGENT_DOME_START_CLOSE_ITEM->sw.value = false;
					AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
					indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "No dome is selected");
				}
			}
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_ABORT_PROCESS_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_ABORT_PROCESS
		indigo_property_copy_values(AGENT_ABORT_PROCESS_PROPERTY, property, false);
		if (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
		} else { // Home and park aborts can not be monitored, so set to OK directly. This is emergency stop anyway.
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		}
		abort_process(device);
		AGENT_ABORT_PROCESS_ITEM->sw.value = false;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_PROCESS_FEATURES_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_PROCESS_FEATURES
		/* remember the state before the update so that the messages are sent on change only */
		bool was_dome_slaving = AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value;
		bool was_derotating = AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value;
		indigo_property_copy_values(AGENT_PROCESS_FEATURES_PROPERTY, property, false);
		if (AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value != was_dome_slaving && INDIGO_FILTER_MOUNT_SELECTED && INDIGO_FILTER_DOME_SELECTED) {
			indigo_send_message(device, IDLE_PROPERTY, AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value ? "Dome slaving is active" : "Dome slaving is inactive");
		}
		if (AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value != was_derotating && INDIGO_FILTER_MOUNT_SELECTED && INDIGO_FILTER_ROTATOR_SELECTED) {
			indigo_send_message(device, IDLE_PROPERTY, AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value ? "Field derotation is active" : "Field derotation is inactive");
			if (AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value) {
				DEVICE_PRIVATE_DATA->initial_frame_rotation = DEVICE_PRIVATE_DATA->rotator_position - AGENT_MOUNT_DISPLAY_COORDINATES_PARALLACTIC_ANGLE_ITEM->number.value;
			}
		}
		set_slaving_lights(device, !AGENT_MOUNT_ENABLE_DOME_SLAVING_ITEM->sw.value, !AGENT_MOUNT_ENABLE_FIELD_DEROTATION_ITEM->sw.value, INDIGO_IDLE_STATE, INDIGO_IDLE_STATE);
		AGENT_PROCESS_FEATURES_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_PROCESS_FEATURES_PROPERTY, NULL);
		save_config(device);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- ADDITIONAL_INSTANCES
	} else if (indigo_property_match(ADDITIONAL_INSTANCES_PROPERTY, property)) {
		if (indigo_filter_change_property(device, client, property) == INDIGO_OK) {
			save_config(device);
		}
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- CONFIG.SAVE
	} else if (indigo_property_match(CONFIG_PROPERTY, property) && property->type == INDIGO_SWITCH_VECTOR && indigo_switch_match(CONFIG_SAVE_ITEM, property) && CONFIG_PROPERTY->state != INDIGO_BUSY_STATE) {
		/* The generic save writes ADDITIONAL_INSTANCES only and would truncate the file to it, dropping the site and the other agent settings. */
		if (!save_config(device)) {
			CONFIG_SAVE_ITEM->sw.value = false;
			CONFIG_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, CONFIG_PROPERTY, "Configuration is being loaded or saved, it was not saved");
		}
		return INDIGO_OK;
	}
	return indigo_filter_change_property(device, client, property);
}

// Settings replayed by a configuration load (the CONFIG_READER client) are applied without saving them again.
static indigo_result agent_change_property_or_restore(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (client != NULL && !strcmp(client->name, CONFIG_READER)) {
		DEVICE_PRIVATE_DATA->restoring = true;
		indigo_result result = agent_change_property(device, client, property);
		DEVICE_PRIVATE_DATA->restoring = false;
		return result;
	}
	return agent_change_property(device, client, property);
}

static indigo_result agent_device_detach(indigo_device *device) {
	assert(device != NULL);
	indigo_cancel_pending_handlers(device);
	// Release the blocking listener before waiting for its timer callback.
	stop_lx200_server(device);
	indigo_cancel_all_timers(device);
	save_config(device);
	indigo_release_property(AGENT_GEOGRAPHIC_COORDINATES_PROPERTY);
	indigo_release_property(AGENT_SITE_DATA_SOURCE_PROPERTY);
	indigo_release_property(AGENT_SET_HOST_TIME_PROPERTY);
	indigo_release_property(AGENT_ABORT_RELATED_PROCESS_PROPERTY);
	indigo_release_property(AGENT_LX200_SERVER_PROPERTY);
	indigo_release_property(AGENT_LX200_CONFIGURATION_PROPERTY);
	indigo_release_property(AGENT_LIMITS_PROPERTY);
	indigo_release_property(AGENT_MOUNT_FOV_PROPERTY);
	indigo_release_property(AGENT_MOUNT_TARGET_COORDINATES_PROPERTY);
	indigo_release_property(AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY);
	indigo_release_property(AGENT_START_PROCESS_PROPERTY);
	indigo_release_property(AGENT_ABORT_PROCESS_PROPERTY);
	indigo_release_property(AGENT_PROCESS_FEATURES_PROPERTY);
	indigo_release_property(AGENT_MOUNT_STATE_PROPERTY);
	indigo_release_property(AGENT_DOME_STATE_PROPERTY);
	indigo_release_property(AGENT_MOUNT_FEATURES_PROPERTY);
	indigo_release_property(AGENT_DOME_FEATURES_PROPERTY);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->mutex);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_filter_device_detach(device);
}

// -------------------------------------------------------------------------------- INDIGO agent client implementation

static void refresh_capabilities(indigo_client *client, indigo_device *device, indigo_property *property) {
	struct {
		const char *property_name;
		const char *item_name;
		int feature;
	} sources[] = {
		{ MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_SLEW_ITEM_NAME, 0 },
		{ MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_TRACK_ITEM_NAME, 0 },
		{ MOUNT_ON_COORDINATES_SET_PROPERTY_NAME, MOUNT_ON_COORDINATES_SET_SYNC_ITEM_NAME, 1 },
		{ MOUNT_PARK_PROPERTY_NAME, NULL, 2 },
		{ MOUNT_HOME_PROPERTY_NAME, NULL, 3 },
		{ MOUNT_TRACKING_PROPERTY_NAME, NULL, 4 },
		{ DOME_ON_COORDINATES_SET_PROPERTY_NAME, DOME_ON_COORDINATES_SET_GOTO_ITEM_NAME, 5 },
		{ DOME_HORIZONTAL_COORDINATES_PROPERTY_NAME, NULL, 5 },
		{ DOME_ON_COORDINATES_SET_PROPERTY_NAME, DOME_ON_COORDINATES_SET_SYNC_ITEM_NAME, 6 },
		{ DOME_PARK_PROPERTY_NAME, NULL, 7 },
		{ DOME_SHUTTER_PROPERTY_NAME, NULL, 8 }
	};
	bool relevant = false;
	for (int i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
		relevant |= !strcmp(property->name, sources[i].property_name);
	}
	if (!relevant) {
		return;
	}
	bool available[9] = { false };
	for (int i = 0; i < INDIGO_FILTER_MAX_CACHED_PROPERTIES; i++) {
		indigo_property *cached = FILTER_CLIENT_CONTEXT->agent_property_cache[i];
		// The filter clears the source before announcing deletion of its agent clone.
		if (!cached || !FILTER_CLIENT_CONTEXT->device_property_cache[i]) {
			continue;
		}
		for (int j = 0; j < sizeof(sources) / sizeof(sources[0]); j++) {
			if (!strcmp(cached->name, sources[j].property_name)) {
				if (sources[j].item_name == NULL) {
					available[sources[j].feature] = true;
				} else {
					for (int k = 0; k < cached->count; k++) {
						available[sources[j].feature] |= !strcmp(cached->items[k].name, sources[j].item_name);
					}
				}
			}
		}
	}
	indigo_property *features[] = { AGENT_MOUNT_FEATURES_PROPERTY, AGENT_DOME_FEATURES_PROPERTY };
	int offset = 0;
	for (int i = 0; i < 2; i++) {
		bool changed = false;
		for (int j = 0; j < features[i]->count; j++, offset++) {
			changed |= features[i]->items[j].sw.value != available[offset];
			features[i]->items[j].sw.value = available[offset];
		}
		if (changed) {
			indigo_update_property(device, features[i], NULL);
		}
	}
}

static indigo_result agent_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device) {
		if (!strcmp(property->name, MOUNT_ALIGNMENT_SELECT_POINTS_PROPERTY_NAME)) {
			if (property->count > 0) {
				indigo_send_message(FILTER_CLIENT_CONTEXT->device, BUSY_PROPERTY, "There are active saved alignment points. Make sure you want to use them.");
			}
		} else if (strcmp(property->name, MOUNT_ON_COORDINATES_SET_PROPERTY_NAME) && strcmp(property->name, DOME_ON_COORDINATES_SET_PROPERTY_NAME) && strcmp(property->name, DOME_HORIZONTAL_COORDINATES_PROPERTY_NAME)) {
			snoop_changes(client, device, property);
		}
		refresh_capabilities(client, device, property);
	} else {
		char *related_imager_agent_name = indigo_filter_first_related_agent(FILTER_CLIENT_CONTEXT->device, "Imager Agent");
		if (related_imager_agent_name && !strcmp(property->device, related_imager_agent_name)) {
			if (!strcmp(property->name, CCD_SET_FITS_HEADER_PROPERTY_NAME)) {
				handle_site_change(FILTER_CLIENT_CONTEXT->device);
			}
		} else {
			char *related_guider_agent_name = indigo_filter_first_related_agent(FILTER_CLIENT_CONTEXT->device, "Guider Agent");
			if (related_guider_agent_name && !strcmp(property->device, related_guider_agent_name)) {
				if (!strcmp(property->name, AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY_NAME)) {
					handle_mount_change(FILTER_CLIENT_CONTEXT->device);
				}
			}
		}
	}
	return indigo_filter_define_property(client, device, property, message);
}

static indigo_result agent_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device) {
		snoop_changes(client, device, property);
	}
	return indigo_filter_update_property(client, device, property, message);
}

static indigo_result agent_delete_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device) {
		refresh_capabilities(client, device, property);
	}
	return indigo_filter_delete_property(client, device, property, message);
}

// -------------------------------------------------------------------------------- Initialization

static mount_agent_private_data *private_data = NULL;

static indigo_device *agent_device = NULL;
static indigo_client *agent_client = NULL;

indigo_result indigo_agent_mount(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device agent_device_template = INDIGO_DEVICE_INITIALIZER(
		MOUNT_AGENT_NAME,
		agent_device_attach,
		agent_enumerate_properties,
		agent_change_property_or_restore,
		NULL,
		agent_device_detach
	);

	static indigo_client agent_client_template = {
		MOUNT_AGENT_NAME, false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL,
		indigo_filter_client_attach,
		agent_define_property,
		agent_update_property,
		agent_delete_property,
		NULL,
		indigo_filter_client_detach
	};

	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

	SET_DRIVER_INFO(info, MOUNT_AGENT_NAME, __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch(action) {
		case INDIGO_DRIVER_INIT:
			last_action = action;
			private_data = indigo_safe_malloc(sizeof(mount_agent_private_data));
			agent_device = indigo_safe_malloc_copy(sizeof(indigo_device), &agent_device_template);
			agent_device->private_data = private_data;
			indigo_attach_device(agent_device);
			agent_client = indigo_safe_malloc_copy(sizeof(indigo_client), &agent_client_template);
			agent_client->client_context = agent_device->device_context;
			indigo_attach_client(agent_client);
			break;

		case INDIGO_DRIVER_SHUTDOWN:
			last_action = action;
			if (agent_device != NULL && agent_client != NULL) {
				indigo_device *device = agent_device;
				if (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
					indigo_change_switch_property_1(agent_client, device->name, AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
				}
				// Keep the client alive until the aborted handler has finished.
				indigo_cancel_pending_handlers(device);
			}
			if (agent_client != NULL) {
				indigo_detach_client(agent_client);
				free(agent_client);
				agent_client = NULL;
			}
			if (agent_device != NULL) {
				indigo_detach_device(agent_device);
				free(agent_device);
				agent_device = NULL;
			}
			if (private_data != NULL) {
				free(private_data);
				private_data = NULL;
			}
			break;

		case INDIGO_DRIVER_INFO:
			break;
	}
	return INDIGO_OK;
}
