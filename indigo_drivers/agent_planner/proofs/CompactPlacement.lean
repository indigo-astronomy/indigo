import EarliestStart

/-!
# COMPACT placement in the Planner Agent

Replay from the repository root with Lean 4.37.1 and its standard library.

```sh
cd indigo_drivers/agent_planner/proofs
out=$(mktemp -d)
lean -DwarningAsError=true -o "$out/EarliestStart.olean" EarliestStart.lean
LEAN_PATH="$out" lean -DwarningAsError=true CompactPlacement.lean
```

`placement_sequence` compares a hand translation of one completed, non-aborted
`place_compact` call in `../indigo_agent_planner_plan.c` with a reference
that tests every candidate at the current second and advances one second
when idle. Both advance to the end of a chosen execution. The observable
sequence consists of (task, start) pairs in placement order across levels.

* Take the adjacent equal-priority slices after `qsort` as input, highest
  priority first, in the same array order for both loops. Each ordinary
  candidate has a distinct id and occurs in exactly one level. Its initial
  `remaining` is slots minus placed, with placed initially zero. Its
  `earliest` includes the initial retry and spacing delay. The placement
  log starts empty. A fresh cache per level models initially false
  `exhausted` flags, since previous levels' candidates are never revisited.
* `Candidate` packages the positive effective duration, spacing already
  rounded to seconds by `llround`, and chronological spans ending by
  `run->horizon.end`. `Valid` requires occupied intervals sorted by start
  and coverage of the first urgent start, if any, as in EarliestStart.
  The occupied list includes the fixed intervals and urgent reservations.
  The RESUME bound and urgent start stay fixed throughout this call.
* `offer`, `refresh`, `offered` and `nextStart` describe the results of
  the same candidate scan. They can recompute pure values. The minimum
  matters only without a winner, when all returned times are strictly
  later. `none` denotes a skipped candidate or NO_TIME. The final empty
  scan at the horizon can be omitted by `no_offer_at_horizon`.
* `before now a b` stands for `compare_candidates(run, a, b, now) < 0`.
  Assume a deterministic result for the fixed tracks, grid and task data,
  including the quality cache. The proof works for every such comparison
  and leaves the scoring calculations and sorting outside the model.
* As in EarliestStart, assume stable inputs, valid arrays, counts and
  allocation, nonnegative t0 (so NO_TIME = -1 cannot be a start), signed
  integral time_t and representable C arithmetic including spacing and
  duration sums. Lean uses unbounded integers. We omit evaluation counts,
  latest/record outputs and other fields never used to choose a placement.
  This proves equivalence of the two models. It makes no claim of global
  optimality and does not verify C execution or later planning stages.
-/

namespace Planner.Compact

structure Candidate (horizon : Int) where
  id : Nat
  duration : Int
  spacing : Int
  spans : List Interval
  positive : 0 < duration
  ordered : Chronological spans
  bounded : ∀ b ∈ spans, b.stop ≤ horizon

structure State where
  busy : List Interval
  resumeEnd : Int
  urgent : Option Int
  remaining : Nat → Nat
  earliest : Nat → Int
  placements : List (Nat × Int) := []  -- newest first

def Valid (s : State) : Prop :=
  ByStart s.busy ∧ ∀ u, s.urgent = some u → ∃ b ∈ s.busy, b.start ≤ u ∧ u < b.stop

variable {horizon : Int}
abbrev Level (horizon : Int) := List (Candidate horizon)
abbrev Before (horizon : Int) := Int → Candidate horizon → Candidate horizon → Bool
abbrev Cache (horizon : Int) := Candidate horizon → Bool

/-- Like occupy, insert after existing equal starts. Every placement has positive duration. -/
private def occupy (b : Interval) : List Interval → List Interval
  | [] => [b]
  | a :: rest => if b.start < a.start then b :: a :: rest else a :: occupy b rest

private theorem mem_occupy (x b : Interval) (busy : List Interval) :
    x ∈ occupy b busy ↔ x = b ∨ x ∈ busy := by
  induction busy with
  | nil => simp [occupy]
  | cons a rest ih =>
    rw [occupy]
    split <;> simp [ih, or_left_comm]

