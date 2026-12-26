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
#include <pthread.h>
#include <libusb-1.0/libusb.h>

#include <indigo/indigo_ccd_driver.h>

#include "indigo_ptp.h"
#include "indigo_ptp_panasonic.h"

#define PANASONIC_PRIVATE_DATA	((panasonic_private_data *)(PRIVATE_DATA->vendor_private_data))
#define PANASONIC_EVENT_PERIOD	0.5
#define PANASONIC_POLL_TICKS		4
#define PANASONIC_COMPANION_WAIT	2.0
#define PANASONIC_LATE_COMPANION_WAIT	10.0
#define PANASONIC_MAX_SHOT_FILES	4
#define PANASONIC_FORMAT_ASSOCIATION	0x3001

typedef struct {
	uint32_t handle;
	void *buffer;
	uint32_t size;
	char name[PTP_MAX_CHARS];
} panasonic_file;

typedef struct {
	int poll_countdown;
	// bit i set: PANASONIC_PROPERTIES[i] is described and set through the vendor operations
	uint32_t vendor_properties;
	// bit i set: PANASONIC_PROPERTIES[i] was written since the last poll
	uint32_t written_properties;
	// the files of the capture in progress, filled by the event handler
	bool shot_active;
	int64_t shot_quality;
	double shot_started_at;
	double shot_closed_at;
	double last_file_at;
	bool download_failed;
	int file_count;
	panasonic_file files[PANASONIC_MAX_SHOT_FILES];
	// how many files the last capture brought, and with which image quality
	int64_t learned_quality;
	int learned_files;
	// until when a late companion of the last capture, which brought only a RAW or only a JPEG, is skipped
	double late_until;
	bool late_raw, late_jpeg;
	// files of an aborted capture still to come (-1: until a RAW+JPEG pair or a pause), and until when
	int discard_files;
	double discard_until;
	bool discard_raw, discard_jpeg;
	bool discard_wait_reported;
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
	static char label[PTP_MAX_CHARS];
	uint32_t value = (uint32_t)code;
	if (!panasonic_is_vendor_property(device, property)) {
		return ptp_property_value_code_label(device, property, code);
	}
	switch (property) {
		case ptp_property_ExposureTime: {
			// 1/x seconds is stored as x * 1000, whole seconds as ms with the top bit set
			if (value == PANASONIC_SHUTTER_BULB) {
				return "Bulb";
			}
			if (value & PANASONIC_SHUTTER_LONG) {
				value &= ~PANASONIC_SHUTTER_LONG;
				if (value % 1000 == 0) {
					snprintf(label, sizeof(label), "%u\"", value / 1000);
				} else {
					snprintf(label, sizeof(label), "%.1f\"", value / 1000.0);
				}
			} else if (value % 1000 == 0) {
				snprintf(label, sizeof(label), "1/%u", value / 1000);
			} else {
				snprintf(label, sizeof(label), "1/%.1f", value / 1000.0);
			}
			return label;
		}
		case ptp_property_ExposureIndex: {
			if (value == 0xFFFFFFFF) {
				return "Auto";
			}
			if (value > 1000000) {
				snprintf(label, sizeof(label), "0x%08x", value);
			} else {
				snprintf(label, sizeof(label), "%u", value);
			}
			return label;
		}
		case ptp_property_FNumber: {
			if (value == 0) {
				return "None";
			}
			snprintf(label, sizeof(label), "f/%.1f", value / 10.0);
			return label;
		}
		case ptp_property_ExposureBiasCompensation: {
			// thirds of EV, the 0x8000 bit marks a negative value
			int thirds = (value & 0x8000) ? -(int)(value & 0x7FFF) : (int)value;
			snprintf(label, sizeof(label), "%+.1f", thirds / 3.0);
			return label;
		}
		case ptp_property_WhiteBalance: {
			for (int i = 0; PANASONIC_WHITE_BALANCE[i].label; i++) {
				if (PANASONIC_WHITE_BALANCE[i].value == value) {
					return PANASONIC_WHITE_BALANCE[i].label;
				}
			}
			snprintf(label, sizeof(label), "0x%04x", value);
			return label;
		}
		case ptp_property_CompressionSetting: {
			snprintf(label, sizeof(label), "Quality %u", value);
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

// Describes each setting (or only the one with code only, if not 0) and updates its
// property when the camera reports something new. A client's change waits in
// pending_properties meanwhile and is written again by the driver, so it is not lost.
static bool panasonic_refresh(indigo_device *device, uint16_t only) {
	bool result = true;
	ptp_property *scratch = indigo_safe_malloc(sizeof(ptp_property));
	for (int i = 0; PANASONIC_PROPERTIES[i].code; i++) {
		uint16_t code = PANASONIC_PROPERTIES[i].code;
		if (only && code != only) {
			continue;
		}
		ptp_property *property = ptp_property_supported(device, code);
		if (property == NULL || !panasonic_is_vendor_property(device, code)) {
			continue;
		}
		memset(scratch, 0, sizeof(ptp_property));
		if (!panasonic_describe(device, PANASONIC_PROPERTIES + i, scratch)) {
			result = false;
			continue;
		}
		if (panasonic_same_description(property, scratch)) {
			continue;
		}
		property->code = scratch->code;
		property->type = scratch->type;
		property->form = scratch->form;
		property->writable = scratch->writable;
		property->count = scratch->count;
		property->value = scratch->value;
		ptp_update_property(device, property);
	}
	free(scratch);
	return result;
}

// The driver confirms each written value through this, and reads back a rejected one.
// Only the settings written since the last poll are described again, the poll follows the rest.
static bool ptp_panasonic_refresh_properties(indigo_device *device) {
	uint32_t written = PANASONIC_PRIVATE_DATA->written_properties;
	if (written == 0) {
		return panasonic_refresh(device, 0);
	}
	bool result = true;
	for (int i = 0; PANASONIC_PROPERTIES[i].code; i++) {
		if (written & (1u << i)) {
			result = panasonic_refresh(device, PANASONIC_PROPERTIES[i].code) && result;
		}
	}
	return result;
}

static void panasonic_free_files(panasonic_private_data *data) {
	for (int i = 0; i < data->file_count; i++) {
		free(data->files[i].buffer);
	}
	data->file_count = 0;
}

// The downloaded files of a capture in progress, when the device disconnects or goes away.
static void ptp_panasonic_release(indigo_device *device) {
	if (PRIVATE_DATA->vendor_private_data) {
		panasonic_free_files(PANASONIC_PRIVATE_DATA);
	}
}

static void ptp_panasonic_check_event(indigo_device *device) {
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
	if (--PANASONIC_PRIVATE_DATA->poll_countdown <= 0 && !PRIVATE_DATA->capture_active) {
		// the camera reports no property changes, follow its dials by polling; an exposure
		// reads the settings it needs itself
		PANASONIC_PRIVATE_DATA->poll_countdown = PANASONIC_POLL_TICKS;
		PANASONIC_PRIVATE_DATA->written_properties = 0;
		panasonic_refresh(device, 0);
	}
	if (IS_CONNECTED) {
		indigo_execute_handler_in(device, PANASONIC_EVENT_PERIOD, ptp_panasonic_check_event);
	}
}

bool ptp_panasonic_initialise(indigo_device *device) {
	PRIVATE_DATA->vendor_private_data = indigo_safe_malloc(sizeof(panasonic_private_data));
	PANASONIC_PRIVATE_DATA->learned_quality = -1;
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
		INDIGO_DRIVER_LOG(DRIVER_NAME, "No sensor size known for '%s', %dx%d with %.2f um pixels assumed", PRIVATE_DATA->info_model, PRIVATE_DATA->model.width, PRIVATE_DATA->model.height, PRIVATE_DATA->model.pixel_size);
	}
	PANASONIC_PRIVATE_DATA->poll_countdown = PANASONIC_POLL_TICKS;
	indigo_execute_handler_in(device, PANASONIC_EVENT_PERIOD, ptp_panasonic_check_event);
	return true;
}

// Capture files. A capture with image quality RAW+JPEG brings two files, so while an
// exposure is in progress the event handler only downloads them into the shot, and the
// exposure picks the RAW as the image and the JPEG as the preview once all have arrived.
// The event handler, the property poll and the exposure steps all run on the device
// handler queue, one at a time.

typedef enum {
	panasonic_shot_pending,
	panasonic_shot_ready,
	panasonic_shot_failed
} panasonic_shot_state;

static bool panasonic_is_jpeg(const char *name) {
	return ptp_check_jpeg_ext(strrchr(name, '.'));
}

static void panasonic_deliver_image(indigo_device *device, void *buffer, uint32_t size, const char *name) {
	indigo_process_dslr_image(device, buffer, size, ptp_file_ext(name), false);
	// the BLOB of a native image points into the buffer, keep it until the next image
	free(PRIVATE_DATA->image_buffer);
	PRIVATE_DATA->image_buffer = buffer;
}

// A file is deleted from the card only once the image of its capture was delivered: the files are
// held until all have arrived, and an abort or a disconnect in between must not lose the frame.
static void panasonic_delete_file(indigo_device *device, uint32_t handle) {
	if (DSLR_DELETE_IMAGE_ON_ITEM->sw.value) {
		ptp_transaction_1_0(device, ptp_operation_DeleteObject, handle);
	}
}

// How long to wait for the companion of the first file. The DC-S5 saves the JPEG before the RAW, so
// a RAW still to come is given more time than a JPEG: without it the JPEG would become the image.
static double panasonic_companion_wait(bool raw) {
	return raw ? PANASONIC_COMPANION_WAIT : PANASONIC_LATE_COMPANION_WAIT;
}

static void panasonic_begin_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	panasonic_free_files(data);
	data->download_failed = false;
	data->last_file_at = 0;
	// files arriving while the shutter is still open belong to an earlier capture
	data->shot_closed_at = DBL_MAX;
	data->shot_active = true;
}

static void panasonic_end_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	data->shot_active = false;
	panasonic_free_files(data);
}

