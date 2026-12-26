# Design: moving targets and per-execution coordinates in the Planner Agent

Revision: 26.12.2026

Ticket: bcc0460e-78b9-495c-a77f-0e4ac473dccb

Author: design worker (Claude), for approval by Peter Polakovic

e-mail: *peter.polakovic@cloudmakers.eu*

Marks: **[V]** verified in the code at 2ba308b6a, **[M]** measured for this design (section 10), **[A]** assumption. File names are shortened: `_task.c` is `indigo_drivers/agent_planner/indigo_agent_planner_task.c`, and so on; `planner.c` is `indigo_agent_planner.c`.

## 1. Summary

- `@motion` adds ephemeris rates to a fixed `@target`. `@orbit` replaces `@target` and gives the position and the rates from orbital elements. The syntax is that of the Scheduler Agent, so a header can be copied between the two agents.
- The plan of an `@orbit` task uses its position at each time: constraints, spans, reachability, quality and meridian flip. The plan of a `@motion` task uses the fixed `@target`.
- At every dispatch the planner computes the topocentric J2000 position and the rates for that moment, stores the position in the execution record and passes the same position to the script in `planner_task`. A retry, a repeat and an urgent start each get new values.
- Each planned or started execution of a task with a position gets one new read-only line, `// @position <execution UUID> <RA> <Dec>`. History keeps it across edits and restarts. Older saved records have no line, and nothing is invented for them.
- Planning cost: up to 6 ms more for 128 orbit tasks on a 48 h grid that now takes 123 ms on an M3 Pro [M].
- The main limitation: the rates are constant during a run. A main-belt asteroid drifts 8" in 8 h, a near-Earth object at 0.07 AU 11" in 1 h [M]. Moving targets should use several short executions.
- No code outside `agent_planner` changes except `planner.html`, tests and documentation.

## 2. Questions for the owner

**Q1. Do executions with an ordinary fixed `@target` get the `@position` line too?** An older planner refuses a stored task with an unknown key, keeps its text verbatim and suspends automatic saving (`_task.c` key check, DESIGN 13.2) [V]. The tasks return after the next upgrade.

| Option | Consequence |
| --- | --- |
| A. All tasks with a position (recommended) | History shows where every run pointed, also after `@target` is edited, as the ticket asks. After a downgrade the older planner refuses every task that has such a record. |
| B. Only `@motion` and `@orbit` tasks | A downgrade affects only tasks that use the new keys. A past run of an ordinary task loses its position when `@target` is edited. |

Recommendation: A. The ticket asks for it, and a downgrade already fails for a task with `@defaults no` or a cancelled execution.

**Q2. What should the planner do about a run too long for constant rates?**

| Option | Consequence |
| --- | --- |
| A. Document it (recommended) | The guide gives the drift table of section 10 and advises short repeated executions. Nothing new appears in the agent. |
| B. Send a message at the start when the predicted drift over the run exceeds a limit | Costs one more position. Needs a limit, for example 10", as a new setting or a constant. It cannot know whether the body sets the rates more than once. |

Recommendation: A. B can be added later without a format change.

## 3. Task format

### 3.1 `@motion <ra_rate> <dec_rate> <unit>`

- `ra_rate` is dRA·cos(Dec) and `dec_rate` is dDec, as ephemerides list them. The unit is `arcsec/s`, `arcsec/min` or `arcsec/h`, in any letter case.
- Each rate is at most 3600 arcsec/s in every unit, the range of `MOUNT_TRACK_RATE_OFFSET`. Both rates may be 0.
- Kinds: ordinary and urgent. It requires `@target`. There is no default; without it the task has no motion.
- Canonical form: the rates as `format_number()` writes them (`_task.c:414`, at most 6 decimals), the unit in lower case. Values are rounded to 6 decimals when read, so the text is stable.

### 3.2 `@orbit <elements>`

One of three forms, chosen by the first word:

1. One line of `MPCORB.DAT` or `CometEls.txt`, read by `indigocat_orbit_parse_mpc()`.
2. `q <AU> e <ecc> i <deg> node <deg> peri <deg> T <date> [epoch <date>]`, when the first word is exactly `q`.
3. `a <AU> e <ecc> i <deg> node <deg> peri <deg> M <deg> epoch <date>`, when the first word is exactly `a`; only for e < 1.

