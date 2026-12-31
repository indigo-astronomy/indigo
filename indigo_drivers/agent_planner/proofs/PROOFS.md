# Planner Agent proofs

Run the complete suite from the repository root with Python 3.9+ and an installed Lean 4.37.1 toolchain.

```sh
python3 indigo_drivers/agent_planner/proofs/verify.py
```

The command uses `lean` on PATH. Set `LEAN` to an absolute compiler path to select another installation. The script uses the standard libraries, builds into a fresh temporary directory and removes it on exit. It checks the module inventory, compiles with warnings as errors, checks a named theorem in each module and queries Lean for the transitive axiom dependencies of **every** compiled declaration in these modules. It permits only `propext`, `Classical.choice` and `Quot.sound`. In particular, `sorryAx` and extra axioms fail the audit.

## Reading the results

These are hand-written Lean models of [the design](../doc/DESIGN.md) and the C branches below. A theorem ranges over all inputs meeting its hypotheses. The kernel checks the Lean statements. Matching the translation and its inputs to C still requires source review and differential tests. All modules use the `Planner` namespace. The original three proofs supply the interval, occupancy and placement foundations.

Inputs represent stable counted arrays with valid indices, successful allocations and unique task and record identities. Time is signed integer seconds unless specified. C intermediates must fit their machine types. Rounded values, astronomical samples, sort keys, light and message classifications and device reports are inputs. The proofs do not establish floating-point accuracy, continuous sky visibility, optimal schedules, hardware behavior, memory safety or liveness of asynchronous callbacks.

### Planning

The source is [indigo_agent_planner_plan.c](../indigo_agent_planner_plan.c), principally DESIGN §§7.1, 7.6–7.8 and 10.

| Module and theorem | C correspondence and claim |
| --- | --- |
| [EarliestStart](EarliestStart.lean) · `earliestStart_correct` | `earliest_start`, `clear_urgent`. Minimum feasible start or no solution, for sorted occupied intervals and ordered spans with the first urgent start covered. |
| [UrgentReservationMerge](UrgentReservationMerge.lean) · `mergeUrgent_earliestStart` | `reserve_urgent`. Filling gaps shorter than every ordinary duration preserves the first feasible ordinary start. |
| [CompactPlacement](CompactPlacement.lean) · `placement_sequence` | `place_compact`. Jumping and caching give the same task/start sequence as a second-by-second scan with the same priority levels and comparator. |
| [UrgentForecast](UrgentForecast.lean) · `earliest`, `winner`, `reuse`, `compressed` | `urgent_start`, `reserve_urgent`. Only the start second must avoid fixed work. The minimum wins, then higher priority and the rank supplied by `compare_candidates`. Successive reservations are ordered, positive and safe to merge. |
| [AltitudePreservation](AltitudePreservation.lean) · `search_preserves`, `written`, `no_loss` | `add_item`, `remove_item`, `write_back`. Any finite sequence of moves, exchanges and insertions preserves pinned items and never lowers a task count. Writing back in item order produces that many slots with their record tags. |
| [AltitudeFeasibility](AltitudeFeasibility.lean) · `interval_edit`, `exchange` | `find_best_start`, `chain_holds`, `item_feasible`, `exchange_executions`. Inserting into an enumerated free gap or exchanging two checked items preserves fit, clearances and spacing. Exchanged items are separated by the old gap even though both tests skip both items. |
| [AltitudeTermination](AltitudeTermination.lean) · `progress`, `bounded`, `shared` | `count_evaluation`, `search_run`, `place_altitude`. An improving pass consumes evaluations. Recursion decreases the unused budget. The kept and fallback searches together stay within the configured budget. |
| [PlanStability](PlanStability.lean) · `keptFrom_le`, `unchanged`, `retained`, `holds` | `kept_from`, `seed_kept`, `holds_compact`. The bound includes previous same-task starts. A feasible accepted record keeps its identity and selected time through search and write-back. A kept result needs per-task coverage even when its score is lower. |
| [ResumePreservation](ResumePreservation.lean) · `no_loss` | `places_all`, `place_executions`. With the same task identities in any order, a completed second pass either covers every first-pass count or the first plan is restored. |

