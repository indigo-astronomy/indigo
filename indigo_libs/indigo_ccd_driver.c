// Copyright (c) 2016-2026 CloudMakers, s. r. o.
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

/** INDIGO CCD Driver base
 \file indigo_ccd_driver.c
 */

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <math.h>
#include <sys/stat.h>
#include <jpeglib.h>
#include <limits.h>

#include <indigo/indigo_ccd_driver.h>
#include <indigo/indigo_io.h>
#include <indigo/indigo_tiff.h>
#include <indigo/indigo_avi.h>
#include <indigo/indigo_ser.h>
#include <indigo/indigo_dslr_raw.h>
#include <indigo/indigo_md5.h>
#include <indigo/indigo_stretch.h>
#include "indigo_bayer.h"
#include <indigo/indigo_server_tcp.h>

#define OBJECT_LENGTH 41

struct indigo_jpeg_compress_struct {
	struct jpeg_compress_struct pub;
	jmp_buf jpeg_error;
};

static char default_image_path[PATH_MAX]={0};

static void file_remove(char *file_name) {
	struct stat file_stat;
	if (file_name && file_name[0] != '\0' && stat(file_name, &file_stat) >= 0) {
		INDIGO_DEBUG(indigo_debug("Removing file '%s'", file_name));
		remove(file_name);
	}
}

// Splits a saved file name into the /files prefix and path: the prefix is the first prefix_length characters, CCD_LOCAL_MODE_DIR_ITEM as it was
// when the file was created, and the path is the rest, the expanded subfolder included; without such a directory part it splits after the last separator.
static bool split_saved_file_name(const char *file_name, size_t prefix_length, char *prefix, const char **path) {
	const char *separator = NULL;
	if (prefix_length > 0 && prefix_length < strlen(file_name) && (file_name[prefix_length - 1] == '/' || file_name[prefix_length - 1] == INDIGO_PATH_SEPATATOR)) {
		separator = file_name + prefix_length - 1;
	} else {
		for (const char *p = file_name; *p; p++) {
			if (*p == '/' || *p == INDIGO_PATH_SEPATATOR) {
				separator = p;
			}
		}
	}
	if (separator == NULL || separator - file_name + 1 >= PATH_MAX) {
		return false;
	}
	memcpy(prefix, file_name, separator - file_name + 1);
	prefix[separator - file_name + 1] = 0;
	*path = separator + 1;
	return true;
}

static void serve_saved_file(const char *file_name, size_t prefix_length) {
	char prefix[PATH_MAX];
	const char *path;
	if (split_saved_file_name(file_name, prefix_length, prefix, &path)) {
		indigo_start_serving(prefix, path);
	}
}

// Withdraws the record of a file that is about to be re-created; a new file needs no list rewrite.
static void unserve_existing_file(const char *file_name, size_t prefix_length) {
	char prefix[PATH_MAX];
	const char *path;
	if (indigo_uni_is_readable(file_name) && split_saved_file_name(file_name, prefix_length, prefix, &path)) {
		indigo_stop_serving(prefix, path);
	}
}

static void jpeg_compress_error_callback(j_common_ptr cinfo) {
	longjmp(((struct indigo_jpeg_compress_struct *)cinfo)->jpeg_error, 1);
}

struct indigo_jpeg_decompress_struct {
	struct jpeg_decompress_struct pub;
	jmp_buf jpeg_error;
};

static void jpeg_decompress_error_callback(j_common_ptr cinfo) {
	longjmp(((struct indigo_jpeg_decompress_struct *)cinfo)->jpeg_error, 1);
}

static double get_time_hd() {
	struct timeval now;
	gettimeofday(&now, NULL);
	return (double)(now.tv_sec) + now.tv_usec/1e6;
}

static void countdown_task_callback(indigo_device *device);

// Replacement/cancellation drains old work before starting another countdown.
static void schedule_countdown_task(indigo_device *device, double delay) {
	if (!CCD_CONTEXT->countdown_canceled && CCD_CONTEXT->countdown_enabled && CCD_CONTEXT->countdown_endtime > 0) {
		indigo_cancel_background_handler(device, countdown_task_callback);
		if (!indigo_execute_background_handler_in(device, delay, countdown_task_callback)) {
			CCD_CONTEXT->countdown_endtime = 0;
			indigo_error("Failed to schedule countdown for %s", device->name);
		}
	}
}

static void countdown_task_callback(indigo_device *device) {
	const double step = 0.25;
	if (CCD_CONTEXT->countdown_canceled || !CCD_CONTEXT->countdown_enabled || CCD_CONTEXT->countdown_endtime <= 0) {
		return;
	}
	if (CCD_EXPOSURE_PROPERTY->state != INDIGO_BUSY_STATE || CCD_EXPOSURE_ITEM->number.value <= 0) {
		CCD_CONTEXT->countdown_endtime = 0;
		return;
	}
	double last_reported = CCD_EXPOSURE_ITEM->number.value;
	double time_left = CCD_CONTEXT->countdown_endtime - indigo_monotonic_time();
	CCD_EXPOSURE_ITEM->number.value = ceil(time_left);
	if (time_left <= step) {
		CCD_EXPOSURE_ITEM->number.value = 0;
		CCD_CONTEXT->countdown_endtime = 0;
	}
	if (last_reported != CCD_EXPOSURE_ITEM->number.value) {
		indigo_update_property(device, CCD_EXPOSURE_PROPERTY, NULL);
	}
	schedule_countdown_task(device, step);
}

static void stop_countdown(indigo_device *device) {
	CCD_CONTEXT->countdown_endtime = 0;
	indigo_cancel_background_handler(device, countdown_task_callback);
}

void indigo_ccd_suspend_countdown(indigo_device *device) {
	CCD_CONTEXT->countdown_enabled = false;
	stop_countdown(device);
}

void indigo_ccd_resume_countdown(indigo_device *device) {
	stop_countdown(device);
	CCD_CONTEXT->countdown_endtime = indigo_monotonic_time() + CCD_EXPOSURE_ITEM->number.value;
	CCD_CONTEXT->countdown_enabled = true;
	schedule_countdown_task(device, 0);
}

void indigo_use_shortest_exposure_if_bias(indigo_device *device) {
	if (CCD_FRAME_TYPE_BIAS_ITEM->sw.value) {
		CCD_EXPOSURE_ITEM->number.value = CCD_EXPOSURE_ITEM->number.target = CCD_EXPOSURE_ITEM->number.min;
		CCD_STREAMING_EXPOSURE_ITEM->number.value = CCD_STREAMING_EXPOSURE_ITEM->number.target = CCD_EXPOSURE_ITEM->number.min;
	}
}