// The camera still saves the frame of an aborted capture. Its files are skipped, also when
// a new exposure is already running: as many as the last capture with the same image
// quality brought or, when that is not known, until a RAW+JPEG pair is complete or no
// companion followed for panasonic_companion_wait() seconds.
static void panasonic_abort_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	double now = indigo_monotonic_time();
	int arrived = data->file_count;
	data->discard_raw = data->discard_jpeg = false;
	data->discard_wait_reported = false;
	for (int i = 0; i < arrived; i++) {
		if (panasonic_is_jpeg(data->files[i].name)) {
			data->discard_jpeg = true;
		} else {
			data->discard_raw = true;
		}
	}
	if (data->learned_files > 0 && data->learned_quality == data->shot_quality) {
		data->discard_files = data->learned_files > arrived ? data->learned_files - arrived : 0;
	} else {
		data->discard_files = data->discard_raw && data->discard_jpeg ? 0 : -1;
	}
	if (arrived > 0 && data->discard_files < 0) {
		data->discard_until = now + panasonic_companion_wait(data->discard_raw);
	} else {
		// with long shutter noise reduction a dark frame as long as the exposure comes first
		double closed_at = data->shot_closed_at == DBL_MAX ? now : data->shot_closed_at;
		double exposed = closed_at - data->shot_started_at;
		data->discard_until = (closed_at > now ? closed_at : now) + (exposed > 0 ? exposed : 0) + PTP_CAPTURE_TIMEOUT;
	}
	if (data->discard_files != 0) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "Exposure aborted, the files the camera still saves for it will be skipped");
	}
	panasonic_end_shot(device);
}

