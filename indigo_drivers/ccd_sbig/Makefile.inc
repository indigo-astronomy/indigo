FIRMWARE_TARGET = $(INSTALL_FIRMWARE)/

ifeq ($(OS_DETECTED),Linux)
ifeq ($(ARCH_DETECTED),arm)
SBIG_SONAME = libsbigudrv.so.1
else ifneq ($(filter $(ARCH_DETECTED),x64 arm64),)
SBIG_SONAME = libsbig.so.4
endif

ifneq ($(SBIG_SONAME),)
# Keep the upstream binaries intact and provide their runtime names beside libsbig.so.
FIX_SDK_LIB_SO = ln -sf libsbig.so $(BUILD_LIB)/$(SBIG_SONAME)
INSTALL_SDK = install_sbig_soname
.DEFAULT_GOAL := all

# Changing the SDK selection must relink an existing build that used the static library.
indigo_ccd_sbig.o: Makefile.inc

.PHONY: install_sbig_soname uninstall_sbig_soname clean_sbig_soname
install_sbig_soname:
	ln -sf libsbig.so $(INSTALL_LIB)/$(SBIG_SONAME)

uninstall: uninstall_sbig_soname
uninstall_sbig_soname:
	rm -f $(INSTALL_LIB)/$(SBIG_SONAME)

clean: clean_sbig_soname
clean_sbig_soname:
	rm -f $(BUILD_LIB)/$(SBIG_SONAME)
endif
endif
