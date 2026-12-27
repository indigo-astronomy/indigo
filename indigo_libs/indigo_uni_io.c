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
// 3.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO Unified I/O
 \file indigo_uni_io.c
 */

#if defined(INDIGO_LINUX)
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <zlib.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#if defined(INDIGO_LINUX)
#include <unistd.h>
#include <sys/syscall.h>
#endif
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
#include <libgen.h>
#include <dirent.h>
#include <sys/mman.h>
#include <termios.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <ifaddrs.h>
#elif defined(INDIGO_WINDOWS)
#include <io.h>
#include <direct.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#else
#pragma message ("TODO: Unified I/O")
#endif

#if !defined(INDIGO_CLIENT)
#include <hidapi/hidapi.h>
#endif

#include <indigo/indigo_bus.h>
#include <indigo/indigo_uni_io.h>

static int handle_index = 0;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

static int next_handle_index(void) {
	int index;
	pthread_mutex_lock(&mutex);
	index = handle_index++;
	pthread_mutex_unlock(&mutex);
	return index;
}


indigo_uni_handle _indigo_stdin_handle = { .index = 0, .type = INDIGO_FILE_HANDLE, .fd = 0 };
indigo_uni_handle _indigo_stdout_handle = { .index = 0, .type = INDIGO_FILE_HANDLE, .fd = 1 };
indigo_uni_handle _indigo_stderr_handle = { .index = 0, .type = INDIGO_FILE_HANDLE, .fd = 2 };

indigo_uni_handle *indigo_stdin_handle = &_indigo_stdin_handle;
indigo_uni_handle *indigo_stdout_handle = &_indigo_stdout_handle;
indigo_uni_handle *indigo_stderr_handle = &_indigo_stderr_handle;

void indigo_init_uni_io() {
#if !defined(INDIGO_CLIENT)
	hid_init();
#endif
#if defined(INDIGO_WINDOWS)
	WSADATA wsaData;
	if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
		indigo_error("WSAStartup failed: %d", WSAGetLastError());
		exit(0);
	}
#endif
}

#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
indigo_uni_handle *indigo_uni_create_file_handle(int fd, int log_level) {
	indigo_uni_handle *handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
	handle->index = next_handle_index();
	handle->type = INDIGO_FILE_HANDLE;
	handle->fd = fd;
	handle->log_level = log_level;
	indigo_log_on_level(log_level, "%d <- // Wrapped %d", handle->index, fd);
	return handle;
}
#endif

