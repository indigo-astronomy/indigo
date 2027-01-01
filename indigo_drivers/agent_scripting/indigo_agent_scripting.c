// Copyright (c) 2020-2026 CloudMakers, s. r. o.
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

/** INDIGO Scripting agent
 \file indigo_agent_scripting.c
 */

#define DRIVER_VERSION 0x03000022

#define DRIVER_NAME	"indigo_agent_scripting"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include <errno.h>
#include <fcntl.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigo_driver.h>
#include <indigo/indigo_align.h>
#include <indigo/indigocat/indigocat_solar_system.h>

#include "duktape.h"
#include "indigo_agent_scripting.h"

#define SCRIPT_GROUP															"Scripts"
#define PRIVATE_DATA															private_data

#define MAX_USER_SCRIPT_COUNT											128
#define MAX_CACHED_PROPERTY_COUNT									126
#define MAX_TIMER_COUNT														32
#define MAX_ITEMS																	128

#define AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY				(PRIVATE_DATA->agent_run_script_property)
#define AGENT_SCRIPTING_RUN_SCRIPT_ITEM						(AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY->items+0)

#define AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY				(PRIVATE_DATA->agent_add_script_property)
#define AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM			(AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY->items+0)
#define AGENT_SCRIPTING_ADD_SCRIPT_ITEM						(AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY->items+1)

#define AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY		(PRIVATE_DATA->agent_execute_script_property)
#define AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY		(PRIVATE_DATA->agent_delete_script_property)
#define AGENT_SCRIPTING_DELETE_SCRIPT_NAME_ITEM		(AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY->items+0)
#define AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY		(PRIVATE_DATA->agent_on_load_script_property)
#define AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY	(PRIVATE_DATA->agent_on_unload_script_property)

#define AGENT_SCRIPTING_SCRIPT_PROPERTY(i)				(PRIVATE_DATA->agent_scripts_property[i])
#define AGENT_SCRIPTING_SCRIPT_NAME_ITEM(i)				(AGENT_SCRIPTING_SCRIPT_PROPERTY(i)->items+0)
#define AGENT_SCRIPTING_SCRIPT_ITEM(i)						(AGENT_SCRIPTING_SCRIPT_PROPERTY(i)->items+1)

static char boot_js[] = {
#include "boot.js.dat"
	0
};

// library/Sequencer.js, published to scripts as the read-only global string indigo_sequencer_source and never evaluated by the agent itself
static char sequencer_js[] = {
#include "library/Sequencer.js.dat"
	0
};

typedef struct property_snapshot {
	indigo_property *property;
	struct property_snapshot *next;
} property_snapshot;

typedef struct {
	indigo_property *agent_run_script_property;
	indigo_property *agent_add_script_property;
	indigo_property *agent_execute_script_property;
	indigo_property *agent_delete_script_property;
	indigo_property *agent_on_load_script_property;
	indigo_property *agent_on_unload_script_property;
	indigo_property *agent_scripts_property[MAX_USER_SCRIPT_COUNT];
	indigo_property *agent_cached_property[MAX_CACHED_PROPERTY_COUNT];
	indigo_timer *timers[MAX_TIMER_COUNT];
	duk_context *ctx;
	pthread_mutex_t mutex;
	pthread_mutex_t snapshot_mutex;
	property_snapshot *snapshots;
} scripting_agent_private_data;

static scripting_agent_private_data *private_data = NULL;
static indigo_device *agent_device = NULL;
static indigo_client *agent_client = NULL;

static void save_config(indigo_device *device) {
	if (pthread_mutex_trylock(&DEVICE_CONTEXT->config_mutex) == 0) {
		pthread_mutex_unlock(&DEVICE_CONTEXT->config_mutex);
		for (int i = 0; i < MAX_USER_SCRIPT_COUNT; i++) {
			indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(i);
			if (script_property) {
				char name[INDIGO_NAME_SIZE];
				INDIGO_COPY_NAME(name, script_property->name);
				INDIGO_COPY_NAME(script_property->name, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY_NAME);
				indigo_save_property(device, NULL, script_property);
				INDIGO_COPY_NAME(script_property->name, name);
			}
		}
		indigo_save_property(device, NULL, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY);
		indigo_save_property(device, NULL, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY);
		bool saved = DEVICE_CONTEXT->property_save_file_handle != NULL;
		if (saved) {
			indigo_uni_close(&DEVICE_CONTEXT->property_save_file_handle);
			// With a saved file LOAD and REMOVE apply, a later CONFIG.LOAD reads the file only with them.
			if (CONFIG_PROPERTY->count != 3) {
				indigo_delete_property(device, CONFIG_PROPERTY, NULL);
				CONFIG_PROPERTY->count = 3;
				indigo_define_property(device, CONFIG_PROPERTY, NULL);
			}
		}
		// A running configuration load keeps CONFIG BUSY until it ends.
		if (CONFIG_PROPERTY->state != INDIGO_BUSY_STATE) {
			CONFIG_PROPERTY->state = saved ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
			CONFIG_SAVE_ITEM->sw.value = false;
			indigo_update_property(device, CONFIG_PROPERTY, NULL);
		}
	}
}

// -------------------------------------------------------------------------------- Duktape bindings

static void push_state(indigo_property_state state) {
	switch (state) {
		case INDIGO_IDLE_STATE:
			duk_push_string(PRIVATE_DATA->ctx, "Idle");
			break;
		case INDIGO_OK_STATE:
			duk_push_string(PRIVATE_DATA->ctx, "Ok");
			break;
		case INDIGO_BUSY_STATE:
			duk_push_string(PRIVATE_DATA->ctx, "Busy");
			break;
		case INDIGO_ALERT_STATE:
			duk_push_string(PRIVATE_DATA->ctx, "Alert");
			break;
	}
}

static void push_items(indigo_property *property, bool use_target) {
	duk_push_object(PRIVATE_DATA->ctx);
	for (int i = 0; i < property->count; i++) {
		indigo_item *item = property->items + i;
		switch (property->type) {
			case INDIGO_TEXT_VECTOR:
				duk_push_string(PRIVATE_DATA->ctx, indigo_get_text_item_value(item));
				break;
			case INDIGO_NUMBER_VECTOR:
				duk_push_number(PRIVATE_DATA->ctx, use_target ? item->number.target : item->number.value);
				break;
			case INDIGO_SWITCH_VECTOR:
				duk_push_boolean(PRIVATE_DATA->ctx, item->sw.value);
				break;
			case INDIGO_LIGHT_VECTOR:
				push_state(item->light.value);
				break;
			case INDIGO_BLOB_VECTOR:
				//duk_push_string(PRIVATE_DATA->ctx, item->blob.url);
				duk_push_object(PRIVATE_DATA->ctx);
				duk_push_string(PRIVATE_DATA->ctx, item->blob.url);
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "url");
				duk_push_number(PRIVATE_DATA->ctx, item->blob.size);
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "size");
				duk_push_string(PRIVATE_DATA->ctx, item->blob.format);
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "format");
				duk_push_pointer(PRIVATE_DATA->ctx, item);
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "reference");
				break;
		}
		duk_put_prop_string(PRIVATE_DATA->ctx, -2, item->name);
	}
}

static void push_item_descriptors(indigo_property *property) {
	duk_push_object(PRIVATE_DATA->ctx);
	for (int i = 0; i < property->count; i++) {
		indigo_item *item = property->items + i;
		duk_push_object(PRIVATE_DATA->ctx);
		duk_push_string(PRIVATE_DATA->ctx, item->label);
		duk_put_prop_string(PRIVATE_DATA->ctx, -2, "label");
		switch (property->type) {
			case INDIGO_TEXT_VECTOR:
				duk_push_string(PRIVATE_DATA->ctx, "text");
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "type");
				break;
			case INDIGO_NUMBER_VECTOR:
				duk_push_string(PRIVATE_DATA->ctx, "number");
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "type");
				duk_push_string(PRIVATE_DATA->ctx, item->number.format);
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "format");
				duk_push_number(PRIVATE_DATA->ctx, item->number.min);
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "min");
				duk_push_number(PRIVATE_DATA->ctx, item->number.max);
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "max");
				duk_push_number(PRIVATE_DATA->ctx, item->number.step);
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "step");
				break;
			case INDIGO_SWITCH_VECTOR:
				duk_push_string(PRIVATE_DATA->ctx, "switch");
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "type");
				break;
			case INDIGO_LIGHT_VECTOR:
				duk_push_string(PRIVATE_DATA->ctx, "light");
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "type");
				break;
			case INDIGO_BLOB_VECTOR:
				duk_push_string(PRIVATE_DATA->ctx, "blob");
				duk_put_prop_string(PRIVATE_DATA->ctx, -2, "type");
				break;
		}
		duk_put_prop_string(PRIVATE_DATA->ctx, -2, item->name);
	}
}

