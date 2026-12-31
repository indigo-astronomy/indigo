import Std

/-! Global minimization on an ordered grid. First retain the historical
ternary search counterexample, then model the current derivative search. -/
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

/-- Finite executions, with the former C guard and return expression. -/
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

/-! The current algorithm. A key is the rank of a representable coordinate.
The exact ordered field includes off-grid points between those coordinates. -/

variable [DecidableLE R]

def Same (u v : R) : Prop := (0 ≤ u ∧ 0 ≤ v) ∨ (u ≤ 0 ∧ v ≤ 0)

instance (u v : R) : Decidable (Same u v) := by unfold Same; infer_instance

/-- On opposite signs, isolate an exact zero or two consecutive keys. -/
def bisect (g : Nat → R) (a b : Nat) : Nat × Nat :=
  if b ≤ a + 1 then (a, b) else
  let k := a + (b - a) / 2
  if Same (g a) (g k) then
    if Same (g k) (g b) then (k, k) else bisect g k b
  else bisect g a k
termination_by b - a
decreasing_by all_goals omega

omit [DecidableLT R] in
theorem bracket (g : Nat → R) (a b : Nat) (ab : a ≤ b) (h : ¬ Same (g a) (g b)) :
    let (l, r) := bisect g a b
    a ≤ l ∧ l ≤ r ∧ r ≤ b ∧ r ≤ l + 1 ∧ Same (g a) (g l) ∧ Same (g r) (g b) := by
  fun_induction bisect g a b
  · simp only; unfold Same; grind
  · simp only; grind
  · rename_i a b h' k ak kb ih
    obtain ⟨hl, hm, hr, adj, sl, sr⟩ := ih (by unfold k; omega) kb
    simp only
    unfold Same at *
    grind
  · rename_i a b h' k ak ih
    obtain ⟨hl, hm, hr, adj, sl, sr⟩ := ih (by unfold k; omega) ak
    simp only
    unfold Same at *
    grind

variable (key : Nat → R)

/-- An interval on which the function is monotone, in either direction. -/
def Mono (f : R → R) (a b : Nat) :=
  (∀ x y, key a ≤ x → x ≤ y → y ≤ key b → f x ≤ f y) ∨
  (∀ x y, key a ≤ x → x ≤ y → y ≤ key b → f y ≤ f x)

def Piece (f : R → R) (a b : Nat) := b ≤ a + 1 ∨ Mono key f a b

/-- The calculus hypothesis for two consecutive levels. The upper function
is a positive multiple of the derivative of the lower one. Only the ordinary
mean value theorem consequence below is needed. -/
def Link (upper lower : R → R) :=
  ∀ a b, ((∀ x, key a ≤ x → x ≤ key b → 0 ≤ upper x) ∨
          (∀ x, key a ≤ x → x ≤ key b → upper x ≤ 0)) → Mono key lower a b

variable {key} {upper lower : R → R} {a b l r : Nat}
def Ordered (key : Nat → R) := ∀ i j, i ≤ j → key i ≤ key j

omit [DecidableLT R] [DecidableLE R] in
theorem descend (ord : Ordered key) (link : Link key upper lower) (p : Piece key upper a b)
    (al : a ≤ l) (lr : l ≤ r) (rb : r ≤ b) (s : Same (upper (key l)) (upper (key r))) :
    Piece key lower l r := by
  rcases p with h | h
  · left; omega
  right
  apply link
  have xl := ord a l al
  have xr := ord r b rb
  have ll := ord l r lr
  rcases h with inc | dec <;> rcases s with s | s
  · left; intro x h j
    have := inc (key l) x xl h (by grind)
    grind
  · right; intro x h j
    have := inc x (key r) (by grind) j xr
    grind
  · left; intro x h j
    have := dec x (key r) (by grind) j xr
    grind
  · right; intro x h j
    have := dec (key l) x xl h (by grind)
    grind

/-- The lower endpoint is separate. The list includes the upper endpoint. -/
inductive Partition (key : Nat → R) (f : R → R) : Nat → List Nat → Nat → Prop
  | done {a : Nat} : Partition key f a [] a
  | cut {a b z : Nat} {tail : List Nat} : a ≤ b → Piece key f a b → Partition key f b tail z →
      Partition key f a (b :: tail) z

def refineCuts (g : Nat → R) : Nat → List Nat → List Nat
  | _, [] => []
  | a, b :: tail =>
    let rest := b :: refineCuts g b tail
    if b ≤ a + 1 ∨ Same (g a) (g b) then rest else
    let (l, r) := bisect g a b
    let rest := if l < r ∧ r < b then r :: rest else rest
    if a < l then l :: rest else rest