// true for a file of an aborted capture, which is skipped; a skipped file is never downloaded,
// so it stays on the card whatever DSLR_DELETE_IMAGE says
static bool panasonic_discarded(indigo_device *device, uint32_t handle, const char *name) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	double now = indigo_monotonic_time();
	if (data->discard_files == 0 || now >= data->discard_until) {
		return false;
	}
	INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' (%08x) belongs to an aborted capture, skipped", name, handle);
	if (data->discard_files > 0) {
		data->discard_files--;
	} else {
		if (panasonic_is_jpeg(name)) {
			data->discard_jpeg = true;
		} else {
			data->discard_raw = true;
		}
		double wait = panasonic_companion_wait(data->discard_raw);
		if (data->discard_raw && data->discard_jpeg) {
			data->discard_files = 0;
		} else if (data->discard_until > now + wait) {
			data->discard_until = now + wait;
		}
	}
	return true;
}

static void panasonic_download_failed(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	double now = indigo_monotonic_time();
	// while the shutter is open the file can't be one of this capture
	if (data->shot_active && now >= data->shot_closed_at) {
		data->download_failed = true;
		data->last_file_at = now;
	}
}

// true for the late companion of the last capture, which ended with only a RAW or only a JPEG
// after panasonic_companion_wait(): its image was delivered already, so the file is skipped,
// and the next capture with the same image quality waits for the companion
static bool panasonic_late_companion(indigo_device *device, uint32_t handle, const char *name) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	if (indigo_monotonic_time() >= data->late_until) {
		return false;
	}
	bool jpeg = panasonic_is_jpeg(name);
	// a file of the kind the last capture brought is the next frame, the camera is done with that one
	data->late_until = 0;
	if (jpeg ? data->late_jpeg : data->late_raw) {
		return false;
	}
	INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' (%08x) is a late companion of the last capture, skipped", name, handle);
	// a RAW and a JPEG
	if (data->learned_files < 2) {
		data->learned_files = 2;
	}
	return true;
}

