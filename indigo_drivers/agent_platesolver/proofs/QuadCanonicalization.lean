import Std

/-!
# Canonical coordinates (doc/PLATESOLVER.md)

`indigo_solver_make_quad_variants` and helpers in indigo_solver_utils.c.
Work with exact rational coordinates, a unit rotation (c,s), parity d and
positive uniform scale k. Compare with the C float path away from rounding,
ordering and epsilon boundaries. L² is the squared baseline.
-/

namespace Platesolver.Quad

structure Point where
  x : Rat
  y : Rat
  deriving DecidableEq

def dist (a b : Point) := (b.x-a.x)*(b.x-a.x) + (b.y-a.y)*(b.y-a.y)

def move (t : Point) (k c s d : Rat) (p : Point) : Point :=
  ⟨t.x + k*(c*p.x - d*s*p.y), t.y + k*(s*p.x + d*c*p.y)⟩

def dot (a b p : Point) := (b.x-a.x)*(p.x-a.x) + (b.y-a.y)*(p.y-a.y)
def cross (a b p : Point) := (b.x-a.x)*(p.y-a.y) - (b.y-a.y)*(p.x-a.x)

def project (a b p : Point) : Point := ⟨dot a b p / dist a b, cross a b p / dist a b⟩

def mirror (d : Rat) (p : Point) : Point := ⟨p.x, d*p.y⟩

variable (t : Point) (k c s d : Rat) (unit : c*c+s*s = 1) (parity : d = 1 ∨ d = -1)
include unit parity

theorem distance (a b : Point) :
    dist (move t k c s d a) (move t k c s d b) = k*k * dist a b := by
  simp only [move, dist]
  rcases parity with rfl | rfl <;> grind

theorem baseline (a b : Point) (l : Rat) (len : l*l = dist a b) :
    dist (move t k c s d a) (move t k c s d b) = (k*l)*(k*l) := by
  rw [distance t k c s d unit parity, ← len]
  grind

theorem similarity (a b p : Point) (pos : 0 < k) (nz : 0 < dist a b) :
    project (move t k c s d a) (move t k c s d b) (move t k c s d p) =
      mirror d (project a b p) := by
  have hd : dot (move t k c s d a) (move t k c s d b) (move t k c s d p) =
      k*k * dot a b p := by
    simp only [dot, move]
    rcases parity with rfl | rfl <;> grind
  have hc : cross (move t k c s d a) (move t k c s d b) (move t k c s d p) =
      k*k * (d * cross a b p) := by
    simp only [cross, move]
    rcases parity with rfl | rfl <;> grind
  have dk := Rat.mul_pos (Rat.mul_pos pos pos) nz
  simp only [project, distance t k c s d unit parity, hd, hc, mirror, Point.mk.injEq]
  grind

omit unit parity

private theorem sq (x : Rat) : 0 ≤ x*x := by
  by_cases h : 0 ≤ x
  · exact Rat.mul_nonneg h h
  have hn : 0 ≤ -x := by grind
  have := Rat.mul_nonneg hn hn
  grind

theorem lens (a b p : Point) (nz : 0 < dist a b)
    (first : dist a p ≤ dist a b) (second : dist b p ≤ dist a b) :
    let q := project a b p
    q.x*q.x + q.y*q.y ≤ 1 ∧ (1-q.x)*(1-q.x) + q.y*q.y ≤ 1 := by
  have lagrange : dot a b p * dot a b p + cross a b p * cross a b p =
      dist a b * dist a p := by unfold dot cross dist; grind
  have other : dist b p = dist a b + dist a p - 2 * dot a b p := by unfold dot dist; grind
  let q := project a b p
  have left : (q.x*q.x + q.y*q.y) * dist a b = dist a p := by simp only [q, project]; grind
  have right : ((1-q.x)*(1-q.x) + q.y*q.y) * dist a b = dist b p := by
    simp only [q, project]
    grind
  change q.x*q.x + q.y*q.y ≤ 1 ∧ (1-q.x)*(1-q.x) + q.y*q.y ≤ 1
  exact ⟨Rat.le_of_mul_le_mul_left (by grind) nz, Rat.le_of_mul_le_mul_left (by grind) nz⟩

