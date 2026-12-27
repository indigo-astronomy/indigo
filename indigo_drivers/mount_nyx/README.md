# PegasusAstro NYX mount driver

## Supported devices

* PegasusAstro NYX-88 (USB VID 0x303A, PID 0x9010)
* PegasusAstro NYX-120 (USB VID 0x303A, PID 0x9012)
* PegasusAstro NYX-101 Pro (USB VID 0x303A, PID 0x9015)
* PegasusAstro NYX-101 (USB VID 0x0403, PID 0x6015, USB product name starting with NYX)

Connection over serial port or network.

Single mount and guider device is present on the first startup (no hot-plug support). Additional devices can be configured on runtime.

## Supported platforms

This driver is platform independent

## License

INDIGO Astronomy open-source license.

## Use

indigo_server indigo_mount_nyx

## Status

Under development, tested with the simulator only

## Notes

The USB serial port runs at 115200 baud, 8N1.

Use URL in form nyx://192.168.4.1 to connect to the mount over Wi-Fi. The default TCP port is 9998, the command channel firmware 1 and firmware 2 have in common. Another port can be given explicitly, for example nyx://192.168.4.1:9997.

The mount works in JNow coordinates, so the driver sets the epoch (MOUNT_EPOCH) to 0 by default.

The mount has one guide rate for both axes, 25, 50 or 100 % of the sidereal rate. Other values are rounded to one of them.

The speeds behind MOUNT_SLEW_RATE depend on the firmware:

| Item | Firmware 1 | Firmware 2 |
| --- | --- | --- |
| GUIDE | 2 x sidereal | 2 x sidereal |
| CENTERING | 8 x sidereal | 4 x sidereal |
| FIND | 64 x sidereal | 20 x sidereal |
| MAX | highest speed | goto speed |

X_MERIDIAN_LIMIT sets how many minutes past the meridian the mount tracks on the east and west side of the pier.

A mount that reports its date and time as not set gets the time of the host when it is connected.

Guide pulses are refused while the mount is parked or slewing. A pulse takes 3000 ms at most. The mount times the pulse itself. With firmware 1 the driver has to pause after every command, so while the mount device is connected a pulse may start up to about 0.4 s late, and its end may be reported up to about 0.4 s late.

A slew, park or home search is given up with an error, and the mount is told to stop, when it has not moved by half a degree within 60 s or takes longer than 15 minutes. With firmware 1 a meridian flip that waits at the home position until the user continues it is not given up, the limits start again when it goes on; an abort ends it. When the mount still slews 5 s after an abort, the abort is sent again and shown as failed.

A fault reported by firmware 2 (for example a motor driver fault or an axis limit) is shown as an error of MOUNT_EQUATORIAL_COORDINATES with its reason, until the mount reports that it is gone. A slew is shown as a slew, a fault that is still there after it is shown again. The error codes of firmware 1 are not documented, they are only written to the log.

NYX mounts are also supported by indigo_mount_lx200, which offers the Wi-Fi settings and the level sensor.

## Testing

- 2026-12-27 11:04 3.0.0.6 linux arm64 simulator 158/158 OK
- 2026-12-27 11:16 3.0.0.6 linux arm64 NYX-101 29/29 OK
