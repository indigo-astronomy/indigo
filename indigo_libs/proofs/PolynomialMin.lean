import Std

/-! Exact ternary search in indigo_polynomial_fit.c. The ordered field and
Archimedean property are explicit so the results also apply to real inputs. -/
namespace PolynomialMin
open Lean.Grind OrderedRing

variable {R : Type} [Field R] [LE R] [LT R] [Std.IsLinearOrder R]
  [Std.LawfulOrderLT R] [OrderedRing R]
attribute [local instance] Semiring.natCast

/-- indigo_polynomial_value, with the coefficient of x^0 first. -/
def value (coeff : List R) (x : R) : R :=
  (coeff.foldl (fun (v, t) c => (v + c * t, t * x)) (0, 1)).1

structure Interval (R : Type) where
  low : R
  high : R

namespace Interval

def width (i : Interval R) := i.high - i.low
def mid1 (i : Interval R) := i.low + i.width / 3
def mid2 (i : Interval R) := i.high - i.width / 3
def midpoint (i : Interval R) := i.low + i.width / 2
def Contains (i : Interval R) (x : R) := i.low ≤ x ∧ x ≤ i.high

end Interval

open Interval
variable [DecidableLT R]

def step (f : R → R) (i : Interval R) : Interval R :=
  if f i.mid1 < f i.mid2 then ⟨i.low, i.mid2⟩ else ⟨i.mid1, i.high⟩

/-- Finite executions, with exactly the C guard and return expression. -/
inductive Run (f : R → R) (tol : R) : Interval R → R → Prop
  | stop {i} : ¬ tol < i.width → Run f tol i i.midpoint
  | next {i x} : tol < i.width → Run f tol (step f i) x → Run f tol i x

variable {i : Interval R} {f : R → R} {tol m x : R}

theorem contraction (f : R → R) (i : Interval R) :
    3 * (step f i).width = 2 * i.width := by
  unfold step
  split <;> simp only [width, mid1, mid2] <;> grind

theorem nested (f : R → R) (hi : 0 ≤ i.width) :
    i.low ≤ (step f i).low ∧ (step f i).high ≤ i.high := by
  unfold step
  split <;> simp only [mid1, mid2] <;> grind

theorem contained (run : Run f tol i x) (hi : 0 ≤ i.width) : i.Contains x := by
  induction run with
  | stop => unfold Contains midpoint; unfold width at *; grind
  | @next i x _ _ ih =>
    have := contraction f i
    have := nested f hi
    have := ih (by grind)
    unfold Contains at *
    grind

def Archimedean (R : Type) [Field R] [LE R] [LT R] :=
  ∀ w t : R, 0 < t → ∃ n : Nat, w ≤ (n : R) * t

theorem rational : Archimedean Rat := by
  intro w t ht
  refine ⟨(w / t).ceil.toNat, ?_⟩
  have ha : (w/t).ceil ≤ ((w/t).ceil.toNat : Int) := by omega
  have hb := Rat.intCast_le_intCast.mpr ha
  rw [Rat.intCast_natCast] at hb
  have hc := Rat.mul_le_mul_of_nonneg_right (Rat.le_trans Rat.le_ceil hb) (Rat.le_of_lt ht)
  rw [Rat.div_mul_cancel (by grind)] at hc
  exact hc

/-- Each taken step reduces three times the width by more than tol. -/
theorem termination (arch : Archimedean R) (f : R → R) (i : Interval R)
    (ht : 0 < tol) : ∃ x, Run f tol i x := by
  obtain ⟨n, bound⟩ := arch (3 * i.width) tol ht
  induction n generalizing i with
  | zero => exact ⟨_, .stop (by grind)⟩
  | succ n ih =>
    by_cases h : tol < i.width
    · rw [Semiring.natCast_add] at bound
      have := contraction f i
      obtain ⟨x, run⟩ := ih (step f i) (by grind)
      exact ⟨x, .next h run⟩
    exact ⟨_, .stop h⟩