theorem lens_bounds (x y : Rat) (l : x*x+y*y ≤ 1) (r : (1-x)*(1-x)+y*y ≤ 1) :
    0 ≤ x ∧ x ≤ 1 ∧ 4*(y*y) ≤ 3 := by
  have := sq x
  have := sq (1-x)
  have := sq y
  have := sq (2*x-1)
  grind

-- The strict update in the six-pair scan keeps the first longest pair.
abbrev Edge := Point × Point

def longest (seed : Edge) (rest : List Edge) :=
  rest.foldl (fun w e => if dist w.1 w.2 < dist e.1 e.2 then e else w) seed

theorem first_longest (seed : Edge) (rest : List Edge)
    (h : ∀ e ∈ rest, dist e.1 e.2 ≤ dist seed.1 seed.2) : longest seed rest = seed := by
  induction rest with
  | nil => rfl
  | cons e rest ih =>
    rw [List.forall_mem_cons] at h
    simpa [longest, show ¬ dist seed.1 seed.2 < dist e.1 e.2 by grind] using ih h.2

theorem longest_member (seed : Edge) (rest : List Edge) :
    let w := longest seed rest
    w ∈ seed :: rest ∧ ∀ e ∈ seed :: rest, dist e.1 e.2 ≤ dist w.1 w.2 := by
  induction rest generalizing seed with
  | nil => simp [longest]
  | cons e rest ih =>
    simp only [longest, List.foldl_cons, List.forall_mem_cons] at *
    simp only [List.mem_cons] at *
    split
    next lt =>
      obtain ⟨mem, bound, all⟩ := ih e
      exact ⟨.inr mem, Rat.le_trans (Rat.le_of_lt lt) bound, bound, all⟩
    next ge =>
      obtain ⟨mem, bound, all⟩ := ih seed
      exact ⟨mem.imp_right Or.inr, bound, Rat.le_trans (show dist e.1 e.2 ≤ dist seed.1 seed.2 by clear ih; grind) bound, all⟩

-- Reordering four distinct stars permutes the same six unordered edges.
-- Supply uniqueness up to reversal. A tied longest pair need not persist.
theorem unique_edge (a b : Point) (seed : Edge) (rest : List Edge)
    (present : (a,b) ∈ seed :: rest ∨ (b,a) ∈ seed :: rest)
    (unique : ∀ e ∈ seed :: rest, dist a b ≤ dist e.1 e.2 → e = (a,b) ∨ e = (b,a)) :
    longest seed rest = (a,b) ∨ longest seed rest = (b,a) := by
  have w := longest_member seed rest
  apply unique _ w.1
  have sym : dist a b = dist b a := by unfold dist; grind
  rcases present with h | h
  · exact w.2 _ h
  · rw [sym]; exact w.2 _ h

def eps : Rat := 1 / 1000000000000

def lex (a b : Point) : Bool :=
  if a.x + eps < b.x ∨ b.x + eps < a.x then decide (a.x < b.x)
  else decide (a.y < b.y - eps)

def flip (p q : Point) : Bool :=
  decide (p.y < -eps ∨ (-eps ≤ p.y ∧ p.y ≤ eps ∧ q.y < -eps))

def build (p q : Point) (f : Bool) : Edge :=
  if f then (mirror (-1) p, mirror (-1) q) else (p, q)

def ordered (p q : Point) := build p q (flip p q)
def canonical (p q : Point) := if lex q p then ordered q p else ordered p q

def less (a b : Edge) : Bool :=
  lex a.1 b.1 || (!lex b.1 a.1 && lex a.2 b.2)

def choose (a b : Edge) := if less b a then b else a

-- Order of the two remaining stars and parity are independent when the
-- first x and the sign anchor are well separated.
def separated (p q : Point) :=
  p.x + eps < q.x ∧
  (p.y < -eps ∨ eps < p.y ∨ (p.y = 0 ∧ (q.y < -eps ∨ eps < q.y)))

