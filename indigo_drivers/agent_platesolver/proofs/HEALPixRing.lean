import Std

/-!
# Sampling and quad selection (doc/PLATESOLVER.md)

`indigo_solver_healpix.c`, RING scheme. Use exact integer arithmetic for
the ring/longitude formulas and the oriented square faces. A missing
neighbour is -1. Finite table facts below use kernel reduction.
-/

namespace Platesolver.Ring

abbrev Face := Fin 12
abbrev Region := Fin 9
abbrev XY := Int × Int

-- nbnum = 4 + horizontal crossing + 3 * vertical crossing.
def offset (r : Region) : XY := ((↑(r.val%3) : Int) - 1, (↑(r.val/3) : Int) - 1)

def face (r : Region) (f : Face) : Int :=
  let rows : List (List Int) := [
    [8,9,10,11,-1,-1,-1,-1,10,11,8,9],
    [5,6,7,4,8,9,10,11,9,10,11,8],
    [-1,-1,-1,-1,5,6,7,4,-1,-1,-1,-1],
    [4,5,6,7,11,8,9,10,11,8,9,10],
    [0,1,2,3,4,5,6,7,8,9,10,11],
    [1,2,3,0,0,1,2,3,5,6,7,4],
    [-1,-1,-1,-1,7,4,5,6,-1,-1,-1,-1],
    [3,0,1,2,3,0,1,2,4,5,6,7],
    [2,3,0,1,-1,-1,-1,-1,0,1,2,3]]
  (rows[r.val]?.getD [])[f.val]?.getD (-2)

inductive Op | id | half | left | right deriving DecidableEq

-- The only nonzero nb_swaparray entries are 3, 5 and 6.
def op (r : Region) (f : Face) : Op :=
  match r.val, f.val / 4 with
  | 0, 2 | 8, 0 => .half
  | 3, 2 | 5, 0 => .left
  | 1, 2 | 7, 0 => .right
  | _, _ => .id

def inv : Op → Op
  | .id => .id
  | .half => .half
  | .left => .right
  | .right => .left

def act (n : Int) (a : Op) (p : XY) : XY :=
  match a with
  | .id => p
  | .half => (n-1-p.1, n-1-p.2)
  | .left => (p.2, n-1-p.1)
  | .right => (n-1-p.2, p.1)

def opposite (a : Op) (d : XY) : XY := (-(act 1 a d).1, -(act 1 a d).2)

theorem table_range : ∀ f : Face, ∀ r : Region,
    face r f = -1 ∨ (0 ≤ face r f ∧ face r f < 12) := by decide +kernel

theorem distinct : ∀ f : Face, ∀ r s : Region,
    face r f ≠ -1 → face r f = face s f → r = s := by decide +kernel

theorem middle : ∀ f : Face, face 4 f = f.val ∧ op 4 f = .id := by decide +kernel

-- The reverse crossing is the negative of the rotated crossing vector.
theorem inverse_table : ∀ f : Face, ∀ r : Region, ∀ g : Face, face r f = g.val →
    ∃ s : Region, offset s = opposite (op r f) (offset r) ∧
      face s g = f.val ∧ op s g = inv (op r f) := by decide +kernel

def inside (n : Int) (p : XY) := 0 ≤ p.1 ∧ p.1 < n ∧ 0 ≤ p.2 ∧ p.2 < n
def direction (d : XY) :=
  -1 ≤ d.1 ∧ d.1 ≤ 1 ∧ -1 ≤ d.2 ∧ d.2 ≤ 1 ∧ d ≠ (0,0)

def wrap (n : Int) (p d q : XY) : XY :=
  (p.1 + d.1 - n*q.1, p.2 + d.2 - n*q.2)

-- A crossing of -1, 0 or 1 chosen to bring the coordinate into the face.
def cross (n x : Int) : Int := if x < 0 then -1 else if n ≤ x then 1 else 0

theorem crossing (n x d : Int) (hn : 1 ≤ n) (hx : 0 ≤ x ∧ x < n) (hd : -1 ≤ d ∧ d ≤ 1) :
    let q := cross n (x+d)
    (-1 ≤ q) ∧ q ≤ 1 ∧ 0 ≤ x+d-n*q ∧ x+d-n*q < n := by
  unfold cross
  split
  · simp; omega
  · split <;> simp <;> omega

