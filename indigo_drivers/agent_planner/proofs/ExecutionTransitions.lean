import RetryBudget

/-! Partial execution lifecycle, DESIGN §5.3. These are events admitted by
the callers of assign, withdraw, planner_exec_run/return/outcome and the
task failure helpers. An inapplicable event leaves the state unchanged.
None is absence of a record. Retention pruning and task deletion are external. -/

namespace Planner.Lifecycle

inductive Event where
  | place | urgentStart | hookStart | dispatch | miss | withdraw (data : Bool)
  | success | fail (limit used : Nat) (host : Bool) | hookFailure | interrupt
  | abort | cancel | settle (limit used : Nat) (host : Bool)
  | expire | reopen (data : Bool)
  deriving Repr

def retained (data : Bool) : Option Phase := if data then some .unplanned else none

def step (old : Option Phase) (event : Event) : Option Phase :=
  match old, event with
  | none, .place | some .unplanned, .place => some .planned
  | none, .urgentStart | some .unplanned, .urgentStart | none, .hookStart
  | some .planned, .dispatch => some .running
  | some .planned, .withdraw data => retained data
  | some .planned, .miss | some .running, .interrupt => some .unplanned
  | some .running, .success => some .succeeded
  | some .running, .fail k n h | some (.failed .pending), .settle k n h =>
    some (Retry.failure k n h)
  | some .running, .hookFailure => some (.failed .none)
  | some .running, .abort => some (.failed .pending)
  | some .running, .cancel => some (.failed .cancelled)
  | none, .expire | some .unplanned, .expire => some (.failed .expired)
  | some (.failed .expired), .reopen data => retained data
  | p, _ => p

def terminal : Phase → Bool
  | .failed .pending | .failed .expired => false
  | .succeeded | .failed _ => true
  | _ => false

theorem absorbing (p : Phase) (done : terminal p) (events : List Event) :
    events.foldl step (some p) = some p := by
  induction events with
  | nil => rfl
  | cons e es ih =>
    have h : step (some p) e = some p := by
      unfold terminal at done
      split at done <;> try contradiction
      all_goals cases e <;> simp [step] <;> grind
    rw [List.foldl_cons, h, ih]

theorem started_before_success (old : Option Phase) (e : Event) (fresh : old ≠ some .succeeded) :
    step old e = some .succeeded ↔ old = some .running ∧ e = .success := by
  unfold step
  split <;> simp [retained, Retry.failure, fresh] <;> grind

theorem deletion (old : Option Phase) (e : Event) (existsRecord : old ≠ none) :
    step old e = none ↔
      (old = some .planned ∧ e = .withdraw false) ∨
      (old = some (.failed .expired) ∧ e = .reopen false) := by
  unfold step
  split <;> (try simp [retained]) <;> grind

end Planner.Lifecycle
