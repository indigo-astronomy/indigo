// Copyright (c) 2021-2026 CloudMakers, s. r. o.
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

// This file generated from indigo_aux_astromechanics.driver

#pragma mark - Includes

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>

//+ include

#include <ctype.h>

//- include

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_aux_driver.h>
#include <indigo/indigo_uni_io.h>

#include "indigo_aux_astromechanics.h"

#pragma mark - Common definitions

#define DRIVER_VERSION       0x0300000B
#define DRIVER_NAME          "indigo_aux_astromechanics"
#define DRIVER_LABEL         "ASTROMECHANICS LPM"
#define AUX_DEVICE_NAME      "ASTROMECHANICS LPM"
#define PRIVATE_DATA         ((astromechanics_private_data *)device->private_data)

#pragma mark - Property definitions

#define AUX_WEATHER_PROPERTY              (PRIVATE_DATA->aux_weather_property)
#define AUX_WEATHER_SKY_BRIGHTNESS_ITEM   (AUX_WEATHER_PROPERTY->items + 0)
#define AUX_WEATHER_SKY_BORTLE_CLASS_ITEM (AUX_WEATHER_PROPERTY->items + 1)

#pragma mark - Private data definition

typedef struct {
	indigo_uni_handle *handle;
	indigo_property *aux_weather_property;
	//+ data
	char response[16];
	bool measuring;
	double deadline;
	//- data
} astromechanics_private_data;

#pragma mark - Low level code

//+ code

// V# is answered when the measurement is over, which takes up to 120 s under a dark sky.
#define MEASUREMENT_TIMEOUT  130
#define POLL_INTERVAL        10

static bool astromechanics_measurement(const char *text, double *value) {
	const char *cursor = text;
	while (isspace((unsigned char)*cursor)) {
		cursor++;
	}
	if (*cursor == '+' || *cursor == '-') {
		cursor++;
	}
	bool digits = false;
	while (isdigit((unsigned char)*cursor)) {
		digits = true;
		cursor++;
	}
	if (*cursor == '.' || *cursor == ',') {
		cursor++;
		while (isdigit((unsigned char)*cursor)) {
			digits = true;
			cursor++;
		}
	}
	if (!digits) {
		return false;
	}
	if (*cursor == 'e' || *cursor == 'E') {
		cursor++;
		if (*cursor == '+' || *cursor == '-') {
			cursor++;
		}
		if (!isdigit((unsigned char)*cursor)) {
			return false;
		}
		unsigned exponent = 0;
		while (isdigit((unsigned char)*cursor)) {
			exponent = exponent * 10 + *cursor++ - '0';
			if (exponent > 308) {
				return false;
			}
		}
	}
	while (isspace((unsigned char)*cursor)) {
		cursor++;
	}
	if (*cursor) {
		return false;
	}
	*value = indigo_atod(text);
	return isfinite(*value);
}

static bool astromechanics_open(indigo_device *device, const char **error_message) {
	PRIVATE_DATA->handle = indigo_uni_open_serial_with_speed2(DEVICE_PORT_ITEM->text.value, 38400, INDIGO_LOG_DEBUG, error_message);
	return PRIVATE_DATA->handle != NULL;
}

static void astromechanics_close(indigo_device *device) {
	indigo_uni_close(&PRIVATE_DATA->handle);
}

//- code

#pragma mark - High level code (aux)

static void aux_timer_callback(indigo_device *device) {
	if (!IS_CONNECTED) {
		return;
	}
	//+ aux.on_timer
	// The request is sent once and the answer waited for in short steps, so a long measurement
	// neither blocks the queue nor ends ALERT before the meter could answer.
	if (!PRIVATE_DATA->measuring) {
		if (indigo_uni_discard(PRIVATE_DATA->handle) >= 0 && indigo_uni_printf(PRIVATE_DATA->handle, "V#") > 0) {
			PRIVATE_DATA->measuring = true;
			PRIVATE_DATA->deadline = indigo_monotonic_time() + MEASUREMENT_TIMEOUT;
		} else {
			AUX_WEATHER_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, AUX_WEATHER_PROPERTY, NULL);
			indigo_execute_handler_in(device, POLL_INTERVAL, aux_timer_callback);
			return;
		}
	}
	long length = indigo_uni_read_section2(PRIVATE_DATA->handle, PRIVATE_DATA->response, sizeof(PRIVATE_DATA->response) - 1, "\n#", "\r", INDIGO_DELAY(0.5), INDIGO_DELAY(0.5));
	if (length > 0) {
		PRIVATE_DATA->measuring = false;
		double brightness;
		bool terminated = PRIVATE_DATA->response[length - 1] == '\n' || PRIVATE_DATA->response[length - 1] == '#';
		if (terminated) {
			PRIVATE_DATA->response[length - 1] = 0;
		}
		if (terminated && astromechanics_measurement(PRIVATE_DATA->response, &brightness)) {
			AUX_WEATHER_SKY_BRIGHTNESS_ITEM->number.value = brightness;
			AUX_WEATHER_SKY_BORTLE_CLASS_ITEM->number.value = indigo_aux_sky_bortle(brightness);
			AUX_WEATHER_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			AUX_WEATHER_PROPERTY->state = INDIGO_ALERT_STATE;
		}
	} else if (indigo_monotonic_time() < PRIVATE_DATA->deadline) {
		indigo_execute_handler_in(device, 0.5, aux_timer_callback);
		return;
	} else {
		PRIVATE_DATA->measuring = false;
		AUX_WEATHER_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_update_property(device, AUX_WEATHER_PROPERTY, NULL);
	indigo_execute_handler_in(device, POLL_INTERVAL, aux_timer_callback);
	//- aux.on_timer
}

