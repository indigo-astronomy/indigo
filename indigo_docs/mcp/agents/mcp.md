# MCP Agent

**DRAFT operating manual — implementation inspected; these written recipes are not newly runtime-validated; this manual is included in compiled MCP help.**

Module `indigo_agent_mcp`; device `MCP Agent`; behavior below applies to driver version 3.0.0.8. It adapts the existing INDIGO bus to MCP clients. It does not replace Imager, Guider, Mount or solver workflows: use it to inspect those agents and submit their documented commands. Direct hardware properties are appropriate for setup/service tasks described in [server/device preparation](../server-and-devices.md), not an automatic fallback for an absent science agent.

For native plate solving, use the [solver operating manual](platesolver.md); the optional external [native INDIGO solver reference](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/agent_platesolver/doc/PLATESOLVER.md) covers algorithms, WCS and indexes.

## Function inventory

| Function ID | Interface | Meaning |
| --- | --- | --- |
| `mcp.lifecycle` | Server `DRIVERS.indigo_agent_mcp` when actually listed | Loading starts the MCP service immediately; unloading stops it. Verify `MCP Agent` exists and the endpoint responds. There is no agent CONNECTION toggle. |
| `mcp.list-devices` | `list_devices({})` | Devices with visible properties, including WO schemas. Names preserve service suffixes and Unicode. |
| `mcp.list-properties` | `list_properties({"device":"<exact name>","compact":false})` | Property/item schema, type, permission, state, labels, `revision` and `updated`; number limits/step/format and switch rule. Lists omit values/targets. `compact:true` returns only `name`, `type`, `state` and `permission` per property. |
| `mcp.find-properties` | `find_properties({"query":"<text>","device":"optional","limit":50})` | Substring search over device names, property names/labels and item names/labels; schemas without values. |
| `mcp.get-property` | `get_property({"device":"<exact name>","property":"<exact property>"})` | Latest observed visible RO/RW values/state with `revision` and `updated`; excludes WO; password/token text values are masked. This is cache observation, not a hardware poll. |
| `mcp.set-property` | `set_property({"device":"…","property":"…","items":{"ITEM":scalar},"token":"optional hex","wait":optional seconds})` | Partial typed writes to visible RW/WO text/number/switch properties. With `wait` the result reports completion and the property snapshot. Unsupported light/BLOB/RO/hidden/missing targets fail explicitly; access control can refuse a write before dispatch. |
| `mcp.wait-property` | `wait_property({"device":"…","property":"…","until":"not_busy"})` | Wait at most 50 s for a property to leave Busy, reach a state or get a newer revision. |
| `mcp.get-messages` | `get_messages({"device":"optional","since_revision":optional,"limit":50})` | Recent bus messages: why an operation failed, with revisions and timestamps. |
| `mcp.get-image` | `get_image({"device":"…","property":"CCD_IMAGE","max_size":1024})` | Downscaled JPEG preview of an INDIGO RAW or JPEG BLOB as MCP image content, with source metadata and Imager/Guider statistics. |
| `mcp.access` | `X_MCP_AUTH`, `X_MCP_ACCESS`, `X_MCP_WRITE_RULES` on `MCP Agent`, set by native clients | Bearer-token authentication, read-only mode and write allow/deny rules. |
| `mcp.help` | `get_help({"topic":"agents/imager.md"})`, `resources/list`, `resources/read` | Read 19 compiled Markdown manuals/references without agent loading or runtime filesystem/network access. |
| `mcp.status-recovery` | Server driver lifecycle plus tool result/property state | Recover unavailable cache/service, observe real process progress, and avoid unsafe retries. |

## Start and connect a client

Load the module through server `DRIVERS` using an existing native control path, or start the server with `indigo_server indigo_agent_mcp`. Loading starts the MCP service immediately; no separate agent CONNECTION property or connect step is exposed. Unloading the module stops the service and removes this control endpoint. On the default server port the URL is `http://127.0.0.1:7624/mcp`; substitute the actual server address/port. The same existing listener handles other INDIGO resources; the localhost example does not restrict its bind address.

