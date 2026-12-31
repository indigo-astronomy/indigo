import Std

/-! Universal Kepler equation in indigocat/indigocat_orbit.c and indigocat_kepler.h.
This file uses a linearly ordered commutative ring, with completeness,
continuity and elementary function facts passed as explicit hypotheses.
Write division by a positive d as a specification d*y = numerator. -/
namespace Kepler
open Lean.Grind OrderedRing

variable {R : Type} [CommRing R] [LE R] [LT R] [Std.IsLinearOrder R]
  [Std.LawfulOrderLT R] [OrderedRing R]

def Complete (R : Type) [LE R] :=
  ∀ S : R → Prop, (∃ x, S x) → (∃ u, ∀ x, S x → x ≤ u) →
    ∃ b, (∀ x, S x → x ≤ b) ∧ (∀ u, (∀ x, S x → x ≤ u) → b ≤ u)

/-- One-sided consequences of continuity on a real interval. -/
def ContinuousSigns (F : R → R) :=
  ∀ x, 0 ≤ x →
    (F x < 0 → ∀ u, x < u → ∃ y, x < y ∧ y ≤ u ∧ F y < 0) ∧
    (0 < F x → 0 < x → ∃ y, 0 ≤ y ∧ y < x ∧ 0 < F y)

def Increasing (F : R → R) := ∀ x y, 0 ≤ x → x < y → F x < F y

/-- The supremum of the nonpositive portion cannot have either
strict sign. Uniqueness extends beyond the initial upper bound. -/
theorem root (complete : Complete R) (F : R → R) (inc : Increasing F)
    (cont : ContinuousSigns F) (u : R) (lo : F 0 ≤ 0) (hi : 0 ≤ F u) (hu : 0 ≤ u) :
    ∃ r, 0 ≤ r ∧ r ≤ u ∧ F r = 0 ∧ ∀ x, 0 ≤ x → F x = 0 → x = r := by
  let S := fun x => 0 ≤ x ∧ x ≤ u ∧ F x ≤ 0
  have zero : S 0 := ⟨by grind,hu,lo⟩
  have upper : ∀ x, S x → x ≤ u := fun _ h => h.2.1
  obtain ⟨r,bound,least⟩ := complete S ⟨0,zero⟩ ⟨u,upper⟩
  have r0 := bound 0 zero
  have ru := least u upper
  have eq : F r = 0 := by
    obtain ⟨neg,pos⟩ := cont r r0
    by_cases hn : F r < 0
    · obtain ⟨y,ry,yu,fy⟩ := neg hn u (by grind)
      have := bound y ⟨by grind,yu,by grind⟩
      grind
    by_cases hp : 0 < F r
    · obtain ⟨y,y0,yr,fy⟩ := pos hp (by grind)
      have := least y (by
        intro x hx
        have := hx.2.2
        have := inc y x y0
        grind)
      grind
    grind
  refine ⟨r,r0,ru,eq,?_⟩
  intro x hx h
  have := inc x r hx
  have := inc r x r0
  grind

def residual (q e target : R) (C : R → R) (x : R) := q*x + e*C x - target
def Monotone (C : R → R) := ∀ x y, 0 ≤ x → x < y → C x ≤ C y

theorem strict {q e : R} (hq : 0 < q) (he : 0 ≤ e) (target : R)
    {C : R → R} (mono : Monotone C) : Increasing (residual q e target C) := by
  intro x y hx h
  have := mul_lt_mul_of_pos_left h hq
  have := mul_le_mul_of_nonneg_left (mono x y hx h) he
  unfold residual
  grind

theorem unscale {x y d : R} (hd : 0 < d) (h : d*x ≤ d*y) : x ≤ y := by
  by_cases lt : y < x
  · have := mul_lt_mul_of_pos_left lt hd
    grind
  grind

theorem linear {q e target u : R} (hq : 0 < q) (he : 0 ≤ e) (ht : 0 ≤ target)
    (bound : q*u = target) {C : R → R} (zero : C 0 = 0) (mono : Monotone C) :
    0 ≤ u ∧ residual q e target C 0 ≤ 0 ∧ 0 ≤ residual q e target C u := by
  have hu : 0 ≤ u := unscale hq (by grind)
  have hc : 0 ≤ C u := by have := mono 0 u (by grind); grind
  have := mul_nonneg he hc
  unfold residual
  rw [zero,bound]
  grind

