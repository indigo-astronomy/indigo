# Design: restructure the internals of indigo_agent_scheduler

Ticket `ce145b65-08a9-446c-b027-e0ea95a91280`. Covers open ticket `a3b3c361-6ebe-4a63-b1c5-3429a3325048`.

The property API, the behaviour, the task format and the saved configuration stay as they are. This document describes the agent as it is now, the target structure, how the agent switches to the Scripting Agent's embedded `Sequencer.js`, the invariants and how each one is checked, the order of the sub-tickets, and the questions for the owner.

All citations refer to the tree at `c21fd6190` (identical to the ticket worktree). `sched.c` is short for `indigo_drivers/agent_scheduler/indigo_agent_scheduler.c`.

---

## 1. The agent as it is now

### 1.1 Files

| File | Lines | Content | Bus dependency |
|---|---|---|---|
| `indigo_agent_scheduler.c` | 4797 | everything except the four modules below | device, client, properties |
| `indigo_agent_scheduler_header.c/.h` | 651 / 118 | header parser and validation, `indigo_scheduler_parse_header()` | none (libindigo helpers only) |
| `indigo_agent_scheduler_sky.c/.h` | 543 / 165 | sky grid, target grid, constraint tables, reachability, windows | none; time is a parameter |
| `indigo_agent_scheduler_plan.c/.h` | 1449 / 145 | score, COMPACT and VISIBILITY planning, run quality, flips | none; time is a parameter |
| `indigo_agent_scheduler_night.c/.h` | 228 / 108 | nights and the night hook decision `indigo_scheduler_night_decide()` | none; time is a parameter |
| `indigo_agent_scheduler.h` | 56 | property and item names, entry point | — |
| `Makefile.inc` | 15 | `-lindigocat`, the rule that generates `Sequencer.js.dat` | — |
| `.vcxproj`, `.filters`, `.user` | | Windows DLL project with four `PreBuildEvent`s running `indigo_hexdump` | — |
| `doc/SCHEDULER.md` | 1017 | the authoritative design of the behaviour | — |

The four pure modules are already linked by the unit tests through the driver archive (`indigo_test/Makefile:566-576`), and by `bench_scheduler_plan` (`indigo_test/Makefile:481`). They take every time as an argument, so they need no injectable clock.

### 1.2 Responsibilities inside `sched.c`

| Section (MARK comment) | Lines | Main functions |
|---|---|---|
| definitions, enums, private data | 50-546 | `scheduler_task` (294-322), `scheduler_observed` (325-382), `scheduler_private_data` (384-524), `sequencer_js[]` (533-536) |
| helpers | 548-740 | predicates `is_urgent()`…`is_unplanned()`, `hook_kind()` (577), `task_duration()` (611), `cut_label()`, `join_label()`, `time_range()`, `json_string()` (708) |
| agents | 741-902 | `role_matches()` (765), `scripting_view()` (793), `wrapper_script()` (801), `status_string()`/`apply_status()` (845-901) |
| run history | 903-1069 | `history_label()`, `update_history_property()` (922), `insert_history()`, `add_history()`, `history_text()` (999), `restore_history()` (1023) |
| persistence | 1071-1122 | `save_config()` (1073), `schedule_save()` |
| task properties | 1124-1271 | `define_task_property()`, `build_task_state_label()` (1153), `update_task_state_property()` (1192), `update_counters()`, `update_current()`, `refresh()` (1267) |
| task store | 1273-1390 | `build_target()`, `create_task()` (1307), `remove_task()`, `replace_text()` (1357) |
| sequencer owner | 1392-1485 | `owner_matches()`, `send_owner_script()` (1429), `release_owner()` |
| running tasks, observation data | 1487-1978 | `request_stop()`, `apply_context()` (1593), `restore_context()`, `stop_scheduler()` (1670), `finish_hook()` (1695), `finish_task()` (1772), `finish_stop()` (1816), `begin_stop()` (1903), `start_task()` (1919), `load_library()` (1972) |
| selection | 1980-2175 | `refresh_sky()`, `update_task_states()` (2042), `select_urgent()` (2069), `select_task()` (2086), `all_tasks_finished()` |
| state machine | 2177-2291 | `process_starting()` (2179), `process_running()` (2215), `process_stopping()` (2244), `hook_slot()`, `send_hook_notice()` |
| night hooks | 2293-2429 | `refresh_nights()`, `night_notice_check()`, `start_night_hook()`, `process_night()` (2387) |
| unsafe hold | 2431-2598 | `evaluate_safety()` (2434), `enter_hold()` (2475), `end_hold()` (2503), `process_hold()` (2543) |
| idle decision, estimation, library, agents, owner | 2600-2892 | `process_idle()` (2600), `process_estimation()` (2723), `process_library()` (2788), `update_selector()`, `process_agents()`, `process_owner()` (2868) |
| night plan, timeline | 2894-3342 | file-scope arrays `plan_tasks[]`…`plan_hook_names[]` (2896-2902), `publish_list()` (2980), `update_timeline()` (3024), `update_plan()` (3110), `select_planned()` (3293), `visibility_plan_valid()` |
| the pass and the tick | 3344-3410 | `process()` (3344), `tick_handler()` (3404) |
| commands | 3412-4043 | `change_agents()`, `change_settings()`, `add_task()`, `edit_task()`, `delete_task()`, `urgent_task()`, `task_command()`, `control()` (3827), `command_handler()` (3910) |
| device | 4045-4453 | `agent_device_attach()` (4049, all `indigo_init_*_property()` calls), `agent_enumerate_properties()` (copies), `agent_change_property()` (4375), `agent_device_detach()` |
| client | 4453-4749 | `agent_busy_bit()`, owner script matching (4479-4509), present agents, `observe_property()` (4544), `agent_delete_property()` (4695) |
| entry point | 4751-4797 | `indigo_agent_scheduler()` |

### 1.3 Threads, queue and locks

