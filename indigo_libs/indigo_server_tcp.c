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

/** INDIGO TCP wire protocol server
 \file indigo_server_tcp.c
 */

#include <stdlib.h>
#include <stdio.h>
#include <pthread.h>
#include <errno.h>
#include <string.h>
#include <assert.h>
#include <limits.h>
#include <stdarg.h>
#include <dns_sd.h>
#include <sys/stat.h>
#include <ctype.h>

#if defined(INDIGO_LINUX)
#include <signal.h>
#include <unistd.h>
#include <arpa/inet.h>
#endif

#include <indigo/indigo_bus.h>
#include <indigo/indigo_client.h>
#include <indigo/indigo_server_tcp.h>
#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_driver_json.h>
#include <indigo/indigo_client_xml.h>
#include <indigo/indigo_base64.h>
#include <indigo/indigo_uni_io.h>
#include <indigo/indigo_timer.h>
#include <indigo/indigo_md5.h>

#define SHA1_SIZE 20
#if _MSC_VER
# define _sha1_restrict __restrict
#else
# define _sha1_restrict __restrict__
#endif

#define INDIGO_PRINTF(...) if (!indigo_uni_printf(__VA_ARGS__)) goto failure

void sha1(unsigned char h[SHA1_SIZE], const void *_sha1_restrict p, size_t n);

static indigo_uni_handle *server_handle = NULL;
static bool startup_initiated = true;
static bool shutdown_initiated = false;
static int client_count = 0;
static pthread_mutex_t client_count_mutex = PTHREAD_MUTEX_INITIALIZER;
static void (*server_callback)(int);

int indigo_server_tcp_port = 7624;
bool indigo_use_bonjour = true;
bool indigo_is_ephemeral_port = false;
bool indigo_use_blob_buffering = true;
bool indigo_use_blob_compression = false;

static pthread_mutex_t resource_list_mutex = PTHREAD_MUTEX_INITIALIZER;
// Serialize retirement so overlapping removals also wait for already withdrawn entries.
static pthread_mutex_t resource_retirement_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t resource_list_condition = PTHREAD_COND_INITIALIZER;

static struct resource {
	const char *path;
	unsigned char *data;
	unsigned length;
	const char *file_name;
	char *content_type;
	bool (*handler)(indigo_uni_handle *handle, char *method, char *path, char *params);
	unsigned users;
	struct resource *next;
} *resources = NULL;

// The registry owns metadata; workers retain entries until their response completes.
static struct resource *acquire_resource(const char *path) {
	pthread_mutex_lock(&resource_list_mutex);
	struct resource *resource = resources;
	while (resource) {
		if (!strncmp(resource->path, path, strlen(resource->path))) {
			resource->users++;
			break;
		}
		resource = resource->next;
	}
	pthread_mutex_unlock(&resource_list_mutex);
	return resource;
}

static void release_resource(struct resource *resource) {
	if (resource) {
		pthread_mutex_lock(&resource_list_mutex);
		if (--resource->users == 0) {
			pthread_cond_broadcast(&resource_list_condition);
		}
		pthread_mutex_unlock(&resource_list_mutex);
	}
}

// Called with the registry mutex held; condition waits let workers release their references.
static void retire_resource(struct resource *resource) {
	while (resource->users) {
		pthread_cond_wait(&resource_list_condition, &resource_list_mutex);
	}
	free((void *)resource->path);
	free((void *)resource->file_name);
	free(resource->content_type);
	free(resource);
}

#define BUFFER_SIZE	1024

// RFC 6455 GUID appended to Sec-WebSocket-Key before hashing
#define WEBSOCKET_GUID	"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

#ifndef INDIGO_SERVER_INITIAL_TIMEOUT
#define INDIGO_SERVER_INITIAL_TIMEOUT 5000000L
#endif

#ifndef INDIGO_HTTP_HEADER_PROGRESS_TIMEOUT
#define INDIGO_HTTP_HEADER_PROGRESS_TIMEOUT 5.0
#endif
#ifndef INDIGO_HTTP_HEADER_TOTAL_TIMEOUT
#define INDIGO_HTTP_HEADER_TOTAL_TIMEOUT 30.0
#endif

// Leave the complete framing queued for GET parsing and PUT callbacks, which own their headers and body.
// A small explicit block budget avoids requiring large kernel receive buffers before any bytes can be consumed.
static bool http_header_ready(indigo_uni_handle *handle) {
	char bytes[4096];
	size_t scanned = 0, line_start = 0;
	unsigned lines = 0;
	double now = indigo_monotonic_time();
	double deadline = now + INDIGO_HTTP_HEADER_TOTAL_TIMEOUT;
	double progress = now + INDIGO_HTTP_HEADER_PROGRESS_TIMEOUT;
	while (true) {
		now = indigo_monotonic_time();
		double remaining = (deadline < progress ? deadline : progress) - now;
		if (remaining <= 0 || indigo_uni_wait_for_data(handle, (long)(remaining * 1000000)) <= 0) {
			return false;
		}
		now = indigo_monotonic_time();
		if (now >= deadline || now >= progress) {
			return false;
		}
		long available = indigo_uni_peek_available(handle, bytes, sizeof(bytes));
		if (available <= 0 || (size_t)available < scanned) {
			return false;
		}
		if ((size_t)available > scanned) {
			progress = indigo_monotonic_time() + INDIGO_HTTP_HEADER_PROGRESS_TIMEOUT;
			while (scanned < (size_t)available) {
				if (bytes[scanned] == 0) {
					return false;
				}
				if (bytes[scanned] == '\n') {
					size_t length = scanned - line_start;
					if (length && bytes[scanned - 1] == '\r') {
						length--;
					}
					if (length >= BUFFER_SIZE - 1) {
						return false;
					}
					if (length == 0) {
						return lines > 0;
					}
					if (++lines > 65) {
						return false;
					}
					line_start = scanned + 1;
				} else if (scanned - line_start >= BUFFER_SIZE - 1) {
					return false;
				}
				scanned++;
			}
			if (scanned == sizeof(bytes)) {
				return false;
			}
		} else {
			// select() remains ready for the unconsumed prefix; sleep rather than spin on it.
			indigo_usleep(10000);
		}
	}
}

static void client_count_change(int delta) {
	pthread_mutex_lock(&client_count_mutex);
	server_callback(client_count += delta);
	pthread_mutex_unlock(&client_count_mutex);
}

#ifndef INDIGO_BLOB_UPLOAD_PROGRESS_TIMEOUT
#define INDIGO_BLOB_UPLOAD_PROGRESS_TIMEOUT 5.0
#endif
#ifndef INDIGO_BLOB_UPLOAD_TOTAL_TIMEOUT
#define INDIGO_BLOB_UPLOAD_TOTAL_TIMEOUT 60.0
#endif

static bool upload_wait(indigo_uni_handle *handle, double deadline) {
	double remaining = deadline - indigo_monotonic_time();
	if (remaining <= 0) {
		return false;
	}
	if (remaining > INDIGO_BLOB_UPLOAD_PROGRESS_TIMEOUT) {
		remaining = INDIGO_BLOB_UPLOAD_PROGRESS_TIMEOUT;
	}
	return indigo_uni_wait_for_data(handle, (long)(remaining * 1000000)) > 0;
}

// Require an actual complete line; the generic serial line reader also returns partial lines.
static long upload_header_line(indigo_uni_handle *handle, char *buffer, size_t capacity, double deadline) {
	size_t length = 0;
	while (length + 1 < capacity) {
		char c;
		if (!upload_wait(handle, deadline) || indigo_uni_read_available(handle, &c, 1) != 1) {
			return -1;
		}
		if (c == '\n') {
			if (length && buffer[length - 1] == '\r') {
				length--;
			}
			buffer[length] = 0;
			return (long)length;
		}
		if (c == 0) {
			return -1;
		}
		buffer[length++] = c;
	}
	return -1;
}

