// Copyright (c) 2019-2026 CloudMakers, s. r. o.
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

/** INDIGO PTP DSLR driver
 \file indigo_ccd_ptp.c
 */

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <assert.h>
#include <stdarg.h>
#include <pthread.h>

#include <indigo/indigo_usb_utils.h>

#include "indigo_ptp.h"
#include "indigo_ptp_canon.h"
#include "indigo_ptp_nikon.h"
#include "indigo_ptp_sony.h"
#include "indigo_ptp_fuji.h"
#include "indigo_ptp_olympus.h"
#include "indigo_ptp_panasonic.h"
#include "indigo_ccd_ptp.h"

#define MAX_DEVICES    	4

#define CANON_VID	0x04a9
#define NIKON_VID	0x04B0
#define SONY_VID	0x054c
#define FUJI_VID  0x04cb
#define OLYMPUS_VID	0x07b4
#define OM_SYSTEM_VID	0x33a2
#define PANASONIC_VID	0x04da

static indigo_device *devices[MAX_DEVICES];

#include "ptp_camera_model.h"


static void exposure_finalizer(indigo_device *device);
static void exposure_complete(indigo_device *device, bool result);
static void streaming_complete(indigo_device *device, bool result);
static void streaming_stop_finalizer(indigo_device *device);
static void streaming_finalizer(indigo_device *device);
static void focus_finalizer(indigo_device *device);

