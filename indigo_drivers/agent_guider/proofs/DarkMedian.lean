import Std

/-! dark_select, dark_median, dark_histogram_median and dark_apply.
Functional two-ended partition with equal-pivot exchange and zero-based
rank. Model a C subarray by its contents, not its memory accesses. -/
namespace Guider.DarkMedian

-- Each pass that swaps advances both scans, including an equal pair.
theorem inner (i j a b : Int) (left : i ≤ a) (right : b ≤ j) (swap : a ≤ b) :
    (b-1-(a+1)+1).toNat < (j-i+1).toNat := by omega

-- On a nontrivial interval a pivot occurrence forces at least one exchange.
-- i and j are the final scan pointers. Either retained interval shrinks.
theorem outer (l r i j k : Int) (nontrivial : l < r) (first : l < i ∧ j < r)
    (_bounds : l ≤ k ∧ k ≤ r) :
    (k ≤ j → (j-l).toNat < (r-l).toNat) ∧
    (i ≤ k → (r-i).toNat < (r-l).toNat) := by omega

def ordered (a b : List Nat) : Prop := ∀ x ∈ a, ∀ y ∈ b, x ≤ y

-- Zero-based rank, strong enough to support the subsequent maximum scan
-- of the lower half for an even-sized sample.
def rank (xs : List Nat) (k v : Nat) : Prop :=
  ∃ l r, xs.Perm (l ++ v::r) ∧ l.length = k ∧
    (∀ x ∈ l, x ≤ v) ∧ (∀ x ∈ r, v ≤ x)

theorem left {xs l r : List Nat} {k v : Nat} (perm : xs.Perm (l++r))
    (cross : ordered l r) (sub : rank l k v) : rank xs k v := by
  obtain ⟨a,b,p,n,h,g⟩ := sub
  have vmem : v ∈ l := p.mem_iff.mpr (by simp)
  refine ⟨a,b++r,?_,n,h,?_⟩
  · simpa using perm.trans (p.append_right r)
  · intro x hx
    rcases List.mem_append.mp hx with hb|hr
    · exact g x hb
    · exact cross v vmem x hr

theorem right {xs l r : List Nat} {k v : Nat} (perm : xs.Perm (l++r))
    (cross : ordered l r) (sub : rank r k v) : rank xs (l.length+k) v := by
  obtain ⟨a,b,p,n,h,g⟩ := sub
  have vmem : v ∈ r := p.mem_iff.mpr (by simp)
  refine ⟨l++a,b,?_,by simp [n],?_,g⟩
  · simpa using perm.trans (p.append_left l)
  · intro x hx
    rcases List.mem_append.mp hx with hl|ha
    · exact cross x hl v vmem
    · exact h x ha

theorem pivot {xs l r : List Nat} {v : Nat} (perm : xs.Perm (l++v::r))
    (low : ∀ x ∈ l, x ≤ v) (high : ∀ x ∈ r, v ≤ x) : rank xs l.length v :=
  ⟨l,r,perm,rfl,low,high⟩

theorem adjacent {xs l r : List Nat} {lo hi : Nat} (perm : xs.Perm (l++lo::hi::r))
    (lower : ∀ x ∈ l, x ≤ lo) (pair : lo ≤ hi) (upper : ∀ x ∈ r, hi ≤ x) :
    rank xs l.length lo ∧ rank xs (l.length+1) hi := by
  constructor
  · apply pivot perm lower
    simp only [List.forall_mem_cons]
    exact ⟨pair,fun x h => Nat.le_trans pair (upper x h)⟩
  · refine ⟨l++[lo],r,by simpa using perm,by simp,?_,upper⟩
    simp only [List.forall_mem_append, List.forall_mem_singleton]
    exact ⟨fun x h => Nat.le_trans (lower x h) pair,pair⟩

-- Partition the unscanned interval. The two outer lists contain the
-- values consumed on the left and right, including exchanged endpoints.
structure Split (p : Nat) (xs : List Nat) where
  l : List Nat
  m : List Nat
  r : List Nat
  perm : xs.Perm (l ++ m ++ r)
  low : ∀ x ∈ l, x ≤ p
  high : ∀ x ∈ r, p ≤ x
  gap : m = [] ∨ m = [p]
  smaller : p ∈ xs → l.length < xs.length ∧ r.length < xs.length

variable {p a b : Nat} {xs : List Nat}

def takeLeft (h : a < p) (s : Split p xs) : Split p (a::xs) where
  l := a::s.l
  m := s.m
  r := s.r
  perm := s.perm.cons a
  low := by simp [Nat.le_of_lt h]; exact s.low
  high := s.high
  gap := s.gap
  smaller := by
    intro hp
    have := s.smaller (show p ∈ xs by simp at hp; grind)
    simp; omega

