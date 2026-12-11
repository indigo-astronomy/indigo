# INDIGO makefiles

## Top level makefiles

There are three top level makefiles:

- `Makefile` builds the platform-specific bundle (framework, tools, drivers and server) from the repository root.
- `Makefile.drvs` builds platform drivers when invoked from `indigo_drivers`, `indigo_mac_drivers` or `indigo_linux_drivers` with `-f ../Makefile.drvs`.
- `Makefile.drv` builds a particular driver when invoked from its source directory with `-f ../../Makefile.drv`, unless that driver supplies its own `Makefile`.

The top level `Makefile` generates the root `Makefile.inc`, which component makefiles include for platform detection, compiler/linker flags and build/install paths. Generate it from the repository root with `make Makefile.inc` before invoking component makefiles directly. It contains paths for the current checkout and host; after moving a checkout or changing hosts, force regeneration with `make -B Makefile.inc` even if the existing file appears up to date. Do not edit or copy this generated file between machines. A normal top level build prepares it through the `init` target.

## Second level makefiles

Component makefiles (for example, in `indigo_libs`, `indigo_tools` and `indigo_server`) must run in their own directories, with the root `Makefile.inc` already present. For example, `make -C indigo_tools all` builds the tools after the framework and its dependencies are available.

## Third level makefiles

`Makefile.drv` detects the usual driver components in their standard locations: source files, rules, firmware, and SDKs under `externals` or `bin_externals`. To customize a driver build, provide a driver-local `Makefile` or a `Makefile.inc` included by the shared rules.

### Header dependencies

`Makefile.drv` compiles `.c`, `.cpp` and `.m` sources with make's built-in compile commands plus `-MD -MP`, which write a `.d` file next to each object listing every header it includes. The `.d` files are included, so changing a header rebuilds exactly the objects that include it, and with them the archive and shared library; `-MP` keeps a deleted header from breaking the build. `-MD` rather than `-MMD` is used because the INDIGO headers come in via `-isystem`. An object without a `.d` file (built before these rules) is rebuilt once. `clean` removes the `.d` files and git ignores them. `indigo_libs/indigocat` and `indigo_libs/indigo_client` use the same scheme.

An object compiled by a driver's own recipe gets no `.d` file: this applies to the drivers with their own `Makefile` that does not include `Makefile.drv` (`aux_joystick`, `ccd_ptp`, and `ccd_andor` and `ccd_rpi` in `indigo_optional_drivers`), and to `.m` sources on a make without the built-in `COMPILE.m` variable. Dependency lines without a recipe in a driver's `Makefile.inc` add to the generated ones. `indigo_test/buildsystem/test_driver_header_dependencies.py` checks the scheme.

### Generated drivers

When a driver has a `.driver` definition, `Makefile.drv` invokes `$(BUILD_BIN)/indigo_generator` if the definition or `indigo_tools/indigo_generator.c` is newer than its generated `.c`/`.cpp` source. One generator invocation writes the source, header and `_main.c` stub; the header and stub depend on the generated source so parallel builds do not run competing generators.

The generator binary is an order-only prerequisite with its own build rule. If it is missing or older than its source, the driver build recursively invokes `indigo_tools` to build it before regeneration. Rebuilding the binary alone does not force every driver to regenerate. The root `Makefile.inc`, build directories and compiler prerequisites must already be prepared.

For a manual generator invocation, first run `make init` from the repository root, then build the generator explicitly:

```sh
make -C indigo_tools "$(pwd)/build/bin/indigo_generator"
```

Edit the `.driver` source and regenerate its outputs; do not hand-edit generated files. See [DRIVER_GENERATOR_MIGRATION.md](DRIVER_GENERATOR_MIGRATION.md) for manual invocation and migration instructions.

### Embedded files

