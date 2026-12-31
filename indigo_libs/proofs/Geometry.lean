import Std

/-! star_detection_geometry and both callers. Candidate bytes are
parameterized to cover ABIs with different alignment. -/
namespace Geometry
abbrev limit := 2147483647

theorem limits {w h r stars maxSize record : Nat} (hh : 0 < h) (hr : r ≤ 128)
    (pixels : w ≤ limit / 4 / h) (size : w*h ≤ maxSize / 2)
    (recSize : 0 < record) (capacity : w*h ≤ maxSize / record / 2)
    (initial : stars ≤ maxSize / record) (minimum : 512 * record ≤ maxSize)
    (window : 2*r+1 ≤ maxSize / (2*r+1) / 2) :
    4*(w*h) ≤ limit ∧ w*h*2 ≤ maxSize ∧ 2*(w*h)*record ≤ maxSize ∧
    max stars 512 * record ≤ maxSize ∧
    (2*r+1)*(2*r+1)*2 ≤ maxSize ∧ (2*r+1)*(2*r+1) ≤ 66049 := by
  rw [Nat.le_div_iff_mul_le hh] at pixels
  rw [Nat.le_div_iff_mul_le (by decide : 0 < 2), Nat.le_div_iff_mul_le recSize] at capacity
  rw [Nat.le_div_iff_mul_le recSize] at initial
  rw [Nat.le_div_iff_mul_le (by decide : 0 < 2), Nat.le_div_iff_mul_le (by omega)] at window
  have side : 2*r+1 ≤ 257 := by omega
  refine ⟨by unfold limit at *; omega, by omega, ?_, ?_, ?_, Nat.mul_le_mul side side⟩
  · rw [Nat.mul_comm 2]; exact capacity
  · cases Nat.le_total stars 512 with
    | inl h => rwa [Nat.max_eq_right h]
    | inr h => rwa [Nat.max_eq_left h]
  · grind

theorem grid {w g : Nat} (hw : w ≤ limit / 12) (hg : g < 12) :
    w*g ≤ w*(g+1) ∧ w*(g+1) ≤ limit ∧ w*g/12 ≤ w*(g+1)/12 ∧ w*(g+1)/12 ≤ w := by
  have := Nat.mul_le_mul_left w (show g+1 ≤ 12 by omega)
  rw [Nat.mul_succ] at *
  unfold limit at *
  omega

theorem lookup {w i : Nat} (hw : w ≤ limit / 12) (hi : i < w) :
    let n := (i+1)*12 - 1
    let g := n / w
    (i+1)*12 ≤ limit ∧ g < 12 ∧ w*g/12 ≤ i ∧ i < w*(g+1)/12 := by
  unfold limit at *
  dsimp
  have pos : 0 < w := by omega
  let n := (i+1)*12 - 1
  have lo : w*(n/w) ≤ n := Nat.mul_div_le n w
  have hi' : n < w*(n/w+1) := by
    rw [Nat.mul_comm, ← Nat.div_lt_iff_lt_mul pos]
    omega
  unfold n at *
  rw [Nat.div_lt_iff_lt_mul pos]
  omega

theorem cell {w h x y x' y' : Nat} (hx : x' ≤ w) (hy : y' ≤ h) :
    (x'-x) * (y'-y) ≤ w*h := Nat.mul_le_mul (by omega) (by omega)

theorem index {w h x y : Nat} (hx : x < w) (hy : y < h) : y*w+x < w*h := by
  have := Nat.mul_le_mul_right w hy
  rw [Nat.succ_mul, Nat.mul_comm h] at this
  omega

theorem format {size i stride channel : Nat} (limit4 : 4*size ≤ limit) (hi : i < size)
    (hs : stride ≤ 4) (hc : channel < stride) :
    i*stride+channel < size*stride ∧ size*stride ≤ limit := by
  have := Nat.mul_le_mul_right stride hi
  rw [Nat.succ_mul] at this
  have := Nat.mul_le_mul_left size hs
  omega

/-- The scan runs only inside both clipped intervals. Every address
between the extreme diagonals is legal, including off ± 1, off ± width. -/
theorem neighbors {w h i j clip : Nat} (edge : 1 ≤ clip) (x : clip ≤ i ∧ i+clip < w)
    (y : clip ≤ j ∧ j+clip < h) :
    w+1 ≤ j*w+i ∧ j*w+i+w+1 < w*h := by
  have := Nat.mul_le_mul_right w (show 1 ≤ j by omega)
  rw [Nat.one_mul] at this
  have := index (x := i+1) (y := j+1) (w := w) (h := h) (by omega) (by omega)
  rw [Nat.succ_mul] at this
  omega

theorem local_coord {i r : Nat} (hi : i < limit / 12) (hr : r ≤ 128) (dx : Int)
    (hd : -(r : Int) ≤ dx ∧ dx ≤ r) :
    -2147483648 ≤ (i : Int)+dx ∧ (i : Int)+dx ≤ 2147483647 := by
  unfold limit at *
  omega

/-- Offsets encoded from 0 to 2*r. Count successful writes after clipping,
with the zero displacement (r,r) always contributing. -/
def pixels (w h i j r : Nat) :=
  ((List.range (2*r+1)).flatMap fun y => (List.range (2*r+1)).map fun x => (x,y)).filter
    fun (x,y) => r ≤ i+x && i+x < w+r && r ≤ j+y && j+y < h+r

theorem local_count {w h i j r : Nat} (hx : i < w) (hy : j < h) :
    0 < (pixels w h i j r).length ∧ (pixels w h i j r).length ≤ (2*r+1)*(2*r+1) := by
  have center : (r,r) ∈ pixels w h i j r := by
    simp [pixels]
    exact ⟨⟨r, by omega, r, by omega, rfl, rfl⟩, hx, hy⟩
  refine ⟨List.length_pos_of_mem center, ?_⟩
  unfold pixels
  apply Nat.le_trans (List.length_filter_le _ _)
  simp [List.length_flatMap, List.map_const', List.sum_replicate_nat]

def grow (count cap : Nat) := if count ≥ cap then cap*2 else cap

theorem candidate {count cap size record maxSize : Nat} (positive : 0 < cap)
    (fit : count ≤ cap) (scan : count < size) (int : 4*size ≤ limit)
    (mem : 2*size*record ≤ maxSize) (allocated : cap*record ≤ maxSize) (old : cap ≤ limit) :
    count+1 ≤ grow count cap ∧ grow count cap ≤ limit ∧ grow count cap * record ≤ maxSize := by
  unfold grow
  split
  · exact ⟨by omega, by omega, Nat.le_trans (Nat.mul_le_mul_right _ (by omega)) mem⟩
  · exact ⟨by omega, old, allocated⟩

theorem compact {count c total cap : Nat} (processed : count ≤ c) (more : c < total)
    (fit : total ≤ cap) : count < cap ∧ count+1 ≤ c+1 := by omega

theorem evaluation (stars : Nat) :
    (if stars > limit / 4 then limit else 4*stars) = min limit (4*stars) := by
  unfold limit
  split <;> omega
end Geometry
