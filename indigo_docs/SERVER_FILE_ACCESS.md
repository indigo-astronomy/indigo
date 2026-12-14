# Downloading saved files over HTTP

Revision: 10.12.2026 (draft)

Author: **Peter Polakovic**

e-mail: *peter.polakovic@cloudmakers.eu*

Co-authored by: **Claude** (Anthropic, Claude Opus 5.5)

## Purpose

Drivers and agents running inside an INDIGO server save files on the server host: captured images and videos, guiding logs and similar. The `/files` HTTP resource of the INDIGO TCP server lets a client list these files, download them and delete them, without access to the server's file system.

Only files that a driver or agent has registered are served. Nothing outside the registered records, and nothing that resolves outside its registered directory, is ever served or deleted.

## Registered files

| Source | Registered file | Prefix | When |
| --- | --- | --- | --- |
| CCD base driver (`indigo_ccd_driver.c`) | every image saved with `CCD_UPLOAD_MODE` LOCAL or BOTH: FITS, XISF, RAW, JPEG, TIFF, DSLR native files and DSLR JPEG converted to RAW | `CCD_LOCAL_MODE.DIR` at the time the file was created; the path is the file name, preceded by the expanded `CCD_LOCAL_MODE.SUBDIR` and `/` when the file is saved in a subfolder (e.g. `2026-12-10/M31/M31_0001.fits`) | after the file is closed, only when the save succeeded |
| CCD base driver | streamed `.avi` (JPEG + AVI, DSLR native AVI) and `.ser` (RAW + SER) | as above, with `CCD_LOCAL_MODE.DIR` as it was when the stream was opened, even if it changed while the stream was recorded | when the stream is finalized and the file is closed, not while it is recorded |
| Guider agent | guiding and calibration log | `AGENT_GUIDER_LOG.DIR` | when the log is closed at the end of the process |

A writer withdraws the record of an existing file before it re-creates the file under the same name, for example a CCD file name template without a sequence number or a guiding log template without a time stamp. The file is registered again with its new size and md5 once it is closed. A failed save registers nothing.

The guider agent's existing `/guiding` resource, which serves the current log, is unchanged.

## List file

Every process that runs the INDIGO TCP server keeps its records in the INDIGO configuration folder (`~/.indigo`, `%APPDATA%\indigo` on Windows):

- `files.list` when the server listens on the default port 7624 or on an ephemeral port;
- `files_<port>.list` for any other port, e.g. `files_8000.list`.

The list is UTF-8 text with one LF terminated record per line and TAB separated fields:

```
<prefix>\t<path>\t<size>\t<md5>\n
```

- `prefix` is the directory the file was registered under, e.g. `/Users/peter/indigo_image_cache/`.
- `path` is the file name relative to the prefix, with `/` separators, e.g. `M31_0001.fits` or `2026-12-10/M31_0001.fits`. The file is `prefix + path`; a `/` is inserted when the prefix does not end with one.
- `size` is the decimal file size at registration.
- `md5` is 32 lower-case hex digits: the MD5 of the first 10240 bytes of the file, or of the whole file when it is shorter.

A record is identified by its prefix and path. Records keep the order of their first registration; registering the same prefix and path again updates size and md5 in place. Records survive a server restart and are served by the next server on the same port. The list has no size limit and is never pruned automatically. Lines that do not have four fields, a numeric size and a 32 hex digit md5 are ignored and dropped by the next rewrite.

Every change of the list is a read-modify-write under one process-wide mutex: the new content is written to `<list>.tmp`, synchronized and renamed over the list, so a reader never sees a partial list.

On Windows, prefixes and paths are stored and exposed with `/` separators (`C:/Users/peter/indigo_image_cache/`) and converted to native separators only when the file is opened or deleted.

## C API

Declared in `indigo/indigo_server_tcp.h`, implemented in `libindigo`:

```c
bool indigo_start_serving(const char *prefix, const char *path);
bool indigo_stop_serving(const char *prefix, const char *path);
```

