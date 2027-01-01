// Copyright (C) 2016-2026 Rumen G. Bogdanovski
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

// This file generated from indigo_wheel_asi.driver

#pragma mark - Includes

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>

//+ include

#include <stdbool.h>
#include <EFW_filter.h>

//- include

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_wheel_driver.h>
#include <indigo/indigo_uni_io.h>
#include <indigo/indigo_usb_utils.h>

#include "indigo_wheel_asi.h"

#pragma mark - Common definitions

#define DRIVER_VERSION       0x03000013
#define DRIVER_NAME          "indigo_wheel_asi"
#define DRIVER_LABEL         "ZWO ASI Filter Wheel"
#define WHEEL_DEVICE_NAME    "%s"
#define MAX_DEVICES          5
#define PRIVATE_DATA         ((asi_private_data *)device->private_data)

//+ define

#define ASI_VENDOR_ID        0x03c3
#define NO_DEVICE            -1
#define ADVANCED_GROUP       "Advanced"
// An EFW turns between any two slots in a few seconds and calibrates in well under half a minute;
// these bound a position that stays unknown (-1) for good. The fake SDK test builds shorten them.
#ifndef EFW_MOVE_TIMEOUT
#define EFW_MOVE_TIMEOUT     30.0
#endif
#ifndef EFW_CALIBRATION_TIMEOUT
#define EFW_CALIBRATION_TIMEOUT 60.0
#endif

//- define

#pragma mark - Property definitions

#define X_CALIBRATE_PROPERTY           (PRIVATE_DATA->x_calibrate_property)
#define X_CALIBRATE_START_ITEM         (X_CALIBRATE_PROPERTY->items + 0)

#define X_CALIBRATE_PROPERTY_NAME      "X_CALIBRATE"
#define X_CALIBRATE_START_ITEM_NAME    "START"

#define X_CUSTOM_SUFFIX_PROPERTY       (PRIVATE_DATA->x_custom_suffix_property)
#define X_CUSTOM_SUFFIX_ITEM           (X_CUSTOM_SUFFIX_PROPERTY->items + 0)

#define X_CUSTOM_SUFFIX_PROPERTY_NAME  "X_CUSTOM_SUFFIX"
#define X_CUSTOM_SUFFIX_ITEM_NAME      "SUFFIX"

#pragma mark - Private data definition

typedef struct {
	libusb_device *usbdev;
	indigo_property *x_calibrate_property;
	indigo_property *x_custom_suffix_property;
	//+ data
	int dev_id;
	char model[64];
	char custom_suffix[9];
	int current_slot, target_slot;
	int slot_count;
	double move_deadline;
	//- data
} asi_private_data;

#pragma mark - Low level code

static indigo_queue *driver_queue = NULL;
static pthread_mutex_t driver_queue_mutex = PTHREAD_MUTEX_INITIALIZER;

//+ code

static int efw_products[100];
static int efw_id_count = 0;

static void split_device_name(const char *name, char *model, char *custom_suffix) {
	snprintf(model, 64, "%s", name);
	custom_suffix[0] = 0;
	char *suffix = strrchr(model, '#');
	if (suffix == NULL) {
		return;
	}
	*suffix++ = 0;
	size_t length = strlen(model);
	while (length > 0 && model[length - 1] == ' ') {
		model[--length] = 0;
	}
	strncpy(custom_suffix, suffix, 8);
	custom_suffix[8] = 0;
}

static bool asi_open(indigo_device *device) {
	int res = EFWOpen(PRIVATE_DATA->dev_id);
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWOpen(%d) = %d", PRIVATE_DATA->dev_id, res);
	return res == EFW_SUCCESS;
}

static void asi_close(indigo_device *device) {
	if (PRIVATE_DATA->dev_id >= 0 && PRIVATE_DATA->dev_id < EFW_ID_MAX) {
		int res = EFWClose(PRIVATE_DATA->dev_id);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWClose(%d) = %d", PRIVATE_DATA->dev_id, res);
	}
}

//- code

//+ wheel.code

