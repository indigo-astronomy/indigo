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
// 3.0 MCP protocol agent
// 3.0.0.8 property revisions, waiting, message log, image previews, access control and compact discovery

#include <assert.h>
#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <jpeglib.h>

#include <indigo/indigo_base64.h>
#include <indigo/indigo_ccd_driver.h>
#include <indigo/indigo_driver.h>
#include <indigo/indigo_raw_utils.h>
#include <indigo/indigo_server_tcp.h>
#include <indigo/indigo_timer.h>

#define JSMN_STATIC
#include <externals/jsmn/jsmn.h>

#include "indigo_agent_mcp.h"

#define DRIVER_NAME "indigo_agent_mcp"
#define DRIVER_VERSION 0x03000008
#define MCP_AGENT_VERSION "3.0.0.8"
#define MCP_VERSION "2025-11-25"
#define MCP_BODY_LIMIT (64 * 1024)
#define MCP_TOKEN_LIMIT 256
#define MCP_DEPTH_LIMIT 16
#define MCP_REQUEST_LIMIT 8
#ifndef MCP_PROGRESS_TIMEOUT
#define MCP_PROGRESS_TIMEOUT 5.0
#endif
#ifndef MCP_TOTAL_TIMEOUT
#define MCP_TOTAL_TIMEOUT 15.0
#endif
#define MCP_WAIT_LIMIT 4
#define MCP_WAIT_DEFAULT 10.0
#define MCP_WAIT_MAXIMUM 50.0
#define MCP_WAIT_SLICE 0.5
#define MCP_MESSAGE_LIMIT 256
#define MCP_MESSAGE_DEFAULT 50
#define MCP_FIND_LIMIT 200
#define MCP_FIND_DEFAULT 50
#define MCP_QUERY_LIMIT 128
#ifndef MCP_IMAGE_SOURCE_LIMIT
#define MCP_IMAGE_SOURCE_LIMIT (128L * 1024 * 1024)
#endif
#ifndef MCP_IMAGE_OUTPUT_LIMIT
#define MCP_IMAGE_OUTPUT_LIMIT (1024L * 1024)
#endif
#define MCP_IMAGE_QUALITY 80
#define MCP_IMAGE_SIZE_MIN 64
#define MCP_IMAGE_SIZE_MAX 2048
#define MCP_IMAGE_SIZE_DEFAULT 1024
#define MCP_IMAGE_DIMENSION_LIMIT 65535
#define MCP_AUTH_TOKEN_LIMIT 256
#define MCP_RULE_LIMIT 64
#define MCP_REVISION_LIMIT 9007199254740991ULL
#define MCP_MASK "********"

#define X_MCP_AUTH_PROPERTY_NAME "X_MCP_AUTH"
#define X_MCP_AUTH_TOKEN_ITEM_NAME "TOKEN"
#define X_MCP_ACCESS_PROPERTY_NAME "X_MCP_ACCESS"
#define X_MCP_ACCESS_READ_WRITE_ITEM_NAME "READ_WRITE"
#define X_MCP_ACCESS_READ_ONLY_ITEM_NAME "READ_ONLY"
#define X_MCP_WRITE_RULES_PROPERTY_NAME "X_MCP_WRITE_RULES"
#define X_MCP_WRITE_RULES_ALLOW_ITEM_NAME "ALLOW"
#define X_MCP_WRITE_RULES_DENY_ITEM_NAME "DENY"

// Embedded MCP help manuals; each mcp_help_text_N.md.dat is generated from its Markdown source by indigo_hexdump (see Makefile)

typedef struct {
	const char *topic;
	const char *uri;
	const char *title;
	const char *text;
} mcp_help_document;

// indigo_docs/mcp/README.md
static const unsigned char mcp_help_text_0[] = {
#include "mcp_help_text_0.md.dat"
	0
};

// indigo_docs/mcp/instructions.md
static const unsigned char mcp_help_text_1[] = {
#include "mcp_help_text_1.md.dat"
	0
};

// indigo_docs/mcp/server-and-devices.md
static const unsigned char mcp_help_text_2[] = {
#include "mcp_help_text_2.md.dat"
	0
};

// indigo_docs/mcp/agent-catalog.md
static const unsigned char mcp_help_text_3[] = {
#include "mcp_help_text_3.md.dat"
	0
};

// indigo_docs/mcp/acceptance-scenarios.md
static const unsigned char mcp_help_text_4[] = {
#include "mcp_help_text_4.md.dat"
	0
};

// indigo_docs/mcp/agents/imager.md
static const unsigned char mcp_help_text_5[] = {
#include "mcp_help_text_5.md.dat"
	0
};

// indigo_docs/mcp/agents/guider.md
static const unsigned char mcp_help_text_6[] = {
#include "mcp_help_text_6.md.dat"
	0
};

// indigo_docs/mcp/agents/mount.md
static const unsigned char mcp_help_text_7[] = {
#include "mcp_help_text_7.md.dat"
	0
};

// indigo_docs/mcp/agents/platesolver.md
static const unsigned char mcp_help_text_8[] = {
#include "mcp_help_text_8.md.dat"
	0
};

// indigo_docs/mcp/agents/astrometry.md
static const unsigned char mcp_help_text_9[] = {
#include "mcp_help_text_9.md.dat"
	0
};

// indigo_docs/mcp/agents/configuration.md
static const unsigned char mcp_help_text_10[] = {
#include "mcp_help_text_10.md.dat"
	0
};

// indigo_docs/mcp/agents/auxiliary.md
static const unsigned char mcp_help_text_11[] = {
#include "mcp_help_text_11.md.dat"
	0
};

// indigo_docs/mcp/agents/scripting.md
static const unsigned char mcp_help_text_12[] = {
#include "mcp_help_text_12.md.dat"
	0
};

// indigo_docs/mcp/agents/sequencer.md
static const unsigned char mcp_help_text_13[] = {
#include "mcp_help_text_13.md.dat"
	0
};

// indigo_docs/mcp/agents/alpaca.md
static const unsigned char mcp_help_text_14[] = {
#include "mcp_help_text_14.md.dat"
	0
};

// indigo_docs/mcp/agents/mcp.md
static const unsigned char mcp_help_text_15[] = {
#include "mcp_help_text_15.md.dat"
	0
};

// indigo_docs/mcp/agents/test.md
static const unsigned char mcp_help_text_16[] = {
#include "mcp_help_text_16.md.dat"
	0
};

// indigo_drivers/agent_scripting/library/Sequencer.md
static const unsigned char mcp_help_text_17[] = {
#include "mcp_help_text_17.md.dat"
	0
};

// indigo_docs/mcp/agents/planner.md
static const unsigned char mcp_help_text_18[] = {
#include "mcp_help_text_18.md.dat"
	0
};

static const mcp_help_document mcp_help[] = {
	{ "README.md", "indigo://help/README.md", "Embedded MCP operating manuals", (const char *)mcp_help_text_0 },
	{ "instructions.md", "indigo://help/instructions.md", "INDIGO operating instructions for an MCP client", (const char *)mcp_help_text_1 },
	{ "server-and-devices.md", "indigo://help/server-and-devices.md", "Server and device preparation", (const char *)mcp_help_text_2 },
	{ "agent-catalog.md", "indigo://help/agent-catalog.md", "Agent function catalog \342\200\224 draft", (const char *)mcp_help_text_3 },
	{ "acceptance-scenarios.md", "indigo://help/acceptance-scenarios.md", "Proposed task-only acceptance scenarios", (const char *)mcp_help_text_4 },
	{ "agents/imager.md", "indigo://help/agents/imager.md", "Imager Agent operating manual \342\200\224 draft", (const char *)mcp_help_text_5 },
	{ "agents/guider.md", "indigo://help/agents/guider.md", "Guider Agent operating manual \342\200\224 draft", (const char *)mcp_help_text_6 },
	{ "agents/mount.md", "indigo://help/agents/mount.md", "Mount Agent operating manual", (const char *)mcp_help_text_7 },
	{ "agents/platesolver.md", "indigo://help/agents/platesolver.md", "Platesolver Agent and shared solver operations", (const char *)mcp_help_text_8 },
	{ "agents/astrometry.md", "indigo://help/agents/astrometry.md", "Astrometry Agent operating manual", (const char *)mcp_help_text_9 },
	{ "agents/configuration.md", "indigo://help/agents/configuration.md", "Configuration Agent", (const char *)mcp_help_text_10 },
	{ "agents/auxiliary.md", "indigo://help/agents/auxiliary.md", "Auxiliary Agent", (const char *)mcp_help_text_11 },
	{ "agents/scripting.md", "indigo://help/agents/scripting.md", "Scripting Agent", (const char *)mcp_help_text_12 },
	{ "agents/sequencer.md", "indigo://help/agents/sequencer.md", "Sequencer library", (const char *)mcp_help_text_13 },
	{ "agents/alpaca.md", "indigo://help/agents/alpaca.md", "Alpaca Agent \342\200\224 ASCOM device bridge", (const char *)mcp_help_text_14 },
	{ "agents/mcp.md", "indigo://help/agents/mcp.md", "MCP Agent", (const char *)mcp_help_text_15 },
	{ "agents/test.md", "indigo://help/agents/test.md", "Test Agent \342\200\224 developer scaffold", (const char *)mcp_help_text_16 },
	{ "reference/sequencer.md", "indigo://help/reference/sequencer.md", "INDIGO Script based Sequencer", (const char *)mcp_help_text_17 },
	{ "agents/planner.md", "indigo://help/agents/planner.md", "Planner Agent operating manual", (const char *)mcp_help_text_18 },
};

static indigo_device *agent_device;
static pthread_mutex_t service_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool service_enabled;
static unsigned active_requests;
static pthread_t dispatch_threads[MCP_REQUEST_LIMIT];
static bool dispatch_active[MCP_REQUEST_LIMIT];

typedef struct {
	const char *text;
	jsmntok_t tokens[MCP_TOKEN_LIMIT];
	int count;
} json_document;

typedef struct cached_property {
	indigo_property *property;
	uint64_t revision;          // revision of the last define or update of this entry
	double updated;             // wall-clock time of that event, seconds since the epoch
	struct cached_property *next;
} cached_property;

typedef struct {
	uint64_t revision;
	double timestamp;
	char device[INDIGO_NAME_SIZE];
	char property[INDIGO_NAME_SIZE];  // empty: no property
	int state;                         // indigo_property_state, -1: none
	char event;                        // 'D' define, 'U' update, 'X' delete, 'M' message
	char text[INDIGO_VALUE_SIZE];
} mcp_message;

// Everything below up to the access state is guarded by cache_mutex; bus callbacks never wait on cache_changed
static pthread_mutex_t cache_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cache_changed = PTHREAD_COND_INITIALIZER;
static cached_property *properties;
static bool cache_failed;
static bool cache_closing;
static uint64_t cache_revision;
static unsigned active_waits;
static mcp_message messages[MCP_MESSAGE_LIMIT];
static unsigned message_head, message_count;
static uint64_t dropped_through;
static indigo_client agent_client;

// Access configuration copied from the X_MCP_* properties; HTTP threads read it under access_mutex only
static pthread_mutex_t access_mutex = PTHREAD_MUTEX_INITIALIZER;
static char access_token[MCP_AUTH_TOKEN_LIMIT + 1];
static bool access_read_only;
static char *access_allow;
static char *access_deny;
static indigo_property *auth_property;
static indigo_property *access_property;
static indigo_property *rules_property;

// At most one image conversion runs at a time
static pthread_mutex_t image_mutex = PTHREAD_MUTEX_INITIALIZER;

static size_t utf8_prefix(const unsigned char *text, size_t size);

static void copy_utf8(char *target, size_t capacity, const char *source) {
	size_t size = 0;
	while (source && size + 1 < capacity && source[size]) {
		size++;
	}
	size = source ? utf8_prefix((const unsigned char *)source, size) : 0;
	memcpy(target, source ? source : "", size);
	target[size] = 0;
}

static double wall_time(void) {
	// UTC wall clock; indigo_delay_to_time() may count from boot (CLOCK_MONOTONIC), so it is used neither for timestamps nor for cache_changed deadlines
	struct timeval now;
	gettimeofday(&now, NULL);
	return (double)now.tv_sec + (double)now.tv_usec / 1e6;
}

static struct timespec wall_deadline(double delay) {
	// Absolute realtime deadline for pthread_cond_timedwait() on cache_changed, which uses the default (realtime) clock
	struct timeval now;
	gettimeofday(&now, NULL);
	long long nanoseconds = (long long)now.tv_usec * 1000 + (long long)(delay * 1e9);
	struct timespec result = { now.tv_sec + (time_t)(nanoseconds / 1000000000), (long)(nanoseconds % 1000000000) };
	return result;
}

static void free_cached_property(indigo_property *property) {
	if (property) {
		if (property->type == INDIGO_TEXT_VECTOR) {
			for (int i = 0; i < property->count; i++) {
				free(property->items[i].text.long_value);
			}
		}
		free(property);
	}
}

static indigo_property *copy_cached_property(const indigo_property *property, bool from_bus, bool values) {
	if (property->count < 0 || (size_t)property->count > (SIZE_MAX - sizeof(indigo_property)) / sizeof(indigo_item)) {
		return NULL;
	}
	size_t size = sizeof(indigo_property) + (size_t)property->count * sizeof(indigo_item);
	indigo_property *copy = malloc(size);
	if (!copy) {
		return NULL;
	}
	memcpy(copy, property, size);
	copy->allocated_count = copy->count;
	copy->access_token = 0;
	if (copy->type == INDIGO_TEXT_VECTOR) {
		for (int i = 0; i < copy->count; i++) {
			copy->items[i].text.long_value = NULL;
		}
		for (int i = 0; i < copy->count; i++) {
			if (values && property->items[i].text.long_value) {
				copy->items[i].text.long_value = strdup(property->items[i].text.long_value);
				if (!copy->items[i].text.long_value) {
					free_cached_property(copy);
					return NULL;
				}
			}
		}
	} else if (copy->type == INDIGO_BLOB_VECTOR) {
		for (int i = 0; i < copy->count; i++) {
			indigo_item *item = copy->items + i;
			if (from_bus && !*item->blob.url && property->state == INDIGO_OK_STATE && (item->blob.value || indigo_proxy_blob)) {
				snprintf(item->blob.url, sizeof(item->blob.url), "/blob/%p%s", (void *)(property->items + i), item->blob.format);
			}
			item->blob.value = NULL;
		}
	}
	if (!values) {
		for (int i = 0; i < copy->count; i++) {
			indigo_item *item = copy->items + i;
			if (copy->type == INDIGO_NUMBER_VECTOR) {
				item->number.value = item->number.target = item->number.default_value = item->number.previous_value = item->number.previous_target = 0;
			} else if (copy->type == INDIGO_BLOB_VECTOR) {
				item->blob.value = NULL;
				item->blob.url[0] = 0;
				item->blob.size = 0;
			} else if (copy->type == INDIGO_TEXT_VECTOR) {
				memset(&item->text, 0, sizeof(item->text));
			} else if (copy->type == INDIGO_SWITCH_VECTOR) {
				memset(&item->sw, 0, sizeof(item->sw));
			} else if (copy->type == INDIGO_LIGHT_VECTOR) {
				memset(&item->light, 0, sizeof(item->light));
			}
		}
	}
	return copy;
}

static void free_snapshots(cached_property *snapshot) {
	while (snapshot) {
		cached_property *entry = snapshot;
		snapshot = entry->next;
		free_cached_property(entry->property);
		free(entry);
	}
}

// The bus passes the message of a define, update or delete to send_message right after the property callback;
// it is attached to that event when no other event came in between
static struct {
	char device[INDIGO_NAME_SIZE];
	char name[INDIGO_NAME_SIZE];
	uint64_t revision;
	int state;
	char event;
	bool recorded;
} last_event;

static void clear_cache(void) {
	free_snapshots(properties);
	properties = NULL;
	cache_failed = false;
	cache_closing = false;
	cache_revision = 0;
	message_head = message_count = 0;
	dropped_through = 0;
	memset(&last_event, 0, sizeof(last_event));
}

// cache_mutex held
static void record_message(const char *device, const char *property, int state, char event, const char *text, uint64_t revision, double timestamp) {
	if (message_count == MCP_MESSAGE_LIMIT) {
		dropped_through = messages[message_head].revision;
		message_head = (message_head + 1) % MCP_MESSAGE_LIMIT;
		message_count--;
	}
	mcp_message *message = messages + (message_head + message_count++) % MCP_MESSAGE_LIMIT;
	message->revision = revision;
	message->timestamp = timestamp;
	message->state = state;
	message->event = event;
	copy_utf8(message->device, sizeof(message->device), device);
	copy_utf8(message->property, sizeof(message->property), property);
	copy_utf8(message->text, sizeof(message->text), text);
}