#if !defined(INDIGO_CLIENT)
static int discard_data(indigo_uni_handle *handle) {
	if (handle->type != INDIGO_COM_HANDLE) {
		return -1;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	return tcflush(handle->fd, TCIFLUSH);
#elif defined(INDIGO_WINDOWS)
	return PurgeComm(handle->com, PURGE_RXCLEAR) ? 0 : -1;
#else
#pragma message ("TODO: discard_data()")
#endif
}
#endif

#define MAX_DUMP_SIZE	64

char *dump_data(const char *data, long length) {
	static INDIGO_THREAD_LOCAL char buffer[MAX_DUMP_SIZE * 3 + 4];
	int count = (int)(length < MAX_DUMP_SIZE ? length : MAX_DUMP_SIZE);
	const char *hex = "0123456789ABCDEF";
	for (int i = 0; i < count; i++) {
		buffer[i * 3] = hex[(data[i] >> 4) & 0xF];
		buffer[i * 3 + 1] = hex[data[i] & 0xF];
		buffer[i * 3 + 2] = ' ';
	}
	if (count < length) {
		buffer[count * 3] = buffer[count * 3 + 1] = buffer[count * 3 + 2] = '.';
		buffer[count * 3 + 3] = '\0';
	} else {
		buffer[count * 3] = '\0';
	}
	return buffer;
}

#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
static double monotonic_time(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return now.tv_sec + now.tv_nsec / 1e9;
}
#endif

int indigo_uni_wait_for_data(indigo_uni_handle *handle, long timeout) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	if (handle->type == INDIGO_FILE_HANDLE) {
		return 1;
	} else {
		// A signal interrupts select() with EINTR, which is not an error of the port: the wait goes on for the
		// remaining time. Stored as an error, it would fail every later read and write of the port.
		double deadline = monotonic_time() + timeout / 1e6;
		int result;
		do {
			fd_set readout;
			FD_ZERO(&readout);
			FD_SET(handle->fd, &readout);
			double remaining = deadline - monotonic_time();
			long wait = remaining > 0 ? (long)(remaining * 1e6) : 0;
			struct timeval tv = { .tv_sec = wait / 1000000L, .tv_usec = wait % 1000000L };
			result = select(handle->fd + 1, &readout, NULL, NULL, &tv);
		} while (result < 0 && errno == EINTR);
		switch (result) {
			case -1:
				handle->last_error = errno;
				indigo_error("%d -> // Failed to wait for (%s)", handle->index, indigo_uni_strerror(handle));
				return -1;
			case 0:
				indigo_log_on_level(handle->log_level & 0xFFF, "%d -> // timeout", handle->index);
				return 0;
			default:
				return 1;
		}
	}
#elif defined(INDIGO_WINDOWS)
	if (handle->type == INDIGO_FILE_HANDLE) {
		return 1;
#if !defined(INDIGO_CLIENT)
	} else if (handle->type == INDIGO_COM_HANDLE) {
		ULONGLONG start = GetTickCount64();
		COMSTAT stat;
		DWORD errors;
		timeout = (timeout + 999) / 1000;
		while (GetTickCount64() - start < timeout) {
			// ClearCommError() fails only when the device is gone, its errors and stat are not set then
			if (!ClearCommError(handle->com, &errors, &stat)) {
				handle->last_error = GetLastError();
				indigo_error("%d -> // Failed to wait for (%s)", handle->index, indigo_uni_strerror(handle));
				return -1;
			}
			// a framing, parity, overrun or break error is cleared by ClearCommError(), the data that follows is
			// read as usual, so it is reported but does not fail the wait
			if (errors != 0) {
				indigo_error("%d -> // line error 0x%lx", handle->index, (unsigned long)errors);
			}
			if (stat.cbInQue > 0) {
				return 1;
			}
			if (timeout > 1000) {
				indigo_usleep(10000);
			} else {
				indigo_usleep(1000);
			}
		}
		indigo_log_on_level(handle->log_level & 0xFFF, "%d -> // wait timeout", handle->index);
		return 0;
#endif
	} else if (handle->type == INDIGO_TCP_HANDLE || handle->type == INDIGO_UDP_HANDLE) {
		fd_set readout;
		FD_ZERO(&readout);
		FD_SET(handle->sock, &readout);
		struct timeval tv = { .tv_sec = timeout / 1000000L, .tv_usec = timeout % 1000000L };
		int result = select(0, &readout, NULL, NULL, &tv);
		if (result == 0) {
			return 0;
		} else if (result == SOCKET_ERROR) {
			handle->last_error = WSAGetLastError();
			indigo_error("%d -> // Failed to wait for (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
		return 1;
	}
	return 0;
#else
#pragma message ("TODO: wait_for_com_data()")
#endif
}

static long read_data(indigo_uni_handle *handle, void *buffer, long length) {
	if (handle->last_error != 0) {
		return -1;
	}
	long bytes_read;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
#if !defined(INDIGO_CLIENT)
	if (handle->type == INDIGO_HID_HANDLE) {
		bytes_read = hid_read((hid_device *)handle->hid_device, (unsigned char *)buffer, length);
		if (bytes_read < 0) {
			handle->last_error = EIO;
			indigo_error("%d -> // Failed to read (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
	} else {
#endif
		// a read interrupted by a signal before any data arrived is repeated, see indigo_uni_wait_for_data()
		do {
			bytes_read = read(handle->fd, buffer, length);
		} while (bytes_read < 0 && errno == EINTR);
		if (bytes_read < 0) {
			handle->last_error = errno;
			indigo_error("%d -> // Failed to read (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
#if !defined(INDIGO_CLIENT)
	}
#endif
	return bytes_read;
#elif defined(INDIGO_WINDOWS)
#if !defined(INDIGO_CLIENT)
	if (handle->type == INDIGO_HID_HANDLE) {
		bytes_read = hid_read((hid_device *)handle->hid_device, (unsigned char *)buffer, length);
		if (bytes_read < 0) {
			handle->last_error = EIO;
			indigo_error("%d -> // Failed to read (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
	} else
#endif
	if (handle->type == INDIGO_FILE_HANDLE) {
		bytes_read = _read((int)handle->fd, buffer, length);
		if (bytes_read < 0) {
			handle->last_error = errno;
			indigo_error("%d -> // Failed to read (%s)", handle->index, indigo_uni_strerror(handle));
		} else {
			return bytes_read;
		}
#if !defined(INDIGO_CLIENT)
	} else if (handle->type == INDIGO_COM_HANDLE) {
		bytes_read = 0;
		// GetLastError() is read only after a failed call, a successful one may leave the error of an earlier call
		// behind, and that error stored would fail every later read and write of the port
		if (!ReadFile(handle->com, buffer, length, &bytes_read, NULL)) {
			handle->last_error = GetLastError();
			indigo_error("%d -> // Failed to read (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
		if (bytes_read < length) {
			indigo_error("%d -> // read timeout", handle->index);
			return -1;
		}
		return bytes_read;
#endif
	} else if (handle->type == INDIGO_TCP_HANDLE || handle->type == INDIGO_UDP_HANDLE) {
		bytes_read = recv(handle->sock, buffer, length, 0);
		if (bytes_read < 0) {
			handle->last_error = WSAGetLastError();
			indigo_error("%d -> // Failed to read (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
		return bytes_read;
	}
	return -1;
#else
#pragma message ("TODO: read_com_data()")
#endif
}

static long write_data(indigo_uni_handle *handle, const char *buffer, long length) {
	if (handle->last_error != 0) {
		return -1;
	}
	long bytes_written;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
#if !defined(INDIGO_CLIENT)
	if (handle->type == INDIGO_HID_HANDLE) {
		bytes_written = hid_write((hid_device *)handle->hid_device, (const unsigned char *)buffer, length);
		if (bytes_written < 0) {
			handle->last_error = EIO;
			indigo_error("%d <- // Failed to write (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
	} else {
#endif
		// a write interrupted by a signal before any data went out is repeated, see indigo_uni_wait_for_data()
		do {
			bytes_written = write(handle->fd, buffer, length);
		} while (bytes_written < 0 && errno == EINTR);
		if (bytes_written < 0) {
			handle->last_error = errno;
			indigo_error("%d <- // Failed to write (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
#if !defined(INDIGO_CLIENT)
	}
#endif
	return bytes_written;
#elif defined(INDIGO_WINDOWS)
#if !defined(INDIGO_CLIENT)
	if (handle->type == INDIGO_HID_HANDLE) {
		bytes_written = hid_write((hid_device *)handle->hid_device, (const unsigned char *)buffer, length);
		if (bytes_written < 0) {
			handle->last_error = EIO;
			indigo_error("%d <- // Failed to write (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
	} else
#endif
		if (handle->type == INDIGO_FILE_HANDLE) {
		bytes_written = _write(handle->fd, buffer, length);
		if (bytes_written < 0) {
			handle->last_error = errno;
			indigo_error("%d <- // Failed to write (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
		return bytes_written;
#if !defined(INDIGO_CLIENT)
	} else if (handle->type == INDIGO_COM_HANDLE) {
		bytes_written = 0;
		// GetLastError() only after a failed call, see read_data()
		if (!WriteFile(handle->com, buffer, (DWORD)length, &bytes_written, NULL)) {
			handle->last_error = GetLastError();
			indigo_error("%d <- // Failed to write (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
		if (bytes_written < length) {
			indigo_error("%d -> // write timeout", handle->index);
			return -1;
		}
		return bytes_written;
#endif
	} else if (handle->type == INDIGO_TCP_HANDLE || handle->type == INDIGO_UDP_HANDLE) {
		bytes_written = send(handle->sock, buffer, length, 0);
		if (bytes_written < 0) {
			handle->last_error = WSAGetLastError();
			indigo_error("%d <- // Failed to write (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
		return bytes_written;
	}
	return -1;
#else
#pragma message ("TODO: indigo_uni_write()")
#endif
}

#if defined(INDIGO_WINDOWS)

char* indigo_last_wsa_error() {
	static char buffer[128] = "";
	char* msg = NULL;
	FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, WSAGetLastError(), 0, (LPSTR)&msg, 0, NULL);
	if (msg) {
		strncpy(buffer, msg, sizeof(buffer));
		LocalFree(msg);
		char* lf = strrchr(buffer, '\n');
		if (lf != NULL) {
			*lf = 0;
		}
	}
	return buffer;
}

char* indigo_last_windows_error() {
	static char buffer[128] = "";
	char* msg = NULL;
	FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, GetLastError(), 0, (LPSTR)&msg, 0, NULL);
	if (msg) {
		strncpy(buffer, msg, sizeof(buffer));
		LocalFree(msg);
		char* lf = strrchr(buffer, '\r');
		if (lf != NULL) {
			*lf = 0;
		}
	}
	return buffer;
}

const char *indigo_wchar_to_char(const wchar_t *string) {
	static char tmp[1024];
	WideCharToMultiByte(CP_UTF8, 0, string, -1, tmp, sizeof(tmp), NULL, NULL);
	return tmp;
}

const wchar_t *indigo_char_to_wchar(const char *string) {
	static wchar_t tmp[2 * 1024];
	MultiByteToWideChar(CP_UTF8, 0, string, -1, tmp, sizeof(tmp) / 2);
	return tmp;
}

#endif

char *indigo_uni_strerror(indigo_uni_handle *handle) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return "NULL handle";
	}
	static char buffer[128] = "";
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	snprintf(buffer, sizeof(buffer), "%s", strerror(handle->last_error));
#elif defined(INDIGO_WINDOWS)
	if (handle->type == INDIGO_FILE_HANDLE) {
		snprintf(buffer, sizeof(buffer), "%s", strerror(handle->last_error));
	} else if (handle->type == INDIGO_COM_HANDLE || handle->type == INDIGO_TCP_HANDLE || handle->type == INDIGO_UDP_HANDLE) {
		char *msg = NULL;
		FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, handle->last_error, 0, (LPSTR)&msg, 0, NULL);
		if (msg) {
			strncpy(buffer, msg, sizeof(buffer));
			LocalFree(msg);
			char* lf = strrchr(buffer, '\r');
			if (lf != NULL) {
				*lf = 0;
			}
		}
	}
#else
#pragma message ("TODO: indigo_uni_strerror()")
#endif
	return buffer;
}

bool indigo_uni_is_url(const char *name, const char *prefix) {
	if (name == NULL || *name == '\0') {
		return false;
	}
	if (prefix) {
		char prefix_full[INDIGO_NAME_SIZE];
		snprintf(prefix_full, sizeof(prefix_full), "%s://", prefix);
		return ((!strncmp(name, "tcp://", 6)) || (!strncmp(name, "udp://", 6)) || (!strncmp(name, prefix_full, strlen(prefix_full))));
	}
	return ((!strncmp(name, "tcp://", 6)) || (!strncmp(name, "udp://", 6)));
}

indigo_uni_handle *indigo_uni_open_file(const char *path, int log_level) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int fd = open(path, O_RDONLY);
#elif defined(INDIGO_WINDOWS)
	int fd = _open(path, _O_RDONLY | _O_BINARY);
#else
#pragma message ("TODO: indigo_uni_open_file()")
#endif
	if (fd >= 0) {
		indigo_uni_handle *handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
		handle->index = next_handle_index();
		handle->type = INDIGO_FILE_HANDLE;
		handle->fd = fd;
		handle->log_level = log_level;
		indigo_log_on_level(log_level, "%d <- // %s opened", handle->index, path);
		return handle;
	}
	indigo_log_on_level(log_level, "Failed to open %s", path);
	return NULL;
}

indigo_uni_handle *indigo_uni_create_file(const char *path, int log_level) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
#elif defined(INDIGO_WINDOWS)
	int fd = _open(path, _O_WRONLY | _O_BINARY | _O_CREAT | _O_TRUNC, _S_IREAD | _S_IWRITE);
#else
#pragma message ("TODO: indigo_uni_create_file()")
#endif
	if (fd >= 0) {
		indigo_uni_handle *handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
		handle->index = next_handle_index();
		handle->type = INDIGO_FILE_HANDLE;
		handle->fd = fd;
		handle->log_level = log_level;
		indigo_log_on_level(log_level, "%d <- // %s created", handle->index, path);
		return handle;
	}
	indigo_error("Failed to create %s", path);
	return NULL;
}

indigo_uni_handle *indigo_uni_append_file(const char *path, int log_level) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
#elif defined(INDIGO_WINDOWS)
	int fd = _open(path, _O_WRONLY | _O_BINARY | _O_CREAT | _O_APPEND, _S_IREAD | _S_IWRITE);
#else
#pragma message ("TODO: indigo_uni_append_file()")
#endif
	if (fd >= 0) {
		indigo_uni_handle *handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
		handle->index = next_handle_index();
		handle->type = INDIGO_FILE_HANDLE;
		handle->fd = fd;
		handle->log_level = log_level;
		indigo_log_on_level(log_level, "%d <- // %s opened for appending", handle->index, path);
		return handle;
	}
	indigo_error("Failed to open %s for appending", path);
	return NULL;
}

#if !defined(INDIGO_CLIENT)
static int map_baudrate(const char *baudrate) {
#if defined(INDIGO_WINDOWS)
	static int valid_baud_rate[] = { 2400, 4800, 9600, 19200, 38400, 57600, 115200, 0 };
	static int mapped_baud_rate[] = { CBR_2400, CBR_4800, CBR_9600, CBR_19200, CBR_38400, CBR_57600, CBR_115200, 0 };
#else
	static int valid_baud_rate[] = { 50, 75, 110, 134, 150, 200, 300, 600, 1200, 1800, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 0 };
	static int mapped_baud_rate [] = { B50, B75, B110, B134, B150, B200, B300, B600, B1200, B1800, B2400, B4800, B9600, B19200, B38400, B57600, B115200, B230400, 0 };
#endif
	int br = atoi(baudrate);
	int *vbr = valid_baud_rate;
	int *mbr = mapped_baud_rate;
	while (*vbr) {
		if (*vbr == br) {
			return *mbr;
		}
		vbr++;
		mbr++;
	}
	return -1;
}

#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)

/* format is 9600-8N1 */

static bool configure_tty_options(struct termios *options, const char *baudrate) {
	int cbits = CS8, cpar = 0, ipar = IGNPAR, bstop = 0;
	int baudr = map_baudrate(baudrate);
	if (baudr == -1) {
		errno = EINVAL;
		return false;
	}
	char *mode = strchr(baudrate, '-');
	if (mode == NULL) { // defaults to -8N1
		cbits = CS8;
		cpar = 0;
		ipar = IGNPAR;
		bstop = 0;
	} else {
		mode++;
		if (strlen(mode) != 3) {
			errno = EINVAL;
			return false;
		}
		switch (mode[0]) {
			case '8':
				cbits = CS8;
				break;
			case '7':
				cbits = CS7;
				break;
			default :
				errno = EINVAL;
				return false;
				break;
		}
		switch (mode[1]) {
			case 'N': case 'n':
				cpar = 0;
				ipar = IGNPAR;
				break;
			case 'E': case 'e':
				cpar = PARENB;
				ipar = INPCK;
				break;
			case 'O': case 'o':
				cpar = (PARENB | PARODD);
				ipar = INPCK;
				break;
			default :
				errno = EINVAL;
				return false;
				break;
		}
		switch (mode[2]) {
			case '1':
				bstop = 0;
				break;
			case '2':
				bstop = CSTOPB;
				break;
			default :
				errno = EINVAL;
				return false;
				break;
		}
	}
	memset(options, 0, sizeof(*options));
	options->c_cflag = cbits | cpar | bstop | CLOCAL | CREAD;
	options->c_iflag = ipar;
	options->c_oflag = 0;
	options->c_lflag = 0;
	options->c_cc[VMIN] = 0;
	options->c_cc[VTIME] = 50;
	cfsetispeed(options, baudr);
	cfsetospeed(options, baudr);
	return true;
}

static const char *serial_error_message(int error) {
	switch (error) {
		case 0:
			return NULL;
		case EBUSY:
			return "Serial port is already in use";
		case EACCES:
		case EPERM:
			return "Permission denied";
		case ENOENT:
			return "Serial port does not exist";
		case ENODEV:
		case ENXIO:
			return "Serial device is not connected";
		case ENOTTY:
			return "Not a serial port";
		case EINVAL:
			return "Invalid serial port configuration";
		case EMFILE:
		case ENFILE:
			return "Too many open files";
		case ENOMEM:
			return "Not enough memory";
		case EIO:
			return "Serial port I/O error";
		default:
			return "Failed to open serial port";
	}
}

static indigo_uni_handle *open_tty(const char *serial, const struct termios *options, int log_level, const char **error_message) {
	if (!strncmp(serial, "auto://", 7)) {
		serial += 7;
	}
	int fd = open(serial, O_RDWR | O_NOCTTY | O_SYNC);
	if (fd < 0) {
		int error = errno;
		if (error_message != NULL) {
			*error_message = serial_error_message(error);
		}
		indigo_error("Failed to open %s (%s)", serial, strerror(error));
		return NULL;
	}
	if (ioctl(fd, TIOCEXCL) == -1) {
		int error = errno;
		if (error_message != NULL) {
			*error_message = serial_error_message(error);
		}
		indigo_error("Failed to exclusively open %s (%s)", serial, strerror(error));
		close(fd);
		return NULL;
	}
	if (tcsetattr(fd, TCSANOW, options) == -1) {
		int error = errno;
		if (error_message != NULL) {
			*error_message = serial_error_message(error);
		}
		indigo_error("Failed to open %s (%s)", serial, strerror(error));
		ioctl(fd, TIOCNXCL);
		close(fd);
		return NULL;
	}
	indigo_uni_handle *handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
	handle->index = next_handle_index();
	handle->type = INDIGO_COM_HANDLE;
	handle->fd = fd;
	handle->log_level = log_level;
	strncpy(handle->name, serial, sizeof(handle->name) - 1);
	indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // %s opened", handle->index, serial);
	if (error_message != NULL) {
		*error_message = NULL;
	}
	return handle;
}

#elif defined(INDIGO_WINDOWS)

static const char *serial_error_message(DWORD error) {
	switch (error) {
		case ERROR_SUCCESS:
			return NULL;
		case ERROR_SHARING_VIOLATION:
		case ERROR_LOCK_VIOLATION:
		case ERROR_BUSY:
			return "Serial port is already in use";
		case ERROR_ACCESS_DENIED:
			return "Access denied, the serial port may be already in use";
		case ERROR_PRIVILEGE_NOT_HELD:
			return "Permission denied";
		case ERROR_FILE_NOT_FOUND:
		case ERROR_PATH_NOT_FOUND:
			return "Serial port does not exist";
		case ERROR_INVALID_NAME:
			return "Invalid serial port name";
		case ERROR_INVALID_PARAMETER:
			return "Invalid serial port configuration";
		case ERROR_INVALID_HANDLE:
		case ERROR_INVALID_FUNCTION:
			return "Not a serial port";
		case ERROR_TOO_MANY_OPEN_FILES:
			return "Too many open files";
		case ERROR_NOT_ENOUGH_MEMORY:
		case ERROR_OUTOFMEMORY:
			return "Not enough memory";
		case ERROR_BAD_UNIT:
		case ERROR_NOT_READY:
		case ERROR_DEV_NOT_EXIST:
		case ERROR_DEVICE_NOT_CONNECTED:
			return "Serial device is not connected";
		case ERROR_NOT_SUPPORTED:
		case ERROR_CALL_NOT_IMPLEMENTED:
			return "Operation is not supported by the serial driver";
		default:
			return "Failed to open serial port";
	}
}

static int configure_tty_options(DCB *dcb, const char *baudrate) {
	int baudr = map_baudrate(baudrate);
	char *mode = strchr(baudrate, '-');
	if (mode == NULL) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return false;
	}
	mode++;
	if (baudr == -1 || strlen(mode) != 3) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return false;
	}
	dcb->fBinary = true;
	dcb->BaudRate = baudr;
	dcb->ByteSize = 8;
	dcb->Parity = NOPARITY;
	dcb->StopBits = ONESTOPBIT;
	dcb->fDtrControl = DTR_CONTROL_ENABLE;
	switch (mode[0]) {
		case '8':
			dcb->ByteSize = 8;
			break;
		case '7':
			dcb->ByteSize = 7;
			break;
		default:
			SetLastError(ERROR_INVALID_PARAMETER);
			return false;
	}
	switch (mode[1]) {
		case 'N': case 'n':
			dcb->Parity = NOPARITY;
			break;
		case 'E': case 'e':
			dcb->Parity = EVENPARITY;
			break;
		case 'O': case 'o':
			dcb->Parity = ODDPARITY;
			break;
		default:
			SetLastError(ERROR_INVALID_PARAMETER);
			return false;
	}
	switch (mode[2]) {
		case '1':
			dcb->StopBits = ONESTOPBIT;
			break;
		case '2':
			dcb->StopBits = TWOSTOPBITS;
			break;
		default:
			SetLastError(ERROR_INVALID_PARAMETER);
			return false;
	}
	return true;
}

static indigo_uni_handle *open_tty(const char *serial, DCB *dcb, int log_level, const char **error_message) {
	const char *auto_prefix = "auto://";
	const int auto_prefix_len = strlen(auto_prefix);
	const char *serial_buf = serial;
	if (!strncmp(serial_buf, auto_prefix, auto_prefix_len)) {
		serial_buf += auto_prefix_len;
	}
	HANDLE com = CreateFileA(serial_buf, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
	if (com == INVALID_HANDLE_VALUE) {
		DWORD error = GetLastError();
		if (error_message != NULL) {
			*error_message = serial_error_message(error);
		}
		indigo_error("Failed to open %s (%s)", serial, indigo_last_windows_error());
		return NULL;
	}
	DCB old_dcb;
	memset(&old_dcb, 0, sizeof(DCB));
	old_dcb.DCBlength = sizeof(DCB);
	if (!GetCommState(com, &old_dcb)) {
		DWORD error = GetLastError();
		if (error_message != NULL) {
			*error_message = serial_error_message(error);
		}
		indigo_error("Failed to open %s (%s)", serial, indigo_last_windows_error());
		CloseHandle(com);
		return NULL;
	}
	if (!SetCommState(com, dcb)) {
		DWORD error = GetLastError();
		if (error_message != NULL) {
			*error_message = serial_error_message(error);
		}
		indigo_error("Failed to open %s (%s)", serial, indigo_last_windows_error());
		CloseHandle(com);
		return NULL;
	}
	if (!SetCommMask(com, EV_RXCHAR | EV_ERR | EV_BREAK)) {
		DWORD error = GetLastError();
		if (error_message != NULL) {
			*error_message = serial_error_message(error);
		}
		indigo_error("Failed to open %s (%s)", serial, indigo_last_windows_error());
		CloseHandle(com);
		return NULL;
	}
	indigo_uni_handle *handle = (indigo_uni_handle *)indigo_safe_malloc(sizeof(indigo_uni_handle));
	handle->index = next_handle_index();
	handle->type = INDIGO_COM_HANDLE;
	handle->com = com;
	handle->log_level = log_level;
	strncpy(handle->name, serial_buf, sizeof(handle->name) - 1);
	indigo_log_on_level(log_level, "%d <- // %s opened", handle->index, serial);
	if (error_message != NULL) {
		*error_message = NULL;
	}
	return handle;
}

#endif

indigo_uni_handle *indigo_uni_open_serial_with_config2(const char *serial, const char *baudconfig, int log_level, const char **error_message) {
	if (error_message != NULL) {
		*error_message = NULL;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	struct termios to;
	if (!configure_tty_options(&to, baudconfig)) {
		if (error_message != NULL) {
			*error_message = "Invalid serial port configuration";
		}
		indigo_error("Failed to open %s (%s)", serial, strerror(errno));
		return NULL;
	}
	return open_tty(serial, &to, log_level, error_message);
#elif defined(INDIGO_WINDOWS)
	DCB dcb;
	memset(&dcb, 0, sizeof(DCB));
	dcb.DCBlength = sizeof(DCB);
	if (!configure_tty_options(&dcb, baudconfig)) {
		if (error_message != NULL) {
			*error_message = "Invalid serial port configuration";
		}
		indigo_error("Failed to open %s (%s)", serial, indigo_last_windows_error());
		return NULL;
	}
	return open_tty(serial, &dcb, log_level, error_message);
#else
#pragma message ("TODO: indigo_open_uni_serial_with_config()")
	if (error_message != NULL) {
		*error_message = "Serial ports are not supported on this platform";
	}
	return NULL;
#endif
}

indigo_uni_handle *indigo_uni_open_serial_with_config(const char *serial, const char *baudconfig, int log_level) {
	return indigo_uni_open_serial_with_config2(serial, baudconfig, log_level, NULL);
}

indigo_uni_handle *indigo_uni_open_serial_with_speed2(const char *serial, int speed, int log_level, const char **error_message) {
	char baud_str[32];
	snprintf(baud_str, sizeof(baud_str), "%d-8N1", speed);
	return indigo_uni_open_serial_with_config2(serial, baud_str, log_level, error_message);
}

indigo_uni_handle *indigo_uni_open_serial_with_speed(const char *serial, int speed, int log_level) {
	return indigo_uni_open_serial_with_speed2(serial, speed, log_level, NULL);
}

indigo_uni_handle *indigo_uni_open_serial2(const char *serial, int log_level, const char **error_message) {
	return indigo_uni_open_serial_with_config2(serial, "9600-8N1", log_level, error_message);
}

indigo_uni_handle *indigo_uni_open_serial(const char *serial, int log_level) {
	return indigo_uni_open_serial2(serial, log_level, NULL);
}

int indigo_uni_set_dtr(indigo_uni_handle *handle, bool state) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	if (handle->type != INDIGO_COM_HANDLE) {
		return -1;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int fc_flag = TIOCM_DTR;
	if (ioctl(handle->fd, state ? TIOCMBIS : TIOCMBIC, &fc_flag) < 0) {
		handle->last_error = errno;
		indigo_error("Failed to %s DTR (%s)", state ? "set" : "clear", indigo_uni_strerror(handle));
		handle->last_error = 0;
		return -1;
	}
#elif defined(INDIGO_WINDOWS)
	if (!EscapeCommFunction(handle->com, state ? SETDTR : CLRDTR)) {
		handle->last_error = GetLastError();
		indigo_error("Failed to %s DTR (%s)", state ? "set" : "clear", indigo_uni_strerror(handle));
		handle->last_error = 0;
		return -1;
	}
#else
#pragma message ("TODO: indigo_uni_set_dtr()")
#endif
	return 0;
}

int indigo_uni_set_rts(indigo_uni_handle *handle, bool state) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	if (handle->type != INDIGO_COM_HANDLE) {
		return -1;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int fc_flag = TIOCM_RTS;
	if (ioctl(handle->fd, state ? TIOCMBIS : TIOCMBIC, &fc_flag) < 0) {
		handle->last_error = errno;
		indigo_error("Failed to %s RTS (%s)", state ? "set" : "clear", indigo_uni_strerror(handle));
		handle->last_error = 0;
		return -1;
	}
#elif defined(INDIGO_WINDOWS)
	if (!EscapeCommFunction(handle->com, state ? SETRTS : CLRRTS)) {
		handle->last_error = GetLastError();
		indigo_error("Failed to %s RTS (%s)", state ? "set" : "clear", indigo_uni_strerror(handle));
		handle->last_error = 0;
		return -1;
	}
#else
#pragma message ("TODO: indigo_uni_set_rts()")
#endif
	return 0;
}

int indigo_uni_set_cts(indigo_uni_handle *handle, bool state) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	if (handle->type != INDIGO_COM_HANDLE) {
		return -1;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int fc_flag = TIOCM_CTS;
	if (ioctl(handle->fd, state ? TIOCMBIS : TIOCMBIC, &fc_flag) < 0) {
		handle->last_error = errno;
		indigo_error("Failed to %s CTS (%s)", state ? "set" : "clear", indigo_uni_strerror(handle));
		return -1;
	}
#elif defined(INDIGO_WINDOWS)
	return -1;
#else
#pragma message ("TODO: indigo_uni_set_cts()")
#endif
	return 0;
}

int indigo_uni_get_cts(indigo_uni_handle *handle) {
	if (handle == NULL || handle->type != INDIGO_COM_HANDLE) {
		return -1;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int status = 0;
	if (ioctl(handle->fd, TIOCMGET, &status) < 0) {
		return -1;
	}
	return (status & TIOCM_CTS) != 0;
#elif defined(INDIGO_WINDOWS)
	DWORD status = 0;
	if (!GetCommModemStatus(handle->com, &status)) {
		return -1;
	}
	return (status & MS_CTS_ON) != 0;
#else
	return -1;
#endif
}

#endif

bool indigo_perform_passive_discovery(int port, int timeout, char *host, int max_host, char *message, int max_message) {
	bool result = false;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int udp_socket = socket(AF_INET, SOCK_DGRAM, 0);
	if (udp_socket < 0) {
		indigo_error("Failed to create passive discovery socket");
	} else {
		struct timeval tv;
		struct sockaddr_in local_addr;
		tv.tv_sec  = timeout;
		tv.tv_usec = 0;
		setsockopt(udp_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(struct timeval));
		memset((char *)&local_addr, 0, sizeof(local_addr));
		local_addr.sin_family = AF_INET;
		local_addr.sin_addr.s_addr = htonl(INADDR_ANY);
		local_addr.sin_port = htons(port);
		if (bind(udp_socket, (struct sockaddr *)&local_addr, sizeof(local_addr)) < 0) {
			indigo_error("Failed to bind passive discovery socket");
		} else {
			struct sockaddr_in remote_addr;
			socklen_t addrlen = sizeof(remote_addr);
			unsigned char payload[2048];
			for (int n = 0; n < 5; n++) {
				long recvlen = recvfrom(udp_socket, payload, sizeof(payload) - 1, 0, (struct sockaddr *)&remote_addr, &addrlen);
				if (recvlen > 0) {
					// A datagram carries no terminator of its own, so one is put after the
					// bytes that actually arrived; without it the copy below runs off the end
					// of the announcement and into whatever the stack held.
					payload[recvlen] = 0;
					if (host) {
						strncpy(host, inet_ntoa(remote_addr.sin_addr), max_host);
						host[max_host - 1] = 0;
					}
					if (message) {
						strncpy(message, (char *)payload, max_message);
						message[max_message - 1] = 0;
					}
					result = true;
					break;
				}
			}
		}
		close(udp_socket);
	}
#elif defined(INDIGO_WINDOWS)
	SOCKET udp_socket = socket(AF_INET, SOCK_DGRAM, 0);
	if (udp_socket < 0) {
		indigo_error("Failed to create passive discovery socket");
	}
	else {
		DWORD timeout_ms = timeout * 1000;
		struct sockaddr_in local_addr;
		setsockopt(udp_socket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout_ms, sizeof(timeout_ms));
		memset((char*)&local_addr, 0, sizeof(local_addr));
		local_addr.sin_family = AF_INET;
		local_addr.sin_addr.s_addr = htonl(INADDR_ANY);
		local_addr.sin_port = htons(port);
		if (bind(udp_socket, (struct sockaddr*)&local_addr, sizeof(local_addr)) < 0) {
			indigo_error("Failed to bind passive discovery socket");
		}
		else {
			struct sockaddr_in remote_addr;
			socklen_t addrlen = sizeof(remote_addr);
			unsigned char payload[2048];
			for (int n = 0; n < 5; n++) {
				long recvlen = recvfrom(udp_socket, payload, sizeof(payload) - 1, 0, (struct sockaddr*)&remote_addr, &addrlen);
				if (recvlen > 0) {
					// A datagram carries no terminator of its own, so one is put after the
					// bytes that actually arrived; without it the copy below runs off the end
					// of the announcement and into whatever the stack held.
					payload[recvlen] = 0;
					if (host) {
						wchar_t ipstr[INET_ADDRSTRLEN];
						InetNtop(AF_INET, &remote_addr.sin_addr, ipstr, sizeof(ipstr));
						strncpy(host, indigo_wchar_to_char(ipstr), max_host);
						host[max_host - 1] = 0;
					}
					if (message) {
						strncpy(message, (char*)payload, max_message);
						message[max_message - 1] = 0;
					}
					result = true;
					break;
				}
			}
		}
		closesocket(udp_socket);
	}
#else
#pragma message ("TODO: indigo_perform_pasive_discovery()")
#endif
	return result;
}

bool indigo_perform_active_discovery(const char *host, int port, int timeout, const char *payload, int payload_size, char *responder, int max_responder, char *message, int max_message) {
	bool result = false;
	if (host == NULL || payload == NULL || payload_size <= 0) {
		return false;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int udp_socket = socket(AF_INET, SOCK_DGRAM, 0);
	if (udp_socket < 0) {
		indigo_error("Failed to create active discovery socket");
	} else {
		struct timeval tv;
		struct sockaddr_in remote_addr;
		tv.tv_sec = timeout;
		tv.tv_usec = 0;
		setsockopt(udp_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(struct timeval));
		int broadcast = 1;
		setsockopt(udp_socket, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast));
		memset((char *)&remote_addr, 0, sizeof(remote_addr));
		remote_addr.sin_family = AF_INET;
		remote_addr.sin_port = htons(port);
		remote_addr.sin_addr.s_addr = inet_addr(host);
		for (int n = 0; n < 5; n++) {
			if (sendto(udp_socket, payload, payload_size, 0, (struct sockaddr *)&remote_addr, sizeof(remote_addr)) <= 0) {
				continue;
			}
			struct sockaddr_in reply_addr;
			socklen_t addrlen = sizeof(reply_addr);
			unsigned char reply[2048];
			long recvlen = recvfrom(udp_socket, reply, sizeof(reply) - 1, 0, (struct sockaddr *)&reply_addr, &addrlen);
			if (recvlen > 0) {
				reply[recvlen] = 0;
				if (responder) {
					strncpy(responder, inet_ntoa(reply_addr.sin_addr), max_responder);
					responder[max_responder - 1] = 0;
				}
				if (message) {
					strncpy(message, (char *)reply, max_message);
					message[max_message - 1] = 0;
				}
				result = true;
				break;
			}
		}
		close(udp_socket);
	}
#elif defined(INDIGO_WINDOWS)
	SOCKET udp_socket = socket(AF_INET, SOCK_DGRAM, 0);
	if (udp_socket < 0) {
		indigo_error("Failed to create active discovery socket");
	} else {
		DWORD timeout_ms = timeout * 1000;
		struct sockaddr_in remote_addr;
		setsockopt(udp_socket, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));
		BOOL broadcast = TRUE;
		setsockopt(udp_socket, SOL_SOCKET, SO_BROADCAST, (const char *)&broadcast, sizeof(broadcast));
		memset((char *)&remote_addr, 0, sizeof(remote_addr));
		remote_addr.sin_family = AF_INET;
		remote_addr.sin_port = htons(port);
		if (InetPtonA(AF_INET, host, &remote_addr.sin_addr) == 1) {
			for (int n = 0; n < 5; n++) {
				if (sendto(udp_socket, payload, payload_size, 0, (struct sockaddr *)&remote_addr, sizeof(remote_addr)) <= 0) {
					continue;
				}
				struct sockaddr_in reply_addr;
				socklen_t addrlen = sizeof(reply_addr);
				unsigned char reply[2048];
				long recvlen = recvfrom(udp_socket, reply, sizeof(reply) - 1, 0, (struct sockaddr *)&reply_addr, &addrlen);
				if (recvlen > 0) {
					reply[recvlen] = 0;
					if (responder) {
						wchar_t ipstr[INET_ADDRSTRLEN];
						InetNtop(AF_INET, &reply_addr.sin_addr, ipstr, sizeof(ipstr));
						strncpy(responder, indigo_wchar_to_char(ipstr), max_responder);
						responder[max_responder - 1] = 0;
					}
					if (message) {
						strncpy(message, (char *)reply, max_message);
						message[max_message - 1] = 0;
					}
					result = true;
					break;
				}
			}
		}
		closesocket(udp_socket);
	}
#else
#pragma message ("TODO: indigo_perform_active_discovery()")
#endif
	return result;
}

int indigo_uni_discover(const char *target, int port, const char *payload, long payload_length, int polls, long timeout, bool include_loopback, indigo_uni_discovery_callback callback, void *context) {
	int count = 0;
	struct in_addr targets[INDIGO_UNI_DISCOVERY_MAX_TARGETS];
	int target_count = 0;
	if (payload == NULL || payload_length <= 0 || callback == NULL) {
		return 0;
	}
	if (target != NULL) {
		if (inet_pton(AF_INET, target, &targets[0]) != 1) {
			indigo_error("Invalid discovery target '%s'", target);
			return 0;
		}
		target_count = 1;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int sock = socket(AF_INET, SOCK_DGRAM, 0);
	if (sock < 0) {
		indigo_error("Can't create discovery socket (%s)", strerror(errno));
		return 0;
	}
	int broadcast = 1;
	setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast));
	if (target == NULL) {
		struct ifaddrs *ifaddr = NULL;
		if (getifaddrs(&ifaddr) == 0) {
			for (struct ifaddrs *ifa = ifaddr; ifa != NULL && target_count < INDIGO_UNI_DISCOVERY_MAX_TARGETS; ifa = ifa->ifa_next) {
				if (ifa->ifa_addr == NULL || ifa->ifa_addr->sa_family != AF_INET || !(ifa->ifa_flags & IFF_UP) || !(ifa->ifa_flags & IFF_BROADCAST) || (ifa->ifa_flags & IFF_LOOPBACK) || ifa->ifa_broadaddr == NULL) {
					continue;
				}
				targets[target_count++] = ((struct sockaddr_in *)ifa->ifa_broadaddr)->sin_addr;
			}
			freeifaddrs(ifaddr);
		}
	}
#elif defined(INDIGO_WINDOWS)
	SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
	if (sock == INVALID_SOCKET) {
		indigo_error("Can't create discovery socket (%s)", indigo_last_wsa_error());
		return 0;
	}
	BOOL broadcast = TRUE;
	setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char *)&broadcast, sizeof(broadcast));
	if (target == NULL) {
		INTERFACE_INFO if_list[INDIGO_UNI_DISCOVERY_MAX_TARGETS];
		DWORD bytes_returned = 0;
		if (WSAIoctl(sock, SIO_GET_INTERFACE_LIST, NULL, 0, if_list, sizeof(if_list), &bytes_returned, NULL, NULL) == 0) {
			int if_count = (int)(bytes_returned / sizeof(INTERFACE_INFO));
			for (int i = 0; i < if_count && target_count < INDIGO_UNI_DISCOVERY_MAX_TARGETS; i++) {
				u_long flags = if_list[i].iiFlags;
				if (!(flags & IFF_UP) || !(flags & IFF_BROADCAST) || (flags & IFF_LOOPBACK)) {
					continue;
				}
				u_long ip = if_list[i].iiAddress.AddressIn.sin_addr.s_addr;
				u_long mask = if_list[i].iiNetmask.AddressIn.sin_addr.s_addr;
				targets[target_count++].s_addr = ip | ~mask;
			}
		}
	}
#else
#pragma message ("TODO: indigo_uni_discover()")
	return 0;
#endif
	if (target == NULL) {
		if (target_count == 0) {
			targets[target_count++].s_addr = htonl(INADDR_BROADCAST);
		}
		// 127.255.255.255 reaches every local responder on Linux, 127.0.0.1 is needed on macOS and Windows (no broadcast on loopback)
		if (include_loopback && target_count < INDIGO_UNI_DISCOVERY_MAX_TARGETS) {
			inet_pton(AF_INET, "127.255.255.255", &targets[target_count++]);
		}
		if (include_loopback && target_count < INDIGO_UNI_DISCOVERY_MAX_TARGETS) {
			inet_pton(AF_INET, "127.0.0.1", &targets[target_count++]);
		}
	}
	struct sockaddr_in address;
	memset(&address, 0, sizeof(address));
	address.sin_family = AF_INET;
	address.sin_port = htons(port);
	bool done = false;
	for (int poll = 0; poll < polls && !done; poll++) {
		for (int i = 0; i < target_count; i++) {
			address.sin_addr = targets[i];
			char address_string[INET_ADDRSTRLEN];
			inet_ntop(AF_INET, &targets[i], address_string, sizeof(address_string));
			if (sendto(sock, payload, (int)payload_length, 0, (struct sockaddr *)&address, sizeof(address)) < 0) {
				indigo_debug("Discovery request to %s:%d failed", address_string, port);
			} else {
				indigo_debug("Discovery request sent to %s:%d", address_string, port);
			}
		}
		// replies are collected until no other reply arrives within the timeout
		while (!done) {
			fd_set readout;
			FD_ZERO(&readout);
			FD_SET(sock, &readout);
			struct timeval tv;
			tv.tv_sec = timeout / ONE_SECOND_DELAY;
			tv.tv_usec = timeout % ONE_SECOND_DELAY;
			if (select((int)sock + 1, &readout, NULL, NULL, &tv) <= 0) {
				break;
			}
			struct sockaddr_in from;
#if defined(INDIGO_WINDOWS)
			int from_length = sizeof(from);
#else
			socklen_t from_length = sizeof(from);
#endif
			char reply[1024];
			long length = recvfrom(sock, reply, sizeof(reply) - 1, 0, (struct sockaddr *)&from, &from_length);
			if (length <= 0) {
				break;
			}
			reply[length] = 0;
			char responder[INET_ADDRSTRLEN];
			inet_ntop(AF_INET, &from.sin_addr, responder, sizeof(responder));
			count++;
			if (!callback(responder, ntohs(from.sin_port), reply, length, context)) {
				done = true;
			}
		}
	}
#if defined(INDIGO_WINDOWS)
	closesocket(sock);
#else
	close(sock);
#endif
	return count;
}

// TCP keepalive of client sockets and of connections accepted by the server, a dead peer (e.g. lost Wi-Fi) is detected after idle + interval * count seconds
#define TCP_KEEPALIVE_IDLE_TIME				10
#define TCP_KEEPALIVE_PROBE_INTERVAL	3
#define TCP_KEEPALIVE_PROBE_COUNT			3
// keepalive doesn't run while sent data wait for acknowledgement (e.g. a server sending updates to a lost client), such a connection is dropped after this time
#define TCP_RETRANSMISSION_TIMEOUT		20

#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)

static void set_socket_option(int fd, int level, int option, const char *option_name, int value) {
	if (setsockopt(fd, level, option, &value, sizeof(value)) < 0) {
		indigo_debug("Can't set %s on socket %d (%s)", option_name, fd, strerror(errno));
	}
}

// failures are only logged, the connection works without these options
static void configure_tcp_client_socket(int fd) {
#if defined(SO_NOSIGPIPE)
	set_socket_option(fd, SOL_SOCKET, SO_NOSIGPIPE, "SO_NOSIGPIPE", 1);
#endif
	set_socket_option(fd, SOL_SOCKET, SO_KEEPALIVE, "SO_KEEPALIVE", 1);
#if defined(TCP_KEEPALIVE)
	set_socket_option(fd, IPPROTO_TCP, TCP_KEEPALIVE, "TCP_KEEPALIVE", TCP_KEEPALIVE_IDLE_TIME);
#elif defined(TCP_KEEPIDLE)
	set_socket_option(fd, IPPROTO_TCP, TCP_KEEPIDLE, "TCP_KEEPIDLE", TCP_KEEPALIVE_IDLE_TIME);
#endif
#if defined(TCP_KEEPINTVL)
	set_socket_option(fd, IPPROTO_TCP, TCP_KEEPINTVL, "TCP_KEEPINTVL", TCP_KEEPALIVE_PROBE_INTERVAL);
#endif
#if defined(TCP_KEEPCNT)
	set_socket_option(fd, IPPROTO_TCP, TCP_KEEPCNT, "TCP_KEEPCNT", TCP_KEEPALIVE_PROBE_COUNT);
#endif
#if defined(TCP_RXT_CONNDROPTIME)
	set_socket_option(fd, IPPROTO_TCP, TCP_RXT_CONNDROPTIME, "TCP_RXT_CONNDROPTIME", TCP_RETRANSMISSION_TIMEOUT);
#elif defined(TCP_USER_TIMEOUT)
	set_socket_option(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, "TCP_USER_TIMEOUT", TCP_RETRANSMISSION_TIMEOUT * 1000);
#endif
}

// connect() with optional timeout in microseconds, negative timeout means blocking connect
static int connect_with_timeout(int fd, const struct sockaddr *address, socklen_t address_length, long timeout) {
	if (timeout < 0) {
		return connect(fd, address, address_length);
	}
	int flags = fcntl(fd, F_GETFL, 0);
	fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	int result = connect(fd, address, address_length);
	if (result < 0 && errno == EINPROGRESS) {
		fd_set writeout;
		FD_ZERO(&writeout);
		FD_SET(fd, &writeout);
		struct timeval tv;
		tv.tv_sec = timeout / ONE_SECOND_DELAY;
		tv.tv_usec = timeout % ONE_SECOND_DELAY;
		result = select(fd + 1, NULL, &writeout, NULL, &tv);
		if (result > 0) {
			int error = 0;
			socklen_t error_length = sizeof(error);
			getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_length);
			if (error) {
				errno = error;
				result = -1;
			} else {
				result = 0;
			}
		} else if (result == 0) {
			errno = ETIMEDOUT;
			result = -1;
		}
	}
	fcntl(fd, F_SETFL, flags);
	return result;
}

#elif defined(INDIGO_WINDOWS)

// failures are only logged, the connection works without these options
static void configure_tcp_client_socket(SOCKET sock) {
	BOOL keepalive = TRUE;
	if (setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, (const char *)&keepalive, sizeof(keepalive)) == SOCKET_ERROR) {
		indigo_debug("Can't set SO_KEEPALIVE on socket (%d)", WSAGetLastError());
	}
	struct tcp_keepalive settings = { .onoff = 1, .keepalivetime = TCP_KEEPALIVE_IDLE_TIME * 1000, .keepaliveinterval = TCP_KEEPALIVE_PROBE_INTERVAL * 1000 };
	DWORD returned = 0;
	if (WSAIoctl(sock, SIO_KEEPALIVE_VALS, &settings, sizeof(settings), NULL, 0, &returned, NULL, NULL) == SOCKET_ERROR) {
		indigo_debug("Can't set SIO_KEEPALIVE_VALS on socket (%d)", WSAGetLastError());
	}
#if defined(TCP_KEEPCNT)
	DWORD count = TCP_KEEPALIVE_PROBE_COUNT;
	if (setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT, (const char *)&count, sizeof(count)) == SOCKET_ERROR) {
		indigo_debug("Can't set TCP_KEEPCNT on socket (%d)", WSAGetLastError());
	}
#endif
#if defined(TCP_MAXRT)
	DWORD max_retransmission_time = TCP_RETRANSMISSION_TIMEOUT;
	if (setsockopt(sock, IPPROTO_TCP, TCP_MAXRT, (const char *)&max_retransmission_time, sizeof(max_retransmission_time)) == SOCKET_ERROR) {
		indigo_debug("Can't set TCP_MAXRT on socket (%d)", WSAGetLastError());
	}
#endif
}

static int connect_with_timeout(SOCKET sock, const struct sockaddr *address, int address_length, long timeout) {
	if (timeout < 0) {
		return connect(sock, address, address_length);
	}
	u_long non_blocking = 1;
	ioctlsocket(sock, FIONBIO, &non_blocking);
	int result = connect(sock, address, address_length);
	if (result == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
		fd_set writeout, exceptout;
		FD_ZERO(&writeout);
		FD_SET(sock, &writeout);
		FD_ZERO(&exceptout);
		FD_SET(sock, &exceptout);
		struct timeval tv;
		tv.tv_sec = timeout / ONE_SECOND_DELAY;
		tv.tv_usec = timeout % ONE_SECOND_DELAY;
		result = select(0, NULL, &writeout, &exceptout, &tv);
		if (result > 0 && FD_ISSET(sock, &writeout)) {
			result = 0;
		} else {
			result = SOCKET_ERROR;
		}
	}
	non_blocking = 0;
	ioctlsocket(sock, FIONBIO, &non_blocking);
	return result;
}

#endif

indigo_uni_handle *indigo_uni_open_client_socket(const char *host, int port, int type, int log_level) {
	return indigo_uni_open_client_socket_with_timeout(host, port, type, -1, log_level);
}

indigo_uni_handle *indigo_uni_open_client_socket_with_timeout(const char *host, int port, int type, long timeout, int log_level) {
	indigo_uni_handle *handle = NULL;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	struct addrinfo hints = {0}, *address_list = NULL, *address;
	char port_string[16];
	snprintf(port_string, sizeof(port_string), "%d", port);
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = type;
	if (getaddrinfo(host, port_string, &hints, &address_list) == 0) {
		for (address = address_list; address != NULL; address = address->ai_next) {
			int fd = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
			if (fd == -1) {
				indigo_log_on_level(log_level, "Can't create %s socket for '%s:%d' (%s)", type == SOCK_STREAM ? "TCP" : "UDP", host, port, strerror(errno));
				continue;
			}
			if (connect_with_timeout(fd, address->ai_addr, address->ai_addrlen, timeout) == 0) {
				if (type == SOCK_STREAM) {
					configure_tcp_client_socket(fd);
				}
				handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
				handle->index = next_handle_index();
				handle->type = type == SOCK_STREAM ? INDIGO_TCP_HANDLE : INDIGO_UDP_HANDLE;
				handle->fd = fd;
				handle->log_level = log_level;
				freeaddrinfo(address_list);
				indigo_log_on_level(log_level, "%d <- // %s socket connected to '%s:%d'", handle->index, type == SOCK_STREAM ? "TCP" : "UDP", host, port);
				return handle;
			}
			close(fd);
		}
	}
	indigo_log_on_level(log_level, "Can't connect %s socket for '%s:%d' (%s)", type == SOCK_STREAM ? "TCP" : "UDP", host, port, strerror(errno));
	freeaddrinfo(address_list);
	return handle;
#elif defined(INDIGO_WINDOWS)
	struct hostent *he = gethostbyname(host);
	if (he == NULL) {
		return NULL;
	}
	SOCKET sock = socket(AF_INET, type, 0);
	if (sock == INVALID_SOCKET) {
		return NULL;
	}
	struct sockaddr_in address;
	memset(&address, 0, sizeof(address));
	address.sin_family = AF_INET;
	address.sin_port = htons(port);
	address.sin_addr = *((struct in_addr *)he->h_addr);
	if (connect_with_timeout(sock, (struct sockaddr *)&address, sizeof(struct sockaddr), timeout) == 0) {
		if (type == SOCK_STREAM) {
			configure_tcp_client_socket(sock);
		}
		handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
		handle->index = next_handle_index();
		handle->type = type == SOCK_STREAM ? INDIGO_TCP_HANDLE : INDIGO_UDP_HANDLE;
		handle->sock = sock;
		handle->log_level = log_level;
		indigo_log_on_level(log_level, "%d <- // %s socket connected to '%s:%d'", handle->index, type == SOCK_STREAM ? "TCP" : "UDP", host, port);
		return handle;
	}
	indigo_log_on_level(log_level, "Can't connect %s socket for '%s:%d'", type == SOCK_STREAM ? "TCP" : "UDP", host, port);
	closesocket(sock);
	return NULL;
#else
#pragma message ("TODO: indigo_uni_open_client_socket()")
#endif
}

#if !defined(INDIGO_CLIENT)
indigo_uni_handle *indigo_uni_open_hid(const int vid, const int pid, int log_level) {
	indigo_uni_handle *handle = NULL;
	hid_device *device = hid_open(vid, pid, NULL);
	if (device != NULL) {
		handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
		handle->index = next_handle_index();
		handle->type = INDIGO_HID_HANDLE;
		handle->hid_device = device;
		handle->log_level = log_level;
		indigo_log_on_level(log_level, "%d <- // HID %d:%d connected", handle->index, vid, pid);
	} else {
		indigo_error("Can't connect HID %d:%d'", vid, pid);
	}
	return handle;
}
#endif

indigo_uni_handle *indigo_uni_open_url(const char *url, int default_port, indigo_uni_handle_type protocol_hint, int log_level) {
	int port = default_port;
	char host_name[INDIGO_NAME_SIZE];
	if (url == NULL || *url == 0) {
		indigo_debug("Empty URL");
		return NULL;
	}
	char *found = strstr(url, "://");
	if (found == NULL || found == url) {
		indigo_debug("Malformed URL '%s'", url);
		return NULL;
	}
	for (const char *part = url; part < found; part++) {
		bool letter = (*part >= 'a' && *part <= 'z') || (*part >= 'A' && *part <= 'Z');
		if (!letter && (part == url || !((*part >= '0' && *part <= '9') || *part == '+' || *part == '-' || *part == '.'))) {
			return NULL;
		}
	}
	if (!strncmp(url, "tcp://", 6)) {
		protocol_hint = INDIGO_TCP_HANDLE;
	} else if (!strncmp(url, "udp://", 6)) {
		protocol_hint = INDIGO_UDP_HANDLE;
	}
	const char *host = found + 3;
	const char *colon = strchr(host, ':');
	size_t host_length = colon ? (size_t)(colon - host) : strlen(host);
	if (host_length == 0 || host_length >= sizeof(host_name)) {
		return NULL;
	}
	for (size_t i = 0; i < host_length; i++) {
		if ((unsigned char)host[i] <= ' ' || host[i] == 127 || strchr("/?#@[]", host[i]) != NULL) {
			return NULL;
		}
	}
	if (colon) {
		const char *digit = colon + 1;
		if (*digit == 0) {
			return NULL;
		}
		port = 0;
		while (*digit) {
			if (*digit < '0' || *digit > '9') {
				return NULL;
			}
			port = port * 10 + (*digit++ - '0');
			if (port > 65535) {
				return NULL;
			}
		}
	}
	if (port < 1 || port > 65535) {
		return NULL;
	}
	memcpy(host_name, host, host_length);
	host_name[host_length] = 0;
	switch (protocol_hint) {
		case INDIGO_TCP_HANDLE:
			return indigo_uni_client_tcp_socket(host_name, port, log_level);
		case INDIGO_UDP_HANDLE:
			return indigo_uni_client_udp_socket(host_name, port, log_level);
		default:
			return NULL;
	}
}

#if !defined(INDIGO_CLIENT)

#ifndef INDIGO_TCP_WORKER_LIMIT
#define INDIGO_TCP_WORKER_LIMIT 128
#endif

// Shared by listeners using this helper; reserve before spawning, release after worker return.
static pthread_mutex_t tcp_worker_mutex = PTHREAD_MUTEX_INITIALIZER;
static unsigned tcp_worker_count;

typedef struct {
	void (*worker)(indigo_uni_worker_data *);
	indigo_uni_worker_data *data;
} tcp_worker_job;

static void *run_tcp_worker(void *argument) {
	tcp_worker_job *job = argument;
	void (*worker)(indigo_uni_worker_data *) = job->worker;
	indigo_uni_worker_data *data = job->data;
	free(job);
	worker(data);
	pthread_mutex_lock(&tcp_worker_mutex);
	tcp_worker_count--;
	pthread_mutex_unlock(&tcp_worker_mutex);
	return NULL;
}

static bool start_tcp_worker(void (*worker)(indigo_uni_worker_data *), indigo_uni_worker_data *data) {
	pthread_mutex_lock(&tcp_worker_mutex);
	if (tcp_worker_count >= INDIGO_TCP_WORKER_LIMIT) {
		pthread_mutex_unlock(&tcp_worker_mutex);
		indigo_uni_close(&data->handle);
		free(data);
		return false;
	}
	tcp_worker_count++;
	pthread_mutex_unlock(&tcp_worker_mutex);
	tcp_worker_job *job = indigo_safe_malloc(sizeof(*job));
	job->worker = worker;
	job->data = data;
	if (indigo_async(run_tcp_worker, job)) {
		return true;
	}
	free(job);
	indigo_uni_close(&data->handle);
	free(data);
	pthread_mutex_lock(&tcp_worker_mutex);
	tcp_worker_count--;
	pthread_mutex_unlock(&tcp_worker_mutex);
	return false;
}

void indigo_uni_open_tcp_server_socket_with_callback(int *port, indigo_uni_handle **server_handle, void (*worker)(indigo_uni_worker_data *), void *data, void (*callback)(int, void *), void *callback_data, int log_level) {
	indigo_rename_thread("TCP server");
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int server_socket = socket(PF_INET, SOCK_STREAM, 0);
	if (server_socket == -1) {
		indigo_error("Can't create server socket (%s)", strerror(errno));
		return;
	}
	int reuse = 1;
	if (setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
		indigo_error("Can't setsockopt for server socket (%s)", strerror(errno));
		close(server_socket);
		return;
	}
	struct sockaddr_in server_address;
	server_address.sin_family = AF_INET;
	server_address.sin_port = htons(*port);
	server_address.sin_addr.s_addr = htonl(INADDR_ANY);
	unsigned int length = sizeof(server_address);
	if (bind(server_socket, (struct sockaddr *)&server_address, length) < 0) {
		indigo_error("Can't bind server socket (%s)", strerror(errno));
		close(server_socket);
		return;
	}
#if defined(INDIGO_LINUX)
	int val = 1;
	if (setsockopt(server_socket, IPPROTO_TCP, TCP_NODELAY, &val, sizeof(val)) < 0) {
		close(server_socket);
		indigo_error("Can't setsockopt TCP_NODELAY, for server socket (%s)", strerror(errno));
		return;
	}
#endif
	if (getsockname(server_socket, (struct sockaddr *)&server_address, &length) == -1) {
		indigo_error("Can't get socket name (%s)", strerror(errno));
		close(server_socket);
		return;
	}
	*port = ntohs(server_address.sin_port);
	if (listen(server_socket, 64) < 0) {
		indigo_error("Can't listen on server socket (%s)", strerror(errno));
		close(server_socket);
		return;
	}

	*server_handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
	(*server_handle)->index = next_handle_index();
	(*server_handle)->type = INDIGO_TCP_HANDLE;
	(*server_handle)->fd = server_socket;
	(*server_handle)->log_level = log_level;
	indigo_log_on_level(log_level, "Server started on TCP port %d", *port);
	if (callback) {
		callback(0, callback_data);
	}

	while (true) {
		struct sockaddr_in client_name;
		unsigned int name_len = sizeof(client_name);
		int client_socket = accept(server_socket, (struct sockaddr *)&client_name, &name_len);
		if (client_socket == -1) {
			if (*server_handle == NULL) {
				break;
			}
			indigo_error("Can't accept connection (%s)", strerror(errno));
			continue;
		}
		struct timeval timeout = { 0 };
		if (setsockopt(client_socket, SOL_SOCKET, SO_RCVTIMEO, (char *)&timeout, sizeof(timeout)) < 0) {
			indigo_error("Can't set recv() timeout (%s)", strerror(errno));
			close(client_socket);
			break;
		}
		timeout.tv_sec = 5;
		if (setsockopt(client_socket, SOL_SOCKET, SO_SNDTIMEO, (char *)&timeout, sizeof(timeout)) < 0) {
			indigo_error("Can't set send() timeout (%s)", strerror(errno));
			close(client_socket);
			break;
		}
		reuse = 1;
		if (setsockopt(client_socket, SOL_SOCKET, SO_REUSEADDR, (char *)&reuse, sizeof(reuse)) < 0) {
			indigo_error("Can't set SO_REUSEADDR (%s)", strerror(errno));
			close(client_socket);
			break;
		}
		configure_tcp_client_socket(client_socket);

		indigo_uni_worker_data *worker_data = indigo_safe_malloc(sizeof(indigo_uni_worker_data));
		worker_data->handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
		worker_data->handle->index = next_handle_index();
		worker_data->handle->type = INDIGO_TCP_HANDLE;
		worker_data->handle->fd = client_socket;
		worker_data->handle->log_level = log_level;
		worker_data->data = data;
		if (!start_tcp_worker(worker, worker_data)) {
			indigo_error("Can't create worker thread for connection (%s)", strerror(errno));
		}
	}
	indigo_log_on_level(log_level, "Server stopped on TCP port %d", *port);
#elif defined(INDIGO_WINDOWS)
	SOCKET server_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (server_socket == INVALID_SOCKET) {
		indigo_error("Can't create server socket (%s)", indigo_last_wsa_error());
		return;
	}
	int reuse = 1;
	if (setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, sizeof(reuse)) == SOCKET_ERROR) {
		indigo_error("Can't setsockopt for server socket (%d)",  indigo_last_wsa_error());
		closesocket(server_socket);
		return;
	}
	struct sockaddr_in server_address;
	server_address.sin_family = AF_INET;
	server_address.sin_port = htons((unsigned short)*port);
	server_address.sin_addr.s_addr = htonl(INADDR_ANY);
	int addrlen = sizeof(server_address);
	if (bind(server_socket, (struct sockaddr*)&server_address, addrlen) == SOCKET_ERROR) {
		indigo_error("Can't bind server socket (%d)",  indigo_last_wsa_error());
		closesocket(server_socket);
		return;
	}
	if (getsockname(server_socket, (struct sockaddr*)&server_address, &addrlen) == SOCKET_ERROR) {
		indigo_error("Can't get socket name (%d)",  indigo_last_wsa_error());
		closesocket(server_socket);
		return;
	}
	*port = ntohs(server_address.sin_port);
	if (listen(server_socket, 64) == SOCKET_ERROR) {
		indigo_error("Can't listen on server socket (%d)",  indigo_last_wsa_error());
		closesocket(server_socket);
		return;
	}
	*server_handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
	(*server_handle)->index = next_handle_index();
	(*server_handle)->type = INDIGO_TCP_HANDLE;
	(*server_handle)->sock = server_socket;
	(*server_handle)->log_level = log_level;
	INDIGO_LOG(indigo_log("Server started on TCP port %d", *port));
	if (callback) {
		callback(0, callback_data);
	}
	while (1) {
		struct sockaddr_in client_addr;
		int client_addr_len = sizeof(client_addr);
		SOCKET client_socket = accept(server_socket, (struct sockaddr*)&client_addr, &client_addr_len);
		if (client_socket == INVALID_SOCKET) {
			if (*server_handle == NULL) {
				break;
			}
			indigo_error("Can't accept connection (%d)",  indigo_last_wsa_error());
			continue;
		}
		DWORD recv_timeout = 0;
		if (setsockopt(client_socket, SOL_SOCKET, SO_RCVTIMEO,(const char*)&recv_timeout, sizeof(recv_timeout)) == SOCKET_ERROR) {
			indigo_error("Can't set recv() timeout (%d)",  indigo_last_wsa_error());
			closesocket(client_socket);
			break;
		}
		DWORD send_timeout = 5000;
		if (setsockopt(client_socket, SOL_SOCKET, SO_SNDTIMEO, (const char*)&send_timeout, sizeof(send_timeout)) == SOCKET_ERROR) {
			indigo_error("Can't set send() timeout (%d)",  indigo_last_wsa_error());
			closesocket(client_socket);
			break;
		}
		reuse = 1;
		if (setsockopt(client_socket, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, sizeof(reuse)) == SOCKET_ERROR) {
			indigo_error("Can't setsockopt for server socket (%d)", indigo_last_wsa_error());
			closesocket(client_socket);
			return;
		}
		configure_tcp_client_socket(client_socket);
		indigo_uni_worker_data* worker_data = indigo_safe_malloc(sizeof(indigo_uni_worker_data));
		worker_data->handle = indigo_safe_malloc(sizeof(indigo_uni_handle));
		worker_data->handle->index = next_handle_index();
		worker_data->handle->type = INDIGO_TCP_HANDLE;
		worker_data->handle->sock = client_socket;
		worker_data->handle->log_level = log_level;
		worker_data->data = data;
		if (!start_tcp_worker(worker, worker_data)) {
			indigo_error("Can't create worker thread for connection (%d)",  indigo_last_wsa_error());
		}
	}
#else
#pragma message ("TODO: indigo_uni_open_server_socket()")
#endif
}

static void server_socket_callback(int result, void *data) {
	void (**callback)(int) = data;
	(*callback)(result);
}

void indigo_uni_open_tcp_server_socket(int *port, indigo_uni_handle **server_handle, void (*worker)(indigo_uni_worker_data *), void *data, void (*callback)(int), int log_level) {
	indigo_uni_open_tcp_server_socket_with_callback(port, server_handle, worker, data, callback ? server_socket_callback : NULL, &callback, log_level);
}

#endif

void indigo_uni_set_socket_read_timeout(indigo_uni_handle *handle, long timeout) {
	if (handle->type == INDIGO_TCP_HANDLE || handle->type == INDIGO_UDP_HANDLE) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		struct timeval tv = { .tv_sec = timeout / 1000000L, .tv_usec = timeout % 1000000L };
		if (setsockopt(handle->fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof tv)) {
			handle->last_error = errno;
			indigo_error("%d <- // Failed to set socket read timeout (%s)", handle->index, indigo_uni_strerror(handle));
		} else {
			indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // Set socket read timeout %ld", handle->index, timeout);
		}
#elif defined(INDIGO_WINDOWS)
		DWORD timeout_ms = timeout / 1000;
		if (setsockopt(handle->sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout_ms, sizeof(timeout_ms)) == SOCKET_ERROR) {
			handle->last_error = WSAGetLastError();
			indigo_error("%d <- // Failed to set socket read timeout (%s)", handle->index, indigo_uni_strerror(handle));
		} else {
			indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // Set socket read timeout %ld", handle->index, timeout);
		}
#else
#pragma message ("TODO: indigo_uni_set_socket_read_timeout()")
#endif
	}
}

void indigo_uni_set_socket_write_timeout(indigo_uni_handle *handle, long timeout) {
	if (handle->type == INDIGO_TCP_HANDLE || handle->type == INDIGO_UDP_HANDLE) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		struct timeval tv = { .tv_sec = timeout / 1000000L, .tv_usec = timeout % 1000000L };
		if (setsockopt(handle->fd, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof tv) != 0) {
			handle->last_error = errno;
			indigo_error("%d <- // Failed to set socket write timeout (%s)", handle->index, indigo_uni_strerror(handle));
		} else {
			indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // Set socket write timeout %ld", handle->index, timeout);
		}
#elif defined(INDIGO_WINDOWS)
		DWORD timeout_ms = timeout / 1000;
		if (setsockopt(handle->sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&timeout_ms, sizeof(timeout_ms)) == SOCKET_ERROR) {
			handle->last_error = WSAGetLastError();
			indigo_error("%d <- // Failed to set socket write timeout (%s)", handle->index, indigo_uni_strerror(handle));
		} else {
			indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // Set socket write timeout %ld", handle->index, timeout);
		}
#else
#pragma message ("TODO: indigo_uni_set_socket_write_timeout()")
#endif
	}
}

void indigo_uni_set_socket_nodelay_option(indigo_uni_handle *handle) {
	if (handle->type == INDIGO_TCP_HANDLE) {
		int value = 1;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		if (setsockopt(handle->fd, IPPROTO_TCP, TCP_NODELAY, &value, sizeof(int)) != 0) {
			handle->last_error = errno;
			indigo_error("%d <- // Failed to set socket no delay option (%s)", handle->index, indigo_uni_strerror(handle));
		} else {
			indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // Set socket no delay %d", handle->index, value);
		}
#elif defined(INDIGO_WINDOWS)
		if (setsockopt(handle->sock, IPPROTO_TCP, TCP_NODELAY, (const char *) & value, sizeof(int)) == SOCKET_ERROR) {
			handle->last_error = WSAGetLastError();
			indigo_error("%d <- // Failed to set socket no delay option (%s)", handle->index, indigo_uni_strerror(handle));
		} else {
			indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // Set socket no delay %d", handle->index, value);
		}
#else
#pragma message ("TODO: indigo_uni_set_socket_nodelay_option()")
#endif
	}
}

long indigo_uni_read_available(indigo_uni_handle *handle, void *buffer, long length) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	long bytes_read = read_data(handle, buffer, length);
	if (bytes_read > 0) {
		if (handle->log_level < 0) {
			indigo_log_on_level(-handle->log_level, "%d -> // %ld bytes read", handle->index, bytes_read);
		} else if (handle->log_level & BINARY_LOG) {
			indigo_log_on_level(handle->log_level & 0xFFF & ~BINARY_LOG, "%d -> %s", handle->index, dump_data(buffer, bytes_read));
		} else {
			indigo_log_on_level(handle->log_level & 0xFFF, "%d -> %.*s", handle->index, bytes_read, buffer);
		}
	}
	return bytes_read;
}

long indigo_uni_peek_available(indigo_uni_handle *handle, void *buffer, long length) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	long bytes_read = -1;
	if (handle->type == INDIGO_TCP_HANDLE) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		do {
			bytes_read = recv(handle->fd, buffer, length, MSG_PEEK);
		} while (bytes_read < 0 && errno == EINTR);
		if (bytes_read < 0) {
			handle->last_error = errno;
			indigo_error("%d -> // Failed to peek (%s)", handle->index, indigo_uni_strerror(handle));
		}
#elif defined(INDIGO_WINDOWS)
		bytes_read = recv(handle->sock, buffer, length, MSG_PEEK);
		if (bytes_read < 0) {
			handle->last_error = WSAGetLastError();
			indigo_error("%d -> // Failed to peek (%s)", handle->index, indigo_uni_strerror(handle));
		}
#else
#pragma message ("TODO: indigo_uni_peek_available()")
#endif
	}
	return bytes_read;
}

long indigo_uni_read(indigo_uni_handle *handle, void *buffer, long length) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	if (handle->type == INDIGO_UDP_HANDLE) {
		return indigo_uni_read_available(handle, buffer, length);
	}
	long remaining = length;
	char *pnt = (char *)buffer;
	while (true) {
		long bytes_read = read_data(handle, pnt, remaining);
		if (bytes_read < 0) {
			return -1;
		} else if (bytes_read == 0) {
			return length - remaining;
		}
		remaining -= bytes_read;
		pnt += bytes_read;
		if (remaining == 0) {
			if (handle->log_level < 0) {
				indigo_log_on_level(-handle->log_level, "%d -> // %ld bytes read", handle->index, length);
			} else if (handle->log_level & BINARY_LOG) {
				indigo_log_on_level(handle->log_level & 0xFFF & ~BINARY_LOG, "%d -> %s", handle->index, dump_data(buffer, bytes_read));
			} else {
				indigo_log_on_level(handle->log_level & 0xFFF, "%d -> %.*s", handle->index, length, buffer);
			}
			return length;
		}
	}
}

long indigo_uni_discard(indigo_uni_handle *handle) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	if (handle->type == INDIGO_FILE_HANDLE) {
		return 0;
#if !defined(INDIGO_CLIENT)
	} else if (handle->type == INDIGO_COM_HANDLE) {
		return discard_data(handle);
#endif
	}
	char c;
	long bytes_read = 0;
	while (true) {
		if (indigo_uni_wait_for_data(handle, 10000) <= 0) {
			break;
		}
		if (read_data(handle, &c, 1) <= 0) {
			indigo_error("%d -> // Failed to discard (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
		bytes_read++;
	}
	indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // %ld bytes discarded", handle->index, bytes_read);
	return bytes_read;
}

long indigo_uni_read_section(indigo_uni_handle *handle, char *buffer, long length, const char *terminators, const char *ignore, long timeout) {
	return indigo_uni_read_section2(handle, buffer, length, terminators, ignore, timeout, -1);
}

long indigo_uni_read_section2(indigo_uni_handle *handle, char *buffer, long length, const char *terminators, const char *ignore, long first_byte_timeout, long next_bytes_timeout) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	long bytes_read = 0;
	bool terminated = false;
	long timeout = first_byte_timeout;
	while (bytes_read < length) {
		char c = 0;
		if (timeout >= 0) {
			switch (indigo_uni_wait_for_data(handle, timeout)) {
				case -1:
					return -1;
				case 0:
					if (bytes_read > 0) {
						if (handle->log_level < 0) {
							indigo_log_on_level(-handle->log_level, "%d -> // %ld bytes read", handle->index, bytes_read - 1);
						} else {
							indigo_log_on_level(handle->log_level & 0xFFF, "%d -> %.*s", handle->index, bytes_read, buffer);
						}
					}
					buffer[bytes_read] = 0;
					return bytes_read;
				default:
					break;
			}
		}
		switch (read_data(handle, &c, 1)) {
			case -1:
				return -1;
			case 0:
				if (handle->log_level < 0) {
					indigo_log_on_level(-handle->log_level, "%d -> // %ld bytes read", handle->index, bytes_read - 1);
				} else {
					indigo_log_on_level(handle->log_level & 0xFFF, "%d -> %.*s", handle->index, bytes_read, buffer);
				}
				return 0;
			default:
				break;
		}
		bool ignored = false;
		// Both lists are documented as optional, so NULL means 'nothing to
		// ignore' and 'no terminator', not an empty string the caller has to
		// supply.
		for (const char *s = ignore; s != NULL && *s; s++) {
			if (c == *s) {
				ignored = true;
				break;
			}
		}
		if (!ignored) {
			buffer[bytes_read++] = c;
		}
		for (const char *s = terminators; s != NULL && *s; s++) {
			if (c == *s) {
				terminated = true;
				break;
			}
		}
		if (terminated) {
			break;
		}
		timeout = next_bytes_timeout;
	}
	if (handle->log_level < 0) {
		indigo_log_on_level(-handle->log_level, "%d -> // %ld bytes read", handle->index, bytes_read);
	} else {
		indigo_log_on_level(handle->log_level & 0xFFF, "%d -> %.*s", handle->index, bytes_read, buffer);
	}
	buffer[bytes_read] = 0;
	return bytes_read;
}

int indigo_uni_scanf_line(indigo_uni_handle *handle, const char *format, ...) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	char *buffer = indigo_alloc_large_buffer();
	int count = 0;
	if (indigo_uni_read_line(handle, buffer, INDIGO_BUFFER_SIZE - 1) > 0) {
		va_list args;
		va_start(args, format);
		count = vsscanf(buffer, format, args);
		va_end(args);
	}
	indigo_free_large_buffer(buffer);
	return count;
}

long indigo_uni_write(indigo_uni_handle *handle, const char *buffer, long length) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	if (handle->type == INDIGO_UDP_HANDLE
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
#if !defined(INDIGO_CLIENT)
			|| handle->type == INDIGO_HID_HANDLE
#endif
#endif
			) {
		long bytes_written = write_data(handle, buffer, length);
		if (bytes_written < 0) {
			return -1;
		}
		if (handle->log_level < 0) {
			indigo_log_on_level(-handle->log_level, "%d <- // %ld bytes written", handle->index, bytes_written);
		} else if (handle->log_level & BINARY_LOG) {
			indigo_log_on_level(handle->log_level & 0xFFF & ~BINARY_LOG, "%d <- %s", handle->index, dump_data(buffer, bytes_written));
		} else {
			indigo_log_on_level(handle->log_level & 0xFFF, "%d <- %.*s", handle->index, bytes_written, buffer);
		}
		return bytes_written;
	}
	long remaining = length;
	char *pnt = (char *)buffer;
	while (true) {
		long bytes_written = write_data(handle, pnt, remaining);
		if (bytes_written < 0) {
			return -1;
		} else if (bytes_written == 0) {
			return length - remaining;
		}
		remaining -= bytes_written;
		pnt += bytes_written;
		if (remaining == 0) {
			if (handle->log_level < 0) {
				indigo_log_on_level(-handle->log_level, "%d <- // %ld bytes written", handle->index, length);
			} else if (handle->log_level & BINARY_LOG) {
				indigo_log_on_level(handle->log_level & 0xFFF & ~BINARY_LOG, "%d <- %s", handle->index, dump_data(buffer, bytes_written));
			} else {
				indigo_log_on_level(handle->log_level & 0xFFF, "%d <- %.*s", handle->index, length, buffer);
			}
			return length;
		}
	}
}

static char *format_output(const char *format, va_list args, long *length) {
	char *buffer = indigo_alloc_large_buffer();
	va_list args_copy;
	va_copy(args_copy, args);
	int result = vsnprintf(buffer, INDIGO_BUFFER_SIZE, format, args_copy);
	va_end(args_copy);
	if (result < 0) {
		indigo_free_large_buffer(buffer);
		return NULL;
	}
	if (result >= INDIGO_BUFFER_SIZE) {
		buffer = indigo_safe_realloc(buffer, (size_t)result + 1);
		va_copy(args_copy, args);
		vsnprintf(buffer, (size_t)result + 1, format, args_copy);
		va_end(args_copy);
	}
	*length = result;
	return buffer;
}

long indigo_uni_printf(indigo_uni_handle *handle, const char *format, ...) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	if (strchr(format, '%')) {
		va_list args;
		va_start(args, format);
		long length;
		char *buffer = format_output(format, args, &length);
		va_end(args);
		if (buffer == NULL) {
			return -1;
		}
		long result = indigo_uni_write(handle, buffer, length);
		indigo_free_large_buffer(buffer);
		return result;
	} else {
		return indigo_uni_write(handle, format, (long)strlen(format));
	}
}

