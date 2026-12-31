import AltitudeFeasibility

/-! kept_from, seed_kept and the kept branch of place_altitude (DESIGN
§7.8). Inputs are the sorted PLANNED records. In this projection insertion
can prepend, since feasibility and kept_from inspect every earlier item. -/

namespace Planner.Altitude

structure Settings where
  now : Int
  progressEnd : Int
  shiftLimit : Int
  slots : Nat → Nat

structure Seed where
  items : List Item
  follow : Int

def keptFrom (r : Rules) (c : Nat) (follow : Int) (xs : List Item) :=
  xs.foldl (fun t i =>
    if i.task = c ∧ r.spacing c > 0 then max t (i.start + r.spacing c) else t)
    (max follow (r.request c).lower)

theorem keptFrom_le (r : Rules) (c : Nat) (follow x : Int) (xs : List Item) :
    keptFrom r c follow xs ≤ x ↔ follow ≤ x ∧ (r.request c).lower ≤ x ∧
      ∀ i ∈ xs, i.task = c → r.spacing c > 0 → i.start + r.spacing c ≤ x := by
  induction xs generalizing follow with
  | nil => simp [keptFrom]; omega
  | cons i xs ih =>
    let t := if i.task = c ∧ r.spacing c > 0 then max follow (i.start + r.spacing c) else follow
    have eq : keptFrom r c follow (i :: xs) = keptFrom r c t xs := by
      unfold keptFrom t
      rw [List.foldl_cons]
      congr 1
      split <;> omega
    rw [eq, ih, List.forall_mem_cons]
    unfold t
    grind

def shifted (r : Rules) (s : Settings) (seed : Seed) (i : Item) :=
  let lower := keptFrom r i.task seed.follow seed.items
  if i.start < lower ∧ lower - i.start ≤ s.shiftLimit then { i with start := lower }
  else if s.progressEnd > s.now ∧ i.start = s.progressEnd ∧
      itemFeasible r seed.items { i with start := s.now } then { i with start := s.now }
  else i

def keep (r : Rules) (s : Settings) (seed : Seed) (i : Item) :=
  let j := shifted r s seed i
  if placed i.task seed.items < s.slots i.task ∧ itemFeasible r seed.items j then
    Seed.mk (j :: seed.items) (max seed.follow (finish r j))
  else seed

theorem retained (r : Rules) (s : Settings) (seed : Seed) (i : Item) (tail : List Item)
    (fixed : i.record.isSome) (room : placed i.task seed.items < s.slots i.task)
    (fit : itemFeasible r seed.items (shifted r s seed i))
    (out : List Item) (search : Search (((i :: tail).foldl (keep r s) seed).items) out)
    (latest : Item → Int) :
    ⟨(shifted r s seed i).start, latest (shifted r s seed i), i.record⟩ ∈ writeBack latest i.task out := by
  let j := shifted r s seed i
  have stable : j.record = i.record ∧ j.task = i.task := by
    unfold j shifted
    dsimp only
    split <;> try split
    all_goals exact ⟨rfl, rfl⟩
  have persists (xs : List Item) (state : Seed) (h : j ∈ state.items) :
      j ∈ (xs.foldl (keep r s) state).items := by
    induction xs generalizing state with
    | nil => exact h
    | cons a xs ih =>
      apply ih
      simp only [keep]
      split
      · exact List.mem_cons_of_mem _ h
      · exact h
  have member : j ∈ ((i :: tail).foldl (keep r s) seed).items := by
    rw [List.foldl_cons]
    apply persists
    simp [keep, room, fit, j]
  have pin := (search_preserves search i.task).2
  have present := pin.mem_iff.mp (List.mem_filter.mpr ⟨member, stable.1 ▸ fixed⟩)
  have write := (written latest i.task out).2 j (List.mem_filter.mp present).1 stable.2
  rw [stable.1] at write
  exact write

theorem unchanged (r : Rules) (s : Settings) (seed : Seed) (i : Item)
    (onTime : keptFrom r i.task seed.follow seed.items ≤ i.start)
    (notEarly : i.start ≠ s.progressEnd) : shifted r s seed i = i := by
  simp [shifted, notEarly, show ¬i.start < keptFrom r i.task seed.follow seed.items by omega]

/-- Kept search uses counts even if its score falls below COMPACT.
The ordinary search must beat COMPACT by more than one micro-unit. -/
def select (tasks : List Nat) (compact kept fallback : List Item) (stable : Bool) (gain : Int) :=
  if stable && tasks.all (fun c => decide (placed c compact ≤ placed c kept)) then kept
  else if gain > 1 then fallback else compact

theorem holds (tasks : List Nat) (compact kept fallback : List Item) (stable : Bool) (gain : Int)
    (searched : Search compact fallback) (c : Nat) (hc : c ∈ tasks) :
    placed c compact ≤ placed c (select tasks compact kept fallback stable gain) := by
  unfold select
  split
  · rename_i h
    exact of_decide_eq_true (List.all_eq_true.mp (Bool.and_eq_true_iff.mp h).2 c hc)
  · split
    · exact (search_preserves searched c).1
    · exact Nat.le_refl _

end Planner.Altitude
