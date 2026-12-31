import Std

/-! ao_quantize and guide_ao, AO_GUIDING.md. nearest models C round,
including ties away from zero. The accounting identity concerns requested
commands before hardware confirmation and between remainder resets. -/
namespace Guider.AOQuantization

def nearest (x : Rat) : Int := if 0 ≤ x then (x+1/2).floor else -(-x+1/2).floor

theorem error (x : Rat) : -1/2 ≤ x - nearest x ∧ x - nearest x ≤ 1/2 := by
  have := Rat.floor_le (x+1/2)
  have := Rat.lt_floor_add_one (x+1/2)
  have := Rat.floor_le (-x+1/2)
  have := Rat.lt_floor_add_one (-x+1/2)
  unfold nearest
  split <;> grind

def quantize (q u r : Rat) : Rat × Rat :=
  if 0 < q then
    let sent := q*nearest ((u+r)/q)
    (sent, u+r-sent)
  else ((nearest (1000*(u+r)) : Rat)/1000, 0)

theorem residual (q u r : Rat) (h : 0 < q) :
    -q/2 ≤ (quantize q u r).2 ∧ (quantize q u r).2 ≤ q/2 := by
  have e := error ((u+r)/q)
  have := Rat.mul_le_mul_of_nonneg_left e.1 (show 0 ≤ q by grind)
  have := Rat.mul_le_mul_of_nonneg_left e.2 (show 0 ≤ q by grind)
  have hx : (u+r)/q*q = u+r := Rat.div_mul_cancel (by grind)
  simp only [quantize, h, ↓reduceIte]
  grind

def run (q r : Rat) : List Rat → Rat × Rat
  | [] => (0,r)
  | u::us =>
    let step := quantize q u r
    let tail := run q step.2 us
    (step.1+tail.1,tail.2)

theorem accounting (q r : Rat) (xs : List Rat) (h : 0 < q) :
    (run q r xs).1 + (run q r xs).2 = xs.sum + r := by
  induction xs generalizing r with
  | nil => simp [run]
  | cons u us ih =>
    have := ih (quantize q u r).2
    rw [run, List.sum_cons]
    simp only [quantize, h, ↓reduceIte] at *
    grind

theorem continuous (q u r : Rat) (h : q ≤ 0) :
    (quantize q u r).2 = 0 ∧ ((quantize q u r).1 - (u+r)).abs ≤ 1/2000 := by
  have := error (1000*(u+r))
  simp only [quantize, ite_eq_right (show ¬0 < q by grind), Rat.abs]
  grind

-- guide_ao clamps u before rounding, resets r on saturation, failure or
-- deadband. Without grid alignment and half-quantum clearance a bound on
-- the clamped input alone does not bound the rounded command.
theorem travel (q pos u r lo hi : Rat) (h : 0 < q)
    (room : lo+q/2 ≤ pos+u+r ∧ pos+u+r ≤ hi-q/2) :
    lo ≤ pos+(quantize q u r).1 ∧ pos+(quantize q u r).1 ≤ hi := by
  have := residual q u r h
  simp only [quantize,h,↓reduceIte] at *
  grind

-- After quantizing, restrict an overrun to a whole number of steps
-- toward the stop. In continuous mode the output grid is 0.001 units.
def inward (room grid : Rat) : Rat := ((room/grid).floor : Rat)*grid

theorem inward_bound (room grid : Rat) (h : 0 ≤ room) (g : 0 < grid) :
    0 ≤ inward room grid ∧ inward room grid ≤ room := by
  have eq : room/grid*grid = room := Rat.div_mul_cancel (by grind)
  have div : 0 ≤ room/grid := Rat.le_of_mul_le_mul_right (by grind) g
  have floor : 0 ≤ (room/grid).floor := by
    have := Rat.lt_floor_add_one (room/grid)
    have hpos : (0 : Int) < (room/grid).floor + 1 := Rat.intCast_lt_intCast.mp (by grind)
    omega
  have := Rat.mul_le_mul_of_nonneg_right (Rat.floor_le (room/grid)) (show 0 ≤ grid by grind)
  exact ⟨Rat.mul_nonneg (Rat.intCast_nonneg.mpr floor) (by grind), by unfold inward; grind⟩

def limit (sent rem low high grid : Rat) : Rat × Rat :=
  if high < sent then (inward high grid,0)
  else if sent < low then (-inward (-low) grid,0)
  else (sent,rem)

-- low and high are remaining travel relative to the current position.
theorem after_rounding (pos lo hi sent rem g : Rat) (h : lo ≤ pos ∧ pos ≤ hi) (grid : 0 < g) :
    let actual := limit sent rem (lo-pos) (hi-pos) g
    lo ≤ pos+actual.1 ∧ pos+actual.1 ≤ hi ∧
    ((hi < pos+sent ∨ pos+sent < lo) → actual.2 = 0) := by
  have := inward_bound (hi-pos) g (by grind) grid
  have := inward_bound (-(lo-pos)) g (by grind) grid
  simp only [limit]
  split <;> try split
  all_goals simp only <;> grind

theorem half_tie : (quantize 1 1 (1/2)).1 = 2 ∧ (quantize 1 1 0).1 = 1 := by
  decide +kernel

def command (pos lo hi u r q : Rat) (dead : Bool) : Rat × Rat :=
  if dead then (0,0) else
  let low := lo-pos
  let high := hi-pos
  let reset := u < low ∨ high < u
  let bounded := max low (min high u)
  let result := quantize q bounded (if reset then 0 else r)
  limit result.1 result.2 low high (if 0 < q then q else 1/1000)

theorem safe (pos lo hi u r q : Rat) (dead : Bool) (h : lo ≤ pos ∧ pos ≤ hi) :
    let sent := (command pos lo hi u r q dead).1
    lo ≤ pos+sent ∧ pos+sent ≤ hi := by
  by_cases off : dead = true
  · simp [command,off]; grind
  · have grid : 0 < (if 0 < q then q else (1:Rat)/1000) := by split <;> grind
    simp only [command,ite_eq_right off]
    exact (after_rounding pos lo hi _ _ _ h grid).imp_right And.left

theorem deadband (pos lo hi u r q : Rat) : command pos lo hi u r q true = (0,0) := by
  simp [command]

theorem corrected : command 9 (-10) 10 1 (1/2) 1 false = (1,0) ∧
    command (-9) (-10) 10 (-1) (-1/2) 1 false = (-1,0) := by decide +kernel

end Guider.AOQuantization
