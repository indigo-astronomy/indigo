import Std

/-! planner_task_counts, DESIGN §§5.1–5.2. A disposition is meaningful only on a
failed record. A failed hook has disposition none. Natural subtraction clamps at zero. -/

namespace Planner

inductive Disposition where
  | none | final | retried | pending | expired | cancelled
  deriving DecidableEq, Repr

inductive Phase where
  | unplanned | planned | running | succeeded | failed (why : Disposition)
  deriving DecidableEq, Repr

structure Counts where
  succeeded : Nat := 0
  counting : Nat := 0
  planned : Nat := 0
  running : Nat := 0
  unplanned : Nat := 0
  retried : Nat := 0
  deriving Repr

namespace Counts

def add (c : Counts) : Phase → Counts
  | .unplanned => { c with unplanned := c.unplanned + 1 }
  | .planned => { c with planned := c.planned + 1 }
  | .running => { c with running := c.running + 1 }
  | .succeeded => { c with succeeded := c.succeeded + 1 }
  | .failed .retried => { c with retried := c.retried + 1 }
  | .failed _ => { c with counting := c.counting + 1 }

def tally (xs : List Phase) := xs.foldl add ({} : Counts)
def charged (c : Counts) := c.succeeded + c.counting + c.planned + c.running
def total (c : Counts) := c.charged + c.unplanned + c.retried

/-- Only ordinary and urgent tasks derive executions. -/
def outstanding (c : Counts) (n : Nat) := n - c.charged
def required (c : Counts) (n : Nat) := min c.unplanned (c.outstanding n)
def derived (c : Counts) (n : Nat) := c.outstanding n - c.required n

theorem partition (xs : List Phase) (c : Counts) :
    (xs.foldl add c).total = c.total + xs.length := by
  induction xs generalizing c with
  | nil => simp
  | cons p xs ih =>
    rw [List.foldl_cons, ih, List.length_cons]
    have h : (c.add p).total = c.total + 1 := by
      unfold total charged add
      split <;> dsimp <;> omega
    omega

theorem consistent (xs : List Phase) (n : Nat) :
    let c := tally xs
    c.total = xs.length ∧ c.charged + c.required n + c.derived n = max n c.charged ∧
    (c.derived n > 0 → c.required n = c.unplanned) ∧
    (c.unplanned > c.required n → c.derived n = 0) := by
  refine ⟨?_, ?_⟩
  · rw [tally, partition]
    simp [total, charged]
  · unfold derived required outstanding
    omega

theorem retries (xs : List Phase) (c : Counts) :
    (xs.foldl add c).retried = c.retried + xs.count (.failed .retried) := by
  induction xs generalizing c with
  | nil => simp
  | cons p xs ih =>
    rw [List.foldl_cons, ih, List.count_cons]
    cases p <;> try rename_i d; cases d
    all_goals simp [add] <;> omega

end Counts
end Planner
