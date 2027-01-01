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

/** INDIGO Imager agent
 \file indigo_agent_imager.c
 */

#define DRIVER_VERSION 0x0300004C
#define DRIVER_NAME	"indigo_agent_imager"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>

#ifdef INDIGO_WINDOWS
#include <windows.h>
#else
#include <sys/statvfs.h>
#endif

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_filter.h>
#include <indigo/indigo_ccd_driver.h>
#include <indigo/indigo_raw_utils.h>
#include <indigo/indigo_bahtinov.h>
#include <indigo/indigo_align.h>
#include <indigo/indigo_polynomial_fit.h>

#include "indigo_agent_imager.h"

#define DEVICE_PRIVATE_DATA										((imager_agent_private_data *)device->private_data)
#define CLIENT_PRIVATE_DATA										((imager_agent_private_data *)FILTER_CLIENT_CONTEXT->device->private_data)

#define AGENT_IMAGER_BATCH_PROPERTY						(DEVICE_PRIVATE_DATA->agent_imager_batch_property)
#define AGENT_IMAGER_BATCH_COUNT_ITEM    			(AGENT_IMAGER_BATCH_PROPERTY->items+0)
#define AGENT_IMAGER_BATCH_EXPOSURE_ITEM  		(AGENT_IMAGER_BATCH_PROPERTY->items+1)
#define AGENT_IMAGER_BATCH_DELAY_ITEM     		(AGENT_IMAGER_BATCH_PROPERTY->items+2)
#define AGENT_IMAGER_BATCH_FRAMES_TO_SKIP_BEFORE_DITHER_ITEM	(AGENT_IMAGER_BATCH_PROPERTY->items+3)
#define AGENT_IMAGER_BATCH_PAUSE_AFTER_TRANSIT_ITEM     	(AGENT_IMAGER_BATCH_PROPERTY->items+4)

#define AGENT_IMAGER_FOCUS_PROPERTY									(DEVICE_PRIVATE_DATA->agent_imager_focus_property)
#define AGENT_IMAGER_FOCUS_INITIAL_ITEM    					(AGENT_IMAGER_FOCUS_PROPERTY->items+0) // obsolete
#define AGENT_IMAGER_FOCUS_FINAL_ITEM  							(AGENT_IMAGER_FOCUS_PROPERTY->items+1) // obsolete
#define AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM 	(AGENT_IMAGER_FOCUS_PROPERTY->items+2)
#define AGENT_IMAGER_FOCUS_ITERATIVE_FINAL_ITEM  		(AGENT_IMAGER_FOCUS_PROPERTY->items+3)
#define AGENT_IMAGER_FOCUS_UCURVE_SAMPLES_ITEM  		(AGENT_IMAGER_FOCUS_PROPERTY->items+4)
#define AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM  				(AGENT_IMAGER_FOCUS_PROPERTY->items+5)
#define AGENT_IMAGER_FOCUS_BAHTINOV_ANGLE_ITEM  		(AGENT_IMAGER_FOCUS_PROPERTY->items+6)
#define AGENT_IMAGER_FOCUS_BRACKETING_STEP_ITEM  		(AGENT_IMAGER_FOCUS_PROPERTY->items+7)
#define AGENT_IMAGER_FOCUS_BACKLASH_ITEM     				(AGENT_IMAGER_FOCUS_PROPERTY->items+8)
#define AGENT_IMAGER_FOCUS_BACKLASH_OVERSHOOT_ITEM  (AGENT_IMAGER_FOCUS_PROPERTY->items+9)
#define AGENT_IMAGER_FOCUS_STACK_ITEM								(AGENT_IMAGER_FOCUS_PROPERTY->items+10)
#define AGENT_IMAGER_FOCUS_REPEAT_ITEM							(AGENT_IMAGER_FOCUS_PROPERTY->items+11)
#define AGENT_IMAGER_FOCUS_DELAY_ITEM								(AGENT_IMAGER_FOCUS_PROPERTY->items+12)

#define AGENT_IMAGER_FOCUS_FAILURE_PROPERTY		(DEVICE_PRIVATE_DATA->agent_imager_focus_failure_property)
#define AGENT_IMAGER_FOCUS_FAILURE_STOP_ITEM  (AGENT_IMAGER_FOCUS_FAILURE_PROPERTY->items+0)
#define AGENT_IMAGER_FOCUS_FAILURE_RESTORE_ITEM  (AGENT_IMAGER_FOCUS_FAILURE_PROPERTY->items+1)

#define AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY		(DEVICE_PRIVATE_DATA->agent_imager_focus_estimator_property)
#define AGENT_IMAGER_FOCUS_ESTIMATOR_UCURVE_ITEM  (AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY->items+0)
#define AGENT_IMAGER_FOCUS_ESTIMATOR_HFD_PEAK_ITEM  (AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY->items+1)
#define AGENT_IMAGER_FOCUS_ESTIMATOR_RMS_CONTRAST_ITEM  (AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY->items+2)
#define AGENT_IMAGER_FOCUS_ESTIMATOR_BAHTINOV_ITEM  (AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY->items+3)

#define AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY		(DEVICE_PRIVATE_DATA->agent_imager_download_file_property)
#define AGENT_IMAGER_DOWNLOAD_FILE_ITEM    		(AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY->items+0)

#define AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY	(DEVICE_PRIVATE_DATA->agent_imager_download_files_property)
#define AGENT_IMAGER_DOWNLOAD_FILES_REFRESH_ITEM    (AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->items+0)
// the download list covers the files at most DOWNLOAD_MAX_DEPTH folders below CCD_LOCAL_MODE.DIR, at most DOWNLOAD_MAX_COUNT of them;
// with REFRESH the list stays within the item limit of a client request, so a client may send it back whole
#define DOWNLOAD_MAX_COUNT										(INDIGO_PROTOCOL_ITEM_LIMIT - 1)
#define DOWNLOAD_MAX_DEPTH										4

#define AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY	(DEVICE_PRIVATE_DATA->agent_imager_download_image_property)
#define AGENT_IMAGER_DOWNLOAD_IMAGE_ITEM    	(AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY->items+0)

#define AGENT_IMAGER_DELETE_FILE_PROPERTY			(DEVICE_PRIVATE_DATA->agent_imager_delete_file_property)
#define AGENT_IMAGER_DELETE_FILE_ITEM    			(AGENT_IMAGER_DELETE_FILE_PROPERTY->items+0)

#define AGENT_IMAGER_DISK_USAGE_PROPERTY			(DEVICE_PRIVATE_DATA->agent_imager_disk_usage_property)
#define AGENT_IMAGER_DISK_USAGE_TOTAL_ITEM			(AGENT_IMAGER_DISK_USAGE_PROPERTY->items+0)
#define AGENT_IMAGER_DISK_USAGE_USED_ITEM			(AGENT_IMAGER_DISK_USAGE_PROPERTY->items+1)
#define AGENT_IMAGER_DISK_USAGE_FREE_ITEM			(AGENT_IMAGER_DISK_USAGE_PROPERTY->items+2)

#define AGENT_IMAGER_CAPTURE_PROPERTY					(DEVICE_PRIVATE_DATA->agent_imager_capture_property)
#define AGENT_IMAGER_CAPTURE_ITEM  						(AGENT_IMAGER_CAPTURE_PROPERTY->items+0)

#define AGENT_START_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->agent_start_process_property)
#define AGENT_IMAGER_START_PREVIEW_1_ITEM  		(AGENT_START_PROCESS_PROPERTY->items+0)
#define AGENT_IMAGER_START_PREVIEW_ITEM  			(AGENT_START_PROCESS_PROPERTY->items+1)
#define AGENT_IMAGER_START_EXPOSURE_ITEM  		(AGENT_START_PROCESS_PROPERTY->items+2)
#define AGENT_IMAGER_START_STREAMING_ITEM 		(AGENT_START_PROCESS_PROPERTY->items+3)
#define AGENT_IMAGER_START_FOCUSING_ITEM 			(AGENT_START_PROCESS_PROPERTY->items+4)
#define AGENT_IMAGER_CLEAR_SELECTION_ITEM			(AGENT_START_PROCESS_PROPERTY->items+5)
#define AGENT_RESET_ITEM 											(AGENT_START_PROCESS_PROPERTY->items+6)

#define AGENT_PAUSE_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->agent_pause_process_property)
#define AGENT_PAUSE_PROCESS_ITEM      				(AGENT_PAUSE_PROCESS_PROPERTY->items+0)
#define AGENT_PAUSE_PROCESS_WAIT_ITEM      		(AGENT_PAUSE_PROCESS_PROPERTY->items+1)
#define AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM      	(AGENT_PAUSE_PROCESS_PROPERTY->items+2)

#define AGENT_ABORT_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->agent_abort_process_property)
#define AGENT_ABORT_PROCESS_ITEM      				(AGENT_ABORT_PROCESS_PROPERTY->items+0)

#define AGENT_PROCESS_FEATURES_PROPERTY				(DEVICE_PRIVATE_DATA->agent_process_features_property)
#define AGENT_IMAGER_ENABLE_DITHERING_FEATURE_ITEM	(AGENT_PROCESS_FEATURES_PROPERTY->items+0)
#define AGENT_IMAGER_DITHER_AFTER_BATCH_FEATURE_ITEM	(AGENT_PROCESS_FEATURES_PROPERTY->items+1)
#define AGENT_IMAGER_PAUSE_AFTER_TRANSIT_FEATURE_ITEM		(AGENT_PROCESS_FEATURES_PROPERTY->items+2)
#define AGENT_IMAGER_APPLY_FILTER_OFFSETS_FEATURE_ITEM				(AGENT_PROCESS_FEATURES_PROPERTY->items+3)
#define AGENT_IMAGER_MACRO_MODE_FEATURE_ITEM	(AGENT_PROCESS_FEATURES_PROPERTY->items+4)

#define AGENT_WHEEL_FILTER_PROPERTY						(DEVICE_PRIVATE_DATA->agent_wheel_filter_property)
#define FILTER_SLOT_COUNT											24

#define AGENT_FOCUSER_CONTROL_PROPERTY				(DEVICE_PRIVATE_DATA->agent_focuser_control_property)
#define AGENT_FOCUSER_FOCUS_IN_ITEM      			(AGENT_FOCUSER_CONTROL_PROPERTY->items+0)
#define AGENT_FOCUSER_FOCUS_OUT_ITEM      		(AGENT_FOCUSER_CONTROL_PROPERTY->items+1)

#define AGENT_IMAGER_STATS_PROPERTY						(DEVICE_PRIVATE_DATA->agent_stats_property)
#define AGENT_IMAGER_STATS_EXPOSURE_ITEM      (AGENT_IMAGER_STATS_PROPERTY->items+0)
#define AGENT_IMAGER_STATS_DELAY_ITEM      		(AGENT_IMAGER_STATS_PROPERTY->items+1)
#define AGENT_IMAGER_STATS_FRAME_ITEM      		(AGENT_IMAGER_STATS_PROPERTY->items+2)
#define AGENT_IMAGER_STATS_FRAMES_ITEM      	(AGENT_IMAGER_STATS_PROPERTY->items+3)
#define AGENT_IMAGER_STATS_BATCH_INDEX_ITEM   (AGENT_IMAGER_STATS_PROPERTY->items+4)
#define AGENT_IMAGER_STATS_BATCH_ITEM      		(AGENT_IMAGER_STATS_PROPERTY->items+5)
#define AGENT_IMAGER_STATS_BATCHES_ITEM      	(AGENT_IMAGER_STATS_PROPERTY->items+6)
#define AGENT_IMAGER_STATS_PHASE_ITEM  				(AGENT_IMAGER_STATS_PROPERTY->items+7)
#define AGENT_IMAGER_STATS_DRIFT_X_ITEM      	(AGENT_IMAGER_STATS_PROPERTY->items+8)
#define AGENT_IMAGER_STATS_DRIFT_Y_ITEM      	(AGENT_IMAGER_STATS_PROPERTY->items+9)
#define AGENT_IMAGER_STATS_DITHERING_ITEM     (AGENT_IMAGER_STATS_PROPERTY->items+10)
#define AGENT_IMAGER_STATS_FOCUS_OFFSET_ITEM     		(AGENT_IMAGER_STATS_PROPERTY->items+11)
#define AGENT_IMAGER_STATS_FOCUS_POSITION_ITEM     		(AGENT_IMAGER_STATS_PROPERTY->items+12)
#define AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM     		(AGENT_IMAGER_STATS_PROPERTY->items+13)
#define AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM			(AGENT_IMAGER_STATS_PROPERTY->items+14)
#define AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM (AGENT_IMAGER_STATS_PROPERTY->items+15)
#define AGENT_IMAGER_STATS_BAHTINOV_ITEM      (AGENT_IMAGER_STATS_PROPERTY->items+16)
#define AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM      		(AGENT_IMAGER_STATS_PROPERTY->items+17)
#define AGENT_IMAGER_STATS_PEAK_ITEM      		(AGENT_IMAGER_STATS_PROPERTY->items+18)
#define AGENT_IMAGER_STATS_FWHM_ITEM      		(AGENT_IMAGER_STATS_PROPERTY->items+19)
#define AGENT_IMAGER_STATS_HFD_ITEM      			(AGENT_IMAGER_STATS_PROPERTY->items+20)

#define MAX_STAR_COUNT												50
#define AGENT_IMAGER_STARS_PROPERTY						(DEVICE_PRIVATE_DATA->agent_stars_property)
#define AGENT_IMAGER_STARS_REFRESH_ITEM  			(AGENT_IMAGER_STARS_PROPERTY->items+0)

#define AGENT_IMAGER_SELECTION_PROPERTY							(DEVICE_PRIVATE_DATA->agent_selection_property)
#define AGENT_IMAGER_SELECTION_RADIUS_ITEM  				(AGENT_IMAGER_SELECTION_PROPERTY->items+0)
#define AGENT_IMAGER_SELECTION_SUBFRAME_ITEM				(AGENT_IMAGER_SELECTION_PROPERTY->items+1)
#define AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM		(AGENT_IMAGER_SELECTION_PROPERTY->items+2)
#define AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM			(AGENT_IMAGER_SELECTION_PROPERTY->items+3)
#define AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM		(AGENT_IMAGER_SELECTION_PROPERTY->items+4)
#define AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM	(AGENT_IMAGER_SELECTION_PROPERTY->items+5)
#define AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM		(AGENT_IMAGER_SELECTION_PROPERTY->items+6)
#define AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM			(AGENT_IMAGER_SELECTION_PROPERTY->items+7)
#define AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM		(AGENT_IMAGER_SELECTION_PROPERTY->items+8)
#define AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM	(AGENT_IMAGER_SELECTION_PROPERTY->items+9)
#define AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM 			(AGENT_IMAGER_SELECTION_PROPERTY->items+10)
#define AGENT_IMAGER_SELECTION_X_ITEM  							(AGENT_IMAGER_SELECTION_PROPERTY->items+11)
#define AGENT_IMAGER_SELECTION_Y_ITEM  							(AGENT_IMAGER_SELECTION_PROPERTY->items+12)

#define AGENT_IMAGER_SPIKES_PROPERTY					(DEVICE_PRIVATE_DATA->agent_spikes_property)
#define AGENT_IMAGER_SPIKE_1_RHO_ITEM  				(AGENT_IMAGER_SPIKES_PROPERTY->items+0)
#define AGENT_IMAGER_SPIKE_1_THETA_ITEM  			(AGENT_IMAGER_SPIKES_PROPERTY->items+1)
#define AGENT_IMAGER_SPIKE_2_RHO_ITEM  				(AGENT_IMAGER_SPIKES_PROPERTY->items+2)
#define AGENT_IMAGER_SPIKE_2_THETA_ITEM  			(AGENT_IMAGER_SPIKES_PROPERTY->items+3)
#define AGENT_IMAGER_SPIKE_3_RHO_ITEM  				(AGENT_IMAGER_SPIKES_PROPERTY->items+4)
#define AGENT_IMAGER_SPIKE_3_THETA_ITEM  			(AGENT_IMAGER_SPIKES_PROPERTY->items+5)

#define AGENT_IMAGER_BREAKPOINT_PROPERTY						(DEVICE_PRIVATE_DATA->agent_breakpoint_property)
#define AGENT_IMAGER_BREAKPOINT_PRE_BATCH_ITEM			(AGENT_IMAGER_BREAKPOINT_PROPERTY->items+0)
#define AGENT_IMAGER_BREAKPOINT_PRE_CAPTURE_ITEM		(AGENT_IMAGER_BREAKPOINT_PROPERTY->items+1)
#define AGENT_IMAGER_BREAKPOINT_POST_CAPTURE_ITEM		(AGENT_IMAGER_BREAKPOINT_PROPERTY->items+2)
#define AGENT_IMAGER_BREAKPOINT_PRE_DELAY_ITEM			(AGENT_IMAGER_BREAKPOINT_PROPERTY->items+3)
#define AGENT_IMAGER_BREAKPOINT_POST_DELAY_ITEM			(AGENT_IMAGER_BREAKPOINT_PROPERTY->items+4)
#define AGENT_IMAGER_BREAKPOINT_POST_BATCH_ITEM			(AGENT_IMAGER_BREAKPOINT_PROPERTY->items+5)

#define AGENT_IMAGER_RESUME_CONDITION_PROPERTY			(DEVICE_PRIVATE_DATA->agent_resume_condition_property)
#define AGENT_IMAGER_RESUME_CONDITION_TRIGGER_ITEM	(AGENT_IMAGER_RESUME_CONDITION_PROPERTY->items+0)
#define AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM	(AGENT_IMAGER_RESUME_CONDITION_PROPERTY->items+1)

#define AGENT_IMAGER_BARRIER_STATE_PROPERTY					(DEVICE_PRIVATE_DATA->agent_barrier_property)

#define SEQUENCE_SIZE					16
#define MAX_SEQUENCE_SIZE				128

#define BUSY_TIMEOUT 5
#define AF_MOVE_LIMIT_HFD 20
#define AF_MOVE_LIMIT_RMS 40
#define AF_MOVE_LIMIT_UCURVE 10

#define MAX_UCURVE_SAMPLES 24
#define UCURVE_ORDER 4

#define DIGEST_CONVERGE_ITERATIONS 3

#define GRID	32

#define MAX_BAHTINOV_FRAME_SIZE 500
#define BAHTINOV_LEARN_CONFIDENCE 1.5

#define TO_MB(x) ((x) / (1024.0 * 1024.0))

#define MAX(X, Y) (((X) > (Y)) ? (X) : (Y))

typedef struct {
	indigo_property *agent_imager_batch_property;
	indigo_property *agent_imager_focus_property;
	indigo_property *agent_imager_focus_failure_property;
	indigo_property *agent_imager_focus_estimator_property;
	indigo_property *agent_imager_download_file_property;
	indigo_property *agent_imager_download_files_property;
	indigo_property *agent_imager_download_image_property;
	indigo_property *agent_imager_delete_file_property;
	indigo_property *agent_imager_disk_usage_property;
	indigo_property *agent_imager_capture_property;
	indigo_property *agent_start_process_property;
	indigo_property *agent_pause_process_property;
	indigo_property *agent_abort_process_property;
	indigo_property *agent_process_features_property;
	indigo_property *agent_wheel_filter_property;
	indigo_property *agent_focuser_control_property;
	indigo_property *agent_stars_property;
	indigo_property *agent_selection_property;
	indigo_property *agent_spikes_property;
	indigo_property *agent_stats_property;
	indigo_property *agent_sequence_size;
	indigo_property *agent_sequence;
	indigo_property *agent_sequence_state;
	indigo_property *agent_breakpoint_property;
	indigo_property *agent_resume_condition_property;
	indigo_property *agent_barrier_property;
	pthread_mutex_t disk_usage_mutex;
	double filter_offsets[FILTER_SLOT_COUNT];
	int current_filter_index;
	int requested_filter_index;
	double remaining_exposure_time;
	indigo_property_state exposure_state;
	double remaining_streaming_count;
	indigo_property_state streaming_state;
	int bin_x, bin_y;
	double frame[4];
	double saved_frame[4];
	double saved_include_region[4], saved_exclude_region[4];
	double saved_selection_x, saved_selection_y;
	bool autosubframing;
	bool light_frame;
	indigo_property_state steps_state;
	char current_folder[INDIGO_VALUE_SIZE];
	char **download_paths; // full path of AGENT_IMAGER_DOWNLOAD_FILES item i + 1
	int download_paths_size;
	void *image_buffer;
	size_t image_buffer_size;
	double focuser_position;
	double focuser_temperature;
	bool focuser_temperature_compensation;
	double saved_backlash;
	int ucurve_samples_number;
	indigo_star_detection stars[MAX_STAR_COUNT];
	indigo_frame_digest reference;
	double drift_x, drift_y;
	void *last_image;
	long last_image_size;
	char last_image_url[INDIGO_VALUE_SIZE];
	pthread_mutex_t last_image_mutex;
	int last_width;
	int last_height;
	pthread_mutex_t mutex;
	double focus_exposure;
	bool dithering_started, dithering_finished, guiding;
	bool frame_saturated;
	bool focuser_has_backlash;
	bool restore_initial_position;
	bool use_hfd_estimator;
	bool use_rms_estimator;
	bool use_bahtinov_estimator;
	double bahtinov_mask_angle[2];
	bool use_ucurve_focusing;
	bool use_iterative_focusing;
	bool use_aux_1;
	bool capture_aborted;
	pthread_mutex_t barrier_mutex;
	bool barrier_released[INDIGO_FILTER_MAX_DEVICES];
	unsigned int dither_num;
	indigo_property_state related_solver_process_state;
	indigo_property_state related_guider_process_state;
	double solver_goto_ra;
	double solver_goto_dec;
	double time_to_transit;
	int display_coordinates_state;
	bool has_camera;
	bool restoring;
	bool instances_restoring;
} imager_agent_private_data;

// -------------------------------------------------------------------------------- INDIGO agent common code

static bool get_disk_usage(const char* path, double* total_mb, double* free_mb, double* used_mb) {
	if (!path || !total_mb || !free_mb || !used_mb) {
		return false;
	}

#ifdef INDIGO_WINDOWS
	ULARGE_INTEGER total, free;

	char normalized_path[MAX_PATH];
	strncpy(normalized_path, path, MAX_PATH - 1);
	normalized_path[MAX_PATH - 1] = '\0';

	// Ensure path ends with backslash
	size_t len = strlen(normalized_path);
	if (len > 0 && normalized_path[len - 1] != '\\' && normalized_path[len - 1] != '/') {
		if (len < MAX_PATH - 1) {
			normalized_path[len] = '\\';
			normalized_path[len + 1] = '\0';
		}
	}

	if (GetDiskFreeSpaceExA(normalized_path, &free, &total, NULL)) {
		*total_mb = TO_MB(total.QuadPart);
		*free_mb = TO_MB(free.QuadPart);
		*used_mb = TO_MB(total.QuadPart - free.QuadPart);
		return true;
	}

	DWORD error = GetLastError();
	switch (error) {
	case ERROR_PATH_NOT_FOUND:
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "GetDiskFreeSpaceExA() failed for '%s': Path not found (error %d)", path, error);
		break;
	case ERROR_INVALID_NAME:
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "GetDiskFreeSpaceExA() failed for '%s': Invalid name (error %d)", path, error);
		break;
	case ERROR_NOT_READY:
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "GetDiskFreeSpaceExA() failed for '%s': Device not ready (error %d)", path, error);
		break;
	case ERROR_ACCESS_DENIED:
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "GetDiskFreeSpaceExA() failed for '%s': Access denied (error %d)", path, error);
		break;
	default:
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "GetDiskFreeSpaceExA() failed for '%s': Error %d", path, error);
		break;
	}
	return false;
#else
	struct statvfs vfs;
	if (statvfs(path, &vfs) == 0) {
		unsigned long long block_size = vfs.f_frsize ? vfs.f_frsize : vfs.f_bsize;
		unsigned long long total_bytes = (unsigned long long)vfs.f_blocks * block_size;
		unsigned long long free_bytes = (unsigned long long)vfs.f_bavail * block_size;
		unsigned long long used_bytes = total_bytes - ((unsigned long long)vfs.f_bfree * block_size);

		*total_mb = TO_MB(total_bytes);
		*free_mb = TO_MB(free_bytes);
		*used_mb = TO_MB(used_bytes);
		return true;
	}

	if (errno != ENOENT) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "statvfs() failed for '%s': %s", path, strerror(errno));
	} else {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "statvfs() failed for '%s': Path not found", path);
	}
	return false;
#endif
}

// The output folder is created only on the first exposure, so it may not exist yet.
// Walk the path up to the nearest existing ancestor and query that - it lives on the
// same volume/drive where the folder will be created.
static bool get_disk_usage_for_volume(const char* path, double* total_mb, double* free_mb, double* used_mb) {
	if (!path) {
		return false;
	}

	char probe[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(probe, path);

	// Drop a trailing separator so the first truncation removes the folder name.
	size_t len = strlen(probe);
	while (len > 1 && (probe[len - 1] == '/' || probe[len - 1] == '\\')) {
		probe[--len] = '\0';
	}

	while (true) {
		if (get_disk_usage(probe, total_mb, free_mb, used_mb)) {
			return true;
		}

		char *sep = strrchr(probe, '/');
#ifdef INDIGO_WINDOWS
		// On Windows '/' is also a valid separator, so take whichever is rightmost.
		char *bsep = strrchr(probe, '\\');
		if (sep == NULL || (bsep != NULL && bsep > sep)) {
			sep = bsep;
		}
#endif
		if (sep == NULL) {
			// Relative path with no separators left - try the current directory once.
			return get_disk_usage(".", total_mb, free_mb, used_mb);
		}
		if (sep == probe) {
			// Reached the root ("/"); query it once and stop.
			probe[1] = '\0';
			return get_disk_usage(probe, total_mb, free_mb, used_mb);
		}
		*sep = '\0';
	}
}

static void update_disk_usage(indigo_device *device) {
	double total_mb, free_mb, used_mb;

	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->disk_usage_mutex);
	const char *path = DEVICE_PRIVATE_DATA->current_folder;
	if (path == NULL || strlen(path) == 0) {
		AGENT_IMAGER_DISK_USAGE_TOTAL_ITEM->number.value = 0;
		AGENT_IMAGER_DISK_USAGE_USED_ITEM->number.value = 0;
		AGENT_IMAGER_DISK_USAGE_FREE_ITEM->number.value = 0;

		AGENT_IMAGER_DISK_USAGE_PROPERTY->state = INDIGO_IDLE_STATE;
	} else if (get_disk_usage_for_volume(path, &total_mb, &free_mb, &used_mb)) {
		AGENT_IMAGER_DISK_USAGE_TOTAL_ITEM->number.value = round(total_mb * 10.0) / 10.0;
		AGENT_IMAGER_DISK_USAGE_USED_ITEM->number.value = round(used_mb * 10.0) / 10.0;
		AGENT_IMAGER_DISK_USAGE_FREE_ITEM->number.value = round(free_mb * 10.0) / 10.0;
		double used_percentage = (total_mb > 0) ? (used_mb / total_mb) * 100.0 : 0.0;
		if (used_percentage > 95.0) {
			AGENT_IMAGER_DISK_USAGE_PROPERTY->state = INDIGO_ALERT_STATE;
		} else if (used_percentage > 85.0) {
			AGENT_IMAGER_DISK_USAGE_PROPERTY->state = INDIGO_BUSY_STATE;
		} else {
			AGENT_IMAGER_DISK_USAGE_PROPERTY->state = INDIGO_OK_STATE;
		}
	} else {
		AGENT_IMAGER_DISK_USAGE_TOTAL_ITEM->number.value = 0;
		AGENT_IMAGER_DISK_USAGE_USED_ITEM->number.value = 0;
		AGENT_IMAGER_DISK_USAGE_FREE_ITEM->number.value = 0;
		AGENT_IMAGER_DISK_USAGE_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->disk_usage_mutex);
	indigo_update_property(device, AGENT_IMAGER_DISK_USAGE_PROPERTY, NULL);
}

