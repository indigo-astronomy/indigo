import UrgentReservationMerge

/-! urgent_start and reserve_urgent (DESIGN §§7.1, 7.6, 10).
Unlike ordinary work, only the start second must be free of fixed runs.
Shrinking each span to its latest start plus one and using a unit request
makes scan's test b.start < x + 1 exactly the urgent loop test b.start ≤ x.
Recompute offers instead of caching. The tie rank encodes compare_candidates
at the offered time, smaller first. -/

namespace Planner.Forecast

def room (duration : Int) (s : Interval) : Interval := ⟨s.start, s.stop - duration + 1⟩

def first (fixed spans : List Interval) (lower duration : Int) :=
  earliestStart ⟨lower, 1, fixed, 0, none⟩ (spans.map (room duration))

theorem earliest (fixed spans : List Interval) (lower duration : Int)
    (sorted : ByStart fixed) (ordered : Chronological spans) (positive : 0 < duration) :
    Earliest (fun x => lower ≤ x ∧ (∃ s ∈ spans, s.start ≤ x ∧ x + duration ≤ s.stop) ∧
      ∀ b ∈ fixed, x < b.start ∨ b.stop ≤ x) (first fixed spans lower duration) := by
  let q : Request := ⟨lower, 1, fixed, 0, none⟩
  have order : Chronological (spans.map (room duration)) := by
    rw [Chronological, List.pairwise_map]
    exact List.Pairwise.imp (fun {a b} h => by simp only [room]; omega) ordered
  have spec := earliestStart_correct q _ (by simp [q]) sorted (by simp [Covered, q]) order
  have eq : Feasible q (spans.map (room duration)) = (fun x =>
      lower ≤ x ∧ (∃ s ∈ spans, s.start ≤ x ∧ x + duration ≤ s.stop) ∧
      ∀ b ∈ fixed, x < b.start ∨ b.stop ≤ x) := by
    funext x
    apply propext
    simp [Feasible, Fits, Free, ResumeSafe, room, q]
    grind
  rw [eq] at spec
  exact spec

/-- A cached miss remains a miss. A cached hit at or beyond the new
bound is still the exact minimum when the fixed intervals do not change. -/
theorem reuse (fixed spans : List Interval) (old lower duration : Int)
    (sorted : ByStart fixed) (ordered : Chronological spans) (positive : 0 < duration)
    (later : old ≤ lower) (fresh : ∀ t, first fixed spans old duration = some t → lower ≤ t) :
    first fixed spans lower duration = first fixed spans old duration := by
  have a := earliest fixed spans old duration sorted ordered positive
  have b := earliest fixed spans lower duration sorted ordered positive
  cases h : first fixed spans old duration with
  | none =>
    rw [h] at a
    cases k : first fixed spans lower duration with
    | none => rfl
    | some x =>
      rw [k] at b
      exact False.elim (a ⟨x, Int.le_trans later b.1.1, b.1.2⟩)
  | some t =>
    rw [h] at a
    cases k : first fixed spans lower duration with
    | none =>
      rw [k] at b
      exact False.elim (b ⟨t, fresh _ h, a.1.2⟩)
    | some x =>
      rw [k] at b
      have lo := a.2 x ⟨Int.le_trans later b.1.1, b.1.2⟩
      have hi := b.2 t ⟨fresh _ h, a.1.2⟩
      rw [Int.le_antisymm hi lo]

structure Key where
  time : Int
  priority : Int
  rank : Nat

def precedes (a b : Key) : Bool :=
  if a.time ≠ b.time then decide (a.time < b.time)
  else if a.priority ≠ b.priority then decide (a.priority > b.priority)
  else decide (a.rank ≤ b.rank)

def choose {α : Type} (key : α → Key) : List α → Option α
  | [] => none
  | a :: xs =>
    match choose key xs with
    | none => some a
    | some b => if precedes (key a) (key b) then some a else some b