- **The device queue already owns the model.** `agent_change_property()` (4375-4401) copies the request, links it into `PRIVATE_DATA->commands` under `command_mutex` and queues `command_handler()` with `indigo_execute_handler_with_data()`. Only the handler changes properties and the model; it acknowledges the request Busy first (3924-3926) and calls `process()` after the command (4042).
- **The tick.** `tick_handler()` (3404-3410) runs `process()` and requeues itself every `TICK_INTERVAL` = 0.5 s (74). It is started at the end of the attach (4299). There are no other timers; deadlines (`deadline`, `estimate_deadline`, `next_check`, `plan_due`, `save_due`, `owner_sent`, `library_sent`) are monotonic times checked by `process()`.
- **Client callbacks only record.** `observe_property()` (4544-4675) and `agent_delete_property()` (4695-4740) update `PRIVATE_DATA->observed` under `observed.mutex` and make no bus call. Order-sensitive facts are kept as counters (`busy_events`, `finish_events`, `safety_alerts`, `agents_generation`, `flip_generation`, `manual_releases`), and the ownership scripts are matched in arrival order inside the callback (`end_owner_scripts()`, `match_owner_take()`, `match_owner_release()`, 4479-4509). They do not wake the handler; the next tick reads them.
- **Three mutexes.** `observed.mutex` (callbacks vs. handler), `property_mutex` (handler vs. `agent_enumerate_properties()`, which sends copies, 4307-4320), `command_mutex` (the pending request list, released at shutdown by `stop_commands()`, 3894-3908).
- **Shutdown.** `INDIGO_DRIVER_SHUTDOWN` stops the handlers, then sends the release while the client is still attached (4775-4778).

### 1.4 How decisions are made

`process()` (3344-3402) is the single pass, in this fixed order:

1. a new `MERIDIAN_FLIP` generation dirties the plan (3347-3352);
2. `refresh_sky()`, `refresh_nights()`;
3. `process_agents()` (selectors), `process_library()`, `process_owner()`, `process_estimation()`;
4. `update_task_states()` (delays, expiry) when idle, dirty or due (3360-3362);
5. `evaluate_safety()`, and `enter_hold()` when started and unsafe (3363-3366);
6. the phase step: `process_starting()`, `process_running()` or `process_stopping()`;
7. `process_idle()` when idle and no stop finished in this pass (3383-3385); it is itself an ordered list: not started → automatic stop cancelled → stop requested (shutdown hook) → throttle by `dirty`/`next_check` → Scripting Agent missing → library missing → hold → startup hook → all finished → selection → foreign sequence → night hooks → resume hook and task → idle hook (2600-2720);
8. `refresh()` publishes the task list, counters and current task;
9. the plan is kept or computed (3388-3394), the timeline published (3396-3398), the configuration saved when due (3399-3401).

### 1.5 Publishing

Properties are published where they change: `add_history()` publishes `AGENT_SCHEDULER_HISTORY` in the middle of `finish_task()` (982); `update_plan()` publishes the plan and, when an UNPLANNED mark changed, the task list (3263-3268), and it is called from inside the selection (2147), the night step (2393), the end of the hold (2517) and `select_planned()` (3302) as well as at the end of the pass (3391); `refresh()` publishes the task list again at the end of every pass. List properties are redefined only when their items or labels change (`publish_list()`, `update_task_state_property()`).

### 1.6 Persistence

`save_config()` (1073-1118) writes, in this order: `AGENT_SCHEDULER_AGENTS`, `SETTINGS`, `HOOKS`, one `AGENT_SCHEDULER_ADD_TASK` per stored task with the task text raw in `TASK` and the runtime status in `STATUS` (`status_string()`, 845-853), `DATA`, `DATA_DIR`, `NIGHT`, `STRATEGY`, `SAFETY_MISSING`, `TIMELINE_HISTORY_WINDOW`, and `RESTORE_HISTORY` with `history_text()` (999-1021: `#urgent`, `#safety` and one tab-separated line per entry). Saves are delayed by `SAVE_DELAY` (72) and skipped while `CONFIG` is Busy. The load is the standard `CONFIG.LOAD` replay through `agent_change_property()` with the configuration reader as client; `add_task()` applies `STATUS` only from that client (3622-3623), and `restore_history()` (1023-1069) accepts the old 5- to 7-field entries.

The task text is never changed by the agent: it is assigned only in `create_task()` (1324) and `replace_text()` (1361), both from the client's text, and the runtime status lives in the separate `STATUS` item.

### 1.7 Scripting protocol

All scripts go through `AGENT_SCRIPTING_RUN_SCRIPT` of the configured Scripting Agent:

| Script | Built by | Answer |
|---|---|---|
| the whole `Sequencer.js` text, when `SEQUENCE_STATE` is not defined and the scheduler runs or an estimate is needed, at most every 30 s | `load_library()` (1972), `process_library()` (2788) | `SEQUENCE_STATE` gets defined |
| take / release of the sequencer, guarded by `typeof … == "function"` | `send_owner_script()` (1429) | `SEQUENCER_OWNER`, then `SCHEDULER_RESULT` with the token |
| task wrapper and estimate wrapper | `wrapper_script()` (801) | `SCHEDULER_RESULT` (and `SCHEDULER_ESTIMATE`) with the token; `SEQUENCE_STATE` Busy and its end; `SEQUENCE_FAILURE` |
| abort | `send_abort()` (1898) | `AGENT_ABORT_PROCESS` on the Scripting and Guider agents |

The library text comes from `sequencer_js[]` (533-536), which includes `Sequencer.js.dat`, generated by `Makefile.inc`, an Xcode phase and the `.vcxproj` pre-build steps (details in 3.5).

### 1.8 Structural problems

