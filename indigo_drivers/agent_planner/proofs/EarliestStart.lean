import Std

/-!
# Earliest placement for one Planner Agent candidate

Replay from the repository root with Lean 4.37.1 and its standard library:

```sh
lean -DwarningAsError=true indigo_drivers/agent_planner/proofs/EarliestStart.lean
```

This is a hand translation of `clear_urgent` and `earliest_start` in
`../indigo_agent_planner_plan.c`. The inputs are a stable snapshot of the
counted arrays and scalar fields at entry. Lists have exactly the elements
the C loops visit or could visit, in array order. Assume valid pointers and
counts, signed integral `time_t` in seconds, and representable operands and
intermediate results for every evaluated C sum and difference (including
`end - duration`, `begin + duration` and every `start + duration`). Lean uses
unbounded integers. A nonnegative lower bound keeps `NO_TIME` distinct.

The proof takes the spans from `planner_sky_track_spans` as given, with each
span ending at or before the next start. It assumes positive duration as in
`effective_duration` and nonempty occupied intervals sorted by start as in
`occupy`. Occupied intervals may overlap and have equal starts. As in COMPACT
after `reserve_urgent`, the first urgent start, if any, must lie in an
occupied interval. The diagnostic path through `blocking_reservation` omits
urgent runs from occupied time and resets `resume_end` to zero, so it needs
separate treatment below. This file does not verify array construction, sky
sampling, other planning decisions, or compilation of the C source.
-/

namespace Planner

structure Interval where
  start : Int
  stop : Int                 -- end

structure Request where
  lower : Int                -- from
  duration : Int             -- candidate->duration
  occupied : List Interval   -- run->occupied
  resumeEnd : Int            -- run->resume_end
  urgent : Option Int        -- reserved[0].start if reserved_count > 0

/-- The extra lower bound applied once at entry to each span. -/
def clearUrgent (q : Request) (s : Interval) (t : Int) : Int :=
  let beginTime := min q.resumeEnd (s.stop - q.duration)
  match q.urgent with
  | none => t
  | some u => if t < beginTime ∧ t < u ∧ beginTime + q.duration > u then u else t

/-- The inner loop with its final fit check folded into the guard.
If the run exceeds the span end, both C exit paths fail the final check. -/
def scan (d limit t : Int) : List Interval → Option Int
  | [] => if t + d ≤ limit then some t else none
  | b :: rest =>
    if t + d ≤ limit then
      if b.start < t + d then
        scan d limit (if b.stop > t then b.stop else t) rest
      else some t
    else none

/-- The outer loop. The C return value is `(earliestStart q spans).getD (-1)`. -/
def earliestStart (q : Request) : List Interval → Option Int
  | [] => none
  | s :: rest =>
    let t := clearUrgent q s (max q.lower s.start)
    match scan q.duration s.stop t q.occupied with
    | some x => some x
    | none => earliestStart q rest

/-- Half-open intervals permit finishing at a busy start or starting at a busy end. -/
def Free (busy : List Interval) (d x : Int) : Prop :=
  ∀ b ∈ busy, x + d ≤ b.start ∨ b.stop ≤ x

/-- A start before the first urgent run must finish by then even if RESUME
delays dispatch, capped at the last start that fits this span. -/
def ResumeSafe (q : Request) (s : Interval) (x : Int) : Prop :=
  ∀ u, q.urgent = some u → x < u →
    max x (min q.resumeEnd (s.stop - q.duration)) + q.duration ≤ u

def Fits (q : Request) (s : Interval) (x : Int) : Prop :=
  q.lower ≤ x ∧ s.start ≤ x ∧ x + q.duration ≤ s.stop ∧
  Free q.occupied q.duration x ∧ ResumeSafe q s x

def Feasible (q : Request) (spans : List Interval) (x : Int) : Prop :=
  ∃ s ∈ spans, Fits q s x

def Earliest (P : Int → Prop) : Option Int → Prop
  | some x => P x ∧ ∀ y, P y → x ≤ y
  | none => ¬ ∃ x, P x

def ByStart (busy : List Interval) : Prop :=
  busy.Pairwise (fun a b => a.start ≤ b.start)

def Chronological (spans : List Interval) : Prop :=
  spans.Pairwise (fun a b => a.stop ≤ b.start)

def Covered (q : Request) : Prop :=
  ∀ u, q.urgent = some u → ∃ b ∈ q.occupied, b.start ≤ u ∧ u < b.stop

