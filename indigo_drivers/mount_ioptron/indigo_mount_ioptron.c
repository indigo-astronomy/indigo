// Copyright (c) 2018-2026 CloudMakers, s. r. o.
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

// This file generated from indigo_mount_ioptron.driver

#pragma mark - Includes

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_mount_driver.h>
#include <indigo/indigo_align.h>
#include <indigo/indigo_guider_driver.h>
#include <indigo/indigo_uni_io.h>

#include "indigo_mount_ioptron.h"

#pragma mark - Common definitions

#define DRIVER_VERSION       0x0300004A
#define DRIVER_NAME          "indigo_mount_ioptron"
#define DRIVER_LABEL         "iOptron Mount"
#define MOUNT_DEVICE_NAME    "iOptron Mount"
#define GUIDER_DEVICE_NAME   "iOptron Mount (guider)"
#define PRIVATE_DATA         ((ioptron_private_data *)device->private_data)

//+ define

#define RA_MIN_DIF           0.1
#define DEC_MIN_DIF          0.1
// a park or home the mount acknowledged but did not start within this time [s] failed
#define START_TIMEOUT        5.0
// Consecutive polls with a failed position readback, failures during the slew included, up to which a slew the
// controller reports as ended stays BUSY and the next poll retries; one more failure ends it ALERT.
#define POSITION_READ_RETRIES 2
// the sidereal rate ["/s], MOUNT_TRACK_RATE_OFFSET is converted to the :RR custom rate in its units
#define SIDEREAL_RATE        15.0410686
// PRIVATE_DATA->last_custom_code before the first :RR of a session, outside the range of every protocol
#define CUSTOM_CODE_UNKNOWN  -1000000

typedef enum {
	UNKNOWN = 0,
	HC_8406,
	HC_8407,
	V1_0,
	V2_0,
	V2_5,
	V3_0
} protocol_type;

typedef struct {
	unsigned product;
	char *min_firmware;
	char *model;
	protocol_type protocol;
	bool has_encoders;
	bool can_park;
	bool can_search_home;
	bool has_pec;
	bool altaz;
} mount_type;

static mount_type PRODUCTS[] = {
	// firmware 210101+ -> 3.0, codes 10, 11, 25, 26, 30, 45, 46 and 60 meant other products before
	{   10, "210101", "SkyHunter", V3_0, false, true, false, false, false },
	{   11, "210101", "SkyHunterAA", V3_0, false, true, false, false, true },
	{   12, NULL, "HAE16", V3_0, false, true, true, false, false },
	{   13, NULL, "HAE16AA", V3_0, false, true, true, false, true },
	{   14, NULL, "HAE18", V3_0, false, true, true, false, false },
	{   22, NULL, "HAE18AA", V3_0, false, true, true, false, true },
	{   15, NULL, "HEM15", V3_0, false, true, true, false, false },
	{   16, NULL, "HEM15EC", V3_0, true, true, true, false, false },
	{   17, NULL, "HAE27BC", V3_0, false, true, true, false, false },
	{   18, NULL, "HAE27BCEC", V3_0, true, true, true, false, false },
	{   19, NULL, "HAE27BCAA", V3_0, false, true, true, false, true },
	{   20, NULL, "HAE27BCECAA", V3_0, false, true, true, false, true },
	{   25, "210101", "HEM27", V3_0, false, true, true, true, false },
	{   30, "210101", "HEM27EC", V3_0, true, true, true, false, false },
	{   26, "210101", "CEM26", V3_0, false, true, false, true, false },
	{   27, NULL, "CEM26EC", V3_0, true, true, false, false, false },
	{   28, NULL, "GEM28", V3_0, false, true, false, true, false },
	{   29, NULL, "GEM28EC", V3_0, true, true, false, false, false },
	{   31, NULL, "HAE29", V3_0, false, true, true, false, false },
	{   32, NULL, "HAE29EC", V3_0, true, true, true, false, false },
	{   33, NULL, "HAE29AA", V3_0, false, true, true, false, true },
	{   34, NULL, "HAE29ECAA", V3_0, false, true, true, false, true },
	{   36, NULL, "HAE29BC", V3_0, false, true, true, false, false },
	{   37, NULL, "HAE29BCEC", V3_0, true, true, true, false, false },
	{   38, NULL, "HAE29BCAA", V3_0, false, true, true, false, true },
	{   39, NULL, "HAE29BCECAA", V3_0, false, true, true, false, true },
	{   35, NULL, "HAZ31", V3_0, false, true, false, false, true },
	{   40, "210101", "CEM40", V3_0, false, true, true, true, false },
	{   41, "210101", "CEM40EC", V3_0, true, true, true, false, false },
	{   42, NULL, "HEM44", V3_0, false, true, true, false, false },
	{   45, "210101", "HEM44EC", V3_0, true, true, true, false, false },
	{   46, "210101", "HEM44A", V3_0, false, true, true, false, false },
	{   47, NULL, "HEM44AEC", V3_0, true, true, true, false, false },
	{   43, NULL, "GEM45", V3_0, false, true, true, true, false },
	{   44, NULL, "GEM45EC", V3_0, true, true, true, false, false },
	{   48, NULL, "HAE43", V3_0, false, true, true, false, false },
	{   49, NULL, "HAE43EC", V3_0, true, true, true, false, false },
	{   50, NULL, "HAE43AA", V3_0, false, true, true, false, true },
	{   51, NULL, "HAE43ECAA", V3_0, false, true, true, false, true },
	{   53, NULL, "HAE43BC", V3_0, false, true, true, false, false },
	{   54, NULL, "HAE43BCEC", V3_0, true, true, true, false, false },
	{   55, NULL, "HAE43BCAA", V3_0, false, true, true, false, true },
	{   56, NULL, "HAE43BCECAA", V3_0, false, true, true, false, true },
	{   57, NULL, "HAE44BC", V3_0, false, true, false, false, false },
	{   58, NULL, "HAE44BCEC", V3_0, true, true, false, false, false },
	{   59, NULL, "HAE44BCAA", V3_0, false, true, false, false, true },
	{   60, "210101", "HAE44BCECAA", V3_0, false, true, false, false, true },
	{   52, NULL, "HAZ46", V3_0, false, true, false, false, true },
	{   62, NULL, "HAE69", V3_0, false, true, true, false, false },
	{   63, NULL, "HAE69EC", V3_0, true, true, true, false, false },
	{   64, NULL, "HAE69AA", V3_0, false, true, true, false, true },
	{   65, NULL, "HAE69ECAA", V3_0, false, true, true, false, true },
	{   66, NULL, "HAE69BC", V3_0, false, true, true, false, false },
	{   67, NULL, "HAE69BCEC", V3_0, true, true, true, false, false },
	{   68, NULL, "HAE69BCAA", V3_0, false, true, true, false, true },
	{   69, NULL, "HAE69BCECAA", V3_0, false, true, true, false, true },
	{   70, NULL, "CEM70", V3_0, false, true, true, true, false },
	{   71, NULL, "CEM70EC", V3_0, true, true, true, false, false },
	{   72, NULL, "CEM70EC2", V3_0, true, true, true, false, false },
	{   73, NULL, "HAZ71", V3_0, false, true, false, false, true },
	{  120, NULL, "CEM120", V3_0, false, true, true, true, false },
	{  121, NULL, "CEM120EC", V3_0, true, true, true, false, false },
	{  122, NULL, "CEM120EC2", V3_0, true, true, true, false, false },
	{  123, NULL, "HAZ130", V3_0, false, true, true, false, true },

	// firmware 171001+ -> 3.0
	{   45, "171001", "iEQ45Pro", V3_0, false, true, false, true, false },
	{   46, "171001", "iEQ45ProAA", V3_0, false, true, false, false, true },
	{   60, "171001", "CEM60", V3_0, false, true, true, true, false },
	{   61, "171001", "CEM60EC", V3_0, true, true, true, false, false },

	// firmware 161101+ -> 2.5
	{   45, "161101", "iEQ45Pro", V2_5, false, true, false, true, false },
	{   46, "161101", "iEQ45ProAA", V2_5, false, true, false, false, true },
	{   60, "161101", "CEM60", V2_5, false, true, true, true, false },
	{   61, "161101", "CEM60EC", V2_5, true, true, true, false, false },

	// fallback -> 2.5
	{   40, NULL, "CEM40", V2_5, false, true, true, true, false },
	{   41, NULL, "CEM40EC", V2_5, true, true, true, false, false },
	{   30, NULL, "iEQ30Pro", V2_5, false, true, false, true, false },
	{   25, NULL, "CEM25", V2_5, false, false, false, true, false },
	{   26, NULL, "CEM25EC", V2_5, false, false, false, true, false },
	{   11, NULL, "SmartEQPro+", V2_5, false, false, false, true, false },
	{ 5035, NULL, "AZMountPro", V2_5, false, false, false, false, true },
	{   10, NULL, "CubeII", V2_5, false, false, false, true, false },
	{ 5010, NULL, "CubeIIAA", V2_5, false, false, false, false, true },

	// firmware 140807 -> 2.0
	{   45, "140807", "iEQ45Pro", V2_0, false, true, false, true, false },
	{   46, "140807", "iEQ45ProAA", V2_0, false, true, false, false, true },
	{   60, "140807", "CEM60", V2_0, false, true, true, true, false },
	{   61, "140807", "CEM60EC", V2_0, true, true, true, false, false },

	// fallback -> 1.0
	{   45, NULL, "iEQ45Pro", V1_0, false, true, false, true, false },
	{   46, NULL, "iEQ45ProAA", V1_0, false, true, false, false, true },
	{   60, NULL, "CEM60", V1_0, false, true, false, true, false },
	{   61, NULL, "CEM60EC", V1_0, true, true, false, false, false },

	// firmware independent
	{ 8407, NULL, "iEQ45/iEQ30", HC_8407, false, true, false, false, false },
	{ 8497, NULL, "iEQ45 AA", HC_8407, false, true, false, false, true },
	{ 8408, NULL, "ZEQ25", HC_8407, false, true, false, false, false },
	{ 8498, NULL, "SmartEQ", HC_8407, false, true, false, false, false },
	{ 9035, NULL, "AZMountProSM", V3_0, false, false, false, false, true },
	{ 5045, NULL, "iEQ45ProAA", V3_0, false, true, false, false, true },
	{ 8035, NULL, "HAZ31SM", V3_0, false, true, false, false, true },
	{ 8052, NULL, "HAZ46SM", V3_0, false, true, false, false, true },
	{ 8033, NULL, "HAE29AASM", V3_0, false, true, false, false, true },
	{ 8034, NULL, "HAE29ECAASM", V3_0, false, true, false, false, true },
	{ 8050, NULL, "HAE43AASM", V3_0, false, true, false, false, true },
	{ 8051, NULL, "HAE43ECAASM", V3_0, false, true, false, false, true },
	{    0, NULL, "", V3_0, false, false, false, false, false },
};

//- define

#pragma mark - Property definitions

#define MOUNT_MERIDIAN_HANDLING_PROPERTY      (PRIVATE_DATA->mount_meridian_handling_property)
#define MOUNT_MERIDIAN_STOP_ITEM              (MOUNT_MERIDIAN_HANDLING_PROPERTY->items + 0)
#define MOUNT_MERIDIAN_FLIP_ITEM              (MOUNT_MERIDIAN_HANDLING_PROPERTY->items + 1)

#define MOUNT_MERIDIAN_HANDLING_PROPERTY_NAME "X_MOUNT_MERIDIAN_HANDLING"
#define MOUNT_MERIDIAN_STOP_ITEM_NAME         "STOP"
#define MOUNT_MERIDIAN_FLIP_ITEM_NAME         "FLIP"

#define MOUNT_MERIDIAN_LIMIT_PROPERTY      (PRIVATE_DATA->mount_meridian_limit_property)
#define MOUNT_MERIDIAN_LIMIT_ITEM          (MOUNT_MERIDIAN_LIMIT_PROPERTY->items + 0)

#define MOUNT_MERIDIAN_LIMIT_PROPERTY_NAME "X_MOUNT_MERIDIAN_LIMIT"
#define MOUNT_MERIDIAN_LIMIT_ITEM_NAME     "LIMIT"

#define MOUNT_PROTOCOL_PROPERTY        (PRIVATE_DATA->mount_protocol_property)
#define PROTOCOL_AUTO_ITEM             (MOUNT_PROTOCOL_PROPERTY->items + 0)
#define PROTOCOL_8406_ITEM             (MOUNT_PROTOCOL_PROPERTY->items + 1)
#define PROTOCOL_8407_ITEM             (MOUNT_PROTOCOL_PROPERTY->items + 2)
#define PROTOCOL_0100_ITEM             (MOUNT_PROTOCOL_PROPERTY->items + 3)
#define PROTOCOL_0200_ITEM             (MOUNT_PROTOCOL_PROPERTY->items + 4)
#define PROTOCOL_0205_ITEM             (MOUNT_PROTOCOL_PROPERTY->items + 5)
#define PROTOCOL_0300_ITEM             (MOUNT_PROTOCOL_PROPERTY->items + 6)

#define MOUNT_PROTOCOL_PROPERTY_NAME   "X_PROTOCOL_VERSION"
#define PROTOCOL_AUTO_ITEM_NAME        "AUTO"
#define PROTOCOL_8406_ITEM_NAME        "8406"
#define PROTOCOL_8407_ITEM_NAME        "8407"
#define PROTOCOL_0100_ITEM_NAME        "0100"
#define PROTOCOL_0200_ITEM_NAME        "0200"
#define PROTOCOL_0205_ITEM_NAME        "0205"
#define PROTOCOL_0300_ITEM_NAME        "0300"

#pragma mark - Private data definition

typedef struct {
	int count;
	indigo_uni_handle *handle;
	indigo_property *mount_meridian_handling_property;
	indigo_property *mount_meridian_limit_property;
	indigo_property *mount_protocol_property;
	//+ data
	int last_tracking_rate, last_slew_rate;
	char last_motion_ra, last_motion_dec;
	long last_custom_code;
	double track_rate_offset;
	char lastUTC[INDIGO_VALUE_SIZE];
	unsigned product;
	protocol_type protocol;
	mount_type *type;
	bool has_encoders;
	bool can_park;
	bool can_search_home;
	bool has_pec;
	bool altaz;
	bool z_pulses;
	char response[128];
	long time_difference;
	int utc_offset;
	bool slewing, tracking, parked, homed;
	bool goto_issued, coordinates_failed;
	int position_failures;
	bool goto_target_valid, goto_settling, stopping;
	double goto_target_ra, goto_target_dec;
	bool park_moving, home_moving;
	bool park_issued, home_issued;
	double park_deadline, home_deadline;
	indigo_device *mount_device, *guider_device;
	//- data
} ioptron_private_data;

#pragma mark - Low level code

//+ code

static void mount_equatorial_coordinates_handler(indigo_device *device);
static void mount_home_handler(indigo_device *device);
static void mount_motion_dec_handler(indigo_device *device);
static void mount_motion_ra_handler(indigo_device *device);
static void mount_park_handler(indigo_device *device);

static bool ioptron_validate_handle(indigo_device *device);
static bool ioptron_digits(const char *text, int count);

static bool ioptron_no_reply_command(indigo_device *device, char *command, ...) {
	if (!ioptron_validate_handle(device)) {
		return false;
	}
	long result = indigo_uni_discard(PRIVATE_DATA->handle);
	if (result >= 0) {
		va_list args;
		va_start(args, command);
		result = indigo_uni_vprintf(PRIVATE_DATA->handle, command, args);
		va_end(args);
	}
	if (result >= 0) {
		indigo_usleep(50000);
	} else {
		// a failed write may have lost the port
		ioptron_validate_handle(device);
	}
	return result >= 0;
}

static bool ioptron_simple_reply_command(indigo_device *device, char *command, ...) {
	if (!ioptron_validate_handle(device)) {
		return false;
	}
	long result = indigo_uni_discard(PRIVATE_DATA->handle);
	if (result >= 0) {
		va_list args;
		va_start(args, command);
		result = indigo_uni_vprintf(PRIVATE_DATA->handle, command, args);
		va_end(args);
	}
	if (result >= 0) {
		if (!strcmp(command, ":MountInfo#")) {
			// A short or foreign reply must not wait for the port's VTIME between bytes.
			result = indigo_uni_read_section2(PRIVATE_DATA->handle, PRIVATE_DATA->response, 4, "", "", INDIGO_DELAY(1), INDIGO_DELAY(0.1));
		} else if (!strcmp(command, ":CM#")) {
			result = indigo_uni_read_section(PRIVATE_DATA->handle, PRIVATE_DATA->response, 1, "", "", INDIGO_DELAY(10));
		} else {
			result = indigo_uni_read_section(PRIVATE_DATA->handle, PRIVATE_DATA->response, 1, "", "", INDIGO_DELAY(1));
		}
	}
	if (result > 0) {
		indigo_usleep(50000);
	} else {
		// a failed write or read may have lost the port, a missing reply has not
		ioptron_validate_handle(device);
	}
	return result > 0;
}

static bool ioptron_command(indigo_device *device, char *command, ...) {
	if (!ioptron_validate_handle(device)) {
		return false;
	}
	long result = indigo_uni_discard(PRIVATE_DATA->handle);
	if (result >= 0) {
		va_list args;
		va_start(args, command);
		result = indigo_uni_vprintf(PRIVATE_DATA->handle, command, args);
		va_end(args);
	}
	if (result >= 0) {
		if (!strcmp(command, ":V#")) {
			result = indigo_uni_read_section2(PRIVATE_DATA->handle, PRIVATE_DATA->response, sizeof(PRIVATE_DATA->response) - 1, "#", "#", INDIGO_DELAY(0.1), INDIGO_DELAY(0.1));
		} else {
			result = indigo_uni_read_section2(PRIVATE_DATA->handle, PRIVATE_DATA->response, sizeof(PRIVATE_DATA->response) - 1, "#", "#", INDIGO_DELAY(1), INDIGO_DELAY(0.1));
		}
	}
	if (result > 0) {
		indigo_usleep(50000);
	} else {
		// a failed write or read may have lost the port, a missing reply has not
		ioptron_validate_handle(device);
	}
	return result > 0;
}

