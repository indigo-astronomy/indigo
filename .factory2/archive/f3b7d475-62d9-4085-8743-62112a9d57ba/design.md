# Design: one status for a pending task in the scheduler task list

Ticket f3b7d475-62d9-4085-8743-62112a9d57ba. The design is recorded as implemented on the ticket branch (tree 4ae73e20a4f0) and presented to the owner, who agreed to it.

## 1. A derived status in the STATE column

Before, the STATE column of `AGENT_SCHEDULER_TASKS` showed the internal state (`task_state_names[task->state]`); a pending task was QUEUED or WAITING, which says only whether its constraints hold now.

Now `scheduler_task_status()` (indigo_agent_scheduler_select.c) gives a task in QUEUED or WAITING the first of these that applies:

| Status | When |
|---|---|
| `DISABLED` | `@enabled no` |
| `ERROR` | script error |
| `UNREACHABLE` | the target can never get within the altitude limits (never for a hook) |
| `HOOK` | a hook task |
| `PLANNED` | the task has a NEXT run in the plan |
| `UNPLANNED` | it could run, but the plan has no run for it |
| `QUEUED` | no plan has taken it yet |

The other states (RUNNING, RETRY, REPEAT, DONE, FAILED, EXPIRED, ABORTED) are published as before. FLAGS, NEXT and REASON keep their rules; a PLANNED task whose constraints fail now keeps its waiting reason. PLANNED is a plain word: the planned start stays only in the NEXT column (owner decision).

QUEUED and WAITING remain the internal states of the state machine and drive START, EXPIRE and EDIT as before. Saved status stores WAITING as QUEUED, as before; the derived status is never saved.

## 2. Waiting reasons refreshed at every plan check

Before, QUEUED/WAITING and `waiting_reason` changed only at an idle decision, so they were stale during a run and while the scheduler was stopped.

Now `scheduler_refresh_waiting()` applies the selection's checks to every selectable task that is not waiting for its estimate, without selecting. It is called in `update_plan()` (publish.c) at every new plan, and in `scheduler_pass()` (exec.c) when a valid VISIBILITY plan is kept, every `IDLE_CHECK_INTERVAL`. The selection and the refresh share `selectable()` and `select_state()`. The refresh can only change QUEUED<->WAITING and `waiting_reason`, transitions the state machine already allowed; it never selects or starts a task.

## 3. Documentation

INDIGO_SCHEDULER_GUIDE.md: the state table with the precedence, the examples, the snapshot note (reasons refresh at every plan check, also during a run or while stopped); reset and edit no longer name the internal WAITING. PROPERTIES.md, SCHEDULER.md (with the SELECT rows of the transition table), SCHEDULER_DATA_MODEL.md and SCHEDULER_COMPARISON.md describe the derived status and the refresh.

## Consequences

- QUEUED is rare in practice: the plan is rebuilt in the same pass as an add, an edit or a reset.
- A hook with a script error shows ERROR, by the precedence; its FLAGS keep `script error,hook`.

## Open questions

None. Ain Imager's SchedulerWidget (colours and sorting of the new statuses) is changed separately in the indigo_imager repository after this ticket.
