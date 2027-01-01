import Std

/-! Circular data_point storage in indigo_gp_guider.c. The capacity is
CIRCULAR_BUFFER_SIZE. A slot holds an arbitrary record, with z the zeroed
record. The caller can subsequently edit any live slot. -/
namespace GPBuffer

abbrev cap := 8192
structure Buffer (α : Type) where
  tail : Nat
  size : Nat
  data : Nat → α

variable {α : Type} (b : Buffer α) (z : α)

def valid := b.tail < cap ∧ b.size ≤ cap
def clear : Buffer α := ⟨0, 0, b.data⟩
def slot (n : Nat) := (b.tail + n) % cap
def read (n : Nat) := b.data (slot b n)
def push : Buffer α :=
  let written := fun i => if i = slot b b.size then z else b.data i
  if b.size < cap then ⟨b.tail, b.size + 1, written⟩
  else ⟨(b.tail + 1) % cap, b.size, written⟩

theorem clear_valid : valid (clear b) ∧ (clear b).size = 0 := by
  simp [clear, valid, cap]

theorem address (h : valid b) (i : Nat) (hi : i ≤ b.size) :
    b.tail + i < 2147483647 ∧ slot b i < cap := by
  unfold valid cap at h
  unfold slot cap
  omega

theorem access (k : Nat) (hk : k = 1 ∨ k = 2) :
    k ≤ b.size ↔ 0 ≤ (b.size : Int) - k ∧ (b.size : Int) - k < b.size := by
  omega

theorem distinct (i j : Nat) (h : i < j) (d : j < i + cap) : slot b i ≠ slot b j := by
  unfold slot cap at *
  omega

theorem push_valid (h : valid b) :
    valid (push b z) ∧ (push b z).size = min cap (b.size + 1) ∧ (push b z).size > 0 := by
  unfold valid cap at h
  unfold valid push cap
  split <;> simp only <;> omega

theorem last_zero (h : valid b) : read (push b z) ((push b z).size - 1) = z := by
  unfold valid cap at h
  unfold read push slot cap
  split <;> simp only [Nat.mod_add_mod] <;> split <;> first | rfl | omega

/-- All older live records retain order. Exactly one is evicted iff full. -/
theorem older (h : valid b) (i : Nat) (hi : i + 1 < (push b z).size) :
    read (push b z) i = read b (if b.size < cap then i else i + 1) := by
  unfold valid cap at h
  unfold push cap at hi
  unfold read push slot cap
  split <;> simp_all only [ite_true, ite_false, Nat.mod_add_mod] <;>
    split <;> first | omega | congr 1 <;> omega

/-- Public reset always pushes an initial control record. -/
theorem reset : valid (push (clear b) z) ∧ (push (clear b) z).size = 1 ∧
    read (push (clear b) z) 0 = z := by
  simp [valid, push, clear, read, slot, cap]

/-- Every accessor used by the GP update loop is inside the live range. -/
theorem update (h : valid b) (enough : 2 ≤ b.size) (i : Nat) (loop : i < b.size-1) :
    i < b.size ∧ b.size-1 < b.size ∧ b.size-2 < b.size ∧
    slot b i < cap ∧ slot b (b.size-1) < cap ∧ slot b (b.size-2) < cap := by
  exact ⟨by omega, by omega, by omega, (address b h i (by omega)).2,
    (address b h _ (by omega)).2, (address b h _ (by omega)).2⟩

end GPBuffer
