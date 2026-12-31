import Std
import NightlyWindow
import SampledConditions

/-! indigo_scheduler_points_build, _points_check and _points_next in
indigo_agent_scheduler_sky.c, next_points_start and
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
  opening : Option Int       -- window_start of an absolute window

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
  match q.opening with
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

/-- A window that holds at r holds at an earlier p too, or it opened between them. -/
def Opens (Opening : Int → Prop) : Prop :=
  ∀ p r, p ≤ r → q.window r = true →
    q.window p = true ∨ ∃ o, Opening o ∧ p < o ∧ o ≤ r ∧ q.window o = true

/-- A start the loop steps over is refused, unless the window opened between two
points at or before it. -/
theorem skipped {Opening : Int → Prop} (opens : Opens q Opening) (t r : Int)
    (inside : q.first * 300 ≤ t) (failed : check q t = false)
    (low : t < r) (high : r < next q t) (ok : check q r = true) :
    ∃ o, Opening o ∧ t < o ∧ o ≤ r ∧ check q o = true ∧ q.opening ≠ some o ∧ o % 300 ≠ 0 := by
  have pos := q.positive
  have hr := (check_iff q r).1 ok
  obtain ⟨window, _, fits, points⟩ := hr
  have below : ∀ w, q.opening = some w → t < w → r < w := by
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
  have earlier : ∀ p, t ≤ p → p ≤ r → q.window p = true → check q p = true := by
    intro p a b w
    refine (check_iff q p).2 ⟨w, by omega, by omega, fun i c d => points i (by omega) ?_⟩
    unfold lastPoint at *
    omega
  rcases opens t r (by omega) window with w | ⟨o, h, a, b, w⟩
  · rw [earlier t (by omega) (by omega) w] at failed
    contradiction
  · refine ⟨o, h, a, b, earlier o (by omega) b w, fun e => ?_, by omega⟩
    have := below o e a
    omega

/-- What the loop returns passes the check and ends by the limit. Every accepted
start before it lies at or after a window opening the loop does not try. -/
theorem search_spec {Opening : Int → Prop} (opens : Opens q Opening) (limit t : Int)
    (inside : q.first * 300 ≤ t) :
    (∀ s, search q limit t = some s → t ≤ s ∧ s + q.duration ≤ limit ∧ check q s = true) ∧
    (∀ r, t ≤ r → r + q.duration ≤ limit → check q r = true →
      (∀ s, search q limit t = some s → r < s) →
      ∃ o, Opening o ∧ t < o ∧ o ≤ r ∧ check q o = true ∧ q.opening ≠ some o ∧ o % 300 ≠ 0) := by
  fun_induction search q limit t with
  | case1 t fits ok =>
    refine ⟨fun s h => ?_, fun r a b c d => ?_⟩
    · injection h with h; subst h; exact ⟨by omega, fits, ok⟩
    · have := d t rfl; omega
  | case2 t fits failed ih =>
    have later := next_later q t
    obtain ⟨sound, least⟩ := ih (by omega)
    refine ⟨fun s h => ?_, fun r a b c d => ?_⟩
    · have := sound s h; exact ⟨by omega, this.2⟩
    · have off : check q t = false := by simpa using failed
      by_cases e : r = t
      · subst e; rw [off] at c; contradiction
      by_cases near : r < next q t
      · exact skipped q opens t r inside off (by omega) near c
      · obtain ⟨o, h, x, y, z⟩ := least r (by omega) b c d
        exact ⟨o, h, by omega, y, z⟩
  | case3 t out =>
    exact ⟨fun s h => by simp at h, fun r a b _ _ => by omega⟩

/-- The first start at or after t, ending by the limit, that the check accepts. -/
def Least (limit t s : Int) : Prop :=
  (t ≤ s ∧ s + q.duration ≤ limit ∧ check q s = true) ∧
  ∀ r, t ≤ r → r + q.duration ≤ limit → check q r = true → s ≤ r

