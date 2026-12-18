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
 \file alpaca_common.c
 */

#include <indigo/indigo_driver.h>

#include "indigo_alpaca_common.h"

bool get_bayer_RGGB_offsets(const char *pattern, int *x_offset, int *y_offset) {
	if (pattern == NULL) {
		return false;
	}

	// ASCOM Alpaca uses BUTTOM-UP orientation therefore Y offsets are mirorred.
	// RGGB should have X=0, Y=0 but it is X=0, Y=1 in ASCOM Alpaca.
	if (!strcasecmp(pattern, "RGGB")) {
		if (x_offset) *x_offset = 0;
		if (y_offset) *y_offset = 1;
	} else if (!strcasecmp(pattern, "GRBG")) {
		if (x_offset) *x_offset = 1;
		if (y_offset) *y_offset = 1;
	} else if (!strcasecmp(pattern, "GBRG")) {
		if (x_offset) *x_offset = 0;
		if (y_offset) *y_offset = 0;
	} else if (!strcasecmp(pattern, "BGGR")) {
		if (x_offset) *x_offset = 1;
		if (y_offset) *y_offset = 0;
	} else {
		return false;
	}

	return true;
}

char *indigo_alpaca_error_string(int code) {
	switch (code) {
		case indigo_alpaca_error_OK:
			return "";
		case indigo_alpaca_error_NotImplemented:
			return "Property or method not implemented";
		case indigo_alpaca_error_InvalidValue:
			return "Invalid value";
		case indigo_alpaca_error_ValueNotSet:
			return "Value not set";
		case indigo_alpaca_error_NotConnected:
			return "Not connected";
		case indigo_alpaca_error_InvalidWhileParked:
			return "Invalid while parked";
		case indigo_alpaca_error_InvalidWhileSlaved:
			return "Invalid while slaved";
		case indigo_alpaca_error_InvalidOperation:
			return "Invalid operation";
		case indigo_alpaca_error_ActionNotImplemented:
			return "Action not implemented";
		case indigo_alpaca_error_UnspecifiedError:
			return "Unspecified error";
		default:
			return "Unknown code";
	}
}

static void connect_guider_handler(indigo_device *device, void *data) {
	indigo_change_switch_property_1(indigo_agent_alpaca_client, (char *)data, CONNECTION_PROPERTY_NAME, CONNECTION_CONNECTED_ITEM_NAME, true);
	free(data);
}

// The guider follows a connection of its mount requested by an Alpaca client (alpaca_set_connected()). A driver may attach the guider only
// while the mount connects (system_alpaca does), so the guider is connected when it pairs with such a mount and when such a mount becomes
// connected. A mount connected by anybody else leaves the guider alone, the Guider Agent can select only a guider that is not connected. The
// request is sent from a timer, not from the bus callback, and carries the name, because the record may be gone by then.
void indigo_alpaca_connect_paired_guider(indigo_alpaca_device *mount, indigo_alpaca_device *guider) {
	if (mount->connection_requested && mount->connected && !guider->connected && !guider->connection_busy) {
		guider->connection_failed = false;
		indigo_set_timer_with_data(indigo_agent_alpaca_device, 0, connect_guider_handler, NULL, indigo_safe_malloc_copy(strlen(guider->indigo_device) + 1, guider->indigo_device));
	}
}