static void disk_usage_timer_callback(indigo_device *device) {
	if (!device || !DEVICE_PRIVATE_DATA) {
		return;
	}
	update_disk_usage(device);
	indigo_execute_handler_in(device, 30, disk_usage_timer_callback);
}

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
		indigo_save_property(device, NULL, AGENT_IMAGER_BATCH_PROPERTY);
		indigo_save_property(device, NULL, AGENT_IMAGER_FOCUS_PROPERTY);
		indigo_save_property(device, NULL, AGENT_IMAGER_FOCUS_FAILURE_PROPERTY);
		indigo_save_property(device, NULL, AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY);
		indigo_save_property(device, NULL, ADDITIONAL_INSTANCES_PROPERTY);
		indigo_save_property(device, NULL, AGENT_PROCESS_FEATURES_PROPERTY);
		char *selection_property_items[] = { AGENT_IMAGER_SELECTION_RADIUS_ITEM_NAME, AGENT_IMAGER_SELECTION_SUBFRAME_ITEM_NAME, AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM_NAME };
		indigo_save_property_items(device, NULL, AGENT_IMAGER_SELECTION_PROPERTY, 3, (const char **)selection_property_items);
		bool saved = DEVICE_CONTEXT->property_save_file_handle != NULL;
		if (saved) {
			indigo_uni_close(&DEVICE_CONTEXT->property_save_file_handle);
		}
		// CONFIG is published without the agent mutex: publishing takes the bus mutex, and the change and snoop handlers take the
		// agent mutex with the bus mutex held, so holding both here in the opposite order could deadlock.
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		// With a saved file LOAD and REMOVE apply, a later CONFIG.LOAD reads the file only with them.
		if (saved && CONFIG_PROPERTY->count != 3) {
			indigo_delete_property(device, CONFIG_PROPERTY, NULL);
			CONFIG_PROPERTY->count = 3;
			indigo_define_property(device, CONFIG_PROPERTY, NULL);
		}
		// A running configuration load keeps CONFIG BUSY until it ends.
		if (CONFIG_PROPERTY->state != INDIGO_BUSY_STATE) {
			CONFIG_PROPERTY->state = saved ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
			CONFIG_SAVE_ITEM->sw.value = false;
			indigo_update_property(device, CONFIG_PROPERTY, NULL);
		}
		return true;
	}
	return false;
}

static bool validate_related_agent(indigo_device *device, indigo_property *info_property, int mask) {
	if (!strncmp(info_property->device, "Imager Agent", 12)) {
		return true;
	}
	if (!strncmp(info_property->device, "Auxiliary Agent", 15)) {
		return true;
	}
	if (!strncmp(info_property->device, "Mount Agent", 11)) {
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

static void clear_stats(indigo_device *device) {
	AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_DELAY_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FRAMES_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FRAME_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FWHM_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_PEAK_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_DRIFT_X_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_DRIFT_Y_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_BAHTINOV_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value = 100;
	for (int i = 0; i < INDIGO_MAX_MULTISTAR_COUNT; i++) {
		AGENT_IMAGER_STATS_HFD_ITEM[i].number.value = 0;
	}
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
}

static void set_headers(indigo_device *device) {
	if (INDIGO_FILTER_WHEEL_SELECTED) {
		for (int i = 0; i < AGENT_WHEEL_FILTER_PROPERTY->count; i++) {
			indigo_item *item = AGENT_WHEEL_FILTER_PROPERTY->items + i;
			if (item->sw.value) {
				indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FILTER", "'%s'", item->label);
				break;
			}
		}
	} else {
		indigo_remove_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FILTER");
	}
	if (INDIGO_FILTER_FOCUSER_SELECTED) {
		if (isnan(DEVICE_PRIVATE_DATA->focuser_position)) {
			indigo_remove_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FOCUSPOS");
		} else {
			if (DEVICE_PRIVATE_DATA->focuser_position - rint(DEVICE_PRIVATE_DATA->focuser_position) < 0.00001) {
				indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FOCUSPOS", "%d", (int)DEVICE_PRIVATE_DATA->focuser_position);
			} else {
				indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FOCUSPOS", "%.5f", DEVICE_PRIVATE_DATA->focuser_position);
			}
		}
		if (isnan(DEVICE_PRIVATE_DATA->focuser_temperature)) {
			indigo_remove_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FOCTEMP");
		} else {
			indigo_set_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FOCTEMP", "%.1f", DEVICE_PRIVATE_DATA->focuser_temperature);
		}
	} else {
		indigo_remove_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FOCUSPOS");
		indigo_remove_fits_header(FILTER_DEVICE_CONTEXT->client, device->name, "FOCTEMP");
	}
}

// wait while the process is paused; abort must break the wait, otherwise a paused
// process can not be canceled, e.g. by indigo_cancel_all_timers() on detach

static void wait_for_resume(indigo_device *device) {
	while (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
		indigo_usleep(200000);
	}
}

static bool capture_frame(indigo_device *device) {
	indigo_property_state state = INDIGO_ALERT_STATE;
	DEVICE_PRIVATE_DATA->frame_saturated = false;
	if (DEVICE_PRIVATE_DATA->last_image) {
		free (DEVICE_PRIVATE_DATA->last_image);
		DEVICE_PRIVATE_DATA->last_image = NULL;
		DEVICE_PRIVATE_DATA->last_image_size = 0;
	}
	for (int exposure_attempt = 0; exposure_attempt < 3; exposure_attempt++) {
		wait_for_resume(device);
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			return false;
		}
		if (DEVICE_PRIVATE_DATA->use_aux_1) {
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, 0);
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, "AUX_1_" CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, AGENT_IMAGER_BATCH_EXPOSURE_ITEM->number.target);
		} else {
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, AGENT_IMAGER_BATCH_EXPOSURE_ITEM->number.target);
		}
		for (int i = 0; i < BUSY_TIMEOUT * 1000 && (state = DEVICE_PRIVATE_DATA->exposure_state) != INDIGO_BUSY_STATE && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && AGENT_PAUSE_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE; i++)
			indigo_usleep(1000);
		if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			wait_for_resume(device);
			if (AGENT_PAUSE_PROCESS_ITEM->sw.value) {
				exposure_attempt--;
				continue;
			}
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			return false;
		}
		if (state != INDIGO_BUSY_STATE) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE didn't become busy in %d second(s)", BUSY_TIMEOUT);
			indigo_sleep(1);
			continue;
		}
		double remaining_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
		AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = remaining_exposure_time;
		indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		while ((state = DEVICE_PRIVATE_DATA->exposure_state) == INDIGO_BUSY_STATE) {
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				return false;
			}
			if (remaining_exposure_time != DEVICE_PRIVATE_DATA->remaining_exposure_time) {
				AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = remaining_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
				indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
			}
			if (remaining_exposure_time > 1) {
				indigo_usleep(200000);
			} else {
				indigo_usleep(10000);
			}
		}
		if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			wait_for_resume(device);
			if (AGENT_PAUSE_PROCESS_ITEM->sw.value) {
				exposure_attempt--;
				continue;
			}
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			return false;
		}
		if (state != INDIGO_OK_STATE) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE_PROPERTY didn't become OK");
			indigo_sleep(1);
			continue;
		}
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->last_image_mutex);
		if (DEVICE_PRIVATE_DATA->last_image == NULL) {
			if (!indigo_download_blob(DEVICE_PRIVATE_DATA->last_image_url, &DEVICE_PRIVATE_DATA->last_image, &DEVICE_PRIVATE_DATA->last_image_size, NULL)) {
				indigo_send_message(device, ALERT_PROPERTY, "Image download failed");
				pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
				return false;
			}
		}
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
		if (!indigo_validate_raw_image(DEVICE_PRIVATE_DATA->last_image, DEVICE_PRIVATE_DATA->last_image_size)) {
			indigo_send_message(device, ALERT_PROPERTY, "Invalid or incomplete RAW image");
			return false;
		}
		indigo_raw_header *header = (indigo_raw_header *)(DEVICE_PRIVATE_DATA->last_image);
		DEVICE_PRIVATE_DATA->last_width = header->width;
		DEVICE_PRIVATE_DATA->last_height = header->height;
		/* This is potentially bayered image, if so we need to equalize the channels */
		if (indigo_is_bayered_image(header, DEVICE_PRIVATE_DATA->last_image_size)) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Bayered image detected, equalizing channels");
			indigo_equalize_bayer_channels(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height);
		}
		return true;
	}
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "Exposure failed");
	return false;
}

/* A single frame capture ends on an aborted process and on an exposure aborted through the agent, which it
   would otherwise take for a failed one and repeat */
static bool capture_aborted(indigo_device *device) {
	return AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE || DEVICE_PRIVATE_DATA->capture_aborted;
}

static bool capture_plain_frame(indigo_device *device) {
	indigo_property_state state = INDIGO_ALERT_STATE;
	if (DEVICE_PRIVATE_DATA->last_image) {
		free (DEVICE_PRIVATE_DATA->last_image);
		DEVICE_PRIVATE_DATA->last_image = NULL;
		DEVICE_PRIVATE_DATA->last_image_size = 0;
	}
	for (int exposure_attempt = 0; exposure_attempt < 3; exposure_attempt++) {
		if (capture_aborted(device)) {
			return false;
		}
		if (DEVICE_PRIVATE_DATA->use_aux_1) {
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, 0);
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, "AUX_1_" CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, AGENT_IMAGER_CAPTURE_ITEM->number.target);
		} else {
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, AGENT_IMAGER_CAPTURE_ITEM->number.target);
		}
		for (int i = 0; i < BUSY_TIMEOUT * 1000 && (state = DEVICE_PRIVATE_DATA->exposure_state) != INDIGO_BUSY_STATE && !capture_aborted(device); i++)
			indigo_usleep(1000);
		if (capture_aborted(device)) {
			return false;
		}
		if (state != INDIGO_BUSY_STATE) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE didn't become busy in %d second(s)", BUSY_TIMEOUT);
			indigo_sleep(1);
			continue;
		}
		double remaining_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
		AGENT_IMAGER_CAPTURE_ITEM->number.value = remaining_exposure_time;
		indigo_update_property(device, AGENT_IMAGER_CAPTURE_PROPERTY, NULL);
		while ((state = DEVICE_PRIVATE_DATA->exposure_state) == INDIGO_BUSY_STATE) {
			if (capture_aborted(device)) {
				return false;
			}
			if (remaining_exposure_time != DEVICE_PRIVATE_DATA->remaining_exposure_time) {
				AGENT_IMAGER_CAPTURE_ITEM->number.value = remaining_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
				indigo_update_property(device, AGENT_IMAGER_CAPTURE_PROPERTY, NULL);
			}
			if (remaining_exposure_time > 1) {
				indigo_usleep(200000);
			} else {
				indigo_usleep(10000);
			}
		}
		if (capture_aborted(device)) {
			return false;
		}
		if (state != INDIGO_OK_STATE) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE_PROPERTY didn't become OK");
			indigo_sleep(1);
			continue;
		}
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->last_image_mutex);
		if (DEVICE_PRIVATE_DATA->last_image == NULL) {
			if (!indigo_download_blob(DEVICE_PRIVATE_DATA->last_image_url, &DEVICE_PRIVATE_DATA->last_image, &DEVICE_PRIVATE_DATA->last_image_size, NULL)) {
				indigo_send_message(device, ALERT_PROPERTY, "Image download failed");
				pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
				return false;
			}
		}
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
		indigo_raw_header *header = (indigo_raw_header *)(DEVICE_PRIVATE_DATA->last_image);
		DEVICE_PRIVATE_DATA->last_width = header->width;
		DEVICE_PRIVATE_DATA->last_height = header->height;
		if (header == NULL || (header->signature != INDIGO_RAW_MONO8 && header->signature != INDIGO_RAW_MONO16 && header->signature != INDIGO_RAW_RGB24 && header->signature != INDIGO_RAW_RGB48)) {
			indigo_send_message(device, ALERT_PROPERTY, "RAW image not received");
			return false;
		}
		/* This is potentially bayered image, if so we need to equalize the channels */
		if (indigo_is_bayered_image(header, DEVICE_PRIVATE_DATA->last_image_size)) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Bayered image detected, equalizing channels");
			indigo_equalize_bayer_channels(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height);
		}
		return true;
	}
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "Exposure failed");
	return false;
}



static bool find_stars(indigo_device *device) {
	int star_count;
	indigo_raw_header *header = (indigo_raw_header *)(DEVICE_PRIVATE_DATA->last_image);
	indigo_delete_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
	indigo_find_stars_precise_clipped(header->signature, (char *)header + sizeof(indigo_raw_header), (int)AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value, header->width, header->height, MAX_STAR_COUNT, (int)AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value, (int)AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value, (int)AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value, (int)AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value, (int)AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value, (int)AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value, (int)AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value, (int)AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value, (indigo_star_detection *)&DEVICE_PRIVATE_DATA->stars, &star_count);
	AGENT_IMAGER_STARS_PROPERTY->count = star_count + 1;
	for (int i = 0; i < star_count; i++) {
		char name[8];
		char label[INDIGO_NAME_SIZE];
		snprintf(name, sizeof(name), "%d", i);
		snprintf(label, sizeof(label), "[%d, %d]", (int)DEVICE_PRIVATE_DATA->stars[i].x, (int)DEVICE_PRIVATE_DATA->stars[i].y);
		indigo_init_switch_item(AGENT_IMAGER_STARS_PROPERTY->items + i + 1, name, label, false);
	}
	AGENT_IMAGER_STARS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_define_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
	if (star_count == 0) {
		indigo_send_message(device, ALERT_PROPERTY, "No stars detected");
		return false;
	}
	return true;
}

static bool select_stars(indigo_device *device) {
	int star_count = 0;
	for (int i = 0; i < AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
		indigo_item *item_x = AGENT_IMAGER_SELECTION_X_ITEM + 2 * i;
		indigo_item *item_y = AGENT_IMAGER_SELECTION_Y_ITEM + 2 * i;
		if (i == AGENT_IMAGER_STARS_PROPERTY->count - 1) {
			if (DEVICE_PRIVATE_DATA->use_ucurve_focusing) {
				indigo_send_message(device, BUSY_PROPERTY, "Only %d suitable stars found (%d requested).", star_count, (int)AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value);
			}
			break;
		}
		item_x->number.target = item_x->number.value = DEVICE_PRIVATE_DATA->stars[i].x;
		item_y->number.target = item_y->number.value = DEVICE_PRIVATE_DATA->stars[i].y;
		star_count++;
	}
	/* In case the number of the stars found is less than AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM
	 set remaining selections to 0. Otherwise we will have leftover "ghost" stars from the
	 previous search.
	 */
	for (int i = star_count; i < AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
		indigo_item *item_x = AGENT_IMAGER_SELECTION_X_ITEM + 2 * i;
		indigo_item *item_y = AGENT_IMAGER_SELECTION_Y_ITEM + 2 * i;
		item_x->number.target = item_x->number.value = 0;
		item_y->number.target = item_y->number.value = 0;
	}
	indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
	return star_count > 0;
}

static bool check_selection(indigo_device *device) {
	for (int i = 0; i < AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
		if ((AGENT_IMAGER_SELECTION_X_ITEM + 2 * i)->number.value != 0 && (AGENT_IMAGER_SELECTION_Y_ITEM + 2 * i)->number.value != 0) {
			return true;
		}
	}
	bool result;
	if ((result = capture_frame(device)) && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
		AGENT_IMAGER_STARS_PROPERTY->count = 1;
		result = find_stars(device);
	}
	if (result && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
		result = select_stars(device);
	}
	return result;
}

static void clear_selection(indigo_device *device) {
	if (AGENT_IMAGER_STARS_PROPERTY->count > 1) {
		indigo_delete_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
		AGENT_IMAGER_STARS_PROPERTY->count = 1;
		indigo_define_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
	}
	indigo_update_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
	for (int i = (int)(AGENT_IMAGER_SELECTION_X_ITEM - AGENT_IMAGER_SELECTION_PROPERTY->items); i < AGENT_IMAGER_SELECTION_PROPERTY->count; i++) {
		indigo_item *item = AGENT_IMAGER_SELECTION_PROPERTY->items + i;
		item->number.value = item->number.target = 0;
	}
	indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
}

static bool select_subframe(indigo_device *device) {
	int selection_x = (int)AGENT_IMAGER_SELECTION_X_ITEM->number.value;
	int selection_y = (int)AGENT_IMAGER_SELECTION_Y_ITEM->number.value;
	if (selection_x == 0 || selection_y == 0) {
		indigo_send_message(device, BUSY_PROPERTY, "Failed to select subframe.");
		return false;
	}
	if (AGENT_IMAGER_SELECTION_SUBFRAME_ITEM->number.value && DEVICE_PRIVATE_DATA->saved_frame[2] == 0 && DEVICE_PRIVATE_DATA->saved_frame[3] == 0) {
		DEVICE_PRIVATE_DATA->autosubframing = true;
		DEVICE_PRIVATE_DATA->saved_selection_x = selection_x;
		DEVICE_PRIVATE_DATA->saved_selection_y = selection_y;
		memcpy(DEVICE_PRIVATE_DATA->saved_frame, DEVICE_PRIVATE_DATA->frame, 4 * sizeof(double));
		int bin_x = DEVICE_PRIVATE_DATA->bin_x;
		int bin_y = DEVICE_PRIVATE_DATA->bin_y;
		selection_x += (int)(DEVICE_PRIVATE_DATA->frame[0] / bin_x); // left
		selection_y += (int)(DEVICE_PRIVATE_DATA->frame[1] / bin_y); // top
		int window_size = (int)(AGENT_IMAGER_SELECTION_SUBFRAME_ITEM->number.value * AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value);
		if (window_size < GRID) {
			window_size = GRID;
		}
		int frame_left = (int)(rint((selection_x - window_size) / (double)GRID) * GRID);
		int frame_top = (int)(rint((selection_y - window_size) / (double)GRID) * GRID);
		if (selection_x - frame_left < AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value) {
			frame_left -= GRID;
		}
		if (selection_y - frame_top < AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value) {
			frame_top -= GRID;
		}
		int frame_width = (2 * window_size / GRID + 1) * GRID;
		int frame_height = (2 * window_size / GRID + 1) * GRID;
		AGENT_IMAGER_SELECTION_X_ITEM->number.value = selection_x -= frame_left;
		AGENT_IMAGER_SELECTION_Y_ITEM->number.value = selection_y -= frame_top;
		DEVICE_PRIVATE_DATA->saved_include_region[0] = AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_include_region[1] = AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_include_region[2] = AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_include_region[3] = AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_exclude_region[0] = AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_exclude_region[1] = AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_exclude_region[2] = AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_exclude_region[3] = AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value;
		AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = 0;
		indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
		if (frame_width - selection_x < AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value) {
			frame_width += GRID;
		}
		if (frame_height - selection_y < AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value) {
			frame_height += GRID;
		}
		static const char *names[] = { CCD_FRAME_LEFT_ITEM_NAME, CCD_FRAME_TOP_ITEM_NAME, CCD_FRAME_WIDTH_ITEM_NAME, CCD_FRAME_HEIGHT_ITEM_NAME };
		double values[] = { frame_left * bin_x, frame_top * bin_y,  frame_width * bin_x, frame_height * bin_y };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, CCD_FRAME_PROPERTY_NAME, 4, (const char **)names, values);
		return true;
	}
	return false;
}

static void restore_subframe(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->autosubframing) {
		static const char *names[] = { CCD_FRAME_LEFT_ITEM_NAME, CCD_FRAME_TOP_ITEM_NAME, CCD_FRAME_WIDTH_ITEM_NAME, CCD_FRAME_HEIGHT_ITEM_NAME };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, CCD_FRAME_PROPERTY_NAME, 4, (const char **)names, DEVICE_PRIVATE_DATA->saved_frame);
		memset(DEVICE_PRIVATE_DATA->saved_frame, 0, 4 * sizeof(double));
		AGENT_IMAGER_SELECTION_X_ITEM->number.target = AGENT_IMAGER_SELECTION_X_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_selection_x;
		AGENT_IMAGER_SELECTION_Y_ITEM->number.target = AGENT_IMAGER_SELECTION_Y_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_selection_y;
		AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_include_region[0];
		AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_include_region[1];
		AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_include_region[2];
		AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_include_region[3];
		AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_exclude_region[0];
		AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_exclude_region[1];
		AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_exclude_region[2];
		AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_exclude_region[3];
		indigo_property_state state = AGENT_ABORT_PROCESS_PROPERTY->state;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		/* capture_frame() should be here in order to have the correct frame and correct selection */
		indigo_sleep(0.5);
		capture_frame(device);
		AGENT_ABORT_PROCESS_PROPERTY->state = state;
		indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
		DEVICE_PRIVATE_DATA->saved_selection_x = 0;
		DEVICE_PRIVATE_DATA->saved_selection_y = 0;
		DEVICE_PRIVATE_DATA->autosubframing = false;
	}
}

// Bahtinov focus error with the configured mask angle, the learned mask angle or a free angle search. A confident free search
// result (re)defines the learned angle, so a changed mask is picked up when the learned angle stops matching.
static double bahtinov_focus_error(indigo_device *device, indigo_raw_header *header) {
	void *data = (char *)header + sizeof(indigo_raw_header);
	double configured[2] = { -AGENT_IMAGER_FOCUS_BAHTINOV_ANGLE_ITEM->number.value, AGENT_IMAGER_FOCUS_BAHTINOV_ANGLE_ITEM->number.value };
	double *learned = DEVICE_PRIVATE_DATA->bahtinov_mask_angle;
	double *mask_angle = configured[1] > 0 ? configured : (learned[1] > 0 ? learned : NULL);
	indigo_bahtinov_result result;
	bool found = mask_angle != NULL && indigo_bahtinov_analyze(header->signature, data, header->width, header->height, mask_angle, &result);
	if (!found && configured[1] <= 0) {
		found = indigo_bahtinov_analyze(header->signature, data, header->width, header->height, NULL, &result);
		if (found && mask_angle != NULL && result.confidence < BAHTINOV_LEARN_CONFIDENCE) {
			found = false;
		}
		if (found && result.confidence >= BAHTINOV_LEARN_CONFIDENCE && (fabs(result.angle[0] - learned[0]) > 0.5 || fabs(result.angle[1] - learned[1]) > 0.5)) {
			learned[0] = result.angle[0];
			learned[1] = result.angle[1];
			indigo_send_message(device, BUSY_PROPERTY, "Bahtinov mask angle detected: %.2f° / %.2f°", learned[0], learned[1]);
		}
	}
	AGENT_IMAGER_SPIKE_1_RHO_ITEM->number.value = found ? result.rho[0] : 0;
	AGENT_IMAGER_SPIKE_1_THETA_ITEM->number.value = found ? result.theta[0] : 0;
	AGENT_IMAGER_SPIKE_2_RHO_ITEM->number.value = found ? result.rho[1] : 0;
	AGENT_IMAGER_SPIKE_2_THETA_ITEM->number.value = found ? result.theta[1] : 0;
	AGENT_IMAGER_SPIKE_3_RHO_ITEM->number.value = found ? result.rho[2] : 0;
	AGENT_IMAGER_SPIKE_3_THETA_ITEM->number.value = found ? result.theta[2] : 0;
	if (found) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Bahtinov focus error %+.3fpx, outer spikes %.2f° / %.2f°, SNR %.1f / %.1f / %.1f, confidence %.2f", result.error, result.angle[0], result.angle[1], result.snr[0], result.snr[1], result.snr[2], result.confidence);
	} else {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Bahtinov pattern not found");
	}
	return found ? fabs(result.error) : -1;
}