static bool ioptron_open(indigo_device *device, const char **error_message) {
	char *name = DEVICE_PORT_ITEM->text.value;
	if (!indigo_uni_is_url(name, "ieq")) {
		if (DEVICE_BAUDRATE_ITEM->text.value[0] != '\0') {
			PRIVATE_DATA->handle = indigo_uni_open_serial_with_config2(name, DEVICE_BAUDRATE_ITEM->text.value, INDIGO_LOG_DEBUG, error_message);
			if (!ioptron_simple_reply_command(device, ":MountInfo#") || strlen(PRIVATE_DATA->response) < 4) {
				indigo_uni_close(&PRIVATE_DATA->handle);
			}
		} else {
			PRIVATE_DATA->handle = indigo_uni_open_serial_with_speed2(name, 9600, INDIGO_LOG_DEBUG, error_message);
			if (PRIVATE_DATA->handle != NULL) {
				bool reopenAt115200 = true;
				if (ioptron_command(device, ":V#") && *PRIVATE_DATA->response == 'V') {
					reopenAt115200 = false;
				} else if (ioptron_simple_reply_command(device, ":MountInfo#") && strlen(PRIVATE_DATA->response) == 4) {
					reopenAt115200 = false;
				}
				if (reopenAt115200) {
					indigo_uni_close(&PRIVATE_DATA->handle);
					PRIVATE_DATA->handle = indigo_uni_open_serial_with_speed2(name, 115200, INDIGO_LOG_DEBUG, error_message);
					if (!ioptron_simple_reply_command(device, ":MountInfo#") || strlen(PRIVATE_DATA->response) != 4) {
						indigo_uni_close(&PRIVATE_DATA->handle);
					}
				}
			}
		}
	} else {
		PRIVATE_DATA->handle = indigo_uni_open_url(name, 4030, INDIGO_TCP_HANDLE, INDIGO_LOG_DEBUG);
	}
	return PRIVATE_DATA->handle != NULL;
}

static void ioptron_close(indigo_device *device) {
	indigo_uni_close(&PRIVATE_DATA->handle);
}

static void mount_connection_handler(indigo_device *device);
static void guider_connection_handler(indigo_device *device);

// Runs the regular disconnection of a device that shared the lost port and then publishes ALERT for the loss.
static void ioptron_connection_lost(indigo_device *device) {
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
static bool ioptron_validate_handle(indigo_device *device) {
	if (PRIVATE_DATA->handle == NULL) {
		return false;
	}
	if (indigo_uni_is_connection_lost(PRIVATE_DATA->handle)) {
		ioptron_close(device);
		indigo_device *master = device->master_device;
		indigo_device *slaves[8];
		int count = indigo_query_slave_devices(master, slaves, 7);
		indigo_execute_handler(master, ioptron_connection_lost);
		for (int i = 0; i < count; i++) {
			indigo_execute_handler(slaves[i], ioptron_connection_lost);
		}
		return false;
	}
	return true;
}

// ---------------------------------------------------------------------  low level mount commands

static bool ioptron_detect_mount(indigo_device *device) {
	PRIVATE_DATA->protocol = UNKNOWN;
	PRIVATE_DATA->product = 0;
	PRIVATE_DATA->has_encoders = false;
	PRIVATE_DATA->can_park = true;
	PRIVATE_DATA->has_pec = true;
	PRIVATE_DATA->altaz = false;
	indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, "N/A");
	indigo_set_text_item_value(INFO_DEVICE_FW_REVISION_ITEM, "N/A");
	if (PROTOCOL_8406_ITEM->sw.value) {
		PRIVATE_DATA->protocol = HC_8406;
		indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, "HC8406 mount");
	} else if (PROTOCOL_8407_ITEM->sw.value) {
		PRIVATE_DATA->protocol = HC_8407;
		indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, "HC8407 mount");
	} else if (PROTOCOL_0100_ITEM->sw.value) {
		PRIVATE_DATA->protocol = V1_0;
		indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, "Protocol 1.0 mount");
	} else if (PROTOCOL_0200_ITEM->sw.value) {
		PRIVATE_DATA->protocol = V2_0;
		indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, "Protocol 2.0 mount");
	} else if (PROTOCOL_0205_ITEM->sw.value) {
		PRIVATE_DATA->protocol = V2_5;
		indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, "Protocol 2.5 mount");
	} else if (PROTOCOL_0300_ITEM->sw.value) {
		PRIVATE_DATA->protocol = V3_0;
		indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, "Protocol 3.0 mount");
	}
	if (PRIVATE_DATA->protocol == UNKNOWN) {
		if (ioptron_simple_reply_command(device, ":MountInfo#")) {
			PRIVATE_DATA->protocol = UNKNOWN;
			PRIVATE_DATA->product = atoi(PRIVATE_DATA->response);
			if (ioptron_command(device, ":FW1#") && *PRIVATE_DATA->response) {
				/* :FW1# returns the main-board firmware (6) followed by the hand-controller firmware (6).
				   Some controllers (e.g. the SmartEQ) report an all-zero main-board field; fall back to the
				   hand-controller firmware so the model/firmware rules below get a usable revision. */
				char *firmware = PRIVATE_DATA->response;
				if (strlen(firmware) >= 12 && !strncmp(firmware, "000000", 6)) {
					firmware += 6;
				}
				firmware[6] = 0;
				indigo_set_text_item_value(INFO_DEVICE_FW_REVISION_ITEM, firmware);
				for (int i = 0; PRODUCTS[i].product; i++) {
					mount_type *type = PRODUCTS + i;
					if (type->product == PRIVATE_DATA->product && (type->min_firmware == NULL || strncmp(type->min_firmware, INFO_DEVICE_FW_REVISION_ITEM->text.value, 6) <= 0)) {
						indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, type->model);
						PRIVATE_DATA->type = type;
						PRIVATE_DATA->protocol = type->protocol;
						PRIVATE_DATA->has_encoders = type->has_encoders;
						PRIVATE_DATA->can_park = type->can_park;
						PRIVATE_DATA->can_search_home = type->can_search_home;
						PRIVATE_DATA->has_pec = type->has_pec;
						PRIVATE_DATA->altaz = type->altaz;
						break;
					}
				}
			}
		} else {
			indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, "HC8406");
			PRIVATE_DATA->protocol = HC_8406;
			PRIVATE_DATA->can_park = true;
		}
	} else if (PRIVATE_DATA->protocol >= HC_8407) {
		if (ioptron_command(device, ":FW1#") && *PRIVATE_DATA->response) {
			PRIVATE_DATA->response[6] = 0;
			indigo_set_text_item_value(INFO_DEVICE_FW_REVISION_ITEM, PRIVATE_DATA->response);
		}
	}
	if (PRIVATE_DATA->protocol == UNKNOWN) {
		if (strncmp("140807", INFO_DEVICE_FW_REVISION_ITEM->text.value, 6) > 0) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Unknown mount model (%04u %s), protocol 1.0 assumed", PRIVATE_DATA->product, INFO_DEVICE_FW_REVISION_ITEM->text.value);
			PRIVATE_DATA->protocol = V1_0;
		} else if (strncmp("161101", INFO_DEVICE_FW_REVISION_ITEM->text.value, 6) > 0) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Unknown mount model (%04u %s), protocol 2.0 assumed", PRIVATE_DATA->product, INFO_DEVICE_FW_REVISION_ITEM->text.value);
			PRIVATE_DATA->protocol = V2_0;
		} else if (ioptron_command(device, ":GLS#")) {
			if (strlen(PRIVATE_DATA->response) == 19) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Unknown mount model (%04u %s), protocol 2.5 assumed", PRIVATE_DATA->product, INFO_DEVICE_FW_REVISION_ITEM->text.value);
				PRIVATE_DATA->protocol = V2_5;
			} else if (strlen(PRIVATE_DATA->response) == 23) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Unknown mount model (%04u %s), protocol 3.0 assumed", PRIVATE_DATA->product, INFO_DEVICE_FW_REVISION_ITEM->text.value);
				PRIVATE_DATA->protocol = V3_0;
			}
		}
	} else {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Mount %s (%04d, %s, %s, %s, %s)", INFO_DEVICE_MODEL_ITEM->text.value, PRIVATE_DATA->product, PRIVATE_DATA->can_park ? "can park" : "can't park", PRIVATE_DATA->has_encoders ? "has encoders" : "no encoders", PRIVATE_DATA->has_pec ? "has PEC" : "no PEC", PRIVATE_DATA->altaz ? "alt-azimuth" : "equatorial");
	}
	// Firmware 210101 and later takes timed guide pulses as :ZS/:ZQ/:ZE/:ZC, :Mn/:Ms/:Me/:Mw are deprecated there.
	PRIVATE_DATA->z_pulses = PRIVATE_DATA->protocol == V3_0 && ioptron_digits(INFO_DEVICE_FW_REVISION_ITEM->text.value, 6) && strncmp(INFO_DEVICE_FW_REVISION_ITEM->text.value, "210101", 6) >= 0;
	if (PRIVATE_DATA->protocol != UNKNOWN) {
		indigo_update_property(device, INFO_PROPERTY, NULL);
		indigo_set_text_item_value(MOUNT_INFO_VENDOR_ITEM, "iOptron");
		indigo_set_text_item_value(MOUNT_INFO_MODEL_ITEM, indigo_get_text_item_value(INFO_DEVICE_MODEL_ITEM));
		indigo_set_text_item_value(MOUNT_INFO_FIRMWARE_ITEM, indigo_get_text_item_value(INFO_DEVICE_FW_REVISION_ITEM));
		return true;
	}
	return false;
}

static bool ioptron_set_utc(indigo_device *device, time_t secs, int utc_offset) {
	PRIVATE_DATA->time_difference = time(NULL) - secs;
	PRIVATE_DATA->utc_offset = utc_offset;
	time_t seconds = secs + utc_offset * 3600;
	struct tm tm;
	indigo_gmtime(&seconds, &tm);
	if (PRIVATE_DATA->protocol == HC_8406) {
		if (!ioptron_command(device, ":SL %02d:%02d:%02d#", tm.tm_hour, tm.tm_min, tm.tm_sec) || *PRIVATE_DATA->response != '1') {
			MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		} else {
			if (!ioptron_simple_reply_command(device, ":SC %02d/%02d/%02d#", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100)) {
				MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
			} else {
				if (!ioptron_simple_reply_command(device, ":SG %+03d#", utc_offset) || *PRIVATE_DATA->response != '1') {
					MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
				} else {
					return true;
				}
			}
		}
	} else if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0) {
		if (!ioptron_simple_reply_command(device, ":SL %02d:%02d:%02d#", tm.tm_hour, tm.tm_min, tm.tm_sec) || *PRIVATE_DATA->response != '1') {
			MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		} else {
			if (!ioptron_simple_reply_command(device, ":SC %02d/%02d/%02d#", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100) || *PRIVATE_DATA->response != '1') {
				MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
			} else {
				if (!ioptron_simple_reply_command(device, ":SG %+03d:00#", utc_offset) || *PRIVATE_DATA->response != '1') {
					MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
				} else {
					if (!ioptron_simple_reply_command(device, ":SDS%d#", indigo_get_dst_state()) || *PRIVATE_DATA->response != '1') {
						MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
					} else {
						return true;
					}
				}
			}
		}
	} else if (PRIVATE_DATA->protocol == V2_0 || PRIVATE_DATA->protocol == V2_5) {
		if (!ioptron_simple_reply_command(device, ":SL%02d%02d%02d#", tm.tm_hour, tm.tm_min, tm.tm_sec) || *PRIVATE_DATA->response != '1') {
			MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		} else {
			if (!ioptron_simple_reply_command(device, ":SC%02d%02d%02d#", tm.tm_year % 100, tm.tm_mon + 1, tm.tm_mday) || *PRIVATE_DATA->response != '1') {
				MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
			} else {
				if (!ioptron_simple_reply_command(device, ":SG%+04d#", utc_offset * 60) || *PRIVATE_DATA->response != '1') {
					MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
				} else {
					if (!ioptron_simple_reply_command(device, ":SDS%d#", indigo_get_dst_state()) || *PRIVATE_DATA->response != '1') {
						MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
					} else {
						return true;
					}
				}
			}
		}
	} else if (PRIVATE_DATA->protocol == V3_0) {
		if (!ioptron_simple_reply_command(device, ":SUT%013llu#", (uint64_t)(secs - 946728000LL) * 1000ULL) || *PRIVATE_DATA->response != '1') {
			MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
		} else {
			if (!ioptron_simple_reply_command(device, ":SG%+04d#", utc_offset * 60) || *PRIVATE_DATA->response != '1') {
				MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
			} else {
				if (!ioptron_simple_reply_command(device, ":SDS%d#", indigo_get_dst_state()) || *PRIVATE_DATA->response != '1') {
					MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
				} else {
					return true;
				}
			}
		}
	}
	return false;
}

//		static bool ioptron_get_utc(indigo_device *device, time_t *secs, int *utc_offset) {
//			struct tm tm;
//			char sep;
//			memset(&tm, 0, sizeof(tm));
//			MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
//			if (PRIVATE_DATA->protocol == HC_8406) {
//				if (ioptron_command(device, ":GC#") && sscanf(PRIVATE_DATA->response, "%2d%c%2d%c%2d", &tm.tm_mon, &sep, &tm.tm_mday, &sep, &tm.tm_year) == 5) {
//					if (ioptron_command(device, ":GL#") && sscanf(PRIVATE_DATA->response, "%2d:%2d:%2d", &tm.tm_hour, &tm.tm_min, &tm.tm_sec) == 3) {
//						tm.tm_year += 100; // TODO: To be fixed in year 2100 :)
//						tm.tm_mon -= 1;
//						if (ioptron_command(device, ":GG#")) {
//							if (PRIVATE_DATA->response[0] ==  'E') {
//								*utc_offset = atoi(PRIVATE_DATA->response + 1);
//							} else {
//								*utc_offset = -atoi(PRIVATE_DATA->response + 1);
//							}
//							*secs = indigo_timegm(&tm) - *utc_offset * 3600;
//							PRIVATE_DATA->time_difference = time(NULL) - *secs;
//							return true;
//						}
//					}
//				}
//			} else if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == UNKNOWN) {
//				if (ioptron_command(device, ":GC#") && sscanf(PRIVATE_DATA->response, "%2d%c%2d%c%2d", &tm.tm_mon, &sep, &tm.tm_mday, &sep, &tm.tm_year) == 5) {
//					if (ioptron_command(device, ":GL#") && sscanf(PRIVATE_DATA->response, "%2d:%2d:%2d", &tm.tm_hour, &tm.tm_min, &tm.tm_sec) == 3) {
//						tm.tm_year += 100; // TODO: To be fixed in year 2100 :)
//						tm.tm_mon -= 1;
//						if (ioptron_command(device, ":GG#")) {
//							*utc_offset = atoi(PRIVATE_DATA->response);
//							*secs = indigo_timegm(&tm) - *utc_offset * 3600;
//							PRIVATE_DATA->time_difference = time(NULL) - *secs;
//							return true;
//						}
//					}
//				}
//			} else if (PRIVATE_DATA->protocol == V1_0 || PRIVATE_DATA->protocol == V2_0 || PRIVATE_DATA->protocol == V2_5) {
//				int offset;
//				if (ioptron_command(device, ":GLT#") && sscanf(PRIVATE_DATA->response, "%4d%c%2d%2d%2d%2d%2d%2d", &offset, &sep, &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) == 8) {
//					tm.tm_year += 100; // TODO: To be fixed in year 2100 :)
//					tm.tm_mon -= 1;
//					*utc_offset = offset / 60;
//					*secs = indigo_timegm(&tm) - *utc_offset * 3600;
//					PRIVATE_DATA->time_difference = time(NULL) - *secs;
//					return true;
//				}
//			} else if (PRIVATE_DATA->protocol == V3_0) {
//				if (ioptron_command(device, ":GUT#")) {
//					PRIVATE_DATA->response[4] = 0;
//					int offset = atoi(PRIVATE_DATA->response);
//					*utc_offset = offset / 60;
//					double jd = atoll(PRIVATE_DATA->response + 5) / 8.64e+7 + JD2000;
//					*secs = (time_t)((jd - DELTA_UT1_UTC - 2440587.5) * 86400.0);
//					PRIVATE_DATA->time_difference = time(NULL) - *secs;
//					return true;
//				}
//			}
//			return false;
//		}
//
//		static bool ioptron_get_site(indigo_device *device, double *latitude, double *longitude) {
//			if (PRIVATE_DATA->protocol == HC_8406 || PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0) {
//				if (ioptron_command(device, ":Gt#")) {
//					*latitude = indigo_stod(PRIVATE_DATA->response);
//					if (ioptron_command(device, ":Gg#")) {
//						*longitude = indigo_stod(PRIVATE_DATA->response);
//						return true;
//					}
//				}		
//			} else if (PRIVATE_DATA->protocol == V2_0) {
//				if (ioptron_command(device, ":Gt#")) {
//					*latitude = atol(PRIVATE_DATA->response) / 60.0 / 60.0;
//					if (ioptron_command(device, ":Gg#")) {
//						*longitude = atol(PRIVATE_DATA->response) / 60.0 / 60.0;
//						if (*longitude < 0) {
//							*longitude += 360;
//						}
//						return true;
//					}
//				}
//			} else if (PRIVATE_DATA->protocol == V2_5) {
//				if (ioptron_command(device, ":GLS#") && strlen(PRIVATE_DATA->response) == 19) {
//					char val[16];
//					memcpy(val, PRIVATE_DATA->response, 7);
//					val[7] = 0;
//					*longitude = atol(val) / 60.0 / 60.0;
//					if (*longitude < 0) {
//						*longitude += 360;
//					}
//					memcpy(val, PRIVATE_DATA->response + 7, 6);
//					val[6] = 0;
//					*latitude = atol(val) / 60.0 / 60.0 - 90;
//					return true;
//				}
//			} else if (PRIVATE_DATA->protocol == V3_0) {
//				if (ioptron_command(device, ":GLS#") && strlen(PRIVATE_DATA->response) == 23) {
//					char val[16];
//					memcpy(val, PRIVATE_DATA->response, 9);
//					val[9] = 0;
//					*longitude = atol(val) / 60.0 / 60.0 / 100.0;
//					if (*longitude < 0) {
//						*longitude += 360;
//					}
//					strncpy(val, PRIVATE_DATA->response + 9, 8);
//					val[8] = 0;
//					*latitude = atol(val) / 60.0 / 60.0 / 100.0 - 90;
//					return true;
//				}
//			}
//			return false;
//		}