static indigo_property_state require_state(duk_context *ctx, duk_idx_t idx) {
	const char *state = duk_require_string(ctx, idx);
	if (!strcasecmp(state, "Ok")) {
		return INDIGO_OK_STATE;
	}
	if (!strcasecmp(state, "Busy")) {
		return INDIGO_BUSY_STATE;
	}
	if (!strcasecmp(state, "Alert")) {
		return INDIGO_ALERT_STATE;
	}
	return INDIGO_IDLE_STATE;
}

static indigo_property_perm require_perm(duk_context *ctx, duk_idx_t idx) {
	const char *state = duk_require_string(ctx, idx);
	if (!strcasecmp(state, "RO")) {
		return INDIGO_RO_PERM;
	}
	if (!strcasecmp(state, "WO")) {
		return INDIGO_WO_PERM;
	}
	return INDIGO_RW_PERM;
}

static indigo_rule require_rule(duk_context *ctx, duk_idx_t idx) {
	const char *state = duk_require_string(ctx, idx);
	if (!strcasecmp(state, "ONE_OF_MANY")) {
		return INDIGO_ONE_OF_MANY_RULE;
	}
	if (!strcasecmp(state, "AT_MOST_ONE")) {
		return INDIGO_AT_MOST_ONE_RULE;
	}
	return INDIGO_ANY_OF_MANY_RULE;
}


// function indigo_error(message)

static duk_ret_t error_message(duk_context *ctx) {
	const char *message = duk_require_string(ctx, 0);
	indigo_error("%s", message);
	return 0;
}

// function indigo_log(message)

static duk_ret_t log_message(duk_context *ctx) {
	const char *message = duk_require_string(ctx, 0);
	indigo_log("%s", message);
	return 0;
}

// function indigo_debug(message)

static duk_ret_t debug_message(duk_context *ctx) {
	const char *message = duk_require_string(ctx, 0);
	indigo_debug("%s", message);
	return 0;
}

// function indigo_trace(message)

static duk_ret_t trace_message(duk_context *ctx) {
	const char *message = duk_require_string(ctx, 0);
	indigo_trace("%s", message);
	return 0;
}

// function indigo_send_message(message)

static void send_message_handler(indigo_device *device, void *data) {
	char *message = (char *)data;
	indigo_send_message(device, IDLE_PROPERTY, "%s", message);
	free(message);
}

static duk_ret_t send_message(duk_context *ctx) {
	const char *message = duk_require_string(ctx, 0);
	if (message) {
		indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
	}
	return 0;
}

// function indigo_save_blob(file_name, item)

static duk_ret_t save_blob(duk_context *ctx) {
	const char *file_name = duk_require_string(ctx, 0);
	duk_get_prop_string(ctx, 1, "reference");
	indigo_item *item = duk_get_pointer(ctx, -1);
	duk_pop(ctx);
	if (item == NULL) {
		return 0;
	}
	if (*item->blob.url != 0 && item->blob.size == 0) {
		if (!indigo_populate_http_blob_item(item)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_populate_http_blob_item() failed");
			return 0;
		}
		duk_push_number(PRIVATE_DATA->ctx, item->blob.size);
		duk_put_prop_string(PRIVATE_DATA->ctx, 1, "size");
	}
	indigo_uni_handle *handle = indigo_uni_create_file(file_name, -INDIGO_LOG_TRACE);
	if (handle != NULL) {
		indigo_uni_write(handle, item->blob.value, item->blob.size);
		indigo_uni_close(&handle);
	} else {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_save_blob() failed");
		return 0;
	}
	return 1;
}

// function indigo_populate_blob(item)

static duk_ret_t populate_blob(duk_context *ctx) {
	duk_get_prop_string(ctx, 0, "reference");
	indigo_item *item = duk_get_pointer(ctx, -1);
	duk_pop(ctx);
	if (item == NULL) {
		return 0;
	}
	if (*item->blob.url != 0 && item->blob.size == 0) {
		if (!indigo_populate_http_blob_item(item)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_populate_http_blob_item() failed");
			return 0;
		}
		duk_push_number(PRIVATE_DATA->ctx, item->blob.size);
		duk_put_prop_string(PRIVATE_DATA->ctx, 0, "size");
	}
	return 1;
}

// function indigo_enumerate_properties(device_name, property_name)

static void enumerate_properties_handler(indigo_device *device, void *data) {
	indigo_property *property = (indigo_property *)data;
	indigo_enumerate_properties(agent_client, property);
	indigo_release_property(property);
}


static duk_ret_t enumerate_properties(duk_context *ctx) {
	const char *device = duk_is_null_or_undefined(ctx, 0) ? "" : duk_require_string(ctx, 0);
	const char *property_name = duk_is_null_or_undefined(ctx, 1) ? "" : duk_require_string(ctx, 1);
	indigo_property *property = indigo_init_text_property(NULL, device, property_name, "", "", INDIGO_OK_STATE, INDIGO_RW_PERM, 0);
	indigo_execute_handler_with_data(agent_device, enumerate_properties_handler, property);
	return 0;
}

// function indigo_enable_blob(device_name, property_name, state)

static duk_ret_t enable_blob(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_require_string(ctx, 1);
	const bool state = duk_require_boolean(ctx, 2);
	indigo_property property_template = { 0 };
	INDIGO_COPY_NAME(property_template.device, device);
	INDIGO_COPY_NAME(property_template.name, property);
	indigo_enable_blob(agent_client, &property_template, state ? INDIGO_ENABLE_BLOB_URL : INDIGO_ENABLE_BLOB_NEVER);
	return 0;
}

// function indigo_change_text_property(device_name, property_name, items)

static void change_property_handler(indigo_device *device, void *data) {
	indigo_property *property = (indigo_property *)data;
	property->access_token = indigo_get_device_or_master_token(property->device);
	indigo_change_property(agent_client, property);
	indigo_release_property(property);
}

static duk_ret_t change_text_property(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property_name = duk_require_string(ctx, 1);
	indigo_property *property = indigo_init_text_property(NULL, device, property_name, "", "", INDIGO_OK_STATE, INDIGO_RW_PERM, 128);
	property->count = 0;
	duk_enum(ctx, 2, DUK_ENUM_OWN_PROPERTIES_ONLY );
	int i = 0;
	while (duk_next(ctx, -1, true)) {
		const char *key = duk_require_string(ctx, -2);
		const char *value = duk_require_string(ctx, -1);
		property = indigo_resize_property(property, i + 1);
		INDIGO_COPY_NAME(property->items[i].name, key);
		indigo_set_text_item_value(property->items + i, value);
		duk_pop_2(ctx);
		i++;
	}
	indigo_execute_handler_with_data(agent_device, change_property_handler, property);
	return 0;
}

// function indigo_change_number_property(device_name, property_name, items)

static duk_ret_t change_number_property(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property_name = duk_require_string(ctx, 1);
	indigo_property *property = indigo_init_number_property(NULL, device, property_name, "", "", INDIGO_OK_STATE, INDIGO_RW_PERM, 128);
	property->count = 0;
	duk_enum(ctx, 2, DUK_ENUM_OWN_PROPERTIES_ONLY );
	int i = 0;
	while (duk_next(ctx, -1, true)) {
		const char *key = duk_require_string(ctx, -2);
		double value = duk_require_number(ctx, -1);
		property = indigo_resize_property(property, i + 1);
		INDIGO_COPY_NAME(property->items[i].name, key);
		property->items[i].number.value = value;
		duk_pop_2(ctx);
		i++;
	}
	indigo_execute_handler_with_data(agent_device, change_property_handler, property);
	return 0;
}

// function indigo_change_switch_property(device_name, property_name, items)

static duk_ret_t change_switch_property(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property_name = duk_require_string(ctx, 1);
	indigo_property *property = indigo_init_switch_property(NULL, device, property_name, "", "", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 128);
	property->count = 0;
	duk_enum(ctx, 2, DUK_ENUM_OWN_PROPERTIES_ONLY );
	int i = 0;
	while (duk_next(ctx, -1, true)) {
		const char *key = duk_require_string(ctx, -2);
		bool value = duk_require_boolean(ctx, -1);
		property = indigo_resize_property(property, i + 1);
		INDIGO_COPY_NAME(property->items[i].name, key);
		property->items[i].sw.value = value;
		duk_pop_2(ctx);
		i++;
	}
	indigo_execute_handler_with_data(agent_device, change_property_handler, property);
	return 0;
}

//function indigo_define_text_property(device_name, property_name, property_group, property_label, items, item_defs, state, perm, message)

static property_snapshot *copy_property_snapshot(indigo_property *property) {
	property_snapshot *snapshot = indigo_safe_malloc(sizeof(property_snapshot));
	snapshot->property = indigo_copy_property(NULL, property);
	pthread_mutex_lock(&PRIVATE_DATA->snapshot_mutex);
	snapshot->next = PRIVATE_DATA->snapshots;
	PRIVATE_DATA->snapshots = snapshot;
	pthread_mutex_unlock(&PRIVATE_DATA->snapshot_mutex);
	return snapshot;
}

