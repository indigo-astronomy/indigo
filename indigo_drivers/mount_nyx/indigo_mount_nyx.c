// Copyright (c) 2022-2026 Rumen G. Bogdanovski
// All rights reserved.

// You may use this software under the terms of 'INDIGO Astronomy
// open-source license' (see LICENSE.md).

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

// This file generated from indigo_mount_nyx.driver

#pragma mark - Includes

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>

//+ include

#include <ctype.h>

//- include

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_mount_driver.h>
#include <indigo/indigo_align.h>
#include <indigo/indigo_guider_driver.h>
#include <indigo/indigo_uni_io.h>

#include "indigo_mount_nyx.h"

#pragma mark - Common definitions

#define DRIVER_VERSION       0x03000005
#define DRIVER_NAME          "indigo_mount_nyx"
#define DRIVER_LABEL         "PegasusAstro NYX Mount"
#define MOUNT_DEVICE_NAME    "Mount PegasusAstro NYX"
#define GUIDER_DEVICE_NAME   "Mount PegasusAstro NYX (guider)"
#define PRIVATE_DATA         ((nyx_private_data *)device->private_data)

//+ define

// the serial port runs at 115200 8N1
#define SERIAL_SPEED         115200
// default port of nyx:// URLs, a persistent command channel on firmware 1 (9996 - 9998) and 2 (9997, 9998)
#define TCP_PORT             9998
// time to wait for the first and for every next character of a reply [s]
#define REPLY_TIMEOUT        3.0
#define NEXT_BYTE_TIMEOUT    0.1
// firmware 1 may miss a command sent right after a reply [us]
#define FIRMWARE_1_DELAY     50000
// how often an open port is checked for removal [s]
#define PORT_WATCH_INTERVAL  0.1
// a goto or home the mount accepted but did not start within this time failed, a park may need longer [s]
#define START_TIMEOUT        5.0
#define PARK_START_TIMEOUT   10.0
// The mount may be in motion for a moment after a guide pulse has ended and refuses a goto then (seen 7 ms after the
// end, it was free after 19 ms). The goto is repeated every GOTO_RETRY_DELAY for GOTO_RETRY_TIME. [us, s]
#define GOTO_RETRY_DELAY     50000
#define GOTO_RETRY_TIME      0.5
// how long after an accepted unpark the mount may still tell that it is parked [s]
#define UNPARK_TIME          10.0
// A slew has to move the reported position by SLEW_PROGRESS in every SLEW_PROGRESS_TIME and to end within SLEW_LIMIT.
// The progress is twice what the sky adds to the position of a mount that stands with its tracking off (0.25 deg), and
// any goto speed and home search is far above it, also with the goto speed set to one half. SLEW_LIMIT is more than
// two turns of an axis at 1 deg/s and ends a slew that moves, but never arrives. [deg, s, s]
#define SLEW_PROGRESS        0.5
#define SLEW_PROGRESS_TIME   60.0
#define SLEW_LIMIT           900.0
// a mount that still slews this long after :Q#, which has no reply, did not get it; it slows down in less [s]
#define STOP_TIMEOUT         5.0
// a goto that ends farther from its target failed [deg]
#define TARGET_TOLERANCE     0.1
// :GU# may still answer n for a moment after a goto ended, a mount that does so longer does not track by itself [s]
#define TRACKING_START_TIME  1.0
// failed polls in a row after which a running operation is reported as failed
#define POLL_RETRIES         2
// a mount clock before January 1, 2001 has never been set
#define FIRST_VALID_TIME     978310800

//- define

#pragma mark - Property definitions

#define X_MOUNT_MODE_PROPERTY             (PRIVATE_DATA->x_mount_mode_property)
#define X_MOUNT_MODE_EQUATORIAL_ITEM      (X_MOUNT_MODE_PROPERTY->items + 0)
#define X_MOUNT_MODE_ALTAZ_ITEM           (X_MOUNT_MODE_PROPERTY->items + 1)

#define X_MOUNT_MODE_PROPERTY_NAME        "X_MOUNT_MODE"
#define X_MOUNT_MODE_EQUATORIAL_ITEM_NAME "EQUATORIAL"
#define X_MOUNT_MODE_ALTAZ_ITEM_NAME      "ALTAZ"

#define X_MERIDIAN_LIMIT_PROPERTY       (PRIVATE_DATA->x_meridian_limit_property)
#define X_MERIDIAN_LIMIT_EAST_ITEM      (X_MERIDIAN_LIMIT_PROPERTY->items + 0)
#define X_MERIDIAN_LIMIT_WEST_ITEM      (X_MERIDIAN_LIMIT_PROPERTY->items + 1)

#define X_MERIDIAN_LIMIT_PROPERTY_NAME  "X_MERIDIAN_LIMIT"
#define X_MERIDIAN_LIMIT_EAST_ITEM_NAME "EAST"
#define X_MERIDIAN_LIMIT_WEST_ITEM_NAME "WEST"

#pragma mark - Private data definition

typedef struct {
	int count;
	indigo_uni_handle *handle;
	indigo_property *x_mount_mode_property;
	indigo_property *x_meridian_limit_property;
	//+ data
	// checks the open port every PORT_WATCH_INTERVAL, so its removal disconnects an idle mount at once
	indigo_timer *port_watch_timer;
	char response[128];
	char product[INDIGO_NAME_SIZE];
	char firmware[INDIGO_NAME_SIZE];
	// firmware 1 answers the tracking rate commands, firmware 2 does not
	bool firmware_1;
	// the last :GU# state, slewing is a goto, park or home in progress
	bool tracking, at_home, parked, parking, slewing;
	// an unpark was accepted and the mount has not told yet that it is not parked, it is believed until then (0 for none)
	double unpark_deadline;
	// a meridian flip pauses at home until the user continues it, firmware 1 only
	bool waiting;
	// the tracking rate (Q, S, L or K) in that state, 0 if it does not tell
	char reported_rate;
	// the controller error in that state, '0' for none
	char error;
	// the last tracking rate the mount confirmed, not known when a rate command failed or the mount does not tell
	char track_rate;
	bool track_rate_known;
	int guide_rate;
	// the direction of the running manual motion, 0 for none
	char motion_ra, motion_dec;
	// a goto was started by the driver, it was seen moving, it ended and its arrival is judged on the next position
	bool goto_issued, goto_moving, goto_settling;
	double goto_deadline, goto_ra, goto_dec;
	// the goto has to end with the mount tracking, which the driver starts when the mount did not by the deadline (0 before
	// the end of the goto); once the goto is over it is left true only if the tracking has to be started
	bool goto_tracks;
	double tracking_deadline;
	int position_failures, state_failures;
	bool position_failed;
	bool park_issued, park_moving;
	double park_deadline;
	bool home_issued, home_moving;
	double home_deadline;
	// the motion was aborted and the mount still slows down, until the deadline
	bool stopping;
	double stop_deadline;
	// the aborted slew went on after the deadline, it ends ALERT whenever it ends
	bool stop_failed;
	// the start of the slew the mount reports (0 for none), and when and where its last progress was seen
	double slew_started, progress_time, progress_ra, progress_dec;
	// a slew that took too long was given up, the mount still reports it; another one requested now is watched again
	bool abandoned;
	// the fault the client was told about ('0' for none), and whether it is the reason of the ALERT
	char shown_error;
	bool fault_alert;
	// the requested MOUNT_UTC_TIME, the offset is in minutes east of UTC
	time_t utc_secs;
	int utc_offset;
	//- data
} nyx_private_data;

#pragma mark - Low level code

//+ code

static void mount_connection_handler(indigo_device *device);
static void guider_connection_handler(indigo_device *device);
static void mount_equatorial_coordinates_handler(indigo_device *device);
static void mount_motion_ra_handler(indigo_device *device);
static void mount_motion_dec_handler(indigo_device *device);
static void mount_park_handler(indigo_device *device);
static void mount_home_handler(indigo_device *device);

// ---------------------------------------------------------------------  connection

static void nyx_close(indigo_device *device) {
	// the watch is stopped first, so it never sees a closed handle
	indigo_cancel_timer_sync(device->master_device, &PRIVATE_DATA->port_watch_timer);
	if (PRIVATE_DATA->handle != NULL) {
		indigo_uni_close(&PRIVATE_DATA->handle);
		INDIGO_DRIVER_LOG(DRIVER_NAME, "Disconnected from the mount");
	}
}

// Runs the regular disconnection of a device that shared the lost port and then publishes ALERT for the loss.
static void nyx_connection_lost(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
	if (atoi(INFO_DEVICE_INTERFACE_ITEM->text.value) & INDIGO_INTERFACE_MOUNT) {
		mount_connection_handler(device);
	} else {
		guider_connection_handler(device);
	}
	CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
	indigo_update_property(device, CONNECTION_PROPERTY, "Connection to %s lost", MASTER_DEVICE_CONTEXT->device_port_property->items[0].text.value);
}

// The connection is lost (indigo_uni_is_connection_lost(): a serial device that is gone, an error left on the
// port, a connection reset or closed by the mount): the port is closed and every connected device sharing it,
// the mount and the guider, disconnects with ALERT. A missing or garbled reply is not a loss.
static bool nyx_validate_handle(indigo_device *device) {
	if (PRIVATE_DATA->handle == NULL) {
		return false;
	}
	if (indigo_uni_is_connection_lost(PRIVATE_DATA->handle)) {
		nyx_close(device);
		indigo_device *master = device->master_device;
		indigo_device *slaves[8];
		int count = indigo_query_slave_devices(master, slaves, 7);
		indigo_execute_handler(master, nyx_connection_lost);
		for (int i = 0; i < count; i++) {
			indigo_execute_handler(slaves[i], nyx_connection_lost);
		}
		return false;
	}
	return true;
}

static void nyx_port_removed_handler(indigo_device *device) {
	nyx_validate_handle(device);
}

// Runs on a timer thread, so a command in progress does not delay it. It reads and writes nothing, the port is
// closed on the device queue, where the handler checks it again.
static void nyx_port_watch_callback(indigo_device *device) {
	if (indigo_uni_is_connection_lost(PRIVATE_DATA->handle)) {
		indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, nyx_port_removed_handler);
	} else {
		indigo_reschedule_timer(device, PORT_WATCH_INTERVAL, &PRIVATE_DATA->port_watch_timer);
	}
}

// ---------------------------------------------------------------------  command helpers

static bool nyx_vsend(indigo_device *device, const char *format, va_list args) {
	if (!nyx_validate_handle(device) || indigo_uni_discard(PRIVATE_DATA->handle) < 0) {
		return false;
	}
	return indigo_uni_vprintf(PRIVATE_DATA->handle, format, args) > 0;
}

// A command without a reply.
static bool nyx_send(indigo_device *device, const char *format, ...) {
	va_list args;
	va_start(args, format);
	bool result = nyx_vsend(device, format, args);
	va_end(args);
	if (!result) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to send %s", format);
		nyx_validate_handle(device);
	}
	return result;
}

// Reads the first character of a reply to PRIVATE_DATA->response. The line end firmware 2 adds to every reply and the
// '#' that follows some digits may still arrive after the next command was sent, they never start a reply.
static bool nyx_read_first(indigo_device *device) {
	return indigo_uni_read_section2(PRIVATE_DATA->handle, PRIVATE_DATA->response, 1, NULL, "\r\n#", INDIGO_DELAY(REPLY_TIMEOUT), INDIGO_DELAY(REPLY_TIMEOUT)) == 1;
}

// A command answered by one digit, with or without '#'. Returns the digit or -1.
static int nyx_digit(indigo_device *device, const char *format, ...) {
	va_list args;
	va_start(args, format);
	bool result = nyx_vsend(device, format, args);
	va_end(args);
	if (result && nyx_read_first(device) && isdigit((unsigned char)*PRIVATE_DATA->response)) {
		if (PRIVATE_DATA->firmware_1) {
			indigo_usleep(FIRMWARE_1_DELAY);
		}
		return *PRIVATE_DATA->response - '0';
	}
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "No valid reply to %s", format);
	nyx_validate_handle(device);
	return -1;
}

