# Design: HTTP download of saved images and logs through the server (/files)

Ticket: 23672e1b-dfcb-407b-9f19-a152b0bc074e
Date: 10.12.2026 (revision 2, after the owner's review of revision 1)
Inputs: the ticket description; the owner decisions of 2026-12-10 (ticket note), which override the description where they differ (10 kB md5, TAB separator, URL matching, security, locking, Windows paths, documentation); and the owner decisions on revision 1 (section 8).

## 1. Summary

A process that runs the INDIGO TCP server keeps a list of downloadable files in the configuration folder. Code that finishes writing a file registers it with `indigo_start_serving(prefix, path)`. This is the CCD base driver for every saved image or video and the guider agent for its log. Before such code re-creates a file that already exists, it withdraws the file's record with `indigo_stop_serving()`. The server publishes the list under `/files`, where clients can download registered files (with an `If-None-Match` check) and delete them. Nothing is served that is not registered, and nothing is served outside the registered prefix.

Changed files (product commit):

| File | Change |
| --- | --- |
| `indigo_libs/indigo/indigo_server_tcp.h` | declarations of `indigo_start_serving()` / `indigo_stop_serving()` |
| `indigo_libs/indigo_server_tcp.c` | list file management, `/files` handling (GET, DELETE, 405), DELETE dispatcher branch, start-time list name |
| `indigo_libs/indigo_ccd_driver.c` | withdrawal before re-creating an existing file, registration after every successful local save, incl. AVI/SER at stream finalization |
| `indigo_drivers/agent_guider/indigo_agent_guider.c` | withdrawal before re-creating an existing log, registration after the log is closed; `DRIVER_VERSION` 0x03000044 -> 0x03000045 |
| `indigo_docs/SERVER_FILE_ACCESS.md` (new) | protocol documentation |
| `indigo_docs/CCD_DRIVER_SAVED_IMAGES.md`, `indigo_docs/PROTOCOLS.md` | one-line pointer to the new document each |
| `indigo_test/integration/test_server_files.c` (new) | HTTP and list tests, CCD registration tests |
| `indigo_test/integration/test_agent_guider.c` | guiding log registration case |
| `indigo_test/Makefile` | rule and `INTEGRATION_TESTS` entry for `test_server_files` |
| `indigo.xcodeproj/project.pbxproj` | the two new files in their existing groups (`indigo_docs`, `indigo_test/integration`) |

`indigo_docs/PROPERTIES.md` needs no change, because no property is added, removed or changed. `MIGRATION_STATUS.md` and README files need no change.

## 2. Public API

Placement: `indigo_libs/indigo/indigo_server_tcp.h`, implemented in `indigo_libs/indigo_server_tcp.c`. That file is part of `libindigo` (static and shared), which every driver and agent already links. The guider already includes this header for `indigo_server_add_file_resource()`; the CCD base driver adds `#include <indigo/indigo_server_tcp.h>`. Windows exports use the header's existing `INDIGO_EXTERN` pattern. `indigo.def` holds no symbol list and needs no change.

```c
/** Register a closed file for download through /files. path is relative to prefix; the file is prefix + path
 * (a '/' is inserted when prefix does not end with a separator). An existing record for the same prefix and path
 * is replaced. Returns false when no TCP server runs in this process, on invalid arguments or on I/O failure.
 */
INDIGO_EXTERN bool indigo_start_serving(const char *prefix, const char *path);

/** Remove the record for prefix and path. Returns true when a record was removed.
 */
INDIGO_EXTERN bool indigo_stop_serving(const char *prefix, const char *path);
```

### 2.1 How the library knows the list file and whether it runs inside a server

`indigo_server_tcp.c` keeps `static char files_list_path[PATH_MAX]` (empty means no server in this process), guarded by `files_list_mutex`.

- `indigo_server_start()` passes a new internal `server_socket_callback(int count)` to `indigo_uni_open_tcp_server_socket()` instead of `server_callback`.
  - `indigo_uni_open_tcp_server_socket()` stores the bound port in `indigo_server_tcp_port` before its first callback, so the port is known when the wrapper first runs.
  - On its first invocation after each start, the wrapper computes the list name.
  - It always forwards to `server_callback(count)`, so existing behavior is unchanged.
- Name of the list file:
  - `<indigo_uni_config_folder()>/files.list` when `indigo_is_ephemeral_port` is true or the bound port is 7624;
  - `<config folder>/files_<port>.list` otherwise.
  - If the configuration folder is missing, `indigo_uni_mkdir()` creates it on the first write.
- The name stays set after `indigo_server_shutdown()`. A file closed during shutdown (stream finalization, guider detach) is therefore still recorded. Records survive the restart (decision 7) and are served by the next server on the same port.
- In these cases both functions return false and log at debug level (drivers outside the server process are not supported, decision 8):
  - before the server listens (drivers attach before `indigo_server_start()`);
  - in a process without a server: client applications, `indigo_tools`, or a driver running as a separate process.
- Several ephemeral-port servers sharing `files.list` are out of scope (decision 7), so there is no cross-process locking.

## 3. List file

### 3.1 Format

The list is UTF-8 text with one LF-terminated record per line and TAB-separated fields:

```
<prefix>\t<path>\t<size>\t<md5>\n
```

- `prefix`: as passed by the caller, after separator normalization (3.3). Example: `/Users/peter/indigo_image_cache/`.
- `path`: relative to the prefix, with `/` separators. Example: `M31_0001.fits`.
- `size`: decimal byte size at registration (`long long`).
- `md5`: 32 lower-case hex digits (decision 2).
  - It is the MD5 of the first 10240 bytes of the file, or of the whole file when it is shorter.
  - It is computed with the existing `indigo_md5()` over a 10240-byte buffer filled with `indigo_uni_open_file()` / `indigo_uni_read_available()`.
  - The constant `FILES_MD5_LENGTH 10240` is private to `indigo_server_tcp.c`. The existing `INDIGO_PARTIAL_MD5_LEN` (4096, used by the `%M` file name token) is not changed.
- A record is identified by the exact `(prefix, path)` string pair.
- Records are kept in order of first registration. A re-registration keeps the record's position and updates size and md5.
- Readers skip malformed lines: lines without four fields, a numeric size and a 32-hex md5. The next rewrite drops them and logs this at debug level.
- The list has no size limit and no pruning (owner decision h).

### 3.2 Argument validation (start and stop)

The following are rejected: the function returns `false`, logs at debug level and writes nothing.

- NULL or empty prefix or path, or prefix + path longer than `PATH_MAX - 2`;
- TAB, CR or LF in either field;
- an absolute path (`path` starting with `/`, or with a drive letter on Windows);
- a `..` component in prefix or path (components are split at `/` and, on every platform, `\`);
- for `indigo_start_serving()` only: a file that cannot be opened or is not a regular file.

### 3.3 Windows separators (decision 12)

- At registration every `INDIGO_PATH_SEPATATOR` in prefix and path is replaced with `/`. This is written as `if (INDIGO_PATH_SEPATATOR != '/')`, with no `#if`. For example, `C:\Users\p\images\` is stored and exposed as `C:/Users/p/images/`.
- When the server opens, stats, resolves or deletes a file, it converts the joined path back to `INDIGO_PATH_SEPATATOR`.
- On POSIX both conversions do nothing; a backslash is a legal file name character there and is preserved.

### 3.4 Locking and atomic rewrite (decision 6)

- There is one process-wide `static pthread_mutex_t files_list_mutex` in `indigo_server_tcp.c`.
  - These hold it: `indigo_start_serving()`, `indigo_stop_serving()`, the HTTP handler's listing and lookup reads, and the server's rewrites (404 cleanup, DELETE).
  - It is never held while a response body is streamed or while waiting on the network.
- Every change to the list is a read-modify-write:
  1. Read the whole list into memory and build the new content.
  2. Write it to `<list>.tmp` with `indigo_uni_create_file()`.
  3. Call `indigo_uni_sync_file()` and `indigo_uni_close()`.
  4. Call `indigo_uni_replace_file(<list>.tmp, <list>)`.
- On failure the temporary file is removed and the old list stays intact. The function returns false and logs an error.
- Readers never see a partial list, because the replacement is a rename.
- Cost: each registration is O(list size), one rewrite per saved image.

## 4. Call sites

### 4.1 CCD base driver (`indigo_ccd_driver.c`)

Two small static helpers split a full file name after its last separator (`/` or `INDIGO_PATH_SEPATATOR`) into prefix and path:

- `serve_saved_file(const char *file_name)` calls `indigo_start_serving()`.
- `unserve_existing_file(const char *file_name)` calls `indigo_stop_serving()`, but only when `indigo_uni_is_readable(file_name)`. This avoids a list rewrite for new files.

The directory part of a saved file name equals `CCD_LOCAL_MODE_DIR_ITEM` as it was when the file was created:

- `CCD_LOCAL_MODE_DIR_ITEM` always ends with a separator; the `CCD_LOCAL_MODE` handler and `default_image_path` enforce this.
- `create_file_name()` sanitizes the generated name, so the name itself contains no separator.

The driver uses this directory part rather than the item's current value, because a client can change the item while a stream is being recorded.

Withdrawal before re-creation (owner decision f). Without a sequence number in the template, `create_file_name()` can return the name of an existing file. Immediately after each successful `create_file_name()` call, and before the file is created or opened, the driver calls `unserve_existing_file(file_name)`:

| # | Function | Location |
| --- | --- | --- |
| W1 | `indigo_process_image_with_binning()` | after `create_file_name()`, before `gwavi_open()` / `indigo_ser_open()` / `indigo_uni_create_file()` (one call covers all three) |
| W2 | `indigo_process_dslr_image()`, JPEG converted to `.raw` | after `create_file_name()`, before `indigo_uni_create_file()` |
| W3 | `indigo_process_dslr_image()`, native file or native AVI | after `create_file_name()`, before `gwavi_open()` / `indigo_uni_create_file()` |

Registration happens after the file is closed (decisions 1 and 9), and only if the save succeeded:

| # | Function | Format | Registration point |
| --- | --- | --- | --- |
| C1 | `indigo_process_image_with_binning()` | FITS, XISF, RAW, JPEG, TIFF; JPEG_AVI and RAW_SER for single (non-streaming) frames | after `indigo_uni_close(&handle)` when `CCD_IMAGE_FILE_PROPERTY->state != INDIGO_ALERT_STATE` (after the `file_remove()` branch) |
| C2 | `indigo_finalize_video_stream()` | streamed `.avi` (JPEG_AVI) | after `gwavi_close()`, file name from `CCD_IMAGE_FILE_ITEM` |
| C3 | `indigo_finalize_video_stream()` | streamed `.ser` (RAW_SER) | after `indigo_ser_close()`, file name from `CCD_IMAGE_FILE_ITEM` |
| C4 | `indigo_process_dslr_image()`, JPEG converted to `.raw` | RAW from DSLR JPEG | after `indigo_uni_close(&handle)` when not ALERT |
| C5 | `indigo_process_dslr_image()`, native file | native DSLR suffix (`.jpeg`, `.nef`, `.cr2`, ...) | after `indigo_uni_close(&handle)` when not ALERT |
| C6 | `indigo_finalize_dslr_video_stream()` | streamed native `.avi` | after `gwavi_close()`, file name from `CCD_IMAGE_FILE_ITEM` |

Notes on these call sites:

- The DSLR LibRaw conversion to FITS/XISF/RAW calls `indigo_process_image()` and is covered by W1 and C1.
- For C2, C3 and C6, `CCD_IMAGE_FILE_ITEM` still holds the stream file name. It is written only when a new file is created, which does not happen while `video_stream` is open.
- A stream whose frames failed to append is still registered after close when the file exists, because it is a closed, valid container up to the failure.
- A stream that was never opened (`video_stream == NULL`) registers nothing.

### 4.2 Guider agent (`indigo_agent_guider.c`)

- `open_log()`:
  - Records `DEVICE_PRIVATE_DATA->log_dir_length = strlen(AGENT_GUIDER_LOG_DIR_ITEM->text.value)`, bounded by `PATH_MAX`. This is a new private field, `size_t log_dir_length`, next to the existing `log_file_name`.
  - The defensive close of a still-open handle at the start of `open_log()` is replaced by a call to `close_log()`, so that file is registered too.
  - Withdrawal before re-creation (owner decision f): before `indigo_uni_create_file(log_file_name)`, if `indigo_uni_is_readable(log_file_name)`, it calls `indigo_stop_serving(prefix, log_file_name + log_dir_length)`, where prefix is the first `log_dir_length` characters of `log_file_name`. This covers a template without a timestamp, such as `test.csv`.
- `close_log()`:
  - If `log_file` is not NULL, it closes the file, then calls `indigo_start_serving()` with the same prefix and path.
  - A NULL handle (logging disabled or creation failed) registers nothing.
  - `close_log()` is already called at the end of all four logging processes: `calibrate()`, `calibrate_ao()`, `guide()` and `guide_ao()`.
  - `agent_device_detach()` aborts a running process through `stop_process()`, and that process then reaches `close_log()` on its exit path. No new close point is added.
- The `/guiding` resource is unchanged (decision 11).
- `DRIVER_VERSION` goes from 0x03000044 to 0x03000045.

The CCD base driver has no per-file version. No CCD driver's source changes, so no CCD driver version is bumped.

## 5. HTTP interface

`/files` supports GET and DELETE only (owner decision b).

### 5.1 URL resolution (decision 4)

- `path` is the request target up to `?`; the query is ignored.
- `/files` and `/files/` address the prefix list.
- Any other target starting with `/files/` is a file-tree request. Targets such as `/filesX` fall through to the existing resource lookup.
- The remainder after `/files/` is percent-decoded once:
  - `%HH` (hex, either case) becomes the byte; `+` is not decoded.
  - A malformed escape, `%00`, or a decoded TAB/CR/LF gives 400.
- After decoding, a `..` component (split at `/` and `\`) gives 400. This catches `..`, `%2e%2e`, `%2E%2e%2f` and similar.
- Matching, in this order:
  1. GET: if the remainder exactly equals a record prefix, the response is the listing of that prefix.
  2. Otherwise the remainder must equal `prefix + path` of a record when the prefix ends with `/`, or `prefix + "/" + path` otherwise.
  3. No match: 404.
- URL forms:
  - POSIX prefixes start with `/`, so their URLs contain a double slash: `/files//Users/p/img/M31_0001.fits`.
  - The equivalent `/files/%2FUsers/p/img/M31_0001.fits` decodes to the same remainder.
  - Windows prefixes give `/files/C:/Users/p/img/M31_0001.fits`.
- The HTTP parser's existing 1023-byte line limit (`BUFFER_SIZE`) also limits the request line. The existing header check rejects longer encoded URLs and closes the connection. This is documented as a limitation.

### 5.2 Path safety (decision 5)

For a matched file record (GET or DELETE):

1. The record's prefix and path are validated again as in 3.2, because the list file may have been edited by hand. An invalid record gives 404 and is dropped.
2. The native joined path and the native prefix are resolved with `indigo_uni_realpath()`.
   - If the file cannot be resolved (ENOENT, ENOTDIR), it is missing: the record is removed and 404 is returned.
   - If the prefix cannot be resolved, the same applies.
3. The resolved file must lie below the resolved prefix. After both are normalized to `/`, the file must start with the prefix followed by `/` (or the prefix itself must end with `/`). Otherwise the server returns 403 Forbidden, keeps the record, and neither serves nor deletes the file (owner decision e).
4. The resolved file must be a regular file (`stat`). Otherwise it is treated as missing: 404, record removed.
5. The resolved path is the one that is opened or deleted.

On Windows, `indigo_uni_realpath()` is `_fullpath()`, which normalizes the path but does not resolve symbolic links or junctions. The containment check there protects only against `..` and relative forms. This is documented as a platform limitation.

### 5.3 Responses

All responses carry `Server: INDIGO/<version>`, like the existing ones, and either `Connection: keep-alive` or `Connection: close`.

| Request | Status | Headers / body |
| --- | --- | --- |
| GET `/files` | 200 | `Content-Type: text/plain; charset=UTF-8`, `Content-Length`; body: the distinct prefixes in list order, one per line; empty body when the list is missing or empty |
| GET `/files/<prefix>` | 200 | same type; body `<path>\t<size>\t<md5>\n` per record of that prefix (values from the list) |
| GET file | 200 | `Content-Type` by extension, `Content-Length` (current file size from `stat`), `ETag: "<md5>"` (record md5), `Content-Disposition: attachment; filename="<base name>"` |
| GET file, If-None-Match matches | 304 | `ETag`, no body, no `Content-Length` (owner decision c) |
| DELETE file, success | 204 | no body, no `Content-Length` (owner decision c); file removed, record removed |
| DELETE, file already missing | 404 | `Content-Length: 0`; record removed |
| DELETE, removal fails | 403 for EACCES/EPERM, 500 otherwise | `Content-Length: 0`; record kept |
| file outside prefix | 403 | `Content-Length: 0`; record kept |
| unknown prefix or record, missing file | 404 | `Content-Length: 0`; a missing file's record is removed |
| DELETE `/files` or a prefix without a matching record | 404 | `Content-Length: 0` |
| malformed target | 400 | `Content-Length: 0`, `Connection: close` |
| any other method (HEAD, PUT, POST, ...) that reaches the parser with a `/files` target | 405 | `Allow: GET, DELETE`, `Content-Length: 0`, `Connection: close` |

Content-Type is chosen by extension, case-insensitively:

- `fits`, `fit`, `fts`: application/fits
- `xisf`: application/octet-stream
- `jpg`, `jpeg`: image/jpeg
- `png`: image/png
- `tif`, `tiff`: image/tiff
- `avi`: video/x-msvideo
- `ser`, `raw`: application/octet-stream
- `csv`: text/csv
- `txt`, `log`: text/plain
- anything else: application/octet-stream

Content-Disposition (owner decision g) follows the existing file resource in `indigo_server_tcp.c`: `attachment` with the file's base name. The name is quoted, as `/blob` does, so that names with spaces stay intact. A `"` or `\` in the name is escaped with `\`.

If-None-Match on GET of a file:

- The field value is split at commas, and each element is trimmed.
- An optional weak prefix `W/` is removed (RFC 9110 uses weak comparison for If-None-Match), then surrounding quotes are removed.
- An element matches if it equals the record md5 (hex, case-insensitive) or is `*`. A match gives 304.
- DELETE ignores the header.

A `Range` header is ignored and the full file is returned with 200 (owner decision a). No `Accept-Ranges` header is sent.

The body is streamed with the existing file-resource loop: a 128 kB buffer, `indigo_uni_read_available()` / `indigo_uni_write()`, and the socket log level lowered during the body. The file is read sequentially from the start, so no seek is needed. Sizes are handled as `long long`.

Files deleted while a request is in progress:

- A file deleted between lookup and open is handled as missing: 404, record removed.
- On POSIX, a file deleted while being streamed is still sent completely.
- On Windows, a DELETE of a file that is being streamed fails with a sharing violation. The server returns 403 or 500 and keeps the record.

### 5.4 Dispatcher and keep-alive

- `start_worker_thread()` enters the HTTP loop for a first byte `G`, `P` or `D`. `D` is new, for DELETE; there is no `H` branch.
- GET:
  - The existing header loop also captures `If-None-Match`, `Content-Length` and `Transfer-Encoding`. Header lines are already bounded by `BUFFER_SIZE`.
  - A `/files` target is handled by a new static function `serve_files(handle, method, path, headers...)`, before the existing `/blob/` and resource branches.
  - Other GET targets behave exactly as before.
- New `DELETE /` branch:
  - It reads the header lines and captures the same headers.
  - A `/files` target goes to `serve_files()`.
  - Other targets get `501 Not Implemented`, `Content-Length: 0`, `Connection: close` (owner decision d). Before this change such requests got no answer.
- PUT/POST branch: a `/files` target gets 405 before the `/blob/` and resource branches. The connection is closed without reading a body.
- Other methods:
  - A request line with another method (for example HEAD or PATCH) and a `/files` target, inside an existing keep-alive connection, gets 405 and the connection is closed.
  - Otherwise, unknown methods keep their current handling.
  - A first request starting with a letter other than G, P or D (HEAD, OPTIONS, TRACE, CONNECT) stays unanswered, as today (owner decision d).
- Keep-alive for `/files` responses: the connection stays open unless:
  - the client sent `Connection: close`,
  - the request declared a body (a `Content-Length` other than 0, or any `Transfer-Encoding`), or
  - the status is 400 or 405.
  
  Every response that has a body sends `Content-Length`, so a client can reuse the connection.
- The worker's existing `failure` cleanup (`file_handle`, `resource_at_exit`) also covers the file handle opened by `serve_files()`. On the success path, `serve_files()` closes its own file handle.

## 6. Documentation

The new `indigo_docs/SERVER_FILE_ACCESS.md` is titled "Downloading saved files over HTTP".

- Header block: the standard one, with Revision `10.12.2026 (draft)`, Author **Peter Polakovic**, e-mail *peter.polakovic@cloudmakers.eu*, and a Co-authored-by line as in `SERIAL_DEVICE_SIMULATORS.md`.
- Content:
  - purpose;
  - which files are registered (CCD saved images and videos, guiding logs), when they are registered, and when records are withdrawn;
  - list file name, location and format;
  - the C API for drivers and agents;
  - URL construction and percent-encoding: encode everything except unreserved characters and `/`; the double-slash and `%2F` forms;
  - the endpoint table, the Content-Type table, conditional GET, and DELETE;
  - security rules;
  - limitations: Windows symlinks, request-line length, a single server per list file, drivers outside the server process;
  - `curl` examples.
- The file is added to the `indigo_docs` group of `indigo.xcodeproj/project.pbxproj`.

One-line pointers to the new document (owner decision i):

- `indigo_docs/CCD_DRIVER_SAVED_IMAGES.md`: one sentence after the paragraph about server-side saving, stating that saved copies can also be downloaded or deleted over HTTP, with a link to `SERVER_FILE_ACCESS.md`.
- `indigo_docs/PROTOCOLS.md`: one sentence next to the HTTP BLOB description, linking to `SERVER_FILE_ACCESS.md` for the `/files` resource.

## 7. Test plan

### 7.1 New integration test `indigo_test/integration/test_server_files.c`

Setup and harness:

- Uses the standard `indigo_test/` header and `test_runner.h`.
- Calls `indigo_test_use_private_home()` as the first statement of `main()`, so the list goes into a private `~/.indigo`.
- Keeps its test data in its own temporary directory.
- Starts and stops the loopback server with helpers modeled on `test_server_websocket.c` (ephemeral port, Bonjour off), and sends raw socket requests.
- Is linked like `test_server_websocket` against `libindigo.a` (plus the libjpeg/libtiff/libraw already in `TEST_LDFLAGS`).
- Is added to `INTEGRATION_TESTS`, with a `test-server-files` target.
- Runs its cases serially in one process (one server).
- No AddressSanitizer variant (owner decision j).

| Scenario (acceptance criterion) | Case |
| --- | --- |
| no server in the process: start/stop return false, no list written | `serving_requires_running_server` |
| ephemeral port uses `files.list` | `list_name_ephemeral` |
| non-default fixed port uses `files_<port>.list` (free port found by binding port 0 first; the case runs serially) | `list_name_fixed_port` |
| record format `<prefix>\t<path>\t<size>\t<md5>`; md5 of the first 10240 bytes for a 20 kB file (expected value computed with `indigo_md5()` over the first 10240 bytes and checked against a fixed, independently produced vector); whole-file md5 for a 100-byte file | `start_serving_writes_tab_record` |
| repeated start for the same prefix/path updates size and md5, no duplicate, position kept | `start_serving_updates_record` |
| stop removes only the named record | `stop_serving_removes_record` |
| invalid arguments rejected (empty, TAB, LF, `..`, absolute path, missing file) | `start_serving_rejects_invalid_arguments` |
| concurrent start/stop from 8 threads x 50 records: the final list is exactly the expected set, no `.tmp` left | `concurrent_registration_is_consistent` |
| GET `/files` lists distinct prefixes as text/plain; an empty list gives 200 with an empty body | `get_prefix_list` |
| GET `/files/<prefix>` gives `<path>\t<size>\t<md5>` lines; an unknown prefix gives 404 | `get_prefix_records` |
| GET file: identical body, `ETag: "<md5>"`, `Content-Length`, `Content-Disposition` with the quoted base name, Content-Type for fits, jpeg, csv, tiff and an unknown extension | `get_file_content_and_headers` |
| If-None-Match quoted, unquoted, comma list, `W/` and `*` give 304 without `Content-Length`; non-matching gives 200 | `if_none_match` |
| a `Range` header is ignored: 200 with the full body, no `Content-Range` | `range_header_ignored` |
| registered file removed from disk: GET gives 404 and the record is gone | `missing_file_cleans_record` |
| DELETE: 204 without `Content-Length`, file gone, record gone; DELETE of a missing file gives 404 and the record is gone; DELETE of an unknown target gives 404; the first request on the connection is DELETE (dispatcher `D`) | `delete_file` |
| file names with spaces and `%`; prefix addressed as `//...` and as `%2F...` | `percent_decoding` |
| `..`, `%2e%2e`, `%2E%2e%2F`, malformed `%zz` and `%00` give 400 | `traversal_and_malformed_targets` |
| registered symlink pointing outside its prefix: GET and DELETE give 403, target untouched, record kept | `symlink_outside_prefix_forbidden` |
| an unregistered file inside a registered prefix gives 404 | `unregistered_file_not_served` |
| PUT and POST on `/files`, and HEAD on `/files` inside a keep-alive connection, give 405 with `Allow: GET, DELETE` | `other_methods_rejected` |
| DELETE on a non-`/files` target gives 501 and the connection is closed | `delete_outside_files` |
| keep-alive: GET, 304 and a listing on one connection, then a second GET | `keep_alive_sequence` |
| records survive a server restart on the same port | `records_survive_restart` |
| CCD C1: FITS, XISF, RAW, JPEG and TIFF saves registered with prefix = `CCD_LOCAL_MODE_DIR_ITEM` and correct size/md5 (stub CCD device as in `test_ccd_file_names.c`); the registered image fetched over HTTP equals the file | `ccd_saved_image_registered` |
| CCD W1: a template without a sequence number overwrites the same file; the record is gone while the file is re-created and is registered again afterwards with the new size and md5 (observed via the list after the save, plus a probe in which the write fails so that only the withdrawal remains) | `ccd_overwrite_withdraws_record` |
| CCD C2/C3: streamed AVI and SER are not registered while recording and are registered after `indigo_finalize_video_stream()`, under the directory valid at creation even when `CCD_LOCAL_MODE` DIR was changed mid-stream | `ccd_stream_registered_after_finalize` |
| CCD W2/W3, C4/C5/C6: DSLR native JPEG, JPEG to RAW, and native AVI stream after `indigo_finalize_dslr_video_stream()` (JPEG input produced with `indigo_raw_to_jpeg()`); re-creating an existing DSLR file withdraws its record first | `ccd_dslr_files_registered` |
| CCD failed save (RLIMIT_FSIZE, as in `failed_local_save_publishes_alert`) registers nothing | `ccd_failed_save_not_registered` |

### 7.2 Guider agent

Extend `indigo_test/integration/test_agent_guider.c` (the `logging` case, or a new `logging_file_served` case):

1. Start the loopback server on an ephemeral port inside the test.
2. Run guiding with logging enabled and the fixed template `test.csv`. Assert that no record exists while the log is open.
3. Abort. Assert one record with prefix = `AGENT_GUIDER_LOG_DIR_ITEM`, path = the log name, and size and md5 matching the closed file. Assert that the `/guiding` resource still serves the log.
4. Start guiding again with the same template. Assert that the record is withdrawn while the log is re-created and written (decision f), and registered again with the new size and md5 after the second abort.

### 7.3 Regression and checks

- `flow check`: the configured `unit` and `whitespace` checks. `unit` runs for changes under `indigo_libs/` and to `indigo_test/Makefile`.
- Targeted integration runs, recorded through `flow check --command`:
  - `make -C indigo_test test-server-files`
  - `test-agent-guider`
  - `test_ccd_file_names`
  - `test-server-websocket`
  - `test-server-security-sanitize` (HTTP parser)
- Not automated, recorded as limitations in a ticket note:
  - the 7624 name branch: tests avoid binding the default port, and the branch is the same expression as the fixed-port one;
  - Windows separator conversion and Windows realpath behavior: there is no Windows runner;
  - `indigo_server` executable end to end with real drivers.

## 8. Owner decisions on revision 1

- a. No Range support. There is no Range parsing, 206, 416 or Content-Range; a `Range` header is ignored and the full file is returned with 200. This removes the If-Range and 32-bit seek questions.
- b. No HEAD. `/files` supports GET and DELETE only, and other methods get 405 with `Allow: GET, DELETE`. The dispatcher gets a `D` branch only.
- c. 204 and 304 responses carry no `Content-Length`.
- d. DELETE to targets other than `/files` gets 501 and the connection is closed. OPTIONS, TRACE and CONNECT stay unanswered, as today.
- e. A file that resolves outside its prefix gets 403, and its record is kept.
- f. Writers call `indigo_stop_serving()` before re-creating an existing file (W1-W3, guider `open_log()`).
- g. `Content-Disposition` is sent, as by the existing file resources.
- h. No size limit and no pruning of the list.
- i. One-line pointers to the new document go into `CCD_DRIVER_SAVED_IMAGES.md` and `PROTOCOLS.md`.
- j. No AddressSanitizer variant of the new test.

## 9. Open questions for the owner

None.