// cache_mutex held
static void remember_event(const indigo_property *property, uint64_t revision, int state, char event, bool recorded) {
	INDIGO_COPY_NAME(last_event.device, property->device);
	INDIGO_COPY_NAME(last_event.name, property->name);
	last_event.revision = revision;
	last_event.state = state;
	last_event.event = event;
	last_event.recorded = recorded;
}

// cache_mutex held
static cached_property *find_cached(const char *device, const char *name) {
	cached_property *entry = properties;
	while (entry && (strcmp(entry->property->device, device) || strcmp(entry->property->name, name))) {
		entry = entry->next;
	}
	return entry;
}

static void cache_remove(indigo_property *property, const char *message, bool record) {
	double now = wall_time();
	pthread_mutex_lock(&cache_mutex);
	bool removed = false;
	for (cached_property **entry = &properties; *entry;) {
		indigo_property *cached = (*entry)->property;
		if (!strcmp(cached->device, property->device) && (!*property->name || !strcmp(cached->name, property->name))) {
			cached_property *entry_removed = *entry;
			*entry = entry_removed->next;
			free_cached_property(entry_removed->property);
			free(entry_removed);
			removed = true;
		} else {
			entry = &(*entry)->next;
		}
	}
	if (removed) {
		uint64_t revision = ++cache_revision;
		bool recorded = record && message && *message;
		if (recorded) {
			record_message(property->device, property->name, -1, 'X', message, ++cache_revision, now);
		}
		pthread_cond_broadcast(&cache_changed);
		remember_event(property, revision, -1, record ? 'X' : 'H', recorded);
	} else {
		remember_event(property, cache_revision, -1, 'H', false);
	}
	pthread_mutex_unlock(&cache_mutex);
}

static indigo_result cache_delete(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	cache_remove(property, message, true);
	return INDIGO_OK;
}

static bool cache_visible(indigo_property *property) {
	return !property->hidden && (property->perm == INDIGO_RO_PERM || property->perm == INDIGO_RW_PERM || property->perm == INDIGO_WO_PERM);
}

// cache_mutex held
static void cache_observed(cached_property *entry, indigo_property *property, char event, const char *message, double now) {
	entry->revision = ++cache_revision;
	entry->updated = now;
	bool recorded = message && *message;
	if (recorded) {
		record_message(property->device, property->name, property->state, event, message, ++cache_revision, now);
	}
	pthread_cond_broadcast(&cache_changed);
	remember_event(property, entry->revision, property->state, event, recorded);
}

static indigo_result cache_define(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (!cache_visible(property)) {
		cache_remove(property, message, false);
		return INDIGO_OK;
	}
	indigo_property *copy = copy_cached_property(property, true, property->perm != INDIGO_WO_PERM);
	double now = wall_time();
	pthread_mutex_lock(&cache_mutex);
	cached_property **entry = &properties;
	while (*entry && (strcmp((*entry)->property->device, property->device) || strcmp((*entry)->property->name, property->name))) {
		entry = &(*entry)->next;
	}
	if (!copy) {
		cache_failed = true;
	} else if (*entry) {
		free_cached_property((*entry)->property);
		(*entry)->property = copy;
		cache_observed(*entry, property, 'D', message, now);
	} else {
		*entry = malloc(sizeof(cached_property));
		if (*entry) {
			**entry = (cached_property){ copy, 0, 0, NULL };
			cache_observed(*entry, property, 'D', message, now);
		} else {
			free_cached_property(copy);
			cache_failed = true;
		}
	}
	pthread_mutex_unlock(&cache_mutex);
	return INDIGO_OK;
}

static indigo_result cache_update(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (!cache_visible(property)) {
		cache_remove(property, message, false);
		return INDIGO_OK;
	}
	double now = wall_time();
	pthread_mutex_lock(&cache_mutex);
	cached_property *entry = find_cached(property->device, property->name);
	if (entry && entry->property->type != property->type) {
		cache_failed = true;
		entry = NULL;
	}
	if (entry) {
		indigo_property *cached = entry->property;
		cached->state = property->state;
		cached->perm = property->perm;
		if (cached->perm == INDIGO_WO_PERM) {
			indigo_property *copy = copy_cached_property(cached, false, false);
			if (copy) {
				entry->property = copy;
				free_cached_property(cached);
			} else {
				cache_failed = true;
			}
		} else {
			for (int i = 0; i < property->count; i++) {
				const indigo_item *source = property->items + i;
				for (int j = 0; j < cached->count; j++) {
					indigo_item *item = cached->items + j;
					if (strcmp(item->name, source->name)) {
						continue;
					}
					switch (cached->type) {
						case INDIGO_TEXT_VECTOR: {
							char *text = source->text.long_value ? strdup(source->text.long_value) : NULL;
							if (source->text.long_value && !text) {
								cache_failed = true;
								break;
							}
							free(item->text.long_value);
							item->text = source->text;
							item->text.long_value = text;
							break;
						}
						case INDIGO_NUMBER_VECTOR:
							item->number.value = source->number.value;
							item->number.target = source->number.target;
							break;
						case INDIGO_SWITCH_VECTOR:
							item->sw.value = source->sw.value;
							break;
						case INDIGO_LIGHT_VECTOR:
							item->light.value = source->light.value;
							break;
						case INDIGO_BLOB_VECTOR:
							item->blob = source->blob;
							if (!*item->blob.url && property->state == INDIGO_OK_STATE && (source->blob.value || indigo_proxy_blob)) {
								snprintf(item->blob.url, sizeof(item->blob.url), "/blob/%p%s", (const void *)source, item->blob.format);
							}
							item->blob.value = NULL;
							break;
					}
					break;
				}
			}
		}
		cache_observed(entry, property, 'U', message, now);
	}
	pthread_mutex_unlock(&cache_mutex);
	return INDIGO_OK;
}

static indigo_result cache_message(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (message && *message) {
		double now = wall_time();
		// Messages sent with the IDLE/OK/BUSY/ALERT pseudo-properties carry a state but belong to no property
		bool pseudo = property && (property == IDLE_PROPERTY || property == OK_PROPERTY || property == BUSY_PROPERTY || property == ALERT_PROPERTY);
		const char *device_name = property && *property->device ? property->device : device ? device->name : "";
		pthread_mutex_lock(&cache_mutex);
		// The bus delivers the message of a define, update or delete right after the event, before it clears property->do_update;
		// a separate indigo_send_message() after a message-less update arrives after that reset and is recorded as a plain message
		bool paired = property && !pseudo && last_event.event && !last_event.recorded && last_event.revision == cache_revision && !strcmp(last_event.device, property->device) && !strcmp(last_event.name, property->name) && (last_event.event != 'U' || property->do_update);
		if (paired) {
			// Hidden properties record nothing
			if (last_event.event != 'H') {
				record_message(property->device, property->name, last_event.state, last_event.event, message, ++cache_revision, now);
			}
		} else {
			record_message(device_name, property && !pseudo ? property->name : "", property ? (int)property->state : -1, 'M', message, ++cache_revision, now);
		}
		last_event.event = 0;
		pthread_mutex_unlock(&cache_mutex);
	}
	return INDIGO_OK;
}

static indigo_result client_attach(indigo_client *client) {
	return indigo_enumerate_properties(client, &INDIGO_ALL_PROPERTIES);
}

typedef struct {
	char *text;
	size_t size;
	size_t capacity;
	bool failed;
} json_buffer;

static void append_json(json_buffer *buffer, const char *text) {
	if (buffer->failed) {
		return;
	}
	size_t size = strlen(text);
	if (size > SIZE_MAX - buffer->size - 1) {
		buffer->failed = true;
		return;
	}
	size_t needed = buffer->size + size + 1;
	if (needed > buffer->capacity) {
		size_t capacity = needed > SIZE_MAX / 2 ? needed : needed * 2;
		char *copy = realloc(buffer->text, capacity);
		if (!copy) {
			buffer->failed = true;
			return;
		}
		buffer->text = copy;
		buffer->capacity = capacity;
	}
	memcpy(buffer->text + buffer->size, text, size + 1);
	buffer->size += size;
}

static bool valid_utf8(const unsigned char *text, size_t size);

static void append_string(json_buffer *buffer, const char *text) {
	if (!valid_utf8((const unsigned char *)text, strlen(text))) {
		buffer->failed = true;
		return;
	}
	append_json(buffer, "\"");
	for (const unsigned char *p = (const unsigned char *)text; *p && !buffer->failed; p++) {
		char escaped[7];
		if (*p == '"' || *p == '\\') {
			escaped[0] = '\\';
			escaped[1] = *p;
			escaped[2] = 0;
		} else if (*p < 32) {
			snprintf(escaped, sizeof(escaped), "\\u%04x", *p);
		} else {
			escaped[0] = *p;
			escaped[1] = 0;
		}
		append_json(buffer, escaped);
	}
	append_json(buffer, "\"");
}

static void append_number(json_buffer *buffer, double value) {
	char number[64];
	if (isfinite(value)) {
		snprintf(number, sizeof(number), "%.17g", value);
		indigo_fix_locale(number);
		append_json(buffer, number);
	} else {
		append_json(buffer, "null");
	}
}

static void string_field(json_buffer *buffer, const char *name, const char *value) {
	append_string(buffer, name);
	append_json(buffer, ":");
	append_string(buffer, value);
}

static void append_unsigned(json_buffer *buffer, uint64_t value) {
	char number[32];
	snprintf(number, sizeof(number), "%llu", (unsigned long long)value);
	append_json(buffer, number);
}

static void append_seconds(json_buffer *buffer, double value) {
	char number[64];
	snprintf(number, sizeof(number), "%.3f", value);
	indigo_fix_locale(number);
	append_json(buffer, number);
}

static void append_timestamp(json_buffer *buffer, double time) {
	double seconds = floor(time);
	int milliseconds = (int)((time - seconds) * 1000);
	char iso[32], text[48];
	indigo_timetoisogm((time_t)seconds, iso, sizeof(iso));
	snprintf(text, sizeof(text), "\"%s.%03dZ\"", iso, milliseconds > 999 ? 999 : milliseconds);
	append_json(buffer, text);
}

// Local copies of the indigo_bus.c tables; MSVC cannot import data exported by indigo.dll into a DLL built with INDIGO_WINDOWS_DLL
static const char *state_text(indigo_property_state state) {
	return state == INDIGO_OK_STATE ? "Ok" : state == INDIGO_BUSY_STATE ? "Busy" : state == INDIGO_ALERT_STATE ? "Alert" : "Idle";
}

static const char *rule_text(indigo_rule rule) {
	return rule == INDIGO_ONE_OF_MANY_RULE ? "OneOfMany" : rule == INDIGO_AT_MOST_ONE_RULE ? "AtMostOne" : rule == INDIGO_ANY_OF_MANY_RULE ? "AnyOfMany" : "UNDEFINED";
}

static const char *type_text(indigo_property_type type) {
	return type == INDIGO_TEXT_VECTOR ? "text" : type == INDIGO_NUMBER_VECTOR ? "number" : type == INDIGO_SWITCH_VECTOR ? "switch" : type == INDIGO_LIGHT_VECTOR ? "light" : "blob";
}

static const char *permission_text(indigo_property_perm perm) {
	return perm == INDIGO_RO_PERM ? "ro" : perm == INDIGO_WO_PERM ? "wo" : "rw";
}

static bool secret_name(const char *name, const char *word) {
	size_t size = strlen(name), word_size = strlen(word);
	return !strcmp(name, word) || (size > word_size && name[size - word_size - 1] == '_' && !strcmp(name + size - word_size, word));
}

// Password and access token text values are never returned; SCHEDULER_RESULT.TOKEN and AGENT_PLANNER_DISPATCH.TOKEN are correlation ids, not secrets
static bool masked_item(const indigo_property *property, const indigo_item *item) {
	if (property->type != INDIGO_TEXT_VECTOR || ((!strcmp(property->name, "SCHEDULER_RESULT") || !strcmp(property->name, "AGENT_PLANNER_DISPATCH")) && !strcmp(item->name, "TOKEN"))) {
		return false;
	}
	return secret_name(item->name, "PASSWORD") || secret_name(item->name, "TOKEN");
}

static void compact_property_json(json_buffer *buffer, const indigo_property *property) {
	append_json(buffer, "{");
	string_field(buffer, "name", property->name);
	append_json(buffer, ",");
	string_field(buffer, "type", type_text(property->type));
	append_json(buffer, ",");
	string_field(buffer, "state", state_text(property->state));
	append_json(buffer, ",");
	string_field(buffer, "permission", permission_text(property->perm));
	append_json(buffer, "}");
}

static void property_json(json_buffer *buffer, const cached_property *entry, bool values) {
	const indigo_property *property = entry->property;
	append_json(buffer, "{");
	string_field(buffer, "device", property->device);
	append_json(buffer, ",");
	string_field(buffer, "name", property->name);
	append_json(buffer, ",");
	string_field(buffer, "label", property->label);
	append_json(buffer, ",");
	string_field(buffer, "group", property->group);
	append_json(buffer, ",");
	string_field(buffer, "type", type_text(property->type));
	append_json(buffer, ",");
	string_field(buffer, "state", state_text(property->state));
	append_json(buffer, ",");
	string_field(buffer, "permission", permission_text(property->perm));
	if (property->type == INDIGO_SWITCH_VECTOR) {
		append_json(buffer, ",");
		string_field(buffer, "rule", rule_text(property->rule));
	}
	append_json(buffer, ",\"revision\":");
	append_unsigned(buffer, entry->revision);
	append_json(buffer, ",\"updated\":");
	append_timestamp(buffer, entry->updated);
	append_json(buffer, ",\"items\":[");
	for (int i = 0; i < property->count; i++) {
		const indigo_item *item = property->items + i;
		append_json(buffer, i ? ",{" : "{");
		string_field(buffer, "name", item->name);
		append_json(buffer, ",");
		string_field(buffer, "label", item->label);
		if (property->type == INDIGO_NUMBER_VECTOR) {
			append_json(buffer, ",\"min\":");
			append_number(buffer, item->number.min);
			append_json(buffer, ",\"max\":");
			append_number(buffer, item->number.max);
			append_json(buffer, ",\"step\":");
			append_number(buffer, item->number.step);
			append_json(buffer, ",");
			string_field(buffer, "format", item->number.format);
		} else if (property->type == INDIGO_BLOB_VECTOR) {
			append_json(buffer, ",");
			string_field(buffer, "format", item->blob.format);
		}
		if (values && property->type == INDIGO_BLOB_VECTOR) {
			append_json(buffer, ",");
			string_field(buffer, "url", property->state == INDIGO_OK_STATE ? item->blob.url : "");
			append_json(buffer, ",\"size\":");
			char size[32];
			snprintf(size, sizeof(size), "%ld", item->blob.size);
			append_json(buffer, size);
		} else if (values) {
			append_json(buffer, ",\"value\":");
			switch (property->type) {
				case INDIGO_TEXT_VECTOR:
					if (masked_item(property, item)) {
						append_json(buffer, "\"" MCP_MASK "\",\"masked\":true");
					} else {
						append_string(buffer, indigo_get_text_item_value((indigo_item *)item));
					}
					break;
				case INDIGO_NUMBER_VECTOR:
					append_number(buffer, item->number.value);
					append_json(buffer, ",\"target\":");
					append_number(buffer, item->number.target);
					break;
				case INDIGO_SWITCH_VECTOR:
					append_json(buffer, item->sw.value ? "true" : "false");
					break;
				case INDIGO_LIGHT_VECTOR:
					append_string(buffer, state_text(item->light.value));
					break;
				default:
					append_json(buffer, "null");
					break;
			}
		}
		append_json(buffer, "}");
	}
	append_json(buffer, "]");
	append_json(buffer, "}");
}

static size_t utf8_prefix(const unsigned char *text, size_t size) {
	size_t valid = 0;
	for (size_t i = 0; i < size; valid = i) {
		unsigned c = text[i++];
		if (c < 0x80) {
			continue;
		}
		unsigned count = c >= 0xc2 && c <= 0xdf ? 1 : c >= 0xe0 && c <= 0xef ? 2 : c >= 0xf0 && c <= 0xf4 ? 3 : 0;
		if (!count || count > size - i) {
			return valid;
		}
		unsigned code = c & (0x7f >> count);
		unsigned minimum = count == 1 ? 0x80 : count == 2 ? 0x800 : 0x10000;
		while (count--) {
			c = text[i++];
			if ((c & 0xc0) != 0x80) {
				return valid;
			}
			code = (code << 6) | (c & 0x3f);
		}
		if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) {
			return valid;
		}
	}
	return valid;
}

static bool valid_utf8(const unsigned char *text, size_t size) {
	return utf8_prefix(text, size) == size;
}

static unsigned hex_quad(const char *text) {
	unsigned result = 0;
	for (int i = 0; i < 4; i++) {
		unsigned c = (unsigned char)text[i];
		result = (result << 4) | (c <= '9' ? c - '0' : c <= 'F' ? c - 'A' + 10 : c - 'a' + 10);
	}
	return result;
}