/-- No window, or an absolute one: the loop finds the first accepted start for
every limit, also one between two points. Nothing in the last incomplete step
is lost: none means that there is no accepted start. -/
theorem search_least (limit t : Int) (inside : q.first * 300 ≤ t)
    (opens : Opens q (fun o => q.opening = some o)) :
    (∀ s, search q limit t = some s ↔ Least q limit t s) ∧
    (search q limit t = none ↔ ∀ r, t ≤ r → r + q.duration ≤ limit → check q r = false) := by
  obtain ⟨sound, rest⟩ := search_spec q opens limit t inside
  have least : ∀ s, search q limit t = some s → Least q limit t s := by
    intro s h
    refine ⟨sound s h, fun r a b c => ?_⟩
    apply Classical.byContradiction
    intro lt
    obtain ⟨o, h1, _, _, _, h2, _⟩ := rest r a b c (fun s' h' => by rw [h] at h'; injection h' with h'; omega)
    exact h2 h1
  have empty : search q limit t = none → ∀ r, t ≤ r → r + q.duration ≤ limit → check q r = false := by
    intro h r a b
    apply Classical.byContradiction
    intro c
    obtain ⟨o, h1, _, _, _, h2, _⟩ := rest r a b (by simpa using c) (fun s' h' => by rw [h] at h'; contradiction)
    exact h2 h1
  refine ⟨fun s => ⟨least s, fun h => ?_⟩, empty, fun h => ?_⟩
  · cases result : search q limit t with
    | none => have := empty result s h.1.1 h.1.2.1; rw [h.1.2.2] at this; contradiction
    | some s' =>
      have h' := least s' result
      have a := h.2 s' h'.1.1 h'.1.2.1 h'.1.2.2
      have b := h'.2 s h.1.1 h.1.2.1 h.1.2.2
      rw [show s' = s by omega]
  · cases result : search q limit t with
    | none => rfl
    | some s => have := sound s result; rw [h s this.1 this.2.1] at this; simp at this

/-- An absolute window that opens at start, with or without an end. -/
theorem absolute_opens (start : Int) (stop : Option Int)
    (w : ∀ t, q.window t = true ↔ start ≤ t ∧ ∀ e, stop = some e → t + q.duration ≤ e)
    (o : q.opening = some start) : Opens q (fun x => q.opening = some x) := by
  intro p r le h
  have hr := (w r).1 h
  by_cases c : start ≤ p
  · exact .inl ((w p).2 ⟨c, fun e he => by have := hr.2 e he; omega⟩)
  · exact .inr ⟨start, o, by omega, hr.1, (w start).2 ⟨by omega, fun e he => by have := hr.2 e he; omega⟩⟩

/-- No window, or an absolute one with only an end. -/
theorem unopened_opens (stop : Option Int)
    (w : ∀ t, q.window t = true ↔ ∀ e, stop = some e → t + q.duration ≤ e) :
    Opens q (fun x => q.opening = some x) := by
  intro p r le h
  exact .inl ((w p).2 fun e he => by have := (w r).1 h e he; omega)

/-- The window of a nightly task, minutes of the day. -/
def Nightly (opening closing : Int) : Prop :=
  0 ≤ opening ∧ opening < 1440 ∧ 0 ≤ closing ∧ closing ≤ 1440 ∧ ∀ t, q.window t = true ↔
    ∃ stop, Nightly.occurrence opening closing t = some stop ∧ t + q.duration ≤ stop

/-- The loop over the openings in next_points_start(), found is the result of
the loop over the grid points. -/
def openings (origin : Int) (found : Option Int) (o : Int) : Option Int :=
  if o < origin + 2 * 86400 ∧ (∀ s ∈ found, o < s) then
    if origin < o ∧ check q o = true then some o else openings origin found (o + 86400)
  else found
termination_by (origin + 2 * 86400 - o).toNat
decreasing_by omega

/-- next_points_start() of a task with a nightly window opening at a minute. -/
def nightlyStart (opening origin : Int) : Option Int :=
  openings q origin (search q (q.last * 300) origin) (origin - origin % 86400 + opening * 60)

theorem nightly_opens (opening closing : Int) (n : Nightly q opening closing) :
    Opens q (fun o => ∃ d, o = d * 86400 + opening * 60) := by
  intro p r le h
  obtain ⟨a, b, c, e, w⟩ := n
  obtain ⟨stop, occurs, fits⟩ := (w r).1 h
  obtain ⟨d, hd⟩ := (Nightly.correct opening closing r stop ⟨a, b⟩ ⟨c, e⟩).1 occurs
  have pos := q.positive
  have here : ∀ x, d * 86400 + opening * 60 ≤ x → x ≤ r → q.window x = true := by
    intro x low high
    refine (w x).2 ⟨stop, (Nightly.correct opening closing x stop ⟨a, b⟩ ⟨c, e⟩).2 ⟨d, ?_⟩, by omega⟩
    unfold Nightly.Window Nightly.day at *
    exact ⟨hd.1, low, by omega⟩
  have start : d * 86400 + opening * 60 ≤ r := by
    unfold Nightly.Window Nightly.day at hd; exact hd.2.1
  by_cases x : d * 86400 + opening * 60 ≤ p
  · exact .inl (here p x le)
  · exact .inr ⟨_, ⟨d, rfl⟩, by omega, start, here _ (by omega) start⟩

theorem openings_spec (origin : Int) (found : Option Int) (o : Int) :
    (openings q origin found o = found ∧
      ∀ k : Nat, o + k * 86400 < origin + 2 * 86400 → (∀ s ∈ found, o + k * 86400 < s) →
        origin < o + k * 86400 → check q (o + k * 86400) = false) ∨
    ∃ k : Nat, openings q origin found o = some (o + k * 86400) ∧ origin < o + k * 86400 ∧
      check q (o + k * 86400) = true ∧ (∀ s ∈ found, o + k * 86400 < s) ∧
      ∀ j : Nat, j < k → origin < o + j * 86400 → check q (o + j * 86400) = false := by
  fun_induction openings q origin found o with
  | case1 o go hit =>
    exact .inr ⟨0, by simp, by simpa using hit.1, by simpa using hit.2, by simpa using go.2, fun j h => by omega⟩
  | case2 o go miss ih =>
    have here : origin < o → check q o = false := by
      intro h
      cases c : check q o with
      | false => rfl
      | true => exact absurd ⟨h, c⟩ miss
    rcases ih with ⟨e, none⟩ | ⟨k, e, a, b, c, d⟩
    · refine .inl ⟨e, fun k h1 h2 h3 => ?_⟩
      cases k with
      | zero => simpa using here (by simpa using h3)
      | succ k =>
        have shift : o + ((k + 1 : Nat) : Int) * 86400 = o + 86400 + (k : Int) * 86400 := by omega
        rw [shift] at h1 h2 h3 ⊢
        exact none k h1 h2 h3
    · have shift : ∀ m : Nat, o + ((m + 1 : Nat) : Int) * 86400 = o + 86400 + (m : Int) * 86400 := by omega
      refine .inr ⟨k + 1, by rw [shift]; exact e, by rw [shift]; exact a, by rw [shift]; exact b, by rw [shift]; exact c, fun j h1 h2 => ?_⟩
      cases j with
      | zero => simpa using here (by simpa using h2)
      | succ j => rw [shift] at h2 ⊢; exact d j (by omega) h2
  | case3 o stop =>
    refine .inl ⟨rfl, fun k h1 h2 _ => ?_⟩
    exfalso
    apply stop
    exact ⟨by omega, fun s h => by have := h2 s h; omega⟩

/-- A nightly window may open on any minute, also between two points: with the
loop over the openings the result is the first accepted start on the grid. -/
theorem nightly_least (opening closing origin : Int) (n : Nightly q opening closing)
    (inside : q.first * 300 ≤ origin) (days : q.last - q.first = 576) :
    (∀ s, nightlyStart q opening origin = some s → Least q (q.last * 300) origin s) ∧
    (nightlyStart q opening origin = none →
      ∀ r, origin ≤ r → r + q.duration ≤ q.last * 300 → check q r = false) := by
  have opens := nightly_opens q opening closing n
  have pos := q.positive
  obtain ⟨sound, rest⟩ := search_spec q opens (q.last * 300) origin inside
  -- the openings after the origin are the ones the loop tries
  have index : ∀ d, origin < d * 86400 + opening * 60 →
      ∃ k : Nat, d * 86400 + opening * 60 = origin - origin % 86400 + opening * 60 + k * 86400 := by
    intro d h
    have := n.1
    have := n.2.1
    exact ⟨(d - origin / 86400).toNat, by omega⟩
  unfold nightlyStart
  have spec := openings_spec q origin (search q (q.last * 300) origin) (origin - origin % 86400 + opening * 60)
  generalize origin - origin % 86400 + opening * 60 = base at *
  rcases spec with ⟨e, tried⟩ | ⟨k, e, a, b, c, d⟩
  · -- no opening is taken: an accepted start before the result would need one
    have nothing : ∀ r, origin ≤ r → r + q.duration ≤ q.last * 300 → check q r = true →
        (∀ s, search q (q.last * 300) origin = some s → r < s) → False := by
      intro r a b c d
      obtain ⟨o, ⟨day, ho⟩, x, y, z, _⟩ := rest r a b c d
      obtain ⟨k, hk⟩ := index day (by omega)
      have := tried k (by omega) (fun s h => by have := d s (by simpa using h); omega) (by omega)
      rw [← hk, ← ho, z] at this
      contradiction
    rw [e]
    refine ⟨fun s h => ⟨sound s h, fun r a b c => ?_⟩, fun h r a b => ?_⟩
    · apply Classical.byContradiction
      intro lt
      exact nothing r a b c (fun s' h' => by rw [h] at h'; injection h' with h'; omega)
    · cases c : check q r with
      | false => rfl
      | true => exact (nothing r a b c (fun s' h' => by rw [h] at h'; contradiction)).elim
  · rw [e]
    refine ⟨fun s h => ?_, fun h => by contradiction⟩
    injection h with h
    subst h
    refine ⟨⟨by omega, ((check_iff q _).1 b).2.2.1, b⟩, fun r x y z => ?_⟩
    apply Classical.byContradiction
    intro lt
    obtain ⟨o, ⟨day, ho⟩, h1, h2, h3, _⟩ := rest r x y z (fun s h => by have := c s (by simpa using h); omega)
    obtain ⟨j, hj⟩ := index day (by omega)
    have := d j (by omega) (by omega)
    rw [← hj, ← ho, h3] at this
    contradiction

/-- A nightly window with only an end opens at midnight, which is a point of the
grid: next_points_start() skips the loop over the openings, none is missed. -/
theorem midnight_least (closing limit origin : Int) (n : Nightly q 0 closing)
    (inside : q.first * 300 ≤ origin) :
    (∀ s, search q limit origin = some s → Least q limit origin s) ∧
    (search q limit origin = none →
      ∀ r, origin ≤ r → r + q.duration ≤ limit → check q r = false) := by
  obtain ⟨sound, rest⟩ := search_spec q (nightly_opens q 0 closing n) limit origin inside
  refine ⟨fun s h => ⟨sound s h, fun r a b c => ?_⟩, fun h r a b => ?_⟩
  · apply Classical.byContradiction
    intro lt
    obtain ⟨o, ⟨d, hd⟩, _, _, _, _, off⟩ := rest r a b c (fun s' h' => by rw [h] at h'; injection h' with h'; omega)
    omega
  · cases c : check q r with
    | false => rfl
    | true =>
      obtain ⟨o, ⟨d, hd⟩, _, _, _, _, off⟩ := rest r a b c (fun s' h' => by rw [h] at h'; contradiction)
      omega

/-- The loop over the grid points alone, as the night plan uses it for a task that
is not urgent, misses a nightly window that opens between two points: open from
22:01 to 23:01, a run of 57 minutes is accepted at 22:01 and never found. -/
def offGrid : Task where
  good := fun _ => true
  first := 0
  last := 576
  duration := 3420
  positive := by omega
  window := fun t => match Nightly.occurrence 1321 1381 t with
    | some stop => decide (t + 3420 ≤ stop)
    | none => false
  opening := none

theorem grid_points_alone_miss : check offGrid 79260 = true ∧ search offGrid 86400 79200 = none := by
  have refused : ∀ t, t % 300 = 0 → 79200 ≤ t → t ≤ 86400 → check offGrid t = false := by
    intro t a b c
    cases h : check offGrid t with
    | false => rfl
    | true =>
      have w := ((check_iff offGrid t).1 h).1
      simp only [offGrid, Nightly.occurrence, Nightly.day] at w
      repeat' split at w
      all_goals simp_all
      all_goals omega
  have step : ∀ t, t % 300 = 0 → t ≤ 86400 → next offGrid t % 300 = 0 := by
    intro t a b
    have closed : offGrid.opening = none := rfl
    unfold next
    simp only [closed]
    split <;> omega
  have none_from : ∀ t, t % 300 = 0 → 79200 ≤ t → search offGrid 86400 t = none := by
    intro t
    fun_induction search offGrid 86400 t with
    | case1 t fits ok =>
      intro a b
      have : t + 3420 ≤ 86400 := fits
      rw [refused t a b (by omega)] at ok
      contradiction
    | case2 t fits failed ih =>
      intro a b
      have : t + 3420 ≤ 86400 := fits
      exact ih (step t a (by omega)) (by have := next_later offGrid t; omega)
    | case3 t out => exact fun _ _ => rfl
  refine ⟨(check_iff offGrid 79260).2 ⟨by decide, by decide, by decide, fun _ _ _ => rfl⟩, none_from _ (by decide) (by decide)⟩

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
  opening := some 30

theorem reported_found : search reported 45 0 = some 30 :=
  ((search_least reported 45 0 (by decide) (absolute_opens reported 30 (some 1000) (by simp [reported]) rfl)).1 30).2 (by
    have ok : check reported 30 = true := by
      rw [check_iff]
      exact ⟨by decide, by decide, by decide, fun _ _ _ => rfl⟩
    refine ⟨⟨by decide, by decide, ok⟩, fun r _ _ c => ?_⟩
    have := ((check_iff reported r).1 c).1
    simp only [reported, decide_eq_true_eq] at this
    exact this.1)

end Scheduler.Earliest
