# Design: migrate ccd_sbig to a generated INDIGO 3.0 driver

Ticket: 6aa32d90-4fd5-4b7c-bbdf-075dccd0b700. Status: design proposal for owner approval, 2026-11-28.

This file is the specification of the migration. It refines the owner-approved design in the ticket
description; where a point of that design does not work as written with the unchanged generator, or
needs a decision, it says so in section 13 (open questions) instead of choosing silently.

All line references `c:NNN` are to `indigo_drivers/ccd_sbig/indigo_ccd_sbig.c` at commit 32cc393e2
(3044 lines, `DRIVER_VERSION 0x02000013`). `g:NNN` are to `indigo_tools/indigo_generator.c` at the
same commit. `h:NNN` are to `indigo_drivers/ccd_sbig/bin_externals/sbigudrv/include/sbigudrv.h`.
`pdf p.N` is a page of `bin_externals/sbigudrv/doc/SBIGUDrv.pdf` (text extracted with a stdlib
script, no tool installed).

## 1. Facts about the original driver that the design relies on

- Entry `indigo_ccd_sbig`, label "SBIG Camera", multi-device flag true (c:2942). The SDK code is
  compiled only when `!(__APPLE__ && __arm64__)` (c:44); otherwise INIT/SHUTDOWN return
  `INDIGO_UNSUPPORTED_ARCH` (c:3027-3042).
- All SDK access goes through the non-static global function pointer `sbig_command` (c:176), set to
  `SBIGUnivDrvCommand` at INIT (c:2950).
- The SDK has one process-global current handle (CC_SET_DRIVER_HANDLE). Every device-specific sequence
  sets the camera handle first, under `driver_mutex` (c:174), which INIT re-initialises as a recursive
  mutex (c:2952-2956). Recursion is really used: `SBIG_ADD_WHEEL` holds the mutex (c:1532) while
  `unplug_wheel()` detaches a wheel whose detach runs `wheel_connect_callback()`, which locks again
  (c:2080).
- Handles: a global probing handle opened at INIT (c:2963-2972) and used for `CC_QUERY_USB2` and plug
  probing (c:2581-2599, c:2720-2732); a per-camera handle opened at the first logical connection by
  `sbig_open()` (c:520-565: SET_HANDLE(INVALID), OPEN_DRIVER, GET_DRIVER_HANDLE, OPEN_DEVICE,
  ESTABLISH_LINK) and closed at the last by `sbig_close()` (c:873-898: SET_HANDLE, CLOSE_DEVICE,
  SET_HANDLE, CLOSE_DRIVER), reference counted by `count_open`.
- The SDK manual requires that only one readout is in progress at a time for all cameras and CCDs,
  "in an atomic process" (pdf p.9). This justifies holding the global lock across START_READOUT ..
  END_READOUT, as the original does (c:715-807).
- Exposure status bits (pdf p.10-11): b1b0 imaging, b3b2 internal and external tracking CCD,
  10 = in progress, 11 = complete. The original masks (3 imaging, 12 tracking, c:687-690), the wait
  for `status == 8` before an imaging start (c:612-620) and the `status & 2` interlock for the
  tracking CCD (c:636-638, c:762-764) match this.
- `DEV_USB1` corresponds to `usbInfo[0]` of CC_QUERY_USB2 (pdf p.35); DEV_USB1..DEV_USB8 are
  0x7F02..0x7F09 (h:509-518).