static bool valid_string(const json_document *document, int index) {
	const jsmntok_t *token = document->tokens + index;
	for (int i = token->start; i < token->end;) {
		unsigned c = (unsigned char)document->text[i++];
		if (c < 32) {
			return false;
		}
		if (c == '\\') {
			c = (unsigned char)document->text[i++];
			if (c == 'u') {
				unsigned code = hex_quad(document->text + i);
				i += 4;
				if (code >= 0xd800 && code <= 0xdbff) {
					if (i + 6 > token->end || document->text[i] != '\\' || document->text[i + 1] != 'u') {
						return false;
					}
					code = hex_quad(document->text + i + 2);
					if (code < 0xdc00 || code > 0xdfff) {
						return false;
					}
					i += 6;
				} else if (code >= 0xdc00 && code <= 0xdfff) {
					return false;
				}
			}
		}
	}
	return true;
}

static int token_begin(const json_document *document, int index) {
	return document->tokens[index].start - (document->tokens[index].type == JSMN_STRING);
}

static int token_end(const json_document *document, int index) {
	return document->tokens[index].end + (document->tokens[index].type == JSMN_STRING);
}

static int skip_space(const char *text, int position, int end) {
	while (position < end && text[position] && strchr(" \t\r\n", text[position])) {
		position++;
	}
	return position;
}

static bool valid_primitive(const char *text, int size) {
	if ((size == 4 && (!memcmp(text, "true", 4) || !memcmp(text, "null", 4))) || (size == 5 && !memcmp(text, "false", 5))) {
		return true;
	}
	int i = size > 0 && text[0] == '-';
	if (i == size) {
		return false;
	}
	if (text[i] == '0') {
		i++;
	} else {
		if (text[i] < '1' || text[i] > '9') {
			return false;
		}
		while (i < size && text[i] >= '0' && text[i] <= '9') {
			i++;
		}
	}
	if (i < size && text[i] == '.') {
		int start = ++i;
		while (i < size && text[i] >= '0' && text[i] <= '9') {
			i++;
		}
		if (i == start) {
			return false;
		}
	}
	if (i < size && (text[i] == 'e' || text[i] == 'E')) {
		i++;
		if (i < size && (text[i] == '+' || text[i] == '-')) {
			i++;
		}
		int start = i;
		while (i < size && text[i] >= '0' && text[i] <= '9') {
			i++;
		}
		if (i == start) {
			return false;
		}
	}
	return i == size;
}

// jsmn provides bounded tokens; separators, primitive grammar and full-document
// consumption are validated here because tokenization alone is not JSON validation.
static bool valid_value(const json_document *document, int index, unsigned depth, int *next) {
	if (index >= document->count || depth > MCP_DEPTH_LIMIT) {
		return false;
	}
	const jsmntok_t *token = document->tokens + index;
	*next = index + 1;
	if (token->type == JSMN_STRING) {
		return valid_string(document, index);
	}
	if (token->type == JSMN_PRIMITIVE) {
		return valid_primitive(document->text + token->start, token->end - token->start);
	}
	int position = skip_space(document->text, token->start + 1, token->end - 1);
	int child = index + 1;
	while (position < token->end - 1) {
		if (child >= document->count || token_begin(document, child) != position) {
			return false;
		}
		if (token->type == JSMN_OBJECT) {
			if (document->tokens[child].type != JSMN_STRING || !valid_string(document, child)) {
				return false;
			}
			position = skip_space(document->text, token_end(document, child), token->end - 1);
			if (position >= token->end - 1 || document->text[position++] != ':') {
				return false;
			}
			position = skip_space(document->text, position, token->end - 1);
			if (++child >= document->count || token_begin(document, child) != position) {
				return false;
			}
		}
		int value = child;
		if (!valid_value(document, value, depth + 1, &child)) {
			return false;
		}
		position = skip_space(document->text, token_end(document, value), token->end - 1);
		if (position == token->end - 1) {
			break;
		}
		if (position >= token->end - 1 || document->text[position++] != ',') {
			return false;
		}
		position = skip_space(document->text, position, token->end - 1);
		if (position == token->end - 1) {
			return false;
		}
	}
	*next = child;
	return position == token->end - 1;
}

static bool token_is(const json_document *document, int index, const char *expected) {
	if (index < 0 || document->tokens[index].type != JSMN_STRING) {
		return false;
	}
	const jsmntok_t *token = document->tokens + index;
	for (int i = token->start; i < token->end;) {
		unsigned c = (unsigned char)document->text[i++];
		bool unicode = false;
		if (c == '\\') {
			c = (unsigned char)document->text[i++];
			if (c == 'u') {
				unicode = true;
				c = hex_quad(document->text + i);
				i += 4;
			} else if (c == 'b') {
				c = '\b';
			} else if (c == 'f') {
				c = '\f';
			} else if (c == 'n') {
				c = '\n';
			} else if (c == 'r') {
				c = '\r';
			} else if (c == 't') {
				c = '\t';
			}
		}
		if (c >= 0xd800 && c <= 0xdbff) {
			c = 0x10000 + ((c - 0xd800) << 10) + hex_quad(document->text + i + 2) - 0xdc00;
			i += 6;
		}
		if (unicode && c > 127) {
			unsigned char bytes[4];
			int count = c <= 0x7ff ? 2 : c <= 0xffff ? 3 : 4;
			unsigned code = c;
			for (int j = count - 1; j > 0; j--) {
				bytes[j] = 0x80 | (code & 63);
				code >>= 6;
			}
			bytes[0] = (count == 2 ? 0xc0 : count == 3 ? 0xe0 : 0xf0) | code;
			for (int j = 0; j < count; j++) {
				if (!*expected || bytes[j] != (unsigned char)*expected++) {
					return false;
				}
			}
		} else if (!*expected || c != (unsigned char)*expected++) {
			return false;
		}
	}
	return *expected == 0;
}

static int json_member(const json_document *document, int object, const char *name) {
	if (object < 0 || document->tokens[object].type != JSMN_OBJECT) {
		return -1;
	}
	int result = -1;
	for (int i = object + 1; i < document->count && document->tokens[i].start < document->tokens[object].end;) {
		int value = i + 1;
		if (token_is(document, i, name)) {
			if (result >= 0) {
				return -2;
			}
			result = value;
		}
		i = value + 1;
		while (i < document->count && document->tokens[i].start < document->tokens[value].end) {
			i++;
		}
	}
	return result;
}

static void http_reply(indigo_uni_handle *handle, int status, const char *body) {
	const char *reason = status == 200 ? "OK" : status == 202 ? "Accepted" : status == 403 ? "Forbidden" : status == 404 ? "Not Found" : status == 405 ? "Method Not Allowed" : status == 406 ? "Not Acceptable" : status == 408 ? "Request Timeout" : status == 411 ? "Length Required" : status == 413 ? "Content Too Large" : status == 415 ? "Unsupported Media Type" : status == 417 ? "Expectation Failed" : status == 500 ? "Internal Server Error" : status == 503 ? "Service Unavailable" : "Bad Request";
	indigo_uni_printf(handle, "HTTP/1.1 %d %s\r\n%s%sContent-Length: %zu\r\nConnection: close\r\n\r\n%s", status, reason, status == 405 ? "Allow: POST\r\n" : "", body ? "Content-Type: application/json\r\n" : "", body ? strlen(body) : 0, body ? body : "");
}

static void http_unauthorized(indigo_uni_handle *handle, bool invalid) {
	indigo_uni_printf(handle, "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Bearer realm=\"INDIGO MCP\"%s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", invalid ? ", error=\"invalid_token\"" : "");
}

static void rpc_reply(indigo_uni_handle *handle, int status, const char *id, int id_size, const char *field, const char *value) {
	json_buffer response = { 0 };
	char request_id[257];
	memcpy(request_id, id, id_size);
	request_id[id_size] = 0;
	append_json(&response, "{\"jsonrpc\":\"2.0\",\"id\":");
	append_json(&response, request_id);
	append_json(&response, ",");
	append_string(&response, field);
	append_json(&response, ":");
	append_json(&response, value);
	append_json(&response, "}");
	http_reply(handle, response.failed ? 500 : status, response.failed ? NULL : response.text);
	free(response.text);
}

static void rpc_error(indigo_uni_handle *handle, int status, const char *id, int id_size, int code, const char *message) {
	char error[256];
	snprintf(error, sizeof(error), "{\"code\":%d,\"message\":\"%s\"}", code, message);
	rpc_reply(handle, status, id, id_size, "error", error);
}

static const char help_instructions[] = "INDIGO controls astronomical observing and astrophotography equipment. Use its agents for acquisition, autofocus, guiding, dithering, mount/dome coordination, solving and configuration. Before control, read get_help(topic=\"instructions.md\"), get_help(topic=\"server-and-devices.md\") and get_help(topic=\"agent-catalog.md\"), then the relevant agent manual. get_help() returns the index; all manuals are embedded and available offline, even for unloaded agents. The same documents are resources at indigo://help/<topic>. Main workflow: discover/load the required agents through Server.DRIVERS; discover/load device drivers; configure serial ports and driver-specific setup; select devices and related agents in the agents; configure the task; start and monitor agent processes. Direct device operations are for setup or explicit service tasks. A dispatched property write does not confirm completion; use set_property with wait, wait_property and get_messages to confirm results and diagnose failures. Read function semantics and verify live schemas/results; do not guess from labels. Documentation lists remaining coverage and source-contract limitations.";

static const char tool_catalog[] = "{\"tools\":["
	"{\"name\":\"get_help\",\"description\":\"Read embedded offline INDIGO operating help before controlling devices. Omit topic for the index. Topics include instructions.md, server-and-devices.md, agent-catalog.md and agents/imager.md; follow the catalog for every agent. Accepts an exact topic path or indigo://help/<topic> resource URI.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"topic\":{\"type\":\"string\",\"minLength\":1}},\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":true}},"
	"{\"name\":\"list_devices\",\"description\":\"List INDIGO devices with visible properties, including write-only schemas.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":true}},"
	"{\"name\":\"list_properties\",\"description\":\"List visible property and item schemas for an exact INDIGO device name, with the revision and update time of each property. Write-only values are omitted. With compact true each property is only name, type, state and permission.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"device\":{\"type\":\"string\",\"minLength\":1},\"compact\":{\"type\":\"boolean\"}},\"required\":[\"device\"],\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":true}},"
	"{\"name\":\"get_property\",\"description\":\"Read the latest observed INDIGO property values, state, revision and update time. BLOBs are URLs; use get_image for a preview. Password and token text values are masked. This does not trigger hardware reads or changes.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"device\":{\"type\":\"string\",\"minLength\":1},\"property\":{\"type\":\"string\",\"minLength\":1}},\"required\":[\"device\",\"property\"],\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":true}},"
	"{\"name\":\"set_property\",\"description\":\"Submit visible RW/WO text, number or switch item changes to the INDIGO bus. Without wait, dispatch does not confirm token acceptance or operation completion. With wait (seconds, at most 50) the result reports the first later update that is not Busy as completion finished with the property snapshot (check its state; Alert is a device failure), or timeout, deleted or interrupted. Omitted token means zero; no master token is inherited. BLOB writes are unsupported. The MCP Agent's read-only mode and write rules can refuse a write; its own properties are never writable through MCP.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"device\":{\"type\":\"string\",\"minLength\":1},\"property\":{\"type\":\"string\",\"minLength\":1},\"items\":{\"type\":\"object\",\"minProperties\":1,\"additionalProperties\":{\"type\":[\"string\",\"number\",\"boolean\"]}},\"token\":{\"type\":\"string\",\"pattern\":\"^[0-9a-fA-F]{1,16}$\"},\"wait\":{\"type\":\"number\",\"exclusiveMinimum\":0,\"maximum\":50}},\"required\":[\"device\",\"property\",\"items\"],\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":false,\"destructiveHint\":true,\"idempotentHint\":false}},"
	"{\"name\":\"wait_property\",\"description\":\"Wait until a property is no longer Busy (until not_busy, the default), has a given state (until state) or a revision greater than a given one (until revision). Returns outcome satisfied with the snapshot, or timeout with the latest snapshot, deleted or interrupted. timeout defaults to 10 s, at most 50 s; repeat the call for longer operations.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"device\":{\"type\":\"string\",\"minLength\":1},\"property\":{\"type\":\"string\",\"minLength\":1},\"until\":{\"type\":\"string\",\"enum\":[\"not_busy\",\"state\",\"revision\"]},\"state\":{\"type\":\"string\",\"enum\":[\"Idle\",\"Ok\",\"Busy\",\"Alert\"]},\"revision\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":9007199254740991},\"timeout\":{\"type\":\"number\",\"minimum\":0,\"maximum\":50}},\"required\":[\"device\",\"property\"],\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":true}},"
	"{\"name\":\"get_messages\",\"description\":\"Read recent INDIGO bus messages with device, property, state, text, revision and timestamp, for example why solving, guiding or focusing failed. device filters by exact device name. Without since_revision the newest messages are returned; with it the oldest messages after that revision. Results are in ascending revision order.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"device\":{\"type\":\"string\",\"minLength\":1},\"since_revision\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":9007199254740991},\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":256}},\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":true}},"
	"{\"name\":\"get_image\",\"description\":\"Return a downscaled JPEG preview of an INDIGO RAW or JPEG BLOB, for example CCD_IMAGE with CCD_IMAGE_FORMAT RAW or CCD_PREVIEW_IMAGE, as MCP image content with source metadata and the statistics the Imager and Guider agents publish. max_size is the longest side of the result in pixels. FITS, XISF and TIFF are not supported.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"device\":{\"type\":\"string\",\"minLength\":1},\"property\":{\"type\":\"string\",\"minLength\":1},\"item\":{\"type\":\"string\",\"minLength\":1},\"max_size\":{\"type\":\"integer\",\"minimum\":64,\"maximum\":2048}},\"required\":[\"device\",\"property\"],\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":true}},"
	"{\"name\":\"find_properties\",\"description\":\"Find visible properties whose device name, property name or label, or item name or label contains the query; ASCII letters match case-insensitively. Returns schemas without values, sorted by device and property name.\",\"inputSchema\":{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128},\"device\":{\"type\":\"string\",\"minLength\":1},\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":200}},\"required\":[\"query\"],\"additionalProperties\":false},\"annotations\":{\"readOnlyHint\":true}}]}";

static bool only_arguments(const json_document *document, int object, bool device, bool property, bool compact) {
	if (object == -1) {
		return !device && !property;
	}
	if (object < 0 || document->tokens[object].type != JSMN_OBJECT) {
		return false;
	}
	for (int i = object + 1; i < document->count && document->tokens[i].start < document->tokens[object].end;) {
		if (!(device && token_is(document, i, "device")) && !(property && token_is(document, i, "property")) && !(compact && token_is(document, i, "compact"))) {
			return false;
		}
		int end = token_end(document, i + 1);
		i += 2;
		while (i < document->count && document->tokens[i].start < end) {
			i++;
		}
	}
	return true;
}

static void tool_result(indigo_uni_handle *handle, const char *id, int id_size, const char *data, const char *error) {
	json_buffer result = { 0 };
	append_json(&result, "{\"content\":[{\"type\":\"text\",\"text\":");
	append_string(&result, error ? error : data);
	append_json(&result, "}]");
	if (error) {
		append_json(&result, ",\"isError\":true}");
	} else {
		append_json(&result, ",\"structuredContent\":");
		append_json(&result, data);
		append_json(&result, "}");
	}
	if (result.failed) {
		rpc_error(handle, 200, id, id_size, -32603, "Allocation failed");
	} else {
		rpc_reply(handle, 200, id, id_size, "result", result.text);
	}
	free(result.text);
}

static bool valid_resource_parameters(const json_document *document, int params, bool read) {
	if (params == -1) {
		return !read;
	}
	if (params < 0 || document->tokens[params].type != JSMN_OBJECT) {
		return false;
	}
	int meta = json_member(document, params, "_meta");
	if (meta == -2 || (meta >= 0 && document->tokens[meta].type != JSMN_OBJECT)) {
		return false;
	}
	for (int i = params + 1; i < document->count && document->tokens[i].start < document->tokens[params].end;) {
		if (!token_is(document, i, "_meta") && !(read && token_is(document, i, "uri"))) {
			return false;
		}
		int end = token_end(document, i + 1);
		i += 2;
		while (i < document->count && document->tokens[i].start < end) {
			i++;
		}
	}
	return true;
}

static char *decode_string(const json_document *document, int index);

