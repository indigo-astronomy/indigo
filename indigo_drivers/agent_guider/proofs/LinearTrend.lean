import Std

/-! indigo_guider_linear_trend_push/response, INDIGO_GUIDER_CORRECTION_MODES.md.
History positions are chronological. X, Y, XY, XX are sums, not means. -/
namespace Guider.LinearTrend

def slot (head i : Nat) := (head+i)%10

theorem append (h n i : Nat) (room : n < 10) (old : i < n) :
    slot h i ≠ slot h n := by unfold slot; omega

theorem rollover (h i : Nat) :
    slot ((h+1)%10) i = slot h (i+1) ∧ slot ((h+1)%10) 9 = slot h 10 := by
  unfold slot
  omega

-- Exactly the possible normal matrix determinants using x = 0,...,n-1.
def determinant (n : Nat) :=
  n * ((List.range n).map fun i => i*i).sum - (List.range n).sum^2

theorem nonsingular : ∀ n : Fin 11, 4 ≤ n.val → determinant n.val > 0 := by decide

def slope (n x y xy xx : Rat) := (n*xy-x*y)/(n*xx-x*x)

-- Eliminate the intercept in the two least-squares normal equations.
theorem normal (n x y xy xx a b : Rat) (h : n*xx-x*x ≠ 0)
    (offset : y = a*n + b*x) (trend : xy = a*x + b*xx) :
    slope n x y xy xx = b := by unfold slope; grind

def candidate (drift gain n fit : Rat) :=
  if drift*(fit*n*gain) < 0 then 0 else fit*n*gain

def reject (d gain c : Rat) (r : Nat) : Rat × Nat × Bool :=
  if c.abs > d.abs then (-(d*gain), if r ≥ 3 then 0 else r+1, decide (r ≥ 3))
  else (-c, 0, false)

def outlier (d m : Rat) (n : Nat) := n ≥ 4 ∧ d.abs > 4*(if m > 0 then m else 1/5)

theorem direction (d a n fit : Rat) : 0 ≤ d*candidate d a n fit := by
  unfold candidate
  split <;> grind

theorem proportional (d a c : Rat) (r : Nat) (h : d.abs < c.abs) :
    (reject d a c r).1 = -(d*a) := by simp [reject, h]

theorem fourth (d a c : Rat) (h : d.abs < c.abs) :
    (reject d a c 2).2 = (3,false) ∧ (reject d a c 3).2 = (0,true) := by
  simp [reject, h]

-- Four drifts i/8 for i=1,...,4 give sum(x*y)=20/8 and sum(y)=10/8.
theorem gain150 : ¬outlier (1/2) (1/5) 4 ∧
    reject (1/2) (3/2) (candidate (1/2) (3/2) 4 (slope 4 6 (10/8) (20/8) 14)) 0 =
      (-(3/4), 1, false) := by
  unfold outlier
  decide +kernel

-- The second and third results are the new rejection counter and the
-- history-clear signal. Outlier clearing precedes the final size check,
-- so even a proportional candidate may register the first new rejection.
def step (d m a fit : Rat) (n r : Nat) : Rat × Nat × Bool :=
  if n = 0 then (0,r,false)
  else if d.abs < m then (0,0,false)
  else if n < 4 then reject d a (d*a) r
  else if d.abs > 4*(if m > 0 then m else 1/5) then
    let fallback := reject d a (d*a) 0
    (fallback.1,fallback.2.1,true)
  else reject d a (candidate d a n fit) r

theorem small (d m a fit : Rat) (n r : Nat) (h : 0 < n) (low : d.abs < m) :
    step d m a fit n r = (0,0,false) := by simp [step,low,show n ≠ 0 by omega]

theorem startup (d m a fit : Rat) (n r : Nat) (h : 0 < n ∧ n < 4) (active : m ≤ d.abs) :
    (step d m a fit n r).1 = -(d*a) := by
  simp only [step,reject]
  split <;> try contradiction
  all_goals grind

theorem outlier_reset (d m a fit : Rat) (n r : Nat) (big : outlier d m n) :
    (step d m a fit n r).1 = -(d*a) ∧ (step d m a fit n r).2.2 = true := by
  unfold outlier at big
  have := Rat.abs_nonneg (x := d)
  have act : ¬d.abs < m := by grind
  simp only [step,ite_eq_right (show n ≠ 0 by omega),ite_eq_right act,
    ite_eq_right (show ¬n < 4 by omega),ite_eq_left big.2,reject]
  split <;> simp

theorem direction_suppressed (d m a fit : Rat) (n r : Nat)
    (active : m ≤ d.abs) (count : 4 ≤ n) (clean : ¬outlier d m n)
    (wrong : d*(fit*n*a) < 0) : step d m a fit n r = (0,0,false) := by
  have hp := Rat.abs_nonneg (x := d)
  unfold outlier at clean
  simp only [step, candidate, reject, ite_eq_left wrong]
  grind

-- Expanded residual sum of squares. yy is the sum of squared observations.
def residual (n x y xx xy yy a b : Rat) :=
  yy - 2*a*y - 2*b*xy + n*a*a + 2*x*a*b + xx*b*b

theorem optimum (n x y xx xy yy a b : Rat) (positive : 0 < n)
    (det : 0 < n*xx-x*x) :
    let fit := slope n x y xy xx
    let offset := (y-fit*x)/n
    residual n x y xx xy yy offset fit ≤ residual n x y xx xy yy a b := by
  let f := slope n x y xy xx
  let c := (y-f*x)/n
  have trend : f*(n*xx-x*x) = n*xy-x*y := Rat.div_mul_cancel (by grind)
  have intercept : c*n = y-f*x := Rat.div_mul_cancel (by grind)
  have h : xy = c*x + f*xx := by
    have eq : xy*n = (c*x+f*xx)*n := by grind
    exact Rat.le_antisymm (Rat.le_of_mul_le_mul_right (by grind) positive)
      (Rat.le_of_mul_le_mul_right (by grind) positive)
  have square (u : Rat) : 0 ≤ u*u := by
    by_cases nonneg : 0 ≤ u
    · exact Rat.mul_nonneg nonneg nonneg
    · have := Rat.mul_nonneg (show 0 ≤ -u by grind) (show 0 ≤ -u by grind)
      grind
  have one := square (n*(a-c)+x*(b-f))
  have two := Rat.mul_nonneg (show 0 ≤ n*xx-x*x by grind) (square (b-f))
  change residual n x y xx xy yy c f ≤ residual n x y xx xy yy a b
  apply Rat.le_of_mul_le_mul_right _ positive
  have offset : y = c*n+f*x := by grind
  unfold residual
  rw [h,offset]
  clear trend intercept h offset
  have eq :
      (yy - 2*a*(c*n+f*x) - 2*b*(c*x+f*xx) + n*a*a + 2*x*a*b + xx*b*b)*n -
      (yy - 2*c*(c*n+f*x) - 2*f*(c*x+f*xx) + n*c*c + 2*x*c*f + xx*f*f)*n =
      (n*(a-c)+x*(b-f))*(n*(a-c)+x*(b-f)) + (n*xx-x*x)*((b-f)*(b-f)) := by grind
  grind

theorem proportional150 :
    step (1/2) (1/5) (3/2) (slope 4 6 (10/8) (20/8) 14) 4 0 =
      (-(3/4), 1, false) := by decide +kernel

end Guider.LinearTrend