theorem canonical_invariant (p q : Point) (h : separated p q) (e : Rat)
    (sign : e = 1 ∨ e = -1) :
    canonical (mirror e p) (mirror e q) = ordered p q ∧
    canonical (mirror e q) (mirror e p) = ordered p q := by
  have pos : 0 < eps := by decide +kernel
  unfold separated at h
  have f : lex (mirror e p) (mirror e q) = true := by simp [lex, mirror]; grind
  have b : lex (mirror e q) (mirror e p) = false := by simp [lex, mirror]; grind
  have o : ordered (mirror e p) (mirror e q) = ordered p q := by
    rcases p with ⟨px, py⟩
    rcases q with ⟨qx, qy⟩
    simp only [ordered, build, flip, mirror, decide_eq_true_eq] at *
    rcases sign with rfl | rfl <;> grind
  simp [canonical, f, b, o]

-- Baseline reversal swaps the two directions. With a separated first
-- coordinate, both enumeration orders choose the same direction.
theorem direction (a b : Edge) (h : a.1.x + eps < b.1.x) :
    choose a b = a ∧ choose b a = a := by
  have pos : 0 < eps := by decide +kernel
  simp [choose, less, lex]
  grind

-- Example in the regression, already projected onto the length-eight
-- baseline. The y tie-break changes the first code under reflection.
theorem ambiguous :
    canonical ⟨1/4, 1/8⟩ ⟨1/4, -1/4⟩ = (⟨1/4, 1/4⟩, ⟨1/4, -1/8⟩) ∧
    canonical ⟨1/4, -1/8⟩ ⟨1/4, 1/4⟩ = (⟨1/4, 1/8⟩, ⟨1/4, -1/4⟩) := by decide +kernel

-- Integer coordinates are nearest multiples of 1/1000. At an exact
-- half-quantum this permits either tie choice. Strictly inside, it is unique.
def rounded (x : Rat) (n : Int) := -1 ≤ 2*(1000*x - n) ∧ 2*(1000*x - n) ≤ 1

theorem quantization (x : Rat) (i j : Int) (hi : rounded x i) (hj : rounded x j) :
    i - 1 ≤ j ∧ j ≤ i + 1 := by
  unfold rounded at *
  rw [← Rat.intCast_le_intCast, ← Rat.intCast_le_intCast]
  simp only [Rat.intCast_add, Rat.intCast_sub, Rat.intCast_one]
  grind

-- For each of direction, swap and flip, false means the canonical
-- decision and true its alternative. The later guards depend on earlier choices.
def both (amb : Bool) (f : Bool → List Nat) := f false ++ if amb then f true else []

def raw (dir : Bool) (swap : Bool → Bool) (reflect : Bool → Bool → Bool)
    (hash : Bool → Bool → Bool → Nat) :=
  both dir fun d => both (swap d) fun s => both (reflect d s) fun f => [hash d s f]

theorem enumeration (dir : Bool) (sw : Bool → Bool) (fl : Bool → Bool → Bool)
    (hash : Bool → Bool → Bool → Nat) (h : Nat) :
    h ∈ raw dir sw fl hash ↔ ∃ d s f : Bool, (d → dir) ∧ (s → sw d) ∧ (f → fl d s) ∧ hash d s f = h := by
  have branch (a : Bool) (g : Bool → List Nat) :
      h ∈ both a g ↔ ∃ b : Bool, (b → a) ∧ h ∈ g b := by
    cases a <;> simp [both, Bool.exists_bool]
  simp only [raw, branch, List.mem_singleton]
  constructor
  · rintro ⟨d, hd, s, hs, f, hf, he⟩
    exact ⟨d, s, f, hd, hs, hf, he.symm⟩
  · rintro ⟨d, s, f, hd, hs, hf, he⟩
    exact ⟨d, hd, s, hs, f, hf, he.symm⟩

private theorem twice (a : Bool) (f : Bool → List Nat) (n : Nat)
    (bound : ∀ b, (f b).length ≤ n) : (both a f).length ≤ 2*n := by
  have := bound false
  have := bound true
  cases a <;> simp [both] <;> omega

