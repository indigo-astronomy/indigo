# SBIG CCD, Filter Wheel and Adaptive Optics driver

http://diffractionlimited.com/

## Supported devices

All SBIG CCD USB and Ethernet cameras along with connected to them filter wheels and adaptive optics.

This driver supports hot-plug (multiple devices).

## Supported platforms

This driver depends on 3rd party library and is only partly supported on Linux (Intel 32/64 bit, ARM v6+ and ARM 64 bit) and MacOS, because Diffraction Limited/SBIG cancelled the suport of the closed source libraries for these platforms.

The Linux x86_64, ARM hard-float and AArch64 libraries are INDI's SBIG 4.9.9
(`4.99-LINUX`). The 32-bit Intel library remains 4.84: INDI removed its i386
binary before updating the Intel library to 4.9.9, and the final historical
i386 binary still reports `4.84-LINUX`.

### Linux library provenance and runtime requirements

The shared libraries are unmodified artifacts from
[indilib/indi-3rdparty at 1c51c3828a2a5a340a5efa01a7b8bd25e05ad150](https://github.com/indilib/indi-3rdparty/tree/1c51c3828a2a5a340a5efa01a7b8bd25e05ad150/libsbig),
stored as `bin_externals/sbigudrv/lib/Linux/<architecture>/libsbig.so`:

| Architecture | Upstream artifact | SHA-256 | Runtime SONAME |
| --- | --- | --- | --- |
| x64 (x86_64) | `libsbig_x64.bin` | `a2dea8fddbdc395a093dab56008f4ab8e3bcb33646f1caad067c1e0bbbade26c` | `libsbig.so.4` |
| arm (ARM hard-float) | `libsbig_armhf.bin` | `2640fce484a0107f935aa8595f48a51f1231e8c0883d5493e03f88b23c9d7179` | `libsbigudrv.so.1` |
| arm64 (AArch64) | `libsbig_arm64.bin` | `798743095332139caf7abe1edb03317c23454a19e89b2e634febb5cfeb49cd32` | `libsbig.so.4` |

The driver makefile creates the corresponding SONAME symlink in the build and
installation library directories. Preserve those links when packaging manually.
The x64 library requires glibc 2.14 or newer and `libusb-1.0.so.0`; ARM requires
glibc 2.28 or newer and `libudev.so.1`; AArch64 requires glibc 2.17 or newer and
`libudev.so.1`. ARM uses the ARMv6 hard-float ABI. The AArch64 binary contains
4 KiB-aligned load segments; the page-size limitation described below still applies.

The retained x86 static archive is `Linux/x86/libsbigudrv.a`, SHA-256
`3369d1de7bb04d3c421188dda3e48681125388c709e50eda1414f11d4d92d330`.
The last INDI i386 artifact, `libsbig/libsbig32.bin` at
[29fea0e3dbd617566399d3d1858be17a0212af8b](https://github.com/indilib/indi-3rdparty/blob/29fea0e3dbd617566399d3d1858be17a0212af8b/libsbig/libsbig32.bin),
is also 4.84 and is not substituted for that archive. The i386 update to 4.9.9
remains unavailable. macOS uses its separately bundled library.

## License

INDIGO Astronomy open-source license (3rd party library is closed source).

## Use

indigo_server indigo_ccd_sbig

## Status: Stable

Driver is developed and tested with:
* SBIG ST-2000XCM
* SBIG ST-2000XM
* SBIG ST-7XE
* SBIG CFW-8A
* SBIG AO-7
* SBIG Camera Simulator (`EthSim2.exe` from https://diffractionlimited.com/downloads/sbig/WinDevKit.zip)

## NOTES
### Problem on ARM 64 bit architecture

If the driver fails to load on a 64-bit Raspberry PI with the error:

```
ELF load command address/offset not page-aligned
```

The solution is add the folowing line to /boot/firmware/config.txt
```
kernel=kernel8.img
```

### Legacy Filter wheels

Every camera has a filter wheel device, "SBIG <model> (wheel)". With `X_SBIG_WHEEL_MODEL` set to
Auto the wheel is detected when the wheel device connects, and the connection fails when no wheel
answers. CFW-8 and CFW-6A cannot be detected; select them in `X_SBIG_WHEEL_MODEL` before connecting
the wheel device (the selection is refused while the wheel is connected and is kept in the
configuration).

### AO-7

Every camera has an AO device, "SBIG <model> (AO)". AO-8 and later are detected by the SBIG library;
AO-7 cannot be detected, so the AO device accepts commands whether an AO is attached or not. Nothing
is sent when the AO device connects; use AO_RESET to centre it.

The `SBIG_ADD_WHEEL` and `SBIG_ADD_AO` switches of earlier versions no longer exist.

## Testing

- 2026-11-28 14:05 3.0.0.20 mac x64 EthSim2 10/10 OK
- 2026-11-28 15:24 3.0.0.21 mac arm64 fake SDK 138/138 OK