static indigo_property *take_property_snapshot(void *data) {
	property_snapshot *snapshot = data;
	pthread_mutex_lock(&PRIVATE_DATA->snapshot_mutex);
	property_snapshot **entry = &PRIVATE_DATA->snapshots;
	while (*entry != snapshot) {
		entry = &(*entry)->next;
	}
	*entry = snapshot->next;
	pthread_mutex_unlock(&PRIVATE_DATA->snapshot_mutex);
	indigo_property *property = snapshot->property;
	free(snapshot);
	return property;
}

static void define_property_handler(indigo_device *device, void *data) {
	indigo_property *property = take_property_snapshot(data);
	indigo_define_property(device, property, NULL);
	indigo_release_property(property);
}

static void redefine_property_handler(indigo_device *device, void *data) {
	indigo_property *property = take_property_snapshot(data);
	indigo_delete_property(device, property, NULL);
	indigo_define_property(device, property, NULL);
	indigo_release_property(property);
}

static duk_ret_t _define_text_property(duk_context *ctx, bool redefine) {
	const char *device = duk_require_string(ctx, 0);
	const char *property_name = duk_require_string(ctx, 1);
	const char *property_group = duk_require_string(ctx, 2);
	const char *property_label = duk_require_string(ctx, 3);
	indigo_property_state state = require_state(ctx, 6);
	indigo_property_perm perm = require_perm(ctx, 7);
	const char *message = duk_get_string(ctx, 8);
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
		if (tmp == NULL || (!strcmp(tmp->device, device) && !strcmp(tmp->name, property_name))) {
			PRIVATE_DATA->agent_cached_property[i] = tmp = indigo_init_text_property(tmp, device, property_name, property_group, property_label, state, perm, MAX_ITEMS);
			duk_enum(ctx, 4, DUK_ENUM_OWN_PROPERTIES_ONLY );
			tmp->count = 0;
			while (duk_next(ctx, -1, true)) {
				if (tmp->count >= tmp->allocated_count) {
					int saved_count = tmp->count;
					PRIVATE_DATA->agent_cached_property[i] = tmp = indigo_resize_property(tmp, tmp->allocated_count + MAX_ITEMS);
					INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Resizing property %s.%s from %d to %d items", tmp->device, tmp->name, saved_count, tmp->allocated_count);
					tmp->count = saved_count;
				}
				indigo_item *item = tmp->items + tmp->count;
				const char *key = duk_require_string(ctx, -2);
				INDIGO_COPY_NAME(item->name, key);
				indigo_set_text_item_value(item, duk_to_string(ctx, -1));
				duk_get_prop_string(ctx, 5, key);
				duk_get_prop_string(ctx, -1, "label");
				INDIGO_COPY_VALUE(item->label, duk_to_string(ctx, -1));
				duk_pop(ctx); // label
				duk_pop(ctx); // item defs
				duk_pop_2(ctx); // item
				tmp->count++;
			}
			indigo_execute_handler_with_data(agent_device, redefine ? redefine_property_handler : define_property_handler, copy_property_snapshot(tmp));
			if (message) {
				indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
			}
			return 0;
		}
	}
	return DUK_RET_ERROR;
}

static duk_ret_t define_text_property(duk_context *ctx) {
	return _define_text_property(ctx, false);
}

static duk_ret_t redefine_text_property(duk_context *ctx) {
	return _define_text_property(ctx, true);
}

//function indigo_define_number_property(device_name, property_name, property_group, property_label, items, item_labels, state, perm, message)

static duk_ret_t _define_number_property(duk_context *ctx, bool redefine) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_require_string(ctx, 1);
	const char *property_group = duk_require_string(ctx, 2);
	const char *property_label = duk_require_string(ctx, 3);
	indigo_property_state state = require_state(ctx, 6);
	indigo_property_perm perm = require_perm(ctx, 7);
	const char *message = duk_get_string(ctx, 8);
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
		if (tmp == NULL || (!strcmp(tmp->device, device) && !strcmp(tmp->name, property))) {
			PRIVATE_DATA->agent_cached_property[i] = tmp = indigo_init_number_property(tmp, device, property, property_group, property_label, state, perm, MAX_ITEMS);
			duk_enum(ctx, 4, DUK_ENUM_OWN_PROPERTIES_ONLY );
			tmp->count = 0;
			while (duk_next(ctx, -1, true)) {
				if (tmp->count >= tmp->allocated_count) {
					int saved_count = tmp->count;
					PRIVATE_DATA->agent_cached_property[i] = tmp = indigo_resize_property(tmp, tmp->allocated_count + MAX_ITEMS);
					INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Resizing property %s.%s from %d to %d items", tmp->device, tmp->name, saved_count, tmp->allocated_count);
					tmp->count = saved_count;
				}
				indigo_item *item = tmp->items + tmp->count;
				const char *key = duk_require_string(ctx, -2);
				INDIGO_COPY_NAME(item->name, key);
				item->number.value = duk_to_number(ctx, -1);
				duk_get_prop_string(ctx, 5, key);
				duk_get_prop_string(ctx, -1, "label");
				INDIGO_COPY_VALUE(item->label, duk_to_string(ctx, -1));
				duk_pop(ctx); // label
				duk_get_prop_string(ctx, -1, "format");
				INDIGO_COPY_VALUE(item->number.format, duk_to_string(ctx, -1));
				duk_pop(ctx); // format
				duk_get_prop_string(ctx, -1, "min");
				item->number.min = duk_to_number(ctx, -1);
				duk_pop(ctx); // min
				duk_get_prop_string(ctx, -1, "max");
				item->number.max = duk_to_number(ctx, -1);
				duk_pop(ctx); // max
				duk_get_prop_string(ctx, -1, "step");
				item->number.step = duk_to_number(ctx, -1);
				duk_pop(ctx); // step
				duk_pop(ctx); // item defs
				duk_pop_2(ctx); // item
				tmp->count++;
			}
			indigo_execute_handler_with_data(agent_device, redefine ? redefine_property_handler : define_property_handler, copy_property_snapshot(tmp));
			if (message) {
				indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
			}
			return 0;
		}
	}
	return DUK_RET_ERROR;
}

static duk_ret_t define_number_property(duk_context *ctx) {
	return _define_number_property(ctx, false);
}

static duk_ret_t redefine_number_property(duk_context *ctx) {
	return _define_number_property(ctx, true);
}

//function indigo_define_switch_property(device_name, property_name, property_group, property_label, items, item_labels, state, perm, rule, message)

static duk_ret_t _define_switch_property(duk_context *ctx, bool redefine) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_require_string(ctx, 1);
	const char *property_group = duk_require_string(ctx, 2);
	const char *property_label = duk_require_string(ctx, 3);
	indigo_property_state state = require_state(ctx, 6);
	indigo_property_perm perm = require_perm(ctx, 7);
	indigo_rule rule = require_rule(ctx, 8);
	const char *message = duk_get_string(ctx, 9);
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
		if (tmp == NULL || (!strcmp(tmp->device, device) && !strcmp(tmp->name, property))) {
			PRIVATE_DATA->agent_cached_property[i] = tmp = indigo_init_switch_property(tmp, device, property, property_group, property_label, state, perm, rule, MAX_ITEMS);
			duk_enum(ctx, 4, DUK_ENUM_OWN_PROPERTIES_ONLY );
			tmp->count = 0;
			while (duk_next(ctx, -1, true)) {
				if (tmp->count >= tmp->allocated_count) {
					int saved_count = tmp->count;
					PRIVATE_DATA->agent_cached_property[i] = tmp = indigo_resize_property(tmp, tmp->allocated_count + MAX_ITEMS);
					INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Resizing property %s.%s from %d to %d items", tmp->device, tmp->name, saved_count, tmp->allocated_count);
					tmp->count = saved_count;
				}
				indigo_item *item = tmp->items + tmp->count;
				const char *key = duk_require_string(ctx, -2);
				INDIGO_COPY_NAME(item->name, key);
				item->sw.value = duk_to_boolean(ctx, -1);
				duk_get_prop_string(ctx, 5, key);
				duk_get_prop_string(ctx, -1, "label");
				INDIGO_COPY_VALUE(item->label, duk_to_string(ctx, -1));
				duk_pop(ctx); // label
				duk_pop(ctx); // item defs
				duk_pop_2(ctx); // item
				tmp->count++;
			}
			indigo_execute_handler_with_data(agent_device, redefine ? redefine_property_handler : define_property_handler, copy_property_snapshot(tmp));
			if (message) {
				indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
			}
			return 0;
		}
	}
	return DUK_RET_ERROR;
}

static duk_ret_t define_switch_property(duk_context *ctx) {
	return _define_switch_property(ctx, false);
}