static bool capture_and_process_frame(indigo_device *device, uint8_t **saturation_mask) {
	if (!capture_frame(device)) {
		return false;
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		return false;
	}
	if (!AGENT_IMAGER_MACRO_MODE_FEATURE_ITEM->sw.value) {
		indigo_raw_header *header = (indigo_raw_header *)(DEVICE_PRIVATE_DATA->last_image);
		/* if frame changes, contrast changes too, so do not change AGENT_IMAGER_STATS_RMS_CONTRAST item if this frame is to restore the full frame */
		if (DEVICE_PRIVATE_DATA->use_rms_estimator) {
			if (saturation_mask) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "focus_saturation_mask = 0x%p", *saturation_mask);
				AGENT_IMAGER_STATS_FOCUS_POSITION_ITEM->number.value = DEVICE_PRIVATE_DATA->focuser_position;
				AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM->number.value = indigo_contrast(header->signature, (char *)header + sizeof(indigo_raw_header), *saturation_mask, header->width, header->height, &DEVICE_PRIVATE_DATA->frame_saturated);
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "frame contrast = %f %s", AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM->number.value, DEVICE_PRIVATE_DATA->frame_saturated ? "(saturated)" : "");
				if (DEVICE_PRIVATE_DATA->frame_saturated) {
					if (header->signature == INDIGO_RAW_MONO8 || header->signature == INDIGO_RAW_MONO16 || header->signature == INDIGO_RAW_RGB24 || header->signature == INDIGO_RAW_RGB48) {
						indigo_send_message(device, BUSY_PROPERTY, "Frame saturation detected, masking out saturated areas and resetting statistics");
						if (*saturation_mask == NULL) {
							indigo_init_saturation_mask(header->width, header->height, saturation_mask);
						}
						indigo_update_saturation_mask(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height, *saturation_mask);
						AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM->number.value = indigo_contrast(header->signature, (char *)header + sizeof(indigo_raw_header), *saturation_mask, header->width, header->height, NULL);
						AGENT_IMAGER_STATS_FRAME_ITEM->number.value = 0;
					} else {  // Colour image saturation masking is not supported yet.
						indigo_send_message(device, BUSY_PROPERTY, "Colour image saturation masking is not supported");
						DEVICE_PRIVATE_DATA->frame_saturated = false;
					}
				}
			}
		} else if (DEVICE_PRIVATE_DATA->use_hfd_estimator) {
			int count = (int)AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value;
			if (AGENT_IMAGER_STATS_FRAME_ITEM->number.value == 0) {
				indigo_delete_frame_digest(&DEVICE_PRIVATE_DATA->reference);
				DEVICE_PRIVATE_DATA->reference.centroid_x = 0;
				DEVICE_PRIVATE_DATA->reference.centroid_y = 0;
				DEVICE_PRIVATE_DATA->reference.snr = 0;
			}
			for (int i = 0; i < count; i++) {
				indigo_frame_digest reference;
				memset(&reference, 0, sizeof(reference));
				indigo_item *item_x = AGENT_IMAGER_SELECTION_X_ITEM + 2 * i;
				indigo_item *item_y = AGENT_IMAGER_SELECTION_Y_ITEM + 2 * i;
				indigo_item *item_hfd = AGENT_IMAGER_STATS_HFD_ITEM + i;
				if (item_x->number.value != 0 && item_y->number.value != 0) {
					/* It is normal indigo_selection_frame_digest_iterative() to fail during the AF process when the stars are too out of focus.
					 We can still use the previos selection to calculaate the the PSF of the stars. Even with the selection a bit off we still
					 need all PSFs calculated for the current focuser position, otherwise we will mix PSF measurements for the previous focuser
					 position and PSF measurements of the new focuser position and the focus accuracy will be compromised. This is why we do not
					 check the result here.
					 */
					indigo_selection_frame_digest_iterative(header->signature, (char *)header + sizeof(indigo_raw_header), &item_x->number.value, &item_y->number.value, (int)AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value, header->width, header->height, &reference, DIGEST_CONVERGE_ITERATIONS);
					double fwhm = 0, peak = 0;
					/* here it is the same - we need to continue even if the result is not OK. */
					indigo_selection_psf(header->signature, (char *)header + sizeof(indigo_raw_header), item_x->number.value, item_y->number.value, (int)AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value, header->width, header->height, &fwhm, &item_hfd->number.value, &peak);
					if (item_hfd->number.value > AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value * 2) {
						item_hfd->number.value = 0;
					} else if (i == 0) {
						AGENT_IMAGER_STATS_FOCUS_POSITION_ITEM->number.value = DEVICE_PRIVATE_DATA->focuser_position;
						AGENT_IMAGER_STATS_FWHM_ITEM->number.value = fwhm;
						AGENT_IMAGER_STATS_PEAK_ITEM->number.value = peak;
						if (AGENT_IMAGER_STATS_FRAME_ITEM->number.value == 0) {
							memcpy(&DEVICE_PRIVATE_DATA->reference, &reference, sizeof(reference));
						} else if (indigo_calculate_drift(&DEVICE_PRIVATE_DATA->reference, &reference, &DEVICE_PRIVATE_DATA->drift_x, &DEVICE_PRIVATE_DATA->drift_y) == INDIGO_OK) {
							AGENT_IMAGER_STATS_DRIFT_X_ITEM->number.value = round(1000 * DEVICE_PRIVATE_DATA->drift_x) / 1000;
							AGENT_IMAGER_STATS_DRIFT_Y_ITEM->number.value = round(1000 * DEVICE_PRIVATE_DATA->drift_y) / 1000;
							INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Drift %.4gpx, %.4gpx", DEVICE_PRIVATE_DATA->drift_x, DEVICE_PRIVATE_DATA->drift_y);
						}
					}
					indigo_delete_frame_digest(&reference);
				}
			}
			indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
		} else if (DEVICE_PRIVATE_DATA->use_bahtinov_estimator) {
			if (header->width <= MAX_BAHTINOV_FRAME_SIZE && header->height <= MAX_BAHTINOV_FRAME_SIZE) {
				AGENT_IMAGER_STATS_FOCUS_POSITION_ITEM->number.value = DEVICE_PRIVATE_DATA->focuser_position;
				AGENT_IMAGER_STATS_BAHTINOV_ITEM->number.value = bahtinov_focus_error(device, header);
			} else {
				AGENT_IMAGER_STATS_BAHTINOV_ITEM->number.value = -1;
			}
			indigo_update_property(device, AGENT_IMAGER_SPIKES_PROPERTY, NULL);
		}
	}
	AGENT_IMAGER_STATS_FRAME_ITEM->number.value++;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	return true;
}

static char *first_related_solver_agent(indigo_device *device) {
	static char *solver_agents[] = { "Astrometry Agent", "ASTAP Agent", "Platesolver Agent", "INDIGO Solver Agent", "Solver Agent" };
	for (int i = 0; i < (int)(sizeof(solver_agents) / sizeof(solver_agents[0])); i++) {
		char *related_agent_name = indigo_filter_first_related_agent(device, solver_agents[i]);
		if (related_agent_name) {
			return related_agent_name;
		}
	}
	return NULL;
}

static void disable_solver(indigo_device *device) {
	char *related_agent_name = first_related_solver_agent(device);
	if (related_agent_name) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_PLATESOLVER_SOLVE_IMAGES_PROPERTY_NAME, AGENT_PLATESOLVER_SOLVE_IMAGES_DISABLED_ITEM_NAME, true);
	}
}

static void allow_abort_by_mount_agent(indigo_device *device, bool state) {
	char *related_agent_name = indigo_filter_first_related_agent(device, "Mount Agent");
	if (related_agent_name) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_ABORT_RELATED_PROCESS_PROPERTY_NAME, AGENT_ABORT_IMAGER_ITEM_NAME, state);
	}
}

static inline void set_backlash_if_overshoot(indigo_device *device, double backlash) {
	if ((DEVICE_PRIVATE_DATA->focuser_has_backlash) && (AGENT_IMAGER_FOCUS_BACKLASH_OVERSHOOT_ITEM->number.value > 1)) {
		indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_BACKLASH_PROPERTY_NAME, FOCUSER_BACKLASH_ITEM_NAME, backlash);
	}
}

static bool _move_focuser(indigo_device *device, bool moving_out, double steps, bool restore_backlash) {
	if (steps == 0) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Not moving");
		return true;
	}
	indigo_property_state state = INDIGO_ALERT_STATE;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_DIRECTION_PROPERTY_NAME, moving_out ? FOCUSER_DIRECTION_MOVE_OUTWARD_ITEM_NAME : FOCUSER_DIRECTION_MOVE_INWARD_ITEM_NAME, true);
	indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_STEPS_PROPERTY_NAME, FOCUSER_STEPS_ITEM_NAME, steps);
	for (int i = 0; i < BUSY_TIMEOUT * 1000 && (state = DEVICE_PRIVATE_DATA->steps_state) != INDIGO_BUSY_STATE && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE; i++)
		indigo_usleep(1000);
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		if (restore_backlash) {
			set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		}
		return false;
	}
	if (state != INDIGO_BUSY_STATE) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "FOCUSER_STEPS_PROPERTY didn't become busy in %d second(s)", BUSY_TIMEOUT);
		if (restore_backlash) {
			set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		}
		return false;
	}
	while ((state = DEVICE_PRIVATE_DATA->steps_state) == INDIGO_BUSY_STATE) {
		indigo_usleep(200000);
	}
	if (state != INDIGO_OK_STATE) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "FOCUSER_STEPS_PROPERTY didn't become OK");
		}
		if (restore_backlash) {
			set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		}
		return false;
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		if (restore_backlash) {
			set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		}
		return false;
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Moving %s %f steps", moving_out ? "OUT" : "IN", steps);
	return true;
}

static bool move_focuser(indigo_device *device, bool moving_out, double steps) {
	return _move_focuser(device, moving_out, steps, true);
}

static bool move_focuser_with_overshoot_if_needed(indigo_device *device, bool move_out, double steps, double approx_backlash, bool apply_backlash) {
	double backlash_overshoot = AGENT_IMAGER_FOCUS_BACKLASH_OVERSHOOT_ITEM->number.value;
	double steps_todo;

	if (apply_backlash && (!DEVICE_PRIVATE_DATA->focuser_has_backlash || backlash_overshoot > 1.0)) {
		steps_todo = steps + approx_backlash * backlash_overshoot;
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Moving %s %d steps (%d base + %d approx_backlash * %.2f overshoot)", move_out ? "OUT":"IN", (int)steps_todo, (int)steps, (int)approx_backlash, backlash_overshoot);
		if (!move_focuser(device, move_out, steps_todo)) {
			return false;
		}
		if (approx_backlash > 0 && backlash_overshoot > 1) {
			steps_todo = approx_backlash * backlash_overshoot;
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Overshot by %d steps, compensating", (int)steps_todo);
			if (!move_focuser(device, !move_out, steps_todo)) {
				return false;
			}
		}
	} else {
		steps_todo = steps;
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Moving %s %d steps", move_out ? "OUT":"IN", (int)steps_todo);
		if (!move_focuser(device, move_out, steps_todo)) {
			return false;
		}
	}
	return true;
}

static void capture(indigo_device *device) {
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	bool result = capture_plain_frame(device);
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	}
	AGENT_IMAGER_CAPTURE_PROPERTY->state = result ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	indigo_update_property(device, AGENT_IMAGER_CAPTURE_PROPERTY, NULL);
}

static void preview_1_process(indigo_device *device) {
	uint8_t *saturation_mask = NULL;
	FILTER_DEVICE_CONTEXT->running_process = true;
	clear_stats(device);
	allow_abort_by_mount_agent(device, false);
	disable_solver(device);
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	bool result = capture_and_process_frame(device, &saturation_mask);
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	indigo_safe_free(saturation_mask);
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else if (!result) {
		indigo_send_message(device, ALERT_PROPERTY, "Preview failed");
	}
	AGENT_IMAGER_START_PREVIEW_1_ITEM->sw.value = false;
	AGENT_START_PROCESS_PROPERTY->state = AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void preview_process(indigo_device *device) {
	uint8_t *saturation_mask = NULL;
	FILTER_DEVICE_CONTEXT->running_process = true;
	clear_stats(device);
	allow_abort_by_mount_agent(device, false);
	disable_solver(device);
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	while (capture_and_process_frame(device, &saturation_mask))
		;
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	indigo_safe_free(saturation_mask);
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	} else {
		indigo_send_message(device, ALERT_PROPERTY, "Preview failed");
	}
	AGENT_IMAGER_START_PREVIEW_ITEM->sw.value = false;
	AGENT_START_PROCESS_PROPERTY->state = AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

// Consume every pause before sending any resume request. A remote member can still report
// BUSY until its acknowledgement arrives, and a local one can call us back synchronously.
static bool barrier_complete(indigo_device *device, bool release) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->barrier_mutex);
	int count = AGENT_IMAGER_BARRIER_STATE_PROPERTY->count;
	for (int i = 0; i < count; i++) {
		if (DEVICE_PRIVATE_DATA->barrier_released[i] || AGENT_IMAGER_BARRIER_STATE_PROPERTY->items[i].light.value != INDIGO_BUSY_STATE) {
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->barrier_mutex);
			return false;
		}
	}
	if (!release || count == 0) {
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->barrier_mutex);
		// With no members dithering is unrestricted, but no member has triggered a resume.
		return !release;
	}
	char (*members)[INDIGO_NAME_SIZE] = indigo_safe_malloc(count * sizeof(*members));
	for (int i = 0; i < count; i++) {
		DEVICE_PRIVATE_DATA->barrier_released[i] = true;
		INDIGO_COPY_NAME(members[i], AGENT_IMAGER_BARRIER_STATE_PROPERTY->items[i].name);
	}
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->barrier_mutex);
	for (int i = 0; i < count; i++) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, members[i], AGENT_PAUSE_PROCESS_PROPERTY_NAME, AGENT_PAUSE_PROCESS_ITEM_NAME, false);
	}
	free(members);
	return true;
}

static void check_breakpoint(indigo_device *device, indigo_item *breakpoint) {
	if (breakpoint->sw.value) {
		AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
		AGENT_PAUSE_PROCESS_ITEM->sw.value = true;
		indigo_update_property(device, AGENT_PAUSE_PROCESS_PROPERTY, "%s paused on %s breakpoint", device->name, breakpoint->name);
		while (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				indigo_update_property(device, AGENT_PAUSE_PROCESS_PROPERTY, "%s aborted on %s breakpoint", device->name, breakpoint->name);
				return;
			}
			if (AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value && barrier_complete(device, true)) {
				AGENT_PAUSE_PROCESS_ITEM->sw.value = false;
				AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
				break;
			}
			indigo_usleep(1000);
		}
		indigo_update_property(device, AGENT_PAUSE_PROCESS_PROPERTY, "%s resumed on %s breakpoint", device->name, breakpoint->name);
	}
}

// A barrier leader dithers only when every member is paused on a breakpoint, so that no member
// exposes while the mount is moved; the members are released by the next barrier breakpoint.
static bool wait_for_barrier_members(indigo_device *device) {
	if (!AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value || barrier_complete(device, false)) {
		return true;
	}
	indigo_send_message(device, IDLE_PROPERTY, "Waiting for barrier members before dithering");
	while (!barrier_complete(device, false)) {
		wait_for_resume(device);
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			return false;
		}
		indigo_usleep(1000);
	}
	return true;
}

static bool do_dither(indigo_device *device) {
	char *related_agent_name = indigo_filter_first_related_agent(device, "Guider Agent");
	if (!related_agent_name) {
		indigo_send_message(device, BUSY_PROPERTY, "Dithering failed, no guider agent selected");
		return true; // do not fail batch if dithering fails - let us keep it for a while
	}
	if (!wait_for_barrier_members(device)) {
		return false;
	}
	DEVICE_PRIVATE_DATA->dithering_started = false;
	DEVICE_PRIVATE_DATA->dithering_finished = false;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_GUIDER_DITHER_PROPERTY_NAME, AGENT_GUIDER_DITHER_TRIGGER_ITEM_NAME, true);
	for (int i = 0; i < 15; i++) { // wait up to 3s to start dithering
		if (DEVICE_PRIVATE_DATA->dithering_started) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			return false;
		}
		indigo_usleep(200000);
	}
	if (DEVICE_PRIVATE_DATA->dithering_started) {
		AGENT_IMAGER_STATS_PHASE_ITEM->number.value = INDIGO_IMAGER_PHASE_DITHERING;
		indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		indigo_send_message(device, IDLE_PROPERTY, "Dithering started");
		double time_limit = 300 * 5; // 300 * 5 * 200ms = 300s
		for (int i = 0; i < time_limit; i++) { // wait up to time limit to finish dithering
			if (DEVICE_PRIVATE_DATA->dithering_finished) {
				indigo_send_message(device, IDLE_PROPERTY, "Dithering finished");
				break;
			}
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				return false;
			}
			indigo_usleep(200000);
		}
		if (!DEVICE_PRIVATE_DATA->dithering_finished) {
			indigo_send_message(device, BUSY_PROPERTY, "Dithering failed to settle down");
			indigo_usleep(200000);
		}
	}
	return true;
}

static bool exposure_batch(indigo_device *device) {
	char sexagesimal[128];
	bool pauseOnTTT = AGENT_IMAGER_PAUSE_AFTER_TRANSIT_FEATURE_ITEM->sw.value && DEVICE_PRIVATE_DATA->display_coordinates_state == INDIGO_OK_STATE;
	// indigo_send_message(device, IDLE_PROPERTY, "Batch started (%s)", pauseOnTTT ? "will pause on transit" : "no pause on transit");
	indigo_property_state state = INDIGO_ALERT_STATE;
	AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_DELAY_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FRAME_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FRAMES_ITEM->number.value = AGENT_IMAGER_BATCH_COUNT_ITEM->number.target;
	AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM->number.value = AGENT_IMAGER_BATCH_FRAMES_TO_SKIP_BEFORE_DITHER_ITEM->number.target;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	check_breakpoint(device, AGENT_IMAGER_BREAKPOINT_PRE_BATCH_ITEM);
#ifdef __GNUC__
#pragma GCC diagnostic ignored "-Wunreachable-code"
#endif
	for (int remaining_exposures = (int)AGENT_IMAGER_BATCH_COUNT_ITEM->number.target; remaining_exposures != 0; remaining_exposures--) {
		AGENT_IMAGER_STATS_FRAME_ITEM->number.value++;
		AGENT_IMAGER_STATS_PHASE_ITEM->number.value = INDIGO_IMAGER_PHASE_CAPTURING;
		indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		if (remaining_exposures < 0) {
			remaining_exposures = -1;
		}
		check_breakpoint(device, AGENT_IMAGER_BREAKPOINT_PRE_CAPTURE_ITEM);
		int exposure_attempt;
		for (exposure_attempt = 0; exposure_attempt < 3; exposure_attempt++) {
			bool pausedOnTTT = false;
			double exposure_time = AGENT_IMAGER_BATCH_EXPOSURE_ITEM->number.target;
			if (pauseOnTTT && indigo_filter_first_related_agent(device, "Mount Agent")) {
				double time_to_transit = DEVICE_PRIVATE_DATA->time_to_transit;
				if (time_to_transit <= exposure_time / 3600 - AGENT_IMAGER_BATCH_PAUSE_AFTER_TRANSIT_ITEM->number.target) {
					pauseOnTTT = false; // pause only once per batch
					clear_selection(device);
					AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM->sw.value = pausedOnTTT = true;
					AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
					indigo_update_property(device, AGENT_PAUSE_PROCESS_PROPERTY, NULL);
					if (DEVICE_PRIVATE_DATA->time_to_transit >= 0) {
						indigo_send_message(device, BUSY_PROPERTY, "Batch paused, transit in %s", indigo_dtos_r(time_to_transit, NULL, sexagesimal, sizeof(sexagesimal)));
					} else {
						indigo_send_message(device, BUSY_PROPERTY, "Batch paused, transit %s ago", indigo_dtos_r(-time_to_transit, NULL, sexagesimal, sizeof(sexagesimal)));
					}
				}
			}
			if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				allow_abort_by_mount_agent(device, false);
				wait_for_resume(device);
				allow_abort_by_mount_agent(device, true);
			}
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				return false;
			}
			set_headers(device);
			if (DEVICE_PRIVATE_DATA->use_aux_1) {
				indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, 0);
				indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, "AUX_1_" CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, exposure_time);
			} else {
				indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, exposure_time);
			}
			for (int i = 0; i < BUSY_TIMEOUT * 1000 && DEVICE_PRIVATE_DATA->exposure_state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->exposure_state != INDIGO_ALERT_STATE; i++) {
				indigo_usleep(1000);
			}
			if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				wait_for_resume(device);
				if (AGENT_PAUSE_PROCESS_ITEM->sw.value) {
					exposure_attempt--;
					continue;
				}
			}
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				return false;
			}
			if (DEVICE_PRIVATE_DATA->exposure_state != INDIGO_BUSY_STATE) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE_PROPERTY didn't become busy in %d second(s)", BUSY_TIMEOUT);
				indigo_sleep(1);
				continue;
			}
			double reported_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
			AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = reported_exposure_time;
			indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
			while ((state = DEVICE_PRIVATE_DATA->exposure_state) == INDIGO_BUSY_STATE) {
				if (reported_exposure_time != DEVICE_PRIVATE_DATA->remaining_exposure_time) {
					AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = reported_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
					indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
				}
				if (reported_exposure_time > 1) {
					indigo_usleep(200000);
				} else {
					indigo_usleep(10000);
				}
			}
			if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				wait_for_resume(device);
				if (AGENT_PAUSE_PROCESS_ITEM->sw.value) {
					exposure_attempt--;
					continue;
				}
			}
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				return false;
			}
			if (state != INDIGO_OK_STATE) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE_PROPERTY didn't become OK");
				indigo_sleep(1);
				continue;
			}
			// A barrier leader releases POST_CAPTURE after dithering. Otherwise a member could
			// expose the next frame, or finish its batch without reaching another breakpoint.
			bool post_capture_barrier = AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value && AGENT_IMAGER_BREAKPOINT_POST_CAPTURE_ITEM->sw.value;
			if (!post_capture_barrier) {
				check_breakpoint(device, AGENT_IMAGER_BREAKPOINT_POST_CAPTURE_ITEM);
			}
			bool is_controlled_instance = false;
			if (!AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value) {
				// Do not dither if any breakpoint is set and resume condition is not set to barrier
				for (int i = 0; i < AGENT_IMAGER_BREAKPOINT_PROPERTY->count; i++) {
					if (AGENT_IMAGER_BREAKPOINT_PROPERTY->items[i].sw.value) {
						is_controlled_instance = true;
						break;
					}
				}
			}
			if (remaining_exposures != 0) {
				if (!is_controlled_instance && DEVICE_PRIVATE_DATA->light_frame) {
					if (AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM->number.value >= 0 && AGENT_IMAGER_ENABLE_DITHERING_FEATURE_ITEM->sw.value && (remaining_exposures > 1 || remaining_exposures == -1 || (remaining_exposures == 1 && AGENT_IMAGER_DITHER_AFTER_BATCH_FEATURE_ITEM->sw.value))) {
						if (AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM->number.value > 0) {
							AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM->number.value--;
						} else {
							AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM->number.value = AGENT_IMAGER_BATCH_FRAMES_TO_SKIP_BEFORE_DITHER_ITEM->number.target;
							if (!do_dither(device)) {
								return false;
							}
						}
					} else {
						AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM->number.value = AGENT_IMAGER_BATCH_FRAMES_TO_SKIP_BEFORE_DITHER_ITEM->number.target;
					}
				}
				if (post_capture_barrier) {
					check_breakpoint(device, AGENT_IMAGER_BREAKPOINT_POST_CAPTURE_ITEM);
				}
				check_breakpoint(device, AGENT_IMAGER_BREAKPOINT_PRE_DELAY_ITEM);
				if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
					return false;
				}
				double remaining_delay_time = AGENT_IMAGER_BATCH_DELAY_ITEM->number.target;
				AGENT_IMAGER_STATS_DELAY_ITEM->number.value = remaining_delay_time;
				AGENT_IMAGER_STATS_PHASE_ITEM->number.value = INDIGO_IMAGER_PHASE_WAITING;
				indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
				while (remaining_delay_time > 0) {
					wait_for_resume(device);
					if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
						return false;
					}
					if (remaining_delay_time < floor(AGENT_IMAGER_STATS_DELAY_ITEM->number.value)) {
						double c = ceil(remaining_delay_time);
						if (AGENT_IMAGER_STATS_DELAY_ITEM->number.value > c) {
							AGENT_IMAGER_STATS_DELAY_ITEM->number.value = c;
							indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
						}
					}
					if (remaining_delay_time > 1) {
						remaining_delay_time -= 0.2;
						indigo_usleep(200000);
					} else {
						remaining_delay_time -= 0.01;
						indigo_usleep(10000);
					}
				}
				AGENT_IMAGER_STATS_DELAY_ITEM->number.value = 0;
				indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
				check_breakpoint(device, AGENT_IMAGER_BREAKPOINT_POST_DELAY_ITEM);
				if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
					return false;
				}
			}
			break;
		}
		if (exposure_attempt == 3) {
			return false;
		}
	}
	check_breakpoint(device, AGENT_IMAGER_BREAKPOINT_POST_BATCH_ITEM);
	return AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE;
}

static void exposure_batch_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	AGENT_IMAGER_STATS_BATCH_ITEM->number.value = 1;
	AGENT_IMAGER_STATS_BATCHES_ITEM->number.value = 1;
	AGENT_IMAGER_STATS_BATCH_INDEX_ITEM->number.value = 0;
	DEVICE_PRIVATE_DATA->dither_num = 0;
	allow_abort_by_mount_agent(device, true);
	disable_solver(device);
	indigo_send_message(device, IDLE_PROPERTY, "Batch started");
	if (AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value) {
		// Start batch on related imager agents
		// TBD: This is still race condition!
		indigo_property *related_agents_property = FILTER_DEVICE_CONTEXT->filter_related_agent_list_property;
		for (int i = 0; i < related_agents_property->count; i++) {
			indigo_item *item = related_agents_property->items + i;
			if (item->sw.value && !strncmp(item->name, "Imager Agent", 12)) {
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, item->name, AGENT_START_PROCESS_PROPERTY_NAME, AGENT_IMAGER_START_EXPOSURE_ITEM_NAME, true);
			}
		}
	}
	if (exposure_batch(device)) {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_send_message(device, IDLE_PROPERTY, "Batch finished");
	} else {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			// The batch leaves BUSY before the abort is cleared: a barrier member stopping in between would otherwise
			// see this batch still running and no abort pending, and start a second abort that nobody clears.
			if (AGENT_IMAGER_BATCH_COUNT_ITEM->number.value == -1) {
				AGENT_START_PROCESS_PROPERTY->state = AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
			} else {
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
			}
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
			if (AGENT_IMAGER_BATCH_COUNT_ITEM->number.value == -1) {
				indigo_send_message(device, IDLE_PROPERTY, "Batch finished");
			} else {
				indigo_send_message(device, ALERT_PROPERTY, "Batch aborted");
			}
		} else {
			AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_send_message(device, ALERT_PROPERTY, "Batch failed");
		}
	}
	allow_abort_by_mount_agent(device, false);
	AGENT_IMAGER_START_EXPOSURE_ITEM->sw.value = false;
	AGENT_IMAGER_STATS_PHASE_ITEM->number.value = INDIGO_IMAGER_PHASE_IDLE;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static bool bracketing_batch(indigo_device *device) {
	indigo_property_state state = INDIGO_ALERT_STATE;
	AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_DELAY_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FRAME_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FRAMES_ITEM->number.value = AGENT_IMAGER_BATCH_COUNT_ITEM->number.target;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	double current_offset = 0;
	double step = fabs(AGENT_IMAGER_FOCUS_BRACKETING_STEP_ITEM->number.value);
	bool moving_out = AGENT_IMAGER_FOCUS_BRACKETING_STEP_ITEM->number.value > 0;
	for (int remaining_exposures = (int)AGENT_IMAGER_BATCH_COUNT_ITEM->number.target; remaining_exposures != 0; remaining_exposures--) {
		AGENT_IMAGER_STATS_FRAME_ITEM->number.value++;
		AGENT_IMAGER_STATS_PHASE_ITEM->number.value = INDIGO_IMAGER_PHASE_CAPTURING;
		indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		if (remaining_exposures < 0) {
			remaining_exposures = -1;
		}
		for (int exposure_attempt = 0; exposure_attempt < 3; exposure_attempt++) {
			double exposure_time = AGENT_IMAGER_BATCH_EXPOSURE_ITEM->number.target;
			if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				wait_for_resume(device);
			}
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				move_focuser(device, !moving_out, current_offset);
				return false;
			}
			set_headers(device);
			if (DEVICE_PRIVATE_DATA->use_aux_1) {
				indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, 0);
				indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, "AUX_1_" CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, exposure_time);
			} else {
				indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, exposure_time);
			}
			for (int i = 0; i < BUSY_TIMEOUT * 1000 && DEVICE_PRIVATE_DATA->exposure_state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->exposure_state != INDIGO_ALERT_STATE; i++) {
				indigo_usleep(1000);
			}
			if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				wait_for_resume(device);
				if (AGENT_PAUSE_PROCESS_ITEM->sw.value) {
					exposure_attempt--;
					continue;
				}
			}
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				move_focuser(device, !moving_out, current_offset);
				return false;
			}
			if (DEVICE_PRIVATE_DATA->exposure_state != INDIGO_BUSY_STATE) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE_PROPERTY didn't become busy in %d second(s)", BUSY_TIMEOUT);
				indigo_sleep(1);
				continue;
			}
			double reported_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
			AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = reported_exposure_time;
			indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
			while ((state = DEVICE_PRIVATE_DATA->exposure_state) == INDIGO_BUSY_STATE) {
				if (reported_exposure_time != DEVICE_PRIVATE_DATA->remaining_exposure_time) {
					AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = reported_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
					indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
				}
				if (reported_exposure_time > 1) {
					indigo_usleep(200000);
				} else {
					indigo_usleep(10000);
				}
			}
			if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				wait_for_resume(device);
				if (AGENT_PAUSE_PROCESS_ITEM->sw.value) {
					exposure_attempt--;
					continue;
				}
			}
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				move_focuser(device, !moving_out, current_offset);
				return false;
			}
			if (state != INDIGO_OK_STATE) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE_PROPERTY didn't become OK");
				indigo_sleep(1);
				continue;
			}
			break;
		}
		if (remaining_exposures != 1) {
			if (move_focuser(device, moving_out, step)) {
				current_offset += step;
				indigo_usleep(500000);
			} else {
				move_focuser(device, !moving_out, current_offset);
				return false;
			}
		}
	}
	move_focuser(device, !moving_out, current_offset);
	return true;
}