Configure an MCP HTTP server entry in the client. Codex CLI supports that URL; Claude Desktop's local Code mode can use project `.mcp.json` with an HTTP entry. When `X_MCP_AUTH` holds a token, the client must send it as `Authorization: Bearer <token>`: with Codex CLI use `codex mcp add indigo --url http://127.0.0.1:7624/mcp --bearer-token-env-var INDIGO_MCP_TOKEN`; in a Claude Code `.mcp.json` HTTP entry add `"headers":{"Authorization":"Bearer ${INDIGO_MCP_TOKEN}"}`. Desktop Chat local-process integration is a separate transport setup; this agent supplies no stdio bridge. A cloud remote connector cannot use this computer's loopback address. The existing [agent README](../../../indigo_drivers/agent_mcp/README.md) records the client versions and bounded simulator checks, not universal version compatibility.

## Discover before acting

Call `list_devices`, select an actual agent name and call `list_properties`. Use exact property/item IDs, types, units and prerequisites from that agent's manual. Read `get_property` for readable values and current states. The bus tools include JSON in both text content and structuredContent; tool execution errors are returned with `isError:true`, while malformed/unknown RPC calls and invalid arguments use protocol errors. For a large device prefer `list_properties` with `compact:true` or `find_properties`, then read the few properties needed. Successful transport is not success of the requested INDIGO operation.

Hidden properties are absent. WO property/item schemas are listed to make writes discoverable, but WO values are neither cached nor returned; `get_property` fails for them. Text items named `PASSWORD`, `TOKEN` or ending with `_PASSWORD` or `_TOKEN` are returned as `"value":"********"` with `"masked":true` (except `SCHEDULER_RESULT.TOKEN` and `AGENT_PLANNER_DISPATCH.TOKEN`, correlation ids); names, labels and schemas are not masked. Numeric values and targets are distinct; nonfinite observed numbers serialize as JSON null. Dynamic text/results have no arbitrary application output/cache cap; allocation or serialization/cache failures return explicit errors rather than a truncated-success result.

BLOB read items expose `url`, `format`, `size`, never embedded/base64 data; use `get_image` for a viewable preview of a RAW or JPEG image. Local `/blob/…` URLs are relative to the same server; external URLs remain external data. A non-Ok BLOB state does not provide a usable URL. This agent does not fetch payloads as a side effect of a read, and `set_property` cannot upload a BLOB by supplying a URL. Fetching a URL is a separate client action subject to that resource's native behavior.

## Submit and verify a partial change

Each `items` value must match the property's type: JSON string for text, finite JSON number for number, boolean for switch. Empty/unknown/duplicate item sets, extra arguments and wrong types fail before dispatch. Names can be escaped Unicode but still identify exact items. Numeric ranges, steps, switch rules and operational conflicts remain framework/device responsibilities; do not infer that an MCP syntactic success authorizes an otherwise invalid operation.

For example, after discovering an available auxiliary device in the Auxiliary Agent selector, submit:

```json
{"device":"Auxiliary Agent","property":"FILTER_AUX_1_LIST","items":{"<exact discovered auxiliary name>":true}}
```

Replace the placeholder with the actual offered item. Observe the selector and agent-side device definitions before issuing further controls. For an acquisition, use the [Imager guide](imager.md) rather than directly changing camera exposure properties.

Without `wait` a successful set result is `{"dispatched":true,"completion":"not_confirmed"}`. It means the native bus dispatch call returned, not that the device accepted its token, started, completed, or even remained available. With `wait` (seconds, at most 50) the agent waits for the first update of the same property that is newer than the write and not Busy, and reports `completion` `finished` with the snapshot; check its `state`, as Alert is a failure reported by the device. `timeout` means no such update came; the snapshot is often still Busy or unchanged when the device ignored the request or refused the token. Operations that finish in another property, for example `CCD_EXPOSURE` followed by `CCD_IMAGE`, need `wait_property` on that property. Read `get_messages` with `since_revision` set to the returned `baseline_revision` to see why an operation failed. For WO operations use observable state/schema or another documented result, not a nonexistent readable WO value. Stop/abort through the owning workflow's explicit abort command. Retrying a non-idempotent action can repeat it.

Optional `token` is a1–16-digit hexadecimal string. Omission means zero; device/master tokens are not inherited automatically. Native bus rules decide acceptance, including the existing case where an unset master token equals zero. Origin-bearing requests are rejected; that is not user authentication. Native opt-in bus trace logging may include submitted values/tokens.

## Access control