private theorem occupy_sorted (b : Interval) (busy : List Interval) (sorted : ByStart busy) :
    ByStart (occupy b busy) := by
  induction busy with
  | nil => simp [ByStart, occupy]
  | cons a rest ih =>
    obtain ⟨first, tailSorted⟩ := List.pairwise_cons.mp sorted
    rw [occupy]
    split
    · refine List.pairwise_cons.mpr ⟨?_, sorted⟩
      intro x hx
      rcases List.mem_cons.mp hx with rfl | hx
      · omega
      · have := first x hx
        omega
    · refine List.pairwise_cons.mpr ⟨?_, ih tailSorted⟩
      intro x hx
      rcases (mem_occupy _ _ _).mp hx with rfl | hx
      · omega
      · exact first x hx

def place (s : State) (now : Int) (c : Candidate horizon) : State :=
  { s with
    busy := occupy ⟨now, now + c.duration⟩ s.busy
    remaining := fun i => if i = c.id then s.remaining i - 1 else s.remaining i
    earliest := fun i => if i = c.id then now + c.spacing else s.earliest i
    placements := (c.id, now) :: s.placements }

private theorem place_valid (s : State) (valid : Valid s) (now : Int) (c : Candidate horizon) :
    Valid (place s now c) := by
  refine ⟨occupy_sorted _ _ valid.1, ?_⟩
  intro u hu
  obtain ⟨b, hb, h⟩ := valid.2 u hu
  exact ⟨b, (mem_occupy _ _ _).mpr (Or.inr hb), h⟩

private def request (s : State) (now : Int) (c : Candidate horizon) : Request :=
  ⟨max now (s.earliest c.id), c.duration, s.busy, s.resumeEnd, s.urgent⟩

def Possible (s : State) (now : Int) (c : Candidate horizon) (x : Int) : Prop :=
  s.remaining c.id ≠ 0 ∧ Feasible (request s now c) c.spans x

/-- The reference checks the constraints at one given second, without searching for a start. -/
private instance (s : State) (now : Int) (c : Candidate horizon) (x : Int) :
    Decidable (Possible s now c x) := by
  unfold Possible Feasible Fits Free ResumeSafe request
  dsimp
  cases s.urgent <;> simp <;> infer_instance

private theorem bounds {s : State} {now x : Int} {c : Candidate horizon}
    (h : Possible s now c x) : now ≤ x ∧ s.earliest c.id ≤ x ∧ x < horizon := by
  obtain ⟨_, b, hb, fit, _, finish, _⟩ := h
  simp only [request] at fit finish
  have := c.bounded b hb
  have := c.positive
  omega

/-- A start still available after placement was also available before it.
For the chosen task the old delay had already expired at now. -/
private theorem before_place {s : State} {now : Int} {winner : Candidate horizon}
    (ready : Possible s now winner now) (c : Candidate horizon) (x : Int)
    (later : Possible (place s now winner) (now + winner.duration) c x) :
    Possible s now c x := by
  have delay := (bounds ready).2.1
  have := winner.positive
  obtain ⟨slots, b, hb, lower, start, finish, free, safe⟩ := later
  refine ⟨?_, b, hb, ?_, start, finish, ?_, safe⟩
  · simp only [place] at slots
    split at slots <;> omega
  · simp only [request, place] at lower ⊢
    split at lower
    · rename_i same
      rw [same]
      omega
    · omega
  · intro a ha
    exact free a ((mem_occupy _ _ _).mpr (Or.inr ha))

private theorem before_jump {s : State} {now t : Int} (advance : now ≤ t)
    (c : Candidate horizon) (x : Int) (later : Possible s t c x) : Possible s now c x := by
  obtain ⟨slots, b, hb, lower, rest⟩ := later
  refine ⟨slots, b, hb, ?_, rest⟩
  simp only [request] at lower ⊢
  omega

/-- A cached miss rules out every remaining start, not just the current second. -/
def Sound (level : Level horizon) (s : State) (now : Int) (cache : Cache horizon) : Prop :=
  ∀ c ∈ level, cache c = true → ¬ ∃ x, Possible s now c x

def offer (s : State) (now : Int) (cache : Cache horizon) (c : Candidate horizon) : Option Int :=
  if cache c || s.remaining c.id == 0 then none else earliestStart (request s now c) c.spans

private theorem offer_correct {level : Level horizon} {s : State} {now : Int} {cache : Cache horizon}
    (valid : Valid s) (sound : Sound level s now cache) (c : Candidate horizon) (hc : c ∈ level) :
    Earliest (Possible s now c) (offer s now cache c) := by
  unfold offer
  split
  · rename_i skip
    simp only [Bool.or_eq_true, beq_iff_eq] at skip
    rcases skip with miss | full
    · exact sound c hc miss
    · rintro ⟨_, slots, _⟩
      exact slots full
  · rename_i active
    simp only [Bool.or_eq_true, beq_iff_eq, not_or] at active
    have same : Possible s now c = Feasible (request s now c) c.spans := by
      funext x
      simp [Possible, active.2]
    rw [same]
    exact earliestStart_correct _ _ c.positive valid.1 valid.2 c.ordered

