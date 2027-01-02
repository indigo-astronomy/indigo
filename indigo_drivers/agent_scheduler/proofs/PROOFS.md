# Scheduler Agent proofs

Run the complete suite from the repository root with Python 3.9+ and an installed Lean 4.37.1 toolchain.

```sh
python3 indigo_drivers/agent_scheduler/proofs/verify.py
```

The command uses `lean` on PATH. Set `LEAN` to an absolute path to select another installation. The script builds into a temporary directory and removes it on exit. It checks that every `.lean` file here is in its list, compiles with warnings as errors, checks one named theorem in each module and allows only the axioms `propext`, `Classical.choice` and `Quot.sound`, so an unfinished proof (`sorry`) fails. A successful run ends with `Verified 3 modules and their axiom dependencies.`

## Reading the results

The Lean files are hand translations of C functions. Lean checks the translation, not the C code: after a change of one of the functions below, change its translation too and run the suite again. Times are integer seconds and arithmetic does not overflow. The values of the sky conditions on the grid points are inputs, so the proofs say nothing about the accuracy of the ephemeris or about rounding. The grid step (300 s) and its length (576 steps) are written into the models.

| Module and theorem | C functions and claim |
| --- | --- |
| [NightlyWindow](NightlyWindow.lean) · `correct` | `nightly_occurrence`. It finds exactly the nightly window that contains the given time, also across midnight. |
| [SampledConditions](SampledConditions.lean) · `safe`, `violation_short`, `margin_enough`, `short_loss_unseen`, `short_opening_missed` | `indigo_scheduler_points_check`. What a check on points five minutes apart guarantees between them, and what it does not. |
| [EarliestStart](EarliestStart.lean) · `check_iff`, `accepted_safe`, `search_least`, `nightly_least`, `no_surprise`, `reported_found` | `indigo_scheduler_points_build`, `_points_check`, `_points_next`, `next_candidate`, `indigo_scheduler_run_interrupted`. The search returns the first start that the check accepts, and a run from it is good at every second under the assumption of `safe`. |

## A start in the last incomplete step

The Planner missed a window that opened after the last sample before the end of its search. In the Scheduler the end of the search is an ordinary limit: `search_least` holds for every limit, also one between two points. When the search finds nothing, no start up to the limit passes the check. `reported_found` is the case reported for the Planner: a run of 10 s, a window opening at second 30 and a search ending at second 45 give the start 30.

The search tries the grid points and the opening of the time window. `absolute_opens`, `unopened_opens` and `nightly_opens` prove for each kind of window that these candidates are enough: an absolute window with or without a start or an end, no window, and a nightly window, which may open on any minute. A nightly window with only an end, `.. 06:00`, opens at midnight, which is a grid point. `nightly_least` is the result for nightly windows. The night plan and the forecast of urgent tasks use the same search.

`no_surprise` combines this with the rule that keeps urgent starts free: an ordinary run that ends by the forecast start of an urgent task cannot meet a time at which the urgent task passes the check, because the forecast and the selection use the same check. It assumes that the inputs do not change in the meantime and that the run does not take longer than its duration.

The model covers tasks with sky conditions, whose search ends with the grid. The limit of the measured seeing, the repeat and retry delays, the latest start and the whole-series check of a cadence and the end of a semester in `indigo_scheduler_next_start()` are not modelled; the cadence checks `indigo_scheduler_cadence_start()` and `indigo_scheduler_series_fits()` call `indigo_scheduler_points_next()` unchanged.

## Changes between two points

The sky conditions are known only every five minutes. The check reads every point from the one at or before the start of the run to the one at or after its end.

- `safe`: when the conditions change at most once between two neighbouring points, an accepted run is good at every second. This includes a condition that is lost just before the end of the run.
- `violation_short`: without any assumption, a bad stretch inside an accepted run lies between two neighbouring points and lasts at most 299 s.
- `margin_enough`: a run is accepted whenever the conditions hold from 299 s before its start to 299 s after its end.
- `short_loss_unseen` and `short_opening_missed` show that the assumption of `safe` is needed: a loss of 40 s between two good points is not seen, and a run of 10 s that fits into 40 good seconds between two bad points is refused.

This is a limit of the method, not of the time windows, which are checked to the second. It takes a limit that is crossed twice within five minutes, for example `@ha 0.015 .. -0.015`, which excludes 108 s at the meridian, or a target that culminates just above `MAX_ALTITUDE`. The plan and the executor use the same check, so the executor does not reject a planned run for this reason.