Three properties of `MCP Agent` (group `Access`) are set by native INDIGO clients, for example the control panel; MCP clients cannot change them because every MCP write to `MCP Agent`, or to a proxied `MCP Agent @ host`, is refused with `access_denied`. They are saved in the agent's configuration file after each accepted change and restored when the agent is loaded.

| Property | Items | Behavior |
| --- | --- | --- |
| `X_MCP_AUTH` (text, WO) | `TOKEN` | Bearer token for `/mcp`. Empty: authentication off, state Idle. Non-empty: every POST to `/mcp` needs `Authorization: Bearer <token>`, state Ok. 1–256 characters of `A-Z a-z 0-9 - . _ ~ + /` with optional trailing `=`; anything else is refused with Alert and the previous token stays. The value is never published. |
| `X_MCP_ACCESS` (switch, OneOfMany) | `READ_WRITE` (default), `READ_ONLY` | Read-only mode refuses every `set_property` with `read_only`; reads, waits, messages, images, discovery and help stay available. |
| `X_MCP_WRITE_RULES` (text) | `ALLOW`, `DENY` | Entries `DEVICE.PROPERTY` separated by `;` or newline, split at the last `.`, `*` matches any text, at most 64 entries per item. A write is allowed when `ALLOW` is empty or one of its entries matches, and no `DENY` entry matches. Invalid syntax is refused with Alert naming the first bad entry; the previous rules stay. Example `DENY`: `Server.DRIVERS; *.MOUNT_MOTION_*`. |

A request without the header gets `401 Unauthorized` with `WWW-Authenticate: Bearer realm="INDIGO MCP"`; a wrong scheme or token gets the same with `error="invalid_token"`. Two `Authorization` headers are a 400 error. `set_property` checks, in this order: arguments, read-only mode, the agent's own device, write rules, then the target schema; a refusal dispatches nothing.

Residual risks: the token travels in plain HTTP and is stored in plain text in the configuration file; it protects the MCP endpoint only, not the native INDIGO protocol on the same port. Any native client and any agent that writes properties (Scripting Agent scripts, Configuration Agent restores) can change the `X_MCP_*` properties or perform writes the rules deny; a model allowed to write `Server.DRIVERS` can load the Scripting Agent and bypass the rules unless those properties are denied. Native bus trace logging may record the token when it is set.

## Protocol limits and recovery

Implemented protocol revision is `2025-11-25`: initialize, initialized notification, ping, tools/list, tools/call, resources/list and resources/read. Initialization includes short agent-first operating instructions. Exact raw path `/mcp`; POST JSON responses; connections close after each response. GET returns405; no SSE stream, issued session ID or prompts are implemented. Header/media/framing/version errors and malformed JSON have explicit failures. Inbound body limit64KiB,256JSON tokens, depth16; eight admitted requests; body progress deadline5seconds and total read deadline15seconds. These are input/read limits, not an overall deadline for a legacy blocking device callback. At most four waits (`wait_property` and `set_property` with `wait`) and one image conversion run at once; a further request gets `busy` without waiting or dispatching. With a token configured, requests without valid authentication get 401 before the body is read.

Admission capacity, transient shutdown or request-allocation failure can return 503; this is not a normal disabled-until-connected mode. Fix the cause and retry reads deliberately. A sticky unavailable-cache error requests agent reload; first stop active work and use native server controls to unload/reload. Loading starts the service again without a CONNECTION request. Same-thread synchronous self-unload during a bus dispatch returns native BUSY before destroying agent state; external unload drains HTTP callbacks. Do not assume a write was undone because its HTTP response was lost. Read state before choosing a recovery action.

## Embedded help and coverage

Initialization provides a short agent-first bootstrap. `resources/list` discovers 19 Markdown resources named `indigo://help/<topic>`; `resources/read` accepts their exact URI. `get_help` is a read-only alternative: omit its optional string `topic` for `README.md`, or pass an exact relative topic including `.md` or its full URI. For example, `get_help({"topic":"agents/imager.md"})` reads the Imager manual; `get_help({"topic":"indigo://help/agents/imager.md"})` is equivalent. Unknown topics return a tool error with `isError:true`.