1. **One 4800-line file** holds the model, the executor, the hooks, the hold, the planning glue, publishing, persistence, the scripting protocol and the bus callbacks. Nothing outside the four existing modules can be unit tested.
2. **Task transitions are scattered** over `create_task()`, `replace_text()`, `apply_status()`, `select_task()`, `start_task()`, `finish_task()`, `finish_stop()`, `update_task_states()` and `reset_task()`; there is no single place to compare with the diagram in SCHEDULER.md "Task states".
3. **Phase and process transitions are implicit.** `phase`, `started`, `stop_requested`, `automatic_stop`, `hold`, `startup_pending`, `shutdown_ran`, `standby`, `chain_slot` are set in about 30 places.
4. **Planning is entered from five places** (2147, 2393, 2517, 3302, 3391), each repeating `update_plan(); plan_dirty = false; plan_due = …`. Selection publishes as a side effect.
5. **Scheduling flags are ad hoc.** `dirty`, `plan_dirty`, `plan_changed`, `timeline_dirty`, `reason_follows_plan`, `next_check`, `plan_due`, `save_due`; the triple `dirty = plan_dirty = plan_changed = true` alone appears 21 times.
6. **Publishing is interleaved with mutation** (1.5): one pass may publish the task list twice, and the history before the task state it belongs to.
7. **File-scope mutable state**: the plan arrays (2896-2902) and the static label buffers of `update_plan()` and `update_timeline()` (3025, 3111).
8. **Pure logic is bound to `PRIVATE_DATA`**: label building, history and status formats, script text, role names, safety evaluation and the owner-script matching need the device only for their inputs.
9. **A private copy of the library**: `Sequencer.js.dat` is generated in another driver's directory by three build systems; the library is embedded twice in a server that loads both agents.

What is already good and stays: the device queue as the only writer, copying callbacks, a single pass with a fixed order, list properties redefined only on change, and the four pure modules.

---

## 2. Target architecture

### 2.1 Principles taken from the planner (ideas only, no code)

| Planner idea (`agent_planner/doc/DESIGN.md`) | Taken over as | Not taken over |
|---|---|---|
| pure modules linked by unit tests through the archive (§14) | six new pure modules, 2.2 | the planner's injectable global clock `planner_test_clock`: the scheduler's pure functions take `now` as an argument, as the existing modules do |
| the device queue as the only model owner, callbacks copy (§3.2) | kept, made explicit in 2.3 | queuing `ABORT`/`STOP` with urgent priority: it would reorder requests |
| one decision point with ordered steps (§9.2) | `process()` becomes an explicit table of steps, 2.4 | a tick per bus event: changes timing, see Q3 |
| publishing discipline (§6.2) | message-less refreshes coalesced at the end of the pass, 2.5 | |
| transition tables in code and document (§5.3) | tables 2.6 and 2.7, in code and in SCHEDULER.md | |
| embedded library (§8.1) | loaded from `indigo_sequencer_source`, section 3 | reloading it in every wrapper: it would replace a client's library, see 3.2 |
| records in the task text, UUID records, dispatch marker, pause | — | forbidden (task text) or out of scope (section 7) |

### 2.2 Modules

"Pure" means: no `indigo_device`, no client, no property definition, update or message, no `PRIVATE_DATA`; libindigo helpers such as `indigo_safe_malloc()` and `indigo_gmtime()` are allowed (the unit tests link libindigo). Every time is a parameter. Pure headers are included by the bus-side files and by the unit tests.

**Pure modules (unit tested)**

| File | Responsibility | Interface (sketch) | Moved from |
|---|---|---|---|
| `_header.c` (exists) | header parsing and validation | unchanged | — |
| `_sky.c`, `_plan.c`, `_night.c` (exist) | sky, plan, nights | unchanged, byte for byte | — |
| `_task.c` **new** | the task record and its state machine: `scheduler_task`, `task_state`, `run_result`, `stop_reason`; predicates; `scheduler_task_duration()`; the transition functions of table 2.6 (`scheduler_task_finish_run()`, `scheduler_task_finish_stop()`, `scheduler_task_tick()`, `scheduler_task_reset()`, `scheduler_task_edit()`); `STATUS` format and parse | `scheduler_task_outcome scheduler_task_finish_run(scheduler_task *task, bool success, time_t now);` returns the new state and which of the existing messages applies | 550-636, 845-901, transition parts of 1772-1895, 2042-2066, 3716-3726 |
| `_history.c` **new** | history entries, their insertion and limit, the saved text (`#urgent`, `#safety`, entries) and its parse including old formats, `history_label()`, `join_label()`, `cut_label()`, `time_range()`, timeline label list | `char *scheduler_history_text(const scheduler_history *h, …)`; `void scheduler_history_restore(scheduler_history *h, const char *text, time_t now, …)` | 671-705, 903-1069 |
| `_script.c` **new** | the scripting protocol as text: `json_string()`, `scripting_view()`, task and estimate wrappers, take/release scripts, the library load script (3.1), and the mapping of an estimate answer to a duration or a script error (2747-2758) | `char *scheduler_script_wrapper(const char *scripting, const scheduler_script_task *task, int token, bool estimate);` | 708-739, 786-843, 1429-1453, 1972-1978, 2742-2758 |
| `_select.c` **new** | `hook_kind()` over a hook-name table, `is_hook()`, `select_urgent()`, the eligibility part of `select_task()`, `all_tasks_finished()`, the plan input built from the tasks (`plan_tasks[]` of `update_plan()`, 3126-3153), `task_priority_text()`, `build_task_state_label()`, `task_light_state()` | functions over a `scheduler_model` struct (tasks, order, settings snapshot, hook names, phase/current/kind) returning a slot and a reason code; no planning and no publishing inside | 577-608, 1137-1189, 2027-2175, 3126-3153 |
| `_safety.c` **new** | the safety reducer of `evaluate_safety()` and the hold timing `hold_remaining()`, `hold_safe()` | `bool scheduler_safety_evaluate(scheduler_safety *state, const scheduler_safety_input *input, bool missing_is_unsafe, time_t now);` returns whether anything changed | 2434-2472 |
| `_observe.c` **new** | the reducers the client callbacks call under `observed.mutex`: sequence transitions and counters, result and estimate tokens, flip, owner, owner-script matching, busy bits, present agents, role name rules (`name_has_prefix()`, `role_matches()`, `has_control_character()`, `host_suffix()`) | `void scheduler_observe_property(scheduler_observed *o, const indigo_property *p, const char *own_name);` and `scheduler_observe_delete()`; they read the property structure only | 744-799, 4455-4740 (logic) |