theorem within (n : Int) (a : Op) (p : XY) (h : inside n p) : inside n (act n a p) := by
  cases a <;> simp only [inside, act] at * <;> omega

theorem reverse_step (n : Int) (a : Op) (p d : XY) (r s : Region)
    (back : offset s = opposite a (offset r)) :
    wrap n (act n a (wrap n p d (offset r))) (opposite a d) (offset s) = act n a p := by
  rw [back]
  cases a <;> simp only [wrap, opposite, act, Prod.mk.injEq] <;> grind

theorem undo (n : Int) (a : Op) (p : XY) : act n (inv a) (act n a p) = p := by
  rcases p with ⟨x,y⟩
  cases a <;> simp [act, inv] <;> omega

structure Cell where
  f : Face
  p : XY

-- Relation for a non-missing slot of indigo_healpix_neighbours_ring.
def step (n : Int) (u : Cell) (d : XY) (v : Cell) : Prop :=
  ∃ r : Region, inside n (wrap n u.p d (offset r)) ∧ face r u.f = v.f.val ∧
    v.p = act n (op r u.f) (wrap n u.p d (offset r))

theorem valid (n : Int) (u v : Cell) (d : XY) (h : step n u d v) : inside n v.p := by
  obtain ⟨r, hw, _, e⟩ := h
  rw [e]
  exact within _ _ _ hw

theorem reciprocal (n : Int) (u v : Cell) (d : XY) (hu : inside n u.p)
    (hd : direction d) (h : step n u d v) : ∃ e, direction e ∧ step n v e u := by
  obtain ⟨r, _, edge, eq⟩ := h
  obtain ⟨s, back, rev, rot⟩ := inverse_table _ _ _ edge
  refine ⟨opposite (op r u.f) d, ?_, s, ?_, rev, ?_⟩
  · rcases d with ⟨x,y⟩
    cases op r u.f <;> simp [direction, opposite, act] at * <;> grind
  · rw [eq, reverse_step _ _ _ _ _ _ back]
    exact within _ _ _ hu
  · rw [eq, reverse_step _ _ _ _ _ _ back, rot, undo]

theorem unique_slot (n : Int) (u v : Cell) (d e : XY)
    (a : step n u d v) (b : step n u e v) : d = e := by
  obtain ⟨r, _, f, p⟩ := a
  obtain ⟨s, _, g, q⟩ := b
  have same := distinct u.f r s (by omega) (by omega)
  subst s
  have equal := congrArg (act n (inv (op r u.f))) (p.symm.trans q)
  rw [undo, undo] at equal
  rcases d with ⟨x,y⟩
  rcases e with ⟨z,w⟩
  simp only [wrap, Prod.mk.injEq] at *
  omega

theorem other (n : Int) (u v : Cell) (d : XY) (hu : inside n u.p)
    (hd : direction d) (h : step n u d v) : u ≠ v := by
  rintro rfl
  have stay : step n u (0,0) u := by
    have zero : offset 4 = (0,0) := by decide +kernel
    refine ⟨4, ?_, (middle u.f).1, ?_⟩
    · simpa [wrap, zero] using hu
    · rw [(middle u.f).2]
      simp [wrap, zero, act]
  exact hd.2.2.2.2 (unique_slot n u u _ _ h stay)

-- RING bounds and centre round trips for indigo_healpix_{pix2ang,ang2pix}_ring.
-- n = NSIDE, j = iphi-1. The equatorial row t starts at ring n.
def cap (n : Int) := 2*n*(n-1)
def total (n : Int) := 12*n*n
def belt (n t j : Int) := cap n + t*(4*n) + j
def polar (north : Bool) (n r j : Int) :=
  if north then 2*r*(r-1)+j else total n - 2*r*(r+1)+j

theorem belt_bounds (n t j : Int) (hn : 0 < n) (ht : 0 ≤ t ∧ t ≤ 2*n)
    (hj : 0 ≤ j ∧ j < 4*n) :
    cap n ≤ belt n t j ∧ belt n t j < total n - cap n := by
  have := Int.mul_nonneg ht.1 (show 0 ≤ 4*n by omega)
  have := Int.mul_nonneg (show 0 ≤ 2*n-t by omega) (show 0 ≤ 4*n by omega)
  unfold belt total cap
  grind

