import Std

/-!
# Hash matching, voting and conflict removal (doc/PLATESOLVER.md)

`indigo_solver_match_stars` in indigo_solver.c. Flatten the four pointer pairs
of each retained match in order. A table is a list of distinct keys and a
zero-default vote map. Keep keys and accepted pairs newest first internally.
On a detected abort the caller sees zero, independently of this normal path.
-/

namespace Platesolver.Stars

abbrev Pair := Nat × Nat

structure Table where
  keys : List Pair
  votes : Pair → Nat

def valid (t : Table) (seen : List Pair) (cap : Nat) : Prop :=
  t.keys.Nodup ∧ t.keys.length ≤ cap ∧ (∀ p, p ∈ t.keys ↔ p ∈ seen) ∧
  ∀ p, t.votes p = seen.count p

def bump (t : Table) (p : Pair) : Table :=
  ⟨if p ∈ t.keys then t.keys else p :: t.keys, fun q => t.votes q + if p = q then 1 else 0⟩

def scan (cap : Nat) (t : Table) : List Pair → Table × List Pair
  | [] => (t, [])
  | p :: ps =>
    if p ∉ t.keys ∧ t.keys.length = cap then (t, p :: ps)
    else scan cap (bump t p) ps

theorem vote_prefix (cap : Nat) (xs seen : List Pair) (t : Table) (h : valid t seen cap) :
    let u := (scan cap t xs).1
    let rest := (scan cap t xs).2
    ∃ used, xs = used ++ rest ∧ valid u (seen ++ used) cap ∧
      (∀ p ps, rest = p :: ps → p ∉ u.keys ∧ u.keys.length = cap) := by
  induction xs generalizing seen t with
  | nil => exact ⟨[], rfl, by simpa, by simp [scan]⟩
  | cons p xs ih =>
    rw [scan]
    split
    · exact ⟨[], rfl, by simpa, by grind⟩
    · have step : valid (bump t p) (seen ++ [p]) cap := by
        rcases h with ⟨distinct, size, keys, votes⟩
        unfold valid bump
        simp only [List.mem_append, List.mem_singleton, List.count_append, List.count_cons,
          List.count_nil, beq_iff_eq, votes, Nat.zero_add]
        split <;> grind [List.nodup_cons]
      obtain ⟨used, e, v, stop⟩ := ih (seen ++ [p]) (bump t p) step
      exact ⟨p :: used, by exact congrArg (List.cons p) e, by simpa using v, stop⟩

theorem initial (cap : Nat) : valid ⟨[], fun _ => 0⟩ [] cap := by simp [valid]

def compatible (a b : Pair) : Prop := a.1 ≠ b.1 ∧ a.2 ≠ b.2

instance (a b : Pair) : Decidable (compatible a b) := by unfold compatible; infer_instance

def greedy (kept : List Pair) : List Pair → List Pair
  | [] => kept
  | a :: xs =>
    if ∀ b ∈ kept, compatible a b then greedy (a :: kept) xs else greedy kept xs

theorem invariant (xs kept : List Pair) (h : kept.Pairwise compatible) :
    let out := greedy kept xs
    out.Pairwise compatible ∧ (∀ p ∈ kept, p ∈ out) ∧
      (∀ p ∈ out, p ∈ kept ∨ p ∈ xs) ∧
      (∀ p ∈ xs, ∃ q ∈ out, ¬ compatible p q) := by
  induction xs generalizing kept with
  | nil => simp [greedy, h]
  | cons a xs ih =>
    rw [greedy]
    split
    next free =>
      have step := ih (a :: kept) (List.pairwise_cons.mpr ⟨free, h⟩)
      have self : ¬ compatible a a := by simp [compatible]
      grind
    next conflict =>
      have step := ih kept h
      grind

-- Any qsort permutation works for maximality, including every tie ordering.
theorem maximal {ordered : List Pair} (t : Table) (perm : ordered.Perm t.keys)
    (_order : ordered.Pairwise fun p q => t.votes q ≤ t.votes p) :
    let out := greedy [] ordered
    out.Pairwise compatible ∧ (∀ p ∈ out, p ∈ t.keys) ∧
      (∀ p ∈ t.keys, ∃ q ∈ out, p.1 = q.1 ∨ p.2 = q.2) := by
  have inv := invariant ordered [] (by simp)
  have mem : ∀ p, p ∈ ordered ↔ p ∈ t.keys := fun _ => perm.mem_iff
  unfold compatible at *
  grind

end Platesolver.Stars