**Bus-side files**

| File | Responsibility |
|---|---|
| `indigo_agent_scheduler.c` | entry point, attach (all `indigo_init_*_property()` calls stay here, so the source note of PROPERTIES.md stays valid), enumerate, `agent_change_property()` queuing, detach, client callbacks (lock, call `_observe.c`, unlock) |
| `indigo_agent_scheduler_internal.h` **new** | `scheduler_private_data`, the property macros and the prototypes shared by the bus-side files |
| `_commands.c` **new** | `command_handler()` and every request handler: tasks, task commands, control, settings, agents and selectors, hooks, history, night, strategy, data |
| `_persist.c` **new** | `save_config()`, `schedule_save()`, the configuration-reader paths of `add_task()` and `RESTORE_HISTORY` |
| `_exec.c` **new** | the pass (2.4), `start_task()`, `finish_task()`, `finish_hook()`, `finish_stop()`, `begin_stop()`, `stop_scheduler()`, `request_stop()`, the phase steps, estimation, library, ownership, observation data (`apply_context()`, `restore_context()`) |
| `_hooks.c` **new** | `hook_slot()`, `send_hook_notice()`, night hooks (`refresh_nights()`, `night_notice_check()`, `start_night_hook()`, `process_night()`), and the hold actions (`enter_hold()`, `end_hold()`, `process_hold()`) on top of `_safety.c` |
| `_publish.c` **new** | task properties, task list, counters, current, history, plan (`update_plan()` split into "compute" and "publish"), timeline, selectors, `publish_list()`; the plan arrays and label buffers move into the private data |

The pure modules depend on nothing bus-side; the bus-side files depend on the pure headers and on `_internal.h`. A unit test links the archive and pulls only the pure objects, as today.

### 2.3 Threading model

- Everything that reads or writes the model (tasks, order, history, phase, process flags, plan, published values) runs on the device queue: `command_handler()` and `tick_handler()`, as now. `agent_enumerate_properties()` only copies under `property_mutex`.
- Client callbacks lock `observed.mutex`, call one `_observe.c` reducer, unlock. No bus call and no other lock under it. The order-sensitive reducers stay in the callback, because the handler would otherwise miss transitions between two ticks (a Busy and its end, an Alert shorter than a tick, a take followed by a release).
- The handler reads `observed` only through one snapshot copy at the start of a pass (`scheduler_observed_snapshot()`), plus the writes it makes before sending a script (tokens, owner scripts), as now (1923-1929, 1456-1466, 2771-2775).
- Mutexes that remain: `observed.mutex`, `property_mutex`, `command_mutex`. None is added. No blocking wait anywhere; all waits stay monotonic deadlines checked by the pass.

### 2.4 The decision point

`process()` becomes `scheduler_pass()` in `_exec.c`: a snapshot, then a constant table of steps in exactly today's order (1.4), then the publication (2.5):

```c
static const scheduler_step pass_steps[] = { step_flip, step_sky, step_nights, step_agents, step_library, step_owner, step_estimation, step_task_timers, step_safety, step_phase, step_idle };
static const scheduler_step idle_steps[] = { idle_not_started, idle_cancel_automatic_stop, idle_stop_requested, idle_throttle, idle_scripting_missing, idle_library_missing, idle_hold, idle_startup_hook, idle_all_finished, idle_select, idle_foreign_sequence, idle_night_hooks, idle_task, idle_hook };
```

An idle step returns true when it decided (started a run, began a stop, stopped, or set the reason and ends the decision); the first that decides ends the idle decision, as the early `return`s of `process_idle()` do now. All five plan entries call one helper `plan_now(device, now)` that computes, clears `plan_dirty` and sets `plan_due`. The tick stays periodic at `TICK_INTERVAL` (Q3), and `command_handler()` still runs a pass after every request.

### 2.5 Publishing rules

1. A request handler answers its own property at once (Busy, then Ok or Alert with the message), as now; `reject()` stays.
2. Property updates that carry a message (`AGENT_SCHEDULER_STATE` with `Scheduler started`, etc.) and `indigo_send_message()` stay at the point of the event, so the message log keeps its order.
3. Message-less refreshes set a publish mask instead of publishing: task list, counters, current/reason, history, plan, timeline, selectors. The end of the pass publishes each one at most once, in this order: task properties (define/delete/update), `TASK_STATE`, `STATE` counters, `CURRENT`, `HISTORY`, `PLAN`, `TIMELINE`, the agent selectors.
4. A list whose items or labels changed is deleted and defined again in the same publication, as now.

Rule 3 changes only the relative order and the number of message-less updates within one pass; see Q4 and sub-ticket S9.

### 2.6 Task state transitions (as they are)

Hooks run outside this machine: `finish_hook()` changes no task state. `DISABLED`, `SCRIPT ERROR`, `UNREACHABLE`, `UNPLANNED` and `HOOK` are labels of the task list, not states (`build_task_state_label()`, 1153-1169).