static void bracketing_batch_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	AGENT_IMAGER_STATS_BATCH_ITEM->number.value = 1;
	AGENT_IMAGER_STATS_BATCHES_ITEM->number.value = 1;
	AGENT_IMAGER_STATS_BATCH_INDEX_ITEM->number.value = 0;
	allow_abort_by_mount_agent(device, false);
	disable_solver(device);
	indigo_send_message(device, IDLE_PROPERTY, "Bracketing batch started");
	if (bracketing_batch(device)) {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_send_message(device, IDLE_PROPERTY, "Bracketing batch finished");
	} else {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
			if (AGENT_IMAGER_BATCH_COUNT_ITEM->number.value == -1) {
				AGENT_START_PROCESS_PROPERTY->state = AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
				indigo_send_message(device, IDLE_PROPERTY, "Bracketing batch finished");
			} else {
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_send_message(device, ALERT_PROPERTY, "Bracketing batch aborted");
			}
		} else {
			AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_send_message(device, ALERT_PROPERTY, "Bracketing batch failed");
		}
	}
	AGENT_IMAGER_START_EXPOSURE_ITEM->sw.value = false;
	AGENT_IMAGER_STATS_PHASE_ITEM->number.value = INDIGO_IMAGER_PHASE_IDLE;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static bool streaming_batch(indigo_device *device) {
	indigo_property_state state = INDIGO_ALERT_STATE;
	AGENT_IMAGER_STATS_EXPOSURE_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_DELAY_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FRAME_ITEM->number.value = 0;
	AGENT_IMAGER_STATS_FRAMES_ITEM->number.value = AGENT_IMAGER_BATCH_COUNT_ITEM->number.target;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	set_headers(device);
	static char const *names[] = { AGENT_IMAGER_BATCH_COUNT_ITEM_NAME, AGENT_IMAGER_BATCH_EXPOSURE_ITEM_NAME };
	double values[] = { AGENT_IMAGER_BATCH_COUNT_ITEM->number.target, AGENT_IMAGER_BATCH_EXPOSURE_ITEM->number.target };
	indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, CCD_STREAMING_PROPERTY_NAME, 2, names, values);
	for (int i = 0; i < BUSY_TIMEOUT * 1000 && (state = DEVICE_PRIVATE_DATA->streaming_state) != INDIGO_BUSY_STATE && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && AGENT_PAUSE_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE; i++)
		indigo_usleep(1000);
	if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE || AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		return false;
	}
	if (state != INDIGO_BUSY_STATE) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_STREAMING_PROPERTY didn't become busy in %d second(s)", BUSY_TIMEOUT);
		return false;
	}
	while ((state = DEVICE_PRIVATE_DATA->streaming_state) == INDIGO_BUSY_STATE) {
		indigo_usleep(20000);
		int count = (int)DEVICE_PRIVATE_DATA->remaining_streaming_count;
		if (count != AGENT_IMAGER_STATS_FRAME_ITEM->number.value) {
			AGENT_IMAGER_STATS_FRAME_ITEM->number.value = count;
			indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		}
	}
	if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE || AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		return false;
	}
	return state == INDIGO_OK_STATE;
}

static void streaming_batch_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	AGENT_IMAGER_STATS_BATCH_ITEM->number.value = 1;
	AGENT_IMAGER_STATS_BATCHES_ITEM->number.value = 1;
	AGENT_IMAGER_STATS_BATCH_INDEX_ITEM->number.value = 0;
	allow_abort_by_mount_agent(device, true);
	disable_solver(device);
	indigo_send_message(device, IDLE_PROPERTY, "Streaming started");
	if (streaming_batch(device)) {
		AGENT_START_PROCESS_PROPERTY->state = AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_send_message(device, IDLE_PROPERTY, "Streaming finished");
	} else {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
			if (AGENT_IMAGER_BATCH_COUNT_ITEM->number.value == -1) {
				AGENT_START_PROCESS_PROPERTY->state = AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
				indigo_send_message(device, IDLE_PROPERTY, "Streaming finished");
			} else {
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_send_message(device, ALERT_PROPERTY, "Streaming aborted");
			}
		} else {
			AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_send_message(device, ALERT_PROPERTY, "Streaming failed");
		}
	}
	allow_abort_by_mount_agent(device, false);
	AGENT_IMAGER_START_STREAMING_ITEM->sw.value = false;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static double estimator(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->use_rms_estimator) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "RMS contrast = %g", AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM->number.value);
		if (!isfinite(AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM->number.value) || AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM->number.value <= 0) {
			return NAN;
		}
		return AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM->number.value;
	} else if (DEVICE_PRIVATE_DATA->use_hfd_estimator) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Peak = %g, HFD = %g, FWHM = %g", AGENT_IMAGER_STATS_PEAK_ITEM->number.value, AGENT_IMAGER_STATS_HFD_ITEM->number.value, AGENT_IMAGER_STATS_FWHM_ITEM->number.value);
		if (AGENT_IMAGER_STATS_HFD_ITEM->number.value == 0) {
			return NAN;
		}
		return AGENT_IMAGER_STATS_PEAK_ITEM->number.value / AGENT_IMAGER_STATS_HFD_ITEM->number.value;
	} else if (DEVICE_PRIVATE_DATA->use_bahtinov_estimator) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Bahtinov focus error = %g", AGENT_IMAGER_STATS_BAHTINOV_ITEM->number.value);
		if (AGENT_IMAGER_STATS_BAHTINOV_ITEM->number.value < 0 || AGENT_IMAGER_STATS_BAHTINOV_ITEM->number.value > 100) {
			return NAN;
		}
		return 100 - AGENT_IMAGER_STATS_BAHTINOV_ITEM->number.value;
	}
	return NAN;
}

static bool autofocus_iterative(indigo_device *device, uint8_t **saturation_mask) {
	bool repeat = true;
	double min_est = 1e10, max_est = 0;
	double last_quality = 0;
	double steps = AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM->number.value;
	int current_offset = 0;
	int limit = (int)(DEVICE_PRIVATE_DATA->use_hfd_estimator ? AF_MOVE_LIMIT_HFD * AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM->number.value : AF_MOVE_LIMIT_RMS * AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM->number.value);

	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "focuser_has_backlash = %d", DEVICE_PRIVATE_DATA->focuser_has_backlash);

	bool moving_out = true, first_move = true;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME, true);
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_DIRECTION_PROPERTY_NAME, FOCUSER_DIRECTION_MOVE_OUTWARD_ITEM_NAME, true);

	DEVICE_PRIVATE_DATA->saved_backlash = AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value;
	set_backlash_if_overshoot(device, 0);
	while (repeat) {
		if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			wait_for_resume(device);
			if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
				continue;
			}
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
			return false;
		}
		int frame_count = 0;
		double quality = 0;
		for (int i = 0; i < 20 && frame_count < AGENT_IMAGER_FOCUS_STACK_ITEM->number.value; i++) {
			// capture_and_process_frame can fail either because of driver error or because abort, we should repeat also if frame is saturated
			if (!capture_and_process_frame(device, saturation_mask) || DEVICE_PRIVATE_DATA->frame_saturated) {
				if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
					set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
					return false;
				} else {
					continue;
				}
			}
			double current_quality = estimator(device);
			if (isnan(current_quality))
				continue;
			quality = quality > current_quality ? quality : current_quality;
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "quality = %g, current_quality = %g", quality, current_quality);
			frame_count++;
		}
		if (frame_count == 0 || quality == 0) {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to evaluate quality");
			break;
		}
		min_est = (min_est > quality) ? quality : min_est;
		if (DEVICE_PRIVATE_DATA->frame_saturated) {
			max_est = quality;
		} else {
			max_est = (max_est < quality) ? quality : max_est;
		}
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Focus Quality = %g %s", quality, DEVICE_PRIVATE_DATA->frame_saturated ? "(saturated)" : "");
		if (quality >= last_quality && abs(current_offset) < limit) {
			if (!move_focuser_with_overshoot_if_needed(device, moving_out, steps, DEVICE_PRIVATE_DATA->saved_backlash, moving_out))
				break;
			if (moving_out) {
				current_offset += (int)steps;
			} else {
				current_offset -= (int)steps;
			}
		} else if (steps <= AGENT_IMAGER_FOCUS_ITERATIVE_FINAL_ITEM->number.value || abs(current_offset) >= limit) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Current_offset %d steps", (int)current_offset);
			if ((AGENT_IMAGER_STATS_HFD_ITEM->number.value > 1.2 * AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value && DEVICE_PRIVATE_DATA->use_hfd_estimator) || (abs(current_offset) >= limit && DEVICE_PRIVATE_DATA->use_rms_estimator)) {
				break;
			} else {
				moving_out = !moving_out;
				if (moving_out) {
					INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Switching and moving OUT %d steps to final position", (int)steps);
					current_offset += (int)steps;
				} else {
					INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Switching and moving IN %d steps to final position", (int)steps);
					current_offset -= (int)steps;
				}
				if (!move_focuser_with_overshoot_if_needed(device, moving_out, steps, DEVICE_PRIVATE_DATA->saved_backlash, moving_out))
					break;
			}
			repeat = false;
		} else {
			moving_out = !moving_out;
			if (!first_move) {
				steps = round(steps / 2);
				if (steps < 1) {
					steps = 1;
				}
			}
			first_move = false;
			if (moving_out) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Switching and moving OUT %d steps", (int)steps);
				current_offset += (int)steps;
			} else {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Switching and moving IN %d steps", (int)steps);
				current_offset -= (int)steps;
			}
			if (!move_focuser_with_overshoot_if_needed(device, moving_out, steps, DEVICE_PRIVATE_DATA->saved_backlash, moving_out)) break;
		}
		AGENT_IMAGER_STATS_FOCUS_OFFSET_ITEM->number.value = current_offset;
		indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		last_quality = quality;
	}
	if (!capture_and_process_frame(device, saturation_mask)) {
		return false;
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		return false;
	}
	// Calculate focus deviation from best
	if (max_est > min_est) {
		AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value = 100 * (max_est - estimator(device)) / (max_est - min_est);
	} else {
		AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value = 100;
	}
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	bool focus_failed = false;
	if (abs(current_offset) >= limit) {
		indigo_send_message(device, ALERT_PROPERTY, "No focus reached within maximum travel limit per AF run");
		focus_failed = true;
	} else if (DEVICE_PRIVATE_DATA->use_hfd_estimator) {
		if (AGENT_IMAGER_STATS_HFD_ITEM->number.value > 1.2 * AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value) {
			indigo_send_message(device, ALERT_PROPERTY, "No focus reached, did not converge");
			focus_failed = true;
		} else if (AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value > 20 /* for HFD 20% deviation is ok - tested on realsky */) {
			indigo_send_message(device, ALERT_PROPERTY, "Focus does not meet the quality criteria");
			focus_failed = true;
		}
	} else if (DEVICE_PRIVATE_DATA->use_rms_estimator) {
		if (AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value > 25 /* for RMS 25% deviation is ok - tested on realsky */) {
			indigo_send_message(device, ALERT_PROPERTY, "Focus does not meet the quality criteria");
			focus_failed = true;
		}
	} else if (isnan(estimator(device))) {
		indigo_send_message(device, ALERT_PROPERTY, "No focus reached, did not converge");
		focus_failed = true;
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Focus deviation = %g %%", AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value);
	if (focus_failed) {
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		if (DEVICE_PRIVATE_DATA->restore_initial_position) {
			indigo_send_message(device, ALERT_PROPERTY, "Focus failed, restoring initial position");
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to reach focus, moving to initial position %d steps", (int)current_offset);
			if (current_offset > 0) {
				if (moving_out && !DEVICE_PRIVATE_DATA->focuser_has_backlash) {
					current_offset += (int)AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value;
				}
				move_focuser(device, false, current_offset);
			} else if (current_offset < 0) {
				current_offset = -current_offset;
				if (!moving_out && !DEVICE_PRIVATE_DATA->focuser_has_backlash) {
					current_offset += (int)AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value;
				}
				move_focuser(device, true, current_offset);
			}
			current_offset = 0;
		}
		return false;
	} else {
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		return true;
	}
}

static int quality_comparator(double *quality1, double *quality2, int count) {
	int comparison = 0;
	for (int i = 0; i < count; i++) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "COMAPRE Q1[%d] = %f Q2[%d] = %f", i, quality1[i], i, quality2[i]);
		if (quality1[i] > quality2[i]) {
			comparison ++;
		} else if (quality1[i] < quality2[i]) {
			comparison --;
		}
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Quality comparison = %d", comparison);
	return comparison; // ==0 - equal, > 0 - quality1 better, < 0 - quality2 better
}

static bool quality_is_zero(double *quality, int count) {
	for (int i = 0; i < count; i++) {
		if (quality[i] != 0) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Quality[%d] = %g -> is_zero = false", i, quality[i]);
			return false;
		}
	}
	return true;
}

static bool quality_has_zero(double *quality, int count) {
	for (int i = 0; i < count; i++) {
		if (quality[i] == 0) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Quality[%d] = %g -> has_zero = true", i, quality[i]);
			return true;
		}
	}
	return false;
}

static int calculate_mode(int arr[], int n) {
	int max_count = 0, mode = arr[0];
	for (int i = 0; i < n; ++i) {
		int count = 0;
		for (int j = 0; j < n; ++j) {
			if (arr[j] == arr[i]) {
				++count;
			}
		}
		if (count > max_count) {
			max_count = count;
			mode = arr[i];
		}
	}
	return mode;
}

static double reduce_ucurve_best_focus(double *best_focuses, int count) {
	if (count <= 0) {
		return NAN;
	}
	double avg_best_focus = 0;
	for(int i = 0; i < count; i++) {
		if (!isfinite(best_focuses[i])) {
			return NAN;
		}
		avg_best_focus += best_focuses[i];
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Best focus for star #%d is at position %.3f", i, best_focuses[i]);
	}
	avg_best_focus /= count;
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Average best focus = %f", avg_best_focus);
	if (!isfinite(avg_best_focus)) {
		return NAN;
	}
	if (count < 4) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Not enough stars to calculate standard deviation using average best focus");
		return avg_best_focus;
	}
	double best_focus_stddev = indigo_stddev(best_focuses, count);
	if (!isfinite(best_focus_stddev)) {
		return NAN;
	}
	if (best_focus_stddev == 0) {
		return avg_best_focus;
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Best focus standard deviation = %f", best_focus_stddev);
	double best_focus = 0;
	int used_values = 0;
	for (int i = 0; i < count; i++) {
		double focus_diff = fabs(best_focuses[i] - avg_best_focus);
		if (focus_diff < 3 * best_focus_stddev) {
			best_focus += best_focuses[i];
			used_values++;
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC (+): Using best focus for star #%d at position %.3f", i, best_focuses[i]);
		} else {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC (-): Ignoring outlier best focus for star #%d at position %.3f", i, best_focuses[i]);
		}
	}
	if (used_values == 0) {
		return NAN;
	}
	best_focus /= used_values;
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Best focus after outlier removal = %f", best_focus);
	return best_focus;
}

static bool autofocus_ucurve(indigo_device *device) {
	assert(DEVICE_PRIVATE_DATA->use_hfd_estimator);
	double prev_quality[INDIGO_MAX_MULTISTAR_COUNT] = { 0 }, min_est = 1e10;
	double steps = AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM->number.value;
	double current_offset = 0;
	DEVICE_PRIVATE_DATA->ucurve_samples_number = (int)rint(AGENT_IMAGER_FOCUS_UCURVE_SAMPLES_ITEM->number.value);
	DEVICE_PRIVATE_DATA->saved_backlash = AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value;
	double limit = AF_MOVE_LIMIT_UCURVE * AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM->number.value * DEVICE_PRIVATE_DATA->ucurve_samples_number;
	bool moving_out = true;
	int sample = 0;
	int sample_index = 0;
	double best_value = 0;
	int best_index = 0;

	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME, true);
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_DIRECTION_PROPERTY_NAME, FOCUSER_DIRECTION_MOVE_OUTWARD_ITEM_NAME, true);
	set_backlash_if_overshoot(device, 0);

	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: focuser_has_backlash = %d", DEVICE_PRIVATE_DATA->focuser_has_backlash);

	bool repeat = true;
	bool focus_failed = false;
	double hfds[INDIGO_MAX_MULTISTAR_COUNT][MAX_UCURVE_SAMPLES] = {0};
	double focus_pos[MAX_UCURVE_SAMPLES] = {0};
	int star_count = (int)AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value;
	int mid_index = (int)(rint(DEVICE_PRIVATE_DATA->ucurve_samples_number / 2.0) - 1);
	int ucurve_samples = (int)DEVICE_PRIVATE_DATA->ucurve_samples_number;
	while (repeat) {
		if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			wait_for_resume(device);
			if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
				continue;
			}
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
			return false;
		}
		double quality[INDIGO_MAX_MULTISTAR_COUNT] = {0};
		int frame_count = 0;
		for (int i = 0; i < 3 && frame_count < AGENT_IMAGER_FOCUS_STACK_ITEM->number.value; i++) {
			if (!capture_and_process_frame(device, NULL)) {
				if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
					set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
					return false;
				} else {
					continue;
				}
			}
			indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);

			if (AGENT_IMAGER_STATS_HFD_ITEM->number.value == 0 || AGENT_IMAGER_STATS_FWHM_ITEM->number.value == 0) {
				INDIGO_DRIVER_DEBUG(
					DRIVER_NAME,
					"UC: Peak = %g, HFD = %g, FWHM = %g",
					AGENT_IMAGER_STATS_PEAK_ITEM->number.value,
					AGENT_IMAGER_STATS_HFD_ITEM->number.value,
					AGENT_IMAGER_STATS_FWHM_ITEM->number.value
				);
				continue;
			}
			double current_quality[INDIGO_MAX_MULTISTAR_COUNT] = {0};
			for (int n = 0; n < star_count; n++) {
				if (AGENT_IMAGER_STATS_HFD_ITEM[n].number.value == 0) {
					current_quality[n] = 0;
				} else {
					current_quality[n] = 1 / AGENT_IMAGER_STATS_HFD_ITEM[n].number.value;
				}
			}
			if (quality_comparator(quality, current_quality, star_count) < 0) {
				memcpy(quality, current_quality, sizeof(double) * star_count);
			}

			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Peak = %g, HFD = %g, FWHM = %g, current_quality = %g, best_quality = %g", AGENT_IMAGER_STATS_PEAK_ITEM->number.value, AGENT_IMAGER_STATS_HFD_ITEM->number.value, AGENT_IMAGER_STATS_FWHM_ITEM->number.value, current_quality[0], quality[0]);
			frame_count++;
		}
		/* Check if there is at least one star with measured HFD (quality), if not fail */
		if (quality_is_zero(quality, star_count)){
			indigo_send_message(device, ALERT_PROPERTY, "No stars detected, maybe focus is too far");
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "UC: No stars detected, maybe focus is too far (frame_count = %d)", frame_count);
			focus_failed = true;
			goto ucurve_finish;
		}
		min_est = (min_est > AGENT_IMAGER_STATS_HFD_ITEM->number.value) ? AGENT_IMAGER_STATS_HFD_ITEM->number.value : min_est;
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: sample = %d : Focus Quality = %g (Previous %g)", sample, quality[0], prev_quality[0]);
		if (sample == 0) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Moving OUT to detect best focus direction");
			moving_out = true;
			if (!move_focuser_with_overshoot_if_needed(device, moving_out, steps, DEVICE_PRIVATE_DATA->saved_backlash, true)) break;
			current_offset += steps;
		} else if (sample == 1) {
			double steps_to_move = 0;
			if (quality_comparator(prev_quality, quality, star_count) >= 0) {
				steps_to_move = steps * (mid_index + 1);
				moving_out = true;
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Moving OUT %g steps to defocus sufficiently", steps_to_move);
				if (!move_focuser_with_overshoot_if_needed(device, moving_out, steps_to_move, DEVICE_PRIVATE_DATA->saved_backlash, true)) break;
				current_offset += steps_to_move;
			} else {
				steps_to_move = steps * (mid_index + 2);
				moving_out = false;
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Moving IN %g steps to defocus sufficiently", steps_to_move);
				if (!move_focuser_with_overshoot_if_needed(device, moving_out, steps_to_move, DEVICE_PRIVATE_DATA->saved_backlash, true)) break;
				current_offset -= steps_to_move;
			}
			moving_out = !moving_out;
		} else {
			if (sample == 2) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Starting to collect samples");
				sample_index = 0;
			}
			/* Copy sample to the U-Curve data */
			focus_pos[sample_index] = DEVICE_PRIVATE_DATA->focuser_position;
			for (int i = 0; i < star_count; i++) {
				hfds[i][sample_index] = AGENT_IMAGER_STATS_HFD_ITEM[i].number.value;
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: pos[%d][%d] = (%g, %f)", i, sample_index, focus_pos[sample_index], hfds[i][sample_index]);
			}

			/* Find best sample index and value */
			int best_indices[INDIGO_MAX_MULTISTAR_COUNT] = { 0 };
			/* Find the best index for each star */
			int used_stars = 0;
			for (int star = 0; star < star_count; star++) {
				best_value = 0xFFFF;
				best_index = -1;
				for (int i = 0; i <= sample_index; i++) {
					if (hfds[star][i] < best_value && hfds[star][i] > 0) {
						best_value = hfds[star][i];
						best_index = i;
					}
				}
				if (best_index >= 0) {
					best_indices[used_stars++] = best_index;
				}
			}

			if (used_stars == 0) {  /* This should not happen, but just in case */
				indigo_send_message(device, ALERT_PROPERTY, "No usable stars, maybe focus is too far");
				focus_failed = true;
				goto ucurve_finish;
			}

			/* Calculate the mode of the best indices */
			best_index = calculate_mode(best_indices, used_stars);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: The best sample focus is at position %d (mode), %d for star #0", best_index, best_indices[0]);

			if (sample_index >= ucurve_samples - 1 && best_index > mid_index) {
				/* The best focus is above the middle of the U-Curve.
				   We move all samples to the left and continue collecting.
				 */
				for (int i = 0; i < sample_index; i++) {
					focus_pos[i] = focus_pos[i+1];
					for(int j = 0; j < star_count; j++) {
						hfds[j][i] = hfds[j][i+1];
					}
				}
				sample_index --;
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Crossed the mid-point and did not reach best focus - shifting samples to the left");
			}
			if (sample_index == ucurve_samples - 1) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Collected all %d samples", ucurve_samples);
				break;
			}
			if (!move_focuser_with_overshoot_if_needed(device, moving_out, steps, DEVICE_PRIVATE_DATA->saved_backlash, false)) break;
			if (moving_out) {
				current_offset += steps;
			} else {
				current_offset -= steps;
			}
		}
		sample++;
		sample_index++;
		AGENT_IMAGER_STATS_FOCUS_OFFSET_ITEM->number.value = current_offset;
		indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		memcpy(prev_quality, quality, sizeof(double) * star_count);
		if (fabs(current_offset) >= limit) {
			indigo_send_message(device, ALERT_PROPERTY, "No focus reached within maximum travel limit of %g steps per AF run", limit);
			focus_failed = true;
			goto ucurve_finish;
		}
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		return false;
	}
	double polynomial[UCURVE_ORDER + 1];
	double best_focuses[INDIGO_MAX_MULTISTAR_COUNT] = {0};
	int stars_used = 0;
	for (int n = 0; n < star_count; n++) {
		if (indigo_get_log_level() >= INDIGO_LOG_DEBUG) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: U-Curve collected %d samples for star #%d (final set):", DEVICE_PRIVATE_DATA->ucurve_samples_number, n);
			for (int i = 0; i < DEVICE_PRIVATE_DATA->ucurve_samples_number; i++) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: point[%d][%d] = (%g, %f)",n , i, focus_pos[i], hfds[n][i]);
			}
		}
		if (quality_has_zero(hfds[n], DEVICE_PRIVATE_DATA->ucurve_samples_number)) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: U-Curve data for star #%d has bad quality data points - skipping", n);
			continue;
		}
		int res = indigo_polynomial_fit(DEVICE_PRIVATE_DATA->ucurve_samples_number, focus_pos, hfds[n], UCURVE_ORDER + 1, polynomial);
		if (res < 0) {
			indigo_send_message(device, ALERT_PROPERTY, "U-Curve failed to fit data points with polynomial");
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "UC: Failed to fit polynomial");
			set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
			focus_failed = true;
			goto ucurve_finish;
		}
		if (indigo_get_log_level() >= INDIGO_LOG_DEBUG) {
			char polynomial_str[1204];
			indigo_polynomial_string(UCURVE_ORDER + 1, polynomial, polynomial_str);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Polynomial fit for star #%d: %s", n, polynomial_str);
		}
		if (focus_pos[0] < focus_pos[DEVICE_PRIVATE_DATA->ucurve_samples_number - 1]) {
			best_focuses[stars_used] = indigo_polynomial_min_x(UCURVE_ORDER + 1, polynomial, focus_pos[0], focus_pos[DEVICE_PRIVATE_DATA->ucurve_samples_number - 1], 0.00001);
			if (best_focuses[stars_used] < focus_pos[1] || best_focuses[stars_used] > focus_pos[DEVICE_PRIVATE_DATA->ucurve_samples_number - 2]) {
				focus_failed = true;
			}
		} else {
			best_focuses[stars_used] = indigo_polynomial_min_x(UCURVE_ORDER + 1, polynomial, focus_pos[DEVICE_PRIVATE_DATA->ucurve_samples_number - 1], focus_pos[0], 0.00001);
			if (best_focuses[stars_used] < focus_pos[DEVICE_PRIVATE_DATA->ucurve_samples_number - 2] || best_focuses[stars_used] > focus_pos[1]) {
				focus_failed = true;
			}
		}
		stars_used++;
		if (focus_failed) {
			indigo_send_message(device, ALERT_PROPERTY, "U-Curve failed to find best focus position in the acceptable range");
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "UC: Failed to find best focus position in the acceptable range");
			set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
			goto ucurve_finish;
		}
	}
	if (stars_used == 0) {
		indigo_send_message(device, ALERT_PROPERTY, "U-Curve failed to find the best focus position for any of the selected stars");
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "UC: Failed to find the best focus position for any of the selected stars");
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		focus_failed = true;
		goto ucurve_finish;
	}
	/* Reduce the best focus positions */
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Reducing best focus positions for %d of %d stars", stars_used, star_count);
	double best_focus = reduce_ucurve_best_focus(best_focuses, stars_used);
	/* Calculate the steps to best focus */
	double steps_to_focus = fabs(DEVICE_PRIVATE_DATA->focuser_position - best_focus);
	if (!isfinite(best_focus) || !isfinite(steps_to_focus)) {
		indigo_send_message(device, ALERT_PROPERTY, "U-Curve failed to calculate a finite best focus position");
		focus_failed = true;
		goto ucurve_finish;
	}
	indigo_send_message(device, IDLE_PROPERTY, "U-Curve found best focus at position %.3f", best_focus);
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: U-Curve found best focus at position %.3f, steps_to_focus = %g", best_focus, steps_to_focus);
	if (!move_focuser_with_overshoot_if_needed(device, !moving_out, steps_to_focus, DEVICE_PRIVATE_DATA->saved_backlash, true)) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to move to best focus position");
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		return false;
	}

	if (!moving_out) {
		current_offset += steps_to_focus;
	} else {
		current_offset -= steps_to_focus;
	}

	if (!capture_and_process_frame(device, NULL)) {
		return false;
	}

	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		return false;
	}

	/* Calculate focus deviation from the optimal one */
	if (min_est > 0) {
		AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value = 100 * (AGENT_IMAGER_STATS_HFD_ITEM->number.value - min_est) / AGENT_IMAGER_STATS_HFD_ITEM->number.value;
	} else {
		AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value = 100;
	}

	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);

	if (AGENT_IMAGER_STATS_HFD_ITEM->number.value > 1.2 * AGENT_IMAGER_SELECTION_RADIUS_ITEM->number.value && DEVICE_PRIVATE_DATA->use_hfd_estimator) {
		indigo_send_message(device, ALERT_PROPERTY, "No focus reached, did not converge");
		focus_failed = true;
	} else if (AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value > 20) { /* for HFD 20% deviation is ok - tested on realsky */
		indigo_send_message(device, ALERT_PROPERTY, "Focus does not meet the quality criteria");
		focus_failed = true;
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "UC: Focus deviation = %g %%", AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM->number.value);

	ucurve_finish:
	if (focus_failed) {
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		if (DEVICE_PRIVATE_DATA->restore_initial_position) {
			indigo_send_message(device, ALERT_PROPERTY, "Focus failed, restoring initial position");
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to reach focus, moving to initial position %g steps", current_offset);
			if (current_offset > 0) {
				if (moving_out && !DEVICE_PRIVATE_DATA->focuser_has_backlash) {
					current_offset += AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value;
				}
				move_focuser(device, false, current_offset);
			} else if (current_offset < 0) {
				current_offset = -current_offset;
				if (!moving_out && !DEVICE_PRIVATE_DATA->focuser_has_backlash) {
					current_offset += AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value;
				}
				move_focuser(device, true, current_offset);
			}
			current_offset = 0;
		}
		return false;
	} else {
		set_backlash_if_overshoot(device, DEVICE_PRIVATE_DATA->saved_backlash);
		return true;
	}
}

