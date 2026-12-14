// Copyright (c) 2017-2026 Rumen G. Bogdanovski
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
// 2.0 by Rumen G. Bogdanovski <rumenastro@gmail.com>

#include <string.h>
#include <signal.h>
#include <ctype.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <limits.h>
#include <errno.h>

#if !defined(INDIGO_WINDOWS)
#include <net/if.h>
#endif

#include <indigo/indigo_bus.h>
#include <indigo/indigo_client.h>
#include <indigo/indigo_names.h>
#include <indigo/indigo_uni_io.h>
#include <indigo/indigo_service_discovery.h>

#define INDIGO_DEFAULT_PORT 7624
#define TEXT_LEN_TO_PRINT 80
#define MAX_ITEMS 128

#define ANY_STATE -2

//#define DEBUG

static bool set_requested = false;
static bool set_script_requested = false;
static bool get_requested = false;
static bool list_state_requested = false;
static bool get_state_requested = false;
static bool print_verbose = false;
bool print_full_text = false; /* not static, the unit test resets it between its cases */
static bool save_blobs = false;
static bool discover_requested = false;
static bool wait_state_requested = false;
static int wait_for_state = -1; /* use INDIGO_*_STATE */
static volatile bool poll_wait_flag = true; /* polled every 100ms during waits */
static bool track_states = false;

typedef struct {
	int item_count;
	char device_name[INDIGO_NAME_SIZE];
	char property_name[INDIGO_NAME_SIZE];
	char item_name[MAX_ITEMS][INDIGO_NAME_SIZE];
	char value_string[MAX_ITEMS][INDIGO_VALUE_SIZE];
} property_change_request;

typedef struct {
	int item_count;
	char device_name[INDIGO_NAME_SIZE];
	char property_name[INDIGO_NAME_SIZE];
	char item_name[MAX_ITEMS][INDIGO_NAME_SIZE];
} property_get_request;

typedef struct {
	char device_name[INDIGO_NAME_SIZE];
	char property_name[INDIGO_NAME_SIZE];
} property_list_request;


static property_change_request change_request;
static property_list_request list_request;
static property_get_request get_request;

void stop_waiting_if_requested(indigo_property_state property_state) {
	if (wait_state_requested && (wait_for_state == ANY_STATE || property_state == wait_for_state)) {
		poll_wait_flag = false;
	}
}

int read_file(const char *file_name, char **file_data) {
	*file_data = NULL;
	indigo_uni_handle *handle = indigo_uni_open_file(file_name, INDIGO_LOG_TRACE);
	if (handle == NULL) {
		return -1;
	}
	long size = indigo_uni_seek(handle, 0, SEEK_END);
	if (size < 0 || size > INT_MAX || indigo_uni_seek(handle, 0, SEEK_SET) != 0) {
		indigo_uni_close(&handle);
		return -2;
	}
	*file_data = indigo_safe_malloc((size_t)size + 1);
	if (indigo_uni_read(handle, *file_data, size) != size) {
		indigo_safe_free(*file_data);
		*file_data = NULL;
		indigo_uni_close(&handle);
		return -2;
	}
	(*file_data)[size] = 0;
	indigo_uni_close(&handle);
	return (int)size;
}


void trim_ending_spaces(char * str) {
	int len = (int)strlen(str);
	while (len > 0 && isspace((unsigned char)str[len - 1])) {
		str[--len] = '\0';
	}
}


char* str_upper_case(char *str) {
	int i = 0;

	while (str[i]) {
		str[i] = toupper(str[i]);
		i++;
	}
	return str;
}


void trim_spaces(char * str) {
	/* trim ending */
	int len = (int)strlen(str);
	while (len > 0 && isspace((unsigned char)str[len - 1])) {
		str[--len] = '\0';
	}

	/* trim begining */
	int skip = 0;
	while (isspace((unsigned char)str[skip])) {
		skip++;
	}
	if (skip) {
		len = 0;
		while (str[len + skip] != '\0') {
			str[len] = str[len + skip];
			len++;
		}
		str[len] = '\0';
	}
}


int process_quotes(char *value) {
	char buf[INDIGO_VALUE_SIZE];
	char *ptr;

	if (!value) {
		// errno = EINVAL;
		return -1;
	}

	INDIGO_COPY_VALUE(buf, value);
	ptr = value;
	for (int i = 0; i < strlen(buf); i++) {
		if ((buf[i] == '\\') && (buf[i+1] == '\"')) {
			*ptr++ = '\"';
			i++;
		} else if (buf[i] != '\"') {
			*ptr++ = buf[i];
		}
	}
	*ptr = '\0';
	return 0;
}


static bool copy_field(char *destination, size_t capacity, const char *start, const char *end) {
	size_t length = end - start;
	if (length == 0 || length >= capacity || memchr(start, '\r', length) || memchr(start, '\n', length)) {
		return false;
	}
	memcpy(destination, start, length);
	destination[length] = '\0';
	return true;
}

int parse_list_property_string(const char *prop_string, property_list_request *plr) {
	plr->device_name[0] = '\0';
	plr->property_name[0] = '\0';
	if (prop_string == NULL || *prop_string == '\0') {
		return 0;
	}
	const char *separator = strchr(prop_string, '.');
	const char *end = prop_string + strlen(prop_string);
	if (!copy_field(plr->device_name, sizeof(plr->device_name), prop_string, separator ? separator : end)) {
		return -1;
	}
	if (separator == NULL) {
		return 1;
	}
	if (!copy_field(plr->property_name, sizeof(plr->property_name), separator + 1, end)) {
		return -1;
	}
	trim_spaces(plr->property_name);
	return plr->property_name[0] ? 2 : -1;
}

