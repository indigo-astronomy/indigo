import ExecutionCounts

/-! planner_task_window_expired, planner_task_apply_expiry and reverse_expiry
(DESIGN §5.5). Ticks use a common scale with exact subtraction and comparison.
History means started != 0 or returns > 0. Id stands for UUID, none for a
freshly allocated record whose UUID is irrelevant to reversal. -/

namespace Planner.Expiry

def expired (hook nightly : Bool) (finish : Option Int) (duration now : Int) : Bool :=
  if hook || nightly then false else
  match finish with
  | none => false
  | some t => decide (t - duration < now)

theorem expiry_iff (hook nightly : Bool) (finish : Option Int) (duration now : Int) :
    expired hook nightly finish duration now = true ↔
      hook = false ∧ nightly = false ∧ ∃ t, finish = some t ∧ t < now + duration := by
  cases hook <;> cases nightly <;> cases finish <;> simp [expired] <;> omega

structure Row where
  id : Option Nat
  phase : Phase
  history : Bool
  deriving Repr

def missed (r : Row) : Row :=
  if r.phase = .planned then { r with phase := .unplanned, history := true } else r

def close (remaining : Nat) : List Row → List Row
  | [] => List.replicate remaining ⟨none, .failed .expired, false⟩
  | r :: rs =>
    if r.phase = .unplanned ∧ remaining > 0 then
      { r with phase := .failed .expired } :: close (remaining - 1) rs
    else r :: close remaining rs

def applyExpiry (n : Nat) (rs : List Row) :=
  let rows := rs.map missed
  close ((Counts.tally (rows.map Row.phase)).outstanding n) rows

def reopen (r : Row) : Option Row :=
  if r.phase ≠ .failed .expired then some r
  else if r.history then some { r with phase := .unplanned } else none

theorem closed_count (n : Nat) (rs : List Row) :
    ((close n rs).map Row.phase).count (.failed .expired) =
      (rs.map Row.phase).count (.failed .expired) + n := by
  induction rs generalizing n with
  | nil => simp [close, List.map_replicate]
  | cons r rs ih =>
    rw [close]
    split
    · rename_i h
      simp [h.1, ih]
      omega
    · simp [List.count_cons, ih] <;> omega

/-- Reopening preserves every existing record in order, at the state reached
after the missed-window pass. The hypotheses exclude previous expiries and
recorded UNPLANNED rows without history. Descriptions and timestamps are omitted. -/
theorem restored (n : Nat) (rs : List Row)
    (clean : ∀ r ∈ rs, r.phase ≠ .failed .expired ∧ (r.phase = .unplanned → r.history)) :
    (applyExpiry n rs).filterMap reopen = rs.map missed := by
  simp only [applyExpiry]
  generalize Counts.outstanding _ _ = k
  induction rs generalizing k with
  | nil =>
    induction k with
    | zero => rfl
    | succ k ih =>
      simp only [List.map_nil, close] at ih ⊢
      rw [List.replicate_succ, List.filterMap_cons]
      exact ih
  | cons r rs ih =>
    rw [List.forall_mem_cons] at clean
    have hist : (missed r).phase = .unplanned → (missed r).history := by
      unfold missed
      split
      · simp
      · exact clean.1.2
    have no : (missed r).phase ≠ .failed .expired := by
      unfold missed
      split
      · simp
      · exact clean.1.1
    rw [List.map_cons, close]
    split
    · rename_i h
      simp [reopen, ih clean.2, ← h.1, ← hist h.1]
    · simp [reopen, no, ih clean.2]

end Planner.Expiry
