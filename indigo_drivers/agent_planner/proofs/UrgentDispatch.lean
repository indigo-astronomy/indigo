import UrgentForecast

/-! planner_urgent_next, planner_exec_begin, planner_exec_fitting and
decide step 10 (DESIGN §§9.2, 10). Snapshot after the possibility and
running checks. A start at now is handled by step 7, not by this guard. -/

namespace Planner.Dispatch

structure Urgent where
  earliest : Int
  duration : Int
  priority : Int
  spans : List Interval

def firstAfter (now : Int) (u : Urgent) : List Interval → Option Int
  | [] => none
  | s :: ss =>
    let x := max u.earliest s.start
    if x ≤ now ∨ x + u.duration > s.stop then firstAfter now u ss else some x

def forecast (now : Int) (us : List Urgent) : List Forecast.Key :=
  us.filterMap fun u => (firstAfter now u u.spans).map fun x => ⟨x, u.priority, 0⟩

def next (deadline : Int) (starts : List Forecast.Key) :=
  Forecast.choose id (starts.filter (fun k => decide (k.time < deadline)))

theorem future (now : Int) (us : List Urgent) (k : Forecast.Key) (h : k ∈ forecast now us) :
    now < k.time := by
  obtain ⟨u, _, found⟩ := List.mem_filterMap.mp h
  generalize u.spans = ss at found
  induction ss with
  | nil => simp [firstAfter] at found
  | cons s ss ih =>
    rw [firstAfter] at found
    dsimp only at found
    split at found
    · exact ih found
    · simp at found
      subst k
      dsimp
      omega

structure Record where
  start : Int
  latest : Int
  duration : Int
  planned : Bool
  runnable : Bool
  deriving Repr

def beginTime (r : Record) (now lead : Int) := min (max r.start (now + lead)) r.latest

def endTime (r : Record) (now lead : Int) := beginTime r now lead + r.duration

def fits (now lead deadline : Int) (r : Record) : Bool :=
  r.planned && decide (r.start ≤ now + lead ∧ now ≤ r.latest ∧ endTime r now lead ≤ deadline) && r.runnable

def fitting (now lead deadline : Int) (rs : List Record) :=
  Forecast.choose (fun r => ⟨r.start, 0, 0⟩) (rs.filter (fits now lead deadline))

/-- None requests a replan or a wait (including a RESUME-only step).
A returned record is a candidate for dispatch after the remaining gates. -/
def guard (now lead : Int) (replan : Bool) (starts : List Forecast.Key) (r : Record)
    (rs : List Record) : Option Record :=
  match next (endTime r now lead) starts with
  | none => some r
  | some k => if replan then none else fitting now lead k.time rs

theorem protected_start (now lead : Int) (replan : Bool) (starts : List Forecast.Key)
    (r : Record) (rs : List Record) (chosen : Record) (pass : guard now lead replan starts r rs = some chosen) :
    ∀ k ∈ starts, endTime chosen now lead ≤ k.time := by
  let soon := starts.filter fun k => decide (k.time < endTime r now lead)
  have spec := Forecast.winner id soon
  unfold guard next at pass
  cases h : Forecast.choose id soon with
  | none =>
    rw [h] at spec
    rw [show Forecast.choose id _ = none from h] at pass
    simp at pass
    subst chosen
    intro k hk
    apply Int.le_of_not_gt
    intro lt
    have mem : k ∈ soon := List.mem_filter.mpr ⟨hk, by simp; omega⟩
    rw [show soon = [] from spec] at mem
    contradiction
  | some best =>
    rw [h] at spec
    rw [show Forecast.choose id _ = some best from h] at pass
    cases replan with
    | true => simp at pass
    | false =>
      change fitting now lead best.time rs = some chosen at pass
      have other := Forecast.winner (fun i : Record => ⟨i.start, 0, 0⟩) (rs.filter (fits now lead best.time))
      unfold fitting at pass
      rw [pass] at other
      have ok := (List.mem_filter.mp other.1).2
      simp [fits] at ok
      have limit := of_decide_eq_true (List.mem_filter.mp spec.1).2
      intro k hk
      by_cases early : k.time < endTime r now lead
      · have order := spec.2 k (List.mem_filter.mpr ⟨hk, decide_eq_true early⟩)
        simp [Forecast.precedes] at order
        grind
      · omega

end Planner.Dispatch