// A command answered by text ending with '#', it is left without '#' in PRIVATE_DATA->response.
static bool nyx_text(indigo_device *device, const char *format, ...) {
	char *response = PRIVATE_DATA->response;
	va_list args;
	va_start(args, format);
	bool result = nyx_vsend(device, format, args);
	va_end(args);
	if (result && nyx_read_first(device)) {
		long length = indigo_uni_read_section2(PRIVATE_DATA->handle, response + 1, sizeof(PRIVATE_DATA->response) - 2, "#", "\r\n", INDIGO_DELAY(NEXT_BYTE_TIMEOUT), INDIGO_DELAY(NEXT_BYTE_TIMEOUT));
		if (length > 0 && response[length] == '#') {
			response[length] = 0;
			if (PRIVATE_DATA->firmware_1) {
				indigo_usleep(FIRMWARE_1_DELAY);
			}
			return true;
		}
	}
	*response = 0;
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "No valid reply to %s", format);
	nyx_validate_handle(device);
	return false;
}

static bool nyx_open(indigo_device *device, const char **error_message) {
	char *name = DEVICE_PORT_ITEM->text.value;
	if (indigo_uni_is_url(name, "nyx")) {
		PRIVATE_DATA->handle = indigo_uni_open_url(name, TCP_PORT, INDIGO_TCP_HANDLE, INDIGO_LOG_DEBUG);
		if (PRIVATE_DATA->handle != NULL) {
			indigo_uni_set_socket_nodelay_option(PRIVATE_DATA->handle);
		}
	} else {
		PRIVATE_DATA->handle = indigo_uni_open_serial_with_speed2(name, SERIAL_SPEED, INDIGO_LOG_DEBUG, error_message);
	}
	if (PRIVATE_DATA->handle == NULL) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to connect to %s", name);
		return false;
	}
	// All models answer a product name that starts with NYX. A port just opened may lose the first command, and the
	// firmware is not known yet, so its delay is kept.
	PRIVATE_DATA->firmware_1 = true;
	if (!nyx_text(device, ":GVP#") && !nyx_text(device, ":GVP#")) {
		*error_message = "No reply from the mount";
	} else if (strncmp(PRIVATE_DATA->response, "NYX", 3)) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Unsupported product '%s'", PRIVATE_DATA->response);
		*error_message = "Not a PegasusAstro NYX mount";
	} else {
		INDIGO_COPY_NAME(PRIVATE_DATA->product, PRIVATE_DATA->response);
		if ((nyx_text(device, ":GVN#") || nyx_text(device, ":GVN#")) && isdigit((unsigned char)*PRIVATE_DATA->response)) {
			INDIGO_COPY_NAME(PRIVATE_DATA->firmware, PRIVATE_DATA->response);
			PRIVATE_DATA->firmware_1 = atoi(PRIVATE_DATA->firmware) < 2;
			INDIGO_DRIVER_LOG(DRIVER_NAME, "%s firmware %s connected to %s", PRIVATE_DATA->product, PRIVATE_DATA->firmware, name);
			// a line end left unread would hide a connection closed by the mount from the watch of an idle guider
			indigo_uni_discard(PRIVATE_DATA->handle);
			indigo_set_timer(device->master_device, PORT_WATCH_INTERVAL, nyx_port_watch_callback, &PRIVATE_DATA->port_watch_timer);
			return true;
		}
		*error_message = "The firmware version can not be read";
	}
	nyx_close(device);
	return false;
}

// ---------------------------------------------------------------------  mount commands

// the reasons of a refused :MS# or :CM#
static const char *nyx_refusal(int code) {
	static const char *reasons[] = {
		"No reply from the mount",
		"Target is below the horizon limit",
		"Target is above the overhead limit",
		"Controller in standby, or its date and time are not set",
		"Mount is parked",
		"Slew in progress",
		"Target is outside limits",
		"Hardware fault",
		"Mount is already in motion",
		"Unspecified error"
	};
	return reasons[code < 0 || code > 9 ? 9 : code];
}

// The fault at the end of the :GU# state, NULL for none. The codes are those of firmware 2, the document of firmware 1
// has none. '9' (date and time not set) is no fault: the clock is set at connect, and requests that need it are refused.
static const char *nyx_fault(indigo_device *device) {
	if (PRIVATE_DATA->firmware_1) {
		return NULL;
	}
	switch (PRIVATE_DATA->error) {
		case '0':
		case '9':
			return NULL;
		case '1':
			return "motor driver fault";
		case '2':
			return "below the horizon limit";
		case '3':
			return "end switch pressed";
		case '4':
		case '5':
		case '6':
			return "axis limit reached";
		case '7':
			return "meridian limit reached";
		case '8':
			return "above the overhead limit";
		case '?':
			return "settings memory does not answer";
		default:
			return "controller error";
	}
}

// [s]DD*MM:SS.SSS, HH:MM:SS.SSSS and their shorter forms
static bool nyx_parse_angle(const char *text, double limit, double *value) {
	int whole, minutes;
	char separator;
	const char *digits = *text == '-' || *text == '+' ? text + 1 : text;
	if (!isdigit((unsigned char)*digits) || sscanf(digits, "%d%c%d", &whole, &separator, &minutes) != 3 || minutes < 0 || minutes > 59) {
		return false;
	}
	double angle = indigo_stod((char *)text);
	if (fabs(angle) > limit) {
		return false;
	}
	*value = angle;
	return true;
}

static bool nyx_read_angle(indigo_device *device, const char *command, double limit, double *value) {
	if (!nyx_text(device, command)) {
		return false;
	}
	if (!nyx_parse_angle(PRIVATE_DATA->response, limit, value)) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Unexpected reply '%s' to %s", PRIVATE_DATA->response, command);
		return false;
	}
	return true;
}

static bool nyx_read_integer(indigo_device *device, const char *command, int *value) {
	char *end;
	if (!nyx_text(device, command)) {
		return false;
	}
	long result = strtol(PRIVATE_DATA->response, &end, 10);
	if (end == PRIVATE_DATA->response) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Unexpected reply '%s' to %s", PRIVATE_DATA->response, command);
		return false;
	}
	*value = (int)result;
	return true;
}

// The position the mount reports in the high precision format, converted to J2000.
static bool nyx_read_position(indigo_device *device) {
	double ra, dec;
	if (!nyx_read_angle(device, ":GRH#", 24, &ra) || !nyx_read_angle(device, ":GDH#", 90, &dec)) {
		return false;
	}
	indigo_eq_to_j2k(MOUNT_EPOCH_ITEM->number.value, &ra, &dec);
	MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value = ra;
	MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value = dec;
	return true;
}

// :GU# answers one letter for every condition that is true, followed by the pulse guide rate, the rate of the move
// commands and the error: n not tracking, N no goto, one of p not parked, I parking, P parked and F park failed, H at
// home, h slewing home, ( lunar, O solar and k King rate, none of them is sidereal. Firmware 2 leaves the rate out while
// tracking is corrected for refraction or the pointing model (r or t). With firmware 1 a meridian flip can wait at home (w)
// until the user continues it, that is a part of the goto. Firmware 2 does not pause there.
static bool nyx_read_state(indigo_device *device) {
	if (!nyx_text(device, ":GU#")) {
		return false;
	}
	char *state = PRIVATE_DATA->response;
	size_t length = strlen(state);
	if (length < 4 || strcspn(state, "pIPF") >= length - 3) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Unexpected reply '%s' to :GU#", state);
		return false;
	}
	PRIVATE_DATA->error = state[length - 1];
	state[length - 3] = 0;
	PRIVATE_DATA->tracking = strchr(state, 'n') == NULL;
	PRIVATE_DATA->at_home = strchr(state, 'H') != NULL;
	// the guider reads parked on another thread, so it is set once
	bool parked = strchr(state, 'P') != NULL;
	if (!parked || indigo_monotonic_time() > PRIVATE_DATA->unpark_deadline) {
		PRIVATE_DATA->unpark_deadline = 0;
	} else {
		parked = false;
	}
	PRIVATE_DATA->parked = parked;
	PRIVATE_DATA->parking = strchr(state, 'I') != NULL;
	PRIVATE_DATA->waiting = PRIVATE_DATA->firmware_1 && strchr(state, 'w') != NULL;
	PRIVATE_DATA->slewing = strchr(state, 'N') == NULL || strchr(state, 'h') != NULL || PRIVATE_DATA->parking || PRIVATE_DATA->waiting;
	if (strchr(state, '(') != NULL) {
		PRIVATE_DATA->reported_rate = 'L';
	} else if (strchr(state, 'O') != NULL) {
		PRIVATE_DATA->reported_rate = 'S';
	} else if (strpbrk(state, "kK") != NULL) {
		PRIVATE_DATA->reported_rate = 'K';
	} else {
		PRIVATE_DATA->reported_rate = strpbrk(state, "rt") != NULL ? 0 : 'Q';
	}
	return true;
}

static bool nyx_set_target(indigo_device *device, double ra, double dec) {
	char text[32];
	// rounded here, 24:00:00 is not a right ascension
	ra = fmod(round(ra * 3600), 24 * 3600) / 3600;
	return nyx_digit(device, ":Sr%s#", indigo_dtos_r(ra, "%02d:%02d:%02.0f", text, sizeof(text))) == 1 && nyx_digit(device, ":Sd%s#", indigo_dtos_r(dec, "%+03d*%02d:%02.0f", text, sizeof(text))) == 1;
}

// Shows the tracking the driver has just switched. A request made meanwhile is left to its handler.
static void nyx_show_tracking(indigo_device *device) {
	if (MOUNT_TRACKING_PROPERTY->state != INDIGO_BUSY_STATE) {
		indigo_set_switch(MOUNT_TRACKING_PROPERTY, PRIVATE_DATA->tracking ? MOUNT_TRACKING_ON_ITEM : MOUNT_TRACKING_OFF_ITEM, true);
		INDIGO_UPDATE_PROPERTY_STATE(MOUNT_TRACKING_PROPERTY, INDIGO_OK_STATE, NULL);
	}
}

// A mount that was switched on and never tracked refuses every goto as in standby (3), although its date and time are set.
// Seen on a NYX-88 with firmware 2.1.1; no goto was refused so after a :Te#. That :Te# switches the motors on is our
// conclusion, no document says it. Returns true if the tracking was off and is on now, a refused :Te# is left to :MS#.
static bool nyx_start_tracking(indigo_device *device) {
	if (PRIVATE_DATA->tracking) {
		return false;
	}
	// the last poll may be older than an unpark or a change made elsewhere
	nyx_read_state(device);
	if (PRIVATE_DATA->tracking || PRIVATE_DATA->slewing || PRIVATE_DATA->parked || nyx_digit(device, ":Te#") != 1) {
		return false;
	}
	PRIVATE_DATA->tracking = true;
	nyx_show_tracking(device);
	return true;
}

