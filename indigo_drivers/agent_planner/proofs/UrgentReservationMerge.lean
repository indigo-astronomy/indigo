import EarliestStart

/-!
# Merging urgent reservations in the Planner Agent

Replay from the repository root with Lean 4.37.1 and its standard library.

```sh
cd indigo_drivers/agent_planner/proofs
out=$(mktemp -d)
lean -DwarningAsError=true -o "$out/EarliestStart.olean" EarliestStart.lean
LEAN_PATH="$out" lean -DwarningAsError=true UrgentReservationMerge.lean
```

This models the merge in `reserve_urgent` in `../indigo_agent_planner_plan.c`.
The input is the sequence appended to `run->reserved`, in order. Each run
has positive duration and starts at or after the previous end (`now`).
Assume nonnegative forecast starts so no real end equals the initial zero
sentinel. The first call of `occupy` on [0, 0) has no effect. `mergeFrom`
holds the pending interval, emits it when the gap is at least `shortest`,
and flushes it at the end. Otherwise only its end changes.

For any ordinary candidate, the minimum of the positive effective durations
satisfies 0 < shortest ≤ duration. We take that bound and the forecast as
inputs. As in EarliestStart, assume valid arrays and counts and representable
signed time_t arithmetic in seconds, including the gap subtraction. The
proof concerns placement after a completed forecast. It does not verify
forecast selection, storage management, or execution of the C source.
-/

namespace Planner

private def mergeFrom (shortest : Int) (pending : Interval) : List Interval → List Interval
  | [] => [pending]
  | b :: rest =>
    if b.start - pending.stop ≥ shortest then
      pending :: mergeFrom shortest b rest
    else
      mergeFrom shortest ⟨pending.start, b.stop⟩ rest

def mergeUrgent (shortest : Int) : List Interval → List Interval
  | [] => []
  | a :: rest => mergeFrom shortest a rest

def PositiveRuns (runs : List Interval) : Prop :=
  ∀ b ∈ runs, b.start < b.stop

/-- A run avoiding both neighbors but inside their hull would have to
start at or after a.stop and finish by b.start. The gap is too short. -/
private theorem short_gap (a b : Interval) (d x : Int)
    (ha : a.start < a.stop) (hb : b.start < b.stop) (order : a.stop ≤ b.start)
    (short : b.start - a.stop < d) :
    (x + d ≤ a.start ∨ b.stop ≤ x) ↔
      (x + d ≤ a.start ∨ a.stop ≤ x) ∧ (x + d ≤ b.start ∨ b.stop ≤ x) := by
  omega

/-- Every emitted interval survives the empty-interval check in occupy.
The first urgent start remains covered even after a chain of extensions. -/
private theorem mergeFrom_spec (shortest : Int)
    (a : Interval) (rest : List Interval) (positive : PositiveRuns (a :: rest))
    (ordered : Chronological (a :: rest)) :
    let out := mergeFrom shortest a rest
    PositiveRuns out ∧ (∃ b ∈ out, b.start = a.start) ∧
      ∀ d x, shortest ≤ d → (Free out d x ↔ Free (a :: rest) d x) := by
  induction rest generalizing a with
  | nil => exact ⟨positive, ⟨a, List.mem_cons_self, rfl⟩, fun _ _ _ => Iff.rfl⟩
  | cons b rest ih =>
    obtain ⟨ha, tailPos⟩ := List.forall_mem_cons.mp positive
    obtain ⟨hb, restPos⟩ := List.forall_mem_cons.mp tailPos
    obtain ⟨first, tailOrd⟩ := List.pairwise_cons.mp ordered
    have ab := first b List.mem_cons_self
    dsimp only
    rw [mergeFrom]
    split
    · obtain ⟨pos, _, free⟩ := ih b tailPos tailOrd
      refine ⟨List.forall_mem_cons.mpr ⟨ha, pos⟩, ⟨a, List.mem_cons_self, rfl⟩, ?_⟩
      intro d x long
      specialize free d x long
      simp only [Free, List.forall_mem_cons] at free ⊢
      rw [free]
    · have hullPos : PositiveRuns (⟨a.start, b.stop⟩ :: rest) :=
        List.forall_mem_cons.mpr ⟨by dsimp; omega, restPos⟩
      have hullOrd : Chronological (⟨a.start, b.stop⟩ :: rest) :=
        List.pairwise_cons.mpr (List.pairwise_cons.mp tailOrd)
      obtain ⟨pos, head, free⟩ := ih _ hullPos hullOrd
      refine ⟨pos, head, ?_⟩
      intro d x long
      apply (free d x long).trans
      simp only [Free, List.forall_mem_cons]
      rw [short_gap a b d x ha hb ab (by omega), and_assoc]