static const char *parse_property_prefix(const char *text, char *device, char *property) {
	if (text == NULL) {
		return NULL;
	}
	const char *first = strchr(text, '.');
	const char *second = first ? strchr(first + 1, '.') : NULL;
	if (second == NULL || !copy_field(device, INDIGO_NAME_SIZE, text, first) || !copy_field(property, INDIGO_NAME_SIZE, first + 1, second)) {
		return NULL;
	}
	return second + 1;
}

int parse_set_property_string(const char *prop_string, property_change_request *scr) {
	scr->item_count = 0;
	const char *cursor = parse_property_prefix(prop_string, scr->device_name, scr->property_name);
	if (cursor == NULL) {
		return -1;
	}
	while (*cursor) {
		if (scr->item_count >= MAX_ITEMS) {
			return -1;
		}
		const char *end = strchr(cursor, ';');
		if (end == NULL) {
			end = cursor + strlen(cursor);
		}
		const char *equals = memchr(cursor, '=', end - cursor);
		int index = scr->item_count;
		if (equals == NULL || !copy_field(scr->item_name[index], sizeof(scr->item_name[index]), cursor, equals)) {
			return -1;
		}
		// an empty value, "item=" or "item=\"\"", clears a text item
		if (equals + 1 == end) {
			scr->value_string[index][0] = '\0';
		} else if (!copy_field(scr->value_string[index], sizeof(scr->value_string[index]), equals + 1, end)) {
			return -1;
		}
		trim_spaces(scr->item_name[index]);
		trim_spaces(scr->value_string[index]);
		if (!scr->item_name[index][0]) {
			return -1;
		}
		process_quotes(scr->value_string[index]);
		scr->item_count++;
		if (*end == '\0' || end[1] == '\0') {
			return scr->item_count;
		}
		cursor = end + 1;
	}
	return -1;
}

int parse_get_property_string(const char *prop_string, property_get_request *sgr) {
	sgr->item_count = 0;
	const char *cursor = parse_property_prefix(prop_string, sgr->device_name, sgr->property_name);
	if (cursor == NULL) {
		return -1;
	}
	while (*cursor) {
		if (sgr->item_count >= MAX_ITEMS) {
			return -1;
		}
		const char *end = strchr(cursor, ';');
		if (end == NULL) {
			end = cursor + strlen(cursor);
		}
		char *item = sgr->item_name[sgr->item_count];
		if (!copy_field(item, sizeof(sgr->item_name[0]), cursor, end)) {
			return -1;
		}
		trim_spaces(item);
		if (!*item) {
			return -1;
		}
		sgr->item_count++;
		if (*end == '\0' || end[1] == '\0') {
			return sgr->item_count;
		}
		cursor = end + 1;
	}
	return -1;
}

static bool parse_remote_server(const char *text, char *hostname, size_t capacity, int *port) {
	const char *separator = strchr(text, ':');
	if (!copy_field(hostname, capacity, text, separator ? separator : text + strlen(text))) {
		return false;
	}
	if (separator) {
		char *end;
		errno = 0;
		long value = strtol(separator + 1, &end, 10);
		if (errno || end == separator + 1 || *end || value < 1 || value > 65535) {
			return false;
		}
		*port = (int)value;
	}
	return true;
}

static void save_blob(char *filename, char *data, size_t length) {
	indigo_uni_handle *handle = indigo_uni_create_file(filename, INDIGO_LOG_ERROR);
	if (handle != NULL) {
		indigo_uni_write(handle, data, length);
		indigo_uni_close(&handle);
	}
}


static const char *light_state_string(indigo_property_state state) {
	switch (state) {
	case INDIGO_IDLE_STATE:
		return "IDLE";
	case INDIGO_OK_STATE:
		return "OK";
	case INDIGO_BUSY_STATE:
		return "BUSY";
	case INDIGO_ALERT_STATE:
		return "ALERT";
	}
	return "UNKNOWN";
}