- Pairs after the first may be in any order, each once. Names ignore letter case.
- Limits: q and a above 0 and at most 1000000, e 0..100, i 0..180, node, peri and M −360..360. Numbers are plain decimals without an exponent.
- A date is `YYYY-MM-DD.ddd` TT (years 1000 to 2999) or a JD (TT) 2000000..4000000. Angles refer to the ecliptic and equinox J2000.
- The value has at most 511 bytes, the limit of the MPC parser.
- Kinds: ordinary and urgent. It excludes `@target` and `@motion`.
- Canonical form: the text as written, without blanks at both ends. **Reason:** `format_number()` keeps 6 decimals, too few for some elements, and an MPC line should stay usable elsewhere. *Rejected:* writing the parsed elements again, which loses the designation and digits; collapsing blanks, which the parser accepts [M] but which destroys the MPC columns.

The keyword parser is written anew in `_task.c`, about 80 lines. *Rejected:* moving the Scheduler's `parse_orbit()` to `indigocat`, because that means a change outside this agent, and the two agents share no code by design.

### 3.3 Relations and errors

- `@altitude`, `@airmass`, `@hour_angle` and `@moon_separation` need `@target` or `@orbit` (now `_task.c:1524`).
- With `@orbit` the default of `@twilight` is `astronomical`, as with `@target` (`finish_defaults()`, `_task.c:1432`).
- In a hook both keys are refused by the present kind check.

Errors keep the present form `line <n>: @<key>: <problem>`. The exclusion is reported at the later of the two lines.

| Case | Problem text |
| --- | --- |
| bad `@motion` value | `expected '<ra_rate> <dec_rate> <unit>' with rates of at most 3600 arcsec/s and the unit arcsec/s, arcsec/min or arcsec/h` |
| `@motion` alone | `requires @target` |
| bad `@orbit` value | `expected an MPC one-line orbit (MPCORB.DAT or CometEls.txt), 'q AU e ecc i deg node deg peri deg T date [epoch date]' or 'a AU e ecc i deg node deg peri deg M deg epoch date'` |
| `@orbit` with `@target` | `@orbit and @target are exclusive` |
| `@orbit` with `@motion` | `@orbit and @motion are exclusive, the motion is computed from the orbit` |
| a constraint without a position | `requires @target or @orbit` |

### 3.4 Examples

```
// @target 10:25:55.6 +35:07:23
// @motion 45.2 -12.8 arcsec/h

// @orbit 0012P         2024 04 21.2225  0.782051  0.954755  199.0392  255.8698   74.1364  20261221   5.0  6.0  12P/Pons-Brooks

// @orbit 00004    3.25  0.15 K2669  81.19019  151.46856  103.70135    7.14393  0.0902037  0.27161836   2.3613660  0 E2026-U73

// @orbit q 0.782051 e 0.954755 i 74.1364 node 255.8698 peri 199.0392 T 2024-04-21.2225 epoch 2026-12-21

// @orbit a 2.3613660 e 0.0902037 i 7.14393 node 103.70135 peri 151.46856 M 81.19019 epoch 2026-06-09
```

A body for both keys:

```js
var sequence = new Sequence(planner_task.name);
sequence.set_track_rate("SIDEREAL");
sequence.precise_goto(5, planner_task.ra, planner_task.dec);
sequence.set_object_motion(planner_task.ra_rate, planner_task.dec_rate, planner_task.rate_unit);
sequence.capture_batch("12P", 20, 120);
sequence.reset_track_rate_offset();
sequence.start();
```

## 4. Position and planning

### 4.1 Definition

- Position: astrometric J2000 from `indigocat_orbit_astrometric()`, two-body motion with light time, without aberration. This is the frame of `@target`, and `slew()` takes it unchanged.
- **Topocentric** when the site is known, otherwise geocentric. Planning always has a site; only an estimate can run without one.
- *Rejected:* geocentric positions for the plan, as the Scheduler uses. The observer costs 0.08 µs per time [M], and the parallax reaches 0.4° at 0.005 AU [M]. With one definition the predicted position equals the supplied one when a run starts on time.
- Rates: `indigocat_orbit_motion()`, also topocentric, in arcsec/h, clamped to 3600 arcsec/s with a log message.

### 4.2 Where the code assumes a fixed target

