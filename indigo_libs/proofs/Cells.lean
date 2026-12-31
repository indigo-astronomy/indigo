import Std

/-! Common cell loops in indigo_raw_utils.c. Histograms are functions of
absolute intensity (chist[v - c_min]) or absolute deviation (dev_hist[d]).
Each histogram increment adds one count for exactly one filtered sample. -/
namespace Cells

def below (xs : List Nat) (v : Nat) := xs.countP (· < v)

def scan (hist : Nat → Nat) (target fallback v cum : Nat) : Nat → Nat
  | 0 => fallback
  | n+1 => if cum + hist v > target then v else scan hist target fallback (v+1) (cum+hist v) n

theorem increment (xs : List Nat) (v : Nat) :
    below xs v + xs.count v = below xs (v+1) := by
  induction xs with
  | nil => simp [below]
  | cons x xs ih =>
    simp only [below, List.countP_cons, List.count_cons, decide_eq_true_eq, beq_iff_eq] at *
    split <;> split <;> split <;> omega

/-- Characterise the first cumulative count exceeding a rank by its
position in any sorted permutation, including inside a run of ties. -/
theorem rank (xs ys : List Nat) (hp : ys.Perm xs) (hs : ys.Pairwise (· ≤ ·))
    (k v : Nat) (hk : k < ys.length) : k < below xs v ↔ ys[k] < v := by
  unfold below
  rw [←hp.countP_eq]
  have ord := List.pairwise_iff_getElem.mp hs
  by_cases lt : ys[k] < v
  · have all : (ys.take (k+1)).countP (· < v) = k+1 := by
      have len : (ys.take (k+1)).length = k+1 := by simp; omega
      refine Eq.trans (List.countP_eq_length.mpr ?_) len
      intro x hx
      obtain ⟨i,hi,rfl⟩ := List.mem_iff_getElem.mp hx
      rw [List.getElem_take, decide_eq_true_eq]
      by_cases h : i = k
      · subst i; exact lt
      · exact Nat.lt_of_le_of_lt (ord i k (by omega) hk (by omega)) lt
    refine iff_of_true ?_ lt
    rw [←List.take_append_drop (k+1) ys, List.countP_append, all]
    omega
  · have none : (ys.drop k).countP (· < v) = 0 := by
      apply List.countP_eq_zero.mpr
      intro x hx
      obtain ⟨i,hi,rfl⟩ := List.mem_iff_getElem.mp hx
      simp only [List.length_drop] at hi
      rw [List.getElem_drop, decide_eq_true_eq]
      cases i with
      | zero => exact lt
      | succ i => have := ord k (k+(i+1)) hk (by omega) (by omega); omega
    refine iff_of_false ?_ lt
    rw [←List.take_append_drop k ys, List.countP_append, none, List.countP_eq_length_filter]
    have := List.length_filter_le (fun x => decide (x < v)) (ys.take k)
    rw [List.length_take] at this
    omega

theorem crossing (xs ys : List Nat) (hp : ys.Perm xs) (hs : ys.Pairwise (· ≤ ·))
    (k fallback : Nat) (hk : k < ys.length) (n v : Nat)
    (lo : v ≤ ys[k]) (hi : ys[k] < v+n) :
    scan xs.count k fallback v (below xs v) n = ys[k] := by
  induction n generalizing v with
  | zero => omega
  | succ n ih =>
    rw [scan, increment]
    have := rank xs ys hp hs k (v+1) hk
    split
    · omega
    · exact ih (v+1) (by omega) (by omega)

theorem median (xs : List Nat) (k lo hi : Nat) (hk : k < xs.length)
    (range : ∀ x ∈ xs, lo ≤ x ∧ x ≤ hi) :
    let ys := xs.mergeSort (fun a b => decide (a ≤ b))
    ys[k]? = some (scan xs.count k lo lo 0 (hi-lo+1)) := by
  let ys := xs.mergeSort (fun a b => decide (a ≤ b))
  have hp : ys.Perm xs := List.mergeSort_perm _ _
  have hs : ys.Pairwise (· ≤ ·) :=
    (List.pairwise_mergeSort (le := fun (a b : Nat) => decide (a ≤ b))
      (by simp; omega) (by simp; omega) xs).imp (by simp)
  have hy : k < ys.length := by rw [hp.length_eq]; exact hk
  have bound := range ys[k] (hp.mem_iff.mp (List.getElem_mem hy))
  have start : below xs lo = 0 := List.countP_eq_zero.mpr (by simp; grind)
  change ys[k]? = _
  rw [List.getElem?_eq_getElem hy, ←crossing xs ys hp hs k lo hy (hi-lo+1) lo bound.1 (by omega), start]

def dist (m v : Nat) := if v > m then v-m else m-v