Help is raw Markdown text in content, without `structuredContent`. It is compiled into the binary: no runtime documentation directory or Internet request is needed, and manuals are available even when their agents are unloaded. Included relative manual links become embedded URIs during generation, retaining anchors. Links outside the bundle are optional source/provenance references, not help resources. The canonical Sequencer reference is topic `reference/sequencer.md`; its executable JavaScript is not installed/evaluated.

All bus tools, help retrieval, access control, load/unload lifecycle and protocol limits are covered here. No new live client/hardware operation was run for this draft. Sources: [agent C](../../../indigo_drivers/agent_mcp/indigo_agent_mcp.c), [header](../../../indigo_drivers/agent_mcp/indigo_agent_mcp.h), [property reference](../../PROPERTIES.md), [native bus](../../../indigo_libs/indigo_bus.c).

Help links may include a `#section` fragment. `get_help` and `resources/read` resolve the whitelisted base topic/URI and return the complete manual; section navigation is client-side. Fragments do not enable arbitrary file or URL access.

Resource requests accept the standard optional `_meta` object. No progress notifications, subscriptions or resource-list change notifications are advertised; all 19 entries fit in one response with no continuation cursor.

## Tool contracts

This section is the reference for the tool behavior added in version 3.0.0.8; `tools/list` publishes the matching JSON schemas.

### Common rules

- Argument errors (missing required member, unknown member, wrong JSON type, number out of range, non-integer where an integer is required, invalid enum value or combination) are JSON-RPC errors `-32602` with message `Invalid <tool> arguments`. Nothing is dispatched or waited for.
- A successful result has `content[0] = {"type":"text","text":<JSON of structuredContent>}` and `structuredContent`. `get_image` adds `content[1] = {"type":"image","data":<base64 JPEG>,"mimeType":"image/jpeg"}`.
- Execution errors of the new tools and the new `set_property` refusals are `{"content":[{"type":"text","text":<message>}],"structuredContent":{"error":<code>,"message":<message>},"isError":true}`. The message is informative English text; the code is stable. Earlier `get_property`/`set_property` errors keep their text-only form.

| Code | Meaning |
| --- | --- |
| `not_found` | device, property or item is not visible |
| `invalid_type` | wrong property type for the tool, for example `get_image` on a number vector |
| `not_ready` | BLOB not in Ok state, empty or WO |
| `unavailable` | no registered BLOB content, download failed, BLOB caching off, cache failed or agent shutting down |
| `unsupported_format` | image format or RAW pixel type not supported |
| `invalid_image` | malformed RAW or JPEG data |
| `too_large` | source or produced image exceeds a limit |
| `busy` | concurrency limit of waits or image conversions reached; retry later |
| `read_only` | writes disabled by `X_MCP_ACCESS.READ_ONLY` |
| `access_denied` | write refused for the agent's own device or by `X_MCP_WRITE_RULES` |
| `failed` | allocation or conversion failure |

- `revision` is an integer (at most 2^53 - 1) that increases with every property event and message and restarts at 1 when the agent is loaded again. `updated` and `timestamp` are UTC `YYYY-MM-DDTHH:MM:SS.sssZ` wall-clock times at which the agent received the event. Waiting uses the monotonic clock.
- States are `Idle`, `Ok`, `Busy`, `Alert`; permissions `ro`, `rw`, `wo`; types `text`, `number`, `switch`, `light`, `blob`.

### Revisions in property results

`get_property` and the full `list_properties` form add `"revision"` and `"updated"` after `permission`/`rule`. `list_properties` with `"compact":true` returns each property as exactly `{"name","type","state","permission"}`.

### `wait_property`

Arguments: `device`, `property` (required); `until` `not_busy` (default), `state` or `revision`; `state` (`Idle`, `Ok`, `Busy`, `Alert`), required with `until:"state"` and forbidden otherwise; `revision` (integer), required with `until:"revision"` and forbidden otherwise; `timeout` seconds 0–50, default 10, where 0 checks once.

Result `{"outcome":…,"waited":<seconds>,"property":<snapshot or null>}`: `satisfied` with the snapshot that met the condition, `timeout` with the latest snapshot, `deleted` (null) when the property disappeared, `interrupted` (null) when the agent is unloaded. A WO snapshot carries state, revision and schema without values. Errors: `not_found` when the property is not visible at the start, `busy` when four waits run, `unavailable`. A timeout is not an error; call again for longer operations.

### `set_property` with `wait`

