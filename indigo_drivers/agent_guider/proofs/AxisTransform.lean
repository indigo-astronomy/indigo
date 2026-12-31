import Std

/-! guide, guide_ao, after_meridian_flip, get_rotation_angle and get_dec_speed.
INDIGO_GUIDER_DETECTION_MODES.md. c,s are cosine and sine of the *negative*
camera angle. Image y points down. The transform is a reflection. -/
namespace Guider.AxisTransform

def axes (c s x y : Rat) := (x*c+y*s, x*s-y*c)

theorem orthogonal (c s : Rat) : c*s + s*(-c) = 0 := by grind

theorem inverse (c s x y : Rat) (u : c*c+s*s = 1) :
    axes c s (axes c s x y).1 (axes c s x y).2 = (x,y) := by
  simp only [axes, Prod.mk.injEq]
  grind

theorem norm (c s x y : Rat) (u : c*c+s*s = 1) :
    (axes c s x y).1^2 + (axes c s x y).2^2 = x^2+y^2 := by
  simp only [axes]
  grind

def flip (cal now : Int) := decide (cal ≠ 0 ∧ now ≠ 0 ∧ cal ≠ now)
def speed (cal now : Int) (reverse : Bool) (v : Rat) :=
  if flip cal now && reverse then -v else v

theorem unknown (k : Int) : flip 0 k = false ∧ flip k 0 = false ∧ flip k k = false := by
  simp [flip]

theorem opposite (k : Int) (known : k ≠ 0) (v : Rat) :
    flip k (-k) ∧ speed k (-k) true v = -v ∧ speed k (-k) false v = v := by
  simp [speed, flip, known]; omega

-- Adding 180 degrees negates c and s, including when normalized modulo a turn.
theorem flipped (c s x y : Rat) :
    axes (-c) (-s) x y = (-(axes c s x y).1, -(axes c s x y).2) := by
  simp only [axes, Prod.mk.injEq]
  grind

-- At zero angle positive image X is positive RA and image Y points
-- opposite to Dec. At +90 degrees, c=0 and s=-1.
theorem cardinal (x y : Rat) :
    axes 1 0 x y = (x,-y) ∧ axes 0 (-1) x y = (-y,-x) := by
  simp only [axes,Prod.mk.injEq]
  grind

theorem reversed_rate (k : Int) (known : k ≠ 0) (v d : Rat) (_valid : v ≠ 0) :
    (-d)/speed k (-k) true v = d/v ∧ (-d)/speed k (-k) false v = -(d/v) := by
  rw [(opposite k known v).2.1,(opposite k known v).2.2]
  grind

end Guider.AxisTransform