indigo_result indigo_ccd_attach(indigo_device *device, const char* driver_name, unsigned version) {
	assert(device != NULL);
	if (indigo_is_sandboxed) {
		snprintf(default_image_path, PATH_MAX, "%s%c", indigo_uni_home_folder(), INDIGO_PATH_SEPATATOR);
	} else {
		snprintf(default_image_path, PATH_MAX, "%s%cindigo_image_cache%c", indigo_uni_home_folder(), INDIGO_PATH_SEPATATOR, INDIGO_PATH_SEPATATOR);
	}
	if (CCD_CONTEXT == NULL) {
		device->device_context = indigo_safe_malloc(sizeof(indigo_ccd_context));
	}
	if (CCD_CONTEXT != NULL) {
		if (indigo_device_attach(device, driver_name, version, INDIGO_INTERFACE_CCD) == INDIGO_OK) {
			// -------------------------------------------------------------------------------- CCD_INFO
			CCD_INFO_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_INFO_PROPERTY_NAME, CCD_MAIN_GROUP, "Info", INDIGO_OK_STATE, INDIGO_RO_PERM, 8);
			if (CCD_INFO_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_INFO_WIDTH_ITEM, CCD_INFO_WIDTH_ITEM_NAME, "Horizontal resolution", 0, 0, 0, 0);
			indigo_init_number_item(CCD_INFO_HEIGHT_ITEM, CCD_INFO_HEIGHT_ITEM_NAME, "Vertical resolution", 0, 0, 0, 0);
			indigo_init_number_item(CCD_INFO_MAX_HORIZONAL_BIN_ITEM, CCD_INFO_MAX_HORIZONTAL_BIN_ITEM_NAME, "Max horizontal binning", 0, 0, 0, 1);
			indigo_init_number_item(CCD_INFO_MAX_VERTICAL_BIN_ITEM, CCD_INFO_MAX_VERTICAL_BIN_ITEM_NAME, "Max vertical binning", 0, 0, 0, 1);
			indigo_init_number_item(CCD_INFO_PIXEL_SIZE_ITEM, CCD_INFO_PIXEL_SIZE_ITEM_NAME, "Pixel size (um)", 0, 0, 0, 0);
			indigo_init_number_item(CCD_INFO_PIXEL_WIDTH_ITEM, CCD_INFO_PIXEL_WIDTH_ITEM_NAME, "Pixel width (um)", 0, 0, 0, 0);
			indigo_init_number_item(CCD_INFO_PIXEL_HEIGHT_ITEM, CCD_INFO_PIXEL_HEIGHT_ITEM_NAME, "Pixel height (um)", 0, 0, 0, 0);
			indigo_init_number_item(CCD_INFO_BITS_PER_PIXEL_ITEM, CCD_INFO_BITS_PER_PIXEL_ITEM_NAME, "Bits/pixel", 0, 0, 0, 0);
			// -------------------------------------------------------------------------------- CCD_LENS
			CCD_LENS_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_LENS_PROPERTY_NAME, CCD_MAIN_GROUP, "Lens profile", INDIGO_IDLE_STATE, INDIGO_RW_PERM, 3);
			if (CCD_LENS_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_LENS_APERTURE_ITEM, CCD_LENS_APERTURE_ITEM_NAME, "Aperture (cm)", 0, 2000, 1, 0);
			indigo_init_number_item(CCD_LENS_FOCAL_LENGTH_ITEM, CCD_LENS_FOCAL_LENGTH_ITEM_NAME, "Focal length (cm)", 0, 10000, 5, 0);
			indigo_init_number_item(CCD_LENS_PHYSICAL_LENGTH_ITEM, CCD_LENS_PHYSICAL_LENGTH_ITEM_NAME, "Physical length (cm)", 0, 10000, 5, 0);
			// -------------------------------------------------------------------------------- CCD_UPLOAD_MODE
			CCD_UPLOAD_MODE_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_MAIN_GROUP, "Image upload", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 4);
			if (CCD_UPLOAD_MODE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_switch_item(CCD_UPLOAD_MODE_CLIENT_ITEM, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME, "Upload to client", true);
			indigo_init_switch_item(CCD_UPLOAD_MODE_LOCAL_ITEM, CCD_UPLOAD_MODE_LOCAL_ITEM_NAME, "Save on server", false);
			indigo_init_switch_item(CCD_UPLOAD_MODE_BOTH_ITEM, CCD_UPLOAD_MODE_BOTH_ITEM_NAME, "Upload and save", false);
			indigo_init_switch_item(CCD_UPLOAD_MODE_NONE_ITEM, CCD_UPLOAD_MODE_NONE_ITEM_NAME, "None", false);
			CCD_UPLOAD_MODE_PROPERTY->count = 3;
			// -------------------------------------------------------------------------------- CCD_PREVIEW
			CCD_PREVIEW_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_PREVIEW_PROPERTY_NAME, CCD_MAIN_GROUP, "Enable preview", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 3);
			if (CCD_PREVIEW_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_switch_item(CCD_PREVIEW_DISABLED_ITEM, CCD_PREVIEW_DISABLED_ITEM_NAME, "Disabled", true);
			indigo_init_switch_item(CCD_PREVIEW_ENABLED_ITEM, CCD_PREVIEW_ENABLED_ITEM_NAME, "Enabled", false);
			indigo_init_switch_item(CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM, CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM_NAME, "Enabled with histogram", false);
			// -------------------------------------------------------------------------------- CCD_LOCAL_MODE
			CCD_LOCAL_MODE_PROPERTY = indigo_init_text_property(NULL, device->name, CCD_LOCAL_MODE_PROPERTY_NAME, CCD_MAIN_GROUP, "Save on server", INDIGO_OK_STATE, INDIGO_RW_PERM, 4);
			if (CCD_LOCAL_MODE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_text_item_raw(CCD_LOCAL_MODE_DIR_ITEM, CCD_LOCAL_MODE_DIR_ITEM_NAME, "Directory", default_image_path);
			indigo_init_text_item(CCD_LOCAL_MODE_PREFIX_ITEM, CCD_LOCAL_MODE_PREFIX_ITEM_NAME, "File name template", "IMAGE_XXX");
			indigo_init_text_item(CCD_LOCAL_MODE_OBJECT_ITEM, CCD_LOCAL_MODE_OBJECT_ITEM_NAME, "Object name", "");
			indigo_init_text_item(CCD_LOCAL_MODE_SUBDIR_ITEM, CCD_LOCAL_MODE_SUBDIR_ITEM_NAME, "Subfolder template", "");
			// -------------------------------------------------------------------------------- CCD_MODE
			CCD_MODE_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_MODE_PROPERTY_NAME, CCD_MAIN_GROUP, "Capture mode", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 256);
			if (CCD_MODE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_MODE_PROPERTY->count = 1;
			CCD_MODE_PROPERTY->perm = INDIGO_RW_PERM;
			indigo_init_switch_item(CCD_MODE_ITEM, "DEFAULT_MODE", "Default mode", true);
			// -------------------------------------------------------------------------------- CCD_READ_MODE
			CCD_READ_MODE_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_READ_MODE_PROPERTY_NAME, CCD_IMAGE_GROUP, "Read mode", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
			if (CCD_READ_MODE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_switch_item(CCD_READ_MODE_HIGH_SPEED_ITEM, CCD_READ_MODE_HIGH_SPEED_ITEM_NAME, "High speed", false);
			indigo_init_switch_item(CCD_READ_MODE_LOW_NOISE_ITEM, CCD_READ_MODE_LOW_NOISE_ITEM_NAME, "Low noise", true);
			CCD_READ_MODE_PROPERTY->hidden = true;
			// -------------------------------------------------------------------------------- CCD_EXPOSURE
			CCD_EXPOSURE_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_MAIN_GROUP, "Start exposure", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (CCD_EXPOSURE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_EXPOSURE_ITEM, CCD_EXPOSURE_ITEM_NAME, "Start exposure", 0, 10000, 1, 0);
			strcpy(CCD_EXPOSURE_ITEM->number.format, "%g");
			// -------------------------------------------------------------------------------- CCD_STREAMING
			CCD_STREAMING_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_STREAMING_PROPERTY_NAME, CCD_MAIN_GROUP, "Start streaming", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
			if (CCD_STREAMING_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_STREAMING_EXPOSURE_ITEM, CCD_STREAMING_EXPOSURE_ITEM_NAME, "Shutter time", 0, 10000, 1, 0);
			indigo_init_number_item(CCD_STREAMING_COUNT_ITEM, CCD_STREAMING_COUNT_ITEM_NAME, "Frame count", -1, 100000, 1, -1);
			strcpy(CCD_STREAMING_EXPOSURE_ITEM->number.format, "%g");
			CCD_STREAMING_PROPERTY->hidden = true;
			// -------------------------------------------------------------------------------- CCD_STREAMING_SETTINGS
			CCD_STREAMING_SETTINGS_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_STREAMING_SETTINGS_PROPERTY_NAME, CCD_MAIN_GROUP, "Streaming settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (CCD_STREAMING_SETTINGS_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM, CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM_NAME, "Update limit (fps)", 0, 1000, 1, 0);
			CCD_STREAMING_SETTINGS_PROPERTY->hidden = true;
			// -------------------------------------------------------------------------------- CCD_FPS
			CCD_FPS_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_FPS_PROPERTY_NAME, CCD_IMAGE_GROUP, "Framerate", INDIGO_OK_STATE, INDIGO_RO_PERM, 1);
			if (CCD_FPS_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_FPS_ITEM, CCD_FPS_ITEM_NAME, "Framerate", 0, 10000, 0, 0);
			// -------------------------------------------------------------------------------- CCD_ABORT_EXPOSURE
			CCD_ABORT_EXPOSURE_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_ABORT_EXPOSURE_PROPERTY_NAME, CCD_MAIN_GROUP, "Abort exposure", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
			if (CCD_ABORT_EXPOSURE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_switch_item(CCD_ABORT_EXPOSURE_ITEM, CCD_ABORT_EXPOSURE_ITEM_NAME, "Abort exposure", false);
			// -------------------------------------------------------------------------------- CCD_FRAME
			CCD_FRAME_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_FRAME_PROPERTY_NAME, CCD_IMAGE_GROUP, "Frame size", INDIGO_OK_STATE, INDIGO_RW_PERM, 5);
			if (CCD_FRAME_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_FRAME_LEFT_ITEM, CCD_FRAME_LEFT_ITEM_NAME, "Left", 0, 0, 1, 0);
			indigo_init_number_item(CCD_FRAME_TOP_ITEM, CCD_FRAME_TOP_ITEM_NAME, "Top", 0, 0, 1, 0);
			indigo_init_number_item(CCD_FRAME_WIDTH_ITEM, CCD_FRAME_WIDTH_ITEM_NAME, "Width", 0, 0, 1, 0);
			indigo_init_number_item(CCD_FRAME_HEIGHT_ITEM, CCD_FRAME_HEIGHT_ITEM_NAME, "Height", 0, 0, 1, 0);
			indigo_init_number_item(CCD_FRAME_BITS_PER_PIXEL_ITEM, CCD_FRAME_BITS_PER_PIXEL_ITEM_NAME, "Bits per pixel", 16, 16, 0, 16);
			// -------------------------------------------------------------------------------- CCD_BIN
			CCD_BIN_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_BIN_PROPERTY_NAME, CCD_IMAGE_GROUP, "Binning", INDIGO_OK_STATE, INDIGO_RO_PERM, 2);
			if (CCD_BIN_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_BIN_HORIZONTAL_ITEM, CCD_BIN_HORIZONTAL_ITEM_NAME, "Horizontal binning", 0, 1, 1, 1);
			indigo_init_number_item(CCD_BIN_VERTICAL_ITEM, CCD_BIN_VERTICAL_ITEM_NAME, "Vertical binning", 0, 1, 1, 1);
			// -------------------------------------------------------------------------------- CCD_GAIN
			CCD_GAIN_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_GAIN_PROPERTY_NAME, CCD_MAIN_GROUP, "Gain", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (CCD_GAIN_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_GAIN_PROPERTY->hidden = true;
			indigo_init_number_item(CCD_GAIN_ITEM, CCD_GAIN_ITEM_NAME, "Gain", 0, 500, 1, 100);
			// -------------------------------------------------------------------------------- CCD_EGAIN
			CCD_EGAIN_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_EGAIN_PROPERTY_NAME, CCD_MAIN_GROUP, "Electrons per A/D unit", INDIGO_OK_STATE, INDIGO_RO_PERM, 1);
			if (CCD_EGAIN_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_EGAIN_PROPERTY->hidden = true;
			indigo_init_number_item(CCD_EGAIN_ITEM, CCD_EGAIN_ITEM_NAME, "E-gain (e-/ADU)", 0, 10000, 0, 0);
			// -------------------------------------------------------------------------------- CCD_OFFSET
			CCD_OFFSET_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_OFFSET_PROPERTY_NAME, CCD_MAIN_GROUP, "Offset", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (CCD_OFFSET_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_OFFSET_PROPERTY->hidden = true;
			indigo_init_number_item(CCD_OFFSET_ITEM, CCD_OFFSET_ITEM_NAME, "Offset", 0, 10000, 1, 0);
			// -------------------------------------------------------------------------------- CCD_GAMMA
			CCD_GAMMA_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_GAMMA_PROPERTY_NAME, CCD_MAIN_GROUP, "Gamma", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (CCD_GAMMA_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_GAMMA_PROPERTY->hidden = true;
			indigo_init_number_item(CCD_GAMMA_ITEM, CCD_GAMMA_ITEM_NAME, "Gamma", 0.5, 2.0, 0.1, 1);
			// -------------------------------------------------------------------------------- CCD_FRAME_TYPE
			CCD_FRAME_TYPE_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_FRAME_TYPE_PROPERTY_NAME, CCD_IMAGE_GROUP, "Frame type", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 5);
			if (CCD_FRAME_TYPE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_switch_item(CCD_FRAME_TYPE_LIGHT_ITEM, CCD_FRAME_TYPE_LIGHT_ITEM_NAME, "Light", true);
			indigo_init_switch_item(CCD_FRAME_TYPE_BIAS_ITEM, CCD_FRAME_TYPE_BIAS_ITEM_NAME, "Bias", false);
			indigo_init_switch_item(CCD_FRAME_TYPE_DARK_ITEM, CCD_FRAME_TYPE_DARK_ITEM_NAME, "Dark", false);
			indigo_init_switch_item(CCD_FRAME_TYPE_FLAT_ITEM, CCD_FRAME_TYPE_FLAT_ITEM_NAME, "Flat", false);
			indigo_init_switch_item(CCD_FRAME_TYPE_DARKFLAT_ITEM, CCD_FRAME_TYPE_DARKFLAT_ITEM_NAME, "Dark Flat", false);
			// -------------------------------------------------------------------------------- CCD_IMAGE_FORMAT
			CCD_IMAGE_FORMAT_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_GROUP, "Image format", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 7);
			if (CCD_IMAGE_FORMAT_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_switch_item(CCD_IMAGE_FORMAT_FITS_ITEM, CCD_IMAGE_FORMAT_FITS_ITEM_NAME, "FITS format", true);
			indigo_init_switch_item(CCD_IMAGE_FORMAT_XISF_ITEM, CCD_IMAGE_FORMAT_XISF_ITEM_NAME, "XISF format", false);
			indigo_init_switch_item(CCD_IMAGE_FORMAT_RAW_ITEM, CCD_IMAGE_FORMAT_RAW_ITEM_NAME, "Raw data", false);
			indigo_init_switch_item(CCD_IMAGE_FORMAT_JPEG_ITEM, CCD_IMAGE_FORMAT_JPEG_ITEM_NAME, "JPEG format", false);
			indigo_init_switch_item(CCD_IMAGE_FORMAT_TIFF_ITEM, CCD_IMAGE_FORMAT_TIFF_ITEM_NAME, "TIFF format", false);
			indigo_init_switch_item(CCD_IMAGE_FORMAT_JPEG_AVI_ITEM, CCD_IMAGE_FORMAT_JPEG_AVI_ITEM_NAME, "JPEG + AVI format", false);
			indigo_init_switch_item(CCD_IMAGE_FORMAT_RAW_SER_ITEM, CCD_IMAGE_FORMAT_RAW_SER_ITEM_NAME, "RAW + SER format", false);
			CCD_IMAGE_FORMAT_PROPERTY->count = 5;
			// -------------------------------------------------------------------------------- CCD_IMAGE
			CCD_IMAGE_PROPERTY = indigo_init_blob_property(NULL, device->name, CCD_IMAGE_PROPERTY_NAME, CCD_IMAGE_GROUP, "Image data", INDIGO_OK_STATE, 1);
			if (CCD_IMAGE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_blob_item(CCD_IMAGE_ITEM, CCD_IMAGE_ITEM_NAME, "Image data");
			// -------------------------------------------------------------------------------- CCD_PREVIEW_IMAGE
			CCD_PREVIEW_IMAGE_PROPERTY = indigo_init_blob_property(NULL, device->name, CCD_PREVIEW_IMAGE_PROPERTY_NAME, CCD_IMAGE_GROUP, "Preview image data", INDIGO_OK_STATE, 1);
			if (CCD_PREVIEW_IMAGE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_PREVIEW_IMAGE_PROPERTY->hidden = true;
			indigo_init_blob_item(CCD_PREVIEW_IMAGE_ITEM, CCD_PREVIEW_IMAGE_ITEM_NAME, "Image data");
			// -------------------------------------------------------------------------------- CCD_PREVIEW_HISTOGRAM
			CCD_PREVIEW_HISTOGRAM_PROPERTY = indigo_init_blob_property(NULL, device->name, CCD_PREVIEW_HISTOGRAM_PROPERTY_NAME, CCD_IMAGE_GROUP, "Preview image histogram", INDIGO_OK_STATE, 1);
			if (CCD_PREVIEW_HISTOGRAM_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_PREVIEW_HISTOGRAM_PROPERTY->hidden = true;
			indigo_init_blob_item(CCD_PREVIEW_HISTOGRAM_ITEM, CCD_PREVIEW_HISTOGRAM_ITEM_NAME, "Image data");
			// -------------------------------------------------------------------------------- CCD_LOCAL_FILE
			CCD_IMAGE_FILE_PROPERTY = indigo_init_text_property(NULL, device->name, CCD_IMAGE_FILE_PROPERTY_NAME, CCD_IMAGE_GROUP, "Image file info", INDIGO_OK_STATE, INDIGO_RO_PERM, 1);
			if (CCD_IMAGE_FILE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_text_item(CCD_IMAGE_FILE_ITEM, CCD_IMAGE_FILE_ITEM_NAME, "Filename", "None");
			// -------------------------------------------------------------------------------- CCD_COOLER
			CCD_COOLER_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_COOLER_PROPERTY_NAME, CCD_COOLER_GROUP, "Cooler status", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
			if (CCD_COOLER_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_COOLER_PROPERTY->hidden = true;
			indigo_init_switch_item(CCD_COOLER_ON_ITEM, CCD_COOLER_ON_ITEM_NAME, "On", false);
			indigo_init_switch_item(CCD_COOLER_OFF_ITEM, CCD_COOLER_OFF_ITEM_NAME, "Off", true);
			// -------------------------------------------------------------------------------- CCD_COOLER_POWER
			CCD_COOLER_POWER_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_COOLER_POWER_PROPERTY_NAME, CCD_COOLER_GROUP, "Cooler power", INDIGO_OK_STATE, INDIGO_RO_PERM, 1);
			if (CCD_COOLER_POWER_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_COOLER_POWER_PROPERTY->hidden = true;
			indigo_init_number_item(CCD_COOLER_POWER_ITEM, CCD_COOLER_POWER_ITEM_NAME, "Power (%)", 0, 100, 1, 0);
			// -------------------------------------------------------------------------------- CCD_TEMPERATURE
			CCD_TEMPERATURE_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_TEMPERATURE_PROPERTY_NAME, CCD_COOLER_GROUP, "Sensor temperature", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (CCD_TEMPERATURE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_TEMPERATURE_PROPERTY->hidden = true;
			indigo_init_number_item(CCD_TEMPERATURE_ITEM, CCD_TEMPERATURE_ITEM_NAME, "Temperature (\u00B0C)", -50, 50, 1, 0);
			// -------------------------------------------------------------------------------- CCD_FITS_HEADERS
			CCD_FITS_HEADERS_PROPERTY = indigo_init_text_property(NULL, device->name, CCD_FITS_HEADERS_PROPERTY_NAME, CCD_IMAGE_GROUP, "FITS headers", INDIGO_OK_STATE, INDIGO_RO_PERM, 0);
			if (CCD_FITS_HEADERS_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			// -------------------------------------------------------------------------------- CCD_SET_FITS_HEADER
			CCD_SET_FITS_HEADER_PROPERTY = indigo_init_text_property(NULL, device->name, CCD_SET_FITS_HEADER_PROPERTY_NAME, CCD_IMAGE_GROUP, "Set FITS header", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
			if (CCD_SET_FITS_HEADER_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_text_item(CCD_SET_FITS_HEADER_NAME_ITEM, CCD_SET_FITS_HEADER_KEYWORD_ITEM_NAME, "Keyword", "");
			indigo_init_text_item(CCD_SET_FITS_HEADER_VALUE_ITEM, CCD_SET_FITS_HEADER_VALUE_ITEM_NAME, "Value", "");
			// -------------------------------------------------------------------------------- CCD_REMOVE_FITS_HEADER
			CCD_REMOVE_FITS_HEADER_PROPERTY = indigo_init_text_property(NULL, device->name, CCD_REMOVE_FITS_HEADERS_PROPERTY_NAME, CCD_IMAGE_GROUP, "Remove FITS header", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (CCD_REMOVE_FITS_HEADER_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_text_item(CCD_REMOVE_FITS_HEADER_NAME_ITEM, CCD_REMOVE_FITS_HEADER_KEYWORD_ITEM_NAME, "Keyword", "");
			// -------------------------------------------------------------------------------- CCD_JPEG_SETTINGS
			CCD_JPEG_SETTINGS_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_JPEG_SETTINGS_PROPERTY_NAME, CCD_IMAGE_GROUP, "JPEG Settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 4);
			if (CCD_JPEG_SETTINGS_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_number_item(CCD_JPEG_SETTINGS_QUALITY_ITEM, CCD_JPEG_SETTINGS_QUALITY_ITEM_NAME, "Conversion quality", 10, 100, 1, 90);
			indigo_init_number_item(CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM, CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM_NAME, "Target mean background", 0, 1, 0.05, ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_NORMAL].target_background);
			indigo_init_number_item(CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM, CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM_NAME, "Clipping point", -3, 0, 0.1, ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_NORMAL].clipping_point);
			indigo_init_number_item(CCD_JPEG_SETTINGS_REF_CHANNEL_ITEM, CCD_JPEG_SETTINGS_REF_CHANNEL_ITEM_NAME, "Reference channel (0=AWB, 1=R, 2=G, 3=B)", 0, 3, 1, 0);
			// -------------------------------------------------------------------------------- CCD_RBI_FLUSH_ENABLE
			CCD_JPEG_STRETCH_PRESETS_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_JPEG_STRETCH_PRESETS_PROPERTY_NAME, CCD_IMAGE_GROUP, "JPEG Stretching Presets", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 4);
			if (CCD_JPEG_STRETCH_PRESETS_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_switch_item(CCD_JPEG_STRETCH_PRESETS_SLIGHT_ITEM, CCD_JPEG_STRETCH_PRESETS_SLIGHT_ITEM_NAME, "Slight", false);
			indigo_init_switch_item(CCD_JPEG_STRETCH_PRESETS_MODERATE_ITEM, CCD_JPEG_STRETCH_PRESETS_MODERATE_ITEM_NAME, "Moderate", false);
			indigo_init_switch_item(CCD_JPEG_STRETCH_PRESETS_NORMAL_ITEM, CCD_JPEG_STRETCH_PRESETS_NORMAL_ITEM_NAME, "Normal", true);
			indigo_init_switch_item(CCD_JPEG_STRETCH_PRESETS_HARD_ITEM, CCD_JPEG_STRETCH_PRESETS_HARD_ITEM_NAME, "Hard", false);
			// -------------------------------------------------------------------------------- CCD_RBI_FLUSH_ENABLE
			CCD_RBI_FLUSH_ENABLE_PROPERTY = indigo_init_switch_property(NULL, device->name, CCD_RBI_FLUSH_ENABLE_PROPERTY_NAME, CCD_ADVANCED_GROUP, "RBI flush", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
			if (CCD_RBI_FLUSH_ENABLE_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_RBI_FLUSH_ENABLE_PROPERTY->hidden = true;
			indigo_init_switch_item(CCD_RBI_FLUSH_ENABLED_ITEM, CCD_RBI_FLUSH_ENABLED_ITEM_NAME, "Enabled", false);
			indigo_init_switch_item(CCD_RBI_FLUSH_DISABLED_ITEM, CCD_RBI_FLUSH_DISABLED_ITEM_NAME, "Disabled", true);
			// -------------------------------------------------------------------------------- FLI_RBI_FLUSH
			CCD_RBI_FLUSH_PROPERTY = indigo_init_number_property(NULL, device->name, CCD_RBI_FLUSH_PROPERTY_NAME, CCD_ADVANCED_GROUP, "RBI flush params", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
			if (CCD_RBI_FLUSH_PROPERTY == NULL) {
				return INDIGO_FAILED;
			}
			CCD_RBI_FLUSH_PROPERTY->hidden = true;
			indigo_init_number_item(CCD_RBI_FLUSH_EXPOSURE_ITEM, CCD_RBI_FLUSH_EXPOSURE_ITEM_NAME, "NIR flood time (s)", 0, 16, 0, 1);
			indigo_init_number_item(CCD_RBI_FLUSH_COUNT_ITEM, CCD_RBI_FLUSH_COUNT_ITEM_NAME, "Number of flushes", 1, 10, 1, 3);
			// --------------------------------------------------------------------------------
			CCD_CONTEXT->countdown_canceled = false;
			CCD_CONTEXT->countdown_enabled = false;
			CCD_CONTEXT->countdown_endtime = 0;
			return INDIGO_OK;
		}
	}
	return INDIGO_FAILED;
}

indigo_result indigo_ccd_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_INFO_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_LENS_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_LOCAL_MODE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_IMAGE_FILE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_MODE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_READ_MODE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_EXPOSURE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_STREAMING_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_STREAMING_SETTINGS_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_FPS_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_ABORT_EXPOSURE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_FRAME_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_BIN_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_OFFSET_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_GAIN_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_EGAIN_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_GAMMA_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_FRAME_TYPE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_IMAGE_FORMAT_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_UPLOAD_MODE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_PREVIEW_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_IMAGE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_PREVIEW_IMAGE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_PREVIEW_HISTOGRAM_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_COOLER_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_COOLER_POWER_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_TEMPERATURE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_FITS_HEADERS_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_SET_FITS_HEADER_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_REMOVE_FITS_HEADER_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_JPEG_SETTINGS_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_JPEG_STRETCH_PRESETS_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_RBI_FLUSH_ENABLE_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(CCD_RBI_FLUSH_PROPERTY);
	}
	return indigo_device_enumerate_properties(device, client, property);
}

indigo_result indigo_ccd_exposure_setup(indigo_device *device) {
	if (CCD_EXPOSURE_PROPERTY->state == INDIGO_BUSY_STATE) {
		stop_countdown(device);
		if (CCD_UPLOAD_MODE_LOCAL_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
			if (CCD_IMAGE_FILE_PROPERTY->state != INDIGO_BUSY_STATE) {
				CCD_IMAGE_FILE_PROPERTY->state = INDIGO_BUSY_STATE;
				indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, NULL);
			}
		}
		if (CCD_UPLOAD_MODE_CLIENT_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
			if (CCD_IMAGE_PROPERTY->state != INDIGO_BUSY_STATE) {
				CCD_IMAGE_PROPERTY->state = INDIGO_BUSY_STATE;
				indigo_update_property(device, CCD_IMAGE_PROPERTY, NULL);
			}
		}
		if (CCD_EXPOSURE_ITEM->number.value >= 1) {
			CCD_CONTEXT->countdown_endtime = indigo_monotonic_time() + CCD_EXPOSURE_ITEM->number.target;
			schedule_countdown_task(device, 0);
		}
	}
	return INDIGO_OK;
}

indigo_result indigo_ccd_failure_cleanup(indigo_device *device) {
	device->dont_update = false;
	if (CCD_IMAGE_PROPERTY->state == INDIGO_BUSY_STATE) {
		CCD_IMAGE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_IMAGE_PROPERTY, NULL);
	}
	if (CCD_PREVIEW_IMAGE_PROPERTY->state == INDIGO_BUSY_STATE) {
		CCD_PREVIEW_IMAGE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_PREVIEW_IMAGE_PROPERTY, NULL);
	}
	if (CCD_PREVIEW_HISTOGRAM_PROPERTY->state == INDIGO_BUSY_STATE) {
		CCD_PREVIEW_HISTOGRAM_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
	}
	if (CCD_IMAGE_FILE_PROPERTY->state == INDIGO_BUSY_STATE) {
		CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, NULL);
	}
	return INDIGO_OK;
}

indigo_result indigo_ccd_abort_exposure_cleanup(indigo_device *device) {
	indigo_ccd_failure_cleanup(device);
	if (CCD_EXPOSURE_PROPERTY->state == INDIGO_BUSY_STATE) {
		CCD_EXPOSURE_PROPERTY->state = INDIGO_ALERT_STATE;
		stop_countdown(device);
		CCD_EXPOSURE_ITEM->number.value = 0;
		indigo_update_property(device, CCD_EXPOSURE_PROPERTY, NULL);
		CCD_ABORT_EXPOSURE_PROPERTY->state = INDIGO_OK_STATE;
	} else if (CCD_STREAMING_PROPERTY->state == INDIGO_BUSY_STATE) {
		if (CCD_STREAMING_COUNT_ITEM->number.target < 0) {
			CCD_STREAMING_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			CCD_STREAMING_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		CCD_STREAMING_COUNT_ITEM->number.value = 0;
		CCD_STREAMING_EXPOSURE_ITEM->number.value = 0;
		indigo_update_property(device, CCD_STREAMING_PROPERTY, NULL);
		CCD_ABORT_EXPOSURE_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		CCD_ABORT_EXPOSURE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	CCD_ABORT_EXPOSURE_ITEM->sw.value = false;
	indigo_update_property(device, CCD_ABORT_EXPOSURE_PROPERTY, NULL);
	return INDIGO_OK;
}

// reads the placeholder at p ('%' and its token, with an optional digit or '.'/'-' modifier) and returns its length
static size_t file_name_placeholder(const char *p, char *token, char *modifier) {
	*token = p[1];
	*modifier = 0;
	if ((isdigit((unsigned char)p[1]) && p[2] && strchr("EtTSI", p[2])) || ((p[1] == '.' || p[1] == '-') && p[2] && strchr("DNHdh", p[2]))) {
		*modifier = p[1];
		*token = p[2];
		return 3;
	}
	return 2;
}

// SUBDIR is a folder relative to DIR: '/' and '\\' separate folders and are stored as '/', repeated and trailing separators are dropped;
// an absolute path, a drive letter, a leading separator, a '.' or '..' segment and the counter and content placeholders %nS, %I and %M are refused
static bool normalize_subdir(char *subdir) {
	if (subdir[0] == '/' || subdir[0] == '\\' || (isalpha((unsigned char)subdir[0]) && subdir[1] == ':')) {
		return false;
	}
	for (const char *p = subdir; *p; p++) {
		if (*p == '%') {
			char token, modifier;
			file_name_placeholder(p, &token, &modifier);
			if ((token == 'S' && modifier) || token == 'I' || token == 'M') {
				return false;
			}
		}
	}
	char *out = subdir;
	for (char *p = subdir; *p;) {
		if (*p == '/' || *p == '\\') {
			p++;
			continue;
		}
		size_t length = strcspn(p, "/\\");
		if ((length == 1 && p[0] == '.') || (length == 2 && p[0] == '.' && p[1] == '.')) {
			return false;
		}
		if (out != subdir) {
			*out++ = '/';
		}
		memmove(out, p, length);
		out += length;
		p += length;
	}
	*out = 0;
	return true;
}

indigo_result indigo_ccd_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CONNECTION
		if (IS_CONNECTED) {
			CCD_ABORT_EXPOSURE_ITEM->sw.value = false;
			CCD_ABORT_EXPOSURE_PROPERTY->state = INDIGO_OK_STATE;
			indigo_define_property(device, CCD_INFO_PROPERTY, NULL);
			indigo_define_property(device, CCD_LENS_PROPERTY, NULL);
			indigo_define_property(device, CCD_UPLOAD_MODE_PROPERTY, NULL);
			indigo_define_property(device, CCD_PREVIEW_PROPERTY, NULL);
			indigo_define_property(device, CCD_LOCAL_MODE_PROPERTY, NULL);
			indigo_define_property(device, CCD_MODE_PROPERTY, NULL);
			indigo_define_property(device, CCD_READ_MODE_PROPERTY, NULL);
			indigo_define_property(device, CCD_EXPOSURE_PROPERTY, NULL);
			indigo_define_property(device, CCD_STREAMING_PROPERTY, NULL);
			indigo_define_property(device, CCD_STREAMING_SETTINGS_PROPERTY, NULL);
			indigo_define_property(device, CCD_FPS_PROPERTY, NULL);
			indigo_define_property(device, CCD_ABORT_EXPOSURE_PROPERTY, NULL);
			indigo_define_property(device, CCD_FRAME_PROPERTY, NULL);
			indigo_define_property(device, CCD_BIN_PROPERTY, NULL);
			indigo_define_property(device, CCD_OFFSET_PROPERTY, NULL);
			indigo_define_property(device, CCD_GAIN_PROPERTY, NULL);
			indigo_define_property(device, CCD_EGAIN_PROPERTY, NULL);
			indigo_define_property(device, CCD_GAMMA_PROPERTY, NULL);
			indigo_define_property(device, CCD_FRAME_TYPE_PROPERTY, NULL);
			indigo_define_property(device, CCD_IMAGE_FORMAT_PROPERTY, NULL);
			indigo_define_property(device, CCD_IMAGE_FILE_PROPERTY, NULL);
			indigo_define_property(device, CCD_IMAGE_PROPERTY, NULL);
			indigo_define_property(device, CCD_PREVIEW_IMAGE_PROPERTY, NULL);
			indigo_define_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
			indigo_define_property(device, CCD_COOLER_PROPERTY, NULL);
			indigo_define_property(device, CCD_COOLER_POWER_PROPERTY, NULL);
			indigo_define_property(device, CCD_TEMPERATURE_PROPERTY, NULL);
			indigo_define_property(device, CCD_FITS_HEADERS_PROPERTY, NULL);
			indigo_define_property(device, CCD_SET_FITS_HEADER_PROPERTY, NULL);
			indigo_define_property(device, CCD_REMOVE_FITS_HEADER_PROPERTY, NULL);
			indigo_define_property(device, CCD_JPEG_SETTINGS_PROPERTY, NULL);
			indigo_define_property(device, CCD_JPEG_STRETCH_PRESETS_PROPERTY, NULL);
			indigo_define_property(device, CCD_RBI_FLUSH_ENABLE_PROPERTY, NULL);
			indigo_define_property(device, CCD_RBI_FLUSH_PROPERTY, NULL);
			stop_countdown(device);
			CCD_CONTEXT->countdown_enabled = true;
		} else {
			indigo_ccd_suspend_countdown(device);
			CCD_STREAMING_COUNT_ITEM->number.value = 0;
			CCD_EXPOSURE_ITEM->number.value = 0;
			CCD_STREAMING_PROPERTY->state = INDIGO_OK_STATE;
			CCD_EXPOSURE_PROPERTY->state = INDIGO_OK_STATE;
			CCD_IMAGE_PROPERTY->state = INDIGO_OK_STATE;
			CCD_COOLER_POWER_PROPERTY->state = INDIGO_OK_STATE;
			CCD_TEMPERATURE_PROPERTY->state = INDIGO_OK_STATE;
			indigo_delete_property(device, CCD_INFO_PROPERTY, NULL);
			indigo_delete_property(device, CCD_LENS_PROPERTY, NULL);
			indigo_delete_property(device, CCD_UPLOAD_MODE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_PREVIEW_PROPERTY, NULL);
			indigo_delete_property(device, CCD_LOCAL_MODE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_MODE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_READ_MODE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_EXPOSURE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_STREAMING_PROPERTY, NULL);
			indigo_delete_property(device, CCD_STREAMING_SETTINGS_PROPERTY, NULL);
			indigo_delete_property(device, CCD_FPS_PROPERTY, NULL);
			indigo_delete_property(device, CCD_ABORT_EXPOSURE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_FRAME_PROPERTY, NULL);
			indigo_delete_property(device, CCD_BIN_PROPERTY, NULL);
			indigo_delete_property(device, CCD_OFFSET_PROPERTY, NULL);
			indigo_delete_property(device, CCD_GAIN_PROPERTY, NULL);
			indigo_delete_property(device, CCD_EGAIN_PROPERTY, NULL);
			indigo_delete_property(device, CCD_GAMMA_PROPERTY, NULL);
			indigo_delete_property(device, CCD_FRAME_TYPE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_IMAGE_FORMAT_PROPERTY, NULL);
			indigo_delete_property(device, CCD_IMAGE_FILE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_IMAGE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_PREVIEW_IMAGE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
			indigo_delete_property(device, CCD_COOLER_PROPERTY, NULL);
			indigo_delete_property(device, CCD_COOLER_POWER_PROPERTY, NULL);
			indigo_delete_property(device, CCD_TEMPERATURE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_FITS_HEADERS_PROPERTY, NULL);
			indigo_delete_property(device, CCD_SET_FITS_HEADER_PROPERTY, NULL);
			indigo_delete_property(device, CCD_REMOVE_FITS_HEADER_PROPERTY, NULL);
			indigo_delete_property(device, CCD_JPEG_SETTINGS_PROPERTY, NULL);
			indigo_delete_property(device, CCD_JPEG_STRETCH_PRESETS_PROPERTY, NULL);
			indigo_delete_property(device, CCD_RBI_FLUSH_ENABLE_PROPERTY, NULL);
			indigo_delete_property(device, CCD_RBI_FLUSH_PROPERTY, NULL);
		}
	} else if (indigo_property_match(CONFIG_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CONFIG
		if (indigo_switch_match(CONFIG_SAVE_ITEM, property)) {
			indigo_save_property(device, NULL, CCD_LENS_PROPERTY);
			indigo_save_property(device, NULL, CCD_MODE_PROPERTY);
			indigo_save_property(device, NULL, CCD_READ_MODE_PROPERTY);
			indigo_save_property(device, NULL, CCD_UPLOAD_MODE_PROPERTY);
			// SUBDIR is not persistent, the configuration never keeps the folder of a task
			indigo_property *local_mode = indigo_copy_property(NULL, CCD_LOCAL_MODE_PROPERTY);
			indigo_item *subdir = indigo_get_item(local_mode, CCD_LOCAL_MODE_SUBDIR_ITEM_NAME);
			if (subdir != NULL) {
				indigo_set_text_item_value(subdir, "");
			}
			indigo_save_property(device, NULL, local_mode);
			indigo_release_property(local_mode);
			indigo_save_property(device, NULL, CCD_FRAME_PROPERTY);
			indigo_save_property(device, NULL, CCD_BIN_PROPERTY);
			indigo_save_property(device, NULL, CCD_OFFSET_PROPERTY);
			indigo_save_property(device, NULL, CCD_GAMMA_PROPERTY);
			indigo_save_property(device, NULL, CCD_GAIN_PROPERTY);
			indigo_save_property(device, NULL, CCD_FRAME_TYPE_PROPERTY);
			char name_backup[INDIGO_VALUE_SIZE], value_backup[INDIGO_VALUE_SIZE];
			strcpy(name_backup, CCD_SET_FITS_HEADER_NAME_ITEM->text.value);
			strcpy(value_backup, CCD_SET_FITS_HEADER_VALUE_ITEM->text.value);
			for (int i = 0; i < CCD_FITS_HEADERS_PROPERTY->count; i++) {
				indigo_item *item = CCD_FITS_HEADERS_PROPERTY->items + i;
				strcpy(CCD_SET_FITS_HEADER_NAME_ITEM->text.value, item->name);
				strcpy(CCD_SET_FITS_HEADER_VALUE_ITEM->text.value, item->text.value);
				indigo_save_property(device, NULL, CCD_SET_FITS_HEADER_PROPERTY);
			}
			strcpy(CCD_SET_FITS_HEADER_NAME_ITEM->text.value, name_backup);
			strcpy(CCD_SET_FITS_HEADER_VALUE_ITEM->text.value,value_backup);
			indigo_save_property(device, NULL, CCD_JPEG_SETTINGS_PROPERTY);
			indigo_save_property(device, NULL, CCD_JPEG_STRETCH_PRESETS_PROPERTY);
			indigo_save_property(device, NULL, CCD_RBI_FLUSH_ENABLE_PROPERTY);
			indigo_save_property(device, NULL, CCD_RBI_FLUSH_PROPERTY);
		}
	} else if (indigo_property_match_changeable(CCD_LENS_PROPERTY, property)) {
		indigo_property_copy_values(CCD_LENS_PROPERTY, property, false);
		CCD_LENS_PROPERTY->state = INDIGO_OK_STATE;
		if (CCD_LENS_FOCAL_LENGTH_ITEM->number.value == 0 && CCD_LENS_APERTURE_ITEM->number.value == 0) {
			CCD_LENS_PROPERTY->state = INDIGO_IDLE_STATE;
		}
		indigo_update_property(device, CCD_LENS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_EXPOSURE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_EXPOSURE
		return indigo_ccd_exposure_setup(device);
	} else if (indigo_property_match_changeable(CCD_ABORT_EXPOSURE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_ABORT_EXPOSURE
		return indigo_ccd_abort_exposure_cleanup(device);
	} else if (indigo_property_match_changeable(CCD_FRAME_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_FRAME
		indigo_property_copy_values(CCD_FRAME_PROPERTY, property, false);
		CCD_FRAME_WIDTH_ITEM->number.value = ((int)CCD_FRAME_WIDTH_ITEM->number.value / (int)CCD_BIN_HORIZONTAL_ITEM->number.value) * (int)CCD_BIN_HORIZONTAL_ITEM->number.value;
		CCD_FRAME_HEIGHT_ITEM->number.value = ((int)CCD_FRAME_HEIGHT_ITEM->number.value / (int)CCD_BIN_VERTICAL_ITEM->number.value) * (int)CCD_BIN_VERTICAL_ITEM->number.value;
		CCD_FRAME_PROPERTY->state = INDIGO_OK_STATE;
		if (CCD_FRAME_LEFT_ITEM->number.value + CCD_FRAME_WIDTH_ITEM->number.value > CCD_INFO_WIDTH_ITEM->number.value) {
			CCD_FRAME_WIDTH_ITEM->number.value = CCD_INFO_WIDTH_ITEM->number.value - CCD_FRAME_LEFT_ITEM->number.value;
			CCD_FRAME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		if (CCD_FRAME_TOP_ITEM->number.value + CCD_FRAME_HEIGHT_ITEM->number.value > CCD_INFO_HEIGHT_ITEM->number.value) {
			CCD_FRAME_HEIGHT_ITEM->number.value = CCD_INFO_HEIGHT_ITEM->number.value - CCD_FRAME_TOP_ITEM->number.value;
			CCD_FRAME_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		indigo_update_property(device, CCD_FRAME_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_BIN_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_BIN
		indigo_property_copy_values(CCD_BIN_PROPERTY, property, false);
		char name[32];
		snprintf(name, 32, "BIN_%dx%d", (int)CCD_BIN_HORIZONTAL_ITEM->number.value, (int)CCD_BIN_VERTICAL_ITEM->number.value);
		for (int i = 0; i < CCD_MODE_PROPERTY->count; i++) {
			indigo_item *item = &CCD_MODE_PROPERTY->items[i];
			item->sw.value = !strcmp(item->name, name);
		}
		CCD_MODE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_MODE_PROPERTY, NULL);
		CCD_BIN_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_BIN_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_MODE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_MODE
		indigo_property_copy_values(CCD_MODE_PROPERTY, property, false);
		for (int i = 0; i < CCD_MODE_PROPERTY->count; i++) {
			indigo_item *item = &CCD_MODE_PROPERTY->items[i];
			if (item->sw.value) {
				int h, v;
				if (sscanf(item->name, "BIN_%dx%d", &h, &v) == 2) {
					CCD_BIN_HORIZONTAL_ITEM->number.value = CCD_BIN_HORIZONTAL_ITEM->number.target = h;
					CCD_BIN_VERTICAL_ITEM->number.value = CCD_BIN_VERTICAL_ITEM->number.target = v;
					CCD_FRAME_TOP_ITEM->number.value = CCD_FRAME_LEFT_ITEM->number.value = 0;
					CCD_FRAME_WIDTH_ITEM->number.value = ((int)CCD_INFO_WIDTH_ITEM->number.value / (int)CCD_BIN_HORIZONTAL_ITEM->number.value) * (int)CCD_BIN_HORIZONTAL_ITEM->number.value;
					CCD_FRAME_HEIGHT_ITEM->number.value = ((int)CCD_INFO_HEIGHT_ITEM->number.value / (int)CCD_BIN_VERTICAL_ITEM->number.value) * (int)CCD_BIN_VERTICAL_ITEM->number.value;
				}
				break;
			}
		}
		CCD_FRAME_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_FRAME_PROPERTY, NULL);
		CCD_BIN_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_BIN_PROPERTY, NULL);
		CCD_MODE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_MODE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_OFFSET_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_OFFSET
		indigo_property_copy_values(CCD_OFFSET_PROPERTY, property, false);
		CCD_OFFSET_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_OFFSET_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_READ_MODE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_READ_MODE
		indigo_property_copy_values(CCD_READ_MODE_PROPERTY, property, false);
		CCD_READ_MODE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_READ_MODE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_GAIN_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_GAIN
		indigo_property_copy_values(CCD_GAIN_PROPERTY, property, false);
		CCD_GAIN_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_GAIN_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_GAMMA_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_GAMMA
		indigo_property_copy_values(CCD_GAMMA_PROPERTY, property, false);
		CCD_GAMMA_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_GAMMA_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_FRAME_TYPE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_FRAME_TYPE
		indigo_property_copy_values(CCD_FRAME_TYPE_PROPERTY, property, false);
		CCD_FRAME_TYPE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_FRAME_TYPE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_IMAGE_FORMAT_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_IMAGE_FORMAT
		indigo_property_copy_values(CCD_IMAGE_FORMAT_PROPERTY, property, false);
		CCD_IMAGE_FORMAT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_IMAGE_FORMAT_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_UPLOAD_MODE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_IMAGE_UPLOAD_MODE
		indigo_property_copy_values(CCD_UPLOAD_MODE_PROPERTY, property, false);
		CCD_UPLOAD_MODE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_UPLOAD_MODE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_STREAMING_SETTINGS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_STREAMING_SETTINGS
		indigo_property_copy_values(CCD_STREAMING_SETTINGS_PROPERTY, property, false);
		CCD_STREAMING_SETTINGS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_STREAMING_SETTINGS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_PREVIEW_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_PREVIEW
		indigo_property_copy_values(CCD_PREVIEW_PROPERTY, property, false);
		if (CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value) {
			if (CCD_PREVIEW_IMAGE_PROPERTY->hidden) {
				CCD_PREVIEW_IMAGE_PROPERTY->hidden = false;
				indigo_define_property(device, CCD_PREVIEW_IMAGE_PROPERTY, NULL);
			}
			if (CCD_PREVIEW_HISTOGRAM_PROPERTY->hidden) {
				CCD_PREVIEW_HISTOGRAM_PROPERTY->hidden = false;
				indigo_define_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
			}
		} else if (CCD_PREVIEW_ENABLED_ITEM->sw.value) {
			if (CCD_PREVIEW_IMAGE_PROPERTY->hidden) {
				CCD_PREVIEW_IMAGE_PROPERTY->hidden = false;
				indigo_define_property(device, CCD_PREVIEW_IMAGE_PROPERTY, NULL);
			}
			if (!CCD_PREVIEW_HISTOGRAM_PROPERTY->hidden) {
				indigo_delete_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
				CCD_PREVIEW_HISTOGRAM_PROPERTY->hidden = true;
			}
		} else {
			if (!CCD_PREVIEW_IMAGE_PROPERTY->hidden) {
				indigo_delete_property(device, CCD_PREVIEW_IMAGE_PROPERTY, NULL);
				CCD_PREVIEW_IMAGE_PROPERTY->hidden = true;
			}
			if (!CCD_PREVIEW_HISTOGRAM_PROPERTY->hidden) {
				indigo_delete_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
				CCD_PREVIEW_HISTOGRAM_PROPERTY->hidden = true;
			}
		}
		CCD_PREVIEW_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_PREVIEW_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_LOCAL_MODE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_LOCAL_MODE
		char subdir[INDIGO_VALUE_SIZE];
		const char *message = NULL;
		INDIGO_COPY_VALUE(subdir, CCD_LOCAL_MODE_SUBDIR_ITEM->text.value);
		indigo_item *subdir_item = indigo_get_item(property, CCD_LOCAL_MODE_SUBDIR_ITEM_NAME);
		if (client != NULL && !strcmp(client->name, CONFIG_READER)) {
			// SUBDIR is not persistent, so frames taken after a restart never go to the folder of an interrupted task
			subdir[0] = 0;
		} else if (subdir_item != NULL) {
			INDIGO_COPY_VALUE(subdir, indigo_get_text_item_value(subdir_item));
			if (!normalize_subdir(subdir)) {
				CCD_LOCAL_MODE_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_update_property(device, CCD_LOCAL_MODE_PROPERTY, "Subfolder \"%s\" must be relative to the directory, without '.' or '..' and without %%nS, %%I or %%M", indigo_get_text_item_value(subdir_item));
				return INDIGO_OK;
			}
			if (indigo_is_sandboxed && subdir[0]) {
				// a sandboxed build never creates folders, so the frames stay in DIR
				subdir[0] = 0;
				message = "Subfolders are not supported in a sandboxed build, the subfolder is ignored";
			}
		}
		indigo_property_copy_values(CCD_LOCAL_MODE_PROPERTY, property, false);
		INDIGO_COPY_VALUE(CCD_LOCAL_MODE_SUBDIR_ITEM->text.value, subdir);
		CCD_LOCAL_MODE_OBJECT_ITEM->text.value[OBJECT_LENGTH - 1] = '\0';
		long len = (long)strlen(CCD_LOCAL_MODE_DIR_ITEM->text.value);
		if (len == 0) {
			if (strlen(default_image_path) >= sizeof(CCD_LOCAL_MODE_DIR_ITEM->text.value)) {
				CCD_LOCAL_MODE_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_update_property(device, CCD_LOCAL_MODE_PROPERTY, "Directory name is too long");
				return INDIGO_OK;
			}
			strcpy(CCD_LOCAL_MODE_DIR_ITEM->text.value, default_image_path);
		} else {
			if (CCD_LOCAL_MODE_DIR_ITEM->text.value[len - 1] != INDIGO_PATH_SEPATATOR) {
				if (len + 2 > sizeof(CCD_LOCAL_MODE_DIR_ITEM->text.value)) {
					CCD_LOCAL_MODE_PROPERTY->state = INDIGO_ALERT_STATE;
					indigo_update_property(device, CCD_LOCAL_MODE_PROPERTY, "Directory name is too long");
					return INDIGO_OK;
				}
				CCD_LOCAL_MODE_DIR_ITEM->text.value[len] = INDIGO_PATH_SEPATATOR;
				CCD_LOCAL_MODE_DIR_ITEM->text.value[len + 1] = 0;
			}
		}
		// the folder is created by the first saved image, so it is enough that it can be created (not on sandboxed platforms, where it is never created)
		if (indigo_is_sandboxed ? indigo_uni_is_writable(CCD_LOCAL_MODE_DIR_ITEM->text.value) : indigo_uni_is_creatable(CCD_LOCAL_MODE_DIR_ITEM->text.value)) {
			CCD_LOCAL_MODE_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Folder \"%s\" is not writable", CCD_LOCAL_MODE_DIR_ITEM->text.value);
			CCD_LOCAL_MODE_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		indigo_update_property(device, CCD_LOCAL_MODE_PROPERTY, message);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_SET_FITS_HEADER_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_SET_FITS_HEADER
		indigo_property_copy_values(CCD_SET_FITS_HEADER_PROPERTY, property, false);
		if (strlen(CCD_SET_FITS_HEADER_NAME_ITEM->text.value) > 8) {
			CCD_SET_FITS_HEADER_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, CCD_SET_FITS_HEADER_PROPERTY, "Keyword is too long");
			return INDIGO_OK;
		}
		if (strlen(CCD_SET_FITS_HEADER_VALUE_ITEM->text.value) > 58) {
			CCD_SET_FITS_HEADER_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, CCD_SET_FITS_HEADER_PROPERTY, "Keyword value is too long");
			return INDIGO_OK;
		}
		bool found = false;
		for (int i = 0; i < CCD_FITS_HEADERS_PROPERTY->count; i++) {
			indigo_item *item = CCD_FITS_HEADERS_PROPERTY->items + i;
			if (!strcmp(item->name, CCD_SET_FITS_HEADER_NAME_ITEM->text.value)) {
				strcpy(item->text.value, CCD_SET_FITS_HEADER_VALUE_ITEM->text.value);
				found = true;
			}
		}
		if (found) {
			CCD_FITS_HEADERS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, CCD_FITS_HEADERS_PROPERTY, NULL);
		} else {
			indigo_delete_property(device, CCD_FITS_HEADERS_PROPERTY, NULL);
			int index = CCD_FITS_HEADERS_PROPERTY->count;
			CCD_FITS_HEADERS_PROPERTY = indigo_resize_property(CCD_FITS_HEADERS_PROPERTY, index + 1);
			indigo_init_text_item_raw(CCD_FITS_HEADERS_PROPERTY->items + index, CCD_SET_FITS_HEADER_NAME_ITEM->text.value, CCD_SET_FITS_HEADER_NAME_ITEM->text.value, CCD_SET_FITS_HEADER_VALUE_ITEM->text.value);
			indigo_define_property(device, CCD_FITS_HEADERS_PROPERTY, NULL);
		}
		CCD_SET_FITS_HEADER_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_SET_FITS_HEADER_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_REMOVE_FITS_HEADER_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_REMOVE_FITS_HEADER
		indigo_property_copy_values(CCD_REMOVE_FITS_HEADER_PROPERTY, property, false);
		CCD_REMOVE_FITS_HEADER_PROPERTY->state = INDIGO_ALERT_STATE;
		for (int i = 0; i < CCD_FITS_HEADERS_PROPERTY->count; i++) {
			indigo_item *item = CCD_FITS_HEADERS_PROPERTY->items + i;
			if (!strcmp(item->name, CCD_REMOVE_FITS_HEADER_NAME_ITEM->text.value)) {
				indigo_delete_property(device, CCD_FITS_HEADERS_PROPERTY, NULL);
				memmove(item, item + 1, (CCD_FITS_HEADERS_PROPERTY->count - i - 1) * sizeof(indigo_item));
				CCD_FITS_HEADERS_PROPERTY->count--;
				indigo_define_property(device, CCD_FITS_HEADERS_PROPERTY, NULL);
				CCD_REMOVE_FITS_HEADER_PROPERTY->state = INDIGO_OK_STATE;
				break;
			}
		}
		indigo_update_property(device, CCD_REMOVE_FITS_HEADER_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_JPEG_SETTINGS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_JPEG_SETTINGS
		indigo_property_copy_values(CCD_JPEG_SETTINGS_PROPERTY, property, false);
		CCD_JPEG_SETTINGS_PROPERTY->state = INDIGO_OK_STATE;
		CCD_JPEG_STRETCH_PRESETS_PROPERTY->state = INDIGO_OK_STATE;
		if (fabs(CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.value - ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_SLIGHT].clipping_point) < 0.001 && fabs(CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.value - ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_SLIGHT].target_background) < 0.001) {
			indigo_set_switch(CCD_JPEG_STRETCH_PRESETS_PROPERTY, CCD_JPEG_STRETCH_PRESETS_SLIGHT_ITEM, true);
		} else if (fabs(CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.value - ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_MODERATE].clipping_point) < 0.001 && fabs(CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.value - ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_MODERATE].target_background) < 0.001) {
			indigo_set_switch(CCD_JPEG_STRETCH_PRESETS_PROPERTY, CCD_JPEG_STRETCH_PRESETS_MODERATE_ITEM, true);
		} else if (fabs(CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.value - ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_NORMAL].clipping_point) < 0.001 && fabs(CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.value - ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_NORMAL].target_background) < 0.001) {
			indigo_set_switch(CCD_JPEG_STRETCH_PRESETS_PROPERTY, CCD_JPEG_STRETCH_PRESETS_NORMAL_ITEM, true);
		} else if (fabs(CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.value - ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_HARD].clipping_point) < 0.001 && fabs(CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.value - ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_HARD].target_background) < 0.001) {
			indigo_set_switch(CCD_JPEG_STRETCH_PRESETS_PROPERTY, CCD_JPEG_STRETCH_PRESETS_HARD_ITEM, true);
		} else {
			CCD_JPEG_STRETCH_PRESETS_SLIGHT_ITEM->sw.value =
			CCD_JPEG_STRETCH_PRESETS_MODERATE_ITEM->sw.value =
			CCD_JPEG_STRETCH_PRESETS_NORMAL_ITEM->sw.value =
			CCD_JPEG_STRETCH_PRESETS_HARD_ITEM->sw.value = false;
		}
		CCD_JPEG_SETTINGS_REF_CHANNEL_ITEM->number.value = (int)CCD_JPEG_SETTINGS_REF_CHANNEL_ITEM->number.value;
		indigo_update_property(device, CCD_JPEG_SETTINGS_PROPERTY, NULL);
		indigo_update_property(device, CCD_JPEG_STRETCH_PRESETS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_JPEG_STRETCH_PRESETS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CCD_JPEG_STRETCH_PRESETS
		indigo_property_copy_values(CCD_JPEG_STRETCH_PRESETS_PROPERTY, property, false);
		CCD_JPEG_SETTINGS_PROPERTY->state = INDIGO_OK_STATE;
		CCD_JPEG_STRETCH_PRESETS_PROPERTY->state = INDIGO_OK_STATE;
		if (CCD_JPEG_STRETCH_PRESETS_SLIGHT_ITEM->sw.value) {
			CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.value =
			CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.target = ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_SLIGHT].clipping_point;
			CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.value =
			CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.target = ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_SLIGHT].target_background;
		} else if (CCD_JPEG_STRETCH_PRESETS_MODERATE_ITEM->sw.value) {
			CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.value =
			CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.target = ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_MODERATE].clipping_point;
			CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.value =
			CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.target = ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_MODERATE].target_background;
		} else if (CCD_JPEG_STRETCH_PRESETS_NORMAL_ITEM->sw.value) {
			CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.value =
			CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.target = ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_NORMAL].clipping_point;
			CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.value =
			CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.target = ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_NORMAL].target_background;
		} else if (CCD_JPEG_STRETCH_PRESETS_HARD_ITEM->sw.value) {
			CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.value =
			CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.target = ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_HARD].clipping_point;
			CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.value =
			CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.target = ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_HARD].target_background;
		}
		indigo_update_property(device, CCD_JPEG_STRETCH_PRESETS_PROPERTY, NULL);
		indigo_update_property(device, CCD_JPEG_SETTINGS_PROPERTY, NULL);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- CCD_RBI_FLUSH_ENABLE
	} else if (indigo_property_match_changeable(CCD_RBI_FLUSH_ENABLE_PROPERTY, property)) {
		if (CCD_EXPOSURE_PROPERTY->state == INDIGO_BUSY_STATE) {
			CCD_RBI_FLUSH_ENABLE_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, CCD_RBI_FLUSH_ENABLE_PROPERTY, "Exposure in progress, RBI flush can not be changed.");
			return INDIGO_OK;
		}
		indigo_property_copy_values(CCD_RBI_FLUSH_ENABLE_PROPERTY, property, false);
		CCD_RBI_FLUSH_ENABLE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_RBI_FLUSH_ENABLE_PROPERTY, NULL);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- FLI_RBI_FLUSH
	} else if (indigo_property_match_changeable(CCD_RBI_FLUSH_PROPERTY, property)) {
		if (CCD_EXPOSURE_PROPERTY->state == INDIGO_BUSY_STATE) {
			CCD_RBI_FLUSH_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, CCD_RBI_FLUSH_PROPERTY, "Exposure in progress, RBI flush can not be changed.");
			return INDIGO_OK;
		}
		indigo_property_copy_values(CCD_RBI_FLUSH_PROPERTY, property, false);
		CCD_RBI_FLUSH_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_RBI_FLUSH_PROPERTY, NULL);
		return INDIGO_OK;
		// --------------------------------------------------------------------------------
	}
	return indigo_device_change_property(device, client, property);
}