`wait` is a number of seconds, greater than 0 and at most 50. The result is `{"dispatched":true,"completion":…,"baseline_revision":N,"property":<snapshot or null>}` with `completion` `finished`, `timeout`, `deleted` or `interrupted`. `baseline_revision` is the property's revision before the dispatch. An unrelated update of the same property between that moment and the dispatch can end the wait early. A dispatch failure keeps the existing `Bus dispatch failed` error.

### `get_messages`

Arguments: `device` (exact name, optional), `since_revision` (integer, optional), `limit` 1–256, default 50. Without `since_revision` the newest matching messages are returned; with it, the oldest matching messages with a greater revision. Order is ascending. Messages without a device are returned only without `device`.

Result `{"messages":[{"revision","timestamp","device","property","state","event","text"}],"latest_revision","more","truncated","reset"}`. Every message has its own revision, greater than the revision of the property event it belongs to, so polling with `since_revision` set to a property revision or to `latest_revision` never misses it. `event` is `define`, `update` or `delete` for a message sent together with that property event (`state` is the state of that event, null for `delete`) and `message` for a separate bus message, whose `state` is the current state of the named property. A separate message sent right after a message-less define or delete of the same property, with no other event in between, cannot be told apart from a message of that event and is reported as one. Messages sent with the generic Idle/Ok/Busy/Alert pseudo-properties have `property` null and that state. `property`, `state` and `device` are null when the message has none. `latest_revision` is the last revision issued and can be the next `since_revision`; `more` says further messages follow (only with `since_revision`); `truncated` says older matching messages may have been dropped from the 256-message log; `reset` says `since_revision` is above `latest_revision`, so the agent was reloaded and the client should start again without it. Text is cut at the first invalid UTF-8 byte.

### `get_image`

Arguments: `device`, `property` (required); `item` (default: first item); `max_size` 64–2048, default 1024, the longest side of the result. Images are never enlarged.

`structuredContent`: `device`, `property`, `item`, `revision`, `updated` of the cached BLOB property; `source` `{format, bytes, width, height, channels (1 or 3), bits (8 or 16)}`; `image` `{mime_type, width, height, bytes, bin, resampled, stretched}`; `statistics`, the cached `AGENT_IMAGER_STATS` and `AGENT_GUIDER_STATS` of the requested device and of every agent whose `FILTER_CCD_LIST` selects it, each `{device, property, state, revision, updated, items:{name:value}}`. The agent computes no pixel statistics itself. The pixel data is the latest content the server registered, which can be newer than the cached revision.

- `.raw` (INDIGO RAW `MONO8`, `MONO16`, `RGB24`, `RGB48`): box-averaged by `bin = ceil(longest side / max_size)` and encoded with the CCD default Normal stretch (`stretched:true`). Bayer mosaics are shown as luminance.
- `.jpeg` / `.jpg`: returned unchanged when within `max_size` and the output limit; otherwise decoded at a reduced scale, box-averaged and encoded without stretch.
- Other formats, including FITS, XISF and TIFF, return `unsupported_format`; select `CCD_IMAGE_FORMAT` RAW or read `CCD_PREVIEW_IMAGE`.

Limits: source BLOB at most 128 MiB, JPEG result at most 1 MiB (else `too_large`, request a smaller `max_size`), quality 80, one conversion at a time. A JPEG whose declared size needs more than 128 MiB to decode (width × height × components, doubled for progressive images) is refused with `too_large` before decoding. Besides the copy of the source, a RAW conversion at `max_size` 2048 needs about 96 MiB for RGB48 (24 MiB binned image and the 72 MiB working copy of the JPEG encoder), 48 MiB for RGB24, 32 MiB for MONO16 and 16 MiB for MONO8; the need falls with the square of `max_size`. Content is available only for read-only BLOBs updated in Ok state while the server caches BLOBs (the default in `indigo_server`); otherwise `unavailable`.

### `find_properties`

Arguments: `query` (1–128 code points, required), `device` (exact name, optional), `limit` 1–200, default 50. ASCII letters match case-insensitively, other bytes exactly. Result `{"matches":[{"device","name","label","group","type","state","permission","matched":[…],"items":[{"name","label"}]}],"truncated"}`, sorted by device and property name; `matched` lists `device`, `name`, `label` and `item` as applicable and `items` only the matching items. No values are returned; no match is an empty successful result.
