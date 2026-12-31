import Std

/-! indigo_align.c. Exact Cartesian algebra over a commutative ring.
A unit pair gives the cosine and sine of one angle. The same clamped
latitude and the same knob values are used in each direction. -/
namespace Polar
variable {R : Type} [Lean.Grind.CommRing R]

structure Angle (R : Type) [Lean.Grind.CommRing R] where
  c : R
  s : R
  unit : c*c+s*s = 1

structure Point (R : Type) where
  x : R
  y : R
  z : R

def norm (p : Point R) := p.x*p.x + p.y*p.y + p.z*p.z
def neg (a : Angle R) : Angle R := ⟨a.c,-a.s,by have := a.unit; grind⟩

/-- After replacing sin(-a) by -sin(a) and cos(-a) by cos(a). -/
def rx (a : Angle R) (p : Point R) : Point R :=
  ⟨p.x, p.y*a.c-p.z*a.s, p.y*a.s+p.z*a.c⟩
def ry (a : Angle R) (p : Point R) : Point R :=
  ⟨p.x*a.c-p.z*a.s, p.y, p.x*a.s+p.z*a.c⟩
def rz (a : Angle R) (p : Point R) : Point R :=
  ⟨p.x*a.c-p.y*a.s, p.x*a.s+p.y*a.c, p.z⟩

def zenith (l a : Angle R) (p : Point R) : Point R :=
  let dot := (l.c*p.x + l.s*p.z)*(1-a.c)
  ⟨p.x*a.c-l.s*p.y*a.s+l.c*dot,
   p.y*a.c+(l.s*p.x-l.c*p.z)*a.s,
   p.z*a.c+l.c*p.y*a.s+l.s*dot⟩

theorem conjugate (l a : Angle R) (p : Point R) :
    zenith l a p = ry l (rx a (ry (neg l) p)) := by
  have := l.unit
  simp [zenith,ry,rx,neg]
  grind

@[simp] theorem double (a : Angle R) : neg (neg a) = a := by
  cases a; simp [neg]; grind

@[simp] theorem norm_x (a : Angle R) (p : Point R) : norm (rx a p) = norm p := by
  have := a.unit
  simp [norm,rx]; grind
@[simp] theorem norm_y (a : Angle R) (p : Point R) : norm (ry a p) = norm p := by
  have := a.unit
  simp [norm,ry]; grind
@[simp] theorem norm_z (a : Angle R) (p : Point R) : norm (rz a p) = norm p := by
  have := a.unit
  simp [norm,rz]; grind

@[simp] theorem inv_x (a : Angle R) (p : Point R) : rx (neg a) (rx a p) = p := by
  have := a.unit
  cases p; simp [rx,neg]; grind
@[simp] theorem inv_y (a : Angle R) (p : Point R) : ry (neg a) (ry a p) = p := by
  have := a.unit
  cases p; simp [ry,neg]; grind
@[simp] theorem inv_z (a : Angle R) (p : Point R) : rz (neg a) (rz a p) = p := by
  have := a.unit
  cases p; simp [rz,neg]; grind

@[simp] theorem back_x (a : Angle R) (p : Point R) : rx a (rx (neg a) p) = p := by
  simpa using inv_x (neg a) p
@[simp] theorem back_y (a : Angle R) (p : Point R) : ry a (ry (neg a) p) = p := by
  simpa using inv_y (neg a) p
@[simp] theorem back_z (a : Angle R) (p : Point R) : rz a (rz (neg a) p) = p := by
  simpa using inv_z (neg a) p

def apply1 (u v : Angle R) (p : Point R) := ry u (rx v (rz v p))
def correct1 (u v : Angle R) (p : Point R) := rz (neg v) (rx (neg v) (ry (neg u) p))

/-- a is v / cos(clamped latitude), so the correction angle is -a. -/
def apply2 (l u a : Angle R) (p : Point R) := ry u (zenith l a p)
def correct2 (l u a : Angle R) (p : Point R) := zenith l (neg a) (ry (neg u) p)

def inverse (f g : Point R → Point R) :=
  ∀ p, norm (f p) = norm p ∧ norm (g p) = norm p ∧ g (f p) = p ∧ f (g p) = p

theorem first (u v : Angle R) : inverse (apply1 u v) (correct1 u v) := by
  intro p
  simp [apply1,correct1]
theorem second (l u a : Angle R) : inverse (apply2 l u a) (correct2 l u a) := by
  intro p
  simp [apply2,correct2,conjugate]

theorem spherical {S : Type} (toVec : S → Point R) (toSky : Point R → S)
    (chart : ∀ p, norm p = 1 → toVec (toSky p) = p)
    (f g : Point R → Point R) (pair : inverse f g) (p : S) (unit : norm (toVec p) = 1) :
    toVec (toSky (g (toVec (toSky (f (toVec p)))))) = toVec p := by
  obtain ⟨nf,_,gf,_⟩ := pair (toVec p)
  rw [chart _ (nf.trans unit), gf, chart _ unit]

theorem pole (a b : Angle R) (z : R) :
    Point.mk (0*a.c) (0*a.s) z = Point.mk (0*b.c) (0*b.s) z := by
  simp; grind

/-- Interior chart. theta = -a, phi = π/2 - d. The three
identities are the normalized atan2 direction at nonzero horizontal
radius and the elevation of a unit point. -/
theorem chart_interior (p : Point R) (theta phi : Angle R) (radius : R)
    (horizontal : phi.s = radius) (vertical : phi.c = p.z)
    (east : radius * theta.c = p.x) (west : radius * theta.s = p.y) :
    Point.mk (phi.s * theta.c) (phi.s * theta.s) phi.c = p := by
  rw [horizontal,vertical,east,west]

def clampAt {A : Type} [Neg A] [LT A] [DecidableLT A] (lat bound : A) :=
  let first := if bound < lat then bound else lat
  if first < -bound then -bound else first

theorem clamp {A : Type} [Neg A] [LT A] [LE A] [DecidableLT A]
    [Std.IsLinearOrder A] [Std.LawfulOrderLT A] (latitude limit : A) (h : -limit ≤ limit) :
    let l := clampAt latitude limit
    (-limit) ≤ l ∧ l ≤ limit ∧ clampAt l limit = l ∧
      (-limit ≤ latitude ∧ latitude ≤ limit → l = latitude) := by
  unfold clampAt
  grind

end Polar
