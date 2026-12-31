import Std

/-! update_guiding_statistics, update_dither and do_dither in both guide loops.
INDIGO_GUIDER_DITHERING.md. Values used for threshold comparisons are the
already rounded square roots. The proof of the denominator is before sqrt. -/
namespace Guider.DitherSettling

abbrev Pair := Rat × Rat
def insert (same measured : Bool) (p : Pair) (xs : List Pair) :=
  if same && measured then (p::xs).take 50 else xs

theorem stale (p : Pair) (xs : List Pair) (m : Bool) : insert false m p xs = xs := by
  simp [insert]

theorem window (p : Pair) (xs : List Pair) (n : Nat) (h : n ≤ 50) :
    (insert true true p xs).take n = (p::xs).take n ∧
    ((insert true true p xs).take n).length = min n (xs.length+1) := by
  have eq : insert true true p xs = (p::xs).take 50 := rfl
  rw [eq, List.take_take, show min n 50 = n by omega, List.length_take, List.length_cons]
  exact ⟨rfl,rfl⟩

def mse (axis : Pair → Rat) (xs : List Pair) :=
  (xs.map fun p => axis p * axis p).sum / xs.length

theorem constant (axis : Pair → Rat) (p : Pair) (n : Nat) (h : 0 < n) :
    mse axis (List.replicate n p) = axis p * axis p := by
  have total : ((List.replicate n p).map fun a => axis a * axis a).sum =
      (axis p * axis p) * (n : Rat) := by
    clear h
    induction n with
    | zero => simp
    | succ k ih =>
      rw [List.replicate_succ, List.map_cons, List.sum_cons, ih]
      grind
  unfold mse
  have := Rat.natCast_pos.mpr h
  rw [total, List.length_replicate, Rat.mul_div_cancel (by grind)]

def finish (n count : Nat) (both : Bool) (r d tr td : Rat) : Prop :=
  count = n ∧ (¬ (0 < tr ∧ (!both ∨ 0 < td)) ∨ (r < tr ∧ (!both ∨ d < td)))

theorem minimum (n k : Nat) (b : Bool) (r d u v : Rat) (h : k < n) :
    ¬finish n k b r d u v := by simp [finish, show k ≠ n by omega]

theorem reset (n : Nat) (h : 1 < n) (p : Pair) (u v : Rat) :
    ¬finish n (insert true true p []).length true 0 0 u v := by
  apply minimum
  simpa [insert]

theorem axes (n : Nat) (r d u v : Rat) (a : 0 < u) (b : 0 < v) :
    (finish n n true r d u v ↔ r < u ∧ d < v) ∧
    (finish n n false r d u v ↔ r < u) := by simp [finish,a,b]

inductive Status | busy | ok | alert
def poll (aborted guiding settled timeout : Bool) :=
  if aborted || !guiding then Status.alert else if settled then .ok
  else if timeout then .alert else .busy

theorem transitions (s t : Bool) :
    poll true true s t = .alert ∧ poll false false s t = .alert ∧
    poll false true true t = .ok ∧ poll false true false true = .alert ∧
    poll false true false false = .busy := by simp [poll]

-- Input listed most recent first. For the entire post-reset history,
-- stale or reference-only frames are omitted by the insert guard.
def collect : List Pair → List Pair
  | [] => []
  | p::xs => insert true true p (collect xs)

theorem paired (xs : List Pair) : collect xs = xs.take 50 := by
  induction xs with
  | nil => rfl
  | cons p xs ih =>
    rw [collect, ih]
    change p :: ((xs.take 50).take 49) = p :: xs.take 49
    rw [List.take_take]
    rfl

theorem denominator (xs : List Pair) (n : Nat) (h : n ≤ 50) :
    ((collect xs).take n).length = min n xs.length := by
  rw [paired, List.take_take, show min n 50 = n by omega, List.length_take]

theorem countOnly (n : Nat) (r d u v : Rat) (b : Bool) (h : u ≤ 0 ∨ (b ∧ v ≤ 0)) :
    finish n n b r d u v := by unfold finish; grind

def marker (done : Bool) (ra dec : Rat) := if done then 0 else max (1/1000) (max ra dec)

theorem active (done : Bool) (r d : Rat) : marker done r d = 0 ↔ done := by
  unfold marker; grind

theorem zero_early (n k : Nat) (h : k < n) (u v : Rat) (both : Bool) :
    ¬finish n k both 0 0 u v ∧ marker false 0 0 = 1/1000 := by
  exact ⟨minimum n k both 0 0 u v h,by unfold marker; grind⟩

def bound (rms minimumError : Rat) := 3*rms/2 + minimumError/2

theorem limits (r d m : Rat) (ra : 0 ≤ r) (dec : 0 ≤ d) (error : 0 ≤ m) :
    (0 < bound r m ↔ 0 < r ∨ 0 < m) ∧ (0 < bound d m ↔ 0 < d ∨ 0 < m) := by
  unfold bound
  grind

theorem reference (same : Bool) (p : Pair) (xs : List Pair) :
    insert same false p xs = xs := by simp [insert]

-- A replacement offset starts an empty history. The size of an earlier
-- window cannot contribute to this one, even when the limit is changed.
theorem complete (xs : List Pair) (n : Nat) (size : n ≤ 50) (both : Bool)
    (r d tr td : Rat) :
    finish n ((collect xs).take n).length both r d tr td ↔
      n ≤ xs.length ∧ (¬ (0 < tr ∧ (!both ∨ 0 < td)) ∨ (r < tr ∧ (!both ∨ d < td))) := by
  rw [denominator xs n size]
  unfold finish
  rw [show (min n xs.length = n) = (n ≤ xs.length) by apply propext; omega]

-- The generation is captured before publishing the offset. Session start
-- and subsequent offset changes advance it. Assume no counter wrap.
def pollWindow (own current : Nat) (aborted guiding settled timeout : Bool) :
    Status × Bool :=
  if own ≠ current then (.alert, false)
  else (poll aborted guiding settled timeout, aborted || !guiding || (!settled && timeout))

-- The second field is permission to clear the active marker.
theorem superseded (g k : Nat) (a b s t : Bool) :
    pollWindow g (g+k+1) a b s t = (.alert,false) := by
  simp [pollWindow,show g ≠ g+k+1 by omega]

theorem timeoutOwned (g : Nat) :
    pollWindow g g false true false true = (.alert,true) := by simp [pollWindow,poll]

-- stream_correction and stream_set_gate. On a new generation no queued
-- frame qualifies until the first arrival following the exposure gate.
def gate (old now : Nat) (first : Option Nat) : Option Nat :=
  if old ≠ now then none else first

def eligible (first : Option Nat) (seq skip : Nat) :=
  match first with
  | none => false
  | some start => decide (start + skip ≤ seq)

theorem round_trip (old seq skip : Nat) (seen : Option Nat) :
    eligible (gate old (old+2) seen) seq skip = false := by simp [gate,eligible]

theorem fresh (queued start seq skip : Nat) (newer : queued < start)
    (accepted : eligible (some start) seq skip) :
    queued < seq ∧ start+skip ≤ seq := by
  simp [eligible] at accepted
  omega

end Guider.DitherSettling
