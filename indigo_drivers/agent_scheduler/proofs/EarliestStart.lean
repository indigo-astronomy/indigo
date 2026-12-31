import Std
import NightlyWindow
import SampledConditions

/-! indigo_scheduler_points_build, _points_check and _points_next in
indigo_agent_scheduler_sky.c with their helper next_candidate, and
indigo_scheduler_run_interrupted in indigo_agent_scheduler_plan.c.
Times are absolute integer seconds, point i of the sky grid is at i * 300, so
the grid from point first to point last starts at sky->start. The time window
is exact to the second, the sky conditions are the values on the points. -/
namespace Scheduler.Earliest

structure Task where
  good : Int → Bool          -- indigo_scheduler_sky_point_ok() on a point
  first : Int                -- the points of the grid
  last : Int
  duration : Int
  positive : 0 < duration
  window : Int → Bool        -- indigo_scheduler_window_ok() of a run from this start
  opening : Int → Option Int -- the opening of the window next_candidate() takes after a time

variable (q : Task)

/-- points->next_bad[i], last + 1 for none. -/
def nextBad (i : Int) : Int :=
  if q.last < i then q.last + 1 else if q.good i then nextBad (i + 1) else i
termination_by (q.last + 1 - i).toNat
decreasing_by omega

/-- points->next_good[i], last + 1 for none. -/
def nextGood (i : Int) : Int :=
  if q.last < i then q.last + 1 else if q.good i then i else nextGood (i + 1)
termination_by (q.last + 1 - i).toNat
decreasing_by omega

/-- The last point a run from t is checked on. -/
def lastPoint (t : Int) : Int := (t + q.duration + 299) / 300

/-- indigo_scheduler_points_ok() of a run from t, the check of the selection. -/
def check (t : Int) : Bool :=
  q.window t && decide (q.first * 300 ≤ t ∧ t + q.duration ≤ q.last * 300 ∧
    lastPoint q t < nextBad q (t / 300))

/-- The next start the loop of indigo_scheduler_points_next() tries. -/
def next (t : Int) : Int :=
  let point := t - t % 300 + 300
  let bad := nextBad q (t / 300)
  let after := if bad ≤ lastPoint q t ∧ bad ≤ q.last then max point (nextGood q bad * 300) else point
  match q.opening t with
  | some w => if t < w ∧ w < after then w else after
  | none => after

theorem next_later (t : Int) : t < next q t := by
  unfold next
  dsimp only
  repeat' split
  all_goals omega

/-- indigo_scheduler_points_next(), limit is the end of the grid or earlier. -/
def search (limit t : Int) : Option Int :=
  if t + q.duration ≤ limit then
    if check q t then some t else search limit (next q t)
  else none
termination_by (limit - t).toNat
decreasing_by
  have := next_later q t
  have := q.positive
  omega

theorem nextBad_spec (i : Int) (h : i ≤ q.last + 1) :
    i ≤ nextBad q i ∧ nextBad q i ≤ q.last + 1 ∧
    (∀ j, i ≤ j → j < nextBad q i → q.good j = true) ∧
    (nextBad q i ≤ q.last → q.good (nextBad q i) = false) := by
  fun_induction nextBad q i with
  | case1 i out => exact ⟨h, by omega, fun j _ _ => by omega, fun _ => by omega⟩
  | case2 i inside good ih =>
    obtain ⟨a, b, c, d⟩ := ih (by omega)
    refine ⟨by omega, b, fun j low high => ?_, d⟩
    by_cases e : j = i
    · subst e; exact good
    · exact c j (by omega) high
  | case3 i inside bad => exact ⟨by omega, by omega, fun j _ _ => by omega, fun _ => by simpa using bad⟩

theorem nextGood_spec (i : Int) (j : Int) (low : i ≤ j) (high : j < nextGood q i) (inside : j ≤ q.last) :
    q.good j = false := by
  fun_induction nextGood q i with
  | case1 i out => omega
  | case2 i _ good => omega
  | case3 i _ bad ih =>
    by_cases e : j = i
    · subst e; simpa using bad
    · exact ih (by omega) high