theorem polar_bounds (n r j : Int) (hr : 0 < r ∧ r < n) (hj : 0 ≤ j ∧ j < 4*r) :
    0 ≤ polar true n r j ∧ polar true n r j < cap n ∧
    total n - cap n ≤ polar false n r j ∧ polar false n r j < total n := by
  have := Int.mul_nonneg (show 0 ≤ n-r-1 by omega) (show 0 ≤ n+r by omega)
  have := Int.mul_nonneg (show 0 ≤ r by omega) (show 0 ≤ r-1 by omega)
  simp only [polar, cap, Bool.false_eq_true, ↓reduceIte]
  grind

-- At a belt centre, 2*n*tt = 2*j + 1 - t%2 and 2*temp2 = n-t.
-- Twice the two real quantities lets us take both floors exactly.
def beltCentre (n t j : Int) :=
  let twice1 := n + 2*j + 1 - t%2
  let twice2 := n-t
  let jp := (twice1-twice2)/2
  let jm := (twice1+twice2)/2
  let ir := n+1+jp-jm
  let k := 1-ir%2
  let ip := ((jp+jm-n+k+1+8*n)/2) % (4*n)
  belt n (ir-1) ip

theorem belt_roundtrip (n t j : Int) (hj : 0 ≤ j ∧ j < 4*n) :
    beltCentre n t j = belt n t j := by
  unfold beltCentre
  dsimp only
  congr 1
  · omega
  · have h : ((n + 2*j + 1 - t%2 - (n-t))/2 + (n + 2*j + 1 - t%2 + (n-t))/2 - n +
        (1 - (n+1+(n + 2*j + 1 - t%2 - (n-t))/2 - (n + 2*j + 1 - t%2 + (n-t))/2)%2) +
        1 + 8*n)/2 = j + 4*n*1 := by omega
    rw [h, Int.add_mul_emod_self_left, Int.emod_eq_of_lt hj.1 hj.2]

-- At a polar centre tmp=r in either sqrt branch and tt=(j+1/2)/r.
-- The fractional part leaves j%r. The hemisphere chooses the start.
def polarCentre (north : Bool) (n r j : Int) :=
  let twice := 2*(j%r)+1
  let jp := twice/2
  let jm := (2*r-twice)/2
  let ir := jp+jm+1
  let ip := ((2*j+1)/2) % (4*ir)
  polar north n ir ip

theorem polar_roundtrip (north : Bool) (n r j : Int) (hj : 0 ≤ j ∧ j < 4*r) :
    polarCentre north n r j = polar north n r j := by
  have h : (2*(j%r)+1)/2 + (2*r-(2*(j%r)+1))/2 + 1 = r := by omega
  simp only [polarCentre, h, show (2*j+1)/2 = j by omega, Int.emod_eq_of_lt hj.1 hj.2]

-- The integer square root of the cap lookup argument is 2r-1 or
-- 2r. These are precisely the two values decoding to ring r.
theorem polar_decode (r a root : Int) (hr : 0 < r)
    (range : (2*r-1)*(2*r-1) ≤ a ∧ a < (2*r+1)*(2*r+1))
    (floorRoot : 0 ≤ root ∧ root*root ≤ a ∧ a < (root+1)*(root+1)) :
    (1+root)/2 = r := by
  by_cases low : root < 2*r-1
  · have := Int.mul_nonneg (show 0 ≤ 2*r-1-(root+1) by omega)
      (show 0 ≤ 2*r-1+(root+1) by omega)
    grind
  by_cases high : 2*r+1 ≤ root
  · have := Int.mul_nonneg (show 0 ≤ root-(2*r+1) by omega)
      (show 0 ≤ root+(2*r+1) by omega)
    grind
  omega

theorem polar_arguments (n r j : Int) (hj : 0 ≤ j ∧ j < 4*r) :
    let a := 1+2*polar true n r j
    let b := 2*(total n - polar false n r j)-1
    (2*r-1)*(2*r-1) ≤ a ∧ a < (2*r+1)*(2*r+1) ∧
    (2*r-1)*(2*r-1) ≤ b ∧ b < (2*r+1)*(2*r+1) := by
  simp only [polar, Bool.false_eq_true, ↓reduceIte]
  grind

