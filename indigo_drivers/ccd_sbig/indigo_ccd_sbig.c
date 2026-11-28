// Copyright (c) 2017-2026 Rumen G. Bogdanovski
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

// This file generated from indigo_ccd_sbig.driver

// supported_architecture: !defined(INDIGO_MACOS) || defined(__x86_64__)
#if !defined(INDIGO_MACOS) || defined(__x86_64__)
// init_failure_sdk: 1 1
// init_failure_sdk_vid: 0x0d97
// init_failure_sdk_retries: 6

#pragma mark - Includes

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>

//+ include

#include <math.h>
#include <indigo/indigo_usb_utils.h>
#include <sbigudrv.h>

//- include

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_ccd_driver.h>
#include <indigo/indigo_guider_driver.h>
#include <indigo/indigo_ccd_driver.h>
#include <indigo/indigo_wheel_driver.h>
#include <indigo/indigo_ao_driver.h>
#include <indigo/indigo_uni_io.h>
#include <indigo/indigo_usb_utils.h>

#include "indigo_ccd_sbig.h"

#pragma mark - Common definitions

#define DRIVER_VERSION       0x03000015
#define DRIVER_NAME          "indigo_ccd_sbig"
#define DRIVER_LABEL         "SBIG Camera"
#define IMAGER_CCD_DEVICE_NAME "%s"
#define GUIDER_DEVICE_NAME   "%s (guider)"
#define GUIDER_CCD_DEVICE_NAME "%s (guider CCD)"
#define WHEEL_DEVICE_NAME    "%s (wheel)"
#define AO_DEVICE_NAME       "%s (AO)"
#define MAX_DEVICES          20
#define PRIVATE_DATA         ((sbig_private_data *)device->private_data)

//+ define

#ifndef INVALID_HANDLE_VALUE
#define INVALID_HANDLE_VALUE -1
#endif
#define RELAY_NORTH          0x01
#define RELAY_SOUTH          0x02
#define RELAY_WEST           0x04
#define RELAY_EAST           0x08
#define RELAY_MAX_PULSE      5000
#define MAX_CCD_TEMP         45
#define MIN_CCD_TEMP         (-55)
#define DEFAULT_BPP          16
#define TEMP_THRESHOLD       0.5
#define TEMP_CHECK_TIME      3
#define SBIG_IMAGING         0
#define SBIG_TRACKING        1
#define SBIG_SLOTS           5
#define SBIG_IDLE            0
#define SBIG_WAIT_TRACKER    1
#define SBIG_EXPOSING        2
#define SBIG_COMPLETE_TIMEOUT 12.0
#define SBIG_COMPLETE_POLL   0.002
#define SBIG_TRACKER_WAIT_POLL 0.1
#define SBIG_PRE_READOUT     4
#define SBIG_WHEEL_POLL      0.5
#define SBIG_WHEEL_TIMEOUT   60
typedef struct {
	indigo_device *device;
	GetCCDInfoResults0 info;
	GetCCDInfoResults4 info4;
	StartExposureParams2 params;
	int phase;
	double duration, complete_deadline, no_check_from;
	int left, top, width, height, bin_x, bin_y, bpp;
	int prev_bin_x, prev_bin_y;
	unsigned char *buffer;
} sbig_ccd;

//- define

#pragma mark - Property definitions

#define X_SBIG_FREEZE_TEC_PROPERTY           (PRIVATE_DATA->x_sbig_freeze_tec_property)
#define X_SBIG_FREEZE_TEC_ENABLED_ITEM       (X_SBIG_FREEZE_TEC_PROPERTY->items + 0)
#define X_SBIG_FREEZE_TEC_DISABLED_ITEM      (X_SBIG_FREEZE_TEC_PROPERTY->items + 1)

#define X_SBIG_FREEZE_TEC_PROPERTY_NAME      "X_SBIG_FREEZE_TEC"
#define X_SBIG_FREEZE_TEC_ENABLED_ITEM_NAME  "X_SBIG_FREEZE_TEC_ENABLED"
#define X_SBIG_FREEZE_TEC_DISABLED_ITEM_NAME "X_SBIG_FREEZE_TEC_DISABLED"

#define X_SBIG_ABG_STATE_PROPERTY      (PRIVATE_DATA->x_sbig_abg_state_property)
#define X_SBIG_ABG_LOW_ITEM            (X_SBIG_ABG_STATE_PROPERTY->items + 0)
#define X_SBIG_ABG_CLK_LOW_ITEM        (X_SBIG_ABG_STATE_PROPERTY->items + 1)
#define X_SBIG_ABG_CLK_MED_ITEM        (X_SBIG_ABG_STATE_PROPERTY->items + 2)
#define X_SBIG_ABG_CLK_HI_ITEM         (X_SBIG_ABG_STATE_PROPERTY->items + 3)

#define X_SBIG_ABG_STATE_PROPERTY_NAME "X_SBIG_ABG_STATE"
#define X_SBIG_ABG_LOW_ITEM_NAME       "X_SBIG_ABG_LOW"
#define X_SBIG_ABG_CLK_LOW_ITEM_NAME   "X_SBIG_ABG_CLK_LOW"
#define X_SBIG_ABG_CLK_MED_ITEM_NAME   "X_SBIG_ABG_CLK_MED"
#define X_SBIG_ABG_CLK_HI_ITEM_NAME    "X_SBIG_ABG_CLK_HI"

#define X_SBIG_WHEEL_MODEL_PROPERTY        (PRIVATE_DATA->x_sbig_wheel_model_property)
#define X_SBIG_WHEEL_MODEL_AUTO_ITEM       (X_SBIG_WHEEL_MODEL_PROPERTY->items + 0)
#define X_SBIG_WHEEL_MODEL_CFW6A_ITEM      (X_SBIG_WHEEL_MODEL_PROPERTY->items + 1)
#define X_SBIG_WHEEL_MODEL_CFW8_ITEM       (X_SBIG_WHEEL_MODEL_PROPERTY->items + 2)

#define X_SBIG_WHEEL_MODEL_PROPERTY_NAME   "X_SBIG_WHEEL_MODEL"
#define X_SBIG_WHEEL_MODEL_AUTO_ITEM_NAME  "X_SBIG_WHEEL_MODEL_AUTO"
#define X_SBIG_WHEEL_MODEL_CFW6A_ITEM_NAME "X_SBIG_WHEEL_MODEL_CFW6A"
#define X_SBIG_WHEEL_MODEL_CFW8_ITEM_NAME  "X_SBIG_WHEEL_MODEL_CFW8"

#define AO_ABS_GUIDE_DEC_PROPERTY      (PRIVATE_DATA->ao_abs_guide_dec_property)
#define AO_ABS_GUIDE_NORTH_ITEM        (AO_ABS_GUIDE_DEC_PROPERTY->items + 0)
#define AO_ABS_GUIDE_SOUTH_ITEM        (AO_ABS_GUIDE_DEC_PROPERTY->items + 1)

#define AO_ABS_GUIDE_RA_PROPERTY       (PRIVATE_DATA->ao_abs_guide_ra_property)
#define AO_ABS_GUIDE_EAST_ITEM         (AO_ABS_GUIDE_RA_PROPERTY->items + 0)
#define AO_ABS_GUIDE_WEST_ITEM         (AO_ABS_GUIDE_RA_PROPERTY->items + 1)

#pragma mark - Private data definition

typedef struct {
	int count;
	libusb_device *usbdev;
	indigo_property *x_sbig_freeze_tec_property;
	indigo_property *x_sbig_abg_state_property;
	indigo_property *x_sbig_wheel_model_property;
	indigo_property *ao_abs_guide_dec_property;
	indigo_property *ao_abs_guide_ra_property;
	//+ data
	bool is_usb;
	unsigned short device_type;
	unsigned long ip_address;
	short handle;
	char camera_name[INDIGO_NAME_SIZE], guider_name[INDIGO_NAME_SIZE], guider_ccd_name[INDIGO_NAME_SIZE], wheel_name[INDIGO_NAME_SIZE], ao_name[INDIGO_NAME_SIZE];
	bool has_tracking_ccd;
	sbig_ccd ccd[2];
	GetCCDInfoResults2 info2;
	GetCCDInfoResults6 info6;
	double target_temperature, current_temperature, cooler_power;
	unsigned short relay_map;
	bool ra_replacement_failed, dec_replacement_failed;
	int fw_model, fw_count, fw_current_slot, fw_target_slot;
	double fw_deadline;
	bool fw_initial_move;
	double ao_x_deflection, ao_y_deflection;
	unsigned unplug_event;
	bool unplug_absent;
	//- data
} sbig_private_data;

#pragma mark - Low level code

static indigo_queue *driver_queue = NULL;
static pthread_mutex_t driver_queue_mutex = PTHREAD_MUTEX_INITIALIZER;
static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

//+ code

static void imager_ccd_ccd_exposure_handler(indigo_device *device);
static void guider_ccd_ccd_exposure_handler(indigo_device *device);
static void ccd_exposure_finalizer(indigo_device *device);
static indigo_device imager_ccd_template, guider_template, guider_ccd_template, wheel_template, ao_template;

// The SDK has one process-global current handle (CC_SET_DRIVER_HANDLE), so every "select the handle
// and send the commands" sequence runs under this lock, for all cameras. Readouts of all cameras are
// serialized too, as the SDK requires (SBIGUDrv.pdf p.9).
static pthread_mutex_t sbig_mutex = PTHREAD_MUTEX_INITIALIZER;
static short global_handle = INVALID_HANDLE_VALUE;
static indigo_device *eth_device = NULL;
static indigo_device *eth_devices[SBIG_SLOTS] = { NULL };
static sbig_private_data *eth_private_data = NULL;
// Removal events: the generated unplug handler visits the attached logical devices from the
// highest slot down, so a visit at a slot not below the previous one starts a new event.
static unsigned sbig_unplug_event = 0;
static int sbig_unplug_slot = -1;

static const char *camera_type[] = {
	"Type 0", "Type 1", "Type 2", "Type 3",
	"ST-7", "ST-8", "ST-5C", "TCE",
	"ST-237", "ST-K", "ST-9", "STV", "ST-10",
	"ST-1K", "ST-2K", "STL", "ST-402", "STX",
	"ST-4K", "STT", "ST-i", "STF-8300",
	"Next Camera", "No Camera"
};

static const char *cfw_type[] = {
	"CFW-Unknown", "CFW-2", "CFW-5",
	"CFW-8", "CFW-L", "CFW-402", "CFW-Auto",
	"CFW-6A", "CFW-10", "CFW-10 Serial",
	"CFW-9", "CFW-L8", "CFW-L8G", "CFW-1603",
	"FW5-STX", "FW5-8300", "FW8-8300",
	"FW7-STX", "FW8-STT", "FW5-STF"
};

static const char *sbig_camera_type(unsigned short type) {
	return type < sizeof(camera_type) / sizeof(camera_type[0]) ? camera_type[type] : "Unknown";
}

static const char *sbig_cfw_type(unsigned short model) {
	return model > 0 && model < sizeof(cfw_type) / sizeof(cfw_type[0]) ? cfw_type[model] : NULL;
}

static double bcd2double(unsigned long bcd) {
	double value = 0.0;
	double digit = 0.01;
	for (int i = 0; i < 8; i++) {
		value += (bcd & 0x0F) * digit;
		digit *= 10.0;
		bcd >>= 4;
	}
	return value;
}

static short sbig_cmd(short command, void *params, void *results) {
	return SBIGUnivDrvCommand(command, params, results);
}

// Uses a static buffer: call only with sbig_mutex held.
static const char *sbig_error_string(short error) {
	GetErrorStringParams params = { .errorNo = error };
	static GetErrorStringResults results;
	if (sbig_cmd(CC_GET_ERROR_STRING, &params, &results) == CE_NO_ERROR) {
		return results.errorString;
	}
	static char text[128];
	snprintf(text, sizeof(text), "Error string not found! Error code: %d", error);
	return text;
}

static short sbig_set_handle(short handle) {
	SetDriverHandleParams params = { .handle = handle };
	return sbig_cmd(CC_SET_DRIVER_HANDLE, &params, NULL);
}

static short sbig_command_status(unsigned short command, unsigned short *status) {
	QueryCommandStatusParams params = { .command = command };
	QueryCommandStatusResults results;
	short res = sbig_cmd(CC_QUERY_COMMAND_STATUS, &params, &results);
	if (res == CE_NO_ERROR) {
		*status = results.status;
	}
	return res;
}

// Selects the probing handle opened at INIT, reopening it when the SDK lost it (c:2581-2599 of the
// hand-written driver). Other errors are only logged; the following command reports them.
static bool sbig_global_handle_locked(void) {
	short res = sbig_set_handle(global_handle);
	if (res == CE_NO_ERROR) {
		return true;
	}
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "error set_sbig_handle(global_handle %d) = %d (%s)", global_handle, res, sbig_error_string(res));
	if (res == CE_DRIVER_NOT_OPEN || res == CE_BAD_PARAMETER) {
		res = sbig_cmd(CC_OPEN_DRIVER, NULL, NULL);
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_OPEN_DRIVER reopen error = %d (%s)", res, sbig_error_string(res));
			return false;
		}
		GetDriverHandleResults results;
		if (sbig_cmd(CC_GET_DRIVER_HANDLE, NULL, &results) != CE_NO_ERROR) {
			global_handle = INVALID_HANDLE_VALUE;
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "error get_sbig_handle() = %d", global_handle);
			return false;
		}
		global_handle = results.handle;
	}
	return true;
}

static void sbig_query_usb_locked(QueryUSBResults2 *usb, bool *ok) {
	short res = sbig_set_handle(global_handle);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "error set_sbig_handle(global_handle) = %d (%s)", res, sbig_error_string(res));
	}
	res = sbig_cmd(CC_QUERY_USB2, NULL, usb);
	*ok = res == CE_NO_ERROR;
	if (!*ok) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_QUERY_USB2 error = %d (%s)", res, sbig_error_string(res));
	}
}

// Opens the camera on the probing handle, reads its type and whether it has a tracking CCD and closes
// it again; fills the identity and the names of all logical devices. Call with sbig_mutex held.
static bool sbig_probe_locked(sbig_private_data *private_data, unsigned short device_type, unsigned long ip_address, const char *suffix) {
	if (!sbig_global_handle_locked()) {
		return false;
	}
	OpenDeviceParams open = { .deviceType = device_type, .lptBaseAddress = 0x00, .ipAddress = ip_address };
	short res = sbig_cmd(CC_OPEN_DEVICE, &open, NULL);
	if (res != CE_NO_ERROR) {
		// Kludge of the vendor examples: a failed open may leave the device half open.
		sbig_cmd(CC_CLOSE_DEVICE, NULL, NULL);
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_OPEN_DEVICE error = %d (%s)", res, sbig_error_string(res));
		return false;
	}
	EstablishLinkParams link = { .sbigUseOnly = 0 };
	EstablishLinkResults link_results;
	if ((res = sbig_cmd(CC_ESTABLISH_LINK, &link, &link_results)) != CE_NO_ERROR) {
		sbig_cmd(CC_CLOSE_DEVICE, NULL, NULL);
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_ESTABLISH_LINK error = %d (%s)", res, sbig_error_string(res));
		return false;
	}
	GetCCDInfoParams request = { .request = CCD_INFO_IMAGING };
	GetCCDInfoResults0 info;
	if ((res = sbig_cmd(CC_GET_CCD_INFO, &request, &info)) != CE_NO_ERROR) {
		sbig_cmd(CC_CLOSE_DEVICE, NULL, NULL);
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_GET_CCD_INFO error = %d (%s)", res, sbig_error_string(res));
		return false;
	}
	const char *model = sbig_camera_type(info.cameraType);
	request.request = CCD_INFO_TRACKING;
	if ((res = sbig_cmd(CC_GET_CCD_INFO, &request, &info)) != CE_NO_ERROR) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "CC_GET_CCD_INFO error = %d (%s), asuming no Secondary CCD", res, sbig_error_string(res));
	}
	private_data->has_tracking_ccd = res == CE_NO_ERROR;
	sbig_cmd(CC_CLOSE_DEVICE, NULL, NULL);
	private_data->device_type = device_type;
	private_data->ip_address = ip_address;
	private_data->is_usb = device_type != DEV_ETH;
	private_data->handle = INVALID_HANDLE_VALUE;
	snprintf(private_data->camera_name, INDIGO_NAME_SIZE, "SBIG %s", model);
	snprintf(private_data->guider_name, INDIGO_NAME_SIZE, "SBIG %s (guider)", model);
	snprintf(private_data->guider_ccd_name, INDIGO_NAME_SIZE, "SBIG %s (guider CCD)", model);
	snprintf(private_data->wheel_name, INDIGO_NAME_SIZE, "SBIG %s (wheel)", model);
	snprintf(private_data->ao_name, INDIGO_NAME_SIZE, "SBIG %s (AO)", model);
	indigo_make_name_unique(private_data->camera_name, "%s", suffix);
	indigo_make_name_unique(private_data->guider_name, "%s", suffix);
	indigo_make_name_unique(private_data->guider_ccd_name, "%s", suffix);
	indigo_make_name_unique(private_data->wheel_name, "%s", suffix);
	indigo_make_name_unique(private_data->ao_name, "%s", suffix);
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "NEW camera: device_type=0x%x name='%s' ip=0x%lx", device_type, model, ip_address);
	return true;
}