void print_property_list(indigo_property *property, const char *message) {
	indigo_item *item;
	int i;

	char state_str[20] = "";
	switch(property->state) {
	case INDIGO_IDLE_STATE:
		strcpy(state_str, "IDLE");
		break;
	case INDIGO_ALERT_STATE:
		strcpy(state_str, "ALERT");
		break;
	case INDIGO_OK_STATE:
		strcpy(state_str, "OK");
		break;
	case INDIGO_BUSY_STATE:
		strcpy(state_str, "BUSY");
		break;
	}

	if (print_verbose) {
		char perm_str[3] = "";
		switch(property->perm) {
		case INDIGO_RW_PERM:
			strcpy(perm_str, "RW");
			break;
		case INDIGO_RO_PERM:
			strcpy(perm_str, "RO");
			break;
		case INDIGO_WO_PERM:
			strcpy(perm_str, "WO");
			break;
		}

		char type_str[20] = "";
		switch(property->type) {
		case INDIGO_TEXT_VECTOR:
			strcpy(type_str, "TEXT_VECTOR");
			break;
		case INDIGO_NUMBER_VECTOR:
			strcpy(type_str, "NUMBER_VECTOR");
			break;
		case INDIGO_SWITCH_VECTOR:
			strcpy(type_str, "SWITCH_VECTOR");
			break;
		case INDIGO_LIGHT_VECTOR:
			strcpy(type_str, "LIGHT_VECTOR");
			break;
		case INDIGO_BLOB_VECTOR:
			strcpy(type_str, "BLOB_VECTOR");
			break;
		}

		printf("Name : %s.%s (%s, %s)\nState: %s\nGroup: %s\nLabel: %s\n", property->device, property->name, perm_str, type_str, state_str, property->group, property->label);
		if (message) {
			printf("Message:\"%s\"\n", message);
		}
		printf("Items:\n");
	}

	for (i = 0; i < property->count; i++) {
		item = &(property->items[i]);
		if (!print_verbose && track_states) {
			printf("[%s]\t", state_str);
		}
		switch (property->type) {
		case INDIGO_TEXT_VECTOR:
			if (print_full_text) {
				printf("%s.%s.%s = \"%s\"", property->device, property->name, item->name, indigo_get_text_item_value(item));
			} else if (item->text.length > TEXT_LEN_TO_PRINT) {
				printf("%s.%s.%s = \"%.*s\" + %ld characters", property->device, property->name, item->name, TEXT_LEN_TO_PRINT, item->text.value, item->text.length - TEXT_LEN_TO_PRINT - 1);
			} else {
				printf("%s.%s.%s = \"%s\"", property->device, property->name, item->name, item->text.value);
			}
			break;
		case INDIGO_NUMBER_VECTOR:
			if (print_verbose) {
				printf("%s.%s.%s = %f [%f, %f]", property->device, property->name, item->name, item->number.value, item->number.min, item->number.max);
			} else {
				printf("%s.%s.%s = %g", property->device, property->name, item->name, item->number.value);
			}
			break;
		case INDIGO_SWITCH_VECTOR:
			printf("%s.%s.%s = %s", property->device, property->name, item->name, item->sw.value ? "ON" : "OFF");
			break;
		case INDIGO_LIGHT_VECTOR:
			printf("%s.%s.%s = %s", property->device, property->name, item->name, print_verbose ? light_state_string(item->light.value) : (item->light.value ? "ON" : "OFF"));
			break;
		case INDIGO_BLOB_VECTOR:
			if ((save_blobs) && (!indigo_use_blob_urls) && (item->blob.size > 0) && (property->state == INDIGO_OK_STATE)) {
				char filename[PATH_MAX];
				snprintf(filename, PATH_MAX, "%s.%s.%s%s", property->device, property->name, item->name, item->blob.format);
				printf("%s.%s.%s = <BLOB => %s>", property->device, property->name, item->name, filename);
				save_blob(filename, item->blob.value, item->blob.size);
			} else if ((save_blobs) && (indigo_use_blob_urls) && (item->blob.url[0] != '\0') && (property->state == INDIGO_OK_STATE)) {
				char filename[PATH_MAX];
				snprintf(filename, PATH_MAX, "%s.%s.%s%s", property->device, property->name, item->name, item->blob.format);
				printf("%s.%s.%s = <%s => %s>", property->device, property->name, item->name, item->blob.url, filename);
				if (indigo_populate_http_blob_item(item)) {
					save_blob(filename, item->blob.value, item->blob.size);
					free(item->blob.value);
					item->blob.value = NULL;
				} else {
					INDIGO_ERROR(indigo_error("Can not retrieve data from %s", item->blob.url));
				}
			} else if ((!save_blobs) && (indigo_use_blob_urls) && (item->blob.url[0] != '\0') && (property->state == INDIGO_OK_STATE)) {
				printf("%s.%s.%s = <%s>", property->device, property->name, item->name, item->blob.url);
			} else if ((!save_blobs) && (!indigo_use_blob_urls) && (item->blob.size > 0) && (property->state == INDIGO_OK_STATE)) {
				printf("%s.%s.%s = <BLOB NOT SHOWN>", property->device, property->name, item->name);
			} else {
				// printf("save_blobs = %d, indigo_use_blob_urls = %d, item->blob.size = %d, item->blob.value = %p, property->state = %d\n", save_blobs, indigo_use_blob_urls, item->blob.size, item->blob.value, property->state);
				printf("%s.%s.%s = <NO BLOB DATA>", property->device, property->name, item->name);
			}
			break;
		}
		if (print_verbose && item->label[0] != '\0') {
			printf("  # %s", item->label);
		}
		printf("\n");
	}
	if (print_verbose) printf("\n");
}


static void print_property_list_filtered(indigo_property *property, const char *message, const property_list_request *filter) {
	if ((filter == NULL) || ((filter->device_name[0] == '\0') && (filter->property_name[0] == '\0'))) {
		/* list all properties */
		print_property_list(property, message);
	} else if (filter->property_name[0] == '\0') {
		/* list all poperties of the device */
		if (!strncmp(filter->device_name, property->device, INDIGO_NAME_SIZE)) {
			print_property_list(property, message);
		}
	} else {
		/* list all poperties that match device and property name */
		if ((!strncmp(filter->device_name, property->device, INDIGO_NAME_SIZE)) &&
		   (!strncmp(filter->property_name, property->name, INDIGO_NAME_SIZE))) {
			print_property_list(property, message);
			stop_waiting_if_requested(property->state);
		}
	}
}


