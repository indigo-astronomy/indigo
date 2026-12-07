# Shoestring DSUSB shutter driver

http://www.store.shoestringastronomy.com/products_fc.htm

## Supported devices
* DSUSB
* DSUSB2

This driver supports hot-plug (single device of each type).

## Supported platforms

This driver depends on 3rd party library and is supported on Linux (Intel 32/64 bit and ARM v6+) and MacOS.

## License

INDIGO Astronomy open-source license (3rd party library is closed source).

## Use

indigo_server indigo_aux_dsusb

## Comments

## Status: Stable

Tested with physical device.

## Testing

- 2026-09-21 23:41 3.0.0.16 mac arm64 DSUSB 11/11 OK
- 2026-09-27 20:48 3.0.0.17 mac arm64 fake SDK 11/11 OK
- 2026-09-30 19:16 3.0.0.17 linux arm64 DSUSB Shutter 11/11 OK
- 2026-12-07 10:42 3.0.0.17 linux x64 fake SDK 11/11 OK