indigo_result indigo_ccd_detach(indigo_device *device) {
	assert(device != NULL);
	CCD_CONTEXT->countdown_canceled = true;
	stop_countdown(device);
	indigo_release_property(CCD_INFO_PROPERTY);
	indigo_release_property(CCD_LENS_PROPERTY);
	indigo_release_property(CCD_UPLOAD_MODE_PROPERTY);
	indigo_release_property(CCD_PREVIEW_PROPERTY);
	indigo_release_property(CCD_LOCAL_MODE_PROPERTY);
	indigo_release_property(CCD_MODE_PROPERTY);
	indigo_release_property(CCD_READ_MODE_PROPERTY);
	indigo_release_property(CCD_EXPOSURE_PROPERTY);
	indigo_release_property(CCD_STREAMING_PROPERTY);
	indigo_release_property(CCD_STREAMING_SETTINGS_PROPERTY);
	indigo_release_property(CCD_FPS_PROPERTY);
	indigo_release_property(CCD_ABORT_EXPOSURE_PROPERTY);
	indigo_release_property(CCD_FRAME_PROPERTY);
	indigo_release_property(CCD_BIN_PROPERTY);
	indigo_release_property(CCD_GAIN_PROPERTY);
	indigo_release_property(CCD_EGAIN_PROPERTY);
	indigo_release_property(CCD_GAMMA_PROPERTY);
	indigo_release_property(CCD_OFFSET_PROPERTY);
	indigo_release_property(CCD_FRAME_TYPE_PROPERTY);
	indigo_release_property(CCD_IMAGE_FORMAT_PROPERTY);
	indigo_release_property(CCD_IMAGE_FILE_PROPERTY);
	indigo_release_property(CCD_IMAGE_PROPERTY);
	indigo_release_property(CCD_PREVIEW_IMAGE_PROPERTY);
	indigo_release_property(CCD_PREVIEW_HISTOGRAM_PROPERTY);
	indigo_release_property(CCD_TEMPERATURE_PROPERTY);
	indigo_release_property(CCD_COOLER_PROPERTY);
	indigo_release_property(CCD_COOLER_POWER_PROPERTY);
	indigo_release_property(CCD_FITS_HEADERS_PROPERTY);
	indigo_release_property(CCD_SET_FITS_HEADER_PROPERTY);
	indigo_release_property(CCD_REMOVE_FITS_HEADER_PROPERTY);
	indigo_release_property(CCD_JPEG_SETTINGS_PROPERTY);
	indigo_release_property(CCD_JPEG_STRETCH_PRESETS_PROPERTY);
	indigo_release_property(CCD_RBI_FLUSH_ENABLE_PROPERTY);
	indigo_release_property(CCD_RBI_FLUSH_PROPERTY);
	if (CCD_CONTEXT->preview_image) {
		free(CCD_CONTEXT->preview_image);
	}
	free(CCD_CONTEXT->preview_histogram);
	free(CCD_CONTEXT->converted_image);
	return indigo_device_detach(device);
}