/-- The check in plain words: the window holds, the run is on the grid and every
point from the one at or before its start to the one at or after its end is good. -/
theorem check_iff (t : Int) : check q t = true ↔ q.window t = true ∧ q.first * 300 ≤ t ∧
    t + q.duration ≤ q.last * 300 ∧ ∀ i, t / 300 ≤ i → i ≤ lastPoint q t → q.good i = true := by
  have pos := q.positive
  simp only [check, Bool.and_eq_true, decide_eq_true_eq]
  constructor
  · rintro ⟨w, a, b, c⟩
    have spec := nextBad_spec q (t / 300) (by omega)
    exact ⟨w, a, b, fun i low high => spec.2.2.1 i low (by omega)⟩
  · rintro ⟨w, a, b, c⟩
    have spec := nextBad_spec q (t / 300) (by omega)
    refine ⟨w, a, b, ?_⟩
    apply Classical.byContradiction
    intro h
    have reach : lastPoint q t ≤ q.last := by unfold lastPoint; omega
    have := c (nextBad q (t / 300)) spec.1 (by omega)
    rw [spec.2.2.2 (by omega)] at this
    contradiction

/-- An accepted run passes the check of SampledConditions: with conditions that
change at most once between two points it is good at every second. -/
theorem accepted_safe (real : Int → Prop) (samples : ∀ i, q.good i = true ↔ real (i * 300))
    (change : Sampled.OneChange real) (t : Int) (ok : check q t = true) (u : Int)
    (inside : t ≤ u ∧ u ≤ t + q.duration) : real u := by
  have points := ((check_iff q t).1 ok).2.2.2
  exact Sampled.safe real t (t + q.duration) change
    (fun i low high => (samples i).1 (points i low high)) u inside

/-- A window that holds at r holds at an earlier p too, or it opened between
them. The loop knows the first opening after every time, except openings that
are grid points, which it tries anyway. -/
structure Opens (Opening : Int → Prop) : Prop where
  between : ∀ p r, p ≤ r → q.window r = true →
    q.window p = true ∨ ∃ o, Opening o ∧ p < o ∧ o ≤ r ∧ q.window o = true
  known : ∀ t o, Opening o → t < o → o % 300 = 0 ∨ ∃ w, q.opening t = some w ∧ t < w ∧ w ≤ o

/-- Every start the loop steps over is refused by the check. -/
theorem skipped {Opening : Int → Prop} (opens : Opens q Opening) (t r : Int)
    (inside : q.first * 300 ≤ t) (failed : check q t = false)
    (low : t < r) (high : r < next q t) : check q r = false := by
  cases ok : check q r with
  | false => rfl
  | true =>
    exfalso
    have pos := q.positive
    obtain ⟨window, _, fits, points⟩ := (check_iff q r).1 ok
    have below : ∀ w, q.opening t = some w → t < w → r < w := by
      intro w hw later
      unfold next at high
      simp only [hw] at high
      split at high <;> omega
    -- a failing point inside the run from t is inside every run up to the next good one
    have cell : r < t - t % 300 + 300 := by
      apply Classical.byContradiction
      intro far
      have spec := nextBad_spec q (t / 300) (by omega)
      have bound : r < if nextBad q (t / 300) ≤ lastPoint q t ∧ nextBad q (t / 300) ≤ q.last then
          max (t - t % 300 + 300) (nextGood q (nextBad q (t / 300)) * 300) else t - t % 300 + 300 := by
        unfold next at high
        dsimp only at high
        split at high
        · split at high <;> omega
        · exact high
      split at bound
      · rename_i jump
        by_cases early : r / 300 ≤ nextBad q (t / 300)
        · have := points (nextBad q (t / 300)) early (by unfold lastPoint at *; omega)
          rw [spec.2.2.2 jump.2] at this
          contradiction
        · have := points (r / 300) (by omega) (by unfold lastPoint; omega)
          rw [nextGood_spec q (nextBad q (t / 300)) (r / 300) (by omega) (by omega) (by omega)] at this
          contradiction
      · omega
    rcases opens.between t r (by omega) window with w | ⟨o, h, a, b, _⟩
    · have : check q t = true := by
        refine (check_iff q t).2 ⟨w, by omega, by omega, fun i c d => points i (by omega) ?_⟩
        unfold lastPoint at *
        omega
      rw [this] at failed
      contradiction
    · rcases opens.known t o h a with grid | ⟨w, e, c, d⟩
      · omega
      · have := below w e c
        omega

