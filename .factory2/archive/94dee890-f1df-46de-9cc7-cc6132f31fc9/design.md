# Design: agent_planner, an INDIGO filter agent that plans and executes Sequencer.js tasks

Ticket: 94dee890-f1df-46de-9cc7-cc6132f31fc9. Design stage of the `full` profile.

Apart from the comparison in section 14, this document describes the agent completely and depends on no other design. All planner code is new code in `indigo_drivers/agent_planner/`: task header parsing, serialization, ephemeris and observing constraints, duration estimation, planning and execution. It uses only the INDIGO framework libraries under `indigo_libs/` (bus, driver base, filter agent base, `indigo_align`, `indigocat`, portable I/O), the public bus properties of other agents, and the public facilities of the Sequencer.js library that tasks are written for. Section 14 compares the design with other scheduling systems and records which of their functions the design takes over. It proposes no reuse of code.

Framework facts are cited as `file:line` from the current `master` tree. Where this document overrides a proposal of the ticket description or of the design-input note, section 12 or 13 says so with the reason. Three sets of owner rules take precedence over the ticket description's wording:

- the rules for the derived task state and for which executions are serialized (section 4);
- the rule that the task item is the single source of truth (section 5);
- the functions to be taken over (section 14.4).

The owner's decisions on the questions this design raised are recorded in section 17; no question is open.

## 1. Summary of the main choices

1. One filter agent device, `Planner Agent` (`indigo_agent_planner`). All task-store mutations, planning and executor steps run serialized on the agent's device handler queue. Bus callbacks only copy data and enqueue work.
2. Related agents, taken from the standard `FILTER_RELATED_AGENT_LIST`, give the roles:
   - Scripting, required for execution and duration estimates;
   - Mount, which gives the site and is required for planning;
   - Auxiliary, for safety;
   - Imager, Guider and Solver, for sequencer ownership and stopping.

   Each role can have at most one selected agent.
3. A task is text: `// @key value` header lines, read-only lines written by the agent, `// @execution` lines, a blank line, then the Sequencer.js body. `@task` is a UUID; `@name` is only a display label. A client edit replaces only the editable attributes and the body. Execution records are owned by the agent and survive stale client copies.
4. An execution is a record (UUID, `@execution` line) as soon as some data exists for it: PLANNED, RUNNING, SUCCEEDED, FAILED, or UNPLANNED after a missed window, a refused dispatch or an interruption. Executions that are only still owed have no record; their number is derived from `@executions N`, the retry rules and the records. The task state is derived by the owner's rules (4.4). The retry budget is per task.
5. The task's item in `AGENT_PLANNER_TASKS` is the single source of truth for that task. It carries its attributes, its derived state, its effective duration, the reason it is not planned, and every record. The plan is not a separate property: it is the PLANNED records in the task items, each with its start, end, latest start and flip flag. Only the status references tasks and executions, by UUID only, in a defined update order (5.1). A hook declares its triggers in its own header.
6. The duration is the explicit `@duration`, otherwise the measured duration of the last successful execution of the same body, otherwise an estimate. The estimate comes from running the body in estimation mode on the Scripting Agent (Sequencer.js `estimate()` plus agent overheads), otherwise a 60 min default.
7. Planning considers priority first. Among equal priorities it uses an ordered list of further criteria with a deterministic final tie-break (6.4). It has two strategies, selected by an item of the standard `AGENT_PROCESS_FEATURES`, which also carries the planner's other on/off and choice settings (5.2): COMPACT (earliest fit) and ALTITUDE (whole-night optimization of altitude quality with a meridian-flip penalty, never fewer executions than COMPACT). Every constraint holds for the whole run. Each PLANNED record carries a planned start, a planned end and a latest admissible start.
8. EXECUTE_PLAN takes sequencer ownership. It sets nothing on the Imager Agent: object names, FITS keywords and folders are set by the task or hook scripts, which receive the task and execution UUIDs and the name (7.11). It dispatches each execution through a wrapper script that confirms the start with the execution UUID, and reads the outcome from `SEQUENCE_STATE` and `SEQUENCE_FAILURE`. It stops interrupted work completely: the sequence, the Guider Agent, and a wait until the bound agents are idle. It runs over several nights until every task is done, with automatic re-planning between executions (decision Q1).
9. Urgent tasks run out of plan order with a per-task interruption policy. Hooks are tasks that declare in their header (`@trigger`) which of eight trigger events they serve, including night start and end, idle and resume. Every occurrence of a trigger creates its own record. Unsafe conditions start an unsafe hold that aborts work at once; work resumes only after the conditions have been safe for a configurable delay.
10. Everything is persisted the standard way in the device `.config`: features, settings, and each task with its records as a replayed `AGENT_PLANNER_ADD_TASK` request. The replay is recognised, so records are accepted only from it. On restart, a stored RUNNING execution is resolved through a dispatch marker on the Scripting Agent.
11. Compared with 14 other systems (section 14), the design is a precomputed-plan executor with per-execution identity. It has urgent interruption, whole-run constraint checks and an unsafe hold, as the leading systems do. It still lacks goals counted in accepted frames, measured sky-condition constraints, a horizon profile, per-filter constraints, mosaics and slew or filter-change costs. Its ALTITUDE strategy is new and not yet measured.
12. The work is split into eight sub-tickets, each with its own unit and integration tests (16). One of them changes the Scripting Agent, which embeds Sequencer.js (2.7).

## 2. Architecture

### 2.1 Agent, device and sources

- Driver name `indigo_agent_planner`, device and client name `Planner Agent` (`PLANNER_AGENT_NAME`), entry point `indigo_agent_planner()`, interface `INDIGO_INTERFACE_AGENT`. The agent follows the structure of the small filter agent `indigo_drivers/agent_auxiliary/indigo_agent_auxiliary.c:245-417`: a device created with `indigo_filter_device_attach()`, a client attached with `client_context = device->device_context`, and wrappers around `indigo_filter_define/update/delete_property()` that add the agent's own observation of other agents' properties.
- `indigo_filter_device_attach()` hides CONFIG and PROFILE and creates the related-agent list hidden, with ANY_OF_MANY rule and count 0 (`indigo_libs/indigo_filter.c:276-305`). The planner unhides only `FILTER_RELATED_AGENT_LIST_PROPERTY` and selects no devices.
- Source split. Pure modules have no bus dependency, so unit tests can link them through the driver archive:
  - `indigo_agent_planner.c`: device and client callbacks, properties, process controls, event intake, and `save_config()` with the replay handling (11.1);
  - `indigo_agent_planner_task.c`: task and record model, parser and serializer for the published and the store form, merge, derived counts and state, UUIDs;
  - `indigo_agent_planner_sky.c`: Sun and Moon ephemeris, nights, target geometry, constraints, reachability;
  - `indigo_agent_planner_plan.c`: the COMPACT and ALTITUDE strategies;
  - `indigo_agent_planner_exec.c`: executor, scripting protocol, estimation, urgent tasks, hooks, safety;
  - `indigo_agent_planner_internal.h`: internal types and the `planner_*` module API;
  - `indigo_agent_planner.h`: public header with the entry point and the property and item names.
- The property names consumed from other agents (`AGENT_AUX_SAFETY`, `SEQUENCE_STATE`, `SEQUENCE_FAILURE`, `SEQUENCER_OWNER`, `MERIDIAN_FLIP`, `AGENT_SCRIPTING_RUN_SCRIPT`, ...) are local string constants in the internal header. The planner includes no header of another agent. Framework names (`GEOGRAPHIC_COORDINATES`, `AGENT_*_PROCESS`) come from `indigo_names.h:107`, `:1114`, `:1146-1152`.

### 2.2 Threads, queue and locking

- **The model owner is the device queue.** Every mutation of tasks, records, plan or process state runs as a handler on the agent's device queue (`indigo_execute_handler*`, `indigo_docs/DRIVER_DEVELOPMENT_BASICS.md:469-520`). A running planning computation therefore never observes a concurrent mutation. Requests that arrive meanwhile wait in the queue.
- **Bus callbacks do no work.**
  - `agent_change_property()` validates the match, copies the request, sets the property BUSY and enqueues a handler with the copy.
  - The client callbacks copy the few remote values the planner needs into an `observed` struct under a mutex and enqueue `executor_event_handler`.
  - No bus call is made while that mutex is held.
- **Priorities.** ABORT, STOP and PAUSE handlers use `INDIGO_TASK_PRIORITY_URGENT` (`DRIVER_DEVELOPMENT_BASICS.md:530-559`). A running handler is not preempted. The longest handler is one planning run, which has a counted work budget (6.7).
- **Waiting never blocks the queue.** Slot waits, timeouts, the SAFE delay and the periodic check (`CHECK_INTERVAL`) are delayed handlers. One `executor_tick` handler is the decision point (7.2). Every event cancels the pending tick and schedules an immediate one.
- **Related agents.** `FILTER_DEVICE_CONTEXT->running_process` is set while a process runs (`indigo_filter.h:239`). The filter base checks it only for device lists (`indigo_filter.c:628`), not for the related-agent list (`indigo_filter.c:597-618`), so the planner itself refuses `FILTER_RELATED_AGENT_LIST` changes during a process.

### 2.3 Related agents and roles

`validate_related_agent` (`indigo_filter.h:240`, called at `indigo_filter.c:928-931`) accepts agents whose name starts with a base name below. A remote `"<base> @ <host>"` also matches.

| Role | Base names | Needed for | Read | Written |
| --- | --- | --- | --- | --- |
| Scripting | `Scripting Agent` | EXECUTE_PLAN and estimates (required) | `SEQUENCE_STATE`, `SEQUENCE_FAILURE`, `SEQUENCER_OWNER`, `MERIDIAN_FLIP`, `AGENT_ABORT_PROCESS`, `AGENT_PAUSE_PROCESS`, `AGENT_PLANNER_DISPATCH` | `AGENT_SCRIPTING_RUN_SCRIPT`, `AGENT_ABORT_PROCESS`, `AGENT_PAUSE_PROCESS` |
| Mount | `Mount Agent` | planning (site, required) | `GEOGRAPHIC_COORDINATES`, `AGENT_START_PROCESS` | none |
| Auxiliary | `Auxiliary Agent` | safety (optional) | `AGENT_AUX_SAFETY` | none |
| Imager | `Imager Agent` | ownership, stopping | `AGENT_START_PROCESS` | none |
| Guider | `Guider Agent` | ownership, stopping | `AGENT_START_PROCESS` | `AGENT_ABORT_PROCESS` |
| Solver | `Astrometry Agent`, `ASTAP Agent`, `Platesolver Agent` | ownership, stopping | `AGENT_START_PROCESS` | none |

- **Selection rule.** At most one agent per role is selected. A `FILTER_RELATED_AGENT_LIST` change that would select a second agent of a role is refused with ALERT `Only one <role> agent can be related`. The binding is published in `AGENT_PLANNER_STATUS.BINDING`.
- **Unselected roles.** The planner uses the local default name for an unselected Imager or Guider role (`"Imager Agent"`, `"Guider Agent"`). These are the defaults of `Sequence.start()` without an owner (`indigo_drivers/agent_scripting/library/Sequencer.js:638-640`). The planner observes and writes them only when they exist on the bus. An unselected Solver role passes an empty `solver`, which is the automatic choice (`Sequencer.md:133`, `Sequencer.js:710`). The solver in use is then read from `SEQUENCER_OWNER.SOLVER` (`Sequencer.md:369`).
- **Namespaces.** The names in the ownership are names in the Scripting Agent's own namespace. For a remote `Scripting Agent @ H`, every bound Imager, Guider, Solver and Mount agent must also be on `H`, and is passed without ` @ H`. Otherwise EXECUTE_PLAN refuses to start with ALERT `Agents must be on the host of the Scripting Agent`. The Mount Agent used for the site and the Auxiliary Agent may be anywhere.
- **Persistence.** Related-agent selection is not persisted. That is the convention of the filter agents: no agent saves `FILTER_RELATED_AGENT_LIST`, and its items exist only after the agents' INFO arrives.

### 2.4 Observed remote state

The client callbacks maintain, per bound agent:

- **Scripting:**
  - whether `SEQUENCER_OWNER` is defined, which means the library is loaded, and its items;
  - the `SEQUENCE_STATE` state;
  - the last `SEQUENCE_FAILURE.MESSAGE`;
  - `MERIDIAN_FLIP.ENABLED` and `OFFSET` (`Sequencer.md:371`);
  - the `AGENT_ABORT_PROCESS` state. BUSY means an abort was requested while a sequence runs (`Sequencer.js:1036-1041`);
  - the `AGENT_PLANNER_DISPATCH` items.
- **Mount:** `GEOGRAPHIC_COORDINATES` (`number.value`) and `AGENT_START_PROCESS` state.
- **Imager, Guider and solver:** the `AGENT_START_PROCESS` state.
- **Auxiliary:** the `AGENT_AUX_SAFETY.SAFE` light and the property state.

`SEQUENCE_FAILURE` is updated before the `SEQUENCE_STATE` update that ends a sequence with Alert (`Sequencer.js:943-947`, `:1157-1159`, `:1557-1558`). The cached message is therefore current when the Alert arrives.

The filter base forwards only properties of selected devices into its caches (`indigo_filter.c:1016-1019`). Properties of related agents arrive through the planner's own client callbacks. When a related agent is selected, the filter enumerates all of its properties (`indigo_filter.c:591-594`).

### 2.5 Sequencer ownership

The owner API is documented (`Sequencer.js:715-734`, `Sequencer.md:131-140`). While the sequencer has an owner, every `start()` runs on the owner's agents and `select_*_agent()` steps cannot change them (`Sequencer.js:642-655`).

1. **Load and take.** At the start of EXECUTE_PLAN the planner sends one prepare script (2.7). In one evaluation under the interpreter mutex, it:
   1. checks that the embedded library is available;
   2. checks that no sequence runs;
   3. loads the embedded Sequencer.js;
   4. refuses when another owner holds the sequencer. The owner survives a reload, `Sequencer.js:680`, and the planner never takes ownership from another owner, although `indigo_sequencer_take()` would overwrite it;
   5. calls `indigo_sequencer_take({ name, imager, mount, guider, solver })`.

   The result is reported in `AGENT_PLANNER_DISPATCH` under the token `prepare:<process start time>`. The take is confirmed by that report and by `SEQUENCER_OWNER.OWNER == <planner name>`, both within `START_TIMEOUT`. A refusal by another owner ends EXECUTE_PLAN with ALERT `The sequencer is owned by <owner>`.
2. **Hold** for the whole process, including pauses, standby, holds and hooks.
3. **Loss.** A different `OWNER` during the process (a manual `SEQUENCER_RELEASE`, `Sequencer.js:1087-1100`, or another take) means the binding is lost. A running execution finishes and its outcome is recorded, then the process ends ALERT `Sequencer ownership lost`. While waiting it ends at once.
4. **Release.** At every process end the planner sends `indigo_sequencer_release("<planner name>")` (`Sequencer.js:728-734`).
5. **Stale ownership** after a restart is released when no process runs and no orphan is monitored (11.3).
6. RESCHEDULE and estimation need no ownership.

### 2.6 Scripting protocol: run and estimate

`AGENT_SCRIPTING_RUN_SCRIPT` evaluates a script synchronously and ends OK, or ALERT on a JavaScript error (`indigo_agent_scripting.c:1315-1326`, `:1087-1099`). Its state cannot confirm a start:

- `start()` while another sequence runs only sends `Other sequence is executed` (`Sequencer.js:1164-1167`);
- a body that never calls `start()` also ends OK;
- other clients use the property concurrently;
- a remote agent answers asynchronously.

The planner therefore always sends a wrapper:

```js
(function() {
	var planner_task = { task: "<task uuid>", execution: "<execution uuid or empty>", name: "<@name>", ra: <hours>, dec: <degrees>, run: <n>, estimate: <true|false> };
	var token = "<token>", result = "", warning = "", counts = null;
	var running = typeof indigo_sequencer !== "undefined" && indigo_sequencer != null && indigo_sequencer.sequence != null;
	if (typeof indigo_sequencer_source !== "string") {
		result = "The Scripting Agent has no embedded Sequencer library";
	} else if (running && !planner_task.estimate) {
		result = "Another sequence is running";
	} else {
		if (!running) { (0, eval)(indigo_sequencer_source); } // the embedded library, loaded into the idle sequencer (2.7)
		if (planner_task.estimate) {
			var start = Sequence.prototype.start;
			Sequence.prototype.start = function() { counts = typeof this.estimate === "function" ? this.estimate() : null; };
			try { (0, eval)("<escaped body>"); } catch (error) { result = "Script error: " + error; }
			Sequence.prototype.start = start;
		} else {
			try { (0, eval)("<escaped body>"); } catch (error) { warning = "Script error: " + error; }
			if (indigo_sequencer.sequence == null) { result = warning != "" ? warning : "The task did not start a sequence"; warning = ""; }
		}
	}
	// define or update AGENT_PLANNER_DISPATCH: OWNER, TOKEN, KIND, RESULT, WARNING, EXPOSURE, FRAMES, OPERATIONS, WAITS, UNKNOWN, SUPPORTED
})();
```

- **Atomicity.** The script runs under the interpreter mutex (`indigo_agent_scripting.c:1091-1096`). The check, the evaluation and the start test are therefore atomic with respect to other scripts.
- **Escaping.** Indirect `eval` runs the body in global scope, as `RUN_SCRIPT` does. The body is escaped as a JavaScript string literal.
- **`planner_task`** gives the body the task's identity and coordinates. A body can therefore write `new Sequence(planner_task.name)` and `precise_goto(5, planner_task.ra, planner_task.dec)` without repeating header values. `ra` and `dec` are defined only with `@target`. `run` is the ordinal of the execution among the task's records, starting at 1. `estimate` tells the body which mode it runs in.
- **`AGENT_PLANNER_DISPATCH`** is a script-created property on the Scripting Agent (text, RO). It outlives library reloads and planner restarts, which restart reconciliation needs (11.3). `TOKEN` is the execution UUID for a run, or `estimate:<task uuid>:<body hash>` for an estimate. Sub-ticket 6 verifies the define-or-update helper against the Duktape bindings (`indigo_agent_scripting.c:1202-1225`).
- **Engine dependency.** `indigo_sequencer.sequence` belongs to the engine object documented as internal (`Sequencer.md:465-470`). The planner relies only on it being non-null exactly while a sequence runs (`Sequencer.js:909`, `:1131`, `:1192`, `:1268`, `:1549`). An integration test pins this.
- **Run confirmation** is an `AGENT_PLANNER_DISPATCH` update with this planner's `OWNER` and the execution's `TOKEN`:
  - `RESULT` empty: the sequence runs;
  - `RESULT` non-empty: it did not start (7.4);
  - no confirmation within `START_TIMEOUT`: the planner aborts any late start and records FAILED `Sequence start not confirmed`, and the process ends ALERT.
- **Estimation mode** relies on `Sequence.prototype.estimate()` (`Sequencer.js:630-632`, `Sequencer.md:142`). The library facility counts exposure seconds, frames, equipment operations, fixed waits, and an `unknown` flag for steps of unknown length. The agent's part is to turn the counts into a duration (6.6) and to replace `start()` for the evaluation.
  - An estimate starts no sequence. It may run while another sequence runs, and it needs no ownership.
  - The body must only build its sequence before `start()`: it must not change properties, set timers or send messages directly. The planner cannot enforce this rule. It is documented for task authors.
- **Sequencer library.** The planner does not depend on a library loaded by a client. It loads the copy embedded in the Scripting Agent (2.7):
  - at EXECUTE_PLAN start, in the prepare script (2.5);
  - in every dispatch and estimate wrapper, whenever no sequence runs.

  While a sequence runs, the library that runs it is necessarily loaded, and an estimate uses it as it is. A reload never happens under a running sequence. Reloading before each dispatch keeps the library version the planner was built with, also after a client has loaded another version in between.

