import Std

/-! indigo_timer.c, projection onto a single allocation. Steps are serialized
by timer_scheduler.mutex. Running includes the interval before user code
starts. A self action requires the worker identity of current_timer.
worker_started is not cleared on normal completion, so 'running' denotes
actual callback ownership, not that flag on a completed object. -/
namespace Timer
inductive Phase where | pending | running | completed | canceled | freed deriving DecidableEq
open Phase
structure State where
  phase : Phase
  queued : Bool
  registered : Bool
  ref : Bool
  linked : Bool
  cancel : Bool
  again : Bool
  waiters : Nat

def initial (ref linked : Bool) : State :=
  ⟨pending,true,true,ref,linked,false,false,0⟩

def safe (s : State) :=
  (s.queued = true ↔ s.phase = pending) ∧
  (s.registered = true ↔ s.phase ≠ freed) ∧
  (s.phase = pending → s.cancel = false ∧ s.again = false ∧ s.waiters = 0) ∧
  (s.ref = true ∨ s.linked = true → s.phase = pending ∨ s.phase = running) ∧
  (0 < s.waiters → s.cancel = true ∧ (s.phase = running ∨ s.phase = completed)) ∧
  (s.phase = completed ∨ s.phase = canceled → 0 < s.waiters)

def release (s : State) :=
  if (s.phase = completed ∨ s.phase = canceled) ∧ s.waiters = 0 ∧ s.registered then
    {s with phase := freed, registered := false}
  else s

def finish (s : State) (p : Phase) :=
  release {s with phase := p, queued := false, ref := false, linked := false}

def returned (s : State) :=
  if s.again && !s.cancel then {s with phase := pending, queued := true, again := false}
  else finish s completed

/-- External sync cancel and cancel-all register one waiter per caller.
A spurious wakeup, rejected request or pending reschedule stutters. -/
inductive Step : State → State → Prop where
  | idle (s) : Step s s
  | start {s} : s.phase = pending → Step s {s with phase := running, queued := false}
  | failed {s} : s.phase = pending → Step s (finish s completed)
  | unschedule {s} : s.phase = pending → s.ref ∨ s.linked → Step s (finish s canceled)
  | rescheduleSelf {s} : s.phase = running → s.ref → Step s {s with again := true}
  | asyncCancel {s} : s.phase = running → s.ref → Step s {s with cancel := true}
  | syncSelf {s} : s.phase = running → s.ref ∨ s.linked →
      Step s {s with cancel := true, again := false, ref := false, linked := false}
  | syncOther {s} : s.phase = running → s.ref ∨ s.linked →
      Step s {s with cancel := true, again := false, waiters := s.waiters+1}
  | defer {s} : s.cancel → 0 < s.waiters → s.phase = running →
      Step s {s with waiters := s.waiters-1}
  | callback {s} : s.phase = running → Step s (returned s)
  | wake {s} : s.phase = completed → 0 < s.waiters →
      Step s (release {s with waiters := s.waiters-1})

theorem preserved {s t : State} (h : safe s) (st : Step s t) : safe t := by
  cases st <;> simp [safe,returned,finish,release] at * <;> grind

inductive Trace : State → State → Prop where
  | refl (s) : Trace s s
  | next {s t u} : Trace s t → Step t u → Trace s u

theorem invariant {s t} (h : safe s) (steps : Trace s t) : safe t := by
  induction steps with
  | refl => exact h
  | next _ step ih => exact preserved ih step

theorem lifecycle (ref linked : Bool) (t : State) (steps : Trace (initial ref linked) t) :
    safe t := invariant (by simp [safe,initial]) steps

theorem requeue {s : State} :
    (returned s).phase = pending ↔ s.again ∧ ¬s.cancel := by
  simp [returned,finish,release]
  grind

