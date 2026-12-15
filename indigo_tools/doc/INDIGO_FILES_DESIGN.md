# indigo_files - Design

Revision: 14.12.2026

Author: **Rumen G. Bogdanovski**

Co-authored by: **Claude** (Anthropic, Claude Opus 5.5)

This document describes the implementation of the `indigo_files` command line tool (`indigo_tools/indigo_files.c`) and of the partial-file MD5 helper it shares with the server. It is the technical counterpart of the [indigo_files user guide](../../indigo_docs/INDIGO_FILES_GUIDE.md); the HTTP interface the tool uses is specified in [Downloading saved files over HTTP](../../indigo_docs/SERVER_FILE_ACCESS.md). Functions are cited as `function()`; all of them are `static` in `indigo_files.c` unless a library is named.

## 1. Purpose and scope

An INDIGO server registers the files its drivers and agents save (images, videos, guiding logs) and serves them through `/files`. `indigo_files` lists these files, downloads them and removes them on the server, and knows which of them a local folder already holds. This is never decided by name: a server record is *here* when a local file has the same size and the same MD5 of its first 10240 bytes, the fingerprint the server stores in its records, and *new* otherwise.

Out of scope: `/files` has no access control, so anyone who reaches the server port can delete registered files; the tool adds no protection of its own on the server side.

## 2. Command line

```
indigo_files [host[:port]] list|get|move|clean [options] [pattern ...]
indigo_files -h | --help
```

`parse_arguments()` scans all arguments before any network or file access. Options may stand anywhere. A non-option argument before the command that names a command (`parse_command()`) sets the command; one that is not a command name is the server (`parse_remote_server()`, at most one, a second is a usage error). Every non-option argument after the command is a pattern (section 3), a command name included. Without arguments or with `-h` the help is printed and the exit code is 0; without a command it is a usage error.

| Option | Commands | Meaning |
| --- | --- | --- |
| `-h`, `--help` | all | help, exit 0 |
| `-r`, `--remote-server host[:port]` | all | server host (default `localhost`) as the first argument; a port given here sets the port. When both the first argument and `-r` are given, the later one wins and a warning is printed on stderr. IPv6 literals are not supported, as in `indigo_prop_tool` |
| `-p`, `--port port` | all | port 1..65535 (default 7624); kept in `option_port` and applied after parsing, so it wins over a port of the first argument or `-r` |
| `-v`, `-vv`, `-vvv` and the long forms `--enable-info`, `--enable-debug`, `--enable-trace` | all | log level, applied by `indigo_start()` from `indigo_main_argv` |
| `-d`, `--dir dir` | all | local folder (default `.`) |
| `-a`, `--again` | get, move | download records that are here too |
| `-f`, `--force` | clean | remove every selected record, new ones included |
| `-n`, `--dry-run` | get, move, clean | show what would be done |
| `-y`, `--yes` | clean | no confirmation |
| `-t`, `--tsv` | all | machine readable output |

Unknown options are usage errors (exit 1), unlike `indigo_prop_tool`, so a mistyped `--dry_run` can never lead to a real removal. So are an option that does not apply to the command (`option_applies()`, checked once the command is known), a missing or empty option argument and an invalid port or host. The former `-m`/`--match` is an unknown option. A first argument that is neither a command nor a valid host, or a host without a command, is a usage error as well.

## 3. Selection