### 2.7 Embedded Sequencer library (change in agent_scripting)

By owner decision Sequencer.js is embedded into the Scripting Agent and is available to scripts as a static variable. The planner loads it every time it starts the plan.

**How `boot.js` is embedded today:**
- `indigo_agent_scripting.c:74-77` includes the generated `boot.js.dat` into `static char boot_js[]`, terminated by `0`.
- It is evaluated once when the interpreter heap is created (`indigo_agent_scripting.c:1254-1258`).
- `Makefile.inc:5-8` regenerates `boot.js.dat` with `indigo_hexdump` and makes the object depend on it. The Windows project runs `indigo_hexdump.exe` in a `PreBuildEvent` of every configuration (`indigo_agent_scripting.vcxproj:85-88`, `:115-118`, `:141-144`).
- `boot.js.dat` is checked in (`git ls-files`), and `.gitattributes:3-4` keeps `boot.js` and `library/Sequencer.js` LF.

**How `library/Sequencer.js` is loaded today.** Clients send its text through `AGENT_SCRIPTING_RUN_SCRIPT`, usually before every script (`Sequencer.md:20-22`). A second evaluation:
- keeps a running sequence, the flipper state, the owner and the flip settings (`Sequencer.js:663-683`, `:2157-2163`), with the message `Sequencer reloaded, the running sequence continues`;
- replaces only an idle sequencer: the LOOP properties are deleted, an owner is applied again, and the properties are enumerated again (`Sequencer.js:2164-2185`).

Reloading an idle sequencer is therefore safe. The planner never reloads under a running sequence, because the running engine would then mix old objects with new functions.

**The agent_scripting change:**
- `library/Sequencer.js.dat` is generated from `library/Sequencer.js` by `indigo_hexdump` in `Makefile.inc` and in the three `PreBuildEvent`s of the `.vcxproj`, and in the Xcode build phase that generates `boot.js.dat`. It is checked in like `boot.js.dat`, and `indigo_agent_scripting.o` depends on it.
- `indigo_agent_scripting.c` includes it as `static char sequencer_js[]`. Right after `boot.js` it defines the global `indigo_sequencer_source`: a string holding the library source, defined with `duk_def_prop()` as not writable and not configurable, so a script cannot replace it.
- The embedded copy is **not** evaluated at Scripting Agent start. The owner's sentence asks for the library to be available and for the planner to load it, not for every Scripting Agent to load it. Existing users keep today's behaviour: until a script evaluates it, `Sequence` is undefined, as now.
- Any script, the web UI's included, can load the embedded copy with `(0, eval)(indigo_sequencer_source)` instead of sending the whole text.

**Chosen form.** A read-only global string is literally "a static variable". Evaluating it stays under the control of the calling script, which can check the sequencer state first in the same evaluation. The source is also readable, for example to compare versions. The alternative, a built-in function such as `indigo_load_sequencer()` that evaluates the embedded copy, would hide the source and give scripts no choice about when the evaluation happens. The function could be added later on top of the string.

**Missing embedded library.** A Scripting Agent built before this change has no `indigo_sequencer_source`.
- EXECUTE_PLAN then ends ALERT `The Scripting Agent <name> has no embedded Sequencer library; update INDIGO on its host`.
- An estimate fails as an environment failure: the default duration is used, and the estimate is retried when a Scripting Agent with the embedded library appears (6.6).
- The planner never falls back to a library loaded by a client.

### 2.8 Site and time

- **Site.** The site comes from `GEOGRAPHIC_COORDINATES` of the related Mount Agent. The Mount Agent defines it on its own device (`indigo_agent_mount.c:2073`), publishes the effective site in `number.value` (`indigo_agent_mount.c:1273-1327`) and treats 0° N, 0° E as unset (`indigo_agent_mount.c:1300-1305`). Longitude is east-positive (`indigo_align.h:247`, `:260`).
  - Without a valid site RESCHEDULE and EXECUTE_PLAN end ALERT `No site: relate a Mount Agent with a valid site`.
  - The last valid site stays in use if the Mount Agent disappears during a process.
- **Time.** All times are UTC `time_t` from the host clock. Timeouts use `indigo_monotonic_time()`. A remote Scripting Agent is assumed to have a synchronized clock.

## 3. Task format

### 3.1 Layout

```text
// @task 0f8c2a4e-5b1d-4c7a-9f3e-2a6b8c1d4e5f
// @name M42 LRGB
// @kind ordinary
// @enabled yes
// @priority 10
// @executions 3 every 60
// @retry 1 after 30
// @target 05:35:17.3 -05:23:28
// @altitude 30
// @moon_separation 40 width 7
// @twilight astronomical
// @window 2026-11-28T18:00:00Z 2026-12-05T06:00:00Z
// @created 2026-11-28T10:12:44Z
// @state PLANNED succeeded 1/3 planned 1 outstanding 1
// @effective_duration 01:24:10 measured
// @reason -
// @last_event 2026-11-28T23:41:02Z failed execution 91aa... retried
// @execution 7b1e...-... 2026-11-28T22:28:10Z SUCCEEDED 2026-11-28T21:04:00Z 2026-11-28T22:28:10Z - - 
// @execution 91aa...-... 2026-11-28T23:40:12Z FAILED 2026-11-28T22:31:05Z 2026-11-28T23:40:12Z - - retried: Step failed: guiding did not settle
// @execution c3f0...-... 2026-11-29T19:20:00Z PLANNED 2026-11-29T19:20:00Z 2026-11-29T20:44:10Z 2026-11-29T21:55:00Z flip 

var sequence = new Sequence(planner_task.name);
sequence.precise_goto(5, planner_task.ra, planner_task.dec);
...
sequence.start();
```

In this example N = 3: one execution succeeded, one failed and was retried, one is planned. One more execution is still owed, and it has no line because nothing has happened to it yet (4.2).

- **Header and body.** The header is the maximal run of leading lines that are either `// @key value` lines or empty comment lines (`//` with only blanks). The first other line ends it. One empty line after the header is the separator. Everything after it is the body, kept byte for byte except that CRLF is normalized to LF and a leading UTF-8 byte-order mark is dropped.
- **Keys** are case-insensitive on input and written in lowercase. A key is separated from its value by blanks; trailing blanks are trimmed.
- **Errors:** an unknown key, a duplicated key other than `@execution`, a key not allowed for the kind, an empty body, a malformed value, and a header plus body longer than 16 KiB.

### 3.2 Header keys

"Kinds": O ordinary, U urgent, H hook. A key not allowed for a kind is rejected.

| Key | Syntax | Default | Validation and meaning | Kinds |
| --- | --- | --- | --- | --- |
| `@task` | `<uuid>` | allocated on ADD | canonical 8-4-4-4-12 hexadecimal, stored lowercase, unique; on an edit it must equal the edited item | O U H |
| `@name` | free text | empty | display label only, at most 127 characters, no control characters; not unique, and nothing is resolved by it | O U H |
| `@kind` | `ordinary` \| `urgent` \| `hook` | `ordinary` | cannot change after ADD | O U H |
| `@enabled` | `yes` \| `no` | `yes` | | O U H |
| `@priority` | integer | `0` | -1000..1000; higher first (6.4) | O U |
| `@executions` | `<N> [every <minutes>]` | `1` | N 1..1000, the required number of successful executions; spacing ≥ 0 between the starts of consecutive executions | O U |
| `@retry` | `<count> [after <minutes>]` | `0` | count 0..100 per task; `after` delays the task's next execution after a retried failure (4.6) | O U |
| `@duration` | `<minutes>` or `HH:MM[:SS]` | measured, estimated or 60 min (6.6) | > 0 and ≤ 24 h; an explicit value overrides the other sources | O U H |
| `@target` | `<ra> <dec>` | none | J2000; RA in hours (sexagesimal or decimal), Dec in degrees | O U |
| `@altitude` | `<min> [<max>]` | none | degrees; combined with the global band (6.3); requires `@target` | O U |
| `@airmass` | `<max>` | none | ≥ 1; requires `@target` | O U |
| `@hour_angle` | `<from> <to>` | none | hours -12..12; `from > to` wraps across 12 h; requires `@target` | O U |
| `@moon_separation` | `<degrees> [width <days>]` | none | 0..180; with `width` (0.5..30 days) the Lorentzian limit of 6.3; checked only while the Moon is up; requires `@target` | O U |
| `@moon_illumination` | `<max>` | none | percent 0..100; checked only while the Moon is up | O U |
| `@twilight` | `civil` \| `nautical` \| `astronomical` \| `none` \| `<degrees>` | `astronomical` with `@target`, otherwise `none` | the Sun must be below -6°, -12°, -18° or the given altitude | O U |
| `@window` | `<start\|-> <end\|->` | open | absolute timestamps (3.4), or `HH:MM HH:MM` for a nightly UTC window that repeats every day (`end < start` crosses midnight). Both ends use the same form. Only an absolute end expires (4.7) | O U |
| `@interrupt` | `after_current` \| `abort_current` | `after_current` | urgent only (8.2) | U |
| `@trigger` | `<TRIGGER> [<TRIGGER> ...]` | none | hooks only: the triggers the hook serves (9.1), from `STARTUP`, `SHUTDOWN`, `NIGHT_START`, `NIGHT_END`, `IDLE`, `RESUME`, `UNSAFE`, `SAFE`; case-insensitive on input, written in uppercase in this order; an unknown or repeated trigger is an error; without the key the hook is inert | H |

Read-only lines are written by the agent and ignored on input:

| Line | Content |
| --- | --- |
| `@created <ts>` | time of ADD |
| `@state <STATE> succeeded <S>/<N> planned <P> outstanding <O>` | derived state and counts (4.4); for hooks `@state <STATE>` |
| `@effective_duration <HH:MM:SS> set\|measured\|estimated\|default` | the duration planning uses (6.6) |
| `@reason <text>` | why the task has outstanding executions that are not planned, or `-` (6.8) |
| `@last_event <ts> <text>` | the latest event that concerns no record (4.9) |
| `@execution <uuid> <ts> <STATE> <description>` | one per record (3.4) |

- A hook takes none of the planning keys. `@duration` on a hook reserves its time at the night boundaries during planning and lets RESUME start early enough (9).
- `@trigger` is one line with a blank-separated list, not repeated lines. The general rule of 3.1 stays: only `@execution` may repeat, and a list on one line keeps the whole declaration visible in one place. The key is rejected on ordinary and urgent tasks. A hook's triggers change only by an edit of its task item.
- The constraint keys are `@altitude`, `@airmass`, `@hour_angle`, `@moon_separation`, `@moon_illumination`, `@twilight` and `@window`. All of them must hold at every sample point of a run (6.3).
- A task with `@target` also needs its target above the horizon and within the global altitude band (6.3).

### 3.3 Value syntax

- Numbers are decimal with `.`. Sexagesimal values are parsed with `indigo_stod()` (`indigo_bus.h:932`) and range-checked.
- Free text is UTF-8 without control characters.
- Canonical output: RA `HH:MM:SS.s`, Dec `±DD:MM:SS`, durations `HH:MM:SS`, other numbers the shortest exact decimal.

### 3.4 Timestamps and execution lines

- **Format:** `YYYY-MM-DDTHH:MM:SSZ`, UTC, exactly 20 characters. It is written with `indigo_timetoisogm()` plus `Z` (`indigo_driver.h:368`) and parsed strictly with `indigo_isogmtotime()` (`indigo_driver.h:372`). `-` means none.
- **Execution line.** It exists only for a record (4.2). It is one line of blank-separated fields; the description is last and is the only field that may contain blanks:

  ```text
  // @execution <uuid> <timestamp> <STATE> <start> <end> <latest> <flags> <description>
  ```

  | Field | Meaning |
  | --- | --- |
  | `uuid` | the execution's UUID |
  | `timestamp` | the time the ticket defines for the state: the planned start for PLANNED, the actual start for RUNNING, the completion for SUCCEEDED and FAILED, and the time of the last return for UNPLANNED |
  | `STATE` | `PLANNED`, `RUNNING`, `SUCCEEDED`, `FAILED` or `UNPLANNED` |
  | `start` | the planned start for PLANNED; the start of the run for RUNNING, SUCCEEDED and FAILED; `-` for UNPLANNED and for a FAILED record that never ran (`window expired`) |
  | `end` | the planned end (start plus effective duration) for PLANNED; the expected end for RUNNING; the actual end for SUCCEEDED and FAILED; `-` otherwise. The run length is `end − start` |
  | `latest` | the latest admissible start for PLANNED, which the executor applies (7.5); `-` otherwise |
  | `flags` | `flip` when a PLANNED or RUNNING run is expected to flip at the meridian (6.3), otherwise `-`. The field stays a list joined by `,`, so a later flag needs no format change |
  | `description` | free text, possibly empty, as in the table below |

  The timestamp repeats either the start or the end of the record. It stays because the ticket defines it, and because it lets a client sort all records by one field without knowing the state.

| State | Description |
| --- | --- |
| PLANNED | empty; for a record with data, the reason of its last return |
| RUNNING | empty, or `paused` |
| SUCCEEDED | empty |
| FAILED | `<disposition>: <reason>`. The disposition is `final`, `retried`, `retry pending` or `window expired` (4.6, 4.7). The reason is `SEQUENCE_FAILURE.MESSAGE`, `aborted by user`, `aborted externally`, `Script error: ...`, `Scripting Agent lost`, `did not stop in time`, `interrupted by planner restart, outcome unknown`, `Sequence start not confirmed` or `window ended` |
| UNPLANNED | the reason and the count, for example `missed window, latest start 21:30 (1 return)`, `interrupted by urgent task <uuid> (2 returns)`, `interrupted: unsafe (1 return)`, `dispatch refused: Another sequence is running (1 return)` |

- **The plan** is the set of PLANNED records in the task items. A client that shows the plan orders them by `start`. No separate plan list is published (5.2).

- **UNPLANNED timestamps.** An UNPLANNED line carries the time of its last return rather than `-`. A recorded UNPLANNED execution exists only because of that event (4.2).
- **Descriptions** are a single line. Control characters are replaced by blanks, and the text is cut to 512 bytes (`INDIGO_VALUE_SIZE`).
- **Order.** Lines are listed in creation order.

### 3.5 Serialization

The published form of a task is the item of `AGENT_PLANNER_TASKS` (5). It contains, in this order:

1. `@task`, `@name`, `@kind`, `@enabled`;
2. the planning, constraint and hook (`@trigger`) keys. A key with its default value is omitted, except `@executions`, and `@duration` when it is set;
3. the read-only lines `@created`, `@state`, `@effective_duration`, `@reason`, `@last_event`;
4. one `@execution` line per record. Owed executions get none;
5. an empty line;
6. the body.

The store form, which is the text saved in `.config` as a replayed ADD (11.1), adds store-only lines, one per record:

```text
// @record <uuid> disposition=<none|final|retried|pending|expired> started=<ts|-> latest=<ts|-> returns=<n> ran=<seconds|-> body=<fnv1a32>
```

The store form also adds one line per task, `// @estimate <body hash> <seconds|unknown|error> <message>`. A client parse rejects these keys as unknown.

### 3.6 Parse modes and errors

- **Client mode** (ADD and edit) skips the read-only lines and rejects `@record` and `@estimate`.
- **Store mode** accepts every key. It is used only for an ADD that comes from the configuration replay (11.1).
- **Errors.** The first error wins: `line <n>: <key>: <problem>`. The request is rejected as a whole through `indigo_reject_change()` (`indigo_bus.c:1342-1368`), with ALERT and that message.

### 3.7 ADD, edit and merge

- **ADD** (`AGENT_PLANNER_ADD_TASK`, single item `TASK`):
  - The text is parsed in client mode. A missing `@task` gets a new version-4 UUID; a present one must be valid and unused (`duplicate task <uuid>`).
  - The kind comes only from `@kind` in the text. An urgent task, for example one from an alert feed, is submitted with `@kind urgent` in its text (8.1).
  - At most 128 tasks are stored (`task limit (128) reached`).
  - A new task has no records; its N executions are owed (4.2). `@created` is set.
  - An estimate is requested (6.6), and the plan becomes dirty.
- **Edit** (writing the item `<uuid>` of `AGENT_PLANNER_TASKS`):
  - client mode; `@task`, when present, must equal `<uuid>`; `@kind` must not change;
  - the attributes and the body are replaced, and missing keys return to their defaults;
  - the records, `@created` and the other read-only lines are never taken from the request, so an older client copy cannot remove history. The last write wins for the attributes;
  - a changed body requests a new estimate; the measured duration of the old body no longer applies (6.6);
  - effects on records: 4.8.
- **Delete** (writing the item `<uuid>` empty):
  - **The rule.** An item value that is empty, or that contains only blanks, tabs, CR and LF, deletes the task. Such a value can never be a valid task, so the reading is unambiguous.
  - **Refused** while the task has a RUNNING record, through `indigo_reject_change()` (`indigo_bus.c:1342-1368`): ALERT `task <uuid> is running`. The item keeps its current serialized value, which the rejection publishes again.
  - **On success** the task, its records and its place in the internal plan are removed. `AGENT_PLANNER_TASKS` is redefined without the item, as for an ADD (5.1). The property may end with no items.
  - **Several items in one write.** A write may empty several items, and may also edit others. It is applied as a whole or not at all: one refused item (a running task, an invalid edit) refuses the whole write with the first error, and nothing changes. Emptying every item that is not running, in one write, deletes all those tasks. That covers the former delete-all case.
  - **Hooks** need no special treatment: a hook task is deleted like any other, and its triggers go with it.
- During a planning run every request waits in the queue (2.2).

## 4. Data model and state

### 4.1 Structures (internal)

```c
typedef enum { PLANNER_UNPLANNED, PLANNER_PLANNED, PLANNER_RUNNING, PLANNER_SUCCEEDED, PLANNER_FAILED } planner_execution_state;
typedef enum { PLANNER_NONE, PLANNER_FINAL, PLANNER_RETRIED, PLANNER_PENDING, PLANNER_EXPIRED } planner_disposition; // FAILED only
typedef struct {
	char uuid[37];
	planner_execution_state state;
	planner_disposition disposition;
	time_t timestamp, started, latest;   // 3.4; first actual start; latest admissible start while PLANNED
	int returns;                         // returns to UNPLANNED
	double ran;                          // run length of a SUCCEEDED record, seconds
	uint32_t body;                       // hash of the body the record ran or was planned with
	char description[INDIGO_VALUE_SIZE];
} planner_execution;
typedef struct {
	char uuid[37], name[INDIGO_NAME_SIZE];
	planner_task_kind kind; bool enabled;
	int priority, executions, retry; double spacing, retry_after, duration_set;
	... target, constraints, window, interrupt, data keys ...
	time_t created; time_t last_event_time; char last_event[INDIGO_VALUE_SIZE];
	uint32_t body_hash; double estimate; planner_estimate_state estimate_state; char estimate_message[INDIGO_VALUE_SIZE];
	char reason[INDIGO_VALUE_SIZE];      // derived by the last planning run or check (6.8)
	char *body;
	planner_execution *execution; int execution_count, execution_allocated;
} planner_task;
```

### 4.2 Recorded and derived executions

The owner's rule: an execution for which some data exists is a record and is serialized. An execution that has not run yet and has no data is derived.

- **Records** (UUID and `@execution` line):
  - PLANNED (it has a planned start), RUNNING, SUCCEEDED and FAILED executions;
  - a **recorded UNPLANNED** execution: one that returned to UNPLANNED after a missed window, a refused dispatch, or a confirmed urgent or unsafe interruption. It keeps its UUID, carries the reason in its description and consumed no retry, as the ticket requires;
  - hook occurrences.
