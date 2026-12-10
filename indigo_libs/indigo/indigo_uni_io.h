// Copyright (c) 2025-2026 CloudMakers, s. r. o.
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
// Server callback context refactored by OpenAI Codex (2026).

// version history
// 2.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO Unified I/O
 \file indigo_uni_io.h
 */

#ifndef indigo_uni_io_h
#define indigo_uni_io_h

#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>

#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
#include <sys/socket.h>
#define INDIGO_PATH_SEPATATOR	'/'
#define indigo_timezone timezone
#elif defined(INDIGO_WINDOWS)
#include <winsock2.h>
#if _MSC_VER
#define stat _stat
#define PATH_MAX (_MAX_DRIVE + _MAX_DIR + _MAX_FNAME + _MAX_EXT + 1)
#endif
#define INDIGO_PATH_SEPATATOR	'\\'
#define NAME_MAX (_MAX_FNAME + _MAX_EXT + 1)
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#define strtok_r strtok_s
#define strdup _strdup
#define tzset _tzset
#define indigo_timezone _timezone
#endif

#if defined(INDIGO_WINDOWS)
#define INDIGO_THREAD_LOCAL __declspec(thread)
#else
#define INDIGO_THREAD_LOCAL __thread
#endif

#if defined(INDIGO_WINDOWS)
#if defined(INDIGO_WINDOWS_DLL)
#define INDIGO_EXTERN __declspec(dllexport)
#else
#define INDIGO_EXTERN __declspec(dllimport)
#endif
#else
#define INDIGO_EXTERN extern
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define BINARY_LOG	0x1000

typedef enum {
	INDIGO_FILE_HANDLE = 0,
	INDIGO_COM_HANDLE = 1,
	INDIGO_TCP_HANDLE = 2,
	INDIGO_UDP_HANDLE = 3,
#if !defined(INDIGO_CLIENT)
	INDIGO_HID_HANDLE = 4
#endif
} indigo_uni_handle_type;

typedef struct {
	int index;
	indigo_uni_handle_type type;
	union {
		int fd;
#if defined(INDIGO_WINDOWS)
		SOCKET sock;
#if !defined(INDIGO_CLIENT)
		HANDLE com;
#endif
#endif
#if !defined(INDIGO_CLIENT)
		void *hid_device;
#endif
	};
	int log_level;
	int last_error;
	char name[256];
} indigo_uni_handle;

typedef struct {
	indigo_uni_handle *handle;
	void *data;
} indigo_uni_worker_data;

INDIGO_EXTERN indigo_uni_handle *indigo_stdin_handle;
INDIGO_EXTERN indigo_uni_handle *indigo_stdout_handle;
INDIGO_EXTERN indigo_uni_handle *indigo_stderr_handle;

#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
INDIGO_EXTERN indigo_uni_handle *indigo_uni_create_file_handle(int fd, int log_level);
#endif

#if defined(INDIGO_WINDOWS)
INDIGO_EXTERN char *indigo_last_wsa_error();
INDIGO_EXTERN char *indigo_last_windows_error();
INDIGO_EXTERN const char *indigo_wchar_to_char(const wchar_t *string);
INDIGO_EXTERN const wchar_t *indigo_char_to_wchar(const char *string);
#define INDIGO_WCHAR_TO_CHAR(string) indigo_wchar_to_char(string)
#define INDIGO_CHAR_TO_WCHAR(string) indigo_char_to_wchar(string)
#define INDIGO_SNPRINTFW(buf, len, fmt, ...) swprintf(buf, len, L##fmt, __VA_ARGS__)
#define INDIGO_STRCPYW(dest, src) wcscpy(dest, src)
#else
#define INDIGO_WCHAR_TO_CHAR(string) (string)
#define INDIGO_CHAR_TO_WCHAR(string) (string)
#define INDIGO_SNPRINTFW(buf, len, fmt, ...) snprintf(buf, len, fmt, __VA_ARGS__)
#define INDIGO_STRCPYW(dest, src) strcpy(dest, src)
#endif

/** Initialize uni I/O
 */

INDIGO_EXTERN void indigo_init_uni_io();

/** Decode last error to string.
 */
INDIGO_EXTERN char *indigo_uni_strerror(indigo_uni_handle *handle);

/** Check if name is URL.
 */
INDIGO_EXTERN bool indigo_uni_is_url(const char *name, const char *prefix);

