import EarliestStart

/-! planner_sky_track_spans and planner_sky_check_run (DESIGN §§7.3–7.4).
Potential crossings trigger one-second samples. Each unequal pair of
checks records a transition at the second sample, including the horizon. -/

namespace Planner.Sky

/-- Compress consecutive equal checks. The last partial interval follows
the same rule as the full cells through the inclusive horizon. -/
def changes (ok : Int → Bool) (horizon prev : Int) : List Int → List Int
  | [] => if prev < horizon ∧ ok prev ≠ ok horizon then [horizon] else []
  | t :: ts =>
    let tail := changes ok horizon t ts
    if ok prev = ok t then tail else t :: tail

def emit (a b : Int) (good : Bool) : List Int → List Interval
  | [] => if good then [⟨a, b⟩] else []
  | t :: ts =>
    let tail := emit t b (!good) ts
    if good then ⟨a, t - 1⟩ :: tail else tail

def spans (ok : Int → Bool) (start horizon : Int) (remainingGrid : List Int) :=
  if horizon < start then [] else emit start horizon (ok start) (changes ok horizon start remainingGrid)

def check (initial : Bool) (x : Int) : List Int → Bool
  | [] => initial
  | t :: ts => if x < t then initial else check (!initial) x ts

def ordered (a b : Int) : List Int → Prop
  | [] => a ≤ b
  | t :: ts => a < t ∧ ordered t b ts

theorem changes_ordered (ok : Int → Bool) (prev horizon : Int) (grid : List Int)
    (sorted : ordered prev horizon grid) : ordered prev horizon (changes ok horizon prev grid) := by
  have weaken (a b : Int) (ts : List Int) (ab : a ≤ b) (h : ordered b horizon ts) :
      ordered a horizon ts := by
    cases ts with
    | nil => rw [ordered] at *; omega
    | cons t ts => exact ⟨Int.lt_of_le_of_lt ab h.1, h.2⟩
  induction grid generalizing prev with
  | nil =>
    rw [changes]
    split
    · rename_i h
      exact ⟨h.1, Int.le_refl _⟩
    · exact sorted
  | cons t ts ih =>
    rw [ordered] at sorted
    have tail := ih t sorted.2
    rw [changes]
    dsimp only
    split
    · exact weaken prev t _ (by omega) tail
    · exact ⟨sorted.1, tail⟩

private theorem limits (b : Int) : ∀ l times, ordered l b times → l ≤ b ∧ ∀ z ∈ times, l < z := by
  intro l times
  induction times generalizing l with
  | nil => simp [ordered]
  | cons t ts ih =>
    rw [ordered]
    rintro ⟨h, u⟩
    obtain ⟨r, s⟩ := ih t u
    rw [List.forall_mem_cons]
    exact ⟨by omega, h, fun z hz => by have := s z hz; omega⟩

theorem coverage (a b x y : Int) (good : Bool) (ts : List Int) (order : ordered a b ts)
    (run : x ≤ y) :
    (∃ i ∈ emit a b good ts, i.start ≤ x ∧ y ≤ i.stop) ↔
      a ≤ x ∧ y ≤ b ∧ check good x ts ∧ ∀ t ∈ ts, t ≤ x ∨ y < t := by
  induction ts generalizing a good with
  | nil => cases good <;> simp [emit, check]
  | cons t ts ih =>
    obtain ⟨lt, rest⟩ := (show a < t ∧ ordered t b ts from order)
    obtain ⟨tb, after⟩ := limits b t ts rest
    have h := ih t (!good) rest
    by_cases small : x < t
    · have h' : y < t → ∀ z ∈ ts, z ≤ x ∨ y < z := fun _ z hz => by have := after z hz; omega
      cases good <;> simp [emit, check, small] at h ⊢ <;> grind
    · cases good <;> simp [emit, check, small] at h ⊢ <;> grind

/-- The seconds skipped before the next sample agree with the left endpoint.
Adjacent samples satisfy this for any predicate. -/
def cell (ok : Int → Bool) (a b : Int) : Prop :=
  ∀ x, a ≤ x → x < b → ok x = ok a

def regular (ok : Int → Bool) (a b : Int) : List Int → Prop
  | [] => cell ok a b
  | t :: ts => cell ok a t ∧ regular ok t b ts

