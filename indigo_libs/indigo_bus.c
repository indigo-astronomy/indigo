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
// Sexagesimal buffer handling refactored by OpenAI Codex (2026).

// version history
// 2.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO Bus
 \file indigo_bus.c
 */

#if defined(INDIGO_LINUX)
#define _GNU_SOURCE
#define PTHREAD_RECURSIVE_MUTEX_INITIALIZER PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
#include <sys/time.h>
#include <syslog.h>
#if defined(INDIGO_MACOS)
#include <dlfcn.h>
#include <mach/mach_time.h>
#endif
#elif defined(INDIGO_WINDOWS)
#include <io.h>
#endif

#include <indigo/indigo_bus.h>
#include <indigo/indigo_names.h>
#include <indigo/indigo_uni_io.h>
#include <indigo/indigo_token.h>
#include <indigo/indigo_session.h>
#if !defined(INDIGO_CLIENT)
#include <indigo/indigo_timer.h>
#endif

#define MAX_DEVICES 256
#define MAX_CLIENTS 256
#define MAX_BLOBS	32

#define isdigit(c) (c >= '0' && c <= '9')
#define isspace(c) (c == ' ')

#ifdef _MSC_VER
#pragma warning(disable:4996)
#pragma warning(disable:6054)
#pragma warning(disable:6001)
#pragma warning(disable:6387)
#pragma warning(disable:6053)
#endif

static indigo_device *devices[MAX_DEVICES];
static indigo_client *clients[MAX_CLIENTS];
// attach generation of clients[i], see indigo_client_ref; guarded by bus_mutex
static uint64_t client_generations[MAX_CLIENTS];
// last generation given to an attached client, never reset so no generation is reused, 0 means no client
static uint64_t last_client_generation = 0;
static indigo_blob_entry *blobs[MAX_BLOBS];

static pthread_mutex_t bus_mutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;
#define client_mutex bus_mutex
#define device_mutex bus_mutex

static pthread_mutex_t blob_mutex = PTHREAD_MUTEX_INITIALIZER;

// The public entry layout is retained for ABI compatibility; lifetime metadata is private.
typedef struct {
	indigo_blob_entry entry;
	unsigned references;
	bool retired;
	bool uploaded;
	bool writable;
	size_t upload_charge;
	char device[INDIGO_NAME_SIZE];
	char property[INDIGO_NAME_SIZE];
	indigo_item item;
} blob_record;

static pthread_mutex_t blob_upload_mutex = PTHREAD_MUTEX_INITIALIZER;
static size_t blob_upload_bytes;

void *indigo_allocate_blob_upload(size_t size) {
	if (size > INDIGO_BLOB_UPLOAD_LIMIT) {
		return NULL;
	}
	pthread_mutex_lock(&blob_upload_mutex);
	if (size > INDIGO_BLOB_UPLOAD_BUDGET - blob_upload_bytes) {
		pthread_mutex_unlock(&blob_upload_mutex);
		return NULL;
	}
	blob_upload_bytes += size;
	pthread_mutex_unlock(&blob_upload_mutex);
	void *buffer = malloc(size ? size : 1);
	if (buffer == NULL) {
		pthread_mutex_lock(&blob_upload_mutex);
		blob_upload_bytes -= size;
		pthread_mutex_unlock(&blob_upload_mutex);
	}
	return buffer;
}

void indigo_free_blob_upload(void *buffer, size_t size) {
	if (buffer) {
		free(buffer);
		pthread_mutex_lock(&blob_upload_mutex);
		blob_upload_bytes -= size;
		pthread_mutex_unlock(&blob_upload_mutex);
	}
}

static void clear_blob_content(indigo_blob_entry *entry) {
	blob_record *record = (blob_record *)entry;
	if (record->uploaded) {
		indigo_free_blob_upload(entry->content, record->upload_charge);
	} else {
		free(entry->content);
	}
	entry->content = NULL;
	entry->size = 0;
	record->uploaded = false;
	record->upload_charge = 0;
}

static void destroy_blob(indigo_blob_entry *entry) {
	clear_blob_content(entry);
	pthread_mutex_destroy(&entry->mutext);
	free(entry);
}

// Caller holds the registry lock. Existing references retain only the cache snapshot.
static void retire_blob(int slot) {
	indigo_blob_entry *entry = blobs[slot];
	blob_record *record = (blob_record *)entry;
	pthread_mutex_lock(&entry->mutext);
	blobs[slot] = NULL;
	record->retired = true;
	entry->item = NULL;
	entry->property = NULL;
	pthread_mutex_unlock(&entry->mutext);
	if (record->references == 0) {
		destroy_blob(entry);
	}
}

static indigo_blob_entry *create_blob(indigo_property *property, indigo_item *item) {
	blob_record *record = indigo_safe_malloc(sizeof(blob_record));
	memset(record, 0, sizeof(*record));
	record->writable = property->perm == INDIGO_WO_PERM;
	record->entry.property = property;
	record->entry.item = item;
	record->item = *item;
	record->item.blob.value = NULL;
	record->item.blob.size = 0;
	INDIGO_COPY_NAME(record->device, property->device);
	INDIGO_COPY_NAME(record->property, property->name);
	INDIGO_COPY_NAME(record->entry.format, item->blob.format);
	pthread_mutex_init(&record->entry.mutext, NULL);
	return &record->entry;
}

bool indigo_publish_blob_upload(indigo_blob_entry *entry, void *buffer, size_t size) {
	blob_record *record = (blob_record *)entry;
	pthread_mutex_lock(&entry->mutext);
	if (record->retired || !record->writable) {
		pthread_mutex_unlock(&entry->mutext);
		return false;
	}
	clear_blob_content(entry);
	entry->content = buffer;
	entry->size = (long)size;
	record->uploaded = true;
	record->upload_charge = size;
	pthread_mutex_unlock(&entry->mutext);
	return true;
}

bool indigo_blob_upload_allowed(indigo_blob_entry *entry) {
	blob_record *record = (blob_record *)entry;
	pthread_mutex_lock(&entry->mutext);
	bool allowed = !record->retired && record->writable;
	pthread_mutex_unlock(&entry->mutext);
	return allowed;
}

bool indigo_consume_blob_upload(indigo_blob_entry *entry, indigo_item *copy, size_t limit) {
	blob_record *record = (blob_record *)entry;
	pthread_mutex_lock(&entry->mutext);
	if (record->retired || !record->writable || !record->uploaded || (size_t)entry->size > limit) {
		pthread_mutex_unlock(&entry->mutext);
		return false;
	}
	void *buffer = malloc(entry->size ? (size_t)entry->size : 1);
	if (buffer == NULL) {
		pthread_mutex_unlock(&entry->mutext);
		return false;
	}
	if (entry->size) {
		memcpy(buffer, entry->content, entry->size);
	}
	copy->blob.value = buffer;
	copy->blob.size = entry->size;
	clear_blob_content(entry);
	pthread_mutex_unlock(&entry->mutext);
	return true;
}

bool indigo_snapshot_blob(indigo_blob_entry *entry, indigo_item *copy) {
	blob_record *record = (blob_record *)entry;
	pthread_mutex_lock(&entry->mutext);
	*copy = record->item;
	copy->blob.size = entry->size;
	copy->blob.value = NULL;
	INDIGO_COPY_NAME(copy->blob.format, entry->format);
	if (record->uploaded) {
		copy->blob.url[0] = 0;
	}
	if (entry->size > 0) {
		copy->blob.value = malloc(entry->size);
		if (copy->blob.value == NULL) {
			pthread_mutex_unlock(&entry->mutext);
			return false;
		}
		memcpy(copy->blob.value, entry->content, entry->size);
	}
	pthread_mutex_unlock(&entry->mutext);
	return true;
}

static bool is_started = false;

// Registry of operations started by a client that must be aborted if the client detaches before they end,
// see indigo_register_detach_abort(). It is empty unless drivers register operations; guarded by bus_mutex.
// The bus never infers the end of an operation, entries are removed only by indigo_unregister_detach_abort(),
// by a later registration for the same property, when their client detaches and, as a safety net for the device
// pointer they hold, when their device detaches.

#define MAX_DETACH_ABORTS	64

typedef struct {
	indigo_client_ref owner;                                          ///< owner, owner.client is NULL for unused entry
	indigo_device *device;                                            ///< device running the operation
	char device_name[INDIGO_NAME_SIZE];                               ///< name of the device running the operation
	char property_name[INDIGO_NAME_SIZE];                             ///< property representing the operation
	indigo_property *abort;                                           ///< change request aborting the operation
} detach_abort_entry;

static detach_abort_entry detach_aborts[MAX_DETACH_ABORTS];
static int detach_abort_count = 0;

// Library internal, not part of the API: indigo_driver.c guards the shared serial port list with the bus lock, so
// that updating DEVICE_PORTS from the hot-plug thread is serialized with the change requests dispatched by the bus.
void indigo_lock_bus(void) {
	pthread_mutex_lock(&bus_mutex);
}

void indigo_unlock_bus(void) {
	pthread_mutex_unlock(&bus_mutex);
}

// called with bus_mutex locked
static void remove_detach_abort(detach_abort_entry *entry, bool release) {
	if (release) {
		indigo_release_property(entry->abort);
	}
	memset(entry, 0, sizeof(detach_abort_entry));
	detach_abort_count--;
}

// called by indigo_detach_client() with the reference of the attachment that ended and by indigo_detach_device()
static void release_detach_aborts(indigo_client_ref client, indigo_device *device) {
	pthread_mutex_lock(&bus_mutex);
	if (detach_abort_count > 0) {
		indigo_property *aborts[MAX_DETACH_ABORTS];
		int count = 0;
		for (int i = 0; i < MAX_DETACH_ABORTS; i++) {
			detach_abort_entry *entry = detach_aborts + i;
			if (entry->owner.client != NULL && ((entry->owner.client == client.client && entry->owner.generation == client.generation) || entry->device == device)) {
				if (client.client != NULL) {
					INDIGO_LOG(indigo_log("Aborting '%s'.%s started by detached client '%s'", entry->device_name, entry->property_name, client.client->name));
					// the abort is the device's own request, it must pass the device's current access token
					entry->abort->access_token = entry->device->access_token;
					aborts[count++] = entry->abort;
					remove_detach_abort(entry, false);
				} else {
					INDIGO_LOG(indigo_log("Forgetting '%s'.%s left registered by detached device", entry->device_name, entry->property_name));
					remove_detach_abort(entry, true);
				}
			}
		}
		// entries are removed first, the abort requests pass through the device's change_property() which may unregister
		for (int i = 0; i < count; i++) {
			indigo_change_property(NULL, aborts[i]);
			indigo_release_property(aborts[i]);
		}
	}
	pthread_mutex_unlock(&bus_mutex);
}

// called with bus_mutex locked, the slot of client in clients[] or -1
static int client_slot(indigo_client *client) {
	if (client != NULL) {
		for (int i = 0; i < MAX_CLIENTS; i++) {
			if (clients[i] == client) {
				return i;
			}
		}
	}
	return -1;
}

// called with bus_mutex locked, true if the attachment referenced by client has not ended yet
static bool is_client_attached(indigo_client_ref client) {
	int slot = client_slot(client.client);
	return slot >= 0 && client_generations[slot] == client.generation;
}

indigo_client_ref indigo_current_client_ref(indigo_client *client) {
	indigo_client_ref ref = { NULL, 0 };
	pthread_mutex_lock(&bus_mutex);
	int slot = client_slot(client);
	if (slot >= 0) {
		ref.client = client;
		ref.generation = client_generations[slot];
	}
	pthread_mutex_unlock(&bus_mutex);
	return ref;
}

indigo_result indigo_register_detach_abort(indigo_device *device, const indigo_client_ref *client, indigo_property *property, indigo_property *abort) {
	if (device == NULL || client == NULL || property == NULL || abort == NULL) {
		return INDIGO_FAILED;
	}
	pthread_mutex_lock(&bus_mutex);
	// the owner is read under the same mutex under which change_property() records it, and it is checked against
	// the attached clients under the mutex indigo_detach_client() removes it with, so an owner detached before this
	// point is refused here and one detached after it finds the entry; the generation refuses also an owner that
	// detached and was replaced by a client attached at the same address (or re-attached) in the meantime
	indigo_client_ref owner = *client;
	if (!is_client_attached(owner)) {
		pthread_mutex_unlock(&bus_mutex);
		return INDIGO_NOT_FOUND;
	}
	detach_abort_entry *entry = NULL;
	for (int i = 0; i < MAX_DETACH_ABORTS; i++) {
		detach_abort_entry *tmp = detach_aborts + i;
		if (tmp->owner.client != NULL && tmp->device == device && !strcmp(tmp->property_name, property->name)) {
			entry = tmp;
			break;
		}
		if (tmp->owner.client == NULL && entry == NULL) {
			entry = tmp;
		}
	}
	if (entry == NULL) {
		pthread_mutex_unlock(&bus_mutex);
		indigo_error("[%s:%d] Max detach abort count reached", __FUNCTION__, __LINE__);
		return INDIGO_TOO_MANY_ELEMENTS;
	}
	if (entry->owner.client != NULL) {
		remove_detach_abort(entry, true);
	}
	entry->owner = owner;
	entry->device = device;
	INDIGO_COPY_NAME(entry->device_name, device->name);
	INDIGO_COPY_NAME(entry->property_name, property->name);
	entry->abort = indigo_copy_property(NULL, abort);
	detach_abort_count++;
	pthread_mutex_unlock(&bus_mutex);
	return INDIGO_OK;
}