/** Open existing file.
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_file(const char *path, int log_level);

/** Create new file.
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_create_file(const char *path, int log_level);

/** Open a file for appending, created when it does not exist; every write goes to the end of the file.
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_append_file(const char *path, int log_level);

#if !defined(INDIGO_CLIENT)

/** Open serial connection with configuration string of the form "9600-8N1".
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_serial_with_config(const char *serial, const char *baudconfig, int log_level);

/** Open serial connection with configuration and report a human readable error message.
 * error_message may be NULL; otherwise it receives NULL on success or a pointer to a static, platform specific message on failure.
 * The message must not be freed or modified; native error details remain in the log.
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_serial_with_config2(const char *serial, const char *baudconfig, int log_level, const char **error_message);

/** Open serial connection at speed XXXX-8N1.
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_serial_with_speed(const char *serial, int speed, int log_level);

/** Open serial connection at speed XXXX-8N1 and report a human readable error message.
 * error_message follows the same contract as indigo_uni_open_serial_with_config2().
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_serial_with_speed2(const char *serial, int speed, int log_level, const char **error_message);

/** Open serial connection at speed 9600-8N1.
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_serial(const char *serial, int log_level);

/** Open serial connection at speed 9600-8N1 and report a human readable error message.
 * error_message follows the same contract as indigo_uni_open_serial_with_config2().
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_serial2(const char *serial, int log_level, const char **error_message);


/** sets/clears DTR on serial port
 */

INDIGO_EXTERN int indigo_uni_set_dtr(indigo_uni_handle *handle, bool state);

/** sets/clears RTS on serial port
 */

INDIGO_EXTERN int indigo_uni_set_rts(indigo_uni_handle *handle, bool state);

/** sets/clears CTS on serial port
 */

INDIGO_EXTERN int indigo_uni_set_cts(indigo_uni_handle *handle, bool state);

/** Read CTS: 1 when asserted, 0 when clear, -1 on an invalid/unsupported handle or I/O error.
 *  Does not latch errors on the data handle, so unsupported modem-line probes do not prevent subsequent I/O.
 */

INDIGO_EXTERN int indigo_uni_get_cts(indigo_uni_handle *handle);

#endif

/** Perform passive UDP discovery
 */
INDIGO_EXTERN bool indigo_perform_passive_discovery(int port, int timeout, char *host, int max_host, char *message, int max_message);

/** Perform active UDP discovery
 */
INDIGO_EXTERN bool indigo_perform_active_discovery(const char *host, int port, int timeout, const char *payload, int payload_size, char *responder, int max_responder, char *message, int max_message);

#define INDIGO_UNI_DISCOVERY_MAX_TARGETS	32

/** Callback for indigo_uni_discover(), called for every reply; return false to stop the discovery.
 */
typedef bool (*indigo_uni_discovery_callback)(const char *responder, int responder_port, const char *reply, long length, void *context);

/** Perform UDP discovery with multiple responders. The request is sent to target (IPv4 address) or, when target is NULL,
    to the broadcast address of every broadcast capable IPv4 interface (and 127.255.255.255 and 127.0.0.1 if include_loopback is set,
    so a local responder may answer twice).
    Each of the polls sends the request and collects replies until no reply arrives within timeout (in microseconds).
    Returns the number of replies passed to callback.
 */
INDIGO_EXTERN int indigo_uni_discover(const char *target, int port, const char *payload, long payload_length, int polls, long timeout, bool include_loopback, indigo_uni_discovery_callback callback, void *context);

/** Open client socket.
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_client_socket(const char *host, int port, int type, int log_level);

/** Open client socket, connection attempt is limited by timeout (in microseconds, negative value means no limit).
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_client_socket_with_timeout(const char *host, int port, int type, long timeout, int log_level);

#define indigo_uni_client_tcp_socket(host, port, log_level) indigo_uni_open_client_socket(host, port, SOCK_STREAM, log_level);
#define indigo_uni_client_udp_socket(host, port, log_level) indigo_uni_open_client_socket(host, port, SOCK_DGRAM, log_level);

/** Set read timeout.
 */
INDIGO_EXTERN void indigo_uni_set_socket_read_timeout(indigo_uni_handle *handle, long timeout);

/** Set write timeout.
 */
INDIGO_EXTERN void indigo_uni_set_socket_write_timeout(indigo_uni_handle *handle, long timeout);