theorem eight (dir : Bool) (sw : Bool → Bool) (fl : Bool → Bool → Bool)
    (hash : Bool → Bool → Bool → Nat) : (raw dir sw fl hash).length ≤ 8 := by
  unfold raw
  apply twice _ _ 4
  intro d
  apply twice _ _ 2
  intro s
  apply twice _ _ 1
  simp

def fresh (seen : List Nat) : List Nat → List Nat
  | [] => []
  | h :: hs => if h ∈ seen then fresh seen hs else h :: fresh (h :: seen) hs

theorem fresh_spec (hs seen : List Nat) :
    (fresh seen hs).Nodup ∧ (fresh seen hs).length ≤ hs.length ∧
    ∀ x, x ∈ fresh seen hs ↔ x ∈ hs ∧ x ∉ seen := by
  induction hs generalizing seen with
  | nil => simp [fresh]
  | cons h hs ih =>
    have a := ih seen
    have b := ih (h :: seen)
    clear ih
    rw [fresh]
    split <;> simp only [List.nodup_cons, List.length_cons, List.mem_cons] <;> grind

private theorem canonical_head (xs : List Nat) : (fresh [] xs).head? = xs.head? := by
  cases xs <;> simp [fresh]

-- Taking a prefix after removing repeats is equivalent to stopping once full.
def emit (cap : Nat) (hs : List Nat) := (fresh [] hs).take cap

theorem variants (dir : Bool) (sw : Bool → Bool) (fl : Bool → Bool → Bool)
    (hash : Bool → Bool → Bool → Nat) (cap : Nat) :
    let hs := raw dir sw fl hash
    let out := emit cap hs
    out.Nodup ∧ out.length ≤ min cap 8 ∧
      (0 < cap → out.head? = some (hash false false false)) ∧
      (8 ≤ cap → ∀ x, x ∈ out ↔ x ∈ hs) := by
  intro hs out
  have size : hs.length ≤ 8 := eight dir sw fl hash
  obtain ⟨nd, len, mem⟩ := fresh_spec hs []
  have head : hs.head? = some (hash false false false) := by simp [hs, raw, both]
  refine ⟨nd.sublist (List.take_sublist _ _), ?_, ?_, ?_⟩
  · simp only [out, emit, List.length_take]; omega
  · intro pos
    simp [out, emit, List.head?_take, show cap ≠ 0 by omega, canonical_head, head]
  · intro full x
    simp [out, emit, List.take_of_length_le (show (fresh [] hs).length ≤ cap by omega), mem]

-- Remaining-point swaps and edge reversal are the two independent
-- order choices after fixing the unique unordered longest edge.
def turn (reverse : Bool) (a b : Edge) := if reverse then choose b a else choose a b
def view (e : Rat) (swap : Bool) (p q : Point) :=
  if swap then canonical (mirror e q) (mirror e p) else canonical (mirror e p) (mirror e q)

theorem permutation (p q u v : Point) (e : Rat) (sign : e = 1 ∨ e = -1)
    (pq : separated p q) (uv : separated u v)
    (first : (ordered p q).1.x + eps < (ordered u v).1.x)
    (swap₁ swap₂ reverse : Bool) :
    turn reverse (view e swap₁ p q) (view e swap₂ u v) = ordered p q := by
  have a := canonical_invariant p q pq e sign
  have b := canonical_invariant u v uv e sign
  have h := direction _ _ first
  simp [view, turn, a, b, h]

theorem strict_bin (x : Rat) (i j : Int)
    (hi : -1 < 2*(1000*x - i) ∧ 2*(1000*x - i) < 1) (hj : rounded x j) : i = j := by
  unfold rounded at hj
  have a : i - 1 < j := by
    rw [← Rat.intCast_lt_intCast, Rat.intCast_sub, Rat.intCast_one]
    grind
  have b : j < i + 1 := by
    rw [← Rat.intCast_lt_intCast, Rat.intCast_add, Rat.intCast_one]
    grind
  omega

end Platesolver.Quad