static void aux_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = true;
		const char *error_message = NULL;
		connection_result = astromechanics_open(device, &error_message);
		if (connection_result) {
			//+ aux.on_connect
			PRIVATE_DATA->measuring = false;
			//- aux.on_connect
		}
		if (connection_result) {
			indigo_define_property(device, AUX_WEATHER_PROPERTY, NULL);
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s on %s", AUX_DEVICE_NAME, DEVICE_PORT_ITEM->text.value);
		} else {
			if (error_message != NULL) {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s (%s)", AUX_DEVICE_NAME, DEVICE_PORT_ITEM->text.value, error_message);
			} else {
				indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s on %s", AUX_DEVICE_NAME, DEVICE_PORT_ITEM->text.value);
			}
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);
		// Cancelled change handlers must not leave properties BUSY: a new session starts in a clean state.
		indigo_property *cancelled_properties[] = {
			AUX_WEATHER_PROPERTY,
		};
		for (unsigned i = 0; i < sizeof(cancelled_properties) / sizeof(cancelled_properties[0]); i++) {
			if (cancelled_properties[i] != NULL && cancelled_properties[i]->state == INDIGO_BUSY_STATE) {
				cancelled_properties[i]->state = INDIGO_OK_STATE;
			}
		}
		indigo_delete_property(device, AUX_WEATHER_PROPERTY, NULL);
		astromechanics_close(device);
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	indigo_aux_change_property(device, NULL, CONNECTION_PROPERTY);
	if (IS_CONNECTED) {
		indigo_execute_handler(device, aux_timer_callback);
	}
}

#pragma mark - Device API (aux)

static indigo_result aux_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result aux_attach(indigo_device *device) {
	if (indigo_aux_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_AUX_SQM) == INDIGO_OK) {
		ADDITIONAL_INSTANCES_PROPERTY->hidden = device->base_device != NULL;
		DEVICE_PORT_PROPERTY->hidden = false;
		DEVICE_PORTS_PROPERTY->hidden = false;
		indigo_enumerate_serial_ports(device, DEVICE_PORTS_PROPERTY);
		AUX_WEATHER_PROPERTY = indigo_init_number_property(NULL, device->name, AUX_WEATHER_PROPERTY_NAME, AUX_WEATHER_GROUP, "Sky quality", INDIGO_OK_STATE, INDIGO_RO_PERM, 2);
		if (AUX_WEATHER_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AUX_WEATHER_SKY_BRIGHTNESS_ITEM, AUX_WEATHER_SKY_BRIGHTNESS_ITEM_NAME, "Sky brightness [m/arcsec\u00B2]", 0, 0, 0, 0);
		indigo_init_number_item(AUX_WEATHER_SKY_BORTLE_CLASS_ITEM, AUX_WEATHER_SKY_BORTLE_CLASS_ITEM_NAME, "Sky Bortle class", 0, 0, 0, 0);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return aux_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result aux_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (IS_CONNECTED) {
		INDIGO_DEFINE_MATCHING_PROPERTY(AUX_WEATHER_PROPERTY);
	}
	return indigo_aux_enumerate_properties(device, client, property);
}

static indigo_result aux_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		INDIGO_PROCESS_CONNECT(aux_connection_handler);
		return INDIGO_OK;
	}
	return indigo_aux_change_property(device, client, property);
}

static indigo_result aux_detach(indigo_device *device) {
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		aux_connection_handler(device);
	}
	indigo_release_property(AUX_WEATHER_PROPERTY);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_aux_detach(device);
}

#pragma mark - Device templates

static indigo_device aux_template = INDIGO_DEVICE_INITIALIZER(AUX_DEVICE_NAME, aux_attach, aux_enumerate_properties, aux_change_property, NULL, aux_detach);

#pragma mark - Main code

indigo_result indigo_aux_astromechanics(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	static astromechanics_private_data *private_data = NULL;
	static indigo_device *aux = NULL;

	SET_DRIVER_INFO(info, DRIVER_LABEL, __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch (action) {
		case INDIGO_DRIVER_INIT: {
			last_action = action;
			private_data = (astromechanics_private_data *)indigo_safe_malloc(sizeof(astromechanics_private_data));
			aux = (indigo_device *)indigo_safe_malloc_copy(sizeof(indigo_device), &aux_template);
			aux->private_data = private_data;
			indigo_attach_device(aux);
			break;

		}
		case INDIGO_DRIVER_SHUTDOWN: {
			VERIFY_NOT_CONNECTED(aux);
			last_action = action;
			if (aux != NULL) {
				indigo_detach_device(aux);
				indigo_safe_free(aux);
				aux = NULL;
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