/** Set NODELAY option.
 */
INDIGO_EXTERN void indigo_uni_set_socket_nodelay_option(indigo_uni_handle *handle);

#if !defined(INDIGO_CLIENT)

/** Open server socket.
 */
INDIGO_EXTERN void indigo_uni_open_tcp_server_socket(int *port, indigo_uni_handle **server_handle, void (*worker)(indigo_uni_worker_data *), void *data, void (*callback)(int), int log_level);

/** Open server socket; callback(0, callback_data) runs after listen succeeds.
 * Like indigo_uni_open_tcp_server_socket(), blocks until the listener finishes.
 */
INDIGO_EXTERN void indigo_uni_open_tcp_server_socket_with_callback(int *port, indigo_uni_handle **server_handle, void (*worker)(indigo_uni_worker_data *), void *data, void (*callback)(int, void *), void *callback_data, int log_level);

#endif

/** Open TCP or UDP connection depending on the URL prefix tcp:// or udp:// for any other prefix protocol_hint is used.
    If no port is provided in the URL default port is used. protocol_hint will be set to actual protocol used for the connection.
 */
INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_url(const char *url, int default_port, indigo_uni_handle_type protocol_hint, int log_level);

#if !defined(INDIGO_CLIENT)

INDIGO_EXTERN indigo_uni_handle *indigo_uni_open_hid(const int vid, const int pid, int log_level);

#endif

/** Read available data into buffer.
 */
INDIGO_EXTERN long indigo_uni_read_available(indigo_uni_handle *handle, void *buffer, long length);

/** Peek available data into buffer.
 */
INDIGO_EXTERN long indigo_uni_peek_available(indigo_uni_handle *handle, void *buffer, long length);

/** Read data into buffer.
 */
INDIGO_EXTERN long indigo_uni_read(indigo_uni_handle *handle, void *buffer, long length);

/** Discard all pending input
 */

INDIGO_EXTERN long indigo_uni_discard(indigo_uni_handle *handle);

/**
 * wait for data to be available for reading with timeout in microseconds
 */
INDIGO_EXTERN int indigo_uni_wait_for_data(indigo_uni_handle *handle, long timeout);

/** Read up to one of terminator characters optionally ignoring some characters (or NULL) into buffer with optional usecs timeout (or -1).
 */
INDIGO_EXTERN long indigo_uni_read_section(indigo_uni_handle *handle, char *buffer, long length, const char *terminators, const char *ignore, long timeout);

#define indigo_uni_read_line(handle, buffer, length) indigo_uni_read_section(handle, buffer, length, "\n", "\r\n", INDIGO_DELAY(5))

/** Read up to one of terminator characters optionally ignoring some characters (or NULL) into buffer with separate usecs timeouts for the first and next bytes (or -1).
 */
INDIGO_EXTERN long indigo_uni_read_section2(indigo_uni_handle *handle, char *buffer, long length, const char *terminators, const char *ignore, long first_byte_timeout, long next_bytes_timeout);

/** Read formatted.
 */

INDIGO_EXTERN int indigo_uni_scanf_line(indigo_uni_handle *handle, const char *format, ...);

/** Write buffer.
 */
INDIGO_EXTERN long indigo_uni_write(indigo_uni_handle *handle, const char *buffer, long length);

/** Write formatted string.
 */

INDIGO_EXTERN long indigo_uni_printf(indigo_uni_handle *handle, const char *format, ...);

/** Write formatted string.
 */

INDIGO_EXTERN long indigo_uni_vprintf(indigo_uni_handle *handle, const char *format, va_list args);

/** Write formatted line.
 */

INDIGO_EXTERN long indigo_uni_vtprintf(indigo_uni_handle *handle, const char *format, va_list args, char *terminator);

/** Seek.
 */

INDIGO_EXTERN long indigo_uni_seek(indigo_uni_handle *handle, long position, int whence);

/** Lock file.
 */
INDIGO_EXTERN bool indigo_uni_lock_file(indigo_uni_handle *handle);

/** Check if handle is valid.
 */
INDIGO_EXTERN bool indigo_uni_is_valid(indigo_uni_handle *handle);

/** Check if the connection of a serial or network handle is lost: an error left on the handle by a read or write,
 which fails every later one, a device that is gone or a connection reset (see indigo_uni_is_valid()), or a TCP
 connection closed by the peer. A missing or garbled reply is not a loss. Returns false for a NULL or file handle.
 */
