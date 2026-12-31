import Std

/-! Queue critical sections in indigo_timer.c. A task records a normalized
time in ticks, priority and the two fields used for removal. A scan cursor
records the prefix before and after the current winner, in list order.
These two lists encode the predecessor link for constant-time C removal. -/
namespace Queue
structure Task where
  time : Int
  priority : Int
  device : Nat
  callback : Nat

def ordered (q : List Task) := q.Pairwise fun x y => x.time ≤ y.time

def enqueue (t : Task) : List Task → List Task
  | [] => [t]
  | x :: xs => if t.time < x.time then t :: x :: xs else x :: enqueue t xs

theorem insertion (t : Task) (q : List Task) (h : ordered q) :
    ordered (enqueue t q) ∧ (enqueue t q).length = q.length + 1 ∧
    ∃ a b, q = a ++ b ∧ enqueue t q = a ++ t :: b ∧
      (∀ x ∈ a, x.time ≤ t.time) ∧ ∀ x ∈ b, t.time < x.time := by
  induction q with
  | nil => exact ⟨by simp [ordered, enqueue], rfl, [], [], rfl, rfl, by simp⟩
  | cons x q ih =>
    obtain ⟨head, tail⟩ := List.pairwise_cons.mp h
    rw [enqueue]
    split
    · refine ⟨List.pairwise_cons.mpr ⟨?_, h⟩, rfl, [], x :: q, rfl, rfl, by simp, ?_⟩
      all_goals simp; grind
    · obtain ⟨ord, len, a,b,eq,out,ha,hb⟩ := ih tail
      refine ⟨List.pairwise_cons.mpr ⟨?_, ord⟩, by simp [len], x::a,b, by simp [eq], by simp [out], ?_, hb⟩
      · rw [out]
        subst q
        simp at *
        grind
      · simp; grind

structure Cursor where
  before : List Task
  best : Task
  after : List Task

def advance (c : Cursor) (t : Task) : Cursor :=
  if c.best.priority < t.priority then ⟨c.before ++ c.best :: c.after, t, []⟩
  else {c with after := c.after ++ [t]}

def scan (now : Int) (c : Cursor) : List Task → Cursor
  | [] => c
  | x::xs => if x.time > now then {c with after := c.after ++ x :: xs}
      else scan now (advance c x) xs

def winner (now : Int) : List Task → Option Cursor
  | [] => none
  | x::xs => if x.time > now then none else some (scan now ⟨[],x,[]⟩ xs)

def correct (now : Int) (c : Cursor) :=
  c.best.time ≤ now ∧ (∀ x ∈ c.before, x.time ≤ now ∧ x.priority < c.best.priority) ∧
    ∀ x ∈ c.after, x.time ≤ now → x.priority ≤ c.best.priority

def whole (c : Cursor) := c.before ++ c.best :: c.after

theorem scanning (now : Int) (c : Cursor) (xs : List Task)
    (h : correct now c) (seen : ∀ t ∈ c.after, t.time ≤ now) (sorted : ordered xs) :
    correct now (scan now c xs) ∧ whole (scan now c xs) = whole c ++ xs := by
  induction xs generalizing c with
  | nil => simp [scan,h]
  | cons x xs ih =>
    obtain ⟨head,tail⟩ := List.pairwise_cons.mp sorted
    rw [scan]
    split
    · simp [whole, correct] at *
      grind
    · have step : correct now (advance c x) ∧ ∀ t ∈ (advance c x).after, t.time ≤ now := by
        unfold advance
        split <;> simp [correct] at * <;> grind
      obtain ⟨ok,eq⟩ := ih _ step.1 step.2 tail
      refine ⟨ok,?_⟩
      rw [eq]
      unfold advance
      split <;> simp [whole]

def peek (now : Int) (q : List Task) :=
  match winner now q with
  | none => q.head?.map Task.time
  | some c => some c.best.time

def dequeue (now : Int) (q : List Task) :=
  match winner now q with
  | none => (none, q)
  | some c => (some c.best, c.before ++ c.after)

theorem dequeue_peek (now : Int) (q : List Task) (h : ordered q) :
    match winner now q with
    | none => (∀ x ∈ q, now < x.time) ∧ peek now q = q.head?.map Task.time ∧ dequeue now q = (none,q)
    | some c => correct now c ∧ q = whole c ∧ peek now q = some c.best.time ∧
        dequeue now q = (some c.best, c.before ++ c.after) ∧
        ordered (c.before ++ c.after) ∧ q.length = (c.before ++ c.after).length + 1 := by
  unfold peek dequeue
  cases q with
  | nil => simp [winner]
  | cons x xs =>
    obtain ⟨head,tail⟩ := List.pairwise_cons.mp h
    by_cases future : x.time > now
    · simp [winner, future]; grind
    · simp only [winner, ite_eq_right future]
      let c := scan now ⟨[],x,[]⟩ xs
      obtain ⟨ok,eq⟩ := scanning now ⟨[],x,[]⟩ xs (by simp [correct]; omega) (by simp) tail
      change whole c = x :: xs at eq
      refine ⟨ok,eq.symm,trivial,trivial,?_,?_⟩
      · rw [←eq] at h
        exact h.sublist ((List.Sublist.refl c.before).append ((List.Sublist.refl c.after).cons c.best))
      · rw [←eq]
        simp [whole, c]
        omega

def matchesTask (d f : Option Nat) (x : Task) :=
  (d.isNone || d == some x.device) && (f.isNone || f == some x.callback)

def remove (p : Task → Bool) : List Task → List Task × Nat
  | [] => ([],0)
  | x::xs =>
    let (ys,n) := remove p xs
    if p x then (ys,n+1) else (x::ys,n)

theorem removal (p : Task → Bool) (q : List Task) (h : ordered q) :
    (remove p q).1 = q.filter (fun x => !p x) ∧
    (remove p q).1.length + (remove p q).2 = q.length ∧ ordered (remove p q).1 := by
  suffices eq : (remove p q).1 = q.filter (fun x => !p x) ∧
      (remove p q).1.length + (remove p q).2 = q.length from
    ⟨eq.1,eq.2,by rw [eq.1]; exact h.filter _⟩
  clear h
  induction q with
  | nil => simp [remove]
  | cons x xs ih =>
    cases hx : p x <;> simp [remove,hx] <;> grind
end Queue
