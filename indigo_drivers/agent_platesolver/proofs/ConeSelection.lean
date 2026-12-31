import Std

/-!
# Position and parity hints (doc/PLATESOLVER.md)

`indigo_solver_cone_catalog` in indigo_solver.c and the positive RADIUS branch
in indigo_agent_platesolver.c. Angles here are in degrees. Model the exact
algebra with Rat and assume the indicated trigonometric identities at the
sample points. No implementation of transcendental functions is assumed.
-/

namespace Platesolver.Cone

structure Geometry where
  sin0 : Rat
  cos0 : Rat
  sin1 : Rat
  cos1 : Rat
  cosRA : Rat
  gap : Rat -- |dec1 - dec0|
  distance : Rat -- principal angular separation
  cos : Rat → Rat
  gapRange : 0 ≤ gap ∧ gap ≤ 180
  distRange : 0 ≤ distance ∧ distance ≤ 180
  latitudes : 0 ≤ cos0 ∧ 0 ≤ cos1
  longitude : cosRA ≤ 1
  difference : cos gap = sin0 * sin1 + cos0 * cos1
  spherical : cos distance = sin0 * sin1 + cos0 * cos1 * cosRA
  decreasing : ∀ a b, 0 ≤ a → a ≤ 180 → 0 ≤ b → b ≤ 180 → (cos b ≤ cos a ↔ a ≤ b)

variable (g : Geometry)

theorem declination_safe : g.gap ≤ g.distance := by
  rw [← g.decreasing _ _ g.gapRange.1 g.gapRange.2 g.distRange.1 g.distRange.2,
    g.difference, g.spherical]
  have h := Rat.mul_nonneg (Rat.mul_nonneg g.latitudes.1 g.latitudes.2)
    (show 0 ≤ 1 - g.cosRA by have := g.longitude; grind)
  grind

def marked (radius : Rat) : Prop :=
  180 ≤ radius ∨ (g.gap ≤ radius ∧
    g.cos radius ≤ g.sin0 * g.sin1 + g.cos0 * g.cos1 * g.cosRA)

theorem full_sky {r : Rat} (h : 180 ≤ r) : marked g r := .inl h

theorem angular {r : Rat} (h : 0 ≤ r) : marked g r ↔ g.distance ≤ r := by
  have hd := g.distRange
  by_cases large : 180 ≤ r
  · exact iff_of_true (full_sky g large) (by grind)
  have safe := declination_safe g
  unfold marked
  rw [← g.spherical, g.decreasing _ _ hd.1 hd.2 h (by grind)]
  grind

theorem monotone {r s : Rat} (hr : 0 ≤ r) (hs : r ≤ s) : marked g r → marked g s := by
  rw [angular g hr, angular g (by grind : 0 ≤ s)]
  grind

-- Extent is half the scaled diagonal or the selected index scale.
def eligible (hint extent : Rat) : Prop := 0 < hint → marked g (hint + extent)

theorem disabled (extent : Rat) : eligible g 0 extent := by unfold eligible; grind

theorem enabled {hint extent : Rat} (h : 0 < hint) (e : 0 ≤ extent) :
    eligible g hint extent ↔ g.distance ≤ hint + extent := by
  rw [eligible, angular g (by grind : 0 ≤ hint + extent)]
  exact ⟨fun f => f h, fun m _ => m⟩

theorem expanded_full {hint extent : Rat} (h : 180 ≤ hint + extent) :
    eligible g hint extent := fun _ => full_sky g h

end Platesolver.Cone