static void panasonic_object_added(indigo_device *device, uint32_t handle) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	void *buffer = NULL;
	uint32_t info_size = 0, object_size = 0, received = 0;
	uint16_t format = 0;
	char name[PTP_MAX_CHARS];
	bool valid = ptp_transaction_1_0_i(device, ptp_operation_GetObjectInfo, handle, &buffer, &info_size) && ptp_decode_object_info(buffer, info_size, &object_size, name);
	if (valid) {
		// ObjectInfo: the format follows the storage id
		ptp_decode_uint16((uint8_t *)buffer + 4, &format);
	}
	free(buffer);
	buffer = NULL;
	if (!valid) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "GetObjectInfo(%08x) failed", handle);
		panasonic_download_failed(device);
		return;
	}
	if (format == PANASONIC_FORMAT_ASSOCIATION) {
		// a new folder on the card, the image follows in its own event
		return;
	}
	if (panasonic_discarded(device, handle, name) || panasonic_late_companion(device, handle, name)) {
		return;
	}
	if (data->shot_active && indigo_monotonic_time() < data->shot_closed_at) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' (%08x) arrived while the shutter is open, skipped as a leftover of an earlier capture", name, handle);
		return;
	}
	if (CCD_UPLOAD_MODE_NONE_ITEM->sw.value) {
		// counted for the capture, but not downloaded
		INDIGO_DRIVER_LOG(DRIVER_NAME, "ObjectAdded: handle = %08x, size = %u, name = '%s' skipped", handle, object_size, name);
	} else {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "ObjectAdded: handle = %08x, size = %u, name = '%s' downloading", handle, object_size, name);
		// libgphoto2 notes the object can fail to load if requested at once
		indigo_usleep(50000);
		if (object_size == 0 || !ptp_transaction_1_0_i(device, ptp_operation_GetObject, handle, &buffer, &received) || buffer == NULL || received == 0) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to download '%s' (%08x)", name, handle);
			free(buffer);
			panasonic_download_failed(device);
			return;
		}
	}
	if (data->shot_active) {
		data->last_file_at = indigo_monotonic_time();
		if (data->file_count < PANASONIC_MAX_SHOT_FILES) {
			panasonic_file *file = data->files + data->file_count++;
			file->handle = handle;
			file->buffer = buffer;
			file->size = received;
			snprintf(file->name, sizeof(file->name), "%s", name);
			return;
		}
		INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' skipped, the capture already has %d files", name, PANASONIC_MAX_SHOT_FILES);
		free(buffer);
	} else if (buffer) {
		// not requested by an exposure, e.g. the shutter button on the body was pressed
		panasonic_deliver_image(device, buffer, received, name);
		panasonic_delete_file(device, handle);
	}
}

