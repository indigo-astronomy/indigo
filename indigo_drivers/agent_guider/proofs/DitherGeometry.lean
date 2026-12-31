import Std

/-! random_dither_values, spiral_dither_values and the RA-only offsets branch.
INDIGO_GUIDER_DITHERING.md. a is the integer setting (the helper gets 2a).
C signed remainder of ±k is modeled by applying sign after k mod a. -/
namespace Guider.DitherGeometry

def corner (i : Nat) : Int × Int :=
  match i%4 with
  | 0 => (-1,1)
  | 1 => (1,1)
  | 2 => (1,-1)
  | _ => (-1,-1)

def radius (a i : Nat) := if a = 0 then 0 else (i/4)%a + 1

theorem order (k : Nat) :
    corner (4*k) = (-1,1) ∧ corner (4*k+1) = (1,1) ∧
    corner (4*k+2) = (1,-1) ∧ corner (4*k+3) = (-1,-1) := by
  unfold corner
  simp

theorem period (a i : Nat) : corner (i+4*a) = corner i ∧ radius a (i+4*a) = radius a i := by
  have c : (i+4*a)%4 = i%4 := by omega
  have d : (i+4*a)/4 = i/4+a := by omega
  simp [corner, radius, c, d]

theorem radial (a i : Nat) (h : 0 < a) : 1 ≤ radius a i ∧ radius a i ≤ a := by
  have := Nat.mod_lt (i/4) h
  simp only [radius, ite_eq_right (show a ≠ 0 by omega)]
  omega

theorem random (a u : Rat) (ha : 0 ≤ a) (hu : 0 ≤ u ∧ u < 1) :
    -a ≤ 2*a*(u-1/2) ∧ 2*a*(u-1/2) ≤ a := by
  have := Rat.mul_nonneg ha hu.1
  have := Rat.mul_le_mul_of_nonneg_left (show u ≤ 1 by grind) ha
  grind

def spiral (a i : Nat) (u : Rat) :=
  if a = 0 then 0 else (radius a i : Rat) - 10*u/11

theorem zero (i : Nat) (u : Rat) : spiral 0 i u = 0 := by simp [spiral]

-- Sign is supplied by corner. Use u=0 for the deterministic variant.
theorem jitter (a i : Nat) (ha : 0 < a) (u : Rat) (hu : 0 ≤ u ∧ u < 1) :
    0 < spiral a i u ∧ spiral a i u ≤ a := by
  have := Rat.natCast_pos.mpr (show 0 < radius a i from (radial a i ha).1)
  have low : (1:Rat) ≤ radius a i := Rat.natCast_le_natCast.mpr (radial a i ha).1
  have high : (radius a i : Rat) ≤ a := Rat.natCast_le_natCast.mpr (radial a i ha).2
  unfold spiral
  grind

theorem projected (c s x y signed : Rat) (unit : c*c+s*s=1)
    (amount : signed*signed=x*x+y*y) :
    signed*c*c + signed*s*s = signed ∧ signed*c*s - signed*s*c = 0 ∧
    (signed*c)^2 + (signed*s)^2 = x*x + y*y := by grind

-- copysign uses the sign bits, including the sign of a floating zero.
def signed (negativeX negativeY : Bool) (length : Rat) :=
  if negativeX == negativeY then length else -length

theorem projection_sign (a b : Bool) (r : Rat) :
    signed a b r * signed a b r = r*r ∧ signed a a r = r ∧ signed a (!a) r = -r := by
  cases a <;> cases b <;> simp [signed] <;> grind

theorem jitter_coord (a i : Nat) (u : Rat) (draw : 0 ≤ u ∧ u < 1) (sgn : Int)
    (unit : sgn = -1 ∨ sgn = 1) :
    ((sgn : Rat)*spiral a i u).abs ≤ a := by
  by_cases z : a = 0
  · subst a; simp [zero,Rat.abs]
  have := jitter a i (by omega) u draw
  rcases unit with neg|pos <;> subst sgn <;> unfold Rat.abs <;> grind

end Guider.DitherGeometry