indigo_result indigo_unregister_detach_abort(indigo_device *device, const char *property_name) {
	if (device == NULL || property_name == NULL) {
		return INDIGO_FAILED;
	}
	indigo_result result = INDIGO_NOT_FOUND;
	pthread_mutex_lock(&bus_mutex);
	for (int i = 0; detach_abort_count > 0 && i < MAX_DETACH_ABORTS; i++) {
		detach_abort_entry *entry = detach_aborts + i;
		if (entry->owner.client != NULL && entry->device == device && !strcmp(entry->property_name, property_name)) {
			remove_detach_abort(entry, true);
			result = INDIGO_OK;
		}
	}
	pthread_mutex_unlock(&bus_mutex);
	return result;
}

char *indigo_property_type_text[] = {
	"UNDEFINED",
	"TEXT",
	"NUMBER",
	"SWITCH",
	"LIGHT",
	"BLOB"
};

char *indigo_property_state_text[] = {
	"Idle",
	"Ok",
	"Busy",
	"Alert"
};

char *indigo_property_perm_text[] = {
	"UNDEFINED",
	"ro",
	"rw",
	"wo"
};

char *indigo_switch_rule_text[] = {
	"UNDEFINED",
	"OneOfMany",
	"AtMostOne",
	"AnyOfMany"
};

indigo_property INDIGO_ALL_PROPERTIES;

static indigo_log_levels indigo_log_level = INDIGO_LOG_ERROR;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
bool indigo_use_syslog = false;
#endif

void (*indigo_log_message_handler)(indigo_log_levels level, const char *message) = NULL;

char indigo_local_service_name[INDIGO_NAME_SIZE] = "";
bool indigo_reshare_remote_devices = false;
bool indigo_use_host_suffix = true;
bool indigo_is_sandboxed = false;
bool indigo_use_blob_caching = false;
bool indigo_proxy_blob = false;

const char **indigo_main_argv = NULL;
int indigo_main_argc = 0;

#define LOG_MESSAGE_SIZE	(128 * 1024)

char *indigo_last_message = NULL;
char *indigo_temp_log_buffer = NULL;
char indigo_log_name[255] = { 0 };

indigo_property *IDLE_PROPERTY;
indigo_property *OK_PROPERTY;
indigo_property *BUSY_PROPERTY;
indigo_property *ALERT_PROPERTY;


void indigo_get_version(int *major, int *minor, int *build) {
	if (major) {
		*major = INDIGO_VERSION_CURRENT >> 8;
	}
	if (minor) {
		*minor = INDIGO_VERSION_CURRENT & 0xFF;
	}
	if (build) {
		*build = atoi(INDIGO_BUILD);
	}
}

static void free_log_buffers(void) {
//	indigo_safe_free(indigo_last_message);
//	indigo_safe_free(indigo_temp_log_buffer);
}

#if defined(INDIGO_WINDOWS) && _MSC_VER

// https://stackoverflow.com/questions/10905892/equivalent-of-gettimeday-for-windows

int gettimeofday(struct timeval * tp, struct timezone * tzp) {
	static const uint64_t EPOCH = ((uint64_t) 116444736000000000ULL);

	SYSTEMTIME  system_time;
	FILETIME    file_time;
	uint64_t    time;

	GetSystemTime(&system_time);
	SystemTimeToFileTime(&system_time, &file_time);
	time = ((uint64_t) file_time.dwLowDateTime);
	time += ((uint64_t) file_time.dwHighDateTime) << 32;

	tp->tv_sec = (long) ((time - EPOCH) / 10000000L);
	tp->tv_usec = (long) (system_time.wMilliseconds * 1000);
	return 0;
}
#endif

#if defined(INDIGO_MACOS)
// El Capitan and older have no clock_gettime(), this one replaces it there and calls the system function elsewhere. Every
// clock but CLOCK_REALTIME has to be independent of changes of the system time, timers and deadlines are based on it.
static int (*system_clock_gettime)(clockid_t clk_id, struct timespec *ts) = NULL;

static void find_system_clock_gettime(void) {
	system_clock_gettime = (int (*)(clockid_t, struct timespec *))dlsym(RTLD_NEXT, "clock_gettime");
}

int clock_gettime(clockid_t clk_id, struct timespec *ts) {
	static pthread_once_t once = PTHREAD_ONCE_INIT;
	pthread_once(&once, find_system_clock_gettime);
	if (system_clock_gettime != NULL) {
		return system_clock_gettime(clk_id, ts);
	}
	if (clk_id == CLOCK_REALTIME) {
		struct timeval tv;
		if (gettimeofday(&tv, NULL) < 0) {
			return -1;
		}
		ts->tv_sec = tv.tv_sec;
		ts->tv_nsec = tv.tv_usec * 1000;
		return 0;
	}
	mach_timebase_info_data_t timebase;
	mach_timebase_info(&timebase);
	uint64_t ticks = mach_absolute_time();
	uint64_t ns = ticks / timebase.denom * timebase.numer + ticks % timebase.denom * timebase.numer / timebase.denom;
	ts->tv_sec = (time_t)(ns / 1000000000ULL);
	ts->tv_nsec = (long)(ns % 1000000000ULL);
	return 0;
}
#endif

void indigo_log_base(indigo_log_levels level, const char *format, va_list args) {

	static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
	pthread_mutex_lock(&log_mutex);
	if (indigo_last_message == NULL) {
		indigo_last_message = indigo_safe_malloc(LOG_MESSAGE_SIZE);
		atexit(free_log_buffers);
	}
	vsnprintf(indigo_last_message, LOG_MESSAGE_SIZE, format, args);
	char *line = indigo_last_message;
	char prefix[32] = { 0 };
	char *arrow = strstr(line, " -> ");
	if (arrow && arrow - line < 28) {
		strncpy(prefix, line, arrow - line + 4);
	} else {
		arrow = strstr(line, " <- ");
		if (arrow && arrow - line < 28) {
			strncpy(prefix, line, arrow - line + 4);
		}
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	if (indigo_use_syslog) {
		static bool initialize = true;
		if (initialize) {
			openlog("INDIGO", LOG_NDELAY, LOG_USER | LOG_PERROR);
			initialize = false;
		}
	}
#endif
	char timestamp[16];
	struct timeval tmnow;
	gettimeofday(&tmnow, NULL);
#if defined(INDIGO_WINDOWS)
	struct tm *lt;
	time_t rawtime;
	lt = localtime((const time_t *) &(tmnow.tv_sec));
	if (lt == NULL) {
		time(&rawtime);
		lt = localtime(&rawtime);
	}
	strftime (timestamp, 9, "%H:%M:%S", lt);
#else
	strftime (timestamp, 9, "%H:%M:%S", localtime((const time_t *) &tmnow.tv_sec));
#endif
	snprintf(timestamp + 8, sizeof(timestamp) - 8, ".%06d", (int)tmnow.tv_usec);
	if (indigo_log_name[0] == '\0') {
		if (indigo_main_argc == 0) {
			strncpy(indigo_log_name, "Application", sizeof(indigo_log_name));
		} else {
			char *name = strrchr(indigo_main_argv[0], INDIGO_PATH_SEPATATOR);
			if (name != NULL) {
				name++;
			} else {
				name = (char *)indigo_main_argv[0];
			}
			strncpy(indigo_log_name, name, sizeof(indigo_log_name) - 1);
			indigo_log_name[sizeof(indigo_log_name) - 1] = '\0';
		}
	}
	bool first_line = true;
	static char tmp[128];
	while (line) {
		char *eol = strchr(line, '\n');
		if (eol) {
			*eol = 0;
		}
		if (*line) {
			if (first_line || *prefix == 0) {
				if (indigo_log_message_handler != NULL) {
					indigo_log_message_handler(level, line);
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
				} else if (indigo_use_syslog) {
					syslog(LOG_NOTICE, "%s", line);
#endif
				} else {
					fprintf(stderr, "%s %s: %s\n", timestamp, indigo_log_name, line);
				}
				first_line = false;
			} else {
				if (indigo_log_message_handler != NULL) {
					snprintf(tmp, sizeof(tmp), "%s%s", prefix, line);
					indigo_log_message_handler(level, tmp);
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
				} else if (indigo_use_syslog) {
					snprintf(tmp, sizeof(tmp), "%s%s", prefix, line);
					syslog(LOG_NOTICE, "%s", line);
#endif
				} else {
					fprintf(stderr, "%s %s: %s%s\n", timestamp, indigo_log_name, prefix, line);
				}
			}
		}
		if (eol) {
			line = eol + 1;
		} else {
			line = NULL;
		}
	}
	pthread_mutex_unlock(&log_mutex);
}

void indigo_log_message(const char *format, va_list args) {
	indigo_log_base(INDIGO_LOG_PLAIN, format, args);
}

void indigo_error(const char *format, ...) {
	va_list argList;
	va_start(argList, format);
	indigo_log_base(INDIGO_LOG_ERROR, format, argList);
	va_end(argList);
}

void indigo_log(const char *format, ...) {
	if (indigo_log_level >= INDIGO_LOG_INFO) {
		va_list argList;
		va_start(argList, format);
		indigo_log_base(INDIGO_LOG_INFO, format, argList);
		va_end(argList);
	}
}

void indigo_trace(const char *format, ...) {
	if (indigo_log_level >= INDIGO_LOG_TRACE) {
		va_list argList;
		va_start(argList, format);
		indigo_log_base(INDIGO_LOG_TRACE, format, argList);
		va_end(argList);
	}
}

void indigo_debug(const char *format, ...) {
	if (indigo_log_level >= INDIGO_LOG_DEBUG) {
		va_list argList;
		va_start(argList, format);
		indigo_log_base(INDIGO_LOG_DEBUG, format, argList);
		va_end(argList);
	}
}

void indigo_trace_bus(const char *format, ...) {
	if (indigo_log_level >= INDIGO_LOG_TRACE_BUS) {
		va_list argList;
		va_start(argList, format);
		indigo_log_base(INDIGO_LOG_TRACE_BUS, format, argList);
		va_end(argList);
	}
}

void indigo_log_on_level(indigo_log_levels log_level, const char *format, ...) {
	if ((int)indigo_log_level >= abs((int)log_level)) {
		va_list argList;
		va_start(argList, format);
		indigo_log_base(log_level, format, argList);
		va_end(argList);
	}
}

void indigo_driver_log(indigo_log_levels log_level, const char *driver, const char *function, int line, const char *format, ...) {
	static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
	if (indigo_log_level >= log_level) {
		pthread_mutex_lock(&log_mutex);
		if (indigo_temp_log_buffer == NULL) {
			indigo_temp_log_buffer = indigo_safe_malloc(LOG_MESSAGE_SIZE);
			atexit(free_log_buffers);
		}
		va_list args;
		va_start(args, format);
		vsnprintf(indigo_temp_log_buffer, LOG_MESSAGE_SIZE, format, args);
		va_end(args);
		if (log_level == INDIGO_LOG_INFO) {
			indigo_log_on_level(log_level, "%s: %s", driver, indigo_temp_log_buffer);
		} else {
			indigo_log_on_level(log_level, "%s[%s:%d]: %s", driver, function, line, indigo_temp_log_buffer);
		}
		pthread_mutex_unlock(&log_mutex);
	}
}

void indigo_set_log_level(indigo_log_levels level) {
	indigo_log_level = level;
}

indigo_log_levels indigo_get_log_level() {
	return indigo_log_level;
}

void indigo_trace_property(const char *message, indigo_client *client, indigo_property *property, bool defs, bool items) {
	if (indigo_log_level >= INDIGO_LOG_TRACE_BUS) {
		static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
		pthread_mutex_lock(&log_mutex);
		if (defs) {
			indigo_trace_bus("B <+* %s '%s'.'%s' %s %s %s %d.%d %x %s { // %s", message, property->device, property->name, indigo_property_type_text[property->type], indigo_property_perm_text[property->perm], indigo_property_state_text[property->state], (property->version >> 8) & 0xFF, property->version & 0xFF, property->access_token, (property->type == INDIGO_SWITCH_VECTOR ? indigo_switch_rule_text[property->rule]: ""), property->label);
		} else {
			if (client) {
				indigo_trace_bus("B <+%c %s '%s'.'%s' %s %s %s %d.%d %x '%s' {", !items || property->do_update ? '*' :' ', message, property->device, property->name, indigo_property_type_text[property->type], indigo_property_perm_text[property->perm], indigo_property_state_text[property->state], (property->version >> 8) & 0xFF, property->version & 0xFF, property->access_token, client->name);
			} else {
				indigo_trace_bus("B <+%c %s '%s'.'%s' %s %s %s %d.%d %x {", !items || property->do_update ? '*' :' ', message, property->device, property->name, indigo_property_type_text[property->type], indigo_property_perm_text[property->perm], indigo_property_state_text[property->state], (property->version >> 8) & 0xFF, property->version & 0xFF, property->access_token);
			}
		}
		if (items) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = &property->items[i];
				switch (property->type) {
				case INDIGO_TEXT_VECTOR:
					if (defs) {
						if (item->text.long_value) {
							indigo_trace_bus("B <+*   '%s' = '%s' + %d extra characters // %s", item->name, item->text.value, item->text.length - 1, item->label);
						} else {
							indigo_trace_bus("B <+*   '%s' = '%s' // %s", item->name, item->text.value, item->label);
						}
					} else {
						if (item->text.long_value) {
							indigo_trace_bus("B <+%c   '%s' = '%s' + %d extra characters", item->do_update ? '*' : ' ', item->name, item->text.value, item->text.length - 1);
						} else {
							indigo_trace_bus("B <+%c   '%s' = '%s'", item->do_update ? '*' : ' ', item->name, item->text.value);
						}
					}
					break;
				case INDIGO_NUMBER_VECTOR:
					if (defs) {
						indigo_trace_bus("B <+*   '%s' = %g, target = %g (%g, %g, %g, '%s') // %s", item->name, item->number.value, item->number.target, item->number.min, item->number.max, item->number.step, item->number.format, item->label);
					} else {
						indigo_trace_bus("B <+%c   '%s' = %g, target = %g ",item->do_update ? '*' : ' ', item->name, item->number.value, item->number.target);
					}
					break;
				case INDIGO_SWITCH_VECTOR:
					if (defs) {
						indigo_trace_bus("B <+*   '%s' = %s // %s", item->name, (item->sw.value ? "On" : "Off"), item->label);
					} else {
						indigo_trace_bus("B <+%c   '%s' = %s ", item->do_update ? '*' : ' ', item->name, (item->sw.value ? "On" : "Off"));
					}
					break;
				case INDIGO_LIGHT_VECTOR:
					if (defs) {
						indigo_trace_bus("B <+*   '%s' = %s // %s", item->name, indigo_property_state_text[item->light.value], item->label);
					} else {
						indigo_trace_bus("B <+%c   '%s' = %s ", item->do_update ? '*' : ' ', item->name, indigo_property_state_text[item->light.value]);
					}
					break;
				case INDIGO_BLOB_VECTOR:
					if (defs) {
						indigo_trace_bus("B <+*   '%s' // %s", item->name, item->label);
					} else {
						indigo_trace_bus("B <+*   '%s' (%ld bytes, '%s', '%s')",item->name, item->blob.size, item->blob.format, item->blob.url);
					}
					break;
				}
			}
		}
		indigo_trace_bus("B <-  }");
		pthread_mutex_unlock(&log_mutex);
	}
}

