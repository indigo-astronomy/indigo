# INDIGO Scheduler Agent - User Guide

Revision: 02.01.2027 (draft)

Author: **Rumen G. Bogdanovski**

e-mail: *rumenastro@gmail.com*

**Contents**

- [Quick start](#quick-start)
  - [Introduction](#introduction)
  - [Features](#features)
  - [What you need](#what-you-need)
  - [Loading the agents](#loading-the-agents)
  - [How to talk to the scheduler](#how-to-talk-to-the-scheduler)
  - [The web page](#the-web-page)
  - [A first task in five minutes](#a-first-task-in-five-minutes)
- [Concepts](#concepts)
  - [How the scheduler works](#how-the-scheduler-works)
  - [The life of a task](#the-life-of-a-task)
  - [Tasks](#tasks)
  - [Constraints](#constraints)
  - [Task duration](#task-duration)
  - [Priorities](#priorities)
  - [How the next task is chosen](#how-the-next-task-is-chosen)
  - [Choosing a strategy](#choosing-a-strategy)
  - [Two nights compared](#two-nights-compared)
  - [The night plan](#the-night-plan)
  - [Hooks and the night](#hooks-and-the-night)
    - [The restore defaults task](#the-restore-defaults-task)
    - [Unsafe conditions](#unsafe-conditions)
    - [Sky conditions](#sky-conditions)
  - [Meridian flips](#meridian-flips)
  - [Comets and asteroids](#comets-and-asteroids)
  - [Where the data goes](#where-the-data-goes)
  - [Urgent tasks](#urgent-tasks)
  - [Repeats, retries and the history](#repeats-retries-and-the-history)
  - [Projects, semesters and hours](#projects-semesters-and-hours)
    - [What projects and semesters are](#what-projects-and-semesters-are)
    - [How tasks belong to projects](#how-tasks-belong-to-projects)
    - [How the accounting changes scheduling](#how-the-accounting-changes-scheduling)
    - [Setting up the accounting](#setting-up-the-accounting)
  - [Starting, stopping and restarting](#starting-stopping-and-restarting)
  - [More examples](#more-examples)
- [Reference](#reference)
  - [Agents the scheduler depends on](#agents-the-scheduler-depends-on)
  - [Header syntax](#header-syntax)
  - [Header keys](#header-keys)
  - [Constraint rules](#constraint-rules)
  - [Duration rules](#duration-rules)
  - [Score rules](#score-rules)
  - [Strategy rules](#strategy-rules)
  - [Meridian flip rules](#meridian-flip-rules)
  - [Hook rules](#hook-rules)
  - [Night rules](#night-rules)
  - [Safety rules](#safety-rules)
  - [Sky condition rules](#sky-condition-rules)
  - [Urgent task rules](#urgent-task-rules)
  - [Data rules](#data-rules)
  - [Accounting rules](#accounting-rules)
  - [Rules for the body](#rules-for-the-body)
  - [Managing tasks](#managing-tasks)
  - [Settings](#settings)
  - [Scheduler state](#scheduler-state)
  - [Views](#views)
  - [The task list](#the-task-list)
  - [Night plan items](#night-plan-items)
  - [The history](#the-history)
  - [Messages](#messages)
  - [Reasons](#reasons)
  - [What happens when the server restarts](#what-happens-when-the-server-restarts)
  - [Troubleshooting](#troubleshooting)
  - [Property reference](#property-reference)
- [Appendix](#appendix)
  - [Trying the scheduler by hand](#trying-the-scheduler-by-hand)

## Quick start

### Introduction

The INDIGO Scheduler Agent runs your imaging tasks unattended. Each task says what to observe, when it may run and how important it is. The scheduler decides which task runs next and when, over as many nights as the tasks need. An observatory that awards observing time to projects can also let it keep the account of their hours.

[Features](#features) lists what the scheduler can do. [How the scheduler works](#how-the-scheduler-works) explains the ideas behind it for a first-time user.

A task is a short text. A few `// @key value` header lines tell the scheduler when and how to run it. An ordinary `Sequencer.js` sequence follows and does the work. The scheduler runs that sequence in the Scripting Agent.

You control the scheduler through the INDIGO properties of the device **Scheduler Agent**. This guide has three parts: a quick start, the concepts with examples, and a reference with the exact rules.

See also: [Sequencer.js](../indigo_drivers/agent_scripting/library/Sequencer.md) for the sequence steps, [SCHEDULER.md](../indigo_drivers/agent_scheduler/doc/SCHEDULER.md) for the design, [PROPERTIES.md](PROPERTIES.md) for the list of all properties.

### Features

**Tasks**

- A task is an ordinary `Sequencer.js` sequence with a few `// @key value` header lines. See [Tasks](#tasks).
- Tasks can be uploaded, edited, reset, disabled, enabled and deleted. Each task has a task ID that never changes. See [Managing tasks](#managing-tasks).

**When a task runs**

- A task starts only when all its constraints hold for its whole run. See [Constraints](#constraints).
- The constraints are target altitude, airmass, hour angle, Moon distance, also following the Moon phase, Moon illumination, twilight and time windows, absolute or nightly. Global minimum and maximum altitudes apply to every target. See [Constraints](#constraints).
- The limits of a run belong in the header, not in the body. Waits and checkpoint steps in the body are not recommended. See [Constraints](#constraints).
- The duration of a run comes from `@duration`, from the last successful run or from an estimate of the sequence. See [Task duration](#task-duration).
- Every task has a priority class, `low`, `normal`, `high` or `urgent`, and a level. Within a class, a score adds bonuses for setting targets and for targets near culmination. See [Priorities](#priorities).
- Two strategies: `COMPACT` starts the best task at once, `VISIBILITY` plans the night so that targets run close to their culmination. See [Choosing a strategy](#choosing-a-strategy).
- The night plan shows the expected runs and hooks for the rest of the night. The task list shows the tasks without a planned run as `UNPLANNED`, with the reason. See [The night plan](#the-night-plan).
- The night plan takes meridian flips into account, and `VISIBILITY` avoids short flips. See [Meridian flips](#meridian-flips).
- Comets and asteroids: `@orbit` takes the orbital elements, for example a line of the Minor Planet Center; the scheduler plans the moving target from them and gives the body its position and rates at the start of each run. Without elements, `@motion` gives the body the rates of the target from an ephemeris. The body tracks the target with the rates. The scheduler clears the track rate offset of the mount between runs. See [Comets and asteroids](#comets-and-asteroids).

**Runs**

- Repeats with a pause between the runs, retries after a failure with a delay, and a history of the finished runs, kept in full in a log file. See [Repeats, retries and the history](#repeats-retries-and-the-history).
- An urgent task, such as a new supernova, interrupts the running task. `@preempted` decides whether the interrupted task runs again or fails. When the scheduler knows the start of an urgent task in advance, it plans the other runs around it. See [Urgent tasks](#urgent-tasks).

**Projects and observing time**

- Observing time can be awarded to projects as hours per semester. A task names its project with `@project`; it starts only while the project has hours left in the current semester, and every successful run is charged to the project. Hours can be corrected with a note, and the balances are written to the history at the end of a semester. The accounting is off by default. See [Projects, semesters and hours](#projects-semesters-and-hours).

**Equipment and the night**

- Hooks prepare and put away the equipment: `STARTUP` and `SHUTDOWN` for the session, `NIGHT_START` and `NIGHT_END` for every scheduler night with work, `IDLE` after `IDLE_HOOK_DELAY` minutes without a task start, and `RESUME` before the next task after `IDLE` or `NIGHT_END`. See [Hooks and the night](#hooks-and-the-night).
- The restore defaults task puts the camera and mount settings that every task relies on back to known values before each task. See [The restore defaults task](#the-restore-defaults-task).
- Weather and safety: the unsafe hold aborts the running task and runs the `UNSAFE` hook. When the conditions have been safe for `SAFE_DELAY` minutes, the hold ends and, during a scheduler night with work, the `SAFE` hook runs. It needs the Auxiliary Agent. See [Unsafe conditions](#unsafe-conditions).

**Data**

- The frames carry the task as the object name and in the FITS keywords `SCHTASK`, `SCHRUN` and `SCHNIGHT`, with `OBSERVER`, `PI_NAME` and `PROPID` and a folder per task if you ask. See [Where the data goes](#where-the-data-goes).

**State and restarts**

- The scheduler shows its state, the current task, the reason why nothing runs, and a message for every event. See [Scheduler state](#scheduler-state), [Reasons](#reasons) and [Messages](#messages).
- The scheduler works over as many nights as the tasks need. The tasks, their states, the settings and the history survive a server restart. See [Starting, stopping and restarting](#starting-stopping-and-restarting) and [What happens when the server restarts](#what-happens-when-the-server-restarts).

### What you need

- **The Scripting Agent.** It runs every task. Without it, no task starts.
- **The Mount Agent.** It gives the scheduler the site coordinates. Tasks with a target or a twilight limit need them, and so do the night hooks.
- **The Auxiliary Agent, for weather and safety.** It gives the scheduler the safety signal for the unsafe hold and the `UNSAFE` and `SAFE` hooks, and the cloud level, sky brightness and seeing for the sky conditions of the tasks. Without it there is no safety information, and `AGENT_SCHEDULER_SAFETY_MISSING` decides; the sky counts as clear. See [Unsafe conditions](#unsafe-conditions) and [Sky conditions](#sky-conditions).
- **These agents named in `AGENT_SCHEDULER_AGENTS`.** By default the scheduler uses the agents of its own server, "Scripting Agent", "Mount Agent" and so on. Agents of another server, such as `Imager Agent @ obs2`, can be selected there.
- **The site, set in the Mount Agent.** For example:

  ```
  indigo_prop_tool set "Mount Agent.GEOGRAPHIC_COORDINATES.LATITUDE=42.7;LONGITUDE=23.3;ELEVATION=550"
  ```

- **The agents your tasks use**, such as the Imager and Guider Agents and a plate solver agent, set up as for any sequence. The scheduler does not check them. A task that needs a missing agent fails when it runs.

> **Note:** All times that the scheduler accepts or shows are in UTC. This includes `@window`, the night plan and the history.

Details: [Agents the scheduler depends on](#agents-the-scheduler-depends-on). See also: [native INDIGO solver reference](../indigo_drivers/agent_platesolver/doc/PLATESOLVER.md) for the Platesolver Agent that sequences use.

### Loading the agents

Name the agents when you start the server:

```
indigo_server indigo_agent_scripting indigo_agent_mount indigo_agent_scheduler
```

Or load them into a running server, one driver per command:

```
indigo_prop_tool set "Server.LOAD.DRIVER=indigo_agent_scripting"
indigo_prop_tool set "Server.LOAD.DRIVER=indigo_agent_mount"
indigo_prop_tool set "Server.LOAD.DRIVER=indigo_agent_scheduler"
```

Add `indigo_agent_imager`, `indigo_agent_guider` and a plate solver agent for tasks that capture, guide or solve. Add `indigo_agent_auxiliary` for the weather and safety.

The Scheduler Agent and the [Planner Agent](INDIGO_PLANNER_GUIDE.md) cannot run in the same server: whichever of them is loaded second fails to load with an error naming the other, so unload one before you load the other.

### How to talk to the scheduler

You can use the dedicated scheduler windows of the INDIGO clients. They show the task list, the night plan, the history and the messages. A generic property editor may edit text in a single line only. Upload tasks with `indigo_prop_tool` in that case.

The examples in this guide use `indigo_prop_tool`, which can do everything:

- **Upload a task file** with `set_script`. It sends the content of the file as the `TASK` item:

  ```
  indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=m31.task"
  ```

- **Set short values** with `set`. It splits values at `;`, so it cannot send a task. `ITEM=` or `ITEM=""` sends an empty value. This clears a text item, such as a hook.
- **Read values** with `get`. `indigo_prop_tool` prints only the first 80 characters of a long text unless you add `-f`, which prints the whole text.
- **Read the task list, the night plan, the timeline and the history** with `get -f`. They are text tables, see [Views](#views): the task list has a row per task item, the others have their rows in `ENTRIES`, one per line:

  ```
  indigo_prop_tool get -f "Scheduler Agent.AGENT_SCHEDULER_TASKS"
  indigo_prop_tool get -f "Scheduler Agent.AGENT_SCHEDULER_PLAN.NIGHT;ENTRIES"
  indigo_prop_tool get -f "Scheduler Agent.AGENT_SCHEDULER_TIMELINE.ENTRIES"
  indigo_prop_tool get -f "Scheduler Agent.AGENT_SCHEDULER_HISTORY.ENTRIES"
  ```

  ```
  2026-11-20 | 2026-11-20T20:02:00Z | 2026-11-20T20:02:10Z | #1.1 | Test | task | normal 50 | SUCCEEDED | 1/1 | - | - | - | -
  ```
- **Reach a remote server** with `-r host` after the command word, for example `indigo_prop_tool get -r host ...`. Options before the command word are not recognised.
- **See the result** with `-s`. It prints the state of the property you change: `[OK]` for an accepted upload, `[ALERT]` for a rejected one.

`indigo_prop_tool` also prints the messages of the Scheduler Agent that answer your change, such as the reason of a rejection.

### The web page

`indigo_server` serves the page `scheduler.html`, for example `http://localhost:7624/scheduler.html`. The navigation bar of the web pages shows its icon while a Scheduler Agent is loaded, and the Planner icon while a Planner Agent is loaded. The page loads the Scripting Agent and the Scheduler Agent when they are missing. It loads nothing while the Planner Agent is loaded, because the two agents cannot be loaded together; it says so instead.

- **Control panel.** The agent, the [scheduler state](#scheduler-state), three rows about the runs, the buttons Start, Pause, Stop, Abort task and Abort, the progress of the exposure, the batch and the task with the total and the remaining exposure of the running task, the counters, and the chart Tonight. On a wide window the panel stays at the left of the tabs, on a narrow one it is above them. A value that is not known is a dash. Abort and Abort task ask for a confirmation. While the `SHUTDOWN` hook waits for another sequence, the state says so, Start cancels the stop, and Abort stops the scheduler without the hook, see [Hook rules](#hook-rules).
  - **Now** is the running run by its name and run ID, with its planned start and end and the time left, or by how much it is over, for example `18:15 – 20:04 UTC, 55m left`. When nothing runs, it gives the reason of the wait, or says `nothing runs`.
  - **Next** is the first planned run of the [night plan](#the-night-plan), a hook run too, with its start and end and how soon it starts, for example `20:04 – 22:12 UTC, in 55m`. The date is added when the run is not tonight.
  - **Tonight** counts the runs left in the night plan, the runs of the tasks and of the hooks apart, with their total time, for example `7 runs, 1 hook planned, 8h 05m`. Below it is the night of the scheduler, at the `AGENT_SCHEDULER_NIGHT` limit as the agent gives it in `AGENT_SCHEDULER_PLAN.NIGHT`, with the time left in it that no run takes, planned or running, hooks included, for example `night 17:02 – 04:31 UTC, 2h 15m free` or `no free time`; parts shorter than a minute do not count. A dawn more than 24 hours ahead has its date. With one end not known it says `night from 17:02 UTC` or `night until 04:31 UTC`; when the next night is more than 24 hours away it says `no night until 25 Dec 21:10 UTC`, and when the Sun does not cross the limit it says `night all day` or, for example, `no night at the nautical limit`. The tooltip lists the free parts, the sunset and the sunrise at the site and how much of the Moon is illuminated.
  - The counters are the tasks of the list without the hook tasks, the tasks done and failed, and the one-off urgent tasks done and failed. `TOTAL` of `AGENT_SCHEDULER_STATE` includes the hook tasks, so it can be larger than the number of tasks shown here. A failed counter above zero is red.
  - The chart **Tonight** shows the altitude of the targets, the Moon as a blue dotted line, the twilight, the altitude limits, the runs and the present time as a red line. It shows only the targets of tasks with a finished, running or planned run tonight, also for the selected task; a hook run does not count. A task with `@target` has a curve for the whole night; a task with `@orbit` is drawn only for the time of its runs, each from the position of that run. While the [project time accounting](#projects-semesters-and-hours) is on, the current semester and the time it has left as the agent publishes it are at the right of the title, for example `Semester 2026B, 74d 05h left` or `Semester 2026B, open`, or `No current semester` in red; the tooltip gives its start and end and the next semester.
- **Tasks.** The [task list](#the-task-list), grouped by state or ordered by the task ID. A click on the header of a group, or Enter or Space on it, folds the group and unfolds it again. The filter takes a part of the name, `#1` for the tasks whose ID begins with 1 or `#15.` for task 15 only; it also shows the tasks it finds in folded groups. A reason that is too long for its column is cut, here and in the plan and the history, and its tooltip gives it in full. The buttons are below the list: New writes a task, and Edit, Duplicate, Reset and Delete work on the selected task while its row is shown; a double click edits a task. The Manage menu imports task files, exports every task to a `.task` file, resets all tasks and deletes all tasks. While the accounting is on, the list has a Project column and a Project filter with every known project, `No project` and the other project names of the tasks, marked `(not known)`; a known project opens its row in the Projects tab, in the Current semester view when it has hours in the current semester and in Allocations otherwise.
- **Night plan.** The [timeline](#views) of the night and the [night plan](#the-night-plan). A `MISSED` row of a [cadence](#repeats-retries-and-the-history) has the red light of a failed run in the tables; in the timeline its window is a dashed red outline in the lane of its task, and the chart Tonight leaves it out, because no run took place.
- **History.** The [history](#the-history), oldest first. The filter takes a name, `#15` for every run of task 15 or `#15.1` for one run. Clear empties the history after a confirmation; the old log is kept in a file. While the accounting is on, the history has the Project and Charge columns and a Project filter, which combines with the text filter and always keeps the `Semester` events; a change of hours is shown as `Hours`, an adjustment as `Adjustment` and the balance of a project at the end of a semester as `Balance`.
- **Projects.** The [project time accounting](#projects-semesters-and-hours), listed while the agent has it, also while the accounting is off. At the top: the switch On / Off, while the accounting is off a note that all tasks run without limits, and the answer of the agent to each request. Below them two sub-tabs, Current semester and Allocations; the page remembers the one chosen and starts in Current semester. Both share the filter, which keeps the projects whose ID or title contains the text, and the selected project: Adjust... and Delete act on it while it is a row of the view shown. Add project... adds a project with its ID and title; Adjust... charges or refunds time of the selected project with a note in a semester where it has hours and, for the current semester, previews the result; Delete removes the selected project after a confirmation. A cell of hours, in either view, takes decimal hours or `18h30`; Enter or leaving the cell sends that one value, the cell stays pale yellow until the agent answers, and a refused or invalid value is marked red with the reason. An empty cell is no allocation; the cell of the current semester cannot be emptied while the project used time there, set `0` instead.
  - **Current semester** has the semester bar: the current semester in a badge, its start and end, a bar of the part already elapsed with its percentage, the time left, the next semester, and End now, which sets the `END` of the current semester to the current second after a confirmation that names the new `END` and the next semester. The table has one row per project with hours in the current semester: its ID, its title, the number of its tasks, its Hours there as a cell, Used, Planned, Remaining, a Use bar and the state. Used opens the history of the project; its tooltip gives the time of the runs and of the adjustments. The Use bar is as wide as the hours: green for the used time, orange for the planned time; when the project used more than its hours, the bar is red with a red `!` at its end, and its tooltip gives the figures. An exhausted row is red, and a footer row gives the totals with the values of the agent. The rows can be ordered by name, by remaining time, exhausted projects first, or by use, the used part of the hours. Below the table a line counts the projects without hours in the current semester and links to Allocations. Without a current semester the view says so instead of the table.
  - **Allocations** has one row per project and one column of hours per semester in `START` order, with the title, which you edit in place; the Project column stays in view when the table scrolls sideways. The column of the current semester is highlighted, an ended one is greyed but can still be changed, and a click on a column header, or Enter or Space on it, opens that semester, where its START and END can be changed and the semester deleted. The last row gives the total hours of each semester. New semester... asks for the name, start and end and the semester to copy the hours from, checks them as the agent does and names an open semester it ends. START and END are dates such as `2027-02-01`, the evenings of the first and the last night, or UTC times such as `2027-02-01T12:00:00Z`; a date alone is local noon at the site, as for the agent, and needs a known site. The used and remaining time of past semesters are in the `Balance` rows of the history.
- **Hooks** and **Settings.** The [hooks](#hooks-and-the-night) and the [settings](#settings). A change is sent at once.

The task editor replaces the task list. The Scheduling and Extra tabs are a form of the [header keys](#header-keys); the Text tab edits the whole text. A field writes only its own key line and an empty field removes the key, so the rest of the text stays as it is; a field with an invalid value is marked and not written. The Target group searches the star and object catalogs and shows the altitude of the target tonight; the altitude of an `@orbit` target is drawn only for the time of its runs, and a text replaces the chart when it has none tonight. Its Motion RA / Dec field writes [`@motion`](#comets-and-asteroids): the two rates and the unit, all three needed. It is enabled only while RA / Dec is set; when you clear RA / Dec, the motion stays in the text, is marked and a warning asks you to set RA / Dec again or clear the motion, because the agent rejects `@motion` without `@target`. The form writes only the header line; add the `set_object_motion()` calls to the body yourself. The Runs field writes [`@repeat`](#repeats-retries-and-the-history): the count, `every`, `tolerance` and `missed`; as for the agent, `tolerance` needs `every` and is 1–100000 minutes, and `missed` needs `tolerance`, otherwise the field is marked and not written. Each input has its own tool-tip: without `tolerance`, `every` is only the minimum pause; with it, `every` is the earliest start of the next run. The Project field suggests the known projects; while the accounting is on, a project that is not known gets a warning, because such a task is `DEFERRED`; a hook task gets none. Submit sends the task, and the answer of the agent appears above the form, such as `Task #3 'M31' added` or the reason of a rejection. The page changes the text of a task only when you submit an edit. All times are in UTC.

### A first task in five minutes

This walk-through needs only the Scheduler and Scripting Agents. The test task waits ten seconds and uses no equipment.

1. Save this task as `test.task`:

   ```js
   // @task Test
   // @duration 1

   var sequence = new Sequence(scheduler_task.name);
   sequence.wait(10);
   sequence.start();
   ```

2. Upload it:

   ```
   indigo_prop_tool set_script -s "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=test.task"
   ```

   An accepted upload ends with `[OK]`. A rejected one ends with `[ALERT]` and a message that names the problem, for example `Scheduler Agent: Task rejected: line 2: @bogus: unknown key`.

   The task gets its task ID, `#1` for the first task, and its own property, `AGENT_SCHEDULER_TASK_1`. It appears in the task list `AGENT_SCHEDULER_TASKS` as the item `1`, `#1 | Test | PLANNED | - | normal 50 | 0/1 | 0 | 0h01 set | 2026-11-20T20:02:00Z | - | - | -`. `indigo_prop_tool get -f "Scheduler Agent.AGENT_SCHEDULER_TASKS"` shows it; its `HEADER` item names the columns. `PLANNED` means that the night plan has a run of it. `0h01 set` is the duration and where it comes from, `set` means that it comes from `@duration`. The time is the planned start of its next run. The last column is the reason why a task will not run, `-` here.

3. Start the scheduler:

   ```
   indigo_prop_tool set "Scheduler Agent.AGENT_START_PROCESS.START=ON"
   ```

4. Follow it. Repeat this command to see the progress:

   ```
   indigo_prop_tool get "Scheduler Agent.AGENT_SCHEDULER_CURRENT.CURRENT;REASON"
   ```

   While the task runs, `CURRENT` is its run ID and name, `#1.1 Test`. Ten seconds later the task is `DONE`. Nothing is left to do, so the scheduler stops by itself with the message `All tasks finished, the scheduler stopped`.

   The history `AGENT_SCHEDULER_HISTORY` now has the run, and the timeline `AGENT_SCHEDULER_TIMELINE` shows it before the planned runs, of which there are none left. Show the timeline with:

   ```
   indigo_prop_tool get -f "Scheduler Agent.AGENT_SCHEDULER_TIMELINE.ENTRIES"
   ```

   The run is a row, for example:

   ```
   2026-11-20 | 2026-11-20T20:02:00Z | 2026-11-20T20:02:10Z | #1.1 | Test | task | normal 50 | SUCCEEDED | 1/1 | - | - | - | -
   ```

   The stopped scheduler adds an event row after it, `E1 | - | stopped`, with the state `ACTIVE` until the next `START`.

5. Remove the task:

   ```
   indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_DELETE_TASK.NAME=Test"
   ```

## Concepts

### How the scheduler works

This section explains the ideas behind the scheduler in plain words, for a reader who has never used one. Each paragraph links to the section with the details.

**A queue, not a timetable.** You do not tell the scheduler at what time to observe what. You give it a list of tasks, and each task says what to do and under which conditions it may run. The scheduler keeps the list and decides by itself, again and again, which task runs next. When the sky, the weather or the list changes, the next decision simply takes the change into account. A task that is not finished tonight stays in the list and continues on a later night.

**Tasks and runs.** A task is a short text: a few header lines with its conditions, then an ordinary sequence that does the work, see [Tasks](#tasks). Each time the scheduler executes the sequence is a *run*; [The life of a task](#the-life-of-a-task) shows the states a task goes through. The task keeps its task ID, for example `#3`, for good. Each run gets a run ID made of the task ID and the number of the run: `#3.1`, `#3.2` and so on, failed runs included. The run ID is in the history and in the FITS keyword `SCHRUN` of every frame, so every image leads back to the run that took it, see [Where the data goes](#where-the-data-goes).

**Constraints decide whether a task can run.** The constraints are the conditions in the header: how high the target must stand, how far from the Moon, how dark the sky must be, within which time window. They are yes-or-no rules. A task starts only when all of them hold from its start until its expected end, see [Constraints](#constraints). To know the end, the scheduler needs the duration of a run: from the header, from the last successful run or from an estimate of the sequence, see [Task duration](#task-duration).

**Priority and score decide which one.** When several tasks can run at the same moment, the priority class decides first: `high` before `normal` before `low`. Within a class the score decides: the level you give the task, plus bonuses for a target that is about to set, for a target near its highest point and for a task with few good nights left. The score only orders the tasks that can run. It never lets a task run whose constraints do not hold, see [Priorities](#priorities).

**A decision at every pass.** The scheduler decides while nothing runs: when a run ends, when you change a task or a setting, and every `IDLE_CHECK_INTERVAL` seconds (30 by default) while it waits. A running task is not stopped for a better one. Only an urgent task, unsafe weather, the task's own `@conditions abort` or you stop a run early. See [How the next task is chosen](#how-the-next-task-is-chosen).

**The night.** The *scheduler night* lasts from dusk to dawn at the night limit you choose, nautical twilight by default. It times the night hooks, the `SAFE` hook runs only in a scheduler night with work, and the night can make the night plan last beyond sunrise. It does not limit the tasks: each task has its own darkness requirement, `@twilight`, which is astronomical darkness by default for a task with a target. With the default nautical night limit such a task starts later than the scheduler night begins, and a task without a target and without `@twilight` may even run in daylight. A night is dated by its evening: a run at 02:00 belongs to the night of the day before, because the date changes at local noon. See [Hooks and the night](#hooks-and-the-night).

**The night plan is a forecast.** The scheduler also plays its own decisions forward for the rest of the night and shows the result as the night plan: which runs it expects, and when. The plan assumes that every run succeeds and takes its expected time, and it is made again whenever something changes. What really ran is in the history. A task for which the plan finds no room tonight is `UNPLANNED`, with the reason. That is no error, the task waits for a better night. See [The night plan](#the-night-plan).

**Two strategies.** `COMPACT`, the default, starts the best task that can run now, so the night fills from dusk. `VISIBILITY` plans the whole night first and moves the runs to the times when their targets stand highest, even if that means waiting. See [Choosing a strategy](#choosing-a-strategy).

**Hooks.** Hooks are tasks that the scheduler does not choose but runs at fixed moments: when it starts and stops, when a night with work begins and ends, after a while without work, before work resumes, and when the weather turns unsafe or safe again. They cool the camera, open the dome or park the mount. The restore defaults task puts the camera and mount settings back to known values before every task. See [Hooks and the night](#hooks-and-the-night).

**Urgent tasks.** An urgent task, for example a new supernova, starts before every other task as soon as its constraints hold, and it interrupts a running task that is not urgent. The interrupted task runs again later by default. See [Urgent tasks](#urgent-tasks).

**Repeats, retries and the history.** A task can ask for several successful runs with a pause between them, `@repeat`, and for reruns after a failure, `@retry`. Every finished run, successful or not, is a row of the history. See [Repeats, retries and the history](#repeats-retries-and-the-history).

**Projects and hours.** An observatory that shares the telescope time among projects can turn on the project time accounting. It adds one more condition: a task of a project starts only while its project has hours left in the current semester, and every successful run is charged to the project. The constraints, the priorities and the score stay as they are; with `VISIBILITY` the night plan also keeps to the remaining hours and the end of the semester. The accounting is off by default. See [Projects, semesters and hours](#projects-semesters-and-hours).

### The life of a task

From the upload until it is finished, a task goes through these states:

```
upload ──> waiting to run ──> RUNNING ──┬──> DONE       every run of the repeat succeeded
              ^     │                   ├──> REPEAT ──┐ a run succeeded, more runs follow
              │     │                   ├──> RETRY ───┤ a run failed or was interrupted
              │     │                   ├──> FAILED     a run failed and no retry is left
              │     │                   └──> ABORTED    you stopped it with ABORT_TASK
              │     └──────────────────────> EXPIRED    its @window ended first
              └───────────────────────────────────────┘ after the pause or the delay
```

**Waiting to run.** While a task waits, the task list shows what keeps it waiting or what the scheduler expects of it:

- `PLANNED`: the night plan has a run of it, at the time in the `NEXT` column.
- `UNPLANNED`: it could run, but tonight's plan has no run of it. The reason says why, for example that the target stays too low. It is looked at again at every decision.
- `QUEUED`: no night plan has looked at it yet, for example right after an upload.
- `DEFERRED`: the project time accounting does not let it start.
- `DISABLED`, `ERROR` and `UNREACHABLE` need you: the task is disabled, its body has an error, or its target can never stand within the altitude limits.
- `HOOK`: a hook task. It runs only as a hook.

**After a run.** A successful run counts towards `@repeat`: the task becomes `DONE` after the last run, or `REPEAT` until the pause of `@repeat every` is over. A failed run uses one of the `@retry` reruns: the task becomes `RETRY` until the delay is over, or `FAILED` when no retry is left. A run interrupted by an urgent task, by unsafe weather or by its own `@conditions abort` becomes `RETRY` without using a retry, or `FAILED` with `@preempted fail`. A run stopped by `ABORT` of the scheduler always becomes `RETRY`, without using a retry. `ABORT_TASK` makes it `ABORTED`, and it waits for a reset or an edit. A task whose absolute `@window` ends before it is done becomes `EXPIRED`, also while it waits for a repeat or a retry.

`DONE`, `FAILED`, `EXPIRED` and `ABORTED` are final: the task stays in the list and does not run again until you reset it, which also clears its counters. An `ABORTED` task also runs again after an edit. Nothing is deleted by itself, except a one-off urgent task, see [Urgent task rules](#urgent-task-rules) for when it leaves the list.

Details: [The task list](#the-task-list) lists every state and flag, [Managing tasks](#managing-tasks) the reset and the edit.

### Tasks

A task tells the scheduler what to do and when it may do it. Here is a complete task:

```js
// @task       M31 LRGB
// @priority   normal 60
// @target     00:42:44.3 +41:16:09
// @altitude   > 30
// @moon       > 40 width 7
// @twilight   astronomical
// @repeat     2 every 30
// @retry      1 after 15

var sequence = new Sequence(scheduler_task.name);
sequence.precise_goto(5, scheduler_task.ra, scheduler_task.dec);
sequence.start_guiding();
sequence.select_filter("L");
sequence.capture_batch(20, 300);
sequence.stop_guiding();
sequence.start();
```

A task has two parts:

- The **header** is the block of `// @key value` lines at the top. It says when and how the task may run. It ends at the first line that is not a header line, here the blank line.
- The **body** is everything after the header. It is a normal `Sequencer.js` sequence that ends with `sequence.start()`.

The header lines are comments, so the whole task is valid JavaScript. Only `@task`, the name, is required. Keys and their words, such as `high` or `astronomical`, are not case-sensitive. Each key may appear only once.

> **Note:** A `// @key` line after the end of the header belongs to the body. The scheduler ignores it. Keep all header lines together at the top.

**The `scheduler_task` object.** Before the body runs, the scheduler defines a `scheduler_task` object from the header. The body then does not have to repeat the name or the coordinates.

| Field | Meaning |
|---|---|
| `scheduler_task.name` | The task name from `@task`. Name the sequence after it, as in `new Sequence(scheduler_task.name)` |
| `scheduler_task.ra`, `scheduler_task.dec` | The `@target` coordinates, RA in hours and Dec in degrees, J2000. Defined only with `@target` or `@orbit`; for `@orbit` the position of the target seen from the site at the start of the run |
| `scheduler_task.ra_rate`, `scheduler_task.dec_rate`, `scheduler_task.rate_unit` | The `@motion` rates as written, the RA rate on the sky (dRA·cos(dec)) and the Dec rate, and their unit as `set_object_motion()` names it: `"s"` for `arcsec/s`, `"min"` for `arcsec/min`, `"h"` for `arcsec/h`. Defined only with `@motion` or `@orbit`; for `@orbit` the rates at the start of the run, in `"h"`. Use them as `set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit)` |
| `scheduler_task.run` | The number of this run, starting at 1; the successful runs before it and the missed windows of `@repeat … tolerance` count |
| `scheduler_task.estimate` | Defined only while the scheduler estimates the duration |
| `scheduler_task.token` | An internal identifier of the run |

**Uploading a task.** Keep each task in a text file, for example `m31.task`, and write it to the `TASK` item of `AGENT_SCHEDULER_ADD_TASK`:

```
indigo_prop_tool set_script -s "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=m31.task"
```

The task name comes from `@task`, not from the file name. On upload, three things happen:

1. **The scheduler checks the header.** A wrong header rejects the upload, and nothing is stored. A message names the problem, for example `Task rejected: line 4: @altitude: expected '> degrees' with degrees 0-90`.
2. **The scheduler stores the task.** The task gets a task ID, for example `#3`, a line in the task list and its own property `AGENT_SCHEDULER_TASK_3`. The scheduler answers `Task #3 'M31 LRGB' added`.
3. **The scheduler estimates the duration.** An error in the body, even a syntax error, flags the task `script error` in the task list. The task does not run until you fix it.

Details: [Header syntax](#header-syntax), [Header keys](#header-keys), [Rules for the body](#rules-for-the-body), [Managing tasks](#managing-tasks).

### Constraints

Constraints are header keys that limit when a task can run. The basic rule is simple: **a task starts only if it can finish.** All its constraints must hold from the moment it would start until the moment it would end.

```js
// @target     05:35:17 -05:23:28
// @altitude   > 30
// @twilight   astronomical
// @duration   180
```

Suppose this target sinks below 30° two hours from now. The three-hour run cannot finish above the limit, so the task waits for a later time.

**The constraint keys:**

- `@altitude > 30` keeps the target at least 30° high. A target must always be above the horizon.
- `@airmass < 2` keeps the airmass below 2.
- `@ha -2 .. 2` keeps the target within two hours of the meridian.
- `@moon > 40` keeps the target at least 40° from the Moon.
- `@illumination < 50` requires that less than half of the Moon is lit.
- `@twilight astronomical` requires darkness, with the Sun below −18°. It is the default for a task with `@target`. A task without `@target` and without `@twilight` may also run in daylight. `@twilight none` lets a task with `@target` run in daylight too.
- `@window` limits the time, in UTC.

The Moon keys apply only while the Moon is above the horizon.

**Global altitude limits.** Two settings limit the altitude of every task with `@target`: `MIN_ALTITUDE` (default 20°) and `MAX_ALTITUDE` (default 90°, no ceiling). The target must stay at or above the larger of `MIN_ALTITUDE` and the task's own `@altitude`, and at or below `MAX_ALTITUDE`, for the whole run. `@altitude` therefore only matters when it is higher than `MIN_ALTITUDE`. `MAX_ALTITUDE` keeps the targets out of the zenith blind spot of an alt-az or fork mount, or below the edge of a roof or dome opening. Tasks without `@target` are not affected. Like `@altitude`, the limits only rule out times: a running task is not interrupted, and the visibility quality is still measured against the culmination.

The default `MIN_ALTITUDE` of 20° holds every target with a lower `@altitude`, or without one, at 20°. Set `MIN_ALTITUDE` to 0 to let such tasks run down to their own `@altitude` or to the horizon.

A task whose target can never stand within the limits has the flag `unreachable` in the task list. This happens when `MAX_ALTITUDE` is not above the task's `@altitude`, when the target culminates below the effective minimum, or when a circumpolar target never sinks below `MAX_ALTITUDE`. A message says why, for example `Task 'M31' can never run: the target culminates at 15.3°, below the minimum altitude 20°`, and the last column of its row in the task list gives the same reason, `culminates at 15.3°, below the minimum altitude 20°`. The task is skipped until a change of the limits, the site or the task makes it reachable again. A target that never rises at all is reported as `never rises above the horizon`. A hook task is never marked: hooks ignore the sky constraints.

**Time windows.** A window has a start, an end, or both:

```
// @window 2026-11-20 21:00 .. 2026-11-21 02:30     absolute, UTC
// @window 2026-11-20 21:00 ..                      from a time on
// @window .. 2026-11-21 02:30                      until a time
// @window 22:00 .. 03:00                           every night, across midnight
```

- A window with dates is **absolute**. When its end has passed, the task expires and never runs again.
- A window with times only is **nightly**. It repeats every day and never expires.
- The whole run must fit in the window.

**Moon avoidance that follows the phase.** With `width`, the Moon distance shrinks as the Moon gets darker:

```
// @moon > 40 width 7
```

The full 40° applies at full moon. `width 7` halves the limit seven days from full moon, to 20°. At new moon it is about 7°. A small width suits narrowband imaging, which tolerates moonlight. A large width keeps the limit high for most of the month.

**The duration is a forecast, not a limit.** The scheduler never stops a run that takes longer than expected. A task with `@duration 10` whose sequence needs 25 minutes runs for 25 minutes. A target that sets or a window that ends during a run does not stop it either. A run stops only when its sequence ends, when you abort or delete it, or when an urgent task interrupts it.

To keep a run within a limit, put the limit in the header and size the sequence to fit it. The scheduler starts a run only when all its constraints hold until the expected end, so a run whose duration is right ends within them.

**Waits and checkpoints are not recommended in a task.**

- The wait steps `wait_until()`, `wait_until_solar_altitude_below()` and `wait_until_target_altitude_above()` have no known length, so the duration cannot be estimated. A task that waits for its own time also defeats the scheduler, which decides when a task runs. Use `@window`, `@twilight` and `@altitude` instead.
- The checkpoint steps `break_at()`, `break_at_ha()`, `break_if_…()` and `resume_point()` end a run at an unpredictable point. The estimated and measured durations are then wrong, and the night plan relies on them.

If a body uses a checkpoint anyway, it acts only where the sequence reaches it, so an exposure in progress finishes first. It skips to the next `resume_point()`, or ends the sequence when none follows. A time string in `break_at()` is UTC. A run that ends through a checkpoint counts as a successful run.

Details: [Constraint rules](#constraint-rules), [Duration rules](#duration-rules).

### Task duration

The scheduler needs to know how long a run takes, to check the constraints and to plan the night. It takes the first available of these sources:

1. **`set`**: `@duration` in the header, in minutes.
2. **`measured`**: the real length of the last successful run, without the time it was paused.
3. **`estimated`**: an estimate computed from the sequence.
4. **`default`**: 60 minutes.

The task list shows the duration with its source, for example `1h52 estimated`.

**The estimate.** After every upload or edit, the scheduler runs the body once to estimate the duration. In that pass `sequence.start()` executes nothing; it only adds up the times of the steps. Code outside sequence steps, such as a direct property change, still runs in that pass, so every action belongs in a sequence step. The estimate adds the exposure times, the fixed waits, an overhead per frame, an average duration per slow step, such as a slew or a focus run, and a small overhead per other operation, such as an unpark. A step with no known length, such as `wait_until()`, prevents the estimate.

**The measurement.** After every successful run, the scheduler remembers how long it really took. This includes meridian flips and slow downloads.

Set `@duration` when you know the time a task needs, or when the sequence cannot be estimated.

> **Note:** While the scheduler estimates the duration of a task waiting to run, only an urgent task can start. `REASON` may then show `estimating the task duration`. An estimate takes a few seconds after an upload or an edit.

Details: [Duration rules](#duration-rules).

### Priorities

The priority decides which task starts when several tasks can run at the same moment.

```
// @priority high 80
```

A priority has two parts:

- the **class**: `low`, `normal`, `high` or `urgent`;
- the **level**: a number from 0 to 100.

A task without `@priority` is `normal 50`. A class without a level, such as `@priority high`, gets level 50.

**The class decides first.** Any `high` task wins over any `normal` task. Any `normal` task wins over any `low` task.

**Within a class, the score decides.** The score is the level plus three bonuses. The first two depend on where the task stands in the sky now, the third on the coming nights.

- The **setting bonus** is largest for a task whose constraints will stop holding soonest. Examples are a target that is about to set and a window that is about to close.
- The **altitude bonus** is largest for a target at its culmination. It compares the target's altitude now with the highest altitude that target reaches at your site. A low southern target at culmination therefore gets the same bonus as a high northern target at culmination.
- The **few runnable nights bonus** helps tasks that are about to lose their chance. A *runnable night* of a task is a night in which at least one full run of the task can start in the dark, with all its constraints met for the whole run. The scheduler checks the coming nights (*Nights checked for task runnability*, 30 by default) and counts the runnable nights of each task with `@target`. The fewer runnable nights a task has left, the larger its bonus: one night left gives the full 100 points, two nights 50, five nights 20, thirty nights about 3. A target setting into the evening twilight, a season ending, or a `@window` closing this week therefore moves the task ahead. Tasks that stay runnable for weeks get almost nothing and keep their usual order. *Few runnable nights weight* scales the bonus, and 0 switches it off.

A task without `@target` gets neither the altitude bonus nor the few runnable nights bonus.

**Example.** Two `normal` tasks can run at 21:00. Task A is `normal 60` and its target stays up all night. Task B is `normal 40`, and its target is near culmination and sets in an hour. Task B has the higher score and starts first.

With the default settings, each bonus adds at most 100 points. The bonuses together can outweigh the whole level range. You can change this with three settings:

- Set `SETTING_WEIGHT`, `ALTITUDE_WEIGHT` and `LOOKAHEAD_WEIGHT` to 0, and the level alone decides within a class.
- Raise them, up to 4, and the sky position counts more.

Even at the highest weights, the bonuses never lift a task into a higher class.

**Equal scores.** When two tasks have the same score, the task with the lower task ID wins, that is the older task. To prefer a task, raise its `@priority` level.

**When not every task fits.** If your tasks need more dark time than the nights give, some tasks must wait. In both strategies the higher class wins first; within a class COMPACT picks the best score and VISIBILITY the best plan quality. Nothing grows for a task that keeps waiting, so a task that keeps losing can get no runs at all, night after night. A typical case is a high-declination target that is already past the meridian at dusk, next to lower-declination targets at the same right ascension. They set sooner, so their setting bonus is larger. They also stand closer to their own culmination altitude, so their altitude bonus is larger. To make sure such a task runs, raise its `@priority` level, or its class when the level is not enough.

**A bonus is not a condition.** Bonuses only rank the tasks that can run now. A task with no bonus still starts when it has the best score, or when it is the only task that can run. Only the constraints decide whether a task can run.

**Urgent tasks.** The class `urgent` works differently. The level of an urgent task is ignored.

- An urgent task starts before every other task, as soon as its constraints hold.
- It interrupts a running task that is not urgent.
- Urgent tasks never interrupt each other. They start in the order you submitted them.
- A task that is not urgent does not start when an urgent task is due to start before the end of its run.

**A running task is not interrupted** for a task with a better score. Only an urgent task interrupts a run, for example one you submit during the run.

**Hook tasks.** The class `hook` marks a task that only a hook runs. Hooks are tasks that run at fixed moments, such as the start of the night. A hook task has no level and no score.

Details: [Score rules](#score-rules), [Urgent task rules](#urgent-task-rules), [Hook rules](#hook-rules).

### How the next task is chosen

The scheduler decides what to start each time nothing runs:

- when a run ends;
- when you change a task, a setting or the strategy;
- every `IDLE_CHECK_INTERVAL` seconds while it waits.

Each decision has five steps.

1. **Find the tasks that can run now.** While the [project time accounting](#projects-semesters-and-hours) is on, a task that it does not let start is left out first, whatever its constraints and priority; the task list shows it `DEFERRED` with the reason. Any other task can run now when all its constraints hold from now until the end of its run. Example: a one-hour run on a target with `@altitude > 30`. If the target sinks below 30° after twenty minutes, the task cannot run now. The task list gives the reason `target below the altitude limit before the end of the run`. The task shows `PLANNED` when a later run fits in the night plan, or `UNPLANNED` with the reason of the plan when none does.
2. **Start an urgent task, if one can run.** When several urgent tasks can run, the one submitted first starts.
3. **Hold back the tasks that would be interrupted.** When an urgent task will be able to start later, a task whose run would last beyond that start waits, with the reason `would be interrupted by SN 2026abc at 21:40 UTC`. A shorter task that ends in time can start. When none fits, the scheduler waits for the urgent task.
4. **Rank the other tasks.** The class decides first, then the score.
5. **Start the best task.** When it starts depends on the strategy:
   - With `COMPACT`, the default, it starts now.
   - With `VISIBILITY`, the scheduler follows its night plan. The next planned run may start later. Until then, `REASON` names the run and its start time.

When no task can run because the tasks wait for their constraints, `REASON` names the next planned run, for example `M31 LRGB starts at 20:44 UTC, as planned`, with both strategies, or says `no task can run tonight`. Each waiting task has its own reason in the task list. Other reasons, such as the unsafe hold, are in [Reasons](#reasons). After `IDLE_HOOK_DELAY` minutes without a task start, the `IDLE` hook runs.

The night plan uses the same steps for the rest of the night. It therefore shows the order and the times the scheduler will follow.

See also: [Choosing a strategy](#choosing-a-strategy), [The night plan](#the-night-plan), [Hooks and the night](#hooks-and-the-night).

### Choosing a strategy

`AGENT_SCHEDULER_STRATEGY` decides how the scheduler uses the night. INDIGO clients show `COMPACT` as "Compact (prefer earlier start)" and `VISIBILITY` as "Best visibility (prefer higher altitude)".

- **`COMPACT`** starts the best task as soon as it can run. This is the default. The night fills from dusk, and the equipment is never idle while a task could run, except to keep the start of an urgent task free. `COMPACT` does not look ahead otherwise. With a short queue, all tasks run from dusk, even when a target would stand much higher later.
- **`VISIBILITY`** plans the whole night first. It starts from the runs that `COMPACT` would make. Then it adds runs that `COMPACT` leaves out, where they still fit. Finally it moves the runs to the times when their targets stand highest. The plan may wait when waiting gives a better night.

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_STRATEGY.VISIBILITY=ON"
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_STRATEGY.COMPACT=ON"
```

**How each strategy uses priority.**

- `COMPACT` uses priority at every start. It starts the task with the best class and score among the tasks that can run then. A `normal` task can therefore start before a `high` task whose constraints do not hold yet.
- `VISIBILITY` uses priority only to choose which runs get into the plan. It starts from the runs `COMPACT` would make and never plans fewer. It then places the runs by when their targets stand highest, not by priority. A `high` task may therefore run after a `normal` one.
- Urgent tasks are never moved. They keep their `COMPACT` times in the plan, and they start at once when they can. Both strategies place the other runs so that they end before an urgent task starts.

**The quality of a run** is the mean altitude of the target during the run, in percent of its culmination altitude. A run centred on the culmination has 100 %. `VISIBILITY` makes the sum of the qualities as large as it can, each weighted by the length of its run. Two hours at 95 % therefore count more than twenty minutes at 99 %. A task without `@target` has no quality. It runs as early as the plan has room for it.

The constraints stay hard limits under `VISIBILITY`. `@altitude` only rules out times. It does not change the quality, which is always measured against the culmination.

**Example.** The site is at 42° N, 23° E, on the night of 19 November 2026. Astronomical dusk is at 16:45 UTC. Six tasks have `@twilight astronomical`. Pleiades and Soul have `@altitude > 10`, the others `@altitude > 20`. Orion has `@priority high`. The meridian flip is disabled.

| Task | Length | Culmination (UTC) | `COMPACT` | Quality | `VISIBILITY` | Quality |
|---|---|---|---|---|---|---|
| Elephant | 121 min | 16:08 | 16:45–18:46 | 91 % | 16:45–18:46 | 91 % |
| Soul | 28 min | 21:25 | 18:46–19:14 | 85 % | 21:15–21:43 | 100 % |
| Pleiades | 21 min | 22:21 | 19:14–19:35 | 67 % | 22:10–22:31 | 100 % |
| Jellyfish | 121 min | 00:50 | 19:35–21:36 | 48 % | 23:51–01:52 | 98 % |
| Orion | 31 min | 00:08 | 21:36–22:07 | 78 % | 23:20–23:51 | 98 % |
| Rosette | 21 min | 01:06 | 22:07–22:28 | 69 % | 01:52–02:13 | 96 % |
| Mean | | | | 73 % | | 97 % |

With `COMPACT`, everything runs from dusk. Jellyfish runs more than three hours before its culmination, at less than half of its best altitude. The equipment is idle after 22:28. With `VISIBILITY`, every task still runs once, each close to its culmination. Elephant stays at dusk, where it stands highest tonight.

**Meridian flips in the example.** A German equatorial mount must flip when a run crosses the meridian. `OFFSET` is the flip point that `enable_meridian_flip()` sets. With 0, the mount flips at the meridian. Under `VISIBILITY`, `VISIBILITY_FLIP_PENALTY` makes the planner count each flip as lost imaging time, so the plan moves short runs to one side of the meridian. `COMPACT` ignores the penalty.

With the flip enabled and `VISIBILITY_FLIP_PENALTY` 0, the plan is the same as in the table. With the flip enabled at `OFFSET` 0 and the default penalty, Soul, Pleiades and Jellyfish start just after the meridian, and no run flips.

**What you see during a wait.** The tasks show `PLANNED`, with their planned start in the `NEXT` column. `REASON` names the next planned run, for example `Soul starts at 21:15 UTC, as planned`. Switching to `COMPACT` during a wait starts the best task at once.

**When to use which.**

- Use `COMPACT` for a queue that fills the night, for many short tasks, or when you prefer data early in an uncertain night.
- Use `VISIBILITY` for a queue shorter than the night. When the queue fills the night, both strategies give nearly the same plan.

> **Warning:** Under `VISIBILITY` the scheduler may wait long for a planned run. If your `IDLE` hook parks the mount or closes the dome, choose `IDLE_HOOK_DELAY` long enough. With a short delay, even a short wait parks and unparks the mount.

See also: [Two nights compared](#two-nights-compared), [Meridian flips](#meridian-flips). Details: [Strategy rules](#strategy-rules).

### Two nights compared

The two nights below compare three settings: `COMPACT`, `VISIBILITY` with `VISIBILITY_FLIP_PENALTY` 0, and `VISIBILITY` with the default penalty of 10 minutes. All three have the meridian flip enabled at `OFFSET` 0. The site and the date are those of the previous example. Astronomical dusk is at 16:45 UTC and dawn at 03:50 UTC, which gives 665 dark minutes. Every task has `@twilight astronomical` and `@altitude > 25`. The plans come from the scheduler's own planning code.

**How to read the charts.** Each panel is one setting. The thin curves are the target altitudes, and the triangles mark the culminations. The dashed line is the altitude limit, the shaded bands are twilight, and the dotted lines are dusk and dawn. A thick stretch of a curve is a planned run. The `runs` strip above the time axis shows when each run happens. A cross marks a meridian flip. The quality of a night is the mean quality of its runs, each weighted by its length.

**A busy night.** Nine tasks need 750 minutes, more than the 665 dark minutes. Horsehead has `@priority high`. Heart, California and Pleiades culminate between 21:00 and 22:40. Crab, Horsehead and Rosette culminate between 00:00 and 01:10.

![](INDIGO_SCHEDULER_GUIDE/busy_night.png)

| Target | Length | Culmination (UTC) | `COMPACT` | `VISIBILITY`, penalty 0 | `VISIBILITY`, penalty 10 |
|---|---|---|---|---|---|
| Bubble | 60 min | 17:54 | 16:45–17:45, 98 % | 17:15–18:15, 100 %, flip | 16:50–17:50, 99 % |
| Heart | 120 min | 21:07 | 17:45–19:45, 86 % | 18:15–20:15, 91 % | 18:05–20:05, 89 % |
| Pleiades | 30 min | 22:21 | 19:45–20:15, 77 % | 20:15–20:45, 84 % | 20:05–20:35, 82 % |
| California | 120 min | 22:37 | 20:15–22:15, 86 % | 20:45–22:45, 92 %, flip | 20:35–22:35, 90 % |
| Horsehead (high) | 90 min | 00:14 | 22:15–23:45, 92 % | 23:15–00:45, 99 %, flip | 22:40–00:10, 96 % |
| Crab | 30 min | 00:08 | 23:45–00:15, 100 %, flip | 22:45–23:15, 93 % | 00:10–00:40, 99 % |
| Rosette | 120 min | 01:06 | 00:15–02:15, 98 %, flip | 00:45–02:45, 97 %, flip | 00:40–02:40, 97 %, flip |
| Leo Triplet | 60 min | after dawn | 02:15–03:15, 66 % | 02:45–03:45, 74 % | 02:45–03:45, 74 % |
| Bode | 120 min | 04:28 | not planned | not planned | not planned |
| Night | | | 8 runs, 89 %, 2 flips | 8 runs, 92 %, 4 flips | 8 runs, 92 %, 1 flip |

- **`COMPACT`** fills the night from dusk without a gap. When Rosette ends at 02:15, only 95 dark minutes are left. That is too little for the 120 minutes of Bode, so Leo Triplet runs low in the east. Crab and Rosette happen to cross the meridian.
- **`VISIBILITY` with penalty 0** keeps the same eight runs. Bode fits nowhere, because the other runs take 630 of the 665 minutes. The 35 spare minutes let it shift and reorder the runs. Waiting half an hour after dusk centres Bubble on its culmination, and every later run starts later. Crab moves before Horsehead, so a high-priority run comes after a normal one. The quality rises from 89 % to 92 %. The price is four flips, because a run centred on its culmination crosses the meridian.
- **`VISIBILITY` with penalty 10** makes almost the same night without the short flips. Bubble, California and Horsehead end before the meridian, and Crab starts just after it. Only the 120-minute Rosette keeps its flip, because moving it would cost more than ten minutes of full-quality imaging. One flip instead of four costs less than one percentage point of quality.

When the queue fills the night, `VISIBILITY` only fine-tunes the times. The flip penalty matters more here than the strategy.

**A sparse night.** Four tasks need 285 minutes, less than half of the night.

![](INDIGO_SCHEDULER_GUIDE/sparse_night.png)

| Target | Length | Culmination (UTC) | `COMPACT` | `VISIBILITY`, penalty 0 | `VISIBILITY`, penalty 10 |
|---|---|---|---|---|---|
| Andromeda | 90 min | 19:16 | 16:45–18:15, 78 % | 18:25–19:55, 96 %, flip | 17:45–19:15, 91 % |
| Triangulum | 60 min | 20:07 | 18:15–19:15, 89 % | 19:55–20:55, 99 %, flip | 20:08–21:08, 98 % |
| Bode | 90 min | 04:28 | 19:15–20:45, 44 % | 02:15–03:45, 96 % | 02:15–03:45, 96 % |
| Orion | 45 min | 00:08 | 20:55–21:40, 67 % | 23:45–00:30, 100 %, flip | 00:09–00:54, 99 % |
| Night | | | 4 runs, 68 %, no flip | 4 runs, 97 %, 3 flips | 4 runs, 95 %, no flip |

- **`COMPACT`** runs every task as soon as it can. Bode starts at 19:15, when it climbs above 25°, nine hours before its culmination. After 21:40 the equipment is idle for the rest of the night.
- **`VISIBILITY` with penalty 0** waits for each target. Andromeda, Triangulum and Orion are centred on their culminations. Bode runs at the end of the night, as high as it gets before dawn. The quality rises from 68 % to 97 %, but three runs cross the meridian.
- **`VISIBILITY` with penalty 10** keeps the waits and moves each short run to one side of the meridian. Bode keeps its time, because its run ends before its culmination and does not flip. Three flips are avoided for two percentage points of quality.

### The night plan

The night plan `AGENT_SCHEDULER_PLAN` shows what the scheduler expects to do for the rest of the night. Its `ENTRIES` have one row per planned run, in order:

```
2026-11-20 | 2026-11-20T20:14:00Z | 2026-11-20T20:44:00Z | #9.1 | SN 2026abc | urgent | urgent | PLANNED | 0/1 | 78% | radec | 03:12:40 +12:06:11 | -
2026-11-20 | 2026-11-20T20:44:00Z | 2026-11-20T22:36:00Z | #3.2 | M31 LRGB | task | normal 60 | PLANNED | 1/2 | 85% | radec | 00:42:44 +41:16:09 | -
2026-11-20 | 2026-11-20T22:36:00Z | 2026-11-21T00:36:00Z | #11.1 | NGC 7000 Ha | task | normal 40 | PLANNED | 0/1 | 91% | radec | 20:58:47 +44:19:48 | -
2026-11-20 | 2026-11-21T01:10:00Z | 2026-11-21T01:41:00Z | #12.2 | Orion Nebula | task | high 50 | PLANNED | 0/1 | 95% | radec | 05:35:17 -05:23:28 | -
2026-11-20 | 2026-11-21T01:45:00Z | 2026-11-21T02:45:00Z | #5.1 | M81 | task | normal 50 | PLANNED | 0/1 | 88% | radec | 09:55:33 +69:03:55 | -
2026-11-20 | 2026-11-21T05:10:00Z | 2026-11-21T05:12:00Z | #6.4 | Morning | hook | hook night end | PLANNED | - | - | - | - | -
```

Each run shows its expected start and end in UTC, the run ID it will get, the task, the priority, the successful runs of the repeat before it and the expected quality. Its `NIGHT` item gives the night, its dusk and dawn and the end of the plan. The night hooks appear at their expected times, such as `Morning` above. A gap between two runs is idle time. With `COMPACT`, nothing can run in the gap, or every task that could would last beyond the start of the next urgent task. With `VISIBILITY`, the plan waits there for a better time. The plan lists only the planned runs. A task that will not run before the end of the plan is not listed: the task list shows it `UNPLANNED` with the flag `unplanned` and the reason in the last column, for example `#7 | M42 | UNPLANNED | unplanned | normal 50 | 0/1 | 0 | 1h00 set | - | - | radec | target below the altitude limit`. Disabled tasks, tasks with a script error and unreachable tasks show `DISABLED`, `ERROR` or `UNREACHABLE` there, with their flags.

While the [project time accounting](#projects-semesters-and-hours) is on, a `DEFERRED` task is not planned. The plan gives a project only as many runs as its remaining hours in the current semester allow, where the last one may take longer than what is left, and it plans no run of a project that would start after the end of the semester. A run may start shortly before the end of the semester and end after it.

**The plan is a forecast.** It assumes that every run succeeds and takes its expected duration. The planned runs do not overlap the start of an urgent task in the list. When an urgent task will interrupt the run in progress, for example one you added during the run, the plan ends that run at the start of the urgent task and lists the interrupted task again later, if it is retried and still fits. After `GRACEFUL_STOP` nothing interrupts the run in progress, so the plan shows it to its end. While the scheduler is paused, the plan shows what would follow a resume now, also an urgent task that would then interrupt the run. The plan cannot know an urgent task that you have not submitted yet. During the day the plan shows the coming night. While the scheduler is stopped, it shows the plan that `START` would follow.

Details: [Night plan items](#night-plan-items).

### Hooks and the night

Hooks are tasks that the scheduler runs at fixed moments, to prepare the equipment and to put it away. You write a hook task like any other task and name it in an item of `AGENT_SCHEDULER_HOOKS`. The last item, `DEFAULTS`, names no hook but the restore defaults task:

| Item | When its task runs |
|---|---|
| `STARTUP` | On `START`, before the first task |
| `SHUTDOWN` | When the scheduler stops |
| `NIGHT_START` | When a scheduler night with work starts |
| `NIGHT_END` | When that scheduler night ends |
| `IDLE` | Once, after `IDLE_HOOK_DELAY` minutes without a task start |
| `RESUME` | Before the next task after `IDLE` or `NIGHT_END` |
| `UNSAFE` | Once, when the conditions become unsafe, see [Unsafe conditions](#unsafe-conditions) |
| `SAFE` | When the conditions are safe again during a night with work |
| `DEFAULTS` | Never by itself: its steps come first in every task run without `@defaults no`, not in hook runs, see [The restore defaults task](#the-restore-defaults-task) |

**Example: park while waiting.** Three short tasks unpark and park the mount. `Startup` also sets the meridian flip for all tasks:

```js
// @task Startup

var sequence = new Sequence(scheduler_task.name);
sequence.unpark();
sequence.enable_meridian_flip(true, 0);
sequence.start();
```

```js
// @task Unpark

var sequence = new Sequence(scheduler_task.name);
sequence.unpark();
sequence.start();
```

```js
// @task Park

var sequence = new Sequence(scheduler_task.name);
sequence.park();
sequence.start();
```

Save them as `startup.task`, `unpark.task` and `park.task`. Upload them and name them as hooks:

```
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=startup.task"
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=unpark.task"
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=park.task"
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_HOOKS.STARTUP=Startup;SHUTDOWN=Park;IDLE=Park;RESUME=Unpark"
```

A session lasts from `START` until the scheduler stops. `START` runs `Startup`, which unparks the mount and sets the flip for the session. After `IDLE_HOOK_DELAY` minutes without a task start, `Park` parks the mount. `Unpark` unparks it before the next task. `Park` parks it again when the scheduler stops.

A hook task is never scheduled as an ordinary task. Its constraints are ignored. The task list shows it with the flag `hook`.

**The scheduler night.** `STARTUP` and `SHUTDOWN` run once per session, which may last many nights. The night hooks `NIGHT_START` and `NIGHT_END` run every night. They follow the **scheduler night**.

`AGENT_SCHEDULER_NIGHT` sets how dark it must be: `CIVIL`, `NAUTICAL` (the default) or `ASTRONOMICAL`. `NIGHT_START_OFFSET` and `NIGHT_END_OFFSET` move the start and the end, in minutes. A negative start offset gives the camera time to cool before dusk:

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_NIGHT.NAUTICAL=ON"
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_SETTINGS.NIGHT_START_OFFSET=-30"
```

> **Note:** The scheduler night only times the night hooks. It does not limit the tasks. Each task keeps its own `@twilight`.

**What happens each night:**

- When the scheduler night starts and a task can run in it, `NIGHT_START` runs. Without work, it is skipped with the message `No task can run tonight, the night start hook is skipped`. Work can appear later that night, when you upload or reset a task, submit an urgent task, or a constraint clears. `NIGHT_START` then runs before that task.
- When the scheduler night ends, `NIGHT_END` runs, but only if `NIGHT_START` ran that night.
- Night hooks never interrupt a task. To stop a task at dawn, give it a twilight limit (a task with `@target` has `@twilight astronomical` by default) and a duration that fits the night.

**Standby.** Once the `IDLE` or `NIGHT_END` hook starts, the scheduler is in standby. It assumes that the equipment is put away. In standby, `IDLE` does not run again, so nothing is parked twice. Before the next task, the `RESUME` hook prepares the equipment again. A successful `NIGHT_START` ends the standby as well. Without a `RESUME` hook, the Mount Agent unparks the mount before a slew. It unparks the dome too when dome slaving is enabled.

**Example: an observatory.** The camera cools and the dome opens half an hour before nautical dusk. The mount parks while no task can run. Everything closes at dawn.

The session setup only sets the meridian flip, as `setup.task`:

```js
// @task Setup

var sequence = new Sequence(scheduler_task.name);
sequence.enable_meridian_flip(true, 0);
sequence.start();
```

The evening preparation, as `evening.task`:

```js
// @task Evening

var sequence = new Sequence(scheduler_task.name);
sequence.enable_cooler(-10);
sequence.dome_open();
sequence.unpark();
sequence.start();
```

The pause, as `park.task`:

```js
// @task Park

var sequence = new Sequence(scheduler_task.name);
sequence.park();
sequence.start();
```

The end of the night, as `morning.task`:

```js
// @task Morning

var sequence = new Sequence(scheduler_task.name);
sequence.park();
sequence.dome_close();
sequence.disable_cooler();
sequence.start();
```

Upload the four tasks, then set the offset and the hooks:

```
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=setup.task"
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=evening.task"
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=park.task"
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=morning.task"
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_SETTINGS.NIGHT_START_OFFSET=-30"
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_HOOKS.STARTUP=Setup;NIGHT_START=Evening;RESUME=Evening;IDLE=Park;NIGHT_END=Morning;SHUTDOWN=Morning"
```

A session then runs like this:

| Time | What happens |
|---|---|
| `START` | `Setup` sets the meridian flip for the session |
| 30 minutes before nautical dusk | `Evening` cools the camera, opens the dome and unparks |
| Nautical dusk and later | The tasks run as their constraints allow |
| `IDLE_HOOK_DELAY` minutes without a task start | `Park` parks the mount. The camera stays cool and the dome stays open |
| A task can run again | `Evening` prepares again, then the task runs. Only the unpark has an effect |
| Nautical dawn | After the running task has finished, `Morning` parks, closes the dome and turns the cooler off |
| During the day | Nothing. The next evening starts again with `Evening`, if a task can run that night |
| `GRACEFUL_STOP` at any time | `Morning` runs as the `SHUTDOWN` hook |

`enable_cooler()` waits for the temperature, and the start offset gives it that time. `dome_open()` and `dome_close()` need a dome selected in the Mount Agent. Leave them out if you have no dome. Keep hook tasks short and safe to repeat, because `RESUME` may run several times a night.

#### The restore defaults task

A setting made by one task stays for the next one, see [Rules for the body](#rules-for-the-body). The restore defaults task puts the settings that every task relies on back to known values before each task. It is an ordinary stored task whose body builds a sequence of setter steps and calls `start()`. Name it in the item `DEFAULTS` of `AGENT_SCHEDULER_HOOKS`, labelled "Restore defaults task", by its name or its task ID, like a hook. On the web page it is the row `Restore defaults` after the event hooks, and the task list of the page marks it with the badge `restore defaults`. In `AGENT_SCHEDULER_TASKS` it has the flag `hook` and the priority `hook defaults`.

The task does not run by itself. Its steps are put in front of the steps of every task run, as the first steps of the same sequence. Every task then starts from the settings they make, whatever the task before it left behind. Settings they do not make still carry over. The steps of the body come after them, so the body can still change any of these settings.

**Example: the same camera settings for every task.** As `defaults.task`:

```js
// @task Defaults
// @priority hook

var sequence = new Sequence(scheduler_task.name);
sequence.select_camera_mode("RAW 16 1x1");
sequence.select_frame_type("Light");
sequence.reset_frame();
sequence.set_gain(100);
sequence.set_offset(10);
sequence.set_file_template("%o_%F_%C_%E_%3S");
sequence.set_track_rate("SIDEREAL");
sequence.start();
```

Upload it and name it:

```
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=defaults.task"
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_HOOKS.DEFAULTS=Defaults"
```

`@priority hook` keeps the task from running as an ordinary task before you name it, as for a hook task. Set the camera mode before the frame: in many drivers a change of `CCD_MODE` resets `CCD_FRAME`. To remove the restore defaults task, set the item to an empty value: `indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_HOOKS.DEFAULTS="`.

**Which runs get it.**

- Every run of an ordinary or urgent task: the first run, the repeats, the retries and a run after an interruption.
- Not a task with `@defaults no`. The task list shows such a task with the flag `no defaults`.
- Not a hook run. A hook that takes images must set the camera settings it needs itself.
- Not the restore defaults task itself. It can also be named as a hook, for example `STARTUP`, where it runs as a complete sequence.
- Not the duration estimate: its steps take no estimated time, so a change of the restore defaults task estimates no task again.
- Not a task run by hand outside the scheduler.

**Allowed steps.** Only setters and `send_message()`, as `check_defaults()` of `Sequencer.js` accepts them; the lists are `Sequence.defaults_allowed` and `Sequence.defaults_allowed_steps`. These are the selection of the devices in the agents, the camera mode, the frame type, the image format, `set_frame()` and `reset_frame()`, gain, offset, gamma, the program, aperture, shutter and ISO of a DSLR, `enable_dithering()` and `disable_dithering()`, `enable_filter_offsets()` and `disable_filter_offsets()`, the file name template, the track rate, `enable_tracking()` and `disable_tracking()`, the solver filter, the FITS headers and `enable_verbose()`/`disable_verbose()`. Captures, waits, slews, focusing, the filter, the cooler, loops, park, unpark and homing of the mount, the dome steps, the track rate offset, the meridian flip, the folders and the object name are refused. The exact list is in [Task defaults](../indigo_drivers/agent_scripting/library/Sequencer.md#task-defaults) of the Sequencer manual. The steps of the restore defaults task run before the `unpark()` of the task: on a parked mount `enable_tracking()` fails the task run with `Defaults: AGENT_START_PROCESS reports alert`, with a mount that publishes `MOUNT_STATE`, such as the Mount Simulator, only after about 3 minutes. Use it only when the mount is already unparked when the tasks run, for example by the `STARTUP` hook, and by the `RESUME` hook after a park by `IDLE` or `NIGHT_END`.

**The check.** When `DEFAULTS` is set, when its task is edited or renamed and when the Scripting Agent appears, the scheduler has the Scripting Agent check the task. The check builds its sequence and runs no step. Until the answer arrives, a task run that gets the restore defaults task waits, and `REASON` is `validating the restore defaults task`. Hooks and tasks with `@defaults no` do not wait, but no lower task starts before the waiting one. A check without an answer in 10 seconds is sent again. The answer decides:

| `DEFAULTS` | Task runs | `AGENT_SCHEDULER_HOOKS` | `START` of a stopped scheduler | Message |
|---|---|---|---|---|
| names a valid task | start with its steps | Ok | accepted | none |
| names an invalid task: a script error, no sequence built or a step that is not allowed | run without it | Alert, `The restore defaults task 'Defaults' is invalid: step 'capture_batch' is not allowed` | refused, `Start refused: the restore defaults task 'Defaults' is invalid: ...` | `The restore defaults task 'Defaults' is invalid: ...; no defaults are restored` |
| names no task | run without it | Alert, `The restore defaults task 'Defaults' names no task` | refused | while the scheduler runs, `The restore defaults task 'Defaults' names no task; no defaults are restored` |
| names a disabled task, or is empty | run without it | Ok | accepted | none |

Each message is sent once per change. An invalid restore defaults task never marks the other tasks with a script error. A Scripting Agent of an older INDIGO without support for it runs the tasks without it and says `The Scripting Agent '<name>' does not support the restore defaults task, update INDIGO on its host; tasks run without it`; `START` is not refused then.

**Failures.** A step of the restore defaults task that fails ends the task run as a failure, with a message that starts with `Defaults: `. `@retry` and `@preempted` apply as to any failure. A setting whose property the equipment does not have, for example `CCD_MODE` on a camera without modes, is skipped with the message `Defaults: '<property>' is not present on '<device>', skipped`.

**Changes.** An edit takes effect at the next task run; a running task is not affected. A rename updates `DEFAULTS` like a hook item. While `DEFAULTS` names the task, it cannot be deleted: `AGENT_SCHEDULER_DELETE_TASK` turns Alert with `Task 'Defaults' is the restore defaults task, clear it first`.

#### Unsafe conditions

The safety needs the Auxiliary Agent (`indigo_agent_auxiliary`) named in `AGENT_SCHEDULER_AGENTS`, by default the one on the same server as the Scheduler Agent. The scheduler can follow a safety signal, for example from a weather station or a cloud sensor. It reads the light `AGENT_AUX_SAFETY` of the Auxiliary Agent: item `SAFE` Ok means safe, Alert means unsafe, Idle means no information. The scheduler only reads the light.

> **Note:** The Auxiliary Agent computes `AGENT_AUX_SAFETY` from `AUX_WEATHER_SAFETY` of the weather devices selected in its `FILTER_AUX_1_LIST` to `FILTER_AUX_4_LIST`: Alert if any of them reports unsafe, otherwise Ok if at least one reports safe. Until a weather source is selected, and again after every source is lost, the light is Idle, which is no information, and `AGENT_SCHEDULER_SAFETY_MISSING`, below, decides. See the Auxiliary agent section of [PROPERTIES.md](PROPERTIES.md#auxiliary-agent).

When the conditions become unsafe while the scheduler runs, it enters the **unsafe hold** at once:

- The running task is aborted, also an urgent task and a sequence you started by hand. Its `@preempted` key decides what follows, as after an urgent task: with `retry`, the default, the task goes back to `RETRY` without using a retry, and runs again after the hold; with `fail` it becomes `FAILED`.
- A running `STARTUP`, `NIGHT_START`, `IDLE`, `RESUME` or `SAFE` hook is aborted too. A running `SHUTDOWN` or `NIGHT_END` hook finishes, because it puts the equipment away anyway.
- Then the `UNSAFE` hook runs once, for example to park and close the roof.
- During the hold, no task and no other hook starts, except `NIGHT_END` at dawn. `REASON` says `unsafe conditions`.

The hold ends when the conditions have been safe for `SAFE_DELAY` minutes without interruption (default 10). Every unsafe report, even a short one, starts the delay again, so a sensor that flickers does not open the roof. Meanwhile `REASON` says `unsafe hold ends in <n> min`. When the hold ends:

- During a scheduler night with work, the `SAFE` hook runs, for example to open the roof and unpark. Then the tasks continue.
- During the day, or with nothing to do, the `SAFE` hook is skipped. The scheduler goes into standby, so `NIGHT_START` or `RESUME` prepares the equipment when it is needed.

`START` while the conditions are unsafe does not start right away. The state message is `Unsafe conditions, the start waits for safe conditions`, and `STARTUP` runs once the conditions have been safe for `SAFE_DELAY`. `GRACEFUL_STOP` and `ABORT` work during the hold as usual, and run `SHUTDOWN`.

`AGENT_SCHEDULER_SAFETY_MISSING` decides what happens when there is no safety information: no Auxiliary Agent, no `AGENT_AUX_SAFETY`, or an Idle light. `SAFE` (the default) ignores it, so a setup without a safety signal works as before. `UNSAFE` holds the scheduler until a safe signal arrives. Until the first Ok or Alert since the agent was loaded, for example after a server restart while the Auxiliary Agent is still Idle, or when it is loaded later, `UNSAFE` holds `START` without counting the wait as an unsafe report: the wait adds no `SAFE_DELAY` of its own. An unsafe state saved before a restart, or an unsafe report less than `SAFE_DELAY` before it, still delays the start as usual. Without a selected weather source the Auxiliary Agent stays Idle, so `UNSAFE` holds the scheduler until a source is selected and reports safe conditions.

**Example: close on rain.** Add two hooks to the observatory above. `Close` parks the mount and closes the dome, `Open` opens it again:

```js
// @task Close

var sequence = new Sequence(scheduler_task.name);
sequence.park();
sequence.dome_close();
sequence.start();
```

```js
// @task Open

var sequence = new Sequence(scheduler_task.name);
sequence.dome_open();
sequence.unpark();
sequence.start();
```

```
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=close.task"
indigo_prop_tool set_script "Scheduler Agent.AGENT_SCHEDULER_ADD_TASK.TASK=open.task"
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_HOOKS.UNSAFE=Close;SAFE=Open"
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_SETTINGS.SAFE_DELAY=15"
```

Details: [Hook rules](#hook-rules), [Night rules](#night-rules), [Safety rules](#safety-rules).

#### Sky conditions

Safety decides whether the equipment may be used at all. The sky conditions decide which task is worth running: thin clouds, a bright sky or poor seeing can waste a run that is perfectly safe. The scheduler reads them from the same Auxiliary Agent: the cloud level from `AUX_CLOUD`, and the sky brightness and the seeing from `SKY_BRIGHTNESS` and `SEEING` of `AUX_WEATHER`. The Auxiliary Agent combines them from the weather devices selected in it, see the Auxiliary agent section of [PROPERTIES.md](PROPERTIES.md#auxiliary-agent).

Four header keys use them:

- `@transparency photometric`, `clear`, `cirrus` or `any` is the worst sky the task accepts. A level accepts every better one, so `clear` also runs in photometric sky. The default is `clear`.
- `@sky > 20.5` is the darkest sky the task needs, in mag/arcsec² as an SQM reports it.
- `@seeing < 2.5` is the worst seeing the task accepts, in arcseconds. The seeing station reports the seeing at the zenith; for a task with `@target` the scheduler scales it to the airmass of the target, `SEEING × airmass^0.6`, so a low target needs better seeing. Without `@target` the reported value counts as it is.
- `@conditions continue` or `abort` says what happens when a condition fails while the task runs. `continue`, the default, lets the run go on. `abort` stops it like an urgent task would, and `@preempted` decides whether the task is retried or fails; urgent tasks are aborted the same way.

The conditions are checked when the scheduler picks a task, against the readings of that moment, not over the whole run. A task that does not meet them waits, and the reason column says why, for example `transparency: cirrus, task requires clear` or `seeing 3.1" above 2.5"`. A condition counts as met only after it has been met for `CONDITIONS_HOLD` minutes without interruption (default 10), so a passing gap in the clouds does not start a run; until then the reason is `conditions hold <n> min`. The same hold applies before `@conditions abort` stops a run, and a paused run is stopped only after the resume. The night plan assumes that the current conditions last and is made again when they change for longer than the hold.

Missing readings never block a task: without a cloud sensor a missing reading counts as clear, so no task waits for clouds, and a missing sky brightness or seeing passes. A reading that stops arriving, for example when its sensor goes stale (Alert), is used for `CONDITIONS_STALE` more minutes (default 10) and then counts as missing.

> **Note:** Every task defaults to `@transparency clear`. Without a cloud sensor this costs nothing. Once a cloud sensor reports, every task without its own `@transparency` waits while the sky is cirrus or worse. Tasks that should run through thin clouds need `@transparency cirrus` or `any`. A `photometric` task needs a cloud sensor that reports photometric sky; without one it never runs.

The sky conditions never park the mount, close the roof or start the `UNSAFE` hook. Clouds that make observing unsafe are the job of the safety above.

**Example: galaxies only in a clear, dark sky.** A broadband target that needs a clear, dark sky and good seeing, and that stops when clouds come:

```js
// @task M51 LRGB
// @target 13:29:52.7 +47:11:43
// @altitude > 40
// @transparency clear
// @sky > 20.5
// @seeing < 2.5
// @conditions abort
// @preempted retry
```

A narrowband target next to it with `@transparency cirrus` keeps the night busy when thin clouds pass.

The scheduler does not predict the sky brightness of the Moon, so `@sky` alone is only the measured check at the decision. For a task that needs a dark sky, also put `@moon` or `@illumination` on it, so that it is planned around the Moon, and keep `@sky` as the measured check on the night, for example `@moon > 60` or `@illumination < 30` together with `@sky > 20.5`. Without them, a planned `@sky` task waits when the Moon rises and the plan is made again, and when the Moon sets the task is planned only once the sky is dark.

Details: [Sky condition rules](#sky-condition-rules).

### Meridian flips

A German equatorial mount has to flip when a run crosses the meridian. The night plan takes the flips into account.

**Set the flip once, in the `STARTUP` hook.** Use `enable_meridian_flip()` or `disable_meridian_flip()` there, as in the `Startup` and `Setup` examples above. Do not change it in the tasks, because the plan assumes it stays the same all night. While the flip is disabled, no run is expected to flip.

The second argument of `enable_meridian_flip()` is `OFFSET`. It is in hours of hour angle relative to the meridian, from −2 to 2. With 0 the mount flips at the meridian. A positive value flips that many hours after the meridian. A negative value pauses the capture that many hours before the meridian, and the mount flips at the meridian.

**Which runs flip.** A run that starts east of the meridian (negative hour angle) flips if the hour angle of its target reaches `OFFSET` before the run ends. A run that starts west of the meridian does not flip. Under both strategies, the night plan marks a flipping run with the reason `meridian flip`.

**`VISIBILITY` avoids short flips.** Under `VISIBILITY`, a flip costs `VISIBILITY_FLIP_PENALTY` minutes of full-quality imaging, 10 by default. The plan accepts a flip only when avoiding it would lose more full-quality imaging than this. It moves a short run to one side of the meridian. A long run centred on the meridian keeps its flip. Set the penalty to at least the time a flip takes, or to 0 to switch the cost off. `COMPACT` ignores the penalty.

In a simulation of 1000 random nights at 42° N with `OFFSET` 0, the default penalty cut the flips of `VISIBILITY` from 1436 to 269. The quality fell only from 79.6 % to 78.9 %, with the same number of runs. `COMPACT` made 645 flips at 69.7 %.

Details: [Meridian flip rules](#meridian-flip-rules).

### Comets and asteroids

A comet or an asteroid moves against the stars, so the mount must track it a little faster or slower than the stars, and its position changes from night to night.

**With orbital elements.** Give the task the orbit with `@orbit`. Copy the line of the object from the Minor Planet Center files as it is, `MPCORB.DAT` for an asteroid or `CometEls.txt` for a comet:

```js
// @task       12P/Pons-Brooks
// @orbit      0012P         2024 04 21.2225  0.782051  0.954755  199.0392  255.8698   74.1364  20261221   5.0  6.0  12P/Pons-Brooks                                          MPEC 2026-TI5
// @altitude   > 30
// @duration   45

var sequence = new Sequence(scheduler_task.name);
sequence.slew(scheduler_task.ra, scheduler_task.dec);
sequence.set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit);
sequence.capture_batch(30, 60);
sequence.start();
```

The elements can also be written by keyword, as JPL Horizons lists them: `q AU e ecc i deg node deg peri deg T date [epoch date]`, or `a AU e ecc i deg node deg peri deg M deg epoch date`, starting with `q` or `a` and the other pairs in any order, with the angles in the J2000 ecliptic and a date as `YYYY-MM-DD.ddd` (TT) or a Julian date. For example `// @orbit q 0.7820 e 0.9548 i 74.136 node 255.870 peri 199.039 T 2024-04-21.2225`.

The scheduler computes the position of the target from the orbit for every time it plans: the night plan, the altitude, airmass, hour angle, Moon and seeing limits, the score and the runnable nights all follow the target as it moves. At the start of each run it computes the position seen from your site and the rates, and gives them to the body as `scheduler_task.ra`, `dec`, `ra_rate`, `dec_rate` and `rate_unit`, so the same body works on every night without edits. `@orbit` cannot be combined with `@target` or `@motion`.

Elements get old: the planets pull the real orbit away from them. When their epoch is more than 120 days from now, the scheduler sends the message `Task 'NAME': its orbital elements are for YYYY-MM-DD, N days from now; the computed positions may be off, update the elements`. The task still runs; paste a new line from the Minor Planet Center. For an asteroid farther than about 0.05 AU from the Earth, elements up to 60 days from their epoch put it within about 20 arcseconds. Near the Earth its pull bends the path: an asteroid passing at 0.01 AU can be a few arcminutes off, and one passing inside 0.006 AU (about 2.3 times the distance of the Moon) several to tens of arcminutes off, degrees for a grazing pass, unless the epoch of the elements is within hours of the observation; for such a pass use `@target` and `@motion` from an ephemeris for the night. The rates stay constant during a run, so a very fast near-Earth object may drift during a long run; keep such runs short.

**With an ephemeris.** Without elements, get the position and rates for the time of the observation from an ephemeris service such as JPL Horizons or the Minor Planet Center, and put them in the header:

- `@target` is the position, J2000, at the time you plan to observe.
- `@motion` is the motion, `ra_rate dec_rate unit`. Copy the rates as the ephemeris lists them: the RA rate on the sky, dRA·cos(dec) (Horizons calls it `dRA*cosD`), and the Dec rate (`d(DEC)/dt`). The unit is `arcsec/s`, `arcsec/min` or `arcsec/h`. Each rate may be at most 3600 arcsec/s.

```js
// @task       C/2025 A1
// @target     10:25:55.6 +35:07:23
// @motion     45.2 -12.8 arcsec/h
// @window     2026-12-18 19:00 .. 2026-12-18 21:00
// @altitude   > 30
// @duration   45

var sequence = new Sequence(scheduler_task.name);
sequence.slew(scheduler_task.ra, scheduler_task.dec);
sequence.set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit);
sequence.capture_batch(30, 60);
sequence.start();
```

**The body applies the motion.** The scheduler gives the rates to the body as written, as `scheduler_task.ra_rate` and `scheduler_task.dec_rate`, with their unit as `scheduler_task.rate_unit`, and does nothing else with them. Slew to the target first, then call `set_object_motion()` with these three: it converts the rates for the declination the mount points at. For a solver-assisted precise goto use `precise_goto(5, scheduler_task.ra, scheduler_task.dec)` instead of `slew()`, 5 is the exposure in seconds; it slews by itself, so do not use both. Both slew through the Mount Agent, which unparks the mount when it is parked and leaves it tracking after the slew, so the body needs no `unpark()` or `enable_tracking()`. A body that does not call `set_object_motion()` tracks at the selected track rate. `@motion` needs `@target`.

**The track rate.** `set_object_motion()` sets an offset that the mount adds to the selected track rate, and some mounts accept it only with the sidereal rate. The scheduler does not reset `MOUNT_TRACK_RATE` itself. When another task selects a non-sidereal rate, for example the lunar or the solar rate, put `set_track_rate("SIDEREAL")` in the [restore defaults task](#the-restore-defaults-task), so that every task starts at the sidereal rate.

**With an ephemeris, the plan uses `@target` as it is.** The night plan, the altitude, airmass, hour angle, Moon and seeing limits and the slew all use the fixed `@target`; the scheduler does not move it by `@motion`. A fast target leaves that position soon: at 1 arcmin per minute it moves 1° in an hour. Keep the `@window` of a fast target short, an hour or two around the time `@target` is for, and edit `@target`, `@motion` and `@window` from a new ephemeris for every night.

**The offset is cleared between runs.** The scheduler sets the track rate offset of the mount (`MOUNT_TRACK_RATE_OFFSET` of the Mount Agent) to 0 before every task or hook starts and after it ends, also when it fails, is interrupted by an urgent task, the weather or its sky conditions, or is aborted. So the next target never drifts with the motion of the comet. A mount without a track rate offset is left alone; that is no error, but a task that calls `set_object_motion()` fails on it. The body therefore needs no `reset_track_rate_offset()`.

Details: [Header keys](#header-keys), [Tracking moving objects](../indigo_drivers/agent_scripting/library/Sequencer.md#tracking-moving-objects) in the Sequencer manual.

### Where the data goes

By default, the Imager Agent saves the frames of all tasks into the same folder. The scheduler can mark the frames with the task that made them. Before every run, it sets on the Imager Agent:

- the **object name** to the task name, so `%o` in the file name prefix stands for the task;
- the FITS keywords **`SCHTASK`**, **`SCHRUN`** and **`SCHNIGHT`**: the task name, the run ID and the date of the night;
- the FITS keywords **`OBSERVER`**, **`PI_NAME`** and **`PROPID`**, from the header keys `@observer`, `@pi` and `@project`;
- a **folder** of the task's own or of its project, if you ask for it: a subfolder below the folder of the Imager Agent, so the frames can be downloaded and deleted through the Imager Agent like any other.

`SCHNIGHT` is the same date as the `NIGHT` column of the history. It is counted from the mean solar time at the longitude of the site, so it is right also when the server runs in another time zone, for example in UTC at a remote observatory. `%N` in the file name prefix uses the time zone of the server and gives the same date only when that zone matches the site. Use `SCHNIGHT` to match flats and darks with the lights of the same night.

**Switching it on and off.** `AGENT_SCHEDULER_DATA` has four switches. `OBJECT` and `FITS` are on by default. `FOLDER` and `PROJECT` are off. With `FOLDER` on, every task saves into a subfolder named after it. With `PROJECT` on, every task with `@project` saves into a subfolder named after its project; with both on, the task folder is inside the project folder, `<project>/<task>`. The scheduler sets it in `CCD_LOCAL_MODE.SUBDIR` of the Imager Agent, below `DIR`, which it only puts back after the run.

**A common parent folder.** `AGENT_SCHEDULER_DATA_DIR.BASE` puts all task folders under a subfolder of the Imager Agent folder. It may use the placeholders of the file name template, for example a folder per night:

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_DATA_DIR.BASE=scheduler/%-N"
```

With `DIR` = `/data/`, the frames of the task `M31 LRGB` of the night of 20 November 2026 go to `/data/scheduler/2026-11-20/M31 LRGB/`.

**One folder for several tasks.** `@folder` chooses the folder of one task, whether `FOLDER` is on or off:

```
// @task Flats L
// @folder M31
```

Give the lights of M31 the same key, and the lights and the flats share the folder `M31`. `@folder none` saves the frames in the current folder of the Imager Agent, even with `FOLDER` on.

**Observer and project.** To mark the frames of a group or a project, give the task these keys:

```javascript
// @task Lights M31
// @observer Jane Doe
// @pi Prof. Smith
// @project SURVEY-7
```

The frames then carry `OBSERVER = 'Jane Doe'`, `PI_NAME = 'Prof. Smith'` and `PROPID = 'SURVEY-7'`, as long as `FITS` is on. Each key is optional. With `PROJECT` on, the frames of this task also go to the folder `SURVEY-7`, or `SURVEY-7/Lights M31` with `FOLDER` on too. While the [project time accounting](#projects-semesters-and-hours) is on, `@project` also names the project whose hours the task uses: it must then be a known project, otherwise the task does not start.

**What is put back.** After every run, whatever its outcome, the scheduler puts the folder (`DIR`), the subfolder and the object name back as they were when the scheduler was started. It also removes the keywords it set. A task may change these values itself with `sequence.set_object_name()`, `sequence.set_directory()`, `sequence.set_subdirectory()` and `sequence.set_fits_header()`. If the scheduler set any of its values for the run, it also undoes the task's own folder, subfolder and object name, so neither a directory set with `sequence.set_directory()` nor a subfolder set with `sequence.set_subdirectory()` outlives the run. With `OBJECT`, `FITS`, `FOLDER` and `PROJECT` off and no `@folder <name>`, the scheduler sets nothing, so the task's changes stay. Other FITS keywords that the task adds itself stay.

**Choosing a folder in a task.** A task that wants its own folder uses `sequence.set_subdirectory()`, a folder relative to the storage root, for example `sequence.set_subdirectory("targets/%o")` for a folder per object name. The step replaces the folder that `FOLDER`, `PROJECT` or `@folder` gave the task for the rest of the run, and the scheduler puts the subfolder back after the run; the Imager Agent lists the images under the storage root, also in its subfolders, for download. `sequence.set_directory()` changes the storage root itself: the images saved under the previous root drop out of that list, so a `set_directory()` step that changes the root while the scheduler controls the sequencer sends a warning.

**Hooks are different.** A hook run gets no object name and no FITS keywords. It gets a folder only from `@folder <name>` in its own header, inside its project folder when `PROJECT` is on and the hook task has `@project`.

Details: [Data rules](#data-rules).

### Urgent tasks

An urgent task runs before every other task, and it interrupts the running task when it has to. Use it for a short follow-up, such as a supernova or a gamma-ray burst.

There are two ways to make a task urgent:

- **Submit it through `AGENT_SCHEDULER_URGENT_TASK`.** This one-off urgent task is urgent whatever its `@priority`. It runs once, appears in the history and is removed. A server restart loses it. Use this way for a single follow-up, and for programs that receive alerts.
- **Store a task with `@priority urgent`** through `AGENT_SCHEDULER_ADD_TASK`. This stored urgent task stays in the task list, with repeats and retries.

**Example.** Save the follow-up as `sn2026abc.task`:

```js
// @task       SN 2026abc
// @target     13:29:52.7 +47:11:43
// @altitude   > 20
// @duration   30

var sequence = new Sequence(scheduler_task.name);
sequence.precise_goto(5, scheduler_task.ra, scheduler_task.dec);
sequence.select_filter("L");
sequence.capture_batch(10, 60);
sequence.start();
```

Upload it to `AGENT_SCHEDULER_URGENT_TASK` instead of `AGENT_SCHEDULER_ADD_TASK`:

```
indigo_prop_tool set_script -s "Scheduler Agent.AGENT_SCHEDULER_URGENT_TASK.TASK=sn2026abc.task"
```

**What happens next:**

1. The urgent task waits until its own constraints hold for its whole duration. Meanwhile the running task continues.
2. The scheduler interrupts the running task. It aborts the exposure, the slew, the focusing and the guiding, and waits until the agents are idle.
3. The urgent task runs. Its own sequence does the slew and the capture.
4. Normal scheduling continues.

**The interrupted task.** With `@preempted retry`, the default, it runs again later from the beginning, without using one of its retries. With `@preempted fail`, it becomes `FAILED`.

**An urgent task known in advance interrupts nothing.** The scheduler often knows when an urgent task will be able to start: its `@window` opens, its target rises, or the delay of its next repeat or retry ends. It then starts only tasks that end before that time. For example, an urgent task can start at 21:40 and lasts 20 minutes. At 20:40 two tasks of two hours and one of 50 minutes are ready. The 50-minute task runs first, the urgent task starts at 21:40, and the long tasks follow. Without the short task, the scheduler waits until 21:40.

Details: [Urgent task rules](#urgent-task-rules).

### Repeats, retries and the history

A task can run several times, and it can run again after a failure.

```
// @repeat 3 every 60
// @retry  2 after 10
```

- **`@repeat 3 every 60`** runs the task three times. At least 60 minutes pass between the end of one run and the start of the next. Other tasks can run in between. The task is `DONE` after three successful runs.
- **`@retry 2 after 10`** allows two reruns after failures. Each rerun starts at least ten minutes after the failure.

**Runs at a cadence.** `every` alone is a minimum pause: the next run may also come much later, on another night. Add `tolerance` when the runs must follow each other at a steady pace, for example for a light curve or a variable star:

```
// @repeat 3 every 1380 tolerance 60
// @duration 60
```

After a run that ended at E, the next run must start between E + 1380 minutes and an hour later: here three runs of an hour, each starting within an hour of the time the one before started a day earlier. This window is counted from the end of the run before, not from a fixed clock time. A run that started in its window may end after it. A wide tolerance asks for a run some time in the next night, for example `@repeat 2 every 600 tolerance 840`.

- **The whole series must fit.** The first run starts only when every later run has a start in its window at which the constraints of the task hold for the whole run: `@altitude`, `@airmass`, `@ha`, `@moon`, `@illumination`, `@twilight` and `@window`. The dark time comes from `@twilight`. Other tasks, the weather and the project hours are not considered. The scheduler follows the earliest start in each window; later nights are checked on a 30-minute grid, up to `LOOKAHEAD_NIGHTS` nights ahead. Until the series fits, the task waits with the reason `the series does not fit, run 2 cannot start in 07:00-08:00 UTC`.
- **The window is kept free.** A longer task of a lower priority that would still run at the latest start of the window waits with the reason `would run over the window of <task> at HH:MM UTC`; a shorter one that ends in time runs. A task of a higher priority class, an urgent task and a hook run anyway and may make the series miss its window; hooks are mostly safety tasks and may take over even an urgent task. While the window is open, the task is favoured more the closer its latest start comes.
- **A missed window.** A window is missed when its latest start passes without a run, or when a retry would start only after it. The message is `Task '<name>' missed the window of run 2 of 3, 20:10-20:40 UTC, ...` and the history gets a row with the state `MISSED` and the window as its start and end. What follows is set by `missed` after the tolerance:
  - `missed continue`, the default: the series goes on as if the missed run had run at the latest start, and the missed run counts as one of the runs. `RUNS` in the task list counts the successful runs only, the reason column shows `next window 20:10-20:40 UTC, 1 missed`, and after the end of the series `1 missed`, so a task that is `DONE` with `RUNS` `2/3` says why.
  - `missed restart`: the series starts again from its first run. The runs made stay in the history.
  - `missed fail`: the task becomes `FAILED`, and the reason column shows `1 missed`.
- **Retries** inside a series run only while they can still start in the window.
- **A server restart** keeps the window. A window that passed while the server was down is missed when the scheduler agent comes up again.
- **The plan** shows the runs of the series in their windows. `VISIBILITY` moves the series, like any other task, to the times where its target stands best, with every run in its window and the first run only where the whole series fits. It first tries to keep every window, if necessary by moving other runs; only when that costs runs does it miss the windows `COMPACT` would miss. It never plans a run outside its window; in the rare night it cannot arrange that way, it uses the `COMPACT` plan.

While the task waits for the next window, the reason column shows it, for example `next window 20:10-20:40 UTC`; a window of a day or more shows the dates. When another reason applies, for example `no time left tonight`, it is shown instead, followed by the missed count: `no time left tonight, 1 missed`.

All runs of a task, including the repeats, share its retries. In the example, the third failure makes the task `FAILED`. A reset with `AGENT_SCHEDULER_RESET_TASK` gives the retries back.

Every run, including a rerun, executes the whole sequence from the beginning. Frames saved by an interrupted run stay on disk.

**What counts as success.** A run succeeds when its sequence ends in the Ok state, even when it ends early through a checkpoint, which is not recommended, see [Constraints](#constraints). A sequence that ends in the Alert state fails.

**The history.** `AGENT_SCHEDULER_HISTORY` is a text with one row per finished run or event, the newest `AGENT_SCHEDULER_HISTORY_LENGTH` entries (256 by default), oldest first and newest last:

```
2026-11-20 | 2026-11-20T20:02:00Z | 2026-11-20T20:04:10Z | #2.5 | Evening | hook | hook night start | SUCCEEDED | - | - | - | - | -
2026-11-20 | 2026-11-20T20:14:00Z | 2026-11-20T20:44:12Z | #9.1 | SN 2026abc | urgent | urgent | SUCCEEDED | 1/1 | 64% | radec | 03:12:40 +12:06:11 | -
2026-11-20 | 2026-11-20T20:44:12Z | 2026-11-20T22:37:05Z | #3.2 | M31 LRGB | task | normal 60 | SUCCEEDED | 2/2 | 86% | radec | 00:42:44 +41:16:09 | -
2026-11-20 | 2026-11-20T22:37:05Z | 2026-11-20T23:20:40Z | #11.1 | NGC 7000 Ha | task | normal 40 | UNSAFE | 0/1 | 90% | radec | 20:58:47 +44:19:48 | unsafe conditions
2026-11-20 | 2026-11-20T23:20:40Z | 2026-11-21T00:02:11Z | E5 | - | hold | - | ENDED | - | - | - | - | unsafe conditions
```

Each row shows the night, the start and end in UTC, the run ID, the task, the kind, the priority, the result, the successful runs of the repeat, the run quality, the position of the target (`-` without one) and the reason. The rows `E<n>` are periods without task work: the unsafe hold (`hold`) and a stopped scheduler (`stopped`). A failed run usually ends with the failure message of the step that failed. The scheduler also writes every row to a log file, from which it reads the history after a restart. The history shows the newest 256 entries, see `AGENT_SCHEDULER_HISTORY_LENGTH`; the log keeps them all.

**The timeline.** `AGENT_SCHEDULER_TIMELINE` puts the recent history and the night plan into one table, oldest first. It starts with the runs and events of the history that ended within the last 16 hours. Below the newest finished run come the running run and then the planned runs; an event in progress, such as the unsafe hold, stands where it started. A run has the same row there as in the history or the plan; its state says whether it succeeded, runs or is planned. `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW.HOURS` sets how many hours of history it shows: `-1` for all of the history, `0` for none.

Details: [The history](#the-history).

### Projects, semesters and hours

Many observatories do not give the telescope to whoever asks first. A committee, the *time allocation committee*, or the observatory itself shares the observing time among *projects*, as a number of hours for each *semester*. The scheduler can keep the account of these hours: it lets the tasks of a project run while the project has time left, and it charges every successful run to the project.

You do not need any of this to observe for yourself. The accounting is off by default. While it is off, the scheduler runs every task exactly as without the accounting: nothing is held back, charged or balanced, and `@project` only labels the data, with the FITS keyword `PROPID` and, if you ask, a folder, see [Where the data goes](#where-the-data-goes). The semesters, projects and hours can still be edited, so you can prepare everything before you turn the accounting on.

#### What projects and semesters are

- **A project** is a body of observing work that was awarded time: a survey, a monitoring campaign, a student's thesis. It has an ID, usually the one the committee or the observatory gave it, such as `2026B-017`, and a title for people, such as `M31 survey`. A project holds no tasks itself: the tasks name their project.
- **A semester** is a period for which the time is awarded, often half a year. It has a name, such as `2026B`, a start and an end. The scheduler puts the boundaries at local noon, so a night is never split between two semesters. At any moment a semester is *current*, *future* or *ended*. There may be gaps between semesters, in which no semester is current, and the last semester may be *open*, without an end.
- **The hours** of a project are given per semester: 20 hours in `2026B`, 12 hours in `2027A`. A project may have hours in several semesters, or in none yet. Each semester has its own account: hours that are not used in a semester are not carried into the next one.
- **Used, planned and remaining.** *Used* is what the successful runs of the project were charged, plus your corrections. *Remaining* is the hours less the used time; it can become negative, see below. *Planned* is the time of the runs of the project in the current [night plan](#the-night-plan): what the scheduler expects to use tonight, not charged yet.

The pieces fit together like this:

```
semester 2026B, 2026-08-01 to 2027-01-31, local noon to local noon
└── project 2026B-017 "M31 survey", 20h00 in 2026B
    ├── task "M31 LRGB", @project 2026B-017
    │   ├── run #3.1  SUCCEEDED  1h52   charged 1h52
    │   └── run #3.2  FAILED            free
    └── task "M31 Ha", @project 2026B-017
        └── run #8.1  SUCCEEDED  1h08   charged 1h08
    used 3h00, remaining 17h00
```

#### How tasks belong to projects

A task names its project with one header line:

```
// @project 2026B-017
```

A task belongs to one project at most, and a project can have any number of tasks. The name is matched without regard to case, so `2026b-017` works too; the scheduler never changes the task text.

While the accounting is on, a task needs a known project to run:

- A task without `@project` never starts. It is `DEFERRED` with the flag `no project`.
- A task whose `@project` names no known project never starts either, flag `unknown project`. The web page warns about it in the task editor.

This includes calibration and test tasks: give them a project of their own, with hours, or they wait. Hook tasks need no project: they are never held back and never charged. The restore defaults task needs no project of its own either; its steps run at the start of every task run, so their time counts in the run they precede and is charged with it.

#### How the accounting changes scheduling

**It only decides whether a task may start.** While the accounting is on, a task of a project, an urgent task too, may start only when all of these hold:

1. its project is known,
2. a semester is current,
3. the project has hours in that semester,
4. and the remaining time of the project there is above zero.

The first condition that fails gives the task the state `DEFERRED` in the task list, with a flag and a reason, for example `project '2026B-017' hours exhausted in semester '2026B' (-1h00)`. A deferred task is not failed: it keeps its counters and starts again once the conditions hold, at the next decision. Its `@window` still expires as usual.

**The priorities stay the same.** The accounting does not change the constraints, the priority classes, the levels or the score. A project with many hours left does not get ahead of a project with few, and a task is not preferred because its project is behind. To favour the tasks of a project, raise their `@priority`.

**What it does to the choice depends on the strategy.** With `COMPACT` the accounting only removes the deferred tasks; among the tasks that may start, the best one starts as always, see [How the next task is chosen](#how-the-next-task-is-chosen). With `VISIBILITY` the scheduler starts the runs of its night plan, and that plan also keeps to the accounting: it plans the runs of a project only while its remaining time lasts and none that would start after the end of the semester. The planned order and times can therefore differ from a night without the accounting. They are the same when no project runs out of time tonight and the semester lasts beyond the plan.

**The duration need not fit.** Only the start is checked. With 30 minutes left, a task of three hours may start, and when it succeeds the remaining time becomes negative: the project is *exhausted*, and its next task is `DEFERRED`. A running task is never stopped by the accounting.

**What is charged.** When a run succeeds, its run time from start to end without the time it was paused is charged to the project the task had when the run started, in the semester in which it started. Slews, focusing and meridian flips are part of the run, so they are charged too. Failed, interrupted and aborted runs are free, and so are hooks. A run is charged only while the accounting is on at its start and at its end.

**`DEFERRED` and `UNPLANNED`.** `DEFERRED` means that the accounting does not let the task start now; the night plan leaves it out. `UNPLANNED` means that the task may start, but tonight's plan has no room for it. The accounting adds two reasons for that:

- `the hours of project '<id>' in semester '<sem>' are taken by the planned runs`: the plan gives a project only as many runs as its remaining time allows, and the runs the plan chooses first take it. The last of them may run over the remaining time.
- `semester '<sem>' ends at <time>, before the run can start`: the plan plans no run that would start after the end of the current semester.

**The end of a semester.** A run only has to start before the end of the semester, so the last night is used in full; a run still going at the end is charged to the old semester. After the end, the hours of the next semester apply at once. When no run charged to the ended semester is still going, the scheduler writes the balance of each of its projects to the history. In a gap between two semesters the tasks of the projects are `DEFERRED` with `no semester`.

**When only deferred tasks are left,** the scheduler runs its `SHUTDOWN` hook and stops, unless a task waits for the next semester and its project has hours left there. See the warning in [Setting up the accounting](#setting-up-the-accounting).

#### Setting up the accounting

There are three things to set up: the semesters, the projects, and the hours of each project in each semester. Then you turn the accounting on.

**1. Add the semesters.** `AGENT_SCHEDULER_ADD_SEMESTER` with `NAME` `2026B`, `START` `2026-08-01` and `END` `2027-01-31`: the evenings of its first and its last night. The semester runs from local noon before the first night to local noon after the last one, so no night is divided, and a semester with the `START` `2027-02-01` follows without a gap. Local noon is the mean solar noon at the longitude of the site; the agent converts a date to UTC once, when you give it, and shows and saves the UTC time: at 17.11° E this semester is `2026-08-01T10:51:34Z` to `2027-02-01T10:51:33Z`. A site that changes later does not move it. While the site is not known a date alone is refused. You can always give a full UTC time instead, such as `2026-08-01T12:00:00Z`; `START` and `END` are both included. An empty `END` is an open semester. The name is 1 to 32 ASCII letters, digits, dots and dashes, such as `2026B`, `2026.2` or `2027-spring`, and never changes. Semesters may not overlap, gaps are allowed, and only the last one may be open. Each semester gets its own property, `AGENT_SCHEDULER_SEMESTER_2026B`, where `START` and `END` can be changed later; in the property name every `.` of the name is written as `_`, so `2026.2` gives `AGENT_SCHEDULER_SEMESTER_2026_2`. `AGENT_SCHEDULER_CURRENT_SEMESTER` shows the semester that contains now, the time it has left and the next one.

**2. Add the projects.** `AGENT_SCHEDULER_ADD_PROJECT` with `PROJECT` `2026B-017` and `TITLE` `M31 survey`. The project ID is the one the committee gave: 1 to 56 ASCII letters, digits, dots and dashes, and it never changes. The title is only for people. Each project gets its own property, `AGENT_SCHEDULER_PROJECT_2026B-017`, with `TITLE` and one item per semester.

**3. Give the hours.** Set the item of the semester in the project property, in decimal hours: `AGENT_SCHEDULER_PROJECT_2026B-017` with `2026B` `20`. Empty means the project has no hours in that semester. The hours of current, future and ended semesters can all be changed, one item at a time; every change is a row of the history.

**4. Turn the accounting on**, `AGENT_SCHEDULER_ACCOUNTING` `ENABLED`, and give every task its project in the header:

```
// @task M31 LRGB
// @project 2026B-017
```

From now on the rules of [How the accounting changes scheduling](#how-the-accounting-changes-scheduling) apply: a task starts only while its project has time left in the current semester, and each successful run is charged. `AGENT_SCHEDULER_PROJECTS` shows every project for the current semester; `USED` is `RUNS` plus `ADJUSTED`, and `REMAINING` is `HOURS` less `USED`:

```
PROJECT | TITLE | HOURS | RUNS | ADJUSTED | USED | PLANNED | REMAINING | TASKS | STATE
2026B-017 | M31 survey | 20h00 | 3h00 | +0h15 | 3h15 | 2h00 | 16h45 | 4 | active
```

**A worked example.** The project `Comets` has 2 hours in `2026B`, and its task `C/2026 A1` takes 3 hours. The task starts, because the project has time left; the duration need not fit. The run succeeds and is charged 3 hours, so `REMAINING` becomes `-1h00` and the project is `exhausted`; the message `Project 'Comets' hours exhausted in semester '2026B' (-1h00)` says so. The next task of `Comets` is `DEFERRED` with the same reason. When the committee awards one more hour, set `2026B` to `3`: the task still waits, because `REMAINING` must be above 0, here it is exactly `0h00`.

> **Warning:** A deferred task keeps the scheduler running only while it waits for the next semester and its project already has hours in it, see **The end of a semester** below. When no task waits like that and every task left is finished or `DEFERRED`, the scheduler runs its `SHUTDOWN` hook and stops, with the message `All remaining tasks are deferred by accounting, the scheduler stopped`. More hours, a new project or a new semester then start nothing: press `START` again. A `START` before anything has changed starts no task: it runs the `STARTUP` hook, then the `SHUTDOWN` hook, and the scheduler stops again.

**Corrections.** A run lost to a dome fault is refunded with `AGENT_SCHEDULER_ADJUST`: `PROJECT` `Comets`, `HOURS` `-1.5` and a `NOTE` such as `dome fault`; `SEMESTER` empty means the current semester, a name adjusts another one, an ended semester included. The adjustment goes into `ADJUSTED`, it may not make `USED` negative, and every adjustment is a row of the history with the project and the signed time.

**The next semester.** Add it in advance, so the first night of the new semester is not lost: `AGENT_SCHEDULER_ADD_SEMESTER` with `NAME` `2027A`, `START` `2027-02-01` and `END` `2027-07-31`, then give the projects their hours in `2027A`. `COPY_FROM` `2026B` in the same request copies the hours of every project in `2026B` into `2027A`, with nothing used, so only the changes remain to be made. A new project of the next semester is added like any other and gets hours only in `2027A`; its tasks are `DEFERRED` until `2027A` begins. When the last semester is open and you add one after it, the open one ends the second before the new `START`.

**The end of a semester.** When `END` passes, no task of a project starts in that semester any more; the next pass looks at the semester that is current then, so at the boundary the hours of the new semester apply at once. A run only has to start before the end of the semester, so the last night is used in full: a task that is still running at `END` is never stopped, it finishes and is charged to the semester it started in, not to the new one. Then the scheduler writes the balances of the semester to the history: one `balance` row per project with hours in it, for example `project '2026B-017' semester '2026B' ended at 2027-02-01T10:51:33Z: hours 20h00, runs 18h15, adjusted +0h15, used 18h30, remaining 1h30`, and sends `Semester '2026B' ended at 2027-02-01T10:51:33Z, the balances of 12 projects were written`. The balances are written once. While the accounting is off nothing is balanced; when it is turned on, the semesters that ended meanwhile are balanced. To end a semester early, set its `END` to now; the web page does this with End now. If you move the `END` of a balanced semester after now again, it is current again and its balances are written again when it ends.

The night plan shows no run of a project that starts after `END` until the next semester has begun: such a task is `UNPLANNED` with the reason `semester '2026B' ends at 2027-02-01T10:51:33Z, before the run can start`. In a gap between two semesters a task of a project is `DEFERRED` as `no semester`. When its project has hours left in the next semester, the scheduler keeps running and the task can start once that semester is current. Without a next semester, or without hours of the project in it, the task does not keep the scheduler running, see the warning above. So add the next semester and give the projects their hours before the current one ends. A task without hours left in the current semester does not keep the scheduler running either, also when its project has hours in the next one.

**Deleting.** `AGENT_SCHEDULER_DELETE_SEMESTER` removes a semester and the hours of every project in it; a semester that has begun and is not balanced gets its balances first. `AGENT_SCHEDULER_DELETE_PROJECT` removes a project and its hours in every semester, after writing its balances; its tasks become `DEFERRED` as `unknown project`. Clearing the hours of a project in a semester is refused while it used time there: set `0` instead.

While the accounting is on, the task list has a `PROJECT` column and the history the columns `PROJECT` and `CHARGE`. On the [web page](#the-web-page) the Projects tab shows the same: the switch, the current semester with the time it has left, a row per project with its hours, used, planned and remaining time, and a table of the hours of every project in every semester, where you can change them. The chart Tonight names the current semester.

### Starting, stopping and restarting

The scheduler is run by the standard agent properties: `AGENT_START_PROCESS` has the switch `START`, and `AGENT_ABORT_PROCESS` has `ABORT`, `GRACEFUL_STOP` and `ABORT_TASK`:

- **`START`** runs the `STARTUP` hook, then starts scheduling. During a scheduler night with work, `NIGHT_START` runs right after `STARTUP`. While the conditions are unsafe, the start waits for safe conditions, see [Unsafe conditions](#unsafe-conditions).
- **`GRACEFUL_STOP`** lets the running task finish. Then it runs the `SHUTDOWN` hook and stops. When a sequence started by hand or by another client runs, the `SHUTDOWN` hook waits for its end, see [Hook rules](#hook-rules).
- **`ABORT`** aborts the running task at once. Then it runs the `SHUTDOWN` hook and stops. It does not abort a sequence started by hand, the `SHUTDOWN` hook waits for it; a second `ABORT` during that wait stops the scheduler at once without the hook. A stored task becomes `RETRY`, without using a retry. A one-off urgent task is discarded.
- **`ABORT_TASK`** aborts only the running task, and the scheduler goes on with the next one. The task becomes `ABORTED`, keeps its counters and uses no retry, and the scheduler does not start it again until you reset it with `AGENT_SCHEDULER_RESET_TASK` or `RESET_ALL`, which clear the counters, or edit its text, which keeps them. A one-off urgent task stays in the list. A paused scheduler stays paused.

```
indigo_prop_tool set "Scheduler Agent.AGENT_START_PROCESS.START=ON"
indigo_prop_tool set "Scheduler Agent.AGENT_ABORT_PROCESS.GRACEFUL_STOP=ON"
indigo_prop_tool set "Scheduler Agent.AGENT_ABORT_PROCESS.ABORT=ON"
indigo_prop_tool set "Scheduler Agent.AGENT_ABORT_PROCESS.ABORT_TASK=ON"
```

Like the other agents, `AGENT_START_PROCESS` is Busy with `START` on while the scheduler runs, also while a graceful stop waits for the running task and the `SHUTDOWN` hook, or the `SHUTDOWN` hook waits for a sequence of another client. When the scheduler has stopped, `START` is off and the property is Ok, or Alert like `AGENT_SCHEDULER_STATE` after an abort or a failure. While a graceful stop is on its way, `AGENT_ABORT_PROCESS` is Busy with `GRACEFUL_STOP` on; when the scheduler has stopped, `GRACEFUL_STOP` goes off and the property is Ok. `START` during a graceful stop cancels it: `GRACEFUL_STOP` goes off and `AGENT_ABORT_PROCESS` is Ok. `GRACEFUL_STOP` while the scheduler is stopped changes nothing, and so does `GRACEFUL_STOP` while an `ABORT` or the stop after a failed hook is on its way: the scheduler still stops with Alert and the message of that stop. The automatic stop also keeps `START` on until the scheduler has stopped. `AGENT_ABORT_PROCESS` is Busy, with `ABORT` off, from an `ABORT` until the scheduler has stopped, then Ok; an `ABORT` while the scheduler is stopped is Ok at once. After `ABORT_TASK` it is Busy until the task's sequence has stopped, then Ok. `ABORT_TASK` is refused with Alert and a message when no task runs: while the scheduler is stopped, while a hook or a sequence started by hand runs, during the unsafe hold, and while the task is already being stopped, for example by an urgent task. `ABORT` always wins: during an `ABORT_TASK` it aborts the scheduler as usual and the task becomes `RETRY`, during a graceful stop it takes the stop over and `GRACEFUL_STOP` goes off, and `ABORT_TASK` during an `ABORT` changes nothing. `ABORT_TASK` during a graceful stop aborts the task, and the graceful stop goes on with the `SHUTDOWN` hook; `AGENT_ABORT_PROCESS` stays Busy with `GRACEFUL_STOP` on until the scheduler has stopped.

**Pause.** `AGENT_PAUSE_PROCESS.PAUSE_WAIT` pauses the running scheduler, and turning it off resumes it. The property is Busy while the scheduler is paused. It works only while the scheduler is started; while it is stopped, the pause is refused with Alert. The pause is not saved, and every stop clears it.

```
indigo_prop_tool set "Scheduler Agent.AGENT_PAUSE_PROCESS.PAUSE_WAIT=ON"
indigo_prop_tool set "Scheduler Agent.AGENT_PAUSE_PROCESS.PAUSE_WAIT=OFF"
```

- A running task is paused on the Scripting Agent before the next operation of its sequence, and during a batch the Imager Agent pauses too. After the resume the same run continues. `AGENT_SCHEDULER_CURRENT.REASON` and the task's `REASON` show `paused`.
- While paused, no task, urgent task or hook starts, except `UNSAFE`, `NIGHT_END` and `SHUTDOWN`. An urgent task that can run interrupts the paused task after the resume. These three hooks are never paused. The automatic stop waits for the resume.
- The safety still works: an unsafe report aborts a paused task as usual and runs `UNSAFE`. The hold ends only after the resume, so that `SAFE` can run.
- A sequence that ends during the pause, for example aborted on the Scripting Agent, is recorded as usual, and the scheduler stays paused.
- `GRACEFUL_STOP` lets a paused task finish, which needs the resume; with nothing running, `SHUTDOWN` runs and the scheduler stops at once. `ABORT` aborts a paused task as usual. `ABORT_TASK` aborts a paused task and keeps the pause.
- A pause that another client sets directly on the Scripting Agent is not seen by the scheduler.

**The automatic stop.** The scheduler stops by itself, after its `SHUTDOWN` hook, when every task other than a hook task is `DONE`, `FAILED`, `EXPIRED` or `ABORTED`, is disabled, has a script error, is unreachable or is held back by the [project time accounting](#projects-semesters-and-hours) and does not wait for the next semester with hours left in it. With no tasks at all, or only hook tasks, it keeps running, ready for urgent tasks. A task that you add or reset, or hours that let a deferred task start or wait for the next semester, cancel this automatic stop before the shutdown hook starts. Once the scheduler has stopped, new hours or a new semester do not start it again; press `START`.

**Several nights.** Leave the scheduler started, and the unfinished tasks continue the next night.

**A server restart.** The tasks, their states, the settings and the history are kept. The scheduler always starts stopped after a restart. Press `START` again.

**The sequencer while the scheduler runs.** From `START` to the stop the scheduler owns the sequencer of the Scripting Agent: every sequence, also one you start by hand, runs on the agents of `AGENT_SCHEDULER_AGENTS`, see [Agents the scheduler depends on](#agents-the-scheduler-depends-on). `SEQUENCER_RELEASE` of the Scripting Agent releases it by hand. The scheduler then leaves the agents to the tasks until the next `START`; it still uses its configured agents for the abort, the safety, the site and the data.

Details: [What happens when the server restarts](#what-happens-when-the-server-restarts), [Scheduler state](#scheduler-state).

### More examples

A target that must be high, away from a bright Moon, in astronomical darkness:

```js
// @task       NGC 7000 Ha
// @priority   normal 40
// @target     20:59:17 +44:31:44
// @altitude   > 40
// @moon       > 30 width 3
// @twilight   astronomical
// @duration   120

var sequence = new Sequence(scheduler_task.name);
sequence.precise_goto(5, scheduler_task.ra, scheduler_task.dec);
sequence.focus(5);
sequence.start_guiding();
sequence.select_filter("Ha");
sequence.capture_batch(12, 600);
sequence.stop_guiding();
sequence.start();
```

A variable star observed near the meridian, every 30 minutes, ten times:

```js
// @task       SS Cyg
// @priority   high 20
// @target     21:42:42.8 +43:35:10
// @ha         -2 .. 2
// @twilight   nautical
// @window     20:00 .. 04:00
// @repeat     10 every 30
// @retry      3 after 5
// @duration   5

var sequence = new Sequence(scheduler_task.name);
sequence.precise_goto(3, scheduler_task.ra, scheduler_task.dec);
sequence.select_filter("V");
sequence.capture_batch(3, 60);
sequence.start();
```

A task without a target, for calibration frames at dusk:

```js
// @task       Sky flats
// @priority   high 90
// @window     16:30 .. 17:10
// @duration   20

var sequence = new Sequence(scheduler_task.name);
sequence.select_frame_type("Flat");
sequence.select_filter("L");
sequence.capture_batch(20, 1);
sequence.start();
```

## Reference

### Agents the scheduler depends on

The Scheduler Agent (`indigo_agent_scheduler`) works directly with these agents:

| Agent | Driver | Needed | What the scheduler uses it for |
|---|---|---|---|
| Scripting Agent | `indigo_agent_scripting` | always | Runs every task and estimates the durations. The scheduler loads `Sequencer.js` into it when needed, and tells it to abort a sequence. Without it, no task starts and `REASON` is `waiting for the Scripting Agent` |
| Mount Agent | `indigo_agent_mount` | for tasks with `@target` or `@twilight`, and for the night hooks | The site coordinates, from its `GEOGRAPHIC_COORDINATES` property. Without it, or without a site, these tasks wait with `site coordinates unknown`. The night hooks then do not run |
| Guider Agent | `indigo_agent_guider` | optional | The scheduler stops guiding when a task is aborted or interrupted. The sequencer's own abort leaves guiding running |
| Imager Agent and the plate solver agents | `indigo_agent_imager`, `indigo_agent_astrometry`, `indigo_agent_platesolver`, `indigo_agent_astap` | optional | After an abort, the scheduler waits until they are idle. Then it starts the next task. The Imager Agent also gets the object name, the folder and the FITS keywords of a run, see [Where the data goes](#where-the-data-goes) |
| Auxiliary Agent | `indigo_agent_auxiliary` | for the weather, the safety and the sky conditions | The safety, from its `AGENT_AUX_SAFETY` light, and the sky conditions, from `AUX_CLOUD` and `AUX_WEATHER`. Without it there is no safety information, which counts as safe unless `AGENT_SCHEDULER_SAFETY_MISSING` is `UNSAFE`, and the sky counts as clear. See [Unsafe conditions](#unsafe-conditions) and [Sky conditions](#sky-conditions) |

**Which agents.** `AGENT_SCHEDULER_AGENTS` names the agents the scheduler uses, one item per role: `SCRIPTING`, `IMAGER`, `MOUNT`, `GUIDER`, `AUX` and `SOLVER`. The defaults are "Scripting Agent", "Imager Agent", "Mount Agent", "Guider Agent", "Auxiliary Agent" and an empty `SOLVER`, so a setup with the agents on the scheduler's own server needs no change. The setting is saved with the configuration.

- A name is the device name as the Scheduler Agent sees it. An agent of another server keeps its suffix, such as `Imager Agent @ obs2`.
- A name must follow the convention of its role: `Imager Agent` for `IMAGER`, and so on, or an additional instance of the agent such as `Imager Agent #2`, each also with ` @ ...`; the solver is `Astrometry Agent`, `Platesolver Agent` or `ASTAP Agent`, in the same way. Only `SOLVER` may be empty: Sequencer.js then selects the solver automatically. The agent does not have to be on the bus.
- Type the names, or select them: `AGENT_SCHEDULER_SCRIPTING_AGENT_LIST`, `..._IMAGER_AGENT_LIST`, `..._MOUNT_AGENT_LIST`, `..._GUIDER_AGENT_LIST`, `..._AUX_AGENT_LIST` and `..._SOLVER_AGENT_LIST` list the agents of each role on the bus. Selecting one writes its name into `AGENT_SCHEDULER_AGENTS`; `AUTOMATIC` clears `SOLVER`. The configured agent is on; none is on while it is not on the bus.
- The agents cannot be changed while the scheduler runs. Stop it first.

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_AGENTS.IMAGER=Imager Agent @ obs2"
```

The scheduler uses these agents for everything: it runs the tasks on the Scripting Agent, takes the site from the Mount Agent and the safety from the Auxiliary Agent, labels the data on the Imager Agent, aborts the Guider Agent and waits for the Imager, Mount, Guider and solver agents after an abort. The solver it waits for is the configured one, otherwise the one Sequencer.js selected, for example the `ASTAP Agent`.

**A Scripting Agent of another server.** The scripts run on that server, where the agents of the same server have no suffix. The scheduler therefore removes the suffix of the Scripting Agent from the names with the same suffix before it hands them to the sequencer: with `Scripting Agent @ obs2`, `Imager Agent @ obs2` becomes `Imager Agent`. Other names are handed over as they are; the agents must then be reachable under these names from the server of the Scripting Agent.

**The scheduler owns the sequencer.** From `START` to the stop, also while it is idle, in standby or waits for safe conditions, the scheduler is the *owner* of the sequencer of its Scripting Agent. `SEQUENCER_OWNER` of the Scripting Agent shows "Scheduler Agent" and its agents. Every sequence started then, by a task or by hand, runs on these agents; see [Rules for the body](#rules-for-the-body). The scheduler releases the sequencer when it stops, after an abort, when all tasks finished, and when it is unloaded. Two Scheduler Agents of the same name that use one Scripting Agent are not supported.


**Where the site comes from.** The `AGENT_SITE_DATA_SOURCE` property of the Mount Agent decides this.

- With the default, `HOST` ("Use agent coordinates"), you set the site in the Mount Agent itself. The agent also writes it to the selected mount and dome.
- With `MOUNT`, `DOME` or `GPS`, the Mount Agent takes the site from that selected device. A site set directly is then replaced.

The scheduler picks up a new site at its next check, within `IDLE_CHECK_INTERVAL` seconds.

> **Note:** An unconfigured Mount Agent reports latitude 0° and longitude 0°. The scheduler accepts that as a site. `site coordinates unknown` then disappears, but the scheduler computes the sky for the wrong place.

See also: [What you need](#what-you-need).

### Header syntax

- The header is the block of `// @key value` lines at the top of the task.
- Blanks before `//` are allowed.
- Empty `//` lines are allowed inside the header.
- The header ends at the first line that is not a header line. This is a blank line, a code line, or a plain comment such as `// my notes`.
- A `// @key` line after the end of the header belongs to the body and is ignored.
- A header line may be at most 255 bytes long.
- Keys and their words, such as `high` or `astronomical`, are not case-sensitive.
- Each key may appear only once. A repeated key is a header error.
- Only `@task` is required.
- The comparison signs are required: write `@altitude > 30`, not `@altitude 30`.
- `>=` and `<=` are accepted. They mean the same as `>` and `<`.
- The body must not be empty.

See also: [Tasks](#tasks).

### Header keys

| Key | Syntax | Meaning | Default |
|---|---|---|---|
| `@task` | `name` | Name of the task, 1–40 bytes, without `\|`. Unique, not case-sensitive | required |
| `@priority` | `urgent`, `high`, `normal` or `low`, optionally followed by a level 0–100, or `hook` without a level | The priority class and level | `normal 50` |
| `@target` | `ra dec` | J2000 coordinates. RA in hours (`hh:mm:ss.s` or decimal), Dec in degrees (`±dd:mm:ss` or decimal). The target must also be above the horizon. Not with `@orbit` | none |
| `@orbit` | a Minor Planet Center line, or `q AU e ecc i deg node deg peri deg T date [epoch date]`, or `a AU e ecc i deg node deg peri deg M deg epoch date` | The orbit of a comet or an asteroid. The scheduler computes the moving target from it and gives the body its position and rates; it counts as `@target` for every limit. Not with `@target` or `@motion`, see [Comets and asteroids](#comets-and-asteroids) | none |
| `@motion` | `ra_rate dec_rate unit` | The motion of a comet or an asteroid: the RA rate on the sky, dRA·cos(dec), and the Dec rate, each at most 3600 arcsec/s, with the unit `arcsec/s`, `arcsec/min` or `arcsec/h`. Needs `@target`, not with `@orbit`. The body applies it, see [Comets and asteroids](#comets-and-asteroids) | none |
| `@altitude` | `> degrees` | Minimum target altitude, 0–90. The setting `MIN_ALTITUDE` applies when it is higher | off |
| `@airmass` | `< value` | Maximum airmass, 1–100 | off |
| `@ha` | `from .. to` | Allowed hour angle in hours, −12 to +12. When `from` is greater than `to`, the range wraps across 12h | off |
| `@moon` | `> degrees`, optionally `width days` | Minimum distance from the Moon, 0–180°, with a width of 0.5–30 days | off |
| `@illumination` | `< percent` | Maximum Moon illumination, 0–100 | off |
| `@twilight` | `none`, `civil`, `nautical` or `astronomical` | The Sun must be below −6°, −12° or −18°. `none` sets no limit, so the task may also run in daylight | `astronomical` with `@target`, otherwise `none` |
| `@window` | `[start] .. [end]` | Time window in UTC | open |
| `@duration` | `minutes` | Expected length of a run, 1–1440 | estimated |
| `@repeat` | `count`, optionally `every minutes`, then optionally `tolerance minutes` and `missed continue`, `restart` or `fail` | Number of successful runs, 1–10000, with an optional pause of 0–100000 minutes from the end of one run to the start of the next. `tolerance`, 1–100000 minutes, makes it a cadence: the next run must start within that many minutes after the pause. `missed` says what a missed window does, `continue` by default; see [Repeats, retries and the history](#repeats-retries-and-the-history) | `1` |
| `@retry` | `count`, optionally `after minutes` | Number of reruns after failures, 0–100, with an optional delay of 0–100000 minutes | `0` |
| `@preempted` | `retry` or `fail` | What happens to this task when an urgent task, the unsafe hold or its own `@conditions abort` interrupts it | `retry` |
| `@enabled` | `yes` or `no` | A disabled task is kept but never selected. Edit the task to change it; it is the only way to enable or disable a task | `yes` |
| `@defaults` | `yes` or `no` | Whether a run starts with the [restore defaults task](#the-restore-defaults-task), the setter steps of the task named by `DEFAULTS` ("Restore defaults task") of `AGENT_SCHEDULER_HOOKS`. Not for hooks | `yes` |
| `@folder` | `name` or `none` | The folder for the frames of this task, 1–40 bytes, inside the project folder with `PROJECT`. Several tasks may share it. `none` gives the task no folder at all | set by `FOLDER` |
| `@observer` | text | The observer, written as the FITS header `OBSERVER`, 1–56 characters. A quote counts as two | no header |
| `@pi` | text | The principal investigator, written as the FITS header `PI_NAME`. Same rules as `@observer` | no header |
| `@project` | text | The project or proposal identifier, written as the FITS header `PROPID`. Same rules as `@observer`. With `PROJECT` on, it also names the project folder | no header |
| `@transparency` | `photometric`, `clear`, `cirrus` or `any` | The worst cloud level the task accepts, from `AUX_CLOUD` | `clear` |
| `@sky` | `> mag` | The minimum sky brightness in mag/arcsec², 0–25, from `SKY_BRIGHTNESS` of `AUX_WEATHER` | off |
| `@seeing` | `< arcsec` | The maximum seeing in arcseconds, 0–5, from `SEEING` of `AUX_WEATHER`, scaled to the airmass of `@target` | off |
| `@conditions` | `continue` or `abort` | Whether a run goes on or is aborted when a sky condition fails during it | `continue` |

`@altitude`, `@airmass`, `@ha`, `@moon`, `@illumination` and `@motion` need `@target`. A task with `@priority hook` takes none of the constraint keys, `@transparency`, `@sky`, `@seeing` and `@conditions` included.

See also: [Constraints](#constraints), [Priorities](#priorities), [Where the data goes](#where-the-data-goes).

### Constraint rules

- **Whole run.** All constraints must hold from the start of a run until its expected end. The scheduler checks this when the task would start, with the expected duration.
- **Five-minute grid.** The sky constraints are checked every five minutes. A task with a twilight limit, set by `@twilight` or by default with `@target`, may therefore start up to five minutes after it.
- **Horizon.** A task with `@target` needs the target above 0°, even without `@altitude`.
- **Altitude limits.** A task with `@target` needs the target at or above the larger of `MIN_ALTITUDE` and `@altitude`, and at or below `MAX_ALTITUDE`. A task whose target can never meet them is `unreachable`: `MAX_ALTITUDE` is not above `@altitude`, the upper culmination `90° − |latitude − declination|` is below the effective minimum, or the lower culmination `|latitude + declination| − 90°` is above `MAX_ALTITUDE`.
- **Hour angle.** `@ha 22 .. 2` is not valid, because the range is −12 to +12. Write `@ha 10 .. -10` for a range that wraps across 12h.
- **The Moon.** `@moon` and `@illumination` are ignored while the Moon is below the horizon.
- **Moon width.** With `width w`, the required distance is `d / (1 + (t / w)²)`. Here `d` is the distance in the header and `t` the days from full moon.
- **Forecast.** The scheduler computes the sky 48 hours ahead. A run that would have to end later waits with `beyond the forecast`.

**Window rules.**

- Both ends of a window are optional. Both must use the same form: `YYYY-MM-DD HH:MM` or `HH:MM`.
- An absolute window expires when its end has passed. The task becomes `EXPIRED` and never runs again. A running task is not stopped by the expiry.
- A nightly window counts UTC days. `22:00 ..` means from 22:00 until midnight UTC. `.. 03:00` means from midnight until 03:00 UTC.
- For a nightly window across midnight, give both ends, as in `22:00 .. 03:00`.
- The whole run must fit in the window.

See also: [Constraints](#constraints).

### Duration rules

**Sources, in order.** `@duration`, then the measured duration of the last successful run, then the estimate, then 60 minutes.

**The estimate.**

```
duration = exposure time + FRAME_OVERHEAD × frames + Σ (count × duration of each slow step type) + OPERATION_OVERHEAD × operations + fixed waits
```

- Slow steps have their own approximate average durations in `AGENT_SCHEDULER_OPERATION_DURATIONS`, see [Settings](#settings): focusing, precise goto, slew, sync and center, mount park and home, dome slew, park, open and close, guiding calibration, enabling the cooler, a filter change and a rotator move.
- Operations are the other steps that move or start equipment: unpark, dome unpark and guiding start. Each adds `OPERATION_OVERHEAD`. Both overheads are in `AGENT_SCHEDULER_OPERATION_DURATIONS` too.
- A step inside `repeat()` counts once per iteration.
- Three steps have no known length: `wait_until()`, `wait_until_solar_altitude_below()` and `wait_until_target_altitude_above()`. A sequence with one of them cannot be estimated.
- An estimate that gets no answer within ten seconds also fails.
- After a failed estimate, the scheduler uses 60 minutes until the task has run once. A message asks you to set `@duration`.
- A change of `FRAME_OVERHEAD`, `OPERATION_OVERHEAD` or an operation duration does not recompute existing estimates. It applies to the estimates made after it, for example after an upload or an edit.
- The scheduler estimates one task at a time, even while a task runs.
- While the estimate of a task waiting to run is pending, only an urgent task can start. A task waiting to run is enabled, not a hook task, without a script error, and neither running, delayed by `RETRY` or `REPEAT` nor finished.

**The measurement.**

- The scheduler measures every successful run, including meridian flips, autofocus retries and slow downloads.
- An edit resets the measurement. The edited task is a different task that has not run yet, so until its next successful run the duration comes from `@duration` or a new estimate.
- The measurement survives a server restart.

See also: [Task duration](#task-duration).

### Score rules

Within a class, the scheduler compares

```
score = level + SETTING_WEIGHT × setting + ALTITUDE_WEIGHT × altitude + LOOKAHEAD_WEIGHT × lookahead
```

- `level` is 0-100, default 50.
- `setting` is 100 when the task's constraints stop holding now. It falls linearly to 0 for constraints that hold 12 hours or more.
- `altitude` is the target's altitude now in percent of its culmination altitude, at most 100. It is 0 for a task without `@target` and for a target below the horizon.
- `lookahead` is the few runnable nights bonus, 100 divided by the runnable nights left, at least 1, see [Priorities](#priorities). A night is a runnable night when a run of the task's duration can start in it with the Sun below the horizon and all constraints holding over the run. The runnable nights are counted on a 30-minute grid, generously rather than strictly, once an hour, after a change of the site, the altitude limits or `LOOKAHEAD_NIGHTS`, and when a task is uploaded or edited, so they do not slow down the decisions. The nights are the next `LOOKAHEAD_NIGHTS` (default 30), the current one included, each from one local noon to the next. It is 0 for a task without `@target` and while the site is unknown.
- `SETTING_WEIGHT`, `ALTITUDE_WEIGHT` and `LOOKAHEAD_WEIGHT` are 0-4, default 1.

The class is compared first: any `high` task wins over any `normal` task, whatever the scores. Each class also adds 1000 points to the score of the class below: `low` 0, `normal` 1000, `high` 2000. Level and bonuses add up to 1300 points at the highest weights, but the class still decides first.

Edge cases:

- Equal scores: the task with the lower task ID, the older task, wins. The task list is in task ID order, so it is the task higher in the list.
- An urgent task has no score. Urgent tasks start in submission order. A stored urgent task that becomes ready again goes to the end of that order. This happens after a repeat or retry delay, and after a reset with `AGENT_SCHEDULER_RESET_TASK`.
- `@priority hook` takes no level. `@priority hook 50` is a header error.

See also: [Priorities](#priorities).

### Strategy rules

**What `VISIBILITY` keeps.**

- It never plans fewer runs in total than `COMPACT`.
- When it plans again and nothing changed but the time and the runs made, it keeps the plan it made before, with the same start times while they still work, unless a plan with more runs is found. A slightly better quality alone does not move the planned runs, so the next run does not drift while you wait for it. A run that ends 10 seconds or more earlier or later than planned counts as a change: the rest of the night is planned anew from its real end, so the next run starts at once when its target stands best then, and a run that no longer fits tonight is left out by its priority. After you change a task, the settings, the hooks, the site or the meridian flip, it plans anew from the previous plan and takes a better one. To keep its runs, it may drop a run that `COMPACT` would make. It does so only when that run's class is not higher than the lowest class of the kept runs. It never leaves out a run of a higher class or an urgent run.
- It adds the runs `COMPACT` leaves out where they still fit, by the quality they gain, not by priority.
- Every run keeps all its constraints for its whole duration.
- `@repeat … every` keeps its spacing, even when other runs come between two runs of a task. Repeat and retry delays are kept. With `tolerance`, every run starts in its window and the first run only when the whole series fits. It tries to keep every window first, even by moving the runs of other tasks, and misses only the windows `COMPACT` would miss when keeping them would cost runs. A night that cannot be planned that way, which is rare, is planned as by `COMPACT`.
- `@ha` stays the hard limit. The strategy is a preference within it.
- A target that sets early is still placed early, because it stands highest then.
- Urgent tasks never wait. They start at once, even during a wait, and keep their `COMPACT` times in the plan.
- No other run is planned across the start of an urgent task, see [Urgent task rules](#urgent-task-rules).
- Hooks are not blocked. A hook due during a run runs after it. A hook delays the next run by its duration.
- The plan starts at once, like `COMPACT`. A run that follows another run or a hook starts as soon as it ends, so no time is lost between runs. A run that waits for better visibility or a window starts on a whole UTC minute.

**The weights under `VISIBILITY`.** `SETTING_WEIGHT` and `ALTITUDE_WEIGHT` do not move runs. They shape the `COMPACT` plan that `VISIBILITY` starts from. They also rank the tasks whenever the scheduler falls back to `COMPACT`.

`LOOKAHEAD_WEIGHT` also shapes that `COMPACT` plan. In addition, `VISIBILITY` counts the few runnable nights bonus of a task as extra quality of each of its runs. The bonus is the same at every start time, so it does not move runs either. When not all runs fit into the night, it lets the tasks with the fewest runnable nights left in first. It never makes `VISIBILITY` plan fewer runs than `COMPACT`.

**Fallbacks to `COMPACT`.** The scheduler uses the `COMPACT` plan in these cases:

- a new `VISIBILITY` plan is not better than `COMPACT`; a plan kept from before stays unless `COMPACT` has more runs;
- rarely, with `@repeat … tolerance`, no arrangement keeps every run in its window with as many runs as `COMPACT`;
- the night has more than 64 runs, or more than 24 hours lie between the first time a run can start and the end of the plan;
- a planned run cannot start at its time, even after the night is planned again.

In the second case, a message says so once a night: `The night has too many task runs or lasts too long for the VISIBILITY strategy, the COMPACT plan is used`. A plan made during the day counts its time from the first moment a task can run, usually dusk, so it does not get the message; a plan without any task run never does.

**When the plan is made again.** After every run, and after every change: an upload, an edit, an urgent task, a new setting, a new site, a change of `MERIDIAN_FLIP`, the night hooks. While nothing changes, the plan and its times stay. A failed run with `@retry` is planned again after its delay.

**The `IDLE` hook during a wait.** `IDLE` does not start while the next planned run starts within `IDLE_HOOK_DELAY` minutes. When the delay has passed and the next run is still further away, `IDLE` runs. `RESUME` then runs before the planned run.

**Switching.** A change of the strategy never stops a running task.

See also: [Choosing a strategy](#choosing-a-strategy).

### Meridian flip rules

- The scheduler reads `ENABLED` and `OFFSET` from the `MERIDIAN_FLIP` property of the Scripting Agent. `Sequencer.js` publishes it. `enable_meridian_flip()` and `disable_meridian_flip()` set it.
- While `ENABLED` is 0, or the property is missing, no run is expected to flip.
- Every change of `MERIDIAN_FLIP` makes the scheduler plan the night again.
- A run flips when it starts east of the meridian, at a negative hour angle. The hour angle of its target must also reach `OFFSET` before the run ends.
- With a negative `OFFSET`, the capture pauses from that hour angle until the meridian. The flip happens at the meridian.
- Under `VISIBILITY`, a flip costs `VISIBILITY_FLIP_PENALTY` minutes of full-quality imaging. With a negative `OFFSET`, the pause before the meridian is added to the cost.
- Urgent runs keep their start and are not penalised.
- The penalty has no effect under `COMPACT`, and none while the flip is disabled.
- The time a flip takes is not added to the planned run. The measured duration of a task already includes the flips of earlier runs.

See also: [Meridian flips](#meridian-flips).

### Hook rules

| Item | When its task runs | If it fails |
|---|---|---|
| `STARTUP` | On `START`, before the first task | The scheduler stops with Alert. `SHUTDOWN` does not run |
| `SHUTDOWN` | When the scheduler stops: on `GRACEFUL_STOP`, on `ABORT` and on the automatic stop | The scheduler stops with Alert |
| `NIGHT_START` | When a scheduler night with work starts | `SHUTDOWN` runs, and the scheduler stops with Alert |
| `NIGHT_END` | When that scheduler night ends | Only reported |
| `IDLE` | Once, after `IDLE_HOOK_DELAY` minutes without a task start. For example while waiting for clouds, for a target to rise, or for a run planned later by `VISIBILITY` | Only reported |
| `RESUME` | Before a task that starts in standby, after `IDLE` or `NIGHT_END` | `SHUTDOWN` runs, and the scheduler stops with Alert |
| `UNSAFE` | Once per unsafe hold, after everything that ran was aborted | `SHUTDOWN` runs, and the scheduler stops with Alert |
| `SAFE` | When the unsafe hold ends during a scheduler night with work | `SHUTDOWN` runs, and the scheduler stops with Alert |
| `DEFAULTS` | Never by itself: its steps come first in every task run without `@defaults no`, not in hook runs, see [The restore defaults task](#the-restore-defaults-task) | The task run fails with a message that starts with `Defaults: `. `@retry` and `@preempted` apply |

A hook aborted by the unsafe hold is not a failure. Its history entry has the result `UNSAFE`, and the scheduler continues. An aborted `STARTUP` hook runs again after the hold.

**When `SHUTDOWN` does not run.**

- after a failed `STARTUP` hook;
- after a stop timeout;
- when the Scripting Agent or `Sequencer.js` is missing, also when it disappears while the hook waits. A message says that the hook could not run;
- after `ABORT` while the hook waits for another sequence, see below.

**When `SHUTDOWN` waits.** When a sequence started by hand or by another client occupies the Scripting Agent at a stop, or starts just before the hook, `SHUTDOWN` waits for its end. This holds for every stop: `GRACEFUL_STOP`, `ABORT`, the automatic stop and the stop after a failed hook. One message says that the hook waits. Until then the scheduler stays started and starts nothing else, `STATE` is `STOPPING` and `REASON` is `another sequence is running`. The stop does not abort that sequence. When it ends, `SHUTDOWN` runs once, and the scheduler stops with the state and the message of the stop. There is no time limit:

- To run `SHUTDOWN` now, abort the other sequence on the Scripting Agent.
- To stop without `SHUTDOWN`, press `ABORT` while the hook waits. The scheduler stops at once with Alert, and a message says that the hook could not run. The equipment stays as it is. An `ABORT` that began the wait does not count, press it again.
- `START` cancels the stop. The automatic stop is also cancelled by a new task and by the delete of the last task other than a hook task, because an empty list keeps the scheduler running.
- When the conditions become unsafe during the wait or while `SHUTDOWN` is being started, the unsafe hold aborts the other sequence, as always, and `SHUTDOWN` runs as soon as it has stopped. `ABORT` while the hold aborts that sequence does not give `SHUTDOWN` up: it still runs, and the scheduler stops with Alert. `UNSAFE` does not run. A sequence started during the hold is left alone, and `SHUTDOWN` waits for it.

**The `IDLE` wait.** `IDLE` runs once the scheduler has waited `IDLE_HOOK_DELAY` minutes without starting a task. The wait counts from whichever came last: the end of the last task, the end of the last night hook, or `START`. After `START`, it counts from the end of the `STARTUP` hook, if there is one. A pending duration estimate restarts the wait. Under `VISIBILITY`, `IDLE` also waits while the next planned run starts within `IDLE_HOOK_DELAY` minutes. `IDLE` runs once per wait, and not in standby.

**Hook tasks.**

- A hook names its task. When an edit renames the task, every hook item that names it by its old name gets the new name; `AGENT_SCHEDULER_HOOKS` is updated and saved as after any change. The edit of a running hook task renames the items when it takes effect, after the run. An item that names the task by its ID is left as it is.
- A task named in a hook item, by its name or its ID, cannot be deleted. `AGENT_SCHEDULER_DELETE_TASK` turns Alert with a message such as `Task 'Park' is the shutdown and idle hook, clear the hooks first`, and the task and a running hook run are left alone. Clear the hook items first, then delete the task.
- A hook item that names no task, for example after a typo, makes `AGENT_SCHEDULER_HOOKS` Alert with a message such as `The unsafe hook 'Close dome' names no task`; it turns Ok again once every item names a task, for example after you upload the missing task. The value is kept, so you can name a hook before you upload its task. While an item names no task, `START` is refused: `AGENT_START_PROCESS` turns Alert with a message such as `Start refused: the unsafe hook 'Close dome' names no task`, which lists every such hook, and the scheduler does not start. A hook that names a disabled task does not block `START`. A hook changed while the scheduler runs is not refused; if it names no task, it is skipped with a message, such as `The night start hook 'Evening' names no task, skipped`, when it is due.
- One task may serve several hooks, for example `Park` as `SHUTDOWN`, `NIGHT_END` and `IDLE`. The task list shows the first of them, in the order of the `AGENT_SCHEDULER_HOOKS` items.
- When two hooks naming the same task are due one right after the other, the task runs once. An example is `STARTUP` and `NIGHT_START` on `START` during the night.
- A hook task is never scheduled as an ordinary task. Its constraints are ignored.
- The task list shows it with the flag `hook`, for example `#4 | Park | HOOK | hook | hook shutdown | - | - | 0h05 set | - | #4.2 SUCCEEDED | - | -`. The history shows its runs with the kind `hook`, `-` as the repeat and the hook as the priority, for example `hook shutdown`.
- Only the night hooks appear in the night plan in advance. `@duration` sets their length there.
- A hook item takes the task name or the task ID, for example `SHUTDOWN=#4`. The ID keeps naming the task after a rename. Clients and scripts should prefer the ID: an ID never moves to another task, and a task named by a hook cannot be deleted, so an ID item cannot be broken by a rename made at the same time from another client. A name item written while another client renames the task can end up with the old name, naming no task or another task that took that name meanwhile.
- To remove a hook, set its item to an empty value: `indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_HOOKS.IDLE="`. Its task then becomes an ordinary task, unless it has `@priority hook`.

**Disabled hook tasks.** A hook task disabled with `@enabled no` in its header does not run. The scheduler sends a message such as `The idle hook 'Park' is disabled, skipped`, once per idle period. It continues as for a hook that names no task. The night plan leaves the hook out. The task list shows it as, for example for `Park` named as the `SHUTDOWN` and `IDLE` hook, `#4 | Park | DISABLED | disabled,hook | hook shutdown | - | - | 0h05 set | - | #4.2 SUCCEEDED | - | -`: the priority column names the first of its hooks. An edit of the header to `@enabled yes` makes the hook run again from the next occasion. This holds for a task with `@priority hook` too.

**`@priority hook`.** Such a task is a hook task even while no hook names it. It is never scheduled as an ordinary task. Upload it before you name it in `AGENT_SCHEDULER_HOOKS`, so that it does not start at once on a running scheduler.

- It takes no level, and the header does not name the hook role.
- These keys are header errors with it, because a hook never uses them: `@repeat`, `@retry`, `@window`, `@altitude`, `@airmass`, `@ha`, `@moon`, `@illumination`, `@twilight`, `@preempted` and `@defaults`.
- Tasks get the [restore defaults task](#the-restore-defaults-task), hooks do not: a hook that takes images must set the camera settings it needs. The task named by `DEFAULTS` can itself be named as a hook, where it runs as a complete sequence.
- `@enabled`, `@duration`, `@target` and the data keys stay valid. `@enabled no` disables the hook task, see **Disabled hook tasks** above. `@duration` places a night hook in the night plan. Of the data keys, a hook run uses only `@folder <name>`, and `@project` for the project folder above it when `PROJECT` is on.
- A task submitted through `AGENT_SCHEDULER_URGENT_TASK` cannot be a hook.

See also: [Hooks and the night](#hooks-and-the-night).

### Night rules

- `AGENT_SCHEDULER_NIGHT` sets the night limit: `CIVIL` (Sun below −6°), `NAUTICAL` (below −12°, the default) or `ASTRONOMICAL` (below −18°).
- `NIGHT_START_OFFSET` and `NIGHT_END_OFFSET` move the start and the end of the scheduler night by up to 240 minutes. Negative is earlier.
- A scheduler night has work when the night plan has a run in it.
- `START` during the scheduler night runs `STARTUP`, then `NIGHT_START` right away.
- `GRACEFUL_STOP`, `ABORT` and the automatic stop run only `SHUTDOWN`, even at night.
- `NIGHT_END` runs only if `NIGHT_START` ran in the same scheduler night.
- A boundary that passes during a run is handled when the run ends.

**Standby.** The scheduler enters standby when the `IDLE` or `NIGHT_END` hook starts. It assumes that the equipment is put away. In standby, `IDLE` does not run again, and the next task runs `RESUME` first. A successful `NIGHT_START` or `RESUME` ends the standby, and so does a task start. `START` begins without standby.

**No night.** Near the poles the Sun may stay above the night limit for days, or below it. With a night hook set, the scheduler tells you so:

- `The Sun does not go below the night limit within a day, the night hooks do not run`
- `The Sun does not rise above the night limit, the night does not end`

The `NIGHT` item of the night plan then shows `-` for the dusk, or for the dawn, that does not come.

See also: [Hooks and the night](#hooks-and-the-night).

### Safety rules

- The safety is the light of the item `SAFE` of `AGENT_AUX_SAFETY` on the Auxiliary Agent of `AGENT_SCHEDULER_AGENTS`. Ok is safe, Alert is unsafe. Idle, Busy, a missing property and a missing agent are no information, which `AGENT_SCHEDULER_SAFETY_MISSING` treats as safe (`SAFE`, the default) or unsafe (`UNSAFE`). The state of the property itself does not count.
- An unsafe report while the scheduler runs starts the unsafe hold at once. Every task and every hook except `SHUTDOWN`, `NIGHT_END` and `UNSAFE` is aborted, and so is a sequence started by hand that runs at that moment. A sequence that you start by hand during the hold is left alone.
- An aborted task with `@preempted retry` returns to `RETRY` without using a retry and without a retry delay; a one-off urgent task stays in the list and runs after the hold. With `@preempted fail` the task becomes `FAILED`; a one-off urgent task leaves the list and counts in `URGENT_FAILED`. The history result is `UNSAFE` in both cases.
- `UNSAFE` runs once per hold. When it names the task that has just run as `NIGHT_END`, it does not run again.
- During the hold, no task, urgent task or hook starts, except `UNSAFE` and `NIGHT_END` at dawn. A night that starts during the hold waits for its end. The automatic stop waits too.
- The hold ends at the first check after the conditions have been safe for `SAFE_DELAY` minutes. Each unsafe report starts the delay again. With `AGENT_SCHEDULER_SAFETY_MISSING` set to `UNSAFE`, missing information is an unsafe report only after the safety has been Ok or Alert once since the agent was loaded; before that the scheduler only waits for it.
- At the end of the hold, during a scheduler night with work, `SAFE` runs. Otherwise the scheduler continues in standby, and `NIGHT_START` or `RESUME` prepares the equipment when it is needed. Without a known site the whole time counts as night.
- `START` while unsafe, or less than `SAFE_DELAY` after the last unsafe report, waits for safe conditions. `UNSAFE` does not run for it, and `STARTUP` runs at the end of the wait.
- The time of the last unsafe report is kept while the scheduler is stopped and across a server restart. A server that stopped during unsafe conditions counts as unsafe until it starts again.
- `GRACEFUL_STOP`, `ABORT` and the automatic stop work as usual during the hold.
- While the scheduler is paused, the hold still begins, aborts a paused task and runs `UNSAFE`, but it ends only after the resume.

See also: [Unsafe conditions](#unsafe-conditions).

### Sky condition rules

- The readings are `AUX_CLOUD` and `SKY_BRIGHTNESS` and `SEEING` of `AUX_WEATHER` of the Auxiliary Agent of `AGENT_SCHEDULER_AGENTS`. A property in Alert gives no reading; an `AUX_WEATHER` in Alert gives neither the sky brightness nor the seeing.
- A reading that stops arriving keeps its last value for `CONDITIONS_STALE` minutes, then counts as missing. A missing transparency counts as clear, a missing sky brightness or seeing passes.
- The conditions are checked at every decision against the readings of now, after the other constraints, for urgent tasks too. A failure counts at once; a condition that failed counts as met again only after `CONDITIONS_HOLD` minutes without a failure. A task that has met them since the first reading, for example after a restart, needs no hold.
- The night plan assumes that the current readings last for the night: a task whose cloud level or sky brightness fails has no run and is `UNPLANNED`, and a task whose seeing fails runs only where its target stands high enough. The plan is made again when a change has lasted `CONDITIONS_HOLD`.
- With `@conditions abort`, a condition that has failed for `CONDITIONS_HOLD` aborts the run. The history row is `PREEMPTED` with the failed condition as its reason. With `@preempted retry` the task returns to `RETRY` without using a retry, after its `@retry after` delay; a one-off urgent task stays in the list. With `@preempted fail` it becomes `FAILED`; a one-off urgent task leaves the list and counts in `URGENT_FAILED`. While the scheduler is paused, the run is not aborted; the resume aborts it when the condition still fails.
- The readings and the hold are not saved.

See also: [Sky conditions](#sky-conditions).

### Urgent task rules

**What an urgent task does not interrupt.**

- another urgent task;
- a hook run;
- a task the scheduler is letting finish after `GRACEFUL_STOP`;
- anything while the scheduler is paused. It waits for the resume;
- anything while its own duration estimate is pending. The estimate takes a few seconds after the submission.

An urgent task never ignores its own constraints. An urgent target below its `@altitude` waits until it rises. The running task is not touched meanwhile.

**Urgent tasks and project hours.** While the [project time accounting](#projects-semesters-and-hours) is on, an urgent task needs a known project with hours left like any other task. Without them it is accepted, but it is `DEFERRED`: it does not start and interrupts nothing until it may start.

**Keeping the start of an urgent task free.** A task that is not urgent starts only when its expected end is not later than the next start of any urgent task. This rule holds for both strategies, in the night plan and when a task starts.

- The start is the first time from now at which all constraints of the urgent task hold for its whole duration, after its repeat or retry delay. The measured [sky conditions](#sky-conditions) are assumed to stay as they are.
- Only urgent tasks that can run count. A disabled, finished or unreachable task, one with a script error, one deferred by the [project time accounting](#projects-semesters-and-hours), and one whose measured sky conditions fail now keep nothing free.
- A task held back shows `would be interrupted by <urgent task> at HH:MM UTC` in the task list. When no other task can start, `REASON` gives the best of these tasks with the same text.
- There is no safety margin. A run may end exactly when the urgent task starts. A run that takes longer than its expected duration is still interrupted. Give a task a longer `@duration` to be on the safe side.
- With an urgent task that repeats often, only tasks shorter than its `@repeat … every` delay can run between its runs.
- The `IDLE` hook does not run during such a wait while the next planned run starts within `IDLE_HOOK_DELAY` minutes.

An interruption remains possible when the urgent task was not known at the start of the run: you submit or enable it during the run, or its sky conditions become good.

**A sequence started by hand.** When a sequence started outside the scheduler occupies the Scripting Agent, `REASON` is `another sequence is running`. An urgent task that can run aborts that sequence. A sequence that another client starts just when the scheduler starts a task or hook does not become that run: the scheduler says `Task '<name>' not started, another sequence is running` (`Hook '<name>' ...`), the task uses no retry and no run number and gets no history row, and it runs once that sequence ended. At a stop, the `SHUTDOWN` hook waits for the end of such a sequence, see [Hook rules](#hook-rules). The same holds when `ABORT`, the delete of the task or the unsafe hold comes at that moment: the scheduler waits for the Scripting Agent to report before it aborts anything, so `ABORT` and the delete leave the other client's sequence alone.

**One-off urgent tasks.** `@repeat` and `@retry` have no effect. The task leaves the list when its run ends, whatever the result: succeeded, failed or stopped by `ABORT`, which discards it. It also leaves the list when its `@window` expires before it runs, and a server restart loses it. It stays in the list after `ABORT_TASK`, as `ABORTED`, and when the unsafe hold or its `@conditions abort` interrupts it with `@preempted retry`: it then runs again, see [Safety rules](#safety-rules) and [Sky condition rules](#sky-condition-rules). It cannot have `@priority hook`.

**Order.** Urgent tasks start in the order of submission. A stored urgent task that becomes ready again, after a repeat or retry delay or after a reset with `AGENT_SCHEDULER_RESET_TASK`, queues behind the urgent tasks already waiting.

**The interrupted task.** With `@preempted retry`, it runs again from the beginning, after its `@retry` delay if it has one. It does not use one of its retries. The history records the interrupted run as `PREEMPTED`, with the name of the urgent task as the reason.

**Submission while stopped.** The urgent task is accepted and waits. The message `Urgent task queued, but the scheduler is not running` reminds you to start the scheduler.

**Names.** The name of an urgent task must be unique among all tasks.

See also: [Urgent tasks](#urgent-tasks).

### Data rules

`AGENT_SCHEDULER_DATA` decides what the scheduler sets on the Imager Agent for a run:

| Item | Default | Meaning |
|---|---|---|
| `OBJECT` | on | Set the object name (`CCD_LOCAL_MODE.OBJECT`) to the task name |
| `FITS` | on | Set `SCHTASK`, `SCHRUN` and `SCHNIGHT`, and `OBSERVER`, `PI_NAME` and `PROPID` for the tasks that have the keys |
| `FOLDER` | off | Save every task in a subfolder named after it (`CCD_LOCAL_MODE.SUBDIR`) |
| `PROJECT` | off | Save every task with `@project` in a subfolder named after the project; with `FOLDER`, the task folder is inside it |

**FITS keywords.** `SCHTASK` is the task name, in quotes. `SCHRUN` is the run ID `#<task ID>.<run>`, in quotes, for example `'#3.2'`: the run number counts every start of the task, also failed, preempted, aborted and hook runs, so every frame leads to exactly one run. A missed window of `@repeat … tolerance` also takes a run number for its `MISSED` row in the history, without a start and without frames, so the run numbers of a series can have gaps in the frames. It is not `scheduler_task.run`, which counts the successful runs towards `@repeat` and the missed windows of `@repeat … tolerance`. `SCHNIGHT` is the date of the night, as the `NIGHT` column of the history, for example `'2026-11-16'`: the date of the local mean solar time at the site longitude moved back by 12 hours (longitude 0 while the site is not known). `%N` in the file name prefix uses the time zone of the server instead.

**Folders.**

- The folder is `<base>/<folder>` in `CCD_LOCAL_MODE.SUBDIR`, below `DIR` of the Imager Agent. The folder is not set in `DIR`.
- `<folder>` is `<name>` with `FOLDER` only, `<project>` with `PROJECT` only, `<project>/<name>` with both, and none with neither. The name is the task name, or the `@folder` of the task; the project is the `@project` of the task.
- A task without `@project` has no project folder: with both switches on it gets `<name>`, with `PROJECT` only no folder.
- `@folder <name>` gives the task a folder also with `FOLDER` off; with `PROJECT` on and `@project` set it is `<project>/<name>`.
- The Imager Agent lists the files for download and delete only in the folders at most 4 levels below `DIR`. The task or project folder alone is one level, so keep `BASE` at 3 levels or fewer: with `scheduler/%-N` (2 levels) the frames are in `DIR/scheduler/2026-11-20/M31 LRGB/`, 3 levels deep. The project and task folders together are two levels, so keep `BASE` at 2 levels or fewer: `DIR/scheduler/2026-11-20/SURVEY-7/M31 LRGB/` is exactly 4 levels deep. With a deeper `BASE` the frames are saved, but the Imager Agent does not list them.
- The base is `AGENT_SCHEDULER_DATA_DIR.BASE`, a subfolder relative to `DIR`, for example `scheduler` or `scheduler/%-N`. It may use the placeholders of the file name template except `%nS`, `%I` and `%M`, and it may not contain a `.` or `..` folder; such a relative value is refused. When it is empty, the task folders are directly below `DIR`.
- In the task and project folder names, every character that the CCD driver does not allow in a file name is replaced by `_`, and so are `%`, `/` and `\`: a task named `50% M%I` gets the folder `50_ M_I`, a project `A/B` the folder `A_B`. A name `.` or `..` becomes `_`.
- `@folder none` leaves the subfolder of the Imager Agent alone, as with `FOLDER` and `PROJECT` off. `BASE` then does not apply.
- An absolute `BASE`, as earlier versions used, is still accepted when you set it (these checks apply only to a relative one), and it is converted when the next task folder is set: `/data/archive/` with `DIR` `/data/` becomes `archive`, with a message. An absolute `BASE` outside `DIR` still works as before: the scheduler sets the folder in `DIR` and restores `DIR` after the run, and it sends a warning, because the Imager Agent does not list those frames.
- A camera whose driver has no `SUBDIR` gets the folder in `DIR` as before, with a warning.

**Restoring.** After every run, whatever its outcome, the scheduler puts back what it set. It removes `SCHTASK`, `SCHRUN`, `SCHNIGHT` and the keywords from `@observer`, `@pi` and `@project`.

- When the scheduler set any value for the run, it puts `DIR`, the subfolder and the object name back as it found them when it was started. This also undoes a change that the task made itself, for example with `sequence.set_directory()`.
- When it set nothing, it puts nothing back, and the task's own changes stay. The scheduler sets nothing when `OBJECT` and `FITS` are off and the task gets no folder: `FOLDER` is off, `PROJECT` is off or the task has no `@project`, and there is no `@folder <name>`; or the task has `@folder none`. It also sets nothing when the Imager Agent is not loaded or has no `CCD_LOCAL_MODE`.
- FITS keywords that the task adds itself, other than those above, stay.

**Hooks.**

- A hook run sets no object name, no FITS keywords and no folder from `FOLDER` or `PROJECT`.
- Only `@folder <name>` in the header of a hook task gives that hook a folder, `<project>/<name>` when `PROJECT` is on and the hook task has `@project`. The folder and the object name are put back after the hook, as for a task.
- A hook without `@folder`, or with `@folder none`, leaves the folder alone. A folder or object name that it sets stays after the hook.

> **Warning:** A hook may deselect the camera, for example a shutdown hook with `sequence.select_imager_camera("NONE")`. The scheduler cannot put the folder back afterwards. A hook with `@folder <name>` must not deselect or disconnect the camera.

**Limits.**

- Only the agent named "Imager Agent" gets these values. A sequence that works with another imager agent gets none.
- Nothing is set or restored when the Imager Agent is not loaded or has no `CCD_LOCAL_MODE`.
- A change of these settings takes effect at the next run.
- The duration estimate never sets anything.

See also: [Where the data goes](#where-the-data-goes).

### Accounting rules

| Rule | Value |
|---|---|
| Off by default | `AGENT_SCHEDULER_ACCOUNTING` `DISABLED`: everything as without the accounting; semesters, projects and hours can be edited in both modes |
| Semesters | up to 64; a name of 1 to 32 ASCII letters, digits, dots and dashes, not `TITLE` or `PROJECT`; `START` to `END` inclusive, each a UTC time or a date, which is local noon before the first and after the last night; an empty `END` is open; no overlap, gaps allowed, only the last open; the current one contains now |
| Projects | up to 256; an ID of 1 to 56 ASCII letters, digits, dots and dashes; a `TITLE` of up to 127 bytes without `\|`; the project of a task is its `@project`, trimmed, matched without regard to case |
| Property names | `AGENT_SCHEDULER_SEMESTER_<name>` and `AGENT_SCHEDULER_PROJECT_<id>`, each `.` written as `_` |
| Hours | per project and semester, decimal hours 0 to 100000, empty for none; `USED` = `RUNS` + `ADJUSTED`, `REMAINING` = `HOURS` − `USED`; not cleared while `USED` is not 0 |
| A task starts when | it has a known project, a semester is current, the project has hours in it, and `REMAINING` is above 0; the run may end after the `END` of the semester; urgent tasks too, hooks and the restore defaults task always |
| Choice among tasks | the constraints, the class, the level and the score are as without the accounting; `COMPACT` starts the best task that may start; the `VISIBILITY` plan plans a project's runs only while its `REMAINING` lasts and none starting after `END`, so its order and times can differ |
| Overrun | allowed: the duration need not fit into `REMAINING`, which may become negative |
| Charged | a SUCCEEDED run, its time without pauses, to the project it had at its start and the semester it started in, when the accounting is on at its start and at its end; failed, preempted, aborted and unsafe runs and hooks are free |
| Not started | `DEFERRED`, flags `no project`, `unknown project`, `no semester`, `no hours`, `hours exhausted`; not planned, its `@window` still expires; the scheduler stops when only deferred tasks are left, unless one with `no semester` has a project with hours left in the next semester |
| Adjustments | `ADJUST` −100000 to 100000 hours with a `NOTE`, the current semester or a named one, never making `USED` negative |
| End of a semester | the balances in the history once per semester, while the accounting is on, after a run charged to it ends; semesters that ended while it was off are balanced when it is turned on |
| Plans | a project's runs are planned only while its time in the current semester lasts, none starting after its `END`, so none in the next semester |
| Saved | the accounting while on, every semester with its times and whether it is balanced, every project with its title and, per semester, its hours, runs and adjustments |

### Rules for the body

- **Build, then start.** The body runs once on every upload and edit, to estimate the duration. In that pass `sequence.start()` executes nothing; it only adds up the times of the steps. Code outside sequence steps still runs in that pass, so up to `sequence.start()` the body must only build the sequence. It must not change properties, start timers or send messages itself. Everything that acts on the equipment belongs in sequence steps.
- **Set up everything you rely on.** The scheduler does not reset the agents between tasks. A setting made by one task stays for the next one. Set the filter, the binning and other options in every task, or put the setters that every task needs in the [restore defaults task](#the-restore-defaults-task). The scheduler resets only the object name, the folder and the FITS keywords it sets itself, and the track rate offset of the mount, see [Comets and asteroids](#comets-and-asteroids).
- **Capture without a name template.** Use `capture_batch(count, exposure)` and `capture_stream(count, exposure)`. The forms with a name template are not recommended: the template stays set for the following tasks, and the scheduler does not put it back. Set the template once with `set_file_template()`, for example in the [restore defaults task](#the-restore-defaults-task). The scheduler sets the object name to the task name, so `%o` in the template names the task.
- **Leave the meridian flip alone.** Set it once, in the `STARTUP` hook. The night plan assumes that it holds for the whole night.
- **End the sequence in the right state.** A sequence that ends Ok counts as a success. One that ends Alert counts as a failure.
- **No waits, no checkpoints.** Do not use `wait_until()`, `wait_until_solar_altitude_below()` or `wait_until_target_altitude_above()`, and avoid `break_at()`, `break_at_ha()`, `break_if_…()` and `resume_point()`. Put the limits in the header and size the sequence to fit. See [Constraints](#constraints).
- **Name the sequence after the task** with `new Sequence(scheduler_task.name)`.
- **The agents are those of the scheduler.** While the scheduler runs, the agents passed to `start()` and the `select_imager_agent()`, `select_mount_agent()`, `select_guider_agent()` and `select_solver_agent()` steps are ignored. The Scripting Agent sends a warning and the sequence runs on the agents of `AGENT_SCHEDULER_AGENTS`. Configure the agents there instead.

See also: [Tasks](#tasks), [Meridian flips](#meridian-flips).

### Managing tasks

**Task commands.** Each command for one task is its own property. Write the task to its `NAME` item:

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_RESET_TASK.NAME=M31 LRGB"
```

`NAME` takes the task name or the task ID, for example `#3`. A task name never starts with `#`. The command and the task travel in one request, so commands of several clients never mix up their tasks. The agent empties `NAME` after each request. When no task matches, the property turns Alert with the message `Task '<name>' not found`.

| Property | What it does |
|---|---|
| `AGENT_SCHEDULER_RESET_TASK` | Puts the task back among the tasks waiting to run and clears its run and retry counters. Use it to run a `DONE`, `FAILED`, `EXPIRED` or `ABORTED` task again, or to retry a task after a script error. A running task cannot be reset |

To disable or enable a task, edit `@enabled` in its header, see **Editing a task** below. The commands for all tasks are the items of `AGENT_SCHEDULER_TASK_COMMAND`:

| Command | What it does |
|---|---|
| `RESET_ALL` | Resets every task as `AGENT_SCHEDULER_RESET_TASK` does. A running task is left alone, and the message says so. Pending urgent tasks keep their order |
| `DELETE_ALL` | Deletes every stored and urgent task, except the hook tasks. Hook tasks are the tasks named as hooks and the tasks with `@priority hook`. It is accepted only while the scheduler is stopped |

`RESET_ALL` and `DELETE_ALL` carry a `warn_on_set` hint, so INDIGO clients that follow the hint ask for a confirmation first.

> **Warning:** Command-line tools and scripts do not ask for a confirmation. This command deletes the tasks at once:
>
> ```
> indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_TASK_COMMAND.DELETE_ALL=ON"
> ```

**Changing the order.** The task ID decides only when two tasks have the same score: the lower ID, the older task, wins. To prefer a task, raise its `@priority` level, or its class when the level is not enough. With the default weights, the setting and altitude bonuses can outweigh a difference in level.

**Editing a task.** Every stored task has a property `AGENT_SCHEDULER_TASK_<id>` in the group "Tasks", named by its task ID. Its property label is the task name. Its `TASK` item holds the text exactly as you uploaded it. The task ID never changes, also not after a rename or a restart, and it is never given to another task, so you can keep it. To find a task by its name, look at the labels:

```
indigo_prop_tool list -e "Scheduler Agent" | grep -A3 "AGENT_SCHEDULER_TASK_[0-9]"
```

```
Name : Scheduler Agent.AGENT_SCHEDULER_TASK_3 (RW, TEXT_VECTOR)
State: OK
Group: Tasks
Label: M31 LRGB
```

To edit the task, change its file and upload it to that property:

```
indigo_prop_tool set_script -s "Scheduler Agent.AGENT_SCHEDULER_TASK_3.TASK=m31.task"
```

- An edit is checked like an upload. An invalid edit is rejected, and the stored task stays unchanged.
- An edit may rename the task by changing `@task`. The new name must be unique. The task keeps its ID.
- An edit puts an `ABORTED` task back among the tasks waiting to run and keeps the other states and the counters, but resets its measured duration. The edited task is a different task that has not run yet, so until its next successful run its duration comes from `@duration` or a new estimate. To run a finished task again, reset it with `AGENT_SCHEDULER_RESET_TASK`.
- An edit of a running task takes effect when the run ends. Until then the property is Busy. When you abort the task with `ABORT_TASK`, the new text replaces the old one, but the task stays `ABORTED` until you edit it again or reset it.
- To disable a task, set `@enabled no` in its header; `@enabled yes` enables it again. There is no command for it, and the scheduler never changes the text itself. This is an ordinary edit: the state becomes what any edit gives (an `ABORTED` task waits to run again, the other states and the counters stay), and the edit of a running task waits until the run ends. A disabled task is never selected or planned, and a hook that names it is skipped, also when it has `@priority hook`.
- The state of the property shows the check of the text: Busy from the upload, the restore from the configuration and every accepted edit until the duration estimate of the text arrives, then Ok, or Alert with the message `Task '<name>' has a script error: ...` when the body has an error. A reset of a task with a script error makes it Busy again until the new estimate. While no Scripting Agent is present the property stays Busy; an estimate that times out leaves it Ok.

Keep your task files, which are the easiest copy to edit. `indigo_prop_tool get` prints only the first 80 characters of a long text; with `-f` it prints the whole text, for example `indigo_prop_tool get -f "Scheduler Agent.AGENT_SCHEDULER_TASK_3.TASK" > m31.task`. An INDIGO client shows the full text too.

**Deleting a task.** This deletes a stored task or a pending urgent task:

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_DELETE_TASK.NAME=M31 LRGB"
```

`NAME` may also be the task ID, for example `#3`. A running task is aborted first. The history records the run as `ABORTED`, with the reason `deleted`. The history entries of a deleted task are kept.

A task named in an item of `AGENT_SCHEDULER_HOOKS` is not deleted: the request turns Alert with a message such as `Task 'Startup' is the startup hook, clear the hook first`. Set the hook item to an empty value or to another task first. A task with `@priority hook` that no hook item names can be deleted. See [Hook rules](#hook-rules).

**Upload limits.** At most 1024 tasks, counting hook tasks and pending urgent tasks. A client that connects receives the text of every stored task, so a full table of large tasks makes the connection slower. At most 16 KiB of text per task. Task names of at most 40 bytes, unique among all tasks, not starting with `#`. The body must not be empty.

See also: [Tasks](#tasks).

### Settings

`AGENT_SCHEDULER_SETTINGS`:

| Item | Unit | Default | Range | Meaning |
|---|---|---|---|---|
| `IDLE_CHECK_INTERVAL` | s | 30 | 1–3600 | How often the scheduler checks the constraints while it waits, and checks for urgent tasks while a task runs |
| `IDLE_HOOK_DELAY` | min | 30 | 0–1440 | Wait without a task start before the `IDLE` hook runs |
| `STOP_TIMEOUT` | s | 60 | 1–3600 | Time allowed for an aborted sequence and its agents to stop, and for the Scripting Agent to report a run stopped while it is starting |
| `START_TIMEOUT` | s | 10 | 1–600 | Time allowed for the Scripting Agent to report that the sequence of a started task began |
| `SETTING_WEIGHT` | — | 1 | 0–4 | How strongly tasks whose constraints end soon are preferred within a class. Under `VISIBILITY`, only for the `COMPACT` plan that `VISIBILITY` starts from, and for the fallbacks |
| `ALTITUDE_WEIGHT` | — | 1 | 0–4 | How strongly targets near their culmination are preferred within a class. Under `VISIBILITY`, only for the `COMPACT` plan that `VISIBILITY` starts from, and for the fallbacks |
| `VISIBILITY_FLIP_PENALTY` | min | 10 | 0–120 | `VISIBILITY` only: the minutes of full-quality imaging you give up to avoid one meridian flip. 0 switches the cost off. Ignored while the flip is disabled |
| `NIGHT_START_OFFSET` | min | 0 | −240–240 | Shift of the start of the scheduler night. Negative is earlier |
| `NIGHT_END_OFFSET` | min | 0 | −240–240 | Shift of the end of the scheduler night. Negative is earlier |
| `SAFE_DELAY` | min | 10 | 0–1440 | How long the conditions must be safe without interruption before the unsafe hold ends or a waiting `START` begins. Steps of 0.1 |
| `MIN_ALTITUDE` | ° | 20 | 0–90 | The lowest altitude of every task with `@target`. A higher `@altitude` of a task wins. See [Constraints](#constraints) |
| `MAX_ALTITUDE` | ° | 90 | 0–90 | The highest altitude of every task with `@target`. 90 is no ceiling |
| `LOOKAHEAD_WEIGHT` | — | 1 | 0–4 | How strongly tasks with few runnable nights left are preferred within their priority class. Under `VISIBILITY`, it also decides which runs go into the night when not all fit. 0 switches it off |
| `LOOKAHEAD_NIGHTS` | nights | 30 | 1–60 | How many coming nights, tonight included, are checked to count a task's runnable nights |
| `CONDITIONS_HOLD` | min | 10 | 0–60 | How long a sky condition must be met without interruption before it counts, and how long it must fail before `@conditions abort` stops a run. Steps of 0.1. See [Sky conditions](#sky-conditions) |
| `CONDITIONS_STALE` | min | 10 | 1–120 | How long a reading that stops arriving is still used before it counts as missing |

A change with `MIN_ALTITUDE` at or above `MAX_ALTITUDE` is rejected with Alert and a message, and the settings keep their old values.

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_SETTINGS.IDLE_CHECK_INTERVAL=10;IDLE_HOOK_DELAY=20"
```

`AGENT_SCHEDULER_OPERATION_DURATIONS` holds the approximate average duration of each slow step for the duration estimate, in seconds, 0–3600, and the two overheads of the estimate. The scheduler does not learn them from the runs; set them to what your equipment takes. They are saved with the configuration.

| Item | Default (s) | Step |
|---|---|---|
| `FOCUS` | 180 | `focus()`, `focus_ignore_failure()` |
| `PRECISE_GOTO` | 70 | `precise_goto()` |
| `SLEW` | 60 | `slew()` |
| `SYNC_CENTER` | 30 | `sync_center()` |
| `PARK` | 80 | `park()` of the mount |
| `HOME` | 80 | `home()` of the mount |
| `DOME_SLEW` | 180 | `dome_slew()` |
| `DOME_PARK` | 180 | `dome_park()` |
| `DOME_OPEN` | 60 | `dome_open()` |
| `DOME_CLOSE` | 60 | `dome_close()` |
| `CALIBRATE_GUIDING` | 180 | `calibrate_guiding()` |
| `COOLER` | 300 | `enable_cooler()` |
| `FILTER_CHANGE` | 5 | `select_filter()` |
| `ROTATOR_GOTO` | 60 | `set_rotator_angle()` |
| `FRAME_OVERHEAD` | 1 | Time added per frame, for download, saving and dithering, 0–600 |
| `OPERATION_OVERHEAD` | 1 | Time added per unpark, dome unpark or guiding start |

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_OPERATION_DURATIONS.FOCUS=240;SLEW=90"
```

The scheduler saves its configuration and restores it when the server starts. This covers the agents of `AGENT_SCHEDULER_AGENTS`, the tasks with their task IDs, states and counters, the settings, the strategy, the data settings, the hooks, the night limit, `AGENT_SCHEDULER_SAFETY_MISSING`, the history length, the history window of the timeline, the next free task and event IDs, the urgent counters and the time of the last unsafe report. The history itself is kept in its own log file, see [The history](#the-history).

### Scheduler state

`AGENT_SCHEDULER_STATE` tells you whether the scheduler runs. Its property state means:

| Property state | Meaning |
|---|---|
| Idle | Not started since the server started |
| Busy | Running, also during the unsafe hold and while `START` waits for safe conditions |
| Ok | Stopped, after `GRACEFUL_STOP`, after all tasks finished or when only finished and deferred tasks are left |
| Alert | Stopped after `ABORT`, even when `ABORT` is pressed while stopped. Also after a failed `STARTUP`, `NIGHT_START`, `RESUME`, `UNSAFE`, `SAFE` or `SHUTDOWN` hook, or after a stop timeout |

Its items count the tasks:

| Item | Counts |
|---|---|
| `DONE` | Tasks of the list that finished, including stored urgent tasks |
| `FAILED` | Tasks of the list that failed or expired |
| `URGENT_DONE` | One-off urgent tasks that succeeded |
| `URGENT_FAILED` | One-off urgent tasks that failed or expired |
| `TOTAL` | All entries of the task list, including hook tasks and pending urgent tasks |

- A one-off urgent task leaves the task list when it ends. It is therefore counted in `URGENT_DONE` or `URGENT_FAILED`.
- A deleted or aborted one-off urgent task is not counted.
- The urgent counters survive restarts. Clearing the history resets them.

`AGENT_SCHEDULER_CURRENT` says what happens now:

| Item | Meaning |
|---|---|
| `CURRENT` | The run in progress, its run ID and the task or hook name, for example `#12.2 Orion Nebula`; empty when none runs |
| `REASON` | Why nothing runs now. When the tasks only wait for their constraints, or `VISIBILITY` waits for a better time, it names the next planned run and its start time, or says `no task can run tonight`; why each task waits is in the task list |
| `STATE` | What the scheduler does now, one fixed value from the table below, for clients that should not read the free text of `REASON` |

`STATE` is the first of these values that applies:

| `STATE` | Meaning |
|---|---|
| `IDLE` | The scheduler is not started: stopped, aborted or never started |
| `STOPPING` | The scheduler stops (`GRACEFUL_STOP`, `ABORT` or after all tasks finished) and waits for the running task, runs the `SHUTDOWN` hook or waits with it for the end of a sequence of another client, or a running sequence is being stopped, by `ABORT`, `ABORT_TASK`, an urgent task, the unsafe hold or the delete of the running task |
| `PAUSED` | `AGENT_PAUSE_PROCESS` pauses the scheduler |
| `STARTING` | A task or hook is being started, or the start waits for the Scripting Agent or for `Sequencer.js` to load |
| `RUNNING` | A task or an urgent task runs |
| `HOOK` | A hook task runs |
| `UNSAFE_HOLD` | The unsafe hold, also a `START` waiting for safe conditions, and nothing runs |
| `STANDBY` | Started, nothing runs and the equipment is in [standby](#hook-rules): after the `IDLE` or `NIGHT_END` hook, or after an unsafe hold that ended without the `SAFE` hook |
| `WAITING` | Started and nothing runs otherwise: no task is ready, a planned run waits for its time, another sequence is running, a duration is being estimated |

`AGENT_SCHEDULER_TASK_PROGRESS` says how far the running task or hook has come. Its one item, `PROGRESS`, is the time since the run started, without the time the scheduler was paused, as a whole percentage of the run's expected duration, the `DURATION` of the task list. It is Busy while a run is in progress and Ok with 0 when nothing runs, and it is updated only when the percentage changes.

The progress is only as good as the task's duration estimate or measurement: it compares the time since the start with the expected duration and does not follow the steps of the sequence. With `@duration` or the measured duration of an earlier run it is close, with an estimate it is as good as the estimate, and with the default of 60 min it is only a rough guide. A run that takes longer than expected stays at 99 % until it ends.

```
indigo_prop_tool get_state "Scheduler Agent.AGENT_SCHEDULER_STATE"
indigo_prop_tool get "Scheduler Agent.AGENT_SCHEDULER_STATE.DONE;FAILED;URGENT_DONE;URGENT_FAILED;TOTAL"
indigo_prop_tool get "Scheduler Agent.AGENT_SCHEDULER_CURRENT.CURRENT;REASON;STATE"
indigo_prop_tool get "Scheduler Agent.AGENT_SCHEDULER_TASK_PROGRESS.PROGRESS"
```

See also: [Starting, stopping and restarting](#starting-stopping-and-restarting).

### Views

The task list `AGENT_SCHEDULER_TASKS`, the night plan `AGENT_SCHEDULER_PLAN`, the timeline `AGENT_SCHEDULER_TIMELINE` and the history `AGENT_SCHEDULER_HISTORY` are read-only text properties meant to be parsed by clients. They are text tables:

- The item `HEADER` names the columns, joined by ` | `: space, pipe, space. A row has as many columns, joined the same way, always in the order of `HEADER`. Find a column by its name in `HEADER`: new columns are only ever added before the last one.
- An empty column is `-`.
- The only free text, `REASON`, is always the last column. It may contain ` | `: split a row into as many columns as `HEADER` has, and let the last column take the rest. A reason is at most 511 bytes.
- Times are UTC, `YYYY-MM-DDTHH:MM:SSZ`; a night is the date of its evening, `YYYY-MM-DD`. The separators, placeholders, fixed words and times are ASCII. Names and reasons are UTF-8 text.
- Task names cannot contain `|`. A task with such a name in its `@task` line has a header error.
- The plan, the timeline and the history share one row format, so one parser reads all three, and a run has the same row in each of them. Their rows are the lines of their item `ENTRIES`, separated by a line feed, with none after the last.
- The scheduler builds the views together at the end of each of its checks, so they never contradict each other. The task list is defined again only when a task is added or deleted; the plan, the timeline and the history are only updated.

| View | Rows | Columns |
|---|---|---|
| task list | one item per task, named by its task ID | `ID \| NAME \| STATE \| FLAGS \| PRIORITY \| RUNS \| RETRIES \| DURATION \| NEXT \| LAST \| TARGET_TYPE \| REASON` |
| night plan | `ENTRIES`: the running run, then the planned runs | `NIGHT \| START \| END \| ID \| NAME \| KIND \| PRIORITY \| STATE \| REPEAT \| QUALITY \| TARGET_TYPE \| TARGET \| REASON` |
| timeline | `ENTRIES`: the finished runs and events of the window, the active event, the running run and the planned runs, oldest first, in start order: the running run and the planned runs follow below the newest finished run | the row format of the night plan |
| history | `ENTRIES`: the newest `AGENT_SCHEDULER_HISTORY_LENGTH` finished runs and events, oldest first, newest last | the row format of the night plan |

While the [project time accounting](#projects-semesters-and-hours) is on, two views have more columns, always before `REASON`: the task list has `PROJECT`, and the history has `PROJECT` and `CHARGE`. The night plan and the timeline keep their columns. The `HEADER` items change with the switch, so read them again when they change. The projects themselves are in `AGENT_SCHEDULER_PROJECTS`, one item per project, see [Projects, semesters and hours](#projects-semesters-and-hours).

### The task list

`AGENT_SCHEDULER_TASKS` has the item `HEADER`, then one item per task, in task ID order, named by the task ID and labelled `#<id>`. Each holds the row of its task:

```
ID | NAME | STATE | FLAGS | PRIORITY | RUNS | RETRIES | DURATION | NEXT | LAST | TARGET_TYPE | REASON
#3 | M31 LRGB | PLANNED | - | normal 60 | 1/2 | 1 | 1h52 measured | 2026-11-20T20:44:00Z | #3.1 SUCCEEDED | radec | -
#4 | Park | HOOK | hook | hook shutdown | - | - | 0h05 set | - | #4.2 SUCCEEDED | - | -
#7 | M42 | UNPLANNED | unplanned | normal 50 | 0/1 | 0 | 1h00 set | - | - | radec | target below the altitude limit
#9 | SN 2026abc | RUNNING | - | urgent | 0/1 | 0 | 0h30 set | - | - | radec | -
#12 | Orion Nebula | PLANNED | - | high 50 | 0/1 | 0 | 0h31 estimated | 2026-11-21T01:10:00Z | #12.1 UNSAFE | radec | target below the altitude limit
#15 | NGC 253 | UNREACHABLE | unreachable | normal 50 | 0/1 | 0 | 1h00 set | - | - | radec | culminates at 16.7°, below the minimum altitude 20°
```

The examples of the night of 2026-11-20 in this guide are snapshots taken at different moments: the example in [The night plan](#the-night-plan) was taken before SN 2026abc started, this task list while it runs.

- **ID.** The task ID, `#<id>`.
- **State.** The state of the task, see the table below. A task waiting to run shows whether the night plan runs it, or what keeps it from running; the other states are the states of the scheduler's state machine.
- **Flags.** The conditions of a task that are not states, mostly what keeps it from running, separated by commas without a space (`disabled,hook`), `-` for none: `disabled`, `script error`, `unreachable`, `hook`, `unplanned`, the flags of the [project time accounting](#projects-semesters-and-hours) and `no defaults`, see the table below.
- **Priority.** `urgent`, or the class and level such as `normal 60`. A task that serves as a hook shows its hook: `hook startup`, `hook shutdown`, `hook night start`, `hook night end`, `hook idle`, `hook resume`, `hook unsafe` or `hook safe`. A task with `@priority hook` that no hook names shows `hook`.
- **Runs.** `<done>/<repeat>`, `-` for a hook.
- **Retries.** The retries left, `-` for a hook.
- **Duration.** Hours and minutes, followed by the source: `set`, `measured`, `estimated` or `default`.
- **Next.** The planned start of the next run of the task, from the night plan, `-` when the plan has none.
- **Last.** The run ID and the result of the latest finished run in the history, `-` when there is none. Only the runs that `AGENT_SCHEDULER_HISTORY` still shows count, so a task whose last run has left the history shows `-`.
- **Target type.** What the target of the task is given by: `radec` for `@target`, with or without `@motion`, `orbit` for the orbital elements of `@orbit`. It is `-` for a task without a target and for a hook, also one with a target.
- **Project.** Only while the [project time accounting](#projects-semesters-and-hours) is on: the `@project` of the task, with every `|` shown as `/`, `-` for a task without one and for a hook.
- **Reason.** Why the task will not run: for an `unplanned` task the reason of the night plan, see [Reasons](#reasons), or `no time left tonight` for a task that finds no room after the planned runs, or `would be interrupted by <urgent task> at HH:MM UTC` for a task that fits nowhere between the urgent runs, or `the plan holds at most 256 runs` for a task that could still start after the plan was cut off by its limit of 256 runs, or, with the [project time accounting](#projects-semesters-and-hours) on, `the hours of project '<id>' in semester '<sem>' are taken by the planned runs` or `semester '<sem>' ends at <ISO>, before the run can start`, the latter followed by `; semester '<next>' starts at <ISO>` when a semester follows; for a `DEFERRED` task the reason of the accounting, see [Reasons](#reasons); for an `unreachable` task the reason of its `can never run` message; for a task whose constraints do not hold now, `PLANNED` or `QUEUED`, the first constraint that fails for its run from now, see [Reasons](#reasons). A sky constraint that holds now but fails before the run would end gets ` before the end of the run`, for example `target below the horizon before the end of the run` for a target that sets during the run. The running task shows `paused` while the scheduler is paused. It is `-` for every other task, a disabled task, a task with a script error and a hook included.
- **A snapshot.** `PLANNED`, `UNPLANNED` and `NEXT` come from the latest night plan. The reason of a task whose constraints do not hold now comes from the last check of the scheduler: at every decision, and at every check of the night plan, every `IDLE_CHECK_INTERVAL` seconds, also while a task runs or the scheduler is stopped.
- **Property state.** Alert while a task is `FAILED` or `EXPIRED`, has a script error or is unreachable; Busy while a task or a hook runs; Ok otherwise.

A task waiting to run shows the first of `DISABLED`, `ERROR`, `UNREACHABLE`, `HOOK`, `DEFERRED`, `PLANNED`, `UNPLANNED` and `QUEUED` that applies. The flags remain in the `FLAGS` column.

| State | Meaning |
|---|---|
| `DISABLED` | Waiting to run, but `@enabled no` in the header |
| `ERROR` | Waiting to run, but the body has a script error. Fix it with an edit |
| `UNREACHABLE` | Waiting to run, but the target can never stand within the altitude limits. The reason column gives the numbers |
| `HOOK` | A hook task. It runs only as a hook |
| `DEFERRED` | Waiting to run, but the [project time accounting](#projects-semesters-and-hours) does not let it start. The flag and the reason column say why |
| `PLANNED` | The night plan has a run of it, at the time in the `NEXT` column. When its constraints do not hold now, the reason column says why |
| `UNPLANNED` | It could run, but the night plan has no run of it. The reason column says why |
| `QUEUED` | Waiting to run, before a night plan has taken it |
| `RUNNING` | Its sequence is executing |
| `RETRY` | Failed or interrupted. It will run again after the retry delay |
| `REPEAT` | Completed a run. More runs follow after the repeat interval |
| `DONE` | All runs completed |
| `FAILED` | Failed with no retries left, or interrupted by an urgent task or the unsafe hold with `@preempted fail` |
| `EXPIRED` | The end of its `@window` passed before it completed |
| `ABORTED` | Aborted with `ABORT_TASK`. It does not run again until you reset or edit it |

| Flag | Meaning |
|---|---|
| `disabled` | `@enabled no` in the header. A disabled hook task has it too, with its hook in the priority column |
| `script error` | The body has an error. Fix it with an edit |
| `unreachable` | The target can never stand within the altitude limits. The reason column gives the numbers. Change the limits or the task. A hook task never has it |
| `hook` | The task is named in `AGENT_SCHEDULER_HOOKS` or has `@priority hook`. Its state is not tracked |
| `unplanned` | It could run, but the night plan has no run of it before its end. The reason column says why. The scheduler selects the task as before when it can run |
| `no project` | The accounting is on and the task has no `@project` |
| `unknown project` | The project of the task is not known |
| `no semester` | No semester is current |
| `no hours` | The project has no hours in the current semester |
| `hours exhausted` | The project has no time left in the current semester |
| `no defaults` | `@defaults no` in the header: its runs start without the steps of the [restore defaults task](#the-restore-defaults-task). It does not keep the task from running. A hook task never has it |

A task has at most one of `unplanned` and the five flags of the accounting, `no project` to `hours exhausted`; these five only while the accounting is on. A task in `RETRY` or `REPEAT` keeps that state and can have such a flag too: it does not start while it has it.

### Night plan items

`AGENT_SCHEDULER_PLAN` has the items `HEADER`, `NIGHT` and `ENTRIES`. `NIGHT` is the night of the plan, `2026-11-20 | dusk 2026-11-20T16:41:18Z | dawn 2026-11-21T03:46:05Z | plan end 2026-11-21T05:23:46Z`: its date, the start and the end of the scheduler night at the night limit (`-` when there is no such night) and the end of the plan. `ENTRIES` has the rows in the row format of [The history](#the-history).

- **States.** `RUNNING` marks the running task or hook, the first row. `PLANNED` marks a planned run.
- **Run IDs.** A planned run has the run ID it will get if it is the next run of its task to start. When the plan changes, the number goes to whichever run of the task starts next.
- **Repeat and quality.** `REPEAT` is the successful runs of the repeat before the run, `QUALITY` the expected quality, see [The history](#the-history).
- **Target.** `TARGET_TYPE` is `radec` for a task with `@target`, `orbit` for one with `@orbit` and `-` without a target and for a hook. `TARGET` is the `@target` of the task, or for an `@orbit` task the geocentric J2000 position of the orbit at the planned start of the run, the position the plan checks the limits with. The running run shows the position it was given, see [The history](#the-history).
- **Reasons.** The reason of a planned run is `-`, or `meridian flip` for a run that is expected to flip.
- **Night hooks** have the kind `hook`, `-` as the repeat and `hook night start` or `hook night end` as the priority.
- **Only planned runs.** Tasks without a run before the end of the plan are not listed. The task list shows such a task `UNPLANNED`, with the reason. Disabled tasks, tasks with a script error, unreachable tasks and `DEFERRED` tasks are not listed either; their reasons are in the task list too. The reason of an unreachable task gives the numbers: `never rises above the horizon`, `culminates at 15.3°, below the minimum altitude 20°` (or `below the task's @altitude 40°`), `never below 50.2°, above the maximum altitude 45°`, or `maximum altitude 30° is not above the task's @altitude 40°`.

**Hook rows.** A running hook of any kind is the first row, for example `2026-11-20 | 2026-11-20T20:02:00Z | 2026-11-20T20:07:00Z | #2.5 | Evening | hook | hook night start | RUNNING | - | - | - | - | -`. Its end is its start plus its duration. The planned runs follow from its end, but not earlier than a minute from now. A running night hook replaces its planned row. Only the night hooks are forecast. `STARTUP`, `SHUTDOWN`, `IDLE` and `RESUME` show up only while they run.

**Time span.** The plan normally lasts until the next sunrise. When the Sun does not set and rise again within the next 48 hours, the plan covers 24 hours. When the scheduler night ends after sunrise, the plan lasts until the scheduler night ends. The scheduler computes the plan again whenever something changes. It also checks the plan every `IDLE_CHECK_INTERVAL` seconds. A `COMPACT` plan is then computed again. A valid `VISIBILITY` plan keeps its times.

See also: [The night plan](#the-night-plan).

### The history

`AGENT_SCHEDULER_HISTORY` is a read-only text property. Its item `HEADER` names the columns and its item `ENTRIES` holds the newest finished runs and events, at most `AGENT_SCHEDULER_HISTORY_LENGTH.LENGTH`, 256 by default, one row per record, in the order in which they ended: oldest first, newest last:

```
NIGHT | START | END | ID | NAME | KIND | PRIORITY | STATE | REPEAT | QUALITY | TARGET_TYPE | TARGET | REASON
```

- `NIGHT` is the date of the evening on which the night began, `START` and `END` are UTC times `YYYY-MM-DDTHH:MM:SSZ`.
- `ID` is the run ID `#<task ID>.<run>`, which is also the `SCHRUN` keyword of the frames, or `E<n>` for an event.
- `NAME` is the name the task had when the run started, `-` for an event; renaming or deleting the task does not change its rows.
- `KIND` is `task`, `urgent` or `hook` for a run, `hold` (the unsafe hold) or `stopped` (from a stop to the next `START`) for an event.
- The [project time accounting](#projects-semesters-and-hours) adds the events `semester` (a semester added, changed or deleted), `allocation` (the hours of a project changed), `adjust` (an adjustment, with the signed time in `CHARGE`) and `balance` (the balance of a project at the end of a semester); a history log of an older agent may also hold `end`. While the accounting is on, the columns `PROJECT` and `CHARGE` stand before `REASON`, the run time charged to the project of a run in `CHARGE`.
- `PRIORITY` is shown as in the plan: `normal 50` and the like for a task, `urgent` for an urgent task, and `hook startup`, `hook night end` and so on for a hook.
- `STATE` is the result of a run, `MISSED` for a missed window of `@repeat … tolerance`, whose `START` and `END` are the window, or `ENDED` for an event. `REPEAT` is `<done>/<repeat>`, the successful runs of the repeat count, `-` for a hook. `QUALITY` is the mean altitude of the target relative to its culmination during the run, `-` without `@target`.
- `TARGET_TYPE` tells what gave the target of the run: `radec` for `@target`, with or without `@motion`, `orbit` for `@orbit`. It is `-` for a hook, also one with a target, an event, a task without a target and the rows of a history log written before the column existed, also when they have a `TARGET`. Editing or deleting the task does not change it.
- `TARGET` is the J2000 position given to the run, in the `@target` notation, for example `07:32:24 +28:19:30`: the `@target` of the task, or for an `@orbit` task the topocentric position computed from the orbit when the run started, which `scheduler_task.ra` and `scheduler_task.dec` got. It is `-` for a hook, an event, a task without a target and the rows of a history log written before the column existed. The log keeps it, so it stays after a restart.
- `REASON` is always the last column and may contain ` | `: split a row into as many columns as `HEADER` has, at the first twelve separators, or the first fourteen while the accounting is on. An empty column is `-`.

The result of a run:

| Result | Meaning |
|---|---|
| `SUCCEEDED` | The sequence ended Ok |
| `FAILED` | The sequence ended Alert, or the task could not start. The reason follows. For a failed step, it is the failure message of the step, for example `There is no CCD_GAIN on Imager Agent`. `Sequencer.js` publishes it in `SEQUENCE_FAILURE`. A sequence aborted by hand, outside the scheduler, has no reason |
| `PREEMPTED` | An urgent task interrupted the run. The reason names the urgent task. It says `did not stop in time` when the sequence did not stop within `STOP_TIMEOUT` |
| `ABORTED` | `ABORT`, `ABORT_TASK`, or a delete of the running task. A deleted task has the reason `deleted`. A run aborted by `ABORT` or `ABORT_TASK` that does not stop within `STOP_TIMEOUT` has the reason `did not stop in time` |
| `UNSAFE` | The unsafe hold aborted the run. The reason is `unsafe conditions` |

In the plan and the timeline a run in progress has the state `RUNNING` and a planned run `PLANNED`; an event in progress has the state `ACTIVE` and its start as its end until it ends.

The history survives restarts: every row is appended to the log file `Scheduler_Agent.history` beside the configuration `Scheduler_Agent.config` in the INDIGO configuration folder, and the newest rows are read from it when the configuration is loaded. Another profile or server port gives both files the same suffix, for example `Scheduler_Agent#1.history`. The first line of the file is `# ` and the header; every other line is a row. A file written by an earlier version keeps its rows; the first new row is preceded by a line with `# ` and the current header, and every row has the columns of the header line above it. A run that is still running when the server shuts down is written as `ABORTED` with the reason `agent stopped`, and an event in progress as `ENDED`.

`AGENT_SCHEDULER_HISTORY_LENGTH.LENGTH`, 1 to 1024, sets how many entries the history shows; it is saved with the configuration. When a new entry would exceed it, the oldest entry leaves the history. The log file keeps every entry, so a shorter length deletes nothing and a longer one shows older entries from the log again. To show the last 500 entries:

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_HISTORY_LENGTH.LENGTH=500"
```

`AGENT_SCHEDULER_CLEAR_HISTORY` clears the history, the finished rows of the timeline and the urgent counters of `AGENT_SCHEDULER_STATE`. Clients ask for a confirmation first. The log file is renamed with the time of the clear in UTC, for example `Scheduler_Agent.history.20261230-205000`, and a new one is started; the message of the clear names the kept file. When the log cannot be renamed, the clear is refused and the history is kept. The scheduler never shows or deletes a kept file: read it with a text editor, and delete it yourself when you no longer need it. To see its entries in the history again, stop the server, rename the present `Scheduler_Agent.history`, give the kept file that name and start the server. Task, run and event IDs continue where they were, so no ID is given again:

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_CLEAR_HISTORY.CLEAR=ON"
```

**The timeline.** `AGENT_SCHEDULER_TIMELINE` has the items `HEADER` and `ENTRIES`, in the row format of the history: the runs and events of the history that ended inside the window, the active event, the running run and the planned runs of the night plan. The rows are sorted by their start, oldest first, so the timeline reads like the history and continues below the newest finished run with the running run and then the planned runs; an active event stands at its start. `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW.HOURS` is the window: the records that ended within that many hours, 16 by default, up to 8760; `-1` shows all records of the history and `0` none. The timeline takes its finished rows from `AGENT_SCHEDULER_HISTORY`, so even `-1` shows at most `AGENT_SCHEDULER_HISTORY_LENGTH` of them. The window is saved with the configuration. A record leaves the timeline as soon as its end falls out of the window, also while a task runs. To show the last two nights:

```
indigo_prop_tool set "Scheduler Agent.AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW.HOURS=40"
```

See also: [Repeats, retries and the history](#repeats-retries-and-the-history).

### Messages

The scheduler reports events as INDIGO messages of the device "Scheduler Agent". Clients show them in their message log.

| Message | When |
|---|---|
| `Starting task 'M31 LRGB'` | A task starts |
| `Task 'M31 LRGB' completed`, `Task 'M31 LRGB' completed run 1 of 2` | A run succeeded |
| `Task 'M31 LRGB' failed: ...`, `..., it will be retried` | A run failed |
| `Task 'M31 LRGB' preempted by an urgent task, it will be retried`, `... and failed` | An urgent task interrupted the run |
| `Task 'M31 LRGB' aborted`, `Task 'M31 LRGB' aborted and deleted` | `ABORT`, or a delete of the running task |
| `Task 'M31 LRGB' expired` | Its window ended |
| `Task 'V404 Cyg' missed the window of run 2 of 3, 20:10-20:40 UTC, the series continues`, `..., and completed`, `..., the series starts again`, `Task 'V404 Cyg' failed: it missed the window of run 2 of 3, 20:10-20:40 UTC` | A run of `@repeat … tolerance` did not start in its window, with `missed continue`, `restart` or `fail` |
| `Task 'M31 LRGB' has a script error: ...` | The estimate found an error in the body; a stored task's `AGENT_SCHEDULER_TASK_<id>` turns Alert with this message |
| `Task 'M31' can never run: ...` | The target can never stand within the altitude limits. Sent when the task is added or edited, and when a change of the limits or the site makes it unreachable or changes the reason |
| `The duration of task 'M31 LRGB' cannot be estimated, ...` | Set `@duration` |
| `Starting hook 'Park'`, `Hook 'Park' completed` | A hook runs |
| `The scheduler stops after the running task` | `GRACEFUL_STOP` while a task runs |
| `All tasks finished, the scheduler stopped`, `Scheduler stopped`, `Scheduler aborted` | The scheduler stopped |
| `The startup hook failed, the scheduler stopped` | The `STARTUP` hook failed |
| `The night start hook failed, the scheduler stopped`, `The resume hook failed, the scheduler stopped` | The `NIGHT_START` or `RESUME` hook failed. `SHUTDOWN` ran |
| `No task can run tonight, the night start hook is skipped` | A scheduler night without work |
| `The night start hook 'Evening' names no task`, and the same for the other hooks | A hook item names a task that does not exist; `AGENT_SCHEDULER_HOOKS` is Alert with this message |
| `The night start hook 'Evening' names no task, skipped`, and the same for the other hooks | A hook changed while the scheduler runs names no task when it is due, and is skipped |
| `Start refused: the unsafe hook 'Close dome' names no task` | `START` while a hook item names no task; upload the task or correct the item |
| `The Sun does not go below the night limit within a day, the night hooks do not run` | No night at the night limit, for example near the poles in summer |
| `The Sun does not rise above the night limit, the night does not end` | A polar night. `NIGHT_END` does not run until it ends |
| `The sequence or an agent did not stop in time, the scheduler stopped` | An aborted sequence did not stop within `STOP_TIMEOUT` |
| `No result from the Scripting Agent, a running sequence was not aborted, the scheduler stopped` | A task or hook stopped while it was starting, or started without a result within `START_TIMEOUT`, and the Scripting Agent did not report within `STOP_TIMEOUT` whether the run started its own sequence. A sequence that runs may belong to another client, so it was not aborted; check it and abort it by hand if it is the scheduler's |
| `Unsafe conditions, the scheduler holds`, `No safety information, treated as unsafe, the scheduler holds` | The unsafe hold starts |
| `Task 'M31 LRGB' aborted by unsafe conditions, it will be retried`, `... and failed`, `Hook 'Evening' aborted by unsafe conditions` | The unsafe hold aborted a run |
| `Task 'M51 LRGB' fails its sky conditions, transparency: cirrus, task requires clear, the run is aborted` | `@conditions abort` stops a run |
| `Task 'M51 LRGB' aborted by the sky conditions, it will be retried`, `... and failed` | The run stopped by `@conditions abort` ended |
| `A sequence started by hand was aborted by unsafe conditions` | The unsafe hold aborted a sequence you started by hand |
| `Task 'M31 LRGB' not started, another sequence is running`, `Hook 'Evening' not started, another sequence is running` | Another client started a sequence just before the task or hook could start; it runs later, without a retry used |
| `The shutdown hook 'Park' waits, another sequence is running` | The scheduler stops, and the `SHUTDOWN` hook runs once a sequence started by hand or by another client ended. Sent once per stop. `ABORT` stops the scheduler without the hook |
| `The shutdown hook 'Park' could not run, another sequence is running` | `ABORT` while the `SHUTDOWN` hook waited; the scheduler stopped without it |
| `The shutdown hook 'Park' could not run, the Scripting Agent or Sequencer.js is missing` | The scheduler stopped without the `SHUTDOWN` hook |
| `Safe conditions, the unsafe hold ends`, `..., the scheduler continues in standby`, `Safe conditions, the scheduler starts` | The unsafe hold ends |
| `Unsafe conditions, the start waits for safe conditions` | `START` while the conditions are unsafe |
| `The unsafe hook failed, the scheduler stopped`, `The safe hook failed, the scheduler stopped` | The `UNSAFE` or `SAFE` hook failed. `SHUTDOWN` ran |
| `The sequencer was released on the Scripting Agent, the scheduler leaves the agents to the tasks until the next START` | `SEQUENCER_RELEASE`, or another script, released the sequencer while the scheduler runs |
| `The agents cannot be changed while the scheduler runs, stop it first`, `Agents rejected: ...` | A change of `AGENT_SCHEDULER_AGENTS` or of a selector was refused |
| `Semester '2027A' is current, 2027-02-01T10:51:34Z to 2027-08-01T10:51:33Z`, `No semester is current` | While the accounting is on, the current semester changed at a boundary or by an edit |
| `Semester '2026B' ended at 2027-02-01T10:51:33Z, the balances of 12 projects were written` | The balances of an ended semester were written to the history |
| `Project 'Comets' hours exhausted in semester '2026B' (-1h00)` | A charged run used up the time of a project |
| `Run 12.1 of 'M31 LRGB' was not charged: project '2026B-017' is not known`, `... semester '2026B' was deleted` | The project or the semester of a run was deleted while it ran |
| `All remaining tasks are deferred by accounting, the scheduler stopped` | Only tasks deferred by the accounting are left |
| `Urgent task 'SN 2026abc' accepted, it is deferred: ...` | An urgent task that the accounting does not let start yet |
| `Semester '2027A' added, ...`, `Semester '2027A' rejected: ...`, `Project '2026B-017' hours in '2026B' 20h00 (was 15h00)`, `Project '2026B-017' rejected: ...`, `Adjustment rejected: ...` | The answers to the requests of the accounting, on the property of the request |

The Scripting Agent sends the messages of the sequencer, among them `The sequencer is controlled by Scheduler Agent`, `The sequencer is released by Scheduler Agent`, and the warnings `Sequence '<name>': imager agent '<requested>' ignored, '<configured>' is used (agents of Scheduler Agent)` and `Step select_imager_agent('<agent>') ignored, '<configured>' of Scheduler Agent is used` for a task or a sequence started by hand that asks for other agents.

A rejected request puts the property you changed into the Alert state. A message gives the reason, for example `Task 'M42' not found`. The messages of property updates, such as the stop messages of `AGENT_SCHEDULER_STATE`, arrive the same way as the other messages.

### Reasons

The reason column of a task whose constraints do not hold now, or of an `UNPLANNED` task, in the task list explains why the task does not run, and `REASON` in `AGENT_SCHEDULER_CURRENT` why nothing runs. The constraint reasons appear only in the task list; a waiting task adds ` before the end of the run` to a sky reason that holds now and fails later in its run:

| Reason | Meaning |
|---|---|
| `target below the horizon` | The target is below 0° |
| `target below the altitude limit` | `@altitude` or `MIN_ALTITUDE` |
| `target above the altitude limit` | `MAX_ALTITUDE` |
| `airmass too high` | `@airmass` |
| `hour angle out of range` | `@ha` |
| `too close to the moon` | `@moon` |
| `moon too bright` | `@illumination` |
| `sun above -6°`, `sun above -12°`, `sun above -18°` | `@twilight civil`, `nautical` or `astronomical`, the last also for `@target` without `@twilight` |
| `window not open yet`, `outside of the nightly window` | `@window` |
| `window ends before the task can finish`, `nightly window ends before the task can finish` | The run does not fit in `@window` |
| `site coordinates unknown` | The Mount Agent of `AGENT_SCHEDULER_AGENTS` is not loaded, or it has no site coordinates |
| `beyond the forecast` | The constraints would have to hold beyond the next 48 hours |
| `transparency: cirrus, task requires clear` | `@transparency`: the cloud level is worse than the task accepts |
| `transparency: no data, assumed clear` | `@transparency photometric` without a cloud reading |
| `sky 19.6 below 20.8 mag/arcsec2` | `@sky`: the sky is too bright |
| `seeing 3.1" above 2.5"` | `@seeing`: the seeing, scaled to the target, is too poor |
| `conditions hold <n> min` | The sky conditions are met again, they count after `CONDITIONS_HOLD` |
| `<task> starts at HH:MM UTC, as planned` | `REASON` only. The tasks wait for their constraints, or with `VISIBILITY` a task could run now but the plan waits for a better time: the night plan starts the named task at the given time. Follows the plan when it changes |
| `no task can run tonight` | `REASON` only. The tasks wait for their constraints and the night plan has no task run |
| `would be interrupted by <urgent task> at HH:MM UTC` | The task could run now, but the urgent task starts before its run would end, see [Urgent task rules](#urgent-task-rules). In `REASON` the name of the task comes first: `M31 LRGB would be interrupted by SN 2026abc at 21:40 UTC` |
| `the series does not fit, run <n> cannot start in <window>` | Task list only: the first run of `@repeat … tolerance` waits until every later run can start in its window |
| `would run over the window of <task> at HH:MM UTC` | Task list only: the run would still go on at the latest start of the window of a series that ranks higher |
| `next window <window>`, `next window <window>, <n> missed`, `no start in the window <window>`, `<n> missed`, `<reason>, <n> missed` | Task list only: a series waits for the window of its next run, or the night plan has no start in it; a finished series that missed windows; another reason of a series that missed windows, followed by the count |
| `estimating the task duration` | `REASON` only. The estimate of a task waiting to run has not finished yet. No other task starts before it, except an urgent one |
| `validating the restore defaults task` | `REASON` only. The task to run next starts with the steps of the [restore defaults task](#the-restore-defaults-task), which the Scripting Agent has not checked yet |
| `no task is ready`, `no tasks`, `all tasks finished` | Nothing to run |
| `another sequence is running` | A sequence started by hand occupies the Scripting Agent; with `STATE` `STOPPING` the `SHUTDOWN` hook waits for its end |
| `loading Sequencer.js`, `waiting for the Scripting Agent` | The scheduler is preparing the Scripting Agent |
| `stopping the running sequence` | An aborted sequence is still stopping |
| `unsafe conditions`, `no safety information, treated as unsafe` | The unsafe hold, see [Unsafe conditions](#unsafe-conditions) |
| `unsafe hold ends in <n> min` | The conditions are safe again, the hold ends after `SAFE_DELAY` |
| `no project given, the accounting runs only tasks of known projects` | Task list only, flag `no project`: the accounting is on and the task has no `@project` |
| `project '<id>' is not known` | Flag `unknown project`: add the project, or correct `@project` |
| `no current semester`, `no current semester, '<next>' starts at <ISO>` | Flag `no semester`: no semester contains now |
| `project '<id>' has no hours in semester '<sem>'` | Flag `no hours`: give the project hours in the current semester |
| `project '<id>' hours exhausted in semester '<sem>' (<REMAINING>)` | Flag `hours exhausted`: `REMAINING` is 0 or less |
| `semester '<sem>' ends at <ISO>, before the run can start` | Task list only: the night plan has no run of the task that starts by the `END` of the semester, also when other runs take the time before it; `; semester '<next>' starts at <ISO>` follows when there is a next one |
| `the hours of project '<id>' in semester '<sem>' are taken by the planned runs` | Task list only: the night plan has used the time of the project for other runs |
| `all tasks deferred by accounting` | `REASON` only. The scheduler stopped because only deferred tasks are left |

### What happens when the server restarts

- Stored tasks with their states and counters, the settings, the data settings, the hooks, the night limit and the history are restored.
- Finished work is not repeated. `DONE`, `FAILED`, `EXPIRED` and `ABORTED` tasks keep their state.
- A task that was running when the server stopped is restored as `RETRY`, without using a retry.
- Repeat and retry delays are not kept. A task waiting in `REPEAT` or `RETRY` can run as soon as the scheduler starts. The window of the next run of `@repeat … tolerance` is kept: the task waits for it again, and a window that passed while the server was down is missed.
- One-off urgent tasks are lost. Stored tasks with `@priority urgent` are kept.
- The scheduler starts stopped. Press `START`. During a scheduler night with work, `STARTUP` runs and then `NIGHT_START`, so the equipment is prepared again.
- Standby is not kept. After `START`, the first task runs without `RESUME`.
- The accounting is restored with every semester, project and their hours, runs and adjustments. A semester that was balanced is not balanced again; the semesters that ended while the server was down are balanced at the first pass while the accounting is on. A run that was running is not charged.
- The time of the last unsafe report is kept. If the server stopped during unsafe conditions, `START` waits until the conditions have been safe for `SAFE_DELAY` after the restart.

See also: [Starting, stopping and restarting](#starting-stopping-and-restarting).

### Troubleshooting

| Problem | What to check |
|---|---|
| A task never starts | `REASON` and the night plan say why. A task waits until all its constraints hold for its whole duration. A shorter `@duration` or wider limits help. See [Constraints](#constraints) |
| A task could run, but the scheduler waits | The strategy `VISIBILITY` plans the run for a better time. `REASON` names the planned start. Switch to `COMPACT` to start tasks as soon as they can run. See [Choosing a strategy](#choosing-a-strategy) |
| All tasks run right after dusk, although the night is long | That is the default strategy `COMPACT`. Switch to `VISIBILITY`. See [Choosing a strategy](#choosing-a-strategy) |
| My `high` task ran after a `normal` one | Under `COMPACT`, the `high` task could not run yet. Under `VISIBILITY`, the plan places runs by visibility, not by priority. See [Choosing a strategy](#choosing-a-strategy) |
| Every task waits with `site coordinates unknown` | Load the Mount Agent named in `AGENT_SCHEDULER_AGENTS`, and set its site. See [Agents the scheduler depends on](#agents-the-scheduler-depends-on) |
| The Scripting Agent warns `... agent '...' ignored, '...' is used (agents of Scheduler Agent)` | A task or a sequence started by hand asks for other agents than those of `AGENT_SCHEDULER_AGENTS`. Configure the agents there. To run a sequence on other agents, stop the scheduler first |
| `SEQUENCER_OWNER` names the Scheduler Agent, but no scheduler runs | The scheduler was gone before it could release the sequencer. A started Scheduler Agent releases it by itself; otherwise set `SEQUENCER_RELEASE` of the Scripting Agent, or restart the Scripting Agent |
| The upload is rejected | The message of the Scheduler Agent names the line and the problem. See [Header keys](#header-keys) |
| A task has the flag `unreachable` | Its target can never stand within `MIN_ALTITUDE`, `MAX_ALTITUDE` and its `@altitude` at this site. The reason column of the task list and the message give the numbers. Lower `MIN_ALTITUDE` or the task's `@altitude`, or raise `MAX_ALTITUDE` |
| A low target waits with `target below the altitude limit`, although its `@altitude` is lower | `MIN_ALTITUDE` (default 20°) is higher. Lower it |
| A task has the flag `script error` | The message names the JavaScript error. Fix the body with an edit. Or reset the task with `AGENT_SCHEDULER_RESET_TASK` after fixing an agent the body needed |
| A task shows `1h00 default` | The duration cannot be estimated from the sequence. Set `@duration`. See [Task duration](#task-duration) |
| `another sequence is running` | A sequence started by hand occupies the Scripting Agent. Stop it, or submit an urgent task, which aborts it. After `GRACEFUL_STOP` or `ABORT` the `SHUTDOWN` hook waits for it and an urgent task does not abort it; `ABORT` during that wait stops the scheduler without the hook |
| `REASON` stays `loading Sequencer.js` after the message `The Scripting Agent '<name>' has no embedded Sequencer.js, update INDIGO on its host or load Sequencer.js from a client` | The Scripting Agent, usually one on another server, comes from an older INDIGO without the embedded `Sequencer.js`. Update INDIGO on its host, or load `Sequencer.js` into it from a client. The scheduler tries again every 30 seconds and uses the library as soon as it is there |
| The scheduler stopped with Alert | Check the messages. Causes are `ABORT`, a failed `STARTUP`, `NIGHT_START`, `RESUME`, `UNSAFE`, `SAFE` or `SHUTDOWN` hook, a sequence that did not stop within `STOP_TIMEOUT`, or no result from the Scripting Agent |
| Nothing runs and `REASON` is `unsafe conditions` or `no safety information, treated as unsafe` | The Auxiliary Agent reports unsafe conditions, or there is no safety information and `AGENT_SCHEDULER_SAFETY_MISSING` is `UNSAFE`. See [Unsafe conditions](#unsafe-conditions) |
| The night start hook does not run | No task can run that night, the hook names no task, there is no night at the night limit, or the site is unknown. It runs later if a task becomes able to run. See [Hooks and the night](#hooks-and-the-night) |
| The night start hook runs too late for the camera to cool | Set a negative `NIGHT_START_OFFSET`, for example −30 |
| The night end hook runs long after dawn | A task was still running. Night hooks never interrupt a task. Give the tasks a twilight limit (a task with `@target` has `@twilight astronomical` by default) and a duration that fits the night |
| The equipment stays parked after a pause | Set a `RESUME` hook, or make every task prepare what it needs |
| The idle hook does not run again | After `IDLE` or `NIGHT_END`, the scheduler is in standby. `IDLE` runs again after a task or the night start hook has run |
| An urgent task does not interrupt the running task | Its own constraints do not hold yet, its duration estimate is pending, the running task is a hook, or a `GRACEFUL_STOP` is pending. See `REASON` |
| A run continues past the end of its window or after its target set | The duration is a forecast, not a limit. Set `@duration`, or shorten the sequence, so the run fits its window and the time its target stays up. See [Constraints](#constraints) |
| A failed run in the history has no reason | The sequence was aborted by hand outside the scheduler, for example in an INDIGO client or through `AGENT_ABORT_PROCESS` of the Scripting Agent |
| A task is `DEFERRED` | The project time accounting is on and holds it back. The flag and the reason column say why: add or correct `@project`, add the project, give it hours in the current semester, or add the semester. See [Projects, semesters and hours](#projects-semesters-and-hours) |
| The scheduler stopped with the message `All remaining tasks are deferred by accounting, the scheduler stopped` | No task left can run, and at least one of them is held back by the project time accounting: the task list shows it `DEFERRED`. Give the projects hours in a semester that is current, then press `START`. See [Projects, semesters and hours](#projects-semesters-and-hours) |
| A run was not charged to its project | Only a `SUCCEEDED` run is charged, and only when the accounting was on at its start and at its end, with a known project and a current semester at its start. A message names a project or semester that was deleted during the run. Correct the time with `AGENT_SCHEDULER_ADJUST` |
| A finished task should run again | Reset it with `AGENT_SCHEDULER_RESET_TASK`, or `RESET_ALL` for all tasks |
| The tasks run in an unexpected order | The priority class, the level and the setting and altitude bonuses decide the order, not the list. See [Priorities](#priorities) |

### Property reference

All properties belong to the device "Scheduler Agent".

| Property | Type | Items | Use |
|---|---|---|---|
| `AGENT_SCHEDULER_ADD_TASK` | text | `TASK` | Upload a task |
| `AGENT_SCHEDULER_TASK_<id>` | text | `TASK` | One stored task, named by its task ID: read to download, write to edit; Busy until the estimate of its text arrives, then Ok, or Alert with a script error |
| `AGENT_SCHEDULER_URGENT_TASK` | text | `TASK` | Submit a one-off urgent task |
| `AGENT_SCHEDULER_DELETE_TASK` | text | `NAME` | Delete a task, by name or `#<id>`; a task named in `AGENT_SCHEDULER_HOOKS` is not deleted |
| `AGENT_SCHEDULER_RESET_TASK` | text | `NAME` | Reset a task, by name or `#<id>` |
| `AGENT_SCHEDULER_TASK_COMMAND` | switch | `RESET_ALL`, `DELETE_ALL` | Commands for all tasks; both ask for a confirmation |
| `AGENT_START_PROCESS` | switch | `START` | Start the scheduler. Busy while the scheduler runs |
| `AGENT_ABORT_PROCESS` | switch | `ABORT`, `GRACEFUL_STOP`, `ABORT_TASK` | `ABORT` aborts the running task and stops the scheduler, Busy until the scheduler has stopped. `GRACEFUL_STOP` stops the scheduler after the running task, Busy with `GRACEFUL_STOP` on until the scheduler has stopped. `ABORT_TASK` aborts only the running task, which becomes `ABORTED`, Busy until its sequence has stopped |
| `AGENT_SCHEDULER_STATE` | number | `DONE`, `FAILED`, `URGENT_DONE`, `URGENT_FAILED`, `TOTAL` | Scheduler state and task counters |
| `AGENT_SCHEDULER_CURRENT` | text | `CURRENT`, `REASON`, `STATE` | What runs now, by run ID and name, why nothing runs, and the scheduler state as a fixed value, see [Scheduler state](#scheduler-state) |
| `AGENT_SCHEDULER_TASK_PROGRESS` | number, read-only | `PROGRESS` | The progress of the running task or hook |
| `AGENT_SCHEDULER_TASKS` | text, read-only | `HEADER`, one per task | The task list, see [Views](#views) |
| `AGENT_SCHEDULER_PLAN` | text, read-only | `HEADER`, `NIGHT`, `ENTRIES` | The night plan |
| `AGENT_SCHEDULER_TIMELINE` | text, read-only | `HEADER`, `ENTRIES` | The recent history, the running run and the night plan, oldest first |
| `AGENT_SCHEDULER_HISTORY` | text, read-only | `HEADER`, `ENTRIES` | The run history, the newest entries, one row per run or event, oldest first |
| `AGENT_SCHEDULER_HISTORY_LENGTH` | number | `LENGTH` | How many entries the history shows, 1 to 1024, default 256 |
| `AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW` | number | `HOURS` | How many hours of history the timeline shows, `-1` all, `0` none |
| `AGENT_SCHEDULER_CLEAR_HISTORY` | switch | `CLEAR` | Clear the history and keep its log in a dated file; asks for a confirmation |
| `AGENT_SCHEDULER_ACCOUNTING` | switch | `ENABLED`, `DISABLED` | The [project time accounting](#projects-semesters-and-hours), off by default |
| `AGENT_SCHEDULER_CURRENT_SEMESTER` | text, read-only | `NAME`, `START`, `END`, `LEFT`, `NEXT` | The current semester, its time left and the next one; Idle while the accounting is off, Ok while a semester is current, Alert while none is |
| `AGENT_SCHEDULER_ADD_SEMESTER` | text | `NAME`, `START`, `END`, `COPY_FROM` | Add a semester, given by dates or UTC times, optionally with the hours of the projects in another one |
| `AGENT_SCHEDULER_SEMESTER_<name>` | text | `START`, `END` | One semester, `.` of the name written as `_`: change its times |
| `AGENT_SCHEDULER_DELETE_SEMESTER` | text | `NAME` | Delete a semester and the hours of every project in it; asks for a confirmation |
| `AGENT_SCHEDULER_ADD_PROJECT` | text | `PROJECT`, `TITLE` | Add a project |
| `AGENT_SCHEDULER_PROJECT_<id>` | text | `TITLE`, one per semester | One project, `.` of the ID written as `_`: its title and its hours in each semester |
| `AGENT_SCHEDULER_DELETE_PROJECT` | text | `PROJECT` | Delete a project and its hours in every semester |
| `AGENT_SCHEDULER_ADJUST` | text | `PROJECT`, `SEMESTER`, `HOURS`, `NOTE` | Charge or refund time of a project in a semester, the current one when `SEMESTER` is empty |
| `AGENT_SCHEDULER_PROJECTS` | text, read-only | `HEADER`, one per project | The projects with their hours, runs, adjustments, used, planned and remaining time in the current semester |
| `AGENT_SCHEDULER_SETTINGS` | number | see [Settings](#settings) | Settings |
| `AGENT_SCHEDULER_OPERATION_DURATIONS` | number | `FOCUS`, `PRECISE_GOTO`, `SLEW`, `SYNC_CENTER`, `PARK`, `HOME`, `DOME_SLEW`, `DOME_PARK`, `DOME_OPEN`, `DOME_CLOSE`, `CALIBRATE_GUIDING`, `COOLER`, `FILTER_CHANGE`, `ROTATOR_GOTO`, `FRAME_OVERHEAD`, `OPERATION_OVERHEAD` | Average durations of the slow steps and the overheads for the duration estimate, see [Settings](#settings) |
| `AGENT_SCHEDULER_DATA` | switch | `OBJECT`, `FITS`, `FOLDER`, `PROJECT` | What the scheduler sets on the Imager Agent for a run |
| `AGENT_SCHEDULER_DATA_DIR` | text | `BASE` | Parent subfolder of the task folders, relative to the folder of the Imager Agent; empty for none |
| `AGENT_SCHEDULER_HOOKS` | text | `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE`, `SAFE`, `DEFAULTS` | Hook tasks and, in `DEFAULTS`, the [restore defaults task](#the-restore-defaults-task), by name or `#<id>` |
| `AGENT_SCHEDULER_NIGHT` | switch | `CIVIL`, `NAUTICAL`, `ASTRONOMICAL` | The night limit of the scheduler night |
| `AGENT_SCHEDULER_STRATEGY` | switch | `COMPACT`, `VISIBILITY` | How the next task is chosen |
| `AGENT_SCHEDULER_SAFETY_MISSING` | switch | `SAFE`, `UNSAFE` | How missing safety information counts |
| `AGENT_SCHEDULER_AGENTS` | text | `SCRIPTING`, `IMAGER`, `MOUNT`, `GUIDER`, `AUX`, `SOLVER` | The agents the scheduler uses |
| `AGENT_SCHEDULER_<role>_AGENT_LIST` | switch | the agents of the role on the bus, `AUTOMATIC` for the solver | Select an agent for `AGENT_SCHEDULER_AGENTS`; `<role>` is `SCRIPTING`, `IMAGER`, `MOUNT`, `GUIDER`, `AUX` or `SOLVER` |

`AGENT_SCHEDULER_ADD_TASK.STATUS` and `AGENT_SCHEDULER_RESTORE_STATE` only restore the configuration. Leave them alone.

See also: [PROPERTIES.md](PROPERTIES.md) for the items, [SCHEDULER.md](../indigo_drivers/agent_scheduler/doc/SCHEDULER.md) for the exact behaviour.

## Appendix

### Trying the scheduler by hand

The scheduler follows the real clock and sky, so waiting for dusk takes hours. The sandbox tool `tools/scheduler_sandbox.py` makes this quick. It starts its own `indigo_server` with the Scripting, Mount and Scheduler agents in a temporary directory, so your configuration is never touched. Then it gives you a prompt:

```
python3 tools/scheduler_sandbox.py              agents only, tasks only wait
python3 tools/scheduler_sandbox.py --simulators also the Imager and Guider agents with the CCD and mount simulators
```

The sandbox puts the site on the equator. It moves the longitude to choose the time of day. The scheduler sees the change within a second.

| Command | What it does |
|---|---|
| `night`, `day`, `time 21.5` | Local midnight, noon, or any local mean solar time |
| `dusk 30`, `dawn 30` | The scheduler night starts or ends in 30 seconds, with the night limit and the offsets set in the agent |
| `task NAME SECONDS [key=value ...] [fail]` | A task that only waits. `key=value` adds header keys, for example `twilight=nautical priority="high 80"`. `fail` makes its run fail |
| `urgent NAME SECONDS ...` | The same, as a one-off urgent task |
| `hold` | A task for the day after tomorrow. It keeps the scheduler from stopping when the other tasks are finished |
| `hooks idle=Park resume=` | Set or clear hook items |
| `limit nautical`, `set NIGHT_START_OFFSET=-30` | The night limit and the settings |
| `strategy visibility`, `strategy compact` | The strategy. `status` shows it |
| `start`, `stop`, `abort`, `reset NAME`, `delete NAME` | Control the scheduler and the tasks |
| `reset_all`, `delete_all` | Reset every task, or delete every task that is not a hook task. The sandbox prompt does not ask for a confirmation |
| `status`, `plan`, `timeline`, `history` | The task list, the night plan, the timeline and the history |
| `wait 10`, `until TEXT 60` | Wait while new scheduler messages are printed, or until one contains `TEXT` |

- New messages of the scheduler are printed after every command.
- The server runs on a free port, not on 7624. `--port` chooses the port, and a port already in use is refused.
- The server is announced on the network as "Scheduler Sandbox". `--name` changes the name, and `--no-bonjour` turns it off. The tool prints the addresses where an INDIGO client can watch the same scheduler.
- The sandbox sets `IDLE_CHECK_INTERVAL` to 1 second and `IDLE_HOOK_DELAY` to 0.
- A task with a twilight limit, from `@twilight` or by default with `@target`, starts up to five minutes after it, because of the five-minute grid. Tasks without constraints start at once.

A night with all the hooks takes about a minute, with the script `tools/scheduler_sandbox_night.txt`:

```
python3 tools/scheduler_sandbox.py --script tools/scheduler_sandbox_night.txt
```

With `--script`, or with commands on standard input, an `until` that times out ends the run with exit code 1. A scenario can therefore serve as a test. `--dir DIR` keeps the server log and the configuration in `DIR`.