static bool parse_upload_length(const char *text, size_t *size) {
	while (*text == ' ' || *text == '\t') {
		text++;
	}
	if (*text < '0' || *text > '9') {
		return false;
	}
	size_t value = 0;
	while (*text >= '0' && *text <= '9') {
		unsigned digit = *text++ - '0';
		if (value > (INDIGO_BLOB_UPLOAD_LIMIT - digit) / 10) {
			return false;
		}
		value = value * 10 + digit;
	}
	while (*text == ' ' || *text == '\t') {
		text++;
	}
	if (*text) {
		return false;
	}
	*size = value;
	return true;
}

static int receive_blob_upload(indigo_uni_handle *handle, indigo_blob_entry *entry) {
	if (!indigo_blob_upload_allowed(entry)) {
		return 403;
	}
	char header[BUFFER_SIZE];
	size_t size = 0;
	bool have_length = false;
	bool complete = false;
	double deadline = indigo_monotonic_time() + INDIGO_BLOB_UPLOAD_TOTAL_TIMEOUT;
	for (int i = 0; i < 64; i++) {
		long length = upload_header_line(handle, header, sizeof(header), deadline);
		if (length < 0) {
			return 400;
		}
		if (length == 0) {
			complete = true;
			break;
		}
		char *colon = strchr(header, ':');
		if (colon == NULL || colon == header) {
			return 400;
		}
		for (char *p = header; p < colon; p++) {
			if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("!#$%&'*+-.^_`|~", *p))) {
				return 400;
			}
		}
		*colon++ = 0;
		if (!strcasecmp(header, "Content-Length")) {
			if (have_length || !parse_upload_length(colon, &size)) {
				return 400;
			}
			have_length = true;
		} else if (!strcasecmp(header, "Transfer-Encoding")) {
			return 400;
		}
	}
	if (!complete || !have_length) {
		return 400;
	}
	void *buffer = indigo_allocate_blob_upload(size);
	if (buffer == NULL) {
		return 503;
	}
	size_t received = 0;
	int status = 200;
	int log_level = handle->log_level;
	handle->log_level = -abs(log_level);
	while (received < size) {
		if (!upload_wait(handle, deadline)) {
			status = 408;
			break;
		}
		long count = indigo_uni_read_available(handle, (char *)buffer + received, (long)(size - received));
		if (count <= 0) {
			status = 400;
			break;
		}
		received += count;
	}
	handle->log_level = log_level;
	if (status == 200 && !indigo_publish_blob_upload(entry, buffer, size)) {
		status = 404;
	}
	if (status != 200) {
		indigo_free_blob_upload(buffer, size);
	}
	return status;
}

// Downloadable files (/files): records of closed files registered by drivers and agents of this process.

#define FILES_MD5_LENGTH	10240
#define FILES_BODY_BUFFER	(128 * 1024)

// Guards the list file and its name: start/stop serving, listing and lookup reads, and server rewrites.
static pthread_mutex_t files_list_mutex = PTHREAD_MUTEX_INITIALIZER;
// Empty until the first server of this process listens; kept after shutdown.
static char files_list_path[PATH_MAX] = "";

typedef struct {
	char *prefix;
	char *path;
	long long size;
	char md5[33];
} files_record;

typedef struct {
	char *text;
	files_record *records;
	int count;
	int capacity;
	bool dropped;
} files_list;

static void server_socket_callback(int count) {
	pthread_mutex_lock(&files_list_mutex);
	if (indigo_is_ephemeral_port || indigo_server_tcp_port == 7624) {
		snprintf(files_list_path, sizeof(files_list_path), "%s%cfiles.list", indigo_uni_config_folder(), INDIGO_PATH_SEPATATOR);
	} else {
		snprintf(files_list_path, sizeof(files_list_path), "%s%cfiles_%d.list", indigo_uni_config_folder(), INDIGO_PATH_SEPATATOR, indigo_server_tcp_port);
	}
	pthread_mutex_unlock(&files_list_mutex);
	server_callback(count);
}

static void files_to_slash(char *text) {
	if (INDIGO_PATH_SEPATATOR != '/') {
		for (char *p = text; *p; p++) {
			if (*p == INDIGO_PATH_SEPATATOR) {
				*p = '/';
			}
		}
	}
}

static void files_to_native(char *text) {
	if (INDIGO_PATH_SEPATATOR != '/') {
		for (char *p = text; *p; p++) {
			if (*p == '/') {
				*p = INDIGO_PATH_SEPATATOR;
			}
		}
	}
}

// Components are split at '/' and, on every platform, at '\'.
static bool files_has_parent_component(const char *text) {
	const char *start = text;
	while (true) {
		const char *end = start;
		while (*end && *end != '/' && *end != '\\') {
			end++;
		}
		if (end - start == 2 && start[0] == '.' && start[1] == '.') {
			return true;
		}
		if (*end == 0) {
			return false;
		}
		start = end + 1;
	}
}

// Expects separators already normalized to '/'.
static bool files_valid_record(const char *prefix, const char *path) {
	if (prefix == NULL || path == NULL || *prefix == 0 || *path == 0) {
		return false;
	}
	if (strlen(prefix) + strlen(path) > PATH_MAX - 2) {
		return false;
	}
	if (strpbrk(prefix, "\t\r\n") || strpbrk(path, "\t\r\n")) {
		return false;
	}
	if (*path == '/' || (INDIGO_PATH_SEPATATOR == '\\' && isalpha((unsigned char)path[0]) && path[1] == ':')) {
		return false;
	}
	return !files_has_parent_component(prefix) && !files_has_parent_component(path);
}

static bool files_normalize(const char *prefix, const char *path, char *normalized_prefix, char *normalized_path) {
	if (prefix == NULL || path == NULL || strlen(prefix) >= PATH_MAX || strlen(path) >= PATH_MAX) {
		return false;
	}
	strcpy(normalized_prefix, prefix);
	strcpy(normalized_path, path);
	files_to_slash(normalized_prefix);
	files_to_slash(normalized_path);
	return files_valid_record(normalized_prefix, normalized_path);
}

static void files_join(const char *prefix, const char *path, char *file, size_t capacity) {
	size_t length = strlen(prefix);
	snprintf(file, capacity, "%s%s%s", prefix, length && prefix[length - 1] == '/' ? "" : "/", path);
}

static bool files_digest(const char *file, long long *size, char md5[33]) {
	struct stat file_stat;
	if (stat(file, &file_stat) < 0 || (file_stat.st_mode & S_IFMT) != S_IFREG) {
		return false;
	}
	indigo_uni_handle *handle = indigo_uni_open_file(file, -INDIGO_LOG_TRACE);
	if (handle == NULL) {
		return false;
	}
	char *buffer = indigo_safe_malloc(FILES_MD5_LENGTH);
	long length = 0;
	while (length < FILES_MD5_LENGTH) {
		long count = indigo_uni_read_available(handle, buffer + length, FILES_MD5_LENGTH - length);
		if (count < 0) {
			indigo_uni_close(&handle);
			free(buffer);
			return false;
		}
		if (count == 0) {
			break;
		}
		length += count;
	}
	indigo_uni_close(&handle);
	indigo_md5(md5, buffer, length);
	free(buffer);
	*size = (long long)file_stat.st_size;
	return true;
}

static void files_append_record(files_list *list, char *prefix, char *path, long long size, const char *md5) {
	if (list->count == list->capacity) {
		list->capacity = list->capacity ? 2 * list->capacity : 16;
		list->records = indigo_safe_realloc(list->records, list->capacity * sizeof(files_record));
	}
	files_record *record = list->records + list->count++;
	record->prefix = prefix;
	record->path = path;
	record->size = size;
	strcpy(record->md5, md5);
}

