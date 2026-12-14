// Copyright (c) 2026 Rumen G. Bogdanovski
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
// 3.0 by Rumen G. Bogdanovski <rumenastro@gmail.com>

/** INDIGO files tool - lists, downloads, moves and cleans up the files an INDIGO server serves through /files
 \file indigo_files.c
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <errno.h>
#include <time.h>
#include <signal.h>
#include <ctype.h>
#include <locale.h>
#include <wchar.h>
#include <wctype.h>
#include <sys/types.h>
#include <sys/stat.h>
#if defined(INDIGO_WINDOWS)
#include <io.h>
#else
#include <unistd.h>
#endif

#include <indigo/indigo_bus.h>
#include <indigo/indigo_uni_io.h>
#include <indigo/indigo_md5.h>

#define DEFAULT_PORT	7624
#define LINE_SIZE	1024
#define MAX_HEADER_LINES	64
#define BODY_CHUNK	(128 * 1024)
#define CONNECT_TIMEOUT	5000000L
#define IO_TIMEOUT	30.0
#define WAIT_SLICE	0.25
#define REUSE_WINDOW	2.0
// The server reads the request line into a 1024 byte buffer; the line and its LF must fit into 1023 bytes.
#define MAX_REQUEST_LINE	1022
#define MAX_FREE_NAME	9999
#define MAX_ERROR_BODY	(64 * 1024)

#define EXIT_DONE	0
#define EXIT_USAGE	1
#define EXIT_SERVER	2
#define EXIT_FAILED	3
#define EXIT_ABORTED	4

typedef enum {
	COMMAND_LIST,
	COMMAND_GET,
	COMMAND_MOVE,
	COMMAND_CLEAN
} command_type;

typedef enum {
	RESULT_OK,
	RESULT_TIMEOUT,
	RESULT_LOST,
	RESULT_CONNECT,
	RESULT_PROTOCOL,
	RESULT_INTERRUPTED
} http_result;

typedef struct {
	int prefix;
	char *path;
	long long size;
	char md5[33];
	bool selected;
} files_record;

typedef struct {
	char *path;
	long long size;
	char md5[33];
	int order;
} local_file;

typedef struct {
	int status;
	bool close;
	long long length;
	char etag[64];
} http_response;

// Per-prefix counts for the subtotal line of each location.
typedef struct {
	int done;
	int here;
	int new_count;
	int failed;
	int removed;
	int new_left;
	long long bytes;
} prefix_tally;

typedef struct {
	char *path;
#if !defined(INDIGO_WINDOWS)
	dev_t device;
	ino_t inode;
#endif
} server_file;

static command_type command;
static char host[256] = "localhost";
static int port = DEFAULT_PORT;
static int option_port = 0;
static const char *local_dir = ".";
static bool again = false;
static bool force = false;
static bool assume_yes = false;
static bool dry_run = false;
static bool tsv = false;
// human output to a terminal quotes the paths like ls
static bool quote_names = false;

static const char **patterns = NULL;
static bool *pattern_used = NULL;
static int pattern_count = 0;
static char **prefixes = NULL;
static int prefix_count = 0;
static files_record *records = NULL;
static int record_count = 0;
static int record_capacity = 0;
static local_file *local_files = NULL;
static int local_count = 0;
static int local_capacity = 0;
static int local_order = 0;
static long long *selected_sizes = NULL;
static int selected_size_count = 0;
static int heading_prefix = -1;
static prefix_tally *tallies = NULL;
// per prefix: a path in its block is quoted, so the unquoted ones get a leading space
static bool *aligned_blocks = NULL;

static indigo_uni_handle *connection = NULL;
static double connection_time = 0;

static volatile sig_atomic_t interrupted = 0;
static bool server_error = false;
static bool any_failure = false;
static bool aborted = false;
// move in human output: the got line of a downloaded file waits for its removal, which turns it into one moved line
static bool got_pending = false;
static char *got_tail = NULL;

static int count_done = 0;
static long long bytes_done = 0;
static int count_here = 0;
static int count_failed = 0;
static int count_removed = 0;
static long long bytes_removed = 0;
static int count_new_left = 0;

// ---------------------------------------------------------------------------- helpers

static double monotonic_seconds(void) {
#if defined(INDIGO_WINDOWS)
	return GetTickCount64() / 1000.0;
#else
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return now.tv_sec + now.tv_nsec / 1e9;
#endif
}

static void signal_handler(int signo) {
	interrupted = 1;
}

// Type and size of a local file: 1 regular file, 2 folder, 0 anything else, -1 missing.
static int local_stat(const char *path, long long *size) {
#if defined(INDIGO_WINDOWS)
	struct _stat64 file_stat;
	if (_stat64(path, &file_stat) != 0) {
		return -1;
	}
#else
	struct stat file_stat;
	if (stat(path, &file_stat) != 0) {
		return -1;
	}
#endif
	if (size != NULL) {
		*size = (long long)file_stat.st_size;
	}
	if ((file_stat.st_mode & S_IFMT) == S_IFREG) {
		return 1;
	}
	if ((file_stat.st_mode & S_IFMT) == S_IFDIR) {
		return 2;
	}
	return 0;
}

// Any file, folder or link (a dangling one included) of that name.
static bool local_exists(const char *path) {
#if defined(INDIGO_WINDOWS)
	struct _stat64 file_stat;
	return _stat64(path, &file_stat) == 0;
#else
	struct stat file_stat;
	return lstat(path, &file_stat) == 0;
#endif
}

static void to_native(char *text) {
	if (INDIGO_PATH_SEPATATOR != '/') {
		for (char *p = text; *p; p++) {
			if (*p == '/') {
				*p = INDIGO_PATH_SEPATATOR;
			}
		}
	}
}

static void to_slash(char *text) {
	if (INDIGO_PATH_SEPATATOR != '/') {
		for (char *p = text; *p; p++) {
			if (*p == INDIGO_PATH_SEPATATOR) {
				*p = '/';
			}
		}
	}
}

// prefix + path, with a '/' inserted when the prefix does not end with one, as the server joins them
static void join_record(files_record *record, char *joined, size_t capacity) {
	const char *prefix = prefixes[record->prefix];
	size_t length = strlen(prefix);
	snprintf(joined, capacity, "%s%s%s", prefix, length && prefix[length - 1] == '/' ? "" : "/", record->path);
}

// Decimal units with three significant digits: 950 B, 20.0 kB, 12.6 MB, 140 MB, 1.20 GB.
static void format_size(long long size, char *text, size_t capacity) {
	static const char *units[] = { "kB", "MB", "GB", "TB" };
	if (size < 1000) {
		snprintf(text, capacity, "%lld B", size);
		return;
	}
	double value = size / 1e3;
	int unit = 0;
	while (unit < 3 && value >= 999.5) {
		value /= 1e3;
		unit++;
	}
	snprintf(text, capacity, value >= 99.95 ? "%.0f %s" : value >= 9.995 ? "%.1f %s" : "%.2f %s", value, units[unit]);
}

static const char *plural(int count) {
	return count == 1 ? "" : "s";
}

// Local paths may contain TAB, CR, LF and '\', which are escaped in TSV output.
static void tsv_escape(const char *text, char *escaped, size_t capacity) {
	size_t length = 0;
	for (; *text && length + 3 < capacity; text++) {
		char replacement = 0;
		switch (*text) {
			case '\t':
				replacement = 't';
				break;
			case '\r':
				replacement = 'r';
				break;
			case '\n':
				replacement = 'n';
				break;
			case '\\':
				replacement = '\\';
				break;
		}
		if (replacement) {
			escaped[length++] = '\\';
			escaped[length++] = replacement;
		} else {
			escaped[length++] = *text;
		}
	}
	escaped[length] = 0;
}

// ---------------------------------------------------------------------------- options

static void print_help(const char *name) {
	printf("INDIGO files tool v.%d.%d-%s built on %s %s.\n", (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD, __DATE__, __TIME__);
	printf("usage: %s [host[:port]] list [options] [pattern ...]\n", name);
	printf("       %s [host[:port]] get [options] [pattern ...]\n", name);
	printf("       %s [host[:port]] move [options] [pattern ...]\n", name);
	printf("       %s [host[:port]] clean [options] [pattern ...]\n", name);
	printf("options:\n"
	       "       -h  | --help\n"
	       "       -v  | --enable-info\n"
	       "       -vv | --enable-debug\n"
	       "       -vvv| --enable-trace\n"
	       "       -r  | --remote-server host[:port]   (default: localhost)\n"
	       "       -p  | --port port                   (default: 7624)\n"
	       "       -d  | --dir dir                     local folder (default: .)\n"
	       "       -a  | --again                       get, move: download files that are here too\n"
	       "       -f  | --force                       clean: remove new files too (they will be lost)\n"
	       "       -n  | --dry-run                     get, move, clean: change nothing\n"
	       "       -y  | --yes                         clean: do not ask\n"
	       "       -t  | --tsv                         tab-separated output\n"
	       "notes:\n"
	       "       list shows each server file as here (a local copy exists) or new\n"
	       "       get downloads new files, move also removes them from the server,\n"
	       "       clean removes from the server the files that are here\n"
	       "       patterns match the server path: * ? [...] [!...], case-sensitive;\n"
	       "       quote them: '*M31*'\n"
	       "       exit codes: 0 done, 1 usage, 2 server error, 3 failed files, 4 aborted\n"
	);
}

static bool parse_remote_server(const char *text, char *hostname, size_t capacity, int *port_number) {
	const char *separator = strchr(text, ':');
	size_t length = separator ? (size_t)(separator - text) : strlen(text);
	if (length == 0 || length >= capacity) {
		return false;
	}
	memcpy(hostname, text, length);
	hostname[length] = 0;
	if (separator) {
		char *end;
		errno = 0;
		long value = strtol(separator + 1, &end, 10);
		if (errno || end == separator + 1 || *end || value < 1 || value > 65535) {
			return false;
		}
		*port_number = (int)value;
	}
	return true;
}

static bool option_applies(const char *option, bool applies) {
	if (!applies) {
		fprintf(stderr, "indigo_files: option %s does not apply to this command\n", option);
	}
	return applies;
}

static bool parse_command(const char *arg) {
	if (!strcmp(arg, "list")) {
		command = COMMAND_LIST;
	} else if (!strcmp(arg, "get")) {
		command = COMMAND_GET;
	} else if (!strcmp(arg, "move")) {
		command = COMMAND_MOVE;
	} else if (!strcmp(arg, "clean")) {
		command = COMMAND_CLEAN;
	} else {
		return false;
	}
	return true;
}

// Returns -1 when the arguments are valid, otherwise the exit code.
static int parse_arguments(int argc, const char *argv[]) {
	if (argc < 2) {
		print_help(argv[0]);
		return EXIT_DONE;
	}
	bool command_given = false;
	bool host_given = false;
	bool remote_given = false;
	patterns = indigo_safe_malloc(sizeof(char *) * argc);
	// options are checked against the command once it is known, so they may also come before it
	const char *only_get = NULL, *only_clean = NULL, *not_list = NULL;
	for (int i = 1; i < argc; i++) {
		const char *arg = argv[i];
		if (arg[0] != '-') {
			if (command_given) {
				patterns[pattern_count++] = arg;
			} else if (parse_command(arg)) {
				command_given = true;
			} else if (!host_given) {
				if (!parse_remote_server(arg, host, sizeof(host), &port)) {
					fprintf(stderr, "indigo_files: unknown command or invalid server '%s', see %s --help\n", arg, argv[0]);
					return EXIT_USAGE;
				}
				host_given = true;
			} else {
				fprintf(stderr, "indigo_files: unknown command '%s', see %s --help\n", arg, argv[0]);
				return EXIT_USAGE;
			}
		} else if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
			print_help(argv[0]);
			return EXIT_DONE;
		} else if (!strcmp(arg, "-v") || !strcmp(arg, "--enable-info") || !strcmp(arg, "-vv") || !strcmp(arg, "--enable-debug") || !strcmp(arg, "-vvv") || !strcmp(arg, "--enable-trace")) {
			// the log level is set by indigo_start()
		} else if (!strcmp(arg, "-r") || !strcmp(arg, "--remote-server")) {
			if (i + 1 >= argc) {
				fprintf(stderr, "indigo_files: no host specified\n");
				return EXIT_USAGE;
			}
			if (!parse_remote_server(argv[++i], host, sizeof(host), &port)) {
				fprintf(stderr, "indigo_files: invalid remote server '%s'\n", argv[i]);
				return EXIT_USAGE;
			}
			remote_given = true;
		} else if (!strcmp(arg, "-p") || !strcmp(arg, "--port")) {
			if (i + 1 >= argc) {
				fprintf(stderr, "indigo_files: no port specified\n");
				return EXIT_USAGE;
			}
			char *end;
			errno = 0;
			long value = strtol(argv[++i], &end, 10);
			if (errno || end == argv[i] || *end || value < 1 || value > 65535) {
				fprintf(stderr, "indigo_files: invalid port '%s'\n", argv[i]);
				return EXIT_USAGE;
			}
			option_port = (int)value;
		} else if (!strcmp(arg, "-d") || !strcmp(arg, "--dir")) {
			if (i + 1 >= argc || *argv[i + 1] == 0) {
				fprintf(stderr, "indigo_files: no folder specified\n");
				return EXIT_USAGE;
			}
			local_dir = argv[++i];
		} else if (!strcmp(arg, "-a") || !strcmp(arg, "--again")) {
			only_get = arg;
			again = true;
		} else if (!strcmp(arg, "-f") || !strcmp(arg, "--force")) {
			only_clean = arg;
			force = true;
		} else if (!strcmp(arg, "-y") || !strcmp(arg, "--yes")) {
			only_clean = arg;
			assume_yes = true;
		} else if (!strcmp(arg, "-n") || !strcmp(arg, "--dry-run")) {
			not_list = arg;
			dry_run = true;
		} else if (!strcmp(arg, "-t") || !strcmp(arg, "--tsv")) {
			tsv = true;
		} else {
			fprintf(stderr, "indigo_files: unknown option '%s', see %s --help\n", arg, argv[0]);
			return EXIT_USAGE;
		}
	}
	if (!command_given) {
		fprintf(stderr, "indigo_files: no command given (list, get, move or clean), see %s --help\n", argv[0]);
		return EXIT_USAGE;
	}
	if (only_get && !option_applies(only_get, command == COMMAND_GET || command == COMMAND_MOVE)) {
		return EXIT_USAGE;
	}
	if (only_clean && !option_applies(only_clean, command == COMMAND_CLEAN)) {
		return EXIT_USAGE;
	}
	if (not_list && !option_applies(not_list, command != COMMAND_LIST)) {
		return EXIT_USAGE;
	}
	if (host_given && remote_given) {
		fprintf(stderr, "indigo_files: warning: the server is given both as an argument and with -r, the later one is used\n");
	}
	if (option_port) {
		port = option_port;
	}
	pattern_used = indigo_safe_malloc(sizeof(bool) * (pattern_count + 1));
	memset(pattern_used, 0, sizeof(bool) * (pattern_count + 1));
	return -1;
}

// ---------------------------------------------------------------------------- selection

// Length of the UTF-8 sequence at text; 1 for an invalid or truncated sequence.
static int utf8_length(const char *text) {
	unsigned char c = (unsigned char)*text;
	int length = c >= 0xF8 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
	for (int i = 1; i < length; i++) {
		if ((text[i] & 0xC0) != 0x80) {
			return 1;
		}
	}
	return length;
}

static uint32_t utf8_decode(const char *text, int length) {
	const unsigned char *bytes = (const unsigned char *)text;
	if (length == 1) {
		return bytes[0];
	}
	uint32_t value = bytes[0] & (0xFF >> (length + 1));
	for (int i = 1; i < length; i++) {
		value = (value << 6) | (bytes[i] & 0x3F);
	}
	return value;
}

// Matches character c against the set after '['; returns the pattern after ']' or NULL for an unterminated set.
static const char *match_set(const char *pattern, uint32_t c, bool *matched) {
	bool negate = false;
	bool found = false;
	bool first = true;
	if (*pattern == '!' || *pattern == '^') {
		negate = true;
		pattern++;
	}
	while (*pattern && (first || *pattern != ']')) {
		first = false;
		if (*pattern == '\\' && pattern[1]) {
			pattern++;
		}
		int length = utf8_length(pattern);
		uint32_t low = utf8_decode(pattern, length);
		uint32_t high = low;
		pattern += length;
		if (*pattern == '-' && pattern[1] && pattern[1] != ']') {
			pattern++;
			if (*pattern == '\\' && pattern[1]) {
				pattern++;
			}
			length = utf8_length(pattern);
			high = utf8_decode(pattern, length);
			pattern += length;
		}
		if (c >= low && c <= high) {
			found = true;
		}
	}
	if (*pattern != ']') {
		return NULL;
	}
	*matched = found != negate;
	return pattern + 1;
}

// Glob anchored at both ends, '*' also matches '/'; iterative, backtracking to the last '*' only.
static bool glob_match(const char *pattern, const char *text) {
	const char *star_pattern = NULL;
	const char *star_text = NULL;
	while (*text) {
		if (*pattern == '*') {
			while (*pattern == '*') {
				pattern++;
			}
			star_pattern = pattern;
			star_text = text;
			continue;
		}
		int length = utf8_length(text);
		bool matched = false;
		const char *next = pattern;
		if (*pattern == '?') {
			matched = true;
			next = pattern + 1;
		} else if (*pattern == '[') {
			next = match_set(pattern + 1, utf8_decode(text, length), &matched);
			if (next == NULL) {
				matched = *text == '[';
				next = pattern + 1;
			}
		} else if (*pattern) {
			const char *literal = pattern;
			if (*literal == '\\' && literal[1]) {
				literal++;
			}
			int literal_length = utf8_length(literal);
			matched = literal_length == length && !memcmp(literal, text, length);
			next = literal + literal_length;
		}
		if (matched) {
			pattern = next;
			text += length;
		} else if (star_pattern != NULL) {
			star_text += utf8_length(star_text);
			text = star_text;
			pattern = star_pattern;
		} else {
			return false;
		}
	}
	while (*pattern == '*') {
		pattern++;
	}
	return *pattern == 0;
}

// Without patterns every record is selected, otherwise a record whose path below its prefix matches any of them.
static bool record_selected(files_record *record) {
	if (pattern_count == 0) {
		return true;
	}
	bool selected = false;
	for (int i = 0; i < pattern_count; i++) {
		if (glob_match(patterns[i], record->path)) {
			pattern_used[i] = true;
			selected = true;
		}
	}
	return selected;
}

// ---------------------------------------------------------------------------- URL

// Appends text with every byte except A-Z a-z 0-9 - . _ ~ and '/' written as %HH.
static bool url_append_encoded(char *url, size_t capacity, const char *text) {
	size_t length = strlen(url);
	for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
		if (length + 4 >= capacity) {
			return false;
		}
		if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '.' || *p == '_' || *p == '~' || *p == '/') {
			url[length++] = (char)*p;
		} else {
			length += snprintf(url + length, capacity - length, "%%%02X", *p);
		}
	}
	url[length] = 0;
	return true;
}

// /files/ + encoded prefix (with its leading '/') and path; false when the request line would not fit the server's buffer.
static bool build_target(const char *method, int prefix, files_record *record, char *target, size_t capacity) {
	char joined[2 * PATH_MAX];
	if (record != NULL) {
		join_record(record, joined, sizeof(joined));
	} else {
		snprintf(joined, sizeof(joined), "%s", prefixes[prefix]);
	}
	snprintf(target, capacity, "/files/");
	if (!url_append_encoded(target, capacity, joined)) {
		return false;
	}
	return strlen(method) + 1 + strlen(target) + strlen(" HTTP/1.1") <= MAX_REQUEST_LINE;
}

// ---------------------------------------------------------------------------- HTTP

static void http_close(void) {
	indigo_uni_close(&connection);
}

static bool http_open(void) {
	http_close();
	// A negative level logs byte counts only, so trace logging never dumps file data; the tool logs requests and
	// headers itself. The handle fields are not touched: their layout differs between libindigo and libindigo_client.
	connection = indigo_uni_open_client_socket_with_timeout(host, port, SOCK_STREAM, CONNECT_TIMEOUT, -INDIGO_LOG_TRACE);
	if (connection == NULL) {
		return false;
	}
	indigo_uni_set_socket_read_timeout(connection, (long)(IO_TIMEOUT * 1000000));
	indigo_uni_set_socket_write_timeout(connection, (long)(IO_TIMEOUT * 1000000));
	return true;
}

// Waits in short slices so an interrupt is noticed; 1 data or end of stream, 0 timeout, -1 error, -2 interrupted.
static int http_wait(double timeout) {
	double deadline = monotonic_seconds() + timeout;
	while (!interrupted) {
		double remaining = deadline - monotonic_seconds();
		if (remaining <= 0) {
			return 0;
		}
		int result = indigo_uni_wait_for_data(connection, (long)((remaining < WAIT_SLICE ? remaining : WAIT_SLICE) * 1000000));
		if (result != 0) {
			return result;
		}
	}
	return -2;
}

// One LF terminated line, without CR and LF, into line; an overlong line is a protocol error.
static http_result http_read_line(char *line, size_t capacity) {
	int ready = http_wait(IO_TIMEOUT);
	if (ready == -2) {
		return RESULT_INTERRUPTED;
	}
	if (ready == 0) {
		return RESULT_TIMEOUT;
	}
	if (ready < 0) {
		return RESULT_LOST;
	}
	long length = indigo_uni_read_section2(connection, line, (long)capacity - 1, "\n", "\r", (long)(IO_TIMEOUT * 1000000), (long)(IO_TIMEOUT * 1000000));
	if (length <= 0) {
		return RESULT_LOST;
	}
	if (line[length - 1] != '\n') {
		return length >= (long)capacity - 1 ? RESULT_PROTOCOL : RESULT_TIMEOUT;
	}
	line[length - 1] = 0;
	return RESULT_OK;
}

static bool connection_close_token(const char *value) {
	while (*value) {
		size_t length = strcspn(value, ",");
		const char *start = value;
		while (length && (*start == ' ' || *start == '\t')) {
			start++;
			length--;
		}
		while (length && (start[length - 1] == ' ' || start[length - 1] == '\t')) {
			length--;
		}
		if (length == 5 && !strncasecmp(start, "close", 5)) {
			return true;
		}
		value += strcspn(value, ",");
		if (*value == ',') {
			value++;
		}
	}
	return false;
}

static http_result http_read_response_head(http_response *response) {
	char line[LINE_SIZE];
	http_result result = http_read_line(line, sizeof(line));
	if (result != RESULT_OK) {
		return result;
	}
	INDIGO_DEBUG(indigo_debug("indigo_files: %s", line));
	memset(response, 0, sizeof(*response));
	response->length = -1;
	if (strncmp(line, "HTTP/1.", 7) || (line[7] != '0' && line[7] != '1') || line[8] != ' ' || !isdigit((unsigned char)line[9]) || !isdigit((unsigned char)line[10]) || !isdigit((unsigned char)line[11]) || (line[12] != ' ' && line[12] != 0)) {
		return RESULT_PROTOCOL;
	}
	response->status = atoi(line + 9);
	response->close = line[7] == '0';
	// at most MAX_HEADER_LINES header lines before the empty line
	for (int i = 0; ; i++) {
		result = http_read_line(line, sizeof(line));
		if (result != RESULT_OK) {
			return result;
		}
		if (*line == 0) {
			break;
		}
		if (i == MAX_HEADER_LINES) {
			return RESULT_PROTOCOL;
		}
		INDIGO_TRACE(indigo_trace("indigo_files: %s", line));
		char *colon = strchr(line, ':');
		if (colon == NULL || colon == line) {
			return RESULT_PROTOCOL;
		}
		*colon = 0;
		char *value = colon + 1;
		value += strspn(value, " \t");
		char *end = value + strlen(value);
		while (end > value && (end[-1] == ' ' || end[-1] == '\t')) {
			*--end = 0;
		}
		if (!strcasecmp(line, "Content-Length")) {
			size_t digits = strlen(value);
			if (digits == 0 || digits > 18 || strspn(value, "0123456789") != digits) {
				return RESULT_PROTOCOL;
			}
			response->length = strtoll(value, NULL, 10);
		} else if (!strcasecmp(line, "Connection")) {
			response->close = response->close || connection_close_token(value);
		} else if (!strcasecmp(line, "ETag")) {
			snprintf(response->etag, sizeof(response->etag), "%s", value);
		} else if (!strcasecmp(line, "Transfer-Encoding")) {
			return RESULT_PROTOCOL;
		}
	}
	if (response->length < 0) {
		if (response->status != 204 && response->status != 304) {
			return RESULT_PROTOCOL;
		}
		response->length = 0;
	}
	return RESULT_OK;
}

// Sends a request and reads the response head. The connection is reused only within the reuse window, and a
// reused connection that fails before the status line arrives is replaced once. RESULT_LOST means the connection
// broke after the response had started; the request is not repeated.
static http_result http_send_request(const char *method, const char *target, http_response *response) {
	char request[LINE_SIZE + 512];
	int length = snprintf(request, sizeof(request), "%s %s HTTP/1.1\r\nHost: %s:%d\r\nUser-Agent: indigo_files/%d.%d-%s\r\nConnection: keep-alive\r\n\r\n", method, target, host, port, (INDIGO_VERSION_CURRENT >> 8) & 0xFF, INDIGO_VERSION_CURRENT & 0xFF, INDIGO_BUILD);
	if (length <= 0 || length >= (int)sizeof(request)) {
		return RESULT_PROTOCOL;
	}
	for (int attempt = 0; attempt < 2; attempt++) {
		if (interrupted) {
			return RESULT_INTERRUPTED;
		}
		bool reused = connection != NULL && monotonic_seconds() - connection_time < REUSE_WINDOW;
		if (!reused && !http_open()) {
			return RESULT_CONNECT;
		}
		INDIGO_DEBUG(indigo_debug("indigo_files: %s %s%s", method, target, reused ? " (reused connection)" : ""));
		INDIGO_TRACE(indigo_trace("indigo_files: %.*s", length - 4, request));
		if (indigo_uni_write(connection, request, length) != length) {
			http_close();
			if (reused) {
				INDIGO_DEBUG(indigo_debug("indigo_files: reused connection closed by the server, reconnecting"));
				continue;
			}
			return RESULT_CONNECT;
		}
		char first;
		int ready = http_wait(IO_TIMEOUT);
		if (ready == -2) {
			http_close();
			return RESULT_INTERRUPTED;
		}
		if (ready == 0) {
			http_close();
			return RESULT_TIMEOUT;
		}
		if (ready < 0 || indigo_uni_peek_available(connection, &first, 1) != 1) {
			http_close();
			if (reused) {
				INDIGO_DEBUG(indigo_debug("indigo_files: reused connection closed by the server, reconnecting"));
				continue;
			}
			return RESULT_CONNECT;
		}
		http_result result = http_read_response_head(response);
		if (result != RESULT_OK) {
			http_close();
			return result;
		}
		return RESULT_OK;
	}
	return RESULT_CONNECT;
}

// Called once the body of a response is consumed.
static void http_finish(http_response *response) {
	connection_time = monotonic_seconds();
	if (response->close) {
		http_close();
	}
}

// Up to capacity body bytes; returns their count or a negative http_result.
static long http_read_chunk(void *buffer, long capacity) {
	int ready = http_wait(IO_TIMEOUT);
	if (ready == -2) {
		return -RESULT_INTERRUPTED;
	}
	if (ready == 0) {
		return -RESULT_TIMEOUT;
	}
	if (ready < 0) {
		return -RESULT_LOST;
	}
	long count = indigo_uni_read_available(connection, buffer, capacity);
	return count > 0 ? count : -RESULT_LOST;
}

// Reads the whole body into memory (listings and error responses).
static http_result http_read_body(http_response *response, char **body) {
	*body = indigo_safe_malloc((size_t)response->length + 1);
	long long received = 0;
	while (received < response->length) {
		long long remaining = response->length - received;
		long count = http_read_chunk(*body + received, remaining < BODY_CHUNK ? (long)remaining : BODY_CHUNK);
		if (count < 0) {
			http_close();
			free(*body);
			*body = NULL;
			return (http_result)-count;
		}
		received += count;
	}
	(*body)[received] = 0;
	http_finish(response);
	return RESULT_OK;
}

// A small body is read and dropped, a larger one closes the connection.
static void http_discard_body(http_response *response) {
	if (response->length > MAX_ERROR_BODY) {
		http_close();
		return;
	}
	char *body = NULL;
	if (http_read_body(response, &body) == RESULT_OK) {
		free(body);
	}
}

// ---------------------------------------------------------------------------- server data

static void report_server_result(http_result result, const char *what) {
	if (result == RESULT_INTERRUPTED) {
		aborted = true;
		return;
	}
	server_error = true;
	switch (result) {
		case RESULT_CONNECT:
			fprintf(stderr, "indigo_files: can't connect to %s:%d (%s)\n", host, port, what);
			break;
		case RESULT_TIMEOUT:
			fprintf(stderr, "indigo_files: %s:%d timed out (%s)\n", host, port, what);
			break;
		case RESULT_PROTOCOL:
			fprintf(stderr, "indigo_files: invalid HTTP response from %s:%d (%s)\n", host, port, what);
			break;
		default:
			fprintf(stderr, "indigo_files: connection to %s:%d lost (%s)\n", host, port, what);
			break;
	}
}

// Calls line_callback for every non-empty line of body, CR LF and LF terminated lines alike.
static void split_lines(char *body, void (*line_callback)(char *line, int context), int context) {
	for (char *line = body; *line; ) {
		char *end = strchr(line, '\n');
		if (end) {
			*end = 0;
		}
		size_t length = strlen(line);
		if (length && line[length - 1] == '\r') {
			line[--length] = 0;
		}
		if (length) {
			line_callback(line, context);
		}
		if (end == NULL) {
			break;
		}
		line = end + 1;
	}
}

static void add_prefix(char *line, int context) {
	prefixes = indigo_safe_realloc(prefixes, sizeof(char *) * (prefix_count + 1));
	prefixes[prefix_count++] = indigo_safe_malloc_copy(strlen(line) + 1, line);
}

static void add_record(char *line, int prefix) {
	char copy[LINE_SIZE];
	snprintf(copy, sizeof(copy), "%s", line);
	char *fields[3] = { line, NULL, NULL };
	int count = 1;
	for (char *p = line; *p && count <= 3; p++) {
		if (*p == '\t') {
			if (count == 3) {
				count++;
				break;
			}
			*p = 0;
			fields[count++] = p + 1;
		}
	}
	size_t digits = count == 3 ? strlen(fields[1]) : 0;
	if (count != 3 || *fields[0] == 0 || digits == 0 || digits > 18 || strspn(fields[1], "0123456789") != digits || strlen(fields[2]) != 32 || strspn(fields[2], "0123456789abcdefABCDEF") != 32) {
		INDIGO_LOG(indigo_log("indigo_files: invalid listing line of '%s' ignored: %s", prefixes[prefix], copy));
		return;
	}
	if (record_count == record_capacity) {
		record_capacity = record_capacity ? 2 * record_capacity : 64;
		records = indigo_safe_realloc(records, sizeof(files_record) * record_capacity);
	}
	files_record *record = records + record_count++;
	memset(record, 0, sizeof(*record));
	record->prefix = prefix;
	record->path = indigo_safe_malloc_copy(strlen(fields[0]) + 1, fields[0]);
	record->size = strtoll(fields[1], NULL, 10);
	for (int i = 0; i < 32; i++) {
		record->md5[i] = (char)tolower((unsigned char)fields[2][i]);
	}
	record->md5[32] = 0;
}

// GET of a listing; true with the body, false after reporting a server error. A 404 gives an empty body when allowed.
static bool fetch_listing(const char *target, const char *what, bool allow_missing, char **body) {
	http_response response;
	http_result result = http_send_request("GET", target, &response);
	*body = NULL;
	if (result != RESULT_OK) {
		report_server_result(result, what);
		return false;
	}
	if (response.status == 404 && allow_missing) {
		http_discard_body(&response);
		return true;
	}
	if (response.status != 200) {
		http_discard_body(&response);
		fprintf(stderr, "indigo_files: %s:%d answered HTTP %d (%s)\n", host, port, response.status, what);
		server_error = true;
		return false;
	}
	result = http_read_body(&response, body);
	if (result != RESULT_OK) {
		report_server_result(result, what);
		return false;
	}
	return true;
}

static bool fetch_prefixes(void) {
	char *body = NULL;
	if (!fetch_listing("/files", "prefix listing", false, &body)) {
		return false;
	}
	split_lines(body, add_prefix, 0);
	free(body);
	return true;
}

static bool fetch_records(int prefix) {
	char target[LINE_SIZE + 16], what[PATH_MAX + 32];
	snprintf(what, sizeof(what), "listing of '%s'", prefixes[prefix]);
	if (!build_target("GET", prefix, NULL, target, sizeof(target))) {
		fprintf(stderr, "indigo_files: prefix '%s' too long for the server's request line\n", prefixes[prefix]);
		server_error = true;
		return false;
	}
	char *body = NULL;
	if (!fetch_listing(target, what, true, &body)) {
		return false;
	}
	if (body == NULL) {
		fprintf(stderr, "indigo_files: warning: prefix '%s' disappeared from the server\n", prefixes[prefix]);
		return true;
	}
	split_lines(body, add_record, prefix);
	free(body);
	return true;
}

// ---------------------------------------------------------------------------- local index

// .part files are the tool's own temporary files; hidden files are skipped like hidden folders.
static bool index_filter(const char *name) {
	size_t length = strlen(name);
	if (*name == '.') {
		return false;
	}
	return length < 5 || strcmp(name + length - 5, ".part");
}

static int compare_sizes(const void *a, const void *b) {
	long long x = *(const long long *)a, y = *(const long long *)b;
	return x < y ? -1 : x > y;
}

static int compare_local(long long size, const char *md5, int order, const local_file *file) {
	if (size != file->size) {
		return size < file->size ? -1 : 1;
	}
	int result = strcmp(md5, file->md5);
	if (result) {
		return result;
	}
	return order < file->order ? -1 : order > file->order;
}

static int compare_local_files(const void *a, const void *b) {
	const local_file *x = a;
	return compare_local(x->size, x->md5, x->order, (const local_file *)b);
}

// First index position not below (size, md5, order); the index is sorted by size, md5 and scan order.
static int index_lower_bound(long long size, const char *md5, int order) {
	int low = 0, high = local_count;
	while (low < high) {
		int middle = (low + high) / 2;
		if (compare_local(size, md5, order, local_files + middle) > 0) {
			low = middle + 1;
		} else {
			high = middle;
		}
	}
	return low;
}

// First local copy of the record in scan order, or -1; count receives the number of copies.
static int index_lookup(files_record *record, int *count) {
	int first = index_lower_bound(record->size, record->md5, INT_MIN);
	int last = first;
	while (last < local_count && local_files[last].size == record->size && !strcmp(local_files[last].md5, record->md5)) {
		last++;
	}
	if (count != NULL) {
		*count = last - first;
	}
	return last > first ? first : -1;
}

static void index_add(const char *path, long long size, const char *md5) {
	if (local_count == local_capacity) {
		local_capacity = local_capacity ? 2 * local_capacity : 64;
		local_files = indigo_safe_realloc(local_files, sizeof(local_file) * local_capacity);
	}
	int order = local_order++;
	int position = index_lower_bound(size, md5, order);
	memmove(local_files + position + 1, local_files + position, sizeof(local_file) * (local_count - position));
	local_file *file = local_files + position;
	file->path = indigo_safe_malloc_copy(strlen(path) + 1, (void *)path);
	file->size = size;
	strcpy(file->md5, md5);
	file->order = order;
	local_count++;
}

static void index_remove(int position) {
	free(local_files[position].path);
	memmove(local_files + position, local_files + position + 1, sizeof(local_file) * (local_count - position - 1));
	local_count--;
}

// dir + native separator + relative path with native separators
static void local_path(const char *relative, char *path, size_t capacity) {
	size_t length = strlen(local_dir);
	bool separator = length && (local_dir[length - 1] == '/' || local_dir[length - 1] == INDIGO_PATH_SEPATATOR);
	char native[2] = { INDIGO_PATH_SEPATATOR, 0 };
	snprintf(path, capacity, "%s%s%s", local_dir, separator ? "" : native, relative);
	to_native(path + length);
}

// MD5 of the first INDIGO_FILES_MD5_LEN bytes and the size, computed by the function the server uses.
static bool file_fingerprint(const char *path, char md5[33], long long *size) {
	return indigo_md5_path_partial(md5, path, INDIGO_FILES_MD5_LEN, size);
}

static bool size_selected(long long size) {
	return bsearch(&size, selected_sizes, selected_size_count, sizeof(long long), compare_sizes) != NULL;
}

// Scans dir and fingerprints the files whose size equals the size of a selected record.
static bool index_build(void) {
	selected_sizes = indigo_safe_malloc(sizeof(long long) * (record_count + 1));
	for (int i = 0; i < record_count; i++) {
		if (records[i].selected) {
			selected_sizes[selected_size_count++] = records[i].size;
		}
	}
	qsort(selected_sizes, selected_size_count, sizeof(long long), compare_sizes);
	int type = local_stat(local_dir, NULL);
	if (type < 0 && (command == COMMAND_GET || command == COMMAND_MOVE)) {
		if (dry_run) {
			return true;
		}
		if (!indigo_uni_mkdir(local_dir)) {
			fprintf(stderr, "indigo_files: can't create folder '%s'\n", local_dir);
			return false;
		}
		return true;
	}
	if (type != 2) {
		fprintf(stderr, "indigo_files: '%s' is not a folder\n", local_dir);
		return false;
	}
	if (selected_size_count == 0) {
		return true;
	}
	char **names = NULL;
	int count = indigo_uni_scandir_tree(local_dir, &names, index_filter, 64, INT_MAX);
	if (count < 0) {
		fprintf(stderr, "indigo_files: can't scan folder '%s'\n", local_dir);
		return false;
	}
	local_capacity = count + 16;
	local_files = indigo_safe_malloc(sizeof(local_file) * local_capacity);
	for (int i = 0; i < count; i++) {
		char path[PATH_MAX + NAME_MAX], md5[33];
		long long size = 0, hashed_size = -1;
		local_path(names[i], path, sizeof(path));
		if (!interrupted && local_stat(path, &size) == 1 && size_selected(size)) {
			if (!file_fingerprint(path, md5, &hashed_size)) {
				INDIGO_LOG(indigo_log("indigo_files: can't read '%s', not indexed", path));
			} else if (hashed_size == size) {
				local_file *file = local_files + local_count++;
				file->path = names[i];
				names[i] = NULL;
				file->size = size;
				strcpy(file->md5, md5);
				file->order = local_order++;
			}
		}
		indigo_safe_free(names[i]);
	}
	indigo_safe_free(names);
	qsort(local_files, local_count, sizeof(local_file), compare_local_files);
	return true;
}

// Linux file systems are case-sensitive, the default ones of macOS and Windows are not.
#if defined(INDIGO_LINUX)
#define path_compare strcmp
#else
#define path_compare strcasecmp
#endif

static int compare_server_paths(const void *a, const void *b) {
	return path_compare(((const server_file *)a)->path, ((const server_file *)b)->path);
}

#if !defined(INDIGO_WINDOWS)
static int compare_server_identities(const void *a, const void *b) {
	const server_file *x = a, *y = b;
	if (x->device != y->device) {
		return x->device < y->device ? -1 : 1;
	}
	return x->inode < y->inode ? -1 : x->inode > y->inode;
}
#endif

// A local file that is itself one of the server's registered files never counts as a copy of it.
static void index_drop_server_files(void) {
	if (local_count == 0) {
		return;
	}
	server_file *by_path = indigo_safe_malloc(sizeof(server_file) * (record_count + 1));
	int count = 0;
	for (int i = 0; i < record_count; i++) {
		char joined[2 * PATH_MAX], resolved[PATH_MAX];
		join_record(records + i, joined, sizeof(joined));
		to_native(joined);
		if (indigo_uni_realpath(joined, resolved) != NULL) {
			memset(by_path + count, 0, sizeof(server_file));
			by_path[count].path = indigo_safe_malloc_copy(strlen(resolved) + 1, resolved);
#if !defined(INDIGO_WINDOWS)
			struct stat file_stat;
			if (stat(resolved, &file_stat) == 0) {
				by_path[count].device = file_stat.st_dev;
				by_path[count].inode = file_stat.st_ino;
			}
#endif
			count++;
		}
	}
	if (count > 0) {
		qsort(by_path, count, sizeof(server_file), compare_server_paths);
#if !defined(INDIGO_WINDOWS)
		server_file *by_identity = indigo_safe_malloc(sizeof(server_file) * count);
		memcpy(by_identity, by_path, sizeof(server_file) * count);
		qsort(by_identity, count, sizeof(server_file), compare_server_identities);
#endif
		for (int i = 0; i < local_count; ) {
			char path[PATH_MAX + NAME_MAX], resolved[PATH_MAX];
			bool drop = false;
			local_path(local_files[i].path, path, sizeof(path));
			if (indigo_uni_realpath(path, resolved) != NULL) {
				server_file key;
				memset(&key, 0, sizeof(key));
				key.path = resolved;
				drop = bsearch(&key, by_path, count, sizeof(server_file), compare_server_paths) != NULL;
#if !defined(INDIGO_WINDOWS)
				struct stat file_stat;
				if (!drop && stat(resolved, &file_stat) == 0) {
					key.device = file_stat.st_dev;
					key.inode = file_stat.st_ino;
					drop = bsearch(&key, by_identity, count, sizeof(server_file), compare_server_identities) != NULL;
				}
#endif
			}
			if (drop) {
				INDIGO_LOG(indigo_log("indigo_files: '%s' is a file of the server itself, not a copy", path));
				index_remove(i);
			} else {
				i++;
			}
		}
#if !defined(INDIGO_WINDOWS)
		free(by_identity);
#endif
	}
	for (int i = 0; i < count; i++) {
		free(by_path[i].path);
	}
	free(by_path);
}

// Reads the local copies again right before a deletion; returns the first one still matching or -1.
static int reverify_local(files_record *record) {
	int position;
	while ((position = index_lookup(record, NULL)) >= 0) {
		char path[PATH_MAX + NAME_MAX], md5[33];
		long long size = -1;
		local_path(local_files[position].path, path, sizeof(path));
		if (file_fingerprint(path, md5, &size) && size == record->size && !strcmp(md5, record->md5)) {
			return position;
		}
		INDIGO_LOG(indigo_log("indigo_files: '%s' changed, no longer a copy", path));
		index_remove(position);
	}
	return -1;
}

// ---------------------------------------------------------------------------- output

// Length of the printable character at text; 0 for a control character, invalid UTF-8 or a character the locale
// does not print, as ls decides it. Server paths are UTF-8.
static int printable_length(const char *text) {
	unsigned char c = (unsigned char)*text;
	if (c < 0x80) {
		return c >= 0x20 && c < 0x7F ? 1 : 0;
	}
	int length = utf8_length(text);
	if (length == 1) {
		return 0;
	}
	uint32_t value = utf8_decode(text, length);
	uint32_t minimum = length == 2 ? 0x80 : length == 3 ? 0x800 : 0x10000;
	if (value < minimum || (value >= 0xD800 && value <= 0xDFFF) || value > 0x10FFFF) {
		return 0;
	}
	if (value <= WCHAR_MAX && !iswprint((wint_t)value)) {
		return 0;
	}
	return length;
}

static void quote_append(char **out, const char *text, size_t count) {
	memcpy(*out, text, count);
	*out += count;
}

// A path as GNU ls prints it on a terminal (quoting style shell-escape): as is when nothing needs quoting, in double
// quotes when it contains a single quote and nothing else needing an escape there, otherwise in single quotes with a
// single quote written as '\'' and an unprintable byte as $'\n' or $'\ooo'. With align an unquoted path gets one
// leading space. The result is allocated, the caller frees it.
static char *shell_quote(const char *text, bool align) {
	size_t length = strlen(text);
	bool quote = false, compatible = true, apostrophe = false;
	for (size_t i = 0; i < length;) {
		char c = text[i];
		int step = printable_length(text + i);
		if (step == 0) {
			quote = true;
			compatible = false;
			step = 1;
		} else if (c == '\'') {
			quote = apostrophe = true;
		} else if (c == ' ') {
			quote = true;
		} else if (strchr("!\"$&()*;<=>?[\\^`|", c)) {
			quote = true;
			compatible = false;
		} else if (c == '#' || c == '~') {
			quote = quote || i == 0;
			compatible = compatible && i == 0;
		} else if (c == '{' || c == '}') {
			quote = quote || length == 1;
			compatible = compatible && length == 1;
		}
		i += step;
	}
	// at most 7 bytes per input byte: '$'\ooo for an unprintable byte after a printable one; '\'' and ''x take less;
	// then the outer quotes or the aligning space and the terminating NUL
	char *quoted = indigo_safe_malloc(7 * length + 4), *out = quoted;
	if (!quote) {
		if (align) {
			quote_append(&out, " ", 1);
		}
		quote_append(&out, text, length);
	} else if (apostrophe && compatible) {
		quote_append(&out, "\"", 1);
		quote_append(&out, text, length);
		quote_append(&out, "\"", 1);
	} else {
		bool escaping = false;
		quote_append(&out, "'", 1);
		for (size_t i = 0; i < length;) {
			int step = printable_length(text + i);
			if (step == 0) {
				static const char letters[] = "abtnvfr";
				unsigned char c = (unsigned char)text[i];
				char escape[8];
				if (!escaping) {
					quote_append(&out, "'$'", 3);
					escaping = true;
				}
				if (c >= '\a' && c <= '\r') {
					snprintf(escape, sizeof(escape), "\\%c", letters[c - '\a']);
				} else {
					snprintf(escape, sizeof(escape), "\\%03o", c);
				}
				quote_append(&out, escape, strlen(escape));
				i++;
				continue;
			}
			if (text[i] == '\'') {
				quote_append(&out, "'\\''", 4);
				escaping = false;
			} else {
				if (escaping) {
					quote_append(&out, "''", 2);
					escaping = false;
				}
				quote_append(&out, text + i, step);
			}
			i += step;
		}
		quote_append(&out, "'", 1);
	}
	*out = 0;
	return quoted;
}

// Before the first line: a block is aligned when a path of a line it may print is quoted. A file that is here
// (respectively not here) is predicted to print no line in get (respectively clean); the index only grows in get and
// only shrinks in clean, so an extra space is possible, a missing one is not.
static void prepare_alignment(void) {
	aligned_blocks = indigo_safe_malloc(sizeof(bool) * (prefix_count + 1));
	memset(aligned_blocks, 0, sizeof(bool) * (prefix_count + 1));
	if (!quote_names) {
		return;
	}
	for (int i = 0; i < record_count; i++) {
		files_record *record = records + i;
		if (!record->selected || aligned_blocks[record->prefix]) {
			continue;
		}
		if (command == COMMAND_GET && !again && index_lookup(record, NULL) >= 0) {
			continue;
		}
		if (command == COMMAND_CLEAN && !force && index_lookup(record, NULL) < 0) {
			continue;
		}
		char *quoted = shell_quote(record->path, false);
		aligned_blocks[record->prefix] = strcmp(quoted, record->path) != 0;
		free(quoted);
	}
}

// Ends the block of the current prefix: with more prefixes an indented subtotal line, then a blank line.
static void end_block(void) {
	if (heading_prefix < 0) {
		return;
	}
	if (prefix_count > 1) {
		prefix_tally *tally = tallies + heading_prefix;
		if (command == COMMAND_LIST) {
			char size[32];
			format_size(tally->bytes, size, sizeof(size));
			printf("  %d file%s, %s: %d here, %d new\n", tally->here + tally->new_count, plural(tally->here + tally->new_count), size, tally->here, tally->new_count);
		} else if (command == COMMAND_CLEAN) {
			printf("  %d %s, %d failed", tally->removed, dry_run ? "would be removed" : "removed", tally->failed);
			if (tally->new_left > 0) {
				printf(", %d new left on the server", tally->new_left);
			}
			printf("\n");
		} else {
			printf("  %d %s, %d already here, %d failed", tally->done, dry_run ? "would be downloaded" : "downloaded", tally->here, tally->failed);
			if (command == COMMAND_MOVE) {
				printf(", %d %s from the server", tally->removed, dry_run ? "would be removed" : "removed");
			}
			printf("\n");
		}
	}
	printf("\n");
}

// The header line "host:port prefix", printed before the first file line of each prefix; the previous block ends.
static void print_heading(int prefix) {
	if (heading_prefix != prefix) {
		end_block();
		printf("%s:%d %s\n", host, port, prefixes[prefix]);
		heading_prefix = prefix;
	}
}

// Before the totals: with one prefix its header line is printed also when no file line was; the last block ends.
static void print_totals_heading(void) {
	if (prefix_count == 1 && heading_prefix < 0) {
		print_heading(0);
	}
	end_block();
}

// "  as <local>" when the local copy has another name than the server path, then more; like the target of a link in
// ls -l, the local path is quoted on a terminal but never gets an aligning space. The result is allocated, the caller
// frees it.
static char *local_suffix(files_record *record, const char *local, const char *more) {
	if (local == NULL || !strcmp(local, record->path)) {
		return indigo_safe_malloc_copy(strlen(more) + 1, (void *)more);
	}
	char *quoted = quote_names ? shell_quote(local, false) : NULL;
	const char *path = quoted ? quoted : local;
	size_t size = strlen(path) + strlen(more) + 8;
	char *text = indigo_safe_malloc(size);
	snprintf(text, size, "  as %s%s", path, more);
	free(quoted);
	return text;
}

// One result line: "<action> <size>  <path><tail>", or the TSV record action, prefix, path, local, detail.
static void print_action(const char *action, const char *tsv_action, files_record *record, const char *local, const char *detail, const char *tail) {
	if (tsv) {
		char escaped[4 * PATH_MAX];
		tsv_escape(local ? local : "", escaped, sizeof(escaped));
		printf("%s\t%s\t%s\t%s\t%s\n", tsv_action, prefixes[record->prefix], record->path, escaped, detail ? detail : "");
	} else {
		char size[32], *quoted = quote_names ? shell_quote(record->path, aligned_blocks[record->prefix]) : NULL;
		format_size(record->size, size, sizeof(size));
		print_heading(record->prefix);
		printf("  %-*s %7s  %s%s\n", dry_run ? 12 : 7, action, size, quoted ? quoted : record->path, tail ? tail : "");
		free(quoted);
	}
	fflush(stdout);
}

static void print_record(files_record *record, int match, int matches) {
	if (tsv) {
		char escaped[4 * PATH_MAX];
		tsv_escape(match >= 0 ? local_files[match].path : "", escaped, sizeof(escaped));
		printf("%s\t%s\t%s\t%lld\t%s\t%s\t%d\n", match >= 0 ? "here" : "new", prefixes[record->prefix], record->path, record->size, record->md5, escaped, matches);
		return;
	}
	char more[32] = "";
	if (matches > 1) {
		snprintf(more, sizeof(more), " (+%d)", matches - 1);
	}
	char *tail = local_suffix(record, match >= 0 ? local_files[match].path : NULL, more);
	print_action(match >= 0 ? "here" : "new", NULL, record, NULL, NULL, tail);
	free(tail);
}

static void print_summary(void) {
	if (tsv) {
		return;
	}
	char done[32], removed[32], left[64] = "";
	print_totals_heading();
	format_size(bytes_done, done, sizeof(done));
	format_size(bytes_removed, removed, sizeof(removed));
	if (command == COMMAND_CLEAN) {
		if (count_new_left > 0) {
			snprintf(left, sizeof(left), ", %d new left on the server", count_new_left);
		}
		printf("%d %s (%s), %d failed%s\n", count_removed, dry_run ? "would be removed" : "removed", removed, count_failed, left);
		return;
	}
	printf("%d %s (%s), %d already here, %d failed", count_done, dry_run ? "would be downloaded" : "downloaded", done, count_here, count_failed);
	if (command == COMMAND_MOVE) {
		printf(", %d %s from the server", count_removed, dry_run ? "would be removed" : "removed");
	}
	printf("\n");
}

// Prints the got line a move deferred, when the removal did not turn it into a moved line.
static void flush_got(files_record *record) {
	if (got_pending) {
		got_pending = false;
		print_action("got", "got", record, NULL, NULL, got_tail);
		free(got_tail);
		got_tail = NULL;
	}
}

static void record_failed(files_record *record, const char *detail, const char *reason) {
	char tail[256];
	flush_got(record);
	snprintf(tail, sizeof(tail), ": %s", reason);
	print_action("fail", "fail", record, NULL, detail, tail);
	count_failed++;
	tallies[record->prefix].failed++;
	any_failure = true;
}

// Human text of a failed GET or DELETE status.
static void status_reason(int status, bool delete, char *reason, size_t capacity) {
	switch (status) {
		case 404:
			snprintf(reason, capacity, "not on the server any more");
			break;
		case 403:
			snprintf(reason, capacity, delete ? "forbidden (permission, or the file resolves outside its prefix)" : "forbidden (the file resolves outside its prefix)");
			break;
		case 500:
			snprintf(reason, capacity, "server error");
			break;
		case 400:
		case 405:
		case 501:
			snprintf(reason, capacity, "rejected request (HTTP %d)", status);
			break;
		default:
			snprintf(reason, capacity, "HTTP %d", status);
			break;
	}
}

// ---------------------------------------------------------------------------- removal

// DELETE of one record; returns false when processing must stop (server error or interrupt).
static bool delete_record(files_record *record) {
	char target[LINE_SIZE + 16], detail[32], reason[128];
	if (!build_target("DELETE", 0, record, target, sizeof(target))) {
		record_failed(record, "too-long", "name too long for the server's request line");
		return true;
	}
	http_response response;
	http_result result = http_send_request("DELETE", target, &response);
	if (result == RESULT_TIMEOUT) {
		record_failed(record, "timeout", "timeout");
		return true;
	}
	// the server may have deleted the file before the connection broke; the DELETE is not repeated, the next run
	// reports such a record as gone
	if (result == RESULT_LOST) {
		record_failed(record, "connection-lost", "connection lost");
		return true;
	}
	if (result != RESULT_OK) {
		flush_got(record);
		report_server_result(result, "removal");
		return false;
	}
	http_discard_body(&response);
	snprintf(detail, sizeof(detail), "%d", response.status);
	if (response.status == 204 || response.status == 404) {
		if (got_pending) {
			got_pending = false;
			print_action("moved", NULL, record, NULL, NULL, got_tail);
			free(got_tail);
			got_tail = NULL;
		} else {
			print_action(response.status == 204 ? "removed" : "gone", response.status == 204 ? "removed" : "gone", record, NULL, detail, response.status == 204 ? NULL : " (was already removed from the server)");
		}
		count_removed++;
		tallies[record->prefix].removed++;
		bytes_removed += record->size;
	} else {
		status_reason(response.status, true, reason, sizeof(reason));
		record_failed(record, detail, reason);
	}
	return true;
}

// Removes the server file of a record after its local copy is verified again; returns false when processing must stop.
static bool delete_verified(files_record *record) {
	if (interrupted) {
		aborted = true;
		return false;
	}
	if (reverify_local(record) < 0) {
		record_failed(record, "not-here", "no verified local copy any more, not removed");
		return true;
	}
	return delete_record(record);
}

// One answer from stdin, blanks around it removed; false at the end of input or on an interrupt.
static bool read_answer(char *answer, size_t capacity) {
	fflush(stderr);
	if (fgets(answer, (int)capacity, stdin) == NULL || interrupted) {
		fprintf(stderr, "\n");
		return false;
	}
	char *start = answer;
	while (*start == ' ' || *start == '\t') {
		start++;
	}
	char *end = start + strlen(start);
	while (end > start && isspace((unsigned char)end[-1])) {
		*--end = 0;
	}
	memmove(answer, start, strlen(start) + 1);
	return true;
}

// y/N (case-insensitive) when every file is here; when files that are not here would be lost, only "yes" typed exactly
// in lower case confirms.
static bool confirm(int count, long long bytes, int lost, long long lost_bytes) {
	char size[32], lost_size[32], answer[64];
	format_size(bytes, size, sizeof(size));
	if (lost == 0) {
		fprintf(stderr, "Remove %d file%s (%s) from %s:%d? Local copies are here. [y/N] ", count, plural(count), size, host, port);
		return read_answer(answer, sizeof(answer)) && (!strcasecmp(answer, "y") || !strcasecmp(answer, "yes"));
	}
	format_size(lost_bytes, lost_size, sizeof(lost_size));
	fprintf(stderr, "Remove %d file%s (%s) from %s:%d? %d of them (%s) are NOT here and will be lost. Type 'yes' to remove them: ", count, plural(count), size, host, port, lost, lost_size);
	return read_answer(answer, sizeof(answer)) && !strcmp(answer, "yes");
}

static void run_clean(void) {
	int count = 0, lost = 0;
	long long bytes = 0, lost_bytes = 0;
	for (int i = 0; i < record_count; i++) {
		files_record *record = records + i;
		if (!record->selected) {
			continue;
		}
		bool here = index_lookup(record, NULL) >= 0;
		if (here || force) {
			count++;
			bytes += record->size;
		}
		if (!here && force) {
			lost++;
			lost_bytes += record->size;
		} else if (!here) {
			count_new_left++;
			tallies[record->prefix].new_left++;
		}
	}
	if (!dry_run && !assume_yes && count > 0 && !confirm(count, bytes, lost, lost_bytes)) {
		fprintf(stderr, "indigo_files: nothing removed\n");
		aborted = true;
		return;
	}
	for (int i = 0; i < record_count; i++) {
		files_record *record = records + i;
		if (!record->selected) {
			continue;
		}
		if (interrupted) {
			aborted = true;
			return;
		}
		int match = index_lookup(record, NULL);
		if (match < 0 && !force) {
			continue;
		}
		if (dry_run) {
			print_action("would remove", "would-remove", record, match >= 0 ? local_files[match].path : NULL, match >= 0 ? "" : "not-here", match >= 0 ? NULL : " (not here, would be lost)");
			count_removed++;
			tallies[record->prefix].removed++;
			bytes_removed += record->size;
		} else if (!(force ? delete_record(record) : delete_verified(record))) {
			return;
		}
	}
}

// ---------------------------------------------------------------------------- download

#if defined(INDIGO_WINDOWS)
static bool reserved_windows_name(const char *component, size_t length) {
	static const char *names[] = { "CON", "PRN", "AUX", "NUL" };
	size_t base = 0;
	while (base < length && component[base] != '.') {
		base++;
	}
	for (int i = 0; i < 4; i++) {
		if (base == 3 && !strncasecmp(component, names[i], 3)) {
			return true;
		}
	}
	return base == 4 && (!strncasecmp(component, "COM", 3) || !strncasecmp(component, "LPT", 3)) && component[3] >= '1' && component[3] <= '9';
}
#endif

// The record path comes from the server, a trust boundary: the local name must stay below dir.
static bool local_name_valid(const char *path) {
	if (*path == 0 || *path == '/' || *path == '\\' || (isalpha((unsigned char)path[0]) && path[1] == ':')) {
		return false;
	}
	if (strpbrk(path, "\t\r\n") || strlen(path) + strlen(local_dir) + 32 >= PATH_MAX) {
		return false;
	}
	// .part names are the tool's temporary files
	size_t path_length = strlen(path);
	if (path_length >= 5 && !strcmp(path + path_length - 5, ".part")) {
		return false;
	}
	const char *start = path;
	while (true) {
		const char *end = start;
		while (*end && *end != '/' && *end != '\\') {
			end++;
		}
		size_t length = end - start;
		if (length == 0 || (length == 1 && start[0] == '.') || (length == 2 && start[0] == '.' && start[1] == '.')) {
			return false;
		}
#if defined(INDIGO_WINDOWS)
		for (const char *p = start; p < end; p++) {
			if ((unsigned char)*p < 32 || strchr(":*?\"<>|", *p)) {
				return false;
			}
		}
		if (end[-1] == '.' || end[-1] == ' ' || reserved_windows_name(start, length)) {
			return false;
		}
#endif
		if (*end == 0) {
			return true;
		}
		start = end + 1;
	}
}

// target, or target with _N inserted before the last extension of its base name, that does not exist yet.
static bool free_name(const char *target, char *name, size_t capacity) {
	if (!local_exists(target)) {
		snprintf(name, capacity, "%s", target);
		return true;
	}
	const char *base = strrchr(target, INDIGO_PATH_SEPATATOR);
	base = base ? base + 1 : target;
	const char *dot = strrchr(base, '.');
	if (dot == NULL || dot == base) {
		dot = base + strlen(base);
	}
	for (int n = 1; n <= MAX_FREE_NAME; n++) {
		snprintf(name, capacity, "%.*s_%d%s", (int)(dot - target), target, n, dot);
		if (!local_exists(name)) {
			return true;
		}
	}
	return false;
}

// name relative to dir, with '/' separators
static void relative_name(const char *name, char *relative, size_t capacity) {
	const char *start = name + strlen(local_dir);
	if (*start == INDIGO_PATH_SEPATATOR || *start == '/') {
		start++;
	}
	snprintf(relative, capacity, "%s", start);
	to_slash(relative);
}

static bool make_parent(const char *name) {
	char parent[PATH_MAX + NAME_MAX];
	snprintf(parent, sizeof(parent), "%s", name);
	char *separator = strrchr(parent, INDIGO_PATH_SEPATATOR);
	if (separator == NULL || separator == parent) {
		return true;
	}
	*separator = 0;
	return local_stat(parent, NULL) == 2 || indigo_uni_mkdir(parent);
}

// Status, Content-Length and ETag of a file GET; true when the body is to be streamed.
static bool download_accepted(files_record *record, http_response *response) {
	if (response->status != 200) {
		char detail[32], reason[128];
		http_discard_body(response);
		snprintf(detail, sizeof(detail), "%d", response->status);
		status_reason(response->status, false, reason, sizeof(reason));
		record_failed(record, detail, reason);
		return false;
	}
	if (response->length != record->size) {
		http_close();
		record_failed(record, "changed-size", "changed on the server (size)");
		return false;
	}
	if (*response->etag) {
		char *value = response->etag;
		size_t length = strlen(value);
		if (length >= 2 && value[0] == '"' && value[length - 1] == '"') {
			value[length - 1] = 0;
			value++;
		}
		if (strcasecmp(value, record->md5)) {
			http_close();
			record_failed(record, "changed-md5", "changed on the server (md5)");
			return false;
		}
	}
	return true;
}

// Streams the body into part in chunks, keeping the first INDIGO_FILES_MD5_LEN bytes; returns 0 or a negative
// http_result, or 1 for a local write error.
static int stream_body(http_response *response, indigo_uni_handle *file, char *head, long *head_length) {
	char *buffer = indigo_safe_malloc(BODY_CHUNK);
	long long received = 0;
	int failure = 0;
	*head_length = 0;
	while (received < response->length) {
		long long remaining = response->length - received;
		long count = http_read_chunk(buffer, remaining < BODY_CHUNK ? (long)remaining : BODY_CHUNK);
		if (count < 0) {
			failure = (int)count;
			break;
		}
		if (*head_length < INDIGO_FILES_MD5_LEN) {
			long copy = count < INDIGO_FILES_MD5_LEN - *head_length ? count : INDIGO_FILES_MD5_LEN - *head_length;
			memcpy(head + *head_length, buffer, copy);
			*head_length += copy;
		}
		if (indigo_uni_write(file, buffer, count) != count) {
			failure = 1;
			break;
		}
		received += count;
	}
	free(buffer);
	return failure;
}

// Downloads one record to dir/<path> or a free name; *downloaded tells whether a verified copy now exists (in a dry
// run, whether it would be downloaded).
// Returns false when processing must stop.
static bool download_record(files_record *record, bool *downloaded) {
	char target[PATH_MAX + NAME_MAX], name[PATH_MAX + NAME_MAX], url[LINE_SIZE + 16], relative[PATH_MAX + NAME_MAX];
	*downloaded = false;
	if (!local_name_valid(record->path)) {
		record_failed(record, "unsafe-name", "unsafe local name");
		return true;
	}
	if (!build_target("GET", 0, record, url, sizeof(url))) {
		record_failed(record, "too-long", "name too long for the server's request line");
		return true;
	}
	local_path(record->path, target, sizeof(target));
	if (!free_name(target, name, sizeof(name))) {
		record_failed(record, "no-free-name", "no free local name");
		return true;
	}
	bool taken = strcmp(target, name) != 0;
	relative_name(name, relative, sizeof(relative));
	if (dry_run) {
		char *human = local_suffix(record, relative, "");
		print_action(command == COMMAND_MOVE ? "would move" : "would get", "would-get", record, relative, taken ? "name-taken" : "", human);
		free(human);
		count_done++;
		tallies[record->prefix].done++;
		bytes_done += record->size;
		*downloaded = true;
		return true;
	}
	if (!make_parent(name)) {
		record_failed(record, "local-error", "can't create the local folder");
		return true;
	}
	http_response response;
	http_result result = http_send_request("GET", url, &response);
	if (result == RESULT_TIMEOUT) {
		record_failed(record, "timeout", "timeout");
		return true;
	}
	if (result == RESULT_LOST) {
		record_failed(record, "connection-lost", "connection lost");
		return true;
	}
	if (result != RESULT_OK) {
		report_server_result(result, "download");
		return false;
	}
	if (!download_accepted(record, &response)) {
		return true;
	}
	char part[PATH_MAX + NAME_MAX + 8];
	snprintf(part, sizeof(part), "%s.part", name);
	// a leftover .part entry is removed first, so a symbolic link of that name is never followed; the create below
	// can't be exclusive with the indigo_uni_io API, a writer creating the name in between is the remaining race
	if (local_exists(part)) {
		indigo_uni_remove(part);
	}
	indigo_uni_handle *file = indigo_uni_create_file(part, -INDIGO_LOG_TRACE);
	if (file == NULL) {
		http_close();
		record_failed(record, "local-error", "can't create the local file");
		return true;
	}
	char head[INDIGO_FILES_MD5_LEN];
	long head_length = 0;
	int failure = stream_body(&response, file, head, &head_length);
	if (failure) {
		indigo_uni_close(&file);
		indigo_uni_remove(part);
		http_close();
		if (failure == -RESULT_INTERRUPTED) {
			aborted = true;
			return false;
		}
		if (failure == 1) {
			record_failed(record, "local-error", "can't write the local file");
		} else if (failure == -RESULT_TIMEOUT) {
			record_failed(record, "timeout", "timeout");
		} else {
			record_failed(record, "connection-lost", "connection lost");
		}
		return true;
	}
	http_finish(&response);
	char md5[33];
	indigo_md5(md5, head, head_length);
	bool synced = indigo_uni_sync_file(file);
	indigo_uni_close(&file);
	if (response.length != record->size) {
		indigo_uni_remove(part);
		record_failed(record, "verification-size", "verification (size)");
		return true;
	}
	if (strcmp(md5, record->md5)) {
		indigo_uni_remove(part);
		record_failed(record, "verification-md5", "verification (md5)");
		return true;
	}
	if (!synced) {
		indigo_uni_remove(part);
		record_failed(record, "local-error", "can't write the local file");
		return true;
	}
	if (local_exists(name)) {
		if (!free_name(target, name, sizeof(name))) {
			indigo_uni_remove(part);
			record_failed(record, "no-free-name", "no free local name");
			return true;
		}
		taken = strcmp(target, name) != 0;
		relative_name(name, relative, sizeof(relative));
	}
	if (!indigo_uni_replace_file(part, name)) {
		indigo_uni_remove(part);
		record_failed(record, "local-error", "can't rename the local file");
		return true;
	}
	index_add(relative, record->size, record->md5);
	if (command == COMMAND_MOVE && !tsv) {
		free(got_tail);
		got_tail = local_suffix(record, relative, "");
		got_pending = true;
	} else {
		char *human = local_suffix(record, relative, "");
		print_action("got", "got", record, relative, taken ? "name-taken" : "200", human);
		free(human);
	}
	count_done++;
	tallies[record->prefix].done++;
	bytes_done += record->size;
	*downloaded = true;
	return true;
}

// get, and for move the removal of every file that is here afterwards; a new file whose download failed stays.
static void run_get(void) {
	bool move = command == COMMAND_MOVE;
	for (int i = 0; i < record_count; i++) {
		files_record *record = records + i;
		if (!record->selected) {
			continue;
		}
		if (interrupted) {
			aborted = true;
			return;
		}
		bool here = index_lookup(record, NULL) >= 0, fetched = false;
		if (here && !again) {
			count_here++;
			tallies[record->prefix].here++;
		} else {
			bool downloaded = false;
			if (!download_record(record, &downloaded)) {
				return;
			}
			here = fetched = downloaded;
		}
		if (move && here) {
			if (dry_run) {
				// in human output the would move line of a new file stands for its removal too
				if (tsv || !fetched) {
					print_action("would remove", "would-remove", record, NULL, "", NULL);
				}
				count_removed++;
				tallies[record->prefix].removed++;
				bytes_removed += record->size;
			} else {
				bool go_on = delete_verified(record);
				flush_got(record);
				if (!go_on) {
					return;
				}
			}
		}
	}
}

static void run_list(void) {
	int here_count = 0, new_count = 0;
	long long here_bytes = 0, new_bytes = 0;
	for (int i = 0; i < record_count; i++) {
		files_record *record = records + i;
		if (!record->selected) {
			continue;
		}
		int matches = 0;
		int match = index_lookup(record, &matches);
		if (match >= 0) {
			here_count++;
			here_bytes += record->size;
			tallies[record->prefix].here++;
		} else {
			new_count++;
			new_bytes += record->size;
			tallies[record->prefix].new_count++;
		}
		tallies[record->prefix].bytes += record->size;
		print_record(record, match, matches);
	}
	if (!tsv) {
		char total_size[32], here_size[32], new_size[32];
		print_totals_heading();
		format_size(here_bytes + new_bytes, total_size, sizeof(total_size));
		format_size(here_bytes, here_size, sizeof(here_size));
		format_size(new_bytes, new_size, sizeof(new_size));
		printf("%d file%s, %s: %d here (%s), %d new (%s)\n", here_count + new_count, plural(here_count + new_count), total_size, here_count, here_size, new_count, new_size);
	}
}

// ---------------------------------------------------------------------------- main

// A pattern without a match is noted; when it names a local file or folder, the shell probably expanded it.
static void report_unused_patterns(void) {
	for (int i = 0; i < pattern_count; i++) {
		if (!pattern_used[i]) {
			char path[PATH_MAX + NAME_MAX];
			local_path(patterns[i], path, sizeof(path));
			fprintf(stderr, "indigo_files: no server path matches '%s'\n", patterns[i]);
			if (*patterns[i] && (local_exists(patterns[i]) || local_exists(path))) {
				fprintf(stderr, "indigo_files: '%s' is a local name, the pattern was probably expanded by the shell; quote it, e.g. '*M32*'\n", patterns[i]);
			}
		}
	}
}

// Precedence: aborted, then server error, then failed or refused files.
static int exit_code(void) {
	if (aborted || interrupted) {
		return EXIT_ABORTED;
	}
	if (server_error) {
		return EXIT_SERVER;
	}
	return any_failure ? EXIT_FAILED : EXIT_DONE;
}

static int run(void) {
	if (!fetch_prefixes()) {
		return exit_code();
	}
	for (int p = 0; p < prefix_count; p++) {
		if (!fetch_records(p)) {
			return exit_code();
		}
	}
	tallies = indigo_safe_malloc(sizeof(prefix_tally) * (prefix_count + 1));
	for (int i = 0; i < record_count; i++) {
		records[i].selected = record_selected(records + i);
	}
	report_unused_patterns();
	if (!index_build()) {
		return interrupted ? EXIT_ABORTED : EXIT_USAGE;
	}
	if (interrupted) {
		return EXIT_ABORTED;
	}
	index_drop_server_files();
	prepare_alignment();
	if (command == COMMAND_LIST) {
		run_list();
	} else if (command == COMMAND_CLEAN) {
		run_clean();
		print_summary();
	} else {
		run_get();
		print_summary();
	}
	return exit_code();
}

int main(int argc, const char *argv[]) {
	indigo_main_argc = argc;
	indigo_main_argv = argv;
	int result = parse_arguments(argc, argv);
	if (result >= 0) {
		return result;
	}
	// like ls, quoted only on a terminal; the locale decides which characters are printable
#if defined(INDIGO_WINDOWS)
	quote_names = !tsv && _isatty(_fileno(stdout));
#else
	quote_names = !tsv && isatty(fileno(stdout));
#endif
	if (quote_names) {
		setlocale(LC_CTYPE, "");
	}
	indigo_start();
#if defined(INDIGO_WINDOWS)
	signal(SIGINT, signal_handler);
#else
	// without SA_RESTART, so an interrupt also ends a pending confirmation prompt
	struct sigaction action;
	memset(&action, 0, sizeof(action));
	action.sa_handler = signal_handler;
	sigemptyset(&action.sa_mask);
	sigaction(SIGINT, &action, NULL);
	sigaction(SIGTERM, &action, NULL);
	signal(SIGPIPE, SIG_IGN);
#endif
	result = run();
	http_close();
	indigo_stop();
	return result;
}
