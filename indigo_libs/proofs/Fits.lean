import Std

/-! Successful raw_fits_append and indigo_raw_to_fits paths. All size
arithmetic is unsigned after the signed-size prechecks. Assume SIZE_MAX
at least 2^32-1. RAW1, RAW2, RAW3, RAW6 instantiate (components,bytes)
with (1,1), (1,2), (3,1), (3,2) respectively. -/
namespace Fits

abbrev limit := 2147483647

theorem payload {w h c b available : Nat} (hh : h > 0) (hc : c > 0) (hb : b > 0)
    (guard : w ≤ available / h / c / b) :
    w * h ≤ w * h * c ∧ w * h * c ≤ w * h * c * b ∧ w * h * c * b ≤ available := by
  rw [Nat.le_div_iff_mul_le hb, Nat.le_div_iff_mul_le hc, Nat.le_div_iff_mul_le hh] at guard
  exact ⟨Nat.le_mul_of_pos_right _ hc, Nat.le_mul_of_pos_right _ hb, by grind⟩

/-- Apply first with stride components to (pixel,component) then with
stride pixel_count to (component,pixel), then with byte stride to either. -/
theorem encode {p c i j : Nat} (hi : i < p) (hj : j < c) :
    i * c + j < p * c ∧ (i * c + j) / c = i ∧ (i * c + j) % c = j := by
  have bound := Nat.mul_le_mul_right c hi
  rw [Nat.succ_mul] at bound
  rw [Nat.mul_comm i c, Nat.mul_add_div (by omega : c > 0), Nat.div_eq_of_lt hj,
    Nat.mul_add_mod, Nat.mod_eq_of_lt hj, Nat.mul_comm c i]
  omega

theorem decode {p c k : Nat} (hc : c > 0) (hk : k < p * c) :
    k / c < p ∧ k % c < c ∧ k / c * c + k % c = k := by
  exact ⟨(Nat.div_lt_iff_lt_mul hc).mpr hk, Nat.mod_lt _ hc, Nat.div_add_mod k c |>
    fun h => by rw [Nat.mul_comm]; exact h⟩

def planar (p c k : Nat) := k % c * p + k / c

theorem bijection {p c k : Nat} (hc : c > 0) (hk : k < p * c) :
    planar p c k < p * c ∧ planar c p (planar p c k) = k := by
  obtain ⟨hi, hj, h⟩ := decode hc hk
  obtain ⟨bound, div, mod⟩ := encode hj hi
  unfold planar
  rw [div, mod, h, Nat.mul_comm p c]
  exact ⟨bound, rfl⟩

/-- The XOR changes the unsigned sample to the two's-complement
representation of sample - BZERO. Store the high byte first. -/
theorem bytes (u : BitVec 16) :
    let v := u ^^^ 0x8000
    (v >>> 8).toNat < 256 ∧ (v &&& 0xff).toNat < 256 ∧
    (v >>> 8).toNat * 256 + (v &&& 0xff).toNat = v.toNat := by
  let v := u ^^^ 0x8000
  have h := v.isLt
  have low : (v &&& 0xff).toNat = v.toNat % 256 := by
    rw [BitVec.toNat_and]
    exact Nat.and_two_pow_sub_one_eq_mod v.toNat 8
  have high : (v >>> 8).toNat = v.toNat / 256 := by
    rw [BitVec.toNat_ushiftRight, Nat.shiftRight_eq_div_pow]
  dsimp only
  rw [low,high]
  unfold v at *
  omega

theorem signed (u : BitVec 16) : (u ^^^ 0x8000).toInt + 32768 = (u.toNat : Int) := by
  have h := u.isLt
  have low := Nat.xor_mod_two_pow (a := u.toNat) (b := 32768) (n := 15)
  have high := Nat.xor_div_two_pow (a := u.toNat) (b := 32768) (n := 15)
  simp at low high
  rw [BitVec.toInt_eq_msb_cond, BitVec.msb_eq_decide, BitVec.toNat_xor]
  simp
  by_cases hx : u.toNat < 32768
  · rw [show u.toNat / 32768 = 0 by omega] at high
    simp at high
    omega
  · rw [show u.toNat / 32768 = 1 by omega] at high
    simp at high
    omega

def padded (n : Nat) := n + (2880 - n % 2880) % 2880

theorem output {n header : Nat} (hn : n ≤ limit) (hh : header ≤ limit)
    (align : header % 2880 = 0) (guard : padded n ≤ limit - header) :
    n ≤ padded n ∧ padded n < n + 2880 ∧ padded n ≤ 4294967295 ∧
    header + padded n ≤ limit ∧ (header + padded n) % 2880 = 0 := by
  unfold padded limit at *
  omega

def grow (used size : Nat) := if used = size then size + 2880 else size

/-- Every successful append fits its entire slot. The initial (0,0)
satisfies the invariants and the new pair can be used again. -/
theorem append {used size len : Nat} (hu : used % 80 = 0) (hs : size % 2880 = 0)
    (room : used ≤ size) (bound : size ≤ limit) (hlen : len ≤ 80)
    (guard : used = size → size ≤ limit - 2880) :
    used + len ≤ used + 80 ∧ used + 80 ≤ grow used size ∧
    (used + 80) % 80 = 0 ∧ grow used size % 2880 = 0 ∧ grow used size ≤ limit := by
  unfold grow limit at *
  split <;> omega

theorem card (data : List UInt8) (h : data.length ≤ 80) :
    let slot := data ++ List.replicate (80 - data.length) (32 : UInt8)
    slot.length = 80 ∧ slot.take data.length = data ∧
      ∀ x ∈ slot.drop data.length, x = 32 := by
  simp
  grind

/-- Each string character needs one or two output bytes and the working
array must retain a final terminator. The FITS card needs two delimiters. -/
theorem escaped {used : Nat} (quote : Bool)
    (guard : used + 1 + (if quote then 1 else 0) ≤ 68) :
    let next := used + 1 + (if quote then 1 else 0)
    used < next ∧ (quote → used+1 < next) ∧ next < 69 ∧ 10+2+next ≤ 80 := by
  split at guard <;> simp_all <;> omega

/-- Successful field consumption never passes the supplied extent. The
next field has strictly fewer bytes remaining, even for an empty comment. -/
theorem extension {start equals value after separator stop : Nat}
    (name : start < equals) (prefixValue : equals < value)
    (present : value < after) (size : after-value ≤ 70)
    (parsed : after ≤ separator) (terminated : separator < stop) :
    value + (after-value) ≤ stop ∧ 10 + (after-value) ≤ 80 ∧
    separator+1 ≤ stop ∧ stop-(separator+1) < stop-start := by omega

end Fits
