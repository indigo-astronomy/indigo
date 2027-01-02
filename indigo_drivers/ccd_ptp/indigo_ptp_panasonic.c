// Copyright (c) 2026 CloudMakers, s. r. o.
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
// 3.0 by Feliks Borzik

/** INDIGO PTP Panasonic implementation
 \file indigo_ptp_panasonic.c
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <assert.h>
#include <stdarg.h>
#include <time.h>
#include <float.h>
#include <math.h>
#include <pthread.h>
#include <libusb-1.0/libusb.h>

#include <indigo/indigo_ccd_driver.h>

#include "indigo_ptp.h"
#include "indigo_ptp_panasonic.h"

#define PANASONIC_PRIVATE_DATA	((panasonic_private_data *)(PRIVATE_DATA->vendor_private_data))
#define PANASONIC_EVENT_PERIOD	0.5
#define PANASONIC_POLL_TICKS		4
#define PANASONIC_COMPANION_WAIT	2.0
#define PANASONIC_RAW_WAIT	10.0
#define PANASONIC_SETTINGS_WAIT	2.0
#define PANASONIC_MAX_FRAMES	32
#define PANASONIC_FORMAT_ASSOCIATION	0x3001

typedef enum {
	panasonic_jpeg,
	panasonic_raw,
	panasonic_other
} panasonic_file_kind;

#define PANASONIC_JPEG_FILE	(1 << panasonic_jpeg)
#define PANASONIC_RAW_FILE	(1 << panasonic_raw)

// The files of one capture share their name and differ in the extension, e.g. P1339122.JPG and
// P1339122.RW2. The name tells the frames apart, so the last ones are remembered with the files
// they brought.
typedef struct {
	char name[PTP_MAX_CHARS];
	uint32_t handles[2];
	// its files are skipped and stay on the card
	bool closed;
} panasonic_frame;

typedef struct {
	bool arrived, failed;
	void *buffer;
	uint32_t size;
	char name[PTP_MAX_CHARS];
} panasonic_file;

typedef struct {
	int poll_countdown;
	// since when the settings can't be read before a capture, 0 if they can
	double settings_failed_at;
	// bit i set: PANASONIC_PROPERTIES[i] is described and set through the vendor operations
	uint32_t vendor_properties;
	char label[PTP_MAX_CHARS];
	panasonic_frame frames[PANASONIC_MAX_FRAMES];
	int next_frame;
	// the capture in progress, its files are filled by the event handler
	bool shot_active;
	panasonic_frame *shot_frame;
	int shot_expected;
	double shot_started_at;
	double shot_closed_at;
	double last_file_at;
	bool download_failed;
	panasonic_file files[2];
	// the capture that was aborted or could not be stopped: its frame, once a file told which one it
	// is, the files it brings, and until when they are waited for (0: no such capture)
	panasonic_frame *skipped_frame;
	int skipped_expected;
	double skipped_until;
	bool skipped_reported;
} panasonic_private_data;

// The camera exposes no standard exposure properties, so each vendor setting is
// presented under the standard code INDIGO already maps to a DSLR_* property.
// The camera itself never sees these 16-bit codes.
typedef struct {
	uint16_t code;
	uint32_t describe;
	uint32_t read;
	uint32_t write;
	uint8_t size;
} panasonic_property_map;

static panasonic_property_map PANASONIC_PROPERTIES[] = {
	{ ptp_property_ExposureTime, PANASONIC_SHUTTER_SPEED, PANASONIC_SHUTTER_SPEED, PANASONIC_SHUTTER_SPEED_PARAM, 4 },
	{ ptp_property_ExposureIndex, PANASONIC_ISO, PANASONIC_ISO_PARAM, PANASONIC_ISO_PARAM, 4 },
	{ ptp_property_FNumber, PANASONIC_APERTURE, PANASONIC_APERTURE_PARAM, PANASONIC_APERTURE_PARAM, 2 },
	{ ptp_property_ExposureBiasCompensation, PANASONIC_EXPOSURE, PANASONIC_EXPOSURE, PANASONIC_EXPOSURE_PARAM, 2 },
	{ ptp_property_WhiteBalance, PANASONIC_WHITE_BALANCE_PARAM, PANASONIC_WHITE_BALANCE_PARAM, PANASONIC_WHITE_BALANCE_PARAM, 2 },
	{ ptp_property_CompressionSetting, PANASONIC_IMAGE_FORMAT, PANASONIC_IMAGE_FORMAT, PANASONIC_IMAGE_FORMAT, 2 },
	{ 0 }
};

// The bodies sharing one USB id differ in sensor size, pick it by model name.
static struct {
	const char *model;
	int width;
	int height;
	float pixel_size;
} PANASONIC_SENSORS[] = {
	{ "DC-S5", 6000, 4000, 5.95 },
	{ "DC-S5M2", 6000, 4000, 5.95 },
	{ "DC-S5M2X", 6000, 4000, 5.95 },
	{ "DC-S1", 6000, 4000, 5.95 },
	{ "DC-S1H", 6000, 4000, 5.95 },
	{ "DC-S1R", 8368, 5584, 4.3 },
	{ "DC-GH5", 5184, 3888, 3.34 },
	{ "DC-GH5M2", 5184, 3888, 3.34 },
	{ "DC-G9", 5184, 3888, 3.34 },
	{ "DC-GH6", 5776, 4336, 3.0 },
	{ "DC-G9M2", 5776, 4336, 3.0 },
	{ 0 }
};

static struct {
	uint32_t value;
	char *label;
} PANASONIC_WHITE_BALANCE[] = {
	{ 0x0002, "Auto" },
	{ 0x0004, "Daylight" },
	{ 0x0005, "Fluorescent" },
	{ 0x0006, "Incandescent" },
	{ 0x0007, "Flash" },
	{ 0x8008, "Cloudy" },
	{ 0x8009, "White set" },
	{ 0x800A, "Black and white" },
	{ 0x800B, "Preset 1" },
	{ 0x800C, "Preset 2" },
	{ 0x800D, "Preset 3" },
	{ 0x800E, "Preset 4" },
	{ 0x800F, "Shade" },
	{ 0x8010, "Color temperature 1" },
	{ 0x8011, "Color temperature 2" },
	{ 0x8012, "Color temperature 3" },
	{ 0x8013, "Color temperature 4" },
	{ 0x8014, "Auto cool" },
	{ 0x8015, "Auto warm" },
	{ 0 }
};

// The values a DC-S5 offers and the files it saves with them.
static struct {
	uint32_t value;
	int files;
	char *label;
} PANASONIC_IMAGE_QUALITY[] = {
	{ 0, PANASONIC_JPEG_FILE, "JPEG (0)" },
	{ 1, PANASONIC_JPEG_FILE, "JPEG" },
	{ 3, PANASONIC_RAW_FILE, "RAW" },
	{ 4, PANASONIC_RAW_FILE | PANASONIC_JPEG_FILE, "RAW+JPEG" },
	{ 0 }
};

char *ptp_operation_panasonic_code_label(uint16_t code) {
	switch (code) {
		case ptp_operation_panasonic_9401: return "ptp_operation_panasonic_9401";
		case ptp_operation_panasonic_GetProperty: return "ptp_operation_panasonic_GetProperty";
		case ptp_operation_panasonic_SetProperty: return "ptp_operation_panasonic_SetProperty";
		case ptp_operation_panasonic_InitiateCapture: return "ptp_operation_panasonic_InitiateCapture";
		case ptp_operation_panasonic_ListProperty: return "ptp_operation_panasonic_ListProperty";
	}
	return ptp_operation_code_label(code);
}

char *ptp_event_panasonic_code_label(uint16_t code) {
	switch (code) {
		case ptp_event_panasonic_C101: return "ptp_event_panasonic_C101";
		case ptp_event_panasonic_C107: return "ptp_event_panasonic_C107";
		case ptp_event_panasonic_ObjectAdded: return "ptp_event_panasonic_ObjectAdded";
		case ptp_event_panasonic_ObjectAddedSDRAM: return "ptp_event_panasonic_ObjectAddedSDRAM";
	}
	return ptp_event_code_label(code);
}

char *ptp_property_panasonic_code_name(uint16_t code) {
	switch (code) {
		case ptp_property_ExposureTime: return DSLR_SHUTTER_PROPERTY_NAME;
		case ptp_property_ExposureIndex: return DSLR_ISO_PROPERTY_NAME;
		case ptp_property_FNumber: return DSLR_APERTURE_PROPERTY_NAME;
		case ptp_property_ExposureBiasCompensation: return DSLR_EXPOSURE_COMPENSATION_PROPERTY_NAME;
		case ptp_property_WhiteBalance: return DSLR_WHITE_BALANCE_PROPERTY_NAME;
		case ptp_property_CompressionSetting: return DSLR_COMPRESSION_PROPERTY_NAME;
		case ptp_property_BatteryLevel: return DSLR_BATTERY_LEVEL_PROPERTY_NAME;
	}
	return ptp_property_code_name(code);
}

char *ptp_property_panasonic_code_label(uint16_t code) {
	switch (code) {
		case ptp_property_CompressionSetting: return "Image quality";
	}
	return ptp_property_code_label(code);
}

static int panasonic_property_index(uint16_t code) {
	for (int i = 0; PANASONIC_PROPERTIES[i].code; i++) {
		if (PANASONIC_PROPERTIES[i].code == code) {
			return i;
		}
	}
	return -1;
}

// false for a mapped code the camera lists as a standard property and the vendor
// ListProperty could not describe, that one stays on the standard encoding
static bool panasonic_is_vendor_property(indigo_device *device, uint16_t code) {
	int index = panasonic_property_index(code);
	return index >= 0 && PRIVATE_DATA->vendor_private_data && (PANASONIC_PRIVATE_DATA->vendor_properties & (1u << index));
}

char *ptp_property_panasonic_value_code_label(indigo_device *device, uint16_t property, uint64_t code) {
	uint32_t value = (uint32_t)code;
	if (!panasonic_is_vendor_property(device, property)) {
		return ptp_property_value_code_label(device, property, code);
	}
	// each camera has a handler queue of its own, so the buffer can't be shared between them
	char *label = PANASONIC_PRIVATE_DATA->label;
	switch (property) {
		case ptp_property_ExposureTime: {
			// 1/x seconds is stored as x * 1000, whole seconds as ms with the top bit set
			if (value == PANASONIC_SHUTTER_BULB) {
				return "Bulb";
			}
			if (value & PANASONIC_SHUTTER_LONG) {
				value &= ~PANASONIC_SHUTTER_LONG;
				if (value % 1000 == 0) {
					snprintf(label, PTP_MAX_CHARS, "%u\"", value / 1000);
				} else {
					snprintf(label, PTP_MAX_CHARS, "%.1f\"", value / 1000.0);
				}
			} else if (value % 1000 == 0) {
				snprintf(label, PTP_MAX_CHARS, "1/%u", value / 1000);
			} else {
				snprintf(label, PTP_MAX_CHARS, "1/%.1f", value / 1000.0);
			}
			return label;
		}
		case ptp_property_ExposureIndex: {
			if (value == 0xFFFFFFFF) {
				return "Auto";
			}
			if (value > 1000000) {
				snprintf(label, PTP_MAX_CHARS, "0x%08x", value);
			} else {
				snprintf(label, PTP_MAX_CHARS, "%u", value);
			}
			return label;
		}
		case ptp_property_FNumber: {
			if (value == 0) {
				return "None";
			}
			snprintf(label, PTP_MAX_CHARS, "f/%.1f", value / 10.0);
			return label;
		}
		case ptp_property_ExposureBiasCompensation: {
			// thirds of EV, the 0x8000 bit marks a negative value
			int thirds = (value & 0x8000) ? -(int)(value & 0x7FFF) : (int)value;
			snprintf(label, PTP_MAX_CHARS, "%+.1f", thirds / 3.0);
			return label;
		}
		case ptp_property_WhiteBalance: {
			for (int i = 0; PANASONIC_WHITE_BALANCE[i].label; i++) {
				if (PANASONIC_WHITE_BALANCE[i].value == value) {
					return PANASONIC_WHITE_BALANCE[i].label;
				}
			}
			snprintf(label, PTP_MAX_CHARS, "0x%04x", value);
			return label;
		}
		case ptp_property_CompressionSetting: {
			for (int i = 0; PANASONIC_IMAGE_QUALITY[i].label; i++) {
				if (PANASONIC_IMAGE_QUALITY[i].value == value) {
					return PANASONIC_IMAGE_QUALITY[i].label;
				}
			}
			snprintf(label, PTP_MAX_CHARS, "Quality %u", value);
			return label;
		}
	}
	return ptp_property_value_code_label(device, property, code);
}

static panasonic_property_map *panasonic_property_map_for(uint16_t code) {
	int index = panasonic_property_index(code);
	return index < 0 ? NULL : PANASONIC_PROPERTIES + index;
}

static uint32_t panasonic_decode_value(uint8_t *source, uint32_t size) {
	if (size == 2) {
		uint16_t value = 0;
		ptp_decode_uint16(source, &value);
		return value;
	}
	uint32_t value = 0;
	ptp_decode_uint32(source, &value);
	return value;
}

// GetProperty answers [code u32][size u32][value]
static bool panasonic_get_value(indigo_device *device, uint32_t code, uint32_t *value) {
	void *buffer = NULL;
	uint32_t size = 0;
	bool result = false;
	if (ptp_transaction_1_0_i(device, ptp_operation_panasonic_GetProperty, code, &buffer, &size) && buffer && size >= 8) {
		uint32_t value_size = 0;
		ptp_decode_uint32((uint8_t *)buffer + 4, &value_size);
		if ((value_size == 2 || value_size == 4) && size >= 8 + value_size) {
			*value = panasonic_decode_value((uint8_t *)buffer + 8, value_size);
			result = true;
		}
	}
	if (buffer) {
		free(buffer);
	}
	return result;
}

// SetProperty takes [code u32][size u32][value] with the code also as the parameter
static bool panasonic_set_value(indigo_device *device, uint32_t code, uint32_t value, uint8_t size) {
	uint8_t buffer[12];
	uint8_t *target = ptp_encode_uint32(code, buffer);
	target = ptp_encode_uint32(size, target);
	if (size == 2) {
		target = ptp_encode_uint16((uint16_t)value, target);
	} else {
		target = ptp_encode_uint32(value, target);
	}
	return ptp_transaction_0_1_o(device, ptp_operation_panasonic_SetProperty, code, buffer, (uint32_t)(target - buffer));
}

// ListProperty answers a descriptor: a header of header_length 32-bit words,
// then the current value, the count of allowed values and the values
static bool panasonic_describe(indigo_device *device, panasonic_property_map *map, ptp_property *property) {
	void *buffer = NULL;
	uint32_t size = 0;
	bool result = false;
	if (ptp_transaction_3_0_i(device, ptp_operation_panasonic_ListProperty, map->describe, 0, 0, &buffer, &size) && buffer && size >= 28) {
		uint8_t *data = buffer;
		uint32_t header_length = 0;
		ptp_decode_uint32(data + 4, &header_length);
		uint32_t base = header_length * 4 + 8;
		if (header_length < 0x10000 && size >= base + map->size + 4) {
			uint32_t current = panasonic_decode_value(data + base, map->size);
			uint32_t count = 0;
			ptp_decode_uint32(data + base + map->size, &count);
			uint32_t first = base + map->size + 4;
			if (count < PTP_MAX_ELEMENTS && size >= first + count * map->size) {
				property->code = map->code;
				property->type = map->size == 2 ? ptp_uint16_type : ptp_uint32_type;
				property->form = ptp_enum_form;
				bool listed = false;
				for (uint32_t i = 0; i < count; i++) {
					property->value.sw.values[i] = panasonic_decode_value(data + first + i * map->size, map->size);
					listed = listed || property->value.sw.values[i] == current;
				}
				uint32_t read = 0;
				if (panasonic_get_value(device, map->read, &read)) {
					current = read;
					listed = false;
					for (uint32_t i = 0; i < count; i++) {
						listed = listed || property->value.sw.values[i] == current;
					}
				}
				if (!listed && count > 0 && count < PTP_MAX_ELEMENTS - 1) {
					// keep the current value selectable even when the camera omits it
					property->value.sw.values[count++] = current;
				}
				property->value.sw.value = current;
				property->count = count;
				property->writable = count > 1;
				PANASONIC_PRIVATE_DATA->vendor_properties |= 1u << (map - PANASONIC_PROPERTIES);
				result = true;
			}
		}
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "ListProperty(%08x): %u bytes, %s", map->describe, size, result ? "decoded" : "malformed");
	}
	if (buffer) {
		free(buffer);
	}
	return result;
}

static bool panasonic_same_description(ptp_property *property, ptp_property *other) {
	if (property->code != other->code || property->type != other->type || property->form != other->form || property->writable != other->writable || property->count != other->count || property->value.sw.value != other->value.sw.value) {
		return false;
	}
	for (int i = 0; i < other->count; i++) {
		if (property->value.sw.values[i] != other->value.sw.values[i]) {
			return false;
		}
	}
	return true;
}

// Reads a setting back from the camera, the way it is described, and updates its property when the
// camera reports something new. A client's change waits in pending_properties meanwhile and is
// written again by the driver, so it is not lost.
static bool panasonic_refresh_property(indigo_device *device, ptp_property *property) {
	if (!panasonic_is_vendor_property(device, property->code)) {
		return ptp_refresh_property(device, property);
	}
	bool result = false;
	ptp_property *scratch = indigo_safe_malloc(sizeof(ptp_property));
	if (panasonic_describe(device, panasonic_property_map_for(property->code), scratch)) {
		result = true;
		if (!panasonic_same_description(property, scratch)) {
			property->type = scratch->type;
			property->form = scratch->form;
			property->writable = scratch->writable;
			property->count = scratch->count;
			property->value = scratch->value;
			ptp_update_property(device, property);
		}
	}
	free(scratch);
	return result;
}

// true also for a setting the camera does not have
static bool panasonic_refresh(indigo_device *device, uint16_t code) {
	ptp_property *property = ptp_property_supported(device, code);
	if (property == NULL) {
		return true;
	}
	// not set when the camera failed to describe a standard property on connect
	property->code = code;
	return panasonic_refresh_property(device, property);
}

// The driver confirms each written value through this, and reads back a rejected one. Only the
// settings being written are read, the poll follows the rest.
static bool ptp_panasonic_refresh_properties(indigo_device *device) {
	bool result = true;
	for (int i = 0; PRIVATE_DATA->info_properties_supported[i]; i++) {
		if (PRIVATE_DATA->pending_properties[i]) {
			result = panasonic_refresh_property(device, PRIVATE_DATA->properties + i) && result;
		}
	}
	return result;
}

static void panasonic_free_files(panasonic_private_data *data) {
	for (int i = 0; i < 2; i++) {
		free(data->files[i].buffer);
	}
	memset(data->files, 0, sizeof(data->files));
}

// The downloaded files of a capture in progress, when the device disconnects or goes away.
static void ptp_panasonic_release(indigo_device *device) {
	if (PRIVATE_DATA->vendor_private_data) {
		panasonic_free_files(PANASONIC_PRIVATE_DATA);
	}
}

static void panasonic_read_events(indigo_device *device) {
#ifdef USE_ICA_TRANSPORT
	ptp_get_event(device);
#else
	// drain the queue with a short timeout, a capture brings several events before the files
	for (int i = 0; i < 16; i++) {
		ptp_container event;
		int length = 0;
		memset(&event, 0, sizeof(event));
		pthread_mutex_lock(&PRIVATE_DATA->usb_mutex);
		int rc = PRIVATE_DATA->handle ? libusb_bulk_transfer(PRIVATE_DATA->handle, PRIVATE_DATA->ep_int, (unsigned char *)&event, sizeof(event), &length, 20) : LIBUSB_ERROR_NO_DEVICE;
		if (rc < 0 && rc != LIBUSB_ERROR_TIMEOUT && PRIVATE_DATA->handle) {
			// a stalled endpoint would otherwise never deliver an event again
			int clear = libusb_clear_halt(PRIVATE_DATA->handle, PRIVATE_DATA->ep_int);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "libusb_bulk_transfer() -> %s, libusb_clear_halt() -> %s", libusb_error_name(rc), clear < 0 ? libusb_error_name(clear) : "OK");
		}
		pthread_mutex_unlock(&PRIVATE_DATA->usb_mutex);
		if (rc < 0 || length == 0) {
			break;
		}
		if (length < (int)PTP_CONTAINER_HDR_SIZE || event.type != ptp_container_event || event.length != (uint32_t)length || event.length > PTP_CONTAINER_COMMAND_SIZE(5) || (event.length - PTP_CONTAINER_HDR_SIZE) % sizeof(uint32_t)) {
			continue;
		}
		PTP_DUMP_CONTAINER(&event);
		ptp_panasonic_handle_event(device, event.code, event.payload.params);
	}
#endif
}

static void ptp_panasonic_check_event(indigo_device *device) {
	panasonic_read_events(device);
	if (--PANASONIC_PRIVATE_DATA->poll_countdown <= 0 && !PRIVATE_DATA->capture_active) {
		// the camera reports no property changes, follow its dials by polling; an exposure
		// reads the settings it needs itself
		PANASONIC_PRIVATE_DATA->poll_countdown = PANASONIC_POLL_TICKS;
		for (int i = 0; PANASONIC_PROPERTIES[i].code; i++) {
			panasonic_refresh(device, PANASONIC_PROPERTIES[i].code);
		}
	}
	if (IS_CONNECTED) {
		indigo_execute_handler_in(device, PANASONIC_EVENT_PERIOD, ptp_panasonic_check_event);
	}
}

bool ptp_panasonic_initialise(indigo_device *device) {
	PRIVATE_DATA->vendor_private_data = indigo_safe_malloc(sizeof(panasonic_private_data));
	PRIVATE_DATA->refresh_properties = ptp_panasonic_refresh_properties;
	PRIVATE_DATA->release_vendor_data = ptp_panasonic_release;
	DSLR_MIRROR_LOCKUP_PROPERTY->hidden = true;
	if (!ptp_initialise(device)) {
		return false;
	}
	int last = 0;
	while (PRIVATE_DATA->info_properties_supported[last]) {
		last++;
	}
	for (int i = 0; PANASONIC_PROPERTIES[i].code; i++) {
		// a code the camera also lists as a standard property is taken over by the vendor
		// description, so that it is shown, set and polled in one encoding
		ptp_property *property = ptp_property_supported(device, PANASONIC_PROPERTIES[i].code);
		bool listed = property != NULL;
		if (!listed) {
			if (last >= PTP_MAX_ELEMENTS - 1) {
				break;
			}
			property = PRIVATE_DATA->properties + last;
		}
		if (panasonic_describe(device, PANASONIC_PROPERTIES + i, property)) {
			if (!listed) {
				PRIVATE_DATA->info_properties_supported[last++] = PANASONIC_PROPERTIES[i].code;
				// the list is not cleared on disconnect, codes appended last time may follow
				PRIVATE_DATA->info_properties_supported[last] = 0;
			}
			ptp_update_property(device, property);
		} else if (!listed) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Can't read %s", ptp_property_panasonic_code_label(PANASONIC_PROPERTIES[i].code));
		}
	}
	bool known = false;
	for (int i = 0; PANASONIC_SENSORS[i].model && !known; i++) {
		if (!strcmp(PRIVATE_DATA->info_model, PANASONIC_SENSORS[i].model)) {
			known = true;
			PRIVATE_DATA->model.width = PANASONIC_SENSORS[i].width;
			PRIVATE_DATA->model.height = PANASONIC_SENSORS[i].height;
			PRIVATE_DATA->model.pixel_size = PANASONIC_SENSORS[i].pixel_size;
			CCD_INFO_WIDTH_ITEM->number.value = CCD_FRAME_WIDTH_ITEM->number.value = PANASONIC_SENSORS[i].width;
			CCD_INFO_HEIGHT_ITEM->number.value = CCD_FRAME_HEIGHT_ITEM->number.value = PANASONIC_SENSORS[i].height;
			CCD_INFO_PIXEL_WIDTH_ITEM->number.value = CCD_INFO_PIXEL_HEIGHT_ITEM->number.value = CCD_INFO_PIXEL_SIZE_ITEM->number.value = PANASONIC_SENSORS[i].pixel_size;
		}
	}
	if (!known) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "No sensor size known for '%s'", PRIVATE_DATA->info_model);
	}
	PANASONIC_PRIVATE_DATA->poll_countdown = PANASONIC_POLL_TICKS;
	indigo_execute_handler_in(device, PANASONIC_EVENT_PERIOD, ptp_panasonic_check_event);
	return true;
}

// Capture files. A capture with image quality RAW+JPEG brings two files, so while an exposure is in
// progress the event handler only downloads them, and the exposure takes the RAW as the image and the
// JPEG as the preview once both have arrived. Files are matched to captures by their name: a capture
// gets the first new frame that arrives after its shutter closed. A file is deleted from the card only
// when its image, or the image of its capture, was delivered. A file that is skipped stays there.
// The event handler, the property poll and the exposure steps all run on the device handler queue,
// one at a time.

typedef enum {
	panasonic_shot_pending,
	panasonic_shot_ready,
	panasonic_shot_failed
} panasonic_shot_state;

static panasonic_file_kind panasonic_kind(const char *name) {
	const char *ext = strrchr(name, '.');
	if (ptp_check_jpeg_ext(ext)) {
		return panasonic_jpeg;
	}
	return ext && (!strcmp(ext, ".RW2") || !strcmp(ext, ".rw2")) ? panasonic_raw : panasonic_other;
}

// The files a capture brings with an image quality, 0 when that is not known.
static int panasonic_expected_files(ptp_property *quality) {
	for (int i = 0; quality && PANASONIC_IMAGE_QUALITY[i].label; i++) {
		if (PANASONIC_IMAGE_QUALITY[i].value == (uint32_t)quality->value.sw.value) {
			return PANASONIC_IMAGE_QUALITY[i].files;
		}
	}
	INDIGO_DRIVER_LOG(DRIVER_NAME, "Image quality %d is not known, waiting for both a JPEG and a RAW", quality ? (int)quality->value.sw.value : -1);
	return 0;
}

static panasonic_frame *panasonic_find_frame(panasonic_private_data *data, const char *name) {
	size_t length = strrchr(name, '.') - name;
	for (int i = 0; i < PANASONIC_MAX_FRAMES; i++) {
		if (strlen(data->frames[i].name) == length && !strncmp(data->frames[i].name, name, length)) {
			return data->frames + i;
		}
	}
	return NULL;
}

// Remembers a new frame in place of the oldest one that is not in use.
static panasonic_frame *panasonic_add_frame(panasonic_private_data *data, const char *name) {
	panasonic_frame *frame;
	do {
		frame = data->frames + data->next_frame;
		data->next_frame = (data->next_frame + 1) % PANASONIC_MAX_FRAMES;
	} while (frame == data->shot_frame || frame == data->skipped_frame);
	memset(frame, 0, sizeof(panasonic_frame));
	snprintf(frame->name, sizeof(frame->name), "%.*s", (int)(strrchr(name, '.') - name), name);
	return frame;
}

static bool panasonic_known_handle(panasonic_private_data *data, uint32_t handle) {
	for (int i = 0; i < PANASONIC_MAX_FRAMES; i++) {
		if (data->frames[i].handles[panasonic_jpeg] == handle || data->frames[i].handles[panasonic_raw] == handle) {
			return true;
		}
	}
	return false;
}

// Publishes the image and takes over its buffer. false if the image was not delivered the way the upload
// mode asks for: a failed conversion or save is reported only through the state of the properties.
static bool panasonic_deliver_image(indigo_device *device, panasonic_file *file) {
	bool client = CCD_UPLOAD_MODE_CLIENT_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value;
	bool local = CCD_UPLOAD_MODE_LOCAL_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value;
	CCD_IMAGE_PROPERTY->state = client ? INDIGO_BUSY_STATE : INDIGO_OK_STATE;
	CCD_IMAGE_FILE_PROPERTY->state = local ? INDIGO_BUSY_STATE : INDIGO_OK_STATE;
	indigo_process_dslr_image(device, file->buffer, file->size, ptp_file_ext(file->name), false);
	ptp_retain_image(device, file->buffer, file->buffer);
	file->buffer = NULL;
	return (client || local) && CCD_IMAGE_PROPERTY->state == INDIGO_OK_STATE && CCD_IMAGE_FILE_PROPERTY->state == INDIGO_OK_STATE;
}

static void panasonic_delete_file(indigo_device *device, uint32_t handle) {
	if (DSLR_DELETE_IMAGE_ON_ITEM->sw.value) {
		ptp_transaction_1_0(device, ptp_operation_DeleteObject, handle);
	}
}

static void panasonic_begin_shot(indigo_device *device, int expected) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	panasonic_free_files(data);
	// a frame that began to arrive before this capture is not the one of this capture
	for (int i = 0; i < PANASONIC_MAX_FRAMES; i++) {
		data->frames[i].closed = true;
	}
	data->shot_frame = NULL;
	data->shot_expected = expected;
	data->shot_started_at = indigo_monotonic_time();
	// files arriving while the shutter is still open belong to an earlier capture
	data->shot_closed_at = DBL_MAX;
	data->last_file_at = 0;
	data->download_failed = false;
	data->shot_active = true;
	data->skipped_frame = NULL;
	data->skipped_until = 0;
}

static void panasonic_end_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	data->shot_active = false;
	if (data->shot_frame) {
		data->shot_frame->closed = true;
		data->shot_frame = NULL;
	}
	panasonic_free_files(data);
}

// The files of the skipped capture are known by their name as soon as one has arrived, so only the rest
// of that frame is waited for.
static void panasonic_check_skipped(panasonic_private_data *data) {
	panasonic_frame *frame = data->skipped_frame;
	int expected = data->skipped_expected ? data->skipped_expected : PANASONIC_RAW_FILE | PANASONIC_JPEG_FILE;
	int arrived = (frame->handles[panasonic_jpeg] ? PANASONIC_JPEG_FILE : 0) | (frame->handles[panasonic_raw] ? PANASONIC_RAW_FILE : 0);
	if ((expected & ~arrived) == 0) {
		data->skipped_frame = NULL;
		data->skipped_until = 0;
	} else {
		data->skipped_until = indigo_monotonic_time() + (arrived & PANASONIC_RAW_FILE ? PANASONIC_COMPANION_WAIT : PANASONIC_RAW_WAIT);
	}
}

// The camera still saves the frame of a capture that was aborted or could not be stopped. Its files are
// skipped, and the next exposure waits for them.
static void panasonic_abort_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	data->skipped_expected = data->shot_expected;
	data->skipped_frame = data->shot_frame;
	data->skipped_reported = false;
	if (data->shot_frame) {
		panasonic_check_skipped(data);
	} else {
		// with long shutter noise reduction a dark frame as long as the exposure comes first
		double now = indigo_monotonic_time();
		double closed_at = data->shot_closed_at == DBL_MAX ? now : data->shot_closed_at;
		data->skipped_until = fmax(closed_at, now) + fmax(closed_at - data->shot_started_at, 0) + PTP_CAPTURE_TIMEOUT;
	}
	if (data->skipped_until > 0) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "Exposure aborted, the files the camera still saves for it will be skipped");
	}
	panasonic_end_shot(device);
}

// A new frame belongs to the capture in progress or to the skipped one. The first frame after the shutter
// closed is the one of the capture. Outside of an exposure it was taken with the shutter button on the
// body and is published, during one it is left on the card.
static void panasonic_assign_frame(indigo_device *device, panasonic_frame *frame) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	double now = indigo_monotonic_time();
	if (data->shot_active) {
		if (data->shot_frame == NULL && now >= data->shot_closed_at) {
			data->shot_frame = frame;
		} else {
			frame->closed = true;
		}
	} else if (data->skipped_frame == NULL && now < data->skipped_until) {
		data->skipped_frame = frame;
		frame->closed = true;
	} else {
		frame->closed = PRIVATE_DATA->capture_active;
	}
}

static void panasonic_object_added(indigo_device *device, uint32_t handle) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	void *buffer = NULL;
	uint32_t info_size = 0, object_size = 0;
	uint16_t format = 0;
	panasonic_file file = { 0 };
	bool valid = ptp_transaction_1_0_i(device, ptp_operation_GetObjectInfo, handle, &buffer, &info_size) && ptp_decode_object_info(buffer, info_size, &object_size, file.name);
	if (valid) {
		// ObjectInfo: the format follows the storage id
		ptp_decode_uint16((uint8_t *)buffer + 4, &format);
	}
	free(buffer);
	if (!valid) {
		if (panasonic_known_handle(data, handle)) {
			INDIGO_DRIVER_LOG(DRIVER_NAME, "%08x was announced again and is not on the card any more, skipped", handle);
			return;
		}
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "GetObjectInfo(%08x) failed", handle);
		// while the shutter is open the file can't be one of this capture
		if (data->shot_active && indigo_monotonic_time() >= data->shot_closed_at) {
			data->download_failed = true;
			data->last_file_at = indigo_monotonic_time();
		}
		return;
	}
	if (format == PANASONIC_FORMAT_ASSOCIATION) {
		// a new folder on the card, the image follows in its own event
		return;
	}
	panasonic_file_kind kind = panasonic_kind(file.name);
	if (kind == panasonic_other) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' (%08x) is neither a JPEG nor a RAW, skipped", file.name, handle);
		return;
	}
	panasonic_frame *frame = panasonic_find_frame(data, file.name);
	if (frame == NULL) {
		frame = panasonic_add_frame(data, file.name);
		panasonic_assign_frame(device, frame);
	}
	if (frame->handles[kind]) {
		// announced again, or a copy on the second card
		INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' (%08x) was announced already, skipped", file.name, handle);
		return;
	}
	frame->handles[kind] = handle;
	if (frame == data->skipped_frame) {
		panasonic_check_skipped(data);
	}
	if (frame->closed) {
		// never downloaded, so it stays on the card whatever DSLR_DELETE_IMAGE says
		INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' (%08x) does not belong to an exposure in progress, skipped", file.name, handle);
		return;
	}
	if (CCD_UPLOAD_MODE_NONE_ITEM->sw.value) {
		// counted for the capture, but not downloaded
		INDIGO_DRIVER_LOG(DRIVER_NAME, "ObjectAdded: handle = %08x, size = %u, name = '%s' skipped", handle, object_size, file.name);
		file.arrived = true;
	} else {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "ObjectAdded: handle = %08x, size = %u, name = '%s' downloading", handle, object_size, file.name);
		// libgphoto2 notes the object can fail to load if requested at once
		indigo_usleep(50000);
		file.arrived = object_size > 0 && ptp_transaction_1_0_i(device, ptp_operation_GetObject, handle, &file.buffer, &file.size) && file.buffer != NULL && file.size > 0;
		if (!file.arrived) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to download '%s' (%08x)", file.name, handle);
			free(file.buffer);
			file.buffer = NULL;
			file.failed = true;
		}
	}
	if (frame == data->shot_frame) {
		data->files[kind] = file;
		data->last_file_at = indigo_monotonic_time();
	} else if (file.buffer) {
		if (panasonic_deliver_image(device, &file)) {
			panasonic_delete_file(device, handle);
		} else {
			indigo_ccd_failure_cleanup(device);
		}
	}
}

// The RAW is the image, whatever the image quality says. A JPEG is the image only when no RAW belongs to
// it: with an image quality that brings a RAW, the exposure fails without one. The DC-S5 saves the JPEG
// before the RAW, so a RAW still to come is given more time than a JPEG.
static panasonic_shot_state panasonic_check_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	panasonic_file *jpeg = data->files + panasonic_jpeg, *raw = data->files + panasonic_raw;
	double now = indigo_monotonic_time(), waited = now - data->last_file_at;
	if (raw->arrived) {
		return jpeg->arrived || jpeg->failed || data->shot_expected == PANASONIC_RAW_FILE || waited >= PANASONIC_COMPANION_WAIT ? panasonic_shot_ready : panasonic_shot_pending;
	}
	if (jpeg->arrived && data->shot_expected == PANASONIC_JPEG_FILE) {
		return panasonic_shot_ready;
	}
	if (raw->failed || (jpeg->failed && data->shot_expected == PANASONIC_JPEG_FILE)) {
		indigo_send_message(device, ALERT_PROPERTY, "Failed to download the image from the camera");
		return panasonic_shot_failed;
	}
	if (jpeg->arrived || jpeg->failed) {
		if (waited < PANASONIC_RAW_WAIT) {
			return panasonic_shot_pending;
		}
		if (jpeg->arrived && data->shot_expected == 0 && !data->download_failed) {
			return panasonic_shot_ready;
		}
		indigo_send_message(device, ALERT_PROPERTY, "No RAW image arrived from the camera");
		return panasonic_shot_failed;
	}
	if (data->download_failed && waited >= PANASONIC_COMPANION_WAIT) {
		indigo_send_message(device, ALERT_PROPERTY, "Failed to download the image from the camera");
		return panasonic_shot_failed;
	}
	if (now > PRIVATE_DATA->capture_deadline) {
		indigo_send_message(device, ALERT_PROPERTY, "No image arrived from the camera");
		return panasonic_shot_failed;
	}
	return panasonic_shot_pending;
}

static bool panasonic_process_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	panasonic_file *jpeg = data->files + panasonic_jpeg, *raw = data->files + panasonic_raw;
	panasonic_file *image = raw->arrived ? raw : jpeg;
	if (image->buffer == NULL) {
		// CCD_UPLOAD_MODE NONE
		return true;
	}
	// the camera JPEG first, a FITS or XISF conversion of the RAW makes its own preview
	if (image == raw && jpeg->buffer && (CCD_PREVIEW_ENABLED_ITEM->sw.value || CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value)) {
		indigo_process_dslr_preview_image(device, jpeg->buffer, jpeg->size);
	}
	if (!panasonic_deliver_image(device, image)) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "'%s' was not delivered, the files of this capture stay on the card", image->name);
		return false;
	}
	for (int i = 0; i < 2; i++) {
		// a file that was not downloaded stays there
		if (data->files[i].arrived && data->files[i].size > 0) {
			panasonic_delete_file(device, data->shot_frame->handles[i]);
		}
	}
	return true;
}

bool ptp_panasonic_handle_event(indigo_device *device, ptp_event_code code, uint32_t *params) {
	switch ((int)code) {
		case ptp_event_ObjectAdded:
		case ptp_event_panasonic_ObjectAdded:
		case ptp_event_panasonic_ObjectAddedSDRAM:
			INDIGO_DRIVER_LOG(DRIVER_NAME, "%s: handle = %08x", ptp_event_panasonic_code_label(code), params[0]);
			if (params[0] != 0) {
				panasonic_object_added(device, params[0]);
			}
			return true;
		case ptp_event_DevicePropChanged:
			if (panasonic_is_vendor_property(device, (uint16_t)params[0])) {
				// the standard description of a code the vendor encoding owns would mix the encodings
				panasonic_refresh(device, (uint16_t)params[0]);
				return true;
			}
			break;
		case ptp_event_panasonic_C101: {
			// LUMIX Tether answers this event with 0x9401, libgphoto2 does the same
			void *buffer = NULL;
			uint32_t size = 0;
			ptp_transaction_1_0_i(device, ptp_operation_panasonic_9401, params[0], &buffer, &size);
			if (buffer) {
				free(buffer);
			}
			return true;
		}
		case ptp_event_panasonic_C107:
			return true;
	}
	return ptp_handle_event(device, code, params);
}

bool ptp_panasonic_set_property(indigo_device *device, ptp_property *property) {
	panasonic_property_map *map = panasonic_property_map_for(property->code);
	if (map == NULL || !panasonic_is_vendor_property(device, property->code)) {
		return ptp_set_property(device, property);
	}
	if (property->property == NULL || property->property->type != INDIGO_SWITCH_VECTOR) {
		return false;
	}
	for (int i = 0; i < property->property->count; i++) {
		if (property->property->items[i].sw.value) {
			property->value.sw.value = property->value.sw.values[i];
			break;
		}
	}
	// the camera may refuse a value (e.g. a shutter speed when the dial is not in M), the
	// driver reads back what it holds through ptp_panasonic_refresh_properties
	return panasonic_set_value(device, map->write, (uint32_t)property->value.sw.value, map->size);
}

static double panasonic_shutter_seconds(uint32_t value) {
	if (value == PANASONIC_SHUTTER_BULB) {
		return 0;
	}
	if (value & PANASONIC_SHUTTER_LONG) {
		return (value & ~PANASONIC_SHUTTER_LONG) / 1000.0;
	}
	return value ? 1000.0 / value : 0;
}

static bool panasonic_capture_stop(indigo_device *device) {
	if (!PRIVATE_DATA->shutter_open) {
		return true;
	}
	bool result = ptp_transaction_1_0(device, ptp_operation_panasonic_InitiateCapture, PANASONIC_BULB_END);
	ptp_transaction_1_0(device, ptp_operation_panasonic_InitiateCapture, PANASONIC_BULB_CLOSE);
	PRIVATE_DATA->shutter_open = !result;
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	if (result && data) {
		data->shot_closed_at = indigo_monotonic_time();
		if (data->skipped_until > 0) {
			// the capture that could not be stopped before, its frame is saved only now
			data->skipped_until = data->shot_closed_at + (data->shot_closed_at - data->shot_started_at) + PTP_CAPTURE_TIMEOUT;
		}
	}
	return result;
}

// One step of a capture: 0 opens the shutter, 1 waits for the end of a bulb exposure and
// closes it, 2 waits for the files of the capture.
bool ptp_panasonic_exposure(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	if (PRIVATE_DATA->capture_phase == 0) {
		PRIVATE_DATA->capture_stop = panasonic_capture_stop;
		if (PRIVATE_DATA->abort_capture) {
			data->settings_failed_at = 0;
			return false;
		}
		if (indigo_monotonic_time() < data->skipped_until) {
			// the camera rejects a new capture until it has saved the frame of the aborted one,
			// which with long shutter noise reduction includes a dark frame
			if (!data->skipped_reported) {
				data->skipped_reported = true;
				indigo_send_message(device, BUSY_PROPERTY, "Waiting for the camera to finish the aborted exposure");
			}
			return true;
		}
		// a frame announced already, e.g. taken with the shutter button on the body, is not the one of
		// this capture
		panasonic_read_events(device);
		// the poll can be two seconds behind the dials on the body: the shutter speed decides how the
		// shutter is released and the image quality which files belong to the capture
		ptp_property *shutter = ptp_property_supported(device, ptp_property_ExposureTime);
		ptp_property *quality = ptp_property_supported(device, ptp_property_CompressionSetting);
		if (shutter == NULL || !panasonic_refresh(device, ptp_property_ExposureTime) || !panasonic_refresh(device, ptp_property_CompressionSetting)) {
			double now = indigo_monotonic_time();
			if (data->settings_failed_at == 0) {
				data->settings_failed_at = now;
			}
			if (shutter != NULL && now - data->settings_failed_at < PANASONIC_SETTINGS_WAIT) {
				return true;
			}
			data->settings_failed_at = 0;
			indigo_send_message(device, ALERT_PROPERTY, "Can't read the shutter speed and the image quality from the camera");
			return false;
		}
		data->settings_failed_at = 0;
		bool bulb = (uint32_t)shutter->value.sw.value == PANASONIC_SHUTTER_BULB;
		double exposure_time = 0;
		if (bulb) {
			if (CCD_EXPOSURE_ITEM->number.target <= 0) {
				indigo_send_message(device, ALERT_PROPERTY, "Shutter is set to Bulb, set the exposure time");
				return false;
			}
			exposure_time = CCD_EXPOSURE_ITEM->number.target;
		} else if (panasonic_is_vendor_property(device, ptp_property_ExposureTime)) {
			exposure_time = panasonic_shutter_seconds((uint32_t)shutter->value.sw.value);
		} else {
			// the standard encoding, in units of 0.1 ms
			exposure_time = (uint32_t)shutter->value.sw.value / 10000.0;
		}
		panasonic_begin_shot(device, panasonic_expected_files(quality));
		if (bulb) {
			if (!ptp_transaction_1_0(device, ptp_operation_panasonic_InitiateCapture, PANASONIC_BULB_START)) {
				panasonic_end_shot(device);
				return false;
			}
			PRIVATE_DATA->shutter_open = true;
		} else {
			data->shot_closed_at = data->shot_started_at + exposure_time;
			if (!ptp_transaction_1_0(device, ptp_operation_panasonic_InitiateCapture, PANASONIC_CAPTURE)) {
				panasonic_end_shot(device);
				return false;
			}
		}
		// a timed exposure takes the shutter speed set on the camera
		ptp_capture_start(device, bulb, bulb ? 0 : exposure_time - CCD_EXPOSURE_ITEM->number.target);
		// with long shutter noise reduction on (the default) the camera follows the exposure
		// with a dark frame of the same length before the file appears
		PRIVATE_DATA->capture_deadline = PRIVATE_DATA->shutter_deadline + exposure_time + PTP_CAPTURE_TIMEOUT;
		return true;
	}
	if (PRIVATE_DATA->capture_phase == 1) {
		if (!PRIVATE_DATA->abort_capture && indigo_monotonic_time() < PRIVATE_DATA->shutter_deadline) {
			return true;
		}
		if (!panasonic_capture_stop(device)) {
			// the shutter is closed later, and the frame that brings is not the one of the next exposure
			panasonic_abort_shot(device);
			return false;
		}
		PRIVATE_DATA->capture_phase = 2;
	}
	if (PRIVATE_DATA->abort_capture) {
		panasonic_abort_shot(device);
		return false;
	}
	panasonic_shot_state state = panasonic_check_shot(device);
	if (state == panasonic_shot_pending) {
		return true;
	}
	bool result = state == panasonic_shot_ready && panasonic_process_shot(device);
	panasonic_end_shot(device);
	PRIVATE_DATA->image_added = PRIVATE_DATA->capture_complete = result;
	return result;
}