// The tracking is switched on for a goto, and off again if the mount refuses the goto or it is aborted before it starts.
// :MS# answers 0 when the goto starts, otherwise the reason it was refused. A mount in motion (8) is asked again for a
// while, see GOTO_RETRY_TIME, but not when the driver itself moves it by hand: that ends only after this handler, which
// would hold up the stop. Returns the reason or NULL.
static const char *nyx_goto(indigo_device *device, double ra, double dec) {
	if (!nyx_set_target(device, ra, dec)) {
		return "Target refused by the mount";
	}
	bool manual = PRIVATE_DATA->motion_ra != 0 || PRIVATE_DATA->motion_dec != 0, aborted = false;
	bool started = !manual && nyx_start_tracking(device);
	double deadline = indigo_monotonic_time() + GOTO_RETRY_TIME;
	int result = nyx_digit(device, ":MS#");
	while (result == 8 && !manual && !aborted && indigo_monotonic_time() < deadline) {
		indigo_usleep(GOTO_RETRY_DELAY);
		// an abort requested meanwhile waits for the end of this handler, the goto must not start any more
		aborted = MOUNT_ABORT_MOTION_PROPERTY->state == INDIGO_BUSY_STATE && MOUNT_ABORT_MOTION_ITEM->sw.value;
		if (!aborted) {
			result = nyx_digit(device, ":MS#");
		}
	}
	// without a reply the goto may have started, the tracking is left on then
	if (started && result > 0 && nyx_digit(device, ":Td#") == 1) {
		PRIVATE_DATA->tracking = false;
		nyx_show_tracking(device);
	}
	return result == 0 ? NULL : aborted ? "Slew aborted" : nyx_refusal(result < 0 ? 0 : result);
}

// :CM# answers N/A# when the mount was synced and En# with an :MS# result otherwise. Returns the reason or NULL.
static const char *nyx_sync(indigo_device *device, double ra, double dec) {
	if (!nyx_set_target(device, ra, dec)) {
		return "Target refused by the mount";
	}
	if (!nyx_text(device, ":CM#")) {
		return nyx_refusal(0);
	}
	if (*PRIVATE_DATA->response == 'E') {
		int result = atoi(PRIVATE_DATA->response + 1);
		return nyx_refusal(result == 0 ? 9 : result);
	}
	return NULL;
}

static indigo_item *nyx_track_rate_item(indigo_device *device, char rate) {
	return rate == 'S' ? MOUNT_TRACK_RATE_SOLAR_ITEM : rate == 'L' ? MOUNT_TRACK_RATE_LUNAR_ITEM : rate == 'K' ? MOUNT_TRACK_RATE_KING_ITEM : MOUNT_TRACK_RATE_SIDEREAL_ITEM;
}

static char nyx_selected_track_rate(indigo_device *device) {
	return MOUNT_TRACK_RATE_SOLAR_ITEM->sw.value ? 'S' : MOUNT_TRACK_RATE_LUNAR_ITEM->sw.value ? 'L' : MOUNT_TRACK_RATE_KING_ITEM->sw.value ? 'K' : 'Q';
}

// Firmware 1 answers 1, firmware 2 nothing, there the rate is checked in :GU# when the state tells it.
static bool nyx_set_track_rate(indigo_device *device, char rate) {
	PRIVATE_DATA->track_rate_known = false;
	if (PRIVATE_DATA->firmware_1) {
		if (nyx_digit(device, ":T%c#", rate) != 1) {
			return false;
		}
	} else if (!nyx_send(device, ":T%c#", rate) || !nyx_read_state(device) || (PRIVATE_DATA->reported_rate != 0 && PRIVATE_DATA->reported_rate != rate)) {
		return false;
	}
	PRIVATE_DATA->track_rate = rate;
	PRIVATE_DATA->track_rate_known = true;
	return true;
}

// The rate at connect: :GU# if the state tells it, otherwise the frequency :GT# answers while the mount tracks, 60.0
// being one revolution in 24 hours. If neither does, the selected rate is sent before the first goto.
static void nyx_read_track_rate(indigo_device *device) {
	static const struct {
		char rate;
		double frequency;
	} rates[] = { { 'Q', 60.164 }, { 'S', 60.0 }, { 'L', 57.9 }, { 'K', 60.136 } };
	char rate = PRIVATE_DATA->reported_rate;
	PRIVATE_DATA->track_rate = nyx_selected_track_rate(device);
	PRIVATE_DATA->track_rate_known = false;
	if (rate == 0 && nyx_text(device, ":GT#")) {
		double frequency = indigo_atod(PRIVATE_DATA->response), nearest = 1;
		for (int i = 0; i < 4; i++) {
			if (fabs(frequency - rates[i].frequency) < nearest) {
				nearest = fabs(frequency - rates[i].frequency);
				rate = rates[i].rate;
			}
		}
	}
	if (rate != 0) {
		PRIVATE_DATA->track_rate = rate;
		PRIVATE_DATA->track_rate_known = true;
		indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, nyx_track_rate_item(device, rate), true);
	}
}

// The pulse guide rate is 0.25, 0.50 or 1.00 x sidereal for both axes.
static bool nyx_read_guide_rate(indigo_device *device) {
	if (!nyx_text(device, ":GX90#")) {
		return false;
	}
	double rate = indigo_atod(PRIVATE_DATA->response);
	if (rate < 0.01 || rate > 1) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Unexpected reply '%s' to :GX90#", PRIVATE_DATA->response);
		return false;
	}
	PRIVATE_DATA->guide_rate = (int)round(rate * 100);
	return true;
}

// The pulse guide rate is selected by the presets :R0#, :R1# and :R2#, which also set the rate of the move commands,
// so the preset of MOUNT_SLEW_RATE is sent before every move.
static bool nyx_set_guide_rate(indigo_device *device, int rate) {
	int preset = rate < 38 ? 0 : rate < 75 ? 1 : 2;
	return nyx_send(device, ":R%d#", preset) && nyx_read_guide_rate(device) && PRIVATE_DATA->guide_rate == (25 << preset);
}

static void nyx_show_guide_rate(indigo_device *device) {
	MOUNT_GUIDE_RATE_RA_ITEM->number.value = MOUNT_GUIDE_RATE_RA_ITEM->number.target = PRIVATE_DATA->guide_rate;
	MOUNT_GUIDE_RATE_DEC_ITEM->number.value = MOUNT_GUIDE_RATE_DEC_ITEM->number.target = PRIVATE_DATA->guide_rate;
}

// The presets of MOUNT_SLEW_RATE:
//   GUIDE     :R3#  2 x sidereal
//   CENTERING :R4#  8 x sidereal with firmware 1, 4 x with firmware 2
//   FIND      :R6#  64 x sidereal with firmware 1, 20 x with firmware 2
//   MAX       :R9#  the highest speed with firmware 1, the goto speed with firmware 2
// :R0# to :R2# are not used, they would change the pulse guide rate.
static bool nyx_move(indigo_device *device, char direction, char running) {
	int preset = MOUNT_SLEW_RATE_CENTERING_ITEM->sw.value ? 4 : MOUNT_SLEW_RATE_FIND_ITEM->sw.value ? 6 : MOUNT_SLEW_RATE_MAX_ITEM->sw.value ? 9 : 3;
	if (running != 0 && !nyx_send(device, ":Q%c#", running)) {
		return false;
	}
	return nyx_send(device, ":R%d#", preset) && nyx_send(device, ":M%c#", direction);
}

// The minutes past the meridian the mount tracks on the east and west side of the pier.
static bool nyx_read_meridian_limits(indigo_device *device) {
	int east, west;
	if (!nyx_read_integer(device, ":GXE9#", &east) || !nyx_read_integer(device, ":GXEA#", &west)) {
		return false;
	}
	X_MERIDIAN_LIMIT_EAST_ITEM->number.value = X_MERIDIAN_LIMIT_EAST_ITEM->number.target = east;
	X_MERIDIAN_LIMIT_WEST_ITEM->number.value = X_MERIDIAN_LIMIT_WEST_ITEM->number.target = west;
	return true;
}

// The longitude is positive to the west in the protocol and positive to the east in INDIGO.
static bool nyx_read_site(indigo_device *device) {
	double latitude, longitude;
	if (!nyx_read_angle(device, ":GtH#", 90, &latitude) || !nyx_read_angle(device, ":GgH#", 360, &longitude)) {
		return false;
	}
	MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value = MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.target = latitude;
	MOUNT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value = MOUNT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.target = fmod(720 - longitude, 360);
	return true;
}

static bool nyx_set_site(indigo_device *device, double latitude, double longitude) {
	char text[32];
	// west positive, rounded here to send 0 instead of 360 degrees
	double west = fmod(round((360 - longitude) * 3600), 360 * 3600) / 3600;
	return nyx_digit(device, ":St%s#", indigo_dtos_r(latitude, "%+03d*%02d:%02.0f", text, sizeof(text))) == 1 && nyx_digit(device, ":Sg%s#", indigo_dtos_r(west, "%03d*%02d:%02.0f", text, sizeof(text))) == 1;
}

// ---------------------------------------------------------------------  date and time

// UTC offsets are kept in minutes east of UTC, zones of 30 and 45 minutes are allowed. The mount uses the opposite
// sign, the time added to the local time to get UTC.
static int nyx_host_utc_offset(void) {
	return (int)(-indigo_get_timezone() / 60) + indigo_get_dst_state() * 60;
}

// :SG goes first, the mount converts the local date and time it is given to UTC with the offset it holds.
// The year has two digits, firmware 1.32.1 shows 2020 after a four digit 2026.
static bool nyx_set_utc(indigo_device *device, time_t secs, int offset) {
	time_t local = secs + offset * 60;
	struct tm tm;
	indigo_gmtime(&local, &tm);
	return nyx_digit(device, ":SG%c%02d:%02d#", offset > 0 ? '-' : '+', abs(offset) / 60, abs(offset) % 60) == 1 && nyx_digit(device, ":SC%02d/%02d/%02d#", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100) == 1 && nyx_digit(device, ":SL%02d:%02d:%02d#", tm.tm_hour, tm.tm_min, tm.tm_sec) == 1;
}

static bool nyx_get_utc(indigo_device *device, time_t *secs, int *offset) {
	struct tm tm = { 0 };
	char separator, sign;
	int hours, minutes = 0;
	if (!nyx_text(device, ":GC#") || sscanf(PRIVATE_DATA->response, "%d%c%d%c%d", &tm.tm_mon, &separator, &tm.tm_mday, &separator, &tm.tm_year) != 5) {
		return false;
	}
	if (!nyx_text(device, ":GL#") || sscanf(PRIVATE_DATA->response, "%d%c%d%c%d", &tm.tm_hour, &separator, &tm.tm_min, &separator, &tm.tm_sec) != 5) {
		return false;
	}
	if (!nyx_text(device, ":GG#") || sscanf(PRIVATE_DATA->response, "%c%d:%d", &sign, &hours, &minutes) < 2 || (sign != '+' && sign != '-')) {
		return false;
	}
	// the mount answers a two digit year
	tm.tm_year = tm.tm_year % 100 + 100;
	tm.tm_mon -= 1;
	*offset = (sign == '-' ? 1 : -1) * (hours * 60 + minutes);
	*secs = indigo_timegm(&tm) - *offset * 60;
	return true;
}

static void nyx_show_utc(indigo_device *device, time_t secs, int offset) {
	if (offset % 60 == 0) {
		snprintf(MOUNT_UTC_OFFSET_ITEM->text.value, INDIGO_VALUE_SIZE, "%d", offset / 60);
	} else {
		snprintf(MOUNT_UTC_OFFSET_ITEM->text.value, INDIGO_VALUE_SIZE, "%g", offset / 60.0);
	}
	indigo_timetoisogm(secs, MOUNT_UTC_ITEM->text.value, INDIGO_VALUE_SIZE);
}

// Keeps the requested time and offset for the queued handler, the status poll shows the clock of the mount in the same
// items. indigo_mount_set_utc_target() takes offsets of whole hours only. A request to the BUSY property is ignored.
static void nyx_request_utc(indigo_device *device, indigo_property *request) {
	if (MOUNT_UTC_TIME_PROPERTY->state == INDIGO_BUSY_STATE) {
		return;
	}
	time_t secs = indigo_isogmtotime(MOUNT_UTC_ITEM->text.value);
	double hours = indigo_atod(MOUNT_UTC_OFFSET_ITEM->text.value);
	for (int i = 0; i < request->count; i++) {
		indigo_item *item = request->items + i;
		if (!strcmp(item->name, MOUNT_UTC_ITEM->name)) {
			secs = indigo_isogmtotime(item->text.value);
		} else if (!strcmp(item->name, MOUNT_UTC_OFFSET_ITEM->name)) {
			hours = indigo_atod(item->text.value);
		}
	}
	PRIVATE_DATA->utc_secs = secs;
	PRIVATE_DATA->utc_offset = (int)round(hours * 60);
}

