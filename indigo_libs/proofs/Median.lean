import Std

/-! uint16_median in indigo_raw_utils.c. Nat values include all uint16_t
samples. Use half-open [l,r), [i,j) with j the C variable j + 1.
The recursion measures and proofs are erased on evaluation. -/
namespace Median

abbrev A := Array Nat
def val (a : A) (i : Nat) := a[i]?.getD 0

theorem read (a : A) {i : Nat} (h : i < a.size) : val a i = a[i] := by
  simp [val, h]

def Cut (a : A) (c : Nat) :=
  ∀ x y, x < c → c ≤ y → y < a.size → val a x ≤ val a y

theorem swapped {a : A} {i j : Nat} (hi : i < a.size) (hj : j < a.size)
    (x : Nat) (hx : x < a.size) :
    val (a.swap i j hi hj) x = val a (if x = i then j else if x = j then i else x) := by
  rw [read _ (by simpa using hx), Array.getElem_swap]
  split <;> try split
  all_goals simp [read, hi, hj, hx]

theorem keep {a : A} {i j c : Nat} (hi : i < a.size) (hj : j < a.size)
    (h : Cut a c) (same : (i < c ↔ j < c)) : Cut (a.swap i j hi hj) c := by
  intro x y hx hy hb
  simp only [Array.size_swap] at hb
  rw [swapped hi hj x (by omega), swapped hi hj y hb]
  apply h <;> split <;> try split
  all_goals omega

