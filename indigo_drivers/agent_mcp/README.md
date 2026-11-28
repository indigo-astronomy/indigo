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

### Using ChatGPT

Connect the agent as a custom MCP server in ChatGPT. The current Plugins interface does not require enabling Developer Mode first; availability depends on your account and workspace permissions. See OpenAI's [custom MCP connection requirements](https://help.openai.com/en/articles/12584461-connecting-custom-mcp-servers-in-chatgpt).

1. Start INDIGO with `indigo_server indigo_agent_mcp` as described above. Keep it running during setup and use. The local endpoint is `http://127.0.0.1:7624/mcp`; adjust the host and port for your installation.
2. Provide a route from ChatGPT to that endpoint. ChatGPT's cloud connection cannot directly reach your computer's `localhost` or private LAN address. Choose one of the following routes before adding the server.

   For a private installation, follow OpenAI's [Secure MCP Tunnel setup guide](https://developers.openai.com/api/docs/guides/secure-mcp-tunnels). Create a tunnel with the required Platform permissions and associate it with your ChatGPT workspace. Install `tunnel-client` on the INDIGO host; use `tunnel-client help quickstart` to configure your tunnel ID and the HTTP upstream `--mcp-server-url http://127.0.0.1:7624/mcp`. Supply its runtime API key securely, outside this repository. Check the profile with `tunnel-client doctor --profile <profile> --explain`, then keep `tunnel-client run --profile <profile>` running. This uses outbound HTTPS to OpenAI without opening inbound Internet ports.

   Alternatively, use a public HTTPS reverse proxy with authentication compatible with ChatGPT, forwarding only `/mcp`. Do not publish port 7624 or an unauthenticated forwarding URL: the agent exposes readable values, including tokens, and device-control writes. HTTPS alone does not restrict access.

3. In ChatGPT, open **Plugins** > **+** > **Add custom MCP server** and name it **INDIGO**. Under **Connection**, select **Tunnel** and your tunnel, or enter your protected public HTTPS URL including `/mcp`. Match authentication to the route: the agent has no MCP-server authentication; the private tunnel client authenticates separately to OpenAI. For a public proxy, configure the authentication that the proxy enforces.
4. Review the warning, acknowledge it, and select **Create as a plugin**. Inspect the discovered tools: `get_help`, `list_devices`, `list_properties`, `get_property` and `set_property`. Install the resulting plugin, start a new chat, type `@`, and select **INDIGO**. These steps follow OpenAI's [connection and testing guide](https://developers.openai.com/plugins/deploy/connect-chatgpt).

For the first request, use:

> Use INDIGO only for read-only discovery. Call get_help with no arguments, then list_devices with no arguments. Summarize the available devices and agents. Do not call set_property, load drivers, connect equipment, or start any operation.

Confirm that the chat shows successful tool results. The prompt limits this request; it does not turn the server into a read-only endpoint.

The endpoint uses Streamable HTTP with JSON responses, not legacy SSE; a browser GET returns HTTP 405. If discovery fails, check tunnel readiness, workspace association, or proxy authentication. The agent requires protocol `2025-11-25` after initialization and rejects requests carrying `Origin`. These instructions follow the agent source and OpenAI documentation; an end-to-end ChatGPT connection has not been verified for this driver.

## Status

Driver version 3.0.0.5 starts the service on load. The historical client/simulator checks below apply to their recorded versions; they do not claim that a running server has been reloaded with this version.

MCP `2025-11-25`: initialization with agent-first instructions, initialized notifications, ping, `resources/list`, `resources/read`, and tools `get_help`, `list_devices`, `list_properties`, `get_property` and `set_property`. Discovery, reads and reversible text writes were verified with Codex CLI `0.166.0-alpha.5.1` and Claude Desktop `4.16336.0` in local Code mode, using the CCD and mount simulators. Client-side numeric/switch writes, BLOB downloads and Desktop Chat were not exercised.

## Notes

The agent returns JSON responses and closes each HTTP connection. It issues no session ID and provides no SSE stream. The endpoint rejects requests carrying `Origin` and has no authentication. Loading the agent exposes all visible readable properties to clients that can reach the existing server listener, including readable token values. Write-only property schemas are discoverable, but their values are never cached or returned. `set_property` supports visible RW/WO text, number and switch properties, including server and agent controls. Light and BLOB writes are unsupported. Input is bounded to 64 KiB, 256 JSON tokens, depth 16 and eight admitted requests, with finite read deadlines. HTTP 503 can indicate admission capacity, transient shutdown or request-allocation failure; it is not a default disabled service awaiting a connection toggle.

`set_property` takes `device`, `property`, and an `items` object mapping exact item names to typed values. An optional `token` is a hexadecimal string of 1–16 digits; omitted means zero, with no inherited device/master token. A result with `dispatched: true` and `completion: "not_confirmed"` records a bus dispatch attempt, which does not prove token acceptance or device completion. Observe subsequent state using `get_property`, or `list_properties` for WO properties. Retrying a write may repeat the operation.

Results reflect the latest bus definitions and updates; reading does not poll hardware. Number values and targets remain distinct. BLOB items contain URLs, formats and sizes; payloads are neither copied nor encoded as base64. Local `/blob/` URLs are relative to the same INDIGO server. Results and cached text use dynamic allocation. Unload drains HTTP callbacks before detaching the internal bus client and releasing its cache/device.

## Embedded operating manuals

The agent compiles 18 Markdown resources into its binary. Start with `get_help({})` (topic `README.md`) or discover URIs with `resources/list`. Read a manual using `get_help({"topic":"agents/imager.md"})`, its full URI `indigo://help/agents/imager.md`, or `resources/read` with `{"uri":"indigo://help/agents/imager.md"}`. Topics are exact relative names including `.md`; an unknown `get_help` topic returns `isError:true`. The tool returns raw Markdown text without `structuredContent`; the four bus tools retain their existing contracts.

Help reads are read-only and require no runtime documentation files, Internet access or loaded science agents. Included manual links are rewritten to embedded URIs with anchors preserved. Links outside the bundle are optional provenance, not required runtime resources. The manuals describe agent-first setup, prerequisites, operation, monitoring and recovery; recipe gaps and lack of model/hardware validation remain explicit.

The complete canonical Sequencer reference is `indigo://help/reference/sequencer.md`. This embeds documentation, not executable Sequencer.js: pre-evaluation through a native client/configuration remains necessary.

Manual sources are in [indigo_docs/mcp](../../indigo_docs/mcp/README.md). After changing them or the canonical Sequencer reference, run from the repository root:

```sh
python3 indigo_drivers/agent_mcp/generate_help.py
python3 indigo_drivers/agent_mcp/generate_help.py --check
```

The generated header is checked in for Make, Xcode and Windows builds; no Python runtime is required by the agent. Generator consistency checks are separate from protocol checks and model-level acceptance of the operating recipes.

Help links may include a `#section` fragment. `get_help` and `resources/read` resolve the whitelisted base topic/URI and return the complete manual; section navigation is client-side. Fragments do not enable arbitrary file or URL access.

## Testing

- 2026-11-04 15:51 3.0.0.0 mac arm64 Codex CLI 0.166.0-alpha.5.1 (simulators) 8/8 OK
- 2026-11-04 20:27 3.0.0.0 mac arm64 Claude Desktop Code 4.16336.0 (simulators) 9/9 OK
- 2026-11-05 12:24 3.0.0.3 mac arm64 simulator 34/34 OK
