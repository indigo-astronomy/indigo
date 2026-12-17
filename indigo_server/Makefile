#---------------------------------------------------------------------
#
# Copyright (c) 2018-2025 CloudMakers, s. r. o.
# All rights reserved.
#
# You can use this software under the terms of 'INDIGO Astronomy
# open-source license' (see LICENSE.md).
#
# THIS SOFTWARE IS PROVIDED BY THE AUTHORS 'AS IS' AND ANY EXPRESS
# OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
# WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
# ARE DISCLAIMED. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
# DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
# DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
# GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
# INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
# WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
# NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
# SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#
#---------------------------------------------------------------------

include ../Makefile.inc

SIMULATOR_LIBS=$(wildcard $(BUILD_DRIVERS)/indigo_*_simulator.a)
DRIVER_LIBS=$(wildcard $(BUILD_DRIVERS)/indigo_*.a)

all: $(BUILD_BIN)/indigo_server

install:
	cp $(BUILD_BIN)/indigo_server $(INSTALL_BIN)

uninstall:
	rm -f $(INSTALL_BIN)/indigo_server

status:
	@printf "\nindigo_server -------------------------\n\n"

clean: status
	rm -f *.o $(BUILD_BIN)/indigo_server *.data resource/*.data

clean-all: status
	git clean -dfx

$(BUILD_BIN)/indigo_server: ctrlpanel indigo_server.o $(SIMULATOR_LIBS)
ifeq ($(OS_DETECTED),Darwin)
	$(CC) $(CFLAGS) -o $@ indigo_server.o $(SIMULATOR_LIBS) $(LDFLAGS) -lstdc++ -lindigo -lindigocat
	install_name_tool -add_rpath @loader_path/../drivers $@
	install_name_tool -change $(BUILD_LIB)/libindigo.dylib  @rpath/../lib/libindigo.dylib $@
	install_name_tool -change $(INDIGO_ROOT)/$(BUILD_LIB)/libusb-1.0.dylib  @rpath/../lib/libusb-1.0.dylib $@
else
	$(CC) $(CFLAGS) -o $@ indigo_server.o $(SIMULATOR_LIBS) $(LDFLAGS) -lz -lstdc++ -lindigo -lindigocat
endif

#---------------------------------------------------------------------
#
#	Control panel
#
#---------------------------------------------------------------------

CTRLPANEL_DATA = resource/data/constellations.bounds.json.data resource/data/mw.json.data resource/data/constellations.json.data resource/data/planets.json.data

ctrlpanel_data: $(CTRLPANEL_DATA)

CTRLPANEL_FILES = resource/celestial.min.js.data resource/d3.min.js.data resource/celestial.css.data resource/mng.html.data resource/ctrl.html.data resource/imager.html.data resource/mount.html.data resource/guider.html.data resource/astrometry.html.data resource/script.html.data resource/planner.html.data resource/scheduler.html.data resource/indigo.js.data resource/mng.png.data resource/components.js.data resource/mount.png.data resource/ctrl.png.data resource/imager.png.data resource/guider.png.data resource/astrometry.png.data resource/script.png.data resource/planner.png.data resource/scheduler.png.data resource/indigo.css.data resource/bootstrap.min.css.data resource/glyphicons.css.data resource/jquery.min.js.data resource/bootstrap.min.js.data resource/popper.min.js.data resource/vue.global.prod.js.data resource/glyphicons-regular.ttf.data resource/Sequencer.js.data

ctrlpanel: ctrlpanel_data $(CTRLPANEL_FILES)

# indigo_server.c includes the generated files, so a regenerated resource must recompile it
indigo_server.o: $(CTRLPANEL_DATA) $(CTRLPANEL_FILES)

resource/Sequencer.js.data: ../indigo_drivers/agent_scripting/library/Sequencer.js | $(BUILD_BIN)/indigo_hexdump
	cat $< | gzip | $(BUILD_BIN)/indigo_hexdump >$@

%.data: % | $(BUILD_BIN)/indigo_hexdump
	cat $< | gzip | $(BUILD_BIN)/indigo_hexdump >$@

$(BUILD_BIN)/indigo_hexdump: ../indigo_tools/indigo_hexdump.c
	$(MAKE) -C ../indigo_tools $(BUILD_BIN)/indigo_hexdump