static short sbig_close_driver_locked(short handle) {
	short res = sbig_set_handle(handle);
	if (res != CE_NO_ERROR) {
		return res;
	}
	return sbig_cmd(CC_CLOSE_DRIVER, NULL, NULL);
}

// Opens the camera's own driver handle and links it. Returns true with the handle open and linked, or
// false after releasing everything this attempt acquired.
static bool sbig_open(indigo_device *device) {
	pthread_mutex_lock(&sbig_mutex);
	short res = sbig_set_handle(INVALID_HANDLE_VALUE);
	if (res == CE_NO_ERROR) {
		res = sbig_cmd(CC_OPEN_DRIVER, NULL, NULL);
		if (res == CE_NO_ERROR) {
			GetDriverHandleResults results;
			res = sbig_cmd(CC_GET_DRIVER_HANDLE, NULL, &results);
			if (res == CE_NO_ERROR) {
				PRIVATE_DATA->handle = results.handle;
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "New driver handle = %d", PRIVATE_DATA->handle);
			} else {
				// The driver just opened is the current one.
				sbig_cmd(CC_CLOSE_DRIVER, NULL, NULL);
			}
		}
	}
	if (res != CE_NO_ERROR) {
		PRIVATE_DATA->handle = INVALID_HANDLE_VALUE;
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_OPEN_DRIVER error = %d (%s)", res, sbig_error_string(res));
		pthread_mutex_unlock(&sbig_mutex);
		return false;
	}
	OpenDeviceParams open = { .deviceType = PRIVATE_DATA->device_type, .lptBaseAddress = 0x00, .ipAddress = PRIVATE_DATA->ip_address };
	if ((res = sbig_cmd(CC_OPEN_DEVICE, &open, NULL)) != CE_NO_ERROR) {
		sbig_cmd(CC_CLOSE_DEVICE, NULL, NULL);
		sbig_close_driver_locked(PRIVATE_DATA->handle);
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_OPEN_DEVICE error = %d (%s)", res, sbig_error_string(res));
		PRIVATE_DATA->handle = INVALID_HANDLE_VALUE;
		pthread_mutex_unlock(&sbig_mutex);
		return false;
	}
	EstablishLinkParams link = { .sbigUseOnly = 0 };
	EstablishLinkResults link_results;
	if ((res = sbig_cmd(CC_ESTABLISH_LINK, &link, &link_results)) != CE_NO_ERROR) {
		sbig_cmd(CC_CLOSE_DEVICE, NULL, NULL);
		sbig_close_driver_locked(PRIVATE_DATA->handle);
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_ESTABLISH_LINK error = %d (%s)", res, sbig_error_string(res));
		PRIVATE_DATA->handle = INVALID_HANDLE_VALUE;
		pthread_mutex_unlock(&sbig_mutex);
		return false;
	}
	pthread_mutex_unlock(&sbig_mutex);
	return true;
}

static void sbig_close(indigo_device *device) {
	pthread_mutex_lock(&sbig_mutex);
	short res = sbig_set_handle(PRIVATE_DATA->handle);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "set_sbig_handle(%d) = %d (%s)", PRIVATE_DATA->handle, res, sbig_error_string(res));
	}
	res = sbig_cmd(CC_CLOSE_DEVICE, NULL, NULL);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_CLOSE_DEVICE error = %d (%s) - Ignore if device has been unplugged!", res, sbig_error_string(res));
	}
	res = sbig_close_driver_locked(PRIVATE_DATA->handle);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "close_driver(%d) = %d (%s)", PRIVATE_DATA->handle, res, sbig_error_string(res));
	}
	PRIVATE_DATA->handle = INVALID_HANDLE_VALUE;
	pthread_mutex_unlock(&sbig_mutex);
}

// Locks the SDK and selects the camera's handle; on false nothing is locked.
static bool sbig_begin(indigo_device *device) {
	pthread_mutex_lock(&sbig_mutex);
	short res = sbig_set_handle(PRIVATE_DATA->handle);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "set_sbig_handle(%d) = %d (%s)", PRIVATE_DATA->handle, res, sbig_error_string(res));
		pthread_mutex_unlock(&sbig_mutex);
		return false;
	}
	return true;
}

static void sbig_end(void) {
	pthread_mutex_unlock(&sbig_mutex);
}

// ------------------------------------------------------------------ temperature

static short sbig_get_temperature_locked(bool *enabled, double *temperature, double *setpoint, double *power) {
	QueryTemperatureStatusParams params = { .request = TEMP_STATUS_ADVANCED2 };
	QueryTemperatureStatusResults2 results;
	short res = sbig_cmd(CC_QUERY_TEMPERATURE_STATUS, &params, &results);
	if (res == CE_NO_ERROR) {
		if (enabled) {
			*enabled = results.coolingEnabled != 0;
		}
		if (temperature) {
			*temperature = results.imagingCCDTemperature;
		}
		if (setpoint) {
			*setpoint = results.ccdSetpoint;
		}
		if (power) {
			*power = results.imagingCCDPower;
		}
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "regulation = %s, t = %.2g, setpoint = %.2g, power = %.2g", results.coolingEnabled ? "True" : "False", results.imagingCCDTemperature, results.ccdSetpoint, results.imagingCCDPower);
	} else {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_GET_TEMPERATURE_STATUS error = %d (%s)", res, sbig_error_string(res));
	}
	return res;
}

static short sbig_set_temperature_locked(double temperature, bool enable) {
	SetTemperatureRegulationParams2 params = { .regulation = enable ? REGULATION_ON : REGULATION_OFF, .ccdSetpoint = temperature };
	short res = sbig_cmd(CC_SET_TEMPERATURE_REGULATION2, &params, NULL);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_SET_TEMPERATURE_REGULATION2 error = %d (%s)", res, sbig_error_string(res));
	}
	return res;
}

// Freezes the TEC during a readout (or releases it) when the cooler runs.
static void sbig_freeze_tec_locked(bool enable) {
	bool cooler_on = false;
	sbig_get_temperature_locked(&cooler_on, NULL, NULL, NULL);
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Freeze TEC: cooler_on = %d, enable = %d", cooler_on, enable);
	if (!cooler_on) {
		return;
	}
	SetTemperatureRegulationParams2 params = { .regulation = enable ? REGULATION_FREEZE : REGULATION_UNFREEZE, .ccdSetpoint = 0 };
	short res = sbig_cmd(CC_SET_TEMPERATURE_REGULATION2, &params, NULL);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_SET_TEMPERATURE_REGULATION2 freeze error = %d (%s)", res, sbig_error_string(res));
	}
}

// Reads the imaging CCD temperature and applies the cooler switch and the setpoint when they differ.
static bool sbig_set_cooler(indigo_device *device) {
	if (!sbig_begin(device)) {
		return false;
	}
	bool cooler_on = false;
	double setpoint = 0;
	short res = sbig_get_temperature_locked(&cooler_on, &PRIVATE_DATA->current_temperature, &setpoint, &PRIVATE_DATA->cooler_power);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "sbig_get_temperature() = %d (%s)", res, sbig_error_string(res));
		sbig_end();
		return false;
	}
	if (cooler_on != CCD_COOLER_ON_ITEM->sw.value || setpoint != PRIVATE_DATA->target_temperature) {
		res = sbig_set_temperature_locked(PRIVATE_DATA->target_temperature, CCD_COOLER_ON_ITEM->sw.value);
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "sbig_set_temperature() = %d (%s)", res, sbig_error_string(res));
		}
	}
	sbig_end();
	return true;
}

// The temperature is not polled from SBIG_PRE_READOUT seconds before the readout of either CCD.
static bool sbig_temperature_suppressed(indigo_device *device) {
	double now = indigo_monotonic_time();
	for (int c = 0; c < 2; c++) {
		if (PRIVATE_DATA->ccd[c].phase == SBIG_EXPOSING && now >= PRIVATE_DATA->ccd[c].no_check_from) {
			return true;
		}
	}
	return false;
}

// ------------------------------------------------------------------ CCD

static int sbig_ccd_index(indigo_device *device) {
	return device == PRIVATE_DATA->ccd[SBIG_TRACKING].device ? SBIG_TRACKING : SBIG_IMAGING;
}

static unsigned short sbig_tracking_ccd(indigo_device *device) {
	return (PRIVATE_DATA->ccd[SBIG_TRACKING].info4.capabilitiesBits & CB_CCD_EXT_TRACKER_YES) ? CCD_EXT_TRACKING : CCD_TRACKING;
}

static bool sbig_resolution(indigo_device *device, int c, unsigned short mode, int *width, int *height) {
	GetCCDInfoResults0 *info = &PRIVATE_DATA->ccd[c].info;
	for (int i = 0; i < info->readoutModes && i < 20; i++) {
		if (info->readoutInfo[i].mode == mode) {
			*width = info->readoutInfo[i].width;
			*height = info->readoutInfo[i].height;
			return *width != 0 && *height != 0;
		}
	}
	return false;
}

static bool sbig_bin_mode(int bin_x, int bin_y, unsigned short *mode) {
	if (bin_x == 1 && bin_y == 1) {
		*mode = RM_1X1;
	} else if (bin_x == 2 && bin_y == 2) {
		*mode = RM_2X2;
	} else if (bin_x == 3 && bin_y == 3) {
		*mode = RM_3X3;
	} else if (bin_x == 9 && bin_y == 9) {
		*mode = RM_9X9;
	} else {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Bad CCD binning mode, use 1x1, 2x2, 3x3 or 9x9");
		return false;
	}
	return true;
}

// Reads the CCD information and sets up the CCD properties at connect.
static bool sbig_ccd_connect(indigo_device *device, int c) {
	sbig_ccd *ccd = PRIVATE_DATA->ccd + c;
	ccd->device = device;
	ccd->phase = SBIG_IDLE;
	pthread_mutex_lock(&sbig_mutex);
	short res = sbig_set_handle(PRIVATE_DATA->handle);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "set_sbig_handle(%d) = %d (%s)", PRIVATE_DATA->handle, res, sbig_error_string(res));
	}
	GetCCDInfoParams request = { .request = c == SBIG_IMAGING ? CCD_INFO_IMAGING : CCD_INFO_TRACKING };
	if ((res = sbig_cmd(CC_GET_CCD_INFO, &request, &ccd->info)) != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_GET_CCD_INFO(%d) = %d (%s)", request.request, res, sbig_error_string(res));
		memset(&ccd->info, 0, sizeof(ccd->info));
		pthread_mutex_unlock(&sbig_mutex);
		return false;
	}
	bool cooler_on = false;
	double temperature = 0, power = 0;
	if (c == SBIG_IMAGING) {
		request.request = CCD_INFO_EXTENDED;
		if ((res = sbig_cmd(CC_GET_CCD_INFO, &request, &PRIVATE_DATA->info2)) != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_GET_CCD_INFO(%d) = %d (%s)", request.request, res, sbig_error_string(res));
			memset(&PRIVATE_DATA->info2, 0, sizeof(PRIVATE_DATA->info2));
		}
		request.request = CCD_INFO_EXTENDED3;
		if ((res = sbig_cmd(CC_GET_CCD_INFO, &request, &PRIVATE_DATA->info6)) != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_GET_CCD_INFO(%d) = %d (%s)", request.request, res, sbig_error_string(res));
			memset(&PRIVATE_DATA->info6, 0, sizeof(PRIVATE_DATA->info6));
		}
		request.request = CCD_INFO_EXTENDED2_IMAGING;
	} else {
		request.request = CCD_INFO_EXTENDED2_TRACKING;
	}
	if ((res = sbig_cmd(CC_GET_CCD_INFO, &request, &ccd->info4)) != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_GET_CCD_INFO(%d) = %d (%s)", request.request, res, sbig_error_string(res));
		memset(&ccd->info4, 0, sizeof(ccd->info4));
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "capabilitiesBits = 0x%x", ccd->info4.capabilitiesBits);
	bool temperature_ok = (res = sbig_get_temperature_locked(c == SBIG_IMAGING ? &cooler_on : NULL, &temperature, NULL, c == SBIG_IMAGING ? &power : NULL)) == CE_NO_ERROR;
	if (!temperature_ok) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "sbig_get_temperature() = %d (%s)", res, sbig_error_string(res));
	}
	pthread_mutex_unlock(&sbig_mutex);
	char text[32];
	CCD_MODE_PROPERTY->hidden = false;
	CCD_INFO_PROPERTY->hidden = false;
	CCD_COOLER_PROPERTY->hidden = c != SBIG_IMAGING;
	CCD_INFO_WIDTH_ITEM->number.value = ccd->info.readoutInfo[0].width;
	CCD_INFO_HEIGHT_ITEM->number.value = ccd->info.readoutInfo[0].height;
	CCD_FRAME_WIDTH_ITEM->number.value = CCD_FRAME_WIDTH_ITEM->number.max = CCD_FRAME_LEFT_ITEM->number.max = CCD_INFO_WIDTH_ITEM->number.value;
	CCD_FRAME_HEIGHT_ITEM->number.value = CCD_FRAME_HEIGHT_ITEM->number.max = CCD_FRAME_TOP_ITEM->number.max = CCD_INFO_HEIGHT_ITEM->number.value;
	CCD_INFO_PIXEL_WIDTH_ITEM->number.value = bcd2double(ccd->info.readoutInfo[0].pixelWidth);
	CCD_INFO_PIXEL_HEIGHT_ITEM->number.value = bcd2double(ccd->info.readoutInfo[0].pixelHeight);
	CCD_INFO_PIXEL_SIZE_ITEM->number.value = CCD_INFO_PIXEL_WIDTH_ITEM->number.value;
	if (c == SBIG_IMAGING) {
		indigo_set_text_item_value(INFO_DEVICE_FW_REVISION_ITEM, indigo_dtoa(bcd2double(ccd->info.firmwareVersion), text));
		indigo_set_text_item_value(INFO_DEVICE_MODEL_ITEM, ccd->info.name);
		char serial[sizeof(PRIVATE_DATA->info2.serialNumber) + 1] = { 0 };
		memcpy(serial, PRIVATE_DATA->info2.serialNumber, sizeof(PRIVATE_DATA->info2.serialNumber));
		indigo_set_text_item_value(INFO_DEVICE_SERIAL_NUM_ITEM, serial);
		X_SBIG_ABG_STATE_PROPERTY->hidden = PRIVATE_DATA->info2.imagingABG != ABG_PRESENT;
	}
	CCD_FRAME_BITS_PER_PIXEL_ITEM->number.value = CCD_FRAME_BITS_PER_PIXEL_ITEM->number.min = CCD_FRAME_BITS_PER_PIXEL_ITEM->number.max = DEFAULT_BPP;
	CCD_BIN_PROPERTY->perm = INDIGO_RW_PERM;
	CCD_BIN_HORIZONTAL_ITEM->number.value = CCD_BIN_HORIZONTAL_ITEM->number.min = 1;
	CCD_BIN_VERTICAL_ITEM->number.value = CCD_BIN_VERTICAL_ITEM->number.min = 1;
	CCD_MODE_PROPERTY->perm = INDIGO_RW_PERM;
	const unsigned short modes[] = { RM_1X1, RM_2X2, RM_3X3 };
	const char *names[] = { "BIN_1x1", "BIN_2x2", "BIN_3x3" };
	int count = 0, max_bin = 1;
	for (int i = 0; i < 3; i++) {
		int width = 0, height = 0;
		if (sbig_resolution(device, c, modes[i], &width, &height)) {
			char label[32];
			snprintf(label, sizeof(label), "RAW 16 %dx%d", width, height);
			indigo_init_switch_item(CCD_MODE_ITEM + count, names[i], label, count == 0);
			count++;
			max_bin = i + 1;
		}
	}
	CCD_MODE_PROPERTY->count = count;
	CCD_BIN_HORIZONTAL_ITEM->number.max = CCD_BIN_VERTICAL_ITEM->number.max = max_bin;
	CCD_INFO_MAX_HORIZONAL_BIN_ITEM->number.value = CCD_INFO_MAX_VERTICAL_BIN_ITEM->number.value = max_bin;
	CCD_INFO_BITS_PER_PIXEL_ITEM->number.value = DEFAULT_BPP;
	CCD_TEMPERATURE_PROPERTY->hidden = false;
	CCD_TEMPERATURE_PROPERTY->perm = c == SBIG_IMAGING ? INDIGO_RW_PERM : INDIGO_RO_PERM;
	CCD_TEMPERATURE_ITEM->number.min = MIN_CCD_TEMP;
	CCD_TEMPERATURE_ITEM->number.max = MAX_CCD_TEMP;
	CCD_TEMPERATURE_ITEM->number.step = 0;
	if (temperature_ok) {
		CCD_TEMPERATURE_ITEM->number.value = temperature;
		if (c == SBIG_IMAGING) {
			CCD_COOLER_ON_ITEM->sw.value = cooler_on;
			CCD_COOLER_POWER_ITEM->number.value = power;
		}
	}
	if (c == SBIG_IMAGING) {
		CCD_COOLER_OFF_ITEM->sw.value = !CCD_COOLER_ON_ITEM->sw.value;
		PRIVATE_DATA->target_temperature = CCD_TEMPERATURE_ITEM->number.value;
		CCD_COOLER_POWER_PROPERTY->hidden = false;
		CCD_COOLER_POWER_PROPERTY->perm = INDIGO_RO_PERM;
	} else {
		CCD_COOLER_POWER_PROPERTY->hidden = true;
	}
	ccd->buffer = indigo_alloc_blob_buffer(2 * CCD_INFO_WIDTH_ITEM->number.value * CCD_INFO_HEIGHT_ITEM->number.value + FITS_HEADER_SIZE);
	if (ccd->buffer == NULL) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to allocate the image buffer");
		return false;
	}
	if (c == SBIG_IMAGING) {
		indigo_update_property(device, INFO_PROPERTY, NULL);
	}
	return true;
}