| Place [V] | Now | Change for `@orbit` |
| --- | --- | --- |
| `planner_sky_target_prepare()` `_sky.c:192` | precesses `@target` once at the grid start | takes hourly positions, precesses each to date, interpolates RA and Dec linearly |
| `planner_sky_sample_at()` `_sky.c:202` | constant RA and Dec | position at `state->time`; altitude, airmass, hour angle and Moon separation follow |
| `track_check_at()` `_sky.c:615` | same constants off the grid | same function, so exact ends of runs and spans follow |
| `planner_sky_reachable()` `_sky.c:349` | culminations from one Dec at t0 | highest upper and lowest lower culmination over [t0, horizon end] |
| `point_quality()` `_sky.c:766`, `prepare_prefix()` `_plan.c:662` | altitude / transit altitude | the divisor is the highest upper culmination over the horizon, one constant per plan |
| `run_flip()` `_plan.c:622`, `flip_pause()` `_plan.c:602` | hour angle at the start plus sidereal time | hour angle at the end reduced by the change of RA during the run |
| `runnable_at_now()` `_exec.c:715` | prepare and sample at now | one exact position for now |
| `prepare()` `_plan.c:1519`, `prepare_urgent()` `_plan.c:1487` | reachability before the grid exists | the hourly Earth and site positions are made first and shared with the grid |

- **Nothing else needs a change.** COMPACT, ALTITUDE, urgent reservations, the latest start and urgent ranking work on spans, checks and quality, which come from the track. The planner has no slew cost and no grouping of targets [V].
- `planner_sky_track_spans()` (`_sky.c:718`) assumes at most one change of a check per 60 s. That still holds: 2° per hour is 2' per grid step.
- A fixed target must give the same numbers as before, bit for bit. The present unit tests check this unchanged.
- **Unreachable** holds for an orbit only for this horizon. The executions stay outstanding, as now, and the next planning run judges them again.
- `@motion` changes nothing in planning. Its `@target` is the position at the time the run starts, also for a repeat or a later night. The guide says so.

### 4.3 Shared samples, accuracy and cost

The grid gets an array of hourly Earth and site positions, common to all its orbit tasks. Outside that array the position is computed directly.

| Hourly interpolation, largest error [M] | Vesta, 1.7 AU | 12P, 1.6 AU | Eros, 0.21 AU | Phaethon, 0.07 AU | 1994 PC1, 0.013 AU |
| --- | --- | --- | --- | --- | --- |
| arcsec | 0.03 | 0.04 | 0.25 | 2.8 | 20 |

The planner samples constraints every 60 s, in which the sky turns up to 15'. An error of 20" is therefore irrelevant for the plan. Predicted and supplied coordinates are computed directly, without interpolation.

| 128 tasks on an M3 Pro [M] | 16 h grid | 48 h grid |
| --- | --- | --- |
| present grid and 128 tracks | 41-45 ms | 123 ms |
| added, hourly positions | 2.0 ms | 5.8 ms |
| added, positions every 10 min | 9 ms | 28 ms |

- *Rejected:* 10 min positions, 5 times the cost without a use; a position at every grid point, about 220 ms more by calculation.
- Predicted coordinates cost about 15 µs per planned execution. A horizon holds at most 2880 executions of one minute, so at most about 45 ms by calculation; a usual plan needs less than 1 ms.
- Raspberry Pi: not measured. With a factor of 5 to 10 [A], 128 orbit tasks add 30 to 60 ms to a plan of 0.6 to 1.2 s. The relative cost, about 5 %, does not depend on that factor much.

**Accuracy of the orbit itself**, from the stored JPL Horizons comparison in `indigo_test/unit/test_indigocat_orbit.c` [V], which passes [M]:

- below 2" at the epoch for objects farther than about 0.07 AU;
- up to 17" at 60 days from the epoch for Eros and Phaethon;
- up to about 2' within 60 days for 1994 PC1 (0.013 AU), and useless around a grazing approach such as Duende.

**Old elements.** When the epoch is more than 120 days from the start of the plan, the planner sends once `Task <uuid>: its orbital elements are for YYYY-MM-DD, <n> days from now; the computed positions may be off, update the elements`. The task still runs. The message repeats after an edit of the elements or a restart. Elements without an epoch give no message. This is the Scheduler's rule.

## 5. Values for scripts

`planner_task` (`_exec.c:173`) gets three more fields:

| Task | `ra`, `dec` | `ra_rate`, `dec_rate` | `rate_unit` |
| --- | --- | --- | --- |
| no position | absent | absent | absent |
| `@target` | header value | absent | absent |
| `@target` and `@motion` | header value | header values | `s`, `min` or `h` |
| `@orbit` | position at dispatch | rates at dispatch | `h` |

