// Copyright (c) 2022-2026 Rumen G. Bogdanovski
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
// 2.0 by Rumen G. Bogdanovski <rumenastro@gmail.com>
// 3.0 refactoring by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO ZWO AM driver
 \file indigo_mount_asi.c
 */

#define DRIVER_VERSION 0x03000024
#define DRIVER_NAME	"indigo_mount_asi"

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include <ctype.h>

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_uni_io.h>
#include <indigo/indigo_align.h>

#include "indigo_mount_asi.h"

#define PRIVATE_DATA                    ((asi_private_data *)device->private_data)

#define MOUNT_MODE_PROPERTY             (PRIVATE_DATA->x_mode_property)
#define EQUATORIAL_ITEM                 (MOUNT_MODE_PROPERTY->items+0)
#define ALTAZ_MODE_ITEM                 (MOUNT_MODE_PROPERTY->items+1)

#define MOUNT_MODE_PROPERTY_NAME        "X_MOUNT_MODE"
#define EQUATORIAL_ITEM_NAME            "EQUATORIAL"
#define ALTAZ_MODE_ITEM_NAME            "ALTAZ"

#define ZWO_BUZZER_PROPERTY             (PRIVATE_DATA->x_buzzer_property)
#define ZWO_BUZZER_OFF_ITEM             (ZWO_BUZZER_PROPERTY->items+0)
#define ZWO_BUZZER_LOW_ITEM             (ZWO_BUZZER_PROPERTY->items+1)
#define ZWO_BUZZER_HIGH_ITEM            (ZWO_BUZZER_PROPERTY->items+2)

#define ZWO_BUZZER_PROPERTY_NAME        "X_BUZZER"
#define ZWO_BUZZER_OFF_ITEM_NAME        "OFF"
#define ZWO_BUZZER_LOW_ITEM_NAME        "LOW"
#define ZWO_BUZZER_HIGH_ITEM_NAME       "HIGH"

#define ZWO_MERIDIAN_PROPERTY           (PRIVATE_DATA->x_meridian_property)
#define ZWO_MERIDIAN_AUTO_FLIP_ITEM     (ZWO_MERIDIAN_PROPERTY->items+0)
#define ZWO_MERIDIAN_TRACK_PASSED_ITEM  (ZWO_MERIDIAN_PROPERTY->items+1)

#define ZWO_MERIDIAN_PROPERTY_NAME           "X_MERIDIAN"
#define ZWO_MERIDIAN_AUTO_FLIP_ITEM_NAME     "AUTO_FLIP_AT_LIMIT"
#define ZWO_MERIDIAN_TRACK_PASSED_ITEM_NAME  "TRACK_PASSED_MERIDIAN"

#define ZWO_MERIDIAN_LIMIT_PROPERTY     (PRIVATE_DATA->x_meridian_limit_property)
#define ZWO_MERIDIAN_LIMIT_ITEM         (ZWO_MERIDIAN_LIMIT_PROPERTY->items+0)

#define ZWO_MERIDIAN_LIMIT_PROPERTY_NAME   "X_MERIDIAN_LIMIT"
#define ZWO_MERIDIAN_LIMIT_ITEM_NAME       "LIMIT"

#define ZWO_MAX_SLEW_SPEED_PROPERTY           (PRIVATE_DATA->x_max_slew_speed_property)
#define ZWO_MAX_SLEW_SPEED_LOW_ITEM           (ZWO_MAX_SLEW_SPEED_PROPERTY->items+0)
#define ZWO_MAX_SLEW_SPEED_HIGH_ITEM          (ZWO_MAX_SLEW_SPEED_PROPERTY->items+1)

#define ZWO_MAX_SLEW_SPEED_PROPERTY_NAME      "X_MAX_SLEW_SPEED"
#define ZWO_MAX_SLEW_SPEED_LOW_ITEM_NAME      "LOW"
#define ZWO_MAX_SLEW_SPEED_HIGH_ITEM_NAME     "HIGH"

// a parked or parking mount refuses motion, tracking and home
#define ASI_PARKED                            (!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value)

// a park stage that has not started to move within this time is given up
#define ZWO_PARK_START_TIMEOUT                5.0

typedef struct {
	indigo_uni_handle *handle;
	int device_count;
	char lastMotionNS, lastMotionWE, lastSlewRate, lastTrackRate;
	double lastRA, lastDec;
	bool motioned;
	char lastUTC[INDIGO_VALUE_SIZE];
	char product[64];
	uint32_t firmware;
	indigo_property *x_mode_property;
	indigo_property *x_buzzer_property;
	indigo_property *x_max_slew_speed_property;
	indigo_property *x_meridian_property;
	indigo_property *x_meridian_limit_property;
	bool home_changed;
	bool tracking_changed;
	bool tracking_rate_changed;
	bool focus_aborted;
	int prev_tracking_rate;
	bool prev_home_state;
	int prev_tracking_error;
	// park: the state :Gps# reports, 1 while the home slew that precedes :hP# runs and 2 once :hP#
	// is sent, whether the slew of the stage was seen and when a stage that never started is given up
	bool parked, parking;
	int park_stage;
	bool park_moved;
	double park_deadline;
	// a TRACK goto is under way: tracking is started when it ends if the mount does not track
	bool goto_track;
	// the state a pending MOUNT_TRACKING request asks for, the position poll may change the items meanwhile
	bool tracking_request;
} asi_private_data;

// e1 to e13 of the ZWO protocol
static char *asi_error_string(unsigned int code) {
	const char *error_string[] = {
		"",
		"Prameters out of range",
		"Format error",
		"Mount not initialized",
		"Mount is moving",
		"Target is below horizon",
		"Target is below the altitude limit",
		"Time and location are not set",
		"Warning: Meridian reached, tracking stopeed",
		"Target is on the other side of the meridian",
		"Altitude inverted",
		"Sync near the pole refused",
		"Sync too far from the current position",
		"Target is above the altitude limit"
	};
	if (code > 13) code = 0;
	return (char *)error_string[code];
}

static int asi_error_code(char *response) {
	int error_code = 0;
	int parsed = sscanf(response, "e%d", &error_code);
	if (parsed == 1) return error_code;
	return 0;
}

static bool asi_command(indigo_device *device, const char *command, char *response, int max, float sleep);

static bool asi_open(indigo_device *device, const char **error_message) {
	char *name = DEVICE_PORT_ITEM->text.value;
	if (!indigo_uni_is_url(name, "asi")) {
		PRIVATE_DATA->handle = indigo_uni_open_serial2(name, INDIGO_LOG_DEBUG, error_message);
	} else {
		PRIVATE_DATA->handle = indigo_uni_open_url(name, 4030, INDIGO_TCP_HANDLE, INDIGO_LOG_DEBUG);
	}
	if (PRIVATE_DATA->handle != NULL) {
		if (PRIVATE_DATA->handle->type == INDIGO_TCP_HANDLE) {
			indigo_uni_set_socket_nodelay_option(PRIVATE_DATA->handle);
		}
		INDIGO_DRIVER_LOG(DRIVER_NAME, "Connected to %s", name);
		indigo_uni_discard(PRIVATE_DATA->handle);
		return true;
	} else {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to connect to %s", name);
		return false;
	}
}

static void asi_close(indigo_device *device);
static void mount_connect_callback(indigo_device *device);
static void guider_connect_callback(indigo_device *device);

// Runs the regular disconnection of a device that shared the lost port and then publishes ALERT for the loss.
static void asi_connection_lost(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
	if (atoi(INFO_DEVICE_INTERFACE_ITEM->text.value) & INDIGO_INTERFACE_MOUNT) {
		mount_connect_callback(device);
	} else {
		guider_connect_callback(device);
	}
	CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
	indigo_update_property(device, CONNECTION_PROPERTY, "Connection to %s lost", MASTER_DEVICE_CONTEXT->device_port_property->items[0].text.value);
}

// The connection is lost (indigo_uni_is_connection_lost(): a serial device that is gone, an error left on the port, a
// connection reset or closed by the mount): every connected device sharing the closed port, the mount and the guider,
// disconnects with ALERT. A missing or garbled reply is not a loss.
static void asi_port_lost(indigo_device *device) {
	indigo_device *master = device->master_device;
	indigo_device *slaves[8];
	int count = indigo_query_slave_devices(master, slaves, 7);
	indigo_execute_handler(master, asi_connection_lost);
	for (int i = 0; i < count; i++) {
		indigo_execute_handler(slaves[i], asi_connection_lost);
	}
}

// checked before every command and after a failed one
static bool asi_port_valid(indigo_device *device) {
	if (PRIVATE_DATA->handle == NULL) {
		return false;
	}
	if (indigo_uni_is_connection_lost(PRIVATE_DATA->handle)) {
		asi_close(device->master_device);
		asi_port_lost(device);
		return false;
	}
	return true;
}

static bool asi_command(indigo_device *device, const char *command, char *response, int max, float timeout) {
	if (!asi_port_valid(device)) {
		return false;
	}
	if (indigo_uni_discard(PRIVATE_DATA->handle) >= 0) {
		if (indigo_uni_write(PRIVATE_DATA->handle, command, (long)strlen(command)) > 0) {
			timeout = timeout > 0 ? timeout : 3;
			if (response == NULL) {
				return true;
			} else if (indigo_uni_read_section2(PRIVATE_DATA->handle, response, max, "#", "#", INDIGO_DELAY(timeout), INDIGO_DELAY(0.1)) >= 0) {
				indigo_usleep(50000);
				return true;
			}
		}
	}
	// a failed write or read may have lost the port, a missing reply has not
	asi_port_valid(device);
	return false;
}

static void asi_close(indigo_device *device) {
	if (PRIVATE_DATA->handle != NULL) {
		indigo_uni_close(&PRIVATE_DATA->handle);
		INDIGO_DRIVER_LOG(DRIVER_NAME, "Disconnected from %s", DEVICE_PORT_ITEM->text.value);
	}
	PRIVATE_DATA->device_count = 0;
}

// ---------------------------------------------------------------------  mount commands