omit [DecidableLT R] in
theorem refine_partition (ord : Ordered key) (link : Link key upper lower) {cuts : List Nat}
    (p : Partition key upper a cuts b) :
    Partition key lower a (refineCuts (fun k => upper (key k)) a cuts) b := by
  induction p with
  | done => exact .done
  | @cut a b z tail ab mono _ ih =>
    simp only [refineCuts]
    split
    · rename_i h
      rcases h with adj | s
      · exact .cut ab (.inl adj) ih
      exact .cut ab (descend ord link mono (by omega) ab (by omega) s) ih
    rename_i h
    have := bracket (fun k => upper (key k)) a b ab (by grind)
    generalize bisect (fun k => upper (key k)) a b = result at *
    rcases result with ⟨l, r⟩
    obtain ⟨al, lr, rb, adj, sl, sr⟩ := this
    have left := descend ord link mono (by exact Nat.le_refl a) al (by omega) sl
    have mid : Piece key lower l r := .inl adj
    have right := descend ord link mono (by omega) rb (Nat.le_refl b) sr
    simp only
    split
    · apply Partition.cut al left
      split
      · exact .cut lr mid (.cut rb right ih)
      by_cases e : l = r
      · subst r; exact .cut rb right ih
      have e : r = b := by omega
      subst r; exact .cut lr mid ih
    · have e : a = l := by omega
      subst l
      split
      · exact .cut lr mid (.cut rb right ih)
      have e : a = r := by omega
      subst r; exact .cut rb right ih

/-- Derivatives are supplied highest first, ending in the polynomial. -/
inductive Levels (key : Nat → R) (f : R → R) : (R → R) → List (R → R) → Prop
  | last : Levels key f f []
  | next {g h rest} : Link key g h → Levels key f h rest → Levels key f g (h :: rest)

def partitionCuts (key : Nat → R) (a : Nat) : (R → R) → List (R → R) → List Nat → List Nat
  | _, [], cuts => cuts
  | g, h :: rest, cuts => partitionCuts key a h rest (refineCuts (fun i => g (key i)) a cuts)

omit [DecidableLT R] in
theorem partitioned (ord : Ordered key) {g : R → R} {rest : List (R → R)} {cuts : List Nat}
    (chain : Levels key f g rest) (p : Partition key g a cuts b) :
    Partition key f a (partitionCuts key a g rest cuts) b := by
  induction chain generalizing cuts with
  | last => exact p
  | next link _ ih => exact ih (refine_partition ord link p)

/-- The scan replaces the current best only on strict improvement. -/
def scan (g : Nat → R) : Nat → List Nat → Nat
  | best, [] => best
  | best, x :: tail => scan g (if g x < g best then x else best) tail

def Wins (g : Nat → R) (u v : Nat) := g u ≤ g v ∧ (g u = g v → u ≤ v)

omit [DecidableLT R] [DecidableLE R] in
theorem wins_trans {g : Nat → R} {u v w : Nat} (uv : Wins g u v) (vw : Wins g v w) :
    Wins g u w := by unfold Wins at *; grind

/-- For the leftmost tie policy, assume this separately because Ordered allows
repeated coordinates. After the C mapping merges signed zeros, distinct finite
ranks have strictly increasing coordinates. Thus j < b gives a positive-length
real interval. Monotonicity and equal endpoint values force constancy there,
so the polynomial is constant everywhere. A singleton would not suffice. -/
def NoPlateau (key : Nat → R) (f : R → R) :=
  ∀ a b, (∀ x y, key a ≤ x → x ≤ y → y ≤ key b → f y ≤ f x) →
    ∀ j, a ≤ j → j < b → f (key j) = f (key b) → f (key a) = f (key b)

omit [DecidableLT R] [DecidableLE R] in
theorem endpoints (ord : Ordered key) (flat : NoPlateau key f) (p : Piece key f a b)
    {j : Nat} (aj : a ≤ j) (jb : j ≤ b) :
    Wins (fun i => f (key i)) a j ∨ Wins (fun i => f (key i)) b j := by
  unfold Wins
  have xa := ord a j aj
  have xb := ord j b jb
  rcases p with adj | inc | dec
  · have : a = j ∨ b = j := by omega
    grind
  · have := inc (key a) (key j) (by grind) xa xb
    grind
  · have := dec (key j) (key b) xa xb (by grind)
    have := flat a b dec j aj
    grind

