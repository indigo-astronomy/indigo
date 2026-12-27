# LX200 mount driver

## Supported devices

* Meade mounts
* Avalon mounts with StarGo controller
* Losmandy Gemini mounts
* 10micron mounts
* Astro-Physics GTO mounts
* OnStep controllers (http://www.stellarjourney.com/index.php?r=site/software_telescope)
* ZWO AM5 mount (https://astronomy-imaging-camera.com/)
* Pegasus NYX-101 (https://pegasusastro.com/products/nyx-101-harmonic-gear-mount/)
* TeenAstro controllers (https://groups.io/g/TeenAstro)
* aGotino controllers (https://github.com/mappite/aGotino)
* ESP32Go controllers (https://github.com/masutokw/esp32go)
* ToupTek SH20 mount (ToupTek dialect)

Connection over serial port or network.

Single device is present on the first startup (no hot-plug support). Additional devices can be configured on runtime.

## Supported platforms

This driver is platform independent

## License

INDIGO Astronomy open-source license.

## Use

indigo_server indigo_mount_lx200

## Comments

A non-standard switch properties "Alignment mode" and "Mount type" are provided by this driver.

Astro-Physics mount can't be detected automatically, use Mount type property om nount device to select it first.

Use URL in form lx200://host:port to connect to the mount over network (default port is 4030, 9999 for NYX-101, OnStep and TeenAstro, 8080 for ToupTek SH20). The default port follows the mount type selected before connecting; with the type detected automatically it is 4030, so select the type or give the port, e.g. lx200://host:9999 for a TeenAstro. An ESP32Go serves LX200 on port 10001, so its port has to be given explicitly.

An ESP32Go has no command that stops tracking and none that releases a mount sent to its home position, so this driver offers neither a tracking switch nor a park control for it. Its home control sends the mount to the home position and its "set home" stores the position the mount stands on. Over a serial port the controller answers at 115200 baud, and it needs about twelve seconds after a reset before it replies.

The ToupTek SH20 is detected automatically as the ToupTek dialect. Over a serial port it answers at 115200 baud, and over Wi-Fi its hand controller is reached at lx200://192.168.4.1. In equatorial mode its home control has an additional "Search" item that finds the home position with the home sensors, for example after the axes were moved while the mount was off. Before the search each axis has to be within 30° of its mechanical home position; the driver refuses the search when the position the mount reports is more than 20° from home on either axis (in the southern hemisphere on the declination axis only). The search stops tracking and leaves it off.

## Status: Stable

Driver is developed and tested with:
* Meade ETX-125
* LX200GPS
* ZWO AM5
* Pegasus NYX-101
* ESP32Go
* MLAstro SAL33 (OnStep)
* Simulators

## Testing

- 2026-09-23 00:11 3.0.0.58 mac arm64 OnStepX 33/33 OK
- 2026-09-23 10:06 3.0.0.59 mac arm64 aGotino 35/35 OK
- 2026-09-23 11:17 3.0.0.60 mac arm64 OpenAstroTracker 35/35 OK
- 2026-09-23 14:18 3.0.0.63 mac arm64 ESP32Go 35/35 OK
- 2026-09-23 19:34 3.0.0.64 mac arm64 MountSim 2.3 (StarGO) 14/14 OK
- 2026-09-23 20:26 3.0.0.65 mac arm64 MountSim 2.3 (LX200Classic) 15/15 OK
- 2026-09-24 23:20 3.0.0.65 mac arm64 Pegasus NYX-101 35/35 OK
- 2026-09-24 23:26 3.0.0.65 mac arm64 Pegasus NYX-101 (WiFi) 35/35 OK
- 2026-10-01 22:47 3.0.0.69 linux x64 On-Step 35/35 OK
- 2026-10-06 23:58 3.0.0.77 linux arm64 esp32go 35/35 OK
- 2026-10-07 00:04 3.0.0.77 linux arm64 OpenAstroTracker 35/29 Failed
- 2026-10-07 00:52 3.0.0.79 linux arm64 On-Step 35/35 OK
- 2026-10-07 01:51 3.0.0.80 linux arm64 TeenAstro 35/35 OK
- 2026-10-07 02:01 3.0.0.80 linux arm64 simulator 150/150 OK
- 2026-10-07 02:19 3.0.0.80 linux arm64 aGotino 35/35 OK
- 2026-12-24 10:29 3.0.0.100 linux x64 simulator 207/207 OK
- 2026-12-27 09:17 3.0.0.102 linux arm64 NYX-101 35/35 OK
- 2026-12-27 18:47 3.0.0.103 mac arm64 simulator 217/217 OK