Files compiled into C arrays with `#include` are converted by `$(BUILD_BIN)/indigo_hexdump` (source `indigo_tools/indigo_hexdump.c`), not by the system `hexdump`, which Windows lacks. `indigo_hexdump [INPUT [OUTPUT]]` writes every byte as `0x%02x, ` on one line, without a header or a trailing newline; omitted arguments mean standard input and output, so `gzip <file | indigo_hexdump` works too. The tool depends on the C library only, is built by `make -C indigo_tools all` and is not installed. The embedded JavaScript sources `boot.js` and `library/Sequencer.js` in `indigo_drivers/agent_scripting` and the embedded MCP help manuals (`indigo_docs/mcp/*.md`, `indigo_docs/mcp/agents/*.md`, `indigo_drivers/agent_scripting/library/Sequencer.md`) carry `eol=lf` in `.gitattributes`, so a Windows checkout with `core.autocrlf=true` embeds the same bytes as macOS and Linux.

- `indigo_drivers/agent_scripting/Makefile.inc` regenerates the checked-in `boot.js.dat` when `boot.js` changes, and the checked-in `library/Sequencer.js.dat` when `library/Sequencer.js` changes. The agent evaluates `boot.js` when it starts and publishes `library/Sequencer.js` to scripts as the read-only global string `indigo_sequencer_source` without evaluating it.
- `indigo_drivers/agent_mcp/Makefile` generates `mcp_help_text_0.md.dat` to `mcp_help_text_17.md.dat` from the MCP help manuals whenever one is missing or older than its source; the files are not checked in. The table `mcp_help[]` in `indigo_agent_mcp.c` assigns each file its `indigo://help/` topic and title, and the manuals are served unchanged: relative links resolve against the resource URI, so links between manuals stay inside `indigo://help/`. Adding a manual means a new array, table entry and rule here, in the Xcode build phases and in `indigo_agent_mcp.vcxproj`. The `test-agent-mcp` targets of `indigo_test/Makefile` run this Makefile for the files.
- `indigo_server/Makefile` gzips the control panel resources and converts them into `resource/*.data`.

The object that includes a generated file depends on it (`indigo_agent_mcp.o`, `indigo_agent_scripting.o`, `indigo_server.o`), so a regenerated file recompiles the object and rebuilds the archive and shared library; a prerequisite on the `.c` file would not, because the source itself is never remade. `indigo_test/buildsystem/test_embedded_file_dependencies.py` checks these dependencies.

As with the generator, the tool is an order-only prerequisite with its own rule: these makefiles build it through `indigo_tools` when it is missing or older than its source, so standalone driver and server builds work once the root `Makefile.inc` and build directories exist. The Xcode project builds the `indigo_hexdump` target before the `indigo` and `indigo_m1` libraries. The `boot.js.dat` build phases of the `indigo` and `indigo_m1` targets also generate `library/Sequencer.js.dat`, and a further build phase of both targets generates the MCP help files. In `indigo_windows.sln` the `indigo_hexdump` project is built first, always for x64 so that it also runs on an x64 host building ARM64, and the pre-build steps of `indigo_agent_mcp` and `indigo_agent_scripting` run it; those of `indigo_agent_scripting` generate both of its files.

### Test makefile

`indigo_test/Makefile` has a pattern rule for the driver archives its tests link, named either `$(BUILD_DRIVERS)/indigo_<driver>.a` or `../build/drivers/indigo_<driver>.a`. The archive depends on the `.c`, `.cpp`, `.m` and `.h` files of the driver folder found under `indigo_*drivers/`, except the `_main.c` or `_main.cpp` stub, which is not part of the archive, and the rule runs that folder's own `Makefile` or `Makefile.drv`. The `../build/drivers` name goes through the `$(BUILD_DRIVERS)` target, so a parallel make builds each driver once. A missing archive, or one older than a source of its driver, is therefore rebuilt before the test is linked, so a test never links a stale archive. The framework library is not rebuilt this way: run `make all` from the repository root when `build/lib/libindigo` is missing or framework sources change.