static duk_ret_t redefine_switch_property(duk_context *ctx) {
	return _define_switch_property(ctx, true);
}

//function indigo_define_light_property(device_name, property_name, property_group, property_label, items, item_labels, state, message)

static duk_ret_t _define_light_property(duk_context *ctx, bool redefine) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_require_string(ctx, 1);
	const char *property_group = duk_require_string(ctx, 2);
	const char *property_label = duk_require_string(ctx, 3);
	indigo_property_state state = require_state(ctx, 6);
	const char *message = duk_get_string(ctx, 7);
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
		if (tmp == NULL || (!strcmp(tmp->device, device) && !strcmp(tmp->name, property))) {
			PRIVATE_DATA->agent_cached_property[i] = tmp = indigo_init_light_property(tmp, device, property, property_group, property_label, state, MAX_ITEMS);
			duk_enum(ctx, 4, DUK_ENUM_OWN_PROPERTIES_ONLY );
			tmp->count = 0;
			while (duk_next(ctx, -1, true)) {
				if (tmp->count >= tmp->allocated_count) {
					int saved_count = tmp->count;
					PRIVATE_DATA->agent_cached_property[i] = tmp = indigo_resize_property(tmp, tmp->allocated_count + MAX_ITEMS);
					INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Resizing property %s.%s from %d to %d items", tmp->device, tmp->name, saved_count, tmp->allocated_count);
					tmp->count = saved_count;
				}
				indigo_item *item = tmp->items + tmp->count;
				const char *key = duk_require_string(ctx, -2);
				INDIGO_COPY_NAME(item->name, key);
				item->light.value = require_state(ctx, -1);
				duk_get_prop_string(ctx, 5, key);
				duk_get_prop_string(ctx, -1, "label");
				INDIGO_COPY_VALUE(item->label, duk_to_string(ctx, -1));
				duk_pop(ctx); // label
				duk_pop(ctx); // item defs
				duk_pop_2(ctx); // item
				tmp->count++;
			}
			indigo_execute_handler_with_data(agent_device, redefine ? redefine_property_handler : define_property_handler, copy_property_snapshot(tmp));
			if (message) {
				indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
			}
			return 0;
		}
	}
	return DUK_RET_ERROR;
}

static duk_ret_t define_light_property(duk_context *ctx) {
	return _define_light_property(ctx, false);
}

static duk_ret_t redefine_light_property(duk_context *ctx) {
	return _define_light_property(ctx, true);
}

//function indigo_update_text_property(device_name, property_name, items, state, message)

static void update_property_handler(indigo_device *device, void *data) {
	indigo_property *property = take_property_snapshot(data);
	for (int i = 0; i < property->count; i++) {
		property->items[i].do_update = true;
	}
	property->do_update = true;
	indigo_update_property(device, property, NULL);
	indigo_release_property(property);
}

static duk_ret_t update_text_property(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_require_string(ctx, 1);
	indigo_property_state state = require_state(ctx, 3);
	const char *message = duk_get_string(ctx, 4);
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
		if (tmp && !strcmp(tmp->device, device) && !strcmp(tmp->name, property)) {
			duk_enum(ctx, 2, DUK_ENUM_OWN_PROPERTIES_ONLY );
			while (duk_next(ctx, -1, true)) {
				const char *name = duk_require_string(ctx, -2);
				for (int j = 0; j < tmp->count; j++) {
					indigo_item *item = tmp->items + j;
					if (!strcmp(item->name, name)) {
						indigo_set_text_item_value(item, duk_to_string(ctx, -1));
						break;
					}
				}
				duk_pop_2(ctx); // item
			}
			tmp->state = state;
			indigo_execute_handler_with_data(agent_device, update_property_handler, copy_property_snapshot(tmp));
			if (message) {
				indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
			}
		}
	}
	return 0;
}

//function indigo_update_number_property(device_name, property_name, items, state, message)

static duk_ret_t update_number_property(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_require_string(ctx, 1);
	indigo_property_state state = require_state(ctx, 3);
	const char *message = duk_get_string(ctx, 4);
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
		if (tmp && !strcmp(tmp->device, device) && !strcmp(tmp->name, property)) {
			duk_enum(ctx, 2, DUK_ENUM_OWN_PROPERTIES_ONLY);
			while (duk_next(ctx, -1, true)) {
				const char *name = duk_require_string(ctx, -2);
				for (int j = 0; j < tmp->count; j++) {
					indigo_item *item = tmp->items + j;
					if (!strcmp(item->name, name)) {
						item->number.value = duk_to_number(ctx, -1);
						break;
					}
				}
				duk_pop_2(ctx); // item
			}
			tmp->state = state;
			indigo_execute_handler_with_data(agent_device, update_property_handler, copy_property_snapshot(tmp));
			if (message) {
				indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
			}
		}
	}
	return 0;
}

//function indigo_update_switch_property(device_name, property_name, items, state, message)

static duk_ret_t update_switch_property(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_require_string(ctx, 1);
	indigo_property_state state = require_state(ctx, 3);
	const char *message = duk_get_string(ctx, 4);
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
		if (tmp && !strcmp(tmp->device, device) && !strcmp(tmp->name, property)) {
			duk_enum(ctx, 2, DUK_ENUM_OWN_PROPERTIES_ONLY );
			while (duk_next(ctx, -1, true)) {
				const char *name = duk_require_string(ctx, -2);
				for (int j = 0; j < tmp->count; j++) {
					indigo_item *item = tmp->items + j;
					if (!strcmp(item->name, name)) {
						item->sw.value = duk_to_boolean(ctx, -1);
						break;
					}
				}
				duk_pop_2(ctx); // item
			}
			tmp->state = state;
			indigo_execute_handler_with_data(agent_device, update_property_handler, copy_property_snapshot(tmp));
			if (message) {
				indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
			}
		}
	}
	return 0;
}

//function indigo_update_light_property(device_name, property_name, items, state, message)

static duk_ret_t update_light_property(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_require_string(ctx, 1);
	indigo_property_state state = require_state(ctx, 3);
	const char *message = duk_get_string(ctx, 4);
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
		if (tmp && !strcmp(tmp->device, device) && !strcmp(tmp->name, property)) {
			duk_enum(ctx, 2, DUK_ENUM_OWN_PROPERTIES_ONLY );
			while (duk_next(ctx, -1, true)) {
				const char *name = duk_require_string(ctx, -2);
				for (int j = 0; j < tmp->count; j++) {
					indigo_item *item = tmp->items + j;
					if (!strcmp(item->name, name)) {
						item->light.value = require_state(ctx, -1);
						break;
					}
				}
				duk_pop_2(ctx); // item
			}
			tmp->state = state;
			indigo_execute_handler_with_data(agent_device, update_property_handler, copy_property_snapshot(tmp));
			if (message) {
				indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
			}
		}
	}
	return 0;
}

//function indigo_delete_property(device_name, property_name, message)

static void delete_property_handler(indigo_device *device, void *data) {
	indigo_property *property = (indigo_property *)data;
	indigo_delete_property(device, property, NULL);
	indigo_release_property(property);
}

static duk_ret_t delete_property(duk_context *ctx) {
	const char *device = duk_require_string(ctx, 0);
	const char *property = duk_get_string(ctx, 1);
	const char *message = duk_get_string(ctx, 2);
	if (device && property) {
		for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
			indigo_property *tmp = PRIVATE_DATA->agent_cached_property[i];
			if (tmp && !strcmp(tmp->device, device) && !strcmp(tmp->name, property)) {
				PRIVATE_DATA->agent_cached_property[i] = NULL;
				indigo_execute_handler_with_data(agent_device, delete_property_handler, tmp);
				if (message) {
					indigo_execute_handler_with_data(agent_device, send_message_handler, (void *)strdup(message));
				}
			}
		}
	}
	return 0;
}

static duk_ret_t dtos(duk_context *ctx) {
	char sexagesimal[128];
	const double value = duk_require_number(ctx, 0);
	const char *format = duk_get_string(ctx, 1);
	duk_push_string(ctx, indigo_dtos_r(value, format, sexagesimal, sizeof(sexagesimal)));
	return 1;
}

static duk_ret_t stod(duk_context *ctx) {
	const char *value = duk_get_string(ctx, 0);
	duk_push_number(ctx, indigo_stod((char *)value));
	return 1;
}

static duk_ret_t solar_altitude(duk_context *ctx) {
	double latitude = duk_require_number(ctx, 0);
	double longitude = duk_require_number(ctx, 1);
	equatorial_coords_s sun_pos;
	time_t now = time(NULL);
	double jd = UT2JD(now);
	indigocat_sun_equatorial_coords(jd, &sun_pos);
	// indigocat returns J2000 coordinates, indigo_radec_to_altaz() needs coordinates of date
	double ra = sun_pos.ra / 15.0, dec = sun_pos.dec;
	indigo_j2k_to_eq(indigo_eq_of_date(jd), &ra, &dec);
	double alt, az;
	indigo_radec_to_altaz(ra, dec, &now, latitude, longitude, 0, &alt, &az);
	duk_push_number(ctx, alt);
	return 1;
}