theorem parabola {C : R → R} (identity : ∀ x, 6*C x = x*x*x) :
    C 0 = 0 ∧ Monotone C := by
  constructor
  · have := identity 0
    grind
  · intro x y hx xy
    have hy : 0 ≤ y := by grind
    have sq := mul_nonneg hx hx
    have cross := mul_le_mul_of_nonneg_left (show x ≤ y by grind) hx
    have cross' := mul_le_mul_of_nonneg_right (show x ≤ y by grind) hy
    have := mul_le_mul_of_nonneg_right (show x*x ≤ y*y by grind) hy
    have := mul_le_mul_of_nonneg_left (show x ≤ y by grind) sq
    have := identity x
    have := identity y
    grind

def cube (s : R) := s*s*s

omit [Std.LawfulOrderLT R] in
theorem cube_pos {s : R} (hs : 0 < s) : 0 < cube s := mul_pos (mul_pos hs hs) hs

/-- s = sqrt(alpha). The Lipschitz bound follows from cos ≤ 1. -/
theorem ellipse {C sin : R → R} {s : R} (hs : 0 < s) (zero : sin 0 = 0)
    (increment : ∀ a b, a < b → sin b - sin a ≤ b-a)
    (law : ∀ x, cube s * C x = s*x - sin (s*x)) : C 0 = 0 ∧ Monotone C := by
  have pos := cube_pos hs
  constructor
  · have := law 0
    have l : C 0 ≤ 0 := unscale pos (by grind)
    have r : 0 ≤ C 0 := unscale pos (by grind)
    grind
  · intro x y _ xy
    apply unscale pos
    rw [law,law]
    have := increment _ _ (mul_lt_mul_of_pos_left xy hs)
    grind

/-- s = sqrt(-alpha). The increment bound follows from cosh ≥ 1. -/
theorem hyperbola {C sinh : R → R} {s : R} (hs : 0 < s) (zero : sinh 0 = 0)
    (increment : ∀ a b, a < b → b-a ≤ sinh b - sinh a)
    (law : ∀ x, cube s * C x = sinh (s*x) - s*x) : C 0 = 0 ∧ Monotone C := by
  have pos := cube_pos hs
  constructor
  · have := law 0
    have l : C 0 ≤ 0 := unscale pos (by grind)
    have r : 0 ≤ C 0 := unscale pos (by grind)
    grind
  · intro x y _ xy
    apply unscale pos
    rw [law,law]
    have := increment _ _ (mul_lt_mul_of_pos_left xy hs)
    grind

section
variable [DecidableLT R]

/-- fmod gives r with -P < r < P. The quotient is an integral
multiple count in R. The correction changes it by at most one. -/
def reduce (P r : R) :=
  if P < r+r then r-P else if r+r < -P then r+P else r

theorem period {P r dt n : R} (p : 0 < P) (lo : -P < r) (hi : r < P)
    (modulo : dt = n*P+r) :
    let t := reduce P r
    (-P) ≤ t+t ∧ t+t ≤ P ∧
    (dt = n*P+t ∨ dt = (n+1)*P+t ∨ dt = (n-1)*P+t) := by
  simp only [reduce]
  split <;> grind

end

/-- After reduction a = |t|. P = 2π / (k s³). -/
theorem period_target {s a P k pi : R} (hs : 0 < s) (hk : 0 < k) (reduced : a+a ≤ P)
    (periodEq : P*k*cube s = 2*pi) : cube s * (k*a) ≤ pi := by
  have := mul_le_mul_of_nonneg_right reduced (show 0 ≤ k*cube s from
    by have := mul_pos hk (cube_pos hs); grind)
  grind

theorem aphelion {C sin : R → R} {s q e target u pi : R} (hs : 0 < s)
    (elements : q*s*s = 1-e) (bound : s*u = pi) (angle : 0 < pi) (halfTurn : sin pi = 0)
    (reduced : cube s * target ≤ pi)
    (law : ∀ x, cube s * C x = s*x - sin (s*x)) :
    0 ≤ u ∧ 0 ≤ residual q e target C u := by
  have c := law u
  rw [bound,halfTurn] at c
  have eq : cube s * residual q e target C u = pi - cube s * target := by
    unfold residual
    have product : cube s * (q*u) = (1-e)*pi := by
      rw [←elements,←bound]
      unfold cube
      grind
    grind
  exact ⟨unscale hs (by grind), unscale (cube_pos hs) (by grind)⟩

