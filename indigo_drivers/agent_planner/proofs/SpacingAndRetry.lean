import ExecutionCounts

/-! planner_plan_earliest, DESIGN §§5.5, 7.4. Each Option encodes the
positive-minutes guard separately from conversion to rounded seconds:
a tiny positive setting may produce some 0. -/

namespace Planner.Delay

structure History where
  phase : Phase
  start : Int
  started : Int
  timestamp : Int

def History.actual (r : History) := if r.start ≠ 0 then r.start else r.started

def History.spaced (r : History) : Bool :=
  match r.phase with
  | .running | .succeeded | .failed _ => true
  | _ => false

def advance (spacing retry : Option Int) (t : Int) (r : History) : Int :=
  let t' := match spacing with
    | some s => if r.spaced ∧ r.actual > 0 then max t (r.actual + s) else t
    | none => t
  match retry with
  | some d => if r.phase = .failed .retried ∧ r.timestamp > 0 then max t' (r.timestamp + d) else t'
  | none => t'

def earliest (spacing retry : Option Int) (t : Int) (xs : List History) :=
  xs.foldl (advance spacing retry) t

def respects (spacing retry : Option Int) (x : Int) (r : History) : Prop :=
  (∀ s, spacing = some s → r.spaced → 0 < r.actual → r.actual + s ≤ x) ∧
  (∀ d, retry = some d → r.phase = .failed .retried → 0 < r.timestamp → r.timestamp + d ≤ x)

/-- Every returned bound is necessary and together the bounds suffice, in any record order. -/
theorem least (spacing retry : Option Int) (t x : Int) (xs : List History) :
    earliest spacing retry t xs ≤ x ↔ t ≤ x ∧ ∀ r ∈ xs, respects spacing retry x r := by
  induction xs generalizing t with
  | nil => simp [earliest]
  | cons r xs ih =>
    have step : advance spacing retry t r ≤ x ↔ t ≤ x ∧ respects spacing retry x r := by
      cases spacing <;> cases retry <;> simp [advance, respects] <;> grind
    change earliest spacing retry (advance spacing retry t r) xs ≤ x ↔ _
    rw [ih, step, List.forall_mem_cons, and_assoc]

end Planner.Delay