theorem nonpositive (ht : tol ≤ 0) (hi : 0 < i.width) : ¬ ∃ x, Run f tol i x := by
  rintro ⟨x, run⟩
  induction run with
  | stop => grind
  | @next i x _ _ ih =>
    have := contraction f i
    exact ih (by grind)

/-- Strict on either side, with m allowed at either endpoint. -/
structure Valley (f : R → R) (i : Interval R) (m : R) : Prop where
  inside : i.Contains m
  left : ∀ a b, i.low ≤ a → a < b → b ≤ m → f b < f a
  right : ∀ a b, m ≤ a → a < b → b ≤ i.high → f a < f b

def Minimum (f : R → R) (i : Interval R) (m : R) :=
  i.Contains m ∧ ∀ x, i.Contains x → f m ≤ f x

def Accurate (tol m x : R) := - (tol / 2) ≤ x - m ∧ x - m ≤ tol / 2

omit [DecidableLT R] in
theorem minimum (v : Valley f i m) : Minimum f i m := by
  refine ⟨v.inside, ?_⟩
  intro x hx
  have := v.left x m hx.1
  have := v.right m x
  have := hx.2
  grind

/-- On a tie both probes cannot be to the right of m, so raising low is safe. -/
theorem retention (v : Valley f i m) (hi : 0 < i.width) :
    Valley f (step f i) m := by
  have lo : i.low ≤ i.mid1 := by unfold mid1; grind
  have hi' : i.mid2 ≤ i.high := by unfold mid2; grind
  have order : i.mid1 < i.mid2 := by unfold mid1 mid2; unfold width at *; grind
  obtain ⟨a, b⟩ := nested f (show 0 ≤ i.width by grind)
  refine ⟨?_, ?_, ?_⟩
  · have := v.left i.mid1 i.mid2 lo order
    have := v.right i.mid1 i.mid2
    have := v.inside
    unfold Contains step at *
    split <;> grind
  · intro l r hl
    exact v.left l r (by grind)
  · intro l r hl lr hr
    exact v.right l r hl lr (by grind)

theorem accuracy (ht : 0 < tol) (v : Valley f i m) (run : Run f tol i x) :
    Accurate tol m x := by
  induction run with
  | stop =>
    obtain ⟨a, b⟩ := v.inside
    unfold Accurate midpoint
    unfold width at *
    grind
  | next _ _ ih => exact ih (retention v (by grind))

theorem correct (arch : Archimedean R) (ht : 0 < tol) (v : Valley f i m) :
    Minimum f i m ∧ ∃ x, Run f tol i x ∧ i.Contains x ∧ Accurate tol m x := by
  obtain ⟨x, run⟩ := termination arch f i ht
  obtain ⟨a, b⟩ := v.inside
  exact ⟨minimum v, x, run, contained run (by unfold width; grind), accuracy ht v run⟩

theorem constant (arch : Archimedean R) (ht : 0 < tol) (hi : 0 ≤ i.width)
    (k : R) : ∃ x, Run (value [k]) tol i x ∧ Minimum (value [k]) i x ∧ Accurate tol x x := by
  obtain ⟨x, run⟩ := termination arch (value [k]) i ht
  refine ⟨x, run, ⟨contained run hi, ?_⟩, ?_⟩
  · intro y _
    simp only [value, List.foldl]
    grind
  · unfold Accurate
    grind

theorem short (hi : 0 ≤ i.width) (hs : i.width ≤ tol) :
    Run f tol i i.midpoint ∧ i.Contains i.midpoint ∧ ∀ y, i.Contains y → Accurate tol y i.midpoint := by
  refine ⟨.stop (by grind), ?_, ?_⟩
  · unfold Contains midpoint; unfold width at *; grind
  intro y hy
  unfold Contains at hy
  unfold Accurate midpoint
  unfold width at *
  grind

