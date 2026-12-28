# Changelog

All notable changes to INDIGO framework will be documented in this file.

# [3.0-13] - 28 Dec Mon 2026
## Overall:
- indigo_libs:
	- fix small errors in the Sun, Moon and planet positions, caused by a wrong sign of the ecliptic latitude of the Earth and the obliquity of date used with J2000 coordinates
	- fix timers and timeouts on macOS disturbed by changes of the system time

- indigo_server:
	- web UI: Scheduler page: the control panel shows the running and the next run with their times, and the total and remaining exposure of the running task
	- web UI: Scheduler page: the Tonight chart shows only the targets with a run tonight, comets and asteroids given by orbital elements are drawn for the time of their runs
	- web UI: Scheduler page: restore defaults task and target coordinates of the runs added
	- web UI: Scheduler page: fix hook tasks counted as tasks
	- web UI: Planner page: moving targets, task defaults and coordinates of the executions added
	- web UI: Planner page: fix a half-typed settings value sent to the agent when the page is updated
	- indigo_mount_nyx added as a static driver

- behaviour common to many drivers:
	- fix the mount not tracking after a GoTo with MOUNT_ON_COORDINATES_SET.TRACK when tracking was off before it, tracking is started at the end of the GoTo if the mount did not start it: mount_asi, mount_ioptron, mount_lx200, mount_nexstar


## New drivers:
- indigo_mount_nyx:
	- PegasusAstro NYX mount driver added, it supports NYX-88, NYX-101, NYX-101 Pro and NYX-120 with firmware 1 and 2 over USB and network, with guiding, home, park, meridian limits and the faults reported by the mount


## Driver changes:
- indigo_agent_guider:
	- AO calibration adapts its steps to the measured image motion and compensates for the tracking drift, fixes inconsistent calibrations with large image motion or drift

- indigo_agent_imager:
	- fix the barrier released again before all related Imager Agents have paused, and dithering started while some of them were still exposing

- indigo_agent_planner:
	- comets and asteroids can be planned from their orbital elements with @orbit, MPC one-line elements are accepted, or tracked with constant rates given by @motion
	- task defaults added, a hook with the DEFAULTS trigger holds a common equipment setup applied before every ordinary and urgent execution, @defaults no skips it for a task
	- ordinary executions are planned and started so that they end before the predictable start of an urgent task, instead of being interrupted by it
	- AGENT_ABORT_PROCESS.ABORT_TASK added, it aborts the running execution and continues with the plan
	- predicted and actual target coordinates are kept for every execution
	- the track rate offset of the mount is cleared before and after every run, a failed or interrupted run no longer makes the next target drift

- indigo_agent_scheduler:
	- comets and asteroids can be planned from their orbital elements with @orbit, MPC one-line elements are accepted, the position and the track rates are calculated for every run
	- AGENT_SCHEDULER_HOOKS.DEFAULTS added, the restore defaults task sets the equipment to a known state before every scheduled task, @defaults no skips it for a task
	- tasks are planned and started so that they end before the known start of an urgent task, instead of being interrupted by it
	- TARGET_TYPE and TARGET columns with the type and the coordinates of the target added to the plan, timeline and history, TARGET_TYPE also to the task list

- indigo_agent_scripting:
	- Sequencer.js: check_defaults() and prepend_defaults() added, they put a sequence with the default equipment settings in front of another one
	- Sequencer.js: verbose messages are off by default, enable_verbose() turns them on

- indigo_ccd_andor:
	- fix the driver blocked and memory leaked when the initialization of a camera fails, and a possible crash with more cameras than supported

- indigo_ccd_svb:
	- fix exposures failing with a readout timeout after connect or until the camera is reconnected, e.g. SV905C2, the driver waits longer for the frame, restarts the capture or reopens the camera and repeats the exposure

- indigo_focuser_ioptron:
	- fix iAFS not connecting
	- fix FOCUSER_REVERSE_MOTION failing when the focuser confirms the new direction with a delay

- indigo_mount_asi:
	- fix a MOUNT_TRACKING request sometimes ignored, it was overwritten by the position poll

- indigo_mount_lx200:
	- TeenAstro: firmware 1.6 supported, its tracking, GoTo, park, home and pier side states were not read
	- TeenAstro: refused sync, home, park and unpark requests are reported, and more reasons of a refused GoTo are shown
	- TeenAstro: fix a single damaged status reply ending a GoTo or changing the tracking and park state
	- OnStep: fix a saved profile failing to load and the mount disconnected when the mount is parked, an unchanged MOUNT_PEC is accepted - #795
	- ToupTek SH20: fix wrong coordinates shown for a moment at the end of a GoTo


# [3.0-12] - 21 Dec Mon 2026
## Overall:
- packaging:
	- indigo3-solver Debian package with the standalone indigo_solver added, it refuses to install while indigo3 is installed and is replaced by it

- indigo_libs:
	- saved images, videos and guiding logs can be listed, downloaded and deleted over HTTP through /files
	- CCD_LOCAL_MODE.SUBDIR added, frames are saved in a subfolder of DIR given by a template with the PREFIX placeholders, it is not saved in the configuration
	- a CCD_LOCAL_MODE.DIR folder that does not exist is accepted when its parent is writable, the first saved frame creates it
	- MOUNT_TRACK_RATE_OFFSET with RA and DEC offsets in "/s on top of MOUNT_TRACK_RATE added, MOUNT_CUSTOM_TRACKING_RATE and MOUNT_TRACK_RATE.CUSTOM removed
	- AUX_WEATHER_SAFETY added, a weather device shows whether the clouds, rain, wind and humidity allow observing, with the reason
	- AUX_HUMIDITY, AUX_WIND, AUX_RAIN, AUX_CLOUD, AUX_SKY and their thresholds are standard properties of the aux devices, AUX_CLOUD.PHOTOMETRIC and AUX_WEATHER.SEEING added
	- AO_ABS_GUIDE_RA and AO_ABS_GUIDE_DEC for adaptive optics that set an absolute deflection, FILTER_AO_LIST and FILTER_RELATED_AO_LIST added
	- a sync within 5° of the celestial pole is refused in the INDIGO alignment modes, it sent later GoTos to the wrong place
	- the configuration is restored faster
	- fix the polar error correction and the target position wrong away from latitude 45°, the model uses the site latitude - #792
	- fix the recalculated polar error jumping to a distant solution, a warning is shown at positions where it is unreliable - #792, #793
	- fix a device configuration file holding the settings of another device and changing that device when restored
	- fix local access tokens forwarded to connected remote servers
	- fix a property defined again by a remote server keeping its old values, and updates with unchanged values from a remote server not delivered to the clients
	- fix item hints lost in the JSON protocol
	- fix the FITS OBJECT card of object names with a single quote, e.g. Barnard's Star
	- fix a grayscale JPEG converted to RAW labelled RGB24 instead of MONO8
	- fix a crash on a camera file name without an extension, the file is saved as .bin
	- fix Sun and Moon positions, the Sun is returned in J2000 like the planets and Delta T is corrected
	- fix memory leaks of long text values

- indigo_server:
	- web UI: Scheduler page added, with the task editor, night plan timeline and history
	- web UI: Planner page added
	- web UI: dark frame and defect map controls added to the Guider page
	- web UI: rotator controls added to the Mount page
	- web UI: a confirmation is shown before switches with a warning are set, e.g. the server restart
	- web UI: fix the trash can button of the Script page not deleting the script
	- indigo_agent_scheduler and indigo_agent_planner added as static drivers

- indigo_tools:
	- indigo_files added, it lists, downloads and removes the files served by /files and recognises the files already downloaded, also renamed or moved ones
	- indigo_prop_tool: -f/--full-text prints long and multiline text values in whole
	- indigo_prop_tool: -e shows the item labels and the light states
	- indigo_prop_tool: set_script uploads the task files of the Scheduler Agent, and an empty value clears a text item
	- indigo_generator: on_init_failure block for SDK drivers added
	- driver editor: accept_while_busy added

- behaviour common to many drivers:
	- a refused or failed GoTo or sync stays in ALERT until the next request, the next position poll no longer turns it OK: mount_ioptron, mount_lx200, mount_nexstar, mount_nexstaraux, mount_pmc8, mount_rainbow, mount_simulator, mount_starbook, mount_synscan, mount_temma
	- a sync requested during a slew is reported as refused, and MOUNT_ON_COORDINATES_SET can not be changed during a slew, the change could turn the GoTo into a sync: mount_ioptron, mount_lx200, mount_nexstar, mount_nexstaraux, mount_pmc8, mount_rainbow, mount_simulator, mount_starbook, mount_synscan, mount_temma
	- the slew light of MOUNT_STATE shows ALERT while the coordinates are in ALERT: mount_ioptron, mount_lx200, mount_nexstaraux, mount_simulator, mount_synscan
	- a single failed position reading during a slew no longer ends a successful GoTo in ALERT: mount_ioptron, mount_lx200, mount_nexstar
	- AUX_WEATHER is in the Weather group: aux_astromechanics, aux_ppb, aux_simulator, aux_skyalert, aux_sqm, aux_upb, aux_upb3, aux_usbdp
	- fix agent settings, e.g. the Mount Agent site, intermittently lost from the saved configuration: agent_alpaca, agent_config, agent_guider, agent_imager, agent_mount, agent_scripting
	- SDK updated to 62.33261.20261122: ccd_altair, ccd_baccam, ccd_bresser, ccd_mallin, ccd_ogma, ccd_omegonpro, ccd_rising, ccd_svb2, ccd_touptek


## New drivers:
- indigo_agent_planner:
	- Planner Agent added, based on the design of indigo_agent_scheduler but sharing no code with it, it plans tasks written as Sequencer.js programs into timed executions and executes the plan through the Scripting Agent over one or more nights, with altitude, airmass, hour angle, Moon, twilight and time constraints, urgent tasks, hooks and a hold for unsafe conditions, not loadable together with indigo_agent_scheduler

- indigo_agent_scheduler:
	- Scheduler Agent added, a professional grade scheduler that runs Sequencer.js tasks through the Scripting Agent over as many nights as needed, with priorities, altitude, airmass, hour angle, Moon, twilight and time constraints, measured sky conditions (cloud level, sky brightness and seeing), the COMPACT and VISIBILITY strategies with a lookahead over the coming nights, urgent tasks that interrupt the running one, comet and asteroid tracking, repeats and retries, a night plan and history, frames related to their task by FITS keywords and task or project folders, hooks and a hold for unsafe conditions, not loadable together with indigo_agent_planner


## Driver changes:
- indigo_agent_alpaca:
	- RightAscensionRate and DeclinationRate supported on mounts with MOUNT_TRACK_RATE_OFFSET
	- fix number values rounded to 6 decimals

- indigo_agent_auxiliary:
	- AGENT_AUX_SAFETY added, it combines AUX_WEATHER_SAFETY of the selected devices
	- AUX_CLOUD and AUX_WEATHER combined from the selected devices added

- indigo_agent_config:
	- fix a configuration not restored on a server protected by access tokens

- indigo_agent_guider:
	- adaptive optics calibration and guiding added, AGENT_GUIDER_OUTPUT selects guiding with the guider, the AO or both, where the mount takes over the sustained AO displacement
	- dark frame subtraction and hot pixel map added, CAPTURE_DARK and CLEAR_DARK capture and remove the master dark, SUBTRACT_DARK and USE_DARK_DEFECT_MAP apply it
	- USE_STREAMING added, preview and AO guiding can use camera streaming instead of single exposures
	- the guiding log can be downloaded through /files
	- fix full length declination pulses sent when SPEED_DEC is 0
	- fix a possible crash when a new image arrives while the previous one is analysed

- indigo_agent_imager:
	- AGENT_IMAGER_DOWNLOAD_FILES lists also the files in the subfolders of CCD_LOCAL_MODE.DIR, with names relative to it

- indigo_agent_mcp:
	- wait_property, get_messages, get_image and find_properties tools added, set_property can wait for the result
	- access control added, X_MCP_AUTH sets a bearer token, X_MCP_ACCESS a read-only mode and X_MCP_WRITE_RULES the properties that can be written
	- passwords and tokens are masked

- indigo_agent_mount:
	- fix a sync refused by the mount reported as successful

- indigo_agent_scripting:
	- Sequencer.js: set_track_rate(), set_track_rate_offset(), reset_track_rate_offset() and set_object_motion() added, e.g. for tracking comets and asteroids
	- Sequencer.js: set_subdirectory() added, it selects the subfolder the frames are saved in
	- Sequencer.js: estimate() added, it estimates the duration of a sequence without running it
	- Sequencer.js: MERIDIAN_FLIP added, it shows whether the meridian flip is enabled, its solver exposure and offset
	- Sequencer.js: SEQUENCE_FAILURE added, it shows why a sequence failed
	- Sequencer.js: loading the library again keeps a running sequence and an enabled meridian flip
	- fix sun_altitude() and indigo_target_altitude() using J2000 coordinates as coordinates of date, up to about 0.3° off
	- fix property changes made by scripts rejected on a server protected by access tokens
	- fix slow updates of properties with many items

- indigo_ao_sx:
	- AO_GUIDE_RA and AO_GUIDE_DEC take whole steps only

- indigo_aux_cloudwatcher:
	- AUX_WEATHER_SAFETY and the PHOTOMETRIC cloud level added
	- AUX_HUMIDITY, AUX_WIND, AUX_RAIN, AUX_CLOUD and AUX_SKY are light properties instead of switches
	- default humid threshold raised from 60 % to 95 %

- indigo_aux_simulator:
	- weather station: AUX_WEATHER_SAFETY, the PHOTOMETRIC cloud level, sky brightness and seeing added

- indigo_aux_skyalert:
	- cloud, rain, wind, humidity and sky conditions with adjustable thresholds and AUX_WEATHER_SAFETY added

- indigo_ccd_asi:
	- up to four cameras with ST-4 ports can be used at the same time, the third one was ignored

- indigo_ccd_atik:
	- SDK updated to 2026.10.07.2139 (macOS Intel stays at 2024.11.26.2038)
	- fix Atik Infinity not connecting since 3.0-8 and slow camera discovery

- indigo_ccd_mi:
	- MI library updated to 0.12.3/0.11.3, support for C1+7000R and C2-7000R cameras added

- indigo_ccd_playerone:
	- SDK updated to 3.11.0

- indigo_ccd_ptp:
	- Canon: fix every exposure failing with DeviceBusy on EOS R6 Mark II

- indigo_ccd_qhy2:
	- fix frames of zeros from cameras whose readout takes longer than a second, e.g. QHY168C - #783

- indigo_ccd_sbig:
	- migrated to INDIGO driver API 3 and the code generator
	- every camera has a filter wheel and an AO device, X_SBIG_WHEEL_MODEL selects the CFW-6A or CFW-8, SBIG_ADD_WHEEL and SBIG_ADD_AO removed
	- SBIG_FREEZE_TEC and SBIG_ABG_STATE renamed to X_SBIG_FREEZE_TEC and X_SBIG_ABG_STATE, saved values of the old names are not loaded
	- the AO is controlled by AO_ABS_GUIDE_RA and AO_ABS_GUIDE_DEC
	- SBIG libraries updated to 4.9.9 on Linux x64, arm and arm64

- indigo_ccd_simulator:
	- guider simulator: warm pixels (IMAGE_WARMPIXELS, IMAGE_WARMPIXEL_RATE) and the image movement of an AO step (AO_SCALE) added
	- fix the simulated polar error away from latitude 45°

- indigo_focuser_wemacro_bt:
	- a new batch or a move is refused while a batch is running, and a batch while a move is running, they corrupted the batch countdown
	- fix a step count of zero sent to the rail as a huge number, the minimum is 1

- indigo_mount_ioptron:
	- MOUNT_TRACK_RATE_OFFSET.RA replaces the custom tracking rate

- indigo_mount_lx200:
	- ToupTek SH20: home search with the home sensors added as MOUNT_HOME.SEARCH
	- ToupTek SH20: X_TOUPTEK_STATUS, X_TOUPTEK_SPEED_LIMIT and X_TOUPTEK_MERIDIAN_OFFSET added, motion is refused while the mount reports a fault
	- ToupTek SH20: the slew rate is read from the mount, and meridian and buzzer settings changed on the hand controller are shown
	- X_GEMINI_STARTUP is shown only when the mount type is DETECT or GEMINI
	- fix a slew reported right after connect that does not exist

- indigo_mount_nexstaraux:
	- fix park overwriting the requested coordinates with the park position

- indigo_mount_simulator:
	- MOUNT_TRACK_RATE_OFFSET with RA and DEC offsets supported

- indigo_mount_synscan:
	- X_MOUNT_STEP_POSITION and X_MOUNT_ENCODER_POSITION added, they show the motor steps and the encoder counts of the axes
	- fix wrong coordinates with X_MOUNT_USE_ENCODERS on, the encoder counts were used as motor steps
	- fix guide pulses up to a second too long when a UDP reply is lost

- indigo_system_alpaca:
	- MOUNT_TRACK_RATE_OFFSET replaces X_ALPACA_OFFSET_RATE
	- the star FWHM of ObservingConditions is published as AUX_WEATHER.SEEING


# [3.0-11] - 11 Nov Wed 2026
## Overall:
- packaging:
	- Windows: separate INDIGO Solver installer added, it puts indigo_solver on the PATH and offers to download the selected indexes
	- Windows: indigo_client.dll is installed next to the executables
	- Windows gcc build: libindigocat (star, deep sky and solar system catalogues) added

- indigo_libs:
	- Sharpless, Barnard, van den Bergh, Abell, Collinder and Melotte deep sky catalogues added, with the DARK_NEBULA object type
	- Bahtinov mask analysis moved from indigo_raw_utils.h to indigo_bahtinov.h, indigo_bahtinov_analyze() added
	- libindigo_client includes the RAW image utilities
	- PROFILE_NAME is hidden on agent devices, regular device profiles remain available

- indigo_tools:
	- indigo_solver: -f json, xml and wcs output formats of the solution added
	- indigo_solver: --list, --download, --remove and --index-url index management added
	- indigo_solver: built from the INDIGO sources it needs, without an INDIGO library
	- indigo_solver: the help shows the version and the build date


## New drivers:
- indigo_agent_mcp:
	- MCP agent, a Model Context Protocol server at http://127.0.0.1:7624/mcp that lets AI clients discover, read and set the properties of INDIGO devices and agents through get_help, list_devices, list_properties, get_property and set_property, with embedded operating manuals, added


## Driver changes:
- indigo_agent_imager:
	- Bahtinov focus estimator reworked, AGENT_IMAGER_FOCUS.BAHTINOV_SIGMA replaced by BAHTINOV_ANGLE, the mask angle between the central and an outer spike, 0 learns it from the first confident frame

- indigo_agent_platesolver:
	- fix an aborted index download not stopping, curl inherited the signals the server blocks

- indigo_aux_alto:
	- fix the calibration, the arm is stopped with CAL_ALTO Motor_Stop, the position is hidden while the calibration runs and the new travel is awaited after StoreAsMaxOpenPos

- indigo_ccd_svb:
	- fix CCD_GAIN refused before the first exposure, which also turned the restored configuration ALERT and made the Imager Agent refuse the camera

- indigo_focuser_qhy:
	- fix the focuser not connecting to firmware 20231207, the handshake reply with JSON escapes and numeric versions was refused

- indigo_mount_lx200:
	- ToupTek SH20 support added, following the ATLAS SH20 protocol V1.3

- indigo_mount_nexstar:
	- libnexstar relicensed under the INDIGO Astronomy open-source license

- indigo_mount_synscan:
	- fix J2000 targets pointed at their place in 2000, about 21' off in 2026, the coordinates are precessed to the date


# [3.0-10] - 04 Nov Wed 2026
## Overall:
- packaging:
	- indigo_ccd_pentax is built and installed, indigo_system_alpaca is installed
	- make install installs every built tool, indigo_drivers, indigo_driver_metadata, indigo_generator, indigo_scan_drivers and indigo_solver_indexer included

- indigo_libs:
	- serial ports are opened with exclusive access on Linux and macOS, auto:// skips serial ports another device has open or is connecting to, so identical devices get different ports, and falls back to a free port when the matching ones are claimed
	- serial port open functions returning a platform specific, human readable error message added
	- AGENT_PLATESOLVER_FILTER added, the plate solver agents can take their frames through a selected filter and return to the previous filter afterwards
	- %t and %nt (current CCD temperature) added to the image file name macros
	- indigo_uni_map_file(), indigo_uni_unmap_file() and indigo_find_stars_fast_threshold() added
	- indigo_acquire_blob(), indigo_acquire_blob_by_name(), indigo_release_blob() and indigo_snapshot_blob() added for safe concurrent access to the BLOB cache
	- uploaded BLOBs are limited to 64 MB each and 256 MB in total and time out when stalled, the server limits workers, request size and idle connections, HTTP request headers are limited and BLOB uploads to read-only cache entries are refused
	- fix a server crash on a WebSocket key longer than 219 bytes
	- fix out of bounds writes and unbounded memory use in the XML and JSON protocol parsers, upstream XML messages used as printf formats and the JSON parser misreading escaped backslashes, exponents and malformed numbers
	- fix a crash when an HTTP resource is removed while it is served, file handles leaked by failed downloads and truncated gzip BLOB downloads, which now fall back to an uncompressed transfer
	- fix network URLs with an over-long host name or an invalid port overflowing instead of being refused
	- fix overflows of long image file name patterns, CCD_LOCAL_MODE goes to ALERT with "Directory name is too long", and an incomplete local image save reported as OK, it goes to ALERT and the partial file is removed
	- fix AVI and SER recording ignoring failed writes and SER timestamps overflowing on Windows
	- fix out of bounds reads in RAW to FITS conversion, Bayer interpolation and equalisation of small frames and frame edges, star detection, selection PSF near the frame edge, and the star exclusion rectangle also dropping stars outside it
	- fix a crash when LibRaw initialisation fails
	- fix CCD_FPS leaked on every camera unload or unplug
	- fix device enumeration reaching a device before its attach finished, additional instances of slave devices and static drivers re-added to a reused registry slot
	- fix writing past full driver, subprocess and server registries and indigo_query_slave_devices() writing past its array
	- fix closing a HID device also closing an unrelated file descriptor on Linux and macOS, and indigo_printf() sending output longer than its buffer truncated
	- fix a partial SESSION_FEATURES change applied to the values of other clients
	- fix solar aberration 360 times too small, nutation recomputation, proper motion ignored when only one of its components is nonzero and the spherical conversion of negative axes and the south pole
	- fix MULTI_POINT alignment mode leaving the mount coordinates unset
	- fix three point polar alignment dividing by zero, NaN focus estimates on masked contrast, DONUTS accepting too narrow regions and the plate solver accepting an exposure started after the acceptance timeout
	- fix numbers with a zero mantissa in exponent notation parsed as nonzero, RGB48 endian conversion swapping only part of the samples and the profile selection checking profile 0 instead of the selected one
	- fix indigo_prop_tool showing IDLE properties as OK, a request for a single device or property asks for the INDIGO protocol too
	- fix macOS USB serial enumeration writing past the port array
	- fix a blank line in the access list file read out of bounds

- indigo_server:
	- indigo_agent_platesolver and indigo_aux_simulator added as static drivers
	- web UI drives the loaded solver agent, Platesolver Agent included, instead of a fixed Astrometry Agent, and selects the related agents also on the first load of the astrometry page
	- fix shell command injection through the item names of the RPI INSTALL property
	- fix web UI mount motion not stopping when the button is released outside it, it stops on release, blur and a hidden page and supports touch
	- fix web UI imager deleting the source file when an image download fails
	- fix web UI dropping the sign of sexagesimal values between -1 and 0 and formatting fractional hour HOST_TIME offsets wrongly
	- fix a static driver unloaded by UNLOAD shown enabled without devices when enabled again through DRIVERS

- indigo_tools:
	- indigo_solver command line plate solver added, it solves an image file with the Platesolver Agent indexes and takes the hints as switches
	- indigo_solver_indexer added, it builds the Platesolver Agent indexes from the Tycho-2 and Gaia DR3 catalogues
	- indigo_generator: sdk { usb = false; discover { } } added for SDK devices without a USB device
	- indigo_generator: the connection failure alert of serial drivers shows why the serial port could not be opened
	- indigo_generator: fix tokens like trueX accepted as booleans and key prefixes matching longer keys
	- driver editor: polaralign devices, device id and the sdk discover block supported, fix CCD properties lost on explicitly identified logical devices
	- indigo_prop_tool: fix overflows on long names, values and too many items, malformed requests are refused
	- fits_to_raw, fix_fits, fix_xisf, indigo_raw_to_fits, indigo_metadata_extractor, indigo_prop_tool and indigo_generator: fix failed writes and allocations not reported

- behaviour common to many drivers:
	- the connection failure alert shows why the serial port could not be opened: ao_sx, aux_arteskyflat, aux_astromechanics, aux_cloudwatcher, aux_fbc, aux_flatmaster, aux_flipflat, aux_geoptikflat, aux_mgbox, aux_ppb, aux_rts, aux_skyalert, aux_sqm, aux_svbpowerbox, aux_uch, aux_upb, aux_upb3, aux_usbdp, aux_wbplusv3, aux_wbprov3, aux_wcv4ec, dome_baader, dome_beaver, dome_nexdome, dome_nexdome3, dome_skyroof, dome_talon6ror, focuser_askar, focuser_astromechanics, focuser_dmfc, focuser_dsd, focuser_efa, focuser_fc3, focuser_focusdreampro, focuser_ioptron, focuser_lacerta, focuser_lakeside, focuser_lunatico, focuser_mjkzz, focuser_moonlite, focuser_mypro2, focuser_nfocus, focuser_nstep, focuser_optec, focuser_optecfl, focuser_primaluce, focuser_prodigy, focuser_qhy, focuser_robofocus, focuser_steeldrive2, focuser_usbv3, focuser_wemacro, gps_nmea, guider_cgusbst4, mount_asi, mount_ioptron, mount_lx200, mount_mxhd, mount_pmc8, mount_rainbow, mount_synscan, mount_temma, polaralign_mlastro, rotator_falcon, rotator_lunatico, rotator_optec, rotator_wa, wheel_indigo, wheel_optec, wheel_qhy, wheel_quantum, wheel_trutek, wheel_xagyl
	- a move that never completes is stopped and ends in ALERT after a deadline instead of staying BUSY: aux_flipflat, focuser_lakeside, focuser_nfocus, focuser_optec, mount_nexstar, mount_pmc8, mount_temma, wheel_asi, wheel_playerone, wheel_quantum, wheel_trutek, wheel_xagyl
	- a move that stops short of the target ends in ALERT instead of OK: focuser_asi, focuser_dmfc, focuser_dsd, focuser_fc3, focuser_lunatico (rotator), focuser_mypro2, focuser_usbv3, rotator_asi, rotator_lunatico
	- SDK updated to 60.33015.20261024: ccd_altair, ccd_baccam, ccd_bresser, ccd_mallin, ccd_ogma, ccd_omegonpro, ccd_rising, ccd_svb2, ccd_touptek


## New drivers:
- indigo_agent_platesolver:
	- Platesolver Agent, a native plate solver, solving RAW, FITS, JPEG and camera raw frames itself with Tycho-2 and Gaia DR3 indexes for fields from below 0.5° to over 20° downloaded on demand through X_AGENT_SOLVER_INDEX, using the position, parity, depth and CPU limit hints, not loadable together with indigo_agent_astrometry and built also on Windows, added

- indigo_aux_alto:
	- PrimaLuce Lab ALTO telescope cover driver added

- indigo_aux_giotto:
	- PrimaLuce Lab GIOTTO flat panel driver added

- indigo_aux_simulator:
	- PowerBox, weather station, SQM and flat panel simulators for client development added

- indigo_ccd_libcamera:
	- libcamera driver for Raspberry Pi CSI and other cameras supported by libcamera added (Linux)