#define DO_UPDATE_SENDING 2  // do_update of what is being sent now, true (1) requests the next update

// Drivers write to their properties without holding client_mutex, also while an update is being sent to one client after another. The previous state is
// therefore saved before sending: anything written later differs from it and goes out with the next update. Saved after sending, it would hide that change.
static void save_previous_state(indigo_property *property) {
	indigo_property_state state = property->state;
	bool changed_any = property->do_update || state != property->previous_state;
	property->previous_state = state;
	for (int i = 0; i < property->count; i++) {
		indigo_item *item = property->items + i;
		bool changed = item->do_update, chosen = false;
		switch (property->type) {
			case INDIGO_TEXT_VECTOR: {
				char value[INDIGO_VALUE_SIZE];
				INDIGO_COPY_VALUE(value, item->text.value);
				changed = changed || strcmp(value, item->text.previous_value);
				INDIGO_COPY_VALUE(item->text.previous_value, value);
				break;
			}
			case INDIGO_NUMBER_VECTOR: {
				double value = item->number.value, target = item->number.target;
				changed = changed || value != item->number.previous_value || target != item->number.previous_target;
				item->number.previous_value = value;
				item->number.previous_target = target;
				break;
			}
			case INDIGO_SWITCH_VECTOR: {
				bool value = item->sw.value;
				changed = changed || value != item->sw.previous_value;
				chosen = value && property->rule != INDIGO_ANY_OF_MANY_RULE;
				item->sw.previous_value = value;
				break;
			}
			case INDIGO_LIGHT_VECTOR: {
				indigo_property_state value = item->light.value;
				changed = changed || value != item->light.previous_value;
				item->light.previous_value = value;
				break;
			}
			default:
				changed = true;
				break;
		}
		if (changed || chosen) {
			item->do_update = DO_UPDATE_SENDING;
		}
		changed_any = changed_any || changed;
	}
	if (changed_any) {
		property->do_update = DO_UPDATE_SENDING;
	}
}

// An update requested in the meantime (true) is kept for the next one.
static void clear_sending(indigo_property *property) {
	for (int i = 0; i < property->count; i++) {
		if (property->items[i].do_update == DO_UPDATE_SENDING) {
			property->items[i].do_update = false;
		}
	}
	if (property->do_update == DO_UPDATE_SENDING) {
		property->do_update = false;
	}
}

#if !defined(INDIGO_CLIENT)
static indigo_queue *indigo_background_queue;

bool indigo_execute_background_handler_in(indigo_device *device, double delay, indigo_timer_callback handler) {
	assert(device != NULL);
	assert(handler != NULL);
	if (indigo_background_queue == NULL) {
		return false;
	}
	indigo_queue_add(indigo_background_queue, device, INDIGO_TASK_PRIORITY_NORMAL, delay, handler, NULL);
	return true;
}

void indigo_cancel_background_handler(indigo_device *device, indigo_timer_callback handler) {
	assert(device != NULL);
	indigo_queue_remove(indigo_background_queue, device, handler);
}

#endif

indigo_result indigo_start() {
	for (int i = 1; i < indigo_main_argc; i++) {
		if (!strcmp(indigo_main_argv[i], "-v") || !strcmp(indigo_main_argv[i], "--enable-info")) {
			indigo_log_level = INDIGO_LOG_INFO;
		} else if (!strcmp(indigo_main_argv[i], "-vv") || !strcmp(indigo_main_argv[i], "--enable-debug")) {
			indigo_log_level = INDIGO_LOG_DEBUG;
		} else if (!strcmp(indigo_main_argv[i], "-vvb") || !strcmp(indigo_main_argv[i], "--enable-trace-bus")) {
			indigo_log_level = INDIGO_LOG_TRACE_BUS;
		} else if (!strcmp(indigo_main_argv[i], "-vvv") || !strcmp(indigo_main_argv[i], "--enable-trace")) {
			indigo_log_level = INDIGO_LOG_TRACE;
		}
	}
	indigo_init_uni_io();
	pthread_mutex_lock(&device_mutex);
	pthread_mutex_lock(&client_mutex);
	if (!is_started) {
#if !defined(INDIGO_CLIENT)
		indigo_background_queue = indigo_queue_create(NULL);
		if (indigo_background_queue == NULL) {
			pthread_mutex_unlock(&client_mutex);
			pthread_mutex_unlock(&device_mutex);
			return INDIGO_FAILED;
		}
		indigo_queue_set_name(indigo_background_queue, "Background");
#endif
		memset(devices, 0, MAX_DEVICES * sizeof(indigo_device *));
		memset(clients, 0, MAX_CLIENTS * sizeof(indigo_client *));
		memset(client_generations, 0, MAX_CLIENTS * sizeof(uint64_t));
		memset(blobs, 0, MAX_BLOBS * sizeof(indigo_property *));
		memset(&INDIGO_ALL_PROPERTIES, 0, sizeof(INDIGO_ALL_PROPERTIES));
		is_started = true;
	}
	// The message properties live as long as the process: indigo_stop() keeps them, because a driver may still
	// send a message after the bus stopped, and a restart must not allocate them again
	if (IDLE_PROPERTY == NULL) {
		IDLE_PROPERTY = indigo_init_light_property(NULL, "", "IDLE", NULL, NULL, INDIGO_IDLE_STATE, 0);
		OK_PROPERTY = indigo_init_light_property(NULL, "", "OK", NULL, NULL, INDIGO_OK_STATE, 0);
		BUSY_PROPERTY = indigo_init_light_property(NULL, "", "BUSY", NULL, NULL, INDIGO_BUSY_STATE, 0);
		ALERT_PROPERTY = indigo_init_light_property(NULL, "", "ALERT", NULL, NULL, INDIGO_ALERT_STATE, 0);
	}

	pthread_mutex_unlock(&client_mutex);
	pthread_mutex_unlock(&device_mutex);
#if !defined(INDIGO_CLIENT)
	indigo_attach_device(&indigo_session_device);
#endif
	return INDIGO_OK;
}

indigo_result indigo_attach_device(indigo_device *device) {
	static int max_index = -1;
	if (!is_started || device == NULL)
		return INDIGO_FAILED;
	pthread_mutex_lock(&device_mutex);
	INDIGO_DEBUG(indigo_trace_bus("B <- Attach device '%s'", device->name));
	for (int i = 0; i < MAX_DEVICES; i++) {
		if (devices[i] == NULL) {
			if (i > max_index) {
				max_index = i;
				INDIGO_TRACE(indigo_trace("%d devices attached", max_index + 1));
			}
			devices[i] = device;
			device->access_token = 0;
			// Keep concurrent bus callbacks out until the device is initialized.
			if (device->attach != NULL) {
				device->last_result = device->attach(device);
			}
			pthread_mutex_unlock(&device_mutex);
			if (!device->is_remote && device->change_property) {
				indigo_property *property = indigo_init_switch_property(NULL, device->name, CONFIG_PROPERTY_NAME, NULL, NULL, INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 1);
				indigo_init_switch_item(property->items, CONFIG_LOAD_ITEM_NAME, NULL, true);
				device->change_property(device, NULL, property);
				indigo_release_property(property);
			}
			pthread_mutex_lock(&device_mutex);
			device->access_token = indigo_get_device_token(device->name);
			pthread_mutex_unlock(&device_mutex);
			return INDIGO_OK;
		}
	}
	pthread_mutex_unlock(&device_mutex);
	indigo_error("[%s:%d] Max device count reached", __FUNCTION__, __LINE__);
	return INDIGO_TOO_MANY_ELEMENTS;
}

indigo_result indigo_attach_client(indigo_client *client) {
	static int max_index = -1;
	if (!is_started || client == NULL)
		return INDIGO_FAILED;
	pthread_mutex_lock(&client_mutex);
	for (int i = 0; i < MAX_CLIENTS; i++) {
		if (clients[i] == NULL) {
			if (i > max_index) {
				max_index = i;
				INDIGO_TRACE(indigo_trace("%d clients attached", max_index + 1));
			}
			clients[i] = client;
			client_generations[i] = ++last_client_generation;
			pthread_mutex_unlock(&client_mutex);
			if (client->attach != NULL) {
				client->last_result = client->attach(client);
			}
			INDIGO_DEBUG(indigo_trace_bus("B <- Attach client '%s'", client->name));
			return INDIGO_OK;
		}
	}
	pthread_mutex_unlock(&client_mutex);
	indigo_error("[%s:%d] Max client count reached", __FUNCTION__, __LINE__);
	return INDIGO_TOO_MANY_ELEMENTS;
}

indigo_result indigo_detach_device(indigo_device *device) {
	if (!is_started || device == NULL)
		return INDIGO_FAILED;
	pthread_mutex_lock(&device_mutex);
	INDIGO_DEBUG(indigo_trace_bus("B <- Detach device '%s'", device->name));
	for (int i = 0; i < MAX_DEVICES; i++) {
		if (devices[i] == device) {
			devices[i] = NULL;
			pthread_mutex_unlock(&device_mutex);
			if (device->detach != NULL) {
				indigo_property *all_properties = indigo_init_text_property(NULL, device->name, "", "", "", INDIGO_OK_STATE, INDIGO_RO_PERM, 0);
				indigo_delete_property(device, all_properties, NULL);
				indigo_release_property(all_properties);
				device->last_result = device->detach(device);
			}
			// the driver unregisters its operations on detach, this only drops the ones it left behind
			indigo_client_ref no_client = { NULL, 0 };
			release_detach_aborts(no_client, device);
			return INDIGO_OK;
		}
	}
	pthread_mutex_unlock(&device_mutex);
	return INDIGO_NOT_FOUND;
}

indigo_result indigo_detach_client(indigo_client *client) {
	if (!is_started || client == NULL)
		return INDIGO_FAILED;
	pthread_mutex_lock(&client_mutex);
	INDIGO_DEBUG(indigo_trace_bus("B <- Detach client '%s'", client->name));
	for (int i = 0; i < MAX_CLIENTS; i++) {
		if (clients[i] == client) {
			indigo_client_ref ref = { client, client_generations[i] };
			clients[i] = NULL;
			client_generations[i] = 0;
			pthread_mutex_unlock(&client_mutex);
			if (client->detach != NULL) {
				client->last_result = client->detach(client);
			}
			release_detach_aborts(ref, NULL);
			return INDIGO_OK;
		}
	}
	pthread_mutex_unlock(&client_mutex);
	return INDIGO_NOT_FOUND;
}

indigo_result indigo_enumerate_properties(indigo_client *client, indigo_property *property) {
	if (!is_started) {
		return INDIGO_FAILED;
	}
	pthread_mutex_lock(&device_mutex);
	INDIGO_TRACE(indigo_trace_property("Enumerate", client, property, false, false));
	for (int i = 0; i < MAX_DEVICES; i++) {
		indigo_device *device = devices[i];
		if (device != NULL && device->enumerate_properties != NULL) {
			bool route = *property->device == 0;
			route = route || !strcmp(property->device, device->name);
			route = route || (indigo_use_host_suffix && *device->name == '@' && strstr(property->device, device->name));
			route = route || (!indigo_use_host_suffix && *device->name == '@');
			if (route) {
				device->last_result = device->enumerate_properties(device, client, property);
			}
		}
	}
	pthread_mutex_unlock(&device_mutex);
	return INDIGO_OK;
}

// true if name is "<device> @ host" for the remote-server adapter named "@ host"
static bool has_host_suffix(const char *name, const char *adapter_name) {
	size_t name_length = strlen(name), adapter_length = strlen(adapter_name);
	return name_length > adapter_length + 1 && name[name_length - adapter_length - 1] == ' ' && !strcmp(name + name_length - adapter_length, adapter_name);
}

