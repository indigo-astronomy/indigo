import Std

/-! capture_and_process_frame and indigo_guider_pi_response. One image coordinate of
the PI stack, then one projected controller axis. See GUIDING_PI_CONTROLLER_TUNING.md. -/
namespace Guider.PIController

def push (size used : Nat) (σ x : Rat) (history : List Rat) :=
  if x.abs < 5*σ ∨ size > used ∨ size = 1 then (x :: history).take 20 else history

-- C takes count BEFORE increasing stack_size but always sums entry zero.
def average (size used : Nat) (guiding : Bool) (history : List Rat) : Rat :=
  if size = 1 ∨ !guiding then 0 else
    (history.take (max 1 (min size used))).sum / size

theorem startup (n : Nat) (h : 1 < n) (x σ : Rat) :
    average n 0 true (push n 0 σ x []) = x / n := by
  simp [average, push, show n > 0 by omega, show n ≠ 1 by omega]
  grind

theorem reject (n k : Nat) (h : 1 < n) (full : n ≤ k) (x σ : Rat)
    (outlier : 5*σ ≤ x.abs) (xs : List Rat) : push n k σ x xs = xs := by
  unfold push
  grind

def response (p i dt m x avg : Rat) :=
  if x.abs ≥ m then -(p*x + i*avg*dt) else 0

theorem threshold (p i dt x a : Rat) :
    response p i dt x.abs x a = -(p*x) - i*a*dt := by unfold response; grind

theorem deadband (p i dt m x a : Rat) (h : x.abs < m) :
    response p i dt m x a = 0 := by unfold response; grind

theorem noHistory (p i dt x : Rat) (k : Nat) (xs : List Rat) :
    response p i dt 0 x (average 1 k true xs) = -(p*x) := by
  simp [average, response, Rat.abs]
  grind

theorem sum_bounds (xs : List Rat) (B : Rat) (h : ∀ x ∈ xs, -B ≤ x ∧ x ≤ B) :
    -(xs.length*B) ≤ xs.sum ∧ xs.sum ≤ xs.length*B := by
  induction xs with
  | nil => simp
  | cons x xs ih =>
    simp only [List.forall_mem_cons] at h
    have := ih h.2
    rw [List.sum_cons, List.length_cons]
    grind

theorem finite_average (n used : Nat) (xs : List Rat) (guiding : Bool) (B : Rat)
    (size : 0 < n) (hb : 0 ≤ B) (h : ∀ x ∈ xs, -B ≤ x ∧ x ≤ B) :
    -B ≤ average n used guiding xs ∧ average n used guiding xs ≤ B := by
  let ys := xs.take (max 1 (min n used))
  have p := Rat.natCast_pos.mpr size
  have count : (ys.length : Rat) ≤ n := Rat.natCast_le_natCast.mpr (by
    unfold ys; rw [List.length_take]; omega)
  have := Rat.mul_le_mul_of_nonneg_right count hb
  have := sum_bounds ys B (fun x hx => h x (List.mem_of_mem_take hx))
  have div : ys.sum/n*n = ys.sum := Rat.div_mul_cancel (by grind)
  unfold average
  split
  · grind
  · change -B ≤ ys.sum/n ∧ ys.sum/n ≤ B
    exact ⟨Rat.le_of_mul_le_mul_right (by grind) p, Rat.le_of_mul_le_mul_right (by grind) p⟩

-- Ideal unit plant, immediate additive response, no deadband or limiting.
-- If every history error is in [-B,B], so is an average with nonnegative normalized weights.
-- A full history turnover contracts the envelope when q = |1-p| + i*dt < 1.
theorem envelope (p g x a B : Rat) (hg : 0 ≤ g) (hx : -B ≤ x ∧ x ≤ B)
    (ha : -B ≤ a ∧ a ≤ B) :
    let q := (1-p).abs + g;
    -(q*B) ≤ x - (p*x + g*a) ∧ x - (p*x + g*a) ≤ q*B := by
  have := Rat.mul_le_mul_of_nonneg_left ha.1 hg
  have := Rat.mul_le_mul_of_nonneg_left ha.2 hg
  by_cases hp : p ≤ 1
  · have := Rat.mul_le_mul_of_nonneg_left hx.1 (show 0 ≤ 1-p by grind)
    have := Rat.mul_le_mul_of_nonneg_left hx.2 (show 0 ≤ 1-p by grind)
    simp only [Rat.abs_of_nonneg (show 0 ≤ 1-p by grind)]; grind
  · have := Rat.mul_le_mul_of_nonneg_left hx.1 (show 0 ≤ p-1 by grind)
    have := Rat.mul_le_mul_of_nonneg_left hx.2 (show 0 ≤ p-1 by grind)
    have hh : (1-p).abs = p-1 := by unfold Rat.abs; grind
    simp only [hh]; grind

