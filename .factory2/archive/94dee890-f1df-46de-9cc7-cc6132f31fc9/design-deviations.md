# Accepted deviations of the implementation from the approved design

Ticket 94dee890-f1df-46de-9cc7-cc6132f31fc9 (agent_planner). Compiled in sub-ticket 8 (b5ead4cc-eddc-4c95-ba6a-eb6dc76ce69d) from a comparison of `design.md` with the code on the branch after sub-tickets 1-7, and from the review records of the closed sub-tickets. Each entry gives what the design says, what the code does, why, and where. Paths are relative to `indigo_drivers/agent_planner/` unless stated otherwise. `design.md` itself is unchanged.

The archived records of sub-tickets 1-5 hold the review verdicts but not the implementers' numbered deviation lists ("deviations 1-8", "readings 1-12" are referred to by the reviews but were reported to the coordinator only). The entries below for those sub-tickets are therefore the ones visible in the code and in the review texts; the list is complete for sub-tickets 6 and 7 as reported.

## 2. Architecture

### 2.3 Related agents and roles

- **Design:** the namespace rule requires every bound Imager, Guider, Solver and Mount agent on the host of a remote Scripting Agent, and the next sentence says the Mount Agent used for the site may be anywhere. The two sentences contradict each other when one Mount Agent serves both roles.
- **Code:** a related Mount Agent on another host than the Scripting Agent refuses `EXECUTE_PLAN` with `Agents must be on the host of the Scripting Agent`; the Auxiliary Agent may be anywhere. An unrelated Mount role uses `Mount Agent` on the Scripting Agent's host for the sequencer.
- **Why:** there is only one Mount role; it is also the mount of the sequencer ownership, so the stricter sentence wins.
- **Where:** `indigo_agent_planner.c`, `namespaces_consistent()`, `agent_in_use()`.

### 2.5 Sequencer ownership

- **Design:** the prepare result is reported under the token `prepare:<process start time>`.
- **Code:** the token is `prepare:<process start>#<n>`, `n` counting the prepare scripts of the process.
- **Why:** a postponed start sends the prepare script again; the counter keeps a late answer of an earlier attempt from confirming a later one.
- **Where:** `indigo_agent_planner.c`, `send_prepare()`.

- **Design:** stale ownership after a restart is released when no process runs and no orphan is monitored (11.3).
- **Code:** the release is also gated by a `restored` flag and by `CONFIG` not being Busy; `release_stale()` is the single path for stale releases.
- **Why:** review of sub-ticket 6 (round 2) found a race: before the configuration restore ends, a RUNNING record is not yet known, and an early release would drop the ownership of a still running orphan.
- **Where:** `indigo_agent_planner.c`, `release_stale()`, `config_load_finalizer()`.

### 2.6 Scripting protocol

- **Design:** the wrapper sketch declares `planner_task` as a variable of the wrapper function.
- **Code:** `planner_task` is a global of the interpreter; the estimate wrapper restores the previous value (or deletes it) when it ends, also after a throw.
- **Why:** the body is evaluated by indirect `eval` in global scope and does not see the wrapper's local variables; an estimate may run while a planner sequence reads `planner_task` in its steps.
- **Where:** `indigo_agent_planner_exec.c`, `planner_script_run()`.

- **Design:** `run` is the ordinal of the execution among the task's records.
- **Code:** as designed for a dispatch; for an estimate `run` is the number of records plus 1.
- **Why:** an estimate has no record; it describes the next execution.
- **Where:** `indigo_agent_planner_exec.c`, `planner_script_run()`.

- **Design:** a body that never calls `start()` ends OK (stated for runs); only a throwing body is named a script error (6.6).
- **Code:** in estimation mode a body that never calls `start()` gets `The task did not start a sequence` and is a script error; an estimate answer with `SUPPORTED` false (a loaded library without `estimate()`) is an environment failure, retried when a suitable Scripting Agent appears.
- **Why:** a body without `start()` can never run; a missing `estimate()` is not the task's fault.
- **Where:** `indigo_agent_planner_exec.c`, `planner_script_run()`, `planner_estimate_apply()`.