private theorem before (a b x : Int) (g : Bool) (ts : List Int) (h : ordered a b ts)
    (early : x ≤ a) : check g x ts = g := by
  cases ts with
  | nil => rfl
  | cons t ts =>
    rw [ordered] at h
    rw [check, ite_eq_left (by omega)]

private theorem points (ok : Int → Bool) (a b x : Int) (grid : List Int)
    (order : ordered a b grid) (cells : regular ok a b grid) (lower : a ≤ x) (upper : x ≤ b) :
    check (ok a) x (changes ok b a grid) = ok x := by
  induction grid generalizing a with
  | nil =>
    by_cases small : x < b
    · have eq := cells x lower small
      simp only [changes]
      split <;> simp [check, small, eq]
    · have : x = b := by omega
      subst x
      by_cases same : ok a = ok b
      · simp [changes, same, check]
      · have lt : a < b := by grind
        simp [changes, lt, same, check]
        cases ha : ok a <;> cases hb : ok b <;> simp [ha, hb] at same ⊢
  | cons t ts ih =>
    rw [ordered] at order
    rw [regular] at cells
    have sorted := changes_ordered ok t b ts order.2
    by_cases small : x < t
    · have eq := cells.1 x lower small
      simp only [changes]
      split
      · rw [before t b _ _ _ sorted (by omega), eq]
      · simp [check, small, eq]
    · have tail := ih t order.2 cells.2 (by omega)
      by_cases same : ok a = ok t
      · simp [changes, same, tail]
      · have flip : (!ok a) = ok t := by
          cases ha : ok a <;> cases ht : ok t <;> simp [ha, ht] at same ⊢
        simp [changes, same, check, small, flip, tail]

private theorem constant_run (a b x y : Int) (ts : List Int) (g : Bool) (order : ordered a b ts)
    (run : x ≤ y) :
    (check g x ts ∧ ∀ t ∈ ts, t ≤ x ∨ y < t) ↔
      ∀ z, x ≤ z → z ≤ y → check g z ts = true := by
  induction ts generalizing a g with
  | nil =>
    simp [check]
    exact ⟨fun h _ _ _ => h, fun h => h x (by omega) run⟩
  | cons t ts ih =>
    rw [ordered] at order
    rw [List.forall_mem_cons]
    by_cases past : t ≤ x
    · rw [check, ite_eq_right (by omega)]
      have tail := ih t (!g) order.2
      have eq (z : Int) (h : x ≤ z) : check g z (t :: ts) = check (!g) z ts := by
        rw [check, ite_eq_right (by omega)]
      grind
    · constructor
      · rintro ⟨h, u, _⟩ z l r
        rw [check, ite_eq_left (by omega)] at h ⊢
        exact h
      · intro all
        have h := all x (by omega) run
        have initial := h
        rw [check, ite_eq_left (by omega)] at initial
        have bound : y < t := by
          apply Int.lt_of_not_ge
          intro le
          have bad := all t (by omega) le
          rw [check, ite_eq_right (by omega), before t b _ _ _ order.2 (by omega)] at bad
          simp [initial] at bad
        refine ⟨h, Or.inr bound, ?_⟩
        intro u hu
        have later := (limits b t ts order.2).2 u hu
        omega

/-- Exact discrete coverage including the final partial cell.
No inference about real-valued instants or astronomical accuracy is needed. -/
theorem spans_iff (ok : Int → Bool) (a b x y : Int) (grid : List Int)
    (order : ordered a b grid) (cells : regular ok a b grid)
    (lower : a ≤ x) (run : x ≤ y) (upper : y ≤ b) :
    (∃ i ∈ spans ok a b grid, i.start ≤ x ∧ y ≤ i.stop) ↔
      ∀ z, x ≤ z → z ≤ y → ok z = true := by
  have sorted := changes_ordered ok a b grid order
  rw [spans, ite_eq_right (by omega), coverage _ _ _ _ _ _ sorted run]
  simp only [lower, upper, true_and, constant_run a b x y _ _ sorted run]
  constructor
  · intro h z l u
    rw [← points ok a b z grid order cells (by omega) (by omega)]
    exact h z l u
  · intro h z l u
    rw [points ok a b z grid order cells (by omega) (by omega)]
    exact h z l u