indigo_result indigo_change_property(indigo_client *client, indigo_property *property) {
	if (!is_started || property == NULL)
		return INDIGO_FAILED;
	pthread_mutex_lock(&device_mutex);
	INDIGO_TRACE(indigo_trace_property("Change", client, property, false, true));
	// without host suffixes a request for a local device must not reach remote servers, it may carry a local token; the session device
	// is exempt, its name "Server" is also the name of the server device of every remote server, which must stay reachable
	bool local = false;
	if (!indigo_use_host_suffix && *property->device) {
		for (int i = 0; i < MAX_DEVICES && !local; i++) {
			local = devices[i] != NULL && *devices[i]->name != '@' && !strcmp(property->device, devices[i]->name);
#if !defined(INDIGO_CLIENT)
			local = local && devices[i] != &indigo_session_device;
#endif
		}
	}
	for (int i = 0; i < MAX_DEVICES; i++) {
		indigo_device *device = devices[i];
		if (device != NULL && device->change_property != NULL) {
			bool route = *property->device == 0;
			route = route || !strcmp(property->device, device->name);
			route = route || (indigo_use_host_suffix && *device->name == '@' && has_host_suffix(property->device, device->name));
			route = route || (!indigo_use_host_suffix && *device->name == '@' && !local);
			if (route) {
				if (device->access_token != 0 && device->access_token != property->access_token && property->access_token != indigo_get_master_token()) {
					indigo_send_message(device, NULL, "Device '%s' is protected or locked for exclusive access", device->name);
					continue;
				}
				device->last_result = device->change_property(device, client, property);
			}
		}
	}
	pthread_mutex_unlock(&device_mutex);
	return INDIGO_OK;
}

indigo_result indigo_enable_blob(indigo_client *client, indigo_property *property, indigo_enable_blob_mode mode) {
	if (!is_started || property == NULL)
		return INDIGO_FAILED;
	pthread_mutex_lock(&device_mutex);
	INDIGO_TRACE(indigo_trace_property(mode != INDIGO_ENABLE_BLOB_NEVER ? "Enable BLOB mode" :  "Disable BLOB mode", client, property, false, false));
	for (int i = 0; i < MAX_DEVICES; i++) {
		indigo_device *device = devices[i];
		if (device != NULL && device->enable_blob != NULL) {
			bool route = *property->device == 0;
			route = route || !strcmp(property->device, device->name);
			route = route || (indigo_use_host_suffix && *device->name == '@' && strstr(property->device, device->name));
			route = route || (!indigo_use_host_suffix && *device->name == '@');
			if (route) {
				device->last_result = device->enable_blob(device, client, property, mode);
			}
		}
	}
	pthread_mutex_unlock(&device_mutex);
	return INDIGO_OK;
}

// Permission publication is independent of whether a RO snapshot is ready (OK).
static void sync_blob_permissions(indigo_property *property) {
	if (property->type != INDIGO_BLOB_VECTOR) {
		return;
	}
	bool writable = property->perm == INDIGO_WO_PERM;
	pthread_mutex_lock(&blob_mutex);
	for (int i = 0; i < MAX_BLOBS; i++) {
		indigo_blob_entry *entry = blobs[i];
		if (entry != NULL && entry->property == property) {
			pthread_mutex_lock(&entry->mutext);
			blob_record *record = (blob_record *)entry;
			if (record->writable != writable) {
				clear_blob_content(entry);
				record->writable = writable;
			}
			pthread_mutex_unlock(&entry->mutext);
		}
	}
	pthread_mutex_unlock(&blob_mutex);
}

indigo_result indigo_define_property_to_client(indigo_device *device, indigo_client *client, indigo_property *property, const char *format, ...) {
	if (!is_started || property == NULL || client == NULL)
		return INDIGO_FAILED;
	sync_blob_permissions(property);
	if (!property->hidden) {
		pthread_mutex_lock(&client_mutex);
		INDIGO_TRACE(indigo_trace_property("Define to client", client, property, true, true));
		property->defined = true;
		char message[INDIGO_VALUE_SIZE];
		if (format != NULL) {
			va_list args;
			va_start(args, format);
			vsnprintf(message, INDIGO_VALUE_SIZE, format, args);
			va_end(args);
		}
		if (indigo_use_blob_caching && property->type == INDIGO_BLOB_VECTOR && property->perm == INDIGO_WO_PERM) {
			pthread_mutex_lock(&blob_mutex);
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				indigo_blob_entry *entry = NULL;
				int free_index = -1;
				for (int j = 0; j < MAX_BLOBS; j++) {
					entry = blobs[j];
					if (entry && entry->item == item) {
						break;
					}
					if (entry == NULL && free_index == -1) {
						free_index = j;
					}
					entry = NULL;
				}
				if (entry == NULL && free_index >= 0) {
					entry = blobs[free_index] = create_blob(property, item);
				}
				if (entry == NULL) {
					pthread_mutex_unlock(&blob_mutex);
					pthread_mutex_unlock(&client_mutex);
					indigo_error("[%s:%d] Max BLOB count reached", __FUNCTION__, __LINE__);
					return INDIGO_TOO_MANY_ELEMENTS;
				}
			}
			pthread_mutex_unlock(&blob_mutex);
		}
		if (client->define_property != NULL) {
			client->last_result = client->define_property(client, device, property, NULL);
			if (format && client->last_result == INDIGO_OK && client->send_message) {
				client->last_result = client->send_message(client, device, property, message);
			}
		}
		pthread_mutex_unlock(&client_mutex);
	}
	return INDIGO_OK;
}

indigo_result indigo_define_property(indigo_device *device, indigo_property *property, const char *format, ...) {
	if (!is_started || property == NULL)
		return INDIGO_FAILED;
	sync_blob_permissions(property);
	if (!property->hidden) {
		pthread_mutex_lock(&client_mutex);
		INDIGO_TRACE(indigo_trace_property("Define", NULL, property, true, true));
		property->defined = true;
		char message[INDIGO_VALUE_SIZE];
		if (format != NULL) {
			va_list args;
			va_start(args, format);
			vsnprintf(message, INDIGO_VALUE_SIZE, format, args);
			va_end(args);
		}
		if (indigo_use_blob_caching && property->type == INDIGO_BLOB_VECTOR && property->perm == INDIGO_WO_PERM) {
			pthread_mutex_lock(&blob_mutex);
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				indigo_blob_entry *entry = NULL;
				int free_index = -1;
				for (int j = 0; j < MAX_BLOBS; j++) {
					entry = blobs[j];
					if (entry && entry->item == item) {
						break;
					}
					if (entry == NULL && free_index == -1) {
						free_index = j;
					}
					entry = NULL;
				}
				if (entry == NULL && free_index >= 0) {
					entry = blobs[free_index] = create_blob(property, item);
				}
				if (entry == NULL) {
					pthread_mutex_unlock(&blob_mutex);
					pthread_mutex_unlock(&client_mutex);
					indigo_error("[%s:%d] Max BLOB count reached", __FUNCTION__, __LINE__);
					return INDIGO_TOO_MANY_ELEMENTS;
				}
			}
			pthread_mutex_unlock(&blob_mutex);
		}
		save_previous_state(property);
		for (int i = 0; i < MAX_CLIENTS; i++) {
			indigo_client *client = clients[i];
			if (client != NULL && client->define_property != NULL) {
				client->last_result = client->define_property(client, device, property, NULL);
				if (format && client->last_result == INDIGO_OK && client->send_message) {
					client->last_result = client->send_message(client, device, property, message);
				}
			}
		}
		clear_sending(property);
		pthread_mutex_unlock(&client_mutex);
	}
	return INDIGO_OK;
}

indigo_result indigo_update_property_to_client(indigo_device *device, indigo_client *client, indigo_property *property, const char *format, ...) {
	if (!is_started || property == NULL || property->type == INDIGO_BLOB_VECTOR)
		return INDIGO_FAILED;
	if (!property->hidden && !device->dont_update) {
		pthread_mutex_lock(&client_mutex);
		char message[INDIGO_VALUE_SIZE];
		INDIGO_TRACE(indigo_trace_property("Update", NULL, property, false, true));
		if (format != NULL) {
			va_list args;
			va_start(args, format);
			vsnprintf(message, INDIGO_VALUE_SIZE, format, args);
			va_end(args);
		}
		if (client != NULL && client->update_property != NULL) {
			client->last_result = client->update_property(client, device, property, NULL);
			if (format && client->last_result == INDIGO_OK && client->send_message) {
				client->last_result = client->send_message(client, device, property, message);
			}
		}
		pthread_mutex_unlock(&client_mutex);
	}
	return INDIGO_OK;
}

indigo_result indigo_update_property(indigo_device *device, indigo_property *property, const char *format, ...) {
	if (!is_started || property == NULL)
		return INDIGO_FAILED;
	sync_blob_permissions(property);
	if (!property->hidden && !device->dont_update) {
		pthread_mutex_lock(&client_mutex);
		char message[INDIGO_VALUE_SIZE];
		int count = property->count;
		if (property->perm == INDIGO_WO_PERM) {
			property->count = 0;
		}
		if (format != NULL) {
			property->do_update = true;
		}
		save_previous_state(property);
		INDIGO_TRACE(indigo_trace_property("Update", NULL, property, false, true));
		if (format != NULL) {
			va_list args;
			va_start(args, format);
			vsnprintf(message, INDIGO_VALUE_SIZE, format, args);
			va_end(args);
		}
		if (indigo_use_blob_caching && property->type == INDIGO_BLOB_VECTOR && property->perm == INDIGO_RO_PERM && property->state == INDIGO_OK_STATE) {
			pthread_mutex_lock(&blob_mutex);
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				indigo_blob_entry *entry = NULL;
				int free_index = -1;
				for (int j = 0; j < MAX_BLOBS; j++) {
					entry = blobs[j];
					if (entry && entry->item == item) {
						break;
					}
					if (entry == NULL && free_index == -1) {
						free_index = j;
					}
					entry = NULL;
				}
				if (entry == NULL && free_index >= 0) {
					entry = blobs[free_index] = create_blob(property, item);
				}
				if (entry) {
					pthread_mutex_lock(&entry->mutext);
					if (((blob_record *)entry)->uploaded) {
						clear_blob_content(entry);
					}
					((blob_record *)entry)->item = *item;
					((blob_record *)entry)->item.blob.value = NULL;
					((blob_record *)entry)->item.blob.size = 0;
					INDIGO_COPY_NAME(entry->format, item->blob.format);
					if (item->blob.size) {
						entry->content = indigo_safe_realloc(entry->content, entry->size = item->blob.size);
						memcpy(entry->content, item->blob.value, entry->size);
					} else if (entry->content) {
						free(entry->content);
						entry->size = 0;
						entry->content = NULL;
					}
					pthread_mutex_unlock(&entry->mutext);
				} else {
					pthread_mutex_unlock(&blob_mutex);
					pthread_mutex_unlock(&client_mutex);
					indigo_error("[%s:%d] Max BLOB count reached", __FUNCTION__, __LINE__);
					return INDIGO_TOO_MANY_ELEMENTS;
				}
			}
			pthread_mutex_unlock(&blob_mutex);
		}
		for (int i = 0; i < MAX_CLIENTS; i++) {
			indigo_client *client = clients[i];
			if (client != NULL && client->update_property != NULL && (property->do_update || client->force_property_updates)) {
				client->last_result = client->update_property(client, device, property, NULL);
				if (format && client->last_result == INDIGO_OK && client->send_message) {
					client->last_result = client->send_message(client, device, property, message);
				}
			}
		}
		clear_sending(property);
		property->count = count;
		pthread_mutex_unlock(&client_mutex);
	}
	return INDIGO_OK;
}

indigo_result indigo_reject_change(indigo_device *device, indigo_property *property, const char *format, ...) {
	if (property == NULL) {
		return INDIGO_FAILED;
	}
	char message[INDIGO_VALUE_SIZE] = { 0 };
	if (format != NULL) {
		va_list args;
		va_start(args, format);
		vsnprintf(message, INDIGO_VALUE_SIZE, format, args);
		va_end(args);
	}
	if (property->state == INDIGO_BUSY_STATE) {
		// A BUSY property belongs to a running operation; a state written here would race with the updates of that operation, so the
		// refusal is only told.
		return indigo_send_message(device, BUSY_PROPERTY, "%s", *message ? message : "Another operation is in progress");
	}
	// Every item is forced, because an unchanged value would otherwise be suppressed and the client
	// would not learn which values it has to roll back.
	for (int i = 0; i < property->count; i++) {
		property->items[i].do_update = true;
	}
	property->state = INDIGO_ALERT_STATE;
	if (format == NULL) {
		return indigo_update_property(device, property, NULL);
	}
	return indigo_update_property(device, property, "%s", message);
}

indigo_result indigo_delete_property(indigo_device *device, indigo_property *property, const char *format, ...) {
	if (!is_started || property == NULL)
		return INDIGO_FAILED;
	if (!property->hidden) {
		pthread_mutex_lock(&client_mutex);
		INDIGO_TRACE(indigo_trace_property("Remove", NULL, property, false, false));
		property->defined = false;
		char message[INDIGO_VALUE_SIZE];
		if (format != NULL) {
			va_list args;
			va_start(args, format);
			vsnprintf(message, INDIGO_VALUE_SIZE, format, args);
			va_end(args);
		}
		for (int i = 0; i < MAX_CLIENTS; i++) {
			indigo_client *client = clients[i];
			if (client != NULL && client->delete_property != NULL) {
				client->last_result = client->delete_property(client, device, property, NULL);
				if (format && client->last_result == INDIGO_OK && client->send_message) {
					client->last_result = client->send_message(client, device, property, message);
				}
			}
		}
		pthread_mutex_unlock(&client_mutex);
	}
	return INDIGO_OK;
}