- **Design:** a dispatch is confirmed by `AGENT_PLANNER_DISPATCH`, and the outcome is the first `SEQUENCE_STATE` that is no longer Busy.
- **Code:** the outcome is taken only after `SEQUENCE_STATE` was seen Busy since the dispatch (`run_busy`), or after the confirmation when the Busy update was missed.
- **Why:** the Busy update of `SEQUENCE_STATE` can arrive after the dispatch confirmation; the earlier Ok of the previous sequence must not end the new record.
- **Where:** `indigo_agent_planner.c`, `sequence_event()`, `stop_check()`.

### 2.7 Embedded Sequencer library

- **Design:** "the three `PreBuildEvent`s" of `indigo_agent_scripting.vcxproj`.
- **Code:** the project has four configurations and all four `PreBuildEvent`s generate `library/Sequencer.js.dat`.
- **Why:** the design miscounted; every configuration needs the rule.
- **Where:** `indigo_drivers/agent_scripting/indigo_agent_scripting.vcxproj` (sub-ticket 5).

## 3. Task format

- **Design (3.1):** the body is kept byte for byte except CRLF and a leading byte-order mark.
- **Code:** trailing white space of the body is also dropped.
- **Why:** the XML adapters and the configuration reader trim text values, so a body ending with a newline would come back changed from every XML client and every restart, and change its body hash.
- **Where:** `indigo_agent_planner_task.c`, `planner_task_parse()`.

- **Design (3.3):** other numbers are written as the shortest exact decimal.
- **Code:** the shortest decimal with at most 6 decimals that reads back to the same value; a computed value that needs more is rounded to 6 decimals. The parser accepts up to 18 digits.
- **Why:** review of sub-ticket 1 found that a non-terminating computed value (for example an estimate of 1000/3 s) was written with 15 decimals and refused on reload, which refused the whole task and suspended saving.
- **Where:** `indigo_agent_planner_task.c`, `format_number()`, `parse_decimal()`.

- **Design (3.6, 3.7):** errors are `line <n>: <key>: <problem>`.
- **Code:** as designed for ADD; an edit error is prefixed with the task, `task <uuid>: line <n>: @<key>: <problem>`, and a write that names an unknown item or the same item twice is refused with `unknown task <uuid>` or `task <uuid> is written twice`.
- **Why:** one write may edit several items, so the error must say which one.
- **Where:** `indigo_agent_planner.c`, `tasks_handler()`.

- **Design (3.4):** a SUCCEEDED record has an empty description.
- **Code:** a SUCCEEDED hook record keeps the triggers it ran for as its description.
- **Why:** 9.1 requires that a hook record names its trigger; the trigger is the only identification of an occurrence.
- **Where:** `indigo_agent_planner_exec.c`, `hook_end()`.

## 5. Public properties

- **Design (5.2, 6.8):** the list of `STATUS.REASON` texts.
- **Code:** adds `paused` while the plan execution is paused, `no tasks` during `EXECUTE_PLAN` without ordinary or urgent tasks, and the text about suspended automatic saving. `waiting for the Scripting Agent`, `no embedded Sequencer library` and `all tasks finished` are not used as reasons: those cases refuse or end the process with a message instead.
- **Why:** a paused planner must say why nothing runs; the other cases never leave a waiting process.
- **Where:** `indigo_agent_planner.c`, `decide()`, `set_paused()` callers, `compute_status()`.

- **Design (5.2):** `STATUS.LAST_UNSAFE` is the time of the last unsafe report; `STATUS.NIGHT` is the current or next planner night.
- **Code:** `LAST_UNSAFE` is the time an unsafe report began or ended last, empty before the first one (the attach time of decision Q8 is used internally but not published); `NIGHT` is the night of the last planning run.
- **Why:** the published time tells when the conditions last changed, which the `SAFE_DELAY` count starts from; the night is a result of planning.
- **Where:** `indigo_agent_planner.c`, `safety_update()`, `compute_status()`.