- **Data.** An execution has data when it ran (`started` set), was returned to UNPLANNED (`returns > 0`), or has a terminal outcome. A planned start that is later withdrawn is not data.
- **Derived executions** have no record. New tasks, increases of N and allowed retries add derived executions, never records.
Counts for an ordinary or urgent task:

- S: SUCCEEDED records;
- C: FAILED records that count towards N, which are the dispositions `final`, `retry pending` and `window expired`. A `retried` failure does not count;
- P: PLANNED records;
- R: RUNNING records;
- Uᵣ: recorded UNPLANNED records.

The **outstanding count**, the executions still to be planned, is

```text
O = max(0, N − S − C − P − R)
```

It is made of the recorded UNPLANNED executions first and derived executions for the rest:

```text
derived D = O − min(Uᵣ, O)
```

If `Uᵣ > O`, which happens only after N was lowered, the surplus recorded UNPLANNED records stay, because they have data. They are not required, are never planned, and their description ends with `not required`.

- **Planning assigns a slot** to, in order: existing PLANNED records (same UUID, new time); required recorded UNPLANNED records (same UUID becomes PLANNED); new records with new UUIDs for derived executions.
- **Planning withdraws a slot** from a PLANNED record (no feasible slot in a re-plan, a plan-affecting edit, the task disabled, surplus after a decrease of N). A record without data is deleted and the execution is derived again: a withdrawn planned time records nothing. A record with data returns to recorded UNPLANNED with its UUID, timestamp and reason unchanged.
- **A missed window** of a PLANNED record is an event (7.5). The record returns to UNPLANNED with `returns + 1` and the reason.

### 4.3 Record transitions

| From | To | Trigger |
| --- | --- | --- |
| derived | PLANNED (new record) | a planning run places an outstanding ordinary execution |
| recorded UNPLANNED | PLANNED (same UUID) | a planning run places it |
| PLANNED | PLANNED (new time) | a planning run moves it |
| PLANNED without data | deleted (derived again) | no feasible slot in a re-plan; plan-affecting edit; task disabled; surplus after a decrease of N |
| PLANNED with data | recorded UNPLANNED (reason kept) | the same triggers |
| PLANNED | recorded UNPLANNED (`returns + 1`) | missed window: the latest start passed, or the constraints fail at the dispatch check; stale at EXECUTE_PLAN start |
| PLANNED (ordinary); derived or recorded UNPLANNED (urgent) | RUNNING | dispatch: RUNNING is saved to the `.config`, then the wrapper is sent (7.3). An urgent dispatch takes a recorded UNPLANNED execution of the task first, otherwise it creates a record |
| none | RUNNING (new record) | a hook occurrence |
| RUNNING | SUCCEEDED | `SEQUENCE_STATE` OK |
| RUNNING | FAILED `retried` or `final` | automatic failure (4.6) |
| RUNNING | FAILED `retry pending` | user ABORT |
| FAILED `retry pending` | FAILED `retried` or `final` | the next planning run |
| RUNNING | recorded UNPLANNED (`returns + 1`) | confirmed urgent or unsafe interruption; dispatch refused by the environment |
| derived; recorded UNPLANNED | FAILED `window expired` | the task's absolute window ended (4.7, decision Q7) |
| FAILED `window expired` | deleted (derived) or recorded UNPLANNED | an edit reopens the window; a record with earlier data becomes recorded UNPLANNED |
Hook tasks keep their last 16 terminal records; older ones are dropped. Other terminal records are kept until their task is deleted.

### 4.4 Derived task state

The task state is never stored. It is published in the task's `@state` line. It follows the owner's rules (a)-(d), with RUNNING kept for a task with an active execution.

The required executions are the N executions the task needs: the counting records (S, C, P, R) plus the O outstanding ones. When `S ≥ N`, they are N of the successful ones.

| Order | State | Condition | Owner's rule |
| --- | --- | --- | --- |
| 1 | RUNNING | R > 0 | kept by the owner |
| 2 | SUCCEEDED | S ≥ N | (a) all required executions ended successfully |
| 3 | FAILED | O = 0, P = 0, R = 0, S < N: every required execution has ended and a counting FAILED exists | (b) all required executions ended, not all successfully |
| 4 | PLANNED | P > 0 | (c) at least one execution is planned |
| 5 | UNPLANNED | O > 0, P = 0 | (d) ended executions and at least one required execution not planned. With no ended executions, this is the natural completion of the rules: a task with only outstanding executions is UNPLANNED |

- **(c) before (d).** A task with both planned and outstanding executions is PLANNED.
- **(a)/(b) never meet a planned execution.** A PLANNED record exists only while `S + C + R < N`, because surplus PLANNED records are withdrawn at once (4.7).
- **When S reaches N** while other executions are pending: outstanding derived executions cannot exist (O = 0). Surplus PLANNED records are withdrawn, and recorded UNPLANNED records stay as `not required`.
- **Hooks** have no N. Their state is RUNNING while an occurrence runs, otherwise the state of the last occurrence, or UNPLANNED before the first one.
- **Attributes beside the state.** `@enabled`, `script error`, `unreachable` and `estimating duration` are not states. They appear in `@reason` (6.8). A task with outstanding executions that cannot be planned for such a reason is UNPLANNED by rule (d).

### 4.5 Examples

| Case | N, @retry | Records | Counts | State |
| --- | --- | --- | --- | --- |
| ticket example | 2, 1 | E1 SUCCEEDED; E2 FAILED `retried`; E3 SUCCEEDED | S = 2 | SUCCEEDED (a), all three records visible |
| (a) | 1, 0 | E1 SUCCEEDED | S = 1 | SUCCEEDED |
| (b) | 2, 0 | E1 SUCCEEDED; E2 FAILED `final` | S = 1, C = 1, O = 0 | FAILED |
| (c) | 3, 0 | E1 SUCCEEDED; E2 PLANNED | P = 1, O = 1 derived | PLANNED |
| (d) | 2, 0 | E1 SUCCEEDED | O = 1 derived | UNPLANNED |
| (d), recorded UNPLANNED | 2, 0 | E1 SUCCEEDED; E2 UNPLANNED `missed window` | Uᵣ = 1, O = 1, D = 0 | UNPLANNED |
| natural completion | 2, 0 | none | O = 2 derived | UNPLANNED |
| retry raises O | 1, 1 | E1 FAILED `retried` | C = 0, O = 1 | UNPLANNED |
| budget exhausted | 1, 1 | E1 FAILED `retried`; E2 FAILED `final` | C = 1, O = 0 | FAILED |
| user ABORT, nothing else owed | 1, 1 | E1 FAILED `retry pending` | C = 1, O = 0 | FAILED until the next planning run makes E1 `retried`, then UNPLANNED |
| user ABORT, another planned | 2, 1 | E1 FAILED `retry pending`; E2 PLANNED | P = 1 | PLANNED |

### 4.6 Retry rules (decision 1)

- **Budget.** The budget is per task: `@retry count` is the number of the task's FAILED records that may be `retried`. An allowed retry raises O by one, as a derived execution. It creates no record.
- **Automatic failures** decide at once. A failure becomes `retried` while fewer than `count` records are `retried` and the window can still host an execution; otherwise it becomes `final`. Automatic failures are a sequence failure, an external abort, a script error, a start that was not confirmed, a lost Scripting Agent, a run that did not stop in time, and a restart with unknown outcome.
- **Retry delay.** `after M` delays the task's next execution until M minutes after its latest `retried` failure. The owed execution has no record that could carry its own earliest start, so the delay belongs to the task.
- **User ABORT** records `retry pending`, which counts towards N until the next planning run settles it as `retried` or `final`. The task is therefore FAILED at once when nothing else of it is planned or outstanding, as the ticket says. Otherwise it is PLANNED or UNPLANNED. The owner's rules decide this case, so no question is needed.
- **No retry is consumed** by missed windows, refused dispatches and confirmed urgent or unsafe interruptions.

### 4.7 Changes of @executions, window expiry and reachability (decision 2)

- **Increase.** O grows at once by arithmetic, and the plan becomes dirty. The new executions get records when a planning run places them.
- **Decrease.** O shrinks. While `S + C + R + P > N` and PLANNED records exist, the PLANNED record with the latest start is withdrawn (4.2). RUNNING and terminal records are never touched.
- **Minimum.** N = 1. A value at or below S is valid and makes the task SUCCEEDED.
- **Window expiry.** A task with an absolute window end has expired when `end − effective duration < now`. Rule (b) can make it FAILED only when its required executions have ended, so the design defines a transition that ends them:
  - every outstanding execution becomes FAILED `window expired`, with a new record for a derived one;
  - a PLANNED record is first unplanned as a missed window;
  - expiry is checked at each planning run, at each executor decision and at attach;
  - an edit that moves the end into the future reverses it.

  This is owner decision Q7. A nightly window never expires.
- **Reachability.** A task with `@target` is unreachable when its target can never stand within the effective altitude band (6.3). That is the case when the upper culmination `90° − |φ − δ|` is below the effective minimum, when the lower culmination `|φ + δ| − 90°` is above the effective maximum, or when the maximum is not above the minimum. An unreachable task is not planned. Its `@reason` gives the numbers, for example `unreachable: culminates at 15.3°, below the minimum altitude 20°`. A message is sent when the condition appears or its reason changes. Its outstanding executions stay outstanding, because a change of the band or the site can make it reachable again, so the task is UNPLANNED by rule (d).

### 4.8 Edits, and running work again (decision 4)

- **Metadata-only edits** (`@name`) leave the plan valid.
- **Any other edit** withdraws the task's PLANNED records (4.2) and makes the plan dirty. A RUNNING execution keeps the body it started with.
- **Disabling** is an edit of `@enabled` to `no`. It withdraws PLANNED records and does not abort a running execution. Enabling is the edit back to `yes`. There is no separate command.
- **During EXECUTE_PLAN or a pause** every edit, ADD and delete is allowed, except deleting a running task. The executor sees the change at its next decision point.
- **Running work again.** There is no reset command; its effect comes from an edit of the task item:
  - **More of the same work:** raise `@executions`. Each added execution is outstanding (4.7). The records of earlier executions stay as history and still count, so N is the total number of successful executions the task should have.
  - **A clean start without history:** delete the task (an empty item) and ADD its text again without `@task`. That gives a new UUID and no records.
- **No state needs a reset to be left.** Each former case is left by an edit:

| Situation | Left by |
| --- | --- |
| SUCCEEDED, and the work should run again | raising `@executions` |
| FAILED, retry budget exhausted (`final` failures count) | raising `@executions`, which makes executions outstanding again because `final` failures count only towards the old N. Raising `@retry` does not revise failures already settled as `final` |
| FAILED `window expired` | an edit that moves the window end into the future reverses the expiry (4.7) |
| `script error` in `@reason` | any edit of the task item, even one that writes the same text back, requests a new estimate (6.6). A body that no longer throws clears the error |
| estimate failed or `unknown`, default duration in use | `@duration` in the header, a body edit, or a successful run, whose measured duration replaces the default (6.6). A failure caused by the environment (timeout, a Scripting Agent without the embedded library) is retried when a Scripting Agent with the embedded library appears |
| `unreachable` in `@reason` | an edit of `@target` or `@altitude`, or a change of the altitude band or the site |
| recorded UNPLANNED marked `not required` after a decrease of N | raising `@executions` makes it required again |
| FAILED `retry pending` after a user ABORT | settled by the next planning run (4.6) |

### 4.9 Reasons and history

- An event that concerns a record goes into that record's description and timestamp.
- An event that concerns no record goes into the task's `@last_event` and into an agent message, for example `retried`, `retry budget exhausted` or `estimate failed: ...`.
- Why outstanding executions are not planned is derived, not an event. It is published in `@reason` (6.8).
- **Multiple interruptions of the same execution** (decision 8): the record keeps its UUID, the count `returns`, and the time and cause of the last return. `started` keeps the first start.
- **History** is the task's records. No separate history store exists (5.2).

## 5. Public properties

### 5.1 Principle: the task item is the single source of truth

- **One item per task.** A task's item in `AGENT_PLANNER_TASKS` contains everything about that task: attributes, the derived state and counts, the effective duration and its source, the reason it is not planned, the latest event, and every record with its state, time and description. A client renders the full state of a task from that one item, received in one update, without joining it with another property.
- **The plan is in the task items.** The plan is the set of PLANNED records. Each record carries its planned start, end, latest admissible start and flip flag (3.4), and a client orders them by start. Tasks and executions number in the tens, so this is cheap. Internally the agent keeps the ordered plan. This overrides the ticket's wording of a published time-ordered list of references, by owner decision.
- **No other property** repeats per-task data or binds tasks. The hook triggers are declared in the hooks' own headers (`@trigger`, 9.1). The only inherent reference between properties is the current and the next execution in `AGENT_PLANNER_STATUS`: a UUID only, with no copy of task data.
- **One update per handler.** A handler that changes several tasks, above all a planning run, applies all changes first and then publishes `AGENT_PLANNER_TASKS` in one `indigo_update_property()` call that carries every changed item. A client therefore never sees a half-applied plan. INDIGO sends only the changed items (`indigo_bus.c:1233-1271`).
- **Update order.** Within one handler the planner publishes changes in a fixed order.
  - Additions and changes: first `AGENT_PLANNER_TASKS`, then `AGENT_PLANNER_STATUS`.
  - Removals of a task or a record: first `STATUS`, then `AGENT_PLANNER_TASKS`.
  - `indigo_update_property()` calls each client in turn within one call (`indigo_bus.c:1326-1334`), and handlers on the queue run one at a time (2.2). Each client therefore receives the updates in this order.
  - The guarantee: a UUID in `STATUS` never names a task or record that the client has not yet received, or that has already been deleted.
- **The one exception** is adding or deleting a task. The item count of `AGENT_PLANNER_TASKS` changes, and INDIGO republishes the property as a delete followed by a define (`indigo_test/AGENTS.md`, configuration isolation). The planner sends the define immediately after the delete in the same handler, with no other planner update in between. A client must treat that pair as one replacement and resolve references after the define.
- **Task deletion:**
  - by writing the task's item empty (3.7); refused while the task is running. A hook task is deleted like any other task, and its triggers go with it;
  - its PLANNED records disappear with the task item itself;
  - `STATUS.NEXT` is moved to the next record before the task is removed, and `STATUS` never names a deleted record.

### 5.2 Properties

| Property | Type, perm, rule | Items | Semantics |
| --- | --- | --- | --- |
| `FILTER_RELATED_AGENT_LIST` | switch, RW, ANY_OF_MANY | agent names | standard filter property, visible; one agent per role; frozen while a process runs |
| `AGENT_START_PROCESS` | switch, RW, AT_MOST_ONE | `RESCHEDULE`, `EXECUTE_PLAN` | the two mutually exclusive processes; BUSY while running. EXECUTE_PLAN ends OK on its automatic stop or STOP, ALERT on ABORT or an error. A start request while unsafe is accepted and waits (10) |
| `AGENT_PAUSE_PROCESS` | switch, RW, ANY_OF_MANY | `PAUSE_WAIT` | during EXECUTE_PLAN: hold dispatch, and forward to a running sequence (7.6); ALERT without a process |
| `AGENT_ABORT_PROCESS` | switch, RW, AT_MOST_ONE | `ABORT`, `STOP` | `ABORT`: abort RESCHEDULE or EXECUTE_PLAN at once. `STOP`: let the current execution finish, run SHUTDOWN, end; at once while waiting; ALERT without a process. The interaction of the two items is in 7.7 |
| `AGENT_PLANNER_ADD_TASK` | text, RW | `TASK` | add a task (3.7); its kind comes only from `@kind` in the text |
| `AGENT_PLANNER_TASKS` | text, RW | one item per task, named by UUID, label `@name` (a display copy) | the published task (3.5); writing an item edits the task; writing it empty deletes the task (3.7); sorted by `@created` |
| `AGENT_PLANNER_STATUS` | text, RO | `PHASE`, `EXECUTION`, `NEXT`, `REASON`, `PLAN`, `PLANNED_AT`, `NIGHT`, `SITE`, `SAFETY`, `LAST_UNSAFE`, `BINDING` | See the items below. |
| `AGENT_PLANNER_SETTINGS` | number, RW | see below | persistent |
| `AGENT_PROCESS_FEATURES` | switch, RW, ANY_OF_MANY | see below | the planner's on/off and choice settings; persistent |

**`AGENT_ABORT_PROCESS` with STOP.**
- The property is standard (`indigo_names.h:1151-1152`), and other agents define it with the AT_MOST_ONE rule and the single item `ABORT` (`indigo_agent_imager.c:2727`, `indigo_agent_guider.c:4037`). The planner keeps the name, the rule and the `ABORT` item, so a client or script that sets `ABORT` on any agent works unchanged on the planner.
- `STOP` is a planner-specific extension of this standard property. `indigo_names.h` defines no STOP item for it, so the planner's public header defines `AGENT_PLANNER_STOP_ITEM_NAME "STOP"`.
- **State.** BUSY with `STOP` on while a STOP is in progress; BUSY with `ABORT` on while the abort procedure of 7.8 runs; afterwards OK with both items off.
- **A request is read item by item.** A request that turns both items on is treated as ABORT (7.7).

**`AGENT_PROCESS_FEATURES`.** The standard property name (`indigo_names.h:1154`) is used the way the other agents use it:

- **Convention followed:**
  - a switch, RW, ANY_OF_MANY, group `Agent`, label `Process features` (`indigo_agent_imager.c:2732`, `indigo_agent_guider.c:4043`, `indigo_agent_mount.c:2179`);
  - item names that state what "on" means, with item-name defines per agent (`indigo_names.h:1155-1175`);
  - saved in the device `.config` with `indigo_save_property()` (`indigo_agent_imager.c:480`, `indigo_agent_guider.c:488`, `indigo_agent_mount.c:245`).
- **Exclusive groups.** The guider agent already keeps groups of items exclusive in its change handler, because the ANY_OF_MANY rule cannot express it. It compares the items before and after `indigo_property_copy_values()` and turns the others off when one is newly on (`indigo_agent_guider.c:4676-4699`). The planner does the same for its night items.
- **Item names** are planner-specific and are defined in the planner's public header as `AGENT_PLANNER_*_FEATURE_ITEM_NAME`, for example `AGENT_PLANNER_OPTIMIZE_ALTITUDE_FEATURE_ITEM_NAME "OPTIMIZE_ALTITUDE"`.

| Item | On means | Off means | Default |
| --- | --- | --- | --- |
| `OPTIMIZE_ALTITUDE` | ALTITUDE strategy (6.5) | COMPACT strategy | off (COMPACT) |
| `MISSING_SAFETY_IS_SAFE` | missing safety information counts as safe (10) | it counts as unsafe | off (unsafe) |
| `AUTO_RESCHEDULE` | automatic planning between executions (6.9, decision Q1) | only manual RESCHEDULE assigns times | on |
| `NIGHT_CIVIL` | the planner's night is the Sun below -6° | | off |
| `NIGHT_NAUTICAL` | the night is the Sun below -12° | | on |
| `NIGHT_ASTRONOMICAL` | the night is the Sun below -18° | | off |

Exactly one of the three night items is on. The change handler enforces it, and the rule is applied to every request, including the configuration replay at attach:

1. The handler remembers which night item was on, copies the request (`indigo_property_copy_values()`), and then looks at the night items.
2. **Newly on.** If one or more night items are on that were off before, the first of them in the order `NIGHT_CIVIL`, `NIGHT_NAUTICAL`, `NIGHT_ASTRONOMICAL` stays on and the other two are turned off. A write that turns one item on therefore turns the others off. A write with several items on has a deterministic outcome.
3. **None on.** If no night item is on, which happens when the only on item was turned off, the item that was on before is turned on again. A night item can therefore not be switched off directly; it changes only by turning another one on.
4. **The update** publishes the corrected items with state OK. A write that only turned the active night item off receives the update with that item still on.
5. **Persistence.** The property is saved after every accepted change. A configuration with several or no night items on, for example a hand-edited file, is normalized by the same rule when it is replayed. The defaults set at attach give the "before" state of the first request.

A change of `OPTIMIZE_ALTITUDE` or of a night item makes the plan dirty (6.9). It takes effect at the next decision and never stops a running execution. A change of `MISSING_SAFETY_IS_SAFE` re-evaluates the safety state at once (10).

`AGENT_PLANNER_SETTINGS` items:

| Item | Unit | Default | Range | Meaning |
| --- | --- | --- | --- | --- |
| `MIN_ALTITUDE` | ° | 20 | 0..90 | global minimum altitude of every task with `@target` (6.3) |
| `MAX_ALTITUDE` | ° | 90 | 0..90 | global maximum altitude; 90 = no ceiling; a change with `MIN_ALTITUDE ≥ MAX_ALTITUDE` is refused |
| `NIGHT_START_OFFSET`, `NIGHT_END_OFFSET` | min | 0 | -240..240 | shift of the night ends; negative is earlier |
| `FLIP_PENALTY` | min | 10 | 0..120 | ALTITUDE only: minutes of full-quality imaging one meridian flip costs; 0 = off |
| `FRAME_OVERHEAD` | s | 10 | 0..600 | per frame in the estimate |
| `OPERATION_OVERHEAD` | s | 120 | 0..3600 | per equipment operation in the estimate |
| `SAFE_DELAY` | min | 10 | 0..1440 | safe time without interruption before an unsafe hold ends |
| `IDLE_DELAY` | min | 30 | 0..1440 | time without a start before the IDLE hook runs |
| `SLIP_TOLERANCE` | min | 5 | 0..120 | slip that makes the plan dirty |
| `CHECK_INTERVAL` | s | 30 | 1..3600 | periodic re-evaluation while waiting, and of urgent tasks while a sequence runs |
| `START_TIMEOUT` | s | 30 | 5..600 | dispatch and ownership confirmation |
| `STOP_TIMEOUT` | s | 60 | 1..3600 | time for an aborted sequence and the bound agents to stop (7.8) |

- **Persistence.** `AGENT_PROCESS_FEATURES`, `AGENT_PLANNER_SETTINGS` and the tasks (as replayed `AGENT_PLANNER_ADD_TASK` requests) are saved in the device `.config` with `indigo_save_property()` (`indigo_driver.c:744-831`). They are restored by the configuration replay that the bus starts at attach (11.1).
`AGENT_PLANNER_STATUS` items. They are agent-level only and reference tasks and executions by UUID:

| Item | Content |
| --- | --- |
| `PHASE` | `IDLE`, `PLANNING`, `ESTIMATING`, `STARTING`, `WAITING`, `RUNNING`, `STOPPING_SEQUENCE`, `PAUSED`, `STANDBY`, `UNSAFE_HOLD`, `HOOK`, `STOPPING` |
| `EXECUTION` | UUID of the running record, or empty |
| `NEXT` | `<planned start> <execution uuid>` of the earliest PLANNED record, or empty |
| `REASON` | why nothing runs now (6.8) |
| `PLAN` | the state of the plan: `VALID`, `DIRTY` (a change since the last planning run, 6.9), `STALE` (PLANNED records whose latest start has passed while no process runs), or `FAILED: <reason>` for the last planning run |
| `PLANNED_AT` | time of the last successful planning run |
| `NIGHT` | `<start> <end>` of the current or next planner night |
| `SITE` | latitude, longitude and elevation in use |
| `SAFETY` | `SAFE`, `UNSAFE`, `MISSING` or `NOT_MONITORED` |
| `LAST_UNSAFE` | time of the last unsafe report |
| `BINDING` | the role-to-agent map |

- **Results of a planning run.**
  - Manual RESCHEDULE ends `AGENT_START_PROCESS` OK with the message `Planned <p> of <q> outstanding executions until <horizon end>`, or ALERT with the reason, for example `No site: relate a Mount Agent with a valid site`.
  - An automatic run during EXECUTE_PLAN leaves `AGENT_START_PROCESS` BUSY and reports through `STATUS.PLAN`, `STATUS.PLANNED_AT` and the same message.
  - Why a task has outstanding executions without a slot is in that task's `@reason` line.
- **No other properties.** There is no separate plan, task-state, history, timeline or counter property. A plan, a history or a timeline is a client view over the records in the task items. Per-task counts are in `@state`.

### 5.3 No command property

By owner decision there is no command property. Every action on a task is a write of its item in `AGENT_PLANNER_TASKS`:

- **Enable or disable:** an edit of `@enabled`.
- **Delete:** an empty value (3.7). Several tasks are deleted by emptying their items in one write.
- **Run more of the same work:** an edit that raises `@executions`.
- **Start clean:** delete, then ADD the text again (4.8).

## 6. Planning (RESCHEDULE and automatic planning)

### 6.1 Inputs

- the enabled ordinary tasks with O > 0 or PLANNED records that are not unreachable and have no script error;
- their records, effective durations (6.6), spacing, retry delay and windows;
- the site, now (`t0`), the settings, the strategy (`OPTIMIZE_ALTITUDE` in `AGENT_PROCESS_FEATURES`), `MERIDIAN_FLIP` (2.4);
- a RUNNING execution, which occupies `[started, started + duration]`;
- the night hooks (9.2). The enabled hook tasks that declare `NIGHT_START` reserve the sum of their `@duration` at the start of the night, and those that declare `NIGHT_END` the sum of theirs at its end.

Urgent tasks are never planned. Before computing, RESCHEDULE waits for pending estimates of its candidate tasks, each for at most 10 s (6.6). The computation itself then runs without interruption.

### 6.2 Horizon and night

- **Night.** The planner's night is the Sun below the limit selected by the night item of `AGENT_PROCESS_FEATURES` (5.2), shifted by the offsets. Crossings are found by a 60 s scan and bisection to 1 s. Nights that overlap after the offsets are one night.
- **Horizon.** The horizon runs from `t0` to the later of the next sunrise and the end of the coming night. If no night starts within 24 h, the horizon is `[t0, t0 + 24 h]`, and a message reports that the night hooks do not run. A polar night that does not end within 24 h also ends the horizon at `t0 + 24 h`.

### 6.3 Feasibility

- **Grid.** `g_k = t0 + 60 k` s up to the horizon end plus the longest duration. Placement is in continuous seconds.
- **Per grid point, computed once:** the Sun altitude; the Moon RA/Dec of date and altitude; the elongation ψ; the illumination `(1 − cos ψ)/2`; the days from full moon `A = 29.53 × (180° − ψ)/360°`; and the LST. Sun and Moon positions come from `indigocat_sun_equatorial_coords` and `indigocat_moon_equatorial_coords` (`indigocat_solar_system.h:62`, `:68`).
- **Per task with `@target`:** J2000 precessed once to the equinox of date with `indigocat_precess()` (`indigocat_precession.h:35`). Per grid point: the altitude (`indigo_radec_to_altaz()`, `indigo_align.h:260`), the airmass (`indigo_airmass()`, `:207`), the hour angle (LST − RA, normalized to (-12, 12]) and the Moon separation.
- **Constraints at a point:**
  - Altitude: `alt > 0`, `alt ≥ max(MIN_ALTITUDE, @altitude min)` and `alt ≤ min(MAX_ALTITUDE, @altitude max)`.
  - Airmass at or below the limit.
  - Hour angle in range, with wrap-around.
  - Twilight: the Sun below the limit.
  - Moon, only while the Moon is up: the separation at least `D / (1 + (A / W)²)` with `width W`, or `D` without it; the illumination at most the limit.
  - Window: absolute, or nightly in UTC.
- **Feasible start** `s` for duration `d`:
  - `[s, s + d]` lies in the horizon and the window;
  - every constraint holds at all grid points inside the interval and at both ends;
  - `s` is at or after the retry delay (4.6) and after the previous start of the task plus its spacing.
- **Feasible runs.** The feasible starts form runs. The latest admissible start of a start `s` is the last start in its run.
- **Quality** of a run started at `s`: the mean over its grid points of `100 × max(0, alt) / alt_transit`, clamped to 0..100, where `alt_transit = 90° − |φ − δ|`. It is 0 without `@target`.
- **Meridian flip.** With `MERIDIAN_FLIP.ENABLED` on, a run flips when its hour angle at the start is negative and `HA_start + d × 1.0027379 / 3600 ≥ OFFSET`. This follows the documented flip behaviour (`Sequencer.md:328-342`: the Imager Agent pauses before an exposure that would end after transit shifted by the offset, and the flip happens when the Mount Agent reports `FLIP_REQUIRED`).
  - Its loss is `FLIP_PENALTY` minutes, plus the pause before the meridian, `−max(HA_start, OFFSET)` hours, when the offset is negative.
  - Without the property, or with `ENABLED` 0, no run flips.

### 6.4 Ordering criteria

Priority comes first, and priority levels are absolute: a higher level is placed before any lower one (decision Q6). Equal priorities are not strict: the next criteria decide, in this order. The result is deterministic, because the last criterion is unique.

1. `@priority`, higher first.
2. **Setting soonest:** the end of the candidate's current feasible run, meaning the time its constraints stop holding, earlier first. Tasks that become unobservable soonest go first.
3. **Altitude quality** of the run at the candidate start, higher first.
4. **Slack:** the number of feasible start minutes left in the horizon, fewer first.
5. `@created`, earlier first.
6. UUID, lexicographic.

Within one task, its executions are taken in record order: PLANNED, then recorded UNPLANNED, then derived.

### 6.5 Strategies

The strategy is chosen by the item `OPTIMIZE_ALTITUDE` of `AGENT_PROCESS_FEATURES`: off (default) is COMPACT, on is ALTITUDE.

**COMPACT** (default) is earliest-fit placement by priority level:

1. For each priority level, from the highest, the planner simulates time from `t0` over the time the higher levels left free.
2. At each instant `t`, the candidates are the level's executions that have a feasible start at `t` that does not overlap occupied time.
3. The candidate first by criteria 2-6 is placed at `t`, and `t` moves to its end. If no candidate can start, `t` advances to the next instant at which one can, or to the end of the next occupied interval.
4. A higher level is therefore never displaced by a lower one. Within a level, equal priorities compete by time and the criteria.

**ALTITUDE** plans the whole horizon for quality:

- **Value** of a run: `quality × d / 3600 − 100 × flip loss in hours`. Flip loss counts for ordinary runs only. The objective J is the sum of the values.
- **Seed.** The COMPACT plan.
- **Moves.** Three move types are applied in a fixed scan order: the plan order, ties by UUID. A move is kept when the plan stays feasible and J rises by more than 10⁻⁶.
  1. Move one execution to its best-value feasible start in free time.
  2. Exchange two adjacent executions.
  3. Insert an outstanding execution that COMPACT left unplaced, taken by criteria 1-6, at its best-value start in free time.
- **Feasibility of a move:**
  - every constraint holds for the whole run;
  - spacing and retry delays are kept;
  - no execution of any level that COMPACT placed is dropped;
  - reserved hook time is respected.
- **Priority under ALTITUDE.** It decides which executions are in the plan. Inside the plan, a lower-priority run may precede a higher one when that raises J. Equal-priority tasks compete through J, with criteria 2-6 breaking ties between moves of equal gain.
- **Budget.** The work is counted in evaluated starts, at most 20,000,000 per plan, and is not timed. The same inputs always give the same plan.
- **Fallback.** The result never has fewer executions than COMPACT. If its J is not above COMPACT's, the COMPACT plan is used.
- **Stability.** When nothing but time changed since the last plan, the existing PLANNED times are kept while they are still feasible. A plan does not drift while the executor waits for a run. A run that ends 10 s or more earlier or later than planned counts as a change.

Both strategies set each PLANNED record's start, end and latest admissible start from its feasible run (6.3), and set the flag `flip` on runs expected to flip.

### 6.6 Durations (decision 3)

The effective duration is the first available of:

1. `@duration` from the header (`set`);
2. **measured**: the run length `ran` of the latest SUCCEEDED record whose body hash equals the current body. Each record keeps the hash of the body it ran, so an edit of the body discards the measurement without deleting anything;
3. **estimated**: from the last estimate of the current body:

   ```text
   duration = exposure + frames × FRAME_OVERHEAD + operations × OPERATION_OVERHEAD + waits
   ```

   The counts come from Sequencer.js `estimate()` (2.6). The overheads are agent settings. A change of an overhead applies to later estimates;
4. **default**: 60 minutes, with a message that asks for `@duration`, when the estimate reports `unknown`, the Scripting Agent has no embedded library (2.7), or no answer comes within 10 s.

- **When estimates run:**
  - at ADD and at a body edit;
  - at any edit of a task that has a script error or a failed estimate, even an edit that writes the same text back;
  - at attach for a task without an estimate of its current body;
  - when a Scripting Agent with the embedded library appears, for estimates that failed because of the environment (timeout, no embedded library).

  They run one at a time whenever a Scripting Agent is related, also outside EXECUTE_PLAN and during a running sequence. The estimate wrapper loads the embedded library itself when no sequence runs, and otherwise uses the library of the running sequence (2.6). An estimate never needs ownership.
- **Script error.** A body that throws during the estimate gets the attribute `script error: <message>` in `@reason` and is not planned until an edit of the task item gives an estimate without an error.
- **Planning value only.** The duration is not a time limit. Limits inside a run are the body's job, through checkpoint steps such as `break_if_target_altitude_below()` (`Sequencer.md:156-161`).

### 6.7 Output, cost and mutations

- **Output:**
  - the PLANNED records with start, end, latest start and flags;
  - the re-serialized task items with `@state` and `@reason`, published in one update of `AGENT_PLANNER_TASKS` (5.1);
  - `STATUS.PLAN`, `PLANNED_AT` and `NEXT`;
  - the saved `.config`;
  - for a manual run, the end state of `AGENT_START_PROCESS`: OK or ALERT with a message (5.2).
- **Cost.**
  - COMPACT is linear in tasks × grid points: at most 128 × 1,500 target evaluations and 1,500 Sun/Moon states.
  - ALTITUDE is bounded by its budget.
  - Sub-ticket 4 measures both on 128 tasks.
- **Mutations** wait behind the run (2.2).
- **ABORT of RESCHEDULE** is checked between placement steps. The records are restored from the copy taken at the start, and the run ends ALERT `Planning aborted`.

### 6.8 Reasons

- **The task's `@reason`** is the first check that keeps an outstanding execution from a slot:
  - window: `window not open yet`, `window ends before the run can finish`, `outside of the nightly window`;
  - site: `site coordinates unknown`;
  - Sun and target: `sun above <limit>`, `target below the horizon`, `target below the altitude limit`, `target above the altitude limit`, `airmass too high`;
  - hour angle and Moon: `hour angle out of range`, `too close to the moon`, `moon too bright`.

  A check that holds at the candidate start but fails later in the run gets ` before the end of the run`. Further reasons are `no time left before <horizon end>`, `unreachable: ...`, `script error: ...`, `estimating duration` and `disabled`. It is `-` when nothing is outstanding or everything outstanding is planned.
- **`STATUS.REASON`** says why nothing runs now:
  - `<execution uuid> starts at HH:MM UTC, as planned`, `nothing can run before <horizon end>`;
  - `estimating duration`, `another sequence is running`, `stopping the running sequence`;
  - `unsafe conditions`, `no safety information, treated as unsafe`, `unsafe hold ends in <n> min`;
  - `waiting for the Scripting Agent`, `no embedded Sequencer library`, `no tasks`, `all tasks finished`.

### 6.9 Automatic planning

With `AUTO_RESCHEDULE` on (default, decision Q1) the executor runs the same algorithm at its decision points, never during a sequence, when the plan is dirty. The plan becomes dirty when:

- O grows or a record returns to UNPLANNED;
- a task is added, deleted or edited in a plan-affecting way;
- a hook task that declares `NIGHT_START`, `NIGHT_END` or `RESUME` is added, deleted, enabled, disabled, or edited in its `@trigger` or `@duration`, because those hooks reserve time or move a start;
- an urgent task or hook ends;
- `OPTIMIZE_ALTITUDE` or the night item of `AGENT_PROCESS_FEATURES`, the settings, the site or `MERIDIAN_FLIP` change;
- a run ends 10 s or more away from its planned end, or a start slips beyond `SLIP_TOLERANCE`;
- a new night begins.

## 7. Execution (EXECUTE_PLAN)

### 7.1 Start

The process starts in this order. Any failure in steps 1-3 ends it with ALERT:

1. a Scripting Agent is related and the agent namespaces are consistent;
2. a valid site exists;
3. **load and take** (2.5, 2.7). The prepare script always loads the embedded Sequencer.js, also when a library is already loaded, possibly another version loaded by a client. It replaces the idle definitions and keeps the owner and the flip settings. Then it takes ownership. The outcomes are:
   - no embedded library: ALERT `The Scripting Agent <name> has no embedded Sequencer library; update INDIGO on its host`;
   - another owner: ALERT `The sequencer is owned by <owner>`;
   - a foreign sequence runs: the library is not loaded and the foreign sequence is left alone. The start is postponed: the process stays BUSY in `PHASE STARTING`, with `REASON` `another sequence is running`. The prepare script is sent again when `SEQUENCE_STATE` leaves BUSY, and STOP or ABORT end the wait;
   - no confirmation within `START_TIMEOUT`: ALERT;
4. reserved;
5. orphans are reconciled (11.3);
6. stale PLANNED records become missed windows, and window expiry and reachability are applied;
7. with `AUTO_RESCHEDULE` on and a dirty or empty plan, planning runs;
8. safety:
   - while the conditions are unsafe, or have been safe for less than `SAFE_DELAY` after the last unsafe report (after a restart, the attach time counts as one while safety is monitored, 10), the start is postponed. The process is BUSY with `Unsafe conditions, the start waits for safe conditions`, and no UNSAFE hook runs for it;
   - otherwise the STARTUP hook runs, then NIGHT_START when the process starts during a night with work (9.2).

### 7.2 Decision point (`executor_tick`)

The first step that applies acts. Ticks run on events and every `CHECK_INTERVAL`.

1. **A sequence of this planner runs:** wait for its outcome. Only an abort with cause URGENT (8.2) or UNSAFE (10) is possible, checked on events and every `CHECK_INTERVAL`.
2. **A foreign sequence runs** (`SEQUENCE_STATE` BUSY, not dispatched by this planner): `REASON` is `another sequence is running`. An eligible urgent task aborts it (8.2); otherwise wait.
3. **An abort is stopping:** wait for 7.8.
4. **Hooks due:** run the next one by precedence (9.3). Hooks are never started during a running sequence.
5. **STOP requested:** SHUTDOWN, then end OK.
6. **Paused or in the unsafe hold:** wait.
7. **An urgent task is eligible** (8.1): RESUME first when in standby, then dispatch it.
8. **An estimate of a candidate is pending:** wait, at most 10 s per estimate. Only urgent tasks start meanwhile.
9. **`AUTO_RESCHEDULE` on and the plan is dirty:** plan.
10. **The earliest PLANNED record:**
    - its latest start has passed: missed window (7.5), and repeat this step;
    - `planned start ≤ now ≤ latest` and the constraints hold on `[now, now + d]` with fresh ephemeris: RESUME first when in standby, then dispatch;
    - otherwise wait. When nothing has started for `IDLE_DELAY` and the next planned start is further away than `IDLE_DELAY`, run IDLE once (9.2). The next tick comes at the earliest of the planned start minus the summed `@duration` of the enabled RESUME hooks (in standby), the next night boundary and `CHECK_INTERVAL`.