void print_property_get_filtered(indigo_property *property, const char *message, const property_get_request *filter) {
	indigo_item *item;
	char value_string[MAX_ITEMS][PATH_MAX] = {0};
	/* with -f a text value is printed in whole from the item, it may be longer than value_string */
	const char *text_value[MAX_ITEMS] = { NULL };
	char filename[PATH_MAX+15];
	int i, r, items_found = 0;

	if (filter == NULL) return;

	if ((strncmp(filter->device_name, property->device, INDIGO_NAME_SIZE)) ||
	   (strncmp(filter->property_name, property->name, INDIGO_NAME_SIZE)))
		return;

	for (r = 0; r < filter->item_count; r++) {
		for (i = 0; i < property->count; i++) {
			item = &(property->items[i]);
			if (strcmp(item->name, filter->item_name[r])) continue;

			switch (property->type) {
			case INDIGO_TEXT_VECTOR:
				if (print_full_text) {
					text_value[items_found] = indigo_get_text_item_value(item);
				} else if (item->text.length > TEXT_LEN_TO_PRINT) {
					sprintf(value_string[items_found], "%.*s + %ld characters\n", TEXT_LEN_TO_PRINT, item->text.value, item->text.length - TEXT_LEN_TO_PRINT - 1);
				} else {
					sprintf(value_string[items_found], "%s", item->text.value);
				}
				break;
			case INDIGO_NUMBER_VECTOR:
				if (print_verbose) {
					sprintf(value_string[items_found], "%f [%f, %f]", item->number.value, item->number.min, item->number.max);
				} else {
					sprintf(value_string[items_found], "%g", item->number.value);
				}
				break;
			case INDIGO_SWITCH_VECTOR:
				sprintf(value_string[items_found], item->sw.value ? "ON" : "OFF");
				break;
			case INDIGO_LIGHT_VECTOR:
				if (print_verbose) {
					sprintf(value_string[items_found], "%s", light_state_string(item->light.value));
				} else if (item->light.value) {
					sprintf(value_string[items_found], "ON");
				} else {
					sprintf(value_string[items_found], "OFF");
				}
				break;
			case INDIGO_BLOB_VECTOR:
				if ((save_blobs) && (!indigo_use_blob_urls) && (item->blob.size > 0) && (property->state == INDIGO_OK_STATE)) {
					snprintf(filename, PATH_MAX, "%s.%s.%s%s", property->device, property->name, item->name, item->blob.format);
					sprintf(value_string[items_found], "file://%s/%s", indigo_uni_getcwd(), filename);
					save_blob(filename, item->blob.value, item->blob.size);
				} else if ((save_blobs) && (indigo_use_blob_urls) && (item->blob.url[0] != '\0') && (property->state == INDIGO_OK_STATE)) {
					if (indigo_populate_http_blob_item(item)) {
						snprintf(filename, PATH_MAX, "%s.%s.%s%s", property->device, property->name, item->name, item->blob.format);
						sprintf(value_string[items_found], "file://%s/%s", indigo_uni_getcwd(), filename);
						save_blob(filename, item->blob.value, item->blob.size);
						free(item->blob.value);
						item->blob.value = NULL;
					} else {
						INDIGO_ERROR(indigo_error("Can not retrieve data from %s", item->blob.url));
					}
				} else if ((!save_blobs) && (indigo_use_blob_urls) && (item->blob.url[0] != '\0') && (property->state == INDIGO_OK_STATE)) {
					sprintf(value_string[items_found], "%s", item->blob.url);
				} else if ((!save_blobs) && (!indigo_use_blob_urls) && (item->blob.size > 0) && (property->state == INDIGO_OK_STATE)) {
					sprintf(value_string[items_found], "<BLOB NOT SHOWN>");
				} else {
					// printf("2 save_blobs = %d, indigo_use_blob_urls = %d, item->blob.size = %d, item->blob.value = %p, property->state = %d\n", save_blobs, indigo_use_blob_urls, item->blob.size, item->blob.value, property->state);
					sprintf(value_string[items_found], "<NO BLOB DATA>");
				}
				break;
			}
			items_found++;
		}
	}
	if (items_found != filter->item_count) return;

	for (i = 0; i < items_found; i++) {
		printf("%s\n", text_value[i] ? text_value[i] : value_string[i]);
	}
	stop_waiting_if_requested(property->state);
}


void print_property_list_state(indigo_property *property, const char *message) {
	if (print_verbose) {
		char perm_str[3] = "";
		switch(property->perm) {
		case INDIGO_RW_PERM:
			strcpy(perm_str, "RW");
			break;
		case INDIGO_RO_PERM:
			strcpy(perm_str, "RO");
			break;
		case INDIGO_WO_PERM:
			strcpy(perm_str, "WO");
			break;
		}

		char type_str[20] = "";
		switch(property->type) {
		case INDIGO_TEXT_VECTOR:
			strcpy(type_str, "TEXT_VECTOR");
			break;
		case INDIGO_NUMBER_VECTOR:
			strcpy(type_str, "NUMBER_VECTOR");
			break;
		case INDIGO_SWITCH_VECTOR:
			strcpy(type_str, "SWITCH_VECTOR");
			break;
		case INDIGO_LIGHT_VECTOR:
			strcpy(type_str, "LIGHT_VECTOR");
			break;
		case INDIGO_BLOB_VECTOR:
			strcpy(type_str, "BLOB_VECTOR");
			break;
		}

		printf("Name : %s.%s (%s, %s)\nGroup: %s\nLabel: %s\n", property->device, property->name, perm_str, type_str, property->group, property->label);
		if (message) {
			printf("Message:\"%s\"\n", message);
		}
	}

	char state_str[20] = "";
	switch(property->state) {
	case INDIGO_IDLE_STATE:
		strcpy(state_str, "IDLE");
		break;
	case INDIGO_ALERT_STATE:
		strcpy(state_str, "ALERT");
		break;
	case INDIGO_OK_STATE:
		strcpy(state_str, "OK");
		break;
	case INDIGO_BUSY_STATE:
		strcpy(state_str, "BUSY");
		break;
	}

	printf("%s.%s = %s\n", property->device, property->name, state_str);

	if (print_verbose) printf("\n");
}