/-- No candidate can offer a start once the horizon is reached. -/
theorem no_offer_at_horizon {level : Level horizon} {s : State} {now : Int} {cache : Cache horizon}
    (valid : Valid s) (sound : Sound level s now cache) (done : horizon ≤ now)
    (c : Candidate horizon) (hc : c ∈ level) : offer s now cache c = none := by
  have spec := offer_correct valid sound c hc
  cases h : offer s now cache c with
  | none => rfl
  | some x =>
    rw [h] at spec
    obtain ⟨_, _, _⟩ := bounds spec.1
    omega

/-- The new cache is read only on this level. Full candidates stay skipped independently. -/
def refresh (s : State) (now : Int) (cache : Cache horizon) : Cache horizon :=
  fun c => if s.remaining c.id = 0 then cache c else (offer s now cache c).isNone

private theorem refresh_sound {level : Level horizon} {s : State} {now : Int} {cache : Cache horizon}
    (valid : Valid s) (sound : Sound level s now cache) : Sound level s now (refresh s now cache) := by
  intro c hc miss
  unfold refresh at miss
  split at miss
  · exact sound c hc miss
  · have spec := offer_correct valid sound c hc
    rw [Option.isNone_iff_eq_none.mp miss] at spec
    exact spec

/-- The smallest proposed start, including now if there is a winner. -/
def nextStart (level : Level horizon) (s : State) (now : Int) (cache : Cache horizon) : Option Int :=
  (level.filterMap (offer s now cache)).min?

private theorem next_correct {level : Level horizon} {s : State} {now : Int} {cache : Cache horizon}
    (valid : Valid s) (sound : Sound level s now cache) :
    Earliest (fun x => ∃ c ∈ level, Possible s now c x) (nextStart level s now cache) := by
  have earlier (c : Candidate horizon) (hc : c ∈ level) (x : Int) (hx : Possible s now c x) :
      ∃ y ∈ level.filterMap (offer s now cache), y ≤ x := by
    have spec := offer_correct valid sound c hc
    cases e : offer s now cache c with
    | none =>
      rw [e] at spec
      exact (spec ⟨x, hx⟩).elim
    | some y =>
      rw [e] at spec
      exact ⟨y, List.mem_filterMap.mpr ⟨c, hc, e⟩, spec.2 x hx⟩
  unfold nextStart
  cases h : (level.filterMap (offer s now cache)).min? with
  | none =>
    rintro ⟨x, c, hc, hx⟩
    obtain ⟨_, hy, _⟩ := earlier c hc x hx
    simp [List.min?_eq_none_iff.mp h] at hy
  | some t =>
    obtain ⟨ht, least⟩ := List.min?_eq_some_iff.mp h
    obtain ⟨c, hc, e⟩ := List.mem_filterMap.mp ht
    have spec := offer_correct valid sound c hc
    rw [e] at spec
    refine ⟨⟨c, hc, spec.1⟩, ?_⟩
    rintro x ⟨a, ha, hx⟩
    obtain ⟨y, hy, le⟩ := earlier a ha x hx
    exact Int.le_trans (least y hy) le

/-- compare_candidates < 0 replaces the incumbent. Keep the first on equality. -/
private def choose (before : Before horizon) (now : Int) : Level horizon → Option (Candidate horizon)
  | [] => none
  | c :: rest => some (rest.foldl (fun best a => if before now a best then a else best) c)

private theorem choose_mem {before : Before horizon} {now : Int} {cs : Level horizon}
    {winner : Candidate horizon} (h : choose before now cs = some winner) : winner ∈ cs := by
  cases cs with
  | nil => simp [choose] at h
  | cons c rest =>
    simp only [choose, Option.some.injEq] at h
    subst winner
    induction rest generalizing c with
    | nil => exact List.mem_cons_self
    | cons a rest ih =>
      rw [List.foldl_cons]
      split
      · exact List.mem_cons_of_mem _ (ih a)
      · rcases List.mem_cons.mp (ih c) with eq | mem
        · exact List.mem_cons.mpr (Or.inl eq)
        · exact List.mem_cons_of_mem _ (List.mem_cons_of_mem _ mem)