11. **No PLANNED record:**
    - **Automatic stop:** at least one ordinary or urgent task exists and every one of them is SUCCEEDED, FAILED or disabled. Then SHUTDOWN runs and the process ends OK with `All tasks finished`. With no task at all, the process keeps running, ready for urgent tasks.
    - **A new night:** with `AUTO_RESCHEDULE` on, when the horizon end is reached, the next night is planned and the process continues. With the option off, the process ends OK at the horizon end after SHUTDOWN, because only RESCHEDULE may then assign times.
    - **Otherwise:** wait (IDLE as above). `REASON` is `nothing can run before <horizon end>`.

### 7.3 Dispatch

1. The record becomes RUNNING (`timestamp = now`, the first start sets `started`). An urgent dispatch takes or creates its record (4.3).
2. The `.config` is saved. The task item is published, then `STATUS` (5.1).
3. The wrapper is sent (2.6) with the `planner_task` values (7.11), and `START_TIMEOUT` starts.
4. The slip `now − planned start` above `SLIP_TOLERANCE` makes the plan dirty.

### 7.4 Outcome detection

- **`RESULT` non-empty:**
  - `The Scripting Agent has no embedded Sequencer library` (the Scripting Agent was replaced by an older one during the process): the record returns to UNPLANNED (`returns + 1`, reason `dispatch refused: ...`) with no retry consumed. The process ends ALERT.
  - `Another sequence is running` (a foreign sequence started between the check and the dispatch): the record returns to UNPLANNED in the same way, and the executor continues with step 2 of 7.2.
  - Any other result: the task is at fault. The record is FAILED with the result and the retry rules apply.
- **Sequence started:** the outcome is the first `SEQUENCE_STATE` update that is no longer BUSY. The planner records its abort cause (`USER`, `URGENT`, `UNSAFE`) before it requests an abort (7.8).

| `SEQUENCE_STATE` | `SEQUENCE_FAILURE.MESSAGE` | Recorded cause | Result |
| --- | --- | --- | --- |
| OK | | any | SUCCEEDED with `ran`, even when an abort came too late |
| ALERT | non-empty | any | FAILED with the message; retry rules (`Sequencer.js:1528-1559`, `:1274`, `:1512-1516`) |
| ALERT | empty | `USER` | not reached; ABORT already recorded `retry pending: aborted by user` (7.7) |
| ALERT | empty | `URGENT`, `UNSAFE` | confirmed interruption: recorded UNPLANNED, same UUID, `returns + 1`, no retry consumed |
| ALERT | empty | none | FAILED `aborted externally` (abort request observed, `Sequencer.js:1039`) or `Sequence failed`; retry rules. After an external abort the executor pauses: `AGENT_PAUSE_PROCESS.PAUSE_WAIT` turns on with the message `Execution <uuid> was aborted by another client, the planner is paused`, and dispatch resumes only when the user turns the pause off (decision Q4) |

- Only an `AGENT_ABORT_PROCESS` abort ends Alert with an empty `MESSAGE` (`Sequencer.md:179`, `:362`; `Sequencer.js:1122-1162`).
- **Afterwards:**
  1. the `.config` is saved;
  2. the task item is published, then `STATUS`;
  3. the planner's own pause stays in effect;
  4. the next tick is scheduled.

### 7.5 Missed windows

A PLANNED record whose latest start has passed, or whose constraints fail at its dispatch check, returns to UNPLANNED with the same UUID, `returns + 1` and `missed window, latest start <time>`. No retry is consumed and the plan becomes dirty.

### 7.6 PAUSE and RESUME

- **While waiting:** dispatch is held. Windows can pass meanwhile, and then the missed-window rule applies after the resume.
- **While a sequence runs:** `AGENT_PAUSE_PROCESS.PAUSE_WAIT` is forwarded to the Scripting Agent (`Sequencer.js:1045-1065`). A resume continues the same execution.
- **A sequence that ends during a pause** is recorded normally, and the planner stays paused. A Scripting Agent pause ALERT after the sequence ended is ignored (`Sequencer.js:1066-1069`).
- **An unsafe transition** is handled even while paused (10).

### 7.7 STOP and ABORT

Both are items of the standard `AGENT_ABORT_PROCESS` (5.2).

- **STOP** (graceful):
  - no new dispatch;
  - a running execution or hook finishes and is recorded;
  - then SHUTDOWN runs, ownership is released and the process ends OK;
  - while waiting, the same happens at once;
  - urgent tasks do not interrupt the execution that STOP lets finish.
- **ABORT** (immediate):
  1. dispatch stops and pending hooks are dropped;
  2. a running execution becomes FAILED `retry pending: aborted by user` at once, and a hook FAILED `aborted by user`. A later OK does not revise the record, because the ticket requires the abort to be final at once;
  3. the abort procedure of 7.8 runs;
  4. ownership is released and the process ends ALERT. No hook runs, as the ticket defines ABORT.

  An ABORT between executions fails nothing.
- **Interaction of the two items:**
  - **ABORT during a STOP in progress** is accepted and escalates the STOP. The execution or hook that STOP was letting finish is aborted as above. If SHUTDOWN is already running, it is aborted too and recorded FAILED `aborted by user`.
  - **STOP during an ABORT** changes nothing. The abort runs in one urgent-priority handler, and a later STOP finds the process ending or ended: it is answered OK when the abort has already ended the process, otherwise it is ignored.
  - **Both items on in one write:** ABORT wins. The planner reads the request's items itself, and ABORT is the stronger action.
  - **A second STOP** while one is in progress changes nothing.

### 7.8 Stopping a sequence

The same procedure serves user ABORT, urgent and unsafe interruptions, a deleted foreign sequence, and the abort of a late start:

1. Set `AGENT_ABORT_PROCESS.ABORT` on the Scripting Agent. The sequencer aborts its agents but deliberately leaves an active Guider Agent guiding (`Sequencer.js:1140-1147`).
2. Set `AGENT_ABORT_PROCESS.ABORT` on the Guider Agent in use (bound or default name), so guiding of the interrupted target stops.
3. Wait, at most `STOP_TIMEOUT`, until `SEQUENCE_STATE` is not BUSY and `AGENT_START_PROCESS` of the Imager, Mount, Guider and solver agents in use is not BUSY. `STATUS.REASON` is `stopping the running sequence`.
4. If something is still BUSY after `STOP_TIMEOUT`:
   - the record becomes FAILED `did not stop in time`, or keeps its ABORT failure;
   - an alert message is sent;
   - SHUTDOWN is not run, because the old sequence still occupies the Scripting Agent;
   - the process ends ALERT.

### 7.9 Slip and stale plans

- **Slip.** Items are dispatched while `now ≤ latest` and their constraints hold. An overrun therefore delays later items without failing them. Large slips make the plan dirty (6.9).
- **Stale plans** are handled at the start (7.1, steps 6-7).

### 7.10 Loss of related agents

- **Scripting Agent lost:** a running execution or hook is FAILED `Scripting Agent lost` (retry rules), and the process ends ALERT.
- **Mount Agent lost:** the last valid site stays in use.
- **Auxiliary Agent lost:** safety information is missing (10).
- **Imager, Guider or Solver lost:** they are left out of the idle wait of 7.8. Steps that need them fail in the sequence, and the outcome is recorded.
- **Ownership lost:** 2.5.

### 7.11 Data labelling is the script's job

By owner decision the planner sets nothing on the Imager Agent: no object name, no FITS keyword, no folder, and it restores nothing. A task body or a hook labels its data with its own Sequencer.js steps, `set_object_name()`, `set_fits_header()`, `remove_fits_header()` and `set_directory()` (`Sequencer.md:238-242`). A base folder, for example, is set once in a STARTUP hook.

- **Identity for the script.** The wrapper of 2.6 defines the object `planner_task` before it evaluates the body, so the body can use it:

  | Field | Value |
  | --- | --- |
  | `planner_task.task` | the task UUID |
  | `planner_task.execution` | the execution UUID; empty in estimation mode |
  | `planner_task.name` | `@name`, or the task UUID when the name is empty |
  | `planner_task.run` | the ordinal of the execution among the task's records |
  | `planner_task.estimate` | `true` in estimation mode |
  | `planner_task.ra`, `planner_task.dec` | the `@target` coordinates, when given |

  String values are written into the wrapper as JSON string literals, so a quote or backslash in a name cannot break the script.
- **Example body:**

  ```js
  var sequence = new Sequence(planner_task.name);
  sequence.set_object_name(planner_task.name);
  sequence.set_directory("/data/" + planner_task.task + "/");
  sequence.set_fits_header("PLTASK", "'" + planner_task.task + "'");
  sequence.set_fits_header("PLEXEC", "'" + planner_task.execution + "'");
  sequence.precise_goto(5, planner_task.ra, planner_task.dec);
  sequence.capture_batch(20, 300);
  sequence.remove_fits_header("PLEXEC");
  sequence.start();
  ```

  FITS string values carry their own quotes, as in the example.
- **Consequence.** Nothing is restored after a run. A body that changes the folder, the object name or a keyword leaves it changed for the next execution, unless it removes or resets it in its own steps. This is the general rule of 7.12.

### 7.12 State between executions

The planner does not reset the agents between executions. Each body must set up the state it relies on: filter, binning, flip settings and so on. The meridian flip should be set once, in the STARTUP hook, because ALTITUDE plans with the current `MERIDIAN_FLIP`. A change of it makes the plan dirty.

## 8. Urgent tasks

### 8.1 Eligibility and order

- **Submission.** An urgent task is a stored task with `@kind urgent`, submitted by an ADD whose text has `@kind urgent`. The header is the only place that decides the kind. It has a UUID, records and persistence like any task, so a restart does not lose it. It is not deleted automatically when it ends.
- **Eligibility.** An urgent task is eligible when it is enabled, O > 0, its retry delay has passed, and its estimate is known. Its window and all constraints must hold on `[now, now + d]`. It never bypasses its own constraints.
- **Order.** Priority descending, then criteria 2-6 of 6.4.
- **When it runs.** Only during EXECUTE_PLAN, and never while paused, in the unsafe hold, or during the execution STOP lets finish. A submission while no process runs is accepted with the message `Urgent task queued, but EXECUTE_PLAN is not running`.
- **Records.** Urgent executions are never planned. Their record is created at dispatch, directly RUNNING, unless a recorded UNPLANNED execution of the task exists, which is taken with its UUID.

### 8.2 Interruption policy (decision 5)

The arriving task chooses with `@interrupt`; the interrupted task has no key for this.

- **`after_current`** (default, decision Q5): the active execution, ordinary or hook, finishes. The urgent task runs at the next decision point, ahead of ordinary work.
- **`abort_current`:** when an ordinary execution or a foreign sequence runs and the urgent task is eligible, the planner records the cause `URGENT` and stops the sequence (7.8).
  - A confirmed interruption returns the ordinary execution to UNPLANNED with the same UUID, `returns + 1` and no retry consumed. It later starts its sequence again from the beginning.
  - If the sequence ended OK or failed by itself first, that result is recorded.
  - A foreign sequence gets no record.
- **Never interrupted.** An urgent task never interrupts another urgent task or a hook.
- **Afterwards** the plan continues. The plan is dirty, and the slip and missed-window rules apply.

## 9. Hooks (decision 6)

### 9.1 Declaration and records

- **Declaration.** A hook is a task with `@kind hook`. It declares the triggers it serves in its own header, `@trigger NIGHT_START RESUME` (3.2). The task item is the only place the declaration lives, and it changes only by an edit of that item. No property binds tasks to triggers.
- **A hook without `@trigger`** is allowed and inert: it never runs. That lets a hook be uploaded and checked first, then activated by an edit that adds its triggers. Its `@reason` is `no trigger`.
- **Several hooks per trigger.** All enabled hook tasks that declare a trigger run for its occurrence, one after the other, ordered by `@created`, then UUID. A second declaration is not rejected: rejecting it would need a constraint across tasks at every ADD and edit, and running all of them lets independent preparations, such as the roof and the camera cooling, stay separate tasks.
- **Disabled hooks** (`@enabled no`) are skipped with the message `<TRIGGER> hook <uuid> is disabled`, once per occasion. A trigger that no enabled hook declares does nothing.
- **Records.** Each run of a hook task for an occurrence is a new record, directly RUNNING. Its description names the trigger. There are no retries. The last 16 terminal records per hook task are kept.
- **Same task twice.** When two occurrences are due one right after the other and the same hook task declares both, that task runs once for both. An example is STARTUP and NIGHT_START at a start during the night. Its record names both triggers, and the other hooks of either trigger still run in their order.
- **Interruption.** Hooks never interrupt a running execution. A hook that becomes due during a run runs at the next decision after it.

### 9.2 Triggers (only during EXECUTE_PLAN)

An occurrence of a trigger runs all hooks that declare it, in the order of 9.1. "If it fails" applies when any of those hooks fails:

- **"reported":** the failure is reported and the remaining hooks of the occurrence still run;
- **any other rule:** the remaining hooks of the occurrence are not started, and the rule is applied.

| Trigger | Runs | If it fails |
| --- | --- | --- |
| STARTUP | at the start, before any work; after a postponed start once it is safe | SHUTDOWN runs and the process ends ALERT (a half-started observatory is put away) |
| SHUTDOWN | at every end by STOP, the automatic stop or the end of the horizon; not after ABORT, a stop timeout, or when a foreign sequence or a missing embedded library blocks it (message) | process ends ALERT |
| NIGHT_START | when a planner night with work starts, meaning the plan has an execution in it; at a start during such a night, right after STARTUP; once per night. When no work exists, it is skipped with `No task can run tonight, the night start hook is skipped`, and runs later in the night if work appears | SHUTDOWN runs, process ends ALERT |
| NIGHT_END | when that night ends, only if NIGHT_START ran in it | reported |
| IDLE | once per idle period, `IDLE_DELAY` after the last start, the last night hook or the start of the process; not while the next planned start is within `IDLE_DELAY`; not in standby | reported |
| RESUME | before an ordinary or urgent dispatch in standby | SHUTDOWN runs, process ends ALERT |
| UNSAFE | once per unsafe hold, after everything was stopped (10) | SHUTDOWN runs, process ends ALERT |
| SAFE | when the hold ends during a night with work | SHUTDOWN runs, process ends ALERT |

- **Standby** starts when an IDLE or NIGHT_END occurrence runs. It ends when a NIGHT_START or RESUME occurrence succeeds, meaning all its hooks succeeded, or when work starts. RESUME runs first when an enabled hook declares it. The process starts without standby.
- **Night hooks in planning.** The NIGHT_START and NIGHT_END hooks reserve the sum of their `@duration` at the night boundaries in `STATUS.NIGHT` (6.1). They have no record until they run, because nothing has happened to them yet.
- **Hooks in an unsafe hold.** A hook aborted by the unsafe hold is recorded `aborted: unsafe` and is not a failure. An aborted STARTUP hook runs again after the hold; an aborted NIGHT_START does not.

### 9.3 Simultaneous triggers

- **Precedence.** Occurrences run in the order UNSAFE, NIGHT_END, SHUTDOWN, SAFE, STARTUP, NIGHT_START, RESUME, IDLE. The hooks of one occurrence all run before the next occurrence starts.
- **Coalescing.** At most one occurrence per trigger is pending.
- **UNSAFE cancels** pending SAFE, STARTUP, NIGHT_START, RESUME and IDLE occurrences.

## 10. Safety

- **Source.** `AGENT_AUX_SAFETY.SAFE` of the related Auxiliary Agent: IDLE means no information, OK safe, ALERT unsafe. The property is ALERT `Weather safety source lost` when every source is gone (`indigo_agent_auxiliary.c:189-191`, `:257-262`).
- **States** in `STATUS.SAFETY`:
  - `NOT_MONITORED`: no Auxiliary Agent related; this counts as safe;
  - `SAFE`;
  - `UNSAFE`;
  - `MISSING`: absent property, IDLE or BUSY light, or the property in ALERT. It counts as unsafe, or as safe when the item `MISSING_SAFETY_IS_SAFE` of `AGENT_PROCESS_FEATURES` is on (default off, so unsafe). Missing information counts as an unsafe report only after the light has been OK or ALERT once since attach. Before that the planner waits without refreshing the time of the last unsafe report.
- **Unsafe hold.** Every unsafe report, even a short one, starts or prolongs the hold at once, without debounce:
  1. a running ordinary or urgent execution is stopped with cause `UNSAFE` (7.8). A confirmed interruption returns it to UNPLANNED with the same UUID and no retry consumed;
  2. a running hook other than SHUTDOWN, NIGHT_END and UNSAFE is stopped and recorded `aborted: unsafe`;
  3. a foreign sequence that runs at that moment is stopped, with the message `A sequence started by hand was aborted by unsafe conditions`. One started during the hold is left alone, because it may be the operator closing the roof;
  4. UNSAFE runs once per hold;
  5. during the hold no ordinary execution, urgent task or hook starts, except UNSAFE and NIGHT_END at dawn;
  6. STOP, ABORT and the automatic stop work as usual.
- **End of the hold.** The hold ends at the first decision after the conditions have been safe for `SAFE_DELAY` without interruption. Every unsafe report restarts the delay. `STATUS.REASON` shows `unsafe hold ends in <n> min`.
  - In a night with work, SAFE runs.
  - Otherwise, or without a SAFE hook, the executor continues in standby, and NIGHT_START or RESUME prepares the equipment when it is needed.
  - When STARTUP has not run yet, STARTUP runs instead of SAFE.
- **After a restart** (decision Q8): the time of the last unsafe report is not persisted. Instead it is set to the time of attach, as if the conditions had been reported unsafe at the restart, because the conditions while the server was down are unknown. While safety is monitored, work therefore starts only after the conditions have been safe for `SAFE_DELAY` after the restart. With `NOT_MONITORED`, nothing waits.
- **Outside EXECUTE_PLAN** safety is only published.

## 11. Persistence and restart reconciliation (decision 9)

### 11.1 Saving and loading through the device `.config`

The planner's model is persisted the standard way, in the device's INDIGO configuration file. The planner has no files of its own. The save and load code is a small `save_config()` in `indigo_agent_planner.c`, using the store form serializer and parser of `indigo_agent_planner_task.c`.

**Mechanisms used.**

- **Long texts.** `indigo_save_property()` writes a writable, visible property as a `newTextVector` request into the open configuration file (`indigo_driver.c:744-831`). Long text values are written whole: the value comes from `indigo_get_text_item_value()` (`indigo_driver.c:787`), and `indigo_xml_escape_b()` with index 5 uses its growing buffer for long strings (`indigo_xml.c:1895-1934`).
- **Replaying dynamic items.** The Scripting Agent persists its dynamic scripts this way. Its `save_config()` renames each script property temporarily to `AGENT_SCRIPTING_ADD_SCRIPT`, saves it and renames it back. On load the replayed ADD creates the script again, and a restoring request is recognised by the client name `CONFIG_READER` (`indigo_agent_scripting.c:104-128`, `:1330-1349`).
- **The replay** is started by the bus itself. Right after a device's attach callback, `indigo_attach_device()` sends it `CONFIG.LOAD` with a NULL client (`indigo_bus.c:884-893`), and the base handler starts `start_config_restore()` (`indigo_driver.c:1633-1634`, `:695-729`). The restore:
  - parses the file and replays each saved request in file order through `indigo_change_property(&restore->client, ...)`, on a background handler (`indigo_driver.c:636-693`, `:657`);
  - skips a property the device does not define, has hidden or has read-only (`:646-650`);
  - waits for an update after each request. A request without any update within 5 s is skipped (`CONFIG_RESTORE_ACK_TIMEOUT`, `:539`, `:666-669`), and one answered with ALERT is skipped (`:569-571`, `:661-662`). Skipped names are reported as `Configuration restored, except '...'` (`:684-691`);
  - fails as a whole after 120 s (`:724`, `:686-687`);
  - keeps `CONFIG` BUSY until it ends (`:717`, `:683-685`).

  The planner therefore does not call `indigo_load_properties()` at attach, which would replay the file a second time.