// Splits a line in place; accepts four TAB separated fields, a decimal size and a 32 hex digit md5.
static bool files_parse_line(char *line, files_list *list) {
	char *fields[4] = { line };
	int count = 1;
	for (char *p = line; *p; p++) {
		if (*p == '\t') {
			if (count == 4) {
				return false;
			}
			*p = 0;
			fields[count++] = p + 1;
		}
	}
	if (count != 4 || *fields[0] == 0 || *fields[1] == 0) {
		return false;
	}
	size_t digits = strlen(fields[2]);
	if (digits == 0 || digits > 18 || strspn(fields[2], "0123456789") != digits) {
		return false;
	}
	if (strlen(fields[3]) != 32 || strspn(fields[3], "0123456789abcdefABCDEF") != 32) {
		return false;
	}
	files_append_record(list, fields[0], fields[1], strtoll(fields[2], NULL, 10), fields[3]);
	return true;
}

static void files_free_list(files_list *list) {
	free(list->text);
	free(list->records);
	memset(list, 0, sizeof(*list));
}

// Called with files_list_mutex held. A missing list is empty; malformed lines are skipped.
static bool files_read_list(files_list *list) {
	memset(list, 0, sizeof(*list));
	if (*files_list_path == 0) {
		return true;
	}
	indigo_uni_handle *handle = indigo_uni_open_file(files_list_path, -INDIGO_LOG_TRACE);
	if (handle == NULL) {
		return true;
	}
	size_t size = 0, capacity = 4096;
	char *text = indigo_safe_malloc(capacity);
	while (true) {
		if (size + 1 >= capacity) {
			capacity *= 2;
			text = indigo_safe_realloc(text, capacity);
		}
		long count = indigo_uni_read_available(handle, text + size, (long)(capacity - size - 1));
		if (count < 0) {
			indigo_uni_close(&handle);
			free(text);
			return false;
		}
		if (count == 0) {
			break;
		}
		size += count;
	}
	indigo_uni_close(&handle);
	text[size] = 0;
	list->text = text;
	char *line = text;
	while (*line) {
		char *end = strchr(line, '\n');
		if (end) {
			*end = 0;
		}
		if (!files_parse_line(line, list) && *line) {
			list->dropped = true;
		}
		if (end == NULL) {
			break;
		}
		line = end + 1;
	}
	return true;
}

// Called with files_list_mutex held. Writes a temporary file and renames it over the list.
static bool files_write_list(files_list *list) {
	if (list->dropped) {
		INDIGO_DEBUG(indigo_debug("Malformed records dropped from %s", files_list_path));
	}
	size_t capacity = 1;
	for (int i = 0; i < list->count; i++) {
		capacity += strlen(list->records[i].prefix) + strlen(list->records[i].path) + 64;
	}
	char *text = indigo_safe_malloc(capacity);
	size_t length = 0;
	for (int i = 0; i < list->count; i++) {
		files_record *record = list->records + i;
		length += snprintf(text + length, capacity - length, "%s\t%s\t%lld\t%s\n", record->prefix, record->path, record->size, record->md5);
	}
	char temporary[PATH_MAX + 8];
	snprintf(temporary, sizeof(temporary), "%s.tmp", files_list_path);
	indigo_uni_mkdir(indigo_uni_config_folder());
	bool result = false;
	indigo_uni_handle *handle = indigo_uni_create_file(temporary, -INDIGO_LOG_TRACE);
	if (handle != NULL) {
		result = (length == 0 || indigo_uni_write(handle, text, (long)length) == (long)length) && indigo_uni_sync_file(handle);
		indigo_uni_close(&handle);
		result = result && indigo_uni_replace_file(temporary, files_list_path);
		if (!result) {
			indigo_uni_remove(temporary);
		}
	}
	free(text);
	if (!result) {
		indigo_error("Failed to update %s", files_list_path);
	}
	return result;
}

static int files_find(files_list *list, const char *prefix, const char *path) {
	for (int i = 0; i < list->count; i++) {
		if (!strcmp(list->records[i].prefix, prefix) && !strcmp(list->records[i].path, path)) {
			return i;
		}
	}
	return -1;
}

// Called with files_list_mutex held.
static bool files_remove_locked(const char *prefix, const char *path) {
	files_list list;
	bool result = false;
	if (files_read_list(&list)) {
		int index = files_find(&list, prefix, path);
		if (index >= 0) {
			memmove(list.records + index, list.records + index + 1, (list.count - index - 1) * sizeof(files_record));
			list.count--;
			result = files_write_list(&list);
		}
	}
	files_free_list(&list);
	return result;
}

bool indigo_start_serving(const char *prefix, const char *path) {
	char normalized_prefix[PATH_MAX], normalized_path[PATH_MAX], file[PATH_MAX];
	if (!files_normalize(prefix, path, normalized_prefix, normalized_path)) {
		INDIGO_DEBUG(indigo_debug("Can't serve '%s' '%s', invalid arguments", prefix ? prefix : "(null)", path ? path : "(null)"));
		return false;
	}
	files_join(normalized_prefix, normalized_path, file, sizeof(file));
	files_to_native(file);
	bool result = false;
	pthread_mutex_lock(&files_list_mutex);
	if (*files_list_path == 0) {
		INDIGO_DEBUG(indigo_debug("Can't serve '%s', no server runs in this process", file));
	} else {
		long long size = 0;
		char md5[33];
		if (!files_digest(file, &size, md5)) {
			INDIGO_DEBUG(indigo_debug("Can't serve '%s', not a readable regular file", file));
		} else {
			files_list list;
			if (files_read_list(&list)) {
				int index = files_find(&list, normalized_prefix, normalized_path);
				if (index < 0) {
					files_append_record(&list, normalized_prefix, normalized_path, size, md5);
				} else {
					list.records[index].size = size;
					strcpy(list.records[index].md5, md5);
				}
				result = files_write_list(&list);
			}
			files_free_list(&list);
		}
	}
	pthread_mutex_unlock(&files_list_mutex);
	return result;
}

bool indigo_stop_serving(const char *prefix, const char *path) {
	char normalized_prefix[PATH_MAX], normalized_path[PATH_MAX];
	if (!files_normalize(prefix, path, normalized_prefix, normalized_path)) {
		INDIGO_DEBUG(indigo_debug("Can't stop serving '%s' '%s', invalid arguments", prefix ? prefix : "(null)", path ? path : "(null)"));
		return false;
	}
	bool result = false;
	pthread_mutex_lock(&files_list_mutex);
	if (*files_list_path == 0) {
		INDIGO_DEBUG(indigo_debug("Can't stop serving '%s' '%s', no server runs in this process", normalized_prefix, normalized_path));
	} else {
		result = files_remove_locked(normalized_prefix, normalized_path);
	}
	pthread_mutex_unlock(&files_list_mutex);
	return result;
}

static bool files_target(const char *path) {
	return !strncmp(path, "/files", 6) && (path[6] == 0 || path[6] == '/' || path[6] == '?' || path[6] == ' ');
}

static const char *files_reason(int status) {
	switch (status) {
		case 200:
			return "OK";
		case 204:
			return "No Content";
		case 304:
			return "Not Modified";
		case 400:
			return "Bad Request";
		case 403:
			return "Forbidden";
		case 404:
			return "Not Found";
		case 405:
			return "Method Not Allowed";
		case 501:
			return "Not Implemented";
	}
	return "Internal Server Error";
}

// Response without a body; 400, 405 and 501 always close the connection.
static bool files_empty_response(indigo_uni_handle *handle, int status, bool keep_alive) {
	if (status == 400 || status == 405 || status == 501) {
		keep_alive = false;
	}
	INDIGO_PRINTF(handle, "HTTP/1.1 %d %s\r\n", status, files_reason(status));
	INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
	if (status == 405) {
		INDIGO_PRINTF(handle, "Allow: GET, DELETE\r\n");
	}
	if (status != 204) {
		INDIGO_PRINTF(handle, "Content-Length: 0\r\n");
	}
	INDIGO_PRINTF(handle, "Connection: %s\r\n\r\n", keep_alive ? "keep-alive" : "close");
	return keep_alive;
failure:
	return false;
}