static void help_reply(indigo_uni_handle *handle, const json_document *document, int arguments, const char *id, int id_size, bool tool) {
	const char *key = tool ? "topic" : "uri";
	int topic = json_member(document, arguments, key);
	bool valid = arguments == -1 ? tool : arguments >= 0 && document->tokens[arguments].type == JSMN_OBJECT;
	if (topic == -2 || (topic < 0 && !tool) || (topic >= 0 && (document->tokens[topic].type != JSMN_STRING || document->tokens[topic].start == document->tokens[topic].end))) {
		valid = false;
	}
	if (valid && !tool) {
		valid = valid_resource_parameters(document, arguments, true);
	}
	if (valid && tool && arguments >= 0) {
		for (int i = arguments + 1; i < document->count && document->tokens[i].start < document->tokens[arguments].end;) {
			if (!token_is(document, i, key)) {
				valid = false;
				break;
			}
			int end = token_end(document, i + 1);
			i += 2;
			while (i < document->count && document->tokens[i].start < end) {
				i++;
			}
		}
	}
	if (!valid) {
		rpc_error(handle, 200, id, id_size, -32602, "Invalid help arguments");
		return;
	}
	char *requested = topic >= 0 ? decode_string(document, topic) : NULL;
	if (topic >= 0 && !requested) {
		rpc_error(handle, 200, id, id_size, -32602, "Invalid help topic");
		return;
	}
	char *fragment = requested ? strchr(requested, '#') : NULL;
	if (fragment) {
		*fragment = 0;
	}
	const char *lookup = requested ? requested : "README.md";
	const mcp_help_document *entry = NULL;
	for (size_t i = 0; i < sizeof(mcp_help) / sizeof(*mcp_help); i++) {
		if (!strcmp(lookup, mcp_help[i].uri) || (tool && !strcmp(lookup, mcp_help[i].topic))) {
			entry = mcp_help + i;
			break;
		}
	}
	free(requested);
	if (!entry) {
		if (tool) {
			tool_result(handle, id, id_size, NULL, "Unknown help topic; use get_help() for the index and exact topic paths.");
		} else {
			rpc_error(handle, 200, id, id_size, -32002, "Resource not found");
		}
		return;
	}
	json_buffer result = { 0 };
	append_json(&result, tool ? "{\"content\":[{\"type\":\"text\"," : "{\"contents\":[{");
	if (!tool) {
		string_field(&result, "uri", entry->uri);
		append_json(&result, ",\"mimeType\":\"text/markdown\",");
	}
	string_field(&result, "text", entry->text);
	append_json(&result, "}]}");
	if (result.failed) {
		rpc_error(handle, 200, id, id_size, -32603, "Allocation failed");
	} else {
		rpc_reply(handle, 200, id, id_size, "result", result.text);
	}
	free(result.text);
}

static void list_help(indigo_uni_handle *handle, const json_document *document, int params, const char *id, int id_size) {
	if (!valid_resource_parameters(document, params, false)) {
		rpc_error(handle, 200, id, id_size, -32602, "Invalid resources/list parameters");
		return;
	}
	json_buffer result = { 0 };
	append_json(&result, "{\"resources\":[");
	for (size_t i = 0; i < sizeof(mcp_help) / sizeof(*mcp_help); i++) {
		append_json(&result, i ? ",{" : "{");
		string_field(&result, "uri", mcp_help[i].uri);
		append_json(&result, ",");
		string_field(&result, "name", mcp_help[i].topic);
		append_json(&result, ",");
		string_field(&result, "title", mcp_help[i].title);
		append_json(&result, ",\"mimeType\":\"text/markdown\"}");
	}
	append_json(&result, "]}");
	if (result.failed) {
		rpc_error(handle, 200, id, id_size, -32603, "Allocation failed");
	} else {
		rpc_reply(handle, 200, id, id_size, "result", result.text);
	}
	free(result.text);
}

static char *decode_string(const json_document *document, int index) {
	if (index < 0 || document->tokens[index].type != JSMN_STRING) {
		return NULL;
	}
	json_buffer value = { 0 };
	append_json(&value, "");
	for (int i = document->tokens[index].start; i < document->tokens[index].end && !value.failed;) {
		unsigned c = (unsigned char)document->text[i++];
		bool unicode = false;
		if (c == '\\') {
			c = (unsigned char)document->text[i++];
			if (c == 'u') {
				unicode = true;
				c = hex_quad(document->text + i);
				i += 4;
				if (c >= 0xd800 && c <= 0xdbff) {
					c = 0x10000 + ((c - 0xd800) << 10) + hex_quad(document->text + i + 2) - 0xdc00;
					i += 6;
				}
			} else if (c == 'b') {
				c = '\b';
			} else if (c == 'f') {
				c = '\f';
			} else if (c == 'n') {
				c = '\n';
			} else if (c == 'r') {
				c = '\r';
			} else if (c == 't') {
				c = '\t';
			}
		}
		if (!c) {
			value.failed = true;
			break;
		}
		char bytes[5] = { 0 };
		if (unicode && c > 127) {
			int count = c <= 0x7ff ? 2 : c <= 0xffff ? 3 : 4;
			for (int j = count - 1; j > 0; j--) {
				bytes[j] = 0x80 | (c & 63);
				c >>= 6;
			}
			bytes[0] = (count == 2 ? 0xc0 : count == 3 ? 0xe0 : 0xf0) | c;
		} else {
			bytes[0] = c;
		}
		append_json(&value, bytes);
	}
	if (value.failed) {
		free(value.text);
		return NULL;
	}
	return value.text;
}

static bool numeric_value(const json_document *document, int index, double *value) {
	const jsmntok_t *token = document->tokens + index;
	char c = document->text[token->start];
	if (token->type != JSMN_PRIMITIVE || !((c >= '0' && c <= '9') || c == '-')) {
		return false;
	}
	size_t length = (size_t)(token->end - token->start);
	char *text = malloc(length + 1);
	if (!text) {
		return false;
	}
	memcpy(text, document->text + token->start, length);
	text[length] = 0;
	char *point = strchr(text, '.');
	const char *decimal = localeconv()->decimal_point;
	if (point && strcmp(decimal, ".")) {
		size_t size = strlen(text), decimal_size = strlen(decimal);
		if (decimal_size > SIZE_MAX - size) {
			free(text);
			return false;
		}
		char *localized = malloc(size + decimal_size);
		if (!localized) {
			free(text);
			return false;
		}
		size_t prefix = (size_t)(point - text);
		memcpy(localized, text, prefix);
		memcpy(localized + prefix, decimal, decimal_size);
		memcpy(localized + prefix + decimal_size, point + 1, size - prefix);
		free(text);
		text = localized;
	}
	char *end;
	*value = strtod(text, &end);
	bool valid = !*end && isfinite(*value);
	free(text);
	return valid;
}

static void tool_error(indigo_uni_handle *handle, const char *id, int id_size, const char *code, const char *message) {
	json_buffer result = { 0 };
	append_json(&result, "{\"content\":[{\"type\":\"text\",\"text\":");
	append_string(&result, message);
	append_json(&result, "}],\"structuredContent\":{\"error\":");
	append_string(&result, code);
	append_json(&result, ",\"message\":");
	append_string(&result, message);
	append_json(&result, "},\"isError\":true}");
	if (result.failed) {
		rpc_error(handle, 200, id, id_size, -32603, "Allocation failed");
	} else {
		rpc_reply(handle, 200, id, id_size, "result", result.text);
	}
	free(result.text);
}

static void finish_tool(indigo_uni_handle *handle, const char *id, int id_size, json_buffer *data) {
	if (data->failed || !data->text) {
		tool_error(handle, id, id_size, "failed", "Unable to serialize the result");
	} else {
		tool_result(handle, id, id_size, data->text, NULL);
	}
	free(data->text);
	data->text = NULL;
}

static bool known_arguments(const json_document *document, int arguments, const char *const names[]) {
	if (arguments == -1) {
		return true;
	}
	if (arguments < 0 || document->tokens[arguments].type != JSMN_OBJECT) {
		return false;
	}
	for (int i = arguments + 1; i < document->count && document->tokens[i].start < document->tokens[arguments].end;) {
		bool known = false;
		for (int j = 0; names[j]; j++) {
			if (token_is(document, i, names[j])) {
				known = json_member(document, arguments, names[j]) >= 0;
				break;
			}
		}
		if (!known) {
			return false;
		}
		int end = token_end(document, i + 1);
		i += 2;
		while (i < document->count && document->tokens[i].start < end) {
			i++;
		}
	}
	return true;
}

// Each argument helper returns false for an invalid argument and leaves the default when the argument is absent
static bool string_argument(const json_document *document, int arguments, const char *name, bool required, char **value) {
	*value = NULL;
	int member = json_member(document, arguments, name);
	if (member == -1) {
		return !required;
	}
	if (member < 0 || document->tokens[member].type != JSMN_STRING || document->tokens[member].start == document->tokens[member].end) {
		return false;
	}
	*value = decode_string(document, member);
	return *value != NULL;
}

static bool number_argument(const json_document *document, int arguments, const char *name, double minimum, double maximum, bool exclusive, double *value, bool *present) {
	*present = false;
	int member = json_member(document, arguments, name);
	if (member == -1) {
		return true;
	}
	double result;
	if (member < 0 || !numeric_value(document, member, &result) || result < minimum || result > maximum || (exclusive && result == minimum)) {
		return false;
	}
	*value = result;
	*present = true;
	return true;
}

static bool integer_argument(const json_document *document, int arguments, const char *name, uint64_t minimum, uint64_t maximum, uint64_t *value, bool *present) {
	*present = false;
	int member = json_member(document, arguments, name);
	if (member == -1) {
		return true;
	}
	if (member < 0 || document->tokens[member].type != JSMN_PRIMITIVE) {
		return false;
	}
	const jsmntok_t *token = document->tokens + member;
	if (token->end - token->start < 1 || token->end - token->start > 16) {
		return false;
	}
	uint64_t result = 0;
	for (int i = token->start; i < token->end; i++) {
		char c = document->text[i];
		if (c < '0' || c > '9') {
			return false;
		}
		result = result * 10 + (uint64_t)(c - '0');
	}
	if (result < minimum || result > maximum) {
		return false;
	}
	*value = result;
	*present = true;
	return true;
}

static bool boolean_argument(const json_document *document, int arguments, const char *name, bool *value) {
	int member = json_member(document, arguments, name);
	if (member == -1) {
		return true;
	}
	if (member < 0 || document->tokens[member].type != JSMN_PRIMITIVE) {
		return false;
	}
	const jsmntok_t *token = document->tokens + member;
	if (token->end - token->start == 4 && !memcmp(document->text + token->start, "true", 4)) {
		*value = true;
		return true;
	}
	if (token->end - token->start == 5 && !memcmp(document->text + token->start, "false", 5)) {
		*value = false;
		return true;
	}
	return false;
}

// cache_mutex held
static cached_property *snapshot_entry(const cached_property *entry, bool values) {
	cached_property *copy = malloc(sizeof(cached_property));
	if (!copy) {
		return NULL;
	}
	*copy = (cached_property){ copy_cached_property(entry->property, false, values), entry->revision, entry->updated, NULL };
	if (!copy->property) {
		free(copy);
		return NULL;
	}
	return copy;
}

typedef enum {
	UNTIL_NOT_BUSY,
	UNTIL_STATE,
	UNTIL_REVISION,
	UNTIL_COMPLETION
} wait_until;

static bool reserve_wait(void) {
	pthread_mutex_lock(&cache_mutex);
	bool reserved = active_waits < MCP_WAIT_LIMIT;
	if (reserved) {
		active_waits++;
	}
	pthread_mutex_unlock(&cache_mutex);
	return reserved;
}

static void release_wait(void) {
	pthread_mutex_lock(&cache_mutex);
	active_waits--;
	pthread_mutex_unlock(&cache_mutex);
}

// cache_mutex held. Returns "satisfied", "timeout", "deleted", "interrupted", or NULL when the cache failed; the entry is set for the first two.
// Each slice is bounded by a realtime deadline, so a wall-clock jump cannot extend the wait; the overall deadline is monotonic.
static const char *wait_cached(const char *device, const char *name, wait_until until, indigo_property_state state, uint64_t revision, double deadline, cached_property **found) {
	*found = NULL;
	while (true) {
		if (cache_closing) {
			return "interrupted";
		}
		if (cache_failed) {
			return NULL;
		}
		cached_property *entry = find_cached(device, name);
		if (!entry) {
			return "deleted";
		}
		indigo_property_state current = entry->property->state;
		bool satisfied = until == UNTIL_NOT_BUSY ? current != INDIGO_BUSY_STATE : until == UNTIL_STATE ? current == state : until == UNTIL_REVISION ? entry->revision > revision : entry->revision > revision && current != INDIGO_BUSY_STATE;
		double remaining = deadline - indigo_monotonic_time();
		if (satisfied || remaining <= 0) {
			*found = entry;
			return satisfied ? "satisfied" : "timeout";
		}
		struct timespec slice = wall_deadline(remaining < MCP_WAIT_SLICE ? remaining : MCP_WAIT_SLICE);
		pthread_cond_timedwait(&cache_changed, &cache_mutex, &slice);
	}
}

static void wait_property(indigo_uni_handle *handle, const json_document *document, int arguments, const char *id, int id_size) {
	static const char *const names[] = { "device", "property", "until", "state", "revision", "timeout", NULL };
	char *device = NULL, *name = NULL, *until_name = NULL, *state_name = NULL;
	uint64_t revision = 0;
	double timeout = MCP_WAIT_DEFAULT;
	bool has_revision = false, has_timeout = false;
	bool valid = known_arguments(document, arguments, names) && string_argument(document, arguments, "device", true, &device) && string_argument(document, arguments, "property", true, &name) && string_argument(document, arguments, "until", false, &until_name) && string_argument(document, arguments, "state", false, &state_name) && integer_argument(document, arguments, "revision", 0, MCP_REVISION_LIMIT, &revision, &has_revision) && number_argument(document, arguments, "timeout", 0, MCP_WAIT_MAXIMUM, false, &timeout, &has_timeout);
	wait_until until = UNTIL_NOT_BUSY;
	indigo_property_state state = INDIGO_IDLE_STATE;
	if (valid && until_name) {
		until = !strcmp(until_name, "not_busy") ? UNTIL_NOT_BUSY : !strcmp(until_name, "state") ? UNTIL_STATE : UNTIL_REVISION;
		valid = until != UNTIL_REVISION || !strcmp(until_name, "revision");
	}
	if (valid && state_name) {
		state = !strcmp(state_name, "Idle") ? INDIGO_IDLE_STATE : !strcmp(state_name, "Ok") ? INDIGO_OK_STATE : !strcmp(state_name, "Busy") ? INDIGO_BUSY_STATE : INDIGO_ALERT_STATE;
		valid = state != INDIGO_ALERT_STATE || !strcmp(state_name, "Alert");
	}
	valid = valid && (until == UNTIL_STATE) == (state_name != NULL) && (until == UNTIL_REVISION) == has_revision;
	free(until_name);
	free(state_name);
	if (!valid) {
		free(device);
		free(name);
		rpc_error(handle, 200, id, id_size, -32602, "Invalid wait_property arguments");
		return;
	}
	double start = indigo_monotonic_time();
	const char *error = NULL, *message = NULL, *outcome = NULL;
	cached_property *snapshot = NULL;
	pthread_mutex_lock(&cache_mutex);
	if (cache_closing || cache_failed) {
		error = "unavailable";
		message = "The MCP agent is shutting down or its property cache is unavailable";
	} else if (!find_cached(device, name)) {
		error = "not_found";
		message = "Property not found";
	} else if (active_waits >= MCP_WAIT_LIMIT) {
		error = "busy";
		message = "Too many concurrent waits; retry later";
	} else {
		active_waits++;
		cached_property *entry;
		outcome = wait_cached(device, name, until, state, revision, start + timeout, &entry);
		active_waits--;
		if (!outcome || (entry && !(snapshot = snapshot_entry(entry, entry->property->perm != INDIGO_WO_PERM)))) {
			error = "unavailable";
			message = "The property cache is unavailable; reload the MCP agent if this persists";
		}
	}
	pthread_mutex_unlock(&cache_mutex);
	double waited = indigo_monotonic_time() - start;
	free(device);
	free(name);
	if (error) {
		free_snapshots(snapshot);
		tool_error(handle, id, id_size, error, message);
		return;
	}
	json_buffer data = { 0 };
	append_json(&data, "{\"outcome\":");
	append_string(&data, outcome);
	append_json(&data, ",\"waited\":");
	append_seconds(&data, waited);
	append_json(&data, ",\"property\":");
	if (snapshot) {
		property_json(&data, snapshot, snapshot->property->perm != INDIGO_WO_PERM);
	} else {
		append_json(&data, "null");
	}
	append_json(&data, "}");
	free_snapshots(snapshot);
	finish_tool(handle, id, id_size, &data);
}

static void message_json(json_buffer *buffer, const mcp_message *message) {
	append_json(buffer, "{\"revision\":");
	append_unsigned(buffer, message->revision);
	append_json(buffer, ",\"timestamp\":");
	append_timestamp(buffer, message->timestamp);
	append_json(buffer, ",\"device\":");
	if (*message->device) {
		append_string(buffer, message->device);
	} else {
		append_json(buffer, "null");
	}
	append_json(buffer, ",\"property\":");
	if (*message->property) {
		append_string(buffer, message->property);
	} else {
		append_json(buffer, "null");
	}
	append_json(buffer, ",\"state\":");
	if (message->state >= 0) {
		append_string(buffer, state_text((indigo_property_state)message->state));
	} else {
		append_json(buffer, "null");
	}
	append_json(buffer, ",");
	string_field(buffer, "event", message->event == 'D' ? "define" : message->event == 'U' ? "update" : message->event == 'X' ? "delete" : "message");
	append_json(buffer, ",");
	string_field(buffer, "text", message->text);
	append_json(buffer, "}");
}