**Save form: one replayed ADD per task.**

- Each task is saved as a temporary copy of `AGENT_PLANNER_ADD_TASK` whose `TASK` item holds the task's full store form (3.5). That is the published text plus the `@record` and `@estimate` lines, with `@task`, `@created`, `@last_event` and every `@execution` line.
- `AGENT_PLANNER_TASKS` itself is never saved. Its items do not exist at attach, so replayed edits of them would be refused as unknown tasks.
- The order in the file is `AGENT_PROCESS_FEATURES`, `AGENT_PLANNER_SETTINGS`, then the tasks in `@created` order. The restore replays in file order, so features and settings are in place before the first task arrives.

**How records survive: the replay can be told from a client.**

- A request is a replay when the client is not NULL, `client->is_remote` is false, `client->name` is `CONFIG_READER`, and the planner's own `CONFIG` is BUSY.
- The restore client is allocated zeroed by `indigo_safe_malloc()` (`indigo_bus.h:1043-1052`), so its `is_remote` is false. It is named `CONFIG_READER` (`indigo_driver.c:700`).
- A network client can choose its own client name with the `client` attribute of `getProperties` (`indigo_xml.c:252-253`, `indigo_json.c:194-195`), so the name alone is not proof. However, the server adapters set `is_remote` for TCP clients (`indigo_driver_xml.c:62`, `indigo_driver_json.c:56`).
- Only code inside the same process can pass this test without being the restore. That code already has the same trust as any driver.
- During a replay, ADD parses the text in store mode (3.6): `@created`, `@last_event`, `@execution`, `@record` and `@estimate` are accepted and rebuild the task with its records. Outside a replay these lines stay ignored or rejected, as for every client, so history integrity is unchanged. The test is a technical fact, so no open question is needed.

**Answering the replay.** A replayed ADD is processed at once and answered with an update of `AGENT_PLANNER_ADD_TASK` within the 5 s window:

- OK when the task was created;
- ALERT when it was refused, for example over the 128-task limit, an existing UUID, or a parse error.

A refused entry is skipped and reported by the restore. The planner adds its own message naming the UUID, when the parse got as far as `@task`. The raw text of a refused entry is kept in memory and saved again verbatim at the end of the file, so a damaged or newer-format entry is not lost by the next save. It is reported again at every load.

**Non-task state.**

- The plan-dirty flag is derived: after a load the plan counts as dirty.
- The time of the last unsafe report is derived: it is the attach time (10, decision Q8).
- No other state needs persisting, and no new property is added.

**When the file is written.**

- The whole `.config` is rewritten synchronously on the queue after every mutation and every record transition. RUNNING is written before the dispatch.
- The cost is one file rewrite of up to a few megabytes (128 tasks of up to 16 KiB plus records) per event, at the rate of user actions and execution events.
- Nothing is saved while the planner's `CONFIG` is BUSY. After a restore that ended with ALERT (time-out or skipped entries), automatic saving is suspended so the incomplete state does not overwrite the file. `STATUS.REASON` and a message say so, and an explicit `CONFIG.SAVE` request resumes saving.

**CONFIG and profiles.**

- `CONFIG` and `PROFILE` stay hidden, as in every filter agent (`indigo_filter.c:304-305`), but requests to them still work.
- `CONFIG.SAVE` writes the same content as the automatic save.
- `CONFIG.LOAD` is refused with a message while a process runs or a task is RUNNING. Otherwise the planner deletes all its tasks and then lets the base restore replay the file. A LOAD therefore replaces the task list.
- `CONFIG.REMOVE` removes the file. The tasks in memory stay, and the next mutation writes a new file.
- The selected profile chooses the file (`indigo_driver.c:760-767`), so switching the profile and then loading switches the task list as well.

**Loading summary.**

1. `AGENT_PROCESS_FEATURES`, with the night items normalized (5.2), and `AGENT_PLANNER_SETTINGS` arrive first.
2. Then the tasks with their records, up to 128.
3. When `CONFIG` leaves BUSY, the planner recomputes the derived state, marks the plan dirty and requests the missing estimates.
4. The reconciliation of 11.3 then runs when the Scripting Agent appears.

Hook triggers come back with their tasks, so no reference can dangle.

### 11.2 What restarts

The process state is not persisted. After a restart the agent is IDLE, and EXECUTE_PLAN must be started again. PLANNED records stay, and the next start handles the stale ones. Standby is not kept.

### 11.3 A stored RUNNING execution

| `AGENT_PLANNER_DISPATCH` | `SEQUENCE_STATE` | Resolution |
| --- | --- | --- |
| this planner, `TOKEN` = stored UUID, `RESULT` empty | BUSY | **Orphan**: kept RUNNING and monitored until it ends. The outcome rules of 7.4 apply, with no cause recorded. A later EXECUTE_PLAN adopts it. Ownership is kept until the orphan ends, then released |
| the same | not BUSY | FAILED `interrupted by planner restart, outcome unknown`; retry rules |
| absent or another token | any | the same |

An execution still unresolved at the next RESCHEDULE or EXECUTE_PLAN gets the last row. The retry budget bounds the repetition of a body that makes the Scripting Agent fail.

## 12. Decisions on the open design decisions 1-9

1. **Retry.**
   - The budget is per task. An allowed retry raises the outstanding count, with no record.
   - Automatic failures decide at once; a user ABORT records `retry pending` until the next planning run.
   - The derived state leaves FAILED when O > 0 again (4.4-4.6).
2. **Minimum `@executions`.**
   - N ≥ 1, and values below S are accepted.
   - Changes are arithmetic on O; a decrease withdraws surplus PLANNED records, latest first (4.7).
3. **Horizon, tie-breaking, duration, latest start.**
   - The horizon ends at the later of sunrise and the end of the night, with a 24 h fallback.
   - The ordered criteria are in 6.4.
   - The duration is set, measured, estimated or the default (6.6).
   - The latest start is the end of the feasible run (6.3).
4. **Edits during the process.**
   - Everything is allowed except DELETE of a running task.
   - A plan-affecting edit withdraws PLANNED records; a running execution keeps its body (4.8).
   - Urgent work arrives by ADD (8.1).
5. **Urgent tasks.**
   - The default is `after_current` (decision Q5).
   - The order is priority, then the criteria.
   - There is no interruption of urgent tasks or hooks.
   - Urgent tasks wait while paused or in the hold (8).
6. **Hooks.**
   - A hook declares its triggers in its own header (`@trigger`); there is no binding property.
   - All enabled hooks of a trigger run, ordered by `@created`, then UUID; one record per run, 16 kept per hook.
   - Night hooks, standby, idle, precedence and failure rules are in 9.
   - The unsafe hold is in 10. Missing information counts as UNSAFE by default; `SAFE_DELAY` is 10 min.
7. **Roles.**
   - Scripting is required for execution and estimates, and Mount for planning.
   - The others are optional; one agent per role; default names for unbound Imager and Guider; automatic solver (2.3).
8. **Identity and formats.**
   - Version 4 UUIDs for tasks and records; duplicate task UUIDs are rejected.
   - Timestamps `YYYY-MM-DDTHH:MM:SSZ`.
   - Only the first error is reported, in one line.
   - Interruptions keep the UUID with a count and the last cause (3.4, 4.9).
9. **Persistence.**
   - The standard device `.config` holds the features, the settings, and each task as a replayed ADD with its records and estimate. Records are accepted only from the recognised replay (11.1). The plan-dirty flag and the time of the last unsafe report are derived.
   - Reconciliation by the dispatch marker, with orphans monitored (11).

## 13. Decisions on the review findings in the design-input note

1. **Plan never repairs itself.** Adopted with a change: `AUTO_RESCHEDULE` plans at decision points, never during a sequence (6.9). It replaces the ticket's rule that re-planning needs the end of EXECUTE_PLAN, by owner decision Q1. With the option off, the process ends at the horizon end.
2. **Derived task state.** Always derived. The precedence is replaced by the owner's rules (4.4). Further changes:
   - unplanned executions without data are derived (4.2);
   - a window that has ended ends its executions explicitly as `window expired` (4.7, decision Q7).

   The immediate retry for automatic failures, the deferred retry for user ABORT and the per-task budget are adopted.
3. **Abort causes.** Adopted, with two changes:
   - external aborts are also detected by the Scripting Agent's `AGENT_ABORT_PROCESS` turning BUSY;
   - an external abort records FAILED and pauses the executor (7.4, decision Q4).

   Fact check: the note is right that the cause is not on the bus. An abort and a failure can be told apart by `SEQUENCE_FAILURE.MESSAGE` alone.
4. **@task UUID, @name.** Adopted. `@name` is only a label (3.2).
5. **Repeat spacing and retry delay.** Adopted. `after` delays the task's next execution, because the owed execution has no record (4.6).
6. **One property per task.** Rejected. The premise that every update sends every item is wrong: `indigo_bus.c:1233-1271` marks only changed items, including long texts (`indigo_bus.c:2312-2331`), and the adapters send only those (`indigo_xml.c:2279-2284`, `indigo_json.c:980`). The single list stays and is now the only per-task property (5.1). The proposed separate state property is dropped, because the derived state is in the task item.
7. **STOP and PAUSE_WAIT.** Changed by owner decision. There is no STOP process property (`indigo_names.h:1114-1152`) and no separate planner property either: `STOP` is a second item of the standard `AGENT_ABORT_PROCESS`, a planner-specific extension (5.2, 7.7). `PAUSE_WAIT` is adopted. The planner's own properties are named `AGENT_PLANNER_*` (decision Q3).
8. **Urgent tasks and hooks.** Adopted: `@kind`, `@interrupt` with default `after_current`, urgent executions outstanding until dispatch, no interruption of urgent tasks or hooks, 16 hook records. Changed: urgent order by priority and criteria. An urgent task is submitted by ADD with `@kind urgent` in its text, and no second property item decides the kind (8.1).
9. **Selected task plus command.** Rejected, and by owner decision no command property exists at all (5.3):
   - enable and disable is an edit of `@enabled`;
   - delete is an empty write of the task's item (3.7);
   - running work again is an edit that raises `@executions`, or a delete and a new ADD (4.8);
   - RESET is dropped without a replacement, and no state needs it to be left (4.8).
10. **Sequencer ownership.** Adopted, with the embedded library loaded in the same script as the take (2.7, by owner decision), the dispatch marker, the namespace rule and the stale-ownership release (2.5-2.6).
11. **Slip and stale plans.** Adopted (6.3, 7.1, 7.9).
12. **Site source.** Adopted and verified: `GEOGRAPHIC_COORDINATES` on the Mount Agent (`indigo_agent_mount.c:2073`, `:1323-1327`).
13. **Scope.** Adopted with the breakdown in 16. The CHANGELOG entry is written when the release is prepared, under `## New drivers:`.
14. **Minor.**
    - A decrease withdraws surplus PLANNED records, latest first; only those without data disappear.
    - The minimum is N ≥ 1, not `SUCCEEDED + RUNNING`.
    - Mutations during planning are queued, not rejected.
    - Planning runs on the handler queue.

## 14. Comparison with other scheduling systems

### 14.1 Method

- **This chapter compares; it does not propose code reuse.** It is the only place in this document that refers to the INDIGO Scheduler Agent (`indigo_drivers/agent_scheduler`, here agent_scheduler).
- **agent_scheduler** is described from its sources and its documents:
  - `doc/SCHEDULER.md`, the design;
  - `indigo_docs/INDIGO_SCHEDULER_GUIDE.md`, the user guide;
  - `doc/SCHEDULER_COMPARISON.md`, the comparison. Its own text says its descriptions of other tools come "from their public documentation and their widely known behaviour" and that its scores are "a judgement" (`SCHEDULER_COMPARISON.md:20`, `:259`). It was used only as a lead: no claim or score is copied from it unverified.
- **One statement of that comparison is out of date.** It says the Scripting Agent is fixed to the local one (`SCHEDULER_COMPARISON.md:213`), but the design and code configure every agent through `AGENT_SCHEDULER_AGENTS` (`SCHEDULER.md:102-110`, `indigo_names.h:1614-1627`).
- **External systems** are described from the public sources in 14.2. Plain text in the tables is documented in those sources, text in *italics* is my characterization, and "not verified" means the cell could not be confirmed from an accessible source.
- **Access problems.**
  - The ACP vendor sites refused connections.
  - The Denny (2004) paper was an unreadable image PDF.
  - Several Gemini pages returned 403.
  - Those cells rest on search-result excerpts of the vendor pages, which are named as such.
- **No scores.** There is no numeric ranking; the comparison is feature by feature.

### 14.2 Profiles

Each profile gives the scheduling approach, the unit of work, constraints, repeats and progress, failures, urgent work, weather and safety, automation hooks, operation without an operator, and persistence, as far as verified.

**agent_planner (this design).**

- **Approach:** a precomputed plan of specific executions. COMPACT is earliest fit by priority level. ALTITUDE optimizes altitude quality with a flip penalty (6.5). The executor applies a latest start and re-plans automatically (decision Q1).
- **Unit:** a task (UUID) with execution records (UUID). Owed executions are derived.
- **Constraints:** a global altitude band and unreachable detection, airmass, HA with wrap, Lorentzian Moon separation, illumination, twilight, absolute and nightly windows, all over the whole run.
- **Repeats:** `@executions N every M`; progress is counted in successful executions, not frames.
- **Failures:** a per-task retry budget and delay; reasons per record.
- **Urgent:** `@kind urgent` with `@interrupt`.
- **Safety:** an unsafe hold with delay.
- **Hooks:** eight triggers, including night and idle, declared in each hook task's own header (`@trigger`). Several hooks may serve one trigger.
- **Unattended:** multi-night until all tasks are done.
- **Persistence:** the device `.config`, with each task replayed as an ADD that carries its records; dispatch-marker reconciliation.

**agent_scheduler** (sources in 14.4).

- **Approach:** dispatch at each decision with a score (`SCHEDULER.md:683-709`). COMPACT is greedy (default, `indigo_agent_scheduler.c:4183`). VISIBILITY plans the night with a dynamic programme, seeds and local search under a work budget, at most 64 runs (`SCHEDULER.md:710-758`, `indigo_agent_scheduler_plan.h:41-45`). It reports 79.6 % weighted quality against 68.7 % for COMPACT on 1000 random nights (`SCHEDULER.md:758`).
- **Unit:** a task named by `@task`, unique, with task-level states QUEUED, WAITING, RUNNING, RETRY, REPEAT, DONE, FAILED and EXPIRED (`indigo_agent_scheduler.c:216-225`) and run counters. There is a separate history of 200 runs (`indigo_agent_scheduler.c:61`).
- **Constraints:** as listed in `SCHEDULER.md:185-242`, with a global altitude band and UNREACHABLE (`SCHEDULER.md:422-423`).
- **Repeats:** `@repeat N every M`.
- **Failures:** `@retry` and RETRY.
- **Urgent:** `@priority urgent` or a non-stored submission property, with `@preempted` (`SCHEDULER.md:454-464`, `:868-884`).
- **Safety:** an unsafe hold with `SAFE_DELAY` 10 min; missing information counts as safe by default (`indigo_agent_scheduler.c:4139`, `:4190`).
- **Hooks:** eight, bound to task names through the `AGENT_SCHEDULER_HOOKS` property, one task per trigger (`SCHEDULER.md:399`, `:560-636`).
- **Unattended:** multi-night, stopping when all tasks have finished (`SCHEDULER.md:558`).
- **Persistence:** replay of the `.config` (`SCHEDULER.md:480-529`).

**Ekos Scheduler** (KStars). Source: https://kstars-docs.kde.org/en/user_manual/ekos-scheduler.html; licence GPL (https://github.com/KDE/kstars).

- **Approach:** the Greedy algorithm (default) replans every second and starts the highest-priority job whose constraints hold, possibly preempting the running job. Priority is the row order.
- **Unit:** jobs in a `.esl` list with `.esq` capture sequences.
- **Constraints:** altitude, Moon separation, twilight, artificial horizon, weather.
- **Repeats:** sequence completion, repeat N times, until terminated, until a time; "remember job progress" counts the images on disk.
- **Weather:** Ok, Warning (imaging suspended), Alert (soft shutdown) with a grace period.
- **Hooks:** pre- and post-startup and shutdown queues and scripts.
- **Not verified:** failures and retries, ToO, pause.

**N.I.N.A. Target Scheduler.** Source: https://tcpalmer.github.io/nina-scheduler/concepts/planning-engine.html; licence MIT (https://github.com/tcpalmer/nina-scheduler).

- **Approach:** a dispatch scheduler that "plans only the next step": a Target Plan or a Wait Plan, with stickiness to the previous target and a scoring engine of weighted rules. The rules are Target Switch Penalty, Meridian Window Priority, Percent Complete, Priority, Setting Soonest, Meridian Flip Penalty, Mosaic Completion and Smart Exposure Order.
- **Unit:** project, target and exposure plans in a database.
- **Constraints:** a custom horizon or minimum altitude, a maximum altitude, a meridian window, and Moon avoidance and twilight per exposure template.
- **Progress:** per exposure plan, with an image grader that changes the remaining count.
- **Each target plan** carries a hard stop time.
- **Not verified:** urgent work, weather, retries, hooks.

**ACP Scheduler** (ACP Expert). Sources: http://scheduler.dc3.com/, https://acprefguide.dc3.com/, http://solo.dc3.com/ar/RefDocs/HelpFiles/ACPScheduler81Help/RelNotes.htm and https://articles.adsabs.harvard.edu/pdf/2004SASS...23...35D, all known from search excerpts.

- **Approach:** a "just in time" dispatch scheduler.
- **Constraints:** per observation (airmass, seeing, Moon elongation, plug-in constraints, sky condition). A plan is deferred when its constraints would not hold over the whole estimated observation time. Lorentzian Moon avoidance always allows a target while the Moon is down (release notes).
- **Hooks:** Startup, Shutdown and Weather Safety scripts (reference guide).
- **Licence:** commercial.
- **Not verified:** data model details, ToO, retries, persistence.

**Voyager RoboTarget.** Sources: https://software.starkeeper.it/voyager-advanced/, https://software.starkeeper.it/, https://wiki.starkeeper.it/.

- **Approach:** a "configurable scheduler" with "advanced logic and a powerful relational database".
- **Constraints:** custom horizons as altitude constraints; Lorentzian Moon avoidance with 3 profiles by filter type.
- **Operation:** progress management; RoboTarget Manager for local or remote, encrypted management of several observatories; DragScript automation; watchdogs and auto resume.
- **Licence:** commercial (Advanced).
- **Not verified:** the selection algorithm, priorities, urgent work, safety behaviour.

**Sequence Generator Pro.** Sources: https://help.sequencegeneratorpro.com/Sequencing/HowTheSequenceSelectsWork.html, https://help.sequencegeneratorpro.com/Sequencing/Recovery.html.

- **Approach:** targets run from top to bottom and are "sticky"; start and end times per target; events in order.
- **Recovery:** Sequence Recovery (60 s, then every 10 min, abort after 90 min), Target Recovery (skip), Restart on Safe (end the sequence, then restart after 5 min safe).
- **Licence:** commercial.
- **Not verified:** urgent work.

**APT SessionCraft.** Source: https://astrophotography.app/usersguide/session_control.htm.

