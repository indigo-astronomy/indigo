import AltitudePreservation

/-! find_best_start, chain_holds, overlap_free and exchange_executions,
DESIGN §7.8. Request.lower is first_earliest. Request.occupied contains
fixed intervals. The remaining items exclude the one or two selected rows. -/

namespace Planner.Altitude

structure Rules where
  request : Nat → Request
  spans : Nat → List Interval
  spacing : Nat → Int
  covered : ∀ c, Covered (request c)

def finish (r : Rules) (i : Item) := i.start + (r.request i.task).duration

def compatible (r : Rules) (i j : Item) : Prop :=
  (finish r i ≤ j.start ∨ finish r j ≤ i.start) ∧
  (i.task = j.task → r.spacing i.task ≤ max (i.start - j.start) (j.start - i.start))

def valid (r : Rules) (xs : List Item) : Prop :=
  (∀ i ∈ xs, Feasible (r.request i.task) (r.spans i.task) i.start) ∧ xs.Pairwise (compatible r)

def checkOther (r : Rules) (i j : Item) : Bool :=
  let difference := if j.start > i.start then j.start - i.start else i.start - j.start
  decide (¬(j.start < finish r i ∧ finish r j > i.start) ∧
    ¬(i.task = j.task ∧ r.spacing i.task > 0 ∧ difference < r.spacing i.task))

def itemFeasible (r : Rules) (rest : List Item) (i : Item) : Bool :=
  let q := r.request i.task
  let span := (r.spans i.task).find? fun s => decide (s.start ≤ i.start ∧ finish r i ≤ s.stop)
  match span with
  | none => false
  | some s => decide (clearUrgent q s i.start = i.start ∧ i.start ≥ q.lower) &&
      q.occupied.all (fun b => decide (¬(b.start < finish r i ∧ b.stop > i.start))) &&
      rest.all (checkOther r i)

theorem other_checked (r : Rules) (i j : Item) :
    checkOther r i j = true ↔ compatible r i j := by
  simp [checkOther, compatible]
  grind

/-- In a gap of collect_busy every occupied interval ends before its left
edge or starts at or after its right edge. All evaluated points, including
the high endpoint, are safe after chain_holds. -/
theorem inside_gap (r : Rules) (i : Item) (s : Interval) (left right : Int)
    (gap : ∀ b ∈ (r.request i.task).occupied, b.stop ≤ left ∨ right ≤ b.start)
    (lo : clearUrgent (r.request i.task) s (max (max left s.start) (r.request i.task).lower) ≤ i.start)
    (hi : i.start ≤ min right s.stop - (r.request i.task).duration) :
    Fits (r.request i.task) s i.start := by
  have raised : ∀ x, x ≤ clearUrgent (r.request i.task) s x := by
    intro x
    unfold clearUrgent
    split
    · exact Int.le_refl _
    · dsimp only
      omega
  have floor := Int.le_trans (raised _) lo
  have free : Free (r.request i.task).occupied (r.request i.task).duration i.start := by
    intro b hb
    have := gap b hb
    omega
  have ok := (clearUrgent_iff _ (r.covered i.task) s _ _ free).mp lo
  exact ⟨by omega, by omega, by omega, free, ok.2⟩

theorem checked (r : Rules) (rest : List Item) (i : Item) (pass : itemFeasible r rest i) :
    Feasible (r.request i.task) (r.spans i.task) i.start ∧ ∀ j ∈ rest, compatible r i j := by
  simp only [itemFeasible] at pass
  split at pass
  · contradiction
  · rename_i s found
    have span := List.mem_of_find?_eq_some found
    have fit := List.find?_some found
    simp only [decide_eq_true_eq] at fit
    simp only [Bool.and_eq_true, decide_eq_true_eq, List.all_eq_true, other_checked] at pass
    obtain ⟨⟨⟨clear, lower⟩, fixed⟩, other⟩ := pass
    have free : Free (r.request i.task).occupied (r.request i.task).duration i.start := by
      intro b hb
      specialize fixed b hb
      unfold finish at fixed
      omega
    exact ⟨⟨s, span, lower, fit.1, fit.2, free, ((clearUrgent_iff _ (r.covered _) s i.start _ free).mp (by omega)).2⟩, other⟩