private theorem scan_correct (busy : List Interval) (sorted : ByStart busy) (d limit t : Int) :
    Earliest (fun x => t ≤ x ∧ x + d ≤ limit ∧ Free busy d x) (scan d limit t busy) := by
  induction busy generalizing t with
  | nil =>
    rw [scan]
    split
    · exact ⟨⟨by omega, by omega, by simp [Free]⟩, fun _ h => h.1⟩
    · rintro ⟨x, hx, fit, _⟩
      omega
  | cons b rest ih =>
    obtain ⟨first, tailSorted⟩ := List.pairwise_cons.mp sorted
    rw [scan]
    split
    · split
      · -- Any later candidate also ends after b.start, so it must start at or after b.stop.
        have advance : (fun x => t ≤ x ∧ x + d ≤ limit ∧ Free (b :: rest) d x) =
            (fun x => (if b.stop > t then b.stop else t) ≤ x ∧ x + d ≤ limit ∧ Free rest d x) := by
          funext x
          apply propext
          simp only [Free, List.forall_mem_cons]
          constructor
          · rintro ⟨hx, fit, head, tail⟩
            exact ⟨by split <;> omega, fit, tail⟩
          · rintro ⟨hx, fit, tail⟩
            split at hx <;> exact ⟨by omega, fit, Or.inr (by omega), tail⟩
        rw [advance]
        exact ih tailSorted _
      · -- The first remaining interval starts too late to conflict, hence so do all others.
        refine ⟨⟨by omega, by omega, ?_⟩, fun _ h => h.1⟩
        intro a ha
        left
        rcases List.mem_cons.mp ha with rfl | ha
        · omega
        · have := first a ha
          omega
    · rintro ⟨x, hx, fit, _⟩
      omega

/-- On otherwise free starts the one-time jump removes exactly the unsafe prefix. -/
theorem clearUrgent_iff (q : Request) (covered : Covered q) (s : Interval) (t x : Int)
    (free : Free q.occupied q.duration x) :
    clearUrgent q s t ≤ x ↔ t ≤ x ∧ ResumeSafe q s x := by
  cases hu : q.urgent with
  | none => simp [clearUrgent, ResumeSafe, hu]
  | some u =>
    obtain ⟨b, hb, _, _⟩ := covered u hu
    have := free b hb
    simp [clearUrgent, ResumeSafe, hu]
    split <;> omega

private theorem span_correct (q : Request) (sorted : ByStart q.occupied)
    (covered : Covered q) (s : Interval) :
    Earliest (Fits q s)
      (scan q.duration s.stop (clearUrgent q s (max q.lower s.start)) q.occupied) := by
  let t := max q.lower s.start
  have spec : Fits q s = (fun x => clearUrgent q s t ≤ x ∧
      x + q.duration ≤ s.stop ∧ Free q.occupied q.duration x) := by
    funext x
    apply propext
    constructor
    · rintro ⟨h₁, h₂, fit, free, safe⟩
      exact ⟨(clearUrgent_iff q covered s t x free).mpr ⟨by unfold t; omega, safe⟩, fit, free⟩
    · rintro ⟨h, fit, free⟩
      obtain ⟨bound, safe⟩ := (clearUrgent_iff q covered s t x free).mp h
      unfold t at bound
      exact ⟨by omega, by omega, fit, free, safe⟩
  rw [spec]
  exact scan_correct _ sorted _ _ _

/-- The first successful scan gives a global minimum because every feasible
start in that span precedes every feasible start in the later spans. -/
theorem earliestStart_correct (q : Request) (spans : List Interval) (positive : 0 < q.duration)
    (sorted : ByStart q.occupied) (covered : Covered q) (ordered : Chronological spans) :
    Earliest (Feasible q spans) (earliestStart q spans) := by
  induction spans with
  | nil => simp [earliestStart, Earliest, Feasible]
  | cons s rest ih =>
    obtain ⟨first, tailOrdered⟩ := List.pairwise_cons.mp ordered
    have head := span_correct q sorted covered s
    rw [earliestStart]
    dsimp only
    generalize scan _ _ _ _ = answer at head ⊢
    cases answer with
    | some x =>
      obtain ⟨fits, least⟩ := head
      refine ⟨⟨s, List.mem_cons_self, fits⟩, ?_⟩
      rintro y ⟨a, ha, hy⟩
      rcases List.mem_cons.mp ha with rfl | ha
      · exact least y hy
      · have := first a ha
        have := fits.2.2.1
        have := hy.2.1
        omega
    | none =>
      have skip : Feasible q (s :: rest) = Feasible q rest := by
        funext x
        apply propext
        constructor
        · rintro ⟨a, ha, h⟩
          rcases List.mem_cons.mp ha with rfl | ha
          · exact (head ⟨x, h⟩).elim
          · exact ⟨a, ha, h⟩
        · rintro ⟨a, ha, h⟩
          exact ⟨a, List.mem_cons_of_mem _ ha, h⟩
      rw [skip]
      exact ih tailOrdered