static void sbig_end_exposure_locked(indigo_device *device, int c) {
	EndExposureParams params = { .ccd = c == SBIG_IMAGING ? CCD_IMAGING : sbig_tracking_ccd(device) };
	short res = sbig_cmd(CC_END_EXPOSURE, &params, NULL);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_END_EXPOSURE error = %d (%s)", res, sbig_error_string(res));
	}
}

// Ends an exposure that runs in the camera (abort, disconnect).
// Leaving the wait for the tracking CCD in any way re-enables the countdown it suspended.
static void sbig_leave_tracker_wait(indigo_device *device, sbig_ccd *ccd) {
	if (ccd->phase == SBIG_WAIT_TRACKER) {
		ccd->phase = SBIG_IDLE;
		indigo_ccd_resume_countdown(device);
	}
}

static void sbig_ccd_abort(indigo_device *device, int c) {
	sbig_ccd *ccd = PRIVATE_DATA->ccd + c;
	sbig_leave_tracker_wait(device, ccd);
	if (ccd->phase == SBIG_EXPOSING && sbig_begin(device)) {
		sbig_end_exposure_locked(device, c);
		sbig_end();
	}
	ccd->phase = SBIG_IDLE;
}

static void sbig_ccd_disconnect(indigo_device *device, int c) {
	sbig_ccd_abort(device, c);
	// The last image published points into the buffer; the next connection must not define it.
	CCD_IMAGE_ITEM->blob.value = NULL;
	CCD_IMAGE_ITEM->blob.size = 0;
	if (PRIVATE_DATA->ccd[c].buffer != NULL) {
		indigo_safe_free(PRIVATE_DATA->ccd[c].buffer);
		PRIVATE_DATA->ccd[c].buffer = NULL;
	}
}

static void sbig_exposing(indigo_device *device, sbig_ccd *ccd) {
	double now = indigo_monotonic_time();
	ccd->phase = SBIG_EXPOSING;
	ccd->complete_deadline = now + ccd->duration + SBIG_COMPLETE_TIMEOUT;
	ccd->no_check_from = now + fmax(0, ccd->duration - SBIG_PRE_READOUT);
}

// Starts an exposure of CCD c. Returns false on failure; on success *delay is the time to the
// first finalizer run.
static bool sbig_exposure_start(indigo_device *device, int c, double *delay) {
	sbig_ccd *ccd = PRIVATE_DATA->ccd + c;
	indigo_use_shortest_exposure_if_bias(device);
	ccd->duration = CCD_EXPOSURE_ITEM->number.target;
	ccd->left = (int)CCD_FRAME_LEFT_ITEM->number.value;
	ccd->top = (int)CCD_FRAME_TOP_ITEM->number.value;
	ccd->width = (int)CCD_FRAME_WIDTH_ITEM->number.value;
	ccd->height = (int)CCD_FRAME_HEIGHT_ITEM->number.value;
	ccd->bin_x = (int)CCD_BIN_HORIZONTAL_ITEM->number.value;
	ccd->bin_y = (int)CCD_BIN_VERTICAL_ITEM->number.value;
	ccd->bpp = (int)CCD_FRAME_BITS_PER_PIXEL_ITEM->number.value;
	bool dark = CCD_FRAME_TYPE_DARK_ITEM->sw.value || CCD_FRAME_TYPE_DARKFLAT_ITEM->sw.value || CCD_FRAME_TYPE_BIAS_ITEM->sw.value;
	if (!sbig_begin(device)) {
		return false;
	}
	unsigned short mode;
	if (!sbig_bin_mode(ccd->bin_x, ccd->bin_y, &mode)) {
		sbig_end();
		return false;
	}
	StartExposureParams2 *params = &ccd->params;
	unsigned short shutter = dark ? SC_CLOSE_SHUTTER : SC_OPEN_SHUTTER, status = 0;
	if (c == SBIG_IMAGING) {
		params->ccd = CCD_IMAGING;
		params->abgState = X_SBIG_ABG_CLK_LOW_ITEM->sw.value ? ABG_CLK_LOW7 : X_SBIG_ABG_CLK_MED_ITEM->sw.value ? ABG_CLK_MED7 : X_SBIG_ABG_CLK_HI_ITEM->sw.value ? ABG_CLK_HI7 : ABG_LOW7;
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Imager ABG mode = %d", params->abgState);
	} else {
		params->abgState = ABG_LOW7;
		params->ccd = sbig_tracking_ccd(device);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Using %s guider CCD.", params->ccd == CCD_EXT_TRACKING ? "external" : "internal");
	}
	short res = sbig_command_status(CC_START_EXPOSURE2, &status);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_QUERY_COMMAND_STATUS error = %d (%s)", res, sbig_error_string(res));
		sbig_end();
		return false;
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "%s CCD: status = 0x%x", c == SBIG_IMAGING ? "Primary" : "Secondary", status);
	if (c == SBIG_TRACKING && (status & 2) == 2) {
		// The imaging CCD exposes: the tracking CCD must not touch the shutter.
		shutter = SC_LEAVE_SHUTTER;
	}
	params->openShutter = shutter;
	params->exposureTime = (unsigned long)floor(ccd->duration * 100.0 + 0.5);
	params->readoutMode = mode;
	params->left = (unsigned short)(ccd->left / ccd->bin_x);
	params->top = (unsigned short)(ccd->top / ccd->bin_y);
	params->width = (unsigned short)(ccd->width / ccd->bin_x);
	params->height = (unsigned short)(ccd->height / ccd->bin_y);
	if (c == SBIG_IMAGING && status == 8) {
		// The tracking CCD exposes: starting now would close the shutter on it. Wait for it without
		// holding the SDK lock.
		sbig_end();
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Need to wait for the secondary CCD to finish (status = 0x%x)", status);
		ccd->phase = SBIG_WAIT_TRACKER;
		indigo_ccd_exposure_setup(device);
		indigo_ccd_suspend_countdown(device);
		*delay = SBIG_TRACKER_WAIT_POLL;
		return true;
	}
	res = sbig_cmd(CC_START_EXPOSURE2, params, NULL);
	sbig_end();
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_START_EXPOSURE2 = %d (%s)", res, sbig_error_string(res));
		return false;
	}
	sbig_exposing(device, ccd);
	indigo_ccd_exposure_setup(device);
	*delay = ccd->duration;
	return true;
}

// One readout in one locked section: freeze, END_EXPOSURE, START_READOUT, every line, END_READOUT,
// unfreeze (SBIG requires the explicit END_EXPOSURE and one readout at a time).
static bool sbig_readout(indigo_device *device, int c) {
	sbig_ccd *ccd = PRIVATE_DATA->ccd + c;
	if (!sbig_begin(device)) {
		return false;
	}
	if (c == SBIG_IMAGING && X_SBIG_FREEZE_TEC_ENABLED_ITEM->sw.value) {
		sbig_freeze_tec_locked(true);
	}
	StartReadoutParams readout = { .ccd = ccd->params.ccd, .readoutMode = ccd->params.readoutMode, .top = ccd->params.top, .left = ccd->params.left, .height = ccd->params.height, .width = ccd->params.width };
	EndExposureParams end = { .ccd = readout.ccd };
	short res;
	if (c == SBIG_TRACKING) {
		unsigned short status = 0;
		res = sbig_command_status(CC_START_EXPOSURE2, &status);
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_QUERY_COMMAND_STATUS error = %d (%s)", res, sbig_error_string(res));
			sbig_end();
			return false;
		}
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Secondary CCD: status = 0x%x", status);
		if ((status & 2) == 2) {
			// The imaging CCD exposes: no shutter delay for the tracking CCD.
			end.ccd |= END_SKIP_DELAY;
		}
	}
	res = sbig_cmd(CC_END_EXPOSURE, &end, NULL);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_END_EXPOSURE error = %d (%s)", res, sbig_error_string(res));
	}
	bool ok = true;
	res = sbig_cmd(CC_START_READOUT, &readout, NULL);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_START_READOUT error = %d (%s)", res, sbig_error_string(res));
		ok = false;
	} else {
		ReadoutLineParams line_params = { .ccd = readout.ccd, .readoutMode = readout.readoutMode, .pixelStart = readout.left, .pixelLength = readout.width };
		unsigned char *frame = ccd->buffer + FITS_HEADER_SIZE;
		for (int line = 0; line < readout.height; line++) {
			res = sbig_cmd(CC_READOUT_LINE, &line_params, frame + 2 * (line * readout.width));
			if (res != CE_NO_ERROR) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_READOUT_LINE error = %d (%s)", res, sbig_error_string(res));
				ok = false;
			}
		}
		EndReadoutParams end_readout = { .ccd = readout.ccd };
		res = sbig_cmd(CC_END_READOUT, &end_readout, NULL);
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_END_READOUT error = %d (%s)", res, sbig_error_string(res));
			ok = false;
		}
	}
	if (c == SBIG_IMAGING) {
		sbig_freeze_tec_locked(false);
	}
	sbig_end();
	return ok;
}

static void sbig_exposure_failed(indigo_device *device, const char *message) {
	sbig_leave_tracker_wait(device, PRIVATE_DATA->ccd + sbig_ccd_index(device));
	PRIVATE_DATA->ccd[sbig_ccd_index(device)].phase = SBIG_IDLE;
	indigo_ccd_failure_cleanup(device);
	CCD_EXPOSURE_PROPERTY->state = INDIGO_ALERT_STATE;
	indigo_update_property(device, CCD_EXPOSURE_PROPERTY, "%s", message);
}

// Shared by both CCDs; runs on the camera's queue.
static void ccd_exposure_finalizer(indigo_device *device) {
	int c = sbig_ccd_index(device);
	sbig_ccd *ccd = PRIVATE_DATA->ccd + c;
	if (!IS_CONNECTED || ccd->phase == SBIG_IDLE) {
		return;
	}
	unsigned short status = 0;
	short res;
	if (ccd->phase == SBIG_WAIT_TRACKER) {
		if (!sbig_begin(device)) {
			sbig_exposure_failed(device, "Exposure failed.");
			return;
		}
		if ((res = sbig_command_status(CC_START_EXPOSURE2, &status)) != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_QUERY_COMMAND_STATUS error = %d (%s)", res, sbig_error_string(res));
			sbig_end();
			sbig_exposure_failed(device, "Exposure failed.");
			return;
		}
		if (status == 8) {
			sbig_end();
			indigo_execute_handler_in(device, SBIG_TRACKER_WAIT_POLL, ccd_exposure_finalizer);
			return;
		}
		res = sbig_cmd(CC_START_EXPOSURE2, &ccd->params, NULL);
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_START_EXPOSURE2 = %d (%s)", res, sbig_error_string(res));
		}
		sbig_end();
		sbig_leave_tracker_wait(device, ccd);
		if (res != CE_NO_ERROR) {
			sbig_exposure_failed(device, "Exposure failed.");
			return;
		}
		sbig_exposing(device, ccd);
		indigo_execute_handler_in(device, ccd->duration, ccd_exposure_finalizer);
		return;
	}
	bool complete = false;
	if (sbig_begin(device)) {
		res = sbig_command_status(CC_START_EXPOSURE2, &status);
		sbig_end();
		int mask = c == SBIG_IMAGING ? 3 : 12;
		complete = res == CE_NO_ERROR && (status & mask) == mask;
	}
	if (!complete) {
		if (indigo_monotonic_time() >= ccd->complete_deadline) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Exposure error: did not complete in time.");
			if (sbig_begin(device)) {
				sbig_end_exposure_locked(device, c);
				sbig_end();
			}
			sbig_exposure_failed(device, "Exposure did not complete in time");
			return;
		}
		indigo_execute_handler_in(device, SBIG_COMPLETE_POLL, ccd_exposure_finalizer);
		return;
	}
	CCD_EXPOSURE_ITEM->number.value = 0;
	indigo_update_property(device, CCD_EXPOSURE_PROPERTY, NULL);
	indigo_set_handler_max_run_time(0);
	bool ok = sbig_readout(device, c);
	ccd->phase = SBIG_IDLE;
	if (!ok) {
		sbig_exposure_failed(device, "Exposure failed");
		return;
	}
	// A colour CCD read without binning has the BGGR pattern at the sensor origin; a subframe at an odd
	// column or row starts with another one. The framework derives XBAYROFF/YBAYROFF from BAYERPAT.
	static const char *patterns[2][2] = { { "BGGR", "GBRG" }, { "GRBG", "RGGB" } };
	indigo_fits_keyword keywords[] = {
		{ INDIGO_FITS_STRING, "BAYERPAT", .string = patterns[ccd->top % 2][ccd->left % 2], "Bayer color pattern" },
		{ 0 }
	};
	bool bayer = c == SBIG_IMAGING && (PRIVATE_DATA->info6.ccdBits & 0x03) == 0x01 && ccd->bin_x == 1 && ccd->bin_y == 1;
	indigo_process_image_with_binning(device, ccd->buffer, ccd->width / ccd->bin_x, ccd->height / ccd->bin_y, ccd->bpp, ccd->bin_x, ccd->bin_y, true, true, bayer ? keywords : NULL, false);
	CCD_EXPOSURE_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, CCD_EXPOSURE_PROPERTY, NULL);
}

