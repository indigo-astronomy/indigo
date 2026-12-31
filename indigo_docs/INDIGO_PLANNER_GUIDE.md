# INDIGO Planner Agent - User Guide

Revision: 26.12.2026 (draft)

Author: **Peter Polakovic**

e-mail: *peter.polakovic@cloudmakers.eu*

## Quick start

### Introduction

The INDIGO Planner Agent runs your observing tasks unattended. You give it a list of tasks. Each task says what to do, how many times, and under which sky conditions it may run. The planner turns the work that is still to be done into a plan of timed executions, and then executes that plan night after night until every task is done.

A task is a short text. A few `// @key value` header lines tell the planner when and how often the task may run. An ordinary `Sequencer.js` program follows and does the work. The planner runs that program in the Scripting Agent.

What makes the planner different from a simple queue:

- **It plans ahead.** The plan is visible before the night starts: every planned execution has a start, an end and a latest admissible start.
- **Every execution has an identity.** Each run of a task gets its own UUID and its own line in the task, with its state, times and outcome. The history of a task is kept in the task itself.
- **One item, one task.** Everything about a task, its settings, state, plan and history, is in one text item of one property. A client shows a task from that item alone.

You control the planner through the INDIGO properties of the device **Planner Agent**. This guide has three parts: a quick start, the concepts with examples, and a reference with the exact rules.