theorem belt_pixel (n p : Int) (hn : 0 < n) (hp : cap n ≤ p ∧ p < total n - cap n) :
    let t := (p-cap n)/(4*n)
    let j := p-cap n-t*(4*n)
    0 ≤ t ∧ t ≤ 2*n ∧ 0 ≤ j ∧ j < 4*n ∧ beltCentre n t j = p := by
  intro t j
  have pos : 0 < 4*n := by omega
  have lo : 0 ≤ t := Int.ediv_nonneg (by omega) (by omega)
  have hi : t < 2*n+1 := Int.ediv_lt_of_lt_mul pos (by unfold total cap at *; grind)
  have e : j = (p-cap n)%(4*n) := by
    have := Int.ediv_mul_add_emod (p-cap n) (4*n)
    unfold j t
    omega
  have jl : 0 ≤ j := e ▸ Int.emod_nonneg _ (by omega)
  have jh : j < 4*n := e ▸ Int.emod_lt_of_pos _ pos
  refine ⟨lo, by omega, jl, jh, ?_⟩
  rw [belt_roundtrip _ _ _ ⟨jl, jh⟩]
  unfold belt j
  omega

-- Decode either cap from its zero-based distance to the nearer end.
theorem polar_pixel (n p root : Int) (hn : 0 < n) (hp : 0 ≤ p ∧ p < cap n)
    (floorRoot : 0 ≤ root ∧ root*root ≤ 1+2*p ∧ 1+2*p < (root+1)*(root+1)) :
    let r := (1+root)/2
    let j := p-2*r*(r-1)
    0 < r ∧ r < n ∧ 0 ≤ j ∧ j < 4*r ∧
    polarCentre true n r j = p ∧ polarCentre false n r (4*r-1-j) = total n - 1 - p := by
  intro r j
  have rp : 0 < root := by
    by_cases h : root = 0
    · subst root; simp at floorRoot; omega
    omega
  have hr : 0 < r := by omega
  have high : r < n := by
    by_cases h : n ≤ r
    · have := Int.mul_nonneg (show 0 ≤ root-(2*n-1) by omega)
        (show 0 ≤ root+(2*n-1) by omega)
      unfold cap at hp
      grind
    omega
  have jl : 0 ≤ j := by
    have := Int.mul_nonneg (show 0 ≤ root-(2*r-1) by omega)
      (show 0 ≤ root+(2*r-1) by omega)
    unfold j
    grind
  have jh : j < 4*r := by
    have := Int.mul_nonneg (show 0 ≤ 2*r+1-(root+1) by omega)
      (show 0 ≤ 2*r+1+(root+1) by omega)
    unfold j
    grind
  refine ⟨hr, high, jl, jh, ?_, ?_⟩
  · rw [polar_roundtrip _ _ _ _ ⟨jl, jh⟩]
    simp [polar, j]; omega
  · rw [polar_roundtrip _ _ _ _ (by omega)]
    simp [polar, j]; grind

-- xyf2ring, jrll and jpll. Row 3*n has the same start and width
-- whether treated as the last belt row or the first south row.
def row (n : Int) (u : Cell) :=
  (if u.f.val < 4 then 2*n else if u.f.val < 8 then 3*n else 4*n) - u.p.1 - u.p.2 - 1

def quarter (n r : Int) := if r < n then r else if r < 3*n then n else 4*n-r

def longitude (n : Int) (u : Cell) :=
  let r := row n u
  let k := if n ≤ r ∧ r < 3*n then (r-n)%2 else 0
  let slot := (u.f.val : Int)%4
  let phase := if 4 ≤ u.f.val ∧ u.f.val < 8 then 0 else 1
  let nr := quarter n r
  let jp := (slot*(2*nr) + phase*nr + u.p.1 - u.p.2 + 1 + k)/2
  (if jp < 1 then jp + 4*n else jp) - 1

def encode (n : Int) (u : Cell) :=
  let r := row n u
  let j := longitude n u
  if r < n then polar true n r j
  else if r < 3*n then belt n (r-n) j
  else polar false n (4*n-r) j

theorem row_bounds (n : Int) (u : Cell) (h : inside n u.p) :
    0 < row n u ∧ row n u < 4*n := by
  unfold row
  unfold inside at h
  split
  · omega
  · split <;> omega