// Width aligned to 8 and height to 2 (unless full size), at least 64 binned pixels, 8 or 16 bits.
static void sbig_frame_rules(indigo_device *device) {
	if (CCD_FRAME_WIDTH_ITEM->number.value != CCD_FRAME_WIDTH_ITEM->number.max) {
		CCD_FRAME_WIDTH_ITEM->number.value = CCD_FRAME_WIDTH_ITEM->number.target = 8 * (int)(CCD_FRAME_WIDTH_ITEM->number.value / 8);
	}
	if (CCD_FRAME_HEIGHT_ITEM->number.value != CCD_FRAME_HEIGHT_ITEM->number.max) {
		CCD_FRAME_HEIGHT_ITEM->number.value = CCD_FRAME_HEIGHT_ITEM->number.target = 2 * (int)(CCD_FRAME_HEIGHT_ITEM->number.value / 2);
	}
	if (CCD_FRAME_WIDTH_ITEM->number.value / CCD_BIN_HORIZONTAL_ITEM->number.value < 64) {
		CCD_FRAME_WIDTH_ITEM->number.value = 64 * CCD_BIN_HORIZONTAL_ITEM->number.value;
	}
	if (CCD_FRAME_HEIGHT_ITEM->number.value / CCD_BIN_VERTICAL_ITEM->number.value < 64) {
		CCD_FRAME_HEIGHT_ITEM->number.value = 64 * CCD_BIN_VERTICAL_ITEM->number.value;
	}
	CCD_FRAME_BITS_PER_PIXEL_ITEM->number.value = CCD_FRAME_BITS_PER_PIXEL_ITEM->number.value < 12.0 ? 8.0 : 16.0;
}

// SBIG requires equal horizontal and vertical binning, so a change of one sets the other; CCD_MODE
// follows the bins as in the base CCD driver.
static void sbig_bin_rules(indigo_device *device, int c) {
	if ((int)CCD_BIN_HORIZONTAL_ITEM->number.value != PRIVATE_DATA->ccd[c].prev_bin_x) {
		CCD_BIN_VERTICAL_ITEM->number.value = CCD_BIN_HORIZONTAL_ITEM->number.value;
	} else if ((int)CCD_BIN_VERTICAL_ITEM->number.value != PRIVATE_DATA->ccd[c].prev_bin_y) {
		CCD_BIN_HORIZONTAL_ITEM->number.value = CCD_BIN_VERTICAL_ITEM->number.value;
	}
	char name[32];
	snprintf(name, sizeof(name), "BIN_%dx%d", (int)CCD_BIN_HORIZONTAL_ITEM->number.value, (int)CCD_BIN_VERTICAL_ITEM->number.value);
	for (int i = 0; i < CCD_MODE_PROPERTY->count; i++) {
		CCD_MODE_PROPERTY->items[i].sw.value = !strcmp(CCD_MODE_PROPERTY->items[i].name, name);
	}
	CCD_MODE_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, CCD_MODE_PROPERTY, NULL);
}

// ------------------------------------------------------------------ guider relays

static short sbig_relay_map_locked(unsigned short *relay_map) {
	QueryCommandStatusParams params = { .command = CC_ACTIVATE_RELAY };
	QueryCommandStatusResults results;
	short res = sbig_cmd(CC_QUERY_COMMAND_STATUS, &params, &results);
	if (res == CE_NO_ERROR) {
		*relay_map = results.status;
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "*relay_map = Ox%x", *relay_map);
	}
	return res;
}

static short sbig_activate_relays_locked(unsigned short relay_map) {
	ActivateRelayParams params = { 0 };
	if (relay_map & RELAY_EAST) {
		params.tXPlus = RELAY_MAX_PULSE;
	}
	if (relay_map & RELAY_WEST) {
		params.tXMinus = RELAY_MAX_PULSE;
	}
	if (relay_map & RELAY_NORTH) {
		params.tYMinus = RELAY_MAX_PULSE;
	}
	if (relay_map & RELAY_SOUTH) {
		params.tYPlus = RELAY_MAX_PULSE;
	}
	return sbig_cmd(CC_ACTIVATE_RELAY, &params, NULL);
}

// Read-modify-write of the relay map: the relays in `clear` are released and those in `set` energised
// for RELAY_MAX_PULSE; the timeout is the safety net, the finalizer ends the pulse. A release goes out
// even when the relay status cannot be read; replacement requests require a successful status.
// A fallback release preserves the cached opposite axis until its own finalizer runs.
static bool sbig_relays_update(indigo_device *device, unsigned short clear, unsigned short set, bool release_on_error) {
	pthread_mutex_lock(&sbig_mutex);
	unsigned short relay_map = 0;
	short res = sbig_set_handle(PRIVATE_DATA->handle);
	if (res == CE_NO_ERROR) {
		res = sbig_relay_map_locked(&relay_map);
	}
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "sbig_get_relaymap(%d) = %d (%s)", PRIVATE_DATA->handle, res, sbig_error_string(res));
		relay_map = PRIVATE_DATA->relay_map;
	}
	if (res == CE_NO_ERROR || (set == 0 && release_on_error)) {
		relay_map = (relay_map & ~clear) | set;
		res = sbig_set_handle(PRIVATE_DATA->handle);
		if (res == CE_NO_ERROR) {
			res = sbig_activate_relays_locked(relay_map);
		}
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "sbig_set_relaymap(%d) = %d (%s)", PRIVATE_DATA->handle, res, sbig_error_string(res));
		}
	}
	pthread_mutex_unlock(&sbig_mutex);
	if (res == CE_NO_ERROR) {
		PRIVATE_DATA->relay_map = relay_map;
	}
	return res == CE_NO_ERROR;
}

// ------------------------------------------------------------------ AO

static short sbig_ao_tip_tilt(indigo_device *device, double x_deflection, double y_deflection) {
	AOTipTiltParams params = { .xDeflection = (unsigned short)round(fmin(4095.0, (1.0 + x_deflection) * 2048.0)), .yDeflection = (unsigned short)round(fmin(4095.0, (1.0 + y_deflection) * 2048.0)) };
	if (!sbig_begin(device)) {
		return CE_BAD_PARAMETER;
	}
	short res = sbig_cmd(CC_AO_TIP_TILT, &params, NULL);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_AO_TIP_TILT error = %d (%s)", res, sbig_error_string(res));
	}
	sbig_end();
	return res;
}

static short sbig_ao_center(indigo_device *device) {
	if (!sbig_begin(device)) {
		return CE_BAD_PARAMETER;
	}
	short res = sbig_cmd(CC_AO_CENTER, NULL, NULL);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_AO_CENTER error = %d (%s)", res, sbig_error_string(res));
	}
	sbig_end();
	return res;
}

// ------------------------------------------------------------------ Ethernet pseudo device

// Converts the resolved dotted IPv4 address to the SDK form, 192.168.0.1 = 0xC0A80001 (SBIGUDrv.pdf 3.1.3).
static bool sbig_resolve(const char *host, unsigned long *ip_address) {
	char buffer[INDIGO_VALUE_SIZE];
	snprintf(buffer, sizeof(buffer), "%s", host);
	int family = 0;
	unsigned a, b, c, d;
	char rest;
	if (!indigo_resolve_host(buffer, &family) || sscanf(buffer, "%u.%u.%u.%u%c", &a, &b, &c, &d, &rest) != 4 || a > 255 || b > 255 || c > 255 || d > 255) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "Can't resolve '%s' to an IPv4 address", host);
		return false;
	}
	*ip_address = (unsigned long)a << 24 | (unsigned long)b << 16 | (unsigned long)c << 8 | d;
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "IP: 0x%lX", *ip_address);
	return true;
}

// Detaches the network camera, slaves first (their master stays valid until the last detach).
static void sbig_eth_remove_cameras(void) {
	for (int i = SBIG_SLOTS - 1; i >= 0; i--) {
		if (eth_devices[i] != NULL) {
			indigo_detach_device(eth_devices[i]);
			indigo_safe_free(eth_devices[i]);
			eth_devices[i] = NULL;
		}
	}
	if (eth_private_data != NULL) {
		for (int c = 0; c < 2; c++) {
			if (eth_private_data->ccd[c].buffer != NULL) {
				indigo_safe_free(eth_private_data->ccd[c].buffer);
			}
		}
		indigo_safe_free(eth_private_data);
		eth_private_data = NULL;
	}
}

// Probes the network camera and attaches its logical devices from the generated templates; any failed
// attach detaches what was attached and frees everything.
static bool sbig_eth_add_cameras(unsigned long ip_address) {
	sbig_private_data *private_data = indigo_safe_malloc(sizeof(sbig_private_data));
	private_data->handle = INVALID_HANDLE_VALUE;
	pthread_mutex_lock(&sbig_mutex);
	bool result = sbig_probe_locked(private_data, DEV_ETH, ip_address, "NET");
	pthread_mutex_unlock(&sbig_mutex);
	if (!result) {
		indigo_safe_free(private_data);
		return false;
	}
	eth_private_data = private_data;
	indigo_device *templates[SBIG_SLOTS] = { &imager_ccd_template, &guider_template, &guider_ccd_template, &wheel_template, &ao_template };
	const char *names[SBIG_SLOTS] = { private_data->camera_name, private_data->guider_name, private_data->guider_ccd_name, private_data->wheel_name, private_data->ao_name };
	for (int i = 0; i < SBIG_SLOTS; i++) {
		if (i == 2 && !private_data->has_tracking_ccd) {
			continue;
		}
		indigo_device *device = indigo_safe_malloc_copy(sizeof(indigo_device), templates[i]);
		snprintf(device->name, INDIGO_NAME_SIZE, "%s", names[i]);
		device->private_data = private_data;
		device->master_device = eth_devices[0] != NULL ? eth_devices[0] : device;
		if (indigo_attach_device(device) != INDIGO_OK) {
			indigo_safe_free(device);
			sbig_eth_remove_cameras();
			return false;
		}
		eth_devices[i] = device;
	}
	return true;
}

static indigo_result eth_attach(indigo_device *device) {
	assert(device != NULL);
	if (indigo_device_attach(device, DRIVER_NAME, DRIVER_VERSION, 0) == INDIGO_OK) {
		INFO_PROPERTY->count = 2;
		DEVICE_PORT_PROPERTY->hidden = false;
		indigo_set_text_item_value(DEVICE_PORT_ITEM, "192.168.0.100");
		INDIGO_COPY_VALUE(DEVICE_PORT_PROPERTY->label, "Remote camera");
		INDIGO_COPY_VALUE(DEVICE_PORT_ITEM->label, "IP address / hostname");
		DEVICE_PORTS_PROPERTY->hidden = true;
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return indigo_device_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

// Runs on the driver queue, serialized with USB plug/unplug and every connection handler.
static void eth_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		indigo_set_handler_max_run_time(0);
		char host[INDIGO_VALUE_SIZE];
		snprintf(host, sizeof(host), "%s", indigo_get_text_item_value(DEVICE_PORT_ITEM));
		indigo_update_property(device, CONNECTION_PROPERTY, "Connecting to %s. This may take several minutes.", host);
		unsigned long ip_address = 0;
		if (sbig_resolve(host, &ip_address) && sbig_eth_add_cameras(ip_address)) {
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
			indigo_send_message(device, ALERT_PROPERTY, "Connecting to %s failed.", host);
		}
	} else {
		sbig_eth_remove_cameras();
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_device_change_property(device, NULL, CONNECTION_PROPERTY);
}

static indigo_result eth_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		if (driver_queue == NULL) {
			INDIGO_UPDATE_PROPERTY_STATE(CONNECTION_PROPERTY, INDIGO_ALERT_STATE, "Driver is not running");
			return INDIGO_OK;
		}
		INDIGO_PROCESS_QUEUED_CONNECT(driver_queue, &driver_queue_mutex, eth_connection_handler);
		return INDIGO_OK;
	}
	return indigo_device_change_property(device, client, property);
}

static indigo_result eth_detach(indigo_device *device) {
	assert(device != NULL);
	indigo_queue_remove(driver_queue, device, NULL);
	if (IS_CONNECTED || eth_private_data != NULL || (CONNECTION_DISCONNECTED_ITEM->sw.value && CONNECTION_PROPERTY->state == INDIGO_BUSY_STATE)) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		eth_connection_handler(device);
	}
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_device_detach(device);
}

static indigo_device eth_template = INDIGO_DEVICE_INITIALIZER("SBIG Ethernet Device", eth_attach, indigo_device_enumerate_properties, eth_change_property, NULL, eth_detach);

static void sbig_driver_cleanup(void) {
	if (eth_device != NULL) {
		indigo_detach_device(eth_device);
		indigo_safe_free(eth_device);
		eth_device = NULL;
	}
	sbig_eth_remove_cameras();
	if (global_handle == INVALID_HANDLE_VALUE) {
		return;
	}
	pthread_mutex_lock(&sbig_mutex);
	short res = sbig_set_handle(global_handle);
	if (res != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "error set_sbig_handle() = %d (%s)", res, sbig_error_string(res));
	}
	if (res == CE_NO_ERROR) {
		res = sbig_cmd(CC_CLOSE_DRIVER, NULL, NULL);
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_CLOSE_DRIVER error = %d (%s)", res, sbig_error_string(res));
		}
	}
	global_handle = INVALID_HANDLE_VALUE;
	pthread_mutex_unlock(&sbig_mutex);
}

// ------------------------------------------------------------------ filter wheel

static short sbig_cfw_locked(unsigned short model, unsigned short command, unsigned long param, CFWResults *results) {
	CFWParams params = { .cfwModel = model, .cfwCommand = command, .cfwParam1 = param };
	return sbig_cmd(CC_CFW, &params, results);
}

