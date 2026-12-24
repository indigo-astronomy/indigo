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

INDIGO_VERSION = 3.0
INDIGO_BUILD = 12

# Pre-release marker. When set (e.g. "beta", "beta1", "rc1") the value is
# appended to the .deb build number with a tilde, following Debian's
# pre-release convention: dpkg sorts "3.0-369~beta" as older than "3.0-369",
# so the final release of the same build automatically supersedes the beta.
# The marker is NOT folded into INDIGO_BUILD itself, so the runtime value
# baked into indigo_config.h stays clean (just the number). Keep empty for
# official releases.
INDIGO_PRERELEASE =

ifneq ($(INDIGO_PRERELEASE),)
  INDIGO_PACKAGE_BUILD = $(INDIGO_BUILD)~$(INDIGO_PRERELEASE)
else
  INDIGO_PACKAGE_BUILD = $(INDIGO_BUILD)
endif

INDIGO_MAJOR := $(firstword $(subst ., ,$(INDIGO_VERSION)))
INDIGO_MINOR := $(lastword $(subst ., ,$(INDIGO_VERSION)))
INDIGO_VERSION_HEX := $(shell printf '0x%02x%02x' $(INDIGO_MAJOR) $(INDIGO_MINOR))

# Debian package name. The 3.x line is shipped as a separate "indigo3" beta
# package so it can be installed from the same apt repository alongside the
# stable 2.x "indigo" package. Both packages declare Replaces+Conflicts on the
# other so apt can switch in either direction, and the beta also Provides:
# indigo so third-party packages depending on "indigo" resolve against either.
ifeq ($(INDIGO_MAJOR),3)
  INDIGO_PACKAGE = indigo3
  INDIGO_PACKAGE_OTHER = indigo
else
  INDIGO_PACKAGE = indigo
  INDIGO_PACKAGE_OTHER = indigo3
endif
INDIGO_SOLVER_PACKAGE = $(INDIGO_PACKAGE)-solver

INDIGO_ROOT = $(shell pwd)
BUILD_ROOT = $(INDIGO_ROOT)/build
BUILD_BIN = $(BUILD_ROOT)/bin
BUILD_DRIVERS = $(BUILD_ROOT)/drivers
BUILD_LIB = $(BUILD_ROOT)/lib
BUILD_INCLUDE = $(BUILD_ROOT)/include
BUILD_SHARE = $(BUILD_ROOT)/share

INSTALL_ROOT = /
INSTALL_BIN = $(INSTALL_ROOT)/usr/local/bin
INSTALL_LIB = $(INSTALL_ROOT)/usr/local/lib
INSTALL_INCLUDE = $(INSTALL_ROOT)/usr/local/include
INSTALL_ETC = $(INSTALL_ROOT)/etc
INSTALL_SHARE = $(INSTALL_ROOT)/usr/local/share
INSTALL_RULES = $(INSTALL_ROOT)/lib/udev/rules.d
INSTALL_FIRMWARE = $(INSTALL_ROOT)/lib/firmware

STABLE_DRIVERS = agent_auxiliary agent_guider agent_imager agent_mount ao_sx aux_cloudwatcher aux_dragonfly aux_dsusb aux_fbc aux_flatmaster aux_flipflat aux_joystick aux_mgbox aux_ppb aux_simulator aux_sqm aux_upb aux_usbdp ccd_altair ccd_apogee ccd_asi ccd_atik ccd_dsi ccd_fli ccd_iidc ccd_mi ccd_ptp ccd_qsi ccd_sbig ccd_simulator ccd_ssag ccd_sx ccd_touptek ccd_uvc dome_dragonfly dome_nexdome3 dome_simulator focuser_asi focuser_dmfc focuser_dsd focuser_efa focuser_fcusb focuser_fli focuser_focusdreampro focuser_lunatico focuser_moonlite focuser_steeldrive2 focuser_usbv3 focuser_wemacro gps_gpsd gps_nmea gps_simulator guider_asi guider_cgusbst4 guider_gpusb mount_asi mount_ioptron mount_lx200 mount_mxhd mount_nexstar mount_nexstaraux mount_pmc8 mount_simulator mount_synscan mount_temma rotator_lunatico rotator_simulator system_ascol wheel_asi wheel_atik wheel_fli wheel_manual wheel_qhy wheel_sx aux_rpio focuser_wemacro_bt focuser_mypro2 agent_astrometry mount_rainbow agent_scripting focuser_mjkzz focuser_mjkzz_bt dome_talon6ror aux_geoptikflat ccd_svb ccd_playerone agent_config ccd_omegonpro ccd_ssg ccd_rising ccd_mallin wheel_playerone ccd_ogma aux_uch aux_wcv4ec aux_wbprov3 aux_wbplusv3 indigo_wheel_mi rotator_wa focuser_primaluce focuser_qhy ccd_bresser ccd_atik2 ccd_svb2 rotator_asi ccd_baccam ccd_meade aux_svbpowerbox focuser_askar polaralign_simulator aux_giotto aux_alto ccd_qhy2 agent_alpaca ccd_libcamera ccd_pentax aux_rts agent_platesolver agent_scheduler agent_planner
UNSTABLE_DRIVERS = ccd_qhy
UNTESTED_DRIVERS = aux_arteskyflat dome_baader dome_nexdome focuser_lakeside focuser_nfocus focuser_nstep focuser_optec focuser_robofocus wheel_optec wheel_quantum wheel_trutek wheel_xagyl dome_skyroof aux_skyalert dome_beaver focuser_astromechanics aux_astromechanics rotator_optec mount_starbook focuser_prodigy wheel_indigo rotator_falcon focuser_ioptron focuser_optecfl focuser_fc3 aux_upb3 focuser_lacerta polaralign_mlastro mount_nyx
DEVELOPED_DRIVERS =
OPTIONAL_DRIVERS = ccd_andor ccd_rpi
EXCLUDED_DRIVERS = agent_test