def takeRight (h : p < b) (s : Split p xs) : Split p (xs ++ [b]) where
  l := s.l
  m := s.m
  r := s.r ++ [b]
  perm := by simpa using s.perm.append_right [b]
  low := s.low
  high := by have := s.high; grind
  gap := s.gap
  smaller := by
    intro hp
    have := s.smaller (show p ∈ xs by simp at hp; grind)
    simp; omega

theorem swapEnds (a b : Nat) (xs : List Nat) :
    (a :: (xs ++ [b])).Perm (b :: (xs ++ [a])) := by
  have move (v : Nat) : (xs ++ [v]).Perm (v::xs) := by
    simp
  exact ((move b).cons a).trans ((List.Perm.swap b a xs).trans ((move a).symm.cons b))

def exchange (ha : p ≤ a) (hb : b ≤ p) (s : Split p xs) : Split p (a :: (xs ++ [b])) where
  l := b::s.l
  m := s.m
  r := s.r ++ [a]
  perm := by
    apply (swapEnds a b xs).trans
    simpa using (s.perm.append_right [a]).cons b
  low := by simp [hb]; exact s.low
  high := by have := s.high; grind
  gap := s.gap
  smaller := by
    have := s.perm.length_eq
    simp at *
    omega

-- The two C scans skip values strictly below/above the pivot. Two stopped
-- scans swap even on ties. Crossing at the same element leaves only the
-- pivot in the gap. Taking one end per step makes the inner variant explicit.
def scan (p : Nat) (xs : List Nat) : Split p xs :=
  match xs with
  | [] => ⟨[],[],[],by simp,by simp,by simp,by simp,by simp⟩
  | a::rest =>
    if h : a < p then takeLeft h (scan p rest) else
    match rev : rest.reverse with
    | [] => by
      have empty : rest = [] := by simpa using rev
      subst rest
      by_cases ha : p < a
      · exact takeRight (xs := []) ha ⟨[],[],[],by simp,by simp,by simp,by simp,by simp⟩
      · have : a = p := by omega
        subst a
        exact ⟨[],[p],[],by simp,by simp,by simp,by simp,by simp⟩
    | b::tail => by
      have shape : rest = tail.reverse ++ [b] := by
        simpa using congrArg List.reverse rev
      rw [shape]
      by_cases hb : p < b
      · exact takeRight hb (scan p (a::tail.reverse))
      · exact exchange (Nat.le_of_not_gt h) (Nat.le_of_not_gt hb) (scan p tail.reverse)
termination_by xs.length
decreasing_by all_goals simp_all <;> omega

theorem partitioned (s : Split p xs) :
    ordered s.l (s.m ++ s.r) ∧ ordered (s.l ++ s.m) s.r := by
  have := s.low
  have := s.high
  have := s.gap
  unfold ordered
  grind