static bool asi_set_utc(indigo_device *device, time_t *secs, int utc_offset) {
	char command[128], response[128];
	time_t seconds = *secs + utc_offset * 3600;
	struct tm tm;
	indigo_gmtime(&seconds, &tm);
	sprintf(command, ":SC%02d/%02d/%02d#", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100);
	bool result = asi_command(device, command, response, 1, 0);
	if (!result || *response != '1') {
		return false;
	} else {
		sprintf(command, ":SG%+03d#", -utc_offset);
		if (!asi_command(device, command, response, 1, 0) || *response != '1') {
			return false;
		} else {
			sprintf(command, ":SL%02d:%02d:%02d#", tm.tm_hour, tm.tm_min, tm.tm_sec);
			if (!asi_command(device, command, response, 1, 0) || *response != '1') {
				return false;
			} else {
				return true;
			}
		}
	}
}

static bool asi_get_utc(indigo_device *device, time_t *secs, int *utc_offset) {
	struct tm tm;
	char response[128];
	memset(&tm, 0, sizeof(tm));
	char separator[2];
	if (asi_command(device, ":GC#", response, sizeof(response) - 1, 0) && sscanf(response, "%d%c%d%c%d", &tm.tm_mon, separator, &tm.tm_mday, separator, &tm.tm_year) == 5) {
		if (asi_command(device, ":GL#", response, sizeof(response) - 1, 0) && sscanf(response, "%d%c%d%c%d", &tm.tm_hour, separator, &tm.tm_min, separator, &tm.tm_sec) == 5) {
			tm.tm_year += 100; // TODO: To be fixed in year 2100 :)
			tm.tm_mon -= 1;
			if (asi_command(device, ":GG#", response, sizeof(response) - 1, 0)) {
				*utc_offset = -atoi(response);
				*secs = indigo_timegm(&tm) - *utc_offset * 3600;
				return true;
			}
		}
	}
	return false;
}

static bool asi_get_sidereal_time(indigo_device *device, double *siderial_time) {
	int h, m, s;
	char response[128];

	if (asi_command(device, ":GS#", response, sizeof(response) - 1, 0) && (sscanf(response, "%d:%d:%d", &h, &m, &s) == 3)) {
		*siderial_time = (double)h + m/60.0 + s/3600.0;
		return true;
	} else {
		return false;
	}
}

static void asi_get_site(indigo_device *device, double *latitude, double *longitude) {
	char response[128];
	if (asi_command(device, ":Gt#", response, sizeof(response) - 1, 0)) {
		*latitude = indigo_stod(response);
	}
	// LX200 protocol returns negative longitude for the east
	if (asi_command(device, ":Gg#", response, sizeof(response) - 1, 0)) {
		*longitude = indigo_stod(response);
		if (*longitude < 0) {
			*longitude += 360;
		}
		*longitude = 360 - *longitude;
	}
}

static bool asi_set_site(indigo_device *device, double latitude, double longitude) {
	char sexagesimal[128];
	char command[128], response[128];
	sprintf(command, ":St%s#", indigo_dtos_r(latitude, "%+03d*%02d", sexagesimal, sizeof(sexagesimal)));
	if (!asi_command(device, command, response, 1, 0) || *response != '1') {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s failed", command);
		return false;
	} else {
		// LX200 protocol expects negative longitude for the east
		longitude = fmod((360 - longitude), 360);
		sprintf(command, ":Sg%s#", indigo_dtos_r(longitude, "%03d*%02d", sexagesimal, sizeof(sexagesimal)));
		if (!asi_command(device, command, response, 1, 0) || *response != '1') {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s failed", command);
			return false;
		}
	}
	return true;
}

static bool asi_get_meridian_settings(indigo_device *device, bool *flip_enabled, bool *track_passed, int *track_passed_limit) {
	char response[128];
	if (asi_command(device, ":GTa#", response, sizeof(response) - 1, 0)) {
		if (strlen(response) != 5) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME,"unexpected response '%s'", response);
			return false;
		}
		if (flip_enabled != NULL) {
			if (response[0] == '0') {
				*flip_enabled = false;
			} else {
				*flip_enabled = true;
			}
		}
		if (track_passed != NULL) {
			if (response[1] == '0') {
				*track_passed = false;
			} else {
				*track_passed = true;
			}
		}
		if (track_passed_limit != NULL) {
			char *limit_str = &response[2];
			*track_passed_limit = atoi(limit_str);
		}
		return true;
	}
	return false;
}

static bool asi_set_meridian_action(indigo_device *device, bool flip, bool track) {
	char current[128];
	char request[128];
	if (asi_command(device, ":GTa#", current, sizeof(current) - 1, 0)) {
		if (flip) {
			current[0] = '1';
		} else {
			current[0] = '0';
		}
		if (track) {
			current[1] = '1';
		} else {
			current[1] = '0';
		}
		sprintf(request, ":STa%s#", current);
		return asi_command(device, request, current, sizeof(current) - 1, 0);
	}
	return false;
}

static bool asi_set_meridian_limit(indigo_device *device, int16_t limit) {
	char current[128];
	char request[128];
	if (limit < -15 || limit > 15) {
		return false;
	}
	if (asi_command(device, ":GTa#", current, sizeof(current) - 1, 0)) {
		sprintf(current+2, "%+03d", limit);
		sprintf(request, ":STa%s#", current);
		return asi_command(device, request, current, sizeof(current) - 1, 0);
	}
	return false;
}

static bool asi_get_coordinates(indigo_device *device, double *ra, double *dec) {
	char response[128];
	if (asi_command(device, ":GR#", response, sizeof(response) - 1, 0)) {
		*ra = indigo_stod(response);
		if (asi_command(device, ":GD#", response, sizeof(response) - 1, 0)) {
			*dec = indigo_stod(response);
			return true;
		}
	}
	return false;
}

static bool asi_slew(indigo_device *device, double ra, double dec, int *error_code) {
	char sexagesimal[128];
	char command[128], response[128];
	sprintf(command, ":Sr%s#", indigo_dtos_r(ra, "%02d:%02d:%02.0f", sexagesimal, sizeof(sexagesimal)));
	if (!asi_command(device, command, response, sizeof(response) - 1, 0) || *response != '1') {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s failed with response: %s", command, response);
		*error_code = asi_error_code(response);
		return false;
	}
	sprintf(command, ":Sd%s#", indigo_dtos_r(dec, "%+03d*%02d:%02.0f", sexagesimal, sizeof(sexagesimal)));
	if (!asi_command(device, command, response, sizeof(response) - 1, 0) || *response != '1') {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s failed with response: %s", command, response);
		*error_code = asi_error_code(response);
		return false;
	}
	if (!asi_command(device, ":MS#", response, sizeof(response) - 1, 0) || *response != '0') {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, ":MS# failed with response: %s", response);
		*error_code = asi_error_code(response);
		return false;
	}
	*error_code = 0;
	return true;
}

static bool asi_sync(indigo_device *device, double ra, double dec, int *error_code) {
	char sexagesimal[128];
	char command[128], response[128];
	sprintf(command, ":Sr%s#", indigo_dtos_r(ra, "%02d:%02d:%02.0f", sexagesimal, sizeof(sexagesimal)));
	if (!asi_command(device, command, response, sizeof(response) - 1, 0) || *response != '1') {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s failed with response: %s", command, response);
		*error_code = asi_error_code(response);
		return false;
	}
	sprintf(command, ":Sd%s#", indigo_dtos_r(dec, "%+03d*%02d:%02.0f", sexagesimal, sizeof(sexagesimal)));
	if (!asi_command(device, command, response, sizeof(response) - 1, 0) || *response != '1') {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s failed with response: %s", command, response);
		*error_code = asi_error_code(response);
		return false;
	}
	if (!asi_command(device, ":CM#", response, sizeof(response) - 1, 0) || *response == 'e') {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, ":CM# failed with response: %s", response);
		*error_code = asi_error_code(response);
		return false;
	}
	*error_code = 0;
	return true;
}

static bool asi_set_guide_rate(indigo_device *device, int ra, int dec) {
	char command[128];
	// asi miunt has one guide rate for ra and dec
	if (ra < 10) {
		ra = 10;
	}
	if (ra > 90) {
		ra = 90;
	}
	double rate = ra / 100.0;
	sprintf(command, ":Rg%.1f#", rate);
	return (asi_command(device, command, NULL, 0, 0));
}

static bool asi_get_guide_rate(indigo_device *device, int *ra, int *dec) {
	char response[128] = {0};
	bool res = asi_command(device, ":Ggr#", response, sizeof(response) - 1, 0);
	if (!res) {
		return false;
	}
	double rate = 0;
	int parsed = sscanf(response, "%lf", &rate);
	if (parsed != 1) {
		return false;
	}
	*ra = *dec = (int)(rate * 100);
	return true;
}

static bool asi_set_max_slew_speed(indigo_device *device, int speed) {
	char command[128], response[128] = {0};
	if (speed == 720) {
		sprintf(command, ":SRl720#");
	} else if (speed == 1440) {
		sprintf(command, ":SRl1440#");
	} else {
		return false;
	}
	if (!asi_command(device, command, response, sizeof(response) - 1, 0)) return false;
	return *response == '1';
}

static bool asi_get_max_slew_speed(indigo_device *device, int *speed) {
	char response[128] = {0};
	if (!asi_command(device, ":GRl#", response, sizeof(response) - 1, 0)) return false;
	int v = atoi(response);
	if (v <= 0) return false;
	*speed = v;
	return true;
}

// NOTE! requires firmware 1.1.1
static bool asi_get_tracking_status(indigo_device *device, bool *is_tracking, int *error_code) {
	char response[128] = {0};
	bool res = asi_command(device, ":GAT#", response, sizeof(response) - 1, 0);
	if (!res) return false;
	if (response[0] == '0' && response[1] == '\0') {
		*is_tracking = 0;
		*error_code = 0;
	} else if (response[0] == '1' && response[1] == '\0') {
		*is_tracking = 1;
		*error_code = 0;
	} else if (response[0] == 'e') {
		*is_tracking = 0;
		*error_code = atoi(response+1);
	} else {
		return false;
	}
	return true;
}

static bool asi_set_tracking(indigo_device *device, bool on) {
	char response[64] = {0};
	if (on) {
		return asi_command(device, ":Te#", response, sizeof(response) - 1, 0) && *response == '1';
	} else {
		return asi_command(device, ":Td#", response, sizeof(response) - 1, 0) && *response == '1';
	}
}