/-- The window tests in refine_cell. Absolute limits are inclusive, so
the first failing second after a closing is hi + 1. Nightly limits are
seconds since midnight and the scan wraps at a day. -/
def windowRisk (lo hi base : Int) : Bool :=
  decide ((base < lo ∧ lo ≤ base + 60) ∨ (base ≤ hi ∧ hi < base + 60))

def nightlyRisk (lo hi base : Int) : Bool :=
  decide ((lo - base) % 86400 ≤ 60 ∨ (hi - base) % 86400 ≤ 60)

theorem window_constant (lo hi base t : Int) (x : base ≤ t) (y : t ≤ base + 60)
    (skip : windowRisk lo hi base = false) :
    (lo ≤ t ∧ t ≤ hi) ↔ (lo ≤ base ∧ base ≤ hi) := by
  simp [windowRisk] at skip
  omega

/-- Inclusive ordinary and wrapped ranges, used for both nightly time and hour angle. -/
def inside (lo hi x : Int) : Prop :=
  if lo ≤ hi then lo ≤ x ∧ x ≤ hi else lo ≤ x ∨ x ≤ hi

theorem nightly_constant (lo hi base t : Int) (l : 0 ≤ lo ∧ lo < 86400)
    (h : 0 ≤ hi ∧ hi < 86400) (x : base ≤ t) (y : t ≤ base + 60)
    (skip : nightlyRisk lo hi base = false) :
    inside lo hi (t % 86400) ↔ inside lo hi (base % 86400) := by
  simp [nightlyRisk] at skip
  unfold inside
  split <;> omega

/-- Circular distance in micro-hours for two inputs within ±12 hours.
The C implementation uses fabs(remainder(x - y, 24.0)) in hours. -/
def distance (x y : Int) := min ((x - y).natAbs : Int) (24000000 - (x - y).natAbs)

def angleRisk (lo hi reach angle : Int) : Bool :=
  decide (distance angle lo ≤ reach ∨ distance angle hi ≤ reach)

theorem angle_constant (lo hi reach angle current : Int)
    (l : -12000000 ≤ lo ∧ lo ≤ 12000000) (h : -12000000 ≤ hi ∧ hi ≤ 12000000)
    (a : -12000000 < angle ∧ angle ≤ 12000000)
    (c : -12000000 < current ∧ current ≤ 12000000)
    (bound : distance angle current ≤ reach) (skip : angleRisk lo hi reach angle = false) :
    inside lo hi current ↔ inside lo hi angle := by
  unfold angleRisk at skip
  have avoid := of_decide_eq_false skip
  unfold distance at bound avoid
  unfold inside
  split <;> omega

/-- The additional samples of a refined cell including its right end. -/
private def seconds (a : Int) (tail : List Int) : Nat → List Int
  | 0 => tail
  | n + 1 => (a + 1) :: seconds (a + 1) tail n

private def sampleCell (fine : Int → Bool) (a b : Int) (tail : List Int) : List Int :=
  if fine a then seconds a tail (b - a).toNat else if a < b then b :: tail else tail

/-- next_sample walks this sequence, clipping the last cell at the horizon. -/
def refineGrid (fine : Int → Bool) (a b : Int) : List Int → List Int
  | [] => sampleCell fine a b []
  | t :: ts => sampleCell fine a t (refineGrid fine t b ts)

/-- A scalar comparison, expressed as a signed margin, with conservative
bounds for the whole cell. Units are arbitrary fixed-point integers.
For separation, both the measured distance and the limit can move. -/
structure Guard where
  margin : Int → Int
  low : Int
  high : Int
  strict : Bool

def Guard.pass (g : Guard) (t : Int) : Bool :=
  if g.strict then decide (0 < g.margin t) else decide (0 ≤ g.margin t)

def Guard.risk (g : Guard) : Bool := decide (g.low ≤ 0 ∧ 0 ≤ g.high)