-- Split the longitude term into the four possible multiples of 2*nr.
theorem longitude_bounds (n : Int) (u : Cell) (h : inside n u.p) :
    0 ≤ longitude n u ∧ longitude n u < 4*quarter n (row n u) := by
  have hb := row_bounds n u h
  have slots : (u.f.val : Int)%4 = 0 ∨ (u.f.val : Int)%4 = 1 ∨
      (u.f.val : Int)%4 = 2 ∨ (u.f.val : Int)%4 = 3 := by omega
  unfold inside at h
  unfold longitude
  dsimp only
  unfold quarter
  unfold row at *
  split <;> try split
  all_goals
    simp only [show (4 ≤ u.f.val ∧ u.f.val < 8) ↔ ¬ u.f.val < 4 ∧ u.f.val < 8 by omega]
    rcases slots with s | s | s | s <;> rw [s] <;> split <;> grind

theorem encode_bounds (n : Int) (u : Cell) (h : inside n u.p) :
    0 ≤ encode n u ∧ encode n u < total n := by
  have hr := row_bounds n u h
  have hj := longitude_bounds n u h
  have hn : 0 < n := by omega
  have hcap : 0 ≤ cap n ∧ cap n ≤ total n := by
    have := Int.mul_nonneg (show 0 ≤ n by omega) (show 0 ≤ n-1 by omega)
    have := Int.mul_pos hn hn
    unfold cap total
    grind
  unfold quarter at hj
  unfold encode
  dsimp only
  split
  next north =>
    simp only [north, ↓reduceIte] at hj
    have := polar_bounds n _ _ ⟨hr.1, north⟩ hj
    omega
  next south =>
    simp only [south, ↓reduceIte] at hj
    split
    next beltRow =>
      simp only [beltRow, ↓reduceIte] at hj
      have := belt_bounds n (row n u - n) _ hn (by omega) hj
      omega
    next polarRow =>
      simp only [polarRow, ↓reduceIte] at hj
      by_cases boundary : row n u = 3*n
      · rw [boundary, show 4*n - 3*n = n by omega] at *
        have := belt_bounds n (2*n) (longitude n u) hn (by omega) (by omega)
        have equal : polar false n n (longitude n u) = belt n (2*n) (longitude n u) := by
          simp [polar, belt, cap, total]; grind
        omega
      have := polar_bounds n (4*n-row n u) _ (by omega) hj
      omega

-- Transfer from oriented face coordinates to RING IDs. Explicit interface
-- to ring2xyf / xyf2ring, checked end to end by the exhaustive C test.
structure Layout (n : Int) where
  decode : Int → Cell
  inverse : ∀ u, inside n u.p → decode (encode n u) = u

theorem ring_neighbours (n : Int) (layout : Layout n) (u v : Cell) (d : XY)
    (hu : inside n u.p) (hd : direction d) (h : step n u d v) :
    let id := encode n v
    0 ≤ id ∧ id < total n ∧ id ≠ encode n u ∧
    (∃ e, direction e ∧ step n (layout.decode id) e u) ∧
    (∀ w e, step n u e w → encode n w = id → e = d) := by
  intro id
  have hv := valid _ _ _ _ h
  have back : layout.decode id = v := layout.inverse _ hv
  have bounds := encode_bounds _ _ hv
  refine ⟨bounds.1, bounds.2, ?_, ?_, ?_⟩
  · intro eq
    rw [eq, layout.inverse _ hu] at back
    exact other _ _ _ _ hu hd h back
  · rw [back]
    exact reciprocal n u v d hu hd h
  · intro w e hw eq
    have same := layout.inverse _ (valid _ _ _ _ hw)
    rw [eq, back] at same
    subst w
    exact unique_slot _ _ _ _ _ hw h