static void get_messages(indigo_uni_handle *handle, const json_document *document, int arguments, const char *id, int id_size) {
	static const char *const names[] = { "device", "since_revision", "limit", NULL };
	char *device = NULL;
	uint64_t since = 0, limit = MCP_MESSAGE_DEFAULT;
	bool has_since = false, has_limit = false;
	if (!known_arguments(document, arguments, names) || !string_argument(document, arguments, "device", false, &device) || !integer_argument(document, arguments, "since_revision", 0, MCP_REVISION_LIMIT, &since, &has_since) || !integer_argument(document, arguments, "limit", 1, MCP_MESSAGE_LIMIT, &limit, &has_limit)) {
		free(device);
		rpc_error(handle, 200, id, id_size, -32602, "Invalid get_messages arguments");
		return;
	}
	mcp_message *selected = malloc(MCP_MESSAGE_LIMIT * sizeof(mcp_message));
	if (!selected) {
		free(device);
		tool_error(handle, id, id_size, "failed", "Allocation failed");
		return;
	}
	unsigned count = 0;
	bool more = false;
	pthread_mutex_lock(&cache_mutex);
	bool closing = cache_closing;
	uint64_t latest = cache_revision, dropped = dropped_through;
	unsigned first = 0;
	if (!has_since) {
		// Newest matching messages, returned in ascending order
		unsigned matching = 0;
		first = message_count;
		for (unsigned i = message_count; i-- > 0 && matching < limit;) {
			const mcp_message *message = messages + (message_head + i) % MCP_MESSAGE_LIMIT;
			if (!device || !strcmp(message->device, device)) {
				matching++;
				first = i;
			}
		}
	}
	for (unsigned i = first; i < message_count; i++) {
		const mcp_message *message = messages + (message_head + i) % MCP_MESSAGE_LIMIT;
		if ((has_since && message->revision <= since) || (device && strcmp(message->device, device))) {
			continue;
		}
		if (count == limit) {
			more = has_since;
			break;
		}
		selected[count++] = *message;
	}
	pthread_mutex_unlock(&cache_mutex);
	free(device);
	if (closing) {
		free(selected);
		tool_error(handle, id, id_size, "unavailable", "The MCP agent is shutting down");
		return;
	}
	json_buffer data = { 0 };
	append_json(&data, "{\"messages\":[");
	for (unsigned i = 0; i < count; i++) {
		append_json(&data, i ? "," : "");
		message_json(&data, selected + i);
	}
	append_json(&data, "],\"latest_revision\":");
	append_unsigned(&data, latest);
	append_json(&data, more ? ",\"more\":true" : ",\"more\":false");
	append_json(&data, has_since && since < dropped ? ",\"truncated\":true" : ",\"truncated\":false");
	append_json(&data, has_since && since > latest ? ",\"reset\":true}" : ",\"reset\":false}");
	free(selected);
	finish_tool(handle, id, id_size, &data);
}