// After the first file a companion may follow. The files are complete when both a RAW and
// a JPEG are there, when as many arrived as the last capture with the same image quality
// brought, or when no more arrived for panasonic_companion_wait() seconds, or for
// PANASONIC_LATE_COMPANION_WAIT when that capture brought more.
static panasonic_shot_state panasonic_check_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	double now = indigo_monotonic_time();
	if (data->file_count > 0) {
		bool raw = false, jpeg = false;
		for (int i = 0; i < data->file_count; i++) {
			if (panasonic_is_jpeg(data->files[i].name)) {
				jpeg = true;
			} else {
				raw = true;
			}
		}
		bool learned = data->learned_files > 0 && data->learned_quality == data->shot_quality;
		// a companion the last capture brought is waited for as long as a late one is recognised
		double wait = learned && data->file_count < data->learned_files ? PANASONIC_LATE_COMPANION_WAIT : panasonic_companion_wait(raw);
		return (raw && jpeg) || (learned && data->file_count >= data->learned_files) || now - data->last_file_at >= wait ? panasonic_shot_ready : panasonic_shot_pending;
	}
	if (data->download_failed && now - data->last_file_at >= PANASONIC_COMPANION_WAIT) {
		indigo_send_message(device, ALERT_PROPERTY, "Failed to download the image from the camera");
		return panasonic_shot_failed;
	}
	if (now > PRIVATE_DATA->capture_deadline) {
		indigo_send_message(device, ALERT_PROPERTY, "No image arrived from the camera");
		return panasonic_shot_failed;
	}
	return panasonic_shot_pending;
}

