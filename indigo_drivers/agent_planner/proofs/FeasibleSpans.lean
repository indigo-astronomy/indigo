import EarliestStart

/-! track_crossing and planner_sky_track_spans (DESIGN §§7.3–7.4).
The sampled model has at most one change between adjacent samples. The
stream of changes has one entry for each pair of unequal checks,
including the last grid point and the horizon. -/

namespace Planner.Sky

def crossing (ok : Int → Bool) (lo hi : Int) : Int :=
  if hi - lo > 1 then
    let mid := lo + (hi - lo) / 2
    if ok mid = ok hi then crossing ok lo mid else crossing ok mid hi
  else hi
termination_by (hi - lo).toNat
decreasing_by all_goals omega

theorem crossing_exact (ok : Int → Bool) (lo hi cut : Int) (bracket : lo < cut ∧ cut ≤ hi)
    (single : ∀ t, lo ≤ t → t ≤ hi → (ok t = ok hi ↔ cut ≤ t)) :
    crossing ok lo hi = cut := by
  induction lo, hi using crossing.induct ok with
  | case1 lo hi gap mid same ih =>
    have h := (single mid (by unfold mid; omega) (by unfold mid; omega)).mp same
    rw [crossing, ite_eq_left gap]
    dsimp only
    split
    · exact ih (by omega) (fun t l u => by rw [same, single t l (by unfold mid at *; omega)])
    · contradiction
  | case2 lo hi gap mid diff ih =>
    have h := mt (single mid (by unfold mid; omega) (by unfold mid; omega)).mpr diff
    rw [crossing, ite_eq_left gap]
    dsimp only
    rw [ite_eq_right diff]
    apply ih (by omega)
    exact fun t l u => single t (by unfold mid at *; omega) u
  | case3 lo hi gap => rw [crossing, ite_eq_right gap]; omega

/-- Compress consecutive equal checks. The last partial interval follows
the separate final branch of planner_sky_track_spans. -/
def changes (ok : Int → Bool) (horizon prev : Int) : List Int → List Int
  | [] => if prev < horizon ∧ ok prev ≠ ok horizon then [crossing ok prev horizon] else []
  | t :: ts =>
    let tail := changes ok horizon t ts
    if ok prev = ok t then tail else crossing ok prev t :: tail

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

theorem crossing_bounds (ok : Int → Bool) (lo hi : Int) (lt : lo < hi) :
    lo < crossing ok lo hi ∧ crossing ok lo hi ≤ hi := by
  induction lo, hi using crossing.induct ok with
  | case1 lo hi gap mid same ih =>
    rw [crossing, ite_eq_left gap]
    dsimp only
    rw [ite_eq_left same]
    have := ih (by unfold mid; omega)
    unfold mid at *
    omega
  | case2 lo hi gap mid diff ih =>
    rw [crossing, ite_eq_left gap]
    dsimp only
    rw [ite_eq_right diff]
    have := ih (by unfold mid; omega)
    unfold mid at *
    omega
  | case3 lo hi gap => rw [crossing, ite_eq_right gap]; omega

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
      simpa only [ordered] using crossing_bounds ok prev horizon h.1
    · exact sorted
  | cons t ts ih =>
    rw [ordered] at sorted
    have tail := ih t sorted.2
    rw [changes]
    dsimp only
    split
    · exact weaken prev t _ (by omega) tail
    · have h := crossing_bounds ok prev t sorted.1
      exact ⟨h.1, weaken _ t _ h.2 tail⟩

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

/-- Between successive samples the predicate is constant or switches once. -/
def cell (ok : Int → Bool) (a b : Int) : Prop :=
  if ok a = ok b then ∀ x, a ≤ x → x ≤ b → ok x = ok a
  else ∃ cut, (a < cut ∧ cut ≤ b) ∧ ∀ x, a ≤ x → x ≤ b → (ok x = ok b ↔ cut ≤ x)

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
    rw [regular] at cells
    by_cases same : ok a = ok b
    · simp [cell, same] at cells
      simp [changes, same, check, cells x lower upper]
    · simp only [cell, ite_eq_right same] at cells
      obtain ⟨cut, h, spec⟩ := cells
      have eq := crossing_exact ok a b cut h spec
      have atX := spec x lower upper
      simp only [changes, ite_eq_left (And.intro (show a < b by omega) same), eq, check]
      cases ha : ok a <;> cases hb : ok b <;> cases hx : ok x <;> simp [ha, hb, hx] at atX same ⊢ <;> omega
  | cons t ts ih =>
    rw [ordered] at order
    rw [regular] at cells
    obtain ⟨single, cells⟩ := cells
    have sorted := changes_ordered ok t b ts order.2
    by_cases same : ok a = ok t
    · simp only [changes, same, ↓reduceIte]
      by_cases small : x ≤ t
      · rw [before t b _ _ _ sorted small, ← same]
        simp only [cell, ite_eq_left same] at single
        exact (single x lower small).symm
      · exact ih t order.2 cells (by omega)
    · simp only [cell, ite_eq_right same] at single
      obtain ⟨cut, h, spec⟩ := single
      have eq := crossing_exact ok a t cut h spec
      have flip : (!ok a) = ok t := by
        cases ha : ok a <;> cases ht : ok t <;> simp [ha, ht] at same ⊢
      simp only [changes, ite_eq_right same, eq, check, flip]
      by_cases small : x ≤ t
      · rw [before t b _ _ _ sorted small]
        have atX := spec x lower small
        cases ha : ok a <;> cases ht : ok t <;> cases hx : ok x <;> simp [ha, ht, hx] at atX same ⊢ <;> omega
      · rw [ite_eq_right (by omega)]
        exact ih t order.2 cells (by omega)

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

/-- An opening in the final partial cell includes both the cut and the horizon. -/
theorem final_opening (start horizon cut : Int) (late : start < cut ∧ cut ≤ horizon) :
    spans (fun t => decide (cut ≤ t)) start horizon [] = [⟨cut, horizon⟩] := by
  have eq := crossing_exact (fun t => decide (cut ≤ t)) start horizon cut late (by simp [late.2])
  simp [spans, changes, emit, eq, late.2, show start < horizon by omega,
    show ¬horizon < start by omega, show ¬cut ≤ start by omega]

end Planner.Sky