- **Design (5.2, 7.7):** ABORT, STOP and PAUSE requests are described for the cases that change something.
- **Code:** a request that changes nothing (a second STOP, STOP during an ABORT, ABORT without a process, both items off, a pause that is already on or off) is answered with the current state and a message, for example `The stop is already in progress`, `The abort is in progress, STOP changes nothing`, `Nothing to abort or stop`, `The plan execution is already paused`. A start request while a process runs is answered Busy with `A process is already running`.
- **Why:** every request gets an update, so a client is never left waiting.
- **Where:** `indigo_agent_planner.c`, `abort_handler()`, `execute_abort()`, `execute_stop()`, `pause_handler()`, `start_handler()`.

- **Design (7.1):** failures of the checks of steps 1-2 end the started process with ALERT.
- **Code:** `No Scripting Agent is related`, `Agents must be on the host of the Scripting Agent` and `No site: ...` refuse the `EXECUTE_PLAN` request; the process does not start.
- **Why:** nothing has started yet, so a refusal is the accurate answer; the visible result (Alert with the message) is the same.
- **Where:** `indigo_agent_planner.c`, `execute_start()`.

## 6. Planning

- **Design (6.2):** the horizon runs to the later of the next sunrise and the end of the coming night.
- **Code:** literal reading: when planning between the end of a night and sunrise, the "coming night" is the following one, so the horizon runs to its end (see open points).
- **Where:** `indigo_agent_planner_sky.c` (sub-ticket 2, review note b).

- **Design (6.3):** Moon positions as computed by `indigocat`.
- **Code:** geocentric Moon altitude without parallax.
- **Why:** review of sub-ticket 2 measured the effect: altitude 0 lies within about 0.2° of the almanac moonrise (parallax and refraction nearly cancel), separation and illumination errors are up to about 1° and 0.9 %, small against heuristic Moon limits.
- **Where:** `indigo_agent_planner_sky.c`.

- **Design (6.5):** ALTITUDE keeps the existing PLANNED times when only time changed.
- **Code:** each kept time stays with its own record (record index carried through the search), not only the set of times.
- **Why:** review of sub-ticket 4 found that kept times were reassigned between records when their array order differed from their time order.
- **Where:** `indigo_agent_planner_plan.c`, `seed_kept()`, `write_back()`, `commit()`.

- **Design (6.6):** estimates are requested at ADD and at a body edit for every task.
- **Code:** hooks get no estimate; their duration is only their `@duration` (60 min default when unset).
- **Why:** a hook is not planned; its time matters only as the reserved `@duration` at night boundaries and the lead of RESUME.
- **Where:** `indigo_agent_planner_exec.c`, `planner_estimate_needed()`.

- **Design (6.8):** a reason names the first failing constraint.
- **Code:** the reason of an unplaced execution rounds the run end to the 60 s grid, so it may name a constraint where the exact spans only lacked free time.
- **Why:** diagnostic text only; accepted as non-blocking in the review of sub-ticket 3.
- **Where:** `indigo_agent_planner_plan.c`, `unplaced_reason()`.

- **Design (6.9, 7.2 step 11):** "a new night begins" makes the plan dirty and the next night is planned when the horizon end is reached.
- **Code:** a new night is detected as reaching the horizon end of the last plan.
- **Why:** the horizon is defined by the night, so its end is the exact moment the plan runs out; no separate night clock is needed.
- **Where:** `indigo_agent_planner.c`, `decide()`.

## 7. Execution

- **Design (7.1 step 5):** orphans are reconciled after load and take.
- **Code:** an orphan of a restart is adopted and awaited first; prepare and take follow when its sequence ends (`Plan execution started, the running execution <uuid> is adopted`). The ownership of the orphan is kept meanwhile.
- **Why:** the prepare script refuses while a sequence runs, and the orphan's sequence is the planner's own; reloading the library under it is forbidden by 2.7.
- **Where:** `indigo_agent_planner.c`, `execute_start()`.

- **Design (7.2 step 10, 7.9):** a record is dispatched while `now ≤ latest`.
- **Code:** a late dispatch is allowed also when its run overlaps the next PLANNED record; that record is not failed but delayed: it is dispatched after this run while its own latest start has not passed, and the slip makes the plan dirty, so with `AUTO_RESCHEDULE` it is planned again first.
- **Why:** two executions cannot run at once; the later one keeps its latest start as the limit.
- **Where:** `indigo_agent_planner.c`, `decide()`.

