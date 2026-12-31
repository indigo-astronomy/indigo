import Std

/-! _fft, fft and ifft in indigo_raw_utils.c. Each call is represented
by its output as a function of frequency. The two recursive calls range
over the even and odd substreams in the temporary array. -/
namespace FFT
open Lean.Grind
variable {R : Type} [CommRing R]

/-- At depth d the length is 2^(d+1). For complex numbers use
W(d,k) = cos(2πk/N) - i sin(2πk/N). These are just the value at zero,
the half-turn, double-angle and full-turn identities. -/
def len : Nat → Nat
  | 0 => 2
  | d+1 => 2 * len d

theorem power (d : Nat) : len d = 2^(d+1) := by
  induction d with
  | zero => rfl
  | succ d ih => rw [len,ih,Nat.pow_succ _ (d+1),Nat.mul_comm]

structure Roots (R : Type) [CommRing R] where
  w : Nat → Nat → R
  zero : ∀ d, w d 0 = 1
  base : w 0 1 = -1
  half : ∀ d k, w (d+1) (k+len d) = -w (d+1) k
  double : ∀ d k, w (d+1) k * w (d+1) k = w d k
  turn : ∀ d k, k ≤ len d → w d k * w d (len d - k) = 1

def sum (f : Nat → R) : Nat → R
  | 0 => 0
  | n+1 => sum f n + f n

def direct (x : Nat → R) (z : R) (n : Nat) := sum (fun j => x j * z^j) n

def even (x : Nat → R) (j : Nat) := x (2*j)
def odd (x : Nat → R) (j : Nat) := x (2*j+1)

theorem twice (z : R) (j : Nat) : z^(2*j) = (z*z)^j := by
  induction j with
  | zero => simp [Semiring.pow_zero]
  | succ j ih =>
    rw [Nat.mul_succ, Semiring.pow_succ, Semiring.pow_succ, ih, Semiring.pow_succ]
    grind

theorem split_sum (x : Nat → R) (z : R) (n : Nat) :
    direct x z (2*n) = direct (even x) (z*z) n + z * direct (odd x) (z*z) n := by
  unfold direct
  induction n with
  | zero => simp [sum]; grind
  | succ n ih =>
    rw [Nat.mul_succ, sum, sum, ih, sum, sum, Semiring.pow_succ, twice]
    unfold even odd
    grind

variable (w : Roots R)

def fft : Nat → (Nat → R) → Nat → R
  | 0, x, k => if k = 0 then x 0 + x 1 else x 0 - x 1
  | d+1, x, k =>
    let j := if k < len d then k else k - len d
    let a := fft d (even x) j
    let b := w.w (d+1) j * fft d (odd x) j
    if k < len d then a + b else a - b

theorem dft (d : Nat) (x : Nat → R) (k : Nat) (hk : k < len d) :
    fft w d x k = direct x (w.w d k) (len d) := by
  induction d generalizing x k with
  | zero =>
    have cases : k = 0 ∨ k = 1 := by rw [len] at hk; omega
    rcases cases with rfl | rfl <;>
      simp [fft, direct, len, sum, w.zero, w.base, Semiring.pow_succ, Semiring.pow_zero] <;> grind
  | succ d ih =>
    rw [len] at hk
    by_cases h : k < len d
    · simp only [fft,h,ite_true,ih _ _ h,len,split_sum,w.double]
    · let j := k - len d
      have hj : j < len d := by unfold j; omega
      have eq : k = j + len d := by unfold j; omega
      simp only [fft,h,ite_false,len,split_sum]
      rw [ih (even x) j hj, ih (odd x) j hj]
      rw [show w.w (d+1) k = -w.w (d+1) j by rw [eq, w.half],
        show (-w.w (d+1) j)*(-w.w (d+1) j) = w.w d j by have := w.double d j; grind]
      grind

/-- Two fixed frequencies, followed by the disjoint i,N-i exchanges. -/
def reverseBin (n k : Nat) := if k = 0 ∨ k = n/2 then k else n-k