static void wheel_move_finalizer(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	int pos = -1;
	int res = EFWGetPosition(PRIVATE_DATA->dev_id, &pos);
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWGetPosition(%d, -> %d) = %d", PRIVATE_DATA->dev_id, pos, res);
	if (res != EFW_SUCCESS) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_ALERT_STATE;
	} else if (pos == -1 && indigo_monotonic_time() < PRIVATE_DATA->move_deadline) {
		indigo_execute_handler_in(device, 0.5, wheel_move_finalizer);
	} else if (pos == -1) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, "Filter wheel did not report a position in %.0f s", EFW_MOVE_TIMEOUT);
		return;
	} else {
		PRIVATE_DATA->current_slot = pos + 1;
		WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->current_slot;
		WHEEL_SLOT_PROPERTY->state = PRIVATE_DATA->target_slot == 0 || PRIVATE_DATA->current_slot == PRIVATE_DATA->target_slot ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
}

static void wheel_calibrate_finalizer(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	int pos = 0;
	int res = EFWGetPosition(PRIVATE_DATA->dev_id, &pos);
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWGetPosition(%d, -> %d) = %d", PRIVATE_DATA->dev_id, pos, res);
	if (res != EFW_SUCCESS) {
		WHEEL_SLOT_PROPERTY->state = X_CALIBRATE_PROPERTY->state = INDIGO_ALERT_STATE;
		X_CALIBRATE_START_ITEM->sw.value = false;
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
		indigo_update_property(device, X_CALIBRATE_PROPERTY, "Failed to read calibration status");
		return;
	}
	if (pos == -1 && indigo_monotonic_time() < PRIVATE_DATA->move_deadline) {
		indigo_execute_handler_in(device, 1, wheel_calibrate_finalizer);
		return;
	}
	if (pos == -1) {
		WHEEL_SLOT_PROPERTY->state = X_CALIBRATE_PROPERTY->state = INDIGO_ALERT_STATE;
		X_CALIBRATE_START_ITEM->sw.value = false;
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
		indigo_update_property(device, X_CALIBRATE_PROPERTY, "Calibration did not finish in %.0f s", EFW_CALIBRATION_TIMEOUT);
		return;
	}
	WHEEL_SLOT_ITEM->number.value =
	WHEEL_SLOT_ITEM->number.target =
	PRIVATE_DATA->current_slot =
	PRIVATE_DATA->target_slot = ++pos;
	WHEEL_SLOT_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
	X_CALIBRATE_START_ITEM->sw.value = false;
	X_CALIBRATE_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, X_CALIBRATE_PROPERTY, "Calibration finished");
}

//- wheel.code

#pragma mark - High level code (wheel)

static void wheel_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		connection_result = asi_open(device);
		if (connection_result) {
			//+ wheel.on_connect
			EFW_INFO info = { 0 };
			int res = EFWGetProperty(PRIVATE_DATA->dev_id, &info);
			if (res != EFW_SUCCESS || info.slotNum <= 0 || info.slotNum > WHEEL_SLOT_NAME_PROPERTY->allocated_count || info.slotNum > WHEEL_SLOT_OFFSET_PROPERTY->allocated_count) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "EFWGetProperty(%d) = %d, slots = %d", PRIVATE_DATA->dev_id, res, info.slotNum);
				connection_result = false;
			}
			int pos = -1;
			if (connection_result) {
				res = EFWGetPosition(PRIVATE_DATA->dev_id, &pos);
				if (res != EFW_SUCCESS) {
					INDIGO_DRIVER_ERROR(DRIVER_NAME, "EFWGetPosition(%d) = %d", PRIVATE_DATA->dev_id, res);
					connection_result = false;
				}
			}
			if (connection_result) {
				WHEEL_SLOT_ITEM->number.max = WHEEL_SLOT_NAME_PROPERTY->count = WHEEL_SLOT_OFFSET_PROPERTY->count = PRIVATE_DATA->slot_count = info.slotNum;
				INDIGO_COPY_VALUE(INFO_DEVICE_MODEL_ITEM->text.value, PRIVATE_DATA->model);
				INDIGO_COPY_VALUE(X_CUSTOM_SUFFIX_ITEM->text.value, PRIVATE_DATA->custom_suffix);
				X_CALIBRATE_START_ITEM->sw.value = false;
				X_CALIBRATE_PROPERTY->state = INDIGO_OK_STATE;
				if (pos == -1) {
					PRIVATE_DATA->target_slot = 0;
					PRIVATE_DATA->move_deadline = indigo_monotonic_time() + EFW_MOVE_TIMEOUT;
					WHEEL_SLOT_PROPERTY->state = INDIGO_BUSY_STATE;
					indigo_execute_handler_in(device, 0.5, wheel_move_finalizer);
				} else {
					PRIVATE_DATA->current_slot = PRIVATE_DATA->target_slot = pos + 1;
					WHEEL_SLOT_ITEM->number.value = WHEEL_SLOT_ITEM->number.target = PRIVATE_DATA->current_slot;
					WHEEL_SLOT_PROPERTY->state = INDIGO_OK_STATE;
				}
			} else {
				asi_close(device);
			}
			//- wheel.on_connect
		}
		if (connection_result) {
			indigo_define_property(device, X_CALIBRATE_PROPERTY, NULL);
			indigo_define_property(device, X_CUSTOM_SUFFIX_PROPERTY, NULL);
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s", device->name);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s", device->name);
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		//+ wheel.on_disconnect
		X_CALIBRATE_START_ITEM->sw.value = false;
		X_CALIBRATE_PROPERTY->state = INDIGO_OK_STATE;
		//- wheel.on_disconnect
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			WHEEL_SLOT_PROPERTY,
			X_CALIBRATE_PROPERTY,
			X_CUSTOM_SUFFIX_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		indigo_delete_property(device, X_CALIBRATE_PROPERTY, NULL);
		indigo_delete_property(device, X_CUSTOM_SUFFIX_PROPERTY, NULL);
		asi_close(device);
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_wheel_change_property(device, NULL, CONNECTION_PROPERTY);
}