static char ascii_lower(char c) {
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool contains_text(const char *text, const char *query) {
	size_t size = strlen(query);
	for (; *text; text++) {
		size_t i = 0;
		while (i < size && text[i] && ascii_lower(text[i]) == ascii_lower(query[i])) {
			i++;
		}
		if (i == size) {
			return true;
		}
	}
	return false;
}

#define MATCH_DEVICE 1
#define MATCH_NAME 2
#define MATCH_LABEL 4
#define MATCH_ITEM 8

static unsigned property_matches(const indigo_property *property, const char *query) {
	unsigned matched = (contains_text(property->device, query) ? MATCH_DEVICE : 0) | (contains_text(property->name, query) ? MATCH_NAME : 0) | (contains_text(property->label, query) ? MATCH_LABEL : 0);
	for (int i = 0; i < property->count && !(matched & MATCH_ITEM); i++) {
		if (contains_text(property->items[i].name, query) || contains_text(property->items[i].label, query)) {
			matched |= MATCH_ITEM;
		}
	}
	return matched;
}

static int compare_matches(const void *a, const void *b) {
	const indigo_property *first = (*(const cached_property *const *)a)->property;
	const indigo_property *second = (*(const cached_property *const *)b)->property;
	int result = strcmp(first->device, second->device);
	return result ? result : strcmp(first->name, second->name);
}

static void find_properties(indigo_uni_handle *handle, const json_document *document, int arguments, const char *id, int id_size) {
	static const char *const names[] = { "query", "device", "limit", NULL };
	char *query = NULL, *device = NULL;
	uint64_t limit = MCP_FIND_DEFAULT;
	bool has_limit = false;
	bool valid = known_arguments(document, arguments, names) && string_argument(document, arguments, "query", true, &query) && string_argument(document, arguments, "device", false, &device) && integer_argument(document, arguments, "limit", 1, MCP_FIND_LIMIT, &limit, &has_limit);
	size_t code_points = 0;
	for (const unsigned char *p = (const unsigned char *)query; valid && *p; p++) {
		code_points += (*p & 0xc0) != 0x80;
	}
	if (!valid || code_points > MCP_QUERY_LIMIT) {
		free(query);
		free(device);
		rpc_error(handle, 200, id, id_size, -32602, "Invalid find_properties arguments");
		return;
	}
	cached_property **found = NULL;
	size_t count = 0, capacity = 0;
	bool failed = false;
	pthread_mutex_lock(&cache_mutex);
	failed = cache_failed;
	for (cached_property *entry = properties; !failed && entry; entry = entry->next) {
		if ((device && strcmp(entry->property->device, device)) || !property_matches(entry->property, query)) {
			continue;
		}
		if (count == capacity) {
			size_t size = capacity ? capacity * 2 : 64;
			cached_property **grown = realloc(found, size * sizeof(cached_property *));
			if (!grown) {
				failed = true;
				break;
			}
			found = grown;
			capacity = size;
		}
		found[count] = snapshot_entry(entry, false);
		failed = !found[count];
		count += !failed;
	}
	pthread_mutex_unlock(&cache_mutex);
	json_buffer data = { 0 };
	if (!failed) {
		qsort(found, count, sizeof(cached_property *), compare_matches);
		append_json(&data, "{\"matches\":[");
		for (size_t i = 0; i < count && i < limit; i++) {
			const indigo_property *property = found[i]->property;
			unsigned matched = property_matches(property, query);
			append_json(&data, i ? ",{" : "{");
			string_field(&data, "device", property->device);
			append_json(&data, ",");
			string_field(&data, "name", property->name);
			append_json(&data, ",");
			string_field(&data, "label", property->label);
			append_json(&data, ",");
			string_field(&data, "group", property->group);
			append_json(&data, ",");
			string_field(&data, "type", type_text(property->type));
			append_json(&data, ",");
			string_field(&data, "state", state_text(property->state));
			append_json(&data, ",");
			string_field(&data, "permission", permission_text(property->perm));
			append_json(&data, ",\"matched\":[");
			const char *fields[] = { "\"device\"", "\"name\"", "\"label\"", "\"item\"" };
			bool first = true;
			for (int field = 0; field < 4; field++) {
				if (matched & (1u << field)) {
					append_json(&data, first ? "" : ",");
					append_json(&data, fields[field]);
					first = false;
				}
			}
			append_json(&data, "],\"items\":[");
			first = true;
			for (int item = 0; item < property->count; item++) {
				if (contains_text(property->items[item].name, query) || contains_text(property->items[item].label, query)) {
					append_json(&data, first ? "{" : ",{");
					string_field(&data, "name", property->items[item].name);
					append_json(&data, ",");
					string_field(&data, "label", property->items[item].label);
					append_json(&data, "}");
					first = false;
				}
			}
			append_json(&data, "]}");
		}
		append_json(&data, count > limit ? "],\"truncated\":true}" : "],\"truncated\":false}");
	}
	for (size_t i = 0; i < count; i++) {
		free_snapshots(found[i]);
	}
	free(found);
	free(query);
	free(device);
	if (failed) {
		free(data.text);
		tool_error(handle, id, id_size, "unavailable", "The property cache is unavailable; reload the MCP agent if this persists");
		return;
	}
	finish_tool(handle, id, id_size, &data);
}

// Box-averaging reduction of interleaved 8 or 16 bit rows; partial edge blocks are averaged over their existing pixels
typedef struct {
	int width, height, channels, bin, out_width, out_height, row;
	bool wide;
	uint64_t *sums;
	unsigned char *output;
} image_binner;

static bool binner_init(image_binner *binner, int width, int height, int channels, bool wide, int max_size) {
	int longest = width > height ? width : height;
	int bin = (int)(((long long)longest + max_size - 1) / max_size);
	binner->bin = bin < 1 ? 1 : bin;
	binner->width = width;
	binner->height = height;
	binner->channels = channels;
	binner->wide = wide;
	binner->row = 0;
	binner->out_width = (width + binner->bin - 1) / binner->bin;
	binner->out_height = (height + binner->bin - 1) / binner->bin;
	binner->sums = calloc((size_t)binner->out_width * channels, sizeof(uint64_t));
	binner->output = malloc((size_t)binner->out_width * binner->out_height * channels * (wide ? 2 : 1));
	return binner->sums && binner->output;
}

static void binner_free(image_binner *binner) {
	free(binner->sums);
	free(binner->output);
	binner->sums = NULL;
	binner->output = NULL;
}

static void binner_add(image_binner *binner, const void *row) {
	int channels = binner->channels, bin = binner->bin;
	for (int x = 0; x < binner->width; x++) {
		uint64_t *sum = binner->sums + (size_t)(x / bin) * channels;
		for (int c = 0; c < channels; c++) {
			size_t index = (size_t)x * channels + c;
			sum[c] += binner->wide ? ((const uint16_t *)row)[index] : ((const uint8_t *)row)[index];
		}
	}
	binner->row++;
	if (binner->row % bin && binner->row < binner->height) {
		return;
	}
	int rows = (binner->row - 1) % bin + 1;
	size_t offset = (size_t)((binner->row - 1) / bin) * binner->out_width * channels;
	for (int x = 0; x < binner->out_width; x++) {
		int columns = x == binner->out_width - 1 ? binner->width - x * bin : bin;
		uint64_t count = (uint64_t)rows * columns;
		for (int c = 0; c < channels; c++) {
			size_t index = (size_t)x * channels + c;
			uint64_t value = (binner->sums[index] + count / 2) / count;
			if (binner->wide) {
				((uint16_t *)binner->output)[offset + index] = (uint16_t)value;
			} else {
				binner->output[offset + index] = (uint8_t)value;
			}
			binner->sums[index] = 0;
		}
	}
}

typedef struct {
	int width, height, channels, bits;
	int out_width, out_height, bin;
	bool resampled, stretched;
	unsigned char *jpeg;
	unsigned long jpeg_size;
	const char *error;
	const char *message;
} image_conversion;

static void image_failure(image_conversion *result, const char *error, const char *message) {
	result->error = error;
	result->message = message;
}

static void encode_preview(image_conversion *result, image_binner *binner, bool stretch) {
	void *jpeg = NULL;
	unsigned long size = 0;
	const ccd_jpeg_stretch_params_t *normal = ccd_jpeg_stretch_params_lut + CCD_JPEG_STRETCH_NORMAL;
	indigo_raw_to_jpeg_with_quality(agent_device, binner->output, binner->out_width, binner->out_height, binner->channels * (binner->wide ? 16 : 8), NULL, &jpeg, &size, NULL, NULL, stretch ? normal->target_background : 0, stretch ? normal->clipping_point : 0, 0, MCP_IMAGE_QUALITY);
	if (!jpeg) {
		image_failure(result, "failed", "JPEG encoding failed");
		return;
	}
	result->jpeg = jpeg;
	result->jpeg_size = size;
	result->out_width = binner->out_width;
	result->out_height = binner->out_height;
	result->stretched = stretch;
}

// INDIGO RAW is shown with the CCD default (Normal) stretch; Bayer mosaics are shown as luminance
static void convert_raw(const unsigned char *data, long size, int max_size, image_conversion *result) {
	indigo_raw_header header;
	if (size < (long)sizeof(header)) {
		image_failure(result, "invalid_image", "RAW data is shorter than its header");
		return;
	}
	memcpy(&header, data, sizeof(header));
	result->channels = header.signature == INDIGO_RAW_RGB24 || header.signature == INDIGO_RAW_RGB48 ? 3 : 1;
	result->bits = header.signature == INDIGO_RAW_MONO16 || header.signature == INDIGO_RAW_RGB48 ? 16 : 8;
	if (header.signature != INDIGO_RAW_MONO8 && header.signature != INDIGO_RAW_MONO16 && header.signature != INDIGO_RAW_RGB24 && header.signature != INDIGO_RAW_RGB48) {
		image_failure(result, "unsupported_format", "Unsupported RAW pixel type; MONO8, MONO16, RGB24 and RGB48 are supported");
		return;
	}
	if (!indigo_validate_raw_image(data, size)) {
		image_failure(result, "invalid_image", "Malformed RAW image");
		return;
	}
	result->width = (int)header.width;
	result->height = (int)header.height;
	image_binner binner;
	if (!binner_init(&binner, result->width, result->height, result->channels, result->bits == 16, max_size)) {
		binner_free(&binner);
		image_failure(result, "failed", "Allocation failed");
		return;
	}
	size_t stride = (size_t)result->width * result->channels * (result->bits / 8);
	for (int y = 0; y < result->height; y++) {
		binner_add(&binner, data + sizeof(header) + (size_t)y * stride);
	}
	result->bin = binner.bin;
	result->resampled = binner.bin > 1;
	encode_preview(result, &binner, true);
	binner_free(&binner);
}

typedef struct {
	struct jpeg_decompress_struct pub;
	struct jpeg_error_mgr manager;
	jmp_buf error;
	unsigned char *row;
	image_binner binner;
} mcp_jpeg_decoder;

static void jpeg_error_exit(j_common_ptr cinfo) {
	longjmp(((mcp_jpeg_decoder *)cinfo)->error, 1);
}

static void jpeg_decoder_free(mcp_jpeg_decoder *decoder) {
	jpeg_destroy_decompress(&decoder->pub);
	binner_free(&decoder->binner);
	free(decoder->row);
	free(decoder);
}

// A JPEG within max_size and the output limit is returned unchanged; otherwise it is decoded with DCT scaling, box-averaged and encoded without stretch
static void convert_jpeg(const unsigned char *data, long size, int max_size, image_conversion *result) {
	mcp_jpeg_decoder *decoder = calloc(1, sizeof(mcp_jpeg_decoder));
	if (!decoder) {
		image_failure(result, "failed", "Allocation failed");
		return;
	}
	decoder->pub.err = jpeg_std_error(&decoder->manager);
	decoder->manager.error_exit = jpeg_error_exit;
	if (setjmp(decoder->error)) {
		jpeg_decoder_free(decoder);
		image_failure(result, "invalid_image", "Malformed JPEG data");
		return;
	}
	jpeg_create_decompress(&decoder->pub);
	jpeg_mem_src(&decoder->pub, (unsigned char *)data, (unsigned long)size);
	if (jpeg_read_header(&decoder->pub, TRUE) != JPEG_HEADER_OK) {
		jpeg_decoder_free(decoder);
		image_failure(result, "invalid_image", "Malformed JPEG data");
		return;
	}
	J_COLOR_SPACE space = decoder->pub.jpeg_color_space;
	result->width = (int)decoder->pub.image_width;
	result->height = (int)decoder->pub.image_height;
	result->channels = space == JCS_GRAYSCALE ? 1 : 3;
	result->bits = 8;
	if (decoder->pub.image_width > MCP_IMAGE_DIMENSION_LIMIT || decoder->pub.image_height > MCP_IMAGE_DIMENSION_LIMIT || (space != JCS_GRAYSCALE && space != JCS_YCbCr && space != JCS_RGB)) {
		jpeg_decoder_free(decoder);
		image_failure(result, "unsupported_format", "Unsupported JPEG dimensions or color space");
		return;
	}
	// libjpeg keeps a full-size coefficient buffer for progressive and multi-scan images whatever the scale, so the declared size is bounded before decoding
	uint64_t decoded = (uint64_t)decoder->pub.image_width * decoder->pub.image_height * (uint64_t)decoder->pub.num_components * (jpeg_has_multiple_scans(&decoder->pub) ? sizeof(JCOEF) : 1);
	if (decoded > (uint64_t)MCP_IMAGE_SOURCE_LIMIT) {
		jpeg_decoder_free(decoder);
		image_failure(result, "too_large", "The JPEG image is too large to decode");
		return;
	}
	if (result->width <= max_size && result->height <= max_size && size <= MCP_IMAGE_OUTPUT_LIMIT) {
		jpeg_decoder_free(decoder);
		result->jpeg = malloc((size_t)size);
		if (!result->jpeg) {
			image_failure(result, "failed", "Allocation failed");
			return;
		}
		memcpy(result->jpeg, data, (size_t)size);
		result->jpeg_size = (unsigned long)size;
		result->out_width = result->width;
		result->out_height = result->height;
		result->bin = 1;
		return;
	}
	int longest = result->width > result->height ? result->width : result->height;
	unsigned denominator = 1;
	while (denominator < 8 && (longest + (int)denominator - 1) / (int)denominator > max_size) {
		denominator *= 2;
	}
	decoder->pub.scale_num = 1;
	decoder->pub.scale_denom = denominator;
	decoder->pub.out_color_space = result->channels == 1 ? JCS_GRAYSCALE : JCS_RGB;
	jpeg_start_decompress(&decoder->pub);
	int width = (int)decoder->pub.output_width, height = (int)decoder->pub.output_height, components = decoder->pub.output_components;
	if (!binner_init(&decoder->binner, width, height, components, false, max_size) || !(decoder->row = malloc((size_t)width * components))) {
		jpeg_decoder_free(decoder);
		image_failure(result, "failed", "Allocation failed");
		return;
	}
	while (decoder->pub.output_scanline < decoder->pub.output_height) {
		JSAMPROW row = decoder->row;
		if (jpeg_read_scanlines(&decoder->pub, &row, 1) != 1) {
			jpeg_decoder_free(decoder);
			image_failure(result, "invalid_image", "Malformed JPEG data");
			return;
		}
		binner_add(&decoder->binner, decoder->row);
	}
	jpeg_finish_decompress(&decoder->pub);
	result->bin = (int)denominator * decoder->binner.bin;
	result->resampled = true;
	encode_preview(result, &decoder->binner, false);
	jpeg_decoder_free(decoder);
}

// cache_mutex held. Snapshots of the statistics agents publish about the device: its own, and those of agents whose FILTER_CCD_LIST selects it.
static bool collect_statistics(const char *device, cached_property **list) {
	cached_property **tail = list;
	for (cached_property *entry = properties; entry; entry = entry->next) {
		const indigo_property *property = entry->property;
		if (property->type != INDIGO_NUMBER_VECTOR || property->perm == INDIGO_WO_PERM || (strcmp(property->name, AGENT_IMAGER_STATS_PROPERTY_NAME) && strcmp(property->name, AGENT_GUIDER_STATS_PROPERTY_NAME))) {
			continue;
		}
		bool related = !strcmp(property->device, device);
		cached_property *selection = related ? NULL : find_cached(property->device, FILTER_CCD_LIST_PROPERTY_NAME);
		for (int i = 0; selection && selection->property->type == INDIGO_SWITCH_VECTOR && i < selection->property->count; i++) {
			related |= selection->property->items[i].sw.value && !strcmp(selection->property->items[i].name, device);
		}
		if (related) {
			if (!(*tail = snapshot_entry(entry, true))) {
				return false;
			}
			tail = &(*tail)->next;
		}
	}
	return true;
}

static void get_image(indigo_uni_handle *handle, const json_document *document, int arguments, const char *id, int id_size) {
	static const char *const names[] = { "device", "property", "item", "max_size", NULL };
	char *device = NULL, *name = NULL, *item_name = NULL;
	uint64_t max_size = MCP_IMAGE_SIZE_DEFAULT;
	bool has_max_size = false;
	if (!known_arguments(document, arguments, names) || !string_argument(document, arguments, "device", true, &device) || !string_argument(document, arguments, "property", true, &name) || !string_argument(document, arguments, "item", false, &item_name) || !integer_argument(document, arguments, "max_size", MCP_IMAGE_SIZE_MIN, MCP_IMAGE_SIZE_MAX, &max_size, &has_max_size)) {
		free(device);
		free(name);
		free(item_name);
		rpc_error(handle, 200, id, id_size, -32602, "Invalid get_image arguments");
		return;
	}
	const char *error = NULL, *message = NULL;
	indigo_property *key = NULL;
	cached_property *statistics = NULL;
	uint64_t revision = 0;
	double updated = 0;
	pthread_mutex_lock(&cache_mutex);
	cached_property *entry = cache_closing || cache_failed ? NULL : find_cached(device, name);
	indigo_item *item = NULL;
	for (int i = 0; entry && i < entry->property->count && !item; i++) {
		if (!item_name || !strcmp(entry->property->items[i].name, item_name)) {
			item = entry->property->items + i;
		}
	}
	if (cache_closing || cache_failed) {
		error = "unavailable";
		message = "The MCP agent is shutting down or its property cache is unavailable";
	} else if (!entry) {
		error = "not_found";
		message = "Property not found";
	} else if (entry->property->type != INDIGO_BLOB_VECTOR) {
		error = "invalid_type";
		message = "Property is not a BLOB vector";
	} else if (entry->property->perm == INDIGO_WO_PERM) {
		error = "not_ready";
		message = "Write-only BLOB properties have no readable content";
	} else if (!item) {
		error = "not_found";
		message = "BLOB item not found";
	} else if (entry->property->state != INDIGO_OK_STATE || (!*item->blob.url && !item->blob.size)) {
		error = "not_ready";
		message = "The BLOB has no content in Ok state yet; wait until the property is Ok, for example with wait_property";
	} else if (!(key = calloc(1, sizeof(indigo_property) + sizeof(indigo_item))) || !collect_statistics(device, &statistics)) {
		error = "failed";
		message = "Allocation failed";
	} else {
		INDIGO_COPY_NAME(key->device, entry->property->device);
		INDIGO_COPY_NAME(key->name, entry->property->name);
		key->type = INDIGO_BLOB_VECTOR;
		key->count = key->allocated_count = 1;
		key->items[0] = *item;
		key->items[0].blob.value = NULL;
		revision = entry->revision;
		updated = entry->updated;
	}
	pthread_mutex_unlock(&cache_mutex);
	free(device);
	free(name);
	free(item_name);
	if (!error && pthread_mutex_trylock(&image_mutex)) {
		error = "busy";
		message = "Another image conversion is running; retry later";
	}
	if (error) {
		free(key);
		free_snapshots(statistics);
		tool_error(handle, id, id_size, error, message);
		return;
	}
	indigo_item copy = { 0 };
	image_conversion result = { 0 };
	indigo_blob_entry *blob = indigo_acquire_blob_by_name(key, key->items);
	if (!blob) {
		image_failure(&result, "unavailable", "No BLOB content is registered for this item; the server caches the content of Ok read-only BLOB updates only when BLOB caching is enabled");
	} else {
		// The content is copied under the entry mutex after the size check, so the bound holds even if the BLOB grows meanwhile
		pthread_mutex_lock(&blob->mutext);
		long registered = blob->size;
		if (registered > MCP_IMAGE_SOURCE_LIMIT) {
			image_failure(&result, "too_large", "The source image exceeds the size limit of get_image");
		} else if (registered > 0) {
			copy = key->items[0];
			copy.blob.url[0] = 0;
			INDIGO_COPY_NAME(copy.blob.format, blob->format);
			copy.blob.value = malloc((size_t)registered);
			if (copy.blob.value) {
				memcpy(copy.blob.value, blob->content, (size_t)registered);
				copy.blob.size = registered;
			} else {
				image_failure(&result, "failed", "Allocation failed");
			}
		}
		pthread_mutex_unlock(&blob->mutext);
		if (!result.error && registered <= 0) {
			// No local content: the snapshot provides the URL of an external BLOB
			if (!indigo_snapshot_blob(blob, &copy)) {
				image_failure(&result, "failed", "Allocation failed");
			} else if (copy.blob.size > MCP_IMAGE_SOURCE_LIMIT) {
				free(copy.blob.value);
				copy.blob.value = NULL;
				image_failure(&result, "too_large", "The source image exceeds the size limit of get_image");
			}
		}
		indigo_release_blob(blob);
	}
	if (!result.error && copy.blob.size == 0 && *copy.blob.url) {
		if (key->items[0].blob.size > MCP_IMAGE_SOURCE_LIMIT) {
			image_failure(&result, "too_large", "The source image exceeds the size limit of get_image");
		} else if (!indigo_populate_http_blob_item(&copy)) {
			image_failure(&result, "unavailable", "The external BLOB could not be downloaded");
		}
	}
	char format[INDIGO_NAME_SIZE];
	copy_utf8(format, sizeof(format), copy.blob.format);
	if (!result.error && copy.blob.size > MCP_IMAGE_SOURCE_LIMIT) {
		image_failure(&result, "too_large", "The source image exceeds the size limit of get_image");
	} else if (!result.error && (copy.blob.size <= 0 || !copy.blob.value)) {
		image_failure(&result, "not_ready", "The BLOB content is empty");
	} else if (!result.error && !strcasecmp(format, ".raw")) {
		convert_raw(copy.blob.value, copy.blob.size, (int)max_size, &result);
	} else if (!result.error && (!strcasecmp(format, ".jpeg") || !strcasecmp(format, ".jpg"))) {
		convert_jpeg(copy.blob.value, copy.blob.size, (int)max_size, &result);
	} else if (!result.error) {
		image_failure(&result, "unsupported_format", "Unsupported image format; get_image supports INDIGO RAW (.raw) and JPEG (.jpeg, .jpg). Select CCD_IMAGE_FORMAT RAW or use CCD_PREVIEW_IMAGE; FITS, XISF and TIFF are not supported");
	}
	if (!result.error && result.jpeg_size > MCP_IMAGE_OUTPUT_LIMIT) {
		image_failure(&result, "too_large", "The preview exceeds the output size limit; request a smaller max_size");
	}
	char *base64 = NULL;
	if (!result.error && !(base64 = malloc(((result.jpeg_size + 2) / 3) * 4 + 2))) {
		image_failure(&result, "failed", "Allocation failed");
	}
	if (!result.error) {
		base64_encode((unsigned char *)base64, result.jpeg, (long)result.jpeg_size);
	}
	free(copy.blob.value);
	free(result.jpeg);
	pthread_mutex_unlock(&image_mutex);
	if (result.error) {
		free(key);
		free(base64);
		free_snapshots(statistics);
		tool_error(handle, id, id_size, result.error, result.message);
		return;
	}
	json_buffer data = { 0 };
	append_json(&data, "{");
	string_field(&data, "device", key->device);
	append_json(&data, ",");
	string_field(&data, "property", key->name);
	append_json(&data, ",");
	string_field(&data, "item", key->items[0].name);
	append_json(&data, ",\"revision\":");
	append_unsigned(&data, revision);
	append_json(&data, ",\"updated\":");
	append_timestamp(&data, updated);
	append_json(&data, ",\"source\":{");
	string_field(&data, "format", format);
	char numbers[256];
	snprintf(numbers, sizeof(numbers), ",\"bytes\":%ld,\"width\":%d,\"height\":%d,\"channels\":%d,\"bits\":%d},\"image\":{\"mime_type\":\"image/jpeg\",\"width\":%d,\"height\":%d,\"bytes\":%lu,\"bin\":%d,\"resampled\":%s,\"stretched\":%s},\"statistics\":[", copy.blob.size, result.width, result.height, result.channels, result.bits, result.out_width, result.out_height, result.jpeg_size, result.bin, result.resampled ? "true" : "false", result.stretched ? "true" : "false");
	append_json(&data, numbers);
	for (cached_property *entry = statistics; entry; entry = entry->next) {
		const indigo_property *property = entry->property;
		append_json(&data, entry == statistics ? "{" : ",{");
		string_field(&data, "device", property->device);
		append_json(&data, ",");
		string_field(&data, "property", property->name);
		append_json(&data, ",");
		string_field(&data, "state", state_text(property->state));
		append_json(&data, ",\"revision\":");
		append_unsigned(&data, entry->revision);
		append_json(&data, ",\"updated\":");
		append_timestamp(&data, entry->updated);
		append_json(&data, ",\"items\":{");
		for (int i = 0; i < property->count; i++) {
			append_json(&data, i ? "," : "");
			append_string(&data, property->items[i].name);
			append_json(&data, ":");
			append_number(&data, property->items[i].number.value);
		}
		append_json(&data, "}}");
	}
	append_json(&data, "]}");
	free(key);
	free_snapshots(statistics);
	json_buffer response = { 0 };
	append_json(&response, "{\"content\":[{\"type\":\"text\",\"text\":");
	append_string(&response, data.failed ? "" : data.text);
	append_json(&response, "},{\"type\":\"image\",\"data\":\"");
	append_json(&response, base64);
	append_json(&response, "\",\"mimeType\":\"image/jpeg\"}],\"structuredContent\":");
	append_json(&response, data.failed ? "" : data.text);
	append_json(&response, "}");
	free(base64);
	if (data.failed || response.failed) {
		tool_error(handle, id, id_size, "failed", "Unable to serialize the result");
	} else {
		rpc_reply(handle, 200, id, id_size, "result", response.text);
	}
	free(data.text);
	free(response.text);
}

static bool own_device(const char *device) {
	size_t size = strlen(MCP_AGENT_NAME);
	return !strncmp(device, MCP_AGENT_NAME, size) && (!device[size] || !strncmp(device + size, " @ ", 3));
}

static bool glob_match(const char *pattern, size_t size, const char *text) {
	size_t position = 0, star = SIZE_MAX;
	const char *mark = NULL;
	while (*text) {
		if (position < size && pattern[position] == '*') {
			star = position++;
			mark = text;
		} else if (position < size && pattern[position] == *text) {
			position++;
			text++;
		} else if (star != SIZE_MAX) {
			position = star + 1;
			text = ++mark;
		} else {
			return false;
		}
	}
	while (position < size && pattern[position] == '*') {
		position++;
	}
	return position == size;
}

// Entries are DEVICE.PROPERTY separated by ';' or newline, split at the last '.'; '*' matches any sequence. Returns false with the first invalid entry.
static bool scan_rules(const char *list, const char *device, const char *property, bool *matched, int *entries, char *bad, size_t bad_size) {
	int count = 0;
	if (matched) {
		*matched = false;
	}
	for (const char *cursor = list ? list : ""; *cursor;) {
		const char *end = cursor;
		while (*end && *end != ';' && *end != '\n') {
			end++;
		}
		const char *first = cursor, *last = end;
		cursor = *end ? end + 1 : end;
		while (first < last && (*first == ' ' || *first == '\t' || *first == '\r')) {
			first++;
		}
		while (last > first && (last[-1] == ' ' || last[-1] == '\t' || last[-1] == '\r')) {
			last--;
		}
		if (first == last) {
			continue;
		}
		const char *dot = last - 1;
		while (dot > first && *dot != '.') {
			dot--;
		}
		bool valid = ++count <= MCP_RULE_LIMIT && *dot == '.' && dot > first && dot + 1 < last;
		for (const char *c = dot + 1; valid && c < last; c++) {
			valid = (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '*';
		}
		if (!valid) {
			if (bad && bad_size) {
				size_t size = (size_t)(last - first) < bad_size - 1 ? (size_t)(last - first) : bad_size - 1;
				memcpy(bad, first, size);
				bad[size] = 0;
			}
			return false;
		}
		if (matched && !*matched && device && property) {
			*matched = glob_match(first, (size_t)(dot - first), device) && glob_match(dot + 1, (size_t)(last - dot - 1), property);
		}
	}
	if (entries) {
		*entries = count;
	}
	return true;
}

// Returns the error code of a refused write and its message, or NULL when the write is allowed
static const char *write_refusal(const char *device, const char *property, const char **message) {
	bool allowed = false, denied = false;
	int allow_entries = 0;
	pthread_mutex_lock(&access_mutex);
	bool read_only = access_read_only;
	scan_rules(access_allow, device, property, &allowed, &allow_entries, NULL, 0);
	scan_rules(access_deny, device, property, &denied, NULL, NULL, 0);
	pthread_mutex_unlock(&access_mutex);
	if (read_only) {
		*message = "Writes are disabled by X_MCP_ACCESS.READ_ONLY of the MCP Agent";
		return "read_only";
	}
	if (own_device(device)) {
		*message = "The MCP Agent's own properties cannot be changed through MCP";
		return "access_denied";
	}
	if ((allow_entries && !allowed) || denied) {
		*message = "The write is refused by X_MCP_WRITE_RULES of the MCP Agent";
		return "access_denied";
	}
	return NULL;
}

static void set_property(indigo_uni_handle *handle, const json_document *document, int arguments, const char *id, int id_size) {
	int device = json_member(document, arguments, "device");
	int name = json_member(document, arguments, "property");
	int items = json_member(document, arguments, "items");
	int token = json_member(document, arguments, "token");
	int wait = json_member(document, arguments, "wait");
	double wait_time = 0;
	bool has_wait = false;
	if (device < 0 || name < 0 || document->tokens[device].type != JSMN_STRING || document->tokens[name].type != JSMN_STRING || document->tokens[device].start == document->tokens[device].end || document->tokens[name].start == document->tokens[name].end || items < 0 || document->tokens[items].type != JSMN_OBJECT || !document->tokens[items].size || token == -2 || (token >= 0 && document->tokens[token].type != JSMN_STRING) || wait == -2 || !number_argument(document, arguments, "wait", 0, MCP_WAIT_MAXIMUM, true, &wait_time, &has_wait)) {
		rpc_error(handle, 200, id, id_size, -32602, "Invalid set_property arguments");
		return;
	}
	for (int i = arguments + 1; i < document->count && document->tokens[i].start < document->tokens[arguments].end;) {
		if (!token_is(document, i, "device") && !token_is(document, i, "property") && !token_is(document, i, "items") && !token_is(document, i, "token") && !token_is(document, i, "wait")) {
			rpc_error(handle, 200, id, id_size, -32602, "Unknown set_property argument");
			return;
		}
		int end = token_end(document, i + 1);
		i += 2;
		while (i < document->count && document->tokens[i].start < end) {
			i++;
		}
	}
	indigo_token access_token = 0;
	if (token >= 0) {
		char *text = decode_string(document, token);
		bool valid = text && *text && strlen(text) <= 16;
		for (const char *p = text; valid && *p; p++) {
			unsigned c = (unsigned char)*p;
			if (c >= '0' && c <= '9') {
				c -= '0';
			} else if (c >= 'a' && c <= 'f') {
				c -= 'a' - 10;
			} else if (c >= 'A' && c <= 'F') {
				c -= 'A' - 10;
			} else {
				valid = false;
				break;
			}
			access_token = (access_token << 4) | c;
		}
		free(text);
		if (!valid) {
			rpc_error(handle, 200, id, id_size, -32602, "Invalid token");
			return;
		}
	}
	char *device_name = decode_string(document, device);
	char *property_name = decode_string(document, name);
	if (!device_name || !property_name) {
		free(device_name);
		free(property_name);
		rpc_error(handle, 200, id, id_size, -32602, "Invalid set_property arguments");
		return;
	}
	const char *refusal_message = NULL;
	const char *refusal = write_refusal(device_name, property_name, &refusal_message);
	if (refusal) {
		free(device_name);
		free(property_name);
		tool_error(handle, id, id_size, refusal, refusal_message);
		return;
	}
	indigo_property *schema = NULL;
	uint64_t baseline = 0;
	pthread_mutex_lock(&cache_mutex);
	if (!cache_failed) {
		cached_property *entry = find_cached(device_name, property_name);
		if (entry) {
			schema = copy_cached_property(entry->property, false, false);
			baseline = entry->revision;
		}
	}
	pthread_mutex_unlock(&cache_mutex);
	if (!schema || (schema->perm != INDIGO_RW_PERM && schema->perm != INDIGO_WO_PERM) || (schema->type != INDIGO_TEXT_VECTOR && schema->type != INDIGO_NUMBER_VECTOR && schema->type != INDIGO_SWITCH_VECTOR)) {
		free_cached_property(schema);
		free(device_name);
		free(property_name);
		tool_result(handle, id, id_size, NULL, "Property is unavailable, read-only, or has an unsupported write type");
		return;
	}
	indigo_property *request = calloc(1, sizeof(indigo_property) + (size_t)document->tokens[items].size * sizeof(indigo_item));
	if (!request) {
		free_cached_property(schema);
		free(device_name);
		free(property_name);
		rpc_error(handle, 200, id, id_size, -32603, "Allocation failed");
		return;
	}
	memcpy(request, schema, sizeof(indigo_property));
	request->allocated_count = document->tokens[items].size;
	request->count = 0;
	request->access_token = access_token;
	bool valid = true;
	for (int i = items + 1; valid && i < document->count && document->tokens[i].start < document->tokens[items].end;) {
		indigo_item *source = NULL;
		for (int j = 0; j < schema->count; j++) {
			if (token_is(document, i, schema->items[j].name)) {
				source = schema->items + j;
				break;
			}
		}
		if (!source) {
			valid = false;
			break;
		}
		for (int j = 0; j < request->count; j++) {
			if (!strcmp(request->items[j].name, source->name)) {
				valid = false;
			}
		}
		indigo_item *item = request->items + request->count++;
		*item = *source;
		if (request->type == INDIGO_TEXT_VECTOR) {
			char *text = decode_string(document, i + 1);
			if (!text) {
				valid = false;
			} else {
				INDIGO_COPY_VALUE(item->text.value, text);
				item->text.length = (long)strlen(text) + 1;
				if (item->text.length > INDIGO_VALUE_SIZE) {
					item->text.long_value = text;
				} else {
					free(text);
				}
			}
		} else if (request->type == INDIGO_NUMBER_VECTOR) {
			valid = numeric_value(document, i + 1, &item->number.value) && valid;
			item->number.target = item->number.value;
		} else {
			const jsmntok_t *value = document->tokens + i + 1;
			bool on = value->type == JSMN_PRIMITIVE && value->end - value->start == 4 && !memcmp(document->text + value->start, "true", 4);
			bool off = value->type == JSMN_PRIMITIVE && value->end - value->start == 5 && !memcmp(document->text + value->start, "false", 5);
			valid = valid && (on || off);
			item->sw.value = item->sw.target = on;
		}
		int end = token_end(document, i + 1);
		i += 2;
		while (i < document->count && document->tokens[i].start < end) {
			i++;
		}
	}
	free_cached_property(schema);
	if (!valid || (has_wait && !reserve_wait())) {
		free_cached_property(request);
		free(device_name);
		free(property_name);
		if (valid) {
			tool_error(handle, id, id_size, "busy", "Too many concurrent waits; retry later");
		} else {
			rpc_error(handle, 200, id, id_size, -32602, "Invalid or duplicate property item");
		}
		return;
	}
	pthread_mutex_lock(&service_mutex);
	unsigned slot = 0;
	while (slot < MCP_REQUEST_LIMIT && dispatch_active[slot]) {
		slot++;
	}
	assert(slot < MCP_REQUEST_LIMIT);
	dispatch_threads[slot] = pthread_self();
	dispatch_active[slot] = true;
	pthread_mutex_unlock(&service_mutex);
	indigo_result result = indigo_change_property(&agent_client, request);
	pthread_mutex_lock(&service_mutex);
	dispatch_active[slot] = false;
	pthread_mutex_unlock(&service_mutex);
	free_cached_property(request);
	if (result != INDIGO_OK || !has_wait) {
		if (has_wait) {
			release_wait();
		}
		free(device_name);
		free(property_name);
		if (result == INDIGO_OK) {
			tool_result(handle, id, id_size, "{\"dispatched\":true,\"completion\":\"not_confirmed\"}", NULL);
		} else {
			tool_result(handle, id, id_size, NULL, "Bus dispatch failed");
		}
		return;
	}
	cached_property *snapshot = NULL;
	pthread_mutex_lock(&cache_mutex);
	cached_property *entry;
	const char *outcome = wait_cached(device_name, property_name, UNTIL_COMPLETION, INDIGO_IDLE_STATE, baseline, indigo_monotonic_time() + wait_time, &entry);
	bool failed = !outcome || (entry && !(snapshot = snapshot_entry(entry, entry->property->perm != INDIGO_WO_PERM)));
	active_waits--;
	pthread_mutex_unlock(&cache_mutex);
	free(device_name);
	free(property_name);
	if (failed) {
		free_snapshots(snapshot);
		tool_error(handle, id, id_size, "unavailable", "The request was dispatched, but the property cache is unavailable");
		return;
	}
	json_buffer data = { 0 };
	append_json(&data, "{\"dispatched\":true,\"completion\":");
	append_string(&data, !strcmp(outcome, "satisfied") ? "finished" : outcome);
	append_json(&data, ",\"baseline_revision\":");
	append_unsigned(&data, baseline);
	append_json(&data, ",\"property\":");
	if (snapshot) {
		property_json(&data, snapshot, snapshot->property->perm != INDIGO_WO_PERM);
	} else {
		append_json(&data, "null");
	}
	append_json(&data, "}");
	free_snapshots(snapshot);
	finish_tool(handle, id, id_size, &data);
}

static void call_tool(indigo_uni_handle *handle, const json_document *document, int params, const char *id, int id_size) {
	int name = json_member(document, params, "name");
	int arguments = json_member(document, params, "arguments");
	if (token_is(document, name, "get_help")) {
		help_reply(handle, document, arguments, id, id_size, true);
		return;
	}
	if (token_is(document, name, "set_property")) {
		set_property(handle, document, arguments, id, id_size);
		return;
	}
	if (token_is(document, name, "wait_property")) {
		wait_property(handle, document, arguments, id, id_size);
		return;
	}
	if (token_is(document, name, "get_messages")) {
		get_messages(handle, document, arguments, id, id_size);
		return;
	}
	if (token_is(document, name, "get_image")) {
		get_image(handle, document, arguments, id, id_size);
		return;
	}
	if (token_is(document, name, "find_properties")) {
		find_properties(handle, document, arguments, id, id_size);
		return;
	}
	bool devices = token_is(document, name, "list_devices");
	bool list = token_is(document, name, "list_properties");
	bool get = token_is(document, name, "get_property");
	if (!devices && !list && !get) {
		rpc_error(handle, 200, id, id_size, -32602, "Unknown tool");
		return;
	}
	int device = json_member(document, arguments, "device");
	int property = json_member(document, arguments, "property");
	bool compact = false;
	if (!only_arguments(document, arguments, !devices, get, list) || (list && !boolean_argument(document, arguments, "compact", &compact)) || (!devices && (device < 0 || document->tokens[device].type != JSMN_STRING || document->tokens[device].start == document->tokens[device].end)) || (get && (property < 0 || document->tokens[property].type != JSMN_STRING || document->tokens[property].start == document->tokens[property].end))) {
		rpc_error(handle, 200, id, id_size, -32602, "Invalid tool arguments");
		return;
	}
	cached_property *snapshot = NULL;
	cached_property **tail = &snapshot;
	pthread_mutex_lock(&cache_mutex);
	bool failed = cache_failed;
	for (cached_property *entry = properties; !failed && entry; entry = entry->next) {
		if ((get && entry->property->perm == INDIGO_WO_PERM) || (!devices && !token_is(document, device, entry->property->device)) || (get && !token_is(document, property, entry->property->name))) {
			continue;
		}
		bool duplicate = false;
		if (devices) {
			for (cached_property *other = snapshot; other; other = other->next) {
				if (!strcmp(other->property->device, entry->property->device)) {
					duplicate = true;
					break;
				}
			}
		}
		if (duplicate) {
			continue;
		}
		cached_property *copy = malloc(sizeof(cached_property));
		if (!copy) {
			failed = true;
			break;
		}
		indigo_property header = *entry->property;
		header.count = 0;
		*copy = (cached_property){ copy_cached_property(devices ? &header : entry->property, false, get), entry->revision, entry->updated, NULL };
		*tail = copy;
		tail = &copy->next;
		failed = copy->property == NULL;
	}
	pthread_mutex_unlock(&cache_mutex);
	json_buffer data = { 0 };
	if (!failed && (devices || snapshot)) {
		if (!get) {
			append_json(&data, devices ? "{\"devices\":[" : "{\"properties\":[");
		}
		bool first = true;
		for (cached_property *entry = snapshot; entry; entry = entry->next) {
			append_json(&data, first ? "" : ",");
			if (devices) {
				append_json(&data, "{");
				string_field(&data, "name", entry->property->device);
				append_json(&data, "}");
			} else if (compact) {
				compact_property_json(&data, entry->property);
			} else {
				property_json(&data, entry, get);
			}
			first = false;
		}
		if (!get) {
			append_json(&data, "]}");
		}
	}
	tool_result(handle, id, id_size, data.text, failed || data.failed ? "Unable to serialize property snapshot; reload the MCP agent if its cache is unavailable." : !devices && !snapshot ? (get ? "Property not found" : "Device not found") : NULL);
	free(data.text);
	free_snapshots(snapshot);
}

static void process_rpc(indigo_uni_handle *handle, const char *body, size_t size, const char *version) {
	json_document document = { .text = body };
	jsmn_parser parser;
	jsmn_init(&parser);
	document.count = valid_utf8((const unsigned char *)body, size) ? jsmn_parse(&parser, body, size, document.tokens, MCP_TOKEN_LIMIT) : -1;
	int next;
	if (document.count <= 0 || token_begin(&document, 0) != skip_space(body, 0, (int)size) || !valid_value(&document, 0, 0, &next) || next != document.count || skip_space(body, token_end(&document, 0), (int)size) != (int)size) {
		rpc_error(handle, 400, "null", 4, -32700, "Parse error");
		return;
	}
	int id = json_member(&document, 0, "id");
	int method = json_member(&document, 0, "method");
	int params = json_member(&document, 0, "params");
	int jsonrpc = json_member(&document, 0, "jsonrpc");
	bool valid_id = id == -1;
	if (id >= 0) {
		const jsmntok_t *token = document.tokens + id;
		valid_id = token->type == JSMN_STRING;
		if (token->type == JSMN_PRIMITIVE) {
			int i = token->start + (body[token->start] == '-');
			while (i < token->end && body[i] >= '0' && body[i] <= '9') {
				i++;
			}
			valid_id = i == token->end;
		}
		valid_id = valid_id && token_end(&document, id) - token_begin(&document, id) <= 256;
	}
	if (!token_is(&document, jsonrpc, "2.0") || method < 0 || document.tokens[method].type != JSMN_STRING || !valid_id || id == -2 || params == -2 || (params >= 0 && document.tokens[params].type != JSMN_OBJECT)) {
		rpc_error(handle, 400, "null", 4, -32600, "Invalid request");
		return;
	}
	const char *id_text = id >= 0 ? body + token_begin(&document, id) : "null";
	int id_size = id >= 0 ? token_end(&document, id) - token_begin(&document, id) : 4;
	bool initialize = token_is(&document, method, "initialize");
	bool ping = token_is(&document, method, "ping");
	if ((*version && strcmp(version, MCP_VERSION)) || (!*version && !initialize && !ping)) {
		rpc_error(handle, 400, id_text, id_size, -32600, "Unsupported protocol version");
		return;
	}
	if (id == -1) {
		if (initialize || ping || token_is(&document, method, "tools/list") || token_is(&document, method, "tools/call") || token_is(&document, method, "resources/list") || token_is(&document, method, "resources/read")) {
			rpc_error(handle, 400, "null", 4, -32600, "Request id required");
		} else {
			http_reply(handle, 202, NULL);
		}
		return;
	}
	if (initialize) {
		int protocol = json_member(&document, params, "protocolVersion");
		int capabilities = json_member(&document, params, "capabilities");
		int client = json_member(&document, params, "clientInfo");
		int name = json_member(&document, client, "name");
		int client_version = json_member(&document, client, "version");
		if (protocol < 0 || document.tokens[protocol].type != JSMN_STRING || capabilities < 0 || document.tokens[capabilities].type != JSMN_OBJECT || name < 0 || document.tokens[name].type != JSMN_STRING || client_version < 0 || document.tokens[client_version].type != JSMN_STRING) {
			rpc_error(handle, 200, id_text, id_size, -32602, "Invalid initialize parameters");
		} else {
			json_buffer result = { 0 };
			append_json(&result, "{\"protocolVersion\":\"" MCP_VERSION "\",\"capabilities\":{\"tools\":{},\"resources\":{}},\"serverInfo\":{\"name\":\"INDIGO MCP Agent\",\"version\":\"" MCP_AGENT_VERSION "\"},");
			string_field(&result, "instructions", help_instructions);
			append_json(&result, "}");
			if (result.failed) {
				rpc_error(handle, 200, id_text, id_size, -32603, "Allocation failed");
			} else {
				rpc_reply(handle, 200, id_text, id_size, "result", result.text);
			}
			free(result.text);
		}
	} else if (ping) {
		rpc_reply(handle, 200, id_text, id_size, "result", "{}");
	} else if (token_is(&document, method, "resources/list")) {
		list_help(handle, &document, params, id_text, id_size);
	} else if (token_is(&document, method, "resources/read")) {
		help_reply(handle, &document, params, id_text, id_size, false);
	} else if (token_is(&document, method, "tools/list")) {
		rpc_reply(handle, 200, id_text, id_size, "result", tool_catalog);
	} else if (token_is(&document, method, "tools/call")) {
		call_tool(handle, &document, params, id_text, id_size);
	} else {
		rpc_error(handle, 200, id_text, id_size, -32601, "Method not found");
	}
}

static bool wait_for_input(indigo_uni_handle *handle, double deadline) {
	double remaining = deadline - indigo_monotonic_time();
	if (remaining > MCP_PROGRESS_TIMEOUT) {
		remaining = MCP_PROGRESS_TIMEOUT;
	}
	return remaining > 0 && indigo_uni_wait_for_data(handle, (long)(remaining * 1000000)) > 0 && indigo_monotonic_time() < deadline;
}

static long header_line(indigo_uni_handle *handle, char *line, size_t capacity, double deadline) {
	size_t used = 0;
	while (used + 1 < capacity) {
		char c;
		if (!wait_for_input(handle, deadline) || indigo_uni_read_available(handle, &c, 1) != 1 || c == 0) {
			return -1;
		}
		if (c == '\n') {
			if (used && line[used - 1] == '\r') {
				used--;
			}
			line[used] = 0;
			return (long)used;
		}
		line[used++] = c;
	}
	return -1;
}

static bool header_token(const char *name) {
	if (!*name) {
		return false;
	}
	for (; *name; name++) {
		unsigned c = (unsigned char)*name;
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == 96 || strchr("!#$%&'*+-.^_|~", c))) {
			return false;
		}
	}
	return true;
}