static int files_hex(char c) {
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'a' && c <= 'f') {
		return c - 'a' + 10;
	}
	if (c >= 'A' && c <= 'F') {
		return c - 'A' + 10;
	}
	return -1;
}

// Decodes %HH once; '+' stays as is. A malformed escape, NUL, TAB, CR or LF is rejected.
static bool files_decode(const char *text, char *decoded, size_t capacity) {
	size_t length = 0;
	while (*text) {
		int c = (unsigned char)*text;
		if (c == '%') {
			int high = files_hex(text[1]);
			int low = high < 0 ? -1 : files_hex(text[2]);
			if (low < 0) {
				return false;
			}
			c = high * 16 + low;
			text += 3;
		} else {
			text++;
		}
		if (c == 0 || c == '\t' || c == '\r' || c == '\n' || length + 1 >= capacity) {
			return false;
		}
		decoded[length++] = (char)c;
	}
	decoded[length] = 0;
	return true;
}

// Weak comparison: comma separated elements, optional W/ prefix and quotes, '*' matches any file.
static bool files_etag_matches(const char *header, const char *md5) {
	char copy[BUFFER_SIZE];
	snprintf(copy, sizeof(copy), "%s", header);
	char *element = copy;
	while (element) {
		char *comma = strchr(element, ',');
		if (comma) {
			*comma = 0;
		}
		while (*element == ' ' || *element == '\t') {
			element++;
		}
		char *end = element + strlen(element);
		while (end > element && (end[-1] == ' ' || end[-1] == '\t')) {
			*--end = 0;
		}
		if (!strncmp(element, "W/", 2)) {
			element += 2;
		}
		size_t length = strlen(element);
		if (length >= 2 && element[0] == '"' && element[length - 1] == '"') {
			element[length - 1] = 0;
			element++;
		}
		if (!strcmp(element, "*") || !strcasecmp(element, md5)) {
			return true;
		}
		element = comma ? comma + 1 : NULL;
	}
	return false;
}

static const char *files_content_type(const char *name) {
	static const char *types[][2] = {
		{ "fits", "application/fits" }, { "fit", "application/fits" }, { "fts", "application/fits" },
		{ "xisf", "application/octet-stream" }, { "jpg", "image/jpeg" }, { "jpeg", "image/jpeg" },
		{ "png", "image/png" }, { "tif", "image/tiff" }, { "tiff", "image/tiff" },
		{ "avi", "video/x-msvideo" }, { "ser", "application/octet-stream" }, { "raw", "application/octet-stream" },
		{ "csv", "text/csv" }, { "txt", "text/plain" }, { "log", "text/plain" }
	};
	const char *dot = strrchr(name, '.');
	if (dot != NULL) {
		for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
			if (!strcasecmp(dot + 1, types[i][0])) {
				return types[i][1];
			}
		}
	}
	return "application/octet-stream";
}

// Escapes '"' and '\' for a quoted Content-Disposition file name.
static void files_quote(const char *name, char *quoted, size_t capacity) {
	size_t length = 0;
	for (; *name && length + 3 < capacity; name++) {
		if (*name == '"' || *name == '\\') {
			quoted[length++] = '\\';
		}
		quoted[length++] = *name;
	}
	quoted[length] = 0;
}

// Collects the request headers /files cares about besides Connection.
static void files_capture_header(const char *header, char *if_none_match, size_t capacity, bool *has_body) {
	if (!strncasecmp(header, "If-None-Match:", 14)) {
		snprintf(if_none_match, capacity, "%s", header + 14);
	} else if (!strncasecmp(header, "Content-Length:", 15)) {
		const char *value = header + 15;
		value += strspn(value, " \t");
		size_t zeros = strspn(value, "0");
		if (zeros == 0 || value[zeros + strspn(value + zeros, " \t")] != 0) {
			*has_body = true;
		}
	} else if (!strncasecmp(header, "Transfer-Encoding:", 18)) {
		*has_body = true;
	}
}

// Prefix listing for an empty selector, record listing of the given prefix otherwise.
static char *files_listing(files_list *list, const char *prefix, size_t *length) {
	size_t capacity = 1;
	for (int i = 0; i < list->count; i++) {
		capacity += strlen(list->records[i].prefix) + strlen(list->records[i].path) + 64;
	}
	char *text = indigo_safe_malloc(capacity);
	*length = 0;
	for (int i = 0; i < list->count; i++) {
		files_record *record = list->records + i;
		if (prefix == NULL) {
			bool seen = false;
			for (int j = 0; j < i && !seen; j++) {
				seen = !strcmp(list->records[j].prefix, record->prefix);
			}
			if (!seen) {
				*length += snprintf(text + *length, capacity - *length, "%s\n", record->prefix);
			}
		} else if (!strcmp(record->prefix, prefix)) {
			*length += snprintf(text + *length, capacity - *length, "%s\t%lld\t%s\n", record->path, record->size, record->md5);
		}
	}
	text[*length] = 0;
	return text;
}

static bool files_send_text(indigo_uni_handle *handle, char *text, size_t length, bool keep_alive) {
	INDIGO_PRINTF(handle, "HTTP/1.1 200 OK\r\n");
	INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
	INDIGO_PRINTF(handle, "Content-Type: text/plain; charset=UTF-8\r\n");
	INDIGO_PRINTF(handle, "Content-Length: %lu\r\n", (unsigned long)length);
	INDIGO_PRINTF(handle, "Connection: %s\r\n\r\n", keep_alive ? "keep-alive" : "close");
	if (length && indigo_uni_write(handle, text, (long)length) != (long)length) {
		goto failure;
	}
	free(text);
	return keep_alive;
failure:
	free(text);
	return false;
}