static void wheel_slot_handler(indigo_device *device) {
	//+ wheel.WHEEL_SLOT.on_change
	if (WHEEL_SLOT_ITEM->number.value < 1 || WHEEL_SLOT_ITEM->number.value > WHEEL_SLOT_ITEM->number.max) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
	} else if (WHEEL_SLOT_ITEM->number.value == PRIVATE_DATA->current_slot) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
	} else {
		PRIVATE_DATA->target_slot = (int)WHEEL_SLOT_ITEM->number.value;
		WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->current_slot;
		int res = EFWSetPosition(PRIVATE_DATA->dev_id, PRIVATE_DATA->target_slot - 1);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWSetPosition(%d, %d) = %d", PRIVATE_DATA->dev_id, PRIVATE_DATA->target_slot - 1, res);
		if (res != EFW_SUCCESS) {
			WHEEL_SLOT_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
		} else {
			PRIVATE_DATA->move_deadline = indigo_monotonic_time() + EFW_MOVE_TIMEOUT;
			indigo_execute_handler_in(device, 0.5, wheel_move_finalizer);
		}
	}
	//- wheel.WHEEL_SLOT.on_change
}

static void wheel_x_calibrate_handler(indigo_device *device) {
	//+ wheel.X_CALIBRATE.on_change
	if (!X_CALIBRATE_START_ITEM->sw.value) {
		X_CALIBRATE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, X_CALIBRATE_PROPERTY, NULL);
		return;
	}
	if (WHEEL_SLOT_PROPERTY->state == INDIGO_BUSY_STATE) {
		X_CALIBRATE_START_ITEM->sw.value = false;
		X_CALIBRATE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, X_CALIBRATE_PROPERTY, "Wheel is busy");
		return;
	}
	if (X_CALIBRATE_START_ITEM->sw.value) {
		indigo_send_message(device, X_CALIBRATE_PROPERTY, "Calibration started");
		WHEEL_SLOT_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
		int res = EFWCalibrate(PRIVATE_DATA->dev_id);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWCalibrate(%d) = %d", PRIVATE_DATA->dev_id, res);
		if (res == EFW_SUCCESS) {
			PRIVATE_DATA->move_deadline = indigo_monotonic_time() + EFW_CALIBRATION_TIMEOUT;
			indigo_execute_handler_in(device, 1, wheel_calibrate_finalizer);
		} else {
			WHEEL_SLOT_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
			X_CALIBRATE_START_ITEM->sw.value = false;
			X_CALIBRATE_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, X_CALIBRATE_PROPERTY, "Calibration failed");
		}
	}
	//- wheel.X_CALIBRATE.on_change
}