static bool autofocus(indigo_device *device) {
	bool result = true;
	uint8_t *saturation_mask = NULL;
	clear_stats(device);
	if (DEVICE_PRIVATE_DATA->use_ucurve_focusing) {
		if (DEVICE_PRIVATE_DATA->use_hfd_estimator) {
			result = autofocus_ucurve(device);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Unsupported estimator and focusing algorithm combination");
		}
	} else if (DEVICE_PRIVATE_DATA->use_iterative_focusing) {
		if (DEVICE_PRIVATE_DATA->use_hfd_estimator || DEVICE_PRIVATE_DATA->use_rms_estimator || DEVICE_PRIVATE_DATA->use_bahtinov_estimator) {
			result = autofocus_iterative(device, &saturation_mask);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Unsupported estimator and focusing algorithm combination");
		}
	}
	indigo_safe_free(saturation_mask);
	return result;
}

static bool autofocus_repeat(indigo_device *device) {
	int focuser_mode = indigo_save_switch_state(device, FOCUSER_MODE_PROPERTY_NAME, FOCUSER_MODE_MANUAL_ITEM_NAME);
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	DEVICE_PRIVATE_DATA->restore_initial_position = AGENT_IMAGER_FOCUS_ESTIMATOR_RMS_CONTRAST_ITEM->sw.value ? false : AGENT_IMAGER_FOCUS_FAILURE_RESTORE_ITEM->sw.value;
	bool result = true;
	int repeat_delay = (int)AGENT_IMAGER_FOCUS_DELAY_ITEM->number.value;
	for (int repeat_count = (int)AGENT_IMAGER_FOCUS_REPEAT_ITEM->number.value; result && repeat_count >= 0; repeat_count--) {
		if (DEVICE_PRIVATE_DATA->use_hfd_estimator || DEVICE_PRIVATE_DATA->use_ucurve_focusing) {
			result = check_selection(device);
			if (result && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && (int)AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value == 1) {
				select_subframe(device);
			}
		}
		result = autofocus(device);
		if (result) {
			break;
		} else if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			result = false;
			break;
		} else if (repeat_count > 0) {
			indigo_send_message(device, BUSY_PROPERTY, "Repeating in %d seconds, %d attempts left", repeat_delay, repeat_count);
			for (int i = repeat_delay * 5; i >= 0; i--) {
				if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
					result = false;
					break;
				}
				indigo_usleep(200000);
			}
			repeat_delay *= 2;
			result = true;
		}
	}
	restore_subframe(device);
	indigo_restore_switch_state(device, FOCUSER_MODE_PROPERTY_NAME, focuser_mode);
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	AGENT_IMAGER_STATS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
	return result;
}

static void autofocus_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	allow_abort_by_mount_agent(device, true);
	disable_solver(device);
	indigo_send_message(device, IDLE_PROPERTY, "Focusing started");
	if (autofocus_repeat(device)) {
		indigo_send_message(device, IDLE_PROPERTY, "Focusing finished");
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
			indigo_send_message(device, ALERT_PROPERTY, "Focusing aborted");
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Focusing failed");
		}
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	allow_abort_by_mount_agent(device, false);
	AGENT_IMAGER_START_FOCUSING_ITEM->sw.value = false;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static bool validate_include_region(indigo_device *device, bool force) {
	if (!DEVICE_PRIVATE_DATA->autosubframing && DEVICE_PRIVATE_DATA->last_width > 0 && DEVICE_PRIVATE_DATA->last_height > 0) {
		int safety_margin = (int)(DEVICE_PRIVATE_DATA->last_width < DEVICE_PRIVATE_DATA->last_height ? DEVICE_PRIVATE_DATA->last_width * 0.05 : DEVICE_PRIVATE_DATA->last_height * 0.05);
		int safety_limit_left = safety_margin;
		int safety_limit_top = safety_margin;
		int safety_limit_right = DEVICE_PRIVATE_DATA->last_width - safety_margin;
		int safety_limit_bottom = DEVICE_PRIVATE_DATA->last_height - safety_margin;
		int include_left = (int)AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value;
		int include_top = (int)AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value;
		int include_width = (int)AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value;
		int include_height = (int)AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value;
		bool update = false;
		if (include_width > 0 && include_height > 0) {
			if (include_left < safety_limit_left) {
				AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value = include_left = safety_limit_left;
				update = true;
			}
			int include_right = include_left + include_width;
			if (include_right > safety_limit_right) {
				AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = include_width = safety_limit_right - include_left;
				update = true;
			}
			if (include_top < safety_limit_top) {
				AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value = include_top = safety_limit_top;
				update = true;
			}
			int include_bottom = include_top + include_height;
			if (include_bottom > safety_limit_bottom) {
				AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = include_height = safety_limit_bottom - include_top;
				update = true;
			}
		} else {
			AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value = safety_limit_left;
			AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value = safety_limit_top;
			AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = safety_limit_right - safety_limit_left;
			AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = safety_limit_bottom - safety_limit_top;
			update = true;
		}
		if (update || force) {
			if (AGENT_IMAGER_STARS_PROPERTY->count > 1) {
				indigo_delete_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
				AGENT_IMAGER_STARS_PROPERTY->count = 1;
				indigo_define_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
			}
			indigo_update_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
			for (int i = (int)(AGENT_IMAGER_SELECTION_X_ITEM - AGENT_IMAGER_SELECTION_PROPERTY->items); i < AGENT_IMAGER_SELECTION_PROPERTY->count; i++) {
				indigo_item *item = AGENT_IMAGER_SELECTION_PROPERTY->items + i;
				item->number.value = item->number.target = 0;
			}
		}
		return update;
	}
	return false;
}

static void clear_selection_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	clear_selection(device);
	AGENT_IMAGER_CLEAR_SELECTION_ITEM->sw.value = false;
	AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void find_stars_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	disable_solver(device);
	if (capture_frame(device) && find_stars(device)) {
		AGENT_IMAGER_STARS_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		AGENT_IMAGER_STARS_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	}
	indigo_update_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void factory_reset(indigo_device *device) {
	indigo_reset_property(device, AGENT_IMAGER_FOCUS_FAILURE_PROPERTY);
	indigo_reset_property(device, AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY);
	indigo_reset_property(device, AGENT_PROCESS_FEATURES_PROPERTY);
	indigo_reset_property(device, AGENT_IMAGER_BATCH_PROPERTY);
	indigo_reset_property(device, AGENT_IMAGER_FOCUS_PROPERTY);
	indigo_delete_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
	AGENT_IMAGER_STARS_PROPERTY->count = 1;
	indigo_reset_property(device, AGENT_IMAGER_STARS_PROPERTY);
	indigo_define_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
	indigo_delete_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
	AGENT_IMAGER_SELECTION_PROPERTY->count = 13;
	indigo_reset_property(device, AGENT_IMAGER_SELECTION_PROPERTY);
	indigo_define_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
	save_config(device);
}

static void abort_process(indigo_device *device) {
	if (AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value) {
		// Stop process on related imager agents
		// TBD: This is still race condition!
		indigo_property *related_agents_property = FILTER_DEVICE_CONTEXT->filter_related_agent_list_property;
		for (int i = 0; i < related_agents_property->count; i++) {
			indigo_item *item = related_agents_property->items + i;
			if (item->sw.value && !strncmp(item->name, "Imager Agent", 12))
				indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, item->name, AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
		}
	}
	if (DEVICE_PRIVATE_DATA->use_aux_1) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, "AUX_1_" CCD_ABORT_EXPOSURE_PROPERTY_NAME, CCD_ABORT_EXPOSURE_ITEM_NAME, true);
	}
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_ABORT_EXPOSURE_PROPERTY_NAME, CCD_ABORT_EXPOSURE_ITEM_NAME, true);
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_ABORT_MOTION_PROPERTY_NAME, FOCUSER_ABORT_MOTION_ITEM_NAME, true);
}

static bool image_filter(const char *name) {
	if (!strncmp(name, "._", 2)) {
		return false;
	}
	// only the last extension counts (case sensitive): the formats the CCD driver writes and the camera native files indigo_process_dslr_image()
	// saves with the lower case suffix of the camera file (Canon, Nikon, Sony, Samsung, Fuji, Olympus, Panasonic, Pentax, Leica, HEIF),
	// and "bin", a camera file whose name had no extension, saved by the PTP driver as the camera delivered it (format unknown)
	static const char *extensions[] = { "fits", "xisf", "raw", "jpeg", "tiff", "tif", "avi", "ser", "nef", "nrw", "arw", "srf", "sr2", "srw", "cr2", "cr3", "crw", "raf", "orf", "rw2", "pef", "dng", "hif", "heic", "heif", "bin" };
	const char *extension = strrchr(name, '.');
	if (extension == NULL) {
		return false;
	}
	extension++;
	for (int i = 0; i < (int)(sizeof(extensions) / sizeof(extensions[0])); i++) {
		if (!strcmp(extension, extensions[i])) {
			return true;
		}
	}
	return false;
}

// A download name is a path relative to current_folder with '/' as separator; it never starts with a separator and has no ".." segment.
static bool is_download_name(const char *name) {
	if (*name == '\0' || *name == '/' || *name == '\\') {
		return false;
	}
	while (true) {
		size_t length = strcspn(name, "/\\");
		if (length == 2 && !strncmp(name, "..", 2)) {
			return false;
		}
		if (name[length] == '\0') {
			return true;
		}
		name += length + 1;
	}
}

// The index of the listed item of the name, 0 if it isn't listed.
static int find_download_item(indigo_device *device, const char *name) {
	if (is_download_name(name)) {
		for (int i = 1; i < AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count; i++) {
			if (!strcmp(AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->items[i].name, name)) {
				return i;
			}
		}
	}
	return 0;
}

static void clear_download_paths(indigo_device *device) {
	for (int i = 0; i < DEVICE_PRIVATE_DATA->download_paths_size; i++) {
		indigo_safe_free(DEVICE_PRIVATE_DATA->download_paths[i]);
	}
	indigo_safe_free(DEVICE_PRIVATE_DATA->download_paths);
	DEVICE_PRIVATE_DATA->download_paths = NULL;
	DEVICE_PRIVATE_DATA->download_paths_size = 0;
}

// Sets the item at index (Refresh is 0) to the file of the name and keeps its full path; the item must be allocated.
static bool init_download_item(indigo_device *device, int index, const char *name, const char *path) {
	char label[INDIGO_VALUE_SIZE];
	struct stat file_stat;
	if (strlen(name) >= INDIGO_NAME_SIZE) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' is not listed for download, its name is too long", name);
		return false;
	}
	if (stat(path, &file_stat) < 0 || file_stat.st_size <= 0) {
		return false;
	}
	if (file_stat.st_size < 1024) {
		snprintf(label, sizeof(label), "%s (%dB)", name, (int)file_stat.st_size);
	} else if (file_stat.st_size < 1048576) {
		snprintf(label, sizeof(label), "%s (%.1fKB)", name, file_stat.st_size / 1024.0);
	} else {
		snprintf(label, sizeof(label), "%s (%.1fMB)", name, file_stat.st_size / 1048576.0);
	}
	indigo_init_switch_item(AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->items + index, name, label, false);
	if (index > DEVICE_PRIVATE_DATA->download_paths_size) {
		int size = 2 * DEVICE_PRIVATE_DATA->download_paths_size;
		if (size < index) {
			size = index + 63;
		}
		DEVICE_PRIVATE_DATA->download_paths = indigo_safe_realloc(DEVICE_PRIVATE_DATA->download_paths, sizeof(char *) * size);
		memset(DEVICE_PRIVATE_DATA->download_paths + DEVICE_PRIVATE_DATA->download_paths_size, 0, sizeof(char *) * (size - DEVICE_PRIVATE_DATA->download_paths_size));
		DEVICE_PRIVATE_DATA->download_paths_size = size;
	}
	indigo_safe_free(DEVICE_PRIVATE_DATA->download_paths[index - 1]);
	DEVICE_PRIVATE_DATA->download_paths[index - 1] = indigo_safe_malloc_copy(strlen(path) + 1, (void *)path);
	return true;
}

// Lists the files of the tree under current_folder, see DOWNLOAD_MAX_DEPTH and DOWNLOAD_MAX_COUNT; an empty current_folder lists none.
static void setup_download(indigo_device *device) {
	indigo_delete_property(device, AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, NULL);
	clear_download_paths(device);
	AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count = 1; /* Refresh item is 0 */
	if (*DEVICE_PRIVATE_DATA->current_folder) {
		char **list;
		int count = indigo_uni_scandir_tree(DEVICE_PRIVATE_DATA->current_folder, &list, image_filter, DOWNLOAD_MAX_DEPTH, DOWNLOAD_MAX_COUNT + 1);
		if (count > DOWNLOAD_MAX_COUNT) {
			INDIGO_DRIVER_LOG(DRIVER_NAME, "Only the first %d files under '%s' are listed for download", DOWNLOAD_MAX_COUNT, DEVICE_PRIVATE_DATA->current_folder);
		}
		if (count >= 0) {
			AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY = indigo_resize_property(AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, (count > DOWNLOAD_MAX_COUNT ? DOWNLOAD_MAX_COUNT : count) + 1);
			char file_name[PATH_MAX];
			int valid_count = 1;
			size_t root_length = strlen(DEVICE_PRIVATE_DATA->current_folder);
			for (int i = 0; i < count; i++) {
				if (i < DOWNLOAD_MAX_COUNT && snprintf(file_name, sizeof(file_name), "%s%s", DEVICE_PRIVATE_DATA->current_folder, list[i]) < (int)sizeof(file_name)) {
					for (char *c = file_name + root_length; *c; c++) {
						if (*c == '/') {
							*c = INDIGO_PATH_SEPATATOR;
						}
					}
					if (init_download_item(device, valid_count, list[i], file_name)) {
						valid_count++;
					}
				}
				indigo_safe_free(list[i]);
			}
			AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count = valid_count;
			indigo_safe_free(list);
		}
	}
	AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->state = INDIGO_OK_STATE;
	indigo_define_property(device, AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, NULL);
}

// Adds the file the camera saved under current_folder to the list without scanning the tree; false if it isn't under current_folder.
static bool add_download_file(indigo_device *device, const char *path) {
	const char *root = DEVICE_PRIVATE_DATA->current_folder;
	size_t root_length = strlen(root);
	if (root_length == 0 || (root[root_length - 1] != INDIGO_PATH_SEPATATOR && root[root_length - 1] != '/') || strncmp(path, root, root_length)) {
		return false;
	}
	char name[PATH_MAX];
	indigo_safe_strncpy(name, path + root_length, sizeof(name));
	if (!is_download_name(name)) {
		return false;
	}
	// the rules of the scan of the tree: no deeper than DOWNLOAD_MAX_DEPTH, no hidden folder, a name passing image_filter()
	int depth = 0;
	bool hidden = false;
	char *base = name;
	for (char *c = name; *c; c++) {
		if (*c == INDIGO_PATH_SEPATATOR || *c == '/') {
			*c = '/';
			depth++;
			hidden = hidden || *base == '.';
			base = c + 1;
		}
	}
	if (depth > DOWNLOAD_MAX_DEPTH || hidden || !image_filter(base)) {
		return true;
	}
	int count = AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count;
	int index = find_download_item(device, name);
	if (index == 0 && count > DOWNLOAD_MAX_COUNT) {
		INDIGO_DRIVER_LOG(DRIVER_NAME, "'%s' is not listed for download, the list has %d files", name, DOWNLOAD_MAX_COUNT);
		return true;
	}
	indigo_delete_property(device, AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, NULL);
	if (index == 0) {
		AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY = indigo_resize_property(AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, count + 1);
		if (!init_download_item(device, count, name, path)) {
			AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count = count;
		}
	} else {
		init_download_item(device, index, name, path);
	}
	AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->state = INDIGO_OK_STATE;
	indigo_define_property(device, AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, NULL);
	return true;
}

// Removes the folders of a deleted file that became empty, up to but not including current_folder.
static void remove_empty_download_folders(indigo_device *device, const char *name) {
	char path[PATH_MAX];
	size_t root_length = strlen(DEVICE_PRIVATE_DATA->current_folder);
	if (snprintf(path, sizeof(path), "%s%s", DEVICE_PRIVATE_DATA->current_folder, name) >= (int)sizeof(path)) {
		return;
	}
	char *separator;
	while ((separator = strrchr(path + root_length, '/')) != NULL) {
		*separator = '\0';
		if (!indigo_uni_rmdir(path)) {
			break;
		}
	}
}

static bool validate_device(indigo_device *device, int index, indigo_property *info_property, int mask) {
	if (index == INDIGO_FILTER_AUX_1_INDEX && mask != INDIGO_INTERFACE_AUX_SHUTTER) {
		return false;
	}
	return true;
}

static void adjust_stats_max_stars_to_use(indigo_device *device) {
	if (AGENT_IMAGER_FOCUS_ESTIMATOR_UCURVE_ITEM->sw.value) {
		AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM->number.target = AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM->number.value = AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value;
	} else if (AGENT_IMAGER_FOCUS_ESTIMATOR_HFD_PEAK_ITEM->sw.value) {
		AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM->number.target = AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM->number.value = 1;
	} else {
		AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM->number.target = AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM->number.value = 0;
	}
}

static void filter_handler(indigo_device *device) {
	bool apply_offsets = AGENT_IMAGER_APPLY_FILTER_OFFSETS_FEATURE_ITEM->sw.value && INDIGO_FILTER_FOCUSER_SELECTED;
	if (apply_offsets && DEVICE_PRIVATE_DATA->focuser_temperature_compensation) {
		indigo_send_message(device, BUSY_PROPERTY, "Warning: Filter offset not applied, focuser in temperature compensation mode");
		apply_offsets = false;
	}
	if (apply_offsets) {
		double steps = DEVICE_PRIVATE_DATA->filter_offsets[DEVICE_PRIVATE_DATA->requested_filter_index] - DEVICE_PRIVATE_DATA->filter_offsets[DEVICE_PRIVATE_DATA->current_filter_index];
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Moving to filter '%s' with offset %.3f from filter '%s' with offset %.3f. Applying diff offset %.3f", AGENT_WHEEL_FILTER_PROPERTY->items[DEVICE_PRIVATE_DATA->requested_filter_index].label, DEVICE_PRIVATE_DATA->filter_offsets[DEVICE_PRIVATE_DATA->requested_filter_index], AGENT_WHEEL_FILTER_PROPERTY->items[DEVICE_PRIVATE_DATA->current_filter_index].label, DEVICE_PRIVATE_DATA->filter_offsets[DEVICE_PRIVATE_DATA->current_filter_index], steps);
		if (_move_focuser(device, steps > 0, fabs(steps), false)) {
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, WHEEL_SLOT_PROPERTY_NAME, WHEEL_SLOT_ITEM_NAME, DEVICE_PRIVATE_DATA->requested_filter_index + 1);
		} else {
			AGENT_WHEEL_FILTER_PROPERTY->state = INDIGO_ALERT_STATE;
			AGENT_WHEEL_FILTER_PROPERTY->items[DEVICE_PRIVATE_DATA->requested_filter_index].sw.value = false;
			AGENT_WHEEL_FILTER_PROPERTY->items[DEVICE_PRIVATE_DATA->current_filter_index].sw.value = true;
			indigo_update_property(device, AGENT_WHEEL_FILTER_PROPERTY, "Failed to set filter offset");
		}
	} else {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Moving to filter '%s' without offset from filter '%s'", AGENT_WHEEL_FILTER_PROPERTY->items[DEVICE_PRIVATE_DATA->requested_filter_index].label, AGENT_WHEEL_FILTER_PROPERTY->items[DEVICE_PRIVATE_DATA->current_filter_index].label);
		indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, WHEEL_SLOT_PROPERTY_NAME, WHEEL_SLOT_ITEM_NAME, DEVICE_PRIVATE_DATA->requested_filter_index + 1);
	}
}