long indigo_uni_vprintf(indigo_uni_handle *handle, const char *format, va_list args) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	if (strchr(format, '%')) {
		long length;
		char *buffer = format_output(format, args, &length);
		if (buffer == NULL) {
			return -1;
		}
		long result = indigo_uni_write(handle, buffer, length);
		indigo_free_large_buffer(buffer);
		return result;
	} else {
		return indigo_uni_write(handle, format, (long)strlen(format));
	}
}

long indigo_uni_vtprintf(indigo_uni_handle *handle, const char *format, va_list args, char *terminator) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return -1;
	}
	long result;
	if (strchr(format, '%')) {
		long length;
		char *buffer = format_output(format, args, &length);
		if (buffer == NULL) {
			return -1;
		}
		result = indigo_uni_write(handle, buffer, length);
		indigo_free_large_buffer(buffer);
	} else {
		result = indigo_uni_write(handle, format, (long)strlen(format));
	}
	if (result >= 0) {
		indigo_log_levels saved = handle->log_level;
		handle->log_level = INDIGO_LOG_NONE;
		result += indigo_uni_write(handle, terminator, (long)strlen(terminator));
		handle->log_level = saved;
	}
	return result;
}

long indigo_uni_seek(indigo_uni_handle *handle, long position, int whence) {
	if (handle->type == INDIGO_FILE_HANDLE) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		long result = lseek(handle->fd, position, whence);
#elif defined(INDIGO_WINDOWS)
		long result = _lseek((int)handle->fd, position, whence);
#else
#pragma message ("TODO: indigo_uni_seek()")
#endif
		if (result < 0) {
			handle->last_error = errno;
			indigo_error("%d <- // Failed to seek (%s)", handle->index, indigo_uni_strerror(handle));
			return -1;
		}
		return result;
	}
	return -1;
}