// Detects an auto-detectable wheel (CFW-8 and CFW-6A cannot be detected) and opens the wheel of the
// selected model; fails when no wheel answers.
static bool sbig_wheel_open(indigo_device *device) {
	CFWResults results;
	short res;
	if (!sbig_begin(device)) {
		return false;
	}
	if (X_SBIG_WHEEL_MODEL_CFW6A_ITEM->sw.value) {
		PRIVATE_DATA->fw_model = CFWSEL_CFW6A;
		PRIVATE_DATA->fw_count = 6;
	} else if (X_SBIG_WHEEL_MODEL_CFW8_ITEM->sw.value) {
		PRIVATE_DATA->fw_model = CFWSEL_CFW8;
		PRIVATE_DATA->fw_count = 5;
	} else {
		if ((res = sbig_cfw_locked(CFWSEL_AUTO, CFWC_OPEN_DEVICE, 0, &results)) != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CFWC_OPEN_DEVICE error = %d (%s), no filter wheel found", res, sbig_error_string(res));
			sbig_end();
			return false;
		}
		res = sbig_cfw_locked(CFWSEL_AUTO, CFWC_GET_INFO, CFWG_FIRMWARE_VERSION, &results);
		unsigned short model = results.cfwModel;
		int count = (int)results.cfwResult2;
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CFWC_GET_INFO error = %d (%s), no filter wheel found", res, sbig_error_string(res));
		}
		CFWResults close_results;
		if (sbig_cfw_locked(CFWSEL_AUTO, CFWC_CLOSE_DEVICE, 0, &close_results) != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CFWC_CLOSE_DEVICE error");
		}
		if (res != CE_NO_ERROR || sbig_cfw_type(model) == NULL || model == CFWSEL_CFW8 || model == CFWSEL_CFW6A || count < 1) {
			if (res == CE_NO_ERROR) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "Filter wheel model %d with %d positions not supported", model, count);
			}
			sbig_end();
			return false;
		}
		PRIVATE_DATA->fw_model = model;
		PRIVATE_DATA->fw_count = count;
	}
	if ((res = sbig_cfw_locked(PRIVATE_DATA->fw_model, CFWC_OPEN_DEVICE, 0, &results)) != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CFWC_OPEN_DEVICE error = %d (%s).", res, sbig_error_string(res));
		sbig_end();
		return false;
	}
	if ((res = sbig_cfw_locked(PRIVATE_DATA->fw_model, CFWC_QUERY, 0, &results)) != CE_NO_ERROR) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "CFWC_QUERY error = %d (%s).", res, sbig_error_string(res));
		sbig_cfw_locked(PRIVATE_DATA->fw_model, CFWC_CLOSE_DEVICE, 0, &results);
		sbig_end();
		return false;
	}
	PRIVATE_DATA->fw_current_slot = results.cfwPosition;
	PRIVATE_DATA->fw_initial_move = results.cfwPosition == 0;
	if (results.cfwPosition == 0) {
		// The wheel does not report its position: send it to the first slot.
		INDIGO_DRIVER_LOG(DRIVER_NAME, "The attached filter wheel does not report current filter.");
		PRIVATE_DATA->fw_target_slot = 1;
		if ((res = sbig_cfw_locked(PRIVATE_DATA->fw_model, CFWC_GOTO, PRIVATE_DATA->fw_target_slot, &results)) != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CFWC_GOTO error = %d (%s).", res, sbig_error_string(res));
			sbig_cfw_locked(PRIVATE_DATA->fw_model, CFWC_CLOSE_DEVICE, 0, &results);
			sbig_end();
			return false;
		}
	}
	sbig_end();
	WHEEL_SLOT_ITEM->number.max = WHEEL_SLOT_NAME_PROPERTY->count = WHEEL_SLOT_OFFSET_PROPERTY->count = PRIVATE_DATA->fw_count;
	INDIGO_DRIVER_LOG(DRIVER_NAME, "Filter wheel %s with %d positions", sbig_cfw_type(PRIVATE_DATA->fw_model), PRIVATE_DATA->fw_count);
	return true;
}

static void wheel_move_finalizer(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	CFWResults results;
	short res = CE_BAD_PARAMETER;
	if (sbig_begin(device)) {
		res = sbig_cfw_locked(PRIVATE_DATA->fw_model, CFWC_QUERY, 0, &results);
		if (res != CE_NO_ERROR) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CFWC_QUERY error = %d (%s).", res, sbig_error_string(res));
		}
		sbig_end();
	}
	if (res != CE_NO_ERROR) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
		return;
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "CFWC_QUERY cfwr.cfwPosition = %d", results.cfwPosition);
	PRIVATE_DATA->fw_current_slot = results.cfwPosition;
	if (results.cfwStatus == CFWS_IDLE && results.cfwPosition == 0) {
		// Some wheels do not report their position.
		PRIVATE_DATA->fw_current_slot = PRIVATE_DATA->fw_target_slot;
	}
	WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->fw_current_slot;
	if (results.cfwStatus == CFWS_IDLE) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_OK_STATE;
	} else if (indigo_monotonic_time() >= PRIVATE_DATA->fw_deadline) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, "Filter wheel did not reach the slot in %d s", SBIG_WHEEL_TIMEOUT);
		return;
	} else {
		indigo_execute_handler_in(device, SBIG_WHEEL_POLL, wheel_move_finalizer);
	}
	indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
}

//- code

//+ guider.code

static void guider_ra_finalizer(indigo_device *device) {
	bool ok = sbig_relays_update(device, RELAY_EAST | RELAY_WEST, 0, true);
	GUIDER_GUIDE_EAST_ITEM->number.value = GUIDER_GUIDE_WEST_ITEM->number.value = 0;
	GUIDER_GUIDE_RA_PROPERTY->state = ok && !PRIVATE_DATA->ra_replacement_failed ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	indigo_update_property(device, GUIDER_GUIDE_RA_PROPERTY, NULL);
}

static void guider_dec_finalizer(indigo_device *device) {
	bool ok = sbig_relays_update(device, RELAY_NORTH | RELAY_SOUTH, 0, true);
	GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.value = 0;
	GUIDER_GUIDE_DEC_PROPERTY->state = ok && !PRIVATE_DATA->dec_replacement_failed ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	indigo_update_property(device, GUIDER_GUIDE_DEC_PROPERTY, NULL);
}

//- guider.code

#pragma mark - High level code (imager_ccd)
// device_id: imager_ccd type: ccd

static void imager_ccd_timer_callback(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	//+ imager_ccd.on_timer
	if (!sbig_temperature_suppressed(device)) {
		if (sbig_set_cooler(device)) {
			double diff = PRIVATE_DATA->current_temperature - PRIVATE_DATA->target_temperature;
			if (CCD_COOLER_ON_ITEM->sw.value) {
				CCD_TEMPERATURE_PROPERTY->state = fabs(diff) > TEMP_THRESHOLD ? INDIGO_BUSY_STATE : INDIGO_OK_STATE;
			} else {
				CCD_TEMPERATURE_PROPERTY->state = INDIGO_OK_STATE;
			}
			CCD_TEMPERATURE_ITEM->number.value = PRIVATE_DATA->current_temperature;
			CCD_COOLER_POWER_PROPERTY->state = INDIGO_OK_STATE;
			CCD_COOLER_POWER_ITEM->number.value = PRIVATE_DATA->cooler_power;
		} else {
			CCD_TEMPERATURE_PROPERTY->state = INDIGO_ALERT_STATE;
			CCD_COOLER_POWER_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		if (CCD_COOLER_PROPERTY->state != INDIGO_OK_STATE) {
			CCD_COOLER_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, CCD_COOLER_PROPERTY, NULL);
		}
		indigo_update_property(device, CCD_TEMPERATURE_PROPERTY, NULL);
		indigo_update_property(device, CCD_COOLER_POWER_PROPERTY, NULL);
	}
	indigo_execute_handler_in(device, TEMP_CHECK_TIME, imager_ccd_timer_callback);
	//- imager_ccd.on_timer
}

static void imager_ccd_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		if (PRIVATE_DATA->count == 0) {
			connection_result = sbig_open(device);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			//+ imager_ccd.on_connect
			indigo_lock_master_device(device);
			connection_result = sbig_ccd_connect(device, SBIG_IMAGING);
			indigo_unlock_master_device(device);
			//- imager_ccd.on_connect
		}
		if (connection_result) {
			indigo_define_property(device, X_SBIG_FREEZE_TEC_PROPERTY, NULL);
			indigo_define_property(device, X_SBIG_ABG_STATE_PROPERTY, NULL);
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s", device->name);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s", device->name);
			if (PRIVATE_DATA->count > 0 && --PRIVATE_DATA->count == 0) {
				sbig_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		//+ imager_ccd.on_disconnect
		indigo_lock_master_device(device);
		sbig_ccd_disconnect(device, SBIG_IMAGING);
		indigo_unlock_master_device(device);
		//- imager_ccd.on_disconnect
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			CCD_EXPOSURE_PROPERTY,
			CCD_ABORT_EXPOSURE_PROPERTY,
			CCD_BIN_PROPERTY,
			CCD_FRAME_PROPERTY,
			CCD_COOLER_PROPERTY,
			CCD_TEMPERATURE_PROPERTY,
			X_SBIG_FREEZE_TEC_PROPERTY,
			X_SBIG_ABG_STATE_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		indigo_delete_property(device, X_SBIG_FREEZE_TEC_PROPERTY, NULL);
		indigo_delete_property(device, X_SBIG_ABG_STATE_PROPERTY, NULL);
		if (--PRIVATE_DATA->count == 0) {
			sbig_close(device);
		}
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_ccd_change_property(device, NULL, CONNECTION_PROPERTY);
	if (IS_CONNECTED) {
		indigo_execute_handler(device, imager_ccd_timer_callback);
	}
}

static void imager_ccd_ccd_exposure_handler(indigo_device *device) {
	//+ imager_ccd.CCD_EXPOSURE.on_change
	double delay = 0;
	if (sbig_exposure_start(device, SBIG_IMAGING, &delay)) {
		indigo_execute_handler_in(device, delay, ccd_exposure_finalizer);
	} else {
		indigo_ccd_failure_cleanup(device);
		CCD_EXPOSURE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_EXPOSURE_PROPERTY, "Exposure failed.");
	}
	//- imager_ccd.CCD_EXPOSURE.on_change
}

static void imager_ccd_ccd_abort_exposure_handler(indigo_device *device) {
	//+ imager_ccd.CCD_ABORT_EXPOSURE.on_change
	// The urgent abort may overtake a queued start; cancel it with the pending completion.
	indigo_cancel_pending_handler(device, imager_ccd_ccd_exposure_handler);
	indigo_cancel_pending_handler(device, ccd_exposure_finalizer);
	sbig_ccd_abort(device, SBIG_IMAGING);
	indigo_ccd_abort_exposure_cleanup(device);
	//- imager_ccd.CCD_ABORT_EXPOSURE.on_change
}

static void imager_ccd_ccd_bin_handler(indigo_device *device) {
	CCD_BIN_PROPERTY->state = INDIGO_OK_STATE;
	//+ imager_ccd.CCD_BIN.on_change
	sbig_bin_rules(device, SBIG_IMAGING);
	//- imager_ccd.CCD_BIN.on_change
	indigo_update_property(device, CCD_BIN_PROPERTY, NULL);
}

static void imager_ccd_ccd_frame_handler(indigo_device *device) {
	CCD_FRAME_PROPERTY->state = INDIGO_OK_STATE;
	//+ imager_ccd.CCD_FRAME.on_change
	sbig_frame_rules(device);
	//- imager_ccd.CCD_FRAME.on_change
	indigo_update_property(device, CCD_FRAME_PROPERTY, NULL);
}

static void imager_ccd_ccd_cooler_handler(indigo_device *device) {
	//+ imager_ccd.CCD_COOLER.on_change
	CCD_COOLER_PROPERTY->state = INDIGO_BUSY_STATE;
	//- imager_ccd.CCD_COOLER.on_change
	indigo_update_property(device, CCD_COOLER_PROPERTY, NULL);
}

static void imager_ccd_ccd_temperature_handler(indigo_device *device) {
	//+ imager_ccd.CCD_TEMPERATURE.on_change
	CCD_TEMPERATURE_PROPERTY->state = INDIGO_BUSY_STATE;
	PRIVATE_DATA->target_temperature = CCD_TEMPERATURE_ITEM->number.target;
	if (CCD_COOLER_ON_ITEM->sw.value) {
		indigo_send_message(device, OK_PROPERTY, "Target Temperature = %.2f", PRIVATE_DATA->target_temperature);
	} else {
		indigo_send_message(device, OK_PROPERTY, "Target Temperature = %.2f but the cooler is OFF", PRIVATE_DATA->target_temperature);
	}
	//- imager_ccd.CCD_TEMPERATURE.on_change
	indigo_update_property(device, CCD_TEMPERATURE_PROPERTY, NULL);
}

#pragma mark - Device API (imager_ccd)