// ---------------------------------------------------------------------  mount state

static bool nyx_at_target(indigo_device *device) {
	double ra = fabs(MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value - PRIVATE_DATA->goto_ra);
	double dec = fabs(MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value - PRIVATE_DATA->goto_dec);
	if (ra > 12) {
		ra = 24 - ra;
	}
	return ra * 15 * cos(PRIVATE_DATA->goto_dec * M_PI / 180) <= TARGET_TOLERANCE && dec <= TARGET_TOLERANCE;
}

// A slew ends when :GU# reports that the mount stopped, a goto of the driver is OK if it stopped at the target.
// Slews started elsewhere, a meridian flip, park and home are followed as well. A goto that ends without tracking stays
// BUSY until the mount tracks or nyx_follow_tracking() has to start it. Returns the reason of a failure.
static const char *nyx_follow_slew(indigo_device *device, bool position_read) {
	indigo_property *property = MOUNT_EQUATORIAL_COORDINATES_PROPERTY;
	if (PRIVATE_DATA->slewing) {
		PRIVATE_DATA->tracking_deadline = 0;
		if (!PRIVATE_DATA->stopping && !PRIVATE_DATA->abandoned) {
			PRIVATE_DATA->goto_moving = true;
			property->state = INDIGO_BUSY_STATE;
		}
		return NULL;
	}
	PRIVATE_DATA->stopping = false;
	if (property->state != INDIGO_BUSY_STATE || (!PRIVATE_DATA->goto_issued && !PRIVATE_DATA->goto_moving)) {
		// idle, or a goto was accepted and its handler is still queued
		return NULL;
	}
	const char *message = NULL;
	if (!position_read) {
		if (PRIVATE_DATA->position_failures <= POLL_RETRIES) {
			return NULL;
		}
		PRIVATE_DATA->position_failed = true;
		property->state = INDIGO_ALERT_STATE;
		message = "The position can not be read";
	} else if (PRIVATE_DATA->stop_failed) {
		property->state = INDIGO_ALERT_STATE;
		message = "Slew aborted";
	} else if (!PRIVATE_DATA->goto_issued || nyx_at_target(device)) {
		bool untracked = PRIVATE_DATA->goto_tracks && !PRIVATE_DATA->tracking && !PRIVATE_DATA->parked;
		if (untracked && PRIVATE_DATA->tracking_deadline == 0) {
			PRIVATE_DATA->tracking_deadline = indigo_monotonic_time() + TRACKING_START_TIME;
		}
		if (untracked && indigo_monotonic_time() < PRIVATE_DATA->tracking_deadline) {
			return NULL;
		}
		PRIVATE_DATA->goto_tracks = untracked;
		property->state = INDIGO_OK_STATE;
	} else if (!PRIVATE_DATA->goto_moving && indigo_monotonic_time() < PRIVATE_DATA->goto_deadline) {
		return NULL;
	} else if (PRIVATE_DATA->goto_moving && !PRIVATE_DATA->goto_settling) {
		// the position was read before the state, the next one decides
		PRIVATE_DATA->goto_settling = true;
		return NULL;
	} else {
		property->state = INDIGO_ALERT_STATE;
		message = PRIVATE_DATA->goto_moving ? "Slew ended short of the target" : "Slew did not start";
	}
	if (message != NULL) {
		PRIVATE_DATA->goto_tracks = false;
	}
	PRIVATE_DATA->goto_issued = PRIVATE_DATA->goto_moving = PRIVATE_DATA->goto_settling = PRIVATE_DATA->stop_failed = false;
	return message;
}

// A park of the driver is OK when P is reported and fails when the mount stops parking before that or does not start.
// F (park failed) before the mount moves may be left from an earlier park. A park or unpark made elsewhere is shown.
static const char *nyx_follow_park(indigo_device *device) {
	indigo_property *property = MOUNT_PARK_PROPERTY;
	if (property->state == INDIGO_BUSY_STATE && !PRIVATE_DATA->park_issued) {
		// the handler of the request is still queued
		return NULL;
	}
	if (PRIVATE_DATA->park_issued) {
		if (PRIVATE_DATA->parked) {
			PRIVATE_DATA->park_issued = false;
			property->state = INDIGO_OK_STATE;
			return "Parked";
		} else if (PRIVATE_DATA->parking) {
			PRIVATE_DATA->park_moving = true;
		} else if (PRIVATE_DATA->park_moving || indigo_monotonic_time() > PRIVATE_DATA->park_deadline) {
			PRIVATE_DATA->park_issued = false;
			indigo_set_switch(property, MOUNT_PARK_UNPARKED_ITEM, true);
			property->state = INDIGO_ALERT_STATE;
			return "Park failed";
		}
	} else if (PRIVATE_DATA->parking) {
		if (!PRIVATE_DATA->stopping && !PRIVATE_DATA->abandoned) {
			indigo_set_switch(property, MOUNT_PARK_PARKED_ITEM, true);
			property->state = INDIGO_BUSY_STATE;
			PRIVATE_DATA->park_issued = PRIVATE_DATA->park_moving = true;
		}
	} else if (PRIVATE_DATA->parked != MOUNT_PARK_PARKED_ITEM->sw.value) {
		indigo_set_switch(property, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
		property->state = INDIGO_OK_STATE;
	}
	return NULL;
}

// A home slew of the driver is OK when the mount stopped at home. A home reached or left otherwise is shown.
static const char *nyx_follow_home(indigo_device *device) {
	indigo_property *property = MOUNT_HOME_PROPERTY;
	if (property->state == INDIGO_BUSY_STATE && !PRIVATE_DATA->home_issued) {
		// the handler of the request is still queued
		return NULL;
	}
	if (PRIVATE_DATA->home_issued) {
		if (PRIVATE_DATA->slewing) {
			PRIVATE_DATA->home_moving = true;
		} else if (PRIVATE_DATA->at_home) {
			PRIVATE_DATA->home_issued = false;
			MOUNT_HOME_ITEM->sw.value = true;
			property->state = INDIGO_OK_STATE;
			return "At home";
		} else if (PRIVATE_DATA->home_moving || indigo_monotonic_time() > PRIVATE_DATA->home_deadline) {
			PRIVATE_DATA->home_issued = false;
			MOUNT_HOME_ITEM->sw.value = false;
			property->state = INDIGO_ALERT_STATE;
			return "Going home failed";
		}
	} else if (PRIVATE_DATA->at_home != MOUNT_HOME_ITEM->sw.value) {
		MOUNT_HOME_ITEM->sw.value = PRIVATE_DATA->at_home;
		property->state = INDIGO_OK_STATE;
	}
	return NULL;
}

// A mount that does not tell its state any more: running operations end ALERT, the next state it tells is followed.
static const char *nyx_give_up(indigo_device *device) {
	if (!PRIVATE_DATA->park_issued && !PRIVATE_DATA->home_issued && !PRIVATE_DATA->goto_issued && !PRIVATE_DATA->goto_moving) {
		return NULL;
	}
	if (PRIVATE_DATA->park_issued) {
		PRIVATE_DATA->park_issued = false;
		indigo_set_switch(MOUNT_PARK_PROPERTY, MOUNT_PARK_UNPARKED_ITEM, true);
		MOUNT_PARK_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	if (PRIVATE_DATA->home_issued) {
		PRIVATE_DATA->home_issued = false;
		MOUNT_HOME_ITEM->sw.value = false;
		MOUNT_HOME_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	PRIVATE_DATA->goto_issued = PRIVATE_DATA->goto_moving = PRIVATE_DATA->goto_settling = PRIVATE_DATA->stop_failed = false;
	PRIVATE_DATA->goto_tracks = false;
	PRIVATE_DATA->position_failed = true;
	MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
	return "The mount does not answer";
}

// The time limits of a slew, whoever started it. They start again when a flip that waited at home goes on, the user
// decides when that is. Returns the reason to give the slew up or NULL.
static const char *nyx_watch_slew(indigo_device *device, bool position_read) {
	double now = indigo_monotonic_time();
	double ra = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value, dec = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value;
	if (!PRIVATE_DATA->slewing) {
		PRIVATE_DATA->slew_started = 0;
		PRIVATE_DATA->abandoned = false;
		return NULL;
	}
	// at the pole only the right ascension moves, so the coordinates are compared and not the distance on the sky
	double moved = fabs(ra - PRIVATE_DATA->progress_ra);
	moved = fmax((moved > 12 ? 24 - moved : moved) * 15, fabs(dec - PRIVATE_DATA->progress_dec));
	if (PRIVATE_DATA->slew_started == 0 || PRIVATE_DATA->waiting || (position_read && moved >= SLEW_PROGRESS)) {
		PRIVATE_DATA->progress_time = now;
		PRIVATE_DATA->progress_ra = ra;
		PRIVATE_DATA->progress_dec = dec;
	}
	if (PRIVATE_DATA->slew_started == 0 || PRIVATE_DATA->waiting) {
		PRIVATE_DATA->slew_started = now;
	}
	if (PRIVATE_DATA->abandoned || PRIVATE_DATA->stopping) {
		return NULL;
	}
	return now - PRIVATE_DATA->progress_time > SLEW_PROGRESS_TIME ? "The mount does not move, slew given up" : now - PRIVATE_DATA->slew_started > SLEW_LIMIT ? "The slew takes too long, given up" : NULL;
}

// A mount that slews on after an abort did not get the stop: it is sent once more and the slew is shown again.
static void nyx_check_stop(indigo_device *device) {
	if (!PRIVATE_DATA->slewing || !PRIVATE_DATA->stopping || indigo_monotonic_time() < PRIVATE_DATA->stop_deadline) {
		return;
	}
	nyx_send(device, ":Q#");
	PRIVATE_DATA->stopping = false;
	PRIVATE_DATA->stop_failed = true;
	if (MOUNT_ABORT_MOTION_PROPERTY->state != INDIGO_BUSY_STATE) {
		INDIGO_UPDATE_PROPERTY_STATE(MOUNT_ABORT_MOTION_PROPERTY, INDIGO_ALERT_STATE, "The mount still slews after the abort, stop sent again");
	}
}

// A fault that appears or changes makes the coordinates ALERT, unless they are already, and the next state without it
// ends that ALERT. During a slew it is left to its end, where it explains a failure, and it is told again when something
// else ended OK, as a home, a park or a slew started elsewhere. Returns the fault to publish.
static const char *nyx_follow_fault(indigo_device *device) {
	indigo_property *property = MOUNT_EQUATORIAL_COORDINATES_PROPERTY;
	const char *fault = nyx_fault(device);
	char error = fault == NULL && !PRIVATE_DATA->firmware_1 ? '0' : PRIVATE_DATA->error;
	bool shown = error == PRIVATE_DATA->shown_error && (fault == NULL || property->state != INDIGO_OK_STATE);
	if (shown || property->state == INDIGO_BUSY_STATE) {
		return NULL;
	}
	PRIVATE_DATA->shown_error = error;
	if (PRIVATE_DATA->firmware_1) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "The mount reports the error code '%c', firmware 1 does not document it", error);
		return NULL;
	}
	if (fault != NULL) {
		if (property->state == INDIGO_OK_STATE) {
			PRIVATE_DATA->fault_alert = true;
			property->state = INDIGO_ALERT_STATE;
		}
	} else if (PRIVATE_DATA->fault_alert) {
		PRIVATE_DATA->fault_alert = false;
		if (property->state == INDIGO_ALERT_STATE && !PRIVATE_DATA->position_failed) {
			property->state = INDIGO_OK_STATE;
		}
	}
	return fault;
}

// Tracking and its rate changed elsewhere, or by a goto, park or home. A BUSY property has its handler queued. A goto of
// the driver ends with the mount tracking at the rate that was sent before it: the tracking is started here if the
// mount did not, and not shown as off before. Returns the reason of a failure.
static const char *nyx_follow_tracking(indigo_device *device) {
	const char *message = NULL;
	bool start = PRIVATE_DATA->goto_tracks && !PRIVATE_DATA->goto_issued;
	bool ending = PRIVATE_DATA->goto_tracks && PRIVATE_DATA->goto_issued && !PRIVATE_DATA->tracking;
	if (start) {
		PRIVATE_DATA->goto_tracks = false;
	}
	if (start && MOUNT_TRACKING_PROPERTY->state != INDIGO_BUSY_STATE) {
		PRIVATE_DATA->tracking = nyx_digit(device, ":Te#") == 1;
		// a request made meanwhile is left to its handler
		if (MOUNT_TRACKING_PROPERTY->state != INDIGO_BUSY_STATE) {
			indigo_set_switch(MOUNT_TRACKING_PROPERTY, PRIVATE_DATA->tracking ? MOUNT_TRACKING_ON_ITEM : MOUNT_TRACKING_OFF_ITEM, true);
			MOUNT_TRACKING_PROPERTY->state = PRIVATE_DATA->tracking ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
			message = PRIVATE_DATA->tracking ? NULL : "Tracking could not be started at the end of the goto";
		}
	} else if (MOUNT_TRACKING_PROPERTY->state != INDIGO_BUSY_STATE && !PRIVATE_DATA->slewing && !ending && PRIVATE_DATA->tracking != MOUNT_TRACKING_ON_ITEM->sw.value) {
		indigo_set_switch(MOUNT_TRACKING_PROPERTY, PRIVATE_DATA->tracking ? MOUNT_TRACKING_ON_ITEM : MOUNT_TRACKING_OFF_ITEM, true);
		MOUNT_TRACKING_PROPERTY->state = INDIGO_OK_STATE;
	}
	if (MOUNT_TRACK_RATE_PROPERTY->state != INDIGO_BUSY_STATE && PRIVATE_DATA->reported_rate != 0) {
		PRIVATE_DATA->track_rate = PRIVATE_DATA->reported_rate;
		PRIVATE_DATA->track_rate_known = true;
		if (PRIVATE_DATA->track_rate != nyx_selected_track_rate(device)) {
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, nyx_track_rate_item(device, PRIVATE_DATA->track_rate), true);
			MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_OK_STATE;
		}
	}
	return message;
}