private theorem choose_none (before : Before horizon) (now : Int) (cs : Level horizon) :
    choose before now cs = none ↔ cs = [] := by
  cases cs <;> simp [choose]

def ready (level : Level horizon) (s : State) (now : Int) : Level horizon :=
  level.filter fun c => decide (Possible s now c now)

def offered (level : Level horizon) (s : State) (now : Int) (cache : Cache horizon) : Level horizon :=
  level.filter fun c => offer s now cache c == some now

private theorem same_ready {level : Level horizon} {s : State} {now : Int} {cache : Cache horizon}
    (valid : Valid s) (sound : Sound level s now cache) :
    offered level s now cache = ready level s now := by
  apply List.filter_congr
  intro c hc
  have spec := offer_correct valid sound c hc
  apply Bool.eq_iff_iff.mpr
  simp only [beq_iff_eq, decide_eq_true_eq]
  cases e : offer s now cache c with
  | none =>
    rw [e] at spec
    exact ⟨by simp, fun h => (spec ⟨now, h⟩).elim⟩
  | some x =>
    rw [e] at spec
    constructor
    · intro h
      obtain rfl := Option.some.inj h
      exact spec.1
    · intro h
      have := spec.2 now h
      have := (bounds spec.1).1
      congr 1
      omega

/-- Exhaustive search. With no winner, advance by exactly one second. -/
def tickLevel (before : Before horizon) (level : Level horizon) (s : State) (now : Int) : State :=
  if now < horizon then
    match choose before now (ready level s now) with
    | some c => tickLevel before level (place s now c) (now + c.duration)
    | none => tickLevel before level s (now + 1)
  else s
termination_by (horizon - now).toNat
decreasing_by
  · have := c.positive
    omega
  · omega

/-- COMPACT. The strict jump guard is proved automatic below whenever next is present
and there is no winner. At the horizon the C scan would find no possible start. -/
def jumpLevel (before : Before horizon) (level : Level horizon) (s : State) (now : Int)
    (cache : Cache horizon) : State :=
  if now < horizon then
    let updated := refresh s now cache
    match choose before now (offered level s now cache) with
    | some c => jumpLevel before level (place s now c) (now + c.duration) updated
    | none =>
      match nextStart level s now cache with
      | some t => if now < t then jumpLevel before level s t updated else s
      | none => s
  else s
termination_by (horizon - now).toNat
decreasing_by
  · have := c.positive
    omega
  · omega

def reference (before : Before horizon) (t0 : Int) (s : State) (levels : List (Level horizon)) : State :=
  levels.foldl (fun state level => tickLevel before level state t0) s

def compact (before : Before horizon) (t0 : Int) (s : State) (levels : List (Level horizon)) : State :=
  levels.foldl (fun state level => jumpLevel before level state t0 (fun _ => false)) s

private theorem no_winner (before : Before horizon) (level : Level horizon) (s : State) (now : Int) :
    choose before now (ready level s now) = none ↔ ¬ ∃ c ∈ level, Possible s now c now := by
  rw [choose_none, List.eq_nil_iff_forall_not_mem]
  simp [ready]

/-- At every intermediate tick the reference has no winner and leaves the state unchanged. -/
private theorem tick_idle (before : Before horizon) (level : Level horizon) (s : State) (now t : Int)
    (le : now ≤ t) (stop : t ≤ horizon)
    (idle : ∀ x, now ≤ x → x < t → ¬ ∃ c ∈ level, Possible s now c x) :
    tickLevel before level s now = tickLevel before level s t := by
  by_cases eq : now = t
  · rw [eq]
  have miss := (no_winner before level s now).mpr (idle now (by omega) (by omega))
  rw [tickLevel, ite_eq_left (by omega), miss]
  apply tick_idle before level s (now + 1) t (by omega) stop
  rintro x lo hi ⟨c, hc, h⟩
  exact idle x (by omega) hi ⟨c, hc, before_jump (by omega) c x h⟩
termination_by (t - now).toNat
decreasing_by omega

