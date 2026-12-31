import Std

/-! guide and guide_ao, INDIGO_GUIDER_CORRECTION_MODES.md and AO_GUIDING.md.
With ordered pulse limits the ordinary else-if and AO clamp-then-filter agree.
The AO reversal test operates on millisecond-rounded pulses. -/
namespace Guider.PulseLimits

inductive Mode | both | north | south | off

def seconds (x rate : Rat) := if rate = 0 then 0 else x/rate
def clip (x lo hi : Rat) :=
  if x > hi then hi else if x < -hi then -hi else if x.abs < lo then 0 else x

def filter (m : Mode) (v : Rat) :=
  match m with
  | .both => v
  | .north => max 0 v
  | .south => min 0 v
  | .off => 0

def extend (prev pulse extra : Rat) :=
  if prev < 0 ∧ pulse > 0 then pulse+extra
  else if prev > 0 ∧ pulse < 0 then pulse-extra else pulse

theorem zero (x : Rat) : seconds x 0 = 0 := by simp [seconds]

theorem signed (x v : Rat) (h : v ≠ 0) :
    seconds x v * v = x ∧ seconds x (-v) = -seconds x v := by
  unfold seconds; grind

theorem limited (x lo hi : Rat) (h : 0 ≤ hi) (m : Mode) :
    -hi ≤ filter m (clip x lo hi) ∧ filter m (clip x lo hi) ≤ hi := by
  cases m <;> simp only [filter, clip] <;> grind

def aoClip (x lo hi : Rat) :=
  let v := max (-hi) (min hi x)
  if v.abs < lo then 0 else v

theorem ordered_limits (x lo hi : Rat) (limits : 0 ≤ lo ∧ lo ≤ hi) :
    aoClip x lo hi = clip x lo hi ∧
    (clip x lo hi = 0 ∨ lo ≤ (clip x lo hi).abs) := by
  unfold aoClip clip Rat.abs
  grind

theorem subminimum (x lo hi : Rat) (limits : lo ≤ hi) (h : x.abs < lo) :
    clip x lo hi = 0 := by unfold clip Rat.abs; unfold Rat.abs at h; grind

def millis (x : Rat) :=
  if 0 ≤ x then ((1000*x+1/2).floor : Rat)/1000
  else -((-1000*x+1/2).floor : Rat)/1000

theorem display_error (x : Rat) : (millis x-x).abs ≤ 1/2000 := by
  have := Rat.floor_le (1000*x+1/2)
  have := Rat.lt_floor_add_one (1000*x+1/2)
  have := Rat.floor_le (-1000*x+1/2)
  have := Rat.lt_floor_add_one (-1000*x+1/2)
  unfold millis Rat.abs
  split <;> grind

-- guide extends unrounded seconds, guide_ao first rounds the filtered
-- command to milliseconds. Each uses the last nonzero command as prev.
theorem reversal (prev new extra : Rat) (h : 0 ≤ extra) :
    (prev < 0 ∧ 0 < new → extend prev new extra = new+extra) ∧
    (0 < prev ∧ new < 0 → extend prev new extra = new-extra) ∧
    (prev = 0 ∨ new = 0 → extend prev new extra = new) ∧
    new.abs ≤ (extend prev new extra).abs := by
  unfold extend Rat.abs
  grind

theorem ao_zero (prev x extra : Rat) (h : x.abs < 1/2000) :
    extend prev (millis x) extra = 0 := by
  have rounds (y : Rat) (hy : 0 ≤ y ∧ y < 1/2000) :
      (1000*y+1/2).floor = 0 := by
    have := Rat.floor_le (1000*y+1/2)
    have := Rat.lt_floor_add_one (1000*y+1/2)
    have l : (0 : Int) < (1000*y+1/2).floor + 1 := Rat.intCast_lt_intCast.mp (by grind)
    have u : (1000*y+1/2).floor < (1 : Int) := Rat.intCast_lt_intCast.mp (by grind)
    omega
  unfold Rat.abs at h
  have zero : millis x = 0 := by
    unfold millis
    split
    · rw [rounds x (by grind)]
      grind
    · rw [show -1000*x = 1000*(-x) by grind, rounds (-x) (by grind)]
      grind
  rw [zero]
  unfold extend
  grind

theorem modes (x : Rat) : 0 ≤ filter .north x ∧ filter .south x ≤ 0 ∧ filter .off x = 0 := by
  simp only [filter]; grind

theorem backlash (v b : Rat) (h : 0 < v) (hb : 0 < b) :
    extend (-v) v b > v ∧ extend v (-v) b < -v ∧ extend v v b = v ∧ extend v 0 b = 0 := by
  unfold extend; grind

-- Even after independent pulse saturation, two 0.9 s pulses at 10 px/s can
-- leave a radius-10 square: rational rotation c=4/5, s=3/5.
theorem rotated : let p := 10 * clip (seconds 12 10) 0 (9/10)
                  p = 9 ∧ p*(4/5) + p*(3/5) > 10 ∧ p*p + p*p > 10*10 := by
  decide +kernel

end Guider.PulseLimits
