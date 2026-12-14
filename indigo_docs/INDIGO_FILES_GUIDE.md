# indigo_files - User Guide

Revision: 14.12.2026

Author: **Rumen G. Bogdanovski**

Co-authored by: **Claude** (Anthropic, Claude Opus 5.5)

## Introduction

When an INDIGO server saves images on its own host, for example a Raspberry Pi at the telescope with `CCD_UPLOAD_MODE` set to LOCAL or BOTH, the frames stay there. `indigo_files` fetches them from the command line of any computer that reaches the server:

- `list` shows the files the server offers and tells which of them you already have (`here`) and which not (`new`);
- `get` downloads only the new files;
- `move` downloads the new files and then removes from the server every file you have;
- `clean` removes from the server the files you already have.

It talks to the `/files` interface of the INDIGO server, described in [Downloading saved files over HTTP](SERVER_FILE_ACCESS.md). The server offers only files its drivers and agents registered: images and videos saved by the camera drivers and the guiding logs of the Guider Agent. The internal design is described in [indigo_files design](../indigo_tools/doc/INDIGO_FILES_DESIGN.md).

## Installation

`indigo_files` is built and installed with the other INDIGO tools (`make all`, `make install`), next to `indigo_prop_tool`. It needs nothing on the server side except a running INDIGO server of a version that provides `/files`.

## Quick start

```sh
# what does the server offer, and what do I have?
indigo_files rpi.local list -d ~/Astro

# fetch everything I don't have yet
indigo_files rpi.local get -d ~/Astro

# fetch the new M31 frames and free the space on the server
indigo_files rpi.local move -d ~/Astro '*M31*'
```

## Here and new

A file on the server is **here** when a file in your local folder (`-d`, searched with all its subfolders) has

- the same size, and
- the same MD5 checksum of its first 10240 bytes,

which is exactly what the server records for each file. The name and the folder do not matter: a frame you renamed or sorted into `M31/night1/` is still recognized. Every other file is **new**.

The check is made before anything is transferred, so `get` never downloads a file you already have, and `clean` never removes a file on the server unless a matching copy exists locally (except with `-f`).

Things to know:

- Hidden files and folders (names starting with `.`) and `*.part` files are not searched.
- A file that is itself one of the server's files never counts as a copy. If you run the tool on the server host and `-d` points into the folder the server saves to (or contains links to it), those files are shown as new and `clean` leaves them. A network mount of the server's folder under another path is not recognized as such; on Windows neither is a link or junction to a served file.
- Two different files of the same size whose first 10 KiB are identical would be taken for copies of each other. For INDIGO images the file header (time of exposure, sequence) makes that practically impossible.

## Commands

```
indigo_files [host[:port]] list  [options] [pattern ...]
indigo_files [host[:port]] get   [options] [pattern ...]
indigo_files [host[:port]] move  [options] [pattern ...]
indigo_files [host[:port]] clean [options] [pattern ...]
indigo_files --help
```