omit [DecidableLE R] in
theorem scanned (ord : Ordered key) (flat : NoPlateau key f) {cuts : List Nat}
    (p : Partition key f a cuts b) {best : Nat} (ba : best ≤ a)
    (win : Wins (fun i => f (key i)) best a) :
    let g := fun i => f (key i)
    let w := scan g best cuts
    best ≤ w ∧ w ≤ b ∧ Wins g w best ∧ ∀ j, a ≤ j → j ≤ b → Wins g w j := by
  induction p generalizing best with
  | done =>
    simp only [scan]
    unfold Wins at *
    grind
  | @cut a m b tail am piece _ ih =>
    let g := fun i => f (key i)
    let x := if g m < g best then m else best
    have bounds : best ≤ x ∧ x ≤ m := by unfold x; split <;> omega
    have hb : Wins g x best := by unfold x Wins; split <;> grind
    have hm : Wins g x m := by unfold x Wins; split <;> grind
    obtain ⟨le, hi, hx, all⟩ := ih bounds.2 hm
    have prior := wins_trans hx hb
    refine ⟨Nat.le_trans bounds.1 le, hi, prior, ?_⟩
    intro j aj jb
    by_cases h : m ≤ j
    · exact all j h jb
    rcases endpoints ord flat piece aj (by omega : j ≤ m) with l | r
    · exact wins_trans (wins_trans prior win) l
    exact wins_trans (wins_trans hx hm) r

/-- With the linear (or constant) top level and successive derivative links,
the algorithm returns the leftmost global minimizer over every key in range. -/
theorem correct (ord : Ordered key) (flat : NoPlateau key f)
    {g : R → R} {rest : List (R → R)} (chain : Levels key f g rest)
    (ab : a ≤ b) (top : Mono key g a b) :
    let w := scan (fun i => f (key i)) a (partitionCuts key a g rest [b])
    a ≤ w ∧ w ≤ b ∧ ∀ j, a ≤ j → j ≤ b → Wins (fun i => f (key i)) w j := by
  have p := partitioned ord chain (Partition.cut ab (.inr top) .done)
  obtain ⟨lo, hi, _, all⟩ := scanned ord flat p (Nat.le_refl a) (by unfold Wins; grind)
  exact ⟨lo, hi, all⟩

/-- If the original quartic's real minimizer is on the grid, it wins. -/
theorem repaired_well (ord : Ordered key) (flat : NoPlateau key quartic)
    {g : R → R} {rest : List (R → R)} (chain : Levels key quartic g rest)
    (top : Mono key g a b) {j : Nat} (aj : a ≤ j) (jb : j ≤ b) (one : key j = 1) :
    key (scan (fun i => quartic (key i)) a (partitionCuts key a g rest [b])) = 1 := by
  let w := scan (fun i => quartic (key i)) a (partitionCuts key a g rest [b])
  have bound : quartic (key w) ≤ quartic (key j) :=
    ((correct ord flat chain (Nat.le_trans aj jb) top).2.2 j aj jb).1
  rw [one] at bound
  show key w = 1
  by_cases h : key w = 1
  · exact h
  have := global_well h
  grind

/-- Each strict midpoint step at most halves the ceiling on key distance.
Start at n = 63 for a distance below 2^64. -/
theorem half_bound (n a b : Nat) (ab : a + 1 < b) (h : b - a ≤ 2 ^ (n + 1)) :
    let k := a + (b - a) / 2
    a < k ∧ k < b ∧ k - a ≤ 2 ^ n ∧ b - k ≤ 2 ^ n := by
  rw [Nat.pow_succ] at h
  omega

/-- Bounds for the signed Horner accumulator. Each of the four digit
products is smaller in magnitude than base². The same bound covers every
partial sum by taking the unused products as zero. -/
theorem carry_bound (carry p q s t : Int)
    (hc : -4 * 2^30 ≤ carry ∧ carry ≤ 4 * 2^30)
    (hp : -(2^30 - 1)^2 ≤ p ∧ p ≤ (2^30 - 1)^2)
    (hq : -(2^30 - 1)^2 ≤ q ∧ q ≤ (2^30 - 1)^2)
    (hs : -(2^30 - 1)^2 ≤ s ∧ s ≤ (2^30 - 1)^2)
    (ht : -(2^30 - 1)^2 ≤ t ∧ t ≤ (2^30 - 1)^2) :
    let v := carry + p + q + s + t;
    -(2^63) ≤ v ∧ v < 2^63 ∧ -(4 * 2^60) ≤ v ∧ v ≤ 4 * 2^60 := by
  omega

/-- The nonempty input range after n Horner steps is inside [-38n,38n).
A split factor spans offsets in [-38,34], plus up to two carry digits. -/
theorem span_bound (n first stop : Int) (hn : 0 ≤ n ∧ n ≤ 32)
    (a : -38 * n ≤ first) (b : stop ≤ 38 * n) :
    -38 * (n + 1) ≤ first - 38 ∧ stop + 34 + 2 ≤ 38 * (n + 1) ∧
    0 ≤ first - 38 + 1254 ∧ stop + 34 + 2 + 1254 ≤ 2508 := by
  omega

end PolynomialMin