static void print_property_list_state_filtered(indigo_property *property, const char *message, const property_list_request *filter) {
	if ((filter == NULL) || ((filter->device_name[0] == '\0') && (filter->property_name[0] == '\0'))) {
		/* list all properties */
		print_property_list_state(property, message);
	} else if (filter->property_name[0] == '\0') {
		/* list all poperties of the device */
		if (!strncmp(filter->device_name, property->device, INDIGO_NAME_SIZE)) {
			print_property_list_state(property, message);
		}
	} else {
		/* list all poperties that match device and property name */
		if ((!strncmp(filter->device_name, property->device, INDIGO_NAME_SIZE)) &&
		   (!strncmp(filter->property_name, property->name, INDIGO_NAME_SIZE))) {
			print_property_list_state(property, message);
			stop_waiting_if_requested(property->state);
		}
	}
}


void print_property_get_state(indigo_property *property, const char *message) {
	char state_str[20] = "";
	switch(property->state) {
	case INDIGO_IDLE_STATE:
		strcpy(state_str, "IDLE");
		break;
	case INDIGO_ALERT_STATE:
		strcpy(state_str, "ALERT");
		break;
	case INDIGO_OK_STATE:
		strcpy(state_str, "OK");
		break;
	case INDIGO_BUSY_STATE:
		strcpy(state_str, "BUSY");
		break;
	}

	printf("%s\n", state_str);
}


static void print_property_get_state_filtered(indigo_property *property, const char *message, const property_list_request *filter) {
	if (filter != NULL) {
		/* list all poperties that match device and property name */
		if ((!strncmp(filter->device_name, property->device, INDIGO_NAME_SIZE)) &&
		   (!strncmp(filter->property_name, property->name, INDIGO_NAME_SIZE))) {
			print_property_get_state(property, message);
			stop_waiting_if_requested(property->state);
		}
	}
}


static indigo_result client_attach(indigo_client *client) {
	return INDIGO_OK;
}


static indigo_result client_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message);