/-- Even interacting comparisons, including a Moon-up switch, are constant
if their individual ranges avoid zero. The ephemeris bounds are inputs. -/
theorem bounded_cell (gs : List Guard) (combine : List Bool → Bool) (a b : Int)
    (bounds : ∀ g ∈ gs, ∀ t, a ≤ t → t < b → g.low ≤ g.margin t ∧ g.margin t ≤ g.high)
    (skip : gs.any Guard.risk = false) :
    cell (fun t => combine (gs.map (fun g => g.pass t))) a b := by
  intro t lo hi
  apply congrArg combine
  apply List.map_congr_left
  intro g mem
  have left := bounds g mem a (by omega) (by omega)
  have now := bounds g mem t lo hi
  have safe := (List.any_eq_false.mp skip) g mem
  simp [Guard.risk] at safe
  unfold Guard.pass
  split <;> simp <;> omega

/-- Only cells left at coarse resolution require a bound on the skipped seconds. -/
def coarseRegular (ok fine : Int → Bool) (a b : Int) : List Int → Prop
  | [] => fine a = false → cell ok a b
  | t :: ts => (fine a = false → cell ok a t) ∧ coarseRegular ok fine t b ts

private theorem adjacent (ok : Int → Bool) (a : Int) : cell ok a (a + 1) := by
  intro t lo hi
  rw [show t = a by omega]

private theorem sample_correct (ok fine : Int → Bool) (a t b : Int) (tail : List Int)
    (le : a ≤ t) (coarse : fine a = false → cell ok a t)
    (rest : ordered t b tail ∧ regular ok t b tail) :
    ordered a b (sampleCell fine a t tail) ∧ regular ok a b (sampleCell fine a t tail) := by
  unfold sampleCell
  split
  · suffices ∀ n : Nat, a + n = t →
        ordered a b (seconds a tail n) ∧ regular ok a b (seconds a tail n) from
      this _ (by omega)
    rename_i hf
    clear coarse le hf
    intro n
    induction n generalizing a with
    | zero =>
      intro h
      simp at h
      subst a
      exact rest
    | succ n ih =>
      intro h
      have tailOK := ih (a + 1) (by omega)
      exact ⟨⟨by omega, tailOK.1⟩, adjacent ok a, tailOK.2⟩
  · rename_i h
    split
    · exact ⟨⟨by omega, rest.1⟩, coarse (Bool.eq_false_iff.mpr h), rest.2⟩
    · have : a = t := by omega
      subst a
      exact rest

theorem refine_correct (ok fine : Int → Bool) (a b : Int) (grid : List Int)
    (order : ordered a b grid) (cells : coarseRegular ok fine a b grid) :
    ordered a b (refineGrid fine a b grid) ∧ regular ok a b (refineGrid fine a b grid) := by
  induction grid generalizing a with
  | nil =>
    apply sample_correct ok fine a b b [] order cells
    simp [ordered, regular, cell]
    grind
  | cons t ts ih =>
    rw [ordered] at order
    rw [coarseRegular] at cells
    exact sample_correct ok fine a t b _ (by omega) cells.1 (ih t order.2 cells.2)

theorem refined_spans_iff (ok fine : Int → Bool) (a b x y : Int) (grid : List Int)
    (order : ordered a b grid) (cells : coarseRegular ok fine a b grid)
    (lower : a ≤ x) (run : x ≤ y) (upper : y ≤ b) :
    (∃ i ∈ spans ok a b (refineGrid fine a b grid), i.start ≤ x ∧ y ≤ i.stop) ↔
      ∀ z, x ≤ z → z ≤ y → ok z = true := by
  obtain ⟨sorted, covered⟩ := refine_correct ok fine a b grid order cells
  exact spans_iff ok a b x y _ sorted covered lower run upper

/-- A run checks the start, every intermediate sample and the inclusive end.
Apply to the actual clipped sample list, also for an off-grid start. -/
theorem run_iff (ok : Int → Bool) (a b : Int) (grid : List Int)
    (order : ordered a b grid) (cells : regular ok a b grid) :
    (ok a && grid.all ok && ok b) = true ↔ ∀ z, a ≤ z → z ≤ b → ok z = true := by
  simp only [Bool.and_eq_true, List.all_eq_true]
  constructor
  · rintro ⟨⟨start, all⟩, last⟩ z lo hi
    induction grid generalizing a with
    | nil =>
      by_cases lt : z < b
      · exact (cells z lo lt).trans start
      · rwa [show z = b by omega]
    | cons t ts ih =>
      rw [ordered] at order
      rw [regular] at cells
      by_cases lt : z < t
      · exact (cells.1 z lo lt).trans start
      · exact ih t order.2 cells.2 (all t (by simp)) (fun u hu => all u (by simp [hu])) (by omega)
  · intro h
    have valid := (limits b a grid order).1
    refine ⟨⟨h a (by omega) valid, ?_⟩, h b valid (by omega)⟩
    intro z mem
    apply h z (Int.le_of_lt ((limits b a grid order).2 z mem))
    clear h cells valid
    induction grid generalizing a with
    | nil => simp at mem
    | cons t ts ih =>
      rcases List.mem_cons.mp mem with rfl | rest
      · exact (limits b z ts order.2).1
      · exact ih t order.2 rest

