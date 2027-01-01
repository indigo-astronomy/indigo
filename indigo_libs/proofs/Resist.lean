import Std

/-! indigo_guider_resist_switch_push and ..._response. Rat models exact
finite inputs and arithmetic, assuming exact signs of the two expansions.
Side is encoded as -1, 0 or 1. -/
namespace Resist
abbrev History := List Rat
def valid (h : History) (side : Int) := h.length ≤ 10 ∧ -1 ≤ side ∧ side ≤ 1

def push (h : History) (d : Rat) := (if h.length < 10 then h else h.drop 1) ++ [d]

theorem history (h : History) (s : Int) (d : Rat) (ok : valid h s) :
    valid (push h d) s ∧ (push h d).getLast? = some d ∧
    push h d = h.drop (h.length + 1 - 10) ++ [d] := by
  unfold valid push at *
  split
  · rw [show h.length+1-10 = 0 by omega]; simp; omega
  · rw [show h.length+1-10 = 1 by omega]; simp; omega

def mag (x : Rat) := if x < 0 then -x else x
def sign (x : Rat) : Int := if 0 < x then 1 else if x < 0 then -1 else 0
def vote (m x : Rat) : Int := if mag x > m then if x > 0 then 1 else -1 else 0
def votes (h : History) (m : Rat) := (h.map (vote m)).sum
abbrev worsening (h : History) := mag (h.take 3).sum < mag (h.reverse.take 3).sum

theorem tally (h : History) (m : Rat) :
    -(h.length : Int) ≤ votes h m ∧ votes h m ≤ h.length := by
  induction h <;> simp [votes, vote] at * <;> grind

theorem count_votes (h : History) (m : Rat) (hm : 0 ≤ m) :
    votes h m = (h.countP (· > m) : Int) - h.countP (· < -m) := by
  induction h <;> simp [votes, vote, mag, List.countP_cons] at * <;> grind

abbrev fast (s : Int) (d t : Rat) :=
  t > 0 ∧ s ≠ 0 ∧ sign d ≠ s ∧ mag d > t

def reset (n : Nat) (d : Rat) :=
  List.replicate (n - min 3 n) (0 : Rat) ++ List.replicate (min 3 n) d

abbrev reconsider (s v : Int) :=
  s = 0 ∨ (v ≠ 0 ∧ ((s > 0) ↔ ¬ (v > 0)))

def decideSide (h : History) (s : Int) (m d gain : Rat) : Int × Rat :=
  let v := votes h m
  let change := reconsider s v
  if change ∧ (v.natAbs < 3 ∨ ¬ worsening h) then (s,0)
  else
    let next := if change then (if v > 0 then 1 else -1) else s
    if next ≠ 0 ∧ sign d ≠ 0 ∧ sign d ≠ next then (next,0)
    else (next,-gain*d)

def respond (h : History) (s : Int) (m t gain : Rat) : History × Int × Rat :=
  match h.getLast? with
  | none => (h,s,0)
  | some d =>
    if mag d < m then (h,s,0)
    else if fast s d t then (reset h.length d, sign d, -gain*d)
    else (h,decideSide h s m d gain)

theorem invariant (h : History) (s : Int) (m t gain : Rat) (ok : valid h s) :
    let r := respond h s m t gain
    valid r.1 r.2.1 ∧ r.1.length = h.length := by
  have len : ∀ n d, (reset n d).length = n := by simp [reset]; intros; omega
  unfold valid respond at *
  split <;> grind [decideSide, sign]

theorem below_min (h : History) (s : Int) (m t gain d : Rat) (last : h.getLast? = some d)
    (small : mag d < m) : respond h s m t gain = (h,s,0) := by
  simp [respond,last,small]

theorem equality (m t d : Rat) (s : Int) :
    (mag d = m → vote m d = 0 ∧ ¬ mag d < m) ∧ (mag d = t ∨ t = 0 → ¬ fast s d t) := by
  unfold vote fast
  grind

theorem no_short_trend (h : History) (short : h.length ≤ 3) : ¬ worsening h := by
  unfold worsening
  rw [List.take_of_length_le short, List.take_of_length_le (by simpa using short), List.sum_reverse]
  grind

theorem veto (h : History) (s : Int) (m d gain : Rat) (change : reconsider s (votes h m))
    (stop : h.length ≤ 3 ∨ (votes h m).natAbs < 3 ∨ ¬ worsening h) :
    decideSide h s m d gain = (s,0) := by
  unfold decideSide
  grind [no_short_trend]

theorem change_side (h : History) (s : Int) (m d gain : Rat) (change : reconsider s (votes h m))
    (enough : 3 ≤ (votes h m).natAbs) (trend : worsening h) :
    (decideSide h s m d gain).1 = (if votes h m > 0 then 1 else -1) := by
  unfold decideSide
  grind

/-- The C comparison avoids both rounded magnitudes and multiplication. -/
theorem trend_signs (new old : Rat) :
    (sign (new-old) ≠ 0 ∧ sign (new-old) = sign (new+old)) ↔ mag old < mag new := by
  unfold sign mag
  grind

/-- A fast reversal overrides voting and trend at every history length,
including the drift exactly at min_move. -/
theorem immediate (h : History) (s : Int) (m t gain d : Rat)
    (last : h.getLast? = some d) (eligible : m ≤ mag d) (override : fast s d t) :
    respond h s m t gain = (reset h.length d, sign d, -gain*d) := by
  simp [respond, last, override, Rat.not_lt.mpr eligible]

theorem direction (h : History) (s : Int) (m t gain d : Rat) (last : h.getLast? = some d)
    (hg : 0 ≤ gain) :
    let r := respond h s m t gain
    r.2.2 ≠ 0 → r.2.1 = sign d ∧ r.2.2 = -gain*d ∧ sign r.2.2 = -sign d := by
  have opp : -gain*d ≠ 0 → d ≠ 0 ∧ sign (-gain*d) = -sign d := by
    intro nz
    have pos : 0 < gain := by grind
    have a := @Rat.mul_pos gain d pos
    have b := @Rat.mul_pos gain (-d) pos
    rw [Rat.mul_neg] at b
    unfold sign
    grind
  simp only [respond,last,decideSide,reconsider]
  grind [sign]

/-- Exactly min_move can still produce a correction on an established
side even though it casts no vote. -/
theorem equal_established (h : History) (s : Int) (m t gain d : Rat)
    (last : h.getLast? = some d) (eq : mag d = m) (same : sign d = s)
    (side : s ≠ 0) (tie : votes h m = 0) :
    respond h s m t gain = (h,s,-gain*d) := by
  simp [respond,last,fast,same,eq,decideSide,reconsider,tie,side]

end Resist
