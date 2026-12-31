import Std

/-!
# Robust affine fit and centre, orientation and units (doc/PLATESOLVER.md)

`fit_2d_line`, `fit_affine` and `indigo_solver_compute_center` in indigo_solver.c.
One right-hand side at a time (xi, then eta). Normal matrix entries are
n, sum x, sum y, sum xx, sum xy, sum yy, with pixel offsets from the centre.
We assume exact sums. C also requires at least three samples and rejects
|det| < 1e-14. See TangentProjection.lean for the inverse at the intercept.
-/

namespace Platesolver.Fit

structure Normal where
  n : Rat
  x : Rat
  y : Rat
  xx : Rat
  xy : Rat
  yy : Rat

structure Triple where
  a : Rat
  b : Rat
  c : Rat
  deriving DecidableEq

variable (m : Normal)

def applyNormal (p : Triple) : Triple :=
  ⟨m.n*p.a + m.x*p.b + m.y*p.c, m.x*p.a + m.xx*p.b + m.xy*p.c,
   m.y*p.a + m.xy*p.b + m.yy*p.c⟩

def det := m.n*(m.xx*m.yy - m.xy*m.xy) - m.x*(m.x*m.yy - m.xy*m.y) +
  m.y*(m.x*m.xy - m.xx*m.y)

def numerators (z : Triple) : Triple :=
  ⟨z.a*(m.xx*m.yy - m.xy*m.xy) - z.b*(m.x*m.yy - m.xy*m.y) + z.c*(m.x*m.xy - m.xx*m.y),
   m.n*(z.b*m.yy - m.xy*z.c) - m.x*(z.a*m.yy - z.c*m.y) + m.y*(z.a*m.xy - z.b*m.y),
   m.n*(m.xx*z.c - z.b*m.xy) - m.x*(m.x*z.c - z.b*m.y) + z.a*(m.x*m.xy - m.xx*m.y)⟩

def scale (s : Rat) (p : Triple) : Triple := ⟨s*p.a, s*p.b, s*p.c⟩

def solve (z : Triple) : Triple :=
  let v := numerators m z
  ⟨v.a / det m, v.b / det m, v.c / det m⟩

private theorem left (p : Triple) :
    numerators m (applyNormal m p) = scale (det m) p := by
  simp only [numerators, applyNormal, scale, det, Triple.mk.injEq]
  grind

private theorem right (z : Triple) :
    applyNormal m (numerators m z) = scale (det m) z := by
  simp only [numerators, applyNormal, scale, det, Triple.mk.injEq]
  grind

theorem exact_recovery (h : det m ≠ 0) (p : Triple) : solve m (applyNormal m p) = p := by
  rw [solve, left]
  cases p
  simp only [scale, Triple.mk.injEq]
  grind

theorem solution (h : det m ≠ 0) (z : Triple) : applyNormal m (solve m z) = z := by
  have hz := right m z
  cases z
  simp only [applyNormal, solve, scale, Triple.mk.injEq] at *
  grind

theorem unique (h : det m ≠ 0) (z p : Triple) (hp : applyNormal m p = z) :
    p = solve m z := by rw [← hp, exact_recovery m h]

def evaluate (p : Triple) (x y : Rat) := p.a + p.b*x + p.c*y

theorem centre (p : Triple) : evaluate p 0 0 = p.a := by unfold evaluate; grind

-- sign d = +1 for sky as seen and -1 for a mirror. c,s = cos,sin
-- of the desired reported angle. For each column we establish the
-- nonnegative hypot by its square, and the atan2 direction by its ray.
def wcs (a b u v : Rat) : Rat × Rat × Rat × Rat × Rat :=
  let determinant := a*v - b*u
  let sign : Rat := if determinant ≥ 0 then 1 else -1
  (if determinant < 0 then 1 else -1, a*a + u*u, b*b + v*v, sign*u - b, sign*a + v)

theorem similarity (k c s d : Rat) (positive : 0 < k) (unit : c*c + s*s = 1)
    (parity : d = 1 ∨ d = -1) :
    wcs (d*k*c) (k*s) (-d*k*s) (k*c) = (-d, k*k, k*k, -(2*k)*s, (2*k)*c) := by
  have kp := Rat.mul_pos positive positive
  have determinant : d*k*c*(k*c) - k*s*(-d*k*s) = d*(k*k) := by grind
  unfold wcs
  rw [determinant]
  rcases parity with rfl | rfl <;> simp only [Prod.mk.injEq] <;> grind

theorem pixel_scale (k x y : Rat) (hk : 0 < k) (hx : 0 ≤ x) (hy : 0 ≤ y)
    (xx : x*x = k*k) (yy : y*y = k*k) : (x+y)/2 = k := by
  have same (a : Rat) (ha : 0 ≤ a) (sq : a*a = k*k) : a = k := by
    have nz : a+k ≠ 0 := by grind
    have zero : (a-k)*(a+k) = 0 := by grind
    grind
  have := same x hx xx
  have := same y hy yy
  grind

-- grow_fit allows 20 reclassifications and a final fit at the cap.
-- No convergence or global optimality assumption enters these results.
def inlier (valid : Bool) (residual pixel : Rat) : Prop :=
  valid ∧ residual ≤ 3 * pixel

def chooseRefit (old fresh : Triple × Triple) (count : Nat) :=
  if 6 ≤ count then fresh else old

theorem fallback (old fresh : Triple × Triple) (count : Nat) (h : count < 6) :
    chooseRefit old fresh count = old := by unfold chooseRefit; grind

end Platesolver.Fit