- `indigo_start_serving()` registers a closed file. It replaces an existing record of the same prefix and path. It returns false when no TCP server runs in the process, on invalid arguments, when the file is not a readable regular file, or when the list can't be written.
- `indigo_stop_serving()` removes the record of prefix and path and returns true when a record was removed. The file itself is not touched.
- Both reject a NULL or empty prefix or path, a TAB, CR or LF in either, an absolute path (leading `/` or, on Windows, a drive letter), a `..` component in either (components are split at `/` and `\`), and a prefix plus path longer than `PATH_MAX - 2`.
- Both return false until the first server of the process listens, so drivers attached before `indigo_server_start()`, client applications, tools and drivers running in a separate process register nothing.

The record md5 is computed with `indigo_md5_path_partial(md5, file, INDIGO_FILES_MD5_LEN, NULL)`, declared in `indigo/indigo_md5.h` and part of `libindigo` and `libindigo_client`; `INDIGO_FILES_MD5_LEN` is 10240. A client can compute the same fingerprint of a local file with this function.

## URLs

`/files` and `/files/` address the list of prefixes. Any other target starting with `/files/` is followed by `prefix + path` of a record, or by a prefix alone for its listing. The query string is ignored.

Build the URL by percent-encoding everything except unreserved characters (`A-Z a-z 0-9 - . _ ~`) and `/`. The server decodes `%HH` once; `+` is not decoded to a space.

The leading `/` of a POSIX prefix is normally left out, because the `/` after `files` stands for it. Writing it as a double slash or encoding it as `%2F` is accepted as well, so the first three URLs below address the same file:

```
/files/Users/peter/indigo_image_cache/M31_0001.fits
/files//Users/peter/indigo_image_cache/M31_0001.fits
/files/%2FUsers/peter/indigo_image_cache/M31_0001.fits
/files/Users/peter/indigo_image_cache/M31%20%2350.fits
/files/C:/Users/peter/indigo_image_cache/M31_0001.fits
```

The target is looked up in the list: for GET, a target equal to a record prefix returns that prefix's listing; otherwise it must equal `prefix + path` of a record. When the decoded target does not start with `/` and matches nothing as written, it is looked up once more with a leading `/`. Windows prefixes such as `C:/` match as written.

## Endpoints

`/files` supports GET and DELETE. Every response carries `Server: INDIGO/<version>` and `Connection: keep-alive` or `Connection: close`.

| Request | Status | Headers and body |
| --- | --- | --- |
| GET `/files` | 200 | `Content-Type: text/plain; charset=UTF-8`, `Content-Length`; the distinct prefixes in list order, one per line; empty when there are no records |
| GET `/files/<prefix>` | 200 | same type; one `<path>\t<size>\t<md5>\n` line per record of that prefix |
| GET file | 200 | `Content-Type` by extension, `Content-Length` (current file size), `ETag: "<md5>"` (record md5), `Content-Disposition: attachment; filename="<base name>"` |
| GET file, `If-None-Match` matches | 304 | `ETag`, no body and no `Content-Length` |
| DELETE file | 204 | no body and no `Content-Length`; file and record removed |
| DELETE file already missing | 404 | `Content-Length: 0`; record removed |
| DELETE fails | 403 (permission) or 500 | `Content-Length: 0`; record kept |
| file resolving outside its prefix | 403 | `Content-Length: 0`; record kept, file neither served nor deleted |
| unknown prefix or record, missing file | 404 | `Content-Length: 0`; a missing file's record is removed |
| DELETE `/files` or a prefix | 404 | `Content-Length: 0` |
| malformed target | 400 | `Content-Length: 0`, `Connection: close` |
| other method on `/files` (PUT, POST, HEAD inside a keep-alive connection, ...) | 405 | `Allow: GET, DELETE`, `Content-Length: 0`, `Connection: close` |
| DELETE of a target outside `/files` | 501 | `Content-Length: 0`, `Connection: close` |

Content-Type by extension, case-insensitive:

| Extension | Content-Type |
| --- | --- |
| `fits`, `fit`, `fts` | `application/fits` |
| `jpg`, `jpeg` | `image/jpeg` |
| `png` | `image/png` |
| `tif`, `tiff` | `image/tiff` |
| `avi` | `video/x-msvideo` |
| `csv` | `text/csv` |
| `txt`, `log` | `text/plain` |
| `xisf`, `ser`, `raw` and anything else | `application/octet-stream` |

In the `Content-Disposition` file name, `"` and `\` are escaped with `\`.

### Conditional GET

`If-None-Match` is split at commas. Each element is trimmed, an optional weak prefix `W/` and surrounding quotes are removed, and the element matches when it equals the record md5 (hex, case-insensitive) or is `*`. A match returns 304. DELETE ignores the header.

`Range` is not supported: the header is ignored and the whole file is returned with 200. No `Accept-Ranges` header is sent.

### Connections

A `/files` response keeps the connection open unless the client sent `Connection: close`, the request declared a body (a non-zero `Content-Length` or any `Transfer-Encoding`), or the status is 400, 405 or 501. Every response with a body sends `Content-Length`, so the connection can be reused.

The server answers HTTP only when the first request on a connection starts with `G`, `P` or `D`; a connection that starts with HEAD, OPTIONS, TRACE or CONNECT stays unanswered.

## Security

- Only files with a record are served or deleted; an unregistered file in a registered directory gives 404.
- After percent-decoding, a `%00`, TAB, CR, LF, a malformed escape or a `..` component (split at `/` and `\`, which also catches `%2e%2e` and `%2E%2e%2F`) gives 400.
- Before a file is served or deleted, its record is validated again like the API arguments (an invalid hand-edited record gives 404 and is dropped), the file and its prefix are resolved with `realpath()`, and the resolved file must lie below the resolved prefix and be a regular file. A symbolic link pointing outside the prefix gives 403. The resolved path is the one opened or deleted.

## Limitations

- On Windows, `realpath()` is `_fullpath()`, which does not resolve symbolic links or junctions; the containment check there protects only against `..` and relative forms.
- The HTTP request line is limited to 1023 bytes; longer (encoded) targets are rejected and the connection is closed.
- One server per list file: several ephemeral-port servers sharing `files.list` are not coordinated.
- Files written by drivers running outside the server process are not registered.
- On POSIX a file deleted while it is being downloaded is still sent completely; on Windows such a DELETE fails with 403 or 500 and keeps the record.

## Examples

The `indigo_files` command line tool lists, downloads and deletes these files and knows which of them are already present locally; see the [indigo_files user guide](INDIGO_FILES_GUIDE.md).

```sh
# list prefixes
curl http://localhost:7624/files
# list the files of a prefix
curl 'http://localhost:7624/files/Users/peter/indigo_image_cache/'
# download a file, then check whether it changed
curl -OJ 'http://localhost:7624/files/Users/peter/indigo_image_cache/M31_0001.fits'
curl -i -H 'If-None-Match: "4087a37f68ca9356b6c619fdb669a288"' 'http://localhost:7624/files/Users/peter/indigo_image_cache/M31_0001.fits'
# delete it on the server
curl -X DELETE 'http://localhost:7624/files/Users/peter/indigo_image_cache/M31_0001.fits'
```
