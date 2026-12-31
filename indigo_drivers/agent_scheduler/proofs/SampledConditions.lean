import Std

/-! indigo_scheduler_points_check in indigo_agent_scheduler_sky.c. The sky
conditions are known only on points 300 seconds apart. `real t` says whether
they hold at second t, `real (i * 300)` is the sample of grid point i. An
interval is checked on every point from the one at or before its start to the
one at or after its end. Seconds and points count from the same origin. -/
namespace Scheduler.Sampled

/-- The check of the C code for a run from start to stop. -/
def Accepted (real : Int → Prop) (start stop : Int) : Prop :=
  ∀ i, start / 300 ≤ i → i ≤ (stop + 299) / 300 → real (i * 300)

/-- The conditions change at most once between two neighbouring points. -/
def OneChange (real : Int → Prop) : Prop :=
  ∀ i, ∃ c, (∀ t u, i * 300 ≤ t → t < c → i * 300 ≤ u → u < c → (real t ↔ real u)) ∧
    (∀ t u, c ≤ t → t ≤ (i + 1) * 300 → c ≤ u → u ≤ (i + 1) * 300 → (real t ↔ real u))

/-- With at most one change between points an accepted run is good at every
second. The point after the end catches a condition lost before the end. -/
theorem safe (real : Int → Prop) (start stop : Int) (change : OneChange real)
    (accepted : Accepted real start stop) (t : Int) (h : start ≤ t ∧ t ≤ stop) : real t := by
  by_cases point : t % 300 = 0
  · have := accepted (t / 300) (by omega) (by omega)
    rwa [show t / 300 * 300 = t by omega] at this
  · have before := accepted (t / 300) (by omega) (by omega)
    have after := accepted (t / 300 + 1) (by omega) (by omega)
    obtain ⟨c, low, high⟩ := change (t / 300)
    by_cases side : t < c
    · exact (low t (t / 300 * 300) (by omega) side (by omega) (by omega)).2 before
    · exact (high t ((t / 300 + 1) * 300) (by omega) (by omega) (by omega) (by omega)).2 after

/-- Without any assumption: a bad stretch inside an accepted run lies strictly
between two points, so it covers at most 299 consecutive seconds. -/
theorem violation_short (real : Int → Prop) (start stop a b : Int)
    (accepted : Accepted real start stop) (inside : start ≤ a ∧ a ≤ b ∧ b ≤ stop)
    (bad : ∀ t, a ≤ t → t ≤ b → ¬ real t) :
    a / 300 = b / 300 ∧ a % 300 ≠ 0 ∧ b - a + 1 ≤ 299 := by
  have start_off : a % 300 ≠ 0 := by
    intro h
    have := accepted (a / 300) (by omega) (by omega)
    rw [show a / 300 * 300 = a by omega] at this
    exact bad a (by omega) (by omega) this
  have same : a / 300 = b / 300 := by
    apply Classical.byContradiction
    intro h
    exact bad ((a / 300 + 1) * 300) (by omega) (by omega)
      (accepted (a / 300 + 1) (by omega) (by omega))
  omega

/-- Without any assumption: a run is accepted when the conditions really hold
from 299 seconds before its start to 299 seconds after its end. -/
theorem margin_enough (real : Int → Prop) (start stop : Int)
    (good : ∀ t, start - 299 ≤ t → t ≤ stop + 299 → real t) : Accepted real start stop := by
  intro i low high
  exact good _ (by omega) (by omega)

/-- The limit of the method: conditions lost for 40 seconds between two good
points are not seen, the run over them is accepted. -/
theorem short_loss_unseen :
    ∃ real : Int → Prop, Accepted real 0 300 ∧ ∀ t, 130 ≤ t → t < 170 → ¬ real t := by
  refine ⟨fun t => ¬ (130 ≤ t ∧ t < 170), ?_, ?_⟩
  · intro i low high
    show ¬ _
    omega
  · intro t low high
    show ¬ ¬ _
    omega

/-- The limit of the method: a run of 10 seconds fits into 40 good seconds
between two bad points, but every start there is refused. -/
theorem short_opening_missed :
    ∃ real : Int → Prop, (∀ t, 130 ≤ t → t ≤ 140 → real t) ∧
      ∀ start, 0 ≤ start → start < 300 → ¬ Accepted real start (start + 10) := by
  refine ⟨fun t => 130 ≤ t ∧ t < 170, ?_, ?_⟩
  · intro t low high
    show _ ∧ _
    omega
  · intro start low high accepted
    have : 130 ≤ start / 300 * 300 ∧ start / 300 * 300 < 170 := accepted (start / 300) (by omega) (by omega)
    omega

end Scheduler.Sampled