theorem winner {α : Type} (key : α → Key) (xs : List α) :
    match choose key xs with
    | none => xs = []
    | some a => a ∈ xs ∧ ∀ b ∈ xs, precedes (key a) (key b) = true := by
  have refl (a : Key) : precedes a a := by simp [precedes]
  have trans (a b c : Key) (ab : precedes a b) (bc : precedes b c) : precedes a c := by
    simp [precedes] at *
    grind
  have total (a b : Key) (h : ¬precedes a b) : precedes b a := by
    simp [precedes] at *
    grind
  induction xs with
  | nil => rfl
  | cons a xs ih =>
    rw [choose]
    cases h : choose key xs with
    | none => rw [h] at ih; simp [show xs = [] from ih, refl]
    | some b =>
      rw [h] at ih
      dsimp only at ih ⊢
      by_cases ab : precedes (key a) (key b)
      · rw [ite_eq_left ab]
        exact ⟨List.mem_cons_self, List.forall_mem_cons.mpr ⟨refl _, fun c hc => trans _ _ _ ab (ih.2 c hc)⟩⟩
      · rw [ite_eq_right ab]
        exact ⟨List.mem_cons_of_mem _ ih.1, List.forall_mem_cons.mpr ⟨total _ _ ab, ih.2⟩⟩

structure Candidate where
  id : Nat
  duration : Int
  spacing : Int
  earliest : Int
  remaining : Nat
  spans : List Interval
  priority : Int
  rank : Int → Nat
  positive : 0 < duration
  ordered : Chronological spans

abbrev Offer := Candidate × Int

def key (o : Offer) : Key := ⟨o.2, o.1.priority, o.1.rank o.2⟩

def offer (fixed : List Interval) (now horizon : Int) (c : Candidate) : Option Offer :=
  if c.remaining = 0 then none else do
    let x ← first fixed c.spans (max now c.earliest) c.duration
    if x < horizon then some (c, x) else none

def advance (o : Offer) (c : Candidate) : Candidate :=
  if c.id = o.1.id then { c with earliest := o.2 + c.spacing, remaining := c.remaining - 1 }
  else c

/-- Use the total initial slot count as fuel. The safety result holds for every prefix. -/
def reserve (fixed : List Interval) (horizon : Int) : Nat → Int → List Candidate → List Interval
  | 0, _, _ => []
  | n + 1, now, cs =>
    match choose key (cs.filterMap (offer fixed now horizon)) with
    | none => []
    | some o =>
      let finish := o.2 + o.1.duration
      ⟨o.2, finish⟩ :: reserve fixed horizon n finish (cs.map (advance o))

theorem in_order (fixed : List Interval) (sorted : ByStart fixed) (horizon : Int)
    (fuel : Nat) (now : Int) (cs : List Candidate) :
    let runs := reserve fixed horizon fuel now cs
    PositiveRuns runs ∧ Chronological runs ∧ ∀ r ∈ runs, now ≤ r.start := by
  induction fuel generalizing now cs with
  | zero => simp [reserve, PositiveRuns, Chronological]
  | succ n ih =>
    rw [reserve]
    have best := winner key (cs.filterMap (offer fixed now horizon))
    split
    · simp [PositiveRuns, Chronological]
    · rename_i o h
      rw [h] at best
      obtain ⟨c, _, found⟩ := List.mem_filterMap.mp best.1
      have valid := earliest fixed c.spans (max now c.earliest) c.duration sorted c.ordered c.positive
      have lower : now ≤ o.2 := by
        unfold offer at found
        cases e : first fixed c.spans (max now c.earliest) c.duration with
        | none => simp [e] at found
        | some t =>
          rw [e] at valid
          have lt := valid.1.1
          simp [e] at found
          grind
      obtain ⟨pos, order, bound⟩ := ih (o.2 + o.1.duration) (cs.map (advance o))
      refine ⟨List.forall_mem_cons.mpr ⟨?_, pos⟩, List.pairwise_cons.mpr ⟨bound, order⟩,
        List.forall_mem_cons.mpr ⟨lower, ?_⟩⟩
      · have := o.1.positive
        dsimp
        omega
      · intro r hr
        have := bound r hr
        have := o.1.positive
        omega

theorem compressed (fixed : List Interval) (sorted : ByStart fixed) (horizon : Int)
    (fuel : Nat) (now : Int) (cs : List Candidate) (shortest d x : Int) (long : shortest ≤ d) :
    let runs := reserve fixed horizon fuel now cs
    Free (mergeUrgent shortest runs) d x ↔ Free runs d x := by
  have h := in_order fixed sorted horizon fuel now cs
  exact mergeUrgent_free _ _ _ _ h.1 h.2.1 long

end Planner.Forecast