static bool asi_set_tracking_rate(indigo_device *device) {
	if (MOUNT_TRACK_RATE_SIDEREAL_ITEM->sw.value && PRIVATE_DATA->lastTrackRate != 'q') {
		PRIVATE_DATA->lastTrackRate = 'q';
		return asi_command(device, ":TQ#", NULL, 0, 0);
	} else if (MOUNT_TRACK_RATE_SOLAR_ITEM->sw.value && PRIVATE_DATA->lastTrackRate != 's') {
		PRIVATE_DATA->lastTrackRate = 's';
		return asi_command(device, ":TS#", NULL, 0, 0);
	} else if (MOUNT_TRACK_RATE_LUNAR_ITEM->sw.value && PRIVATE_DATA->lastTrackRate != 'l') {
		PRIVATE_DATA->lastTrackRate = 'l';
		return asi_command(device, ":TL#", NULL, 0, 0);
	}
	return true;
}

static bool asi_set_slew_rate(indigo_device *device) {
	if (MOUNT_SLEW_RATE_GUIDE_ITEM->sw.value && PRIVATE_DATA->lastSlewRate != 'g') {
		PRIVATE_DATA->lastSlewRate = 'g';
		return asi_command(device, ":R1#", NULL, 0, 0);
	} else if (MOUNT_SLEW_RATE_CENTERING_ITEM->sw.value && PRIVATE_DATA->lastSlewRate != 'c') {
		PRIVATE_DATA->lastSlewRate = 'c';
		return asi_command(device, ":R4#", NULL, 0, 0);
	} else if (MOUNT_SLEW_RATE_FIND_ITEM->sw.value && PRIVATE_DATA->lastSlewRate != 'm') {
		PRIVATE_DATA->lastSlewRate = 'm';
		return asi_command(device, ":R7#", NULL, 0, 0);
	} else if (MOUNT_SLEW_RATE_MAX_ITEM->sw.value && PRIVATE_DATA->lastSlewRate != 's') {
		PRIVATE_DATA->lastSlewRate = 's';
		return asi_command(device, ":R9#", NULL, 0, 0);
	}
	return true;
}

static bool asi_motion_dec(indigo_device *device) {
	bool stopped = true;
	if (PRIVATE_DATA->lastMotionNS == 'n') {
		stopped = asi_command(device, ":Qn#", NULL, 0, 0);
	} else if (PRIVATE_DATA->lastMotionNS == 's') {
		stopped = asi_command(device, ":Qs#", NULL, 0, 0);
	}
	if (stopped) {
		if (MOUNT_MOTION_NORTH_ITEM->sw.value) {
			PRIVATE_DATA->lastMotionNS = 'n';
			return asi_command(device, ":Mn#", NULL, 0, 0);
		} else if (MOUNT_MOTION_SOUTH_ITEM->sw.value) {
			PRIVATE_DATA->lastMotionNS = 's';
			return asi_command(device, ":Ms#", NULL, 0, 0);
		} else {
			PRIVATE_DATA->lastMotionNS = 0;
		}
	}
	return stopped;
}

static bool asi_motion_ra(indigo_device *device) {
	bool stopped = true;
	if (PRIVATE_DATA->lastMotionWE == 'w') {
		stopped = asi_command(device, ":Qw#", NULL, 0, 0);
	} else if (PRIVATE_DATA->lastMotionWE == 'e') {
		stopped = asi_command(device, ":Qe#", NULL, 0, 0);
	}
	if (stopped) {
		if (MOUNT_MOTION_WEST_ITEM->sw.value) {
			PRIVATE_DATA->lastMotionWE = 'w';
			return asi_command(device, ":Mw#", NULL, 0, 0);
		} else if (MOUNT_MOTION_EAST_ITEM->sw.value) {
			PRIVATE_DATA->lastMotionWE = 'e';
			return asi_command(device, ":Me#", NULL, 0, 0);
		} else {
			PRIVATE_DATA->lastMotionWE = 0;
		}
	}
	return stopped;
}

static bool asi_home(indigo_device *device) {
	return asi_command(device, ":hC#", NULL, 0, 0);
}

// A set command is answered with one character, or with e and the error code up to #.
static bool asi_single_reply_command(indigo_device *device, const char *command, char *response, int max) {
	if (!asi_command(device, command, response, 1, 0)) {
		return false;
	}
	if (*response == 'e') {
		char code[16] = { 0 };
		if (indigo_uni_read_section2(PRIVATE_DATA->handle, code, sizeof(code) - 1, "#", "#", INDIGO_DELAY(0.5), INDIGO_DELAY(0.1)) > 0) {
			snprintf(response, max, "e%s", code);
		}
	}
	return true;
}

// :hP# goes to the park position and latches the parked state :Gps# reports; it has no reply.
// The park starts from home: away from home :hC# goes first and :hP# follows once the home slew
// is over (see asi_update_park()). The parked
// state is released by :Spu# alone; without it the mount stays parked, which is why the park was
// once thought to leave the mount in a state only the vendor application could recover from.
static bool asi_park(indigo_device *device) {
	char response[128] = { 0 };
	if (!asi_command(device, ":GU#", response, sizeof(response) - 1, 0)) {
		return false;
	}
	if (strchr(response, 'Z')) {
		indigo_send_message(device, ALERT_PROPERTY, "Park is not available in alt-az mode");
		return false;
	}
	bool at_home = strchr(response, 'H') != NULL;
	if (!asi_set_tracking(device, false)) {
		return false;
	}
	PRIVATE_DATA->park_moved = false;
	PRIVATE_DATA->park_deadline = indigo_monotonic_time() + ZWO_PARK_START_TIMEOUT;
	if (at_home) {
		PRIVATE_DATA->park_stage = 2;
		return asi_command(device, ":hP#", NULL, 0, 0);
	}
	PRIVATE_DATA->park_stage = 1;
	return asi_command(device, ":hC#", NULL, 0, 0);
}

// :Spu# releases the parked state without moving the mount.
static bool asi_unpark(indigo_device *device) {
	char response[32] = { 0 };
	if (!asi_single_reply_command(device, ":Spu#", response, sizeof(response))) {
		return false;
	}
	if (*response == 'e') {
		indigo_send_message(device, ALERT_PROPERTY, "%s", asi_error_string(atoi(response + 1)));
	}
	return *response == '1';
}

// :Sp01# stores the current position as the park position. Firmware 1.3.0 and later.
static bool asi_park_set(indigo_device *device) {
	static const char *refusals[] = { NULL, NULL, "This park position is already set", "Only one park position can be set", "The park position can be set in equatorial mode only", "The mount has to be homed first", NULL, NULL, NULL, "The mount is moving" };
	char response[32] = { 0 };
	if (!asi_single_reply_command(device, ":Sp01#", response, sizeof(response))) {
		return false;
	}
	if (*response >= '2' && *response <= '9' && refusals[*response - '0'] != NULL) {
		indigo_send_message(device, ALERT_PROPERTY, "%s", refusals[*response - '0']);
	} else if (*response == 'e') {
		indigo_send_message(device, ALERT_PROPERTY, "%s", asi_error_string(atoi(response + 1)));
	}
	return *response == '1';
}

static bool asi_stop(indigo_device *device) {
	return asi_command(device, ":Q#", NULL, 0, 0);
}

static bool asi_clear_alignment_data(indigo_device *device) {
	char response[64] = {0};
	return asi_command(device, ":NSC#", response, sizeof(response) - 1, 0) && *response == '1';
}

static bool asi_guide_dec(indigo_device *device, int north, int south) {
	char command[128];
	if (north > 0) {
		sprintf(command, ":Mgn%04d#", north);
		return asi_command(device, command, NULL, 0, 0);
	} else if (south > 0) {
		sprintf(command, ":Mgs%04d#", south);
		return asi_command(device, command, NULL, 0, 0);
	}
	return false;
}

static bool asi_guide_ra(indigo_device *device, int west, int east) {
	char command[128];
	if (west > 0) {
		sprintf(command, ":Mgw%04d#", west);
		return asi_command(device, command, NULL, 0, 0);
	} else if (east > 0) {
		sprintf(command, ":Mge%04d#", east);
		return asi_command(device, command, NULL, 0, 0);
	}
	return false;
}

static void asi_update_site_items(indigo_device *device) {
	double latitude, longitude;
	asi_get_site(device, &latitude, &longitude);
	MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.target = MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value = latitude;
	MOUNT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.target = MOUNT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value = longitude;
}

static bool asi_detect_mount(indigo_device *device) {
	char response[128];
	bool result = true;
	if (asi_command(device, ":GVP#", response, sizeof(response) - 1, 0)) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "Product: '%s'", response);
		strncpy(PRIVATE_DATA->product, response, 64);
		if (!strncmp(PRIVATE_DATA->product, "AM", 2) && isdigit(PRIVATE_DATA->product[2])) {
		} else {
			result = false;
		}
	} else {
		result = false;
	}
	return result;
}

// -------------------------------------------------------------------------------- INDIGO MOUNT device implementation

