# SVBONY CCD driver

https://www.svbony.com

## Supported devices

SV-305 and newer.

This driver supports hot-plug (multiple devices).

## Supported platforms

This driver depends on 3rd party library and is supported on Linux (Intel 32/64 bit and ARM v6+) and MacOS (Intel only).

## License

INDIGO Astronomy open-source license (3rd party library is closed source).

## Use

indigo_server indigo_ccd_svb

## Status: Stable

Driver is developed and tested with:
* SV305Pro
* SV405CC

## Testing

- 2026-09-27 09:06 3.0.0.33 linux x64 fake SDK 48/48 OK
- 2026-12-28 10:43 3.0.0.36 linux arm64 fake SDK 65/65 OK
- 2026-12-30 15:34 3.0.0.37 mac arm64 SVBONY SV305PRO 1/1 OK
- 2026-12-30 16:57 3.0.0.38 mac arm64 fake SDK 67/67 OK
- 2026-12-30 17:40 3.0.0.37 linux x64 SVBONY SV405CC 1/1 OK
- 2026-12-30 17:41 3.0.0.37 linux x64 SVBONY SV405CC (hot-plug) 1/1 OK
- 2026-12-30 18:37 3.0.0.38 linux arm64 SVBONY SV305PRO 1/1 OK