Forecast recomputes offers in each round. `reuse` proves that a cached miss or still-current minimum remains valid as the lower bound rises. The C initial zero cache assumes a positive first lower bound. The model omits cache storage, uses a fuel limit for prefixes (use the initial sum of remaining slots), and assumes successful forecast executions. ALTITUDE represents sorting and removal by permutations, starts from the actual remaining items and gap boundaries, and takes `latest_start` and scores as inputs. It does not prove candidate enumeration or score maximization. Each pass is a finite trace of charged evaluations with net accepted gains attributed to individual evaluations, two charges per exchange. Abort is polled every 1024 charges. The budget is per strategy call, so a separate RESUME pass has its own budget.

### Time and visibility

| Module and theorem | C correspondence and claim |
| --- | --- |
| [FeasibleSpans](FeasibleSpans.lean) · `bounded_cell`, `refined_spans_iff`, `run_iff`, `final_opening` | [Sky](../indigo_agent_planner_sky.c) `refine_cell`, `next_sample`, `planner_sky_check_run`, `planner_sky_track_spans`, §§7.3–7.4. Under the cell conditions below, an inclusive interval lies inside an emitted span exactly when every integer second passes the point check. |
| [NightWindow](NightWindow.lean) · `normalized`, `cyclic`, `endpoints` | Sky `planner_sky_in_nightly_window`, §7.4. C remainder normalization, including negative epochs, gives a periodic inclusive window through midnight for distinct valid endpoints. |
| [SpacingAndRetry](SpacingAndRetry.lean) · `least` | Plan `planner_plan_earliest`, §§5.5, 7.4. The fold gives the least bound satisfying all applicable actual-start and retried-failure delays. An enabled small setting can round to zero. |
| [MeridianFlip](MeridianFlip.lean) · `flips`, `loss`, `boundary` | Plan `flip_pause`, `run_flip`, §7.5. Exact decision and pause in rounded micro-hours, including the RA change and equality at the offset. The rate calculation and conversion to total loss are external. |

Grid times increase and the horizon is the last sample, including a partial final minute. A `cell` requires each skipped second to agree with its left endpoint. `refineGrid` inserts every second in each selected cell. `refine_correct` proves that this preserves ordering and meets the cell condition there for any point predicate. Each unequal pair now records a change at the second sample. `refined_spans_iff` proves exact inclusive span coverage. `run_iff` proves the equivalent pointwise condition for the run check given the ordered, clipped samples satisfying the cell condition.

For unrefined cells, `bounded_cell` proves that strict or inclusive comparisons are constant when their signed margin ranges exclude zero. It allows arbitrary Boolean combinations, including the Moon-up switch. A margin can be a difference of two moving quantities, as for the width-adjusted Moon separation. Inactive checks can be omitted. `window_constant` and `nightly_constant` handle absolute and nightly windows. A missing absolute bound can lie beyond the scan, and nightly endpoints are distinct UTC seconds of day. `angle_constant` handles ordinary and wrapped hour angles in micro-hours. The proofs take conservative bounds on the margins and circular displacement as inputs. Deriving these bounds from the C ephemeris, floating-point rounding and the correspondence of selected cells to those bounds remain outside Lean.

`final_opening` covers an opening through the horizon, even at its last second. `short_window` and `short_gap` apply `earliestStart` to a window and an hour-angle gap. `altitude_caps` checks that all three initial runs fail and COMPACT starts at +348, +351 and +351 s. `brief_openings` checks starts at +24 s for the two dusk traces and +18 s for the shared trace of three moonrise cases. These examples use measured point checks and selected cells through the first feasible execution. The C test `subminute_sky_constraints` checks the same placements and all integer seconds through the full horizon.

### Records and lifecycle

See [indigo_agent_planner_task.c](../indigo_agent_planner_task.c) and the planning source, DESIGN §§5.2–5.5 and 7.1.