- **Time of the values.** `dispatch()` (`planner.c:2879`) receives `now`, which becomes the start of the record. The position is computed for that `now`, stored in the record and passed to `planner_script_run()`.
- **Recomputed at every dispatch:** first start, repeat, retry, urgent start, and the new start after an interruption. The waits for the task defaults and for clearing the tracking offset come before `dispatch()` (`planner.c:3334-3339`, `3435-3440`) [V], so they do not age the values.
- **Delay after dispatch.** Default steps, the slew, centring or a pause still pass before the body applies the rates. The object then stands off by rate × delay: after 5 min 1" for Vesta, 14" for 12P at 169"/h, 190" for Phaethon at 2300"/h. This is a constant pointing error, not trailing. The guide advises to put `set_object_motion()` right after the slew.
- *Rejected:* a position predicted for an assumed end of the slew, because the planner does not know what the body does first; computing the orbit in `Sequencer.js`, which is a change outside this agent.
- **Estimates** get the values for the time of the estimate and store nothing. The rates must be present, because `set_object_motion()` throws without them when the sequence is built (`Sequencer.js:512`) [V].

## 6. Records

### 6.1 Format

`planner_execution` gets `has_position`, `ra` and `dec`. Both the published and the stored form write one line per record that has a position, after all `@execution` lines and before the `@record` lines:

```
// @position 0b9d3a52-3d0e-4c55-9d0c-6f1f3a1f7a10 07:11:04.0 +20:06:41
```

- RA to 0.1 s and Dec to 1", the format of `@target`. The record holds the rounded value, so it does not change on a restart. The script gets the unrounded one.
- `@position` is a read-only key: ignored in a client's text, accepted only from the configuration restore. The restore refuses an unknown UUID, a second line for one UUID and an invalid position, like `@record`.
- *Rejected:* a new field in `@execution`, because its last field is free text and `planner.html` and other clients split it by position; a new field in `@record`, because clients never see that line.
- The rates are not stored. The ticket asks for coordinates only.

### 6.2 Life cycle

| Event | Position |
| --- | --- |
| planned (`assign()`, `_plan.c:1297`) | predicted for the planned start; for a fixed target, `@target` |
| re-planned | computed again; the same for the same start |
| withdrawn, or window expired before a start | cleared |
| started (`planner_exec_run()`, `_exec.c:522`) | replaced by the supplied position |
| succeeded, failed, cancelled by ABORT_TASK | kept, never changed again |
| returned to the plan after a refused start or an interruption (`planner_exec_return()`, `_exec.c:560`) | cleared together with its start; the next start sets a new one |
| edit of the task | started records keep theirs; planned ones are withdrawn if the edit affects the plan |
| hook | never set |

- An edit of `@orbit` or of `@target` affects the plan. An edit of `@motion` alone does not, because planning does not use the rates. An urgent task is not planned, so it gets its position at the start.
- **Older records** have no line. The position stays unknown, and clients show nothing. *Rejected:* filling it from the present `@target`, which may have been edited since.
- **Older planner, newer file:** see Q1.

### 6.3 Size

A line takes 71 bytes. A record then takes about 351 bytes instead of about 280 in the store form. The limit of 523264 bytes is reached at about 1490 records instead of 1870 with empty descriptions, and at about 610 instead of 660 with the longest ones (by calculation). The present report of a task that is too large stays.

## 7. Effect on other functions

| Function | Effect |
| --- | --- |
| Duration estimate | Unchanged: it depends on the body. An edit of the header alone does not repeat it, as now for `@target`. |
| Task defaults | None. They run before the body's steps, so they only add to the delay of section 5. |
| Clearing the tracking offset (DESIGN 8.4) | None. It already clears the offset around every run. |
| ABORT_TASK | The cancelled record keeps the supplied position. |
| Restart recognition | None. The record is saved with its position before the script is sent [V], so an adopted run keeps it. |
| Pause while waiting | The later start computes new values. |
| Pause during a run | The mount keeps the applied rates; the drift of the whole time applies. |
| Unsupported mount | `set_object_motion()` fails without `MOUNT_TRACK_RATE_OFFSET` or within 1° of the pole [V]; the execution fails with that reason. |

## 8. Page, documentation, version

- **`indigo_server/resource/planner.html`:** `position` becomes a read-only key (line 186), otherwise the page would send the lines back and see false conflicts. `motion` and `orbit` join the keys not allowed for a hook (191). The default of `@twilight` and the visible sky constraints depend on `@target` or `@orbit` (335, 641 ff.).
- The target section gets a choice between coordinates and orbital elements. Rates and unit have their own row, separate from chips. Choosing an object writes `@target` and removes `@orbit`. Each execution shows its position, called planned or at start.
- **Documents:** `agent_planner/doc/DESIGN.md`, `INDIGO_PLANNER_GUIDE.md` (keys, examples, accuracy, drift table, short executions), `INDIGO_AGENTS.md`, `PROPERTIES.md` (rows `AGENT_PLANNER_ADD_TASK` and `AGENT_PLANNER_TASKS`), `mcp/agents/planner.md`, `mcp/agent-catalog.md`, `MIGRATION_STATUS.md` (not its Comment column).
- **Driver version:** `0x03000018` to `0x03000019`. No property is added.
- **Outside `agent_planner`:** only the page, tests and documents above. No change in `indigocat`, `Sequencer.js`, `agent_scheduler`, project files or the generator. The MCP agent embeds the two MCP documents, so it must be rebuilt.
- **INDIGO A1** is a separate application. Its planner editor must ignore `@position` and offer the new keys. I did not check how it treats an unknown line [A].