omit [DecidableLT R] in
/-- Conditional bound for a rounded return. Retention and error budgets
for the guard subtraction and final expression must be supplied separately. -/
theorem rounded (hm : i.Contains m) {d e : R} (widthBound : i.width ≤ tol + d)
    (lower : -e ≤ x - i.midpoint) (upper : x - i.midpoint ≤ e) :
    -((tol + d) / 2 + e) ≤ x - m ∧ x - m ≤ (tol + d) / 2 + e := by
  unfold Contains at hm
  unfold midpoint at *
  unfold width at *
  grind

/-- The native quadratic case, with its input tolerance represented exactly. -/
theorem quadratic (arch : Archimedean R) :
    Minimum (value [9, -6, 1]) ⟨-10, 10⟩ (3 : R) ∧
    ∃ x : R, Run (value [9, -6, 1]) (1 / 1000000) ⟨-10, 10⟩ x ∧
      (Interval.mk (-10) 10).Contains x ∧ Accurate (1 / 1000000) 3 x := by
  apply correct arch (by grind)
  constructor
  · unfold Contains; grind
  · intro a b _ hab hb
    have := mul_pos (show 0 < b - a by grind) (show 0 < 6 - a - b by grind)
    simp only [value, List.foldl]
    grind
  · intro a b ha hab _
    have := mul_pos (show 0 < b - a by grind) (show 0 < a + b - 6 by grind)
    simp only [value, List.foldl]
    grind

/-- Two distinct strict minima, the second one local to [3,9]. -/
def quartic (x : R) := value [161, -372, 265, -58, 4] x

omit [DecidableLT R] in
private theorem square_pos {x : R} (h : x ≠ 0) : 0 < x * x := by
  by_cases hn : 0 < x
  · exact mul_pos hn hn
  have hh : 0 < -x := by grind
  have := mul_pos hh hh
  grind

omit [DecidableLT R] in
theorem global_well (h : x ≠ 1) : quartic (1 : R) < quartic x := by
  have sq : 0 ≤ (4*x - 25)*(4*x - 25) := by
    by_cases hz : 4*x - 25 = 0
    · rw [hz]; grind
    have := square_pos hz
    grind
  have a := square_pos (show x - 1 ≠ 0 by grind)
  have := mul_pos a (show 0 < 4*x*x - 50*x + 161 by grind)
  simp only [quartic, value, List.foldl]
  grind

omit [DecidableLT R] in
theorem other_well (lo : 3 ≤ x) (h : x ≠ 6) : quartic (6 : R) < quartic x := by
  have a := square_pos (show x - 6 ≠ 0 by grind)
  have := mul_pos (show 0 < x by grind) (show 0 < 4*x - 10 by grind)
  have := mul_pos a (show 0 < 4*x*x - 10*x + 1 by grind)
  simp only [quartic, value, List.foldl]
  grind

/-- The first comparison discards 1, for any tolerance in (0, 1]. -/
theorem wrong_well (arch : Archimedean R) (ht : 0 < tol) (small : tol ≤ 1) :
    (∃ x, Run quartic tol ⟨0, 9⟩ x) ∧
    ∀ x, Run quartic tol ⟨0, 9⟩ x → 3 ≤ x ∧ tol < x - 1 ∧ quartic 1 < quartic x := by
  refine ⟨termination arch _ _ ht, ?_⟩
  have first : step quartic (Interval.mk (0 : R) 9) = ⟨3, 9⟩ := by
    have order := other_well (show (3 : R) ≤ 3 by grind) (by grind)
    unfold step
    split <;> simp only [mid1, mid2, width] at * <;> grind
  intro y run
  cases run with
  | stop => unfold width at *; grind
  | next _ rest =>
    rw [first] at rest
    have lo : 3 ≤ y := (contained rest (by unfold width; grind)).1
    exact ⟨lo, by grind, global_well (by grind)⟩

end PolynomialMin