void indigo_alpaca_update_property(indigo_alpaca_device *alpaca_device, indigo_property *property) {
	if (!strcmp(property->name, CONNECTION_PROPERTY_NAME)) {
		alpaca_device->connection_failed = property->state == INDIGO_ALERT_STATE;
		alpaca_device->connection_busy = property->state == INDIGO_BUSY_STATE;
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, CONNECTION_CONNECTED_ITEM_NAME)) {
					alpaca_device->connected = item->sw.value;
					break;
				}
				if (!strcmp(item->name, CONNECTION_DISCONNECTED_ITEM_NAME)) {
					alpaca_device->connected = !item->sw.value;
					break;
				}
			}
		} else {
			alpaca_device->connected = false;
		}
		if (!alpaca_device->connected && !alpaca_device->connection_busy) {
			alpaca_device->connection_requested = false;
		}
		if (alpaca_device->guider_device != NULL && IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_MOUNT)) {
			indigo_alpaca_connect_paired_guider(alpaca_device, alpaca_device->guider_device);
		}
	} else if (!strcmp(property->name, UTC_TIME_PROPERTY_NAME)) {
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, UTC_TIME_ITEM_NAME)) {
					pthread_mutex_lock(&alpaca_device->mutex);
					strncpy(alpaca_device->utcdate, item->text.value, sizeof(alpaca_device->utcdate));
					pthread_mutex_unlock(&alpaca_device->mutex);
				}
			}
		}
	} else if (!strcmp(property->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME)) {
		alpaca_device->geographic_coordinates_busy = property->state == INDIGO_BUSY_STATE;
		alpaca_device->geographic_coordinates_failed = property->state == INDIGO_ALERT_STATE;
		if (property->state == INDIGO_OK_STATE) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME)) {
					alpaca_device->longitude = item->number.value <= 180 ? item->number.value : item->number.value - 360;
				} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME)) {
					alpaca_device->latitude = item->number.value;
				} else if (!strcmp(item->name, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME)) {
					alpaca_device->elevation = item->number.value;
				}
			}
		}
	} else if (!strncmp(property->name, "CCD_", 4)) {
		indigo_alpaca_ccd_update_property(alpaca_device, property);
	} else if (!strncmp(property->name, "WHEEL_", 6)) {
		indigo_alpaca_wheel_update_property(alpaca_device, property);
	} else if (!strncmp(property->name, "FOCUSER_", 8)) {
		indigo_alpaca_focuser_update_property(alpaca_device, property);
	} else if (!strncmp(property->name, "ROTATOR_", 8)) {
		indigo_alpaca_rotator_update_property(alpaca_device, property);
	} else if (!strncmp(property->name, "MOUNT_", 6)) {
		indigo_alpaca_mount_update_property(alpaca_device, property);
	} else if (!strncmp(property->name, "GUIDER_", 7)) {
		indigo_alpaca_guider_update_property(alpaca_device, property);
	} else if (!strncmp(property->name, "DOME_", 5)) {
		indigo_alpaca_dome_update_property(alpaca_device, property);
	} else if (!strncmp(property->name, "AUX_", 4) || !strcmp(property->name, "X_ALPACA_SWITCH_VALUES")) {
		indigo_alpaca_lightbox_update_property(alpaca_device, property);
		indigo_alpaca_switch_update_property(alpaca_device, property);
	} // TBD other device types
}

indigo_alpaca_error indigo_alpaca_wait_for_bool(bool *reference, bool value, int timeout) {
	for (int i = 0; i < timeout; i++) {
		if (*reference == value) {
			return indigo_alpaca_error_OK;
		}
		indigo_usleep(500000);
	}
	return indigo_alpaca_error_ValueNotSet;
}

indigo_alpaca_error indigo_alpaca_wait_for_int32(int *reference, int value, int timeout) {
	for (int i = 0; i < timeout; i++) {
		if (*reference == value) {
			return indigo_alpaca_error_OK;
		}
		indigo_usleep(500000);
	}
	return indigo_alpaca_error_ValueNotSet;
}

indigo_alpaca_error indigo_alpaca_wait_for_double(double *reference, double value, int timeout) {
	for (int i = 0; i < timeout; i++) {
		if (*reference == value) {
			return indigo_alpaca_error_OK;
		}
		indigo_usleep(500000);
	}
	return indigo_alpaca_error_ValueNotSet;
}