- The SDK supports at most four simultaneously opened handles (pdf p.9: "up to a maximum of four
  cameras"). See risk R4.
- Plug probing today also detects the wheel and the AO (c:2506-2556) and the user can add a
  CFW-6A/CFW-8 or an AO-7 by `SBIG_ADD_WHEEL` / `SBIG_ADD_AO` (c:1526-1574).
- Timers: connection callbacks (c:1409, 1735, 1919, 2117, 2280), exposure (c:1109-1120, 980-983),
  temperature (c:1254, 1352), guide pulses (c:1746 ...), wheel (c:2070, 2158). No handler queues.

## 2. Generator behaviour verified (unchanged generator)

| Fact | Evidence |
| --- | --- |
| `driver_queue`, `driver_queue_mutex` and, because `sdk.unplug_match` is used, a file-scope `last_action` are emitted before the shared `code` block | g:1677-1690 |
| The shared `code` block precedes all device sections; templates follow the device sections; `devices[]`, plug/unplug handlers and the hot-plug callback follow the templates | g:2856-2868, g:2218-2234 |
| Template names are `<id>_template`; handlers `<id>_<property>_handler` when the id differs from the type, e.g. `imager_ccd_ccd_exposure_handler`; connection handler `<id>_connection_handler`; timer `<id>_timer_callback` | g:2223, g:774-778, generated `indigo_ccd_simulator.c:283-291, 1225-1511` |
| `on_init` runs right after `last_action = INIT`, before `devices[]` is cleared and before `driver_queue` is created | g:2660-2662, g:2727-2739 |
| SHUTDOWN: verify only `devices[]` under `driver_queue_mutex`, drain the queue, `process_unplug_event_handler(NULL, libusb_ref_device(PRIVATE_DATA->usbdev))` for every `devices[]` entry, delete the queue, then `on_shutdown` | g:2792-2832 |
| `sdk.vid` filters the descriptor before `plug` and is passed to `libusb_hotplug_register_callback` | g:2393-2396, g:2744 |
| Plug: every device block is attached unless its `attach_if` is false; slaves get `master_device` = first block; `name_value` copies a string with `"%s"` | g:2411-2446 |
| Unplug with `unplug_match`: iterate `devices[]` from the highest index, preset `unplug_result = usbdev == dev`, run the block unless `last_action == SHUTDOWN`, detach, free each private data once | g:2486-2547 |
| Connection handler: `if (count == 0) <name>_open(device or device->master_device)`, `count++`, `on_connect` only when open succeeded, failure releases the count and closes; disconnect: `indigo_cancel_pending_handlers`, `on_disconnect`, BUSY reset, `--count == 0` closes, messages "Connected to"/"Disconnected from"; `on_timer` is first queued after the final CONNECTION update | g:1783-1869 |
| An `on_change` containing the text `_finalizer` gets no OK prologue and no final update; one starting with `<PROP>->state = ` gets no OK prologue | g:1903-1913 |
| Empty `on_change { }` is a copy-only synchronous branch | g:2125-2132 |
| `CCD_ABORT_EXPOSURE` uses `INDIGO_COPY_VALUES_PROCESS_URGENT_CHANGE` | g:2134-2135 |
| `accept_while_busy` exists only for `GUIDER_GUIDE_RA/DEC` | g:2144-2150 |
| Every asynchronous and synchronous change macro publishes BUSY first and silently drops a request while the property is BUSY | `indigo_bus.h:974-981` |
| An unquoted `name = AO_ABS_GUIDE_DEC_PROPERTY_NAME;` uses the framework constant without emitting a define | g:796-801 |
| All logical devices of a camera share the master device queue and its `device_mutex`; cancellation is per logical device | `indigo_driver.c:2216-2290`, `indigo_timer.c:944-962` |
| `indigo_queue_add(NULL, ...)` returns without doing anything | `indigo_timer.c:1045-1048` |

Symbols the hand-written Ethernet code (shared `code` block) depends on:

- `imager_ccd_template`, `guider_template`, `guider_ccd_template`, `wheel_template`, `ao_template`:
  generated after the code block, so the code block forward-declares them as tentative definitions
  `static indigo_device imager_ccd_template, guider_template, guider_ccd_template, wheel_template, ao_template;`
  (valid C11 for a complete type with internal linkage; `cpp` stays false).
- `driver_queue`, `driver_queue_mutex`, `last_action`, the `sbig_private_data` typedef and
  `PRIVATE_DATA`: emitted before the code block.
- `INDIGO_PROCESS_QUEUED_CONNECT` from `indigo_driver.h:427`.
- Not used: `devices[]`, `process_plug_event_handler`, `process_unplug_event_handler`, and no
  generated connection handler is called directly; network logical devices reach them only through
  their template callbacks (`*_change_property`, `*_detach`).
- The shared code also forward-declares `imager_ccd_ccd_exposure_handler` and
  `guider_ccd_ccd_exposure_handler` (cancelled by the abort helper) as `atik` does with
  `ccd_exposure_handler` (`indigo_ccd_atik.driver:56-57`).

## 3. Target `indigo_ccd_sbig.driver`

### 3.1 Driver attributes

```
driver sbig {
	label = "SBIG Camera";
	author = "Rumen G. Bogdanovski <rumenastro@gmail.com>";
	copyright = "Copyright (c) 2017-2026 Rumen G. Bogdanovski";
	version = 20;                     // 0x03000014, above 0x02000013
	multi_device_support = true;
	max_devices = 20;
	supported_architecture = "!defined(INDIGO_MACOS) || defined(__x86_64__)";
	sdk { hotplug = true; vid = 0x0d97; discovery_retries = 6; plug { } unplug_match { } }
	...
}
```

The license header of the `.driver` keeps the original INDIGO license text (c:1-17). The guard is
equivalent to c:44 on every supported platform (macOS arm64 excluded, Linux arm64 included).
`discovery_retries = 6` (3 s) covers an SDK whose CC_QUERY_USB2 lags behind the libusb arrival; the
firmware re-enumeration itself produces a fresh arrival.

### 3.2 include / define / data blocks

- include: `<math.h>`, `<indigo/indigo_usb_utils.h>`, `<sbigudrv.h>`. Dropped: `<unistd.h>`,
  `<pthread.h>` (the generated file already includes what `pthread_mutex_t` needs through the INDIGO
  headers; the driver uses `pthread_mutex_lock` exactly as generated code uses `driver_queue_mutex`),
  `<sys/time.h>`, `<netdb.h>`, `<sys/types.h>`, `<sys/socket.h>`, `<arpa/inet.h>` (c:32, 36-37, 48-51).
- define: `INVALID_HANDLE_VALUE` fallback (c:53-55), relay bits and `RELAY_MAX_PULSE` (c:57-62),
  `MAX_CCD_TEMP`, `MIN_CCD_TEMP`, `DEFAULT_BPP`, `TEMP_THRESHOLD`, `TEMP_CHECK_TIME` (c:64-72),
  `SBIG_IMAGING 0`, `SBIG_TRACKING 1`, `SBIG_SLOTS 5`, `SBIG_COMPLETE_TIMEOUT 12.0` (c:704),
  `SBIG_COMPLETE_POLL 0.002` (c:709), `SBIG_TRACKER_WAIT_POLL 0.1` (c:617), `SBIG_PRE_READOUT 4`
  (c:967, 1107), `SBIG_WHEEL_POLL 0.5` (c:1987). `MAX_PATH`, `MAX_MODES`, `SBIG_VENDOR_ID`,
  `DEVICE_CONNECTED*`, `PRIMARY_CCD*` and the property macros c:81-104 are dropped (generated).
- data (one `sbig_private_data` shared by all five logical devices of a camera):

| Field | Owner | Replaces |
| --- | --- | --- |
| `bool is_usb; SBIG_DEVICE_TYPE device_type; unsigned long ip_address; short handle;` | camera | c:122-125 |
| `char camera_name[INDIGO_NAME_SIZE]; bool has_tracking_ccd;` | camera (plug result) | `dev_name` c:126 |
| `char guider_name[], guider_ccd_name[], wheel_name[], ao_name[]` (INDIGO_NAME_SIZE) | camera (plug result) | names built in c:2676, 2698, 2415, 2493 |
| `sbig_ccd ccd[2];` with `indigo_device *device; GetCCDInfoResults0 info; GetCCDInfoResults4 info4; StartExposureParams2 params; int phase; double started, duration, complete_deadline, no_check_from; int left, top, width, height, bin_x, bin_y; unsigned char *buffer;` | per CCD logical device (index 0 imager, 1 tracking) | c:130-153 |
| `GetCCDInfoResults2 info2; GetCCDInfoResults6 info6;` | imager | c:132, 134 |
| `double target_temperature, current_temperature, cooler_power;` | imager | c:137-138 |
| `unsigned short relay_map;` | guider | c:157 |
| `int fw_model, fw_count, fw_current_slot, fw_target_slot; bool fw_open;` | wheel | c:161-164 |
| `double ao_x_deflection, ao_y_deflection;` | AO | c:168-169 |

`count` and `usbdev` are generated. Removed: `count_open` (generated `count`), all `indigo_timer *`
fields, `freeze_tec`, `imager_abg_state` (read from the switch items when used),
`*_no_check_temperature` (derived from `phase` and `no_check_from`), `ao_non_auto`, the
`sbig_add_*` property pointers, `usb_id` (renamed `device_type`, it also holds `DEV_ETH`).

Driver-global statics in the code block: `static pthread_mutex_t sbig_mutex = PTHREAD_MUTEX_INITIALIZER;`
(plain), `static short global_handle = INVALID_HANDLE_VALUE;`, `static indigo_device *eth_device;`,
`static indigo_device *eth_devices[SBIG_SLOTS];`, `static sbig_private_data *eth_private_data;`.
`sbig_command` becomes direct calls of `SBIGUnivDrvCommand` through one static wrapper
`sbig_cmd()`; no exported global symbol remains (c:176 exports `sbig_command` today).

### 3.3 Shared code block (contents, in order)

1. Forward declarations listed in section 2.
2. Low-level SDK layer (section 4).
3. Exposure state machine helpers and `ccd_exposure_finalizer` (section 5.1).
4. Guider relay helpers (section 5.4).
5. Ethernet pseudo device and network camera lifecycle (section 6).
6. `camera_type[]` (c:902-909) and `cfw_type[]` (c:1938-1945) with range-checked accessors.

### 3.4 sdk block

`plug` (runs on `driver_queue` with `driver_queue_mutex` held, g:2384-2410):

```
plug_result = false;
int free_slots = 0;
for (int i = 0; i < MAX_DEVICES; i++) { if (devices[i] == NULL) { free_slots++; } }
if (free_slots >= SBIG_SLOTS) {
	pthread_mutex_lock(&sbig_mutex);
	QueryUSBResults2 usb = { 0 };
	if (sbig_global_handle_locked() && sbig_cmd(CC_QUERY_USB2, NULL, &usb) == CE_NO_ERROR) {
		for (int i = 0; i < 8; i++) {
			if (!usb.usbInfo[i].cameraFound || sbig_usb_attached(DEV_USB1 + i)) { continue; }
			plug_result = sbig_probe_locked(private_data, DEV_USB1 + i, 0, "%d", i);
			break;
		}
	}
	pthread_mutex_unlock(&sbig_mutex);
}
if (plug_result) { snprintf(name, INDIGO_NAME_SIZE, "%s", private_data->camera_name); }
```

`camera_name` holds the unique imager device name produced by the probe; the four slave names are
produced the same way into their fields.

- `sbig_usb_attached(type)` scans `devices[]` for `device_type == type` (c:2742-2751 compared all
  devices too; network cameras are not in `devices[]`).
- `sbig_probe_locked()` reproduces the probe part of `plug_device()` (c:2601-2706): OPEN_DEVICE on the
  global handle with the CLOSE_DEVICE kludge on failure (c:2607-2612), ESTABLISH_LINK (c:2614-2622),
  GET_CCD_INFO(IMAGING) for the camera type (c:2625-2634), GET_CCD_INFO(TRACKING) for
  `has_tracking_ccd` (c:2685-2689), CLOSE_DEVICE (c:2714). The wheel/AO probes (c:2506-2556) are
  removed by the approved design. Names: `"SBIG %s"`, `"SBIG %s (guider)"`, `"SBIG %s (guider CCD)"`,
  `"SBIG %s (wheel)"`, `"SBIG %s (AO)"` with `indigo_make_name_unique(name, "%d", index)` where
  `index = device_type - DEV_USB1` (fixes D1) or `"NET"` for the network camera.
- The first not yet attached camera is taken, as `find_plugged_device()` does (c:2735-2761). A
  failed probe sets `plug_result = false`; the generated retry repeats it.

`unplug_match` (per attached logical device, g:2504-2516):

```
unplug_result = false;                      // inconclusive unless the SDK answers
if (private_data->is_usb) {
	pthread_mutex_lock(&sbig_mutex);
	QueryUSBResults2 usb = { 0 };
	if (sbig_global_handle_locked() && sbig_cmd(CC_QUERY_USB2, NULL, &usb) == CE_NO_ERROR) {
		int index = private_data->device_type - DEV_USB1;
		unplug_result = index < 0 || index >= 8 || !usb.usbInfo[index].cameraFound;
	}
	pthread_mutex_unlock(&sbig_mutex);
}
```

No `unplug` block is needed: buffers are released in `on_disconnect`, the handle by `sbig_close()`
when the last logical device disconnects during the generated detach.

### 3.5 on_init / on_shutdown

`on_init` (before `driver_queue` exists):
1. If `global_handle == INVALID_HANDLE_VALUE` (an earlier INIT that failed after `on_init` keeps it
   open, see R6): lock, CC_OPEN_DRIVER, CC_GET_DRIVER_HANDLE, CC_GET_DRIVER_INFO log, unlock
   (c:2963-2979). On CC_OPEN_DRIVER failure: `last_action = INDIGO_DRIVER_SHUTDOWN; return INDIGO_FAILED;`
   (as c:2964-2966; same pattern as `indigo_ccd_qhy2.driver` on_init).
2. If `eth_device == NULL`: allocate it from `eth_template` and attach (c:2981-2983).

`on_shutdown` (after USB devices are detached and `driver_queue` is deleted, g:2812-2832):
1. If `eth_device` is connected: `sbig_eth_remove_cameras()` (section 6), which detaches the network
   logical devices; their generated detach disconnects connected ones synchronously.
2. Detach and free `eth_device`.
3. Lock, SET_HANDLE(global), CC_CLOSE_DRIVER, unlock; `global_handle = INVALID_HANDLE_VALUE`
   (c:3008-3016).

### 3.6 Device blocks

Order: `imager_ccd` (master), `guider`, `guider_ccd`, `wheel`, `ao` (the original attach order,
c:2643-2706, 2392-2504).

| Block | name / name_value | attach_if |
| --- | --- | --- |
| `ccd { id = imager_ccd; }` | `name = "%s"` (plug `name`) | - |
| `guider` | `"%s (guider)"`, `private_data->guider_name` | `imager_ccd_attached` |
| `ccd { id = guider_ccd; }` | `"%s (guider CCD)"`, `private_data->guider_ccd_name` | `imager_ccd_attached && private_data->has_tracking_ccd` |
| `wheel` | `"%s (wheel)"`, `private_data->wheel_name` | `imager_ccd_attached` |
| `ao` | `"%s (AO)"`, `private_data->ao_name` | `imager_ccd_attached` |

`attach_if = imager_ccd_attached` on the "always attached" devices is required: without it a failed
master attach still attaches the slaves with a freed master (g:2412-2441); the atik driver does the
same (`indigo_ccd_atik.driver:655, 755`).

#### imager_ccd

- `on_attach`: `INFO_PROPERTY->count = 8` (c:1051); `PRIVATE_DATA->ccd[SBIG_IMAGING].device = device`.
- `on_detach`: clear `ccd[SBIG_IMAGING].device`.
- `on_connect` (locks the master device around the body, as atik `on_connect`): `sbig_ccd_connect(device, SBIG_IMAGING)`:
  lock + SET_HANDLE; GET_CCD_INFO IMAGING, EXTENDED, EXTENDED3, EXTENDED2_IMAGING; QUERY_TEMPERATURE_STATUS;
  unlock (same order as c:1143-1243). A failed IMAGING request sets `connection_result = false`
  (fixes D16); the other requests stay diagnostic as today. Then the property set-up of c:1161-1250
  (CCD_INFO, FRAME maxima, pixel sizes from BCD, FW revision, model, serial, BPP 16, bins and modes
  RAW 16, temperature range, cooler state, target = measured), `X_SBIG_ABG_STATE_PROPERTY->hidden =
  info2.imagingABG != ABG_PRESENT` (fixes D13), buffer allocation (failure:
  `connection_result = false`).
- `on_disconnect` (master lock): if `phase != IDLE`: `sbig_ccd_end_exposure()` (END_EXPOSURE, D19);
  `phase = IDLE`; free the buffer (c:1373-1376).
- `on_timer`: imager temperature poll (section 5.2), reschedules itself with
  `indigo_execute_handler_in(device, TEMP_CHECK_TIME, imager_ccd_timer_callback)`.
- Properties:

| Property | Attributes | on_change |
| --- | --- | --- |
| inherited `CCD_MODE`, `CCD_INFO`, `CCD_COOLER_POWER` (perm RO) | visible | - (no branch) |
| inherited `CCD_EXPOSURE` | | starts the exposure, schedules `ccd_exposure_finalizer` (5.1) |
| inherited `CCD_ABORT_EXPOSURE` | urgent (generated) | `sbig_ccd_abort()` (5.1) |
| inherited `CCD_BIN` | `perm = INDIGO_RW_PERM`; `on_change_request` saves the previous bins in `ccd[c]` | entangle X/Y as c:1435-1447, then the base CCD_MODE synchronisation of `indigo_ccd_driver.c:695-707` |
| inherited `CCD_FRAME` | | rules of c:1472-1494 |
| inherited `CCD_COOLER` | `on_change_request { CCD_COOLER_PROPERTY->state = INDIGO_OK_STATE; }` | `CCD_COOLER_PROPERTY->state = INDIGO_BUSY_STATE;` (applied by the next poll, c:1449-1455, 863-866, 1009-1012) |
| inherited `CCD_TEMPERATURE` | `preserve_values = true`; `on_change_request` resets OK (atik pattern) | `target_temperature = target; state BUSY; indigo_send_message(...)` with the texts of c:1464-1466 |
| `switch X_SBIG_FREEZE_TEC` | group `CCD_ADVANCED_GROUP`, label "Freeze TEC during readout", one-of-many, persistent; items `X_SBIG_FREEZE_TEC_ENABLED` "Enabled" false, `X_SBIG_FREEZE_TEC_DISABLED` "Disabled" true | `{ }` |
| `switch X_SBIG_ABG_STATE` | group `CCD_ADVANCED_GROUP`, label "ABG State", one-of-many, persistent, `hidden = true` until connect; items `X_SBIG_ABG_LOW` "Clock Low, No ABG" true, `X_SBIG_ABG_CLK_LOW`, `X_SBIG_ABG_CLK_MED`, `X_SBIG_ABG_CLK_HI` | `{ }` |

#### guider_ccd

Same structure with index `SBIG_TRACKING`: `on_connect` GET_CCD_INFO TRACKING (required) and
EXTENDED2_TRACKING, QUERY_TEMPERATURE_STATUS (c:1264-1345); CCD_COOLER and CCD_COOLER_POWER not
declared (stay hidden, c:1261, 1347); `inherited CCD_TEMPERATURE { perm = INDIGO_RO_PERM; }`;
`on_timer` = tracking temperature poll (c:1021-1044). No X_SBIG properties (c:467-473).

#### guider

- `on_connect`: `relay_map = 0`. No SDK call (c:1698-1702).
- `on_disconnect` (master lock): if `relay_map != 0`: relays off (D18).
- `code`: `guider_ra_finalizer`, `guider_dec_finalizer` (5.4).
- `inherited GUIDER_GUIDE_RA` / `GUIDER_GUIDE_DEC`: `accept_while_busy = true` (replacement, as
  atik), `on_change` per 5.4.

#### wheel

- `switch X_SBIG_WHEEL_MODEL`: group `WHEEL_MAIN_GROUP`, label "Filter wheel model", one-of-many,
  `always_defined = true`, `persistent = true`, items `X_SBIG_WHEEL_MODEL_AUTO` "Auto" true,
  `X_SBIG_WHEEL_MODEL_CFW6A` "CFW-6A", `X_SBIG_WHEEL_MODEL_CFW8` "CFW-8"; `on_change { }` plus the
  connected-state policy of Q5.
- `on_connect` (master lock): section 5.5. `connection_result = false` on every failure, after
  CFWC_CLOSE_DEVICE of an opened CFW (c:2037-2038, 2055-2056).
- `on_disconnect` (master lock): SET_HANDLE, CFWC_CLOSE_DEVICE (c:2081-2094); `fw_open = false`.
- `on_timer`: schedules `wheel_move_finalizer` in `SBIG_WHEEL_POLL` once (the 0.5 s first query of
  c:2070); no periodic poll (the original has none).
- `inherited WHEEL_SLOT`: `on_change` per 5.5; optional `reject_change` while BUSY (Q6).

#### ao

- `on_attach`: `inherited AO_GUIDE_DEC { hidden = true; }`, `inherited AO_GUIDE_RA { hidden = true; }`
  (c:2185-2186).
- `number AO_ABS_GUIDE_DEC`: `name = AO_ABS_GUIDE_DEC_PROPERTY_NAME; group = AO_MAIN_GROUP;
  label = "DEC guiding";` items `AO_ABS_GUIDE_NORTH` / `AO_ABS_GUIDE_SOUTH` with the framework item
  names, 0..100, step 0 (c:2188-2193); `AO_ABS_GUIDE_RA` likewise (c:2195-2200). Defined while
  connected (c:2207-2213, 2254-2262).
- `on_connect`: `ao_x_deflection = ao_y_deflection = 0` (plug did this, c:2496); SDK calls per Q4.
- `on_change` of both ABS properties and `inherited AO_RESET`: section 5.6.

## 4. Low-level SDK layer

### 4.1 Lock

- One plain mutex `sbig_mutex` protects "set handle + command sequence". The granularity is exactly
  the original one, so the SDK trace stays comparable: each original `pthread_mutex_lock(&driver_mutex)`
  section (c:526-563, 576-656, 664-697, 715-807, 814-835, 847-868, 880-897, 1026-1040, 1138-1256,
  1259-1354, 1629-1646, 1666-1683, 1743-1757, 1775-1789, 1955-1974, 2008-2069, 2080-2094, 2133-2157,
  2221-2231, 2240-2248, 2580-2715, 2721-2731) becomes one locked section of the same commands.
  Additionally locked: the AO commands (c:2287-2320, unlocked today, D6).
- Locked sections never call `indigo_update_property`, attach/detach, queue functions or another
  locking helper. Helpers that run inside a section have the suffix `_locked`.
- Lock order: `driver_queue_mutex` (driver-queue task) -> master `device_mutex` (device-queue task or
  explicit `indigo_lock_master_device` in on_connect/on_disconnect) -> `sbig_mutex`. Nothing takes
  them in another order.
- `sbig_error_string()` (static buffers, c:199-210) is called only inside locked sections; its text
  is copied into the log line there.

### 4.2 Handles and open/close contract

- `global_handle`: opened in `on_init`, closed in `on_shutdown`; used only in `plug`,
  `unplug_match` and the Ethernet probe. `sbig_global_handle_locked()` = SET_HANDLE(global) with the
  reopen fallback of c:2581-2599 (OPEN_DRIVER + GET_DRIVER_HANDLE on CE_DRIVER_NOT_OPEN or
  CE_BAD_PARAMETER).
- Per camera `PRIVATE_DATA->handle`:
  - `static bool sbig_open(indigo_device *device)`: lock; SET_HANDLE(INVALID), OPEN_DRIVER,
    GET_DRIVER_HANDLE; OPEN_DEVICE(device_type, ip_address); ESTABLISH_LINK; unlock. Returns true with
    the handle open and linked, or false after releasing everything this attempt acquired: on
    OPEN_DEVICE or ESTABLISH_LINK failure CLOSE_DEVICE (kludge, c:541) and SET_HANDLE + CLOSE_DRIVER;
    on GET_DRIVER_HANDLE failure CLOSE_DRIVER of the just opened driver (fixes D17); handle =
    INVALID. Same order as c:231-252, 520-565.
  - `static void sbig_close(indigo_device *device)`: lock; SET_HANDLE(h), CLOSE_DEVICE,
    SET_HANDLE(h), CLOSE_DRIVER; handle = INVALID; unlock (c:873-898, 255-269).
  - The generated `count` replaces `count_open` one to one: open on 0 -> 1, close on 1 -> 0; a failed
    `on_connect` releases its count (g:1827-1830). `DEVICE_CONNECTED` gp bits (c:106-116) are not
    needed: the generated handler is only reached on a real state change
    (`indigo_ignore_connection_change`).
  - All connection handlers run on `driver_queue` (USB and network cameras alike), so `count` has a
    single owner (`DRIVER_GENERATOR_MIGRATION.md:512`).
- `static short sbig_begin(indigo_device *device)`: lock + SET_HANDLE(PRIVATE_DATA->handle); on
  failure logs as c:580 and unlocks. `static void sbig_end(void)` unlocks.

## 5. State machines

### 5.1 Exposure, readout, abort, interlock, TEC freeze

`ccd[c].phase`: `IDLE`, `WAIT_TRACKER` (imager only), `EXPOSING`.

CCD_EXPOSURE `on_change` (both CCD blocks, `c` from the block):

```
indigo_use_shortest_exposure_if_bias(device);
if (sbig_exposure_start(device, c)) {            // returns false on failure, publishes nothing
	indigo_execute_handler_in(device, <delay>, ccd_exposure_finalizer);
} else {
	indigo_ccd_failure_cleanup(device);
	CCD_EXPOSURE_PROPERTY->state = INDIGO_ALERT_STATE;
	indigo_update_property(device, CCD_EXPOSURE_PROPERTY, "Exposure failed.");
}
```

`sbig_exposure_start(device, c)`: snapshot geometry and bins into `ccd[c]` (fixes D21), binning mode
(c:479-494; failure -> false), shutter (dark, dark flat, bias -> SC_CLOSE_SHUTTER), then under
`sbig_begin`:
- imager: ABG from the X_SBIG_ABG_STATE items (c:1512-1522), QUERY_COMMAND_STATUS(START_EXPOSURE2);
  `status == 8` -> `phase = WAIT_TRACKER`, `indigo_ccd_suspend_countdown`, end, return true with
  delay `SBIG_TRACKER_WAIT_POLL` (replaces the sleep loop under the mutex, c:612-620).
- tracking: ABG_LOW7, `CCD_EXT_TRACKING` when `info4.capabilitiesBits & CB_CCD_EXT_TRACKER_YES` else
  `CCD_TRACKING` (c:623-626); QUERY status; `status & 2` -> SC_LEAVE_SHUTTER (c:636-638).
- START_EXPOSURE2 with `exposureTime = floor(t * 100 + 0.5)`, `left/top/width/height` in binned
  pixels (c:641-649). Failure -> false.
- Success: `phase = EXPOSING`, `started = now`, `duration = t`, `complete_deadline = now + t +
  SBIG_COMPLETE_TIMEOUT`, `no_check_from = started + max(0, t - SBIG_PRE_READOUT)`,
  `indigo_ccd_exposure_setup(device)` (shared countdown and IMAGE / IMAGE_FILE BUSY, replaces
  c:1099-1106 and the base call reached by falling through at c:1585); delay = t.

`ccd_exposure_finalizer(device)` (shared, both CCDs; runs on the master queue with the master mutex):
- `if (!IS_CONNECTED || phase == IDLE) return;` (stale run after abort or disconnect).
- `WAIT_TRACKER`: begin; QUERY status; still 8 -> end, reschedule `SBIG_TRACKER_WAIT_POLL`; else
  `indigo_ccd_resume_countdown`, START_EXPOSURE2 as above in the same section (c:618-656), end,
  schedule at t. Failure -> ALERT as in `on_change`.
- `EXPOSING`, before the deadline: begin; QUERY status; `(status & mask) != mask` -> end,
  reschedule `SBIG_COMPLETE_POLL` (c:708-710).
- `EXPOSING`, deadline passed without completion: END_EXPOSURE, `phase = IDLE`, ALERT
  "Exposure did not complete in time" (fixes D5; the original logged nothing and read out anyway).
- complete: publish `CCD_EXPOSURE_ITEM->number.value = 0` BUSY (c:932-933), set
  `indigo_set_handler_max_run_time(0)`, then one locked readout section with exactly the original
  sequence (c:715-807): SET_HANDLE; imager and X_SBIG_FREEZE_TEC enabled -> `sbig_freeze_tec_locked(true)`
  (QUERY_TEMPERATURE_STATUS, SET_TEMPERATURE_REGULATION2 FREEZE if the cooler is on, c:348-364);
  tracking -> QUERY status, `status & 2` -> `END_SKIP_DELAY` (c:753-765); END_EXPOSURE (error logged,
  continue); START_READOUT; READOUT_LINE for every line (errors logged, all lines read, result ALERT,
  D15); END_READOUT; imager -> `sbig_freeze_tec_locked(false)` always, also after a failed
  START_READOUT / END_READOUT (fixes D14; the original unfreezes on success only, c:803-805, and its
  unfreeze runs whatever X_SBIG_FREEZE_TEC is, which is kept). Then `phase = IDLE` and
  `indigo_process_image()` with the snapshot geometry and the Bayer keywords (fixed array of four
  entries: BAYERPAT, XBAYROFF, YBAYROFF, terminator, local to the call; D3), EXPOSURE OK; failure:
  `indigo_ccd_failure_cleanup`, ALERT "Exposure failed" (c:951-957).

The handler suppresses the generated prologue and epilogue (its text contains `_finalizer`, g:1903),
so it publishes BUSY/OK/ALERT itself; the BUSY of the request is published by the generated change
branch.

CCD_ABORT_EXPOSURE `on_change` (urgent; contains `_finalizer`, so self-publishing):

```
indigo_cancel_pending_handler(device, <id>_ccd_exposure_handler);
indigo_cancel_pending_handler(device, ccd_exposure_finalizer);
sbig_ccd_abort(device, c);       // if phase != IDLE and START_EXPOSURE2 was sent: begin, END_EXPOSURE (c:812-839), end; phase = IDLE
indigo_ccd_abort_exposure_cleanup(device);   // the original public result: EXPOSURE ALERT, ABORT OK, or ABORT ALERT when idle (indigo_ccd_driver.c:517-541)
```

Cancelling both callbacks fixes D12 (a re-exposure read out at the stale deadline) and covers the
urgent abort overtaking a queued start (`DRIVER_GENERATOR_MIGRATION.md:520-522`). A readout that is
already running cannot be interrupted; the abort then finds `phase == IDLE` and EXPOSURE OK and ends
ALERT exactly like an abort while idle.

Disconnect: the generated handler cancels pending handlers (g:1837), then `on_disconnect` takes the
master lock (waits for a running finalizer), sends END_EXPOSURE if `phase != IDLE` (D19), sets IDLE
and frees the buffer. A finalizer that rescheduled itself between the cancellation and the lock
returns at its `phase == IDLE` guard, so no SDK call follows the close.

### 5.2 Temperature polling, suppression, cooler

`imager_ccd.on_timer` every `TEMP_CHECK_TIME`:
- suppressed while either CCD is `EXPOSING` with `now >= no_check_from` or `WAIT_TRACKER` is not
  suppressed (equivalent of the original flags set 4 s before readout, c:977-984, 1114-1119, cleared
  after readout/abort, c:959-963, 824-828). The original condition
  `!imager_no_check || !guider_no_check` (c:993, 1025) suppresses only when both CCDs are in that window
  (D11); the design suppresses when either is (fix, intentional trace difference T-D11).
- not suppressed: one locked section SET_HANDLE, QUERY_TEMPERATURE_STATUS(ADVANCED2), and
  SET_TEMPERATURE_REGULATION2 when the cooler switch or the setpoint differs (c:842-870); then the
  states of c:995-1015 (TEMPERATURE BUSY outside 0.5 C while the cooler is on, COOLER_POWER OK,
  CCD_COOLER BUSY -> OK; ALERT for TEMPERATURE and COOLER_POWER on a failed query).
- `guider_ccd.on_timer`: QUERY_TEMPERATURE_STATUS only, the imaging CCD temperature
  (`imagingCCDTemperature`, c:330, 1035), same suppression.

### 5.3 Shutter interlock summary

Kept unchanged: imager start waits while `status == 8`; tracking start uses SC_LEAVE_SHUTTER and
tracking readout END_SKIP_DELAY while `status & 2`. The only change is that the wait releases the lock
between polls, so a tracking readout of the same camera or any work of another camera can run during
the wait (in the original it waited with the global mutex held, blocking every camera).

### 5.4 Guide pulses

`on_change` of GUIDER_GUIDE_DEC (RA symmetric with EAST/WEST, `RELAY_EAST | RELAY_WEST`):

```
indigo_cancel_pending_handler(device, guider_dec_finalizer);
int duration = NORTH > 0 ? NORTH : SOUTH;
unsigned short bit = NORTH > 0 ? RELAY_NORTH : SOUTH > 0 ? RELAY_SOUTH : 0;
if (sbig_relays_update(device, RELAY_NORTH | RELAY_SOUTH, bit)) {   // locked: SET_HANDLE, QUERY_COMMAND_STATUS(ACTIVATE_RELAY), SET_HANDLE, ACTIVATE_RELAY
	if (bit) { state BUSY; indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_TIME, duration / 1000.0, guider_dec_finalizer); }
	else { NORTH = SOUTH = 0; state OK; }
} else { NORTH = SOUTH = 0; state ALERT; }
indigo_update_property(device, GUIDER_GUIDE_DEC_PROPERTY, NULL);
```

- `sbig_relays_update(clear, set)` keeps the original read-modify-write (c:367-434): read the relay
  map from the SDK, `map = (map & ~clear) | set`, activate every set bit for `RELAY_MAX_PULSE`; it
  clears the axis before setting the new direction, so a reversed request no longer energises both
  directions (D24) and a zero request turns the axis off instead of leaving it BUSY (D10).
- `guider_dec_finalizer`: `sbig_relays_update(RELAY_NORTH | RELAY_SOUTH, 0)` (c:1658-1692 with the
  correct timer, D4), items 0, OK or ALERT, update. With handler queues there is no timer pointer to
  confuse.
- Pulses, AO commands, exposures and wheel moves of one camera share the master queue; a pulse
  requested during a readout starts after the readout, exactly when the original's relay command
  obtained `driver_mutex` (risk R2).
- Opposed items: the original takes NORTH (EAST) first when both are non-zero (c:1741-1758); kept.

### 5.5 Filter wheel

Connect with model Auto (5.5 is a compatibility-ordered merge of the plug probe c:2510-2533 and the
connect sequence c:2009-2066):

1. Lock, SET_HANDLE; CFW(OPEN_DEVICE, CFWSEL_AUTO); CFW(GET_INFO, CFWG_FIRMWARE_VERSION) -> model
   `cfwModel`, positions `cfwResult2`; CFW(CLOSE_DEVICE). A failure of OPEN or GET_INFO, a model
   outside `cfw_type[]`, or CFW-8/CFW-6A (not auto-detectable, c:2522-2527) -> "No filter wheel
   found" ALERT. Results are never read after a failed call (D2).
2. CFW(OPEN_DEVICE, model) (c:2017-2030); CFW(QUERY) (c:2033-2044); position 0 -> CFW(GOTO 1) and
   position 1 (c:2046-2065); unlock.
3. `WHEEL_SLOT_ITEM->number.max = WHEEL_SLOT_NAME_PROPERTY->count = WHEEL_SLOT_OFFSET_PROPERTY->count
   = fw_count` (c:2032).

With CFW-6A / CFW-8 selected, step 1 is skipped and `fw_model` / `fw_count` are CFWSEL_CFW6A / 6 and
CFWSEL_CFW8 / 5 (c:1543-1553). The CFW-6A Goto parameter question (the manual asks for a pulse width
in `cfwParam1`, pdf p.24, the driver passes the slot) is recorded as hardware gap H5, not changed.

WHEEL_SLOT `on_change` (references `wheel_move_finalizer`):
- target equal to `fw_current_slot` -> OK (c:2124-2125);
- else `fw_target_slot = target`, value = current slot, locked SET_HANDLE + CFW(GOTO), BUSY and
  `indigo_execute_handler_in(device, SBIG_WHEEL_POLL, wheel_move_finalizer)`; GOTO failure ALERT
  (c:2126-2158). The framework already validates the range (c:2122-2123 duplicate it; dropped).
- `wheel_move_finalizer`: locked SET_HANDLE + CFW(QUERY); failure -> ALERT (fixes D20, the original
  returned leaving BUSY, c:1968-1973); idle with position 0 -> target (c:1979-1982); busy ->
  reschedule 0.5 s; publish. No timeout today; a bounded timeout is proposed in Q6.

### 5.6 AO

- `AO_ABS_GUIDE_DEC` / `RA` `on_change`: the computation of c:2284-2312 unchanged; the CC_AO_TIP_TILT
  call (c:437-451, deflection 0..4095) runs inside `sbig_begin`/`sbig_end` (fixes D6) on the queue
  (fixes D7 for AO); items cleared; ALERT on failure (generated OK prologue and final update).
- `AO_RESET` `on_change`: locked CC_AO_CENTER when CENTER or UNJAM; deflections 0; both ABS
  properties OK and updated; items cleared; ALERT on failure (c:2316-2330).
- Hardware absent: commands go to the SDK unchanged; an AO-8/AOL error ends the request ALERT, an
  absent AO-7 cannot be detected by the SDK (pdf p.45 5.5). Connect policy: Q4.

## 6. Ethernet pseudo device and network camera lifecycle

All of it lives in the shared code block.

- `eth_template = INDIGO_DEVICE_INITIALIZER("SBIG Ethernet Device", eth_attach, indigo_device_enumerate_properties, eth_change_property, NULL, eth_detach)` (c:2933-2940).
- `eth_attach`: as c:1847-1864 (INFO count 2, DEVICE_PORT visible with default "192.168.0.100" and
  the labels, DEVICE_PORTS hidden).
- `eth_change_property` CONNECTION: if `driver_queue == NULL` (before INIT finished or after
  SHUTDOWN deleted it) publish CONNECTION ALERT "Driver is not running" and return; otherwise
  `INDIGO_PROCESS_QUEUED_CONNECT(driver_queue, &driver_queue_mutex, eth_connection_handler)`. Running
  on `driver_queue` serialises the network camera with USB plug/unplug and with every connection
  handler (the original ran it on a timer thread under the recursive mutex, c:1867-1905).
- `eth_connection_handler` connect:
  1. BUSY message "Connecting to %s. This may take several minutes." (c:1873-1874);
     `indigo_set_handler_max_run_time(0)`.
  2. Copy DEVICE_PORT into a local `char host[INDIGO_VALUE_SIZE]`, `indigo_resolve_host(host, &family)`
     (`indigo_uni_io.c:2958`), require `AF_INET`, parse the dotted string into
     `a << 24 | b << 16 | c << 8 | d` (the value c:1836 computes from `s_addr`).
  3. Locked: `sbig_global_handle_locked()` and `sbig_probe_locked(private_data, DEV_ETH, ip, "%s", "NET")`
     (same probe as USB).
  4. Allocate one `sbig_private_data`, create the logical devices from the templates in the plug
     order, each `master_device = imager`, each name from the probe, attach each into
     `eth_devices[]`; the tracking CCD only when `has_tracking_ccd`. Any attach failure detaches the
     already attached ones in reverse order and frees everything (fixes D9 for the network path).
  5. OK and CONNECTED; failure: ALERT "Connecting to %s failed." (c:1888) and DISCONNECTED.
- disconnect (`sbig_eth_remove_cameras()`): for every `eth_devices[]` entry from the last to the
  first: `indigo_detach_device` (the generated detach disconnects a connected logical device
  synchronously, which closes the handle on the last one), free, NULL; then free the CCD buffers and
  the private data once. Detaching slaves before the master keeps `master_device` valid.
- One network camera at a time: a second connect is impossible while the pseudo device is connected
  (the CONNECTION change is ignored), as today.
- Shutdown while connected: `on_shutdown` (3.5) disconnects and detaches the network cameras even if
  one of them is connected; see Q1, the generator cannot refuse SHUTDOWN for them.
- Names: probe names with suffix `NET` through `indigo_make_name_unique`, which adds " #NET" only when
  the plain name is taken (`indigo_bus.c:2848-2904`), e.g. by a USB camera of the same model.

## 7. Property and repository changes

| Old | New |
| --- | --- |
| `SBIG_FREEZE_TEC` items `SBIG_FREEZE_TEC_ENABLED`, `SBIG_FREEZE_TEC_DISABLED` | `X_SBIG_FREEZE_TEC` items `X_SBIG_FREEZE_TEC_ENABLED`, `X_SBIG_FREEZE_TEC_DISABLED` |
| `SBIG_ABG_STATE` items `SBIG_ABG_LOW`, `SBIG_ABG_CLK_LOW`, `SBIG_ABG_CLK_MED`, `SBIG_ABG_CLK_LOW_HI` (typo, c:1073) | `X_SBIG_ABG_STATE` items `X_SBIG_ABG_LOW`, `X_SBIG_ABG_CLK_LOW`, `X_SBIG_ABG_CLK_MED`, `X_SBIG_ABG_CLK_HI` |
| `SBIG_ADD_WHEEL` (CCD, items `SBIG_CFW6A`, `SBIG_CFW8`) | removed; `X_SBIG_WHEEL_MODEL` on the wheel (items `X_SBIG_WHEEL_MODEL_AUTO`, `X_SBIG_WHEEL_MODEL_CFW6A`, `X_SBIG_WHEEL_MODEL_CFW8`) |
| `SBIG_ADD_AO` (CCD, item `SBIG_AO`) | removed; AO always attached |
| wheel device name `<camera> (<cfw type>)` (c:2415) | `<camera> (wheel)` (Q3) |

Old names are not aliases. Files to edit (lists only; README text is shown to the owner before it is
committed):

- `indigo_drivers/ccd_sbig/`: new `indigo_ccd_sbig.driver`; regenerated `indigo_ccd_sbig.c`, `.h`,
  `_main.c`; `README.md` Notes "Legacy Filter wheels" and "AO-7" rewritten, proposed text:
  - Legacy filter wheels: "Every camera has a filter wheel device. With `X_SBIG_WHEEL_MODEL` set to
    Auto the wheel is detected when the wheel device connects, and the connection fails when no wheel
    answers. CFW-8 and CFW-6A cannot be detected; select them in `X_SBIG_WHEEL_MODEL` before
    connecting the wheel device."
  - AO-7: "Every camera has an AO device. AO-8 and later are detected by the SBIG library; AO-7 cannot
    be detected, so the AO device accepts commands whether an AO is attached or not."
  - and later the `## Testing` record written by `tools/run_driver_test.py`.
- `indigo_docs/PROPERTIES.md` section `### ccd_sbig` (lines 1133-1141): custom properties, items,
  persistence, `INFO` count 8, CCD_FRAME rules (8/2 alignment, 64 binned pixels minimum), the wheel
  model, the always present wheel and AO, `WHEEL_SLOT_NAME`/`WHEEL_SLOT_OFFSET` counts, the bogus
  `SBIG_ABG` entry removed, Source -> the `.driver` file.
- `MIGRATION_STATUS.md` row 69: API 3️⃣, Windows ❌ No (unchanged), Generator ✅ Yes, Async ✅ Yes,
  Retested ✅ Sim, tests `<fake-SDK cases> / 0`; Comment untouched.
- `indigo.xcodeproj/project.pbxproj`: `indigo_ccd_sbig.driver` in group `ccd_sbig` (lines
  14310-14320); new test sources/headers in their test groups.
- `indigo_test/Makefile`: rules of section 9; `indigo_test/integration/test_ccd_sbig_sdk.c` rewritten;
  new fake header and driver wrapper; EthSim suite (section 10).
- Factory-artifact commit: root `AGENTS.md` Scope and `indigo_drivers/AGENTS.md:5` without
  `ccd_sbig`; if approved (Q8) an EthSim paragraph in `indigo_drivers/AGENTS.md`.
- `CHANGELOG.md`: not edited (release time); the ticket keeps the user-visible change list (Q10).

## 8. Defects

Verified against the source. "Audit" = found by reading, "repro" = reproducer planned in the fake
SDK against the original driver. Reproducers of memory errors run in the sanitizer build
`test_ccd_sbig_sdk_sanitize`; those that hang or crash the original run in a forked child with a
timeout and are recorded as expected baseline failures.

| ID | Defect (confirmed unless noted) | Evidence | Reproducer | Fix |
| --- | --- | --- | --- | --- |
| D1 | `usb_to_index()` returns `DEV_USB1 - type`: -1 for the 2nd camera; `remove_usb_devices()` writes `pds[-1]` at shutdown; names get suffix "#-1" | c:2362-2364, 2875, 2404, 2483, 2654 | two USB cameras of one model: name, ASan stack underflow at SHUTDOWN | index = type - DEV_USB1; generated unplug frees private data |
| D2 | uninitialised `CFWResults` passed to `plug_wheel()` when CFWC_OPEN_DEVICE fails; `camera_type[]` (NO_CAMERA = 0xFFFF, h:401) and `cfw_type[]` unchecked | c:2514-2538, 2633, 2415 | fake fills result structs with a poison pattern on injected failures (oracle for "no use of invalid outputs"); cameraType 0xFFFF, cfwModel 30: ASan | probe removed from plug; range-checked accessors; results read only after success |
| D3 | Bayer keywords: array of two, indexes 1 and 2 written; XBAYROFF/YBAYROFF never emitted, index 2 out of bounds | c:916-919, 941-943 | colour camera (`ccdBits` 1), odd ROI: FITS keywords; ASan | four-entry local array |
| D4 | `guider_timer_callback_dec` clears `guider_timer_ra` | c:1668 | RA 500 ms, DEC 100 ms, RA replacement 1000 ms at 200 ms: replacement ends at about 500 ms (relay OFF edge) | finalizers, no timer pointers |
| D5 | exposure-complete timeout never reported (`wait_cycles` is -1 after the loop), readout continues | c:704-713 | fake never completes: original publishes OK after about 12 s | ALERT, END_EXPOSURE, no readout |
| D6 | AO commands without SET_HANDLE and lock | c:437-461, 2287-2320 | two cameras, AO of camera A after camera B's last command: tip-tilt reaches B | locked section with the camera handle |
| D7 | SDK calls on the bus thread: abort, relays, CFWC_GOTO, AO; also attach/detach with SDK calls from SBIG_ADD_* | c:1425, 1743-1790, 2133-2157, 2287-2320, 1532-1573 | fake records SDK calls made on the client request thread | all SDK work on queues |
| D8 | wheel and AO connect error paths return with CONNECTION BUSY (final update skipped) and `count_open` held; the final `state = OK` turns a failed open into OK; the wheel disconnect error path returns BUSY too | c:2009-2062, 2081-2087, 2100, 2222-2228, 2241-2247, 2263 | inject OPEN_DRIVER / CFWC_OPEN_DEVICE / SET_HANDLE failures: CONNECTION BUSY or OK instead of ALERT; camera never closed after all siblings disconnect | generated fallible connect |
| D9 | `plug_device()` partial failures leave attached logical devices (orphans) and, at c:2673, the device open on the global handle; queued connect timers (c:1409, 1735, 2117, 2280) are not cancelled before hot-unplug frees the private data (c:2839-2849); `remove_eth_devices()` stops at `MAX_DEVICES - 1` (c:2902), so a network camera in the last slot is never detached while its private data is freed; "frees only one private data" matters only after an earlier partial failure left a second set (corrected statement) | c:2669-2711, 2839-2849, 2898-2926 | plug cameras until slots run out mid-camera; network camera in slot 31 with ASan | 5-slot reservation, `attach_if` on the master, transactional network attach, queues |
| D10 | a zero guide request during a pulse cancels the completion timer but leaves the relay on (up to 50 s) and the property BUSY forever (new) | c:1740-1767 | NORTH 2000 ms, zero request at 100 ms | zero request turns the axis off, OK |
| D11 | temperature-poll suppression uses `||`: it suppresses only when both CCDs are near readout (new) | c:993, 1025 | 6 s imaging exposure: QUERY_TEMPERATURE_STATUS in the last 4 s | either CCD suppresses |
| D12 | abort does not cancel the readout timer; an exposure restarted before the old deadline is read out by the stale timer and, after the 12 s wait, before it completes (new) | c:1423-1432, 1109-1120, 926-958 | 3 s exposure aborted at 0.5 s, 20 s exposure at 1 s: image after about 15 s | cancel start and finalizer |
| D13 | X_SBIG_ABG_STATE (today SBIG_ABG_STATE) is never published: hidden is computed at attach from zeroed info and never recomputed (new) | c:1067-1068, 1173-1177, `indigo_bus.h:1043-1048` | ABG camera: property not defined after connect | hidden from CCD_INFO_EXTENDED at connect |
| D14 | a failed START_READOUT or END_READOUT returns before the unfreeze, leaving the TEC frozen (new) | c:772-777, 795-805 | freeze enabled, cooler on, END_READOUT fails: no UNFREEZE | unfreeze on every path |
| D15 | READOUT_LINE errors are logged and the image is published OK (new) | c:785-790 | fail one line: EXPOSURE OK | ALERT after the full sequence |
| D16 | connect ignores CC_GET_CCD_INFO failures and publishes zero geometry (new) | c:1149-1152, 1270-1273 | fail IMAGING request: CONNECTION OK with WIDTH 0 | connect fails, rollback |
| D17 | GET_DRIVER_HANDLE failure after OPEN_DRIVER leaks the opened driver (new) | c:245-252, 532-538 | fail GET_DRIVER_HANDLE: no CLOSE_DRIVER | CLOSE_DRIVER on that path |
| D18 | disconnecting the guider during a pulse leaves the relay energised while a sibling keeps the camera open (new) | c:1708-1715 | pulse 5 s, disconnect guider, CCD stays connected: no relay-off | relays off in on_disconnect |
| D19 | disconnecting a CCD during an exposure leaves it running in the camera; with the other CCD still connected the interlock then keeps SC_LEAVE_SHUTTER / END_SKIP_DELAY (new) | c:1364-1391, 636-638 | disconnect imager mid-exposure, tracking CCD dark frame: SC_LEAVE_SHUTTER | END_EXPOSURE in on_disconnect |
| D20 | a failed CFWC_QUERY during a move leaves WHEEL_SLOT BUSY forever (new) | c:1968-1973 | fail QUERY after GOTO | ALERT |
| D21 | the image dimensions are taken from CCD_FRAME/CCD_BIN at readout, not from the exposure (FIXME in the source) (new) | c:948-950 | change CCD_FRAME during an exposure: published size differs from the payload read | geometry snapshot |
| D22 | hot-unplug of any camera whose first slot index differs from its USB index loops forever on the libusb thread: `find_unplugged_device()` returns a slot, the caller converts it as a USB index (new) | c:2764-2791, 2820-2821 | two cameras, unplug the second (child process, timeout) | generated unplug with SDK presence |
| D23 | a failed relay command still publishes BUSY and arms the timer (new) | c:1744-1747 | fail ACTIVATE_RELAY | ALERT |
| D24 | a request for the opposite direction while a pulse runs ORs the new relay into the map without clearing the old one, so both directions are energised (new) | c:423-434, 1744, 1753 | NORTH 1000 ms, SOUTH 200 ms at 100 ms: ACTIVATE_RELAY with tYMinus and tYPlus both set | axis cleared before the new direction |

All brief-listed defects were confirmed; D2's uninitialised read is not observable without the
poison oracle (stack content is nondeterministic), and D9's "frees only one private data" is
qualified as stated.

## 9. Fake SDK and test design

### 9.1 Build

- `indigo_test/integration/ccd_sbig_fake_sdk.h`: the fake (`SBIGUnivDrvCommand` defined by the test;
  the real library is not linked).
- `indigo_test/integration/ccd_sbig_sdk_driver.c`: wrapper TU that includes the INDIGO and SDK headers,
  then `#pragma push_macro("INDIGO_MACOS")`, `#undef INDIGO_MACOS`, includes the driver source,
  `#pragma pop_macro`, so the real code path is compiled natively on Apple Silicon and Linux (the
  existing test does the same with `__arm64__`, `test_ccd_sbig_sdk.c:55-58`). The headers are
  included before the undef, so no header sees the change. Alternative (Q7): build the suite
  x86_64-only and run it under Rosetta as `guider_asi` does (`indigo_test/Makefile:2419-2426`).
- Compiled with the atik-style replacements (`indigo_test/Makefile:2930`) for
  `libusb_hotplug_register_callback`, `libusb_hotplug_deregister_callback`, `libusb_ref_device`,
  `libusb_unref_device`, `libusb_get_device_descriptor`, `indigo_start_usb_event_handler`,
  `indigo_attach_device`, `indigo_detach_device` (observation only). The same replacements work for
  the original driver (unused ones are harmless).
- Targets `test-ccd-sbig-sdk` and `test-ccd-sbig-sdk-sanitize` (`_sanitize`, ASan/UBSan, excluded by
  `tools/run_driver_test.py` SANITIZER_KINDS). A profile macro `SBIG_TEST_ORIGINAL` selects the old
  property names and topology while the original driver is characterised; it is removed in step 16.

### 9.2 State model (per command)

| Command | Fake behaviour |
| --- | --- |
| OPEN_DRIVER / CLOSE_DRIVER / GET/SET_DRIVER_HANDLE | table of driver handles (max 4 open plus the global one, configurable, R4); SET_HANDLE(INVALID) allocates on the next OPEN_DRIVER; process-global current handle with the thread that set it |
| OPEN_DEVICE / CLOSE_DEVICE / ESTABLISH_LINK | binds a handle to camera `DEV_USBn` (index into the plugged list) or `DEV_ETH` + IP; CE_DEVICE_NOT_CLOSED when already open; every device command on an unbound handle fails CE_DEVICE_NOT_OPEN |
| QUERY_USB2 | the plugged list (cameraFound, type, name, serial); optional "not ready" counter for discovery retries |
| GET_CCD_INFO 0/1/2/4/5/6 | per camera profile: readout modes (width, height, BCD pixel sizes), firmware BCD, name, type, serial, imagingABG, capabilitiesBits (ext tracker, AO-8), ccdBits (colour); tracking info absent for single-CCD profiles |
| START_EXPOSURE2 / END_EXPOSURE / QUERY_COMMAND_STATUS | per CCD state with b1b0 / b3b2 status (in progress until start + duration, then complete), shutter state machine (open/close/leave), END_SKIP_DELAY flag recorded; "never completes" switch |
| START_READOUT / READOUT_LINE / END_READOUT | one global readout at a time (violation counter, pdf p.9); deterministic pixel generator addressed by ccd/x/y/bin; line arguments checked against the started exposure |
| QUERY_TEMPERATURE_STATUS / SET_TEMPERATURE_REGULATION2 | cooler enabled, setpoint, temperature approaching the setpoint per poll, power, frozen flag; FREEZE/UNFREEZE recorded |
| QUERY_COMMAND_STATUS(ACTIVATE_RELAY) / ACTIVATE_RELAY | per bit expiry (duration x 10 ms), ON/OFF edges with monotonic timestamps |
| CFW OPEN/CLOSE/GET_INFO/QUERY/GOTO | per camera wheel profile (none, auto model with N positions, legacy without position report), busy for a configurable move time |
| AO_TIP_TILT / AO_CENTER | per camera X/Y, centre count |
| GET_DRIVER_INFO / GET_ERROR_STRING | fixed answers |

Fault injection: `fail(command, sub-request, nth, error)` for any command, including sub-requests
(GET_CCD_INFO request, CFW sub-command); poisoned results on failure; gates that block a command
until released (races); "camera removed" making every command of that camera fail.

Discipline checks: a command on a handle set by another thread without an intervening SET_HANDLE
(missing lock), two readouts in flight, SDK calls on the client request thread (bus), SDK calls after
the camera's CLOSE_DEVICE, unbalanced handles at SHUTDOWN.

### 9.3 Command log and normalised reference trace

One line per call: `<seq> <command>[.<sub>] h=<H> <args> -> <error> <results>`, with
- handles renamed `G` (global) and `C1`, `C2` ... in order of creation, IP addresses as given;
- no timestamps; durations as given by the driver (hundredths, relay ticks);
- consecutive identical polls collapsed to `xN` and N replaced by `*` (QUERY_COMMAND_STATUS while
  waiting, CFW QUERY while moving);
- READOUT_LINE collapsed to `READOUT_LINE ccd mode start length x<height>`;
- GET_ERROR_STRING omitted;
- interleaved with the property events observed by the test client:
  `P <device> <property> <state> <item=value...>`, numbers rounded to the item format, BLOBs as
  length + CRC32, messages kept.

Trace scenarios (subset of 9.4, deterministic, one camera unless stated): INIT/SHUTDOWN, plug of a
dual-CCD colour camera with CFW and AO-8, each logical connect/disconnect, exposure light/dark on both
CCDs, interlock, abort, cooler on/setpoint/off, pulses, wheel move, AO deflection and reset, network
connect/disconnect. Files: `reference-trace-original.txt`, `reference-trace-migrated.txt` and
`trace-differences.md` in this ticket directory (Q9).

### 9.4 Scenario-to-test mapping

P = preserved behaviour (runs against original and migrated), O = original-only (removed behaviour),
N = migrated-only, R = defect reproducer (expected failure on the original, regression after).

| Class checklist area | Tests (kind) |
| --- | --- |
| Identity and lifecycle | `driver_info_interfaces` P; `init_shutdown_repeated` P; `init_open_driver_failure` P; `shutdown_rejected_while_usb_connected` P; `shutdown_with_network_camera_connected` P (behaviour per Q1) |
| Discovery and ownership | `plug_dual_ccd_camera` P; `plug_single_ccd_camera` P; `plug_two_cameras_same_model` R(D1); `unplug_second_camera` R(D22); `duplicate_arrival` P; `arrival_before_sdk_ready` N; `capacity_four_cameras` N; `plug_probe_failures` P; `plug_partial_failure` R(D9); `unplug_query_failure` N; `global_handle_reopen` P; `camera_type_out_of_range` R(D2); `wheel_and_ao_always_attached` N; `add_wheel_add_ao` O |
| Initialization failures | `open_failures` P + R(D17); `ccd_info_failure` R(D16); `wheel_connect_failures` R(D8); `ao_connect_failure` R(D8) |
| Property contract | `imager_properties` P; `tracking_ccd_properties` P; `abg_visible_on_abg_camera` R(D13); `custom_property_names` N (X_ names, legacy names undefined); `frame_rules` P; `bin_entanglement` P |
| Cooling and temperature | `cooler_on_setpoint_off` P; `temperature_query_failure` P; `setpoint_change_while_busy` P; `poll_suppressed_before_readout` R(D11); `disconnect_with_poll_pending` P |
| Image contract | `light_exposure_payload` P; `frame_types_shutter` P; `roi_and_bins` P; `bayer_keywords` R(D3); `frame_change_during_exposure` R(D21) |
| Acquisition | `exposure_completes` P; `completion_timeout` R(D5); `abort_during_exposure` P; `abort_then_restart` R(D12); `abort_idle` P; `abort_overtakes_queued_start` N; `start_failures` P; `readout_failures` R(D14, D15); `freeze_tec` P; `disconnect_during_exposure` R(D19) |
| Dual CCD | `tracking_during_imaging_shutter` P; `imaging_waits_for_tracking` P; `external_tracker` P |
| Guider | `pulse_each_direction` P; `ra_dec_independent` R(D4); `same_axis_replacement` P; `opposite_direction_replacement` R(D24); `zero_request_during_pulse` R(D10); `relay_failure` R(D23); `disconnect_during_pulse` R(D18); `pulse_during_exposure` P; `guide_timing` P (measurement) |
| Wheel | `wheel_auto_detect` N; `wheel_none` N; `wheel_legacy_models` N; `wheel_moves` P; `wheel_goto_failure` P; `wheel_query_failure` R(D20); `wheel_model_persistence` N; `cfw_type_out_of_range` R(D2) |
| AO | the nine existing cases P (adapted fixture); `ao_two_cameras` R(D6); `ao_not_on_bus_thread` R(D7) |
| Ethernet | `eth_connect_ip` P; `eth_connect_hostname` N (localhost -> 0x7F000001); `eth_connect_failure` P; `eth_disconnect_connected_camera` P; `eth_name_unique` P; `eth_last_slot` R(D9) |
| Queue and races | `two_cameras_lock_discipline` P (gated, both cameras exposing and pulsing); `no_sdk_on_bus_thread` R(D7); `removal_with_work_pending` P; `shutdown_with_queued_discovery` N |
| Configuration | `config_roundtrip` P (freeze, ABG; wheel model N) |

Guide timing (`guide_timing`): ON/OFF edge interval per direction at fake entry for 20, 50, 100, 200,
500 ms, 10 repeats after 2 warm-ups, idle and during a running exposure; statistics as
`DRIVER_TESTING_RULES.md:336-341`; functional bounds only in the assertion; labelled software timing
at the SDK entry, not relay accuracy.

## 10. EthSim plan (proposals for the owner)

- Host: EthSim2.exe (from WinDevKit) on a Windows machine reachable from this Mac; its address is
  needed (Q11).
- Driver: the local universal build; run the x86_64 slice with
  `arch -x86_64 build/bin/indigo_server indigo_ccd_sbig` (verified: `indigo_server` and
  `build/drivers/indigo_ccd_sbig.dylib` are universal, the dylib links `build/lib/libsbig.dylib`,
  which is x86_64 only and depends on `/usr/lib/libgcc_s.1.dylib`; Rosetta is installed).
- Probe first, on the original driver, by hand through the bus: CC_GET_DRIVER_INFO log; Ethernet
  connect; camera name/type, readout modes, firmware, serial; tracking CCD presence and the external
  tracker bit; ABG; colour bits; cooler (QUERY_TEMPERATURE_STATUS, setpoint rounding, see R7); relay
  status; CFW auto detection (model, positions); AO-8 bit and CC_AO_CENTER result; exposure status bit
  timing; readout speed; error behaviour when EthSim is stopped mid-exposure.
- Baseline scenarios on the original (then repeated after migration): connect each logical device,
  short and 10 s exposures on both CCDs, interlock (tracking during imaging), abort, cooler on /
  setpoint / off, four pulses, wheel moves if simulated, AO deflection and reset if simulated,
  disconnect/reconnect, EthSim stopped during an exposure.
- Suite: `indigo_test/hardware/test_ccd_sbig_ethsim.c`, opt-in target `test-ccd-sbig-ethsim`,
  built x86_64-only on macOS (the ASI precedent), not in `INTEGRATION_TESTS`/`OPT_IN_DRIVER_TESTS`,
  address from `INDIGO_TEST_PORT`.
- `tools/run_driver_test.py`: `ccd_sbig --hw --target test-ccd-sbig-ethsim --port <ip> --type EthSim2`
  already selects target, port and type; it records `platform.machine()` (arm64) although the suite
  runs x86_64, so it needs either an `--architecture` override or detection of the test binary
  architecture (`guider_asi` was recorded "mac arm64" for an x86_64 run, README line 30). Proposed
  record: `- <date> 3.0.0.20 mac x64 EthSim2 <n>/<n> OK`. EthSim cases are not added to the
  `Sim / HW` counts of `MIGRATION_STATUS.md` (as MountSim, `indigo_drivers/AGENTS.md:90`).
- Run mode: each EthSim run is requested by the owner with its mode; proposed: "non-interactive
  simulator" (Q8).

## 11. Atomic migration steps

Each step is one verifiable change; results go to `plan.md` / `verification.md` in this ticket
directory as `indigo_drivers/AGENTS.md:12-23` requires.

1. Baseline: build `ccd_sbig` and run the existing `test-ccd-sbig-sdk` (9 AO cases) on mac arm64;
   record commands, warnings, result. Verify: recorded.
2. Fake SDK skeleton (handles, devices, QUERY_USB2, CCD info, errors, command log) and the native
   wrapper TU, against the original driver; port the nine AO cases. Verify: 9/9 pass, log produced.
3. Extend the fake to exposure/readout/temperature/relays/CFW/AO and discipline checks. Verify:
   self-test cases of the fake (state transitions) pass.
4. P cases for lifecycle, discovery, CCD, cooling, guider, wheel (original via SBIG_ADD_WHEEL), AO,
   Ethernet, races, config against the original. Verify: all P and O pass.
5. R cases for D1-D24 against the original, in child processes where needed. Verify: each fails as
   described; recorded as expected baseline failures.
6. Sanitizer target. Verify: D1, D2, D3, D9 reproduced by ASan; all P cases clean.
7. Reference trace of the original (9.3). Verify: two runs give identical normalised traces.
8. EthSim baseline on the original (when Q8/Q11 are answered; owner-requested run). Verify: results
   recorded in the ticket only.
9. Reverse-extract a skeleton in a temporary directory (`indigo_generator -c`), then write
   `indigo_ccd_sbig.driver` by hand (Approach 1) with the structure of section 3 but behaviour-
   preserving bodies; generate; build; Xcode entry. Verify: generator clean, driver builds on mac
   (both slices) and Linux if available; the P suite passes with the profile switched only for the
   renamed properties; trace diff limited to the expected generator differences (BUSY first,
   connect/disconnect messages, queue order).
10. Low-level layer: plain `sbig_mutex`, `sbig_begin/end`, transactional `sbig_open/close`. Verify:
    discipline checks, `open_failures`, D17.
11. Exposure state machine (5.1) with finalizer, abort, interlock and TEC. Verify: CCD, dual-CCD and
    acquisition P cases; D5, D12, D14, D15, D19, D21 regressions; trace diff.
12. Temperature on_timer (5.2). Verify: cooling cases, D11 regression, trace diff.
13. Guider (5.4). Verify: guider cases, D4, D10, D18, D23, D24; timing measurement recorded.
14. Wheel with X_SBIG_WHEEL_MODEL (5.5) and AO (5.6). Verify: wheel and AO cases, D2, D6, D7, D8,
    D20.
15. Hot-plug: plug/unplug_match, slot reservation, discovery retries, names. Verify: discovery
    cases, D1, D9, D22, capacity.
16. Ethernet pseudo device and network lifecycle (6), on_init/on_shutdown. Verify: Ethernet cases,
    shutdown cases; remove the `SBIG_TEST_ORIGINAL` profile and the O cases.
17. Final trace comparison and `trace-differences.md`. Verify: every difference listed in 12.1.
18. EthSim repeat of step 8 on the migrated driver (owner-requested run). Verify: same scenarios
    pass or differences explained.
19. Documentation: PROPERTIES.md, README text shown to the owner, MIGRATION_STATUS.md status columns,
    Xcode, version check (0x03000014 > 0x02000013), regeneration reproducibility (regenerate, no
    diff). Verify: `git diff` review, generator rerun.
20. Recorded run `python3 tools/run_driver_test.py ccd_sbig` (and the EthSim record if approved);
    AGENTS.md lists (Factory commit); commit plan presented to the owner.

## 12. Lists

### 12.1 Intentional behaviour and trace differences

- T-plug: no CFW/AO probe at plug (c:2506-2556); the CFW probe moves to wheel connect, AO detection
  disappears; wheel and AO devices always exist; SBIG_ADD_WHEEL/SBIG_ADD_AO removed.
- T-names: renamed properties and items (section 7); wheel device name `(wheel)`.
- T-busy: every driver-handled change publishes BUSY before its result (AO_ABS_GUIDE_*, AO_RESET,
  CCD_FRAME, CCD_BIN, X_SBIG_*); a request arriving while its property is still BUSY is dropped by
  the framework guard (WHEEL_SLOT during a move, AO requests in quick succession; R3).
- T-messages: generated "Connected to" / "Disconnected from" / "Failed to connect" messages; the
  CCD_TEMPERATURE text becomes a separate message instead of the update message.
- T-handle: an extra SET_HANDLE per poll while the imager waits for the tracking CCD (lock released
  between polls).
- T-query: CC_QUERY_USB2 once per attached logical device on removal (unplug_match).
- T-hotplug: the "SBIG Camera hotplug is broken" ALERT (c:2803-2809) is replaced by bounded
  discovery retries.
- T-shutdown: shutdown with a network camera connected disconnects it instead of refusing (Q1).
- T-ABG: X_SBIG_ABG_STATE appears on ABG cameras (D13).
- Defect fixes D1-D24 change the corresponding traces (extra END_EXPOSURE, relay-off, CLOSE_DRIVER,
  UNFREEZE, missing early readout, fewer temperature queries, ALERT states).
- T-capacity: four USB cameras plus one network camera instead of the old shared 32 slots.

### 12.2 Hardware-only gaps

- H1 USB hot-plug with the real SDK, including whether CC_QUERY_USB2 lists an opened camera and
  whether indices shift after a removal (R1).
- H2 firmware download and re-enumeration timing (discovery retries).
- H3 physical relays and their timing.
- H4 CFW-8 / CFW-6A and real CFW auto detection.
- H5 the CFW-6A Goto parameter (pdf p.24).
- H6 AO-7, and AO-8 unless EthSim simulates it.
- H7 the real dual-CCD shutter interlock (SC_LEAVE_SHUTTER / END_SKIP_DELAY).
- H8 more than one opened camera at a time with the real SDK (four-handle limit).
- H9 Linux builds and runs (no Linux host stated).

### 12.3 Risks

- R1 USB identity by QUERY_USB2 index (approved): if the SDK compacts `usbInfo` after a removal, a
  surviving camera may be detached and the removed one kept; serial-based identity would avoid it
  (Q2).
- R2 a long imaging readout holds the global lock and the camera queue for its duration; guide pulses
  and AO corrections of the same camera, and every command of other cameras, wait, as today.
- R3 BUSY guard drops quick successive AO corrections or wheel requests (T-busy).
- R4 the SDK manual's four-handle limit versus four USB cameras plus the global handle plus a network
  camera.
- R5 SHUTDOWN does not refuse while a network camera is connected (Q1).
- R6 if INIT fails after `on_init` (queue creation or libusb registration), the global handle and
  the Ethernet device stay; the guards in 3.5 prevent duplicates on the next INIT; a connection
  request in that window is refused by the `driver_queue == NULL` check.
- R7 the cooler reconciliation compares the SDK setpoint with the target exactly (c:863); a rounding
  SDK resends SET_TEMPERATURE_REGULATION2 every poll; kept, to be observed on EthSim.
- R8 slave detach before master depends on the master taking the lowest free slot, which the
  generated plug guarantees (first free slot, slaves later).
- R9 the native fake build undefines `INDIGO_MACOS` around the driver source; a future platform
  conditional inside the generated body would silently take the non-mac branch in the test.

## 13. Open questions for the owner

1. Q1 SHUTDOWN and network cameras: the unchanged generator verifies only `devices[]` before
   SHUTDOWN and runs `on_shutdown` after it has committed to shutting down (g:2792-2832), so a
   connected network camera cannot make SHUTDOWN return BUSY as the original does (it was in
   `devices[]`, c:2995-2997) and as the CCD class standard requires ("rejection of shutdown while
   connected"). Accept that `on_shutdown` disconnects it (approved design item 5), or approve a
   generator change (for example a driver hook in the generated verification)?
2. Q2 USB identity: keep the approved CC_QUERY_USB2 index identity, or match cameras by the
   `serialNumber` that CC_QUERY_USB2 also returns (store it at plug, check presence by serial,
   resolve the current `DEV_USBn` at open)?
3. Q3 Wheel device name: `SBIG <model> (wheel)` instead of today's `SBIG <model> (<CFW type>)`,
   since the model is only known after connect. Agreed?
4. Q4 AO connect: the original sends nothing at AO connect and centres an auto-detected AO once at
   plug (c:2548). Keep "nothing at connect" (AO never centred until AO_RESET), or send CC_AO_CENTER at
   connect and fail the connection when it errors?
5. Q5 X_SBIG_WHEEL_MODEL while the wheel is connected: reject with ALERT (a configuration load while
   connected then reports ALERT), or accept and apply at the next connect?
6. Q6 Wheel hardening (beyond the approved scope): add a move timeout (for example 60 s, ALERT) and a
   BUSY message for a slot request during a move?
7. Q7 Fake-SDK build: native with `#undef INDIGO_MACOS` around the driver source (records
   "mac arm64 fake SDK" truthfully), or x86_64-only under Rosetta like `guider_asi`?
8. Q8 EthSim: the record type `EthSim2`, run mode "non-interactive simulator", the suite name
   `test_ccd_sbig_ethsim` / target `test-ccd-sbig-ethsim`, the `run_driver_test.py` architecture
   change, and an EthSim paragraph in `indigo_drivers/AGENTS.md` - agreed?
9. Q9 Where to keep the reference traces: files in this ticket directory (Factory-artifact commit),
   or a committed test fixture compared automatically?
10. Q10 "CHANGELOG-relevant notes": a ticket note listing the user-visible changes for the next
    release entry (no CHANGELOG.md edit now), or an edit of CHANGELOG.md in this ticket?
11. Q11 The address of the machine running EthSim2.exe, and whether it may be used for unattended
    runs.
12. Q12 X_SBIG_WHEEL_MODEL item names `X_SBIG_WHEEL_MODEL_AUTO`, `_CFW6A`, `_CFW8` and driver version
    20 (3.0.0.20) - agreed?