/-- Neither inner scan checks for crossing. Both need an in-range stop. -/
def up (a : A) (p i s : Nat) (si : i ≤ s) (sb : s < a.size) (stop : p ≤ val a s) :
    {u : Nat // i ≤ u ∧ u ≤ s ∧ p ≤ val a u ∧ ∀ x, i ≤ x → x < u → val a x < p} :=
  if ht : val a i < p then
    have lt : i < s := by grind
    let ⟨u, hu⟩ := up a p (i+1) s lt sb stop
    ⟨u, by grind⟩
  else ⟨i, by grind⟩
termination_by s - i

def down (a : A) (p j t : Nat) (tj : t < j) (jb : j ≤ a.size) (stop : val a t ≤ p) :
    {v : Nat // t < v ∧ v ≤ j ∧ val a (v-1) ≤ p ∧ ∀ x, v ≤ x → x < j → p < val a x} :=
  if ht : p < val a (j-1) then
    have lt : t < j-1 := by grind
    let ⟨v, hv⟩ := down a p (j-1) t lt (by omega) stop
    ⟨v, by grind⟩
  else ⟨j, by grind⟩
termination_by j

structure Inv (a : A) (p l r i j : Nat) : Prop where
  left : Cut a l
  right : Cut a r
  low : ∀ x, x < i → val a x ≤ p
  high : ∀ x, j ≤ x → x < a.size → p ≤ val a x
  bounds : l ≤ i ∧ i ≤ r ∧ l ≤ j ∧ j ≤ r ∧ r ≤ a.size
  sentinels : (l < i ∧ j < r) ∨ (i = l ∧ j = r ∧ i ≤ l + (r-1-l)/2 ∧ l + (r-1-l)/2 < j ∧ val a (l + (r-1-l)/2) = p)

structure Result where
  data : A
  i : Nat
  j : Nat

def Done (a : A) (p l r : Nat) (b : Result) :=
  b.data.Perm a ∧ Inv b.data p l r b.i b.j ∧ b.j ≤ b.i ∧ b.j < r ∧ l < b.i

def partition (a : A) (p l r i j : Nat) (h : Inv a p l r i j) :
    {b : Result // Done a p l r b} := by
  have ⟨cl, cr, low, high, bounds, sent⟩ := h
  by_cases loop : i < j
  · let m := l + (r-1-l)/2
    let s := if j < r then j else m
    let t := if l < i then i-1 else m
    have hs : i ≤ s ∧ s < r ∧ l ≤ t ∧ t < j ∧ p ≤ val a s ∧ val a t ≤ p ∧
        (l < i ∧ j < r ∨ s = t) := by
      unfold s t
      dsimp [m] at *
      split <;> split <;> grind
    let ⟨u, hu⟩ := up a p i s hs.1 (by omega) hs.2.2.2.2.1
    let ⟨v, hv⟩ := down a p j t hs.2.2.2.1 (by omega) hs.2.2.2.2.2.1
    have lo : ∀ x, x < u → val a x ≤ p := by grind
    have hi : ∀ x, v ≤ x → x < a.size → p ≤ val a x := by grind
    by_cases swap : u < v
    · have h₁ : u < a.size := by omega
      have h₂ : v-1 < a.size := by omega
      let b := a.swap u (v-1) h₁ h₂
      have hb : b.size = a.size := Array.size_swap
      have next : Inv b p l r (u+1) (v-1) := by
        refine ⟨keep h₁ h₂ cl (by omega), keep h₁ h₂ cr (by omega), ?_, ?_, by omega, .inl (by omega)⟩
        · intro x hx
          rw [swapped h₁ h₂ x (by omega)]
          split <;> try split
          all_goals grind
        · intro x hx hx'
          rw [swapped h₁ h₂ x (by omega)]
          split <;> try split
          all_goals grind
      let ⟨c, hc⟩ := partition b p l r (u+1) (v-1) next
      exact ⟨c, hc.1.trans (Array.swap_perm h₁ h₂), hc.2⟩
    · exact ⟨⟨a,u,v⟩, Array.Perm.refl _, ⟨cl, cr, lo, hi, by dsimp; omega, .inl (by dsimp; omega)⟩, by dsimp; omega⟩
  · exact ⟨⟨a,i,j⟩, Array.Perm.refl _, h, by grind⟩
termination_by j - i
decreasing_by omega

def selected (a : A) (k : Nat) :=
  k < a.size ∧ (∀ x, x < k → val a x ≤ val a k) ∧ (∀ y, k < y → y < a.size → val a k ≤ val a y)

def select (a : A) (k l r : Nat) (hl : l ≤ k) (hr : k < r) (ha : r ≤ a.size)
    (cl : Cut a l) (cr : Cut a r) : {b : A // b.Perm a ∧ selected b k} := by
  by_cases loop : l+1 < r
  · let m := l + (r-1-l)/2
    have mid : l ≤ m ∧ m < r := by unfold m; omega
    let p := val a m
    have start : Inv a p l r l r :=
      ⟨cl, cr, fun x hx => cl x m hx mid.1 (by omega), fun x hx hx' => cr m x mid.2 hx hx',
       by omega, .inr ⟨rfl, rfl, mid.1, mid.2, rfl⟩⟩
    let ⟨b, hb⟩ := partition a p l r l r start
    have ⟨perm, ⟨bl,br,lo,hi,bounds,_⟩, cross, lt, gt⟩ := hb
    by_cases left : k < b.j
    · have cj : Cut b.data b.j := fun x y hx hy hy' =>
        Nat.le_trans (lo x (by omega)) (hi y hy hy')
      let ⟨c,hc⟩ := select b.data k l b.j hl left (by omega) bl cj
      exact ⟨c, hc.1.trans perm, hc.2⟩
    by_cases right : b.i ≤ k
    · have ci : Cut b.data b.i := fun x y hx hy hy' =>
        Nat.le_trans (lo x hx) (hi y (by omega) hy')
      let ⟨c,hc⟩ := select b.data k b.i r right hr (by omega) ci br
      exact ⟨c, hc.1.trans perm, hc.2⟩
    exact ⟨b.data, perm, by omega,
      fun x hx => Nat.le_trans (lo x (by omega)) (hi k (by omega) (by omega)),
      fun y hy hy' => Nat.le_trans (lo k (by omega)) (hi y (by omega) hy')⟩
  · exact ⟨a, Array.Perm.refl _, by omega, fun x hx => cl x k (by omega) hl (by omega),
      fun y hy hy' => cr k y hr (by omega) hy'⟩
termination_by r-l
decreasing_by all_goals omega

def median (a : A) (h : 0 < a.size) :=
  select a (a.size/2) 0 a.size (by omega) (by omega) (by omega)
    (fun _ _ _ _ _ => by omega) (fun _ _ _ _ _ => by omega)

def sort (l : List Nat) := l.mergeSort (fun a b => decide (a ≤ b))

theorem sorted (l : List Nat) : (sort l).Pairwise (· ≤ ·) :=
  (List.pairwise_mergeSort (le := fun (a b : Nat) => decide (a ≤ b))
    (by simp; omega) (by simp; omega) l).imp (by simp)

theorem reorders (l : List Nat) : (sort l).Perm l := List.mergeSort_perm _ _

theorem correct (a : A) (h : 0 < a.size) :
    let k := a.size / 2
    let b := (median a h).val
    b.toList.Perm a.toList ∧ (sort a.toList)[k]? = some (val b k) := by
  let k := a.size / 2
  let b := (median a h).val
  obtain ⟨perm,hk,lo,hi⟩ : b.Perm a ∧ selected b k := (median a h).property
  refine ⟨perm.toList, ?_⟩
  let l := b.toList.take k
  let r := b.toList.drop (k+1)
  have size : k < b.toList.length := by simpa using hk
  have split : l ++ val b k :: r = b.toList := by
    have e := List.take_append_drop k b.toList
    rw [List.drop_eq_getElem_cons size, Array.getElem_toList, ←read b hk] at e
    exact e
  have lower : ∀ x ∈ sort l, x ≤ val b k := by
    intro x hx
    obtain ⟨i, h', rfl⟩ := List.mem_iff_getElem.mp ((reorders l).mem_iff.mp hx)
    simp only [l, List.length_take, Array.length_toList] at h'
    unfold l
    rw [List.getElem_take, Array.getElem_toList, ←read b (by omega : i < b.size)]
    exact lo _ (by omega)
  have upper : ∀ y ∈ sort r, val b k ≤ y := by
    intro y hy
    obtain ⟨i, h', rfl⟩ := List.mem_iff_getElem.mp ((reorders r).mem_iff.mp hy)
    simp only [r, List.length_drop, Array.length_toList] at h'
    unfold r
    rw [List.getElem_drop, Array.getElem_toList, ←read b (by omega : k+1+i < b.size)]
    exact hi _ (by omega) (by omega)
  have ord : (sort l ++ val b k :: sort r).Pairwise (· ≤ ·) := by
    rw [List.pairwise_append, List.pairwise_cons]
    refine ⟨sorted l, ⟨upper, sorted r⟩, ?_⟩
    simp only [List.mem_cons]
    grind
  have eq := (reorders l).append ((reorders r).cons (val b k))
  rw [split] at eq
  have sorted_eq := (eq.trans (perm.toList.trans (reorders a.toList).symm)).eq_of_pairwise
    (by intros; omega) ord (sorted a.toList)
  have len : (sort l).length = k := by
    rw [(reorders l).length_eq, List.length_take, Nat.min_eq_left (by omega)]
  change (sort a.toList)[k]? = some (val b k)
  rw [←sorted_eq, List.getElem?_append_right (by omega), len, Nat.sub_self]
  rfl

end Median