| From | To | Trigger | Code |
|---|---|---|---|
| — | QUEUED | upload, urgent submission, restore without `STATUS` | `create_task()` 1326 |
| — | saved state (RUNNING → RETRY, WAITING → QUEUED), delay cleared | restore with `STATUS` | `apply_status()` 874-901 |
| QUEUED | WAITING (+ reason) | constraints fail at a selection | `select_task()` 2107-2108 |
| WAITING | QUEUED | constraints hold at a selection; edit of the text | 2112-2113; `replace_text()` 1371-1373 |
| QUEUED, WAITING | RUNNING | started as an ordinary task | `start_task()` 1941 |
| RUNNING | DONE | success, no runs left | `finish_task()` 1787-1789 |
| RUNNING | REPEAT, delay `@repeat every` | success, runs left | 1791-1793 |
| RUNNING | RETRY, delay `@retry after`, retry used | failure (failed start, body error, sequence Alert, Scripting Agent lost, failure after start via `STOP_FAILURE`) with retries left | 1795-1799, 1824-1827 |
| RUNNING | FAILED | failure without retries left | 1800-1802 |
| RUNNING | RETRY, delay `@retry after`, no retry used / FAILED | urgent preemption, `@preempted retry` / `fail` | `finish_stop()` 1851-1861 |
| RUNNING | RETRY, no delay, no retry used | `ABORT` | 1862-1867 |
| RUNNING | RETRY, no delay, no retry used / FAILED | unsafe hold, `@preempted retry` / `fail` | 1868-1879 |
| RUNNING | removed | `DELETE` of the running task | 1846-1850 |
| RETRY, REPEAT | QUEUED, new urgent order | delay passed | `update_task_states()` 2049-2053 |
| QUEUED, WAITING, RETRY, REPEAT | EXPIRED | absolute window ended | 2054-2058 |
| any but RUNNING | QUEUED, counters cleared, script error re-estimated | `RESET`, `RESET_ALL` | `reset_task()` 3716-3726 |
| one-off urgent task, any end | removed, counted in `URGENT_DONE`/`URGENT_FAILED` | finish, expiry, stop (kept after an unsafe RETRY) | 1807-1809, 2059-2063, 1883-1892 |

Saved form: RUNNING is saved as RETRY and WAITING as QUEUED (`status_string()` 845-853).

### 2.7 Run phase and process transitions (as they are)

**Run phase** (`run_phase`, 229-234):

| From | To | Trigger | Code |
|---|---|---|---|
| IDLE | STARTING | a task or hook is started | `start_task()` 1936 |
| IDLE | STOPPING (no current task) | eligible urgent task while a foreign sequence runs; hold begins while one runs | `process_idle()` 2676-2680; `process_hold()` 2545-2551 |
| STARTING | RUNNING | `ok` result and a Busy transition seen | `process_starting()` 2201-2203 |
| STARTING | IDLE (failure) | `error` result before a start; deadline without a start | 2196, 2210 |
| STARTING | STOPPING `FAILURE` | `error` after the start; deadline after the start | 2192-2194, 2206-2208 |
| STARTING, RUNNING | STOPPING `ABORT` / `DELETE` / `UNSAFE` | `ABORT`; delete of the running task; hold (not for SHUTDOWN, NIGHT_END, UNSAFE hooks) | 3879-3880, 3672, 2491-2495 |
| RUNNING | IDLE | sequence ended (Ok success, Alert failure); Scripting Agent or library gone | `process_running()` 2224-2231 |
| RUNNING | STOPPING `PREEMPT` | eligible urgent task (non-urgent task, started, no stop requested) | 2233-2240 |
| STOPPING | STOPPING with another reason | PREEMPT → ABORT on `ABORT`; PREEMPT → UNSAFE on hold; any → DELETE on delete | 3881-3882, 2496-2498, 3669-3670 |
| STOPPING | IDLE | sequence and agents idle; deadline (then the scheduler stops Alert) | `process_stopping()` 2262-2273 |

**Process** (`started`, `stop_requested`, `automatic_stop`, `hold`):

| From | To | Trigger | `AGENT_SCHEDULER_STATE` and message | Code |
|---|---|---|---|---|
| stopped | running | `START`, safe for `SAFE_DELAY` | Busy, `Scheduler started` | `control()` 3833-3867 |
| stopped | hold START | `START` otherwise | Busy, `Unsafe conditions, the start waits for safe conditions` | 3852-3856 |
| running | hold RUN | unsafe at a pass | message `Unsafe conditions, the scheduler holds` / `No safety information, …` | `enter_hold()` 2475-2500 |
| hold | running | safe for `SAFE_DELAY` at a decision | `Safe conditions, …` (three variants) | `end_hold()` 2503-2540 |
| running, hold | stop requested | `STOP`, `ABORT`, all tasks finished (automatic), failed NIGHT_START/RESUME/SAFE/UNSAFE hook | — | 3870, 3885, 2669-2670, 1742, 1747 |
| stop requested (automatic) | running | a task becomes runnable before the shutdown hook ran | — | 2612-2615 |
| stop requested | stopped | shutdown hook finished, or none can run | the requested state and text | 1724-1725, 2616-2633 |
| shutdown hook running, `START` | running | the shutdown hook ends without a stop request | — | 1726-1729 |
| started | stopped, Alert | failed STARTUP hook; stop timeout | `The startup hook failed, …`; `The sequence or an agent did not stop in time, …` | 1718-1720, 2266-2272 |
| stopped | stopped, Alert | `ABORT` | `Scheduler aborted` | 3886-3888 |

Both tables become `static const` arrays in `_task.c` and `_exec.c` used by a debug check (`assert()` that every transition made is listed) and are copied into SCHEDULER.md.

---

## 3. The sequencer library

### 3.1 Loading the Scripting Agent's copy

`load_library()` sends this short script instead of the whole text (names as JSON literals, built by `_script.c`):

```js
if (typeof indigo_sequencer_source === "string") {
	(0, eval)(indigo_sequencer_source);
} else {
	indigo_define_text_property(<scripting>, "SCHEDULER_RESULT", "Scheduler", "Scheduler result", { TOKEN: "<token>", RESULT: "error", MESSAGE: "no embedded Sequencer library" }, { TOKEN: { label: "Token" }, RESULT: { label: "Result" }, MESSAGE: { label: "Message" }}, "Alert", "RO");
}
```

The indirect `eval` evaluates in global scope like `AGENT_SCRIPTING_RUN_SCRIPT` itself (Sequencer.md line 28), so the result is the same as sending the text: `Sequencer installed`, the properties, a kept owner, a kept running sequence.

### 3.2 Decisions

