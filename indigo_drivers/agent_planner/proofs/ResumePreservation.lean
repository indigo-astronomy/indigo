import AltitudePreservation

/-! places_all and place_executions, DESIGN §§7.1, 11.2. Candidate identity
is the task pointer. Each list contains one candidate per task but the two
orders may differ. The pass may change starts, scores and record assignments. -/

namespace Planner.Resume

abbrev Plan := List (Nat × Nat)

def placesAll (second first : Plan) : Bool :=
  first.all fun a => second.all fun b => !(b.1 == a.1 && b.2 < a.2)

def finalPlan (first : Plan) (matters : Bool) (second : Option Plan) : Option Plan :=
  if !matters then some first else do
    let trial ← second
    return if placesAll trial first then trial else first

theorem no_loss (first : Plan) (matters : Bool) (second : Option Plan) (out : Plan)
    (same : ∀ trial, second = some trial → ∀ a ∈ first, ∃ b ∈ trial, b.1 = a.1)
    (completed : finalPlan first matters second = some out) :
    ∀ a ∈ first, ∃ b ∈ out, b.1 = a.1 ∧ a.2 ≤ b.2 := by
  have original : ∀ a ∈ first, ∃ b ∈ first, b.1 = a.1 ∧ a.2 ≤ b.2 :=
    fun a ha => ⟨a, ha, rfl, Nat.le_refl _⟩
  cases matters with
  | false => simp [finalPlan] at completed; exact completed ▸ original
  | true =>
    cases second with
    | none => simp [finalPlan] at completed
    | some trial =>
      by_cases accept : placesAll trial first = true
      · simp [finalPlan, accept] at completed
        subst out
        intro a ha
        obtain ⟨b, hb, eq⟩ := same trial rfl a ha
        have h := List.all_eq_true.mp (List.all_eq_true.mp accept a ha) b hb
        exact ⟨b, hb, eq, by simp [eq] at h; omega⟩
      · simp [finalPlan, accept] at completed
        exact completed ▸ original

/-- Missing candidates would escape the nested C loops. The pass resets the
existing candidate array, which is why the same-domain hypothesis matters. -/
example : placesAll [] [(7, 1)] = true := by decide

end Planner.Resume
