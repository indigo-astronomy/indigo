# INDIGO Scheduler Agent compared with other schedulers

*Author: Claude Opus 5.5 (Anthropic), November 2026, updated January 2027.*

The comparison is about features. The INDIGO scheduler is not released yet, so field experience is not compared.

This document compares the INDIGO Scheduler Agent with the schedulers most often used in amateur and small professional observatories:

- **Ekos Scheduler** (KStars/Ekos);
- **N.I.N.A. Target Scheduler** (plugin for N.I.N.A.);
- **Sequence Generator Pro** (SGP);
- **Voyager RoboTarget**;
- **ACP Scheduler** (ACP Expert);
- **APT SessionCraft** (session control of Astro Photography Tool).

A separate section, [Professional schedulers](#professional-schedulers), compares it with the schedulers of professional observatories: LCO, ESO VLT, Gemini, ALMA, Rubin Observatory, ZTF and RTS2.

APT is different from the others: it has no scheduler that chooses between targets. SessionCraft runs imaging plans from triggers: at a time or a night event (end of astronomical night, end of deep-sky darkness), when the target altitude crosses a limit, after another trigger by tag, or when the safety monitor reports unsafe conditions. Only one plan runs at a time, and when several triggers fire the one with the highest priority runs.

The INDIGO side describes the agent as it is implemented now: the user guide [INDIGO_SCHEDULER_GUIDE.md](../../../indigo_docs/INDIGO_SCHEDULER_GUIDE.md) and the design [SCHEDULER.md](SCHEDULER.md). The other schedulers are described from their public documentation and their widely known behaviour, not from tests run for this comparison; details can differ between their versions.

## Summary

The INDIGO scheduler is the most flexible and the easiest to automate of the group:

- tasks are scripts;
- urgent tasks really interrupt the running work;
- it runs headless and is controlled entirely through INDIGO properties;
- its night plan is visible in advance;
- the `VISIBILITY` strategy plans the whole night;
- tasks can require a measured sky: cloud level, sky brightness and seeing, which only Voyager among the amateur tools approaches, with an SQM limit;
- comets and asteroids are planned from their orbital elements;
- observing time can be awarded to projects as hours per semester, and the scheduler keeps the account;
- a series of runs can be given a cadence with a tolerance, and it starts only when the whole series fits.

It is behind in goal-driven progress: frame counts, image grading and per-filter rules.

Its safety handling is on a par with the best of the group: an unsafe report aborts everything, runs an `UNSAFE` hook, and the scheduler resumes only after the conditions have been safe for a set time. The safety signal itself comes from the Auxiliary Agent, which computes `AGENT_AUX_SAFETY` from `AUX_WEATHER_SAFETY` of the selected aux devices; that is outside the scheduler and is not scored here.

## What is out of scope

The scheduler decides what runs and when, and runs it. It is one program in a system of several, so the following is not part of the comparison, is not scored and does not count as a gap, also where another tool bundles it with its scheduler:

- **The user interface.** The agent provides the scheduling and its properties; presenting them is the job of the INDIGO client, and AIN Imager provides the user interface for the scheduler.
- **Searching for orbital elements online.** The scheduler plans and runs a task from the elements written in it. Finding an object by name and getting its current elements belongs to the client or to the software that creates the tasks; AIN Imager does it.
- **User accounts.** Registering users, logging in, permissions and deciding who may submit which task belong to third-party software in front of the scheduler, for example the portal of an observatory, which then submits the tasks over the INDIGO bus. The scheduler knows projects, not users: it keeps the hours of each project and writes the observer, the principal investigator and the project of a task to the FITS headers.

## Where INDIGO is stronger

### 1. Urgent tasks interrupt the running work

A task with `@priority urgent`, or one submitted through `AGENT_SCHEDULER_URGENT_TASK`:

- aborts the running exposure, slew, focus and guiding;
- runs at once;
- leaves the interrupted task retried or failed, according to that task's `@preempted` key.

When the start of an urgent task is known in advance, the scheduler plans and starts the other tasks so that they end before it, so nothing is interrupted.

Of the others, only ACP has the same behaviour, through its target-of-opportunity interface. N.I.N.A. Target Scheduler, Voyager and SGP change targets only at their next decision point. Ekos re-plans greedily but has no explicit urgent class. APT checks its triggers only after the current exposure ends, so a running exposure is never interrupted, and it has no urgent class; its unsafe-conditions trigger overrides the others, but it is a safety reaction, not a way to submit a new target.

An urgent task is one property write. Alert feeds such as GCN or VOEvent can therefore submit one without any client-side logic.

### 2. A task is one plain-text document

A task is a `// @key value` header followed by an ordinary `Sequencer.js` body. The whole text is valid JavaScript, which has these consequences:

- it can be run by hand as an ordinary sequence;
- it can be kept under version control and compared with diff;
- it can be shared by mail or in a repository.

The body can use everything the Sequencer offers, including loops, conditions, focusing, meridian flips and custom steps. The other schedulers mostly offer a fixed list of exposure plans per target:

| Scheduler | Where a task lives |
|---|---|
| ACP | plan text files, not full programs |
| Ekos | two files, a job list `.esl` and a sequence `.esq` |
| N.I.N.A. Target Scheduler | a database edited in the UI |
| Voyager | a database edited in the UI |
| SGP | its own sequence format |
| APT | plans in the Plan Editor and triggers in SessionCraft, both set up in the UI |

**Why this makes INDIGO the most flexible.** The rankings below score "flexibility of a task" as how much a single task can do, and INDIGO scores 3 in every one of them:
- **A task is a program, not a list.** The body is JavaScript with variables, loops and conditions. It can react to what happens during the run, for example repeat a focus when the HFD grows, change the exposure by the measured sky brightness, or take a different branch when a plate solve fails.
- **It reaches the whole bus.** Besides the Sequencer steps, a task can read and set any property of any device or agent on the INDIGO bus, so it can drive a dome, a flat panel, a spectrograph or a custom device that the scheduler knows nothing about.
- **Hooks are tasks too.** Startup, shutdown, night start and end, idle, resume, unsafe and safe hooks are written in the same language and stored in the same list, so preparing and putting away the observatory needs no second tool.
- **Scheduling and execution stay separate.** The header holds only the scheduling fields; the body is unaware of the scheduler. The same text runs by hand for testing and runs unchanged under the scheduler.

The others give less freedom per task:
- **ACP (2):** a plan language with directives for filters, repeats, dithering, focus and calibration, and custom scripts called from a plan, but no conditions or loops of its own.
- **Voyager (2):** RoboTarget runs fixed shot sequences per target; DragScript adds visual programming with conditions, but for the night as a whole, not per target.
- **N.I.N.A. Target Scheduler (2):** exposure plans per filter, with custom instructions and triggers around the scheduler container in the N.I.N.A. advanced sequencer.
- **Ekos, SGP and APT (1):** a fixed list of capture jobs or plans per target.
- **RTS2 (2):** a script per target in its own simple command language.
- **Professional systems (1):** observation blocks or requests are declarative and run through fixed, validated templates. That is a deliberate choice for shared telescopes, where an observer must not run arbitrary code, not a lack of engineering.

### 3. A task starts only if it can finish

All constraints must hold for the whole duration of the run, not only at its start:

- `@window`;
- `@altitude`, `@airmass` and `@ha`;
- the global altitude limits `MIN_ALTITUDE` and `MAX_ALTITUDE`;
- `@moon` and `@illumination`;
- `@twilight`.

The duration is estimated by running the body once in estimation mode, with the slow steps (focusing, slews, plate solving, dome, guiding calibration, filter changes and others) taken from per-operation average durations in `AGENT_SCHEDULER_OPERATION_DURATIONS`, and it is replaced by the measured duration after the first successful run, paused time left out.

The sky conditions (`@transparency`, `@sky`, `@seeing`, see [Sky conditions measured on the night](#10-sky-conditions-measured-on-the-night)) are the exception: they are readings of now, not predictions, so they are checked when the task is picked, not over the whole run.

ACP checks the start and the end of a run. Most of the others check the start, or rely on triggers that stop a run part-way through. APT starts a plan when its trigger fires; "execute till time/altitude" repeats a shorter plan and cancels a longer one at the start of the next exposure after the limit, so a plan is cut rather than kept from starting.

### 4. The whole night is planned in advance with the `VISIBILITY` strategy

`AGENT_SCHEDULER_STRATEGY` has two settings:

- **`COMPACT`** (the default) is greedy: it starts the best task as soon as one can run.
- **`VISIBILITY`** plans the whole night before starting anything:
  - it never has fewer runs than `COMPACT` and adds the runs `COMPACT` leaves out where they still fit;
  - it then moves the runs to the times where their targets stand highest;
  - it maximises the sum of run quality, each weighted by the length of its run (the quality of a run is the mean altitude in percent of the culmination altitude);
  - priority classes are respected, and urgent tasks never wait;
  - every constraint holds for the whole run;
  - `@repeat … every` keeps its spacing;
  - hooks are not blocked;
  - `VISIBILITY_FLIP_PENALTY` counts every meridian flip of a German equatorial mount as lost imaging time, so short runs are moved to one side of the meridian and only runs long enough to be worth it keep a flip.

In the guide's example, the same six runs move from a mean quality of 73 % with `COMPACT` to 97 % with `VISIBILITY`. In its two-night comparison, the default flip penalty of 10 minutes cuts the flips of a full night from four to one for less than one percentage point of quality.

The amateur tools avoid flips only through hard limits, such as the meridian window of N.I.N.A. Target Scheduler or an hour-angle constraint, which INDIGO also has with `@ha`. None of them weighs a flip against imaging quality.

None of the other schedulers plans the whole night with a guarantee that no run is lost:

- N.I.N.A. Target Scheduler and Voyager rank the targets at each decision point.
- Ekos is greedy.
- ACP and SGP are essentially greedy.
- APT does not plan at all: the user decides the order and the times with triggers and tags.

### 5. The plan is visible and explained

`AGENT_SCHEDULER_PLAN` applies exactly the rules of the live scheduler. It shows every planned run of the night with its time. A task without a run in it is `UNPLANNED` in the task list, with the reason, for example `#7 | M42 | UNPLANNED | unplanned | normal 50 | 0/1 | 1 | 1h00 set | - | - | radec | sun above -18°`, and a task with a run is `PLANNED`. A task whose constraints fail now has its reason there too, for example `target below the altitude limit`, or `target below the horizon before the end of the run` for a target that would set during the run. `REASON` always says why nothing runs; while the tasks wait for their constraints it names the next planned run in both strategies, for example `Soul starts at 21:15 UTC, as planned`, or says `no task can run tonight`. A history log file keeps the outcome of every run, `AGENT_SCHEDULER_HISTORY` shows the newest runs (256 by default), and `AGENT_SCHEDULER_TIMELINE` shows the recent runs, the running run and the plan in one table, oldest first, with the same columns. `AGENT_SCHEDULER_TASK_PROGRESS` gives the progress of the running task or hook in percent of its expected duration. `AGENT_SCHEDULER_CURRENT.STATE` gives the state of the scheduler as one fixed value, `IDLE`, `STARTING`, `RUNNING`, `HOOK`, `STOPPING`, `PAUSED`, `UNSAFE_HOLD`, `STANDBY` or `WAITING`, so a client shows the unsafe hold or the standby without parsing `REASON`. A task held by the sky names the failing condition, for example `transparency: cirrus, task requires clear` or `seeing 3.1" above 2.5"`.

Voyager and N.I.N.A. Target Scheduler offer previews. In Ekos and SGP the plan is mostly seen as it happens. APT shows the list of triggers the user set up, not a computed plan of the night.

### 6. Hooks cover the whole night

The hooks are `STARTUP`, `SHUTDOWN`, `IDLE`, `NIGHT_START`, `NIGHT_END` and `RESUME`, and `UNSAFE` and `SAFE` for the safety hold (below). They are ordinary tasks, so they can use everything a sequence can do, for example:

- cool the camera;
- open the dome;
- park while waiting;
- resume after a wait;
- put the equipment away at dawn.

A disabled hook is skipped.

ACP has startup and shutdown scripts. N.I.N.A. Target Scheduler has instructions before and after each wait. APT comes close with triggers at night events (end of deep-sky darkness, end of astronomical night, end of night) that run a plan, for example to park and warm the camera.

### 7. It is headless and controlled through the bus

The scheduler is an INDIGO agent, and everything is an INDIGO property. It is started, stopped, aborted and paused through the standard agent properties `AGENT_START_PROCESS` (`START`), `AGENT_ABORT_PROCESS` (`ABORT`, `GRACEFUL_STOP`, `ABORT_TASK`) and `AGENT_PAUSE_PROCESS` (`PAUSE_WAIT`), like the other agents. Any INDIGO client can control it:

- AIN;
- the web control panel;
- `indigo_prop_tool`;
- MCP;
- another INDIGO server.

The scheduler, the equipment and the client can be on different machines, and the scheduling keeps running when no client is connected. AIN Imager provides the user interface; other clients can provide their own over the same properties. N.I.N.A., SGP, Voyager, ACP and APT are Windows desktop applications in which the scheduler and its interface are one program. Ekos is a desktop application that needs a running KStars.

### 8. Smaller advantages

- **Moon avoidance:** the Lorentzian limit (`@moon > deg width days`), plus a maximum illumination (`@illumination`).
- **Few nights left:** within a priority class, the score adds a bonus of 100 divided by the runnable nights the task has left in the next `LOOKAHEAD_NIGHTS` (default 30), so a target about to leave the season goes before one that can wait. N.I.N.A. Target Scheduler has comparable scoring rules; the others do not look past tonight.
- **Restarts:** runs, retries and history survive a server restart.
- **Editing a running task:** the change takes effect only after the current run ends.
- **FITS headers per task:** `OBSERVER`, `PI_NAME`, `PROPID`, `SCHTASK`, `SCHRUN` and `SCHNIGHT`.
- **Task defaults:** one stored task of setter steps, shown as the restore defaults task, that every scheduled task starts from, merged into the task's own sequence and checked before the night, so a task that changed the camera mode or the gain does not spoil the next one. Ekos resets nothing between jobs either; N.I.N.A. and Voyager templates set the camera per target in each template instead.

### 9. Safety handling with hysteresis (level with the best)

The scheduler follows the `SAFE` light of `AGENT_AUX_SAFETY`. When the conditions become unsafe, it enters the unsafe hold at once:
- the running task is aborted; with `@preempted retry`, the default, it is queued again without using a retry, with `@preempted fail` it fails;
- every running hook is aborted except `SHUTDOWN`, `NIGHT_END` and `UNSAFE`, and so is a sequence started by hand;
- the `UNSAFE` hook runs once, for example to park and close;
- during the hold no task, no urgent task and no hook starts, except `NIGHT_END` at dawn.

The hold ends only after the conditions have been safe for `SAFE_DELAY` minutes without interruption (default 10). Every unsafe report, even one shorter than a check, restarts the delay, so a flickering sensor does not open the roof. The `SAFE` hook then runs only when the night still has work; otherwise the scheduler waits in standby and does not reopen for nothing.

Further details:
- `AGENT_SCHEDULER_SAFETY_MISSING` chooses whether a missing signal (no agent, no property, an Idle light) counts as safe or as unsafe. `UNSAFE` gives fail-safe operation when the weather station disappears.
- `START` while unsafe waits until the conditions have been safe for `SAFE_DELAY`.
- The time of the last unsafe report survives a server restart; a server stopped during unsafe conditions counts as unsafe until it starts again.
- `REASON` shows `unsafe conditions` or `unsafe hold ends in <n> min`, and the history records every run aborted with the result `UNSAFE`.

This matches what ACP and Voyager do. Ekos has a warning level in addition, which stops new jobs but lets the running one finish; INDIGO has no such middle level as a safety state, but the sky conditions below give a similar effect per task.

### 10. Sky conditions measured on the night

Safety decides whether the equipment may be used at all; the sky conditions decide which task is worth running. A task can require:

- `@transparency photometric`, `clear`, `cirrus` or `any`: the worst cloud level it accepts, from `AUX_CLOUD`; the default is `clear`, so with a cloud sensor ordinary tasks wait under clouds;
- `@sky > mag`: the darkest sky it needs, in mag/arcsec² from an SQM (`SKY_BRIGHTNESS` of `AUX_WEATHER`);
- `@seeing < arcsec`: the worst seeing it accepts, from a seeing monitor (`SEEING` of `AUX_WEATHER`), scaled from the zenith to the airmass of the target (`SEEING × airmass^0.6`), so a low target needs better seeing.

The readings come from the Auxiliary Agent, which combines the selected weather devices. A condition counts as met only after it has held for `CONDITIONS_HOLD` minutes (default 10), so a passing gap in the clouds does not start a run; a reading that stops arriving counts as missing after `CONDITIONS_STALE`. With `@conditions abort` a run is stopped once its condition has failed for `CONDITIONS_HOLD`, and `@preempted` decides whether it is retried; the default `continue` lets it finish. The night plan assumes that the current readings last and is made again when they change. The sky conditions never park or close; that stays the job of the safety hold.

The typical use is a broadband task with `@transparency clear` and `@seeing` next to a narrowband task with `@transparency cirrus`, so that thin clouds switch the night to narrowband instead of stopping it.

Among the amateur tools only Voyager RoboTarget has a measured sky constraint, an SQM limit. N.I.N.A. Target Scheduler lists sky-condition constraints as planned; Ekos, ACP, SGP and APT react to weather only through safety. The model follows the constraint sets of ESO and Gemini (transparency, sky brightness, image quality), without their forecasts.

### 11. Comets and asteroids planned from orbital elements (level with ACP and Voyager)

A task can give the orbit of its target instead of fixed coordinates: `@orbit` takes one line of the Minor Planet Center files as it is, or the elements by keyword, for elliptic, parabolic and hyperbolic orbits. See [Moving targets](SCHEDULER.md#moving-targets).

- **The planning follows the orbit.** The altitude, airmass, hour angle and Moon constraints, the score, the `VISIBILITY` plan, the count of the nights left and the `unreachable` flag all use the moving position.
- **Each run gets fresh values.** The position seen from the site and the on-sky rates are computed at the start of every run and passed to the body, which slews and sets the track rate offset, so the same task runs unchanged night after night.
- **Old elements are reported** when their epoch is more than 120 days away.
- **Without elements**, `@target` with `@motion` takes a position and rates from an ephemeris.

Searching for the elements online is [out of scope](#what-is-out-of-scope): the client or the software that creates the task does it, as AIN Imager does, and it is not scored.

The others:

| Scheduler | Comets and asteroids |
|---|---|
| ACP | looked up by name in local MPC databases, or MPC one-line elements in the plan; the position is computed at exposure time and the motion is tracked on mounts that can |
| Voyager | RoboTarget "dynamic targets", from its orbit database filled from the MPC and the Lowell Observatory; planets and moons too since 2.3.12 |
| N.I.N.A. Target Scheduler | not supported, according to its FAQ; the separate Orbitals plugin works in the Advanced Sequencer, outside the scheduler |
| Ekos | KStars knows the objects, but a scheduler job keeps fixed coordinates |
| SGP | no support found; users track by hand outside SGP |
| APT | no support found; the position is taken from a planetarium program |

### 12. Observing time awarded to projects

With `AGENT_SCHEDULER_ACCOUNTING` on, a project has hours in each semester, set in `AGENT_SCHEDULER_PROJECT_<id>`, and a task names its project with `@project`. A semester has a start and an end and can be defined in advance, with the hours copied from another one. See [Project time accounting](SCHEDULER.md#project-time-accounting).

- A task starts only while a semester is current and its project has time left in it, the run may end after the semester does; otherwise it is `DEFERRED`, with the reason. Urgent tasks are not exempt.
- Only successful runs are charged, with their measured run time without pauses; failed, interrupted and unsafe runs are free.
- Both strategies plan within the remaining time of each project.
- The time can be corrected by hand with a note, and every charge, change of hours and correction is in the history, as is the balance of each project at the end of a semester.
- At the end of a semester the scheduler keeps running and goes on with the hours of the next one, when that is defined and a waiting project has hours left in it.

No budget of observing time was found in the documentation of the other tools of this group. ACP Scheduler, N.I.N.A. Target Scheduler and Voyager group their targets into projects or sets, without a budget of hours. The accounting is off by default, and a single user does not need it; it matters to a shared, school or small professional observatory.

### 13. Runs at a cadence

`@repeat 3 every 1380 tolerance 60` asks for three runs about a day apart: after each run the next one must start within a window that opens 1380 minutes after the end of the run before and stays open for 60 minutes. It suits light curves and variable stars. Without `tolerance`, `every` is only a minimum pause. See [Cadence](SCHEDULER.md#cadence).

- **The whole series must fit.** The first run starts only when every later run has a start in its window at which the constraints of the task hold for the whole run, also on later nights, up to `LOOKAHEAD_NIGHTS` ahead.
- **The window is kept free.** A task that ranks lower does not start when it would still run at the latest start of the window; shorter tasks fill the gap. Urgent tasks and tasks of a higher priority class are not held back.
- **A missed window has a defined result:** the series continues, starts again or fails, as `missed` says, and the history records the window as `MISSED`.
- **Both strategies plan the series**, and a pending window survives a server restart.

The others:

| Scheduler | Repeated observations |
|---|---|
| ACP | a time series with a spacing from start to start and an early/late tolerance, other work in the gaps and an option to accept a series that ends early; a monitor interval in days puts a plan back in the queue, without a tolerance |
| Voyager | no interval found; RoboTarget accepts a list of time intervals for a target, which can be imported from a CSV file |
| N.I.N.A. Target Scheduler | no revisit interval found; its "filter cadence" is the order of the filters |
| Ekos | a job repeats a number of times, without end or until a time; no interval between the repeats found |
| SGP, APT | no support found |

ACP is the closest. INDIGO goes further with the check of the whole series over several nights and the choice of what a missed window does; ACP keeps a steadier rhythm, because it counts from start to start.

## Where INDIGO is weaker or incomplete

### 1. No progress towards a goal in frames

N.I.N.A. Target Scheduler and Voyager count accepted frames per filter towards a goal. They keep scheduling a target over several nights until the goal is reached. N.I.N.A. Target Scheduler can also grade images (stars, HFR) and count only the good frames.

INDIGO counts successful runs (`@repeat`), not frames. A run whose frames were spoiled by clouds still counts as done, unless `@conditions abort` stopped it; a run is not graded by the conditions measured during it, which the design keeps as a possible later extension.

### 2. No per-filter plans

N.I.N.A. Target Scheduler can set twilight and Moon limits per filter, for example narrowband in moonlight or twilight and broadband only in dark time. It chooses the exposure plan that suits the current sky.

In INDIGO the constraints of a task, the sky conditions included, apply to its whole body. To get the same effect, a target has to be split into one task per filter group, for example a broadband task with `@transparency clear` and `@moon` and a narrowband task with `@transparency cirrus`. With that split INDIGO can choose by the measured sky, which N.I.N.A. Target Scheduler cannot yet.

### 3. No mosaics

Ekos and Voyager, and N.I.N.A. through its framing tool, generate the panels of a mosaic. In INDIGO each panel is a task written by hand.

### 4. Limits of the planning

- With more than 64 runs in a night, `VISIBILITY` falls back to the `COMPACT` plan.
- Within a priority class, the score uses only the level, the setting bonus, the altitude bonus and the few-nights-left bonus, each with a global weight. There are no per-target weighting rules such as those of N.I.N.A. Target Scheduler, for example by percent complete.
- The plan cannot foresee clouds. It assumes that the current sky readings last, is computed again after every run and when the readings change for longer than `CONDITIONS_HOLD`, and the guide recommends `COMPACT` when the weather is uncertain.
- The sky brightness of the Moon is not predicted, so `@sky` is only checked at the decision; a task that needs a dark sky also needs `@moon` or `@illumination` to be planned around the Moon.

### 5. No horizon profile

Ekos, N.I.N.A. Target Scheduler and ACP support a custom horizon for trees and buildings. In ACP the horizon curve belongs to ACP itself, not to ACP Scheduler: it is drawn in the Observatory preferences, and ACP uses it together with its minimum elevation for visibility and refuses slews below it. The Horizon constraint of ACP Scheduler is a single minimum elevation at every azimuth. INDIGO has a minimum altitude per task (`@altitude > deg`) and a global altitude band in `AGENT_SCHEDULER_SETTINGS`: `MIN_ALTITUDE` for every target, and `MAX_ALTITUDE` as a ceiling for the zenith blind spot of an alt-az or fork mount or the edge of a roof or dome opening. A target that can never stand within the band gets the flag `unreachable` in the task list. The band is the same at every azimuth, so it cannot follow trees or buildings in one direction and is not a horizon profile.

### 6. Limits for moving targets

- **Comets and asteroids only:** there is no target type for planets, moons or satellites; Voyager has planets and moons.
- **Two-body orbits:** the planets and the nongravitational forces are neglected, so a close approach needs elements osculating within hours of the run, or an ephemeris.
- **Constant rates during a run:** the curved path of a fast near-Earth object is not followed within a long run.

### 7. Limits of the time accounting

- There is no balancing between projects: the hours only allow or defer a start, they do not raise the priority of a project that is behind.
- There is one kind of time per project, where LCO has separate standard, rapid-response and time-critical allocations.
- The charge depends on the success of the run, not on the quality of the data; a refund is a manual adjustment.

### 8. Limits of the cadence

- **No fixed grid:** each window is counted from the end of the run before, so the series drifts within the tolerance. LCO places its windows on a fixed period, and ACP counts from start to start.
- **A forecast, not a guarantee:** the check of the whole series does not consider the weather, the other tasks or the hours of the project, so a later window can still be missed.

### 9. Open items

- **No time limit:** `@duration` is a planning value, not a time limit. The `@timeout` key is planned but not implemented.
- **Settings carry over:** the [task defaults](SCHEDULER.md#task-defaults) put the device selections, the camera and imager settings and a few mount and solver settings back in front of every task, for example camera mode, frame type, frame, gain, offset, dithering, filter offsets, FITS headers, track rate and solver filter, but the other agent settings left by one task carry over into the next, for example meridian flip and HA limits; the filter and the cooler are not part of the task defaults, because they are slow.

## Professional schedulers

Professional observatories schedule at a different level from the tools above. Their schedulers serve many observing programmes on one or more telescopes, divide the time awarded by a time allocation committee, and react to the measured sky quality. This section compares the INDIGO scheduler with the following systems, described from their published papers and documentation:

- **Las Cumbres Observatory (LCO) adaptive scheduler:** schedules a global network of robotic telescopes. It solves an integer linear programme over all pending requests and all telescopes, re-solves it every few minutes and whenever the weather or the request pool changes, and has a rapid-response mode that interrupts the running observation for a time-critical target within minutes.
- **ESO VLT service mode:** observations are prepared as observation blocks (OBs) with constraint sets for seeing, transparency, Moon, airmass and twilight. They are executed from a queue ranked by programme grade and current conditions, with the night astronomer in the loop. The Rapid Response Mode lets an external trigger, such as a gamma-ray-burst alert, start an observation automatically within minutes.
- **Gemini queue scheduling:** programmes are prepared in an observing tool and scheduled by rank band and the current conditions (image quality, cloud cover, sky background, water vapour). Rapid targets of opportunity interrupt the queue. Gemini is moving to an automated scheduler as part of its new program platform.
- **ALMA dynamic scheduling:** scheduling blocks are ranked in real time by a score combining scientific priority, the current precipitable water vapour and atmospheric phase stability, the array configuration and the source elevation.
- **Rubin Observatory (LSST) feature-based scheduler:** chooses the next pointing of the survey from a weighted sum of basis functions: sky brightness, seeing, slew time, filter changes, coverage of the footprint and revisit cadence. It runs in real time and is tuned with simulations of the whole ten-year survey.
- **Zwicky Transient Facility (ZTF) scheduler:** optimises a night of survey fields with integer linear programming over time slots, maximising the expected volume searched and keeping the revisit cadence of each programme.
- **RTS2 (Remote Telescope System 2):** an open-source observatory control system for robotic telescopes. Its selector picks targets by priority and constraints, and it receives GRB alerts from GCN and interrupts the running observation for them.

| Capability | Professional systems | INDIGO |
|---|---|---|
| Constraints on target position: altitude, airmass, HA, Moon, twilight, windows | all | yes, with a global minimum and maximum altitude, without a horizon profile or per-filter limits |
| Constraints on measured conditions: seeing, transparency, sky brightness, water vapour | ESO, Gemini, ALMA, Rubin, LCO | yes: cloud level, sky brightness and airmass-scaled seeing, checked at the decision with a hold time; no forecasts |
| Urgent targets interrupting the running observation | LCO, ESO, Gemini, RTS2; Rubin and ZTF for gravitational-wave follow-up | yes, `@priority urgent` or `AGENT_SCHEDULER_URGENT_TASK` |
| Moving targets: comets, asteroids | LCO (orbital elements), Gemini (JPL Horizons), ESO and ALMA (ephemerides), RTS2 (MPC elements); Rubin and ZTF observe fixed survey fields | yes, `@orbit` with orbital elements, followed by the plan and every constraint |
| Optimising a whole night or longer | LCO and ZTF (integer programming), Rubin (simulated over the whole survey) | yes, `VISIBILITY` plans the whole night |
| Cost of slews and filter changes in the plan | Rubin, ZTF | no |
| Several telescopes scheduled together | LCO | no, one scheduler per observatory |
| Projects and time accounting | ESO, Gemini, ALMA, LCO; ZTF balances its programmes | yes: hours per project and semester (`AGENT_SCHEDULER_PROJECT_<id>`) that gate the starts, limit the plan and are charged with the run time; one kind of time |
| Fairness between users | ESO, Gemini, ALMA, LCO | no |
| Cadence and revisit requirements | Rubin, ZTF, LCO | yes: `@repeat … every … tolerance` gives each run a window with a latest start after the end of the run before, missed windows continue, restart or fail the series, and its first run starts only when the whole series fits; no windows on a fixed period as at LCO |
| Data quality fed back into scheduling: an observation is repeated if the data are poor | ESO, Gemini, ALMA, Rubin | no |
| Weather and safety | all | yes, an unsafe hold with hysteresis and `UNSAFE`/`SAFE` hooks |
| A task as a script that runs unchanged by hand | no; tasks are declarative blocks executed by fixed templates | yes |

**What INDIGO shares with professional systems:**
- interrupting the running observation for urgent targets;
- checking every constraint over the whole duration of an observation;
- planning the whole night ahead;
- a queue that a programme can feed through a single interface;
- targets given by orbital elements, as at LCO;
- series of observations at a cadence, each with a window for its start;
- time awarded to projects for a semester and charged for successful observations, as at LCO and Gemini;
- constraint sets on the measured sky: transparency, sky brightness and seeing, in the manner of the ESO and Gemini observing conditions.

**What it lacks:**
- forecasts of the sky conditions and a model of the Moon's sky brightness in the plan;
- the cost of slews and filter changes in the plan;
- several telescopes in one plan;
- fairness between users;
- feedback from data quality.

The cost of slews and filter changes, several telescopes in one plan, and fairness between users matter to observatories shared by many users and to surveys. They are out of scope for INDIGO and are not scored below. User accounts and the online search for orbital elements are [out of scope](#what-is-out-of-scope) too: professional observatories also keep them in separate software, such as their proposal and observation portals. Time allocation itself is covered as far as one observatory needs it, and is scored: a time allocation committee's award is entered as hours per project and semester, and the scheduler starts a project's tasks only while its hours last. Sky-condition forecasts and data-quality feedback are in scope: they would help a single observatory too.

### Ranking of the professional systems

The professional systems are ranked separately from the tools of the next section, with INDIGO included for reference. Each area is scored from 0 to 3 as below: 0 missing, 1 basic, 2 good, 3 most advanced in this group. The scores are a judgement based on published descriptions, not measurements.

Receivers of alerts (GCN, VOEvent, alert brokers) are not part of a scheduler: they are separate programs that feed urgent tasks to it, so they are out of scope here and the urgent-targets area scores only how the scheduler handles an urgent task once it arrives. Professional systems usually bundle such receivers; INDIGO accepts their tasks through `AGENT_SCHEDULER_URGENT_TASK`.

The cost of slews and filter changes, several telescopes in one plan, and fairness between users are out of scope, as explained above, and are not scored. The accounting of the time awarded to projects is scored.

| Area | LCO | Gemini | ESO VLT | INDIGO | Rubin | ALMA | ZTF | RTS2 |
|---|---|---|---|---|---|---|---|---|
| Constraints on target position | 3 | 3 | 3 | 2 | 3 | 3 | 3 | 3 |
| Constraints on measured sky conditions | 2 | 3 | 3 | 2 | 3 | 3 | 1 | 1 |
| Urgent targets interrupting the running work | 3 | 3 | 3 | 3 | 2 | 1 | 2 | 3 |
| Optimisation of the plan | 3 | 1 | 1 | 3 | 3 | 2 | 3 | 1 |
| Cadence and revisits | 3 | 2 | 2 | 2 | 3 | 1 | 3 | 1 |
| Data quality fed back into scheduling | 1 | 3 | 3 | 0 | 2 | 3 | 1 | 1 |
| Weather and safety | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 |
| Flexibility of a task | 1 | 1 | 1 | 3 | 1 | 1 | 1 | 2 |
| Moving targets: comets, asteroids | 3 | 3 | 2 | 3 | 1 | 2 | 1 | 2 |
| Projects and time accounting | 3 | 3 | 3 | 2 | 1 | 3 | 2 | 1 |
| **Total (max 30)** | **25** | **25** | **24** | **23** | **22** | **22** | **20** | **18** |

INDIGO's sky-conditions score is 2, level with LCO: it has transparency, sky brightness and airmass-scaled seeing with a hold time and an optional abort, but checks them against the readings of now and plans with the assumption that they last, where ESO, Gemini, ALMA and Rubin also use forecasts and models of the sky. INDIGO's target-position score is 2 because it has no horizon profile and no per-filter limits; its global altitude band is the same at every azimuth. Its flexibility scores 3 against 1 for the professional systems, whose tasks are declarative blocks run by fixed templates; see [A task is one plain-text document](#2-a-task-is-one-plain-text-document). Rubin and ZTF score 2 for urgent targets: both take gravitational-wave alerts into the scheduler and re-plan around them, but urgent follow-up is a small part of their operation and is driven by a fixed set of strategies.

INDIGO, LCO and Gemini score 3 for moving targets. INDIGO and LCO take orbital elements in the task or request, and a separate program finds them: AIN Imager for INDIGO, the NEOExchange portal for LCO. In INDIGO the plan and every constraint follow the orbit. Gemini takes the ephemeris from JPL Horizons. ESO and ALMA score 2 because they work from ephemerides prepared for the observation, RTS2 scores 2 for MPC elements stored as a target. Rubin and ZTF score 1: they serve moving objects by the choice of survey fields, such as twilight surveys or alerts for hazardous asteroids, not by following a target.

INDIGO scores 2 for cadence, level with Gemini and ESO: every run has a window for its start and the whole series is checked before its first run, but the windows are not on a fixed period as at LCO, and the series is one task, not a survey whose revisits are optimised together as at Rubin and ZTF.

INDIGO scores 2 for time accounting: hours per project and semester that limit the starts and the plan and are charged for successful runs, but with one kind of time and no balancing. LCO, ESO, Gemini and ALMA score 3 for full allocation systems, for example the separate kinds of time of LCO or the charge classes of Gemini. ZTF scores 2 because it balances the shares of its programmes, Rubin 1 because it divides the time between parts of one survey, and RTS2 1: it has accounts and tickets for targets, but their effect on the selection was not found documented.

By total:

1. **LCO adaptive scheduler (25)** and **Gemini queue (25)**, level:
   - LCO: optimisation over a whole network, rapid response, cadence, orbital elements and time allocations;
   - Gemini: a condition-driven queue with rapid response, data-quality feedback, targets from JPL Horizons and detailed time accounting; the plan is not optimised as a whole.
2. **ESO VLT service mode (24):** as Gemini, with the ephemeris of a moving target supplied by the observer; the night astronomer takes part in the decisions.
3. **INDIGO Scheduler Agent (23):** whole-night planning, urgent interruption, safety hold, measured sky conditions, script tasks, orbital elements, cadence windows and project hours, without data-quality feedback or a horizon profile.
4. **Rubin feature-based scheduler (22)** and **ALMA dynamic scheduling (22)**, level:
   - Rubin: the most advanced survey optimisation, with sky conditions, cadence and gravitational-wave follow-up; as a single survey it has little use for moving targets and project accounts;
   - ALMA: ranks live by the atmosphere and data quality, and balances the shares of its partners.
5. **ZTF scheduler (20):** optimises a survey night with integer programming, cadence and programme balance.
6. **RTS2 (18):** a robotic observatory system with priority selection, urgent interruption and MPC elements; the closest to INDIGO in purpose.

Moving targets and time accounting favour observatories that serve many programmes over single surveys: that is why Rubin moves down from the first place it had without them.

INDIGO's gap:
- re-running a task whose frames or measured conditions were poor would add 2;
- a horizon profile would add 1;
- a predicted sky brightness of the Moon, so that `@sky` is planned and not only checked, would add 1 to sky conditions.

With these, INDIGO would score about 27 of 30, level with the leading professional systems.

The professional systems are not included in the ranking below, which compares tools for single amateur and small professional observatories.

## Ranking

The ranking scores each scheduler from 0 to 3 in twelve areas of scheduling capability: 0 means missing, 1 basic, 2 good, 3 most advanced in this group. The user interface, user accounts and the online search for orbital elements are left out, see [What is out of scope](#what-is-out-of-scope). The scores are a judgement based on the comparison above, not measurements; a different weighting of the areas can change close positions.

| Area | INDIGO | ACP | Voyager | N.I.N.A. TS | Ekos | SGP | APT |
|---|---|---|---|---|---|---|---|
| Night planning: choosing and placing the runs | 3 | 2 | 2 | 2 | 1 | 1 | 0 |
| Constraints: altitude, airmass, HA, Moon, twilight, windows, horizon | 2 | 3 | 3 | 3 | 2 | 1 | 1 |
| Constraints on measured sky conditions: clouds, sky brightness, seeing | 3 | 0 | 1 | 0 | 0 | 0 | 0 |
| Urgent targets interrupting the running work | 3 | 3 | 0 | 0 | 2 | 0 | 0 |
| Safety and weather | 3 | 3 | 3 | 2 | 2 | 2 | 1 |
| Cadence: repeated runs with an interval and a tolerance | 3 | 2 | 1 | 0 | 0 | 0 | 0 |
| Progress towards goals: frame counts, grading | 1 | 2 | 3 | 3 | 2 | 1 | 0 |
| Flexibility of a task | 3 | 2 | 2 | 2 | 1 | 1 | 1 |
| Night automation: startup, shutdown, idle, night events | 3 | 3 | 3 | 2 | 2 | 2 | 2 |
| Headless operation and remote control | 3 | 2 | 2 | 1 | 1 | 1 | 0 |
| Moving targets: comets, asteroids | 3 | 3 | 3 | 0 | 1 | 0 | 0 |
| Projects and time accounting | 3 | 1 | 1 | 1 | 0 | 0 | 0 |
| **Capability (max 36)** | **33** | **26** | **24** | **16** | **14** | **9** | **5** |

By capability:

INDIGO scores 3 for sky conditions, the most advanced in this group: cloud level, sky brightness and airmass-scaled seeing per task, with a hold time and an optional abort. Voyager scores 1 for its SQM limit; the others react to the weather only through safety. In the combined ranking below, next to the professional systems, the same INDIGO feature scores 2. INDIGO's constraints score 2 because it has no horizon profile and no per-filter limits; its global altitude band is the same at every azimuth. Its flexibility scores 3 because a task is a full program with access to the whole bus, as explained in [A task is one plain-text document](#2-a-task-is-one-plain-text-document). Ekos scores 2 for urgent targets: its greedy scheduler interrupts a running job when a higher-priority job becomes eligible, although it has no explicit urgent class.

For moving targets INDIGO, ACP and Voyager score 3: all three follow the orbit. Where the elements come from is out of scope and not scored: ACP and Voyager bundle an orbit database, for INDIGO the client supplies the elements with the task. Ekos scores 1 because KStars gives the position when the job is made, but the job keeps it. N.I.N.A. Target Scheduler scores 0 because its FAQ excludes moving targets; the Orbitals plugin works outside it. For time accounting INDIGO scores 3 as the only one with a time budget; 1 stands for targets grouped into projects or sets without a budget. For cadence INDIGO scores 3 for windows with a tolerance over several nights, a check of the whole series and a defined result of a missed window, ACP 2 for a time series with spacing and tolerance, and Voyager 1 for its lists of time intervals; see [Runs at a cadence](#13-runs-at-a-cadence). A zero for cadence, and for SGP and APT in any area, means that no support was found.

1. **INDIGO Scheduler Agent (33):** the most advanced planning, sky conditions, cadence, time accounting, task flexibility and headless operation, with urgent handling level with ACP and safety handling and moving targets level with ACP and Voyager; held back by progress counted in runs rather than frames and by the missing horizon profile.
2. **ACP Scheduler (26):** complete and balanced: urgent targets, safety, constraints, time series, comets and asteroids and night automation; weak only in measured sky conditions and time accounting.
3. **Voyager RoboTarget (24):** strong safety and goal tracking, comets and asteroids from its own orbit database and an SQM limit, without whole-night planning or urgent interruption.
4. **N.I.N.A. Target Scheduler (16):** the best progress tracking with image grading and per-filter rules, with safety through N.I.N.A., no urgent interruption and no moving targets.
5. **Ekos Scheduler (14):** a capable greedy scheduler with safety handling, frame counts and interruption by higher-priority jobs.
6. **Sequence Generator Pro (9):** target order and simple limits, with safety and recovery.
7. **APT SessionCraft (5):** user-defined triggers without planning, with a safety-monitor reaction.

INDIGO leads the capability ranking, also without cadence, moving targets and time accounting (24, before ACP and Voyager with 20 and 19). With a horizon profile it would score 34. For a single user without projects the time accounting has no value; without that area INDIGO scores 30 of 33, ACP 25 and Voyager 23.

## Combined ranking

This ranking puts the professional systems and the amateur tools on one scale. It merges the areas of both rankings and leaves out the three areas that are out of scope (cost of slews and filter changes, several telescopes in one plan, fairness between users):
- night planning and optimisation of the plan merge into one area;
- progress towards goals and data quality fed back into scheduling merge into one area;
- night automation and headless operation come from the amateur ranking;
- cadence, moving targets and time accounting are common to both rankings;
- the others are common to both or come from the professional ranking.

Each area is scored from 0 to 3, where 3 is the most advanced among all fourteen systems. Some scores therefore differ from the two rankings above, where 3 meant the most advanced within that group: the other amateur tools' planning drops to 1 next to the systems that plan the whole night. Night automation and headless operation score the scheduler together with the control system it runs in; ESO, Gemini and ALMA score lower there because operators run the night. The scores are a judgement based on published descriptions, not measurements.

| Area | LCO | INDIGO | Rubin | Gemini | ESO VLT | ZTF | ALMA | ACP | RTS2 | Voyager | N.I.N.A. TS | Ekos | SGP | APT |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Night planning and optimisation | 3 | 3 | 3 | 1 | 1 | 3 | 2 | 1 | 1 | 1 | 1 | 1 | 1 | 0 |
| Constraints on target position | 3 | 2 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 2 | 1 | 1 |
| Constraints on measured sky conditions | 2 | 2 | 3 | 3 | 3 | 1 | 3 | 0 | 1 | 1 | 0 | 0 | 0 | 0 |
| Urgent targets interrupting the running work | 3 | 3 | 2 | 3 | 3 | 2 | 1 | 3 | 3 | 0 | 0 | 2 | 0 | 0 |
| Cadence and revisits | 3 | 2 | 3 | 2 | 2 | 3 | 1 | 2 | 1 | 1 | 0 | 0 | 0 | 0 |
| Goals and data quality | 1 | 1 | 2 | 3 | 3 | 1 | 3 | 2 | 1 | 2 | 3 | 2 | 1 | 0 |
| Weather and safety | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 3 | 2 | 2 | 2 | 1 |
| Flexibility of a task | 1 | 3 | 1 | 1 | 1 | 1 | 1 | 2 | 2 | 2 | 2 | 1 | 1 | 1 |
| Night automation | 3 | 3 | 3 | 1 | 1 | 3 | 1 | 3 | 3 | 3 | 2 | 2 | 2 | 2 |
| Headless operation and remote control | 3 | 3 | 3 | 2 | 2 | 3 | 2 | 2 | 3 | 2 | 1 | 1 | 1 | 0 |
| Moving targets: comets, asteroids | 3 | 3 | 1 | 3 | 2 | 1 | 2 | 3 | 2 | 3 | 0 | 1 | 0 | 0 |
| Projects and time accounting | 3 | 2 | 1 | 3 | 3 | 2 | 3 | 1 | 1 | 1 | 1 | 0 | 0 | 0 |
| **Total (max 36)** | **31** | **30** | **28** | **28** | **27** | **26** | **25** | **25** | **24** | **22** | **15** | **14** | **9** | **5** |

Notes on individual scores:
- INDIGO scores 3 for flexibility of a task, the only 3 in the table: a task is a full program with access to the whole bus, and the hooks use the same language. See [A task is one plain-text document](#2-a-task-is-one-plain-text-document).
- INDIGO's target-position score is 2: it has no horizon profile and no per-filter limits. Its global minimum and maximum altitude are the same at every azimuth.
- INDIGO scores 2 for sky conditions, level with LCO: transparency, sky brightness and airmass-scaled seeing per task with a hold time and an optional abort, but checked against the readings of now and planned as if they last, without the forecasts and sky models of ESO, Gemini, ALMA and Rubin. It is the 3 of the amateur ranking above.
- INDIGO scores 3 for moving targets, level with LCO, Gemini, ACP and Voyager: the plan and every constraint follow the orbit. Searching for the elements online is out of scope.
- INDIGO scores 2 for time accounting: hours per project and semester that limit the starts and the plan, without the kinds of time and the balancing of the large observatories. It is the 3 of the amateur ranking above.
- Voyager scores 1 for sky conditions: RoboTarget can use a sky-quality (SQM) limit.
- N.I.N.A. Target Scheduler has no sky-condition constraints yet; its documentation lists them as planned.
- Ekos scores 2 for urgent targets because its greedy scheduler interrupts a running job for a higher-priority one, and 0 for cadence because it repeats jobs without a revisit interval.
- INDIGO and ACP score 2 for cadence. INDIGO gives every run a window with a tolerance and checks the whole series before its first run, but counts the windows from the end of the run before, not on a fixed period as LCO does (`@repeat … every … tolerance`). ACP repeats a time series with a spacing and a tolerance, and its monitor interval in days has no tolerance. INDIGO's 2 is the 3 of the amateur ranking above. Voyager scores 1 because its time intervals have to be listed one by one.
- Planning scores the quality of the plan for the night, not the scale of the optimisation. Slew and filter-change costs, several telescopes and thousands of observations belong to the out-of-scope areas and add nothing here. INDIGO scores 3 with LCO, Rubin and ZTF: `VISIBILITY` plans the whole night, maximises the altitude quality of every run, keeps every run and, through `VISIBILITY_FLIP_PENALTY`, avoids meridian flips where they cost more than they gain. Flip avoidance is part of the quality of the plan: a flip interrupts the imaging and needs a re-centre, refocus and guider restart, which is not a slew cost. Its limit of 64 runs per night is far above an amateur night.

By total:

1. **LCO (31)**
2. **INDIGO Scheduler Agent (30)**, the leading amateur tool
3. **Rubin (28)** and **Gemini (28)**
4. **ESO VLT (27)**
5. **ZTF (26)**
6. **ALMA (25)** and **ACP Scheduler (25)**
7. **RTS2 (24)**
8. **Voyager RoboTarget (22)**
9. **N.I.N.A. Target Scheduler (15)**
10. **Ekos Scheduler (14)**
11. **Sequence Generator Pro (9)**
12. **APT SessionCraft (5)**

INDIGO is one point behind LCO, two ahead of Rubin and Gemini, and ahead of every other amateur tool. Its strengths are night planning, task flexibility, urgent interruption, safety handling, night automation and headless operation, and it has no zero. Orbital elements and project hours add 5 points; without these two areas it has 25 of 30, level with LCO (25) and behind Rubin (26). A horizon profile (+1) would bring it to 31; data-quality reruns (+1 to 2) and a predicted sky brightness of the Moon (+1) to about 33 to 34, above LCO. Differences of one or two points are within the uncertainty of the scores.

## Suggested priorities

1. **Progress towards a goal in frames per filter**, possibly with image grading.
2. **Per-filter constraints** and a **horizon profile**.
3. **Mosaics** and **`@timeout`**.
4. Optionally a **warning level** between safe and unsafe that stops new tasks but lets the running one finish.
5. From the professional systems: **feedback from data quality**, so that a run with poor frames, or one whose measured conditions fell outside its limits, does not count toward `@repeat`, and a **predicted sky brightness of the Moon** in the plan, so that `@sky` is planned and not only checked. Both are possible later extensions of the implemented [Sky condition constraints](SCHEDULER.md#sky-condition-constraints) (`@transparency`, `@sky`, `@seeing`, `@conditions`).

## Sources for moving targets, time accounting and cadence

Read in December 2026, those for cadence in January 2027, partly as search excerpts; a missing feature means that none was found, not that its absence is proven.

- LCO: [developer documentation](https://developers.lco.global/), [longer period time series](https://lco.global/education/observing/observing-longer-period-time-series/), [NEOExchange](https://arxiv.org/html/2102.10144v1)
- Gemini: [non-sidereal targets](https://www.gemini.edu/observing/phase-ii-requesting-monitoring-observations/non-sidereal-targets), [observing policies](https://www.gemini.edu/observing/policies)
- ESO: [moving targets](https://www.eso.org/sci/observing/phase2/SMSpecial/MovingTargets.html), [execution overheads](https://www.hq.eso.org/sci/observing/phase2_p115/SMPolicies/ExecutionOverheads.html)
- ALMA: [Proposer's Guide](https://almascience.eso.org/proposing/proposers-guide), [user policies](https://almascience.eso.org/documents-and-tools/cycle3/alma-user-policies)
- Rubin: [target-of-opportunity system](https://arxiv.org/html/2607.00217v1), [RTN-011](https://rtn-011.lsst.io/v/v5.1/RTN-011.pdf)
- ZTF: [surveys and scheduler](https://arxiv.org/pdf/1905.02209), [twilight survey](https://arxiv.org/pdf/2409.15263)
- RTS2: [MPC elements](https://rts2.org/wiki/doku.php?id=howto:mpec), [class list](http://rts-2.sourceforge.net/doc/html/annotated.html)
- ACP: [observing plans](http://solo.dc3.com/ar/RefDocs/HelpFiles/ACP81Help/planfmt.html), [time series form of ACP Scheduler](http://astronomy.nmsu.edu/tmo/ACP%20Web%20Data/Doc%20Root/author.html)
- Voyager: [RoboTarget dynamic targets](https://forum.starkeeper.it/t/robotarget-new-dynamic-targets-robotic-automation/4514), [release 2.3.12](https://forum.starkeeper.it/t/voyager-2-3-12-release-built-2025-02-16-32bit-and-64bit/5325/1), [orbit data](https://wiki.starkeeper.it/index.php/RoboOrbits_Data), [repeated observations](https://forum.starkeeper.it/t/period-repeat-observation/4221)
- N.I.N.A. Target Scheduler: [FAQ](https://tcpalmer.github.io/nina-scheduler/faqs.html), [filter cadence](https://tcpalmer.github.io/nina-scheduler/adv-topics/ts5-beta.html)
- Ekos: [scheduler source](https://github.com/KDE/kstars/tree/master/kstars/ekos/scheduler), [handbook](https://kstars-docs.kde.org/en/user_manual/ekos-scheduler.html)
- SGP: [forum on comet tracking](https://forum.sequencegeneratorpro.com/t/comet-tracking/14245)
- APT: [comets on Cloudy Nights](https://www.cloudynights.com/forums/topic/856211-apt-goto-track-comets/)
