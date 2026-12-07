# Lacerta Flat Box Controller USB driver

https://en.lacerta-optics.com/LacertaFBC_Flat-box-controller-FBC-regulates-a-flatfieldbox-to#m

## Supported devices
* Lacerta FBC

Single device is present on the first startup (no hot-plug support). Additional devices can be configured on runtime.

## Supported platforms

This driver is platform independent.

## License

INDIGO Astronomy open-source license.

## Use

indigo_server indigo_aux_fbc

## Comments
Lacerta FBC should be in SerialMode to be controlled over the USB. To put the device in this
mode one should turn all knobs to 0 before powering the device.

## Status: Stable

Driver is developed and tested with:
* Lacerta FBC

## Testing

- 2026-09-27 20:49 3.0.0.9 mac arm64 simulator 10/10 OK
- 2026-10-09 14:00 3.0.0.9 linux arm64 Lacerta FBC Arduino simulator (ESP32-S3) 8/8 OK
- 2026-12-07 10:43 3.0.0.11 linux x64 simulator 13/13 OK