// Handles GET and DELETE of a /files target (the request path without its query). Returns whether the connection stays open.
static bool serve_files(indigo_uni_handle *handle, indigo_uni_handle **file_handle, bool delete, const char *target, const char *if_none_match, bool keep_alive) {
	const char *remainder = target[6] == '/' ? target + 7 : target + 6;
	char decoded[BUFFER_SIZE];
	if (!files_decode(remainder, decoded, sizeof(decoded)) || files_has_parent_component(decoded)) {
		INDIGO_TRACE(indigo_trace("%d <- // Malformed /files target", handle->index));
		return files_empty_response(handle, 400, false);
	}
	char prefix[PATH_MAX] = "", path[PATH_MAX] = "", md5[33] = "";
	char *text = NULL;
	size_t text_length = 0;
	bool found = false;
	files_list list;
	pthread_mutex_lock(&files_list_mutex);
	files_read_list(&list);
	if (*decoded == 0) {
		if (!delete) {
			text = files_listing(&list, NULL, &text_length);
		}
	} else {
		// The target is matched as written first; POSIX prefixes start with '/', so /files/Users/... is retried as /Users/...
		char candidate[BUFFER_SIZE + 1];
		snprintf(candidate, sizeof(candidate), "%s", decoded);
		for (int attempt = 0; attempt < 2 && text == NULL && !found; attempt++) {
			if (attempt == 1) {
				if (*decoded == '/') {
					break;
				}
				snprintf(candidate, sizeof(candidate), "/%s", decoded);
			}
			for (int i = 0; i < list.count && !delete && text == NULL; i++) {
				if (!strcmp(list.records[i].prefix, candidate)) {
					text = files_listing(&list, candidate, &text_length);
				}
			}
			for (int i = 0; i < list.count && text == NULL && !found; i++) {
				char joined[PATH_MAX];
				files_join(list.records[i].prefix, list.records[i].path, joined, sizeof(joined));
				if (!strcmp(joined, candidate)) {
					snprintf(prefix, sizeof(prefix), "%s", list.records[i].prefix);
					snprintf(path, sizeof(path), "%s", list.records[i].path);
					strcpy(md5, list.records[i].md5);
					found = true;
				}
			}
		}
	}
	files_free_list(&list);
	pthread_mutex_unlock(&files_list_mutex);
	if (text != NULL) {
		return files_send_text(handle, text, text_length, keep_alive);
	}
	if (!found) {
		return files_empty_response(handle, 404, keep_alive);
	}
	int status = 0;
	bool missing = false;
	struct stat file_stat = { 0 };
	char real_file[PATH_MAX] = "";
	if (!files_valid_record(prefix, path)) {
		missing = true;
	} else {
		char native_file[PATH_MAX], native_prefix[PATH_MAX], real_prefix[PATH_MAX];
		files_join(prefix, path, native_file, sizeof(native_file));
		files_to_native(native_file);
		snprintf(native_prefix, sizeof(native_prefix), "%s", prefix);
		files_to_native(native_prefix);
		if (indigo_uni_realpath(native_file, real_file) == NULL || indigo_uni_realpath(native_prefix, real_prefix) == NULL) {
			if (errno == ENOENT || errno == ENOTDIR) {
				missing = true;
			} else {
				status = errno == EACCES || errno == EPERM ? 403 : 500;
			}
		} else {
			char check_file[PATH_MAX];
			snprintf(check_file, sizeof(check_file), "%s", real_file);
			files_to_slash(check_file);
			files_to_slash(real_prefix);
			size_t length = strlen(real_prefix);
			bool inside = !strncmp(check_file, real_prefix, length) && ((length && real_prefix[length - 1] == '/') || check_file[length] == '/');
			if (!inside) {
				INDIGO_TRACE(indigo_trace("%d <- // %s resolves outside its prefix", handle->index, real_file));
				status = 403;
			} else if (stat(real_file, &file_stat) < 0 || (file_stat.st_mode & S_IFMT) != S_IFREG) {
				missing = true;
			}
		}
	}
	if (!missing && status == 0) {
		if (delete) {
			if (indigo_uni_remove(real_file)) {
				status = 204;
			} else if (errno == ENOENT) {
				missing = true;
			} else {
				status = errno == EACCES || errno == EPERM ? 403 : 500;
			}
		} else if (if_none_match != NULL && files_etag_matches(if_none_match, md5)) {
			status = 304;
		} else if ((*file_handle = indigo_uni_open_file(real_file, -INDIGO_LOG_TRACE)) == NULL) {
			struct stat check;
			if (stat(real_file, &check) < 0) {
				missing = true;
			} else {
				status = 403;
			}
		} else {
			status = 200;
		}
	}
	if (missing || status == 204) {
		pthread_mutex_lock(&files_list_mutex);
		files_remove_locked(prefix, path);
		pthread_mutex_unlock(&files_list_mutex);
	}
	if (missing) {
		return files_empty_response(handle, 404, keep_alive);
	}
	if (status == 304) {
		INDIGO_PRINTF(handle, "HTTP/1.1 304 Not Modified\r\n");
		INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
		INDIGO_PRINTF(handle, "ETag: \"%s\"\r\n", md5);
		INDIGO_PRINTF(handle, "Connection: %s\r\n\r\n", keep_alive ? "keep-alive" : "close");
		return keep_alive;
	}
	if (status != 200) {
		return files_empty_response(handle, status, keep_alive);
	}
	const char *base_name = strrchr(path, '/');
	base_name = base_name ? base_name + 1 : path;
	char quoted[2 * PATH_MAX];
	files_quote(base_name, quoted, sizeof(quoted));
	INDIGO_PRINTF(handle, "HTTP/1.1 200 OK\r\n");
	INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
	INDIGO_PRINTF(handle, "Content-Type: %s\r\n", files_content_type(base_name));
	INDIGO_PRINTF(handle, "Content-Length: %lld\r\n", (long long)file_stat.st_size);
	INDIGO_PRINTF(handle, "ETag: \"%s\"\r\n", md5);
	INDIGO_PRINTF(handle, "Content-Disposition: attachment; filename=\"%s\"\r\n", quoted);
	INDIGO_PRINTF(handle, "Connection: %s\r\n\r\n", keep_alive ? "keep-alive" : "close");
	long long remaining = (long long)file_stat.st_size;
	char *buffer = indigo_safe_malloc(FILES_BODY_BUFFER);
	int log_level = handle->log_level;
	handle->log_level = -abs(log_level);
	while (remaining > 0) {
		long count = indigo_uni_read_available(*file_handle, buffer, remaining < FILES_BODY_BUFFER ? (long)remaining : FILES_BODY_BUFFER);
		if (count <= 0 || indigo_uni_write(handle, buffer, count) != count) {
			keep_alive = false;
			break;
		}
		remaining -= count;
	}
	handle->log_level = log_level;
	free(buffer);
	indigo_uni_close(file_handle);
	return keep_alive;
failure:
	indigo_uni_close(file_handle);
	return false;
}