theorem contraction (q B : Rat) (hq : q < 1) (h : 0 < B) : q*B < B := by
  have := Rat.mul_pos (show 0 < 1-q by grind) h
  grind

-- Full, accepted history on one aligned axis. At output index t the
-- existing error is e(t-1). The stack holds the n preceding errors,
-- newest first. Startup supplies the initial n bounded samples.
def ideal (n : Nat) (p g : Rat) (e : Nat → Rat) : Prop :=
  ∀ t, n ≤ t → e t = e (t-1) +
    response p g 1 0 (e (t-1)) (average n n true ((List.range n).map fun i => e (t-1-i)))

def boundedAt (e : Nat → Rat) (t : Nat) (B : Rat) := -B ≤ e t ∧ e t ≤ B

theorem turnover (n base : Nat) (p g B : Rat) (e : Nat → Rat)
    (size : 0 < n) (gain : 0 ≤ g) (nonneg : 0 ≤ B)
    (stable : (1-p).abs + g < 1) (loop : ideal n p g e)
    (seed : ∀ t, base ≤ t → t < base+n → boundedAt e t B) :
    ∀ t, base+n ≤ t → boundedAt e t (((1-p).abs+g)*B) := by
  intro t
  induction t using Nat.strongRecOn with
  | ind t ih =>
    intro late
    have le := Rat.mul_le_mul_of_nonneg_right (show (1-p).abs + g ≤ 1 by grind) nonneg
    have history (k : Nat) (lo : base ≤ k) (hi : k < t) : boundedAt e k B := by
      by_cases first : k < base+n
      · exact seed k lo first
      · have := ih k hi (by omega)
        unfold boundedAt at *
        grind
    have avg := finite_average n n ((List.range n).map fun i => e (t-1-i)) true B size nonneg (by
      intro x hx
      obtain ⟨i,hi,rfl⟩ := List.mem_map.mp hx
      have := List.mem_range.mp hi
      exact history (t-1-i) (by omega) (by omega))
    have step := envelope p g _ _ B gain (history (t-1) (by omega) (by omega)) avg
    unfold boundedAt
    rw [loop t (by omega), response, ite_eq_left (Rat.abs_nonneg (x := e (t-1)))]
    grind

theorem stability (n k : Nat) (p g B : Rat) (e : Nat → Rat)
    (size : 0 < n) (gain : 0 ≤ g) (nonneg : 0 ≤ B)
    (stable : (1-p).abs + g < 1) (loop : ideal n p g e)
    (seed : ∀ t, t < n → boundedAt e t B) :
    ∀ t, k*n ≤ t → t < k*n+n → boundedAt e t (((1-p).abs+g)^k*B) := by
  induction k with
  | zero => simpa using fun t (_ : 0 ≤ t) => seed t
  | succ k ih =>
    have pow (j : Nat) : 0 ≤ ((1-p).abs+g)^j := by
      induction j with
      | zero => simp; grind
      | succ j h =>
        rw [Rat.pow_succ]
        exact Rat.mul_nonneg h (by have := Rat.abs_nonneg (x := 1-p); grind)
    intro t ht _
    rw [Nat.succ_mul] at ht
    have := turnover n (k*n) p g _ e size gain (Rat.mul_nonneg (pow k) nonneg) stable loop ih t ht
    rw [Rat.pow_succ]
    unfold boundedAt at *
    grind

end Guider.PIController