-- Build the actual region number for an arbitrary one of the eight
-- offsets. Every slot either gives the sentinel or a bounded RING ID.
theorem slot_result (n : Int) (u : Cell) (d : XY) (hu : inside n u.p) (hd : direction d) :
    let x := cross n (u.p.1+d.1)
    let y := cross n (u.p.2+d.2)
    ∃ r : Region, (r.val : Int) = 4+x+3*y ∧
      (face r u.f = -1 ∨ ∃ v, step n u d v ∧ 0 ≤ encode n v ∧ encode n v < total n) := by
  intro x y
  have hn : 1 ≤ n := by unfold inside at hu; omega
  have hx := crossing n u.p.1 d.1 hn ⟨hu.1, hu.2.1⟩ ⟨hd.1, hd.2.1⟩
  have hy := crossing n u.p.2 d.2 hn hu.2.2 ⟨hd.2.2.1, hd.2.2.2.1⟩
  let r : Region := ⟨(4+x+3*y).toNat, by omega⟩
  have off : offset r = (x,y) := by simp only [offset, r, Prod.mk.injEq]; omega
  refine ⟨r, by simp only [r]; omega, ?_⟩
  rcases table_range u.f r with missing | range
  · exact .inl missing
  let g : Face := ⟨(face r u.f).toNat, by omega⟩
  let v : Cell := ⟨g, act n (op r u.f) (wrap n u.p d (offset r))⟩
  have hit : step n u d v := by
    refine ⟨r, ?_, by simp only [v, g]; omega, rfl⟩
    rw [off]
    exact ⟨hx.2.2.1, hx.2.2.2, hy.2.2⟩
  exact .inr ⟨v, hit, encode_bounds n _ (valid n u _ d hit)⟩

-- Arbitrary positions in indigo_healpix_ang2pix_ring. tt is longitude in
-- quarter turns after normalization. z is cos(theta). Rat.floor models
-- nonnegative casts. In t1 any intermediate unsigned subtraction wraps
-- modulo 2^32, with the final sum back in range at the seven index sizes.
def beltAngle (n : Int) (tt z : Rat) :=
  let temp1 := n * (1/2 + tt)
  let temp2 := n * z * (3/4)
  let jp := (temp1-temp2).floor
  let jm := (temp1+temp2).floor
  let ir := n + 1 + jp - jm
  let k := 1 - ir%2
  let ip := ((jp+jm-n+k+1+8*n)/2) % (4*n)
  belt n (ir-1) ip

theorem belt_angle_bounds (n : Int) (tt z : Rat) (hn : 0 < n)
    (ht : 0 ≤ tt ∧ tt < 4) (hz : -2/3 ≤ z ∧ z ≤ 2/3) :
    0 ≤ beltAngle n tt z ∧ beltAngle n tt z < total n := by
  let a := (n : Rat) * (1/2 + tt)
  let b := (n : Rat) * z * (3/4)
  have pos := Rat.intCast_pos.mpr hn
  have limits : 0 ≤ a-b ∧ 0 ≤ a+b ∧ a-b ≤ a+b+n ∧ a+b ≤ a-b+n := by
    have := Rat.mul_nonneg (Rat.le_of_lt pos) ht.1
    have := Rat.mul_le_mul_of_nonneg_left hz.1 (Rat.le_of_lt pos)
    have := Rat.mul_le_mul_of_nonneg_left hz.2 (Rat.le_of_lt pos)
    unfold a b
    grind
  have jp := Rat.floor_monotone limits.2.2.1
  have jm := Rat.floor_monotone limits.2.2.2
  rw [Rat.floor_add_intCast] at jp jm
  let ir := n + 1 + (a-b).floor - (a+b).floor
  have rowRange : 1 ≤ ir ∧ ir ≤ 2*n+1 := by omega
  have hc : 0 ≤ cap n := Int.mul_nonneg (by omega) (by omega)
  have ipRange (x : Int) : 0 ≤ x % (4*n) ∧ x % (4*n) < 4*n :=
    ⟨Int.emod_nonneg _ (by omega), Int.emod_lt_of_pos _ (by omega)⟩
  let t1 := (a-b).floor + (a+b).floor - n + (1-ir%2) + 1 + 8*n
  have h := belt_bounds n (ir-1) _ hn (by omega) (ipRange (t1/2))
  change 0 ≤ belt n (ir-1) ((t1/2)%(4*n)) ∧ belt n (ir-1) ((t1/2)%(4*n)) < total n
  omega

-- In a cap, tmp = n * sqrt(3 * (1 - |z|)) even in the stable sin(theta)
-- branch. Its exact physical range is [0,n). The floors can give ir=n.
def polarAngle (north : Bool) (n : Int) (tt tmp : Rat) :=
  let tp := tt - tt.floor
  let ir := (tp*tmp).floor + ((1-tp)*tmp).floor + 1
  polar north n ir ((tt * ir).floor % (4*ir))

