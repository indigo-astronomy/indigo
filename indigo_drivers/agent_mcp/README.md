# MCP agent

## Supported devices

INDIGO devices and agents with visible properties.

## Supported platforms

Portable C implementation. macOS builds and synthetic tests are verified; Linux and Windows execution remain unverified.

## License

INDIGO Astronomy open-source license. The existing private jsmn tokenizer is MIT licensed; its license is retained in `../../indigo_libs/externals/jsmn/jsmn.h`.

## Use

Start `indigo_server indigo_agent_mcp`, or load `indigo_agent_mcp` through server `DRIVERS` using an existing native control path. The service starts immediately when the agent loads and stops when it unloads; no agent `CONNECTION` property or separate connect step is exposed. Its URL is `http://127.0.0.1:7624/mcp` on the default server port.

### Using Codex

With INDIGO running on the same computer, register its Streamable HTTP endpoint in Codex CLI and list the configured servers:

```sh
codex mcp add indigo --url http://127.0.0.1:7624/mcp
codex mcp list
```

Adjust the host and port for your installation. The list command confirms the saved configuration; use `list_devices` in a Codex session to verify communication with INDIGO.

### Using Claude

Claude Desktop local Code sessions can use the same HTTP URL through a project `.mcp.json` entry with `"type": "http"`. Desktop Chat local-process integrations require a compatible stdio-to-HTTP bridge; no bridge is provided here. Claude remote connectors originate from Anthropic's cloud and cannot directly reach a localhost server. See [Claude Desktop shared configuration](https://code.claude.com/docs/en/desktop#shared-configuration).

## Status

Driver version 3.0.0.5 starts the service on load. The historical client/simulator checks below apply to their recorded versions; they do not claim that a running server has been reloaded with this version.

MCP `2025-11-25`: initialization with agent-first instructions, initialized notifications, ping, `resources/list`, `resources/read`, and tools `get_help`, `list_devices`, `list_properties`, `get_property` and `set_property`. Discovery, reads and reversible text writes were verified with Codex CLI `0.166.0-alpha.5.1` and Claude Desktop `4.16336.0` in local Code mode, using the CCD and mount simulators. Client-side numeric/switch writes, BLOB downloads and Desktop Chat were not exercised.

## Notes

The agent returns JSON responses and closes each HTTP connection. It issues no session ID and provides no SSE stream. The endpoint rejects requests carrying `Origin` and has no authentication. Loading the agent exposes all visible readable properties to clients that can reach the existing server listener, including readable token values. Write-only property schemas are discoverable, but their values are never cached or returned. `set_property` supports visible RW/WO text, number and switch properties, including server and agent controls. Light and BLOB writes are unsupported. Input is bounded to 64 KiB, 256 JSON tokens, depth 16 and eight admitted requests, with finite read deadlines. HTTP 503 can indicate admission capacity, transient shutdown or request-allocation failure; it is not a default disabled service awaiting a connection toggle.

`set_property` takes `device`, `property`, and an `items` object mapping exact item names to typed values. An optional `token` is a hexadecimal string of 1–16 digits; omitted means zero, with no inherited device/master token. A result with `dispatched: true` and `completion: "not_confirmed"` records a bus dispatch attempt, which does not prove token acceptance or device completion. Observe subsequent state using `get_property`, or `list_properties` for WO properties. Retrying a write may repeat the operation.

Results reflect the latest bus definitions and updates; reading does not poll hardware. Number values and targets remain distinct. BLOB items contain URLs, formats and sizes; payloads are neither copied nor encoded as base64. Local `/blob/` URLs are relative to the same INDIGO server. Results and cached text use dynamic allocation. Unload drains HTTP callbacks before detaching the internal bus client and releasing its cache/device.

## Embedded operating manuals

The agent compiles 18 Markdown resources into its binary. Start with `get_help({})` (topic `README.md`) or discover URIs with `resources/list`. Read a manual using `get_help({"topic":"agents/imager.md"})`, its full URI `indigo://help/agents/imager.md`, or `resources/read` with `{"uri":"indigo://help/agents/imager.md"}`. Topics are exact relative names including `.md`; an unknown `get_help` topic returns `isError:true`. The tool returns raw Markdown text without `structuredContent`; the four bus tools retain their existing contracts.

Help reads are read-only and require no runtime documentation files, Internet access or loaded science agents. Manuals are embedded verbatim; links are not rewritten, and relative links between manuals under `indigo_docs/mcp` resolve against `indigo://help/<topic>`. The links between `agents/sequencer.md` and the Sequencer reference do not lead to served URIs; open `indigo://help/reference/sequencer.md` or `indigo://help/agents/platesolver.md` directly. Links outside the bundle are optional provenance, not required runtime resources. The manuals describe agent-first setup, prerequisites, operation, monitoring and recovery; recipe gaps and lack of model/hardware validation remain explicit.

The complete canonical Sequencer reference is `indigo://help/reference/sequencer.md`. This embeds documentation, not executable Sequencer.js: pre-evaluation through a native client/configuration remains necessary.

Manual sources are in [indigo_docs/mcp](../../indigo_docs/mcp/README.md). Nothing generated is checked in: make, Xcode and Visual Studio convert each manual with `indigo_hexdump` into `mcp_help_text_N.md.dat` at build time, and `indigo_agent_mcp.c` includes it; no Python runtime is required. Adding a manual means adding its `.dat` rule, array and `mcp_help[]` table entry in the `Makefile`, `indigo_agent_mcp.c`, the Xcode build phases and `indigo_agent_mcp.vcxproj`; see [MAKEFILES.md](../../indigo_docs/MAKEFILES.md#embedded-files). Build checks are separate from protocol checks and model-level acceptance of the operating recipes.

Help links may include a `#section` fragment. `get_help` and `resources/read` resolve the whitelisted base topic/URI and return the complete manual; section navigation is client-side. Fragments do not enable arbitrary file or URL access.

## Testing

- 2026-11-04 15:51 3.0.0.0 mac arm64 Codex CLI 0.166.0-alpha.5.1 (simulators) 8/8 OK
- 2026-11-04 20:27 3.0.0.0 mac arm64 Claude Desktop Code 4.16336.0 (simulators) 9/9 OK
- 2026-11-05 12:24 3.0.0.3 mac arm64 simulator 34/34 OK
- 2026-11-28 21:39 3.0.0.5 mac arm64 Codex CLI 0.171.0-alpha.13.2 (simulators, list_devices) 1/1 OK
- 2026-11-28 21:40 3.0.0.5 mac arm64 Claude Desktop Code 7.37095.0 (simulators, list_devices) 1/1 OK