/-- The inverse sinh bound B satisfies (e-1)sinh(sB) = s³ target. -/
theorem hyperbolic_bound {C sinh : R → R} {s q e target u : R} (hs : 0 < s)
    (elements : q*s*s = e-1) (bound : (e-1)*sinh (s*u) = cube s * target)
    (positive : 0 ≤ u) (zero : sinh 0 = 0)
    (increment : ∀ a b, a < b → b-a ≤ sinh b - sinh a)
    (law : ∀ x, cube s * C x = sinh (s*x) - s*x) :
    0 ≤ residual q e target C u := by
  have c := law u
  have su := mul_nonneg (show 0 ≤ s by grind) positive
  have slope := increment 0 (s*u)
  have diff : 0 ≤ sinh (s*u) - s*u := by grind
  have product : cube s * (q*u) = (e-1)*(s*u) := by
    rw [←elements]
    unfold cube
    grind
  have eq : cube s * residual q e target C u = sinh (s*u) - s*u := by
    unfold residual
    grind
  exact unscale (cube_pos hs) (by grind)

theorem initial [DecidableLT R] {q e T u b : R} {C : R → R} (complete : Complete R)
    (hq : 0 < q) (he : 0 ≤ e) (ht : 0 ≤ T) (bound : q*u = T)
    (zero : C 0 = 0) (mono : Monotone C) (cont : ContinuousSigns (residual q e T C))
    (tight : 0 ≤ b ∧ 0 ≤ residual q e T C b) :
    let high := if b < u then b else u
    let F := residual q e T C
    ∃ r, 0 ≤ r ∧ r ≤ high ∧ F r = 0 ∧ ∀ x, 0 ≤ x → F x = 0 → x = r := by
  obtain ⟨hu,lo,hi⟩ := linear hq he ht bound zero mono
  apply root complete _ (strict hq he T mono) cont _ lo
  all_goals split <;> grind


structure State (R : Type) where
  low : R
  high : R
  x : R

def inside (r : R) (s : State R) :=
  0 ≤ s.low ∧ s.low ≤ r ∧ r ≤ s.high ∧ s.low ≤ s.x ∧ s.x ≤ s.high

/-- For computed enclosure F can be arbitrary. To preserve the mathematical
root, the finite signs used here must agree with the exact residual. -/
inductive Tighten (F : R → R) (s : State R) : R → R → Prop where
  | above : 0 < F s.x → Tighten F s s.low s.x
  | below : F s.x < 0 → Tighten F s s.x s.high

theorem shrink {F : R → R} {r a b : R} {s : State R}
    (inc : Increasing F) (zero : F r = 0) (ok : inside r s) (update : Tighten F s a b) :
    inside r ⟨a,b,s.x⟩ ∧ s.low ≤ a ∧ b ≤ s.high := by
  have := inc s.x r
  have := inc r s.x
  cases update <;> simp [inside] at * <;> grind

/-- The rounded half-width is assumed nonnegative and at most the full
width. Final addition rounds monotonically and fixes representable endpoints. -/
def Midpoint (a b y : R) :=
  ∃ (half : R) (round : R → R), 0 ≤ half ∧ half ≤ b-a ∧
    (∀ x z, x ≤ z → round x ≤ round z) ∧ round a = a ∧ round b = b ∧ y = round (a+half)

theorem midpoint {a b y : R} (h : Midpoint a b y) : a ≤ y ∧ y ≤ b := by
  obtain ⟨half,round,lo,hi,mono,ra,rb,r⟩ := h
  have := mono a (a+half) (by grind)
  have := mono (a+half) b (by grind)
  grind

section
variable [DecidableLT R]

def clamp (a b x : R) := if x < a then a else if b < x then b else x

/-- x is the already rounded candidate. No accuracy or sign assumption
on the step is needed, even for a collapsed or adjacent bracket. -/
theorem tiny_exit {a b : R} (h : a ≤ b) (x : R) :
    a ≤ clamp a b x ∧ clamp a b x ≤ b ∧ (a ≤ x → x ≤ b → clamp a b x = x) := by
  unfold clamp
  split <;> grind

/-- In units of 2⁻⁵³, the observed binary64 proposal exceeded high by one.
This checks the two exit choices given the C trace, not the floating-point evaluation. -/
theorem historical_overshoot :
    let high : Int := 4648281985272624
    let x : Int := 4648281985272625
    x = high + 1 ∧ high < x ∧ clamp high high x = high := by decide

/-- The finite candidate may already contain rounding error. None covers
a nonfinite candidate or a rejected denominator. -/
inductive Proposal (a b : R) : Option R → R → Prop where
  | tiny {x} : Proposal a b (some x) (clamp a b x)
  | accept {x} : a < x → x < b → Proposal a b (some x) x
  | reject {x y} : (x ≤ a ∨ b ≤ x) → Midpoint a b y → Proposal a b (some x) y
  | invalid {y} : Midpoint a b y → Proposal a b none y

