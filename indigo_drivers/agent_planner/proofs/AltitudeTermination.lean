import Std

/-! count_evaluation, search_run and place_altitude (DESIGN §7.8).
A finite pass is an evaluation trace. Each accepted gain is attributed
to a successful evaluation of that move. An exchange costs two evaluations,
only one carrying the gain. Rejected starts have zero gain. The pass provider
can choose any trace, even based on the full search state. -/

namespace Planner.Budget

structure State where
  used : Nat := 0
  value : Int := 0
  exhausted : Bool := false
  aborted : Bool := false
  deriving Repr

structure Evaluation where
  gain : Int
  abortRequested : Bool
  deriving Repr

def stopped (s : State) := s.exhausted || s.aborted

def count (limit : Nat) (s : State) (e : Evaluation) : State :=
  if stopped s then s
  else if s.used ≥ limit then { s with exhausted := true }
  else
    let charged := { s with used := s.used + 1 }
    if charged.used % 1024 = 0 ∧ e.abortRequested then { charged with aborted := true }
    else if e.gain > 1 then { charged with value := s.value + e.gain }
    else charged

def pass (limit : Nat) (s : State) (es : List Evaluation) := es.foldl (count limit) s

theorem progress (limit : Nat) (s : State) (es : List Evaluation) :
    let t := pass limit s es
    s.used ≤ t.used ∧ t.used ≤ max limit s.used ∧ s.value ≤ t.value ∧
      (s.value < t.value → s.used < t.used ∧ s.value + 1 < t.value) := by
  induction es generalizing s with
  | nil => simp [pass]; omega
  | cons e es ih =>
    have step := ih (count limit s e)
    rw [show pass limit s (e :: es) = pass limit (count limit s e) es from rfl]
    dsimp only at step ⊢
    generalize h : pass limit (count limit s e) es = t at *
    simp only [count] at step
    repeat' split at step
    all_goals (try dsimp only at step) <;> omega

/-- No fuel bound is imposed. Each recursive call decreases the remaining
evaluation budget, even for an arbitrary sequence of improving passes. -/
def search (limit : Nat) (next : State → List Evaluation) (s : State) : State :=
  let t := pass limit s (next s)
  if !stopped t ∧ s.value < t.value then search limit next t else t
termination_by limit - s.used
decreasing_by
  have h := progress limit s (next s)
  unfold t at *
  omega

theorem bounded (limit : Nat) (next : State → List Evaluation) (s : State) (within : s.used ≤ limit) :
    (search limit next s).used ≤ limit ∧ s.value ≤ (search limit next s).value := by
  induction s using search.induct limit next with
  | case1 s t yes ih =>
    rw [search]
    dsimp only
    rw [ite_eq_left yes]
    have h := progress limit s (next s)
    have enough : t.used ≤ limit := by unfold t; omega
    exact ⟨(ih enough).1, Int.le_trans h.2.2.1 (ih enough).2⟩
  | case2 s t no =>
    rw [search]
    dsimp only
    rw [ite_eq_right no]
    have h := progress limit s (next s)
    exact ⟨by omega, h.2.2.1⟩

theorem shared (limit : Nat) (kept fallback : State → List Evaluation) (a b : Int) :
    let used := (search limit kept { value := a }).used
    used + (search (limit - used) fallback { value := b }).used ≤ limit := by
  have first := (bounded limit kept { value := a } (Nat.zero_le _)).1
  have second := (bounded (limit - (search limit kept { value := a }).used) fallback { value := b } (Nat.zero_le _)).1
  dsimp only
  omega

end Planner.Budget
