# Design: indigo_agent_mcp: state waiting, message log, image previews, access control and compact discovery

Ticket: c6eda504-825e-4036-b641-190f3c5a68db. Base: `master` at 8524bb024 (agent version 3.0.0.7, `DRIVER_VERSION 0x03000007`).
Scope: `indigo_drivers/agent_mcp/` (hand-written, no `.driver` file), its test `indigo_test/integration/test_agent_mcp.c`, a new simulator test, `indigo_docs/mcp/`, `indigo_docs/PROPERTIES.md`, the agent `README.md`, build files of the agent (Makefile only if needed, Xcode, vcxproj).

The open questions at the end need the owner's answers. Where the design states a default for one of them, that default is what the implementer builds if the owner agrees with it.

## 1. Existing state and constraints

- One internal bus client (`agent_client`) mirrors every visible property in a linked list `properties` under `cache_mutex`. `cache_define`, `cache_update` and `cache_delete` receive the bus `message` but drop it; no `send_message` callback is registered. WO values are never cached. BLOB items keep URL, format and size only.
- HTTP requests arrive on the INDIGO server's per-connection worker threads (`indigo_server_tcp.c`, `start_worker_thread`). `mcp_handler` admits at most `MCP_REQUEST_LIMIT` (8) requests; the request body is bounded (64 KiB, 256 JSON tokens, depth 16) and read with `MCP_PROGRESS_TIMEOUT`/`MCP_TOTAL_TIMEOUT`. A handler may block its own worker thread without affecting the bus.
- `indigo_server_remove_resource("/mcp")` retires the handler and waits until running workers have released it; shutdown therefore has to wake every blocked request first.
- `set_property` dispatches with `indigo_change_property()` outside `cache_mutex`; a driver may call `indigo_update_property()` synchronously in the same thread, which re-enters `cache_update` and locks `cache_mutex`. Nothing may hold `cache_mutex` across a dispatch.
- In `indigo_server` `indigo_use_blob_caching` is true, so every OK RO BLOB update is copied into the bus BLOB registry; `indigo_acquire_blob_by_name()` + `indigo_snapshot_blob()` give a private copy of the latest content (the same path the server's `/blob/` handler uses). A zero-sized entry with a URL is an external BLOB that `indigo_populate_http_blob_item()` can download.
- Image conversion already exists: `indigo_raw_to_jpeg_with_quality()` (exported from `indigo_ccd_driver.h`) stretches INDIGO RAW MONO8/MONO16/RGB24/RGB48 with the CCD defaults `ccd_jpeg_stretch_params_lut[CCD_JPEG_STRETCH_NORMAL]` (B 0.25, C -2.8) and encodes JPEG; with B = C = 0 it encodes without stretch. It does not resample. JPEG decoding is done by agents directly through libjpeg (`agent_platesolver/indigo_solver.c` `jpeg_image()`, `agent_astrometry`); on Windows the platesolver vcxproj compiles the libjpeg sources into the driver because indigo.dll does not export them.
- Filter agents force `CCD_IMAGE_FORMAT.RAW` while they capture (imager focus/preview, guider), and publish JPEG previews in `CCD_PREVIEW_IMAGE` (CCD drivers when `CCD_PREVIEW` is enabled, Platesolver Agent). Statistics they publish: `AGENT_IMAGER_STATS`, `AGENT_GUIDER_STATS`; their camera is selected in `FILTER_CCD_LIST`.
- Readable secrets on the bus today: `SERVER_WIFI_AP.PASSWORD`, `SERVER_WIFI_INFRASTRUCTURE.PASSWORD`, driver items such as `X_WIFI_AP_PASSWORD`/`AP_PASSWORD`. `AUTHENTICATION` is WO. `SCHEDULER_RESULT.TOKEN` (Scripting Agent, used by the Scheduler) is a sequence number, not a secret (see question Q1).
- Contracts that must stay unchanged: the five existing tools, their argument schemas, the success shape `content[0].text == JSON(structuredContent)`, the `-32602` argument errors and the existing `isError` texts.

## 2. Common contract rules (all new behavior)

These rules are part of the contract the Swift server has to follow.

1. Tool calls use `tools/call` as today. Argument shape errors (missing required, unknown member, wrong JSON type, out-of-range number, non-integer where an integer is required, invalid enum value, invalid combination) are JSON-RPC errors `-32602` with message `Invalid <tool> arguments`. Nothing is dispatched or waited for.
2. A successful result has `content[0] = {"type":"text","text":<JSON of structuredContent>}` and `structuredContent`. `get_image` adds `content[1] = {"type":"image","data":<base64 JPEG>,"mimeType":"image/jpeg"}`; the image is never inside `structuredContent`.
3. A tool execution error of a new tool, and of the new refusals of `set_property`, is `{"content":[{"type":"text","text":<message>}],"structuredContent":{"error":<code>,"message":<message>},"isError":true}`. `<code>` is one of the stable codes below; `<message>` is informative English text and not part of the contract. Existing error results of the existing tools keep their current form (no `structuredContent`).

| Code | Meaning |
| --- | --- |
| `not_found` | device, property or item is not visible in the cache |
| `invalid_type` | the property has the wrong type for the tool (for example `get_image` on a number vector) |
| `not_ready` | BLOB not in Ok state, empty, or WO |
| `unavailable` | content not available (no registered BLOB content, download failed, cache failed, agent shutting down) |
| `unsupported_format` | image format or RAW pixel type not supported |
| `invalid_image` | malformed RAW or JPEG data |
| `too_large` | source or produced image exceeds a limit |
| `busy` | concurrency limit of waits or image conversions reached; retry later |
| `read_only` | writes are disabled by `X_MCP_ACCESS.READ_ONLY` |
| `access_denied` | write refused by the own-device rule or by `X_MCP_WRITE_RULES` |
| `failed` | allocation or conversion failure |

4. `revision` is a JSON integer (at most 2^53 - 1), strictly increasing within one load of the agent and shared by property events and messages. It restarts at 1 when the agent is loaded again; clients detect that with `get_messages.reset`.
5. Timestamps are UTC ISO 8601 strings `YYYY-MM-DDTHH:MM:SS.sssZ` taken from the wall clock when the agent received the bus event. Waiting deadlines use `indigo_monotonic_time()` only.
6. State strings are the existing `Idle`, `Ok`, `Busy`, `Alert`; permission strings `ro`, `rw`, `wo`; type strings `text`, `number`, `switch`, `light`, `blob`.
7. Masking (point 4): a text item whose name is `PASSWORD`, ends with `_PASSWORD`, is `TOKEN` or ends with `_TOKEN` (final list: Q1) is returned with `"value":"********"` and an extra member `"masked":true` wherever values are returned (`get_property`, snapshots of `wait_property` and `set_property` with `wait`). Other items carry no `masked` member. Names, labels and schemas are never masked.

## 3. Point 1: freshness and waiting

### 3.1 Data

`cached_property` gains:

```c
typedef struct cached_property {
	indigo_property *property;
	uint64_t revision;          // revision of the last define/update of this entry
	double updated;             // wall-clock time of that event (seconds since the epoch, for formatting)
	struct cached_property *next;
} cached_property;
```

New globals under `cache_mutex`: `uint64_t cache_revision` (last issued revision), `pthread_cond_t cache_changed`, `bool cache_closing`, `unsigned active_waits`.

- `cache_define` and `cache_update` assign `++cache_revision` and the current time to the entry, also when the values did not change (an update is an observation by the device). A redefinition replaces the entry and takes a new revision.
- `cache_delete` issues a revision for the event (used by messages and by waiters) and removes the entry.
- Every cache change ends with `pthread_cond_broadcast(&cache_changed)` while `cache_mutex` is held. Bus callbacks never wait.

### 3.2 `get_property` and `list_properties` (full mode)

Each property object gets two additive members: `"revision":<integer>` and `"updated":"<timestamp>"`, placed after `"permission"`/`"rule"`. All other members and their meaning are unchanged.

### 3.3 `wait_property` (new)

Input schema:

```json
{"type":"object","properties":{"device":{"type":"string","minLength":1},"property":{"type":"string","minLength":1},"until":{"type":"string","enum":["not_busy","state","revision"]},"state":{"type":"string","enum":["Idle","Ok","Busy","Alert"]},"revision":{"type":"integer","minimum":0,"maximum":9007199254740991},"timeout":{"type":"number","minimum":0,"maximum":50}},"required":["device","property"],"additionalProperties":false}
```

- `until` defaults to `not_busy`. `state` is required when `until` is `state` and forbidden otherwise; `revision` is required when `until` is `revision` and forbidden otherwise (else `-32602`). `timeout` defaults to 10 seconds; 0 evaluates the condition once without waiting.
- Conditions: `not_busy`: state is not `Busy`; `state`: state equals the given value; `revision`: property revision is greater than the given value.
- Annotations `readOnlyHint: true`.

Result (`structuredContent`):

```json
{"outcome":"satisfied","waited":0.42,"property":{ ...get_property object... }}
```

| `outcome` | `property` |
| --- | --- |
| `satisfied` | snapshot that satisfied the condition |
| `timeout` | latest snapshot at the deadline |
| `deleted` | `null`; the property was deleted while waiting |
| `interrupted` | `null`; the agent is being unloaded |

`waited` is the elapsed monotonic time in seconds. For a WO property the snapshot is the `list_properties` form (state, revision, schema, no values), as values are never cached. Errors: the property is not visible at the start → `not_found`; the wait limit is reached → `busy`; cache failure → `unavailable`. A timeout is not an error.

### 3.4 `set_property` with `wait` (extension)

New optional argument `"wait":{"type":"number","exclusiveMinimum":0,"maximum":50}` (seconds). Without `wait` the tool behaves exactly as today and returns `{"dispatched":true,"completion":"not_confirmed"}`.

With `wait`:

1. Arguments, access control (section 6) and items are validated as today.
2. While copying the schema under `cache_mutex`, the entry's revision is taken as `baseline_revision`.
3. The request is dispatched outside the lock (unchanged code, including the dispatch-slot bookkeeping for self-unload).
4. The handler waits until the entry has `revision > baseline_revision` and state is not `Busy`, or until the deadline.

Result:

```json
{"dispatched":true,"completion":"finished","baseline_revision":1234,"property":{ ...snapshot... }}
```

| `completion` | Meaning |
| --- | --- |
| `finished` | a newer update with state `Idle`, `Ok` or `Alert` was observed; the client must check `property.state` (Alert is a failure reported by the device) |
| `timeout` | no such update before the deadline; `property` is the latest snapshot (often still `Busy`, or unchanged when the device ignored the request or refused the token) |
| `deleted` | the property disappeared; `property` is `null` |
| `interrupted` | the agent is being unloaded; `property` is `null` |

Dispatch failure keeps the existing error `Bus dispatch failed`. `baseline_revision` lets the client read the messages of this operation with `get_messages(since_revision = baseline_revision)`. Known limitation (documented): an unrelated update of the same property between taking the baseline and the dispatch can end the wait early; operations that finish in another property (for example `CCD_EXPOSURE` followed by `CCD_IMAGE`) need `wait_property` on that property.

### 3.5 Waiting mechanism and bounds

- Waits run on the HTTP worker thread of the request, with `cache_mutex` and `cache_changed`. The deadline is monotonic. Each `pthread_cond_timedwait` uses `indigo_delay_to_time(min(remaining, 0.5))`, so clock jumps cannot extend a wait beyond the slice; after every wake-up the condition, deletion, `cache_closing` and the monotonic deadline are re-checked.
- At most `MCP_WAIT_LIMIT` = 4 waits (`wait_property` and `set_property` with `wait` together) run at once, counted by `active_waits`; a further one returns `busy` without waiting. This keeps at least four of the eight admission slots for other requests.
- Maximum wait 50 s (Q3), below the 60 s tool timeout that common MCP clients use; longer operations are followed with repeated `wait_property` calls.
- Shutdown: `INDIGO_DRIVER_SHUTDOWN` sets `cache_closing` and broadcasts `cache_changed` under `cache_mutex` right after `service_enabled = false` and before `indigo_server_remove_resource("/mcp")`. Waiters return `interrupted` immediately, so unloading is not delayed by waits. `clear_cache` resets `cache_closing`, `cache_revision` and the ring on the next load.
- Snapshots for results are made with the existing copy functions under the lock; JSON is built after unlocking.

## 4. Point 2: messages

### 4.1 Data

```c
#define MCP_MESSAGE_LIMIT 256
typedef struct {
	uint64_t revision;
	double timestamp;
	char device[INDIGO_NAME_SIZE];
	char property[INDIGO_NAME_SIZE];   // empty: no property
	int state;                          // indigo_property_state, -1: none
	char event;                         // 'D' define, 'U' update, 'X' delete, 'M' message
	char text[INDIGO_VALUE_SIZE];
} mcp_message;
static mcp_message messages[MCP_MESSAGE_LIMIT]; // ring, under cache_mutex
static unsigned message_head, message_count;
static uint64_t dropped_through;                // highest revision evicted from the ring
```

Fixed storage, about 256 × 700 bytes; no allocation on the bus path.

- `cache_define`, `cache_update` and `cache_delete` record a message when `message` is non-empty and the event concerns a visible property (a hidden property routed to `cache_delete` records nothing). The message takes the revision of the property event.
- A new client callback `send_message(client, device, property, message)` records event `message` with a new revision; device and property come from the arguments when present. It does not touch the cache.
- Text is copied with truncation to `INDIGO_VALUE_SIZE - 1` bytes and cut back to the longest valid UTF-8 prefix, so serialization can never fail on a message.
- Messages of the MCP agent's own device are recorded like others; they never contain the bearer token (section 6).

### 4.2 `get_messages` (new)

Input schema:

```json
{"type":"object","properties":{"device":{"type":"string","minLength":1},"since_revision":{"type":"integer","minimum":0,"maximum":9007199254740991},"limit":{"type":"integer","minimum":1,"maximum":256}},"additionalProperties":false}
```

- `device` filters by exact device name; omitted means all devices (messages without a device are returned only then).
- Without `since_revision` the newest `limit` (default 50) matching messages are returned. With it, the oldest `limit` matching messages with `revision > since_revision`. Order is always ascending by revision.
- Annotations `readOnlyHint: true`. The only execution error is `unavailable` during shutdown.

Result:

```json
{"messages":[{"revision":812,"timestamp":"2026-12-12T21:03:11.250Z","device":"Imager Agent","property":"AGENT_START_PROCESS","state":"Alert","event":"update","text":"No stars detected"}],
 "latest_revision":815,"more":false,"truncated":false,"reset":false}
```

- `property` and `state` are `null` when the event has none; `event` is `define`, `update`, `delete` or `message`.
- `latest_revision`: last issued revision (properties and messages), usable as the next `since_revision` and as a baseline for `wait_property(until="revision")`.
- `more`: further matching messages exist after the last returned one (only with `since_revision`).
- `truncated`: `since_revision < dropped_through`, i.e. matching messages may have been evicted.
- `reset`: `since_revision > latest_revision`, i.e. the agent was reloaded and revisions restarted; the client should restart without `since_revision`.

## 5. Point 3: image previews

### 5.1 `get_image` (new)

Input schema:

```json
{"type":"object","properties":{"device":{"type":"string","minLength":1},"property":{"type":"string","minLength":1},"item":{"type":"string","minLength":1},"max_size":{"type":"integer","minimum":64,"maximum":2048}},"required":["device","property"],"additionalProperties":false}
```

`item` defaults to the first item of the property; `max_size` (longest side of the result in pixels) defaults to 1024. Images are never enlarged. Annotations `readOnlyHint: true`.

Result `structuredContent`:

```json
{"device":"CCD Imager Simulator","property":"CCD_IMAGE","item":"IMAGE","revision":2201,"updated":"2026-12-12T21:05:40.120Z",
 "source":{"format":".raw","bytes":2073612,"width":1280,"height":810,"channels":1,"bits":16},
 "image":{"mime_type":"image/jpeg","width":1024,"height":648,"bytes":184233,"bin":2,"resampled":true,"stretched":true},
 "statistics":[{"device":"Imager Agent","property":"AGENT_IMAGER_STATS","state":"Ok","revision":2199,"updated":"2026-12-12T21:05:39.980Z","items":{"FWHM":2.31,"HFD":3.02,"PEAK":40211}}]}
```

plus `content[1]` with the JPEG (section 2). `revision`/`updated` belong to the cached BLOB property at the time of the request; the pixel data is the latest registered content, which can be newer if the device updated in between (documented).

Errors: not visible → `not_found`; not a BLOB → `invalid_type`; state not Ok, WO, empty URL/size → `not_ready`; no registered content, external download failure or `indigo_use_blob_caching` off → `unavailable`; format → `unsupported_format`; malformed data → `invalid_image`; limits → `too_large`; another conversion running → `busy`; allocation/encoder failure → `failed`.

### 5.2 Pipeline

1. Under `cache_mutex`: find the entry, copy device/property/item names, format, declared size, revision, timestamp; collect the statistics snapshot (5.3). Unlock.
2. `indigo_acquire_blob_by_name()` with the copied property/item names, `indigo_snapshot_blob()`, `indigo_release_blob()`. A zero-sized snapshot with a URL is downloaded with `indigo_populate_http_blob_item()` only when its declared size is within the source limit; the actual size is checked again after download. The blob entry lock is held only for the copy (same as the server's `/blob/` handler); never during conversion.
3. Format by `blob.format`, case-insensitive:
   - `.raw`: `indigo_validate_raw_image()`; header types `INDIGO_RAW_MONO8`, `MONO16`, `RGB24`, `RGB48` (others → `unsupported_format`). Bin factor `b = ceil(max(width, height) / max_size)`, at least 1. Box-average into a buffer of the same pixel type with output size `ceil(width / b) × ceil(height / b)` (partial edge blocks averaged over existing pixels). Encode with `indigo_raw_to_jpeg_with_quality(agent_device, buffer, w, h, bpp, NULL, &jpeg, &size, NULL, NULL, 0.25, -2.8, 0, MCP_IMAGE_QUALITY)` (CCD default NORMAL stretch, no Bayer handling: Bayer mosaics are shown as luminance). `stretched: true`.
   - `.jpeg` / `.jpg`: read the header with libjpeg. If width and height are within `max_size` and the size within the output limit, the original bytes are returned unchanged (`resampled: false`, `bin: 1`). Otherwise decode with libjpeg DCT scaling (`scale_denom` the smallest of 1, 2, 4, 8 that brings the longest side to `max_size` or below, else 8), box-average any remaining factor, and encode with `indigo_raw_to_jpeg_with_quality(..., 8 or 24, NULL, ..., 0, 0, 0, MCP_IMAGE_QUALITY)` (no stretch, `stretched: false`). Width or height above 65535 → `unsupported_format`. Error handling follows `jpeg_image()` in `indigo_solver.c` (setjmp error manager).
   - Anything else (`.fits`, `.xisf`, `.tiff`, `.avi`, `.ser`, DSLR raw, …) → `unsupported_format`, message naming the supported formats and pointing to `CCD_PREVIEW_IMAGE` (FITS: Q4).
4. If the JPEG exceeds `MCP_IMAGE_OUTPUT_LIMIT` → `too_large` with a hint to request a smaller `max_size`.
5. Base64 with `base64_encode()` (`indigo_base64.h`); the base64 text is appended to the response verbatim (no per-character escaping needed).

`source.channels` is 1 or 3, `source.bits` 8 or 16 (JPEG: 8). `image.bin` is the total reduction factor (DCT scale × box factor for JPEG).

### 5.3 Statistics

`statistics` is an array (possibly empty) of snapshots of cached `AGENT_IMAGER_STATS` and `AGENT_GUIDER_STATS` properties of each device D for which either D is the requested device, or D's cached `FILTER_CCD_LIST` has an item named exactly like the requested device with value true. Each element: `device`, `property`, `state`, `revision`, `updated`, `items` (object, item name → number value; targets omitted). The agent computes no pixel statistics of its own (Q5).

### 5.4 Bounds

| Constant | Value | Purpose |
| --- | --- | --- |
| `MCP_IMAGE_SOURCE_LIMIT` | 128 MiB | largest BLOB copied (a 61 MP MONO16 frame is 122 MB) |
| `MCP_IMAGE_OUTPUT_LIMIT` | 1 MiB | largest JPEG returned (about 1.4 MB base64, below the image limits of common clients) |
| `MCP_IMAGE_QUALITY` | 80 | JPEG quality of produced previews |
| `max_size` | 64–2048, default 1024 | longest side of the result |
| concurrent conversions | 1 (`image_mutex` with `pthread_mutex_trylock`) | second request gets `busy` |

Peak memory per conversion: source copy (≤ 128 MiB) + binned buffer (≤ 2048² × 6 B = 24 MiB) + the 3-byte-per-pixel copy inside `indigo_raw_to_jpeg_with_quality` (≤ 12 MiB) + JPEG/base64 (≤ 2.4 MiB). JPEG sources are decoded at reduced DCT scale, so the decode buffer stays within the same bound. The limits are `#ifndef` macros like the existing timeouts so the test can lower them.

### 5.5 Build

- macOS/Linux make: no change; the agent links libindigo, which contains libjpeg, and headers come from the build include directory like `agent_platesolver`/`agent_astrometry`.
- Windows: follow `indigo_agent_platesolver.vcxproj`: add `..\..\indigo_libs\externals\libjpeg` to the include path, compile the libjpeg sources into the driver (indigo.dll does not export them) and keep the `indigo` ProjectReference that generates `jconfig.h`. Windows builds remain unverified locally and are reported as such.
- Xcode: give the agent_mcp target the libjpeg header search path used by the platesolver target, if it lacks it.

## 6. Point 4: access control

### 6.1 Properties of `MCP Agent` (group `Access`)

| Property | Type | Perm | Items | Behavior |
| --- | --- | --- | --- | --- |
| `X_MCP_AUTH` | text | WO | `TOKEN` | Bearer token for the `/mcp` endpoint. Empty: authentication off, state Idle. Non-empty: authentication required, state Ok. Allowed: 1–256 characters of the RFC 6750 `b64token` set (`A-Z a-z 0-9 - . _ ~ + /`, trailing `=`); anything else is refused with Alert and message `Invalid token characters or length; previous setting kept`. The value is never echoed in messages. |
| `X_MCP_ACCESS` | switch, OneOfMany | RW | `READ_WRITE` (default on), `READ_ONLY` | Read-only mode refuses every `set_property` call with `read_only`. Reads, `wait_property`, `get_messages`, `get_image`, discovery and help stay available. |
| `X_MCP_WRITE_RULES` | text | RW | `ALLOW`, `DENY` (both empty by default) | Write allow/deny lists, see 6.3. Invalid syntax is refused with Alert and a message naming the first bad entry; the previous rules stay in effect and are published again. |

Decision on the owner's question "write-only on the bus": `X_MCP_AUTH` is WO. Native INDIGO clients can set or clear the token but cannot read it, the MCP cache never holds its value (WO), and the property state shows whether authentication is on. Confirmation: Q2.

Persistence: the three properties are saved with `indigo_save_property()` after every accepted change and loaded by `indigo_load_properties()` at attach, following the Alpaca Agent's `save_config` pattern (the agent's `CONFIG` property stays hidden). Without persistence a server restart would silently switch authentication off. The token is therefore stored in plain text in the agent's configuration file in the INDIGO configuration directory (Q2).

The agent's own `change_property` handles these properties on the calling bus thread: validate, update a private copy under a new `access_mutex`, publish, save. HTTP threads read that copy under `access_mutex` and never hold it together with `cache_mutex` or across bus calls.

### 6.2 Authentication

- Applies to every POST to `/mcp` when `X_MCP_AUTH` holds a token (also `initialize` and `ping`). `GET /mcp` (405) and other paths are unchanged.
- `read_request` accepts one `Authorization` header (a second one → 400). After the header block has been parsed (existing 400/403/413/417 header errors keep precedence) and before 411/415/406 checks and before the body is read: missing header, a scheme other than `Bearer` (case-insensitive) or a different token (case-sensitive, compared in constant time over the full length) → `HTTP/1.1 401 Unauthorized` with `WWW-Authenticate: Bearer realm="INDIGO MCP"` (missing) or `WWW-Authenticate: Bearer realm="INDIGO MCP", error="invalid_token"` (wrong), `Content-Length: 0`, connection closed. Unauthenticated requests never reach JSON parsing or tools.
- The token is copied from the access state per request; a change through the bus takes effect for the next request.
- The Authorization header is not logged (headers are not logged today; the implementation keeps it so).
- Client configuration is documented: Codex `codex mcp add indigo --url http://127.0.0.1:7624/mcp --bearer-token-env-var INDIGO_MCP_TOKEN`; Claude `.mcp.json` HTTP entry with `"headers":{"Authorization":"Bearer ${INDIGO_MCP_TOKEN}"}`. The implementer verifies the exact client options before documenting them.
- Limits stated in the documentation: plain HTTP, so the token is visible on the network; it protects the MCP endpoint only, not the native INDIGO protocol on the same port.

### 6.3 Write rules

- Each of `ALLOW` and `DENY` is a list of entries separated by `;` or newline; whitespace around entries is ignored; at most 64 entries per item.
- An entry is `DEVICE.PROPERTY`, split at the last `.` (INDIGO property names contain no `.`, device names may). Both parts are non-empty; the property part consists of `A-Z a-z 0-9 _ *`. `*` in either part matches any sequence, including an empty one; everything else matches exactly (case-sensitive bytes).
- A write to device D, property P is allowed when (`ALLOW` is empty or some `ALLOW` entry matches) and no `DENY` entry matches. Deny wins.
- Example from the ticket: `DENY` = `Server.DRIVERS; *.MOUNT_MOTION_*`.
- Rules apply to `set_property` only, at property level.

### 6.4 Order of checks in `set_property`

1. Argument shape (`-32602`, unchanged).
2. `X_MCP_ACCESS.READ_ONLY` → `read_only`.
3. Target device is the agent's own device (`agent_device->name`, `MCP Agent`) → `access_denied`, regardless of the rules and of whether the property exists (Q6 on proxied MCP agents).
4. Write rules → `access_denied`.
5. Existing schema lookup, item validation and dispatch, then the optional wait.

None of the refusals dispatches anything.

### 6.5 Masking

As in section 2, rule 7. The `X_MCP_AUTH` token is never cached at all because the property is WO.

### 6.6 Residual risks (owner acceptance needed, Q7)

- Any native INDIGO client and every loaded agent that can write properties (Scripting Agent scripts, Configuration Agent restores) can change `X_MCP_*` or perform writes that the MCP rules deny. A model with write access to `Server.DRIVERS` can load the Scripting Agent and use it to bypass the rules unless `Server.DRIVERS` or the scripting properties are denied.
- The token travels in plain HTTP and is stored in plain text in the configuration file.
- Native bus trace logging may record the WO token value when it is set.

## 7. Point 5: compact discovery

### 7.1 `list_properties` with `compact`

Schema: `{"type":"object","properties":{"device":{"type":"string","minLength":1},"compact":{"type":"boolean"}},"required":["device"],"additionalProperties":false}`. `compact` defaults to false (current behavior plus `revision`/`updated`). With `compact: true` each element of `properties` is exactly `{"name":…,"type":…,"state":…,"permission":…}`, in cache order; errors unchanged.

### 7.2 `find_properties` (new)

Input schema:

```json
{"type":"object","properties":{"query":{"type":"string","minLength":1,"maxLength":128},"device":{"type":"string","minLength":1},"limit":{"type":"integer","minimum":1,"maximum":200}},"required":["query"],"additionalProperties":false}
```

- Substring search, ASCII letters compared case-insensitively, all other bytes exactly, over the device name, property name, property label, item names and item labels of visible properties (WO included). `device` restricts the search to one exact device. `limit` defaults to 50. `maxLength` counts Unicode code points.
- Results are sorted by device name, then property name (byte order); `truncated` tells that more matched.
- Annotations `readOnlyHint: true`. No matches is a successful empty result.

Result:

```json
{"matches":[{"device":"Imager Agent","name":"AGENT_IMAGER_STATS","label":"Statistics","group":"Agent","type":"number","state":"Ok","permission":"ro","matched":["item"],"items":[{"name":"HFD","label":"HFD"}]}],"truncated":false}
```

`matched` lists which fields matched, from `device`, `name`, `label`, `item`; `items` lists only the matching items (empty when no item matched). No values are returned.

## 8. Catalog and instructions

- `tools/list` order: `get_help`, `list_devices`, `list_properties`, `get_property`, `set_property`, `wait_property`, `get_messages`, `get_image`, `find_properties`. The catalog stays static; read-only mode is enforced at call time.
- Descriptions are updated to mention `compact`, `wait`, revisions and masking.
- `help_instructions` (initialize) replaces "A dispatched property write does not confirm completion." with one sentence on `set_property` `wait`, `wait_property` and `get_messages`.
- Server version string `3.0.0.8`, `DRIVER_VERSION 0x03000008`, version history line in the source header.

## 9. Backward compatibility

With default settings (no token, `READ_WRITE`, empty rules) the existing tools behave as before, except:

- additive members `revision` and `updated` in `get_property`/`list_properties` results;
- masked values of password/token text items (requested by the ticket);
- `set_property` to `MCP Agent` is refused with `access_denied`; before, its only visible property (`INFO`) was RO, so the previous result was also an error.

Existing tests must pass unchanged apart from expectations that follow from these points.

## 10. Documentation

- `indigo_docs/mcp/agents/mcp.md`: new section "Tool contracts" with the schemas, result shapes, error codes and limits of sections 2–7 (this is the reference for the Swift server, Q8); update the function inventory (`mcp.wait-property`, `mcp.get-messages`, `mcp.get-image`, `mcp.find-properties`, `mcp.access`), the write/verify section (replace "completion not_confirmed only" guidance), the BLOB paragraph, the access paragraph (remove "no authentication", "no target denylist" and "not removed by a name heuristic"), and the protocol-limits section (401, wait limits).
- `indigo_docs/mcp/instructions.md` lines 43–76: tool list, waiting guidance (remove "no event history, revision or timestamp"), image guidance, token/authentication guidance.
- `indigo_docs/mcp/agent-catalog.md`: the `mcp.*` rows.
- `indigo_docs/mcp/acceptance-scenarios.md` line 37: the freshness gap is closed by revisions, `wait_property` and `get_messages`.
- `indigo_docs/mcp/README.md`: "The original four bus tools retain their existing contracts" → the current tool set.
- `agents/imager.md`, `guider.md`, `platesolver.md`, `astrometry.md`: only sentences stating that MCP returns URLs without pixels get a pointer to `get_image`.
- Embedded manuals are rebuilt from these sources automatically (`mcp_help_text_N.md.dat` via `indigo_hexdump`); no new manual file, so no Makefile/Xcode/vcxproj help changes.
- `indigo_docs/PROPERTIES.md`: new subsection `### MCP agent` under "Agent specific properties" (between Mount and Planner) with the three `X_MCP_*` properties; keep "MCP agent lifecycle".
- `indigo_drivers/agent_mcp/README.md` (requested by the ticket): Use (authentication setup for Codex/Claude), Status (version 3.0.0.8 and tool list), Notes (limits, masking, rules, residual risks), Testing (recorded by `tools/run_driver_test.py`).

## 11. Test plan

All tests are hardware-free. Mode of the final run: non-interactive simulator, recorded with `python3 tools/run_driver_test.py agent_mcp`, which runs `test_agent_mcp` and the new `test_agent_mcp_simulator` (picked up by its `test_agent_mcp_` prefix). Intermediate runs: `make -C indigo_test test-agent-mcp`, `test-agent-mcp-sanitize`, the new target, and `indigo_test/buildsystem/test_embedded_file_dependencies.py`. Checks are recorded through `flow check --command ...`; the configured `unit` check does not cover these paths.

### 11.1 `indigo_test/integration/test_agent_mcp.c` (synthetic fixture device, extended)

Test defines lower the limits (for example `-DMCP_IMAGE_SOURCE_LIMIT=65536 -DMCP_IMAGE_OUTPUT_LIMIT=...`, a short maximum wait) where a case needs it.

| AC | Cases |
| --- | --- |
| Revisions | define/update/partial update increase `revision` and change `updated`; `list_properties` and `get_property` agree; redefinition takes a new revision; revisions restart after reload |
| `wait_property` | immediate `satisfied` for each `until`; satisfied by an update from another thread; `timeout` with the last snapshot and `waited` ≥ timeout; `deleted`; WO snapshot without values; argument combinations rejected with `-32602`; fifth concurrent wait → `busy`; unload during a wait returns `interrupted` within 1 s and unload completes |
| `set_property` `wait` | fixture handler updating Busy then Ok → `finished` Ok; Alert → `finished` Alert; synchronous update inside the change handler; no update → `timeout`; `baseline_revision` < property revision; without `wait` the result is byte-identical to today |
| Messages | define/update/delete/`indigo_send_message` recorded with events, states and shared revisions; device filter; `since_revision` with `more`; newest-`limit` without it; ring overflow sets `truncated`; `reset` after reload; invalid UTF-8 and over-long text truncated; hidden-property messages absent |
| `get_image` | RAW MONO8/MONO16/RGB24/RGB48 fixtures (with `indigo_use_blob_caching` on) produce a JPEG whose SOF dimensions (parsed in the test) equal the documented `ceil` sizes and ≤ `max_size`; small JPEG returned byte-identical; large JPEG downscaled; default and explicit `item`; `.fits` → `unsupported_format`; non-Ok, WO, non-BLOB, missing → codes; source and output limits → `too_large`; concurrent conversion → `busy`; caching off → `unavailable`; statistics from a fixture agent device with `FILTER_CCD_LIST` + `AGENT_IMAGER_STATS`; `content[0]` text equals `structuredContent` |
| Authentication | no token → unchanged; token set over the bus → 401 without header (`WWW-Authenticate` without error), 401 with wrong token (`invalid_token`), 200 with correct token, scheme case-insensitive; duplicate header → 400; invalid token value → Alert, previous token still enforced; clearing restores open access; `X_MCP_AUTH` value absent from `list_properties`/`get_property` and from messages; persistence across agent reload in the private home |
| Read-only | `set_property` → `read_only` with no fixture change request; reads still work |
| Rules | deny exact `Server.DRIVERS`-like fixture entry; `*` patterns on device and property; non-empty allow list restricts; deny wins; device name containing `.`; invalid entry → Alert and old rules kept; own device refused even when allowed; no dispatch on refusal |
| Masking | `PASSWORD`, `X_AP_PASSWORD`, `TOKEN`, `X_TOKEN` masked with `masked:true` (final list per Q1); other text items unchanged; masking also in wait snapshots |
| Compact/find | compact members exactly the four; `find_properties` matches device, property name, label, item name, item label case-insensitively; device filter; sorting; `limit`/`truncated`; hidden properties not found; argument errors |
| Compatibility | all 34 existing cases pass; `tools/list` contains nine tools with the documented schemas |

### 11.2 `indigo_test/integration/test_agent_mcp_simulator.c` (new)

Links the agent, `indigo_server_tcp.c` and `indigo_ccd_simulator.a` (as `test_ccd_simulator` does), starts the in-process server with BLOB caching, connects `CCD Imager Simulator` through MCP `set_property` with `wait` (`CONNECTION` → `finished` Ok), selects `CCD_IMAGE_FORMAT.RAW`, starts a 0.1 s exposure with `set_property(wait)`, waits with `wait_property(CCD_IMAGE, until="revision")`, calls `get_image(max_size=256)` and checks the JPEG and source metadata, then reads the simulator's messages with `get_messages`. Make target `test-agent-mcp-simulator`, listed where `run_driver_test.py` finds it (`INTEGRATION_TESTS` if it opens no non-loopback socket, else `OPT_IN_DRIVER_TESTS`), and added to the Xcode test group.

### 11.3 Model-level run (optional, Q9)

If the owner wants it: Codex CLI and/or Claude Code against `indigo_server indigo_agent_mcp indigo_ccd_simulator indigo_mount_simulator indigo_agent_imager` with a token configured, task-only prompts: take a preview and describe it (`get_image`), slew and confirm arrival (`set_property` with `wait`/`wait_property`), explain a provoked failure (`get_messages`), find the cooler property with `find_properties`, and verify that a denied write is refused. Recorded in the README Testing section as a client run, like the 2026-11 entries.

## 12. Files expected to change

- `indigo_drivers/agent_mcp/indigo_agent_mcp.c`, `indigo_agent_mcp.vcxproj`, `README.md`
- `indigo_test/integration/test_agent_mcp.c`, new `indigo_test/integration/test_agent_mcp_simulator.c`, `indigo_test/Makefile`
- `indigo.xcodeproj/project.pbxproj` (new test file; libjpeg header path if needed)
- `indigo_docs/mcp/agents/mcp.md`, `instructions.md`, `agent-catalog.md`, `acceptance-scenarios.md`, `README.md`, the four agent manuals named in section 10
- `indigo_docs/PROPERTIES.md`
- Test record files written by `run_driver_test.py` (`TEST_SUMMARY.md`)

## 13. Open questions for the owner

Q1. Masking scope: mask text items named `PASSWORD`, `*_PASSWORD`, `TOKEN` and `*_TOKEN`? Note that `SCHEDULER_RESULT.TOKEN` of the Scripting Agent is a sequence number used by the Scheduler, not a secret; masking it hides it from a model. Alternatives: only the `PASSWORD` names, or both with an exception for `SCHEDULER_RESULT`.

Q2. `X_MCP_AUTH` as a WO property whose state shows whether authentication is on (Idle off, Ok on), and the token persisted in plain text in the agent's configuration file so that a restart keeps authentication on. Agree?

Q3. Maximum wait 50 s for `wait_property` and `set_property` `wait` (default 10 s for `wait_property`), chosen below the usual 60 s MCP client tool timeout, with at most 4 concurrent waits. Agree, or another limit?

Q4. `get_image` supports INDIGO RAW and JPEG only. FITS (and XISF/TIFF) would need a FITS reader: either moving the one in `agent_platesolver/indigo_solver.c` into `indigo_libs`, or a small reader in the agent. Include FITS in this ticket, or leave it unsupported (the agent manuals then point to `CCD_PREVIEW_IMAGE` and RAW during agent processes)?

Q5. Statistics come only from `AGENT_IMAGER_STATS`/`AGENT_GUIDER_STATS` as the ticket says. Should `get_image` also compute simple pixel statistics of the source (min, max, mean) itself? Not included by default.

Q6. Own-device protection covers exactly the local `MCP Agent`. Should writes to proxied remote MCP agents (`MCP Agent @ host`) be refused as well?

Q7. Do you accept the residual risks in 6.6 (native protocol and other agents can change `X_MCP_*` or bypass the rules, plain HTTP, plain-text token in the configuration file, trace logging)? The documentation will state them.

Q8. The precise tool contracts go into the embedded `indigo_docs/mcp/agents/mcp.md` (no new embedded file and no build changes). Is that the right place for the Swift implementation, or do you want a separate contract document (which adds a 19th embedded manual and the matching Makefile, Xcode, vcxproj and test changes)?

Q9. Should this ticket include a Codex and/or Claude Code run against the simulators (11.3), recorded in the README, or is the automated simulator test enough?

Q10. Limits: message ring 256 entries, image source 128 MiB, JPEG output 1 MiB, quality 80, `max_size` 64–2048 (default 1024), one image conversion at a time. Agree?