/-- The two loops return identical state, still valid for the next priority level. -/
theorem level_correct (before : Before horizon) (level : Level horizon) (s : State) (now : Int)
    (cache : Cache horizon) (valid : Valid s) (sound : Sound level s now cache) :
    jumpLevel before level s now cache = tickLevel before level s now ∧
    Valid (tickLevel before level s now) := by
  rw [jumpLevel]
  by_cases running : now < horizon
  · rw [ite_eq_left running]
    dsimp only
    rw [same_ready valid sound]
    have updated := refresh_sound valid sound
    cases win : choose before now (ready level s now) with
    | some c =>
      have readyNow := (List.mem_filter.mp (choose_mem win)).2
      have ok : Possible s now c now := of_decide_eq_true readyNow
      rw [tickLevel, ite_eq_left running, win]
      apply level_correct before level (place s now c) (now + c.duration) _ (place_valid s valid now c)
      rintro a ha miss ⟨x, hx⟩
      exact updated a ha miss ⟨x, before_place ok a x hx⟩
    | none =>
      have spec := next_correct valid sound
      cases next : nextStart level s now cache with
      | none =>
        rw [next] at spec
        have idle := tick_idle before level s now horizon (by omega) (by omega)
          (fun x _ _ h => spec ⟨x, h⟩)
        rw [idle, tickLevel, ite_eq_right (by omega)]
        exact ⟨rfl, valid⟩
      | some t =>
        rw [next] at spec
        obtain ⟨⟨c, hc, possible⟩, least⟩ := spec
        obtain ⟨le, _, bound⟩ := bounds possible
        have advance : now < t := by
          apply Decidable.byContradiction
          intro h
          have eq : t = now := by omega
          rw [eq] at possible
          exact (no_winner before level s now).mp win ⟨c, hc, possible⟩
        have idle := tick_idle before level s now t le (by omega)
          (fun x _ hi h => (Int.not_le.mpr hi) (least x h))
        dsimp only
        rw [idle, ite_eq_left advance]
        apply level_correct before level s t _ valid
        rintro a ha miss ⟨x, hx⟩
        exact updated a ha miss ⟨x, before_jump le a x hx⟩
  · rw [ite_eq_right running, tickLevel, ite_eq_right running]
    exact ⟨rfl, valid⟩
termination_by (horizon - now).toNat
decreasing_by
  · omega
  · have := c.positive
    omega

/-- Each fresh level starts at t0 with an empty cache and all previously occupied time. -/
theorem compact_eq_reference (before : Before horizon) (t0 : Int) (s : State)
    (levels : List (Level horizon)) (valid : Valid s) :
    compact before t0 s levels = reference before t0 s levels := by
  unfold compact reference
  induction levels generalizing s with
  | nil => rfl
  | cons level rest ih =>
    obtain ⟨same, stillValid⟩ := level_correct before level s t0 (fun _ => false) valid (by simp [Sound])
    rw [List.foldl_cons, List.foldl_cons, same]
    exact ih _ stillValid

#print axioms compact_eq_reference

/-- The order here is the sequence of calls to place, including the reset of now between levels. -/
theorem placement_sequence (before : Before horizon) (t0 : Int) (s : State)
    (levels : List (Level horizon)) (valid : Valid s) :
    (compact before t0 s levels).placements.reverse =
      (reference before t0 s levels).placements.reverse := by
  rw [compact_eq_reference before t0 s levels valid]

#print axioms placement_sequence

section Examples

private def lowerId : Before 11 := fun _ a b => a.id < b.id

private def initial : State :=
  { busy := [⟨4, 6⟩], resumeEnd := 0, urgent := some 4
    remaining := fun i => if i = 1 ∨ i = 4 then 2 else 1
    earliest := fun _ => 0 }

private def high : Level 11 :=
  [⟨3, 2, 0, [⟨0, 1⟩], by decide, by simp [Chronological], by simp⟩,
   ⟨2, 1, 0, [⟨0, 11⟩], by decide, by simp [Chronological], by simp⟩,
   ⟨1, 2, 6, [⟨0, 11⟩], by decide, by simp [Chronological], by simp⟩]

private def low : Level 11 :=
  [⟨4, 1, 0, [⟨0, 11⟩], by decide, by simp [Chronological], by simp⟩]

-- Task 3 is exhausted immediately. Task 1 wins the tie and must wait until 6
-- for its next slot. Task 4 fills the gap before the urgent run, then resumes at 8.
example : (compact lowerId 0 initial [high, low]).placements.reverse =
    [(1, 0), (2, 2), (1, 6), (4, 3), (4, 8)] := by decide +kernel

-- RESUME until 3 rules out task 1 before the urgent run. Task 2 still fits exactly.
example : (reference lowerId 0 { initial with resumeEnd := 3 } [high]).placements.reverse =
    [(2, 0), (1, 6)] := by
  rw [← compact_eq_reference lowerId 0 _ _ (by simp [Valid, ByStart, initial])]
  decide +kernel

end Examples
end Planner.Compact
