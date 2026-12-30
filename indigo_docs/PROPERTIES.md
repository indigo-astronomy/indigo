# INDIGO properties

## Introduction

INDIGO properties and items are abstraction of INDI properties and items. As far as INDIGO uses software bus instead of XML messages,
properties are first of all defined memory structures which are, if needed, mapped to XML or JSON textual representation.

## Common properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| CONNECTION | switch | no | yes | CONNECTED | yes | Item values are undefined if state is not Idle or Ok. |
|  |  |  |  | DISCONNECTED | yes | Disconnected |
| INFO | text | yes | yes | DEVICE_NAME | yes | "Device in INDIGO strictly represents device itself and not device driver. Valid DEVICE_INTERFACE values are defined in indigo_driver.h as indigo_device_interface enumeration." |
|  |  |  |  | DEVICE_DRIVER | yes | Driver name |
|  |  |  |  | DEVICE_VERSION | yes | Driver version |
|  |  |  |  | DEVICE_INTERFACE | yes | Interface |
|  |  |  |  | DEVICE_MODEL | no | Model |
|  |  |  |  | DEVICE_FIRMWARE_REVISION | no | Firmware Rev. |
|  |  |  |  | DEVICE_HARDWARE_REVISION | no | Hardware Rev. |
|  |  |  |  | DEVICE_SERIAL_NUMBER | no | Serial No. |
| SIMULATION | switch | no | no | ENABLED | yes | Enabled |
|  |  |  |  | DISABLED | yes | Disabled |
| CONFIG | switch | no | yes | LOAD | yes | Load |
|  |  |  |  | SAVE | yes | Save |
|  |  |  |  | REMOVE | yes | Remove |
| PROFILE_NAME | text | no | yes | NAME_0,... | yes | Set profile name. Hidden for all agent interfaces; regular device profiles remain available. |
| PROFILE | switch | no | yes | PROFILE_0,... | yes | Select the profile number for subsequent CONFIG operation |
| DEVICE_PORT | text | no | no | PORT | no | Either device path like "/dev/tty0" or URL like "lx200://host:port". |
| DEVICE_BAUDRATE | text | no | no | BAUDRATE | no | Serial port configuration in a string like this: 9600-8N1 |
| DEVICE_PORTS | switch | no | no | valid serial port name |  | When selected, it is copied to DEVICE_PORT property. REFRESH rescans the ports. The list is shared by all devices and is rebuilt automatically when a USB-serial port is plugged in or removed. |
| GEOGRAPHIC_COORDINATES | number | no | yes | LATITUDE | yes | Defined in mount, GPS, and dome driver base classes. |
|  |  |  |  | LONGITUDE | yes | Longitude (0° to 360° +E) |
|  |  |  |  | ELEVATION | yes | Elevation (m) |
|  |  |  |  | ACCURACY | no | GPS driver only |
| UTC_TIME | number |  | no | TIME | yes | Defined in mount, GPS, and dome driver base classes. It depends on hardware if it is undefined, read-only or read-write. |
|  |  |  |  | OFFSET | yes | UTC Offset |
| AUTHENTICATION | text | no | no | PASSWORD | yes | Hidden by default. Write-only property used for device authorization. |
|  |  |  |  | USER | yes | User name |
| ADDITIONAL_INSTANCES | number | no | no | COUNT | yes | Hidden by default. Sets the number of additional device instances to create. |

`CONFIG.LOAD` sets `CONFIG` to BUSY while the base framework applies saved requests in file order. Each available writable property must publish a new completion update after its request; BUSY keeps the restore pending, and ALERT fails it. CONFIG becomes OK only after all requests complete, or ALERT on failure, disconnection or a 120-second restore timeout. Properties no longer exposed by the device are skipped. Fully synchronous restores can complete within the initiating call; asynchronous handlers and finalizers are awaited. The direct `indigo_load_properties()` helper retains its existing dispatch-only behavior.

Properties CONNECTION through ADDITIONAL_INSTANCES are implemented by the driver base class in [indigo_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_driver.c). GEOGRAPHIC_COORDINATES and UTC_TIME are implemented in the mount, GPS, and dome driver base classes.

## MCP agent lifecycle

