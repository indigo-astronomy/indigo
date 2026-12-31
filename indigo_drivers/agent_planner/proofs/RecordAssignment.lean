import ExecutionCounts

/-! commit, next_slot and assign (DESIGN §§5.2–5.3).
Partition the time-ordered slots as the taken bitmap does. Kept entries
carry (slot index, record index). Fresh indices name potential allocations,
only the prefix actually assigned is materialized. -/

namespace Planner.Assignment

def eligible (planned unplanned : List Nat) (outstanding : Nat) :=
  planned ++ unplanned.take (min unplanned.length outstanding)

def available (kept : List (Nat × Nat)) (candidates newIds : List Nat) :=
  candidates.filter (fun r => !(kept.map Prod.snd).contains r) ++ newIds

def commit (kept : List (Nat × Nat)) (free candidates newIds : List Nat) :=
  kept ++ free.zip ((available kept candidates newIds).take free.length)

theorem one_to_one (kept : List (Nat × Nat)) (free candidates newIds : List Nat)
    (slots : (kept.map Prod.fst ++ free).Nodup)
    (uniqueKept : (kept.map Prod.snd).Nodup)
    (existing : ∀ i ∈ kept.map Prod.snd, i ∈ candidates)
    (records : (candidates ++ newIds).Nodup) (capacity : free.length ≤ newIds.length) :
    let assignments := commit kept free candidates newIds
    assignments.map Prod.fst = kept.map Prod.fst ++ free ∧
    (assignments.map Prod.fst).Nodup ∧ (assignments.map Prod.snd).Nodup ∧
    ∀ pair ∈ kept, pair ∈ assignments := by
  let supply := available kept candidates newIds
  have enough : (supply.take free.length).length = free.length := by
    simp [supply, available]
    omega
  have first : (commit kept free candidates newIds).map Prod.fst = kept.map Prod.fst ++ free := by
    rw [commit, List.map_append, List.map_fst_zip (Nat.le_of_eq enough.symm)]
  refine ⟨first, first.symm ▸ slots, ?_, fun _ h => List.mem_append_left _ h⟩
  rw [commit, List.map_append, List.map_snd_zip (Nat.le_of_eq enough), List.nodup_append]
  obtain ⟨old, fresh, separate⟩ := List.nodup_append.mp records
  have nodup : supply.Nodup := by
    unfold supply available
    rw [List.nodup_append]
    exact ⟨old.sublist List.filter_sublist, fresh, fun a h => separate a (List.mem_filter.mp h).1⟩
  refine ⟨uniqueKept, nodup.sublist (List.take_sublist _ _), ?_⟩
  intro i hi j hj eq
  subst j
  have h : i ∈ supply := List.mem_of_mem_take hj
  rcases List.mem_append.mp h with old | new
  · have := (List.mem_filter.mp old).2
    simp [hi] at this
  · exact separate _ (existing _ hi) _ new rfl

end Planner.Assignment
