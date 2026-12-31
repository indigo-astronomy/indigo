import Std

/-! indigo_guider_hysteresis_response, INDIGO_GUIDER_CORRECTION_MODES.md.
The memory is signed and stores the negated pulse. -/
namespace Guider.Hysteresis

def store (a h m x prev : Rat) :=
  if x.abs < m then 0 else a*((1-h)*x + h*prev)

theorem clears (a h m x prev : Rat) (hmin : x.abs < m) : store a h m x prev = 0 := by
  simp [store, hmin]

theorem bounded (a h m x y B : Rat) (ga : 0 ≤ a ∧ a ≤ 1) (gh : 0 ≤ h ∧ h ≤ 1)
    (hx : -B ≤ x ∧ x ≤ B) (hy : -B ≤ y ∧ y ≤ B) :
    -B ≤ store a h m x y ∧ store a h m x y ≤ B := by
  have h1 : 0 ≤ 1-h := by grind
  have := Rat.mul_le_mul_of_nonneg_left hx.1 h1
  have := Rat.mul_le_mul_of_nonneg_left hx.2 h1
  have := Rat.mul_le_mul_of_nonneg_left hy.1 gh.1
  have := Rat.mul_le_mul_of_nonneg_left hy.2 gh.1
  have := Rat.mul_le_mul_of_nonneg_left (show -B ≤ (1-h)*x+h*y by grind) ga.1
  have := Rat.mul_le_mul_of_nonneg_left (show (1-h)*x+h*y ≤ B by grind) ga.1
  have := Rat.mul_le_mul_of_nonneg_right ga.2 (show 0 ≤ B by grind)
  unfold store
  grind

def run (a h m x y : Rat) : Nat → Rat
  | 0 => y
  | n+1 => store a h m x (run a h m x y n)

-- Constant active input. Exact geometric error, including the first sample.
theorem geometric (a h m x y limit : Rat) (on : m ≤ x.abs)
    (fixed : (1-a*h)*limit = a*(1-h)*x) (n : Nat) :
    run a h m x y n - limit = (a*h)^n * (y-limit) := by
  induction n with
  | zero => simp [run]
  | succ n ih =>
    rw [run, store, ite_eq_right (by grind), Rat.pow_succ]
    grind

-- A reciprocal bound tends to zero even without a real-number library.
theorem decay (q : Rat) (lo : 0 ≤ q) (hi : q < 1) (n : Nat) :
    0 ≤ q^n ∧ (1 + (n : Rat)*(1-q))*q^n ≤ 1 := by
  induction n with
  | zero => simp; grind
  | succ n ih =>
    have := Rat.mul_nonneg ih.1 lo
    have := Rat.mul_nonneg (Rat.mul_nonneg (show 0 ≤ (n : Rat) + 1 by grind)
      (Rat.mul_nonneg (show 0 ≤ 1-q by grind) (show 0 ≤ 1-q by grind))) ih.1
    rw [Rat.pow_succ]
    grind

theorem convergence (a h m x y fixed : Rat) (active : m ≤ x.abs)
    (solution : (1-a*h)*fixed = a*(1-h)*x) (stable : 0 ≤ a*h ∧ a*h < 1)
    (ε : Rat) (pos : 0 < ε) :
    ∃ N : Nat, ∀ n ≥ N, (run a h m x y n - fixed).abs < ε := by
  let q := a*h
  let scale := ε*(1-q)
  let distance := (y-fixed).abs
  have good : 0 < scale := Rat.mul_pos pos (show 0 < 1-q by unfold q; grind)
  refine ⟨(distance/scale).ceil.toNat,?_⟩
  intro n large
  have ceil := Rat.intCast_le_intCast.mpr (Int.toNat_le.mp large)
  rw [Rat.intCast_natCast] at ceil
  have enough := Rat.mul_le_mul_of_nonneg_right
    (Rat.le_trans Rat.le_ceil ceil) (show 0 ≤ scale by grind)
  rw [Rat.div_mul_cancel (by grind)] at enough
  have decayN := decay q stable.1 stable.2 n
  have small := Rat.mul_le_mul_of_nonneg_right enough decayN.1
  have upper := Rat.mul_le_mul_of_nonneg_right decayN.2 (show 0 ≤ ε by grind)
  have strict : distance*q^n < ε := by
    by_cases zero : q^n = 0
    · grind
    · have := Rat.mul_pos (show 0 < q^n by grind) pos
      unfold scale at small
      grind
  rw [geometric a h m x y fixed active solution n]
  change (q^n*(y-fixed)).abs < ε
  have hl : -(y-fixed) ≤ distance := by unfold distance Rat.abs; grind
  have hr : y-fixed ≤ distance := by unfold distance Rat.abs; grind
  have := Rat.mul_le_mul_of_nonneg_right hl decayN.1
  have := Rat.mul_le_mul_of_nonneg_right hr decayN.1
  unfold Rat.abs
  grind

end Guider.Hysteresis