| Module and theorem | C correspondence and claim |
| --- | --- |
| [ExecutionCounts](ExecutionCounts.lean) · `partition`, `consistent`, `retries` | `planner_task_counts`. Every record belongs to exactly one count bucket. Ordinary and urgent demand balances charged, required recorded and derived executions even for surplus records. |
| [ExecutionTransitions](ExecutionTransitions.lean) · `absorbing`, `started_before_success`, `deletion` | Task and executor helpers in §5.3. Success requires a running record. Only withdrawal and reopening delete data-free rows. Terminal results survive arbitrary event traces within this lifecycle. |
| [RetryBudget](RetryBudget.lean) · `automatic`, `settlement`, `bounded` | `planner_task_fail`, `planner_task_settle_pending`. Exact additional retries from a pending batch, with no pending rows left. Earlier usage survives a budget decrease and cancellations are preserved. |
| [WindowExpiry](WindowExpiry.lean) · `expiry_iff`, `closed_count`, `restored` | `planner_task_window_expired`, `planner_task_apply_expiry`, `reverse_expiry`. The strict deadline test excludes nightly windows and hooks. Expiry adds the outstanding count to expired records. Reopening restores the rows after the missed-window pass. |
| [RecordAssignment](RecordAssignment.lean) · `one_to_one` | Plan `commit`, `next_slot`, `assign`. Given the taken/free partition and unique record indices, each slot is assigned once and no recipient is reused. |
| [AbortRollback](AbortRollback.lean) · `rollback` | Plan `take_snapshots`, `restore_snapshots`, `planner_plan`. Either failure path restores arbitrary record payloads and reasons for a stable task array. Capacity is reset to row count. Other fields remain those of the working copy. |

`Phase` combines execution state and failure disposition. Events represent admitted calls. Inapplicable events stutter. Task deletion, hook history pruning, caller validation and metadata outside the modeled fields are excluded. Expiry uses exact common ticks for the deadline comparison, assumes no prior expired rows for restoration and requires history on recorded unplanned rows. Assignment takes record order from the planned and required-unplanned scans and assumes sufficient distinct fresh indices. Withdrawal after assignment is outside that theorem.

### Executor

See [indigo_agent_planner_exec.c](../indigo_agent_planner_exec.c) and the queue handlers in [indigo_agent_planner.c](../indigo_agent_planner.c).

| Module and theorem | C correspondence and claim |
| --- | --- |
| [UrgentDispatch](UrgentDispatch.lean) · `future`, `protected_start` | `planner_urgent_next`, `planner_exec_begin`, `planner_exec_fitting`, `decide`, §§9.2, 10. A record passed by the forecast guard ends at or before every forecast start, including when a shorter substitute is chosen. |
| [SafetyHold](SafetyHold.lean) · `enters`, `release`, `trace_delay`, `persists` | `safety_update`, `planner_hold_remaining`, §12. Blocked observations enter the hold. Observations alone cannot clear it. A monitored release needs safe conditions and the full delay after the last report or its transition to safe. |
| [HookOrdering](HookOrdering.lean) · `first`, `sorted`, `unique`, `shared_once` | `planner_trigger_next`, `planner_hook_select`, `begin_occurrence`, §11.2. Precedence among allowed triggers, priority/creation/UUID ordering, unique selected IDs and consumption of a co-served trigger. |
| [ExecutionOutcome](ExecutionOutcome.lean) · `interrupted`, `external_abort`, `once` | `planner_exec_outcome`, §9.4. Exact interruption and external-abort conditions. After a decisive event a later event leaves that record unchanged. |
| [RestartReconciliation](RestartReconciliation.lean) · `adopted_iff`, `resolved` | `planner_dispatch_runs`, `reconcile`, §9.11. Only a matching busy marker can create an orphan. After a scan, only active and orphan UUIDs can still be running. |

The executor models ordered snapshots and individual finite event traces. Dispatch begins after urgent selection and the eligibility prefilters. Duration is the rounded value appropriate to each C check. A returned candidate still needs the remaining dispatch gates. New arrivals, changed durations and overruns are outside the guarantee. Safety assumes an owned, non-aborting EXECUTE process past NONE, PREPARING and POSTPONED. Its light input is decoded, the delay is in exact seconds and the release calculation is one gate of `decide`. Hook sharing concerns consecutive pending occurrences with no cancellation between them. The outcome model starts at a non-BUSY event after startup confirmation. Reconciliation starts after observation or timeout with the current marker, per-record retry inputs and a flattened store order. It cannot establish that a stale marker identifies the live script. These local results do not prove queue scheduling, network delivery, persistence, agent ownership or end-to-end execution.