#---------------------------------------------------------------------
#
#	Platform detection
#
#---------------------------------------------------------------------

DEBUG_BUILD = -g

ifeq ($(OS),Windows_NT)
	OS_DETECTED = Windows
else
	OS_DETECTED = $(shell uname -s)
	ARCH_DETECTED = $(shell uname -m)
	ifeq ($(OS_DETECTED),Darwin)
		CC = /usr/bin/clang
		AR = /usr/bin/libtool
		ifeq ($(findstring arm64e,$(shell file $(CC))),arm64e)
			MAC_ARCH = -arch x86_64 -arch arm64
		else
			MAC_ARCH = -arch x86_64
		endif
		CFLAGS = $(DEBUG_BUILD) $(MAC_ARCH) -mmacosx-version-min=10.10 -fPIC -O3 -isystem$(INDIGO_ROOT)/indigo_libs -I$(INDIGO_ROOT)/indigo_drivers -I$(INDIGO_ROOT)/indigo_mac_drivers -I$(BUILD_INCLUDE) -std=gnu11 -DINDIGO_MACOS -Duint=unsigned
		CXXFLAGS = $(DEBUG_BUILD) $(MAC_ARCH) -mmacosx-version-min=10.10 -fPIC -O3 -isystem$(INDIGO_ROOT)/indigo_libs -I$(INDIGO_ROOT)/indigo_drivers -I$(INDIGO_ROOT)/indigo_mac_drivers -I$(BUILD_INCLUDE) -std=gnu++11 -DINDIGO_MACOS
		MFLAGS = $(DEBUG_BUILD) $(MAC_ARCH) -mmacosx-version-min=10.10 -fPIC -fno-common -O3 -fobjc-arc -isystem$(INDIGO_ROOT)/indigo_libs -I$(INDIGO_ROOT)/indigo_drivers -I$(INDIGO_ROOT)/indigo_mac_drivers -I$(BUILD_INCLUDE) -std=gnu11 -DINDIGO_MACOS -Wobjc-property-no-attribute
		LDFLAGS = $(DEBUG_BUILD) $(MAC_ARCH) -headerpad_max_install_names -framework Cocoa -mmacosx-version-min=10.10 -framework CoreFoundation -framework IOKit -framework ImageCaptureCore -framework IOBluetooth -lobjc  -L$(BUILD_LIB)
		ARFLAGS = -static -o
		SOEXT = dylib
		INSTALL_ROOT = $(INDIGO_ROOT)/install
	endif
	ifeq ($(OS_DETECTED),Linux)
		# uname -m reports the kernel architecture, not the userland one: a 32-bit
		# getconf LONG_BIT reflects the actual userland bitness.
		ifeq ($(ARCH_DETECTED),aarch64)
			ifeq ($(shell getconf LONG_BIT 2>/dev/null),32)
				ARCH_DETECTED = armv7l
			endif
		endif
		ifeq ($(ARCH_DETECTED),armv6l)
			ARCH_DETECTED = arm
			DEBIAN_ARCH = armhf
			DRPI_MANAGEMENT = -DRPI_MANAGEMENT
		endif
		ifeq ($(ARCH_DETECTED),armv7l)
			ARCH_DETECTED = arm
			DEBIAN_ARCH = armhf
			DRPI_MANAGEMENT = -DRPI_MANAGEMENT
		endif
		ifeq ($(ARCH_DETECTED),aarch64)
			ARCH_DETECTED = arm64
			DEBIAN_ARCH = arm64
			DRPI_MANAGEMENT = -DRPI_MANAGEMENT
		endif
		ifeq ($(ARCH_DETECTED),i686)
			ARCH_DETECTED = x86
			DEBIAN_ARCH = i386
			EXCLUDED_DRIVERS += ccd_playerone
		endif
		ifeq ($(ARCH_DETECTED),x86_64)
			ifneq ($(wildcard /lib/x86_64-linux-gnu/),)
				ARCH_DETECTED = x64
				DEBIAN_ARCH = amd64
			else ifneq ($(wildcard /lib64/),)
				ARCH_DETECTED = x64
				DEBIAN_ARCH = amd64
			else
				ARCH_DETECTED = x86
				DEBIAN_ARCH = i386
			endif
		endif
		CC = gcc
		AR = ar
		LDFLAGS = -lm -lrt -lusb-1.0 -pthread -L$(BUILD_LIB) -Wl,-rpath=\\\$$\$$ORIGIN/../lib,-rpath=\\\$$\$$ORIGIN/../drivers,-rpath=.
		ifeq ($(ARCH_DETECTED),arm)
			CFLAGS = $(DEBUG_BUILD) -fPIC -O3 -march=armv6 -mfpu=vfp -mfloat-abi=hard -marm -mthumb-interwork -I$(INDIGO_ROOT)/indigo_libs -I$(INDIGO_ROOT)/indigo_drivers -I$(INDIGO_ROOT)/indigo_linux_drivers -I$(BUILD_INCLUDE) -std=gnu11 -pthread -DINDIGO_LINUX $(DRPI_MANAGEMENT) -D_FILE_OFFSET_BITS=64
			CXXFLAGS = $(DEBUG_BUILD) -fPIC -O3 -march=armv6 -mfpu=vfp -mfloat-abi=hard -marm -mthumb-interwork -I$(INDIGO_ROOT)/indigo_libs -I$(INDIGO_ROOT)/indigo_drivers -I$(INDIGO_ROOT)/indigo_linux_drivers -I$(BUILD_INCLUDE) -std=gnu++11 -pthread -DINDIGO_LINUX
		else
			CFLAGS = $(DEBUG_BUILD) -fPIC -O3 -isystem$(INDIGO_ROOT)/indigo_libs -I$(INDIGO_ROOT)/indigo_drivers -I$(INDIGO_ROOT)/indigo_linux_drivers -I$(BUILD_INCLUDE) -std=gnu11 -pthread -DINDIGO_LINUX $(DRPI_MANAGEMENT)
			CXXFLAGS = $(DEBUG_BUILD) -fPIC -O3 -isystem$(INDIGO_ROOT)/indigo_libs -I$(INDIGO_ROOT)/indigo_drivers -I$(INDIGO_ROOT)/indigo_linux_drivers -I$(BUILD_INCLUDE) -std=gnu++11 -pthread -DINDIGO_LINUX
		endif
		ARFLAGS = -rv
		SOEXT = so
	endif