MCP Agent hides the inherited `CONNECTION` property. Loading `indigo_agent_mcp` activates the MCP endpoint immediately; unloading it stops admission and drains active requests before releasing the internal bus client. There is no separate connect/disconnect control. Its `CONFIG`, `PROFILE` and `ADDITIONAL_INSTANCES` controls are also hidden; the visible `INFO` property identifies the agent, and the access properties are listed under [MCP agent](#mcp-agent).

Sources: [MCP agent](../indigo_drivers/agent_mcp/indigo_agent_mcp.c), [common driver properties](../indigo_libs/indigo_driver.c).

## CCD specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| CCD_INFO | number | yes | yes | WIDTH | yes | Horizontal resolution |
|  |  |  |  | HEIGHT | yes | Vertical resolution |
|  |  |  |  | MAX_HORIZONTAL_BIN | yes | Max horizontal binning |
|  |  |  |  | MAX_VERTICAL_BIN | yes | Max vertical binning |
|  |  |  |  | PIXEL_SIZE | yes | in microns |
|  |  |  |  | PIXEL_WIDTH | yes | in microns |
|  |  |  |  | PIXEL_HEIGHT | yes | in microns |
|  |  |  |  | BITS_PER_PIXEL | yes | Bits/pixel |
| CCD_LENS | number | no | yes | APERTURE | yes | in centimeters |
|  |  |  |  | FOCAL_LENGTH | yes | in centimeters |
|  |  |  |  | PHYSICAL_LENGTH | yes | in centimeters |
| CCD_UPLOAD_MODE | switch | no | yes | CLIENT | yes | Upload to client |
|  |  |  |  | LOCAL | yes | Save on server |
|  |  |  |  | BOTH | yes | Upload and save |
|  |  |  |  | NONE | no | Hidden by default. |
| CCD_LOCAL_MODE | text | no | yes | DIR | yes | Directory |
|  |  |  |  | PREFIX | yes | XXX or XXXX is replaced by sequence or a template with %M (MD5), %o (object name), %E/%nE (exposure), %D/%xD (date), %N/%xN (session night date), %H/%xH (time), %d/%xd (UTC date), %h/%xh (UTC time), %J (UTC date and time to tens of seconds), %C (filter name), %nS (sequence), %I/%nI (next number after the highest existing file), %F (frame type), %T/%nT (target chip temperature), %t/%nt (current chip temperature), %G (gain), %O (offset), %R (resolution), %B (binning), %P (focuser position) format specifier. |
|  |  |  |  | OBJECT | yes | Object name. |
|  |  |  |  | SUBDIR | yes | Subfolder template, a folder relative to DIR where frames are saved, created when the first frame is saved; empty (default) saves into DIR. '/' separates folders; the PREFIX placeholders are expanded except %nS, %I and %M. In a folder name every character other than ASCII letters, digits, space and `-_.()[]{}+=@#$%&!~^` becomes '_', in the literal text and in inserted values (so '/' and '\\' in an inserted value become '_'): `obj:a/M,31` saves into `obj_a/M_31`, while the item keeps the value as set. An absolute path, a drive letter, a leading separator, a '.' or '..' segment or %nS, %I or %M puts the property to ALERT and the request is not applied. Not persistent: CONFIG SAVE writes it empty and a configuration load clears it. The folder and the file name of a frame are expanded at the same time. Ignored (cleared with a message) in a sandboxed build. |
| CCD_EXPOSURE | number | no | yes | EXPOSURE | yes | Start exposure |
| CCD_STREAMING | number | no | no | EXPOSURE | yes | The same as CCD_EXPOSURE, but will upload COUNT images. Use COUNT -1 for endless loop. |
|  |  |  |  | COUNT | yes | Frame count |
| CCD_STREAMING_SETTINGS | number | no | no | UPDATE_LIMIT | yes | Reduce traffic during high speed streaming. |
| CCD_FPS | number | yes | no | FPS | yes | Framerate |
| CCD_ABORT_EXPOSURE | switch | no | yes | ABORT_EXPOSURE | yes | Abort exposure |
| CCD_FRAME | number | no | no | LEFT | yes | If BITS_PER_PIXEL can't be changed, set min and max to the same value. |
|  |  |  |  | TOP | yes | Top |
|  |  |  |  | WIDTH | yes | Width |
|  |  |  |  | HEIGHT | yes | Height |
|  |  |  |  | BITS_PER_PIXEL | yes | Bits per pixel |
| CCD_BIN | number | yes | no | HORIZONTAL | yes | Read-only in the base class; individual drivers may make it writable. CCD_MODE is the preferred way to set binning. |
|  |  |  |  | VERTICAL | yes | Vertical binning |
| CCD_MODE | switch | no | yes | mode identifier | yes | CCD_MODE is the preferred way to set binning, resolution, color mode etc. |
| CCD_READ_MODE | switch | no | no | HIGH_SPEED | yes | High speed |
|  |  |  |  | LOW_NOISE | yes | Low noise |
| CCD_GAIN | number | no | no | GAIN | yes | Gain |
| CCD_EGAIN | number | yes | no | EGAIN | yes | Hidden by default. Electrons per A/D unit. |
| CCD_OFFSET | number | no | no | OFFSET | yes | Offset |
| CCD_GAMMA | number | no | no | GAMMA | yes | Gamma |
| CCD_FRAME_TYPE | switch | no | yes | LIGHT | yes | Light |
|  |  |  |  | BIAS | yes | Bias |
|  |  |  |  | DARK | yes | Dark |
|  |  |  |  | FLAT | yes | Flat |
|  |  |  |  | DARKFLAT | yes | Dark Flat |
| CCD_IMAGE_FORMAT | switch | no | yes | FITS | yes | FITS format |
|  |  |  |  | XISF | yes | XISF format |
|  |  |  |  | RAW | yes | Raw data |
|  |  |  |  | JPEG | yes | JPEG format |
|  |  |  |  | TIFF | yes | TIFF format |
|  |  |  |  | JPEG_AVI | no | JPEG for capture, AVI for streaming. Hidden by default. |
|  |  |  |  | RAW_SER | no | RAW for capture, SER for streaming. Hidden by default. |
| CCD_IMAGE_FILE | text | no | yes | FILE | yes | Filename |
| CCD_IMAGE | blob | no | yes | IMAGE | yes | Image data |
| CCD_TEMPERATURE | number |  | no | TEMPERATURE | yes | It depends on hardware if it is undefined, read-only or read-write. |
| CCD_COOLER | switch | no | no | ON | yes | On |
|  |  |  |  | OFF | yes | Off |
| CCD_COOLER_POWER | number | yes | no | POWER | yes | It depends on hardware if it is undefined, read-only or read-write. |
| CCD_FITS_HEADERS | text | yes | yes | FITS key name, ... | yes | String in form "value" or "'value'" |
| CCD_SET_FITS_HEADER | text | no | yes | KEYWORD | yes | FITS key name |
|  |  |  |  | VALUE | yes | FITS key value |
| CCD_REMOVE_FITS_HEADER | text | no | yes | KEYWORD | yes | FITS key name |
| CCD_PREVIEW | switch | no | yes | DISABLED | yes | Disabled |
|  |  |  |  | ENABLED | yes | Send JPEG preview to client. |
|  |  |  |  | ENABLED_WITH_HISTOGRAM | yes | Send JPEG preview with histogram to client. |
| CCD_PREVIEW_IMAGE | blob | no | no | IMAGE | yes | Hidden by default. |
| CCD_PREVIEW_HISTOGRAM | blob | no | no | IMAGE | yes | Hidden by default. |
| CCD_JPEG_SETTINGS | number | no | no | QUALITY | yes | JPEG conversion quality (10–100). |
|  |  |  |  | TARGET_BACKGROUND | yes | Target mean background level for auto-stretch. |
|  |  |  |  | CLIPPING_POINT | yes | Clipping point for auto-stretch. |
|  |  |  |  | REFERENCE_CHANNEL | yes | Reference channel for white balance (0=AWB, 1=R, 2=G, 3=B). |
| CCD_JPEG_STRETCH_PRESETS | switch | no | no | SLIGHT | yes | Slight |
|  |  |  |  | MODERATE | yes | Moderate |
|  |  |  |  | NORMAL | yes | Normal |
|  |  |  |  | HARD | yes | Hard |
| CCD_RBI_FLUSH_ENABLE | switch | no | no | ENABLED | yes | Hidden by default. Enable RBI (Residual Bulk Image) pre-flush. |
|  |  |  |  | DISABLED | yes | Disabled |
| CCD_RBI_FLUSH | number | no | no | EXPOSURE | yes | Hidden by default. RBI flush parameters. |
|  |  |  |  | COUNT | yes | Number of flushes |

Temperature filename macros default to zero decimal places; the optional single digit `n` specifies decimal places, capped at five. `%T`/`%nT` use the target temperature and produce `NA` when temperature or cooler is hidden, or cooling is off. `%t`/`%nt` use the current temperature even when cooling is off or unavailable, and produce `NA` when temperature is hidden.

Properties are implemented by CCD driver base class in [indigo_ccd_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_ccd_driver.c).

### DSLR extensions (in addition to CCD specific properties)

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| DSLR_PROGRAM | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_APERTURE | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera/lens |
| DSLR_SHUTTER | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_COMPRESSION | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_WHITE_BALANCE | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_ISO | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_EXPOSURE_METERING | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_FOCUS_METERING | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_FOCUS_MODE | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_CAPTURE_MODE | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_CAPTURE_DESTINATION | switch |  | no | ... | yes | Capture destination, if supported by the camera |
| DSLR_FLASH_MODE | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_EXPOSURE_COMPENSATION | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_COMPENSATION_STEP | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_PICTURE_STYLE | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_COLOR_SPACE | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_ASPECT_RATIO | switch |  | no | ... | yes | RO/RW status and items depend on the particular camera |
| DSLR_BATTERY_LEVEL | number | yes | no | VALUE | yes | Value |
| DSLR_FOCAL_LENGTH | number | yes | no | VALUE | yes | Value |
| DSLR_LOCK | switch | no | no | LOCK | yes | Lock camera UI |
|  |  |  |  | UNLOCK | yes | Off |
| DSLR_MIRROR_LOCKUP | switch | no | no | LOCK | yes | Lock camera mirror |
|  |  |  |  | UNLOCK | yes | Off |
| DSLR_AF | switch | no | no | AF | yes | Start autofocus |
| DSLR_AVOID_AF | switch | no | no | ON | yes | Avoid autofocus |
|  |  |  |  | OFF | yes | Off |
| DSLR_STREAMING_MODE | switch | no | no | LIVE_VIEW | yes | Operation used for streaming |
|  |  |  |  | BURST_MODE | yes | Burst mode |
| DSLR_ZOOM_PREVIEW | switch | no | no | ON | yes | LiveView zoom |
|  |  |  |  | OFF | yes | Off |
| DSLR_DELETE_IMAGE | switch | no | no | ON | yes | Delete image from camera memory/card |
|  |  |  |  | OFF | yes | Off |
| DSLR_SET_HOST_TIME | switch | no | no | SET | yes | Set host time |

DSLR properties are defined by the PTP CCD driver in `indigo_drivers/ccd_ptp`.

## Wheel specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| WHEEL_SLOT | number | no | yes | SLOT | yes | Slot number |
| WHEEL_SLOT_NAME | text | no | yes | SLOT_NAME_1, ... | yes |  |
| WHEEL_SLOT_OFFSET | number | no | yes | SLOT_OFFSET_1, ... | yes | Value is number of focuser steps |

Properties are implemented by wheel driver base class in [indigo_wheel_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_wheel_driver.c).

## Focuser specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| FOCUSER_SPEED | number | no | no | SPEED | yes | Speed |
| FOCUSER_REVERSE_MOTION | switch | no | no | DISABLED | yes | Disabled |
|  |  |  |  | ENABLED | yes | Enabled |
| FOCUSER_DIRECTION | switch | no | yes | MOVE_INWARD | yes | Move inward |
|  |  |  |  | MOVE_OUTWARD | yes | Move outward |
| FOCUSER_STEPS | number | no | yes | STEPS | yes | Relative move (steps) |
| FOCUSER_ON_POSITION_SET | switch | no | no | GOTO | yes | Goto to position |
|  |  |  |  | SYNC | yes | Sync to position |
| FOCUSER_POSITION | number |  | no | POSITION | yes | It depends on hardware if it is undefined, read-only or read-write. |
| FOCUSER_ABORT_MOTION | switch | no | yes | ABORT_MOTION | yes | Abort motion |
| FOCUSER_TEMPERATURE | number | yes | no | TEMPERATURE | yes | Temperature (°C) |
| FOCUSER_BACKLASH | number | no | no | BACKLASH | yes | Mechanical backlash compensation |
| FOCUSER_COMPENSATION | number | no | no | COMPENSATION | yes | Temperature compensation (if FOCUSER_MODE.AUTOMATIC is set). |
|  |  |  |  | THRESHOLD | no | Compensation threshold |
|  |  |  |  | PERIOD | no | Compensation period |
| FOCUSER_MODE | switch | no | no | MANUAL | yes | Manual mode |
|  |  |  |  | AUTOMATIC | yes | Temperature compensated mode |
| FOCUSER_LIMITS | number | no | no | MIN_POSITION | yes | Minimum (steps) |
|  |  |  |  | MAX_POSITION | yes | Maximum (steps) |

Properties are implemented by focuser driver base class in [indigo_focuser_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_focuser_driver.c).

## Mount specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| MOUNT_INFO | text | yes | yes | VENDOR | yes | Vendor |
|  |  |  |  | MODEL | yes | Model |
|  |  |  |  | FIRMWARE_VERSION | yes | Firmware |
| MOUNT_LST_TIME | number | yes | yes | TIME | yes | LST Time |
| MOUNT_SET_HOST_TIME | switch | no | no | SET | yes | Hidden by default. |
| MOUNT_PARK | switch | no | no | PARKED | yes | Mount parked |
|  |  |  |  | UNPARKED | yes | Mount unparked |
| MOUNT_PARK_SET | switch | no | no | CURRENT | yes | Hidden by default. |
|  |  |  |  | DEFAULT | yes | Set default position |
| MOUNT_PARK_POSITION | number | no | no | HA | yes | Hidden by default. |
|  |  |  |  | DEC | yes | Declination (-90 to 90°) |
| MOUNT_HOME | switch | no | no | HOME | yes | Hidden by default. |
|  |  |  |  | AWAY | no | Hidden by default. |
|  |  |  |  | SEARCH | no | Hidden by default. |
| MOUNT_HOME_SET | switch | no | no | CURRENT | yes | Hidden by default. |
|  |  |  |  | DEFAULT | yes | Set default position |
| MOUNT_HOME_POSITION | number | no | no | HA | yes | Hidden by default. |
|  |  |  |  | DEC | yes | Declination (-90 to 90°) |
| MOUNT_ON_COORDINATES_SET | switch | no | yes | TRACK | yes | Slew to target and track. A change is refused (ALERT, previous mode kept) while MOUNT_EQUATORIAL_COORDINATES is BUSY. |
|  |  |  |  | SYNC | yes | Sync to target |
|  |  |  |  | SLEW | no | Slew to target and stop |
| MOUNT_SLEW_RATE | switch | no | no | GUIDE | no | Guide rate |
|  |  |  |  | CENTERING | no | Centering rate |
|  |  |  |  | FIND | no | Find rate |
|  |  |  |  | MAX | no | Max rate |
| MOUNT_MOTION_DEC | switch | no | yes | NORTH | yes | North |
|  |  |  |  | SOUTH | yes | South |
| MOUNT_MOTION_RA | switch | no | yes | WEST | yes | West |
|  |  |  |  | EAST | yes | East |
| MOUNT_TRACK_RATE | switch | no | no | SIDEREAL | no | Sidereal rate |
|  |  |  |  | SOLAR | no | Solar rate |
|  |  |  |  | LUNAR | no | Lunar rate |
|  |  |  |  | KING | no | Hidden by default. |
| MOUNT_TRACK_RATE_OFFSET | number | no | no | RA | yes | Hidden by default. Offset of the RA coordinate rate in "/s on top of MOUNT_TRACK_RATE (not scaled by cos DEC, positive increases RA); not saved by CONFIG. |
|  |  |  |  | DEC | no | DEC offset in "/s, positive north; count = 1 when the mount has no DEC offset. |
| MOUNT_TRACKING | switch | no | no | ON | yes | Tracking |
|  |  |  |  | OFF | yes | Stopped |
| MOUNT_GUIDE_RATE | number | no | no | RA | yes | Guiding rate (% of sidereal) |
|  |  |  |  | DEC | yes | DEC Guiding rate (% of sidereal) |
| MOUNT_EQUATORIAL_COORDINATES | number | no | yes | RA | yes | Right ascension (0 to 24 hrs) |
|  |  |  |  | DEC | yes | Declination (-90 to 90°) |
| MOUNT_HORIZONTAL_COORDINATES | number | yes | no | AZ | yes | Azimuth (0 to 360°) |
|  |  |  |  | ALT | yes | Altitude (0 to 90°) |
| MOUNT_ABORT_MOTION | switch | no | yes | ABORT_MOTION | yes | Abort motion |
| MOUNT_ALIGNMENT_MODE | switch | no | no | SINGLE_POINT | yes | Hidden by default. |
|  |  |  |  | NEAREST_POINT | yes | Nearest point |
|  |  |  |  | MULTI_POINT | yes | Multi point |
|  |  |  |  | CONTROLLER | yes | Mount controller |
| MOUNT_RAW_COORDINATES | number | yes | no | RA | yes | Hidden by default. |
|  |  |  |  | DEC | yes | Raw declination (-90 to 90°) |
| MOUNT_ALIGNMENT_SELECT_POINTS | switch | no | no | point id | yes | Hidden by default. |
| MOUNT_ALIGNMENT_DELETE_POINTS | switch | no | no | point id | yes | Hidden by default. |
| MOUNT_ALIGNMENT_RESET | switch | no | no | RESET | yes | Hidden by default. |
| MOUNT_EPOCH | number | no | yes | EPOCH | yes | Valid values are 0, 1900, 1950, 2000 and 2050 |
| MOUNT_SIDE_OF_PIER | switch | yes | no | EAST | yes | Hidden by default. Side of the pier the OTA is on (ASCOM/INDI convention): OTA east of the pier, pointing west (normal pointing state for HA >= 0). |
|  |  |  |  | WEST | yes | West: OTA west of the pier, pointing east. |
| MOUNT_PEC | switch | no | no | ENABLED | yes | Hidden by default. |
|  |  |  |  | DISABLED | yes | Disabled |
| MOUNT_PEC_TRAINING | switch | no | no | STARTED | yes | Hidden by default. |
|  |  |  |  | STOPPED | yes | Stopped |
| MOUNT_STATE | light | yes | no | SLEW | yes | Hidden by default. |
|  |  |  |  | PARK | yes | Park |
|  |  |  |  | HOME | yes | Home |
|  |  |  |  | TRACK | yes | Tracking |

Properties are implemented by mount driver base class in [indigo_mount_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_mount_driver.c).

## Guider specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| GUIDER_GUIDE_DEC | number | no | yes | NORTH | yes | Guide north |
|  |  |  |  | SOUTH | yes | Guide south |
| GUIDER_GUIDE_RA | number | no | yes | EAST | yes | Guide east |
|  |  |  |  | WEST | yes | Guide west |
| GUIDER_RATE | number | no | no | RATE | yes | Hidden by default. % of sidereal rate (RA or both) |
|  |  |  |  | DEC_RATE | no | Hidden by default. % of sidereal rate (DEC) |

Properties are implemented by guider driver base class in [indigo_guider_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_guider_driver.c).

## AO specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| AO_GUIDE_DEC | number | no | no | NORTH | yes | Guide north. Required on an AO that moves relative to the current position; an absolute-deflection AO publishes AO_ABS_GUIDE_DEC instead |
|  |  |  |  | SOUTH | yes | Guide south |
| AO_GUIDE_RA | number | no | no | EAST | yes | Guide east. Required on an AO that moves relative to the current position; an absolute-deflection AO publishes AO_ABS_GUIDE_RA instead |
|  |  |  |  | WEST | yes | Guide west |
| AO_ABS_GUIDE_DEC | number | no | no | NORTH | yes | Absolute deflection north, replaces AO_GUIDE_DEC on AO devices that set an absolute deflection |
|  |  |  |  | SOUTH | yes | Absolute deflection south |
| AO_ABS_GUIDE_RA | number | no | no | EAST | yes | Absolute deflection east, replaces AO_GUIDE_RA on AO devices that set an absolute deflection |
|  |  |  |  | WEST | yes | Absolute deflection west |
| AO_RESET | switch | no | yes | CENTER | yes | Center |
|  |  |  |  | UNJAM | yes | Unjam |

`AO_GUIDE_DEC`, `AO_GUIDE_RA` and `AO_RESET` are implemented by AO driver base class in [indigo_ao_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_ao_driver.c). `AO_GUIDE_DEC` and `AO_GUIDE_RA` request a correction relative to the current position. `AO_ABS_GUIDE_DEC` and `AO_ABS_GUIDE_RA` are standard names without a base class implementation; a driver whose AO sets an absolute deflection defines them itself and hides `AO_GUIDE_DEC` and `AO_GUIDE_RA`. The item value is the deflection of that axis from the center, and an all-zero request centers the axis.

## GPS specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| GEOGRAPHIC_COORDINATES | number | yes | yes | LATITUDE | yes | Latitude (-S / +N) |
|  |  |  |  | LONGITUDE | yes | Longitude (-W / +E) |
|  |  |  |  | ELEVATION | yes | Elevation (m) |
|  |  |  |  | ACCURACY | yes | GPS-specific item (position accuracy in metres). |
| UTC_TIME | text | yes | no | TIME | yes | Hidden by default. |
|  |  |  |  | OFFSET | yes | UTC Offset |
| GPS_STATUS | light | yes | yes | NO_FIX | yes | GPS fix status |
|  |  |  |  | 2D_FIX | yes | 2D Fix |
|  |  |  |  | 3D_FIX | yes | 3D Fix |
| GPS_ADVANCED | switch | no | no | ENABLED | yes | Hidden by default. Enable advanced status report. |
|  |  |  |  | DISABLED | yes | Disable |
| GPS_ADVANCED_STATUS | number | yes | no | SVS_IN_USE | yes | Hidden by default. Advanced status report. |
|  |  |  |  | SVS_IN_VIEW | yes | SVs in view |
|  |  |  |  | PDOP | yes | Position DOP |
|  |  |  |  | HDOP | yes | Horizontal DOP |
|  |  |  |  | VDOP | yes | Vertical DOP |

Properties are implemented by GPS driver base class in [indigo_gps_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_gps_driver.c).

## Dome specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| DOME_SPEED | number | no | no | SPEED | yes | Speed |
| DOME_DIRECTION | switch | no | no | MOVE_CLOCKWISE | yes | Move clockwise |
|  |  |  |  | MOVE_COUNTERCLOCKWISE | yes | Move counterclockwise |
| DOME_ON_COORDINATES_SET | switch | no | no | GOTO | yes | Go to position |
|  |  |  |  | SYNC | no | Hidden by default. |
| DOME_STEPS | number | no | no | STEPS | yes | Relative move (steps/ms) |
| DOME_HORIZONTAL_COORDINATES | number | no | no | AZ | yes | Azimuth (0 to 360°) |
|  |  |  |  | ALT | no | Hidden by default. |
| DOME_SLAVING_PARAMETERS | number | no | no | MOVE_THRESHOLD | yes | Hidden by default. |
| DOME_ABORT_MOTION | switch | no | no | ABORT_MOTION | yes | Abort motion |
| DOME_SHUTTER | switch | no | no | CLOSED | yes | Shutter closed |
|  |  |  |  | OPENED | yes | Shutter opened |
| DOME_FLAP | switch | no | no | CLOSED | yes | Hidden by default. |
|  |  |  |  | OPENED | yes | Flap opened |
| DOME_PARK | switch | no | no | PARKED | yes | Dome parked |
|  |  |  |  | UNPARKED | yes | Dome unparked |
| DOME_PARK_POSITION | number | no | no | AZ | yes | Hidden by default. |
|  |  |  |  | ALT | no | Hidden by default. |
| DOME_HOME | switch | no | no | HOME | yes | Hidden by default. |
| DOME_DIMENSION | number | no | no | RADIUS | yes | Dome radius (m) |
|  |  |  |  | SHUTTER_WIDTH | yes | Dome shutter width (m) |
|  |  |  |  | MOUNT_PIVOT_OFFSET_NS | yes | Mount Pivot Offset N/S (m, +N/-S) |
|  |  |  |  | MOUNT_PIVOT_OFFSET_EW | yes | Mount Pivot Offset E/W (m, +E/-W) |
|  |  |  |  | MOUNT_PIVOT_VERTICAL_OFFSET | yes | Mount Pivot Vertical Offset (m) |
|  |  |  |  | MOUNT_PIVOT_OTA_OFFSET | yes | Optical axis offset from the RA axis (m) |
| GEOGRAPHIC_COORDINATES | number | no | no | LATITUDE | yes | Latitude (-90 to +90° +N) |
|  |  |  |  | LONGITUDE | yes | Longitude (0 to 360° +E) |
|  |  |  |  | ELEVATION | yes | Elevation (m) |
| UTC_TIME | text | no | no | TIME | yes | Hidden by default. |
|  |  |  |  | OFFSET | yes | UTC Offset |
| DOME_SET_HOST_TIME | switch | no | no | SET | yes | Hidden by default. |
| DOME_STATE | light | yes | no | SLEW | yes | Hidden by default. |
|  |  |  |  | PARK | yes | Park |
|  |  |  |  | OPEN | yes | Open |

Properties are implemented by dome driver base class in [indigo_dome_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_dome_driver.c)

## Rotator specific properties

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| ROTATOR_STEPS_PER_REVOLUTION | number | no | no | STEPS_PER_REVOLUTION | yes | Hidden by default. |
| ROTATOR_DIRECTION | switch | no | no | NORMAL | yes | Hidden by default. |
|  |  |  |  | REVERSED | yes | Reversed |
| ROTATOR_ON_POSITION_SET | switch | no | no | GOTO | yes | Goto to position |
|  |  |  |  | SYNC | yes | Sync to position |
| ROTATOR_POSITION | number | no | yes | POSITION | yes | Absolute position [°] |
| ROTATOR_RELATIVE_MOVE | number | no | no | RELATIVE_MOVE | yes | Hidden by default. |
| ROTATOR_ABORT_MOTION | switch | no | yes | ABORT_MOTION | yes | Abort motion |
| ROTATOR_BACKLASH | number | no | no | BACKLASH | yes | Hidden by default. |
| ROTATOR_LIMITS | number | no | no | MIN_POSITION | yes | Hidden by default. |
|  |  |  |  | MAX_POSITION | yes | Maximum position [°] |
| ROTATOR_RAW_POSITION | number | yes | no | RAW_POSITION | yes | Hidden by default. |
| ROTATOR_POSITION_OFFSET | number | no | no | POSITION_OFFSET | yes | Hidden by default. |

Properties are implemented by rotator driver base class in [indigo_rotator_driver.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_rotator_driver.c)

## Auxiliary properties

To be used by auxiliary devices like powerboxes, weather stations, etc.

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| AUX_POWER_OUTLET | switch | no | no | OUTLET_1 | yes | Enable power outlets |
|  |  |  |  | OUTLET_2 | no | Outlet #2 |
|  |  |  |  | OUTLET_3 | no | Outlet #3 |
|  |  |  |  | OUTLET_4 | no | Outlet #4 |
| AUX_POWER_OUTLET_STATE | light | yes | no | OUTLET_1 | yes | Power outlets state (IDLE = unused, OK = used, ALERT = over-current etc.) |
|  |  |  |  | OUTLET_2 | no | Outlet #2 state |
|  |  |  |  | OUTLET_3 | no | Outlet #3 state |
|  |  |  |  | OUTLET_4 | no | Outlet #4 state |
| AUX_POWER_OUTLET_CURRENT | number | yes | no | OUTLET_1 | yes | Power outlets current |
|  |  |  |  | OUTLET_2 | no | Outlet #2 current [A] |
|  |  |  |  | OUTLET_3 | no | Outlet #3 current [A] |
|  |  |  |  | OUTLET_4 | no | Outlet #4 current [A] |
| AUX_POWER_OUTLET_VOLTAGE | number | yes | no | OUTLET_1 | yes | Power outlets voltage |
|  |  |  |  | OUTLET_2 | no | Outlet #2 voltage [V] |
|  |  |  |  | OUTLET_3 | no | Outlet #3 voltage [V] |
|  |  |  |  | OUTLET_4 | no | Outlet #4 voltage [V] |
| AUX_HEATER_OUTLET | number | no | no | OUTLET_1 | yes | Set heater outlets power |
|  |  |  |  | OUTLET_2 | no | Heater #2 [%] |
|  |  |  |  | OUTLET_3 | no | Heater #3 [%] |
|  |  |  |  | OUTLET_4 | no | Heater #4 [%] |
| AUX_HEATER_OUTLET_STATE | light | yes | no | OUTLET_1 | yes | Heater outlets state (IDLE = unused, OK = used, ALERT = over-current etc.) |
|  |  |  |  | OUTLET_2 | no | Heater #2 state |
|  |  |  |  | OUTLET_3 | no | Heater #3 state |
|  |  |  |  | OUTLET_4 | no | Heater #4 state |
| AUX_HEATER_OUTLET_CURRENT | number | yes | no | OUTLET_1 | yes | Heater outlets current |
|  |  |  |  | OUTLET_2 | no | Heater #2 current [A] |
|  |  |  |  | OUTLET_3 | no | Heater #3 current [A] |
|  |  |  |  | OUTLET_4 | no | Heater #4 current [A] |
| AUX_USB_PORT | switch | no | no | PORT_1 | yes | Enable USB ports on smart hub |
|  |  |  |  | PORT_2 | no | Port #2 |
|  |  |  |  | PORT_3 | no | Port #3 |
|  |  |  |  | PORT_4 | no | Port #4 |
|  |  |  |  | PORT_5 | no | Port #5 |
|  |  |  |  | PORT_6 | no | Port #6 |
|  |  |  |  | PORT_7 | no | Port #7 |
|  |  |  |  | PORT_8 | no | Port #8 |
| AUX_USB_PORT_STATE | light | yes | no | PORT_1 | yes | USB port state (IDLE = unused or disabled, OK = used, BUSY = transient state, ALERT = over-current etc.) |
|  |  |  |  | PORT_2 | no | Port #2 state |
|  |  |  |  | PORT_3 | no | Port #3 state |
|  |  |  |  | PORT_4 | no | Port #4 state |
|  |  |  |  | PORT_5 | no | Port #5 state |
|  |  |  |  | PORT_6 | no | Port #6 state |
|  |  |  |  | PORT_7 | no | Port #7 state |
|  |  |  |  | PORT_8 | no | Port #8 state |
| AUX_DEW_CONTROL | switch | no | no | MANUAL | yes | Use AUX_HEATER_OUTLET values |
|  |  |  |  | AUTOMATIC | yes | Set power automatically |
| AUX_WEATHER | number | yes | no | TEMPERATURE | no | Temperature [C] |
|  |  |  |  | HUMIDITY | no | Humidity [%] |
|  |  |  |  | DEWPOINT | no | Dewpoint [C] |
|  |  |  |  | WIND_SPEED | no | Wind speed [raw] |
|  |  |  |  | WIND_DIRECTION | no | Wind direction |
|  |  |  |  | ATMOSPHERIC_PRESSURE | no | Pressure [hPa] |
|  |  |  |  | RAIN | no | Dampness [raw] |
|  |  |  |  | SKY_BRIGHTNESS | no | Sky brightness [m/arcsec²] |
|  |  |  |  | SKY_TEMPERATURE | no | Sky temperature [°C] |
|  |  |  |  | SKY_BORTLE_CLASS | no | Sky Bortle class |
|  |  |  |  | SEEING | no | Seeing (FWHM) [arcsec] |
| AUX_HUMIDITY | light | yes | no | HUMID | yes | Humidity condition, the item of the current level is OK, the others IDLE |
|  |  |  |  | NORMAL | yes | Normal humidity |
|  |  |  |  | DRY | yes | Dry air |
| AUX_WIND | light | yes | no | STRONG | yes | Wind condition, the item of the current level is OK, the others IDLE |
|  |  |  |  | MODERATE | yes | Moderate wind |
|  |  |  |  | CALM | yes | Calm |
| AUX_RAIN | light | yes | no | RAINING | yes | Rain condition, the item of the current level is OK, the others IDLE |
|  |  |  |  | WET | yes | Wet |
|  |  |  |  | DRY | yes | Dry |
| AUX_CLOUD | light | yes | no | PHOTOMETRIC | yes | Cloud condition, the item of the current level is OK, the others IDLE; photometric sky |
|  |  |  |  | CLEAR | yes | Clear sky |
|  |  |  |  | CLOUDY | yes | Cloudy (cirrus) |
|  |  |  |  | OVERCAST | yes | Overcast |
| AUX_SKY | light | yes | no | DARK | yes | Sky darkness condition, the item of the current level is OK, the others IDLE |
|  |  |  |  | LIGHT | yes | Light sky |
|  |  |  |  | VERY_LIGHT | yes | Very light sky |
| AUX_HUMIDITY_THRESHOLDS | number | no | no | HUMID | yes | Humid level threshold, in the device's units |
|  |  |  |  | NORMAL | yes | Normal level threshold |
| AUX_WIND_THRESHOLDS | number | no | no | STRONG | yes | Strong wind threshold, in the device's units |
|  |  |  |  | MODERATE | yes | Moderate wind threshold |
| AUX_RAIN_THRESHOLDS | number | no | no | RAINING | yes | Raining threshold, in the device's units |
|  |  |  |  | WET | yes | Wet threshold |
| AUX_CLOUD_THRESHOLDS | number | no | no | PHOTOMETRIC | yes | Photometric sky threshold, in the device's units |
|  |  |  |  | CLEAR | yes | Clear sky threshold |
|  |  |  |  | CLOUDY | yes | Cloudy (cirrus) threshold |
| AUX_SKY_THRESHOLDS | number | no | no | DARK | yes | Dark sky threshold, in the device's units |
|  |  |  |  | LIGHT | yes | Light sky threshold |
| AUX_WEATHER_SAFETY | light | yes | no | SAFE | yes | Weather safety verdict (IDLE = no condition has a sensor, OK = safe, ALERT = unsafe) |
|  |  |  |  | CLOUDS | yes | Cloud condition (IDLE = no sensor, OK = below the OVERCAST level, ALERT = OVERCAST or no valid reading) |
|  |  |  |  | RAIN | yes | Rain condition (IDLE = no sensor, OK = below the RAINING level, ALERT = RAINING or no valid reading) |
|  |  |  |  | WIND | yes | Wind condition (IDLE = no sensor, OK = below the STRONG level, ALERT = STRONG or no valid reading) |
|  |  |  |  | HUMIDITY | yes | Humidity condition (IDLE = no sensor, OK = below the HUMID level, ALERT = HUMID or no valid reading) |
| AUX_INFO | number | yes | no | ... | no | Any number of any number items |
| AUX_CONTROL | switch | no | no | ... | no | Any number of any switch items |
| AUX_LIGHT_SWITCH | switch | no | no | ON | yes | Flatbox light on |
|  |  |  |  | OFF | yes | Turn light off |
| AUX_LIGHT_INTENSITY | number | no | no | LIGHT_INTENSITY | yes | Flatbox light intensity |

The aux base class defines the weather condition properties `AUX_HUMIDITY`, `AUX_WIND`, `AUX_RAIN`, `AUX_CLOUD` and `AUX_SKY`, their threshold properties `AUX_HUMIDITY_THRESHOLDS`, `AUX_WIND_THRESHOLDS`, `AUX_RAIN_THRESHOLDS`, `AUX_CLOUD_THRESHOLDS` and `AUX_SKY_THRESHOLDS`, and `AUX_WEATHER_SAFETY`, all hidden by default; a weather driver unhides those it supports and sets the threshold labels, ranges, defaults and units (generated drivers declare them as `inherited`). The thresholds are defined while the device is attached, changed by the base class and saved by CONFIG; the condition properties and `AUX_WEATHER_SAFETY` are defined only while the device is connected. A condition property is a read-only light vector: the item of the current level is OK and all other items are IDLE, e.g. `AUX_RAIN` while raining has `RAINING` OK, `WET` and `DRY` IDLE. Its property state reports the sensor: OK while the sensor operates normally, ALERT when it gives no valid reading and IDLE when the unit has no such sensor; in both latter cases all items are IDLE. Drivers set the lights and state with `indigo_aux_set_condition()`. `AUX_CLOUD` lists its levels best first: `PHOTOMETRIC`, `CLEAR`, `CLOUDY` (cirrus) and `OVERCAST`; its thresholds `PHOTOMETRIC`, `CLEAR` and `CLOUDY` are in that order, a lower sky temperature being a better level (base class defaults -25, -15 and 0 °C; drivers set their own). The base class enforces the order `PHOTOMETRIC` < `CLEAR` < `CLOUDY` (equal values are refused): a change whose resulting values break it is refused, the property goes to ALERT with the message `Cloud thresholds must be PHOTOMETRIC < CLEAR < CLOUDY` and keeps its values. A change without the `PHOTOMETRIC` item, such as a configuration saved before the level existed, is applied with `PHOTOMETRIC` moved 1 below `CLEAR` (not under its minimum) when its current value would break the order, so saved `CLEAR` and `CLOUDY` values take effect whenever `CLEAR` is below `CLOUDY`. Drivers that handle `AUX_CLOUD_THRESHOLDS` themselves admit the change with `indigo_aux_admit_cloud_thresholds_change()` first. The other threshold properties are not checked.

`AUX_WEATHER_SAFETY` tells clients whether the weather allows observing. Like `AUX_WEATHER`, it is defined only while the device is connected, and a weather device defines all five items. Each condition is judged by the worst level of the device's classification (the light of that item is OK) and its threshold property: clouds by `OVERCAST` of `AUX_CLOUD` / `AUX_CLOUD_THRESHOLDS`, rain by `RAINING` of `AUX_RAIN` / `AUX_RAIN_THRESHOLDS`, wind by `STRONG` of `AUX_WIND` / `AUX_WIND_THRESHOLDS` and humidity by `HUMID` of `AUX_HUMIDITY` / `AUX_HUMIDITY_THRESHOLDS`, with thresholds in the device's own units. A condition item is IDLE when the device or the unit has no such sensor, OK while the reading is below its unsafe level and ALERT when the reading reaches it or a fitted sensor gives no valid reading. `SAFE` is ALERT as soon as any condition is ALERT, OK when every fitted condition is OK, and IDLE when no condition has a sensor. A condition is switched off by moving its unsafe threshold out of the sensor's reach. The property state keeps its usual meaning: OK while the readings are valid, ALERT when a fitted sensor gives no valid reading. An update carries the reason when the `SAFE` verdict changes and, while it is unsafe, whenever the set of unsafe or unreadable conditions changes, e.g. `Unsafe: wind 12.4 m/s above 10.0 m/s`, `Unsafe: rain sensor gives no valid reading` or `Safe: all conditions within limits`; other updates carry no message. A driver whose raw reading means nothing to the user sets `omit_values` of that condition, and its reason then names the condition only, e.g. `Unsafe: rain`. Drivers set the lights with `indigo_aux_evaluate_weather_safety()` before the property is defined and publish later changes with `indigo_aux_update_weather_safety()` from `indigo_libs/indigo/indigo_aux_driver.h`, so every driver applies the same rule.

Auxiliary property names are defined in `indigo_libs/indigo/indigo_names.h`; auxiliary devices use the common attach/change/enumerate hooks from `indigo_libs/indigo_aux_driver.c`, which also defines the weather condition, threshold and safety properties (`indigo_libs/indigo/indigo_aux_driver.h`).

## Agent filter properties

All agents inherit a set of device-selector and relation properties from the agent filter base class. Each agent enables only the device-list properties relevant to its function; the rest remain hidden.

A controlled-device selector remains BUSY through connection, CONFIG.LOAD (when available), and enumeration of the resulting properties. The filter waits for a new CONFIG completion update, not a cached definition. It stages the cloned properties until the base enumerator's final CONNECTION definition, makes the complete cache available, and then publishes the ready selection as OK. This lets each agent apply its own policy to the initialized device, including adopting or overriding its restored site coordinates. Selecting NONE cancels preparation; connection/configuration failure or a 130-second preparation timeout clears the selection and reports ALERT. Related-device and related-agent selectors retain their existing behavior.

| Property name | Type | RO | Required | Item name | Required | Comments |
| ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| FILTER_CCD_LIST | switch | no | no | device name | yes | Hidden by default. Select camera. |
| FILTER_WHEEL_LIST | switch | no | no | device name | yes | Hidden by default. Select filter wheel. |
| FILTER_FOCUSER_LIST | switch | no | no | device name | yes | Hidden by default. Select focuser. |
| FILTER_ROTATOR_LIST | switch | no | no | device name | yes | Hidden by default. Select rotator. |
| FILTER_MOUNT_LIST | switch | no | no | device name | yes | Hidden by default. Select mount. |
| FILTER_GUIDER_LIST | switch | no | no | device name | yes | Hidden by default. Select guider. |
| FILTER_DOME_LIST | switch | no | no | device name | yes | Hidden by default. Select dome. |
| FILTER_GPS_LIST | switch | no | no | device name | yes | Hidden by default. Select GPS. |
| FILTER_JOYSTICK_LIST | switch | no | no | device name | yes | Hidden by default. Select joystick. |
| FILTER_AUX_1_LIST | switch | no | no | device name | yes | Hidden by default. Select AUX #1 device. |
| FILTER_AUX_2_LIST | switch | no | no | device name | yes | Hidden by default. Select AUX #2 device. |
| FILTER_AUX_3_LIST | switch | no | no | device name | yes | Hidden by default. Select AUX #3 device. |
| FILTER_AUX_4_LIST | switch | no | no | device name | yes | Hidden by default. Select AUX #4 device. |
| FILTER_AO_LIST | switch | no | no | device name | yes | Hidden by default. Select adaptive optics device. |
| FILTER_RELATED_CCD_LIST | switch | no | no | device name | yes | Hidden by default. Select related camera. |
| FILTER_RELATED_WHEEL_LIST | switch | no | no | device name | yes | Hidden by default. Select related filter wheel. |
| FILTER_RELATED_FOCUSER_LIST | switch | no | no | device name | yes | Hidden by default. Select related focuser. |
| FILTER_RELATED_ROTATOR_LIST | switch | no | no | device name | yes | Hidden by default. Select related rotator. |
| FILTER_RELATED_MOUNT_LIST | switch | no | no | device name | yes | Hidden by default. Select related mount. |
| FILTER_RELATED_GUIDER_LIST | switch | no | no | device name | yes | Hidden by default. Select related guider. |
| FILTER_RELATED_DOME_LIST | switch | no | no | device name | yes | Hidden by default. Select related dome. |
| FILTER_RELATED_GPS_LIST | switch | no | no | device name | yes | Hidden by default. Select related GPS. |
| FILTER_RELATED_JOYSTICK_LIST | switch | no | no | device name | yes | Hidden by default. Select related joystick. |
| FILTER_RELATED_AUX_1_LIST | switch | no | no | device name | yes | Hidden by default. Select related AUX #1 device. |
| FILTER_RELATED_AUX_2_LIST | switch | no | no | device name | yes | Hidden by default. Select related AUX #2 device. |
| FILTER_RELATED_AUX_3_LIST | switch | no | no | device name | yes | Hidden by default. Select related AUX #3 device. |
| FILTER_RELATED_AUX_4_LIST | switch | no | no | device name | yes | Hidden by default. Select related AUX #4 device. |
| FILTER_RELATED_AO_LIST | switch | no | no | device name | yes | Hidden by default. Select related adaptive optics device. |
| FILTER_RELATED_AGENT_LIST | switch | no | no | agent name | yes | Hidden by default. Select related agents. Uses ANY_OF_MANY rule. |
| FILTER_FORCE_SYMMETRIC_RELATIONS | switch | no | no | ENABLED | yes | Hidden by default. Force symmetric device relations. |
|  |  |  |  | DISABLED | yes | Disable |
| CCD_LENS_FOV | number | yes | no | FOV_WIDTH | yes | Hidden by default. FOV and pixel scale, computed from connected camera and lens parameters. |
|  |  |  |  | FOV_HEIGHT | yes | FOV height (°) |
|  |  |  |  | PIXEL_SCALE_WIDTH | yes | Pixel scale width (°/px) |
|  |  |  |  | PIXEL_SCALE_HEIGHT | yes | Pixel scale height (°/px) |

`FILTER_AO_LIST` and `FILTER_RELATED_AO_LIST` list devices with the adaptive optics interface. The agent exposes the properties of the device selected in `FILTER_AO_LIST` with the `AO_` prefix, so `AO_GUIDE_DEC`, `AO_GUIDE_RA`, `AO_ABS_GUIDE_DEC`, `AO_ABS_GUIDE_RA` and `AO_RESET` keep their standard names and changes of them are forwarded to the device.

Common agent properties are defined in `indigo_libs/indigo_filter.c`.

## Agent specific properties

Agent drivers define these properties on top of the common agent filter properties listed above. The table also lists common filter properties whose visibility or meaning is changed by a particular agent.

### Alpaca agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| AGENT_ALPACA_DISCOVERY | number | no | PORT | Alpaca discovery server port. |
| AGENT_ALPACA_DEVICES | text | no | dynamic device numbers | Device mapping table, initially empty and resized as devices are discovered. |
| AGENT_ALPACA_CAMERA_BAYERPAT | text | no | dynamic camera numbers | Per-camera Bayer pattern mapping. |

A telescope serves RightAscensionRate as `MOUNT_TRACK_RATE_OFFSET.RA` / 15.0410686 and DeclinationRate as `MOUNT_TRACK_RATE_OFFSET.DEC`; CanSetRightAscensionRate and CanSetDeclinationRate are true when the mount offers a writable item. Both rates read 0 and a non-zero value is refused with InvalidOperation while TrackingRate is not sidereal.

Source: `indigo_drivers/agent_alpaca/indigo_agent_alpaca.c`.

### Astrometry agent

This external backend shares the solver interface with the native Platesolver Agent; see the [native INDIGO solver reference](../indigo_drivers/agent_platesolver/doc/PLATESOLVER.md) for that backend.

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| AGENT_ASTROMETRY_INDEX_41XX | switch | no | dynamic Tycho-2 index names | Installed 41xx index management. Also updates `AGENT_PLATESOLVER_USE_INDEX`. |
| AGENT_ASTROMETRY_INDEX_42XX | switch | no | dynamic 2MASS index names | Installed 42xx index management. Also updates `AGENT_PLATESOLVER_USE_INDEX`. |

Source: `indigo_drivers/agent_astrometry/indigo_agent_astrometry.c`.

### Auxiliary agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| FILTER_AUX_1_LIST | switch | no | device name | Exposes the common AUX #1 selector. |
| FILTER_AUX_2_LIST | switch | no | device name | Exposes the common AUX #2 selector. |
| FILTER_AUX_3_LIST | switch | no | device name | Exposes the common AUX #3 selector. |
| FILTER_AUX_4_LIST | switch | no | device name | Exposes the common AUX #4 selector. |
| FILTER_RELATED_AGENT_LIST | switch | no | agent name | Exposes the common related-agent selector. |
| AGENT_AUX_SAFETY | light | yes | SAFE, CLOUDS, RAIN, WIND, HUMIDITY | Safety of the observing conditions: `SAFE` is IDLE without safety information, OK if conditions are safe and ALERT if they are unsafe. Names are published in `indigo_agent_auxiliary.h`. |
| AUX_CLOUD | light | yes | PHOTOMETRIC, CLEAR, CLOUDY, OVERCAST | Cloud condition combined from `AUX_CLOUD` of the selected aux devices, in the `Weather` group: the worst level of the sources is OK, the other items IDLE. |
| AUX_WEATHER | number | yes | union of the items of the sources | Readings combined from `AUX_WEATHER` of the selected aux devices, in the `Weather` group; defined only while a source reports it. |

`AGENT_AUX_SAFETY` combines `AUX_WEATHER_SAFETY` of the devices selected in `FILTER_AUX_1_LIST` to `FILTER_AUX_4_LIST`; every selected device that defines it is a source, and the agent keeps no thresholds of its own. Each light is combined worst-wins across the sources, the same rule as `indigo_aux_evaluate_weather_safety()`: ALERT if any source light is ALERT, otherwise OK if at least one is OK, otherwise IDLE; `CLOUDS`, `RAIN`, `WIND` and `HUMIDITY` combine the conditions of the same name. The property is IDLE until a source is selected and OK while at least one source is present. When the combined `SAFE` changes or the set of unsafe sources changes, the update passes on the reason of each source whose `SAFE` equals the combined verdict, with the device name appended and several sources separated by `; `, e.g. `Unsafe: wind 12.4 m/s above 10.0 m/s (AAG CloudWatcher)`; other updates carry no message. A change of a source is published at once: a source sends its reason only after the update that changes its `SAFE` light, so when no reason from the source is available for its current light (for example a source selected while already unsafe, or a change without a message), the agent writes its own reason from the lights without values, e.g. `Unsafe: wind (Weather Station Simulator)`. When the source's own reason then arrives and gives a different message, a second update without a change of the lights passes it on. A source that disconnects, is deselected or deletes the property is left out; when no source is left, `SAFE` and the conditions are IDLE, the property is ALERT with the message `Weather safety source lost`, and `AGENT_SCHEDULER_SAFETY_MISSING` of the Scheduler Agent decides how the missing information counts.

`AUX_CLOUD` and `AUX_WEATHER` combine the properties of the same name of the devices selected in `FILTER_AUX_1_LIST` to `FILTER_AUX_4_LIST`; every selected device that defines one is a source of it, and a source that disconnects, is deselected or deletes the property is left out. Changes of a source are published at once. A source whose property is ALERT is stale. `AUX_CLOUD` lights the worst level (best first `PHOTOMETRIC`, `CLEAR`, `CLOUDY`, `OVERCAST`) that is OK in any source not in ALERT, with the other items IDLE; a stale source does not vote, and a source without a valid reading, all items IDLE, adds no level. The property is IDLE with all items IDLE until a source is selected, OK while at least one source is not in ALERT, and ALERT with all items IDLE while every source is in ALERT or once the last source is lost. `AUX_WEATHER` holds the union of the items of all sources, stale ones included, in slot order (`AUX_1` first) of their first appearance, each with the name, label, format, minimum and maximum of the first slot that reports it. Each value comes from the sources not in ALERT: from the first slot that reports the item, except `SKY_BRIGHTNESS`, the lowest value of those sources (the brightest sky), and `SEEING`, the highest value (the worst seeing). Only an item that no source outside ALERT reports takes its value, by the same rules, from the stale sources. The property is ALERT while any value it shows comes from a stale source and OK otherwise, without a message; it is defined with the first source, deleted and defined again when the set or the order of the items changes, updated when only values change, and deleted when no source is left.

Sources: `indigo_drivers/agent_auxiliary/indigo_agent_auxiliary.c`, `indigo_drivers/agent_auxiliary/indigo_agent_auxiliary.h`.

### Config agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| AGENT_CONFIG_SETUP | switch | no | AUTOSAVE_DEVICE_CONFIGS, UNLOAD_UNUSED_DRIVERS | Agent configuration options. |
| AGENT_CONFIG_SAVE | text | no | NAME | Save the current setup as a named configuration. |
| AGENT_CONFIG_REMOVE | text | no | NAME | Remove a named configuration. |
| AGENT_CONFIG_LAST_CONFIG | text | yes | NAME | Last configuration used. |
| AGENT_CONFIG_LOAD | switch | no | dynamic configuration names | Load one available configuration. |
| AGENT_CONFIG_DRIVERS | switch | yes | dynamic driver names | Drivers referenced by configurations. |
| AGENT_CONFIG_PROFILES | text | yes | dynamic profile names | Profiles referenced by configurations. |

Source: `indigo_drivers/agent_config/indigo_agent_config.c`.

### Guider agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| FILTER_CCD_LIST | switch | no | device name | Exposes the common CCD selector for guider frames. |
| FILTER_GUIDER_LIST | switch | no | device name | Exposes the common guider output selector. |
| FILTER_AO_LIST | switch | no | device name | Exposes the common AO selector. Selects the AO device the AO and BOTH outputs use. |
| FILTER_RELATED_AGENT_LIST | switch | no | agent name | Exposes the common related-agent selector. |
| AGENT_GUIDER_CORRECTION_MODE_RA | switch | no | PI_CONTROLLER, HYSTERESIS, LINEAR_TREND, PPEC, MKGP | RA drift correction mode. PPEC and MKGP each learn their own model, kept when switching between them. |
| AGENT_GUIDER_CORRECTION_MODE_DEC | switch | no | PI_CONTROLLER, HYSTERESIS, LINEAR_TREND, RESIST_SWITCH | Dec drift correction mode. |
| AGENT_GUIDER_DETECTION_MODE | switch | no | SELECTION, WEIGHTED_SELECTION, DONUTS, CENTROID | Drift detection mode. |
| AGENT_GUIDER_DEC_MODE | switch | no | BOTH, NORTH, SOUTH, NONE | Dec guiding mode. |
| AGENT_GUIDER_OUTPUT | switch | no | GUIDER, AO, BOTH | Outputs that calibration and guiding drive: the guider (default), the AO, or both. Persistent; a change is refused while a process runs. |
| AGENT_GUIDER_APPLY_DEC_BACKLASH | switch | no | DISABLED, ENABLED | Dec backlash compensation switch. |
| AGENT_START_PROCESS | switch | no | PREVIEW_1, PREVIEW, CALIBRATION, CALIBRATION_AND_GUIDING, GUIDING, CLEAR_SELECTION, RESET, CAPTURE_DARK, CLEAR_DARK | Guider start/reset commands. CAPTURE_DARK captures a master dark, CLEAR_DARK removes it (see below). |
| AGENT_ABORT_PROCESS | switch | no | ABORT | Abort the current guider process. |
| AGENT_PROCESS_FEATURES | switch | no | ENABLE_LOGGING, FAIL_ON_CALIBRATION_ERROR, RESET_ON_CALIBRATION_ERROR, FAIL_ON_GUIDING_ERROR, CONTINUE_ON_GUIDING_ERROR, RESET_ON_GUIDING_ERROR, RESET_ON_GUIDING_ERROR_WAIT_ALL_STARS, USE_INCLUDE_FOR_DONUTS, SUBTRACT_DARK, USE_DARK_DEFECT_MAP, USE_STREAMING | Guider process behavior options. SUBTRACT_DARK and USE_DARK_DEFECT_MAP (mutually exclusive, default off) correct the analysed frames with the master dark (see below). USE_STREAMING (default off) takes the frames of PREVIEW and of AO or BOTH guiding from the camera stream (see below). |
| AGENT_GUIDER_MOUNT_COORDINATES | number | no | RA, DEC, SIDE_OF_PIER | Telescope coordinates used by the guider. |
| AGENT_GUIDER_SETTINGS | number | no | EXPOSURE, DELAY, STEP0, MAX_BL_STEPS, MIN_BL_DRIFT, MAX_CALIBRATION_STEPS, MIN_CALIBRATION_DRIFT, ANGLE, SIDE_OF_PIER, BACKLASH, SPEED_RA, SPEED_DEC, MIN_ERROR, MIN_PULSE, MAX_PULSE, AGGRESSIVITY_RA, AGGRESSIVITY_DEC, I_GAIN_RA, I_GAIN_DEC, STACK, HYSTERESIS_AGGRESSIVENESS_RA, HYSTERESIS_AGGRESSIVENESS_DEC, HYSTERESIS_HYSTERESIS_RA, HYSTERESIS_HYSTERESIS_DEC, LINEAR_TREND_AGGRESSIVENESS_RA, LINEAR_TREND_AGGRESSIVENESS_DEC, RESIST_SWITCH_AGGRESSIVENESS_DEC, RESIST_SWITCH_FAST_THRESHOLD_DEC, DITHERING_MAX_AMOUNT, DITHERING_SETTLE_TIME_LIMIT, DITHERING_LIMIT, PPEC_REACTIVE_GAIN_RA, PPEC_PREDICTION_GAIN_RA, PPEC_PERIOD_RA, PPEC_PERIOD_FIXED, PPEC_RETAIN_MODEL_RA, MKGP_REACTIVE_GAIN_RA, MKGP_PREDICTION_GAIN_RA, MKGP_PERIOD_RA, MKGP_PERIOD_FIXED, MKGP_PERIOD2_RA, MKGP_PERIOD2_FIXED, MKGP_RETAIN_MODEL_RA, AO_ANGLE, AO_SCALE_RA, AO_SCALE_DEC, AO_TRAVEL_NORTH, AO_TRAVEL_SOUTH, AO_TRAVEL_EAST, AO_TRAVEL_WEST, AO_AGGRESSIVITY, AO_MIN_ERROR, AO_BUMP_THRESHOLD, DARK_FRAMES, STREAM_SKIP_FRAMES | Guider calibration, guiding, dithering, PPEC and MKGP settings; DARK_FRAMES (1-100, default 10) is the number of frames CAPTURE_DARK combines; STREAM_SKIP_FRAMES (0-10, default 1) is the number of further stream frames discarded after a correction once the frame exposed after it has arrived; AO calibration (AO_ANGLE in °, AO_SCALE_* in image px per AO unit, 0 = not calibrated, AO_TRAVEL_* in AO units from centre, for an absolute-deflection AO at most the item maximum of that direction) and AO guiding settings (AO_AGGRESSIVITY in %, AO_MIN_ERROR in px, AO_BUMP_THRESHOLD in % of the measured travel). |
| AGENT_GUIDER_FLIP_REVERSES_DEC | switch | no | ENABLED, DISABLED | Reverse Dec speed after meridian flip. |
| AGENT_GUIDER_STARS | switch | no | REFRESH, dynamic star names | Detected guider stars. |
| AGENT_GUIDER_SELECTION | number | no | RADIUS, SUBFRAME, EDGE_CLIPPING, INCLUDE_LEFT, INCLUDE_TOP, INCLUDE_WIDTH, INCLUDE_HEIGHT, EXCLUDE_LEFT, EXCLUDE_TOP, EXCLUDE_WIDTH, EXCLUDE_HEIGHT, COUNT, X, Y, dynamic X_n/Y_n | Guider star and region selection. |
| AGENT_GUIDER_STATS | number | yes | PHASE, FRAME, REFERENCE_X, REFERENCE_Y, DRIFT_X, DRIFT_Y, DRIFT_RA, DRIFT_DEC, DRIFT_RA_S, DRIFT_DEC_S, CORR_RA, CORR_DEC, RMSE_RA, RMSE_DEC, RMSE_RA_S, RMSE_DEC_S, RMSE_RA_ST, RMSE_DEC_ST, RMSE_RA_S_ST, RMSE_DEC_S_ST, SNR, DELAY, DITHERING, PPEC_LEARNING, PPEC_PERIOD, MKGP_LEARNING, MKGP_PERIOD, MKGP_PERIOD2, MKGP_STRENGTH2, CORR_RESPONSE_RA, CORR_RESPONSE_DEC, AO_CORR_RA, AO_CORR_DEC, AO_OFFSET_RA, AO_OFFSET_DEC, AO_TRAVEL_RA, AO_TRAVEL_DEC, SKIPPED_FRAMES | Guider process statistics. CORR_RA and CORR_DEC are mount pulses (s); AO_CORR_* is the AO correction of the current frame and AO_OFFSET_* the AO displacement from centre (AO units), AO_TRAVEL_* that displacement in % of the travel measured in its direction. SKIPPED_FRAMES counts the stream frames the agent did not analyse since the process started: frames discarded after corrections and frames replaced by a newer one before the agent took them. |
| AGENT_GUIDER_LOG | text | no | DIR, TEMPLATE | Guider log output location and filename template. |
| AGENT_GUIDER_DITHERING_OFFSETS | number | no | X, Y | Manual dithering offsets. |
| AGENT_GUIDER_DITHERING_STRATEGY | switch | no | RANDOMIZED_SPIRAL, RANDOM, SPIRAL | Dithering pattern selection. |
| AGENT_GUIDER_DITHER | switch | no | TRIGGER, RESET | Trigger or reset dithering. |
| AGENT_GUIDER_RESET_PPEC | switch | no | RESET | Reset the predictive PEC model. |
| AGENT_GUIDER_RESET_MKGP | switch | no | RESET | Reset the multi kernel GP model. |

AGENT_GUIDER_OUTPUT chooses the mode when a process starts and keeps it for the whole process; FILTER_GUIDER_LIST and FILTER_AO_LIST only select the devices. A calibration or guiding process whose output needs a device that is not selected and connected does not start: AGENT_START_PROCESS ends in ALERT with a message naming the missing device, and no other output is used. An AO lost during an AO or BOTH process ends it in ALERT; the agent never switches to another output. With GUIDER the agent calibrates and guides the mount as before and does not use a selected AO. With AO it calibrates the AO, measuring its travel from centre in all four directions and its image displacement per unit, and guides with the AO alone, without using a selected guider. With BOTH it calibrates the AO and then the guider, and guides with the AO while offload pulses let the mount take over the AO displacement. An AO that publishes `AO_GUIDE_RA` and `AO_GUIDE_DEC` is driven with relative requests. An AO that publishes `AO_ABS_GUIDE_RA` and `AO_ABS_GUIDE_DEC` and neither relative property is driven with absolute targets: the agent keeps the deflection the device confirmed on each axis since the last confirmed `AO_RESET` `CENTER` and sends that deflection plus each correction; a device that publishes both kinds is driven with the relative properties. A target beyond the item maximum of its direction is not sent and ends the travel search, so the measured `AO_TRAVEL_*` of such an AO is its item range in whole search steps. In guiding a target outside the range, a failed or an unconfirmed request is a failed AO correction, and the AO is centred before the next one; a change of the published properties, such as a reconnection, also leaves the AO position uncertain until it is centred. The offload follows an exponentially smoothed AO position, so the AO keeps the fast part of the displacement (seeing) and the mount takes over the slow part: it starts once the smoothed displacement reaches AO_BUMP_THRESHOLD of the travel and stops when it falls to half of it. Such an offload moves the mount by the smoothed displacement only, on each AO axis at most the actual displacement and never a part of the opposite sign, and leaves the residual star error to the AO, so it never drives the AO past its centre. When the actual displacement reaches 90 % of the travel the offload starts at once and follows the actual displacement and the residual drift of the frame. When the offload does not keep up with the drift, because three consecutive completed offload pulses left the actual travel used no lower than at their start or because the actual travel used reached 90 %, the agent sends one warning message, not an alert, per offload episode: the frames without a dither on which the offload is wanted, from the smoothed displacement reaching AO_BUMP_THRESHOLD or the actual one reaching 90 % until the smoothed displacement fell to half of AO_BUMP_THRESHOLD with the actual one below 90 %. A new guiding run, an AO centre and an uncertain AO position restart the count; failed pulses are not counted and restart the count, dither moves are not counted, and guiding and the offload go on unchanged. The smoothed position restarts from the actual one after an AO centre, an uncertain AO position, a dither and, on the first frame exposed after it, every offload pulse. AGENT_GUIDER_STATS and the guiding log report the actual AO position. The RA and Dec drift correction modes apply only with the guider alone. Positive AO values mean west and north, as for CORR_RA and CORR_DEC; the sign of AO_SCALE_DEC records a mirrored image. With the AO alone a dither request is rejected with AGENT_GUIDER_DITHER in ALERT, because dithering needs a guider. In the AO modes the guiding log adds the columns "AO RA Corr", "AO Dec Corr", "AO RA Offset" and "AO Dec Offset"; "RA Corr" and "Dec Corr" carry only the offload pulses.

USE_STREAMING is read when PREVIEW, CALIBRATION_AND_GUIDING or GUIDING starts; a change while a process runs is accepted and applies to the next one. With it on, PREVIEW and the guiding phase with the AO or BOTH output start CCD_STREAMING of the selected camera (guiding EXPOSURE, COUNT -1) instead of one CCD_EXPOSURE per frame and use the newest frame of the stream; calibration, the GUIDER output, CAPTURE_DARK, PREVIEW_1 and AGENT_GUIDER_STARS REFRESH keep single exposures. While the stream runs the agent sets CCD_STREAMING_SETTINGS UPDATE_LIMIT to 0 and restores it afterwards. After an AO correction, offload pulse or dither move the agent waits for the first frame that arrives one exposure after the correction and then discards STREAM_SKIP_FRAMES more; PREVIEW skips nothing. A change of the guiding EXPOSURE, CCD_FRAME (also the agent's subframe), CCD_BIN or CCD_MODE restarts the stream. A camera without a writable CCD_STREAMING falls back to single exposures for the process with the message "The camera has no CCD_STREAMING, using single exposures". A stream that the camera ends, or a camera that disconnects, fails the capture with "Camera stream ended"; a stream without a frame for EXPOSURE + 10 s is restarted once and then fails the capture with "No frame from the camera stream"; the process then follows its usual capture failure handling. The stream is stopped with CCD_ABORT_EXPOSURE when the process ends, is aborted or fails. With a remote camera that sends only the BLOB URL, the newest frame is downloaded and intermediate frames are not, as a best effort.

CAPTURE_DARK captures DARK_FRAMES full frames with the current guiding EXPOSURE, binning and CCD_MODE of the selected camera and combines them into a per-pixel median master dark. A camera that publishes CCD_FRAME_TYPE with a DARK item captures at once with the DARK frame type; for a camera without it the first CAPTURE_DARK only sends "Cover the guide camera and start CAPTURE_DARK again" and ends OK, and the next CAPTURE_DARK for the same camera captures with the current frame type; any other AGENT_START_PROCESS item cancels the request. The camera's frame type, CCD_FRAME and the agent's selection are restored afterwards; the completion message reports the frames, exposure, binning, camera temperature (or "unknown") and the number of defect pixels. An abort or a failed capture keeps the previous master. One master per agent instance is kept in memory, and every master is saved in the `darks` folder of the INDIGO configuration folder as `<agent>__<camera>__<exposure ms>ms_<bin x>x<bin y>[_<mode>].dark`; it is loaded again when the settings match. CLEAR_DARK removes the master in memory and its file, or without one the file for the current settings of the selected camera; files for other settings are kept. SUBTRACT_DARK subtracts the master from each frame the agent analyses and adds back its median; USE_DARK_DEFECT_MAP instead replaces the master's defect pixels (more than 5 robust standard deviations above its median) by the median of their good neighbours. Both items are always accepted, also from a saved configuration, but PREVIEW_1, PREVIEW, CALIBRATION, CALIBRATION_AND_GUIDING, GUIDING and AGENT_GUIDER_STARS REFRESH do not start (ALERT with the reason) while the selected item has no master for the selected camera, guiding EXPOSURE, CCD_BIN, CCD_MODE and pixel size, or the current frame does not lie inside it. A camera temperature more than 2 °C from the one recorded with the master only warns. The camera's CCD_IMAGE is not changed; the agent corrects its own copy. A master that stops matching while a process runs (for example after an EXPOSURE or binning change) stays applied as long as the frame fits inside it; the next start checks it again.

Source: `indigo_drivers/agent_guider/indigo_agent_guider.c`.

### Imager agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| FILTER_CCD_LIST | switch | no | device name | Exposes the common CCD selector. |
| FILTER_WHEEL_LIST | switch | no | device name | Exposes the common filter-wheel selector. |
| FILTER_FOCUSER_LIST | switch | no | device name | Exposes the common focuser selector. |
| FILTER_AUX_1_LIST | switch | no | device name | Exposes the common AUX #1 selector as an external shutter. |
| FILTER_RELATED_AGENT_LIST | switch | no | agent name | Exposes the common related-agent selector. |
| AGENT_IMAGER_BATCH | number | no | COUNT, EXPOSURE, DELAY, FRAMES_TO_SKIP_BEFORE_DITHER, PAUSE_AFTER_TRANSIT | Imaging batch settings. |
| AGENT_IMAGER_FOCUS | number | no | INITIAL, FINAL, ITERATIVE_INITIAL, ITERATIVE_FINAL, U_CURVE_SAMPLES, U_CURVE_STEP, BAHTINOV_ANGLE, BRACKETING_STEP, BACKLASH, BACKLASH_OVERSHOOT_FACTOR, STACK, REPEAT, DELAY | Autofocus settings. |
| AGENT_IMAGER_FOCUS_FAILURE | switch | no | STOP, RESTORE | Action on autofocus failure. |
| AGENT_IMAGER_FOCUS_ESTIMATOR | switch | no | U_CURVE, HFD_PEAK, RMS_CONTRAST, BAHTINOV | Autofocus estimator selection. |
| AGENT_IMAGER_CAPTURE | number | no | CAPTURE | Capture trigger/control value. |
| AGENT_START_PROCESS | switch | no | PREVIEW_1, PREVIEW, EXPOSURE, STREAMING, FOCUSING, CLEAR_SELECTION, RESET | Imager start/reset commands. |
| AGENT_PAUSE_PROCESS | switch | no | PAUSE, PAUSE_WAIT, PAUSE_AFTER_TRANSIT | Pause modes for the active process. |
| AGENT_ABORT_PROCESS | switch | no | ABORT | Abort the current imager process. |
| AGENT_PROCESS_FEATURES | switch | no | ENABLE_DITHERING, DITHER_AFTER_LAST_FRAME, PAUSE_AFTER_TRANSIT, APPLY_FILTER_OFFSETS, MACRO_MODE | Imager process behavior options. |
| AGENT_IMAGER_DOWNLOAD_FILE | text | no | FILE | Select file to download by its listed name (a path relative to CCD_LOCAL_MODE.DIR). |
| AGENT_IMAGER_DOWNLOAD_FILES | switch | no | REFRESH, dynamic relative file names | Downloadable files of the tree under CCD_LOCAL_MODE.DIR. |
| AGENT_IMAGER_DOWNLOAD_IMAGE | blob | yes | IMAGE | Downloaded image data. |
| AGENT_IMAGER_DELETE_FILE | text | no | FILE | Delete a file by its listed name (a path relative to CCD_LOCAL_MODE.DIR). |
| AGENT_IMAGER_DISK_USAGE | number | yes | TOTAL, USED, FREE | Image-cache disk usage. |
| AGENT_WHEEL_FILTER | switch | no | dynamic filter slots | Agent-side filter selection. |
| AGENT_FOCUSER_CONTROL | switch | no | FOCUS_IN, FOCUS_OUT | Agent-side focuser manual control. |
| AGENT_IMAGER_STARS | switch | no | REFRESH, dynamic star names | Detected imager stars. |
| AGENT_IMAGER_SELECTION | number | no | RADIUS, SUBFRAME, INCLUDE_LEFT, INCLUDE_TOP, INCLUDE_WIDTH, INCLUDE_HEIGHT, EXCLUDE_LEFT, EXCLUDE_TOP, EXCLUDE_WIDTH, EXCLUDE_HEIGHT, COUNT, X, Y, dynamic X_n/Y_n | Imager star and region selection. |
| AGENT_IMAGER_SPIKES | number | yes | RHO_1, THETA_1, RHO_2, THETA_2, RHO_3, THETA_3 | Bahtinov spike fit data. |
| AGENT_IMAGER_STATS | number | yes | EXPOSURE, DELAY, FRAME, FRAMES, BATCH_INDEX, BATCH, BATCHES, PHASE, DRIFT_X, DRIFT_Y, DITHERING, FOCUS_OFFSET, FOCUS_POSITION, RMS_CONTRAST, BEST_FOCUS_DEVIATION, FRAMES_TO_DITHERING, BAHTINOV_ERROR, MAX_STARS_TO_USE, PEAK, FWHM, HFD, dynamic HFD_n | Imager process statistics. |
| AGENT_IMAGER_BREAKPOINT | switch | no | PRE_BATCH, PRE_CAPTURE, POST_CAPTURE, PRE_DELAY, POST_DELAY, POST_BATCH | Breakpoints for scripted imaging flows. |
| AGENT_IMAGER_RESUME_CONDITION | switch | no | TRIGGER, BARRIER | Resume condition after a breakpoint. |
| AGENT_IMAGER_BARRIER_STATE | light | yes | dynamic related Imager Agent names | Each light mirrors the member's AGENT_PAUSE_PROCESS state. |

In BARRIER mode the leader counts each member's pause once. After a release, each member must leave BUSY and pause again before the next barrier can open. With POST_CAPTURE enabled, members stay paused through any scheduled dither, including a dither after the last frame.

AGENT_IMAGER_DOWNLOAD_FILES lists the image files of the tree under CCD_LOCAL_MODE.DIR (taken with a trailing separator when DIR has none), at most 4 folders deep and at most 4095 files (with REFRESH the list stays within the protocol item limit of 4096 items of a client request); the files of a folder come before those of its subfolders. A file is listed when its last extension is, case sensitive, one of `fits`, `xisf`, `raw`, `jpeg`, `tiff`, `tif`, `avi`, `ser`, `nef`, `nrw`, `arw`, `srf`, `sr2`, `srw`, `cr2`, `cr3`, `crw`, `raf`, `orf`, `rw2`, `pef`, `dng`, `hif`, `heic`, `heif`, `bin`: the formats the CCD driver writes and the camera native files it saves with the lower case suffix of the camera file. A `.bin` file is a camera file whose name had no extension, saved as the camera delivered it; its format is unknown. `x.crash`, `x.binx`, `f.cr`, `f.crt`, `notes.fits.txt`, `photo.jpg` (INDIGO saves JPEG as `.jpeg`) and `IMG_1.PEF` are not listed, nor are AppleDouble files (names starting with `._`) and files of zero size. Hidden folders (starting with '.') and symbolic links to folders are not entered, and a file whose relative name has 128 or more characters is not listed (a log message names it). An item name is the path of the file relative to DIR with '/' as separator, for example `M31/IMAGE_001.fits`; a file directly in DIR keeps its bare name. AGENT_IMAGER_DOWNLOAD_FILE and AGENT_IMAGER_DELETE_FILE accept only a listed name and refuse a name starting with a separator or containing a `..` segment (ALERT). Deleting a file also removes the folders it left empty, up to but not including DIR. The list is rebuilt by REFRESH, by a change of CCD_LOCAL_MODE.DIR (not of its other items), after streaming, after a deleted file and when CCD_LOCAL_MODE is deleted (the list is then empty); a frame the camera saved under DIR is added to it without a rescan. Frames saved outside DIR, for example while DIR pointed elsewhere, are not downloadable through the agent. AGENT_IMAGER_DISK_USAGE is the usage of the volume of DIR.

Source: `indigo_drivers/agent_imager/indigo_agent_imager.c`.

### Mount agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| FILTER_MOUNT_LIST | switch | no | device name | Exposes the common mount selector. |
| FILTER_DOME_LIST | switch | no | device name | Exposes the common dome selector. |
| FILTER_ROTATOR_LIST | switch | no | device name | Exposes the common rotator selector. |
| FILTER_GPS_LIST | switch | no | device name | Exposes the common GPS selector. |
| FILTER_JOYSTICK_LIST | switch | no | device name | Exposes the common joystick selector. |
| FILTER_RELATED_AGENT_LIST | switch | no | agent name | Exposes the common related-agent selector. |
| GEOGRAPHIC_COORDINATES | number | no | LATITUDE, LONGITUDE, ELEVATION | Agent-owned geographic coordinates. |
| AGENT_SITE_DATA_SOURCE | switch | no | HOST, MOUNT, DOME, GPS | Source for site coordinates. |
| AGENT_SET_HOST_TIME | switch | no | MOUNT, DOME | Use host time for selected devices. |
| ABORT_RELATED_PROCESS | switch | no | IMAGER, GUIDER | Abort related imager/guider processes. |
| AGENT_LX200_SERVER | switch | no | STARTED, STOPPED | LX200 server state. |
| AGENT_LX200_CONFIGURATION | number | no | PORT, EPOCH | LX200 server configuration. |
| AGENT_LIMITS | number | no | HA_TRACKING, LOCAL_TIME, COORDINATES_PROPAGATE_THRESHOLD | Mount-agent limits and propagation threshold. |
| AGENT_MOUNT_FOV | number | no | ANGLE, WIDTH, HEIGHT | Field-of-view values used by mount clients. |
| AGENT_MOUNT_EQUATORIAL_COORDINATES | number | no | RA, DEC | Mount-agent target coordinates. |
| AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY | number | yes | RA_JNOW, DEC_JNOW, ALT, AZ, AIRMASS, HA, RISE, TRANSIT, SET, TIME_TO_TRANSIT, FLIP_REQUIRED, PARALLACTIC_ANGLE, DEROTATION_RATE | Calculated display coordinates and derotation data. |
| AGENT_START_PROCESS | switch | no | SLEW, SYNC, PARK, UNPARK, HOME, TRACK_ON, TRACK_OFF, DOME_PARK, DOME_UNPARK, DOME_OPEN, DOME_CLOSE, RESET | Mount and dome start/reset commands. |
| AGENT_ABORT_PROCESS | switch | no | ABORT | Abort active mount-agent process. |
| AGENT_PROCESS_FEATURES | switch | no | ENABLE_HA_LIMIT, ENABLE_TIME_LIMIT, ENABLE_DOME_SLAVING, MAKE_DOME_SLAVING_PERSISTENT, ENABLE_FIELD_DEROTATION, MAKE_FIELD_DEROTATION_PERSISTENT, ENABLE_JOYSTICK_CONTROL | Mount-agent process behavior options. |
| AGENT_MOUNT_STATE | light | yes | SLEW, PARK, HOME, TRACK, DOME_SLAVING, FIELD_DEROTATION | Mount-agent state lights. |
| AGENT_DOME_STATE | light | yes | SLEW, PARK, OPEN | Dome state lights. |
| AGENT_MOUNT_FEATURE | switch | yes | SLEW, SYNC, PARK, HOME, TRACK | Capabilities detected from the selected mount. |
| AGENT_DOME_FEATURE | switch | yes | SLEW, SYNC, PARK, OPEN | Capabilities detected from the selected dome. |

Source: `indigo_drivers/agent_mount/indigo_agent_mount.c`.

### MCP agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| X_MCP_AUTH | text | write-only | TOKEN | Bearer token required by the `/mcp` endpoint; empty disables authentication (state Idle), a token enables it (state Ok). 1-256 characters of `A-Z a-z 0-9 - . _ ~ + /` with optional trailing `=`; an invalid value is refused with Alert. The value is never published and is saved in the agent's configuration file. |
| X_MCP_ACCESS | switch | no | READ_WRITE, READ_ONLY | One of many. READ_ONLY refuses every MCP `set_property`; reads, waits, messages, images, discovery and help stay available. |
| X_MCP_WRITE_RULES | text | no | ALLOW, DENY | `DEVICE.PROPERTY` entries separated by `;` or newline, `*` matches any text, at most 64 per item. A write is allowed when ALLOW is empty or matches and DENY does not match. Invalid syntax is refused with Alert and the previous rules stay. |

All three are in group `Access` and are saved after every accepted change. MCP clients cannot change them: MCP writes to the agent's own device are always refused.

Source: `indigo_drivers/agent_mcp/indigo_agent_mcp.c`.

### Planner agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| FILTER_RELATED_AGENT_LIST | switch | no | agent name | Exposes the common related-agent selector for the roles Scripting (`Scripting Agent`), Mount (`Mount Agent`), Auxiliary (`Auxiliary Agent`), Imager (`Imager Agent`), Guider (`Guider Agent`) and Solver (`Astrometry Agent`, `ASTAP Agent`, `Platesolver Agent`), also with ` @ host`. At most one agent per role: a change that would relate a second one is refused with Alert `Only one <role> agent can be related`, and a change while a process runs is refused with Alert. Not saved. |
| AGENT_START_PROCESS | switch | no | RESCHEDULE_PLAN, EXECUTE_PLAN, RESET | Planning, plan execution and reset, at most one; Busy while a process runs, and a further start request, also `RESET`, is answered Busy with `A process is already running`. `RESET` returns `AGENT_PROCESS_FEATURES`, `AGENT_PLANNER_SETTINGS` and `AGENT_PLANNER_OPERATION_DURATIONS` to their defaults, publishes and saves them, makes the plan dirty and ends Ok with `Reset to defaults`; the tasks and their records are kept, and known duration estimates follow the default overheads and durations. `RESCHEDULE_PLAN` plans the outstanding executions of the enabled ordinary tasks from now to the later of the next sunrise and the end of the coming night (24 h without a night). It needs the site `GEOGRAPHIC_COORDINATES` of the related Mount Agent (0° N, 0° E counts as none), otherwise it ends Alert `No site: relate a Mount Agent with a valid site`. With a Scripting Agent related it first waits for the pending duration estimates of its candidates and of the enabled urgent tasks, each answered or failed within 10 s, after which a task without an estimate uses the default duration of 60 min. A stored `RUNNING` record that is still unresolved after a restart fails first with `interrupted by planner restart, outcome unknown`. It ends Ok with `Planned <p> of <q> outstanding executions until <horizon end>`, or Alert `Planning aborted` after `ABORT`, which leaves every record as it was. Without `OPTIMIZE_ALTITUDE` the plan is COMPACT: higher `@priority` first, then earliest fit; equal priorities by the soonest end of the feasible run, altitude quality, fewer feasible start minutes, `@created` and UUID. With `OPTIMIZE_ALTITUDE` the plan is ALTITUDE: starting from the COMPACT plan, a deterministic local search bounded by 20,000,000 evaluated starts moves single executions, exchanges adjacent ones and inserts executions COMPACT left out to raise the sum of quality × hours of the runs, less 100 × the meridian flip loss in hours; it never drops an execution COMPACT planned, a lower `@priority` may then run before a higher one, and when it gains nothing the COMPACT plan is kept. When nothing but time changed since the last plan (the plan is not `DIRTY`), ALTITUDE keeps the planned times that are still feasible; after a run that ended 10 s or more but at most `SLIP_TOLERANCE` away from its planned end it keeps them too, starts the execution planned back to back after the run at its actual end (after an early end only one planned exactly at the run's planned end), moves the ones behind it only as far as they must, and keeps the order. While the related Scripting Agent's `MERIDIAN_FLIP.ENABLED` is 1, a run that starts before the meridian and whose hour angle reaches `MERIDIAN_FLIP.OFFSET` before it ends is expected to flip and gets the flag `flip` in its `@execution` line; its loss is `FLIP_PENALTY` plus, under a negative offset, the pause from the offset to the meridian. `EXECUTE_PLAN` needs a related Scripting Agent, with the related Imager, Guider, Solver and Mount agents on its host, and the site; otherwise it is refused with Alert. It loads the Sequencer library embedded in the Scripting Agent and takes the sequencer in one script (Alert `The Scripting Agent <name> has no embedded Sequencer library; update INDIGO on its host`, `The sequencer is owned by <owner>`, or a missing confirmation within `START_TIMEOUT`); a foreign sequence postpones the start until it ends. It then runs the plan: each planned execution whose planned start has come is dispatched while its latest start has not passed and its constraints hold for the whole run, otherwise it returns to `UNPLANNED` as a missed window with the same UUID. The record is `RUNNING` and saved before the dispatch, and the outcome is read from `SEQUENCE_STATE` and `SEQUENCE_FAILURE`: `SUCCEEDED` with the measured run length, or `FAILED` with the failure, `Script error: ...`, `aborted externally` (the planner then turns `AGENT_PAUSE_PROCESS.PAUSE_WAIT` on), `Sequence failed`, `Sequence start not confirmed`, `did not stop in time` or `Scripting Agent lost`, decided by the retry rules; a dispatch refused because another sequence runs returns the record to `UNPLANNED`. With `AUTO_RESCHEDULE` on, a dirty plan is planned again between executions, also at the end of the horizon, so the execution continues over several nights; with it off the process ends Ok at the end of the horizon of the last plan. A start that slips beyond `SLIP_TOLERANCE`, a run that ends farther than `SLIP_TOLERANCE` away from its planned end, the end of an urgent task, of a `STARTUP`, `NIGHT_START` or `SHUTDOWN` hook or of the unsafe hold, a hook aborted by the hold and a new night make the plan dirty; a run that ends 10 s or more but at most `SLIP_TOLERANCE` away from its planned end leaves it `VALID` and, with `AUTO_RESCHEDULE` on, is followed by a planning run that keeps the plan as described above. The process ends Ok with `All tasks finished` when every ordinary and urgent task is finished or disabled, keeps running without any task, and releases the sequencer at every end. Before the first work it plans a dirty or empty plan and runs the `STARTUP` hooks, and it runs the `SHUTDOWN` hooks before the automatic stop and the end of the horizon, but never at an end by `STOP` or `ABORT`, not after a stop timeout, and not while a foreign sequence runs. Unsafe conditions, or safe conditions for less than `SAFE_DELAY` after the last unsafe report (after a restart the attach counts as one while safety is monitored), postpone the start with `Unsafe conditions, the start waits for safe conditions`. Urgent tasks, hooks and the unsafe hold are described below the table. Requests that arrive during a planning run are handled after it. |
| AGENT_PAUSE_PROCESS | switch | no | PAUSE_WAIT | Pause of `EXECUTE_PLAN`, Busy while paused: no execution, urgent task or hook is dispatched except the hooks of `UNSAFE`, `NIGHT_END` and `SHUTDOWN`, and a running sequence is paused through the Scripting Agent's `AGENT_PAUSE_PROCESS` and its record shows `paused`; turning it off resumes the same execution. The planner never pauses a hook of `UNSAFE`, `NIGHT_END` or `SHUTDOWN` (also one that serves another trigger as well): the pause is not forwarded to it, whether it starts while paused or runs when the pause is requested, its record does not show `paused` and `PHASE` stays `HOOK`, while the planner itself is paused and holds everything else. A sequence that ends during a pause is recorded and the planner stays paused. The time a record was paused is left out of its measured run length and of `AGENT_PLANNER_TASK_PROGRESS`. Turning it on is refused with Alert while `EXECUTE_PLAN` does not run. |
| AGENT_ABORT_PROCESS | switch | no | ABORT, STOP, ABORT_TASK | Standard abort property with the planner-specific `STOP` and `ABORT_TASK` items, at most one on. `ABORT` ends a running `RESCHEDULE_PLAN`, also one requested just before it, and is answered Ok with both items off; without a process it has nothing to abort. `STOP` lets a running `RESCHEDULE_PLAN` finish and is refused with Alert without a process. During `EXECUTE_PLAN`, `ABORT` fails a running execution at once as `retry pending: aborted by user`, aborts the sequence and the Guider Agent in use and waits up to `STOP_TIMEOUT` for the Scripting, Imager, Mount, Guider and solver agents to become idle (Busy with `ABORT` on), then ends the process Alert; after the timeout it ends Alert `The running sequence did not stop in time`. While the dispatch of a record is not answered yet (`PHASE` `STARTING`), `ABORT` waits for the answer, Busy with `ABORT` on, because the run may be refused for a sequence of another client, which it must not abort: a refused dispatch is handled as always, without the abort failure and without aborting anything (`Another sequence is running` and a missing embedded Sequencer library return the record to `UNPLANNED`, another refusal fails it by the retry rules), and the process ends Alert `Plan execution aborted`, or with the library message after a refusal for a missing embedded Sequencer library; a confirmed start is then aborted as a running execution; without an answer within `START_TIMEOUT` the record fails `Sequence start not confirmed` and the late start is aborted. Between executions it fails nothing and ends the process at once. `STOP` lets the running execution, urgent execution or hook finish and record its outcome (Busy with `STOP` on, `PHASE` `STOPPING`), then ends the process Ok `Plan execution stopped` without running any hook, not even `SHUTDOWN`: the rest of a hook occurrence, the pending occurrences and every further dispatch are dropped. While nothing runs (waiting, standby, the unsafe hold, paused, or a process start that is not confirmed yet or postponed) it ends the process at once. While the dispatch of a record is not answered yet (`PHASE` `STARTING`) it waits for the answer: a confirmed run finishes and is recorded as above; a refused dispatch is handled as always and the process then ends Ok `Plan execution stopped` (with the library message after a refusal for a missing embedded Sequencer library); without an answer within `START_TIMEOUT` the record fails `Sequence start not confirmed`, the late start is aborted and the process ends Alert with that message. When the hook that ran as `STOP` arrived fails with a failure that stops its occurrence, the process ends Alert with that failure instead, still without `SHUTDOWN`; a `STOP` during the `SHUTDOWN` hooks of the automatic stop lets the running one finish, skips the others and keeps the message of that end. A record held by a forwarded pause finishes once the pause is turned off, or `ABORT` ends it. Outside a `STOP` a hook failure that stops its occurrence ends the process Alert with that failure after `SHUTDOWN`: an Alert end overrides a pending Ok end. `ABORT` runs no hook: a running hook fails with `<triggers>: aborted by user`, `SHUTDOWN` included. `ABORT` escalates a `STOP` in progress, a `STOP` during an abort changes nothing, and of several items in one request `ABORT` comes before `STOP` and `STOP` before `ABORT_TASK`. `ABORT_TASK` cancels only the ordinary or urgent execution that runs, not its task, and `EXECUTE_PLAN` goes on: its record becomes `FAILED` with `cancelled: aborted by user` and is saved at once, the sequence and the Guider Agent in use are aborted and the agents awaited as after `ABORT` (Busy with `ABORT_TASK` on), then the property ends Ok with the item off and `The execution is cancelled, the plan execution continues`. A cancelled record counts towards `@executions`, is never run again and uses neither the retry budget nor the retry delay; the other executions of the task stay owed, and the plan becomes dirty. A pause stays on. While the dispatch is not answered yet the record is cancelled at once and the answer awaited: a confirmed run is aborted then, a refused one aborts nothing. While the sequence is being stopped for an urgent task or the unsafe hold the record is cancelled instead of returning to `UNPLANNED`. During a `STOP` the process ends as stopped once the cancelled execution has ended (`STOP` stays on); a `STOP` or an `ABORT` after `ABORT_TASK` ends the process as usual, and so do a stop timeout, an unconfirmed start, a missing embedded Sequencer library and a lost Scripting Agent; the record stays cancelled. It is refused with Alert and the item off, without any change, when no execution runs (`No execution is running`, also outside `EXECUTE_PLAN` and while a foreign sequence runs) and while a hook runs (`ABORT_TASK does not abort a hook`); while a `STOP` is in progress the refusal keeps the property Busy with `STOP` on. During an abort, and when it is repeated, it changes nothing. |
| AGENT_PROCESS_FEATURES | switch | no | OPTIMIZE_ALTITUDE, MISSING_SAFETY_IS_SAFE, AUTO_RESCHEDULE, NIGHT_CIVIL, NIGHT_NAUTICAL, NIGHT_ASTRONOMICAL | Planner settings, any of many, saved with the configuration: the ALTITUDE planning strategy instead of COMPACT (default off), missing safety information counts as safe (default off), automatic planning between executions (default on), and the planner's night as the Sun below −6°, −12° (default) or −18°. Exactly one night item is on: a request that turns night items on keeps the first of them in the order civil, nautical, astronomical and turns the others off, and a request that turns the only one off is answered with it on again; the same rule normalizes a restored configuration. A change of the strategy or of the night item makes the plan dirty, and so does a change of the related Scripting Agent's `MERIDIAN_FLIP` that planning uses: `ENABLED`, or `OFFSET` while it is enabled. A change of `MISSING_SAFETY_IS_SAFE` evaluates the safety again at once. |
| AGENT_PLANNER_ADD_TASK | text | no | TASK | Add a task: `// @key value` header lines, an empty line and the `Sequencer.js` body, at most 16 KiB counted in the form the agent writes the task: its editable header lines (including the `@task`, `@name`, `@kind`, `@enabled` and `@executions` lines it always writes) with their line feeds, the empty line and the body, without the read-only and record lines. The kind comes only from `@kind`; a missing `@task` gets a new version-4 UUID, a given one must be unused; at most 128 tasks. A refused text ends Alert with the first error, `line <n>: @<key>: <problem>`. The item is empty after the task was added, and the message `Task <UUID> added` names the task. The position of a task is `@target`, with `@motion` for constant rates, or `@orbit` with orbital elements. The header keys are described in [INDIGO_AGENTS.md](INDIGO_AGENTS.md#task-format). |
| AGENT_PLANNER_TASKS | text | no | task UUIDs | One item per task, named by its UUID, labelled with `@name` and sorted by `@created`: the task with its editable keys, the lines `@created`, `@state`, `@effective_duration`, `@reason` and `@last_event`, one `@execution` line per record, one line `@position <execution UUID> <ra> <dec>` per record with a position (J2000, predicted for the planned start of a `PLANNED` record, otherwise the position its script got) and the body. Writing an item replaces the task's editable keys and body; the records and the read-only lines are never taken from a request. Writing an item empty, or with blanks only, deletes the task; deleting a running task is refused with `task <UUID> is running`. An edit must keep `@kind`, and a `@task` line in it must name the edited item; an edit error is reported as `task <UUID>: line <n>: @<key>: <problem>`. A write that changes several items is applied as a whole or not at all, and a refusal publishes the current items again with Alert. Adding or deleting a task redefines the property, which may have no items. |
| AGENT_PLANNER_STATUS | text | yes | PHASE, REASON, PLAN, PLANNED_AT, NIGHT, LAST_UNSAFE | Agent state: `PHASE` (`IDLE`, `PLANNING`, `ESTIMATING` while planning waits for an estimate, and during `EXECUTE_PLAN` `STARTING`, `WAITING`, `STANDBY` while waiting in standby, `RUNNING`, `HOOK` while a hook runs, `PAUSED`, `UNSAFE_HOLD`, `STOPPING` while a `STOP` lets the running execution or hook finish, `STOPPING_SEQUENCE` while the stopping procedure of an abort, an urgent or an unsafe interruption waits for idle agents), `REASON` why nothing runs (`no tasks`, `estimating duration`, `another sequence is running`, `<execution UUID> starts at HH:MM UTC, as planned`, `<task UUID> would be interrupted by urgent task <UUID> at HH:MM UTC` while an ordinary task could run but would not end by a predictable urgent start, `nothing can run before <horizon end>`, `paused`, `stopping the running sequence`, `unsafe conditions`, `no safety information, treated as unsafe`, `unsafe hold ends in <n> min`, or that automatic saving is suspended), `PLAN` `VALID`, `DIRTY` after a change since the last planning run, `STALE` when a planned record's latest start has passed while no process runs, or `FAILED: <reason>` after a planning run that failed, `PLANNED_AT` the time of the last successful planning run, `NIGHT` `<start> <end>` of the planner night of that run, `LAST_UNSAFE` the time an unsafe report began or ended last, empty before the first one. A change that adds a task or a record is published in `AGENT_PLANNER_TASKS` first and then here; a change that removes one is published here first. A planning run publishes all its task changes in one update of `AGENT_PLANNER_TASKS`; when it removes records it publishes the status before that update and again after it. |
| AGENT_PLANNER_TASK_PROGRESS | number | yes | PROGRESS | Progress of the record of the planner that runs, an execution, an urgent execution or a hook: Busy while it runs, also while it is paused, Ok with 0 when nothing runs. PROGRESS = min(99, 100 × elapsed / expected) in whole percent, where elapsed is the time since its start without the time it was paused by `AGENT_PAUSE_PROCESS` and expected the duration it was dispatched with, its `@effective_duration` at the dispatch (set, measured, estimated or the default 60 min); a run longer than expected stays at 99 until it ends; the progress is only as good as that duration. Published only when the percent or the state changes. |
| AGENT_PLANNER_SETTINGS | number | no | MIN_ALTITUDE, MAX_ALTITUDE, NIGHT_START_OFFSET, NIGHT_END_OFFSET, FLIP_PENALTY, FRAME_OVERHEAD, OPERATION_OVERHEAD, SAFE_DELAY, IDLE_DELAY, SLIP_TOLERANCE, CHECK_INTERVAL, START_TIMEOUT, STOP_TIMEOUT | Saved with the configuration: global minimum and maximum altitude in degrees (0 to 90, defaults 20 and 90; a change with the minimum at or above the maximum is refused with Alert), night start and end offsets in minutes (−240 to 240, default 0), meridian flip penalty in minutes of full-quality imaging per expected flip, used by ALTITUDE (0 to 120, default 10), per-frame and per-operation estimate overheads in seconds (0 to 600, default 10; 0 to 3600, default 5; an operation is an unpark, a dome unpark or a guiding start, the slow steps have their own durations in AGENT_PLANNER_OPERATION_DURATIONS), safe delay and idle delay in minutes (0 to 1440, defaults 10 and 30; the time without an unsafe report before the unsafe hold ends, and the time without a start before `IDLE` runs), slip tolerance in minutes (0 to 120, default 5), check interval in seconds (1 to 3600, default 30), start timeout in seconds (5 to 600, default 30) and stop timeout in seconds (1 to 3600, default 60). |
| AGENT_PLANNER_OPERATION_DURATIONS | number | no | FOCUS, PRECISE_GOTO, SLEW, SYNC_CENTER, PARK, HOME, DOME_SLEW, DOME_PARK, DOME_OPEN, DOME_CLOSE, CALIBRATE_GUIDING, COOLER, FILTER_CHANGE, ROTATOR_GOTO | Saved with the configuration: the approximate average duration in seconds, 0 to 3600, of each slow step of a body for the duration estimate, user-set and not learnt from runs: `focus()` and `focus_ignore_failure()` (default 180), `precise_goto()` (150), `slew()` (120), `sync_center()` (30), mount `park()` (120) and `home()` (120), `dome_slew()` (180), `dome_park()` (180), `dome_open()` (60), `dome_close()` (60), `calibrate_guiding()` (180), `enable_cooler()` (300), `select_filter()` (5) and `set_rotator_angle()` (60). A change applies at once to every known estimate; `RESET` returns them to the defaults. |

`AGENT_PROCESS_FEATURES`, `AGENT_PLANNER_SETTINGS`, `AGENT_PLANNER_OPERATION_DURATIONS` and every task are saved in the device configuration file after every change, the tasks as replayed `AGENT_PLANNER_ADD_TASK` requests in `@created` order whose text adds the store-only lines `@record` (one per record) and `@estimate`; `AGENT_PLANNER_TASKS` itself is not saved. Only a request of the configuration restore, recognised by the in-process client `CONFIG_READER` while `CONFIG` is Busy, may carry `@created`, `@last_event`, `@execution`, `@position`, `@record` and `@estimate`; for every other client the read-only lines are ignored and the store-only lines are rejected. A stored task that is refused when the configuration is restored is reported with its UUID and kept verbatim, and is saved again at the end of the file; after a restore that ended with Alert, automatic saving is suspended until `CONFIG.SAVE`. `CONFIG.LOAD` replaces the task list and is refused while a task is running, `CONFIG.REMOVE` keeps the tasks in memory, and the selected `PROFILE` chooses the file. Trailing white space of a task body is dropped, because the XML adapters trim it from every text value.

Duration estimates and dispatches run as scripts through `AGENT_SCRIPTING_RUN_SCRIPT` of the related Scripting Agent, one estimate at a time, at ADD, at a body edit, at an edit of a task with a script error or a failed estimate, after the configuration restore, and, for estimates that failed because of the environment, when a Scripting Agent appears. The script loads the embedded `Sequencer.js` into an idle sequencer, defines the global `planner_task` and evaluates the body in global scope: `task` the task UUID, `execution` the execution UUID (empty for an estimate), `name` the `@name` or, when it is empty, the task UUID, `run` the ordinal of the execution among the task's records from 1 (for an estimate the number of records plus 1), `estimate` true for an estimate, and `ra` (hours) and `dec` (degrees) the J2000 `@target` or the position of the `@orbit` at the start, defined only with one of them, and `ra_rate`, `dec_rate` and `rate_unit` (`s`, `min` or `h`) the rates of `@motion` or of the `@orbit` at the start; an estimate restores the previous `planner_task` when it ends; an estimate replaces `Sequence.prototype.start()` by `estimate()`, and its duration is exposure + frames × `FRAME_OVERHEAD` + Σ count × duration of each slow step type of `AGENT_PLANNER_OPERATION_DURATIONS` + operations × `OPERATION_OVERHEAD` + waits, the default of 60 min for steps of unknown length, without an answer within 10 s or without the embedded library, and a body that throws or starts no sequence is a script error that keeps the task from the plan. The script makes the Scripting Agent define `AGENT_PLANNER_DISPATCH` (text, read-only, items `OWNER`, `TOKEN`, `RUN` (the execution whose sequence runs, also after the answer of an estimate), `KIND`, `RESULT`, `WARNING`, `EXPOSURE`, `FRAMES`, `OPERATIONS`, `WAITS`, `UNKNOWN`, `SUPPORTED` and the counts of the slow steps `FOCUS`, `PRECISE_GOTO`, `SLEW`, `SYNC_CENTER`, `PARK`, `HOME`, `DOME_SLEW`, `DOME_PARK`, `DOME_OPEN`, `DOME_CLOSE`, `CALIBRATE_GUIDING`, `COOLER`, `FILTER_CHANGE`, `ROTATOR_GOTO`, 0 with a library whose `estimate()` has no per-type counts and counts its slow steps in `OPERATIONS`), through which it reports the result: `OWNER` the planner, `TOKEN` the execution UUID of a dispatch, `estimate:<task UUID>:<body hash>` of an estimate or `prepare:<process start>#<n>` of the start, `KIND` `run`, `estimate` or `prepare`, `RESULT` empty when the sequence started or the error that prevented it, `WARNING` an error after the start, the counts of `Sequence.prototype.estimate()` and `SUPPORTED` whether the library has it. The property outlives library reloads and planner restarts: after a restart a stored `RUNNING` record that `RUN` names while `SEQUENCE_STATE` is Busy is monitored until its sequence ends (in a property without `RUN`, defined by an earlier version of the planner, the record that `TOKEN` names with an empty `RESULT` and this planner as `OWNER`), otherwise it fails with `interrupted by planner restart, outcome unknown`. The planner observes `SEQUENCE_STATE`, `SEQUENCE_FAILURE`, `SEQUENCER_OWNER`, `AGENT_ABORT_PROCESS` and `MERIDIAN_FLIP` of the Scripting Agent, `AGENT_START_PROCESS` of the Imager, Guider, solver and Mount agents in use and `AGENT_AUX_SAFETY` of the related Auxiliary Agent. It sets `MOUNT_TRACK_RATE_OFFSET` of the Mount Agent, when the mount has it, to 0 after every run of a task or a hook, whatever ended it, and starts the next run only when the property is not Busy and the offset is 0 (`UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks wait at most 5 s; an offset not cleared within `STOP_TIMEOUT` ends `EXECUTE_PLAN` with Alert); it never changes the offset while a sequence of another client runs or another client owns the sequencer. It sets nothing on the Imager Agent and restores nothing after a run: no object name, FITS keyword or folder. A task or hook body labels its data with its own `Sequencer.js` steps `set_object_name()`, `set_fits_header()`, `remove_fits_header()` and `set_subdirectory()`, for example `set_fits_header("PLEXEC", "'" + planner_task.execution + "'")` with the quotes a FITS string value needs, and a change it makes stays for the next execution unless the body resets it; the storage root (`set_directory()`, which warns when it changes the root while the planner owns the sequencer) is typically set once in a `STARTUP` hook.

Urgent tasks (`@kind urgent`) are never planned, but both strategies keep the time of their predictable runs free: the starts are forecast from the duration, window, constraints, `@executions` spacing and retry delay of every urgent task that can run, and an ordinary execution is planned and dispatched only when it ends by the next such start (an exact fit is allowed); the check is repeated at the dispatch, a shorter execution that fits is preferred, and an execution that finds no other time gets the `@reason` `would be interrupted by urgent task <UUID> at HH:MM UTC`. `@interrupt` applies to work already running at an urgent start. During `EXECUTE_PLAN`, and not while paused, in the unsafe hold or during the execution a `STOP` lets finish, the first eligible one by `@priority` and the further criteria of planning runs ahead of the plan: it is enabled, has outstanding executions, its retry delay and `@executions` spacing have passed, its duration is known and its window and constraints hold for the whole run. Its record is created at the dispatch, or a recorded `UNPLANNED` one is taken again. With `@interrupt after_current` (default) the running execution or hook finishes first; with `abort_current` an ordinary execution is aborted and returns to `UNPLANNED` with its UUID, no retry consumed and `interrupted by urgent task <UUID>`, and a foreign sequence is aborted too (`A sequence started by hand was aborted for urgent task <UUID>`). An urgent task or a hook is never interrupted, and a submission while `EXECUTE_PLAN` does not run is answered with `Urgent task queued, but EXECUTE_PLAN is not running`.

Hooks (`@kind hook`) serve the triggers of their `@trigger` line, and only during `EXECUTE_PLAN`; a hook without it is inert with `@reason` `no trigger`, and a disabled one is skipped with `<TRIGGER> hook <UUID> is disabled`. `STARTUP` runs before any work, `SHUTDOWN` before an end as above, `NIGHT_START` once per planner night when the night has planned work (at a start during the night right after `STARTUP`; without work it is skipped with `No task can run tonight, the night start hook is skipped` and runs if work appears), `NIGHT_END` when a night in which `NIGHT_START` occurred ends, `IDLE` once per idle period `IDLE_DELAY` after the last start, night hook or the start, not while the next planned or predictable urgent start is within `IDLE_DELAY` and not in standby, `RESUME` before an ordinary or urgent dispatch in standby, the summed `@duration` of its hooks ahead of the planned start (in standby that time also counts before the start of a predictable urgent task), `UNSAFE` once per unsafe hold after the work was stopped, and `SAFE` when the hold ends during a night with work. Standby starts when `IDLE` or `NIGHT_END` hooks run and ends when `NIGHT_START`, `RESUME` or `SAFE` hooks succeed or work starts. All enabled hooks of an occurrence run one after the other in `@priority` order (higher first, as for ordinary tasks), then by `@created`, then UUID; a hook that also declares the next pending occurrence runs once for both. Occurrences run by precedence `UNSAFE`, `NIGHT_END`, `SHUTDOWN`, `SAFE`, `STARTUP`, `NIGHT_START`, `RESUME`, `IDLE`, at most one of each is pending, and `UNSAFE` cancels pending `SAFE`, `STARTUP`, `NIGHT_START`, `RESUME` and `IDLE`. Hooks never interrupt a running execution, get no duration estimate, and have no retries: each run is a new record whose description names its triggers, `FAILED` with `<triggers>: <reason>`, and the last 16 ended records of a hook are kept. A failure of `NIGHT_END` or `IDLE` is only reported; a failure of any other trigger skips the remaining hooks of the occurrence, runs `SHUTDOWN` and ends the process Alert `The <triggers> hook <UUID> failed` (a failing `SHUTDOWN` ends it Alert at once, and after a `STOP` the process ends Alert without `SHUTDOWN`). The `@duration` of the enabled `NIGHT_START` and `NIGHT_END` hooks is reserved at the night boundaries by planning.

A hook with the trigger `DEFAULTS` holds the task defaults, a common equipment setup. `DEFAULTS` is not an event: the hook never runs for it and gets no record; its body builds a sequence that `prepend_defaults()` of `Sequencer.js` puts in front of the body of every ordinary and urgent execution, also of repeats and retries, unless the task has `@defaults no` (a key of ordinary and urgent tasks, default `yes`, written only when `no`). The first enabled one by `@priority`, `@created` and UUID is used, the others show the `@reason` `defaults not used: task <UUID> provides them`. Hooks and estimates never get the defaults, and no duration counts them. `check_defaults()` validates them through the estimate channel (at most 10 s) when the hook is added or its body edited, after the configuration restore and when a Scripting Agent is related; the result is not stored. Invalid ones get the `@reason` `invalid defaults: <reason>` and the message `The task defaults <UUID> are invalid: <reason>`, which also refuses `EXECUTE_PLAN`; when they become invalid during the process, the runs go on without them, each with a message. A run that needs the defaults waits for a pending validation with `REASON` `validating the task defaults`. After a validation without an answer the run checks them itself; when they are invalid it goes on without them, with a message and without using a retry, and the setup becomes invalid as after a validation. With a library that does not support them it runs without them and reports it. `RESET` keeps the setup.

The unsafe hold starts at every unsafe report during `EXECUTE_PLAN`: `UNSAFE`, or `MISSING` unless `MISSING_SAFETY_IS_SAFE` is on, which counts as an unsafe report only after the light was Ok or Alert once since the attach. A running ordinary or urgent execution is aborted and returns to `UNPLANNED` with its UUID, no retry consumed and `interrupted: unsafe`; a running hook other than `SHUTDOWN`, `NIGHT_END` and `UNSAFE` is aborted and recorded `UNPLANNED` with `<triggers>: aborted: unsafe`, which is no failure (an aborted `STARTUP` runs again after the hold, an aborted `NIGHT_START` does not); and a foreign sequence that runs at that moment is aborted with `A sequence started by hand was aborted by unsafe conditions`, while one started during the hold is left alone. In the hold only `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks start; `STOP`, `ABORT`, `PAUSE_WAIT` and the automatic stop work as usual. The hold ends at the first decision after the conditions have been safe for `SAFE_DELAY` without a report: its end makes the plan dirty, also when nothing was interrupted, and with `AUTO_RESCHEDULE` on the plan is planned first; then `STARTUP` runs when it has not run yet, `SAFE` during a night with work, otherwise the executor continues in standby. Outside `EXECUTE_PLAN` the safety is only published.

Sources: `indigo_drivers/agent_planner/indigo_agent_planner.c`, `indigo_drivers/agent_planner/indigo_agent_planner_task.c`, `indigo_drivers/agent_planner/indigo_agent_planner_sky.c`, `indigo_drivers/agent_planner/indigo_agent_planner_plan.c`, `indigo_drivers/agent_planner/indigo_agent_planner_exec.c`, `indigo_drivers/agent_planner/indigo_agent_planner_internal.h`, `indigo_drivers/agent_planner/indigo_agent_planner.h`. The use of the agent and the task format are described in [INDIGO_AGENTS.md](INDIGO_AGENTS.md#planner-agent).

### Plate solver agents

For native solving, hints, WCS output and index setup, see the [native INDIGO solver reference](../indigo_drivers/agent_platesolver/doc/PLATESOLVER.md).

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| FILTER_RELATED_AGENT_LIST | switch | no | agent name | Exposes the common related-agent selector. |
| AGENT_PLATESOLVER_USE_INDEX | switch | no | dynamic index names | Index selection shared by plate solver implementations. |
| AGENT_PLATESOLVER_HINTS | number | no | RADIUS, RA, DEC, EPOCH, SCALE, PARITY, DOWNSAMPLE, DEPTH, CPULIMIT | Solver hints. |
| AGENT_PLATESOLVER_WCS | number | yes | STATE, RA, DEC, EPOCH, ANGLE, WIDTH, HEIGHT, SCALE, PARITY, INDEX | WCS result. |
| AGENT_PLATESOLVER_SYNC | switch | no | DISABLED, SYNC, CENTER, CALCULATE_PA_ERROR, RECALCULATE_PA_ERROR | Obsolete sync/center mode property retained for compatibility. |
| AGENT_START_PROCESS | switch | no | SOLVE, SYNC, CENTER, PRECISE_GOTO, CALCULATE_PA_ERROR, RECALCULATE_PA_ERROR, RESET | Plate solver start/reset commands. |
| AGENT_ABORT_PROCESS | switch | no | ABORT | Abort active plate solving process. |
| AGENT_PLATESOLVER_SOLVE_IMAGES | switch | no | ENABLED, DISABLED | Enable or disable solving incoming images. |
| AGENT_PLATESOLVER_EXPOSURE | number | no | EXPOSURE | Exposure used by plate solver capture flows. |
| AGENT_PLATESOLVER_FILTER | switch | no | CURRENT, dynamic filter slots | Filter for the frames the solver captures through the related Imager Agent: CURRENT (default) leaves the wheel alone, the other items mirror the slots of the Imager Agent's `AGENT_WHEEL_FILTER`. Each exposure of a process selects the filter and the wheel returns to the previous one when the frame arrives, on failure and on abort. |
| AGENT_PLATESOLVER_PA_SETTINGS | number | no | EXPOSURE, HA_MOVE, COMPENSATE_REFRACTION | Polar-alignment settings. |
| AGENT_PLATESOLVER_PA_STATE | number | yes | STATE, DEC_DRIFT_2, DEC_DRIFT_3, TARGET_RA, TARGET_DEC, CURRENT_RA, CURRENT_DEC, ALT_POLAR_ERROR, AZ_POLAR_ERROR, ALT_CORRECTION_UP, AZ_CORRECTION_CW, POLAR_ERROR, ACCURACY_WARNING | Polar-alignment state and correction values. |
| AGENT_PLATESOLVER_GOTO_SETTINGS | number | no | RA, DEC | Target coordinates for solver-assisted goto. |
| AGENT_PLATESOLVER_MOUNT_SETTLE_TIME | number | no | SETTLE_TIME | Settle time after mount motion. |
| AGENT_PLATESOLVER_ABORT | switch | no | ABORT | Obsolete abort property retained for compatibility. |
| AGENT_PLATESOLVER_IMAGE | blob | no | IMAGE | Input image for solving. |
| AGENT_PLATESOLVER_IMAGE_OUTPUT | blob | yes | IMAGE | Solver output image. |
| CCD_PREVIEW, CCD_PREVIEW_IMAGE, CCD_JPEG_SETTINGS, CCD_JPEG_STRETCH_PRESETS | mixed | mixed | see CCD property sections | Reuses CCD preview and JPEG properties for plate-solver image preview. |

Source: `indigo_libs/indigo_platesolver.c`; used by `indigo_drivers/agent_platesolver/indigo_agent_platesolver.c` and `indigo_drivers/agent_astrometry/indigo_agent_astrometry.c`.

### Platesolver Agent

The [native INDIGO solver reference](../indigo_drivers/agent_platesolver/doc/PLATESOLVER.md) describes the native index format and management workflow.

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| X_AGENT_SOLVER_INDEX | switch | no | INDEX_00_2DEG_GAIA, INDEX_00_5DEG_GAIA, INDEX_01DEG_TYC2, INDEX_02DEG_TYC2, INDEX_05DEG_TYC2, INDEX_10DEG_TYC2, INDEX_20DEG_TYC2 | Installed quad index management (Gaia DR3 for the 0.2° and 0.5° scales, Tycho-2 for the others), selecting an item downloads the `index-<scale>deg-gaia.isix` or `index-<scale>deg-tyc2.isix` file (scale zero padded, for example `index-05deg-tyc2.isix`), clearing it deletes the file. Also updates `AGENT_PLATESOLVER_USE_INDEX`. |

Source: `indigo_drivers/agent_platesolver/indigo_agent_platesolver.c`.

### Scheduler agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| AGENT_SCHEDULER_ADD_TASK | text | no | TASK, STATUS | Upload a task: a `// @key value` header followed by a `Sequencer.js` body, at most 16 KiB; at most 1024 tasks, counting hook tasks and pending urgent tasks. The agent gives the task a task ID, never reused, and answers `Task #<id> '<name>' added`; a name starting with `#` is refused. `STATUS` is used only when the configuration is restored. |
| AGENT_SCHEDULER_TASK_%d | text | no | TASK | Dynamic property created for each stored task, named by its task ID and labelled with the task name; `TASK` holds the text exactly as uploaded; writing it edits the task, and `@enabled yes\|no` in its header is the only way to enable or disable a task. Busy from the upload, the restore and every accepted edit or reset of a script error until the duration estimate of the text arrives, then Ok, or Alert with the script error message; Busy while no Scripting Agent is present. |
| AGENT_SCHEDULER_DELETE_TASK | text | no | NAME | Delete a stored or urgent task, named by `#<id>` or by its name, aborting it when it runs. A task named by an AGENT_SCHEDULER_HOOKS item, DEFAULTS included, is not deleted (Alert). |
| AGENT_SCHEDULER_URGENT_TASK | text | no | TASK | Submit a task as urgent; it is not stored. While the project time accounting is on, an urgent task that the accounting keeps from starting is accepted with the warning `Urgent task '<name>' accepted, it is deferred: <reason>`. |
| AGENT_SCHEDULER_TASKS | text | yes | HEADER, %d | The task list, a text table: HEADER is `ID \| NAME \| STATE \| FLAGS \| PRIORITY \| RUNS \| RETRIES \| DURATION \| NEXT \| LAST \| TARGET_TYPE \| REASON`; while AGENT_SCHEDULER_ACCOUNTING is `ENABLED` a `PROJECT` column stands before `REASON` (`... \| TARGET_TYPE \| PROJECT \| REASON`), the `@project` text with each `\|` shown as `/`, `-` for none and for a hook; then one item per task in task ID order, named by the task ID and labelled `#<ID>`, whose value is the row of the task, columns joined by ` \| `, `-` for an empty column. STATE is the state of the task (`RUNNING`, `RETRY`, `REPEAT`, `DONE`, `FAILED`, `EXPIRED`, `ABORTED`), and for a task waiting to run the first that applies of `DISABLED`, `ERROR` (script error), `UNREACHABLE`, `HOOK`, `DEFERRED` (the project time accounting keeps it from starting), `PLANNED` (it has a next run in AGENT_SCHEDULER_PLAN), `UNPLANNED` (no run in the latest plan) and `QUEUED` (no plan has taken it yet); FLAGS lists, separated by commas, `disabled` (`@enabled no`), `script error`, `unreachable` (the target can never stand within the altitude limits of AGENT_SCHEDULER_SETTINGS), `hook` (named as a hook, also as the task defaults by DEFAULTS of AGENT_SCHEDULER_HOOKS, or `@priority hook`), `unplanned` (could run but has no run in AGENT_SCHEDULER_PLAN), the block of a deferred task, never with `unplanned` (`no project`, `unknown project`, `project expired`, `quota exhausted`, `no semester`, `semester ended`), and `no defaults` (a task with `@defaults no`, which runs without the task defaults). PRIORITY is the priority, `urgent`, `hook startup` etc., `hook defaults` for the task defaults that no hook names, or `hook`; RUNS `<done>/<repeat>` and RETRIES the retries left (`-` for a hook); DURATION the duration and its source; NEXT the planned start of the next run (ISO 8601 UTC) and LAST the ID and state of the latest finished run in AGENT_SCHEDULER_HISTORY; TARGET_TYPE `radec` for a task with `@target`, `orbit` for one with `@orbit`, `-` for a task without a target and for a hook. REASON, the last column, is filled only for an unreachable, deferred or unplanned task, in this order, and for a task whose constraints fail now (the first failing check of its last selection or plan, a sky reason that holds now and fails later in the run followed by ` before the end of the run`, or `would be interrupted by <urgent task> at HH:MM UTC` for a task held back because an urgent task starts before its run would end); the running task shows `paused` while the scheduler is paused; the reason of a deferred task is `no project given, the accounting runs only tasks of known projects`, `project '<name>' is not known`, `project '<name>' has expired, it has no quota in semester '<semester>'`, `project '<name>' quota exhausted (<REMAINING>)`, `project '<name>' is not known, it begins with semester '<next>'` (a project only of the queued next semester), `no semester start set`, `semester starts at <ISO>`, `semester ended at <ISO>` or `semester ends at <ISO>, before the run can finish`; an unplanned task whose run would end after END gets `semester ends at <ISO>, before the run can finish; semester '<next>' follows at <ISO>` while a next semester is queued, and no run of the next semester is planned before the switch. A deferred task does not change the state of the property. The property is Alert while a task is `FAILED`, `EXPIRED`, has a script error or is unreachable, Busy while a task or a hook runs, Ok otherwise. Defined again only when a task is added or deleted, otherwise updated in place. |
| AGENT_SCHEDULER_RESET_TASK | text | no | NAME | Reset a stored or urgent task, named by `#<id>` or by its name: waiting to run again, run and retry counters cleared, script error estimated again; a running task is not reset (Alert). NAME is emptied after each request; Alert `Task '<name>' not found` when nothing matches. |
| AGENT_SCHEDULER_TASK_COMMAND | switch | no | RESET_ALL, DELETE_ALL | Commands for all tasks: RESET_ALL resets every task but a running one, DELETE_ALL (scheduler stopped, hook tasks and `@priority hook` tasks kept) deletes them; both carry `warn_on_set` hints. Score ties go to the lower task ID. |
| AGENT_START_PROCESS | switch | no | START | START starts scheduling; START during a graceful stop cancels it. Busy with START on while the scheduler runs, also while a graceful stop is on its way; START off with Ok, or Alert after an abort or a failure, once it has stopped. START of a stopped scheduler is refused with Alert and a message listing the hooks while an AGENT_SCHEDULER_HOOKS item names no task or the task defaults are invalid. |
| AGENT_ABORT_PROCESS | switch | no | ABORT, GRACEFUL_STOP, ABORT_TASK | Standard abort property with the scheduler-specific `GRACEFUL_STOP` and `ABORT_TASK` items, at most one on. `ABORT` aborts the running task and stops the scheduler after the SHUTDOWN hook; it goes off when handled, Busy until the scheduler has stopped, then Ok; Ok at once when the scheduler is stopped. `GRACEFUL_STOP` stops the scheduler after the running task and the SHUTDOWN hook; Busy with GRACEFUL_STOP on while the graceful stop is on its way, GRACEFUL_STOP off with Ok once the scheduler has stopped or START cancelled it; ABORT takes it over; ignored while the scheduler is stopped, an ABORT or the stop after a failed hook is on its way. `ABORT_TASK` aborts only the running task, which becomes ABORTED and is not selected until a reset or an edit, while the scheduler goes on; Busy until the task's sequence has stopped, then Ok; Alert with a message when no task of the scheduler runs, a hook runs, during the unsafe hold or while the task is already being stopped. ABORT wins over ABORT_TASK. ABORT_TASK during a graceful stop aborts the task, the property stays Busy with GRACEFUL_STOP on until the scheduler has stopped. |
| AGENT_PAUSE_PROCESS | switch | no | PAUSE_WAIT | Pauses the scheduler from START to the stop, Busy with PAUSE_WAIT on while paused, Ok with it off; not saved, cleared when the scheduler stops, and turning it on while the scheduler is stopped is refused with Alert. While paused no task, urgent task or STARTUP, NIGHT_START, RESUME, IDLE or SAFE hook starts; the UNSAFE, NIGHT_END and SHUTDOWN hooks start and are never paused, and the safety evaluation and the unsafe hold keep working, the hold may abort a paused run and ends only after the pause. A running task or hook is paused through the Scripting Agent's `AGENT_PAUSE_PROCESS.PAUSE_WAIT`, before the next operation of its sequence, and turning it off resumes the same run; CURRENT.REASON and the task's REASON show `paused`. A sequence that ends during the pause is recorded and the scheduler stays paused; GRACEFUL_STOP waits for a paused run until the pause is released, ABORT aborts it. |
| AGENT_SCHEDULER_STATE | number | yes | DONE, FAILED, URGENT_DONE, URGENT_FAILED, TOTAL | Task counters: DONE and FAILED count the tasks of the list, URGENT_DONE and URGENT_FAILED the one-off urgent tasks that finished and left it (saved in AGENT_SCHEDULER_RESTORE_STATE and reset by AGENT_SCHEDULER_CLEAR_HISTORY), TOTAL the tasks of the list; the state is Idle before the first start, Busy while scheduling (also during the unsafe hold and a postponed start), Ok after the scheduler stopped and Alert after an abort (also while stopped), a failed startup, night start, resume, unsafe, safe or shutdown hook, or a stop timeout. |
| AGENT_SCHEDULER_CURRENT | text | yes | CURRENT, REASON, STATE | CURRENT is the run in progress, its run ID and task name (`#42.2 Orion Nebula`), empty when nothing runs; REASON is why nothing runs, including the unsafe hold (`unsafe conditions`, `no safety information, treated as unsafe`, `unsafe hold ends in <n> min`) and the wait for the validation of the task defaults (`validating the restore defaults task`); while the tasks only wait for their constraints, or the VISIBILITY plan waits, REASON names the next planned run, `<task> starts at HH:MM UTC, as planned`, or is `no task can run tonight`; `all tasks deferred by accounting` after the scheduler stopped because only tasks deferred by the project time accounting were left; while every task that could start would last beyond the start of an urgent task, it is `<task> would be interrupted by <urgent task> at HH:MM UTC`. STATE (label `Scheduler state`) is a fixed value, the first that applies of `IDLE` (not started), `STOPPING` (a stop requested waits for the running task or runs the SHUTDOWN hook, or a running sequence is being stopped), `PAUSED` (AGENT_PAUSE_PROCESS), `STARTING` (a task or hook is being started, or the start waits for the Scripting Agent or Sequencer.js), `RUNNING` (a task or urgent task runs), `HOOK` (a hook task runs), `UNSAFE_HOLD` (the unsafe hold or a postponed start, nothing runs), `STANDBY` (nothing runs, the equipment is in standby after the IDLE or NIGHT_END hook or an unsafe hold ended without the SAFE hook) and `WAITING` (started, nothing runs otherwise). The three items are published together, only when one of them changes. |
| AGENT_SCHEDULER_TASK_PROGRESS | number | yes | PROGRESS | Progress of the run in progress, a task or a hook: Busy while it runs, Ok with 0 when nothing runs. PROGRESS = min(99, 100 × elapsed / expected) in whole percent, where elapsed is the time since its start without the time it was paused by AGENT_PAUSE_PROCESS and expected its expected duration, the task's DURATION of the task list (set, measured, estimated or the default 60 min); a run longer than expected stays at 99 until it ends; the progress is only as good as the task's duration estimate or measurement. Published only when the percent or the state changes. |
| AGENT_SCHEDULER_SETTINGS | number | no | IDLE_CHECK_INTERVAL, STOP_TIMEOUT, START_TIMEOUT, SETTING_WEIGHT, ALTITUDE_WEIGHT, VISIBILITY_FLIP_PENALTY, IDLE_HOOK_DELAY, NIGHT_START_OFFSET, NIGHT_END_OFFSET, SAFE_DELAY, MIN_ALTITUDE, MAX_ALTITUDE, LOOKAHEAD_WEIGHT, LOOKAHEAD_NIGHTS, CONDITIONS_HOLD, CONDITIONS_STALE | Check interval, stop and start timeouts in seconds, the score weights, both used by COMPACT and under VISIBILITY only for the starting plan and fallbacks (the altitude weight applies to the altitude relative to the target's culmination), the meridian flip penalty of the best visibility (VISIBILITY) plan only, in minutes of full-quality imaging given up to avoid one flip (0 to 120, default 10, 0 = off; ignored under COMPACT and while MERIDIAN_FLIP.ENABLED of the Scripting Agent is 0 or the property is missing), minutes without a task to start before the idle hook, the shifts of the night start and end in minutes (−240 to 240, negative is earlier), the minutes the safety must have been OK without interruption before the unsafe hold ends or a postponed start begins (0 to 1440, step 0.1, default 10), and the global minimum and maximum altitude in degrees of every task with `@target` (0 to 90, defaults 20 and 90 = no ceiling; the effective minimum is the larger of `MIN_ALTITUDE` and the task's `@altitude`; a change with the minimum at or above the maximum, compared after the values are clamped to 0 to 90, is rejected with Alert, also when restored from the configuration; a task whose target can never stand within the limits has the flag `unreachable` in AGENT_SCHEDULER_TASKS), and the lookahead: the weight of the score term `100 / runnable nights left` of a task with `@target` (0 to 4, default 1, 0 = off; used by COMPACT and, as quality points of every run of the task, by VISIBILITY; the class is compared before the score) and the nights over which the runnable nights are counted (1 to 60, default 30), counted on a 30-minute grid at the hourly sky rebuild, a site, altitude limit or LOOKAHEAD_NIGHTS change and a task upload or edit, and the measured sky conditions of `@transparency`, `@sky` and `@seeing`: the minutes a reading must meet a limit without interruption before it counts, before the night plan follows a change and before a run with `@conditions abort` is aborted (`CONDITIONS_HOLD`, 0 to 60, step 0.1, default 10), and the minutes after which a reading of `AUX_CLOUD` or `AUX_WEATHER` that is no longer valid counts as missing (`CONDITIONS_STALE`, 1 to 120, default 10). |
| AGENT_SCHEDULER_OPERATION_DURATIONS | number | no | FOCUS, PRECISE_GOTO, SLEW, SYNC_CENTER, PARK, HOME, DOME_SLEW, DOME_PARK, DOME_OPEN, DOME_CLOSE, CALIBRATE_GUIDING, COOLER, FILTER_CHANGE, ROTATOR_GOTO, FRAME_OVERHEAD, OPERATION_OVERHEAD | Approximate average duration in seconds, 0 to 3600, of each slow step of a task body for the duration estimate, user-set and saved with the configuration, not learnt from runs: `focus()` and `focus_ignore_failure()` (default 180), `precise_goto()` (70), `slew()` (60), `sync_center()` (30), mount `park()` (80) and `home()` (80), `dome_slew()` (180), `dome_park()` (180), `dome_open()` (60), `dome_close()` (60), `calibrate_guiding()` (180), `enable_cooler()` (300), `select_filter()` (5) and `set_rotator_angle()` (60), then the per-frame overhead FRAME_OVERHEAD (0 to 600, default 1) and the overhead of each operation that is not a slow step, an unpark, a dome unpark or a guiding start, OPERATION_OVERHEAD (default 1). The estimate is exposure + frames × FRAME_OVERHEAD + Σ count × duration of each slow step type + operations × OPERATION_OVERHEAD + waits; a change applies to the estimates made after it. |
| AGENT_SCHEDULER_DATA | switch | no | OBJECT, FITS, FOLDER, PROJECT | Relate the data to the task that produced it, any of many: `OBJECT` (default on) sets the Imager Agent `CCD_LOCAL_MODE.OBJECT` to the task name, `FITS` (default on) sets the FITS keywords `SCHTASK`, `SCHRUN` (run ID `#<task ID>.<run>`, the run number counting every start) and `SCHNIGHT` (session night date, as the `NIGHT` column of the history: the UTC date of the local mean solar time at the site longitude moved back by 12 hours) and, for the keys the task has, `OBSERVER`, `PI_NAME` and `PROPID` (`@observer`, `@pi`, `@project`), `FOLDER` (default off) saves each task in its own subfolder, `PROJECT` (default off, also when a saved configuration lacks it) in a subfolder named after its `@project`, both together in `<project>/<task>`, set in the Imager Agent `CCD_LOCAL_MODE.SUBDIR` below DIR, which the Imager Agent lists at most 4 levels deep; a task without `@project` has no project level; applied before every task run and reverted after it, when DIR, SUBDIR and OBJECT are put back as they were at the start. The `@folder` task header key overrides `FOLDER` for one task (`<project>/<name>` with `PROJECT`, `none` for no folder). A hook run is not labelled; only an explicit `@folder <name>` sets the folder for it, below the project folder as for a task. |
| AGENT_SCHEDULER_DATA_DIR | text | no | BASE | Parent subfolder of the task folders, relative to the Imager Agent `CCD_LOCAL_MODE.DIR`, with the placeholders of `CCD_LOCAL_MODE.SUBDIR` such as `scheduler/%N`; the folder of a task is `BASE/<name>`, `BASE/<project>` or `BASE/<project>/<name>` in SUBDIR, empty (default) puts the task folders directly below DIR. A relative value with a `.` or `..` folder or with `%nS`, `%I` or `%M` is refused with Alert. An absolute value, as an earlier version used, is still accepted when set (without these checks) and is converted to the part after DIR when it is below DIR; otherwise the task folder is set in DIR as before, with a warning, as also for a camera without SUBDIR. |
| AGENT_SCHEDULER_HOOKS | text | no | STARTUP, SHUTDOWN, NIGHT_START, NIGHT_END, IDLE, RESUME, UNSAFE, SAFE, DEFAULTS | Stored tasks, each named by `#<id>` or by its name, run when the scheduler starts, when it stops, when a night with work starts, when that night ends, once per idle period, before a task that starts after the idle or night end hook, once per unsafe hold after everything that ran was aborted, and when the unsafe hold ends in the night with work. DEFAULTS ("Restore defaults task") names the task whose setter steps go in front of the sequence of every scheduled task, unless the task has `@defaults no`; hooks never get them; empty means none. Runs that get the defaults wait until the Scripting Agent has validated their present text; while DEFAULTS is empty, names no task or a disabled one, or its text is invalid, the tasks run without defaults, which a message says for a missing name while the scheduler runs and for an invalid text. An item naming a task by its name follows a rename of that task. Any value is accepted; the property is Alert, with a message naming the hooks, while a non-empty item names no task or the task defaults are invalid (`The restore defaults task '<name>' is invalid: <reason>`), and Ok again once every item names a task and the defaults are valid. Naming hooks by `#<id>` is recommended: an ID never moves to another task, so a concurrent rename cannot break the item. |
| AGENT_SCHEDULER_NIGHT | switch | no | CIVIL, NAUTICAL, ASTRONOMICAL | Sun altitude that bounds the scheduler's night for the night hooks: below −6°, −12° (default) or −18°. Tasks keep their own `@twilight`. |
| AGENT_SCHEDULER_STRATEGY | switch | no | COMPACT, VISIBILITY | Scheduling strategy, one of many, saved with the configuration: `COMPACT` (default) starts the best eligible task at once and never leaves the equipment idle while a task can run, except to keep the start of an urgent task free; `VISIBILITY` plans the night with never fewer task runs than the COMPACT plan, dropping no COMPACT run of a higher priority class, and places them, on whole UTC minutes, where their mean altitude relative to the culmination, weighted by the run duration, is highest, then starts the plan's first run at its planned time; urgent tasks never wait. With both, a task that is not urgent starts only when it ends before the next known start of an urgent task. |
| AGENT_SCHEDULER_SAFETY_MISSING | switch | no | SAFE, UNSAFE | How missing safety information counts, one of many: the Auxiliary Agent or its `AGENT_AUX_SAFETY` is absent, or its `SAFE` light is Idle or Busy; `SAFE` (default) treats it as safe, `UNSAFE` holds the scheduler. Saved with the configuration. |
| AGENT_SCHEDULER_PLAN | text | yes | HEADER, NIGHT, ENTRIES | Forecast of the runs until the end of the night, assuming every run takes its duration and succeeds, a text table in the row format of AGENT_SCHEDULER_HISTORY (HEADER). NIGHT is `<night date> \| dusk <time> \| dawn <time> \| plan end <time>`, the scheduler's night of the plan and the end of the plan in ISO 8601 UTC, `-` for a time not known, empty before the first plan. ENTRIES is the running run, if any (STATE `RUNNING`), then the planned runs in start order (STATE `PLANNED`), with the run ID each gets when it is the next run of its task to start, `<done>/<repeat>` before the run, the expected QUALITY, TARGET_TYPE `radec` for `@target`, `orbit` for `@orbit` or `-` without a target and for a hook, TARGET `@target` or for `@orbit` the geocentric J2000 position at the planned start, the position the plan's limits use, and REASON `meridian flip` for a run expected to flip under the Scripting Agent's MERIDIAN_FLIP (both strategies). Only planned runs are listed, a task without a run is `UNPLANNED` with the flag `unplanned`, or shows `DISABLED`, `ERROR`, `UNREACHABLE`, `HOOK` or `DEFERRED`, in AGENT_SCHEDULER_TASKS. Updated in place, never defined again; a kept VISIBILITY plan is not sent again. |
| AGENT_SCHEDULER_TIMELINE | text | yes | HEADER, ENTRIES | A text table in the row format of AGENT_SCHEDULER_HISTORY (HEADER): ENTRIES are the finished runs and events of AGENT_SCHEDULER_HISTORY that ended inside AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW.HOURS, the active event (STATE `ACTIVE`, END equal to START until it ends), the running run and the planned runs of AGENT_SCHEDULER_PLAN, sorted by start, oldest first, so the running run and then the planned runs follow below the newest finished run; a run has the same row as in the history and the plan. Updated in place, never defined again; finished records leave it when their end leaves the window. |
| AGENT_SCHEDULER_HISTORY | text | yes | HEADER, ENTRIES | The newest AGENT_SCHEDULER_HISTORY_LENGTH finished runs and events, read from the end of the history log file at the configuration load and updated when a record ends; a new record at the length takes the place of the oldest. HEADER is `NIGHT \| START \| END \| ID \| NAME \| KIND \| PRIORITY \| STATE \| REPEAT \| QUALITY \| TARGET_TYPE \| TARGET \| REASON`; ENTRIES has one row per record in the order in which the records ended, oldest first, newest last, rows separated by a line feed, columns joined by ` \| `, `-` for an empty column, times in ISO 8601 UTC (`2026-12-01T18:02:15Z`), NIGHT the date of the evening, ID `#<task>.<run>` for a run or `E<n>` for an event (`hold`, `stopped`, and the instantaneous events `semester` of AGENT_SCHEDULER_SEMESTER_COMMAND.RESET and of the switch to a queued next semester (`semester '<next>' follows '<name>', <start> to <end\|open>, used time of <n> projects cleared, <r> quotas replaced, <c> quotas continued, <e> projects expired, <a> projects added`), `adjust` of an ADJUST of AGENT_SCHEDULER_PROJECT, `end` of the closing of a semester (`semester '<name>' ended at <ISO>, balances of <n> projects follow`) and one `balance` per project after it, in name order (`project '<project>' semester '<name>' closed: quota 20h00, used 3h15, remaining 16h45`)), TARGET_TYPE `radec` for `@target` or `orbit` for `@orbit` when the run started, kept when the task is edited or deleted, `-` for a hook, an event, a task without a target and a row of a log written before the column, TARGET the J2000 position given to the run in the `@target` notation (`07:32:24 +28:19:30`): `@target`, or for `@orbit` the topocentric position computed at the run start, `-` for a hook, an event, a task without a target and a row of a log written before the column; REASON is the last column and may contain ` \| `. While AGENT_SCHEDULER_ACCOUNTING is `ENABLED`, `PROJECT` and `CHARGE` stand before `REASON`: PROJECT is the project of a task run at its start (the stored spelling of a known project, otherwise the `@project` text with each `\|` written as `/`) and the adjusted project of an `adjust` event and of a `balance` event, `-` otherwise; CHARGE is the time charged to the project for a SUCCEEDED run, `<h>h<MM>`, and the signed adjustment of an `adjust` event (`+1h30`), `-` for every other row. The history log file gets a header line of the layout at each switch, and each row keeps the columns of its header line. AGENT_SCHEDULER_PLAN and AGENT_SCHEDULER_TIMELINE keep the layout without PROJECT and CHARGE. A client finds the columns by name in HEADER. |
| AGENT_SCHEDULER_HISTORY_LENGTH | number | no | LENGTH | The most finished runs and events shown in AGENT_SCHEDULER_HISTORY, 1 to 1024, default 256, saved with the configuration. It changes only what the history shows: the history log file keeps every row, and a longer length reads older rows from it again. |
| AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW | number | no | HOURS | Hours of history shown in AGENT_SCHEDULER_TIMELINE, the runs and events that ended within that many hours before now, −1 to 8760, default 16; −1 = all records of AGENT_SCHEDULER_HISTORY (at most AGENT_SCHEDULER_HISTORY_LENGTH), 0 = none. Saved with the configuration. |
| AGENT_SCHEDULER_CLEAR_HISTORY | switch | no | CLEAR | Empty the history log file at once to its header line, without a copy, and empty AGENT_SCHEDULER_HISTORY and the finished records of AGENT_SCHEDULER_TIMELINE; also resets the urgent counters of AGENT_SCHEDULER_STATE. The saved ID counters are kept, so no ID is given again unless the configuration is also removed. CLEAR carries a `warn_on_set` hint. Alert when the file cannot be written. |
| AGENT_SCHEDULER_ACCOUNTING | switch | no | ENABLED, DISABLED | Project time accounting, one of many, default `DISABLED`, saved with the configuration only while `ENABLED`. While enabled, a task that is not a hook, an urgent one included, starts only with a `@project` that names a known project of AGENT_SCHEDULER_PROJECT that has not expired and whose REMAINING (QUOTA − USED) is above 0, inside the semester of AGENT_SCHEDULER_SEMESTER (START set and not after now, END empty or not passed) and with a run that ends at or before END; the duration need not fit into REMAINING, so a run may overrun the quota and leave REMAINING below 0. Other tasks are `DEFERRED` in AGENT_SCHEDULER_TASKS and count as finished for the automatic stop. A SUCCEEDED task run is charged its run time without pauses to the project it had at its start; failed, preempted and aborted runs and hooks are free. A running task is never stopped by the accounting. The plans start the runs of a project only while its balance after the runs before them is above 0 (VISIBILITY: only sets of runs whose total less the shortest stays below the balance). While disabled the scheduler behaves as without the accounting. Message `Accounting enabled` or `Accounting disabled`. |
| AGENT_SCHEDULER_SEMESTER | text | no | NAME, START, END, NEXT_NAME, NEXT_START, NEXT_END | The semester of the accounting: NAME, 0 to 40 bytes without `\|` or control characters, not empty while START is set; START and END empty or `YYYY-MM-DDTHH:MM:SSZ`, END after START, empty END for an open semester. NEXT_NAME, NEXT_START and NEXT_END queue the next semester, which follows when END passes: all three empty for none; otherwise NEXT_NAME and NEXT_START are required, NEXT_NAME differs from NAME, NEXT_END is empty or after NEXT_START, NEXT_START is not before END, and the current semester needs a START and an END. Items missing from a request keep their values. Emptying the three items cancels the queue and discards the quotas of the next semester (`Next semester '<next>' cancelled, the next quotas of <n> projects were discarded`). A change that breaks these rules is refused with Alert (`Semester rejected: ...`) and the previous values are kept. A closed semester whose END is cleared or moved after now opens again and is closed again when the new END passes. Queuing a next semester while the current one is closed switches to it at once, also while AGENT_SCHEDULER_ACCOUNTING is `DISABLED`. Saved with the configuration while an item is not empty, with the three NEXT items only while a next semester is queued, so the configuration without a queue is as before them. Messages `Semester '<name>' <start> to <end\|open>` and `Semester '<name>' <start> to <end>, then '<next>' <next start> to <next end\|open>`. |
| AGENT_SCHEDULER_SEMESTER_COMMAND | switch | no | RESET, END | END ends the semester now: END becomes now unless it already passed, refused with Alert without START (`Semester end refused: no semester start set`) and before START (`Semester end refused: the semester starts at <ISO>`). The semester is closed by END at once, also while AGENT_SCHEDULER_ACCOUNTING is `DISABLED`, and when its END time passes while the accounting is `ENABLED`; a semester without START is never closed. Closing writes an `end` event and one `balance` event per project to the history and saves the configuration; a queued next semester then follows (the switch): its NAME, START and END take the place of the current ones, the projects with a quota of the next semester get it (an expired one is revived), a project without one keeps its quota when its CONTINUES is `yes`, otherwise it expires (QUOTA 0, STATE `expired`, its tasks `DEFERRED` with `project expired`), a project that has already expired stays expired and is not counted again, the projects only of the next semester are added with their TITLE and CONTINUES, USED of every project becomes 0, a `semester` event is written and the queue is emptied. While the accounting is `ENABLED`, closing and switch wait for a running task, whose run is charged first (a running hook does not block them; message `Semester '<name>' ended at <ISO>, the balances are written when task '<task>' ends[, then semester '<next>' follows]`). While the accounting is `DISABLED` a passing END closes and switches nothing; enabling it closes the semester with its END and switches then. A closed semester is closed only once (`Semester '<name>' already ended at <ISO>`). Messages `Semester '<name>' ended at <ISO>, the balances of <n> projects were written` and `Semester '<next>' <start> to <end> follows '<name>', <r> quotas replaced, <c> quotas continued, <e> projects expired, <a> projects added, the used time of <n> projects was cleared`. RESET starts a new semester: a semester that has begun and is not closed is closed first at now as above, USED of every project becomes 0, the quotas are kept and no project expires, START becomes now when it is empty or not after now, a `semester` event is written to the history and the configuration is saved. RESET is refused with Alert while a task runs (`Semester reset refused: task '<name>' is running`; a running hook does not block it), while END is set and not after now (`Semester reset refused: the semester ended at <ISO>, set a new END or clear it`) and while the semester has no NAME. RESET and END carry a `warn_on_set` hint. |
| AGENT_SCHEDULER_PROJECT | text | no | PROJECT, QUOTA, ADJUST, NOTE, USED, NEXT_QUOTA, TITLE, CONTINUES | Add or change a project; the items are emptied after each request. PROJECT, required, is the project ID assigned by the committee, the `@project` of the tasks; it is constant (no rename). It is trimmed and matched without regard to ASCII case, and a known project keeps its spelling. A new project, also a next-only one, needs a project ID of 1 to 56 ASCII letters, digits, dots and dashes (`2027A-001`, `P112.C-0034`), otherwise Alert `Project '<id>' rejected: a project ID is 1 to 56 ASCII letters, digits, dots and dashes`, so a task whose `@project` breaks the rule stays unknown. A project saved in the configuration with an ID outside the rule (1 to 56 FITS characters, a quote counting as two, without `\|` or control characters) still loads, with the log line `Project '<id>' does not follow the project ID rule (1 to 56 ASCII letters, digits, dots and dashes)`, and takes every change by its ID; at most 256 projects, the projects only of the queued next semester included (`Project rejected: at most 256 projects, the next semester included`). QUOTA is the quota in decimal hours, 0 to 100000, required for a new project, empty keeps it. ADJUST adds decimal hours to USED, −100000 to 100000 (negative is a refund), needs a NOTE of at most 511 bytes, must not make USED negative and writes an `adjust` event. USED (label `Used (configuration only)`) is taken only from the configuration restore, from a client it is ignored; the configuration keeps one copy of the property per project with QUOTA and USED in decimal hours, saved at once after a charge or an adjustment. NEXT_QUOTA, only while a next semester is queued (otherwise `Project '<name>' rejected: no next semester is queued`), is the quota of the project in the next semester in decimal hours, 0 to 100000, empty keeps it, `-` removes it (`Project '<id>' has no quota in the next semester, it continues with its quota` with CONTINUES `yes`, `Project '<id>' has no quota in the next semester, it expires at the switch` otherwise); a name that is not a project with a NEXT_QUOTA alone adds a project only of the next semester (a next-only project, `next` in AGENT_SCHEDULER_PROJECTS, which gets no ADJUST and whose tasks stay `DEFERRED` until the switch), and `-` deletes it; the configuration saves NEXT_QUOTA only for a project that has one. TITLE (label `Title (empty = keep, - = clear)`) is an optional descriptive title, trimmed, at most 127 bytes of UTF-8 without `\|` or control characters (otherwise `Project '<id>' rejected: TITLE has at most 127 bytes, without '\|' or control characters`), empty keeps it, `-` clears it; it may come with any other item or alone for a known or next-only project, is shown in AGENT_SCHEDULER_PROJECTS and is not written to the tasks, the FITS headers, the history or the messages. CONTINUES (label `Continues into the next semester (yes/no, empty = keep)`) takes `yes` or `no` without regard to case, default `no`, empty keeps it (otherwise `Project '<id>' rejected: CONTINUES must be 'yes' or 'no'`); a project with `yes` keeps its quota at the switch when it has no NEXT_QUOTA, a NEXT_QUOTA wins over it; it stays set until it is set to `no` and is carried through the switch. An expired project (QUOTA 0 after a switch without NEXT_QUOTA or CONTINUES) is revived by a QUOTA, and by a NEXT_QUOTA at the following switch; an ADJUST of it without a QUOTA is refused (`Project '<id>' rejected: it has expired, give it a QUOTA first`). The configuration saves TITLE only when it is set and CONTINUES `yes` only when it is set, and the restore-only item EXPIRED `yes` while a project has expired; EXPIRED is not published and is ignored from a client, and an item missing from the configuration keeps its value, so a configuration without these items loads as before them. Messages `Project '<id>' quota 20h00, used 3h15`, `Project '<id>' quota 20h00, used 3h15, next quota 25h00`, `Project '<id>' next quota 10h00`, `Project '<id>' deleted from the next semester`, `Project '<id>' title '<title>'`, `Project '<id>' title cleared` (a request that only changes the title) and `Project '<id>' adjusted by +1h30 (<note>), used 4h45 of 20h00`; a refused request is Alert with `Project ... rejected: <reason>`. |
| AGENT_SCHEDULER_DELETE_PROJECT | text | no | PROJECT | Delete a project, named without regard to ASCII case; its tasks become `DEFERRED` with `unknown project`, a run of it that is going on is not charged; its quota of the next semester is deleted with it (`Project '<name>' deleted, also from the next semester`), and a next-only project is deleted from the next semester (`Project '<name>' deleted from the next semester`). Alert `Project '<name>' not found` when nothing matches; PROJECT is emptied after each request. |
| AGENT_SCHEDULER_PROJECTS | text | yes | HEADER, %d | The projects, a text table: HEADER is `PROJECT \| TITLE \| QUOTA \| USED \| PLANNED \| REMAINING \| TASKS \| STATE \| CONTINUES`, then one item per project sorted by ID without regard to case, named by its position from 1 and labelled with the project ID, e.g. `2027A-001 \| M31 deep survey \| 20h00 \| 3h15 \| 2h00 \| 16h45 \| 4 \| active \| no`: TITLE the title, `-` for none, times as `<h>h<MM>` (REMAINING `-1h00` after an overrun), PLANNED the summed time of the project's runs in AGENT_SCHEDULER_PLAN, the running run included, TASKS the tasks that are not hooks whose `@project` names the project, STATE `expired` for a project that has expired at a switch, otherwise `active` while REMAINING is above 0 and `exhausted` otherwise, CONTINUES `yes` or `no`. While a next semester is queued the HEADER gets the column `NEXT` (`... \| CONTINUES \| NEXT`): the quota of the next semester, `continues` when the project keeps its quota, `expires` when it expires at the switch, `-` for a project that has already expired; the next-only projects are listed among the others with `-` for QUOTA, USED, PLANNED and REMAINING and STATE `next` (`2027A-014 \| Lunar occultations \| - \| - \| - \| - \| 2 \| next \| no \| 10h00`). A client finds the columns by name in HEADER. Always Ok; defined again only when a project is added or deleted. |
| AGENT_SCHEDULER_RESTORE_STATE | text | no | NEXT_TASK_ID, NEXT_EVENT_ID, URGENT_DONE, URGENT_FAILED, SAFETY, SEMESTER_CLOSED | Used only to restore the next free task and event IDs, the urgent counters, the safety state (`safe <ISO time>` or `unsafe <ISO time>` of the latest unsafe report) and whether the semester was closed (SEMESTER_CLOSED `yes`, saved only then) from the configuration; published empty, client changes are rejected. |
| AGENT_SCHEDULER_AGENTS | text | no | SCRIPTING, IMAGER, MOUNT, GUIDER, AUX, SOLVER | The agents the scheduler works with, saved with the configuration; defaults `Scripting Agent`, `Imager Agent`, `Mount Agent`, `Guider Agent`, `Auxiliary Agent` and an empty `SOLVER` (automatic choice by Sequencer.js). A value is the device name as the scheduler sees it, ` @ host` included, and must follow the convention of its role (`Imager Agent` or an additional instance such as `Imager Agent #2`, each also with ` @ ...`; the solver `Astrometry Agent`, `Platesolver Agent` or `ASTAP Agent` in the same way); only `SOLVER` may be empty and the agent need not be on the bus. A change that breaks these rules, or any change while the scheduler runs, is rejected with Alert and nothing is applied. |
| AGENT_SCHEDULER_SCRIPTING_AGENT_LIST | switch | no | device names | Selector of the scripting agents on the bus, at most one on: the configured one when it is listed; selecting an item writes its name into `AGENT_SCHEDULER_AGENTS.SCRIPTING`. Agents are recognised by the `INFO` property and their name, at most 16 per list; not saved. |
| AGENT_SCHEDULER_IMAGER_AGENT_LIST | switch | no | device names | Selector of the imager agents on the bus, as above, for `IMAGER`. |
| AGENT_SCHEDULER_MOUNT_AGENT_LIST | switch | no | device names | Selector of the mount agents on the bus, as above, for `MOUNT`. |
| AGENT_SCHEDULER_GUIDER_AGENT_LIST | switch | no | device names | Selector of the guider agents on the bus, as above, for `GUIDER`. |
| AGENT_SCHEDULER_AUX_AGENT_LIST | switch | no | device names | Selector of the auxiliary agents on the bus, as above, for `AUX`. |
| AGENT_SCHEDULER_SOLVER_AGENT_LIST | switch | no | AUTOMATIC, device names | Selector of the solver agents on the bus, as above, for `SOLVER`; `AUTOMATIC`, the first item, is on when `SOLVER` is empty and selecting it clears `SOLVER`. |

The agent also makes the Scripting Agent define `SCHEDULER_RESULT` (text, read-only, items `TOKEN`, `RESULT`, `MESSAGE`), through which the script that runs a task reports whether its body ran or failed, and `SCHEDULER_ESTIMATE` (number, read-only, items `TOKEN`, `SUPPORTED`, `EXPOSURE`, `FRAMES`, `OPERATIONS`, `WAITS`, `UNKNOWN` and the counts of the slow steps `FOCUS`, `PRECISE_GOTO`, `SLEW`, `SYNC_CENTER`, `PARK`, `HOME`, `DOME_SLEW`, `DOME_PARK`, `DOME_OPEN`, `DOME_CLOSE`, `CALIBRATE_GUIDING`, `COOLER`, `FILTER_CHANGE`, `ROTATOR_GOTO`, 0 with a `Sequencer.js` whose `estimate()` has no per-type counts), through which it reports the counts of `Sequence.prototype.estimate()`. It observes `AGENT_AUX_SAFETY` (light, item `SAFE`) of the Auxiliary Agent: an Alert light holds the scheduler, aborts what runs and runs the `UNSAFE` hook; the hold ends after `SAFE_DELAY` minutes of an Ok light. It also observes `AUX_CLOUD` and `SKY_BRIGHTNESS` and `SEEING` of `AUX_WEATHER` of the Auxiliary Agent for the measured sky conditions of the tasks (`@transparency`, `@sky`, `@seeing`); a property in Alert is stale and gives no reading. They decide only which task runs, never the unsafe hold. It takes the reason of a run whose sequence ended Alert from `SEQUENCE_FAILURE`, which `Sequencer.js` defines on the Scripting Agent, see below; a sequence aborted by hand has none. The observed agents (Scripting Agent, site of the Mount Agent, safety and sky conditions of the Auxiliary Agent, data context of the Imager Agent, guider and solver for the abort and the busy tracking) are those of `AGENT_SCHEDULER_AGENTS`. From START to the stop the scheduler owns the sequencer of the configured Scripting Agent and publishes itself and its agents in `SEQUENCER_OWNER`, see below; the solver whose busy state it tracks is the configured one, otherwise the one `SEQUENCER_OWNER.SOLVER` names.

Groups: `Agent` (`AGENT_START_PROCESS`, `AGENT_PAUSE_PROCESS`, `AGENT_ABORT_PROCESS`); `Scheduler` (`AGENT_SCHEDULER_STATE`, `CURRENT`, `TASK_PROGRESS`, `TASKS`, `ADD_TASK`, `URGENT_TASK`, `RESET_TASK`, `DELETE_TASK`, `TASK_COMMAND`, `PLAN`, `TIMELINE`, `TIMELINE_HISTORY_WINDOW`); `History` (`AGENT_SCHEDULER_HISTORY`, `HISTORY_LENGTH`, `CLEAR_HISTORY`); `Accounting` (`AGENT_SCHEDULER_ACCOUNTING`, `SEMESTER`, `SEMESTER_COMMAND`, `PROJECTS`, `PROJECT`, `DELETE_PROJECT`); `Settings` (`AGENT_SCHEDULER_SETTINGS`, `STRATEGY`, `NIGHT`, `OPERATION_DURATIONS`, `SAFETY_MISSING`, `DATA`, `DATA_DIR`, `HOOKS`); `Agents` (`AGENT_SCHEDULER_AGENTS` and the six `AGENT_SCHEDULER_<role>_AGENT_LIST`); `Advanced` (`AGENT_SCHEDULER_RESTORE_STATE`); `Tasks` (`AGENT_SCHEDULER_TASK_%d`). `SCHEDULER_RESULT` and `SCHEDULER_ESTIMATE` are in group `Scheduler` of the Scripting Agent.

Source: `indigo_drivers/agent_scheduler/indigo_agent_scheduler.c`, the project time accounting in `indigo_drivers/agent_scheduler/indigo_agent_scheduler_accounting.c`. The design is described in [SCHEDULER.md](../indigo_drivers/agent_scheduler/doc/SCHEDULER.md).

### Scripting agent

| Property name | Type | RO | Items | Comments |
| ----- | ----- | ----- | ----- | ----- |
| AGENT_SCRIPTING_RUN_SCRIPT | text | no | SCRIPT | Run an ad-hoc script. |
| AGENT_SCRIPTING_ADD_SCRIPT | text | no | NAME, SCRIPT | Add a named script. |
| AGENT_SCRIPTING_EXECUTE_SCRIPT | switch | no | dynamic script names | Execute one saved script. |
| AGENT_SCRIPTING_DELETE_SCRIPT | text | no | NAME | Delete a saved script. |
| AGENT_SCRIPTING_ON_LOAD_SCRIPT | switch | no | AGENT_SCRIPTING_ADD_SCRIPT, dynamic script names | Scripts executed when the agent loads. |
| AGENT_SCRIPTING_ON_UNLOAD_SCRIPT | switch | no | AGENT_SCRIPTING_ADD_SCRIPT, dynamic script names | Scripts executed when the agent unloads. |
| AGENT_SCRIPTING_SCRIPT_%d | text | no | NAME, SCRIPT | Dynamic property created for each saved script. |
| dynamic cached script properties | text, number, switch, light | mixed | dynamic item names | Script-created or script-cached INDIGO properties. |

The `Sequencer.js` library defines its properties as script properties; they are listed in [Sequencer.md](../indigo_drivers/agent_scripting/library/Sequencer.md#properties-published-during-execution). Among them, `SEQUENCE_FAILURE` (text, read-only, item `MESSAGE`) holds the reason of the failure that ended a sequence Alert and is published before that `SEQUENCE_STATE` update; `start()` updates it, empty, before the `SEQUENCE_STATE` update that starts a sequence, and it is empty while a sequence runs, after it finished, after an abort by `AGENT_ABORT_PROCESS` and after `SEQUENCE_RESET`. `MERIDIAN_FLIP` (number, read-only, items `ENABLED`, `USE_SOLVER`, `OFFSET`) publishes the meridian flip settings of the last `enable_meridian_flip()` or `disable_meridian_flip()` step: `ENABLED` `0` or `1`, `USE_SOLVER` `0` without solver recentering, otherwise the solver exposure in seconds, limited to 0..60 like the solver agents' `AGENT_PLATESOLVER_EXPOSURE.EXPOSURE`, and `OFFSET` the time relative to the meridian in hours, negative before it, positive after it, limited to -2..2 like the Imager Agent's `AGENT_IMAGER_BATCH.PAUSE_AFTER_TRANSIT`. `SEQUENCER_OWNER` (text, read-only, items `OWNER`, `IMAGER`, `MOUNT`, `GUIDER`, `SOLVER`) names the client that controls the agents of the sequencer, e.g. the Scheduler Agent, with its agents and the solver it set or, when it set none, the solver selected automatically; all items are empty while the sequencer is free. `SEQUENCER_RELEASE` (switch, items `RELEASE`) releases the owner by hand; without an owner it ends Alert.

The agent defines the read-only global string `indigo_sequencer_source`, the `Sequencer.js` it was built with, which a script loads with `(0, eval)(indigo_sequencer_source)`; see [Sequencer.md](../indigo_drivers/agent_scripting/library/Sequencer.md#use). Agents that run scripts on it create further script properties on the Scripting Agent: the Planner Agent defines `AGENT_PLANNER_DISPATCH` (text, read-only, group `Planner`, items `OWNER`, `TOKEN`, `RUN` (the execution whose sequence runs, also after the answer of an estimate), `KIND`, `RESULT`, `WARNING`, `EXPOSURE`, `FRAMES`, `OPERATIONS`, `WAITS`, `UNKNOWN`, `SUPPORTED` and the counts of the slow steps `FOCUS`, `PRECISE_GOTO`, `SLEW`, `SYNC_CENTER`, `PARK`, `HOME`, `DOME_SLEW`, `DOME_PARK`, `DOME_OPEN`, `DOME_CLOSE`, `CALIBRATE_GUIDING`, `COOLER`, `FILTER_CHANGE`, `ROTATOR_GOTO`, 0 with a library whose `estimate()` has no per-type counts and counts its slow steps in `OPERATIONS`), through which its scripts report a start, a dispatch or a duration estimate, see [Planner agent](#planner-agent); the Scheduler Agent defines `SCHEDULER_RESULT` and `SCHEDULER_ESTIMATE`, see [Scheduler agent](#scheduler-agent).

Source: `indigo_drivers/agent_scripting/indigo_agent_scripting.c`, `indigo_drivers/agent_scripting/library/Sequencer.js`.

## Driver specific properties

This section lists driver-level additions and driver-specific use of the common properties above. A driver is listed when it defines its own property names, exposes common properties for a secondary logical device, or changes the visibility, item count, or semantics of base properties.

### ao_sx

Driver-specific use of existing properties: `AO_GUIDE_DEC`, `AO_GUIDE_RA`, `AO_RESET`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`.

Source: `indigo_drivers/ao_sx/indigo_ao_sx.c`.

### aux_alto

Custom properties: `AUX_COVER` (OPEN moves to 100 %, CLOSE to 0 %; neither item is on between the ends), `X_COVER_POSITION` (0–100 %, BUSY with the progress), `X_COVER_ABORT` (decelerated stop), `X_STATE` (read-only motor temperature, 12 V and USB supply), `X_PRESETS` (positions of presets 1–3 in %), `X_PRESET_NAMES` (an empty name deletes the preset), `X_PRESET_RECALL` (moves the cover to the preset), `X_CALIBRATION` (START, STORE, CANCEL; the cover position is hidden, IDLE, while a calibration runs, and the STORE of the open position stays BUSY until the cover reports its new travel), `X_CALIBRATION_MOTION` (CLOSE_FAST, CLOSE_SLOW, OPEN_FAST, OPEN_SLOW, STOP; during a calibration only), `X_LEDS`, `X_WIFI` (OFF, AP, STA; OFF is the access point mode with the access point switched off, and a change between STA and the access point restarts the cover, which is refused while the cover moves or a calibration runs), `X_WIFI_AP` (SSID of 1–32 characters, WPA2 password of 8–63; shows what the device stored, it keeps the SSID in access point mode), `X_WIFI_STA` (the network to join; SSID of at most 32 characters, password of at most 63, empty for an open network; shows what the device stored), `X_WIFI_STATUS` (read-only: IP_ADDRESS and PORT to use in an `http://` port, the address on the joined network in station mode or the access point address; CONNECTION, the network state in station mode, `access point` or `off`; IDLE while the device cannot be reached over WiFi (not joined in station mode, or WiFi off); refreshed after a mode change and with the cover state).

Source: `indigo_drivers/aux_alto/indigo_aux_alto.c`.

### aux_arteskyflat

Driver-specific use of existing properties: `AUX_LIGHT_INTENSITY`, `AUX_LIGHT_SWITCH`.

Source: `indigo_drivers/aux_arteskyflat/indigo_aux_arteskyflat.driver`; generated output in `indigo_drivers/aux_arteskyflat/indigo_aux_arteskyflat.c`.

### aux_astromechanics

Driver-specific use of existing properties: `AUX_WEATHER`.

Source: `indigo_drivers/aux_astromechanics/indigo_aux_astromechanics.c`.

### aux_asiair

Custom properties: `AUX_GPIO_OUTLETS`, `AUX_GPIO_OUTLET_DUTY_CYCLES`, `AUX_GPIO_OUTLET_FREQUENCIES`, `AUX_OUTLET_NAMES`, `AUX_OUTLET_PULSE_LENGTHS`, `X_AUX_PWM`.

The four power ports of an ASIAIR PRO or Plus are exposed. `AUX_OUTLET_NAMES`, `AUX_OUTLET_PULSE_LENGTHS`, the PWM properties and `X_AUX_PWM` are saved by CONFIG; `AUX_OUTLET_NAMES` and `X_AUX_PWM` are always defined and the rest are connection-dependent. `X_AUX_PWM` selects whether Output #1 and Output #4 are driven as PWM channels and defaults to disabled, because the presence of a PWM chip does not mean that any header pin is routed to it; it is read at connect time, so a change applies to the next connection. `AUX_GPIO_OUTLET_FREQUENCIES` and `AUX_GPIO_OUTLET_DUTY_CYCLES` stay hidden unless PWM is in use.

Sources: `indigo_linux_drivers/aux_asiair/indigo_aux_asiair.driver`, `indigo_linux_drivers/aux_rpio/shared/rpio_sysfs.c`.

### aux_cloudwatcher

Custom properties: `AUX_DEW_THRESHOLD`, `AUX_DEW_WARNING`, `AUX_GPIO_OUTLETS`, `AUX_OUTLET_NAMES`, `AUX_RAIN_THRESHOLD`, `AUX_RAIN_WARNING`, `AUX_WIND_THRESHOLD`, `AUX_WIND_WARNING`, `X_AAG_CONSTANTS`, `X_ANEMOMETER_TYPE`, `X_HEATER_CONTROL_STATE`, `X_RAIN_SENSOR_HEATER_SETUP`, `X_SKY_CORRECTION`.

Driver-specific use of existing properties: `AUX_INFO`, `AUX_WEATHER`, `DEVICE_PORT` (serial port or a `cloudwatcher://`, `tcp://` or `udp://` URL), and the aux base class weather properties `AUX_HUMIDITY`, `AUX_WIND`, `AUX_RAIN`, `AUX_CLOUD`, `AUX_SKY`, `AUX_HUMIDITY_THRESHOLDS`, `AUX_WIND_THRESHOLDS`, `AUX_RAIN_THRESHOLDS`, `AUX_CLOUD_THRESHOLDS`, `AUX_SKY_THRESHOLDS` and `AUX_WEATHER_SAFETY`, all unhidden; the five threshold properties stay in the driver's `Tresholds` group.

`AUX_INFO` carries the raw and converted sensor readings of one polling cycle. `AUX_OUTLET_NAMES`, `X_SKY_CORRECTION`, the five threshold properties, `X_ANEMOMETER_TYPE` and `X_RAIN_SENSOR_HEATER_SETUP` are always defined and saved by CONFIG; the outlet, constants, readings, weather, warning, condition and `AUX_WEATHER_SAFETY` properties are connection-dependent. The condition properties are light vectors with the item of the current level OK and the other items IDLE. Their property state is BUSY until the first poll, then OK while the sensor gives a valid reading, ALERT for a fitted sensor without a valid reading (including a poll that cannot be completed, and the anemometer or RH sensor while it is unknown whether it is fitted) and IDLE when the anemometer or the RH sensor is not fitted; without a valid reading all items are IDLE. The warning properties go to `INDIGO_IDLE_STATE` when the sensor they classify is not installed.

The classifications are made on every poll (every 15 s): `AUX_CLOUD` on the corrected sky temperature [C], `PHOTOMETRIC` at or below the `PHOTOMETRIC` threshold (-25), `CLEAR` at or below the `CLEAR` threshold (-15), `CLOUDY` at or below the `CLOUDY` threshold (0), `OVERCAST` above it; `AUX_RAIN` on the rain sensor reading (`RAIN_CYCLES` of `AUX_INFO`), `RAINING` at or below the `RAINING` threshold (400), `WET` at or below the `WET` threshold (1700); `AUX_WIND` [m/s], `STRONG` at or above 10, `MODERATE` at or above 1; `AUX_HUMIDITY` [%], `HUMID` at or above 95, `NORMAL` at or above 30. A threshold changed while connected takes effect with the next poll.

`AUX_WEATHER_SAFETY` judges clouds at `OVERCAST`, rain at `RAINING`, wind at `STRONG` and humidity at `HUMID`, with the reason message units `C`, `m/s` and `%`; the raw rain sensor reading means nothing to the user, so the rain reason is just `rain` (or `rain sensor gives no valid reading`), e.g. `Unsafe: rain, wind 12.4 m/s above 10.0 m/s`. Clouds and rain are always fitted. Wind is fitted when the device reports an anemometer (`ANEMOMETER_STATUS` of `X_AAG_CONSTANTS`, read on connect); humidity is fitted when firmware 5.6 or later reports an RH sensor, and its condition is ALERT when the fitted sensor gives an invalid or unreadable reply. Until the device gives a definite answer whether the anemometer or the RH sensor is fitted (the reply is lost or unreadable), that sensor counts as fitted without a valid reading, so its condition and `SAFE` are ALERT; a failed anemometer detection is retried with one request per poll, and a definite "not fitted" makes the condition IDLE. Until the first poll completes the property is BUSY with all lights IDLE; a poll that cannot be completed leaves every fitted sensor without a valid reading.

Source: `indigo_drivers/aux_cloudwatcher/indigo_aux_cloudwatcher.driver`.

### aux_dragonfly

Custom properties: `AUX_GPIO_OUTLETS`, `AUX_GPIO_SENSORS`, `AUX_OUTLET_NAMES`, `AUX_OUTLET_PULSE_LENGTHS`, `AUX_SENSOR_NAMES`.

Driver-specific use of existing properties: `AUTHENTICATION` (password only), `DEVICE_PORT` (controller host name or URL).

All eight relays and all eight analog sensor inputs of the controller are exposed. `AUX_OUTLET_NAMES` and `AUX_SENSOR_NAMES` are always defined and saved by CONFIG; the outlet, pulse-length and sensor properties are connection-dependent.

Sources: `indigo_drivers/aux_dragonfly/indigo_aux_dragonfly.driver`, `indigo_drivers/aux_dragonfly/shared/dragonfly_shared.c`.

### aux_dsusb

Custom properties: `X_CONFIG`.

Driver-specific use of existing properties: `CCD_ABORT_EXPOSURE`, `CCD_EXPOSURE`.

Sources: `indigo_drivers/aux_dsusb/indigo_aux_dsusb.driver`, `indigo_drivers/aux_dsusb/indigo_aux_dsusb.c`.

### aux_fbc

Custom properties: `AUX_LIGHT_IMPULSE`.

Driver-specific use of existing properties: `AUX_LIGHT_INTENSITY`, `CCD_EXPOSURE`.

Source: `indigo_drivers/aux_fbc/indigo_aux_fbc.c`.

### aux_flatmaster

Driver-specific use of existing properties: `AUX_LIGHT_INTENSITY`, `AUX_LIGHT_SWITCH`.

Source: `indigo_drivers/aux_flatmaster/indigo_aux_flatmaster.c`.

### aux_flipflat

Custom properties: `AUX_COVER`.

Driver-specific use of existing properties: `AUX_LIGHT_INTENSITY`, `AUX_LIGHT_SWITCH`.

Source: `indigo_drivers/aux_flipflat/indigo_aux_flipflat.c`.

### aux_geoptikflat

Driver-specific use of existing properties: `AUX_LIGHT_INTENSITY`, `AUX_LIGHT_SWITCH`.

Source: `indigo_drivers/aux_geoptikflat/indigo_aux_geoptikflat.c`.

### aux_giotto

Custom properties: `X_STATE` (read-only panel temperature, 12 V and USB supply), `X_PRESETS` (brightness of presets 1–9), `X_PRESET_NAMES` (an empty name deletes the preset), `X_PRESET_RECALL` (sets the brightness of a preset, the light keeps its state), `X_FADING`, `X_POWER_ON_LIGHT`, `X_LEDS`, `X_WIFI` (OFF, AP, STA; OFF is the access point mode with the access point switched off, and a change between STA and the access point restarts the panel), `X_WIFI_AP` (SSID of 1–32 characters, WPA2 password of 8–63; shows what the device stored, it keeps the SSID in access point mode), `X_WIFI_STA` (the network to join; SSID of at most 32 characters, password of at most 63, empty for an open network; shows what the device stored), `X_WIFI_STATUS` (read-only: IP_ADDRESS and PORT to use in an `http://` port, the address on the joined network in station mode or the access point address; CONNECTION, the network state in station mode, `access point` or `off`; IDLE while the device cannot be reached over WiFi (not joined in station mode, or WiFi off); refreshed after a mode change and with the panel state).

Driver-specific use of existing properties: `AUX_LIGHT_SWITCH`, `AUX_LIGHT_INTENSITY` (the panel's brightness level, 0 to the factory `MAX_BRIGHTNESS`, not a percentage; settable with the light off).

Source: `indigo_drivers/aux_giotto/indigo_aux_giotto.c`.

### aux_joystick

Custom properties: `JOYSTICK_AXES`, `JOYSTICK_BUTTONS`, `JOYSTICK_MAPPING`, `JOYSTICK_OPTIONS`.

Driver-specific use of existing properties: `MOUNT_ABORT_MOTION`, `MOUNT_HOME`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_PARK`, `MOUNT_SLEW_RATE`, `MOUNT_TRACKING`.

Source: `indigo_drivers/aux_joystick/indigo_aux_joystick.c`.

### aux_mgbox

Custom properties: `X_REBOOT_DEVICE`, `X_REBOOT_GPS`, `X_SEND_GPS_DATA_TO_MOUNT`, `X_SEND_WEATHER_DATA_TO_MOUNT`, `X_WEATHER_CALIBRATION`.

Driver-specific use of standard properties: `AUX_DEW_THRESHOLD`, `AUX_DEW_WARNING`, `AUX_WEATHER`, `AUX_GPIO_OUTLETS`, `AUX_OUTLET_NAMES`, `AUX_OUTLET_PULSE_LENGTHS`, `GEOGRAPHIC_COORDINATES`, `GPS_ADVANCED`, `GPS_ADVANCED_STATUS`, `GPS_STATUS`, `UTC_TIME`.

`MGBox Weather` combines Weather and Powerbox. Powerbox owns `AUX_OUTLET_NAMES`, `AUX_GPIO_OUTLETS` and `AUX_OUTLET_PULSE_LENGTHS`; their existing names/items remain unchanged. Outlet names and dew threshold are always defined and saved by CONFIG. Other driver properties are connection-dependent. Both INFO vectors have six items; GPS coordinates have three and UTC one. Advanced GPS status follows the inherited advanced-selection control.

The AUX master owns the visible port and baud settings, including GPS-first connections. A pulse remains BUSY until its configured duration expires, then resets the switch; another pulse is excluded while BUSY. Calibration and mount forwarding remain BUSY until matching readback or timeout (approximately five seconds after command dispatch); failure reports ALERT. Reboots use a two-second completion delay, and conflicting operations or controls addressed to a disconnected logical device are rejected. Disconnect cancels pending local completion handlers; it does not abort a physical pulse already sent to the device.

Source: `indigo_drivers/aux_mgbox/indigo_aux_mgbox.driver` (generated implementation: `indigo_aux_mgbox.c`).

### aux_ppb

Custom properties: `AUX_OUTLET_NAMES`, `AUX_SAVE_OUTLET_STATES_AS_DEFAULT`, `X_AUX_REBOOT`, `X_DSLR_POWER`.

Driver-specific use of existing properties: `AUX_DEW_CONTROL`, `AUX_HEATER_OUTLET`, `AUX_INFO`, `AUX_POWER_OUTLET`, `AUX_POWER_OUTLET_STATE`, `AUX_WEATHER`.

Source: `indigo_drivers/aux_ppb/indigo_aux_ppb.c`.

### aux_rpio

Custom properties: `AUX_GPIO_OUTLETS`, `AUX_GPIO_OUTLET_DUTY_CYCLES`, `AUX_GPIO_OUTLET_FREQUENCIES`, `AUX_GPIO_SENSORS`, `AUX_OUTLET_NAMES`, `AUX_OUTLET_PULSE_LENGTHS`, `AUX_SENSOR_NAMES`, `X_AUX_PWM`.

Eight outputs and eight inputs of the Raspberry Pi 40-pin header are exposed. `AUX_OUTLET_NAMES`, `AUX_SENSOR_NAMES`, `AUX_OUTLET_PULSE_LENGTHS`, the PWM properties and `X_AUX_PWM` are saved by CONFIG; `AUX_OUTLET_NAMES`, `AUX_SENSOR_NAMES` and `X_AUX_PWM` are always defined and the rest are connection-dependent. `X_AUX_PWM` selects whether Output #1 and Output #2 are driven as PWM channels and defaults to disabled, because the presence of a PWM chip does not mean that any header pin is routed to it; it is read at connect time, so a change applies to the next connection. `AUX_GPIO_OUTLET_FREQUENCIES` and `AUX_GPIO_OUTLET_DUTY_CYCLES` stay hidden unless PWM is in use. `AUX_GPIO_SENSORS` is polled once per second.

Sources: `indigo_linux_drivers/aux_rpio/indigo_aux_rpio.driver`, `indigo_linux_drivers/aux_rpio/shared/rpio_sysfs.c`.

### aux_rts

Driver-specific use of existing properties: `CCD_ABORT_EXPOSURE`, `CCD_EXPOSURE`.

Source: `indigo_drivers/aux_rts/indigo_aux_rts.c`.

### aux_simulator

Four independent virtual devices, all with the read-only enabled `SIMULATION` property and standard connection lifecycle. Device-specific properties are visible only while connected.

- PowerBox Simulator: `AUX_POWER_OUTLET`, `AUX_POWER_OUTLET_STATE`, `AUX_POWER_OUTLET_CURRENT` (`OUTLET_1`–`OUTLET_4`); `AUX_USB_PORT`, `AUX_USB_PORT_STATE` (`PORT_1`–`PORT_4`); `AUX_HEATER_OUTLET`, `AUX_HEATER_OUTLET_STATE`, `AUX_HEATER_OUTLET_CURRENT` (`OUTLET_1`–`OUTLET_2`); `AUX_DEW_CONTROL` (`MANUAL`, `AUTOMATIC`); `AUX_INFO` (`VOLTAGE`, `CURRENT`, `POWER`); `AUX_WEATHER` (`TEMPERATURE`, `HUMIDITY`, `DEWPOINT`). State/current/sensor properties are read-only. Automatic dew control sets heaters to 35%; a manual heater change selects MANUAL.
- Weather Station Simulator: read-only `AUX_WEATHER` (`TEMPERATURE`, `HUMIDITY`, `WIND_SPEED`, `WIND_DIRECTION`, `ATMOSPHERIC_PRESSURE`, `RAIN`, `SKY_TEMPERATURE`, `SKY_BRIGHTNESS` [mag/arcsec²], `SEEING` [arcsec FWHM], `DEWPOINT`) and the aux base class condition light properties `AUX_WIND` (`STRONG`, `MODERATE`, `CALM`), `AUX_RAIN` (`RAINING`, `WET`, `DRY`), `AUX_CLOUD` (`PHOTOMETRIC`, `CLEAR`, `CLOUDY`, `OVERCAST`) and `AUX_HUMIDITY` (`HUMID`, `NORMAL`, `DRY`) in the `Weather` group, where the item of the selected level is OK, the other items IDLE and the property state OK. `AUX_SKY` and `AUX_SKY_THRESHOLDS` stay hidden. Custom writable number property `X_SIMULATION_PARAMETERS` has the nine measured items of `AUX_WEATHER` (all except the derived `DEWPOINT`), using the same names, units and ranges (`SKY_BRIGHTNESS` default 21, range 0–25; `SEEING` default 2, range 0.1–20); editing it recomputes readings and lights. The writable threshold properties drive the classifications; for wind, rain and humidity a level is selected when the reading is at least its threshold: `AUX_WIND_THRESHOLDS` [m/s] (`STRONG` 10, `MODERATE` 3, range 0–1000), `AUX_RAIN_THRESHOLDS` [mm/h] (`RAINING` 1, `WET` 0.1, range 0–1000), `AUX_HUMIDITY_THRESHOLDS` [%] (`HUMID` 90, `NORMAL` 70, range 0–200); `AUX_CLOUD_THRESHOLDS` on the sky temperature [C], `PHOTOMETRIC` below the `PHOTOMETRIC` threshold (-20), `CLEAR` below the `CLEAR` threshold (-10), `CLOUDY` below the `CLOUDY` threshold (0), `OVERCAST` otherwise (range -200–200); the base class keeps the thresholds in order. `AUX_WEATHER_SAFETY` judges all four conditions as fitted and is defined only while connected. The threshold properties are inherited from the aux base class, always defined and saved by CONFIG; a threshold change while connected reclassifies the current readings at once. The PowerBox, SQM and Flat Panel Simulators keep the base class weather properties hidden.
- SQM Simulator: read-only `AUX_WEATHER` (`SKY_BRIGHTNESS`, `SKY_TEMPERATURE`, `SKY_BORTLE_CLASS`); custom writable number property `X_SIMULATION_PARAMETERS` (`SKY_BRIGHTNESS`, `SKY_TEMPERATURE`) updates readings and the derived Bortle class.
- Flat Panel Simulator: `AUX_LIGHT_SWITCH` (`ON`, `OFF`), `AUX_LIGHT_INTENSITY` (`LIGHT_INTENSITY`, 0–100%), `AUX_COVER` (`OPEN`, `CLOSE`, one-of-many). Cover changes report BUSY for one second, then OK; disconnect cancels unfinished movement and retains the last completed position. Turning `OPEN` off selects `CLOSE` as well as explicitly selecting `CLOSE`.

Source: `indigo_drivers/aux_simulator/indigo_aux_simulator.driver`, `indigo_drivers/aux_simulator/indigo_aux_simulator.c`.

### aux_skyalert

Driver-specific use of existing properties: `AUX_INFO` (`SKY_BRIGHTNESS` [raw], `POWER`), `AUX_WEATHER` (`TEMPERATURE`, `HUMIDITY`, `ATMOSPHERIC_PRESSURE`, `WIND_SPEED` [raw], `RAIN` [raw dampness], `SKY_TEMPERATURE`), and the aux base class weather properties `AUX_HUMIDITY`, `AUX_WIND`, `AUX_RAIN`, `AUX_CLOUD`, `AUX_SKY`, `AUX_HUMIDITY_THRESHOLDS`, `AUX_WIND_THRESHOLDS`, `AUX_RAIN_THRESHOLDS`, `AUX_CLOUD_THRESHOLDS`, `AUX_SKY_THRESHOLDS` and `AUX_WEATHER_SAFETY`, all unhidden in the base class groups.

The device answers every 10 s poll with one record of raw readings; no protocol document is published. The five threshold properties are always defined and saved by CONFIG; the condition properties and `AUX_WEATHER_SAFETY` are connection-dependent. A failed or missing sensor is reported as `nan`. A sensor that has not given a valid reading since the current connection was made counts as not fitted: its condition property is IDLE with all lights IDLE, and `AUX_WEATHER_SAFETY` shows its condition IDLE and ignores it in `SAFE`. Once the sensor has given a valid reading during the connection, a later reading that is not a finite number is a failure: its condition is ALERT with all lights IDLE and its safety condition is ALERT. A record that cannot be read as a whole makes every sensor seen valid in this connection ALERT, while the sensors never seen valid stay IDLE. Every new connection starts again with the sensors that are valid in its first record. The cloud condition needs valid readings of both the sky and the ambient temperature. Until the first poll after connecting, the condition properties and `AUX_WEATHER_SAFETY` are BUSY with all lights IDLE.

The classifications are made on every poll, and a threshold changed while connected reclassifies the last reading at once: `AUX_CLOUD` on the sky temperature minus the ambient temperature [C], `PHOTOMETRIC` at or below the `PHOTOMETRIC` threshold (-30), `CLEAR` at or below the `CLEAR` threshold (-20), `CLOUDY` at or below the `CLOUDY` threshold (-10), `OVERCAST` above it, and without a valid reading of either temperature the condition is ALERT; `AUX_RAIN` on the raw dampness reading (a wetter sensor reads lower), `RAINING` at or below 800, `WET` at or below 950; `AUX_SKY` on the raw sky brightness (a brighter sky reads higher), `DARK` at or below 250, `LIGHT` at or below 750; `AUX_HUMIDITY` [%], `HUMID` at or above 90, `NORMAL` at or above 70; `AUX_WIND` on the raw wind reading, `STRONG` and `MODERATE` at or above their thresholds. The rain, sky and wind thresholds range from 0 to 1024 (10-bit ADC counts), the cloud thresholds from -200 to 200 and the humidity thresholds from 0 to 100. The raw wind reading depends on the sensor, so both wind thresholds default to 1024, beyond the 10-bit range: the wind stays `CALM` and safe until thresholds are set for the unit.

`AUX_WEATHER_SAFETY` judges clouds at `OVERCAST`, rain at `RAINING`, wind at `STRONG` and humidity at `HUMID`, each only while its sensor counts as fitted. The raw rain and wind readings mean nothing to the user, so their reasons name the condition only, e.g. `Unsafe: clouds -5.0 C above -10.0 C, rain, wind, humidity 95.0 % above 90.0 %`.

Source: `indigo_drivers/aux_skyalert/indigo_aux_skyalert.driver`, `indigo_drivers/aux_skyalert/indigo_aux_skyalert.c`.

### aux_sqm

Driver-specific use of existing properties: `AUX_INFO`, `AUX_WEATHER`.

Source: `indigo_drivers/aux_sqm/indigo_aux_sqm.c`.

### aux_svbpowerbox

Custom properties: `AUX_DEW_WARNING`, `AUX_OUTLET_NAMES`, `AUX_TEMPERATURE_SENSORS`.

Driver-specific use of existing properties: `AUX_DEW_CONTROL`, `AUX_HEATER_OUTLET`, `AUX_INFO`, `AUX_POWER_OUTLET`, `AUX_POWER_OUTLET_CURRENT`, `AUX_POWER_OUTLET_VOLTAGE`, `AUX_USB_PORT`, `AUX_WEATHER`.

Source: `indigo_drivers/aux_svbpowerbox/indigo_aux_svbpowerbox.c`.

### aux_uch

Custom properties: `AUX_OUTLET_NAMES`, `AUX_SAVE_OUTLET_STATES_AS_DEFAULT`, `X_AUX_REBOOT`.

Driver-specific use of existing properties: `AUX_INFO`, `AUX_USB_PORT`.

Source: `indigo_drivers/aux_uch/indigo_aux_uch.c`.

### aux_upb

Custom properties: `AUX_OUTLET_NAMES`, `AUX_SAVE_OUTLET_STATES_AS_DEFAULT`, `X_AUX_HUB`, `X_AUX_REBOOT`, `X_AUX_VARIABLE_POWER_OUTLET`.

Driver-specific use of existing properties: `AUX_DEW_CONTROL`, `AUX_HEATER_OUTLET`, `AUX_HEATER_OUTLET_CURRENT`, `AUX_HEATER_OUTLET_STATE`, `AUX_INFO`, `AUX_POWER_OUTLET`, `AUX_POWER_OUTLET_CURRENT`, `AUX_POWER_OUTLET_STATE`, `AUX_USB_PORT`, `AUX_USB_PORT_STATE`, `AUX_WEATHER`, `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/aux_upb/indigo_aux_upb.c`.

### aux_upb3

Custom properties: `AUX_OUTLET_NAMES`, `AUX_REBOOT`, `AUX_SAVE_OUTLET_STATES_AS_DEFAULT`, `AUX_VARIABLE_POWER_OUTLET`.

Driver-specific use of existing properties: `AUX_DEW_CONTROL`, `AUX_HEATER_OUTLET`, `AUX_INFO`, `AUX_POWER_OUTLET`, `AUX_POWER_OUTLET_CURRENT`, `AUX_POWER_OUTLET_STATE`, `AUX_USB_PORT`, `AUX_WEATHER`, `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/aux_upb3/indigo_aux_upb3.c`.

### aux_usbdp

Custom properties: `AUX_DEW_THRESHOLD`, `AUX_DEW_WARNING`, `AUX_HEATER_AGGRESSIVITY`, `AUX_LINK_CHANNELS_2AND3`, `AUX_OUTLET_NAMES`, `AUX_TEMPERATURE_CALLIBRATION`, `AUX_TEMPERATURE_SENSORS`.

Driver-specific use of existing properties: `AUX_DEW_CONTROL`, `AUX_HEATER_OUTLET`, `AUX_HEATER_OUTLET_STATE`, `AUX_WEATHER`.

Source: `indigo_drivers/aux_usbdp/indigo_aux_usbdp.c`.

### aux_wbplusv3

Custom properties: `AUX_DEW_WARNING`, `AUX_OUTLET_NAMES`, `AUX_TEMPERATURE_SENSORS`, `X_AUX_CALIBRATE`.

Driver-specific use of existing properties: `AUX_DEW_CONTROL`, `AUX_HEATER_OUTLET`, `AUX_INFO`, `AUX_POWER_OUTLET`, `AUX_POWER_OUTLET_VOLTAGE`, `AUX_USB_PORT`, `AUX_WEATHER`.

Source: `indigo_drivers/aux_wbplusv3/indigo_aux_wbplusv3.c`.

### aux_wbprov3

Custom properties: `AUX_DEW_WARNING`, `AUX_OUTLET_NAMES`, `AUX_TEMPERATURE_SENSORS`, `X_AUX_CALIBRATE`.

Driver-specific use of existing properties: `AUX_DEW_CONTROL`, `AUX_HEATER_OUTLET`, `AUX_INFO`, `AUX_POWER_OUTLET`, `AUX_POWER_OUTLET_CURRENT`, `AUX_POWER_OUTLET_VOLTAGE`, `AUX_USB_PORT`, `AUX_WEATHER`.

Source: `indigo_drivers/aux_wbprov3/indigo_aux_wbprov3.c`.

### aux_wcv4ec

Custom properties: `AUX_COVER`, `X_COVER_DETECT_OPEN_CLOSE`, `X_COVER_SET_OPEN_CLOSE`, `X_HEATER`.

Driver-specific use of existing properties: `AUX_LIGHT_INTENSITY`, `AUX_LIGHT_SWITCH`.

Source: `indigo_drivers/aux_wcv4ec/indigo_aux_wcv4ec.c`.

### ccd_asi

Custom properties: `X_ADVANCED`, `X_CUSTOM_SUFFIX`, `X_PRESETS`, `X_PIXEL_FORMAT`.

Driver-specific use of existing properties: `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_EGAIN`, `CCD_EXPOSURE`, `CCD_GAIN`, `CCD_GAMMA`, `CCD_IMAGE_FORMAT`, `CCD_MODE`, `CCD_OFFSET`, `CCD_STREAMING`, `CCD_STREAMING_SETTINGS`, `CCD_TEMPERATURE`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`.

Source: `indigo_drivers/ccd_asi/indigo_ccd_asi.driver`.

### ccd_atik

Custom properties: `X_PRESETS`, `X_WINDOW_HEATER`.

Driver-specific use of existing properties: `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_GAIN`, `CCD_MODE`, `CCD_OFFSET`, `CCD_READ_MODE`, `CCD_TEMPERATURE`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/ccd_atik/indigo_ccd_atik.driver`.

### ccd_dsi

Driver-specific use of existing properties: `CCD_ABORT_EXPOSURE`, `CCD_BIN`, `CCD_EXPOSURE`, `CCD_GAIN`, `CCD_MODE`, `CCD_OFFSET`, `CCD_TEMPERATURE`.

Source: `indigo_drivers/ccd_dsi/indigo_ccd_dsi.c`.

### ccd_fli

Custom properties: `FLI_CAMERA_MODE`, `FLI_NFLUSHES`.

`FLI_NFLUSHES` is the number of pre-exposure flushes the camera performs; it is written to the SDK on connect and on every change, and it is rejected while an exposure is running. `FLI_CAMERA_MODE` is a one-of-many switch enumerating the download modes the camera reports through `FLIGetCameraModeString()`; it is hidden on cameras that report none, its item count is restored to the declared maximum on every connect, and it is rejected while an exposure is running.

Driver-specific use of existing properties: `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_RBI_FLUSH`, `CCD_RBI_FLUSH_ENABLE`, `CCD_TEMPERATURE`.

`CCD_COOLER_POWER` is read-only and updated from `FLIGetCoolerPower()` together with `CCD_TEMPERATURE`. `CCD_RBI_FLUSH` and `CCD_RBI_FLUSH_ENABLE` are hidden on cameras that do not accept the RBI flush frame type.

Source: `indigo_drivers/ccd_fli/indigo_ccd_fli.driver`.

### ccd_iidc

Driver-specific use of existing properties: `CCD_GAIN`, `CCD_GAMMA`, `CCD_IMAGE_FORMAT`, `CCD_MODE`, `CCD_STREAMING`, `CCD_STREAMING_SETTINGS`, `CCD_TEMPERATURE`.

Source: `indigo_drivers/ccd_iidc/indigo_ccd_iidc.driver`.

### ccd_libcamera

Driver-specific use of existing properties: `CCD_EXPOSURE`, `CCD_FRAME`, `CCD_GAIN`, `CCD_IMAGE_FORMAT`, `CCD_INFO`, `CCD_MODE`, `CCD_STREAMING`, `CCD_STREAMING_SETTINGS`.

`CCD_MODE` lists the RAW sensor modes the camera reports, largest first; `CCD_BIN` and `CCD_TEMPERATURE` are hidden. `CCD_EXPOSURE`, `CCD_STREAMING` exposure and `CCD_GAIN` take their limits from the camera, and `CCD_GAIN` is hidden on cameras without analogue gain. `CCD_FRAME` is a software subframe aligned to the 2x2 Bayer cell on colour sensors.

Source: `indigo_linux_drivers/ccd_libcamera/indigo_ccd_libcamera.driver`.

### ccd_mi

Driver-specific use of existing properties: `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_EGAIN`, `CCD_GAIN`, `CCD_MODE`, `CCD_READ_MODE`, `CCD_TEMPERATURE`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/ccd_mi/indigo_ccd_mi.driver`.

### ccd_pentax

Driver-specific use of existing properties: `DSLR_APERTURE`, `DSLR_ISO`, `DSLR_PROGRAM`, `DSLR_SHUTTER`.

For K-m and K-2000, `DSLR_PROGRAM`, `DSLR_APERTURE`, `DSLR_SHUTTER` and `DSLR_ISO` accept camera settings. Other models retain read-only program/aperture/shutter monitoring and existing ISO support. Status is polled every 3 s while idle.

K-m/K-2000 expose `CCD_EXPOSURE` and `CCD_ABORT_EXPOSURE` with native JPEG/PEF/DNG output through the standard DSLR image pipeline. Exposure temporarily uses manual or bulb mode and restores the original program/shutter settings. Abort closes a held bulb shutter; timed captures have no documented mechanical cancel, so their new RAM frame is discarded without publication. Existing RAM buffers and SD-card images are preserved. Streaming remains hidden. Capture on other models is hidden until their protocol layouts are verified.

Source: `indigo_drivers/ccd_pentax/indigo_ccd_pentax.c`.

### ccd_playerone

Custom properties: `X_PIXEL_FORMAT`, `X_ADVANCED`, `X_CUSTOM_SUFFIX`, `X_PRESETS`, `X_SENSOR_MODE`.

Driver-specific use of existing properties: `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_EGAIN`, `CCD_EXPOSURE`, `CCD_GAIN`, `CCD_IMAGE_FORMAT`, `CCD_MODE`, `CCD_OFFSET`, `CCD_STREAMING`, `CCD_STREAMING_SETTINGS`, `CCD_TEMPERATURE`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`.

Source: `indigo_drivers/ccd_playerone/indigo_ccd_playerone.driver`, generated `indigo_drivers/ccd_playerone/indigo_ccd_playerone.c`.

### ccd_ptp

Driver-specific use of existing properties: `CCD_JPEG_SETTINGS`, `CCD_MODE`, `CCD_PREVIEW`, `CCD_PREVIEW_IMAGE`, `CCD_PREVIEW_HISTOGRAM`, `CCD_STREAMING`, `CCD_UPLOAD_MODE`, `DSLR_AF`, `DSLR_DELETE_IMAGE`, `DSLR_LOCK`, `DSLR_MIRROR_LOCKUP`, `DSLR_SET_HOST_TIME`, `DSLR_ZOOM_PREVIEW`, `FOCUSER_POSITION`, `FOCUSER_SPEED`.

Both enabled preview modes publish the camera JPEG in RAW+JPEG mode. `ENABLED_WITH_HISTOGRAM` additionally publishes a JPEG histogram; main-image upload and local saving remain independent of preview selection.

Source: `indigo_drivers/ccd_ptp/indigo_ccd_ptp.c`, `indigo_drivers/ccd_ptp/indigo_ptp.c`, `indigo_libs/indigo_ccd_driver.c`.

### ccd_qhy / ccd_qhy2

Custom properties: `X_PIXEL_FORMAT` (RAW 8 / RAW 16), `X_ADVANCED` (capability-dependent USBTRAFFIC, USBSPEED and SHUTTERMOTORHEATING), and `X_READ_MODE` (QHY2 only, SDK mode indices and labels). All three are persistent. These replace `PIXEL_FORMAT`, `QHY_ADVANCED` and `READ_MODE`; legacy names are not aliases.

Driver-specific use of existing properties: `CCD_INFO`, `CCD_FRAME`, `CCD_BIN`, `CCD_MODE`, `CCD_EXPOSURE`, `CCD_STREAMING`, `CCD_STREAMING_SETTINGS`, `CCD_ABORT_EXPOSURE`, `CCD_IMAGE_FORMAT`, `CCD_GAIN`, `CCD_OFFSET`, `CCD_GAMMA`, `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_TEMPERATURE`, `GUIDER_GUIDE_RA`, `GUIDER_GUIDE_DEC`, `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Pixel-format, bin and mode inventories follow SDK capabilities. Cooler/power and read-only sensor temperature are conditional. Optional ST4 guider and camera-connected CFW devices share the camera session. CFW exposes eight slots; actual wheel capacity cannot be determined through the legacy SDK interface used here.

Source: `indigo_drivers/ccd_qhy/indigo_ccd_qhy.driver` and `indigo_drivers/ccd_qhy2/indigo_ccd_qhy2.driver`, with independently generated C++ implementations in the same directories.

### ccd_qsi

Custom properties: `X_QSI_READOUT_SPEED` (HIGH_QUALITY / FAST_READOUT), `X_QSI_ANTI_BLOOM` (NORMAL / HIGH), `X_QSI_PRE_EXPOSURE_FLUSH` (NONE / MODEST / NORMAL / AGGRESSIVE / VERY_AGGRESSIVE) and `X_QSI_FAN_MODE` (OFF / QUIET / FULL_SPEED). All four are persistent. They replace the pre-3.0 names `QSI_READOUT_SPEED`, `QSI_ANTI_BLOOM`, `QSI_PRE_EXPOSURE_FLUSH` and `QSI_FAN_MODE`; the legacy names are not aliases. Each one is hidden when the SDK reports a value outside its documented enumeration, and each one is re-read from the camera at every connection.

Driver-specific use of existing properties: `CCD_INFO`, `CCD_FRAME`, `CCD_BIN`, `CCD_MODE`, `CCD_EXPOSURE`, `CCD_ABORT_EXPOSURE`, `CCD_FRAME_TYPE`, `CCD_GAIN`, `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_TEMPERATURE`, `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

`CCD_MODE` lists equal bins only, doubling when the camera reports power-of-two binning. `CCD_GAIN` maps 0/1/2 to the SDK high/low/auto camera gain and is visible only when the camera can set gain. `CCD_TEMPERATURE` and `CCD_COOLER` are visible only when the camera can set its CCD temperature, and `CCD_COOLER_POWER` only when it can report cooler power. `CCD_TEMPERATURE` is `BUSY` only while the cooler is enabled and the measured temperature has not reached the target. The optional internal filter wheel is a separate logical device sharing the camera session, and its public slot is the SDK position plus one. The vendor SDK allows only one connected camera and one filter wheel at a time.

Source: `indigo_drivers/ccd_qsi/indigo_ccd_qsi.driver`.

### ccd_sbig

Custom properties: `X_SBIG_ABG_STATE`, `X_SBIG_FREEZE_TEC`, `X_SBIG_WHEEL_MODEL`.

Driver-specific use of existing properties: `AO_ABS_GUIDE_DEC`, `AO_ABS_GUIDE_RA`, `AO_RESET`, `CCD_ABORT_EXPOSURE`, `CCD_BIN`, `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_EXPOSURE`, `CCD_FRAME`, `CCD_INFO`, `CCD_MODE`, `CCD_TEMPERATURE`, `DEVICE_PORT`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `INFO`, `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Every camera publishes an imaging CCD device, a guider (relay port), a filter wheel device and an AO device, and a guider CCD device when the camera has a tracking CCD. The imaging CCD publishes all eight `INFO` items (model, firmware, serial number), the guider CCD the basic four. `X_SBIG_FREEZE_TEC` (`X_SBIG_FREEZE_TEC_ENABLED`, `X_SBIG_FREEZE_TEC_DISABLED`, persistent) freezes the TEC regulation during an imaging readout while the cooler runs. `X_SBIG_ABG_STATE` (`X_SBIG_ABG_LOW`, `X_SBIG_ABG_CLK_LOW`, `X_SBIG_ABG_CLK_MED`, `X_SBIG_ABG_CLK_HI`, persistent) selects the anti-blooming clocking of imaging exposures and is published only on cameras with ABG. Both are defined on the imaging CCD while connected. `X_SBIG_WHEEL_MODEL` (`X_SBIG_WHEEL_MODEL_AUTO`, `X_SBIG_WHEEL_MODEL_CFW6A`, `X_SBIG_WHEEL_MODEL_CFW8`, persistent, always defined on the wheel device) selects the wheel opened at connect: with Auto the wheel is detected when the wheel device connects and the connection fails when no wheel answers; the CFW-6A and CFW-8 cannot be detected and are selected here. A change while the wheel is connected is refused with Alert. `WHEEL_SLOT` maximum and the `WHEEL_SLOT_NAME` / `WHEEL_SLOT_OFFSET` counts follow the number of positions of the wheel; a slot request during a move gets a busy message, a move that does not end within 60 s ends Alert.

`CCD_BIN` keeps horizontal and vertical binning equal (1x1, 2x2, 3x3); `CCD_MODE` lists the `RAW 16` modes the CCD reports. `CCD_FRAME` widths are aligned to 8 and heights to 2 pixels unless they are the full size, with at least 64 binned pixels. `CCD_COOLER` and a new `CCD_TEMPERATURE` setpoint are Busy until the next temperature poll (every 3 s) applies them; the guider CCD's `CCD_TEMPERATURE` is read-only and the guider CCD has no cooler. The temperature is not polled during the last 4 s of an exposure of either CCD. A colour image read without binning carries `BAYERPAT` of the subframe origin.

The AO device sets an absolute deflection, so it defines `AO_ABS_GUIDE_DEC` (`NORTH`, `SOUTH`) and `AO_ABS_GUIDE_RA` (`EAST`, `WEST`) while connected and hides the base class `AO_GUIDE_DEC` and `AO_GUIDE_RA`. Each item is 0..100, in 1/100 of the half range of `CC_AO_TIP_TILT`, fractional values accepted; `WEST` and `NORTH` deflect towards positive X and Y, `EAST` and `SOUTH` towards negative. The same request repeated keeps the same deflection, an all-zero request centers that axis, the other axis is kept, and the items are cleared after each request. A failed SDK command ends Alert. Nothing is sent when the AO connects; `AO_RESET` `CENTER` or `UNJAM` centers both axes. An AO-7 cannot be detected, so the AO device accepts commands whether an AO is attached or not.

The "SBIG Ethernet Device" publishes `DEVICE_PORT` (IP address or host name of a network camera, default `192.168.0.100`); connecting it attaches the network camera's devices, disconnecting it or SHUTDOWN detaches them.

Source: `indigo_drivers/ccd_sbig/indigo_ccd_sbig.driver`.

### ccd_simulator

Custom properties: `GUIDER_MODE`, `SIMULATION_SETUP` (CCD Guider Simulator), `BAHTINOV_SETTINGS` (CCD Bahtinov Mask Simulator), `FILE_NAME`, `BAYERPAT` (CCD File Simulator), `FOCUSER_SETUP` (CCD Imager Simulator (focuser)).

Driver-specific use of existing properties: `SIMULATION` (read-only, enabled, on every camera), `CCD_INFO`, `CCD_FRAME`, `CCD_BIN`, `CCD_MODE`, `CCD_IMAGE_FORMAT`, `CCD_STREAMING`, `CCD_STREAMING_SETTINGS`, `CCD_GAIN`, `CCD_OFFSET`, `CCD_GAMMA`, `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_TEMPERATURE`, `CCD_EGAIN`, `CCD_LENS`, `CCD_JPEG_SETTINGS`, `CCD_UPLOAD_MODE`, `DSLR_PROGRAM`, `DSLR_CAPTURE_MODE`, `DSLR_SHUTTER`, `DSLR_APERTURE`, `DSLR_COMPRESSION`, `DSLR_ISO`, `DSLR_BATTERY_LEVEL`, `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`, `FOCUSER_POSITION`, `FOCUSER_STEPS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_TEMPERATURE`, `FOCUSER_COMPENSATION`, `FOCUSER_MODE`, `FOCUSER_BACKLASH`, `GUIDER_GUIDE_RA`, `GUIDER_GUIDE_DEC`, `GUIDER_RATE`, `AO_GUIDE_RA`, `AO_GUIDE_DEC`, `AO_RESET`.

The imager and guider cameras publish `CCD_MODE` with three modes (1x1, 2x2 and 4x4 binning) and up to 4x4 `CCD_BIN`; only the imager has a cooler (`CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_TEMPERATURE`) and `CCD_EGAIN`. The Bahtinov and DSLR cameras have a read-only `CCD_FRAME` and no binning, gain, offset, gamma or cooler; the DSLR Simulator has no `CCD_JPEG_SETTINGS`, four `CCD_UPLOAD_MODE` items and hides `DSLR_SHUTTER` in the bulb program. The CCD File Simulator hides `CCD_BIN` and `CCD_INFO` and has a read-only `CCD_FRAME` of the size of the loaded image.

- `GUIDER_MODE` (switch, one of many, persistent; CCD Guider Simulator): `STARS` (default) renders the star field, `FLIPPED_STARS` the same field mirrored vertically, `SUN` a solar disk and `ECLIPSE` a solar disk crossed by a moving dark disk.
- `SIMULATION_SETUP` (number, persistent; CCD Guider Simulator) configures the synthetic guider image:
  - `IMAGE_WIDTH` (400–16000 px, default 1600) and `IMAGE_HEIGHT` (300–12000 px, default 1200) set the sensor size; a change updates `CCD_INFO`, `CCD_FRAME` and the `CCD_MODE` labels;
  - `IMAGE_NOISE_FIX` (0–5000, default 500) and `IMAGE_NOISE_VAR` (1–1000, default 100) the background level and noise range, `IMAGE_GRADIENT` (0–0.5, default 0.2) a background gradient;
  - `PER_ERR_CYCLE` (0–1800 s, default 432, 0 disables) and `PER_ERR_VAL` (0–10 px, default 2) a sinusoidal periodic error in RA;
  - `IMAGE_ROTATION_ANGLE` (0–360°, default 36) rotates the star field and the RA/Dec offsets in the image;
  - `AO_ANGLE` (0–360°, default 74) and `AO_SCALE` (0.01–10 px/step, default 0.1) map the "CCD Guider Simulator (AO)" offsets to the image: each `AO_GUIDE_RA` / `AO_GUIDE_DEC` step moves the image by `AO_SCALE` px along the AO axes rotated by `AO_ANGLE`; the AO offset is limited to ±100 steps per axis (Alert at the limit) and `AO_RESET` centres it;
  - `IMAGE_HOTPIXELS` (0–1500), `IMAGE_HOTCOL` (px, maximum the image height) and `IMAGE_HOTROW` (px, maximum the image width) add hot pixels and a hot column and row of the given length, the maxima following `IMAGE_HEIGHT` and `IMAGE_WIDTH` when `SIMULATION_SETUP` changes, `IMAGE_WARMPIXELS` (0–1500) warm pixels gaining `IMAGE_WARMPIXEL_RATE` (0–10000 ADU/s, default 200) per second of exposure;
  - `IMAGE_RA_OFFSET` and `IMAGE_DEC_OFFSET` (px, default 0, maximum the image height) shift the star field; "CCD Guider Simulator (guider)" pulses change them at the guide rate unless a mount simulator connected in the same process is guided instead;
  - `LAT`, `LONG`, `RA` (h), `DEC` (°), `SIDE_OF_PIER` (0 east, 1 west, which turns the field by 180°) and `EPOCH` (0 for JNow or 2000, any other value is stored as 2000) select the star field taken from the catalog, `MAGNITUDE_LIMIT` (-2–12, default 8.5) the faintest star shown, `ALT_POLAR_ERROR` and `AZ_POLAR_ERROR` (-30–30°, default 0) a polar alignment error, and `IMAGE_AGE` (0–3600 sidereal hours, default 0.0166667, about 1 minute) how long a computed field is reused, compared with the elapsed local sidereal time in hours; a mount simulator connected in the same process overrides the pointing items.
- `BAHTINOV_SETTINGS` (number, persistent; CCD Bahtinov Mask Simulator): `ROTATION` (0–180°, step 1, default 35) rotates the Bahtinov mask pattern, whose spikes follow the position of the imager focuser.
- `FILE_NAME` (text, persistent, always defined; CCD File Simulator): `PATH` of an INDIGO RAW image (mono 8/16 bit or RGB 24/48 bit) loaded on connect, the connection fails when it cannot be read; every exposure returns that image.
- `BAYERPAT` (text, persistent, always defined; CCD File Simulator): `BAYERPAT` is written as the FITS `BAYERPAT` keyword when it has four characters (for example `RGGB`).
- `FOCUSER_SETUP` (number, persistent, always defined; CCD Imager Simulator (focuser)): `FOCUS` (0–1000000 steps, default 0) is the defocus of the simulated optics, which focuser moves change and 0 is in focus; `BACKLASH` (0–1000 steps, default 0) the mechanical backlash taken up on a reversal before `FOCUS` changes; `BLUR_SCALE` (1–1000, step 1, default 15) the number of steps per pixel of star blur.

Source: `indigo_drivers/ccd_simulator/indigo_ccd_simulator.driver`.

### ccd_ssag

Driver-specific use of existing properties: `CCD_ABORT_EXPOSURE`, `CCD_BIN`, `CCD_EXPOSURE`, `CCD_FRAME`, `CCD_GAIN`, `CCD_INFO`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`.

Source: `indigo_drivers/ccd_ssag/indigo_ccd_ssag.driver`.

### ccd_svb

Custom properties: `X_PIXEL_FORMAT`, `X_ADVANCED`.

Driver-specific use of existing properties: `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_EXPOSURE`, `CCD_GAIN`, `CCD_GAMMA`, `CCD_IMAGE_FORMAT`, `CCD_MODE`, `CCD_OFFSET`, `CCD_STREAMING`, `CCD_STREAMING_SETTINGS`, `CCD_TEMPERATURE`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`.

Source: `indigo_drivers/ccd_svb/indigo_ccd_svb.driver`.

### ccd_sx

Custom properties: `X_CCD_FLOOD_LED`.

Driver-specific use of existing properties: `CCD_ABORT_EXPOSURE`, `CCD_BIN`, `CCD_EXPOSURE`, `CCD_FRAME`, `CCD_MODE`, `CCD_TEMPERATURE`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `30`.

Source: `indigo_drivers/ccd_sx/indigo_ccd_sx.c`.

### ccd_touptek

Custom properties: `X_AAF_BEEP`, `X_CALIBRATE`, `X_CCD_ADVANCED`, `X_CCD_BIN_MODE`, `X_CCD_CONVERSION_GAIN`, `X_CCD_FAN`, `X_CCD_HEATER`, `X_CCD_LED`, `X_WHEEL_MODEL`.

Driver-specific use of existing properties: `CCD_COOLER`, `CCD_COOLER_POWER`, `CCD_GAIN`, `CCD_IMAGE_FORMAT`, `CCD_MODE`, `CCD_OFFSET`, `CCD_STREAMING`, `CCD_TEMPERATURE`, `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/ccd_touptek/indigo_ccd_touptek.c`.

### ccd_uvc

Driver-specific use of existing properties: `CCD_BIN`, `CCD_GAIN`, `CCD_GAMMA`, `CCD_IMAGE_FORMAT`, `CCD_INFO`, `CCD_MODE`, `CCD_STREAMING`, `CCD_STREAMING_SETTINGS`.

Source: `indigo_drivers/ccd_uvc/indigo_ccd_uvc.driver`.

### dome_baader

Custom properties: `X_EMERGENCY_CLOSE`.

Driver-specific use of existing properties: `DOME_FLAP`, `DOME_ON_COORDINATES_SET`, `DOME_SLAVING_PARAMETERS`, `DOME_SPEED`.

Source: `indigo_drivers/dome_baader/indigo_dome_baader.driver`.

### dome_beaver

Custom properties: `X_CLEAR_FAILURES`, `X_CONDITIONS_SAFETY`, `X_FAILURE_MESSAGES`, `X_ROTATOR_CALIBRATE`, `X_SHUTTER_CALIBRATE`.

Driver-specific use of existing properties: `DOME_HOME`, `DOME_ON_COORDINATES_SET`, `DOME_PARK_POSITION`, `DOME_SHUTTER`, `DOME_SLAVING_PARAMETERS`, `DOME_SPEED`.

Source: `indigo_drivers/dome_beaver/indigo_dome_beaver.driver`.

### dome_dragonfly

Custom properties: `AUX_GPIO_OUTLETS`, `AUX_GPIO_SENSORS`, `AUX_OUTLET_NAMES`, `AUX_OUTLET_PULSE_LENGTHS`, `AUX_SENSOR_NAMES`, `X_DOME_BUTTON_FUNCTION`, `X_DOME_SETTINGS`.

Driver-specific use of existing properties: `AUTHENTICATION` (password only), `DEVICE_PORT` (controller host name or URL, dome device only), `DOME_DIMENSION`, `DOME_DIRECTION`, `DOME_HORIZONTAL_COORDINATES`, `DOME_PARK`, `DOME_SHUTTER`, `DOME_SLAVING_PARAMETERS`, `DOME_SPEED`, `DOME_STEPS`.

Two logical devices share one controller. `Dome Dragonfly` owns `X_DOME_SETTINGS` (`BUTTON_PULSE_LENGTH`, `READ_SENSORS_DELAY`, `OPEN_CLOSE_TIMEOUT`, `PARK_SENSOR_THRESHOLD`) and `X_DOME_BUTTON_FUNCTION` (`1_BUTTON_PUSH`, `2_BUTTONS_PUSH_HOLD`, `3_BUTTONS_PUSH`), both always defined and saved by CONFIG, and drives relays 1…3 with sensors 1, 2 and 8. `Dragonfly Controller` exposes the remaining relays 4…8 and sensors 3…7 through the AUX properties and has no `DEVICE_PORT` of its own. `X_DOME_SETTINGS` and `X_DOME_BUTTON_FUNCTION` replace the pre-3.0 names `LA_DOME_SETTINGS` and `LA_DOME_BUTTON_FUNCTION`; their item names are unchanged.

Sources: `indigo_drivers/dome_dragonfly/indigo_dome_dragonfly.driver`, `indigo_drivers/aux_dragonfly/shared/dragonfly_shared.c`.

### dome_nexdome

Custom properties: `X_CALIBRATE`, `X_FIND_HOME`, `X_POWER`, `X_RESET_SHUTTER_COMM`, `X_REVERSED`.

Driver-specific use of existing properties: `DOME_ON_COORDINATES_SET`, `DOME_SLAVING_PARAMETERS`, `DOME_SPEED`.

Source: `indigo_drivers/dome_nexdome/indigo_dome_nexdome.driver` (generates `indigo_dome_nexdome.c`).

### dome_nexdome3

Custom properties: `X_ACCELERATION_TIME`, `X_BATTERY_POWER`, `X_FIND_HOME`, `X_HOME_POSITION`, `X_MOVE_THRESHOLD`, `X_RAIN_SENSOR`, `X_RANGE`, `X_SETTINGS`, `X_VELOCITY`, `X_XB_STATE`.

Driver-specific use of existing properties: `DOME_ON_COORDINATES_SET`, `DOME_SLAVING_PARAMETERS`, `DOME_SPEED`.

Source: `indigo_drivers/dome_nexdome3/indigo_dome_nexdome3.driver` (generates `indigo_dome_nexdome3.c`).

### dome_skyroof

Custom properties: `HEATER_CONTROL`.

Driver-specific use of existing properties: `DOME_ABORT_MOTION`, `DOME_DIMENSION`, `DOME_DIRECTION`, `DOME_HORIZONTAL_COORDINATES`, `DOME_PARK`, `DOME_SHUTTER`, `DOME_SLAVING_PARAMETERS`, `DOME_SPEED`, `DOME_STEPS`.

Source: `indigo_drivers/dome_skyroof/indigo_dome_skyroof.c`.

### dome_talon6ror

Custom properties: `X_CLOSE_COND`, `X_DELAY_CONF`, `X_MOTOR_CONF`, `X_POSITION_PROPERTY`, `X_SENSORS`, `X_STATUS_PROPERTY`, `X_TIMER_COND`.

Driver-specific use of existing properties: `DOME_DIMENSION`, `DOME_DIRECTION`, `DOME_HORIZONTAL_COORDINATES`, `DOME_PARK`, `DOME_SHUTTER`, `DOME_SLAVING_PARAMETERS`, `DOME_SPEED`, `DOME_STEPS`.

Source: `indigo_drivers/dome_talon6ror/indigo_dome_talon6ror.driver`.

### focuser_asi

Custom properties: `X_BATTERY_INFO`, `X_BEEP_ON_MOVE`, `X_CUSTOM_SUFFIX`.

Driver-specific use of existing properties: `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`.

`X_BEEP_ON_MOVE` is saved with the standard configuration. `FOCUSER_POSITION` and `FOCUSER_STEPS` report `BUSY` during motion and complete when polling confirms the motor has stopped. A polling error reports `ALERT` and stops that polling loop; a new movement request verifies the SDK motion state first. `FOCUSER_ABORT_MOTION` resets its momentary switch on success and failure and remains `BUSY` until stop is confirmed. Confirmed `FOCUSER_LIMITS` changes update the position and step ranges. `FOCUSER_COMPENSATION` accepts the coefficient and threshold; transient temperature errors preserve the last valid compensation baseline.

Source: `indigo_drivers/focuser_asi/indigo_focuser_asi.driver` (generates `indigo_focuser_asi.c`).

### focuser_askar

Custom properties: `X_FOCUSER_MOTOR_MODE`.

Driver-specific use of existing properties: `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`.

`FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_BACKLASH` and `FOCUSER_REVERSE_MOTION` are visible and backed by the Askar CDC protocol. `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`, `FOCUSER_COMPENSATION` and `FOCUSER_MODE` are hidden because the protocol does not expose them. `FOCUSER_POSITION` and `FOCUSER_STEPS` report `BUSY` during motion and complete when polling confirms the motor has stopped. `FOCUSER_ABORT_MOTION` sends the stop command, refreshes the current position and resets its momentary switch.

`DEVICE_PORTS` lists the Wi-Fi focusers found by UDP discovery as `askar://host:port` items after the serial ports. The discovery runs once per driver, at attach of the first device and on `REFRESH` of any device, and its items are shared by all Askar-WAF devices. `DEVICE_PORTS` stays BUSY until the discovery ends and a change requested meanwhile is refused.

Source: `indigo_drivers/focuser_askar/indigo_focuser_askar.driver` (generates `indigo_focuser_askar.c`).

### focuser_astroasis

Custom properties: `X_BACKLASH_DIRECTION_PROPERTY`, `X_BEEP_ON_MOVE_PROPERTY`, `X_BEEP_ON_POWER_UP_PROPERTY`, `X_BLUETOOTH_PROPERTY`, `X_BLUETOOTH_NAME_PROPERTY`, `X_BOARD_TEMPERATURE_PROPERTY`, `X_CUSTOM_SUFFIX`, `X_FACTORY_RESET_PROPERTY`. All are connect-scoped; their items, labels, groups and rules are unchanged from the former unprefixed names. Failed device writes restore the last confirmed value and report ALERT.

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_TEMPERATURE`. `FOCUSER_POSITION` and `FOCUSER_STEPS` maxima follow the device maximum step read on connection and set through `FOCUSER_LIMITS`.

Source: `indigo_drivers/focuser_astroasis/indigo_focuser_astroasis.driver`.

### focuser_astromechanics

Custom properties: `X_FOCUSER_APERTURE`.

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_POSITION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`.

Source: `indigo_drivers/focuser_astromechanics/indigo_focuser_astromechanics.c`.

### focuser_dmfc

Custom properties: `X_FOCUSER_ENCODER`, `X_FOCUSER_LED`, `X_FOCUSER_MOTOR_TYPE`.

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/focuser_dmfc/indigo_focuser_dmfc.c`.

### focuser_dsd

Custom properties: `X_DSD_COILS_MODE`, `X_DSD_CURRENT_CONTROL`, `X_DSD_MODEL_HINT`, `X_DSD_STEP_MODE`, `X_DSD_TIMINGS`. `X_DSD_MODEL_HINT` is always defined and selects the `DEVICE_BAUDRATE` (AF1/AF2 9600, AF3 115200); the others are connect-scoped. Items, labels, groups and rules are unchanged from the former unprefixed names. Model-dependent shape is reapplied on every connection: AF1/AF2 expose four step modes, coils mode and both timings; AF3 hides coils mode, exposes one timing and current multipliers (1–100). Settings publish the values read back from the device and report ALERT on write or readback failure.

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_TEMPERATURE`. `FOCUSER_MODE`, `FOCUSER_TEMPERATURE` and `FOCUSER_COMPENSATION` are defined for AF2/AF3 only.

Source: `indigo_drivers/focuser_dsd/indigo_focuser_dsd.driver`.

### focuser_efa

Custom properties: `X_FOCUSER_CALIBRATION` (Celestron, momentary `CALIBRATE`), `X_FOCUSER_FANS` (PlaneWave, `OFF`/`ON`). Both are connect-scoped and selected by detected model.

Driver-specific use of existing properties: `FOCUSER_POSITION`, `FOCUSER_STEPS`, `FOCUSER_ABORT_MOTION`, `FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_TEMPERATURE`. Speed, reversal, backlash and automatic compensation remain hidden. PlaneWave exposes integer travel within local software limits (default 0–3799422), coordinate SYNC, fans and temperature. Both local limit endpoints are writable and update motion metadata; limits do not program undocumented hardware minimum commands. Celestron limits are read-only calibrated device values, updated after calibration; SYNC/fan/temperature are hidden. Position and steps report measured motion, with scheduled completion and abort. Temperature accepts address plus big-endian signed sixteenths or the legacy two-byte little-endian form; 7F7F (no sensor) reports IDLE and invalid responses report ALERT, both without replacing the last valid value. PlaneWave limits that exclude the current position or arrive during motion are refused. An aborted move ends `FOCUSER_POSITION` and `FOCUSER_STEPS` ALERT at the stopped position; motion the driver did not command is published BUSY until it settles.

Source: `indigo_drivers/focuser_efa/indigo_focuser_efa.driver`.

### focuser_fc3

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_DIRECTION`, `FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/focuser_fc3/indigo_focuser_fc3.c`.

### focuser_fcusb

Custom properties: `X_FOCUSER_FREQUENCY`.

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_POSITION`, `FOCUSER_STEPS`.

Source: `indigo_drivers/focuser_fcusb/indigo_focuser_fcusb.c`.

### focuser_fli

Driver-specific use of existing properties: `FOCUSER_SPEED`.

`FOCUSER_SPEED` is hidden — the SDK exposes no speed control. `FOCUSER_POSITION->number.max` is taken from `FLIGetFocuserExtent()` on connect, and moves longer than 4000 steps are split into several SDK commands.

Source: `indigo_drivers/focuser_fli/indigo_focuser_fli.driver`.

### focuser_focusdreampro

Custom properties: `X_FOCUSER_DUTY_CYCLE`.

Driver-specific use of existing properties: `FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`.

`FOCUSER_SPEED` is an index from 0 to 5 into the controller's per step delay table, so a higher value is a faster focuser. `FOCUSER_LIMITS` is applied by the driver to every absolute and relative target, and its maximum is also written to the controller when the device connects. `FOCUSER_TEMPERATURE` is hidden for a controller that reports no probe and published again for the next controller that has one. `X_FOCUSER_DUTY_CYCLE` is the motor PWM duty cycle in percent; it is the only connection-dependent property and the only one saved by CONFIG.

Source: `indigo_drivers/focuser_focusdreampro/indigo_focuser_focusdreampro.driver`.

### focuser_ioptron

Custom properties: `X_FOCUSER_ZERO_SYNC` (`SYNC`, momentary zero-coordinate synchronization). This replaces the legacy `ZERO_SYNC` name; clients must use the prefixed name. Defined only while connected.

Driver-specific use of existing properties: `FOCUSER_POSITION`, `FOCUSER_STEPS` (integer steps, 0–99999), `FOCUSER_ABORT_MOTION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_TEMPERATURE`. Speed, arbitrary coordinate SYNC, backlash, configurable limits and automatic compensation remain hidden/unsupported. Relative travel follows the coordinate direction; reversal toggles the hardware mapping. Temperature converts Kelvin hundredths to Celsius and preserves the last valid reading on invalid temperature. Motion reports measured position independently of target; abort and zero confirm stopped position through device readback.

Source: `indigo_drivers/focuser_ioptron/indigo_focuser_ioptron.driver`.

### focuser_lacerta

Driver-specific use of existing properties: `FOCUSER_POSITION`, `FOCUSER_STEPS`, `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_TEMPERATURE`. Focuser controls are defined after connection. `FOCUSER_SPEED`, `FOCUSER_MODE` and `FOCUSER_COMPENSATION` remain hidden.

Backlash is 0–255 integer steps. Minimum position is fixed at zero; the configurable maximum is 300–65535 for firmware v1 and 300–250000 for v2/v3. Position and relative-step ranges follow the device maximum. SYNC updates coordinates without movement. Temperature NC (99.9) reports IDLE without replacing the last valid reading. An aborted move ends `FOCUSER_POSITION` and `FOCUSER_STEPS` ALERT at the stopped position; motion the driver did not command is published BUSY until it settles. Motion completion and abort publish measured position and final state; failed setting readback preserves the last confirmed value.

Source: `indigo_drivers/focuser_lacerta/indigo_focuser_lacerta.driver`.

### focuser_lakeside

Custom properties: `X_FOCUSER_ACTIVE_SLOPE`.

Driver-specific use of existing properties: `FOCUSER_POSITION`, `FOCUSER_STEPS`, `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_MODE`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`.

The position is read-only in the calibrated 0–65535 controller range; relative steps use the same range and clamp at the endpoints. Speed remains hidden. Backlash is an integer 0–65535 device setting. Compensation exposes an integer signed slope from -127 to 127 counts/C plus `DEADBAND` and `PERIOD` items from 0 to 65535, with two device-side profiles selected by `X_FOCUSER_ACTIVE_SLOPE`. Temperature is published in 0.5 C units. Motion completion, abort and idle polling publish measured position; abort is accepted only after a delayed stable-position check.

Source: `indigo_drivers/focuser_lakeside/indigo_focuser_lakeside.driver`.

### focuser_lunatico / rotator_lunatico shared

Custom properties: `AUX_GPIO_SENSORS`, `AUX_OUTLET_NAMES`, `AUX_POWER_OUTLET`, `AUX_SENSOR_NAMES`, `X_FOCUSER_MOTOR_TYPE`, `X_FOCUSER_MOTOR_WIRING`, `X_FOCUSER_POWER_CONTROL`, `X_FOCUSER_STEP_MODE`, `X_FOCUSER_TEMPERATURE_SENSOR`, `X_ROTATOR_MOTOR_TYPE`, `X_ROTATOR_MOTOR_WIRING`, `X_ROTATOR_POWER_CONTROL`, `X_ROTATOR_STEP_MODE`.

Driver-specific use of existing properties: `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`, `ROTATOR_BACKLASH`, `ROTATOR_DIRECTION`, `ROTATOR_LIMITS`, `ROTATOR_STEPS_PER_REVOLUTION`.

Each driver exposes seven logical devices: the Main port in the driver's own class, and the Exp and Third ports as a focuser, a rotator and a powerbox each. A port carries one stepper and one DB9 connector, so the devices of one port are mutually exclusive and the first one to connect claims it. Only the Main device publishes `DEVICE_PORT`, `DEVICE_PORTS` and `DEVICE_BAUDRATE`; the other devices open the controller through it.

The motor settings are per port and are therefore published by every stepper device, qualified by class: step mode (full or half), coil current for moving and for standing still as a percentage the driver scales into the controller's 0...1023 range, motor wiring (Lunatico or RF/Moonlite, combined with `FOCUSER_REVERSE_MOTION` or `ROTATOR_DIRECTION` into one controller value) and motor type (unipolar, bipolar, DC or step-dir). `X_FOCUSER_TEMPERATURE_SENSOR` selects the internal or the external probe and exists on focuser devices only.

`FOCUSER_SPEED` is a step rate in kHz that the driver sends as a microsecond range. `FOCUSER_LIMITS` and `ROTATOR_LIMITS` are the controller's software limits; a range spanning the full travel deletes them instead of writing a degenerate one. `FOCUSER_LIMITS` is also the range of `FOCUSER_POSITION` and `FOCUSER_STEPS`, and a change that is inverted, excludes the current position or arrives during a move is refused without a command. `FOCUSER_BACKLASH` and `ROTATOR_BACKLASH` are passed to the controller with each absolute move and are not applied to relative steps. Rotator angles are converted to steps against `ROTATOR_STEPS_PER_REVOLUTION` with `ROTATOR_LIMITS.MIN_POSITION` as the zero offset, and changing either of those re-syncs the controller's counter so the reported angle does not move. The powerbox outlets and GPIO sensors are addressed with horizontally flipped DB9 pins, so outlet 1 drives pin 4 and sensor 1 reads pin 8.

Source: `indigo_drivers/focuser_lunatico/indigo_focuser_lunatico.driver`, `indigo_drivers/rotator_lunatico/indigo_rotator_lunatico.driver`, `indigo_drivers/focuser_lunatico/shared/lunatico_shared.c`.

### focuser_mjkzz

Driver-specific use of existing properties: `FOCUSER_SPEED`, `FOCUSER_DIRECTION`, `FOCUSER_STEPS`, `FOCUSER_POSITION`, `FOCUSER_ABORT_MOTION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_TEMPERATURE`.

The controller exposes absolute GOTO through writable `FOCUSER_POSITION` in the signed -32768..32767 range and relative inward/outward movement through 0..1000 steps. Speed exposes the manufacturer-recommended integer range 0..3. Position is polled during motion and while idle; STOP returns and publishes the measured stopped position. Reverse motion, temperature and `FOCUSER_ON_POSITION_SET` remain hidden, so SYNC is not supported.

Source: `indigo_drivers/focuser_mjkzz/indigo_focuser_mjkzz.driver`.

### focuser_moonlite

Custom properties: `X_FOCUSER_STEPPING_MODE`.

Driver-specific use of existing properties: `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/focuser_moonlite/indigo_focuser_moonlite.driver`.

### focuser_mypro2

Custom properties: `X_COILS_MODE`, `X_SETTLE_TIME`, `X_STEP_MODE`.

Driver-specific use of existing properties: `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`, `DEVICE_PORT` (serial port or an `mfp://`, `tcp://` or `udp://` URL).

`FOCUSER_SPEED` selects the controller's slow, medium or fast motor speed as 0, 1 or 2. `FOCUSER_MODE` set to automatic withdraws `FOCUSER_ON_POSITION_SET`, `FOCUSER_SPEED`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_DIRECTION`, `FOCUSER_STEPS`, `FOCUSER_ABORT_MOTION` and `FOCUSER_BACKLASH` and republishes `FOCUSER_POSITION` read-only; manual mode restores them. `FOCUSER_BACKLASH` drives the controller's separate in and out backlash values with one number. `FOCUSER_LIMITS` writes its maximum to the controller and publishes what the controller confirms; the minimum is fixed at zero. `X_STEP_MODE` is reduced to full and half step on a Gemini board. `X_COILS_MODE` selects whether the coils stay energised while idle, and `X_SETTLE_TIME` is the controller's post-move delay in milliseconds. The three driver-defined properties are connection-dependent and are the ones saved by CONFIG.

Source: `indigo_drivers/focuser_mypro2/indigo_focuser_mypro2.driver`.

### focuser_nfocus

Driver-specific use of existing properties: `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_TEMPERATURE`.

`FOCUSER_SPEED` is exposed in the inherited 1..250 range and maps to the controller's outgoing speed byte as `255 - speed`; `FOCUSER_STEPS` is exposed as relative 0..999 steps with status-only completion. `FOCUSER_POSITION` and `FOCUSER_REVERSE_MOTION` remain hidden because nFOCUS does not expose absolute position or reverse-motion control through this driver. `FOCUSER_TEMPERATURE` is visible only when the controller reports an external sensor instead of `-888`.

Source: `indigo_drivers/focuser_nfocus/indigo_focuser_nfocus.driver`.

### focuser_nstep

Custom properties: `X_FOCUSER_PHASE_WIRING`, `X_FOCUSER_STEPPING_MODE`.

Driver-specific use of existing properties: `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_MODE`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/focuser_nstep/indigo_focuser_nstep.driver`.

### focuser_optec

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_COMPENSATION`, `FOCUSER_MODE`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/focuser_optec/indigo_focuser_optec.driver`.

### focuser_optecfl

Custom properties: `X_FOCUSER_TYPE`.

Driver-specific use of existing properties: `FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`.

`FOCUSER_LIMITS` is read-only: the maximum position is reported by the controller, follows the configured device type and is also the range of `FOCUSER_POSITION` and `FOCUSER_STEPS`. `FOCUSER_REVERSE_MOTION` is resolved by the driver because the FocusLynx protocol has no reverse command. `FOCUSER_SPEED` is hidden. Sync through `FOCUSER_ON_POSITION_SET` is refused for device types that must home. `FOCUSER_COMPENSATION` and `FOCUSER_MODE` are not implemented.

The driver exposes the hub's two logical focusers as `Optec FocusLynx #1` and `Optec FocusLynx #2`. They share one serial connection, so only the first device publishes `DEVICE_PORT` and `DEVICE_PORTS`; the second one opens the hub through it. Both publish their own `X_FOCUSER_TYPE`.

Source: `indigo_drivers/focuser_optecfl/indigo_focuser_optecfl.driver`.

### focuser_primaluce

Custom properties: `X_CALIBRATE`, `X_CALIBRATE_A`, `X_CONFIG`, `X_HOLD_CURR`, `X_LEDS`, `X_RUNPRESET`, `X_RUNPRESET_1`, `X_RUNPRESET_2`, `X_RUNPRESET_3`, `X_RUNPRESET_L`, `X_RUNPRESET_M`, `X_RUNPRESET_S`, `X_STATE`, `X_WIFI` (OFF, AP, STA; OFF is the access point mode with the access point switched off, and a change between STA and the access point restarts the controller, which is refused while the rotator is connected), `X_WIFI_AP` (SSID of 1–32 characters, WPA2 password of 8–63; shows what the device stored, it keeps the SSID in access point mode), `X_WIFI_STA` (the network to join; SSID of at most 32 characters, password of at most 63, empty for an open network; shows what the device stored), `X_WIFI_STATUS` (read-only: IP_ADDRESS and PORT to use in an `http://` port, the address on the joined network in station mode or the access point address; CONNECTION, the network state in station mode, `access point` or `off`; IDLE while the device cannot be reached over WiFi (not joined in station mode, or WiFi off); refreshed after a mode change and with the controller state).

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_BACKLASH`, `FOCUSER_POSITION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_TEMPERATURE`, `ROTATOR_ABORT_MOTION`, `ROTATOR_ON_POSITION_SET`, `ROTATOR_POSITION`, `ROTATOR_RELATIVE_MOVE` (shown; a move by the offset from the current angle, refused outside the `ROTATOR_POSITION` range, using the absolute move on every model).

Source: `indigo_drivers/focuser_primaluce/indigo_focuser_primaluce.c`.

### focuser_prodigy

Custom properties: `X_AUX_REBOOT.REBOOT` (powerbox reboot with delayed identity/readback confirmation), `X_FOCUSER_PARK.PARK` (encoder-zero movement with delayed completion and abort). Both switches reset after the request and are connect-scoped.

Driver-specific standard properties: `AUX_OUTLET_NAMES` (persistent, available before connection), `AUX_POWER_OUTLET`, `AUX_USB_PORT` (two channels each, powerbox-only interface); `FOCUSER_SPEED` (100–1000, controller readback), `FOCUSER_BACKLASH` (0–9999), `FOCUSER_LIMITS` (local software limits, default -999999–999999), `FOCUSER_ON_POSITION_SET` (GOTO/SYNC), `FOCUSER_TEMPERATURE`, measured `FOCUSER_POSITION`, `FOCUSER_STEPS` and `FOCUSER_ABORT_MOTION`. Inward relative commands retain positive device offsets. Reverse and automatic compensation are unsupported/hidden. The two logical devices share the focuser's serial port and transport lifetime; either can connect first.

Source: `indigo_drivers/focuser_prodigy/indigo_focuser_prodigy.driver`.

### focuser_qhy

Driver-specific use of existing properties: `FOCUSER_BACKLASH` remains hidden; `FOCUSER_COMPENSATION` exposes coefficient and threshold; `FOCUSER_LIMITS` provides local 0–2,000,000-step clamping and is the range of `FOCUSER_POSITION` and `FOCUSER_STEPS`, a change that excludes the current position or arrives during motion is refused; `FOCUSER_MODE` switches between manual controls and automatic temperature compensation; `FOCUSER_ON_POSITION_SET` selects GOTO or SYNC; `FOCUSER_REVERSE_MOTION` and `FOCUSER_SPEED` configure firmware; `FOCUSER_TEMPERATURE` publishes a five-sample mean using the outside probe with chip-temperature fallback.

Source: `indigo_drivers/focuser_qhy/indigo_focuser_qhy.driver`.

### focuser_robofocus

Custom properties: `X_FOCUSER_CONFIG`, `X_FOCUSER_POWER_CHANNELS`.

Driver-specific use of existing properties: `FOCUSER_LIMITS`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/focuser_robofocus/indigo_focuser_robofocus.driver`.

### focuser_steeldrive2

Custom properties: `X_NAME`, `X_PID_SETTINGS`, `X_RESET`, `X_SAVED_VALUES`, `X_SELECT_AMB_SENSOR`, `X_SELECT_PID_SENSOR`, `X_SELECT_TC_SENSOR`, `X_START_ZEROING`, `X_STATUS`, `X_USE_AUTO_DEW`, `X_USE_ENDSTOP`, `X_USE_PID`.

Driver-specific use of existing properties: `AUX_HEATER_OUTLET`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_ON_POSITION_SET`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`.

`FOCUSER_MODE` automatic is the controller's temperature compensation, which moves the focuser itself, so `FOCUSER_POSITION` is read-only there and relative moves and zeroing are refused. `FOCUSER_TEMPERATURE` is IDLE while the averaged sensors report -128 (no sensor).

Source: `indigo_drivers/focuser_steeldrive2/indigo_focuser_steeldrive2.driver`.

### focuser_usbv3

Custom properties: `X_FOCUSER_STEP_SIZE`.

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_COMPENSATION`, `FOCUSER_LIMITS`, `FOCUSER_MODE`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`, `FOCUSER_TEMPERATURE`.

Source: `indigo_drivers/focuser_usbv3/indigo_focuser_usbv3.c`.

### focuser_wemacro

Custom properties: `X_RAIL_CONFIG`, `X_RAIL_EXECUTE`, `X_RAIL_SHUTTER`.

Driver-specific use of existing properties: `FOCUSER_ABORT_MOTION`, `FOCUSER_DIRECTION`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `FOCUSER_SPEED`, `FOCUSER_STEPS`.

Source: `indigo_drivers/focuser_wemacro/indigo_focuser_wemacro.driver`.

### gps_gpsd

Driver-specific use of existing properties: `DEVICE_PORT` (gpsd host as `gpsd://host:port`, default port 2947), `GEOGRAPHIC_COORDINATES`, `GPS_ADVANCED`, `GPS_ADVANCED_STATUS`, `GPS_STATUS`, `UTC_TIME`. Elevation uses the gpsd `alt` field when present, otherwise `altMSL`, otherwise `altHAE`. A lost gpsd connection disconnects the device and reports `CONNECTION` ALERT.

Source: `indigo_drivers/gps_gpsd/indigo_gps_gpsd.driver`.

### gps_nmea

Custom properties: `X_GPS_SELECTED_SYSTEM`.

Driver-specific use of existing properties: `GEOGRAPHIC_COORDINATES`, `GPS_ADVANCED`, `UTC_TIME`.

Source: `indigo_drivers/gps_nmea/indigo_gps_nmea.c`.

### guider_asi

Driver-specific use of existing properties: `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`.

Source: `indigo_drivers/guider_asi/indigo_guider_asi.driver`.

### guider_cgusbst4

Driver-specific use of existing properties: `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`.

Source: `indigo_drivers/guider_cgusbst4/indigo_guider_cgusbst4.c`.

### guider_gpusb

Driver-specific use of existing properties: `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`.

Source: `indigo_drivers/guider_gpusb/indigo_guider_gpusb.c`.

### mount_asi

Custom properties: `X_BUZZER`, `X_MAX_SLEW_SPEED`, `X_MERIDIAN`, `X_MERIDIAN_LIMIT`, `X_MOUNT_MODE`.

Driver-specific use of existing properties: `MOUNT_ALIGNMENT_RESET`, `MOUNT_GUIDE_RATE`, `MOUNT_HOME`, `MOUNT_INFO`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_PARK_SET`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_SLEW_RATE`, `MOUNT_TRACKING`, `MOUNT_TRACK_RATE`, `UTC_TIME`.

Source: `indigo_drivers/mount_asi/indigo_mount_asi.c`.

### mount_ioptron

Custom properties: `X_MOUNT_MERIDIAN_HANDLING`, `X_MOUNT_MERIDIAN_LIMIT`, `X_PROTOCOL_VERSION`.

Driver-specific use of existing properties: `GEOGRAPHIC_COORDINATES`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `GUIDER_RATE`, `MOUNT_ABORT_MOTION`, `MOUNT_EQUATORIAL_COORDINATES`, `MOUNT_GUIDE_RATE`, `MOUNT_HOME`, `MOUNT_INFO`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_PARK_SET`, `MOUNT_PEC`, `MOUNT_PEC_TRAINING`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_SLEW_RATE`, `MOUNT_STATE`, `MOUNT_TRACKING`, `MOUNT_TRACK_RATE`, `MOUNT_TRACK_RATE_OFFSET`, `UTC_TIME`.

`MOUNT_TRACK_RATE_OFFSET` has the `RA` item only, within ±0.1504 "/s (HC8407, protocols 1.0 and 2.0), ±7.5205 "/s (2.5) or ±13.537 "/s (3.0), quantized to the 0.0001 × sidereal step of the mount; a non-zero offset is applied as the custom rate (`:RT4`, `:RR`) and needs `MOUNT_TRACK_RATE.SIDEREAL`, selecting another rate resets it to 0. A custom rate found at connect is read back with `:GTR` (3.0) or returned to the sidereal rate (older protocols).

Source: `indigo_drivers/mount_ioptron/indigo_mount_ioptron.c`.

### mount_lx200

Custom properties: `X_ALTITUDE_LIMITS`, `X_AP_PARK_POSITION`, `X_AP_SYNC_MODE`, `X_GEMINI_PARK_POSITION`, `X_GEMINI_STARTUP`, `X_MOUNT_MODE`, `X_MOUNT_TYPE`, `X_NYX_LEVELER`, `X_NYX_WIFI_AP`, `X_NYX_WIFI_CL`, `X_NYX_WIFI_RESET`, `X_ONSTEP_AUTOMATIC_MERIDIAN_FLIP`, `X_ONSTEP_MERIDIAN_LIMITS`, `X_ONSTEP_PREFERRED_PIER_SIDE`, `X_TOUPTEK_BUZZER`, `X_TOUPTEK_MERIDIAN`, `X_TOUPTEK_MERIDIAN_OFFSET`, `X_TOUPTEK_SPEED_LIMIT`, `X_TOUPTEK_STATUS`, `X_ZWO_BUZZER`, `X_ZWO_MAX_SLEW_SPEED`, `X_ZWO_MERIDIAN`, `X_ZWO_MERIDIAN_LIMIT`.

Driver-specific use of existing properties: `AUX_HEATER_OUTLET`, `AUX_INFO`, `AUX_POWER_OUTLET`, `AUX_WEATHER`, `FOCUSER_POSITION`, `FOCUSER_REVERSE_MOTION`, `GUIDER_RATE`, `MOUNT_ALIGNMENT_RESET`, `MOUNT_GUIDE_RATE`, `MOUNT_HOME`, `MOUNT_HOME_SET`, `MOUNT_INFO`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_PARK_SET`, `MOUNT_PEC`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_SLEW_RATE`, `MOUNT_STATE`, `MOUNT_TRACKING`, `MOUNT_TRACK_RATE`, `UTC_TIME`.

`X_MOUNT_TYPE.CLASSIC` explicitly selects the original Meade LX200 Classic. It uses the documented quartz/manual tracking-frequency commands, exposes time/location and motion, and hides unsupported adjustable guide-rate, tracking-switch, park and home properties. Its guider uses host-timed `RG` plus directional `M`/`Q` commands at the fixed controller guide speed, with independent axes and replacement/zero-stop semantics. Guiding conflicts with manual motion or a driver GOTO are rejected. `GENERIC` retains its existing compatibility behavior.

`X_AP_SYNC_MODE` (Astro-Physics GTO only, persistent) chooses how a sync reaches the servo controller: `RCAL` (default) recalibrates with `:CMR#` and keeps the side of the pier the controller knows, `SYNC` sends `:CM#`, which also redefines the side of the pier and is meant for the first calibration after the mount was moved through the clutches.

`X_AP_PARK_POSITION` (Astro-Physics GTO only, persistent, shown when the controller has firmware park positions: every GTOCP5/6, and a GTOCP3/4 that reports them) chooses where a park ends: `CURRENT` (default) parks where the mount stands with `:KA#`, `PARK1` to `PARK5` stop the tracking and let the controller slew to that park position itself with `$K1#` to `$K5#`; `MOUNT_PARK` stays busy until `:GOS#` reports the mount parked.

`X_GEMINI_STARTUP` (Losmandy Gemini, persistent, defined also while the mount is not connected, but only while `X_MOUNT_TYPE` is `DETECT` or `GEMINI`; it is deleted when another type is selected or detected) selects the startup mode the driver chooses when a Gemini that was just switched on waits for it: `COLD` (default) cold start with `bC#`, `WARM` warm start with `bW#`, `WARM_RESTART` warm restart with `bR#`. The connection waits until the controller reports it is ready.

`X_GEMINI_PARK_POSITION` (Losmandy Gemini only, persistent) chooses where `MOUNT_PARK` parks: `STARTUP` (default) the counterweight-down startup position with `:hC#`, `HOME` the home position with `:hP#`, `ZENITH` the zenith with `:hZ#`, which Level 4 refuses.

On a Gemini, `MOUNT_GUIDE_RATE` and the guider's `GUIDER_RATE` show and set the one guiding speed of both axes (20 % to 80 % of the sidereal rate), and `MOUNT_TRACK_RATE` is read from the mount at connect.

`X_ZWO_MERIDIAN` (ZWO AM, firmware 1.2.4 and later) sets what the mount does at the meridian: `AUTO_FLIP_AT_LIMIT` flips automatically at the limit, `TRACK_PASSED_MERIDIAN` keeps tracking past the meridian up to the limit. `X_ZWO_MERIDIAN_LIMIT.LIMIT` is that limit in degrees past the meridian (−15 to 15, negative before it). Both are read from the mount at connect.

`X_ZWO_MAX_SLEW_SPEED` (ZWO AM) chooses the highest slew speed: `LOW` 720 times and `HIGH` 1440 times the sidereal rate.

`X_MOUNT_TYPE.TOUPTEK` selects the ToupTek SH20, which autodetection recognises from its `:GVP#` product name. `X_MOUNT_MODE` shows its equatorial or alt-az mode, read only because a change needs a restart of the mount. `MOUNT_HOME` has the items `HOME`, which slews to the home position, and `AWAY`, the status alone, and in equatorial mode also `SEARCH`, which finds the home position with the home sensors (`:MFH#`), also at home, with tracking stopped first and left off; each axis has to start within 30° of its mechanical home, and the driver refuses the search when the position the mount reports puts an axis more than 20° from it (in the southern hemisphere the declination axis only). `MOUNT_PARK` shows the park state the mount reports. `X_TOUPTEK_BUZZER` sets the buzzer volume, `OFF`, `LOW` or `HIGH`. `X_TOUPTEK_MERIDIAN` (equatorial mode only) sets what the mount does at the meridian: `AUTO_FLIP` flips automatically, `RESUME_TRACKING` resumes tracking after the flip. `X_TOUPTEK_MERIDIAN_OFFSET` (equatorial mode only) sets the meridian flip offset `OFFSET`, −15 to +15. ToupTek does not document the unit, the sign or the range of the offset; like `X_ZWO_MERIDIAN_LIMIT` of the ZWO AM and the INDI SH20 driver it is taken as degrees past the meridian, negative before it. An offset outside −15 to +15 set on the hand controller is shown as the mount has it. A change of either property first reads the current settings from the mount and sends the other one's settings as read, so a change made on the hand controller is kept and shown; when they cannot be read, nothing is sent and the changed property ends ALERT. Both are read at connect and, like `X_TOUPTEK_BUZZER`, on every fifth status poll, so a change on the hand controller is shown; they are published only when they changed, and not read while a change requested by a client is pending. `X_TOUPTEK_SPEED_LIMIT` sets the speed limit, `LIMIT_720` or `LIMIT_1440` times the sidereal rate, which also limits goto, park and home and is the rate of the `MAX` slew rate; it changes only while the mount stands with tracking off and is read at connect and before every manual motion. When the mount reports an unknown limit configuration neither item is selected, the property is ALERT and manual motion is refused. `X_TOUPTEK_STATUS` (read only) shows the device status: `MOTOR_ERROR` (`Absent`, `Present`), `PROTECTION` (`Clear`, `Acting`, `Locked`), `INITIALIZATION` (`Complete`, `Incomplete`), `BRAKE` (`Off`, `On`) and `AUTO_FLIP` (`Standby`, `Waiting`, `Ready`, `Moving`, `Disabled`). It is OK, ALERT while a motor error, an acting or locked protection or an incomplete initialization is reported, during which goto, manual motion, park, home and guiding are refused, and IDLE while the status cannot be read.

On a ZWO AM with firmware 1.2.4 and later, `MOUNT_ALIGNMENT_RESET` also clears the multi-star calibration of the mount with `:NSC#`. From firmware 1.1.1 the driver reads why tracking stopped and sends it as a message, for example when the mount reaches the meridian limit without an automatic flip.

Source: `indigo_drivers/mount_lx200/indigo_mount_lx200.c`.

### mount_mxhd

Driver-specific use of existing properties: `GUIDER_RATE`, `MOUNT_GUIDE_RATE`, `MOUNT_HOME`, `MOUNT_INFO`, `MOUNT_PARK`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_STATE`, `MOUNT_TRACK_RATE`, `UTC_TIME`.

Source: `indigo_drivers/mount_mxhd/indigo_mount_mxhd.c`.

### mount_nexstar

Custom properties: `X_COMMAND_GUIDE_RATE`, `X_TRACKING_MODE`.

On Advanced VX, `X_COMMAND_GUIDE_RATE` retains its legacy `GUIDE_50` and `GUIDE_100` item names for client compatibility, while its displayed item labels describe the actual fixed hand-control indices 1 and 2 (manual nominal 2x and 4x sidereal). These command rates are separate from `MOUNT_GUIDE_RATE`, which configures the ST4 autoguide percentage.

On SynScan V4 hand controllers, `X_COMMAND_GUIDE_RATE` selects fixed HC motion indices 1 and 2 (manual nominal 1x and 8x sidereal). `MOUNT_GUIDE_RATE` is hidden because SynScan serial protocol 3.3 does not define the Celestron ST4-rate read/write commands used by that property.

Driver-specific use of existing properties: `GEOGRAPHIC_COORDINATES`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `MOUNT_ABORT_MOTION`, `MOUNT_EQUATORIAL_COORDINATES`, `MOUNT_GUIDE_RATE`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_PARK_POSITION`, `MOUNT_PARK_SET` (CURRENT reads mechanical axes from the HC and stores the inverse park-command encoding, including signed DEC), `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_SLEW_RATE`, `MOUNT_TRACKING`, `MOUNT_TRACK_RATE`, `UTC_TIME`.

Source: `indigo_drivers/mount_nexstar/indigo_mount_nexstar.driver`; generated output in `indigo_drivers/mount_nexstar/indigo_mount_nexstar.c`.

### mount_nexstaraux

Driver-specific use of existing properties: `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `GUIDER_RATE`, `MOUNT_ABORT_MOTION`, `MOUNT_EQUATORIAL_COORDINATES`, `MOUNT_GUIDE_RATE`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_STATE`, `MOUNT_TRACKING`, `MOUNT_TRACK_RATE`.

Source: `indigo_drivers/mount_nexstaraux/indigo_mount_nexstaraux.c`.

### mount_nyx

Custom properties: `X_MOUNT_MODE`, `X_MERIDIAN_LIMIT`.

Driver-specific use of existing properties: `GEOGRAPHIC_COORDINATES`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `MOUNT_ABORT_MOTION`, `MOUNT_EPOCH`, `MOUNT_EQUATORIAL_COORDINATES`, `MOUNT_GUIDE_RATE`, `MOUNT_HOME`, `MOUNT_INFO`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_PARK_SET`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_SLEW_RATE`, `MOUNT_TRACKING`, `MOUNT_TRACK_RATE`, `UTC_TIME`.

`X_MOUNT_MODE` is a read-only switch property with the items `EQUATORIAL` and `ALTAZ`, the mode the mount runs in (`:GXEM#`); it is changed with the software of the manufacturer. `X_MERIDIAN_LIMIT` has the items `EAST` and `WEST`, the meridian limits in minutes of time, -180 to 180, integer (`:GXE9#`, `:GXEA#`, `:SXE9,n#`, `:SXEA,n#`). They are written to the mount and read back; the property shows what the mount holds, with ALERT when it did not take the requested limits.

`MOUNT_EPOCH` is 0 by default, the mount takes and reports coordinates of the current epoch. `MOUNT_GUIDE_RATE` has one rate for both axes, a request is rounded to 25, 50 or 100 %. `MOUNT_TRACK_RATE` offers sidereal, solar, lunar and King. `MOUNT_PARK`, `MOUNT_HOME`, `MOUNT_TRACKING` and `MOUNT_TRACK_RATE` follow changes made outside INDIGO. `MOUNT_HOME` and `MOUNT_PARK_SET` have one item. `UTC_TIME` accepts UTC offsets with 30 and 45 minutes, such as `5.75`. The guide pulses are limited to 3000 ms and refused while the mount is parked or slews. `MOUNT_EQUATORIAL_COORDINATES` is ALERT, with the reason in a message, while a mount with firmware 2 reports a fault in `:GU#`; `MOUNT_EQUATORIAL_COORDINATES`, `MOUNT_PARK` and `MOUNT_HOME` end in ALERT when the mount stops making progress or slews for more than 15 minutes (not while a meridian flip waits at home, firmware 1 only), `MOUNT_ABORT_MOTION` when the mount still slews 5 s after it.

Source: `indigo_drivers/mount_nyx/indigo_mount_nyx.driver`; generated output in `indigo_drivers/mount_nyx/indigo_mount_nyx.c`.

### mount_pmc8

Custom properties: `CONNECTION_MODE`, `MOUNT_TYPE` (`AUTO`, `G11`, `TITAN`, `EXOS-2`, `iEXOS-100`).

Driver-specific use of existing properties: `GUIDER_RATE`, `MOUNT_GUIDE_RATE`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_SIDE_OF_PIER`.

Source: `indigo_drivers/mount_pmc8/indigo_mount_pmc8.driver`; generated output in `indigo_drivers/mount_pmc8/indigo_mount_pmc8.c`.

### mount_rainbow

Custom properties: `X_RAINBOW_POWER`, `X_RAINBOW_STATUS`, `X_RAINBOW_TEMPERATURE`.

Driver-specific use of existing properties: `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `MOUNT_GUIDE_RATE`, `MOUNT_HOME`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_PARK_POSITION`, `MOUNT_PARK_SET`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_TRACK_RATE`, `UTC_TIME`.

`MOUNT_PARK` slews to `MOUNT_PARK_POSITION` by its altitude and azimuth and stops tracking there; unparking starts tracking. `MOUNT_HOME` finds the mechanical origin of the mount. `MOUNT_TRACK_RATE` offers sidereal, solar and lunar, `MOUNT_GUIDE_RATE` 10 to 100 %. The guider device pulses at the guide rate.

While the mount searches for home, a GOTO, sync, park and manual move are refused; while a guiding pulse runs, a GOTO, park, homing and manual move are refused (a sync is accepted); a GOTO or park refuses a manual move and homing, a manual move refuses homing. The guider refuses a pulse during a slew, a manual move, a search for home and while parked.

The following are read-only and defined only on a mount that answers their queries at connect. `MOUNT_SIDE_OF_PIER` is read from the axis angles (`:CG3#`, `:CY#`). `X_RAINBOW_POWER` has the input voltage `VOLTAGE` [V] and the motor power `RA_MOTOR`, `DEC_MOTOR` [%]. `X_RAINBOW_TEMPERATURE` has the temperatures `BOARD`, `RA_MOTOR` and `DEC_MOTOR` [°C]. `X_RAINBOW_STATUS` is a light property: `TCS` (telescope control system), `RA_MOTOR` and `DEC_MOTOR` are OK, or ALERT when the mount asks for a check; `HOME`, shown when the mount reports its home sensor, is OK once home was found.

Source: `indigo_drivers/mount_rainbow/indigo_mount_rainbow.c`.

### mount_starbook

Custom properties: `X_STARBOOK_RESET`, `X_STARBOOK_TIMEZONE`.

Driver-specific use of existing properties: `MOUNT_GUIDE_RATE`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_PARK_POSITION`, `MOUNT_PARK_SET`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_TRACKING`, `MOUNT_TRACK_RATE`, `UTC_TIME`.

Source: `indigo_drivers/mount_starbook/indigo_mount_starbook.driver`.

### mount_synscan

Custom properties: `X_MOUNT_AUTOHOME`, `X_MOUNT_AUTOHOME_SETTINGS`, `X_MOUNT_ENCODER_POSITION`, `X_MOUNT_OPERATING_MODE`, `X_MOUNT_STEP_POSITION`, `X_MOUNT_USE_ENCODERS`, `X_POLARSCOPE`.

Driver-specific use of existing properties: `CCD_ABORT_EXPOSURE`, `CCD_EXPOSURE`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `GUIDER_RATE`, `MOUNT_ABORT_MOTION`, `MOUNT_ALIGNMENT_DELETE_POINTS`, `MOUNT_ALIGNMENT_MODE`, `MOUNT_ALIGNMENT_SELECT_POINTS`, `MOUNT_EPOCH`, `MOUNT_EQUATORIAL_COORDINATES`, `MOUNT_GUIDE_RATE`, `MOUNT_HOME`, `MOUNT_HOME_POSITION`, `MOUNT_HOME_SET`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_PARK`, `MOUNT_PARK_POSITION`, `MOUNT_PARK_SET`, `MOUNT_PEC`, `MOUNT_PEC_TRAINING`, `MOUNT_RAW_COORDINATES`, `MOUNT_SIDE_OF_PIER`, `MOUNT_STATE`, `MOUNT_TRACKING`, `MOUNT_TRACK_RATE`.

`X_MOUNT_ENCODER_POSITION` is a read-only number property in the alignment group with the items `RA` and `DEC`: the signed counts of the encoders of the axes exactly as the motor controller reports them with `:d1` and `:d2` (the 24-bit reply minus 0x800000), without scaling, zero position or conversion to angles. Their resolution depends on the mount model (an AZ-GTi counts 1068 per revolution against 2073600 motor steps), so the driver does not interpret them. The position poll reads them in every state of `X_MOUNT_USE_ENCODERS`. It is defined only when the mount reports an encoder on at least one axis, the condition that also defines `X_MOUNT_USE_ENCODERS`; an axis without an encoder shows 0, and a failed reading publishes ALERT with the last values.

`X_MOUNT_STEP_POSITION` is a read-only number property in the alignment group with integer items `RA` and `DEC` in the range -8388608 to 8388607. Each value is the motor controller's 24-bit `:j1` or `:j2` step counter minus `0x800000`, in motor microsteps. It is available on every connected SynScan mount, including models without auxiliary encoders such as the Wave 100i; it does not depend on `X_MOUNT_USE_ENCODERS`. Both values come from the same successful pair of existing coordinate reads, without extra controller commands. If either read fails, both last valid values are retained with ALERT; the next successful pair restores OK. A connection without a valid first pair starts in ALERT, so clients must check the state before using the values.

For each axis, let `N` be its controller-reported microsteps per axis revolution (`:a1` for RA, `:a2` for DEC, already read by the driver at connection; use the value for the actual mount and axis). A count difference `delta` is an axis rotation of `360 * delta / N` degrees in the increasing-counter direction. The driver's nominal Home reference is `RA = 0`, `DEC = floor(N_DEC / 4)`, so angles from that reference are `360 * RA / N_RA` and `360 * (DEC - floor(N_DEC / 4)) / N_DEC`. This remains meaningful at the celestial pole, where sky right ascension does not identify the mechanical RA axis position. The driver's internal coordinate zeros are a quarter revolution below the nominal Home on each axis; they are not subtracted from this property. A custom `MOUNT_HOME_POSITION` can select a different Home destination.

These are controller counters, not absolute mechanical encoders or sky coordinates: alignment/sync does not change this reference, while counter initialization/restoration, automatic homing and firmware corrections from enabled dual encoders can change it. Their 24-bit range wraps after `2^24` steps, not necessarily after one axis revolution; account for wrap when taking differences. Relate the increasing-counter direction and the nominal reference to the physical installation before using them for mechanical limits. The property supplies the counter readings, not collision detection or a guarantee of the mount's physical position.

`X_MOUNT_USE_ENCODERS` (items `RA` and `DEC`) switches the dual encoders of the motor controller on or off (`:W..04` / `:W..05`) and nothing else: the coordinates, the side of pier and the saved park position always come from the step counters (`:j`). Switching an encoder on lets the controller correct the step counter of that axis from its encoder; an AZ-GTi re-bases the counter at once when the two disagree, which the driver publishes right away and which can shift the pointing until the next sync. The driver sends the selection when it connects, before reading the axes, so the controller and the item agree: a new driver starts with both off.

Source: `indigo_drivers/mount_synscan/indigo_mount_synscan.driver`.

### mount_temma

Custom properties: `X_TEMMA_CORRECTION_SPEED`, `X_TEMMA_HIGH_SPEED`, `X_TEMMA_ZENITH`.

Driver-specific use of existing properties: `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_PARK_POSITION`, `MOUNT_PARK_SET`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `UTC_TIME`.

Source: `indigo_drivers/mount_temma/indigo_mount_temma.c`.

### rotator_asi

Custom properties: `CAA_BEEP_ON_MOVE`, `CAA_CUSTOM_SUFFIX`.

Driver-specific use of existing properties: `ROTATOR_BACKLASH`, `ROTATOR_DIRECTION`, `ROTATOR_LIMITS`, `ROTATOR_ON_POSITION_SET`, `ROTATOR_RELATIVE_MOVE`.

Incoming property values use framework validation. Absolute and computed relative targets must fit the configured device limits, without wrapping or clamping. Position and relative-move states report SDK failures together and stay busy while motor or hand-controller motion is reported. Abort cannot stop hand-controller motion and reports alert until the user releases the controller and retries. Maximum-limit writes use SDK readback; the minimum remains fixed at zero. Failed custom-suffix writes restore the last confirmed suffix.

Sources: `indigo_drivers/rotator_asi/indigo_rotator_asi.driver`, generated `indigo_drivers/rotator_asi/indigo_rotator_asi.c`.

### rotator_falcon

Driver-specific use of existing properties: `ROTATOR_ABORT_MOTION`, `ROTATOR_DIRECTION`, `ROTATOR_POSITION`, `ROTATOR_RELATIVE_MOVE`.

Source: `indigo_drivers/rotator_falcon/indigo_rotator_falcon.c`.

### rotator_optec

Custom properties: `X_HOME`, `X_RATE`, `X_ROTATE`.

Driver-specific use of existing properties: `ROTATOR_ABORT_MOTION`, `ROTATOR_DIRECTION`, `ROTATOR_ON_POSITION_SET`, `ROTATOR_POSITION`.

Source: `indigo_drivers/rotator_optec/indigo_rotator_optec.driver`; generated output in `indigo_drivers/rotator_optec/indigo_rotator_optec.c`.

### rotator_wa

Custom properties: `X_SET_ZERO_POSITION`.

Driver-specific use of existing properties: `ROTATOR_ABORT_MOTION`, `ROTATOR_BACKLASH`, `ROTATOR_DIRECTION`, `ROTATOR_ON_POSITION_SET`, `ROTATOR_POSITION_OFFSET`, `ROTATOR_RAW_POSITION`, `ROTATOR_RELATIVE_MOVE`.

Source: `indigo_drivers/rotator_wa/indigo_rotator_wa.driver`; generated output in `indigo_drivers/rotator_wa/indigo_rotator_wa.c`.

### system_alpaca

Custom properties: `X_ALPACA_COVER_ABORT_MOTION`, `X_ALPACA_DEVICES`, `X_ALPACA_DEVICE_STATUS`, `X_ALPACA_DISCOVER`, `X_ALPACA_DISCOVERY`, `X_ALPACA_DISCOVERY_SETTINGS`, `X_ALPACA_DISCOVERY_TARGETS`, `X_ALPACA_DOME_PARK_SET`, `X_ALPACA_DOME_SLAVED`, `X_ALPACA_GAIN`, `X_ALPACA_MECHANICAL_POSITION`, `X_ALPACA_MOUNT_AXES`, `X_ALPACA_OFFSET`, `X_ALPACA_POLLING`, `X_ALPACA_SAFETY`, `X_ALPACA_SENSOR`, `X_ALPACA_SERVERS`, `X_ALPACA_SERVER_STATUS`, `X_ALPACA_SETTLE_TIME`, `X_ALPACA_STEP_SIZE`, `X_ALPACA_SWITCH_ABORT`, `X_ALPACA_SWITCH_INFO`, `X_ALPACA_SWITCH_VALUES`, `X_ALPACA_TIMEOUTS`, `X_ALPACA_WEATHER_AGE`, `X_ALPACA_WEATHER_AVERAGE_PERIOD`, `X_ALPACA_WEATHER_REFRESH`, `X_ALPACA_WEATHER_SENSORS`.

Driver-specific use of existing properties: `CONNECTION` (hidden on the bridge device), `INFO` (proxy devices: `DEVICE_MODEL` is the Alpaca `Description`, `DEVICE_FIRMWARE_REVISION` is labelled "Alpaca driver" and holds `DriverVersion (DriverInfo)`, `DEVICE_HARDWARE_REVISION` is labelled "Alpaca interface version", `DEVICE_SERIAL_NUMBER` is labelled "Alpaca UniqueID"), `SIMULATION` (hidden on proxy devices).

The driver always attaches the bridge device `Alpaca` and one proxy device for every Alpaca device that is not switched off in `X_ALPACA_DEVICES`. A proxy is named `ALPACA <DeviceName>`: every occurrence of "alpaca" in the DeviceName is removed in any letter case (also inside a word), repeated spaces are collapsed, spaces and `-`, `_`, `:` left at either end are trimmed, every `@` is replaced by `-`, and the DeviceType is used when nothing is left (e.g. `Alpaca Focuser Simulator - 0` becomes `ALPACA Focuser Simulator - 0`, a device named `Alpaca` of type Telescope becomes `ALPACA Telescope`). Devices of the same name are numbered `#2`, `#3`, … in the order of their UniqueIDs among the devices of that name the servers list; a proxy keeps its name while it is attached. A camera or telescope that can pulse guide gets a secondary `... (guider)` device while it is connected. The custom properties of the bridge device `Alpaca` come first, those of the proxy devices follow by device class. The properties of a proxy device are defined while it is connected, unless stated otherwise.

`X_ALPACA_DISCOVERY` (`ENABLED`, `DISABLED`) decides whether the periodic cycle sends the UDP discovery request; the cycle itself always runs every `INTERVAL` seconds and asks the known servers for their devices. `X_ALPACA_DISCOVERY_SETTINGS` holds `PORT` (32227), `INTERVAL` (s), `TIMEOUT` (ms), `POLLS` and `RETENTION` (cycles a silent server is kept). `X_ALPACA_DISCOVERY_TARGETS` (`TARGETS`) is a list of IPv4 `address[:port]` the request is sent to instead of the broadcast. `X_ALPACA_DISCOVER` (`DISCOVER`) runs one cycle now. `X_ALPACA_SERVERS` holds the manually added servers in `LIST` (`host:port, ...`); `ADD` and `REMOVE` edit the list. `X_ALPACA_SERVER_STATUS` (read-only, one item per server named `host:port`) starts with `ONLINE`, `SILENT`, `OFFLINE`, `IGNORED` or `UNSUPPORTED`. `X_ALPACA_DEVICES` has one switch per known Alpaca device, named by its UniqueID in lower case with unsafe characters replaced by `_` (with a hash of the UniqueID appended when a character was replaced or it is too long). Every device is proxied by default; a device whose switch is turned off is detached and stays off, and its switch is saved by CONFIG under its key, so it is still off after a restart and every later discovery. A device switched off by its key before any server lists it is listed as `OFFLINE` until it appears; a device that is on and no longer listed by any server is removed from the list. At most 32 proxy devices exist: further devices that are on wait as `FAILED` with the reason in `X_ALPACA_DEVICE_STATUS` and a message on the bridge, and get a proxy as soon as another device is switched off. `X_ALPACA_DEVICE_STATUS` (read-only, same item names) starts with `AVAILABLE` (listed, switched off), `ATTACHED`, `OFFLINE`, `FAILED` or `UNSUPPORTED`. `X_ALPACA_TIMEOUTS` holds `ESTABLISH`, `STANDARD` and `LONG` (s), `X_ALPACA_POLLING` holds `IDLE` and `ACTIVE` (s). All but the two status properties and `X_ALPACA_DISCOVER` are saved by CONFIG.

Camera proxies (CCD). `X_ALPACA_SENSOR` (text, read-only): `NAME` (SensorName), `TYPE` (SensorType as `Monochrome`, `Color`, `Bayer <pattern>` for an RGGB sensor with BayerOffsetX/Y applied, `CMYG`, `CMYG2`, `LRGB`; empty if the camera does not report it), `FULL_WELL_CAPACITY` (FullWellCapacity in electrons; empty if not reported); not defined if the camera reports none of the three. `X_ALPACA_GAIN` and `X_ALPACA_OFFSET` (switch, one of many, saved by CONFIG) exist only for a camera whose Gain / Offset is the index of a name in Gains / Offsets: one item per name, `GAIN_<index>` / `OFFSET_<index>`, labelled with the name; `CCD_GAIN` / `CCD_OFFSET` are hidden for such a camera and used, with the limits of the camera, for a camera with GainMin..GainMax / OffsetMin..OffsetMax. `CCD_EGAIN` only if ElectronsPerADU is implemented. `CCD_MODE` has the items `MODE_<index>` labelled with ReadoutModes if the camera has at least two readout modes, otherwise `BIN_NxN` items for the square binnings, which select the binning and the whole sensor. `CCD_READ_MODE` only if CanFastReadout (`HIGH_SPEED` is FastReadout). `CCD_BIN` is read-only if MaxBinX = MaxBinY = 1, and both items are kept equal unless CanAsymmetricBin. `CCD_FRAME` is in unbinned pixels, moved onto the binned pixels of the current binning; `BITS_PER_PIXEL` is 8, 16, 24 or 48 as the camera delivers and cannot be chosen. `CCD_EXPOSURE` takes limits and step from ExposureMin / ExposureMax / ExposureResolution. `CCD_COOLER` only if CoolerOn is implemented; `CCD_TEMPERATURE` only if CCDTemperature is implemented, read-write with SetCCDTemperature as target if CanSetCCDTemperature; `CCD_COOLER_POWER` only if CanGetCoolerPower. `CCD_STREAMING` is always hidden. `CCD_ABORT_EXPOSURE` sends AbortExposure (StopExposure if the camera can only stop), also when no exposure of this connection runs. A property whose setter the camera answers with NotImplemented is redefined read-only for the rest of the connection.

Telescope proxies (mount). `MOUNT_TRACK_RATE_OFFSET` maps `RA` to RightAscensionRate × 15.0410686 (seconds of RA per sidereal second to "/s) and `DEC` to DeclinationRate; it is visible if the telescope reports CanSetRightAscensionRate or CanSetDeclinationRate and has the `DEC` item only with CanSetDeclinationRate. Without CanSetRightAscensionRate `RA` stays 0: a non-zero `RA` is refused with ALERT while `DEC` is still applied. `MOUNT_EPOCH` follows EquatorialSystem (0 for equTopocentric, 2000, 2050, 1950; read-only) and is writable only for equOther or when the member is missing. `MOUNT_ON_COORDINATES_SET` has `TRACK` (CanSlewAsync), `SYNC` (CanSync) and `SLEW` (CanSlewAsync and CanSetTracking); with none of them it is hidden and `MOUNT_EQUATORIAL_COORDINATES` is read-only. `MOUNT_PARK` is hidden without CanPark and CanUnpark; `MOUNT_PARK_SET` has only `CURRENT` (SetPark) and is hidden without CanSetPark; `MOUNT_HOME` has only `HOME` and is hidden without CanFindHome. `MOUNT_TRACKING`, `MOUNT_GUIDE_RATE` and `MOUNT_SIDE_OF_PIER` are read-only without CanSetTracking, CanSetGuideRates and CanSetPierSide. `MOUNT_TRACK_RATE` has the items of TrackingRates (`SIDEREAL`, `SOLAR`, `LUNAR`, `KING`) and is hidden when there are none. `MOUNT_MOTION_DEC.NORTH` always moves toward the north celestial pole: the secondary MoveAxis rate is inverted when SideOfPier is pierWest (read when the motion starts; not inverted when SideOfPier is unknown or not implemented); `MOUNT_MOTION_RA.WEST` is always a positive primary rate. `X_ALPACA_MOUNT_AXES` (switch, one of many, saved by CONFIG): `MECHANICAL` (default) is this ASCOM convention; `SKY` is for a telescope whose MoveAxis moves in sky directions, a positive primary rate east and a positive secondary rate south on both sides of the pier (the Pegasus NYX-101): both rates are negated and the pier side is not read. `X_ALPACA_SETTLE_TIME` (number, `TIME` in s, 0..10, default 0, saved by CONFIG): a goto, park, search for home, pier flip or MoveAxis requested sooner than this after the end of the last motion is held, its property BUSY and `MOUNT_ABORT_MOTION` cancelling it, until the time has passed, for a telescope that ignores motion commands right after a slew (the NYX-101 needs about 2 s). Both are settings of the driver, never sent to the telescope, and defined while the telescope is connected. `MOUNT_MOTION_RA`, `MOUNT_MOTION_DEC` and `MOUNT_SLEW_RATE` are hidden for axes without CanMoveAxis or usable AxisRates; the four slew rates are the allowed rates nearest to 1x, 32x and 256x sidereal and the fastest one. `MOUNT_GUIDE_RATE` (max 1000 %), `MOUNT_SIDE_OF_PIER`, `UTC_TIME` (one item, `TIME`), `MOUNT_SET_HOST_TIME` and `MOUNT_TRACK_RATE` are hidden when the telescope does not implement the member. `GEOGRAPHIC_COORDINATES` is the site of the telescope if it reports SiteLatitude and SiteLongitude, otherwise an INDIGO setting. `MOUNT_STATE` is visible. `MOUNT_INFO.VENDOR` is labelled "Name". `MOUNT_PARK_POSITION`, `MOUNT_HOME_SET`, `MOUNT_HOME_POSITION`, the alignment properties, `MOUNT_RAW_COORDINATES` and PEC stay hidden.

Guider secondary devices (`... (guider)`) have `GUIDER_GUIDE_DEC` and `GUIDER_GUIDE_RA` only; `GUIDER_RATE` is hidden (the guide rates of a telescope are `MOUNT_GUIDE_RATE` of its mount).

Focuser proxies. `X_ALPACA_STEP_SIZE` (number, read-only, `STEP_SIZE` in microns) is StepSize, defined if the device implements the member. `FOCUSER_POSITION` and the read-only `FOCUSER_LIMITS` (0 and MaxStep) exist for absolute focusers only; `FOCUSER_STEPS` is limited to MaxIncrement; `FOCUSER_REVERSE_MOTION` is a setting of the driver that swaps inward and outward and is never sent to the device; `FOCUSER_TEMPERATURE` is hidden if Temperature is not implemented; `FOCUSER_MODE` (hidden unless TempCompAvailable) is TempComp, and in the automatic mode the motion properties are removed and `FOCUSER_POSITION` is read-only; `FOCUSER_ABORT_MOTION` is removed for the connection if the device answers NotImplemented to Halt; `FOCUSER_SPEED`, `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION` and `FOCUSER_ON_POSITION_SET` are hidden.

Filter wheel proxies. `WHEEL_SLOT`, `WHEEL_SLOT_NAME` and `WHEEL_SLOT_OFFSET` are sized on every connection to the number of Names, or of FocusOffsets when Names is not usable (at most 32), and filled with Names and FocusOffsets of the device; changes of names and offsets stay in INDIGO and are never sent.

Rotator proxies. `X_ALPACA_MECHANICAL_POSITION` (number, read-write, `POSITION` in degrees, -180..360, normalised to 0..360) shows MechanicalPosition, and a change is MoveMechanical; it is defined for devices with interface version 3 or later that implement MechanicalPosition, and removed for the connection if the device answers NotImplemented to MoveMechanical. `ROTATOR_RAW_POSITION` (read-only) is MechanicalPosition; `ROTATOR_ON_POSITION_SET` (`SYNC` is the Alpaca Sync) is hidden before interface version 3 and removed if Sync is not implemented; `ROTATOR_RELATIVE_MOVE` is Move; `ROTATOR_DIRECTION` is Reverse, hidden unless CanReverse; `ROTATOR_STEPS_PER_REVOLUTION` is read-only, 360 / StepSize, hidden if StepSize is not implemented; `ROTATOR_LIMITS`, `ROTATOR_BACKLASH` and `ROTATOR_POSITION_OFFSET` are hidden.

Dome proxies. `X_ALPACA_DOME_SLAVED` (switch, one of many, `ENABLED` / `DISABLED`; only if CanSlave) is the Alpaca Slaved flag: the dome hardware follows a telescope by itself and then refuses slews, park and find home. It is unrelated to the dome synchronisation of the mount agent; `DOME_ABORT_MOTION` (AbortSlew) switches it off in the device. `X_ALPACA_DOME_PARK_SET` (switch, at most one, `CURRENT`; only if CanSetPark) makes the current azimuth the park position (SetPark). Neither is saved by CONFIG. Standard properties by capability: CanSetAzimuth gives `DOME_HORIZONTAL_COORDINATES` (`ALT` only with CanSetAltitude), `DOME_STEPS`, `DOME_DIRECTION`, `DOME_ON_COORDINATES_SET` (`SYNC` only with CanSyncAzimuth), `DOME_DIMENSION` and `DOME_SLAVING_PARAMETERS`; CanSetShutter gives `DOME_SHUTTER`; CanPark gives `DOME_PARK` (`UNPARKED` sends nothing, Alpaca has no unpark); CanFindHome gives `DOME_HOME`, whose `HOME` item is on while the device reports AtHome (turning it on starts FindHome). `DOME_ABORT_MOTION` and `DOME_STATE` always exist, `DOME_SPEED` never.

CoverCalibrator proxies (AUX light box). `AUX_COVER` (`OPEN`, `CLOSE`) and `X_ALPACA_COVER_ABORT_MOTION` (switch, at most one, `ABORT_MOTION`; HaltCover, removed for the connection if the device answers NotImplemented) exist if the device has a cover, `AUX_LIGHT_SWITCH` and `AUX_LIGHT_INTENSITY` if it has a calibrator. `LIGHT_INTENSITY` is in the units of the device, 0 to MaxBrightness, and is hidden if MaxBrightness <= 1; a light that is off keeps the intensity for the next ON. `AUX_COVER`, `AUX_LIGHT_SWITCH` and `AUX_LIGHT_INTENSITY` are accepted while BUSY. `INFO.DEVICE_INTERFACE` is the light box interface before the first connection; afterwards it has the light box bit for a calibrator and the dust cap bit for a cover.

Switch proxies (AUX GPIO). Standard properties exist only when the device has switches of that kind: `AUX_GPIO_OUTLETS` (writable boolean switches, `OUTLET_n`), `AUX_GPIO_SENSORS` (read-only switches, `SENSOR_n`, a boolean one as 0/1, with the range and step of the device), `AUX_OUTLET_NAMES` (`GPIO_OUTLET_NAME_n` followed by `VALUE_NAME_n`) and `AUX_SENSOR_NAMES` (`GPIO_SENSOR_NAME_n`). Items are numbered from 1 in the order of the Alpaca switch numbers and labelled with the Alpaca names; at most 128 switches are used. Names are stored in the device (SetSwitchName), not in the INDIGO configuration. `X_ALPACA_SWITCH_VALUES` (number, read-write): `VALUE_n`, writable switches that are not boolean, with MinSwitchValue / MaxSwitchValue / SwitchStep of the device; the value shown is the one read back. `X_ALPACA_SWITCH_INFO` (text, read-only): `SWITCH_<Alpaca id>` holds `<property>.<item>: <description>`. `X_ALPACA_SWITCH_ABORT` (switch, `ABORT`): CancelAsync for every running asynchronous change; defined only if a switch has CanAsync (interface version 3). `INFO.DEVICE_INTERFACE` is AUX GPIO, plain AUX while a device without switches is connected.

ObservingConditions proxies (AUX weather). `AUX_WEATHER` (number, read-only) has one item per sensor the device implements: `TEMPERATURE` [°C], `HUMIDITY` [%], `DEWPOINT` [°C], `ATMOSPHERIC_PRESSURE` [hPa], `WIND_SPEED` [m/s], `WIND_DIRECTION` [°], `SKY_TEMPERATURE` [°C], `SKY_BRIGHTNESS` [mag/arcsec², Alpaca SkyQuality] with `SKY_BORTLE_CLASS`, `SEEING` [arcsec, Alpaca StarFWHM], and the custom items `X_WIND_GUST` [m/s], `X_RAIN_RATE` [mm/h], `X_CLOUD_COVER` [%] and `X_SKY_ILLUMINANCE` [lux, Alpaca SkyBrightness]. `RAIN` is not used. The property is absent for a device without sensors and in ALERT while a sensor can not be read. `X_ALPACA_WEATHER_SENSORS` (text, read-only) holds SensorDescription under the same item names. `X_ALPACA_WEATHER_AVERAGE_PERIOD` (number, read-write, `PERIOD` [h]) is AveragePeriod, absent if the device does not have it. `X_ALPACA_WEATHER_REFRESH` (switch, `REFRESH`) is Refresh, after which all sensors are read; removed for the connection if the device answers NotImplemented. `X_ALPACA_WEATHER_AGE` (number, read-only, `AGE` [s]) is TimeSinceLastUpdate of the most recently updated sensor.

SafetyMonitor proxies (AUX). `X_ALPACA_SAFETY` (light, read-only, item `SAFE`) is defined while the device is attached. `SAFE` is OK if IsSafe is true and was just read, ALERT if the device is unsafe or if it is connected and IsSafe can not be read or is older than 4 idle poll intervals + 1 s, and IDLE if the device is not connected. The property state is OK for a valid value, ALERT if the read failed, the value is stale or the connection was lost, and IDLE while disconnected. Only `SAFE` = OK with the property state OK means safe.

Sources: `indigo_drivers/system_alpaca/indigo_system_alpaca.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_private.h`, `indigo_drivers/system_alpaca/indigo_system_alpaca_ccd.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_mount.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_guider.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_focuser.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_wheel.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_rotator.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_dome.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_lightbox.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_switch.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_weather.c`, `indigo_drivers/system_alpaca/indigo_system_alpaca_safety.c`.

### system_ascol

Custom properties: `ASCOL_ABERRATION`, `ASCOL_ABERRATION_NUTATION`, `ASCOL_ALARMS`, `ASCOL_AXIS_CALIBRATED`, `ASCOL_CORRECTION_MODEL`, `ASCOL_COUDE_TUBE`, `ASCOL_DEC_CALIBRATION`, `ASCOL_DOME_POWER`, `ASCOL_DOME_SHUTTER_STATE`, `ASCOL_DOME_STATE`, `ASCOL_ERROR_CORRECTION`, `ASCOL_FLAP_STATE`, `ASCOL_FLAP_TUBE`, `ASCOL_FOCUSER_STATE`, `ASCOL_GLME`, `ASCOL_GUIDE_CORRECTION`, `ASCOL_GUIDE_MODE`, `ASCOL_HADEC_COORDINATES`, `ASCOL_HADEC_RELATIVE_MOVE`, `ASCOL_MOUNT_STATE`, `ASCOL_OIL_POWER`, `ASCOL_OIL_STATE`, `ASCOL_OIMV`, `ASCOL_RADEC_RELATIVE_MOVE`, `ASCOL_RA_CALIBRATION`, `ASCOL_REFRACTION`, `ASCOL_T1_SPEED`, `ASCOL_T2_SPEED`, `ASCOL_T3_SPEED`, `ASCOL_TELESCOPE_POWER`, `ASCOL_USER_SPEED`, `DOME_SLAVING`.

Driver-specific use of existing properties: `DOME_DIMENSION`, `DOME_PARK`, `DOME_SPEED`, `FOCUSER_BACKLASH`, `FOCUSER_COMPENSATION`, `FOCUSER_MODE`, `FOCUSER_SPEED`, `FOCUSER_TEMPERATURE`, `GEOGRAPHIC_COORDINATES`, `GUIDER_GUIDE_DEC`, `GUIDER_GUIDE_RA`, `GUIDER_RATE`, `MOUNT_GUIDE_RATE`, `MOUNT_INFO`, `MOUNT_MOTION_DEC`, `MOUNT_MOTION_RA`, `MOUNT_ON_COORDINATES_SET`, `MOUNT_PARK`, `MOUNT_SET_HOST_TIME`, `MOUNT_SIDE_OF_PIER`, `MOUNT_SLEW_RATE`, `MOUNT_TRACK_RATE`, `UTC_TIME`.

Source: `indigo_drivers/system_ascol/indigo_system_ascol.c`.

### wheel_asi

Custom properties: `X_CALIBRATE`, `X_CUSTOM_SUFFIX`.

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Initialization requires successful SDK reads. `WHEEL_SLOT` preserves the last confirmed slot while moving or on read failure; read failures end polling with `ALERT`. Calibration read failures set `X_CALIBRATE` and `WHEEL_SLOT` to `ALERT`. A false calibration START request is acknowledged as a no-op; disconnect clears the calibration request and state. Reconnect monitors any continuing movement before accepting slot changes.

Source: `indigo_drivers/wheel_asi/indigo_wheel_asi.c`.

### wheel_astroasis

Custom properties: `X_CALIBRATE` (switch, `START`; asynchronous calibration), `X_CUSTOM_SUFFIX` (text, `SUFFIX`; up to 32 bytes submitted to the SDK, applied to the device name on replug), `X_FACTORY_RESET` (switch, `RESET`; confirmation hint, remains connected and refreshes state after reset). All are connected-only. `X_BLUETOOTH_PROPERTY` (`ENABLED`, `DISABLED`) and `X_BLUETOOTH_NAME_PROPERTY` (`BLUETOOTH_NAME`) remain hidden pending firmware support.

Driver-specific use of existing properties: `INFO` has six items and labels the SDK version; `WHEEL_SLOT` uses one-based SDK positions and checked asynchronous completion. `WHEEL_SLOT_NAME` and `WHEEL_SLOT_OFFSET` counts follow the validated SDK slot count; their values/configuration remain inherited INDIGO properties.

Source: `indigo_drivers/wheel_astroasis/indigo_wheel_astroasis.driver` and generated `indigo_drivers/wheel_astroasis/indigo_wheel_astroasis.c`.

### wheel_atik

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_atik/indigo_wheel_atik.c`.

### wheel_fli

Driver-specific use of existing properties: `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

The item counts of both properties are set from `FLIGetFilterCount()` on connect. A wheel that has never been homed reports position `-1`, which is normalised to slot 1.

Source: `indigo_drivers/wheel_fli/indigo_wheel_fli.driver`.

### wheel_indigo

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_indigo/indigo_wheel_indigo.c`.

### wheel_manual

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_manual/indigo_wheel_manual.c`.

### wheel_mi

Custom properties: `X_MI_SFW_COMMANDS` (connected-only switch, item `MI_SFW_REINIT`; reinitializes the wheel and refreshes the detected slot count).

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_mi/indigo_wheel_mi.driver`.

### wheel_optec

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_optec/indigo_wheel_optec.c`.

### wheel_playerone

Custom properties: `X_CUSTOM_SUFFIX` (connected-only text, item `SUFFIX`, up to 24 bytes), `X_RESET` (connected-only switch, item `RESET`; successful reset disconnects the wheel).

Driver-specific use of existing properties: `INFO` (six items, SDK version in firmware revision), `WHEEL_SLOT` (one-based positions and SDK slot-count maximum), `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET` (counts from the SDK).

Source: `indigo_drivers/wheel_playerone/indigo_wheel_playerone.driver`, generated `indigo_drivers/wheel_playerone/indigo_wheel_playerone.c`.

### wheel_qhy

Custom properties: `X_MODEL`.

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_qhy/indigo_wheel_qhy.c`.

### wheel_quantum

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_quantum/indigo_wheel_quantum.c`.

### wheel_sx

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_sx/indigo_wheel_sx.c`.

### wheel_trutek

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_trutek/indigo_wheel_trutek.c`.

### wheel_xagyl

Driver-specific use of existing properties: `WHEEL_SLOT`, `WHEEL_SLOT_NAME`, `WHEEL_SLOT_OFFSET`.

Source: `indigo_drivers/wheel_xagyl/indigo_wheel_xagyl.c`.