// Reads the park state from :Gps# (0 not parked, 1 parking, 2 parked, anything else a park error)
// and carries a park under way through its stages: the home slew ends with H from firmware 1.8.1
// and with the mount standing still before, and a stage that has not started to move within
// ZWO_PARK_START_TIMEOUT is given up.
static void asi_update_park(indigo_device *device, bool slewing, bool at_home) {
	char response[128] = { 0 };
	bool parked = PRIVATE_DATA->parked;
	bool failed = false;
	if (asi_command(device, ":Gps#", response, sizeof(response) - 1, 0)) {
		PRIVATE_DATA->parking = *response == '1';
		PRIVATE_DATA->parked = *response == '2';
		failed = *response != '0' && *response != '1' && *response != '2' && PRIVATE_DATA->park_stage == 2;
	}
	if (PRIVATE_DATA->park_stage != 0) {
		if (slewing || PRIVATE_DATA->parking) {
			PRIVATE_DATA->park_moved = true;
		}
		if (PRIVATE_DATA->park_stage == 1) {
			bool home_reached = at_home && (PRIVATE_DATA->firmware >= 0x010801 || !slewing);
			if (home_reached || (PRIVATE_DATA->firmware < 0x010801 && PRIVATE_DATA->park_moved && !slewing)) {
				PRIVATE_DATA->park_stage = 2;
				PRIVATE_DATA->park_moved = false;
				PRIVATE_DATA->park_deadline = indigo_monotonic_time() + ZWO_PARK_START_TIMEOUT;
				failed = !asi_command(device, ":hP#", NULL, 0, 0);
			} else if (!PRIVATE_DATA->park_moved && indigo_monotonic_time() > PRIVATE_DATA->park_deadline) {
				failed = true;
			}
		} else if (PRIVATE_DATA->parked) {
			PRIVATE_DATA->park_stage = 0;
		} else if (!PRIVATE_DATA->park_moved && indigo_monotonic_time() > PRIVATE_DATA->park_deadline) {
			failed = true;
		}
	}
	if (failed) {
		PRIVATE_DATA->park_stage = 0;
		indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
		MOUNT_PARK_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, MOUNT_PARK_PROPERTY, "Park failed");
	} else if (MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE) {
		if (PRIVATE_DATA->parked && PRIVATE_DATA->park_stage == 0) {
			MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, MOUNT_PARK_PROPERTY, NULL);
		}
	} else if (parked != PRIVATE_DATA->parked || MOUNT_PARK_PARKED_ITEM->sw.value != PRIVATE_DATA->parked) {
		// a park or unpark made outside the driver
		indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
		indigo_update_property(device, MOUNT_PARK_PROPERTY, NULL);
	}
}

static void position_timer_callback(indigo_device *device) {
	if (PRIVATE_DATA->handle != NULL) {
		char response[128];

		// read coordinates and moving state
		double ra = 0, dec = 0;
		bool success = false;
		if ((success = asi_get_coordinates(device, &ra, &dec))) {
			indigo_eq_to_j2k(MOUNT_EPOCH_ITEM->number.value, &ra, &dec);
			MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value = ra;
			MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value = dec;
		}
		if (success && (success = asi_command(device, ":GU#", response, sizeof(response) - 1, 0))) {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = strchr(response, 'N') ? INDIGO_OK_STATE : INDIGO_BUSY_STATE;
			if (MOUNT_TRACKING_PROPERTY->state == INDIGO_BUSY_STATE) {
				// a pending MOUNT_TRACKING request is published by its own handler
			} else if (strchr(response, 'n')) {
				if (MOUNT_TRACKING_ON_ITEM->sw.value) {
					indigo_set_switch(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_OFF_ITEM, true);
					indigo_update_property(device, MOUNT_TRACKING_PROPERTY, NULL);
				}
			} else {
				if (MOUNT_TRACKING_OFF_ITEM->sw.value) {
					indigo_set_switch(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_ON_ITEM, true);
					indigo_update_property(device, MOUNT_TRACKING_PROPERTY, NULL);
				}
			}
			if (strchr(response, 'H')) {
				if (PRIVATE_DATA->prev_home_state == false) {
					MOUNT_HOME_PROPERTY->state = INDIGO_OK_STATE;
					indigo_set_switch(MOUNT_HOME_PROPERTY, MOUNT_HOME_ITEM, true);
					indigo_update_property(device, MOUNT_HOME_PROPERTY, NULL);
				}
				PRIVATE_DATA->prev_home_state = true;
			} else {
				if (PRIVATE_DATA->prev_home_state == true) {
					indigo_set_switch(MOUNT_HOME_PROPERTY, MOUNT_HOME_ITEM, false);
					indigo_update_property(device, MOUNT_HOME_PROPERTY, NULL);
				}
				PRIVATE_DATA->prev_home_state = false;
			}
			if (!MOUNT_PARK_PROPERTY->hidden) {
				asi_update_park(device, strchr(response, 'N') == NULL, strchr(response, 'H') != NULL);
				// A parked AM5 reports neither N (stopped or tracking) nor a slew in :GU#, so a missing N is no slew.
				if (PRIVATE_DATA->parked) {
					MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
				}
			}
			// TRACK is slew and track: the protocol does not say that :MS# starts tracking, so it
			// is started at the end of the goto unless a MOUNT_TRACKING request is pending
			if (PRIVATE_DATA->goto_track && MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_OK_STATE) {
				PRIVATE_DATA->goto_track = false;
				if (strchr(response, 'n') && MOUNT_TRACKING_PROPERTY->state != INDIGO_BUSY_STATE) {
					bool started = asi_set_tracking_rate(device) && asi_set_tracking(device, true);
					// a MOUNT_TRACKING request that arrived during the round trip is published by its own handler
					if (MOUNT_TRACKING_PROPERTY->state != INDIGO_BUSY_STATE) {
						if (started) {
							indigo_set_switch(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_ON_ITEM, true);
							MOUNT_TRACKING_PROPERTY->state = INDIGO_OK_STATE;
							indigo_update_property(device, MOUNT_TRACKING_PROPERTY, NULL);
						} else {
							MOUNT_TRACKING_PROPERTY->state = INDIGO_ALERT_STATE;
							indigo_update_property(device, MOUNT_TRACKING_PROPERTY, "Failed to start tracking after goto");
						}
					}
				}
			}
		}

		if (MOUNT_ABORT_MOTION_PROPERTY->state == INDIGO_BUSY_STATE) {
			if (MOUNT_MOTION_DEC_PROPERTY->state != INDIGO_BUSY_STATE && MOUNT_MOTION_RA_PROPERTY->state != INDIGO_BUSY_STATE && MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state != INDIGO_BUSY_STATE) {
				MOUNT_MOTION_NORTH_ITEM->sw.value = false;
				MOUNT_MOTION_SOUTH_ITEM->sw.value = false;
				MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, MOUNT_MOTION_DEC_PROPERTY, NULL);

				MOUNT_MOTION_WEST_ITEM->sw.value = false;
				MOUNT_MOTION_EAST_ITEM->sw.value = false;
				MOUNT_MOTION_RA_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, MOUNT_MOTION_RA_PROPERTY, NULL);

				MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.target = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value;
				MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.target = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value;
				MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_coordinates(device, NULL);

				PRIVATE_DATA->prev_home_state = false;
				MOUNT_HOME_ITEM->sw.value = false;
				MOUNT_HOME_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, MOUNT_HOME_PROPERTY, NULL);

				MOUNT_ABORT_MOTION_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, MOUNT_ABORT_MOTION_PROPERTY, "Aborted");
			}
		}

		if (success && (success = asi_command(device, ":Gm#", response, sizeof(response) - 1, 0))) {
			if (strchr(response, 'W') && !MOUNT_SIDE_OF_PIER_WEST_ITEM->sw.value) {
				indigo_set_switch(MOUNT_SIDE_OF_PIER_PROPERTY, MOUNT_SIDE_OF_PIER_WEST_ITEM, true);
				indigo_update_property(device, MOUNT_SIDE_OF_PIER_PROPERTY, NULL);
			} else if (strchr(response, 'E') && !MOUNT_SIDE_OF_PIER_EAST_ITEM->sw.value) {
				indigo_set_switch(MOUNT_SIDE_OF_PIER_PROPERTY, MOUNT_SIDE_OF_PIER_EAST_ITEM, true);
				indigo_update_property(device, MOUNT_SIDE_OF_PIER_PROPERTY, NULL);
			} else if (strchr(response, 'N') && (MOUNT_SIDE_OF_PIER_EAST_ITEM->sw.value || MOUNT_SIDE_OF_PIER_WEST_ITEM->sw.value)){
				MOUNT_SIDE_OF_PIER_WEST_ITEM->sw.value = false;
				MOUNT_SIDE_OF_PIER_EAST_ITEM->sw.value = false;
				indigo_update_property(device, MOUNT_SIDE_OF_PIER_PROPERTY, NULL);
			}
		}
		if (!success) {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		PRIVATE_DATA->lastRA = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value;
		PRIVATE_DATA->lastDec = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value;
		indigo_update_coordinates(device, NULL);

		// read time
		int utc_offset;
		time_t secs;
		if (asi_get_utc(device, &secs, &utc_offset)) {
			sprintf(MOUNT_UTC_OFFSET_ITEM->text.value, "%d", utc_offset);
			indigo_timetoisogm(secs, MOUNT_UTC_ITEM->text.value, INDIGO_VALUE_SIZE);
			MOUNT_UTC_TIME_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		indigo_update_property(device, MOUNT_UTC_TIME_PROPERTY, NULL);

		if (indigo_get_log_level() >= INDIGO_LOG_DEBUG) {
			double st;
			asi_get_sidereal_time(device, &st);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Mount LST = %lf, Host LST = %lf, offset = %.2fs", st, MOUNT_LST_TIME_ITEM->number.value, fabs(st - MOUNT_LST_TIME_ITEM->number.value)*3600);
		}

		bool is_tracking;
		int error_code;
		if (asi_get_tracking_status(device, &is_tracking, &error_code)) {
			if (PRIVATE_DATA->prev_tracking_error != error_code && error_code > 0) {
				indigo_send_message(device, ALERT_PROPERTY, asi_error_string(error_code));
			} else if (PRIVATE_DATA->prev_tracking_error == 8 && error_code == 0) {
				indigo_send_message(device, IDLE_PROPERTY, "Tracking can be started");
			}
			PRIVATE_DATA->prev_tracking_error = error_code;
		}

		indigo_execute_handler_in(device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE ? 0.5 : 1, position_timer_callback);
	}
}