The server is the optional first argument, `localhost:7624` when it is left out; every word after the command is a pattern (see [Choosing files](#choosing-files)). `-r host[:port]` and `-p port` may be used instead, as in `indigo_prop_tool`; `-p` wins over a port given with the host. When the server is given both as the first argument and with `-r`, the later one on the command line is used and a warning is printed.

### Output

Every command prints one line per file, grouped by the server folder (the *prefix*) the file comes from, and the totals as the last line. Each group starts with a header line `host:port prefix`, for example `rpi.local:7624 /home/indigo/images/`; its file lines are indented by two spaces and a blank line ends the group. With one prefix there is one header line at the top, printed also when no file gets a line; with several prefixes each group that has file lines gets its own header line and ends with an indented subtotal of that prefix, a short form of the totals (for `list` the file count, size and the here and new counts; for the other commands the counts only). The totals cover all prefixes. Sizes are decimal (`950 B`, `20.0 kB`, `12.6 MB`, `140 MB`, `1.20 GB`).

On a terminal the file paths are quoted the way GNU `ls` quotes names by default, so a path can be copied into a shell command. A path with a space, a tab, any of `` ! " $ & ' ( ) * ; < = > ? [ \ ^ ` | ``, a `#` or `~` at its start, a lone `{` or `}`, or a character that can't be printed in your locale, is put in single quotes; a single quote inside is written as `'\''`, an unprintable character as `$'\n'`, `$'\t'` or `$'\001'` (octal). A path whose only special characters are single quotes, spaces and a leading `#` or `~` is put in double quotes instead, `"it's.fits"`. In a group where any path is quoted, the other paths get one leading space so that the names stay aligned. The local name after `as` is quoted too, but never gets that space, like the target of a link in `ls -l`. Patterns are always matched against the path itself, not its quoted form. When the output goes to a file or a pipe, and always with `--tsv`, paths are printed as they are; messages on standard error keep their form too.

```
rpi.local:7624 /home/indigo/images/
  new     12.6 MB  'm101/m101_2026-12-12_Light_Filter #3_idx001_9d89fedee6f88cd3074e7e0eed8ef668.fits'
  new     12.6 MB  "it's.fits"
  here    12.6 MB   m101/m101_2026-12-12_Light_L_idx001.fits  as 'copies/my copy.fits'
```

### list

Shows every file with its state, `here` or `new`. For a file that is here under another name or in another folder, `as <local path>` follows; `(+N)` means N more local copies exist.

```
$ indigo_files rpi.local list -d ~/Astro
rpi.local:7624 /home/indigo/images/
  new     12.6 MB  2026-12-10/M31/M31_0001.fits
  here    12.6 MB  2026-12-10/M31/M31_0002.fits  as M31/night1/M31_0002.fits
  here    8.40 MB  2026-12-10/flat_0001.fits  as flats/flat_0001.fits (+1)
  new      212 kB  guiding_2026-12-10.csv

4 files, 33.8 MB: 2 here (21.0 MB), 2 new (12.8 MB)
```

With two prefixes on the server each group ends with its subtotal:

```
$ indigo_files list -d ~/Astro
localhost:7624 /home/indigo/indigo_image_cache/
  here     965 kB  M31_001.fits
  new      965 kB  M31_002.fits
  2 files, 1.93 MB: 1 here, 1 new

localhost:7624 /data/flats/
  new      245 kB  flat_001.fits
  1 file, 245 kB: 0 here, 1 new

3 files, 2.17 MB: 1 here (965 kB), 2 new (1.21 MB)
```

The local folder must exist.

### get

Downloads every new file into the local folder, under the path it has on the server (`2026-12-10/M31/M31_0001.fits` goes to `~/Astro/2026-12-10/M31/M31_0001.fits`, folders are created). Files that are here are not downloaded and get no line; the totals count them. The folder given with `-d` is created when it does not exist.

```
$ indigo_files rpi.local get -d ~/Astro
rpi.local:7624 /home/indigo/images/
  got     12.6 MB  2026-12-10/M31/M31_0001.fits
  got      212 kB  guiding_2026-12-10.csv
  fail    12.6 MB  2026-12-10/M31/M31_0003.fits: not on the server any more

2 downloaded (12.8 MB), 2 already here, 1 failed
```

Safety rules:

- An existing local file is **never overwritten**. If the name is taken by a different file, the download gets a free name: `M31_0001.fits` becomes `M31_0001_1.fits`, then `_2`, and so on; the line shows it as `as M31_0001_1.fits`. The same happens when two server folders hold a file with the same name.
- A download is written to `<name>.part`, checked (size and checksum against the server's record) and only then renamed. A failed or interrupted download leaves no file behind. A leftover `.part` file of an interrupted run is removed and replaced next time (a symbolic link of that name is removed, never written through). Names ending with `.part` are reserved for this: a server file with such a name is not downloaded (`unsafe local name`).
- `-a` downloads files that are here too (again, under a free name).
- There is no resume: an interrupted download starts from the beginning next time.

### move

Does what `get` does, then removes from the server each file that is here after the download: the files just downloaded and verified, and the files you had already. A file whose download failed is never removed, and neither is any other file that is not here. Before each removal the local copy is read once more. `move` does not ask for confirmation, because it removes only files with a verified local copy.

A file downloaded and then removed from the server gets one `moved` line, also when it was already gone on the server at the removal. A file that was here already and is only removed gets a `removed` line. When the removal of a downloaded file fails, its `got` line is followed by a `fail` line with the reason, and the file stays on the server.

```
$ indigo_files rpi.local move -d ~/Astro '*M31*'
rpi.local:7624 /home/indigo/images/
  moved   12.6 MB  2026-12-10/M31/M31_0001.fits
  removed 12.6 MB  2026-12-10/M31/M31_0002.fits

1 downloaded (12.6 MB), 1 already here, 0 failed, 2 removed from the server
```

### clean

Removes from the server the files that are here; new files stay on the server and the totals count them. Before anything is removed it asks once, on standard error:

```
$ indigo_files rpi.local clean -d ~/Astro
Remove 2 files (21.0 MB) from rpi.local:7624? Local copies are here. [y/N] y
rpi.local:7624 /home/indigo/images/
  removed 12.6 MB  2026-12-10/M31/M31_0002.fits
  removed 8.40 MB  2026-12-10/flat_0001.fits

2 removed (21.0 MB), 0 failed, 2 new left on the server
```

Only `y` or `yes` confirms, in upper or lower case (`Y`, `Yes`); anything else, an empty line or no input at all (for example in a script without `-y`) removes nothing and ends with exit code 4. Nothing is asked when no file is here. Before each removal the local copy is read again; if it changed and no other copy matches, the file is not removed (`fail`, exit code 3).

`clean -f` removes every selected file, also the new ones, which are then lost. When new files are among them, the question says how many, and only `yes` typed in full and in lower case confirms; `y`, `Yes` or `YES` remove nothing:

```
Remove 4 files (33.8 MB) from rpi.local:7624? 2 of them (12.8 MB) are NOT here and will be lost. Type 'yes' to remove them:
```

`-y` skips the question in both cases. A file that was already gone on the server is reported as `gone` and counts as removed.

## Choosing files

Patterns after the command limit it to the server paths they match, for example `'*M31*'`, `'2026-12-10/*'` or `'*M31*' '*M33*'`. The path is the one shown in the file lines, relative to the server's folder, subfolders included. Without a pattern every file is taken.

- `*` matches any text, also across `/`: `'*M31*'` matches `2026-12-10/M31/M31_0001.fits`. `?` matches one character, `[abc]` and `[a-z]` one of the characters, `[!abc]` one character not among them; `\` makes the next character ordinary (`'a\*b.fits'` matches only `a*b.fits`).
- A pattern matches the whole path: `M31*` matches `M31_0001.fits` but not `2026-12-10/M31_0001.fits`; use `'*M31*'` for "contains".
- Matching is case-sensitive: `'*M31*'` does not match `m31_0001.fits`.
- Several patterns take every file that matches any of them.
- A pattern that matches nothing is reported (`no server path matches '*M99*'`), which does not count as an error.

**Quote the patterns.** Without quotes the shell replaces `*M31*` by the names of matching local files before the tool sees it, so you would select the server files named like your local files instead. When a pattern matches no server file and the same text is the name of a local file or folder (in the current folder or below `-d`), the tool says so:

```
$ indigo_files rpi.local list -d ~/Astro M31_0001.fits
indigo_files: no server path matches 'M31_0001.fits'
indigo_files: 'M31_0001.fits' is a local name, the pattern was probably expanded by the shell; quote it, e.g. '*M32*'
```

Quote a pattern with spaces or other characters special to your shell too: `'M31 #2*'`. A pattern cannot start with `-`; use `'[-]odd*'` or `'?odd*'` for such names.

## Options

| Option | Commands | Meaning |
| --- | --- | --- |
| `host[:port]` (first argument) | all | server, default `localhost:7624` |
| `-r`, `--remote-server host[:port]` | all | server, as the first argument |
| `-p`, `--port port` | all | server port, default 7624; wins over a port given with the host |
| `-d`, `--dir folder` | all | local folder for the downloads and the search, default the current folder |
| `pattern ...` (after the command) | all | only server paths matching any pattern (see above) |
| `-a`, `--again` | get, move | download files that are here too |
| `-f`, `--force` | clean | remove everything that matches, new files included |
| `-n`, `--dry-run` | get, move, clean | only show what would happen |
| `-y`, `--yes` | clean | do not ask |
| `-t`, `--tsv` | all | machine readable output |
| `-v`, `-vv`, `-vvv` (`--enable-info`, `--enable-debug`, `--enable-trace`) | all | log more: `-vv` every request and status line, `-vvv` also the headers |
| `-h`, `--help` | all | help |

An unknown option (also the former `-m`) or an option that does not belong to the command is an error and nothing happens: a typo such as `--dry_run` can never turn into a real removal.

`-n` prints `would get` and `would remove` lines (`move` prints one `would move` line for a new file) and the totals of what would happen, changes nothing, neither locally nor on the server, and asks nothing.

## Typical workflows

**See what is new.** `indigo_files rpi.local list -d ~/Astro`

**Fetch new frames every morning.** `indigo_files rpi.local get -d ~/Astro` - run it as often as you like, it only ever adds what is new. You may rename and sort the downloaded files; they are still recognized.

**Fetch and clean up the server.** `indigo_files rpi.local move -d ~/Astro` downloads what is new and removes from the server everything you now have. Try it with `-n` first.

**Clean up after copying by other means.** If you copied the files with a card reader or another tool, `indigo_files rpi.local clean -d /media/backup` removes on the server exactly those files the backup contains.

**Two cameras, two servers.** Run the tool once per server into the same local folder; name clashes are resolved with free names, and nothing is overwritten.

## Machine readable output

With `--tsv` every line is one record, fields separated by TAB, no header lines and no totals. In local paths TAB, CR, LF and `\` are written as `\t`, `\r`, `\n` and `\\`.

| Command | Columns |
| --- | --- |
| list | state (`here`/`new`), prefix, path, size in bytes, md5, local copy, number of local copies |
| get, move, clean | action, prefix, path, local file, detail |

Actions: `got`, `fail`, `removed`, `gone`, `would-get`, `would-remove`. Files that are here and not downloaded have no record, as in the human output. `move` writes a `got` and a `removed` (or `gone`) record for a moved file, and a `would-get` and a `would-remove` record in a dry run; there is no `moved` record. The detail is the HTTP status (`200`, `204`, `404`, `403`, ...) or a short reason: `name-taken`, `not-here`, `too-long`, `unsafe-name`, `no-free-name`, `changed-size`, `changed-md5`, `verification-size`, `verification-md5`, `timeout`, `connection-lost`, `local-error`.

Results always go to standard output; warnings, errors and the clean question go to standard error.

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | done (also when there was nothing to do) |
| 1 | wrong usage, or the local folder is missing (list, clean) or unreadable |
| 2 | the server could not be reached or reached again after a lost connection, a listing failed, or the server sent an invalid answer |
| 3 | at least one file failed (also in a dry run), including a file `clean` or `move` did not remove because its local copy changed |
| 4 | aborted: the removal was not confirmed, or the tool was interrupted with Ctrl+C |

When several apply, 4 wins over 2 and 2 over 3.

## Messages

| Message | Meaning |
| --- | --- |
| `not on the server any more` | the file was removed on the server after the listing |
| `forbidden (...)` | the server refused the file: no permission, or it resolves outside its folder |
| `changed on the server (size)` / `(md5)` | the file changed since the server registered it; it is not downloaded |
| `verification (size)` / `(md5)` | the downloaded data did not match the server's record; nothing is kept |
| `unsafe local name` | the server path can't be used as a local name safely (absolute, `..`, ending with `.part`, or forbidden on this system) |
| `name too long for the server's request line` | the request line with the encoded name would be longer than the 1022 characters (without CR LF) the server accepts |
| `connection lost` | the connection broke during that file; the next file uses a new connection. After a lost removal the file may already be gone on the server; the next run then reports it as `gone` |
| `no verified local copy any more, not removed` | clean or move found the local copy changed right before the removal |

## Limitations

- No resume of interrupted downloads; the server does not support partial transfers.
- The rename that finishes a download checks right before that the name is free; another program creating the same name in that instant could still be overwritten. The same small window exists between removing a leftover `.part` file and creating it again.
- Windows: file names with characters outside the active code page can't be downloaded or searched.
- IPv6 addresses can't be given as the server (first argument or `-r`).
- `/files` has no access control: anyone who can reach the server port can remove the registered files, with this tool or otherwise.
