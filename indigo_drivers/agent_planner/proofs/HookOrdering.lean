import Std

/-! planner_trigger_next, compare_hooks, planner_hook_select and the
served-mask part of begin_occurrence (DESIGN §§11.1–11.2). Trigger numbers
match planner_trigger. UUID ranks are increasing strcmp order. -/

namespace Planner.Hooks

def precedence : List Nat := [6, 3, 1, 7, 0, 2, 5, 4]
abbrev Mask := Nat → Bool

def next (pending allowed : Mask) := precedence.find? fun t => pending t && allowed t

theorem first (pending allowed : Mask) (t : Nat) :
    next pending allowed = some t ↔ pending t ∧ allowed t ∧
      ∃ before after, precedence = before ++ t :: after ∧
        ∀ x ∈ before, pending x = false ∨ allowed x = false := by
  simp [next, List.find?_eq_some_iff_append, and_assoc]

structure Hook where
  id : Nat
  priority : Int
  created : Int
  enabled : Bool
  declares : Mask

def before (a b : Hook) : Bool :=
  if a.priority ≠ b.priority then decide (a.priority > b.priority)
  else if a.created ≠ b.created then decide (a.created < b.created)
  else decide (a.id ≤ b.id)

def select (hooks : List Hook) (t size : Nat) :=
  ((hooks.filter (fun h => h.enabled && h.declares t)).take size).mergeSort before

theorem sorted (hooks : List Hook) (t size : Nat) :
    (select hooks t size).Pairwise (fun a b => before a b = true) := by
  apply List.pairwise_mergeSort
  · intro a b c
    simp [before]
    grind
  · intro a b
    simp [before]
    grind

theorem unique (hooks : List Hook) (t size : Nat) (ids : (hooks.map Hook.id).Nodup) :
    ((select hooks t size).map Hook.id).Nodup := by
  unfold select
  apply ((List.mergeSort_perm _ _).symm.map Hook.id).nodup
  exact ids.sublist (((List.take_sublist _ _).trans List.filter_sublist).map _)

theorem exact_selection (hooks : List Hook) (t size : Nat) (capacity : hooks.length ≤ size)
    (h : Hook) : h ∈ select hooks t size ↔ h ∈ hooks ∧ h.enabled ∧ h.declares t := by
  unfold select
  rw [List.mem_mergeSort, List.take_of_length_le (Nat.le_trans (List.length_filter_le _ _) capacity)]
  simp

/-- Per UUID, consume an already served bit or mark other pending triggers
that this same hook also declares. The first component means enqueue. -/
def serve (h : Hook) (served following : Mask) (t : Nat) : Bool × Mask :=
  if served t then (false, fun x => x != t && served x)
  else (true, fun x => served x || (h.declares x && following x))

theorem shared_once (h : Hook) (served following later : Mask) (a b : Nat)
    (fresh : served a = false) (shared : h.declares b) (pending : following b) :
    let firstStep := serve h served following a
    let secondStep := serve h firstStep.2 later b
    firstStep.1 ∧ secondStep.1 = false ∧ secondStep.2 b = false := by
  simp [serve, fresh, shared, pending]

end Planner.Hooks