- **Approach:** plans executed by triggers: at a time, at an altitude, at the end of deep-sky darkness, of astronomical night or of night. Priority is ascending; one plan runs at a time; triggers are checked after the current exposure.
- **Safety:** a "Not Safe Conditions" trigger overrides the others.
- **Persistence:** triggers are remembered between sessions.
- **Platform and licence:** Windows; free demo, paid full version.

**RTS2.** Sources: https://ar5iv.arxiv.org/html/1005.1014, https://lascaux.asu.cas.cz/~mates/publ/2005NCimC..28..735J.pdf (search excerpt), https://github.com/RTS2/rts2.

- **Approach:** the selector does dispatch scheduling by merit function; observers fill queues in the executor.
- **Urgent:** designed for fast GRB reaction; device priority lets a process interrupt the running observation.
- **Safety:** a bad-weather state bit requests a controlled shutdown; missing mandatory devices count as bad weather.
- **Architecture and licence:** distributed device servers and clients over TCP with a database; LGPL library, GPL drivers.

**LCO.** Sources: https://lco.global/documentation/special-scheduling-modes/, https://lco.global/observatory/scheduling, https://arxiv.org/abs/1503.07170, https://github.com/observatorycontrolsystem/adaptive_scheduler (GPL-3.0), https://observatorycontrolsystem.github.io/integration/scheduler.

- **Approach:** the network is scheduled as one entity by an integer linear programme maximizing the priority of scheduled requests, using OR-Tools with SCIP, CBC or Gurobi. Defaults: 7-day horizon, 300 s slices, a loop every 60 s, re-solved when requests arrive.
- **Requests:** windows, maximum airmass, minimum lunar distance, maximum lunar phase, seeing, transparency.
- **Failures:** observations failed by weather or technical problems are rebooked on another telescope.
- **Urgent:** Rapid Response interrupts running observations (median 6 min); Time Critical gets high priority.

**Rubin.** Sources: https://ar5iv.labs.arxiv.org/html/1810.04815, https://tstn-035.lsst.io/, https://github.com/lsst/rubin_scheduler (GPL-3.0).

- **Approach:** a feature-based, memoryless policy. Each decision takes the argmin of weighted basis functions and is "not a lookahead". The features include slew and filter change, cloud visibility, and 5σ depth from seeing and sky brightness.
- **Cadence:** revisit windows and visit caps.
- **Urgent:** a ToO survey and alert producer; manual ToOs through the ScriptQueue.

**ZTF.** Sources: https://arxiv.org/abs/1905.02209, https://github.com/ZwickyTransientFacility/ztf_sim (BSD-3-Clause).

- **Approach:** an integer linear programme plans a whole night over time blocks with an airmass, seeing and sky-brightness metric, minimizes filter changes, then optimizes slews.
- **Not verified:** ToO and weather.

**ESO VLT.** Sources: https://www.eso.org/sci/observing/phase2/SMSpecial/RRMObservation.html, https://www.eso.org/sci/observing/phase2/SMPhilosophy.html, https://www.eso.org/sci/observing/phase2/SMGuidelines/ConstraintsSet.html.

- **Approach:** a service-mode queue that adapts continuously, highest-priority programmes first.
- **Unit:** OBs with constraints: Moon distance, lunar illumination, airmass, image quality, transparency, twilight, PWV. The constraints are locked after approval, and executions are graded against them.
- **Urgent:** RRM ends the ongoing observation and has overriding priority.

**Gemini.** Sources: https://webarchive.gemini.edu/sciops/ObsProcess/ObsProcQRActivation.html, https://webarchive.gemini.edu/sciops/ObsProcess/obsConstraints/obsConstraints.html, the automated scheduler design at https://gemini.edu/files/software/Operations%20Development/Scheduler%20Design%20Review/5%20-%20FR_%20Gemini%20Automated%20Scheduler%20Software%20Design%20-%20Public.pdf.

- **Approach:** a queue by rank band and the poorest acceptable IQ, CC, SB and WV, with timing windows. An automated scheduler for both sites with relative timing constraints is designed.
- **Urgent:** Rapid ToO can interrupt ongoing observations, with a minimum response of about 20 min.

**ALMA.** Sources: https://spiedigitallibrary.org/conference-proceedings-of-spie/5493/0000/Scheduling-simulation-in-ALMA/10.1117/12.549382.full (search excerpt), https://arxiv.org/pdf/2101.03427, https://arxiv.org/pdf/2304.08318.

- **Approach:** dynamic scheduling chooses the best scheduling block from current conditions and telescope state, with PWV octiles as reference.
- **Executions:** an SB cannot be stopped and restarted. Each execution produces a new execution block, grouped until the PI's goals are met. Quality is assessed by the Astronomer on Duty.

### 14.3 Cross-system tables

Abbreviations: Plan. = agent_planner, Sched. = agent_scheduler, n.v. = not verified.

| Axis | Plan. | Sched. | Ekos | NINA TS | ACP | Voyager | SGP | APT | RTS2 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Model | precomputed plan; COMPACT or ALTITUDE | dispatch with score; COMPACT or VISIBILITY plan | greedy re-plan every second | dispatch, next step | dispatch | n.v. | sequential list | triggers | dispatch by merit |
| Optimizer | earliest fit; local search on quality with flip penalty, counted budget | greedy; DP plus local search, budget, ≤ 64 runs | *none* | weighted rules | n.v. | n.v. | *none* | *none* | merit function |
| Unit and identity | task UUID; execution records with UUIDs | task by unique name; counters; separate run history | job in a list | project, target, exposure plan | n.v. | target, shots | target, events | plan, trigger | target, observation |
| Priority | numeric, then ordered criteria (6.4) | class plus level, weighted score, list order | row order | rule weights | n.v. | n.v. | list order | trigger order | merit |
| Whole-run constraints | yes | yes | n.v. | hard stop time | yes (deferral) | n.v. | n.v. | no | n.v. |
| Horizon profile | no | no | yes | yes | n.v. | yes | n.v. | no | n.v. |
| Per-filter constraints | no | no | n.v. | yes | n.v. | Moon profiles by filter | n.v. | no | n.v. |
| Frame goals, grading | no | no | images on disk | yes | n.v. | progress | frame counts *(char.)* | no | n.v. |
| Retry | per-task budget and delay | `@retry` | n.v. | n.v. | n.v. | auto resume | recovery types | n.v. | n.v. |
| Urgent interrupts work | yes | yes | higher-priority job preempts | n.v. | n.v. | n.v. | n.v. | no | yes |
| Safety hold with delay | yes | yes | warning and alert levels | n.v. | weather script | n.v. | Restart on Safe | trigger | bad-weather state |
| Night and idle hooks | yes, declared in the hook's header, several per trigger | yes, bound by name in a property, one per trigger | startup and shutdown | n.v. | startup and shutdown | n.v. | end of sequence | night triggers | n.v. |
| Pause | yes | no | n.v. | n.v. | n.v. | n.v. | yes *(help page title)* | trigger pause | n.v. |
| Persistence | config replay with records | config replay | `.esl` files | database | n.v. | database | sequence files | triggers saved | database |
| Client interface | INDIGO properties | INDIGO properties | KStars GUI *(char.)* | N.I.N.A. GUI *(char.)* | n.v. | remote manager | GUI *(char.)* | GUI *(char.)* | network clients |
| Licence | INDIGO | INDIGO | GPL | MIT | commercial | commercial | commercial | commercial | LGPL and GPL |

| Axis | LCO | Rubin | ZTF | ESO VLT | Gemini | ALMA |
| --- | --- | --- | --- | --- | --- | --- |
| Model | network ILP, re-solved | memoryless dispatch policy | nightly ILP | adaptive queue | rank-band queue, automated scheduler designed | dynamic choice of SB |
| Measured-condition constraints | seeing, transparency | seeing, sky brightness, clouds | seeing, sky brightness | image quality, transparency, PWV | IQ, CC, SB, WV | PWV |
| Slew or filter cost | n.v. | yes | yes | n.v. | n.v. | n.v. |
| Cadence | n.v. | revisit windows | exposures per field | n.v. | timing between visits | repeated executions |
| Urgent interrupts work | Rapid Response | ToO survey | n.v. | RRM | Rapid ToO | n.v. |
| Execution identity | requests | visits | fields in blocks | graded OB executions | observations | execution blocks |
| Licence | GPL-3.0 | GPL-3.0 | BSD-3-Clause | n.v. | n.v. | n.v. |

### 14.4 agent_scheduler and agent_planner

**Model.**

- agent_scheduler keeps the state and counters on the task, identifies the task by its unique name, and keeps the run history as a separate list with names (`SCHEDULER.md:189`, `:312-372`, `:815-851`).
- agent_planner keeps an explicit task and execution hierarchy with UUIDs. The reasons are:
  - **identity:** a rename or an equal name cannot redirect a reference;
  - **history preservation:** every execution keeps its outcome inside its task, so a stale client copy or a rename cannot lose it;
  - **editing:** an edit never touches records;
  - **clients:** a client renders a task from one item.

**Property interface.**

- agent_scheduler has many properties that are updated independently and relate to each other by task name or slot number:
  - per-task `AGENT_SCHEDULER_TASK_<n>` properties;
  - a light list `TASK_STATE` with seven-column labels;
  - `PLAN`, `TIMELINE` and `HISTORY` with six-column labels;
  - the two-step `TASK_NAME` plus `TASK_COMMAND`;
  - `CURRENT` and `STATE` (`SCHEDULER.md:378-404`, `:427-431`).
- A client must join these by name, and the slot numbers change after a restart (`SCHEDULER.md:474`).
- agent_planner has one item per task as the source of truth.
  - The plan is not a property: it is the PLANNED records inside the task items, each with its start, end, latest start and flip flag.
  - Hooks declare their triggers in their own header, so no property binds tasks to triggers.
  - Only the status references tasks or executions, by UUID only, in the update order defined in 5.1.
  - There is no command property. Enable, disable and delete are writes of the task's own item.
  - The on/off and choice settings are items of the standard `AGENT_PROCESS_FEATURES`, as in the other INDIGO agents, rather than separate switch properties. agent_scheduler has separate `AGENT_SCHEDULER_STRATEGY`, `AGENT_SCHEDULER_NIGHT` and `AGENT_SCHEDULER_SAFETY_MISSING` properties (`SCHEDULER.md:400-404`).

**Adoption table.** Every user-visible function of agent_scheduler, reviewed against agent_planner. "Adopt" means the function is in the design as described; "adapt" means it is changed to fit the planner's model; "not adopt" gives the reason. Owner decisions in this ticket are binding where they differ.

| # | Function (source) | Decision | In agent_planner |
| --- | --- | --- | --- |
| 1 | duration estimated from the body in estimation mode, with frame and operation overheads (`SCHEDULER.md:262-311`, `indigo_agent_scheduler.c:2747-2748`, `:4135-4136`) | adopt | 6.6; uses Sequencer.js `estimate()` |
| 2 | measured duration of the last successful run, forgotten on edit | adapt | derived from records by body hash (6.6) |
| 3 | `@duration` override, 60 min default, estimate timeout | adopt | 6.6 |
| 4 | script error found by the estimate blocks the task until edit or RESET | adapt | `@reason` attribute; any edit of the task item re-estimates, since there is no RESET (6.6) |
| 5 | pending estimate blocks non-urgent starts | adopt | 6.1, 7.2 |
| 6 | COMPACT greedy strategy | adapt | earliest fit per priority level with ordered criteria (6.5) |
| 7 | VISIBILITY whole-night quality strategy, never fewer runs than COMPACT, work budget, plan stability | adapt | the planner's counterpart is the ALTITUDE strategy: its own local search over the plan of executions (6.5) |
| 8 | meridian flip from `MERIDIAN_FLIP`, flip rule, penalty, plan mark | adopt | 6.3, 6.5 |
| 9 | weighted score (`SETTING_WEIGHT`, `ALTITUDE_WEIGHT`) | not adopt | owner rule: the criteria are applied in order, not weighted |
| 10 | priority classes urgent/high/normal/low with levels, `@priority hook` | not adopt | owner decision: numeric `@priority` and `@kind` |
| 11 | list order (`MOVE_UP`, `MOVE_DOWN`) as tie-break | not adopt | equal priorities are decided by the defined criteria; a manual order would be a second priority channel |
| 12 | global `MIN_ALTITUDE`/`MAX_ALTITUDE`, target above horizon, UNREACHABLE with numbers and message | adopt | 6.3, 4.7 |
| 13 | Lorentzian Moon limit and `@illumination`, ignored with the Moon down | adopt | `@moon_separation ... width`, `@moon_illumination` |
| 14 | nightly `@window HH:MM HH:MM`; absolute window expiry | adopt / adapt | 3.2; expiry ends executions as `window expired` (4.7) |
| 15 | `@ha` wrap-around | adopt | `@hour_angle` |
| 16 | `@twilight` default astronomical with `@target` | adopt | 3.2 |
| 17 | `@repeat N every M`, `@retry N after M` | adapt | `@executions`, `@retry` with per-task budget (owner decision) |
| 18 | `@preempted retry\|fail` | not adopt | owner decision: an interruption returns the same execution to UNPLANNED without a retry; the incoming task's `@interrupt` decides |
| 19 | `@task` as unique name, rename by edit, find, delete, hook binding and history by name | not adopt | owner decision: UUID identity, `@name` only a label |
| 20 | task states QUEUED, WAITING, RETRY, REPEAT, DONE, EXPIRED and run counters | not adopt | owner decision: execution records and derived state (4) |
| 21 | separate run history (200 entries), timeline property and window, clear history, restore history | not adopt as a store | the history is the records in the task item; a timeline is a client view (5.2) |
| 22 | waiting reasons and `REASON` naming the next planned run | adapt | `@reason` in the task item and `STATUS.REASON` by UUID (6.8) |
| 23 | plan preview `PLAN` with labels | adapt | no plan property, by owner decision: the PLANNED records in the task items carry start, end, latest start and flip flag, and the client orders them (3.4, 5.1) |
| 24 | night hooks with night limit and offsets, skipped without work, NIGHT_END only after NIGHT_START, standby, IDLE once per idle period | adopt | 9.2 |
| 25 | one task serving several hooks runs once when due back to back | adopt | 9.1 |
| 25a | hook bindings in the `AGENT_SCHEDULER_HOOKS` property, one task per trigger (`SCHEDULER.md:399`) | adapt | by owner decision, no binding property: a hook declares `@trigger` in its own header, and all enabled hooks of a trigger run in `@created`, UUID order (9.1) |
| 26 | hook failure rules (NIGHT_START, RESUME, UNSAFE, SAFE: SHUTDOWN, then stop with Alert) | adopt | 9.2 |
| 27 | STARTUP failure stops without SHUTDOWN | adapt | SHUTDOWN runs: a failed startup can leave equipment half prepared, for the same reason the source gives for NIGHT_START |
| 28 | SHUTDOWN after ABORT | not adopt | ticket: ABORT ends the process at once; STOP runs SHUTDOWN |
| 29 | ABORT leaves the task RETRY without a retry | not adopt | ticket: ABORT fails the execution at once |
| 30 | unsafe hold: immediate, abort all but SHUTDOWN, NIGHT_END and UNSAFE hooks, abort a manual sequence, UNSAFE once, nothing starts, `SAFE_DELAY` restart on every report, SAFE only in a night with work, otherwise standby | adopt | 10 |
| 31 | missing safety information counted only after the safety was seen once; `SAFETY_MISSING` default SAFE | adopt / adapt | 10; the item `MISSING_SAFETY_IS_SAFE` of `AGENT_PROCESS_FEATURES`, off by default, so missing information counts as unsafe when an Auxiliary Agent is related |
| 32 | postponed START while unsafe; last unsafe report persisted across restart | adapt | the postponed start is adopted (7.1). The last unsafe report is not persisted: after a restart it is the attach time, so a monitored start waits `SAFE_DELAY` (10, 11.1, Q8) |
| 33 | urgent submission property, not stored, lost on restart | adapt | ADD of a text with `@kind urgent`, stored with UUID and history; by owner decision no separate submission property or item forces the kind (8.1) |
| 34 | urgent order by submission | adapt | priority, then the criteria (8.1) |
| 35 | urgent preempts only when eligible over its whole duration; never another urgent task or hook; not during STOP | adopt | 8 |
| 36 | urgent task aborts a manual sequence that occupies the Scripting Agent | adopt | 8.2 |
| 37 | urgent submission while stopped accepted with a message | adopt | 8.1 |
| 38 | `RESET`, `ENABLE`, `DISABLE`, `RESET_ALL`, `DELETE_ALL` (keeps hooks, only while stopped) | not adopt | owner decision: no command property. Enable and disable are edits of `@enabled`; delete is an empty write of the item, several in one write; work runs again by raising `@executions` or by delete and ADD (3.7, 4.8, 5.3) |
| 39 | `TASK_NAME` plus `TASK_COMMAND` two-step selection | not adopt | owner decision: no selected-task property acted on by another |
| 40 | per-task properties `TASK_<n>` | not adopt | owner decision: the single task list |
| 41 | `TASK_STATE`, `CURRENT`, `STATE` counters, label column formats | not adopt | owner decision: per-task data only in the task item; counts derivable from it; `STATUS` carries the agent-level fields |
| 42 | `AGENT_SCHEDULER_AGENTS` and role selectors | not adopt | ticket: standard `FILTER_RELATED_AGENT_LIST` |
| 43 | Sequencer.js embedded and loaded when missing | adapt | owner decision Q2: the library is embedded in the Scripting Agent itself as the read-only global `indigo_sequencer_source`, not in the planner. The planner loads it at every EXECUTE_PLAN start and before each dispatch and estimate while no sequence runs (2.7) |
| 44 | sequencer ownership take, release, release by hand, restart release | adopt | 2.5 |
| 45 | `scheduler_task` object (name, ra, dec, run, token, estimate) in the wrapper | adapt | `planner_task` with UUIDs (2.6) |
| 46 | result token property on the Scripting Agent | adapt | `AGENT_PLANNER_DISPATCH` (2.6) |
| 47 | abort procedure: Scripting abort, Guider abort, wait for idle agents, `STOP_TIMEOUT`, no SHUTDOWN after a timeout | adopt | 7.8 |
| 48 | `START_TIMEOUT`, `IDLE_CHECK_INTERVAL` | adopt | settings (5.2) |
| 49 | observation data: `OBJECT`, folder per task, base folder, FITS keywords, restore after the run, hooks not labelled | not adopt | owner decision: the task or hook script labels its data with Sequencer.js steps, using `planner_task` (7.11); the planner sets and restores nothing |
| 50 | `@observer`, `@pi`, `@project` as FITS keywords with a 56-character limit, `@folder name\|none` | not adopt | owner decision, as row 49: the body sets such keywords and folders itself |
| 51 | state between tasks is not reset, the flip is set in STARTUP | adopt | 7.12 (a documentation rule for task authors) |
| 52 | automatic stop when every task has finished; keep running with no tasks | adopt | 7.2 step 11 |
| 53 | restart: tasks keep states, RUNNING becomes RETRY without a retry, the scheduler starts stopped | adapt | records persist; reconciliation by dispatch marker (11.3); the process starts stopped |
| 54 | persistence through `.config` replay of `ADD_TASK` with status | adapt | by owner decision the same standard mechanism: each task is saved as a replayed `AGENT_PLANNER_ADD_TASK` carrying its full text with records. The records are accepted only from the recognised replay (11.1) |
| 55 | messages for task, hook, stop, night and safety events | adapt | the same events, with UUID and name |
| 56 | header lexical rules: BOM, CRLF, empty comment lines, case-insensitive keys, 16 KiB limit | adopt | 3.1 |
| 57 | comparison operators in values (`> 30`) | not adopt | the planner syntax is fixed by owner-approved keys; operators add nothing to a single-meaning value |
| 58 | 5-minute grid and 48-hour forecast | not adopt | the planner uses a 60 s grid over its horizon (6.3) |
| 59 | plan without a site for tasks without `@target` | not adopt yet | the planner's horizon needs the night; future work (14.5) |

