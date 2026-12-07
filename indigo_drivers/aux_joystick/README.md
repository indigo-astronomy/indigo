# HID Joystick (Gaming Controller) driver

This driver is used to control mounts with a gaming controller via the Mount Agent (indigo_mount_agent).

## Supported devices

* HID Joysticks (Gaming Controllers)

This driver supports hot-plug (single device).

## Supported platforms

This driver is platform independent.
On macOS it uses DDHidLib.

## License

INDIGO Astronomy open-source license.

DDHidLib, Copyright (c) 2007 Dave Dribin
NSXReturnThrowError, Copyright (c) 2007 Jonathan 'Wolf' Rentzsch

## Use

indigo_server indigo_aux_joystick

## Status: Stable

Driver is developed and tested with:
* Logitech Dual Action
* Gembird JPG-PS4U-01

## Testing

- 2026-10-19 09:53 3.0.0.10 mac arm64 fake SDK 14/14 OK
- 2026-12-07 06:50 3.0.0.10 linux x64 fake SDK 14/14 OK