/-- The first start at or after t, ending by the limit, that the check accepts. -/
def Least (limit t s : Int) : Prop :=
  (t ≤ s ∧ s + q.duration ≤ limit ∧ check q s = true) ∧
  ∀ r, t ≤ r → r + q.duration ≤ limit → check q r = true → s ≤ r

/-- The search returns the first accepted start for every limit and every kind of
window, also a start between two points. Nothing in the last incomplete step is
lost: none means that there is no accepted start. -/
theorem search_least {Opening : Int → Prop} (opens : Opens q Opening) (limit t : Int)
    (inside : q.first * 300 ≤ t) :
    (∀ s, search q limit t = some s → Least q limit t s) ∧
    (search q limit t = none → ∀ r, t ≤ r → r + q.duration ≤ limit → check q r = false) := by
  fun_induction search q limit t with
  | case1 t fits ok =>
    refine ⟨fun s h => ?_, fun h => by contradiction⟩
    injection h with h
    subst h
    exact ⟨⟨by omega, fits, ok⟩, fun r a _ _ => a⟩
  | case2 t fits failed ih =>
    have later := next_later q t
    have off : check q t = false := by simpa using failed
    have near : ∀ r, t ≤ r → r < next q t → check q r = false := by
      intro r a b
      by_cases e : r = t
      · subst e; exact off
      · exact skipped q opens t r inside off (by omega) b
    obtain ⟨found, nothing⟩ := ih (by omega)
    refine ⟨fun s h => ?_, fun h r a b => ?_⟩
    · obtain ⟨sound, least⟩ := found s h
      refine ⟨⟨by omega, sound.2⟩, fun r a b c => ?_⟩
      by_cases e : r < next q t
      · rw [near r a e] at c; contradiction
      · exact least r (by omega) b c
    · by_cases e : r < next q t
      · exact near r a e
      · exact nothing h r (by omega) b
  | case3 t out => exact ⟨fun s h => by contradiction, fun _ r a b => by omega⟩

/-- An absolute window that opens at start, with or without an end. -/
theorem absolute_opens (start : Int) (stop : Option Int)
    (w : ∀ t, q.window t = true ↔ start ≤ t ∧ ∀ e, stop = some e → t + q.duration ≤ e)
    (o : ∀ t, q.opening t = some start) : Opens q (fun x => x = start) := by
  refine ⟨fun p r le h => ?_, fun t x h later => .inr ⟨start, o t, by omega, by omega⟩⟩
  have hr := (w r).1 h
  by_cases c : start ≤ p
  · exact .inl ((w p).2 ⟨c, fun e he => by have := hr.2 e he; omega⟩)
  · exact .inr ⟨start, rfl, by omega, hr.1, (w start).2 ⟨by omega, fun e he => by have := hr.2 e he; omega⟩⟩

/-- No window, or an absolute one with only an end. -/
theorem unopened_opens (stop : Option Int)
    (w : ∀ t, q.window t = true ↔ ∀ e, stop = some e → t + q.duration ≤ e) :
    Opens q (fun _ => False) := by
  refine ⟨fun p r le h => ?_, fun _ _ h => h.elim⟩
  exact .inl ((w p).2 fun e he => by have := (w r).1 h e he; omega)

/-- The window of a nightly task, minutes of the day. -/
def Nightly (opening closing : Int) : Prop :=
  0 ≤ opening ∧ opening < 1440 ∧ 0 ≤ closing ∧ closing ≤ 1440 ∧ ∀ t, q.window t = true ↔
    ∃ stop, Nightly.occurrence opening closing t = some stop ∧ t + q.duration ≤ stop

/-- The first opening of a nightly window after t, as next_candidate() computes it. -/
def nightlyOpening (opening t : Int) : Int :=
  let today := t - t % 86400 + opening * 60
  if today ≤ t then today + 86400 else today