## Driver changes:
- indigo_agent_alpaca:
	- the guider of a mount is connected only for an Alpaca client that connected the mount, a mount connected by the Mount Agent no longer takes the guider from the Guider Agent
	- fix a crash when more cameras are configured than supported, "Too many Alpaca cameras configured" is shown
	- fix the image array served from invalid or incomplete RAW frames and read while the image is replaced
	- fix a crash when HTTP requests are served during or after the agent unload

- indigo_agent_astrometry:
	- solves frames taken through the filter selected in AGENT_PLATESOLVER_FILTER
	- refuses to load while indigo_agent_platesolver is loaded
	- fix memory leaks of the solver output and of the agent data at shutdown

- indigo_agent_guider:
	- fix a memory leak on agent unload

- indigo_agent_imager:
	- recognises the Platesolver Agent as a related solver agent and disables its automatic solving before imager processes
	- fix capture continuing with invalid or incomplete RAW images, "Invalid or incomplete RAW image" is shown
	- fix U-Curve focusing producing a non-finite best focus position

- indigo_agent_mount:
	- recognises the Platesolver Agent as a related solver agent
	- fix joystick RA and Dec motion lost or stuck on release or direction change

- indigo_agent_scripting:
	- Sequencer.js: select_solver_agent() added, the solver agent is selected automatically, the one on the host of the loaded imager agent first, then the local one, then one on another host, Platesolver Agent included, instead of a fixed Astrometry Agent
	- Sequencer.js: set_solver_filter() added to select the filter used for plate solving
	- Sequencer.js: solver steps, abort and meridian flip use the solver agent loaded at that time
	- Sequencer.js: a failed meridian flip follows the failure policy, recover_on_failure() continues at the next recovery point and continue_on_failure() with the next step, and restores the HA limit it disabled
	- Sequencer.js: fix the meridian flip waiting forever when no solver agent is loaded
	- Sequencer.js: fix a meridian flip failure or an abort outside of a sequence setting SEQUENCE_STATE and the step state to ALERT
	- Sequencer.js: fix step and altitude timers of an aborted or failed sequence changing the step state or advancing the next sequence
	- Sequencer.js: fix the imager batch restored after focusing containing the values changed by the focusing
	- fix properties defined or updated by a script published with values changed after the call

- indigo_aux_asiair:
	- fix ports exported by other programs released, a failed pulse end is reported

- indigo_aux_astromechanics:
	- fix malformed or unterminated measurements accepted and locale dependent parsing

- indigo_aux_fbc:
	- light impulses and exposures are counted down without blocking the device queue

- indigo_aux_flipflat:
	- fix operations reported successful without a valid acknowledgement from the device

- indigo_aux_rpio:
	- fix pins exported by other programs released, a failed pulse end is reported, RP1 inputs are configured

- indigo_aux_svbpowerbox:
	- fix connection hanging while the boot log is read, it is limited to 3 seconds

- indigo_aux_upb:
	- fix a queued focuser request shown as finished by the poll and a request cancelled by abort not ending in ALERT

- indigo_aux_usbdp:
	- fix the serial port left open when the identification fails

- indigo_ccd_atik2:
	- fix a guide pulse not stopped after a rejected replacement pulse

- indigo_ccd_dsi:
	- fix an exposure whose setup or start fails or whose image is short reported as finished

- indigo_ccd_pentax:
	- Pentax K-m and K-2000 supported, timed and bulb exposures with JPEG, PEF and DNG images and writable DSLR_PROGRAM, DSLR_APERTURE, DSLR_SHUTTER and DSLR_ISO

- indigo_ccd_ptp:
	- Canon: fix images not downloaded by cameras using 64-bit transfer events and DeviceBusy on EOS R6 Mark III caused by rewriting the mirror lockup setting - #778
	- fix the RAW+JPEG preview and histogram missing in ENABLED_WITH_HISTOGRAM mode - #702
	- Sony: setting writes are confirmed and read back, ignored shutter presses retried, PriorityMode written, live view works after a capture, autofocus retried when busy after connect
	- Fujifilm: unsupported Bulb hidden, rejected settings read back
	- the camera identity and downloaded object sizes are published, only PTP interfaces are attached
	- fix malformed PTP replies read out of bounds and images of aborted or interrupted shots delivered later

- indigo_ccd_rpi:
	- fix build with libcamera 0.7, frames not covering the full sensor, subframe cropping, RGB24 byte order, the exposure countdown, abort, disconnect and connection failure cleanup, advanced settings not kept and focuser moves

- indigo_ccd_simulator:
	- fix binned frames sampling every second pixel instead of averaging the bin block, binned frames can be solved
	- fix hot pixels written below the subframe and a truncated RAW file accepted by the file camera

- indigo_focuser_lunatico:
	- fix FOCUSER_POSITION and FOCUSER_STEPS requests lost when they arrive during the connection poll

- indigo_focuser_mjkzz_bt:
	- fix corrupted notifications decoded as values

- indigo_focuser_primaluce:
	- SESTO SENSO 3 support completed, late replies are recovered and a running calibration can be stopped
	- relative ARCO move added
	- X_WIFI_STATUS added, it shows the WiFi addresses and connection state
	- WiFi SSIDs and passwords WiFi cannot use are refused with the reason, switching the WiFi off in station mode returns to the access point mode
	- the calibration runs without blocking the device queue, abort and other requests are served during it, and fails with a request to rerun it when the position is outside the new range
	- moves are refused while the focuser or the ARCO needs calibration and end in ALERT with the reason, refused calibration steps, moves and syncs report the controller's text
	- the ARCO stays enabled across disconnects and its angle is published during a move
	- the focuser calibration is hidden on the ESATTO
	- the serial port of a CP2102N bridge (10c4:ea60) is preferred by auto://
	- fix ARCO moves and syncs on the SESTO SENSO 3 and reply keys matched by prefix
	- fix WiFi credentials with quotes, backslashes or control characters and a long firmware version overflowing the item
	- fix LED and access point changes refused by the controller reported as successful

- indigo_focuser_qhy:
	- fix FOCUSER_STEPS updated while deleted in automatic compensation mode

- indigo_focuser_wemacro_bt:
	- fix the connection staying claimed after an unexpected disconnect

- indigo_guider_cgusbst4:
	- fix guide pulses ignored by the adapter, the PHD2 numeric protocol is used

- indigo_mount_ioptron:
	- fix an HC8406 guide pulse whose stop command fails reported as OK

- indigo_mount_synscan:
	- auto-home can be interrupted by abort and disconnect

- indigo_rotator_falcon:
	- fix the direction changed when FN is not acknowledged, motion stays BUSY until finished and abort and disconnect are served during it

- indigo_wheel_qhy:
	- fix CFW3 filter counts larger than the slot properties accepted

- indigo_wheel_trutek:
	- the wheel goes to ALERT when it stops at the wrong slot, corrupt replies are refused
	- fix filter counts larger than the slot properties accepted

- indigo_wheel_xagyl:
	- fix filter counts larger than the slot properties accepted


# [3.0-9] - 18 Oct Sun 2026
## Overall:
- packaging:
	- Windows installer: the exe files are installed in bin, the driver and vendor SDK DLLs in drivers and the driver list in share, DLLs left in bin by older installers are removed
	- Windows installer: fix the setup program and the installed apps entry showing no INDIGO icon