#define STRECH_SAMPLE_SIZE	0x1FF

static inline void use_reference_channel(double *shadows, double *midtones, double *highlights, unsigned long *totals, int reference_channel) {
	if (reference_channel < 1 || reference_channel > 3) {
		return;
	}
	shadows[0] = shadows[1] = shadows[2] =  shadows[reference_channel - 1];
	midtones[0] = midtones[1] = midtones[2] = midtones[reference_channel - 1];
	highlights[0] = highlights[1] = highlights[2] = highlights[reference_channel - 1];
	totals[0] = totals[1] = totals[2] = totals[reference_channel - 1];
}

void indigo_raw_to_jpeg(indigo_device *device, void *data_in, int frame_width, int frame_height, int bpp, const char *bayerpat, void **data_out, unsigned long *size_out, void **histogram_data, unsigned long *histogram_size, double B, double C, int reference_channel) {
	indigo_raw_to_jpeg_with_quality(device, data_in, frame_width, frame_height, bpp, bayerpat, data_out, size_out, histogram_data, histogram_size, B, C, reference_channel, 90);
}

static void render_histogram(unsigned long **histo, uint8_t *raw) {
	memset(raw, 0, 128 * 256 * 3);
	if (histo[0]) {
		unsigned long histo_max = 1;
		for (int i = 0; i < 256; i++) {
			if (histo_max < histo[0][i]) {
				histo_max = histo[0][i];
			}
			if (histo[1]) {
				if (histo_max < histo[1][i]) {
					histo_max = histo[1][i];
				}
			}
			if (histo[2]) {
				if (histo_max < histo[2][i]) {
					histo_max = histo[2][i];
				}
			}
		}
		double max = (log(histo_max + 1) + 1) / 127;
		for (int i = 0; i < 256; i++) {
			double val = log(histo[0][i] + 1) / max + 1;
			for (int j = 0; j < val; j++) {
				int k = ((127 - j) * 256 + i) * 3;
				if (histo[1] && histo[2]) {
					raw[k] = 0xF0;
				} else {
					raw[k] = raw[k + 1] = raw[k + 2] = 0xF0;
				}
			}
			if (histo[1]) {
				val = log(histo[1][i] + 1) / max + 1;
				for (int j = 0; j < val; j++) {
					raw[((127 - j) * 256 + i) * 3 + 1] = 0xF0;
				}
			}
			if (histo[2]) {
				val = log(histo[2][i] + 1) / max + 1;
				for (int j = 0; j < val; j++) {
					raw[((127 - j) * 256 + i) * 3 + 2] = 0xF0;
				}
			}
		}
	}
}

static bool jpeg_geometry(int width, int height, int bpp, const char *bayerpat) {
	if (width <= 0 || height <= 0 || width > JPEG_MAX_DIMENSION || height > JPEG_MAX_DIMENSION || width > INT_MAX / height) {
		return false;
	}
	if (bpp != 8 && bpp != 16 && bpp != 24 && bpp != 48) {
		return false;
	}
	if (bayerpat && bpp <= 16 && strcmp(bayerpat, "RGGB") && strcmp(bayerpat, "GBRG") && strcmp(bayerpat, "GRBG") && strcmp(bayerpat, "BGGR")) {
		return false;
	}
	if ((bayerpat || bpp > 16) && !bayer_geometry(width, height)) {
		return false;
	}
	return (size_t)width * height <= SIZE_MAX / (bpp / 8);
}

