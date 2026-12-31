import Std

/-! Integer part of flip_pause and run_flip (DESIGN §7.5).
All inputs are rounded micro-hours. Advance is micro_hours(duration * sidereal_rate / 3600).
For a fixed target the RA change is zero. -/

namespace Planner.Flip

def pause (ha advance deltaRA offset : Int) : Int :=
  let finish := ha + advance - deltaRA
  if ha ≥ 0 ∨ finish < offset then -1
  else if offset ≥ 0 then 0
  else -(if ha > offset then ha else offset)

def run (enabled target : Bool) (ha advance deltaRA offset : Int) : Int :=
  if !enabled || !target then -1 else pause ha advance deltaRA offset

theorem flips (enabled target : Bool) (ha advance deltaRA offset : Int) :
    0 ≤ run enabled target ha advance deltaRA offset ↔
      enabled = true ∧ target = true ∧ ha < 0 ∧ offset + deltaRA ≤ ha + advance := by
  cases enabled <;> cases target <;> simp [run, pause] <;> omega

theorem loss (ha advance deltaRA offset : Int) (flipping : 0 ≤ pause ha advance deltaRA offset) :
    pause ha advance deltaRA offset = max 0 (min (-ha) (-offset)) := by
  simp only [pause] at *
  omega

theorem boundary (ha deltaRA offset : Int) (east : ha < 0) :
    pause ha (offset + deltaRA - ha - 1) deltaRA offset = -1 ∧
    0 ≤ pause ha (offset + deltaRA - ha) deltaRA offset := by
  simp only [pause]
  omega

end Planner.Flip