/-- For a fixed output bucket d, the dev_hist loop adds chist[v]
for each visited v with dist m v = d. -/
def rebin (xs : List Nat) (m d : Nat) : Nat → Nat
  | 0 => 0
  | v+1 => rebin xs m d v + if dist m v = d then xs.count v else 0

theorem partial_bucket (xs : List Nat) (m d endBin : Nat) :
    rebin xs m d endBin = xs.countP (fun x => x < endBin && dist m x == d) := by
  induction endBin with
  | zero => simp [rebin]
  | succ v ih =>
    rw [rebin, ih]
    clear ih
    induction xs with
    | nil => simp
    | cons x xs ih =>
      simp only [List.countP_cons, List.count_cons, Bool.and_eq_true, decide_eq_true_eq, beq_iff_eq] at *
      grind

theorem mad (xs : List Nat) (lo hi m : Nat) (hm : lo ≤ m ∧ m ≤ hi)
    (range : ∀ x ∈ xs, lo ≤ x ∧ x ≤ hi) (h : 0 < xs.length) :
    let deviations := xs.map (dist m)
    (deviations.mergeSort (fun a b => decide (a ≤ b)))[xs.length/2]? =
      some (scan (fun d => rebin xs m d (hi+1)) (xs.length/2) 0 0 0 (hi-lo+1)) := by
  have eq : (fun d => rebin xs m d (hi+1)) = (xs.map (dist m)).count := by
    funext d
    rw [partial_bucket, List.count_eq_countP, List.countP_map]
    apply List.countP_congr
    simp
    grind
  rw [eq]
  apply median _ _ 0 (hi-lo) (by simp; omega)
  simp [dist]
  grind

inductive Path where
  | empty | moments | noSamples | histogram

def branch (size m : Nat) (histOK devOK : Bool) :=
  if size = 0 then Path.empty
  else if !histOK || m < size / 10 || !devOK then Path.moments
  else if m = 0 then Path.noSamples else Path.histogram

theorem filtered (cell : List Nat) (sat x : Nat) :
    x ∈ cell.filter (· < sat) ↔ x ∈ cell ∧ x < sat := by simp

theorem bins {lo hi : Nat} (h : lo ≤ hi) (max : hi ≤ 65535) :
    0 < hi-lo+1 ∧ hi-lo+1 ≤ 65536 := by omega

theorem saturated (size : Nat) (h : 0 < size) :
    branch size 0 true true = (if size < 10 then Path.noSamples else Path.moments) := by
  simp [branch, Nat.ne_of_gt h]
  split <;> split <;> first | rfl | omega

theorem defaults (n lo : Nat) :
    scan (fun _ => 0) 0 lo lo 0 n = lo ∧ scan (fun _ => 0) 0 0 0 0 n = 0 := by
  have all (v fallback : Nat) : scan (fun _ => 0) 0 fallback v 0 n = fallback := by
    induction n generalizing v <;> simp_all [scan]
  exact ⟨all _ _, all _ _⟩

theorem histogram {cell : List Nat} {lo hi sat : Nat}
    (range : ∀ x ∈ cell, lo ≤ x ∧ x ≤ hi)
    (nonempty : 0 < (cell.filter (· < sat)).length) :
    let xs := cell.filter (· < sat)
    let k := xs.length/2
    let m := scan xs.count k lo lo 0 (hi-lo+1)
    let d := scan (fun i => rebin xs m i (hi+1)) k 0 0 0 (hi-lo+1)
    (xs.mergeSort (fun a b => decide (a ≤ b)))[k]? = some m ∧
      ((xs.map (dist m)).mergeSort (fun a b => decide (a ≤ b)))[k]? = some d := by
  let xs := cell.filter (· < sat)
  let k := xs.length/2
  let m := scan xs.count k lo lo 0 (hi-lo+1)
  have bounds : ∀ x ∈ xs, lo ≤ x ∧ x ≤ hi :=
    fun x hx => range x (List.mem_filter.mp hx).1
  have hk : k < xs.length := by unfold k xs; omega
  have result := median xs k lo hi hk bounds
  have chosen : m ∈ xs :=
    (List.mergeSort_perm xs (fun a b => decide (a ≤ b))).mem_iff.mp
      (List.mem_of_getElem? result)
  exact ⟨result, mad xs lo hi m (bounds m chosen) bounds nonempty⟩

theorem fallback (size m : Nat) (histOK devOK : Bool) :
    (branch size m histOK devOK = Path.empty ↔ size = 0) ∧
    (branch size m histOK devOK = Path.moments ↔
      0 < size ∧ (histOK = false ∨ m < size / 10 ∨ devOK = false)) ∧
    (branch size m histOK devOK = Path.histogram ↔
      0 < size ∧ histOK ∧ devOK ∧ size / 10 ≤ m ∧ 0 < m) := by
  unfold branch
  grind

end Cells
