import Std

/-!
# Tangent-plane geometry (doc/PLATESOLVER.md)

`indigo_radec_to_tangent` and `indigo_tangent_to_radec` in indigo_solver_utils.c.
Represent sky positions by positive rays (x,y,z) in the frame of RA0,
i.e. (cos dec cos dra, cos dec sin dra, sin dec) up to positive scale.
The inverse returns the exact three arguments from which C reads longitude
atan2(y,x) and latitude atan2(z,hypot(x,y)). Their usual interpretation as
a ray is the analytic interface. At the pole only latitude is determined.
-/

namespace Platesolver.TAN

structure Ray where
  x : Rat
  y : Rat
  z : Rat

variable (s c : Rat) -- sin and cos of the reference declination

def depth (v : Ray) := s * v.z + c * v.x
def north (v : Ray) := c * v.z - s * v.x

def project (v : Ray) : Option (Rat × Rat) :=
  if depth s c v ≤ 0 then none else some (v.y / depth s c v, north s c v / depth s c v)

def inverse (xi eta : Rat) : Ray := ⟨c - eta * s, xi, s + eta * c⟩

theorem rejected (v : Ray) : project s c v = none ↔ depth s c v ≤ 0 := by
  simp [project]

theorem from_plane (unit : s*s + c*c = 1) (xi eta : Rat) :
    project s c (inverse s c xi eta) = some (xi, eta) := by
  have hd : depth s c (inverse s c xi eta) = 1 := by simp [depth, inverse]; grind
  have hn : north s c (inverse s c xi eta) = eta := by simp [north, inverse]; grind
  rw [project, hd, hn]
  simp [inverse]; grind

theorem from_sky (unit : s*s + c*c = 1) (v : Ray) (front : 0 < depth s c v) :
    ∃ xi eta, project s c v = some (xi, eta) ∧
      let w := inverse s c xi eta
      w.x * depth s c v = v.x ∧ w.y * depth s c v = v.y ∧ w.z * depth s c v = v.z := by
  have nz : depth s c v ≠ 0 := by grind
  refine ⟨_, _, ite_eq_right (by grind : ¬ depth s c v ≤ 0), ?_⟩
  have h : north s c v / depth s c v * depth s c v = north s c v := by grind
  simp only [inverse]
  unfold north depth at *
  grind

-- Positive offsets are along east (0,1,0) and north (-s,0,c).
theorem axes (xi eta : Rat) :
    inverse s c xi 0 = ⟨c, xi, s⟩ ∧ inverse s c 0 eta = ⟨c - eta*s, 0, s + eta*c⟩ := by
  simp [inverse]; grind

theorem pole (xi eta : Rat) :
    ((inverse s c xi eta).x = 0 ∧ (inverse s c xi eta).y = 0) ↔
      xi = 0 ∧ c = eta*s := by simp [inverse]; grind

-- Degrees. A normalized RA0 plus a principal atan2 needs at most one turn.
def wrap (a : Rat) := if a < 0 then a + 360 else if 360 ≤ a then a - 360 else a

theorem normalized (ra delta : Rat) (h : 0 ≤ ra ∧ ra < 360)
    (d : -180 ≤ delta ∧ delta ≤ 180) :
    let a := ra + delta
    0 ≤ wrap a ∧ wrap a < 360 ∧ (wrap a = a ∨ wrap a = a + 360 ∨ wrap a = a - 360) := by
  unfold wrap
  grind

end Platesolver.TAN
