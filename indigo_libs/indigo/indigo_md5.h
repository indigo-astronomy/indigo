// Copyright (c) 2022-2026 CloudMakers, s. r. o.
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

// Refactored fromhttps://github.com/Zunawe/md5-c

// version history
// 2.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO MD5 implementation
 \file indigo_md5.h
 */

#ifndef indigo_md5_h
#define indigo_md5_h

#include <stdint.h>
#include <stdbool.h>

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

#define INDIGO_PARTIAL_MD5_LEN 4096
#define INDIGO_FILES_MD5_LEN 10240

INDIGO_EXTERN void indigo_md5(char digest[33], const void *data, const long length);
INDIGO_EXTERN void indigo_md5_partial(char digest[33], const void *data, const long data_length, const long use_length);
INDIGO_EXTERN void indigo_md5_file_partial(char digest[33], FILE *file, const long use_length);

/** MD5 of the first use_length bytes of the file at path, or of the whole file when it is shorter.
 The file is opened with indigo_uni_open_file() and read in chunks. On success digest receives 32 lower-case
 hex digits and, when size is not NULL, *size the size of the file; returns false and leaves digest and size
 unchanged when the file can't be opened, read or its size determined.
 */
INDIGO_EXTERN bool indigo_md5_path_partial(char digest[33], const char *path, const long use_length, long long *size);

#ifdef __cplusplus
}
#endif

#endif /* indigo_md5_h */