`record_selected()` selects a record when there is no pattern, or when its path (relative to its prefix, the path shown in the output) matches any pattern with `glob_match()`: anchored at both ends, `*` any text including `/`, `?` one character, `[...]` and `[!...]` (also `[^...]`) sets with ranges, `\` makes the next character literal; an unterminated `[` is a literal `[`. Matching is case-sensitive and works on UTF-8 characters (`utf8_length()`, `utf8_decode()`; an invalid byte is one character). It is iterative and backtracks only to the last `*`, so its cost is bounded by pattern length times path length.

`report_unused_patterns()` reports a pattern that selects no record on stderr (`no server path matches '*M99*'`); this does not change the exit code. When such a pattern is also the name of an existing local file or folder, relative to the current folder or below `-d` (`local_exists()`), a second line says that the shell probably expanded it and should be quoted.

## 4. Program flow

`main()` parses the arguments, calls `indigo_start()`, installs the interrupt handlers and calls `run()`:

1. `fetch_prefixes()`: `GET /files`. Any failure is a server error (exit 2).
2. `fetch_records()` (`GET /files/<prefix>`) for every prefix.
3. `record_selected()` marks the records and `report_unused_patterns()` reports the patterns without matches.
4. `index_build()` builds the local index (section 5) and `index_drop_server_files()` removes server files from it (section 5.4).
5. `run_list()`, `run_get()` (get and move) or `run_clean()`, then `print_summary()` (the totals line).
6. `indigo_stop()`; `exit_code()` gives the result (section 9).

## 5. Local index

### 5.1 Scan

`indigo_uni_scandir_tree(dir, &names, index_filter, 64, INT_MAX)` lists the regular files below `dir` with relative `/`-separated names, files of a folder before its subfolders. Hidden folders and symbolic links to folders are not entered; links to files are listed. `index_filter()` also skips hidden files and names ending with `.part`, the tool's temporary files.

`list` and `clean` require `dir` to be an existing folder (exit 1 otherwise), so a mistyped `-d` cannot turn every record into "new". `get` and `move` create a missing `dir` with `indigo_uni_mkdir()`; with `-n` they create nothing and treat a missing `dir` as empty.

### 5.2 Fingerprint

The size of each listed file is read with `stat()` (`_stat64()` on Windows, because `indigo_uni_io.h` maps `stat` to the 32-bit `_stat` there). Only files whose size equals the size of a selected record (`size_selected()`, a sorted array searched with `bsearch()`) are fingerprinted with `file_fingerprint()`, which calls `indigo_md5_path_partial(md5, path, INDIGO_FILES_MD5_LEN, &size)` (section 10), the function the server uses for its records. A file that can't be read is left out (logged at `-v`); so is a file whose size changed between the scan and the hash. Cost: one walk and one `stat()` per file, at most 10 KiB read per size candidate.

### 5.3 Matching

The index is an array of `local_file { path, size, md5, order }` sorted by size, md5 and scan order. `index_lookup()` finds the first entry with the record's size and md5 by binary search (`index_lower_bound()`) and counts the equal entries. A record is here when at least one entry matches, under any name in any folder; names are never compared. The first match in scan order is the one shown, the others are counted (`(+N)`, TSV column `matches`). Several server records with equal size and md5 are all here with one local copy. A file downloaded during the run is inserted at once with `index_add()`, so a duplicate record later in the same run is skipped.

### 5.4 A server file is never its own copy

Without this rule, running the tool on the server host with `-d` inside a served folder would make every record here by its own file, and `clean` would remove the only copy. `index_drop_server_files()`:

1. resolves `prefix + path` of every fetched record, converted to native separators, with `indigo_uni_realpath()`; names that do not exist on the tool's host are ignored, which is the normal case for a remote server;
2. resolves every index entry the same way;
3. drops an entry whose resolved path equals that of a record, compared byte-exactly on Linux and case-insensitively on macOS and Windows (`path_compare`), both lists sorted and searched with `bsearch()`;
4. on POSIX also drops an entry with the device and inode of a record (hard links, bind mounts).

It covers `-d` on the served folder, on a parent of it, through a symbolic link to it, and links to served files inside `dir`. On Windows `_fullpath()` does not resolve links or junctions, so there only the resolved spelling is compared.

## 6. HTTP client

### 6.1 Connection

One TCP connection (`connection`) serves the whole run. `http_open()` connects with `indigo_uni_open_client_socket_with_timeout()` (5 s) and sets 30 s socket read and write timeouts. The handle is opened with log level `-INDIGO_LOG_TRACE`: the I/O layer then logs byte counts only, never file data, and the tool logs request lines (`-vv`) and the request and response headers (`-vvv`) itself.

The tool never reads or writes fields of `indigo_uni_handle`. `libindigo_client` is compiled with `INDIGO_CLIENT`, which shrinks the handle's union, so a field written by a tool compiled without it lands on a different member in the library (it was found when the body reads failed with a stale `last_error`).

The server closes an idle keep-alive connection after `INDIGO_HTTP_HEADER_PROGRESS_TIMEOUT` (5 s), for example while `clean` waits for the confirmation. `http_send_request()` therefore reuses the connection only within 2 s of the last completed response (`REUSE_WINDOW`) and reconnects otherwise. A request on a reused connection that fails before the first byte of the status line (write error, end of stream, reset) is sent once more on a new connection: GET is idempotent, and a DELETE that was executed answers 404 on the retry, which counts as success. A failure on a new connection, or a second failure, is a connection error. A connection that breaks after the first byte of the status line arrived, inside the status line or the headers, is `RESULT_LOST`: the request is not repeated (a DELETE may already have been executed), the connection is closed, and for a download or removal only that record fails with `connection-lost`; the next request opens a new connection. The connection is closed after `Connection: close`, an HTTP/1.0 status line, a protocol error or a body that was not read completely.

### 6.2 Requests

```
GET /files HTTP/1.1
GET /files/<encoded prefix> HTTP/1.1
GET /files/<encoded prefix + path> HTTP/1.1
DELETE /files/<encoded prefix + path> HTTP/1.1
```

Headers: `Host: <host>:<port>`, `User-Agent: indigo_files/<version>-<build>`, `Connection: keep-alive`; no body, no `Range`, no `If-None-Match`, no `Accept-Encoding`.

`build_target()` joins prefix and path as the server's `files_join()` does and percent-encodes every byte except `A-Z a-z 0-9 - . _ ~` and `/` (`url_append_encoded()`, upper-case hex). The prefix keeps its leading `/`, giving the documented double-slash form `/files//home/indigo/images/M31%20%2350.fits`, which the server matches as written without its "retry with a leading /" lookup. A Windows prefix gives `/files/C%3A/Users/...`.

The server reads the request line into a 1024-byte buffer and rejects a line that does not fit with its LF, so a request line longer than 1022 bytes (`MAX_REQUEST_LINE`, without CR LF) is not sent: the record fails with detail `too-long`.

### 6.3 Responses

`http_read_response_head()` reads the status line and at most 64 header lines before the empty line (a 65th is a protocol error) with `indigo_uni_read_section2()` (LF terminated, CR ignored, at most 1023 bytes each; longer is a protocol error). The status line must be `HTTP/1.1 DDD` or `HTTP/1.0 DDD`. Header names are case-insensitive; `Content-Length` (decimal digits only), `Connection` (`close` token), `ETag` and `Transfer-Encoding` (always a protocol error) are used. A response other than 204 and 304 without `Content-Length` is a protocol error.

Listing and error bodies are read into memory (`http_read_body()`; an error body over 64 KiB closes the connection instead, `http_discard_body()`). File bodies are streamed (section 7). All waits go through `http_wait()`, which waits in 250 ms slices so an interrupt is noticed; 30 s without a byte is a timeout. A timeout is a server error for listings and a failed record for downloads and removals (the connection is reopened for the next request).

Listing bodies: `GET /files` gives one prefix per line. `GET /files/<prefix>` gives `<path>\t<size>\t<md5>` lines; `add_record()` ignores a line without exactly three fields, with a non-numeric size or a md5 that is not 32 hex digits (logged at `-v`), as the server ignores invalid list lines. A 404 for a prefix listing (the prefix disappeared meanwhile) is an empty listing with a warning; any other non-200 listing status is a server error.

## 7. Download (`download_record()`)

1. `local_name_valid()` checks the record path, because the server is a trust boundary: not empty, not absolute (`/`, `\`, a drive letter `X:` on every platform), no empty, `.` or `..` component, no TAB, CR or LF, short enough for `PATH_MAX` with `dir`, and not ending with `.part`, the tool's temporary names (such a record would otherwise be downloaded again on every run, as `.part` files are never indexed). On Windows also no `\ : * ? " < > |` or control characters, no component ending with a dot or a space and no reserved device name (`CON`, `PRN`, `AUX`, `NUL`, `COM1-9`, `LPT1-9`, with or without extension). A failing record is `unsafe-name`.
2. The target is `dir` + native separator + the path with native separators (`local_path()`). `free_name()` keeps it when nothing of that name exists (checked with `lstat()`, `_stat64()` on Windows) and otherwise inserts `_N` before the last extension of the base name, N = 1, 2, ... up to 9999 (`M31_0002.fits` -> `M31_0002_1.fits`, `log` -> `log_1`, `a.b.fits` -> `a.b_1.fits`). Two prefixes with the same relative path therefore both land in `dir`.
3. `-n` prints the `would get` line (`would move` for `move` in the human output) with the name it would get and stops.
4. Missing parent folders are created (`make_parent()`), then the GET is sent. `download_accepted()` checks the status (404 `not on the server any more`, 403 `forbidden (the file resolves outside its prefix)`, 400/405/501 `rejected request (HTTP nnn)`, others `HTTP nnn`), that `Content-Length` equals the record size (`changed-size`) and that an `ETag` equals the record md5 (`changed-md5`); a mismatch closes the connection without reading the body.
5. `stream_body()` reads the body in 128 KiB chunks with `indigo_uni_read_available()` after `http_wait()` and writes each to `<name>.part`. An existing entry of that name, a leftover of an interrupted run or a symbolic link, is removed first with `indigo_uni_remove()`, so a link is never followed; then `indigo_uni_create_file()` creates the file. That call can't create exclusively (`O_EXCL`/`O_NOFOLLOW` are not available through `indigo_uni_io`, which this ticket leaves unchanged), so an entry created by another writer between the removal and the creation is the remaining race. The first 10240 bytes are kept in a buffer; the file is never held in memory.
6. Verification: the received size equals the record size (`verification-size`) and `indigo_md5()` of the kept bytes equals the record md5 (`verification-md5`); the `.part` file is synchronized (`indigo_uni_sync_file()`) and closed. Hashing the kept bytes equals `indigo_md5_path_partial()` over the same bytes, so the file is not read back.
7. Right before the rename the chosen name is checked again; if it was taken meanwhile, `free_name()` picks the next one. `indigo_uni_replace_file()` renames the `.part` file. That function replaces an existing destination, so "never overwrite" relies on the final check; a concurrent writer creating the same name between check and rename is the remaining race.
8. The downloaded file is added to the index (`index_add()`).

Any failure after the `.part` file was created removes it. A stalled or lost body fails the record with `timeout` or `connection-lost`; the next request reconnects, and a failure to reconnect then ends the run with exit 2. There is no resume, the server ignores `Range`.

## 8. get, move and clean

`run_get()` serves `get` and `move`. A selected record that is here is counted (`already here`) and gets no line, unless `-a` is given; every other record is downloaded with `download_record()`. For `move`, each record that is here afterwards, downloaded and verified in this run or here before, is removed through `delete_verified()`, without confirmation, because it removes only verified local copies. A record whose download failed is never removed, so `move` never removes a new file. `-a` re-downloads records that are here first but never relaxes the requirement of the removal. In the human output `download_record()` does not print the `got` line of a `move` but keeps its tail in `got_tail` (`got_pending`); `delete_record()` turns it into one `moved` line on 204 or 404, and `flush_got()` prints the `got` line otherwise, before the `fail` line of a failed removal, before the error of a removal that stops the run, or after an interrupt. The TSV output keeps the separate `got` and `removed`/`gone` records.

`run_clean()` takes the selected records that are here, or all selected records with `-f`; the others are counted as `new left on the server`. Unless `-y` or `-n`, and only when something is to be removed, `confirm()` asks once on stderr before the first removal and reads one line from stdin (`read_answer()`, blanks around it ignored):

- when every record to be removed is here: `Remove N files (size) from host:port? Local copies are here. [y/N]`; only `y` or `yes`, case-insensitive, confirms;
- with `-f` and records that are not here: `Remove N files (size) from host:port? M of them (size) are NOT here and will be lost. Type 'yes' to remove them:`; only `yes` in lower case confirms (compared with `strcmp()` after the blanks are removed), `y`, `Yes` and `YES` do not.

Anything else, end of input or an interrupt aborts with exit 4 and nothing is removed. Without `-f`, `delete_verified()` first re-verifies the local copy with `reverify_local()`: the matching files are fingerprinted again, a file that no longer matches is removed from the index and the next match is tried; a record without any fails with detail `not-here`. With `-f` the DELETE is sent without re-verification. `delete_record()` sends the DELETE:

| Status | Result | Counts as |
| --- | --- | --- |
| 204 | `removed` | removed |
| 404 | `gone` (the server dropped the record) | removed |
| 403 | `forbidden (permission, or the file resolves outside its prefix)` | failure |
| 500 | `server error` | failure |
| 400, 405, 501 | `rejected request (HTTP nnn)` | failure |
| other | `HTTP nnn` | failure |

## 9. Output and exit codes

Results go to stdout; warnings, errors and the clean question to stderr. Sizes in the human output are decimal with three significant digits (`format_size()`: `950 B`, `20.0 kB`, `3.00 kB`, `12.6 MB`, `140 MB`, `1.20 GB`). Local paths are relative to `dir` with `/` separators.

Human lines (`print_action()`): `  <action> <size, 7 columns>  <path><tail>`, indented by two spaces, the action padded to 7 columns, or 12 in a dry run. The path is the record path relative to its prefix. `print_heading()` prints the header line `host:port prefix` before the first file line of each prefix, after ending the previous group with `end_block()`; with exactly one prefix `print_totals_heading()` prints it before the totals when no file line did, so that output always starts with it, and ends the last group. `end_block()` prints, with more than one prefix, the indented subtotal of the group's prefix (counted per prefix in `tallies`), then a blank line; with one prefix only the blank line. The totals are the last line, without location and without a dash, and cover all prefixes, also prefixes without a group.

| Command | Lines | Totals | Subtotal (several prefixes) |
| --- | --- | --- | --- |
| list | `here` with `  as <local>` when the local copy has another name than the path and ` (+N)` for N more copies; `new` | `N files, <size>: H here (<size>), W new (<size>)` | `N files, <size>: H here, W new` |
| get | `got` (with `  as <local>` for a free name), `fail` with `: <reason>` | `D downloaded (<size>), H already here, F failed` | `D downloaded, H already here, F failed` |
| move | `moved` (with `  as <local>` for a free name) for a file downloaded and then removed or found gone (204 or 404); `got` followed by `fail` when the removal of a downloaded file fails; `removed` or `fail` for a file that was here; `fail` for a failed download | as get, plus `, R removed from the server` | as get, plus `, R removed from the server` |
| clean | `removed`, `gone` (` (was already removed from the server)`), `fail` | `R removed (<size>), F failed` and `, W new left on the server` when W > 0 | `R removed, F failed` and `, W new left on the server` when W > 0 |

Quoting for a terminal (`quote_names`, set in `main()` when the output is human and stdout is a terminal: `isatty(fileno(stdout))`, on Windows `_isatty(_fileno(stdout))`; `setlocale(LC_CTYPE, "")` then, as `ls` does). `shell_quote()` reproduces the GNU coreutils quoting style `shell-escape`, the default of `ls` on a terminal:

- A path is printed as is unless it contains a character that needs quoting: space, `'`, `` ! " $ & ( ) * ; < = > ? [ \ ^ ` | ``, `#` or `~` as its first character, `{` or `}` as the whole path, or an unprintable character.
- Unprintable (`printable_length()`): ASCII control characters and DEL, invalid UTF-8 (overlong, surrogates, above U+10FFFF, truncated) and characters for which `iswprint()` of the locale is false (in the C locale every non-ASCII character, in a UTF-8 locale for example U+0080..U+009F and unassigned code points). Server paths are UTF-8; on Windows a code point above `WCHAR_MAX` counts as printable.
- A path with a `'` whose other characters are all safe inside double quotes (no unprintable character, none of the special characters above except space and `'`, `#` and `~` only at the start, `{` and `}` only alone) is printed as `"<path>"`.
- Otherwise it is enclosed in `'...'`; `'` is written as `'\''`; a run of unprintable bytes as `'$'\a\b\t\n\v\f\r'` letters or three-digit octal escapes per byte, continued after the run with `''`, so `ctl<0x01>.fits` gives `'ctl'$'\001''.fits'`.

`print_action()` quotes the record path and `local_suffix()` the local name; without a terminal both print the path itself. The quoted text is allocated from the length of the path (at most 7 bytes per byte, `'$'\ooo`), and the `  as <local>` tails are allocated too, so a path of any length is printed whole. Alignment as in `ls -l`: when a path of a block is quoted, every unquoted path of the block gets one leading space; the local name after `  as ` is quoted but never padded, like the target of a link. Lines are printed while records are processed, so `prepare_alignment()` decides per prefix before the first line (`aligned_blocks`) from the selected records that may print a line: all for list and move, for get only those that are not here (all with `-a`), for clean only those that are here (all with `-f`). In get the index only grows and in clean it only shrinks, so the prediction may add a space a block did not need (a duplicate downloaded earlier in the run), but never misses one. Header lines, subtotals, totals, TSV and stderr messages are not quoted.

A dry run prints `would get` and `would remove` lines, for `move` one `would move` line per new file and `would remove` for a file that is here, and `would be downloaded` and `would be removed` in the totals and subtotals. The totals are printed also after a declined confirmation or an interrupt.

TSV (`--tsv`): no header lines and no totals; TAB, CR, LF and `\` in local paths are written as `\t`, `\r`, `\n`, `\\` (`tsv_escape()`); server prefixes and paths cannot contain TAB, CR or LF.

| Command | Columns |
| --- | --- |
| list | `state` (here/new), `prefix`, `path`, `size`, `md5`, `local`, `matches` |
| get, move, clean | `action`, `prefix`, `path`, `local`, `detail` |

Actions and details:

| Action | `local` | `detail` |
| --- | --- | --- |
| `got` | the new file | `200`, or `name-taken` when a free name was used |
| `removed` / `gone` | empty | `204` / `404` |
| `fail` | empty | the HTTP status, or `not-here`, `too-long`, `unsafe-name`, `no-free-name`, `changed-size`, `changed-md5`, `verification-size`, `verification-md5`, `timeout`, `connection-lost`, `local-error` |
| `would-get` | the name it would get | empty or `name-taken` |
| `would-remove` | the local copy (clean), empty (move) | empty, or `not-here` for a record clean -f would lose |

Records that are here and not downloaded by get or move have no TSV record, as in the human output.

Exit codes (`exit_code()`, precedence 4, 2, 3):

| Code | Meaning |
| --- | --- |
| 0 | everything requested was done, including "nothing to do" and patterns without matches |
| 1 | usage or local setup error: options, arguments, `-d` missing for list/clean or not a folder, scan failure |
| 2 | server error: cannot connect, listing failed, protocol error, connection lost and not re-established (remaining records are not processed) |
| 3 | one or more records failed, including a removal without a verified local copy, also in a dry run |
| 4 | aborted: confirmation declined or unanswered, or interrupted |

## 10. Interrupt

`SIGINT` and, on POSIX, `SIGTERM` set a `volatile sig_atomic_t` flag. On POSIX the handler is installed with `sigaction()` without `SA_RESTART`, so the flag also ends a pending confirmation read; `SIGPIPE` is ignored. Windows uses `signal()`. The flag is checked between chunks, requests and records and after the prompt. On an interrupt the current `.part` file is removed, no further request is sent (in particular no removal by `move`), the totals are printed and the exit code is 4. Completed downloads stay.

## 11. libindigo: partial-file MD5

`indigo_libs/indigo/indigo_md5.h` declares, next to `INDIGO_PARTIAL_MD5_LEN`:

```c
#define INDIGO_FILES_MD5_LEN 10240
INDIGO_EXTERN bool indigo_md5_path_partial(char digest[33], const char *path, const long use_length, long long *size);
```

`indigo_md5_path_partial()` (`indigo_libs/indigo_md5.c`) opens the file with `indigo_uni_open_file(path, -INDIGO_LOG_TRACE)`, reads it with `indigo_uni_read_available()` into a 16 KiB stack buffer until `use_length` bytes or end of file, feeding each chunk to `md5_update()`, and finalizes. `use_length` <= 0 hashes nothing. With `size` not NULL it reports the file size from `stat()` (`_stat64()` on Windows). A failed open, read or size query returns false and leaves `digest` and `size` unchanged. MD5 does not depend on chunking, so the result equals `indigo_md5()` over the same bytes. It lives in `libindigo` and `libindigo_client` (both build `indigo_md5.c`) and is exported from the Windows DLL through `INDIGO_EXTERN`.

The server's `files_digest()` (`indigo_libs/indigo_server_tcp.c`) keeps its regular-file check and its size from `stat()` and computes the record md5 with `indigo_md5_path_partial(md5, file, INDIGO_FILES_MD5_LEN, NULL)`, so tool and server share one implementation; the private `FILES_MD5_LENGTH` was removed. The records are byte-identical to the previous ones.

`indigo_md5_file_partial()`, used by external applications (Ain Imager), keeps its signature, `void` result and its results for successful reads. Internally it no longer allocates `use_length` bytes with an unchecked `malloc()`; it reads with `fread()` into a 16 KiB stack buffer in a loop until `use_length` bytes, end of file or an error, hashing what was read. It still reads from the current position and leaves the position after the bytes read.

## 12. Build integration

- `indigo_tools/Makefile`: `indigo_files` in `TOOL_NAMES` (built, installed and uninstalled with the other tools), linked with `$(INDIGO_CLIENT_LIBS)` like `indigo_prop_tool`.
- Visual Studio: `indigo_tools/indigo_files.vcxproj` and `.vcxproj.filters`, copies of the `indigo_prop_tool` project (x64 and ARM64, Debug and Release, `indigo.lib`, reference to `indigo_libs/indigo.vcxproj`), in `indigo_windows.sln`.
- Xcode: file references for `indigo_files.c` and `doc/INDIGO_FILES_DESIGN.md` (group `indigo_tools`), `INDIGO_FILES_GUIDE.md` (`indigo_docs`) and `test_indigo_files_tool.c` (integration tests), and a command line tool target `indigo_files` built like `indigo_prop_tool` from the framework sources with `INDIGO_CLIENT`, plus `indigo_md5.c`.
- Windows specifics in the tool: `_stat64()`, `GetTickCount64()` for the monotonic clock, `signal()`, the stricter name rules of section 7, case-insensitive path comparison; no POSIX-only call outside `#if` branches.

## 13. Tests

`indigo_test/integration/test_indigo_files_tool.c` (`make -C indigo_test test-indigo-files-tool`, part of `test-integration`) runs the built tool against a server started in the test process on an ephemeral loopback port. The server source is compiled into the test with `INDIGO_HTTP_HEADER_PROGRESS_TIMEOUT=0.5`, so the idle keep-alive close happens within the tool's reuse window. Files are synthetic patterns registered with `indigo_start_serving()`; the configuration folder is private (`indigo_test_use_private_home()`); the tool runs through `fork()`/`execv()` with stdin from a pipe. A small fake server in the test process covers responses the INDIGO server never sends: 64 header lines accepted and 65 rejected, a connection that breaks inside the headers of a GET and of a DELETE (only that file fails, the DELETE is sent once), a file already gone at the DELETE of a move (404), a DELETE answered with 500, a listing answered with 500, and a GET that stalls inside the body until the tool closes the connection. Cases: the header line with one prefix (also without file lines) and per prefix group with several, indented file lines and the blank line after each group, the per-prefix subtotals of list, get and the dry runs of get, move and clean with two prefixes, real move and clean with two prefixes and failures in both groups (exact output), the exact totals line, the server as first argument, `-r` and `-p` precedence, the warning for a first argument combined with `-r`, list states and totals, TSV without header and totals for every command, index exclusions, patterns (anchoring, `*` across `/`, `?`, sets, negated sets, escape, case-sensitive, OR, several prefixes, a command name after the command, unmatched patterns, the shell-expansion hint for a name below `-d` and for an absolute local name, `-m` and `--match` rejected as unknown options), get of new records, no line for records that are here, `-a`, name collisions, verification failures, the clean y/N confirmation, clean `-f` with the typed lower-case `yes` (`y`, `ye`, `Yes`, `YES` refused), 404 `gone`, 403 (link outside the prefix, read-only folder), move never removing new or failed records, the `moved` and `would move` lines of move, a failed removal after a download (`got` followed by `fail`, read-only folder), a file gone at the removal (`moved`, TSV `got` and `gone`), a DELETE answered with 500 (`got` followed by `fail: server error`), a listing answered with 500 (exit 2, `-vvv` request headers), a local copy changed while clean waits for its answer (re-verification `fail`), SIGINT at the clean question (exit 4, nothing removed, totals printed), SIGINT during a download of get and of move (exit 4, the `.part` file removed, no local file, no DELETE, totals printed), every long option and `-h`/`-v` taking effect (`--dry-run`, `--dir`, `--remote-server`, `--port`, `--force`, `--yes`, `--enable-debug`, `--enable-trace`), percent-encoded names, dry runs, reconnection, self-copy detection, exit codes, the request line limit and unsafe names, the header limit, lost headers, `.part` handling (records ending with `.part` refused, a symbolic link at `<name>.part` replaced without touching its target), and quoting on a terminal: the tool runs with stdout on a pseudo-terminal (`openpty()`, output processing off, linked with `-lutil` on Linux) and the exact output of list, get, a get dry run, a clean dry run and a move with a `fail` line is compared, covering a space (the path `m101/m101_2026-12-12_Light_Filter #3_idx001_9d89fedee6f88cd3074e7e0eed8ef668.fits`), a single quote alone (double quotes) and with `$` (`'\''`), `#` in the middle and at the start, a control character, the aligning space and a block without it, the quoted `as` name, the same list to a file with literal names, `--tsv` on the terminal unchanged, and long paths printed whole: paths of about 3000 and 4000 bytes of `<0x01>'` pairs quoted on a terminal (about 5.5 output bytes per byte) and a path of about 4000 plain bytes to a file and on a terminal.

`indigo_test/unit/test_md5.c` checks `indigo_md5_path_partial()` (short, exact, longer and empty files, missing file, optional size, equality with `indigo_md5()` across the 16 KiB chunk boundary) and `indigo_md5_file_partial()` against digests computed with Python `hashlib`, including the file position. `indigo_test/integration/test_server_files.c` proves the server records are unchanged.

Not covered automatically: a timeout (the tool's timeouts are too long for the suite; the timeout path shares the per-file failure handling of a lost connection) and Windows behaviour (the suite is POSIX only).

## 14. Known limitations

- Presence relies on size and the MD5 of the first 10240 bytes. Two different files of equal size with equal first 10 KiB count as copies; for INDIGO images the header makes that practically impossible, but `clean` and `move` rely on it.
- A network mount of the server's folder under a different path is not detected as a server file (section 5.4); on Windows neither is a link or junction to a served file.
- No resume.
- The "never overwrite" rename, and the creation of the `.part` file after a leftover was removed, have a small race against a concurrent writer (section 7).
- Windows: `indigo_uni_io` file functions use the ANSI API, so names outside the active code page can't be written or indexed. `indigo_md5_path_partial()` opens files through `indigo_uni_open_file()` and gains UTF-8 support if `indigo_uni_io` adopts the wide-character API.
- The server's own `files_digest()` still checks files with the 32-bit `stat()` on Windows, so files of 2 GB and more are probably not registered there.
- `/files` has no access control.