/-- A nightly window. Without a start it opens at midnight, a grid point, and
next_candidate() takes no opening. -/
theorem nightly_opens (opening closing : Int) (n : Nightly q opening closing)
    (o : (∀ t, q.opening t = some (nightlyOpening opening t)) ∨ opening = 0) :
    Opens q (fun o => ∃ d, o = d * 86400 + opening * 60) := by
  obtain ⟨a, b, c, e, w⟩ := n
  refine ⟨fun p r le h => ?_, ?_⟩
  · obtain ⟨stop, occurs, fits⟩ := (w r).1 h
    obtain ⟨d, hd⟩ := (Nightly.correct opening closing r stop ⟨a, b⟩ ⟨c, e⟩).1 occurs
    have here : ∀ x, d * 86400 + opening * 60 ≤ x → x ≤ r → q.window x = true := by
      intro x low high
      refine (w x).2 ⟨stop, (Nightly.correct opening closing x stop ⟨a, b⟩ ⟨c, e⟩).2 ⟨d, ?_⟩, by omega⟩
      have := q.positive
      unfold Nightly.Window Nightly.day at *
      exact ⟨hd.1, low, by omega⟩
    have start : d * 86400 + opening * 60 ≤ r := by
      unfold Nightly.Window Nightly.day at hd; exact hd.2.1
    by_cases x : d * 86400 + opening * 60 ≤ p
    · exact .inl (here p x le)
    · exact .inr ⟨_, ⟨d, rfl⟩, by omega, start, here _ (by omega) start⟩
  · rintro t x ⟨d, hd⟩ later
    rcases o with known | midnight
    · refine .inr ⟨_, known t, ?_, ?_⟩ <;> (unfold nightlyOpening; dsimp only; split <;> omega)
    · left; omega

/-- A nightly window may open on any minute: the search still returns the first
accepted start, for every limit. -/
theorem nightly_least (opening closing limit t : Int) (n : Nightly q opening closing)
    (o : (∀ t, q.opening t = some (nightlyOpening opening t)) ∨ opening = 0)
    (inside : q.first * 300 ≤ t) :
    (∀ s, search q limit t = some s → Least q limit t s) ∧
    (search q limit t = none → ∀ r, t ≤ r → r + q.duration ≤ limit → check q r = false) :=
  search_least q (nightly_opens q opening closing n o) limit t inside

/-- indigo_scheduler_run_interrupted(), none stands for the time 0. -/
def interrupted (start duration : Int) (urgent : Option Int) : Prop :=
  ∃ u, urgent = some u ∧ start + duration > u

/-- An urgent task cannot start while an ordinary run is in progress that was
allowed by the forecast of the urgent task: the selection uses the same check. -/
theorem no_surprise (limit now duration : Int) (urgent : Option Int)
    (forecast : (∀ u, urgent = some u → Least q limit now u) ∧
      (urgent = none → ∀ r, now ≤ r → r + q.duration ≤ limit → check q r = false))
    (allowed : ¬ interrupted now duration urgent) (t : Int)
    (running : now ≤ t ∧ t < now + duration) (fits : t + q.duration ≤ limit) :
    check q t = false := by
  cases h : urgent with
  | none => exact forecast.2 h t running.1 fits
  | some u =>
    cases c : check q t with
    | false => rfl
    | true =>
      have := (forecast.1 u h).2 t running.1 fits c
      exact (allowed ⟨u, h, by omega⟩).elim

/-- The case reported for the Planner: planning at 0, a run of 10 seconds, the
window opens at 30 and the search ends at 45, before the next point. -/
def reported : Task where
  good := fun _ => true
  first := 0
  last := 576
  duration := 10
  positive := by omega
  window := fun t => decide (30 ≤ t ∧ t + 10 ≤ 1000)
  opening := fun _ => some 30

theorem reported_found : search reported 45 0 = some 30 := by
  have least := search_least reported (absolute_opens reported 30 (some 1000) (by simp [reported]) (fun _ => rfl)) 45 0 (by decide)
  have ok : check reported 30 = true := by
    rw [check_iff]
    exact ⟨by decide, by decide, by decide, fun _ _ _ => rfl⟩
  cases result : search reported 45 0 with
  | none => have := least.2 result 30 (by decide) (by decide); rw [ok] at this; contradiction
  | some s =>
    have h := least.1 s result
    have a := h.2 30 (by decide) (by decide) ok
    have b := ((check_iff reported s).1 h.1.2.2).1
    simp only [reported, decide_eq_true_eq] at b
    rw [show s = 30 by omega]

end Scheduler.Earliest