static duk_ret_t target_altitude(duk_context *ctx) {
	double ra = duk_require_number(ctx, 0);
	double dec = duk_require_number(ctx, 1);
	double latitude = duk_require_number(ctx, 2);
	double longitude = duk_require_number(ctx, 3);
	double alt, az;
	time_t now = time(NULL);
	// ra/dec are J2000 like @target and the mount steps, indigo_radec_to_altaz() needs coordinates of date
	indigo_j2k_to_eq(indigo_eq_of_date(UT2JD(now)), &ra, &dec);
	indigo_radec_to_altaz(ra, dec, &now, latitude, longitude, 0, &alt, &az);
	duk_push_number(ctx, alt);
	return 1;
}

// function indigo_set_timer(function, delay);

static void timer_handler(indigo_device *device, void *data) {
	pthread_mutex_lock(&PRIVATE_DATA->mutex);
	uintptr_t index = (uintptr_t)data;
	duk_push_global_object(PRIVATE_DATA->ctx);
	duk_get_prop_string(PRIVATE_DATA->ctx, -1, "indigo_timers");
	duk_push_number(PRIVATE_DATA->ctx, (double)(index - 1));
	duk_get_prop(PRIVATE_DATA->ctx, -2);
	if (duk_pcall(PRIVATE_DATA->ctx, 0)) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "timer call failed (%s)", duk_safe_to_string(PRIVATE_DATA->ctx, -1));
	}
	duk_pop_3(PRIVATE_DATA->ctx);
	pthread_mutex_unlock(&PRIVATE_DATA->mutex);
}

static bool parse_utc(const char *input, time_t now, struct tm *tm_time) {
	struct tm now_tm;
	indigo_gmtime(&now, &now_tm);
	*tm_time = now_tm;
	int y, m, d, H, M, S;
	if (sscanf(input, "%d-%d-%d %d:%d:%d", &y, &m, &d, &H, &M, &S) == 6) {
		tm_time->tm_year = y - 1900;
		tm_time->tm_mon  = m - 1;
		tm_time->tm_mday = d;
		tm_time->tm_hour = H;
		tm_time->tm_min  = M;
		tm_time->tm_sec  = S;
		return true;
	}
	if (sscanf(input, "%d-%d-%d %d:%d", &y, &m, &d, &H, &M) == 5) {
		tm_time->tm_year = y - 1900;
		tm_time->tm_mon  = m - 1;
		tm_time->tm_mday = d;
		tm_time->tm_hour = H;
		tm_time->tm_min  = M;
		tm_time->tm_sec  = 0;
		return true;
	}
	if (sscanf(input, "%d:%d:%d", &H, &M, &S) == 3) {
		tm_time->tm_hour = H;
		tm_time->tm_min  = M;
		tm_time->tm_sec  = S;
		time_t target_time = indigo_timegm(tm_time);
		if (target_time <= now) {
			tm_time->tm_mday += 1;
			indigo_timegm(tm_time);
		}
		return true;
	}
	if (sscanf(input, "%d:%d", &H, &M) == 2) {
		tm_time->tm_hour = H;
		tm_time->tm_min  = M;
		tm_time->tm_sec  = 0;
		time_t target_time = indigo_timegm(tm_time);
		if (target_time <= now) {
			tm_time->tm_mday += 1;
			indigo_timegm(tm_time);
		}
		return true;
	}
	return false;
}

static duk_ret_t utc_to_time(duk_context *ctx) {
	const char *utc = duk_require_string(ctx, 0);
	struct tm tm_time;
	memset(&tm_time, 0, sizeof(struct tm));
	if (!parse_utc(utc, time(NULL), &tm_time)) {
		return DUK_RET_ERROR;
	}
	time_t target_time = indigo_timegm(&tm_time);
	if (target_time == -1) {
		return DUK_RET_ERROR;
	}
	duk_push_number(ctx, target_time);
	return 1;
}

static duk_ret_t utc_to_delay(duk_context *ctx) {
	const char *utc = duk_require_string(ctx, 0);
	struct tm tm_time;
	memset(&tm_time, 0, sizeof(struct tm));
	time_t now = time(NULL);
	if (!parse_utc(utc, now, &tm_time)) {
		return DUK_RET_ERROR;
	}
	time_t target_time = indigo_timegm(&tm_time);
	if (target_time == -1) {
		return DUK_RET_ERROR;
	}
	duk_push_number(ctx, target_time > now ? target_time - now : 0);
	return 1;
}

static duk_ret_t time_to_delay(duk_context *ctx) {
	time_t now = time(NULL);
	time_t target_time = (long)duk_require_number(ctx, 0);
	duk_push_number(ctx, target_time > now ? target_time - now : 0);
	return 1;
}

static duk_ret_t time_to_utc(duk_context *ctx) {
	time_t target_time = (long)duk_require_number(ctx, 0);
	struct tm utc_time;
	indigo_gmtime(&target_time, &utc_time);
	char buffer[20];
	strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &utc_time);
	duk_push_string(ctx, buffer);
	return 1;
}

static duk_ret_t delay_to_utc(duk_context *ctx) {
	time_t target_time = time(NULL) + (long)duk_require_number(ctx, 0);
	struct tm utc_time;
	indigo_gmtime(&target_time, &utc_time);
	char buffer[20];
	strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &utc_time);
	duk_push_string(ctx, buffer);
	return 1;
}

static duk_ret_t set_timer(duk_context *ctx) {
	for (uintptr_t index = 0; index < MAX_TIMER_COUNT; index++) {
		if (PRIVATE_DATA->timers[index] == NULL) {
			duk_push_global_object(PRIVATE_DATA->ctx);
			duk_get_prop_string(PRIVATE_DATA->ctx, -1, "indigo_timers");
			duk_push_number(PRIVATE_DATA->ctx, (double)index);
			duk_dup(PRIVATE_DATA->ctx, 0);
			duk_put_prop(PRIVATE_DATA->ctx, -3);
			double delay = duk_require_number(ctx, 1);
			if (indigo_set_timer_with_data(agent_device, delay, timer_handler, PRIVATE_DATA->timers + index, (void *)(index + 1))) {
				duk_push_int(ctx, (int)index);
			} else {
				duk_push_int(ctx, -1);
			}
			return 1;
		}
	}
	return DUK_RET_ERROR;
}

// function indigo_cancel_timer(timer);

static duk_ret_t cancel_timer(duk_context *ctx) {
	int i = duk_require_int(ctx, 0);
	if (0 <= i && i < MAX_TIMER_COUNT) {
		if (PRIVATE_DATA->timers[i]) {
			if (indigo_cancel_timer(agent_device, PRIVATE_DATA->timers + i)) {
				return 0;
			}
		}
	}
	return DUK_RET_ERROR;
}

static bool execute_script(indigo_property *property) {
	bool result = true;
	char *script = indigo_get_text_item_value(property->count == 1 ? property->items : property->items + 1);
	if (script && *script) {
		pthread_mutex_lock(&PRIVATE_DATA->mutex);
		if (duk_peval_string(PRIVATE_DATA->ctx, script)) {
			indigo_send_message(agent_device, ALERT_PROPERTY, "Failed to execute script '%s' (%s)", property->label, duk_safe_to_string(PRIVATE_DATA->ctx, -1));
			result = false;
		}
		pthread_mutex_unlock(&PRIVATE_DATA->mutex);
	}
	return result;
}

static void on_load_finalizer(indigo_device *device) {
	if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		indigo_execute_handler_in(device, 0.1, on_load_finalizer);
		return;
	}
	bool result = CONFIG_PROPERTY->state == INDIGO_OK_STATE;
	if (result) {
		AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, "Executing on-load scripts");
		for (int i = 1; i < AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->count; i++) {
			indigo_item *item = AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->items + i;
			if (item->sw.value) {
				int j = atoi(item->name + strlen(AGENT_SCRIPTING_SCRIPT_PROPERTY_NAME) - 2);
				indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(j);
				if (script_property && !execute_script(script_property)) {
					result = false;
				}
			}
		}
	}
	AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->state = result ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	indigo_update_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, result ? NULL : "On-load script execution failed");
}

