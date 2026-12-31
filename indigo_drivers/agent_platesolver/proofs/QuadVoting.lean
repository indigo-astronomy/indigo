import Std

/-!
# Hash matching, voting and conflict removal (doc/PLATESOLVER.md)

`indigo_solver_match_quads` in indigo_solver.c, after successful hash collection.
Distinct indices identify matches even when all four pointer pairs coincide.
The two nested any tests correspond to goto next. Counting increments to a
single slot is a projection of the two ++ operations. A later outer iteration
never modifies an earlier slot, so the winner scan can read final counts.
-/

namespace Platesolver.Voting

abbrev Stars := Nat × Nat
variable (pairs : Nat → List Stars)

def share (i j : Nat) := (pairs i).any fun p => (pairs j).any (· == p)

theorem shared (i j : Nat) :
    share pairs i j = true ↔ ∃ p ∈ pairs i, p ∈ pairs j := by
  simp [share]

theorem symmetric (i j : Nat) : share pairs i j = share pairs j i := by
  apply Bool.eq_iff_iff.mpr
  rw [shared, shared]
  grind

def increment (i j slot : Nat) :=
  if share pairs i j && (i == slot || j == slot) then 1 else 0

theorem once {i j : Nat} (h : ∃ p ∈ pairs i, p ∈ pairs j) :
    increment pairs i j i = 1 ∧ increment pairs i j j = 1 := by
  simp [increment, (shared pairs i j).mpr h]

def votes (slot : Nat) : List Nat → Nat
  | [] => 0
  | i :: rest => (rest.map fun j => increment pairs i j slot).sum + votes slot rest

private theorem row (i slot : Nat) (xs : List Nat) (h : xs.Nodup) :
    (xs.map fun j => increment pairs i j slot).sum =
      if i = slot then xs.countP (share pairs slot)
      else if slot ∈ xs ∧ share pairs slot i then 1 else 0 := by
  induction xs with
  | nil => simp
  | cons j xs ih =>
    rw [List.nodup_cons] at h
    rw [List.map_cons, List.sum_cons, ih h.2, List.countP_cons]
    simp only [List.mem_cons, increment, Bool.and_eq_true, Bool.or_eq_true, beq_iff_eq]
    have := symmetric pairs i slot
    grind

theorem exact_votes (slot : Nat) (xs : List Nat) (h : xs.Nodup) :
    votes pairs slot xs =
      if slot ∈ xs then xs.countP (fun j => j != slot && share pairs slot j) else 0 := by
  induction xs with
  | nil => simp [votes]
  | cons i xs ih =>
    rw [List.nodup_cons] at h
    rw [votes, row pairs i slot xs h.2, ih h.2, List.countP_cons]
    by_cases same : i = slot
    · subst i
      have hh : xs.countP (fun j => j != slot && share pairs slot j) =
          xs.countP (share pairs slot) := by
        apply List.countP_congr
        intro j hj
        have : j ≠ slot := by grind
        simp [this]
      simp [h.1, hh]
    · simp [same, Ne.symm same]
      grind

structure Score where
  count : Nat
  scale : Rat
  deriving DecidableEq

def best (start : Score) (xs : List Score) :=
  xs.foldl (fun w a => if w.count < a.count then a else w) start

theorem unchanged (w : Score) (xs : List Score) (h : ∀ a ∈ xs, a.count ≤ w.count) :
    best w xs = w := by
  induction xs with
  | nil => rfl
  | cons a xs ih =>
    simp only [List.forall_mem_cons] at h
    simpa [best, show ¬ w.count < a.count by grind] using ih h.2

theorem first_max (w : Score) (before after : List Score) (a : Score)
    (positive : w.count < a.count) (prior : ∀ b ∈ before, b.count < a.count)
    (later : ∀ b ∈ after, b.count ≤ a.count) :
    best w (before ++ a :: after) = a := by
  induction before generalizing w with
  | nil => simpa [best, positive] using unchanged a after later
  | cons b before ih =>
    simp only [List.forall_mem_cons] at prior
    exact ih (if w.count < b.count then b else w) (by split <;> grind) prior.2

theorem no_votes (xs : List Score) (h : ∀ a ∈ xs, a.count = 0) :
    (best ⟨0, 0⟩ xs).scale = 0 := by
  rw [unchanged _ _ (by simp; grind)]

-- fabs(1 - scale / best) < 0.01, exact rational threshold.
def retain (winner scale : Rat) : Prop :=
  winner ≠ 0 ∧ -1/100 < 1 - scale / winner ∧ 1 - scale / winner < 1/100

theorem strict_band {w x : Rat} (h : 0 < w) :
    retain w x ↔ 99/100 * w < x ∧ x < 101/100 * w := by
  rw [← Rat.lt_div_iff h, ← Rat.div_lt_iff h]
  unfold retain
  grind

end Platesolver.Voting