static void wheel_x_custom_suffix_handler(indigo_device *device) {
	X_CUSTOM_SUFFIX_PROPERTY->state = INDIGO_OK_STATE;
	//+ wheel.X_CUSTOM_SUFFIX.on_change
	if (strlen(X_CUSTOM_SUFFIX_ITEM->text.value) > 8) {
		X_CUSTOM_SUFFIX_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, X_CUSTOM_SUFFIX_PROPERTY, "Custom suffix too long");
		return;
	}
	EFW_ID efw_id = {0};
	memcpy(efw_id.id, X_CUSTOM_SUFFIX_ITEM->text.value, 8);
	int res = EFWSetID(PRIVATE_DATA->dev_id, efw_id);
	if (res) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "EFWSetID(%d, \"%s\") = %d", PRIVATE_DATA->dev_id, X_CUSTOM_SUFFIX_ITEM->text.value, res);
		X_CUSTOM_SUFFIX_PROPERTY->state = INDIGO_ALERT_STATE;
		INDIGO_COPY_VALUE(X_CUSTOM_SUFFIX_ITEM->text.value, PRIVATE_DATA->custom_suffix);
		if (res == EFW_ERROR_NOT_SUPPORTED) {
			indigo_update_property(device, X_CUSTOM_SUFFIX_PROPERTY, "Custom suffix is not supported by this filter wheel firmware");
		} else {
			indigo_update_property(device, X_CUSTOM_SUFFIX_PROPERTY, NULL);
		}
		return;
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWSetID(%d, \"%s\") = %d", PRIVATE_DATA->dev_id, X_CUSTOM_SUFFIX_ITEM->text.value, res);
	memset(PRIVATE_DATA->custom_suffix, 0, sizeof(PRIVATE_DATA->custom_suffix));
	strncpy(PRIVATE_DATA->custom_suffix, X_CUSTOM_SUFFIX_ITEM->text.value, sizeof(PRIVATE_DATA->custom_suffix) - 1);
	X_CUSTOM_SUFFIX_PROPERTY->state = INDIGO_OK_STATE;
	if (strlen(X_CUSTOM_SUFFIX_ITEM->text.value) > 0) {
		indigo_send_message(device, X_CUSTOM_SUFFIX_PROPERTY, "Filter wheel name suffix '#%s' will be used on replug", X_CUSTOM_SUFFIX_ITEM->text.value);
	} else {
		indigo_send_message(device, X_CUSTOM_SUFFIX_PROPERTY, "Filter wheel name suffix cleared, will be used on replug");
	}
	//- wheel.X_CUSTOM_SUFFIX.on_change
	indigo_update_property(device, X_CUSTOM_SUFFIX_PROPERTY, NULL);
}

#pragma mark - Device API (wheel)