bool indigo_uni_lock_file(indigo_uni_handle *handle) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return false;
	}
	if (handle->type == INDIGO_FILE_HANDLE) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		static struct flock lock;
		lock.l_type = F_WRLCK;
		lock.l_start = 0;
		lock.l_whence = SEEK_SET;
		lock.l_len = 0;
		lock.l_pid = getpid();
		int ret = fcntl(handle->fd, F_SETLK, &lock);
		if (ret == -1) {
			handle->last_error = errno;
			indigo_error("%d <- // Failed to lock %s", handle->index, indigo_uni_strerror(handle));
			return false;
		}
#elif defined(INDIGO_WINDOWS)
		HANDLE hFile = (HANDLE)_get_osfhandle(handle->fd);
		if (hFile == INVALID_HANDLE_VALUE) {
			handle->last_error = GetLastError();
			indigo_error("%d <- // Failed to lock %s", handle->index, indigo_uni_strerror(handle));
			return false;
		}
		if (!LockFile(hFile, 0, 0, MAXDWORD, MAXDWORD)) {
			handle->last_error = GetLastError();
			indigo_error("%d <- // Failed to lock %s", handle->index, indigo_uni_strerror(handle));
			return false;
		}
#else
#pragma message ("TODO: indigo_uni_lock_file()")
#endif
		indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // locked", handle->index);
		return true;
	}
	return false;
}