See also: [Sequencer.md](../indigo_drivers/agent_scripting/library/Sequencer.md) for the sequence steps, [DESIGN.md](../indigo_drivers/agent_planner/doc/DESIGN.md) for the technical description, [PROPERTIES.md](PROPERTIES.md#planner-agent) for the property reference and [INDIGO_AGENTS.md](INDIGO_AGENTS.md#planner-agent) for the agent overview.

### Features

**Tasks**

- A task is a `Sequencer.js` program with a header of `// @key value` lines. See [Tasks](#tasks).
- Three kinds: ordinary tasks are planned, urgent tasks run ahead of the plan, hooks run at events of the night. See [Task kinds](#task-kinds).
- Tasks are added, edited, disabled and deleted by writing text, no command property is needed. See [Managing tasks](#managing-tasks).
- A task may need several successful executions, spaced in time, with a retry budget for failures. See [Executions, repeats and retries](#executions-repeats-and-retries).

**When a task runs**

- Constraints on altitude, airmass, hour angle, Moon separation (also one that relaxes away from the full Moon), Moon illumination, twilight and time windows, all checked for the whole run. See [Constraints](#constraints).
- Comets, asteroids and other moving targets, by coordinates and rates or by orbital elements. See [Moving targets](#moving-targets).
- A global altitude band for every target, and a choice of the night: civil, nautical or astronomical, with offsets. See [The night](#the-night).
- Priorities that are absolute: higher priority work is planned first. See [Priorities and strategies](#priorities-and-strategies).
- Two planning strategies: COMPACT (as early as possible) and ALTITUDE (as high in the sky as possible, with a cost for meridian flips). See [Priorities and strategies](#priorities-and-strategies).

**Running the plan**

- Plans ahead and re-plans automatically between executions, over as many nights as needed. See [Executing the plan](#executing-the-plan).
- Pause, a graceful stop, an immediate abort, and an abort of the running execution only. See [Pause, stop and abort](#pause-stop-and-abort).
- Urgent tasks that wait for the running execution or interrupt it. See [Urgent tasks](#urgent-tasks).
- A common equipment setup that every ordinary and urgent run starts from. See [Task defaults](#task-defaults).
- Hooks for the observatory routine: start-up, shut-down, night start and end, idle, resume, unsafe and safe. See [Hooks](#hooks).
- An unsafe hold driven by the Auxiliary Agent, with a delay before work resumes. See [Unsafe conditions](#unsafe-conditions).
- Durations taken from the header, from the last successful run or from an estimate of the program. See [Durations](#durations).

**Reliability**

- Everything is saved in the agent's standard configuration file after every change. See [What happens when the server restarts](#what-happens-when-the-server-restarts).
- An execution that was running when the server restarted is followed until it ends.

### What you need

- **The Scripting Agent.** It runs every task and estimates durations. It must come from an INDIGO version that embeds `Sequencer.js` (the global `indigo_sequencer_source`). The planner loads that copy itself, so no client has to load the library.
- **The Mount Agent.** Its `GEOGRAPHIC_COORDINATES` are the site. Planning needs a site, also for tasks without a target. 0° N, 0° E counts as no site.
- **The Auxiliary Agent, for weather and safety** (optional). Its `AGENT_AUX_SAFETY` drives the unsafe hold. Without it, safety is not monitored.
- **The agents your tasks use**, such as the Imager and Guider Agents and a plate solver agent, set up as for any sequence.
- **All these agents related** to the planner in its `FILTER_RELATED_AGENT_LIST`, at most one per role. See [Related agents](#related-agents).
- **The site, set in the Mount Agent.** For example:

  ```
  indigo_prop_tool set "Mount Agent.GEOGRAPHIC_COORDINATES.LATITUDE=48.1;LONGITUDE=17.1;ELEVATION=150"
  ```

> **Note:** All times that the planner accepts or shows are in UTC, in the form `YYYY-MM-DDTHH:MM:SSZ`. Nightly windows (`@window HH:MM HH:MM`) are in UTC as well.

### Loading the agents

Name the agents when you start the server:

```
indigo_server indigo_agent_scripting indigo_agent_mount indigo_agent_imager indigo_agent_guider indigo_agent_astrometry indigo_agent_auxiliary indigo_agent_planner
```

Add the device drivers your equipment needs. Or load the agents into a running server, one driver per command:

```
indigo_prop_tool set "Server.LOAD.DRIVER=indigo_agent_planner"
```

The Planner Agent and the [Scheduler Agent](INDIGO_SCHEDULER_GUIDE.md) cannot run in the same server: whichever of them is loaded second fails to load with an error naming the other, so unload one before you load the other.

Then relate the agents. Each item of `FILTER_RELATED_AGENT_LIST` is the name of an agent on the bus:

```
indigo_prop_tool set "Planner Agent.FILTER_RELATED_AGENT_LIST.Scripting Agent=ON;Mount Agent=ON;Imager Agent=ON;Guider Agent=ON;Astrometry Agent=ON;Auxiliary Agent=ON"
```

The selection is not saved, as for every filter agent. Relate the agents again after a server restart, or let your client do it. The [web page](#the-web-page) of the planner does it when it is open.

### The web page

`indigo_server` has a web page for the planner. Open `http://<host>:7624/planner.html`, or use the Planner icon in the navigation bar of the other INDIGO web pages, which is shown while a Planner Agent is loaded; otherwise open the page by its URL. The page:

- loads the Scripting and the Planner Agent when they are missing, and relates one available agent for each role while no process runs. It doesn't load a Mount Agent: without a related one that has a site, the page shows a warning;
- lists the tasks with their state and time, and shows the phase of the planner, the running and the next execution and the night;
- edits a task as a form (**Parameters**) or as its text (**Source**), and shows its history (**Executions**). A change is sent with the Save button, and a refused one stays in the page together with the reason;
- reschedules, executes, pauses, stops and aborts the plan, and changes the planner settings.

The page shows times in the time zone of your browser, or in UTC with **Use UTC** in its settings. **Source** always shows the protocol text, which is in UTC. A nightly time window entered in local time is converted with the UTC offset of the current day, so it moves by one hour when daylight saving time starts or ends.

### How to talk to the planner

The examples in this guide use `indigo_prop_tool`:

- **Add a task from a file** with `set_script`. It sends the content of the file as the `TASK` item:

  ```
  indigo_prop_tool set_script -s "Planner Agent.AGENT_PLANNER_ADD_TASK.TASK=m42.task"
  ```

- **Read the tasks** with `list -f`. Each task is one item of `AGENT_PLANNER_TASKS`, named by its UUID and labelled with its `@name`. `-f` prints the whole text:

  ```
  indigo_prop_tool list -f "Planner Agent.AGENT_PLANNER_TASKS"
  ```

- **Read the state of the planner:**

  ```
  indigo_prop_tool list "Planner Agent.AGENT_PLANNER_STATUS"
  ```

- **Start, pause, stop** with `set`, for example `indigo_prop_tool set "Planner Agent.AGENT_START_PROCESS.EXECUTE_PLAN=ON"`.
- **Delete a task** by writing its item empty: `indigo_prop_tool set "Planner Agent.AGENT_PLANNER_TASKS.<uuid>="`.
- **Reach a remote server** with `-r host` after the command word.

> **Note:** `indigo_prop_tool set_script` loads a file only into items named `TASK` or `SCRIPT`. It can't load a file into a task item of `AGENT_PLANNER_TASKS`, which is named by a UUID, and `set` sends at most one line of 511 bytes. Edit a task in the [web page](#the-web-page) or with another client that can write a long text item. Without such a client, delete the task and add its changed text again, which starts it without history.

`indigo_prop_tool` also prints the messages of the planner that answer your change, such as the reason of a rejection.

### A first task in five minutes

This walk-through needs the Planner, Scripting and Mount Agents and a site. The test task waits ten seconds and uses no equipment.

1. Relate the agents:

   ```
   indigo_prop_tool set "Planner Agent.FILTER_RELATED_AGENT_LIST.Scripting Agent=ON;Mount Agent=ON"
   ```

2. Save this task as `test.task`:

   ```js
   // @name Test
   // @duration 1

   var sequence = new Sequence(planner_task.name);
   sequence.wait(10);
   sequence.start();
   ```

   It has no `@target`, so it has no twilight limit and can run at any time.

3. Add it:

   ```
   indigo_prop_tool set_script -s "Planner Agent.AGENT_PLANNER_ADD_TASK.TASK=test.task"
   ```

   An accepted text ends with `[OK]` and the message `Task <uuid> added`. A rejected one ends with `[ALERT]` and the first error, for example `line 2: @bogus: unknown key`. The task is now an item of `AGENT_PLANNER_TASKS`, and its text shows the lines the planner added:

   ```text
   // @task 6f1c0a52-8d0e-4b8e-9a1f-3c2d4e5f6a7b
   // @name Test
   // @kind ordinary
   // @enabled yes
   // @executions 1
   // @duration 00:01:00
   // @created 2026-11-29T18:02:11Z
   // @state UNPLANNED succeeded 0/1 planned 0 outstanding 1
   // @effective_duration 00:01:00 set
   // @reason -
   // @last_event -

   var sequence = new Sequence(planner_task.name);
   ...
   ```

4. Plan it, and look at the plan:

   ```
   indigo_prop_tool set "Planner Agent.AGENT_START_PROCESS.RESCHEDULE_PLAN=ON"
   ```

   The planner answers `Planned 1 of 1 outstanding executions until <horizon end>`. The task now has a planned execution, with its own UUID, planned start, planned end and latest admissible start:

   ```text
   // @state PLANNED succeeded 0/1 planned 1 outstanding 0
   // @execution 0c4e...-... 2026-11-29T18:02:30Z PLANNED 2026-11-29T18:02:30Z 2026-11-29T18:03:30Z 2026-11-30T05:58:00Z -
   ```

5. Execute the plan:

   ```
   indigo_prop_tool set "Planner Agent.AGENT_START_PROCESS.EXECUTE_PLAN=ON"
   ```

   By now the planned start of step 4 has passed. That does not matter: an execution may start late, up to its latest admissible start, while its constraints hold, and this task has no constraints, so its latest start is near the end of the horizon, hours away. Only an execution whose latest start has passed is a missed window. Step 4 is optional, too: `EXECUTE_PLAN` plans by itself when there is no plan.

   The planner takes the sequencer of the Scripting Agent, dispatches the execution and follows it. Ten seconds later the execution is `SUCCEEDED` with its measured run length. Nothing is left, so the process ends by itself with `All tasks finished`.

6. Delete the task:

   ```
   indigo_prop_tool set "Planner Agent.AGENT_PLANNER_TASKS.6f1c0a52-8d0e-4b8e-9a1f-3c2d4e5f6a7b="
   ```

## Concepts

### Tasks

A task is one text:

```js
// @name M42 LRGB
// @priority 10
// @executions 3 every 60
// @retry 1 after 30
// @target 05:35:17.3 -05:23:28
// @altitude 30
// @moon_separation 40 width 7

var sequence = new Sequence(planner_task.name);
sequence.set_object_name("M42");
sequence.precise_goto(5, planner_task.ra, planner_task.dec);
sequence.capture_batch(20, 120);
sequence.start();
```

- **The header** is the run of `// @key value` lines at the top. Empty `//` lines may be mixed in. Keys are case-insensitive.
- **One empty line** separates the header from the body.
- **The body** is a `Sequencer.js` program that builds a `Sequence` and calls `start()`. It is kept as written, except that line ends become LF and trailing white space is dropped.
- **Limits:** header and body together at most 16 KiB in the form the planner writes them: the header lines it writes, which always include `@task`, `@name`, `@kind`, `@enabled` and `@executions` (about 110 bytes), each with its line feed, the empty line and the body. The read-only lines and the `@execution` lines the planner adds do not count. The body must not be empty, and there are at most 128 tasks. A task with its records is saved as one configuration entry of at most 512 KiB less 1 KiB (about 610 records with failure messages of the longest length); a task that grows beyond that is not saved and is missing after a restart, see [What happens when the server restarts](#what-happens-when-the-server-restarts).

The planner identifies a task by its UUID, `@task`. A text without `@task` gets a new one when it is added. `@name` is only a label: two tasks may have the same name, and nothing is looked up by it.

The planner adds read-only lines to every task it publishes: `@created`, `@state`, `@effective_duration`, `@reason`, `@last_event`, one `@execution` line per execution record and one `@position` line per record with a position. It ignores these lines when you send the text back, so you can edit the published text and write it back as it is. See [The published task](#the-published-task).

### Task kinds

`@kind` decides what the task is. It is set when the task is added and can't change later.

| Kind | Planned | Runs | Typical use |
| --- | --- | --- | --- |
| `ordinary` (default) | yes | at its planned time | the imaging work |
| `urgent` | never, but the plan keeps its predictable runs free | ahead of the plan, as soon as it may run | a transient, a target of opportunity |
| `hook` | never | at the events named in its `@trigger` | opening, cooling, parking, closing |

Not every key fits every kind. A key that does not fit is rejected, for example `line 3: @trigger: not allowed for an ordinary task`. See [Header keys](#header-keys).

### Executions, repeats and retries

`@executions N` asks for N successful executions. `every M` keeps at least M minutes between the starts of two of them:

```js
// @executions 3 every 60
```

Each execution that has any data gets a record, a line `// @execution ...` in the task. An execution that is only still owed, because nothing has happened to it yet, has no line; its number is shown in `@state` as `outstanding`.

`@retry count after M` allows `count` failures of the task to be retried. A retried failure raises the number of outstanding executions by one, and the next execution waits at least M minutes after that failure:

```js
// @retry 2 after 30
```

The budget belongs to the task, not to one execution. These do not use the budget: a missed window, a dispatch that was refused because another sequence ran, and an interruption by an urgent task or by unsafe conditions. They return the execution to `UNPLANNED` with its UUID, and it is planned again.

A failure after a user `ABORT` is `retry pending` until the next planning run decides it: `retried` while the budget allows, otherwise `final`.

An execution you cancel with `ABORT_TASK` is `cancelled`. It counts as one of the N executions, it is never run again, and it neither uses the retry budget nor starts the retry delay. The other executions of the task stay owed and run as planned; `every` counts the start of the cancelled one.

**An example.** A task with `@executions 2` and `@retry 1`. The first execution succeeds, the second fails and is retried, the third succeeds. The task is `SUCCEEDED`, and all three records stay visible:

```text
// @state SUCCEEDED succeeded 2/2 planned 0 outstanding 0
// @execution 7b1e... 2026-11-28T22:28:10Z SUCCEEDED 2026-11-28T21:04:00Z 2026-11-28T22:28:10Z - -
// @execution 91aa... 2026-11-28T23:40:12Z FAILED 2026-11-28T22:31:05Z 2026-11-28T23:40:12Z - - retried: Step failed: guiding did not settle
// @execution c3f0... 2026-11-29T21:00:40Z SUCCEEDED 2026-11-29T19:20:00Z 2026-11-29T21:00:40Z - -
```

### Task state

The state of a task is never stored; it follows from its records. It is the first that applies:

| State | When |
| --- | --- |
| `RUNNING` | an execution of the task runs |
| `SUCCEEDED` | N executions succeeded |
| `FAILED` | every required execution has ended and not all succeeded: the retry budget is used up, the window has ended, or you cancelled an execution |
| `PLANNED` | at least one execution is planned |
| `UNPLANNED` | executions are outstanding and none is planned |

A hook has no N. It is `RUNNING` while it runs, otherwise it has the state of its last run, or `UNPLANNED` before the first one.

Whether a task is enabled, unreachable or has a script error is not a state. It is shown in `@reason`.

### Constraints

A constraint must hold for the **whole run** of an execution, including both ends. The planner uses a one-minute grid and checks every second in any interval where a limit could be crossed. This catches brief gaps near a target’s highest altitude and short openings between twilight and target setting or before moonrise. The time resolution is one second.

| Key | Example | Meaning |
| --- | --- | --- |
| `@altitude` | `@altitude 30` or `@altitude 30 70` | the target at least 30° high, and at most 70° |
| `@airmass` | `@airmass 2` | airmass at most 2 |
| `@hour_angle` | `@hour_angle -3 3` | hour angle between −3 h and +3 h; `@hour_angle 3 -3` wraps through 12 h |
| `@moon_separation` | `@moon_separation 40 width 7` | at least 40° from the Moon while it is up; see below |
| `@moon_illumination` | `@moon_illumination 50` | Moon at most 50 % illuminated while it is up |
| `@twilight` | `@twilight nautical` | the Sun below −6° (`civil`), −12° (`nautical`), −18° (`astronomical`), a given altitude, or `none` |
| `@window` | `@window 2026-12-01T18:00:00Z 2026-12-08T06:00:00Z` | only within this time; `-` leaves an end open |
| `@window` | `@window 20:00 02:30` | only between 20:00 and 02:30 UTC, every day |

- **Targets.** `@target` is the J2000 position, RA in hours and Dec in degrees, sexagesimal (`05:35:17.3 -05:23:28`) or decimal. The planner precesses it to the date. `@altitude`, `@airmass`, `@hour_angle` and `@moon_separation` need `@target` or `@orbit`. For a body of the solar system see [Moving targets](#moving-targets).
- **The altitude band.** Every task with `@target` or `@orbit` must also stay above the horizon and within the global band `MIN_ALTITUDE`..`MAX_ALTITUDE` of `AGENT_PLANNER_SETTINGS` (20° and 90° by default). `@altitude` narrows the band for one task; it never widens it.
- **Twilight.** A task with `@target` or `@orbit` has `astronomical` twilight by default, a task without one `none`.
- **The Moon** counts only while it is above the horizon. With `width W`, the separation limit falls off with the days A from full Moon as `D / (1 + (A / W)²)`: `@moon_separation 40 width 7` asks for 40° at full Moon, 20° seven days from it, and 8° fourteen days from it.
- **Unreachable targets.** A target that can never stand within the altitude band at the site is not planned. Its `@reason` gives the numbers, for example `unreachable: culminates at 15.3°, below the minimum altitude 20°`. A change of the band, the site or the task can make it reachable again.
- **An absolute window that ends** before the outstanding executions can run makes them `FAILED` with `window expired`, and the task ends `FAILED`. An edit that moves the end into the future undoes this. A nightly window never expires.

> **Tip:** The duration matters for constraints. A two-hour task with `@altitude 40` needs two hours in a row above 40°. Split long work into several executions (`@executions`) when the target is high for a short time only.

### Moving targets

A comet or an asteroid moves against the stars. There are two ways to describe it, for ordinary and urgent tasks:

| | `@target` with `@motion` | `@orbit` |
| --- | --- | --- |
| You give | the position at the start and constant rates | the orbital elements |
| Planning uses | the fixed `@target` | the position at every time of the night |
| The script gets | the header values | the position and the rates computed for its start |
| Another night | **needs a new `@target` and new rates** | works as it is, while the elements are recent |

**`@motion`** takes the rates in RA, multiplied by cos(Dec), and in Dec, and their unit, `arcsec/s`, `arcsec/min` or `arcsec/h`:

```js
// @target 10:25:55.6 +35:07:23
// @motion 45.2 -12.8 arcsec/h
```

> **Important:** With `@motion`, `@target` is the position of the object **at the start of the execution**. The planner does not move it: a repeat, a retry or a run in another night gets the same coordinates. Update `@target`, and the rates when they changed, for another night or another start time.

**`@orbit`** takes the elements in one of three forms: a line copied from `MPCORB.DAT` or from `CometEls.txt` of the Minor Planet Center, or pairs of a name and a value, for a comet with `q` and `T` or for an asteroid with `a` and `M`:

```js
// @orbit 0012P         2024 04 21.2225  0.782051  0.954755  199.0392  255.8698   74.1364  20261221   5.0  6.0  12P/Pons-Brooks
```

```js
// @orbit 00004    3.25  0.15 K2669  81.19019  151.46856  103.70135    7.14393  0.0902037  0.27161836   2.3613660  0 E2026-U73
```

```js
// @orbit q 0.782051 e 0.954755 i 74.1364 node 255.8698 peri 199.0392 T 2024-04-21.2225 epoch 2026-12-21
```

```js
// @orbit a 2.3613660 e 0.0902037 i 7.14393 node 103.70135 peri 151.46856 M 81.19019 epoch 2026-06-09
```

The planner separates the fields of an MPC line by their blanks, so their number does not matter, and it keeps the text as you wrote it. Distances are in AU, angles in degrees for the ecliptic and equinox J2000, dates are `YYYY-MM-DD.ddd` or a Julian date (TT). The pairs after the first may be in any order. `@orbit` can't be combined with `@target` or `@motion`.

**The body** slews to the position and then tells the mount the rates. The same body works for both ways:

```js
var sequence = new Sequence(planner_task.name);
sequence.set_track_rate("SIDEREAL");
sequence.precise_goto(5, planner_task.ra, planner_task.dec);
sequence.set_object_motion(planner_task.ra_rate, planner_task.dec_rate, planner_task.rate_unit);
sequence.capture_batch("12P", 20, 120);
sequence.reset_track_rate_offset();
sequence.start();
```

- **Put `set_object_motion()` right after the slew.** The position is that of the start of the execution. Until the rates are applied the object moves on, so it stands off by its rate × the delay: after 5 minutes 1″ for Vesta, 14″ for 12P/Pons-Brooks at 169″/h, 190″ for Phaethon at 2300″/h. This shifts the object in the frame and does not trail it.
- **The mount must have a track rate offset** (`MOUNT_TRACK_RATE_OFFSET`), and the target must be more than 1° from a pole. Otherwise `set_object_motion()` fails, and with it the execution.
- The planner clears the offset around every run, see [Where the data goes](#where-the-data-goes).

**Accuracy of the elements.** The planner computes a two-body orbit, without the pull of the planets. Compared with JPL Horizons the position is within 2″ at the epoch of the elements for objects farther than about 0.07 AU. 60 days from the epoch it was up to 17″ off for Eros and Phaethon, and up to about 2′ for 1994 PC1 at 0.013 AU from the Earth. For a very close approach such elements are useless. Use elements with a recent epoch. When it is more than 120 days away, the planner reports `its orbital elements are for <date>, <n> days from now` and runs the task anyway.

**Constant rates drift.** The rates are those of the start of the execution, for your site, and they do not change while it runs. The object therefore slowly leaves its place in the frame. The largest drift over all start times of a day at a site in Bratislava:

| Object, distance | Motion | after 1 h | 2 h | 4 h | 8 h |
| --- | --- | --- | --- | --- | --- |
| Vesta, 1.7 AU | 14″/h | 0.1″ | 0.6″ | 2.2″ | 8″ |
| 12P/Pons-Brooks, 1.6 AU | 169″/h | 0.1″ | 0.6″ | 2.3″ | 9″ |
| C/2023 A3, 0.5 AU | 686″/h | 1.7″ | 7″ | 27″ | 108″ |
| Eros, 0.21 AU | 149″/h | 1.0″ | 4″ | 16″ | 57″ |
| Phaethon, 0.07 AU | 2300″/h | 11″ | 45″ | 178″ | 699″ |
| 1994 PC1, 0.013 AU | 7365″/h | 82″ | 330″ | 1342″ | 5432″ |

> **Tip:** Use several short executions instead of one long one. With `@orbit`, `// @executions 8` and a body of 30 minutes get a new position and new rates every half an hour. This doesn't help with `@motion`, whose values stay those of the header. For an object as near as 1994 PC1 even short executions drift visibly.

**The positions of the executions.** Every execution of a task with a position has a line `// @position <execution uuid> <ra> <dec>`, also for a fixed `@target`. For a planned execution it is the position predicted for its planned start, for one that has started it is the position its script got, and it stays in the history when you edit the target later. Executions recorded by an earlier version of the planner have no such line.

### Durations

Planning needs to know how long an execution runs. The duration in use is shown in `@effective_duration` with its source:

1. `set`: `@duration` in the header, in minutes or `HH:MM[:SS]`;
2. `measured`: the run length of the last successful execution of the same body, without the time it was paused;
3. `estimated`: an estimate of the body;
4. `default`: 60 minutes.

**The estimate.** When a task is added or its body changes, the planner runs the body on the Scripting Agent with `start()` replaced. The `Sequencer.js` library counts what the sequence would do, and the planner adds its overheads:

```text
duration = exposure time + frames × FRAME_OVERHEAD + Σ (count × duration of each slow step type) + operations × OPERATION_OVERHEAD + waits
```

Slow steps (focusing, precise goto, slew, sync and center, mount park and home, dome slew, park, open and close, guiding calibration, enabling the cooler, a filter change and a rotator move) are counted per type and take the approximate average durations of `AGENT_PLANNER_OPERATION_DURATIONS`, see [Settings](#settings). The other equipment steps, unpark, dome unpark and guiding start, are operations and add `OPERATION_OVERHEAD` (5 s) each; `FRAME_OVERHEAD` (10 s) is added per frame. A step inside `repeat()` counts once per iteration. A change of an overhead or an operation duration applies at once to every estimated duration; the planner keeps the counts, so the body is not estimated again. A `Sequencer.js` whose `estimate()` has no per-type counts counts its slow steps as operations. A body with steps of unknown length, an estimate that gets no answer within 10 s, or a Scripting Agent without the embedded library give the default, with a message that asks for `@duration`.

> **Important:** The body runs for the estimate too. It must only build its sequence before `start()`: no property changes, no timers, no messages. The planner can't check this.

A body that throws during the estimate, or that never calls `start()`, is a **script error**. The task shows `script error: ...` in `@reason` and is not planned until you edit it. Any edit, even one that writes the same text back, estimates it again.

The duration is a planning value only. It does not limit a run. A run that should stop at a limit uses its own steps, such as `break_if_target_altitude_below()`.

The estimate leaves the [task defaults](#task-defaults) out.

Hooks get no estimate. Give a hook `@duration` when its time matters: only a hook with `@duration` reserves time at the ends of the night or starts `RESUME` ahead of the planned start. Without it the hook reserves nothing, and its `@effective_duration` shows the default of 60 minutes, or the measured length of its last successful run.

### The night

The planner's night is the time the Sun is below the altitude of the selected night item of `AGENT_PROCESS_FEATURES`:

| Item | The Sun below | Default |
| --- | --- | --- |
| `NIGHT_CIVIL` | −6° | |
| `NIGHT_NAUTICAL` | −12° | on |
| `NIGHT_ASTRONOMICAL` | −18° | |

Exactly one item is on. Turning one on turns the others off.

`NIGHT_START_OFFSET` and `NIGHT_END_OFFSET` shift the ends of the night, in minutes; negative is earlier. The night is shown in `AGENT_PLANNER_STATUS.NIGHT`.

The night is the frame for the hooks: `NIGHT_START`, `NIGHT_END` and the time they reserve. It is not a constraint of the tasks. When a task runs is decided by its own `@twilight`, which is `astronomical` by default for a task with a target. With the default nautical night, the hooks therefore prepare the observatory at nautical dusk, and targets start at astronomical dusk.

**The horizon.** A planning run plans from now to the later of the next sunrise and the end of the coming night. Without a night within 24 hours (a polar summer) it plans 24 hours and reports that the night hooks do not run. In a polar winter, when the night does not end, it plans 24 hours and reports that the night does not end; the polar night is one night for the hooks: `NIGHT_START` runs once and `NIGHT_END` only when the night ends. A change of `NIGHT_START_OFFSET` or `NIGHT_END_OFFSET` during a night moves its ends but keeps the night: `NIGHT_START` does not run again, and `NIGHT_END` runs at the new end, at once when the new end has already passed.

### Priorities and strategies

`@priority` runs from −1000 to 1000, default 0. Priorities are absolute: every execution of a higher priority is planned before any of a lower one. Among equal priorities the planner prefers, in this order:

1. the task whose current feasible time ends soonest, the one that sets first;
2. the higher altitude quality of the run;
3. the task with fewer feasible start minutes left;
4. the older task (`@created`);
5. the UUID, so the plan is always the same for the same input.

The strategy is chosen with the item `OPTIMIZE_ALTITUDE` of `AGENT_PROCESS_FEATURES`:

- **COMPACT** (off, the default) places executions as early as they fit, priority level by priority level. The night is filled from dusk, and nothing is left idle while some work could run, except before a predictable [urgent start](#urgent-tasks) that the work would still be running at.
- **ALTITUDE** (on) starts from the COMPACT plan and moves executions to where their targets stand higher. It maximises the sum of altitude quality × hours, where quality is the altitude in percent of the target's culmination altitude. Every expected meridian flip costs `FLIP_PENALTY` minutes of full-quality imaging. ALTITUDE never plans fewer executions than COMPACT, and it keeps the COMPACT plan when it can't improve it. A lower priority may then run before a higher one, when that raises the quality; a higher priority still decides which executions get into the plan.

When nothing but time has passed since the last plan, ALTITUDE keeps the planned times that are still feasible, so the plan does not drift while the planner waits.

### Meridian flips

The planner reads the flip settings of the Scripting Agent's sequencer (`MERIDIAN_FLIP`). With the flip enabled, an execution whose target crosses the meridian (shifted by the flip offset) during the run is expected to flip, and its `@execution` line gets the flag `flip`. ALTITUDE counts the flip as a loss.

Set the meridian flip once, in a `STARTUP` hook (`sequence.enable_meridian_flip(true, 0)`), so planning uses the same settings as the runs. A change of the flip settings makes the plan dirty.

### Executing the plan

`AGENT_START_PROCESS.RESCHEDULE_PLAN` only plans. `AGENT_START_PROCESS.EXECUTE_PLAN` plans when needed and runs the plan:

1. It takes the sequencer of the Scripting Agent for the planner and its related agents. A sequencer that another client owns refuses the start with `The sequencer is owned by <owner>`. A sequence that someone runs by hand postpones the start until it ends.
2. It runs the `STARTUP` hooks, and the `NIGHT_START` hooks when it starts during a night with work.
3. It waits for the planned start of the next execution. At that time it checks that the execution can still finish within its constraints, and dispatches it.
4. It follows the sequence until it ends, and records `SUCCEEDED` with the run length or `FAILED` with the reason.
5. With `AUTO_RESCHEDULE` on (the default), it plans again between executions whenever something changed, and at the end of each horizon it plans the next night. It never plans during a running sequence.
6. When every ordinary and urgent task has succeeded, failed or is disabled, it runs the `SHUTDOWN` hooks and ends with `All tasks finished`. With no task at all it keeps running, ready for urgent tasks.

With `AUTO_RESCHEDULE` off, only `RESCHEDULE_PLAN` assigns times. The process then ends at the end of the planned horizon, after the `SHUTDOWN` hooks.

**Late starts.** An execution may start late, up to its latest admissible start, while its constraints hold. A start that slips beyond `SLIP_TOLERANCE` (5 min), or a run that ends farther than `SLIP_TOLERANCE` away from its planned end, makes the plan dirty, so the rest is planned again. A run that ends 10 s or more off its planned end but within `SLIP_TOLERANCE` keeps the plan. With `AUTO_RESCHEDULE` on, the plan is then updated without a new search: after a late end the execution planned right after the run (back to back) starts at the actual end and the ones behind it move only as far as they must; after an early end the next execution starts at the actual end only when it was planned to start exactly at the run's planned end, the others keep their times; the order stays. With `AUTO_RESCHEDULE` off nothing is planned and the next execution simply starts late or at its planned time. The end of an `IDLE`, `RESUME`, `SAFE`, `UNSAFE` or `NIGHT_END` hook changes nothing in the plan, except when standby ends before the time a plan made in standby allowed for the `RESUME` hooks before an urgent start is over: the plan is then dirty, because the hooks took less, were stopped, or were not needed after `SAFE`; the end of a `STARTUP`, `NIGHT_START` or `SHUTDOWN` hook makes it dirty, and so does any hook aborted by the unsafe hold. An execution whose latest start has passed returns to `UNPLANNED` as a missed window and is planned again; this uses no retry.

**What is visible while it runs.** `AGENT_PLANNER_STATUS.PHASE` is `RUNNING`, the task is `RUNNING` and its record carries the start. `AGENT_PLANNER_TASK_PROGRESS.PROGRESS` says how far the running execution or hook has come, see [Task progress](#task-progress). `AGENT_PLANNER_STATUS.REASON` says why nothing runs while the planner waits, for example `<execution uuid> starts at 21:05 UTC, as planned`.

**Abort by another client.** When someone aborts the sequence of the planner in the Scripting Agent, the execution fails with `aborted externally`, and the planner pauses itself with `Execution <uuid> was aborted by another client, the planner is paused`. It continues when you turn the pause off.

### Pause, stop and abort

| Action | Property | Effect |
| --- | --- | --- |
| Pause | `AGENT_PAUSE_PROCESS.PAUSE_WAIT=ON` | nothing new starts; a running sequence is paused; turning it off resumes the same execution |
| Stop | `AGENT_ABORT_PROCESS.STOP=ON` | the running execution or hook finishes and is recorded, then the process ends with `Plan execution stopped` |
| Abort | `AGENT_ABORT_PROCESS.ABORT=ON` | the running sequence and the Guider Agent are aborted at once, and the process ends with Alert |
| Abort one execution | `AGENT_ABORT_PROCESS.ABORT_TASK=ON` | the running ordinary or urgent execution is aborted and cancelled, and the plan goes on |

- **Pause.** The hooks of `UNSAFE`, `NIGHT_END` and `SHUTDOWN` still run during a pause and are never paused, so a roof still closes. Windows can pass while paused; the executions then become missed windows and are planned again. The time an execution was paused does not count in its measured run length or its progress.
- **Stop** runs no hook afterwards, not even `SHUTDOWN`. After a `STOP` parking and closing is up to you. With nothing running the process ends at once. During the start of an execution, until the Scripting Agent has answered its dispatch (`PHASE` `STARTING`), the stop waits for the answer: a started execution finishes and is recorded, a refused one is handled as without the stop, and then the process ends.
- **Abort** fails a running execution as `retry pending: aborted by user`; the next planning run decides about the retry. The planner then waits up to `STOP_TIMEOUT` (60 s) for the Scripting, Imager, Mount, Guider and solver agents to become idle. No hook runs after an abort.
- **Abort while an execution is starting.** Until the Scripting Agent has answered the dispatch (`PHASE` `STARTING`), the abort waits for that answer. The answer may say `Another sequence is running`: a sequence that another client started just before the dispatch. Then the execution never ran: it returns to `UNPLANNED` as after any refused dispatch, uses no retry, and the other client's sequence is left alone. Any other refusal, such as a script error, is handled as without the abort. The process then ends with `Plan execution aborted`, or with the library message when the Scripting Agent has no embedded Sequencer library. When the answer confirms the start, the execution is aborted as above. Without an answer within `START_TIMEOUT` the execution fails with `Sequence start not confirmed` and a late start is aborted.
- **Abort one execution** (`ABORT_TASK`) cancels the execution, not its task. The sequence and the Guider Agent are aborted as by an abort, and the record becomes `FAILED` with `cancelled: aborted by user` at once, so a restart does not bring it back. When the agents are idle, `AGENT_ABORT_PROCESS` returns to Ok with `The execution is cancelled, the plan execution continues`, and the next execution follows without another `EXECUTE_PLAN`: it may be the next one of the same task. With `AUTO_RESCHEDULE` on the freed time is planned again; with it off the other planned starts stay. To skip the whole task, set `@enabled no` before you cancel its execution.
  - A pause stays on: nothing starts until you turn it off.
  - It is refused with Alert and changes nothing when no execution runs (`No execution is running`: while the planner waits, before the start, without a process, or while a sequence started by hand runs) and while a hook runs (`ABORT_TASK does not abort a hook`).
  - While the execution is starting (`PHASE` `STARTING`), the record is cancelled at once and the planner waits for the answer of the Scripting Agent: a started sequence is aborted then, and a sequence of another client is left alone.
  - While the execution is being stopped for an urgent task or unsafe conditions, it is cancelled instead of returning to `UNPLANNED`, as long as its sequence has not ended yet. The urgent task or the unsafe hold follows.
  - After a `STOP` it ends the execution the stop waits for, and the process then ends as stopped. A `STOP` or an `ABORT` during the cancellation ends the process as usual; the execution stays cancelled.
  - When the agents do not become idle within `STOP_TIMEOUT`, the process ends with Alert, as after an abort.
- `ABORT` during a `STOP` escalates it. Of several items in one request `ABORT` comes before `STOP`, and `STOP` before `ABORT_TASK`.
- `ABORT` during `RESCHEDULE_PLAN` ends it with `Planning aborted` and leaves every record as it was. Without a process `ABORT` changes nothing, and `STOP` is refused with `No process is running`.

### Urgent tasks

An urgent task is a task with `@kind urgent`. It is stored like any other task, but it gets no planned times. While `EXECUTE_PLAN` runs, the first urgent task that may run starts ahead of the plan, by `@priority`:

```js
// @name SN 2026abc
// @kind urgent
// @priority 100
// @interrupt abort_current
// @target 12:30:41.2 +12:23:58
// @altitude 25
// @duration 20

var sequence = new Sequence(planner_task.name);
sequence.set_object_name("SN 2026abc");
sequence.precise_goto(5, planner_task.ra, planner_task.dec);
sequence.capture_batch(10, 60);
sequence.start();
```

- **It may run** when it is enabled, has outstanding executions, its retry delay and `every` spacing have passed, its duration is known, and its window and constraints hold for the whole run. An urgent task never bypasses its own constraints.
- **Predictable starts.** When the planner can tell in advance when an urgent task will start, from its window, constraints, `every` spacing and retry delay, both strategies keep that time free. An ordinary execution starts only when it ends by the urgent start; a shorter one that fits is preferred, otherwise the planner waits and `AGENT_PLANNER_STATUS.REASON` says `<task uuid> would be interrupted by urgent task <uuid> at HH:MM UTC`. This is checked again at each start, because an execution may start later than planned. An urgent task that can't run (disabled, finished, unreachable, with a script error or an ended window) keeps nothing free.
- `@interrupt` therefore matters only for an urgent start nobody could foresee, such as a task you add during a run, or for a run that takes longer than expected.
- **`@interrupt after_current`** (default) lets the running execution or hook finish first.
- **`@interrupt abort_current`** aborts a running ordinary execution. That execution returns to `UNPLANNED` with its UUID and no retry used, and is planned again; it starts again from the beginning. A sequence started by hand is aborted too.
- **Never interrupted.** An urgent task never interrupts another urgent task or a hook.
- **Not while** the planner is paused, in the unsafe hold, or during the execution a `STOP` lets finish.
- Added while `EXECUTE_PLAN` does not run, it waits, with the message `Urgent task queued, but EXECUTE_PLAN is not running`.

An urgent task is not deleted when it ends. Delete it, or raise `@executions` to run it again.

### Hooks

A hook is a task with `@kind hook` that runs at the events listed in its `@trigger` line, only while `EXECUTE_PLAN` runs:

```js
// @name Open the observatory
// @kind hook
// @trigger STARTUP NIGHT_START RESUME
// @duration 10

var sequence = new Sequence(planner_task.name);
sequence.set_directory("/data/planner/");
sequence.enable_cooler(-10);
sequence.dome_open();
sequence.unpark();
sequence.enable_meridian_flip(true, 0);
sequence.start();
```

```js
// @name Close the observatory
// @kind hook
// @trigger SHUTDOWN NIGHT_END IDLE UNSAFE
// @duration 5

var sequence = new Sequence(planner_task.name);
sequence.park();
sequence.dome_close();
sequence.disable_cooler();
sequence.start();
```

| Trigger | Runs | When it fails |
| --- | --- | --- |
| `STARTUP` | at the start of `EXECUTE_PLAN`, before any work | `SHUTDOWN` runs, the process ends Alert |
| `SHUTDOWN` | before the automatic stop and at the end of the planned horizon; never after `STOP` or `ABORT` | the process ends Alert |
| `NIGHT_START` | once per night that has planned work, at its start, or right after `STARTUP` during such a night | `SHUTDOWN` runs, the process ends Alert |
| `NIGHT_END` | at the end of a night in which a `NIGHT_START` occurrence began, that is a night with work; also without a `NIGHT_START` hook, and when the `NIGHT_START` hook was aborted by the unsafe hold | reported only |
| `IDLE` | once when nothing has started for `IDLE_DELAY` (30 min) and the next planned or predictable urgent start is further away | reported only |
| `RESUME` | before the next ordinary or urgent execution after `IDLE` or `NIGHT_END` | `SHUTDOWN` runs, the process ends Alert |
| `UNSAFE` | once per unsafe hold, after the work was stopped | `SHUTDOWN` runs, the process ends Alert |
| `SAFE` | when the unsafe hold ends during a night with work | `SHUTDOWN` runs, the process ends Alert |

- **Several hooks per event** all run, one after the other, by `@priority` (higher first), then the oldest first. Keep independent preparations, such as the roof and the camera cooling, in separate hooks.
- **One hook, two events.** A hook that serves two events due one after the other, such as `STARTUP` and `NIGHT_START` at a start during the night, runs once for both.
- **Hooks never interrupt** a running execution. A hook that becomes due during a run runs after it.
- **Records.** Each run of a hook is a new record that names its triggers. Hooks have no retries, and the last 16 records are kept.
- **Inert hooks.** A hook without `@trigger` never runs; its `@reason` is `no trigger`. Upload a hook this way, check it, and then add its triggers by an edit. A disabled hook is skipped with `<TRIGGER> hook <uuid> is disabled`.
- **Reserved time.** The `@duration` of the enabled `NIGHT_START` and `NIGHT_END` hooks is kept free at the ends of the night, and `RESUME` hooks start their summed `@duration` ahead of the planned start. In standby that time also counts before the start of a predictable urgent task: an execution that would still run by then after the `RESUME` hooks is planned after the urgent one, and a shorter one runs first. It never makes work impossible: when some execution would lose its place, the plan ignores that time, `RESUME` runs, and the executions before the urgent one start if there is still time. Several short executions planned in a row before the urgent one are each checked on their own, so the last of them may still move behind it when the `RESUME` hooks take their whole time. A hook without `@duration` reserves nothing. While the plan is executed, the `NIGHT_START` time is kept free only until those hooks have run: after them the work starts at once, also when they took less than their `@duration`. Started during the night, the time is kept free from the start, when the hooks run.
- **Standby.** After `IDLE` or `NIGHT_END` hooks ran, the planner is in standby (`PHASE` `STANDBY`): it assumes the equipment is put away, and runs `RESUME` before the next work. Standby ends when `NIGHT_START`, `RESUME` or `SAFE` hooks succeed, or work starts.

When several events are due at the same time they run in this order: `UNSAFE`, `NIGHT_END`, `SHUTDOWN`, `SAFE`, `STARTUP`, `NIGHT_START`, `RESUME`, `IDLE`.

### Task defaults

Settings of the equipment carry over from one execution to the next: a gain or a frame that one task sets is still set when the next one starts. Task defaults (driver version 3.0.0.24 and later) are a common setup that is applied before the body of every ordinary and urgent execution, also of every repeat and retry. They are a hook with the trigger `DEFAULTS`:

```js
// @name Common setup
// @kind hook
// @trigger DEFAULTS

var defaults = new Sequence();
defaults.select_frame_type("Light");
defaults.set_frame(0, 0, 4144, 2822);
defaults.set_gain(100);
defaults.set_offset(10);
defaults.disable_dithering();
defaults.start();
```

`DEFAULTS` is not an event: the hook never runs on its own and gets no records. Its steps are put in front of the steps of the task, in the same sequence, and the task then changes what it needs. Without such a hook, or with a disabled one, tasks run as they are.

- **Opt out** of the defaults for one task with `@defaults no` in its header.
- **Allowed steps** are quick settings only: the selection of devices and of the camera mode, frame type and image format, frame, gain, offset, gamma, the DSLR settings, dithering, filter offsets and other imager features, the file name template, tracking and its rate, the solver filter and FITS headers. Captures, waits, slews, focusing, cooling, a filter change, folders, the object name and loops are refused. Set those in the body of the task, or in a `STARTUP` hook.
- **Checked** on the Scripting Agent when the hook is added or its body changes, after a restart, and whenever another Scripting Agent is related. An unusable setup shows `invalid defaults: <reason>` in `@reason`, for example `invalid defaults: step 'select_filter' is not allowed`, and is reported in a message. `planner_task` describes the hook itself during the check, without `ra` and `dec`; in a run it describes the task that runs.
- **Invalid defaults** refuse `EXECUTE_PLAN` with `The task defaults <uuid> are invalid: <reason>`: correct or disable the hook. When you make them invalid while the plan is executed, the process goes on and each run without the defaults is reported. The same happens when the check got no answer and the first run finds the defaults invalid: the run is not a failure, and the next `EXECUTE_PLAN` is refused.
- **Failures.** A setting the equipment does not have is skipped with a message. A step that fails, fails the execution with a reason that starts with `Defaults: `, under the retry rules of the task.
- **One setup.** With several enabled `DEFAULTS` hooks the first by `@priority` (higher first), then the oldest is used; the others show `defaults not used: task <uuid> provides them`.
- **Hooks** run without the defaults. A hook that names `DEFAULTS` and an event, for example `@trigger STARTUP DEFAULTS`, also runs as a whole at that event.
- **Time.** The time of the defaults is not part of the estimate or of `@duration`, and nothing is reserved for it; it is part of a measured run. The steps usually take a few seconds. When they take longer, include them in `@duration`, above all when a predictable urgent start must be kept.

`RESET` keeps the setup, like every task. On the web page switch on **Common setup before every task (not an event)** in the form of a hook, and switch off **Use the task defaults** in the form of a task that opts out.

### Unsafe conditions

With an Auxiliary Agent related, its `AGENT_AUX_SAFETY.SAFE` light is the safety source. `AGENT_PLANNER_STATUS.LAST_UNSAFE` shows when the conditions last changed.

- **Missing information** (no property, an Idle or Busy light, or the property in Alert) counts as unsafe, unless the feature `MISSING_SAFETY_IS_SAFE` is on.
- **Without an Auxiliary Agent** safety is not monitored, and nothing waits for it.

During `EXECUTE_PLAN` every unsafe report, even a short one, starts or prolongs the **unsafe hold** at once:

1. a running execution is aborted and returns to `UNPLANNED` with no retry used (`interrupted: unsafe`);
2. a running hook other than `SHUTDOWN`, `NIGHT_END` and `UNSAFE` is aborted (`aborted: unsafe`, not a failure);
3. a sequence started by hand at that moment is aborted; one started during the hold is left alone, as it may be you closing the roof;
4. the `UNSAFE` hooks run.

In the hold only the `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks start. `STOP`, `ABORT` and the pause work as usual. `AGENT_PLANNER_STATUS.REASON` shows `unsafe conditions` and, once it is safe again, `unsafe hold ends in <n> min`.

The hold ends when the conditions have been safe for `SAFE_DELAY` (10 min) without interruption. Its end makes the plan dirty, also when nothing was interrupted, so with `AUTO_RESCHEDULE` the rest of the night is planned again first. Then:

- during a night with work the `SAFE` hooks run (or `STARTUP`, when it has not run yet);
- otherwise the planner continues in standby, and `RESUME` runs before the next work.

A start of `EXECUTE_PLAN` in unsafe conditions waits for safe conditions, with `Unsafe conditions, the start waits for safe conditions`. After a server restart the conditions while the server was down are unknown, so a monitored safety counts as unsafe from the restart until it has been safe for `SAFE_DELAY`.

### Where the data goes

The planner sets nothing on the Imager Agent: no object name, no FITS keyword, no folder, and it restores nothing after a run. Every body labels its own data with `Sequencer.js` steps. The global object `planner_task` tells it which task and execution it is:

| Field | Value |
| --- | --- |
| `planner_task.task` | the task UUID |
| `planner_task.execution` | the execution UUID; empty during an estimate |
| `planner_task.name` | `@name`, or the task UUID when it is empty |
| `planner_task.run` | the number of the execution among the task's records, from 1 |
| `planner_task.estimate` | `true` during an estimate |
| `planner_task.ra`, `planner_task.dec` | the J2000 coordinates in hours and degrees: `@target`, or the position of the `@orbit` at the start of the execution; only with one of them |
| `planner_task.ra_rate`, `planner_task.dec_rate` | the rates of the object, RA multiplied by cos(Dec): of `@motion`, or of the `@orbit` at the start; only with one of them |
| `planner_task.rate_unit` | the unit of the rates for `set_object_motion()`, `s`, `min` or `h` (arcsec per it); `h` with `@orbit` |

For example:

```js
var sequence = new Sequence(planner_task.name);
sequence.set_object_name("M42");
sequence.set_subdirectory("M42/" + planner_task.execution);
sequence.set_fits_header("PLTASK", "'" + planner_task.task + "'");
sequence.set_fits_header("PLEXEC", "'" + planner_task.execution + "'");
sequence.precise_goto(5, planner_task.ra, planner_task.dec);
sequence.capture_batch(20, 120);
sequence.remove_fits_header("PLEXEC");
sequence.start();
```

- FITS string values carry their own quotes, as above.
- `set_directory()` changes `CCD_LOCAL_MODE.DIR`, the storage root whose images the Imager Agent lists for download; while the planner controls the sequencer, a `set_directory()` step that changes the root sends a warning, because the images saved under the previous root drop out of that list. Set the root once in a `STARTUP` hook and choose the folder of a task or execution with `set_subdirectory()`, a folder relative to the root, here `/data/planner/M42/<execution>/`.
- **State carries over.** What one body changes, the folder, the object name, a keyword, the filter, the binning, the cooling, stays for the next execution. Every body sets up the state it relies on.
- **The track rate offset does not carry over.** The planner sets `MOUNT_TRACK_RATE_OFFSET` of the Mount Agent to 0 after every execution or hook, also when it fails, is aborted or is interrupted by an urgent task or the unsafe hold, and it starts the next one only when the mount shows that the offset is 0. So the next target does not drift with the motion of a comet or an asteroid that a body tracked with `set_object_motion()`; a body sets the offset itself. While the mount is slow, `AGENT_PLANNER_STATUS.REASON` is `waiting for the mount to clear its track rate offset`. When it does not clear the offset within `STOP_TIMEOUT`, no further task starts and the process ends with Alert after the `SHUTDOWN` hooks. A pause stops this wait; after the resume the mount gets the full time again. `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks wait for the mount at most 5 s and then start anyway. The sequences of other clients keep their offset, and a mount without a track rate offset is left alone.
- **Set once in `STARTUP`** what all tasks share, such as the storage root (`set_directory()`) or the meridian flip.

### Managing tasks

There is no command property. Every action is a write of text:

| To | Write |
| --- | --- |
| add a task | its text into `AGENT_PLANNER_ADD_TASK.TASK` |
| edit a task | the changed text into its item of `AGENT_PLANNER_TASKS` |
| delete a task | its item empty, or blanks only |
| delete several tasks | their items empty, in one write |
| disable or enable | an edit of `@enabled no` or `@enabled yes` |
| run more of the same | an edit that raises `@executions`; the earlier records still count |
| start clean, without history | delete the task, then add its text again without `@task` |

**Editing.** The editable keys and the body are replaced, and a key you leave out returns to its default. That includes `@kind`: an edit of an urgent task or a hook must repeat its `@kind` line, otherwise it is read as an ordinary task and refused with `@kind: cannot change after ADD`. Editing the published text keeps every line it needs. The planner keeps the records and the read-only lines, so an older copy of the text can't remove history. `@task`, when present, must name the edited item, and `@kind` can't change.

- An edit of `@name` alone, and of `@priority` of a hook, keeps the plan.
- An edit of `@motion` alone keeps the planned executions too.
- Any other edit withdraws the task's planned executions; the next planning run plans them again.
- A running execution keeps the body it started with. A changed body is estimated again, and its old measured duration no longer applies.

**Deleting** a task that is running is refused with `task <uuid> is running`. A write that changes several items is applied as a whole or not at all: one refused item refuses the write, with the first error, for example `task <uuid>: line 4: @priority: expected an integer -1000..1000`.

**While the plan runs** every add, edit and delete is allowed except deleting a running task. The planner takes the change into account at its next decision.

**How to leave a state:**

| Situation | What to do |
| --- | --- |
| `SUCCEEDED`, the work should run again | raise `@executions` |
| `FAILED`, retry budget used up | raise `@executions` (raising `@retry` does not revise failures already `final`) |
| `FAILED`, an execution is `cancelled` | raise `@executions` by the number of cancelled ones |
| `FAILED`, `window expired` | move the window end into the future |
| `script error` in `@reason` | fix the body and write the task back |
| `default` duration | set `@duration`, or let a successful run measure it |
| `unreachable` in `@reason` | change `@target` or `@altitude`, the altitude band or the site |

### What happens when the server restarts

Features, settings and all tasks with their records are saved in the planner's configuration file after every change, and restored when the agent starts. The selected `PROFILE` chooses the file. Related agents are not saved.

- `EXECUTE_PLAN` does not resume by itself. Relate the agents and start it again.
- Planned executions stay. Those whose latest start has passed become missed windows at the next start and are planned again.
- An execution that was running when the server stopped is followed until its sequence ends, when it still runs. Otherwise it fails with `interrupted by planner restart, outcome unknown`, and the retry rules apply. If it ended while the planner was down and you started another sequence by hand before the planner returned, the planner takes that sequence for the execution.
- When `EXECUTE_PLAN` starts while such an execution of a hook still runs, it waits for it first. If that hook fails with a failure that stops its occurrence, the process ends Alert with that failure as after any hook: `SHUTDOWN` runs first, except when the failed hook is a `SHUTDOWN` hook or a `STOP` is pending.
- A task whose saved form would exceed 512 KiB less 1 KiB, the size the configuration reader takes of one entry, is not saved; the first save that leaves it out says `Task <uuid> is not saved: ... it will be missing after a restart`. Delete records you do not need by deleting and adding the task again, or split its work into several tasks.
- An entry of the configuration file that is longer than the reader takes, written by an earlier version, is reported as `Stored task <uuid> was not restored: the stored text reaches the configuration limit of 524288 bytes and was cut`; the other tasks are restored.
- When the configuration could not be restored completely, the planner suspends automatic saving, so the incomplete state does not overwrite the file, and says so in a message and in `AGENT_PLANNER_STATUS.REASON`. `CONFIG.SAVE` resumes saving.

## Reference

### Related agents

The roles are taken from the names of the related agents. At most one agent per role; a second one is refused with `Only one <role> agent can be related`. The list can't be changed while a process runs.

| Role | Agent | Needed for |
| --- | --- | --- |
| Scripting | `Scripting Agent` | `EXECUTE_PLAN` and estimates |
| Mount | `Mount Agent` | the site, for `RESCHEDULE_PLAN` and `EXECUTE_PLAN`; the mount of the sequencer, whose track rate offset is cleared around every execution |
| Auxiliary | `Auxiliary Agent` | safety (optional) |
| Imager | `Imager Agent` | the imager of the sequencer; waiting for it to stop |
| Guider | `Guider Agent` | the guider of the sequencer; aborted when an execution is interrupted |
| Solver | `Astrometry Agent`, `ASTAP Agent`, `Platesolver Agent` | the solver of the sequencer; without one the sequencer chooses |

- A remote agent `<name> @ <host>` can be related. The related Imager, Guider, Solver and Mount agents must be on the host of the related Scripting Agent, otherwise `EXECUTE_PLAN` is refused with `Agents must be on the host of the Scripting Agent`. The Auxiliary Agent may be on any host.
- An unrelated Imager, Guider or Mount role uses the agent of the default name on the host of the Scripting Agent.

### Header keys

Kinds: O ordinary, U urgent, H hook.

| Key | Syntax | Default | Meaning | Kinds |
| --- | --- | --- | --- | --- |
| `@task` | UUID | new at ADD | identity of the task; names its item | O U H |
| `@name` | text | empty | label only, at most 127 bytes, no control characters | O U H |
| `@kind` | `ordinary`, `urgent`, `hook` | `ordinary` | can't change after ADD | O U H |
| `@enabled` | `yes`, `no` | `yes` | a disabled task is neither planned nor run | O U H |
| `@priority` | −1000..1000 | `0` | higher first | O U H |
| `@executions` | `<N> [every <minutes>]` | `1` | N 1..1000 successful executions; minimum time between starts | O U |
| `@retry` | `<count> [after <minutes>]` | `0` | count 0..100 retried failures; delay after a retried failure | O U |
| `@duration` | `<minutes>` or `HH:MM[:SS]` | measured, estimated or 60 min | above 0, at most 24 h | O U H |
| `@target` | `<ra> <dec>` | none | J2000; RA in hours 0..24, Dec in degrees | O U |
| `@motion` | `<ra_rate> <dec_rate> <unit>` | none | constant rates of a [moving target](#moving-targets), RA multiplied by cos(Dec); `arcsec/s`, `arcsec/min` or `arcsec/h`, at most 3600 arcsec/s; needs `@target` | O U |
| `@orbit` | one line of `MPCORB.DAT` or `CometEls.txt`, `q <AU> e <ecc> i <deg> node <deg> peri <deg> T <date> [epoch <date>]` or `a <AU> e <ecc> i <deg> node <deg> peri <deg> M <deg> epoch <date>` | none | orbital elements of a [moving target](#moving-targets), at most 511 bytes; not with `@target` or `@motion` | O U |
| `@altitude` | `<min> [<max>]` | none | degrees 0..90; needs `@target` or `@orbit` | O U |
| `@airmass` | `<max>` | none | at least 1; needs `@target` or `@orbit` | O U |
| `@hour_angle` | `<from> <to>` | none | hours −12..12, `from` above `to` wraps; needs `@target` or `@orbit` | O U |
| `@moon_separation` | `<degrees> [width <days>]` | none | 0..180; width 0.5..30; needs `@target` or `@orbit` | O U |
| `@moon_illumination` | `<percent>` | none | 0..100 | O U |
| `@twilight` | `civil`, `nautical`, `astronomical`, `none` or degrees | `astronomical` with `@target` or `@orbit`, else `none` | the Sun below −6°, −12°, −18° or the altitude given (−90..90) | O U |
| `@window` | `<start> <end>` | open | absolute times or `-`; or `HH:MM HH:MM` daily in UTC | O U |
| `@interrupt` | `after_current`, `abort_current` | `after_current` | what an urgent task does to the running execution | U |
| `@defaults` | `yes`, `no` | `yes` | `no` runs the task without the [task defaults](#task-defaults) | O U |
| `@trigger` | trigger names | none | `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE`, `SAFE`, and `DEFAULTS` for the [task defaults](#task-defaults) | H |

**Errors.** An unknown key, a repeated key, a key that is not allowed for the kind, a key that needs a position without one, `@orbit` together with `@target` or `@motion`, a malformed or out-of-range value (an absolute window whose end is not after its start, a nightly window with equal ends, ends of different forms), an empty body, or a text over 16 KiB as counted under **Limits**. Only the first error is reported, as `line <n>: @<key>: <problem>`; an error of an edit starts with `task <uuid>: `.

### The published task

The item of a task in `AGENT_PLANNER_TASKS` lists, in this order: `@task`, `@name`, `@kind`, `@enabled`; the other keys that differ from their default (`@executions` always, `@duration` when set); the read-only lines; the `@execution` lines; the `@position` lines; an empty line; the body. Keys are written in lowercase, RA as `HH:MM:SS.s`, Dec as `±DD:MM:SS`, durations as `HH:MM:SS`.

| Read-only line | Content |
| --- | --- |
| `@created <time>` | when the task was added |
| `@state <STATE> succeeded <S>/<N> planned <P> outstanding <O>` | derived state and counts; a hook shows `@state <STATE>` only |
| `@effective_duration <HH:MM:SS> <source>` | the duration planning uses; source `set`, `measured`, `estimated` or `default` |
| `@reason <text>` | why outstanding executions are not planned, or `-` |
| `@last_event <time> <text>` | the latest event that concerns no record, such as `retry budget exhausted`; `-` when there is none |

### Execution lines

```text
// @execution <uuid> <time> <STATE> <start> <end> <latest> <flags> <description>
```

| Field | Meaning |
| --- | --- |
| `uuid` | the execution's UUID |
| `time` | the planned start for `PLANNED`, the start for `RUNNING`, the end for `SUCCEEDED` and `FAILED`, the time of the last return for `UNPLANNED` |
| `STATE` | `PLANNED`, `RUNNING`, `SUCCEEDED`, `FAILED` or `UNPLANNED` |
| `start` | planned or actual start, `-` when it never ran |
| `end` | planned or actual end; the run length is `end − start` |
| `latest` | the latest admissible start of a `PLANNED` execution, `-` otherwise |
| `flags` | `flip` when a meridian flip is expected, otherwise `-` |
| `description` | as below |

| State | Description |
| --- | --- |
| `PLANNED` | empty, or the reason of its last return |
| `RUNNING` | empty, or `paused` |
| `SUCCEEDED` | empty; for a hook, its triggers |
| `FAILED` | `<disposition>: <reason>`, disposition `final`, `retried`, `retry pending`, `window expired` or `cancelled`; for a hook `<triggers>: <reason>` |
| `UNPLANNED` | the reason and the number of returns, for example `missed window, latest start 21:30 (1 return)`, `interrupted by urgent task <uuid> (2 returns)`, `interrupted: unsafe (1 return)`, `dispatch refused: Another sequence is running (1 return)`; `not required` after `@executions` was lowered |

Failure reasons include the message of the failed sequence step, `aborted by user`, `aborted externally`, `Script error: ...`, `Sequence failed`, `Sequence start not confirmed`, `Scripting Agent lost`, `did not stop in time`, `interrupted by planner restart, outcome unknown` and `window ended`.

```text
// @position <uuid> <ra> <dec>
```

One line follows for every execution with a position: J2000, RA to 0.1 s and Dec to 1″, predicted for the planned start while the execution is `PLANNED`, and the position its script got once it has started. An execution that returns to `UNPLANNED` loses its line. See [Moving targets](#moving-targets).

**The plan** is the set of `PLANNED` lines of all tasks, ordered by their start. A client that shows a plan or a timeline builds it from the task items.

### Reasons a task is not planned

`@reason` names the first check that keeps an outstanding execution out of the plan:

- `window not open yet`, `window ends before the run can finish`, `outside of the nightly window`;
- `sun above <limit>`, `target below the horizon`, `target below the altitude limit`, `target above the altitude limit`, `airmass too high`;
- `hour angle out of range`, `too close to the moon`, `moon too bright`;
- the same with ` before the end of the run` when the check holds at the start but fails later in the run;
- `no time left before <horizon end>`;
- `would be interrupted by urgent task <uuid> at HH:MM UTC`: the execution would fit without the predictable urgent run;
- `unreachable: ...` (the target culminates below the minimum altitude, its lower culmination is above the maximum altitude, or the band is empty), `script error: ...`, `disabled`, and `no trigger` for a hook.

### Features

`AGENT_PROCESS_FEATURES`, saved with the configuration:

| Item | On | Default |
| --- | --- | --- |
| `OPTIMIZE_ALTITUDE` | ALTITUDE strategy instead of COMPACT | off |
| `MISSING_SAFETY_IS_SAFE` | missing safety information counts as safe | off |
| `AUTO_RESCHEDULE` | plan automatically between executions and across nights | on |
| `NIGHT_CIVIL`, `NIGHT_NAUTICAL`, `NIGHT_ASTRONOMICAL` | the night is the Sun below −6°, −12° or −18°; exactly one is on | `NIGHT_NAUTICAL` |

A change of the strategy or the night makes the plan dirty. It never stops a running execution.

### Settings

`AGENT_PLANNER_SETTINGS`, saved with the configuration:

| Item | Unit | Default | Range | Meaning |
| --- | --- | --- | --- | --- |
| `MIN_ALTITUDE` | ° | 20 | 0..90 | minimum altitude of every target |
| `MAX_ALTITUDE` | ° | 90 | 0..90 | maximum altitude of every target; must stay above the minimum |
| `NIGHT_START_OFFSET` | min | 0 | −240..240 | shift of the night start, negative is earlier |
| `NIGHT_END_OFFSET` | min | 0 | −240..240 | shift of the night end, negative is earlier |
| `FLIP_PENALTY` | min | 10 | 0..120 | cost of one expected meridian flip under ALTITUDE |
| `FRAME_OVERHEAD` | s | 10 | 0..600 | added per frame to an estimate |
| `OPERATION_OVERHEAD` | s | 5 | 0..3600 | added per unpark, dome unpark or guiding start to an estimate; the slow steps have their own durations, see below |
| `SAFE_DELAY` | min | 10 | 0..1440 | safe time before the unsafe hold ends |
| `IDLE_DELAY` | min | 30 | 0..1440 | time without a start before `IDLE` runs |
| `SLIP_TOLERANCE` | min | 5 | 0..120 | a later start, or a run end farther off its planned end, makes the plan dirty; a run end within it moves the following executions |
| `CHECK_INTERVAL` | s | 30 | 1..3600 | periodic check while waiting |
| `START_TIMEOUT` | s | 30 | 5..600 | time for the Scripting Agent to confirm a start or the ownership |
| `STOP_TIMEOUT` | s | 60 | 1..3600 | time for an aborted sequence and the agents to stop, and for the mount to clear its track rate offset |

`AGENT_PLANNER_OPERATION_DURATIONS`, saved with the configuration, holds the approximate average duration in seconds of each slow step for the estimate, 0..3600. The planner does not learn them from the runs; set them to what your equipment takes. A change applies at once to every estimated duration.

| Item | Default (s) | Step of `Sequencer.js` |
| --- | --- | --- |
| `FOCUS` | 180 | `focus()`, `focus_ignore_failure()` |
| `PRECISE_GOTO` | 150 | `precise_goto()` |
| `SLEW` | 120 | `slew()` |
| `SYNC_CENTER` | 30 | `sync_center()` |
| `PARK` | 120 | `park()` of the mount |
| `HOME` | 120 | `home()` of the mount |
| `DOME_SLEW` | 180 | `dome_slew()` |
| `DOME_PARK` | 180 | `dome_park()` |
| `DOME_OPEN` | 60 | `dome_open()` |
| `DOME_CLOSE` | 60 | `dome_close()` |
| `CALIBRATE_GUIDING` | 180 | `calibrate_guiding()` |
| `COOLER` | 300 | `enable_cooler()` |
| `FILTER_CHANGE` | 5 | `select_filter()` |
| `ROTATOR_GOTO` | 60 | `set_rotator_angle()` |

`AGENT_START_PROCESS.RESET` returns all features, settings and operation durations to the defaults above, saves them and makes the plan dirty; the tasks and their records are kept. It is refused with `A process is already running` while `RESCHEDULE_PLAN` or `EXECUTE_PLAN` runs.

### Planner state

`AGENT_PLANNER_STATUS` (read-only):

| Item | Content |
| --- | --- |
| `PHASE` | `IDLE`, `PLANNING`, `ESTIMATING`, `STARTING`, `WAITING`, `STANDBY`, `RUNNING`, `HOOK`, `PAUSED`, `UNSAFE_HOLD`, `STOPPING` (a `STOP` lets the running work finish), `STOPPING_SEQUENCE` (waiting for an aborted sequence and the agents to stop) |
| `REASON` | why nothing runs now, see below |
| `PLAN` | `VALID`; `DIRTY` after a change since the last planning run; `STALE` when a planned execution's latest start has passed while no process runs; `FAILED: <reason>` after a failed planning run |
| `PLANNED_AT` | time of the last successful planning run |
| `NIGHT` | `<start> <end>` of the night of that run |
| `LAST_UNSAFE` | when an unsafe report last began or ended, empty before the first |

`REASON` texts: `no tasks`, `estimating duration`, `another sequence is running`, `<execution uuid> starts at HH:MM UTC, as planned`, `<task uuid> would be interrupted by urgent task <uuid> at HH:MM UTC`, `nothing can run before <horizon end>`, `paused`, `stopping the running sequence`, `unsafe conditions`, `no safety information, treated as unsafe`, `unsafe hold ends in <n> min`, and the notice that automatic saving is suspended.

The running execution is the `RUNNING` record of the running task, and the next one is the earliest `PLANNED` record; both are in `AGENT_PLANNER_TASKS`.

### Task progress

`AGENT_PLANNER_TASK_PROGRESS` (read-only number) says how far the running execution, urgent execution or hook has come. Its one item, `PROGRESS`, is the time since the record started, without the time the planner was paused, as a whole percentage of the duration the record was dispatched with, its `@effective_duration` at that moment. It is Busy while a record runs, also while it is paused, and Ok with 0 when nothing runs. It is updated only when the percentage or the state changes.

The progress is only as good as that duration: it compares the time since the start with it and does not follow the steps of the sequence. With `@duration` or a measured duration it is close, with an estimate it is as good as the estimate, and with the default of 60 min it is only a rough guide. A run that takes longer than expected stays at 99 % until it ends.

```text
indigo_prop_tool get "Planner Agent.AGENT_PLANNER_TASK_PROGRESS.PROGRESS"
```

### Messages

| Message | Meaning |
| --- | --- |
| `Task <uuid> added` | the task was accepted |
| `Urgent task queued, but EXECUTE_PLAN is not running` | the urgent task waits for the plan execution |
| `Planned <p> of <q> outstanding executions until <time>` | a planning run ended |
| `No site: relate a Mount Agent with a valid site` | planning has no site |
| `Planning aborted` | `ABORT` ended a planning run |
| `Plan execution started` | `EXECUTE_PLAN` started |
| `The sequencer is taken, the plan is executed` | the ownership of the sequencer was confirmed |
| `The sequencer is owned by <owner>` | another client owns the sequencer |
| `The Scripting Agent <name> has no embedded Sequencer library; update INDIGO on its host` | the Scripting Agent is too old |
| `Agents must be on the host of the Scripting Agent` | the related agents are on different servers |
| `No Scripting Agent is related` | `EXECUTE_PLAN` needs one |
| `Execution <uuid> of task <uuid> succeeded`, `... failed: <reason>`, `... missed its window` | an execution ended or was missed |
| `Execution <uuid> of task <uuid> was cancelled by the user` | `ABORT_TASK` cancelled the execution |
| `The execution is cancelled, the plan execution continues` | the agents are idle after an `ABORT_TASK` |
| `No execution is running`, `ABORT_TASK does not abort a hook` | `ABORT_TASK` was refused |
| `Execution <uuid> was aborted by another client, the planner is paused` | someone aborted the planner's sequence |
| `No task can run tonight, the night start hook is skipped` | a night without planned work |
| `No night starts within 24 h, the night hooks do not run` | polar summer |
| `The Sun does not rise above the night limit, the night does not end` | polar winter |
| `<TRIGGER> hook <uuid> is disabled` | a disabled hook was skipped |
| `The <triggers> hook <uuid> failed` | a hook failed |
| `The task defaults <uuid> are invalid: <reason>` | the check of the task defaults, or that of a run, failed; also the answer to a refused `EXECUTE_PLAN` |
| `The task defaults <uuid> are not validated: <reason>` | the check could not be made, for example no answer within 10 s; the next run checks them itself |
| `Execution <uuid> of task <uuid> runs without the task defaults, they are invalid: <reason>` | the defaults became invalid, or were found invalid, while the plan is executed |
| `Task <uuid>: Defaults: the Sequencer library of the Scripting Agent does not support them, the task runs without them` | the Scripting Agent is too old for task defaults |
| `Task <uuid>: its orbital elements are for <date>, <n> days from now; the computed positions may be off, update the elements` | the epoch of `@orbit` is more than 120 days away; the task still runs |
| `Unsafe conditions, the unsafe hold starts` | the hold started |
| `The conditions are safe, the unsafe hold ends` | the hold ended |
| `Unsafe conditions, the start waits for safe conditions` | `EXECUTE_PLAN` waits for safety |
| `A sequence started by hand was aborted by unsafe conditions` | unsafe conditions aborted a foreign sequence |
| `Sequencer ownership lost` | another client took or released the sequencer |
| `The running sequence did not stop in time` | an abort did not finish within `STOP_TIMEOUT` |
| `The track rate offset of <mount> was not cleared within STOP_TIMEOUT` | the mount refused or did not finish the clearing |
| `The track rate offset of the mount was not cleared` | the process ended because the next target would drift |
| `The hook starts although the track rate offset of <mount> is not cleared` | an `UNSAFE`, `NIGHT_END` or `SHUTDOWN` hook did not wait longer |
| `Plan execution stopped` | the end after `STOP` |
| `Plan execution aborted` | the end after `ABORT` |
| `The plan ended at <time>; with AUTO_RESCHEDULE off only RESCHEDULE_PLAN assigns new times` | the end of the horizon without `AUTO_RESCHEDULE` |
| `The SHUTDOWN hooks are not run: another sequence is running` | a sequence started by hand blocks `SHUTDOWN` |
| `Stored task <uuid> was not restored: <error>` | a task of the configuration file was refused; its text is kept and saved again, except a text that was cut at the limit of a configuration entry |
| `Task <uuid> is not saved: its stored form of <n> bytes exceeds the configuration limit of 523264 bytes, it will be missing after a restart` | the task with its records is too large for one configuration entry |
| `All tasks finished` | the automatic stop |
| `Reset to defaults` | `RESET` returned the features and settings to their defaults |
| `A process is already running` | a start or `RESET` while `RESCHEDULE_PLAN` or `EXECUTE_PLAN` runs |
| `Task <uuid>: ... the default of 60 min is used; set @duration in its header` | no usable estimate |
| `Task <uuid>: script error: <message>; the task is not planned until an edit` | the body throws or starts no sequence |

### Troubleshooting

| Symptom | Check |
| --- | --- |
| `RESCHEDULE_PLAN` ends with `No site` | a Mount Agent is related and its `GEOGRAPHIC_COORDINATES` are not 0° N, 0° E |
| `EXECUTE_PLAN` is refused at once | the message: no Scripting Agent related, agents on different hosts, an old Scripting Agent, or another owner of the sequencer |
| `EXECUTE_PLAN` stays in `STARTING` | someone runs a sequence by hand (`REASON` `another sequence is running`), or the conditions are unsafe |
| a task stays `UNPLANNED` | its `@reason` |
| a task is planned later than expected | its constraints for the whole run, `@twilight` (astronomical by default with a target), the priority of other tasks |
| the duration is 60 min | `@effective_duration ... default`: set `@duration` |
| a comet is not in the frame | with `@motion`, `@target` must be the position at the start of this run; with `@orbit`, the epoch of the elements |
| a comet drifts during a run | the body calls `set_object_motion()`; shorter executions with `@orbit`, see [Moving targets](#moving-targets) |
| the planner paused itself | another client aborted its sequence; turn `PAUSE_WAIT` off |
| nothing runs and `PHASE` is `UNSAFE_HOLD` | the Auxiliary Agent's `AGENT_AUX_SAFETY`; missing information counts as unsafe unless `MISSING_SAFETY_IS_SAFE` is on |
| changes are not saved after a restart | a message that automatic saving is suspended: check the configuration file, then `CONFIG.SAVE` |
| the edit of a task does not work with `indigo_prop_tool` | see the note in [How to talk to the planner](#how-to-talk-to-the-planner) |

### Property reference

| Property | Items | Use |
| --- | --- | --- |
| `FILTER_RELATED_AGENT_LIST` | agent names | relate agents, one per role |
| `AGENT_START_PROCESS` | `RESCHEDULE_PLAN`, `EXECUTE_PLAN`, `RESET` | plan, plan and execute, or reset the features and settings |
| `AGENT_PAUSE_PROCESS` | `PAUSE_WAIT` | pause the plan execution |
| `AGENT_ABORT_PROCESS` | `ABORT`, `STOP`, `ABORT_TASK` | abort at once, stop gracefully, or abort only the running execution |
| `AGENT_PROCESS_FEATURES` | see [Features](#features) | strategy, safety, automatic planning, night |
| `AGENT_PLANNER_ADD_TASK` | `TASK` | add a task |
| `AGENT_PLANNER_TASKS` | one item per task UUID | the tasks; write to edit or delete |
| `AGENT_PLANNER_STATUS` | see [Planner state](#planner-state) | state of the planner |
| `AGENT_PLANNER_TASK_PROGRESS` | `PROGRESS` | progress of the running execution or hook, see [Task progress](#task-progress) |
| `AGENT_PLANNER_SETTINGS` | see [Settings](#settings) | numbers |
| `AGENT_PLANNER_OPERATION_DURATIONS` | see [Settings](#settings) | average durations of the slow steps |

The complete description is in [PROPERTIES.md](PROPERTIES.md#planner-agent).
