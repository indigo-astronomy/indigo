# Design: MOUNT_TRACK_RATE_OFFSET (RA/DEC) replacing MOUNT_CUSTOM_TRACKING_RATE

Ticket 914729d1-5d05-4e3c-ad5f-3f79d7d92c6f, base branch `custom_tracking`.

The owner decisions in the ticket are taken as given. Where the repository sources contradict a decision (the sign of the iOptron multiplier and the V2.5 range), the design follows the sources and lists the conflict under [Open questions](#open-questions). The implementer must not start the iOptron part before the owner has answered Q1 and Q2.

## 1. Inventory (verified)

`git grep` over the repository, excluding `.factory2/` and the off-limits drivers:

- Framework: `indigo_libs/indigo_mount_driver.c` (MOUNT_TRACK_RATE init with 5 items and `CUSTOM` at l. 287-296, MOUNT_CUSTOM_TRACKING_RATE init at l. 297-303, define at l. 557/606, delete at l. 650, CONFIG save at l. 789, change handler at l. 940-945, release at l. 969); `indigo_libs/indigo/indigo_mount_driver.h` l. 300-302 and 317-324, context field at l. 521; `indigo_libs/indigo/indigo_names.h` l. 575 and 585-586.
- Drivers: `mount_ioptron` (.driver plus generated .c), `mount_simulator` (.driver plus .c) and `system_alpaca` (`X_ALPACA_OFFSET_RATE`). `agent_alpaca` uses neither property and has stubs only (`indigo_alpaca_mount.c` l. 1046-1058).
- Nothing else uses them: agent_mount, `indigo_server/resource/mount.html`, `indigo_version.c` (the INDI map has SIDEREAL/SOLAR/LUNAR only), the generator, the Windows projects and the other drivers. `mount_mxhd` (off limits) sets `MOUNT_TRACK_RATE->count = 3`, which still works with the new 4-item allocation. No driver except ioptron and the simulator sets that count above 4.
- Tests: `test_mount_simulator.c`, `test_mount_ioptron_simulator.c`, `mountsim/test_mount_ioptron_mountsim.c`, `system_alpaca/mount_cases.h`. The following only list the property in hidden or absent lists: `test_mount_asi_simulator.c`, `test_mount_nexstar_simulator.c`, `test_mount_nexstaraux_simulator.c`, `test_mount_pmc8_simulator.c`, `test_mount_rainbow_simulator.c`, `test_mount_synscan_simulator.c`, `test_mount_temma_simulator.c`, `mountsim/test_mount_rainbow_mountsim.c`, `hardware/test_mount_nexstaraux_hw.c` and `hardware/test_mount_pmc8_hw.c`.
- Docs: `indigo_docs/PROPERTIES.md` l. 248-253, l. 1626 (mount_ioptron) and l. 1782 (system_alpaca); `indigo_test/DRIVER_TESTING_RULES.md` l. 569, 584 and 592. `CHANGELOG.md` is left alone; it is handled at release time.

## 2. Framework (indigo_libs)

### Names (`indigo_names.h`)
Remove `MOUNT_TRACK_RATE_CUSTOM_ITEM_NAME`, `MOUNT_CUSTOM_TRACKING_RATE_PROPERTY_NAME` and `MOUNT_CUSTOM_TRACKING_RATE_ITEM_NAME`. Add them where the old property names were:
```c
#define MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME											"MOUNT_TRACK_RATE_OFFSET"
#define MOUNT_TRACK_RATE_OFFSET_RA_ITEM_NAME											"RA"
#define MOUNT_TRACK_RATE_OFFSET_DEC_ITEM_NAME											"DEC"
```

### Header (`indigo_mount_driver.h`)
- Remove `MOUNT_TRACK_RATE_CUSTOM_ITEM`.
- Replace the MOUNT_CUSTOM_TRACKING_RATE block with:
  - `MOUNT_TRACK_RATE_OFFSET_PROPERTY` (`MOUNT_CONTEXT->mount_track_rate_offset_property`)
  - `MOUNT_TRACK_RATE_OFFSET_RA_ITEM` (`items+0`)
  - `MOUNT_TRACK_RATE_OFFSET_DEC_ITEM` (`items+1`)
  
  The doc comment reads: optional, hidden by default, arcsec per SI second, offset on top of MOUNT_TRACK_RATE, RA is the rate of change of the RA coordinate (not scaled by cos DEC) with positive meaning RA increases, DEC positive means north.
- Context struct: rename `mount_custom_tracking_rate_property` **in place** to `mount_track_rate_offset_property`. The slot stays where it is, so the layout of `indigo_mount_context` does not change.

### Implementation (`indigo_mount_driver.c`)
- MOUNT_TRACK_RATE: allocate 4 items (`..., INDIGO_ONE_OF_MANY_RULE, 4`) and drop the `CUSTOM` init. Default `count = 3` stays.
- Replace the old init with:
  ```c
  MOUNT_TRACK_RATE_OFFSET_PROPERTY = indigo_init_number_property(NULL, device->name, MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME, MOUNT_MAIN_GROUP, "Track rate offset", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
  ...NULL check...
  MOUNT_TRACK_RATE_OFFSET_PROPERTY->hidden = true;
  indigo_init_number_item(MOUNT_TRACK_RATE_OFFSET_RA_ITEM, MOUNT_TRACK_RATE_OFFSET_RA_ITEM_NAME, "RA offset (\"/s)", -3600, 3600, 0, 0);
  indigo_init_number_item(MOUNT_TRACK_RATE_OFFSET_DEC_ITEM, MOUNT_TRACK_RATE_OFFSET_DEC_ITEM_NAME, "DEC offset (\"/s)", -3600, 3600, 0, 0);
  ```
  ±3600 "/s (1°/s) is the default range. Drivers narrow it, and a driver without a DEC offset sets `count = 1`.
- Define, delete and enumerate it at the same three places as the old property. Release it at the same place.
- **Not persistent:** do not add it to the CONFIG save list. Remove the old `indigo_save_property(..., MOUNT_CUSTOM_TRACKING_RATE_PROPERTY)` line and save nothing in its place. Drivers set the value on connect (0 unless the device reports otherwise).
- Default change handler, replacing the old one: `indigo_property_copy_values(..., false)`, state OK, `indigo_update_property`. The handler has no range or finite checks; the framework validates the values.

## 3. mount_ioptron (`indigo_mount_ioptron.driver`, version 72 → 73)

### Protocol facts (from the bundled PDFs and the iOptron serial simulator)

| Protocol | Command | Meaning | Limit | Readback |
| --- | --- | --- | --- | --- |
| HC8406 | none (`:STR` 0..2) | – | – | – |
| HC8407 (1.4), V1.0 | `:RR snn.nnnn#` (space) | added to sidereal, units of sidereal | ±0.0100 | none |
| V2.0 | `:RRsnn.nnnn#` | same | ±0.0100 | none |
| V2.5 | `:RRnnnnn#` | n.nnnn × sidereal | **0.5000..1.5000** | none (`:GTR` is V3.0 only) |
| V3.0 | `:RRnnnnn#` | n.nnnn × sidereal | 0.1000..1.9000 | `:GTR#` → `nnnnn#` |

`:RT4#` must be selected before `:RR` takes effect.

### Conversion (K = 15.0410686 "/s, the sidereal rate)
The mount turns the RA axis at multiplier × sidereal. The RA coordinate then changes at (1 − multiplier) × K "/s. With the convention "positive = RA increasing" this gives **multiplier = 1 − offset / K** (see Q1; the ticket text says `1 +`).

- HC8407/V1.0/V2.0: send `f = multiplier − 1 = −offset / K`, rounded to 1e-4. Range ±0.01 × K = **±0.150410686 "/s**.
- V2.5: `lround(multiplier × 1e4)` in 5000..15000. Range ±0.5 × K = **±7.5205343 "/s** (Q2).
- V3.0: `lround(multiplier × 1e4)` in 1000..19000. Range ±0.9 × K = **±13.5369617 "/s**.
- The resolution is 1e-4 × K ≈ 0.0015 "/s. After a successful `:RR` the RA item shows the value the mount actually uses: the quantized code converted back.

### Driver changes
- **Private data:** replace `double last_custom_tracking_rate` with `long last_custom_code` (the last encoded `:RR` value, -1 = unknown, reset on connect) and add `double track_rate_offset` (the offset applied to the mount, in "/s).
- **Rate helper:** rename it to `ioptron_set_tracking_rate(device, char tracking_rate, double offset, bool start)`.
  - Non-HC8406 protocols: `tracking_rate == 0 && offset != 0` sends `:RT4#`, then `:RR` with the protocol encoding above (skipped when the code equals `last_custom_code`). `offset == 0` sends `:RT<n>#` only.
  - `:ST1#` is sent only when `start` is true. The MOUNT_TRACK_RATE handler and the slew-and-track path pass `true` (unchanged behaviour). The offset handler passes `false`, so changing the offset never starts tracking.
  - Update `last_tracking_rate` as today. On success, store `track_rate_offset` as the quantized value.
- **`ioptron_apply_track_rate()`:** code `'4'` selects SIDEREAL. The offset readback is separate (next item).
- **Connect** (`on_connect`, where the old CUSTOM reset is at l. 1315): set `MOUNT_TRACK_RATE_OFFSET` to hidden, `count = 1`, state OK, RA value = target = 0, `track_rate_offset = 0`. Then, per protocol branch:
  - `MOUNT_TRACK_RATE->count = 4` everywhere it was 5 (l. 1352/1369/1389/1413/1438/1816).
  - HC8407, V1.0, V2.0, V2.5 and V3.0: `hidden = false`, RA min/max as in the table, DEC untouched (count 1). HC8406 keeps it hidden. V3.0 alt-az mounts keep it visible, as CUSTOM is today.
  - If the read track-rate code is `'4'`:
    - V3.0: `:GTR#` → `offset = (1 − n / 10000) × K`, stored in item and `track_rate_offset`. A failed or malformed `:GTR` puts the offset in ALERT, as today.
    - Older protocols (HC8407, V1.0, V2.0, V2.5): send `:RT0#` so the mount really tracks at sidereal with offset 0 (owner decision Q3 (a)); MOUNT_TRACK_RATE shows SIDEREAL.
  - Remove the old MOUNT_CUSTOM_TRACKING_RATE block (l. 1457-1464).
- **`inherited MOUNT_TRACK_RATE` on_change:**
  - SIDEREAL → `ioptron_set_tracking_rate(device, 0, track_rate_offset, true)`.
  - LUNAR/SOLAR/KING with `track_rate_offset != 0` (owner decision Q4 (b)): accept the rate, send `:RT1..3` (which also leaves custom mode), reset the offset to 0 (`track_rate_offset = 0`, RA value = target = 0, `last_custom_code = -1`) and update MOUNT_TRACK_RATE_OFFSET with the message "Track rate offset reset to 0, it applies to the sidereal rate only".
  - Otherwise send `:RT1..3` as today. Remove the CUSTOM branch.
  - If the copied values leave no item selected (a configuration saved with the removed `CUSTOM` item), select SIDEREAL before acting (owner decision Q5).
- **Slew-and-track** (MOUNT_EQUATORIAL_COORDINATES l. 1931-1945): the same mapping; SIDEREAL passes `track_rate_offset`. Remove the CUSTOM branch.
- **New `inherited MOUNT_TRACK_RATE_OFFSET { on_change { ... } }`:** no finalizer, so the generator supplies the OK prologue and the update.
  - If `RA value != 0` and SIDEREAL is not selected: `RA value = target = track_rate_offset`, ALERT, message "Track rate offset needs the sidereal rate", and nothing is sent.
  - Otherwise call `ioptron_set_tracking_rate(device, 0, value, false)`. On failure: best effort to restore the previous offset (the same call with the old `track_rate_offset`), set the item back to it and go to ALERT. On success, the item gets the quantized value.
- **Regenerate:** `cd indigo_drivers/mount_ioptron && ../../build/bin/indigo_generator indigo_mount_ioptron.driver`, build, and inspect the diff. Only explained differences may remain: the new handler, the counts and the removed CUSTOM lines. The iOptron serial simulator (`mount_ioptron_simulator/`) already implements `:RT`, `:RR` and `:GTR` per protocol and needs no change.

## 4. mount_simulator (`indigo_mount_simulator.driver`, version 30 → 31)

- `on_attach`: replace `MOUNT_CUSTOM_TRACKING_RATE_PROPERTY->hidden = false` with `MOUNT_TRACK_RATE_OFFSET_PROPERTY->hidden = false` (count 2, framework range). Change `MOUNT_TRACK_RATE_PROPERTY->count = 5` to `4`.
- `data`: add `double offset_time;` (monotonic time of the last position update).
- `on_connect`: set both offset items to 0 (value and target), because the property is not persistent. Set `PRIVATE_DATA->offset_time = indigo_monotonic_time()` before the first `position_handler`.
- The framework default change handler is enough; no `on_change` block. The offsets apply whatever MOUNT_TRACK_RATE is selected, because the simulator does not model the other rates.
- **Drift** in `position_handler`, in the not-slewing branch:
  1. Compute `now = indigo_monotonic_time(); dt = now - PRIVATE_DATA->offset_time;`.
  2. If not parked, tracking is ON and `MOUNT_EQUATORIAL_COORDINATES_PROPERTY->state != INDIGO_BUSY_STATE` (so no drift during manual motion), apply:
     - `RAW RA += RA_offset * dt / 54000` (hours, since 15 "/s = 1 s of RA per second), wrapped with `fmod(.. + 24, 24)`.
     - `RAW DEC += DEC_offset * dt / 3600`, clamped to ±90.
     - Set the targets equal to the values.
  3. Set `PRIVATE_DATA->offset_time = now` on **every** `position_handler` call, in the slewing branch too, so the elapsed time never spans a slew, a park or a tracking-off period.
  
  The existing raw → translated update, the coordinate updates and `publish_simulated_mount_state()` at the end of the handler then publish the drift (the CCD simulator sees it too). `PRIVATE_DATA->ha` needs no change, because the MOUNT_TRACKING handler recomputes it when tracking stops.
- Regenerate as for ioptron.

## 5. system_alpaca (`DRIVER_VERSION` in `indigo_system_alpaca_private.h` 0x03000006 → 0x03000007)

- Remove `X_ALPACA_OFFSET_RATE` completely: the macros and names (l. 186-192), the `x_alpaca_offset_rate_property` member, the init in `mount_attach`, the `INDIGO_DEFINE_MATCHING_PROPERTY` in enumerate, the define and delete on connect and disconnect, and the release. Use the framework's `MOUNT_TRACK_RATE_OFFSET_PROPERTY`, which the framework defines and deletes.
- Add `#define MOUNT_RA_RATE_SCALE (15.0 / 0.9972695663)` with a comment: "/s per (s of RA per sidereal s)". Then:
  - `mount_set_offset_rates()`: `RA value = offset_rate_ra * MOUNT_RA_RATE_SCALE`, `DEC value = offset_rate_dec`.
  - `mount_offset_rate_handler()`: PUT `RightAscensionRate = RA target / MOUNT_RA_RATE_SCALE`. PUT `DeclinationRate = DEC target` only when `count == 2`. The ALPACA_REPLAYABLE flow, the readback, the lock/BUSY rules and the `system_alpaca_finish(..., "Offset rate")` message stay unchanged.
- In `mount_on_connect`: `hidden = !system_alpaca_can(device, "cansetrightascensionrate")`, `count = system_alpaca_can(device, "cansetdeclinationrate") ? 2 : 1`. The targets are copied from the values as now.
- `mount_has_offset_rates()` becomes "CanSetRightAscensionRate". It is still used by the re-read after a tracking-rate change. The state polling, the change dispatch (`system_alpaca_accept(..., MOUNT_TRACK_RATE_OFFSET_PROPERTY, ...)`, placed before the fall-through to `indigo_mount_change_property`) and the disconnect state reset are renamed accordingly.
- Update the mapping table comment at l. 40.
- Owner decision Q6, replacing the visibility/count rule above: the property is visible when the device reports CanSetRightAscensionRate **or** CanSetDeclinationRate. A device with CanSetDeclinationRate always gets `count = 2` (RA and DEC shown); a device with CanSetRightAscensionRate only gets `count = 1`. When CanSetRightAscensionRate is false, `RightAscensionRate` is never PUT and the RA item is always reset to 0 (value and target); a change request with a non-zero RA is applied for DEC, RA is reset to 0 and the property ends in ALERT with the message "The mount does not support a RA rate offset". `mount_has_offset_rates()` becomes "CanSetRightAscensionRate || CanSetDeclinationRate".

## 6. agent_alpaca (`DRIVER_VERSION` in `indigo_agent_alpaca.c` 0x03000015 → 0x03000016)

### State (`indigo_alpaca_common.h`, `mount` struct)
```c
bool cansetrightascensionrate;			// MOUNT_TRACK_RATE_OFFSET defined and RW
bool cansetdeclinationrate;				// ... and it has the DEC item
double rightascensionrate;				// RA offset in "/s as published
double declinationrate;					// DEC offset in "/s as published
double rightascensionrate_min, rightascensionrate_max, declinationrate_min, declinationrate_max;
bool trackrateoffset_busy, trackrateoffset_failed;
```
Add `#define ALPACA_RA_RATE_SCALE (15.0 / 0.9972695663)` to `indigo_alpaca_mount.c`.

### `indigo_alpaca_mount_update_property()`
This function also handles the define, because it is called from the agent's define path. On `MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME`:
- `busy = state == BUSY`, `failed = state == ALERT`.
- `cansetrightascensionrate = perm == RW && RA item present`; `cansetdeclinationrate = perm == RW && DEC item present`.
- Copy values and min/max per item when the state is not BUSY.

A hidden property is never defined, so both flags stay false. The flags are sticky like `cansetguiderates`: a deleted property is ignored, and a disconnected device answers NotConnected anyway.

### GET
- `cansetrightascensionrate` and `cansetdeclinationrate` return the flags. They must be handled before the generic `can*` fallback at l. 1047.
- `rightascensionrate` returns `rightascensionrate / ALPACA_RA_RATE_SCALE`, and `declinationrate` returns `declinationrate`.
- When the property is missing, both return 0. ASCOM requires the read to work.
- When not connected, both return NotConnected.
- Remove the two "unfinished" stubs.

### PUT
In `indigo_alpaca_mount_set_command`, parse `RightAscensionRate=%lf` and `DeclinationRate=%lf` like the guide rates. Then `alpaca_set_rightascensionrate` / `alpaca_set_declinationrate`, under `device->mutex`, in this order:
1. Not connected → NotConnected.
2. Cannot set → NotImplemented.
3. `!isfinite(value)` → InvalidValue.
4. Convert to "/s (RA: `value * ALPACA_RA_RATE_SCALE`, DEC 1:1). Outside the item's min/max → InvalidValue.
5. `value != 0 && device->mount.trackingrate != 0` → InvalidOperation.
6. Otherwise set `trackrateoffset_busy = true` and send `indigo_change_number_property_1(..., MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME, <item>, arcsec)`.
7. Unlock, then wait with a new static `wait_for_track_rate_offset()`, a copy of the `wait_for_geographic_coordinates` pattern (100 × 100 ms): not busy → `failed ? ValueNotSet : OK`; timeout → ValueNotSet.

The wait is on the property state, not on value equality, because drivers quantize (iOptron) or round-trip through another unit (system_alpaca).

## 7. Documentation

- **`indigo_docs/PROPERTIES.md`, mount table:** remove the `CUSTOM` row and the MOUNT_CUSTOM_TRACKING_RATE row. Add:
  `| MOUNT_TRACK_RATE_OFFSET | number | no | no | RA | yes | Hidden by default. Offset of the RA coordinate rate in "/s on top of MOUNT_TRACK_RATE (not scaled by cos DEC, positive increases RA); not saved by CONFIG. |`
  and `|  |  |  |  | DEC | no | DEC offset in "/s, positive north; count = 1 when the mount has no DEC offset. |`.
- **mount_ioptron section:** replace `MOUNT_CUSTOM_TRACKING_RATE` with `MOUNT_TRACK_RATE_OFFSET` in the list. Add one sentence: RA only; ranges per protocol; the offset is applied as the custom rate (`:RT4`/`:RR`) with the sidereal rate only; V3.0 reads it back with `:GTR`.
- **system_alpaca section:** rewrite the `X_ALPACA_OFFSET_RATE` sentence for `MOUNT_TRACK_RATE_OFFSET`: RA = RightAscensionRate × 15.0410686, DEC = DeclinationRate; defined with CanSetRightAscensionRate; DEC item only with CanSetDeclinationRate. Remove `MOUNT_CUSTOM_TRACKING_RATE` from the "stay hidden" list.
- **Alpaca agent section:** one sentence on the RightAscensionRate/DeclinationRate mapping and the InvalidOperation rule.
- **`indigo_test/DRIVER_TESTING_RULES.md`:**
  - Hidden list: `MOUNT_CUSTOM_TRACKING_RATE` → `MOUNT_TRACK_RATE_OFFSET`.
  - Replace "If visible, set a custom tracking rate and verify the value." with: "If `MOUNT_TRACK_RATE_OFFSET` is visible, set the RA offset (and DEC when it has two items), verify the device command or readback and the effect on the coordinates, and verify that a non-zero offset is refused where the device cannot combine it with the selected track rate."
  - l. 592: "guide/custom rates" → "guide rates, track rate offset".
- **`MIGRATION_STATUS.md`:** update only the `Sim / HW` counts of mount_ioptron, mount_simulator and agent_alpaca if their case counts change.
- No README change. The agent_alpaca README already claims ITelescopeV3.

## 8. Test plan

| Behaviour | Test file |
| --- | --- |
| Framework: property exists after `indigo_mount_attach`, 2 items RA/DEC, hidden, RW, ±3600 range, value 0; MOUNT_TRACK_RATE allocates 4 items (`SIDEREAL..KING`); default handler copies and sets OK; CONFIG save writes no `MOUNT_TRACK_RATE_OFFSET` entry | new `indigo_test/unit/test_mount_track_rate_offset.c` (add to the UNIT list in `indigo_test/Makefile` and to the indigo_test group in `indigo.xcodeproj/project.pbxproj`) |
| Simulator: property visible with 2 items, track rate count 4 without CUSTOM; offset set → OK; RA/DEC drift with the right sign and magnitude while tracking (e.g. RA +54 "/s, DEC +36 "/s for ~3 s, monotonic time, tolerance about 30 %); no offset drift with tracking off or while slewing; offset 0 stops drift; reconnect → 0 | `indigo_test/integration/test_mount_simulator.c` (replace l. 59, 297, 350, 386-390 and 822) |
| iOptron: per dialect visibility (hidden on 8406), count 1, min/max (±0.150410686 / ±7.5205343 / ±13.5369617); MOUNT_TRACK_RATE count 4 | `test_mount_ioptron_simulator.c` (dialect table: replace `custom_rate` with `double offset_max`, `track_rate_count` 4) |
| iOptron: offset set → `RT4` then exact `RR` string per protocol (e.g. +0.0752 "/s → `RR -00.0050` / `RR-00.0050` / `RR09950`); quantized readback value; no `ST1` from the offset handler; offset 0 → `RT0`; unchanged code is not resent | same file (replaces the cases at l. 1744-1760 and 2261-2270) |
| iOptron: non-zero offset with LUNAR/SOLAR/KING → offset ALERT, no RT/RR sent; LUNAR while offset ≠ 0 → per Q4 | same file |
| iOptron: V3.0 reconnect with the simulator in mode 4 and `RR19000` → SIDEREAL and offset −13.537; `:GTR` failure → offset ALERT (existing l. 1126); older protocol in mode 4 → per Q3 | same file (l. 1085-1092, 1120-1128) |
| iOptron MountSim: replace the custom-rate step | `indigo_test/mountsim/test_mount_ioptron_mountsim.c` l. 216 and 324-326 |
| system_alpaca: conversion both ways (set RA 7.5205343 "/s → PUT `RightAscensionRate=0.5`, telescope state 0.125 → 1.88013 "/s, compared with a tolerance, not `==`); DEC 1:1; count 2 with both capabilities; `partial` (no CanSetRightAscensionRate) → property not defined and nothing PUT; add or adjust a capability set with RA only → count 1 and no `declinationrate` PUT; SOLAR refusal message unchanged | `indigo_test/integration/system_alpaca/mount_cases.h` (`MOUNT_OFFSET_RATE` macro → `MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME`; l. 306, 354, 375-376, 396, 429, 459-463, 1047-1052, 1164, 1388) |
| agent_alpaca: can* flags from definition (missing / RO / count 1 / count 2); GET conversion and 0 when missing; PUT conversion of the request sent to a stub device; NotConnected, NotImplemented, InvalidValue (range, NaN), InvalidOperation (TrackingRate ≠ 0 with a non-zero value; 0 accepted); ALERT → ValueNotSet; OK → OK | `indigo_test/integration/test_agent_alpaca_mapping.c` (new case with a stub mount device, following `paired_device_change_property`) |
| Other drivers still hide or omit the property | replace the name in the hidden/absent lists of the files listed in section 1 (compile fix plus the unchanged negative assertion) |

Checks: `flow check` (unit plus the configured targeted checks). Integration targets to run: test-mount-simulator, test-mount-ioptron-simulator, test-system-alpaca-simulator, test-agent-alpaca-mapping, and the mount simulator suites whose lists changed. A recorded `tools/run_driver_test.py` run and a ConformU telescope run need the owner (Q7).

## 9. Version bumps
mount_ioptron 72 → 73 (.driver plus regenerated output), mount_simulator 30 → 31, system_alpaca 0x03000006 → 0x03000007, agent_alpaca 0x03000015 → 0x03000016. Check before finishing that each one is higher than on the base branch.

## Owner decisions (2026-12-18)

- **Q1:** iOptron multiplier = `1 − offset / 15.0410686` (positive offset = RA increasing); `:RR` fraction `−offset / 15.0410686` for HC8407/V1/V2. Agreed.
- **Q2:** ranges ±0.150410686 "/s (HC8407/V1/V2), ±7.5205 "/s (V2.5, 0.5..1.5 × sidereal), ±13.537 "/s (V3.0, 0.1..1.9 × sidereal). Agreed.
- **Q3 (a):** iOptron in mode 4 at connect without `:GTR` → send `:RT0#`, SIDEREAL with offset 0.
- **Q4 (b):** iOptron: selecting LUNAR/SOLAR/KING while the offset is non-zero is accepted and the offset is reset to 0 with a message (see section 3).
- **Q5:** the custom rate is not saved; a MOUNT_TRACK_RATE change (including a configuration load) that leaves no item selected, e.g. a saved `CUSTOM`, falls back to SIDEREAL. Implemented in the framework `MOUNT_TRACK_RATE` change handler (used by mount_simulator) and in the mount_ioptron `on_change`. Covered by a framework unit test and the ioptron simulator test.
- **Q6:** system_alpaca mounts with CanSetDeclinationRate show both RA and DEC; without CanSetRightAscensionRate the RA item is always reset to 0 (see section 5).
- **Units check:** ASCOM documents `RightAscensionRate` in seconds of RA per sidereal second ("an unfortunate early design choice … we never make breaking changes") and `DeclinationRate` in arcsec per SI second, so the RA scale 15.0410686 stays in both Alpaca drivers. Per ITelescope V4 the offsets apply only while tracking at sidereal rate: agent_alpaca GET `rightascensionrate`/`declinationrate` returns 0 while TrackingRate is not sidereal.
- **Q7:** ConformU is run later by the owner; no reservation is recorded for it. Recorded `tools/run_driver_test.py` runs: see the coordinator's question to the owner.
