import Std

/-! take_snapshots, restore_snapshots, planner_plan (DESIGN §7.1).
A task identity is a stable pointer index. Execution payloads and unrelated
task fields are arbitrary. A list copies the occupied part of the array. -/

namespace Planner.Rollback

structure Task (record extra : Type) where
  rows : List record
  capacity : Nat
  reason : String
  other : extra

variable {α β : Type}

def snapshot (t : Task α β) := (t.rows, t.reason)

def restore (copy : List α × String) (t : Task α β) : Task α β :=
  { t with rows := copy.1, capacity := copy.1.length, reason := copy.2 }

def finish (old working : List (Task α β)) (reserved placed : Bool) :=
  if reserved && placed then working else List.zipWith restore (old.map snapshot) working

/-- Even if every task changed during settle and prepare, both abort paths
restore all rows and reasons, resetting capacities and preserving other fields. -/
theorem rollback (old working : List (Task α β)) (stable : old.length = working.length)
    (reserved placed : Bool) (abort : reserved = false ∨ placed = false) :
    let out := finish old working reserved placed
    out.map snapshot = old.map snapshot ∧
    out.map Task.capacity = old.map (fun t => t.rows.length) ∧
    out.map Task.other = working.map Task.other := by
  have stop : (reserved && placed) = false := by cases abort <;> simp_all
  simp only [finish, stop, Bool.false_eq_true, ↓reduceIte]
  induction old generalizing working with
  | nil => cases working <;> simp_all
  | cons t ts ih =>
    cases working with
    | nil => simp at stable
    | cons w ws =>
      simp only [List.length_cons, Nat.succ.injEq] at stable
      obtain ⟨a, b, c⟩ := ih ws stable
      simp only [List.map_cons, List.zipWith_cons_cons, a, b, c]
      exact ⟨rfl, rfl, rfl⟩

end Planner.Rollback