// -------------------------------------------------------------------------------- INDIGO agent device implementation

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result agent_device_attach(indigo_device *device) {
	assert(device != NULL);
	assert(DEVICE_PRIVATE_DATA != NULL);
	if (indigo_filter_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_CCD | INDIGO_INTERFACE_WHEEL | INDIGO_INTERFACE_FOCUSER) == INDIGO_OK) {
		// -------------------------------------------------------------------------------- Device properties
		FILTER_CCD_LIST_PROPERTY->hidden = false;
		FILTER_WHEEL_LIST_PROPERTY->hidden = false;
		FILTER_FOCUSER_LIST_PROPERTY->hidden = false;
		FILTER_DEVICE_CONTEXT->validate_related_agent = validate_related_agent;
		FILTER_RELATED_AGENT_LIST_PROPERTY->hidden = false;
		FILTER_AUX_1_LIST_PROPERTY->hidden = false;
		strcpy(FILTER_AUX_1_LIST_PROPERTY->label, "External shutter list");
		strcpy(FILTER_AUX_1_LIST_PROPERTY->items->label, "No external shutter");
		FILTER_DEVICE_CONTEXT->validate_device = validate_device;
		// -------------------------------------------------------------------------------- Batch properties
		AGENT_IMAGER_BATCH_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_IMAGER_BATCH_PROPERTY_NAME, "Agent", "Batch settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 5);
		if (AGENT_IMAGER_BATCH_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_IMAGER_BATCH_COUNT_ITEM, AGENT_IMAGER_BATCH_COUNT_ITEM_NAME, "Frame count", -1, 0xFFFF, 1, 1);
		indigo_init_number_item(AGENT_IMAGER_BATCH_EXPOSURE_ITEM, AGENT_IMAGER_BATCH_EXPOSURE_ITEM_NAME, "Exposure time (s)", 0, 0xFFFF, 1, 1);
		indigo_init_number_item(AGENT_IMAGER_BATCH_DELAY_ITEM, AGENT_IMAGER_BATCH_DELAY_ITEM_NAME, "Delay after each exposure (s)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_BATCH_FRAMES_TO_SKIP_BEFORE_DITHER_ITEM, AGENT_IMAGER_BATCH_FRAMES_TO_SKIP_BEFORE_DITHER_ITEM_NAME, "Frames to skip before dither", -1, 1000, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_BATCH_PAUSE_AFTER_TRANSIT_ITEM, AGENT_IMAGER_BATCH_PAUSE_AFTER_TRANSIT_ITEM_NAME, "Pause after transit (h)", -2, 2, 1, 0);
		strcpy(AGENT_IMAGER_BATCH_PAUSE_AFTER_TRANSIT_ITEM->number.format, "%12.3m");
		// -------------------------------------------------------------------------------- Focus properties
		AGENT_IMAGER_FOCUS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_IMAGER_FOCUS_PROPERTY_NAME, "Agent", "Autofocus settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 13);
		if (AGENT_IMAGER_FOCUS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_IMAGER_FOCUS_INITIAL_ITEM, AGENT_IMAGER_FOCUS_INITIAL_ITEM_NAME, "Initial / U-Curve step (obsolete)", 1, 0xFFFF, 1, 20); // obsolete
		indigo_init_number_item(AGENT_IMAGER_FOCUS_FINAL_ITEM, AGENT_IMAGER_FOCUS_FINAL_ITEM_NAME, "Final step (obsolete)", 1, 0xFFFF, 1, 5);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM, AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM_NAME, "Iterative initial step", 1, 0xFFFF, 1, 20);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_ITERATIVE_FINAL_ITEM, AGENT_IMAGER_FOCUS_ITERATIVE_FINAL_ITEM_NAME, "Iterative final step", 1, 0xFFFF, 1, 5);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_UCURVE_SAMPLES_ITEM, AGENT_IMAGER_FOCUS_UCURVE_SAMPLES_ITEM_NAME, "U-Curve fitting samples", 6, MAX_UCURVE_SAMPLES, 1, 10);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM, AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM_NAME, "U-Curve sample step", 1, 0xFFFF, 1, 20);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_BAHTINOV_ANGLE_ITEM, AGENT_IMAGER_FOCUS_BAHTINOV_ANGLE_ITEM_NAME, "Bahtinov mask angle (0 = learn)", 0, 45, 0.1, 0);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_BRACKETING_STEP_ITEM, AGENT_IMAGER_FOCUS_BRACKETING_STEP_ITEM_NAME, "Bracketing step", -0xFFFF, 0xFFFF, 1, 1);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_BACKLASH_ITEM, AGENT_IMAGER_FOCUS_BACKLASH_ITEM_NAME, "Backlash", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_BACKLASH_OVERSHOOT_ITEM, AGENT_IMAGER_FOCUS_BACKLASH_OVERSHOOT_ITEM_NAME, "Backlash overshoot factor (1 disabled)", 1, 3, 0.5, 1);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_STACK_ITEM, AGENT_IMAGER_FOCUS_STACK_ITEM_NAME, "Stacking", 1, 5, 1, 3);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_REPEAT_ITEM, AGENT_IMAGER_FOCUS_REPEAT_ITEM_NAME, "Repeat count", 0, 10, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_FOCUS_DELAY_ITEM, AGENT_IMAGER_FOCUS_DELAY_ITEM_NAME, "Initial repeat delay (s)", 0, 3600, 1, 0);
		// -------------------------------------------------------------------------------- Focus failure handling
		AGENT_IMAGER_FOCUS_FAILURE_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_IMAGER_FOCUS_FAILURE_PROPERTY_NAME, "Agent", "On Peak / HFD autofocus failure", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (AGENT_IMAGER_FOCUS_FAILURE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_IMAGER_FOCUS_FAILURE_STOP_ITEM, AGENT_IMAGER_FOCUS_FAILURE_STOP_ITEM_NAME, "Stop on failure", false);
		indigo_init_switch_item(AGENT_IMAGER_FOCUS_FAILURE_RESTORE_ITEM, AGENT_IMAGER_FOCUS_FAILURE_RESTORE_ITEM_NAME, "Goto starting position", true);
		// -------------------------------------------------------------------------------- Focus Quality Estimator
		AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY_NAME, "Agent", "Focus estimator", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 4);
		if (AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_IMAGER_FOCUS_ESTIMATOR_UCURVE_ITEM, AGENT_IMAGER_FOCUS_ESTIMATOR_UCURVE_ITEM_NAME, "U-Curve (HFD)", true);
		DEVICE_PRIVATE_DATA->use_hfd_estimator = true;
		DEVICE_PRIVATE_DATA->use_ucurve_focusing = true;
		indigo_init_switch_item(AGENT_IMAGER_FOCUS_ESTIMATOR_HFD_PEAK_ITEM, AGENT_IMAGER_FOCUS_ESTIMATOR_HFD_PEAK_ITEM_NAME, "Iterative (HFD/Peak)", false);
		indigo_init_switch_item(AGENT_IMAGER_FOCUS_ESTIMATOR_RMS_CONTRAST_ITEM, AGENT_IMAGER_FOCUS_ESTIMATOR_RMS_CONTRAST_ITEM_NAME, "Iterative (RMS/contrast)", false);
		indigo_init_switch_item(AGENT_IMAGER_FOCUS_ESTIMATOR_BAHTINOV_ITEM, AGENT_IMAGER_FOCUS_ESTIMATOR_BAHTINOV_ITEM_NAME, "Iterative (Bahtinov)", false);
		// -------------------------------------------------------------------------------- Plain capture
		AGENT_IMAGER_CAPTURE_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_IMAGER_CAPTURE_PROPERTY_NAME, "Agent", "Capture frame", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (AGENT_IMAGER_CAPTURE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_IMAGER_CAPTURE_ITEM, AGENT_IMAGER_CAPTURE_ITEM_NAME, "Capture single frame", 0, 100000, 1, 0);
		// -------------------------------------------------------------------------------- Process properties
		AGENT_START_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_START_PROCESS_PROPERTY_NAME, "Agent", "Start process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 7);
		if (AGENT_START_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_IMAGER_START_PREVIEW_1_ITEM, AGENT_IMAGER_START_PREVIEW_1_ITEM_NAME, "Preview single frame", false);
		indigo_init_switch_item(AGENT_IMAGER_START_PREVIEW_ITEM, AGENT_IMAGER_START_PREVIEW_ITEM_NAME, "Start preview", false);
		indigo_init_switch_item(AGENT_IMAGER_START_EXPOSURE_ITEM, AGENT_IMAGER_START_EXPOSURE_ITEM_NAME, "Start exposure batch", false);
		indigo_init_switch_item(AGENT_IMAGER_START_STREAMING_ITEM, AGENT_IMAGER_START_STREAMING_ITEM_NAME, "Start streaming batch", false);
		indigo_init_switch_item(AGENT_IMAGER_START_FOCUSING_ITEM, AGENT_IMAGER_START_FOCUSING_ITEM_NAME, "Start focusing", false);
		indigo_init_switch_item(AGENT_IMAGER_CLEAR_SELECTION_ITEM, AGENT_IMAGER_CLEAR_SELECTION_ITEM_NAME, "Clear star selection", false);
		indigo_init_switch_item(AGENT_RESET_ITEM, AGENT_RESET_ITEM_NAME, "Reset to defaults", false);
		AGENT_PAUSE_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_PAUSE_PROCESS_PROPERTY_NAME, "Agent", "Pause/Resume process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 3);
		if (AGENT_PAUSE_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_PAUSE_PROCESS_ITEM, AGENT_PAUSE_PROCESS_ITEM_NAME, "Pause/resume process (with abort)", false);
		indigo_init_switch_item(AGENT_PAUSE_PROCESS_WAIT_ITEM, AGENT_PAUSE_PROCESS_WAIT_ITEM_NAME, "Pause/resume process (with wait)", false);
		indigo_init_switch_item(AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM, AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM_NAME, "Pause/resume process (at transit)", false);
		AGENT_ABORT_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_ABORT_PROCESS_PROPERTY_NAME, "Agent", "Abort process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (AGENT_ABORT_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_ABORT_PROCESS_ITEM, AGENT_ABORT_PROCESS_ITEM_NAME, "Abort process", false);
		AGENT_PROCESS_FEATURES_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_PROCESS_FEATURES_PROPERTY_NAME, "Agent", "Process features", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 5);
		if (AGENT_PROCESS_FEATURES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_IMAGER_ENABLE_DITHERING_FEATURE_ITEM, AGENT_IMAGER_ENABLE_DITHERING_FEATURE_ITEM_NAME, "Enable dithering", true);
		indigo_init_switch_item(AGENT_IMAGER_DITHER_AFTER_BATCH_FEATURE_ITEM, AGENT_IMAGER_DITHER_AFTER_BATCH_FEATURE_ITEM_NAME, "Dither after last frame", false);
		indigo_init_switch_item(AGENT_IMAGER_PAUSE_AFTER_TRANSIT_FEATURE_ITEM, AGENT_IMAGER_PAUSE_AFTER_TRANSIT_FEATURE_ITEM_NAME, "Pause after transit", false);
		indigo_init_switch_item(AGENT_IMAGER_APPLY_FILTER_OFFSETS_FEATURE_ITEM, AGENT_IMAGER_APPLY_FILTER_OFFSETS_FEATURE_ITEM_NAME, "Apply focus offsets for filters", false);
		indigo_init_switch_item(AGENT_IMAGER_MACRO_MODE_FEATURE_ITEM, AGENT_IMAGER_MACRO_MODE_FEATURE_ITEM_NAME, "Use macro mode", false);

		// -------------------------------------------------------------------------------- Download properties
		AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY_NAME, "Agent", "Download image", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(AGENT_IMAGER_DOWNLOAD_FILE_ITEM, AGENT_IMAGER_DOWNLOAD_FILE_ITEM_NAME, "File name", "");
		AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY_NAME, "Agent", "Download image list", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, INDIGO_PREALLOCATED_COUNT);
		if (AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count = 1;
		indigo_init_switch_item(AGENT_IMAGER_DOWNLOAD_FILES_REFRESH_ITEM, AGENT_IMAGER_DOWNLOAD_FILES_REFRESH_ITEM_NAME, "Refresh", false);
		AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY = indigo_init_blob_property(NULL, device->name, AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY_NAME, "Agent", "Download image data", INDIGO_OK_STATE, 1);
		if (AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_blob_item(AGENT_IMAGER_DOWNLOAD_IMAGE_ITEM, AGENT_IMAGER_DOWNLOAD_IMAGE_ITEM_NAME, "Image");
		AGENT_IMAGER_DELETE_FILE_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_IMAGER_DELETE_FILE_PROPERTY_NAME, "Agent", "Delete image", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (AGENT_IMAGER_DELETE_FILE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(AGENT_IMAGER_DELETE_FILE_ITEM, AGENT_IMAGER_DELETE_FILE_ITEM_NAME, "File name", "");
		// -------------------------------------------------------------------------------- Disk usage
		AGENT_IMAGER_DISK_USAGE_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_IMAGER_DISK_USAGE_PROPERTY_NAME, "Agent", "Disk usage", INDIGO_IDLE_STATE, INDIGO_RO_PERM, 3);
		if (AGENT_IMAGER_DISK_USAGE_PROPERTY == NULL)
			return INDIGO_FAILED;
		indigo_init_number_item(AGENT_IMAGER_DISK_USAGE_TOTAL_ITEM, AGENT_IMAGER_DISK_USAGE_TOTAL_ITEM_NAME, "Total (MB)", 0, 100000, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_DISK_USAGE_USED_ITEM, AGENT_IMAGER_DISK_USAGE_USED_ITEM_NAME, "Used (MB)", 0, 100000, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_DISK_USAGE_FREE_ITEM, AGENT_IMAGER_DISK_USAGE_FREE_ITEM_NAME, "Free (MB)", 0, 100000, 0, 0);
		snprintf(AGENT_IMAGER_DISK_USAGE_FREE_ITEM->number.format, INDIGO_VALUE_SIZE, "%%.%df", 3);
		snprintf(AGENT_IMAGER_DISK_USAGE_USED_ITEM->number.format, INDIGO_VALUE_SIZE, "%%.%df", 3);
		snprintf(AGENT_IMAGER_DISK_USAGE_TOTAL_ITEM->number.format, INDIGO_VALUE_SIZE, "%%.%df", 3);
		// -------------------------------------------------------------------------------- Wheel helpers
		AGENT_WHEEL_FILTER_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_WHEEL_FILTER_PROPERTY_NAME, "Agent", "Selected filter", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, FILTER_SLOT_COUNT);
		if (AGENT_WHEEL_FILTER_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		for (int i = 0; i < FILTER_SLOT_COUNT; i++) {
			char name[8], label[32];
			sprintf(name, "%d", i + 1);
			sprintf(label, "Filter #%d", i + 1);
			indigo_init_switch_item(AGENT_WHEEL_FILTER_PROPERTY->items + i, name, label, false);
		}
		AGENT_WHEEL_FILTER_PROPERTY->count = 0;
		// -------------------------------------------------------------------------------- Focuser helpers
		AGENT_FOCUSER_CONTROL_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_FOCUSER_CONTROL_PROPERTY_NAME, "Agent", "Focus", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 2);
		if (AGENT_FOCUSER_CONTROL_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_FOCUSER_FOCUS_IN_ITEM, AGENT_FOCUSER_FOCUS_IN_ITEM_NAME, "Focus in", false);
		indigo_init_switch_item(AGENT_FOCUSER_FOCUS_OUT_ITEM, AGENT_FOCUSER_FOCUS_OUT_ITEM_NAME, "Focus out", false);
		// -------------------------------------------------------------------------------- Detected stars
		AGENT_IMAGER_STARS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_IMAGER_STARS_PROPERTY_NAME, "Agent", "Stars", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, MAX_STAR_COUNT + 1);
		if (AGENT_IMAGER_STARS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		AGENT_IMAGER_STARS_PROPERTY->count = 1;
		indigo_init_switch_item(AGENT_IMAGER_STARS_REFRESH_ITEM, AGENT_IMAGER_STARS_REFRESH_ITEM_NAME, "Refresh", false);
		// -------------------------------------------------------------------------------- Selected star
		AGENT_IMAGER_SELECTION_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_IMAGER_SELECTION_PROPERTY_NAME, "Agent", "Selection", INDIGO_OK_STATE, INDIGO_RW_PERM, 11 + 2 * INDIGO_MAX_MULTISTAR_COUNT);
		if (AGENT_IMAGER_SELECTION_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_IMAGER_SELECTION_RADIUS_ITEM, AGENT_IMAGER_SELECTION_RADIUS_ITEM_NAME, "Radius (px)", 1, 75, 1, 12);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_SUBFRAME_ITEM, AGENT_IMAGER_SELECTION_SUBFRAME_ITEM_NAME, "Subframe", 0, 10, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM, AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM_NAME, "Include left (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM, AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM_NAME, "Include top (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM, AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM_NAME, "Include width (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM, AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM_NAME, "Include height (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM, AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM_NAME, "Exclude left (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM, AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM_NAME, "Exclude top (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM, AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM_NAME, "Exclude width (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM, AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM_NAME, "Exclude height (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM, AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM_NAME, "Maximum number of stars", 1, INDIGO_MAX_MULTISTAR_COUNT, 1, 1);
		for (int i = 0; i < INDIGO_MAX_MULTISTAR_COUNT; i++) {
			indigo_item *item_x = AGENT_IMAGER_SELECTION_X_ITEM + 2 * i;
			indigo_item *item_y = AGENT_IMAGER_SELECTION_Y_ITEM + 2 * i;
			char name[INDIGO_NAME_SIZE], label[INDIGO_VALUE_SIZE];
			sprintf(name, i ? "%s_%d" : "%s", AGENT_IMAGER_SELECTION_X_ITEM_NAME, i + 1);
			sprintf(label, i ? "Selection #%d X (px)" : "Selection X (px)", i + 1);
			indigo_init_number_item(item_x, name, label, 0, 0xFFFF, 1, 0);
			sprintf(name, i ? "%s_%d" : "%s", AGENT_IMAGER_SELECTION_Y_ITEM_NAME, i + 1);
			sprintf(label, i ? "Selection #%d Y (px)" : "Selection Y (px)", i + 1);
			indigo_init_number_item(item_y, name, label, 0, 0xFFFF, 1, 0);
		}
		AGENT_IMAGER_SELECTION_PROPERTY->count = 13;

		// -------------------------------------------------------------------------------- Spikes generated by bahtinov mask
		AGENT_IMAGER_SPIKES_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_IMAGER_SPIKES_PROPERTY_NAME, "Agent", "Bahtinov spikes", INDIGO_OK_STATE, INDIGO_RO_PERM, 6);
		if (AGENT_IMAGER_SPIKES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_IMAGER_SPIKE_1_RHO_ITEM, AGENT_IMAGER_SPIKE_1_RHO_ITEM_NAME, "Spike #1 ρ (px)", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_SPIKE_1_THETA_ITEM, AGENT_IMAGER_SPIKE_1_THETA_ITEM_NAME, "Spike #1 θ (px)", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_SPIKE_2_RHO_ITEM, AGENT_IMAGER_SPIKE_2_RHO_ITEM_NAME, "Spike #2 ρ (px)", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_SPIKE_2_THETA_ITEM, AGENT_IMAGER_SPIKE_2_THETA_ITEM_NAME, "Spike #2 θ (px)", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_SPIKE_3_RHO_ITEM, AGENT_IMAGER_SPIKE_3_RHO_ITEM_NAME, "Spike #3 ρ (px)", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_SPIKE_3_THETA_ITEM, AGENT_IMAGER_SPIKE_3_THETA_ITEM_NAME, "Spike #3 θ (px)", 0, 0xFFFFFFFF, 0, 0);

		// -------------------------------------------------------------------------------- Focusing stats
		AGENT_IMAGER_STATS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_IMAGER_STATS_PROPERTY_NAME, "Agent", "Statistics", INDIGO_OK_STATE, INDIGO_RO_PERM, 21 + INDIGO_MAX_MULTISTAR_COUNT - 1);
		if (AGENT_IMAGER_STATS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_IMAGER_STATS_EXPOSURE_ITEM, AGENT_IMAGER_STATS_EXPOSURE_ITEM_NAME, "Exposure remaining (s)", 0, 3600, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_DELAY_ITEM, AGENT_IMAGER_STATS_DELAY_ITEM_NAME, "Delay remaining (s)", 0, 3600, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_FRAME_ITEM, AGENT_IMAGER_STATS_FRAME_ITEM_NAME, "Current frame", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_FRAMES_ITEM, AGENT_IMAGER_STATS_FRAMES_ITEM_NAME, "Frame count", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_BATCH_INDEX_ITEM, AGENT_IMAGER_STATS_BATCH_INDEX_ITEM_NAME, "Current batch index", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_BATCH_ITEM, AGENT_IMAGER_STATS_BATCH_ITEM_NAME, "Current batch", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_BATCHES_ITEM, AGENT_IMAGER_STATS_BATCHES_ITEM_NAME, "Batch count", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_PHASE_ITEM, AGENT_IMAGER_STATS_PHASE_ITEM_NAME, "Batch phase", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_DRIFT_X_ITEM, AGENT_IMAGER_STATS_DRIFT_X_ITEM_NAME, "Drift X", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_DRIFT_Y_ITEM, AGENT_IMAGER_STATS_DRIFT_Y_ITEM_NAME, "Drift Y", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_DITHERING_ITEM, AGENT_IMAGER_STATS_DITHERING_ITEM_NAME, "Dithering RMSE", 0, 0xFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_FOCUS_OFFSET_ITEM, AGENT_IMAGER_STATS_FOCUS_OFFSET_ITEM_NAME, "Autofocus offset", -0xFFFF, 0xFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_FOCUS_POSITION_ITEM, AGENT_IMAGER_STATS_FOCUS_POSITION_ITEM_NAME, "Focuser position", -0xFFFFFF, 0xFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM, AGENT_IMAGER_STATS_RMS_CONTRAST_ITEM_NAME, "RMS contrast", 0, 1, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM, AGENT_IMAGER_STATS_FOCUS_DEVIATION_ITEM_NAME, "Best focus deviation (%)", -100, 100, 0, 100);
		indigo_init_number_item(AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM, AGENT_IMAGER_STATS_FRAMES_TO_DITHERING_ITEM_NAME, "Frames to dithering", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_BAHTINOV_ITEM, AGENT_IMAGER_STATS_BAHTINOV_ITEM_NAME, "Bahtinov mask focus error", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM, AGENT_IMAGER_STATS_MAX_STARS_TO_USE_ITEM_NAME, "Maximum number of stars to use", 0, 0xFFFFFFFF, 0, AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value);
		indigo_init_number_item(AGENT_IMAGER_STATS_PEAK_ITEM, AGENT_IMAGER_STATS_PEAK_ITEM_NAME, "Peak", 0, 0xFFFF, 0, 0);
		indigo_init_number_item(AGENT_IMAGER_STATS_FWHM_ITEM, AGENT_IMAGER_STATS_FWHM_ITEM_NAME, "FWHM", 0, 0xFFFF, 0, 0);
		// initialize HFD stats
		for (int i = 0; i < INDIGO_MAX_MULTISTAR_COUNT; i++) {
			indigo_item *item = AGENT_IMAGER_STATS_HFD_ITEM + i;
			char name[INDIGO_NAME_SIZE], label[INDIGO_VALUE_SIZE];
			sprintf(name, i ? "%s_%d" : "%s", AGENT_IMAGER_STATS_HFD_ITEM_NAME, i + 1);
			sprintf(label, i ? "HFD #%d" : "HFD", i + 1);
			indigo_init_number_item(item, name, label, 0, 0xFFFF, 1, 0);
		}
		AGENT_IMAGER_STATS_PROPERTY->count = 21;
		// -------------------------------------------------------------------------------- Breakpoint support
		AGENT_IMAGER_BREAKPOINT_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_IMAGER_BREAKPOINT_PROPERTY_NAME, MAIN_GROUP, "Breakpoints", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 6);
		if (AGENT_IMAGER_BREAKPOINT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_IMAGER_BREAKPOINT_PRE_BATCH_ITEM, AGENT_IMAGER_BREAKPOINT_PRE_BATCH_ITEM_NAME, "Pre-batch", false);
		indigo_init_switch_item(AGENT_IMAGER_BREAKPOINT_PRE_CAPTURE_ITEM, AGENT_IMAGER_BREAKPOINT_PRE_CAPTURE_ITEM_NAME, "Pre-capture", false);
		indigo_init_switch_item(AGENT_IMAGER_BREAKPOINT_POST_CAPTURE_ITEM, AGENT_IMAGER_BREAKPOINT_POST_CAPTURE_ITEM_NAME, "Post-capture", false);
		indigo_init_switch_item(AGENT_IMAGER_BREAKPOINT_PRE_DELAY_ITEM, AGENT_IMAGER_BREAKPOINT_PRE_DELAY_ITEM_NAME, "Pre-delay", false);
		indigo_init_switch_item(AGENT_IMAGER_BREAKPOINT_POST_DELAY_ITEM, AGENT_IMAGER_BREAKPOINT_POST_DELAY_ITEM_NAME, "Post-delay", false);
		indigo_init_switch_item(AGENT_IMAGER_BREAKPOINT_POST_BATCH_ITEM, AGENT_IMAGER_BREAKPOINT_POST_BATCH_ITEM_NAME, "Post-batch", false);
		AGENT_IMAGER_RESUME_CONDITION_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_IMAGER_RESUME_CONDITION_PROPERTY_NAME, MAIN_GROUP, "Breakpoint resume condition", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (AGENT_IMAGER_RESUME_CONDITION_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_IMAGER_RESUME_CONDITION_TRIGGER_ITEM, AGENT_IMAGER_RESUME_CONDITION_TRIGGER_ITEM_NAME, "Trigger/manual", true);
		indigo_init_switch_item(AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM, AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM_NAME, "Barrier", false);
		AGENT_IMAGER_BARRIER_STATE_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_IMAGER_BARRIER_STATE_PROPERTY_NAME, MAIN_GROUP, "Breakpoint barrier state", INDIGO_OK_STATE, 0);
		if (AGENT_IMAGER_BARRIER_STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		// --------------------------------------------------------------------------------
		DEVICE_PRIVATE_DATA->bin_x = DEVICE_PRIVATE_DATA->bin_y = 1;
		CONNECTION_PROPERTY->hidden = true;
		ADDITIONAL_INSTANCES_PROPERTY->hidden = device->base_device != NULL;
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->mutex, NULL);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->barrier_mutex, NULL);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->last_image_mutex, NULL);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->disk_usage_mutex, NULL);
		indigo_load_properties(device, false);
		indigo_execute_handler(device, disk_usage_timer_callback);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return agent_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (client != NULL && client == FILTER_DEVICE_CONTEXT->client) {
		return INDIGO_OK;
	}
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_BATCH_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_FOCUS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_FOCUS_FAILURE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_DELETE_FILE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_DISK_USAGE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_CAPTURE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_START_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PAUSE_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_ABORT_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PROCESS_FEATURES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_STARS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_SELECTION_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_STATS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_SPIKES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_BREAKPOINT_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_RESUME_CONDITION_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_IMAGER_BARRIER_STATE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_WHEEL_FILTER_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_FOCUSER_CONTROL_PROPERTY);
	return indigo_filter_enumerate_properties(device, client, property);
}

static void additional_instances_handler(indigo_device *device) {
	// Read before the change below makes ADDITIONAL_INSTANCES OK, a request accepted after it sets the flag again.
	bool restoring = DEVICE_PRIVATE_DATA->instances_restoring;
	if (indigo_filter_change_property(device, NULL, ADDITIONAL_INSTANCES_PROPERTY) == INDIGO_OK && !restoring) {
		save_config(device);
	}
}