bool indigo_uni_is_valid(indigo_uni_handle *handle) {
	if (handle != NULL) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		if (handle->type == INDIGO_COM_HANDLE) {
			int status;
			if (ioctl(handle->fd, TIOCMGET, &status) != -1) {
				return true;
			}
			// TIOCMGET fails for two unrelated reasons. A device that has gone away answers EIO,
			// ENODEV, ENXIO or EBADF, and that really is a lost connection. A terminal that has no
			// modem lines at all answers ENOTTY and is perfectly usable: that is every
			// pseudo-terminal, which is what the host side serial simulators are built on. Measured
			// on both platforms, a pseudo-terminal slave answers ENOTTY, so only that one errno is
			// exempt here. This used to be a macOS-only exemption matching that platform's own
			// "/dev/ttys" pseudo-terminal names, which left the Linux "/dev/pts" ones reported as
			// disconnected at the first command, failing every PTY backed simulator test of a driver
			// that validates its handle.
			if (errno == ENOTTY) {
#if defined(INDIGO_MACOS)
				// A pseudo-terminal with its other side closed answers EIO on Linux, but still ENOTTY on macOS. Only poll()
				// tells it from an open one there, and only when it is asked for input.
				struct pollfd hangup = { handle->fd, POLLIN, 0 };
				return poll(&hangup, 1, 0) <= 0 || (hangup.revents & POLLHUP) == 0;
#else
				return true;
#endif
			}
		} else if (handle->type == INDIGO_TCP_HANDLE) {
			int result = (int)send(handle->fd, NULL, 0, MSG_NOSIGNAL);
			if (!(result < 0 && (errno == EPIPE || errno == ECONNRESET))) {
				return true;
			}
		}
#elif defined(INDIGO_WINDOWS)
#if !defined(INDIGO_CLIENT)
		if (handle->type == INDIGO_COM_HANDLE) {
			COMSTAT stat;
			DWORD errors;
			if (ClearCommError(handle->com, &errors, &stat)) {
				return true;
			}
		} else
#endif
		if (handle->type == INDIGO_TCP_HANDLE) {
			int result = send(handle->sock, NULL, 0, 0);
			if (result == SOCKET_ERROR) {
				int err = WSAGetLastError();
				if (err == WSAEWOULDBLOCK) {
					return true;
				}
			} else {
				return true;
			}
		}
#else
#pragma message ("TODO: indigo_uni_is_valid()")
#endif
	}
	indigo_error("%d <- // Lost connection", handle->index);
	return false;
}

