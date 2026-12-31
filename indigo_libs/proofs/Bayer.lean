import Std

/-! debayer in indigo_stretch.cpp and bayer_reference in test_image_math.c.
A pattern is encoded by its horizontal and vertical offset bits. dx and dy
express whether the column and row change by one in either direction. -/
namespace Bayer
inductive Channel where | red | green | blue deriving DecidableEq
open Channel

/-- Literal row-major pattern tables from the reference. -/
def table (h v x y : Bool) : Channel :=
  let (a,b,c,d) := match h,v with
    | false,false => (red,green,green,blue)
    | false,true => (green,blue,red,green)
    | true,false => (green,red,blue,green)
    | true,true => (blue,green,green,red)
  if y then (if x then d else c) else (if x then b else a)

def color (h v : Bool) : Channel :=
  if !h && !v then red else if h && v then blue else green

def refUse (h v x y dx dy : Bool) (c : Channel) : Bool :=
  if table h v x y = c then !dx && !dy
  else (dx || dy) && table h v (xor x dx) (xor y dy) == c

/-- Collapse equal-weight sums into a stencil. For a red or blue
center the other primary is diagonal, green axial. Green centers
use one axis for red and the other for blue. -/
def stencil (a b dx dy : Bool) (c : Channel) : Bool :=
  match a,b,c with
  | false,false,red | true,true,blue => !dx && !dy
  | false,false,blue | true,true,red => dx && dy
  | false,false,green | true,true,green => xor dx dy
  | true,false,red | false,true,blue => dx && !dy
  | true,false,blue | false,true,red => dy && !dx
  | _,_,green => !dx && !dy

def usePixel (thin h v x y dx dy : Bool) (c : Channel) : Bool :=
  if thin then color (xor h (xor x dx)) (xor v (xor y dy)) == c
  else stencil (xor h x) (xor v y) dx dy c

theorem same (thin h v x y dx dy : Bool) (c : Channel)
    (line : thin → ¬(dx && dy) = true) :
    usePixel thin h v x y dx dy c = refUse h v x y dx dy c := by
  cases h <;> cases v <;> cases x <;> cases y <;> cases c <;>
    cases dx <;> cases dy <;> cases thin <;> first | rfl | contradiction

theorem parity {x y : Nat} (a : x ≤ y+1) (b : y ≤ x+1) :
    decide (y%2 = 1) = xor (decide (x%2 = 1)) (decide (x ≠ y)) := by
  grind

structure Frame where
  w : Nat
  h : Nat
  x : Nat
  y : Nat
  horizontal : Bool
  vertical : Bool
  col : x < w
  row : y < h

def valid (f : Frame) (q : Nat × Nat) :=
  q.1 < f.w ∧ q.2 < f.h ∧ q.1 ≤ f.x+1 ∧ f.x ≤ q.1+1 ∧ q.2 ≤ f.y+1 ∧ f.y ≤ q.2+1

theorem address (f : Frame) (q : Nat × Nat) (hq : valid f q) :
    q.2*f.w+q.1 < f.h*f.w ∧
    (f.w = 1 ∨ f.h = 1 → q.1 = f.x ∨ q.2 = f.y) := by
  have := Nat.mul_le_mul_right f.w hq.2.1
  rw [Nat.succ_mul] at this
  have := f.col
  have := f.row
  unfold valid at *
  omega

def select (f : Frame) (c : Channel) (implementation : Bool) (q : Nat × Nat) :=
  (if implementation then usePixel (decide (f.w = 1 ∨ f.h = 1)) else refUse)
    f.horizontal f.vertical (decide (f.x%2 = 1)) (decide (f.y%2 = 1))
    (decide (f.x ≠ q.1)) (decide (f.y ≠ q.2)) c

def result (f : Frame) (c : Channel) (implementation : Bool) (raw : Nat → Nat)
    (window : List (Nat × Nat)) (sixteen : Bool) :=
  let samples := (window.filter (select f c implementation)).map (fun q => raw (q.2*f.w+q.1))
  let mean := if samples.isEmpty then raw (f.y*f.w+f.x) else samples.sum / samples.length
  if sixteen then mean / 256 else mean

theorem equivalence (f : Frame) (c : Channel) (raw : Nat → Nat)
    (window : List (Nat × Nat)) (bounds : ∀ q ∈ window, valid f q) (sixteen : Bool) :
    result f c true raw window sixteen = result f c false raw window sixteen := by
  have e : window.filter (select f c true) = window.filter (select f c false) := by
    apply List.filter_congr
    intro q hq
    apply same
    have := (address f q (bounds q hq)).2
    simp
    grind
  unfold result
  rw [e]

end Bayer

namespace Bayer

/-- Left/top boundaries omit the predecessor. Right/bottom boundaries
omit the successor. A unit dimension leaves just the center. -/
def axis (i n : Nat) :=
  (if i = 0 then [] else [i-1]) ++ [i] ++ (if i+1 = n then [] else [i+1])

theorem clipped (i n q : Nat) (inside : i < n) :
    q ∈ axis i n ↔ q < n ∧ q ≤ i+1 ∧ i ≤ q+1 := by
  unfold axis
  split <;> split <;> simp <;> omega

def windowAt (f : Frame) :=
  (axis f.y f.h).flatMap fun y => (axis f.x f.w).map fun x => (x,y)

theorem window_spec (f : Frame) (q : Nat × Nat) :
    q ∈ windowAt f ↔ valid f q := by
  rcases q with ⟨x,y⟩
  simp [windowAt, valid, clipped _ _ _ f.row, clipped _ _ _ f.col]
  grind

theorem debayer (f : Frame) (c : Channel) (raw : Nat → Nat) (sixteen : Bool) :
    (∀ q ∈ windowAt f, q.2*f.w+q.1 < f.h*f.w) ∧
    result f c true raw (windowAt f) sixteen = result f c false raw (windowAt f) sixteen :=
  ⟨fun q h => (address f q ((window_spec f q).mp h)).1,
   equivalence f c raw _ (fun q => (window_spec f q).mp) sixteen⟩
end Bayer