theorem cancellation_sticks {s t} (h : safe s) (c : s.cancel) (steps : Trace s t) :
    t.cancel = true ∧ t.queued = false := by
  have persist {u v : State} (hu : u.cancel = true) (step : Step u v) : v.cancel = true := by
    cases step <;> grind [returned,finish,release]
  have flag : t.cancel = true := by
    induction steps with
    | refl => exact c
    | next _ step ih => exact persist ih step
  have := invariant h steps
  unfold safe at this
  grind

/-- The transition that frees is either pending cancellation, failed
thread creation, worker completion without a waiter, or last release. -/
theorem reclamation {s t} (h : safe s) (step : Step s t) (alive : s.registered)
    (dead : t.phase = freed) :
    t.waiters = 0 ∧ t.ref = false ∧ t.linked = false ∧ t.queued = false ∧
    (s.phase = pending ∧ s.waiters = 0 ∨
     s.phase = running ∧ s.waiters = 0 ∧ (s.cancel ∨ ¬s.again) ∨
     s.phase = completed ∧ s.waiters = 1) := by
  cases step <;> simp [safe,returned,finish,release] at * <;> grind

theorem freed_final {s t} (h : s.phase = freed) (step : Step s t) : s = t := by
  cases step <;> grind

theorem sync_self {s : State} (h : s.phase = running) (attached : s.ref ∨ s.linked) :
    ∃ t, Step s t ∧ t.phase = running ∧ t.ref = false ∧ t.linked = false ∧
      t.waiters = s.waiters ∧ (returned t).phase ≠ pending :=
  ⟨_, .syncSelf h attached, h, rfl, rfl, rfl, by simp [returned,finish,release]; split <;> simp⟩

/-- Refusing a cyclic wait drops only this caller's pin. The target
remains live until completion even if no other waiter remains. -/
theorem deferred {s : State} (h : safe s) (c : s.cancel) (pin : 0 < s.waiters)
    (running : s.phase = .running) :
    ∃ t, Step s t ∧ t.waiters + 1 = s.waiters ∧ t.registered ∧ t.cancel ∧
      (returned t).phase ≠ pending := by
  refine ⟨_, .defer c pin running, by simp; omega, ?_, c, ?_⟩
  · simp [safe, running] at h
    grind
  · simp [returned, finish, release, c]
    grind

/-- A node denotes the callback's mutex when present, otherwise the
callback itself. A path may be empty, to detect direct self-dependency. -/
abbrev Edge := Nat → Nat → Prop
inductive Reaches (e : Edge) : Nat → Nat → Prop where
  | here (a) : Reaches e a a
  | step {a b c} : Reaches e a b → e b c → Reaches e a c

def acyclic (e : Edge) := ∀ a b, e a b → ¬ Reaches e b a
def add (e : Edge) (u v : Nat) : Edge := fun a b => e a b ∨ (a = u ∧ b = v)

theorem join {e : Edge} {a b c : Nat} (p : Reaches e a b) (q : Reaches e b c) :
    Reaches e a c := by
  induction q with
  | here => exact p
  | step _ edge ih => exact .step ih edge

theorem path_split {e : Edge} {u v a b : Nat} (path : Reaches (add e u v) a b) :
    Reaches e a b ∨ (Reaches e a u ∧ Reaches e v b) := by
  induction path with
  | here => exact .inl (.here _)
  | step _ edge ih =>
    rcases edge with old | ⟨rfl, rfl⟩
    · rcases ih with prev | ⟨first,last⟩
      · exact .inl (.step prev old)
      · exact .inr ⟨first, .step last old⟩
    · exact .inr ⟨ih.elim id And.left, .here _⟩

/-- Adding caller → target only after a negative reachability test
preserves the absence of wait cycles. Removing edges cannot create paths. -/
theorem wait_acyclic {e : Edge} {u v : Nat} (ok : acyclic e) (guard : ¬ Reaches e v u) :
    acyclic (add e u v) := by
  intro a b edge path
  rcases edge with old | ⟨rfl, rfl⟩
  · rcases path_split path with prior | ⟨first,last⟩
    · exact ok a b old prior
    · exact guard (join (.step last old) first)
  · exact guard ((path_split path).elim id And.left)

end Timer