theorem polar_angle_bounds (north : Bool) (n : Int) (tt tmp : Rat) (hn : 0 < n)
    (ht : 0 ≤ tt ∧ tt < 4) (hm : 0 ≤ tmp ∧ tmp < n) :
    0 ≤ polarAngle north n tt tmp ∧ polarAngle north n tt tmp < total n := by
  let tp := tt - tt.floor
  have frac : 0 ≤ tp ∧ tp < 1 := by
    have low := Rat.floor_le tt
    have high := Rat.lt_floor_add_one tt
    rw [Rat.intCast_add, Rat.intCast_one] at high
    unfold tp
    grind
  let jp := (tp*tmp).floor
  let jm := ((1-tp)*tmp).floor
  have low : 0 ≤ jp ∧ 0 ≤ jm := by
    unfold jp jm
    rw [Rat.le_floor_iff, Rat.le_floor_iff, Rat.intCast_zero]
    exact ⟨Rat.mul_nonneg frac.1 hm.1, Rat.mul_nonneg (by grind) hm.1⟩
  have high : jp + jm < n := by
    rw [← Rat.intCast_lt_intCast, Rat.intCast_add]
    have := Rat.floor_le (tp*tmp)
    have := Rat.floor_le ((1-tp)*tmp)
    unfold jp jm
    grind
  let ir := jp+jm+1
  have rows : 1 ≤ ir ∧ ir ≤ n := by omega
  have nonneg := Rat.mul_nonneg ht.1 (Rat.intCast_nonneg.mpr (show 0 ≤ ir by omega))
  let ip := (tt * ir).floor % (4*ir)
  have cols : 0 ≤ ip ∧ ip < 4*ir :=
    ⟨Int.emod_nonneg _ (by omega), Int.emod_lt_of_pos _ (by omega)⟩
  change 0 ≤ polar north n ir ip ∧ polar north n ir ip < total n
  have := Int.mul_nonneg (show 0 ≤ n-ir by omega) (show 0 ≤ n+ir by omega)
  have := Int.mul_nonneg (show 0 ≤ ir by omega) (show 0 ≤ ir-1 by omega)
  have := Int.mul_pos hn hn
  cases north <;> simp only [polar, total, Bool.false_eq_true, ↓reduceIte] <;> grind

def ang2pix (n : Int) (tt z tmp : Rat) :=
  if -2/3 ≤ z ∧ z ≤ 2/3 then beltAngle n tt z
  else polarAngle (decide (0 < z)) n tt tmp

-- Both exact cap formulas supply the indicated nonnegative square root.
-- This identity already forces |z| ≤ 1 outside the belt. The result
-- applies to every positive n, in particular 4, 8, 16, 32, 64, 128 and 256.
theorem angle_bounds (n : Int) (tt z tmp : Rat) (hn : 0 < n)
    (ht : 0 ≤ tt ∧ tt < 4)
    (radial : z < -2/3 ∨ 2/3 < z →
      0 ≤ tmp ∧ tmp*tmp = (n : Rat)*n * (3*(1 - if z < 0 then -z else z))) :
    0 ≤ ang2pix n tt z tmp ∧ ang2pix n tt z tmp < total n := by
  unfold ang2pix
  split
  next beltCase => exact belt_angle_bounds n tt z hn ht beltCase
  next capCase =>
    obtain ⟨nonnegative, square⟩ := radial (by grind)
    apply polar_angle_bounds _ n tt tmp hn ht
    refine ⟨nonnegative, ?_⟩
    have pos := Rat.intCast_pos.mpr hn
    have sq := Rat.mul_pos pos pos
    have smaller : tmp*tmp < (n : Rat)*n := by
      have := Rat.mul_lt_mul_of_pos_left
        (show 3*(1 - if z < 0 then -z else z) < 1 by split <;> grind) sq
      grind
    by_cases large : (n : Rat) ≤ tmp
    · have := Rat.mul_nonneg (show 0 ≤ tmp-n by grind) (show 0 ≤ tmp+n by grind)
      grind
    grind

end Platesolver.Ring