theorem mergeUrgent_free (runs : List Interval) (shortest d x : Int)
    (positive : PositiveRuns runs) (ordered : Chronological runs) (long : shortest ≤ d) :
    Free (mergeUrgent shortest runs) d x ↔ Free runs d x := by
  cases runs with
  | nil => exact Iff.rfl
  | cons a rest => exact (mergeFrom_spec shortest a rest positive ordered).2.2 d x long

/-- The base request supplies the lower bound, ordinary duration, RESUME
end and all other occupied intervals (already accepted by occupy). The
first urgent start always comes from the original reserved array. Model
occupy's sorted insertion by sorting the combined list. Only membership
and start order matter, including when fixed intervals overlap or tie. -/
def withUrgent (base : Request) (runs emitted : List Interval) : Request :=
  { base with
    occupied := (base.occupied ++ emitted).mergeSort (fun a b => decide (a.start ≤ b.start))
    urgent := runs.head?.map Interval.start }

private theorem occupied_sorted (base : Request) (runs emitted : List Interval) :
    ByStart (withUrgent base runs emitted).occupied := by
  let le := fun a b : Interval => decide (a.start ≤ b.start)
  have trans : ∀ a b c, le a b → le b c → le a c := by simp [le]; intros; omega
  have total : ∀ a b, le a b || le b a := by simp [le]; intros; omega
  simpa [ByStart, withUrgent, le] using
    List.pairwise_mergeSort (le := le) trans total (base.occupied ++ emitted)