bool indigo_uni_is_connection_lost(indigo_uni_handle *handle) {
	if (handle == NULL || handle->type == INDIGO_FILE_HANDLE) {
		return false;
	}
	if (handle->last_error != 0 || !indigo_uni_is_valid(handle)) {
		return true;
	}
	if (handle->type == INDIGO_TCP_HANDLE) {
		// a connection the peer closed is readable at once and a peek finds the end of the stream
		char c;
		long count = -1;
		fd_set readout;
		FD_ZERO(&readout);
		struct timeval tv = { 0, 0 };
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		FD_SET(handle->fd, &readout);
		if (select(handle->fd + 1, &readout, NULL, NULL, &tv) > 0) {
			do {
				count = recv(handle->fd, &c, 1, MSG_PEEK);
			} while (count < 0 && errno == EINTR);
		}
#elif defined(INDIGO_WINDOWS)
		FD_SET(handle->sock, &readout);
		if (select(0, &readout, NULL, NULL, &tv) > 0) {
			count = recv(handle->sock, &c, 1, MSG_PEEK);
		}
#endif
		if (count == 0) {
			indigo_error("%d <- // Connection closed", handle->index);
			return true;
		}
	}
	return false;
}

void indigo_uni_kill_socket(indigo_uni_handle *handle) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return;
	}
	if (handle->type == INDIGO_TCP_HANDLE || handle->type == INDIGO_UDP_HANDLE) {
		struct linger ling;
		ling.l_onoff = 1;
		ling.l_linger = 1;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		// Set linger option to avoid TIME_WAIT state
		setsockopt(handle->fd, SOL_SOCKET, SO_LINGER, &ling, sizeof(ling));
		shutdown(handle->fd, SHUT_RDWR);
#elif defined(INDIGO_WINDOWS)
		setsockopt(handle->sock, SOL_SOCKET, SO_LINGER, (const char*)&ling, sizeof(ling));
		shutdown(handle->sock, SD_BOTH);
#else
#pragma message ("TODO: indigo_uni_kill_socket()")
#endif
		indigo_log_on_level(handle->log_level & 0xFFF, "%d <- // Connection killed", handle->index);
	}
}

