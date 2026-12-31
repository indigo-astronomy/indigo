import Std

/-! indigo_gp_guider.c: stage_gate, stages_period_convergence, compute_blend_weight,
session_start, dithered, dither_settle_done, gp_result. See
INDIGO_GUIDER_CORRECTION_MODES.md and INDIGO_GUIDER_DITHERING.md.
PPEC enables only the worm, MKGP also enables an extra stage. No GP inference. -/
namespace Guider.PredictivePEC

def clamp (x : Rat) := max 0 (min 1 x)
def gate (worm enabled : Bool) (strength : Rat) :=
  if !enabled then 0 else if worm then 1 else clamp ((strength-15/100)/(20/100))

def confidence (tracking : Bool) (gateValue disagreement : Rat) :=
  if tracking && decide (0 < gateValue) then clamp ((45/100-disagreement)/(42/100)) else 1

def blend (n : Nat) (period ramp worm extra : Rat) :=
  if n ≤ 10 ∨ period ≤ 0 then 0 else clamp ramp * min worm extra

theorem gated (x : Rat) : gate true true x = 1 ∧ gate false false x = 0 ∧
    (x ≤ 15/100 → gate false true x = 0) ∧ (35/100 ≤ x → gate false true x = 1) := by
  simp [gate,clamp]; grind

theorem bounded (n : Nat) (p r w e dw de : Rat) (a b : Bool) :
    let k := blend n p r (confidence a w dw) (confidence b e de)
    0 ≤ k ∧ k ≤ 1 := by
  have unit (t : Bool) (g d : Rat) : 0 ≤ confidence t g d ∧ confidence t g d ≤ 1 := by
    unfold confidence clamp; grind
  have := unit a w dw
  have := unit b e de
  have hr : 0 ≤ clamp r ∧ clamp r ≤ 1 := by unfold clamp; grind
  let c := min (confidence a w dw) (confidence b e de)
  have := Rat.mul_nonneg hr.1 (show 0 ≤ c by unfold c; grind)
  have := Rat.mul_le_mul_of_nonneg_left (show c ≤ 1 by unfold c; grind) hr.1
  unfold blend
  grind

theorem pinned (g d : Rat) (t : Bool) :
    confidence false g d = 1 ∧ confidence t 0 d = 1 := by simp [confidence]

-- delta is elapsed plus the normalized signed slew in gear seconds.
def retain (valid : Bool) (old now : Int) (delta pct period : Rat) :=
  decide (valid ∧ old ≠ 0 ∧ old = now ∧ 0 ≤ delta ∧ delta.abs < pct/100*period)

def restart (keep : Bool) (phase slew : Rat) : Rat × Nat :=
  if keep then (phase+slew,4) else (0,0)

theorem reset (valid : Bool) (o n : Int) (d k p phase slew : Rat)
    (h : ¬valid ∨ o = 0 ∨ o ≠ n ∨ d < 0 ∨ k/100*p ≤ d.abs) :
    restart (retain valid o n d k p) phase slew = (0,0) := by
  unfold restart retain
  grind

theorem resumed (o : Int) (d k p phase slew : Rat)
    (h : o ≠ 0 ∧ 0 ≤ d ∧ d.abs < k/100*p) :
    restart (retain true o o d k p) phase slew = (phase+slew,4) := by
  simp [restart,retain,h.1,h.2.1,h.2.2]

-- The agent queues projected increments (pixel delta divided by signed rate).
def shift (phase old new rate : Rat) :=
  if rate = 0 then phase else phase + (new-old)/rate

theorem successive (t a b c v : Rat) :
    shift (shift t a b v) b c v = shift t a c v := by
  unfold shift; split <;> grind

theorem raOnly : shift (shift 0 0 5 2) 5 (-5) 2 = -(5/2) := by decide +kernel

-- A zero effective count is inactive. The C setter can set dither_steps
-- to one even then, but gp_result consults dithering_active first.
def effective (active : Bool) (steps : Nat) := if active then steps else 0
def remaining (success : Bool) (steps : Nat) :=
  if success && decide (0 < steps) then 1 else steps
def tick (steps : Nat) := (decide (steps > 0), steps-1)

theorem settle (active success : Bool) (n : Nat) (inv : active → 0 < n) :
    effective active (if success then 1 else n) =
    remaining success (effective active n) := by
  cases active <;> cases success <;> simp [effective,remaining] at * <;> omega