void indigo_raw_to_jpeg_with_quality(indigo_device *device, void *data_in, int frame_width, int frame_height, int bpp, const char *bayerpat, void **data_out, unsigned long *size_out, void **histogram_data, unsigned long *histogram_size, double B, double C, int reference_channel, int quality) {
	INDIGO_DEBUG(double start = get_time_hd());
	if (!data_in || !data_out || !size_out || (histogram_data && !histogram_size) || !jpeg_geometry(frame_width, frame_height, bpp, bayerpat)) {
		return;
	}
	bool rgb = bayerpat || bpp > 16;
	size_t size_in = (size_t)frame_width * frame_height;
	int sample_by = frame_width < STRECH_SAMPLE_SIZE ? 1 : frame_width / STRECH_SAMPLE_SIZE;
	// Compression always reads 8-bit components, including for 16-bit input.
	void *copy = malloc(size_in * (rgb ? 3 : 1));
	if (!copy) {
		return;
	}
	unsigned char *mem = NULL;
	unsigned long mem_size = 0;
	unsigned long *histo[3] = { NULL, NULL, NULL }, totals[3] = { 0, 0, 0 };
	double shadows[3], midtones[3], highlights[3];
	int components = 3;
	if (bpp == 8) {
		if (bayerpat) {
			if (!strcmp(bayerpat, "RGGB")) {
				if (B != 0 && C != 0) {
					indigo_compute_stretch_params_8_rggb((uint8_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
					use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
					indigo_stretch_8_rggb((uint8_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
				} else {
					indigo_debayer_8_rggb((uint8_t *)(data_in), frame_width, frame_height, copy);
				}
			} else if (!strcmp(bayerpat, "GBRG")) {
				if (B != 0 && C != 0) {
					indigo_compute_stretch_params_8_gbrg((uint8_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
					use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
					indigo_stretch_8_gbrg((uint8_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
				} else {
					indigo_debayer_8_gbrg((uint8_t *)(data_in), frame_width, frame_height, copy);
				}
			} else if (!strcmp(bayerpat, "GRBG")) {
				if (B != 0 && C != 0) {
					indigo_compute_stretch_params_8_grbg((uint8_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
					use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
					indigo_stretch_8_grbg((uint8_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
				} else {
					indigo_debayer_8_grbg((uint8_t *)(data_in), frame_width, frame_height, copy);
				}
			} else if (!strcmp(bayerpat, "BGGR")) {
				if (B != 0 && C != 0) {
					indigo_compute_stretch_params_8_bggr((uint8_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
					use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
					indigo_stretch_8_bggr((uint8_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
				} else {
					indigo_debayer_8_bggr((uint8_t *)(data_in), frame_width, frame_height, copy);
				}
			} else {
				assert(false);
			}
		} else {
			if (B != 0 && C != 0) {
				indigo_compute_stretch_params_8((uint8_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, B, C);
				indigo_stretch_8((uint8_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights);
			} else {
				memcpy(copy, (uint8_t *)(data_in), size_in);
			}
			components = 1;
		}
	} else if (bpp == 16) {
		if (bayerpat) {
			if (!strcmp(bayerpat, "RGGB")) {
				if (B != 0 && C != 0) {
					indigo_compute_stretch_params_16_rggb((uint16_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
					use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
					indigo_stretch_16_rggb((uint16_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
				} else {
					indigo_debayer_16_rggb((uint16_t *)(data_in), frame_width, frame_height, copy);
				}
			} else if (!strcmp(bayerpat, "GBRG")) {
				if (B != 0 && C != 0) {
					indigo_compute_stretch_params_16_gbrg((uint16_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
					use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
					indigo_stretch_16_gbrg((uint16_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
				} else {
					indigo_debayer_16_gbrg((uint16_t *)(data_in), frame_width, frame_height, copy);
				}
			} else if (!strcmp(bayerpat, "GRBG")) {
				if (B != 0 && C != 0) {
					indigo_compute_stretch_params_16_grbg((uint16_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
					use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
					indigo_stretch_16_grbg((uint16_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
				} else {
					indigo_debayer_16_grbg((uint16_t *)(data_in), frame_width, frame_height, copy);
				}
			} else if (!strcmp(bayerpat, "BGGR")) {
				if (B != 0 && C != 0) {
					indigo_compute_stretch_params_16_bggr((uint16_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
					use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
					indigo_stretch_16_bggr((uint16_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
				} else {
					indigo_debayer_16_bggr((uint16_t *)(data_in), frame_width, frame_height, copy);
				}
			} else {
				assert(false);
			}
		} else {
			if (B != 0 && C != 0) {
				indigo_compute_stretch_params_16((uint16_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, B, C);
				indigo_stretch_16((uint16_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights);
			} else {
				for (size_t i = 0; i < size_in; i++) {
					((uint8_t *)copy)[i] = ((uint16_t *)data_in)[i] >> 8;
				}
			}
			components = 1;
		}
	} else if (bpp == 24) {
		if (B != 0 && C != 0) {
			indigo_compute_stretch_params_24((uint8_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
			use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
			indigo_stretch_24((uint8_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
		} else {
			memcpy(copy, data_in, 3 * frame_width * frame_height);
		}
	} else if (bpp == 48) {
		if (B != 0 && C != 0) {
			indigo_compute_stretch_params_48((uint16_t *)(data_in), frame_width, frame_height, sample_by, shadows, midtones, highlights, histo, totals, B, C);
			use_reference_channel(shadows, midtones, highlights, totals, reference_channel);
			indigo_stretch_48((uint16_t *)(data_in), frame_width, frame_height, copy, shadows, midtones, highlights, totals);
		} else {
			for (size_t i = 0; i < 3 * size_in; i++) {
				((uint8_t *)copy)[i] = ((uint16_t *)data_in)[i] >> 8;
			}
		}
	} else {
		assert(false);
	}
	struct indigo_jpeg_compress_struct cinfo;
	struct jpeg_error_mgr jerr;
	cinfo.pub.err = jpeg_std_error(&jerr);
	/* override default exit() and return 2 lines below */
	jerr.error_exit = jpeg_compress_error_callback;
	/* Both compression passes share this cleanup. */
	if (setjmp(cinfo.jpeg_error)) {
		jpeg_destroy_compress(&cinfo.pub);
		indigo_safe_free(copy);
		indigo_safe_free(histo[0]);
		indigo_safe_free(histo[1]);
		indigo_safe_free(histo[2]);
		INDIGO_ERROR(indigo_error("JPEG compression failed"));
		return;
	}
	jpeg_create_compress(&cinfo.pub);
	jpeg_mem_dest(&cinfo.pub, &mem, &mem_size);
	cinfo.pub.image_width = frame_width;
	cinfo.pub.image_height = frame_height;
	cinfo.pub.input_components = components;
	if (cinfo.pub.input_components == 1) {
		cinfo.pub.in_color_space = JCS_GRAYSCALE;
	} else {
		cinfo.pub.in_color_space = JCS_RGB;
	}
	jpeg_set_defaults(&cinfo.pub);
	jpeg_set_quality(&cinfo.pub, quality, true);
	JSAMPROW row_pointer[1];
	jpeg_start_compress(&cinfo.pub, TRUE);
	while (cinfo.pub.next_scanline < cinfo.pub.image_height) {
		row_pointer[0] = &((JSAMPROW)copy)[cinfo.pub.next_scanline * cinfo.pub.image_width *  cinfo.pub.input_components];
		jpeg_write_scanlines(&cinfo.pub, row_pointer, 1);
	}
	jpeg_finish_compress(&cinfo.pub);
	jpeg_destroy_compress(&cinfo.pub);
	*data_out = mem;
	*size_out = mem_size;
	if (histogram_data != NULL) {
		uint8_t raw[128 * 256 * 3];
		render_histogram(histo, raw);
		mem = NULL;
		mem_size = 0;
		jpeg_create_compress(&cinfo.pub);
		jpeg_mem_dest(&cinfo.pub, &mem, &mem_size);
		cinfo.pub.image_width = 256;
		cinfo.pub.image_height = 128;
		cinfo.pub.input_components = 3;
		cinfo.pub.in_color_space = JCS_RGB;
		jpeg_set_defaults(&cinfo.pub);
		JSAMPROW row_pointer[1];
		jpeg_start_compress(&cinfo.pub, TRUE);
		while (cinfo.pub.next_scanline < cinfo.pub.image_height) {
			row_pointer[0] = ((JSAMPROW)((uint8_t *)raw + cinfo.pub.next_scanline * 256 * 3));
			jpeg_write_scanlines(&cinfo.pub, row_pointer, 1);
		}
		jpeg_finish_compress(&cinfo.pub);
		jpeg_destroy_compress(&cinfo.pub);
		*histogram_data = mem;
		*histogram_size = mem_size;
	}
	indigo_safe_free(copy);
	indigo_safe_free(histo[0]);
	indigo_safe_free(histo[1]);
	indigo_safe_free(histo[2]);
	INDIGO_DEBUG(indigo_debug("RAW to preview conversion in %gs", get_time_hd() - start));
}

static void add_key(char **header, bool fits, char *format, ...) {
	char *buffer = *header;
	va_list argList;
	va_start(argList, format);
	int length = vsnprintf(buffer, 80, format, argList);
	va_end(argList);
	indigo_fix_locale(buffer);
	if (fits) {
		buffer[length] = ' ';
		length = 80;
	} else {
		buffer[length++] = '\n';
		buffer[length] = 0;
	}
	*header = buffer + length;
}

// a FITS string value has its single quotes doubled; the result is cut to size - 1 characters without splitting a doubled quote
static void fits_escape(const char *text, char *buffer, size_t size) {
	size_t length = 0;
	for (; *text; text++) {
		size_t needed = *text == '\'' ? 2 : 1;
		if (length + needed > size - 1) {
			break;
		}
		while (needed--) {
			buffer[length++] = *text;
		}
	}
	buffer[length] = 0;
}

static void raw_to_tiff(indigo_device *device, void *data_in, int frame_width, int frame_height, int bpp, int horizontal_bin, int vertical_bin, void **data_out, unsigned long *size_out, indigo_fits_keyword *keywords) {
	indigo_tiff_memory_handle *memory_handle = indigo_safe_malloc(sizeof(indigo_tiff_memory_handle));
	memory_handle->data = indigo_safe_malloc(memory_handle->size = 10240);
	memory_handle->file_length = memory_handle->file_offset = 0;
	TIFF *tiff = TIFFClientOpen("", "wl", (thandle_t)memory_handle, indigo_tiff_read, indigo_tiff_write, indigo_tiff_seek, indigo_tiff_close, indigo_tiff_size, NULL, NULL);
	TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_LZW);
	time_t timer;
	struct tm* tm_info;
	char date_time_start[20];
	time(&timer);
	timer -= (time_t)CCD_EXPOSURE_ITEM->number.target;
	tm_info = gmtime(&timer);
	strftime(date_time_start, 20, "%Y-%m-%dT%H:%M:%S", tm_info);
	char *fits_header = malloc(FITS_HEADER_SIZE);
	char *next_key = fits_header;
	add_key(&next_key, false, "SIMPLE  =                    T / file conforms to FITS standard");
	if (bpp == 8 || bpp == 16) {
		add_key(&next_key, false, "BITPIX  = %20d / number of bits per data pixel", bpp);
		add_key(&next_key, false, "NAXIS   =                    %d / number of data axes", 2);
		add_key(&next_key, false, "NAXIS1  = %20d / length of data axis 1 [pixels]", frame_width);
		add_key(&next_key, false, "NAXIS2  = %20d / length of data axis 2 [pixels]", frame_height);
	} else {
		add_key(&next_key, false, "BITPIX  = %20d / number of bits per data pixel", bpp / 3);
		add_key(&next_key, false, "NAXIS   =                    %d / number of data axes", 3);
		add_key(&next_key, false, "NAXIS1  = %20d / length of data axis 1 [pixels]", frame_width);
		add_key(&next_key, false, "NAXIS2  = %20d / length of data axis 2 [pixels]", frame_height);
		add_key(&next_key, false, "NAXIS3  = %20d / length of data axis 3 [RGB]", 3);
	}
	add_key(&next_key, false, "EXTEND  =                    T / FITS dataset may contain extensions");
	if (bpp == 16 || bpp == 48) {
		add_key(&next_key, false, "BZERO   =                32768 / offset data range to that of unsigned short");
		add_key(&next_key, false, "BSCALE  =                    1 / default scaling factor");
	}
	add_key(&next_key, false, "XBINNING= %20d / horizontal binning [pixels]", horizontal_bin);
	add_key(&next_key, false, "YBINNING= %20d / vertical binning [pixels]", vertical_bin);
	if (CCD_INFO_PIXEL_WIDTH_ITEM->number.value > 0 && CCD_INFO_PIXEL_HEIGHT_ITEM->number.value) {
		add_key(&next_key, false, "XPIXSZ  = %20.2f / pixel width [microns]", CCD_INFO_PIXEL_WIDTH_ITEM->number.value * horizontal_bin);
		add_key(&next_key, false, "YPIXSZ  = %20.2f / pixel height [microns]", CCD_INFO_PIXEL_HEIGHT_ITEM->number.value * vertical_bin);
	}
	add_key(&next_key, false, "EXPTIME = %20.2f / exposure time [s]", CCD_EXPOSURE_ITEM->number.target);
	if (!CCD_TEMPERATURE_PROPERTY->hidden) {
		add_key(&next_key, false, "CCD-TEMP= %20.2f / CCD temperature [C]", CCD_TEMPERATURE_ITEM->number.value);
	}
	if (CCD_FRAME_TYPE_LIGHT_ITEM->sw.value) {
		add_key(&next_key, false, "IMAGETYP= 'Light'               / frame type");
	} else if (CCD_FRAME_TYPE_FLAT_ITEM->sw.value)
		add_key(&next_key, false, "IMAGETYP= 'Flat'                / frame type");
	else if (CCD_FRAME_TYPE_BIAS_ITEM->sw.value)
		add_key(&next_key, false, "IMAGETYP= 'Bias'                / frame type");
	else if (CCD_FRAME_TYPE_DARK_ITEM->sw.value)
		add_key(&next_key, false, "IMAGETYP= 'Dark'                / frame type");
	else if (CCD_FRAME_TYPE_DARKFLAT_ITEM->sw.value)
		add_key(&next_key, false, "IMAGETYP= 'DarkFlat'            / frame type");
	if (!CCD_GAIN_PROPERTY->hidden) {
		add_key(&next_key, false, "GAIN    = %20.2f / Sensor gain", CCD_GAIN_ITEM->number.value);
	}
	if (!CCD_EGAIN_PROPERTY->hidden && CCD_EGAIN_ITEM->number.value > 0) {
		add_key(&next_key, false, "EGAIN   = %20.4f / Electrons per A/D unit [e-/ADU]", CCD_EGAIN_ITEM->number.value);
	}
	if (!CCD_OFFSET_PROPERTY->hidden) {
		add_key(&next_key, false, "OFFSET  = %20.2f / Offset", CCD_OFFSET_ITEM->number.value);
	}
	if (!CCD_GAMMA_PROPERTY->hidden) {
		add_key(&next_key, false, "GAMMA   = %20.2f / Gamma", CCD_GAMMA_ITEM->number.value);
	}
	add_key(&next_key, false, "JD      = %20.8f / JD when exposure started", UT2JD(timer));
	add_key(&next_key, false, "DATE-OBS= '%s' / Observation start time, UT", date_time_start);
	add_key(&next_key, false, "INSTRUME= '%s'%*c / instrument name", device->name, (int)(19 - strlen(device->name)), ' ');
	if (CCD_LOCAL_MODE_OBJECT_ITEM->text.value[0] != '\0') {
		char object[54];
		fits_escape(CCD_LOCAL_MODE_OBJECT_ITEM->text.value, object, sizeof(object));
		add_key(&next_key, false, "OBJECT  = '%s' / object name", object);
	}
	add_key(&next_key, false, "ROWORDER= 'TOP-DOWN'           / Image row order");
	add_key(&next_key, false, "SWCREATE= 'INDIGO %d.%d-%s'     / Capture software", INDIGO_VERSION_MAJOR(INDIGO_VERSION_CURRENT), INDIGO_VERSION_MINOR(INDIGO_VERSION_CURRENT), INDIGO_BUILD);
	if (keywords) {
		while (keywords->type && (next_key - fits_header) < (FITS_HEADER_SIZE - 80)) {
			switch (keywords->type) {
				case INDIGO_FITS_NUMBER:
					add_key(&next_key, false, "%-8s= %20f / %s", keywords->name, keywords->number, keywords->comment);
					break;
				case INDIGO_FITS_STRING:
					add_key(&next_key, false, "%-8s= '%s'%*c / %s", keywords->name, keywords->string, (int)(18 - strlen(keywords->string)), ' ', keywords->comment);
					if (!strcmp(keywords->name, "BAYERPAT")) {
						if (!strcmp(keywords->string, "RGGB")) {
							add_key(&next_key, true, "%-8s= %20d / %s", "XBAYROFF", 0, "X offset of Bayer array");
							add_key(&next_key, true, "%-8s= %20d / %s", "YBAYROFF", 0, "Y offset of Bayer array");
						} else if (!strcmp(keywords->string, "GBRG")) {
							add_key(&next_key, true, "%-8s= %20d / %s", "XBAYROFF", 0, "X offset of Bayer array");
							add_key(&next_key, true, "%-8s= %20d / %s", "YBAYROFF", 1, "Y offset of Bayer array");
						} else if (!strcmp(keywords->string, "GRBG")) {
							add_key(&next_key, true, "%-8s= %20d / %s", "XBAYROFF", 1, "X offset of Bayer array");
							add_key(&next_key, true, "%-8s= %20d / %s", "YBAYROFF", 0, "Y offset of Bayer array");
						} else if (!strcmp(keywords->string, "BGGR")) {
							add_key(&next_key, true, "%-8s= %20d / %s", "XBAYROFF", 1, "X offset of Bayer array");
							add_key(&next_key, true, "%-8s= %20d / %s", "YBAYROFF", 1, "Y offset of Bayer array");
						}
					}
					break;
				case INDIGO_FITS_LOGICAL:
					add_key(&next_key, false, "%-8s=                    %c / %s", keywords->name, keywords->logical ? 'T' : 'F', keywords->comment);
					break;
			}
			keywords++;
		}
	}
	for (int i = 0; i < CCD_FITS_HEADERS_PROPERTY->count; i++) {
		indigo_item *item = CCD_FITS_HEADERS_PROPERTY->items + i;
		if ((next_key - fits_header) < (FITS_HEADER_SIZE - 80))
			add_key(&next_key, false, "%-8s= %s", item->name, item->text.value);
	}
	add_key(&next_key, false, "END");
	TIFFSetField(tiff, TIFFTAG_IMAGEDESCRIPTION, fits_header);
	TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, frame_width);
	TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, frame_height);
	if (bpp == 8) {
		TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 1);
		TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8);
		TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
		TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
	} else if (bpp == 16) {
		TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 1);
		TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 16);
		TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
		TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK);
	} else if (bpp == 24) {
		TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 3);
		TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8);
		TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
	} else if (bpp == 48) {
		TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 3);
		TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 16);
		TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
	}
	TIFFSetField(tiff, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT);
	TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
	TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
	TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, frame_height);
	TIFFSetField(tiff, TIFFTAG_SOFTWARE, "INDIGO");
	TIFFWriteEncodedStrip(tiff, 0, (char *)data_in + FITS_HEADER_SIZE, (tmsize_t)frame_width * frame_height * (bpp / 8));
	TIFFWriteDirectory(tiff);
	indigo_tiff_close(tiff);
	*data_out = memory_handle->data;
	*size_out = (unsigned long)memory_handle->file_length;
	free(memory_handle);
}

static void sanitize(char *buffer) {
	for (char *p = buffer; *p; p++) {
		if (isalnum((unsigned char)*p)) {
			continue;
		}
		if (*p == '-' || *p == '_' || *p == '.' || *p == ' ' ||
			*p == '(' || *p == ')' || *p == '[' || *p == ']' ||
			*p == '{' || *p == '}' || *p == '+' || *p == '=' ||
			*p == '@' || *p == '#' || *p == '$' || *p == '%' ||
			*p == '&' || *p == '!' || *p == '~' || *p == '^') {
			continue;
		}
		*p = '_';
	}
}

typedef struct {
	size_t offset;
	int width;
	int value;
	bool scan;
} file_name_sequence;

static bool append_file_name(char *buffer, size_t capacity, const char *value, size_t length) {
	size_t used = strlen(buffer);
	if (used >= capacity || length >= capacity - used) {
		return false;
	}
	memcpy(buffer + used, value, length);
	buffer[used + length] = 0;
	return true;
}

static bool render_file_name(const char *expanded, file_name_sequence *sequences, size_t count, char *result, size_t capacity) {
	result[0] = 0;
	size_t start = 0;
	for (size_t i = 0; i < count; i++) {
		char number[32];
		int length = snprintf(number, sizeof(number), "%0*d", sequences[i].width, sequences[i].value);
		if (length < 0 || length >= sizeof(number) || !append_file_name(result, capacity, expanded + start, sequences[i].offset - start) || !append_file_name(result, capacity, number, length)) {
			return false;
		}
		start = sequences[i].offset;
	}
	return append_file_name(result, capacity, expanded + start, strlen(expanded + start));
}

#define MAX_FILE_NAME_SEQUENCES (PATH_MAX / 2)

// appends the pattern expanded at current_time to expanded; in a folder pattern '/' separates folders and every character of an inserted value outside
// [A-Za-z0-9 -_.()[]{}+=@#$%&!~^] is mapped to '_' ('/' and '\\' included), as local_folder() does with the literal text before the expansion,
// and the counter and content placeholders %nS, %I and %M are handled as an unknown placeholder
static bool expand_file_name_pattern(indigo_device *device, void *blob_value, long blob_size, time_t current_time, const char *pattern, bool folder, char *expanded, size_t capacity, file_name_sequence *sequences, size_t *sequence_count) {
	struct tm gm_time_info, local_time_info;
	struct tm *time_info = gmtime(&current_time);
	if (!time_info) {
		return false;
	}
	gm_time_info = *time_info;
	time_info = localtime(&current_time);
	if (!time_info) {
		return false;
	}
	local_time_info = *time_info;
	for (const char *p = pattern; *p;) {
		if (*p != '%') {
			char literal = folder && *p == '/' ? INDIGO_PATH_SEPATATOR : *p;
			if (!append_file_name(expanded, capacity, &literal, 1)) {
				return false;
			}
			p++;
			continue;
		}
		char replacement[PATH_MAX] = "";
		char token, modifier;
		size_t skip = file_name_placeholder(p, &token, &modifier);
		int length = 0;
		if (!folder && ((token == 'S' && modifier) || token == 'I')) {
			if (*sequence_count == MAX_FILE_NAME_SEQUENCES) {
				return false;
			}
			int width = modifier ? modifier - '0' : 3;
			if (width < 1 || width > 5) {
				width = 3;
			}
			sequences[(*sequence_count)++] = (file_name_sequence) { strlen(expanded), width, 1, token == 'I' };
		} else if (!folder && token == 'M') {
			indigo_md5_partial(replacement, blob_value, blob_size, INDIGO_PARTIAL_MD5_LEN);
		} else if (token == 'o') {
			snprintf(replacement, sizeof(replacement), "%s", *CCD_LOCAL_MODE_OBJECT_ITEM->text.value ? CCD_LOCAL_MODE_OBJECT_ITEM->text.value : "unknown");
			sanitize(replacement);
		} else if (token == 'E') {
			double value = CCD_STREAMING_PROPERTY->state == INDIGO_BUSY_STATE ? CCD_STREAMING_EXPOSURE_ITEM->number.target : CCD_EXPOSURE_ITEM->number.target;
			int digits = modifier ? modifier - '0' : value < 0.001 ? 4 : value < 0.01 ? 3 : value < 0.1 ? 2 : value < 1 ? 1 : 0;
			length = snprintf(replacement, sizeof(replacement), "%.*f", digits, value);
		} else if (token == 'T' || token == 't') {
			int digits = modifier ? modifier - '0' : 0;
			if (digits > 5) {
				digits = 5;
			}
			if (!CCD_TEMPERATURE_PROPERTY->hidden && (token == 't' || (!CCD_COOLER_PROPERTY->hidden && CCD_COOLER_ON_ITEM->sw.value))) {
				length = snprintf(replacement, sizeof(replacement), "%.*f", digits, token == 't' ? CCD_TEMPERATURE_ITEM->number.value : CCD_TEMPERATURE_ITEM->number.target);
			} else {
				strcpy(replacement, "NA");
			}
		} else if (token == 'F') {
			for (int i = 0; i < CCD_FRAME_TYPE_PROPERTY->count; i++) {
				if (CCD_FRAME_TYPE_PROPERTY->items[i].sw.value && !append_file_name(replacement, sizeof(replacement), CCD_FRAME_TYPE_PROPERTY->items[i].label, strlen(CCD_FRAME_TYPE_PROPERTY->items[i].label))) {
					return false;
				}
			}
		} else if (token && strchr("DNHdhJ", token)) {
			struct tm clock = token == 'd' || token == 'h' || token == 'J' ? gm_time_info : local_time_info;
			if (token == 'N' && clock.tm_hour < 12) {
				clock.tm_hour -= 12;
				mktime(&clock);
			}
			const char *format;
			if (token == 'J') {
				format = "%Y-%m-%d-%H%M";
			} else if (token == 'H' || token == 'h') {
				format = modifier == '.' ? "%H.%M.%S" : modifier == '-' ? "%H-%M-%S" : "%H%M%S";
			} else {
				format = modifier == '.' ? "%Y.%m.%d" : modifier == '-' ? "%Y-%m-%d" : "%Y%m%d";
			}
			if (!strftime(replacement, sizeof(replacement), format, &clock)) {
				return false;
			}
			if (token == 'J') {
				char seconds[8];
				int seconds_length = snprintf(seconds, sizeof(seconds), "_%d", clock.tm_sec / 10);
				if (seconds_length < 0 || seconds_length >= sizeof(seconds) || !append_file_name(replacement, sizeof(replacement), seconds, seconds_length)) {
					return false;
				}
			}
		} else if (token == 'C' || token == 'P') {
			strcpy(replacement, "NA");
			for (int i = 0; i < CCD_FITS_HEADERS_PROPERTY->count; i++) {
				indigo_item *item = CCD_FITS_HEADERS_PROPERTY->items + i;
				if (!strcmp(item->name, token == 'C' ? "FILTER" : "FOCUSPOS")) {
					const char *value = indigo_get_text_item_value(item);
					size_t size = strlen(value);
					if (token == 'C') {
						if (size < 2 || value[0] != '\'' || value[size - 1] != '\'') {
							continue;
						}
						value++;
						size -= 2;
					}
					replacement[0] = 0;
					if (!append_file_name(replacement, sizeof(replacement), value, size)) {
						return false;
					}
					if (token == 'C') {
						sanitize(replacement);
					} else {
						break;
					}
				}
			}
		} else if (token == 'G') {
			length = snprintf(replacement, sizeof(replacement), "%.0f", CCD_GAIN_ITEM->number.value);
		} else if (token == 'O') {
			length = snprintf(replacement, sizeof(replacement), "%.0f", CCD_OFFSET_ITEM->number.value);
		} else if (token == 'R') {
			length = snprintf(replacement, sizeof(replacement), "%.0fx%.0f", CCD_FRAME_WIDTH_ITEM->number.value, CCD_FRAME_HEIGHT_ITEM->number.value);
		} else if (token == 'B') {
			if (CCD_BIN_HORIZONTAL_ITEM->number.value == CCD_BIN_VERTICAL_ITEM->number.value) {
				length = snprintf(replacement, sizeof(replacement), "BIN%.0f", CCD_BIN_HORIZONTAL_ITEM->number.value);
			} else {
				length = snprintf(replacement, sizeof(replacement), "BIN%.0fx%.0f", CCD_BIN_HORIZONTAL_ITEM->number.value, CCD_BIN_VERTICAL_ITEM->number.value);
			}
		} else {
			strcpy(replacement, "_");
			skip = 1;
		}
		if (folder) {
			sanitize(replacement);
		}
		if (length < 0 || length >= sizeof(replacement) || !append_file_name(expanded, capacity, replacement, strlen(replacement))) {
			return false;
		}
		p += skip;
	}
	return true;
}

// the folder of a frame saved at current_time: DIR, followed by the expanded SUBDIR and a separator when SUBDIR is not empty; dir_length is the length of the DIR part
static bool local_folder(indigo_device *device, time_t current_time, char *folder, size_t capacity, size_t *dir_length) {
	const char *dir = CCD_LOCAL_MODE_DIR_ITEM->text.value;
	const char separator[] = { INDIGO_PATH_SEPATATOR, 0 };
	char pattern[INDIGO_VALUE_SIZE], relative[PATH_MAX] = "";
	if (capacity == 0) {
		return false;
	}
	folder[0] = 0;
	if (!append_file_name(folder, capacity, dir, strlen(dir))) {
		return false;
	}
	*dir_length = strlen(folder);
	if (CCD_LOCAL_MODE_SUBDIR_ITEM->text.value[0] == 0) {
		return true;
	}
	INDIGO_COPY_VALUE(pattern, CCD_LOCAL_MODE_SUBDIR_ITEM->text.value);
	for (char *segment = pattern; segment;) {
		char *next = strchr(segment, '/');
		if (next) {
			*next = 0;
		}
		sanitize(segment);
		if (next) {
			*next = '/';
			next++;
		}
		segment = next;
	}
	if (!expand_file_name_pattern(device, NULL, 0, current_time, pattern, true, relative, sizeof(relative), NULL, NULL)) {
		return false;
	}
	// a placeholder value can leave an empty, '.' or '..' folder name: the empty ones are dropped, the others become '_' and '__'
	char *out = relative;
	for (char *p = relative; *p;) {
		if (*p == INDIGO_PATH_SEPATATOR) {
			p++;
			continue;
		}
		size_t length = strcspn(p, separator);
		bool dots = (length == 1 && p[0] == '.') || (length == 2 && p[0] == '.' && p[1] == '.');
		if (out != relative) {
			*out++ = INDIGO_PATH_SEPATATOR;
		}
		for (size_t i = 0; i < length; i++) {
			*out++ = dots ? '_' : p[i];
		}
		p += length;
	}
	*out = 0;
	if (relative[0] == 0) {
		return true;
	}
	if ((folder[0] && folder[strlen(folder) - 1] != INDIGO_PATH_SEPATATOR && !append_file_name(folder, capacity, separator, 1)) || !append_file_name(folder, capacity, relative, strlen(relative))) {
		return false;
	}
	return append_file_name(folder, capacity, separator, 1);
}

static bool create_file_name(indigo_device *device, void *blob_value, long blob_size, time_t current_time, const char *dir, const char *prefix, const char *suffix, char *file_name, size_t capacity) {
	char pattern[PATH_MAX] = "", expanded[PATH_MAX] = "";
	file_name_sequence sequences[MAX_FILE_NAME_SEQUENCES];
	size_t sequence_count = 0;
	if (capacity == 0 || strlen(prefix) >= sizeof(pattern) || !append_file_name(expanded, sizeof(expanded), dir, strlen(dir))) {
		return false;
	}
	strcpy(pattern, prefix);
	sanitize(pattern);
	if (!strchr(pattern, '%')) {
		char *placeholder = strstr(pattern, "XXX");
		if (placeholder) {
			size_t offset = placeholder - pattern;
			bool four = placeholder[3] == 'X';
			char converted[PATH_MAX] = "";
			if (!append_file_name(converted, sizeof(converted), pattern, offset) || !append_file_name(converted, sizeof(converted), four ? "%4S" : "%3S", 3) || !append_file_name(converted, sizeof(converted), placeholder + (four ? 4 : 3), strlen(placeholder + (four ? 4 : 3)))) {
				return false;
			}
			strcpy(pattern, converted);
		}
	}
	if (!expand_file_name_pattern(device, blob_value, blob_size, current_time, pattern, false, expanded, sizeof(expanded), sequences, &sequence_count)) {
		return false;
	}
	if (!append_file_name(expanded, sizeof(expanded), suffix, strlen(suffix))) {
		return false;
	}
	bool indexed = false, numbered = false;
	for (size_t i = 0; i < sequence_count; i++) {
		if (!sequences[i].scan) {
			numbered = true;
			continue;
		}
		if (indexed) {
			continue;
		}
		indexed = true;
		char actual_prefix[PATH_MAX], previous[PATH_MAX];
		memcpy(previous, expanded, sequences[i].offset);
		previous[sequences[i].offset] = 0;
		if (!render_file_name(previous, sequences, i, actual_prefix, sizeof(actual_prefix))) {
			return false;
		}
		const char *name_prefix = actual_prefix;
		if (!strncmp(actual_prefix, dir, strlen(dir))) {
			name_prefix += strlen(dir);
		}
		const char *extension = strrchr(expanded, '.');
		char **list;
		int count = indigo_uni_scandir(dir, &list, NULL);
		int max_index = 0;
		for (int j = 0; j < count; j++) {
			char *file_ext = strrchr(list[j], '.');
			if (file_ext && extension && !strcmp(file_ext, extension) && !strncmp(list[j], name_prefix, strlen(name_prefix))) {
				const char *start = list[j] + strlen(name_prefix);
				if (start < file_ext) {
					char index[10] = "";
					size_t length = file_ext - start;
					if (length > sizeof(index) - 1) {
						length = sizeof(index) - 1;
					}
					memcpy(index, start, length);
					int value = atoi(index);
					if (value > max_index) {
						max_index = value;
					}
				}
			}
			free(list[j]);
		}
		if (count >= 0) {
			free(list);
		}
		sequences[i].value = max_index + 1;
	}
	char candidate[PATH_MAX];
	for (int value = 1; value < (numbered ? 100000 : 2); value++) {
		for (size_t i = 0; i < sequence_count; i++) {
			if (!sequences[i].scan) {
				sequences[i].value = value;
			}
		}
		if (!render_file_name(expanded, sequences, sequence_count, candidate, sizeof(candidate)) || strlen(candidate) >= capacity) {
			return false;
		}
		if (!numbered || !indigo_uni_is_readable(candidate)) {
			strcpy(file_name, candidate);
			return true;
		}
	}
	return false;
}

// copies a preview or its histogram to the buffer the property refers to and publishes it; clients read the published buffer until they get
// the next update, so a buffer that is too small is replaced and freed only after the update
static void publish_preview(indigo_device *device, indigo_property *property, void **buffer, unsigned long *buffer_size, const void *data, unsigned long size) {
	void *replaced = NULL;
	if (*buffer == NULL || *buffer_size < size) {
		replaced = *buffer;
		*buffer = indigo_safe_malloc(*buffer_size = size);
	}
	memcpy(*buffer, data, size);
	property->items->blob.value = *buffer;
	property->items->blob.size = size;
	INDIGO_COPY_NAME(property->items->blob.format, ".jpeg");
	property->state = INDIGO_OK_STATE;
	indigo_update_property(device, property, NULL);
	indigo_safe_free(replaced);
}

// Keep the signed pixel range used by the converters. The payload plus header
// and final FITS padding must fit both the buffer size and the signed BLOB size.
static bool frame_size(int width, int height, int bpp, unsigned long *pixels, unsigned long *bytes) {
	if (width <= 0 || height <= 0 || width > INT_MAX / height || (bpp != 8 && bpp != 16 && bpp != 24 && bpp != 48)) {
		return false;
	}
	const unsigned long count = (unsigned long)width * height;
	const unsigned long limit = LONG_MAX < SIZE_MAX ? LONG_MAX : SIZE_MAX;
	const unsigned long stride = bpp / 8;
	if (count > (limit - FITS_HEADER_SIZE - (FITS_LOGICAL_RECORD_LENGTH - 1)) / stride) {
		return false;
	}
	*pixels = count;
	*bytes = count * stride;
	return true;
}

static void reject_frame(indigo_device *device, const char *message) {
	device->dont_update = false;
	if (CCD_UPLOAD_MODE_CLIENT_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
		CCD_IMAGE_ITEM->blob.value = NULL;
		CCD_IMAGE_ITEM->blob.size = 0;
		*CCD_IMAGE_ITEM->blob.url = 0;
		*CCD_IMAGE_ITEM->blob.format = 0;
		CCD_IMAGE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_IMAGE_PROPERTY, "%s", message);
	}
	if (CCD_UPLOAD_MODE_LOCAL_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
		CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, "%s", message);
	}
	if (CCD_PREVIEW_ENABLED_ITEM->sw.value || CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value) {
		CCD_PREVIEW_IMAGE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_PREVIEW_IMAGE_PROPERTY, "%s", message);
	}
	if (CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value) {
		CCD_PREVIEW_HISTOGRAM_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, "%s", message);
	}
}

void indigo_process_image(indigo_device *device, void *data, int frame_width, int frame_height, int bpp, bool little_endian, bool byte_order_rgb, indigo_fits_keyword *keywords, bool streaming) {
	indigo_process_image_with_binning(device, data, frame_width, frame_height, bpp, (int)CCD_BIN_HORIZONTAL_ITEM->number.value, (int)CCD_BIN_VERTICAL_ITEM->number.value, little_endian, byte_order_rgb, keywords, streaming);
}

void indigo_process_image_with_binning(indigo_device *device, void *data, int frame_width, int frame_height, int bpp, int horizontal_bin, int vertical_bin, bool little_endian, bool byte_order_rgb, indigo_fits_keyword *keywords, bool streaming) {
	assert(device != NULL);
	assert(data != NULL);
	double start = get_time_hd();
	double diff = start - CCD_CONTEXT->last_frame;
	if (diff > 100 || diff < 0.0001) {
		CCD_FPS_ITEM->number.value = 0;
	} else {
		CCD_FPS_ITEM->number.value = 1 / diff;
	}
	CCD_CONTEXT->last_frame = start;
	if (streaming && CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM->number.value > 0) {
		double limit = 1 / CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM->number.value;
		double diff = start - CCD_CONTEXT->last_report;
		if (diff < limit) {
			device->dont_update = true;
		} else {
			device->dont_update = false;
			CCD_CONTEXT->last_report = start;
		}
	}
	unsigned long size, blobsize;
	if (!frame_size(frame_width, frame_height, bpp, &size, &blobsize)) {
		reject_frame(device, "Invalid CCD frame size or pixel format");
		return;
	}
	const char *bayerpat = NULL;
	if (keywords) {
		for (int i = 0;; i++) {
			indigo_fits_keyword *keyword = keywords + i;
			if (keyword->type == 0) {
				break;
			}
			if (keyword->type == INDIGO_FITS_STRING && !strcmp(keyword->name, "BAYERPAT")) {
				bayerpat = keyword->string;
				break;
			}
		}
	}
	bool jpeg_output = CCD_IMAGE_FORMAT_JPEG_ITEM->sw.value || CCD_IMAGE_FORMAT_JPEG_AVI_ITEM->sw.value;
	if (jpeg_output && !jpeg_geometry(frame_width, frame_height, bpp, bayerpat)) {
		reject_frame(device, "Unsupported JPEG frame or Bayer pattern");
		return;
	}
	int byte_per_pixel = bpp / 8;
	int naxis = 2;
	if (byte_per_pixel == 3) {
		byte_per_pixel = 1;
		naxis = 3;
	} else if (byte_per_pixel == 6) {
		byte_per_pixel = 2;
		naxis = 3;
	}
	if (byte_per_pixel == 2 && !little_endian) {
		uint16_t *raw = (uint16_t *)((char*)data + FITS_HEADER_SIZE);
		for (unsigned long i = 0; i < blobsize / sizeof(*raw); i++) {
			uint16_t value = *raw;
			*raw++ = (value & 0xff) << 8 | (value & 0xff00) >> 8;
		}
	}
	if (naxis == 3 && !byte_order_rgb) {
		if (byte_per_pixel == 1) {
			unsigned char *b8 = (unsigned char *)data + FITS_HEADER_SIZE;
			for (unsigned long i = 0; i < size; i++) {
				unsigned char b = *b8;
				unsigned char r = *(b8 + 2);
				*b8 = r;
				*(b8 + 2) = b;
				b8 += 3;
			}
		} else if (byte_per_pixel == 2) {
			uint16_t *b16 = (uint16_t *)((char*)data + FITS_HEADER_SIZE);
			for (unsigned long i = 0; i < size; i++) {
				uint16_t b = *b16;
				uint16_t r = *(b16 + 2);
				*b16 = r;
				*(b16 + 2) = b;
				b16 += 3;
			}
		}
	}
	unsigned header_size = 0;
	void *jpeg_data = NULL;
	unsigned long jpeg_size = 0;
	void *histogram_data = NULL;
	unsigned long histogram_size = 0;
	if (jpeg_output || CCD_PREVIEW_ENABLED_ITEM->sw.value || CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value) {
		double B = CCD_JPEG_SETTINGS_TARGET_BACKGROUND_ITEM->number.target;
		double C = CCD_JPEG_SETTINGS_CLIPPING_POINT_ITEM->number.target;
		int reference_channel = (int)CCD_JPEG_SETTINGS_REF_CHANNEL_ITEM->number.target;
		indigo_raw_to_jpeg_with_quality(device, (char*)data + FITS_HEADER_SIZE, frame_width, frame_height, bpp, bayerpat, &jpeg_data, &jpeg_size,  CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value ? &histogram_data : NULL, CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value ? &histogram_size : NULL, B, C, reference_channel, (int)CCD_JPEG_SETTINGS_QUALITY_ITEM->number.target);
		if (jpeg_output && (!jpeg_data || !jpeg_size || jpeg_size > blobsize + FITS_HEADER_SIZE)) {
			free(jpeg_data);
			free(histogram_data);
			reject_frame(device, "JPEG conversion failed or output exceeds the image buffer");
			return;
		}
		// a frame suppressed by the update limit doesn't replace the published preview
		if (!device->dont_update && (CCD_PREVIEW_ENABLED_ITEM->sw.value || CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value)) {
			CCD_PREVIEW_IMAGE_PROPERTY->state = INDIGO_BUSY_STATE;
			indigo_update_property(device, CCD_PREVIEW_IMAGE_PROPERTY, NULL);
			if (jpeg_data && jpeg_size && jpeg_size <= LONG_MAX) {
				publish_preview(device, CCD_PREVIEW_IMAGE_PROPERTY, &CCD_CONTEXT->preview_image, &CCD_CONTEXT->preview_image_size, jpeg_data, jpeg_size);
			} else {
				CCD_PREVIEW_IMAGE_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_update_property(device, CCD_PREVIEW_IMAGE_PROPERTY, NULL);
			}
			if (CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value) {
				CCD_PREVIEW_HISTOGRAM_PROPERTY->state = INDIGO_BUSY_STATE;
				indigo_update_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
				if (histogram_data && histogram_size && histogram_size <= LONG_MAX) {
					publish_preview(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, &CCD_CONTEXT->preview_histogram, &CCD_CONTEXT->preview_histogram_size, histogram_data, histogram_size);
				} else {
					CCD_PREVIEW_HISTOGRAM_PROPERTY->state = INDIGO_ALERT_STATE;
					indigo_update_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
				}
			}
		}
	}
	if (CCD_IMAGE_FORMAT_FITS_ITEM->sw.value) {
		INDIGO_DEBUG(double start = get_time_hd());
		struct timeval tv;
		char date_time[32], date_time_start[32];
		gettimeofday(&tv, NULL);
		int millisec = (int)lrint(tv.tv_usec/1000.0);
		if (millisec >= 1000) {
			millisec -= 1000;
			tv.tv_sec++;
		}
		if (CCD_STREAMING_PROPERTY->state == INDIGO_BUSY_STATE) {
			double secs = floor(CCD_STREAMING_EXPOSURE_ITEM->number.target);
			millisec -= (int)((CCD_STREAMING_EXPOSURE_ITEM->number.target - secs) * 1000);
			if (millisec < 0) {
				millisec += 1000;
				tv.tv_sec--;
			}
			tv.tv_sec -= (int)secs;
		} else {
			double secs = floor(CCD_EXPOSURE_ITEM->number.target);
			millisec -= (int)((CCD_EXPOSURE_ITEM->number.target - secs) * 1000);
			if (millisec < 0) {
				millisec += 1000;
				tv.tv_sec--;
			}
			tv.tv_sec -= (int)secs;
		}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		indigo_timetoisogm(tv.tv_sec, date_time, sizeof(date_time));
#elif defined(INDIGO_WINDOWS)
		indigo_timetoisogm((time_t)tv.tv_sec, date_time, sizeof(date_time));
#else
#pragma message ("TODO: indigo_process_image()")
#endif
		snprintf(date_time_start, sizeof(date_time_start), "%s.%03d", date_time, millisec);
		char *header = data;
		memset(header, ' ', FITS_HEADER_SIZE);
		add_key(&header, true,  "SIMPLE  =                    T / file conforms to FITS standard");
		if (bpp == 8 || bpp == 16) {
			add_key(&header, true,  "BITPIX  = %20d / number of bits per data pixel", bpp);
			add_key(&header, true,  "NAXIS   =                    %d / number of data axes", 2);
			add_key(&header, true,  "NAXIS1  = %20d / length of data axis 1 [pixels]", frame_width);
			add_key(&header, true,  "NAXIS2  = %20d / length of data axis 2 [pixels]", frame_height);
		} else {
			add_key(&header, true,  "BITPIX  = %20d / number of bits per data pixel", bpp / 3);
			add_key(&header, true,  "NAXIS   =                    %d / number of data axes", 3);
			add_key(&header, true,  "NAXIS1  = %20d / length of data axis 1 [pixels]", frame_width);
			add_key(&header, true,  "NAXIS2  = %20d / length of data axis 2 [pixels]", frame_height);
			add_key(&header, true,  "NAXIS3  = %20d / length of data axis 3 [RGB]\n", 3);
		}
		add_key(&header, true,  "EXTEND  =                    T / FITS dataset may contain extensions");
		if (bpp == 16 || bpp == 48) {
			add_key(&header, true,  "BZERO   =                32768 / offset data range to that of unsigned short");
			add_key(&header, true,  "BSCALE  =                    1 / default scaling factor");
		}
		add_key(&header, true,  "XBINNING= %20d / horizontal binning [pixels]", horizontal_bin);
		add_key(&header, true,  "YBINNING= %20d / vertical binning [pixels]", vertical_bin);
		if (CCD_INFO_PIXEL_WIDTH_ITEM->number.value > 0 && CCD_INFO_PIXEL_HEIGHT_ITEM->number.value) {
			add_key(&header, true,  "XPIXSZ  = %20.2f / pixel width [microns]", CCD_INFO_PIXEL_WIDTH_ITEM->number.value * horizontal_bin);
			add_key(&header, true,  "YPIXSZ  = %20.2f / pixel height [microns]", CCD_INFO_PIXEL_HEIGHT_ITEM->number.value * vertical_bin);
		}
		if (CCD_STREAMING_PROPERTY->state == INDIGO_BUSY_STATE) {
			if (CCD_STREAMING_EXPOSURE_ITEM->number.target >= 1.0) {
				add_key(&header, true,  "EXPTIME = %20.2f / exposure time [s]", CCD_STREAMING_EXPOSURE_ITEM->number.target);
			} else {
				add_key(&header, true,  "EXPTIME = %20.4f / exposure time [s]", CCD_STREAMING_EXPOSURE_ITEM->number.target);
			}
		} else {
			if (CCD_EXPOSURE_ITEM->number.target >= 1.0) {
				add_key(&header, true,  "EXPTIME = %20.2f / exposure time [s]", CCD_EXPOSURE_ITEM->number.target);
			} else {
				add_key(&header, true,  "EXPTIME = %20.4f / exposure time [s]", CCD_EXPOSURE_ITEM->number.target);
			}
		}
		if (!CCD_TEMPERATURE_PROPERTY->hidden) {
			add_key(&header, true,  "CCD-TEMP= %20.2f / CCD temperature [C]", CCD_TEMPERATURE_ITEM->number.value);
		}
		if (CCD_FRAME_TYPE_LIGHT_ITEM->sw.value) {
			add_key(&header, true,  "IMAGETYP= 'Light'               / frame type");
		} else if (CCD_FRAME_TYPE_FLAT_ITEM->sw.value)
			add_key(&header, true,  "IMAGETYP= 'Flat'                / frame type");
		else if (CCD_FRAME_TYPE_BIAS_ITEM->sw.value)
			add_key(&header, true,  "IMAGETYP= 'Bias'                / frame type");
		else if (CCD_FRAME_TYPE_DARK_ITEM->sw.value)
			add_key(&header, true,  "IMAGETYP= 'Dark'                / frame type");
		else if (CCD_FRAME_TYPE_DARKFLAT_ITEM->sw.value)
			add_key(&header, true,  "IMAGETYP= 'DarkFlat'            / frame type");
		if (!CCD_GAIN_PROPERTY->hidden) {
			add_key(&header, true,  "GAIN    = %20.2f / Sensor gain", CCD_GAIN_ITEM->number.value);
		}
		if (!CCD_EGAIN_PROPERTY->hidden && CCD_EGAIN_ITEM->number.value > 0) {
			add_key(&header, true,  "EGAIN   = %20.4f / Electrons per A/D unit [e-/ADU]", CCD_EGAIN_ITEM->number.value);
		}
		if (!CCD_OFFSET_PROPERTY->hidden) {
			add_key(&header, true,  "OFFSET  = %20.2f / Offset", CCD_OFFSET_ITEM->number.value);
		}
		if (!CCD_GAMMA_PROPERTY->hidden) {
			add_key(&header, true,  "GAMMA   = %20.2f / Gamma", CCD_GAMMA_ITEM->number.value);
		}
		add_key(&header, true,  "JD      = %20.8f / JD when exposure started", UT2JD(tv.tv_sec + tv.tv_usec / 1e6));
		add_key(&header, true,  "DATE-OBS= '%s' / Observation start time, UT", date_time_start);
		add_key(&header, true,  "INSTRUME= '%s'%*c / instrument name", device->name, (int)(19 - strlen(device->name)), ' ');
		if (CCD_LOCAL_MODE_OBJECT_ITEM->text.value[0] != '\0') {
			char object[54];
			fits_escape(CCD_LOCAL_MODE_OBJECT_ITEM->text.value, object, sizeof(object));
			add_key(&header, true,  "OBJECT  = '%s' / object name", object);
		}
		add_key(&header, true,  "ROWORDER= 'TOP-DOWN'           / Image row order");
		add_key(&header, true,  "SWCREATE= 'INDIGO %d.%d-%s'     / Capture software", INDIGO_VERSION_MAJOR(INDIGO_VERSION_CURRENT), INDIGO_VERSION_MINOR(INDIGO_VERSION_CURRENT), INDIGO_BUILD);
		if (!CCD_LENS_PROPERTY->hidden) {
			// https://indico.esa.int/event/124/attachments/711/771/06_ESA-SSA-NEO-RS-0003_1_6_FITS_keyword_requirements_2014-08-01.pdf
			// 5.4 Telescope information
			if (CCD_LENS_APERTURE_ITEM->number.value > 0) {
				add_key(&header, true,  "APTDIA  = %20.2f / Aperture diameter (mm)", CCD_LENS_APERTURE_ITEM->number.value * 10);
			}
			if (CCD_LENS_FOCAL_LENGTH_ITEM->number.value > 0) {
				add_key(&header, true,  "FOCALLEN= %20.2f / Focal length (mm)", CCD_LENS_FOCAL_LENGTH_ITEM->number.value * 10);
			}
		}
		if (keywords) {
			while (keywords->type && (header - (char *)data) < (FITS_HEADER_SIZE - 80)) {
				switch (keywords->type) {
					case INDIGO_FITS_NUMBER:
						if (keywords->number == (int)keywords->number) {
							add_key(&header, true,  "%-8s= %20d / %s", keywords->name, (int)keywords->number, keywords->comment);
						} else {
							add_key(&header, true,  "%-8s= %20f / %s", keywords->name, keywords->number, keywords->comment);
						}
						break;
					case INDIGO_FITS_STRING:
						add_key(&header, true,  "%-8s= '%s'%*c / %s", keywords->name, keywords->string, (int)(18 - strlen(keywords->string)), ' ', keywords->comment);
						if (!strcmp(keywords->name, "BAYERPAT")) {
							if (!strcmp(keywords->string, "RGGB")) {
								add_key(&header, true, "%-8s= %20d / %s", "XBAYROFF", 0, "X offset of Bayer array");
								add_key(&header, true, "%-8s= %20d / %s", "YBAYROFF", 0, "Y offset of Bayer array");
							} else if (!strcmp(keywords->string, "GBRG")) {
								add_key(&header, true, "%-8s= %20d / %s", "XBAYROFF", 0, "X offset of Bayer array");
								add_key(&header, true, "%-8s= %20d / %s", "YBAYROFF", 1, "Y offset of Bayer array");
							} else if (!strcmp(keywords->string, "GRBG")) {
								add_key(&header, true, "%-8s= %20d / %s", "XBAYROFF", 1, "X offset of Bayer array");
								add_key(&header, true, "%-8s= %20d / %s", "YBAYROFF", 0, "Y offset of Bayer array");
							} else if (!strcmp(keywords->string, "BGGR")) {
								add_key(&header, true, "%-8s= %20d / %s", "XBAYROFF", 1, "X offset of Bayer array");
								add_key(&header, true, "%-8s= %20d / %s", "YBAYROFF", 1, "Y offset of Bayer array");
							}
						}
						break;
					case INDIGO_FITS_LOGICAL:
						add_key(&header, true,  "%-8s=                    %c / %s", keywords->name, keywords->logical ? 'T' : 'F', keywords->comment);
						break;
				}
				keywords++;
			}
		}
		for (int i = 0; i < CCD_FITS_HEADERS_PROPERTY->count; i++) {
			indigo_item *item = CCD_FITS_HEADERS_PROPERTY->items + i;
			if ((header - (char *)data) < (FITS_HEADER_SIZE - 80))
				add_key(&header, true, "%-8s= %s", item->name, item->text.value);
		}
		add_key(&header, true,  "END");
		header_size = (unsigned)(header - (char *)data);
		if (header_size % FITS_LOGICAL_RECORD_LENGTH != 0) {
			header_size = (header_size / FITS_LOGICAL_RECORD_LENGTH + 1) * FITS_LOGICAL_RECORD_LENGTH;
		}
		if (header_size < FITS_HEADER_SIZE) {
			memmove((char *)data + FITS_HEADER_SIZE - header_size, data, header_size);
		}
		if (byte_per_pixel == 2 && naxis == 2) {
			uint16_t *raw = (uint16_t *)((char*)data + FITS_HEADER_SIZE);
			for (unsigned long i = 0; i < size; i++) {
				int value = *raw - 32768;
				*raw++ = (value & 0xff) << 8 | (value & 0xff00) >> 8;
			}
		} else if (byte_per_pixel == 1 && naxis == 3) {
			unsigned char *raw = indigo_safe_malloc(3 * size);
			unsigned char *red = raw;
			unsigned char *green = raw + size;
			unsigned char *blue = raw + 2 * size;
			unsigned char *tmp = (unsigned char *)data + FITS_HEADER_SIZE;
			for (unsigned long i = 0; i < size; i++) {
				*red++ = *tmp++;
				*green++ = *tmp++;
				*blue++ = *tmp++;
			}
			memcpy((char*)data + FITS_HEADER_SIZE, raw, 3 * size);
			free(raw);
		} else if (byte_per_pixel == 2 && naxis == 3) {
			uint16_t *raw = indigo_safe_malloc(6 * size);
			uint16_t *red = raw;
			uint16_t *green = raw + size;
			uint16_t *blue = raw + 2 * size;
			uint16_t *tmp = (uint16_t *)((char*)data + FITS_HEADER_SIZE);
			for (unsigned long i = 0; i < size; i++) {
				int value = *tmp++ - 32768;
				*red++ = (value & 0xff) << 8 | (value & 0xff00) >> 8;
				value = *tmp++ - 32768;
				*green++ = (value & 0xff) << 8 | (value & 0xff00) >> 8;
				value = *tmp++ - 32768;
				*blue++ = (value & 0xff) << 8 | (value & 0xff00) >> 8;
			}
			memcpy((char*)data + FITS_HEADER_SIZE, raw, 6 * size);
			free(raw);
		}
		int mod2880 = blobsize % 2880;
		if (mod2880) {
			int padding = 2880 - mod2880;
			if (padding) {
				memset((char*)data + FITS_HEADER_SIZE + blobsize, 0, padding);
				blobsize += padding;
			}
		}
		INDIGO_DEBUG(indigo_debug("RAW to FITS conversion in %gs", get_time_hd() - start));
	} else if (CCD_IMAGE_FORMAT_XISF_ITEM->sw.value) {
		INDIGO_DEBUG(double start = get_time_hd());
		time_t timer;
		struct tm* tm_info;
		char date_time_end[21], date_time_start[21], fits_date_obs[21];
		time(&timer);
		tm_info = gmtime(&timer);
		strftime(date_time_end, 21, "%Y-%m-%dT%H:%M:%SZ", tm_info);
		timer -= (time_t)CCD_EXPOSURE_ITEM->number.target;
		tm_info = gmtime(&timer);
		strftime(date_time_start, 21, "%Y-%m-%dT%H:%M:%SZ", tm_info);
		strftime(fits_date_obs, 21, "%Y-%m-%dT%H:%M:%S", tm_info);
		char *header = data;
		strcpy(header, "XISF0100");
		header += 16;
		memset(header, 0, FITS_HEADER_SIZE);
		// https://pixinsight.com/doc/docs/XISF-1.0-spec/XISF-1.0-spec.html
		header += sprintf(header, "<?xml version='1.0' encoding='UTF-8'?><xisf xmlns='http://www.pixinsight.com/xisf' xmlns:xsi='http://www.w3.org/2001/XMLSchema-instance' version='1.0' xsi:schemaLocation='http://www.pixinsight.com/xisf http://pixinsight.com/xisf/xisf-1.0.xsd'>");
		char *frame_type = "Light";
		char b1[32], b2[32];
		if (CCD_FRAME_TYPE_FLAT_ITEM->sw.value) {
			frame_type ="Flat";
		} else if (CCD_FRAME_TYPE_BIAS_ITEM->sw.value)
			frame_type ="Bias";
		else if (CCD_FRAME_TYPE_DARK_ITEM->sw.value)
			frame_type ="Dark";
		else if (CCD_FRAME_TYPE_DARKFLAT_ITEM->sw.value)
			frame_type ="DarkFlat";
		if (naxis == 2 && byte_per_pixel == 1) {
			header += sprintf(header, "<Image geometry='%d:%d:1' imageType='%s' sampleFormat='UInt8' colorSpace='Gray' location='attachment:%d:%lu'>", frame_width, frame_height, frame_type, FITS_HEADER_SIZE, blobsize);
		} else if (naxis == 2 && byte_per_pixel == 2) {
			header += sprintf(header, "<Image geometry='%d:%d:1' imageType='%s' sampleFormat='UInt16' colorSpace='Gray' location='attachment:%d:%lu'>", frame_width, frame_height, frame_type, FITS_HEADER_SIZE, blobsize);
		} else if (naxis == 3 && byte_per_pixel == 1) {
			header += sprintf(header, "<Image geometry='%d:%d:3' imageType='%s' pixelStorage='Normal' sampleFormat='UInt8' colorSpace='RGB' location='attachment:%d:%lu'>", frame_width, frame_height, frame_type, FITS_HEADER_SIZE, blobsize);
		} else if (naxis == 3 && byte_per_pixel == 2) {
			header += sprintf(header, "<Image geometry='%d:%d:3' imageType='%s' pixelStorage='Normal' sampleFormat='UInt16' colorSpace='RGB' location='attachment:%d:%lu'>", frame_width, frame_height, frame_type, FITS_HEADER_SIZE, blobsize);
		}
		header += sprintf(header, "<FITSKeyword name='IMAGETYP' value='%s' comment='Frame type'/>", frame_type);
		header += sprintf(header, "<Property id='Observation:Time:Start' type='TimePoint' value='%s'/><Property id='Observation:Time:End' type='TimePoint' value='%s'/>", date_time_start ,date_time_end);
		header += sprintf(header, "<FITSKeyword name='DATE-OBS' value='%s' comment='Observation start time, UT'/>", fits_date_obs);
		header += sprintf(header, "<Property id='Instrument:Camera:Name' type='String'>%s</Property>", device->name);
		header += sprintf(header, "<FITSKeyword name='INSTRUME' value='%s' comment='Instrument'/>", device->name);
		header += sprintf(header, "<Property id='Instrument:Camera:XBinning' type='Int32' value='%d'/><Property id='Instrument:Camera:YBinning' type='Int32' value='%d'/>", horizontal_bin, vertical_bin);
		header += sprintf(header, "<FITSKeyword name='XBINNING' value='%d' comment='Binning factor, X-axis'/><FITSKeyword name='YBINNING' value='%d' comment='Binning factor, Y-axis'/>", horizontal_bin, vertical_bin);
		header += sprintf(header, "<Property id='Instrument:ExposureTime' type='Float32' value='%s'/>", indigo_dtoa(CCD_EXPOSURE_ITEM->number.target, b1));
		if (CCD_EXPOSURE_ITEM->number.target >= 1.0) {
			header += sprintf(header, "<FITSKeyword name='EXPTIME'  value='%20.2f' comment='Exposure time in seconds'/>", CCD_EXPOSURE_ITEM->number.target);
		} else {
			header += sprintf(header, "<FITSKeyword name='EXPTIME'  value='%20.4f' comment='Exposure time in seconds'/>", CCD_EXPOSURE_ITEM->number.target);
		}
		header += sprintf(header, "<Property id='Instrument:Sensor:XPixelSize' type='Float32' value='%s'/><Property id='Instrument:Sensor:YPixelSize' type='Float32' value='%s'/>", indigo_dtoa(CCD_INFO_PIXEL_WIDTH_ITEM->number.value * horizontal_bin, b1), indigo_dtoa(CCD_INFO_PIXEL_HEIGHT_ITEM->number.value * vertical_bin, b2));
		header += sprintf(header, "<FITSKeyword name='XPIXSZ'  value='%20.2f' comment='Pixel horizontal width in microns'/><FITSKeyword name='YPIXSZ' value='%20.2f' comment='Pixel vertical width in microns'/>", CCD_INFO_PIXEL_WIDTH_ITEM->number.value * horizontal_bin, CCD_INFO_PIXEL_HEIGHT_ITEM->number.value * vertical_bin);

		if (!CCD_TEMPERATURE_PROPERTY->hidden) {
			header += sprintf(header, "<Property id='Instrument:Sensor:Temperature' type='Float32' value='%s'/><Property id='Instrument:Sensor:TargetTemperature' type='Float32' value='%s'/>", indigo_dtoa(CCD_TEMPERATURE_ITEM->number.value, b1), indigo_dtoa(CCD_TEMPERATURE_ITEM->number.target, b2));
			header += sprintf(header, "<FITSKeyword name='CCD-TEMP' value='%20.2f' comment='CCD chip temperature in celsius'/>", CCD_TEMPERATURE_ITEM->number.value);
		}
		if (!CCD_GAIN_PROPERTY->hidden) {
			header += sprintf(header, "<Property id='Instrument:Camera:Gain' type='Float32' value='%s'/>", indigo_dtoa(CCD_GAIN_ITEM->number.value, b1));
			header += sprintf(header, "<FITSKeyword name='GAIN' value='%20.2f' comment='Gain'/>", CCD_GAIN_ITEM->number.value);
		}
		if (!CCD_OFFSET_PROPERTY->hidden) {
			header += sprintf(header, "<Property id='Instrument:Camera:Offset' type='Float32' value='%s'/>", indigo_dtoa(CCD_OFFSET_ITEM->number.value, b1));
			header += sprintf(header, "<FITSKeyword name='OFFSET' value='%20.2f' comment='Offset'/>", CCD_OFFSET_ITEM->number.value);
		}
		if (!CCD_GAMMA_PROPERTY->hidden) {
			header += sprintf(header, "<Property id='Instrument:Camera:Gamma' type='Float32' value='%s'/>", indigo_dtoa(CCD_GAMMA_ITEM->number.value, b1));
			header += sprintf(header, "<FITSKeyword name='GAMMA' value='%20.2f' comment='Gamma'/>", CCD_GAMMA_ITEM->number.value);
		}
		if (!CCD_LENS_PROPERTY->hidden) {
			if (CCD_LENS_APERTURE_ITEM->number.value > 0) {
				header += sprintf(header, "<Property id='Instrument:Camera:Aperture' type='Float32' value='%s'/>", indigo_dtoa(CCD_LENS_APERTURE_ITEM->number.value / 100, b1));
				header += sprintf(header, "<FITSKeyword name='APTDIA' value='%20.2f' comment='Aperture diameter (mm)'/>", CCD_LENS_APERTURE_ITEM->number.value * 10);
			}
			if (CCD_LENS_FOCAL_LENGTH_ITEM->number.value > 0) {
				header += sprintf(header, "<Property id='Instrument:Camera:FocalLength' type='Float32' value='%s'/>", indigo_dtoa(CCD_LENS_FOCAL_LENGTH_ITEM->number.value / 100, b1));
				header += sprintf(header, "<FITSKeyword name='FOCALLEN' value='%20.2f' comment='Focal length (mm)'/>", CCD_LENS_FOCAL_LENGTH_ITEM->number.value * 10);
			}
		}
		for (int i = 0; i < CCD_FITS_HEADERS_PROPERTY->count; i++) {
			indigo_item *item = CCD_FITS_HEADERS_PROPERTY->items + i;
			if (!strcmp(item->name, "FILTER")) {
				header += sprintf(header, "<Property id='Instrument:Filter:Name' type='String' value=%s/>", item->text.value);
				header += sprintf(header, "<FITSKeyword name='FILTER' value=%s comment='Name of the used filter'/>", item->text.value);
			} else if (!strcmp(item->name, "FOCUSPOS")) {
				header += sprintf(header, "<Property id='Instrument:Focuser:Position' type='String' value='%s'/>", item->text.value);
				header += sprintf(header, "<FITSKeyword name='FOCUSPOS' value='%s' comment='Focuser position'/>", item->text.value);
			}
		}
		if (keywords) {
			while (keywords->type) {
				if (!strcmp(keywords->name, "BAYERPAT")) {
					header += sprintf(header, "<FITSKeyword name='BAYERPAT' value='%s' comment='Bayer color filter array pattern'/>", keywords->string);
					header += sprintf(header, "<ColorFilterArray pattern='%s' width='2' height='2' name='%s Bayer Filter'/>", keywords->string, keywords->string);
				}
				keywords++;
			}
		}
		header += sprintf(header, "</Image><Metadata><Property id='XISF:CreationTime' type='String'>%s</Property><Property id='XISF:CreatorApplication' type='String'>INDIGO %d.%d-%s</Property>", date_time_end, INDIGO_VERSION_MAJOR(INDIGO_VERSION_CURRENT), INDIGO_VERSION_MINOR(INDIGO_VERSION_CURRENT), INDIGO_BUILD);
#ifdef INDIGO_LINUX
		header += sprintf(header, "<Property id='XISF:CreatorOS' type='String'>Linux</Property>");
#endif
#ifdef INDIGO_MACOS
		header += sprintf(header, "<Property id='XISF:CreatorOS' type='String'>macOS</Property>");
#endif
#ifdef INDIGO_WINDOWS
		header += sprintf(header, "<Property id='XISF:CreatorOS' type='String'>Windows</Property>");
#endif
		header += sprintf(header, "<Property id='XISF:BlockAlignmentSize' type='UInt16' value='2880'/></Metadata></xisf>");
		*(uint32_t *)((char*)data + 8) = (uint32_t)(header - (char *)data) - 16;
		INDIGO_DEBUG(indigo_debug("RAW to XISF conversion in %gs", get_time_hd() - start));
	} else if (CCD_IMAGE_FORMAT_RAW_ITEM->sw.value || CCD_IMAGE_FORMAT_RAW_SER_ITEM->sw.value) {
		indigo_raw_header *header = (indigo_raw_header *)((char*)data + FITS_HEADER_SIZE - sizeof(indigo_raw_header));
		if (naxis == 2 && byte_per_pixel == 1) {
			header->signature = INDIGO_RAW_MONO8;
		} else if (naxis == 2 && byte_per_pixel == 2) {
			header->signature = INDIGO_RAW_MONO16;
		} else if (naxis == 3 && byte_per_pixel == 1) {
			header->signature = INDIGO_RAW_RGB24;
		} else if (naxis == 3 && byte_per_pixel == 2) {
			header->signature = INDIGO_RAW_RGB48;
		}
		header->width = frame_width;
		header->height = frame_height;
		char *appendix = (char*)data + FITS_HEADER_SIZE + blobsize;
		if (bayerpat) {
			blobsize += sprintf(appendix, "SIMPLE=T;BAYERPAT='%s';", bayerpat);
		}
		// use semicolon as separator to append other items later
	} else if (jpeg_output) {
		memcpy(data, jpeg_data, jpeg_size);
		blobsize = jpeg_size;
	} else if (CCD_IMAGE_FORMAT_TIFF_ITEM->sw.value) {
		void *tiff_data = NULL;
		unsigned long tiff_size = 0;
		raw_to_tiff(device, data, frame_width, frame_height, bpp, horizontal_bin, vertical_bin, &tiff_data, &tiff_size, keywords);
		if (tiff_data) {
			if (tiff_size < blobsize + FITS_HEADER_SIZE) {
				memcpy(data, tiff_data, tiff_size);
				blobsize = tiff_size;
			} else {
				indigo_error("TIFF Size > BLOB Size");
			}
			free(tiff_data);
		}
	}
	void *blob_value = NULL;
	long blob_size = 0;
	if (CCD_IMAGE_FORMAT_FITS_ITEM->sw.value) {
		blob_value = (char*)data + FITS_HEADER_SIZE - header_size;
		blob_size = header_size + blobsize;
	} else if (CCD_IMAGE_FORMAT_XISF_ITEM->sw.value) {
		blob_value = data;
		blob_size = FITS_HEADER_SIZE + blobsize;
	} else if (CCD_IMAGE_FORMAT_RAW_ITEM->sw.value || CCD_IMAGE_FORMAT_RAW_SER_ITEM->sw.value) {
		blob_value = (char*)data + FITS_HEADER_SIZE - sizeof(indigo_raw_header);
		blob_size = blobsize + sizeof(indigo_raw_header);
	} else if (jpeg_output) {
		blob_value = data;
		blob_size = blobsize;
	} else if (CCD_IMAGE_FORMAT_TIFF_ITEM->sw.value) {
		blob_value = data;
		blob_size = blobsize;
	}
	if (CCD_UPLOAD_MODE_LOCAL_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
		char *suffix = "";
		bool use_avi = false;
		bool use_ser = false;
		if (CCD_IMAGE_FORMAT_FITS_ITEM->sw.value) {
			suffix = ".fits";
		} else if (CCD_IMAGE_FORMAT_XISF_ITEM->sw.value) {
			suffix = ".xisf";
		} else if (CCD_IMAGE_FORMAT_RAW_ITEM->sw.value) {
			suffix = ".raw";
		} else if (CCD_IMAGE_FORMAT_JPEG_ITEM->sw.value) {
			suffix = ".jpeg";
		} else if (CCD_IMAGE_FORMAT_TIFF_ITEM->sw.value) {
			suffix = ".tiff";
		} else if (CCD_IMAGE_FORMAT_JPEG_AVI_ITEM->sw.value) {
			if (streaming) {
				suffix = ".avi";
				use_avi = true;
			} else {
				suffix = ".jpeg";
			}
		} else if (CCD_IMAGE_FORMAT_RAW_SER_ITEM->sw.value) {
			if (streaming) {
				suffix = ".ser";
				use_ser = true;
			} else {
				suffix = ".raw";
			}
		}
		char *message = NULL;
		indigo_uni_handle *handle = { 0 };
		char file_name[INDIGO_VALUE_SIZE] = { 0 };
		size_t dir_length = 0;
		if (!(use_avi || use_ser) || CCD_CONTEXT->video_stream == NULL) {
			// the folder and the file name are expanded at the same time, so their date and time placeholders agree
			time_t save_time = time(NULL);
			char folder[PATH_MAX];
			if (local_folder(device, save_time, folder, sizeof(folder), &dir_length) && (indigo_is_sandboxed || indigo_uni_mkdir(folder))) {
				if (create_file_name(device, blob_value, blob_size, save_time, folder, CCD_LOCAL_MODE_PREFIX_ITEM->text.value, suffix, file_name, sizeof(file_name))) {
					unserve_existing_file(file_name, dir_length);
					INDIGO_COPY_VALUE(CCD_IMAGE_FILE_ITEM->text.value, file_name);
					CCD_IMAGE_FILE_PROPERTY->state = INDIGO_OK_STATE;
					// a stream is registered when it is finalized, with DIR as it is now
					CCD_CONTEXT->video_stream_dir_length = dir_length;
					if (use_avi) {
						CCD_CONTEXT->video_stream = gwavi_open(file_name, frame_width, frame_height, "MJPG", 5);
					} else if (use_ser) {
						CCD_CONTEXT->video_stream = indigo_ser_open(file_name, (char*)data + FITS_HEADER_SIZE - sizeof(indigo_raw_header));
					} else {
						handle = indigo_uni_create_file(file_name, -INDIGO_LOG_TRACE);
					}
				} else {
					CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
					message = "Failed to create file name";
				}
			} else {
				CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
				message = "Failed to create storage directory, image can not be saved on server";
			}
		}
		if (CCD_CONTEXT->video_stream != NULL) {
			if (use_avi) {
				if (!gwavi_add_frame((struct gwavi_t *)(CCD_CONTEXT->video_stream), data, blobsize)) {
					CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
					message = strerror(errno);
				}
			} else if (use_ser) {
				if (!indigo_ser_add_frame((indigo_ser *)(CCD_CONTEXT->video_stream), (char*)data + FITS_HEADER_SIZE - sizeof(indigo_raw_header))) {
					CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
					message = strerror(errno);
				}
			}
		} else if (handle != NULL) {
			if (indigo_uni_write(handle, blob_value, blob_size) != (long)blob_size) {
				CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
				message = strerror(errno);
			}
			indigo_uni_close(&handle);
			if (CCD_IMAGE_FILE_PROPERTY->state == INDIGO_ALERT_STATE) {
				file_remove(file_name);
			} else {
				serve_saved_file(file_name, dir_length);
			}
		} else if (message == NULL) {
			CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
			message = strerror(errno);
		}
		indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, message);
		INDIGO_DEBUG(indigo_debug("Local save in %gs", get_time_hd() - start));
	}
	if (CCD_UPLOAD_MODE_CLIENT_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
		*CCD_IMAGE_ITEM->blob.url = 0;
		CCD_IMAGE_ITEM->blob.value = blob_value;
		CCD_IMAGE_ITEM->blob.size = blob_size;
		if (CCD_IMAGE_FORMAT_FITS_ITEM->sw.value) {
			strcpy(CCD_IMAGE_ITEM->blob.format, ".fits");
		} else if (CCD_IMAGE_FORMAT_XISF_ITEM->sw.value) {
			strcpy(CCD_IMAGE_ITEM->blob.format, ".xisf");
		} else if (CCD_IMAGE_FORMAT_RAW_ITEM->sw.value || CCD_IMAGE_FORMAT_RAW_SER_ITEM->sw.value) {
			strcpy(CCD_IMAGE_ITEM->blob.format, ".raw");
		} else if (jpeg_output) {
			strcpy(CCD_IMAGE_ITEM->blob.format, ".jpeg");
		} else if (CCD_IMAGE_FORMAT_TIFF_ITEM->sw.value) {
			strcpy(CCD_IMAGE_ITEM->blob.format, ".tiff");
		}
		CCD_IMAGE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_IMAGE_PROPERTY, NULL);
		INDIGO_DEBUG(indigo_debug("Client upload in %gs", get_time_hd() - start));
	}
	indigo_update_property(device, CCD_FPS_PROPERTY, NULL);
	if (jpeg_data) {
		free(jpeg_data);
	}
	if (histogram_data) {
		free(histogram_data);
	}
}

// CCD_IMAGE and its copies cached by agents refer to the published image until the next one is published, so it can't be freed before
static void retain_converted_image(indigo_device *device, void *image, unsigned long size) {
	char *value = CCD_IMAGE_ITEM->blob.value;
	if (value >= (char *)image && value < (char *)image + size) {
		free(CCD_CONTEXT->converted_image);
		CCD_CONTEXT->converted_image = image;
	} else {
		free(image);
	}
}

void indigo_process_dslr_image(indigo_device *device, void *data, unsigned long data_size, const char *suffix, bool streaming) {
	assert(device != NULL);
	assert(data != NULL);
	double start = get_time_hd();
	double diff = start - CCD_CONTEXT->last_frame;
	if (diff > 100 || diff < 0.0001) {
		CCD_FPS_ITEM->number.value = 0;
	} else {
		CCD_FPS_ITEM->number.value = 1 / diff;
	}
	CCD_CONTEXT->last_frame = start;
	if (streaming && CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM->number.value > 0) {
		double limit = 1 / CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM->number.value;
		double diff = start - CCD_CONTEXT->last_report;
		if (diff < limit) {
			device->dont_update = true;
		} else {
			device->dont_update = false;
			CCD_CONTEXT->last_report = start;
		}
	}
	// a NULL suffix (a camera file name without an extension) is an empty one, a longer suffix is cut to 15 characters
	char standard_suffix[16] = { 0 };
	if (suffix != NULL) {
		strncpy(standard_suffix, suffix, sizeof(standard_suffix) - 1);
	}
	for (char *pnt = standard_suffix; *pnt; pnt++) {
		*pnt = tolower(*pnt);
	}
	if (!strcmp(standard_suffix, ".jpg"))
		strcpy(standard_suffix, ".jpeg");
	if (CCD_IMAGE_FORMAT_RAW_ITEM->sw.value && !strcmp(standard_suffix, ".jpeg")) {
		void *image = NULL;
		struct indigo_jpeg_decompress_struct cinfo;
		struct jpeg_error_mgr jerr;
		cinfo.pub.err = jpeg_std_error(&jerr);
		/* override default exit() and return 2 lines below */
		jerr.error_exit = jpeg_decompress_error_callback;
		/* Jump here in case of a decmpression error */
		if (setjmp(cinfo.jpeg_error)) {
			if (image) {
				free(image);
				image = NULL;
			}
			jpeg_destroy_decompress(&cinfo.pub);
			INDIGO_ERROR(indigo_error("JPEG decompression failed"));
			CCD_IMAGE_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, CCD_IMAGE_PROPERTY, "JPEG decompression failed");
			return;
		}
		jpeg_create_decompress(&cinfo.pub);
		jpeg_mem_src(&cinfo.pub, data, data_size);
		if (jpeg_read_header(&cinfo.pub, TRUE) == 1) {
			jpeg_start_decompress(&cinfo.pub);
			int components = cinfo.pub.output_components;
			int frame_width = cinfo.pub.output_width;
			int frame_height = cinfo.pub.output_height;
			int row_stride = frame_width * components;
			int image_size = frame_height * row_stride;
			image = indigo_safe_malloc(image_size + FITS_HEADER_SIZE);
			while (cinfo.pub.output_scanline < cinfo.pub.output_height) {
				unsigned char *buffer_array[1];
				buffer_array[0] = (unsigned char *)image + FITS_HEADER_SIZE + (cinfo.pub.output_scanline) * row_stride;
				jpeg_read_scanlines(&cinfo.pub, buffer_array, 1);
			}
			jpeg_finish_decompress(&cinfo.pub);
			jpeg_destroy_decompress(&cinfo.pub);
			//indigo_process_image(device, intermediate_image, frame_width, frame_height, components * 8, true, true, NULL, streaming);
			indigo_raw_header *header = (indigo_raw_header *)((char*)image + FITS_HEADER_SIZE - sizeof(indigo_raw_header));
			header->signature = components == 1 ? INDIGO_RAW_MONO8 : INDIGO_RAW_RGB24;
			header->width = frame_width;
			header->height = frame_height;
			if (CCD_UPLOAD_MODE_LOCAL_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
				char file_name[INDIGO_VALUE_SIZE] = {0};
				char *message = NULL;
				// the folder and the file name are expanded at the same time, so their date and time placeholders agree
				time_t save_time = time(NULL);
				char folder[PATH_MAX];
				size_t dir_length = 0;
				if (local_folder(device, save_time, folder, sizeof(folder), &dir_length) && (indigo_is_sandboxed || indigo_uni_mkdir(folder))) {
					if (create_file_name(device, data, data_size, save_time, folder, CCD_LOCAL_MODE_PREFIX_ITEM->text.value, ".raw", file_name, sizeof(file_name))) {
						unserve_existing_file(file_name, dir_length);
						INDIGO_COPY_VALUE(CCD_IMAGE_FILE_ITEM->text.value, file_name);
						CCD_IMAGE_FILE_PROPERTY->state = INDIGO_OK_STATE;
						indigo_uni_handle *handle = indigo_uni_create_file(file_name, -INDIGO_LOG_TRACE);
						if (handle != NULL) {
							if (indigo_uni_write(handle, (char*)image + FITS_HEADER_SIZE - sizeof(indigo_raw_header), image_size + sizeof(indigo_raw_header)) != (long)(image_size + sizeof(indigo_raw_header))) {
								CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
								message = strerror(errno);
							}
							indigo_uni_close(&handle);
							if (CCD_IMAGE_FILE_PROPERTY->state == INDIGO_ALERT_STATE) {
								file_remove(file_name);
							} else {
								serve_saved_file(file_name, dir_length);
							}
						} else {
							CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
							message = strerror(errno);
						}
					} else {
						CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
						message = "Failed to create file name";
					}
				} else {
					CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
					message = "Failed to create storage directory, image can not be saved on server";
				}
				indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, message);
				INDIGO_DEBUG(indigo_debug("Local save in %gs", get_time_hd() - start));
			}
			if (CCD_UPLOAD_MODE_CLIENT_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
				*CCD_IMAGE_ITEM->blob.url = 0;
				// a frame suppressed by the update limit doesn't replace the published one
				if (!device->dont_update) {
					CCD_IMAGE_ITEM->blob.value = (char*)image + FITS_HEADER_SIZE - sizeof(indigo_raw_header);
					CCD_IMAGE_ITEM->blob.size = image_size + sizeof(indigo_raw_header);
					INDIGO_COPY_NAME(CCD_IMAGE_ITEM->blob.format, ".raw");
				}
				CCD_IMAGE_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, CCD_IMAGE_PROPERTY, NULL);
				INDIGO_DEBUG(indigo_debug("Client upload in %gs", get_time_hd() - start));
			}
			retain_converted_image(device, image, image_size + FITS_HEADER_SIZE);
			return;
		}
	} else if (CCD_IMAGE_FORMAT_FITS_ITEM->sw.value || CCD_IMAGE_FORMAT_XISF_ITEM->sw.value || CCD_IMAGE_FORMAT_RAW_ITEM->sw.value) {
		void *image = NULL;
		indigo_dslr_raw_image_s output_image = {0};
		indigo_dslr_raw_image_info_s image_info;
		int rc;
		rc = indigo_dslr_raw_image_info((void *)data, data_size, &image_info);
		if (rc == LIBRAW_SUCCESS) {
			rc = indigo_dslr_raw_process_image((void *)data, data_size, &output_image);
		}
		if (rc != LIBRAW_SUCCESS) {
			if (output_image.data != NULL) {
				free(output_image.data);
			}
			INDIGO_ERROR(indigo_error("Selected source format cannot be converted"));
			CCD_IMAGE_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, CCD_IMAGE_PROPERTY, "Selected source format cannot be converted, please use camera RAW as a source");
			return;
		}
		indigo_fits_keyword keywords[] = {
			{ INDIGO_FITS_STRING, "BAYERPAT", .string = output_image.bayer_pattern, "Bayer color pattern" },
			{ INDIGO_FITS_NUMBER, "ISOSPEED", .number = image_info.iso_speed, "ISO camera setting" },
			{ 0 }, //Placeholder for temperature
			{ 0 }
		};
		int index = 2;
		if (image_info.temperature > -273.15f) {
			keywords[index++] = (indigo_fits_keyword) { INDIGO_FITS_NUMBER, "CCD-TEMP", .number = image_info.temperature, "CCD temperature [celcius]"};
		}
		image = indigo_alloc_blob_buffer((long)output_image.size + FITS_HEADER_SIZE);
		memcpy((char*)image + FITS_HEADER_SIZE, output_image.data, output_image.size);
		free(output_image.data);
		void *published_value = CCD_IMAGE_ITEM->blob.value;
		long published_size = CCD_IMAGE_ITEM->blob.size;
		char published_format[INDIGO_NAME_SIZE];
		INDIGO_COPY_NAME(published_format, CCD_IMAGE_ITEM->blob.format);
		indigo_process_image(device, image, output_image.width, output_image.height, output_image.bits, true, true, keywords, streaming);
		// a frame suppressed by the update limit doesn't replace the published one
		if (device->dont_update) {
			CCD_IMAGE_ITEM->blob.value = published_value;
			CCD_IMAGE_ITEM->blob.size = published_size;
			INDIGO_COPY_NAME(CCD_IMAGE_ITEM->blob.format, published_format);
		}
		retain_converted_image(device, image, output_image.size + FITS_HEADER_SIZE);
		return;
	}
	if (CCD_UPLOAD_MODE_LOCAL_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
		bool use_avi = false;
		indigo_uni_handle *handle = { 0 };
		char *message = NULL;
		char file_name[INDIGO_VALUE_SIZE] = {0};
		size_t dir_length = 0;
		if (CCD_IMAGE_FORMAT_NATIVE_AVI_ITEM->sw.value && !strcmp(standard_suffix, ".jpeg") && streaming) {
			strcpy(standard_suffix, ".avi");
			use_avi = true;
		}
		if (!use_avi || CCD_CONTEXT->video_stream == NULL) {
			// the folder and the file name are expanded at the same time, so their date and time placeholders agree
			time_t save_time = time(NULL);
			char folder[PATH_MAX];
			if (local_folder(device, save_time, folder, sizeof(folder), &dir_length) && (indigo_is_sandboxed || indigo_uni_mkdir(folder))) {
				if (create_file_name(device, data, data_size, save_time, folder, CCD_LOCAL_MODE_PREFIX_ITEM->text.value, standard_suffix, file_name, sizeof(file_name))) {
					unserve_existing_file(file_name, dir_length);
					INDIGO_COPY_VALUE(CCD_IMAGE_FILE_ITEM->text.value, file_name);
					CCD_IMAGE_FILE_PROPERTY->state = INDIGO_OK_STATE;
					// a stream is registered when it is finalized, with DIR as it is now
					CCD_CONTEXT->video_stream_dir_length = dir_length;
					if (use_avi) {
						struct indigo_jpeg_decompress_struct cinfo;
						struct jpeg_error_mgr jerr;
						cinfo.pub.err = jpeg_std_error(&jerr);
						/* override default exit() and return 2 lines below */
						jerr.error_exit = jpeg_decompress_error_callback;
						/* Jump here in case of a decmpression error */
						if (setjmp(cinfo.jpeg_error)) {
							jpeg_destroy_decompress(&cinfo.pub);
							INDIGO_ERROR(indigo_error("JPEG decompression failed"));
							CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
							indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, "JPEG decompression failed");
							return;
						}
						jpeg_create_decompress(&cinfo.pub);
						jpeg_mem_src(&cinfo.pub, data, data_size);
						jpeg_read_header(&cinfo.pub, TRUE);
						jpeg_destroy_decompress(&cinfo.pub);
						CCD_CONTEXT->video_stream = gwavi_open(file_name, cinfo.pub.image_width, cinfo.pub.image_height, "MJPG", 5);
					} else {
						handle = indigo_uni_create_file(file_name, -INDIGO_LOG_TRACE);
					}
				} else {
					CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
					message = "Failed to create file name";
				}
			} else {
				CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
				message = "Failed to create storage directory, image can not be saved on server";
			}
		}
		if (CCD_CONTEXT->video_stream != NULL) {
			if (use_avi) {
				if (!gwavi_add_frame((struct gwavi_t *)(CCD_CONTEXT->video_stream), data, data_size)) {
					CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
					message = strerror(errno);
				}
			}
		} else if (handle != NULL) {
			if (indigo_uni_write(handle, data, data_size) != (long)data_size) {
				CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
				message = strerror(errno);
			}
			indigo_uni_close(&handle);
			if (CCD_IMAGE_FILE_PROPERTY->state == INDIGO_ALERT_STATE) {
				file_remove(file_name);
			} else {
				serve_saved_file(file_name, dir_length);
			}
		} else {
			CCD_IMAGE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
			message = strerror(errno);
		}
		indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, message);
		INDIGO_DEBUG(indigo_debug("Local save in %gs", get_time_hd() - start));
	}
	if (CCD_UPLOAD_MODE_CLIENT_ITEM->sw.value || CCD_UPLOAD_MODE_BOTH_ITEM->sw.value) {
		*CCD_IMAGE_ITEM->blob.url = 0;
		// a frame suppressed by the update limit doesn't replace the published one
		if (!device->dont_update) {
			CCD_IMAGE_ITEM->blob.value = data;
			CCD_IMAGE_ITEM->blob.size = data_size;
			INDIGO_COPY_NAME(CCD_IMAGE_ITEM->blob.format, standard_suffix);
		}
		CCD_IMAGE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, CCD_IMAGE_PROPERTY, NULL);
		INDIGO_DEBUG(indigo_debug("Client upload in %gs", get_time_hd() - start));
	}
	indigo_update_property(device, CCD_FPS_PROPERTY, NULL);
}

static void process_dslr_preview_histogram(indigo_device *device, void *data, unsigned long size) {
	struct indigo_jpeg_decompress_struct cinfo = { 0 };
	struct jpeg_error_mgr errors;
	cinfo.pub.err = jpeg_std_error(&errors);
	errors.error_exit = jpeg_decompress_error_callback;
	if (setjmp(cinfo.jpeg_error)) {
		jpeg_destroy_decompress(&cinfo.pub);
		CCD_PREVIEW_HISTOGRAM_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, "JPEG preview decompression failed");
		return;
	}
	jpeg_create_decompress(&cinfo.pub);
	jpeg_mem_src(&cinfo.pub, data, size);
	jpeg_read_header(&cinfo.pub, TRUE);
	cinfo.pub.out_color_space = JCS_RGB;
	jpeg_start_decompress(&cinfo.pub);
	// Decode one row at a time: native DSLR previews can contain tens of megapixels.
	unsigned long bins[3][256] = { { 0 } };
	unsigned long *histo[] = { bins[0], bins[1], bins[2] };
	JSAMPARRAY row = (*cinfo.pub.mem->alloc_sarray)((j_common_ptr)&cinfo.pub, JPOOL_IMAGE, cinfo.pub.output_width * 3, 1);
	while (cinfo.pub.output_scanline < cinfo.pub.output_height) {
		jpeg_read_scanlines(&cinfo.pub, row, 1);
		for (unsigned x = 0; x < cinfo.pub.output_width; x++) {
			for (unsigned channel = 0; channel < 3; channel++) {
				bins[channel][row[0][3 * x + channel]]++;
			}
		}
	}
	jpeg_finish_decompress(&cinfo.pub);
	jpeg_destroy_decompress(&cinfo.pub);
	uint8_t raw[128 * 256 * 3];
	render_histogram(histo, raw);
	void *histogram = NULL;
	unsigned long histogram_size = 0;
	indigo_raw_to_jpeg_with_quality(device, raw, 256, 128, 24, NULL, &histogram, &histogram_size, NULL, NULL, 0, 0, 0, 75);
	if (histogram && histogram_size) {
		publish_preview(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, &CCD_CONTEXT->preview_histogram, &CCD_CONTEXT->preview_histogram_size, histogram, histogram_size);
	} else {
		CCD_PREVIEW_HISTOGRAM_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_PREVIEW_HISTOGRAM_PROPERTY, NULL);
	}
	free(histogram);
}

void indigo_process_dslr_preview_image(indigo_device* device, void* data, unsigned long blobsize) {
	// a frame suppressed by the update limit doesn't replace the published preview
	if (device->dont_update) {
		return;
	}
	publish_preview(device, CCD_PREVIEW_IMAGE_PROPERTY, &CCD_CONTEXT->preview_image, &CCD_CONTEXT->preview_image_size, data, blobsize);
	if (CCD_PREVIEW_ENABLED_WITH_HISTOGRAM_ITEM->sw.value) {
		process_dslr_preview_histogram(device, data, blobsize);
	}
}

void indigo_finalize_video_stream(indigo_device *device) {
	if (device->dont_update) {
		device->dont_update = false;
		indigo_update_property(device, CCD_STREAMING_PROPERTY, NULL);
	}
	if (CCD_CONTEXT->video_stream) {
		if (CCD_IMAGE_FORMAT_JPEG_AVI_ITEM->sw.value) {
			gwavi_close((struct gwavi_t *)(CCD_CONTEXT->video_stream));
			CCD_CONTEXT->video_stream = NULL;
			serve_saved_file(CCD_IMAGE_FILE_ITEM->text.value, CCD_CONTEXT->video_stream_dir_length);
			CCD_IMAGE_FILE_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, NULL);
		} else if (CCD_IMAGE_FORMAT_RAW_SER_ITEM->sw.value) {
			indigo_ser_close((indigo_ser *)(CCD_CONTEXT->video_stream));
			CCD_CONTEXT->video_stream = NULL;
			serve_saved_file(CCD_IMAGE_FILE_ITEM->text.value, CCD_CONTEXT->video_stream_dir_length);
			CCD_IMAGE_FILE_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, NULL);
		}
	}
}

void indigo_finalize_dslr_video_stream(indigo_device *device) {
	if (device->dont_update) {
		device->dont_update = false;
		indigo_update_property(device, CCD_STREAMING_PROPERTY, NULL);
	}
	if (CCD_CONTEXT->video_stream) {
		if (CCD_IMAGE_FORMAT_NATIVE_AVI_ITEM->sw.value) {
			gwavi_close((struct gwavi_t *)(CCD_CONTEXT->video_stream));
			CCD_CONTEXT->video_stream = NULL;
			serve_saved_file(CCD_IMAGE_FILE_ITEM->text.value, CCD_CONTEXT->video_stream_dir_length);
			CCD_IMAGE_FILE_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, CCD_IMAGE_FILE_PROPERTY, NULL);
		}
	}
}

// use formats like this:
//	..., "%%20d", int_value);
//	..., "%%20f", double_value);
//	..., "%'%s'", string);
//	..., "%20c", bool_value ? 'T' : 'F');
//	..., "%%20d / comment", int_value);
//	..., "%%20f / comment", double_value);
//	..., "%'%s'%*c / comment", string, (int)(18 - strlen(string)), ' ');
//	..., "%20c / comment", bool_value ? 'T' : 'F');

indigo_result indigo_set_fits_header(indigo_client *client, char *device, char *name, char *format, ...) {
	char key[9] = "";
	char value[71] = "";
	strncpy(key, name, 8);
	va_list args;
	va_start(args, format);
	vsnprintf(value, 70, format, args);
	va_end(args);
	char *names[] = { CCD_SET_FITS_HEADER_KEYWORD_ITEM_NAME, CCD_SET_FITS_HEADER_VALUE_ITEM_NAME };
	char *values[] = { NULL, NULL };
	values[0] = key;
	values[1] = value;
	return indigo_change_text_property(client, device, CCD_SET_FITS_HEADER_PROPERTY_NAME, 2, (const char **)names, (const char **)values);
}

indigo_result indigo_remove_fits_header(indigo_client *client, char *device, char *name) {
	return indigo_change_text_property_1(client, device, CCD_REMOVE_FITS_HEADERS_PROPERTY_NAME, CCD_REMOVE_FITS_HEADER_KEYWORD_ITEM_NAME, name);
}
