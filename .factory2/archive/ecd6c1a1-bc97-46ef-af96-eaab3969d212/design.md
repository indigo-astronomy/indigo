# indigo_files: design

Ticket: ecd6c1a1-bc97-46ef-af96-eaab3969d212
Status: proposal for owner approval (design stage); open questions answered by the owner

This design turns the owner decisions of 2026-12-14 into a concrete specification. The
agreed points (commands, selector form, options, presence by MD5 + size, download into
`<file>.part` with verification and rename, no overwrite, keep-alive, no resume, delete
safety, status codes, deliverables) are fixed; this document only details them. The
owner's answers to the design-stage questions are recorded in
[Owner decisions](#13-owner-decisions) and are requirements as well.

Sources it relies on:

- `indigo_docs/SERVER_FILE_ACCESS.md` (authoritative /files API);
- `indigo_libs/indigo_server_tcp.c` (`serve_files()`, `http_header_ready()`, request line
  buffer `BUFFER_SIZE` 1024, `INDIGO_HTTP_HEADER_PROGRESS_TIMEOUT` 5 s);
- `indigo_libs/indigo/indigo_uni_io.h` and `indigo_uni_io.c` (client sockets, files,
  `indigo_uni_scandir_tree()`, `indigo_uni_mkdir()`, `indigo_uni_replace_file()`);
- `indigo_libs/indigo/indigo_md5.h` and `indigo_md5.c` (`indigo_md5()`,
  `indigo_md5_file_partial()`), extended by this ticket (section 9.3);
- `indigo_tools/indigo_prop_tool.c` (command and option style, `parse_remote_server()`);
- `indigo_test/integration/test_server_files.c` and `test_indigo_solver_tool.c` (in-process
  server on loopback, running a built tool from a test).

## 1. Command line

```
indigo_files prefixes [options]
indigo_files list     [options] [selector ...]
indigo_files get      [options] [selector ...]
indigo_files delete   [options] selector [selector ...]
indigo_files -h | --help
```

The command is the first argument, as in `indigo_prop_tool`. Options and selectors may
follow in any order; `--` ends the options, so a selector may start with `-`. Without
arguments, or with `-h`, the help is printed and the exit code is 0.

### 1.1 Options

| Option | Commands | Meaning |
| --- | --- | --- |
| `-h`, `--help` | all | print help, exit 0 |
| `-r`, `--remote-server host[:port]` | all | server host, default `localhost`; a port given here sets the port (same parser as `indigo_prop_tool`, IPv6 literals are not supported, as there) |
| `-p`, `--port port` | all | server port, default 7624; the last of `-r host:port` / `-p` wins |
| `-v`, `-vv`, `-vvv` (`--enable-info`, `--enable-debug`, `--enable-trace`) | all | INDIGO log level, parsed by `indigo_start()` exactly as for other tools; `-vv` logs each request and status line, `-vvv` also the headers |
| `-d`, `--dir dir` | list, get, delete | local folder, default `.` |
| `-f`, `--force` | get, delete | get: download present records too; delete: delete records that are not present locally |
| `-m`, `--missing` | list | show only missing records |
| `-x`, `--delete-after` | get | delete a record on the server once it is present locally (section 5.4) |
| `-y`, `--yes` | delete | do not ask for confirmation |
| `-n`, `--dry-run` | get, delete | show what would be done; no download, no deletion, no prompt |
| `--tsv` | prefixes, list, get, delete | machine readable output (section 7) |

Rules:

- An unknown option, a missing option argument, an invalid port (outside 1..65535) or a
  `-r` value the parser rejects is a usage error (exit 1). Unlike `indigo_prop_tool`,
  unknown options are **not** silently ignored: a mistyped `--dry_run` must never lead to a
  real deletion.
- An option that does not apply to the command (for example `-x` with `list`, `-m` with
  `get`) is a usage error.
- `delete` without a selector is a usage error; `delete '*'` deletes everything explicitly.
- `prefixes` takes no selector (usage error).

### 1.2 Selectors

```
selector  = [ prefix ":" ] path-glob
```

A selector chooses records. A record is selected when at least one selector matches it;
without selectors (list, get) every record is selected.

Parsing (server prefixes are known from `GET /files` before selectors are applied):

1. If the selector starts with `P:` for a server prefix `P`, or with `P':` where `P'` is
   `P` without its trailing `/`, the longest such `P` is the prefix and the remainder is the
   path glob. An empty remainder means `*`.
2. Otherwise the whole selector is a path glob applied to the records of every prefix.

This keeps Windows prefixes such as `C:/Users/peter/indigo_image_cache/` unambiguous: the
drive colon is part of a known prefix and is never taken as the separator. A selector that
names an unknown prefix falls under rule 2 and normally matches nothing.

A selector that matches no record prints a warning on stderr
(`indigo_files: 'M33*' matches no file`); it does not change the exit code.

### 1.3 Glob semantics

INDIGO has no glob matcher (no `fnmatch()` use in `indigo_libs`, and `fnmatch()` is not
available with MSVC; `PathMatchSpec()` is Windows only with different rules). The tool
therefore has its own small matcher, `glob_match()`, identical on all platforms:

- the glob is matched against the whole record path (anchored at both ends), the
  subfolder included, e.g. `2026-12-10/M31/M31_0001.fits`;
- `*` matches any sequence of characters, including `/` and the empty sequence
  (`*.fits` selects FITS files at any depth, `2026-12-10/*` everything below that folder);
- `?` matches exactly one character; a UTF-8 multi-byte sequence counts as one character;
- `[...]` matches one character of a set; ranges `a-z`; `!` or `^` as the first character
  negates the set; `]` as the first character is literal;
- `\` makes the next character literal (`\*`, `\?`, `\[`);
- matching is case-sensitive on all platforms (the server compares paths byte-exactly);
- an unterminated `[` is matched literally.

The selector must be quoted so the local shell does not expand it
(`indigo_files get 'M31_*.fits'`); the user guide states this prominently.

The matcher is an iterative backtracking implementation (one saved `*` position), linear
in practice and without recursion.

## 2. Program flow

All commands:

1. Parse arguments (no network, no file access); usage errors exit 1.
2. `indigo_start()` (log level from `-v`, `WSAStartup()` on Windows), install signal
   handlers (section 6.6), ignore `SIGPIPE` on POSIX.
3. `GET /files` for the prefixes. Failure to connect or a non-200 response exits 2.
4. `prefixes`: print and finish.
5. Resolve selectors (1.2) and fetch `GET /files/<prefix>` for every prefix that a
   selector can match (every prefix when a selector has no prefix part).
6. Build the local index of `-d dir` (section 3), restricted to the sizes of selected
   records.
7. Run the command (sections 5.1-5.4) and print results.
8. `indigo_stop()`; exit code per section 8.

## 3. Local index

### 3.1 Scan

`indigo_uni_scandir_tree(dir, &list, filter, 64, INT_MAX)` lists the regular files below
`dir` recursively with relative `/`-separated names. Its documented behaviour is kept:

- hidden folders (name starting with `.`) and symbolic links to folders are not entered;
- symbolic links to regular files are listed (counted by the content they point to);
- other entry types (devices, sockets, dangling links) are not listed.

The filter callback additionally skips:

- names ending with `.part` (the tool's own temporary files, section 6.4);
- hidden files (name starting with `.`), consistent with hidden folders and excluding
  macOS `._*` AppleDouble files.

`get` creates `dir` when it does not exist (`indigo_uni_mkdir()`); `list` and `delete`
require an existing folder (exit 1 otherwise), so a mistyped `-d` cannot silently make
every record "missing" in a listing that the user then acts on.

### 3.2 Fingerprint and cost

For every listed file the size is taken with `stat()` (on Windows `_stat64()`, because
`stat` maps to `_stat` with a 32-bit size in `indigo_uni_io.h`, and AVI/SER files can exceed
2 GB). Only files whose size equals the size of at least one selected record are hashed,
with the new libindigo function
`indigo_md5_path_partial(digest, path, INDIGO_FILES_MD5_LEN, &size)` (section 9.3): the
MD5 of the first 10240 bytes, or of the whole file when shorter. The server's
`files_digest()` uses the same function, so the tool and the server compute the
fingerprint with one implementation. A file the function cannot read (it returns false)
is left out of the index with a warning at `-v`; a size it reports that differs from the
scan (the file changed meanwhile) also leaves the file out. Files of other sizes can never
match and are not read.

Cost: one directory walk plus one `stat` per file, and at most 10 KiB read per
size-candidate. 10 000 candidate files read about 100 MB.

### 3.3 Matching

The index is an array of `{ relative path, size, md5 }` sorted by `(size, md5, scan order)`
and searched with `bsearch()`. A record is **present** when at least one index entry has
equal size and md5, under any name and in any folder; otherwise it is **missing**. Names
are never compared.

- Several local files matching one record: the first in scan order (files of a folder
  before its subfolders, alphabetical) is shown; the count of further matches is shown as
  `(+N)` in the human output and as a column in `--tsv`.
- Several server records with the same size and md5 (duplicates on the server): each is
  present when one local copy exists; `get` downloads only the first of them, because the
  downloaded file is added to the index at once and the others are then present (unless
  `-f`).
- A file downloaded during the run is added to the index immediately with the
  fingerprint verified during the download.

### 3.4 A server file is never its own copy (owner decision)

A local file that is itself one of the server's registered files never counts as a local
copy. Without this rule, running the tool on the server host with `-d` pointing into a
served folder would make every record present by its own file, and `delete` would remove
the only copy.

Detection, after the listings are fetched and before the index is used:

1. For every record in the fetched listings (all prefixes fetched, not only the selected
   records), the server-side name `prefix + path` (joined as in 4.3, `/` converted to the
   native separator) is resolved with `indigo_uni_realpath()`. A name that does not exist
   locally does not resolve and is ignored; this is the normal case when the server runs on
   another host.
2. Every index entry (`dir` + relative path) is resolved the same way.
3. An index entry whose resolved path equals the resolved name of any record is dropped
   from the index. The comparison is byte-exact on Linux, and case-insensitive on Windows
   and macOS, whose default file systems are case-insensitive.
4. On POSIX the comparison is completed by file identity: `stat()` device and inode
   numbers equal means the same file even under different names (hard links, bind
   mounts). On Windows only the path comparison is used.

The rule applies to all commands (list shows such records as missing, get downloads them
into `dir` under a free name, delete refuses them without `-f`). It is portable:
`indigo_uni_realpath()` is `realpath()` on POSIX and `_fullpath()` on Windows. On Windows
`_fullpath()` does not resolve symbolic links or junctions, so a link to a served file is
detected only through its resolved spelling; this is documented in the guide (section 11).
Only records that are resolvable on the tool's host can be detected; the rule does not
depend on whether `-r` names the local host.

## 4. HTTP client

### 4.1 Connection

One `indigo_uni_handle` TCP connection is used for the whole run:

- opened with `indigo_uni_open_client_socket_with_timeout(host, port, SOCK_STREAM, 5 s)`;
  read and write timeouts are set with `indigo_uni_set_socket_read_timeout()` /
  `..._write_timeout()`;
- every request is sent with `Connection: keep-alive`; the connection is closed after a
  response with `Connection: close`, an HTTP/1.0 status line, a protocol error or a body
  that was not read completely;
- the server closes an idle keep-alive connection after about 5 s
  (`INDIGO_HTTP_HEADER_PROGRESS_TIMEOUT`), which happens at least while `delete` waits for
  the confirmation and may happen during a long local scan. The client therefore reuses a
  connection only when its last response completed less than 2 s ago and otherwise
  reconnects before sending. In addition, when a request on a reused connection fails
  before the first byte of the status line arrives (write error, reset or end of stream),
  the request is sent once more on a new connection. This is safe for both methods: GET is
  idempotent, and a DELETE that was in fact executed answers 404 on retry, which is
  success (section 5.3);
- a failure on a new connection, or a second failure, is a connection error.

### 4.2 Requests

```
GET /files HTTP/1.1
GET /files/<encoded prefix> HTTP/1.1
GET /files/<encoded prefix + path> HTTP/1.1
DELETE /files/<encoded prefix + path> HTTP/1.1
```

Headers sent: `Host: <host>:<port>`, `User-Agent: indigo_files/<version>-<build>`,
`Connection: keep-alive`. No body, no `Content-Length`, no `Accept-Encoding`, no
`If-None-Match`, no `Range` (the server supports none of those for a download).

### 4.3 Target encoding

Exactly as in SERVER_FILE_ACCESS.md "URLs": every byte except the unreserved characters
`A-Z a-z 0-9 - . _ ~` and `/` is written as `%HH` (upper-case hex), bytes of UTF-8 names
included; `+` is encoded as `%2B`, a space as `%20`.

- The joined name is `prefix + path`, with a `/` inserted when the prefix does not end
  with one (as the server's `files_join()`).
- The prefix is encoded **with** its leading `/`, giving the documented double-slash form
  `/files//home/indigo/images/M31%20%2350.fits`. The server then matches the target as
  written and never falls back to the "retry with a leading /" lookup, so a POSIX prefix
  cannot be confused with a relative one. A Windows prefix becomes
  `/files/C%3A/Users/peter/indigo_image_cache/M31_0001.fits`.
- The server reads the request line into a 1024-byte buffer. A request line that would
  exceed 1023 bytes is not sent; the record fails with
  `name too long for the server's request line` (counts as a failed file).

### 4.4 Response parsing

- Status line and header lines are read with `indigo_uni_read_section2()` (terminator
  `\n`, `\r` ignored), at most 1024 bytes per line and 64 header lines; longer is a
  protocol error.
- Status line: `HTTP/1.1 <3 digits> <reason>` or `HTTP/1.0 ...`; anything else is a
  protocol error.
- Header names are case-insensitive. Used headers: `Content-Length` (decimal digits only,
  64-bit), `Connection` (`close` token), `ETag` (quoted md5), `Transfer-Encoding` (any
  value is a protocol error, the API never sends it).
- A response with status other than 204 and 304 must carry `Content-Length`; otherwise
  it is a protocol error and the connection is closed.
- Bodies of listings and error responses are read into memory (listings grow with
  `indigo_safe_realloc()`; there is no size limit on the server side either). The body of
  a file download is streamed (section 6).
- Timeouts: first byte of the status line 30 s; body stall (no byte for) 30 s; write 30 s.
  A timeout is a connection error for listings and a failed file for downloads/deletions
  (the connection is closed and reopened for the next request).

### 4.5 Listing bodies

- `GET /files`: one prefix per LF terminated line, in list order; empty body means no
  records.
- `GET /files/<prefix>`: `<path>\t<size>\t<md5>\n` per record. A line without exactly
  three fields, with a non-numeric size or an md5 that is not 32 hex digits is ignored
  with a warning at `-v`; it is not an error, mirroring how the server treats invalid
  list lines.
- A 404 for a prefix listing (the prefix disappeared between the two requests) gives an
  empty listing with a warning. Any other non-200 status of a listing is a server error
  (exit 2).

## 5. Commands

### 5.1 prefixes

`GET /files`; prints the prefixes in server order, one per line (the same in `--tsv`).

### 5.2 list

Prints every selected record with its state; `-m` prints only missing records. For a
present record the local match is shown (relative to `dir`, `/` separators). Output in
section 7.

### 5.3 delete

1. Classify the selected records: **deletable** (present, or any record with `-f`) and
   **refused** (missing without `-f`).
2. Print the deletable records and the refused ones (`refused: not present locally`).
3. Unless `-y` or `-n`: ask on stderr
   `Delete N files on host:port? [y/N] ` and read one line from stdin. Only `y` or `yes`
   (case-insensitive, surrounding blanks ignored) confirms. Anything else, end of input
   (non-interactive stdin) or an interrupt aborts with exit 4 and nothing is deleted.
   With zero deletable records nothing is asked.
4. For each deletable record, in listing order:
   - without `-f`, re-verify the local match immediately before the request: the matched
     file is opened again and its size and md5 recomputed; if it no longer matches, the
     next match is tried, and with none left the record is refused;
   - `DELETE`, then by status:

| Status | Result | Counts as |
| --- | --- | --- |
| 204 | `deleted` | success |
| 404 | `gone` (already missing; the server dropped the record) | success |
| 403 | `failed: forbidden (permission, or the file resolves outside its prefix)` | failure |
| 500 | `failed: server error` | failure |
| 400, 405, 501 | `failed: rejected request (HTTP nnn)` - indicates a client bug or a non-INDIGO server | failure |
| other | `failed: HTTP nnn` | failure |

`-n` prints `would delete` / `refused` and asks nothing.

### 5.4 get

For each selected record, in listing order:

1. Present and no `-f`: `skipped (present as <local>)`.
2. Otherwise compute the target `dir/<path>` (section 6.2), download it (section 6),
   verify and rename. Status of the file GET:

| Status | Result |
| --- | --- |
| 200 | stream, verify, rename -> `downloaded` |
| 404 | `failed: not on the server any more` |
| 403 | `failed: forbidden (the file resolves outside its prefix)` |
| 400, 405, 501 | `failed: rejected request (HTTP nnn)` |
| other (304 is never expected, no `If-None-Match` is sent) | `failed: HTTP nnn` |

3. With `-x`, once the record is present (downloaded now, or present before), it is
   deleted on the server immediately, with the same re-verification and status handling
   as `delete` (5.3), and reported as `deleted on server` / `gone`. A record whose download
   failed is never deleted; `-x` asks no confirmation, because it deletes only verified
   local copies. With `-f`, `get -x` re-downloads present records first; `-f` does not
   relax the presence requirement for the deletion (owner decision).

`-n` prints `would download -> <local>` (with the name chosen by 6.2 at that moment) and,
with `-x`, `would delete on server`; nothing is transferred.

## 6. Download

### 6.1 Streaming

- The 200 response must carry `Content-Length` equal to the record size; otherwise the
  body is not read, the connection is closed (the body would have to be drained) and the
  record fails with `changed on the server (size)`. An `ETag` different from the record
  md5 fails it the same way (`changed on the server (md5)`) - the record was re-registered
  between listing and download.
- The body is read in 128 KiB chunks (the server's `FILES_BODY_BUFFER`) with
  `indigo_uni_read_available()` after `indigo_uni_wait_for_data()` in 250 ms slices, so an
  interrupt is noticed promptly and a 30 s stall is detected. The handle log level is made
  negative during the body, as `indigo_download_blob()` does, so trace logging does not
  dump binary data.
- Each chunk is written with `indigo_uni_write()` to `<target>.part`; the first 10240
  bytes are also kept in a buffer.
- The file is never held in memory as a whole (`indigo_download_blob()` is not used).

### 6.2 Target name

- The record path is validated before anything is written, because the server is a trust
  boundary: not empty; not absolute (`/`, `\`, drive letter); no empty, `.` or `..`
  component; no NUL, CR, LF or TAB; prefix-relative length below `PATH_MAX` with `dir`.
  On Windows additionally no `\ : * ? " < > |` or control characters, no component ending
  with a dot or a space, no reserved device names (`CON`, `PRN`, `AUX`, `NUL`, `COM1-9`,
  `LPT1-9`, with or without extension). A record that fails is `failed: unsafe local name`.
- The target is `dir` + native separator + path with `/` converted to the native
  separator; missing parent folders are created with `indigo_uni_mkdir()`.
- **Free name rule:** if the target name exists (any file, folder or link, checked with
  `stat()`/`lstat()`), `_N` is inserted before the last extension of the base name, with
  N = 1, 2, ... until a free name is found (`M31_0002.fits` -> `M31_0002_1.fits`,
  `M31_0002_1.fits` taken -> `M31_0002_2.fits`; `log` -> `log_1`; `a.b.fits` ->
  `a.b_1.fits`). After 9999 attempts the record fails. Records of two prefixes with the
  same relative path therefore both land in `dir`, the second under a free name.
- The name is chosen before the download and checked once more right before the rename;
  if it was taken meanwhile, the next free name is chosen. An existing local file is never
  overwritten.

### 6.3 Verification

After the last byte:

1. bytes received == `Content-Length` == record size;
2. `indigo_md5()` of the kept first `min(INDIGO_FILES_MD5_LEN, size)` bytes == record md5
   (identical to `indigo_md5_path_partial()` over the same bytes, which the unit tests
   assert; the file is not read back);
3. the `.part` file is synchronized with `indigo_uni_sync_file()` and closed (required
   before `-x` deletes the server copy).

Any mismatch: the `.part` file is removed, the record fails with
`failed: verification (size|md5)`, and the connection is closed if the body was not
consumed completely.

### 6.4 Rename and `.part` files

- `<target>.part` is created with `indigo_uni_create_file()` (truncating). `.part` names
  are reserved by the tool: a leftover `.part` of an interrupted earlier run is
  overwritten, and `.part` files are never indexed (3.1).
- After verification the file is renamed with `indigo_uni_replace_file()` (`rename()` on
  POSIX, `MoveFileExA()` on Windows) to the free name checked immediately before (6.2).
  Because `indigo_uni_replace_file()` replaces an existing destination, the guarantee
  "never overwrite" relies on that final check; the remaining window is a concurrent
  writer creating the same name between the check and the rename, which the guide
  documents. (A no-replace rename in `indigo_uni_io` would close it, but that is a library
  change outside this ticket.)
- On any failure after the `.part` file was created it is removed with
  `indigo_uni_remove()`.

### 6.5 Windows

- Prefixes and paths use `/` in the API; the tool converts to `\` only for local file
  names and prints local paths with `/`.
- `indigo_uni_io` file functions use the ANSI API (`_open`, `FindFirstFileA`), so names
  outside the active code page cannot be written or indexed correctly on Windows; such a
  record fails with an error. This is a documented limitation, as for the rest of INDIGO
  on Windows. `indigo_md5_path_partial()` opens files through `indigo_uni_open_file()`,
  so it automatically gains UTF-8 support if `indigo_uni_io` adopts the wide-character
  API; changing `indigo_uni_io` itself is not part of this ticket.
- Sizes use 64-bit types throughout (`long long`, `_stat64`).

### 6.6 Interrupt

`SIGINT` (and `SIGTERM` on POSIX) sets a `volatile sig_atomic_t` flag; `signal()` is
available on all three platforms. The flag is checked between chunks, between requests and
after the prompt. On interrupt the current `.part` file is removed, no further request is
sent (in particular no `-x` deletion of a record whose download was interrupted), the
summary is printed and the exit code is 4. Completed downloads stay; there is no resume
(the server ignores `Range`).

## 7. Output

Results go to stdout, warnings, errors and the prompt to stderr, so `--tsv` output on
stdout stays clean. Sizes in the human output are decimal (`12.6 MB`), exact bytes in TSV.
Local paths are relative to `dir` with `/` separators.

### 7.1 Human

```
$ indigo_files list -r rpi.local -d ~/Astro
/home/indigo/images/
  missing   12.6 MB  2026-12-10/M31/M31_0001.fits
  present   12.6 MB  2026-12-10/M31/M31_0002.fits  = M31/night1/M31_0002.fits
  present    8.4 MB  2026-12-10/flat_0001.fits     = flats/flat_0001.fits (+1)
/home/indigo/guiding/
  missing    0.2 MB  guiding_2026-12-10.csv
4 files: 2 present, 2 missing (12.8 MB)

$ indigo_files get -r rpi.local -d ~/Astro -x 'M31/*'
downloaded         /home/indigo/images/2026-12-10/M31/M31_0001.fits -> 2026-12-10/M31/M31_0001.fits
deleted on server  /home/indigo/images/2026-12-10/M31/M31_0001.fits
skipped            /home/indigo/images/2026-12-10/M31/M31_0002.fits (present as M31/night1/M31_0002.fits)
deleted on server  /home/indigo/images/2026-12-10/M31/M31_0002.fits
2 files: 1 downloaded (12.6 MB), 1 skipped, 2 deleted on server, 0 failed
```

A name taken by a different file shows `-> 2026-12-10/M31/M31_0001_1.fits (name taken)`.

### 7.2 TSV

No header line; one record per line; fields separated by TAB. Server prefixes and paths
cannot contain TAB, CR or LF (rejected at registration). In local paths, TAB, CR, LF and
`\` are written as `\t`, `\r`, `\n`, `\\`.

| Command | Columns |
| --- | --- |
| prefixes | `prefix` |
| list | `state` (present/missing), `prefix`, `path`, `size`, `md5`, `local` (first match or empty), `matches` (number of local matches) |
| get, delete | `action`, `prefix`, `path`, `local`, `detail` |

Actions: `downloaded`, `skipped`, `deleted`, `gone`, `refused`, `failed`,
`would-download`, `would-delete`. `detail` is the HTTP status (`204`, `404`, ...) or a
short reason without TABs (`name-taken`, `verification-size`, `verification-md5`,
`changed-size`, `changed-md5`, `not-present`, `unsafe-name`, `too-long`, `timeout`).
In `--tsv` mode the summary line is not printed.

## 8. Exit codes

| Code | Meaning |
| --- | --- |
| 0 | everything requested was done (including "nothing to do" and selectors without matches) |
| 1 | usage or local setup error: invalid option or selector use, `-d` missing for list/delete or not a folder, local scan failed |
| 2 | server error: cannot connect, listing failed, protocol error, or the connection was lost and could not be re-established (remaining records are not processed) |
| 3 | one or more records failed or were refused (download/verification failure, DELETE 403/500/other, unsafe or too long name, refused deletion without `-f`) |
| 4 | aborted by the user: confirmation declined or no answer (end of input), or interrupted |

Precedence when several apply: 4, then 2, then 3. A dry run (`-n`) reports refusals with
3 like a real run.

## 9. Code structure

One file, `indigo_tools/indigo_files.c`, all functions `static`, linked with
`libindigo_client` like `indigo_prop_tool` (it provides `indigo_uni_io`, `indigo_md5`
and logging). The only library change is the partial-file MD5 helper of section 9.3.

| Part | Functions |
| --- | --- |
| options | `print_help()`, `parse_remote_server()` (same logic as in `indigo_prop_tool`), `parse_arguments()` |
| selectors | `glob_match()`, `parse_selector()`, `record_selected()` |
| URL | `url_append_encoded()`, `build_target()` |
| HTTP | `http_connection` (handle, host, port, last response time), `http_open()`, `http_close()`, `http_send_request()` (with the retry of 4.1), `http_read_response_head()`, `http_read_body()` (memory), `http_discard_body()` |
| server data | `fetch_prefixes()`, `fetch_records()`, `files_record` (prefix, path, size, md5, selected, local match, state) |
| local index | `index_build()`, `index_filter()`, `file_fingerprint()` (calls `indigo_md5_path_partial()`), `index_lookup()`, `index_add()`, `index_drop_server_files()` |
| download | `local_name_valid()`, `free_name()`, `download_record()` (stream, verify, sync, rename) |
| deletion | `reverify_local()`, `delete_record()`, `confirm()` |
| output | `print_record()`, `print_action()`, `print_summary()`, `tsv_escape()` |
| main | `main()` (`indigo_start()`, signals, dispatch, `indigo_stop()`) |

Style follows the root AGENTS.md formatting rules (tabs, K&R braces, single-line calls,
`{ 0 }`). Header: the `indigo_solver.c` style license header,
`Copyright (c) 2026 Rumen G. Bogdanovski`, version history `3.0 by Rumen G. Bogdanovski`.
Help text in the `indigo_prop_tool` format, first line
`INDIGO files tool v.<major>.<minor>-<build> built on <date> <time>.`

### 9.1 Build integration

- `indigo_tools/Makefile`: add `indigo_files` to `TOOL_NAMES` and a rule
  `$(BUILD_BIN)/indigo_files: indigo_files.o` linking `$(INDIGO_CLIENT_LIBS)` like
  `indigo_prop_tool`. It is installed and uninstalled with the other tools.
- `indigo_test/unit/test_tool_io_failures.py` (`test_make_inventory_is_consistent`)
  hard-codes the `TOOL_NAMES` list and must get `indigo_files` added, otherwise
  `make install` in its staging directory tries to build the new tool.
- Visual Studio: `indigo_tools/indigo_files.vcxproj` and `.vcxproj.filters`, copied from
  `indigo_prop_tool.vcxproj` (x64 and ARM64, Debug/Release, `indigo.lib`, project
  reference to `indigo_libs/indigo.vcxproj`) with a new project GUID and
  `ClCompile Include="indigo_files.c"`; no `.vcxproj.user` (as `indigo_solver`). Added to
  `indigo_windows.sln` with its configuration mappings next to `indigo_prop_tool`.
- Xcode (`indigo.xcodeproj/project.pbxproj`): file references in the existing groups -
  `indigo_files.c` and `doc/INDIGO_FILES_DESIGN.md` in `indigo_tools` (the
  `agent_platesolver` group already references `doc/PLATESOLVER.md` this way),
  `INDIGO_FILES_GUIDE.md` in `indigo_docs`, `test_indigo_files_tool.c` in the integration
  tests group. Visual Studio files are not referenced.
- Xcode native target `indigo_files` (owner decision), modeled on the `indigo_prop_tool`
  target: a command line tool target with `indigo_files.c` in its Sources phase, the same
  linking against the INDIGO client library and build settings as `indigo_prop_tool`, its
  product reference in the Products group, and its own build configuration list; no
  reference to anything under `.factory2/`.

### 9.2 Documents

Recommended locations, consistent with the repository:

- Design document: `indigo_tools/doc/INDIGO_FILES_DESIGN.md` (new `doc/` folder,
  following `indigo_drivers/agent_planner/doc/DESIGN.md` and
  `indigo_drivers/agent_platesolver/doc/PLATESOLVER.md`: a component's internal design
  lives with the component). It is this document, rewritten as delivered behaviour.
- User guide: `indigo_docs/INDIGO_FILES_GUIDE.md` (matching `INDIGO_SCHEDULER_GUIDE.md`,
  `INDIGO_PLANNER_GUIDE.md`), linked from `indigo_docs/HOME.md` under "User Guides". It
  covers installation, quoting of selectors, the presence rule and its limits, typical
  workflows (look, fetch new frames, fetch and clean up the server, mirror two cameras),
  every option, output, exit codes and the limitations in section 11.
- Both in English with relative links; the guide links to `SERVER_FILE_ACCESS.md` and the
  design document.
- Root `README.md`: `indigo_files` is added to the numbered tool list next to
  `indigo_prop_tool` (owner-approved README change).
- `indigo_docs/SERVER_FILE_ACCESS.md`: one line in "Examples" pointing to the
  `indigo_files` tool and its user guide (owner decision).
  Its "C API" section also names `indigo_md5_path_partial()` and `INDIGO_FILES_MD5_LEN`
  from `indigo/indigo_md5.h` as the digest the records use (9.3).

### 9.3 libindigo: partial-file MD5 (owner decision)

The partial-file MD5 helper becomes the one implementation used by the server's
`files_digest()` and by `indigo_files`.

**Header `indigo_libs/indigo/indigo_md5.h`** gets, next to `INDIGO_PARTIAL_MD5_LEN`:

```c
#define INDIGO_FILES_MD5_LEN 10240

/** MD5 of the first use_length bytes of the file at path, or of the whole file when it is shorter.
 The file is opened with indigo_uni_open_file() and read in chunks. On success digest receives 32 lower-case
 hex digits and, when size is not NULL, *size the size of the file; returns false and leaves digest and size
 unchanged when the file can't be opened, read or its size determined.
 */
INDIGO_EXTERN bool indigo_md5_path_partial(char digest[33], const char *path, const long use_length, long long *size);
```

- Name: `indigo_md5_path_partial` follows the existing `indigo_md5_partial` /
  `indigo_md5_file_partial` pattern, with `path` instead of `FILE *` as the distinguishing
  input. The parameter style (`const long use_length`) matches the existing declarations.
  `indigo_md5.h` adds `#include <stdbool.h>`.
- `INDIGO_FILES_MD5_LEN` is in `indigo_md5.h`, not `indigo_server_tcp.h`: it is the length
  argument of the digest; `indigo_files` links only `libindigo_client`, which contains
  `indigo_md5.c` but not the server, and a client tool should not include the server
  header for a constant; and the server already includes `indigo_md5.h`. The server's
  private `FILES_MD5_LENGTH` is removed in favour of it. SERVER_FILE_ACCESS.md keeps
  describing the value (10240) and mentions the constant and the function in its C API
  section.

**Implementation `indigo_libs/indigo_md5.c`:**

- `indigo_md5_path_partial()` opens the file with `indigo_uni_open_file(path,
  -INDIGO_LOG_TRACE)` (negative level: no data dump, as the server does now), reads with
  `indigo_uni_read_available()` into a fixed 16 KiB stack buffer in a loop until
  `use_length` bytes or end of file, feeding each chunk to the internal `md5_update()`
  (no heap allocation, so no allocation failure path), and finalizes. A read error (-1)
  closes the handle and returns false. `use_length` <= 0 hashes nothing (MD5 of empty
  input), like `indigo_md5()` with length 0.
- The file size is determined with a small static helper in `indigo_md5.c`: `stat()` on
  POSIX, `_stat64()` on Windows (because `indigo_uni_io.h` maps `stat` to the 32-bit
  `_stat`); a failure returns false. The helper is only called when `size` is not NULL.
- The result is byte-identical to `indigo_md5()` over the same first
  `min(use_length, file size)` bytes, because MD5 is independent of how the input is
  chunked.

**`indigo_md5_file_partial()` (used by an external application, Ain Imager):** signature,
declaration, `void` return and results for successful reads stay exactly as they are
(API and ABI compatible). Internal robustness fixes only:

- no `malloc()` of `use_length` bytes any more (the result was not checked); a fixed stack
  buffer is used instead;
- reads with `fread()` in a loop until `use_length` bytes, end of file or a read error,
  instead of one `fread()`; for a regular file a single `fread()` already returned the
  full count, so successful results are unchanged; after a short read caused by an error
  the bytes read so far are hashed, as before;
- the file position semantics stay: it reads from the current position and leaves the
  position after the bytes read.

**Server `indigo_libs/indigo_server_tcp.c`:** `files_digest()` keeps its regular-file check
with `stat()` and its `size` from that `stat()`, and replaces its open/read/`indigo_md5()`
block with `indigo_md5_path_partial(md5, file, INDIGO_FILES_MD5_LEN, NULL)`. The records
written to the list stay byte-identical; `test_server_files` (including its
`PATTERN_MD5_10240` value computed independently with Python) must pass unchanged.

**Builds:** `indigo_md5.c` is already part of `libindigo` (Makefile and
`indigo.vcxproj`) and of `libindigo_client` (`indigo_libs/indigo_client/Makefile`); no
project file changes are needed for it. The Windows DLL exports the new function through
`INDIGO_EXTERN`. No property is added or removed, so `indigo_docs/PROPERTIES.md` does not
change.

## 10. Test plan

### 10.1 Layout

- `indigo_test/integration/test_indigo_files_tool.c` - a framework/tool test, so its name
  does not start with a driver directory name; it follows `test_indigo_solver_tool.c`
  (runs the built executable) and `test_server_files.c` (in-process server).
- `indigo_test/Makefile`: phony `indigo-files-tool-binary` running
  `$(MAKE) -C ../indigo_tools $(BUILD_BIN)/indigo_files`; the test is compiled with
  `-DINDIGO_FILES_EXECUTABLE='"$(BUILD_BIN)/indigo_files"'`, added to
  `INTEGRATION_TESTS`, with a `test-indigo-files-tool` target.
- The test is compiled together with `../indigo_libs/indigo_server_tcp.c` and
  `-DINDIGO_HTTP_HEADER_PROGRESS_TIMEOUT=0.5` (the constant is `#ifndef`-guarded) and
  linked with the static `libindigo.a`, as `test_server_websocket_sanitize` does with that
  source, so the idle keep-alive close happens within the test in half a second instead
  of five.
- The test calls `indigo_test_use_private_home()` first (the list file goes to the private
  config folder), starts `indigo_server_start()` in a thread on an ephemeral loopback port
  with `indigo_use_bonjour = false`, creates synthetic files in its own data directory,
  registers them with `indigo_start_serving()` and runs the tool with `fork()`/`execv()`
  (`-r 127.0.0.1:<port>`), capturing stdout, stderr and the exit status, with stdin from a
  pipe for the confirmation. Each case clears the records and its local folders. Like
  `test_server_files`, it opens loopback sockets only; the precedent shows that this is
  accepted in `INTEGRATION_TESTS`.
- Header and AI notice as required by `indigo_test/AGENTS.md`; cases registered in
  `indigo_test_case tests[]` and run with `indigo_run_tests()`.

### 10.2 Scenarios

| # | Scenario | Case |
| --- | --- | --- |
| 1 | `prefixes` lists two prefixes in registration order; empty server prints nothing, exit 0; `--tsv` | `test_prefixes` |
| 2 | `list`: missing/present states, match under a different name and folder, `(+N)` for local duplicates, `-m`, `--tsv` columns, `.part` and hidden local files not indexed | `test_list_states`, `test_list_tsv`, `test_index_skips` |
| 3 | selectors: `prefix:glob` with and without trailing `/`, glob over all prefixes, `*` across `/`, `?`, `[...]`, `[!...]`, `\*`, prefix-only selector, several selectors, no-match warning with exit 0 | `test_selectors` |
| 4 | `get` downloads missing records into `dir/<path>` with subfolders, content byte-identical, no `.part` left | `test_get_missing` |
| 5 | `get` skips a record present under a different name and folder | `test_get_skips_present` |
| 6 | `get -f` downloads a present record again under a free name, the existing file untouched | `test_get_force` |
| 7 | name collisions: different local file at the target -> `_1`, `_1` taken -> `_2`, name without extension, same path in two prefixes | `test_get_name_collision` |
| 8 | verification: file grown after registration (size mismatch) and changed with the same size (md5 mismatch) -> failed, no file and no `.part`, exit 3 | `test_get_verification` |
| 9 | `delete`: listing and prompt; `n`, empty input and EOF abort with exit 4 and delete nothing; `y` deletes (204, file and record gone); `-y` without prompt | `test_delete_confirm` |
| 10 | `delete` refuses a record not present locally (exit 3, server file kept); `-f` deletes it | `test_delete_refuse_force` |
| 11 | `delete` of a file removed on the server behind its back -> 404 `gone`, exit 0 | `test_delete_gone` |
| 12 | 403: a symbolic link in a prefix pointing outside it -> GET fails 403 and DELETE fails 403, exit 3, record kept; DELETE in a read-only folder (permission) -> 403, exit 3 | `test_forbidden` |
| 13 | `get -x`: downloaded and previously present records deleted on the server; a failed download is not deleted | `test_get_delete_after` |
| 14 | percent-encoding: names with space, `#`, `%`, `+`, `?`, `~`, `:` and UTF-8, in a prefix containing a space: list, get and delete work | `test_encoded_names` |
| 15 | `-n` for get, get -x and delete changes nothing locally or on the server and asks nothing | `test_dry_run` |
| 16 | keep-alive: delete answered after the (shortened) idle timeout reconnects and succeeds; many records fetched over the session | `test_reconnect` |
| 17 | a server file is not its own copy: `-d` pointing at the served folder, at a parent of it and through a symbolic link to it, and a hard link to a served file in `-d` -> records missing, delete refused; an independent copy next to them still counts | `test_self_copy` |
| 18 | exit codes: usage errors (unknown option, `delete` without selector, bad port, `-x` with list) -> 1; closed port -> 2; failures -> 3; abort -> 4 | `test_exit_codes` |
| 19 | request line limit: a record whose encoded target exceeds 1023 bytes fails with `too-long`, exit 3 | `test_too_long` |

Not covered automatically, with reason, recorded in the ticket at implementation:

- HTTP 500 on DELETE: the server returns it for unlink errors other than permission,
  which cannot be provoked deterministically on loopback; the status mapping is shared with
  403 and covered by its case.
- Interrupt during a download: a loopback transfer finishes before a signal can be timed
  reliably; the `.part` removal path is shared with verification failures (case 8).
- Windows-specific behaviour (prefix `C:/...`, reserved names, `_stat64`): the test suite
  is POSIX only; the Windows build is checked by building the Visual Studio project when a
  Windows host is available.

### 10.3 Unit tests of the MD5 helper

`indigo_test/unit/test_md5.c` (existing, target `$(UNIT_BUILD)/test_md5`) gets new cases;
the existing three cases stay unchanged. Files live in a private temporary directory.

| Case | Checks |
| --- | --- |
| `path_partial_short_file` | 100-byte file: digest equals `indigo_md5()` of the 100 bytes and the independently computed constant; size 100 |
| `path_partial_exact_length` | file of exactly 10240 bytes: digest of all bytes; size 10240 |
| `path_partial_longer_file` | file of 3 x 10240 + 17 bytes (crosses the 16 KiB read chunk): digest of the first 10240 bytes only; size reported in full |
| `path_partial_empty_file` | empty file: MD5 of empty input (`d41d8cd98f00b204e9800998ecf8427e`), size 0, returns true |
| `path_partial_missing_file` | returns false, digest and size left unchanged |
| `path_partial_size_optional` | `size` NULL accepted |
| `path_partial_matches_indigo_md5` | for lengths 0, 1, 4096, 10240, 10241 and the file size: equal to `indigo_md5()` over the same bytes |
| `file_partial_unchanged` | `indigo_md5_file_partial()` with use_length below, equal to and above the file size, and from a non-zero file position, equals fixed digests computed independently (Python `hashlib`) - the values the previous implementation produced - and leaves the file position after the bytes read |

`test_server_files` runs unchanged and proves the server's records stay identical. The
Factory `unit` check covers these (it runs for changes under `indigo_libs/`).

Also run: `make -C indigo_test test-unit` subset `test_tool_io_failures.py` for the
`TOOL_NAMES` change.

## 11. Known limitations (documented in the guide)

- Presence uses the MD5 of the first 10240 bytes (`INDIGO_FILES_MD5_LEN`) plus the size,
  as the server records it.
  Two different files with the same size and identical first 10 KiB are taken as copies of
  each other; for INDIGO images the header (DATE-OBS, sequence) makes that practically
  impossible, but `delete` relies on it.
- A folder that is a network mount of the server's own image folder, under a different
  path than the server's, is not detected by rule 3.4; nor, on Windows, is a symbolic link
  or junction to a served file (`_fullpath()` does not resolve links).
- No resume; an interrupted download starts again.
- The "never overwrite" rename has a small race window against a concurrent writer
  (6.4).
- Windows: non-ANSI names (6.5).
- `/files` has no access control (out of scope, to be raised separately by the owner).

## 12. Out-of-scope observations

- `indigo_uni_io.h` maps `stat` to `_stat` on Windows (32-bit `st_size`); the server's
  `files_digest()` uses `stat()`, so on Windows files of 2 GB and more probably cannot be
  registered. Worth a separate ticket; this tool avoids it locally with `_stat64()`, and
  `indigo_md5_path_partial()` reports sizes with `_stat64()`, but the server's own
  regular-file check keeps its `stat()` in this ticket.
- `indigo_prop_tool` silently ignores unknown options; not changed here.

## 13. Owner decisions

Answers of the owner to the design-stage questions; they are requirements.

1. `*` matches across `/` (1.3).
2. A local file that is itself one of the server's registered files never counts as a
   local copy; detection as specified in 3.4.
3. `get -x -f` re-downloads present records and then deletes only records verified
   locally; `-f` never allows deleting a record whose download failed (5.4).
4. Xcode gets file references for all new files and a native `indigo_files` target like
   `indigo_prop_tool` (9.1).
5. `indigo_files` is added to the tool list in the root `README.md` and a one-line pointer
   is added to `indigo_docs/SERVER_FILE_ACCESS.md` "Examples" (9.2).
6. The partial-file MD5 becomes a shared libindigo helper: new exported
   `indigo_md5_path_partial()` and public `INDIGO_FILES_MD5_LEN` in `indigo_md5.h`, used by
   the server's `files_digest()` (byte-identical results) and by `indigo_files`;
   `indigo_md5_file_partial()` stays API/ABI and result compatible for external users
   (Ain Imager) with internal robustness fixes only; unit tests in `test_md5.c` (9.3,
   10.3). No property changes, `PROPERTIES.md` is not touched.