// :Gm# answers E, W or N, none while the mount is at home or parked. The last side is kept when the reply is missing.
static void nyx_read_side_of_pier(indigo_device *device) {
	if (nyx_text(device, ":Gm#")) {
		MOUNT_SIDE_OF_PIER_EAST_ITEM->sw.value = *PRIVATE_DATA->response == 'E';
		MOUNT_SIDE_OF_PIER_WEST_ITEM->sw.value = *PRIVATE_DATA->response == 'W';
	}
}

// The state and values of a switch property in one number, a polled property is published only when they changed.
static unsigned nyx_fingerprint(indigo_property *property) {
	unsigned fingerprint = property->state;
	for (int i = 0; i < property->count; i++) {
		fingerprint = (fingerprint << 1) | property->items[i].sw.value;
	}
	return fingerprint;
}

static void nyx_poll(indigo_device *device) {
	indigo_property *polled[] = { MOUNT_PARK_PROPERTY, MOUNT_HOME_PROPERTY, MOUNT_TRACKING_PROPERTY, MOUNT_TRACK_RATE_PROPERTY, MOUNT_SIDE_OF_PIER_PROPERTY };
	const char *messages[] = { NULL, NULL, NULL, NULL, NULL };
	const char *slew_message = NULL, *fault = NULL;
	char fault_message[INDIGO_VALUE_SIZE];
	unsigned fingerprints[5];
	bool busy = MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE;
	for (int i = 0; i < 5; i++) {
		fingerprints[i] = nyx_fingerprint(polled[i]);
	}
	bool position_read = nyx_read_position(device);
	if (position_read) {
		PRIVATE_DATA->position_failures = 0;
		if (PRIVATE_DATA->position_failed && !PRIVATE_DATA->fault_alert && MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_ALERT_STATE) {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
		}
		PRIVATE_DATA->position_failed = false;
	} else {
		PRIVATE_DATA->position_failures++;
		if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_OK_STATE) {
			// the last position is kept, ALERT shows that it is not up to date
			PRIVATE_DATA->position_failed = true;
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	bool state_read = nyx_read_state(device);
	if (state_read) {
		PRIVATE_DATA->state_failures = 0;
		slew_message = nyx_watch_slew(device, position_read);
		if (slew_message != NULL) {
			// the position may be what does not work, so the mount is stopped
			nyx_send(device, ":Q#");
			nyx_give_up(device);
			PRIVATE_DATA->position_failed = false;
			PRIVATE_DATA->abandoned = true;
		} else {
			nyx_check_stop(device);
			slew_message = nyx_follow_slew(device, position_read);
			messages[0] = nyx_follow_park(device);
			messages[1] = nyx_follow_home(device);
		}
		messages[2] = nyx_follow_tracking(device);
		if (slew_message == NULL) {
			// a request that ends now is published with its own result first
			fault = busy ? NULL : nyx_follow_fault(device);
		} else {
			// told together with the failed slew
			fault = nyx_fault(device);
			PRIVATE_DATA->shown_error = fault == NULL ? '0' : PRIVATE_DATA->error;
		}
		nyx_read_side_of_pier(device);
	} else if (++PRIVATE_DATA->state_failures > POLL_RETRIES) {
		slew_message = nyx_give_up(device);
	}
	if (PRIVATE_DATA->handle == NULL) {
		// the connection was lost, both devices are about to be disconnected
		return;
	}
	for (int i = 0; i < 5; i++) {
		if (messages[i] != NULL) {
			indigo_update_property(device, polled[i], "%s", messages[i]);
		} else if (nyx_fingerprint(polled[i]) != fingerprints[i]) {
			indigo_update_property(device, polled[i], NULL);
		}
	}
	if (fault != NULL && slew_message != NULL) {
		snprintf(fault_message, sizeof(fault_message), "%s, %s", slew_message, fault);
	} else if (fault != NULL) {
		snprintf(fault_message, sizeof(fault_message), "The mount reports: %s", fault);
	}
	indigo_update_coordinates(device, fault == NULL ? slew_message : fault_message);
	// the clock, a requested time is not overwritten before it is sent
	if (state_read && MOUNT_UTC_TIME_PROPERTY->state != INDIGO_BUSY_STATE) {
		time_t secs;
		int offset;
		bool time_read = nyx_get_utc(device, &secs, &offset);
		if (MOUNT_UTC_TIME_PROPERTY->state != INDIGO_BUSY_STATE) {
			if (time_read) {
				nyx_show_utc(device, secs, offset);
			}
			MOUNT_UTC_TIME_PROPERTY->state = time_read ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
			indigo_update_property(device, MOUNT_UTC_TIME_PROPERTY, NULL);
		}
	}
}

static bool nyx_init_mount(indigo_device *device) {
	indigo_set_text_item_value(MOUNT_INFO_VENDOR_ITEM, "PegasusAstro");
	indigo_set_text_item_value(MOUNT_INFO_MODEL_ITEM, PRIVATE_DATA->product);
	indigo_set_text_item_value(MOUNT_INFO_FIRMWARE_ITEM, PRIVATE_DATA->firmware);
	// 1 is a German equatorial and 3 an alt/az mount
	int mode = 0;
	nyx_read_integer(device, ":GXEM#", &mode);
	X_MOUNT_MODE_EQUATORIAL_ITEM->sw.value = mode == 1;
	X_MOUNT_MODE_ALTAZ_ITEM->sw.value = mode == 3;
	X_MERIDIAN_LIMIT_PROPERTY->state = nyx_read_meridian_limits(device) ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	if (nyx_read_guide_rate(device)) {
		nyx_show_guide_rate(device);
		MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	// a mount without a clock refuses to goto, park and unpark, :GX89# answers 0 when date and time are set
	time_t secs = 0;
	int offset = 0;
	if (nyx_digit(device, ":GX89#") == 1 || (nyx_get_utc(device, &secs, &offset) && secs < FIRST_VALID_TIME)) {
		if (nyx_set_utc(device, time(NULL), nyx_host_utc_offset())) {
			INDIGO_DRIVER_LOG(DRIVER_NAME, "The clock of the mount was not set, host time sent");
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "The clock of the mount is not set and refused the host time");
		}
	}
	if (nyx_get_utc(device, &secs, &offset)) {
		nyx_show_utc(device, secs, offset);
		MOUNT_UTC_TIME_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY->state = nyx_read_site(device) ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	// the mount is not usable without its state and position, a single lost reply is not a failure
	if (!nyx_read_state(device) && !nyx_read_state(device)) {
		return false;
	}
	if (!nyx_read_position(device) && !nyx_read_position(device)) {
		return false;
	}
	MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.target = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value;
	MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.target = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value;
	MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = MOUNT_PARK_PROPERTY->state = MOUNT_HOME_PROPERTY->state = INDIGO_OK_STATE;
	indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
	indigo_set_switch(MOUNT_TRACKING_PROPERTY, PRIVATE_DATA->tracking ? MOUNT_TRACKING_ON_ITEM : MOUNT_TRACKING_OFF_ITEM, true);
	// a fault is published by the first poll
	PRIVATE_DATA->shown_error = '0';
	nyx_follow_slew(device, true);
	nyx_follow_park(device);
	nyx_follow_home(device);
	nyx_read_track_rate(device);
	nyx_read_side_of_pier(device);
	// the connection may have been lost meanwhile
	return PRIVATE_DATA->handle != NULL;
}

// ---------------------------------------------------------------------  guider commands

// The mount times the pulse, so it is not extended by the latency of the connection.
static bool nyx_guide(indigo_device *device, char direction, int duration) {
	return nyx_send(device, ":Mg%c%04d#", direction, duration);
}

// Tells whether a pulse of the guider device is refused. A goto accepted by the mount device whose handler is still
// queued counts as well, a pulse sent before it makes the mount refuse the goto.
static bool nyx_blocks_guiding(indigo_device *device) {
	if (PRIVATE_DATA->parked || PRIVATE_DATA->slewing) {
		return true;
	}
	device = device->master_device;
	return IS_CONNECTED && MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE;
}

//- code

//+ guider.code

static void guider_guide_dec_finalizer(indigo_device *device) {
	// Only the values, the target of a pulse requested while this one ends is read by its handler.
	GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.value = 0;
	INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_DEC_PROPERTY, INDIGO_OK_STATE, NULL);
}

static void guider_guide_ra_finalizer(indigo_device *device) {
	// Only the values, the target of a pulse requested while this one ends is read by its handler.
	GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.value = 0;
	INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_RA_PROPERTY, INDIGO_OK_STATE, NULL);
}

//- guider.code

#pragma mark - High level code (mount)

static void mount_timer_callback(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	//+ mount.on_timer
	if (PRIVATE_DATA->handle != NULL) {
		nyx_poll(device);
		indigo_execute_handler_in(device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE ? 0.5 : 1, mount_timer_callback);
	}
	//- mount.on_timer
}

