import Std

/-! indigo_guider_resist_switch_response, INDIGO_GUIDER_CORRECTION_MODES.md.
A full ten-element history starts padded with zeros. -/
namespace Guider.ResistSwitch

def sign (x : Rat) : Int := if 0 < x then 1 else if x < 0 then -1 else 0
def vote (m x : Rat) := if m < x.abs then sign x else 0
def votes (m : Rat) (xs : List Rat) := (xs.map (vote m)).sum
def fast (side : Int) (f x : Rat) : Prop :=
  f > 0 ∧ side ≠ 0 ∧ sign x ≠ side ∧ x.abs > f

def reconsider (side v : Int) : Prop :=
  side = 0 ∨ (v ≠ 0 ∧ ¬(side > 0 ↔ v > 0))

def choose (side v : Int) (old fresh : Rat) : Int :=
  if side = 0 ∨ (v ≠ 0 ∧ ¬(side > 0 ↔ v > 0)) then
    if v.natAbs < 3 ∨ fresh.abs ≤ old.abs then 0 else if v > 0 then 1 else -1
  else side

def pulse (side : Int) (m x a : Rat) :=
  if x.abs < m ∨ side = 0 ∨ sign x ≠ side then 0 else -a*x

theorem boundary (x a : Rat) (h : sign x ≠ 0) :
    vote x.abs x = 0 ∧ pulse (sign x) x.abs x a = -a*x ∧ ¬fast 1 x.abs x := by
  unfold vote pulse fast
  grind

theorem required (s v : Int) (x y : Rat) (h : reconsider s v)
    (move : choose s v x y ≠ 0) : 3 ≤ v.natAbs ∧ x.abs < y.abs := by
  unfold reconsider at h
  unfold choose at move
  grind

theorem wrong_side (s : Int) (m x a : Rat) (h : sign x ≠ s) :
    pulse s m x a = 0 := by simp [pulse, h]

-- The fast path clears seven entries and replaces the last three by x.
theorem fast_votes (m x : Rat) (hm : 0 ≤ m) (hx : m < x.abs) :
    votes m ([0,0,0,0,0,0,0,x,x,x]) = 3*sign x := by
  simp [votes, vote, hx, Rat.abs_of_nonneg (show (0:Rat) ≤ 0 by decide)]
  grind

theorem fast_side (x : Rat) (hx : x ≠ 0) :
    choose 0 (3*sign x) 0 (x+x+x) = sign x := by
  unfold choose sign Rat.abs
  split <;> split <;> grind

-- Rejection during reconsideration suppresses this pulse while keeping
-- the established side. A fast reset clears the side before that vote.
def frame (side : Int) (m f x a : Rat) (history : List Rat) : Int × Rat :=
  if x.abs < m then (side,0) else
  let reset := decide (f > 0 ∧ side ≠ 0 ∧ sign x ≠ side ∧ x.abs > f)
  let xs := if reset then [0,0,0,0,0,0,0,x,x,x] else history
  let base := if reset then 0 else side
  let chosen := choose base (votes m xs) (xs.take 3).sum (xs.reverse.take 3).sum
  (if chosen = 0 then base else chosen, pulse chosen m x a)

theorem fast_switch (s : Int) (m f x a : Rat) (xs : List Rat)
    (h : fast s f x) (hm : 0 ≤ m) (large : m < x.abs) :
    frame s m f x a xs = (sign x,-a*x) := by
  unfold fast at h
  have nz : x ≠ 0 := by intro e; subst x; simp [Rat.abs] at large; grind
  have signNZ : sign x ≠ 0 := by unfold sign; grind
  have hreset : decide (f > 0 ∧ s ≠ 0 ∧ sign x ≠ s ∧ x.abs > f) = true := decide_eq_true h
  have old : ([0,0,0,0,0,0,0,x,x,x].take 3).sum = 0 := by simp; grind
  have fresh : ([0,0,0,0,0,0,0,x,x,x].reverse.take 3).sum = x+x+x := by simp; grind
  have on : ¬x.abs < m := by grind
  simp only [frame, ite_eq_right on, hreset, ↓reduceIte, old, fresh,
    fast_votes m x hm large, fast_side x nz]
  simp [pulse,on,signNZ]

-- Above the threshold each sample contributes one vote to its own side.
theorem tally (m : Rat) (nonneg : 0 ≤ m) (xs : List Rat) :
    votes m xs = ((xs.filter (fun x => decide (m < x))).length : Int) -
      ((xs.filter (fun x => decide (x < -m))).length : Int) := by
  induction xs with
  | nil => simp [votes]
  | cons x xs ih =>
    rw [votes,List.map_cons,List.sum_cons,← votes,ih]
    simp only [List.filter_cons,decide_eq_true_eq,vote,sign,Rat.abs]
    split <;> (try split) <;> (try split) <;> grind

theorem keep (side v : Int) (old fresh : Rat) (h : ¬ reconsider side v) :
    choose side v old fresh = side := by
  unfold reconsider at h
  simp [choose,h]

theorem switch (side v : Int) (old fresh : Rat) (h : reconsider side v)
    (quorum : 3 ≤ v.natAbs) (worse : old.abs < fresh.abs) :
    choose side v old fresh = (if 0 < v then 1 else -1) := by
  unfold reconsider at h
  unfold choose
  grind

end Guider.ResistSwitch
