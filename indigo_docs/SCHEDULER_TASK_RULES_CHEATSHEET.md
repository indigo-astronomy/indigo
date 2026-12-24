# INDIGO Scheduler Agent Task Rules Cheatsheet

Revision: 22.12.2026

Author: **Rumen G. Bogdanovski**

e-mail: *rumenastro@gmail.com*

What goes in a task header, what each key defaults to, and how the keys depend on and change one another. The full rules are in [INDIGO_SCHEDULER_GUIDE.md](INDIGO_SCHEDULER_GUIDE.md).

- [Anatomy of a typical task](#anatomy-of-a-typical-task)
- [All keys](#all-keys)
- [How the keys connect](#how-the-keys-connect)
- [What happens when a run is interrupted](#what-happens-when-a-run-is-interrupted)
- [Recipes](#recipes)
- [Gotchas](#gotchas)

## Anatomy of a typical task

```js
// @task       M31 LRGB
// @priority   normal 60
// @target     00:42:44.3 +41:16:09
// @altitude   > 30
// @moon       > 40 width 7
// @twilight   astronomical
// @repeat     2 every 30
// @retry      1 after 15
// @transparency clear
// @conditions abort

// the blank line above ends the header
var sequence = new Sequence(scheduler_task.name);
sequence.precise_goto(5, scheduler_task.ra, scheduler_task.dec);
sequence.start_guiding();
sequence.select_filter("L");
sequence.capture_batch(20, 300);
sequence.stop_guiding();
sequence.start();
```

1. **Header:** `// @key value` lines at the top. Only `@task` is required. Every key may appear once, and keys are not case-sensitive.
2. **End of header:** the first line that is not a header line, such as a blank line, code or `// a plain comment`. A `// @key` after that belongs to the body and is ignored.
3. **Body:** a `Sequencer.js` sequence ending with `sequence.start()`. Before it runs, the scheduler defines `scheduler_task.name`, `.ra` and `.dec` (only with `@target` or `@orbit`), `.ra_rate` and `.dec_rate` as written with their unit `.rate_unit` (`"s"`, `"min"` or `"h"`, only with `@motion` or `@orbit`), and `.run`. For `@orbit` the position seen from the site and the rates in `"h"` are computed at the start of each run.
4. **Duration estimate:** after every upload or edit the scheduler runs the body once to estimate the duration. In that pass `sequence.start()` executes nothing; it only adds up the times of the steps. Code outside sequence steps, such as a direct property change, still runs in that pass, so the body must only add steps to the sequence and leave every action to them.
5. **Upload:** `indigo_prop_tool set_script -s "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=m31.task"`

## All keys

Comparison signs are required: write `@altitude > 30`, not `@altitude 30`; `>=` and `<=` mean the same. RA is in hours, Dec in degrees, J2000, either sexagesimal or decimal. Times are UTC.

### Identity and choice

| Key | Syntax | Default | What it does |
|---|---|---|---|
| `@task` | `name` | required | 1–40 bytes, no `\|`. Unique, not case-sensitive. Names the sequence through `scheduler_task.name` |
| `@priority` | `urgent\|high\|normal\|low [0-100]` or `hook` | `normal 50` | The class decides first, then the score within the class. `urgent` ignores the level and interrupts. `hook` takes no level |
| `@enabled` | `yes\|no` | `yes` | A disabled task is kept but never selected |

### Target and sky geometry

These need `@target` or `@orbit`, except `@twilight`.

| Key | Syntax | Default | What it does |
|---|---|---|---|
| `@target` | `ra dec` | none | The target must be above 0° and within `MIN_ALTITUDE`/`MAX_ALTITUDE`. Enables quality, bonuses and airmass scaling. Not with `@orbit` |
| `@orbit` | MPC line (`MPCORB.DAT`, `CometEls.txt`) \| `q AU e ecc i deg node deg peri deg T date [epoch date]` \| `a AU e ecc i deg node deg peri deg M deg epoch date` | none | Comet or asteroid orbit, J2000 ecliptic; the keyword forms start with `q` or `a`, the other pairs in any order; dates `YYYY-MM-DD.ddd` TT or JD. Acts as a `@target` that moves: the plan and every limit follow the orbit, and each run gets the topocentric position and rates. Not with `@target` or `@motion`. Epoch more than 120 days away: a message, the task still runs |
| `@altitude` | `> deg` (0–90) | off | Minimum altitude. The larger of this and `MIN_ALTITUDE` (default 20°) applies |
| `@airmass` | `< value` (1–100) | off | Maximum airmass |
| `@ha` | `from .. to` (h, ±12) | off | Allowed hour angle. `from > to` wraps across 12h, e.g. `10 .. -10` |
| `@moon` | `> deg [width days]` | off | Minimum Moon distance 0–180°. With `width w`: d / (1 + (t/w)²), t = days from full moon. Ignored while the Moon is down |
| `@illumination` | `< percent` | off | Maximum Moon illumination. Ignored while the Moon is down |
| `@twilight` | `none\|civil\|nautical\|astronomical` | `astronomical` with `@target`, else `none` | Sun below −6°, −12° or −18°. Without a target the task may run in daylight |
| `@motion` | `ra_rate dec_rate arcsec/s\|arcsec/min\|arcsec/h` | none | Comet or asteroid rates as the ephemeris lists them: dRA·cos(dec) and dDEC, each at most 3600 arcsec/s. Only passed to the body as written in `scheduler_task.ra_rate`/`.dec_rate`, the unit as `.rate_unit` (`"s"`, `"min"`, `"h"`); the plan keeps the fixed `@target`. Not with `@orbit` |

### Time

| Key | Syntax | Default | What it does |
|---|---|---|---|
| `@window` | `[start] .. [end]` | open | `YYYY-MM-DD HH:MM` is absolute and expires; `HH:MM` is nightly. Both ends use the same form. The whole run must fit |
| `@duration` | `minutes` (1–1440) | estimated | A forecast, not a limit. Source order: set, measured, estimated, 60 min |

### Runs and interruptions

| Key | Syntax | Default | What it does |
|---|---|---|---|
| `@repeat` | `count [every min]` | `1` | Successful runs needed (1–10000), at least `every` minutes from the end of one run to the start of the next |
| `@retry` | `count [after min]` | `0` | Reruns after failures (0–100), shared by all repeats. `after` is the delay |
| `@preempted` | `retry\|fail` | `retry` | What an interruption does: an urgent task, the unsafe hold or this task's own `@conditions abort` |
| `@defaults` | `yes\|no` | `yes` | `no` runs the task without the [restore defaults task](INDIGO_SCHEDULER_GUIDE.md#the-restore-defaults-task). Hooks never get it |

### Measured sky conditions

These come from the Auxiliary Agent.

| Key | Syntax | Default | What it does |
|---|---|---|---|
| `@transparency` | `photometric\|clear\|cirrus\|any` | `clear` | Worst cloud level accepted, from `AUX_CLOUD`. A level accepts every better one. No data counts as clear |
| `@sky` | `> mag/arcsec²` (0–25) | off | Darkest sky needed, from `SKY_BRIGHTNESS`. A missing reading passes |
| `@seeing` | `< arcsec` (0–5) | off | Worst seeing accepted, from `SEEING`, scaled as seeing × airmass^0.6 with `@target`. A missing reading passes |
| `@conditions` | `continue\|abort` | `continue` | What a condition failing during a run does. `abort` acts once the failure has lasted `CONDITIONS_HOLD` |

### Data

| Key | Syntax | Default | What it does |
|---|---|---|---|
| `@folder` | `name\|none` | the `FOLDER` switch | Subfolder `<base>/<name>/`, or `<base>/<project>/<name>/` with `PROJECT`, which tasks may share. `none` leaves the Imager Agent's folder alone |
| `@observer` | text (1–56) | no header | FITS `OBSERVER`. A quote counts as two characters |
| `@pi` | text (1–56) | no header | FITS `PI_NAME` |
| `@project` | text (1–56) | no header | FITS `PROPID`; the project folder with the `PROJECT` switch |

## How the keys connect

Most surprises come from one key changing what another means.

### `@target` unlocks and changes

`@orbit` does all of this too, with the moving position.

- Required by `@altitude`, `@airmass`, `@ha`, `@moon`, `@illumination` and `@motion`.
- Makes `@twilight` default to `astronomical`; without a target it defaults to `none`.
- Brings in `MIN_ALTITUDE` 20° and `MAX_ALTITUDE`, even without `@altitude`.
- Scales `@seeing` to the airmass. Without a target the zenith value counts as it is.
- Gives the altitude bonus, the few-runnable-nights bonus, run quality and the VISIBILITY placement. Without a target the task runs as early as the plan has room.
- A target that can never meet the limits is flagged `unreachable`.

### `@duration` sets the length every constraint is checked over

- Every constraint must hold from the start to the expected end, so a long run needs a long clear stretch.
- The whole run must fit in `@window`.
- Feeds the night plan and the 48-hour forecast limit (`beyond the forecast`).
- Never stops a run. A run is planned to fit its constraints for its whole `@duration`, so keep the duration accurate instead of cutting runs short in the body.
- For a hook, places a night hook in the night plan.

### `@altitude` vs the global limits

- Effective minimum = max(`@altitude`, `MIN_ALTITUDE`); below 20° it has no effect unless you lower `MIN_ALTITUDE`.
- `MAX_ALTITUDE` not above `@altitude` makes the task `unreachable`.
- It only rules out times; quality is always measured against the culmination.

### `@transparency`, `@sky`, `@seeing` with each other and the plan

- Checked at the start, against the readings of that moment, for urgent tasks too. A condition counts as met after `CONDITIONS_HOLD` (10 min) without failure.
- The default `clear` means **every** task waits on cirrus once a cloud sensor exists. Narrowband: use `cirrus` or `any`.
- `photometric` never runs without a sensor that reports photometric sky.
- The plan assumes the current readings persist. A failing cloud level or `@sky` leaves the task `unplanned`; a failing `@seeing` plans the run only where the target stands high enough.
- Readings older than `CONDITIONS_STALE` count as missing, which passes.

### `@sky`: pair with `@moon` or `@illumination`

- The scheduler does not predict moonlight, so `@sky` alone is only a check at the decision.
- Add `@moon > 60` or `@illumination < 30` so the task is planned around the Moon, and keep `@sky` as the measured check.
- Without them, a planned task waits when the Moon rises and the plan is remade.

### `@conditions abort` hands over to `@preempted`

- Aborts a run whose measured condition has failed for `CONDITIONS_HOLD`; also an urgent run.
- Then `@preempted` decides: `retry` returns the task to RETRY after its `@retry` `after` delay without using a retry, and `fail` fails it.
- It does nothing without a measured condition: `@transparency any` with no `@sky` or `@seeing`.
- A paused run is aborted only after the resume.

### `@motion` needs the body and a short `@window`

- The scheduler only passes the rates; the body applies them after its slew with `set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit)`. Without that step the target is tracked at the selected track rate.
- `slew()` and `precise_goto()` unpark the mount and leave it tracking, so the body needs no `unpark()` or `enable_tracking()`, and no `reset_track_rate_offset()`, see below.
- The scheduler does not reset `MOUNT_TRACK_RATE`. If another task selects a non-sidereal rate, put `set_track_rate("SIDEREAL")` in the [restore defaults task](INDIGO_SCHEDULER_GUIDE.md#the-restore-defaults-task).
- Prefer `@orbit`, which needs no fixed `@target` and no nightly edits: the plan follows the orbit and the run gets the position and the rates. The body is the same.
- Every constraint and the plan use the fixed `@target`, not the moving position. Keep `@window` short around the time `@target` was computed for, and update `@target`, `@motion` and `@window` every night.
- The scheduler sets `MOUNT_TRACK_RATE_OFFSET` of the Mount Agent to 0 before and after every run of a task or hook, whatever ended it (done, failed, preempted, aborted, unsafe). A mount without the property is skipped without error, but `set_object_motion()` fails on it.

### `@repeat` and `@retry` share one budget

- The task is `DONE` after `count` successful runs; other tasks may run in between.
- All repeats share the retries. With `@retry 2`, the third failure makes the task `FAILED`; `RESET` gives the retries back.
- VISIBILITY keeps the `every` spacing and the retry delays.
- Interruptions (`@preempted retry`) never use a retry.

### `@priority` changes which keys are allowed

- `hook` rejects `@window`, `@repeat`, `@retry`, `@preempted`, `@defaults`, every geometry key and every measured key. It keeps `@enabled` (`no` disables the hook task), `@target`, `@duration` and the data keys; of the data keys only `@folder` takes effect, below the `@project` folder with `PROJECT`.
- `urgent` ignores the level but keeps every constraint, measured ones included.
- A one-off urgent task (`AGENT_SCHEDULER_URGENT_TASK`) ignores `@repeat` and `@retry` and cannot be a hook.
- Within a class: score = level + setting + altitude + lookahead bonuses. Raise the level of a task that keeps losing.

### `@window`: the form decides the lifetime

- Dated: absolute. After its end the task is `EXPIRED`, but a running task is not stopped.
- Times only: nightly, never expires. `22:00 ..` means until midnight UTC; across midnight, give both ends.
- Combines with `@twilight` as AND: both must hold for the whole run.

### `@folder`, `@observer`, `@pi`, `@project` depend on `AGENT_SCHEDULER_DATA`

- `@folder name` applies whether `FOLDER` is on or off; `none` overrides `FOLDER` and `PROJECT` on.
- `PROJECT` puts the folder below one named after `@project`: `<project>` alone, `<project>/<name>` with `FOLDER` or `@folder name`; a task without `@project` has no project folder.
- The FITS keys are written only while `FITS` is on.
- Give lights and flats the same `@folder` to share a folder.

## What happens when a run is interrupted

Three things can stop a running task. `@preempted` decides between retry and fail in every case; only the delay before the retry differs.

| Interruption | Trigger | `@preempted retry` | `@preempted fail` |
|---|---|---|---|
| Urgent task | An urgent task can start; never interrupts another urgent task or a hook | RETRY, after its `@retry` delay if any; no retry used | FAILED |
| Unsafe hold | `AGENT_AUX_SAFETY` Alert, e.g. overcast or rain | RETRY, no delay, runs after the hold; no retry used | FAILED |
| `@conditions abort` | Own measured condition failed for `CONDITIONS_HOLD` | RETRY, after its `@retry` `after` delay; no retry used | FAILED |

A one-off urgent task with `retry` stays in the list; with `fail` it leaves the list and counts in `URGENT_FAILED`. After every interruption, as after every other end of a run, the track rate offset of the mount is set to 0. Overcast is unsafe (the Auxiliary Agent's `AUX_WEATHER_SAFETY`); cirrus and a bright sky are not, and only the measured keys react to them.

## Recipes

**Broadband galaxy, clear and dark.** Planned around the Moon, checked on the measured sky, stops when clouds come.

```js
// @task M51 LRGB
// @target 13:29:52.7 +47:11:43
// @altitude > 40
// @illumination < 30
// @transparency clear
// @sky > 20.5
// @seeing < 2.5
// @conditions abort
```

**Narrowband, fills cirrus nights.** A small Moon width tolerates moonlight; `cirrus` keeps it running through thin clouds.

```js
// @task NGC 7000 Ha
// @priority normal 40
// @target 20:59:17 +44:31:44
// @altitude > 40
// @moon > 30 width 3
// @transparency cirrus
// @duration 120
```

**Variable star near the meridian.** Nightly window across midnight, ten runs spaced 30 minutes apart.

```js
// @task SS Cyg
// @priority high 20
// @target 21:42:42.8 +43:35:10
// @ha -2 .. 2
// @twilight nautical
// @window 20:00 .. 04:00
// @repeat 10 every 30
// @retry 3 after 5
// @duration 5
```

**Flats at dusk, no target.** No `@target` means no twilight limit. `any` stops a cloud sensor from blocking it. Shares the folder with the M31 lights.

```js
// @task Sky flats
// @priority high 90
// @window 16:30 .. 17:10
// @duration 20
// @transparency any
// @folder M31
```

**Comet with a short window.** Rates copied from JPL Horizons (`dRA*cosD`, `d(DEC)/dt`), `@target` for the middle of the window; the body applies the motion after the slew. For a solver-assisted precise goto use `precise_goto(5, scheduler_task.ra, scheduler_task.dec)` instead of `slew()`.

```js
// @task C/2025 A1
// @target 10:25:55.6 +35:07:23
// @motion 45.2 -12.8 arcsec/h
// @window 2026-12-18 19:00 .. 2026-12-18 21:00
// @altitude > 30
// @duration 45

var sequence = new Sequence(scheduler_task.name);
sequence.slew(scheduler_task.ra, scheduler_task.dec);
sequence.set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit);
sequence.capture_batch(30, 60);
sequence.start();
```

**Hook task.** Name it in `AGENT_SCHEDULER_HOOKS`, e.g. `IDLE=Park;SHUTDOWN=Park`. Upload it before naming it, so it never starts as a task.

```js
// @task Park
// @priority hook
// @duration 5
```

**Urgent follow-up.** Submit through `AGENT_SCHEDULER_URGENT_TASK`. It waits for its own constraints, then interrupts the running task.

```js
// @task SN 2026abc
// @target 13:29:52.7 +47:11:43
// @altitude > 20
// @duration 30
```

## Gotchas

- **Header:** a repeated key, a missing comparison sign or a line over 255 bytes rejects the upload, and nothing is stored.
- **Header:** `@ha 22 .. 2` is invalid (range ±12). Write `@ha 10 .. -10` for a range that wraps.
- **Header:** `@priority hook 50` is an error: a hook takes no level.
- **Header:** `@motion` without `@target`, a unit other than `arcsec/s`, `arcsec/min` or `arcsec/h`, and a rate in exponent form (`1e2`) are errors.
- **Comets:** the rates must be the on-sky RA rate dRA·cos(dec) as ephemerides list it, not the rate of the RA coordinate; `set_object_motion()` converts it at the mount's declination.
- **Clouds:** every task defaults to `@transparency clear`. Without a cloud sensor this costs nothing: a missing reading counts as clear, so no task waits. Once a cloud sensor reports, every task without its own `@transparency` waits while the sky is cirrus or worse. Write `@transparency cirrus` or `any` on tasks that can run through thin cloud. A reading that stops arriving is used for `CONDITIONS_STALE` minutes (default 10) and then counts as missing, that is, as clear.
- **Altitude:** `@altitude > 15` does nothing while `MIN_ALTITUDE` is 20.
- **Daylight:** a task without `@target` and without `@twilight` can run in daylight.
- **Body:** the body also runs for the duration estimate, where `sequence.start()` executes nothing. Anything done outside sequence steps, such as setting a property directly, would happen during the estimate too. Put every action in a sequence step.
- **Body:** settings carry over between tasks. Set filter, binning and so on in every task, or put the setters every task needs, such as the camera mode, gain, offset, frame type and track rate, in the [restore defaults task](INDIGO_SCHEDULER_GUIDE.md#the-restore-defaults-task) (`AGENT_SCHEDULER_HOOKS.DEFAULTS`). Its steps run at the start of every task run, not of hook runs; only setters, `enable_tracking()` and `disable_tracking()` are allowed. They run before the task's `unpark()`: on a parked mount `enable_tracking()` fails the run.
- **Body:** use `capture_batch(count, exposure)` and `capture_stream(count, exposure)`; the forms with a name template are not recommended, the template stays set for the following tasks. Set it once with `set_file_template()` in the [restore defaults task](INDIGO_SCHEDULER_GUIDE.md#the-restore-defaults-task); `%o` stands for the task name.
- **Body:** do not change the meridian flip in a task. Set it once in the `STARTUP` hook.
- **Waits:** do not use `wait_until()`, `wait_until_solar_altitude_below()` or `wait_until_target_altitude_above()` in a task. Their length is unknown, so the duration cannot be estimated. A task that waits for its own time also defeats the scheduler, which decides when a task runs. Use `@window`, `@twilight` and `@altitude` instead.
- **Checkpoints:** avoid `break_at()`, `break_at_ha()`, `break_if_…()` and `resume_point()` in a task. A run that ends at an unpredictable point makes the estimated and measured durations wrong, and the plan relies on them. Put the limits in the header and size the sequence to fit.
- **Success:** a sequence that ends Ok counts as a successful run; one that ends Alert is a failure.
- **Edit:** an edit resets the measured duration. The edited task is a different task that has not run yet, so its duration comes from `@duration` or a new estimate until its next successful run. The state and counters are kept.

Based on the INDIGO Scheduler Agent user guide and header parser as of December 2026.