indigo_result indigo_send_message(indigo_device *device, indigo_property *property, const char *format, ...) {
	if (!is_started) {
		return INDIGO_FAILED;
	}
	pthread_mutex_lock(&client_mutex);
	char message[INDIGO_VALUE_SIZE] = { 0 };
	if (format != NULL) {
		va_list args;
		va_start(args, format);
		vsnprintf(message, INDIGO_VALUE_SIZE, format, args);
		va_end(args);
	}
	if (property == IDLE_PROPERTY || property == OK_PROPERTY || property == BUSY_PROPERTY || property == ALERT_PROPERTY) {
		INDIGO_COPY_NAME(property->device, device->name);
	}
	INDIGO_DEBUG(indigo_trace_bus("B <- Sent message '%s'", message));
	for (int i = 0; i < MAX_CLIENTS; i++) {
		indigo_client *client = clients[i];
		if (client != NULL && client->send_message != NULL) {
			client->last_result = client->send_message(client, device, property, message);
		}
	}
	pthread_mutex_unlock(&client_mutex);
	return INDIGO_OK;
}

indigo_result indigo_stop() {
	INDIGO_DEBUG(indigo_trace_bus("B <- Stop bus"));
	if (is_started) {
#if !defined(INDIGO_CLIENT)
		indigo_detach_device(&indigo_session_device);
#endif
		pthread_mutex_lock(&client_mutex);
		for (int i = 0; i < MAX_CLIENTS; i++) {
			indigo_client *client = clients[i];
			if (client != NULL && client->detach != NULL) {
				clients[i] = NULL;
				client->last_result = client->detach(client);
			}
		}
		pthread_mutex_unlock(&client_mutex);
		pthread_mutex_lock(&device_mutex);
		for (int i = 0; i < MAX_DEVICES; i++) {
			indigo_device *device = devices[i];
			if (device != NULL) {
				indigo_error("INDIGO Bus: can't stop, '%s' is attached", device->name);
				pthread_mutex_unlock(&device_mutex);
				return INDIGO_BUSY;
			}
		}
		pthread_mutex_unlock(&device_mutex);
#if !defined(INDIGO_CLIENT)
		indigo_queue_delete(&indigo_background_queue);
#endif
		is_started = false;
	}
	return INDIGO_OK;
}

// a reused text property owns the long values of its items; release them before the initialisation clears the items
static void release_long_text_values(indigo_property *property) {
	if (property->type == INDIGO_TEXT_VECTOR) {
		for (int i = 0; i < property->allocated_count; i++) {
			indigo_safe_free(property->items[i].text.long_value);
			property->items[i].text.long_value = NULL;
		}
	}
}

indigo_property *indigo_init_text_property(indigo_property *property, const char *device, const char *name, const char *group, const char *label, indigo_property_state state, indigo_property_perm perm, int count) {
	assert(device != NULL);
	assert(name != NULL);
	int size = sizeof(indigo_property)+count*(sizeof(indigo_item));
	int allocated_count = count;
	if (property == NULL) {
		property = indigo_safe_malloc(size);
	} else {
		release_long_text_values(property);
		property = indigo_resize_property(property, count);
		allocated_count = property->allocated_count;
	}
	memset(property, 0, size);
	INDIGO_COPY_NAME(property->device, device);
	INDIGO_COPY_NAME(property->name, name);
	INDIGO_COPY_NAME(property->group, group ? group : "");
	INDIGO_COPY_VALUE(property->label, label ? label : "");
	property->type = INDIGO_TEXT_VECTOR;
	property->state = state;
	property->perm = perm;
	property->version = INDIGO_VERSION_CURRENT;
	property->count = count;
	property->allocated_count = allocated_count;
	return property;
}

indigo_property *indigo_init_number_property(indigo_property *property, const char *device, const char *name, const char *group, const char *label, indigo_property_state state, indigo_property_perm perm, int count) {
	assert(device != NULL);
	assert(name != NULL);
	int size = sizeof(indigo_property) + count * sizeof(indigo_item);
	int allocated_count = count;
	if (property == NULL) {
		property = indigo_safe_malloc(size);
	} else {
		release_long_text_values(property);
		property = indigo_resize_property(property, count);
		allocated_count = property->allocated_count;
	}
	memset(property, 0, size);
	INDIGO_COPY_NAME(property->device, device);
	INDIGO_COPY_NAME(property->name, name);
	INDIGO_COPY_NAME(property->group, group ? group : "");
	INDIGO_COPY_VALUE(property->label, label ? label : "");
	property->type = INDIGO_NUMBER_VECTOR;
	property->state = state;
	property->perm = perm;
	property->version = INDIGO_VERSION_CURRENT;
	property->count = count;
	property->allocated_count = allocated_count;
	return property;
}

indigo_property *indigo_init_switch_property(indigo_property *property, const char *device, const char *name, const char *group, const char *label, indigo_property_state state, indigo_property_perm perm, indigo_rule rule, int count) {
	assert(device != NULL);
	assert(name != NULL);
	int size = sizeof(indigo_property) + count * sizeof(indigo_item);
	int allocated_count = count;
	if (property == NULL) {
		property = indigo_safe_malloc(size);
	} else {
		release_long_text_values(property);
		property = indigo_resize_property(property, count);
		allocated_count = property->allocated_count;
	}
	memset(property, 0, size);
	INDIGO_COPY_NAME(property->device, device);
	INDIGO_COPY_NAME(property->name, name);
	INDIGO_COPY_NAME(property->group, group ? group : "");
	INDIGO_COPY_VALUE(property->label, label ? label : "");
	property->type = INDIGO_SWITCH_VECTOR;
	property->state = state;
	property->perm = perm;
	property->rule = rule;
	property->version = INDIGO_VERSION_CURRENT;
	property->count = count;
	property->allocated_count = allocated_count;
	return property;
}

indigo_property *indigo_init_light_property(indigo_property *property, const char *device, const char *name, const char *group, const char *label, indigo_property_state state, int count) {
	assert(device != NULL);
	assert(name != NULL);
	int size = sizeof(indigo_property) + count * sizeof(indigo_item);
	int allocated_count = count;
	if (property == NULL) {
		property = indigo_safe_malloc(size);
	} else {
		release_long_text_values(property);
		property = indigo_resize_property(property, count);
		allocated_count = property->allocated_count;
	}
	memset(property, 0, size);
	INDIGO_COPY_NAME(property->device, device);
	INDIGO_COPY_NAME(property->name, name);
	INDIGO_COPY_NAME(property->group, group ? group : "");
	INDIGO_COPY_VALUE(property->label, label ? label : "");
	property->type = INDIGO_LIGHT_VECTOR;
	property->perm = INDIGO_RO_PERM;
	property->state = state;
	property->version = INDIGO_VERSION_CURRENT;
	property->count = count;
	property->allocated_count = allocated_count;
	return property;
}

indigo_property *indigo_init_blob_property(indigo_property *property, const char *device, const char *name, const char *group, const char *label, indigo_property_state state, int count) {
	return indigo_init_blob_property_p(property, device, name, group, label, state, INDIGO_RO_PERM, count);
}

indigo_property *indigo_init_blob_property_p(indigo_property *property, const char *device, const char *name, const char *group, const char *label, indigo_property_state state, indigo_property_perm perm, int count) {
	assert(device != NULL);
	assert(name != NULL);
	if (perm == INDIGO_RW_PERM) {
		perm = INDIGO_RO_PERM;
	}
	int size = sizeof(indigo_property) + count * sizeof(indigo_item);
	int allocated_count = count;
	if (property == NULL) {
		property = indigo_safe_malloc(size);
	} else {
		release_long_text_values(property);
		property = indigo_resize_property(property, count);
		allocated_count = property->allocated_count;
	}
	memset(property, 0, size);
	INDIGO_COPY_NAME(property->device, device);
	INDIGO_COPY_NAME(property->name, name);
	INDIGO_COPY_NAME(property->group, group ? group : "");
	INDIGO_COPY_VALUE(property->label, label ? label : "");
	property->type = INDIGO_BLOB_VECTOR;
	property->perm = perm;
	property->state = state;
	property->version = INDIGO_VERSION_CURRENT;
	property->count = count;
	property->allocated_count = allocated_count;
	return property;
}

indigo_property *indigo_resize_property(indigo_property *property, int count) {
	assert(property != NULL);
	if (property->count == count) {
		return property;
	}
	if (property->type == INDIGO_BLOB_VECTOR) {
		pthread_mutex_lock(&blob_mutex);
		int indices[MAX_BLOBS];
		for (int j = 0; j < MAX_BLOBS; j++) {
			indices[j] = -1;
			indigo_blob_entry *entry = blobs[j];
			if (entry && entry->property == property) {
				int index = (int)(entry->item - property->items);
				if (index >= count) {
					retire_blob(j);
				} else {
					indices[j] = index;
				}
			}
		}
		if (count > property->allocated_count) {
			property = indigo_safe_realloc(property, sizeof(indigo_property) + count * sizeof(indigo_item));
			property->allocated_count = count;
			for (int j = 0; j < MAX_BLOBS; j++) {
				if (indices[j] >= 0) {
					indigo_blob_entry *entry = blobs[j];
					pthread_mutex_lock(&entry->mutext);
					entry->property = property;
					entry->item = property->items + indices[j];
					pthread_mutex_unlock(&entry->mutext);
				}
			}
		}
		pthread_mutex_unlock(&blob_mutex);
	} else if (count > property->allocated_count) {
		property = indigo_safe_realloc(property, sizeof(indigo_property) + count * sizeof(indigo_item));
		property->allocated_count = count;
	}
	assert(property != NULL);
	if (count > property->count) {
		memset(property->items + property->count, 0, (count - property->count) * sizeof(indigo_item));
	}
	property->count = count;
	return property;
}

indigo_property *indigo_copy_property(indigo_property *copy, indigo_property *property) {
	if (copy == property) {
		return copy;
	}
	int allocated_count = property->allocated_count;
	if (copy == NULL) {
		copy = indigo_safe_malloc(sizeof(indigo_property) + allocated_count * sizeof(indigo_item));
	} else {
		if (copy->type == INDIGO_TEXT_VECTOR) {
			indigo_clear_property(copy);
		}
		copy = indigo_resize_property(copy, property->count);
		allocated_count = copy->allocated_count;
	}
	memcpy(copy, property, sizeof(indigo_property) + property->count * sizeof(indigo_item));
	copy->allocated_count = allocated_count;
	memset(copy->items + copy->count, 0, (allocated_count - copy->count) * sizeof(indigo_item));
	if (copy->type == INDIGO_TEXT_VECTOR) {
		for (int k = 0; k < copy->count; k++) {
			indigo_item *item = copy->items + k;
			if (item->text.long_value) {
				// memcpy duplicated the source pointer, drop it so a private buffer is allocated
				item->text.long_value = NULL;
				indigo_set_text_item_value(item, property->items[k].text.long_value);
			}
		}
	}
	return copy;
}

static void release_dependencies(indigo_property *property) {
	if (property->type == INDIGO_BLOB_VECTOR) {
		pthread_mutex_lock(&blob_mutex);
		for (int i = 0; i < property->allocated_count; i++) {
			indigo_item *item = property->items + i;
			for (int j = 0; j < MAX_BLOBS; j++) {
				indigo_blob_entry *entry = blobs[j];
				if (entry && entry->item == item) {
					retire_blob(j);
					break;
				}
			}
			if (property->perm == INDIGO_WO_PERM) {
				indigo_safe_free(item->blob.value);
			}
		}
		pthread_mutex_unlock(&blob_mutex);
	} else if (property->type == INDIGO_TEXT_VECTOR) {
		for (int i = 0; i < property->allocated_count; i++) {
			indigo_safe_free(property->items[i].text.long_value);
		}
	}
}

indigo_property *indigo_clear_property(indigo_property *property) {
	release_dependencies(property);
	int allocated_count = property->allocated_count;
	memset(property, 0, sizeof(indigo_property) + allocated_count * sizeof(indigo_item));
	property->allocated_count = allocated_count;
	return property;
}


void indigo_release_property(indigo_property *property) {
	if (property == NULL) {
		return;
	}
	release_dependencies(property);
	indigo_safe_free(property);
}

static indigo_blob_entry *lookup_blob(indigo_item *item, indigo_property *property, bool retain) {
	indigo_blob_entry *found = NULL;
	pthread_mutex_lock(&blob_mutex);
	for (int j = 0; j < MAX_BLOBS; j++) {
		indigo_blob_entry *entry = blobs[j];
		if (entry) {
			blob_record *record = (blob_record *)entry;
			bool match = property ? !strncmp(record->device, property->device, INDIGO_NAME_SIZE) && !strncmp(record->property, property->name, INDIGO_NAME_SIZE) && !strncmp(record->item.name, item->name, INDIGO_NAME_SIZE) : entry->item == item;
			if (match) {
				if (retain) {
					record->references++;
				}
				found = entry;
				break;
			}
		}
	}
	pthread_mutex_unlock(&blob_mutex);
	return found;
}

indigo_blob_entry *indigo_validate_blob(indigo_item *item) {
	return lookup_blob(item, NULL, false);
}

indigo_blob_entry *indigo_find_blob(indigo_property *property, indigo_item *item) {
	assert(property != NULL);
	assert(item != NULL);
	return lookup_blob(item, property, false);
}

indigo_blob_entry *indigo_acquire_blob(indigo_item *item) {
	return lookup_blob(item, NULL, true);
}