// -------------------------------------------------------------------------------- INDIGO agent device implementation

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result agent_device_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_AGENT) == INDIGO_OK) {
		// -------------------------------------------------------------------------------- Script properties
		AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, AGENT_MAIN_GROUP, "Run script", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(AGENT_SCRIPTING_RUN_SCRIPT_ITEM, AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME, "Script", "");
		AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY_NAME, AGENT_MAIN_GROUP, "Add script", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM, AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM_NAME, "Name", "");
		indigo_init_text_item_raw(AGENT_SCRIPTING_ADD_SCRIPT_ITEM, AGENT_SCRIPTING_ADD_SCRIPT_ITEM_NAME, "Script", "");
		AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY_NAME, AGENT_MAIN_GROUP, "Execute script", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, MAX_USER_SCRIPT_COUNT);
		if (AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->count = 0;
		AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY_NAME, AGENT_MAIN_GROUP, "Delete script", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(AGENT_SCRIPTING_DELETE_SCRIPT_NAME_ITEM, AGENT_SCRIPTING_DELETE_SCRIPT_NAME_ITEM_NAME, "Name", "");
		AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY_NAME, AGENT_MAIN_GROUP, "Execute on agent load", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, MAX_USER_SCRIPT_COUNT + 1);
		if (AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->count = 1;
		indigo_init_switch_item(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->items, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY_NAME, "New script", false);
		AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY_NAME, AGENT_MAIN_GROUP, "Execute on agent unload", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, MAX_USER_SCRIPT_COUNT + 1);
		if (AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->count = 1;
		indigo_init_switch_item(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->items, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY_NAME, "New script", false);
		// --------------------------------------------------------------------------------
		CONNECTION_PROPERTY->hidden = true;
		CONFIG_PROPERTY->hidden = true;
		PROFILE_PROPERTY->hidden = true;
    pthread_mutexattr_t Attr;
    pthread_mutexattr_init(&Attr);
    pthread_mutexattr_settype(&Attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&PRIVATE_DATA->mutex, &Attr);
	pthread_mutex_init(&PRIVATE_DATA->snapshot_mutex, NULL);
		if ((PRIVATE_DATA->ctx = duk_create_heap_default())) {
      pthread_mutex_lock(&PRIVATE_DATA->mutex);
			duk_push_c_function(PRIVATE_DATA->ctx, error_message, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_error");
			duk_push_c_function(PRIVATE_DATA->ctx, log_message, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_log");
			duk_push_c_function(PRIVATE_DATA->ctx, debug_message, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_debug");
			duk_push_c_function(PRIVATE_DATA->ctx, trace_message, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_trace");
			duk_push_c_function(PRIVATE_DATA->ctx, send_message, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_send_message");
			duk_push_c_function(PRIVATE_DATA->ctx, save_blob, 2);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_save_blob");
			duk_push_c_function(PRIVATE_DATA->ctx, populate_blob, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_populate_blob");
			duk_push_c_function(PRIVATE_DATA->ctx, enumerate_properties, 2);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_enumerate_properties");
			duk_push_c_function(PRIVATE_DATA->ctx, enable_blob, 3);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_enable_blob");
			duk_push_c_function(PRIVATE_DATA->ctx, change_text_property, 3);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_change_text_property");
			duk_push_c_function(PRIVATE_DATA->ctx, change_number_property, 3);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_change_number_property");
			duk_push_c_function(PRIVATE_DATA->ctx, change_switch_property, 3);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_change_switch_property");
			duk_push_c_function(PRIVATE_DATA->ctx, define_text_property, 9);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_define_text_property");
			duk_push_c_function(PRIVATE_DATA->ctx, redefine_text_property, 9);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_redefine_text_property");
			duk_push_c_function(PRIVATE_DATA->ctx, define_number_property, 9);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_define_number_property");
			duk_push_c_function(PRIVATE_DATA->ctx, redefine_number_property, 9);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_redefine_number_property");
			duk_push_c_function(PRIVATE_DATA->ctx, define_switch_property, 10);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_define_switch_property");
			duk_push_c_function(PRIVATE_DATA->ctx, redefine_switch_property, 10);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_redefine_switch_property");
			duk_push_c_function(PRIVATE_DATA->ctx, define_light_property, 8);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_define_light_property");
			duk_push_c_function(PRIVATE_DATA->ctx, redefine_light_property, 8);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_redefine_light_property");
			duk_push_c_function(PRIVATE_DATA->ctx, update_text_property, 5);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_update_text_property");
			duk_push_c_function(PRIVATE_DATA->ctx, update_number_property, 5);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_update_number_property");
			duk_push_c_function(PRIVATE_DATA->ctx, update_switch_property, 5);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_update_switch_property");
			duk_push_c_function(PRIVATE_DATA->ctx, update_light_property, 5);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_update_light_property");
			duk_push_c_function(PRIVATE_DATA->ctx, delete_property, 3);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_delete_property");
			duk_push_c_function(PRIVATE_DATA->ctx, dtos, 2);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_dtos");
			duk_push_c_function(PRIVATE_DATA->ctx, stod, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_stod");
			duk_push_c_function(PRIVATE_DATA->ctx, solar_altitude, 2);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_solar_altitude");
			duk_push_c_function(PRIVATE_DATA->ctx, target_altitude, 4);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_target_altitude");
			duk_push_c_function(PRIVATE_DATA->ctx, set_timer, 2);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_set_timer");
			duk_push_c_function(PRIVATE_DATA->ctx, utc_to_time, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_utc_to_time");
			duk_push_c_function(PRIVATE_DATA->ctx, utc_to_delay, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_utc_to_delay");
			duk_push_c_function(PRIVATE_DATA->ctx, time_to_delay, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_time_to_delay");
			duk_push_c_function(PRIVATE_DATA->ctx, delay_to_utc, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_delay_to_utc");
			duk_push_c_function(PRIVATE_DATA->ctx, time_to_utc, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_time_to_utc");
			duk_push_c_function(PRIVATE_DATA->ctx, utc_to_delay, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_utc_diff");
			duk_push_c_function(PRIVATE_DATA->ctx, time_to_delay, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_local_time_diff");
			duk_push_c_function(PRIVATE_DATA->ctx, cancel_timer, 1);
			duk_put_global_string(PRIVATE_DATA->ctx, "indigo_cancel_timer");
			if (duk_peval_string(PRIVATE_DATA->ctx, boot_js)) {
				INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s", duk_safe_to_string(PRIVATE_DATA->ctx, -1));
			} else {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "boot.js executed");
			}
			// neither writable nor configurable, so a script can neither replace nor delete it; loading it stays the script's choice
			duk_push_global_object(PRIVATE_DATA->ctx);
			duk_push_string(PRIVATE_DATA->ctx, "indigo_sequencer_source");
			duk_push_lstring(PRIVATE_DATA->ctx, sequencer_js, sizeof(sequencer_js) - 1);
			duk_def_prop(PRIVATE_DATA->ctx, -3, DUK_DEFPROP_HAVE_VALUE | DUK_DEFPROP_CLEAR_WRITABLE | DUK_DEFPROP_SET_ENUMERABLE | DUK_DEFPROP_CLEAR_CONFIGURABLE);
			duk_pop(PRIVATE_DATA->ctx);
      pthread_mutex_unlock(&PRIVATE_DATA->mutex);
		}
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return agent_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY);
	for (int i = 0; i < MAX_USER_SCRIPT_COUNT; i++) {
		indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(i);
		if (script_property) {
			indigo_define_property(device, script_property, NULL);
		}
	}
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *cached_property = PRIVATE_DATA->agent_cached_property[i];
		if (cached_property) {
			indigo_define_property(device, cached_property, NULL);
		}
	}
	pthread_mutex_lock(&PRIVATE_DATA->mutex);
	duk_push_global_object(PRIVATE_DATA->ctx);
	if (duk_get_prop_string(PRIVATE_DATA->ctx, -1, "indigo_on_enumerate_properties")) {
		duk_push_string(PRIVATE_DATA->ctx, property && *property->device ? property->device : "");
		duk_push_string(PRIVATE_DATA->ctx, property && *property->name ? property->name : "");
		if (duk_pcall(PRIVATE_DATA->ctx, 2)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_on_enumerate_properties() call failed (%s)", duk_safe_to_string(PRIVATE_DATA->ctx, -1));
		}
	}
	duk_pop_2(PRIVATE_DATA->ctx);
	pthread_mutex_unlock(&PRIVATE_DATA->mutex);
	return indigo_device_enumerate_properties(device, client, property);
}

static indigo_result agent_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match(CONFIG_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- CONFIG
		if (indigo_switch_match(CONFIG_LOAD_ITEM, property)) {
			indigo_device_change_property(device, client, property);
			if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
				indigo_execute_handler_in(device, 0.1, on_load_finalizer);
			} else {
				on_load_finalizer(device);
			}
			return INDIGO_OK;
		}
	} else if (indigo_property_match(AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_SCRIPTING_RUN_SCRIPT
		indigo_property_copy_values(AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY, property, false);
		AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY, NULL);
		if (execute_script(AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY)) {
			AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY->state = INDIGO_ALERT_STATE;
		}
		indigo_update_property(device, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_SCRIPTING_ADD_SCRIPT
		indigo_property_copy_values(AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY, property, false);
		bool restoring = client && !strcmp(client->name, CONFIG_READER);
		if (AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM->text.value[0] == 0) {
			AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY, "Empty script name");
			return INDIGO_OK;
		}
		int empty_slot = -1;
		for (int i = 0; i < MAX_USER_SCRIPT_COUNT; i++) {
			indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(i);
			if (script_property) {
				if (!strcmp(script_property->items[0].text.value, AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM->text.value)) {
					if (restoring) {
						indigo_set_text_item_value(AGENT_SCRIPTING_SCRIPT_ITEM(i), indigo_get_text_item_value(AGENT_SCRIPTING_ADD_SCRIPT_ITEM));
						AGENT_SCRIPTING_SCRIPT_PROPERTY(i)->state = INDIGO_OK_STATE;
						indigo_update_property(device, AGENT_SCRIPTING_SCRIPT_PROPERTY(i), NULL);
						indigo_set_text_item_value(AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM, "");
						indigo_set_text_item_value(AGENT_SCRIPTING_ADD_SCRIPT_ITEM, "");
						AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY->state = INDIGO_OK_STATE;
						indigo_update_property(device, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY, NULL);
						return INDIGO_OK;
					}
					AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY->state = INDIGO_ALERT_STATE;
					indigo_update_property(device, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY, "Script %s already exists", AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM->text.value);
					return INDIGO_OK;
				}
			} else if (empty_slot == -1) {
				empty_slot = i;
			}
		}
		if (empty_slot == -1) {
			AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY, "Too many scripts defined");
			return INDIGO_OK;
		} else {
			char name[INDIGO_NAME_SIZE];
			snprintf(name, sizeof(name), AGENT_SCRIPTING_SCRIPT_PROPERTY_NAME, empty_slot);
			indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(empty_slot) = indigo_init_text_property(NULL, device->name, name, SCRIPT_GROUP, AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM->text.value, INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
			indigo_init_text_item_raw(script_property->items + 0, AGENT_SCRIPTING_SCRIPT_NAME_ITEM_NAME, "Name", AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM->text.value);
			indigo_init_text_item_raw(script_property->items + 1, AGENT_SCRIPTING_SCRIPT_ITEM_NAME, "Script", indigo_get_text_item_value(AGENT_SCRIPTING_ADD_SCRIPT_ITEM));
			indigo_define_property(device, script_property, NULL);
			int j = AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->count;
			indigo_delete_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
			indigo_delete_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, NULL);
			indigo_delete_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, NULL);
			AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->count++;
			AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->count++;
			AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->count++;
			indigo_init_switch_item(AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->items + j, name, AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM->text.value, false);
			indigo_init_switch_item(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->items + (j + 1), name, AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM->text.value, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->items->sw.value);
			indigo_init_switch_item(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->items + (j + 1), name, AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM->text.value, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->items->sw.value);
			indigo_property_sort_items(AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, 0);
			indigo_property_sort_items(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, 1);
			indigo_property_sort_items(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, 1);
			indigo_define_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
			indigo_define_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, NULL);
			indigo_define_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, NULL);
		}
		indigo_set_text_item_value(AGENT_SCRIPTING_ADD_SCRIPT_NAME_ITEM, "");
		indigo_set_text_item_value(AGENT_SCRIPTING_ADD_SCRIPT_ITEM, "");
		AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY, NULL);
		if (!restoring) {
			save_config(device);
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_SCRIPTING_EXECUTE_SCRIPT
		indigo_property_copy_values(AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, property, false);
		AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
		for (int i = 0; i < AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->count; i++) {
			indigo_item *item = AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->items + i;
			if (item->sw.value) {
				item->sw.value = false;
				int j = atoi(item->name + strlen(AGENT_SCRIPTING_SCRIPT_PROPERTY_NAME) - 2);
				indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(j);
				if (script_property) {
					if (!execute_script(script_property)) {
						AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->state = INDIGO_ALERT_STATE;
						indigo_update_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
						return INDIGO_OK;
					}
					break;
				}
			}
		}
		AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_SCRIPTING_DELETE_SCRIPT
		indigo_property_copy_values(AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY, property, false);
		AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY->state = INDIGO_ALERT_STATE;
		for (int i = 0; i < AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->count; i++) {
			indigo_item *item = AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->items + i;
			int j = atoi(item->name + strlen(AGENT_SCRIPTING_SCRIPT_PROPERTY_NAME) - 2);
			indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(j);
			if (script_property && !strcmp(AGENT_SCRIPTING_DELETE_SCRIPT_NAME_ITEM->text.value, AGENT_SCRIPTING_SCRIPT_NAME_ITEM(j)->text.value)) {
				indigo_delete_property(device, script_property, NULL);
				indigo_release_property(script_property);
				AGENT_SCRIPTING_SCRIPT_PROPERTY(j) = NULL;
				indigo_delete_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
				indigo_delete_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, NULL);
				indigo_delete_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, NULL);
				int count = AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->count;
				if (i + 1 < count) {
					memmove(AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->items + i, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->items + i + 1, sizeof(indigo_item) * (count - i - 1));
					memmove(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->items + (i + 1), AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->items + i + 2, sizeof(indigo_item) * (count - i - 1));
					memmove(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->items + (i + 1), AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->items + i + 2, sizeof(indigo_item) * (count - i - 1));
				}
				AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->count--;
				AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->count--;
				AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->count--;
				AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY->state = INDIGO_OK_STATE;
				indigo_define_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
				indigo_define_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, NULL);
				indigo_define_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, NULL);
				break;
			}
		}
		indigo_set_text_item_value(AGENT_SCRIPTING_DELETE_SCRIPT_NAME_ITEM, "");
		indigo_update_property(device, AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY, AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY->state == INDIGO_OK_STATE ? NULL : "Script not found");
		save_config(device);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_SCRIPTING_ON_LOAD_SCRIPT
		indigo_property_copy_values(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, property, false);
		AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, NULL);
		if (client == NULL || strcmp(client->name, CONFIG_READER)) {
			save_config(device);
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_SCRIPTING_ON_UNLOAD_SCRIPT
		indigo_property_copy_values(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, property, false);
		AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, NULL);
		if (client == NULL || strcmp(client->name, CONFIG_READER)) {
			save_config(device);
		}
		return INDIGO_OK;
	} else {
		for (int i = 0; i < MAX_USER_SCRIPT_COUNT; i++) {
			indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(i);
			if (script_property && indigo_property_match_defined(script_property, property)) {
				indigo_item *requested_name = indigo_get_item(property, AGENT_SCRIPTING_SCRIPT_NAME_ITEM_NAME);
				if (requested_name && strcmp(indigo_get_text_item_value(requested_name), indigo_get_text_item_value(AGENT_SCRIPTING_SCRIPT_NAME_ITEM(i)))) {
					const char *name = indigo_get_text_item_value(requested_name);
					bool duplicate = false;
					for (int j = 0; j < MAX_USER_SCRIPT_COUNT; j++) {
						duplicate = duplicate || (j != i && AGENT_SCRIPTING_SCRIPT_PROPERTY(j) && !strcmp(name, indigo_get_text_item_value(AGENT_SCRIPTING_SCRIPT_NAME_ITEM(j))));
					}
					if (*name == 0 || duplicate) {
						script_property->state = INDIGO_ALERT_STATE;
						indigo_update_property(device, script_property, *name == 0 ? "Empty script name" : "Script %s already exists", name);
						return INDIGO_OK;
					}
				}
				indigo_property_copy_values(script_property, property, false);
				script_property->state = INDIGO_OK_STATE;
				char *name = indigo_get_text_item_value(script_property->items + 0);
				if (strcmp(script_property->label, name)) {
					indigo_delete_property(device, script_property, NULL);
					INDIGO_COPY_VALUE(script_property->label, name);
					for (int j = 0; j < AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->count; j++) {
						indigo_item *item = AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY->items + j;
						if (!strcmp(script_property->name, item->name)) {
							indigo_delete_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
							indigo_delete_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, NULL);
							indigo_delete_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, NULL);
							strcpy(item->label, script_property->label);
							strcpy(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY->items[j + 1].label, script_property->label);
							strcpy(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->items[j + 1].label, script_property->label);
							indigo_property_sort_items(AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, 0);
							indigo_property_sort_items(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, 1);
							indigo_property_sort_items(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, 1);
							indigo_define_property(device, AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY, NULL);
							indigo_define_property(device, AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY, NULL);
							indigo_define_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, NULL);
							break;
						}
					}
					indigo_define_property(device, script_property, NULL);
				} else {
					indigo_update_property(device, script_property, NULL);
				}
				save_config(device);
				return INDIGO_OK;
			}
		}
	}
  if (PRIVATE_DATA->ctx) {
    pthread_mutex_lock(&PRIVATE_DATA->mutex);
    duk_push_global_object(PRIVATE_DATA->ctx);
    if (duk_get_prop_string(PRIVATE_DATA->ctx, -1, "indigo_on_change_property")) {
      duk_push_string(PRIVATE_DATA->ctx, property->device);
      duk_push_string(PRIVATE_DATA->ctx, property->name);
      push_items(property, true);
      push_state(property->state);
      if (duk_pcall(PRIVATE_DATA->ctx, 4)) {
        INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_on_change_property() call failed (%s)", duk_safe_to_string(PRIVATE_DATA->ctx, -1));
      }
    }
    duk_pop_2(PRIVATE_DATA->ctx);
    pthread_mutex_unlock(&PRIVATE_DATA->mutex);
  }
	return indigo_device_change_property(device, client, property);
}

