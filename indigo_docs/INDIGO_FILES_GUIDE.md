# indigo_files - User Guide

Revision: 14.12.2026

Author: **Rumen G. Bogdanovski**

Co-authored by: **Claude** (Anthropic, Claude Opus 5.5)

## Introduction

When an INDIGO server saves images on its own host, for example a Raspberry Pi at the telescope with `CCD_UPLOAD_MODE` set to LOCAL or BOTH, the frames stay there. `indigo_files` fetches them from the command line of any computer that reaches the server:

- it lists the files the server offers and tells which of them you already have;
- it downloads only the files you don't have yet;
- it deletes files on the server once you have a verified copy.

It talks to the `/files` interface of the INDIGO server, described in [Downloading saved files over HTTP](SERVER_FILE_ACCESS.md). The server offers only files its drivers and agents registered: images and videos saved by the camera drivers and the guiding logs of the Guider Agent. The internal design is described in [indigo_files design](../indigo_tools/doc/INDIGO_FILES_DESIGN.md).

## Installation

`indigo_files` is built and installed with the other INDIGO tools (`make all`, `make install`), next to `indigo_prop_tool`. It needs nothing on the server side except a running INDIGO server of a version that provides `/files`.

## Quick start

```sh
# what does the server offer, and what do I have?
indigo_files list -r rpi.local -d ~/Astro

# fetch everything I don't have yet
indigo_files get -r rpi.local -d ~/Astro

# fetch the new M31 frames and free the space on the server
indigo_files get -r rpi.local -d ~/Astro -x '*/M31/*'
```

## How "already have" is decided

A file on the server counts as **present** when a file in your local folder (`-d`, searched with all its subfolders) has

- the same size, and
- the same MD5 checksum of its first 10240 bytes,

which is exactly what the server records for each file. The name and the folder do not matter: a frame you renamed or sorted into `M31/night1/` is still recognized. Everything else is **missing**.

The check is made before anything is transferred, so `get` never downloads a file you already have, and `delete` never removes a file on the server unless a matching copy exists locally.

Things to know:

- Hidden files and folders (names starting with `.`) and `*.part` files are not searched.
- A file that is itself one of the server's files never counts as a copy. If you run the tool on the server host and `-d` points into the folder the server saves to (or contains links to it), those files are shown as missing and `delete` refuses them. A network mount of the server's folder under another path is not recognized as such; on Windows neither is a link or junction to a served file.
- Two different files of the same size whose first 10 KiB are identical would be taken for copies of each other. For INDIGO images the file header (time of exposure, sequence) makes that practically impossible.

## Commands

```
indigo_files prefixes [options]
indigo_files list     [options] [selector ...]
indigo_files get      [options] [selector ...]
indigo_files delete   [options] selector [selector ...]
indigo_files --help
```

### prefixes

Lists the folders the server serves files from (its *prefixes*), for example `/home/indigo/images/`.

### list

Lists every selected file with its state; for a present file it shows the local copy:

```
$ indigo_files list -r rpi.local -d ~/Astro
/home/indigo/images/
  missing    12.6 MB  2026-12-10/M31/M31_0001.fits
  present    12.6 MB  2026-12-10/M31/M31_0002.fits  = M31/night1/M31_0002.fits
  present     8.4 MB  2026-12-10/flat_0001.fits  = flats/flat_0001.fits (+1)
/home/indigo/guiding/
  missing     0.2 MB  guiding_2026-12-10.csv
4 files: 2 present, 2 missing (12.8 MB)
```

`(+1)` means one more local copy exists. `-m` shows only the missing files. The local folder must exist.

### get

Downloads the selected files that are missing into the local folder, under the path they have on the server (`2026-12-10/M31/M31_0001.fits` goes to `~/Astro/2026-12-10/M31/M31_0001.fits`, folders are created). Present files are skipped. The folder given with `-d` is created when it does not exist.

