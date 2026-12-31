import ExecutionCounts

/-! planner_task_fail and planner_task_settle_pending, DESIGN §5.5.
For a running non-hook record the old disposition is none. For pending
records the initial tally includes *all* older retried failures, including
those later in the array. Only a new retried result increases that tally. -/

namespace Planner.Retry

def failure (limit used : Nat) (canHost : Bool) : Phase :=
  if used < limit ∧ canHost then .failed .retried else .failed .final

def used (xs : List Phase) := xs.count (.failed .retried)
def pending (xs : List Phase) := xs.count (.failed .pending)

def settle (limit : Nat) (canHost : Bool) (n : Nat) : List Phase → List Phase
  | [] => []
  | p :: ps =>
    if p = .failed .pending then
      let f := failure limit n canHost
      f :: settle limit canHost (if f = .failed .retried then n + 1 else n) ps
    else p :: settle limit canHost n ps

theorem automatic (limit : Nat) (canHost : Bool) (xs : List Phase) :
    used (failure limit (used xs) canHost :: xs) =
      used xs + (if canHost then min 1 (limit - used xs) else 0) := by
  unfold used
  cases canHost <;> by_cases h : xs.count (.failed .retried) < limit <;> simp [failure, h] <;> omega

theorem settlement (limit n : Nat) (canHost : Bool) (xs : List Phase) :
    let ys := settle limit canHost n xs
    pending ys = 0 ∧ ys.length = xs.length ∧
    ys.count (.failed .cancelled) = xs.count (.failed .cancelled) ∧
    used ys = used xs + (if canHost then min (pending xs) (limit - n) else 0) := by
  unfold used pending
  induction xs generalizing n with
  | nil => simp [settle]
  | cons p ps ih =>
    by_cases h : p = .failed .pending
    · subst p
      cases canHost <;> by_cases b : n < limit <;>
        simp [settle, failure, b, (ih n), (ih (n + 1))] <;> omega
    · simp [settle, h, List.count_cons, ih n] <;> omega

/-- Decreasing the budget below earlier usage never erases historical failures. -/
theorem bounded (limit : Nat) (canHost : Bool) (xs : List Phase) :
    used (settle limit canHost (used xs) xs) ≤ max limit (used xs) := by
  have h := (settlement limit (used xs) canHost xs).2.2.2
  cases canHost <;> simp only [Bool.false_eq_true, ↓reduceIte] at h <;> omega

end Planner.Retry
