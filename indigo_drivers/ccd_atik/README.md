# Atik CCD driver

https://www.atik-cameras.com

## Supported devices
* Any Atik camera supported by vendor SDK

This driver supports hot-plug (multiple devices).

## Supported platforms

This driver depends on 3rd party library and is supported on Linux (Intel 32/64 bit and ARM v6+) and MacOS.

## License

INDIGO Astronomy open-source license (3rd party library is closed source).

## Use

indigo_server indigo_ccd_atik

## Status: Stable

Driver is developed and tested with:
* Atik Titan
* Atik 383L+
* Atik One 9
* Atik VS 6
* Atik 11000
* Atik Horizon

## Notes

Version 0x03000020 renames `ATIK_PRESETS` to `X_PRESETS` and
`ATIK_WINDOW_HEATER` to `X_WINDOW_HEATER`; update client scripts accordingly.
Standard property and custom item names are unchanged.

On Linux and macOS, Atik Infinity (USB 20e7:df3f) uses USB bus/address identity
for discovery and reconnects. Its logical device names remain unchanged across
connect/disconnect; unplugging or moving the camera may change its USB identity.
The driver avoids temporary serial-number connections during discovery and opens
the current SDK index directly when connecting. This reduces exposure to an
internal SDK startup race; physical Infinity validation is still pending.
Other models and the Windows SDK retain serial-number identification.

## Testing

- 2026-09-22 13:22 3.0.0.44 mac arm64 Atik Horizon 1/1 OK
- 2026-09-22 14:31 3.0.0.45 mac arm64 Atik 11000 1/1 OK
- 2026-09-26 17:43 3.0.0.46 linux arm64 fake SDK 43/43 OK
- 2026-09-27 07:55 3.0.0.49 linux x64 fake SDK 44/44 OK
- 2026-09-30 19:06 3.0.0.49 linux arm64 Atik One 1/1 OK
- 2026-10-06 22:19 3.0.0.50 mac arm64 Atik One 1/1 OK
- 2026-10-06 22:24 3.0.0.50 mac arm64 ArtemisCCD VS 1/1 OK
- 2026-10-06 22:27 3.0.0.50 mac arm64 Atik Titan 1/1 OK
- 2026-10-07 07:15 3.0.0.50 linux arm64 Atik Titan 1/1 OK
- 2026-11-23 21:07 3.0.0.51 linux arm64 ArtemisCCD VS 1/1 OK
- 2026-12-19 19:01 3.0.0.52 mac arm64 fake SDK 49/49 OK