endif

.PHONY: init all clean clean-all

all:	init $(BUILD_LIB)/libindigo.$(SOEXT)
	@$(MAKE)	-C indigo_libs all
	@$(MAKE)	-C indigo_tools all
	@$(MAKE)	-C indigo_drivers -f ../Makefile.drvs all
ifeq ($(OS_DETECTED),Darwin)
	@$(MAKE)	-C indigo_mac_drivers  -f ../Makefile.drvs all
endif
ifeq ($(OS_DETECTED),Linux)
	@$(MAKE)	-C indigo_linux_drivers  -f ../Makefile.drvs all
endif
	@$(MAKE)	-C indigo_server all
	@echo
	@grep --color=always -ro '// TODO.*' indigo_drivers/*/*.c*
	@echo
	@grep --color=always -ro '// TODO.*' indigo_libs/*.c* indigo_libs/*/*.c*

$(BUILD_LIB)/libindigo.$(SOEXT): $(wildcard $(INDIGO_ROOT)/indigo_libs/indigo/*.h)
	@echo --------------------------------------------------------------------- Forced clean - framework headers are changed
	@$(MAKE) clean

status:
	@$(MAKE)	-C indigo_libs status
	@$(MAKE)	-C indigo_tools status
	@$(MAKE)	-C indigo_drivers -f ../Makefile.drvs status
ifeq ($(OS_DETECTED),Darwin)
	@$(MAKE)	-C indigo_mac_drivers -f ../Makefile.drvs status
endif
ifeq ($(OS_DETECTED),Linux)
	@$(MAKE)	-C indigo_linux_drivers -f ../Makefile.drvs status
endif
	@$(MAKE)	-C indigo_server status

reconfigure:
	rm -f Makefile.inc
	install -d -m 0755 $(INSTALL_ROOT)
	install -d -m 0755 $(INSTALL_BIN)
	install -d -m 0755 $(INSTALL_LIB)
	install -d -m 0755 $(INSTALL_INCLUDE)
	install -d -m 0755 $(INSTALL_ETC)
	install -d -m 0755 $(INSTALL_SHARE)
	install -d -m 0755 $(INSTALL_SHARE)/indigo
	install -d -m 0755 $(INSTALL_SHARE)/indi
	install -d -m 0755 $(INSTALL_RULES)
	install -d -m 0755 $(INSTALL_FIRMWARE)

install: reconfigure init all
	@sudo $(MAKE)	-C indigo_libs install
	@sudo $(MAKE)	-C indigo_tools install
	@sudo $(MAKE)	-C indigo_drivers -f ../Makefile.drvs install
ifeq ($(OS_DETECTED),Darwin)
	@sudo $(MAKE)	-C indigo_mac_drivers -f ../Makefile.drvs install
endif
ifeq ($(OS_DETECTED),Linux)
	@sudo $(MAKE)	-C indigo_linux_drivers -f ../Makefile.drvs install
endif
	@sudo $(MAKE)	-C indigo_server install
ifeq ($(OS_DETECTED),Linux)
	sudo udevadm control --reload-rules
	@$(MAKE)	    -C tools/fxload -f Makefile
	@sudo install -d /sbin
	@sudo install -d /usr/sbin
	@sudo install -m 0755 tools/fxload/fxload /sbin
	@sudo install -m 0755 tools/fxload/fxload /usr/sbin
endif

indigo-environment-install:
	install -m 0755 systemd/indigo-environment /usr/bin
	install -m 0644 systemd/indigo-environment.service /lib/systemd/system
	systemctl enable indigo-environment
	systemctl start indigo-environment

uninstall: reconfigure init
	@sudo $(MAKE)	-C indigo_libs uninstall
	@sudo $(MAKE)	-C indigo_tools uninstall
	@sudo $(MAKE)	-C indigo_drivers -f ../Makefile.drvs uninstall
ifeq ($(OS_DETECTED),Darwin)
	@sudo $(MAKE)	-C indigo_mac_drivers -f ../Makefile.drvs uninstall
endif
ifeq ($(OS_DETECTED),Linux)
	@sudo $(MAKE)	-C indigo_linux_drivers -f ../Makefile.drvs uninstall
endif
	@sudo $(MAKE)	-C indigo_server uninstall
ifeq ($(OS_DETECTED),Linux)
	sudo udevadm control --reload-rules
endif

ifeq ($(OS_DETECTED),Linux)
package: INSTALL_ROOT = $(INDIGO_ROOT)/$(INDIGO_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-$(DEBIAN_ARCH)
package: INSTALL_BIN = $(INSTALL_ROOT)/usr/bin
package: INSTALL_LIB = $(INSTALL_ROOT)/usr/lib
package: INSTALL_INCLUDE = $(INSTALL_ROOT)/usr/include
package: INSTALL_ETC = $(INSTALL_ROOT)/etc
package: INSTALL_SHARE = $(INSTALL_ROOT)/usr/share
package: INSTALL_RULES = $(INSTALL_ROOT)/lib/udev/rules.d
package: INSTALL_FIRMWARE = $(INSTALL_ROOT)/lib/firmware
package: reconfigure init all
	@$(MAKE)	-C indigo_libs install
	@$(MAKE)	-C indigo_tools install
	@$(MAKE)	-C indigo_drivers -f ../Makefile.drvs install
	@$(MAKE)	-C indigo_linux_drivers -f ../Makefile.drvs install
	@$(MAKE)	-C indigo_server install
	@$(MAKE)	-C tools/fxload -f Makefile
ifeq ($(ARCH_DETECTED),$(filter $(ARCH_DETECTED),arm arm64))
	install -d $(INSTALL_ROOT)/usr/bin
	install -m 0755 tools/rpi_ctrl.sh $(INSTALL_ROOT)/usr/bin
	install -m 0755 tools/rpi_ctrl_v2.sh $(INSTALL_ROOT)/usr/bin
	install -m 0755 tools/wifi_channel_selector.pl $(INSTALL_ROOT)/usr/bin
endif
	install -d $(INSTALL_ROOT)/usr/sbin
	install -m 0755 tools/fxload/fxload $(INSTALL_ROOT)/usr/sbin
	install -m 0755 systemd/indigo-environment $(INSTALL_ROOT)/usr/bin
	install -d $(INSTALL_ROOT)/lib/systemd/system
	install -m 0644 systemd/indigo-environment.service $(INSTALL_ROOT)/lib/systemd/system
	install -m 0644 systemd/indigo-server.service $(INSTALL_ROOT)/lib/systemd/system
	install -d $(INSTALL_ROOT)/DEBIAN
	printf "Package: $(INDIGO_PACKAGE)\n" > $(INSTALL_ROOT)/DEBIAN/control
	printf "Version: $(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Installed-Size: $(shell echo `du -s $$(INSTALL_ROOT) | cut -f1`)\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Priority: optional\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Architecture: $(DEBIAN_ARCH)\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Provides: indigo, $(INDIGO_SOLVER_PACKAGE) (= $(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD))\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Replaces: fxload,libsbigudrv2,libsbig,libqhy,indi-dsi,indigo-upb,$(INDIGO_PACKAGE_OTHER),$(INDIGO_SOLVER_PACKAGE)\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Conflicts: $(INDIGO_PACKAGE_OTHER)\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Maintainer: CloudMakers, s. r. o. <indigo@cloudmakers.eu>\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Homepage: http://www.indigo-astronomy.org\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Depends: indigo-astrometry | astrometry.net, curl, libusb-1.0-0, libgudev-1.0-0, libavahi-compat-libdnssd1\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Description: INDIGO Framework and drivers\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf " INDIGO is a system of standards and frameworks for multiplatform and distributed astronomy software development designed to scale with your needs.\n" >> $(INSTALL_ROOT)/DEBIAN/control
	cat $(INSTALL_ROOT)/DEBIAN/control
	printf "echo Remove pre-2.0-76 build if any\n" > $(INSTALL_ROOT)/DEBIAN/preinst
	printf "rm -f /usr/local/bin/indigo_*\n" >> $(INSTALL_ROOT)/DEBIAN/preinst
	printf "rm -f /usr/local/lib/indigo_*\n" >> $(INSTALL_ROOT)/DEBIAN/preinst
	printf "rm -f /usr/local/lib/libindigo*\n" >> $(INSTALL_ROOT)/DEBIAN/preinst
	printf "rm -f /usr/local/lib/pkgconfig/indigo.pc\n" >> $(INSTALL_ROOT)/DEBIAN/preinst
	printf "rm -f /usr/local/lib/libtoupcam.$(SOEXT)\n" >> $(INSTALL_ROOT)/DEBIAN/preinst
	printf "rm -f /usr/local/lib/libaltaircam.$(SOEXT)\n" >> $(INSTALL_ROOT)/DEBIAN/preinst
	printf "rm -rf /usr/local/etc/apogee\n" >> $(INSTALL_ROOT)/DEBIAN/preinst
	chmod a+x $(INSTALL_ROOT)/DEBIAN/preinst
	echo "#!/bin/bash" >$(INSTALL_ROOT)/DEBIAN/postinst
	echo >>$(INSTALL_ROOT)/DEBIAN/postinst
	echo "if [ -z \`which systemctl\` ]; then echo \"No systemctl, will not configure!\"; exit 0; fi" >>$(INSTALL_ROOT)/DEBIAN/postinst
	echo "# Configure INDIGO environment setvice" >>$(INSTALL_ROOT)/DEBIAN/postinst
	echo "systemctl enable indigo-environment" >>$(INSTALL_ROOT)/DEBIAN/postinst
	echo "systemctl start indigo-environment" >>$(INSTALL_ROOT)/DEBIAN/postinst
	echo "id -u indigo &>/dev/null || useradd indigo -G dialout,plugdev -m" >>$(INSTALL_ROOT)/DEBIAN/postinst
ifeq ($(ARCH_DETECTED),$(filter $(ARCH_DETECTED),arm arm64))
	tail -n +2 tools/rpi_ctrl_fix.sh >> $(INSTALL_ROOT)/DEBIAN/postinst
else
	echo "exit 0" >>$(INSTALL_ROOT)/DEBIAN/postinst
endif
	chmod a+x $(INSTALL_ROOT)/DEBIAN/postinst
	echo "#!/bin/bash" >$(INSTALL_ROOT)/DEBIAN/prerm
	echo >>$(INSTALL_ROOT)/DEBIAN/prerm
	echo "if [ -z \`which systemctl\` ]; then echo \"No systemctl, will not disable indigo-environment service!\"; exit 0; fi" >>$(INSTALL_ROOT)/DEBIAN/prerm
	echo "# Disable INDIGO environment setvice" >>$(INSTALL_ROOT)/DEBIAN/prerm
	echo "systemctl stop indigo-environment" >>$(INSTALL_ROOT)/DEBIAN/prerm
	echo "systemctl disable indigo-environment" >>$(INSTALL_ROOT)/DEBIAN/prerm
	echo "systemctl stop indigo-server" >>$(INSTALL_ROOT)/DEBIAN/prerm
	echo "systemctl disable indigo-server" >>$(INSTALL_ROOT)/DEBIAN/prerm
	chmod a+x $(INSTALL_ROOT)/DEBIAN/prerm

	rm -f $(INSTALL_ROOT).deb
	fakeroot dpkg --build $(INSTALL_ROOT)
#	rm -rf $(INSTALL_ROOT)
endif

# The command line plate solver alone, for users who do not need the whole framework. The main package ships the
# same /usr/bin/indigo_solver and replaces and provides this one, so installing it over the solver package takes the
# file over and dpkg drops the emptied solver package. The packages do not declare Conflicts, as apt would resolve one
# by offering to remove the main package; the solver's preinst refuses to install while the main package is installed.
ifeq ($(OS_DETECTED),Linux)
package-solver: INSTALL_ROOT = $(INDIGO_ROOT)/$(INDIGO_SOLVER_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-$(DEBIAN_ARCH)
package-solver: reconfigure init all
	rm -rf $(INSTALL_ROOT)
	install -d $(INSTALL_ROOT)/usr/bin
	install -m 0755 $(BUILD_BIN)/indigo_solver $(INSTALL_ROOT)/usr/bin
	install -d $(INSTALL_ROOT)/DEBIAN
	printf "Package: $(INDIGO_SOLVER_PACKAGE)\n" > $(INSTALL_ROOT)/DEBIAN/control
	printf "Version: $(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Installed-Size: %s\n" "$$(du -s $(INSTALL_ROOT) | cut -f1)" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Priority: optional\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Architecture: $(DEBIAN_ARCH)\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Maintainer: CloudMakers, s. r. o. <indigo@cloudmakers.eu>\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Homepage: http://www.indigo-astronomy.org\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Depends: libc6, libstdc++6, libgcc-s1, zlib1g\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf "Description: INDIGO plate solver command line tool\n" >> $(INSTALL_ROOT)/DEBIAN/control
	printf " Standalone command line version of the INDIGO plate solver, also included in the INDIGO framework package.\n" >> $(INSTALL_ROOT)/DEBIAN/control
	cat $(INSTALL_ROOT)/DEBIAN/control
	echo "#!/bin/sh" > $(INSTALL_ROOT)/DEBIAN/preinst
	echo "case \"\$$(dpkg-query -W -f='\$${db:Status-Status}' $(INDIGO_PACKAGE) 2>/dev/null)\" in" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "\"\"|not-installed|config-files) exit 0 ;;" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "esac" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo \"======================================================================\" >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo \"  $(INDIGO_SOLVER_PACKAGE) WAS NOT INSTALLED\" >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo \"  $(INDIGO_PACKAGE) is already installed and it includes indigo_solver,\" >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo \"  so $(INDIGO_SOLVER_PACKAGE) is not needed. Nothing was changed.\" >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo \"======================================================================\" >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "echo >&2" >> $(INSTALL_ROOT)/DEBIAN/preinst
	echo "exit 1" >> $(INSTALL_ROOT)/DEBIAN/preinst
	chmod a+x $(INSTALL_ROOT)/DEBIAN/preinst
	cat $(INSTALL_ROOT)/DEBIAN/preinst
	rm -f $(INSTALL_ROOT).deb
	fakeroot dpkg --build $(INSTALL_ROOT)
endif

clean: init
	@$(MAKE)	-C indigo_libs clean
	@$(MAKE)	-C indigo_tools clean
	@$(MAKE)	-C indigo_drivers -f ../Makefile.drvs clean
ifeq ($(OS_DETECTED),Darwin)
	@$(MAKE)	-C indigo_mac_drivers -f ../Makefile.drvs clean
endif
ifeq ($(OS_DETECTED),Linux)
	@$(MAKE)	-C indigo_linux_drivers -f ../Makefile.drvs clean
endif
	@$(MAKE)	-C indigo_server clean
ifeq ($(INDIGO_MAJOR),2)
	# The 2.x branch has no indigo_client so any libindigo_client.* left behind
	# from a previous 3.x build must be removed explicitly.
	rm -f $(BUILD_LIB)/libindigo_client.*
endif

clean-all: Makefile.inc
	@$(MAKE)	-C indigo_libs clean-all
	@$(MAKE)	-C indigo_tools clean-all
	@$(MAKE)	-C indigo_drivers -f ../Makefile.drvs clean-all
ifeq ($(OS_DETECTED),Darwin)
	@$(MAKE)	-C indigo_mac_drivers -f ../Makefile.drvs clean-all
endif
ifeq ($(OS_DETECTED),Linux)
	@$(MAKE)	-C indigo_linux_drivers -f ../Makefile.drvs clean-all
	rm -f $(INDIGO_ROOT)/$(INDIGO_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-$(DEBIAN_ARCH).deb
	rm -rf $(INDIGO_ROOT)/$(INDIGO_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-$(DEBIAN_ARCH)
	rm -f $(INDIGO_ROOT)/$(INDIGO_SOLVER_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-$(DEBIAN_ARCH).deb
	rm -rf $(INDIGO_ROOT)/$(INDIGO_SOLVER_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-$(DEBIAN_ARCH)
endif
	@$(MAKE)	-C indigo_server clean-all
	rm -rf $(BUILD_ROOT)
	rm -rf Makefile.inc

init: Makefile.inc indigo_version_sync
	install -d -m 0755 $(BUILD_ROOT)
	install -d -m 0755 $(BUILD_BIN)
	install -d -m 0755 $(BUILD_DRIVERS)
	install -d -m 0755 $(BUILD_LIB)
	install -d -m 0755 $(BUILD_INCLUDE)
	install -d -m 0755 $(BUILD_SHARE)/indigo

# Keep INDIGO_BUILD and INDIGO_VERSION_MAJOR_MINOR in indigo_config.h in sync with this Makefile.
.PHONY: indigo_version_sync
indigo_version_sync:
	@tmp=$$(mktemp); \
	sed -e 's|^#define INDIGO_BUILD .*|#define INDIGO_BUILD "$(INDIGO_BUILD)"|' \
	    -e 's|^#define INDIGO_VERSION_MAJOR_MINOR .*|#define INDIGO_VERSION_MAJOR_MINOR $(INDIGO_VERSION_HEX)|' \
	    indigo_libs/indigo/indigo_config.h > $$tmp; \
	if cmp -s $$tmp indigo_libs/indigo/indigo_config.h; then \
	    rm -f $$tmp; \
	else \
	    echo "syncing INDIGO_BUILD=\"$(INDIGO_BUILD)\" INDIGO_VERSION_MAJOR_MINOR=$(INDIGO_VERSION_HEX) into indigo_config.h"; \
	    mv $$tmp indigo_libs/indigo/indigo_config.h; \
	fi

Makefile.inc: Makefile
	rm -f Makefile.inc
	@printf "# File is created automatically by top level Makefile, don't edit\n\n" > Makefile.inc
	@printf "INDIGO_VERSION = $(INDIGO_VERSION)\n" >> Makefile.inc
	@printf "INDIGO_BUILD = $(INDIGO_BUILD)\n" >> Makefile.inc
	@printf "INDIGO_ROOT = $(INDIGO_ROOT)\n" >> Makefile.inc
	@printf "BUILD_ROOT = $(BUILD_ROOT)\n" >> Makefile.inc
	@printf "BUILD_BIN = $(BUILD_BIN)\n" >> Makefile.inc
	@printf "BUILD_DRIVERS = $(BUILD_DRIVERS)\n" >> Makefile.inc
	@printf "BUILD_LIB = $(BUILD_LIB)\n" >> Makefile.inc
	@printf "BUILD_INCLUDE = $(BUILD_INCLUDE)\n" >> Makefile.inc
	@printf "BUILD_SHARE = $(BUILD_SHARE)\n\n" >> Makefile.inc
	@printf "OS_DETECTED = $(OS_DETECTED)\n" >> Makefile.inc
	@printf "ARCH_DETECTED = $(ARCH_DETECTED)\n" >> Makefile.inc
	@printf "DEBIAN_ARCH = $(DEBIAN_ARCH)\n\n" >> Makefile.inc
	@printf "CC = $(CC)\n" >> Makefile.inc
	@printf "AR = $(AR)\n" >> Makefile.inc
	@printf "CFLAGS = $(CFLAGS)\n" >> Makefile.inc
	@printf "CXXFLAGS = $(CXXFLAGS)\n" >> Makefile.inc
	@printf "MFLAGS = $(MFLAGS)\n" >> Makefile.inc
	@printf "LDFLAGS = $(LDFLAGS)\n" >> Makefile.inc
	@printf "ARFLAGS = $(ARFLAGS)\n" >> Makefile.inc
	@printf "SOEXT = $(SOEXT)\n" >> Makefile.inc
	@printf "INSTALL_ROOT = $(INSTALL_ROOT)\n" >> Makefile.inc
	@printf "INSTALL_BIN = $(INSTALL_BIN)\n" >> Makefile.inc
	@printf "INSTALL_LIB = $(INSTALL_LIB)\n" >> Makefile.inc
	@printf "INSTALL_INCLUDE = $(INSTALL_INCLUDE)\n" >> Makefile.inc
	@printf "INSTALL_ETC = $(INSTALL_ETC)\n" >> Makefile.inc
	@printf "INSTALL_SHARE = $(INSTALL_SHARE)\n" >> Makefile.inc
	@printf "INSTALL_RULES = $(INSTALL_RULES)\n" >> Makefile.inc
	@printf "INSTALL_FIRMWARE = $(INSTALL_FIRMWARE)\n\n" >> Makefile.inc
	@printf "STABLE_DRIVERS = $(STABLE_DRIVERS)\n" >> Makefile.inc
	@printf "UNSTABLE_DRIVERS = $(UNSTABLE_DRIVERS)\n" >> Makefile.inc
	@printf "UNTESTED_DRIVERS = $(UNTESTED_DRIVERS)\n" >> Makefile.inc
	@printf "DEVELOPED_DRIVERS = $(DEVELOPED_DRIVERS)\n" >> Makefile.inc
	@printf "OPTIONAL_DRIVERS = $(OPTIONAL_DRIVERS)\n" >> Makefile.inc
	@printf "EXCLUDED_DRIVERS = $(EXCLUDED_DRIVERS)\n" >> Makefile.inc
	@echo --------------------------------------------------------------------- Makefile.inc
	@cat Makefile.inc
	@echo ---------------------------------------------------------------------

INDIGO_SRC_TARBALL = indigo-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD).tar.gz

.PHONY: debs-docker deb-i386 deb-amd64 deb-armhf deb-arm64 deb-i386-pkg deb-amd64-pkg deb-armhf-pkg deb-arm64-pkg

$(INDIGO_SRC_TARBALL):
	sh tools/make_source_tarball.sh $(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)

deb-i386-pkg:
	sh tools/build_debs.sh "--platform=linux/386 i386/debian:bookworm-slim" "$(INDIGO_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-i386.deb" $(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD) "$(INDIGO_SOLVER_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-i386.deb"

deb-amd64-pkg:
	sh tools/build_debs.sh "--platform=linux/amd64 amd64/debian:bookworm-slim" "$(INDIGO_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-amd64.deb" $(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD) "$(INDIGO_SOLVER_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-amd64.deb"

deb-armhf-pkg:
	sh tools/build_debs.sh "--platform=linux/arm/v7 arm32v7/debian:bookworm-slim" "$(INDIGO_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-armhf.deb" $(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD) "$(INDIGO_SOLVER_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-armhf.deb"

deb-arm64-pkg:
	sh tools/build_debs.sh "--platform=linux/arm64 arm64v8/debian:bookworm-slim" "$(INDIGO_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-arm64.deb" $(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD) "$(INDIGO_SOLVER_PACKAGE)-$(INDIGO_VERSION)-$(INDIGO_PACKAGE_BUILD)-arm64.deb"

deb-i386: $(INDIGO_SRC_TARBALL)
	$(MAKE) deb-i386-pkg
	rm -f $(INDIGO_SRC_TARBALL)

deb-amd64: $(INDIGO_SRC_TARBALL)
	$(MAKE) deb-amd64-pkg
	rm -f $(INDIGO_SRC_TARBALL)

deb-armhf: $(INDIGO_SRC_TARBALL)
	$(MAKE) deb-armhf-pkg
	rm -f $(INDIGO_SRC_TARBALL)

deb-arm64: $(INDIGO_SRC_TARBALL)
	$(MAKE) deb-arm64-pkg
	rm -f $(INDIGO_SRC_TARBALL)

debs-docker: $(INDIGO_SRC_TARBALL)
	$(MAKE) deb-i386-pkg deb-amd64-pkg deb-armhf-pkg deb-arm64-pkg
	rm -f $(INDIGO_SRC_TARBALL)