static indigo_alpaca_error alpaca_get_name(indigo_alpaca_device *device, int version, char *value) {
	pthread_mutex_lock(&device->mutex);
	INDIGO_COPY_NAME(value, device->device_name);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_description(indigo_alpaca_device *device, int version, char *value) {
	pthread_mutex_lock(&device->mutex);
	INDIGO_COPY_NAME(value, device->indigo_device);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_driverinfo(indigo_alpaca_device *device, int version, char *value) {
	pthread_mutex_lock(&device->mutex);
	INDIGO_COPY_VALUE(value, device->driver_info);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_driverversion(indigo_alpaca_device *device, int version, char *value) {
	pthread_mutex_lock(&device->mutex);
	INDIGO_COPY_VALUE(value, device->driver_version);
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_connected(indigo_alpaca_device *device, int version, bool *value) {
	*value = device->connected;
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_utcdate(indigo_alpaca_device *device, int version, char *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (*device->utcdate == 0) {
		indigo_timetoisogm(time(NULL), device->utcdate, sizeof(device->utcdate));
	}
	// Alpaca requires ISO 8601 UTC date with explicit 'Z' suffix
	strcpy(value, device->utcdate);
	if (*value && value[strlen(value) - 1] != 'Z') {
		strcat(value, "Z");
	}
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_latitude(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->latitude;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_longitude(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->longitude;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error alpaca_get_elevation(indigo_alpaca_device *device, int version, double *value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	*value = device->elevation;
	pthread_mutex_unlock(&device->mutex);
	return indigo_alpaca_error_OK;
}

static indigo_alpaca_error wait_for_connection(indigo_alpaca_device *device, bool value) {
	// BUSY CONNECTION already reads as disconnected, the change is complete only when it settles
	for (int i = 0; i < 300; i++) {
		if (device->connected == value && !device->connection_busy) {
			return indigo_alpaca_error_OK;
		}
		if (device->connection_failed) {
			return indigo_alpaca_error_UnspecifiedError;
		}
		indigo_usleep(50000);
	}
	return indigo_alpaca_error_UnspecifiedError;
}

static indigo_alpaca_error alpaca_set_connected(indigo_alpaca_device *device, int version, bool value) {
	pthread_mutex_lock(&device->mutex);
	device->connection_failed = false;
	device->connection_requested = value;
	indigo_change_switch_property_1(indigo_agent_alpaca_client, device->indigo_device, CONNECTION_PROPERTY_NAME, value ? CONNECTION_CONNECTED_ITEM_NAME : CONNECTION_DISCONNECTED_ITEM_NAME, true);
	// guider of a mount is part of the Telescope device and follows its connection
	indigo_alpaca_device *guider = device->guider_device;
	if (guider) {
		guider->connection_failed = false;
		indigo_change_switch_property_1(indigo_agent_alpaca_client, guider->indigo_device, CONNECTION_PROPERTY_NAME, value ? CONNECTION_CONNECTED_ITEM_NAME : CONNECTION_DISCONNECTED_ITEM_NAME, true);
	}
	pthread_mutex_unlock(&device->mutex);
	indigo_alpaca_error result = wait_for_connection(device, value);
	if (result == indigo_alpaca_error_OK && guider == NULL && value) {
		// a guider attached while the mount connected is connected by indigo_alpaca_connect_paired_guider()
		pthread_mutex_lock(&device->mutex);
		guider = device->guider_device;
		pthread_mutex_unlock(&device->mutex);
	}
	if (result == indigo_alpaca_error_OK && guider) {
		result = wait_for_connection(guider, value);
	}
	return result;
}

// a site change is complete only when the driver has processed it, a serial mount answers after the request returns
static indigo_alpaca_error wait_for_geographic_coordinates(indigo_alpaca_device *device) {
	for (int i = 0; i < 100; i++) {
		if (!device->geographic_coordinates_busy) {
			return device->geographic_coordinates_failed ? indigo_alpaca_error_ValueNotSet : indigo_alpaca_error_OK;
		}
		indigo_usleep(100000);
	}
	return indigo_alpaca_error_ValueNotSet;
}

static indigo_alpaca_error alpaca_set_latitude(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (value < -90 || value > 90) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	device->geographic_coordinates_busy = true;
	indigo_change_number_property_1(indigo_agent_alpaca_client, device->indigo_device, GEOGRAPHIC_COORDINATES_PROPERTY_NAME, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME, value);
	pthread_mutex_unlock(&device->mutex);
	return wait_for_geographic_coordinates(device);
}

static indigo_alpaca_error alpaca_set_longitude(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (value < -180 || value > 180) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	if (value < 0) {
		value += 360;
	}
	device->geographic_coordinates_busy = true;
	indigo_change_number_property_1(indigo_agent_alpaca_client, device->indigo_device, GEOGRAPHIC_COORDINATES_PROPERTY_NAME, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME, value);
	pthread_mutex_unlock(&device->mutex);
	return wait_for_geographic_coordinates(device);
}

static indigo_alpaca_error alpaca_set_elevation(indigo_alpaca_device *device, int version, double value) {
	pthread_mutex_lock(&device->mutex);
	if (!device->connected) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_NotConnected;
	}
	if (value < -300 || value > 10000) {
		pthread_mutex_unlock(&device->mutex);
		return indigo_alpaca_error_InvalidValue;
	}
	device->geographic_coordinates_busy = true;
	indigo_change_number_property_1(indigo_agent_alpaca_client, device->indigo_device, GEOGRAPHIC_COORDINATES_PROPERTY_NAME, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME, value);
	pthread_mutex_unlock(&device->mutex);
	return wait_for_geographic_coordinates(device);
}


long indigo_alpaca_append_error(char *buffer, long buffer_length, indigo_alpaca_error result) {
	return snprintf(buffer, buffer_length, "\"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", result, indigo_alpaca_error_string(result));
}

long indigo_alpaca_append_value_bool(char *buffer, long buffer_length, bool value, indigo_alpaca_error result) {
	return snprintf(buffer, buffer_length, "\"Value\": %s, \"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", value ? "true" : "false", result, indigo_alpaca_error_string(result));
}

long indigo_alpaca_append_value_int(char *buffer, long buffer_length, int value, indigo_alpaca_error result) {
	return snprintf(buffer, buffer_length, "\"Value\": %d, \"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", value, result, indigo_alpaca_error_string(result));
}

// A client reads back the exact value it wrote (ConformU RightAscensionRate 0.0033333333333333335), so the value is written with
// the shortest of 15 or 17 significant digits that parses back to the same double; "%f" kept only 6 decimals.
long indigo_alpaca_append_value_double(char *buffer, long buffer_length, double value, indigo_alpaca_error result) {
	char number[32];
	snprintf(number, sizeof(number), "%.15g", value);
	if (strtod(number, NULL) != value) {
		snprintf(number, sizeof(number), "%.17g", value);
	}
	return snprintf(buffer, buffer_length, "\"Value\": %s, \"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", number, result, indigo_alpaca_error_string(result));
}

long indigo_alpaca_append_value_string(char *buffer, long buffer_length, char *value, indigo_alpaca_error result) {
	if (value) {
		return snprintf(buffer, buffer_length, "\"Value\": \"%s\", \"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", value, result, indigo_alpaca_error_string(result));
	} else {
		return snprintf(buffer, buffer_length, "\"Value\": \"\", \"ErrorNumber\": %d, \"ErrorMessage\": \"%s\"", result, indigo_alpaca_error_string(result));
	}
}

long indigo_alpaca_get_command(indigo_alpaca_device *alpaca_device, int version, char *command, int id, char *buffer, long buffer_length) {
	if (!strcmp(command, "name")) {
		char value[INDIGO_NAME_SIZE] = {0};
		indigo_alpaca_error result = alpaca_get_name(alpaca_device, version, value);
		return indigo_alpaca_append_value_string(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "description")) {
		char value[INDIGO_NAME_SIZE] = {0};
		indigo_alpaca_error result = alpaca_get_description(alpaca_device, version, value);
		return indigo_alpaca_append_value_string(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "driverinfo")) {
		char value[INDIGO_VALUE_SIZE] = {0};
		indigo_alpaca_error result = alpaca_get_driverinfo(alpaca_device, version, value);
		return indigo_alpaca_append_value_string(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "driverversion")) {
		char value[INDIGO_VALUE_SIZE] = {0};
		indigo_alpaca_error result = alpaca_get_driverversion(alpaca_device, version, value);
		return indigo_alpaca_append_value_string(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "connected")) {
		bool value = false;
		indigo_alpaca_error result = alpaca_get_connected(alpaca_device, version, &value);
		return indigo_alpaca_append_value_bool(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "utcdate")) {
		char value[80] = { 0 };
		indigo_alpaca_error result = alpaca_get_utcdate(alpaca_device, version, value);
		return indigo_alpaca_append_value_string(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "sitelatitude")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_latitude(alpaca_device, version, &value);
		return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "sitelongitude")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_longitude(alpaca_device, version, &value);
		return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	if (!strcmp(command, "siteelevation")) {
		double value = 0;
		indigo_alpaca_error result = alpaca_get_elevation(alpaca_device, version, &value);
		return indigo_alpaca_append_value_double(buffer, buffer_length, value, result);
	}
	long result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_CCD) &&
		(result = indigo_alpaca_ccd_get_command(alpaca_device, version, command, buffer, buffer_length))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_WHEEL) &&
		(result = indigo_alpaca_wheel_get_command(alpaca_device, version, command, buffer, buffer_length))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_FOCUSER) &&
		(result = indigo_alpaca_focuser_get_command(alpaca_device, version, command, buffer, buffer_length))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_ROTATOR) &&
		(result = indigo_alpaca_rotator_get_command(alpaca_device, version, command, buffer, buffer_length))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_MOUNT) &&
		(result = indigo_alpaca_mount_get_command(alpaca_device, version, command, buffer, buffer_length))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_GUIDER) &&
		(result = indigo_alpaca_guider_get_command(alpaca_device, version, command, buffer, buffer_length))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_DOME) &&
		(result = indigo_alpaca_dome_get_command(alpaca_device, version, command, buffer, buffer_length))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_AUX_LIGHTBOX) &&
		(result = indigo_alpaca_lightbox_get_command(alpaca_device, version, command, buffer, buffer_length))
	) return result;
	if (
		(IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_AUX_POWERBOX) || IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_AUX_GPIO)) &&
		(result = indigo_alpaca_switch_get_command(alpaca_device, version, command, id, buffer, buffer_length))
	) return result;
	// TBD other device types
	return 0;
}

