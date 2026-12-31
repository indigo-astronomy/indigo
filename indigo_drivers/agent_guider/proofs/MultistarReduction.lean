import Std

/-! indigo_reduce_multistar_digest and indigo_reduce_weighted_multistar_digest.
INDIGO_GUIDER_DETECTION_MODES.md. One component at a time. Assume valid paired
digests with matching dimensions. Length, standard deviation and sqrt(SNR)
are exact input statistics. Weight positivity is a caller assumption. -/
namespace Guider.MultistarReduction

structure Star where
  component : Rat
  distance : Rat
  snr : Rat
  root : Rat
  square : root*root = snr
  positive : 0 < root

def accept (n : Nat) (mean sigma : Rat) (a : Star) :=
  decide (n ≤ 2 ∨ (mean-a.distance).abs ≤ 3*sigma/2)

def weight (weighted : Bool) (a : Star) : Rat := if weighted then a.root else 1
def total (f : Star → Rat) (xs : List Star) := (xs.map f).sum
def reduce (b : Bool) (xs : List Star) :=
  total (fun a => a.component * weight b a) xs / total (weight b) xs

theorem cutoff (n : Nat) (m σ : Rat) (s : Star)
    (h : (m-s.distance).abs = 3*σ/2) : accept n m σ s = true := by simp [accept, h]

theorem two (m σ : Rat) (s : Star) : accept 2 m σ s = true := by simp [accept]

theorem positive (b : Bool) (xs : List Star) (ne : xs ≠ []) : 0 < total (weight b) xs := by
  induction xs with
  | nil => contradiction
  | cons a xs ih =>
    have hp : 0 < weight b a := by unfold weight; split; exact a.positive; decide
    have ht : 0 ≤ total (weight b) xs := by
      by_cases h : xs = []
      · subst xs; simp [total]
      · have := ih h; grind
    simp only [total, List.map_cons, List.sum_cons] at *
    grind

theorem invariant (f : Star → Rat) {xs ys : List Star} (h : xs.Perm ys) :
    total f xs = total f ys := by
  induction h <;> simp only [total, List.map_cons, List.sum_cons] at * <;> grind

theorem permutation (b : Bool) (m σ : Rat) {xs ys : List Star} (h : xs.Perm ys) :
    reduce b (xs.filter (accept xs.length m σ)) =
    reduce b (ys.filter (accept ys.length m σ)) := by
  rw [h.length_eq]
  have p := h.filter (accept ys.length m σ)
  unfold reduce
  rw [invariant _ p, invariant (weight b) p]

theorem ordinary (xs : List Star) : total (weight false) xs = xs.length := by
  induction xs <;> simp only [weight, total, List.length_cons, List.map_cons, List.sum_cons] at * <;> simp_all <;> grind

theorem common (b : Bool) (xs : List Star) (d : Rat) (ne : xs ≠ [])
    (same : ∀ a ∈ xs, a.component = d) : reduce b xs = d := by
  have p := positive b xs ne
  have h : total (fun a => a.component * weight b a) xs = d*total (weight b) xs := by
    clear p ne
    induction xs with
    | nil => simp [total]
    | cons a xs ih =>
      simp only [List.forall_mem_cons] at same
      have := ih same.2
      simp only [total, List.map_cons, List.sum_cons] at *
      grind
  unfold reduce
  rw [h, Rat.mul_div_cancel (by grind)]

-- The exclusion statistics themselves are independent of input order.
-- The same square-root function is used for both permutations.
def mean (xs : List Star) := total Star.distance xs / xs.length
def variance (xs : List Star) :=
  total (fun a => (a.distance-mean xs)^2) xs / xs.length

def combined (b : Bool) (sqrt : Rat → Rat) (xs : List Star) :=
  reduce b (xs.filter (accept xs.length (mean xs) (sqrt (variance xs))))

theorem all_orders (b : Bool) (sqrt : Rat → Rat) {xs ys : List Star} (h : xs.Perm ys) :
    combined b sqrt xs = combined b sqrt ys := by
  have hm : mean xs = mean ys := by unfold mean; rw [invariant _ h,h.length_eq]
  have hv : variance xs = variance ys := by unfold variance; rw [hm,invariant _ h,h.length_eq]
  unfold combined
  rw [hm,hv]
  exact permutation b _ _ h

theorem shared_distance (xs : List Star) (same : ∀ a ∈ xs, a.distance = mean xs)
    (σ : Rat) (h : 0 ≤ σ) : xs.filter (accept xs.length (mean xs) σ) = xs := by
  apply List.filter_eq_self.mpr
  intro a ha
  have := same a ha
  unfold accept Rat.abs
  grind

theorem rejected (x σ : Rat) (nonneg : 0 ≤ σ) (h : 3*σ/2 < x.abs) :
    σ*σ < x*x := by
  have hh : σ < x.abs := by grind
  have := Rat.mul_pos (show 0 < x.abs-σ by grind) (show 0 < x.abs+σ by grind)
  have eq : (x.abs-σ)*(x.abs+σ) = x*x-σ*σ := by unfold Rat.abs; split <;> grind
  rw [eq] at this
  grind

theorem above (xs : List Star) (ne : xs ≠ []) (f : Star → Rat) (b : Rat)
    (h : ∀ a ∈ xs, b < f a) : b*xs.length < total f xs := by
  induction xs with
  | nil => contradiction
  | cons a xs ih =>
    simp only [List.forall_mem_cons] at h
    by_cases empty : xs = []
    · subst xs; simp [total]; grind
    have := ih empty h.2
    simp only [total,List.map_cons,List.sum_cons,List.length_cons] at *
    grind

theorem survives (xs : List Star) (ne : xs ≠ []) (σ : Rat)
    (nonneg : 0 ≤ σ) (root : σ*σ = variance xs) :
    xs.filter (accept xs.length (mean xs) σ) ≠ [] := by
  intro h
  have bad : ∀ a ∈ xs, σ*σ < (a.distance-mean xs)^2 := by
    intro a ha
    have no : ¬ accept xs.length (mean xs) σ a := by
      intro yes
      have mem := List.mem_filter.mpr (And.intro ha yes)
      rw [h] at mem
      contradiction
    simp [accept] at no
    have := rejected (mean xs-a.distance) _ nonneg (by grind)
    have eq : (a.distance-mean xs)^2 = (mean xs-a.distance)*(mean xs-a.distance) := by grind
    rw [eq]; exact this
  have := above xs ne (fun a => (a.distance-mean xs)^2) _ bad
  have hn : (xs.length : Rat) ≠ 0 := by simp [ne]
  rw [root,variance,Rat.div_mul_cancel hn] at this
  exact Rat.lt_irrefl this

end Guider.MultistarReduction