theorem proposed {a b y : R} {x : Option R} (h : a ≤ b) (p : Proposal a b x y) :
    a ≤ y ∧ y ≤ b := by
  cases p with
  | tiny => exact ⟨(tiny_exit h _).1, (tiny_exit h _).2.1⟩
  | accept => grind
  | reject _ mid | invalid mid => exact midpoint mid

/-- A nonfinite residual allows only an interior retry toward low. No
representable progress means failure, with no change to the bracket. -/
def probe (s : State R) (y : R) : Option (State R) :=
  if s.low < y ∧ y < s.x then some ⟨s.low,s.high,y⟩ else none

theorem retry_safe {s t : State R} {y : R} (p : probe s y = some t) :
    t.low = s.low ∧ t.high = s.high ∧ s.low < t.x ∧ t.x < s.x := by
  unfold probe at p
  split at p <;> grind

theorem retry_failed {s : State R} {y : R} (h : y ≤ s.low ∨ s.x ≤ y) :
    probe s y = none := by unfold probe; split <;> grind

/-- Overapproximate every update, including the last one. An exact exit
does not move the state. Neither failure nor exhaustion produces a solution. -/
inductive Iter (F : R → R) (s : State R) : State R → Prop where
  | normal {a b x y} : Tighten F s a b → Proposal a b x y → Iter F s ⟨a,b,y⟩
  | retry {y t} : probe s y = some t → Iter F s t

def enclosed (s : State R) := 0 ≤ s.low ∧ s.low ≤ s.x ∧ s.x ≤ s.high

theorem computed {F : R → R} {s t : State R} (ok : enclosed s) (step : Iter F s t) :
    enclosed t ∧ s.low ≤ t.low ∧ t.high ≤ s.high := by
  unfold enclosed at *
  cases step with
  | normal update proposal =>
    cases update <;> have := proposed (by grind) proposal <;> grind
  | retry p => have := retry_safe p; grind

theorem preserves {F : R → R} {r : R} {s t : State R} (inc : Increasing F)
    (zero : F r = 0) (ok : inside r s) (step : Iter F s t) :
    inside r t ∧ s.low ≤ t.low ∧ t.high ≤ s.high := by
  have h := computed (by unfold enclosed; unfold inside at ok; grind) step
  unfold enclosed at h
  cases step with
  | normal update _ =>
    have := shrink inc zero ok update
    simp only [inside] at *
    grind
  | retry p => have := retry_safe p; unfold inside at *; grind

inductive Run (F : R → R) (high : R) : Nat → State R → Prop where
  | start : Run F high 0 ⟨0,high,high⟩
  | next {s t n} : Run F high n s → n < 100 → Iter F s t → Run F high (n+1) t

theorem computed_run {F : R → R} {high : R} {s : State R} {n : Nat}
    (hi : 0 ≤ high) (run : Run F high n s) : enclosed s ∧ n ≤ 100 := by
  induction run with
  | start => simp [enclosed]; grind
  | next _ count step ih => exact ⟨(computed ih.1 step).1, by omega⟩

theorem bounded {F : R → R} {r high : R} {s : State R} {n : Nat}
    (inc : Increasing F) (zero : F r = 0) (lo : 0 ≤ r) (hi : r ≤ high)
    (run : Run F high n s) : inside r s ∧ n ≤ 100 := by
  induction run with
  | start => simp [inside]; grind
  | next _ count step ih => exact ⟨(preserves inc zero ih.1 step).1, by omega⟩

end

theorem exact_exit {F : R → R} {r : R} {s : State R}
    (inc : Increasing F) (zero : F r = 0) (ok : inside r s) (eq : F s.x = 0) :
    s.x = r := by
  have := inc s.x r
  have := inc r s.x
  unfold inside at ok
  grind

theorem width_exit {r eps : R} {s : State R} (ok : inside r s)
    (small : s.high-s.low < eps) : s.x-r < eps ∧ r-s.x < eps := by
  unfold inside at ok
  grind

omit [LE R] [LT R] [Std.IsLinearOrder R] [Std.LawfulOrderLT R] [OrderedRing R] in
theorem zero_target {q e : R} {C : R → R} (zero : C 0 = 0) :
    residual q e 0 C 0 = 0 := by unfold residual; grind

end Kepler