## 9. Tests, order of work, risks

### 9.1 Tests

| Acceptance point | Test |
| --- | --- |
| Parsing | `test_agent_planner_task.c`: three units, limits, all three orbit forms, any order of pairs, every error of 3.3, hooks |
| Round trips | same file: published text written back, store form read and written again, an MPC line unchanged, text of 511 and 512 bytes |
| Position against independent values | `test_agent_planner_sky.c`: positions and rates of Vesta, 12P, Phaethon and Apophis, the last two also from Mauna Kea, against the JPL Horizons values stored in `test_indigocat_orbit.c` |
| Time-dependent constraints | same file: altitude, hour angle and Moon separation of an orbit against Horizons elevation and position, retrieved once and stored; the network is not used by the test |
| Fixed target unchanged | all present unit tests of sky, plan and altitude pass without edits to their numbers |
| Placement | `test_agent_planner_plan.c` and `_altitude.c`: a fast object reachable only late in the night, quality, a flip that appears only because RA changes, an urgent reservation, both strategies |
| Script values | `test_agent_planner_exec.c`: table of section 5. `test_agent_planner_scripting.c` with the real Scripting Agent: values in the body equal the record; a repeat, a retry and an urgent start get new ones |
| History | `_task.c` and `test_agent_planner_config.c`: every row of 6.2, an edit of the target after a run, a reload, a stored file without `@position` |
| Page | `test_planner_page.js`: read-only key, form, object selection, display with and without a position |
| Cost | `bench_planner_plan.c`: 128 orbit tasks; run also on a Raspberry Pi if one is available |

The final run is `python3 tools/run_driver_test.py agent_planner`.

### 9.2 Order of work

Each step builds and passes its tests. The parser comes after the sky code, so no step accepts a key that planning ignores.

1. Time-dependent target in `_sky.c`, with model fields set directly by the tests; reachability, quality and flip.
2. `@motion` and `@orbit` in the parser, writer and edit; the message about old elements.
3. `@position`: model, writer, restore, life cycle.
4. `planner_task` values and `dispatch()`.
5. Page and its test.
6. Documents, version, benchmark, recorded run.

### 9.3 Risks

- **A changed plan for fixed targets.** Step 1 touches the core of planning. The unchanged unit tests are the guard.
- **Wrong frame or sign.** The Horizons values, topocentric included, are independent of the solver.
- **A downgrade** refuses tasks (Q1).
- **User expectation.** Two-body orbits and constant rates are not enough for a very close approach. The guide says it plainly.

## 10. Measurements

Made on 2026-12-26 on an Apple M3 Pro with copies of the planner sources and the built `libindigocat`, outside the repository. One position with a shared Earth takes 0.2 to 0.8 µs, the Earth 14 µs, a position with rates 26 µs.

Largest drift of the object from a pointing that keeps the topocentric rates of the start, over starts through 24 h, at a site in Bratislava:

| Object, distance | Motion | 1 h | 2 h | 4 h | 8 h |
| --- | --- | --- | --- | --- | --- |
| Vesta, 1.7 AU | 14"/h | 0.1" | 0.6" | 2.2" | 8" |
| 12P/Pons-Brooks, 1.6 AU | 169"/h | 0.1" | 0.6" | 2.3" | 9" |
| C/2023 A3, 0.5 AU | 686"/h | 1.7" | 7" | 27" | 108" |
| Eros, 0.21 AU | 149"/h | 1.0" | 4" | 16" | 57" |
| Phaethon, 0.07 AU | 2300"/h | 11" | 45" | 178" | 699" |
| 1994 PC1, 0.013 AU | 7365"/h | 80" | 324" | 1322" | 5387" |

Geocentric rates would give 7" instead of 1" after 1 h for Eros, which is another reason for topocentric values.

**Assumptions left:** the speed factor of a Raspberry Pi; the behaviour of INDIGO A1 with an unknown line; that mounts apply the offset as `Sequencer.md` describes, which no measurement here covers.