static indigo_result ccd_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result ccd_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_ccd_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		// --------------------------------------------------------------------------------
		// Model, firmware and serial number come from DeviceInfo when the camera connects.
		INFO_PROPERTY->count = 8;
		CCD_MODE_PROPERTY->hidden = true;
		CCD_STREAMING_PROPERTY->hidden = PRIVATE_DATA->liveview == NULL;
		CCD_FRAME_PROPERTY->perm = INDIGO_RO_PERM;
		CCD_FRAME_WIDTH_ITEM->number.value = PRIVATE_DATA->model.width;
		CCD_FRAME_HEIGHT_ITEM->number.value = PRIVATE_DATA->model.height;
		CCD_FRAME_BITS_PER_PIXEL_ITEM->number.value = 16;
		CCD_INFO_WIDTH_ITEM->number.value = PRIVATE_DATA->model.width;
		CCD_INFO_HEIGHT_ITEM->number.value = PRIVATE_DATA->model.height;
		CCD_INFO_PIXEL_WIDTH_ITEM->number.value = CCD_INFO_PIXEL_HEIGHT_ITEM->number.value =  CCD_INFO_PIXEL_SIZE_ITEM->number.value = PRIVATE_DATA->model.pixel_size;
		CCD_INFO_BITS_PER_PIXEL_ITEM->number.value = 16;
		CCD_JPEG_SETTINGS_PROPERTY->hidden = true;
		if (PRIVATE_DATA->vendor == NIKON_VID || PRIVATE_DATA->vendor == CANON_VID) {
			CCD_UPLOAD_MODE_PROPERTY->count = 4; // enable NONE item
		}
		// -------------------------------------------------------------------------------- CCD_IMAGE_FORMAT
		CCD_IMAGE_FORMAT_PROPERTY = indigo_resize_property(CCD_IMAGE_FORMAT_PROPERTY, 5);
		indigo_init_switch_item(CCD_IMAGE_FORMAT_FITS_ITEM, CCD_IMAGE_FORMAT_FITS_ITEM_NAME, "FITS format", false);
		indigo_init_switch_item(CCD_IMAGE_FORMAT_XISF_ITEM, CCD_IMAGE_FORMAT_XISF_ITEM_NAME, "XISF format", false);
		indigo_init_switch_item(CCD_IMAGE_FORMAT_RAW_ITEM, CCD_IMAGE_FORMAT_RAW_ITEM_NAME, "Raw data", false);
		indigo_init_switch_item(CCD_IMAGE_FORMAT_NATIVE_ITEM, CCD_IMAGE_FORMAT_NATIVE_ITEM_NAME, "Native", true);
		indigo_init_switch_item(CCD_IMAGE_FORMAT_NATIVE_AVI_ITEM, CCD_IMAGE_FORMAT_NATIVE_AVI_ITEM_NAME, "Native + AVI", false);
		// -------------------------------------------------------------------------------- DSLR_DELETE_IMAGE
		DSLR_DELETE_IMAGE_PROPERTY = indigo_init_switch_property(NULL, device->name, DSLR_DELETE_IMAGE_PROPERTY_NAME, "DSLR", "Delete downloaded image", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (DSLR_DELETE_IMAGE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(DSLR_DELETE_IMAGE_ON_ITEM, DSLR_DELETE_IMAGE_ON_ITEM_NAME, "On", true);
		indigo_init_switch_item(DSLR_DELETE_IMAGE_OFF_ITEM, DSLR_DELETE_IMAGE_OFF_ITEM_NAME, "Off", false);
		// -------------------------------------------------------------------------------- DSLR_MIRROR_LOCKUP
		DSLR_MIRROR_LOCKUP_PROPERTY = indigo_init_switch_property(NULL, device->name, DSLR_MIRROR_LOCKUP_PROPERTY_NAME, "DSLR", "Use mirror lockup", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (DSLR_MIRROR_LOCKUP_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(DSLR_MIRROR_LOCKUP_LOCK_ITEM, DSLR_MIRROR_LOCKUP_LOCK_ITEM_NAME, "On", false);
		indigo_init_switch_item(DSLR_MIRROR_LOCKUP_UNLOCK_ITEM, DSLR_MIRROR_LOCKUP_UNLOCK_ITEM_NAME, "Off", true);
		// -------------------------------------------------------------------------------- DSLR_ZOOM_PREVIEW
		DSLR_ZOOM_PREVIEW_PROPERTY = indigo_init_switch_property(NULL, device->name, DSLR_ZOOM_PREVIEW_PROPERTY_NAME, "DSLR", "Zoom preview", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (DSLR_ZOOM_PREVIEW_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		DSLR_ZOOM_PREVIEW_PROPERTY->hidden = PRIVATE_DATA->zoom == NULL;
		indigo_init_switch_item(DSLR_ZOOM_PREVIEW_ON_ITEM, DSLR_ZOOM_PREVIEW_ON_ITEM_NAME, "On", false);
		indigo_init_switch_item(DSLR_ZOOM_PREVIEW_OFF_ITEM, DSLR_ZOOM_PREVIEW_OFF_ITEM_NAME, "Off", true);
		// -------------------------------------------------------------------------------- DSLR_LOCK
		DSLR_LOCK_PROPERTY = indigo_init_switch_property(NULL, device->name, DSLR_LOCK_PROPERTY_NAME, "DSLR", "Lock camera GUI", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (DSLR_LOCK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		DSLR_LOCK_PROPERTY->hidden = PRIVATE_DATA->lock == NULL;
		indigo_init_switch_item(DSLR_LOCK_ITEM, DSLR_LOCK_ITEM_NAME, "On", false);
		indigo_init_switch_item(DSLR_UNLOCK_ITEM, DSLR_UNLOCK_ITEM_NAME, "Off", true);
		// -------------------------------------------------------------------------------- DSLR_AF
		DSLR_AF_PROPERTY = indigo_init_switch_property(NULL, device->name, DSLR_AF_PROPERTY_NAME, "DSLR", "Autofocus", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (DSLR_AF_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		DSLR_AF_PROPERTY->hidden = PRIVATE_DATA->af == NULL;
		indigo_init_switch_item(DSLR_AF_ITEM, DSLR_AF_ITEM_NAME, "Start autofocus", false);
		// -------------------------------------------------------------------------------- DSLR_SET_HOST_TIME
		DSLR_SET_HOST_TIME_PROPERTY = indigo_init_switch_property(NULL, device->name, DSLR_SET_HOST_TIME_PROPERTY_NAME, "DSLR", "Set host time", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (DSLR_SET_HOST_TIME_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		DSLR_SET_HOST_TIME_PROPERTY->hidden = PRIVATE_DATA->set_host_time == NULL;
		indigo_init_switch_item(DSLR_SET_HOST_TIME_ITEM, DSLR_SET_HOST_TIME_ITEM_NAME, "Set host time", false);
		// --------------------------------------------------------------------------------
		PRIVATE_DATA->transaction_id = 0;
		pthread_mutex_init(&PRIVATE_DATA->usb_mutex, NULL);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return ccd_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result ccd_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(DSLR_DELETE_IMAGE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(DSLR_MIRROR_LOCKUP_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(DSLR_ZOOM_PREVIEW_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(DSLR_LOCK_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(DSLR_AF_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(DSLR_SET_HOST_TIME_PROPERTY);
		for (int i = 0; i < PTP_MAX_ELEMENTS && PRIVATE_DATA->info_properties_supported[i]; i++) {
			if (indigo_property_match(PRIVATE_DATA->properties[i].property, property)) {
				indigo_define_property(device, PRIVATE_DATA->properties[i].property, NULL);
			}
		}
	}
	return indigo_ccd_enumerate_properties(device, client, property);
}

static void release_camera_properties(indigo_device *device) {
	indigo_delete_property(device, DSLR_DELETE_IMAGE_PROPERTY, NULL);
	indigo_delete_property(device, DSLR_MIRROR_LOCKUP_PROPERTY, NULL);
	indigo_delete_property(device, DSLR_ZOOM_PREVIEW_PROPERTY, NULL);
	indigo_delete_property(device, DSLR_LOCK_PROPERTY, NULL);
	indigo_delete_property(device, DSLR_AF_PROPERTY, NULL);
	indigo_delete_property(device, DSLR_SET_HOST_TIME_PROPERTY, NULL);
	for (int i = 0; i < PTP_MAX_ELEMENTS; i++) {
		if (PRIVATE_DATA->properties[i].property) {
			indigo_delete_property(device, PRIVATE_DATA->properties[i].property, NULL);
			indigo_release_property(PRIVATE_DATA->properties[i].property);
		}
		indigo_release_property(PRIVATE_DATA->pending_properties[i]);
		PRIVATE_DATA->pending_properties[i] = NULL;
	}
	memset(PRIVATE_DATA->properties, 0, sizeof(PRIVATE_DATA->properties));
	if (PRIVATE_DATA->release_vendor_data) {
		PRIVATE_DATA->release_vendor_data(device);
	}
	free(PRIVATE_DATA->vendor_private_data);
	PRIVATE_DATA->vendor_private_data = NULL;
	PRIVATE_DATA->shutter_open = false;
	PRIVATE_DATA->stream_started = false;
	PRIVATE_DATA->focus_temporary_lv = false;
	PRIVATE_DATA->af_pending = false;
	PRIVATE_DATA->capture_ui_locked = false;
}

#ifndef USE_ICA_TRANSPORT
static void close_session(indigo_device *device) {
	ptp_transaction_0_0(device, ptp_operation_CloseSession);
	PRIVATE_DATA->closed_at = indigo_monotonic_time();
}

static bool open_session(indigo_device *device) {
	// ILCE-7RM4 reopened within milliseconds of CloseSession may answer DeviceBusy for the whole session.
	double reopen_wait = PRIVATE_DATA->closed_at + PTP_SONY_REOPEN_DELAY - indigo_monotonic_time();
	if (PRIVATE_DATA->vendor == SONY_VID && PRIVATE_DATA->closed_at > 0 && reopen_wait > 0) {
		indigo_usleep((unsigned)(reopen_wait * 1000000));
	}
	return ptp_transaction_1_0(device, ptp_operation_OpenSession, 1);
}
#endif

static void handle_connection(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool opened = ptp_open(device);
		bool result = opened;
		PRIVATE_DATA->session_active = opened;
		if (result) {
			PRIVATE_DATA->transaction_id = 0;
			PRIVATE_DATA->session_id = 0;
#ifndef USE_ICA_TRANSPORT
			result = open_session(device);
			if (!result && PRIVATE_DATA->last_error == ptp_response_SessionAlreadyOpen) {
				close_session(device);
				result = open_session(device);
			}
#endif
			PRIVATE_DATA->connected_at = indigo_monotonic_time();
			result = result && PRIVATE_DATA->initialise(device);
		}
		if (result && PRIVATE_DATA->focuser) {
			PRIVATE_DATA->focuser_attached = indigo_attach_device(PRIVATE_DATA->focuser) == INDIGO_OK;
			result = PRIVATE_DATA->focuser_attached;
		}
		if (result) {
			indigo_define_property(device, DSLR_DELETE_IMAGE_PROPERTY, NULL);
			indigo_define_property(device, DSLR_MIRROR_LOCKUP_PROPERTY, NULL);
			indigo_define_property(device, DSLR_ZOOM_PREVIEW_PROPERTY, NULL);
			indigo_define_property(device, DSLR_LOCK_PROPERTY, NULL);
			indigo_define_property(device, DSLR_AF_PROPERTY, NULL);
			indigo_define_property(device, DSLR_SET_HOST_TIME_PROPERTY, NULL);
			for (int i = 0; i < PTP_MAX_ELEMENTS && PRIVATE_DATA->info_properties_supported[i]; i++) {
				if (PRIVATE_DATA->properties[i].property) {
					indigo_define_property(device, PRIVATE_DATA->properties[i].property, NULL);
				}
			}
			INDIGO_COPY_VALUE(INFO_DEVICE_MODEL_ITEM->text.value, *PRIVATE_DATA->info_model ? PRIVATE_DATA->info_model : device->name);
			INDIGO_COPY_VALUE(INFO_DEVICE_FW_REVISION_ITEM->text.value, *PRIVATE_DATA->info_device_version ? PRIVATE_DATA->info_device_version : "N/A");
			INDIGO_COPY_VALUE(INFO_DEVICE_SERIAL_NUM_ITEM->text.value, *PRIVATE_DATA->info_serial_number ? PRIVATE_DATA->info_serial_number : "N/A");
			indigo_update_property(device, INFO_PROPERTY, NULL);
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			indigo_cancel_pending_handlers(device);
			if (opened) {
				ptp_close(device);
				PRIVATE_DATA->session_active = false;
			}
			release_camera_properties(device);
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else {
		PRIVATE_DATA->abort_capture = true;
		indigo_cancel_pending_handlers(device);
		if (CCD_EXPOSURE_PROPERTY->state == INDIGO_BUSY_STATE) {
			exposure_complete(device, false);
		}
		if (CCD_STREAMING_PROPERTY->state == INDIGO_BUSY_STATE) {
			streaming_complete(device, false);
		}
		if (PRIVATE_DATA->capture_stop && (PRIVATE_DATA->shutter_open || PRIVATE_DATA->vendor == FUJI_VID)) {
			PRIVATE_DATA->capture_stop(device);
		}
		if (PRIVATE_DATA->stream_started && PRIVATE_DATA->liveview_stop) {
			PRIVATE_DATA->liveview_stop(device);
		}
		if (PRIVATE_DATA->vendor == SONY_VID && PRIVATE_DATA->af_pending) {
			ptp_sony_af_stop(device);
			DSLR_AF_PROPERTY->state = INDIGO_ALERT_STATE;
			DSLR_AF_ITEM->sw.value = false;
			indigo_update_property(device, DSLR_AF_PROPERTY, NULL);
		}
		if (PRIVATE_DATA->focuser_attached) {
			indigo_detach_device(PRIVATE_DATA->focuser);
			PRIVATE_DATA->focuser_attached = false;
		}
#ifndef USE_ICA_TRANSPORT
		close_session(device);
#endif
		ptp_close(device);
		PRIVATE_DATA->session_active = false;
		release_camera_properties(device);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_ccd_change_property(device, NULL, CONNECTION_PROPERTY);
	if (!CONNECTION_CONNECTED_ITEM->sw.value) {
		// agents drop their cached copy when CCD_IMAGE is deleted, so the image can't be freed before
		CCD_IMAGE_ITEM->blob.value = NULL;
		CCD_IMAGE_ITEM->blob.size = 0;
		free(PRIVATE_DATA->image_buffer);
		PRIVATE_DATA->image_buffer = NULL;
	}
}

static void handle_lock(indigo_device *device) {
	if (PRIVATE_DATA->lock(device)) {
		DSLR_LOCK_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		DSLR_LOCK_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, DSLR_LOCK_PROPERTY, NULL);
}

static void af_finalizer(indigo_device *device) {
	bool result = PRIVATE_DATA->af && PRIVATE_DATA->af(device);
	if (result && !PRIVATE_DATA->af_complete) {
		if (!PRIVATE_DATA->detaching) {
			indigo_execute_handler_in(device, 0.05, af_finalizer);
		}
		return;
	}
	DSLR_AF_PROPERTY->state = result ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	DSLR_AF_ITEM->sw.value = false;
	indigo_update_property(device, DSLR_AF_PROPERTY, NULL);
}

static void handle_af(indigo_device *device) {
	PRIVATE_DATA->af_pending = false;
	PRIVATE_DATA->af_complete = true;
	af_finalizer(device);
}

static void handle_set_host_time(indigo_device *device) {
	if (PRIVATE_DATA->set_host_time(device)) {
		DSLR_SET_HOST_TIME_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		DSLR_SET_HOST_TIME_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	DSLR_SET_HOST_TIME_ITEM->sw.value = false;
	indigo_update_property(device, DSLR_SET_HOST_TIME_PROPERTY, NULL);
}

static void handle_zoom(indigo_device *device) {
	if (PRIVATE_DATA->zoom(device)) {
		DSLR_ZOOM_PREVIEW_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		DSLR_ZOOM_PREVIEW_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, DSLR_ZOOM_PREVIEW_PROPERTY, NULL);
}

#define PTP_PROPERTY_VERIFY_TIMEOUT	3
#define PTP_PROPERTY_REWRITE_DELAY	1

// Requested value of a switch whose items are named by their hexadecimal camera value.
static bool requested_value(indigo_property *property, int64_t *value) {
	for (int i = 0; i < property->count; i++) {
		if (property->items[i].sw.value) {
			char *end = NULL;
			*value = (int64_t)strtoull(property->items[i].name, &end, 16);
			return end != property->items[i].name && *end == 0;
		}
	}
	return false;
}

// A rejected write leaves the request in the property and in the cached camera value; read back what
// the camera holds instead. This may redefine the property.
static void read_back_rejected(indigo_device *device, size_t index) {
	if (!IS_CONNECTED || PRIVATE_DATA->detaching) {
		return;
	}
	if (PRIVATE_DATA->refresh_properties) {
		PRIVATE_DATA->refresh_properties(device);
	} else if (ptp_operation_supported(device, ptp_operation_GetDevicePropDesc)) {
		ptp_refresh_property(device, PRIVATE_DATA->properties + index);
	}
}

static void set_property_complete(indigo_device *device, size_t index, bool result, const char *message) {
	indigo_property *definition = PRIVATE_DATA->properties[index].property;
	indigo_release_property(PRIVATE_DATA->pending_properties[index]);
	PRIVATE_DATA->pending_properties[index] = NULL;
	if (definition) {
		definition->state = result ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, definition, message);
	}
}

// Confirms the write against the camera's own report and rewrites a dropped value until the deadline.
static void set_property_finalizer(indigo_device *device, void *data) {
	size_t index = (size_t)data;
	indigo_property *request = PRIVATE_DATA->pending_properties[index];
	ptp_property *target = PRIVATE_DATA->properties + index;
	if (!request || !target->property || !IS_CONNECTED) {
		return;
	}
	bool applied = PRIVATE_DATA->refresh_properties(device) && target->value.sw.value == PRIVATE_DATA->property_requested[index];
	double now = indigo_monotonic_time();
	if (applied || now >= PRIVATE_DATA->property_deadline[index] || PRIVATE_DATA->detaching) {
		set_property_complete(device, index, applied, applied ? NULL : "The camera did not apply the value");
		return;
	}
	if (now - PRIVATE_DATA->property_written[index] >= (PRIVATE_DATA->property_rewrite_delay > 0 ? PRIVATE_DATA->property_rewrite_delay : PTP_PROPERTY_REWRITE_DELAY)) {
		indigo_property_copy_values(target->property, request, false);
		if (!PRIVATE_DATA->set_property(device, target) && PRIVATE_DATA->last_error != ptp_response_DeviceBusy) {
			read_back_rejected(device, index);
			set_property_complete(device, index, false, NULL);
			return;
		}
		PRIVATE_DATA->property_written[index] = now;
	}
	indigo_execute_handler_with_data_in(device, 0.2, set_property_finalizer, data);
}

static void handle_set_property(indigo_device *device, void *data) {
	size_t index = (size_t)data;
	assert(index < PTP_MAX_ELEMENTS);
	indigo_property *request = PRIVATE_DATA->pending_properties[index];
	ptp_property *target = PRIVATE_DATA->properties + index;
	indigo_property *definition = target->property;
	if (!request || !definition || !IS_CONNECTED) {
		return;
	}
	indigo_property_copy_values(definition, request, false);
	PRIVATE_DATA->write_unconfirmed = false;
	bool result = PRIVATE_DATA->set_property(device, target);
	if (!result && PRIVATE_DATA->last_error == ptp_response_DeviceBusy && ++PRIVATE_DATA->property_retries[index] <= 100 && !PRIVATE_DATA->detaching) {
		definition->state = INDIGO_BUSY_STATE;
		indigo_execute_handler_with_data_in(device, 0.05, handle_set_property, data);
		return;
	}
	// A camera that may drop an acknowledged write keeps the property BUSY until its report confirms it.
	if (result && PRIVATE_DATA->refresh_properties && !PRIVATE_DATA->write_unconfirmed && definition->type == INDIGO_SWITCH_VECTOR && target->type != ptp_str_type && requested_value(definition, PRIVATE_DATA->property_requested + index)) {
		double now = indigo_monotonic_time();
		PRIVATE_DATA->property_written[index] = now;
		PRIVATE_DATA->property_deadline[index] = now + (PRIVATE_DATA->property_verify_timeout > 0 ? PRIVATE_DATA->property_verify_timeout : PTP_PROPERTY_VERIFY_TIMEOUT);
		indigo_execute_handler_with_data_in(device, 0.2, set_property_finalizer, data);
		return;
	}
	if (!result) {
		read_back_rejected(device, index);
	}
	set_property_complete(device, index, result, NULL);
}

static void streaming_finish(indigo_device *device, bool result) {
	indigo_cancel_pending_handler(device, streaming_finalizer);
	indigo_cancel_pending_handler(device, streaming_stop_finalizer);
	PRIVATE_DATA->stream_stop_pending = false;
	PRIVATE_DATA->stream_active = false;
	indigo_finalize_dslr_video_stream(device);
	CCD_STREAMING_PROPERTY->state = result ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	if (!result) {
		indigo_ccd_failure_cleanup(device);
	}
	if (PRIVATE_DATA->abort_capture) {
		CCD_STREAMING_COUNT_ITEM->number.value = 0;
	}
	indigo_update_property(device, CCD_STREAMING_PROPERTY, NULL);
}

static void streaming_complete(indigo_device *device, bool result) {
	indigo_cancel_pending_handler(device, streaming_finalizer);
	if (!PRIVATE_DATA->stream_stop_pending) {
		PRIVATE_DATA->stream_complete_result = result;
	} else {
		PRIVATE_DATA->stream_complete_result = PRIVATE_DATA->stream_complete_result && result;
	}
	if (PRIVATE_DATA->stream_active && PRIVATE_DATA->liveview_stop && !PRIVATE_DATA->liveview_stop(device)) {
		if (PRIVATE_DATA->last_error == ptp_response_DeviceBusy && ++PRIVATE_DATA->stream_stop_retries <= PTP_STOP_RETRY_LIMIT && !PRIVATE_DATA->detaching && !CONNECTION_DISCONNECTED_ITEM->sw.value) {
			PRIVATE_DATA->stream_stop_pending = true;
			indigo_execute_handler_in(device, 0.05, streaming_stop_finalizer);
			return;
		}
		PRIVATE_DATA->stream_complete_result = false;
	}
	streaming_finish(device, PRIVATE_DATA->stream_complete_result);
}

static void streaming_stop_finalizer(indigo_device *device) {
	streaming_complete(device, PRIVATE_DATA->stream_complete_result);
}

static void streaming_finalizer(indigo_device *device) {
	if (PRIVATE_DATA->abort_capture || CCD_STREAMING_COUNT_ITEM->number.value == 0) {
		streaming_complete(device, !PRIVATE_DATA->abort_capture || CCD_STREAMING_COUNT_ITEM->number.target < 0);
		return;
	}
	if (!PRIVATE_DATA->liveview || !PRIVATE_DATA->liveview(device)) {
		streaming_complete(device, false);
		return;
	}
	if (!PRIVATE_DATA->detaching) {
		indigo_execute_handler_in(device, 0.05, streaming_finalizer);
	}
}

static void handle_streaming(indigo_device *device) {
	if (PRIVATE_DATA->stream_started && PRIVATE_DATA->liveview_stop && !PRIVATE_DATA->liveview_stop(device)) {
		streaming_complete(device, false);
		return;
	}
	PRIVATE_DATA->stream_active = true;
	PRIVATE_DATA->abort_capture = false;
	PRIVATE_DATA->stream_started = false;
	PRIVATE_DATA->stream_retries = 0;
	PRIVATE_DATA->stream_stop_retries = 0;
	PRIVATE_DATA->stream_stop_pending = false;
	PRIVATE_DATA->liveview_stop = NULL;
	streaming_finalizer(device);
}

static void exposure_complete(indigo_device *device, bool result) {
	indigo_cancel_pending_handler(device, exposure_finalizer);
	if (PRIVATE_DATA->capture_active && PRIVATE_DATA->capture_stop) {
		result = PRIVATE_DATA->capture_stop(device) && result;
	}
	PRIVATE_DATA->capture_active = false;
	indigo_ccd_suspend_countdown(device);
	CCD_EXPOSURE_ITEM->number.value = 0;
	CCD_EXPOSURE_PROPERTY->state = result ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	if (!result) {
		indigo_ccd_failure_cleanup(device);
	}
	indigo_update_property(device, CCD_EXPOSURE_PROPERTY, NULL);
}

static void exposure_finalizer(indigo_device *device) {
	bool result = PRIVATE_DATA->exposure && PRIVATE_DATA->exposure(device);
	if (!result || PRIVATE_DATA->capture_complete) {
		exposure_complete(device, result);
		return;
	}
	double delay = 0.05;
	if (PRIVATE_DATA->capture_phase == 1) {
		double remaining = PRIVATE_DATA->shutter_deadline - indigo_monotonic_time();
		if (remaining > 0 && remaining < delay) {
			delay = remaining;
		}
	}
	if (!PRIVATE_DATA->detaching) {
		indigo_execute_handler_in(device, delay, exposure_finalizer);
	}
}

static void handle_exposure(indigo_device *device) {
	if (PRIVATE_DATA->shutter_open && PRIVATE_DATA->capture_stop && !PRIVATE_DATA->capture_stop(device)) {
		exposure_complete(device, false);
		return;
	}
	PRIVATE_DATA->capture_active = true;
	PRIVATE_DATA->abort_capture = false;
	PRIVATE_DATA->image_added = false;
	PRIVATE_DATA->capture_complete = false;
	PRIVATE_DATA->capture_phase = 0;
	PRIVATE_DATA->capture_stop_retries = 0;
	PRIVATE_DATA->capture_stop = NULL;
	PRIVATE_DATA->shutter_open = false;
	PRIVATE_DATA->readout_detected = false;
	CCD_IMAGE_FILE_PROPERTY->state = INDIGO_OK_STATE;
	CCD_IMAGE_PROPERTY->state = INDIGO_OK_STATE;
	exposure_finalizer(device);
}

static void handle_abort_capture(indigo_device *device) {
	indigo_cancel_pending_handler(device, handle_exposure);
	indigo_cancel_pending_handler(device, handle_streaming);
	PRIVATE_DATA->abort_capture = true;
	if (CCD_EXPOSURE_PROPERTY->state == INDIGO_BUSY_STATE) {
		indigo_cancel_pending_handler(device, exposure_finalizer);
		if (PRIVATE_DATA->capture_active) {
			indigo_execute_handler(device, exposure_finalizer);
		} else {
			exposure_complete(device, false);
		}
	} else if (CCD_STREAMING_PROPERTY->state == INDIGO_BUSY_STATE) {
		indigo_cancel_pending_handler(device, streaming_finalizer);
		streaming_finalizer(device);
	}
	CCD_ABORT_EXPOSURE_ITEM->sw.value = false;
	CCD_ABORT_EXPOSURE_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, CCD_ABORT_EXPOSURE_PROPERTY, NULL);
}

static indigo_result ccd_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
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
		indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, handle_connection);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(DSLR_DELETE_IMAGE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- DSLR_DELETE_IMAGE_PROPERTY
		indigo_property_copy_values(DSLR_DELETE_IMAGE_PROPERTY, property, false);
		DSLR_DELETE_IMAGE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, DSLR_DELETE_IMAGE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(DSLR_MIRROR_LOCKUP_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- DSLR_MIRROR_LOCKUP
		indigo_property_copy_values(DSLR_MIRROR_LOCKUP_PROPERTY, property, false);
		DSLR_MIRROR_LOCKUP_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, DSLR_MIRROR_LOCKUP_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(DSLR_ZOOM_PREVIEW_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- DSLR_ZOOM_PREVIEW
		INDIGO_COPY_VALUES_PROCESS_CHANGE(DSLR_ZOOM_PREVIEW_PROPERTY, handle_zoom);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(DSLR_LOCK_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- DSLR_LOCK
		INDIGO_COPY_VALUES_PROCESS_CHANGE(DSLR_LOCK_PROPERTY, handle_lock);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(DSLR_AF_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- DSLR_AF
		INDIGO_COPY_VALUES_PROCESS_CHANGE(DSLR_AF_PROPERTY, handle_af);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(DSLR_SET_HOST_TIME_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- DSLR_AF
		INDIGO_COPY_VALUES_PROCESS_CHANGE(DSLR_SET_HOST_TIME_PROPERTY, handle_set_host_time);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- CCD_EXPOSURE
	} else if (indigo_property_match_changeable(CCD_EXPOSURE_PROPERTY, property)) {
		if (CCD_STREAMING_PROPERTY->state != INDIGO_BUSY_STATE) {
			INDIGO_COPY_VALUES_PROCESS_CHANGE(CCD_EXPOSURE_PROPERTY, handle_exposure);
		}
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- CCD_STREAMING
	} else if (indigo_property_match_changeable(CCD_STREAMING_PROPERTY, property)) {
		if (CCD_EXPOSURE_PROPERTY->state != INDIGO_BUSY_STATE) {
			INDIGO_COPY_VALUES_PROCESS_CHANGE(CCD_STREAMING_PROPERTY, handle_streaming);
		}
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- CCD_ABORT_EXPOSURE
	} else if (indigo_property_match_changeable(CCD_ABORT_EXPOSURE_PROPERTY, property)) {
		indigo_property_copy_values(CCD_ABORT_EXPOSURE_PROPERTY, property, false);
		if (CCD_ABORT_EXPOSURE_ITEM->sw.value) {
			CCD_ABORT_EXPOSURE_ITEM->sw.value = false;
			indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, handle_abort_capture);
		}
		indigo_update_property(device, CCD_ABORT_EXPOSURE_PROPERTY, NULL);
		return INDIGO_OK;
	} else {
		for (int i = 0; i < PTP_MAX_ELEMENTS && PRIVATE_DATA->info_properties_supported[i]; i++) {
			if (indigo_property_match_changeable(PRIVATE_DATA->properties[i].property, property)) {
				indigo_property *definition = PRIVATE_DATA->properties[i].property;
				if (definition->state != INDIGO_BUSY_STATE && PRIVATE_DATA->pending_properties[i] == NULL) {
					PRIVATE_DATA->pending_properties[i] = indigo_copy_property(NULL, property);
					indigo_property_copy_values(definition, property, false);
					definition->state = INDIGO_BUSY_STATE;
					indigo_update_property(device, definition, NULL);
					PRIVATE_DATA->property_retries[i] = 0;
					indigo_execute_handler_with_data(device, handle_set_property, (void *)(size_t)i);
				}
				return INDIGO_OK;
			}
		}
	}
	return indigo_ccd_change_property(device, client, property);
}

static indigo_result ccd_detach(indigo_device *device) {
	assert(device != NULL);
	PRIVATE_DATA->detaching = true;
	PRIVATE_DATA->abort_capture = true;
	indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
	indigo_cancel_pending_handlers(device);
	indigo_queue_drain(DEVICE_CONTEXT->queue);
	if (PRIVATE_DATA->session_active) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		handle_connection(device);
	}
	indigo_release_property(DSLR_DELETE_IMAGE_PROPERTY);
	indigo_release_property(DSLR_MIRROR_LOCKUP_PROPERTY);
	indigo_release_property(DSLR_ZOOM_PREVIEW_PROPERTY);
	indigo_release_property(DSLR_LOCK_PROPERTY);
	indigo_release_property(DSLR_AF_PROPERTY);
	indigo_release_property(DSLR_SET_HOST_TIME_PROPERTY);
	pthread_mutex_destroy(&PRIVATE_DATA->usb_mutex);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_ccd_detach(device);
}

static indigo_result focuser_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_focuser_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		// --------------------------------------------------------------------------------
		FOCUSER_POSITION_PROPERTY->hidden = true;
		FOCUSER_SPEED_PROPERTY->hidden = true;
		// --------------------------------------------------------------------------------
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return indigo_focuser_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static void focus_finish(indigo_device *device, bool result) {
	indigo_cancel_pending_handler(device, focus_finalizer);
	PRIVATE_DATA->focus_stop_pending = false;
	PRIVATE_DATA->focus_remaining = 0;
	FOCUSER_STEPS_PROPERTY->state = result ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	indigo_update_property(device, FOCUSER_STEPS_PROPERTY, NULL);
}

static void focus_complete(indigo_device *device, bool result) {
	indigo_cancel_pending_handler(device, focus_finalizer);
	if (PRIVATE_DATA->focus_stop_pending) {
		result = PRIVATE_DATA->focus_complete_result && result;
	}
	PRIVATE_DATA->focus_complete_result = result;
	if (PRIVATE_DATA->focus_stop && !PRIVATE_DATA->focus_stop(device->master_device)) {
		if (PRIVATE_DATA->last_error == ptp_response_DeviceBusy && ++PRIVATE_DATA->focus_stop_retries <= PTP_STOP_RETRY_LIMIT && !PRIVATE_DATA->detaching && !CONNECTION_DISCONNECTED_ITEM->sw.value) {
			PRIVATE_DATA->focus_stop_pending = true;
			indigo_execute_handler_in(device, 0.05, focus_finalizer);
			return;
		}
		result = false;
	}
	focus_finish(device, result);
}

static void focus_finalizer(indigo_device *device) {
	if (PRIVATE_DATA->focus_stop_pending) {
		focus_complete(device, PRIVATE_DATA->focus_complete_result);
		return;
	}
	int remaining = PRIVATE_DATA->focus_remaining;
	if (!remaining) {
		focus_complete(device, true);
		return;
	}
	int steps = PRIVATE_DATA->vendor == CANON_VID || PRIVATE_DATA->vendor == SONY_VID ? (remaining > 0 ? 1 : -1) : remaining;
	bool result = PRIVATE_DATA->focus && PRIVATE_DATA->focus(device->master_device, steps);
	if (!result) {
		bool retryable = PRIVATE_DATA->last_error == ptp_response_DeviceBusy || (PRIVATE_DATA->vendor == NIKON_VID && PRIVATE_DATA->last_error == ptp_response_nikon_NotLiveView);
		if (retryable && ++PRIVATE_DATA->focus_retries <= 100 && !PRIVATE_DATA->detaching) {
			indigo_execute_handler_in(device, 0.05, focus_finalizer);
		} else {
			focus_complete(device, false);
		}
		return;
	}
	PRIVATE_DATA->focus_remaining -= steps;
	if (PRIVATE_DATA->focus_remaining && !PRIVATE_DATA->detaching) {
		indigo_execute_handler_in(device, 0.05, focus_finalizer);
	} else {
		focus_complete(device, !PRIVATE_DATA->detaching);
	}
}

static void handle_focus(indigo_device *device) {
	if (PRIVATE_DATA->focus_temporary_lv && PRIVATE_DATA->focus_stop && !PRIVATE_DATA->focus_stop(device->master_device)) {
		focus_complete(device, false);
		return;
	}
	PRIVATE_DATA->focus_remaining = (FOCUSER_DIRECTION_MOVE_INWARD_ITEM->sw.value ? -1 : 1) * FOCUSER_STEPS_ITEM->number.value;
	PRIVATE_DATA->focus_retries = 0;
	PRIVATE_DATA->focus_stop_retries = 0;
	PRIVATE_DATA->focus_stop_pending = false;
	PRIVATE_DATA->focus_complete_result = true;
	PRIVATE_DATA->focus_stop = NULL;
	focus_finalizer(device);
}

static void handle_focus_abort(indigo_device *device) {
	indigo_cancel_pending_handler(device, handle_focus);
	if (FOCUSER_STEPS_PROPERTY->state == INDIGO_BUSY_STATE) {
		focus_complete(device, true);
	}
	FOCUSER_ABORT_MOTION_ITEM->sw.value = false;
	FOCUSER_ABORT_MOTION_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, FOCUSER_ABORT_MOTION_PROPERTY, NULL);
}

static void handle_focus_connection(indigo_device *device) {
	if (!CONNECTION_CONNECTED_ITEM->sw.value && FOCUSER_STEPS_PROPERTY->state == INDIGO_BUSY_STATE) {
		indigo_cancel_pending_handler(device, handle_focus);
		focus_complete(device, false);
	}
	CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	indigo_focuser_change_property(device, NULL, CONNECTION_PROPERTY);
}

static indigo_result focuser_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CONNECTION
		INDIGO_COPY_VALUES_PROCESS_CHANGE(CONNECTION_PROPERTY, handle_focus_connection);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- FOCUSER_ABORT_MOTION
	} else if (indigo_property_match_changeable(FOCUSER_ABORT_MOTION_PROPERTY, property)) {
		indigo_property_copy_values(FOCUSER_ABORT_MOTION_PROPERTY, property, false);
		if (FOCUSER_ABORT_MOTION_ITEM->sw.value) {
			FOCUSER_ABORT_MOTION_ITEM->sw.value = false;
			indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, handle_focus_abort);
		}
		indigo_update_property(device, FOCUSER_ABORT_MOTION_PROPERTY, NULL);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- FOCUSER_STEPS
	} else if (indigo_property_match_changeable(FOCUSER_STEPS_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(FOCUSER_STEPS_PROPERTY, handle_focus);
		return INDIGO_OK;
	}
	return indigo_focuser_change_property(device, client, property);
}

static indigo_result focuser_detach(indigo_device *device) {
	assert(device != NULL);
	indigo_cancel_pending_handlers(device);
	if (FOCUSER_STEPS_PROPERTY->state == INDIGO_BUSY_STATE) {
		focus_complete(device, false);
	}
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		indigo_focuser_change_property(device, NULL, CONNECTION_PROPERTY);
	}
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_focuser_detach(device);
}

static pthread_mutex_t device_mutex = PTHREAD_MUTEX_INITIALIZER;
static indigo_queue *hotplug_queue;
static bool stopping;

static indigo_device *attach_device(int vendor, int product, const char *usb_path) {
	static indigo_device ccd_template = INDIGO_DEVICE_INITIALIZER(
		"",
		ccd_attach,
		ccd_enumerate_properties,
		ccd_change_property,
		NULL,
		ccd_detach
	);
	static indigo_device focuser_template = INDIGO_DEVICE_INITIALIZER(
		"",
		focuser_attach,
		indigo_focuser_enumerate_properties,
		focuser_change_property,
		NULL,
		focuser_detach
	);
	int slot = -1;
	for (int j = 0; j < MAX_DEVICES; j++) {
		if (devices[j] == NULL && slot < 0) {
			slot = j;
		}
	}
	if (slot < 0) {
		return NULL;
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "searching for %04x:%04x", vendor, product);
	for (int i = 0; CAMERA[i].vendor; i++) {
		if (CAMERA[i].vendor == vendor && (CAMERA[i].product == product || CAMERA[i].product == 0xFFFF)) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "found %s", CAMERA[i].name);
			ptp_private_data *private_data = indigo_safe_malloc(sizeof(ptp_private_data));
			private_data->model = CAMERA[i];
			private_data->vendor = vendor;
			if (vendor == CANON_VID) {
				private_data->operation_code_label = ptp_operation_canon_code_label;
				private_data->response_code_label = ptp_response_canon_code_label;
				private_data->event_code_label = ptp_event_canon_code_label;
				private_data->property_code_name = ptp_property_canon_code_name;
				private_data->property_code_label = ptp_property_canon_code_label;
				private_data->property_value_code_label = ptp_property_canon_value_code_label;
				private_data->initialise = ptp_canon_initialise;
				private_data->handle_event = NULL;
				private_data->inject_property = NULL;
				private_data->fix_property = NULL;
				private_data->set_property = ptp_canon_set_property;
				private_data->exposure = ptp_canon_exposure;
				private_data->liveview = (CAMERA[i].flags & ptp_flag_lv) ? ptp_canon_liveview : NULL;
				private_data->lock = ptp_canon_lock;
				private_data->af = ptp_canon_af;
				private_data->zoom = (CAMERA[i].flags & ptp_flag_lv) ? ptp_canon_zoom : NULL;
				private_data->focus = (CAMERA[i].flags & ptp_flag_lv) ? ptp_canon_focus : NULL;
				private_data->set_host_time = ptp_canon_set_host_time;
				private_data->check_dual_compression = ptp_canon_check_dual_compression;
			} else if (vendor == NIKON_VID) {
				private_data->operation_code_label = ptp_operation_nikon_code_label;
				private_data->response_code_label = ptp_response_nikon_code_label;
				private_data->event_code_label = ptp_event_nikon_code_label;
				private_data->property_code_name = ptp_property_nikon_code_name;
				private_data->property_code_label = ptp_property_nikon_code_label;
				private_data->property_value_code_label = ptp_property_nikon_value_code_label;
				private_data->initialise = ptp_nikon_initialise;
				private_data->handle_event = ptp_nikon_handle_event;
				private_data->inject_property = ptp_nikon_inject_property;
				private_data->fix_property = ptp_nikon_fix_property;
				private_data->set_property = ptp_nikon_set_property;
				private_data->exposure = ptp_nikon_exposure;
				private_data->liveview = (CAMERA[i].flags & ptp_flag_lv) ? ptp_nikon_liveview : NULL;
				private_data->lock = ptp_nikon_lock;
				private_data->af = NULL;
				private_data->zoom = (CAMERA[i].flags & ptp_flag_lv) ? ptp_nikon_zoom : NULL;
				private_data->focus = (CAMERA[i].flags & ptp_flag_lv) ? ptp_nikon_focus : NULL;
				private_data->set_host_time = ptp_set_host_time;
				private_data->check_dual_compression = ptp_nikon_check_dual_compression;
			} else if (vendor == SONY_VID) {
				private_data->operation_code_label = ptp_operation_sony_code_label;
				private_data->response_code_label = ptp_response_code_label;
				private_data->event_code_label = ptp_event_sony_code_label;
				private_data->property_code_name = ptp_property_sony_code_name;
				private_data->property_code_label = ptp_property_sony_code_label;
				private_data->property_value_code_label = ptp_property_sony_value_code_label;
				private_data->initialise = ptp_sony_initialise;
				private_data->handle_event = ptp_sony_handle_event;
				private_data->inject_property = NULL;
				private_data->fix_property = NULL;
				private_data->set_property = ptp_sony_set_property;
				private_data->exposure = ptp_sony_exposure;
				private_data->liveview = (CAMERA[i].flags & ptp_flag_lv) ? ptp_sony_liveview : NULL;
				private_data->lock = NULL;
				private_data->af = ptp_sony_af;
				private_data->zoom = NULL;
				private_data->focus = ptp_sony_focus;
				private_data->set_host_time = NULL;
				private_data->check_dual_compression = ptp_sony_check_dual_compression;
			} else if (vendor == FUJI_VID) {
				private_data->operation_code_label = ptp_operation_fuji_code_label;
				private_data->response_code_label = ptp_response_code_label;
				private_data->event_code_label = ptp_event_fuji_code_label;
				private_data->property_code_name = ptp_property_fuji_code_name;
				private_data->property_code_label = ptp_property_fuji_code_label;
				private_data->property_value_code_label = ptp_property_fuji_value_code_label;
				private_data->initialise = ptp_fuji_initialise;
				private_data->handle_event = NULL;
				private_data->inject_property = NULL;
				private_data->fix_property = ptp_fuji_fix_property;
				private_data->set_property = ptp_fuji_set_property;
				private_data->exposure = ptp_fuji_exposure;
				private_data->liveview = (CAMERA[i].flags & ptp_flag_lv) ? ptp_fuji_liveview : NULL;
				private_data->lock = NULL;
				private_data->af = NULL;
				private_data->zoom = NULL;
				private_data->focus = NULL;
				private_data->set_host_time = ptp_set_host_time;
				private_data->check_dual_compression = ptp_fuji_check_dual_compression;
			} else if (vendor == OLYMPUS_VID || vendor == OM_SYSTEM_VID) {
				// set before ptp_open so the very first OpenSession (and the
				// stale-session device-reset fallback) already run at the short
				// timeout; read only by the libusb transaction path
				private_data->transaction_timeout = OLYMPUS_PTP_TIMEOUT;
				private_data->operation_code_label = ptp_operation_olympus_code_label;
				private_data->response_code_label = ptp_response_code_label;
				private_data->event_code_label = ptp_event_olympus_code_label;
				private_data->property_code_name = ptp_property_olympus_code_name;
				private_data->property_code_label = ptp_property_olympus_code_label;
				private_data->property_value_code_label = ptp_property_olympus_value_code_label;
				private_data->initialise = ptp_olympus_initialise;
				private_data->handle_event = ptp_olympus_handle_event;
				private_data->inject_property = NULL;
				private_data->fix_property = ptp_olympus_fix_property;
				private_data->set_property = ptp_olympus_set_property;
				private_data->exposure = ptp_olympus_exposure;
				private_data->liveview = (CAMERA[i].flags & ptp_flag_lv) ? ptp_olympus_liveview : NULL;
				private_data->lock = NULL;
				private_data->af = NULL;
				private_data->zoom = NULL;
				private_data->focus = ptp_olympus_focus;
				private_data->set_host_time = ptp_set_host_time;
				private_data->check_dual_compression = ptp_olympus_check_dual_compression;
			} else if (vendor == PANASONIC_VID) {
				private_data->operation_code_label = ptp_operation_panasonic_code_label;
				private_data->response_code_label = ptp_response_code_label;
				private_data->event_code_label = ptp_event_panasonic_code_label;
				private_data->property_code_name = ptp_property_panasonic_code_name;
				private_data->property_code_label = ptp_property_panasonic_code_label;
				private_data->property_value_code_label = ptp_property_panasonic_value_code_label;
				private_data->initialise = ptp_panasonic_initialise;
				private_data->handle_event = ptp_panasonic_handle_event;
				private_data->inject_property = NULL;
				private_data->fix_property = NULL;
				private_data->set_property = ptp_panasonic_set_property;
				private_data->exposure = ptp_panasonic_exposure;
				private_data->liveview = NULL;
				private_data->lock = NULL;
				private_data->af = NULL;
				private_data->zoom = NULL;
				private_data->focus = NULL;
				private_data->set_host_time = NULL;
				private_data->check_dual_compression = NULL;
			} else {
				private_data->operation_code_label = ptp_operation_code_label;
				private_data->response_code_label = ptp_response_code_label;
				private_data->event_code_label = ptp_event_code_label;
				private_data->property_code_name = ptp_property_code_name;
				private_data->property_code_label = ptp_property_code_label;
				private_data->property_value_code_label = ptp_property_value_code_label;
				private_data->initialise = ptp_initialise;
				private_data->handle_event = ptp_handle_event;
				private_data->inject_property = NULL;
				private_data->fix_property = NULL;
				private_data->set_property = ptp_set_property;
				private_data->exposure = ptp_exposure;
				private_data->liveview = NULL;
				private_data->lock = NULL;
				private_data->af = NULL;
				private_data->zoom = NULL;
				private_data->focus = NULL;
				private_data->set_host_time = ptp_set_host_time;
				private_data->check_dual_compression = NULL;
			}
			indigo_device *device = indigo_safe_malloc_copy(sizeof(indigo_device), &ccd_template);
			device->master_device = device;
			snprintf(device->name, INDIGO_NAME_SIZE, "%s", CAMERA[i].name);
			indigo_make_name_unique(device->name, "%s", usb_path);
			device->private_data = private_data;
			if (private_data->focus) {
				indigo_device *focuser = indigo_safe_malloc_copy(sizeof(indigo_device), &focuser_template);
				focuser->master_device = device;
				snprintf(focuser->name, INDIGO_NAME_SIZE, "%s (focuser)", device->name);
				focuser->private_data = private_data;
				private_data->focuser = focuser;
			}
			devices[slot] = device;
			return device;
		}
	}
	return NULL;
}

static void remove_device(indigo_device *device) {
	ptp_private_data *private_data = PRIVATE_DATA;
	for (int i = 0; i < MAX_DEVICES; i++) {
		if (devices[i] == device) {
			devices[i] = NULL;
		}
	}
	indigo_detach_device(device);
	free(private_data->focuser);
#ifndef USE_ICA_TRANSPORT
	libusb_unref_device(private_data->dev);
#endif
	if (private_data->release_vendor_data) {
		private_data->release_vendor_data(device);
	}
	free(private_data->vendor_private_data);
	free(private_data);
	free(device);
}

static bool register_device(indigo_device *device) {
	if (indigo_attach_device(device) == INDIGO_OK) {
		return true;
	}
	remove_device(device);
	return false;
}

#ifdef USE_ICA_TRANSPORT

static void process_ica_plug(indigo_device *unused, void *data) {
	(void)unused;
	ICCameraDevice *dev = CFBridgingRelease(data);
	if (stopping) {
		return;
	}
	for (int i = 0; i < MAX_DEVICES; i++) {
		if (devices[i] && ((ptp_private_data *)devices[i]->private_data)->dev == dev) {
			return;
		}
	}
	char usb_path[INDIGO_NAME_SIZE];
	snprintf(usb_path, INDIGO_NAME_SIZE, "%08x", dev.usbLocationID);
	indigo_device *device = attach_device(dev.usbVendorID, dev.usbProductID, usb_path);
	if (device) {
		PRIVATE_DATA->dev = dev;
		register_device(device);
	}
}

static void process_ica_unplug(indigo_device *unused, void *data) {
	(void)unused;
	ICCameraDevice *dev = CFBridgingRelease(data);
	for (int i = 0; i < MAX_DEVICES; i++) {
		indigo_device *device = devices[i];
		if (device && PRIVATE_DATA->dev == dev) {
			remove_device(device);
			break;
		}
	}
}

@implementation ICABrowser {
	ICDeviceBrowser *icBrowser;
}

-(id)init {
	self = [super init];
	if (self) {
		icBrowser = [[ICDeviceBrowser alloc] init];
		icBrowser.delegate = self;
		icBrowser.browsedDeviceTypeMask = (unsigned)ICDeviceTypeMaskCamera | (unsigned)ICDeviceLocationTypeMaskLocal;
	}
	return self;
}

-(void)start {
	[icBrowser start];
}

-(void)stop {
	[icBrowser stop];
	icBrowser.delegate = nil;
}

-(void)deviceBrowser:(ICDeviceBrowser*)browser didAddDevice:(ICDevice*)dev moreComing:(BOOL)moreComing {
	pthread_mutex_lock(&device_mutex);
	if (!stopping) {
		indigo_queue_add_with_data(hotplug_queue, NULL, INDIGO_TASK_PRIORITY_NORMAL, 0, process_ica_plug, (void *)CFBridgingRetain(dev), &device_mutex);
	}
	pthread_mutex_unlock(&device_mutex);
}

-(void)deviceBrowser:(ICDeviceBrowser*)browser didRemoveDevice:(ICDevice*)dev moreGoing:(BOOL)moreGoing {
	pthread_mutex_lock(&device_mutex);
	if (!stopping) {
		indigo_queue_add_with_data(hotplug_queue, NULL, INDIGO_TASK_PRIORITY_NORMAL, 0, process_ica_unplug, (void *)CFBridgingRetain(dev), &device_mutex);
	}
	pthread_mutex_unlock(&device_mutex);
}
@end

static ICABrowser *browser;

#else

// Only a still image (PTP) interface can be opened; other USB functions of a camera vendor, such as
// the HID charger of a Sony body, are not cameras.
static bool has_ptp_interface(libusb_device *dev, const struct libusb_device_descriptor *descriptor) {
	for (int config = 0; config < descriptor->bNumConfigurations; config++) {
		struct libusb_config_descriptor *config_descriptor = NULL;
		if (libusb_get_config_descriptor(dev, config, &config_descriptor) < 0) {
			continue;
		}
		bool found = false;
		for (int iface = 0; iface < config_descriptor->bNumInterfaces && !found; iface++) {
			const struct libusb_interface *interface = config_descriptor->interface + iface;
			found = interface->num_altsetting > 0 && interface->altsetting->bInterfaceClass == 0x06 && interface->altsetting->bInterfaceSubClass == 0x01 && interface->altsetting->bInterfaceProtocol == 0x01;
		}
		libusb_free_config_descriptor(config_descriptor);
		if (found) {
			return true;
		}
	}
	return false;
}

static void process_plug_event(indigo_device *unused, void *data) {
	(void)unused;
	libusb_device *dev = data;
	if (!stopping) {
		bool duplicate = false;
		for (int i = 0; i < MAX_DEVICES; i++) {
			if (devices[i] && ((ptp_private_data *)devices[i]->private_data)->dev == dev) {
				duplicate = true;
				break;
			}
		}
		struct libusb_device_descriptor descriptor;
		if (!duplicate && libusb_get_device_descriptor(dev, &descriptor) >= 0 && has_ptp_interface(dev, &descriptor)) {
			char usb_path[INDIGO_NAME_SIZE];
			indigo_get_usb_path(dev, usb_path);
			indigo_device *device = attach_device(descriptor.idVendor, descriptor.idProduct, usb_path);
			if (device) {
				PRIVATE_DATA->dev = libusb_ref_device(dev);
				register_device(device);
			}
		}
	}
	libusb_unref_device(dev);
}

static void process_unplug_event(indigo_device *unused, void *data) {
	(void)unused;
	libusb_device *dev = data;
	for (int i = 0; i < MAX_DEVICES; i++) {
		indigo_device *device = devices[i];
		if (device && PRIVATE_DATA->dev == dev) {
			remove_device(device);
			break;
		}
	}
	libusb_unref_device(dev);
}

static int hotplug_callback(libusb_context *ctx, libusb_device *dev, libusb_hotplug_event event, void *user_data) {
	(void)ctx;
	(void)user_data;
	pthread_mutex_lock(&device_mutex);
	if (!stopping) {
		indigo_queue_add_with_data(hotplug_queue, NULL, INDIGO_TASK_PRIORITY_NORMAL, 0, event == LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED ? process_plug_event : process_unplug_event, libusb_ref_device(dev), &device_mutex);
	}
	pthread_mutex_unlock(&device_mutex);
	return 0;
}

static libusb_hotplug_callback_handle callback_handle;

#endif

indigo_result indigo_ccd_ptp(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	SET_DRIVER_INFO(info, "PTP-over-USB Camera", __FUNCTION__, DRIVER_VERSION, true, last_action);
	if (action == last_action) {
		return INDIGO_OK;
	}
	switch (action) {
		case INDIGO_DRIVER_INIT: {
			hotplug_queue = indigo_queue_create(NULL);
			indigo_queue_set_name(hotplug_queue, DRIVER_NAME);
			indigo_queue_set_max_pending_tasks(hotplug_queue, 0);
			stopping = false;
#ifdef USE_ICA_TRANSPORT
			browser = [[ICABrowser alloc] init];
			[browser start];
#else
			indigo_start_usb_event_handler();
			int rc = libusb_hotplug_register_callback(NULL, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED | LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT, LIBUSB_HOTPLUG_ENUMERATE, LIBUSB_HOTPLUG_MATCH_ANY, LIBUSB_HOTPLUG_MATCH_ANY, LIBUSB_HOTPLUG_MATCH_ANY, hotplug_callback, NULL, &callback_handle);
			if (rc < 0) {
				pthread_mutex_lock(&device_mutex);
				stopping = true;
				pthread_mutex_unlock(&device_mutex);
				indigo_queue_drain(hotplug_queue);
				indigo_queue_delete(&hotplug_queue);
				return INDIGO_FAILED;
			}
#endif
			last_action = action;
			return INDIGO_OK;
		}
		case INDIGO_DRIVER_SHUTDOWN: {
			pthread_mutex_lock(&device_mutex);
			for (int i = 0; i < MAX_DEVICES; i++) {
				indigo_device *device = devices[i];
				if (device && (CONNECTION_PROPERTY->state == INDIGO_BUSY_STATE || PRIVATE_DATA->session_active || CONNECTION_CONNECTED_ITEM->sw.value)) {
					pthread_mutex_unlock(&device_mutex);
					return INDIGO_BUSY;
				}
			}
			stopping = true;
			pthread_mutex_unlock(&device_mutex);
#ifdef USE_ICA_TRANSPORT
			[browser stop];
			browser = nil;
#else
			libusb_hotplug_deregister_callback(NULL, callback_handle);
#endif
			indigo_queue_drain(hotplug_queue);
			for (int i = 0; i < MAX_DEVICES; i++) {
				if (devices[i]) {
					remove_device(devices[i]);
				}
			}
			indigo_queue_delete(&hotplug_queue);
			last_action = action;
			return INDIGO_OK;
		}
		case INDIGO_DRIVER_INFO:
			return INDIGO_OK;
	}
	return INDIGO_OK;
}
