import Std

/-! calibration_drift_per_pulse, calibration_step_for_speed, measure_calibration_step
and lengthen_calibration_pulse. d = required drift / positive step count,
b = backlash drift / allowed steps (0 if disabled, RA-only gets 20x steps).
Pulse length is expressed in milliseconds. -/
namespace Guider.CalibrationStep

def bounds (d b : Rat) : Rat × Rat × Rat :=
  if 6*b/5 ≤ 4*d then (max (5*d/4) b, max (5*d/2) (6*b/5), 5*d)
  else (5*d/4, 5*d/2, 5*d)

theorem ordered (d b : Rat) (hd : 0 ≤ d) :
    (bounds d b).1 ≤ (bounds d b).2.1 ∧ (bounds d b).2.1 ≤ (bounds d b).2.2 := by
  unfold bounds
  split <;> simp only <;> grind

def rounded (x : Rat) := (x+1/2).floor

theorem rounding (x : Rat) : x-1/2 < (rounded x : Rat) ∧ (rounded x : Rat) ≤ x+1/2 := by
  have := Rat.floor_le (x+1/2)
  have := Rat.lt_floor_add_one (x+1/2)
  unfold rounded
  grind

def step (target speed : Rat) := rounded (min 2000 (max 50 (1000*target/speed)))

theorem round_interval (x : Rat) (lo hi : Int) (a : (lo : Rat)-1/2 ≤ x) (b : x ≤ hi) :
    lo ≤ rounded x ∧ rounded x ≤ hi := by
  have := rounding x
  have l : lo < rounded x + 1 := Rat.intCast_lt_intCast.mp (by grind)
  have r : rounded x < hi + 1 := Rat.intCast_lt_intCast.mp (by grind)
  omega

theorem limits (d v : Rat) : 50 ≤ step d v ∧ step d v ≤ 2000 := by
  apply round_interval
  · have eq : ((50 : Int) : Rat) = 50 := by decide +kernel
    grind
  · have eq : ((2000 : Int) : Rat) = 2000 := by decide +kernel
    grind

def select (d b speed : Rat) (ms : Int) :=
  let (lo,target,hi) := bounds d b
  if lo ≤ speed*ms/1000 ∧ speed*ms/1000 ≤ hi then ms else step target speed

theorem fits (d b v : Rat) (ms : Int)
    (h : (bounds d b).1 ≤ v*ms/1000 ∧ v*ms/1000 ≤ (bounds d b).2.2) :
    select d b v ms = ms := by simp [select, h]

def longer (ms : Int) (factor : Rat) :=
  rounded (min 2000 ((ms : Rat) * min 8 (max (3/2) factor)))

-- The natural-number variant strictly decreases on every retry. A further
-- failed measurement at 2000ms enters the terminal failure branch.
theorem progress (ms : Int) (f : Rat) (lo : 1 ≤ ms) (hi : ms < 2000) :
    ms < longer ms f ∧ longer ms f ≤ 2000 ∧
    (2000 - longer ms f).toNat < (2000 - ms).toNat := by
  have bound : (3:Rat)/2 ≤ min 8 (max (3/2) f) := by grind
  have pos : (1:Rat) ≤ ms := Rat.intCast_le_intCast.mpr lo
  have room : (ms : Rat) + 1 ≤ 2000 := by
    have h : ((ms+1 : Int) : Rat) ≤ 2000 := Rat.intCast_le_intCast.mpr (show ms+1 ≤ (2000:Int) by omega)
    grind
  have := Rat.mul_le_mul_of_nonneg_left bound (show 0 ≤ (ms : Rat) by grind)
  have eq : ((2000 : Int) : Rat) = 2000 := by decide +kernel
  have hh : ms+1 ≤ longer ms f ∧ longer ms f ≤ 2000 := by
    apply round_interval <;> grind
  omega

theorem replace (d b v : Rat) (ms : Int)
    (h : v*ms/1000 < (bounds d b).1 ∨ (bounds d b).2.2 < v*ms/1000) :
    select d b v ms = step (bounds d b).2.1 v ∧
    50 ≤ select d b v ms ∧ select d b v ms ≤ 2000 := by
  have := limits (bounds d b).2.1 v
  unfold select
  grind

def retry (ms : Int) (moved needed : Rat) : Option Int :=
  if ms < 2000 then some (longer ms (if 0 < moved then 3*needed/(2*moved) else 8))
  else none

-- Any sequence of successful increases has finite length.
inductive Sequence : Int → Nat → Prop
  | stop (ms : Int) : Sequence ms 0
  | next {ms x : Int} {n : Nat} {m d : Rat}
      (h : retry ms m d = some x) (t : Sequence x n) : Sequence ms (n+1)

theorem finite {ms : Int} {n : Nat} (h : Sequence ms n) (lo : 1 ≤ ms) :
    n ≤ (2000-ms).toNat := by
  induction h with
  | stop => omega
  | @next ms x n m d h t ih =>
    unfold retry at h
    split at h
    · have eq := Option.some.inj h
      have := progress ms (if 0 < m then 3*d/(2*m) else 8) lo (by omega)
      have := ih (by omega)
      omega
    · contradiction

end Guider.CalibrationStep
