import Std

/-! planner_safety_unsafe/report, safety_update and planner_hold_remaining
(DESIGN §12). Inputs are decoded light states, with delay in exact seconds.
Follow serialized updates of an owned, non-aborting EXECUTE_PLAN whose
exec state is outside NONE, PREPARING and POSTPONED.
The release test is necessary before work resumes. Other waits may remain. -/

namespace Planner.Safety

inductive Light where
  | unmonitored | safe | unsafeLight | missing
  deriving DecidableEq, Repr

structure State where
  light : Light
  seen : Bool
  previousReport : Bool
  lastUnsafe : Int
  hold : Bool
  deriving Repr

def blocked (light : Light) (missingSafe : Bool) : Bool :=
  light == .unsafeLight || (light == .missing && !missingSafe)

def report (light : Light) (missingSafe seen : Bool) : Bool :=
  light == .unsafeLight || (light == .missing && !missingSafe && seen)

def update (s : State) (light : Light) (missingSafe : Bool) (now : Int) : State :=
  let seen := s.seen || light == .safe || light == .unsafeLight
  let bad := report light missingSafe seen
  ⟨light, seen, bad, if bad || s.previousReport then now else s.lastUnsafe,
    s.hold || blocked light missingSafe⟩

def remaining (light : Light) (missingSafe : Bool) (last delay now : Int) : Int :=
  if blocked light missingSafe then -1
  else if light = .unmonitored then 0
  else max 0 (last + delay - now)

theorem release (light : Light) (missingSafe : Bool) (last delay now : Int) :
    remaining light missingSafe last delay now = 0 ↔
      light = .unmonitored ∨
      ((light = .safe ∨ (light = .missing ∧ missingSafe)) ∧ last + delay ≤ now) := by
  cases light <;> cases missingSafe <;> simp [remaining, blocked] <;> omega

theorem enters (s : State) (light : Light) (policy : Bool) (now delay : Int)
    (bad : blocked light policy) :
    let t := update s light policy now
    t.hold ∧ remaining t.light policy t.lastUnsafe delay now = -1 := by
  simp [update, bad, remaining]

/-- Every sample following an unsafe report resets the clock, including the
first safe one. Further updates cannot shorten the delay with monotone times. -/
theorem delay_after_report (s : State) (light : Light) (policy : Bool) (now delay later : Int)
    (prior : s.previousReport) (monitored : light ≠ .unmonitored) (early : later < now + delay) :
    remaining light policy (update s light policy now).lastUnsafe delay later ≠ 0 := by
  rw [Ne, release]
  simp [update, prior, monitored]
  omega

/-- Across any number of further observations with timestamps at least
the last report time, the release test cannot forget that delay. -/
theorem trace_delay (s : State) (policy : Bool) (samples : List (Light × Int))
    (stamp delay later : Int) (recent : stamp ≤ s.lastUnsafe) (early : later < stamp + delay)
    (clock : ∀ e ∈ samples, stamp ≤ e.2) :
    let t := samples.foldl (fun state e => update state e.1 policy e.2) s
    t.light ≠ .unmonitored → remaining t.light policy t.lastUnsafe delay later ≠ 0 := by
  induction samples generalizing s with
  | nil =>
    simp only [List.foldl_nil, Ne, release]
    intro monitored released
    rcases released with bad | late
    · exact monitored bad
    · omega
  | cons e es ih =>
    rw [List.forall_mem_cons] at clock
    rw [List.foldl_cons]
    apply ih _ _ clock.2
    simp only [update]
    split <;> omega

theorem persists (s : State) (held : s.hold) (policy : Bool) (samples : List (Light × Int)) :
    (samples.foldl (fun t entry => update t entry.1 policy entry.2) s).hold := by
  induction samples generalizing s with
  | nil => exact held
  | cons e es ih =>
    rw [List.foldl_cons]
    apply ih
    simp [update, held]

end Planner.Safety