static bool ioptron_set_site(indigo_device *device, double latitude, double longitude, double elevation) {
	char sexagesimal[128];
	if (longitude > 180) {
		longitude -= 360;
	}
	if (PRIVATE_DATA->protocol == HC_8406 || PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0) {
		if (ioptron_simple_reply_command(device, ":St %s#", indigo_dtos_r(latitude, "%+03d*%02d:%02.0f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1') {
			if (ioptron_simple_reply_command(device, ":Sg %s#", indigo_dtos_r(longitude, "%+04d*%02d:%02.0f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1') {
				return true;
			}
		}
	} else if (PRIVATE_DATA->protocol == V2_0 || PRIVATE_DATA->protocol == V2_5) {
		if (ioptron_simple_reply_command(device, ":St%+07.0f#", latitude * 60 * 60) && *PRIVATE_DATA->response == '1') {
			if (ioptron_simple_reply_command(device, ":Sg%+07.0f#", longitude * 60 * 60) && *PRIVATE_DATA->response == '1') {
				return true;
			}
		}
	} else if (PRIVATE_DATA->protocol == V3_0) {
		if (ioptron_simple_reply_command(device, ":SLA%+09.0f#", latitude * 60 * 60 * 100) && *PRIVATE_DATA->response == '1') {
			if (ioptron_simple_reply_command(device, ":SLO%+09.0f#", longitude * 60 * 60 * 100) && *PRIVATE_DATA->response == '1') {
				return true;
			}
		}
	}
	return false;
}

// Rounds RA to the device resolution (units per hour) and wraps it into [0, 24), so a value just below the
// wrap point is never sent as 24 hours or as 60 seconds.
static double ioptron_device_ra(double ra, double units_per_hour) {
	ra = fmod(round(ra * units_per_hour) / units_per_hour, 24.0);
	return ra < 0 ? ra + 24.0 : ra;
}

static bool ioptron_park(indigo_device *device) {
	char sexagesimal[128];
	if (PRIVATE_DATA->protocol == HC_8406) {
		if (ioptron_simple_reply_command(device, ":PK#") && *PRIVATE_DATA->response == '1') {
			return true;
		}
	} else if (PRIVATE_DATA->protocol == HC_8407) {
		if (ioptron_simple_reply_command(device, ":MP1#") && *PRIVATE_DATA->response == '1') {
			return true;
		}
	} else if (PRIVATE_DATA->protocol == V1_0) {
		double ra = MOUNT_LST_TIME_ITEM->number.value;
		if (ioptron_simple_reply_command(device, ":Sr %s#", indigo_dtos_r(ioptron_device_ra(ra, 3600), "%02d:%02d:%02.0f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1') {
			double dec = MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value >= 0 ? 90.0 : -90.0;
			if (ioptron_simple_reply_command(device, ":Sd %s#", indigo_dtos_r(dec, "%+03d*%02d:%02.0f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1') {
				if (ioptron_simple_reply_command(device, ":MP1#") && *PRIVATE_DATA->response == '1') {
					return true;
				}
			}
		}
	} else if (PRIVATE_DATA->protocol == V2_0) {
		double ra = MOUNT_LST_TIME_ITEM->number.value;
		if (ioptron_simple_reply_command(device, ":Sr%08.0f#", ioptron_device_ra(ra, 3600000) * 60 * 60 * 1000) && *PRIVATE_DATA->response == '1') {
			double dec = MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value >= 0 ? 90.0 : -90.0;
			if (ioptron_simple_reply_command(device, ":Sd%+09.0f#", dec * 60 * 60 * 100) && *PRIVATE_DATA->response == '1') {
				if (ioptron_simple_reply_command(device, ":MP1#") && *PRIVATE_DATA->response == '1') {
					return true;
				}
			}
		}
	} else if (PRIVATE_DATA->protocol == V2_5 || PRIVATE_DATA->protocol == V3_0) {
		if (ioptron_simple_reply_command(device, ":MP1#") && *PRIVATE_DATA->response == '1') {
			return true;
		}
	}
	return false;
}

static bool ioptron_unpark(indigo_device *device) {
	if (PRIVATE_DATA->protocol >= HC_8407) {
		if (ioptron_simple_reply_command(device, ":MP0#") && *PRIVATE_DATA->response == '1') {
			return true;
		}
	}
	return false;
}

static bool ioptron_park_set_default(indigo_device *device) {
	if (PRIVATE_DATA->protocol == V2_5 || PRIVATE_DATA->protocol == V3_0) {
		if (ioptron_simple_reply_command(device, ":SPA%09d#", 0 * 60 * 60 * 100) && *PRIVATE_DATA->response == '1') {
			double latitude = MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value;
			if (ioptron_simple_reply_command(device, ":SPH%08d#", (int)(fabs(latitude) * 60 * 60 * 100)) && *PRIVATE_DATA->response == '1') {
				return true;
			}
		}
	}
	return false;
}

static bool ioptron_park_set_current(indigo_device *device) {
	if (PRIVATE_DATA->protocol == V2_5 || PRIVATE_DATA->protocol == V3_0) {
		if (ioptron_command(device, ":GAC#") && *PRIVATE_DATA->response == '+') {
			char alt[9], az[10];
			strncpy(alt, PRIVATE_DATA->response + 1, 8);
			alt[8] = 0;
			strncpy(az, PRIVATE_DATA->response + 9, 9);
			az[9] = 0;
			if (ioptron_simple_reply_command(device, ":SPH%s#", alt) && *PRIVATE_DATA->response == '1') {
				if (ioptron_simple_reply_command(device, ":SPA%s#", az) && *PRIVATE_DATA->response == '1') {
					return true;
				}
			}
		}
	}
	return false;
}

static bool ioptron_home(indigo_device *device) {
	if (PRIVATE_DATA->protocol >= HC_8406) {
		if (ioptron_simple_reply_command(device, ":MH#") && *PRIVATE_DATA->response == '1') {
			return true;
		}
	}
	return false;
}

static bool ioptron_search_home(indigo_device *device) {
	if (PRIVATE_DATA->protocol >= V2_0) {
		if (ioptron_simple_reply_command(device, ":MSH#") && *PRIVATE_DATA->response == '1') {
			return true;
		}
	}
	return false;
}

static bool ioptron_is_digit(char c) {
	return c >= '0' && c <= '9';
}

static bool ioptron_digits(const char *text, int count) {
	for (int i = 0; i < count; i++) {
		if (!ioptron_is_digit(text[i])) {
			return false;
		}
	}
	return true;
}

static bool ioptron_signed_digits(const char *text, int count) {
	return (*text == '+' || *text == '-') && ioptron_digits(text + 1, count);
}

// Parses "HH:MM:SS[.S]" (hours) or "sDD*MM:SS" (degrees) readback.
static bool ioptron_parse_sexagesimal(const char *text, bool hours, double *value) {
	int sign = 1;
	if (!hours && (*text == '+' || *text == '-')) {
		sign = *text++ == '-' ? -1 : 1;
	}
	if (!ioptron_digits(text, 2) || text[2] != (hours ? ':' : '*') || !ioptron_digits(text + 3, 2) || text[5] != ':' || !ioptron_digits(text + 6, 2)) {
		return false;
	}
	double seconds = atoi(text + 6);
	if (text[8] == '.' && ioptron_is_digit(text[9]) && text[10] == 0) {
		seconds += (text[9] - '0') / 10.0;
	} else if (text[8] != 0) {
		return false;
	}
	int major = atoi(text);
	int minutes = atoi(text + 3);
	if (minutes > 59 || seconds >= 60 || major > (hours ? 23 : 90)) {
		return false;
	}
	*value = sign * (major + minutes / 60.0 + seconds / 3600.0);
	return true;
}

static bool ioptron_get_coordinates(indigo_device *device, double *ra, double *dec) {
	if (PRIVATE_DATA->protocol == HC_8406 || PRIVATE_DATA->protocol == HC_8407) {
		double ra_value, dec_value;
		if (!ioptron_command(device, ":GR#") || !ioptron_parse_sexagesimal(PRIVATE_DATA->response, true, &ra_value)) {
			return false;
		}
		if (!ioptron_command(device, ":GD#") || !ioptron_parse_sexagesimal(PRIVATE_DATA->response, false, &dec_value)) {
			return false;
		}
		*ra = ra_value;
		*dec = dec_value;
		if (PRIVATE_DATA->product != 8498 && ioptron_command(device, ":pS#")) {
			if (!strcmp(PRIVATE_DATA->response, "East") || !strcmp(PRIVATE_DATA->response, "0")) {
				indigo_set_switch(MOUNT_SIDE_OF_PIER_PROPERTY, MOUNT_SIDE_OF_PIER_EAST_ITEM, true);
			} else if (!strcmp(PRIVATE_DATA->response, "West") || !strcmp(PRIVATE_DATA->response, "1")) {
				indigo_set_switch(MOUNT_SIDE_OF_PIER_PROPERTY, MOUNT_SIDE_OF_PIER_WEST_ITEM, true);
			}
		}
		return true;
	} else if (PRIVATE_DATA->protocol == V1_0) {
		long ra_raw, dec_raw;
		if (ioptron_command(device, ":GEC#") && strlen(PRIVATE_DATA->response) == 19 && ioptron_signed_digits(PRIVATE_DATA->response, 9) && ioptron_digits(PRIVATE_DATA->response + 10, 9) && sscanf(PRIVATE_DATA->response, "%10ld%9ld", &dec_raw, &ra_raw) == 2) {
			*ra = ra_raw / 100.0 / 60.0 / 60.0;
			*dec = dec_raw / 100.0 / 60.0 / 60.0;
			return true;
		}
	} else if (PRIVATE_DATA->protocol == V2_0 || PRIVATE_DATA->protocol == V2_5) {
		long ra_raw, dec_raw;
		if (ioptron_command(device, ":GEC#") && strlen(PRIVATE_DATA->response) == 17 && ioptron_signed_digits(PRIVATE_DATA->response, 8) && ioptron_digits(PRIVATE_DATA->response + 9, 8) && sscanf(PRIVATE_DATA->response, "%9ld%8ld", &dec_raw, &ra_raw) == 2) {
			*ra = ra_raw / 1000.0 / 60.0 / 60.0;
			*dec = dec_raw / 100.0 / 60.0 / 60.0;
			return true;
		}
	} else if (PRIVATE_DATA->protocol == V3_0) {
		long ra_raw, dec_raw;
		char side_of_pier, pointing_state;
		if (ioptron_command(device, ":GEP#") && strlen(PRIVATE_DATA->response) == 20 && ioptron_signed_digits(PRIVATE_DATA->response, 8) && ioptron_digits(PRIVATE_DATA->response + 9, 11) && sscanf(PRIVATE_DATA->response, "%9ld%9ld%c%c", &dec_raw, &ra_raw, &side_of_pier, &pointing_state) == 4) {
			*ra = ra_raw / 100.0 / 60.0 / 60.0 / 15;
			*dec = dec_raw / 100.0 / 60.0 / 60.0;
			if (PRIVATE_DATA->altaz) {
				// Side of pier is meaningless for an alt-azimuth mount.
			} else if (side_of_pier == '0') {
				indigo_set_switch(MOUNT_SIDE_OF_PIER_PROPERTY, MOUNT_SIDE_OF_PIER_EAST_ITEM, true);
			} else if (side_of_pier == '1') {
				indigo_set_switch(MOUNT_SIDE_OF_PIER_PROPERTY, MOUNT_SIDE_OF_PIER_WEST_ITEM, true);
			}
			return true;
		}
	}
	return false;
}

// Encodes a MOUNT_TRACK_RATE_OFFSET RA offset ["/s] as the :RR value of the protocol: 1.4/1.0/2.0 take the difference
// from the sidereal rate in [-0.0100, +0.0100], 2.5 a multiplier in [0.5000, 1.5000] and 3.0 in [0.1000, 1.9000], both
// in units of 1e-4. The mount turns the RA axis at multiplier x sidereal, the RA coordinate then changes at
// (1 - multiplier) x sidereal, so a positive offset is a multiplier below 1.
static bool ioptron_encode_offset(indigo_device *device, double offset, long *code, double *quantized) {
	double multiplier = 1 - offset / SIDEREAL_RATE;
	if (PRIVATE_DATA->protocol <= V2_0) {
		*code = lround((multiplier - 1) * 1e4);
		*quantized = -*code / 1e4 * SIDEREAL_RATE;
		return labs(*code) <= 100;
	}
	*code = lround(multiplier * 1e4);
	*quantized = (1 - *code / 1e4) * SIDEREAL_RATE;
	if (PRIVATE_DATA->protocol == V2_5) {
		return *code >= 5000 && *code <= 15000;
	}
	return *code >= 1000 && *code <= 19000;
}

// Selects the tracking rate (0 sidereal, 1 lunar, 2 solar, 3 King). A non-zero offset with the sidereal rate selects the
// custom rate 4 and sends it with :RR. Tracking is started only when start is true.
static bool ioptron_set_tracking_rate(indigo_device *device, char tracking_rate, double offset, bool start) {
	bool result;
	if (PRIVATE_DATA->protocol == HC_8406) {
		result = ioptron_simple_reply_command(device, ":STR%d#", tracking_rate) && *PRIVATE_DATA->response == '1';
		if (result) {
			PRIVATE_DATA->last_tracking_rate = tracking_rate;
		}
	} else {
		bool custom = tracking_rate == 0 && offset != 0;
		long code = 0;
		double quantized = 0;
		if (custom && !ioptron_encode_offset(device, offset, &code, &quantized)) {
			return false;
		}
		result = ioptron_simple_reply_command(device, ":RT%d#", custom ? 4 : tracking_rate) && *PRIVATE_DATA->response == '1';
		if (result) {
			PRIVATE_DATA->last_tracking_rate = custom ? 4 : tracking_rate;
			if (custom && PRIVATE_DATA->last_custom_code != code) {
				if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0) {
					result = ioptron_simple_reply_command(device, ":RR %+08.4f#", code / 1e4) && *PRIVATE_DATA->response == '1';
				} else if (PRIVATE_DATA->protocol == V2_0) {
					result = ioptron_simple_reply_command(device, ":RR%+08.4f#", code / 1e4) && *PRIVATE_DATA->response == '1';
				} else {
					result = ioptron_simple_reply_command(device, ":RR%05ld#", code) && *PRIVATE_DATA->response == '1';
				}
				if (result) {
					PRIVATE_DATA->last_custom_code = code;
				}
			}
		}
		if (result) {
			PRIVATE_DATA->track_rate_offset = quantized;
		}
		result = result && (!start || (ioptron_simple_reply_command(device, ":ST1#") && *PRIVATE_DATA->response == '1'));
	}
	return result;
}

static bool ioptron_slew(indigo_device *device, double ra, double dec) {
	char sexagesimal[128];
	bool result = false;
	if (PRIVATE_DATA->protocol == HC_8406) {
		result = ioptron_simple_reply_command(device, ":Sr %s#", indigo_dtos_r(ioptron_device_ra(ra, 36000), "%02d:%02d:%04.1f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1';
	} else if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == UNKNOWN || PRIVATE_DATA->protocol == V1_0) {
		result = ioptron_simple_reply_command(device, ":Sr %s#", indigo_dtos_r(ioptron_device_ra(ra, 3600), "%02d:%02d:%02.0f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1';
	} else if (PRIVATE_DATA->protocol == V2_0 || PRIVATE_DATA->protocol == V2_5) {
		result = ioptron_simple_reply_command(device, ":Sr%08.0f#", ioptron_device_ra(ra, 3600000) * 60 * 60 * 1000) && *PRIVATE_DATA->response == '1';
	} else if (PRIVATE_DATA->protocol == V3_0) {
		result = ioptron_simple_reply_command(device, ":SRA%09.0f#", ioptron_device_ra(ra, 5400000) * 15 * 60 * 60 * 100) && *PRIVATE_DATA->response == '1';
	}
	if (result) {
		if (PRIVATE_DATA->protocol == HC_8406 || PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == UNKNOWN || PRIVATE_DATA->protocol == V1_0) {
			result= ioptron_simple_reply_command(device, ":Sd %s#", indigo_dtos_r(dec, "%+03d*%02d:%02.0f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1';
		} else if (PRIVATE_DATA->protocol >= V2_0) {
			result = ioptron_simple_reply_command(device, ":Sd%+09.0f#", dec * 60 * 60 * 100) && *PRIVATE_DATA->response == '1';
		}
	}
	if (result) {
		bool replied = false;
		if (PRIVATE_DATA->protocol == HC_8406) {
			replied = ioptron_simple_reply_command(device, ":MS#");
			result = replied && *PRIVATE_DATA->response == '0';
		} else if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0 || PRIVATE_DATA->protocol == V2_0 || PRIVATE_DATA->protocol == V2_5) {
			replied = ioptron_simple_reply_command(device, ":MS#");
			result = replied && *PRIVATE_DATA->response == '1';
		} else if (PRIVATE_DATA->protocol == V3_0) {
			replied = ioptron_simple_reply_command(device, ":MS1#");
			result = replied && *PRIVATE_DATA->response == '1';
		}
		if (replied && !result) {
			// HC8406 answers 1 (below the horizon) or 2 (above the upper limit) with a text, the later protocols 0.
			if (PRIVATE_DATA->protocol == HC_8406 && *PRIVATE_DATA->response == '1') {
				indigo_send_message(device, ALERT_PROPERTY, "Slew refused by the mount, the target is below the horizon");
			} else if (PRIVATE_DATA->protocol == HC_8406 && *PRIVATE_DATA->response == '2') {
				indigo_send_message(device, ALERT_PROPERTY, "Slew refused by the mount, the target is above the upper limit");
			} else {
				indigo_send_message(device, ALERT_PROPERTY, "Slew refused by the mount, the target is below the altitude limit or beyond the mechanical limits");
			}
		}
	}
	return result;
}

static bool ioptron_sync(indigo_device *device, double ra, double dec) {
	char sexagesimal[128];
	bool result = false;
	if (PRIVATE_DATA->protocol == HC_8406) {
		result = ioptron_simple_reply_command(device, ":Sr %s#", indigo_dtos_r(ioptron_device_ra(ra, 36000), "%02d:%02d:%04.1f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1';
	} else if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0) {
		result = ioptron_simple_reply_command(device, ":Sr %s#", indigo_dtos_r(ioptron_device_ra(ra, 3600), "%02d:%02d:%02.0f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1';
	} else if (PRIVATE_DATA->protocol == V2_0 || PRIVATE_DATA->protocol == V2_5) {
		result = ioptron_simple_reply_command(device, ":Sr%08.0f#", ioptron_device_ra(ra, 3600000) * 60 * 60 * 1000) && *PRIVATE_DATA->response == '1';
	} else if (PRIVATE_DATA->protocol == V3_0) {
		result = ioptron_simple_reply_command(device, ":SRA%09.0f#", ioptron_device_ra(ra, 5400000) * 15 * 60 * 60 * 100) && *PRIVATE_DATA->response == '1';
	}
	if (result) {
		if (PRIVATE_DATA->protocol == HC_8406 || PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == UNKNOWN || PRIVATE_DATA->protocol == V1_0) {
			result = ioptron_simple_reply_command(device, ":Sd %s#", indigo_dtos_r(dec, "%+03d*%02d:%02.0f", sexagesimal, sizeof(sexagesimal))) && *PRIVATE_DATA->response == '1';
		} else if (PRIVATE_DATA->protocol >= V2_0) {
			result = ioptron_simple_reply_command(device, ":Sd%+09.0f#", dec * 60 * 60 * 100) && *PRIVATE_DATA->response == '1';
		}
	}
	if (result) {
		if (PRIVATE_DATA->protocol == HC_8406) {
			result = ioptron_command(device, ":CMR#");
		} else {
			result = ioptron_simple_reply_command(device, ":CM#") && *PRIVATE_DATA->response == '1';
		}
	}

	return result;
}

static bool ioptron_move(indigo_device *device, int slew_rate, char direction) {
	bool result = true;
	if (PRIVATE_DATA->protocol == HC_8406) {
		// GOTONOVA 8406: guide speed (:RG#) or 16x/64x/512x (:RCn#), continuous :Mx#
		if (PRIVATE_DATA->last_slew_rate != slew_rate) {
			if (slew_rate <= 1) {
				result = ioptron_no_reply_command(device, ":RG#");
			} else {
				result = ioptron_no_reply_command(device, ":RC%d#", slew_rate <= 3 ? 0 : slew_rate <= 5 ? 1 : 3);
			}
			if (result) {
				PRIVATE_DATA->last_slew_rate = slew_rate;
			}
		}
		return result && ioptron_no_reply_command(device, ":M%c#", direction);
	}
	if (PRIVATE_DATA->last_slew_rate != slew_rate) {
		result = ioptron_simple_reply_command(device, ":SR%d#", slew_rate) && *PRIVATE_DATA->response == '1';
		if (result) {
			PRIVATE_DATA->last_slew_rate = slew_rate;
		}
	}
	if (result) {
		result = ioptron_no_reply_command(device, ":m%c#", direction);
	}
	return result;
}

static bool ioptron_stop(indigo_device *device) {
	if (PRIVATE_DATA->protocol == HC_8406) {
		return ioptron_no_reply_command(device, ":Q#");
	} else {
		if (ioptron_simple_reply_command(device, ":Q#")) {
			if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0 || PRIVATE_DATA->protocol == V2_0 || PRIVATE_DATA->protocol == V2_5) {
				return ioptron_no_reply_command(device, ":q#");
			} else {
				return true;
			}
		}
	}
	return false;
}

// Stops arrow motion of one axis only; the other axis keeps moving.
static bool ioptron_stop_axis(indigo_device *device, bool ra_axis) {
	switch (PRIVATE_DATA->protocol) {
		case HC_8406:
			return ioptron_no_reply_command(device, ra_axis ? ":Qe#" : ":Qn#");
		case HC_8407: {
			// 1.4 has only :q# for both axes, so restart the other axis afterwards.
			char other = ra_axis ? PRIVATE_DATA->last_motion_dec : PRIVATE_DATA->last_motion_ra;
			if (!ioptron_no_reply_command(device, ":q#")) {
				return false;
			}
			return other == 0 || ioptron_no_reply_command(device, ":m%c#", other);
		}
		case V1_0:
			return ioptron_no_reply_command(device, ra_axis ? ":qR#" : ":qD#");
		default:
			return ioptron_simple_reply_command(device, ra_axis ? ":qR#" : ":qD#") && *PRIVATE_DATA->response == '1';
	}
}

static bool ioptron_set_tracking(indigo_device *device, bool on) {
	return ioptron_simple_reply_command(device, ":ST%c#", on ? '1' : '0') && *PRIVATE_DATA->response == '1';
}

static bool ioptron_set_guide_rate(indigo_device *device, int ra, int dec) {
	if (PRIVATE_DATA->protocol == HC_8407 && (ra < 10 || (ra > 90 && ra < 100) || ra > 100)) {
		return false;
	} else if (PRIVATE_DATA->protocol == V1_0 && (ra < 10 || ra > 80)) {
		return false;
	} else if (PRIVATE_DATA->protocol == V2_0 && (ra < 10 || ra > 90)) {
		return false;
	} else if ((PRIVATE_DATA->protocol == V2_5 || PRIVATE_DATA->protocol == V3_0) && (ra < 1 || ra > 90 || dec < 10 || dec > 99)) {
		return false;
	}
	bool result = false;
	if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0 || PRIVATE_DATA->protocol == V2_0) {
		result = ioptron_simple_reply_command(device, ":RG%03d#", ra) && *PRIVATE_DATA->response == '1';
	} else if (PRIVATE_DATA->protocol == V2_5 || PRIVATE_DATA->protocol == V3_0) {
		result = ioptron_simple_reply_command(device, ":RG%02d%02d#", ra, dec) && *PRIVATE_DATA->response == '1';
	}
	return result;
}

static bool ioptron_set_pec(indigo_device *device, bool on) {
	bool result = false;
	if (PRIVATE_DATA->protocol == V3_0 && !PRIVATE_DATA->has_encoders && PRIVATE_DATA->has_pec) {
		result = ioptron_simple_reply_command(device, ":SPP%c#",on ? '1' : '0') && *PRIVATE_DATA->response == '1';
	}
	return result;
}

static bool ioptron_set_pec_training(indigo_device *device, bool on) {
	bool result = false;
	if (PRIVATE_DATA->protocol == V3_0 && !PRIVATE_DATA->has_encoders && PRIVATE_DATA->has_pec) {
		result = ioptron_simple_reply_command(device, ":SPR%c#",on ? '1' : '0') && *PRIVATE_DATA->response == '1';
	}
	return result;
}

static bool ioptron_set_meridian_handling(indigo_device *device, bool flip, int degrees) {
	bool result = false;
	if (PRIVATE_DATA->protocol == V2_5 || PRIVATE_DATA->protocol == V3_0) {
		result = ioptron_simple_reply_command(device, ":SMT%c%02d#", flip ? '1' : '0', degrees) && *PRIVATE_DATA->response == '1';
	}
	return result;
}

static bool ioptron_guide_dec(indigo_device *device, int north, int south) {
	if (PRIVATE_DATA->protocol == HC_8406) {
		// 8406 has no timed pulses: continuous motion at guide speed, stopped by the finalizer.
		PRIVATE_DATA->last_slew_rate = -1;
		return ioptron_no_reply_command(device, ":RG#") && ioptron_no_reply_command(device, north > 0 ? ":Mn#" : ":Ms#");
	}
	if (PRIVATE_DATA->protocol == V3_0 && PRIVATE_DATA->altaz) {
		return false;
	}
	if (north > 0) {
		return ioptron_no_reply_command(device, PRIVATE_DATA->z_pulses ? ":ZE%05d#" : ":Mn%05d#", north);
	} else if (south > 0) {
		return ioptron_no_reply_command(device, PRIVATE_DATA->z_pulses ? ":ZC%05d#" : ":Ms%05d#", south);
	}
	return false;
}

static bool ioptron_guide_ra(indigo_device *device, int west, int east) {
	if (PRIVATE_DATA->protocol == HC_8406) {
		PRIVATE_DATA->last_slew_rate = -1;
		return ioptron_no_reply_command(device, ":RG#") && ioptron_no_reply_command(device, west > 0 ? ":Mw#" : ":Me#");
	}
	if (PRIVATE_DATA->protocol == V3_0 && PRIVATE_DATA->altaz) {
		return false;
	}
	if (west > 0) {
		return ioptron_no_reply_command(device, PRIVATE_DATA->z_pulses ? ":ZQ%05d#" : ":Mw%05d#", west);
	} else if (east > 0) {
		return ioptron_no_reply_command(device, PRIVATE_DATA->z_pulses ? ":ZS%05d#" : ":Me%05d#", east);
	}
	return false;
}

static bool ioptron_binary_reply(indigo_device *device, const char *command, bool *value) {
	if (ioptron_simple_reply_command(device, (char *)command) && (*PRIVATE_DATA->response == '0' || *PRIVATE_DATA->response == '1')) {
		*value = *PRIVATE_DATA->response == '1';
		return true;
	}
	return false;
}

// Decodes the documented system status digit; unknown digits are rejected.
static bool ioptron_decode_status(char status, bool *slewing, bool *tracking, bool *parked, bool *homed) {
	switch (status) {
		case '0': // stopped (not at zero position)
			break;
		case '1': // tracking with PEC disabled
		case '3': // guiding
		case '4': // meridian flipping
		case '5': // tracking with PEC enabled (only for non-encoder edition)
			*tracking = true;
			break;
		case '2': // slewing
			*slewing = true;
			break;
		case '6': // parked
			*parked = true;
			break;
		case '7': // stopped at zero position
			*homed = true;
			break;
		default:
			return false;
	}
	return true;
}

static bool ioptron_get_state(indigo_device *device) {
	bool slewing = false, tracking = false, parked = false, homed = false;
	bool result = false;
	if (PRIVATE_DATA->protocol == HC_8406) {
		result = ioptron_binary_reply(device, ":SE?#", &slewing);
	} else if (PRIVATE_DATA->protocol == HC_8407) {
		result = PRIVATE_DATA->product == 8498 || ioptron_binary_reply(device, ":AP#", &parked);
		result = result && ioptron_binary_reply(device, ":AH#", &homed);
		result = result && ioptron_binary_reply(device, ":AT#", &tracking);
		result = result && ioptron_binary_reply(device, ":SE?#", &slewing);
	} else if (PRIVATE_DATA->protocol == V1_0 || PRIVATE_DATA->protocol == V2_0) {
		result = ioptron_command(device, ":GAS#") && strlen(PRIVATE_DATA->response) == 6 && ioptron_digits(PRIVATE_DATA->response, 6) && ioptron_decode_status(PRIVATE_DATA->response[1], &slewing, &tracking, &parked, &homed);
	} else if (PRIVATE_DATA->protocol == V2_5) {
		result = ioptron_command(device, ":GLS#") && strlen(PRIVATE_DATA->response) == 19 && ioptron_signed_digits(PRIVATE_DATA->response, 18) && ioptron_decode_status(PRIVATE_DATA->response[14], &slewing, &tracking, &parked, &homed);
	} else if (PRIVATE_DATA->protocol == V3_0) {
		result = ioptron_command(device, ":GLS#") && strlen(PRIVATE_DATA->response) == 23 && ioptron_signed_digits(PRIVATE_DATA->response, 22) && ioptron_decode_status(PRIVATE_DATA->response[18], &slewing, &tracking, &parked, &homed);
	}
	if (result) {
		PRIVATE_DATA->slewing = slewing;
		PRIVATE_DATA->tracking = tracking;
		PRIVATE_DATA->parked = parked;
		PRIVATE_DATA->homed = homed;
	}
	return result;
}

// The custom rate 4 is shown as SIDEREAL, its offset is read separately; the code read stays in last_tracking_rate.
static bool ioptron_apply_track_rate(indigo_device *device, char code) {
	if (code >= '0' && code <= '4') {
		PRIVATE_DATA->last_tracking_rate = code - '0';
	}
	switch (code) {
		case '0':
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_SIDEREAL_ITEM, true);
			return true;
		case '1':
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_LUNAR_ITEM, true);
			return true;
		case '2':
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_SOLAR_ITEM, true);
			return true;
		case '3':
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_KING_ITEM, true);
			return true;
		case '4':
			indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_SIDEREAL_ITEM, true);
			return true;
	}
	return false;
}

// Reads the tracking rate the mount uses into MOUNT_TRACK_RATE.
static bool ioptron_read_track_rate(indigo_device *device) {
	switch (PRIVATE_DATA->protocol) {
		case HC_8407:
			return ioptron_simple_reply_command(device, ":QT#") && strlen(PRIVATE_DATA->response) == 1 && ioptron_apply_track_rate(device, *PRIVATE_DATA->response);
		case V1_0:
		case V2_0:
			return ioptron_command(device, ":GAS#") && strlen(PRIVATE_DATA->response) == 6 && ioptron_apply_track_rate(device, PRIVATE_DATA->response[2]);
		case V2_5:
			return ioptron_command(device, ":GLS#") && strlen(PRIVATE_DATA->response) == 19 && ioptron_apply_track_rate(device, PRIVATE_DATA->response[15]);
		case V3_0:
			return ioptron_command(device, ":GLS#") && strlen(PRIVATE_DATA->response) == 23 && ioptron_apply_track_rate(device, PRIVATE_DATA->response[19]);
		default:
			return false;
	}
}

// Reads the meridian treatment the mount keeps (:GMT# "<flip><limit>") into MOUNT_MERIDIAN_HANDLING and MOUNT_MERIDIAN_LIMIT.
static bool ioptron_read_meridian_handling(indigo_device *device) {
	if (PRIVATE_DATA->protocol != V3_0 || PRIVATE_DATA->altaz || !ioptron_command(device, ":GMT#") || strlen(PRIVATE_DATA->response) != 3 || !ioptron_digits(PRIVATE_DATA->response, 3) || PRIVATE_DATA->response[0] > '1') {
		return false;
	}
	int limit = atoi(PRIVATE_DATA->response + 1);
	if (limit > MOUNT_MERIDIAN_LIMIT_ITEM->number.max) {
		return false;
	}
	indigo_set_switch(MOUNT_MERIDIAN_HANDLING_PROPERTY, PRIVATE_DATA->response[0] == '1' ? MOUNT_MERIDIAN_FLIP_ITEM : MOUNT_MERIDIAN_STOP_ITEM, true);
	MOUNT_MERIDIAN_LIMIT_ITEM->number.value = MOUNT_MERIDIAN_LIMIT_ITEM->number.target = limit;
	return true;
}

static bool ioptron_get_guide_rate(indigo_device *device, int *ra, int *dec) {
	if (!ioptron_command(device, ":AG#")) {
		return false;
	}
	const char *reply = PRIVATE_DATA->response;
	if (PRIVATE_DATA->protocol == HC_8407 || PRIVATE_DATA->protocol == V1_0) {
		if (strlen(reply) != 4 || !ioptron_is_digit(reply[0]) || reply[1] != '.' || !ioptron_digits(reply + 2, 2)) {
			return false;
		}
		*ra = *dec = (reply[0] - '0') * 100 + atoi(reply + 2);
	} else if (PRIVATE_DATA->protocol == V2_0) {
		if (strlen(reply) != 3 || !ioptron_digits(reply, 3)) {
			return false;
		}
		*ra = *dec = atoi(reply);
	} else if (PRIVATE_DATA->protocol == V2_5 || PRIVATE_DATA->protocol == V3_0) {
		if (strlen(reply) != 4 || !ioptron_digits(reply, 4)) {
			return false;
		}
		*dec = atoi(reply + 2);
		*ra = (reply[0] - '0') * 10 + reply[1] - '0';
	} else {
		return false;
	}
	return true;
}

// ---------------------------------------------------------------------  generic init & state update

// The SLEW light is ALERT whenever MOUNT_EQUATORIAL_COORDINATES is, the ALERT that indigo_update_coordinates() keeps after
// a refused or failed request included, BUSY while the coordinates are BUSY or the mount still moves, IDLE otherwise. It is
// derived from the state that function published: call it after indigo_update_coordinates(), never between writing the
// state and publishing it.
static indigo_property_state ioptron_slew_light(indigo_device *device) {
	if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_ALERT_STATE) {
		return INDIGO_ALERT_STATE;
	}
	if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE || PRIVATE_DATA->slewing) {
		return INDIGO_BUSY_STATE;
	}
	return INDIGO_IDLE_STATE;
}

// Shows MOUNT_TRACK_RATE_OFFSET with the range of the protocol after the track rate was read. A mount found in the custom
// rate shows its offset when the protocol can read it back (:GTR, 3.0 only), otherwise it is returned to the sidereal rate.
static void ioptron_init_track_rate_offset(indigo_device *device, double max) {
	MOUNT_TRACK_RATE_OFFSET_PROPERTY->hidden = false;
	MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.min = -max;
	MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.max = max;
	if (PRIVATE_DATA->last_tracking_rate != 4) {
		return;
	}
	if (PRIVATE_DATA->protocol == V3_0) {
		if (ioptron_command(device, ":GTR#") && strlen(PRIVATE_DATA->response) == 5 && ioptron_digits(PRIVATE_DATA->response, 5)) {
			PRIVATE_DATA->last_custom_code = atol(PRIVATE_DATA->response);
			PRIVATE_DATA->track_rate_offset = (1 - PRIVATE_DATA->last_custom_code / 1e4) * SIDEREAL_RATE;
			MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.value = MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.target = PRIVATE_DATA->track_rate_offset;
		} else {
			MOUNT_TRACK_RATE_OFFSET_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (!ioptron_set_tracking_rate(device, 0, 0, false)) {
		MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
}

static bool ioptron_init_mount(indigo_device *device) {
	int guide_ra = 0, guide_dec = 0;
	PRIVATE_DATA->last_slew_rate = -1;
	PRIVATE_DATA->last_tracking_rate = -1;
	PRIVATE_DATA->last_custom_code = CUSTOM_CODE_UNKNOWN;
	PRIVATE_DATA->track_rate_offset = 0;
	PRIVATE_DATA->goto_issued = false;
	PRIVATE_DATA->park_issued = PRIVATE_DATA->home_issued = false;
	PRIVATE_DATA->coordinates_failed = false;
	MOUNT_SET_HOST_TIME_PROPERTY->hidden = false;
	MOUNT_SET_HOST_TIME_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_UTC_TIME_PROPERTY->hidden = false;
	MOUNT_UTC_TIME_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_TRACKING_PROPERTY->hidden = true;
	MOUNT_TRACKING_PROPERTY->state = INDIGO_OK_STATE;
	indigo_set_switch(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_OFF_ITEM, true);
	MOUNT_TRACK_RATE_PROPERTY->hidden = true;
	MOUNT_TRACK_RATE_PROPERTY->count = 3;
	MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_OK_STATE;
	indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_SIDEREAL_ITEM, true);
	MOUNT_PARK_PROPERTY->hidden = true;
	MOUNT_PARK_PROPERTY->count = 2;
	MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_PARK_SET_PROPERTY->hidden = true;
	MOUNT_PARK_SET_PROPERTY->count = 2;
	MOUNT_PARK_SET_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_HOME_PROPERTY->hidden = true;
	MOUNT_HOME_PROPERTY->count = 2;
	MOUNT_HOME_PROPERTY->rule = INDIGO_AT_MOST_ONE_RULE;
	MOUNT_HOME_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_HOME_ITEM->sw.value = false;
	MOUNT_GUIDE_RATE_PROPERTY->hidden = true;
	MOUNT_GUIDE_RATE_PROPERTY->count = 1;
	MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_SLEW_RATE_PROPERTY->hidden = true;
	MOUNT_SLEW_RATE_PROPERTY->state = INDIGO_OK_STATE;
	// the track rate offset is not saved, a session starts without it unless the mount reports one
	MOUNT_TRACK_RATE_OFFSET_PROPERTY->hidden = true;
	MOUNT_TRACK_RATE_OFFSET_PROPERTY->count = 1;
	MOUNT_TRACK_RATE_OFFSET_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.value = MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.target = 0;
	MOUNT_SIDE_OF_PIER_PROPERTY->hidden = true;
	MOUNT_SIDE_OF_PIER_EAST_ITEM->sw.value = MOUNT_SIDE_OF_PIER_WEST_ITEM->sw.value = false;
	MOUNT_SIDE_OF_PIER_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_PEC_PROPERTY->hidden = true;
	MOUNT_PEC_PROPERTY->state = INDIGO_OK_STATE;
	indigo_set_switch(MOUNT_PEC_PROPERTY, MOUNT_PEC_DISABLED_ITEM, true);
	MOUNT_PEC_TRAINING_PROPERTY->hidden = true;
	MOUNT_PEC_TRAINING_PROPERTY->state = INDIGO_OK_STATE;
	indigo_set_switch(MOUNT_PEC_TRAINING_PROPERTY, MOUNT_PEC_TRAINIG_STOPPED_ITEM, true);
	MOUNT_INFO_PROPERTY->count = 3;
	indigo_set_text_item_value(MOUNT_INFO_VENDOR_ITEM, "Unknown");
	indigo_set_text_item_value(MOUNT_INFO_MODEL_ITEM, "Unknown");
	indigo_set_text_item_value(MOUNT_INFO_FIRMWARE_ITEM, "Unknown");
	MOUNT_MERIDIAN_HANDLING_PROPERTY->hidden = true;
	MOUNT_MERIDIAN_HANDLING_PROPERTY->state = INDIGO_OK_STATE;
	MOUNT_MERIDIAN_LIMIT_PROPERTY->hidden = true;
	MOUNT_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_OK_STATE;
	if (ioptron_detect_mount(device)) {
		if (PRIVATE_DATA->protocol == HC_8406) {
			MOUNT_PARK_PROPERTY->hidden = false;
			MOUNT_PARK_PROPERTY->count = 1;
			MOUNT_SIDE_OF_PIER_PROPERTY->hidden = false;
			MOUNT_SLEW_RATE_PROPERTY->hidden = false;
		} else if (PRIVATE_DATA->protocol == HC_8407) {
			MOUNT_GUIDE_RATE_PROPERTY->hidden = false;
			MOUNT_GUIDE_RATE_PROPERTY->count = 1;
			MOUNT_GUIDE_RATE_RA_ITEM->number.min = 10;
			MOUNT_GUIDE_RATE_RA_ITEM->number.max = 100;
			MOUNT_GUIDE_RATE_RA_ITEM->number.step = 1;
			if (PRIVATE_DATA->product != 8498) {
				MOUNT_PARK_PROPERTY->hidden = false;
				MOUNT_SIDE_OF_PIER_PROPERTY->hidden = false;
			}
			MOUNT_TRACKING_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->count = 4;
			if (!ioptron_read_track_rate(device)) {
				MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			ioptron_init_track_rate_offset(device, SIDEREAL_RATE * 0.01);
			if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
				MOUNT_GUIDE_RATE_RA_ITEM->number.value = guide_ra;
			} else {
				MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			MOUNT_SLEW_RATE_PROPERTY->hidden = false;
		} else if (PRIVATE_DATA->protocol == V1_0) {
			MOUNT_GUIDE_RATE_RA_ITEM->number.min = 10;
			MOUNT_GUIDE_RATE_RA_ITEM->number.max = 80;
			MOUNT_GUIDE_RATE_RA_ITEM->number.step = 1;
			MOUNT_PARK_PROPERTY->hidden = !PRIVATE_DATA->can_park;
			MOUNT_TRACKING_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->count = 4;
			if (!ioptron_read_track_rate(device)) {
				MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			ioptron_init_track_rate_offset(device, SIDEREAL_RATE * 0.01);
			MOUNT_GUIDE_RATE_PROPERTY->hidden = false;
			if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
				MOUNT_GUIDE_RATE_RA_ITEM->number.value = guide_ra;
			} else {
				MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			MOUNT_SLEW_RATE_PROPERTY->hidden = false;
		} else if (PRIVATE_DATA->protocol == V2_0) {
			MOUNT_GUIDE_RATE_RA_ITEM->number.min = 10;
			MOUNT_GUIDE_RATE_RA_ITEM->number.max = 90;
			MOUNT_GUIDE_RATE_RA_ITEM->number.step = 1;
			MOUNT_PARK_PROPERTY->hidden = !PRIVATE_DATA->can_park;
			MOUNT_HOME_PROPERTY->hidden = false;
			MOUNT_HOME_PROPERTY->count = PRIVATE_DATA->can_search_home ? 3 : 2;
			MOUNT_TRACKING_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->count = 4;
			if (!ioptron_read_track_rate(device)) {
				MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			ioptron_init_track_rate_offset(device, SIDEREAL_RATE * 0.01);
			MOUNT_GUIDE_RATE_PROPERTY->hidden = false;
			if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
				MOUNT_GUIDE_RATE_RA_ITEM->number.value = guide_ra;
			} else {
				MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			MOUNT_SLEW_RATE_PROPERTY->hidden = false;
		} else if (PRIVATE_DATA->protocol == V2_5) {
			MOUNT_GUIDE_RATE_RA_ITEM->number.min = 1;
			MOUNT_GUIDE_RATE_RA_ITEM->number.max = 90;
			MOUNT_GUIDE_RATE_RA_ITEM->number.step = 1;
			MOUNT_GUIDE_RATE_DEC_ITEM->number.min = 10;
			MOUNT_GUIDE_RATE_DEC_ITEM->number.max = 99;
			MOUNT_GUIDE_RATE_DEC_ITEM->number.step = 1;
			MOUNT_PARK_PROPERTY->hidden = !PRIVATE_DATA->can_park;
			MOUNT_HOME_PROPERTY->hidden = false;
			MOUNT_HOME_PROPERTY->count = PRIVATE_DATA->can_search_home ? 3 : 2;
			MOUNT_PARK_SET_PROPERTY->hidden = !PRIVATE_DATA->can_park;
			MOUNT_TRACKING_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->count = 4;
			if (!ioptron_read_track_rate(device)) {
				MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			ioptron_init_track_rate_offset(device, SIDEREAL_RATE * 0.5);
			MOUNT_GUIDE_RATE_PROPERTY->hidden = false;
			MOUNT_GUIDE_RATE_PROPERTY->count = 2;
			if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
				MOUNT_GUIDE_RATE_RA_ITEM->number.value = guide_ra;
				MOUNT_GUIDE_RATE_DEC_ITEM->number.value = guide_dec;
			} else {
				MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			MOUNT_SLEW_RATE_PROPERTY->hidden = false;
		} else if (PRIVATE_DATA->protocol == V3_0) {
			MOUNT_GUIDE_RATE_RA_ITEM->number.min = 1;
			MOUNT_GUIDE_RATE_RA_ITEM->number.max = 90;
			MOUNT_GUIDE_RATE_RA_ITEM->number.step = 1;
			MOUNT_GUIDE_RATE_DEC_ITEM->number.min = 10;
			MOUNT_GUIDE_RATE_DEC_ITEM->number.max = 99;
			MOUNT_GUIDE_RATE_DEC_ITEM->number.step = 1;
			MOUNT_PARK_PROPERTY->hidden = !PRIVATE_DATA->can_park;
			MOUNT_PARK_SET_PROPERTY->hidden = !PRIVATE_DATA->can_park;
			MOUNT_HOME_PROPERTY->hidden = false;
			MOUNT_HOME_PROPERTY->count = PRIVATE_DATA->can_search_home ? 3 : 2;
			MOUNT_TRACK_RATE_PROPERTY->hidden = false;
			MOUNT_TRACK_RATE_PROPERTY->count = 4;
			// Alt-azimuth mounts have no side of pier, guide rate or meridian treatment, PEC exists only on worm-driven mounts without encoders.
			MOUNT_SIDE_OF_PIER_PROPERTY->hidden = PRIVATE_DATA->altaz;
			MOUNT_PEC_PROPERTY->hidden = PRIVATE_DATA->has_encoders || !PRIVATE_DATA->has_pec;
			MOUNT_PEC_TRAINING_PROPERTY->hidden = PRIVATE_DATA->has_encoders || !PRIVATE_DATA->has_pec;
			if (!ioptron_read_track_rate(device)) {
				MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			if (!PRIVATE_DATA->altaz) {
				MOUNT_GUIDE_RATE_PROPERTY->hidden = false;
				MOUNT_GUIDE_RATE_PROPERTY->count = 2;
				if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
					MOUNT_GUIDE_RATE_RA_ITEM->number.value = guide_ra;
					MOUNT_GUIDE_RATE_DEC_ITEM->number.value = guide_dec;
				} else {
					MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
				}
			}
			MOUNT_TRACKING_PROPERTY->hidden = false;
			ioptron_init_track_rate_offset(device, SIDEREAL_RATE * 0.9);
			MOUNT_SLEW_RATE_PROPERTY->hidden = false;
			MOUNT_MERIDIAN_HANDLING_PROPERTY->hidden = PRIVATE_DATA->altaz;
			MOUNT_MERIDIAN_LIMIT_PROPERTY->hidden = PRIVATE_DATA->altaz;
			if (!PRIVATE_DATA->altaz && !ioptron_read_meridian_handling(device)) {
				MOUNT_MERIDIAN_HANDLING_PROPERTY->state = MOUNT_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_ALERT_STATE;
			}
		}
	} else {
		return false;
	}
	if (ioptron_get_state(device)) {
		if (PRIVATE_DATA->parked) {
			indigo_set_switch(MOUNT_PARK_PROPERTY, MOUNT_PARK_PARKED_ITEM, true);
			MOUNT_PARK_PROPERTY->state = MOUNT_STATE_PARK_ITEM->light.value = INDIGO_OK_STATE;
		} else {
			indigo_set_switch(MOUNT_PARK_PROPERTY, MOUNT_PARK_UNPARKED_ITEM, true);
			MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
			MOUNT_STATE_PARK_ITEM->light.value = INDIGO_IDLE_STATE;
		}
		if (PRIVATE_DATA->homed) {
			indigo_set_switch(MOUNT_HOME_PROPERTY, MOUNT_HOME_ITEM, true);
			MOUNT_HOME_PROPERTY->state = MOUNT_STATE_HOME_ITEM->light.value = INDIGO_OK_STATE;
		} else {
			indigo_set_switch(MOUNT_HOME_PROPERTY, MOUNT_AWAY_ITEM, true);
			MOUNT_HOME_PROPERTY->state = INDIGO_OK_STATE;
			MOUNT_STATE_HOME_ITEM->light.value = INDIGO_IDLE_STATE;
		}
		if (PRIVATE_DATA->tracking) {
			indigo_set_switch(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_ON_ITEM, true);
			MOUNT_STATE_TRACKING_ITEM->light.value = INDIGO_OK_STATE;
		} else {
			indigo_set_switch(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_OFF_ITEM, true);
			MOUNT_STATE_TRACKING_ITEM->light.value = INDIGO_IDLE_STATE;
		}
		// MOUNT_STATE is defined after this, with the SLEW light of the coordinates it is defined with
		MOUNT_STATE_SLEW_ITEM->light.value = ioptron_slew_light(device);
	} else {
		return false;
	}
	return true;
}

static bool ioptron_init_guider(indigo_device *device) {
	int guide_ra = 0, guide_dec = 0;
	GUIDER_RATE_PROPERTY->state = INDIGO_OK_STATE;
	if (ioptron_detect_mount(device->master_device)) {
		if (PRIVATE_DATA->protocol == HC_8406) {
			GUIDER_RATE_PROPERTY->hidden = true;
		} else if (PRIVATE_DATA->protocol == HC_8407) {
			GUIDER_RATE_ITEM->number.min = 10;
			GUIDER_RATE_ITEM->number.max = 100;
			GUIDER_RATE_ITEM->number.step = 1;
			GUIDER_RATE_PROPERTY->hidden = false;
			GUIDER_RATE_PROPERTY->count = 1;
			if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
				GUIDER_RATE_ITEM->number.value = guide_ra;
			} else {
				GUIDER_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
		} else if (PRIVATE_DATA->protocol == V1_0) {
			GUIDER_RATE_ITEM->number.min = 10;
			GUIDER_RATE_ITEM->number.max = 80;
			GUIDER_RATE_ITEM->number.step = 1;
			GUIDER_RATE_PROPERTY->hidden = false;
			GUIDER_RATE_PROPERTY->count = 1;
			if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
				GUIDER_RATE_ITEM->number.value = guide_ra;
			} else {
				GUIDER_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
		} else if (PRIVATE_DATA->protocol == V2_0) {
			GUIDER_RATE_ITEM->number.min = 10;
			GUIDER_RATE_ITEM->number.max = 90;
			GUIDER_RATE_ITEM->number.step = 1;
			GUIDER_RATE_PROPERTY->hidden = false;
			GUIDER_RATE_PROPERTY->count = 1;
			if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
				GUIDER_RATE_ITEM->number.value = guide_ra;
			} else {
				GUIDER_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
		} else if (PRIVATE_DATA->protocol == V3_0 && PRIVATE_DATA->altaz) {
			// Alt-azimuth mounts take neither a guide rate nor timed pulses.
			GUIDER_RATE_PROPERTY->hidden = true;
		} else if (PRIVATE_DATA->protocol == V2_5 || PRIVATE_DATA->protocol == V3_0) {
			GUIDER_RATE_ITEM->number.min = 1;
			GUIDER_RATE_ITEM->number.max = 90;
			GUIDER_RATE_ITEM->number.step = 1;
			GUIDER_DEC_RATE_ITEM->number.min = 10;
			GUIDER_DEC_RATE_ITEM->number.max = 99;
			GUIDER_DEC_RATE_ITEM->number.step = 1;
			GUIDER_RATE_PROPERTY->hidden = false;
			GUIDER_RATE_PROPERTY->count = 2;
			if (ioptron_get_guide_rate(device, &guide_ra, &guide_dec)) {
				GUIDER_RATE_ITEM->number.value = guide_ra;
				GUIDER_DEC_RATE_ITEM->number.value = guide_dec;
			} else {
				GUIDER_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
			}
		} else {
			return false;
		}
	} else {
		return false;
	}
	return true;
}

// The guide rate is one controller setting shared by the mount and the guider device: a change accepted
// through one of them is published by the other one too. Both devices run on the mount's queue.
static void ioptron_publish_guider_rate(indigo_device *device, int ra, int dec) {
	if (device != NULL && IS_CONNECTED && !GUIDER_RATE_PROPERTY->hidden) {
		GUIDER_RATE_ITEM->number.value = GUIDER_RATE_ITEM->number.target = ra;
		if (GUIDER_RATE_PROPERTY->count > 1) {
			GUIDER_DEC_RATE_ITEM->number.value = GUIDER_DEC_RATE_ITEM->number.target = dec;
		}
		GUIDER_RATE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, GUIDER_RATE_PROPERTY, NULL);
	}
}

static void ioptron_publish_mount_guide_rate(indigo_device *device, int ra, int dec) {
	if (device != NULL && IS_CONNECTED && !MOUNT_GUIDE_RATE_PROPERTY->hidden) {
		MOUNT_GUIDE_RATE_RA_ITEM->number.value = MOUNT_GUIDE_RATE_RA_ITEM->number.target = ra;
		if (MOUNT_GUIDE_RATE_PROPERTY->count > 1) {
			MOUNT_GUIDE_RATE_DEC_ITEM->number.value = MOUNT_GUIDE_RATE_DEC_ITEM->number.target = dec;
		}
		MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, MOUNT_GUIDE_RATE_PROPERTY, NULL);
	}
}

// A fingerprint of the state and item values of a switch or light property (at most 15 items), so the
// status poll publishes a property only when the mount reported a change.
static unsigned ioptron_fingerprint(indigo_property *property) {
	unsigned fingerprint = property->state;
	for (int i = 0; i < property->count && i < 15; i++) {
		fingerprint = (fingerprint << 2) | (property->type == INDIGO_LIGHT_VECTOR ? property->items[i].light.value : property->items[i].sw.value);
	}
	return fingerprint;
}

// The position the mount reports, converted to J2000 into the values of MOUNT_EQUATORIAL_COORDINATES as the poll does.
static bool ioptron_read_position(indigo_device *device) {
	double ra = 0, dec = 0;
	if (!ioptron_get_coordinates(device, &ra, &dec)) {
		return false;
	}
	indigo_eq_to_j2k(MOUNT_EPOCH_ITEM->number.value, &ra, &dec);
	MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value = ra;
	MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value = dec;
	return true;
}

// True when the readback is within RA_MIN_DIF / DEC_MIN_DIF degrees of the target of the last GOTO.
static bool ioptron_at_target(indigo_device *device) {
	double ra_difference = fabs(MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.value - PRIVATE_DATA->goto_target_ra);
	if (ra_difference > 12) {
		ra_difference = 24 - ra_difference;
	}
	double dec_difference = fabs(MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.value - PRIVATE_DATA->goto_target_dec);
	return ra_difference * 15 * cos(PRIVATE_DATA->goto_target_dec * M_PI / 180) <= RA_MIN_DIF && dec_difference <= DEC_MIN_DIF;
}

// Sets the SLEW light and publishes MOUNT_STATE when it differs from the fingerprint it had when it was last published.
static void ioptron_update_slew_light(indigo_device *device, unsigned published) {
	MOUNT_STATE_SLEW_ITEM->light.value = ioptron_slew_light(device);
	if (ioptron_fingerprint(MOUNT_STATE_PROPERTY) != published) {
		indigo_update_property(device, MOUNT_STATE_PROPERTY, NULL);
	}
}

// A TRACK goto ends tracking, also when tracking was off before it or its rate command failed. Protocols 2.5 and 3.x
// start tracking after the slew by themselves, the earlier ones do not document it, so tracking is started when the
// mount does not report it. HC8406 has neither a tracking command nor a tracking report, selecting the guide speed
// (:RG#) turns its tracking on; it is not sent while an arrow motion runs. A pending MOUNT_TRACKING request, also one
// copied while :ST1# is on the wire, and a park or homing are left alone. Returns the message for MOUNT_TRACKING on
// failure.
static const char *ioptron_track_after_goto(indigo_device *device) {
	if (MOUNT_TRACKING_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_HOME_PROPERTY->state == INDIGO_BUSY_STATE || PRIVATE_DATA->parked) {
		return NULL;
	}
	if (PRIVATE_DATA->protocol == HC_8406) {
		if (MOUNT_MOTION_RA_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_MOTION_DEC_PROPERTY->state == INDIGO_BUSY_STATE) {
			// :RG# would switch the running arrow motion to guide speed
			return NULL;
		}
		PRIVATE_DATA->last_slew_rate = -1;
		if (!ioptron_no_reply_command(device, ":RG#")) {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to start tracking after the slew");
		}
		return NULL;
	}
	if (PRIVATE_DATA->tracking) {
		return NULL;
	}
	if (ioptron_set_tracking(device, true)) {
		// the tracking mirror below publishes ON
		PRIVATE_DATA->tracking = true;
		return NULL;
	}
	if (MOUNT_TRACKING_PROPERTY->state == INDIGO_BUSY_STATE) {
		// a MOUNT_TRACKING request copied during the round trip owns the property, its handler publishes the result
		return NULL;
	}
	MOUNT_TRACKING_PROPERTY->state = MOUNT_STATE_TRACKING_ITEM->light.value = INDIGO_ALERT_STATE;
	return "Failed to start tracking after the slew";
}

static void ioptron_update_mount_state(indigo_device *device) {
	indigo_property *polled[] = { MOUNT_STATE_PROPERTY, MOUNT_TRACKING_PROPERTY, MOUNT_PARK_PROPERTY, MOUNT_HOME_PROPERTY, MOUNT_SIDE_OF_PIER_PROPERTY };
	unsigned fingerprints[5];
	for (int i = 0; i < 5; i++) {
		fingerprints[i] = ioptron_fingerprint(polled[i]);
	}
	const char *coordinates_message = NULL, *tracking_message = NULL, *park_message = NULL, *home_message = NULL;
	bool coordinates_read = ioptron_read_position(device);
	if (coordinates_read) {
		PRIVATE_DATA->position_failures = 0;
		if (PRIVATE_DATA->coordinates_failed) {
			PRIVATE_DATA->coordinates_failed = false;
			if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_ALERT_STATE) {
				MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
			}
		}
	} else {
		PRIVATE_DATA->position_failures++;
		if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state != INDIGO_BUSY_STATE) {
			// keep the last valid coordinates, report the failed readback
			PRIVATE_DATA->coordinates_failed = true;
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	if (ioptron_get_state(device)) {
		if (PRIVATE_DATA->slewing) {
			if (!PRIVATE_DATA->stopping) {
				// a running slew (driver or hand controller initiated) completes when it stops, an aborted
				// one keeps its ALERT while the mount decelerates
				PRIVATE_DATA->goto_issued = true;
				MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_BUSY_STATE;
			}
		} else if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE && !PRIVATE_DATA->goto_issued) {
			// a GOTO was accepted but its slew command has not been sent yet
		} else {
			PRIVATE_DATA->stopping = false;
			if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE) {
				// the controller reports the end of the slew, the readback decides whether it reached the target
				if (!coordinates_read && PRIVATE_DATA->position_failures <= POSITION_READ_RETRIES) {
					// A failed readback is retried by the next poll, the slew stays BUSY with the last position read; ALERT
					// would be kept after the BUSY and turn the completion of a correct GOTO into ALERT.
				} else if (!coordinates_read) {
					PRIVATE_DATA->coordinates_failed = true;
					MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
				} else if (PRIVATE_DATA->goto_target_valid && !ioptron_at_target(device) && !PRIVATE_DATA->goto_settling) {
					// the coordinates were read before the status, judge the arrival on the next readback
					PRIVATE_DATA->goto_settling = true;
				} else if (PRIVATE_DATA->goto_target_valid && !ioptron_at_target(device)) {
					MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
					coordinates_message = "Slew ended short of the target";
				} else {
					MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
					if (PRIVATE_DATA->goto_target_valid) {
						// only a TRACK goto of the driver has a target, not a SYNC or a slew of the hand controller
						tracking_message = ioptron_track_after_goto(device);
					}
				}
			}
			if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state != INDIGO_BUSY_STATE) {
				PRIVATE_DATA->goto_issued = false;
				PRIVATE_DATA->goto_target_valid = false;
				PRIVATE_DATA->goto_settling = false;
			}
		}
		if (MOUNT_TRACKING_PROPERTY->state != INDIGO_BUSY_STATE) { // to avoid race never change tracking state if BUSY
			if (PRIVATE_DATA->tracking && !MOUNT_TRACKING_ON_ITEM->sw.value) {
				indigo_set_switch(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_ON_ITEM, true);
				MOUNT_TRACKING_PROPERTY->state = MOUNT_STATE_TRACKING_ITEM->light.value = INDIGO_OK_STATE;
			} else if (!PRIVATE_DATA->tracking && !MOUNT_TRACKING_OFF_ITEM->sw.value) {
				indigo_set_switch(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_OFF_ITEM, true);
				MOUNT_STATE_TRACKING_ITEM->light.value = INDIGO_IDLE_STATE;
				MOUNT_TRACKING_PROPERTY->state = INDIGO_OK_STATE;
			}
		}
		if (MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE) { // to avoid race never change parking state if BUSY with these exceptions
			if (!PRIVATE_DATA->park_issued) {
				// a park or unpark was accepted but its handler has not sent the command yet
			} else if (MOUNT_PARK_PARKED_ITEM->sw.value && PRIVATE_DATA->parked) {
				MOUNT_PARK_PROPERTY->state = MOUNT_STATE_PARK_ITEM->light.value = INDIGO_OK_STATE;
			} else if (MOUNT_PARK_PROPERTY->count == 2 && MOUNT_PARK_UNPARKED_ITEM->sw.value && !PRIVATE_DATA->parked) {
				MOUNT_STATE_PARK_ITEM->light.value = INDIGO_IDLE_STATE;
				MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
			} else if (MOUNT_PARK_PARKED_ITEM->sw.value) {
				if (PRIVATE_DATA->slewing) {
					PRIVATE_DATA->park_moving = true;
				} else if (PRIVATE_DATA->park_moving || indigo_monotonic_time() > PRIVATE_DATA->park_deadline) {
					// the mount stopped before it parked, or acknowledged the park and never started it
					indigo_set_switch(MOUNT_PARK_PROPERTY, MOUNT_PARK_UNPARKED_ITEM, true);
					MOUNT_PARK_PROPERTY->state = INDIGO_ALERT_STATE;
					MOUNT_STATE_PARK_ITEM->light.value = INDIGO_IDLE_STATE;
					park_message = "Park did not complete";
				}
			}
			if (MOUNT_PARK_PROPERTY->state != INDIGO_BUSY_STATE) {
				PRIVATE_DATA->park_issued = false;
			}
		} else { // otherwise mirror state reported by mount
			if (PRIVATE_DATA->parked) {
				indigo_set_switch(MOUNT_PARK_PROPERTY, MOUNT_PARK_PARKED_ITEM, true);
				MOUNT_STATE_PARK_ITEM->light.value = INDIGO_OK_STATE;
			} else {
				indigo_set_switch(MOUNT_PARK_PROPERTY, MOUNT_PARK_UNPARKED_ITEM, true);
				MOUNT_STATE_PARK_ITEM->light.value = INDIGO_IDLE_STATE;
			}
		}
		if (MOUNT_HOME_PROPERTY->state == INDIGO_BUSY_STATE) { // to avoid race never change parking state if BUSY with this exception
			if (!PRIVATE_DATA->home_issued) {
				// homing was accepted but its handler has not sent the command yet
			} else if (PRIVATE_DATA->homed) {
				MOUNT_HOME_PROPERTY->state = MOUNT_STATE_HOME_ITEM->light.value = INDIGO_OK_STATE;
			} else if (PRIVATE_DATA->slewing) {
				PRIVATE_DATA->home_moving = true;
			} else if (PRIVATE_DATA->home_moving || indigo_monotonic_time() > PRIVATE_DATA->home_deadline) {
				// the mount stopped before it reached home, or acknowledged homing and never started it
				indigo_set_switch(MOUNT_HOME_PROPERTY, MOUNT_AWAY_ITEM, true);
				MOUNT_HOME_PROPERTY->state = INDIGO_ALERT_STATE;
				MOUNT_STATE_HOME_ITEM->light.value = INDIGO_IDLE_STATE;
				home_message = "Homing did not complete";
			}
			if (MOUNT_HOME_PROPERTY->state != INDIGO_BUSY_STATE) {
				PRIVATE_DATA->home_issued = false;
			}
		} else { // otherwise mirror state reported by mount
			if (!PRIVATE_DATA->homed) {
				indigo_set_switch(MOUNT_HOME_PROPERTY, MOUNT_AWAY_ITEM, true);
				MOUNT_STATE_HOME_ITEM->light.value = INDIGO_IDLE_STATE;
			} else if (PRIVATE_DATA->homed) {
				indigo_set_switch(MOUNT_HOME_PROPERTY, MOUNT_HOME_ITEM, true);
				MOUNT_STATE_HOME_ITEM->light.value = INDIGO_OK_STATE;
			}
		}
	}
	if (MOUNT_UTC_TIME_PROPERTY->state != INDIGO_BUSY_STATE) { // never overwrite a requested time before it is applied
		sprintf(MOUNT_UTC_OFFSET_ITEM->text.value, "%d", PRIVATE_DATA->utc_offset);
		indigo_timetoisogm(time(NULL) - PRIVATE_DATA->time_difference, MOUNT_UTC_ITEM->text.value, INDIGO_VALUE_SIZE);
		MOUNT_UTC_TIME_PROPERTY->state = INDIGO_OK_STATE;
	}
	// Changes are published once, an unchanged property is not republished by every poll. MOUNT_STATE follows the
	// coordinates, its SLEW light shows the state indigo_update_coordinates() publishes.
	const char *messages[] = { NULL, tracking_message, park_message, home_message, NULL };
	for (int i = 1; i < 5; i++) {
		if (messages[i] != NULL) {
			indigo_update_property(device, polled[i], "%s", messages[i]);
		} else if (ioptron_fingerprint(polled[i]) != fingerprints[i]) {
			indigo_update_property(device, polled[i], NULL);
		}
	}
	indigo_update_property(device, MOUNT_UTC_TIME_PROPERTY, NULL);
	indigo_update_coordinates(device, coordinates_message);
	ioptron_update_slew_light(device, fingerprints[0]);
}

//- code

//+ guider.code

static void guider_guide_dec_finalizer(indigo_device *device) {
	// HC8406 pulses are arrow motion that only this stop ends, a failed stop leaves the axis moving.
	bool stopped = PRIVATE_DATA->protocol != HC_8406 || ioptron_no_reply_command(device, ":Qn#");
	// Only the values, the target of a pulse requested while this one ends is read by its handler.
	GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.value = 0;
	if (stopped) {
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_DEC_PROPERTY, INDIGO_OK_STATE, NULL);
	} else {
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_DEC_PROPERTY, INDIGO_ALERT_STATE, "Failed to stop the guide pulse");
	}
}

static void guider_guide_ra_finalizer(indigo_device *device) {
	// HC8406 pulses are arrow motion that only this stop ends, a failed stop leaves the axis moving.
	bool stopped = PRIVATE_DATA->protocol != HC_8406 || ioptron_no_reply_command(device, ":Qe#");
	// Only the values, the target of a pulse requested while this one ends is read by its handler.
	GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.value = 0;
	if (stopped) {
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_RA_PROPERTY, INDIGO_OK_STATE, NULL);
	} else {
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_RA_PROPERTY, INDIGO_ALERT_STATE, "Failed to stop the guide pulse");
	}
}

//- guider.code

#pragma mark - High level code (mount)

static void mount_timer_callback(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	//+ mount.on_timer
	if (PRIVATE_DATA->handle != NULL) {
		ioptron_update_mount_state(device);
		indigo_execute_handler_in(device, MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE ? 0.5 : 1, mount_timer_callback);
	}
	//- mount.on_timer
}

static void mount_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		const char *error_message = NULL;
		if (PRIVATE_DATA->count == 0) {
			connection_result = ioptron_open(device, &error_message);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			//+ mount.on_connect
			connection_result = ioptron_init_mount(device);
			//- mount.on_connect
		}
		if (connection_result) {
			indigo_define_property(device, MOUNT_MERIDIAN_HANDLING_PROPERTY, NULL);
			indigo_define_property(device, MOUNT_MERIDIAN_LIMIT_PROPERTY, NULL);
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s on %s", MOUNT_DEVICE_NAME, DEVICE_PORT_ITEM->text.value);
		} else {
			if (error_message != NULL) {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s (%s)", MOUNT_DEVICE_NAME, DEVICE_PORT_ITEM->text.value, error_message);
			} else {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s", MOUNT_DEVICE_NAME, DEVICE_PORT_ITEM->text.value);
			}
			if (PRIVATE_DATA->count > 0 && --PRIVATE_DATA->count == 0) {
				ioptron_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		//+ mount.on_disconnect
		// A slew, park, homing or arrow motion still running is stopped before the port closes.
		if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_HOME_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_MOTION_DEC_PROPERTY->state == INDIGO_BUSY_STATE || MOUNT_MOTION_RA_PROPERTY->state == INDIGO_BUSY_STATE) {
			ioptron_stop(device);
		}
		PRIVATE_DATA->goto_issued = PRIVATE_DATA->goto_target_valid = PRIVATE_DATA->stopping = false;
		PRIVATE_DATA->park_issued = PRIVATE_DATA->home_issued = false;
		PRIVATE_DATA->position_failures = 0;
		PRIVATE_DATA->last_motion_ra = PRIVATE_DATA->last_motion_dec = 0;
		MOUNT_MOTION_NORTH_ITEM->sw.value = MOUNT_MOTION_SOUTH_ITEM->sw.value = false;
		MOUNT_MOTION_EAST_ITEM->sw.value = MOUNT_MOTION_WEST_ITEM->sw.value = false;
		//- mount.on_disconnect
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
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
			MOUNT_GUIDE_RATE_PROPERTY,
			MOUNT_PEC_PROPERTY,
			MOUNT_PEC_TRAINING_PROPERTY,
			MOUNT_MERIDIAN_HANDLING_PROPERTY,
			MOUNT_MERIDIAN_LIMIT_PROPERTY,
			MOUNT_STATE_PROPERTY,
			MOUNT_TRACK_RATE_PROPERTY,
			MOUNT_TRACK_RATE_OFFSET_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		if (MOUNT_PROTOCOL_PROPERTY != NULL && MOUNT_PROTOCOL_PROPERTY->state == INDIGO_BUSY_STATE) {
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_PROTOCOL_PROPERTY, INDIGO_OK_STATE, NULL);
		}
		indigo_delete_property(device, MOUNT_MERIDIAN_HANDLING_PROPERTY, NULL);
		indigo_delete_property(device, MOUNT_MERIDIAN_LIMIT_PROPERTY, NULL);
		if (--PRIVATE_DATA->count == 0) {
			ioptron_close(device);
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
	if (MOUNT_PARK_SET_DEFAULT_ITEM->sw.value) {
		MOUNT_PARK_SET_DEFAULT_ITEM->sw.value = false;
		if (!ioptron_park_set_default(device)) {
			MOUNT_PARK_SET_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (MOUNT_PARK_SET_CURRENT_ITEM->sw.value) {
		MOUNT_PARK_SET_CURRENT_ITEM->sw.value = false;
		if (!ioptron_park_set_current(device)) {
			MOUNT_PARK_SET_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	//- mount.MOUNT_PARK_SET.on_change
	indigo_update_property(device, MOUNT_PARK_SET_PROPERTY, NULL);
}

static void mount_park_handler(indigo_device *device) {
	MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_PARK.on_change
	// The status poll mirrors the park state the mount reports and may overwrite the value between the copy of
	// the request and this handler, the targets keep the request. A failure shows the park state the mount
	// last reported.
	indigo_apply_switch_targets(MOUNT_PARK_PROPERTY);
	if (MOUNT_PARK_PARKED_ITEM->sw.value) {
		if (MOUNT_PARK_PROPERTY->count == 1) {
			MOUNT_PARK_PARKED_ITEM->sw.value = false;
		}
		if (!ioptron_park(device)) {
			if (MOUNT_PARK_PROPERTY->count == 2) {
				indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
			}
			MOUNT_PARK_PROPERTY->state = INDIGO_ALERT_STATE;
		} else if (MOUNT_PARK_PROPERTY->count == 1) {
			MOUNT_PARK_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			MOUNT_PARK_PROPERTY->state = INDIGO_BUSY_STATE;
			PRIVATE_DATA->park_moving = false;
			PRIVATE_DATA->park_deadline = indigo_monotonic_time() + START_TIMEOUT;
		}
		MOUNT_STATE_PARK_ITEM->light.value = MOUNT_PARK_PROPERTY->state;
	} else {
		if (ioptron_unpark(device)) {
			MOUNT_STATE_PARK_ITEM->light.value = INDIGO_IDLE_STATE;
		} else {
			if (MOUNT_PARK_PROPERTY->count == 2) {
				indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
			}
			MOUNT_PARK_PROPERTY->state = MOUNT_STATE_PARK_ITEM->light.value = INDIGO_ALERT_STATE;
		}
	}
	PRIVATE_DATA->park_issued = MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE;
	indigo_update_property(device, MOUNT_STATE_PROPERTY, NULL);
	//- mount.MOUNT_PARK.on_change
	indigo_update_property(device, MOUNT_PARK_PROPERTY, NULL);
}

static void mount_home_handler(indigo_device *device) {
	//+ mount.MOUNT_HOME.on_change
	MOUNT_HOME_PROPERTY->state = INDIGO_BUSY_STATE;
	// The status poll mirrors the home state the mount reports and may replace HOME with AWAY between the copy
	// of the request and this handler, the targets keep the request. A failure shows the home state the mount
	// last reported.
	indigo_apply_switch_targets(MOUNT_HOME_PROPERTY);
	PRIVATE_DATA->home_moving = false;
	PRIVATE_DATA->home_deadline = indigo_monotonic_time() + START_TIMEOUT;
	if (MOUNT_HOME_ITEM->sw.value) {
		MOUNT_HOME_ITEM->sw.value = false;
		if (!ioptron_home(device)) {
			indigo_set_switch(MOUNT_HOME_PROPERTY, PRIVATE_DATA->homed ? MOUNT_HOME_ITEM : MOUNT_AWAY_ITEM, true);
			MOUNT_HOME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (MOUNT_AWAY_ITEM->sw.value) {
		MOUNT_AWAY_ITEM->sw.value = false;
		MOUNT_HOME_PROPERTY->state = INDIGO_OK_STATE;
	} else if (MOUNT_HOME_SEARCH_ITEM->sw.value) {
		MOUNT_HOME_SEARCH_ITEM->sw.value = false;
		if (!ioptron_search_home(device)) {
			indigo_set_switch(MOUNT_HOME_PROPERTY, PRIVATE_DATA->homed ? MOUNT_HOME_ITEM : MOUNT_AWAY_ITEM, true);
			MOUNT_HOME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	PRIVATE_DATA->home_issued = MOUNT_HOME_PROPERTY->state == INDIGO_BUSY_STATE;
	MOUNT_STATE_HOME_ITEM->light.value = MOUNT_HOME_PROPERTY->state;
	indigo_update_property(device, MOUNT_STATE_PROPERTY, NULL);
	//- mount.MOUNT_HOME.on_change
	indigo_update_property(device, MOUNT_HOME_PROPERTY, NULL);
}

static void mount_geographic_coordinates_handler(indigo_device *device) {
	MOUNT_GEOGRAPHIC_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_GEOGRAPHIC_COORDINATES.on_change
	if (!ioptron_set_site(device, MOUNT_GEOGRAPHIC_COORDINATES_LATITUDE_ITEM->number.value, MOUNT_GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM->number.value, 0)) {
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
	MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_BUSY_STATE;
	double ra = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.target;
	double dec = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.target;
	indigo_j2k_to_eq(MOUNT_EPOCH_ITEM->number.value, &ra, &dec);
	if (MOUNT_ON_COORDINATES_SET_TRACK_ITEM->sw.value) {
		/* Set the tracking rate for the "slew and track" mode. A failure here must NOT abort the
		   GOTO: some controllers ignore/reject the rate command yet slew and track correctly (and
		   INDI does not set a rate before slewing at all), so we only warn and proceed to the slew.
		   Also tracking rate is not set when tracking rate is set. I added it.
		   WHY IS THAT ?!?!*/
		bool rate_set = true;
		if (MOUNT_TRACK_RATE_SIDEREAL_ITEM->sw.value) {
			rate_set = ioptron_set_tracking_rate(device, 0, PRIVATE_DATA->track_rate_offset, true);
		} else if (MOUNT_TRACK_RATE_LUNAR_ITEM->sw.value) {
			rate_set = ioptron_set_tracking_rate(device, 1, 0, true);
		} else if (MOUNT_TRACK_RATE_SOLAR_ITEM->sw.value) {
			rate_set = ioptron_set_tracking_rate(device, 2, 0, true);
		} else if (MOUNT_TRACK_RATE_KING_ITEM->sw.value) {
			rate_set = ioptron_set_tracking_rate(device, 3, 0, true);
		}
		if (!rate_set) {
			indigo_send_message(device, BUSY_PROPERTY, "Failed to set tracking rate before slew, continuing with slew anyway");
		}
		PRIVATE_DATA->stopping = false;
		if (ioptron_slew(device, ra, dec)) {
			PRIVATE_DATA->goto_issued = true;
			PRIVATE_DATA->goto_target_valid = true;
			PRIVATE_DATA->goto_settling = false;
			PRIVATE_DATA->goto_target_ra = MOUNT_EQUATORIAL_COORDINATES_RA_ITEM->number.target;
			PRIVATE_DATA->goto_target_dec = MOUNT_EQUATORIAL_COORDINATES_DEC_ITEM->number.target;
		} else {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (MOUNT_ON_COORDINATES_SET_SYNC_ITEM->sw.value) {
		PRIVATE_DATA->goto_target_valid = false;
		if (ioptron_sync(device, ra, dec)) {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
			// The result carries the position the mount reports now, a failed readback leaves it to the next poll. The
			// readback can change the side of pier, which the poll would not see as a change.
			unsigned side_of_pier = ioptron_fingerprint(MOUNT_SIDE_OF_PIER_PROPERTY);
			if (ioptron_read_position(device) && ioptron_fingerprint(MOUNT_SIDE_OF_PIER_PROPERTY) != side_of_pier) {
				indigo_update_property(device, MOUNT_SIDE_OF_PIER_PROPERTY, NULL);
			}
		} else {
			MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	// The result follows the BUSY of the request, the generated indigo_update_coordinates() below publishes it unchanged.
	ioptron_update_slew_light(device, ioptron_fingerprint(MOUNT_STATE_PROPERTY));
	//- mount.MOUNT_EQUATORIAL_COORDINATES.on_change
	indigo_update_coordinates(device, NULL);
}

static void mount_abort_motion_handler(indigo_device *device) {
	MOUNT_ABORT_MOTION_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_ABORT_MOTION.on_change
	if (MOUNT_ABORT_MOTION_ITEM->sw.value) {
		indigo_cancel_pending_handler(device, mount_equatorial_coordinates_handler);
		indigo_cancel_pending_handler(device, mount_motion_ra_handler);
		indigo_cancel_pending_handler(device, mount_motion_dec_handler);
		indigo_cancel_pending_handler(device, mount_park_handler);
		PRIVATE_DATA->park_issued = PRIVATE_DATA->home_issued = false;
		if (MOUNT_PARK_PROPERTY->state == INDIGO_BUSY_STATE) {
			indigo_set_switch(MOUNT_PARK_PROPERTY, PRIVATE_DATA->parked ? MOUNT_PARK_PARKED_ITEM : MOUNT_PARK_UNPARKED_ITEM, true);
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_PARK_PROPERTY, INDIGO_ALERT_STATE, NULL);
		}
		indigo_cancel_pending_handler(device, mount_home_handler);
		if (MOUNT_HOME_PROPERTY->state == INDIGO_BUSY_STATE) {
			MOUNT_HOME_ITEM->sw.value = false;
			MOUNT_AWAY_ITEM->sw.value = MOUNT_HOME_SEARCH_ITEM->sw.value = false;
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_HOME_PROPERTY, INDIGO_ALERT_STATE, NULL);
		}
		MOUNT_ABORT_MOTION_ITEM->sw.value = false;
		PRIVATE_DATA->goto_issued = false;
		PRIVATE_DATA->goto_target_valid = false;
		if (ioptron_stop(device)) {
			// the status poll keeps an aborted slew ALERT while the mount decelerates
			PRIVATE_DATA->stopping = true;
			PRIVATE_DATA->last_motion_dec = 0;
			MOUNT_MOTION_NORTH_ITEM->sw.value = false;
			MOUNT_MOTION_SOUTH_ITEM->sw.value = false;
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_MOTION_DEC_PROPERTY, INDIGO_OK_STATE, NULL);
			PRIVATE_DATA->last_motion_ra = 0;
			MOUNT_MOTION_WEST_ITEM->sw.value = false;
			MOUNT_MOTION_EAST_ITEM->sw.value = false;
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_MOTION_RA_PROPERTY, INDIGO_OK_STATE, NULL);
			if (MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state == INDIGO_BUSY_STATE) {
				// an aborted slew never reached its target, an abort while idle leaves the coordinates alone
				MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_update_coordinates(device, "Slew aborted");
				ioptron_update_slew_light(device, ioptron_fingerprint(MOUNT_STATE_PROPERTY));
			}
		} else {
			MOUNT_ABORT_MOTION_PROPERTY->state = INDIGO_ALERT_STATE;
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
	//+ mount.MOUNT_MOTION_DEC.on_change
	MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_BUSY_STATE;
	int slew_rate = 0;
	if (MOUNT_SLEW_RATE_GUIDE_ITEM->sw.value) {
		slew_rate = 1;
	} else if (MOUNT_SLEW_RATE_CENTERING_ITEM->sw.value) {
		slew_rate = 3;
	} else if (MOUNT_SLEW_RATE_FIND_ITEM->sw.value) {
		slew_rate = 5;
	} else if (MOUNT_SLEW_RATE_MAX_ITEM->sw.value) {
		slew_rate = 9;
	}
	if (MOUNT_MOTION_NORTH_ITEM->sw.value || MOUNT_MOTION_SOUTH_ITEM->sw.value) {
		char direction = MOUNT_MOTION_NORTH_ITEM->sw.value ? 'n' : 's';
		if (ioptron_move(device, slew_rate, direction)) {
			PRIVATE_DATA->last_motion_dec = direction;
		} else {
			MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else {
		PRIVATE_DATA->last_motion_dec = 0;
		if (ioptron_stop_axis(device, false)) {
			MOUNT_MOTION_DEC_PROPERTY->state = INDIGO_OK_STATE;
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
	//+ mount.MOUNT_MOTION_RA.on_change
	MOUNT_MOTION_RA_PROPERTY->state = INDIGO_BUSY_STATE;
	int slew_rate = 0;
	if (MOUNT_SLEW_RATE_GUIDE_ITEM->sw.value) {
		slew_rate = 1;
	} else if (MOUNT_SLEW_RATE_CENTERING_ITEM->sw.value) {
		slew_rate = 3;
	} else if (MOUNT_SLEW_RATE_FIND_ITEM->sw.value) {
		slew_rate = 5;
	} else if (MOUNT_SLEW_RATE_MAX_ITEM->sw.value) {
		slew_rate = 9;
	}
	if (MOUNT_MOTION_WEST_ITEM->sw.value || MOUNT_MOTION_EAST_ITEM->sw.value) {
		char direction = MOUNT_MOTION_WEST_ITEM->sw.value ? 'w' : 'e';
		if (ioptron_move(device, slew_rate, direction)) {
			PRIVATE_DATA->last_motion_ra = direction;
		} else {
			MOUNT_MOTION_RA_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else {
		PRIVATE_DATA->last_motion_ra = 0;
		if (ioptron_stop_axis(device, true)) {
			MOUNT_MOTION_RA_PROPERTY->state = INDIGO_OK_STATE;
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
		if (ioptron_set_utc(device, secs, indigo_get_utc_offset())) {
			indigo_timetoisogm(secs, MOUNT_UTC_ITEM->text.value, INDIGO_VALUE_SIZE);
			INDIGO_UPDATE_PROPERTY_STATE(MOUNT_UTC_TIME_PROPERTY, INDIGO_OK_STATE, NULL);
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
	int offset = 0;
	time_t secs = indigo_mount_get_utc_target(device, &offset);
	if (secs == -1) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Wrong date/time format!");
		MOUNT_UTC_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
	} else if (ioptron_set_utc(device, secs, offset)) {
		indigo_timetoisogm(secs, MOUNT_UTC_ITEM->text.value, INDIGO_VALUE_SIZE);
		sprintf(MOUNT_UTC_OFFSET_ITEM->text.value, "%d", offset);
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
	// The status poll may overwrite the value between the copy of the request and this handler,
	// the target keeps the requested value. On failure the switch shows the last polled mount state.
	bool on = indigo_get_switch_target(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_ON_ITEM_NAME);
	if (ioptron_set_tracking(device, on)) {
		indigo_apply_switch_targets(MOUNT_TRACKING_PROPERTY);
		MOUNT_STATE_TRACKING_ITEM->light.value = on ? INDIGO_OK_STATE : INDIGO_IDLE_STATE;
	} else {
		indigo_set_switch(MOUNT_TRACKING_PROPERTY, PRIVATE_DATA->tracking ? MOUNT_TRACKING_ON_ITEM : MOUNT_TRACKING_OFF_ITEM, true);
		MOUNT_TRACKING_PROPERTY->state = MOUNT_STATE_TRACKING_ITEM->light.value = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, MOUNT_STATE_PROPERTY, NULL);
	//- mount.MOUNT_TRACKING.on_change
	indigo_update_property(device, MOUNT_TRACKING_PROPERTY, NULL);
}

static void mount_guide_rate_handler(indigo_device *device) {
	MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_GUIDE_RATE.on_change
	if (ioptron_set_guide_rate(device, (int)MOUNT_GUIDE_RATE_RA_ITEM->number.value, (int)MOUNT_GUIDE_RATE_DEC_ITEM->number.value)) {
		ioptron_publish_guider_rate(PRIVATE_DATA->guider_device, (int)MOUNT_GUIDE_RATE_RA_ITEM->number.value, (int)MOUNT_GUIDE_RATE_DEC_ITEM->number.value);
	} else {
		MOUNT_GUIDE_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- mount.MOUNT_GUIDE_RATE.on_change
	indigo_update_property(device, MOUNT_GUIDE_RATE_PROPERTY, NULL);
}

static void mount_pec_handler(indigo_device *device) {
	MOUNT_PEC_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_PEC.on_change
	if (MOUNT_PEC_ENABLED_ITEM->sw.value) {
		if (MOUNT_PEC_TRAINIG_STARTED_ITEM->sw.value) {
			if (ioptron_set_pec_training(device, false)) {
				MOUNT_PEC_TRAINING_PROPERTY->state = INDIGO_OK_STATE;
				indigo_set_switch(MOUNT_PEC_TRAINING_PROPERTY, MOUNT_PEC_TRAINIG_STOPPED_ITEM, true);
			} else {
				MOUNT_PEC_TRAINING_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			indigo_update_property(device, MOUNT_PEC_TRAINING_PROPERTY, NULL);
		}
		if (!ioptron_set_pec(device, true)) {
			MOUNT_PEC_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else {
		if (!ioptron_set_pec(device, false)) {
			MOUNT_PEC_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	//- mount.MOUNT_PEC.on_change
	indigo_update_property(device, MOUNT_PEC_PROPERTY, NULL);
}

static void mount_pec_training_handler(indigo_device *device) {
	MOUNT_PEC_TRAINING_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_PEC_TRAINING.on_change
	if (MOUNT_PEC_TRAINIG_STARTED_ITEM->sw.value) {
		if (MOUNT_PEC_ENABLED_ITEM->sw.value) {
			if (ioptron_set_pec(device, false)) {
				MOUNT_PEC_PROPERTY->state = INDIGO_OK_STATE;
				indigo_set_switch(MOUNT_PEC_PROPERTY, MOUNT_PEC_DISABLED_ITEM, true);
			} else {
				MOUNT_PEC_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			indigo_update_property(device, MOUNT_PEC_PROPERTY, NULL);
		}
		if (!ioptron_set_pec_training(device, true)) {
			MOUNT_PEC_TRAINING_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else {
		if (!ioptron_set_pec_training(device, false)) {
			MOUNT_PEC_TRAINING_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	//- mount.MOUNT_PEC_TRAINING.on_change
	indigo_update_property(device, MOUNT_PEC_TRAINING_PROPERTY, NULL);
}

static void mount_meridian_handling_handler(indigo_device *device) {
	MOUNT_MERIDIAN_HANDLING_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_MERIDIAN_HANDLING.on_change
	if (!ioptron_set_meridian_handling(device,  MOUNT_MERIDIAN_FLIP_ITEM->sw.value, (int)MOUNT_MERIDIAN_LIMIT_ITEM->number.target)) {
		// a refused change shows the treatment the mount keeps
		ioptron_read_meridian_handling(device);
		MOUNT_MERIDIAN_HANDLING_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- mount.MOUNT_MERIDIAN_HANDLING.on_change
	indigo_update_property(device, MOUNT_MERIDIAN_HANDLING_PROPERTY, NULL);
}

static void mount_meridian_limit_handler(indigo_device *device) {
	MOUNT_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_MERIDIAN_LIMIT.on_change
	if (!ioptron_set_meridian_handling(device,  MOUNT_MERIDIAN_FLIP_ITEM->sw.value, (int)MOUNT_MERIDIAN_LIMIT_ITEM->number.target)) {
		// a refused change shows the treatment the mount keeps
		ioptron_read_meridian_handling(device);
		MOUNT_MERIDIAN_LIMIT_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- mount.MOUNT_MERIDIAN_LIMIT.on_change
	indigo_update_property(device, MOUNT_MERIDIAN_LIMIT_PROPERTY, NULL);
}

static void mount_track_rate_handler(indigo_device *device) {
	MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_TRACK_RATE.on_change
	bool rate_set = true;
	// a change that leaves no rate selected, e.g. a configuration saved with the removed CUSTOM item, selects the sidereal rate
	if (!MOUNT_TRACK_RATE_SIDEREAL_ITEM->sw.value && !MOUNT_TRACK_RATE_LUNAR_ITEM->sw.value && !MOUNT_TRACK_RATE_SOLAR_ITEM->sw.value && !MOUNT_TRACK_RATE_KING_ITEM->sw.value) {
		indigo_set_switch(MOUNT_TRACK_RATE_PROPERTY, MOUNT_TRACK_RATE_SIDEREAL_ITEM, true);
	}
	bool offset_reset = !MOUNT_TRACK_RATE_SIDEREAL_ITEM->sw.value && PRIVATE_DATA->track_rate_offset != 0;
	if (MOUNT_TRACK_RATE_SIDEREAL_ITEM->sw.value) {
		rate_set = ioptron_set_tracking_rate(device, 0, PRIVATE_DATA->track_rate_offset, true);
	} else if (MOUNT_TRACK_RATE_LUNAR_ITEM->sw.value) {
		rate_set = ioptron_set_tracking_rate(device, 1, 0, true);
	} else if (MOUNT_TRACK_RATE_SOLAR_ITEM->sw.value) {
		rate_set = ioptron_set_tracking_rate(device, 2, 0, true);
	} else if (MOUNT_TRACK_RATE_KING_ITEM->sw.value) {
		rate_set = ioptron_set_tracking_rate(device, 3, 0, true);
	}
	if (!rate_set) {
		// a refused rate shows the rate the mount still uses
		ioptron_read_track_rate(device);
		MOUNT_TRACK_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	} else if (offset_reset) {
		// the lunar, solar and King rates leave the custom rate, the offset applies to the sidereal rate only
		PRIVATE_DATA->track_rate_offset = 0;
		PRIVATE_DATA->last_custom_code = CUSTOM_CODE_UNKNOWN;
		MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.value = MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.target = 0;
		MOUNT_TRACK_RATE_OFFSET_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, MOUNT_TRACK_RATE_OFFSET_PROPERTY, "Track rate offset reset to 0, it applies to the sidereal rate only");
	}
	//- mount.MOUNT_TRACK_RATE.on_change
	indigo_update_property(device, MOUNT_TRACK_RATE_PROPERTY, NULL);
}

static void mount_track_rate_offset_handler(indigo_device *device) {
	MOUNT_TRACK_RATE_OFFSET_PROPERTY->state = INDIGO_OK_STATE;
	//+ mount.MOUNT_TRACK_RATE_OFFSET.on_change
	double offset = MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.value;
	if (!MOUNT_TRACK_RATE_SIDEREAL_ITEM->sw.value) {
		// selecting another rate has reset the offset, a request for 0 leaves the mount at that rate
		MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.value = MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.target = PRIVATE_DATA->track_rate_offset;
		if (offset != 0) {
			MOUNT_TRACK_RATE_OFFSET_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_send_message(device, ALERT_PROPERTY, "Track rate offset needs the sidereal rate");
		}
	} else if (ioptron_set_tracking_rate(device, 0, offset, false)) {
		MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.value = MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.target = PRIVATE_DATA->track_rate_offset;
	} else {
		// best effort to return to the offset the mount used before
		double previous = PRIVATE_DATA->track_rate_offset;
		ioptron_set_tracking_rate(device, 0, previous, false);
		MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.value = MOUNT_TRACK_RATE_OFFSET_RA_ITEM->number.target = previous;
		MOUNT_TRACK_RATE_OFFSET_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- mount.MOUNT_TRACK_RATE_OFFSET.on_change
	indigo_update_property(device, MOUNT_TRACK_RATE_OFFSET_PROPERTY, NULL);
}

static void mount_protocol_handler(indigo_device *device) {
	MOUNT_PROTOCOL_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, MOUNT_PROTOCOL_PROPERTY, NULL);
}

#pragma mark - Device API (mount)

static indigo_result mount_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result mount_attach(indigo_device *device) {
	if (indigo_mount_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		ADDITIONAL_INSTANCES_PROPERTY->hidden = device->base_device != NULL;
		DEVICE_PORT_PROPERTY->hidden = false;
		DEVICE_PORTS_PROPERTY->hidden = false;
		indigo_enumerate_serial_ports(device, DEVICE_PORTS_PROPERTY);
		DEVICE_BAUDRATE_PROPERTY->hidden = false;
		//+ mount.on_attach
		PRIVATE_DATA->mount_device = device;
		INFO_PROPERTY->count = 6;
		MOUNT_ON_COORDINATES_SET_PROPERTY->count = 2;
		MOUNT_TRACK_RATE_PROPERTY->count = 4;
		MOUNT_HOME_PROPERTY->count = 2;
		*DEVICE_BAUDRATE_ITEM->text.value = 0;
		//- mount.on_attach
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
		MOUNT_GUIDE_RATE_PROPERTY->hidden = false;
		MOUNT_PEC_PROPERTY->hidden = false;
		MOUNT_PEC_TRAINING_PROPERTY->hidden = false;
		MOUNT_MERIDIAN_HANDLING_PROPERTY = indigo_init_switch_property(NULL, device->name, MOUNT_MERIDIAN_HANDLING_PROPERTY_NAME, MOUNT_MAIN_GROUP, "Meridian handling", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (MOUNT_MERIDIAN_HANDLING_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(MOUNT_MERIDIAN_STOP_ITEM, MOUNT_MERIDIAN_STOP_ITEM_NAME, "Stop at meridian", true);
		indigo_init_switch_item(MOUNT_MERIDIAN_FLIP_ITEM, MOUNT_MERIDIAN_FLIP_ITEM_NAME, "Flip at meridian", false);
		MOUNT_MERIDIAN_HANDLING_PROPERTY->hidden = true;
		MOUNT_MERIDIAN_LIMIT_PROPERTY = indigo_init_number_property(NULL, device->name, MOUNT_MERIDIAN_LIMIT_PROPERTY_NAME, MOUNT_MAIN_GROUP, "Meridian limit", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (MOUNT_MERIDIAN_LIMIT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(MOUNT_MERIDIAN_LIMIT_ITEM, MOUNT_MERIDIAN_LIMIT_ITEM_NAME, "Meridian limit [°]", 0, 30, 1, 0);
		MOUNT_MERIDIAN_LIMIT_PROPERTY->hidden = true;
		MOUNT_STATE_PROPERTY->hidden = false;
		MOUNT_TRACK_RATE_PROPERTY->hidden = false;
		MOUNT_TRACK_RATE_OFFSET_PROPERTY->hidden = true;
		MOUNT_PROTOCOL_PROPERTY = indigo_init_switch_property(NULL, device->name, MOUNT_PROTOCOL_PROPERTY_NAME, MAIN_GROUP, "Mount protocol version", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 7);
		if (MOUNT_PROTOCOL_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(PROTOCOL_AUTO_ITEM, PROTOCOL_AUTO_ITEM_NAME, "Autodetection", true);
		indigo_init_switch_item(PROTOCOL_8406_ITEM, PROTOCOL_8406_ITEM_NAME, "HC 8406", false);
		indigo_init_switch_item(PROTOCOL_8407_ITEM, PROTOCOL_8407_ITEM_NAME, "HC 8407", false);
		indigo_init_switch_item(PROTOCOL_0100_ITEM, PROTOCOL_0100_ITEM_NAME, "1.0", false);
		indigo_init_switch_item(PROTOCOL_0200_ITEM, PROTOCOL_0200_ITEM_NAME, "2.0", false);
		indigo_init_switch_item(PROTOCOL_0205_ITEM, PROTOCOL_0205_ITEM_NAME, "2.5", false);
		indigo_init_switch_item(PROTOCOL_0300_ITEM, PROTOCOL_0300_ITEM_NAME, "3.0", false);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return mount_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result mount_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(MOUNT_MERIDIAN_HANDLING_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(MOUNT_MERIDIAN_LIMIT_PROPERTY);
	}
	INDIGO_DEFINE_MATCHING_PROPERTY(MOUNT_PROTOCOL_PROPERTY);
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
		// The status poll refreshes the items from the mount clock, so the handler sends the
		// requested time recorded here instead of the copied items.
		indigo_mount_set_utc_target(device, property);
		//- mount.MOUNT_UTC_TIME.on_change_request
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_UTC_TIME_PROPERTY, mount_utc_time_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_TRACKING_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(!MOUNT_PARK_PROPERTY->hidden && MOUNT_PARK_PARKED_ITEM->sw.value, MOUNT_TRACKING_PROPERTY, "Mount is parked!");
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_TRACKING_PROPERTY, mount_tracking_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_GUIDE_RATE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_GUIDE_RATE_PROPERTY, mount_guide_rate_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_PEC_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_PEC_PROPERTY, mount_pec_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_PEC_TRAINING_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_PEC_TRAINING_PROPERTY, mount_pec_training_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_MERIDIAN_HANDLING_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_MERIDIAN_HANDLING_PROPERTY, mount_meridian_handling_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_MERIDIAN_LIMIT_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_MERIDIAN_LIMIT_PROPERTY, mount_meridian_limit_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_TRACK_RATE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_TRACK_RATE_PROPERTY, mount_track_rate_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_TRACK_RATE_OFFSET_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_TRACK_RATE_OFFSET_PROPERTY, mount_track_rate_offset_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(MOUNT_PROTOCOL_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(MOUNT_PROTOCOL_PROPERTY, mount_protocol_handler);
		return INDIGO_OK;
	} else if (indigo_property_match(CONFIG_PROPERTY, property)) {
		if (indigo_switch_match(CONFIG_SAVE_ITEM, property)) {
			indigo_save_property(device, NULL, MOUNT_PROTOCOL_PROPERTY);
		}
	}
	return indigo_mount_change_property(device, client, property);
}

static indigo_result mount_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		mount_connection_handler(device);
	}
	indigo_release_property(MOUNT_MERIDIAN_HANDLING_PROPERTY);
	indigo_release_property(MOUNT_MERIDIAN_LIMIT_PROPERTY);
	indigo_release_property(MOUNT_PROTOCOL_PROPERTY);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_mount_detach(device);
}

#pragma mark - High level code (guider)

static void guider_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		const char *error_message = NULL;
		if (PRIVATE_DATA->count == 0) {
			connection_result = ioptron_open(device->master_device, &error_message);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			//+ guider.on_connect
			connection_result = ioptron_init_guider(device);
			//- guider.on_connect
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
				ioptron_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		//+ guider.on_disconnect
		// HC8406 pulses are arrow motion stopped by the finalizer, which the disconnect has just cancelled.
		// An axis whose stop failed (ALERT) is stopped again instead of being left in unconfirmed motion.
		if (PRIVATE_DATA->protocol == HC_8406) {
			if (GUIDER_GUIDE_DEC_PROPERTY->state != INDIGO_OK_STATE) {
				ioptron_no_reply_command(device, ":Qn#");
			}
			if (GUIDER_GUIDE_RA_PROPERTY->state != INDIGO_OK_STATE) {
				ioptron_no_reply_command(device, ":Qe#");
			}
		}
		//- guider.on_disconnect
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			GUIDER_GUIDE_DEC_PROPERTY,
			GUIDER_GUIDE_RA_PROPERTY,
			GUIDER_RATE_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		if (--PRIVATE_DATA->count == 0) {
			ioptron_close(device);
		}
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_guider_change_property(device, NULL, CONNECTION_PROPERTY);
}

static void guider_guide_dec_handler(indigo_device *device) {
	//+ guider.GUIDER_GUIDE_DEC.on_change
	// A new request replaces the running pulse, so the finaliser of the superseded
	// one must not end the new pulse on the old deadline.
	indigo_cancel_pending_handler(device, guider_guide_dec_finalizer);
	// The finalizer of the previous pulse may have zeroed the values after the request was copied, the targets keep it.
	GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_NORTH_ITEM->number.target;
	GUIDER_GUIDE_SOUTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.target;
	int north = (int)GUIDER_GUIDE_NORTH_ITEM->number.value;
	int south = (int)GUIDER_GUIDE_SOUTH_ITEM->number.value;
	if (north <= 0 && south <= 0) {
		GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.value = 0;
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_DEC_PROPERTY, INDIGO_OK_STATE, NULL);
	} else if (ioptron_guide_dec(device, north, south)) {
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT, ((double)(north > 0 ? north : south)) / 1000.0, guider_guide_dec_finalizer);
	} else {
		GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.value = 0;
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_DEC_PROPERTY, INDIGO_ALERT_STATE, NULL);
	}
	//- guider.GUIDER_GUIDE_DEC.on_change
}

static void guider_guide_ra_handler(indigo_device *device) {
	//+ guider.GUIDER_GUIDE_RA.on_change
	// A new request replaces the running pulse, so the finaliser of the superseded
	// one must not end the new pulse on the old deadline.
	indigo_cancel_pending_handler(device, guider_guide_ra_finalizer);
	// The finalizer of the previous pulse may have zeroed the values after the request was copied, the targets keep it.
	GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_WEST_ITEM->number.target;
	GUIDER_GUIDE_EAST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.target;
	int west = (int)GUIDER_GUIDE_WEST_ITEM->number.value;
	int east = (int)GUIDER_GUIDE_EAST_ITEM->number.value;
	if (west <= 0 && east <= 0) {
		GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.value = 0;
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_RA_PROPERTY, INDIGO_OK_STATE, NULL);
	} else if (ioptron_guide_ra(device, west, east)) {
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT, ((double)(west > 0 ? west : east)) / 1000.0, guider_guide_ra_finalizer);
	} else {
		GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.value = 0;
		INDIGO_UPDATE_PROPERTY_STATE(GUIDER_GUIDE_RA_PROPERTY, INDIGO_ALERT_STATE, NULL);
	}
	//- guider.GUIDER_GUIDE_RA.on_change
}

static void guider_rate_handler(indigo_device *device) {
	GUIDER_RATE_PROPERTY->state = INDIGO_OK_STATE;
	//+ guider.GUIDER_RATE.on_change
	if (ioptron_set_guide_rate(device, (int)GUIDER_RATE_ITEM->number.value, (int)GUIDER_DEC_RATE_ITEM->number.value)) {
		ioptron_publish_mount_guide_rate(PRIVATE_DATA->mount_device, (int)GUIDER_RATE_ITEM->number.value, (int)GUIDER_DEC_RATE_ITEM->number.value);
	} else {
		GUIDER_RATE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- guider.GUIDER_RATE.on_change
	indigo_update_property(device, GUIDER_RATE_PROPERTY, NULL);
}

#pragma mark - Device API (guider)

static indigo_result guider_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result guider_attach(indigo_device *device) {
	if (indigo_guider_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		//+ guider.on_attach
		PRIVATE_DATA->guider_device = device;
		//- guider.on_attach
		GUIDER_GUIDE_DEC_PROPERTY->hidden = false;
		GUIDER_GUIDE_RA_PROPERTY->hidden = false;
		GUIDER_RATE_PROPERTY->hidden = false;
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
		//+ guider.GUIDER_GUIDE_DEC.on_change_request
		GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_NORTH_ITEM->number.target = 0;
		GUIDER_GUIDE_SOUTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.target = 0;
		//- guider.GUIDER_GUIDE_DEC.on_change_request
		INDIGO_COPY_VALUES_PROCESS_PRIORITY_CHANGE_ANYTIME(GUIDER_GUIDE_DEC_PROPERTY, guider_guide_dec_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(GUIDER_GUIDE_RA_PROPERTY, property)) {
		//+ guider.GUIDER_GUIDE_RA.on_change_request
		GUIDER_GUIDE_EAST_ITEM->number.value = GUIDER_GUIDE_EAST_ITEM->number.target = 0;
		GUIDER_GUIDE_WEST_ITEM->number.value = GUIDER_GUIDE_WEST_ITEM->number.target = 0;
		//- guider.GUIDER_GUIDE_RA.on_change_request
		INDIGO_COPY_VALUES_PROCESS_PRIORITY_CHANGE_ANYTIME(GUIDER_GUIDE_RA_PROPERTY, guider_guide_ra_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(GUIDER_RATE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(GUIDER_RATE_PROPERTY, guider_rate_handler);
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

indigo_result indigo_mount_ioptron(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	static ioptron_private_data *private_data = NULL;
	static indigo_device *mount = NULL;
	static indigo_device *guider = NULL;

	SET_DRIVER_INFO(info, DRIVER_LABEL, __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch (action) {
		case INDIGO_DRIVER_INIT: {
			last_action = action;
			private_data = (ioptron_private_data *)indigo_safe_malloc(sizeof(ioptron_private_data));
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