theorem reversal (m k : Nat) (h : k < 2*m) :
    let j := reverseBin (2*m) k
    j < 2*m ∧ reverseBin (2*m) j = k ∧
    (k = 0 ∨ k = m ∨ ∃ i, 1 ≤ i ∧ i < m ∧
        ((k = i ∧ j = 2*m-i) ∨ (k = 2*m-i ∧ j = i))) := by
  simp only [reverseBin,Nat.mul_div_cancel_left _ (by decide : 0 < 2)]
  by_cases a : k < m
  · refine ⟨by grind,by grind,?_⟩
    by_cases b : k = 0
    · exact .inl b
    · exact .inr (.inr ⟨k,by grind⟩)
  · refine ⟨by grind,by grind,?_⟩
    by_cases b : k = m
    · exact .inr (.inl b)
    · exact .inr (.inr ⟨2*m-k,by grind⟩)

def ifft (d : Nat) (scale : R) (x : Nat → R) (k : Nat) :=
  fft w d x (reverseBin (len d) k) * scale

attribute [local instance] Semiring.natCast

theorem normalized (d : Nat) (scale : R) (hscale : scale * (len d : R) = 1)
    (x : Nat → R) (k : Nat) (hk : k < len d) :
    let z := w.w d (reverseBin (len d) k)
    w.w d k * z = 1 ∧ ifft w d scale x k = direct x z (len d) * scale ∧
      ifft w d scale x k * (len d : R) = direct x z (len d) := by
  have evenN : len d = 2 * (len d/2) := by cases d <;> rw [len] <;> omega
  have bound : reverseBin (len d) k < len d := by unfold reverseBin; grind
  have inv : w.w d k * w.w d (reverseBin (len d) k) = 1 := by
    by_cases h : k = 0
    · simp [reverseBin,h,w.zero]; grind
    · rw [show reverseBin (len d) k = len d - k by unfold reverseBin; grind]
      exact w.turn d k (by omega)
  unfold ifft
  rw [dft w d x _ bound]
  exact ⟨inv,rfl,by grind⟩


/-- k00,k01 cover the two halves, and k10,k11 cover the two parities. -/
theorem indices (m k : Nat) (hk : k < m) :
    k+m < 2*m ∧ 2*k < 2*m ∧ 2*k+1 < 2*m := by omega

theorem coverage (m i : Nat) (hi : i < 2*m) :
    (∃ k, k < m ∧ (i = k ∨ i = k+m)) ∧ (∃ k, k < m ∧ (i = 2*k ∨ i = 2*k+1)) := by
  refine ⟨?_,⟨i/2, by omega⟩⟩
  by_cases h : i < m
  · exact ⟨i, h, Or.inl rfl⟩
  · exact ⟨i-m, by omega⟩

theorem unique (m i j : Nat) (hi : i < m) :
    i ≠ j+m ∧ 2*i ≠ 2*j+1 ∧ (i+m = j+m → i=j) ∧ (2*i+1 = 2*j+1 → i=j) := by omega

def layout (n offset stride total : Nat) :=
  offset < stride ∧ n * stride = total

theorem descend (m offset stride total : Nat) (h : layout (2*m) offset stride total) :
    layout m offset (2*stride) total ∧ layout m (offset+stride) (2*stride) total ∧
    ∀ k, offset+(2*k)*stride = offset+k*(2*stride) ∧
      offset+(2*k+1)*stride = (offset+stride)+k*(2*stride) ∧
      offset+(k+m)*stride = offset+k*stride+m*stride := by
  unfold layout at *
  grind

theorem address (n offset stride total k : Nat) (h : layout n offset stride total) (hk : k < n) :
    offset+k*stride < total := by
  have := Nat.mul_le_mul_right stride hk
  rw [Nat.succ_mul] at this
  unfold layout at h
  omega

theorem injective (offset stride i j : Nat) (pos : 0 < stride)
    (eq : offset+i*stride = offset+j*stride) : i = j :=
  Nat.eq_of_mul_eq_mul_right pos (Nat.add_left_cancel eq)

end FFT