static bool has_media_type(const char *text, const char *media_type) {
	size_t length = strlen(media_type);
	while (*text) {
		while (*text == ' ' || *text == '\t' || *text == ',') {
			text++;
		}
		if (!strncasecmp(text, media_type, length) && (!text[length] || text[length] == ';' || text[length] == ',' || text[length] == ' ' || text[length] == '\t')) {
			return true;
		}
		text = strchr(text, ',');
		if (!text) {
			break;
		}
	}
	return false;
}

static bool token_equal(const char *given, const char *expected) {
	size_t given_size = strlen(given), expected_size = strlen(expected);
	unsigned difference = given_size != expected_size;
	for (size_t i = 0; i < expected_size; i++) {
		difference |= (unsigned char)expected[i] ^ (unsigned char)(i < given_size ? given[i] : 0);
	}
	return difference == 0;
}

// Returns 0 when the request may proceed, 401 when the configured bearer token is missing or wrong
static int authorization_status(const char *authorization, bool *invalid) {
	char expected[MCP_AUTH_TOKEN_LIMIT + 1];
	pthread_mutex_lock(&access_mutex);
	strcpy(expected, access_token);
	pthread_mutex_unlock(&access_mutex);
	*invalid = false;
	if (!*expected) {
		return 0;
	}
	if (!authorization) {
		return 401;
	}
	*invalid = true;
	if (strncasecmp(authorization, "Bearer", 6) || (authorization[6] != ' ' && authorization[6] != '\t')) {
		return 401;
	}
	const char *given = authorization + 6;
	while (*given == ' ' || *given == '\t') {
		given++;
	}
	return token_equal(given, expected) ? 0 : 401;
}