private theorem occupied_covered (base : Request) (runs : List Interval) (shortest : Int)
    (positive : PositiveRuns runs) (ordered : Chronological runs) :
    Covered (withUrgent base runs runs) ∧
    Covered (withUrgent base runs (mergeUrgent shortest runs)) := by
  cases runs with
  | nil => simp [Covered, withUrgent]
  | cons a rest =>
    obtain ⟨pos, ⟨b, hb, same⟩, _⟩ := mergeFrom_spec shortest a rest positive ordered
    have ha := positive a List.mem_cons_self
    have hpos := pos b hb
    simp only [Covered, withUrgent, List.head?_cons, Option.map_some, Option.some.injEq,
      forall_eq', List.mem_mergeSort, List.mem_append]
    exact ⟨⟨a, Or.inr List.mem_cons_self, by omega, ha⟩, ⟨b, Or.inr hb, by omega, by omega⟩⟩

theorem occupied_free (base : Request) (runs : List Interval) (shortest x : Int)
    (positive : PositiveRuns runs) (ordered : Chronological runs) (long : shortest ≤ base.duration) :
    Free (withUrgent base runs (mergeUrgent shortest runs)).occupied base.duration x ↔
      Free (withUrgent base runs runs).occupied base.duration x := by
  have free := mergeUrgent_free runs shortest base.duration x positive ordered long
  simp only [withUrgent, Free, List.mem_mergeSort, List.forall_mem_append] at free ⊢
  rw [free]

theorem mergeUrgent_feasible (base : Request) (runs spans : List Interval) (shortest : Int)
    (positive : PositiveRuns runs) (ordered : Chronological runs) (long : shortest ≤ base.duration) :
    Feasible (withUrgent base runs (mergeUrgent shortest runs)) spans =
      Feasible (withUrgent base runs runs) spans := by
  funext x
  have free := occupied_free base runs shortest x positive ordered long
  simp only [Feasible, Fits, ResumeSafe, withUrgent] at free ⊢
  rw [free]

private theorem earliest_unique {P : Int → Prop} {a b : Option Int}
    (ha : Earliest P a) (hb : Earliest P b) : a = b := by
  cases a <;> cases b
  · rfl
  · exact (ha ⟨_, hb.1⟩).elim
  · exact (hb ⟨_, ha.1⟩).elim
  · exact congrArg some (Int.le_antisymm (ha.2 _ hb.1) (hb.2 _ ha.1))

/-- The same least start or the same failure, including when RESUME
excludes an otherwise free start. Applying getD (-1) gives the C result. -/
theorem mergeUrgent_earliestStart (base : Request) (runs spans : List Interval) (shortest : Int)
    (positive : PositiveRuns runs) (ordered : Chronological runs)
    (minimum : 0 < shortest) (long : shortest ≤ base.duration) (spanOrder : Chronological spans) :
    earliestStart (withUrgent base runs (mergeUrgent shortest runs)) spans =
      earliestStart (withUrgent base runs runs) spans := by
  have duration : 0 < base.duration := by omega
  obtain ⟨raw, merged⟩ := occupied_covered base runs shortest positive ordered
  have spec := earliestStart_correct (withUrgent base runs (mergeUrgent shortest runs)) spans
    duration (occupied_sorted _ _ _) merged spanOrder
  rw [mergeUrgent_feasible base runs spans shortest positive ordered long] at spec
  exact earliest_unique spec (earliestStart_correct (withUrgent base runs runs) spans
    duration (occupied_sorted _ _ _) raw spanOrder)

/-- With a nonnegative lower bound, NO_TIME is distinct from any feasible
start. Failure after merging means exactly that the raw forecast left no slot. -/
theorem mergeUrgent_noTime (base : Request) (runs spans : List Interval) (shortest : Int)
    (positive : PositiveRuns runs) (ordered : Chronological runs)
    (minimum : 0 < shortest) (long : shortest ≤ base.duration) (spanOrder : Chronological spans)
    (nonneg : 0 ≤ base.lower) :
    (earliestStart (withUrgent base runs (mergeUrgent shortest runs)) spans).getD (-1) = -1 ↔
      ¬ ∃ x, Feasible (withUrgent base runs runs) spans x := by
  rw [mergeUrgent_earliestStart base runs spans shortest positive ordered minimum long spanOrder]
  have raw := (occupied_covered base runs shortest positive ordered).1
  have duration : 0 < base.duration := by omega
  exact (earliestStart_result (withUrgent base runs runs) spans nonneg duration
    (occupied_sorted _ _ _) raw spanOrder).1

/-- At equality the two reservations stay separate and the shortest
ordinary execution can touch both, subject to the other constraints. -/
theorem mergeUrgent_exactFit (a b : Interval) (shortest : Int) (gap : b.start - a.stop = shortest) :
    mergeUrgent shortest [a, b] = [a, b] ∧ Free (mergeUrgent shortest [a, b]) shortest a.stop := by
  simp [mergeUrgent, mergeFrom, gap, Free]
  omega

#print axioms mergeUrgent_free
#print axioms mergeUrgent_feasible
#print axioms mergeUrgent_earliestStart
#print axioms mergeUrgent_noTime
#print axioms mergeUrgent_exactFit

-- Two short gaps are absorbed in sequence. The exact gap after them is kept.
example : mergeUrgent 3 [⟨1, 3⟩, ⟨5, 6⟩, ⟨7, 9⟩, ⟨12, 14⟩] =
    [⟨1, 9⟩, ⟨12, 14⟩] := by rfl

end Planner