void indigo_uni_close(indigo_uni_handle **handle) {
	if (handle == NULL) {
		// indigo_error("%s used with NULL handle", __FUNCTION__);
		return;
	}
	if (*handle) {
		indigo_uni_handle *copy = *handle;
		*handle = NULL;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
#if !defined(INDIGO_CLIENT)
		// hid_device shares the union with fd, so a HID handle must not reach the descriptor cleanup below
		if (copy->type == INDIGO_HID_HANDLE ) {
			hid_close((hid_device *)copy->hid_device);
		} else
#endif
		{
			if (copy->type == INDIGO_COM_HANDLE) {
				// Release the exclusive claim of the open: a Linux pseudo-terminal keeps TIOCEXCL after its
				// last descriptor is closed while the other end stays open, and refuses the next open with EBUSY.
				ioctl(copy->fd, TIOCNXCL);
			}
			if (copy->type != INDIGO_FILE_HANDLE) {
				// Set linger option to avoid TIME_WAIT state
				struct linger ling;
				ling.l_onoff = 1;
				ling.l_linger = 1;
				setsockopt(copy->fd, SOL_SOCKET, SO_LINGER, &ling, sizeof(ling));
				shutdown(copy->fd, SHUT_RDWR);
			}
			close(copy->fd);
		}
#elif defined(INDIGO_WINDOWS)
#if !defined(INDIGO_CLIENT)
		if (copy->type == INDIGO_HID_HANDLE ) {
			hid_close((hid_device *)copy->hid_device);
		} else
#endif
		if (copy->type == INDIGO_FILE_HANDLE) {
			_close(copy->fd);
#if !defined(INDIGO_CLIENT)
		} else if (copy->type == INDIGO_COM_HANDLE) {
			CloseHandle(copy->com);
#endif
		} else if (copy->type == INDIGO_TCP_HANDLE || copy->type == INDIGO_UDP_HANDLE) {
			struct linger ling;
			ling.l_onoff = 1;
			ling.l_linger = 1;
			setsockopt(copy->sock, SOL_SOCKET, SO_LINGER, (const char*)&ling, sizeof(ling));
			shutdown(copy->sock, SD_BOTH);
			closesocket(copy->sock);
		}
#else
#pragma message ("TODO: indigo_uni_close()")
#endif
		indigo_log_on_level((copy)->log_level, "%d <- // Closed", (copy)->index);
		indigo_safe_free(copy);
	}
}
	

const char* indigo_uni_home_folder(void) {
	static char home_folder[512] = { 0 };
	if (home_folder[0] == 0) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		snprintf(home_folder, sizeof(home_folder), "%s", getenv("HOME"));
#elif defined(INDIGO_WINDOWS)
		const char* userprofile = getenv("USERPROFILE");
		if (userprofile) {
			snprintf(home_folder, sizeof(home_folder), "%s", userprofile);
		} else {
			snprintf(home_folder, sizeof(home_folder), "C:\\Users\\Default");
		}
#else
#pragma message ("TODO: indigo_uni_home_folder()")
#endif
	}
	return home_folder;
}

const char *indigo_uni_config_folder(void) {
	static char config_folder[512] = { 0 };
	if (config_folder[0] == 0) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
		snprintf(config_folder, sizeof(config_folder), "%s/.indigo", getenv("HOME"));
#elif defined(INDIGO_WINDOWS)
		const char* appdata = getenv("APPDATA");
		if (appdata) {
			snprintf(config_folder, sizeof(config_folder), "%s\\indigo", appdata);
		} else {
			const char* userprofile = getenv("USERPROFILE");
			if (userprofile) {
				snprintf(config_folder, sizeof(config_folder), "%s\\.indigo", userprofile);
			} else {
				snprintf(config_folder, sizeof(config_folder), "C:\\Users\\Default\\.indigo");
			}
		}
#else
#pragma message ("TODO: indigo_uni_config_folder()")
#endif
	}
	return config_folder;
}

bool indigo_uni_sync_file(indigo_uni_handle *handle) {
	if (!handle || handle->type != INDIGO_FILE_HANDLE) {
		return false;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	return fsync(handle->fd) == 0;
#elif defined(INDIGO_WINDOWS)
	return _commit(handle->fd) == 0;
#else
	return false;
#endif
}

bool indigo_uni_replace_file(const char *temporary_path, const char *destination_path) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	return rename(temporary_path, destination_path) == 0;
#elif defined(INDIGO_WINDOWS)
	return MoveFileExA(temporary_path, destination_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
	return false;
#endif
}

bool indigo_uni_mkdir(const char *path) {
	char temp[PATH_MAX];
	snprintf(temp, sizeof(temp), "%s", path);
	char *p = temp;
#if defined(INDIGO_WINDOWS)
	if (strlen(p) > 2 && p[1] == ':') {
		p += 2;
	}
#endif
	if (*p == INDIGO_PATH_SEPATATOR || *p == '/') {
		*p++ = INDIGO_PATH_SEPATATOR;
	}
	for (; *p; p++) {
		if (*p == INDIGO_PATH_SEPATATOR || *p == '/') {
			// p > temp here, a leading separator is consumed above; a repeated separator adds no level
			if (p[-1] != INDIGO_PATH_SEPATATOR) {
				*p = '\0';
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
				if (mkdir(temp, 0777) != 0 && errno != EEXIST) {
					return false;
				}
#elif defined(INDIGO_WINDOWS)
				if (_mkdir(temp) != 0 && errno != EEXIST) {
					return false;
				}
#else
#pragma message ("TODO: indigo_uni_mkdir()")
#endif
			}
			// the for statement advances p, so the separator is restored in place
			*p = INDIGO_PATH_SEPATATOR;
		}
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	if (mkdir(temp, 0777) != 0 && errno != EEXIST) {
		return false;
	}
#elif defined(INDIGO_WINDOWS)
	if (_mkdir(temp) != 0 && errno != EEXIST) {
		return false;
	}
#else
#pragma message ("TODO: indigo_uni_mkdir()")
#endif
	return true;
}

bool indigo_uni_remove(const char *path) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	if (unlink(path) == 0) {
		return true;
	}
#elif defined(INDIGO_WINDOWS)
	if (_unlink(path) == 0) {
		return true;
	}
#else
#pragma message ("TODO: indigo_uni_remove()")
#endif
	return false;
}

bool indigo_uni_rmdir(const char *path) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	return rmdir(path) == 0;
#elif defined(INDIGO_WINDOWS)
	return _rmdir(path) == 0;
#else
#pragma message ("TODO: indigo_uni_rmdir()")
	return false;
#endif
}

bool indigo_uni_is_readable(const char *path) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	if (access(path, R_OK) == 0) {
		return true;
	}
#elif defined(INDIGO_WINDOWS)
	if (_access(path, 4) == 0) {
		return true;
	}
#else
#pragma message ("TODO: indigo_uni_is_readable()")
#endif
	return false;
}

bool indigo_uni_is_writable(const char *path) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	if (access(path, W_OK) == 0) {
		return true;
	}
#elif defined(INDIGO_WINDOWS)
	if (_access(path, 2) == 0) {
		return true;
	}
#else
#pragma message ("TODO: indigo_uni_is_writable()")
#endif
	return false;
}

static bool uni_path_exists(const char *path, bool *is_directory) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	struct stat st;
	if (stat(path, &st) != 0) {
		return false;
	}
	*is_directory = S_ISDIR(st.st_mode);
	return true;
#elif defined(INDIGO_WINDOWS)
	DWORD attributes = GetFileAttributesA(path);
	if (attributes == INVALID_FILE_ATTRIBUTES) {
		return false;
	}
	*is_directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
	return true;
#else
#pragma message ("TODO: indigo_uni_is_creatable()")
	return false;
#endif
}