```
$ indigo_files get -r rpi.local -d ~/Astro -x '*/M31/*'
downloaded         /home/indigo/images/2026-12-10/M31/M31_0001.fits -> 2026-12-10/M31/M31_0001.fits
deleted on server  /home/indigo/images/2026-12-10/M31/M31_0001.fits
skipped            /home/indigo/images/2026-12-10/M31/M31_0002.fits (present as M31/night1/M31_0002.fits)
deleted on server  /home/indigo/images/2026-12-10/M31/M31_0002.fits
2 files: 1 downloaded (12.6 MB), 1 skipped, 2 deleted on server, 0 refused, 0 failed
```

Safety rules:

- An existing local file is **never overwritten**. If the name is taken by a different file, the download gets a free name: `M31_0001.fits` becomes `M31_0001_1.fits`, then `_2`, and so on; the line ends with `(name taken)`. The same happens when two server folders hold a file with the same name.
- A download is written to `<name>.part`, checked (size and checksum against the server's record) and only then renamed. A failed or interrupted download leaves no file behind. A leftover `.part` file of an interrupted run is removed and replaced next time (a symbolic link of that name is removed, never written through). Names ending with `.part` are reserved for this: a server file with such a name is not downloaded (`unsafe local name`).
- `-f` downloads present files too (again, under a free name).
- `-x` deletes each file on the server as soon as it is present locally: right after its verified download, or at once when you already had it. The local copy is checked once more just before the deletion. A file whose download failed is never deleted, also with `-f`.
- There is no resume: an interrupted download starts from the beginning next time.

### delete

Deletes the selected files on the server, but only those present locally. It needs at least one selector; use `'*'` to mean everything. It shows what it will do (on standard error) and asks:

```
$ indigo_files delete -r rpi.local -d ~/Astro '2026-12-10/*'
  refused  /home/indigo/images/2026-12-10/M31/M31_0001.fits: not present locally
  delete   /home/indigo/images/2026-12-10/M31/M31_0002.fits
Delete 1 files on rpi.local:7624? [y/N] y
refused            /home/indigo/images/2026-12-10/M31/M31_0001.fits: not present locally
deleted            /home/indigo/images/2026-12-10/M31/M31_0002.fits
2 files: 1 deleted, 0 gone, 1 refused, 0 failed
```

The refused file makes the exit code 3. Only `y` or `yes` confirms; anything else, an empty line or no input at all (for example in a script without `-y`) deletes nothing. `-y` skips the question. Before each deletion the local copy is read again; if it changed, the file is refused. `-f` also deletes files that are not present locally - use it with care.

A file that was already gone on the server is reported as `gone` and counts as success.

## Selectors

```
[prefix:]path-glob
```

A selector chooses files by their path on the server, subfolders included (`2026-12-10/M31/M31_0001.fits`). Several selectors select every file any of them matches; without a selector `list` and `get` take all files.

| Pattern | Matches |
| --- | --- |
| `*` | any characters, including `/`: `*.fits` selects FITS files in every subfolder, `2026-12-10/*` everything below that folder |
| `?` | exactly one character |
| `[abc]`, `[0-9]` | one character of the set or range; `[!0-9]` or `[^0-9]` any other |
| `\*`, `\?`, `\[` | the character itself |

Matching is case-sensitive and covers the whole path: `M31*` matches `M31_0001.fits` but not `2026-12-10/M31/M31_0001.fits`; use `*M31*` or `*/M31/*` for that.

To limit a selector to one server folder, put the prefix in front, with or without its trailing `/`:

```sh
indigo_files list '/home/indigo/guiding:*.csv'
indigo_files get '/home/indigo/images/:2026-12-10/*'
indigo_files list '/home/indigo/images/:'          # everything of that prefix
```

**Always quote selectors.** Without quotes your shell expands `*.fits` against the files in your current folder before `indigo_files` sees it.

A selector that matches nothing is reported (`'M33*' matches no file`), which does not count as an error. A selector starting with `-` is written after `--`: `indigo_files list -- -odd-name.fits`.

## Options

| Option | Commands | Meaning |
| --- | --- | --- |
| `-r`, `--remote-server host[:port]` | all | server, default `localhost` |
| `-p`, `--port port` | all | server port, default 7624 |
| `-d`, `--dir folder` | list, get, delete | local folder, default the current folder |
| `-f`, `--force` | get, delete | get: download present files too; delete: delete files not present locally |
| `-m`, `--missing` | list | show only missing files |
| `-x`, `--delete-after` | get | delete each file on the server once it is present locally |
| `-y`, `--yes` | delete | do not ask |
| `-n`, `--dry-run` | get, delete | only show what would be done |
| `--tsv` | all | machine readable output |
| `-v`, `-vv`, `-vvv` | all | log more: `-vv` every request and status line, `-vvv` also the headers |
| `-h`, `--help` | all | help |

An unknown option, or an option that does not belong to the command, is an error and nothing happens: a typo such as `--dry_run` can never turn into a real deletion.

`-n` prints `would download -> <name>`, `would delete on server` or `would delete` and changes nothing, neither locally nor on the server, and asks nothing.

## Typical workflows

**See what is new.** `indigo_files list -m -r rpi.local -d ~/Astro`

**Fetch new frames every morning.** `indigo_files get -r rpi.local -d ~/Astro` - run it as often as you like, it only ever adds what is missing. You may rename and sort the downloaded files; they are still recognized.

**Fetch and clean up the server.** `indigo_files get -x -r rpi.local -d ~/Astro` downloads what is missing and removes from the server everything you now have. Try it with `-n` first.

**Clean up after copying by other means.** If you copied the files with a card reader or another tool, `indigo_files delete -r rpi.local -d /media/backup '*'` deletes on the server exactly those files the backup contains.

**Two cameras, two servers.** Run the tool once per server into the same local folder; name clashes are resolved with free names, and nothing is overwritten.

## Machine readable output

With `--tsv` every line is one record, fields separated by TAB, no header and no summary. In local paths TAB, CR, LF and `\` are written as `\t`, `\r`, `\n` and `\\`.

| Command | Columns |
| --- | --- |
| prefixes | prefix |
| list | state (`present`/`missing`), prefix, path, size in bytes, md5, local copy, number of local copies |
| get, delete | action, prefix, path, local file, detail |

Actions: `downloaded`, `skipped`, `deleted`, `gone`, `refused`, `failed`, `would-download`, `would-delete`. The detail is the HTTP status (`200`, `204`, `404`, `403`, ...) or a short reason: `name-taken`, `present`, `not-present`, `too-long`, `unsafe-name`, `no-free-name`, `changed-size`, `changed-md5`, `verification-size`, `verification-md5`, `timeout`, `connection-lost`, `local-error`.

Results always go to standard output; warnings, errors and the delete question go to standard error.

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | done (also when there was nothing to do) |
| 1 | wrong usage, or the local folder is missing (list, delete) or unreadable |
| 2 | the server could not be reached or reached again after a lost connection, a listing failed, or the server sent an invalid answer |
| 3 | at least one file failed or was refused (also in a dry run) |
| 4 | aborted: the deletion was not confirmed, or the tool was interrupted with Ctrl+C |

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
| `connection lost` | the connection broke during that file; the next file uses a new connection. After a lost deletion the file may already be gone on the server; the next run then reports it as `gone` |
| `refused: not present locally` | delete or `-x` found no verified local copy |

## Limitations

- No resume of interrupted downloads; the server does not support partial transfers.
- The rename that finishes a download checks right before that the name is free; another program creating the same name in that instant could still be overwritten. The same small window exists between removing a leftover `.part` file and creating it again.
- Windows: file names with characters outside the active code page can't be downloaded or searched.
- IPv6 addresses can't be given with `-r`.
- `/files` has no access control: anyone who can reach the server port can delete the registered files, with this tool or otherwise.