static void asi_init_mount(indigo_device *device) {
	char response[128];
	MOUNT_SET_HOST_TIME_PROPERTY->hidden = false;
	MOUNT_UTC_TIME_PROPERTY->hidden = false;
	MOUNT_TRACKING_PROPERTY->hidden = false;
	MOUNT_GUIDE_RATE_PROPERTY->hidden = false;
	MOUNT_HOME_PROPERTY->hidden = false;
	MOUNT_MOTION_RA_PROPERTY->hidden = false;
	MOUNT_MOTION_DEC_PROPERTY->hidden = false;
	MOUNT_SLEW_RATE_PROPERTY->hidden = false;
	MOUNT_TRACK_RATE_PROPERTY->hidden = false;
	MOUNT_MODE_PROPERTY->hidden = false;
	MOUNT_SIDE_OF_PIER_PROPERTY->hidden = false;
	ZWO_BUZZER_PROPERTY->hidden = false;
	ZWO_MAX_SLEW_SPEED_PROPERTY->hidden = false;
	PRIVATE_DATA->firmware = 0;
	if (asi_command(device, ":GV#", response, sizeof(response) - 1, 0)) {
		char fv[3] = {0};
		if (3 == sscanf(response, "%hhd.%hhd.%hhd", &fv[0], &fv[1], &fv[2])) {
			PRIVATE_DATA->firmware = (fv[0] << 16) | (fv[1] << 8) | fv[2];
			INDIGO_DRIVER_DEBUG(DRIVER_NAME,"%s firmware version %s (0x%06X)", PRIVATE_DATA->product, response, PRIVATE_DATA->firmware);
		} else {
			INDIGO_DRIVER_ERROR(DRIVER_NAME,"unexpected firmware format '%s'", response);
		}
		MOUNT_INFO_PROPERTY->count = 3;
		strcpy(MOUNT_INFO_VENDOR_ITEM->text.value, "ZWO");
		strcpy(MOUNT_INFO_MODEL_ITEM->text.value, PRIVATE_DATA->product);
		strcpy(MOUNT_INFO_FIRMWARE_ITEM->text.value, response);
	}

	if (PRIVATE_DATA->firmware >= 0x010204) {
		ZWO_MERIDIAN_PROPERTY->hidden = false;
		ZWO_MERIDIAN_LIMIT_PROPERTY->hidden = false;
		bool flip, track;
		int limit;
		if (asi_get_meridian_settings(device, &flip, &track, &limit)) {
			ZWO_MERIDIAN_AUTO_FLIP_ITEM->sw.value = flip;
			ZWO_MERIDIAN_TRACK_PASSED_ITEM->sw.value = track;
			ZWO_MERIDIAN_LIMIT_ITEM->number.value = ZWO_MERIDIAN_LIMIT_ITEM->number.target = limit;
		}
		MOUNT_ALIGNMENT_RESET_PROPERTY->hidden = false;
	} else {
		ZWO_MERIDIAN_PROPERTY->hidden = true;
		ZWO_MERIDIAN_LIMIT_PROPERTY->hidden = true;
		MOUNT_ALIGNMENT_RESET_PROPERTY->hidden = true;
	}
	// Firmware 1.1.9 parks with :hP#, reports the park with :Gps# and unparks with :Spu#; 1.3.0
	// separates the park position from home and stores the current position with :Sp01#.
	PRIVATE_DATA->parked = PRIVATE_DATA->parking = false;
	PRIVATE_DATA->park_stage = 0;
	MOUNT_PARK_PROPERTY->hidden = PRIVATE_DATA->firmware < 0x010109;
	MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
	// a MOUNT_TRACKING request cancelled by a disconnect must not leave the property BUSY: the poll
	// syncs the tracking items and the end of a TRACK goto starts tracking only when it is not BUSY
	MOUNT_TRACKING_PROPERTY->state = INDIGO_OK_STATE;
	if (!MOUNT_PARK_PROPERTY->hidden && asi_command(device, ":Gps#", response, sizeof(response) - 1, 0)) {
		PRIVATE_DATA->parked = *response == '2';
		PRIVATE_DATA->parking = *response == '1';
	}
	indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked || PRIVATE_DATA->parking ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
	if (PRIVATE_DATA->parking) {
		MOUNT_PARK_PROPERTY->state = INDIGO_BUSY_STATE;
		PRIVATE_DATA->park_stage = 2;
		PRIVATE_DATA->park_moved = true;
	}
	MOUNT_PARK_SET_PROPERTY->hidden = PRIVATE_DATA->firmware < 0x010300;
	MOUNT_PARK_SET_PROPERTY->count = 1;
	indigo_define_property(device, ZWO_MERIDIAN_PROPERTY, NULL);
	indigo_define_property(device, ZWO_MERIDIAN_LIMIT_PROPERTY, NULL);

	MOUNT_GUIDE_RATE_DEC_ITEM->number.min =
	MOUNT_GUIDE_RATE_RA_ITEM->number.min = 10;
	MOUNT_GUIDE_RATE_DEC_ITEM->number.max =
	MOUNT_GUIDE_RATE_RA_ITEM->number.max = 90;
	int ra_rate, dec_rate;
	if (asi_get_guide_rate(device, &ra_rate, &dec_rate)) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Guide rate read");
		MOUNT_GUIDE_RATE_RA_ITEM->number.target = MOUNT_GUIDE_RATE_RA_ITEM->number.value = (double)ra_rate;
		MOUNT_GUIDE_RATE_DEC_ITEM->number.target = MOUNT_GUIDE_RATE_DEC_ITEM->number.value = (double)dec_rate;
	} else {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Guide rate can not be read read, seting");
		asi_set_guide_rate(device, (int)MOUNT_GUIDE_RATE_DEC_ITEM->number.target, (int)MOUNT_GUIDE_RATE_DEC_ITEM->number.target);
	}

	if (asi_command(device, ":GU#", response, sizeof(response) - 1, 0)) {
		if (strchr(response, 'G'))
			indigo_set_switch(MOUNT_MODE_PROPERTY, EQUATORIAL_ITEM, true);
		if (strchr(response, 'Z'))
			indigo_set_switch(MOUNT_MODE_PROPERTY, ALTAZ_MODE_ITEM, true);
	}
	indigo_define_property(device, MOUNT_MODE_PROPERTY, NULL);
	asi_update_site_items(device);
	time_t secs;
	int utc_offset;
	asi_get_utc(device, &secs, &utc_offset);
	// if date is before January 1, 2001 1:00:00 AM we consifer mount not initialized
	if (secs < 978310800) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Mount is not initialized, initializing...");
		secs = time(NULL);
		utc_offset = indigo_get_utc_offset();
		asi_set_utc(device, &secs, utc_offset);
		asi_set_site(device, MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value, MOUNT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value);
	}
	/* Tracking rate */
	if (asi_command(device, ":GT#", response, sizeof(response) - 1, 0)) {
		if (strchr(response, '0')) {
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_SIDEREAL_ITEM, true);
		} else if (strchr(response, '1')) {
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_LUNAR_ITEM, true);
		} else if (strchr(response, '2')) {
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_SOLAR_ITEM, true);
		}
	}
	/* Buzzer volume */
	if (asi_command(device, ":GBu#", response, sizeof(response) - 1, 0)) {
		if (strchr(response, '0')) {
			indigo_set_switch(ZWO_BUZZER_PROPERTY, ZWO_BUZZER_OFF_ITEM, true);
		} else if (strchr(response, '1')) {
			indigo_set_switch(ZWO_BUZZER_PROPERTY, ZWO_BUZZER_LOW_ITEM, true);
		} else if (strchr(response, '2')) {
			indigo_set_switch(ZWO_BUZZER_PROPERTY, ZWO_BUZZER_HIGH_ITEM, true);
		}
	}
	indigo_define_property(device, ZWO_BUZZER_PROPERTY, NULL);

	int speed = 0;
	/* Max slew speed (undocumented SRl/GRl commands) */
	if (asi_get_max_slew_speed(device, &speed)) {
		if (speed == 720) {
			indigo_set_switch(ZWO_MAX_SLEW_SPEED_PROPERTY, ZWO_MAX_SLEW_SPEED_LOW_ITEM, true);
		} else if (speed == 1440) {
			indigo_set_switch(ZWO_MAX_SLEW_SPEED_PROPERTY, ZWO_MAX_SLEW_SPEED_HIGH_ITEM, true);
		}
	}
	indigo_define_property(device, ZWO_MAX_SLEW_SPEED_PROPERTY, NULL);
}

