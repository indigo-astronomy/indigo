import EarliestStart

/-! add_item, remove_item, the three search edits and write_back (DESIGN §7.8).
Reordering is abstracted by permutations. Record indices refer to kept PLANNED
rows and are local to the candidate. A slot stores start, latest and record. -/

namespace Planner.Altitude

structure Item where
  task : Nat
  start : Int
  record : Option Nat
  deriving DecidableEq, Repr

structure Slot where
  start : Int
  latest : Int
  record : Option Nat
  deriving DecidableEq, Repr

def placed (c : Nat) (xs : List Item) := (xs.map Item.task).count c

def writeBack (latest : Item → Int) (c : Nat) (xs : List Item) :=
  xs.filterMap fun i => if i.task = c then some (Slot.mk i.start (latest i) i.record) else none

theorem written (latest : Item → Int) (c : Nat) (xs : List Item) :
    (writeBack latest c xs).length = placed c xs ∧
    ∀ i ∈ xs, i.task = c → ⟨i.start, latest i, i.record⟩ ∈ writeBack latest c xs := by
  constructor
  · unfold placed writeBack
    induction xs with
    | nil => rfl
    | cons i xs ih =>
      by_cases h : i.task = c <;> simp [h, ih]
  · intro i hi h
    exact List.mem_filterMap.mpr ⟨i, hi, by simp [h]⟩

/-- A projection of successful changes. Rejects and score tests can only
remove edits. A move/exchange removes the selected rows, then reinserts
the same task(s). No inserted or moved item gets a kept record. -/
inductive Edit : List Item → List Item → Prop
  | move {xs ys rest a t} (before : xs.Perm (a :: rest)) (free : a.record = none)
      (after : ys.Perm ({ a with start := t } :: rest)) : Edit xs ys
  | exchange {xs ys rest a b t} (before : xs.Perm (a :: b :: rest))
      (freeA : a.record = none) (freeB : b.record = none)
      (after : ys.Perm ({ b with start := a.start } :: { a with start := t } :: rest)) : Edit xs ys
  | insert {xs ys c t} (after : ys.Perm (⟨c, t, none⟩ :: xs)) : Edit xs ys

inductive Search : List Item → List Item → Prop
  | stop (xs) : Search xs xs
  | more {xs ys zs} : Edit xs ys → Search ys zs → Search xs zs

def pinned (xs : List Item) := xs.filter fun i => i.record.isSome

theorem edit_preserves {xs ys : List Item} (e : Edit xs ys) (c : Nat) :
    placed c xs ≤ placed c ys ∧ (pinned xs).Perm (pinned ys) := by
  have count {a b : List Item} (h : a.Perm b) : placed c a = placed c b :=
    (h.map Item.task).count_eq c
  have fixed {a b : List Item} (h : a.Perm b) : (pinned a).Perm (pinned b) :=
    h.filter _
  cases e with
  | move before free after =>
    rw [count before, count after]
    refine ⟨Nat.le_refl _, (fixed before).trans (List.Perm.trans ?_ (fixed after).symm)⟩
    simp [pinned, free]
  | exchange before ha hb after =>
    rw [count before, count after]
    refine ⟨?_, (fixed before).trans (List.Perm.trans ?_ (fixed after).symm)⟩
    · simp [placed, List.count_cons]
      omega
    · simp [pinned, ha, hb]
  | insert after =>
    rw [count after]
    refine ⟨?_, List.Perm.trans ?_ (fixed after).symm⟩
    · simp [placed, List.count_cons]
    · simp [pinned]

theorem search_preserves {xs ys : List Item} (search : Search xs ys) (c : Nat) :
    placed c xs ≤ placed c ys ∧ (pinned xs).Perm (pinned ys) := by
  induction search with
  | stop => exact ⟨Nat.le_refl _, List.Perm.refl _⟩
  | more edit _ ih =>
    have step := edit_preserves edit c
    exact ⟨Nat.le_trans step.1 ih.1, step.2.trans ih.2⟩

theorem no_loss {seed out : List Item} (search : Search seed out) (latest : Item → Int) (c : Nat) :
    placed c seed ≤ (writeBack latest c out).length := by
  rw [(written latest c out).1]
  exact (search_preserves search c).1

end Planner.Altitude
