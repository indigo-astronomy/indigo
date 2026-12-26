# INDIGO Agents
Revision: 22.12.2023 (early draft)

Authors: **Rumen G. Bogdanovski** & **Peter Polakovic**

e-mail: *rumenastro@gmail.com*

## What are Agents?

Even if INDIGO has always been well prepared for a distributed computing, for many situations the traditional
client/server approach is not the best one. Sometimes part of the client logic is needed on the server.
A good example of this is the implementation of webGUI in INDIGO server. The thin client running in a browser needs much smarter backend than INDIGO server itself, it needs a server side application logic. For this code, acting on the server side and controlling the devices on behalf of the client, we use term INDIGO **agent**.

One can think of **agents** as higher level drivers that operate in the layer between the device drivers and the client or between different device drivers. Agents are independent on the connection to the client. The client can configure it, disconnect and the **agent** will keep running, doing its job. The client can connect later to monitor the status or to get the results. The communication between the driver and the **agent** is also not limited by network bandwidth as far as they may both live in the same INDIGO server and can communicate to each other over the software bus at high speed. However agents can communicate with drivers running on different servers and agents can operate on the client itself. They are quite flexible depending on the use case.

Agent code contains the most of the application logic for the typical operations supported by the applications. This makes the implementation of the client pretty straightforward. The client only needs to implement native GUI for a given operating system. It is faster, easier and possible bugs can be fixed in one place - the agent.

## Basic INDIGO Agents

- **Imager Agent** controls main imaging cameras, filter wheels and focusers. It can capture a given number of images in a single batch or in a more complicated sequence, focus automatically, generate stretched JPEG previews or upload captured images to the client. The agent name is "*indigo_agent_imager*".

- **Mount Agent** controls mounts, domes, GPS units and joysticks. It provides a common source of information about observatory position and source of the local time, creates links between the joysticks and the mounts and also acts as a gateway between INDIGO protocol and LX200 protocol for 3rd party applications like SkySafari. The agent name is "*indigo_agent_mount*".

- **Guider Agent** controls guiding cameras and guiding devices. It can calibrate and guide with a different drift detection algorithms, it generates stats and data for different kinds of graphs. In future it will also control active optic devices. The agent name is "*indigo_agent_guider*". The agent's [README.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/agent_guider/README.md) contains useful information how to setup your guiding.

- **Auxiliary Agent** controls auxiliary devices like power boxes, flat boxes, weather stations, sky quality meters, etc. The agent name is "*indigo_agent_auxiliary*".

- **Scheduler Agent** selects and runs imaging tasks by sky constraints and priority, and lets urgent tasks interrupt the running one. The agent name is "*indigo_agent_scheduler*". The design is described in [SCHEDULER.md](../indigo_drivers/agent_scheduler/doc/SCHEDULER.md).