- **A library already loaded by a client is used as it is**, as now (SCHEDULER.md "Running a task"). The scheduler loads only while `SEQUENCE_STATE` is not defined. The integration case `library_without_estimate_uses_the_default` (`test_agent_scheduler.c` 4278-4288) deletes `Sequence.prototype.estimate` after the load and expects the default duration, so loading in every wrapper, as the planner does, would break an existing test and change documented behaviour.
- **When it is (re)loaded**: unchanged triggers (`process_library()` 2788-2804): the Scripting Agent is present, `SEQUENCE_STATE` is not defined, and the scheduler runs or a task needs an estimate; at most every `LIBRARY_RETRY_INTERVAL` = 30 s, at once after a change of the Scripting Agent (`library_sent = 0`, 3466-3468). **Never under a running sequence**: without `SEQUENCE_STATE` no sequence of the library runs, and `Sequencer.js` itself keeps a running sequence on a reload (`Sequencer.js` 661-663, 2161-2163).
- **No embedded library** (an older INDIGO on a remote host): the load script reports `RESULT: error` under its own token (a new `library_token` in `observed`, matched in `_observe.c` like the run and estimate tokens; every token still ends the owner scripts before it, 4579-4581). The handler sends once per appearance of the Scripting Agent: `The Scripting Agent '<name>' has no embedded Sequencer.js, update INDIGO on its host or load Sequencer.js from a client`, logs it, keeps `REASON` at `loading Sequencer.js` and keeps retrying every 30 s (Q1, Q2).
- **Consequence for remote hosts**: the scheduler now runs the library its Scripting Agent was built with, not its own. With a local Scripting Agent both are the same file. An older remote library lacks newer functions; the scheduler already copes (take/release guarded by `typeof`, `SUPPORTED` 0 without `estimate()`, empty `SEQUENCE_FAILURE`).

### 3.3 What is removed and changed

| Place | Change |
|---|---|
| `sched.c` 533-536 | `sequencer_js[]` and the `#include "Sequencer.js.dat"` removed |
| `agent_scheduler/Makefile.inc` | the `indigo_agent_scheduler.o: Sequencer.js.dat`, `Sequencer.js.dat:` and `$(BUILD_BIN)/indigo_hexdump:` rules removed; `LDFLAGS += -lindigocat` stays |
| `.gitignore` 34-35 | the comment and `/indigo_drivers/agent_scheduler/Sequencer.js.dat` removed |
| `indigo.xcodeproj/project.pbxproj` | build phases `42F3CCA37367850CFE821910` (target `indigo`, referenced at 17740, defined 17889-17906) and `F18BD98C4D8F82BE34AC9E6A` (target `indigo_m1`, referenced at 17699, defined 18052-18069) removed. The file reference `4A5E0C1D2F1A000000000001 /* Sequencer.js.dat */` (1319, group `library` at 9995) is the **Scripting Agent's** checked-in copy and stays; so do the `indigo_hexdump` target dependencies, which the scripting and MCP phases need |
| `indigo_agent_scheduler.vcxproj` | the four `PreBuildEvent` blocks (85-88, 115-118, 141-144, 171-174) removed; `.filters` has no entry for the file |
| `indigo_windows.sln` 34-36 | the scheduler's dependency on `indigo_hexdump` removed (no longer needed) |
| `indigo_test/Makefile` 2687-2689 | the rule that generates the scheduler's `.dat` removed; 2691-2692 (ASan build) loses the `.dat` prerequisite and lists the scheduler sources through one variable `SCHEDULER_SOURCES = $(wildcard ../indigo_drivers/agent_scheduler/*.c)`, so later splits need no edit there |
| `indigo_test/buildsystem/test_embedded_file_dependencies.py` 84-85 | `test_scheduler_object_follows_sequencer_dat` removed: it tests the removed rule (the other cases stay) |
| `indigo_docs/MAKEFILES.md` 39, 44, 46 | the scheduler line, `indigo_agent_scheduler.o` and the scheduler pre-build step removed |
| `doc/SCHEDULER.md` "Running a task", "Design principles" | the library comes from `indigo_sequencer_source`; the message of 3.2 |
| `.gitattributes` `*.dat -whitespace` | stays (the Scripting Agent and MCP files need it) |

**Not affected**: the Scripting Agent keeps building and embedding `library/Sequencer.js.dat` (`agent_scripting/Makefile.inc`, `indigo_test/Makefile` 2622-2634, its Xcode phases `5910D9EA…` and `598A1B52…`). `indigo_server` keeps its own web resource `resource/Sequencer.js.data` (`indigo_server/Makefile` 65-72, `indigo_server.c` 1960-1962), which serves `/Sequencer.js` to browsers and has nothing to do with the scheduler (Q7). The scheduler's integration tests already link the real Scripting Agent archive (`indigo_test/Makefile` 2684-2685), which defines the global; their `SEQUENCER_JS_PATH` is used only by cases in which a client sends the library.

---

## 4. Invariants and how each is verified