static indigo_result client_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	indigo_item *item;
	int i;
	int r;
	static bool called = false;
	static bool change_sent = false;

	if (!called && print_verbose && !(get_requested || get_state_requested)) {
		printf("Protocol version = %x.%x\n\n", property->version >> 8, property->version & 0xff);
		called = true;
	}

	if ((property->type == INDIGO_BLOB_VECTOR) && (save_blobs || indigo_use_blob_urls)) {
		indigo_enable_blob(client, property, indigo_use_blob_urls ? INDIGO_ENABLE_BLOB_URL : INDIGO_ENABLE_BLOB_ALSO);
	}

	if (set_requested) {
		if (!strcmp(property->device, change_request.device_name) && !strcmp(property->name, change_request.property_name)) {
			/* A driver may delete and define the property again while it handles the change, e.g. on a refresh
			   of DEVICE_PORTS, so the change is sent on the first definition only and a later one is an update. */
			if (change_sent) {
				return client_update_property(client, device, property, message);
			}
			change_sent = true;
			static char *items[MAX_ITEMS] = {NULL};
			static char *txt_values[MAX_ITEMS] = {NULL};
			static bool bool_values[MAX_ITEMS] = {false};
			double dbl_values[MAX_ITEMS];

			for (i = 0; i< change_request.item_count; i++) {
				items[i] = (char *)malloc(INDIGO_NAME_SIZE);
				INDIGO_COPY_NAME(items[i], change_request.item_name[i]);
			}

			switch (property->type) {
			case INDIGO_TEXT_VECTOR:
				if (set_script_requested) {
					bool name_provided = false;
					bool file_provided = false;
					for (i = 0; i < change_request.item_count; i++) {
						if (!strcmp(AGENT_SCRIPTING_SCRIPT_ITEM_NAME, change_request.item_name[i]) || !strcmp(AGENT_SCHEDULER_ADD_TASK_TASK_ITEM_NAME, change_request.item_name[i])) {
							if (!change_request.value_string[i][0]) {
								fprintf(stderr, "Item '%s' needs a file name\n", change_request.item_name[i]);
								exit(1);
							}
							int res = read_file(change_request.value_string[i], &txt_values[i]);
							if (res < 0) {
								fprintf(stderr, "Can't read '%s' file\n", change_request.value_string[i]);
								exit(1);
							}
							file_provided = true;
						} else {
							if (!strcmp(AGENT_SCRIPTING_SCRIPT_NAME_ITEM_NAME, change_request.item_name[i])) {
								name_provided = true;
							}
							txt_values[i] = (char *)malloc(INDIGO_VALUE_SIZE);
							INDIGO_COPY_VALUE(txt_values[i], change_request.value_string[i]);
							txt_values[i][INDIGO_VALUE_SIZE-1] = 0;
						}
					}
					if ((!name_provided || !file_provided) && !strcmp(AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY_NAME, property->name)) {
						fprintf(stderr, "Property %s requires both %s and %s items to be set\n", AGENT_SCRIPTING_ADD_SCRIPT_PROPERTY_NAME, AGENT_SCRIPTING_SCRIPT_ITEM_NAME, AGENT_SCRIPTING_SCRIPT_NAME_ITEM_NAME);
						exit(1);
					}
				} else {
					for (i = 0; i < change_request.item_count; i++) {
						txt_values[i] = (char *)malloc(INDIGO_VALUE_SIZE);
						INDIGO_COPY_VALUE(txt_values[i], change_request.value_string[i]);
						txt_values[i][INDIGO_VALUE_SIZE-1] = 0;
					}
				}

				indigo_change_text_property(client, property->device, property->name, change_request.item_count, (const char **)items, (const char **)txt_values);

				for (i = 0; i< change_request.item_count; i++) {
					free(txt_values[i]);
				}
				break;
			case INDIGO_NUMBER_VECTOR:
				for (i = 0; i< change_request.item_count; i++) {
					if (!change_request.value_string[i][0]) {
						fprintf(stderr, "Item '%s' of a number property needs a value\n", change_request.item_name[i]);
						exit(1);
					}
					dbl_values[i] = strtod(change_request.value_string[i], NULL);
				}
				indigo_change_number_property(client, property->device, property->name, change_request.item_count, (const char **)items, (const double *)dbl_values);
				break;
			case INDIGO_SWITCH_VECTOR:
				for (i = 0; i< change_request.item_count; i++) {
					if (!change_request.value_string[i][0]) {
						fprintf(stderr, "Item '%s' of a switch property needs ON or OFF\n", change_request.item_name[i]);
						exit(1);
					}
					if (!strcmp("ON", str_upper_case(change_request.value_string[i]))) {
						bool_values[i] = true;
					} else if (!strcmp("OFF", str_upper_case(change_request.value_string[i]))) {
						bool_values[i] = false;
					} else {
						/* should indicate error */
					}
				}
				indigo_change_switch_property(client, property->device, property->name, change_request.item_count, (const char **)items, (const bool *)bool_values);
				break;
			case INDIGO_LIGHT_VECTOR:
				for (i = 0; i < property->count; i++) {
					item = &(property->items[i]);
					printf("%s.%s.%s = %d\n", property->device, property->name, item->name, item->light.value);
				}
				break;
			case INDIGO_BLOB_VECTOR:
				if (property->perm == INDIGO_WO_PERM) {
					for (r = 0; r < change_request.item_count; r++) {
						for (i = 0; i < property->count; i++) {
							item = &(property->items[i]);
							if (strcmp(item->name, change_request.item_name[r])) continue;
							int size = read_file(change_request.value_string[r], (char**)&item->blob.value);
							if (size < 0) {
								fprintf(stderr, "Can't read '%s' file\n", change_request.value_string[r]);
								exit(1);
							} else {
								item->blob.size = size;
							}
							if (INDIGO_OK == indigo_change_blob_property_1(client, property->device, property->name, item->name, item->blob.value, item->blob.size, "", item->blob.url)) {
								printf("%s.%s.%s = <%s => %s>\n", property->device, property->name, item->name, change_request.value_string[r], item->blob.url);
							} else {
								fprintf(stderr, "Can't upload %s to %s\n", change_request.value_string[r], item->blob.url);
								free(item->blob.value);
								exit(1);
							}
							free(item->blob.value);
						}
					}
				} else {
					for (i = 0; i < property->count; i++) {
						item = &(property->items[i]);
						printf("%s.%s.%s = <BLOB NOT SHOWN>\n", property->device, property->name, item->name);
					}
				}
				break;
			}
#ifdef DEBUG
			printf("MATCHED:\n");
			for (i = 0; i< change_request.item_count; i++) {
				printf("%s.%s.%s = %s\n", change_request.device_name, change_request.property_name, change_request.item_name[i], change_request.value_string[i]);
			}
#endif
			for (i = 0; i< change_request.item_count; i++) {
				free(items[i]);
			}
		}
		return INDIGO_OK;
	} else if (list_state_requested) {
		print_property_list_state_filtered(property, message, &list_request);
	} else if (get_requested) {
		print_property_get_filtered(property, message, &get_request);
	} else if (get_state_requested) {
		print_property_get_state_filtered(property, message, &list_request);
	} else {
		print_property_list_filtered(property, message, &list_request);
	}
	return INDIGO_OK;
}


static indigo_result client_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	/* If waiting for specific state after a set, exit as soon as the target state is observed */
	if (poll_wait_flag == false) {
		return INDIGO_OK;
	}
	if (wait_state_requested) {
		if (!strcmp(property->device, change_request.device_name) && !strcmp(property->name, change_request.property_name)) {
			if (wait_for_state == ANY_STATE || property->state == wait_for_state) {
				print_property_list(property, message);
				poll_wait_flag = false;
				return INDIGO_OK;
			}
		}
	}

	if (set_requested) {
		print_property_list(property, message);
	} else if (get_requested) {
		print_property_get_filtered(property, message, &get_request);
	} else if (list_state_requested) {
		print_property_list_state_filtered(property, message, &list_request);
	} else if (get_state_requested) {
		print_property_get_state_filtered(property, message, &list_request);
	} else {
		print_property_list_filtered(property, message, &list_request);
	}
	return INDIGO_OK;
}


static indigo_result client_send_message(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (set_requested && message != NULL && property != NULL && !strcmp(property->device, change_request.device_name)) {
		printf("%s: %s\n", property->device, message);
	}
	return INDIGO_OK;
}

static indigo_result client_detach(indigo_client *client) {
	exit(0);
	return INDIGO_OK;
}


static indigo_client client = {
	"indigo_prop_tool", false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL,
	client_attach,
	client_define_property,
	client_update_property,
	NULL,
	client_send_message,
	client_detach
};

void resolve_callback(const char *name, uint32_t interface_index, const char *host, int port) {
	if (host == NULL) {
		return;
	}
	if (print_verbose) {
#if !defined(INDIGO_WINDOWS)
		char ifname[255] = {0};
		if_indextoname(interface_index, ifname);
		printf("%s: %s -> %s:%u \n", ifname, name, host, port);
#else
		printf("%d: %s -> %s:%u \n", interface_index, name, host, port);
#endif
	} else {
		printf("%s -> %s:%u \n", name, host, port);
	}
}