static int read_request(indigo_uni_handle *handle, char **body, size_t *size, char *version, bool *invalid_token) {
	char line[1024], authorization[1024];
	bool have_length = false, json = false, accept_json = false, accept_sse = false, have_type = false, have_version = false, have_authorization = false;
	double deadline = indigo_monotonic_time() + MCP_TOTAL_TIMEOUT;
	for (unsigned i = 0; i <= 64; i++) {
		long length = header_line(handle, line, sizeof(line), deadline);
		if (length < 0 || (length > 0 && i == 64)) {
			return 400;
		}
		if (!length) {
			if (authorization_status(have_authorization ? authorization : NULL, invalid_token)) {
				return 401;
			}
			if (!have_length) {
				return 411;
			}
			if (!json) {
				return 415;
			}
			if (!accept_json || !accept_sse) {
				return 406;
			}
			*body = malloc(*size + 1);
			if (!*body) {
				return 503;
			}
			size_t used = 0;
			while (used < *size) {
				if (!wait_for_input(handle, deadline)) {
					return 408;
				}
				long count = indigo_uni_read_available(handle, *body + used, (long)(*size - used));
				if (count <= 0) {
					return 400;
				}
				used += (size_t)count;
			}
			(*body)[*size] = 0;
			return 200;
		}
		char *value = strchr(line, ':');
		if (!value) {
			return 400;
		}
		*value++ = 0;
		if (!header_token(line)) {
			return 400;
		}
		for (const char *p = value; *p; p++) {
			if (((unsigned char)*p < 32 && *p != '\t') || (unsigned char)*p == 127) {
				return 400;
			}
		}
		while (*value == ' ' || *value == '\t') {
			value++;
		}
		char *end = value + strlen(value);
		while (end > value && (end[-1] == ' ' || end[-1] == '\t')) {
			*--end = 0;
		}
		if (!strcasecmp(line, "Content-Length")) {
			if (have_length || !*value) {
				return 400;
			}
			have_length = true;
			for (const char *p = value; *p; p++) {
				if (*p < '0' || *p > '9') {
					return 400;
				}
				unsigned digit = *p - '0';
				if (*size > (MCP_BODY_LIMIT - digit) / 10) {
					return 413;
				}
				*size = *size * 10 + digit;
			}
		} else if (!strcasecmp(line, "Transfer-Encoding")) {
			return 400;
		} else if (!strcasecmp(line, "Expect")) {
			return 417;
		} else if (!strcasecmp(line, "Origin")) {
			return 403;
		} else if (!strcasecmp(line, "Content-Type")) {
			if (have_type) {
				return 400;
			}
			have_type = true;
			json = has_media_type(value, "application/json") && !strchr(value, ',');
		} else if (!strcasecmp(line, "Accept")) {
			accept_json |= has_media_type(value, "application/json");
			accept_sse |= has_media_type(value, "text/event-stream");
		} else if (!strcasecmp(line, "Authorization")) {
			if (have_authorization) {
				return 400;
			}
			have_authorization = true;
			strcpy(authorization, value);
		} else if (!strcasecmp(line, "MCP-Protocol-Version")) {
			if (have_version || !*value || strlen(value) >= 32) {
				return 400;
			}
			have_version = true;
			strcpy(version, value);
		}
	}
	return 400;
}

static bool mcp_handler(indigo_uni_handle *handle, char *method, char *path, char *params) {
	if (strcmp(path, "/mcp")) {
		http_reply(handle, 404, NULL);
		return false;
	}
	if (strcmp(method, "POST")) {
		http_reply(handle, 405, NULL);
		return false;
	}
	handle->log_level = -abs(handle->log_level);
	pthread_mutex_lock(&service_mutex);
	bool admitted = service_enabled && active_requests < MCP_REQUEST_LIMIT;
	if (admitted) {
		active_requests++;
	}
	pthread_mutex_unlock(&service_mutex);
	if (!admitted) {
		http_reply(handle, 503, NULL);
		return false;
	}
	char *body = NULL;
	size_t size = 0;
	char version[32] = "";
	bool invalid_token = false;
	int status = read_request(handle, &body, &size, version, &invalid_token);
	if (status == 200) {
		process_rpc(handle, body, size, version);
	} else if (status == 401) {
		http_unauthorized(handle, invalid_token);
	} else {
		http_reply(handle, status, NULL);
	}
	free(body);
	pthread_mutex_lock(&service_mutex);
	active_requests--;
	pthread_mutex_unlock(&service_mutex);
	return false;
}

static bool valid_auth_token(const char *token) {
	size_t size = strlen(token), padding = 0;
	if (size > MCP_AUTH_TOKEN_LIMIT) {
		return false;
	}
	while (padding < size && token[size - padding - 1] == '=') {
		padding++;
	}
	if (padding && padding == size) {
		return false;
	}
	for (size_t i = 0; i < size - padding; i++) {
		char c = token[i];
		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr("-._~+/", c))) {
			return false;
		}
	}
	return true;
}

// The token is kept out of the published WO property; it is written only to the agent's configuration file
static void save_access_config(indigo_device *device) {
	if (CONFIG_PROPERTY->state == INDIGO_BUSY_STATE) {
		// A configuration restore in progress replays the saved file; it already holds these values
		return;
	}
	char token[MCP_AUTH_TOKEN_LIMIT + 1];
	pthread_mutex_lock(&access_mutex);
	strcpy(token, access_token);
	pthread_mutex_unlock(&access_mutex);
	indigo_property *auth = indigo_init_text_property(NULL, device->name, X_MCP_AUTH_PROPERTY_NAME, "Access", "Bearer token", INDIGO_IDLE_STATE, INDIGO_WO_PERM, 1);
	if (!auth) {
		return;
	}
	indigo_init_text_item_raw(auth->items, X_MCP_AUTH_TOKEN_ITEM_NAME, "Token", token);
	indigo_save_property(device, NULL, auth);
	indigo_save_property(device, NULL, access_property);
	indigo_save_property(device, NULL, rules_property);
	if (DEVICE_CONTEXT->property_save_file_handle) {
		indigo_uni_close(&DEVICE_CONTEXT->property_save_file_handle);
	}
	memset(auth->items[0].text.value, 0, sizeof(auth->items[0].text.value));
	indigo_release_property(auth);
}

static void set_access_rules(void) {
	char *allow = strdup(indigo_get_text_item_value(rules_property->items));
	char *deny = strdup(indigo_get_text_item_value(rules_property->items + 1));
	pthread_mutex_lock(&access_mutex);
	free(access_allow);
	free(access_deny);
	access_allow = allow;
	access_deny = deny;
	pthread_mutex_unlock(&access_mutex);
}

static indigo_result device_attach(indigo_device *device) {
	assert(device != NULL);
	indigo_result result = indigo_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_AGENT);
	if (result == INDIGO_OK) {
		CONNECTION_PROPERTY->hidden = true;
		CONFIG_PROPERTY->hidden = true;
		PROFILE_PROPERTY->hidden = true;
		ADDITIONAL_INSTANCES_PROPERTY->hidden = true;
		auth_property = indigo_init_text_property(NULL, device->name, X_MCP_AUTH_PROPERTY_NAME, "Access", "Bearer token", INDIGO_IDLE_STATE, INDIGO_WO_PERM, 1);
		access_property = indigo_init_switch_property(NULL, device->name, X_MCP_ACCESS_PROPERTY_NAME, "Access", "Write access", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		rules_property = indigo_init_text_property(NULL, device->name, X_MCP_WRITE_RULES_PROPERTY_NAME, "Access", "Write rules", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (!auth_property || !access_property || !rules_property) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(auth_property->items, X_MCP_AUTH_TOKEN_ITEM_NAME, "Token", "");
		indigo_init_switch_item(access_property->items, X_MCP_ACCESS_READ_WRITE_ITEM_NAME, "Read and write", true);
		indigo_init_switch_item(access_property->items + 1, X_MCP_ACCESS_READ_ONLY_ITEM_NAME, "Read only", false);
		indigo_init_text_item(rules_property->items, X_MCP_WRITE_RULES_ALLOW_ITEM_NAME, "Allowed writes", "");
		indigo_init_text_item(rules_property->items + 1, X_MCP_WRITE_RULES_DENY_ITEM_NAME, "Denied writes", "");
		pthread_mutex_lock(&access_mutex);
		access_token[0] = 0;
		access_read_only = false;
		pthread_mutex_unlock(&access_mutex);
		set_access_rules();
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
	}
	return result;
}

static indigo_result device_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	INDIGO_DEFINE_MATCHING_PROPERTY(auth_property);
	INDIGO_DEFINE_MATCHING_PROPERTY(access_property);
	INDIGO_DEFINE_MATCHING_PROPERTY(rules_property);
	return indigo_device_enumerate_properties(device, client, property);
}

// Every request is answered with an update even when nothing changed, so the configuration restore and other clients get an acknowledgement
static void publish_access(indigo_device *device, indigo_property *property, indigo_property_state state, const char *message) {
	property->state = state;
	property->do_update = true;
	if (message) {
		indigo_update_property(device, property, "%s", message);
	} else {
		indigo_update_property(device, property, NULL);
	}
}

static indigo_result device_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(property != NULL);
	if (indigo_property_match_changeable(auth_property, property)) {
		indigo_item *item = indigo_get_item(property, X_MCP_AUTH_TOKEN_ITEM_NAME);
		const char *token = item ? indigo_get_text_item_value(item) : NULL;
		if (!token || !valid_auth_token(token)) {
			publish_access(device, auth_property, INDIGO_ALERT_STATE, "Invalid token characters or length; previous setting kept");
			return INDIGO_OK;
		}
		pthread_mutex_lock(&access_mutex);
		strcpy(access_token, token);
		pthread_mutex_unlock(&access_mutex);
		publish_access(device, auth_property, *token ? INDIGO_OK_STATE : INDIGO_IDLE_STATE, NULL);
		save_access_config(device);
		return INDIGO_OK;
	}
	if (indigo_property_match_changeable(access_property, property)) {
		indigo_property_copy_values(access_property, property, false);
		pthread_mutex_lock(&access_mutex);
		access_read_only = access_property->items[1].sw.value;
		pthread_mutex_unlock(&access_mutex);
		publish_access(device, access_property, INDIGO_OK_STATE, NULL);
		save_access_config(device);
		return INDIGO_OK;
	}
	if (indigo_property_match_changeable(rules_property, property)) {
		char bad[128] = "";
		bool valid = true;
		for (int i = 0; i < property->count && valid; i++) {
			valid = scan_rules(indigo_get_text_item_value(property->items + i), NULL, NULL, NULL, NULL, bad, sizeof(bad));
		}
		if (!valid) {
			char message[INDIGO_VALUE_SIZE];
			snprintf(message, sizeof(message), "Invalid write rule '%s', use DEVICE.PROPERTY entries ('*' matches any text, at most 64 per list); previous rules kept", bad);
			publish_access(device, rules_property, INDIGO_ALERT_STATE, message);
			return INDIGO_OK;
		}
		indigo_property_copy_values(rules_property, property, false);
		set_access_rules();
		publish_access(device, rules_property, INDIGO_OK_STATE, NULL);
		save_access_config(device);
		return INDIGO_OK;
	}
	return indigo_device_change_property(device, client, property);
}

static indigo_result device_detach(indigo_device *device) {
	assert(device != NULL);
	indigo_release_property(auth_property);
	indigo_release_property(access_property);
	indigo_release_property(rules_property);
	auth_property = access_property = rules_property = NULL;
	pthread_mutex_lock(&access_mutex);
	memset(access_token, 0, sizeof(access_token));
	access_read_only = false;
	free(access_allow);
	free(access_deny);
	access_allow = access_deny = NULL;
	pthread_mutex_unlock(&access_mutex);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_device_detach(device);
}

indigo_result indigo_agent_mcp(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	static const indigo_device device_template = INDIGO_DEVICE_INITIALIZER(MCP_AGENT_NAME, device_attach, device_enumerate_properties, device_change_property, NULL, device_detach);
	SET_DRIVER_INFO(info, "MCP agent", __FUNCTION__, DRIVER_VERSION, false, last_action);
	if (action == last_action) {
		return INDIGO_OK;
	}
	switch (action) {
		case INDIGO_DRIVER_INIT: {
			agent_device = malloc(sizeof(indigo_device));
			if (!agent_device) {
				return INDIGO_FAILED;
			}
			memcpy(agent_device, &device_template, sizeof(indigo_device));
			indigo_result result = indigo_attach_device(agent_device);
			if (result != INDIGO_OK || agent_device->last_result != INDIGO_OK) {
				if (result == INDIGO_OK) {
					indigo_detach_device(agent_device);
				}
				free(agent_device);
				agent_device = NULL;
				return INDIGO_FAILED;
			}
			agent_client = (indigo_client){ .name = "MCP Agent client", .version = INDIGO_VERSION_CURRENT, .attach = client_attach, .define_property = cache_define, .update_property = cache_update, .delete_property = cache_delete, .send_message = cache_message };
			result = indigo_attach_client(&agent_client);
			if (result != INDIGO_OK || agent_client.last_result != INDIGO_OK) {
				if (result == INDIGO_OK) {
					indigo_detach_client(&agent_client);
				}
				clear_cache();
				indigo_detach_device(agent_device);
				free(agent_device);
				agent_device = NULL;
				return INDIGO_FAILED;
			}
			pthread_mutex_lock(&service_mutex);
			service_enabled = true;
			pthread_mutex_unlock(&service_mutex);
			indigo_server_add_handler("/mcp", mcp_handler);
			last_action = action;
			break;
		}
		case INDIGO_DRIVER_SHUTDOWN:
			pthread_mutex_lock(&service_mutex);
			for (unsigned i = 0; i < MCP_REQUEST_LIMIT; i++) {
				if (dispatch_active[i] && pthread_equal(dispatch_threads[i], pthread_self())) {
					pthread_mutex_unlock(&service_mutex);
					return INDIGO_BUSY;
				}
			}
			service_enabled = false;
			pthread_mutex_unlock(&service_mutex);
			// Running waits return "interrupted" at once, so the resource can be retired without delay
			pthread_mutex_lock(&cache_mutex);
			cache_closing = true;
			pthread_cond_broadcast(&cache_changed);
			pthread_mutex_unlock(&cache_mutex);
			indigo_server_remove_resource("/mcp");
			indigo_detach_client(&agent_client);
			clear_cache();
			if (agent_device) {
				indigo_detach_device(agent_device);
				free(agent_device);
				agent_device = NULL;
			}
			last_action = action;
			break;
		case INDIGO_DRIVER_INFO:
			break;
	}
	return INDIGO_OK;
}