theorem perm_valid (r : Rules) {xs ys : List Item} (h : xs.Perm ys) (v : valid r xs) :
    valid r ys := by
  refine ⟨fun i hi => v.1 i (h.mem_iff.mpr hi), h.pairwise v.2 ?_⟩
  unfold compatible
  grind

/-- For move_execution and insert_outstanding the search enumerates gaps
instead of calling item_feasible. The removed item is absent from rest. -/
theorem interval_edit (r : Rules) (i : Item) (s : Interval) (left right : Int)
    (rest out : List Item) (prior : valid r rest) (span : s ∈ r.spans i.task)
    (fixed : ∀ b ∈ (r.request i.task).occupied, b.stop ≤ left ∨ right ≤ b.start)
    (gap : ∀ j ∈ rest, finish r j ≤ left ∨ right ≤ j.start)
    (lo : clearUrgent (r.request i.task) s (max (max left s.start) (r.request i.task).lower) ≤ i.start)
    (hi : i.start ≤ min right s.stop - (r.request i.task).duration)
    (chain : ∀ j ∈ rest, i.task = j.task →
      r.spacing i.task ≤ (if j.start > i.start then j.start - i.start else i.start - j.start))
    (placed : (i :: rest).Perm out) : valid r out := by
  have fit := inside_gap r i s left right fixed lo hi
  refine perm_valid r placed ⟨List.forall_mem_cons.mpr ⟨⟨s, span, fit⟩, prior.1⟩,
    List.pairwise_cons.mpr ⟨?_, prior.2⟩⟩
  intro j hj
  have h := gap j hj
  have start : left ≤ i.start := by
    unfold clearUrgent at lo
    split at lo <;> simp only at lo <;> omega
  have last : finish r i ≤ right := by unfold finish; omega
  exact ⟨by omega, fun same => by have := chain j hj same; omega⟩

theorem move (r : Rules) (i : Item) (rest out : List Item)
    (prior : valid r rest) (pass : itemFeasible r rest i) (placed : (i :: rest).Perm out) :
    valid r out := by
  have h := checked r rest i pass
  exact perm_valid r placed ⟨List.forall_mem_cons.mpr ⟨h.1, prior.1⟩, List.pairwise_cons.mpr ⟨h.2, prior.2⟩⟩

def swapped (r : Rules) (a b : Item) :=
  ({ b with start := a.start }, { a with start := finish r b - (r.request a.task).duration })

/-- Both C tests skip both neighbors. Their mutual separation must follow
from the old gap and the two new starts, not from either test. -/
theorem exchange (r : Rules) (a b : Item) (rest out : List Item)
    (prior : valid r rest) (order : finish r a ≤ b.start) (diff : a.task ≠ b.task)
    (first : itemFeasible r rest (swapped r a b).1) (second : itemFeasible r rest (swapped r a b).2)
    (placed : ((swapped r a b).1 :: (swapped r a b).2 :: rest).Perm out) :
    valid r out := by
  have h := checked r rest _ first
  have tail := move r _ rest _ prior second (List.Perm.refl _)
  have pair : compatible r (swapped r a b).1 (swapped r a b).2 := by
    simp [compatible, swapped, finish, Ne.symm diff]
    unfold finish at order
    omega
  exact perm_valid r placed ⟨List.forall_mem_cons.mpr ⟨h.1, tail.1⟩,
    List.pairwise_cons.mpr ⟨List.forall_mem_cons.mpr ⟨pair, h.2⟩, tail.2⟩⟩

end Planner.Altitude
