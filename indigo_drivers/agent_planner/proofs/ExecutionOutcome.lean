import RetryBudget

/-! planner_exec_outcome (DESIGN §9.4). Inputs describe one non-BUSY event.
Message means a nonempty failure string. ABORT and ABORT_TASK normally
change the record before the callback, so the first guard wins. -/

namespace Planner.Outcome

inductive Cause where
  | none | user | urgent | unsafeHold | cancel
  deriving DecidableEq, Repr

inductive Result where
  | succeeded | failed | external | interrupted | kept
  deriving DecidableEq, Repr

structure Event where
  ok : Bool
  message : Bool
  cause : Cause
  observed : Bool

def classify (p : Phase) (hook : Bool) (e : Event) : Result :=
  if p ≠ .running then .kept
  else if e.ok then .succeeded
  else if e.message then .failed
  else if e.cause = .user then .kept
  else if (e.cause = .urgent ∧ !hook) ∨ e.cause = .unsafeHold then .interrupted
  else if e.observed then .external else .failed

def applyEvent (p : Phase) (hook : Bool) (limit used : Nat) (host : Bool) (e : Event) : Phase :=
  match classify p hook e with
  | .kept => p
  | .succeeded => .succeeded
  | .interrupted => .unplanned
  | .failed | .external => if hook then .failed .none else Retry.failure limit used host

theorem interrupted (p : Phase) (hook : Bool) (e : Event) :
    classify p hook e = .interrupted ↔
      p = .running ∧ !e.ok ∧ !e.message ∧
        (e.cause = .unsafeHold ∨ (e.cause = .urgent ∧ hook = false)) := by
  simp [classify]
  grind

theorem external_abort (hook : Bool) (e : Event) :
    classify .running hook e = .external ↔ !e.ok ∧ !e.message ∧ e.observed ∧
      e.cause ≠ .user ∧ e.cause ≠ .unsafeHold ∧ (e.cause = .urgent → hook = true) := by
  simp [classify]
  grind

theorem unchanged (p : Phase) (hook : Bool) (limit used : Nat) (host : Bool) (e : Event)
    (ended : p ≠ .running) : applyEvent p hook limit used host e = p := by
  simp [applyEvent, classify, ended]

theorem once (p : Phase) (hook : Bool) (limit used : Nat) (host : Bool) (e next : Event)
    (decided : classify p hook e ≠ .kept) :
    let q := applyEvent p hook limit used host e
    classify q hook next = .kept ∧ applyEvent q hook limit used host next = q := by
  have terminal : applyEvent p hook limit used host e ≠ .running := by
    unfold applyEvent
    split <;> simp [Retry.failure] <;> grind
  exact ⟨by simp [classify, terminal], unchanged _ _ _ _ _ _ terminal⟩

end Planner.Outcome