static indigo_result imager_ccd_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result imager_ccd_attach(indigo_device *device) {
	if (indigo_ccd_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		//+ imager_ccd.on_attach
		INFO_PROPERTY->count = 8;
		PRIVATE_DATA->ccd[SBIG_IMAGING].device = device;
		//- imager_ccd.on_attach
		CCD_EXPOSURE_PROPERTY->hidden = false;
		CCD_ABORT_EXPOSURE_PROPERTY->hidden = false;
		CCD_BIN_PROPERTY->hidden = false;
		CCD_FRAME_PROPERTY->hidden = false;
		CCD_COOLER_PROPERTY->hidden = false;
		CCD_TEMPERATURE_PROPERTY->hidden = false;
		X_SBIG_FREEZE_TEC_PROPERTY = indigo_init_switch_property(NULL, device->name, X_SBIG_FREEZE_TEC_PROPERTY_NAME, CCD_ADVANCED_GROUP, "Freeze TEC during readout", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (X_SBIG_FREEZE_TEC_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(X_SBIG_FREEZE_TEC_ENABLED_ITEM, X_SBIG_FREEZE_TEC_ENABLED_ITEM_NAME, "Enabled", false);
		indigo_init_switch_item(X_SBIG_FREEZE_TEC_DISABLED_ITEM, X_SBIG_FREEZE_TEC_DISABLED_ITEM_NAME, "Disabled", true);
		X_SBIG_ABG_STATE_PROPERTY = indigo_init_switch_property(NULL, device->name, X_SBIG_ABG_STATE_PROPERTY_NAME, CCD_ADVANCED_GROUP, "ABG State", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 4);
		if (X_SBIG_ABG_STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(X_SBIG_ABG_LOW_ITEM, X_SBIG_ABG_LOW_ITEM_NAME, "Clock Low, No ABG", true);
		indigo_init_switch_item(X_SBIG_ABG_CLK_LOW_ITEM, X_SBIG_ABG_CLK_LOW_ITEM_NAME, "Clock Low, ABG", false);
		indigo_init_switch_item(X_SBIG_ABG_CLK_MED_ITEM, X_SBIG_ABG_CLK_MED_ITEM_NAME, "Clock Medium, ABG", false);
		indigo_init_switch_item(X_SBIG_ABG_CLK_HI_ITEM, X_SBIG_ABG_CLK_HI_ITEM_NAME, "Clock High, ABG", false);
		X_SBIG_ABG_STATE_PROPERTY->hidden = true;
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return imager_ccd_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result imager_ccd_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(X_SBIG_FREEZE_TEC_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(X_SBIG_ABG_STATE_PROPERTY);
	}
	return indigo_ccd_enumerate_properties(device, client, property);
}

static indigo_result imager_ccd_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		INDIGO_PROCESS_QUEUED_CONNECT(driver_queue, &driver_queue_mutex, imager_ccd_connection_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_EXPOSURE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(CCD_EXPOSURE_PROPERTY, imager_ccd_ccd_exposure_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_ABORT_EXPOSURE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_URGENT_CHANGE(CCD_ABORT_EXPOSURE_PROPERTY, imager_ccd_ccd_abort_exposure_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_BIN_PROPERTY, property)) {
		//+ imager_ccd.CCD_BIN.on_change_request
		PRIVATE_DATA->ccd[SBIG_IMAGING].prev_bin_x = (int)CCD_BIN_HORIZONTAL_ITEM->number.value;
		PRIVATE_DATA->ccd[SBIG_IMAGING].prev_bin_y = (int)CCD_BIN_VERTICAL_ITEM->number.value;
		//- imager_ccd.CCD_BIN.on_change_request
		INDIGO_COPY_VALUES_PROCESS_SYNC_CHANGE(CCD_BIN_PROPERTY, imager_ccd_ccd_bin_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_FRAME_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_SYNC_CHANGE(CCD_FRAME_PROPERTY, imager_ccd_ccd_frame_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_COOLER_PROPERTY, property)) {
		//+ imager_ccd.CCD_COOLER.on_change_request
		// The next temperature poll applies the switch; a new request replaces one not applied yet.
		CCD_COOLER_PROPERTY->state = INDIGO_OK_STATE;
		//- imager_ccd.CCD_COOLER.on_change_request
		INDIGO_COPY_VALUES_PROCESS_CHANGE(CCD_COOLER_PROPERTY, imager_ccd_ccd_cooler_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_TEMPERATURE_PROPERTY, property)) {
		//+ imager_ccd.CCD_TEMPERATURE.on_change_request
		// The temperature is BUSY while it settles; a new setpoint is accepted meanwhile.
		CCD_TEMPERATURE_PROPERTY->state = INDIGO_OK_STATE;
		//- imager_ccd.CCD_TEMPERATURE.on_change_request
		INDIGO_COPY_TARGETS_PROCESS_CHANGE(CCD_TEMPERATURE_PROPERTY, imager_ccd_ccd_temperature_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(X_SBIG_FREEZE_TEC_PROPERTY, property)) {
		indigo_property_copy_values(X_SBIG_FREEZE_TEC_PROPERTY, property, false);
		X_SBIG_FREEZE_TEC_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, X_SBIG_FREEZE_TEC_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(X_SBIG_ABG_STATE_PROPERTY, property)) {
		indigo_property_copy_values(X_SBIG_ABG_STATE_PROPERTY, property, false);
		X_SBIG_ABG_STATE_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, X_SBIG_ABG_STATE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(CONFIG_PROPERTY, property)) {
		if (indigo_switch_match(CONFIG_SAVE_ITEM, property)) {
			indigo_save_property(device, NULL, X_SBIG_FREEZE_TEC_PROPERTY);
			indigo_save_property(device, NULL, X_SBIG_ABG_STATE_PROPERTY);
		}
	}
	return indigo_ccd_change_property(device, client, property);
}

static indigo_result imager_ccd_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		imager_ccd_connection_handler(device);
	}
	//+ imager_ccd.on_detach
	indigo_queue_remove(driver_queue, device, NULL);
	if (CONNECTION_DISCONNECTED_ITEM->sw.value && CONNECTION_PROPERTY->state == INDIGO_BUSY_STATE) {
		imager_ccd_connection_handler(device);
	}
	//- imager_ccd.on_detach
	indigo_release_property(X_SBIG_FREEZE_TEC_PROPERTY);
	indigo_release_property(X_SBIG_ABG_STATE_PROPERTY);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_ccd_detach(device);
}

#pragma mark - High level code (guider)

static void guider_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		if (PRIVATE_DATA->count == 0) {
			connection_result = sbig_open(device->master_device);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			//+ guider.on_connect
			PRIVATE_DATA->relay_map = 0;
			PRIVATE_DATA->ra_replacement_failed = PRIVATE_DATA->dec_replacement_failed = false;
			//- guider.on_connect
		}
		if (connection_result) {
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s", device->name);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s", device->name);
			if (PRIVATE_DATA->count > 0 && --PRIVATE_DATA->count == 0) {
				sbig_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		//+ guider.on_disconnect
		indigo_lock_master_device(device);
		if (PRIVATE_DATA->relay_map != 0) {
			sbig_relays_update(device, RELAY_NORTH | RELAY_SOUTH | RELAY_EAST | RELAY_WEST, 0, true);
		}
		PRIVATE_DATA->relay_map = 0;
		indigo_unlock_master_device(device);
		//- guider.on_disconnect
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			GUIDER_GUIDE_RA_PROPERTY,
			GUIDER_GUIDE_DEC_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		if (--PRIVATE_DATA->count == 0) {
			sbig_close(device);
		}
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_guider_change_property(device, NULL, CONNECTION_PROPERTY);
}

static void guider_guide_ra_handler(indigo_device *device) {
	//+ guider.GUIDER_GUIDE_RA.on_change
	int duration = 0;
	unsigned short relay = 0;
	if (GUIDER_GUIDE_EAST_ITEM->number.value > 0) {
		duration = (int)GUIDER_GUIDE_EAST_ITEM->number.value;
		relay = RELAY_EAST;
	} else if (GUIDER_GUIDE_WEST_ITEM->number.value > 0) {
		duration = (int)GUIDER_GUIDE_WEST_ITEM->number.value;
		relay = RELAY_WEST;
	}
	bool ok = true;
	if (relay != 0 || (PRIVATE_DATA->relay_map & (RELAY_EAST | RELAY_WEST))) {
		ok = sbig_relays_update(device, RELAY_EAST | RELAY_WEST, relay, false);
	}
	PRIVATE_DATA->ra_replacement_failed = !ok;
	if (ok) {
		indigo_cancel_pending_handler(device, guider_ra_finalizer);
	}
	if (ok && relay != 0) {
		GUIDER_GUIDE_RA_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_TIME, duration / 1000.0, guider_ra_finalizer);
	} else {
		GUIDER_GUIDE_EAST_ITEM->number.value = GUIDER_GUIDE_WEST_ITEM->number.value = 0;
		GUIDER_GUIDE_RA_PROPERTY->state = ok ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, GUIDER_GUIDE_RA_PROPERTY, NULL);
	//- guider.GUIDER_GUIDE_RA.on_change
}

static void guider_guide_dec_handler(indigo_device *device) {
	//+ guider.GUIDER_GUIDE_DEC.on_change
	int duration = 0;
	unsigned short relay = 0;
	if (GUIDER_GUIDE_NORTH_ITEM->number.value > 0) {
		duration = (int)GUIDER_GUIDE_NORTH_ITEM->number.value;
		relay = RELAY_NORTH;
	} else if (GUIDER_GUIDE_SOUTH_ITEM->number.value > 0) {
		duration = (int)GUIDER_GUIDE_SOUTH_ITEM->number.value;
		relay = RELAY_SOUTH;
	}
	bool ok = true;
	if (relay != 0 || (PRIVATE_DATA->relay_map & (RELAY_NORTH | RELAY_SOUTH))) {
		ok = sbig_relays_update(device, RELAY_NORTH | RELAY_SOUTH, relay, false);
	}
	PRIVATE_DATA->dec_replacement_failed = !ok;
	if (ok) {
		indigo_cancel_pending_handler(device, guider_dec_finalizer);
	}
	if (ok && relay != 0) {
		GUIDER_GUIDE_DEC_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_TIME, duration / 1000.0, guider_dec_finalizer);
	} else {
		GUIDER_GUIDE_NORTH_ITEM->number.value = GUIDER_GUIDE_SOUTH_ITEM->number.value = 0;
		GUIDER_GUIDE_DEC_PROPERTY->state = ok ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, GUIDER_GUIDE_DEC_PROPERTY, NULL);
	//- guider.GUIDER_GUIDE_DEC.on_change
}

#pragma mark - Device API (guider)

static indigo_result guider_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result guider_attach(indigo_device *device) {
	if (indigo_guider_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		GUIDER_GUIDE_RA_PROPERTY->hidden = false;
		GUIDER_GUIDE_DEC_PROPERTY->hidden = false;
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
		INDIGO_PROCESS_QUEUED_CONNECT(driver_queue, &driver_queue_mutex, guider_connection_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(GUIDER_GUIDE_RA_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_PRIORITY_CHANGE_ANYTIME(GUIDER_GUIDE_RA_PROPERTY, guider_guide_ra_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(GUIDER_GUIDE_DEC_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_PRIORITY_CHANGE_ANYTIME(GUIDER_GUIDE_DEC_PROPERTY, guider_guide_dec_handler);
		return INDIGO_OK;
	}
	return indigo_guider_change_property(device, client, property);
}

static indigo_result guider_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		guider_connection_handler(device);
	}
	//+ guider.on_detach
	indigo_queue_remove(driver_queue, device, NULL);
	if (CONNECTION_DISCONNECTED_ITEM->sw.value && CONNECTION_PROPERTY->state == INDIGO_BUSY_STATE) {
		guider_connection_handler(device);
	}
	//- guider.on_detach
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_guider_detach(device);
}

#pragma mark - High level code (guider_ccd)
// device_id: guider_ccd type: ccd

static void guider_ccd_timer_callback(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	//+ guider_ccd.on_timer
	if (!sbig_temperature_suppressed(device)) {
		double temperature = 0;
		short res = CE_BAD_PARAMETER;
		if (sbig_begin(device)) {
			res = sbig_get_temperature_locked(NULL, &temperature, NULL, NULL);
			sbig_end();
		}
		if (res == CE_NO_ERROR) {
			CCD_TEMPERATURE_ITEM->number.value = temperature;
			CCD_TEMPERATURE_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			CCD_TEMPERATURE_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		indigo_update_property(device, CCD_TEMPERATURE_PROPERTY, NULL);
	}
	indigo_execute_handler_in(device, TEMP_CHECK_TIME, guider_ccd_timer_callback);
	//- guider_ccd.on_timer
}

static void guider_ccd_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		if (PRIVATE_DATA->count == 0) {
			connection_result = sbig_open(device->master_device);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			//+ guider_ccd.on_connect
			indigo_lock_master_device(device);
			connection_result = sbig_ccd_connect(device, SBIG_TRACKING);
			indigo_unlock_master_device(device);
			//- guider_ccd.on_connect
		}
		if (connection_result) {
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s", device->name);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s", device->name);
			if (PRIVATE_DATA->count > 0 && --PRIVATE_DATA->count == 0) {
				sbig_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		//+ guider_ccd.on_disconnect
		indigo_lock_master_device(device);
		sbig_ccd_disconnect(device, SBIG_TRACKING);
		indigo_unlock_master_device(device);
		//- guider_ccd.on_disconnect
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			CCD_EXPOSURE_PROPERTY,
			CCD_ABORT_EXPOSURE_PROPERTY,
			CCD_BIN_PROPERTY,
			CCD_FRAME_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		if (--PRIVATE_DATA->count == 0) {
			sbig_close(device);
		}
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_ccd_change_property(device, NULL, CONNECTION_PROPERTY);
	if (IS_CONNECTED) {
		indigo_execute_handler(device, guider_ccd_timer_callback);
	}
}

static void guider_ccd_ccd_exposure_handler(indigo_device *device) {
	//+ guider_ccd.CCD_EXPOSURE.on_change
	double delay = 0;
	if (sbig_exposure_start(device, SBIG_TRACKING, &delay)) {
		indigo_execute_handler_in(device, delay, ccd_exposure_finalizer);
	} else {
		indigo_ccd_failure_cleanup(device);
		CCD_EXPOSURE_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, CCD_EXPOSURE_PROPERTY, "Exposure failed.");
	}
	//- guider_ccd.CCD_EXPOSURE.on_change
}

static void guider_ccd_ccd_abort_exposure_handler(indigo_device *device) {
	//+ guider_ccd.CCD_ABORT_EXPOSURE.on_change
	// The urgent abort may overtake a queued start; cancel it with the pending completion.
	indigo_cancel_pending_handler(device, guider_ccd_ccd_exposure_handler);
	indigo_cancel_pending_handler(device, ccd_exposure_finalizer);
	sbig_ccd_abort(device, SBIG_TRACKING);
	indigo_ccd_abort_exposure_cleanup(device);
	//- guider_ccd.CCD_ABORT_EXPOSURE.on_change
}

static void guider_ccd_ccd_bin_handler(indigo_device *device) {
	CCD_BIN_PROPERTY->state = INDIGO_OK_STATE;
	//+ guider_ccd.CCD_BIN.on_change
	sbig_bin_rules(device, SBIG_TRACKING);
	//- guider_ccd.CCD_BIN.on_change
	indigo_update_property(device, CCD_BIN_PROPERTY, NULL);
}

static void guider_ccd_ccd_frame_handler(indigo_device *device) {
	CCD_FRAME_PROPERTY->state = INDIGO_OK_STATE;
	//+ guider_ccd.CCD_FRAME.on_change
	sbig_frame_rules(device);
	//- guider_ccd.CCD_FRAME.on_change
	indigo_update_property(device, CCD_FRAME_PROPERTY, NULL);
}

#pragma mark - Device API (guider_ccd)

static indigo_result guider_ccd_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result guider_ccd_attach(indigo_device *device) {
	if (indigo_ccd_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		//+ guider_ccd.on_attach
		PRIVATE_DATA->ccd[SBIG_TRACKING].device = device;
		//- guider_ccd.on_attach
		CCD_EXPOSURE_PROPERTY->hidden = false;
		CCD_ABORT_EXPOSURE_PROPERTY->hidden = false;
		CCD_BIN_PROPERTY->hidden = false;
		CCD_FRAME_PROPERTY->hidden = false;
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return guider_ccd_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result guider_ccd_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	return indigo_ccd_enumerate_properties(device, client, property);
}

static indigo_result guider_ccd_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		INDIGO_PROCESS_QUEUED_CONNECT(driver_queue, &driver_queue_mutex, guider_ccd_connection_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_EXPOSURE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(CCD_EXPOSURE_PROPERTY, guider_ccd_ccd_exposure_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_ABORT_EXPOSURE_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_URGENT_CHANGE(CCD_ABORT_EXPOSURE_PROPERTY, guider_ccd_ccd_abort_exposure_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_BIN_PROPERTY, property)) {
		//+ guider_ccd.CCD_BIN.on_change_request
		PRIVATE_DATA->ccd[SBIG_TRACKING].prev_bin_x = (int)CCD_BIN_HORIZONTAL_ITEM->number.value;
		PRIVATE_DATA->ccd[SBIG_TRACKING].prev_bin_y = (int)CCD_BIN_VERTICAL_ITEM->number.value;
		//- guider_ccd.CCD_BIN.on_change_request
		INDIGO_COPY_VALUES_PROCESS_SYNC_CHANGE(CCD_BIN_PROPERTY, guider_ccd_ccd_bin_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(CCD_FRAME_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_SYNC_CHANGE(CCD_FRAME_PROPERTY, guider_ccd_ccd_frame_handler);
		return INDIGO_OK;
	}
	return indigo_ccd_change_property(device, client, property);
}

static indigo_result guider_ccd_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		guider_ccd_connection_handler(device);
	}
	//+ guider_ccd.on_detach
	indigo_queue_remove(driver_queue, device, NULL);
	if (CONNECTION_DISCONNECTED_ITEM->sw.value && CONNECTION_PROPERTY->state == INDIGO_BUSY_STATE) {
		guider_ccd_connection_handler(device);
	}
	//- guider_ccd.on_detach
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_ccd_detach(device);
}

#pragma mark - High level code (wheel)

static void wheel_timer_callback(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	//+ wheel.on_timer
	// The first position report follows the connection.
	PRIVATE_DATA->fw_deadline = indigo_monotonic_time() + SBIG_WHEEL_TIMEOUT;
	indigo_execute_handler_in(device, SBIG_WHEEL_POLL, wheel_move_finalizer);
	//- wheel.on_timer
}

static void wheel_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		if (PRIVATE_DATA->count == 0) {
			connection_result = sbig_open(device->master_device);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			//+ wheel.on_connect
			indigo_lock_master_device(device);
			connection_result = sbig_wheel_open(device);
			if (!connection_result) {
				indigo_send_message(device, ALERT_PROPERTY, "No filter wheel found");
			} else if (PRIVATE_DATA->fw_initial_move) {
				// The move to the first slot started at connect ends with the first position report.
				WHEEL_SLOT_PROPERTY->state = INDIGO_BUSY_STATE;
			}
			indigo_unlock_master_device(device);
			//- wheel.on_connect
		}
		if (connection_result) {
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s", device->name);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s", device->name);
			if (PRIVATE_DATA->count > 0 && --PRIVATE_DATA->count == 0) {
				sbig_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		//+ wheel.on_disconnect
		indigo_lock_master_device(device);
		if (sbig_begin(device)) {
			CFWResults results;
			sbig_cfw_locked(PRIVATE_DATA->fw_model, CFWC_CLOSE_DEVICE, 0, &results);
			sbig_end();
		}
		indigo_unlock_master_device(device);
		//- wheel.on_disconnect
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			WHEEL_SLOT_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		if (X_SBIG_WHEEL_MODEL_PROPERTY != NULL && X_SBIG_WHEEL_MODEL_PROPERTY->state == INDIGO_BUSY_STATE) {
			INDIGO_UPDATE_PROPERTY_STATE(X_SBIG_WHEEL_MODEL_PROPERTY, INDIGO_OK_STATE, NULL);
		}
		if (--PRIVATE_DATA->count == 0) {
			sbig_close(device);
		}
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_wheel_change_property(device, NULL, CONNECTION_PROPERTY);
	if (IS_CONNECTED) {
		indigo_execute_handler(device, wheel_timer_callback);
	}
}

static void wheel_slot_handler(indigo_device *device) {
	//+ wheel.WHEEL_SLOT.on_change
	// The first position report after connect may still be pending; one report chain at a time.
	indigo_cancel_pending_handler(device, wheel_move_finalizer);
	if (WHEEL_SLOT_ITEM->number.value == PRIVATE_DATA->fw_current_slot) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		PRIVATE_DATA->fw_target_slot = (int)WHEEL_SLOT_ITEM->number.value;
		WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->fw_current_slot;
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Requested filter %d", PRIVATE_DATA->fw_target_slot);
		short res = CE_BAD_PARAMETER;
		if (sbig_begin(device)) {
			CFWResults results;
			res = sbig_cfw_locked(PRIVATE_DATA->fw_model, CFWC_GOTO, PRIVATE_DATA->fw_target_slot, &results);
			if (res != CE_NO_ERROR) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "CFWC_GOTO error = %d (%s).", res, sbig_error_string(res));
			}
			sbig_end();
		}
		if (res == CE_NO_ERROR) {
			WHEEL_SLOT_PROPERTY->state = INDIGO_BUSY_STATE;
			PRIVATE_DATA->fw_deadline = indigo_monotonic_time() + SBIG_WHEEL_TIMEOUT;
			indigo_execute_handler_in(device, SBIG_WHEEL_POLL, wheel_move_finalizer);
		} else {
			WHEEL_SLOT_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	}
	indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
	//- wheel.WHEEL_SLOT.on_change
}

#pragma mark - Device API (wheel)

static indigo_result wheel_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result wheel_attach(indigo_device *device) {
	if (indigo_wheel_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		WHEEL_SLOT_PROPERTY->hidden = false;
		X_SBIG_WHEEL_MODEL_PROPERTY = indigo_init_switch_property(NULL, device->name, X_SBIG_WHEEL_MODEL_PROPERTY_NAME, WHEEL_MAIN_GROUP, "Filter wheel model", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 3);
		if (X_SBIG_WHEEL_MODEL_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(X_SBIG_WHEEL_MODEL_AUTO_ITEM, X_SBIG_WHEEL_MODEL_AUTO_ITEM_NAME, "Auto", true);
		indigo_init_switch_item(X_SBIG_WHEEL_MODEL_CFW6A_ITEM, X_SBIG_WHEEL_MODEL_CFW6A_ITEM_NAME, "CFW-6A", false);
		indigo_init_switch_item(X_SBIG_WHEEL_MODEL_CFW8_ITEM, X_SBIG_WHEEL_MODEL_CFW8_ITEM_NAME, "CFW-8", false);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return wheel_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result wheel_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	INDIGO_DEFINE_MATCHING_PROPERTY(X_SBIG_WHEEL_MODEL_PROPERTY);
	return indigo_wheel_enumerate_properties(device, client, property);
}

static indigo_result wheel_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		INDIGO_PROCESS_QUEUED_CONNECT(driver_queue, &driver_queue_mutex, wheel_connection_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(WHEEL_SLOT_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(WHEEL_SLOT_PROPERTY->state == INDIGO_BUSY_STATE, WHEEL_SLOT_PROPERTY, "Filter wheel is moving");
		INDIGO_COPY_VALUES_PROCESS_CHANGE(WHEEL_SLOT_PROPERTY, wheel_slot_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(X_SBIG_WHEEL_MODEL_PROPERTY, property)) {
		INDIGO_REJECT_CHANGE_IF(IS_CONNECTED, X_SBIG_WHEEL_MODEL_PROPERTY, "Disconnect the filter wheel before changing its model");
		indigo_property_copy_values(X_SBIG_WHEEL_MODEL_PROPERTY, property, false);
		X_SBIG_WHEEL_MODEL_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, X_SBIG_WHEEL_MODEL_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(CONFIG_PROPERTY, property)) {
		if (indigo_switch_match(CONFIG_SAVE_ITEM, property)) {
			indigo_save_property(device, NULL, X_SBIG_WHEEL_MODEL_PROPERTY);
		}
	}
	return indigo_wheel_change_property(device, client, property);
}

static indigo_result wheel_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		wheel_connection_handler(device);
	}
	//+ wheel.on_detach
	indigo_queue_remove(driver_queue, device, NULL);
	if (CONNECTION_DISCONNECTED_ITEM->sw.value && CONNECTION_PROPERTY->state == INDIGO_BUSY_STATE) {
		wheel_connection_handler(device);
	}
	//- wheel.on_detach
	indigo_release_property(X_SBIG_WHEEL_MODEL_PROPERTY);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_wheel_detach(device);
}

#pragma mark - High level code (ao)

static void ao_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		if (PRIVATE_DATA->count == 0) {
			connection_result = sbig_open(device->master_device);
		}
		if (connection_result) {
			PRIVATE_DATA->count++;
		}
		if (connection_result) {
			//+ ao.on_connect
			// Nothing is sent at connect; the AO is centred through AO_RESET only.
			PRIVATE_DATA->ao_x_deflection = PRIVATE_DATA->ao_y_deflection = 0;
			//- ao.on_connect
		}
		if (connection_result) {
			indigo_define_property(device, AO_ABS_GUIDE_DEC_PROPERTY, NULL);
			indigo_define_property(device, AO_ABS_GUIDE_RA_PROPERTY, NULL);
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s", device->name);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s", device->name);
			if (PRIVATE_DATA->count > 0 && --PRIVATE_DATA->count == 0) {
				sbig_close(device);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			AO_ABS_GUIDE_DEC_PROPERTY,
			AO_ABS_GUIDE_RA_PROPERTY,
			AO_RESET_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		indigo_delete_property(device, AO_ABS_GUIDE_DEC_PROPERTY, NULL);
		indigo_delete_property(device, AO_ABS_GUIDE_RA_PROPERTY, NULL);
		if (--PRIVATE_DATA->count == 0) {
			sbig_close(device);
		}
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_ao_change_property(device, NULL, CONNECTION_PROPERTY);
}

static void ao_abs_guide_dec_handler(indigo_device *device) {
	AO_ABS_GUIDE_DEC_PROPERTY->state = INDIGO_OK_STATE;
	//+ ao.AO_ABS_GUIDE_DEC.on_change
	short res = CE_NO_ERROR;
	if (AO_ABS_GUIDE_NORTH_ITEM->number.value > 0) {
		PRIVATE_DATA->ao_y_deflection = AO_ABS_GUIDE_NORTH_ITEM->number.value / 100.0;
		res = sbig_ao_tip_tilt(device, PRIVATE_DATA->ao_x_deflection, PRIVATE_DATA->ao_y_deflection);
	} else if (AO_ABS_GUIDE_SOUTH_ITEM->number.value > 0) {
		PRIVATE_DATA->ao_y_deflection = AO_ABS_GUIDE_SOUTH_ITEM->number.value / -100.0;
		res = sbig_ao_tip_tilt(device, PRIVATE_DATA->ao_x_deflection, PRIVATE_DATA->ao_y_deflection);
	} else if (PRIVATE_DATA->ao_y_deflection != 0) {
		PRIVATE_DATA->ao_y_deflection = 0;
		res = sbig_ao_tip_tilt(device, PRIVATE_DATA->ao_x_deflection, PRIVATE_DATA->ao_y_deflection);
	}
	AO_ABS_GUIDE_NORTH_ITEM->number.value = AO_ABS_GUIDE_SOUTH_ITEM->number.value = 0;
	if (res != CE_NO_ERROR) {
		AO_ABS_GUIDE_DEC_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- ao.AO_ABS_GUIDE_DEC.on_change
	indigo_update_property(device, AO_ABS_GUIDE_DEC_PROPERTY, NULL);
}

static void ao_abs_guide_ra_handler(indigo_device *device) {
	AO_ABS_GUIDE_RA_PROPERTY->state = INDIGO_OK_STATE;
	//+ ao.AO_ABS_GUIDE_RA.on_change
	short res = CE_NO_ERROR;
	if (AO_ABS_GUIDE_WEST_ITEM->number.value > 0) {
		PRIVATE_DATA->ao_x_deflection = AO_ABS_GUIDE_WEST_ITEM->number.value / 100.0;
		res = sbig_ao_tip_tilt(device, PRIVATE_DATA->ao_x_deflection, PRIVATE_DATA->ao_y_deflection);
	} else if (AO_ABS_GUIDE_EAST_ITEM->number.value > 0) {
		PRIVATE_DATA->ao_x_deflection = AO_ABS_GUIDE_EAST_ITEM->number.value / -100.0;
		res = sbig_ao_tip_tilt(device, PRIVATE_DATA->ao_x_deflection, PRIVATE_DATA->ao_y_deflection);
	} else if (PRIVATE_DATA->ao_x_deflection != 0) {
		PRIVATE_DATA->ao_x_deflection = 0;
		res = sbig_ao_tip_tilt(device, PRIVATE_DATA->ao_x_deflection, PRIVATE_DATA->ao_y_deflection);
	}
	AO_ABS_GUIDE_WEST_ITEM->number.value = AO_ABS_GUIDE_EAST_ITEM->number.value = 0;
	if (res != CE_NO_ERROR) {
		AO_ABS_GUIDE_RA_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- ao.AO_ABS_GUIDE_RA.on_change
	indigo_update_property(device, AO_ABS_GUIDE_RA_PROPERTY, NULL);
}

static void ao_reset_handler(indigo_device *device) {
	AO_RESET_PROPERTY->state = INDIGO_OK_STATE;
	//+ ao.AO_RESET.on_change
	short res = CE_NO_ERROR;
	if (AO_CENTER_ITEM->sw.value || AO_UNJAM_ITEM->sw.value) {
		res = sbig_ao_center(device);
		PRIVATE_DATA->ao_x_deflection = PRIVATE_DATA->ao_y_deflection = 0;
		AO_ABS_GUIDE_DEC_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AO_ABS_GUIDE_DEC_PROPERTY, NULL);
		AO_ABS_GUIDE_RA_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AO_ABS_GUIDE_RA_PROPERTY, NULL);
	}
	AO_CENTER_ITEM->sw.value = AO_UNJAM_ITEM->sw.value = false;
	if (res != CE_NO_ERROR) {
		AO_RESET_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	//- ao.AO_RESET.on_change
	indigo_update_property(device, AO_RESET_PROPERTY, NULL);
}

#pragma mark - Device API (ao)

static indigo_result ao_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result ao_attach(indigo_device *device) {
	if (indigo_ao_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		//+ ao.on_attach
		// The AO sets an absolute deflection, so the relative AO_GUIDE_DEC / AO_GUIDE_RA are not offered.
		AO_GUIDE_DEC_PROPERTY->hidden = true;
		AO_GUIDE_RA_PROPERTY->hidden = true;
		//- ao.on_attach
		AO_ABS_GUIDE_DEC_PROPERTY = indigo_init_number_property(NULL, device->name, AO_ABS_GUIDE_DEC_PROPERTY_NAME, AO_MAIN_GROUP, "DEC guiding", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (AO_ABS_GUIDE_DEC_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AO_ABS_GUIDE_NORTH_ITEM, AO_ABS_GUIDE_NORTH_ITEM_NAME, "Guide north", 0, 100, 0, 0);
		indigo_init_number_item(AO_ABS_GUIDE_SOUTH_ITEM, AO_ABS_GUIDE_SOUTH_ITEM_NAME, "Guide south", 0, 100, 0, 0);
		AO_ABS_GUIDE_RA_PROPERTY = indigo_init_number_property(NULL, device->name, AO_ABS_GUIDE_RA_PROPERTY_NAME, AO_MAIN_GROUP, "RA guiding", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (AO_ABS_GUIDE_RA_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AO_ABS_GUIDE_EAST_ITEM, AO_ABS_GUIDE_EAST_ITEM_NAME, "Guide east", 0, 100, 0, 0);
		indigo_init_number_item(AO_ABS_GUIDE_WEST_ITEM, AO_ABS_GUIDE_WEST_ITEM_NAME, "Guide west", 0, 100, 0, 0);
		AO_RESET_PROPERTY->hidden = false;
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return ao_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result ao_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(AO_ABS_GUIDE_DEC_PROPERTY);
		INDIGO_DEFINE_MATCHING_PROPERTY(AO_ABS_GUIDE_RA_PROPERTY);
	}
	return indigo_ao_enumerate_properties(device, client, property);
}

static indigo_result ao_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		INDIGO_PROCESS_QUEUED_CONNECT(driver_queue, &driver_queue_mutex, ao_connection_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(AO_ABS_GUIDE_DEC_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(AO_ABS_GUIDE_DEC_PROPERTY, ao_abs_guide_dec_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(AO_ABS_GUIDE_RA_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(AO_ABS_GUIDE_RA_PROPERTY, ao_abs_guide_ra_handler);
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(AO_RESET_PROPERTY, property)) {
		INDIGO_COPY_VALUES_PROCESS_CHANGE(AO_RESET_PROPERTY, ao_reset_handler);
		return INDIGO_OK;
	}
	return indigo_ao_change_property(device, client, property);
}

static indigo_result ao_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		ao_connection_handler(device);
	}
	//+ ao.on_detach
	indigo_queue_remove(driver_queue, device, NULL);
	if (CONNECTION_DISCONNECTED_ITEM->sw.value && CONNECTION_PROPERTY->state == INDIGO_BUSY_STATE) {
		ao_connection_handler(device);
	}
	//- ao.on_detach
	indigo_release_property(AO_ABS_GUIDE_DEC_PROPERTY);
	indigo_release_property(AO_ABS_GUIDE_RA_PROPERTY);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_ao_detach(device);
}

#pragma mark - Device templates

static indigo_device imager_ccd_template = INDIGO_DEVICE_INITIALIZER(IMAGER_CCD_DEVICE_NAME, imager_ccd_attach, imager_ccd_enumerate_properties, imager_ccd_change_property, NULL, imager_ccd_detach);

static indigo_device guider_template = INDIGO_DEVICE_INITIALIZER(GUIDER_DEVICE_NAME, guider_attach, guider_enumerate_properties, guider_change_property, NULL, guider_detach);

static indigo_device guider_ccd_template = INDIGO_DEVICE_INITIALIZER(GUIDER_CCD_DEVICE_NAME, guider_ccd_attach, guider_ccd_enumerate_properties, guider_ccd_change_property, NULL, guider_ccd_detach);

static indigo_device wheel_template = INDIGO_DEVICE_INITIALIZER(WHEEL_DEVICE_NAME, wheel_attach, wheel_enumerate_properties, wheel_change_property, NULL, wheel_detach);

static indigo_device ao_template = INDIGO_DEVICE_INITIALIZER(AO_DEVICE_NAME, ao_attach, ao_enumerate_properties, ao_change_property, NULL, ao_detach);

#pragma mark - Hot-plug code

static indigo_device *devices[MAX_DEVICES];

static indigo_result verify_devices_disconnected(void) {
	for (int i = 0; i < MAX_DEVICES; i++) {
		VERIFY_NOT_CONNECTED(devices[i]);
	}
	return INDIGO_OK;
}

#define SDK_DISCOVERY_RETRIES (6)
typedef struct sdk_discovery_retry {
	libusb_device *dev;
	int remaining;
	bool active, queued;
	struct sdk_discovery_retry *next;
} sdk_discovery_retry;

static sdk_discovery_retry *sdk_discovery_retries;
static bool sdk_discovery_stopping;
static void process_plug_event_handler(indigo_device *device, void *data);
static void process_sdk_retry_handler(indigo_device *device, void *data);

static void update_sdk_discovery_retry(libusb_device *dev, bool retry) {
	sdk_discovery_retry *entry = sdk_discovery_retries;
	while (entry && entry->dev != dev) {
		entry = entry->next;
	}
	if (!retry || sdk_discovery_stopping) {
		if (entry) {
			entry->active = false;
		}
		return;
	}
	if (!entry && SDK_DISCOVERY_RETRIES <= 0) {
		return;
	}
	if (!entry) {
		entry = (sdk_discovery_retry *)indigo_safe_malloc(sizeof(*entry));
		entry->dev = libusb_ref_device(dev);
		entry->remaining = SDK_DISCOVERY_RETRIES;
		entry->active = true;
		entry->next = sdk_discovery_retries;
		sdk_discovery_retries = entry;
	}
	if (entry->active && !entry->queued && entry->remaining > 0) {
		entry->remaining--;
		entry->queued = true;
		indigo_queue_add_with_data(driver_queue, NULL, INDIGO_TASK_PRIORITY_NORMAL, 0.5, process_sdk_retry_handler, entry, &driver_queue_mutex);
	}
}

static void process_sdk_retry_handler(indigo_device *device, void *data) {
	sdk_discovery_retry *entry = (sdk_discovery_retry *)data;
	entry->queued = false;
	if (entry->active && !sdk_discovery_stopping) {
		process_plug_event_handler(NULL, libusb_ref_device(entry->dev));
	}
	if (!entry->queued) {
		sdk_discovery_retry **link = &sdk_discovery_retries;
		while (*link != entry) {
			link = &(*link)->next;
		}
		*link = entry->next;
		libusb_unref_device(entry->dev);
		indigo_safe_free(entry);
	}
}

static void clear_sdk_discovery_retries(void) {
	while (sdk_discovery_retries) {
		sdk_discovery_retry *entry = sdk_discovery_retries;
		sdk_discovery_retries = entry->next;
		libusb_unref_device(entry->dev);
		indigo_safe_free(entry);
	}
}
static void process_plug_event_handler(indigo_device *device, void *data) {
	indigo_set_handler_max_run_time(1);
	libusb_device *dev = (libusb_device *)data;
	if (sdk_discovery_stopping) {
		libusb_unref_device(dev);
		return;
	}
	bool dev_ref_transferred = false;
	sbig_private_data *private_data = NULL;
	bool plug_result = true;
	char name[INDIGO_NAME_SIZE] = DRIVER_LABEL;
	private_data = (sbig_private_data *)indigo_safe_malloc(sizeof(sbig_private_data));
	private_data->usbdev = dev;
	struct libusb_device_descriptor descriptor;
	if (!(libusb_get_device_descriptor(dev, &descriptor) == LIBUSB_SUCCESS && descriptor.idVendor == 0x0d97)) {
		plug_result = false;
	}
	bool discovery_eligible = plug_result;
	if (plug_result) {
		//+ sdk.plug
		// The SDK identifies USB cameras by their CC_QUERY_USB2 index (DEV_USB1 + index); the first listed
		// camera that is not attached yet is taken. A camera is accepted only with room for all five
		// logical devices.
		plug_result = false;
		int free_slots = 0;
		for (int i = 0; i < MAX_DEVICES; i++) {
			if (devices[i] == NULL) {
				free_slots++;
			}
		}
		if (free_slots < SBIG_SLOTS) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "No device slots available.");
		} else {
			pthread_mutex_lock(&sbig_mutex);
			QueryUSBResults2 usb = { 0 };
			bool usb_ok = false;
			sbig_query_usb_locked(&usb, &usb_ok);
			for (int index = 0; usb_ok && index < 8; index++) {
				if (!usb.usbInfo[index].cameraFound) {
					continue;
				}
				bool found = false;
				for (int i = 0; i < MAX_DEVICES; i++) {
					if (devices[i] != NULL && ((sbig_private_data *)devices[i]->private_data)->device_type == DEV_USB1 + index) {
						found = true;
						break;
					}
				}
				if (found) {
					continue;
				}
				char suffix[8];
				snprintf(suffix, sizeof(suffix), "%d", index);
				plug_result = sbig_probe_locked(private_data, DEV_USB1 + index, 0, suffix);
				break;
			}
			pthread_mutex_unlock(&sbig_mutex);
		}
		if (plug_result) {
			snprintf(name, INDIGO_NAME_SIZE, "%s", private_data->camera_name);
		}
		//- sdk.plug
	}
	if (plug_result) {
		indigo_device *imager_ccd = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &imager_ccd_template);
		imager_ccd->private_data = private_data;
		imager_ccd->master_device = imager_ccd;
		snprintf(imager_ccd->name, INDIGO_NAME_SIZE, "%s", name);
		bool imager_ccd_attached = false;
		for (int j = 0; j < MAX_DEVICES; j++) {
			if (devices[j] == NULL) {
				devices[j] = imager_ccd;
				if (indigo_attach_device(imager_ccd) == INDIGO_OK) {
					dev_ref_transferred = true;
					imager_ccd_attached = true;
				} else {
					devices[j] = NULL;
				}
				break;
			}
		}
		if (!imager_ccd_attached) {
			indigo_safe_free(imager_ccd);
		}
		if (imager_ccd_attached) {
		indigo_device *guider = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &guider_template);
		guider->private_data = private_data;
		guider->master_device = imager_ccd;
		snprintf(guider->name, INDIGO_NAME_SIZE, "%s", private_data->guider_name);
		bool guider_attached = false;
		for (int j = 0; j < MAX_DEVICES; j++) {
			if (devices[j] == NULL) {
				devices[j] = guider;
				if (indigo_attach_device(guider) == INDIGO_OK) {
					dev_ref_transferred = true;
					guider_attached = true;
				} else {
					devices[j] = NULL;
				}
				break;
			}
		}
		if (!guider_attached) {
			indigo_safe_free(guider);
		}
		}
		if (imager_ccd_attached && private_data->has_tracking_ccd) {
		indigo_device *guider_ccd = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &guider_ccd_template);
		guider_ccd->private_data = private_data;
		guider_ccd->master_device = imager_ccd;
		snprintf(guider_ccd->name, INDIGO_NAME_SIZE, "%s", private_data->guider_ccd_name);
		bool guider_ccd_attached = false;
		for (int j = 0; j < MAX_DEVICES; j++) {
			if (devices[j] == NULL) {
				devices[j] = guider_ccd;
				if (indigo_attach_device(guider_ccd) == INDIGO_OK) {
					dev_ref_transferred = true;
					guider_ccd_attached = true;
				} else {
					devices[j] = NULL;
				}
				break;
			}
		}
		if (!guider_ccd_attached) {
			indigo_safe_free(guider_ccd);
		}
		}
		if (imager_ccd_attached) {
		indigo_device *wheel = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &wheel_template);
		wheel->private_data = private_data;
		wheel->master_device = imager_ccd;
		snprintf(wheel->name, INDIGO_NAME_SIZE, "%s", private_data->wheel_name);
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
		if (imager_ccd_attached) {
		indigo_device *ao = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &ao_template);
		ao->private_data = private_data;
		ao->master_device = imager_ccd;
		snprintf(ao->name, INDIGO_NAME_SIZE, "%s", private_data->ao_name);
		bool ao_attached = false;
		for (int j = 0; j < MAX_DEVICES; j++) {
			if (devices[j] == NULL) {
				devices[j] = ao;
				if (indigo_attach_device(ao) == INDIGO_OK) {
					dev_ref_transferred = true;
					ao_attached = true;
				} else {
					devices[j] = NULL;
				}
				break;
			}
		}
		if (!ao_attached) {
			indigo_safe_free(ao);
		}
		}
	}
	update_sdk_discovery_retry(dev, discovery_eligible && !dev_ref_transferred);
	if (!dev_ref_transferred) {
		indigo_safe_free(private_data);
		libusb_unref_device(dev);
	}
}

static void process_unplug_event_handler(indigo_device *device, void *data) {
	libusb_device *dev = (libusb_device *)data;
	update_sdk_discovery_retry(dev, false);
	sbig_private_data *private_data = NULL;
	sbig_private_data *removed[MAX_DEVICES];
	int removed_count = 0;
	for (int j = MAX_DEVICES - 1; j >= 0; j--) {
		if (devices[j] != NULL) {
			indigo_device *device = devices[j];
			private_data = PRIVATE_DATA;
			bool unplug_result = private_data->usbdev == dev;
			if (last_action != INDIGO_DRIVER_SHUTDOWN) {
				//+ sdk.unplug_match
				// Removed when the SDK no longer lists the camera's USB index; an unanswered query is inconclusive.
				// The decision is made once per camera and removal event, at the visit of its first logical
				// device, and reused for the others: all logical devices of a camera share one private data,
				// which the generated handler frees with the first detached one.
				int slot = -1;
				for (int i = 0; i < MAX_DEVICES; i++) {
					if (devices[i] == device) {
						slot = i;
						break;
					}
				}
				if (slot >= sbig_unplug_slot) {
					sbig_unplug_event++;
				}
				sbig_unplug_slot = slot;
				if (private_data->unplug_event != sbig_unplug_event) {
					private_data->unplug_event = sbig_unplug_event;
					private_data->unplug_absent = false;
					if (private_data->is_usb) {
						pthread_mutex_lock(&sbig_mutex);
						QueryUSBResults2 usb = { 0 };
						bool usb_ok = false;
						sbig_query_usb_locked(&usb, &usb_ok);
						if (usb_ok) {
							int index = private_data->device_type - DEV_USB1;
							private_data->unplug_absent = index < 0 || index >= 8 || !usb.usbInfo[index].cameraFound;
						}
						pthread_mutex_unlock(&sbig_mutex);
					}
				}
				unplug_result = private_data->unplug_absent;
				//- sdk.unplug_match
			}
			if (unplug_result) {
				private_data = PRIVATE_DATA;
				indigo_detach_device(device);
				indigo_safe_free(device);
				devices[j] = NULL;
				bool recorded = false;
				for (int k = 0; k < removed_count; k++) {
					if (removed[k] == private_data) {
						recorded = true;
						break;
					}
				}
				if (!recorded) {
					removed[removed_count++] = private_data;
				}
			}
		}
	}
	for (int k = 0; k < removed_count; k++) {
		libusb_unref_device(removed[k]->usbdev);
		indigo_safe_free(removed[k]);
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

indigo_result indigo_ccd_sbig(indigo_driver_action action, indigo_driver_info *info) {

	SET_DRIVER_INFO(info, DRIVER_LABEL, __FUNCTION__, DRIVER_VERSION, true, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch (action) {
		case INDIGO_DRIVER_INIT: {
			last_action = action;
			//+ on_init
			// The probing handle stays open between INIT and SHUTDOWN.
			if (global_handle == INVALID_HANDLE_VALUE) {
				pthread_mutex_lock(&sbig_mutex);
				short res = sbig_cmd(CC_OPEN_DRIVER, NULL, NULL);
				if (res != CE_NO_ERROR) {
					INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_OPEN_DRIVER error = %d (%s)", res, sbig_error_string(res));
					pthread_mutex_unlock(&sbig_mutex);
					last_action = INDIGO_DRIVER_SHUTDOWN;
					return INDIGO_FAILED;
				}
				GetDriverHandleResults handle_results;
				if (sbig_cmd(CC_GET_DRIVER_HANDLE, NULL, &handle_results) == CE_NO_ERROR) {
					global_handle = handle_results.handle;
				} else {
					INDIGO_DRIVER_ERROR(DRIVER_NAME, "error get_sbig_handle() = %d", global_handle);
				}
				GetDriverInfoParams info_params = { .request = DRIVER_STD };
				GetDriverInfoResults0 info;
				res = sbig_cmd(CC_GET_DRIVER_INFO, &info_params, &info);
				if (res != CE_NO_ERROR) {
					INDIGO_DRIVER_ERROR(DRIVER_NAME, "CC_GET_DRIVER_INFO error = %d (%s)", res, sbig_error_string(res));
				} else {
					INDIGO_DRIVER_LOG(DRIVER_NAME, "Driver: %s (%x.%x)", info.name, info.version >> 8, info.version & 0x00ff);
				}
				pthread_mutex_unlock(&sbig_mutex);
			}
			if (eth_device == NULL) {
				eth_device = indigo_safe_malloc_copy(sizeof(indigo_device), &eth_template);
				eth_device->private_data = NULL;
				indigo_attach_device(eth_device);
			}
			//- on_init
			for (int i = 0; i < MAX_DEVICES; i++) {
				devices[i] = NULL;
			}
			sdk_discovery_stopping = false;
			driver_queue = indigo_queue_create(NULL);
			if (driver_queue == NULL) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "Failed to create driver queue");
				//+ on_init_failure
				sbig_driver_cleanup();
				//- on_init_failure
				last_action = INDIGO_DRIVER_SHUTDOWN;
				return INDIGO_FAILED;
			}
			indigo_queue_set_name(driver_queue, "Queue " DRIVER_LABEL);
			indigo_start_usb_event_handler();
			int rc = libusb_hotplug_register_callback(NULL, (libusb_hotplug_event)(LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED | LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT), LIBUSB_HOTPLUG_ENUMERATE, 0x0d97, LIBUSB_HOTPLUG_MATCH_ANY, LIBUSB_HOTPLUG_MATCH_ANY, hotplug_callback, NULL, &callback_handle);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "libusb_hotplug_register_callback ->  %s", rc < 0 ? libusb_error_name(rc) : "OK");
			if (rc < 0) {
				indigo_queue_delete(&driver_queue);
				//+ on_init_failure
				sbig_driver_cleanup();
				//- on_init_failure
				last_action = INDIGO_DRIVER_SHUTDOWN;
				return INDIGO_FAILED;
			}
			break;

		}
		case INDIGO_DRIVER_SHUTDOWN: {
			pthread_mutex_lock(&driver_queue_mutex);
			indigo_result shutdown_result = verify_devices_disconnected();
			if (shutdown_result == INDIGO_OK) {
				sdk_discovery_stopping = true;
			}
			pthread_mutex_unlock(&driver_queue_mutex);
			if (shutdown_result != INDIGO_OK) {
				return shutdown_result;
			}
			last_action = action;
			libusb_hotplug_deregister_callback(NULL, callback_handle);
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "libusb_hotplug_deregister_callback");
			indigo_queue_remove(driver_queue, NULL, (indigo_timer_callback)process_sdk_retry_handler);
			indigo_queue_drain(driver_queue);
			for (int i = 0; i < MAX_DEVICES; i++) {
				if (devices[i] != NULL) {
					indigo_device *device = devices[i];
					process_unplug_event_handler(NULL, libusb_ref_device(PRIVATE_DATA->usbdev));
				}
			}
			indigo_queue_delete(&driver_queue);
			clear_sdk_discovery_retries();
		//+ on_shutdown
		// Ethernet devices are outside the generated USB table and are disconnected here.
		sbig_driver_cleanup();
		//- on_shutdown
			break;

		}
		case INDIGO_DRIVER_INFO:
			break;
	}

	return INDIGO_OK;
}
#else
#include "indigo_ccd_sbig.h"

indigo_result indigo_ccd_sbig(indigo_driver_action action, indigo_driver_info *info) {
	SET_DRIVER_INFO(info, "SBIG Camera", __FUNCTION__, 0x03000015, true, INDIGO_DRIVER_SHUTDOWN);
	return action == INDIGO_DRIVER_INFO ? INDIGO_OK : INDIGO_UNSUPPORTED_ARCH;
}
#endif