/-- An opening in the last refined cell covers every second through the horizon. -/
theorem final_opening (start horizon cut : Int) (late : start < cut ∧ cut ≤ horizon) :
    ∃ i ∈ spans (fun t => decide (cut ≤ t)) start horizon (refineGrid (fun _ => true) start horizon []),
      i.start ≤ cut ∧ horizon ≤ i.stop := by
  apply (refined_spans_iff _ _ _ _ _ _ [] (by simp [ordered]; omega) (by simp [coarseRegular])
    (by omega) late.2 (by omega)).mpr
  exact fun _ h _ => decide_eq_true h

/-- COMPACT on the two recorded point traces with no occupied intervals.
The second trace continues through the end of the delayed run. -/
theorem short_window :
    earliestStart ⟨0, 10, [], 0, none⟩
      (spans (fun s => decide (10 ≤ s ∧ s ≤ 50)) 0 60 (refineGrid (windowRisk 10 50) 0 60 []))
      = some 10 := by decide +kernel

/-- Bratislava, 2026-11-28 20:16:37 UTC, RA 2 h and Dec +30°. Grid angles
rounded to micro-hours, with 1.01 × 60 / 3600 h rounded up for the bound. -/
private def measuredRisk (s : Int) : Bool :=
  let angles : List Int := [-92082, -75369, -58657, -41945, -25232, -8520,
    8192, 24904, 41617, 58329, 75041, 91754]
  angleRisk 3000 (-3000) 16834 ((angles[s.toNat / 60]?).getD 0)

theorem short_gap :
    earliestStart ⟨0, 330, [], 0, none⟩
      (spans (fun s => decide (s < 320 ∨ 342 ≤ s)) 0 672
        (refineGrid measuredRisk 0 672 [60, 120, 180, 240, 300, 360, 420, 480, 540, 600, 660]))
      = some 342 := by decide +kernel

/-- The subminute_sky_constraints fixtures, truncated after the first fit.
The 85° cap selects every cell up to second 678. The 89.95° cap selects
the four cells starting at 240, 300, 360 and 420. The gate uses the
same refinement clipped at the end of the original proposed run. -/
private def cap (bad reopen duration : Int) (fine : Int → Bool) : Prop :=
  let ok := fun t => decide (t < bad ∨ reopen ≤ t)
  let samples := fun n => refineGrid fine 0 n
    ((List.range' 1 ((n - 1).toNat / 60)).map (fun (i : Nat) => (i : Int) * 60))
  let finish := reopen + duration
  earliestStart ⟨0, duration, [], 0, none⟩ (spans ok 0 finish (samples finish)) = some reopen ∧
    (ok 0 && (samples duration).all ok && ok duration) = false

private def nearZenith (t : Int) := decide (240 ≤ t ∧ t ≤ 420)

set_option maxRecDepth 4096 in
theorem altitude_caps :
    cap 311 348 330 (fun _ => true) ∧ cap 315 351 330 nearZenith ∧
    cap 315 351 600 nearZenith := by
  unfold cap
  decide +kernel

/-- Two dusk openings and the common trace of the three moonrise cases. -/
private def opening (a b : Int) : Prop :=
  earliestStart ⟨0, 10, [], 0, none⟩
    (spans (fun s => decide (a ≤ s ∧ s ≤ b)) 0 60 (refineGrid (fun _ => true) 0 60 []))
    = some a

theorem brief_openings : opening 24 44 ∧ opening 24 47 ∧ opening 18 36 := by
  unfold opening
  decide +kernel

end Planner.Sky
