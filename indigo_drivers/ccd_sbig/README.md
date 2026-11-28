# SBIG CCD, Filter Wheel and Adaptive Optics driver

http://diffractionlimited.com/

## Supported devices

All SBIG CCD USB and Ethernet cameras along with connected to them filter wheels and adaptive optics.

This driver supports hot-plug (multiple devices).

## Supported platforms

This driver depends on 3rd party library and is only partly supported on Linux (Intel 32/64 bit, ARM v6+ and ARM 64 bit) and MacOS, because Diffraction Limited/SBIG cancelled the suport of the closed source libraries for these platforms.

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
