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

On Linux and macOS, cameras exposing a physical USB device through the SDK use
USB identity for discovery and reconnects. The driver avoids serial-number
lookup connections for these cameras and resolves the current SDK index when
connecting. SDK capability queries remain unchanged and may still connect
internally on some models. Windows and SDK entries without usable USB mapping
retain serial-number identification. On Linux/macOS, an unmatched USB arrival
waits through the existing discovery retry window (about three seconds) before
serial fallback, allowing a delayed SDK USB entry to appear first. Windows keeps
immediate fallback. Discovery after the retry window has expired requires another
hot-plug event.

Logical names remain unchanged while connected or disconnected. Identical models
retain the existing first-camera name and duplicate suffix convention; USB
cameras use the bus/port topology for duplicate suffixes when available, preserving
the suffix across address changes on the same USB port. If topology is unavailable,
the suffix uses bus/address and can change on replug. Moving ports or changing
attachment order can change names. The driver does not rename a live device to
a serial number read later. Physical verification of this change is pending.

## Testing

- 2026-09-26 17:43 3.0.0.46 linux arm64 fake SDK 43/43 OK
- 2026-09-27 07:55 3.0.0.49 linux x64 fake SDK 44/44 OK
- 2026-09-30 19:06 3.0.0.49 linux arm64 Atik One 1/1 OK
- 2026-10-07 07:15 3.0.0.50 linux arm64 Atik Titan 1/1 OK
- 2026-11-23 21:07 3.0.0.51 linux arm64 ArtemisCCD VS 1/1 OK
- 2026-12-19 19:23 3.0.0.53 mac arm64 fake SDK 54/54 OK
- 2026-12-19 19:36 3.0.0.53 mac arm64 Atik Titan 1/1 OK
- 2026-12-19 19:47 3.0.0.53 mac arm64 Atik 11000 1/1 OK
- 2026-12-19 19:59 3.0.0.53 mac arm64 Atik One 1/1 OK
- 2026-12-19 20:07 3.0.0.53 mac arm64 ArtemisCCD VS 1/1 OK
- 2026-12-19 20:27 3.0.0.53 mac arm64 Atik Horizon 1/1 OK