static indigo_result agent_enable_blob(indigo_device *device, indigo_client *client, indigo_property *property, indigo_enable_blob_mode mode) {
	assert(device != NULL);
	return INDIGO_OK;
}

static indigo_result agent_device_detach(indigo_device *device) {
	assert(device != NULL);
	indigo_cancel_pending_handler(device, on_load_finalizer);
	for (int i = 0; i < MAX_TIMER_COUNT; i++) {
		if (PRIVATE_DATA->timers[i]) {
			indigo_cancel_timer_sync(agent_device, PRIVATE_DATA->timers + i);
		}
	}
	if (PRIVATE_DATA->ctx) {
		bool result = true;
		AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->state = INDIGO_BUSY_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, "Executing on-unload scripts");
		for (int i = 1; i < AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->count; i++) {
			indigo_item *item = AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->items + i;
			if (item->sw.value) {
				int j = atoi(item->name + strlen(AGENT_SCRIPTING_SCRIPT_PROPERTY_NAME) - 2);
				indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(j);
				if (script_property) {
					result = execute_script(script_property) && result;
				}
			}
		}
		// The bindings queue their effects (messages, property definitions and updates, change requests) on the
		// device queue, and indigo_device_detach() drops pending tasks, so let them run before the queue goes away.
		indigo_queue_drain(DEVICE_CONTEXT->queue);
		AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY->state = result ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY, result ? NULL : "On-unload script execution failed");
		duk_destroy_heap(PRIVATE_DATA->ctx);
	}
	indigo_release_property(AGENT_SCRIPTING_ON_LOAD_SCRIPT_PROPERTY);
	indigo_release_property(AGENT_SCRIPTING_ON_UNLOAD_SCRIPT_PROPERTY);
	indigo_release_property(AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY);
	indigo_release_property(AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY);
	indigo_release_property(AGENT_SCRIPTING_DELETE_SCRIPT_PROPERTY);
	indigo_release_property(AGENT_SCRIPTING_EXECUTE_SCRIPT_PROPERTY);
	for (int i = 0; i < MAX_USER_SCRIPT_COUNT; i++) {
		indigo_property *script_property = AGENT_SCRIPTING_SCRIPT_PROPERTY(i);
		if (script_property) {
			indigo_release_property(script_property);
		}
	}
	for (int i = 0; i < MAX_CACHED_PROPERTY_COUNT; i++) {
		indigo_property *cached_property = PRIVATE_DATA->agent_cached_property[i];
		if (cached_property) {
			indigo_release_property(cached_property);
		}
	}
	pthread_mutex_destroy(&PRIVATE_DATA->mutex);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	indigo_result result = indigo_device_detach(device);
	while (PRIVATE_DATA->snapshots) {
		indigo_release_property(take_property_snapshot(PRIVATE_DATA->snapshots));
	}
	pthread_mutex_destroy(&PRIVATE_DATA->snapshot_mutex);
	return result;
}