- **Design (7.4 vs 7.7):** the 7.4 table says an OK outcome records SUCCEEDED "even when an abort came too late"; 7.7 says a user ABORT is final at once.
- **Code:** a user ABORT records `retry pending: aborted by user` at once and a later OK does not revise it; the OK rule applies to urgent and unsafe interruptions.
- **Why:** 7.7 states the ticket's requirement that an explicit ABORT is final at once.
- **Where:** `indigo_agent_planner_exec.c`, `planner_exec_outcome()` (`PLANNER_CAUSE_USER`); `indigo_agent_planner.c`, `execute_abort()`.

- **STOP runs no hook — owner decision 2026-11-29, supersedes design 7.7 and 9.**
- **Design (7.7, 9.2):** STOP lets the running execution or hook finish, runs SHUTDOWN and ends OK; SHUTDOWN runs at every end by STOP or the automatic stop.
- **Code:** STOP lets the record that runs (ordinary, urgent or a hook, also a SHUTDOWN hook of the automatic stop) finish with its normal outcome, then the process ends at once: no SHUTDOWN, no remaining hooks of the current occurrence, no pending occurrence (UNSAFE and NIGHT_END included), no further dispatch. With nothing running (waiting, standby, unsafe hold, paused, a start not yet confirmed or postponed) the process ends at once without a hook. The end is OK `Plan execution stopped`; a stopping failure of the hook that ran when STOP arrived ends it ALERT with that failure, and a STOP during the SHUTDOWN of the automatic stop keeps the message of that end. PHASE is STOPPING while the record finishes. A record held by a forwarded pause stays paused until the pause is turned off (then it finishes and the process ends) or ABORT escalates the STOP. SHUTDOWN still runs at the automatic stop, at the horizon end without AUTO_RESCHEDULE and after a stopping hook failure without a STOP; ABORT, the stop timeout and both items in one write are unchanged. Implementation decision 9 (SHUTDOWN at a STOP after the sequencer was taken) is withdrawn.
- **Why:** owner decision: everything after a STOP is the operator's responsibility.
- **Where:** `indigo_agent_planner.c`, `execute_stop()`, `finish_stop()`, `after_execution()`, `hook_step()`, `decide()`.

- **Design (7.7, 9.2):** a failing hook ends ALERT.
- **Code:** an Alert end requested while an Ok end is pending (for example a stopping UNSAFE hook failure before the SHUTDOWN of the automatic stop) overrides it; at an end by STOP the stopping failure of the hook that was running overrides the Ok end the same way.
- **Why:** a failure must not be hidden by a graceful end.
- **Where:** `indigo_agent_planner.c`, `request_end()`, `finish_stop()`.

## 8. Urgent tasks

- **Design (8.1):** eligibility needs the retry delay passed.
- **Code:** also the `@executions every` spacing since the task's previous start.
- **Why:** the spacing is a constraint of the task (6.3) that an urgent task must not bypass.
- **Where:** `indigo_agent_planner_exec.c`, `planner_urgent_eligible()`.

- **Design (8.2):** `abort_current` aborts when the urgent task is eligible.
- **Code:** whether the running execution is aborted is decided by the first eligible urgent task in order only; a later eligible one with `abort_current` behind a first one with `after_current` does not abort.
- **Why:** the first task is the one that runs next; its policy decides.
- **Where:** `indigo_agent_planner.c`, `urgent_candidate()`, `running_checks()`, `decide()`; `indigo_agent_planner_exec.c`, `planner_urgent_select()`.

## 9. Hooks

- **Design (9.2):** standby starts when an IDLE or NIGHT_END occurrence runs.
- **Code:** an occurrence of a trigger that no enabled hook declares changes no standby.
- **Why:** with no hook nothing was put away, so no RESUME is needed.
- **Where:** `indigo_agent_planner.c`, `complete_occurrence()` (standby changes only for a trigger an enabled hook declares).

- **Design (7.6, 9.2, 10):** pause semantics for hooks are not stated.
- **Code:** while paused only UNSAFE, NIGHT_END and SHUTDOWN hooks start, and these three are never paused: the pause is not forwarded to their sequence, also when it is requested while one runs or when the hook serves another trigger as well.
- **Why:** review of sub-ticket 7 (round 1) found that a user pause froze the UNSAFE hook (roof closing) and a STOP hung in SHUTDOWN.
- **Where:** `indigo_agent_planner.c`, `pause_exempt()`, `dispatch_answer()`, `pause_handler()`.