INDIGO_EXTERN bool indigo_uni_is_connection_lost(indigo_uni_handle *handle);

/** Kill socket connetion without closing handle.
 */
INDIGO_EXTERN void indigo_uni_kill_socket(indigo_uni_handle *handle);

/** Close handle.
 */
INDIGO_EXTERN void indigo_uni_close(indigo_uni_handle **handle);

/** Synchronize a regular file before publishing its contents.
 */
INDIGO_EXTERN bool indigo_uni_sync_file(indigo_uni_handle *handle);

/** Replace a destination with a completed temporary file on the same filesystem.
 * Failure leaves the existing destination intact.
 */
INDIGO_EXTERN bool indigo_uni_replace_file(const char *temporary_path, const char *destination_path);

/** Home folder (~/)
 */

INDIGO_EXTERN const char* indigo_uni_home_folder(void);

/** INDIGO config folder (~/.indigo)
 */

INDIGO_EXTERN const char *indigo_uni_config_folder(void);

/** Create folder including missing parent folders, the path may end with a separator and may contain repeated separators.
 */
INDIGO_EXTERN bool indigo_uni_mkdir(const char *path);

/** Remove file.
 */
INDIGO_EXTERN bool indigo_uni_remove(const char *path);

/** Remove empty folder.
 */
INDIGO_EXTERN bool indigo_uni_rmdir(const char *path);

/** Check if path is readable.
 */
INDIGO_EXTERN bool indigo_uni_is_readable(const char *path);

/** Check if path is writable.
 */
INDIGO_EXTERN bool indigo_uni_is_writable(const char *path);

/** Check if the folder is writable or can be created later: it exists and is writable, or its nearest existing ancestor is
 a writable folder. Nothing is created.
 */
INDIGO_EXTERN bool indigo_uni_is_creatable(const char *path);

/** Map the whole file read only into memory; returns its address and size, NULL if it can't be mapped. The pages are
 read from the file when they are first touched and belong to the page cache of the system.
 */
INDIGO_EXTERN const void *indigo_uni_map_file(const char *path, size_t *size);

/** Unmap a file mapped by indigo_uni_map_file().
 */
INDIGO_EXTERN void indigo_uni_unmap_file(const void *address, size_t size);

/** Make real path.
 */
INDIGO_EXTERN char* indigo_uni_realpath(const char* path, char* resolved_path);

/** Make base name.
 */
INDIGO_EXTERN char* indigo_uni_basename(const char* path);

/** Get working directory.
 */
INDIGO_EXTERN char *indigo_uni_getcwd();

/** Scan folder for files matching filter.
 */

INDIGO_EXTERN int indigo_uni_scandir(const char* folder, char ***list, bool (*filter)(const char *));

/** Scan the tree under folder for files whose names match filter, at most max_depth folders below folder and at most
 max_count files. The names are paths relative to folder with '/' as separator; the files of a folder come before those of
 its subfolders. Hidden folders (starting with '.') and symbolic links to folders are not entered. Returns the count of
 names in list, or -1 if folder can't be scanned; free each name and the list with indigo_safe_free().
 */

INDIGO_EXTERN int indigo_uni_scandir_tree(const char* folder, char ***list, bool (*filter)(const char *), int max_depth, int max_count);

/** Compress with gzip.
 On return out_size is the size of the complete gzip stream, or 0 when compression failed or the stream does not fit out_size bytes.
 */

INDIGO_EXTERN void indigo_uni_compress(char *name, char *in_buffer, unsigned in_size, unsigned char *out_buffer, unsigned *out_size);

/** Decompress with gzip.
 */

INDIGO_EXTERN void indigo_uni_decompress(char *in_buffer, unsigned in_size, unsigned char *out_buffer, unsigned *out_size);

/** Convert time to components
 */

INDIGO_EXTERN void indigo_gmtime(time_t* seconds, struct tm* tm);

INDIGO_EXTERN time_t indigo_timegm(struct tm* tm);

/** Resolve host name to IP4 or IP6 address
 */

INDIGO_EXTERN bool indigo_resolve_host(char *buffer, int *family);

/** Rename current thread
 */
INDIGO_EXTERN void indigo_rename_thread(char *format, ...);


#ifdef __cplusplus
}
#endif

#endif /* indigo_uni_io_h */