static indigo_result agent_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match(FILTER_CCD_LIST_PROPERTY, property)) {
// -------------------------------------------------------------------------------- FILTER_CCD_LIST_PROPERTY
		if (!FILTER_DEVICE_CONTEXT->running_process) {
			bool reset_selection = true;
			for (int i = 0; i < property->count; i++) {
				if (property->items[i].sw.value) {
					for (int j = 0; j < FILTER_CCD_LIST_PROPERTY->count; j++) {
						if (FILTER_CCD_LIST_PROPERTY->items[j].sw.value) {
							if (!strcmp(property->items[i].name, FILTER_CCD_LIST_PROPERTY->items[j].name))
								reset_selection = false;
							break;
						}
					}
				}
			}
			if (reset_selection) {
				for (int i = 0; i < AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
					indigo_item *item_x = AGENT_IMAGER_SELECTION_X_ITEM + 2 * i;
					indigo_item *item_y = AGENT_IMAGER_SELECTION_Y_ITEM + 2 * i;
					item_x->number.target = item_x->number.value = 0;
					item_y->number.target = item_y->number.value = 0;
				}
				indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
			}
		}
	} else if (indigo_property_match(AGENT_IMAGER_BATCH_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_IMAGER_BATCH
		indigo_property_copy_values(AGENT_IMAGER_BATCH_PROPERTY, property, false);
		AGENT_IMAGER_BATCH_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_IMAGER_BATCH_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_IMAGER_FOCUS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_IMAGER_FOCUS
		double initial_step = AGENT_IMAGER_FOCUS_INITIAL_ITEM->number.value; // temporary solution
		double final_step = AGENT_IMAGER_FOCUS_FINAL_ITEM->number.value;
		double iterative_initial_step = AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM->number.value;
		double iterative_final_step = AGENT_IMAGER_FOCUS_ITERATIVE_FINAL_ITEM->number.value;
		double ucurve_step = AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM->number.value;
		indigo_property_copy_values(AGENT_IMAGER_FOCUS_PROPERTY, property, false);
		if (AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM->number.value != iterative_initial_step || AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM->number.value != ucurve_step) {
			// ignore
		} else if (AGENT_IMAGER_FOCUS_INITIAL_ITEM->number.value != initial_step) {
			AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM->number.target = AGENT_IMAGER_FOCUS_ITERATIVE_INITIAL_ITEM->number.value = AGENT_IMAGER_FOCUS_INITIAL_ITEM->number.target;
			AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM->number.target = AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM->number.value = AGENT_IMAGER_FOCUS_INITIAL_ITEM->number.target;
		}
		if (AGENT_IMAGER_FOCUS_ITERATIVE_FINAL_ITEM->number.value != iterative_final_step) {
			// ignore
		} else if (AGENT_IMAGER_FOCUS_FINAL_ITEM->number.value != final_step) {
			AGENT_IMAGER_FOCUS_ITERATIVE_FINAL_ITEM->number.target = AGENT_IMAGER_FOCUS_ITERATIVE_FINAL_ITEM->number.value = AGENT_IMAGER_FOCUS_FINAL_ITEM->number.target;
		}
		indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_BACKLASH_PROPERTY_NAME, FOCUSER_BACKLASH_ITEM_NAME, AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value);
		AGENT_IMAGER_FOCUS_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_IMAGER_FOCUS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_IMAGER_FOCUS_FAILURE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_IMAGER_FOCUS_FAILURE
		indigo_property_copy_values(AGENT_IMAGER_FOCUS_FAILURE_PROPERTY, property, false);
		AGENT_IMAGER_FOCUS_FAILURE_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_IMAGER_FOCUS_FAILURE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_IMAGER_FOCUS_ESTIMATOR
		if (FILTER_DEVICE_CONTEXT->running_process && !AGENT_IMAGER_START_PREVIEW_ITEM->sw.value) {
			indigo_update_property(device, AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY, "Warning: Focus estimator can not be changed while process is running!");
			return INDIGO_OK;
		}
		indigo_property_copy_values(AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY, property, false);
		DEVICE_PRIVATE_DATA->use_hfd_estimator = false;
		DEVICE_PRIVATE_DATA->use_rms_estimator = false;
		DEVICE_PRIVATE_DATA->use_bahtinov_estimator = false;
		DEVICE_PRIVATE_DATA->use_ucurve_focusing = false;
		DEVICE_PRIVATE_DATA->use_iterative_focusing = false;
		if (AGENT_IMAGER_FOCUS_ESTIMATOR_UCURVE_ITEM->sw.value) {
			DEVICE_PRIVATE_DATA->use_hfd_estimator = true;
			DEVICE_PRIVATE_DATA->use_ucurve_focusing = true;
		} else if (AGENT_IMAGER_FOCUS_ESTIMATOR_HFD_PEAK_ITEM->sw.value) {
			DEVICE_PRIVATE_DATA->use_hfd_estimator = true;
			DEVICE_PRIVATE_DATA->use_iterative_focusing = true;
		} else if (AGENT_IMAGER_FOCUS_ESTIMATOR_RMS_CONTRAST_ITEM->sw.value) {
			DEVICE_PRIVATE_DATA->use_rms_estimator = true;
			DEVICE_PRIVATE_DATA->use_iterative_focusing = true;
		} else if (AGENT_IMAGER_FOCUS_ESTIMATOR_BAHTINOV_ITEM->sw.value) {
			DEVICE_PRIVATE_DATA->use_bahtinov_estimator = true;
			DEVICE_PRIVATE_DATA->use_iterative_focusing = true;
		}
		AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY->state = INDIGO_OK_STATE;
		adjust_stats_max_stars_to_use(device);
		clear_stats(device);
		save_config(device);
		indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_IMAGER_STARS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_IMAGER_STARS
		if (FILTER_DEVICE_CONTEXT->running_process || AGENT_IMAGER_STARS_PROPERTY->state == INDIGO_BUSY_STATE) {
			indigo_update_property(device, AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY, "Warning: Star list can not be changed while process is running!");
			return INDIGO_OK;
		}
		indigo_property_copy_values(AGENT_IMAGER_STARS_PROPERTY, property, false);
		if (AGENT_IMAGER_STARS_REFRESH_ITEM->sw.value) {
			AGENT_IMAGER_STARS_REFRESH_ITEM->sw.value = false;
			AGENT_IMAGER_STARS_PROPERTY->state = INDIGO_BUSY_STATE;
			indigo_update_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
			indigo_set_timer(device, 0, find_stars_process, NULL);
		} else {
			for (int i = 1; i < AGENT_IMAGER_STARS_PROPERTY->count; i++) {
				if (AGENT_IMAGER_STARS_PROPERTY->items[i].sw.value) {
					int j = atoi(AGENT_IMAGER_STARS_PROPERTY->items[i].name);
					AGENT_IMAGER_SELECTION_X_ITEM->number.target = AGENT_IMAGER_SELECTION_X_ITEM->number.value = DEVICE_PRIVATE_DATA->stars[j].x;
					AGENT_IMAGER_SELECTION_Y_ITEM->number.target = AGENT_IMAGER_SELECTION_Y_ITEM->number.value = DEVICE_PRIVATE_DATA->stars[j].y;
					indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
					AGENT_IMAGER_STARS_PROPERTY->items[i].sw.value = false;
				}
			}
			AGENT_IMAGER_STARS_PROPERTY->state = INDIGO_OK_STATE;
		}
		indigo_update_property(device, AGENT_IMAGER_STARS_PROPERTY, NULL);
	} else if (indigo_property_match(AGENT_IMAGER_SELECTION_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_IMAGER_SELECTION
		if (FILTER_DEVICE_CONTEXT->running_process && !AGENT_IMAGER_START_PREVIEW_ITEM->sw.value) {
			indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, "Warning: Selection can not be changed while process is running!");
			return INDIGO_OK;
		}
		int count = (int)AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value;
		double include_left = AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value;
		double include_top = AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value;
		double include_width = AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value;
		double include_height = AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value;
		double exclude_left = AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value;
		double exclude_top = AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value;
		double exclude_width = AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value;
		double exclude_height = AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value;
		indigo_property_copy_values(AGENT_IMAGER_SELECTION_PROPERTY, property, false);
		bool force = include_left != AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value || include_top != AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value || include_width != AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value || include_height != AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value || exclude_left != AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value|| exclude_top != AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value || exclude_width != AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value || exclude_height != AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value;
		validate_include_region(device, force);
		AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value = AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.target = (int)AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.target;
		if (count != AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value) {
			indigo_delete_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
			indigo_delete_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
			AGENT_IMAGER_SELECTION_PROPERTY->count = (int)((AGENT_IMAGER_SELECTION_X_ITEM - AGENT_IMAGER_SELECTION_PROPERTY->items) + 2 * AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value);
			for (int i = 0; i < AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
				indigo_item *item_x = AGENT_IMAGER_SELECTION_X_ITEM + 2 * i;
				indigo_item *item_y = AGENT_IMAGER_SELECTION_Y_ITEM + 2 * i;
				item_x->number.value = item_x->number.target = 0;
				item_y->number.value = item_y->number.target = 0;
			}
			adjust_stats_max_stars_to_use(device);
			for (int i = 0; i < INDIGO_MAX_MULTISTAR_COUNT; i++) {
				AGENT_IMAGER_STATS_HFD_ITEM[i].number.value = 0;
			}
			AGENT_IMAGER_STATS_PROPERTY->count = (int)((AGENT_IMAGER_STATS_HFD_ITEM - AGENT_IMAGER_STATS_PROPERTY->items) + AGENT_IMAGER_SELECTION_STAR_COUNT_ITEM->number.value);
			indigo_define_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
			indigo_define_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
		}
		clear_stats(device);
		save_config(device);
		AGENT_IMAGER_SELECTION_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
	} else if (indigo_property_match(AGENT_IMAGER_CAPTURE_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_IMAGER_CAPTURE
		if (AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE || AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			indigo_property_copy_values(AGENT_IMAGER_CAPTURE_PROPERTY, property, false);
			AGENT_IMAGER_CAPTURE_PROPERTY->state = INDIGO_BUSY_STATE;
			DEVICE_PRIVATE_DATA->capture_aborted = false;
			if (INDIGO_FILTER_CCD_SELECTED) {
				indigo_update_property(device, AGENT_IMAGER_CAPTURE_PROPERTY, NULL);
				indigo_set_timer(device, 0, capture, NULL);
			} else {
				AGENT_IMAGER_CAPTURE_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_update_property(device, AGENT_IMAGER_CAPTURE_PROPERTY, "No imager camera is selected");
			}
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_START_PROCESS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_START_PROCESS
		if (AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && AGENT_IMAGER_STARS_PROPERTY->state != INDIGO_BUSY_STATE && AGENT_IMAGER_CAPTURE_PROPERTY->state != INDIGO_BUSY_STATE) {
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
			AGENT_PAUSE_PROCESS_ITEM->sw.value = AGENT_PAUSE_PROCESS_WAIT_ITEM->sw.value = AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM->sw.value = false;
			AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_PAUSE_PROCESS_PROPERTY, NULL);
			AGENT_ABORT_PROCESS_ITEM->sw.value = false;
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
			if (AGENT_RESET_ITEM->sw.value) {
				factory_reset(device);
				AGENT_RESET_ITEM->sw.value = false;
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Reset to defaults");
				return INDIGO_OK;
			} else if (AGENT_IMAGER_CLEAR_SELECTION_ITEM->sw.value) {
				indigo_set_timer(device, 0, clear_selection_process, NULL);
			} else if (INDIGO_FILTER_CCD_SELECTED) {
				if (AGENT_IMAGER_START_PREVIEW_1_ITEM->sw.value) {
					if (DEVICE_PRIVATE_DATA->use_bahtinov_estimator && (DEVICE_PRIVATE_DATA->frame[2] > MAX_BAHTINOV_FRAME_SIZE || DEVICE_PRIVATE_DATA->frame[3] > MAX_BAHTINOV_FRAME_SIZE)) {
						indigo_send_message(device, BUSY_PROPERTY, "Bahtinov focus estimator can't process frames larger than %d x %d pixels", MAX_BAHTINOV_FRAME_SIZE, MAX_BAHTINOV_FRAME_SIZE);
					}
					indigo_set_timer(device, 0, preview_1_process, NULL);
				} else if (AGENT_IMAGER_START_PREVIEW_ITEM->sw.value) {
					if (DEVICE_PRIVATE_DATA->use_bahtinov_estimator && (DEVICE_PRIVATE_DATA->frame[2] > MAX_BAHTINOV_FRAME_SIZE || DEVICE_PRIVATE_DATA->frame[3] > MAX_BAHTINOV_FRAME_SIZE)) {
						indigo_send_message(device, BUSY_PROPERTY, "Bahtinov focus estimator can't process frames larger than %d x %d pixels", MAX_BAHTINOV_FRAME_SIZE, MAX_BAHTINOV_FRAME_SIZE);
					}
					indigo_set_timer(device, 0, preview_process, NULL);
				} else if (AGENT_IMAGER_START_EXPOSURE_ITEM->sw.value && !AGENT_IMAGER_MACRO_MODE_FEATURE_ITEM->sw.value) {
					indigo_set_timer(device, 0, exposure_batch_process, NULL);
				} else if (AGENT_IMAGER_START_STREAMING_ITEM->sw.value) {
					indigo_set_timer(device, 0, streaming_batch_process, NULL);
				} else if (INDIGO_FILTER_FOCUSER_SELECTED) {
					if (AGENT_IMAGER_START_FOCUSING_ITEM->sw.value) {
						if (DEVICE_PRIVATE_DATA->use_bahtinov_estimator && (DEVICE_PRIVATE_DATA->frame[2] > MAX_BAHTINOV_FRAME_SIZE || DEVICE_PRIVATE_DATA->frame[3] > MAX_BAHTINOV_FRAME_SIZE)) {
							indigo_send_message(device, BUSY_PROPERTY, "Bahtinov focus estimator can't process frames larger than %d x %d pixels", MAX_BAHTINOV_FRAME_SIZE, MAX_BAHTINOV_FRAME_SIZE);
						}
						indigo_set_timer(device, 0, autofocus_process, NULL);
					} else if (AGENT_IMAGER_START_EXPOSURE_ITEM->sw.value && AGENT_IMAGER_MACRO_MODE_FEATURE_ITEM->sw.value) {
						indigo_set_timer(device, 0, bracketing_batch_process, NULL);
					}
				} else {
					AGENT_IMAGER_START_PREVIEW_1_ITEM->sw.value = AGENT_IMAGER_START_PREVIEW_ITEM->sw.value = AGENT_IMAGER_START_EXPOSURE_ITEM->sw.value = AGENT_IMAGER_START_STREAMING_ITEM->sw.value = AGENT_IMAGER_START_FOCUSING_ITEM->sw.value = AGENT_IMAGER_CLEAR_SELECTION_ITEM->sw.value = false;
					AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
					indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "No focuser is selected");
				}
			} else {
				AGENT_IMAGER_START_PREVIEW_1_ITEM->sw.value = AGENT_IMAGER_START_PREVIEW_ITEM->sw.value = AGENT_IMAGER_START_EXPOSURE_ITEM->sw.value = AGENT_IMAGER_START_STREAMING_ITEM->sw.value = AGENT_IMAGER_START_FOCUSING_ITEM->sw.value = AGENT_IMAGER_CLEAR_SELECTION_ITEM->sw.value = false;
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "No imager camera is selected");
			}
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_PAUSE_PROCESS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_PAUSE_PROCESS
		if (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			indigo_property_copy_values(AGENT_PAUSE_PROCESS_PROPERTY, property, false);
			if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				AGENT_PAUSE_PROCESS_ITEM->sw.value = AGENT_PAUSE_PROCESS_WAIT_ITEM->sw.value = AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM->sw.value = false;
				AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			} else {
				if (AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM->sw.value) {
					AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM->sw.value = false; // can be only cleared when set by agent
				} else {
					AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
					if (AGENT_PAUSE_PROCESS_ITEM->sw.value) {
						abort_process(device);
					}
				}
			}
		} else {
			AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		indigo_update_property(device, AGENT_PAUSE_PROCESS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_ABORT_PROCESS_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_ABORT_PROCESS
		indigo_property_copy_values(AGENT_ABORT_PROCESS_PROPERTY, property, false);
		if (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE || AGENT_IMAGER_STARS_PROPERTY->state == INDIGO_BUSY_STATE) {
			if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				AGENT_PAUSE_PROCESS_ITEM->sw.value = AGENT_PAUSE_PROCESS_WAIT_ITEM->sw.value = false;
				AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_update_property(device, AGENT_PAUSE_PROCESS_PROPERTY, NULL);
			}
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
		} else {
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		}
		abort_process(device);
		AGENT_ABORT_PROCESS_ITEM->sw.value = false;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_PROCESS_FEATURES_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_PROCESS_FEATURES
		indigo_property_copy_values(AGENT_PROCESS_FEATURES_PROPERTY, property, false);
		AGENT_PROCESS_FEATURES_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_PROCESS_FEATURES_PROPERTY, NULL);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- AGENT_IMAGER_DOWNLOAD_FILE
	} else if (indigo_property_match(AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY, property)) {
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
		indigo_property_copy_values(AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY, property, false);
		AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY, NULL);
		AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY, NULL);
		AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY->state = INDIGO_ALERT_STATE;
		for (int i = 1; i < AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count; i++) {
			indigo_item *item = AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->items + i;
			// only a listed relative name is accepted, its file is the full path kept with the list
			if (!strcmp(item->name, AGENT_IMAGER_DOWNLOAD_FILE_ITEM->text.value) && is_download_name(AGENT_IMAGER_DOWNLOAD_FILE_ITEM->text.value)) {
				const char *file_name = DEVICE_PRIVATE_DATA->download_paths[i - 1];
				struct stat file_stat;
				if (stat(file_name, &file_stat) < 0 || file_stat.st_size == 0) {
					break;
				}
				/* allocate 5% more mem to accomodate size fluctuation of the compressed images
				   and reallocate smaller buffer only if the next image is more than 50% smaller
				*/
				size_t malloc_size = (size_t)(1.05 * file_stat.st_size);
				if (DEVICE_PRIVATE_DATA->image_buffer && (DEVICE_PRIVATE_DATA->image_buffer_size < file_stat.st_size || DEVICE_PRIVATE_DATA->image_buffer_size > 2 * file_stat.st_size)) {
					DEVICE_PRIVATE_DATA->image_buffer = indigo_safe_realloc(DEVICE_PRIVATE_DATA->image_buffer, malloc_size);
					DEVICE_PRIVATE_DATA->image_buffer_size = malloc_size;
				} else if (DEVICE_PRIVATE_DATA->image_buffer == NULL){
					DEVICE_PRIVATE_DATA->image_buffer = indigo_safe_malloc(malloc_size);
					DEVICE_PRIVATE_DATA->image_buffer_size = malloc_size;
				}
				indigo_uni_handle *handle = indigo_uni_open_file(file_name, -INDIGO_LOG_TRACE);
				if (handle == NULL) {
					break;
				}
				long result = indigo_uni_read(handle, AGENT_IMAGER_DOWNLOAD_IMAGE_ITEM->blob.value = DEVICE_PRIVATE_DATA->image_buffer, AGENT_IMAGER_DOWNLOAD_IMAGE_ITEM->blob.size = file_stat.st_size);
				indigo_uni_close(&handle);
				if (result == -1) {
					break;
				}
				*AGENT_IMAGER_DOWNLOAD_IMAGE_ITEM->blob.url = 0;
				*AGENT_IMAGER_DOWNLOAD_IMAGE_ITEM->blob.format = 0;
				char *file_type = strrchr(file_name, '.');
				if (file_type) {
					strcpy(AGENT_IMAGER_DOWNLOAD_IMAGE_ITEM->blob.format, file_type);
				}
				AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY->state = INDIGO_OK_STATE;
				AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY->state = INDIGO_OK_STATE;
				break;
			}
		}
		indigo_update_property(device, AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY, NULL);
		indigo_update_property(device, AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY, NULL);
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- AGENT_IMAGER_DELETE_FILE
	} else if (indigo_property_match(AGENT_IMAGER_DELETE_FILE_PROPERTY, property)) {
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
		indigo_property_copy_values(AGENT_IMAGER_DELETE_FILE_PROPERTY, property, false);
		AGENT_IMAGER_DELETE_FILE_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_IMAGER_DELETE_FILE_PROPERTY, NULL);
		AGENT_IMAGER_DELETE_FILE_PROPERTY->state = INDIGO_ALERT_STATE;
		for (int i = 1; i < AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count; i++) {
			indigo_item *item = AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->items + i;
			// only a listed relative name is accepted, its file is the full path kept with the list
			if (!strcmp(item->name, AGENT_IMAGER_DELETE_FILE_ITEM->text.value) && is_download_name(AGENT_IMAGER_DELETE_FILE_ITEM->text.value)) {
				const char *file_name = DEVICE_PRIVATE_DATA->download_paths[i - 1];
				struct stat file_stat;
				if (stat(file_name, &file_stat) < 0) {
					break;
				}
				indigo_update_property(device, AGENT_IMAGER_DELETE_FILE_PROPERTY, NULL);
				if (!indigo_uni_remove(file_name)) {
					break;
				}
				remove_empty_download_folders(device, item->name);
				AGENT_IMAGER_DELETE_FILE_PROPERTY->state = INDIGO_OK_STATE;
				break;
			}
		}
		setup_download(device);
		indigo_update_property(device, AGENT_IMAGER_DELETE_FILE_PROPERTY, NULL);
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_IMAGER_DOWNLOAD_FILES
		indigo_property_copy_values(AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, property, false);
		if (AGENT_IMAGER_DOWNLOAD_FILES_REFRESH_ITEM->sw.value) {
			AGENT_IMAGER_DOWNLOAD_FILES_REFRESH_ITEM->sw.value = false;
			pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
			setup_download(device);
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		} else {
			pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
			indigo_update_property(device, AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, NULL);
			for (int i = 1; i < AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->count; i++) {
				indigo_item *item = AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->items + i;
				if (item->sw.value) {
					item->sw.value = false;
					AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY->state = INDIGO_OK_STATE;
					indigo_update_property(device, AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY, NULL);
					pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
					indigo_change_text_property_1_raw(client, device->name, AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY_NAME, AGENT_IMAGER_DOWNLOAD_FILE_ITEM_NAME, item->name);
					return INDIGO_OK;
				}
			}
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		}
		return INDIGO_OK;
	// -------------------------------------------------------------------------------- AGENT_WHEEL_FILTER
	} else if (indigo_property_match(AGENT_WHEEL_FILTER_PROPERTY, property)) {
		DEVICE_PRIVATE_DATA-> current_filter_index = 0;
		DEVICE_PRIVATE_DATA-> requested_filter_index = 0;
		for (int i = 0; i < AGENT_WHEEL_FILTER_PROPERTY->count; i++) {
			if (AGENT_WHEEL_FILTER_PROPERTY->items[i].sw.value) {
				DEVICE_PRIVATE_DATA->current_filter_index = i;
				break;
			}
		}
		indigo_property_copy_values(AGENT_WHEEL_FILTER_PROPERTY, property, false);
		for (int i = 0; i < AGENT_WHEEL_FILTER_PROPERTY->count; i++) {
			if (AGENT_WHEEL_FILTER_PROPERTY->items[i].sw.value) {
				DEVICE_PRIVATE_DATA->requested_filter_index = i;
				break;
			}
		}
		AGENT_WHEEL_FILTER_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_WHEEL_FILTER_PROPERTY,NULL);
		indigo_set_timer(device, 0, filter_handler, NULL);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- AGENT_FOCUSER_CONTROL
	} else if (indigo_property_match(AGENT_FOCUSER_CONTROL_PROPERTY, property)) {
		indigo_property_copy_values(AGENT_FOCUSER_CONTROL_PROPERTY, property, false);
		if (AGENT_FOCUSER_FOCUS_IN_ITEM->sw.value) {
			indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_DIRECTION_PROPERTY_NAME, FOCUSER_DIRECTION_MOVE_INWARD_ITEM_NAME, true);
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_STEPS_PROPERTY_NAME, FOCUSER_STEPS_ITEM_NAME, 65535);
			AGENT_FOCUSER_CONTROL_PROPERTY->state = INDIGO_BUSY_STATE;
		} else if (AGENT_FOCUSER_FOCUS_OUT_ITEM->sw.value) {
			indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_DIRECTION_PROPERTY_NAME, FOCUSER_DIRECTION_MOVE_OUTWARD_ITEM_NAME, true);
			indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_STEPS_PROPERTY_NAME, FOCUSER_STEPS_ITEM_NAME, 65535);
			AGENT_FOCUSER_CONTROL_PROPERTY->state = INDIGO_BUSY_STATE;
		} else {
			indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, FOCUSER_ABORT_MOTION_PROPERTY_NAME, FOCUSER_ABORT_MOTION_ITEM_NAME, true);
			AGENT_FOCUSER_CONTROL_PROPERTY->state = INDIGO_OK_STATE;
		}
		indigo_update_property(device, AGENT_FOCUSER_CONTROL_PROPERTY,NULL);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- AGENT_IMAGER_BREAKPOINT
	} else if (indigo_property_match(AGENT_IMAGER_BREAKPOINT_PROPERTY, property)) {
		indigo_property_copy_values(AGENT_IMAGER_BREAKPOINT_PROPERTY, property, false);
		if (AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value) {
			// On related imager agents duplicate AGENT_IMAGER_BREAKPOINT_PROPERTY
			indigo_property *related_agents_property = FILTER_DEVICE_CONTEXT->filter_related_agent_list_property;
			indigo_property *clone = indigo_init_switch_property(NULL, AGENT_IMAGER_BREAKPOINT_PROPERTY->device, AGENT_IMAGER_BREAKPOINT_PROPERTY->name, NULL, NULL, 0, 0, 0, AGENT_IMAGER_BREAKPOINT_PROPERTY->count);
			memcpy(clone, AGENT_IMAGER_BREAKPOINT_PROPERTY, sizeof(indigo_property) + AGENT_IMAGER_BREAKPOINT_PROPERTY->count * sizeof(indigo_item));
			for (int i = 0; i < related_agents_property->count; i++) {
				indigo_item *item = related_agents_property->items + i;
				if (item->sw.value && !strncmp(item->name, "Imager Agent", 12)) {
					strcpy(clone->device, item->name);
					indigo_change_property(client, clone);
				}
			}
			indigo_release_property(clone);
		}
		AGENT_IMAGER_BREAKPOINT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_IMAGER_BREAKPOINT_PROPERTY, NULL);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- AGENT_IMAGER_RESUME_CONDITION
	} else if (indigo_property_match(AGENT_IMAGER_RESUME_CONDITION_PROPERTY, property)) {
		indigo_property_copy_values(AGENT_IMAGER_RESUME_CONDITION_PROPERTY, property, false);
		if (AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value) {
			// On related imager agents reset AGENT_IMAGER_RESUME_CONDITION_PROPERTY to AGENT_IMAGER_RESUME_CONDITION_TRIGGER_ITEM
			indigo_property *related_agents_property = FILTER_DEVICE_CONTEXT->filter_related_agent_list_property;
			for (int i = 0; i < related_agents_property->count; i++) {
				indigo_item *item = related_agents_property->items + i;
				if (item->sw.value && !strncmp(item->name, "Imager Agent", 12)) {
					indigo_change_switch_property_1(client, item->name, AGENT_IMAGER_RESUME_CONDITION_PROPERTY_NAME, AGENT_IMAGER_RESUME_CONDITION_TRIGGER_ITEM_NAME, true);
				}
			}
		}
		AGENT_IMAGER_RESUME_CONDITION_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_IMAGER_RESUME_CONDITION_PROPERTY, NULL);
		return INDIGO_OK;
		// -------------------------------------------------------------------------------- ADDITIONAL_INSTANCES
	} else if (indigo_property_match(ADDITIONAL_INSTANCES_PROPERTY, property)) {
		if (ADDITIONAL_INSTANCES_PROPERTY->state != INDIGO_BUSY_STATE) {
			// The handler runs after the replay of a configuration load has returned, it must not save for it either.
			DEVICE_PRIVATE_DATA->instances_restoring = DEVICE_PRIVATE_DATA->restoring;
		}
		INDIGO_COPY_VALUES_PROCESS_CHANGE(ADDITIONAL_INSTANCES_PROPERTY, additional_instances_handler);
		return INDIGO_OK;
	} else if (!strcmp(property->device, device->name)) {
		if (!strcmp(property->name, CCD_ABORT_EXPOSURE_PROPERTY_NAME) || !strcmp(property->name, "AUX_1_" CCD_ABORT_EXPOSURE_PROPERTY_NAME)) {
			indigo_item *abort_item = indigo_get_item(property, CCD_ABORT_EXPOSURE_ITEM_NAME);
			if (abort_item && abort_item->sw.value && AGENT_IMAGER_CAPTURE_PROPERTY->state == INDIGO_BUSY_STATE) {
				DEVICE_PRIVATE_DATA->capture_aborted = true;
			}
		} else if (!strcmp(property->name, FOCUSER_BACKLASH_PROPERTY_NAME)) {
			AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value = AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.target = property->items[0].number.value;
			indigo_update_property(device, AGENT_IMAGER_FOCUS_PROPERTY, NULL);
		} else if (!strcmp(property->name, CCD_SET_FITS_HEADER_PROPERTY_NAME)) {
			char *name = NULL;
			char *value = NULL;
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, CCD_SET_FITS_HEADER_KEYWORD_ITEM_NAME)) {
					name = item->text.value;
				} else if (!strcmp(item->name, CCD_SET_FITS_HEADER_VALUE_ITEM_NAME)) {
					value = item->text.value;
				}
			}
		}
	}
	// -------------------------------------------------------------------------------- CONFIG.SAVE
	if (indigo_property_match(CONFIG_PROPERTY, property) && property->type == INDIGO_SWITCH_VECTOR && indigo_switch_match(CONFIG_SAVE_ITEM, property) && CONFIG_PROPERTY->state != INDIGO_BUSY_STATE) {
		/* The generic save writes ADDITIONAL_INSTANCES only and would truncate the file to it, dropping the agent settings. */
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
	/* release a paused process before waiting for the timers to finish, otherwise
	   indigo_cancel_all_timers() deadlocks on a process waiting to be resumed */
	AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
	AGENT_PAUSE_PROCESS_ITEM->sw.value = AGENT_PAUSE_PROCESS_WAIT_ITEM->sw.value = AGENT_PAUSE_PROCESS_AFTER_TRANSIT_ITEM->sw.value = false;
	AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_cancel_pending_handlers(device);
	indigo_cancel_all_timers(device);
	save_config(device);
	indigo_release_property(AGENT_IMAGER_BATCH_PROPERTY);
	indigo_release_property(AGENT_IMAGER_FOCUS_PROPERTY);
	indigo_release_property(AGENT_IMAGER_FOCUS_FAILURE_PROPERTY);
	indigo_release_property(AGENT_IMAGER_FOCUS_ESTIMATOR_PROPERTY);
	indigo_release_property(AGENT_IMAGER_DOWNLOAD_IMAGE_PROPERTY);
	indigo_release_property(AGENT_IMAGER_DOWNLOAD_FILE_PROPERTY);
	indigo_release_property(AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY);
	clear_download_paths(device);
	indigo_release_property(AGENT_IMAGER_DELETE_FILE_PROPERTY);
	indigo_release_property(AGENT_IMAGER_DISK_USAGE_PROPERTY);
	indigo_release_property(AGENT_IMAGER_STARS_PROPERTY);
	indigo_release_property(AGENT_IMAGER_SELECTION_PROPERTY);
	indigo_release_property(AGENT_IMAGER_STATS_PROPERTY);
	indigo_release_property(AGENT_IMAGER_SPIKES_PROPERTY);
	indigo_release_property(AGENT_IMAGER_CAPTURE_PROPERTY);
	indigo_release_property(AGENT_START_PROCESS_PROPERTY);
	indigo_release_property(AGENT_PAUSE_PROCESS_PROPERTY);
	indigo_release_property(AGENT_ABORT_PROCESS_PROPERTY);
	indigo_release_property(AGENT_PROCESS_FEATURES_PROPERTY);
	indigo_release_property(AGENT_IMAGER_BREAKPOINT_PROPERTY);
	indigo_release_property(AGENT_IMAGER_RESUME_CONDITION_PROPERTY);
	indigo_release_property(AGENT_IMAGER_BARRIER_STATE_PROPERTY);
	indigo_release_property(AGENT_WHEEL_FILTER_PROPERTY);
	indigo_release_property(AGENT_FOCUSER_CONTROL_PROPERTY);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->mutex);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->barrier_mutex);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->last_image_mutex);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->disk_usage_mutex);
	indigo_safe_free(DEVICE_PRIVATE_DATA->image_buffer);
	DEVICE_PRIVATE_DATA->image_buffer_size = 0;
	indigo_safe_free(DEVICE_PRIVATE_DATA->last_image);
	DEVICE_PRIVATE_DATA->last_image_size = 0;
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_filter_device_detach(device);
}