- indigo_libs:
	- one serial port list is shared by all devices and rescanned on USB hot-plug, DEVICE_PORTS of every serial device follows plugged and unplugged adapters instead of each driver enumerating the ports itself
	- a driver can add its own ports (e.g. askar:// Wi-Fi focusers) to DEVICE_PORTS, they are kept when the serial ports change and are never chosen by auto://
	- a device whose USB-serial port disappears is disconnected with ALERT
	- an empty auto:// port is resolved to the matching serial port when the device connects, DEVICE_PORT shows ALERT with "No matching serial port found" if there is none
	- indigo_uni_is_connection_lost() added, it tells a lost connection from a missing or garbled reply
	- fix serial ports failing on an interrupted select/read/write (EINTR) on Linux and macOS, and on Windows a serial error reported after a successful read or write, or a wait failing on an already cleared line error
	- fix timers never firing in a child process created by fork()
	- fix the main thread, and so the process name, being renamed by indigo_rename_thread()

- indigo_tools:
	- indigo_prop_tool: fix a set request sent twice when the driver defines the property again while handling it, e.g. on a DEVICE_PORTS refresh

- behaviour common to many drivers:
	- a lost connection disconnects the device with ALERT, a missing or garbled reply no longer does: dome_beaver, focuser_askar, focuser_mypro2, focuser_qhy, mount_synscan; mount_asi, mount_ioptron, mount_lx200 and mount_mxhd also disconnect every other device on the same port


## Driver changes:
- indigo_agent_astrometry:
	- the solver is not started when no index is selected, "No index files are selected, select at least one" is shown instead
	- abort stops the running and the queued index downloads, an interrupted download no longer leaves a partial index file behind or shows it as installed
	- solving is refused while an index is downloaded or removed, and an index change is refused while solving
	- fix an index selected while another index was downloading being ignored

- indigo_agent_imager:
	- fix a missing cache folder logged as an error on Windows

- indigo_agent_scripting:
	- fix SEQUENCE_STEP_STATE enumeration failing with "cannot read property 'label' of undefined" after a sequence ending with repeat()

- indigo_aux_flatmaster:
	- Pegasus Astro USB IDs 303a:9008 and 303a:9009 added to the auto:// port selection

- indigo_focuser_askar:
	- disconnect with ALERT when the serial port disappears or the Wi-Fi connection is closed
	- discovered Wi-Fi focusers stay in DEVICE_PORTS when the serial ports change

- indigo_gps_nmea:
	- a receiver that stays quiet is kept connected, the device disconnects only on a read error or the end of the stream

- indigo_rotator_falcon:
	- Pegasus Astro USB ID 303a:9002 added to the auto:// port selection


# [3.0-8] - 11 Oct Sun 2026
## Overall:
- packaging:
	- Debian packages are built on bookworm, the minimum requirement changed from bullseye to bookworm

- indigo_libs:
	- timers and handler queues reimplemented on the monotonic clock, a wall clock change no longer makes a timer fire early or late, queue priorities, drain, names and run time limits added
	- a refused change request is answered instead of silently dropped, with the restored values in ALERT state or with a BUSY message while the property belongs to a running operation
	- switch item targets added, a status poll can no longer replace a requested switch value before it is sent to the device
	- an operation started by a client (e.g. manual mount motion) is aborted when that client disconnects
	- CONFIG stays BUSY until every saved property is applied, a property the driver refuses is skipped and named in the ALERT message instead of discarding the rest of the configuration
	- an agent's device selection stays BUSY until the selected device is connected, restored and enumerated, so agent settings are applied to a fully initialized device
	- file based global device lock (/tmp/indigo_lock_*) removed
	- exposure countdown runs as a background task instead of a polling thread per camera
	- mount alignment changes are refused while the mount is slewing - #129
	- fix reversed side of pier of mount alignment points and synced positions, MOUNT_SIDE_OF_PIER follows the ASCOM/INDI convention
	- fix the polar alignment target about 1' off, indigo_correct_polar_error() was not the exact inverse of indigo_apply_polar_error()
	- fix epoch conversion between the plate solver hints, the solution and MOUNT_EPOCH in goto, sync, recentering and polar alignment, and an abort before the solving started being lost
	- fix the XML client dropping unchanged items of updates received from a remote server, and device and item names with special characters not escaped in XML, JSON and saved configurations
	- fix NaN accepted in number change requests
	- fix threshold of 16-bit frames corrupted by an overflow in indigo_binarize() - #776
	- fix out-of-bounds read while stretching Bayer frames of odd width or height - #775
	- fix stack overflow in the HTTP blob handler, buffer overflows while formatting long messages, a double free of long text values and a crash when a driver is loaded by a long path
	- uni_io: TCP keepalive added, a peer lost without FIN/RST is detected in about 20 s; connect timeout and UDP discovery (multi-responder, loopback, active) added
	- libusb updated to 1.0.30, fixes a crash on macOS when a device is opened while it is re-enumerated
	- Tycho-2 stars down to magnitude 9.3 added to the star catalog

- indigo_server:
	- drivers are loaded and unloaded on a server queue, fix server deadlock when a driver was unloaded while busy; DRIVERS, LOAD and UNLOAD stay BUSY until applied
	- fix the Astrometry Agent failing every second solve and its abort not stopping solve-field
	- indigo_agent_astap and indigo_agent_snoop removed
	- web GUI: guider page shows MKGP settings and offers automatic calibration step
	- web GUI: fix drift graph labelling pixel drift as arcseconds

- indigo_tools:
	- indigo_generator: vendor SDK hot-plug drivers, C++ output and new DSL attributes (multi_device_support, max_devices, supported_architecture, reject_change, accept_while_busy, ...) added
	- indigo_generator: abort requests of generated drivers overtake queued requests, guide pulses run at time critical priority
	- indigo_generator: fix properties of generated drivers left BUSY after a disconnect, every later change of such a property was ignored
	- indigo_generator: fix a lost connection of a generated multi-device driver not disconnecting all of its devices
	- driver_editor: web based editor of the .driver generator sources added

- behaviour common to many drivers:
	- an aborted, stalled or failed move keeps the requested target, only the value shows the reached position, and no idle poll rewrites the target; this applies also to a failed SYNC and to an abort that cancels a queued request: all focusers, rotator_asi, rotator_lunatico, rotator_simulator, the Alpaca rotator and focuser, dome_baader, dome_beaver, dome_nexdome, mount_nexstar, mount_simulator
	- an aborted or failed move ends ALERT, never OK, and a later idle poll no longer turns it OK: focusers, rotators (rotator_asi, rotator_lunatico, the ARCO rotator of focuser_primaluce) and mounts (an aborted, stalled or short GOTO, park or home)
	- driver specific properties renamed with the X_ prefix, item names are unchanged, saved values of the old names are not loaded:
		- ccd_asi: PIXEL_FORMAT, ASI_ADVANCED, ASI_PRESETS, ASI_CUSTOM_SUFFIX -> X_PIXEL_FORMAT, X_ADVANCED, X_PRESETS, X_CUSTOM_SUFFIX
		- ccd_atik: ATIK_PRESETS, ATIK_WINDOW_HEATER -> X_PRESETS, X_WINDOW_HEATER
		- ccd_playerone: PIXEL_FORMAT, POA_ADVANCED, POA_PRESETS, POA_CUSTOM_SUFFIX, POA_SENSOR_MODE -> X_PIXEL_FORMAT, X_ADVANCED, X_PRESETS, X_CUSTOM_SUFFIX, X_SENSOR_MODE
		- ccd_qhy, ccd_qhy2: PIXEL_FORMAT, QHY_ADVANCED, READ_MODE -> X_PIXEL_FORMAT, X_ADVANCED, X_READ_MODE
		- ccd_qsi: QSI_READOUT_SPEED, QSI_ANTI_BLOOM, QSI_PRE_EXPOSURE_FLUSH, QSI_FAN_MODE -> X_QSI_*
		- ccd_svb: PIXEL_FORMAT, SVB_ADVANCED -> X_PIXEL_FORMAT, X_ADVANCED
		- dome_dragonfly: X_DOME_SETTINGS, X_DOME_BUTTON_FUNCTION
		- dome_nexdome: X_REVERSED, X_RESET_SHUTTER_COMM, X_FIND_HOME, X_CALIBRATE, X_POWER
		- dome_nexdome3: X_FIND_HOME, X_HOME_POSITION, X_MOVE_THRESHOLD, X_BATTERY_POWER, X_ACCELERATION_TIME, X_VELOCITY, X_RANGE, X_SETTINGS, X_RAIN_SENSOR, X_XB_STATE
		- focuser_asi: EAF_BEEP_ON_MOVE, EAF_CUSTOM_SUFFIX, EAF_BATTERY_INFO -> X_BEEP_ON_MOVE, X_CUSTOM_SUFFIX, X_BATTERY_INFO
		- focuser_astroasis: BEEP_ON_POWER_UP_PROPERTY, BEEP_ON_MOVE_PROPERTY, BACKLASH_DIRECTION_PROPERTY, CUSTOM_SUFFIX, BLUETOOTH_PROPERTY, BLUETOOTH_NAME_PROPERTY, FACTORY_RESET_PROPERTY, BOARD_TEMPERATURE_PROPERTY -> X_ prefixed
		- focuser_dsd: DSD_MODEL_HINT, DSD_STEP_MODE, DSD_COILS_MODE, DSD_CURRENT_CONTROL, DSD_TIMINGS -> X_DSD_*
		- focuser_ioptron: ZERO_SYNC -> X_FOCUSER_ZERO_SYNC
		- focuser_lunatico, rotator_lunatico: LA_STEP_MODE, LA_POWER_CONTROL, LA_MOTOR_WIRING, LA_MOTOR_TYPE, LA_TEMPERATURE_SENSOR -> X_FOCUSER_* and X_ROTATOR_*
		- mount_ioptron: X_PROTOCOL_VERSION, X_MOUNT_MERIDIAN_HANDLING, X_MOUNT_MERIDIAN_LIMIT
		- mount_nexstar: X_TRACKING_MODE, X_COMMAND_GUIDE_RATE
		- mount_starbook: X_STARBOOK_TIMEZONE, X_STARBOOK_RESET
		- mount_synscan: X_POLARSCOPE, X_MOUNT_USE_ENCODERS, X_MOUNT_AUTOHOME, X_MOUNT_AUTOHOME_SETTINGS, X_MOUNT_OPERATING_MODE
		- mount_temma: X_TEMMA_CORRECTION_SPEED, X_TEMMA_HIGH_SPEED, X_TEMMA_ZENITH
		- wheel_mi: MI_SFW_COMMANDS -> X_MI_SFW_COMMANDS
		- wheel_playerone: POA_CUSTOM_SUFFIX, POA_RESET -> X_CUSTOM_SUFFIX, X_RESET
	- focusers: move requests and motion settings (limits, reverse, compensation, backlash, speed) are refused during a move with a BUSY message, an abort while idle sends no stop, a refused stop keeps the move BUSY so it can be retried, a stall or a persistent read failure stops the motor, a disconnect during a move stops the focuser, and motion made with a hand controller or a vendor app is followed
	- focusers: FOCUSER_LIMITS that are inverted or exclude the position are refused, the position ranges follow the device travel, a missing temperature probe shows FOCUSER_TEMPERATURE IDLE instead of a sentinel value, settings and SYNC are confirmed by readback and a connection is refused when the device does not identify itself
	- mounts: a motion still running at disconnect is stopped, a failed position reply keeps the last coordinates with ALERT, a refused slew shows the reason given by the controller and a request is no longer overwritten by a status poll processed at the same time
	- mounts: a guide pulse requested while another pulse on the same axis runs replaces it instead of being dropped: mount_ioptron, mount_lx200, mount_nexstar, mount_nexstaraux
	- domes: a failed park, shutter or flap request ends ALERT instead of staying BUSY or keeping the requested switch, relative moves are no longer sent short, malformed replies are no longer taken as values or acknowledgements, and DOME_ABORT_MOTION also cancels requests waiting in the queue
	- domes: sync added to dome_beaver, dome_nexdome and dome_nexdome3; INFO driver version no longer shown as 32.x in dome_baader, dome_nexdome and dome_nexdome3
	- aux: a switch request is no longer reverted by a status poll running at the same time, a request the device does not confirm ends ALERT: aux_cloudwatcher, aux_mgbox, aux_ppb, aux_svbpowerbox, aux_uch, aux_upb, aux_upb3, aux_usbdp, aux_wbplusv3, aux_wbprov3, aux_wcv4ec
	- cameras: a streaming request during an exposure, or an exposure request while streaming, is refused with ALERT instead of being ignored: ccd_asi, ccd_playerone, ccd_simulator, ccd_svb and the ToupTek family
	- fix buffer overflows on long or unterminated device replies in aux, gps, wheel, mount and dome drivers


## New drivers:
- indigo_system_alpaca:
	- ASCOM Alpaca client driver added (under development, not installed by default), servers are discovered on the network or listed in X_ALPACA_SERVERS and their cameras, mounts, focusers, rotators, domes, filter wheels, cover calibrators, switches, observing conditions and safety monitors appear as INDIGO devices

- indigo_polaralign_mlastro:
	- MLAstro RPA polar alignment platform driver added


## Driver API 3:
- Drivers migrated to INDIGO driver API 3:
	- Aux: aux_asiair, aux_dragonfly, aux_joystick, aux_rpio
	- CCD: ccd_iidc, ccd_mi, ccd_ptp, ccd_qsi, ccd_uvc
	- Domes: dome_baader, dome_dragonfly, dome_nexdome, dome_nexdome3, dome_talon6ror
	- Focusers: focuser_efa, focuser_lacerta, focuser_lakeside, focuser_lunatico, focuser_mjkzz, focuser_moonlite, focuser_nfocus, focuser_nstep, focuser_optec, focuser_optecfl, focuser_prodigy, focuser_robofocus, focuser_steeldrive2, focuser_wemacro
	- GPS: gps_gpsd
	- Guiders: guider_asi
	- Mounts: mount_nexstar, mount_pmc8, mount_starbook, mount_synscan, mount_temma
	- Rotators: rotator_lunatico, rotator_optec
	- Wheels: wheel_mi

## Driver generator:
- Drivers migrated to code generator:
	- Aux: aux_asiair, aux_cloudwatcher, aux_dragonfly, aux_mgbox, aux_rpio
	- CCD: ccd_asi, ccd_atik, ccd_atik2, ccd_dsi, ccd_fli, ccd_iidc, ccd_mi, ccd_playerone, ccd_qhy, ccd_qhy2, ccd_qsi, ccd_simulator, ccd_ssag, ccd_svb, ccd_sx, ccd_uvc
	- Domes: dome_baader, dome_beaver, dome_dragonfly, dome_nexdome, dome_nexdome3, dome_talon6ror
	- Focusers: focuser_asi, focuser_askar, focuser_astroasis, focuser_dsd, focuser_efa, focuser_fli, focuser_focusdreampro, focuser_ioptron, focuser_lacerta, focuser_lakeside, focuser_lunatico, focuser_mjkzz, focuser_moonlite, focuser_mypro2, focuser_nfocus, focuser_nstep, focuser_optec, focuser_optecfl, focuser_prodigy, focuser_qhy, focuser_robofocus, focuser_steeldrive2, focuser_wemacro
	- GPS: gps_gpsd
	- Guiders: guider_asi
	- Mounts: mount_ioptron, mount_lx200, mount_nexstar, mount_pmc8, mount_rainbow, mount_simulator, mount_starbook, mount_synscan, mount_temma
	- Polar align: polaralign_simulator
	- Rotators: rotator_asi, rotator_lunatico, rotator_optec, rotator_wa
	- Wheels: wheel_asi, wheel_astroasis, wheel_fli, wheel_mi, wheel_playerone

## Windows support:
- Drivers migrated to Windows:
	- Agents: agent_astrometry
	- Aux: aux_dragonfly
	- CCD: ccd_baccam, ccd_svb
	- Domes: dome_baader, dome_dragonfly, dome_nexdome, dome_nexdome3, dome_talon6ror
	- Focusers: focuser_askar, focuser_efa, focuser_lacerta, focuser_lakeside, focuser_lunatico, focuser_mjkzz, focuser_moonlite, focuser_nfocus, focuser_nstep, focuser_optec, focuser_optecfl, focuser_prodigy, focuser_robofocus, focuser_steeldrive2, focuser_wemacro
	- Mounts: mount_mxhd, mount_pmc8, mount_starbook, mount_synscan, mount_temma
	- Polar align: polaralign_simulator
	- Rotators: rotator_lunatico, rotator_optec

## Async queue support:
- Drivers migrated to async queues:
	- Aux: aux_asiair, aux_dragonfly, aux_joystick, aux_mgbox, aux_rpio
	- CCD: ccd_altair, ccd_asi, ccd_atik, ccd_atik2, ccd_baccam, ccd_bresser, ccd_dsi, ccd_fli, ccd_iidc, ccd_mallin, ccd_mi, ccd_ogma, ccd_omegonpro, ccd_playerone, ccd_ptp, ccd_qhy, ccd_qhy2, ccd_qsi, ccd_rising, ccd_simulator, ccd_ssag, ccd_ssg, ccd_svb, ccd_svb2, ccd_sx, ccd_touptek, ccd_uvc
	- Domes: dome_baader, dome_beaver, dome_dragonfly, dome_nexdome, dome_nexdome3, dome_talon6ror
	- Focusers: focuser_asi, focuser_askar, focuser_astroasis, focuser_dsd, focuser_efa, focuser_fli, focuser_focusdreampro, focuser_ioptron, focuser_lacerta, focuser_lakeside, focuser_lunatico, focuser_mjkzz, focuser_moonlite, focuser_nfocus, focuser_nstep, focuser_optec, focuser_optecfl, focuser_prodigy, focuser_robofocus, focuser_steeldrive2, focuser_wemacro
	- GPS: gps_gpsd
	- Guiders: guider_asi
	- Mounts: mount_ioptron, mount_mxhd, mount_nexstar, mount_pmc8, mount_rainbow, mount_simulator, mount_starbook, mount_synscan, mount_temma
	- Polar align: polaralign_simulator
	- Rotators: rotator_asi, rotator_lunatico, rotator_optec, rotator_wa
	- Wheels: wheel_asi, wheel_astroasis, wheel_fli, wheel_mi, wheel_playerone

## Driver changes:
- indigo_agent_alpaca:
	- ASCOM Alpaca conformance fixes, malformed requests are rejected with HTTP 400
	- the guider of a mount is paired into its Telescope (CanPulseGuide, PulseGuide, IsPulseGuiding), standalone guiders and AO units are no longer exposed as telescopes
	- fix pulse guiding sending N/S pulses to RA and E/W to DEC, and guide rates reported in % of sidereal instead of deg/s
	- fix mounts using the equinox of date reporting J2000 coordinates, DestinationSideOfPier added
	- fix ImageArray flipped vertically and with wrong RGB order, and sensor size, pixel size and MaxADU reported as 0
	- focuser reports IFocuserV3, rotator reports IRotatorV3 with Sync and MoveMechanical
	- fix switch names of outlets and a crash when a device is unplugged or a remote server disappears during a request

- indigo_agent_astrometry:
	- fix field angle reported for the solver reference pixel instead of the image centre, up to 2.6° off with wide fields near the pole
	- fix solver failures not detected and crashes on truncated or malformed images
	- an image uploaded while a solve is running is rejected

- indigo_agent_config:
	- fix LOAD reporting OK although nothing was restored (missing file, rejected driver or profile, absent agent, timeout), the driver selection is confirmed against the server
	- fix SAVE reporting OK when writing failed, the previous configuration is kept, and names with path separators are refused
	- fix configurations saved on a non-default server port not loadable and configurations with many agents losing their last records

- indigo_agent_guider:
	- Multi Kernel GP RA correction mode added (AGENT_GUIDER_CORRECTION_MODE_RA.MKGP), Predictive PEC with a second periodic stage, with its own learned model; switching between PPEC and MKGP keeps what either has learned
	- PI, PPEC and MKGP use the measured guiding cycle duration instead of exposure + delay
	- automatic calibration step (AGENT_GUIDER_SETTINGS.STEP0 = 0, new default) estimated from the pixel scale, calibration no longer loops halving and doubling the step and fails with a clear message when the guider does not move the mount
	- fix failed or timed out guide pulses being ignored, calibration fails and guiding stops or continues according to CONTINUE_ON_GUIDING_ERROR
	- fix frames with zero drift left out of RMSE statistics and PPEC learning, and RA-only dithering changing the dither magnitude
	- fix crash on shutdown or when ADDITIONAL_INSTANCES is reduced while an instance is running

- indigo_agent_imager:
	- fix a barrier group waiting forever when a member was aborted or failed, and the leader dithering while members still exposed
	- fix batches reported successful after failed exposures or a failed stream, and preview, batch or streaming staying BUSY when the camera disconnected
	- fix the external shutter not aborted on abort and an aborted single frame repeated up to three times
	- fix the default U-Curve focus estimator not used on a fresh configuration

- indigo_agent_mount:
	- fix a slew of a parked mount or dome continuing before the unpark finished, and a slew reported successful when the mount did not reach the target
	- fix an unset site (0° N, 0° E) written to the mount and the dome over their valid site
	- fix FITS headers with negative coordinates losing the sign between 0 and -1 degree
	- LX200 server: fix incomplete commands executed, the ACK byte not answered, Sd +00 decoded as negative and Sr with decimal minutes; invalid coordinates are refused

- indigo_agent_scripting:
	- fix crashes with invalid blob objects and a heap overflow when the 127th script is added, and failed on-load and on-unload scripts reported OK
	- fix on-load scripts started before the configuration was restored
	- indigo_set_timer_at() and indigo_set_timer_at_utc() removed, use indigo_set_timer() with indigo_utc_diff() or indigo_local_time_diff()
	- Sequencer.js: fix quotes or control characters in text arguments breaking steps and a missing agent or device leaving the sequence BUSY, calibrate_guiding() initial step argument added

- indigo_ao_sx:
	- fix guider RA pulses, the AO items were used and the 10 ms unit conversion was missing
	- fix replies of the unit not checked, failed commands end ALERT and a silent unit fails the connection

- indigo_aux_asiair, indigo_aux_rpio:
	- fix outputs not switching on a Raspberry Pi 5
	- X_AUX_PWM added, PWM is opt-in and disabled by default, a rejected PWM frequency or duty cycle ends ALERT
	- aux_asiair: second PWM channel items renamed from OUTLET_2 to OUTLET_4, after the output they drive

- indigo_aux_arteskyflat, indigo_aux_geoptikflat:
	- fix any reply starting with "*" accepted for any command, a failed light change shows the last accepted value

- indigo_aux_astromechanics:
	- fix sky brightness ending ALERT under a dark sky, the driver waits up to 130 s for a measurement

- indigo_aux_cloudwatcher:
	- fix humidity of sensors without precise encoding, factory constants decoded 256 too low, and the pressure limited to 100 hPa
	- fix cloudwatcher://host URLs opened as a serial port

- indigo_aux_dsusb, indigo_aux_rts:
	- exposures timed by a monotonic deadline, they no longer last longer than requested under load
	- aux_rts: fix connecting firing the shutter and holding it open until the first exposure ended

- indigo_aux_flatmaster:
	- fix 0 % not being the lowest brightness on firmware 2.1 and later

- indigo_aux_flipflat:
	- fix the cover state of a Flip-Mask or Remote Dust Cover not read at connect, cover moves may take up to 30 s

- indigo_aux_joystick:
	- fix crashes after disconnect, reconnect or unplug, and memory corruption with many devices, buttons or axes on Linux

- indigo_aux_mgbox:
	- fix crash on truncated or malformed GPS and weather sentences, a lost connection is reported by ALERT

- indigo_aux_ppb, indigo_aux_upb, indigo_aux_upb3:
	- fix "PeagasusAstro" in INFO_DEVICE_MODEL
	- outlets, heaters, USB ports and dew control follow the state the box reports, they were read at connect only
	- aux_ppb: fix saving outlet states as power-on default, the box powered up with all outputs off
	- aux_upb: fix a crash when connecting a UPB v1

- indigo_aux_skyalert:
	- fix readings read only once at connect, and pressure reported in Pa instead of hPa

- indigo_aux_sqm:
	- fix crash on a truncated record, and replies mixed up with interval reports

- indigo_aux_wbplusv3, indigo_aux_wbprov3:
	- fix outlet voltage and heater power rounded down by one step

- indigo_aux_wcv4ec:
	- fix a cover move ending OK at the side it was leaving, open and close detection waiting forever, and changing one angle of X_COVER_SET_OPEN_CLOSE resetting the other

- indigo_ccd_asi:
	- fix 0 °C published as sensor temperature right after connecting, and a reversing guide pulse leaving the previous relay on

- indigo_ccd_atik, indigo_ccd_qhy, indigo_ccd_qhy2:
	- fix server crash when the driver is unloaded and loaded again

- indigo_ccd_atik2:
	- fix implausible sensor temperatures published (e.g. 20760 °C)

- indigo_ccd_fli:
	- fix the cooler set point shared by all connected cameras and the readout loop busy-spinning during the exposure

- indigo_ccd_iidc:
	- fix legacy (non-Format7) modes delivering no frames after a framerate change

- indigo_ccd_pentax:
	- fix a DSLR_ISO request overwritten by the state poll

- indigo_ccd_ptp:
	- DSLR_CAPTURE_DESTINATION added for Canon cameras
	- fix memory corruption in the macOS ICA transport

- indigo_ccd_qhy:
	- Apple Silicon support added
	- fix QHY5 firmware not loaded on macOS

- indigo_ccd_qhy2:
	- QHY SDK updated to 26.07.21 and firmware updated (Origin678C, QHY26800A, QHY585, QHY5III662, QHY661, QHY676, QHY992 added), macOS 14 or later is required
	- hot-plug support added
	- fix exposure taking twice its duration on cameras timing the exposure during readout (e.g. QHY5), and streaming offered on cameras without live video

- indigo_ccd_qsi:
	- fix a failed connection leaving the camera unusable until the driver was reloaded, abort and disconnect are no longer blocked while waiting for the image

- indigo_ccd_simulator:
	- the guider camera follows a connected Mount Simulator and guides it, without one pulses shift the image
	- SIMULATION_SETUP.J2000 renamed to EPOCH and GUIDER_MODE.FLIP to FLIPPED_STARS
	- fix guide offsets on the west side of the pier and the polar error applied against the J2000 pole

- indigo_ccd_sx:
	- X_CCD_FLOOD_LED added for cameras with a flood LED

- indigo_ccd_touptek, indigo_ccd_altair, indigo_ccd_baccam, indigo_ccd_bresser, indigo_ccd_mallin, indigo_ccd_ogma, indigo_ccd_omegonpro, indigo_ccd_rising, indigo_ccd_svb2:
	- SDKs updated to 60.32499.20260902
	- fix X_CCD_BIN_MODE not defined on connect, hidden controls written to the saved configuration, and the filter wheel slot not read at connect
	- a lost frame is detected from the measured download time instead of a fixed exposure + 25 s, which stalled guiding

- indigo_ccd_uvc:
	- fix bulk transfer cameras (e.g. SVBONY SV205) delivering frames only for the first acquisition

- indigo_dome_baader:
	- fix an operation stopped by the emergency close (rain, wind, timeout, power cut) staying BUSY or ending OK

- indigo_dome_beaver:
	- fix X_CONDITIONS_SAFETY not reported when unsafe at connection, and a second request overwriting a running one

- indigo_dome_dragonfly:
	- the relay device connects through the DEVICE_PORT of the dome device
	- fix the roof timeout expiring late and a stale UDP datagram taken as a reply

- indigo_dome_nexdome3:
	- fix a GOTO completing OK while the dome still rotated or after the controller refused it, and a rotation started outside the driver announced as a park

- indigo_dome_simulator:
	- fix DOME_SHUTTER reported OK at once while the shutter still moved

- indigo_dome_skyroof:
	- X_MOUNT_PARK_STATUS restored, the heater switch is X_HEATER_CONTROL again
	- fix a roof move staying BUSY forever when the status is not answered

- indigo_dome_talon6ror:
	- fix open, close or abort rejected by the controller reported as success, and configuration writes sent without checksum

- indigo_focuser_askar:
	- fix moves reported finished while the motor was still turning
	- backlash, reverse and motor mode are offered only when the firmware can read them

- indigo_focuser_dmfc:
	- fix connection, the port was opened at 9600 instead of 19200 baud
	- fix X_FOCUSER_LED switched off when enabled

- indigo_focuser_dsd:
	- fix connect blocking for 100 s per command on a silent port, and an inward move past zero driving the focuser to the maximum position

- indigo_focuser_fc3:
	- fix firmware 2.3.0 replies without prefixes not read, and relative moves clamped at the wrong limit

- indigo_focuser_fli:
	- fix connect hanging when the focuser never reports the end of homing
	- the device name no longer has the " #<slot>" suffix

- indigo_focuser_focusdreampro:
	- fix the controller never detected, requests were sent without the newline terminator
	- the port is selected by the CP2102 USB ID instead of a fixed default port

- indigo_focuser_ioptron:
	- fix relative moves counted from the last target instead of the measured position
	- model (iEAF or iAFS) and firmware revision added to INFO

- indigo_focuser_lacerta:
	- connect requires the FMC or MFOC identity, a silent port no longer blocks every command for up to 50 s
	- FOCUSER_LIMITS maximum follows the firmware

- indigo_focuser_lakeside:
	- fix an idle abort stopping the next move, and the FOCUSER_COMPENSATION range

- indigo_focuser_lunatico, indigo_rotator_lunatico:
	- LUNATICO_MODEL and port configuration properties removed, the driver offers a fixed set of devices (the Main port plus a focuser, a rotator and a powerbox for each of the Exp and Third ports)
	- fix rotator SYNC ignored when the angle was not 0 at connect, and the rotator angle jumping after a ROTATOR_LIMITS change

- indigo_focuser_mjkzz:
	- hold power set at connect to 12 instead of the out-of-range 16

- indigo_focuser_moonlite:
	- connect no longer resets the controller to full step and the fastest speed
	- fix the FOCUSER_COMPENSATION range

- indigo_focuser_mypro2:
	- fix a large inward move sending the focuser to the far end of travel, and a FOCUSER_LIMITS change staying BUSY

- indigo_focuser_nfocus:
	- fix FOCUSER_SPEED lost at the next connection

- indigo_focuser_nstep:
	- fix a negative FOCUSER_COMPENSATION sent malformed, after which the next connection was refused

- indigo_focuser_optec:
	- fix FOCUSER_COMPENSATION writes sent as a malformed command

- indigo_focuser_optecfl:
	- only the first focuser of the hub has DEVICE_PORT, FOCUSER_LIMITS shows the travel of the focuser and is read-only

- indigo_focuser_primaluce:
	- connection over Wi-Fi (http://host[:port]) added and Wi-Fi station mode fixed
	- X_PRESETS, X_PRESET_NAMES and X_PRESET_GOTO added for the nine stored positions, MIDDLE added to X_LEDS
	- position ranges follow the calibrated travel
	- ARCO rotator: fix GOTO, motion completion and calibration, SYNC added
	- fix requests answered with ERROR reported as done, a move refused for a missing 12 V supply says so

- indigo_focuser_prodigy:
	- fix AUX_POWER_OUTLET outlet 2 always reported off, and the port opened twice when the focuser and the powerbox connect

- indigo_focuser_robofocus:
	- SYNC added, FOCUSER_LIMITS maximum is read from and written to the controller

- indigo_focuser_steeldrive2:
	- FOCUSER_POSITION is read-only and moves are refused while the controller runs temperature compensation

- indigo_focuser_usbv3:
	- fix replies read one command late after a speed or limit change, the move after an abort ending at once, and failed settings reported OK
	- abort and disconnect no longer wait for the end of a move

- indigo_focuser_wemacro:
	- fix a batch with more than one shutter release per step ending early, and COUNT 0 starting an endless batch

- indigo_gps_gpsd:
	- fix a lost gpsd connection going unnoticed, a crash on disconnect and a CPU spin on split messages

- indigo_gps_nmea:
	- fix the device disconnecting on unknown or bad checksum sentences, and overflows on overlong sentences

- indigo_guider_cgusbst4, indigo_guider_gpusb:
	- fix overlapping guide pulses, a new pulse replaces the running one

- indigo_mount_asi:
	- fix park, a parked mount was reported unparked and could not be released; MOUNT_PARK_SET added

- indigo_mount_ioptron:
	- fix HC8406/HC8407 selection, autodetection and commands
	- model detection updated for current products, alt-azimuth mounts supported
	- :ZS/:ZQ/:ZE/:ZC guide pulses used on firmware 210101 and later
	- fix sync below ±27.8° declination, west longitudes, King and custom tracking rates and the UTC time on protocol 2.0, 2.5 and 3.0

- indigo_mount_lx200:
	- ESP32Go and Meade LX200 Classic profiles added
	- fix the mount site overwritten with 0, 0 at connect and GOTO completion on the generic profile
	- Gemini: X_GEMINI_STARTUP and X_GEMINI_PARK_POSITION added, fix refused sync, park, clock transfer and Double Precision mode
	- Astro-Physics: X_AP_SYNC_MODE, X_AP_PARK_POSITION, GTOCP4 autodetection and :GOS# polling added
	- ZWO AM: park, MOUNT_PARK_SET, X_ZWO_MERIDIAN, X_ZWO_MERIDIAN_LIMIT and X_ZWO_MAX_SLEW_SPEED added
	- fix park, tracking and guiding issues of NYX-101, OnStep, aGotino, OpenAstroTracker, TeenAstro, StarGO and Meade Autostar

- indigo_mount_nexstar:
	- MOUNT_PARK_SET added
	- fix park to a negative declination, hand controller firmware 35 misidentified and MOUNT_GUIDE_RATE missing on Celestron hand controllers

- indigo_mount_nexstaraux:
	- fix crash when the connection is lost, the mount going silent after one bad reply and unpark slewing to the park position
	- fix RA guide pulses, coordinates in the southern hemisphere and tracking stopped by the end of a pulse or a manual motion
	- GOTO approach, model in MOUNT_INFO, controller warnings and MOUNT_SIDE_OF_PIER for German mounts added

- indigo_mount_pmc8:
	- fix manual motion and DEC guide directions, MOUNT_SLEW_RATE.GUIDE moving at 25x sidereal and wrong coordinates after a reconnect
	- MOUNT_TYPE.AUTO added and selected by default

- indigo_mount_rainbow:
	- guider device, MOUNT_SIDE_OF_PIER, X_RAINBOW_POWER, X_RAINBOW_TEMPERATURE and X_RAINBOW_STATUS added
	- park slews to MOUNT_PARK_POSITION, the home search moved to MOUNT_HOME
	- fix north and south swapped and MOUNT_GUIDE_RATE set with a wrong command
	- network default port changed from 4030 to 7100

- indigo_mount_simulator:
	- fix MOUNT_SIDE_OF_PIER east and west swapped and the MOUNT_MOTION_RA direction
	- guide pulses move the mount at GUIDER_RATE, the pointing is shared with the CCD simulator

- indigo_mount_starbook:
	- fix the site reset to 0/0 at connect, west longitudes sent as east and a GOTO reported OK before the slew ended
	- MOUNT_PARK_POSITION and MOUNT_PARK_SET removed

- indigo_mount_synscan:
	- "Mount SynScan (aux)" device added for the snap (camera release) port
	- MOUNT_STATE and model names of current mounts added, X_MOUNT_OPERATING_MODE is read-only
	- fix MOUNT_SIDE_OF_PIER and north/south of motion and guiding ignoring the side of pier
	- fix RA and DEC guide pulses running one after the other, and failed commands reported OK

- indigo_mount_temma:
	- fix right ascension read and sent in a wrong unit, positions were off by up to 39 s
	- fix MOUNT_SIDE_OF_PIER reporting the opposite side and park putting the mount in standby before reaching the park position
	- MOUNT_TRACK_RATE.LUNAR and MOUNT_GUIDE_RATE removed

- indigo_polaralign_simulator:
	- fix POLARALIGN_OFFSET requests ignored, the simulated platform did not move

- indigo_rotator_asi:
	- fix ROTATOR_LIMITS maximum changes never reaching the rotator

- indigo_rotator_optec:
	- fix negative targets sent as malformed commands, an X_ROTATE step marks the position unknown until X_HOME

- indigo_rotator_wa:
	- fix a move waiting forever when the rotator does not report its end

- indigo_wheel_asi, indigo_wheel_fli, indigo_wheel_atik, indigo_wheel_sx:
	- fix failed reads or moves reported as success or polling forever

- indigo_wheel_indigo:
	- connect waits until the wheel reaches filter 1, a slot move no longer blocks other requests

- indigo_wheel_optec:
	- slot count read from the wheel ID instead of always 8, fix reconnect on the same port

- indigo_wheel_qhy:
	- fix CFW3 using the previous session's slot after connect, slots above 10 are sent as A to F

- indigo_wheel_xagyl:
	- fix model, firmware and serial number never published in INFO


# [3.0-7] - 03 Sep Thu 2026
## Overall:
- indigo_timers: several race conditions fixed

# [3.0-6] - 02 Sep Wed 2026
## Overall:
- indigo_tools:
	- indigo_generator: the generated multi-device connection handler no longer leaves the shared handle open when the driver specific initialization fails

- indigo_test:
	- integration test for the iOptron guide rate limits added

- security and robustness sweep:
	- hot-plug/connection races fixed in ccd_asi, wheel_asi, focuser_asi, rotator_asi, guider_asi, ccd_playerone, wheel_playerone, ccd_fli, focuser_fli, wheel_fli, ccd_svb, ccd_touptek, ccd_qsi and ccd_dsi - connect and disconnect are now serialized with the driver global hot-plug enumeration mutex
	- close on connection failure fixed in the multi-device drivers ao_sx, aux_upb, aux_upb3, focuser_primaluce, mount_ioptron, mount_nexstaraux and mount_lx200
	- a memory overflow, a dangling lock and a potential crash fixed in mount_synscan, guider_asi and ccd_touptek
	- compiler warnings silenced

## Driver changes:
- indigo_mount_mxhd:
	- new driver for MX-HD mounts added - #769

- indigo_ccd_dsi:
	- fix camera recognition, the camera wake-up sequence lost in the 3.0 migration is restored
	- fix pre- and post-renumeration USB product IDs being treated as equivalent, a camera with the firmware already loaded is no longer re-flashed and a camera without firmware is no longer offered as a device

- indigo_guider_asi:
	- fix the hot-plug enumeration mutex left locked after a successful plug event, which blocked all later plug and unplug handling

- indigo_ccd_touptek:
	- fix potential crash when a disconnect is requested after a failed open

- indigo_mount_ioptron:
	- fix guide rate limits, the V2.5/V3 protocol accepts two digits per axis only
	- fix :ST1# error handling, the success acknowledgement is now required

- indigo_mount_lx200:
	- fix shared device count underflow on autodetection failure, which prevented later reconnects
	- fix the shared serial handle being left open when the focuser or AUX device detects an unsupported mount type

- indigo_mount_asi:
	- fix shared device count underflow on handshake failure or on a connection lost mid-session, which made the driver refuse to reopen the port until the server was restarted
	- fix a failed mount handshake closing the shared connection while the guider was still using it

- indigo_mount_synscan:
	- fix crash in UDP discovery
	- fix stack overflow while parsing a long host name in synscan://host:port
	- fix guider pulse workers left blocked on disconnect

- indigo_mount_pmc8:
	- typos fixed


# [3.0-5] - 31 Aug Mon 2026
## Overall:
- indigo_server:
	- web GUI: complete refactoring - jQuery removed, Bootstrap upgraded to 5, Vue upgraded to 3
	- web GUI: dark appearance is now the default
	- web GUI: new astrometry page with agent controls, index toggles and image preview
	- web GUI: imager page shows focus settings relevant to the selected focus estimator only, plus autofocus graph, selected star markers, dithering and meridian pause drop downs
	- web GUI: guider page shows image preview with star markers, graphs moved into the preview as bottom overlay, and adds capture mode, exposure, guiding rate, drift detection, RA/Dec correction mode, integral stack, calibration and dithering sections
	- web GUI: mount page uses mount agent coordinates and routes actions through AGENT_START_PROCESS
	- web GUI: control panel has two-column wide-layout navigation
	- web GUI: script editor redesigned to two-column layout with script list, dirty indicator and sequence script badges
	- web GUI: messages and errors are timestamped
	- web GUI: an unchanged script is no longer rewritten when it is executed or deleted

- indigo_libs:
	- dome slaving and field derotation moved from the dome drivers to the Mount Agent
	- legacy SNOOP/SLAVING support removed from dome and mount drivers
	- DOME_ON_HORIZONTAL_COORDINATES_SET renamed to DOME_ON_COORDINATES_SET
	- AGENT_RESET_ITEM and MOUNT_STATE_SLEW_ITEM behaviour unified across agents and drivers
	- message definition order changed for mount and dome drivers to send STATUS before other properties
	- indigo_json: fix truncation of text values longer than 1023 characters, which shortened long scripts in any JSON client
	- indigo_align: fix the sign of the derotation rate, it now matches the rate of change of the parallactic angle
	- indigo_dome_driver: fix dome azimuth, sanitize dome dimensions so the mount geometry fits in the dome, change default dome dimensions, show dimensions with mm resolution
	- indigo_ccd_driver: CCD_LENS.PHYSICAL_LENGTH added
	- indigo_ccd_driver: session night file name template placeholder %N added - #744
	- uni_io: serial port name added to the handle

- indigo_test:
	- serial simulators and integration tests added for 44 more drivers, 72 integration and 13 unit test executables in total
	- unit tests added for the parallactic angle and the derotation rate

- security and robustness sweep:
	- possible memory overflows and state propagation issues fixed in agent_alpaca, agent_astap, agent_astrometry, agent_config, agent_imager, agent_mount, ccd_ptp, dome_nexdome3, focuser_steeldrive2, gps_gpsd, mount_synscan and system_ascol
	- locking issues, memory leaks, a memory overflow and a dangling timer fixed in ccd_atik2, focuser_mjkzz_bt and focuser_wemacro_bt

## Driver changes:
- indigo_agent_mount:
	- dome slaving support added, the slaved dome follows the mount only when the mount is unparked and tracking
	- field derotation refactored, derotation runs only when the mount is unparked and tracking
	- AGENT_MOUNT_ENABLE_DOME_SLAVING, AGENT_MOUNT_ENABLE_DEROTATION and AGENT_MOUNT_ENABLE_JOYSTICK_CONTROL added to AGENT_PROCESS_FEATURES
	- AGENT_DOME_START_... added to AGENT_START_PROCESS, AGENT_DOME_STATE and AGENT_DOME_FEATURES added
	- AGENT_MOUNT_STATE_SLAVED_DOME and AGENT_MOUNT_STATE_SLAVED_ROTATOR added to AGENT_MOUNT_STATE
	- joystick support added
	- slew and sync processes execute driver operations simultaneously, the rotator moves together with the mount and the dome
	- park/unpark of a slaved dome happens simultaneously with the master mount
	- abort process aborts rotator motion as well
	- dome slaving waits for the end of a manual mount move
	- fix dome slaving in the southern hemisphere, hysteresis removed from dome sync
	- fix slaving lights: alert state is propagated, lights are turned off when the rotator or the mount is deselected

- indigo_agent_scripting:
	- wait_until_solar_altitude_below, wait_until_target_altitude_above, break_if_solar_altitude_above and break_if_target_altitude_below added to the sequencer
	- Sequencer.js updated with dome slaving and field derotation

- indigo_ccd_ptp:
	- Olympus OM-1 support added
	- image format count increased from 6 to 7
	- DSLR_DELETE_IMAGE item names fixed

- indigo_ccd_rpi:
	- fixed - #771

- indigo_rotator_falcon:
	- fix goto reporting completion while the rotator was still moving and hanging busy on a goto to the current position

- indigo_wheel_indigo:
	- fix occasional slow or garbage response leaving the wheel in a wrong state

- indigo_dome_dragonfly:
	- failed lunatico_open handled correctly

- indigo_dome_talon6ror:
	- superfluous pthread_mutex_unlock removed

- indigo_dome_simulator:
	- DOME_STATE support added
	- shutter control fixed

- indigo_rotator_simulator:
	- reverse direction support added
	- rotator uses the shortest path for movement

- indigo_mount_simulator:
	- unified message added

- indigo_mount_lx200:
	- do not switch mount type when starting tracking - #759

- indigo_mount_ioptron:
	- can park fixed for CEM70, CEM70EC, CEM26 and CEM26EC
	- fix malformed :SPA and :SPH commands used to set the default park position

- indigo_focuser_dsd:
	- focuser timer rescheduling fixed

- indigo_focuser_mjkzz_bt:
	- wrong name fixed

- indigo_aux_joystick:
	- focuser mapping removed, code cleanup

- indigo_agent_config:
	- fix deadlock while loading a configuration

- indigo_ccd_simulator:
	- JPEG preview added for platesolver agents


# [3.0-4] - 16 Aug Sun 2026
## Overall:
- indigo_server:
	- fix shell injection in RPI management: client provided SSID, password, country code and host time are now escaped
	- fix out of bounds write when too many command line arguments are given and missing value check for -b / --bonjour
	- fix memory leak and possible NULL description in dynamic driver list parsing
	- fix unchecked allocations, unbounded name copies and unescaped JSON in generated catalog resources
	- signals are now consumed synchronously by dedicated sigwait() threads instead of a non async-signal-safe handler
	- web GUI: build WebSocket and BLOB URLs from window.location, so HTTPS and TLS reverse proxies work
	- web GUI: fix sexagesimal editor sending coordinates immediately, RA/Dec edits are staged until Slew/Sync again
	- web GUI: fix WiFi setup component storing mode in a window global instead of component state

## Driver changes:
- indigo_agent_imager:
	- agent can now be killed while paused

- indigo_agent_guider:
	- agent can now be killed while paused

- indigo_ccd_simulator:
	- use finer focus blur 15 steps equal 1 pixel blur by default

- indigo_ccd_touptek & OEM:
	- update SDK v.60.32226.20260808

- indigo_agent_astrometry:
	- fix SCALE format, and add more permissive scale tolerance

- indigo_agent_astap:
	- fix SCALE format

- indigo_rotator_asi:
	- updted SDK v.1.6.0

- indigo_focuser_asi:
	- update sdk v.1.8.3

- indigo_wheel_asi:
	- update sdk v.1.8.5


# [3.0-3] - 05 Aug Thu 2026

## Driver changes:
- indigo_agent_mount:
	- fix AGENT_MOUNT_DISPLAY_COORDINATES initial state


# [3.0-2] - 04 Aug Tue 2026

## Overall:
- indigo_docs:
	- DRIVER_DEVELOPMENT_BASICS updated with INDIGO 3 API
	- HOME.md - better structure
	- CLIENT_DEVELOPMENT_BASICS.md update for 3.0 API
	- add GUIDING_CORRECTION_RESPONSE_TUNING.md
	- add INDIGO_SCRIPT_GUIDE.md
	- add README.md that leads to HOME.md

-  Makefile:
	- can now build debs for individual platforms

- scripts:
	- rpi_ctrl_v2.sh: fix deb versioning

- indigo_platesolver:
	- fix regression related to meridian flip

## Driver changes:
- indigo_agent_scripting:
	- Sequencer.js - whitespace fixes

- indigo_agent_mount:
	- fix display coordinates proprrty state, thus fixing regression in meridian flip
	- more regressions fixed related to the mount state lights

- indigo_ccd_askar:
	- add motor mode support
	- better handling of wifi devices

- indigo_agent_guider:
	- log more data to the guide log
	- add lag-1 stats for guiding repsonse
	- PPEC: indrease max dither frames to more resonable 60 frames
	- PPEC: allow period to drift
	- PPEC: more robust period detection when drift is allowd that prevents locking on harmonics
	- add short term RMSE over the last 200 frames

- indigo_mount_ioptron:
	- set tracking rate on proeprrty change not only on goto
	- send warning to the user if tacking can not be set, but do not fail the GOTO
	- SmartEQ handled specifically within 8407 protocol
	- new product codes added
	- Mount compatibility fixes

- indigo_mount_synscan:
	- update README.md


# [3.0-1] - 09 Jul Tue 2026

## Overall:
- INDIGO API version changed to 3.0
- Driver code generator added
- Windows support added (windows version will be released later)
- New portable I/O abstraction layer replacing platform-specific socket/file I/O
- New async queue support for better background tasks handling
- Build process handles INDIGO 3.0 versioning and packaging
- Property state added to messages
- PPEC (Predictive Periodic Error Correction) support added to guider agent
- Mount features and mount state properties added to mount agent
- %nT, %J, %h and %d placeholders added to file name templates
- Code review by AI for better code quality

## Driver generator:
- DRIVER_GENERATOR_MIGRATION.md documentation created
- Drivers migrated to code generator:
	- AO: ao_sx
	- Aux: aux_arteskyflat, aux_astromechanics, aux_dsusb, aux_fbc, aux_flatmaster, aux_flipflat, aux_geoptikflat, aux_ppb, aux_rts, aux_skyalert, aux_sqm, aux_svbpowerbox, aux_uch, aux_upb, aux_upb3, aux_usbdp, aux_wbplusv3, aux_wbprov3, aux_wcv4ec
	- Domes: dome_simulator, dome_skyroof
	- Focusers: focuser_astromechanics, focuser_dmfc, focuser_fc3, focuser_fcusb, focuser_primaluce, focuser_usbv3
	- GPS: gps_nmea, gps_simulator
	- Guiders: guider_cgusbst4, guider_gpusb
	- Mounts: mount_nexstaraux
	- Rotators: rotator_falcon, rotator_simulator
	- Wheels: wheel_atik, wheel_indigo, wheel_manual, wheel_optec, wheel_qhy, wheel_quantum, wheel_sx, wheel_trutek, wheel_xagyl

## Windows support:
- Framework and driver core migrated to uni_io
- indigo_server and indigo_prop_tool migrated to Windows
- Drivers migrated to Windows:
	- Agents: agent_alpaca, agent_auxiliary, agent_config, agent_guider, agent_imager, agent_mount, agent_scripting
	- AO: ao_sx
	- CCD: ccd_altair, ccd_asi, ccd_atik, ccd_bresser, ccd_dsi, ccd_fli, ccd_mallin, ccd_ogma, ccd_omegonpro, ccd_playerone, ccd_qhy2, ccd_rising, ccd_simulator, ccd_ssag, ccd_ssg, ccd_svb2, ccd_sx, ccd_touptek
	- Domes: dome_beaver, dome_simulator, dome_skyroof
	- Focusers: focuser_asi, focuser_astroasis, focuser_askar, focuser_astromechanics, focuser_dmfc, focuser_dsd, focuser_fc3, focuser_fcusb, focuser_fli, focuser_focusdreampro, focuser_ioptron, focuser_mypro2, focuser_primaluce, focuser_qhy, focuser_usbv3
	- GPS: gps_nmea, gps_simulator
	- Guiders: guider_cgusbst4, guider_gpusb
	- Mounts: mount_asi, mount_ioptron, mount_lx200, mount_nexstaraux, mount_rainbow, mount_simulator
	- Rotators: rotator_asi, rotator_falcon, rotator_simulator, rotator_wa
	- Aux: aux_arteskyflat, aux_astromechanics, aux_cloudwatcher, aux_dsusb, aux_fbc, aux_flatmaster, aux_flipflat, aux_geoptikflat, aux_mgbox, aux_ppb, aux_rts, aux_skyalert, aux_sqm, aux_svbpowerbox, aux_uch, aux_upb, aux_upb3, aux_usbdp, aux_wbplusv3, aux_wbprov3, aux_wcv4ec
	- Wheels: wheel_asi, wheel_astroasis, wheel_fli, wheel_indigo, wheel_manual, wheel_optec, wheel_playerone, wheel_qhy, wheel_quantum, wheel_sx, wheel_trutek, wheel_xagyl

## Async queue support:
- Drivers migrated to async queues:
	- Agents: agent_alpaca, agent_auxiliary, agent_config, agent_guider, agent_imager, agent_mount, agent_scripting, agent_astrometry
	- AO: ao_sx
	- Aux: aux_arteskyflat, aux_astromechanics, aux_cloudwatcher, aux_dsusb, aux_fbc, aux_flatmaster, aux_flipflat, aux_geoptikflat, aux_ppb, aux_rts, aux_skyalert, aux_sqm, aux_svbpowerbox, aux_uch, aux_upb, aux_upb3, aux_usbdp, aux_wbplusv3, aux_wbprov3, aux_wcv4ec
	- Domes: dome_simulator, dome_skyroof
	- Focusers: focuser_astromechanics, focuser_dmfc, focuser_fc3, focuser_fcusb, focuser_mypro2, focuser_primaluce, focuser_qhy, focuser_usbv3
	- GPS: gps_nmea, gps_simulator
	- Guiders: guider_cgusbst4, guider_gpusb
	- Mounts: mount_asi, mount_lx200, mount_nexstaraux
	- Rotators: rotator_falcon, rotator_simulator
	- Wheels: wheel_atik, wheel_indigo, wheel_manual, wheel_optec, wheel_qhy, wheel_quantum, wheel_sx, wheel_trutek, wheel_xagyl


# [2.0-374] - 09 Jul Thu 2026

## Overall:
- indigo_ccd_driver:
	- %S name template fixed

## Driver fixes:
- indigo_agent_imager:
	- fix small error in backlash overshoot that may slightly affect AF accuracy
	- fix ucurve focus restoration in case the focuser uses double values (like 2m telescope at Rozhen)

- indigo_focuser_askar:
	- implement reverse motion
	- added netowork discovery

- indigo_focuser_ioptron:
	- fix the driver to work with real device

- indigo_ccd_simulator:
	- fix PE simulation
	- less agressive PE defaults so that the guider can keep up


# [2.0-372] - 09 Jun Tue 2026

## Driver fixes:
- indigo_agent_scripting:
	- Sequencer.js: capture_stream() fixed

- indigo_agent_imager:
	- show message when changing filter and image temperature compensation is On
	- fix AGENT_IMAGER_SELECTION* indexing in check_selection()
	- more robust disk usage calculation

- indigo_ccd_touptek & OEM:
	- Update SDK 60.31631.20260606


# [2.0-370] - 22 Nay Fri 2026

## Overall:
- replace unicode arrows with "->" for compatibility

- Build process:
	- changed to handle upcomming indigo3 3.0 beta
	- seveal small fixes

- indigo_ccd_driver:
	- fix comment of DATE-OBS

## Driver fixes:
- indigo_agent_alpaca:
	- small fixes

- indigo_ccd_playerone:
	- update SDK to 3.10.1

-indigo_ccd_ptp:
	- fix double free crash

- indigo_focuser_qhy:
	- add qhy_focuser_simulator

- indigo_ccd_qhy2:
	- Increase number of wheel slots to 8

# [2.0-368] - 04 May Mon 2026

## Overall:
- indigo_docs:
	- update %I and %T explanation

- indigo_ccd_driver:
	- add %nT name placeholder (%T rounds to full degree)
	- %T and %nT use target not current temperatire to be stable and predictable
	- add %I name placeholder ewwuivalent to %3I

# [2.0-366] - 02 May Sat 2026

## Overall:
- indigo_docs:
	- some corrections

- indigo_mount_driver:
	- MOUNT_HOME switch rule fixed
	- many fixes

- indigo_wheel_driver:
	- use correct property count for offsets

- indigo_fits:
	- fix 48 bit per pixel RGB images

- indigo_raw_utils:
	- fix 48 bit per pixel RGB images
	- indigo_find_stars_precise_threshold(): uses 12x12 grid to mitigate the gradient problem

- indigo_platesolver:
	- fix property state

- indigo_dslr_raw:
	- many fixes

- indigo_ccd_driver:
	- better handling of %T name placeholder
	- fix %nI placeholder

- many fixes

## Driver Fixes:

- indigo_agent_scripting:
	- xmall fixes
	- Sequencer.js - small fixes

- indigo_agent_guider:
	- fallback to PI guiding if no mode is selected
	- fix race when guiding may start before dithering is settled
	- change AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM description
	- do not udate RMSE while dithering
	- fix label of AGENT_GUIDER_STATS_DITHERING_ITEM

- indigo_mount_lx200:
	- add Onstep meridian limits
	- add onstep altitude limits
	- add auto flip update
	- better side of pier handling
	- fix traking rates
	- fix proeprty deletions

- indigo_ccd_touptek & oem:
	- remove usb3 exposure cludge
	- implement streaming mode
	- clean buffer and initiate setup exposure on next exposure if exposure callback is not called

- indigo_ccd_touptek:
	- many type fixes

- indigo_ccd_asi:
	- many small fixes

- indigo_ccd_playerone:
	- many small fixes

- indigo_ccd_ptp:
	- many small fixes

- indigo_ccd_atik:
	- many small fixes

- insigo_ccd_mi:
	- many small fixes


# [2.0-364] - 31 Mar Tue 2026

## Overall:
- indigo_docs:
	- INDIGO_GUIDER_CORRECTION_MODES.md added
	- INDIGO_GUIDER_DETECTION_MODES.md added
	- INDIGO_GUIDER_DITHERING.md added

- indigo_polaralign:
	- polar alignment device class added

## New drivers:
- indigo_aux_svbpowerbox:
	- add support for SV241 Pro
	- create SV241 Pro simulator

- indigo_polaralign_simulator:
	- add automatic polar align simulator

## Driver Fixes:
- indigo_agent_guider:
	- implement Hysteresis guiding
	- implement Linear trend guiding
	- implement Resist switch algorithm for Dec
	- split RA and Dec correction modes
	- better algorithm handling and refactor
	- adjust limits, steps and default settings

- indigo_focuser_asi:
	- updated to SDK v.1.8.1

- indigo_ccd_touptek & OEM:
	- updated to SDK v.59.31026.20260322

- indigo_mount_nexstar:
	- missing ELEVATION item added

# [2.0-362] - 17 Mar Tue 2026

## Overall:
- webgui:
	- focuser related fixes

- indigo_ccd_driver:
	- fix CFA embeding in PixInsight XISF images

## Driver Fixes:
- indigo_agent_scripting:
	- Sequencer.js - fix loop counter

- indigo_agent_imager:
	- prevent disk usage from flooding the log if storage path does not exist

- indigo_aux_wcv4ec:
	- Increase maximum cover position

- indigo_focuser_astroasis:
	- fix external temperature sensor detection

- indigo_ccd_touptek:
	- fix external temperature sensor detection

- indigo_focuser_asi:
	- fix external temperature sensor detection

- indigo_focuser_dsd:
	- fix external temperature sensor detection

- indigo_focuser_lunatico:
	- fix external temperature sensor detection

- indigo_focuser_moonlite:
	- fix external temperature sensor detection

- indigo_focuser_mypro2:
	- fix external temperature sensor detection

- indigo_focuser_qhy:
	- fix external temperature sensor detection
	- fix uninitialized varible

- indigo_ccd_rpi:
	- added udev rules


# [2.0-360] - 12 Mar Wed 2026
## Overall:
- indigo_client:
	- fix duplicate connetsion handling

- indigo_bus:
	- incomplete switch update handling fixed

- indigo_ser_close():
	- fix resource leak on failure

## Driver Fixes:
- indigo_agent_mount:
	- HA/time limit handling fixed

- indigo_agent_imager:
	- set FITS headers before exposure, not before batch

- indigo_agent_scripting:
	- Sequencer.js: HA limit check is disabled during meridian flip

- indigo_wheel_asi:
	- made property handling async
	- change filter and callibrate made non-reentrant
	- calibration is depricated when filter is changing

- indigo_focuser_asi:
	- made property handling async

- indigo_mount_nexstar:
	- fix version comparison

- indigo_ccd_mi:
	- Updated MI SDK to 0.12.1/0.11.1


# [2.0-358] - 10 Feb Tue 2026

## Driver Fixes:
- indigo_agent_imager:
	- fix deadlock, in some rare cases

- indigo_agent_scripting:
	- indigo_log() mapping fixed

- infigo_ccd_ptp:
	- fix Canon RAM leaking

- indigo_ccd_asi:
	- fix abort streaming

- indigo_mount_asi:
	- add max slew speed support


# [2.0-356] - 03 Feb Tue 2026
## Overall:
- indigo_raw_utils:
	- indigo_find_stars_precise(): better, faster, more sensitive and more resilient star detection
	- indigo_selection_psf(): make output params optional - will not calculate the ones we do not need
	- add indigo_find_stars_precise_threshold() and fine-tune threshold for guiding and focusing

- indigo_prop_tool:
	- add '-w' to avoid waiting where not needed
	- 'get -e' shows range for number properties
	- enumerate requested property only ehere possible

- indigo_client:
	- global variable indigo_autoenumerate added to control enumerate all properties on client connect
	- protocol version used as default if it is not negotiated yet

- indigo_ccd_driver:
	- Fix placeholder for temperature and update index

## Driver Fixes:
- Many drivers:
	- fix single property enumeration

- indigo_agent_mount:
	- TIME_TO_TRANSIT limits fixed

- indigo_agent_scripting:
	- Sequencer.js: wait_until() fixed

- indigo_agent_imager:
	- avoid AGENT_IMAGER_DOWNLOAD_FILES updates while streaming

- indigo_agent_alpaca:
	- fix ISwitch Id parsing
	- fix content length (ASCOM seem to have fixed their bug)

- indigo_wheel_playerone:
	- add reset
	- make goto async
	- ignore set filter if another one is in prgress

- indigo_focuser_asi:
	- blutooth support (MacOS only)
	- beter goto handling if another one is in prgress
	- fix limits
	- fix abort property state trasition

- indigo_ccd_asi:
	- updated to SDK v.1.41

- infigo_ccd_playerone:
	- updated to SDK v.3.10.0

- indigo_ccd_touptek & oem:
	- updateed to SDK v.59.30594.20260120

- indigo_focuser_primaluce:
	- SestoSenso 3 support added

- indigo_rotator_asi:
	- fix abort proeprty state transition

- indigo_mount_asi:
	- fix reset alignment model


# [2.0-354] - 20 Dec Sat 2025
## Overall:

## New Drivers:
- indigo_ccd_baccam:
	- Baccam (Touptek OEM) camera driver added

- indigo_ccd_meade:
	- Meade (Touptek OEM) camera driver added


## Driver Fixes:
- indigo_agent_imager:
	- add AGENT_IMAGER_DISK_USAGE

- indigo_ccd_touptek & OEM:
	- updated SDK v.59.30239.20251209

- indigo_ccd_ptp:
	- support Canon EOS R1 and R5 Mark II
	- fixed an issue where shooting in RAM mode on older Canon cameras would not complete


# [2.0-352] - 12 Dec Fri 2025
## Overall:
- indigo_ccd_driver:
	- added new more robust placeholder for frame numbering %nI
	- more permissive filename sanitization

- indigo_docs:
	- CCD_DRIVER_SAVED_IMAGES.md: document %nI placeholder

# [2.0-350] - 27 Nov Thu 2025
## Driver Fixes:
- indigo_wheel_playerone:
	- Updated to SDK v1.2.3

- indigo_wheel_asi:
	- Updated to SDK v.1.8.4

- indigo_focuser_asi:
	- Updated to SDK v.1.7.7

- indigo_rotator_asi:
	- Updated to SDK v.1.5.9

# [2.0-348] - 21 Nov Fri 2025
## Overall:
- indigo_timer:
	- use CLOCK_MONOTONIC for Linux

- agents:
	- INFO is mapped to [device]_DEVICE_INFO instead of [device]_INFO to avoid conflict with CCD_INFO in agents

## Driver Fixes:
- indigo_agent_mount:
	- fix mount abort park and home

- indigo_agent_imager:
	- fix focuser abort

- indigo_mount_lx200:
	- add side of pier for losmandy Grmini

- indigo_nexstar_aux:
	- fix buffer overflow

- indigo_ccd_ptp:
	- Add support for Sony Alpha A7RIV and ZV-E10

- indigo_mount_synscan:
	- select call uses correct file descriptor count

- indigo_ccd_asi:
	- typo fix
	- SDK updated to v.1.40

- indigo_ccd_atik:
	- SDK updated to 2025.06.30.2074, for macOS/Intel remains 2024.11.26.2038, driver is now multiarch on macOS

# [2.0-346] - 21 Oct Tue 2025
## Overall:
- indigo_ccd_driver:
	- fixed bad no stretching inmage
	- add linked stretching
	- fix binning (%B) placeholder in filenames

- indigo_timer:
	- add null check for DEVICE_CONTEXT in timer logic

- indigo_io: better connection handling

- indigo_stretch: fix indigo_debayer 8-bit scaling

## Driver Fixes:
- indigo_ccd_playerone:
	- add workaround for WB remapming issue introdiced in sdk 3.9.0 (fixed in 3.9.1 but I: prefer to keepp it)
	- update SDK to v. 3.9.1

- indigo_aux_upb3:
	- use correct outlet names for USB ports 7 and 8
	- support new response for power outlet state

- indigo_focuser_mypro2:
	- fix focuser position overflow and remove sleep before reading the response

- indigo_wheel_playerone:
	- fix mutex unlock before updating wheel slot property

- indigo_mount_lx200:
	- AstroPhysics reply to :SC# handling fixed


# [2.0-344] - 21 Sep Sun 2025
## Overall:
- indigo_ccd_driver:
	- fixed unstretched preview
	- add linkd preview stretching

## Driver Fixes:
- indigo_ccd_playerone:
	- SDK 3.9.0 is severely broken - reverted to 3.8.1

# [2.0-342] - 14 Sep Sun 2025
## Overall:
- indigo_align: implement nutation, some refactoring
- HIDAPI upgraded to 0.16

## Driver Fixes:
- indigo_agent_mount:
	- fix lx200 server shutdown

- indigo_ccd_asi:
	- update SDK to v.1.39
	- reset frame to sensor width and height fixed

- indigo_ccd_apogee:
	- fix potential reset to full frame issue

- indigo_ccd_fli:
	- fix potential reset to full frame issue

- indigo_ccd_svb:
	- fix potential reset to full frame issue

- indigo_ccd_playerone:
	- fix potential reset to full frame issue
	- update SDK to v. 3.9.0

- indigo_ccd_sbig:
	- skip shutter delay for secondary CCD if primary CCD exposure is in progress
	- fix reset to full frame issue

- indigo_mount_ioptron:
	- PEC support added to protocol 3.0+ mounts
	- meridian handling support added to 3.0+ mounts

- indigo_ccd_touptek & OEM:
	- update Touptek & oem lib, version: 59.29465.20250907


# [2.0-340] - 17 Aug Sat 2025

## New Drivers:
- indigo_ccd_rpi:
	- Add Raspberry Pi camera driver (this is optional driver and still not shipped with the deb but it is available as a sourse)

## Driver Fixes:
- indigo_agent_imager:
	- AGENT_IMAGER_DOWNLOAD_IMAGE state transition fixed

- indigo_aux_flatmaster:
	- adjust ON/OFF and intensity handling as suggested by Pegasus Astro to mitigate a firmware regression

- indigo_ccd_playerone:
	- add support for sensor readout modes
	- add support for long exposures up to 7200s
	- better messages regarding safe readout and long exposure support

- indigo_ccd_touptek & OEMs:
	- fix HDR support

- indigo_ccd_sbig:
	- fix deadlock in the guider
	- dual CCD operation

# [2.0-338] - 20 Jul Sun 2025
## Overall:

## Driver Fixes:
- indigo_agent_mount:
	- AGENT_MOUNT_DISPLAY_COORDINATES is IDLE if mount is not selected or not tracking otherwise it copies MOUNT_EQUATORIAL_COORDINATES state
	- HA limit handling fixed

- indigo_agent_scripting:
	- Sequencer.js: Sequencer.FLIPPER_STATE property added
	- Sequencer.js: fix break_at_ha() to handle meridian crossing correctly
	- Sequencer.js: break_at, break_at_ha, recovery_point and resume_point state changed

- indigo_mount_lx200:
	- Fix client WiFi connection for Pegasus NYX mounts with newer firmware
	- WiFi reset on NYX handled correctly

- indigo_ccd_touptek & OEMs:
	- update SDK v.59.28926.20250709


# [2.0-336] - 30 Jun Mon 2025
## Overall:
- indigo_timer.c:
	- remove indigo_set_timer_at()
	- remove indigo_set_timer_at_utc()
	- remove indigo_utc_diff()
	- remove indigo_local_time_diff()

## Driver Fixes:
- indigo_mount_agent:
	- park snooping fixed

- indigo_agent_scripting:
	- remove item count limitation
	- Sequencer.js: set_frame() and reset_frame() added
	- Sequencer.js: break_at() and resume_point() added
	- Sequencer.js: outer loops left in Alert state on failure recovery
	- Sequencer.js: wait(), wait_until() and break_at() refactored
	- Sequencer.js: warnings added
	- Sequencer.js: break_at_ha() added
	- Sequencer.js: fix race in stop_guiding()
	- Sequencer.js: out of sequence meridian flip feature restored (regression fixed)
	- Sequencer.js: waiting 3 frames to settle down guiding after meridian flip
	- Sequencer.js: 'resume guiding' condition detection fixed

- indigo_agent_guider:
	- change default to CONTINUE_ON_GUIDING_ERROR

- indigo_focuser_mypro2:
	- warnings silenced

- indigo_ccd_altair:
	- SDK version 59.28650.20250608

- indigo_ccd_asi:
	- SDK version 1.38

# [2.0-334] - 25 May Sun 2025
## Overall:
- indigo_platesolver: add ACCURACY_WARNING item to AGENT_PLATESOLVER_PA_STATE to indicate if PA process restart is required

# [2.0-332] - 22 May Thu 2025
## Overall:
- indigo_ccd_driver: focuser position in saved file name fixed
- Rename DELTA_UTC_UT1 to DELTA_UT1_UTC
- update DELTA_UT1_UTC constant as for 2025-05-22
- indigo_platesolver: Polar Alignment works with +/-10degrees error but issues a warning if the intial error is too large

## Driver Fixes:
- indigo_agent_imager:
	- clarify the message "No CCD is selected"

- indigo_guider_imager:
	- clarify the message "No CCD is selected"

- indigo_agent_scripting:
	- Sequencer.js: avoid a race condition with reseting the star selection process in imager and guider agents

- indigo_ccd_ptp:
	- support Nikon Z5II

- indigo_ccd_atik:
	- fix driver info and unload

- indigo_ccd_svb:
	- SDK updated to 1.13.4

- indigo_ccd_mi:
	- add support for C1+/C2-46000 cameras

- indigo_focuser_qhy:
	- fix relative move issue

- indigo_rotator_falcon:
	- add relative move
	- fix initial position
	- clear INFO_DEVICE_MODEL_ITEM, INFO_DEVICE_FW_REVISION_ITEM on disconnect
	- more often checking if it reached the target

- indigo_focuser_mypro2:
	- fix occasional connection failure
	- fix settle timeout
	- fix relative move
	- implement hardware backlash support
	- Gemini focuser: show only supported step sizes


# [2.0-330] - 01 May Thu 2025
## Overall:
- update DELTA_UTC_UT1 constant and add script to update it

## Driver Fixes:
- indigo_agent_scripting:
	- Sequencer.js: enable/disable tracking
	- Sequencer.js: set_verbose fixed in sequencer
	- Sequencer.js: enable_tracking fixed in sequencer
	- Sequencer.js: Error message fixed for non-existent label in set_switch
	- Sequencer.js: allow missing non mandatory proeperty setting
	- Sequencer.js: SEQUENCE_STATE.EXPOSURE changes with every AGENT_IMAGER_STATS in sequencer
	- Sequencer.js: enable/disable filter offsets

- indigo_agent_imager:
	- implement filter offsets

- indigo_agent_mount:
	- add better rules for slaving dome to mount to avoid excessive dome motion

- indigo_mount_synscan:
	- resume tracking if it was on when slew is aborted

# [2.0-328] - 18 Apr Fri 2025
## Overall:
- changed minimum requirement for debian bullseye
- platesolver error handling fixed
- AGENT_ABORT_PROCESS added to platesolvers, AGENT_PLATESOLVER_ABORT marked obsolete
- Default absolute and relative position limits changed to 999999 for focusers

## Driver Fixes:
- indigo_agent_scripting:
	- Sequencer.js: refactored
	- Sequencer.js: add utc because both time stamp and date/time are UTC
	- Sequencer.js: select devices by label not by item otherwise 'No camera', 'No focuser' etc, can not be selected
	- Sequencer.js: select_xxx(device) finctions accept both item labels and items
	- Sequencer.js: continue_on_failure() and abort_on_failure() added
	- Sequencer.js: recovery point suport added
	- Sequencer.js: SEQUENCE_STEP_STATE property added
	- Sequencer.js: optionally resets content state before iteration
	- Sequencer.js: handles start_guiding() state correctly
	- Sequencer.js: delete/define race fixed in sequencer
	- Sequencer.js: Symbolic constants for devices added in sequencer
	- Sequencer.js: enable/disable warnings added to sequencer

- indigo_agent_guider:
	- fix randomized spiral division by zero if amount is 0

- indigo_rotator_asi:
	- add Apple/arm64 support
	- fixes and cleanup

- indigo_wheel_asi:
	- code cleanup

- indigo_focuser_asi:
	- code cleanup

- indigo_focuser_asi:
	- code cleanup

- indigo_ccd_ptp:
	- add Nikon Z fc

- indigo_ccd_playerone:
	- updated SDK v.3.8.1


# [2.0-326] - 02 Apr Wed 2025
## Overall:
- indigo_raw_utis: indigo_equalize_bayer_channels() for subframe fixed
- indigo_timer: indigo_set_timer_at() and indigo_set_timer_at_utc()
- Procol version handling fixed

## Driver Fixes:
- indigo_ccd_simulator:
	- RA guide pulse sign changes depending on the pier side

- indigo_agent_scripting:
	- Sequencer.js: loop end condition fixed
	- Sequencer.js: AGENT_PAUSE_PROCESS added
	- Sequencer.js: add tolerance to wait for value and use it in CCD temperature
	- Sequencer.js: better abort handling
	- Sequencer.js: set_fits_header/remove_fits_header added
	- Sequencer.js: fixed property states during enumeration
	- Sequencer.js: wait_until() added

- indigo_ccd_asi:
	- fix gain and offset seting at load config
	- cleanup

- indigo_ccd_qhy2:
	- update SDK v.2025.03.25

- indigo_ccd_touptek & OEM:
	- update SDK v.57.28165.20250401

# [2.0-324] - 20 Mar Thu 2025
## New Drivers:
- indigo_rotator_asi:
	- ZWO Camera Angle Adjsuter driver

## Driver Fixes:
- indigo_agent_imager:
	- pause at meridian disabled if there is no mount selected

# [2.0-322] - 17 Mar Mon 2025
## Overall:
- code cleanup
- truncated long text items fixed
- SER format encoding cleanup
- SER format frame size fixed
- indigo_time_to_transit() - change signatire and fixed to hadle both meridian crossings

## Driver Fixes:
- indigo_agent_mount:
	- added FLIP_REQUIRED item to display coordinates property
	- better meridian flip state handling

- indigo_agent_imager:
	- typo fix
	- remove wrong condition to pause at meridian

- indigo_mount_simulator:
	- fix start/stop tracking
	- tracking is resumed after slew

- indigo_ccd_simulator:
	- guider simulator rotates image by 180 degrees for east and west side of pier

- indigo_mount_ioptron:
	- HAE mount detection added

- indigo_wheel_playerone:
	- update SDK v.1.2.2


# [2.0-320] - 28 Feb Fri 2025
## Overall:
	- fix inproper long text handling on some places

## Driver Fixes:
- indigo_agent_config:
	- random crash fixed

- indigo_ccd_playerone:
	- updated SDK v.3.8.0

- indigo_agent_scripting:
	- Sequencer.js: add set_focuser_position();
	- Sequencer.js: add set_rotator_angle();
	- Sequencer.js: fix select_rotator();

# [2.0-318] - 22 Feb Sat 2025
## Overall:
- indigo_bus:
	- fixed regression related to blob upload
	- fix leaking uploaded blobs

## Driver Fixes:
- indigo_mount_synscan:
	- fix axis state at park

- indigo_mount_lx200:
	- driver checks geo coordinates and updates them if changed from external source like GPS Web inerface or HC

# [2.0-316] - 21 Feb Fri 2025

- indigo_mount_synscan:
	- Revert custom RA and Dec tracking - users repored multiple crashes and erratic guiding

- indigo_mount_lx200:
	- OnStep handshake fixed - often first command after powerup fails.

- indigo_ccd_svb2:
	- driver included in the distribution

# [2.0-314] - 18 Feb Tue 2025
## Overall:
- indigo_ccd_driver:
	- fix Jpeg quality step

- race fixed in cancel timer

- fix memory leak related to large text properties

## New Drivers:

- indigo_ccd_svb2:
	- SVBONY OEM Camera driver produced by Touptek

## Driver Fixes:
- indigo_agent_scripting:
	- do not add new scripts to execute on load by default

	- Sequencer.js:
		- make select_image_format(), select_frame_type(), select_camera_mode() and select_filter() accept both label and item name and remove _by_label() versions

		- make select_program(), select_aperture(), select_shutter() and select_iso() accept both label and item name and remove _by_label() versions

		- fix loop counting

- indigo_ccd_toupcam & oem:
	- SDK updated to version 57.27650.20250209

- indigo_mount_lx200:
	- do not mix home and park commands - it confuses some firmwares
	- Implement OnStep switch and analog AUX outputs
	- JTW GTR Manticore (OnStep) mount uses 230400 bps

- indigo_ccd_qhy2:
	- SDK updated to version 24.12.26

- indigo_ccd_ptp:
	- handle insufficient USB permissions gracefully

# [2.0-312] - 03 Feb Mon 2025
## Overall:
- indigo_property_copy_values() for BLOBs fixed

- fix several potential leaks and memry management errors

- indigo_raw_utils: fix division by zero

- code cleanup and silence many warnings

- DSO catalogue cleanup

- if-match-define pattern replaced with INDIGO_DEFINE_MATCHING_PROPERTY()

- indigo_ccd_driver:
	- added CCD_LOCAL_MODE.OBJECT
	- added object name placeholder (%o) to the filename pattern

- indigo_docs: update CCD_DRIVER_SAVED_IMAGES.md

## Driver fixes:
- agent_imager:
	- AGENT_IMAGER_CAPTURE property added to prevent deadlock with platesolvers

- indigo_agent_scripting:
	- Sequencer.js: add select_frame_type_by_label()
	- Sequencer.js: add select_camera_mode_by_label()
	- Sequencer.js: add select_image_format_by_label()
	- Sequencer.js: add select_filter_by_label()
	- Sequencer.js: add select_iso_by_label()
	- Sequencer.js: add select_aperture_by_label()
	- Sequencer.js: add select_shutter_by_label()
	- Sequencer.js: add select_program_by_label()
	- Sequencer.js: failure() fixed to send the provided message
	- Sequencer.js: make name_template optional for capture_batch() and capture_stream()
	- Sequencer.js: add set_file_template()
	-  equencer.js: add set_object_name()
	- Sequencer.js: fix current/total exposure time calculation
	- Sequencer.js: SEQUENCE_RESET resets SEQUENCE_STATE state to Ok
	- Sequencer.js: obsolete start_guiding_exposure() - added optional exposure paramter to start_guiding()
	- Sequencer.js: obsolete calibrate_guiding_exposure() - added optional exposure paramter to calibrate_guiding()
	- Sequencer.js: proeprty label changes

- indigo_agent_astrometry & indigo_agent_astap:
	- add AGENT_PLATESOLVER_MOUNT_SETTLE_TIME property
	- mirrored image BLOB added
	- Guider agent can be image source again (fixed regression)
	- related agents handling cleanup

- indigo_ccd_touptek & OEM:
	- verify if pixel format retrieval was successful

- indigo_ccd_asi:
	- typo fixed

- indigo_mount_lx200:
	- use correct port 9999 for onstep tcp connection
	- typo fixed

- indigo_focuser_moonlite:
	- typo fixed

- indigo_guider_cgusbst4:
	- typo fixed

- indigo_mount_asi:
	- code cleanup
	- typo fixed

- indigo_mount_ioptron:
	- typo fixed

- indigo_focuser_astroasis:
	- typo fixed

- indigo_rotator_asi:
	- typo fixed

- indigo_wheel_astroasis:
	- typo fixed

- indigo_aux_asiair:
	- typo fixed

- indigo_mount_synscan:
	- Implement custom RA and Dec tracking
	- code cleanup

# [2.0-310] - 07 Jan Tue 2025
## Overall:
- indigo_ccd driver: setting CCD_LOCAL_MODE with non-existent or non-writable folder raises alert

## Driver fixes:
- indigo_agent_scripting:
	- Sequencer.js: optional name added to Sequence constructor, to let the user know which sequence is running
	- progress in steps added
	- total sequence exposure time added to SEQUENCE_STATE
	- ignore alert handling fixed

- indigo_agent_imager:
	- frame capture on remote servers fixed

- indigo_agent_guider:
	- frame capture on remote servers fixed

- indigo_agent_astrometry:
	- frame capture on remote servers fixed
	- better handling of the imager agent process state

- indigo_agent_astap:
	- frame capture on remote servers fixed
	- better handling of the imager agent process state

- indigo_ccd_svb:
	- update SDK v.1.13.2

# [2.0-308] - 02 Jan Thu 2025
## Overall:

## Driver fixes:
- indigo_agent_scripting:
	- Sequencer.js: clear_focuser_selection(), calibrate_guiding_exposure(exposure), start_guiding_exposure(exposure) and clear_guider_selection() functions added

- indigo_agent_guider:
	- make possible to wait for all stars to reapear before resume guiding via RESET_ON_GUIDING_ERROR_WAIT_ALL_STARS

- indigo_agent_imager:
	- macro photography mode added to process features (focus bracketing during batch capture)

- indigo_ccd_playerone:
	- update README.md with iOptrin camera support

- indigo_ccd_simulator:
	- MAGNITUDE_LIMIT added to GUIDER_SETTINGS

- indigo_ccd_altair:
	- sdk updated v.57.27348.20241224

- indigo_ccd_bresser:
	- sdk updated v.57.27250.20241216

- indigo_ccd_mallin:
	- sdk updated v.57.27348.20241224

- indigo_ccd_ogma:
	- sdk updated v.57.27348.20241224

- indigo_ccd_rising:
	- sdk updated v.57.27348.20241224

- indigo_ccd_omegonpro:
	- sdk updated v.57.27348.20241224

- indigo_ccd_ssg:
	- sdk updated v.57.27348.20241224

- indigo_ccd_touptek:
	- sdk updated v.57.27348.20241224

- indigo_wheel_asi:
	- add macOS arm64 SDK

# [2.0-306] - 14 Dec Sat 2024

## Overall:
- indigo_client:
	- show driver name when initialization fails

- indigo_server:
	- add OS and arch to the welcome message

## Driver fixes:
- indigo_agent_imager:
	- selection cleared during pause on transit
	- clear include and exclude regions when CCD_FRAME changes

- indigo_agent_guider:
	- clear include and exclude regions when CCD_FRAME changes

- indigo_agent_mount:
	- AGENT_COORDINATES_PROPAGATE_THESHOLD label changet to a more descriptive one

- indigo_agent_alpaca:
	- support for bayered images added

- indigo_ccd_playerone:
	- updated SDK to v.3.7.1

- indigo_ccd_asi:
	- updated SDK to 1.37
	- add macOS on arm64 support

- indigo_fcuser_asi:
	- add macOS on arm64 support

- indigo_ccd_ptp:
	- fix crash with Fuji camera in a specific configurtion
	- DSLR_DELETE_IMAGE_OFF ignored for Fuji X-T1

- indigo_ccd_simulator:
	- CCD_FRAME added


# [2.0-304] - 5 Dec Thu 2024

## Overall:
- indigo_docs:
	- update IMAGING_AF_TUNING.md

## Driver fixes:
- indigo_focuser_fc3:
	- fix device identification

- indigo_ccd_atik:
	- read temperature flag handling fixed

- indigo_ccd_atik2:
	- pre-exposure handling fixed

- indigo_ccd_ptp:
	- item labels changed
	- Canon - 2s delay used only if some kind of mirror lockup is supported

# [2.0-302] - 2 Dec Mon 2024

## Overall:
- indigo_ccd_driver:
	- %R for resolution and %B for binning support added to image file name templates
	- indigo_ccd_driver: add JD to the fits header

- "Conflicting driver XXX is already loaded" lossage moved to INDIGO_ERROR

## New Drivers:
- indigo_cdd_atik2
	- Legacy Atik driver - CCD/USB2.0 and macOS only (to handle missing Apple Silicon support in Atik SDK)

## Driver fixes:
- indigo_agent_guider:
	- label text unification
	- remove selection resizing according to binning as it causes problems
	- binning change resets selection, include and exclude regions
	- reset the selection if the selection contains no stars at start
	- fix regression in calibration introduced in 2.0-300
	- fix unhandled case when no stars are detected
	- better quality estimator for DONUTS guiding (more tests needed)

- indigo_agent_imager:
	- clear star selection on binning change
	- remove selection resizing according to binning as it causes problems
	- binning change resets selection, include and exclude regions

- indigo_agent_mount:
	- typo fix

- indigo_agent_scripting:
	- ducktape engine upgraded to version 2.7

- indigo_ccd_touptek & OEM:
	- fix CCD_FRAME_BITS_PER_PIXEL

- indigo_ccd_atik:
	- SDK updated to 2024.11.26.2038

# [2.0-300] - 16 Nov Sat 2024

## Driver fixes:
- indigo_agent_imager:
	- optional include/exclude regions added to selection property

- indigo_agent_guider:
	- optional include/exclude regions added to selection property
	- better error handling for DONUTS guiding
	- fix SNR calculation for DONUTS guiding

- indigo_ccd_ptp:
	- fix retry sequence for FUJIFILM X-Pro3

# [2.0-298] - 07 Nov Thu 2024

## Overall:
- ccd_driver:
	- TIFF generation fixed

## Driver fixes:
- indigo_agent_imager:
	- experimental bahtinov focusing added
	- estimator property items labels changed
	- focus routines refactoring
	- add "Error:" and "Warning:" prefixes to some messages to show them color coded in clients
	- do not show warning if stars are less than requested if U-Curve is not used
	- focuser movement can be controlled by joystick buttons
	- remove the flat bottom of gaus_blur() - better for iterative focusing simulation but U-Curve simulation deteriorated a bit.
	- single frame preview process added
	- separation of AGENT_IMAGER_FOCUS_INITIAL_ITEM to AGENT_IMAGER_FOCUS_ITERATVE_INITIAL_ITEM and
	  AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM and synchronization from AGENT_IMAGER_FOCUS_FINAL_ITEM to
	  AGENT_IMAGER_FOCUS_ITERATVE_FINAL_ITEM. New clients should prefer AGENT_IMAGER_FOCUS_UCURVE_STEP_ITEM,
	  AGENT_IMAGER_FOCUS_ITERATVE_INITIAL_ITEM and AGENT_IMAGER_FOCUS_ITERATVE_FINAL_ITEM if present over
	  AGENT_IMAGER_FOCUS_INITIAL_ITEM and AGENT_IMAGER_FOCUS_FINAL_ITEM retained for backward compatibility only.
	- final estimator evaluated in iterative focusing to guess process result
	- avoid estimator change while process is running
	- AGENT_IMAGER_STATS_FOCUS_POSITION added to AGENT_IMAGER_STATS
	- focus estimator change resets stats
	- fix U-Curve midpoint detection

- indigo_agent_mount
	- meridian flip fixed

- indigo_agent_guider:
	- single frame preview process added
	- subframing disabled for multistar

- indigo_ccd_simulator
	- CCD Bahtinov Mask Simulator device added
	- bad free() fixed
	- remove some useless debug messages

- indigo_ccd_qhy2
	- updated SDK V2024.10.30
	- native ARM support added to macOS build

- indigo_ccd_svb
	- updated SDK v1.12.8

indigo_wheel_playerone:
	- update SDK v.1.2.1

- indigo_mount_synscan
	- equatorial coordinates state transition fixed

- indigo_ccd_ptp
	- Fuji control priority bug fixed

- indigo_focuser_astroasis
	- SDK updated to v.2.0.2
	- fix enumeration
	- follow the convention to use #XX as device suffix not (XX)
	- add factory reset

## New Drivers:
- indigo_wheel_astroasis
	- Astroasis wheel driver

# [2.0-296] - 26 Oct Sat 2024 [This is a huge release]
## Overall:
- INDIGO Licence is simplified and made it GPL compatible

- indigo_raw_utils:
	- add indigo_find_stars_precise_filtered()
	- fix wrong threshold for HFD calculation

- indigo_docs:
	- update DRIVER_DEVELOPMENT_BASICS.md
	- update INDIGO_SERVER_AND_DRIVERS_GUIDE.md to reflect the new serial port autoselection mechanism
	- CLIENT_DEVELOPMENT_BASICS.md - explain how to handle property change asynchronously
	- clarify some points in POLAR_ALIGNMENT.md

- ccd_driver:
	- more format specifiers added to image name (like %G for gain etc)

- multi instance support fixed for non-hotplug drivers

- filter_agents:
	- main groups of selected devices are mapped to the agent namespace

- Forced consistent usage of SIMULATION property

- double to hexagesimal conversion corner case fixed

- BAYERPAT for X-Trans masks fixed

- indigo_usbserial_utils:
	- add indigo_enumerate_usb_serial_devices()
	- usbserial devices are labeled with device name for better identification
	- auto:// prefix added to let INDIGO select the best serial port for the device

- mount drivers:
	- EPOCH handling unified

- proeprty snooping refactored and fixed

- property_removed removed from indigo_filter_context, indigo_filter_cached_property() marked as deprecated

- indigo_bus: crash in logging fixed

- indigo_examples:
	- dynamic_driver_client.c enhanced
	- fix executable_driver_client.c

- indigo_list_usbserial: new utility program to list usbserial devices with VID, PID, Vendor and Product names

## New Drivers:
- indigo_focuser_lacerta:
	- Lacerta focusers driver added

- indigo_ccd_pentax:
	- Pentax camera driver added

## Driver fixes:
- indigo_agent_scripting:
	- Sequencer.js: compensation mode control added

- indigo_agent_guider:
	- reengineered star selection
	- last guiding log is mapped to /guiding URL on tcp server
	- star selection reset when mount is slewed
	- proper handling of camera change
	- add CLEAR_SELECTION process
	- configurable behaviour on lost guiding stars added
	- refactored to use snooping instead of cached properties
	- overall rengineereing and cleanup

- indigo_agent_imager:
	- reengineered star selection
	- better sample collection for U-Curve focusing
	- multistar U-Curve focusing added
	- fix peak and FWHM item population
	- add MAX_STARS_TO_USE item to AGENT_IMAGER_STATS property
	- apply the delay for all types of frames
	- abort batch race fixed
	- proeper handling of camera change
	- focuser temperature added to FITS metadata
	- star selection reset when mount is slewed
	- remove unused BACKLASH_IN and OUT items
	- add CLEAR_SELECTION process
	- autofocus redesign
	- refactored to use snooping instead of cached properties
	- overall reengineering and cleanup

- indigo_agent_mount:
	- limits handling fixed
	- indigo_agent_mount: increase slew timeout to hadle speeds >= 1 deg/s
	- overall reengineering and cleanup

- indigo_agent_alpaca:
	- item name arrays made static

- indigo_ccd_touptek & OEMs:
	- update SDK 57.26598.20240928
	- remove old message

- indigo_ccd_playerone:
	- update SDK v3.7.0

- indigo_ccd_asi:
	- make property handling non blocking

- indigo_mount_nexstar:
	- safer guiding isolation
	- port autoselection added

- agent_auxiliary:
	- related agents switch added

- indigo_ccd_sbig:
	- show message at camera plug to reload the dirver - SDK lists devices only once
	- remove double AO attch log
	- fixed stale devices on change
	- fix device slot alocation
	- remove use of environment variables - AO and wheel can be selected
	- README.md updated

- indigo_ccd_simulator:
	- temperature fluctuation added

- indigo_ccd_andor:
	- add install target to Makefile

- indigo_ccd_ptp:
	- crash on uknown camera fixed
	- filtering of vendor properties fixed

- indigo_mount_rainbow:
	- implement handshake at open to identiify if it is a Rainbow Astro mount

- indigo_focuser_asi:
	- use global indigo_device_enumeration_mutex to avoid driver locks
	- typo fix

- indigo_focuser_astroasis:
	- use global indigo_device_enumeration_mutex to avoid driver locks
	- update SDK
	- SDK messages mapped to indigo debug level

- indigo_guider_asi:
	- use global indigo_device_enumeration_mutex to avoid driver locks

- indigo_guider_gpusb:
	- use global indigo_device_enumeration_mutex to avoid driver locks

- indigo_wheel_asi:
	- use global indigo_device_enumeration_mutex to avoid driver locks

- indigo_wheel_fli:
	- use global indigo_device_enumeration_mutex to avoid driver locks

- indigo_wheel_mi:
	- use global indigo_device_enumeration_mutex to avoid driver locks

- indigo_wheel_playerone:
	- use global indigo_device_enumeration_mutex to avoid driver locks
	- typo fixed

- indigo_gps_nmea:
	- autoselect devices that contain GPS / GNSS in their product strings

- indigo_aux_uch:
	- make port auto selectable

- indigo_mount_asi:
	- make port auto selectable

- indigo_mount_pmc8:
	- typo fixed

- indigo_aux_ppb:
	- make port auto selectable

- indigo_focuser_dmfc:
	- make port auto selectable

- indigo_focuser_primaluce:
	- make port auto selectable

- indigo_focuser_wemacro:
	- make port auto selectable

- indigo_focuser_usbv3:
	- make port auto selectable

- indigo_rotator_falcon:
	- port autoselection added

- indigo_guider_cgusbst4:
	- make port auto selectable

- indigo_mount_lx200:
	- make port auto selectable

## Obsolated drivers:

- indigo_agent_lx200_server
- indigo_agent_alignment
- indigo_ccd_gphoto2
- indigo_ccd_ica
- indigo_guider_eqmac

# [2.0-294] - 11 Aug Sun 2024
## Overall:
- CCD_UPLOAD_MODE_NONE_ITEM added to CCD_UPLOAD_MODE_PROPERTY, hidden by default

## Driver Fixes:
- indigo_ccd_simulator:
	- CCD_UPLOAD_MODE_NONE_ITEM on CCD_UPLOAD_MODE_PROPERTY implemented for DSLR simulator

- indigo_ccd_ptp:
	- CCD_UPLOAD_MODE_NONE_ITEM on CCD_UPLOAD_MODE_PROPERTY implemented for Nikon and Canon (doesn't download the image from the camera at all)

- indigo_ccd_sbig:
	- SDK updated, external SDK not needed for macOS anymore

- indigo_focuser_primaluce:
	- max value for FOCUSER_STEPS fixed

- indigo_mount_ioptron:
	- no_park flag settings fixed

- indigo_mount_starbook:
	- added support for firmware version lower than 2.7

- indigo_ccd_mi:
	- SDK updated to 0.11.1 / 0.10.1

# [2.0-292] - 01 Aug Thu 2024
## Overall:
- indigo_make_psf_map() added to raw utils
- tools/metainfo.sh replaced by indigo_driver_metadata
- pseudo-tty simulators updated to use curses

- indigo_ccd_driver:
	- CCD_EGAIN prroperty added
	- save EGAIN in FITS/TIFF file
	- SWCREATE added to FITS/TIFF headers;

## Driver Fixes:
- indigo_agent_imager:
	- FOCUSPOS FITS keyword added correctly

- indigo_agent_guider:
	- SNR is item populated for all detection algorithms

- indigo_ccd_asi:
	- populate CCD_EGAIN property

- indigo_ccd_mi:
	- fix pixel size rounding
	- populate CCD_EGAIN property

- indigo_ccd_playerone:
	- populate CCD_EGAIN property

- indigo_ccd_atik:
	- SDK updated to v.2024.06.29.1893

- indigo_mount_lx200:
	- TeenAstro support added

- indigo_focuser_astroasis:
	- added support for Intel and Arm MacOS

- indigo_wheel_fli:
	- fix race in the configuration loading

- indigo_aux_ppb:
	- persistent configuration fixed
	- add basic Saddle PowerBox support
	- P# response is included in the error message to help identify new device models

- indigo_aux_upb:
	- P# response is included in the error message to help identify new device models

- ccd_qhy2:
	- SDK updated to v.2024.07.29


# [2.0-290] - 22 Jul Mon 2024
## Overall:
- name and device attributes added to getProperty command in JSON protocol

## Driver Fixes:
- indigo_focuser_primaluce:
	- calibration routine enabled for Esatto2 focusers

- indigo_rotator_falcon:
	- support for v2 added

- indigo_ccd_playerone
	- SDK updated to v3.6.3

- indigo_ccd_touptek & OEMs
	- SDK updated to v56.25996.20240707
	- focuser support added

- indigo_aux_wcv4ec
	- support for firmware 20240618

- indigo_mount_starbook
	- responsiveness issues fixed

- indigo_agent_mount
	- broken LX200 server fixed

- indigo_aux_upb:
	- issues with powerlines persistence fixed

## New drivers:
- indigo_aux_upb3:
	- driver for PegasusAstro UltimatePowebox v3 and newer

- indigo_focuser_fc3:
	- driver for PegasusAstro FocusCube v3 and newer

- indigo_focuser_astroasis
	- driver for Astroasis Oasis focuser

# [2.0-288] - 28 Jun Fri 2024
## Overall:
- indigo_examples: add remote_server_client_mount.c example

## Driver Fixes:
- indigo_agent_imager:
	- fix image format restoration after focus failure in a sequence

- indigo_agent_alpaca:
	- naming convetion fixed

- indigo_gps_nmea:
	- add support for GALILEO, GLONASS, BEIDOU, NAVIC and QZSS
	- automatic or user selectable positioning system

- indigo_mount_ioptron
	- add support for HEM15 mount

## New drivers:
- indigo_ccd_bresser:
	- driver for Bresser (touptek OEM) cameras

- indigo_ocuser_optecfl:
	- Optec FocusLynx focusers driver

# [2.0-286] - 06 Jun Thu 2024
## Driver Fixes:
- indigo_agent_guider:
	- fix AGENT_GUIDER_FLIP_REVERSES_DEC proeprty initialization

- indigo_agent_scripting:
	- Sequencer.js: function precise_goto(exposure, ra, dec) added

- indigo_mount_nexstar:
	- better park but still not perfect
	- libnexstar - fix mount capabilities CAN_GET_SIDE_OF_PIER & CAN_ALIGN for SkyWatcher

- indigo_ccd_playerone:
	- fix streaming abort for exposures < 1s

- indigo_gps_nmea:
	- move message that is not really error from ERROR to DEBUG

# [2.0-284] - 31 May Fri 2024
## Overall:
- indigo_stretch:
	- fix crash with GRBG CFA

- indigo_filter:
	- batch capture with DSLRs fixed

- indigo_ccd_driver:
	- fix crash in mkpath()
	- simpler, non-racursive and more robust implementation of mkpath()

- indigo_tools:
	- add fits_to_raw.c usefull for debugging, it will not be compiled by default as it requires cfitsio

- indigo_libs:
	- add sky bortle class

- insigo_aux_driver:
	- move SKY_BRIGHTNESS and SKY_TEMPERATURE to WEATHER
	- add SKY_BORTLE_CLASS to WEATHER

- indigo_raw_utils:
	- indigo_find_stars_precise() discards stars that are in close proximity and can be included in the same slection
	- better star detection - the oversaturated stars will not affect the detection of the good stars

## Driver Fixes:
- indigo_agent_guider:
	- fix star duplication in selection if there are no enough stars

- indigo_agent_scripting:
	- redundant message removed

- indigo_ccd_touptek & OEM:
	- updated SDK to version 55.25633.20240519

- indigo_ccd_playerone:
	- updated SDK to version 3.6.2

- indigo_ccd_ptp:
	- add missing mandatory CCD_FRAME property

- indigo_ccd_svb:
	- fixed abort streaming

- indigo_aux_cloudwatcher:
	- support fw 5.89
	- add support for sky quality
	- add sky bortle scale estimate
	- C! command optimization
	- use indigo_aux_dewpoint()
	- fix read error with the new dark sensor in dark conditions
	- remove forgotten message
	- add warning regarding the initial reading

- indigo_aux_sqm:
	- add sky bortle scale estimate

- indigo_ccd_asi:
	- updted SDK to version 1.35

- indigo_mount_simulator:
	- DEC for parked mount on southern hemisphere fixed

- indigo_mount_nexstar:
	- fix park for southern hemisphere

- indigo_ccd_mi:
	- updated SDK to version 0.11.0 / 0.10.0
		- sdd new camera PIDs
		- fix macOS exposure issue

# [2.0-282] - 02 May Thu 2024
## Overall:
- indigo_raw_utils:
	- add indigo_is_bayered_image() and use it in agents

- indigo_ccd_driver:
	- move abort exposure code to indigo_ccd_abort_exposure_cleanup()
	- proeprly initialize CCD_ABORT_EXPOSURE

## Driver Fixes:
- indigo_agent_astrometry:
	- FITS conversion bug fixed

- indigo_agent_imager:
	- find precise star positions
	- change AGENT_IMAGER_SELECTION_RADIUS max and default values
	- equalize RGB channels for bayered images - fixes isse with finding stars on the image and measuring HFD and FWHM

- indigo_ccd_touptek & OEM:
	- ABORT_EXPOSURE behaviour fixed

- indigo_ccd_svb:
	- update SDK to v.1.12.6
	- set WB to reasonable values for color cameras as the defaults are not ok
	- ABORT_EXPOSURE behaviour fixed

- indigo_ccd_iidc:
	- ABORT_EXPOSURE behaviour fixed

- indigo_ccd_uvc:
	- ABORT_EXPOSURE behaviour fixed

- indigo_ccd_asi:
	- ABORT_EXPOSURE behaviour fixed

- indigo_ccd_playerone:
	- ABORT_EXPOSURE behaviour fixed

- indigo_ccd_simulator:
	- DSLR simulator now produces FITS and XISF

# [2.0-280] - 12 Apr Fri 2024
## Overall:
- mount_drivers: MOUNT_SIDE_OF_PIER permission fixed
- cltools.sh: build fixed for recent macOS
- initial property enumeration fixed for several drivers
- indigo_client: INDIGO_MAX_DRIVERS increased to 256

## New Drivers:
- indigo_focuser_ioptron:
	- driver for iOptron focuser (untested)

- indigo_focuser_qhy:
	- driver for QHY Q-Focuser added

## Driver Fixes:
- indigo_agent_imager:
	- batch is paused on meridian ONLY if it was started BEFORE reaching meridian
	- more optimal U-Curve AF approach
	- U-Curve focusing is default now
	- better AF logging
	- fixed initial and final steps - can not be 0

- indigo_ccd_simulator:
	- fix crash in gausian blur

- indigo_mount_simulator:
	- SIDE_OF_PIER simulation implemented

- indigo_focuser_asi:
	- temperature focus compensation uses FOCUSER_COMPENSATION.THRESHOLD

- indigo_focuser_dsd:
	- temperature focus compensation uses FOCUSER_COMPENSATION.THRESHOLD

- indigo_focuser_mypro2:
	- temperature focus compensation uses FOCUSER_COMPENSATION.THRESHOLD

- indigo_ccd_touptek & OEMs:
	- sdk updated to 55.25159.20240404
	- fix CCD_MODE_PROPERTY initialization at connect
	- camera LEDs can be turrned on and off (if supported by the hardware) useful for telescopes like RASA

# [2.0-278] - 31 Mar Sun 2024
## Overall:
- build system fixes

- indigo_rotator_driver:
	- add relative move property
	- added callibration proeprty

- indigo_polynomial_fit:
	- added polynomial fit functions

- Sequencer.js:
	- home() operation added
	- added dynamic properties for active loops

- indigo_docs:
	- IMAGING_AF_TUNING.md - updated to describe U-Curve

## Driver Fixes:
- indigo_agent_imager:
	- fix FOCUSER_MODE_PROPERTY, CCD_UPLOAD_MODE_PROPERTY and CCD_IMAGE_FORMAT_PROPERTY restoration in focus process
	- Add U-Curve focus estimator

- indigo_agent_mount:
	- add parallactic angle and derotation rate to AGENT_MOUNT_DISPLAY_COORDINATES
	- add field detotation suppoer for Alt/Az mounts

- ondigo_agent_config:
	- AGENT_CONFIG_LAST_CONFIG_PROPERTY becomes IDLE if saved or loaded configuration changes

- indigo_aux_joystick:
	- BlueTooth connection fixed

- indigo_ccd_asi:
	- SDK updated to v.1.34

- indigo_ccd_ptp:

- indigo_focuser_efa:
	- celestron focuser USB rules added

- indigo_mount_starbook:
	- fix hangup issue of starbook driver

## New Drivers:
- indigo_rotator_wa:
	- driver for Wanderer Astro field rotators

# [2.0-276] - 6 Mar Wed 2024
## Overall:
- filter agents:
	- property caching fixed
	- property size validated on update

- Sequencer.js:
	- bugfixes

- add indigo_copy_property()
- target added to indigo_trace_property() output for number properties

## Driver Fixes:
- indigio_ccd_mi:
	- Fix hotplug handling
	- Update MI library to 0.10.0/0.9.0

- indigo_agent_mount:
	- add airmass to dissplay coordinates and image FITS header

- ccd_ptp:
	- 2683d4a fixed: propert DSLR_SHUTTER_PROPERTY_NAME and DSLR_ISO_PROPERTY_NAME handling on non-EXPEED7 cameras
	- better handling of ignored properties

- indigo_mount_lx200:
	- remap SLEW_RATE_FIND and SLEW_RATE_CENTERING speeds for ASI, OnStep and NYX mounts

- indigo_mount_asi:
	- remap SLEW_RATE_FIND and SLEW_RATE_CENTERING speeds

## New Drivers:
- indigo_wheel_mi: Moravian Instruments filetr wheel driver


# [2.0-274] - 1 Mar Fri 2024
## Overall:
- filter agents:
	- now buffer all driver side properties
	- memory leak fixed
	- remove/update device property fixed

- rpi_ctrl_v2.sh:
	- fixes and support for wifi country code added

- indigo_server:
	- support for WiFi country code added
	- webgui: warn_on_change hint support added
	- properly handle SHUTDOWN and REBOOT properties
	- typo fixed

- indigo_docs:
	- PROTOCOLS.md - fixes
	- PROTOCOLS.md - add "tip" hint and explain better some other hints

## Driver fixes:
- indigo_agent_scripting:
	- select_image_format() added

- indigo_agent_imager:
	- message fix

- indigo_agent_guider:
	- guiding log can be saved on server side

- indigo_ccd_mi:
	- fix cooling support
	- fix bin 3x3 support
	- fix IS_CONNECTED race with temerature and cooler callbacks

- indigo_ccd_touptek & OEM:
	- add workaround for some cameras like G3M678 that can not get exposure
	- add SPEED to X_CCD_ADVANCED property

- indigo_ccd_ogma:
	- sdk updated 55.24647.20240218

- indigo_ccd_ptp:
	- mutexes destroyed on detach
	- first sony capture fixed
	- set host time fixed
	- output data for ptp transaction verified

- indigo_mount_ioptron:
	- fix missing MOUNT_SIDE_OF_PIER proeprty for maouts that support it

- indigo_wheel_qhy:
	- fix premature WHEEL_SLOT proprty ok state

- indigo_wheel_fli:
	- libfli-1.999.1-180223: crash fixes


# [2.0-272] - 11 Feb Sun 2024
## Overall:
- Sequencer.js:
	- readme added
	- narrowed condition for meridian flip
	- device list is copied to flipper before meridian flip is executed

- indigo_find_stars_precise():
	- fix datatype to avoid overflow
	- more robust hotpixel rejection added

- indigo_filter:
	- memory leak fixed

- indigosky tools:
	- better error hadling in rpi_ctrl_v2.sh

## Driver fixes:
- indigo_agent_imager:
	- features settings are saved now
	- obsolete AGENT_IMAGER_DITHERING proeprty removed
	- AGENT_IMAGER_PAUSE_AFTER_TRANSIT_FEATURE added
	- state transitions fixed
	- do not fail batch if no guider_agent is enabled
	- AF and preview processes related fixes

- indigo_agent_guider:
	- dithering behaviour fixed
	- state transitions fixed

- indigo_ccd_touptek & family:
	- updated SDK v.55.24621.20240204
	- filter wheel support added

- indigo_ccd_simulator:
	- guider camera can generate very large images

- indigo_ccd_playerone:
	- updated SDK v.3.6.1

- indigo_mount_starbook:
	- fix crash on warning place

- indigo_ccd_ptp:
	- SONY iterate control (Old API) is not working

- indigo_focuser_primaluce:
	- calibration fixed

- indigo_mount_synscan:
	- fix meridian flip time
	- hyde MOUNT_TARGET_INFO property

- indigo_ccd_qhy2:
	- SDK updated to V2024.01.04 (all arch except x86)
	- updated firmware
	- makefile fixed
	- rules file fixed
	- change driver label

- indigo_ccd_qhy:
	- change driver label


# [2.0-270] - 22 Jan Mon 2024
## Driver fixes:
- indigo_agent_guider:
	- dithering fixes

- indigo_agent_imager:
	- dithering fixes

# [2.0-268] - 20 Jan Fri 2024
## Driver fixes:
- indigo_mount_synscan:
	- sanity check reverted as it introduced another issues

# [2.0-266] - 19 Jan Fri 2024
### Overall:
- JSON driver adapter: buffer overflow fixed
- indigo_docs: fixes in INDIGO_AGENTS.md
- indigo_docs: explain device classes in INDIGO_SERVER_AND_DRIVERS_GUIDE.md
- indigo_docs: PROTOCOLS.md: INDI.pdf URL fixed
- indigo_docs: INDIGO_RAW_IMAGE_FORMAT.md added
- indigo_client: %.4m format fixed to %.3m according to INDI specs
- indigo_ccd_driver: indigo_raw_to_jpeg() fix crash
- indigo_aux_driver: add indigo_aux_dewpoint() utility function
- Script base sequencer added

## New Drivers:
- indigo_aux_wbplus3:
	- Wanderer Astro WandererBox Plus V3 driver added

- indigo_aux_wbpro3:
	- Wanderer Astro WandererBox Pro V3 driver added

- indigo_aux_wcv4ec:
	- Wanderer Astro WandererCover V4-EC driver added

## Driver fixes:
- indigo_agent_guider:
	- dithering moved from imager agent and API changed
	- add dithering strategies: Randomized spiral, random and spiral
	- make drift correction more robust and make it more resilient to looding stars

- indigo_agent_mount:
	- rotator support moved from imager agent
	- AGENT_PROCESS_FEATURES proeprty added

- indigo_agent_imager:
	- rotator support moved to mount agent
	- dithering moved to gider agent
	- multi-agent synchronyzation fixed
	- removed PRE_DITHER and POST_DITHER breakpoints as they do not make sense
	- pause after transit implemented
	- AGENT_PROCESS_FEATURES property added
	- typo fixed

- indigo_ccd_touptek & family:
	- update SDK 55.24390.20240108

- indigo_ccd_asi:
	- update SDK 1.32

- indigo_ccd_mi:
	- updated MI SDK 0.9.0/0.8.0

- indigo_ccd_ptp:
	- add support for Nikon Z8
	- Sony A6400 added
	- typo fixed
	- data/dslr.csv updated

- indigo_ccd_svb:
	- update SDK v.1.12.1

- indigo_aux_upb:
	- PORT/PORTS is now only on master device
	- code cleanup

- indigo_mount_synscan:
	- validate if reply is hexdecimal value

# [2.0-264] - 14 Dec Thu 2023
### Overall:
- rpi_ctrl_v2: fix internet sharing

# [2.0-262] - 13 Dec Wed 2023
### Overall:
- indigo_server: fix wifi setting properties states at boot

# [2.0-260] - 12 Dec Tue 2023
### Overall:
- indigo_server: handle indigosky wifi setting properties
- rpi_ctrl_v2.sh: indigosky management script for debian bookworm added

# [2.0-258] - 05 Dec Tue 2023
## Driver fixes:
- indigo_aux_asiair:
	- code cleanup
	- fix PWM and Power handling
	- preserve output pin states at connect

- indigo_aux_rpio:
	- hide PWM proeprties if PWM is not enabled
	- preserve output pin states at connect

- indigo_ccd_asi:
	- emergeny workaround for asi SDK bug - setting ASI_GPS_* capsabilities render camera unable to take exposure


# [2.0-256] - 29 Nov Wed 2023
### Overall:
- indigo_driver:
	- PORT property on master device is used by secondary devices
	- DEVICE_BAUDRATE change fixed
	- fix indigo_enumerate_serial_ports() on linux

## Driver fixes:
- indigo_agent_alpaca:
	- GEOGRAPHIC_COORDINATES processing fixed

- indigo_mount_nexstar:
	- fixed tracking rate reading at connect
	- support for new version command format
	- impproved Advanced VX support
	- fix device open and close

- indigo_mount_nexstaraux:
	- open fixed

- indigo_ccd_touptek & family:
	- updated to SDK v.54.23945.20231121

- indigo_mount_lx200:
	- add generic mount for Meade Classic LX200
	- OnStep: fix initialization and better error handling


# [2.0-254] - 21 Nov Tue 2023
### Overall:
- stretching: optimisations and bug fixes
- indigo_mount_driver: save MOUNT_HOME_POSITION property
- XBAYROFF/YBAYROFF header is added by the base code according BAYERPAT value
- RAW format can store embedded FITS keywords
- indigo_raw_to_fits: add support for embedded FITS keywords

## Driver fixes:
- indigo_agent_alpaca:
	- JSON syntax fixed
	- Agents are not exported

- indigo_ccd_asi:
	- update SDK v.1.31
	- fix PID buffer size

- indigo_mount_lx200:
	 - OnStep: slew errors are sent as indigo_messages
	 - OnStep: fix tracking state
	 - OnStep: fix home proeprty
	 - Avalon: fixed command to disable meridian flip
	 - change slew speed mapping
	 - proper handling of tracking rate property
	 - use common function for error strings
	 - add keepalive for network connections to prevent disconnect
	 - fix abort motion

- indigo_ccd_ptp:
	- use linusb transport for xcode project

- indigo_mount_asi:
	- better slew spped mapping
	- cosmetic fix

- indigo_ccd_altair:
	- sdk 54.23860.20231112

- indigo_mount_ioptron:
	- baudrate can be set manually
	- protocol validation fixed

- indigo_ccd_simulator:
	- DSLR simulator fixed

# [2.0-252] - 05 Nov Sun 2023
### Overall:
- indigo_ccd_driver: JPEG previews - crash fixed
- indigo_ccd_driver: JPEG previews - fix broken lines at the botom of the frame

## Driver fixes:
- indigo_wheel_sx:
	- USB rules file added

# [2.0-250] - 02 Nov Thu 2023
### Overall:
- indigo_ccd_driver: JPEG previews are debayered
- indigo_ccd_driver: JPEG previews use STF for stretching (also stretch parameter items changed)
- indigo_ccd_driver: add 4 stretch presets - SLIGHT, MODERATE, NORMAL & HARD
- indigo_mount_driver: add MOUNT_TARGET_INFO property to show rise/transit/set times and time to next transit of the object

## Driver fixes:
- indigo_agent_astrometry:
	- astrometry processes are killed more aggressively

- indigo_agent_scripting:
	- item_defs parameter added to indigo_on_define_property call

- indigo_focuser_primaluce:
	- support ESATTO2

- indigo_gps_nmea:
	- typo fixed
	- lost connection handled correctly

- indigo_mount_lx200:
	- OnStep: park state fixed
	- OnStep: times fix
	- OnStep: side of pier support

- indigo_mount_nexstar:
	- error messages fixed

- indigo_ccd_touptek & family:
	- increase exposure wachdog timeout
	- update SDK v.54.23640.20231022

- indigo_ccd_ptp:
	- implement new API for SONY cameras
	- ptp_property_ExposureBiasCompensation is never writable
	- all list values masked to avoid future surprises and case values translated to hex
	- forced a correct behaviour of aperture and shutter during exposure mode change

- indigo_ccd_simulator:
	- BAYERPAT added


# [2.0-248] - 09 Oct Mon 2023
### Overall:
- indigo_ccd_driver: default image directory changed (if not sandboxed) to avoid clutter in the user's home
- insigo_bus: indigo_cancel_timer_sync() crash fixed
- indigo_bus: fix indigo_dtos() rounding error that can result in DD:MM:60
- indigo_bus: indigo_trace_property shows number format

## Driver fixes:
- indigo_agent_astometry / indigo_agent_astap:
	- make AGENT_PLATESOLVER_WCS proeprty states consistent with other processes during precise goto process
	- do not fail solving in case of image failure if no solving is requested
	- abort_process_requested cleared when new process is started

- indigo_agent_imager:
	- Implemented multi-target sequences.
	- sequencer waits for guiding to settle down before starting batch

- indigo_agent_scripting:
	- fixed deadlocks
	- indigo_on_enumerate_properties params fixed
	- mapping fixed
	- AGENT_SCRIPTING_RUN_SCRIPT property added to run ad-hoc scripts without saving them

- indigo_agent_alpaca:
	- fix JSON issues, now it is more compliant to the standard

- indigo_agent_guider:
	- added some debug messages

- indigo_ccd_playerone:
	- update sdk to 3.6.0

- indigo_ccd_ogma:
	- update sdk v.54.23385.20230918


# [2.0-246] - 16 Sep Sat 2023
### Overall:
- indigo_fits: fix redefinition of FITS_HEADER_SIZE
- indigo_sdk: fix crash issue on windows
- forcing INDIGO_RW_PERM to INDIGO_RO_PERM instead of assertion crash (with same legacy INDI backends)
- indigo_raw_utils: fix Invalid free() because of uninitialised value
- indigo_server: fix occasional crash when trying to load nonexisting driver

## Driver fixes:
- indigo_ccd_playerone:
	- update sdk to 3.5.0

- indigo_ccd_mi:
	- Update MI library to 0.8.3/0.7.3

# [2.0-244] - 31 Aug Thu 2023
### Overall:
- indigo_docs: update INDIGO_SERVER_AND_DRIVERS_GUIDE.md
- remote service discovery fixed

## New Drivers:
- indigo_aux_asiair: driver for ZWO ASIAIR Power Ports

## Driver fixes:
- indigo_ccd_ppt:
	- Canon LV crash fixed
	- Canon R7, R10, R6m2, R8, R50 and R100 support added
	- Sony A7S III support added
	- Sony lens focus support added
	- disconnect race fixed

- indigo_mount_lx200:
	- OpenAstroTech dialect support added

- indigo_agent_scripting:
	- enable_blob mapping fixed

- indigo_focuser_asi:
	- EAFMove error fixed

# [2.0-242] - 26 Jul Wed 2023
### Overall:
- indigo_docs: update SCRIPTING_BASICS.md
- indigo_driver: property state fixes

## New Drivers:
- indigo_aux_uch: driver for Pegasus USB Control Hub

## Driver fixes:
- indigo_agent_mount:
	- SIDE_OF_PIER propagation fixed

- indigo_agent_astrometry & indigo_agent_astap:
	- add precise GOTO process
	- added AGENT_PLATESOLVER_SOLVE_IMAGES_PROPERTY to enable and disable solving when imager agent is related
	- move states to indigo_names.h
	- fix indigo_release_property()
	- add AGENT_PLATESOLVER_EXPOSURE_SETTINGS to replce AGENT_PLATESOLVER_PA_SETTINGS_EXPOSURE item in AGENT_PLATESOLVER_PA_SETTINGS

- indigo_agent_guider:
	- fix AGENT_START_PROCESS_PROPERTY and ABORT property rule
	- do not guide close to the pole
	- typo fix

- indigo_aux_upb:
	- fix minor LED issue
	- fix firmware representation
	- power up defaults support added

- indigo_aux_ppb:
	- fix firmware representation
	- power up defaults support added

- indigo_agent_imager:
	- better focus estimation

- indigo_ccd_ptp:
	- fix uint64_t alignment issue on 32 bit ARM systems
	- add NearFar for Sony cameras, implement focusing
	- code cleanup for canon

- indigo_ccd_playerone:
	- upgrade to SDK 3.4.1
	- deadlock on config load fixed

- indigo_ccd_svb:
	- sdk updated to 1.11.4

- indigo_ccd_asi:
	- sdk updated to 1.30

- indigo_ccd_touptek & family:
	- sdk updated to 54.22993.20230723

- indigo_ccd_qhy & indigo_ccd_qhy2:
	- fix CCD_TEMPERATURE step

- indigo_ccd_atik:
	- SDK updated to 2023.07.14

- indigo_focuser_asi:
	- fix focus compensation sign

- indigo_focuser_dsd:
	- fix focus compensation sign

- indigo_focuser_mypro2:
	- fix focus compensation sign

# [2.0-240] - 08 Jun Thu 2023
## Driver fixes:
- indigo_ccd_touptek & family:
	- increase timeout for the exposure watchdog

# [2.0-238] - 07 Jun Wed 2023
### Overall:
	- imager and guider phases made public enums

## Driver fixes:
- insigo_agent_imager:
	- sequence phase item added
	- sequence state fixes
	- add mount coordinates property

- indigo_agent_guider:
	- add mount coordinates property (AGENT_GUIDER_MOUNT_COORDINATES)
	- no need to recalibrate after flip or on Dec change
	- add AGENT_GUIDER_FLIP_REVERSES_DEC property, to reverse or not Dec speed after meridian flip
	- README.md updated

- indigo_agent_mount:
	- AGENT_GUIDER_MOUNT_COORDINATES set to related guider agent

- indigo_agent_alpaca:
	- sensor type fixed for DSLRs
	- fixed_data offset

- indigo_ccd_touptek & family:
	- add exposure watchdog in case the pull callback is not fired, guiding ahould not stop on its own any more

- indigo_ccd_svb:
	- fix target temperature

- indigo_ccd_ptp:
	- ptp_operation_GetDevicePropDesc is executed for known properties only by default
	- typo fixed

# [2.0-236] - 17 May Wed 2023
## Driver fixes:
- indigo_agent_imager:
	- fix item descriptions
	- sequence can have up to 128 batches
	- add BATCH_INDEX to STATS proeprty
	- clear batch index on simple batch as it does not represent any of the batches in the sequence
	- update AGENT_IMAGER_BATCH accordingly during a sequence
	- restore format and upload mode on abort
	- fixed batch counting

-indigo_ccd_playerone:
	- updated SDK to v.3.3.0

- indigo_ccd_ptp:
	- use ICA transport on MacOS
	- fixed some races

- indigo_ccd_svb:
	- updated SDK to v.1.11.3

# [2.0-234] - 02 May Tue 2023
### Overall:
- indigo_ccd_driver:
	- fix FITS files saved on server regression.
	- optimize saving images on server

## Driver Fixes:
- indigo_ccd_asi:
	- updated SDK to v.1.29

# [2.0-232] - 28 Apr Thu 2023
### Overall:
- indigo_mount_driver:
	- add MOUNT_ALIGNMENT_RESET property which reset alignment data

- indigo_ccd_driver:
	- support larger headers for FITS and XIFS images
	- fix "Instrument:Camera:FocalLength" XISF proeprty

## New Drivers:
- indigo_focuser_primaluce:
	- driver for PrimaLuceLab SESTO SENSO 2 and ESATTO focusers, plus ARCO rotators

## Driver Fixes:
- indigo_mount_asi:
	- use more generic symlink as AM3 and AM5 share the same PID (AM3 is supported)
	- add park
	- clear alignment data implemented

- indigo_ccd_ssg:
	- update sdk 53.22412.20230409
	- enable apple silicon build

- indigo_ccd_ptp:
	- remove unsupported Canon EOS M6

- indigo_focuser_prodigy:
	- fix property enumeration

# [2.0-230] - 13 Apr Thu 2023
### Overall
- indigosky:
	- better wifi performance in AP mode

- indigo_bus:
	- add indigo_get_peoperty_hint() and indigo_get_item_hint()
	- documentatrion added for new hints

- indigo_xml:
	- fix property hints propagation to client

- fix logging issues

## Driver Fixes
- indigo_ccd_uvc:
	-usb rules file added

- indigo_agent_astrometry:
	- add hints to some properties

- indigo_agent_guider:
	- enforced rounding for int values

- indigo_ccd_touptek & family:
	- add camera offset
	- update SDK 53.22412.20230409 (except StarShootG)
	- native apple silicon support (except StarShootG)

# [2.0-228] - 14 Mar Tue 2023
### Overall
- logging format changes

- indigo_log_analyzer: tool to analyze indigo bus logs
- indigo_ccd_driver:
	- CCD_EXPOSURE_PROPERTY updated once a second.
	- exposure countdown fixed

## Driver Fixes
- indigo_agent_astrometry:
	- add basic index file integritiy check when downloaded

- indigo_mount_asi:
	- proper error handling os ':Te#' and ':Td#'

- indigo_ccd_svb:
	- SDK updated to v.1.11.1
	- add natve apple silicon support

- indigo_ccd_atik:
	- SDK updated to 2023_03_17

- indigo_ccd_touptek & family:
	- fix bias exposures

- indigo_focuser_asi:
	- SDK updated to v.1.6
	- show SDK version

- indigo_ccd_svb:
	- Updated MI library to 0.8.0/0.7.0
    - Added support for C2-9000 camera

- indigo_wheel_playerone:
	- add intel32 support
	- SDK updated to v.1.2.0

# [2.0-226] - 14 Mar Tue 2023
### Overall
- indigo_client:
	- fix disconnect
	- fix shutdown race
	- shutdown flag added to remote server
	- failed socket closed properly
	- 0 is alowed as a valid socket descriptor
	- service discovery API added for Linux Windows and MacOS
	- a lot better indigo_client library for Windows
	- indigo_client.dll can be built with MSVC and MinGW
	- building on windows better documented

- overall code cleanup
- indigo_docs: explain service discovery routines
- add service_discovery example

- indigo_prop_tool:
	- add discover command
	- can be built on windows with MinGW

## Driver Fixes
- indigo_ccd_touptek & family:
	- fix guider timer issue

- indigo_ccd_svb:
	- updated to sdk v.1.10.2
	- fix image buffer size

- indigo_ccd_playerone:
	- fix ROI buffer size issue
	- update to sdk 3.2.2
	- enable x86 linux build as Player One provided v86 SDK

- indigo_ccd_asi:
	- fix image buffer size

- indigo_mount_asi:
	- implement meridian limits and flip (requires yet unreleased firmware)

# [2.0-224] - 01 Mar Wed 2023
### Overall
- CCD_SET_FITS_HEADER random content issue fixed
- removed misleading log messages
- experimental client side bonjour support added (macOS only first)
- default server callback added to tcp server
- indigo_disconnect_server behaviour fixed
- tcp server: less verbose logging
- Avahi dependency moved from indigo_server to libindigo
- indigo_server_start fixed for linux
- timers: logging fixed

## Driver Fixes
- indigo_ccd_asi:
	- custom suffix changed to string to string
	- logging fixes

- indigo_focuser_asi:
	- add support for custom device name suffix
	- fix crash when unpluging connected device
	- rename custom proeprtyies to follow the driver convention
	- show device name in INFO proeprty
	- logging fixes

- indigo_wheel_asi:
	- hot plug fixes
	- show device name in INFO proeprty
	- add support for custom device name suffix

- indigo_ccd_svb:
	- update SDK to v1.10.1
	- show warning if the camera firmware needs update

- indigo_wheel_playerone:
	- use 'model #suffix' custom device name format
	- code clenup

- indigo_ccd_playerone:
	- update SDK to v.3.2.1
	- remove USB2.0 warning as SDK is fixed
	- use gain/offset ptesets from the SDK
	- use 'name #suffix' custom device name format

- indigo_mount_ioptron:
	- protocol version can be forced manually

- indigo_mount_lx200:
	- Pegasus NYX support added
	- initialization fixed

- indigo_ccd_touptec & familly:
	- add bayer pattern in FITS header
	- binning and subframing rewrite and fix
	- add binning mode support - average, clip or expand to 16bit (for 10, 12 and 14-bit data)
	- add sensor window heater control support
	- remove odd coller conrol from setup_exposure()

# [2.0-222] - 12 Feb Sun 2023
### Overall
- add indigo_device_name_exists() and indigo_make_name_unique()
- add indigo_reschedule_timer_with_callback()

### All drivers:
- use indigo_device_name_exists() and indigo_make_name_unique() to make device names unique - prmanent where devices support it
- for hotplug drivers, the first device of a type will not have a suffix #XXX (unless it has permaned suffix added, only ASI and Player one support it)
- fixed reseting of timer reference while callback is still executed

## New Drivers:
- indigo ccd_ogma:
	- OMGA Camera driver added - toupteck clone

## Driver Fixes:
- indigo_ccd_sx:
	- long exposure fixed - regression

- indigo_ccd_fli:
	- long exposure fixed - regression
	- small fixes

- indigo_ccd_qhy:
	- long exposure fixed - regression

- indigo_ccd_dsi:
	- long exposure fixed - regression

- indigo_ccd_sbig:
	- long exposure fixed - regression

- indigo_ccd_playerone:
	- add permanent user defined camera suffix
	- exposure countdown fixed

- indigo_wheel_playerone:
	- add permanent user defined camera suffix

- indigo_ccd_asi:
	- libasicamera v.1.28
	- add permaned user defined camera suffix


# [2.0-220] - 08 Feb Wed 2023
### Overall
- fixed the timer race that we were chading for months!

# [2.0-218] - 06 Feb Mon 2023
### Overall
- revert timer issue introdiced in Januaryc + another approach to fix the race


# [2.0-216] - 02 Feb Thu 2023
### Overall
- logging cleanup, indigo_log_message_handler signature changed
- INDIGO_BUILD_COMMIT, INDIGO_BUILD_TIME added in log

## New Drivers:
- indigo_ccd_omegonpro:
	- Omegon camera driver based on Touptek

- indigo_ccd_ssg:
	- Orion StarShootG camera driver based on Touptek

- indigo_ccd_rising:
	- RisingCam camera driver based on Touptek
	- also supports Levenhuk and EHD imaging cameras
	- SDK version 53.22004.20230115

- indigo_ccd_mallin:
	- MallinCam camera driver based on Touptek

## Driver Fixes:
- indigo_ccd_touptek & family:
	- fix exposure problem on linux
	- fix camera changed (use part of serial number on mac, when sdk is fixed will be used on linux too)
	- add conversion gain control HCG, LCG and HDR

- indigo_ccd_touptek:
	- SDK version 53.22004.20230115

- indigo_wheel_asi:
	- fix error handling at connect

- indigo_wheel_playerone:
	- issues fixed
	- SDK version 1.1.1

- indigo_ccd_altair:
	- SDK version 53.22004.20230115

- indigo_ccd_playerone:
	 - update SDK to v.3.1.1
	 - many bug fixes (including frame readdout. binnig, ROIs, temperatire reading)
	 - add workaround for a bug in POAGetImageData()
	 - code refacroring
	 - added gain/offset presets property
	 - gain/offset can not be changed while exposure is in progress
	 - add warning for USB2 connection as some cameras do not work on USB2 (SDK issue)

- indigo_ccd_svbony:
	- connect bin_x = bin_y as SvBony camseras have one bin
	- fix frame size when binning
	- gain/offset can not be changed while exposure is in progress

- indigo_ccd_asi:
	- fix frame size when binning
	- gain/offset can not be changed while exposure is in progress


# [2.0-214] - 20 Jan Thu 2023

## Driver Fixes:
- indigo_agent_guider: fixed pixel scale

# [2.0-212] - 19 Jan Thu 2023
- replace usleep() with nanosleep() in indigo_usleep();
- indigo_timer: fixes race in indigo_set_timer();
- indigo_ccd_driver: use balanced approach to countdown timer - fixes potential race
- all agents:
	- selection can not be changed while list is busy - fixes connect race
	- CCD_LENS_FOV created for CCDs only

## Driver Fixes:
- indigo_ccd_ssag:
	- custom vid/pid enabled

# [2.0-210] - 16 Jan Mon 2023
### Overall
- indigo_ccd_driver: Changed API to custom add fits headers to avoid possible races via CCD_SET_FITS_HEADER/CCD_REMOVE_FITS_HEADER.
- indigo_get_utc_offset() and indigo_get_dst_state() added
- all mount drivers: use indigo_get_utc_offset() and indigo_get_dst_state()
- APTDIA and FOCALLEN added to fits headers
- device profile names are configurable

## New Drivers:
- indigo_wheel_indigo:
	- PegasusAstro Indigo filter wheel driver - looking for testers!

- indigo_focuser_prodigy:
	- PegasusAstro Prodigy Microfocuser driver - looking for testers!

- insigo_rotator_falcon:
	- PegasusAstro Falcon rotator driver added - looking for testers!

- indigo_rotator_optec:
	- Optec Pyxis camera field rotator - looking for testers!

## Driver Fixes:
- indigo_agent_astrometry:
	- use same reference RA and Dec for the 3 points in polar alignment
	- fix bug in polar error recalculation leading to offset between 0" and 20"

- indigo_agent_astap:
	- use same reference RA and Dec for the 3 points in polar alignment
	- fix bug in polar error recalculation leading to offset between 0" and 20"

- indigo_agent_guider:
	- forces upload to clinet on frame request

- indigo_ccd_playerone:
	- CCD_INFO_PIXEL_SIZE_ITEM is properly set
	- SDK updated to 3.1.0
	- several fixes

- indigo_ccd_svb:
	- CCD_INFO_PIXEL_SIZE_ITEM is properly set

- indigo_ccd_uvc:
	- CCD_INFO_PIXEL_SIZE_ITEM set to 0 as value is not known

- indigo_ccd_iidc:
	- CCD_INFO_PIXEL_SIZE_ITEM is properly set

- indigo_wheel_asi:
	- add calibration function

- indigo_mount_lx200:
	- StarGO2 support added
	- epoch support removed
	- Gemini mounts forced to accept JNow

# [2.0-208] - 04 Jan Wed 2023
### Overall
- indigo_ccd_driver: more robust exposure countdown timer implementation
- webGUI: mounts without park feature fixed
- debs: add curl dependency in the deb as it is used by astrometry agent
- global lock/unlock fixed
- shared multi_device_mutex added to device context
- all drivers: connect synchronisation fixed
- indigo_lock_master_device()/indigo_unlock_master_device() added
- INDIGO bus stop fixed

## Driver Fixes:
- indigo_agent_config:
	- add AGENT_CONFIG_LAST_CONFIG proeprty
	- replace spaces from config names with undercore
	- synchronisation improved
	- unused drivers unload is optional
	- make AGENT_CONFIG_SETUP items more descriptive
	- describe agent operation
	- AGENT_CONFIG_LOAD property waits in busy state until finished

- indigo_mount_lx200:
	- AM5 autodetection fixed

- indigo_ccd_altair:
	- SDK v.53.21849.20221208
	- fix driver shutdown
	- use better device ids in the device name
	- show cooler power
	- do not use the depricated XXX_Flush() function
	- multi device support fixed
	- hotplug/unplug fixed
	- unify labels of CCD_MODE items to match the template of other drivers

- indigo_ccd_touptek:
	- updated SDK v.53.21849.20221208
	- fix driver shutdown
	- use better device ids in the device name
	- show cooler power
	- do not use the depricated XXX_Flush() function
	- multi-device support fixed
	- hotplug/unplug fixed
	- unify labels of CCD_MODE items to match the template of other drivers

- indigo_ccd_andor:
	- small fixes

# [2.0-206] - 10 Dec Sat 2022

### Overall
- all ccd drivers: fix exposure countdown deadlock

## Driver Fixes:
- indigo_agent_config:
	- fix driver name
	- fix stale BUSY state, make save/load/delete more verbose

- indigo_ccd_altair:
	- SDK updated to 53.21749.20221121

- indigo_ccd_touptek:
	- SDK updated to 53.21749.20221121

- indigo_ccd_svb:
	- SDK uodated to v.1.10.0


# [2.0-204] - 06 Dec Tue 2022

### Overall
- all ccd drivers: fix exposure countdown race

## Driver Fixes:
- indigo_ccd_asi:
	- SDK updated to v.1.27

- indigo_ccd_svb:
	- SDK uodated to v.1.9.8
	- switch to statically inked version of the SDK on Linux
	- fix ocasional broken frames
	- fix exposure retry issue
	- swithched from sychronous to asynchrnous exposure handling
	- fix cooler issues for SV405
	- fix streaming for SV405
	- many bugfixes

## [2.0-202] - 26 Nov Sat 2022

### Overall
- property resizing fixed
- docs:
	- GUIDING_MISCONCEPTIONS.md updated
	- CCD_DRIVER_SAVED_IMAGES.md creaated - describes how file name templates work for the server side saved images.

- all ccd drivers:
	- FITS keyword OBS-DAT used with millisec precision
	- EXPTIME fixed for streaming

## New Drivers:
- indigo_agent_config:
	- new configuration agent created - it manages server condigurations

## Driver Fixes:
- indigo_agent_alpaca:
	- imagebytes support

- indigo_agent_imager:
	- AGENT_IMAGER_DOWNLOAD_FILES property is sorted by creation time and date.

- indigo_agent_scripting:
	- indigo_save_blob() added
	- indigo_populate_blob() added

- indigo_focuser_focusdreampro:
	- fix focuser limits

## [2.0-200] - 28 Oct Fri 2022

### Overall
- docs:
	- updated PLATE_SOLVING.md
- all ccd drivers:
	- saved files are numbered from 1 instead of 0
	- max file count limits for different formats replaced with single limit
	- indigo_finalize_dslr_video_stream() added

- all agents:
	- add property CCD_LENS_FOV is uses the camera data and shows FOV and pixel scale
	- related agent removal bug fixed

- indigo_client:
	- added indigo_format_number() to format sexadecimal numbers (%m format)

- indigo_server:
	- better handling of driver failure to load

## Driver Fixes
- indigo_agent_astap:
	- use pixel scale from camera as a hint

- indigo_agent_astrometry:
	- use pixel scale from camera as a hint
	- use pixel scale hint (it was not used at all) - works way faster with many indexes selected

- indigo_ccd_simulator:
	- better parameter defaults so that guiding makes more sense with 5cm FL - still not really ok but much better

- indigo_ccd_svb:
	- SDK updated to 1.9.6

- indigo_aux_joystick:
	- make analog mode more usable
	- button mapped to go home


## [2.0-198] - 09 Oct Sun 2022

### Overall
- ccd_drivers:
	- remove partially saved files
	- zero length image download fixed

## Driver Fixes
- indigo_agent_mount:
	- forward events generated by the joystick buttons to the mount driver only if item is set

- indigo_aux_joystick:
	- reset all "mount" properties to the initial state on connect

- indigo_ccd_asi:
	- set default USB Bandwidth at connect

- indigo_agent_alpaca:
	- side of pier mapping fixed

- indigo_mount_nexstar:
	- missing gps timeouts fixed


## [2.0-196] - 01 Oct Sat 2022

### Overall
- better property buffers handling to avoid memory fragmentation

## Driver Fixes
- indigo_agent_imager:
	- more relaxed buffer allocation


## [2.0-194] - 27 Sep Tue 2022

## Driver Fixes
- indigo_agent_imager:
	- fix wrong size of AGENT_IMAGER_DOWNLOAD_FILES_PROPERTY when no files available

## [2.0-192] - 25 Sep Sun 2022

### Overall
- fix memory overrun in json parser

## [2.0-190] - 22 Sep Thu 2022
## NOTE: This version is binary incompatible with the previous version. Clients that link libindigo dynamically should be recompiled!!!

### Overall
- add indigo_get_version() call
- Properties can have unlimited number of items
- fix crash related to indigo_disconnect_server()
- add md5 hash support - useful for file transfer
- All ccd drivers:
	- server stored images use more advanced name templates

## Driver fixes
- indigo_agent_imager:
	- scandir() leeks fixed

- indigo_mount_lx200:
	- :RG# :RC# etc does not work any more on AM5 - using :R1# :R3# instead
	- checksum crash fixed
	- fix gemini issues

- indigo_mount_asi:
	- :RG# :RC# etc does not work any more - using :R1# :R3# instead

- indigo_ccd_mi:
	- Update MI library to version 0.7.2/0.6.2
	- Fix bug in GPS exposure time info

## [2.0-188] - 02 Sep Fri 2022
### Overall
- indigo_ccd_failure_cleanup() call added
- documentation updates
- indigo_io.c: Fix wrong report of failed connection
- All ccd drivers:
	- set CCD_IMAGE state to ALERT when CCD_EXPOSURE is ALERT
	- use indigo_ccd_failure_cleanup() to cleanup the state at error

## New Drivrs
- indigo_ccd_playerone:
	- Driver for PlayerOne cameras
	- 32-bit Intel not supported

- indigo_focuser_prodigy:
	- supports focuser part only, power box not implemented yet

## Driver fixes
- indigo_agent_imager:
	- AGENT_PAUSE_PROCESS_WAIT_ITEM added to AGENT_PAUSE_PROCESS_PROPERTY
	- frame counting with wait & pause fixed
	- breakpoint handling fixed

- indigo_agent_astap:
	- kill pending children at exit
	- fix process failure if exposure fails

- indigo_agent_astrometry:
	- kill pending children at exit
	- fix process failure if exposure fails

- indigo_ccd_asi:
	- better cooler error handling
	- update sdk to v.1.26

- indigo_ccd_svb:
	- code refactored
	- SDK updated to version 1.9.4

- indigo_ccd_mi:
	- add support for new C5 cameras and optional GPS module attachment
	- update SDK with some new PIDs and support for new binning parameters

- indigo_ccd_ptp:
	- fix LIBUSB_ERROR_OVERFLOWs

- indigo_mount_asi:
	- typo fixes
	- Handling of TCP disconnections

- indigo_mount_lx200:
	- typo fixes
	- Handling of TCP disconnections

- indigo_mount_ioptron:
	- fix TZ/DST issues

- indigo_mount_starbook:
	- fix getstatus (starbook < 4.20)


## [2.0-186] - 25 Jul Mon 2022
### Overall
- indigo_docs: SCRIPTING_BASICS added (Thanks to Johan Bakker)
- indigo_align: fix indigo_equatorial_to_hotizontal() to work with poles
- indigocat_jnow_to_j2k() helper added
- EXPTIME format in FITS changed to %20.4f for values < 1
- mount_driver: All alignment points can be deleted at once

## Driver fixes
- indigo_agent_guider:
	- added weighted selection guiding method
	- increased guide stars to 24
	- use smaller step for several items
	- add Error or Warning prefix to the messages
	- select guide stars in wider area (the central 90% of the frame)

- indigo_agent_mount:
	- mount movement doesn't abort preview in imager and guider agents

- indigo_ccd_uvc:
	- auto exposure turned off

- indigo_mount_lx200:
	- high precision format used for Sg/St on Avalon
	- bug fixes

- indigo_ccd_svb:
	- SDK updated to 1.7.3
	- Y16 support added

- indigo_ccd_atik:
	- SDK updated to 2022-07-13

- indigo_ccd_qhy2:
	- SDK updated to V2022.07.06

- indigo_aux_dsusb:
	- autofocus made configurable

- indigo_mount_asi:
	- added "e9" error text, some messages fixed

- mount_synscan:
	- assertion fixed for Hour angle 0h and 12h

## [2.0-184] - 01 Jul Fri 2022
### Overall
- all guider drivers can handle simultaneous RA and Dec guiding
- agent configuration load regression fixed

## Driver fixes
- indigo_agent_guider:
	- RA and Dec guiding pulses are issued simultaneously

- indigo_agent_scripting:
	- AGENT_SCRIPTING_DELETE_SCRIPT handling and agent_send_message fixed

- indigo_guider_cgusbst4:
	- cancel guider timer on detach

- indigo_guider_gpusb:
	- cancel guider timer on detach

- indigo_mount_simulator:
	- cancel guider timer on detach

## [2.0-182] - 28 Jun Tue 2022
### Overall
- add libindigocat - library to calculate planetary positions and stellar positions
- indigo_property_match_changeable() - add new call to match only properties that can be changed (writable and defined)
- indigo_drivers: simplify all drivers by using indigo_property_match_changeable()
- indigo_docs: add PLATE_SOLVING.md
- indigo_ccd_driver: CCD_LENS property step fix
- indigo_raw_utils: indigo_find_stars_precise() - fix luminescence calculation
- indigo_raw_utils: better star detection using stddev as a threshold
- libusb: fixed regression rendering QHY cameras more unstable then they are.

- indigo_server:
	- Web UI: add solar system objects to the star map
	- Web UI: fix Lambda and Phi designations (lambda - longitude, Phi - latitude)

## New drivers
- indigo_mount_asi:
	- driver optimized for the lx200 dialect of ZWO AM mounts (AM mounts can still be used with the generic lx200 driver)

## Driver fixes
- indigo_mount_lx200:
	- handshake fails if auto detection is not successful
	- optimizations for ZWO AM mount
	- fix am5 guide rate
	- fix mount move
	- remove PARK property for ZWO AM mount
	- fix set time on ZWO AM
	- better driver responsiveness - flush input buffer timeout reduced
	- code cleanup
	- minor fixes

- indigo_mount_synscan:
	- fix N/S and E/W move issue.

- indigo_agent_astrometry:
	- large index selection issue fixed

- indigo_agent_guider:
	- add RA, Dec drifts and RMSE in arc seconds
	- fix automatic guide star selection
	- better RA speed estimation during calibration - take periodic error effect in to account

- indigo_ccd_ptp:
	- dependency on ptp_property_nikon_LiveViewAFFocus removed

- indigo_ccd_simulator:
	- random star field shift fixed with amplitude 0.2px

## [2.0-180] - 06 Jun Mon 2022
### Overall
- Remove novas dependency
- fix 11sec offset in LST
- indigo_mount_driver: alt and az are now computed for the current epoch

## [2.0-178] - 02 Jun Thu 2022
### Overall
- DRIVER_DEVELOPMENT_BASICS: documentation updates
- POLAR_ALIGNMENT: documentation updates
- add libraw to externals
- indigo_names: fix CCD_RBI_FLUSH_PROPERTY_NAME
- indigo_ccd_driver: add CCD_ADVANCED_GROUP and use it in drivers, moved RBI properties to CCD_ADVANCED_GROUP
- indigo_platesolver: fix memory leaks
- indigo_platesolver: add WCS state to be used by clients (WAITING_FOR IMAGE, SOLVING, SYNCING etc)
- rotator property names mapped for legacy protocol
- indigosky: can now work at 5GHz Wifi up to 200Mbit/s

## New drivers
- indigo_mount_starbook:
	- Vixen StarBook mount controller driver added

## Driver fixes
- indigo_mount_lx200:
	- code refacored, made asynchronous
	- ZWO AM5 support completed and tested
	- added udev rules to give adequate names to some mounts on linux

- indigo_ccd_touptek:
	- SDK updated to 20220424

- indigo_ccd_altair:
	- SDK updated to 20220424

- indigo_ccd_gphoto2:
	- make it compile against the global libraw

- indig_ccd_ptp:
	- add XISF conversion
	- add FITS conversion
	- add indigo RAW conversion

- indigo_ccd_fli:
	- fix CCD_TEMPERATURE_ITEM step
	- fix CCD_RBI_FLUSH_COUNT_ITEM defaults

- indigo_ccd_asi:
	- if bin_x != bin_y exposure fails, so force bin_x = bin_y

- indigo_agent_astrometry:
	- solve camera raw images
	- use catalog name in index labels in USE_INDEX property
	- USE_INDEX property items are sorted

- indigo_agent_astap:
	- USE_INDEX property items are sorted

## [2.0-176] - 20 Apr Wed 2022
### Overall
- Rotator lists added to filter agent base code
- POLAR_ALIGNMENT: add notes that 3PPA will not work when looking at the pole
- deb_package: added indigo-server.service and create indigo user on install

## New drivers
- indigo_rotator_optec:
	- Optec Pyxis rotator driver created

## Driver fixes
- indigo_agent_imager:
	- rotator support added

- indigo_agent_guider:
	- disable dithering in Dec when Dec guiding is not 'North and South'
	- changing declination guiding to/from 'Notrh and South' while guiding is prohibited

- indigo_agent_astrometry:
	- JPEG detection fixed

- indigo_agent_astap:
	- JPEG detection fixed

- indigo_mount_rainbow:
	- reader thread fixed

- indigo_mount_rainbow:
	- reader thread fixed

- indigo_ccd_altair:
	- SDK updated to 20210912_50.19561

- indigo_ccd_svb:
	- fix udev rules
	- retry counter reset after processed image for streaming
	- do not update target temperature if not needed

- indigo_ccd_andor:
	- remove clear_reg_timer_callback()

- indigo_ccd_apogee:
	- remove clear_reg_timer_callback()

- indigo_rotator_lunatico:
	- ROTATOR_DIRECTION_PROPERTY made persistent in driver instead of base code

- indigo_ao_sx:
	- port closed on unsuccessful handshake

- indigo_wheel_trutek:
	- port closed on unsuccessful handshake

- indigo_wheel_xagyl:
	- port closed on unsuccessful handshake

- indigo_focuser_optec:
	- CRLF handling fixed

- indigo_wheel_optec:
	- CRLF handling fixed

- indigo_ccd_asi:
	- add some debug messages
	- do not update target temperature if not needed

- mount_pmc8:
	- slew to target fixed

## [2.0-174] - 04 Apr Mon 2022
### Overall
- indigo_ccd_driver: fix exposure timer counter stall if you abort and start new exposure before the previous timer is hit

## Driver fixes
- indigo_ccd_asi: fix race condition in exposure timer handler

## [2.0-172] - 29 Mar Tue 2022
### Overall
- indigo_query_slave_devices() signature changed
- indigo_stop() fixed
- indigo_detach_device()/indigo_detach_client() return value fixed
- auto save of the port property is disabled (it is saved with the profile)
- indigo_try_global_lock() fixed
- many warnings silenced and unused variables removed
- Astro-TIFF image format support added
- device name added to message
- libusb updated to 1.0.25
- convenience wrappers for indigo_precess() added

- all lx200 mount drivers:
	- any coordinate epoch can be used for driver-device communication

- indigo_platesolver:
	- AGENT_PLATESOLVER_PA_STATE is never Idle

- all focuser drivers:
	- fix race in which STEPS/POSITION may not become busy during move

- all drivers:
	- support for multiple devices added
	- fix BUSY status handling
	- fix race in deivce attach

## Driver fixes
- indigo_agent_imager:
	- AGENT_IMAGER_BREAKPOINT, AGENT_IMAGER_RESUME_CONDITION and AGENT_IMAGER_BARRIER_STATE properties added for inter-agent synchronization
	- documentation fixed
	- disable temp compensation when focusing is started
	- process state fixed
	- filter names snooping fixed
	- change some messages to match 'warning' and 'complete'
	- AGENT_IMAGER_DOWNLOAD_FILES is sorted
	- DOWNLOAD_MAX_COUNT reset back to 127

- indigo_agent_guider:
	- change some messages to match 'warning' and 'complete'
	- fix backlash calculation
	- Declination backlash can be corrected

- indigo_agent_mount:
	- HA and local time limits are evaluated even if MOUNT_PARK_UNPARKED_ITEM is not defined
	- EPOCH added to lx200 server configuration properties
	- initialization fixed

- indigo_mount_lx200:
	- custom parking position enabled for OnStep

- indigo_agent_lx200:
	- EPOCH added to server configuration properties

- indigo_ccd_asi:
	- update SDK v.1.22
	- add message to streaming failure
	- make sure there is no exposure in progress before we start another one

- ccd_ptp:
	- add Canon EOS R3
	- add Nikon Z9
	- media set explicitly for exposure and live view on Nikons
	- update ptp_fuji_fix_property

- indigo_focuser_dsd:
	- fix handle initialization
	- check if connected for some property changes

- indigo_focuser_lunatico / indigo_rotator_lunatico:
	- check if connected for some property changes

- indigo_ccd_simulator
	- superfluous locking removed

- indigo_ccd_svb:
	- better handling of failed exposures

- mount_ioptron:
	- park/unpark ignored for parked/unparked mount

- mount_simulator:
	- superfluous park/unpark fixed

## [2.0-170] - 05 Mar Sat 2022
### Overall
- indigo_platesolver: do not fail the whole process if platesolve during recalculate fails
- indigo_platesolver: implement refraction compensation for polar alignment
- indigo_platesolver: start_exposure() checks for available camera
- indigo_platesolver: better error handling
- indigo_platesolver: start_exposure() checks if the camera is available
- indigo_platesolver: better AGENT_PLATESOLVER_PA_STATE property state transitions
- Makefile: libhidapi-libhidraw.a replaced with libhidapi-libusb.a

## Driver fixes
- indigo_astrometry_agent:
	- see overall: indigo_platesolver

- indigo_astap_agent:
	- see overall: indigo_platesolver

- indigo_ccd_atik:
	- EFW1/2 SDK support added to the CCD driver

- indigo_wheel_atik:
	- usb rules fixed

- indigo_ccd_simulator:
	- set more reasonable value for default image in Guider Camera

- indigo_ccd_svb:
	- initialization fixed
	- workatound for prematurely ended exposures

## [2.0-168] - Mon Feb 21 2022
### Overall
- added WRITE_ONLY BLOBs
- indigo_platesolver: added 3 point polar alignment
- indigo_platesolver: local files can be uploaded for solving
- indigo_platesolver: code refactored
- indigo_platesolver: add processes
- indigo_prop_tool: add support for WRITE_ONLY BLOBs
- indigo_libs: libnovas fixed for arm64 linux machines
- indigo_libs: HIDAPI switched from libraw to libusb on linux
- indigo_docs: POLAR_ALIGNMENT.md added
- ccd_driver: byte_order_rgb interpreted correctly for TIFF format

## New drivers
- indigo_astap_agent:
	- plate solver agent using ASTAP
	- has all the features as Astrometry agent

- indigo_ccd_svb:
	- driver for SvBony cameras

## Driver fixes
- indigo_astrometry_agent:
	- solving can be triggered by a processes
	- added 3-point polar alignment
	- local files can be uploaded for solving
	- solution can be transformed to JNow
	- fix abort function
	- fixed cleanup of the temporary files

- indigo_agent_imager:
	- dithering can skip frames

- indigo_agent_scripting:
	- race fixed

- indigo_ccd_simulator:
	- Hipparcos data is used for real sky images from "CCD Guider Simulator"
	- add polar error simulation
	- images from "CCD Guider Simulator" can be in JNow or J2000
	- "CCD Guider Simulator" frame size is user defined

- indigo_ccd_asi:
	- use SDK v1.21
	- fix array overrun
	- number.target vs. number.value cleanup

- indigo_gps_nmea:
	- support for Glonass messages

- indigo_ccd_qhy:
	- provde hack for missing pthread_yield() call

- indigo_mount_synscan:
	- add support for "StarSeek" mounts

- indigo_ccd_ptp:
	- Fuji driver improved, tested with XT1
	- add Canon EOS 250D
	- add Fujifilm X-S10
	- generalised image download code for Fujifilm
	- Sony A7R4 compatibility fixes

- indigo_mount_lx200:
	- add experimental support for ZWO AM5 mount
	- 10micron bugfixes
	- guiding commands made synchronous
	- mount type override fixed

- indigo_mount_ioptron:
	- guiding commands made synchronous

- indigo_mount_pmc8:
	- new firmware support added
	- rounding issues fixed

- indigo_focuser_fcusb:
	- rules file added

## [2.0-166] - Tue Nov 30 2021
### Overall
- indigo_raw_utils: new API for RMS contrast estimator
- IMAGING_AF_TUNING: updated to reflect the latest AF changes
- indigo_process_image(): fix sending of a wrong error message

## Driver fixes
- indigo_agent_imager:
	- complete rewrite of RMS contrast estimator
	- RMS AF supports RGB images
	- RMS AF is not confused by saturated areas any more

- indigo_ccd_touptek:
	- SDK updated to 50.19728.20211022

- indigo_ccd_atik:
	- SDK updated to SDK_2021_11_02

- indigo_ccd_asi:
	- SDK updated to 1.20.3

- indigo_ccd_qhy2:
	- SDK updated to V2021.10.12 (x86 driver uses the old version - QHY dropped 32bit Linux support)

- indigo_ccd_qhy/indigo_ccd_qhy2:
	- camera firmware update

- indigo_ccd_uvc:
	- image buffer overrun fixed

- indigo_ccd_mi:
	- Update ibgxccd for MacOS to version 0.5.1 (fixes issue with Monterey when camera did not connect the first time after power on)

- indigo_mount_simulator:
	- fix MOUNT_TRACKING property state transitions

## [2.0-164] - Fri Nov 05 2021
### Overall
- indigo_dtos(): call fixed formatting issues
- indigo_stod(): fix for values [-1, 0] represented as positive
- libusb: updated

## Driver fixes
- indigo_agent_solver:
	- more reliable "Sync and center"
	- FOV unit parsing fixed

- indigo_agent_imager:
	- Peak/HFD focus failed criteria fixed
	- BEST_FOCUS_DEVIATION item added as a measure of the deviation of the final focus quality compared to the best of the run
	- return to initial on failure fixed
	- fix memory leak in capture_raw_frame()
	- prevent abort_process() from aborting all devices on the bus when no focuser selected
	- do not evaluate RMS contrast on frame restoration as contrast changes dramatically when frame is changed

- indigo_agent_guider:
	- fixed calibration near the poles

- indigo_ccd_ptp:
	- Fuji camera BULB exposure fixed
	- Fuji X-T2 support

- indigo_focuser_mypro2:
	- fix proeprty handling

- indigo_mount_lx200:
	- OnStep compatibility issue fixed

- indigo_mount_ioptron:
	- search for mechanical zero position added for CEM45, CEM70 and CEM120
	- MOUNT_PARK_SET implemented for 2.5 and 3.0 protocols

- indigo_ccd_asi:
	- lower the camera stress at exposure start
	- fix ASI120 issues
	- SDK updated v.1.20.2.1103

- indigo_ccd_simulator:
	- backlash simulation added
	- add declination to the drift to simulate high declination guiding
	- change GUIDER_IMAGE to SIMULATION_SETUP property

- indigo_ccd_uvc:
	- libuvc updated

## [2.0-162] - Fri Oct 15 2021
### Overall
- indigo_filter: device and related device validation callback added
- indigo_docs: updated IMAGING_AF_TUNING.md
- indigo_framework: add indigo_contrast() call to calculate Root Mean Square (RMS) contrast of the image

## Driver fixes
- indigo_agent_imager:
	- add new backlash clearing strategy "Backlash overshoot"
	- add new autofocus estimator "RMS contrast"
	- remove FWHM from original focus quality estimator - tests show it does not work well.
	- user can select autofocus estimator: "Peak/HFD" or "RMS contrast"
	- sequencer doesn't fail if autofocus fails, autofocus restores initial position if it fails
	- AGENT_IMAGER_FOCUS_FAILURE property added with the option to return to starting position (Peak/HFD estimator only)
	- add possibility to retry focus on failure (user configurable)
	- focusing statistics are cleared on focus start
	- better autofocus error handling
	- manual focusing fixed
	- fix ABORT_PROCESS ending in endless loop with message 'Failed to evaluate quality'
	- the error 'FOCUSER_STEPS_PROPERTY didn't become OK' is not shown if process is aborted or no move us performed.
	- external shutter support added
	- Changed AF max move limits to:
		- 20 * Initial step for Peak/HFD estimator
		- 40 * Initial step for RMS contrast estimator

- indigo_aux_flipflat:
	- command delimiters fixed
	- fix default linux serial port name

- indigo_aux_joystick:
	- macOS deadlocks fixed

- indigo_ccd_ptp:
	- fix A7R4 capture issues
	- external shutter support added for Nikon

- indigo_mount_ioptron:
	- some more protocol 3.1 firmware versions added
	- more Fuji models added

## [2.0-160] - Wed Sep 15 2021
## Driver fixes
- indigo_ccd_asi:
	- updated SDK to 1.20
		- adds support for ASI482 and ASI485
		- fixes the problem that ASI2600 sometimes fails to obtain data
		- fixes the problem of image tearing after ASI2600 switching resolution
		- the ASI183 ROI function is rolled back to obtain a higher frame rate
		- fixes an occasional failures to open the camera

- indigo_ccd_atik:
	- update SDK to SDK_2021_09_06

## [2.0-158] - Sun Aug 29 2021
### Overall:
- indigo_raw_to_fits(): user provideds keyword can be added
- indigo_raw_to_fits: the tool can add BAYERPAT, CCD-TEMP and EXPTIME keywords
- TIFF/JPEG buffer size fixed
- dome drivers: DOME_DIMENSION property made persistent
- indigo docs: IMAGING_AF_TUNING - guidelines for auto focus tuning

## New Drivers
- indigo_aux_geoptikflat: Geoptik flat field generator driver

## Driver fixes
- indigo_agent_imager:
	- fix backlash application if it is handled by the driver
	- fix CCD_UPLOAD_MODE_PROPERTY and CCD_IMAGE_FORMAT_PROPERTY restoration in preview process

- indigo_agent_guider:
	- multi-star guiding now works with less than required stars
	- change some messages

- indigo_agent_mount: AGENT_SET_HOST_TIME_PROPERTY made persistent

- indigo_ccd_atik:
	- window heater support added

- indigo_ccd_asi:
	- RREADME.md updated

## [2.0-156] - Sun Jul 26 2021
### Overall:
- j2k coordinates added to indigo_topo_planet()

## Driver fixes
- indigo_agent_astrometry: index download or solving can be aborted

- indigo_agent_guider:
	- settling limit made configurable (AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM)
	- dec-only calibration fixed
	- guiding will fail if RA speed = 0

- indigo_ccd_mi:
	- driver made multiplatform on macOS
	- add support for Moravian C1×, C3 and C4 cameras

- indigo_ccd_asi:
	- update sdk to 1.19.2

## [2.0-154] - Sat Jul 03 2021
### Overall:
- indigo_server: by default blob compression is disabled

- indigo_framework:
	- add indigo_azimuth_distance() and used in dome drivers
	- define new PWM related properties

- indigo_solver: fix Sync & Center for some mounts with lazy sync operation

- indigo_prop_tool:
	- accept timeout 0
	- timeout countdown is started only if the connection is established

## New Drivers
- indigo_dome_beaver: Driver for NexDome domes with beaver controllers

- indigo_aux_astromechanics: ASTROMECHANICS Light Pollution Meter driver - untested

- indigo_focuser_astromechanics:  ASTROMECHANICS focuser driver - untested

## Driver fixes
- indigo_ccd_asi:
	- updated to SDK v.1.19.1 - fixes multi camera issue
	- fix unity gain calculation for cameras with full well < ADC resolution
	- show firmware version in the device info property

- indigo_focuser_asi:
	- updated to SDK v.1.4 - fixes 5v EAF crashes.

- indigo_whell_asi:
	- updated to SDK v.1.7
	- show firmware version in the device info property

- indigo_aux_rpio: add PWM support (see driver README.md)

## [2.0-152] - Sun Jun 13 2021
### Overall:
- indigo_client: fix http timeout for blob transfer - RPi is slow at compressing large images
- fix typo leading to server self lock.

## Driver fixes
- indigo_ccd_altair: macOS library architecture fixed

## [2.0-150] - Wed Jun 09 2021
### Overall:
- do not exit on libjpeg errors
- libjpeg error handling race fixed
- added indigo_raw_to_fits() call
- new tool added "indigo_raw_to_fits"
- indigo_platesolver: add step to some items and use degree sign in the labels
- MOUNT_EPOCH uses J2000 istead of JNOW
- added full NGC/IC catalog
- fix random behavior while removing related agent

## Driver Fixes
- indigo_aux_ppb: PPB Micro support added
- indigo_ccd_simulator: battery level property added

- indigo_ccd_asi:
	- revert SDK to v.1.16.3 for arm (because of regressions)
	- update SDK to v.1.18 for Intel Linux and macOS
	- default bandwidth set to 45 to allow 2 cameras to work at the same time

- indigo_agent_astrometry:
	- FOV property added
	- index download synchronized
	- index sizes shown in labels
	- fix missing sync before center
	- pix potential race
	- better error handling
	- make AGENT_PLATESOLVER_WCS property busy while mount is slewing
	- update AGENT_PLATESOLVER_WCS when ready but remain busy while slewing
	- pixel scale fixed

- indigo_ccd_ptp:
	- Nikon Z6II support
	- Nikon Z7II support
	- Canon M50mk2 support
	- ExposureDelayMode fixed for D780
	- NULL pointer exception handled

## [2.0-148] - Thu Apr 29 2021
### Overall:
- better memory management - allocated buffers reuse
- fixed some memory leaks
- fixed telescope alignment
- wifi channel can be selected for indigo sky in Access Point mode

## Driver Fixes
- indigo_mount_ioptron: add firmware version 3.1
- indigo_wheel_qhy: fix typo

## [2.0-146] - Wed Apr 14 2021
### Overall:
- compression added to HTTP BLOB transfer - image transfer can be about 2x faster
- introduce DOME_HOME and DOME_PARK_POSITION properties
- prepare the build for arm64 version of INDIGOSky
- platesolver agents: dec limit fixed
- fix indigo_dtos() showing negative degrees < 1 as positive
- HTTP server: dynamic content handling support added
- indigo_driver: save port and baud rate at property change
- additional serial ports removed from macOS list
- select() timeout fixed
- fixed memory leaks in mount base class
- DSLR JPEG->RAW conversion issue fixed
- debug log level setting fixed
- add indigo_compensate_backlash() call to be used in rotators and focusers

## New Drivers:
- indigo_agent_alpaca: Agent that exposes INDIGO devices to ASCOM/Alpaca clients.
- dome_talon6ror: driver for Talon 6 dome controller

## Driver Fixes:
- indigo_agent_imager:
	- focuser backlash and agent backlash properties synchronized

- indigo_agent_mount:
	- geographic coordinates propagation is limited by this threshold
	- synchronization fixed

- indigo_agent_astrometry:
	- index names made consistent
	- index management fixed
	- remote mount agent snooping fixed
	- solved message added

- indigo_guider_agent:
	- rename Integral stacking -> Integral stack size; docs updted

- indigo_mount_ioptron:
	- firmware 210105 detection added
	- driver refactoring
	- synchronization issues fixed
	- MSH used instead of MH for protocol 3.0
	- search for mechanical zero item added for 2.5 and 3.0 protocols

- indigo_mount_nexstar:
	- fix the busy state of the coordinate properties
	- fix equatorial tracking start / stop
	- fix tracking mode being stopped on connect

- insigo_ccd_altair:
	- SDK updated

- indigo_focuser_efa:
	- stack overrun fixed

- indigo_focuser_asi:
	- STEPS and POSITION states synchronized
	- SDK updated

- indigo_ccd_asi:
	- SDK updated

- indigo_wheel_asi:
	- SDK updated

- indigo_ccd_qhy:
	- firmware updated
	- READ_MODE change resets CCD_INFO, CCD_FRAME and CCD_MODE now
	- resolution fixed

- indigo_ccd_qhy2:
	- SDK and firmware updated
	- READ_MODE change resets CCD_INFO, CCD_FRAME and CCD_MODE now
	- resolution fixed

- indigo_wheel_qhy:
	- fix move Busy state

- indigo_focuser_dsd:
	- STEPS and POSITION states synchronized
	- software backlash compensation implemented

- indigo_focuser_fli:
	- STEPS and POSITION states synchronized

- indigo_focuser_lunatico:
	- STEPS and POSITION states synchronized

- indigo_focuser_mypro2:
	- STEPS and POSITION states synchronized
	- software backlash compensation implemented
	- load settings fixed

- indigo_dome_baader:
	- synchronized steps and horizontal coordinates states
	- fixed stale busy state in some situations

- indigo_dome_nexdome:
	- abort handled gracefully
	- fixed stale busy state in some situations

- indigo_dome_nexdome3:
	- abort handled gracefully
	- fixed property states

- indigo_aux_rpio:
	- replace GPIO 19 with GPIO 21
	- replace GPIO 04 with GPIO 19

- indigo_aux_upb:
	- outlet name items order fixed

- indigo_aux_ppb:
	- outlet names property name fixed

- indigo_ccd_simulator:
	- focuser absolute position setting enabled

- indigo_dome_simulator:
	- made shutter open and close timely operation

- indigo_wheel_quantum:
	- refactoring

- indigo_wheel_xagyl:
	- filter count fixed

- indigo_dome_skyroof:
	- fix abort state

- indigo_ccd_sbig:
	- driver now available for arm64 linux

## [2.0-144] - Sun Feb 28 2021
### Overall:
- add conditional deb dependency to indigo-astrometry or astrometry.net
- indigo_client: fix race condition
- weather & sky conditions properties standardized
- indigo_docs: GUIDING_PI_CONTROLLER_TUNING added

## New Drivers:
- indigo_dome_skyroof: Interactive Astronomy SkyRoof driver added
- insigo_aux_skyalert: Interactive Astronomy SkyAlert driver added

## Driver Fixes:
- indigo_agent_imager:
	- DSLR raw formats added to download code

- indigo_agent_guider:
	- multi-star selection mode added
	- donuts will repeat 3x in case of poor SNR
	- fix buffer size in indigo_find_stars_precise()
	- make drift detection more precise
	- new Proportional-Integral controller implementation, Proportional Weight is removed in favor of Integral gain

- indigo_agent_mount:
	- disconnect bug fixed
	- lx200 server cleanup

- indigo_mount_ioptron:
	- GEM45EC support added
	- MOUNT_CUSTOM_TRACKING_RATE support implemented
	- lunar tracking rate fixed
	- hc8407 support added
	- GEM45 support added

- indigo_mount_rainbow:
	- SYNC fixed
	- detach fixed

- indigo_ccd_asi:
	- BPP can be set from CCD_FRAME

- indigo_ccd_qsi:
	- fix CCD_TEMPERATURE handling

- indigo_ccd_touptek:
	- fix CCD_TEMPERATURE handling

- indigo_ccd_altair:
	- fix CCD_TEMPERATURE handling

- indigo_mount_lx200:
	- simulator fixed
	- aGotino support added

- indigo_ccd_simulator:
	- cooler control is consistent with real ccd drivers now

- indigo_dome_simulator:
	- state fixes

## [2.0-142] - Sat Jan 23 2021
### Overall:
- indigo_server: BLOB proxy added for remote servers
- WebGUI: fixed to work with proxied BLOBs
- various documentation updates
- agents can not change selected device while they are in use
- agent INTERFACE item can now e used to identify what devices are controlled
- agents crashes on device unload fixed
- devices opened by agents are closed on agent detach
- better star detection algorithm
- more precise version of find stars added
- XML client/driver cleanup
- JSON BLOB definition carries URL now
- long TEXT property support fixes
- property cache access synchronization in XML client added
- large buffers moved from stack to heap
- JPEG to RAW conversion added to indigo_process_dslr_image()
- several races and crashes fixed in indigo client
- fix several small memory leaks
- fix agents crash when some properties are deleted
- device detach code fixes: no need to explicitly call disconnect at detach

## New Drivers:
- indigo_agent_astrometry: Agent for plate solving using astrometry.net (indigo-astrometry should be installed).

## Driver Fixes:
- indigo_agent_imager:
	- sub-framing support added to preview process
	- sub-frame selection fixes
	- BLOB content race fixed

- indigo_agent_guider:
	- subframe selection fixes
	- make Donuts guider resilient to hot columns and rows
	- make Selection guide resilient to hot columns and rows
	- Donuts guider optimized
	- Edge Clipping added to Donuts guider
	- BLOB content race fixed
	- some parts are refactored

- indigo_agent_mount: AGENT_SET_HOST_TIME added

- indigo_ccd_uvc:
	- libuvc updated
	- mono formats supported
	- exposure countdown fixed
	- bug fixes

- indigo_ccd_ptp:
	- automatic use of LiveView during focusing
	- DSLR_EXPOSURE_METERING_PROPERTY_NAME on Canon fixed
	- high precision bulb time measurement
	- RAW format support added
	- Nikon focusing fixed

- indigo_mount_rainbow:
	- communication with the mount while it is not connected is fixed
	- lat/long format fixed

- indigo_ccd_simulator:
	- fix mixed width and height
	- DSLR simulator RAW format support added

- indigo_ccd_asi: update SDK v.1.16.3
- indigo_agent_scripting: enhancements
- indigo_aux_rpio: change pins which overlap with the default i2c


## [2.0-140] - Sun Dec 27 2020
## New Drivers:
- indigo_mount_rainbow: RainbowAstro mount driver
- indigo_agent_scripting: ECMAscript support for INDIGO


## [2.0-138] - Sun Dec 27 2020
### License Change
- INDIGO Astronomy open-source license version 2.0: Changed the license to more permissive and more compatible one.

### Overall:
- Added ECMAscript support for INDIGO through indigo_agent_scripting.
- Text property can have unlimited length
- Web GUI has support for scripting
- indigo_prop_tool has support for scripting
- Offset and Gamma added to XISF metadata
- Some JSON escaping fixed
- Memory leaks fixed in XML and JSON parsers and  indigo_ccd_driver
- JPEG preview stretching fixed for 16 bit images
- CCD_JPEG_SETTINGS_PROPERTY doesn't show and hide
- Data can be passed to timers using indigo_set_timer_with_data()
- indigo_resize_property() call fixed

## Driver Fixes:
- indigo_agent_guider:
	- fix guiding issue when with Declination guiding off
	- calculate correctly RMSE RA and Dec
	- dithering RMSE is cleared
	- preview and guiding state transition fixed
	- fix dithering issue

- indigo_agent_alignment: interface code fixed
- indigo_agent_imager: do not fail batch if the dithering failed to settle
- indigo_focuser_asi: workaround for SDK issue related to device hotplug applied
- indigo_mount_ioptron: park bug fixed
- indigo_aux_dsusb: dual arch macOS libraries added
- indigo_focuser_fcusb: dual arch macOS libraries added
- indigo_guider_gpusb: dual arch macOS libraries added
- indigo_wheel_atik: dual arch macOS libraries added

## [2.0-136] - Sat Dec 5 2020
### Overall:
- Optional automatic subframing added to autofocus and guiding processes in imager and guider agent
- More robust automatic stretching for JPEG preview
- CCD File Simulator device added to CCD Simulator driver (provides an image from specified RAW file)
- RGBA and ABGR raw format support added to guider utility functions
- Large files support added to RPi builds
- Histogram added to webGUI of imager agent
- Optional double buffering support added in INDIGO server for BLOB requests
- DEVICE_DRIVER added to INFO property (issue #132)
- DARKFLAT added to CCD_IMAGE_FORMAT property (issue #387)
- indigo_property_match_writable() added
- fixed read only property handling in core library

## Driver Fixes:
- indigo_mount_nexstar:
	- experimental guide pulse support added
	- several bugfixes

- indigo_ccd_qhy2:
	- SDK updated

- indigo_ccd_altair:
	- SDK updated

- indigo_ccd_ptp:
	- Support for Canon EOS R5 and R6 cameras

- indigo_focuser_lunatico:
	- temperature compensation fixed

- indigo_focuser_dsd:
	- temperature compensation fixed

- indigo_focuser_asi:
	- temperature compensation fixed

## New Drivers:
- indigo_focuser_mypro2

## [2.0-134] - Mon Nov 16 2020
### Overall:
- Fix IndigoSky regression


## [2.0-132] - Sat Nov 14 2020
### Overall:
- More robust socket handling
- More robust FWHM calculation
- Internet sharing option added to IndigoSky build
- BLOB caching synchronization fixes
- AVI support added to DSLR drivers

## Driver Fixes:
- indigo_aux_cloudwatcher:
	- support for Pocket CW
	- support for older AAG units
	- bug fixes

- indigo_agent_guider: add steps to AGENT_GUIDER_SETTINGS

- indigo_ccd_ptp:
 	- Support for Fujifilm cameras
	- Sony camera fixes

- indigo_mount_pmc8: connection issues fixed
- indigo_mount_nexstar: StarSense related fixes
- indigo_ccd_qhy / indigo_ccd_qhy2: many driver and SDK fixes

## New Drivers:
- indigo_wheel_qhy: QHY standalone filter wheels driver
- indigo_mount_nexstaraux: Celestron Wifi mount drivers

### Obsoleted drivers
- indigo_ccd_gphoto2: removed from the build - indigo_ccd_ptp replaces it

## [2.0-130] - Sun Nov 01 2020
### Overall:
- TIFF image format added to CCD drivers
- AVI and SER format support added to streaming CCD drivers
- indigo_guider_utils: more robust HFD/FWHM calculation
- indigo_server_tcp: empty resource list bug fixed
- VERIFY_NOT_CONNECTED() macro fixed
- scientific number notation support added to JSON
- CLIENT_DEVELOPMENT_BASICS.md and INDIGO_AGENTS.md documents updated

## Driver Fixes:
- indigo_agent_imager:
  - report failure if focusing did not converge
  - more robust focusing
  - fix rare crash due to unitialized frame digest


- indigo_mount_nexstar:
  - set correct timezone and DST
  - GPS detection changed
  - deadlock fixed


- indigo_ccd_simulator:
  - focuser: more realistic out of focus images
  - bug fixes


- indigo_ccd_touptek: fix failing exposures problem
- indigo_ccd_altair: fix failing exposures problem
- indigo_mount_ioptron: CEM70 identification added
- indigo_focuser_usbv3: bug fixes


## New Drivers:
- wheel_qhy: QHY standalone filter wheel driver

## [2.0-128] - Mon Oct 05 2020
### Overall:
- Agents can select only devices that are not currently being used.
- Add star auto detection used for focusing and guiding via indigo_find_stars()
- Better HFD calculation with unlimited radius
- webGUI: auto focus, guiding mode and dithering added
- XISF metadata fixed and extended

## Driver Fixes:
- indigo_agent_guider:  many enhancements the main ones are:
  - Guiding now uses real Proportional-Integral (PI) controller. Explained in the driver README.md.
  - Dithering process auto detects when the guiding settled.
  - Selection guide: more robust, sensitive and stable implementation,
    a suitable star is auto selected if no selection is made,
    stars can be manually selected from a list too.
  - Donuts guide: more robust, sensitive and stable implementation
  - Centroid guide: more robust, sensitive and stable implementation
  - Code optimizations
  - Bug fixes


- indigo_agent_imager:
  - Auto select star for focusing process.
  - dithering with remote guider agent fixed
  - Bug fixes


- indigo_ccd_simulator:
  - simulate hotpixels and hot rows/columns
  - RA/DEC_OFFSET items added to GUIDER_SETTINGS to simulate random tracking errors
  - Bug fixes


- ccd_qhy/ccd_qhy2:
  - SDK & firmare updated
  - Remove hot-plug support - SDK does not really support this
  - increase buffer size for 60+ MPx cameras


- ccd_altair:
  - binning issues fixed
  - SDK updated to 48.17729.2020.0922


- ccd_touptek:
  - binning issues fixed
  - SDK updated to 46.17309.20200616


- indigo_ccd_asi: SDK updated to 1.15.0915
- indigo_ccd_ptp: bugfixes

## [2.0-126] - Wed Sep 01 2020
### Overal:
- alignment routines improved
- security token support fixed
- DLL build added to Windows makefile
- PSF calculation fixed

## Driver Fixes:
- indigo_ccd_atik: macOS Horizon issues fixed
- indigo_ccd_qsi: improved, fixed and tested with physical hardware
- indigo_mount_pmc8: protocol switching fixed
- indigo_ccd_ptp: Nikon Z5 support added
- indigo_ccd_simulator: streaming and BULB support added
- indigo_agent_mount: stops capture on related ccd agent on park etc.

## [2.0-124] - Sat Aug 01 2020
### Overal:
- Double connection issue fixed
- PSF computation fixed
- several executable drivers were not built
- indigo_server: better process handling
- added indigo_examples folder and created new examples
- Documentation update
- added user documentation about indigo_prop_tool and indigo_server
- fixed blob transfer for executable drivers
- blob transfer improvements - name resolution is done only once
- support ROWORDER keyword in fits.

## Driver Fixes:
- indigo_agent_guider: PSF radius added, fixes
- indigo_agent_imager: PSF radius added, fixes
- indigo_aux_ppb: PPB Advanced support added
- indigo_aux_sqm: crash fixed
- indigo_ccd_qsi: initial slot position fixed, added rules
- indigo_ccd_mi: SDK updated to 0.5.6
- indigo_ccd_asi: SDK updated to 1.15.0617
- indigo_wheel_asi: SDK updated to 1.5.0615
- indigo_focuser_asi: SDK updated to 0.2.0605
- indigo_mount_lx200: meridian flip control added to AvalonGO dialect
- indigo_ccd_atik: SDK updated to 2020_06_23
- indigo_ccd_qhy2: SDK updated to V2020.06.05 for macOS and  V2020.05.22 for linux

## New Drivers:
- indigo_mount_pmc8: PMC8 mount controller driver
- indigo_aux_rpio: Raspberry Pi GPIO driver

## [2.0-122] - Fri May 05 2020
### Overal:
- Device access control finished
- New more robust timer handling
- INDIGO_AGENT class added
- Dynamic libraries ARE NOT binary compatible due to changes in indigo_device structure
- Drivers can not be unloaded if any of the handled devices is connected

## Driver Fixes:
- ALL DRIVERS are updated due to the new timer handling
- indigo_efa_focuser: calibration added for celestron devices
- indigo_lx200_mount: unpark added for OneStep dialect, tracking status fixed, ...
- indigo_ioptron_mount: iEQ25 parking fixed, protocol 2.5+ guiding rate setting fixed, ...
- indigo_focuser_optec: relative move orientation fixed, reverse orientation property added
- indigo_focuser_dmfc: relative move response reading fixed
- indigo_aux_sqm: crash on lost connection fixed
- indigo_aux_rts: disconnect sequence fixed
- indigo_aux_ppb: dev heater initial target values fixed, P3/P4 fixed, ...
- indigo_aux_flipflat: light intensity reading fixed
- indigo_focuser_moonlite: timeout fixed
- indigo_ccd_ptp: D3000/3100 capture fixed
- indigo_ccd_atik: AtikOne wheel control fixed, new SDK used
- indigo_ccd_mi: support for new CMOS cameras added

## New Drivers:
- indigo_dome_baader
- indigo_aux_mgbox
- indigo_wheel_manual
- indigo_aux_cloudwatcher

## [2.0-120] - Sat Apr 04 2020
### Overall:
- New experimental feature: Add device access control
- indigo_server:
    - Fix deadlock on indigosky
    - Fix password trucation bug

## Driver Fixes:
- indigo_ccd_ptp: Sony camera related fixes
- indigo_mount_temma: Side of pier fixed

## [2.0-118] - Sun Mar 22 2020

### Overall:
- indigo framework: fix "&" character escape in XML

## Driver Fixes:
- indigo_ccd_ptp: Sony and Canon camera related fixes
- indigo_mount_temma: Add pier side update notify

## New Drivers:
- indigo_dome_dragonfly: Lunatico Astronomia Dragonfly Dome / Relay controller driver
- indigo_aux_dragonfly: Lunatico Astronomia Dragonfly Relay controller driver


## [2.0-116] - Mon Mar 9 2020

### Overall:
- indigosky fixes

## Driver fixes:
- lunatico drivers: show proper description

## [2.0-114] - Sat Mar 7 2020

### Overall:
- indigo_server: several fixes
- indigo_prop_tool: fix quotes management in set value
- indigo_framework:
    - added Rotator device support
    - added AUX GPIO (General puspose I/O device, to control relays, sensor
      arrays, switches etc.) device support
    - added several new utility functions
    - drivers can mutually exclude each other
    - usbfs_memory_mb fixed - no more failed frames with several camera connected
    - use updated version of fxload
- Developer Documentation updated

## Driver Fixes:
- indigo_mount_nexstar: fixes and worarounds for StarSense HC
- indigo_focuser_dsd: add support for DSD AF3
- indigo_agent_guider: abort fixed, remote driver fixed
- indigo_agent_imager: remote driver fixed, several enhancements
- indigo_ccd_ptp: Added support for several Sony, Canon and Nikon cameras, Sony
  and Nikon camera related fixes
- indigo_focuser_moonlite: timeout increased
- indigo_ccd_asi: firmware updated to v.1.14.1227
- indigo_ccd_qhy: camera firmware updated, but the QHY provided SDK is still badly unstable

## New Drivers:
- indigo_focuser_lunatico: Lunatico Astronomy Limpet/Armadillo/Platypus Focuser/Rotator/Powerbox/GPIO driver
- indigo_rotator_lunatico: Lunatico Astronomy Limpet/Armadillo/Platypus Rotator/Focuser/Powerbox/GPIO driver
- indigo_rotator_simulator: Rotator simulator deiver
- indigo_ccd_qhy2: The same as main qhy driver but uses different less stable sdk :( but hopefully it will support more cameras.

## [2.0-112] - Sun Jan 26 2020

### Overall:
- Developer documentation added

## Driver fixes:
- indigo_mount_temma: bug fixes
- infigo_ccd_atik: SDK updated
- indigo_focuser_dmfc, indigo_aux_upb: focuser speed limits fixed
- indigo_mount_lx200: AvalonGO support improved
- indigo_ccd_ptp: LiveView buffer race fixed


## [2.0-110] - Tue Jan 14 2020

### Overall:
- Add missing FITS keywords to xisf format
- fix FITS keyword DATE-OBS to indicate exposure start

## New Drivers:
- indigo_gps_gpsd: GPSD client driver

## Driver fixes:
- indigo_gps_nmea: bug fixes
- infigo_ccd_ptp:
    - Add Canon EOS 90D
    - Sony fixes
    - capture sequence standardized
    - image caching fixed
    - Canon CRAW support added
- indigo_ccd_ica:
    - bug fixes for MacOS Catalina
    - Avoid AF property behaviour fixed
- indigo_ccd_fli: fix reopen issue
- indigo_mount_nexstar: park position can be specified by user
- indigo_mount_simulator: fix RA move when not tracking

## [2.0-108] - Wed Jan  1 2020

### Overall:
- webGUI: readonly switch support added

## Drivers:
- indigo_mount_synscan: many fixes including PC Direct mode and baud rate detection.
- indigo_mount_nexstar: support side of pier, update libnexstar.
- indigo_mount_temma: support side of pier, zenith sync and drive speed.
- indigo_ccd_gphoto2: small fixes.
- infigo_ccd_ptp: fix PTP transaction for USB 3.0.