static void panasonic_process_shot(indigo_device *device) {
	panasonic_private_data *data = PANASONIC_PRIVATE_DATA;
	panasonic_file *files = data->files;
	int count = data->file_count;
	int image = -1;
	bool jpeg = false, downloaded[PANASONIC_MAX_SHOT_FILES] = { false };
	for (int i = 0; i < count; i++) {
		// not with CCD_UPLOAD_MODE NONE
		downloaded[i] = files[i].buffer != NULL;
		if (panasonic_is_jpeg(files[i].name)) {
			jpeg = true;
		} else if (image < 0) {
			image = i;
		}
	}
	bool raw = image >= 0;
	if (!raw) {
		image = 0;
	}
	// the camera JPEG first, a FITS or XISF conversion of the RAW makes its own preview
	for (int i = 0; i < count; i++) {
		if (i == image) {
			continue;
		}
		if (files[i].buffer && panasonic_is_jpeg(files[i].name) && (CCD_PREVIEW_ENABLED_ITEM->sw.value || CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value)) {
			indigo_process_dslr_preview_image(device, files[i].buffer, files[i].size);
		} else {
			INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' skipped, '%s' is the image of this capture", files[i].name, files[image].name);
		}
		free(files[i].buffer);
		files[i].buffer = NULL;
	}
	if (files[image].buffer) {
		panasonic_deliver_image(device, files[image].buffer, files[image].size, files[image].name);
		files[image].buffer = NULL;
	}
	for (int i = 0; i < count; i++) {
		if (downloaded[i]) {
			panasonic_delete_file(device, files[i].handle);
		}
	}
	data->file_count = 0;
	// a capture that ended on panasonic_companion_wait() may have missed a late companion,
	// so it never lowers the count learned for its image quality
	if (data->learned_quality != data->shot_quality || count > data->learned_files) {
		data->learned_files = count;
	}
	data->learned_quality = data->shot_quality;
	data->late_raw = raw;
	data->late_jpeg = jpeg;
	data->late_until = raw && jpeg ? 0 : indigo_monotonic_time() + PANASONIC_LATE_COMPANION_WAIT;
	PRIVATE_DATA->image_added = true;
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
	PANASONIC_PRIVATE_DATA->written_properties |= 1u << (map - PANASONIC_PROPERTIES);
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
	if (result && PRIVATE_DATA->vendor_private_data) {
		PANASONIC_PRIVATE_DATA->shot_closed_at = indigo_monotonic_time();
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
			return false;
		}
		if (data->discard_files != 0 && indigo_monotonic_time() < data->discard_until) {
			// the camera rejects a new capture until it has saved the frame of the aborted one,
			// which with long shutter noise reduction includes a dark frame
			if (!data->discard_wait_reported) {
				data->discard_wait_reported = true;
				indigo_send_message(device, BUSY_PROPERTY, "Waiting for the camera to finish the aborted exposure");
			}
			return true;
		}
		// the poll can be two seconds behind the dials on the body, and the shutter speed
		// decides which arriving files belong to this capture
		bool fresh = panasonic_refresh(device, ptp_property_ExposureTime);
		panasonic_refresh(device, ptp_property_CompressionSetting);
		ptp_property *shutter = ptp_property_supported(device, ptp_property_ExposureTime);
		ptp_property *quality = ptp_property_supported(device, ptp_property_CompressionSetting);
		bool bulb = shutter && (uint32_t)shutter->value.sw.value == PANASONIC_SHUTTER_BULB;
		double exposure_time = 0;
		if (bulb) {
			if (CCD_EXPOSURE_ITEM->number.target <= 0) {
				indigo_send_message(device, ALERT_PROPERTY, "Shutter is set to Bulb, set the exposure time");
				return false;
			}
			exposure_time = CCD_EXPOSURE_ITEM->number.target;
		} else if (shutter && panasonic_is_vendor_property(device, ptp_property_ExposureTime)) {
			exposure_time = panasonic_shutter_seconds((uint32_t)shutter->value.sw.value);
		} else if (shutter) {
			// the standard encoding, in units of 0.1 ms
			exposure_time = (uint32_t)shutter->value.sw.value / 10000.0;
		}
		panasonic_begin_shot(device);
		data->shot_quality = quality ? quality->value.sw.value : -1;
		data->shot_started_at = indigo_monotonic_time();
		if (bulb) {
			if (!ptp_transaction_1_0(device, ptp_operation_panasonic_InitiateCapture, PANASONIC_BULB_START)) {
				panasonic_end_shot(device);
				return false;
			}
			PRIVATE_DATA->shutter_open = true;
		} else {
			// a stale shutter speed must not turn the image of this capture into a leftover
			data->shot_closed_at = indigo_monotonic_time() + (fresh ? exposure_time : 0);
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
			panasonic_end_shot(device);
			return false;
		}
		PRIVATE_DATA->capture_phase = 2;
	}
	if (PRIVATE_DATA->abort_capture) {
		if (PRIVATE_DATA->image_added) {
			panasonic_end_shot(device);
		} else {
			panasonic_abort_shot(device);
		}
		return false;
	}
	if (!PRIVATE_DATA->image_added) {
		switch (panasonic_check_shot(device)) {
			case panasonic_shot_pending:
				return true;
			case panasonic_shot_failed:
				panasonic_end_shot(device);
				return false;
			case panasonic_shot_ready:
				panasonic_process_shot(device);
				panasonic_end_shot(device);
				break;
		}
	}
	return ptp_capture_wait(device);
}

bool ptp_panasonic_check_dual_compression(indigo_device *device) {
	// ObjectAdded never reaches ptp_handle_event, RAW+JPEG pairs are sorted out per capture
	// in ptp_panasonic_exposure
	return false;
}
