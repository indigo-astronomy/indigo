import Std

/-! guide_ao, ao_offload_part and AO_GUIDING.md. One AO axis, travel in
percent for trigger/release, actual and average positions in AO units. -/
namespace Guider.AOOffload

def smooth (a x : Rat) (restart : Bool) := if restart then x else a+(x-a)/5
def state (used threshold : Rat) (previous : Bool) :=
  if used ≥ threshold then true else if used ≤ threshold/2 then false else previous

def part (a x : Rat) :=
  if a*x ≤ 0 then 0 else if x < 0 then -min a.abs x.abs else min a.abs x.abs

theorem average (a x : Rat) (b : Bool) :
    min a x ≤ smooth a x b ∧ smooth a x b ≤ max a x := by unfold smooth; grind

theorem hysteresis (u t : Rat) (h : 0 < t) (b : Bool) :
    state t t b = true ∧ state (t/2) t b = false ∧
    (t/2 < u → u < t → state u t b = b) := by unfold state; grind

theorem centre (a x : Rat) : min 0 x ≤ x-part a x ∧ x-part a x ≤ max 0 x := by
  unfold part Rat.abs
  grind

theorem opposite (a x : Rat) (h : a*x ≤ 0) : part a x = 0 := by simp [part,h]

-- In image coordinates, projecting the ordinary axis parts is supplied
-- by the calibrated ao_image_offset basis.
def request (dither bump : Bool) (used actual error ordinary : Rat) : Option Rat :=
  if dither then some (-error) else if 90 ≤ used then some (actual-error)
  else if bump then some ordinary else none

theorem urgent (b : Bool) (u x e o : Rat) (h : 90 ≤ u) :
    request false b u x e o = some (x-e) ∧ request true b u x e o = some (-e) := by
  simp [request,h]

def dispatch (move active known : Bool) (now deadline : Rat) (frames next : Nat) :=
  decide (move ∧ ¬active ∧ deadline ≤ now ∧ next ≤ frames ∧ known)

theorem ready (m a k : Bool) (t d : Rat) (n i : Nat) :
    dispatch m a k t d n i ↔ m ∧ a = false ∧ d ≤ t ∧ i ≤ n ∧ k := by
  simp [dispatch]

def sent (d b : Bool) (u x e o : Rat) (active known : Bool)
    (now deadline : Rat) (n i : Nat) (ra dec : Rat) :=
  dispatch (request d b u x e o).isSome active known now deadline n i &&
    decide (ra ≠ 0 ∨ dec ≠ 0)

-- ra and dec are the final pulses after mode filtering, rounding and backlash.
theorem sends (d b : Bool) (u x e o : Rat) (a k : Bool)
    (t l : Rat) (n i : Nat) (ra dec : Rat) :
    sent d b u x e o a k t l n i ra dec ↔
      (d ∨ 90 ≤ u ∨ b) ∧ a = false ∧ l ≤ t ∧ i ≤ n ∧ k ∧ (ra ≠ 0 ∨ dec ≠ 0) := by
  simp only [sent,Bool.and_eq_true,decide_eq_true_eq,ready]
  unfold request
  split <;> (try split) <;> (try split) <;> simp <;> grind

end Guider.AOOffload