static void start_worker_thread(indigo_uni_worker_data *data) {
	indigo_rename_thread("Server worker");
	indigo_uni_handle *handle = data->handle;
	INDIGO_TRACE(indigo_trace("%d <- // Worker thread started", handle->index));
	client_count_change(1);
	long res = 0;
	char c;
	void *free_on_exit = NULL;
	indigo_uni_handle *file_handle = NULL;
	indigo_blob_entry *release_at_exit = NULL;
	struct resource *resource_at_exit = NULL;
	if (indigo_uni_wait_for_data(handle, INDIGO_SERVER_INITIAL_TIMEOUT) > 0 && indigo_uni_peek_available(handle, &c, 1) == 1) {
		if (c == '<') {
			INDIGO_TRACE(indigo_trace("%d <- // Protocol switched to XML", handle->index));
			indigo_client *protocol_adapter = indigo_xml_device_adapter(data->handle, data->handle);
			assert(protocol_adapter != NULL);
			indigo_attach_client(protocol_adapter);
			indigo_xml_parse(NULL, protocol_adapter);
			indigo_detach_client(protocol_adapter);
			indigo_release_xml_device_adapter(protocol_adapter);
		} else if (c == '{') {
			INDIGO_TRACE(indigo_trace("%d <- // Protocol switched to JSON", handle->index));
			indigo_client *protocol_adapter = indigo_json_device_adapter(data->handle, data->handle, false);
			assert(protocol_adapter != NULL);
			indigo_attach_client(protocol_adapter);
			indigo_json_parse(NULL, protocol_adapter);
			indigo_detach_client(protocol_adapter);
			indigo_release_json_device_adapter(protocol_adapter);
		} else if (c == 'G' || c == 'P' || c == 'D') {
			char request[BUFFER_SIZE];
			char header[BUFFER_SIZE];
			while (http_header_ready(handle) && (res = indigo_uni_read_line(handle, request, sizeof(request) - 1)) > 0) {
				bool keep_alive = true;
				if (!strncmp(request, "GET /", 5)) {
					char *path = request + 4;
					char *space = strchr(path, ' ');
					if (space) {
						*space = 0;
					}
					char *params = strchr(path, '?');
					if (params) {
						*params++ = 0;
					}
					char websocket_key[256] = "";
					bool websocket_key_too_long = false;
					bool use_gzip = false;
					bool use_imagebytes = false;
					char if_none_match[BUFFER_SIZE] = "";
					bool has_body = false;
					while (indigo_uni_read_line(handle, header, sizeof(header) - 1) > 0) {
						if (!strncasecmp(header, "Sec-WebSocket-Key: ", 19)) {
							// the GUID is appended in place before hashing, so the key must leave room for it and the NUL
							websocket_key_too_long = strlen(header + 19) >= sizeof(websocket_key) - strlen(WEBSOCKET_GUID);
							if (websocket_key_too_long) {
								*websocket_key = '\0';
							} else {
								strcpy(websocket_key, header + 19);
							}
						}
						if (!strcasecmp(header, "Connection: close"))
							keep_alive = false;
						if (!strncasecmp(header, "Accept-Encoding:", 16)) {
							if (strstr(header + 16, "gzip"))
								use_gzip = true;
						}
						if (!strncasecmp(header, "Accept:", 7)) {
							if (strstr(header + 7, "application/imagebytes"))
								use_imagebytes = true;
						}
						files_capture_header(header, if_none_match, sizeof(if_none_match), &has_body);
					}
					if (!strcmp(path, "/")) {
						if (websocket_key_too_long) {
							INDIGO_PRINTF(handle, "HTTP/1.1 400 Bad Request\r\n");
							INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
							INDIGO_PRINTF(handle, "Content-Type: text/plain\r\n");
							INDIGO_PRINTF(handle, "\r\n");
							INDIGO_PRINTF(handle, "Sec-WebSocket-Key too long!\r\n");
							INDIGO_TRACE(indigo_trace("%d <- // Sec-WebSocket-Key too long", handle->index));
							goto failure;
						} else if (*websocket_key) {
							unsigned char shaHash[SHA1_SIZE];
							memset(shaHash, 0, sizeof(shaHash));
							strcat(websocket_key, WEBSOCKET_GUID);
							sha1(shaHash, websocket_key, strlen(websocket_key));
							INDIGO_PRINTF(handle, "HTTP/1.1 101 Switching Protocols\r\n");
							INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
							INDIGO_PRINTF(handle, "Upgrade: websocket\r\n");
							INDIGO_PRINTF(handle, "Connection: upgrade\r\n");
							base64_encode((unsigned char *)websocket_key, shaHash, 20);
							INDIGO_PRINTF(handle, "Sec-WebSocket-Accept: %s\r\n", websocket_key);
							INDIGO_PRINTF(handle, "\r\n");
							INDIGO_TRACE(indigo_trace("%d <- // Protocol switched to JSON-over-WebSockets", handle->index));
							indigo_client *protocol_adapter = indigo_json_device_adapter(handle, handle, true);
							assert(protocol_adapter != NULL);
							indigo_attach_client(protocol_adapter);
							indigo_json_parse(NULL, protocol_adapter);
							indigo_detach_client(protocol_adapter);
							indigo_release_json_device_adapter(protocol_adapter);
						} else {
							INDIGO_PRINTF(handle, "HTTP/1.1 301 OK\r\n");
							INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
							INDIGO_PRINTF(handle, "Location: /mng.html\r\n");
							INDIGO_PRINTF(handle, "Content-type: text/html\r\n");
							INDIGO_PRINTF(handle, "\r\n");
							INDIGO_PRINTF(handle, "<a href='/mng.html'>INDIGO Server Manager</a>");
						}
						keep_alive = false;
					} else if (files_target(path)) {
						keep_alive = serve_files(handle, &file_handle, false, path, *if_none_match ? if_none_match : NULL, keep_alive && !has_body);
					} else if (!strncmp(path, "/blob/", 6)) {
						indigo_item *item;
						indigo_blob_entry *entry;
						if (sscanf(path, "/blob/%p.", &item) && (entry = release_at_exit = indigo_acquire_blob(item))) {
							indigo_item copy;
							bool copied = indigo_snapshot_blob(entry, &copy);
							indigo_release_blob(entry);
							release_at_exit = NULL;
							if (!copied) {
								INDIGO_PRINTF(handle, "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
								goto failure;
							}
							if (copy.blob.size == 0 && copy.blob.url[0]) {
								if (!indigo_populate_http_blob_item(&copy)) {
									free(copy.blob.value);
									INDIGO_PRINTF(handle, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
									goto failure;
								}
							}
							free_on_exit = copy.blob.value;
							long working_size = copy.blob.size;
							INDIGO_PRINTF(handle, "HTTP/1.1 200 OK\r\n");
							if (indigo_use_blob_buffering && use_gzip && indigo_use_blob_compression && strcmp(copy.blob.format, ".jpeg") && working_size > 0) {
								// Compression can expand incompressible bytes; leave room for deflate and gzip framing.
								size_t capacity = (size_t)working_size + (size_t)working_size / 1000 + 64;
								void *compressed = capacity <= UINT_MAX ? malloc(capacity) : NULL;
								unsigned compressed_size = (unsigned)capacity;
								if (compressed) {
									indigo_uni_compress("image", copy.blob.value, (unsigned)working_size, compressed, &compressed_size);
								}
								if (compressed && compressed_size > 0) {
									free(copy.blob.value);
									copy.blob.value = free_on_exit = compressed;
									INDIGO_PRINTF(handle, "Content-Encoding: gzip\r\n");
									INDIGO_PRINTF(handle, "X-Uncompressed-Content-Length: %ld\r\n", working_size);
									working_size = compressed_size;
								} else {
									free(compressed);
								}
							}
							INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
							if (!strcmp(copy.blob.format, ".jpeg")) {
								INDIGO_PRINTF(handle, "Content-Type: image/jpeg\r\n");
							} else {
								INDIGO_PRINTF(handle, "Content-Type: application/octet-stream\r\n");
								INDIGO_PRINTF(handle, "Content-Disposition: attachment; filename=\"%p%s\"\r\n", item, copy.blob.format);
							}
							if (keep_alive) {
								INDIGO_PRINTF(handle, "Connection: keep-alive\r\n");
							}
							INDIGO_PRINTF(handle, "Content-Length: %ld\r\n\r\n", working_size);
							handle->log_level = -abs(handle->log_level);
							if (working_size && indigo_uni_write(handle, copy.blob.value, working_size) != working_size) {
								handle->log_level = abs(handle->log_level);
								goto failure;
							}
							handle->log_level = abs(handle->log_level);
							free(free_on_exit);
							free_on_exit = NULL;
						} else {
							INDIGO_PRINTF(handle, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
							goto failure;
						}
					} else {
						struct resource *resource = resource_at_exit = acquire_resource(path);
						if (resource == NULL) {
							INDIGO_PRINTF(handle, "HTTP/1.1 404 Not found\r\n");
							INDIGO_PRINTF(handle, "Content-Type: text/plain\r\n");
							INDIGO_PRINTF(handle, "\r\n");
							INDIGO_PRINTF(handle, "%s not found!\r\n", path);
							INDIGO_TRACE(indigo_trace("%d <- // %s not found", handle->index, path));
							goto failure;
						} else if (resource->handler) {
							keep_alive = resource->handler(handle, use_imagebytes ? "GET/IMAGEBYTES" : (use_gzip ? "GET/GZIP" : "GET"), path, params);
						} else if (resource->data) {
							INDIGO_PRINTF(handle, "HTTP/1.1 200 OK\r\n");
							INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
							INDIGO_PRINTF(handle, "Content-Type: %s\r\n", resource->content_type);
							INDIGO_PRINTF(handle, "Content-Length: %d\r\n", resource->length);
							INDIGO_PRINTF(handle, "Content-Encoding: gzip\r\n");
							INDIGO_PRINTF(handle, "\r\n");
							handle->log_level = -abs(handle->log_level);
							if (indigo_uni_write(handle, (const char *)resource->data, resource->length) < 0) {
								handle->log_level = abs(handle->log_level);
								goto failure;
							}
							handle->log_level = abs(handle->log_level);
						} else if (resource->file_name) {
							char file_name[1024];
							if (*resource->file_name == '/') {
								strncpy(file_name, resource->file_name, sizeof(file_name) - 1);
								file_name[sizeof(file_name) - 1] = '\0';
							} else {
								snprintf(file_name, sizeof(file_name), "%s%c%s", indigo_uni_config_folder(), INDIGO_PATH_SEPATATOR, resource->file_name);
							}
							struct stat file_stat;
							if (stat(file_name, &file_stat) < 0 || (file_handle = indigo_uni_open_file(file_name, INDIGO_LOG_DEBUG)) == NULL) {
								INDIGO_PRINTF(handle, "HTTP/1.1 404 Not found\r\n");
								INDIGO_PRINTF(handle, "Content-Type: text/plain\r\n");
								INDIGO_PRINTF(handle, "\r\n");
								INDIGO_PRINTF(handle, "%s not found\r\n", file_name);
								INDIGO_TRACE(indigo_trace("%d <- // Failed to stat/open file %s", handle->index, file_name));
								goto failure;
							} else {
								const char *base_name = strrchr(file_name, '/');
								base_name = base_name ? base_name + 1 : file_name;
								INDIGO_PRINTF(handle, "HTTP/1.1 200 OK\r\n");
								INDIGO_PRINTF(handle, "Server: INDIGO/%d.%d-%s\r\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
								INDIGO_PRINTF(handle, "Content-Type: %s\r\n", resource->content_type);
								INDIGO_PRINTF(handle, "Content-Disposition: attachment; filename=%s\r\n", base_name);
								INDIGO_PRINTF(handle, "Content-Length: %lld\r\n", (long long)file_stat.st_size);
								INDIGO_PRINTF(handle, "\r\n");
								long remaining = file_stat.st_size;
								char buffer[128 * 1024];
								while (remaining > 0) {
									long count = indigo_uni_read_available(file_handle, buffer, remaining < sizeof(buffer) ? remaining : sizeof(buffer));
									if (count <= 0) {
										goto failure;
									}
									handle->log_level = -abs(handle->log_level);
									if (indigo_uni_write(handle, buffer, count) != count) {
										handle->log_level = abs(handle->log_level);
										goto failure;
									}
									handle->log_level = abs(handle->log_level);
									remaining -= count;
								}
								indigo_uni_close(&file_handle);
							}
						}
					}
				} else if (!strncmp(request, "PUT /", 5) || !strncmp(request, "POST /", 6)) {
					bool post = !strncmp(request, "POST /", 6);
					char *path = request + (post ? 5 : 4);
					char *space = strchr(path, ' ');
					if (space) {
						*space = 0;
					}
					if (files_target(path)) {
						files_empty_response(handle, 405, false);
						keep_alive = false;
					} else if (!strncmp(path, "/blob/", 6)) {
						if (post) {
							INDIGO_PRINTF(handle, "HTTP/1.1 405 Method Not Allowed\r\nAllow: GET, PUT\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
							goto failure;
						}
						indigo_item *item;
						indigo_blob_entry *entry;
						if (sscanf(path, "/blob/%p.", &item) && (entry = release_at_exit = indigo_acquire_blob(item))) {
							int status = receive_blob_upload(handle, entry);
							indigo_release_blob(entry);
							release_at_exit = NULL;
							const char *reason = status == 200 ? "OK" : status == 408 ? "Request Timeout" : status == 404 ? "Not Found" : status == 403 ? "Forbidden" : status == 503 ? "Service Unavailable" : "Bad Request";
							INDIGO_PRINTF(handle, "HTTP/1.1 %d %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", status, reason);
						} else {
							INDIGO_PRINTF(handle, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
						}
						keep_alive = false;
					} else {
						struct resource *resource = resource_at_exit = acquire_resource(path);
						if (resource == NULL) {
							INDIGO_PRINTF(handle, "HTTP/1.1 404 Not found\r\n");
							INDIGO_PRINTF(handle, "Content-Type: text/plain\r\n");
							INDIGO_PRINTF(handle, "\r\n");
							INDIGO_PRINTF(handle, "%s not found!\r\n", path);
							INDIGO_TRACE(indigo_trace("%d <- // %s not found", handle->index, path));
							goto failure;
						} else if (resource->handler) {
							keep_alive = resource->handler(handle, post ? "POST" : "PUT", path, NULL);
						} else if (post) {
							INDIGO_PRINTF(handle, "HTTP/1.1 405 Method Not Allowed\r\nAllow: GET\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
							goto failure;
						}
					}
				} else if (!strncmp(request, "DELETE /", 8)) {
					char *path = request + 7;
					char *space = strchr(path, ' ');
					if (space) {
						*space = 0;
					}
					char *params = strchr(path, '?');
					if (params) {
						*params = 0;
					}
					char if_none_match[BUFFER_SIZE] = "";
					bool has_body = false;
					while (indigo_uni_read_line(handle, header, sizeof(header) - 1) > 0) {
						if (!strcasecmp(header, "Connection: close")) {
							keep_alive = false;
						}
						files_capture_header(header, if_none_match, sizeof(if_none_match), &has_body);
					}
					if (files_target(path)) {
						keep_alive = serve_files(handle, &file_handle, true, path, NULL, keep_alive && !has_body);
					} else {
						files_empty_response(handle, 501, false);
						keep_alive = false;
					}
				} else {
					// other methods keep their handling, only /files answers them
					char *target = strchr(request, ' ');
					if (target && files_target(target + 1)) {
						files_empty_response(handle, 405, false);
						keep_alive = false;
					}
				}
				release_resource(resource_at_exit);
				resource_at_exit = NULL;
				if (!keep_alive) {
					break;
				}
			}
		} else {
			INDIGO_TRACE(indigo_trace("%d -> // Unrecognised protocol", handle->index));
		}
	}
failure:
	indigo_uni_close(&file_handle);
	release_resource(resource_at_exit);
	INDIGO_TRACE(indigo_trace("%d <- // Worker thread finished", handle->index));
	indigo_uni_close(&handle);
	client_count_change(-1);
	indigo_safe_free(data);
	if (free_on_exit) {
		indigo_safe_free(free_on_exit);
	}
	if (release_at_exit) {
		indigo_release_blob(release_at_exit);
	}
}

void indigo_server_add_resource(const char *path, unsigned char *data, unsigned length, const char *content_type) {
	pthread_mutex_lock(&resource_list_mutex);
	struct resource *resource = indigo_safe_malloc(sizeof(struct resource));
	resource->path = indigo_safe_malloc_copy(strlen(path) + 1, (void *)path);
	resource->data = data;
	resource->length = length;
	resource->content_type = indigo_safe_malloc_copy(strlen(content_type) + 1, (void *)content_type);
	resource->handler = NULL;
	resource->next = resources;
	resources = resource;
	pthread_mutex_unlock(&resource_list_mutex);
	INDIGO_TRACE(indigo_trace("Resource %s (%d, %s) added", path, length, content_type));
}

void indigo_server_add_file_resource(const char *path, const char *file_name, const char *content_type) {
	pthread_mutex_lock(&resource_list_mutex);
	struct resource *resource = indigo_safe_malloc(sizeof(struct resource));
	resource->path = indigo_safe_malloc_copy(strlen(path) + 1, (void *)path);
	resource->file_name = indigo_safe_malloc_copy(strlen(file_name) + 1, (void *)file_name);
	resource->content_type = indigo_safe_malloc_copy(strlen(content_type) + 1, (void *)content_type);
	resource->handler = NULL;
	resource->next = resources;
	resources = resource;
	pthread_mutex_unlock(&resource_list_mutex);
	INDIGO_TRACE(indigo_trace("Resource %s (%s, %s) added", path, file_name, content_type));
}

void indigo_server_add_handler(const char *path, bool (*handler)(indigo_uni_handle *handle, char *method, char *path, char *params)) {
	pthread_mutex_lock(&resource_list_mutex);
	struct resource *resource = indigo_safe_malloc(sizeof(struct resource));
	resource->path = indigo_safe_malloc_copy(strlen(path) + 1, (void *)path);
	resource->file_name = NULL;
	resource->content_type = NULL;
	resource->handler = handler;
	resource->next = resources;
	resources = resource;
	pthread_mutex_unlock(&resource_list_mutex);
	INDIGO_TRACE(indigo_trace("Resource %s handler added", path));
}

void indigo_server_remove_resource(const char *path) {
	pthread_mutex_lock(&resource_retirement_mutex);
	pthread_mutex_lock(&resource_list_mutex);
	struct resource *resource = resources;
	struct resource *prev = NULL;
	while (resource) {
		if (!strcmp(resource->path, path)) {
			if (prev == NULL) {
				resources = resource->next;
			} else {
				prev->next = resource->next;
			}
			retire_resource(resource);
			pthread_mutex_unlock(&resource_list_mutex);
			pthread_mutex_unlock(&resource_retirement_mutex);
			INDIGO_TRACE(indigo_trace("Resource %s removed", path));
			return;
		}
		prev = resource;
		resource = resource->next;
	}
	pthread_mutex_unlock(&resource_list_mutex);
	pthread_mutex_unlock(&resource_retirement_mutex);
}

void indigo_server_remove_resources(void) {
	pthread_mutex_lock(&resource_retirement_mutex);
	pthread_mutex_lock(&resource_list_mutex);
	struct resource *resource = resources;
	resources = NULL;
	while (resource) {
		struct resource *next = resource->next;
		INDIGO_TRACE(indigo_trace("Resource %s removed", resource->path));
		retire_resource(resource);
		resource = next;
	}
	pthread_mutex_unlock(&resource_list_mutex);
	pthread_mutex_unlock(&resource_retirement_mutex);
}

void indigo_default_server_callback(int count) {
	static DNSServiceRef sd_http = NULL;
	static DNSServiceRef sd_indigo = NULL;
	static pthread_mutex_t dns_mutex = PTHREAD_MUTEX_INITIALIZER;
	if (startup_initiated) {
		startup_initiated = false;
		if (indigo_use_bonjour) {
#if defined(INDIGO_LINUX)
			/* UGLY but the only way to suppress compat mode warning messages on Linux */
			setenv("AVAHI_COMPAT_NOWARN", "1", 1);
#endif
			pthread_mutex_lock(&dns_mutex);
			int result = 0;
			if (!sd_http) {
				result = DNSServiceRegister(&sd_http, 0, 0, indigo_local_service_name, MDNS_HTTP_TYPE, NULL, NULL, htons(indigo_server_tcp_port), 0, NULL, NULL, NULL);
				if (result != kDNSServiceErr_NoError) {
					indigo_error("DNSServiceRegister -> %d", result);
				}
			}
			if (!sd_indigo) {
				result = DNSServiceRegister(&sd_indigo, 0, 0, indigo_local_service_name, MDNS_INDIGO_TYPE, NULL, NULL, htons(indigo_server_tcp_port), 0, NULL, NULL, NULL);
				if (result != kDNSServiceErr_NoError) {
					indigo_error("DNSServiceRegister -> %d", result);
				}
			}
			INDIGO_LOG(indigo_log("Service registered as %s", indigo_local_service_name));
			pthread_mutex_unlock(&dns_mutex);
		}
	} else if (shutdown_initiated) {
		pthread_mutex_lock(&dns_mutex);
		if (indigo_use_bonjour) {
			if (sd_indigo) {
				DNSServiceRefDeallocate(sd_indigo);
				sd_indigo = NULL;
			}
			if (sd_http) {
				DNSServiceRefDeallocate(sd_http);
				sd_http = NULL;
			}
			INDIGO_LOG(indigo_log("Service unregistered"));
		}
		pthread_mutex_unlock(&dns_mutex);
	} else {
		INDIGO_TRACE(indigo_trace("%d clients", count));
	}
}

indigo_result indigo_server_start(void (*callback)(int)) {
	indigo_rename_thread("Server listener");
	indigo_use_blob_caching = true;
	server_callback = callback ? callback : indigo_default_server_callback;
	shutdown_initiated = false;
	startup_initiated = true;
	indigo_is_ephemeral_port = indigo_server_tcp_port == 0;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	signal(SIGPIPE, SIG_IGN);
#endif
	indigo_uni_open_tcp_server_socket(&indigo_server_tcp_port, &server_handle, start_worker_thread, NULL, server_socket_callback, INDIGO_LOG_TRACE);
	server_callback(0);
	return INDIGO_OK;
}

void indigo_server_shutdown() {
	if (!shutdown_initiated) {
		shutdown_initiated = true;
		indigo_uni_close(&server_handle);
	}
}

/*
 Copyright (c) 2014 Malte Hildingsson, malte (at) afterwi.se

 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in
 all copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 THE SOFTWARE.
 */

static inline void sha1mix(unsigned *_sha1_restrict r, unsigned *_sha1_restrict w) {
	unsigned a = r[0];
	unsigned b = r[1];
	unsigned c = r[2];
	unsigned d = r[3];
	unsigned e = r[4];
	unsigned t, i = 0;

#define rol(x,s) ((x) << (s) | (unsigned) (x) >> (32 - (s)))
#define mix(f,v) do { \
t = (f) + (v) + rol(a, 5) + e + w[i & 0xf]; \
e = d; \
d = c; \
c = rol(b, 30); \
b = a; \
a = t; \
} while (0)

	for (; i < 16; ++i)
  mix(d ^ (b & (c ^ d)), 0x5a827999);

	for (; i < 20; ++i) {
		w[i & 0xf] = rol(w[i + 13 & 0xf] ^ w[i + 8 & 0xf] ^ w[i + 2 & 0xf] ^ w[i & 0xf], 1);
		mix(d ^ (b & (c ^ d)), 0x5a827999);
	}

	for (; i < 40; ++i) {
		w[i & 0xf] = rol(w[i + 13 & 0xf] ^ w[i + 8 & 0xf] ^ w[i + 2 & 0xf] ^ w[i & 0xf], 1);
		mix(b ^ c ^ d, 0x6ed9eba1);
	}

	for (; i < 60; ++i) {
		w[i & 0xf] = rol(w[i + 13 & 0xf] ^ w[i + 8 & 0xf] ^ w[i + 2 & 0xf] ^ w[i & 0xf], 1);
		mix((b & c) | (d & (b | c)), 0x8f1bbcdc);
	}

	for (; i < 80; ++i) {
		w[i & 0xf] = rol(w[i + 13 & 0xf] ^ w[i + 8 & 0xf] ^ w[i + 2 & 0xf] ^ w[i & 0xf], 1);
		mix(b ^ c ^ d, 0xca62c1d6);
	}

#undef mix
#undef rol

	r[0] += a;
	r[1] += b;
	r[2] += c;
	r[3] += d;
	r[4] += e;
}

void sha1(unsigned char h[SHA1_SIZE], const void *_sha1_restrict p, size_t n) {
	size_t i = 0;
	unsigned w[16], r[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};

	for (; i < (n & ~0x3f);) {
		do w[i >> 2 & 0xf] =
			(unsigned)((const unsigned char *) p)[i + 3] << 0x00 |
			(unsigned)((const unsigned char *) p)[i + 2] << 0x08 |
			(unsigned)((const unsigned char *) p)[i + 1] << 0x10 |
			(unsigned)((const unsigned char *) p)[i + 0] << 0x18;
		while ((i += 4) & 0x3f);
		sha1mix(r, w);
	}

	memset(w, 0, sizeof w);

	for (; i < n; ++i)
  w[i >> 2 & 0xf] |= (unsigned)((const unsigned char *) p)[i] << ((3 ^ (i & 3)) << 3);

	w[i >> 2 & 0xf] |= 0x80u << ((3 ^ (i & 3)) << 3);

	if ((n & 0x3f) > 56) {
		sha1mix(r, w);
		memset(w, 0, sizeof w);
	}

	w[15] = (unsigned) n << 3;
	sha1mix(r, w);

	for (i = 0; i < 5; ++i) {
		h[(i << 2) + 0] = (unsigned char) (r[i] >> 0x18);
		h[(i << 2) + 1] = (unsigned char) (r[i] >> 0x10);
		h[(i << 2) + 2] = (unsigned char) (r[i] >> 0x08);
		h[(i << 2) + 3] = (unsigned char) (r[i] >> 0x00);
	}
}
