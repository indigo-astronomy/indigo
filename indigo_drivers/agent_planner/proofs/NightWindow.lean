import Std

/-! Nightly UTC windows in planner_sky_in_nightly_window (DESIGN §7.4).
Endpoints below are nightly_start and nightly_end multiplied by 60.
The parser requires distinct endpoints. Both are included. -/

namespace Planner.Night

def second (t : Int) : Int := (t.tmod 86400 + 86400).tmod 86400

def inside (a b t : Int) : Bool :=
  if a < b then decide (a ≤ second t ∧ second t ≤ b)
  else decide (a ≤ second t ∨ second t ≤ b)

theorem normalized (t : Int) : second t = t % 86400 := by
  unfold second
  rw [Int.tmod_eq_emod (a := t), Int.tmod_eq_emod_of_nonneg]
  · split <;> omega
  · split <;> omega

theorem periodic (a b t days : Int) : inside a b (t + days * 86400) = inside a b t := by
  simp [inside, normalized, Int.add_mul_emod_self_right]

/-- One cyclic distance test covers a same-day interval and a wrap through midnight. -/
theorem cyclic (a b t : Int) (ha : 0 ≤ a ∧ a < 86400) (hb : 0 ≤ b ∧ b < 86400)
    (distinct : a ≠ b) : inside a b t = true ↔ (t - a) % 86400 ≤ (b - a) % 86400 := by
  unfold inside
  rw [normalized]
  split <;> rw [decide_eq_true_eq] <;> omega

theorem endpoints (a b : Int) (ha : 0 ≤ a ∧ a < 86400) (hb : 0 ≤ b ∧ b < 86400)
    (distinct : a ≠ b) : inside a b a = true ∧ inside a b b = true := by
  rw [cyclic a b a ha hb distinct, cyclic a b b ha hb distinct]
  omega

end Planner.Night