static void mount_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		const char *error_message = NULL;
		if (PRIVATE_DATA->count == 0) {
			connection_result = nyx_open(device, &error_message);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			//+ mount.on_connect
			connection_result = nyx_init_mount(device);
			//- mount.on_connect
		}
		if (connection_result) {
			indigo_define_property(device, X_MOUNT_MODE_PROPERTY, NULL);
			indigo_define_property(device, X_MERIDIAN_LIMIT_PROPERTY, NULL);
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s on %s", MOUNT_DEVICE_NAME, DEVICE_PORT_ITEM->text.value);
		} else {
			if (error_message != NULL) {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s (%s)", MOUNT_DEVICE_NAME, DEVICE_PORT_ITEM->text.value, error_message);
			} else {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s", MOUNT_DEVICE_NAME, DEVICE_PORT_ITEM->text.value);
			}
			if (PRIVATE_DATA->count > 0 && --PRIVATE_DATA->count == 0) {
				nyx_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		//+ mount.on_disconnect
		// A slew, park, homing or manual motion still running is stopped before the port closes.
		if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_HOME_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_MOTION_DEC_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_MOTION_RA_PROPERTY->state == INDIGO_BUSY_STATE || PRIVATE_DATA->slewing) {
			nyx_send(device, ":Q#");
		}
		PRIVATE_DATA->goto_issued = PRIVATE_DATA->goto_moving = PRIVATE_DATA->goto_settling = PRIVATE_DATA->stopping = false;
		PRIVATE_DATA->park_issued = PRIVATE_DATA->home_issued = PRIVATE_DATA->goto_tracks = false;
		PRIVATE_DATA->stop_failed = PRIVATE_DATA->abandoned = PRIVATE_DATA->fault_alert = false;
		PRIVATE_DATA->slew_started = 0;
		// the state is not followed any more, the guider is not refused because of it
		PRIVATE_DATA->parked = PRIVATE_DATA->parking = PRIVATE_DATA->slewing = false;
		PRIVATE_DATA->unpark_deadline = 0;
		PRIVATE_DATA->position_failures = PRIVATE_DATA->state_failures = 0;
		PRIVATE_DATA->position_failed = false;
		PRIVATE_DATA->motion_ra = PRIVATE_DATA->motion_dec = 0;
		MOUNT_MOTION_NORTH_ITEM->sw.value = MOUNT_MOTION_SOUTH_ITEM->sw.value = false;
		MOUNT_MOTION_EAST_ITEM->sw.value = MOUNT_MOTION_WEST_ITEM->sw.value = false;
		// the line end of the last reply, see nyx_open()
		if (PRIVATE_DATA->handle != NULL) {
			indigo_uni_discard(PRIVATE_DATA->handle);
		}
		//- mount.on_disconnect
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			MOUNT_SIDE_OF_PIER_PROPERTY,
			MOUNT_PARK_SET_PROPERTY,
			MOUNT_PARK_PROPERTY,
			MOUNT_HOME_PROPERTY,
			MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY,
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY,
			MOUNT_ABORT_MOTION_PROPERTY,
			MOUNT_MOTION_DEC_PROPERTY,
			MOUNT_MOTION_RA_PROPERTY,
			MOUNT_SET_HOST_TIME_PROPERTY,
			MOUNT_UTC_TIME_PROPERTY,
			MOUNT_TRACKING_PROPERTY,
			MOUNT_TRACK_RATE_PROPERTY,
			MOUNT_GUIDE_RATE_PROPERTY,
			X_MOUNT_MODE_PROPERTY,
			X_MERIDIAN_LIMIT_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		indigo_delete_property(device, X_MOUNT_MODE_PROPERTY, NULL);
		indigo_delete_property(device, X_MERIDIAN_LIMIT_PROPERTY, NULL);
		if (--PRIVATE_DATA->count == 0) {
			nyx_close(device);
		}
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_mount_change_property(device, NULL, CONNECTION_PROPERTY);
	if (IS_CONNECTED) {
		indigo_execute_handler(device, mount_timer_callback);
	}
}

static void mount_park_set_handler(indigo_device *device) {
	MOUNT_PARK_SET_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_PARK_SET.on_change
	if (MOUNT_PARK_SET_CURRENT_ITEM->sw.value) {
		MOUNT_PARK_SET_CURRENT_ITEM->sw.value = false;
		if (nyx_digit(device, ":hQ#") == 1) {
			indigo_send_message(device, MOUNT_PARK_SET_PROPERTY, "Current position set as park position");
		} else {
			MOUNT_PARK_SET_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_send_message(device, MOUNT_PARK_SET_PROPERTY, "Setting park position failed");
		}
	}
	//- mount.MOUNT_PARK_SET.on_change
	indigo_update_property(device, MOUNT_PARK_SET_PROPERTY, NULL);
}

static void mount_park_handler(indigo_device *device) {
	MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_PARK.on_change
	// The poll shows the park state of the mount and may have replaced the requested value, the target keeps it.
	if (indigo_get_switch_target(MOUNT_PARK_PROPERTY, MOUNT_PARK_PARKED_ITEM_NAME)) {
		if (!PRIVATE_DATA->parked) {
			if (nyx_digit(device, ":hP#") == 1) {
				// completed by nyx_follow_park()
				indigo_apply_switch_targets(MOUNT_PARK_PROPERTY);
				MOUNT_PARK_PROPERTY->state = INDIGO_BUSY_STATE;
				PRIVATE_DATA->park_issued = PRIVATE_DATA->slewing = true;
				PRIVATE_DATA->goto_tracks = PRIVATE_DATA->park_moving = PRIVATE_DATA->stopping = PRIVATE_DATA->stop_failed = PRIVATE_DATA->abandoned = false;
				PRIVATE_DATA->slew_started = PRIVATE_DATA->unpark_deadline = 0;
				PRIVATE_DATA->park_deadline = indigo_monotonic_time() + PARK_START_TIMEOUT;
			} else {
				MOUNT_PARK_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_send_message(device, MOUNT_PARK_PROPERTY, "Park refused by the mount");
			}
		}
	} else if (PRIVATE_DATA->parked) {
		if (nyx_digit(device, ":hR#") == 1) {
			PRIVATE_DATA->parked = false;
			PRIVATE_DATA->unpark_deadline = indigo_monotonic_time() + UNPARK_TIME;
		} else {
			MOUNT_PARK_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_send_message(device, MOUNT_PARK_PROPERTY, "Unpark refused by the mount");
		}
	}
	if (!PRIVATE_DATA->park_issued) {
		indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
	}
	//- mount.MOUNT_PARK.on_change
	indigo_update_property(device, MOUNT_PARK_PROPERTY, NULL);
}

static void mount_home_handler(indigo_device *device) {
	MOUNT_HOME_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_HOME.on_change
	if (indigo_get_switch_target(MOUNT_HOME_PROPERTY, MOUNT_HOME_ITEM_NAME)) {
		MOUNT_HOME_ITEM->sw.value = false;
		// :hC# has no reply, the slew is completed by nyx_follow_home()
		if (nyx_send(device, ":hC#")) {
			MOUNT_HOME_PROPERTY->state = INDIGO_BUSY_STATE;
			PRIVATE_DATA->home_issued = PRIVATE_DATA->slewing = true;
			PRIVATE_DATA->goto_tracks = PRIVATE_DATA->home_moving = PRIVATE_DATA->stopping = PRIVATE_DATA->stop_failed = PRIVATE_DATA->abandoned = false;
			PRIVATE_DATA->slew_started = 0;
			PRIVATE_DATA->home_deadline = indigo_monotonic_time() + START_TIMEOUT;
		} else {
			MOUNT_HOME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else {
		MOUNT_HOME_ITEM->sw.value = PRIVATE_DATA->at_home;
	}
	//- mount.MOUNT_HOME.on_change
	indigo_update_property(device, MOUNT_HOME_PROPERTY, NULL);
}

static void mount_geographic_coordinates_handler(indigo_device *device) {
	MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_GEOGRAPHIC_COORDINATES.on_change
	bool accepted = nyx_set_site(device, MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value, MOUNT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value);
	// the site the mount holds is shown, also after a refusal, with a resolution of one second
	if (!nyx_read_site(device) || !accepted) {
		MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- mount.MOUNT_GEOGRAPHIC_COORDINATES.on_change
	indigo_update_property(device, MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY, NULL);
}

static void mount_equatorial_coordinates_handler(indigo_device *device) {
	if (!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value) {
		indigo_reject_coordinates_change(device, "Mount is parked!");
		return;
	}
	//+ mount.MOUNT_EQUATORIAL_COORDINATES.on_change
	const char *refusal = NULL;
	double ra = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.target;
	double dec = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.target;
	indigo_j2k_to_eq(MOUNT_EPOCH_ITEM->number.value, &ra, &dec);
	// the state is the result of this request now
	PRIVATE_DATA->position_failed = PRIVATE_DATA->fault_alert = false;
	if (MOUNT_ON_COORDINATES_SET_SYNC_ITEM->sw.value) {
		refusal = nyx_sync(device, ra, dec);
		if (refusal == NULL) {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
			// the result carries the position the mount reports now
			nyx_read_position(device);
		}
	} else {
		char rate = nyx_selected_track_rate(device);
		if ((!PRIVATE_DATA->track_rate_known || PRIVATE_DATA->track_rate != rate) && !nyx_set_track_rate(device, rate)) {
			refusal = "Failed to set the tracking rate, slew not started";
		} else {
			refusal = nyx_goto(device, ra, dec);
		}
		if (refusal == NULL) {
			// completed by nyx_follow_slew()
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_BUSY_STATE;
			PRIVATE_DATA->goto_issued = PRIVATE_DATA->goto_tracks = PRIVATE_DATA->slewing = true;
			PRIVATE_DATA->goto_moving = PRIVATE_DATA->goto_settling = PRIVATE_DATA->stopping = PRIVATE_DATA->stop_failed = PRIVATE_DATA->abandoned = false;
			PRIVATE_DATA->slew_started = PRIVATE_DATA->tracking_deadline = 0;
			PRIVATE_DATA->goto_deadline = indigo_monotonic_time() + START_TIMEOUT;
			PRIVATE_DATA->goto_ra = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.target;
			PRIVATE_DATA->goto_dec = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.target;
		}
	}
	if (refusal != NULL) {
		MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_send_message(device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY, "%s", refusal);
	}
	//- mount.MOUNT_EQUATORIAL_COORDINATES.on_change
	indigo_update_coordinates(device, NULL);
}

static void mount_abort_motion_handler(indigo_device *device) {
	MOUNT_ABORT_MOTION_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_ABORT_MOTION.on_change
	if (MOUNT_ABORT_MOTION_ITEM->sw.value) {
		MOUNT_ABORT_MOTION_ITEM->sw.value = false;
		// requests still queued are aborted as well
		indigo_cancel_pending_handler(device, mount_equatorial_coordinates_handler);
		indigo_cancel_pending_handler(device, mount_motion_ra_handler);
		indigo_cancel_pending_handler(device, mount_motion_dec_handler);
		indigo_cancel_pending_handler(device, mount_park_handler);
		indigo_cancel_pending_handler(device, mount_home_handler);
		bool stopped = nyx_send(device, ":Q#");
		if (!stopped) {
			MOUNT_ABORT_MOTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_send_message(device, MOUNT_ABORT_MOTION_PROPERTY, "Failed to abort");
		}
		// the mount slows down for a while, the poll must not take that for a new slew
		PRIVATE_DATA->stopping = stopped;
		PRIVATE_DATA->stop_deadline = indigo_monotonic_time() + STOP_TIMEOUT;
		PRIVATE_DATA->stop_failed = false;
		PRIVATE_DATA->goto_issued = PRIVATE_DATA->goto_moving = PRIVATE_DATA->goto_settling = false;
		PRIVATE_DATA->park_issued = PRIVATE_DATA->home_issued = PRIVATE_DATA->goto_tracks = false;
		PRIVATE_DATA->motion_ra = PRIVATE_DATA->motion_dec = 0;
		if (MOUNT_MOTION_DEC_PROPERTY->state == INDIGO_BUSY_STATE) {
			MOUNT_MOTION_NORTH_ITEM->sw.value = MOUNT_MOTION_SOUTH_ITEM->sw.value = false;
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_MOTION_DEC_PROPERTY, stopped ? INDIGO_OK_STATE : INDIGO_ALERT_STATE, NULL);
		}
		if (MOUNT_MOTION_RA_PROPERTY->state == INDIGO_BUSY_STATE) {
			MOUNT_MOTION_EAST_ITEM->sw.value = MOUNT_MOTION_WEST_ITEM->sw.value = false;
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_MOTION_RA_PROPERTY, stopped ? INDIGO_OK_STATE : INDIGO_ALERT_STATE, NULL);
		}
		if (MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE) {
			indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_PARK_PROPERTY, INDIGO_ALERT_STATE, NULL);
		}
		if (MOUNT_HOME_PROPERTY->state == INDIGO_BUSY_STATE) {
			MOUNT_HOME_ITEM->sw.value = false;
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_HOME_PROPERTY, INDIGO_ALERT_STATE, NULL);
		}
		if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE) {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_coordinates(device, "Slew aborted");
		}
	}
	//- mount.MOUNT_ABORT_MOTION.on_change
	indigo_update_property(device, MOUNT_ABORT_MOTION_PROPERTY, NULL);
	indigo_mount_commit_motion_client(device, MOUNT_ABORT_MOTION_PROPERTY);
}