// -------------------------------------------------------------------------------- INDIGO agent client implementation

static indigo_result agent_client_attach(indigo_client *client) {
	assert(client != NULL);
	indigo_property all_properties;
	memset(&all_properties, 0, sizeof(all_properties));
	indigo_enumerate_properties(client, &all_properties);
	return INDIGO_OK;
}

static indigo_result agent_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	pthread_mutex_lock(&PRIVATE_DATA->mutex);
	duk_push_global_object(PRIVATE_DATA->ctx);
	if (duk_get_prop_string(PRIVATE_DATA->ctx, -1, "indigo_on_define_property")) {
		duk_push_string(PRIVATE_DATA->ctx, property->device);
		duk_push_string(PRIVATE_DATA->ctx, property->name);
		duk_push_string(PRIVATE_DATA->ctx, property->label);
		push_items(property, false);
		push_item_descriptors(property);
		push_state(property->state);
		duk_push_string(PRIVATE_DATA->ctx, property->perm == INDIGO_RW_PERM ? "RW" : property->perm == INDIGO_RO_PERM ? "RO" : "WO");
		duk_push_string(PRIVATE_DATA->ctx, message ? message : "");
		if (duk_pcall(PRIVATE_DATA->ctx, 8)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_on_define_property() call failed (%s)", duk_safe_to_string(PRIVATE_DATA->ctx, -1));
		}
	}
	duk_pop_2(PRIVATE_DATA->ctx);
	pthread_mutex_unlock(&PRIVATE_DATA->mutex);
	return INDIGO_OK;
}

static indigo_result agent_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	pthread_mutex_lock(&PRIVATE_DATA->mutex);
	duk_push_global_object(PRIVATE_DATA->ctx);
	if (duk_get_prop_string(PRIVATE_DATA->ctx, -1, "indigo_on_update_property")) {
		duk_push_string(PRIVATE_DATA->ctx, property->device);
		duk_push_string(PRIVATE_DATA->ctx, property->name);
		push_items(property, false);
		push_state(property->state);
		duk_push_string(PRIVATE_DATA->ctx, message ? message : "");
		if (duk_pcall(PRIVATE_DATA->ctx, 5)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_on_update_property() call failed (%s)", duk_safe_to_string(PRIVATE_DATA->ctx, -1));
		}
	}
	duk_pop_2(PRIVATE_DATA->ctx);
	pthread_mutex_unlock(&PRIVATE_DATA->mutex);
	return INDIGO_OK;
}

static indigo_result agent_delete_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	pthread_mutex_lock(&PRIVATE_DATA->mutex);
	duk_push_global_object(PRIVATE_DATA->ctx);
	if (duk_get_prop_string(PRIVATE_DATA->ctx, -1, "indigo_on_delete_property")) {
		duk_push_string(PRIVATE_DATA->ctx, property->device);
		if (*property->name) {
			duk_push_string(PRIVATE_DATA->ctx, property->name);
		} else {
			duk_push_null(PRIVATE_DATA->ctx);
		}
		duk_push_string(PRIVATE_DATA->ctx, message ? message : "");
		if (duk_pcall(PRIVATE_DATA->ctx, 3)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_on_delete_property() call failed (%s)", duk_safe_to_string(PRIVATE_DATA->ctx, -1));
		}
	}
	duk_pop_2(PRIVATE_DATA->ctx);
	pthread_mutex_unlock(&PRIVATE_DATA->mutex);
	return INDIGO_OK;
}

static indigo_result agent_send_message(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	pthread_mutex_lock(&PRIVATE_DATA->mutex);
	duk_push_global_object(PRIVATE_DATA->ctx);
	if (duk_get_prop_string(PRIVATE_DATA->ctx, -1, "indigo_on_send_message")) {
		duk_push_string(PRIVATE_DATA->ctx, device->name);
		duk_push_string(PRIVATE_DATA->ctx, message ? message : "");
		if (duk_pcall(PRIVATE_DATA->ctx, 2)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "indigo_on_send_message() call failed (%s)", duk_safe_to_string(PRIVATE_DATA->ctx, -1));
		}
	}
	duk_pop_2(PRIVATE_DATA->ctx);
	pthread_mutex_unlock(&PRIVATE_DATA->mutex);
	return INDIGO_OK;
}

static indigo_result agent_client_detach(indigo_client *client) {
	return INDIGO_OK;
}

// -------------------------------------------------------------------------------- Initialization

indigo_result indigo_agent_scripting(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device agent_device_template = INDIGO_DEVICE_INITIALIZER(
		SCRIPTING_AGENT_NAME,
		agent_device_attach,
		agent_enumerate_properties,
		agent_change_property,
		agent_enable_blob,
		agent_device_detach
	);

	static indigo_client agent_client_template = {
		SCRIPTING_AGENT_NAME, false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL,
		agent_client_attach,
		agent_define_property,
		agent_update_property,
		agent_delete_property,
		agent_send_message,
		agent_client_detach
	};

	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

	SET_DRIVER_INFO(info, SCRIPTING_AGENT_NAME, __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch(action) {
		case INDIGO_DRIVER_INIT:
			last_action = action;
			private_data = indigo_safe_malloc(sizeof(scripting_agent_private_data));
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
			}
			if (agent_device != NULL) {
				indigo_detach_device(agent_device);
				free(agent_device);
				agent_device = NULL;
			}
			// on-unload change and enumeration requests still use the detached client while the device detaches
			if (agent_client != NULL) {
				free(agent_client);
				agent_client = NULL;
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