indigo_blob_entry *indigo_acquire_blob_by_name(indigo_property *property, indigo_item *item) {
	assert(property != NULL);
	assert(item != NULL);
	return lookup_blob(item, property, true);
}

void indigo_release_blob(indigo_blob_entry *entry) {
	if (entry) {
		pthread_mutex_lock(&blob_mutex);
		blob_record *record = (blob_record *)entry;
		assert(record->references > 0);
		if (--record->references == 0 && record->retired) {
			destroy_blob(entry);
		}
		pthread_mutex_unlock(&blob_mutex);
	}
}

void indigo_init_text_item(indigo_item *item, const char *name, const char *label, const char *format, ...) {
	assert(item != NULL);
	assert(name != NULL);
	memset(item, 0, sizeof(indigo_item));
	INDIGO_COPY_NAME(item->name, name);
	INDIGO_COPY_VALUE(item->label, label ? label : "");
	va_list args;
	va_start(args, format);
	vsnprintf(item->text.value, INDIGO_VALUE_SIZE, format, args);
	va_end(args);
	INDIGO_COPY_VALUE(item->text.previous_value, item->text.value);
}

void indigo_init_text_item_raw(indigo_item *item, const char *name, const char *label, const char *value) {
	assert(item != NULL);
	assert(name != NULL);
	memset(item, 0, sizeof(indigo_item));
	INDIGO_COPY_NAME(item->name, name);
	INDIGO_COPY_VALUE(item->label, label ? label : "");
	indigo_set_text_item_value(item, value);
	INDIGO_COPY_VALUE(item->text.previous_value, item->text.value);
	item->do_update = false;
}

void indigo_init_number_item(indigo_item *item, const char *name, const char *label, double min, double max, double step, double value) {
	assert(item != NULL);
	assert(name != NULL);
	memset(item, 0, sizeof(indigo_item));
	INDIGO_COPY_NAME(item->name, name);
	INDIGO_COPY_VALUE(item->label, label ? label : "");
	INDIGO_COPY_VALUE(item->number.format, "%g");
	item->number.min = min;
	item->number.max = max;
	item->number.step = step;
	item->number.target = item->number.value = item->number.default_value = item->number.previous_target = item->number.previous_value = value;
}

void indigo_init_switch_item(indigo_item *item, const char *name, const char *label, bool value) {
	assert(item != NULL);
	assert(name != NULL);
	memset(item, 0, sizeof(indigo_item));
	INDIGO_COPY_NAME(item->name, name);
	INDIGO_COPY_VALUE(item->label, label ? label : "");
	item->sw.value = item->sw.default_value = item->sw.previous_value = item->sw.target = value;
}

void indigo_init_light_item(indigo_item *item, const char *name, const char *label, indigo_property_state value) {
	assert(item != NULL);
	assert(name != NULL);
	memset(item, 0, sizeof(indigo_item));
	INDIGO_COPY_NAME(item->name, name);
	INDIGO_COPY_VALUE(item->label, label ? label : "");
	item->light.value = item->light.previous_value = value;
}

void indigo_init_blob_item(indigo_item *item, const char *name, const char *label) {
	assert(item != NULL);
	assert(name != NULL);
	memset(item, 0, sizeof(indigo_item));
	INDIGO_COPY_NAME(item->name, name);
	INDIGO_COPY_VALUE(item->label, label ? label : "");
}

void *indigo_alloc_blob_buffer(long size) {
	size += 2880;
	int mod2880 = size % 2880;
	if (mod2880) {
		return indigo_safe_malloc(size + 2880 - mod2880);
	}
	return indigo_safe_malloc(size);
}

bool indigo_download_blob(char *url, void **value, long *size, char *format) {
	char host[256];
	int port = 80;
	char file[256];
	if (sscanf(url, "http://%255[^:]:%5d/%255[^\n]", host, &port, file) != 3) {
		return false;
	}
	indigo_uni_handle *handle = indigo_uni_client_tcp_socket(host, port, INDIGO_LOG_TRACE);
	if (handle == NULL) {
		return false;
	}
	indigo_uni_set_socket_read_timeout(handle, INDIGO_DELAY(30));
	indigo_uni_set_socket_write_timeout(handle, INDIGO_DELAY(5));
	char line[256];
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int length = snprintf(line, sizeof(line), "GET /%s HTTP/1.1\r\nAccept-Encoding: gzip\r\n\r\n", file);
#else
	int length = snprintf(line, sizeof(line), "GET /%s HTTP/1.1\r\n\r\n", file);
#endif
	if (indigo_uni_write(handle, line, length) < 0) {
		goto error_return;
	}
	if (indigo_uni_read_line(handle, line, sizeof(line) - 1) < 0) {
		goto error_return;
	}
	int http_result = 0;
	char http_response[256] = "No response";
	if (sscanf(line, "HTTP/1.1 %d %255[^\n]", &http_result, http_response) != 2 || http_result != 200) {
		goto error_return;
	}
	bool use_gzip = false;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	long uncompressed_content_len = 0;
#endif
	long content_len = 0;
	do {
		if (indigo_uni_read_line(handle, line, sizeof(line) - 1) < 0) {
			goto error_return;
		}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		if (!strncasecmp(line, "Content-Encoding: gzip", 22)) {
			use_gzip = true;
			continue;
		}
		if (sscanf(line, "X-Uncompressed-Content-Length: %20ld[^\n]", &uncompressed_content_len) == 1)
			continue;
#endif
		if (sscanf(line, "Content-Length: %20ld[^\n]", &content_len) == 1)
			continue;
	} while (line[0] != 0);
	if (content_len) {
		char *image_type = strrchr(file, '.');
		if (image_type && format != NULL) {
			INDIGO_COPY_NAME(format, image_type);
		}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		if (use_gzip) {
			*size = uncompressed_content_len;
			*value = indigo_safe_realloc(*value, *size);
			char *compressed_buffer = indigo_safe_malloc(content_len);
			handle->log_level = -abs(handle->log_level);
			if (indigo_uni_read(handle, compressed_buffer, content_len) < 0) {
				handle->log_level = abs(handle->log_level);
				free(compressed_buffer);
				goto error_return;
			}
			handle->log_level = -abs(handle->log_level);
			unsigned out_size = (unsigned)uncompressed_content_len;
			indigo_uni_decompress(compressed_buffer, (unsigned)content_len, *value, &out_size);
			free(compressed_buffer);
			indigo_uni_close(&handle);
			return true;
		} else {
			*size = content_len;
			*value = indigo_safe_realloc(*value, *size);
			memset(*value, 0, content_len);
			handle->log_level = -abs(handle->log_level);
			if (indigo_uni_read(handle, *value, *size) < 0) {
				handle->log_level = abs(handle->log_level);
				goto error_return;
			}
			handle->log_level = abs(handle->log_level);
			indigo_uni_close(&handle);
			return true;
		}
#else
		*size = content_len;
		*value = indigo_safe_realloc(*value, *size);
		if (indigo_uni_read(handle, *value, *size) < 0) {
			goto error_return;
		}
		indigo_uni_close(&handle);
		return true;
#endif
	} else {
		INDIGO_TRACE(indigo_trace("%d -> // No data expected"));
	}
error_return:
	indigo_uni_close(&handle);
	return false;
}

bool indigo_populate_http_blob_item(indigo_item *blob_item) {
	if ((blob_item->blob.url[0] == '\0') || strcmp(blob_item->name, CCD_IMAGE_ITEM_NAME)) {
		indigo_error("%s: url == \"\" or item != \"%s\"", __FUNCTION__, CCD_IMAGE_ITEM_NAME);
		return false;
	}
	return indigo_download_blob(blob_item->blob.url, &blob_item->blob.value, &blob_item->blob.size, blob_item->blob.format);
}

bool indigo_upload_http_blob_item(indigo_item *blob_item) {
	if ((blob_item->blob.url[0] == '\0') || strcmp(blob_item->name, CCD_IMAGE_ITEM_NAME)) {
		indigo_error("%s(): url == \"\" or item != \"%s\"", __FUNCTION__, CCD_IMAGE_ITEM_NAME);
		return false;
	}
	char host[256];
	int port = 80;
	char file[256];
	if (sscanf(blob_item->blob.url, "http://%255[^:]:%5d/%255[^\n]", host, &port, file) != 3) {
		return false;
	}
	indigo_uni_handle *handle = indigo_uni_client_tcp_socket(host, port, -INDIGO_LOG_TRACE);
	if (handle == NULL) {
		return false;
	}
	indigo_uni_set_socket_read_timeout(handle, INDIGO_DELAY(30));
	indigo_uni_set_socket_write_timeout(handle, INDIGO_DELAY(30));
	char line[256];
	int length = snprintf(line, sizeof(line), "PUT /%s HTTP/1.1\r\nContent-Length: %ld\r\n\r\n", file, blob_item->blob.size);
	if (indigo_uni_write(handle, line, length) < 0) {
		goto error_return;
	}
	if (indigo_uni_write(handle, blob_item->blob.value, blob_item->blob.size) < 0) {
		goto error_return;
	}
	if (indigo_uni_read_line(handle, line, sizeof(line) - 1) < 0) {
		goto error_return;
	}
	int http_result = 0;
	char http_response[256] = "No response";
	if (sscanf(line, "HTTP/1.1 %d %255[^\n]", &http_result, http_response) != 2 || http_result != 200) {
		goto error_return;
	}
	do {
		if (indigo_uni_read_line(handle, line, sizeof(line) - 1) < 0) {
			goto error_return;
		}
	} while (line[0] != 0);
	indigo_uni_close(&handle);
	return true;
error_return:
	indigo_uni_close(&handle);
	return false;
}

static bool indigo_get_hint(char *hints, const char *key, char *value) {
	bool is_key = true;
	bool kv_more = true;
	bool kv_end = false;
	bool is_quoted = false;
	int i = 0;
	char *c = hints;
	char ckey[INDIGO_NAME_SIZE];
	char cval[INDIGO_VALUE_SIZE];
	INDIGO_DEBUG(indigo_debug("%s(): hints = { %s\n }, looking for key '%s'", __FUNCTION__, hints, key));
	while (kv_more) {
		switch (*c) {
			case '\0':
				kv_more = false;
				kv_end = true;
				if (is_key) {
					ckey[i] = '\0';
				} else {
					cval[i] = '\0';
				}
				break;
			case ':':
				is_key = false;
				ckey[i] = '\0';
				i = 0;
				break;
			case ';':
				is_key = true;
				kv_end = true;
				cval[i] = '\0';
				i = 0;
				break;
			case '\\':
				c++;
				if (*c == '\0') {
					continue;
				} else {
					if (is_key) {
						if (i < INDIGO_NAME_SIZE - 1) {
							ckey[i++] = *c;
						}
					} else {
						if (i < INDIGO_VALUE_SIZE - 1) {
							cval[i++] = *c;
						}
					}
				}
				break;
			case '\"':
				is_quoted = !is_quoted;
				break;
			case ' ':
				if (is_quoted && !is_key) {
					if (i < INDIGO_VALUE_SIZE - 1) {
						cval[i++] = *c;
					}
				}
				break;
			default:
				if (is_key) {
					if (i < INDIGO_NAME_SIZE - 1) {
						ckey[i++] = *c;
					}
				} else {
					if (i < INDIGO_VALUE_SIZE - 1) {
						cval[i++] = *c;
					}
				}
			}
		c++;
		//printf("kw_end = %d, is_key = %d, is_quoted = %d\n", kv_end, is_key, is_quoted);
		if (kv_end) {
			if (!strncmp(ckey, key, INDIGO_NAME_SIZE)) {
				INDIGO_DEBUG(indigo_debug("%s(): hint found -> %s = %s\n", __FUNCTION__, ckey, cval));
				strncpy(value, cval, INDIGO_VALUE_SIZE - 1);
				value[INDIGO_VALUE_SIZE - 1] = '\0';
				return true;
			}
			i=0;
			kv_end = 0;
			ckey[0] = '\0';
			cval[0] = '\0';
		}
	}
	return false;
}

bool indigo_get_property_hint(indigo_property *property, const char *key, char *value) {
	return indigo_get_hint(property->hints, key, value);
}

bool indigo_get_item_hint(indigo_item *item, const char *key, char *value) {
	return indigo_get_hint(item->hints, key, value);
}

bool indigo_property_match(indigo_property *property, indigo_property *other) {
	if (property == NULL) {
		return false;
	}
	return other == NULL || ((other->type == 0 || property->type == other->type) && (*other->device == 0 || !strcmp(property->device, other->device)) && (*other->name == 0 || !strcmp(property->name, other->name)));
}

bool indigo_property_match_defined(indigo_property *property, indigo_property *other) {
	if (property == NULL) {
		return false;
	}
	if (!property->defined) {
		return false;
	}
	return other == NULL || ((other->type == 0 || property->type == other->type) && (*other->device == 0 || !strcmp(property->device, other->device)) && (*other->name == 0 || !strcmp(property->name, other->name)));
}

bool indigo_property_match_changeable(indigo_property *property, indigo_property *other) {
	if (property == NULL) {
		return false;
	}
	if (!property->defined) {
		return false;
	}
	if (property->perm == INDIGO_RO_PERM) {
		return false;
	}
	return other == NULL || ((other->type == 0 || property->type == other->type) && (*other->device == 0 || !strcmp(property->device, other->device)) && (*other->name == 0 || !strcmp(property->name, other->name)));
}