static indigo_result wheel_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result wheel_attach(indigo_device *device) {
	if (indigo_wheel_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		//+ wheel.on_attach
		INFO_PROPERTY->count = 6;
		const char *sdk_version = EFWGetSDKVersion();
		INDIGO_COPY_VALUE(INFO_DEVICE_FW_REVISION_ITEM->text.value, sdk_version);
		INDIGO_COPY_VALUE(INFO_DEVICE_MODEL_ITEM->text.value, PRIVATE_DATA->model);
		INDIGO_COPY_VALUE(INFO_DEVICE_FW_REVISION_ITEM->label, "SDK version");
		//- wheel.on_attach
		WHEEL_SLOT_PROPERTY->hidden = false;
		X_CALIBRATE_PROPERTY = indigo_init_switch_property(NULL, device->name, X_CALIBRATE_PROPERTY_NAME, ADVANCED_GROUP, "Calibrate filter wheel", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 1);
		if (X_CALIBRATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(X_CALIBRATE_START_ITEM, X_CALIBRATE_START_ITEM_NAME, "Start", false);
		X_CUSTOM_SUFFIX_PROPERTY = indigo_init_text_property(NULL, device->name, X_CUSTOM_SUFFIX_PROPERTY_NAME, WHEEL_ADVANCED_GROUP, "Device name custom suffix", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (X_CUSTOM_SUFFIX_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(X_CUSTOM_SUFFIX_ITEM, X_CUSTOM_SUFFIX_ITEM_NAME, "Suffix", "%s", PRIVATE_DATA->custom_suffix);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return wheel_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result wheel_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(X_CALIBRATE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(X_CUSTOM_SUFFIX_PROPERTY);
	}
	return indigo_wheel_enumerate_properties(device, client, property);
}

static indigo_result wheel_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		INDIGO_PROCESS_QUEUED_CONNECT(driver_queue, &driver_queue_mutex, wheel_connection_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(WHEEL_SLOT_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(WHEEL_SLOT_PROPERTY, wheel_slot_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(X_CALIBRATE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(X_CALIBRATE_PROPERTY, wheel_x_calibrate_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(X_CUSTOM_SUFFIX_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(X_CUSTOM_SUFFIX_PROPERTY, wheel_x_custom_suffix_handler);
		return INDIGO_OK;
	}
	return indigo_wheel_change_property(device, client, property);
}

static indigo_result wheel_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		wheel_connection_handler(device);
	}
	indigo_release_property(X_CALIBRATE_PROPERTY);
	indigo_release_property(X_CUSTOM_SUFFIX_PROPERTY);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_wheel_detach(device);
}

#pragma mark - Device templates

static indigo_device wheel_template = INDIGO_DEVICE_INITIALIZER(WHEEL_DEVICE_NAME, wheel_attach, wheel_enumerate_properties, wheel_change_property, NULL, wheel_detach);

#pragma mark - Hot-plug code

static indigo_device *devices[MAX_DEVICES];

static indigo_result verify_devices_disconnected(void) {
	for (int i = 0; i < MAX_DEVICES; i++) {
		VERIFY_NOT_CONNECTED(devices[i]);
	}
	return INDIGO_OK;
}

static void process_plug_event_handler(indigo_device *device, void *data) {
	indigo_set_handler_max_run_time(1);
	libusb_device *dev = (libusb_device *)data;
	bool dev_ref_transferred = false;
	asi_private_data *private_data = NULL;
	bool plug_result = true;
	char name[INDIGO_NAME_SIZE] = DRIVER_LABEL;
	private_data = (asi_private_data *)indigo_safe_malloc(sizeof(asi_private_data));
	private_data->usbdev = dev;
	struct libusb_device_descriptor descriptor;
	if (!(libusb_get_device_descriptor(dev, &descriptor) == LIBUSB_SUCCESS && descriptor.idVendor == ASI_VENDOR_ID)) {
		plug_result = false;
	}
	if (plug_result) {
		//+ sdk.plug
		plug_result = false;
		for (int i = 0; i < efw_id_count; i++) {
			if (efw_products[i] == descriptor.idProduct) {
				plug_result = true;
				break;
			}
		}
		if (plug_result) {
			plug_result = false;
			private_data->dev_id = NO_DEVICE;
			int count = EFWGetNum();
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWGetNum() = %d", count);
			for (int index = 0; index < count; index++) {
				int id = NO_DEVICE;
				int res = EFWGetID(index, &id);
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWGetID(%d, -> %d) = %d", index, id, res);
				if (res != EFW_SUCCESS || id < 0 || id >= EFW_ID_MAX) {
					continue;
				}
				bool attached = false;
				for (int slot = 0; slot < MAX_DEVICES; slot++) {
					if (devices[slot] != NULL && ((asi_private_data *)devices[slot]->private_data)->dev_id == id) {
						attached = true;
						break;
					}
				}
				if (attached) {
					continue;
				}
				res = EFWOpen(id);
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWOpen(%d) = %d", id, res);
				if (res != EFW_SUCCESS) {
					continue;
				}
				EFW_INFO info = { 0 };
				res = EFWGetProperty(id, &info);
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWGetProperty(%d) = %d", id, res);
				EFWClose(id);
				if (res == EFW_SUCCESS) {
					private_data->dev_id = id;
					split_device_name(info.Name, private_data->model, private_data->custom_suffix);
					snprintf(name, INDIGO_NAME_SIZE, "%s", info.Name);
					plug_result = true;
					break;
				}
			}
		}
		//- sdk.plug
	}
	if (plug_result) {
		indigo_device *wheel = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &wheel_template);
		wheel->private_data = private_data;
		snprintf(wheel->name, INDIGO_NAME_SIZE, "%s", name);
		bool wheel_attached = false;
		for (int j = 0; j < MAX_DEVICES; j++) {
			if (devices[j] == NULL) {
				devices[j] = wheel;
				if (indigo_attach_device(wheel) == INDIGO_OK) {
					dev_ref_transferred = true;
					wheel_attached = true;
				} else {
					devices[j] = NULL;
				}
				break;
			}
		}
		if (!wheel_attached) {
			indigo_safe_free(wheel);
		}
	}
	if (!dev_ref_transferred) {
		indigo_safe_free(private_data);
		libusb_unref_device(dev);
	}
}

static void process_unplug_event_handler(indigo_device *device, void *data) {
	libusb_device *dev = (libusb_device *)data;
	asi_private_data *private_data = NULL;
	for (int j = MAX_DEVICES - 1; j >= 0; j--) {
		if (devices[j] != NULL) {
			indigo_device *device = devices[j];
			if (PRIVATE_DATA->usbdev == dev) {
				private_data = PRIVATE_DATA;
				indigo_detach_device(device);
				indigo_safe_free(device);
				devices[j] = NULL;
			}
		}
	}
	if (private_data != NULL) {
		libusb_unref_device(dev);
		indigo_safe_free(private_data);
	}
	libusb_unref_device(dev);
}

static int hotplug_callback(libusb_context *ctx, libusb_device *dev, libusb_hotplug_event event, void *user_data) {
	switch (event) {
		case LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED: {
			dev = libusb_ref_device(dev);
			indigo_queue_add_with_data(driver_queue, NULL, INDIGO_TASK_PRIORITY_NORMAL, 0, process_plug_event_handler, dev, &driver_queue_mutex);
			break;
		}
		case LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT: {
			dev = libusb_ref_device(dev);
			indigo_queue_add_with_data(driver_queue, NULL, INDIGO_TASK_PRIORITY_NORMAL, 0, process_unplug_event_handler, dev, &driver_queue_mutex);
			break;
		}
		default:
			break;
	}
	return 0;
}

static libusb_hotplug_callback_handle callback_handle;

#pragma mark - Main code

indigo_result indigo_wheel_asi(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

	SET_DRIVER_INFO(info, DRIVER_LABEL, __FUNCTION__, DRIVER_VERSION, true, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch (action) {
		case INDIGO_DRIVER_INIT: {
			last_action = action;
			//+ on_init
			const char *sdk_version = EFWGetSDKVersion();
			INDIGO_DRIVER_LOG(DRIVER_NAME, "EFW SDK v. %s", sdk_version);
			efw_id_count = EFWGetProductIDs(efw_products);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "EFWGetProductIDs(-> [ %d, %d, ... ]) = %d", efw_products[0], efw_products[1], efw_id_count);
			if (efw_id_count <= 0) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "Can not get the list of supported IDs.");
				return INDIGO_FAILED;
			}
			//- on_init
			for (int i = 0; i < MAX_DEVICES; i++) {
				devices[i] = NULL;
			}
			driver_queue = indigo_queue_create(NULL);
			if (driver_queue == NULL) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to create driver queue");
				last_action = INDIGO_DRIVER_SHUTDOWN;
				return INDIGO_FAILED;
			}
			indigo_queue_set_name(driver_queue, "Queue " DRIVER_LABEL);
			indigo_start_usb_event_handler();
			int rc = libusb_hotplug_register_callback(NULL, (libusb_hotplug_event)(LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED | LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT), LIBUSB_HOTPLUG_ENUMERATE, ASI_VENDOR_ID, LIBUSB_HOTPLUG_MATCH_ANY, LIBUSB_HOTPLUG_MATCH_ANY, hotplug_callback, NULL, &callback_handle);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "libusb_hotplug_register_callback ->  %s", rc < 0 ? libusb_error_name(rc) : "OK");
			if (rc < 0) {
				indigo_queue_delete(&driver_queue);
				last_action = INDIGO_DRIVER_SHUTDOWN;
				return INDIGO_FAILED;
			}
			break;

		}
		case INDIGO_DRIVER_SHUTDOWN: {
			pthread_mutex_lock(&driver_queue_mutex);
			indigo_result shutdown_result = verify_devices_disconnected();
			pthread_mutex_unlock(&driver_queue_mutex);
			if (shutdown_result != INDIGO_OK) {
				return shutdown_result;
			}
			last_action = action;
			libusb_hotplug_deregister_callback(NULL, callback_handle);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "libusb_hotplug_deregister_callback");
			indigo_queue_drain(driver_queue);
			for (int i = 0; i < MAX_DEVICES; i++) {
				if (devices[i] != NULL) {
					indigo_device *device = devices[i];
					process_unplug_event_handler(NULL, libusb_ref_device(PRIVATE_DATA->usbdev));
				}
			}
			indigo_queue_delete(&driver_queue);
			break;

		}
		case INDIGO_DRIVER_INFO:
			break;
	}

	return INDIGO_OK;
}
