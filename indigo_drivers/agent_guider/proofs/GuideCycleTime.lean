import Std

/-! nominal_guide_cycle_time, update_guide_cycle_time and get_guide_cycle_time
in indigo_agent_guider.c. Time is in seconds. -/
namespace Guider.GuideCycleTime

def update (current old nominal elapsed : Rat) (rejects : Nat) : Rat × Rat × Nat :=
  let sample := max nominal elapsed
  let spike := 2*current < sample ∨ 2*sample < current
  if current ≤ 0 ∨ (nominal-old).abs > 1/1000 then (sample, nominal, 0)
  else if spike then
    if rejects < 3 then (current, old, rejects+1) else (sample, nominal, 0)
  else (current + (sample-current)/4, nominal, 0)

theorem used (nominal estimate : Rat) : nominal ≤ max nominal estimate := by grind

theorem smooth (x y : Rat) :
    min x y ≤ x+(y-x)/4 ∧ x+(y-x)/4 ≤ max x y := by grind

theorem settings (c old n t : Rat) (r : Nat) (h : (n-old).abs > 1/1000) :
    update c old n t r = (max n t, n, 0) := by simp [update, h]

theorem reseed (c old n t : Rat) (h : 0 < c) (same : (n-old).abs ≤ 1/1000)
    (spike : 2*c < max n t ∨ 2*max n t < c) :
    update c old n t 0 = (c, old, 1) ∧ update c old n t 1 = (c, old, 2) ∧
    update c old n t 2 = (c, old, 3) ∧ update c old n t 3 = (max n t, n, 0) := by
  simp [update, spike, show ¬ (c ≤ 0 ∨ (n-old).abs > 1/1000) by grind]

theorem boundary (c n : Rat) (h : 0 < c) (hn : n ≤ 2*c) (r : Nat) :
    update c n n (2*c) r = (c+c/4, n, 0) := by
  have hm : max n (2*c) = 2*c := by grind
  simp [update, hm, Rat.abs, Rat.sub_self]
  grind

theorem in_range (c old n t : Rat) (r : Nat) (started : 0 < c)
    (same : (n-old).abs ≤ 1/1000) (inliers : max n t ≤ 2*c ∧ c ≤ 2*max n t) :
    update c old n t r = (c + (max n t-c)/4,n,0) := by
  unfold update
  grind

-- A small change up to 1ms does not force reseeding. The raw stored
-- estimate may be below the new nominal, but get_guide_cycle_time clamps it.
theorem reported (c old n t : Rat) (r : Nat) :
    let sample := max n t
    let measured := (update c old n t r).1
    n ≤ max n measured ∧ max n measured ≤ max c sample := by
  simp only [update]
  split <;> try split
  all_goals grind

end Guider.GuideCycleTime