// -------------------------------------------------------------------------------- INDIGO agent client implementation

static void snoop_changes(indigo_client *client, indigo_device *device, indigo_property *property) {
	if (!strcmp(property->name, FILTER_CCD_LIST_PROPERTY_NAME)) { // Snoop CCD ...
		if (!INDIGO_FILTER_CCD_SELECTED) {
			DEVICE_PRIVATE_DATA->steps_state = INDIGO_IDLE_STATE;
		}
	} else if (!strcmp(property->name, CCD_EXPOSURE_PROPERTY_NAME)) {
		if (!DEVICE_PRIVATE_DATA->has_camera) {
			DEVICE_PRIVATE_DATA->has_camera = true;
			clear_selection(device);
		}
		if (!CLIENT_PRIVATE_DATA->use_aux_1) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, CCD_EXPOSURE_ITEM_NAME)) {
					DEVICE_PRIVATE_DATA->remaining_exposure_time = item->number.value;
					break;
				}
			}
		}
		DEVICE_PRIVATE_DATA->exposure_state = property->state;
	} else if (!strcmp(property->name, CCD_STREAMING_PROPERTY_NAME)) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, CCD_STREAMING_COUNT_ITEM_NAME)) {
				DEVICE_PRIVATE_DATA->remaining_streaming_count = item->number.value;
				break;
			}
		}
		if (DEVICE_PRIVATE_DATA->streaming_state == INDIGO_BUSY_STATE && property->state != INDIGO_BUSY_STATE) {
			pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
			setup_download(FILTER_CLIENT_CONTEXT->device);
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		}
		DEVICE_PRIVATE_DATA->streaming_state = property->state;
	} else if (!strcmp(property->name, CCD_FRAME_TYPE_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->light_frame = true;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (item->sw.value) {
				DEVICE_PRIVATE_DATA->light_frame = strcmp(item->name, CCD_FRAME_TYPE_LIGHT_ITEM_NAME) == 0;
				break;
			}
		}
	} else if (!strcmp(property->name, CCD_FRAME_PROPERTY_NAME)) {
		if (!DEVICE_PRIVATE_DATA->autosubframing) {
			bool reset_selection = false;
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (strcmp(item->name, CCD_FRAME_LEFT_ITEM_NAME) == 0) {
					if (DEVICE_PRIVATE_DATA->frame[0] != item->number.value) {
						DEVICE_PRIVATE_DATA->frame[0] = item->number.value;
						reset_selection = true;
					}
				} else if (strcmp(item->name, CCD_FRAME_TOP_ITEM_NAME) == 0) {
					if (DEVICE_PRIVATE_DATA->frame[1] != item->number.value) {
						DEVICE_PRIVATE_DATA->frame[1] = item->number.value;
						reset_selection = true;
					}
				} else if (strcmp(item->name, CCD_FRAME_WIDTH_ITEM_NAME) == 0) {
					if (DEVICE_PRIVATE_DATA->frame[2] != item->number.value) {
						DEVICE_PRIVATE_DATA->frame[2] = item->number.value;
						reset_selection = true;
					}
				} else if (strcmp(item->name, CCD_FRAME_HEIGHT_ITEM_NAME) == 0) {
					if (DEVICE_PRIVATE_DATA->frame[3] != item->number.value) {
						DEVICE_PRIVATE_DATA->frame[3] = item->number.value;
						reset_selection = true;
					}
				}
			}
			if (reset_selection) {
				DEVICE_PRIVATE_DATA->last_width = (int)(DEVICE_PRIVATE_DATA->frame[2] / DEVICE_PRIVATE_DATA->bin_x);
				DEVICE_PRIVATE_DATA->last_height = (int)(DEVICE_PRIVATE_DATA->frame[3] / DEVICE_PRIVATE_DATA->bin_y);
				AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = 0;
				if (validate_include_region(device, false)) {
					indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
				}
			}
		}
	} else if (!strcmp(property->name, CCD_LOCAL_MODE_PROPERTY_NAME)) {
		char folder[INDIGO_VALUE_SIZE] = { 0 };
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (strcmp(item->name, CCD_LOCAL_MODE_DIR_ITEM_NAME) == 0) {
				INDIGO_COPY_VALUE(folder, item->text.value);
				break;
			}
		}
		// the root of the list ends with a separator, so a relative name joined to it never names a sibling folder outside DIR
		size_t length = strlen(folder);
		if (length > 0 && folder[length - 1] != INDIGO_PATH_SEPATATOR && folder[length - 1] != '/') {
			if (length + 1 < sizeof(folder)) {
				folder[length] = INDIGO_PATH_SEPATATOR;
				folder[length + 1] = '\0';
			} else {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "'%s' is too long, its files are not listed for download", folder);
				*folder = '\0';
			}
		}
		// only a change of DIR rescans, a change of the other items (OBJECT, PREFIX, ...) doesn't
		if (strcmp(folder, CLIENT_PRIVATE_DATA->current_folder)) {
			pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
			INDIGO_COPY_VALUE(CLIENT_PRIVATE_DATA->current_folder, folder);
			setup_download(FILTER_CLIENT_CONTEXT->device);
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
			update_disk_usage(FILTER_CLIENT_CONTEXT->device);
		}
	} else if (!strcmp(property->name, CCD_IMAGE_FILE_PROPERTY_NAME)) {
		if (property->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->streaming_state != INDIGO_BUSY_STATE) {
			const char *file = "";
			for (int i = 0; i < property->count; i++) {
				if (strcmp(property->items[i].name, CCD_IMAGE_FILE_ITEM_NAME) == 0) {
					file = property->items[i].text.value;
					break;
				}
			}
			// a frame saved under DIR is added to the list, anything else rescans the tree
			pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
			if (property->state != INDIGO_OK_STATE || !add_download_file(FILTER_CLIENT_CONTEXT->device, file)) {
				setup_download(FILTER_CLIENT_CONTEXT->device);
			}
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		}
	} else if (!strcmp(property->name, FILTER_AUX_1_LIST_PROPERTY_NAME)) { // Snoop AUX_1 ...
		if (!INDIGO_FILTER_AUX_1_SELECTED) {
			DEVICE_PRIVATE_DATA->use_aux_1 = false;
		}
	} else if (!strcmp(property->name, "AUX_1_" CCD_EXPOSURE_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->use_aux_1 = true;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, CCD_EXPOSURE_ITEM_NAME)) {
				DEVICE_PRIVATE_DATA->remaining_exposure_time = item->number.value;
				break;
			}
		}
	} else if (!strcmp(property->name, FILTER_FOCUSER_LIST_PROPERTY_NAME)) { // Snoop focuser ...
		if (!INDIGO_FILTER_FOCUSER_SELECTED) {
			DEVICE_PRIVATE_DATA->steps_state = INDIGO_IDLE_STATE;
			DEVICE_PRIVATE_DATA->focuser_position = NAN;
			DEVICE_PRIVATE_DATA->focuser_temperature = NAN;
			DEVICE_PRIVATE_DATA->focuser_has_backlash = false;
			DEVICE_PRIVATE_DATA->focuser_temperature_compensation = false;
		}
	} else if (!strcmp(property->name, FOCUSER_STEPS_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->steps_state = property->state;
	} else if (!strcmp(property->name, FOCUSER_POSITION_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->focuser_position = property->items[0].number.value;
	} else if (!strcmp(property->name, FOCUSER_TEMPERATURE_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->focuser_temperature = property->items[0].number.value;
	} else if (!strcmp(property->name, FOCUSER_MODE_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->focuser_temperature_compensation = false;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, FOCUSER_MODE_AUTOMATIC_ITEM_NAME)) {
				DEVICE_PRIVATE_DATA->focuser_temperature_compensation = item->sw.value;
				break;
			}
		}
	} else if (!strcmp(property->name, FOCUSER_BACKLASH_PROPERTY_NAME)) {
		indigo_device *device = FILTER_CLIENT_CONTEXT->device;
		DEVICE_PRIVATE_DATA->focuser_has_backlash = true;
		AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.value = AGENT_IMAGER_FOCUS_BACKLASH_ITEM->number.target = property->items[0].number.value;
		indigo_update_property(device, AGENT_IMAGER_FOCUS_PROPERTY, NULL);
	} else if (!strcmp(property->name, FILTER_WHEEL_LIST_PROPERTY_NAME)) { // Snoop wheel ...
		if (!INDIGO_FILTER_WHEEL_SELECTED) {
			indigo_delete_property(FILTER_CLIENT_CONTEXT->device, AGENT_WHEEL_FILTER_PROPERTY, NULL);
			// Clear selection, otherwise it can resurface alongside a new one on reattach
			for (int i = 0; i < FILTER_SLOT_COUNT; i++) {
				AGENT_WHEEL_FILTER_PROPERTY->items[i].sw.value = false;
			}
			AGENT_WHEEL_FILTER_PROPERTY->count = 0;
			indigo_define_property(FILTER_CLIENT_CONTEXT->device, AGENT_WHEEL_FILTER_PROPERTY, NULL);
		}
	} else if (!strcmp(property->name, WHEEL_SLOT_NAME_PROPERTY_NAME)) {
		indigo_delete_property(FILTER_CLIENT_CONTEXT->device, AGENT_WHEEL_FILTER_PROPERTY, NULL);
		int count = property->count < FILTER_SLOT_COUNT ? property->count : FILTER_SLOT_COUNT;
		AGENT_WHEEL_FILTER_PROPERTY->count = count;
		for (int i = 0; i < count; i++) {
			strcpy(AGENT_WHEEL_FILTER_PROPERTY->items[i].label, property->items[i].text.value);
		}
		indigo_define_property(FILTER_CLIENT_CONTEXT->device, AGENT_WHEEL_FILTER_PROPERTY, NULL);
	} else if (!strcmp(property->name, WHEEL_SLOT_PROPERTY_NAME)) {
		indigo_device *device = FILTER_CLIENT_CONTEXT->device;
		int value = (int)property->items->number.value;
		if (value) {
			indigo_set_switch(AGENT_WHEEL_FILTER_PROPERTY, AGENT_WHEEL_FILTER_PROPERTY->items + value - 1, true);
		} else {
			indigo_set_switch(AGENT_WHEEL_FILTER_PROPERTY, AGENT_WHEEL_FILTER_PROPERTY->items, false);
		}
		AGENT_WHEEL_FILTER_PROPERTY->state = property->state;
		indigo_update_property(FILTER_CLIENT_CONTEXT->device, AGENT_WHEEL_FILTER_PROPERTY, NULL);
	} else if (!strcmp(property->name, WHEEL_SLOT_OFFSET_PROPERTY_NAME)) { // Snoop filter offsets
		indigo_device *device = FILTER_CLIENT_CONTEXT->device;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			DEVICE_PRIVATE_DATA->filter_offsets[i] = item->number.value;
		}
	} else if (!strcmp(property->name, FILTER_RELATED_AGENT_LIST_PROPERTY_NAME)) { // Snoop related agent list
		if (property->state == INDIGO_OK_STATE) {
			// A list refresh can replay the old BUSY states. Keep unacknowledged releases
			// with their members even when the selection changes their order.
			indigo_item *members[INDIGO_FILTER_MAX_DEVICES];
			bool released[INDIGO_FILTER_MAX_DEVICES] = { false };
			int count = 0;
			pthread_mutex_lock(&DEVICE_PRIVATE_DATA->barrier_mutex);
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (item->sw.value && !strncmp(item->name, "Imager Agent", 12)) {
					indigo_item *previous = indigo_get_item(AGENT_IMAGER_BARRIER_STATE_PROPERTY, item->name);
					if (previous) {
						released[count] = DEVICE_PRIVATE_DATA->barrier_released[previous - AGENT_IMAGER_BARRIER_STATE_PROPERTY->items];
					}
					members[count++] = item;
				}
			}
			AGENT_IMAGER_BARRIER_STATE_PROPERTY = indigo_resize_property(AGENT_IMAGER_BARRIER_STATE_PROPERTY, count);
			memcpy(DEVICE_PRIVATE_DATA->barrier_released, released, sizeof(released));
			for (int i = 0; i < count; i++) {
				indigo_init_light_item(AGENT_IMAGER_BARRIER_STATE_PROPERTY->items + i, members[i]->name, members[i]->label, INDIGO_IDLE_STATE);
			}
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->barrier_mutex);
			if (AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value) {
				indigo_property *clone = indigo_copy_property(NULL, AGENT_IMAGER_BREAKPOINT_PROPERTY);
				for (int i = 0; i < AGENT_IMAGER_BARRIER_STATE_PROPERTY->count; i++) {
					indigo_item *item = AGENT_IMAGER_BARRIER_STATE_PROPERTY->items + i;
					INDIGO_COPY_NAME(clone->device, item->name);
					indigo_change_property(client, clone);
					indigo_change_switch_property_1(client, item->name, AGENT_IMAGER_RESUME_CONDITION_PROPERTY_NAME, AGENT_IMAGER_RESUME_CONDITION_TRIGGER_ITEM_NAME, true);
				}
				indigo_release_property(clone);
			}
			indigo_delete_property(device, AGENT_IMAGER_BARRIER_STATE_PROPERTY, NULL);
			indigo_define_property(device, AGENT_IMAGER_BARRIER_STATE_PROPERTY, NULL);
			indigo_property pause = { 0 };
			INDIGO_COPY_NAME(pause.name, AGENT_PAUSE_PROCESS_PROPERTY_NAME);
			for (int i = 0; i < AGENT_IMAGER_BARRIER_STATE_PROPERTY->count; i++) {
				INDIGO_COPY_NAME(pause.device, AGENT_IMAGER_BARRIER_STATE_PROPERTY->items[i].name);
				indigo_enumerate_properties(client, &pause);
			}
		}
	}
}

static void snoop_barrier_state(indigo_client *client, indigo_property *property) {
	if (!strcmp(property->name, AGENT_PAUSE_PROCESS_PROPERTY_NAME)) {
		indigo_device *device = FILTER_CLIENT_CONTEXT->device;
		for (int i = 0; i < AGENT_IMAGER_BARRIER_STATE_PROPERTY->count; i++) {
			indigo_item *item = AGENT_IMAGER_BARRIER_STATE_PROPERTY->items + i;
			if (!strcmp(item->name, property->device)) {
				pthread_mutex_lock(&CLIENT_PRIVATE_DATA->barrier_mutex);
				item->light.value = property->state;
				if (property->state != INDIGO_BUSY_STATE) {
					CLIENT_PRIVATE_DATA->barrier_released[i] = false;
				}
				pthread_mutex_unlock(&CLIENT_PRIVATE_DATA->barrier_mutex);
				indigo_update_property(device, AGENT_IMAGER_BARRIER_STATE_PROPERTY, NULL);
				break;
			}
		}
	} else if (!strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME) && property->state == INDIGO_ALERT_STATE) {
		// A member whose batch was aborted or failed never reaches the barrier again, so the leader
		// and the other members would wait for it forever: abort the whole group instead.
		indigo_device *device = FILTER_CLIENT_CONTEXT->device;
		if (AGENT_IMAGER_RESUME_CONDITION_BARRIER_ITEM->sw.value && AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
			for (int i = 0; i < AGENT_IMAGER_BARRIER_STATE_PROPERTY->count; i++) {
				if (!strcmp(AGENT_IMAGER_BARRIER_STATE_PROPERTY->items[i].name, property->device)) {
					indigo_send_message(device, ALERT_PROPERTY, "%s stopped, aborting the barrier group", property->device);
					if (AGENT_PAUSE_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
						AGENT_PAUSE_PROCESS_ITEM->sw.value = AGENT_PAUSE_PROCESS_WAIT_ITEM->sw.value = false;
						AGENT_PAUSE_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
						indigo_update_property(device, AGENT_PAUSE_PROCESS_PROPERTY, NULL);
					}
					AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
					indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
					abort_process(device);
					break;
				}
			}
		}
	}
}

static void snoop_guider_changes(indigo_client *client, indigo_property *property) {
	indigo_device *device = FILTER_CLIENT_CONTEXT->device;
	char *related_agent_name = indigo_filter_first_related_agent(device, "Guider Agent");
	if (related_agent_name && !strcmp(related_agent_name, property->device)) {
		if (!strcmp(property->name, AGENT_GUIDER_STATS_PROPERTY_NAME)) {
			int phase = 0;
			int frame = 0;
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, AGENT_GUIDER_STATS_DITHERING_ITEM_NAME)) {
					AGENT_IMAGER_STATS_DITHERING_ITEM->number.value = item->number.value;
					indigo_update_property(device, AGENT_IMAGER_STATS_PROPERTY, NULL);
				} else if (!strcmp(item->name, AGENT_GUIDER_STATS_PHASE_ITEM_NAME)) {
					phase = (int)item->number.value;
				} else if (!strcmp(item->name, AGENT_GUIDER_STATS_FRAME_ITEM_NAME)) {
					frame = (int)item->number.value;
				}
			}
			DEVICE_PRIVATE_DATA->guiding = (phase == INDIGO_GUIDER_PHASE_GUIDING) && (frame > 5);
		} else if (!strcmp(property->name, AGENT_GUIDER_DITHER_PROPERTY_NAME)) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, AGENT_GUIDER_DITHER_TRIGGER_ITEM_NAME)) {
					if (!CLIENT_PRIVATE_DATA->dithering_finished) {
						if (item->sw.value && property->state == INDIGO_BUSY_STATE && !CLIENT_PRIVATE_DATA->dithering_started) {
							CLIENT_PRIVATE_DATA->dithering_started = true;
						} else if (property->state == INDIGO_OK_STATE && CLIENT_PRIVATE_DATA->dithering_started) {
							CLIENT_PRIVATE_DATA->dithering_finished = true;
						} else if (property->state == INDIGO_ALERT_STATE) {
							CLIENT_PRIVATE_DATA->dithering_started = true;
							CLIENT_PRIVATE_DATA->dithering_finished = true;
						}
					}
					break;
				}
			}
		} else if (!strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
			CLIENT_PRIVATE_DATA->related_guider_process_state = property->state;
		}
	}
}

static void snoop_mount_changes(indigo_client *client, indigo_property *property) {
	indigo_device *device = FILTER_CLIENT_CONTEXT->device;
	char *related_agent_name = indigo_filter_first_related_agent(device, "Mount Agent");
	if (related_agent_name && !strcmp(related_agent_name, property->device)) {
		if (!strcmp(property->name, AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY_NAME)) {
			DEVICE_PRIVATE_DATA->display_coordinates_state = property->state;
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (!strcmp(item->name, AGENT_MOUNT_DISPLAY_COORDINATES_TIME_TO_TRANSIT_ITEM_NAME)) {
					DEVICE_PRIVATE_DATA->time_to_transit = item->number.value;
				}
			}
		}
	}
}

static void snoop_astrometry_changes(indigo_client *client, indigo_property *property) {
	char *related_agent_name = indigo_filter_first_related_agent(FILTER_CLIENT_CONTEXT->device, "Astrometry Agent");
	if (related_agent_name && !strcmp(property->device, related_agent_name)) {
		if (!strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
			CLIENT_PRIVATE_DATA->related_solver_process_state = property->state;
		}
	} else {
		related_agent_name = indigo_filter_first_related_agent(FILTER_CLIENT_CONTEXT->device, "ASTAP Agent");
		if (related_agent_name && !strcmp(property->device, related_agent_name)) {
			if (!strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
				CLIENT_PRIVATE_DATA->related_solver_process_state = property->state;
			}
		}
	}
}

static indigo_result agent_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device) {
		if (!strcmp(property->name, CCD_BIN_PROPERTY_NAME)) {
			if (property->state == INDIGO_OK_STATE) {
				bool reset_selection = false;
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (strcmp(item->name, CCD_BIN_HORIZONTAL_ITEM_NAME) == 0) {
						if (CLIENT_PRIVATE_DATA->bin_x != item->number.value) {
							CLIENT_PRIVATE_DATA->bin_x = (int)item->number.value;
							reset_selection = true;
						}
					} else if (strcmp(item->name, CCD_BIN_VERTICAL_ITEM_NAME) == 0) {
						if (CLIENT_PRIVATE_DATA->bin_y != item->number.value) {
							CLIENT_PRIVATE_DATA->bin_y = (int)item->number.value;
							reset_selection = true;
						}
					}
				}
				if (reset_selection) {
					CLIENT_PRIVATE_DATA->last_width = (int)(CLIENT_PRIVATE_DATA->frame[2] / CLIENT_PRIVATE_DATA->bin_x);
					CLIENT_PRIVATE_DATA->last_height = (int)(CLIENT_PRIVATE_DATA->frame[3] / CLIENT_PRIVATE_DATA->bin_y);
					AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = 0;
					validate_include_region(device, false);
					clear_selection(device);
				}
			}
		} else {
			snoop_changes(client, device, property);
		}
	} else {
		snoop_barrier_state(client, property);
		snoop_guider_changes(client, property);
		snoop_mount_changes(client, property);
		snoop_astrometry_changes(client, property);
	}
	return indigo_filter_define_property(client, device, property, message);
}

static indigo_result agent_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device) {
		if (!strcmp(property->name, CCD_IMAGE_PROPERTY_NAME)) {
			if (property->state == INDIGO_OK_STATE) {
				indigo_item *item = property->items;
				INDIGO_COPY_VALUE(CLIENT_PRIVATE_DATA->last_image_url, item->blob.url);
				if (pthread_mutex_trylock(&DEVICE_PRIVATE_DATA->last_image_mutex) == 0) {
					if (item->blob.value) {
						CLIENT_PRIVATE_DATA->last_image = indigo_safe_realloc(CLIENT_PRIVATE_DATA->last_image, item->blob.size);
						memcpy(CLIENT_PRIVATE_DATA->last_image, item->blob.value, item->blob.size);
						CLIENT_PRIVATE_DATA->last_image_size = item->blob.size;
						if (validate_include_region(device, false)) {
							indigo_update_property(device, AGENT_IMAGER_SELECTION_PROPERTY, NULL);
						}
					} else if (CLIENT_PRIVATE_DATA->last_image) {
						free(CLIENT_PRIVATE_DATA->last_image);
						CLIENT_PRIVATE_DATA->last_image_size = 0;
						CLIENT_PRIVATE_DATA->last_image = NULL;
					}
					pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
				}
			}
		} else if (!strcmp(property->name, CCD_BIN_PROPERTY_NAME)) {
			if (property->state == INDIGO_OK_STATE) {
				bool reset_selection = false;
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (strcmp(item->name, CCD_BIN_HORIZONTAL_ITEM_NAME) == 0) {
						if (CLIENT_PRIVATE_DATA->bin_x != item->number.value) {
							CLIENT_PRIVATE_DATA->bin_x = (int)item->number.value;
							reset_selection = true;
						}
					} else if (strcmp(item->name, CCD_BIN_VERTICAL_ITEM_NAME) == 0) {
						if (CLIENT_PRIVATE_DATA->bin_y != item->number.value) {
							CLIENT_PRIVATE_DATA->bin_y = (int)item->number.value;
							reset_selection = true;
						}
					}
				}
				if (reset_selection) {
					CLIENT_PRIVATE_DATA->last_width = (int)(CLIENT_PRIVATE_DATA->frame[2] / CLIENT_PRIVATE_DATA->bin_x);
					CLIENT_PRIVATE_DATA->last_height = (int)(CLIENT_PRIVATE_DATA->frame[3] / CLIENT_PRIVATE_DATA->bin_y);
					AGENT_IMAGER_SELECTION_INCLUDE_LEFT_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_TOP_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = AGENT_IMAGER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_TOP_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = AGENT_IMAGER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = 0;
					validate_include_region(device, false);
					clear_selection(device);
				}
			}
		} else {
			snoop_changes(client, device, property);
		}
	} else {
		snoop_barrier_state(client, property);
		snoop_guider_changes(client, property);
		snoop_mount_changes(client, property);
		snoop_astrometry_changes(client, property);
	}
	return indigo_filter_update_property(client, device, property, message);
}

static indigo_result agent_delete_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device) {
		if (!strcmp(property->name, CCD_EXPOSURE_PROPERTY_NAME) || *property->name == 0) {
			DEVICE_PRIVATE_DATA->has_camera = false;
			DEVICE_PRIVATE_DATA->exposure_state = INDIGO_ALERT_STATE;
		}
		if (!strcmp(property->name, CCD_STREAMING_PROPERTY_NAME) || *property->name == 0) {
			DEVICE_PRIVATE_DATA->streaming_state = INDIGO_ALERT_STATE;
		}
		if (!strcmp(property->name, CCD_LOCAL_MODE_PROPERTY_NAME) || *property->name == 0) {
			// without a folder the list is emptied, no stale name stays listed
			pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
			*CLIENT_PRIVATE_DATA->current_folder = 0;
			setup_download(FILTER_CLIENT_CONTEXT->device);
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
			update_disk_usage(FILTER_CLIENT_CONTEXT->device);
		}
	}
	return indigo_filter_delete_property(client, device, property, message);
}


// -------------------------------------------------------------------------------- Initialization

static imager_agent_private_data *private_data = NULL;

static indigo_device *agent_device = NULL;
static indigo_client *agent_client = NULL;

indigo_result indigo_agent_imager(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device agent_device_template = INDIGO_DEVICE_INITIALIZER(
		IMAGER_AGENT_NAME,
		agent_device_attach,
		agent_enumerate_properties,
		agent_change_property_or_restore,
		NULL,
		agent_device_detach
	);

	static indigo_client agent_client_template = {
		IMAGER_AGENT_NAME, false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL,
		indigo_filter_client_attach,
		agent_define_property,
		agent_update_property,
		agent_delete_property,
		NULL,
		indigo_filter_client_detach
	};

	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

	SET_DRIVER_INFO(info, IMAGER_AGENT_NAME, __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch(action) {
		case INDIGO_DRIVER_INIT:
			last_action = action;
			private_data = indigo_safe_malloc(sizeof(imager_agent_private_data));
			agent_device = indigo_safe_malloc_copy(sizeof(indigo_device), &agent_device_template);
			agent_device->private_data = private_data;
			indigo_attach_device(agent_device);

			agent_client = indigo_safe_malloc_copy(sizeof(indigo_client), &agent_client_template);
			agent_client->client_context = agent_device->device_context;
			indigo_attach_client(agent_client);
			break;

		case INDIGO_DRIVER_SHUTDOWN:
			last_action = action;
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