bool indigo_uni_is_creatable(const char *path) {
	char temp[PATH_MAX];
	snprintf(temp, sizeof(temp), "%s", path);
	size_t root = 0;
#if defined(INDIGO_WINDOWS)
	if (temp[0] != '\0' && temp[1] == ':') {
		root = 2;
	}
#endif
	if (temp[root] == INDIGO_PATH_SEPATATOR || temp[root] == '/') {
		root++;
	}
	size_t length = strlen(temp);
	while (true) {
		// the part of the path above the root is stripped of trailing separators
		while (length > root && (temp[length - 1] == INDIGO_PATH_SEPATATOR || temp[length - 1] == '/')) {
			temp[--length] = '\0';
		}
		if (length == 0) {
			// a relative path with nothing left is relative to the current folder
			return indigo_uni_is_writable(".");
		}
		bool is_directory = false;
		if (uni_path_exists(temp, &is_directory)) {
			return is_directory && indigo_uni_is_writable(temp);
		}
		if (length <= root) {
			return false;
		}
		while (length > root && temp[length - 1] != INDIGO_PATH_SEPATATOR && temp[length - 1] != '/') {
			temp[--length] = '\0';
		}
	}
}

const void *indigo_uni_map_file(const char *path, size_t *size) {
	*size = 0;
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		indigo_error("Failed to open %s (%s)", path, strerror(errno));
		return NULL;
	}
	struct stat st;
	if (fstat(fd, &st) != 0 || st.st_size <= 0) {
		indigo_error("Failed to get the size of %s", path);
		close(fd);
		return NULL;
	}
	void *address = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
	// the mapping stays valid after the file is closed
	close(fd);
	if (address == MAP_FAILED) {
		indigo_error("Failed to map %s (%s)", path, strerror(errno));
		return NULL;
	}
	*size = (size_t)st.st_size;
	return address;
#elif defined(INDIGO_WINDOWS)
	HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE) {
		indigo_error("Failed to open %s (%s)", path, indigo_last_windows_error());
		return NULL;
	}
	LARGE_INTEGER file_size;
	if (!GetFileSizeEx(file, &file_size) || file_size.QuadPart <= 0) {
		indigo_error("Failed to get the size of %s", path);
		CloseHandle(file);
		return NULL;
	}
	HANDLE mapping = CreateFileMappingA(file, NULL, PAGE_READONLY, 0, 0, NULL);
	CloseHandle(file);
	if (mapping == NULL) {
		indigo_error("Failed to map %s (%s)", path, indigo_last_windows_error());
		return NULL;
	}
	void *address = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
	// the view stays valid after the mapping handle is closed
	CloseHandle(mapping);
	if (address == NULL) {
		indigo_error("Failed to map %s (%s)", path, indigo_last_windows_error());
		return NULL;
	}
	*size = (size_t)file_size.QuadPart;
	return address;
#else
#pragma message ("TODO: indigo_uni_map_file()")
	return NULL;
#endif
}

void indigo_uni_unmap_file(const void *address, size_t size) {
	if (address == NULL) {
		return;
	}
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	munmap((void *)address, size);
#elif defined(INDIGO_WINDOWS)
	UnmapViewOfFile(address);
#else
#pragma message ("TODO: indigo_uni_unmap_file()")
#endif
}

char* indigo_uni_realpath(const char* path, char *resolved_path) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	return realpath(path, resolved_path);
#elif defined(INDIGO_WINDOWS)
	return _fullpath(resolved_path, path, MAX_PATH);
#else
#pragma message ("TODO: indigo_uni_realpath()")
#endif
}

char *indigo_uni_basename(const char *path) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	return basename((char *)path);
#elif defined(INDIGO_WINDOWS)
	char drive[_MAX_DRIVE];
	char dir[_MAX_DIR];
	char fname[_MAX_FNAME];
	char ext[_MAX_EXT];
	static char result[_MAX_FNAME + _MAX_EXT] = { 0 };
	if (_splitpath_s(path, drive, sizeof(drive), dir, sizeof(dir), fname, sizeof(fname), ext, sizeof(ext)) == 0) {
		snprintf(result, sizeof(result), "%s%s", fname, ext);
	}
	return result;
#else
#pragma message ("TODO: indigo_uni_basename()")
#endif
}

char *indigo_uni_getcwd() {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	return getcwd(NULL, 0);
#elif defined(INDIGO_WINDOWS)
	return _getcwd(NULL, 0);
#else
#pragma message ("TODO: indigo_uni_getcwd()")
#endif
}

int indigo_uni_scandir(const char* folder, char ***list, bool (*filter)(const char *)) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	int result = -1;
	struct dirent **entries;
	int count = scandir(folder, &entries, NULL, alphasort);
	if (count >= 0) {
		result = 0;
		*list = (char **)indigo_safe_malloc(sizeof(const char *) * count);
		for (int i = 0; i < count; i++) {
			if (filter == NULL || filter(entries[i]->d_name)) {
				(*list)[result++] = strdup(entries[i]->d_name);
			}
			indigo_safe_free(entries[i]);
		}
		indigo_safe_free(entries);
	}
	return result;
#elif defined(INDIGO_WINDOWS)
	WIN32_FIND_DATAA findFileData;
	HANDLE hFind = INVALID_HANDLE_VALUE;
	char searchPath[MAX_PATH];
	int result = 0;
	*list = NULL;
	snprintf(searchPath, MAX_PATH, "%s\\*", folder);
	hFind = FindFirstFileA((LPCSTR)searchPath, &findFileData);
	if (hFind == INVALID_HANDLE_VALUE) {
		return -1;
	}
	int list_size = 10;
	*list = (char**)indigo_safe_malloc(sizeof(char*) * list_size);
	do {
		if (filter == NULL || filter((const char *)findFileData.cFileName)) {
			if (result >= list_size) {
				list_size *= 2;
				*list = (char**)indigo_safe_realloc(*list, sizeof(char*) * list_size);
			}
			(*list)[result++] = _strdup((const char *)findFileData.cFileName);
		}
	} while (FindNextFileA(hFind, &findFileData) != 0);

	FindClose(hFind);
	return result;
#else
#pragma message ("TODO: indigo_uni_basename()")
#endif
}

// 1 for a file or a link to a file, 2 for a folder that is not a link, 0 for anything else
static int uni_tree_entry_type(const char *path) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	struct stat st;
	if (lstat(path, &st) != 0) {
		return 0;
	}
	if (S_ISDIR(st.st_mode)) {
		return 2;
	}
	if (S_ISLNK(st.st_mode) && stat(path, &st) != 0) {
		return 0;
	}
	return S_ISREG(st.st_mode) ? 1 : 0;
#elif defined(INDIGO_WINDOWS)
	DWORD attributes = GetFileAttributesA(path);
	if (attributes == INVALID_FILE_ATTRIBUTES) {
		return 0;
	}
	if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
		return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) ? 0 : 2;
	}
	return 1;
#else
#pragma message ("TODO: uni_tree_entry_type()")
	return 0;
#endif
}

// root ends with a separator, relative is empty or a relative folder path ending with '/'
static bool uni_scandir_tree(const char *root, const char *relative, bool (*filter)(const char *), int depth, int max_depth, int max_count, char ***list, int *count, int *size) {
	char folder[PATH_MAX];
	if (snprintf(folder, sizeof(folder), "%s%s", root, relative) >= (int)sizeof(folder)) {
		return false;
	}
	char **names;
	int name_count = indigo_uni_scandir(folder, &names, NULL);
	if (name_count < 0) {
		return false;
	}
	int *types = indigo_safe_malloc(sizeof(int) * (name_count + 1));
	char path[PATH_MAX];
	for (int i = 0; i < name_count; i++) {
		types[i] = 0;
		if (strcmp(names[i], ".") && strcmp(names[i], "..") && snprintf(path, sizeof(path), "%s%s", folder, names[i]) < (int)sizeof(path)) {
			types[i] = uni_tree_entry_type(path);
		}
	}
	for (int i = 0; i < name_count && *count < max_count; i++) {
		if (types[i] == 1 && (filter == NULL || filter(names[i])) && snprintf(path, sizeof(path), "%s%s", relative, names[i]) < (int)sizeof(path)) {
			if (*count >= *size) {
				*size = *size ? 2 * *size : 64;
				*list = indigo_safe_realloc(*list, sizeof(char *) * *size);
			}
			(*list)[(*count)++] = indigo_safe_malloc_copy(strlen(path) + 1, path);
		}
	}
	for (int i = 0; i < name_count && *count < max_count && depth < max_depth; i++) {
		if (types[i] == 2 && *names[i] != '.' && snprintf(path, sizeof(path), "%s%s/", relative, names[i]) < (int)sizeof(path)) {
			uni_scandir_tree(root, path, filter, depth + 1, max_depth, max_count, list, count, size);
		}
	}
	for (int i = 0; i < name_count; i++) {
		indigo_safe_free(names[i]);
	}
	indigo_safe_free(names);
	indigo_safe_free(types);
	return true;
}

int indigo_uni_scandir_tree(const char *folder, char ***list, bool (*filter)(const char *), int max_depth, int max_count) {
	char root[PATH_MAX];
	size_t length = strlen(folder);
	*list = NULL;
	if (length == 0 || length + 2 > sizeof(root)) {
		return -1;
	}
	strcpy(root, folder);
	if (root[length - 1] != INDIGO_PATH_SEPATATOR && root[length - 1] != '/') {
		root[length] = INDIGO_PATH_SEPATATOR;
		root[length + 1] = '\0';
	}
	int count = 0, size = 0;
	if (!uni_scandir_tree(root, "", filter, 0, max_depth, max_count, list, &count, &size)) {
		return -1;
	}
	return count;
}

void indigo_uni_compress(char *name, char *in_buffer, unsigned in_size, unsigned char *out_buffer, unsigned *out_size) {
	z_stream defstream;
	defstream.zalloc = Z_NULL;
	defstream.zfree = Z_NULL;
	defstream.opaque = Z_NULL;
	defstream.avail_in = in_size;
	defstream.next_in = (Bytef *)in_buffer;
	defstream.avail_out = *out_size;
	defstream.next_out = (Bytef *)out_buffer;
	gz_header header = { 0 };
	header.name = (Bytef *)name;
	header.comment = Z_NULL;
	header.extra = Z_NULL;
	int r = deflateInit2(&defstream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 9, Z_DEFAULT_STRATEGY);
	if (r != Z_OK) {
		*out_size = 0;
		return;
	}
	r = deflateSetHeader(&defstream, &header);
	if (r == Z_OK) {
		r = deflate(&defstream, Z_FINISH);
	}
	// only Z_STREAM_END means the whole gzip stream fits the output buffer, anything else is an incomplete stream
	bool complete = r == Z_STREAM_END;
	r = deflateEnd(&defstream);
	if (complete && r == Z_OK) {
		*out_size = (unsigned)((unsigned char *)defstream.next_out - (unsigned char *)out_buffer);
	} else {
		*out_size = 0;
	}
}

void indigo_uni_decompress(char *in_buffer, unsigned in_size, unsigned char *out_buffer, unsigned *out_size) {
	z_stream infstream;
	infstream.zalloc = Z_NULL;
	infstream.zfree = Z_NULL;
	infstream.opaque = Z_NULL;
	infstream.avail_in = in_size;
	infstream.next_in = (Bytef *)in_buffer;
	infstream.avail_out = *out_size;
	infstream.next_out = (Bytef *)out_buffer;
	int r = inflateInit2(&infstream, MAX_WBITS + 16);
	if (r == Z_OK) {
		r = inflate(&infstream, Z_NO_FLUSH);
	}
	if (r >= 0) {
		r = inflateEnd(&infstream);
	}
	if (r >= 0) {
		*out_size = (unsigned)((unsigned char *)infstream.next_out - (unsigned char *)out_buffer);
	} else {
		*out_size = 0;
	}
}

void indigo_gmtime(time_t* seconds, struct tm* tm) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	gmtime_r(seconds, tm);
#elif defined(INDIGO_WINDOWS)
	gmtime_s(tm, seconds);
#else
#pragma message ("TODO: indigo_gmtime()")
#endif
}

time_t indigo_timegm(struct tm* tm) {
#if defined(INDIGO_LINUX) || defined(INDIGO_MACOS)
	return timegm(tm);
#elif defined(INDIGO_WINDOWS)
	return _mkgmtime(tm);
#else
#pragma message ("TODO: indigo_timegm()")
#endif
}

bool indigo_resolve_host(char *buffer, int *family) {
	struct addrinfo hints, *res;
	void *addr;
	char ipstr[INET6_ADDRSTRLEN];
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(buffer, NULL, &hints, &res) != 0 || res == NULL) {
		indigo_error("Failed to resolve host name %s", buffer);
		return false;
	}
	for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
		if (p->ai_family == AF_INET) {
			struct sockaddr_in *ipv4 = (struct sockaddr_in *)p->ai_addr;
			addr = &(ipv4->sin_addr);
			inet_ntop(p->ai_family, addr, ipstr, sizeof ipstr);
			indigo_log("Host name %s resolved to IP4 address %s", buffer, ipstr);
			strcpy(buffer, ipstr);
			*family = AF_INET;
			freeaddrinfo(res);
			return true;
		}
	}
	for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
		if (p->ai_family == AF_INET6) {
			struct sockaddr_in6 *ipv6 = (struct sockaddr_in6 *)p->ai_addr;
			addr = &(ipv6->sin6_addr);
			inet_ntop(p->ai_family, addr, ipstr, sizeof ipstr);
			indigo_log("Host name %s resolved to IP6 address %s", buffer, ipstr);
			strcpy(buffer, ipstr);
			*family = AF_INET6;
			freeaddrinfo(res);
			return true;
		}
	}
	freeaddrinfo(res);
	indigo_error("Failed to resolve host name %s", buffer);
	return false;
}

void indigo_rename_thread(char *format, ...) {
#if defined(INDIGO_LINUX)
	if (syscall(SYS_gettid) == getpid()) {
		return;
	}
#elif defined(INDIGO_MACOS)
	if (pthread_main_np()) {
		return;
	}
#endif
	char name[256];
	va_list args;
	va_start(args, format);
	vsnprintf(name, sizeof(name), format, args);
	va_end(args);
#if defined(INDIGO_LINUX)
	pthread_setname_np(pthread_self(), name);
#elif defined(INDIGO_MACOS)
	pthread_setname_np(name);
#endif
}