/-- The signed C result is NO_TIME exactly when no start satisfies the
constraints. Every other return value is itself feasible and least. -/
theorem earliestStart_result (q : Request) (spans : List Interval) (nonneg : 0 ≤ q.lower)
    (positive : 0 < q.duration) (sorted : ByStart q.occupied)
    (covered : Covered q) (ordered : Chronological spans) :
    let result := (earliestStart q spans).getD (-1)
    (result = -1 ↔ ¬ ∃ x, Feasible q spans x) ∧
    (result ≠ -1 → Feasible q spans result ∧ ∀ x, Feasible q spans x → result ≤ x) := by
  have spec := earliestStart_correct q spans positive sorted covered ordered
  generalize earliestStart q spans = answer at spec ⊢
  cases answer with
  | none => exact ⟨⟨fun _ => spec, fun _ => rfl⟩, fun h => (h rfl).elim⟩
  | some x =>
    obtain ⟨fits, least⟩ := spec
    have bound : q.lower ≤ x := by
      obtain ⟨_, _, h⟩ := fits
      exact h.1
    have valid : x ≠ -1 := by omega
    exact ⟨⟨fun h => (valid h).elim, fun h => (h ⟨x, fits⟩).elim⟩, fun _ => ⟨fits, least⟩⟩

#print axioms earliestStart_result

/-- In the unreserved diagnostic the forecast still exists, but with RESUME
over by the lower bound the scan is identical to one with no urgent input.
Thus the minimum is taken using just the remaining occupied intervals. -/
theorem diagnostic_correct (q : Request) (spans : List Interval) (done : q.resumeEnd ≤ q.lower)
    (positive : 0 < q.duration) (sorted : ByStart q.occupied) (ordered : Chronological spans) :
    Earliest (Feasible { q with urgent := none } spans) (earliestStart q spans) := by
  have same : earliestStart q spans = earliestStart { q with urgent := none } spans := by
    clear ordered
    induction spans with
    | nil => rfl
    | cons s rest ih =>
      have unchanged : clearUrgent q s (max q.lower s.start) = max q.lower s.start := by
        unfold clearUrgent
        cases q.urgent with
        | none => rfl
        | some u => simp only; split <;> omega
      rw [earliestStart, earliestStart, unchanged, ih]
      rfl
  rw [same]
  exact earliestStart_correct _ _ positive sorted (by simp [Covered]) ordered

#print axioms diagnostic_correct

-- Equal starts, nested intervals and an exact gap touching both neighbors.
example : earliestStart ⟨0, 3, [⟨0, 5⟩, ⟨0, 2⟩, ⟨4, 7⟩, ⟨10, 11⟩], 0, none⟩
    [⟨0, 12⟩] = some 7 := by decide

-- RESUME would end exactly in time, then one second too late.
example : earliestStart ⟨2, 3, [⟨8, 11⟩], 5, some 8⟩ [⟨0, 14⟩] = some 2 := by decide
example : earliestStart ⟨2, 3, [⟨8, 11⟩], 6, some 8⟩ [⟨0, 14⟩] = some 11 := by decide

-- The span end caps the RESUME delay. The earlier span is too short.
example : earliestStart ⟨0, 3, [⟨8, 11⟩], 12, some 8⟩ [⟨0, 2⟩, ⟨4, 7⟩] = some 4 := by decide

-- The jump past the reservation would overrun the only span.
example : (earliestStart ⟨2, 3, [⟨8, 11⟩], 6, some 8⟩ [⟨0, 13⟩]).getD (-1) = -1 := by decide

-- The diagnostic deliberately permits overlap with the omitted urgent run.
example : earliestStart ⟨7, 3, [], 0, some 8⟩ [⟨0, 12⟩] = some 7 := by decide

end Planner