bool indigo_switch_match(indigo_item *item, indigo_property *other) {
	assert(item != NULL);
	assert(other != NULL);
	assert(other->type == INDIGO_SWITCH_VECTOR);
	for (int i = 0; i < other->count; i++) {
		indigo_item *other_item = other->items+i;
		if (!strcmp(item->name, other_item->name)) {
			return other_item->sw.value;
		}
	}
	return false;
}

void indigo_set_switch(indigo_property *property, indigo_item *item, bool value) {
	assert(property != NULL);
	assert(property->type == INDIGO_SWITCH_VECTOR);
	if (value && property->rule != INDIGO_ANY_OF_MANY_RULE) {
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			item->sw.value = false;
			if (item->sw.previous_value != value) {
				item->do_update = true;
				property->do_update = true;
			}
		}
	}
	item->sw.value = value;
	if (item->sw.previous_value != value) {
		item->do_update = true;
		property->do_update = true;
	}
}

indigo_item *indigo_get_item(indigo_property *property, const char *item_name) {
	assert(property != NULL);
	assert(item_name != NULL);
	for (int i = 0; i < property->count; i++)
		if (!strcmp(property->items[i].name, item_name))
			return property->items + i;
	return NULL;
}

bool indigo_get_switch(indigo_property *property, const char *item_name) {
	assert(property != NULL);
	assert(property->type == INDIGO_SWITCH_VECTOR);
	assert(item_name != NULL);
	for (int i = 0; i < property->count; i++)
		if (!strcmp(property->items[i].name, item_name))
			return property->items[i].sw.value;
	return false;
}

bool indigo_get_switch_target(indigo_property *property, const char *item_name) {
	assert(property != NULL);
	assert(property->type == INDIGO_SWITCH_VECTOR);
	assert(item_name != NULL);
	for (int i = 0; i < property->count; i++)
		if (!strcmp(property->items[i].name, item_name))
			return property->items[i].sw.target;
	return false;
}

void indigo_apply_switch_targets(indigo_property *property) {
	assert(property != NULL);
	assert(property->type == INDIGO_SWITCH_VECTOR);
	for (int i = 0; i < property->count; i++) {
		property->items[i].sw.value = property->items[i].sw.target;
	}
}

void indigo_property_copy_values(indigo_property *property, indigo_property *other, bool with_state) {
	assert(property != NULL);
	assert(other != NULL);
	if (property->perm != INDIGO_RO_PERM) {
		if (property->type == other->type) {
			if (with_state) {
				property->state = other->state;
			}
			property->access_token = other->access_token;
			if (property->type == INDIGO_SWITCH_VECTOR && other->count > 0 && property->rule != INDIGO_ANY_OF_MANY_RULE) {
				for (int j = 0; j < property->count; j++) {
					property->items[j].sw.target = property->items[j].sw.value = false;
				}
			}
			for (int i = 0; i < other->count; i++) {
				indigo_item *other_item = &other->items[i];
				for (int j = 0; j < property->count; j++) {
					indigo_item *property_item = &property->items[j];
					if (!strcmp(property_item->name, other_item->name)) {
						switch (property->type) {
						case INDIGO_TEXT_VECTOR:
							indigo_set_text_item_value(property_item, indigo_get_text_item_value(other_item));
							break;
						case INDIGO_NUMBER_VECTOR:
							if (!isfinite(other_item->number.value)) {
								break;
							}
							property_item->number.target = property_item->number.value = other_item->number.value;
							if (property_item->number.value < property_item->number.min) {
								property_item->number.target = property_item->number.value = property_item->number.min;
							}
							if (property_item->number.value > property_item->number.max) {
								property_item->number.target = property_item->number.value = property_item->number.max;
							}
							break;
						case INDIGO_SWITCH_VECTOR:
							property_item->sw.target = property_item->sw.value = other_item->sw.value;
							break;
						case INDIGO_BLOB_VECTOR:
							property_item->blob.value = indigo_safe_realloc_copy(property_item->blob.value, property_item->blob.size = other_item->blob.size, other_item->blob.value);
							INDIGO_COPY_NAME(property_item->blob.format, other_item->blob.format);
							break;
						default:
							break;
						}
						property_item->do_update = true;
						break;
					}
				}
			}
			property->do_update = true;
		}
	}
}

void indigo_property_copy_targets(indigo_property *property, indigo_property *other, bool with_state) {
	assert(property != NULL);
	assert(other != NULL);
	assert(property->type == INDIGO_NUMBER_VECTOR);
	if (property->perm != INDIGO_RO_PERM) {
		if (property->type == other->type) {
			if (with_state) {
				property->state = other->state;
			}
			for (int i = 0; i < other->count; i++) {
				indigo_item *other_item = &other->items[i];
				for (int j = 0; j < property->count; j++) {
					indigo_item *property_item = &property->items[j];
					if (!strcmp(property_item->name, other_item->name)) {
						if (!isfinite(other_item->number.value)) {
							break;
						}
						property_item->number.target = other_item->number.value;
						if (property_item->number.target < property_item->number.min) {
							property_item->number.target = property_item->number.min;
						}
						if (property_item->number.target > property_item->number.max) {
							property_item->number.target = property_item->number.max;
						}
						property_item->do_update = true;
						break;
					}
				}
			}
			property->do_update = true;
		}
	}
}

void indigo_reset_property(indigo_device *device, indigo_property *property) {
	assert(device != NULL);
	assert(property != NULL);
	assert(device != NULL);
	if (property->perm != INDIGO_RO_PERM) {
		if (property->type == INDIGO_NUMBER_VECTOR) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				item->number.value = item->number.target = item->number.default_value;
			}
		} else if (property->type == INDIGO_SWITCH_VECTOR) {
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				item->sw.value = item->sw.default_value;
			}
		}
		property->state = INDIGO_OK_STATE;
		property->do_update = true;
		if (property->defined) {
			indigo_update_property(device, property, NULL);
		}
	}
}

static int item_comparator(const void *item_1, const void *item_2) {
	return strcasecmp(((indigo_item *)item_1)->label, ((indigo_item *)item_2)->label);
}

void indigo_property_sort_items(indigo_property *property, int first) {
	if (property->count - first > 1) {
		qsort(property->items + first, property->count - first, sizeof(indigo_item), item_comparator);
	}
}

char *indigo_get_text_item_value(indigo_item *item) {
	if (item) {
		return item->text.long_value ? item->text.long_value : item->text.value;
	}
	return NULL;
}

void indigo_set_text_item_value(indigo_item *item, const char *value) {
	// value may alias item->text.long_value, so read it completely before releasing the old buffer
	char *old_long_value = item->text.long_value;
	bool changed = strcmp(old_long_value ? old_long_value : item->text.value, value);
	long length = (long)strlen(value);
	char *long_value = NULL;
	if (length >= INDIGO_VALUE_SIZE) {
		long_value = indigo_safe_malloc(length + 1);
		memcpy(long_value, value, length);
		long_value[length] = 0;
	}
	INDIGO_COPY_VALUE(item->text.value, value);
	item->text.length = length + 1;
	item->text.long_value = long_value;
	indigo_safe_free(old_long_value);
	if (changed) {
		item->do_update = true; // set last, an update that sees it must see the new text too
	}
}