def prediction (multi wormTrack extraTrack : Bool) (n : Nat)
    (p ramp d₀ strength d₁ : Rat) :=
  blend n p ramp (confidence wormTrack 1 d₀)
    (confidence extraTrack (gate false multi strength) d₁)

theorem no_extra (multi track : Bool) (n : Nat) (p ramp d₀ strength d₁ : Rat)
    (quiet : multi = false ∨ strength ≤ 15/100) :
    prediction multi track true n p ramp d₀ strength d₁ =
      prediction false track false n p ramp d₀ 0 0 := by
  have g : gate false multi strength = 0 := by
    rcases quiet with off | small
    · subst multi; simp [gate]
    · cases multi
      · simp [gate]
      · exact (gated strength).2.2.1 small
  simp [prediction, g, confidence]

theorem divergent (n : Nat) (p ramp d₀ strength d₁ : Rat)
    (loud : 35/100 ≤ strength) (bad : 45/100 ≤ d₁) :
    prediction true false true n p ramp d₀ strength d₁ = 0 := by
  have cg : confidence true 1 d₁ = 0 := by simp [confidence,clamp]; grind
  rw [prediction, (gated strength).2.2.2 loud, cg]
  simp [blend, confidence, show min (1:Rat) 0 = 0 by decide +kernel]

theorem phase_delta (x y oldX oldY c s t v : Rat) (hv : v ≠ 0) :
    shift t (oldX*c+oldY*s) (x*c+y*s) v =
    t + ((x-oldX)*c+(y-oldY)*s)/v := by
  unfold shift
  grind

-- Repeated fallback responses without another signal. The final step
-- still uses proportional control even though it clears the active flag.
def ticks (n : Nat) : Nat → Nat
  | 0 => n
  | k+1 => (tick (ticks n k)).2

theorem countdown (n k : Nat) : ticks n k = n-k := by
  induction k with
  | zero => rfl
  | succ k ih => simp only [ticks,tick,ih]; omega

theorem no_signal (k : Nat) :
    (tick (ticks 60 k)).1 = true ↔ k < 60 := by
  rw [countdown]
  simp [tick]
  omega

-- Pending gear time can coalesce multiple writes at different rates.
-- Draining applies the change once. Starting either output clears it.
def drain (phase pending : Rat) (queued : Bool) : Rat × Rat × Bool :=
  if queued then (phase+pending,0,false) else (phase,0,false)

theorem coalesced (a b c t u v : Rat) (hu : u ≠ 0) (hv : v ≠ 0) :
    let first := drain t ((b-a)/u+(c-b)/v) true
    first.1 = shift (shift t a b u) b c v ∧ drain first.1 first.2.1 first.2.2 = first := by
  simp [drain,shift,hu,hv]
  grind

theorem early (k : Nat) (h : k < 60) :
    tick (remaining true (ticks 60 k)) = (true,0) := by
  rw [countdown]
  simp [remaining,tick,show 0 < 60-k by omega]

theorem late (k : Nat) (h : 60 ≤ k) :
    tick (remaining true (ticks 60 k)) = (false,0) := by
  rw [countdown,show 60-k = 0 by omega]
  rfl

-- update_gp sizes all three arrays from the rebased final sample,
-- clamping before converting to an integer even for a negative shift.
def capacity (endpoint : Rat) :=
  min 2048 (max 1 ((endpoint/5).ceil+1).toNat)

theorem capacity_limit (endpoint : Rat) :
    1 ≤ capacity endpoint ∧ capacity endpoint ≤ 2048 := by unfold capacity; omega

-- regularize_dataset control flow. Return indices written to each array
-- and a success flag. A false result leaves inference on the previous GP.
def grid (cap j : Nat) (ts : List Rat) : List Nat × Bool :=
  match ts with
  | [] => ([],true)
  | t::rest =>
    if t < 5*j then grid cap j rest
    else if cap ≤ j then ([],false)
    else
      let out := grid cap (j+1) (t::rest)
      (j::out.1,out.2)
termination_by (ts.length, cap-j)
decreasing_by all_goals simp_wf; omega

theorem grid_safe (cap j : Nat) (ts : List Rat) :
    ∀ k ∈ (grid cap j ts).1, j ≤ k ∧ k < cap := by
  fun_induction grid cap j ts <;> simp_all <;> grind

theorem descending : grid (capacity 5) 0 [0,10,5] = ([0,1],false) := by
  simp [grid,show capacity 5 = 2 by decide +kernel]
  decide +kernel

end Guider.PredictivePEC