-- A proof-carrying selection. Recurse only into the block containing k.
-- The two pointer comparisons in dark_select use absolute indices, so
-- subtract the skipped prefix on the right branch.
def select (xs : List Nat) (k : Nat) (valid : k < xs.length) :
    { v : Nat // rank xs k v } := by
  let idx := (xs.length-1)/2
  have ok : idx < xs.length := by unfold idx; omega
  let s := scan xs[idx] xs
  have small := s.smaller (List.getElem_mem ok)
  have size := s.perm.length_eq
  simp only [List.length_append] at size
  by_cases onLeft : k < s.l.length
  · have sub := select s.l k onLeft
    exact ⟨sub.val,left (by simpa using s.perm) (partitioned s).1 sub.property⟩
  by_cases onRight : (s.l ++ s.m).length ≤ k
  · have inRange : k - (s.l ++ s.m).length < s.r.length := by
      simp only [List.length_append] at *
      omega
    have sub := select s.r (k - (s.l ++ s.m).length) inRange
    exact ⟨sub.val, by simpa only [Nat.add_sub_of_le onRight] using (right s.perm (partitioned s).2 sub.property)⟩
  · have gap := s.gap
    have mid : s.m = [xs[idx]] := by
      rcases gap with empty | one
      · simp [empty] at onRight; omega
      · exact one
    have pos : k = s.l.length := by simp [mid] at onRight; omega
    refine ⟨xs[idx],?_⟩
    rw [pos]
    exact pivot (by simpa [mid] using s.perm) s.low s.high
termination_by xs.length
decreasing_by
  · exact small.1
  · exact small.2

theorem selected (xs : List Nat) (k : Nat) (h : k < xs.length) :
    rank xs k (select xs k h).val := (select xs k h).property

def median (n lo hi : Nat) := if n%2 = 1 then hi else (lo+hi+1)/2

theorem rounding (n a b : Nat) :
    median (2*n+1) a b = b ∧ a+b ≤ 2*median (2*n) a b ∧ 2*median (2*n) a b ≤ a+b+1 := by
  unfold median
  split <;> split <;> omega

-- before and after are the histogram prefix counts on either side of the
-- first bin reaching half the total, so that bin contains the lower median.
theorem histogram (before after n : Nat) (h : 2*before < n) (cross : n ≤ 2*after) :
    before ≤ (n-1)/2 ∧ (n-1)/2 < after := by omega

def neighbours (near far : List Nat) := if near.isEmpty then far else near

theorem fallback (x : Nat) (xs ys : List Nat) :
    neighbours (x::xs) ys = x::xs ∧ neighbours [] ys = ys := by simp [neighbours]

def subtract (sample dark pedestal maximum : Nat) := min maximum (sample+pedestal-dark)

theorem saturation (x d p cap : Nat) :
    subtract x d p cap ≤ cap ∧ (x+p ≤ d → subtract x d p cap = 0) ∧
    (d+cap ≤ x+p → subtract x d p cap = cap) := by unfold subtract; omega

-- After selecting the upper median the C code scans the lower prefix
-- for its maximum. It has exactly the preceding rank, including ties.
theorem lower_rank {l r : List Nat} {hi : Nat} (perm : xs.Perm (l++hi::r))
    (low : ∀ x ∈ l, x ≤ hi) (high : ∀ x ∈ r, hi ≤ x) (ne : l ≠ []) :
    rank xs (l.length-1) (l.max ne) := by
  let lo := l.max ne
  have inside : lo ∈ l := List.max_mem ne
  have toEnd : l.Perm (l.erase lo ++ [lo]) := by
    apply (List.perm_cons_erase inside).trans
    apply List.Perm.symm
    simp
  have both := adjacent (xs := xs) (l := l.erase lo) (r := r) (lo := lo) (hi := hi)
    (by simpa using perm.trans (toEnd.append_right (hi::r)))
    (fun x hx => List.le_max_of_mem (List.mem_of_mem_erase hx)) (low lo inside) high
  rw [List.length_erase_of_mem inside] at both
  exact both.1

-- Accumulate histogram bins from zero. The result gives prefix counts
-- bounding the selected bin and therefore a rank without expanding samples.
def locate (n before : Nat) : List Nat → Nat × Nat
  | [] => (before,before)
  | count::rest =>
    if n ≤ 2*(before+count) then (before,before+count)
    else locate n (before+count) rest

theorem lower_median (n before : Nat) (bins : List Nat) (start : 2*before < n)
    (enough : n ≤ 2*(before+bins.sum)) :
    (locate n before bins).1 ≤ (n-1)/2 ∧ (n-1)/2 < (locate n before bins).2 := by
  induction bins generalizing before with
  | nil => simp at enough; omega
  | cons c cs ih =>
    rw [locate]
    split
    · exact histogram _ _ _ start (by assumption)
    · rw [List.sum_cons] at enough
      exact ih _ (by omega) (by omega)

-- Offsets use the top-left of each square as origin, centre (r,r).
def square (r : Nat) :=
  let axis := List.range (2*r+1)
  (axis.flatMap fun y => axis.map (fun x => (x,y))).filter (fun xy => xy != (r,r))

def good (r : Nat) (inFrame defect : Nat × Nat → Bool) :=
  (square r).filter (fun xy => inFrame xy && !defect xy)

theorem candidates (r : Nat) (inFrame defect : Nat × Nat → Bool) (x : Nat × Nat)
    (h : x ∈ good r inFrame defect) : x ≠ (r,r) ∧ inFrame x ∧ defect x = false := by
  simp only [good,square,List.mem_filter] at h
  simp at h
  grind

theorem capacity (inFrame defect : Nat × Nat → Bool) :
    (good 1 inFrame defect).length ≤ 8 ∧ (good 2 inFrame defect).length ≤ 24 := by
  have tight : (square 1).length = 8 ∧ (square 2).length = 24 := by decide
  unfold good
  exact ⟨Nat.le_trans (List.length_filter_le _ _) (Nat.le_of_eq tight.1),
    Nat.le_trans (List.length_filter_le _ _) (Nat.le_of_eq tight.2)⟩

end Guider.DarkMedian
