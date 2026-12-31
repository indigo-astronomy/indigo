import Std

/-!
# Quad hash and bucket addressing (doc/PLATESOLVER.md)

`indigo_solver_quad_hash` and `_components` in indigo_solver_utils.c use
disjoint 16-bit lanes. Model shifts/OR as base-65536 arithmetic and int16
as two's complement. `catalog_finish` in indigo_solver.c sorts the parallel
arrays by hash, histograms the first two lanes, and adds prefix sums.
For a mapped file the same consistency must be supplied by the index.
-/

namespace Platesolver.Buckets

structure Code where
  x : Int
  y : Int
  u : Int
  v : Int
  deriving DecidableEq

def clamp (a : Code) : Code :=
  ⟨max 0 (min 1000 a.x), max 0 (min 1000 a.y), max 0 (min 1000 a.u),
   max (-1000) (min 1000 a.v)⟩

def pack (a : Code) : Int :=
  let b := clamp a
  ((b.x * 65536 + b.y) * 65536 + b.u) * 65536 + b.v % 65536

def signed (n : Int) := (n + 32768) % 65536 - 32768

def unpack (n : Int) : Code :=
  ⟨signed (n / 281474976710656), signed (n / 4294967296), signed (n / 65536), signed n⟩

theorem roundtrip (a : Code) : 0 ≤ pack a ∧ pack a < 18446744073709551616 ∧
    unpack (pack a) = clamp a := by
  simp only [unpack, pack, signed, clamp, Code.mk.injEq]
  omega

def valid (x y : Int) := 0 ≤ x ∧ x ≤ 1000 ∧ 0 ≤ y ∧ y ≤ 1000
def key (x y : Int) := x * 1001 + y

theorem bucket_bound (a : Code) :
    0 ≤ key (clamp a).x (clamp a).y ∧ key (clamp a).x (clamp a).y < 1002001 := by
  simp only [key, clamp]
  omega

theorem sorted_key (a b : Code) (h : pack a ≤ pack b) :
    key (clamp a).x (clamp a).y ≤ key (clamp b).x (clamp b).y := by
  have hy (q : Code) : 0 ≤ (clamp q).y ∧ (clamp q).y ≤ 1000 := by simp [clamp]; omega
  have ha := hy a
  have hb := hy b
  have hu : 0 ≤ (clamp a).u ∧ (clamp b).u ≤ 1000 := by simp [clamp]; omega
  simp only [pack] at h
  unfold key
  omega

structure Entry where
  code : Code
  refs : Fin 4 → Nat

def bucket (e : Entry) := key e.code.x e.code.y

def start (k : Int) (xs : List Entry) := xs.countP fun e => decide (bucket e < k)

theorem initial (xs : List Entry) (h : ∀ e ∈ xs, 0 ≤ bucket e) : start 0 xs = 0 := by
  rw [start, List.countP_eq_zero]
  grind

theorem terminal (xs : List Entry) (h : ∀ e ∈ xs, bucket e < 1002001) :
    start 1002001 xs = xs.length := by
  rw [start, List.countP_eq_length]
  grind

theorem prefix_sum (xs : List Entry) (k : Int) :
    start (k+1) xs = start k xs + xs.countP (fun e => bucket e == k) := by
  unfold start
  induction xs with
  | nil => simp
  | cons e xs ih =>
    simp only [List.countP_cons, decide_eq_true_eq, beq_iff_eq]
    grind

theorem bounds (xs : List Entry) (k : Int) :
    start k xs ≤ start (k+1) xs ∧ start (k+1) xs ≤ xs.length := by
  exact ⟨by rw [prefix_sum]; omega, List.countP_le_length⟩

-- A particular occurrence, including duplicate hashes. The partition
-- inequalities follow from the sorted keys on the two sides of that row.
theorem cut (left right : List Entry) (e : Entry) (k : Int)
    (lo : ∀ a ∈ left, bucket a ≤ bucket e) (hi : ∀ b ∈ right, bucket e ≤ bucket b) :
    start k (left ++ e :: right) ≤ left.length ↔ k ≤ bucket e := by
  unfold start
  rw [List.countP_append, List.countP_cons]
  by_cases h : k ≤ bucket e
  · have zero : right.countP (fun a => decide (bucket a < k)) = 0 := by
      rw [List.countP_eq_zero]
      grind
    have := List.countP_le_length (l := left) (p := fun a => decide (bucket a < k))
    simp [zero, h, show ¬ bucket e < k by omega, this]
  · have all : left.countP (fun a => decide (bucket a < k)) = left.length := by
      rw [List.countP_eq_length]
      grind
    simp [all, h, show bucket e < k by omega]

def close (x y : Int) := x - 1 ≤ y ∧ y ≤ x + 1
def allowed (n : Nat) (mask : Nat → Bool) (e : Entry) :=
  ∀ i, e.refs i < n ∧ mask (e.refs i) = true

-- `indigo_solver_match_quads` before voting, with mask = const true for NULL.
def visits (q : Code) (xs : List Entry) (j : Nat) (x y : Int) :=
  close q.x x ∧ close q.y y ∧ valid x y ∧
  start (key x y) xs ≤ j ∧ j < start (key x y + 1) xs

theorem membership (q : Code) (left right : List Entry) (e : Entry) (x y : Int)
    (lo : ∀ a ∈ left, bucket a ≤ bucket e) (hi : ∀ b ∈ right, bucket e ≤ bucket b)
    (v : valid e.code.x e.code.y) :
    visits q (left ++ e :: right) left.length x y ↔
      x = e.code.x ∧ y = e.code.y ∧ close q.x x ∧ close q.y y := by
  unfold visits
  rw [cut left right e _ lo hi, ← Nat.not_le, cut left right e _ lo hi]
  unfold bucket key valid at *
  constructor
  · rintro ⟨cx, cy, range, lower, upper⟩
    exact ⟨by omega, by omega, cx, cy⟩
  · rintro ⟨rfl, rfl, cx, cy⟩
    exact ⟨cx, cy, v, by omega, by omega⟩

theorem exhaustive (q : Code) (left right : List Entry) (e : Entry)
    (lo : ∀ a ∈ left, bucket a ≤ bucket e) (hi : ∀ b ∈ right, bucket e ≤ bucket b)
    (v : valid e.code.x e.code.y) (n : Nat) (mask : Nat → Bool) :
    ((∃ x y, visits q (left ++ e :: right) left.length x y) ∧
      close q.u e.code.u ∧ close q.v e.code.v ∧ allowed n mask e) ↔
    (close q.x e.code.x ∧ close q.y e.code.y ∧ close q.u e.code.u ∧
      close q.v e.code.v ∧ allowed n mask e) := by
  simp only [membership q left right e _ _ lo hi v]
  grind

-- Take the prefix in image, x, y, catalogue order. An observed abort
-- discards the result even if the buffer already contains entries.
def collected (abort : Bool) (cap : Nat) (hits : List (Nat × Nat)) :=
  if abort then [] else hits.take cap

theorem complete {cap : Nat} {hits : List (Nat × Nat)} (h : hits.length ≤ cap) :
    collected false cap hits = hits := by simp [collected, List.take_of_length_le h]

theorem limited (abort : Bool) (cap : Nat) (hits : List (Nat × Nat)) :
    (collected abort cap hits).length = if abort then 0 else min cap hits.length := by
  cases abort <;> simp [collected]

end Platesolver.Buckets
