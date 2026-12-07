# Geoptik flat field generator driver

https://www.geoptik.com/

## Supported devices
* Geoptik flat field generator

Single device is present on the first startup (no hot-plug support). Additional devices can be configured on runtime.

## Supported platforms

This driver is platform independent.

## License

INDIGO Astronomy open-source license.

## Use

indigo_server indigo_aux_geoptikflat

## Status: Stable

* Developed and tested with Geoptik flat field generator

## Notes:
Make sure that the ON/OFF potentiometer on the flat field generator is turned ON and is turned to its MAX position for maximum brightness.

## Testing

- 2026-09-27 20:50 3.0.0.9 mac arm64 simulator 12/12 OK
- 2026-12-07 10:45 3.0.0.10 linux x64 simulator 12/12 OK