static void mount_motion_dec_handler(indigo_device *device) {
	if (!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value) {
		indigo_send_message(device, MOUNT_MOTION_DEC_PROPERTY, "Mount is parked!");
		INDIGO_UPDATE_PROPERTY_STATE(MOUNT_MOTION_DEC_PROPERTY, INDIGO_ALERT_STATE, NULL);
		indigo_mount_commit_motion_client(device, MOUNT_MOTION_DEC_PROPERTY);
		return;
	}
	MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_MOTION_DEC.on_change
	if (MOUNT_MOTION_NORTH_ITEM->sw.value || MOUNT_MOTION_SOUTH_ITEM->sw.value) {
		char direction = MOUNT_MOTION_NORTH_ITEM->sw.value ? 'n' : 's';
		if (nyx_move(device, direction, PRIVATE_DATA->motion_dec)) {
			PRIVATE_DATA->motion_dec = direction;
			MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_BUSY_STATE;
		} else {
			MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (PRIVATE_DATA->motion_dec != 0) {
		if (nyx_send(device, ":Q%c#", PRIVATE_DATA->motion_dec)) {
			PRIVATE_DATA->motion_dec = 0;
		} else {
			MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	//- mount.MOUNT_MOTION_DEC.on_change
	indigo_update_property(device, MOUNT_MOTION_DEC_PROPERTY, NULL);
	indigo_mount_commit_motion_client(device, MOUNT_MOTION_DEC_PROPERTY);
}

static void mount_motion_ra_handler(indigo_device *device) {
	if (!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value) {
		indigo_send_message(device, MOUNT_MOTION_RA_PROPERTY, "Mount is parked!");
		INDIGO_UPDATE_PROPERTY_STATE(MOUNT_MOTION_RA_PROPERTY, INDIGO_ALERT_STATE, NULL);
		indigo_mount_commit_motion_client(device, MOUNT_MOTION_RA_PROPERTY);
		return;
	}
	MOUNT_MOTION_RA_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_MOTION_RA.on_change
	if (MOUNT_MOTION_WEST_ITEM->sw.value || MOUNT_MOTION_EAST_ITEM->sw.value) {
		char direction = MOUNT_MOTION_WEST_ITEM->sw.value ? 'w' : 'e';
		if (nyx_move(device, direction, PRIVATE_DATA->motion_ra)) {
			PRIVATE_DATA->motion_ra = direction;
			MOUNT_MOTION_RA_PROPERTY->state = INDIGO_BUSY_STATE;
		} else {
			MOUNT_MOTION_RA_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (PRIVATE_DATA->motion_ra != 0) {
		if (nyx_send(device, ":Q%c#", PRIVATE_DATA->motion_ra)) {
			PRIVATE_DATA->motion_ra = 0;
		} else {
			MOUNT_MOTION_RA_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	//- mount.MOUNT_MOTION_RA.on_change
	indigo_update_property(device, MOUNT_MOTION_RA_PROPERTY, NULL);
	indigo_mount_commit_motion_client(device, MOUNT_MOTION_RA_PROPERTY);
}

static void mount_set_host_time_handler(indigo_device *device) {
	MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_SET_HOST_TIME.on_change
	if (MOUNT_SET_HOST_TIME_ITEM->sw.value) {
		MOUNT_SET_HOST_TIME_ITEM->sw.value = false;
		time_t secs = time(NULL);
		int offset = nyx_host_utc_offset();
		if (nyx_set_utc(device, secs, offset)) {
			if (MOUNT_UTC_TIME_PROPERTY->state != INDIGO_BUSY_STATE) {
				nyx_show_utc(device, secs, offset);
				INDIGO_UPDATE_PROPERTY_STATE(MOUNT_UTC_TIME_PROPERTY, INDIGO_OK_STATE, NULL);
			}
		} else {
			MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	//- mount.MOUNT_SET_HOST_TIME.on_change
	indigo_update_property(device, MOUNT_SET_HOST_TIME_PROPERTY, NULL);
}

static void mount_utc_time_handler(indigo_device *device) {
	MOUNT_UTC_TIME_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_UTC_TIME.on_change
	if (PRIVATE_DATA->utc_secs == -1) {
		MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_send_message(device, MOUNT_UTC_TIME_PROPERTY, "Wrong date/time format!");
	} else if (nyx_set_utc(device, PRIVATE_DATA->utc_secs, PRIVATE_DATA->utc_offset)) {
		nyx_show_utc(device, PRIVATE_DATA->utc_secs, PRIVATE_DATA->utc_offset);
	} else {
		MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- mount.MOUNT_UTC_TIME.on_change
	indigo_update_property(device, MOUNT_UTC_TIME_PROPERTY, NULL);
}

static void mount_tracking_handler(indigo_device *device) {
	if (!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value) {
		indigo_send_message(device, MOUNT_TRACKING_PROPERTY, "Mount is parked!");
		INDIGO_UPDATE_PROPERTY_STATE(MOUNT_TRACKING_PROPERTY, INDIGO_ALERT_STATE, NULL);
		return;
	}
	MOUNT_TRACKING_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_TRACKING.on_change
	// The poll shows the state of the mount and may have replaced the requested value, the target keeps it.
	bool on = indigo_get_switch_target(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_ON_ITEM_NAME);
	// it replaces what a running goto would do at its end
	PRIVATE_DATA->goto_tracks = false;
	if (nyx_digit(device, on ? ":Te#" : ":Td#") == 1) {
		PRIVATE_DATA->tracking = on;
	} else {
		MOUNT_TRACKING_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_set_switch(MOUNT_TRACKING_PROPERTY, PRIVATE_DATA->tracking ? MOUNT_TRACKING_ON_ITEM : MOUNT_TRACKING_OFF_ITEM, true);
	//- mount.MOUNT_TRACKING.on_change
	indigo_update_property(device, MOUNT_TRACKING_PROPERTY, NULL);
}

static void mount_track_rate_handler(indigo_device *device) {
	MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_TRACK_RATE.on_change
	indigo_apply_switch_targets(MOUNT_TRACK_RATE_PROPERTY);
	if (!nyx_set_track_rate(device, nyx_selected_track_rate(device))) {
		MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	// the last rate the mount confirmed
	indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, nyx_track_rate_item(device, PRIVATE_DATA->track_rate), true);
	//- mount.MOUNT_TRACK_RATE.on_change
	indigo_update_property(device, MOUNT_TRACK_RATE_PROPERTY, NULL);
}

static void mount_guide_rate_handler(indigo_device *device) {
	MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_GUIDE_RATE.on_change
	// both axes share one rate, the one that was changed is used
	int rate = (int)MOUNT_GUIDE_RATE_RA_ITEM->number.value;
	if (rate == PRIVATE_DATA->guide_rate) {
		rate = (int)MOUNT_GUIDE_RATE_DEC_ITEM->number.value;
	}
	if (!nyx_set_guide_rate(device, rate)) {
		MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	nyx_show_guide_rate(device);
	//- mount.MOUNT_GUIDE_RATE.on_change
	indigo_update_property(device, MOUNT_GUIDE_RATE_PROPERTY, NULL);
}

static void mount_x_meridian_limit_handler(indigo_device *device) {
	X_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.X_MERIDIAN_LIMIT.on_change
	int east = (int)X_MERIDIAN_LIMIT_EAST_ITEM->number.value;
	int west = (int)X_MERIDIAN_LIMIT_WEST_ITEM->number.value;
	bool accepted = nyx_digit(device, ":SXE9,%d#", east) == 1 && nyx_digit(device, ":SXEA,%d#", west) == 1;
	// the limits the mount holds are shown, also after a refusal
	if (!nyx_read_meridian_limits(device) || !accepted || (int)X_MERIDIAN_LIMIT_EAST_ITEM->number.value != east || (int)X_MERIDIAN_LIMIT_WEST_ITEM->number.value != west) {
		X_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- mount.X_MERIDIAN_LIMIT.on_change
	indigo_update_property(device, X_MERIDIAN_LIMIT_PROPERTY, NULL);
}

#pragma mark - Device API (mount)

static indigo_result mount_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result mount_attach(indigo_device *device) {
	if (indigo_mount_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		ADDITIONAL_INSTANCES_PROPERTY->hidden = device->base_device != NULL;
		DEVICE_PORT_PROPERTY->hidden = false;
		DEVICE_PORTS_PROPERTY->hidden = false;
		indigo_enumerate_serial_ports(device, DEVICE_PORTS_PROPERTY);
		//+ mount.on_attach
		MOUNT_ON_COORDINATES_SET_PROPERTY->count = 2;
		MOUNT_TRACK_RATE_PROPERTY->count = 4;
		MOUNT_PARK_SET_PROPERTY->count = 1;
		// the mount takes and reports coordinates of the current epoch (JNow)
		MOUNT_EPOCH_ITEM->number.value = MOUNT_EPOCH_ITEM->number.target = 0;
		MOUNT_GUIDE_RATE_RA_ITEM->number.min = MOUNT_GUIDE_RATE_DEC_ITEM->number.min = 25;
		MOUNT_GUIDE_RATE_RA_ITEM->number.max = MOUNT_GUIDE_RATE_DEC_ITEM->number.max = 100;
		//- mount.on_attach
		MOUNT_SIDE_OF_PIER_PROPERTY->hidden = false;
		MOUNT_PARK_SET_PROPERTY->hidden = false;
		MOUNT_PARK_PROPERTY->hidden = false;
		MOUNT_HOME_PROPERTY->hidden = false;
		MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY->hidden = false;
		MOUNT_EQUATORIAL_COORDINATES_PROPERTY->hidden = false;
		MOUNT_ABORT_MOTION_PROPERTY->hidden = false;
		MOUNT_MOTION_DEC_PROPERTY->hidden = false;
		MOUNT_MOTION_RA_PROPERTY->hidden = false;
		MOUNT_SET_HOST_TIME_PROPERTY->hidden = false;
		MOUNT_UTC_TIME_PROPERTY->hidden = false;
		MOUNT_TRACKING_PROPERTY->hidden = false;
		MOUNT_TRACK_RATE_PROPERTY->hidden = false;
		MOUNT_GUIDE_RATE_PROPERTY->hidden = false;
		X_MOUNT_MODE_PROPERTY = indigo_init_switch_property(NULL, device->name, X_MOUNT_MODE_PROPERTY_NAME, MOUNT_MAIN_GROUP, "Mount mode", INDIGO_OK_STATE, INDIGO_RO_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (X_MOUNT_MODE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(X_MOUNT_MODE_EQUATORIAL_ITEM, X_MOUNT_MODE_EQUATORIAL_ITEM_NAME, "Equatorial mode", false);
		indigo_init_switch_item(X_MOUNT_MODE_ALTAZ_ITEM, X_MOUNT_MODE_ALTAZ_ITEM_NAME, "Alt/Az mode", false);
		X_MERIDIAN_LIMIT_PROPERTY = indigo_init_number_property(NULL, device->name, X_MERIDIAN_LIMIT_PROPERTY_NAME, MOUNT_ADVANCED_GROUP, "Meridian limits", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (X_MERIDIAN_LIMIT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(X_MERIDIAN_LIMIT_EAST_ITEM, X_MERIDIAN_LIMIT_EAST_ITEM_NAME, "Minutes past meridian east", -180, 180, 1, 0);
		indigo_init_number_item(X_MERIDIAN_LIMIT_WEST_ITEM, X_MERIDIAN_LIMIT_WEST_ITEM_NAME, "Minutes past meridian west", -180, 180, 1, 0);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return mount_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result mount_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(X_MOUNT_MODE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(X_MERIDIAN_LIMIT_PROPERTY);
	}
	return indigo_mount_enumerate_properties(device, client, property);
}

static indigo_result mount_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		INDIGO_PROCESS_CONNECT(mount_connection_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_PARK_SET_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_PARK_SET_PROPERTY, mount_park_set_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_PARK_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_PARK_PROPERTY, mount_park_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_HOME_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(MOUNT_PARK_PARKED_ITEM->sw.value, MOUNT_HOME_PROPERTY, "Mount is parked!");
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_HOME_PROPERTY, mount_home_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY, mount_geographic_coordinates_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_EQUATORIAL_COORDINATES_PROPERTY, property)) {
		INDIGO_REJECT_COORDINATES_CHANGE_IF(!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value, "Mount is parked!");
		INDIGO_COPY_TARGETS_PROCESS_COORDINATES_CHANGE(mount_equatorial_coordinates_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_ABORT_MOTION_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_URGENT_CHANGE(MOUNT_ABORT_MOTION_PROPERTY, mount_abort_motion_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_MOTION_DEC_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value, MOUNT_MOTION_DEC_PROPERTY, "Mount is parked!");
		indigo_mount_record_motion_client(device, client, property);
		INDIGO_COPY_VALUES_PROCESS_CHANGE_ANYTIME(MOUNT_MOTION_DEC_PROPERTY, mount_motion_dec_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_MOTION_RA_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value, MOUNT_MOTION_RA_PROPERTY, "Mount is parked!");
		indigo_mount_record_motion_client(device, client, property);
		INDIGO_COPY_VALUES_PROCESS_CHANGE_ANYTIME(MOUNT_MOTION_RA_PROPERTY, mount_motion_ra_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_SET_HOST_TIME_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_SET_HOST_TIME_PROPERTY, mount_set_host_time_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_UTC_TIME_PROPERTY, property)) {
		//+ mount.MOUNT_UTC_TIME.on_change_request
		nyx_request_utc(device, property);
		//- mount.MOUNT_UTC_TIME.on_change_request
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_UTC_TIME_PROPERTY, mount_utc_time_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_TRACKING_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value, MOUNT_TRACKING_PROPERTY, "Mount is parked!");
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_TRACKING_PROPERTY, mount_tracking_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_TRACK_RATE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_TRACK_RATE_PROPERTY, mount_track_rate_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_GUIDE_RATE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_GUIDE_RATE_PROPERTY, mount_guide_rate_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(X_MERIDIAN_LIMIT_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(X_MERIDIAN_LIMIT_PROPERTY, mount_x_meridian_limit_handler);
		return INDIGO_OK;
	}
	return indigo_mount_change_property(device, client, property);
}

static indigo_result mount_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		mount_connection_handler(device);
	}
	indigo_release_property(X_MOUNT_MODE_PROPERTY);
	indigo_release_property(X_MERIDIAN_LIMIT_PROPERTY);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_mount_detach(device);
}

#pragma mark - High level code (guider)

static void guider_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		const char *error_message = NULL;
		if (PRIVATE_DATA->count == 0) {
			connection_result = nyx_open(device->master_device, &error_message);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s on %s", GUIDER_DEVICE_NAME, DEVICE_PORT_ITEM->text.value);
		} else {
			if (error_message != NULL) {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s (%s)", GUIDER_DEVICE_NAME, DEVICE_PORT_ITEM->text.value, error_message);
			} else {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s", GUIDER_DEVICE_NAME, DEVICE_PORT_ITEM->text.value);
			}
			if (PRIVATE_DATA->count > 0 && --PRIVATE_DATA->count == 0) {
				nyx_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			GUIDER_GUIDE_DEC_PROPERTY,
			GUIDER_GUIDE_RA_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		if (--PRIVATE_DATA->count == 0) {
			nyx_close(device);
		}
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_guider_change_property(device, NULL, CONNECTION_PROPERTY);
}

static void guider_guide_dec_handler(indigo_device *device) {
	//+ guider.GUIDER_GUIDE_DEC.on_change
	// the finalizer of the replaced pulse must not end this one
	indigo_cancel_pending_handler(device, guider_guide_dec_finalizer);
	int north = (int)GUIDER_GUIDE_NORTH_ITEM->number.target;
	int south = (int)GUIDER_GUIDE_SOUTH_ITEM->number.target;
	int duration = north > 0 ? north : south;
	GUIDER_GUIDE_NORTH_ITEM->number.value = north;
	GUIDER_GUIDE_SOUTH_ITEM->number.value = south;
	if (duration <= 0) {
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_DEC_PROPERTY, INDIGO_OK_STATE, NULL);
	} else if (nyx_guide(device, north > 0 ? 'n' : 's', duration)) {
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT, duration / 1000.0, guider_guide_dec_finalizer);
	} else {
		GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.value = 0;
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_DEC_PROPERTY, INDIGO_ALERT_STATE, NULL);
	}
	//- guider.GUIDER_GUIDE_DEC.on_change
}

static void guider_guide_ra_handler(indigo_device *device) {
	//+ guider.GUIDER_GUIDE_RA.on_change
	// the finalizer of the replaced pulse must not end this one
	indigo_cancel_pending_handler(device, guider_guide_ra_finalizer);
	int west = (int)GUIDER_GUIDE_WEST_ITEM->number.target;
	int east = (int)GUIDER_GUIDE_EAST_ITEM->number.target;
	int duration = west > 0 ? west : east;
	GUIDER_GUIDE_WEST_ITEM->number.value = west;
	GUIDER_GUIDE_EAST_ITEM->number.value = east;
	if (duration <= 0) {
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_RA_PROPERTY, INDIGO_OK_STATE, NULL);
	} else if (nyx_guide(device, west > 0 ? 'w' : 'e', duration)) {
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT, duration / 1000.0, guider_guide_ra_finalizer);
	} else {
		GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.value = 0;
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_RA_PROPERTY, INDIGO_ALERT_STATE, NULL);
	}
	//- guider.GUIDER_GUIDE_RA.on_change
}

#pragma mark - Device API (guider)

static indigo_result guider_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result guider_attach(indigo_device *device) {
	if (indigo_guider_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		//+ guider.on_attach
		GUIDER_GUIDE_NORTH_ITEM->number.max = GUIDER_GUIDE_SOUTH_ITEM->number.max = 3000;
		GUIDER_GUIDE_EAST_ITEM->number.max = GUIDER_GUIDE_WEST_ITEM->number.max = 3000;
		//- guider.on_attach
		GUIDER_GUIDE_DEC_PROPERTY->hidden = false;
		GUIDER_GUIDE_RA_PROPERTY->hidden = false;
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return guider_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result guider_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	return indigo_guider_enumerate_properties(device, client, property);
}

static indigo_result guider_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		INDIGO_PROCESS_CONNECT(guider_connection_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(GUIDER_GUIDE_DEC_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(nyx_blocks_guiding(device), GUIDER_GUIDE_DEC_PROPERTY, "Mount is parked or slewing");
		//+ guider.GUIDER_GUIDE_DEC.on_change_request
		GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_NORTH_ITEM->number.target = 0;
		GUIDER_GUIDE_SOUTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.target = 0;
		//- guider.GUIDER_GUIDE_DEC.on_change_request
		INDIGO_COPY_VALUES_PROCESS_PRIORITY_CHANGE_ANYTIME(GUIDER_GUIDE_DEC_PROPERTY, guider_guide_dec_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(GUIDER_GUIDE_RA_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(nyx_blocks_guiding(device), GUIDER_GUIDE_RA_PROPERTY, "Mount is parked or slewing");
		//+ guider.GUIDER_GUIDE_RA.on_change_request
		GUIDER_GUIDE_EAST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.target = 0;
		GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_WEST_ITEM->number.target = 0;
		//- guider.GUIDER_GUIDE_RA.on_change_request
		INDIGO_COPY_VALUES_PROCESS_PRIORITY_CHANGE_ANYTIME(GUIDER_GUIDE_RA_PROPERTY, guider_guide_ra_handler);
		return INDIGO_OK;
	}
	return indigo_guider_change_property(device, client, property);
}

static indigo_result guider_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		guider_connection_handler(device);
	}
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_guider_detach(device);
}

#pragma mark - Device templates

static indigo_device mount_template = INDIGO_DEVICE_INITIALIZER(MOUNT_DEVICE_NAME, mount_attach, mount_enumerate_properties, mount_change_property, NULL, mount_detach);

static indigo_device guider_template = INDIGO_DEVICE_INITIALIZER(GUIDER_DEVICE_NAME, guider_attach, guider_enumerate_properties, guider_change_property, NULL, guider_detach);

#pragma mark - Main code

indigo_result indigo_mount_nyx(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	static nyx_private_data *private_data = NULL;
	static indigo_device *mount = NULL;
	static indigo_device *guider = NULL;

	SET_DRIVER_INFO(info, DRIVER_LABEL, __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch (action) {
		case INDIGO_DRIVER_INIT: {
			last_action = action;
			static indigo_device_match_pattern patterns[4] = { 0 };
			patterns[0].vendor_id = 0x303A;
			patterns[0].product_id = 0x9010;
			patterns[1].vendor_id = 0x303A;
			patterns[1].product_id = 0x9012;
			patterns[2].vendor_id = 0x303A;
			patterns[2].product_id = 0x9015;
			strcpy(patterns[3].product_string, "NYX");
			patterns[3].vendor_id = 0x0403;
			patterns[3].product_id = 0x6015;
			INDIGO_REGISER_MATCH_PATTERNS(mount_template, patterns, 4);
			private_data = (nyx_private_data *)indigo_safe_malloc(sizeof(nyx_private_data));
			mount = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &mount_template);
			mount->private_data = private_data;
			mount->master_device = mount;
			indigo_attach_device(mount);
			guider = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &guider_template);
			guider->private_data = private_data;
			guider->master_device = mount;
			indigo_attach_device(guider);
			break;

		}
		case INDIGO_DRIVER_SHUTDOWN: {
			VERIFY_NOT_CONNECTED(mount);
			VERIFY_NOT_CONNECTED(guider);
			last_action = action;
			if (guider != NULL) {
				indigo_detach_device(guider);
				indigo_safe_free(guider);
				guider = NULL;
			}
			if (mount != NULL) {
				indigo_detach_device(mount);
				indigo_safe_free(mount);
				mount = NULL;
			}
			if (private_data != NULL) {
				indigo_safe_free(private_data);
				private_data = NULL;
			}
			break;

		}
		case INDIGO_DRIVER_INFO:
			break;
	}

	return INDIGO_OK;
}