| # | Invariant | Verification |
|---|---|---|
| I1 | API unchanged: every `AGENT_SCHEDULER_*` property, item, permission, rule, label format, state, message and reason text | The integration suite (205 cases) unchanged and green at every sub-ticket. `git diff` of `indigo_agent_scheduler.h` empty. A script that extracts every string literal passed to `indigo_send_message()`, `reject()`, `indigo_update_property()` with a message, `set_reason()`, `set_scheduler_state()`, `stop_scheduler()`, `request_stop()` and every `indigo_init_*` label from the scheduler sources, sorted, is identical before and after each sub-ticket; the only addition is the message of 3.2 (S4). The result goes into the sub-ticket note |
| I2 | Config format and the load of an existing `~/.indigo/Scheduler_Agent.config` unchanged, history entries included | Integration persistence cases unchanged (restart, restored counters, measured durations, old history entries `history_restores_entries_of_older_versions`). New `_history` and `_task` unit tests with golden strings for `history_text()`, `restore_history()` of 5-, 7- and 9-field entries, `#urgent`, `#safety`, `status_string()`/`apply_status()`. Round-trip check per sub-ticket that touches persistence: a synthetic config covering every saved property, all history formats and task statuses is loaded by the agent before and after the change and re-saved; the two re-saved files must be byte-identical (script and result in the ticket note; the file is synthetic, never the owner's own config) |
| I3 | The task text is never altered | Code invariant: the text is assigned only in `create_task()` and `replace_text()` from the client's value (kept in `_task.c` with a comment); integration cases for the 16 KiB text and names with quotes and backslashes; the round-trip of I2 compares the `TASK` items |
| I4 | Identical plans | `_sky.c`, `_plan.c`, `_night.c` unchanged (`git diff --stat` empty for them). `bench_scheduler_plan` (1000 seeded random nights, both strategies) prints identical lines before and after, except the timing lines. The plan input builder moved to `_select.c` gets a unit test that builds `scheduler_plan_task[]` from random task sets and compares it field by field with values computed in the test from the rules of SCHEDULER.md |
| I5 | Identical decisions | Moves are verbatim (reviewed with `git diff --color-moved=zebra`); every sub-ticket runs the full scheduler gate (section 6). New pure-module tests pin the extracted logic. For `_select.c` a seeded regression test records, from the first extracted version (before any edit), the selected slot and reason for 500 random task sets and times, and the later sub-tickets must reproduce it. `tools/scheduler_sandbox.py --script tools/scheduler_sandbox_night.txt` passes |
| I6 | Threading: no bus call under `observed.mutex`, no new mutex, no blocking wait | Review; the ASan build of the integration suite (`test_agent_scheduler_asan`) green; a grep check that `_observe.c` calls no `indigo_change_*`, `indigo_update_*`, `indigo_send_message` |

---

## 5. Migration plan (sub-tickets)

Each sub-ticket is linked with `--related-ticket-id ce145b65…`, keeps every gate of section 6 green, updates Xcode (both targets `indigo` and `indigo_m1` plus the `agent_scheduler` group), the `.vcxproj` and `.filters` for each added file, and the relevant part of SCHEDULER.md. The parent lands as one commit; the driver version is bumped once, in S4 (Q6).

| # | Content | Files | Tests added / gate | Risk |
|---|---|---|---|---|
| S1 | `_internal.h`; move-only split of the bus side into `_commands.c`, `_persist.c`, `_exec.c`, `_hooks.c`, `_publish.c`; plan arrays and static buffers into the private data; `SCHEDULER_SOURCES` in `indigo_test/Makefile` | new bus files, `sched.c`, project files, `indigo_test/Makefile` | gate only; string-literal check I1 | low: mechanical; `static` functions become shared prototypes |
| S2 | `_history.c` (history, labels, time ranges) and the `STATUS` format into `_task.c` (record and predicates only) | `_history.c`, `_task.c` | `test_agent_scheduler_history.c`, `test_agent_scheduler_task.c` (status); round-trip I2 | low |
| S3 | `_script.c`: JSON, scripting view, wrappers, take/release, estimate mapping; byte-identical output | `_script.c` | `test_agent_scheduler_script.c` with golden scripts taken from the current code (quotes, backslashes, U+2028, remote names, estimate on/off) | low |
| S4 | the library from `indigo_sequencer_source` (section 3), the missing-library message, removal of `Sequencer.js.dat` everywhere, MAKEFILES.md, SCHEDULER.md "Running a task", version bump | `_script.c`, `_exec.c`, `_observe` part in `sched.c`, build/project/test files of 3.3 | script test for the load script; buildsystem tests; full gate incl. simulators and two servers; Linux build from a clean tree without the `.dat` | medium: remote older hosts (Q1, Q2) |
| S5 | `_task.c` transitions (table 2.6) called by `finish_task()`, `finish_stop()`, `update_task_states()`, `select_task()`, `reset_task()`, `replace_text()` | `_task.c`, `_exec.c`, `_commands.c` | unit tests of every row of 2.6, incl. one-off urgent removal and the saved form | medium: messages and history stay in `_exec.c`, transitions must keep their order relative to them |
| S6 | `_observe.c` (callback reducers, role names) and `_safety.c` | `_observe.c`, `_safety.c`, `sched.c`, `_hooks.c` | `test_agent_scheduler_observe.c` (Busy/end counting, stale results, owner-script matching incl. a release by hand, busy bits with a remote solver, presence limit 16), `test_agent_scheduler_safety.c` (Alert shorter than a tick, missing info, first Ok, `SAFE_DELAY`) | medium: callback logic, ordering |
| S7 | `_select.c`: hook kinds, urgent and ordinary selection, all finished, plan input, task labels; selection returns a reason code and no longer plans or publishes itself | `_select.c`, `_exec.c`, `_publish.c` | `test_agent_scheduler_select.c` incl. the seeded regression of I5 (recorded before the edit), plan-input test of I4 | medium-high: the WAITING branch of `select_task()` plans (2146-2151); the order "plan, then reason" must stay |
| S8 | the decision point (2.4): step tables, `plan_now()`, flags grouped in one `scheduler_due` struct; phase and process tables 2.7 with the debug check | `_exec.c`, `_hooks.c` | gate; unit test that the tables are consistent | medium |
| S9 | publishing discipline (2.5) | `_publish.c`, callers | gate; integration counters unchanged | medium: changes the relative order of message-less updates (Q4); can be dropped without affecting S1-S8 |
| S10 | documentation: SCHEDULER.md "Architecture" gets an "Implementation" subsection (modules, threads, decision point, publishing, both transition tables), "Implementation phases" and "Testing" updated; PROPERTIES.md source note if needed; final recorded run | docs, README test record | `python3 tools/run_driver_test.py agent_scheduler` | low |

S2 and S3 are independent of each other; S4 needs S3; S5-S8 build on S1. If the owner prefers the library switch first because it is small, S4 can move before S1 with `_script.c` created there (Q5).

---

## 6. Testing

**New unit tests** (in `indigo_test/unit/`, linked through `$(BUILD_DRIVERS)/indigo_agent_scheduler.a` like the existing ones, added to `UNIT_TESTS` in `indigo_test/Makefile`, to Xcode and run by `make -C indigo_test test-unit` and the `unit` flow check):

| Test | Module | Covers |
|---|---|---|
| `test_agent_scheduler_task.c` | `_task.c` | every transition of 2.6, delays and retry counting, saved form RUNNING→RETRY and WAITING→QUEUED, `STATUS` round trip, duration source and clamping |
| `test_agent_scheduler_history.c` | `_history.c` | entry limit 200, tabs and line breaks replaced, labels cut at 511 bytes without splitting UTF-8, saved text and restore of every format, `#urgent` limits, `#safety` unsafe → now |
| `test_agent_scheduler_script.c` | `_script.c` | golden wrappers, take/release, load script, JSON escaping, scripting view with and without host suffix, estimate mapping (unsupported, unknown, overheads, clamp to 86400, error) |
| `test_agent_scheduler_observe.c` | `_observe.c` | as in S6 |
| `test_agent_scheduler_safety.c` | `_safety.c` | as in S6 |
| `test_agent_scheduler_select.c` | `_select.c` | urgent order, estimate pending, WAITING reasons with "before the end of the run", hooks never selected, all-finished rule, labels and lights, seeded regression, plan input |

**Gates per sub-ticket** (all unchanged existing tests):

- `make -C indigo_test test-unit` (header, sky, plan, night and the new ones);
- `make -C indigo_test test-agent-scheduler` (205 cases) and the ASan build `test_agent_scheduler_asan`;
- `make -C indigo_test test-scheduler-simulators` and `test-scheduler-two-servers`;
- `make -C indigo_test test-scheduler-sandbox`;
- `make -C indigo_test test-buildsystem` for S1 and S4;
- `bench_scheduler_plan` comparison (I4) for S1, S7, S8;
- the I1 string-literal check and, where persistence is touched, the I2 round-trip.

**Recorded run**: the final run of the parent ticket is `python3 tools/run_driver_test.py agent_scheduler` (non-interactive simulator run, mode to be confirmed by the owner when it is requested), which runs `test_agent_scheduler`, `test_agent_scheduler_simulators` and `test_agent_scheduler_two_servers` and records the result in the README `## Testing` section and `TEST_SUMMARY.md`.

**Platforms**: Linux build and tests are verified; macOS (Xcode project) and Windows (`indigo_windows.sln`) are reported as not verified unless a host is available.

---

## 7. Out of scope, and ideas for separate tickets

Out of scope (would add functionality; owner approval needed for each):

- restart reconciliation through a persisted dispatch marker (planner §8.2, §9.11);
- pause (planner §9.6);
- any change to the strategies, the score or the plan.

Ideas worth a separate ticket:

1. **Event-driven passes**: let callbacks queue an immediate pass (with the snapshot) and schedule the next pass at the earliest due time instead of every 0.5 s. Lower latency and idle CPU, but it changes timing that SCHEDULER.md describes ("the agent's next evaluation half a second later") and the guard that lets late updates of an aborted sequence arrive before the next start (`stopped_now`, 3367-3385). Needs its own analysis and tests.
2. **Library version check**: warn when a library loaded by a client differs from `indigo_sequencer_source` (the global can be read, Sequencer.md line 28). Useful to diagnose old libraries, but it is a new message.
3. **The server's web copy** `indigo_server/resource/Sequencer.js.data`: could be served from the same generated file as the Scripting Agent's copy. Separate build change in `indigo_server` (Q7).
4. **Priority for ABORT/STOP requests** on the queue (planner §3.2): would let an ABORT overtake queued uploads; a visible ordering change.
5. **`@timeout`** (SCHEDULER.md phase 7) becomes simpler on top of the step table of S8.

---

## 8. Questions for the owner

1. **Message for a Scripting Agent without the embedded library.** Proposed: `The Scripting Agent '<name>' has no embedded Sequencer.js, update INDIGO on its host or load Sequencer.js from a client`, sent once per appearance of the Scripting Agent, retried silently every 30 s. *Recommendation: accept this text.*
2. **`REASON` in that case.** Keep `loading Sequencer.js` (no API change) or add a new reason such as `the Scripting Agent has no embedded Sequencer.js` (a new documented value in the guide and SCHEDULER.md)? *Recommendation: keep `loading Sequencer.js`; the message explains it.*
3. **Tick.** Keep the periodic 0.5 s pass in this ticket (identical timing) and treat event-driven passes as a separate ticket (7.1)? *Recommendation: yes, keep it.*
4. **Publishing discipline.** Rule 2.5.3 coalesces message-less updates at the end of a pass, which changes their order and number within one pass on the bus (no value, state or message changes). Accept, or leave publication as it is (drop S9)? *Recommendation: accept, as the last sub-ticket, so it can be dropped alone if a client depends on the order.*
5. **Order of the sub-tickets.** Behaviour-neutral moves first (S1-S3, then S4), or the library switch first because it is small and closes a3b3c361? *Recommendation: S3 then S4 right after S1, as planned; it keeps the switch small and isolated.*
6. **Driver version.** One bump for the whole ticket in S4 (0x03000031 → 0x03000032), since the parent lands as one commit? *Recommendation: yes.*
7. **a3b3c361.** Close it as done by this ticket for the scheduler, and leave the server's web resource copy (7.3) to a new ticket if wanted? *Recommendation: yes; the server copy serves browsers and is a different concern.*
8. **Removal of `test_scheduler_object_follows_sequencer_dat`** from `indigo_test/buildsystem/test_embedded_file_dependencies.py`: it tests the rule this ticket removes. *Recommendation: remove the case; the scheduler test suites themselves stay unchanged.*
9. **Number of files.** Six new pure modules and five bus-side files plus `_internal.h` (twelve new files). Alternatively fewer, coarser files (for example `_history` merged into `_task`, `_safety` into `_observe`). *Recommendation: the proposed split; each file has one concern and its own unit test.*
