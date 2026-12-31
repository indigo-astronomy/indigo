import Std

/-! indigo_guider_correction_response, GUIDING_CORRECTION_RESPONSE_TUNING.md.
qsort supplies ordered values and then ordered absolute deviations. The lag
bound holds for any resulting clipped sequence, without distribution assumptions. -/
namespace Guider.CorrectionResponse

def slot (head count i : Nat) := ((head + 200 - count)%200 + i)%200

theorem order (head n i : Nat) (size : n ≤ 200) (inside : i < n) :
    slot head n i < 200 ∧ (slot head n i + (n-i))%200 = head%200 := by
  unfold slot
  omega

theorem last (head n : Nat) (h : 0 < n) (size : n ≤ 200) :
    slot head n (n-1) = (head + 199)%200 := by
  unfold slot
  omega

def median (sorted : Nat → Rat) (n : Nat) :=
  if n%2 = 1 then sorted (n/2) else (sorted (n/2-1)+sorted (n/2))/2

theorem middle (xs : Nat → Rat) (k : Nat) :
    median xs (2*k+1) = xs k ∧ median xs (2*k+2) = (xs k+xs (k+1))/2 := by
  unfold median
  simp [show (2*k+1)/2=k by omega, show (2*k+2)/2=k+1 by omega]

def mad (orderedDeviation : Nat → Rat) (n : Nat) := median orderedDeviation n
def epsilon : Rat := 1/1000000000000
def clip (m d : Rat) :=
  let scale := 14826*m/10000
  if epsilon < scale then max (-(4*scale)) (min (4*scale) d) else d

theorem robust (m d : Rat) (h : epsilon < 14826*m/10000) :
    (clip m d).abs ≤ 4*(14826*m/10000) := by
  unfold clip
  simp only [h, ↓reduceIte, Rat.abs]
  unfold epsilon at h
  grind

theorem noMAD (d : Rat) : clip 0 d = d := by unfold clip epsilon; grind

def energy : List Rat → Rat
  | [] => 0
  | x::xs => x*x + energy xs

def lag (prev : Rat) : List Rat → Rat
  | [] => 0
  | x::xs => prev*x + lag x xs

theorem square (x : Rat) : 0 ≤ x*x := by
  by_cases h : 0 ≤ x
  · exact Rat.mul_nonneg h h
  · have hn : 0 ≤ -x := by grind
    have := Rat.mul_nonneg hn hn
    grind

theorem adjacent (prev : Rat) (xs : List Rat) :
    -(prev*prev + 2*energy xs) ≤ 2*lag prev xs ∧
    2*lag prev xs ≤ prev*prev + 2*energy xs := by
  induction xs generalizing prev with
  | nil => have := square prev; simp only [energy, lag]; grind
  | cons x xs ih =>
    have := ih x
    have := square (prev-x)
    have := square (prev+x)
    rw [energy, lag]
    grind

def response (xs : List Rat) : Option Rat :=
  if xs.length < 100 ∨ energy xs < epsilon then none else some (lag 0 xs / energy xs)

theorem low (xs : List Rat) (h : energy xs < epsilon) : response xs = none := by
  simp [response,h]

theorem bounded (xs : List Rat) (r : Rat) (h : response xs = some r) : -1 ≤ r ∧ r ≤ 1 := by
  unfold response at h
  split at h
  · contradiction
  · have pos : 0 < energy xs := by unfold epsilon at *; grind
    have := adjacent 0 xs
    have eq : r * energy xs = lag 0 xs := by
      cases h
      exact Rat.div_mul_cancel (by grind)
    exact ⟨Rat.le_of_mul_le_mul_right (by grind) pos, Rat.le_of_mul_le_mul_right (by grind) pos⟩

-- The metric uses the same middle-index convention twice, first on
-- sorted values and then on sorted absolute deviations from that centre.
def asc (x y : Rat) := decide (x ≤ y)
def atRank (xs : List Rat) (k : Nat) := (xs.mergeSort asc)[k]?.getD 0
def centre (xs : List Rat) := median (atRank xs) xs.length
def spread (xs : List Rat) :=
  mad (atRank (xs.map fun x => (x-centre xs).abs)) xs.length

theorem sorted (xs : List Rat) :
    (xs.mergeSort asc).Pairwise (fun a b => a ≤ b) := by
  have trans : ∀ a b c, asc a b = true → asc b c = true → asc a c = true := by
    simp [asc]; grind
  have total : ∀ a b, (asc a b || asc b a) = true := by simp [asc]; grind
  simpa [asc] using List.pairwise_mergeSort trans total xs

theorem same_order {xs ys : List Rat} (p : xs.Perm ys) : atRank xs = atRank ys := by
  have eq := List.Perm.eq_of_pairwise (fun a b _ _ h g => Rat.le_antisymm h g)
    (sorted xs) (sorted ys) (((List.mergeSort_perm xs asc).trans p).trans
      (List.mergeSort_perm ys asc).symm)
  funext k
  unfold atRank
  rw [eq]

theorem robust_statistics {xs ys : List Rat} (p : xs.Perm ys) :
    centre xs = centre ys ∧ spread xs = spread ys := by
  have eq : centre xs = centre ys := by unfold centre; rw [same_order p, p.length_eq]
  refine ⟨eq,?_⟩
  unfold spread
  rw [eq, p.length_eq, same_order (p.map (fun x => (x-centre ys).abs))]

theorem constant (n : Nat) (x : Rat) (h : 0 < n) :
    centre (List.replicate n x) = x ∧ spread (List.replicate n x) = 0 := by
  have centre_of (v : Rat) : centre (List.replicate n v) = v := by
    have order : (List.replicate n v).mergeSort asc = List.replicate n v :=
      List.mergeSort_of_pairwise (by simp [List.pairwise_replicate,asc])
    simp [centre, median, atRank, order,
      show n/2 < n by omega, show n/2-1 < n by omega]
    grind
  refine ⟨centre_of x,?_⟩
  unfold spread mad
  rw [centre_of x, List.map_replicate, List.length_replicate]
  have z := centre_of (x-x).abs
  simp only [centre,List.length_replicate] at z
  rw [z]
  unfold Rat.abs
  grind

end Guider.CorrectionResponse
