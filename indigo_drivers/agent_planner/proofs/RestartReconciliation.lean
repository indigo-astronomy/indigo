import ExecutionOutcome

/-! planner_dispatch_runs and reconcile (DESIGN §9.11).
One call after marker observation or timeout, with the nested task/record
loops flattened in store order. None means no UUID. Failure inputs are
those at each planner_exec_fail call, including earlier decisions. -/

namespace Planner.Restart

structure Marker where
  defined : Bool
  busy : Bool
  run : Option Nat
  thisOwner : Bool
  token : Option Nat
  resultEmpty : Bool

structure Row where
  id : Nat
  phase : Phase
  hook : Bool
  limit : Nat
  used : Nat
  host : Bool
  deriving Repr

def matchesRun (m : Marker) (id : Nat) : Bool :=
  m.run == some id || (m.thisOwner && m.token == some id && m.resultEmpty)

def monitor (m : Marker) (unresolved : Bool) (orphan : Option Nat) (id : Nat) : Bool :=
  !unresolved && orphan.isNone && m.defined && matchesRun m id && m.busy

def resolve (m : Marker) (unresolved : Bool) (active orphan : Option Nat) (r : Row) :
    Option Nat × Row :=
  if r.phase ≠ .running ∨ orphan = some r.id ∨ active = some r.id then (orphan, r)
  else if monitor m unresolved orphan r.id then (some r.id, r)
  else (orphan, { r with phase := if r.hook then .failed .none else Retry.failure r.limit r.used r.host })

def reconcile (m : Marker) (unresolved : Bool) (active orphan : Option Nat) :
    List Row → Option Nat × List Row
  | [] => (orphan, [])
  | r :: rs =>
    let step := resolve m unresolved active orphan r
    let tail := reconcile m unresolved active step.1 rs
    (tail.1, step.2 :: tail.2)

theorem adopted_iff (m : Marker) (unresolved : Bool) (active : Option Nat) (r : Row)
    (running : r.phase = .running) (idle : active ≠ some r.id) :
    (resolve m unresolved active none r).1 = some r.id ↔
      unresolved = false ∧ m.defined ∧ m.busy ∧
        (m.run = some r.id ∨ (m.thisOwner ∧ m.token = some r.id ∧ m.resultEmpty)) := by
  simp [resolve, running, idle, monitor, matchesRun]
  grind

/-- At most one orphan UUID can survive alongside the active execution.
The conclusion also covers duplicate matches by RUN and TOKEN. -/
theorem resolved (m : Marker) (unresolved : Bool) (active orphan : Option Nat) (rs : List Row) :
    let out := reconcile m unresolved active orphan rs
    (orphan ≠ none → out.1 = orphan) ∧ out.2.map Row.id = rs.map Row.id ∧
    ∀ r ∈ out.2, r.phase = .running → active = some r.id ∨ out.1 = some r.id := by
  induction rs generalizing orphan with
  | nil => simp [reconcile]
  | cons r rs ih =>
    let step := resolve m unresolved active orphan r
    have preserves : orphan ≠ none → step.1 = orphan := by
      intro h
      cases orphan <;> simp_all [step, resolve, monitor] <;> split <;> rfl
    have same : step.2.id = r.id := by
      unfold step resolve
      split <;> try split
      all_goals rfl
    have live : step.2.phase = .running → active = some step.2.id ∨ step.1 = some step.2.id := by
      unfold step resolve
      split <;> try split
      all_goals simp [Retry.failure] <;> grind
    obtain ⟨stable, ids, running⟩ := ih step.1
    rw [reconcile]
    dsimp only
    refine ⟨fun h => ?_, by rw [List.map_cons, List.map_cons]; exact congr (congrArg List.cons same) ids, List.forall_mem_cons.mpr ⟨?_, running⟩⟩
    · exact (stable (by rw [preserves h]; exact h)).trans (preserves h)
    · intro h
      rcases live h with a | b
      · exact Or.inl a
      · exact Or.inr ((stable (by rw [b]; simp)).trans b)

end Planner.Restart