Counts over the 60 rows: 21 adopt, 18 adapt, 2 partly adopt and partly adapt (rows 14 and 31), and 19 not adopt.

**What agent_planner still offers less of than agent_scheduler:**

- no weighted score and no manual list order;
- no planning without a site;
- urgent submissions are stored and must be deleted by the user;
- no reset: work runs again by raising `@executions`, so the old records keep counting, and a start without history needs a delete and a new ADD, which gives a new UUID;
- the ALTITUDE strategy is new, without the benchmark agent_scheduler reports for its own VISIBILITY strategy;
- no labelling of observation data by the agent: every body or hook must set its object name, FITS keywords and folder itself, and nothing is restored after a run;
- several hook tasks may serve one trigger, which is more flexible but makes the combined duration and the failure behaviour of a trigger depend on several tasks.

**What agent_planner adds:** UUID identity and history per execution; pause; separate planning and execution processes; a latest admissible start; the interruption policy on the incoming task; fail-safe missing safety; records that survive a restart inside the task text; one-item task rendering.

Persistence is now the same standard `.config` replay in both agents. Neither protects against an interrupted write (15).

### 14.5 Capabilities common elsewhere that neither INDIGO agent has

| Capability | Found in | Scope for agent_planner |
| --- | --- | --- |
| goals counted in accepted frames, with image grading | NINA TS, Voyager (progress), ESO and ALMA (graded executions) | out of scope: a task is a program and succeeds with its sequence; future work would need image-quality input from the Imager Agent |
| per-filter constraints (Moon, twilight per filter) | NINA TS, Voyager | out of scope: a task's constraints apply to its whole body; split a target into tasks per filter group |
| horizon profile | Ekos, NINA TS, Voyager | future work: a per-azimuth altitude table would extend 6.3 |
| mosaics | Ekos (framing), Voyager *(char.)* | out of scope: one task per panel |
| constraints on measured sky conditions (seeing, transparency, sky brightness) | LCO, Rubin, ZTF, ESO, Gemini, ALMA | future work: from AUX properties |
| data-quality feedback (re-run poor data) | ESO, ALMA, NINA TS | future work |
| cost of slews and filter changes in the plan | Rubin, ZTF | future work for ALTITUDE |
| several telescopes in one plan | LCO | out of scope: one agent per observatory |
| a warning level that stops new work but lets the running work finish | Ekos | out of scope |
| time limit per run (`@timeout`) | planned in agent_scheduler | future work |

### 14.6 Implications

- **Choices the comparison supports:**
  - interrupting work for urgent targets (LCO, ESO, Gemini, RTS2, agent_scheduler);
  - checking constraints for the whole run (agent_scheduler, ACP);
  - a latest start comparable to the hard stop of NINA TS;
  - per-execution identity comparable to ALMA execution blocks and ESO graded OB executions;
  - a safety hold with a delay (agent_scheduler, SGP);
  - headless bus control (agent_scheduler, Rubin, LCO);
  - deterministic, counted planning work (agent_scheduler).
- **Remaining weaknesses:** the gaps of 14.5, and those listed at the end of 14.4. None of them changes an earlier decision, so no new open question follows.

## 15. Risks and limitations

- The dispatch and estimate wrapper depends on the documented internal `indigo_sequencer.sequence` and on `estimate()` (2.6). Both are pinned by integration tests.
- Estimates run user code up to `start()`. A body that acts before `start()` has side effects at ADD and edit. This is documented and cannot be enforced.
- Constraints are sampled every 60 s, and interval ends exactly. A boundary between samples can be crossed by up to a minute.
- ALTITUDE is a local search with a budget. It is deterministic but not optimal. Its benefit must be measured in sub-ticket 4.
- Related-agent selection is not persisted.
- RESCHEDULE needs a site even for tasks without `@target`.
- **Persistence through the standard `.config`** (11.1):
  - There is no protection against an interrupted write. A crash during the rewrite can leave a truncated file, and a damaged `.config` loses tasks, records, features and settings together.
  - Every save rewrites the whole file.
  - A restore slower than the framework's 120 s deadline, or a task that exceeds the 5 s acknowledgement window, leaves the restore incomplete. Automatic saving is then suspended until an explicit `CONFIG.SAVE`, so the incomplete state does not overwrite the file. Until then, new changes are not persisted.
- The replay test of 11.1 trusts in-process code that names itself `CONFIG_READER`. That code already has full access as part of the server.
- **Two copies of Sequencer.js can differ** (2.7): the embedded one and one a client loads, for example an older web UI.
  - The planner reloads the embedded copy before each dispatch and estimate while the sequencer is idle, so its own sequences always run on the embedded copy.
  - A client's sequence started in between runs on the client's copy.
  - Each reload replaces the client's idle definitions and enumerates the sequencer's properties again (`Sequencer.js:2164-2185`), which causes property traffic at every dispatch.
  - A remote Scripting Agent of an older INDIGO version has no embedded copy and cannot be used (2.7).

## 16. Implementation breakdown

The parent ticket is started first. Every part is a sub-ticket created with `--related-ticket-id 94dee890-f1df-46de-9cc7-cc6132f31fc9`, so it branches from and lands with the parent. Each sub-ticket that adds properties updates `indigo_docs/PROPERTIES.md` in the same change, adds its files to `indigo.xcodeproj/project.pbxproj`, and adds its tests to `indigo_test/Makefile`. No sub-ticket touches `indigo_libs/`. Sub-ticket 5 is the only one that changes another agent, the Scripting Agent, by owner decision Q2.

| # | Sub-ticket | Depends on | Main files |
| --- | --- | --- | --- |
| 1 | Skeleton, task model, format, edit and delete through the task item, persistence through the `.config` replay (11.1), properties 5.1-5.3 | none | `indigo_drivers/agent_planner/indigo_agent_planner.{c,h}`, `_internal.h`, `_task.c`, `Makefile.inc` (`LDFLAGS += -lindigocat`), `indigo_agent_planner.vcxproj`, `.vcxproj.filters`, `indigo_windows.sln`, `indigo_server/indigo_server.c` (`static_drivers[]`, `indigo_server.c:229-240`), `indigo_server/indigo_server.vcxproj`, root `Makefile` (`UNTESTED_DRIVERS`, `Makefile:78`), Xcode groups and targets, `indigo_docs/PROPERTIES.md` |
| 2 | Sky: ephemeris, nights with offsets, constraints with altitude band, Lorentzian Moon, nightly windows, reachability | 1 | `_sky.c` |
| 3 | COMPACT planning, RESCHEDULE, reasons, planning results in `STATUS` | 2 | `_plan.c` |
| 4 | ALTITUDE strategy and meridian flip | 3 | `_plan.c` |
| 5 | agent_scripting: embedded Sequencer.js as the read-only global `indigo_sequencer_source` (2.7) | none | `indigo_drivers/agent_scripting/indigo_agent_scripting.c` (static array, global definition, `DRIVER_VERSION` raised above `0x03000016`, `indigo_agent_scripting.c:28`), `Makefile.inc` (rule and object dependency for `library/Sequencer.js.dat`), `library/Sequencer.js.dat` (generated, checked in like `boot.js.dat`), `indigo_agent_scripting.vcxproj` (the three `PreBuildEvent`s), the Xcode build phase and a project entry for the `.dat`, `indigo_test/buildsystem/test_embedded_file_dependencies.py`, `indigo_docs/MAKEFILES.md` (embedded files), `library/Sequencer.md` (the `Use` section). The agent's `README.md` changes only with the owner's explicit approval |
| 6 | Scripting protocol: estimation, the `planner_task` values for the script (7.11), executor core (ownership with loading of the embedded library, dispatch, outcome, STOP and ABORT in `AGENT_ABORT_PROCESS`, PAUSE, stopping procedure, missed windows, slip, automatic planning, multi-night, automatic stop, restart reconciliation) | 3, 5 | `_exec.c` |
| 7 | Urgent tasks, hooks with `@trigger`, night hooks and standby, unsafe hold | 6 | `_exec.c` |
| 8 | User documentation, including how bodies label their data (7.11) | 7 | `indigo_drivers/agent_planner/README.md` (a new file, with the owner's approval), `indigo_docs/INDIGO_AGENTS.md`, review of the PROPERTIES.md section |

Sub-ticket 5 is its own sub-ticket rather than part of the executor work:
- It changes another driver, with its own version bump, build rules on three platforms and tests.
- The root rules treat each driver as a separate commit unit with its own recorded test run (`python3 tools/run_driver_test.py agent_scripting`).
- It can land and be verified before the executor that depends on it.

### Tests per sub-ticket

The tests follow `indigo_test/AGENTS.md`:

- unit tests link the driver archive and are listed in `UNIT_TESTS`;
- integration tests run in-process without sockets and are listed in `INTEGRATION_TESTS`;
- every test uses `indigo_test_use_private_home()`;
- the names start with `test_agent_planner_`.

The Factory `unit` check builds a fixed set of archives (`.factory2/config.json`). Adding the planner archive there is a Factory change that needs the owner's approval. Until then the sub-tickets use `flow check --command "make -C indigo_drivers/agent_planner -f ../../Makefile.drv all && make -C indigo_test <targets>"`.

1. **`test_agent_planner_task`** (unit) and **`test_agent_planner_config`** (integration). Acceptance:
   - every key of 3.2, with defaults, ranges and `line n: key:` errors; lexical rules; a byte-stable round trip; read-only lines ignored on input; `@record`/`@estimate` rejected;
   - a new task has no `@execution` lines and O = N;
   - every example of 4.5, including the ticket example and (c) before (d);
   - the ABORT cases; window expiry and its reversal;
   - increase and decrease, with records with and without data;
   - every situation of the table in 4.8 is left by the edit given there;
   - merge with an older copy;
   - UUIDs.

   On the bus:
   - ADD with the single item `TASK`, the kind taken from `@kind`; the duplicate and limit refusals;
   - edit and delete:
     - an empty or whitespace-only item deletes the task and redefines the property;
     - a delete of a running task is refused, and the item keeps its value;
     - several items emptied in one write;
     - a mixed write is refused as a whole when one item is refused;
     - the last task deleted leaves the property with no items;
   - the task item contains `@state`, `@effective_duration` and `@reason`;
   - the `@execution` field format of 3.4, with start, end, latest and flags per state;
   - the update order of 5.1, observed by a test client: `STATUS` never names an unseen or deleted record;
   - persistence through `.config`:
     - a save and load round trip across driver shutdown and init restores every task with its records, `@created`, `@last_event` and estimate, in the file order features, settings, tasks;
     - derived executions are recomputed and the plan counts as dirty after the load;
     - a client ADD that carries `@execution` or `@record` lines does not create records, while the replay does. A remote client named `CONFIG_READER` is treated as a client;
     - a replayed task that fails to parse, or exceeds the limit, is refused. The restore reports it, the planner names its UUID, and its raw text survives the next save;
     - a restore that ends with ALERT suspends automatic saving until `CONFIG.SAVE`;
     - `CONFIG.LOAD` replaces the task list, and is refused while a process runs;
     - a profile switch followed by a load switches the task list;
     - `CONFIG.REMOVE` removes the file and the next mutation writes it again;
   - settings and `AGENT_PROCESS_FEATURES`:
     - the defaults of the item table in 5.2;
     - turning a night item on turns the other two off;
     - turning the only on night item off is corrected, and the update shows it on;
     - several night items on in one write keep the first in the order civil, nautical, astronomical;
     - a saved configuration with no or several night items on is normalized when it is loaded;
     - persistence across shutdown and init;
     - a change of the strategy or night item makes the plan dirty.
2. **`test_agent_planner_sky`** (unit). Acceptance:
   - the Sun altitude at transit equals 90° − |φ − δ☉| within 0.1°;
   - night boundaries with offsets match a 1 s scan within 2 s;
   - the polar fallback;
   - the Moon illumination above 99 % and below 1 % at published full and new moon instants of two lunations;
   - the Lorentzian limit at 0, W and 14.8 days from full moon;
   - every constraint on both sides of a synthetic threshold, including HA wrap and nightly windows across midnight;
   - Moon checks ignored with the Moon down;
   - the reachability rules and messages.
3. **`test_agent_planner_plan`** (unit) and **`test_agent_planner_reschedule`** (integration with a Mount Agent whose HOST site is set by the test). Acceptance:
   - COMPACT: higher levels before lower ones; every equal-priority criterion of 6.4 exercised with a case where only that criterion differs; determinism over 100 repetitions;
   - spacing, the retry delay, the latest start, reserved hook time;
   - record reuse (PLANNED keeps its UUID; recorded UNPLANNED is planned under its UUID; derived executions get new UUIDs); withdrawal with and without data;
   - `@reason` texts;
   - estimates awaited before the computation;
   - 128 tasks well under 1 s;
   - ALERT without a site;
   - mutations queued;
   - ABORT restores the records.
4. **`test_agent_planner_altitude`** (unit). Acceptance:
   - never fewer executions than COMPACT;
   - J at least COMPACT's, otherwise the COMPACT plan;
   - every constraint and spacing held;
   - the flip rule and penalty on synthetic hour angles, including a negative offset;
   - the plan is unchanged when only time passes;
   - the budget is respected, and the result is deterministic;
   - mean quality against COMPACT is measured on 1000 seeded synthetic nights and recorded in the ticket.
5. **agent_scripting embedded library** (new cases in `indigo_test/integration/test_agent_scripting_sequencer.c`, and `indigo_test/buildsystem/test_embedded_file_dependencies.py`). Acceptance:
   - `indigo_sequencer_source` is a string equal byte for byte to `library/Sequencer.js`;
   - a script cannot overwrite or delete it;
   - after the agent starts, `Sequence` is undefined until a script evaluates the source, which shows the library is not loaded automatically;
   - `(0, eval)(indigo_sequencer_source)` defines the library and publishes `SEQUENCER_OWNER`;
   - a second evaluation while a sequence runs keeps that sequence;
   - the object rebuilds when `library/Sequencer.js` changes, through the dependency check of `test_embedded_file_dependencies.py`;
   - the recorded run is `python3 tools/run_driver_test.py agent_scripting`.
6. **`test_agent_planner_scripting`** (integration with the real Scripting Agent built with the embedded library, and bodies using `wait()` and failing steps). Acceptance:
   - EXECUTE_PLAN loads the embedded library even when a client has loaded a different text before;
   - a foreign sequence at the start postpones the start without touching that sequence, and the start continues when it ends;
   - a Scripting Agent without `indigo_sequencer_source`, simulated by a test build, ends EXECUTE_PLAN with the ALERT of 2.7, and its estimates fall back to the default;
   - estimates outside EXECUTE_PLAN load the library themselves;
   - ownership take, foreign owner, loss, release;
   - an estimate with known counts gives the formula's duration; `unknown` gives the default with a message; a script error blocks the task;
   - the measured duration replaces the estimate, and an edit of the body discards it;
   - dispatch confirmation; a foreign sequence blocks with its reason, and a refused dispatch keeps the UUID in UNPLANNED;
   - all rows of 7.4;
   - `planner_task` in the body: task UUID, execution UUID, name, run, coordinates, and the estimate flag; a name with quotes and backslashes is passed intact; the planner sets nothing on the Imager Agent;
   - user ABORT;
   - STOP and PAUSE; `AGENT_ABORT_PROCESS` with the AT_MOST_ONE rule and the items `ABORT` and `STOP`, ABORT escalating a STOP in progress, STOP during an ABORT ignored, both items in one write treated as ABORT, the BUSY state while a STOP is in progress;
   - the stopping procedure aborts the Guider Agent and waits for idle agents; `STOP_TIMEOUT` ends ALERT without SHUTDOWN;
   - a missed window keeps the UUID; slip re-planning;
   - multi-night continuation and the automatic stop;
   - the three reconciliation rows;
   - the start timeout; the Scripting Agent lost.
7. **`test_agent_planner_hooks`** and **`test_agent_planner_safety`** (integration with the Scripting Agent, and the Auxiliary Agent with the aux simulator). Acceptance:
   - urgent records created at dispatch or reused; an ADD with `@kind urgent` submits an urgent task; submission while idle accepted; both interrupt policies; a foreign sequence aborted by urgent; ordering; no interruption of hooks or urgent tasks; waits while paused, in the hold and during STOP;
   - every trigger of 9.2 with its failure rule;
   - NIGHT_START skipped without work and run once work appears; NIGHT_END only after NIGHT_START;
   - standby and RESUME; IDLE once per period;
   - `@trigger` parsing: an unknown or repeated trigger is rejected, the key is rejected on ordinary and urgent tasks, a hook without `@trigger` is inert with `@reason` `no trigger`;
   - several hooks of one trigger run in `@created`, UUID order; a stopping failure skips the remaining hooks of the occurrence, a reported failure does not;
   - a task serving two back-to-back triggers runs once; precedence and coalescing; 16 records kept;
   - the summed `@duration` of NIGHT_START and NIGHT_END hooks is reserved; adding, editing, disabling or deleting such a hook makes the plan dirty;
   - emptying a hook task's item deletes it, and its triggers no longer fire;
   - the unsafe hold: hooks spared, a manual sequence aborted, `SAFE_DELAY` restarted by short reports, SAFE only with work, a postponed start; after a restart with safety monitored, work waits `SAFE_DELAY` from the attach;
   - both settings of `MISSING_SAFETY_IS_SAFE`, the first-seen rule, `NOT_MONITORED`; a change of the item re-evaluates the safety state at once.
8. **Documentation.** Acceptance: the README and PROPERTIES.md describe the delivered behaviour, every property and item of 5.2 is documented, the links resolve, and the README example parses (a case in `test_agent_planner_task`).

The final recorded run is `python3 tools/run_driver_test.py agent_planner` in the mode the owner chooses.

## 17. Decided questions

The owner has decided every question this design raised. No open question remains. The numbers are kept because they are referred to in the text.

- **Q1** (owner decision): EXECUTE_PLAN re-plans automatically between executions, never during a sequence (`AUTO_RESCHEDULE`, default on). This also lets it continue over several nights (6.9, 7.2).
- **Q2** (owner decision): Sequencer.js is embedded in the Scripting Agent and is available to scripts as the read-only global string `indigo_sequencer_source`. It is not evaluated at Scripting Agent start. The planner always loads it before it starts the plan, and before each dispatch and estimate while the sequencer is idle (2.5, 2.7, 7.1).
- **Q3** (owner decision): the planner's own properties are named `AGENT_PLANNER_*`, following the agent convention of `AGENT_AUX_SAFETY` and `AGENT_SCRIPTING_*`, rather than with the `X_` prefix of the driver rule.
- **Q4** (owner decision): after an external abort of a planner-started sequence, the execution is recorded FAILED `aborted externally` and the executor pauses until the user resumes (7.4).
- **Q5** (owner decision): the default `@interrupt` of urgent tasks is `after_current` (8.2).
- **Q6** (owner decision): priority levels are absolute. A higher `@priority` is placed before any lower one, and equal priorities compete by the criteria of 6.4. Under ALTITUDE a lower-priority execution may still run earlier than a higher one when that raises the quality (6.4, 6.5).
- **Q7** (owner decision): when a task's absolute window has ended with executions still outstanding, they become FAILED `window expired`, so the task ends FAILED by rule (b). An edit that reopens the window reverses this (4.7).
- **Q8** (owner decision): after a restart, a monitored safety counts as unsafe from the attach until it has been safe for `SAFE_DELAY`. This is derived; no new persisted property is added (10, 11.1).