long indigo_alpaca_set_command(indigo_alpaca_device *alpaca_device, int version, char *command, char *buffer, long buffer_length, char *param_1, char *param_2) {
	if (!strcmp(command, "connected")) {
		bool value = !strcasecmp(param_1, "Connected=true");
		indigo_alpaca_error result = alpaca_set_connected(alpaca_device, version, value);
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "sitelatitude")) {
		double value;
		indigo_alpaca_error result;
		if (sscanf(param_1, "SiteLatitude=%lf", &value) == 1) {
			result = alpaca_set_latitude(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "sitelongitude")) {
		double value;
		indigo_alpaca_error result;
		if (sscanf(param_1, "SiteLongitude=%lf", &value) == 1) {
			result = alpaca_set_longitude(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	if (!strcmp(command, "siteelevation")) {
		double value;
		indigo_alpaca_error result;
		if (sscanf(param_1, "SiteElevation=%lf", &value) == 1) {
			result = alpaca_set_elevation(alpaca_device, version, value);
		} else {
			result = indigo_alpaca_error_InvalidValue;
		}
		return indigo_alpaca_append_error(buffer, buffer_length, result);
	}
	long result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_CCD) &&
		(result = indigo_alpaca_ccd_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_WHEEL) &&
		(result = indigo_alpaca_wheel_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_FOCUSER) &&
		(result = indigo_alpaca_focuser_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_ROTATOR) &&
		(result = indigo_alpaca_rotator_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_MOUNT) &&
		(result = indigo_alpaca_mount_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_GUIDER) &&
		(result = indigo_alpaca_guider_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_DOME) &&
		(result = indigo_alpaca_dome_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	if (
		IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_AUX_LIGHTBOX) &&
		(result = indigo_alpaca_lightbox_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	if (
		(IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_AUX_POWERBOX) || IS_DEVICE_TYPE(alpaca_device, INDIGO_INTERFACE_AUX_GPIO)) &&
		(result = indigo_alpaca_switch_set_command(alpaca_device, version, command, buffer, buffer_length, param_1, param_2))
	) return result;
	return 0;
}