void discover_callback(indigo_service_discovery_event event, const char *service_name, uint32_t interface_index) {
	if (event == INDIGO_SERVICE_ADDED && print_verbose) {
		indigo_resolve_service(service_name, interface_index, resolve_callback);
	} else if (event == INDIGO_SERVICE_ADDED_GROUPED && !print_verbose) {
		indigo_resolve_service(service_name, interface_index, resolve_callback);
	}
}

static void print_help(const char *name) {
	printf("INDIGO property manipulation tool v.%d.%d-%s built on %s %s.\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD, __DATE__, __TIME__);
	printf("usage: %s [options] device.property.item=value[;item=value;..]\n", name);
	printf("       %s set [options] device.property.item=value[;item=value;..]\n", name);
	printf("       %s set_script [options] agent.property.SCRIPT=filename[;NAME=filename]\n", name);
	printf("       %s set_script [options] agent.property.TASK=filename\n", name);
	printf("       %s get [options] device.property.item[;item;..]\n", name);
	printf("       %s get_state [options] device.property\n", name);
	printf("       %s list [options] [device[.property]]\n", name);
	printf("       %s list_state [options] [device[.property]]\n", name);
	printf("       %s discover [options]\n", name);
	printf("set write-only BLOBs:\n");
	printf("       %s set [options] device.property.item=filename[;NAME=filename]\n", name);
	printf("options:\n"
	       "       -h  | --help\n"
	       "       -b  | --save-blobs\n"
	       "       -l  | --use_legacy_blobs\n"
	       "       -e  | --extended-info               print property details, item labels (\"  # label\")\n"
	       "                                           and light states (IDLE, OK, BUSY, ALERT)\n"
	       "       -f  | --full-text                   print text values in whole, line breaks included\n"
	       "                                           (default: the first 80 characters and \"+ N characters\")\n"
	       "       -v  | --enable-info\n"
	       "       -vv | --enable-debug\n"
	       "       -vvv| --enable-trace\n"
	       "       -r  | --remote-server host[:port]   (default: localhost)\n"
	       "       -p  | --port port                   (default: 7624)\n"
	       "       -T  | --token token\n"
	       "       -t  | --time-to-wait seconds        (default: 2)\n"
	       "       -w  | --wait OK|BUSY|ALERT|IDLE|ANY wait for property state (ANY=any update)\n"
	       "       -s  | --track-states                print property state as string\n"
	       "notes:\n"
	       "       an empty value, item= or item=\"\", clears a text item; number and switch items need a value\n"
	);
}

bool is_connected = false;

int main(int argc, const char * argv[]) {
	indigo_main_argc = argc;
	indigo_main_argv = argv;
	indigo_use_host_suffix = false;
	indigo_use_blob_urls = true;
	indigo_autoenumerate = false;
	
	if (argc < 2) {
		print_help(argv[0]);
		return 0;
	}

	double time_to_wait = 2;
	int port = INDIGO_DEFAULT_PORT;
	char hostname[255] = "localhost";
	char const *prop_string = NULL;
	indigo_property enumeration_request = { 0 };

	set_requested = true;
	int arg_base = 1;
	if(!strcmp(argv[1], "set")) {
		set_requested = true;
		arg_base = 2;
	} else if (!strcmp(argv[1], "list")) {
		set_requested = false;
		arg_base = 2;
	} else if (!strcmp(argv[1], "get")) {
		set_requested = false;
		get_requested = true;
		arg_base = 2;
	} else if (!strcmp(argv[1], "list_state")) {
		set_requested = false;
		list_state_requested = true;
		arg_base = 2;
	} else if (!strcmp(argv[1], "get_state")) {
		set_requested = false;
		get_state_requested = true;
		arg_base = 2;
	} else if (!strcmp(argv[1], "set_script")) {
		set_requested = true;
		set_script_requested = true;
		arg_base = 2;
	} else if (!strcmp(argv[1], "discover")) {
		set_requested = false;
		discover_requested = true;
		arg_base = 2;
	}

	for (int i = arg_base; i < argc; i++) {
		if (!strcmp(argv[i], "-e") || !strcmp(argv[i], "--extended-info")) {
			print_verbose = true;
		} else if (!strcmp(argv[i], "-f") || !strcmp(argv[i], "--full-text")) {
			print_full_text = true;
		} else if (!strcmp(argv[i], "-b") || !strcmp(argv[i], "--save-blobs")) {
			if (list_state_requested) {
				fprintf(stderr, "Blobs can not be saved with 'state' command\n");
				return 1;
			}
			save_blobs = true;
		} else if (!strcmp(argv[i], "-l") || !strcmp(argv[i], "--use_legacy-blobs")) {
			indigo_use_blob_urls = false;
		} else if (!strcmp(argv[i], "-r") || !strcmp(argv[i], "--remote-server")) {
			if (argc > i+1) {
				i++;
				if (!parse_remote_server(argv[i], hostname, sizeof(hostname), &port)) {
					fprintf(stderr, "Invalid remote server\n");
					return 1;
				}
			} else {
				fprintf(stderr, "No hostname specified\n");
				return 1;
			}
		} else if (!strcmp(argv[i], "-p") || !strcmp(argv[i], "--port")) {
			if (argc > i+1) {
				i++;
				port = atoi(argv[i]);
			} else {
				fprintf(stderr, "No port specified\n");
				return 1;
			}
		} else if (!strcmp(argv[i], "-T") || !strcmp(argv[i], "--token")) {
			if (argc > i+1) {
				i++;
				indigo_set_master_token(indigo_string_to_token(argv[i]));
			} else {
				fprintf(stderr, "No token specified\n");
				return 1;
			}
		} else if (!strcmp(argv[i], "-t") || !strcmp(argv[i], "--time-to-wait")) {
			if (argc > i+1) {
				i++;
				time_to_wait = atof(argv[i]);
			} else {
				fprintf(stderr, "No time to wait specified\n");
				return 1;
			}
		} else if (!strcmp(argv[i], "-w") || !strcmp(argv[i], "--wait")) {
			if (argc > i+1) {
				i++;
				if (!strcmp(argv[i], "OK")) {
					wait_for_state = INDIGO_OK_STATE;
				} else if (!strcmp(argv[i], "BUSY")) {
					wait_for_state = INDIGO_BUSY_STATE;
				} else if (!strcmp(argv[i], "ALERT")) {
					wait_for_state = INDIGO_ALERT_STATE;
				} else if (!strcmp(argv[i], "IDLE")) {
					wait_for_state = INDIGO_IDLE_STATE;
				} else if (!strcasecmp(argv[i], "ANY")) {
					wait_for_state = ANY_STATE;
				} else {
					fprintf(stderr, "Invalid wait state specified: %s\n", argv[i]);
					return 1;
				}
			} else {
				fprintf(stderr, "No wait state specified\n");
				return 1;
			}
			poll_wait_flag = true;
			wait_state_requested = true;
		} else if (!strcmp(argv[i], "-s") || !strcmp(argv[i], "--track-states")) {
			track_states = true;
		} else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
			print_help(argv[0]);
			return 0;
		} else if (argv[i][0] == '-') {
			/* skip unknown options */
		} else {
			prop_string = argv[i];
		}
	}

	if (port <= 0) {
		fprintf(stderr, "Invalied port specified\n");
		return 1;
	}

	if (time_to_wait < 0) {
		fprintf(stderr, "Invalid time to wait specified\n");
		return 1;
	}

	if (set_requested) {
		if (parse_set_property_string(prop_string, &change_request) < 0) {
			fprintf(stderr, "Invalid property string format\n");
			return 1;
		}
		#ifdef DEBUG
		for (int i = 0; i< change_request.item_count; i++) {
			printf("PARSED: %s.%s.%s = %s\n", change_request.device_name, change_request.property_name, change_request.item_name[i],  change_request.value_string[i]);
		}
		#endif
		strcpy(enumeration_request.device, change_request.device_name);
		strcpy(enumeration_request.name, change_request.property_name);
	} else if (get_requested) {
		if (parse_get_property_string(prop_string, &get_request) < 0) {
			fprintf(stderr, "Invalid property string format\n");
			return 1;
		}
		#ifdef DEBUG
		for (int i = 0; i< get_request.item_count; i++) {
			printf("PARSED: %s.%s.%s\n", get_request.device_name, get_request.property_name, get_request.item_name[i]);
		}
		#endif
		strcpy(enumeration_request.device, get_request.device_name);
		strcpy(enumeration_request.name, get_request.property_name);
	} else if (list_state_requested) {
		if (parse_list_property_string(prop_string, &list_request) < 0) {
			fprintf(stderr, "Invalid property string format\n");
			return 1;
		}
		#ifdef DEBUG
		printf("PARSED: %s * %s\n", list_request.device_name, list_request.property_name);
		#endif
		strcpy(enumeration_request.device, list_request.device_name);
		strcpy(enumeration_request.name, list_request.property_name);
	} else if (get_state_requested) {
		/* Device and property is needed so != 2 */
		if (parse_list_property_string(prop_string, &list_request) != 2) {
			fprintf(stderr, "Invalid property string format\n");
			return 1;
		}
		#ifdef DEBUG
		printf("PARSED: %s * %s\n", list_request.device_name, list_request.property_name);
		#endif
		strcpy(enumeration_request.device, list_request.device_name);
		strcpy(enumeration_request.name, list_request.property_name);
	} else if (discover_requested) {
		indigo_start();
		indigo_start_service_browser(discover_callback);
		indigo_sleep(time_to_wait);
		indigo_stop_service_browser();
		indigo_stop();
		return 0;
	} else {
		if (parse_list_property_string(prop_string, &list_request) < 0) {
			fprintf(stderr, "Invalid property string format\n");
			return 1;
		}
		#ifdef DEBUG
		printf("PARSED: %s * %s\n", list_request.device_name, list_request.property_name);
		#endif
		strcpy(enumeration_request.device, list_request.device_name);
		strcpy(enumeration_request.name, list_request.property_name);
	}

	indigo_start();
	indigo_attach_client(&client);
	indigo_server_entry *server;
	indigo_connect_server(hostname, hostname, port, &server, &is_connected);
	int wait_connection = 1000;
	char error_message[INDIGO_VALUE_SIZE] = {0};
	while (wait_connection--) {
		if (is_connected) {
			break;
		} else {
			indigo_usleep(10000);
		}
	}
	if (is_connected) {
		indigo_enumerate_properties(&client, &enumeration_request);
		while (time_to_wait > 0.0) {
			indigo_sleep(0.05); /* 50 ms */
			if (!poll_wait_flag) break;
			time_to_wait -= 0.05;
		}
	} else {
		fprintf(stderr, "Connection failed: %s\n", error_message);
	}
	indigo_disconnect_server(server);
	indigo_detach_client(&client);
	indigo_stop();
	return 0;
}