- **Planner Agent** plans tasks written as `Sequencer.js` programs into timed executions over one or more nights and executes that plan through the **Scripting Agent**, with urgent tasks, hooks for the observatory routine and a hold for unsafe weather. The agent name is "*indigo_agent_planner*". Its use is described in [Planner Agent](#planner-agent) below.

- **Scripting Agent** manages and executes INDIGO scripts. The agent name is "*indigo_agent_scripting*". More on INDIGO scripting can be found in the agent's [README.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/agent_scripting/README.md) and in [Basics of INDIGO Scripting](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/SCRIPTING_BASICS.md)

- **Platesolver Agent** solves images inside INDIGO using native quad indexes. Its module is `indigo_agent_platesolver`; see the [native INDIGO solver reference](../indigo_drivers/agent_platesolver/doc/PLATESOLVER.md).

- **Astrometry Agent** solves images using Astrometry.net, manages indexes and syncs the current position to the mount. It is also responsible for the mount polar alignment. The agent name is "*indigo_agent_astrometry*"

- **Configuration Agent** is responsible for managing the system configuration. The agent's [README.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/agent_config/README.md) contains useful information. The agent name is "*indigo_agent_config*".


**Agents** can also talk to each other. E.g. **Imager Agent** can initiate dithering in **Guider Agent** or to sync coordinates in **Mount Agent** to the center of a plate solved image. **Mount Agent** can set FITS metadata in **Imager Agent** or to stop guiding upon slew or parking request. Such agents we refer as related agents.

## Device Names in Agents

 Client applications, which are just a GUI of the agent, show the device names as seen by the agent. So if e.g. AstroTelescope is connected to its embedded **Imager Agent** it shows "*Mount SynScan*" connected directly to your Mac as "*Mount SynScan*", while the same mount connected to INDIGO Sky will be named "*Mount SynScan @ indigosky*". On the other hand, if AstroTelescope is connected to the **Imager Agent** running server side on INDIGO Sky, will not show mount connected to your Mac (because INDIGO Sky is not configured to connect remote devices) and the mount connected to Raspberry Pi will be called just "*Mount SynScan*". Always keep in mind, that names shown by GUI are relative to the selected agent.

The same is true for related agents. **Imager Agent** running in INDIGO Sky as seen from **Mount Agent** running in the same Raspberry Pi is named "*Imager Agent*", while as seen from the **Mount Agent** embedded into AstroTelescope is named "*Imager Agent @ indigosky*". This is what you will see in any control panel or a similar tool.

## Planner Agent

The **Planner Agent** ("*Planner Agent*", module "*indigo_agent_planner*") keeps a list of tasks. Each task is a `Sequencer.js` program with a header that says how often, when and under which sky conditions it may run. `RESCHEDULE_PLAN` turns the outstanding work into a plan of timed executions, and `EXECUTE_PLAN` runs that plan through the Scripting Agent, night after night, until every task is done. Every execution has its own UUID and record, so the history of a task stays visible in the task itself. The properties are listed in [PROPERTIES.md](PROPERTIES.md#planner-agent); the `Sequencer.js` steps a task can use are described in [Sequencer.md](../indigo_drivers/agent_scripting/library/Sequencer.md#step-reference).

A typical server command line is `indigo_server indigo_agent_scripting indigo_agent_mount indigo_agent_imager indigo_agent_guider indigo_agent_astrometry indigo_agent_auxiliary indigo_agent_planner ...` with the device drivers. The web page `planner.html` of `indigo_server` controls the agent and edits its tasks; see the [user guide](INDIGO_PLANNER_GUIDE.md#the-web-page).

### Related agents

The planner works with other agents selected in its `FILTER_RELATED_AGENT_LIST`. At most one agent can be related for each role; a second one is refused with `Only one <role> agent can be related`, and the list can't be changed while a process runs. The selection is not saved, as for every filter agent.

| Role | Agent | Used for |
| --- | --- | --- |
| Scripting | `Scripting Agent` | required by `EXECUTE_PLAN` and by duration estimates; it runs every task body |
| Mount | `Mount Agent` | the site (`GEOGRAPHIC_COORDINATES`, 0° N 0° E counts as unset), required by `RESCHEDULE_PLAN` and `EXECUTE_PLAN`; also the mount of the sequencer |
| Auxiliary | `Auxiliary Agent` | safety, from `AGENT_AUX_SAFETY`; optional |
| Imager | `Imager Agent` | the imager of the sequencer; stopping an interrupted execution |
| Guider | `Guider Agent` | the guider of the sequencer; it is aborted when an execution is interrupted |
| Solver | `Astrometry Agent`, `ASTAP Agent` or `Platesolver Agent` | the solver of the sequencer; without one the sequencer chooses it automatically |

A remote agent (`<name> @ <host>`) can be related as well. The related Imager, Guider, Solver and Mount agents must be on the same host as the related Scripting Agent, otherwise `EXECUTE_PLAN` is refused with `Agents must be on the host of the Scripting Agent`. The Auxiliary Agent may be on any host. An unrelated Imager, Guider or Mount role uses the agent of the default name (`Imager Agent`, `Guider Agent`, `Mount Agent`) on the host of the Scripting Agent. The Scripting Agent must be built with the embedded `Sequencer.js` (`indigo_sequencer_source`, see [Sequencer.md](../indigo_drivers/agent_scripting/library/Sequencer.md#use)); an older one ends `EXECUTE_PLAN` with `The Scripting Agent <name> has no embedded Sequencer library; update INDIGO on its host`.

### Task format

A task is one text: a header of `// @key value` lines (empty `//` lines are allowed), one empty line, and the body. Keys are case-insensitive and are written in lowercase. Only `@execution` may repeat. The header and the body together may have at most 16 KiB, not counting the lines the agent writes, the body must not be empty, and at most 128 tasks are stored. A task is one of three kinds: an ordinary task (planned), an urgent task (run out of plan order, never planned) or a hook (run at a trigger event). The kinds that accept a key are O, U and H:

| Key | Syntax | Default | Meaning | Kinds |
| --- | --- | --- | --- | --- |
| `@task` | UUID | a new UUID at ADD | the identity of the task; it names its item in `AGENT_PLANNER_TASKS` | O U H |
| `@name` | text | empty | display label only, at most 127 bytes of UTF-8 without control characters; the item label | O U H |
| `@kind` | `ordinary`, `urgent` or `hook` | `ordinary` | cannot change after ADD | O U H |
| `@enabled` | `yes` or `no` | `yes` | a disabled task is not planned or run | O U H |
| `@priority` | integer −1000..1000 | `0` | higher first: the executions of a higher priority are planned before any of a lower one; the hooks of one event run in this order | O U H |
| `@executions` | `<N> [every <minutes>]` | `1` | N 1..1000 successful executions are required; `every` is the minimum time between the starts of two executions | O U |
| `@retry` | `<count> [after <minutes>]` | `0` | count 0..100 failures of the task that are retried; `after` delays the next execution after a retried failure | O U |
| `@duration` | `<minutes>` or `HH:MM[:SS]` | measured, estimated or 60 min | above 0 and at most 24 h; overrides the other sources; for a hook it is the time reserved for it (see [Hooks](#hooks)) | O U H |
| `@target` | `<ra> <dec>` | none | J2000; RA in hours 0..24, Dec in degrees, sexagesimal (`05:35:17.3 -05:23:28`) or decimal | O U |
| `@motion` | `<ra_rate> <dec_rate> <unit>` | none | constant rates of a moving target whose `@target` is the position at the start of the run; RA rate multiplied by cos(Dec), unit `arcsec/s`, `arcsec/min` or `arcsec/h`, at most 3600 arcsec/s; needs `@target` | O U |
| `@orbit` | one line of `MPCORB.DAT` or `CometEls.txt`, `q <AU> e <ecc> i <deg> node <deg> peri <deg> T <date> [epoch <date>]` or `a <AU> e <ecc> i <deg> node <deg> peri <deg> M <deg> epoch <date>` | none | orbital elements of a comet or an asteroid (J2000 ecliptic, dates TT), at most 511 bytes, kept as written; not with `@target` or `@motion` | O U |
| `@altitude` | `<min> [<max>]` | none | degrees 0..90, combined with `MIN_ALTITUDE` and `MAX_ALTITUDE`; needs `@target` or `@orbit` | O U |
| `@airmass` | `<max>` | none | at least 1; needs `@target` or `@orbit` | O U |
| `@hour_angle` | `<from> <to>` | none | hours −12..12; `from` above `to` wraps across 12 h; needs `@target` or `@orbit` | O U |
| `@moon_separation` | `<degrees> [width <days>]` | none | minimum separation from the Moon in degrees 0..180, checked while the Moon is up; with `width` (0.5..30 days) the limit falls off with the days from full moon as `degrees / (1 + (days / width)²)`; needs `@target` or `@orbit` | O U |
| `@moon_illumination` | `<percent>` | none | maximum Moon illumination in percent 0..100, checked while the Moon is up | O U |
| `@twilight` | `civil`, `nautical`, `astronomical`, `none` or degrees −90..90 | `astronomical` with `@target` or `@orbit`, otherwise `none` | the Sun must be below −6°, −12°, −18° or the given altitude | O U |
| `@window` | `<start> <end>` | open | absolute `YYYY-MM-DDTHH:MM:SSZ` times, either one `-` for an open end, or `HH:MM HH:MM` for a window in UTC that repeats every day (an end before the start crosses midnight); both ends use the same form | O U |
| `@interrupt` | `after_current` or `abort_current` | `after_current` | what an urgent task does to the running execution | U |
| `@defaults` | `yes` or `no` | `yes` | `no` runs the task without the task defaults | O U |
| `@trigger` | trigger names | none | the events a hook serves: `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE`, `SAFE`, and `DEFAULTS` for the [task defaults](#task-defaults); written in this order | H |

Every constraint must hold for the whole run of an execution, not only at its start; a task with `@target` or `@orbit` also needs the target above the horizon and within the altitude band of the settings. A task whose target never reaches that band is not planned, and its `@reason` says why, for example `unreachable: culminates at 15.3°, below the minimum altitude 20°`.

An `@orbit` is planned with its position at every time of the night and gets a new position and new rates at every start. It is a two-body orbit, so the elements should have a recent epoch; the agent reports an epoch more than 120 days away. The rates of a run are constant, so a fast object drifts in a long run: use several short executions. With `@motion` the coordinates and rates are those of the header at every start, so `@target` must be updated for another night. Accuracy, drift and examples are in the [Planner User Guide](INDIGO_PLANNER_GUIDE.md#moving-targets). Every execution of a task with a position has a line `// @position <execution uuid> <ra> <dec>`: predicted for the planned start, or the position its script got.

The agent adds read-only lines to the published task, which it ignores when a client sends them back: `@created` (the time of ADD), `@state <STATE> succeeded <S>/<N> planned <P> outstanding <O>` (only `@state <STATE>` for a hook), `@effective_duration <HH:MM:SS> set|measured|estimated|default`, `@reason` (why outstanding executions are not planned, or `-`), `@last_event` and one line per execution record:

```text
// @execution <uuid> <timestamp> <STATE> <start> <end> <latest> <flags> <description>
```

An execution is `PLANNED` (with its planned start, end and latest admissible start; flag `flip` when a meridian flip is expected), `RUNNING`, `SUCCEEDED`, `FAILED` (`final`, `retried`, `retry pending` or `window expired`, then the reason) or `UNPLANNED` after a missed window, a refused dispatch or an interruption (the reason and the number of returns). Executions that are still owed and have not been planned yet have no line. The task state is `RUNNING` while an execution runs, `SUCCEEDED` when N executions succeeded, `FAILED` when all required executions ended and not all succeeded, `PLANNED` when one is planned, and `UNPLANNED` otherwise. A hook shows the state of its last run.

### Adding, editing, deleting and disabling tasks

- **Add:** write the text into `AGENT_PLANNER_ADD_TASK.TASK`. A text without `@task` gets a new UUID; a given one must not be in use. The kind comes only from `@kind` in the text. The task appears as a new item of `AGENT_PLANNER_TASKS`, and the message `Task <uuid> added` names it. An invalid text is refused with Alert and the first error, for example `line 2: @trigger: not allowed for an ordinary task`.
- **Edit:** write the changed text into the task's item of `AGENT_PLANNER_TASKS` (the item is named by the UUID). The editable keys and the body are replaced, and a key that is left out returns to its default. The records and the read-only lines are kept by the agent, so an older copy cannot remove history. `@task`, when present, must equal the item, and `@kind` cannot change. An edit other than of `@name` or `@motion` withdraws the task's planned executions, which the next planning run plans again; a running execution keeps the body it started with.
- **Delete:** write the item empty (or blanks only). A running task can't be deleted. One write may delete or edit several items; it is applied as a whole or not at all.
- **Enable or disable:** edit `@enabled`. Disabling withdraws the planned executions and does not stop a running one.
- **Run more:** raise `@executions`; the earlier records still count. For a clean start, delete the task and add its text again without `@task`.

### Planning

Planning runs by `AGENT_START_PROCESS.RESCHEDULE_PLAN`, and with the `AUTO_RESCHEDULE` feature also automatically between executions while the plan is executed. It plans the outstanding executions of the enabled ordinary tasks from now to the later of the next sunrise and the end of the coming night, and ends Ok with `Planned <p> of <q> outstanding executions until <horizon end>`. It needs the site, otherwise it ends Alert with `No site: relate a Mount Agent with a valid site`. `ABORT` ends it with `Planning aborted` and leaves every record as it was. The night is the Sun below the altitude of the selected night feature, shifted by `NIGHT_START_OFFSET` and `NIGHT_END_OFFSET`.

- **COMPACT** (default) places executions as early as they fit, priority level by priority level; among equal priorities the task whose feasible time ends soonest goes first, then the better altitude, then the task with fewer feasible start minutes, then the older one.
- **ALTITUDE** (feature `OPTIMIZE_ALTITUDE`) starts from the COMPACT plan and moves executions to raise the sum of altitude quality × hours, less a loss for every expected meridian flip (`FLIP_PENALTY`, plus the pause before the meridian under a negative flip offset). The flip settings are the Scripting Agent's `MERIDIAN_FLIP`, so the meridian flip is best enabled once, in a `STARTUP` hook. ALTITUDE never plans fewer executions than COMPACT, and a lower priority may then run before a higher one. When only time passed since the last plan, the planned times that are still feasible are kept.
- **Durations.** The duration used is `@duration`, otherwise the length of the last successful run of the same body, otherwise an estimate, otherwise 60 min. The estimate runs the body on the Scripting Agent with `Sequence.prototype.start()` replaced by `estimate()`: exposure + frames × `FRAME_OVERHEAD` + Σ count × duration of each slow step type of `AGENT_PLANNER_OPERATION_DURATIONS` + operations × `OPERATION_OVERHEAD` + waits. A change of `FRAME_OVERHEAD`, `OPERATION_OVERHEAD` or an operation duration applies to the known estimates immediately, without estimating the bodies again. A body with steps of unknown length, an estimate without answer within 10 s or a Scripting Agent without the embedded library give the default, with a message asking for `@duration`. A body that throws, or that never calls `start()`, is a script error: the task is not planned until it is edited. Hooks get no estimate; their time is their `@duration`.

### Executing the plan

`AGENT_START_PROCESS.EXECUTE_PLAN` takes the sequencer of the Scripting Agent for the planner and its agents (see [Agents of an owner](../indigo_drivers/agent_scripting/library/Sequencer.md#agents-of-an-owner)); it is refused while another client owns it, and a sequence that runs by hand postpones the start until it ends. It then waits for each planned start, checks that the execution can still finish within its constraints, and dispatches it. An execution whose latest admissible start passed returns to `UNPLANNED` as a missed window and is planned again. The outcome is read from the Scripting Agent's `SEQUENCE_STATE` and `SEQUENCE_FAILURE`. A failure is retried within the `@retry` budget. An abort by another client fails the execution as `aborted externally` and pauses the planner until the pause is turned off. The process continues over several nights while `AUTO_RESCHEDULE` is on (with it off it ends at the end of the planned horizon), keeps running without any task, ready for urgent tasks, and ends Ok with `All tasks finished` when every ordinary and urgent task has succeeded, failed or is disabled (the automatic stop). The sequencer is released at every end. After a server restart the process is not resumed; start it again. An execution that was running during the restart is followed until it ends when its sequence still runs, otherwise it fails with `interrupted by planner restart, outcome unknown`.

- `AGENT_PAUSE_PROCESS.PAUSE_WAIT` holds every dispatch and pauses a running sequence; turning it off resumes the same execution. The `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks still run while paused and are never paused.
- `AGENT_ABORT_PROCESS.ABORT` stops at once: a running execution fails as `retry pending: aborted by user` (the next planning run settles the retry), the sequence and the Guider Agent are aborted, the planner waits up to `STOP_TIMEOUT` for the agents to become idle, and the process ends Alert. No hook runs after `ABORT`.
- `AGENT_ABORT_PROCESS.STOP` (planner-specific item) ends gracefully: the running execution, urgent execution or hook finishes and is recorded, then the process ends Ok with `Plan execution stopped`. No hook runs after a `STOP`, not even `SHUTDOWN`: parking and closing after a `STOP` is the operator's responsibility. While nothing runs (waiting, standby, unsafe hold, paused, or a start that has not taken the sequencer yet) the process ends at once; an execution or hook already sent to the Scripting Agent counts as running: it finishes, or its dispatch is refused, and then the process ends. A `STOP` during the `SHUTDOWN` hooks of the automatic stop skips the remaining `SHUTDOWN` hooks and keeps the `All tasks finished` end. When the hook that was running fails with a failure that stops its event, the process ends Alert with that failure. A sequence paused through `PAUSE_WAIT` finishes once the pause is turned off, or `ABORT` ends it.
- `AGENT_ABORT_PROCESS.ABORT_TASK` (planner-specific item) cancels only the running ordinary or urgent execution and keeps `EXECUTE_PLAN` running: the sequence and the Guider Agent are aborted, the record ends as `cancelled: aborted by user`, counts towards `@executions` and is not retried, and the next execution follows. The task is not disabled and a pause stays on. It is refused with Alert when no execution runs and while a hook runs; a foreign sequence is left alone.

### Urgent tasks

An urgent task (`@kind urgent`) is a stored task like any other, but it is never planned. During `EXECUTE_PLAN`, and not while paused, in the unsafe hold or during the execution a `STOP` lets finish, the first eligible urgent task by `@priority` runs ahead of the plan: it must be enabled, have outstanding executions, have its retry delay and `@executions` spacing passed, have a known duration (`@duration`, a measured run, an estimate, or the 60 min default after an estimate with steps of unknown length or one that failed because of the environment; never after a script error), and its window and constraints must hold for the whole run. With `@interrupt after_current` the running execution or hook finishes first; with `abort_current` a running ordinary execution is aborted and returns to `UNPLANNED` with its UUID and no retry consumed, and a sequence started by hand is aborted too. An urgent task or a hook is never interrupted. An urgent task added while `EXECUTE_PLAN` does not run waits, with the message `Urgent task queued, but EXECUTE_PLAN is not running`.

### Task defaults

A hook with the trigger `DEFAULTS` holds a common equipment setup: its steps are put in front of the body of every ordinary and urgent execution, also of repeats and retries, unless the task has `@defaults no`. `DEFAULTS` is not an event, so the hook never runs on its own. Only quick settings that `Sequence.prototype.check_defaults()` of `Sequencer.js` accepts are allowed; the setup is checked when it is added or edited and when a Scripting Agent is related, and an invalid one shows `invalid defaults: <reason>` in `@reason` and refuses `EXECUTE_PLAN`. When it becomes invalid during the process, the runs go on without it and say so. Event hooks run without the defaults, and estimates leave them out. See [Task defaults](INDIGO_PLANNER_GUIDE.md#task-defaults).

### Hooks

A hook (`@kind hook`) runs at the events listed in its `@trigger` line, only during `EXECUTE_PLAN`; a hook without `@trigger` is inert (`@reason` `no trigger`), a disabled one is skipped with a message. All enabled hooks of an event run one after the other, by `@priority` (higher first), then oldest first; a hook that serves two events due one after the other, such as `STARTUP` and `NIGHT_START`, runs once for both. Each run is a new record that names its triggers; hooks have no retries and keep their last 16 records.

| Trigger | Runs | When it fails |
| --- | --- | --- |
| `STARTUP` | at the start, before any work | `SHUTDOWN` runs and the process ends Alert |
| `SHUTDOWN` | before the automatic stop (all tasks finished) and the end of the planned horizon; never at an end by `STOP` or `ABORT`, not after a stop timeout, and not while a sequence started by hand runs | the process ends Alert |
| `NIGHT_START` | once per night that has planned work, at its start (or right after `STARTUP` during such a night) | `SHUTDOWN` runs, the process ends Alert |
| `NIGHT_END` | at the end of a night in which `NIGHT_START` ran | reported |
| `IDLE` | once per idle period, when nothing has started for `IDLE_DELAY` and the next planned start is further away; not in standby | reported |
| `RESUME` | before an ordinary or urgent dispatch in standby; it starts its `@duration` ahead of the planned start | `SHUTDOWN` runs, the process ends Alert |
| `UNSAFE` | once per unsafe hold, after the work was stopped | `SHUTDOWN` runs, the process ends Alert |
| `SAFE` | when the unsafe hold ends during a night with work | `SHUTDOWN` runs, the process ends Alert |

Standby starts when `IDLE` or `NIGHT_END` hooks ran, and when an unsafe hold ends without a `SAFE` run (outside a night with work, or without an enabled `SAFE` hook); it ends when `NIGHT_START`, `RESUME` or `SAFE` hooks succeed or work starts. The `@duration` of the `NIGHT_START` and `NIGHT_END` hooks is kept free at the night boundaries by planning. Hooks never interrupt a running execution. A `STOP` lets the running hook finish and then runs no further hook: neither the remaining hooks of its event nor any pending event nor `SHUTDOWN`; when that hook fails with a failure that stops its event, the process ends Alert without `SHUTDOWN`. A `STOP` during the `SHUTDOWN` hooks of the automatic stop lets the running one finish and skips the others.

### Safety

With an Auxiliary Agent related, `AGENT_AUX_SAFETY.SAFE` is the safety source (missing information: no property, an Idle or Busy light, or the property in Alert; without the agent nothing is monitored). Missing information counts as unsafe unless the feature `MISSING_SAFETY_IS_SAFE` is on. During `EXECUTE_PLAN` every unsafe report starts or prolongs the unsafe hold at once: the running execution is aborted and returns to `UNPLANNED` with no retry consumed, a running hook other than `SHUTDOWN`, `NIGHT_END` and `UNSAFE` is aborted, a sequence started by hand at that moment is aborted, and the `UNSAFE` hooks run. In the hold only `UNSAFE`, `NIGHT_END` and `SHUTDOWN` hooks start; `STOP`, `ABORT` and the pause work as usual. The hold ends after the conditions have been safe for `SAFE_DELAY` without interruption; then `SAFE` runs during a night with work (or `STARTUP` when it has not run yet); otherwise the planner continues in standby, so `RESUME` runs before the next work. A start while unsafe waits for safe conditions. After a server restart the attach counts as an unsafe report while safety is monitored, so work starts only after `SAFE_DELAY`.

### Features and settings

`AGENT_PROCESS_FEATURES` (saved with the configuration):

| Item | On | Default |
| --- | --- | --- |
| `OPTIMIZE_ALTITUDE` | the ALTITUDE strategy instead of COMPACT | off |
| `MISSING_SAFETY_IS_SAFE` | missing safety information counts as safe | off |
| `AUTO_RESCHEDULE` | automatic planning between executions and across nights | on |
| `NIGHT_CIVIL`, `NIGHT_NAUTICAL`, `NIGHT_ASTRONOMICAL` | the night is the Sun below −6°, −12° or −18°; exactly one is on | `NIGHT_NAUTICAL` |

`AGENT_PLANNER_SETTINGS` (saved with the configuration):

| Item | Unit | Default | Range | Meaning |
| --- | --- | --- | --- | --- |
| `MIN_ALTITUDE`, `MAX_ALTITUDE` | ° | 20, 90 | 0..90 | altitude band of every task with `@target` or `@orbit`; the minimum must stay below the maximum |
| `NIGHT_START_OFFSET`, `NIGHT_END_OFFSET` | min | 0 | −240..240 | shift of the night ends, negative is earlier |
| `FLIP_PENALTY` | min | 10 | 0..120 | cost of one expected meridian flip, used by ALTITUDE |
| `FRAME_OVERHEAD` | s | 10 | 0..600 | added per frame to an estimate |
| `OPERATION_OVERHEAD` | s | 5 | 0..3600 | added per unpark, dome unpark or guiding start to an estimate |
| `SAFE_DELAY` | min | 10 | 0..1440 | safe time before an unsafe hold ends |
| `IDLE_DELAY` | min | 30 | 0..1440 | time without a start before `IDLE` runs |
| `SLIP_TOLERANCE` | min | 5 | 0..120 | a start later than this after its planned start makes the plan dirty |
| `CHECK_INTERVAL` | s | 30 | 1..3600 | periodic check while waiting |
| `START_TIMEOUT` | s | 30 | 5..600 | time for the Scripting Agent to confirm a start or the sequencer ownership |
| `STOP_TIMEOUT` | s | 60 | 1..3600 | time for an aborted sequence and the agents to stop |

`AGENT_PLANNER_OPERATION_DURATIONS` (saved with the configuration) holds the approximate average duration of each slow step for an estimate, 0..3600 s, user-set and not learnt from runs:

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

`AGENT_PLANNER_STATUS` shows the phase (`PHASE`), why nothing runs (`REASON`), the state of the plan (`PLAN`), the time of the last planning run (`PLANNED_AT`), the planner night (`NIGHT`) and the time of the last unsafe report (`LAST_UNSAFE`). The features, the settings and every task with its records are saved in the planner's standard configuration file after every change and restored when the agent starts; the selected profile chooses the file.

### What a task body sees

The planner runs a body on the Scripting Agent after it loaded the embedded `Sequencer.js` into the idle sequencer, so the body only builds a `Sequence` and calls `start()`. The body is also run to estimate its duration, with `start()` replaced, so it must not change properties, set timers or send messages before `start()`. The global object `planner_task` describes the execution:

| Field | Value |
| --- | --- |
| `planner_task.task` | the task UUID |
| `planner_task.execution` | the execution UUID; empty for an estimate |
| `planner_task.name` | `@name`, or the task UUID when it is empty |
| `planner_task.run` | the ordinal of the execution among the task's records, from 1; for an estimate the number of records plus 1 |
| `planner_task.estimate` | `true` when the body runs for an estimate |
| `planner_task.ra`, `planner_task.dec` | the J2000 coordinates (hours, degrees): `@target`, or the position of the `@orbit` at the start; only with one of them |
| `planner_task.ra_rate`, `planner_task.dec_rate`, `planner_task.rate_unit` | the rates for `set_object_motion()` and their unit (`s`, `min` or `h`): of `@motion`, or of the `@orbit` at the start in `h`; only with one of them |

The planner sets nothing on the Imager Agent: no object name, FITS keyword or folder, and it restores nothing after a run. A body labels its data with its own steps (`set_object_name()`, `set_fits_header()`, `remove_fits_header()`, `set_subdirectory()`), and must set up every other state it relies on (filter, binning, cooling) as well, because the previous execution may have changed it. The storage root (`set_directory()`) or the meridian flip is best set once, in a `STARTUP` hook; a `set_directory()` step that changes the root while the planner controls the sequencer sends a warning, because the images under the previous root are no longer listed for download. FITS string values carry their own quotes.

### Example

An ordinary task: three executions at least an hour apart, retried once after a failure, with the target at least 30° high and away from the Moon by 40° at full Moon, less on other days (`width 7`):

```js
// @name M42 LRGB
// @priority 10
// @executions 3 every 60
// @retry 1 after 30
// @target 05:35:17.3 -05:23:28
// @altitude 30
// @moon_separation 40 width 7
// @window 2026-12-01T18:00:00Z 2026-12-08T06:00:00Z

var sequence = new Sequence(planner_task.name);
sequence.set_object_name("M42");
sequence.set_subdirectory("M42/" + planner_task.execution);
sequence.set_fits_header("PLTASK", "'" + planner_task.task + "'");
sequence.set_fits_header("PLEXEC", "'" + planner_task.execution + "'");
sequence.precise_goto(5, planner_task.ra, planner_task.dec);
sequence.start_guiding(1.5);
sequence.select_filter("L");
sequence.capture_batch(20, 120);
sequence.select_filter("R");
sequence.capture_batch(10, 300);
sequence.stop_guiding();
sequence.remove_fits_header("PLEXEC");
sequence.start();
```

A hook that prepares the observatory at the start, at night start and before work after an idle period:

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

Add both through `AGENT_PLANNER_ADD_TASK`, a matching hook with `@trigger SHUTDOWN NIGHT_END IDLE UNSAFE` that parks and closes, relate the Scripting, Mount and Auxiliary agents, and start `EXECUTE_PLAN`. The published M42 task then carries `@task`, `@kind ordinary`, `@enabled yes`, `@created`, `@state UNPLANNED succeeded 0/3 planned 0 outstanding 3` and its other read-only lines until the first planning run gives it `@execution` lines.

## Notes About Agents

- Agents are loaded and unloaded as regular drivers. Please see [INDIGO_SERVER_AND_DRIVERS_GUIDE.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/INDIGO_SERVER_AND_DRIVERS_GUIDE.md) and [PROPERTY_MANIPULATION.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/PROPERTY_MANIPULATION.md)

- Agents can be statically linked in the client, just like the drivers.