- **Hooks accept `@priority` and are ordered by it — owner decision 2026-11-29, extends design 9.1.**
- **Design (3.2, 9.1):** `@priority` is a key of ordinary and urgent tasks; the hooks of an occurrence run by `@created`, then UUID.
- **Code:** a hook accepts `@priority` with the same range, default and published form; the hooks of one occurrence run by `@priority`, the higher level first as ordinary tasks are ranked, then `@created`, then UUID. Trigger precedence, the coalescing of a hook that serves two pending triggers, the failure rules and the RESUME lead are unchanged. An edit of a hook's `@priority` alone is a metadata edit that does not make the plan dirty.
- **Why:** owner decision.
- **Where:** `indigo_agent_planner_task.c`, `keys[]`, `planner_task_serialize()`, `same_plan_attributes()`; `indigo_agent_planner_exec.c`, `compare_hooks()`.

- **Design (11.3):** an orphan of a restart is adopted by EXECUTE_PLAN; the triggers of an adopted hook are not stated.
- **Code:** the triggers of an adopted hook record are read back from its description, which the dispatch wrote; a record that names none (an edited store) takes the task's declared triggers. Pause exemption, PHASE `HOOK` and the unsafe hold then treat it as a freshly dispatched hook.
- **Why:** without its triggers an adopted SHUTDOWN, NIGHT_END or UNSAFE hook was paused and showed RUNNING.
- **Where:** `indigo_agent_planner.c`, `execute_start()`; `indigo_agent_planner_exec.c`, `planner_trigger_parse()`.

- **Design (9.2):** a hook aborted by the unsafe hold is recorded `aborted: unsafe`.
- **Code:** it becomes UNPLANNED with `<triggers>: aborted: unsafe` and no return count.
- **Why:** a hook record is never planned again, so a return count has no meaning.
- **Where:** `indigo_agent_planner_exec.c`, `hook_end()`, `planner_exec_return()`.

- **Design (9.1):** hooks have no retries; a refused dispatch is not covered.
- **Code:** a hook dispatch refused because another sequence runs is retried at the next decision, not failed.
- **Why:** the refusal is caused by the environment, not by the hook.
- **Where:** `indigo_agent_planner.c`, `dispatch_refused()`.

## 10. Safety

- **Design (10):** the hold ends at the first decision after `SAFE_DELAY`; SAFE runs in a night with work.
- **Code:** when the hold ends with a dirty plan, planning runs first, then SAFE (or STARTUP) is decided on the new plan.
- **Why:** "a night with work" depends on the plan.
- **Where:** `indigo_agent_planner.c`, `decide()` (planning before `leave_hold()`).

## 16. Tests

- **Design (16, sub-ticket 7):** safety tests with the Auxiliary Agent and the aux simulator.
- **Code:** the tests use a stand-in Auxiliary Agent that publishes `AGENT_AUX_SAFETY` directly.
- **Why:** the planner reads only that property; the stand-in drives every light state deterministically.
- **Where:** `indigo_test/integration/test_agent_planner_safety.c`.

- **Design (16, sub-ticket 8):** a new `README.md` of the agent, and a case in `test_agent_planner_task` that parses the README example.
- **Code:** the README is not created (owner approval pending; a draft is in `README.draft.md` next to this file), and no test case was added because sub-ticket 8 changes no code. The examples of the draft and of `indigo_docs/INDIGO_AGENTS.md` were checked against the parser of the branch with a scratch program.

## Open points for the owner

1. When planning between the end of a night and sunrise, the horizon runs to the end of the following night (the literal reading of 6.2).
2. ALTITUDE inserts only executions of tasks with a target; tasks without `@target` (quality 0) are placed by COMPACT only and are not inserted by the ALTITUDE search.
3. Windows and Linux builds of the planner are unverified; all runs so far were on macOS.
4. `indigo_drivers/agent_planner/README.md` waits for the owner's approval; the proposed text is `README.draft.md` in this directory.
