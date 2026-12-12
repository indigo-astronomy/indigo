include ../../Makefile.drv

# The embedded MCP help manuals are not checked in; each mcp_help_text_N.md.dat is generated from its Markdown source whenever
# it is missing or older. The object includes the generated files; a dependency of the .c file would not rebuild it, the .c
# file itself has no recipe and keeps its timestamp. The tool is an order-only prerequisite, so a rebuilt tool does not by
# itself regenerate the files.
MCP_HELP_DAT = $(addprefix mcp_help_text_, $(addsuffix .md.dat, 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18))

indigo_agent_mcp.o: $(MCP_HELP_DAT)

mcp_help_text_0.md.dat: ../../indigo_docs/mcp/README.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/README.md mcp_help_text_0.md.dat

mcp_help_text_1.md.dat: ../../indigo_docs/mcp/instructions.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/instructions.md mcp_help_text_1.md.dat

mcp_help_text_2.md.dat: ../../indigo_docs/mcp/server-and-devices.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/server-and-devices.md mcp_help_text_2.md.dat

mcp_help_text_3.md.dat: ../../indigo_docs/mcp/agent-catalog.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agent-catalog.md mcp_help_text_3.md.dat

mcp_help_text_4.md.dat: ../../indigo_docs/mcp/acceptance-scenarios.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/acceptance-scenarios.md mcp_help_text_4.md.dat

mcp_help_text_5.md.dat: ../../indigo_docs/mcp/agents/imager.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/imager.md mcp_help_text_5.md.dat

mcp_help_text_6.md.dat: ../../indigo_docs/mcp/agents/guider.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/guider.md mcp_help_text_6.md.dat

mcp_help_text_7.md.dat: ../../indigo_docs/mcp/agents/mount.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/mount.md mcp_help_text_7.md.dat

mcp_help_text_8.md.dat: ../../indigo_docs/mcp/agents/platesolver.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/platesolver.md mcp_help_text_8.md.dat

mcp_help_text_9.md.dat: ../../indigo_docs/mcp/agents/astrometry.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/astrometry.md mcp_help_text_9.md.dat

mcp_help_text_10.md.dat: ../../indigo_docs/mcp/agents/configuration.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/configuration.md mcp_help_text_10.md.dat

mcp_help_text_11.md.dat: ../../indigo_docs/mcp/agents/auxiliary.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/auxiliary.md mcp_help_text_11.md.dat

mcp_help_text_12.md.dat: ../../indigo_docs/mcp/agents/scripting.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/scripting.md mcp_help_text_12.md.dat

mcp_help_text_13.md.dat: ../../indigo_docs/mcp/agents/sequencer.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/sequencer.md mcp_help_text_13.md.dat

mcp_help_text_14.md.dat: ../../indigo_docs/mcp/agents/alpaca.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/alpaca.md mcp_help_text_14.md.dat

mcp_help_text_15.md.dat: ../../indigo_docs/mcp/agents/mcp.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/mcp.md mcp_help_text_15.md.dat

mcp_help_text_16.md.dat: ../../indigo_docs/mcp/agents/test.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/test.md mcp_help_text_16.md.dat

mcp_help_text_17.md.dat: ../agent_scripting/library/Sequencer.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../agent_scripting/library/Sequencer.md mcp_help_text_17.md.dat

mcp_help_text_18.md.dat: ../../indigo_docs/mcp/agents/planner.md | $(BUILD_BIN)/indigo_hexdump
	$(BUILD_BIN)/indigo_hexdump ../../indigo_docs/mcp/agents/planner.md mcp_help_text_18.md.dat

$(BUILD_BIN)/indigo_hexdump: ../../indigo_tools/indigo_hexdump.c
	$(MAKE) -C ../../indigo_tools $(BUILD_BIN)/indigo_hexdump