indigo_result indigo_change_text_property_with_token(indigo_client *client, const char *device, indigo_token token, const char *name, int count, const char **items, const char **values) {
	indigo_property *property = indigo_init_text_property(NULL, device, name, NULL, NULL, 0, 0, count);
	property->access_token = token;
	for (int i = 0; i < count; i++) {
		indigo_init_text_item_raw(property->items + i, items[i], NULL, values[i]);
	}
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_text_property(indigo_client *client, const char *device, const char *name, int count, const char **items, const char **values) {
	return indigo_change_text_property_with_token(client, device, indigo_get_device_or_master_token(device), name, count, items, values);
}

indigo_result indigo_change_text_property_1_with_token(indigo_client *client, const char *device, indigo_token token, const char *name, const char *item, const char *format, ...) {
	indigo_property *property = indigo_init_text_property(NULL, device, name, NULL, NULL, 0, 0, 1);
	property->access_token = token;
	char tmp[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(tmp, INDIGO_VALUE_SIZE, format, args);
	va_end(args);
	indigo_init_text_item_raw(property->items, item, NULL, tmp);
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_text_property_1_with_token_raw(indigo_client *client, const char *device, indigo_token token, const char *name, const char *item, const char *value) {
	indigo_property *property = indigo_init_text_property(NULL, device, name, NULL, NULL, 0, 0, 1);
	property->access_token = token;
	indigo_init_text_item_raw(property->items, item, NULL, value);
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_text_property_1(indigo_client *client, const char *device, const char *name, const char *item, const char *format, ...) {
	char tmp[INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(tmp, INDIGO_VALUE_SIZE, format, args);
	va_end(args);
	return indigo_change_text_property_1_with_token_raw(client, device, indigo_get_device_or_master_token(device), name, item, tmp);
}

indigo_result indigo_change_text_property_1_raw(indigo_client *client, const char *device, const char *name, const char *item, const char *value) {
	return indigo_change_text_property_1_with_token_raw(client, device, indigo_get_device_or_master_token(device), name, item, value);
}

indigo_result indigo_change_number_property_with_token(indigo_client *client, const char *device, indigo_token token, const char *name, int count, const char **items, const double *values) {
	indigo_property *property = indigo_init_number_property(NULL, device, name, NULL, NULL, 0, 0, count);
	property->access_token = token;
	for (int i = 0; i < count; i++) {
		indigo_init_number_item(property->items + i, items[i], NULL, 0, 0, 0, values[i]);
	}
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_number_property(indigo_client *client, const char *device, const char *name, int count, const char **items, const double *values) {
	return indigo_change_number_property_with_token(client, device, indigo_get_device_or_master_token(device), name, count, items, values);
}

indigo_result indigo_change_number_property_1_with_token(indigo_client *client, const char *device, indigo_token token, const char *name, const char *item, const double value) {
	indigo_property *property = indigo_init_number_property(NULL, device, name, NULL, NULL, 0, 0, 1);
	property->access_token = token;
	indigo_init_number_item(property->items, item, NULL, 0, 0, 0, value);
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_number_property_1(indigo_client *client, const char *device, const char *name, const char *item, const double value) {
	return indigo_change_number_property_1_with_token(client, device, indigo_get_device_or_master_token(device), name, item, value);
}

indigo_result indigo_change_blob_property_with_token(indigo_client *client, const char *device, indigo_token token, const char *name, int count, const char **items, void **values, const long *sizes, const char **formats, const char **urls) {
	indigo_property *property = indigo_init_blob_property_p(NULL, device, name, NULL, NULL, 0, INDIGO_WO_PERM, count);
	property->access_token = token;
	for (int i = 0; i < count; i++) {
		indigo_item *item = property->items + i;
		indigo_init_blob_item(item, items[i], NULL);
		item->blob.value = indigo_safe_malloc_copy(item->blob.size = sizes[i], values[i]);
		INDIGO_COPY_NAME(item->blob.format, formats[i]);
		INDIGO_COPY_VALUE(item->blob.url, urls[i]);
	}
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_blob_property(indigo_client *client, const char *device, const char *name, int count, const char **items, void **values, const long *sizes, const char **formats, const char **urls) {
	return indigo_change_blob_property_with_token(client, device, indigo_get_device_token(device), name, count, items, values, sizes, formats, urls);
}

indigo_result indigo_change_blob_property_1_with_token(indigo_client *client, const char *device, indigo_token token, const char *name, const char *item, void *value, const long size, const char *format, const char *url) {
	indigo_property *property = indigo_init_blob_property_p(NULL, device, name, NULL, NULL, 0, INDIGO_WO_PERM, 1);
	property->access_token = token;
	indigo_init_blob_item(property->items, item, NULL);
	property->items->blob.value = indigo_safe_malloc_copy(property->items->blob.size = size, value);
	INDIGO_COPY_NAME(property->items->blob.format, format);
	INDIGO_COPY_VALUE(property->items->blob.url, url);
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_blob_property_1(indigo_client *client, const char *device, const char *name, const char *item, void *value, const long size, const char *format, const char *url) {
	return indigo_change_blob_property_1_with_token(client, device, indigo_get_device_or_master_token(device), name, item, value, size, format, url);
}

indigo_result indigo_change_switch_property_with_token(indigo_client *client, const char *device, indigo_token token, const char *name, int count, const char **items, const bool *values) {
	indigo_property *property = indigo_init_switch_property(NULL, device, name, NULL, NULL, 0, 0, 0, count);
	property->access_token = token;
	for (int i = 0; i < count; i++) {
		indigo_init_switch_item(property->items + i, items[i], NULL, values[i]);
	}
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_switch_property(indigo_client *client, const char *device, const char *name, int count, const char **items, const bool *values) {
	return indigo_change_switch_property_with_token(client, device, indigo_get_device_or_master_token(device), name, count, items, values);
}

indigo_result indigo_change_switch_property_1_with_token(indigo_client *client, const char *device, indigo_token token, const char *name, const char *item, const bool value) {
	indigo_property *property = indigo_init_switch_property(NULL, device, name, NULL, NULL, 0, 0, 0, 1);
	property->access_token = token;
	indigo_init_switch_item(property->items, item, NULL, value);
	indigo_result result = indigo_change_property(client, property);
	indigo_release_property(property);
	return result;
}

indigo_result indigo_change_switch_property_1(indigo_client *client, const char *device, const char *name, const char *item, const bool value) {
	return indigo_change_switch_property_1_with_token(client, device, indigo_get_device_or_master_token(device), name, item, value);
}

indigo_result indigo_device_connect(indigo_client *client, char *device) {
	static const char *items[] = { CONNECTION_CONNECTED_ITEM_NAME, CONNECTION_DISCONNECTED_ITEM_NAME };
	static bool values[] = { true, false };
	return indigo_change_switch_property(client, device, CONNECTION_PROPERTY_NAME, 2, items, values);
}

indigo_result indigo_device_disconnect(indigo_client *client, char *device) {
	static const char *items[] = { CONNECTION_CONNECTED_ITEM_NAME, CONNECTION_DISCONNECTED_ITEM_NAME };
	static bool values[] = { false, true };
	return indigo_change_switch_property(client, device, CONNECTION_PROPERTY_NAME, 2, items, values);
}

void indigo_disconnect_slave_devices(indigo_device *master) {
	pthread_mutex_lock(&device_mutex);
	for (int i = 0; i < MAX_DEVICES; i++) {
		indigo_device *device = devices[i];
		if (device && device->master_device == master) {
			indigo_device_disconnect(NULL, device->name);
		}
	}
	pthread_mutex_unlock(&device_mutex);
}

int indigo_query_slave_devices(indigo_device *master, indigo_device **slaves, int max) {
	pthread_mutex_lock(&device_mutex);
	int count = 0;
	for (int i = 0; i < MAX_DEVICES; i++) {
		indigo_device *device = devices[i];
		if (device && device != master && device->master_device == master) {
			if (count >= max) {
				break;
			}
			slaves[count++] = device;
		}
	}
	pthread_mutex_unlock(&device_mutex);
	return count;
}

void indigo_trim_local_service(char *device_name) {
	while (*device_name) {
		if (strncmp(device_name, " @ ", 3) == 0) {
			if (strcmp(device_name + 3, indigo_local_service_name) == 0) {
				*device_name = 0;
			}
			return;
		}
		device_name++;
	}
}

typedef struct {
	void (*handler)(indigo_device *device, indigo_client *client, indigo_property *property);
	indigo_device *device;
	indigo_client *client;
	indigo_property *property;
} property_handler_data_t;

static void _indigo_handle_property_async(property_handler_data_t *phd) {
	assert(phd != NULL);
	phd->handler(phd->device, phd->client, phd->property);
	free(phd);
}

bool indigo_handle_property_async(
	void (*handler)(indigo_device *device, indigo_client *client, indigo_property *property),
	indigo_device *device,
	indigo_client *client,
	indigo_property *property
) {
	property_handler_data_t *phd = indigo_safe_malloc(sizeof(property_handler_data_t));

	phd->handler = handler;
	phd->device = device;
	phd->client = client;
	phd->property = property;

	return INDIGO_ASYNC(_indigo_handle_property_async, phd);
}

bool indigo_async(void *fun(void *data), void *data) {
	pthread_t async_thread;
	if (pthread_create(&async_thread, NULL, fun, data) == 0) {
		pthread_detach(async_thread);
		return true;
	}
	return false;
}

double indigo_stod(const char *string) {
	char copy[128] = { 0 };
	strncpy(copy, string, 127);
	string = copy;
	double value = 0;
	char *separator = strpbrk(string, ":*'\xdf");
	if (separator == NULL) {
		value = indigo_atod(string);
	} else {
		*separator++ = 0;
		value = indigo_atod(string);
		separator = strpbrk(string = separator, ":*'");
		if (separator == NULL) {
			if (value < 0) {
				value -= indigo_atod(string)/60.0;
			} else {
				value += indigo_atod(string)/60.0;
			}
		} else {
			*separator++ = 0;
			/* if negative including -0.0f */
			if (signbit(value)) {
				value -= indigo_atod(string)/60.0 + indigo_atod(separator)/3600.0;
			} else {
				value += indigo_atod(string)/60.0 + indigo_atod(separator)/3600.0;
			}
		}
	}
	return value;
}

static void fix_dms(double *d, double *m, double *s) {
	if (s && *s >= 60) {
		*s = 0;
		(*m)++;
	}
	if (*m >= 60) {
		*m = 0;
		(*d)++;
	}
}

char *indigo_dtos_r(double value, const char *format, char *buffer, size_t size) {
	if (size == 0) {
		return buffer;
	}
	double d = fabs(value);
	double m = 60.0 * (d - floor(d));
	double s = 60.0 * (m - floor(m));
	if (format == NULL) {
		format = "%d:%02d:%05.2f";
	}
	char signature[16];
	// compute format signature
	const char *fp = format;
	char *sp = signature;
	while (*fp && sp - signature < sizeof(signature) - 1) {
		if (*fp == '%') {
			fp++;
			while (*fp == '0' || *fp == '-' || *fp == '+') {
				fp++;
			}
			while (isdigit((unsigned char)*fp)) {
				fp++;
			}
			if (*fp == '.') {
				fp++;
				while (isdigit((unsigned char)*fp)) {
					*(sp++) = *(fp++);
				}
			}
			if (*fp) {
				*(sp++) = *(fp++);
			}
		} else {
			fp++;
		}
	}
	*sp = 0;
	// format number
	if (!strcmp(signature, "d")) {
		snprintf(buffer, size, format, (int)d);
	} else if (!strcmp(signature, "dd")) {
		m = round(m);
		fix_dms(&d, &m, NULL);
		snprintf(buffer, size, format, (int)d, (int)m);
	} else if (!strcmp(signature, "ddd")) {
		s = round(s);
		fix_dms(&d, &m, &s);
		snprintf(buffer, size, format, (int)d, (int)m, (int)s);
	} else if (!strcmp(signature, "d0f")) {
		m = round(m);
		fix_dms(&d, &m, NULL);
		snprintf(buffer, size, format, (int)d, m);
	} else if (!strcmp(signature, "d1f")) {
		m = (round(m * 10.0)) / 10.0;
		fix_dms(&d, &m, NULL);
		snprintf(buffer, size, format, (int)d, m);
	} else if (!strcmp(signature, "d2f")) {
		m = (round(m * 100.0)) / 100.0;
		fix_dms(&d, &m, NULL);
		snprintf(buffer, size, format, (int)d, m);
	} else if (!strcmp(signature, "d3f")) {
		m = (round(m * 1000.0)) / 1000.0;
		fix_dms(&d, &m, NULL);
		snprintf(buffer, size, format, (int)d, m);
	} else if (!strcmp(signature, "d4f")) {
		m = (round(m * 10000.0)) / 10000.0;
		fix_dms(&d, &m, NULL);
		snprintf(buffer, size, format, (int)d, m);
	} else if (!strcmp(signature, "dd0f")) {
		s = round(s);
		fix_dms(&d, &m, &s);
		snprintf(buffer, size, format, (int)d, (int)m, s);
	} else if (!strcmp(signature, "dd1f")) {
		s = (round(s * 10.0)) / 10.0;
		fix_dms(&d, &m, &s);
		snprintf(buffer, size, format, (int)d, (int)m, s);
	} else if (!strcmp(signature, "dd2f")) {
		s = (round(s * 100.0)) / 100.0;
		fix_dms(&d, &m, &s);
		snprintf(buffer, size, format, (int)d, (int)m, s);
	} else if (!strcmp(signature, "dd3f")) {
		s = (round(s * 1000.0)) / 1000.0;
		fix_dms(&d, &m, &s);
		snprintf(buffer, size, format, (int)d, (int)m, s);
	} else if (!strcmp(signature, "dd4f")) {
		s = (round(s * 10000.0)) / 10000.0;
		fix_dms(&d, &m, &s);
		snprintf(buffer, size, format, (int)d, (int)m, s);
	} else {
		snprintf(buffer, size, format, d);
	}
	// Preserve the sign even when the integer degrees are zero.
	if (value < 0) {
		if (buffer[0] == '+') {
			buffer[0] = '-';
		} else if (size > 1) {
			size_t length = strlen(buffer);
			if (length > size - 2) {
				length = size - 2;
			}
			memmove(buffer + 1, buffer, length);
			buffer[0] = '-';
			buffer[length + 1] = 0;
		}
	}
	return buffer;
}

char *indigo_dtos(double value, const char *format) {
	// select circular buffer
	static char string_1[128], string_2[128], string_3[128], string_4[128];
	static char *string = string_4;
	if (string == string_1) {
		string = string_2;
	} else if (string == string_2) {
		string = string_3;
	} else if (string == string_3) {
		string = string_4;
	} else if (string == string_4) {
		string = string_1;
	}
	return indigo_dtos_r(value, format, string, 128);
}

void indigo_usleep(long delay) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	struct timespec remaining;
	struct timespec requested = { delay / 1000000, (delay % 1000000) * 1000 };
	int ret = nanosleep(&requested, &remaining);
	if (ret < 0) {
		indigo_error("%s(): nanosleep() failed with error: %s", __FUNCTION__, strerror(errno));
	}
#elif defined(INDIGO_WINDOWS)
	unsigned int s = delay / 1000;
	Sleep(s);
#endif
}

double indigo_atod(const char *str) {
	double value = 0;
	int sign = 1;
	while (*str && isspace(*str))
		str++;
	if (*str == '+') {
  str++;
} else if (*str == '-') {
		sign = -1;
		str++;
	}
	for (value = 0; *str && isdigit(*str); ++str)
		value = value * 10 + (*str - '0');
	if (*str == '.' || *str == ',') {
		++str;
		double dec;
		for (dec = 0.1; *str && isdigit(*str); ++str, dec /= 10)
			value += dec * (*str - '0');
	}
	if (value != 0 && (*str == 'E' || *str == 'e')) {
		int ex = atoi(++str);
		value *= pow(10, ex);
	}
	return sign * value;
}

char *indigo_dtoa(double value, char *str) {
	sprintf(str, "%.10g", value);
	indigo_fix_locale(str);
	return str;
}

#define BUFFER_COUNT 16

static pthread_mutex_t buffer_mutex = PTHREAD_MUTEX_INITIALIZER;

static void *large_buffers[BUFFER_COUNT];

static void free_large_buffers(void) {
	for (int i = 0; i < BUFFER_COUNT; i++) {
		if (large_buffers[i]) {
  free(large_buffers[i]);
}
	}
}

void *indigo_alloc_large_buffer(void) {
	pthread_mutex_lock(&buffer_mutex);
	static bool register_atexit = true;
	if (register_atexit) {
		register_atexit = false;
		atexit(free_large_buffers);
	}
	for (int i = 0; i < BUFFER_COUNT; i++) {
		if (large_buffers[i]) {
			void *large_buffer = large_buffers[i];
			large_buffers[i] = NULL;
			pthread_mutex_unlock(&buffer_mutex);
			return large_buffer;
		}
	}
	pthread_mutex_unlock(&buffer_mutex);
	return indigo_safe_malloc(INDIGO_BUFFER_SIZE);
}

void indigo_free_large_buffer(void *large_buffer) {
	pthread_mutex_lock(&buffer_mutex);
	for (int i = 0; i < BUFFER_COUNT; i++) {
		if (large_buffers[i] == NULL) {
			large_buffers[i] = large_buffer;
			pthread_mutex_unlock(&buffer_mutex);
			return;
		}
	}
	pthread_mutex_unlock(&buffer_mutex);
	free(large_buffer);
}

double indigo_pixel_scale(double focal_length_cm, double pixel_size_um) {
	if (focal_length_cm > 0) {
		return 20.6265 * pixel_size_um / focal_length_cm;
	} else {
		return 0;
	}
}

bool indigo_device_name_exists(const char *name) {
	pthread_mutex_lock(&device_mutex);
	for(int slot = 0; slot < MAX_DEVICES; slot++) {
		indigo_device *device = devices[slot];
		if (device == NULL) {
  continue;
}
		if (!strncmp(device->name, name, INDIGO_NAME_SIZE)) {
			pthread_mutex_unlock(&device_mutex);
			return true;
		}
	}
	pthread_mutex_unlock(&device_mutex);
	return false;
}

#if !defined(INDIGO_CLIENT)

bool indigo_make_name_unique(char *name, const char *format, ...) {
	bool used_suffix[MAX_DEVICES - 1] = { false };
	bool is_duplicate = false;
	pthread_mutex_lock(&device_mutex);
	for(int slot = 0; slot < MAX_DEVICES; slot++) {
		indigo_device *device = devices[slot];
		if (device == NULL) {
  continue;
}
		if (!strncmp(device->name, name, INDIGO_NAME_SIZE)) {
			is_duplicate = true;
			continue;
		}
		if (format == NULL) {
			// if no default value, reuse gap in sequence
			char *separator = strstr(device->name, " #");
			if (separator) {
				if (!strncmp(device->name, name, separator - device->name)) {
					int suffix = atoi(separator + 2);
					if (suffix > 0 && suffix < MAX_DEVICES - 1) {
						used_suffix[suffix - 1] = true;
					}
					continue;
				}
			}
		}
	}
	pthread_mutex_unlock(&device_mutex);
	if (!is_duplicate) {
		return true;
	}
	char tmp[64];
	if (format == NULL) {
		for (int i = 1; i < MAX_DEVICES; i++) {
			if (!used_suffix[i - 1]) {
				snprintf(tmp, sizeof(tmp), " #%d", i);
				if (strlen(name) + strlen(tmp) >= INDIGO_NAME_SIZE) {
					return false;
				}
				strcat(name, tmp);
				return true;
			}
		}
		indigo_error("Can't make unique name for device %s", name);
		return false;
	}
	va_list args;
	va_start(args, format);
	int length = vsnprintf(tmp, sizeof(tmp), format, args);
	va_end(args);
	if (length < 0 || length >= sizeof(tmp) || strlen(name) + length + 2 >= INDIGO_NAME_SIZE) {
		return false;
	}
	strcat(name, " #");
	strcat(name, tmp);
	return true;
}

#endif