static void mount_connect_callback(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool result = true;
		const char *error_message = NULL;
		if (PRIVATE_DATA->device_count++ == 0) {
			result = asi_open(device, &error_message);
		}
		if (result && !asi_detect_mount(device)) {
			result = false;
			indigo_send_message(device, ALERT_PROPERTY, "Handshake failed");
		}
		if (result) {
			asi_init_mount(device);
			// initialize target
			MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.target = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value;
			MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.target = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value;
			indigo_execute_handler(device, position_timer_callback);
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			if (error_message != NULL) {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s (%s)", device->name, DEVICE_PORT_ITEM->text.value, error_message);
			}
			if (--PRIVATE_DATA->device_count <= 0) {
				asi_close(device->master_device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		PRIVATE_DATA->park_stage = 0;
		PRIVATE_DATA->goto_track = false;
		if (--PRIVATE_DATA->device_count <= 0) {
			asi_stop(device);
			asi_close(device->master_device);
		}
		indigo_delete_property(device, MOUNT_MODE_PROPERTY, NULL);
		indigo_delete_property(device, ZWO_BUZZER_PROPERTY, NULL);
		indigo_delete_property(device, ZWO_MAX_SLEW_SPEED_PROPERTY, NULL);
		indigo_delete_property(device, ZWO_MERIDIAN_PROPERTY, NULL);
		indigo_delete_property(device, ZWO_MERIDIAN_LIMIT_PROPERTY, NULL);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_mount_change_property(device, NULL, CONNECTION_PROPERTY);
}

static void mount_home_callback(indigo_device *device) {
	if (MOUNT_HOME_ITEM->sw.value) {
		MOUNT_HOME_ITEM->sw.value = false;
		PRIVATE_DATA->goto_track = false;
		if (!asi_home(device)) {
			MOUNT_HOME_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, MOUNT_HOME_PROPERTY, NULL);
		} else {
			PRIVATE_DATA->prev_home_state = false;
			indigo_update_property(device, MOUNT_HOME_PROPERTY, NULL);
		}
	}
}

static void mount_park_callback(indigo_device *device) {
	if (MOUNT_PARK_PARKED_ITEM->sw.value) {
		PRIVATE_DATA->goto_track = false;
		if (PRIVATE_DATA->parked) {
			MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
		} else if (asi_park(device)) {
			// completed by asi_update_park() when :Gps# reports the mount parked
			MOUNT_PARK_PROPERTY->state = INDIGO_BUSY_STATE;
		} else {
			PRIVATE_DATA->park_stage = 0;
			indigo_set_switch(MOUNT_PARK_PROPERTY, MOUNT_PARK_UNPARKED_ITEM, true);
			MOUNT_PARK_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (MOUNT_PARK_UNPARKED_ITEM->sw.value) {
		if (!PRIVATE_DATA->parked) {
			MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
		} else if (asi_unpark(device)) {
			PRIVATE_DATA->parked = false;
			MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			indigo_set_switch(MOUNT_PARK_PROPERTY, MOUNT_PARK_PARKED_ITEM, true);
			MOUNT_PARK_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	indigo_update_property(device, MOUNT_PARK_PROPERTY, NULL);
}

static void mount_park_set_callback(indigo_device *device) {
	if (MOUNT_PARK_SET_CURRENT_ITEM->sw.value) {
		MOUNT_PARK_SET_CURRENT_ITEM->sw.value = false;
		if (asi_park_set(device)) {
			MOUNT_PARK_SET_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, MOUNT_PARK_SET_PROPERTY, "Current position set as park position");
		} else {
			MOUNT_PARK_SET_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, MOUNT_PARK_SET_PROPERTY, "Setting park position failed");
		}
	}
}

static void mount_clear_alignmnet_callback(indigo_device *device) {
	if (MOUNT_ALIGNMENT_RESET_ITEM->sw.value) {
		MOUNT_ALIGNMENT_RESET_ITEM->sw.value = false;
		if (!asi_clear_alignment_data(device)) {
			MOUNT_ALIGNMENT_RESET_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, MOUNT_ALIGNMENT_RESET_PROPERTY, "Alignment data clearing failed");
		} else {
			MOUNT_ALIGNMENT_RESET_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, MOUNT_ALIGNMENT_RESET_PROPERTY, "Alignment data cleared");
		}
	}
}

static void mount_geo_coords_callback(indigo_device *device) {
	if (asi_set_site(device, MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value, MOUNT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value)) {
		MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY, NULL);
}

static void mount_eq_coords_callback(indigo_device *device) {
	char message[50] = {0};
	int error_code = 0;

	MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_BUSY_STATE;
	indigo_update_property(device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY, NULL);
	PRIVATE_DATA->goto_track = false;

	double ra = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.target;
	double dec = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.target;
	indigo_j2k_to_eq(MOUNT_EPOCH_ITEM->number.value, &ra, &dec);
	if (MOUNT_ON_COORDINATES_SET_TRACK_ITEM->sw.value) {
		if (asi_set_tracking_rate(device) && asi_slew(device, ra, dec, &error_code)) {
			indigo_usleep(500000); // wait for the mount to start slewing to get correct state in the position timer
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_BUSY_STATE;
			PRIVATE_DATA->goto_track = true;
		} else {
			strcpy(message, asi_error_string(error_code));
			if (*message == '\0') strcpy(message, "Slew failed");
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (MOUNT_ON_COORDINATES_SET_SYNC_ITEM->sw.value) {
		if (asi_sync(device, ra, dec, &error_code)) {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			strcpy(message, asi_error_string(error_code));
			if (*message == '\0') strcpy(message, "Sync failed");
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	if (*message == '\0') {
		indigo_update_coordinates(device, NULL);
	} else {
		indigo_update_coordinates(device, message);
	}
}

static void mount_abort_callback(indigo_device *device) {
	if (MOUNT_ABORT_MOTION_ITEM->sw.value) {
		MOUNT_ABORT_MOTION_ITEM->sw.value = false;
		if (asi_stop(device)) {
			PRIVATE_DATA->goto_track = false;
			// properties will be handled in position timer when the mount stops; a park the stop
			// interrupted is over, and its :hP# is never sent
			if (PRIVATE_DATA->park_stage != 0) {
				PRIVATE_DATA->park_stage = 0;
				indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
				MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, MOUNT_PARK_PROPERTY, NULL);
			}
		} else {
			MOUNT_ABORT_MOTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, MOUNT_ABORT_MOTION_PROPERTY, "Failed to abort");
		}
	}
}

static void mount_motion_dec_callback(indigo_device *device) {
	if (asi_set_slew_rate(device) && asi_motion_dec(device)) {
		if (PRIVATE_DATA->lastMotionNS) {
			MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_BUSY_STATE;
		} else {
			MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_OK_STATE;
		}
	} else {
		MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, MOUNT_MOTION_DEC_PROPERTY, NULL);
}

static void mount_motion_ra_callback(indigo_device *device) {
	if (asi_set_slew_rate(device) && asi_motion_ra(device)) {
		if (PRIVATE_DATA->lastMotionWE) {
			MOUNT_MOTION_RA_PROPERTY->state = INDIGO_BUSY_STATE;
		} else {
			MOUNT_MOTION_RA_PROPERTY->state = INDIGO_OK_STATE;
		}
	} else {
		MOUNT_MOTION_RA_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, MOUNT_MOTION_RA_PROPERTY, NULL);
}

static void mount_set_host_time_callback(indigo_device *device) {
	if (MOUNT_SET_HOST_TIME_ITEM->sw.value) {
		MOUNT_SET_HOST_TIME_ITEM->sw.value = false;
		time_t secs = time(NULL);
		if (asi_set_utc(device, &secs, indigo_get_utc_offset())) {
			MOUNT_UTC_TIME_PROPERTY->state = INDIGO_OK_STATE;
			MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_OK_STATE;
			indigo_timetoisogm(secs, MOUNT_UTC_ITEM->text.value, INDIGO_VALUE_SIZE);
			indigo_update_property(device, MOUNT_UTC_TIME_PROPERTY, NULL);
		} else {
			MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	indigo_update_property(device, MOUNT_SET_HOST_TIME_PROPERTY, NULL);
}

static void mount_set_utc_time_callback(indigo_device *device) {
	time_t secs = indigo_isogmtotime(MOUNT_UTC_ITEM->text.value);
	int offset = atoi(MOUNT_UTC_OFFSET_ITEM->text.value);
	if (secs == -1) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, " Wrong date/time format!");
		MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, MOUNT_UTC_TIME_PROPERTY, "Wrong date/time format!");
	} else {
		if (asi_set_utc(device, &secs, offset)) {
			MOUNT_UTC_TIME_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		indigo_update_property(device, MOUNT_UTC_TIME_PROPERTY, NULL);
	}
}

static void mount_tracking_callback(indigo_device *device) {
	// an explicit tracking request made during a TRACK goto takes precedence over the goto
	PRIVATE_DATA->goto_track = false;
	// the request, not items a position poll may have changed before the BUSY state was set
	indigo_set_switch(MOUNT_TRACKING_PROPERTY, PRIVATE_DATA->tracking_request ? MOUNT_TRACKING_ON_ITEM : MOUNT_TRACKING_OFF_ITEM, true);
	if (asi_set_tracking(device, PRIVATE_DATA->tracking_request)) {
		MOUNT_TRACKING_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		MOUNT_TRACKING_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, MOUNT_TRACKING_PROPERTY, NULL);
}

static void mount_track_rate_callback(indigo_device *device) {
	if (asi_set_tracking_rate(device)) {
		MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, MOUNT_TRACK_RATE_PROPERTY, NULL);
}

static void mount_guide_rate_callback(indigo_device *device) {
	MOUNT_GUIDE_RATE_DEC_ITEM->number.value =
	MOUNT_GUIDE_RATE_DEC_ITEM->number.target =
	MOUNT_GUIDE_RATE_RA_ITEM->number.value = MOUNT_GUIDE_RATE_RA_ITEM->number.target;
	if (asi_set_guide_rate(device, (int)MOUNT_GUIDE_RATE_RA_ITEM->number.target, (int)MOUNT_GUIDE_RATE_DEC_ITEM->number.target)) {
		MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, MOUNT_GUIDE_RATE_PROPERTY, NULL);
}

static void zwo_buzzer_callback(indigo_device *device) {
	if (ZWO_BUZZER_OFF_ITEM->sw.value) {
		asi_command(device, ":SBu0#", NULL, 0, 0);
	} else if (ZWO_BUZZER_LOW_ITEM->sw.value) {
		asi_command(device, ":SBu1#", NULL, 0, 0);
	} else if (ZWO_BUZZER_HIGH_ITEM->sw.value) {
		asi_command(device, ":SBu2#", NULL, 0, 0);
	}
	ZWO_BUZZER_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, ZWO_BUZZER_PROPERTY, NULL);
}

static void zwo_max_slew_speed_callback(indigo_device *device) {
	if (ZWO_MAX_SLEW_SPEED_LOW_ITEM->sw.value) {
		if (asi_set_max_slew_speed(device, 720)) {
			ZWO_MAX_SLEW_SPEED_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			ZWO_MAX_SLEW_SPEED_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (ZWO_MAX_SLEW_SPEED_HIGH_ITEM->sw.value) {
		if (asi_set_max_slew_speed(device, 1440)) {
			ZWO_MAX_SLEW_SPEED_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			ZWO_MAX_SLEW_SPEED_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else {
		ZWO_MAX_SLEW_SPEED_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, ZWO_MAX_SLEW_SPEED_PROPERTY, NULL);
}

static void zwo_meridian_action_callback(indigo_device *device) {
	if (asi_set_meridian_action(device, ZWO_MERIDIAN_AUTO_FLIP_ITEM->sw.value, ZWO_MERIDIAN_TRACK_PASSED_ITEM->sw.value)) {
		ZWO_MERIDIAN_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		ZWO_MERIDIAN_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	asi_get_meridian_settings(device, &ZWO_MERIDIAN_AUTO_FLIP_ITEM->sw.value, &ZWO_MERIDIAN_TRACK_PASSED_ITEM->sw.value, NULL);
	indigo_update_property(device, ZWO_MERIDIAN_PROPERTY, NULL);
}

static void zwo_meridian_limit_callback(indigo_device *device) {
	if (asi_set_meridian_limit(device, (int)ZWO_MERIDIAN_LIMIT_ITEM->number.target)) {
		ZWO_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		ZWO_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	int value;
	asi_get_meridian_settings(device, NULL, NULL, &value);
	ZWO_MERIDIAN_LIMIT_ITEM->number.value = value;
	indigo_update_property(device, ZWO_MERIDIAN_LIMIT_PROPERTY, NULL);
}

static indigo_result mount_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result mount_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_mount_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		// -------------------------------------------------------------------------------- MOUNT_PARK
		MOUNT_PARK_PROPERTY->hidden = true;
		// -------------------------------------------------------------------------------- MOUNT_ON_COORDINATES_SET
		MOUNT_ON_COORDINATES_SET_PROPERTY->count = 2;
		// -------------------------------------------------------------------------------- DEVICE_PORT
		DEVICE_PORT_PROPERTY->hidden = false;
		//strcpy(DEVICE_PORT_ITEM->text.value, "/dev/ZWO_Mount");
		// -------------------------------------------------------------------------------- DEVICE_PORTS
		DEVICE_PORTS_PROPERTY->hidden = false;
		indigo_enumerate_serial_ports(device, DEVICE_PORTS_PROPERTY);
		// -------------------------------------------------------------------------------- ALIGNMENT_MODE
		MOUNT_MODE_PROPERTY = indigo_init_switch_property(NULL, device->name, MOUNT_MODE_PROPERTY_NAME, MOUNT_MAIN_GROUP, "Mount mode", INDIGO_OK_STATE, INDIGO_RO_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (MOUNT_MODE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(EQUATORIAL_ITEM, EQUATORIAL_ITEM_NAME, "Equatorial mode", false);
		indigo_init_switch_item(ALTAZ_MODE_ITEM, ALTAZ_MODE_ITEM_NAME, "Alt/Az mode", false);
		MOUNT_MODE_PROPERTY->hidden = true;
		// ---------------------------------------------------------------------------- ZWO_BUZZER
		ZWO_BUZZER_PROPERTY = indigo_init_switch_property(NULL, device->name, ZWO_BUZZER_PROPERTY_NAME, MOUNT_ADVANCED_GROUP, "Buzzer volume", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 3);
		if (ZWO_BUZZER_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(ZWO_BUZZER_OFF_ITEM, ZWO_BUZZER_OFF_ITEM_NAME, "Off", false);
		indigo_init_switch_item(ZWO_BUZZER_LOW_ITEM, ZWO_BUZZER_LOW_ITEM_NAME, "Low", false);
		indigo_init_switch_item(ZWO_BUZZER_HIGH_ITEM, ZWO_BUZZER_HIGH_ITEM_NAME, "High", false);
		ZWO_BUZZER_PROPERTY->hidden = true;
		// ---------------------------------------------------------------------------- ZWO_MAX_SLEW_SPEED
		ZWO_MAX_SLEW_SPEED_PROPERTY = indigo_init_switch_property(NULL, device->name, ZWO_MAX_SLEW_SPEED_PROPERTY_NAME, MOUNT_ADVANCED_GROUP, "Max slew speed", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (ZWO_MAX_SLEW_SPEED_PROPERTY == NULL)
			return INDIGO_FAILED;
		indigo_init_switch_item(ZWO_MAX_SLEW_SPEED_LOW_ITEM, ZWO_MAX_SLEW_SPEED_LOW_ITEM_NAME, "Low (720)", false);
		indigo_init_switch_item(ZWO_MAX_SLEW_SPEED_HIGH_ITEM, ZWO_MAX_SLEW_SPEED_HIGH_ITEM_NAME, "High (1440)", false);
		ZWO_MAX_SLEW_SPEED_PROPERTY->hidden = true;
		// ---------------------------------------------------------------------------- ZWO_MERIDIAN
		ZWO_MERIDIAN_PROPERTY = indigo_init_switch_property(NULL, device->name, ZWO_MERIDIAN_PROPERTY_NAME, MOUNT_ADVANCED_GROUP, "Action at meridian", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 2);
		if (ZWO_MERIDIAN_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(ZWO_MERIDIAN_AUTO_FLIP_ITEM, ZWO_MERIDIAN_AUTO_FLIP_ITEM_NAME, "Enable auto meridian flip (at limit)", false);
		indigo_init_switch_item(ZWO_MERIDIAN_TRACK_PASSED_ITEM, ZWO_MERIDIAN_TRACK_PASSED_ITEM_NAME, "Enable tracking passed meridian (to the limit)", false);
		ZWO_MERIDIAN_PROPERTY->hidden = true;
		// ---------------------------------------------------------------------------- ZWO_MERIDIAN_LIMIT
		ZWO_MERIDIAN_LIMIT_PROPERTY = indigo_init_number_property(NULL, device->name, ZWO_MERIDIAN_LIMIT_PROPERTY_NAME, MOUNT_ADVANCED_GROUP, "Meridian limit", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (ZWO_MERIDIAN_LIMIT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(ZWO_MERIDIAN_LIMIT_ITEM, ZWO_MERIDIAN_LIMIT_ITEM_NAME, "Limit (°) (<0° before meridian)", -15, 15, 0, 0);
		ZWO_MERIDIAN_LIMIT_PROPERTY->hidden = true;
		// --------------------------------------------------------------------------------
		ADDITIONAL_INSTANCES_PROPERTY->hidden = device->base_device != NULL;
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return mount_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result mount_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(MOUNT_MODE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(ZWO_BUZZER_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(ZWO_MAX_SLEW_SPEED_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(ZWO_MERIDIAN_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(ZWO_MERIDIAN_LIMIT_PROPERTY);
	}
	return indigo_mount_enumerate_properties(device, client, property);
}

static indigo_result mount_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CONNECTION
		if (indigo_ignore_connection_change(device, property))
			return INDIGO_OK;
		indigo_property_copy_values(CONNECTION_PROPERTY, property, false);
		CONNECTION_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, CONNECTION_PROPERTY, NULL);
		indigo_execute_handler(device, mount_connect_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_ALIGNMENT_RESET_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_ALIGNMENT_RESET
		indigo_property_copy_values(MOUNT_ALIGNMENT_RESET_PROPERTY, property, false);
		if (MOUNT_ALIGNMENT_RESET_ITEM->sw.value) {
			MOUNT_ALIGNMENT_RESET_PROPERTY->state = INDIGO_BUSY_STATE;
			indigo_update_property(device, MOUNT_ALIGNMENT_RESET_PROPERTY, NULL);
			indigo_execute_handler(device, mount_clear_alignmnet_callback);
		}
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_HOME_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_HOME
		if (ASI_PARKED) {
			indigo_update_property(device, MOUNT_HOME_PROPERTY, "Mount is parked");
			return INDIGO_OK;
		}
		indigo_property_copy_values(MOUNT_HOME_PROPERTY, property, false);
		if (MOUNT_HOME_ITEM->sw.value) {
			MOUNT_HOME_PROPERTY->state = INDIGO_BUSY_STATE;
			indigo_update_property(device, MOUNT_HOME_PROPERTY, NULL);
			indigo_execute_handler(device, mount_home_callback);
		}
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_PARK_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_PARK
		if (MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE) {
			return INDIGO_OK;
		}
		indigo_property_copy_values(MOUNT_PARK_PROPERTY, property, false);
		MOUNT_PARK_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_PARK_PROPERTY, NULL);
		indigo_execute_handler(device, mount_park_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_PARK_SET_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_PARK_SET
		indigo_property_copy_values(MOUNT_PARK_SET_PROPERTY, property, false);
		if (MOUNT_PARK_SET_CURRENT_ITEM->sw.value) {
			MOUNT_PARK_SET_PROPERTY->state = INDIGO_BUSY_STATE;
			indigo_update_property(device, MOUNT_PARK_SET_PROPERTY, NULL);
			indigo_execute_handler(device, mount_park_set_callback);
		}
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_GEOGRAPHIC_COORDINATES
		indigo_property_copy_values(MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY, property, false);
		MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY, NULL);
		indigo_execute_handler(device, mount_geo_coords_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_EQUATORIAL_COORDINATES_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_EQUATORIAL_COORDINATES
		if (ASI_PARKED) {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_coordinates(device, "Mount is parked");
			return INDIGO_OK;
		}
		PRIVATE_DATA->motioned = false; // WTF?
		indigo_property_copy_targets(MOUNT_EQUATORIAL_COORDINATES_PROPERTY, property, false);
		// Update to busy moved to callback to avoid race condition with position timer
		indigo_execute_handler(device, mount_eq_coords_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_ABORT_MOTION_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_ABORT_MOTION
		PRIVATE_DATA->motioned = true; // WTF?
		indigo_property_copy_values(MOUNT_ABORT_MOTION_PROPERTY, property, false);
		MOUNT_ABORT_MOTION_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_ABORT_MOTION_PROPERTY, NULL);
		indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, mount_abort_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_MOTION_DEC_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_MOTION_DEC
		if (ASI_PARKED) {
			MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, MOUNT_MOTION_DEC_PROPERTY, "Mount is parked");
			return INDIGO_OK;
		}
		indigo_property_copy_values(MOUNT_MOTION_DEC_PROPERTY, property, false);
		MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_MOTION_DEC_PROPERTY, NULL);
		indigo_execute_handler(device, mount_motion_dec_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_MOTION_RA_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_MOTION_RA
		if (ASI_PARKED) {
			MOUNT_MOTION_RA_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, MOUNT_MOTION_RA_PROPERTY, "Mount is parked");
			return INDIGO_OK;
		}
		indigo_property_copy_values(MOUNT_MOTION_RA_PROPERTY, property, false);
		MOUNT_MOTION_RA_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_MOTION_RA_PROPERTY, NULL);
		indigo_execute_handler(device, mount_motion_ra_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_SET_HOST_TIME_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_SET_HOST_TIME_PROPERTY
		indigo_property_copy_values(MOUNT_SET_HOST_TIME_PROPERTY, property, false);
		MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_SET_HOST_TIME_PROPERTY, NULL);
		indigo_execute_handler(device, mount_set_host_time_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_UTC_TIME_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_UTC_TIME_PROPERTY
		indigo_property_copy_values(MOUNT_UTC_TIME_PROPERTY, property, false);
		MOUNT_UTC_TIME_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_UTC_TIME_PROPERTY, NULL);
		indigo_execute_handler(device, mount_set_utc_time_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_TRACKING_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_TRACKING
		if (ASI_PARKED) {
			MOUNT_TRACKING_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, MOUNT_TRACKING_PROPERTY, "Mount is parked");
			return INDIGO_OK;
		}
		// taken from the request: the position poll may change the items before BUSY is set; the copy
		// of a one-of-many switch clears the items a request with items does not name, so a missing ON
		// is OFF, and keeps them for a request without items
		PRIVATE_DATA->tracking_request = property->count == 0 && MOUNT_TRACKING_ON_ITEM->sw.value;
		for (int i = 0; i < property->count; i++) {
			if (!strcmp(property->items[i].name, MOUNT_TRACKING_ON_ITEM_NAME)) {
				PRIVATE_DATA->tracking_request = property->items[i].sw.value;
			}
		}
		indigo_property_copy_values(MOUNT_TRACKING_PROPERTY, property, false);
		MOUNT_TRACKING_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_TRACKING_PROPERTY, NULL);
		indigo_execute_handler(device, mount_tracking_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_TRACK_RATE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_TRACK_RATE
		indigo_property_copy_values(MOUNT_TRACK_RATE_PROPERTY, property, false);
		MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_TRACK_RATE_PROPERTY, NULL);
		indigo_execute_handler(device, mount_track_rate_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_GUIDE_RATE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- MOUNT_GUIDE_RATE
		indigo_property_copy_values(MOUNT_GUIDE_RATE_PROPERTY, property, false);
		MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, MOUNT_GUIDE_RATE_PROPERTY, NULL);
		indigo_execute_handler(device, mount_guide_rate_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(ZWO_BUZZER_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- ZWO_BUZZER
		indigo_property_copy_values(ZWO_BUZZER_PROPERTY, property, false);
		ZWO_BUZZER_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, ZWO_BUZZER_PROPERTY, NULL);
		indigo_execute_handler(device, zwo_buzzer_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(ZWO_MAX_SLEW_SPEED_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- ZWO_MAX_SLEW_SPEED
		indigo_property_copy_values(ZWO_MAX_SLEW_SPEED_PROPERTY, property, false);
		ZWO_MAX_SLEW_SPEED_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, ZWO_MAX_SLEW_SPEED_PROPERTY, NULL);
		indigo_set_timer(device, 0, zwo_max_slew_speed_callback, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(ZWO_MERIDIAN_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- ZWO_MERIDIAN
		indigo_property_copy_values(ZWO_MERIDIAN_PROPERTY, property, false);
		ZWO_MERIDIAN_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, ZWO_MERIDIAN_PROPERTY, NULL);
		indigo_execute_handler(device, zwo_meridian_action_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(ZWO_MERIDIAN_LIMIT_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- ZWO_MERIDIAN_LIMIT
		indigo_property_copy_values(ZWO_MERIDIAN_LIMIT_PROPERTY, property, false);
		ZWO_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, ZWO_MERIDIAN_LIMIT_PROPERTY, NULL);
		indigo_execute_handler(device, zwo_meridian_limit_callback);
		return INDIGO_OK;
	} else if (indigo_property_match(CONFIG_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CONFIG
		if (indigo_switch_match(CONFIG_SAVE_ITEM, property)) {
			indigo_save_property(device, NULL, MOUNT_EPOCH_PROPERTY);
		}
		// --------------------------------------------------------------------------------
	}
	return indigo_mount_change_property(device, client, property);
}

static indigo_result mount_detach(indigo_device *device) {
	assert(device != NULL);
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		mount_connect_callback(device);
	}
	indigo_release_property(MOUNT_MODE_PROPERTY);
	indigo_release_property(ZWO_BUZZER_PROPERTY);
	indigo_release_property(ZWO_MAX_SLEW_SPEED_PROPERTY);
	indigo_release_property(ZWO_MERIDIAN_PROPERTY);
	indigo_release_property(ZWO_MERIDIAN_LIMIT_PROPERTY);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_mount_detach(device);
}

// -------------------------------------------------------------------------------- INDIGO guider device implementation

static indigo_result guider_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);

	if (indigo_guider_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return indigo_guider_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static void guider_connect_callback(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool result = true;
		const char *error_message = NULL;
		if (PRIVATE_DATA->device_count++ == 0) {
			result = asi_open(device->master_device, &error_message);
		}
		if (result) {
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			char response[128];
			if (asi_command(device, ":GVP#", response, sizeof(response) - 1, 0)) {
				INDIGO_DRIVER_LOG(DRIVER_NAME, "Product: '%s'", response);
				strncpy(PRIVATE_DATA->product, response, 64);
				if (!strncmp(PRIVATE_DATA->product, "AM", 2) && isdigit(PRIVATE_DATA->product[2])) {
					GUIDER_GUIDE_NORTH_ITEM->number.max =
					GUIDER_GUIDE_SOUTH_ITEM->number.max =
					GUIDER_GUIDE_EAST_ITEM->number.max =
					GUIDER_GUIDE_WEST_ITEM->number.max = 3000;
				}
			}
		} else {
			if (error_message != NULL) {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s (%s)", device->name, DEVICE_PORT_ITEM->text.value, error_message);
			}
			if (--PRIVATE_DATA->device_count <= 0) {
				asi_close(device->master_device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		if (--PRIVATE_DATA->device_count <= 0) {
			asi_close(device->master_device);
		}
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_guider_change_property(device, NULL, CONNECTION_PROPERTY);
}

static void guider_guide_dec_finish_callback(indigo_device *device) {
	GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.value = 0;
	GUIDER_GUIDE_DEC_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, GUIDER_GUIDE_DEC_PROPERTY, NULL);
}

static void guider_guide_dec_callback(indigo_device *device) {
	int north = (int)GUIDER_GUIDE_NORTH_ITEM->number.value;
	int south = (int)GUIDER_GUIDE_SOUTH_ITEM->number.value;
	asi_guide_dec(device, north, south);
	if (north > 0) {
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT, ((double)north) / 1000.0, guider_guide_dec_finish_callback);
	} else if (south > 0) {
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT, ((double)south) / 1000.0, guider_guide_dec_finish_callback);
	} else {
		guider_guide_dec_finish_callback(device);
	}
}

static void guider_guide_ra_finish_callback(indigo_device *device) {
	GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.value = 0;
	GUIDER_GUIDE_RA_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, GUIDER_GUIDE_RA_PROPERTY, NULL);
}

static void guider_guide_ra_callback(indigo_device *device) {
	int west = (int)GUIDER_GUIDE_WEST_ITEM->number.value;
	int east = (int)GUIDER_GUIDE_EAST_ITEM->number.value;
	asi_guide_ra(device, west, east);
	if (west > 0) {
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT, ((double)west) / 1000.0, guider_guide_ra_finish_callback);
	} else if (east > 0) {
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT, ((double)east) / 1000.0, guider_guide_ra_finish_callback);
	} else {
		guider_guide_ra_finish_callback(device);
	}
}

static indigo_result guider_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CONNECTION
		indigo_property_copy_values(CONNECTION_PROPERTY, property, false);
		CONNECTION_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, CONNECTION_PROPERTY, NULL);
		indigo_execute_handler(device, guider_connect_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(GUIDER_GUIDE_DEC_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- GUIDER_GUIDE_DEC
		indigo_property_copy_values(GUIDER_GUIDE_DEC_PROPERTY, property, false);
		GUIDER_GUIDE_DEC_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, GUIDER_GUIDE_DEC_PROPERTY, NULL);
		indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, guider_guide_dec_callback);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(GUIDER_GUIDE_RA_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- GUIDER_GUIDE_RA
		indigo_property_copy_values(GUIDER_GUIDE_RA_PROPERTY, property, false);
		GUIDER_GUIDE_RA_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, GUIDER_GUIDE_RA_PROPERTY, NULL);
		indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, guider_guide_ra_callback);
		return INDIGO_OK;
		// --------------------------------------------------------------------------------
	}
	return indigo_guider_change_property(device, client, property);
}

static indigo_result guider_detach(indigo_device *device) {
	assert(device != NULL);
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		guider_connect_callback(device);
	}
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_guider_detach(device);
}

// --------------------------------------------------------------------------------

static asi_private_data *private_data = NULL;

static indigo_device *mount = NULL;
static indigo_device *mount_guider = NULL;

indigo_result indigo_mount_asi(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device mount_template = INDIGO_DEVICE_INITIALIZER(
		MOUNT_ASI_NAME,
		mount_attach,
		mount_enumerate_properties,
		mount_change_property,
		NULL,
		mount_detach
	);

	static indigo_device_match_pattern patterns[1] = {0};
	patterns[0].vendor_id = 0x03C3;
	patterns[0].product_id = 0x4001;
	INDIGO_REGISER_MATCH_PATTERNS(mount_template, patterns, 1);

	static indigo_device mount_guider_template = INDIGO_DEVICE_INITIALIZER(
		MOUNT_ASI_GUIDER_NAME,
		guider_attach,
		indigo_guider_enumerate_properties,
		guider_change_property,
		NULL,
		guider_detach
	);

	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

	SET_DRIVER_INFO(info, "ZWO AM Mount", __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch (action) {
		case INDIGO_DRIVER_INIT:
			last_action = action;
			tzset();
			private_data = indigo_safe_malloc(sizeof(asi_private_data));
			mount = indigo_safe_malloc_copy(sizeof(indigo_device), &mount_template);
			mount->private_data = private_data;
			mount->master_device = mount;
			indigo_attach_device(mount);
			mount_guider = indigo_safe_malloc_copy(sizeof(indigo_device), &mount_guider_template);
			mount_guider->private_data = private_data;
			mount_guider->master_device = mount;
			indigo_attach_device(mount_guider);
			break;

		case INDIGO_DRIVER_SHUTDOWN:
			VERIFY_NOT_CONNECTED(mount);
			VERIFY_NOT_CONNECTED(mount_guider);
			last_action = action;
			if (mount != NULL) {
				indigo_detach_device(mount);
				free(mount);
				mount = NULL;
			}
			if (mount_guider != NULL) {
				indigo_detach_device(mount_guider);
				free(mount_guider);
				mount_guider = NULL;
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
