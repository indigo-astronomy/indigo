# INDIGO library proofs

## Replay

From the repository root with Python 3.9+ and Lean 4.37.1 on PATH, run

```sh
lean --version
python3 indigo_libs/proofs/verify.py
```

Set `LEAN` to an installed Lean executable if needed. The proofs use Lean's
standard library. The runner compiles each file with `-DwarningAsError=true`
in a temporary output directory, checks the module inventory and a public
theorem per module, and asks Lean for the transitive axiom dependencies of
**every declaration**. Only `propext`, `Quot.sound` and `Classical.choice`
are allowed. A successful replay reports 13 verified modules. A single
file can also be checked with e.g.
`lean -DwarningAsError=true indigo_libs/proofs/Median.lean`.

## What the results cover

These are hand translations and mathematical contracts. Lean checks the
models. The correspondence to the source files one directory above was
checked by inspection, with the related native cases in
[`indigo_test/unit`](../../indigo_test/unit/) identified below. This leaves
the C compiler, pointer ownership, the caller's object sizes, lifetime,
non-aliasing, alignment and the behavior of library routines as assumptions.
Unless a bound is proved explicitly, arithmetic must be representable.
The integer limits below use 32-bit signed int and at least 32-bit size_t.
Exact numerical proofs do not establish IEEE rounding or libm error bounds.

### 1. [Median](Median.lean)

`indigo_raw_utils.c` · `uint16_median` · `Median.correct`

The input is a nonempty array with count equal to its size. Natural values
include the full unsigned 16-bit range. The pivot index is
`l + (r-1-l)/2`. The two upper endpoints are exclusive, so a C value of
−1 for j corresponds to zero. The initial pivot stops both unguarded scans.
Subsequent scans can use the values installed by the preceding swap as
sentinels. The scans reduce the distance to their respective stops.
A swap shrinks the unscanned interval and preserves the array permutation
and both outer cuts. After crossing, the retained interval shrinks strictly
or k is between the two cuts. The final theorem compares the returned value
to a nondecreasing merge sort and proves a permutation of all input samples.
Equal values, even counts (upper middle) and one-element inputs are included.
There is no worst-case linear runtime claim. Related tests exercise the
median through both detectors in `test_star_detection.c`.

### 2. [Task queue](Queue.lean)

`indigo_timer.c` · `enqueue_task_locked`, `peek_task_at_locked`,
`dequeue_runnable_task_locked`, `remove_tasks_locked`

Represent normalized timespecs by ordered integer ticks. Start with a
time-ordered list whose length equals the pending count. `insertion` splits
the list after all deadlines ≤ the new one. `scanning` retains the incumbent
on equal priority, stopping at the first future deadline. Tasks before the
winner have strictly lower priority and runnable tasks after it have at most
its priority. `dequeue_peek` relates the scans at a **fixed** now under the
mutex, including no tasks and earliest-future timeout. Removing the winner
preserves the rest in order and reduces the count by one. `removal` proves
stable filtering and exact decrement for any predicate, including
`matchesTask` where each absent field is a wildcard. Assume representable
pending counts. See the negative-priority, deadline and wildcard cases in
`test_timer.c`.

### 3. [RAW and FITS](Fits.lean)

`indigo_fits.c` · `raw_fits_append`, `indigo_raw_to_fits`

On the successful path `available` is the input size less the copied RAW
header. The division guard bounds all payload products by this value.
`encode`, `decode` and `bijection` convert between row-major
(pixel, component) and (component, pixel). Applying `encode` again with
byte stride 1 or 2 bounds each byte within its sample. The four signatures
use the component and byte pairs listed atop the file. RAW1 and RAW3 copy
bytes. For RAW2 and RAW6, `signed` proves the sign-bit flip implements
BZERO = 32768 and `bytes` proves exact big-endian reconstruction from the
two stores, given a native-endian input word.

Starting at (used,size) = (0,0), `append` preserves 80-byte and 2880-byte
alignment and bounds after each valid formatted length and growth guard.
`card` models copying the text over the space-filled record. `output` proves
the minimal padding range, record alignment and final signed size bound.
The header is copied before the payload and the padding interval is zeroed.
Assume successful, independent allocations. Formatting errors, allocation
failure and parsing extension keywords are outside this contract.
See `test_raw_to_fits.c`.

### 4. [Cell statistics](Cells.lean)

`indigo_raw_utils.c` · the identical histogram loops in
`indigo_find_stars_precise_threshold` and `indigo_find_stars_fast_threshold`

The cell list contains all converted luminances, with bounds given by the
min/max pass. Only values strictly below max_luminance enter chist.
Each increment contributes one count. The first bin with cumulative count
strictly greater than m/2 is the sorted upper middle (`crossing`).
`partial_bucket` tracks the counts contributed to a deviation bucket
by all source bins below a cursor. In absolute coordinates bins below
the cell minimum have zero count and subtracting the minimum from both
arguments leaves their distance unchanged. `histogram` proves both sorted
results together, including ties. The C scale factor 1.4826 follows the
integer MAD computation.

`fallback` classifies empty cells (zero outputs), failed allocations and
too few unsaturated pixels (mean and population spread of **all** cell
samples). The 65536-bin bound follows from the sample width. If all samples
are saturated and the cell has 1–9 entries, integer division gives a cutoff
of zero. Both successful histogram allocations then leave the initialized
indices at zero, returning the cell minimum and zero deviation
(`saturated`, `defaults`). There is no sorted median of an empty sample
set. The fallback's floating arithmetic is outside the proof.
See `test_raw_image.c` and `test_star_detection.c`.

### 5. [Debayer](Bayer.lean)

`indigo_stretch.cpp` · `debayer` · `Bayer.debayer`

`axis` omits a predecessor at zero and a successor at the last coordinate.
Its row/column product is exactly the clipped 3×3 window (`window_spec`).
The four offset pairs in `table` are the row-major strings in
`test_image_math.c`. A one-step move flips parity. `stencil` encodes
the C++ sums in window order. For 0x00 and 0x11 use the center for the
known channel, axial neighbors for green and diagonals for the opposite
primary. For 0x10 use horizontal red and vertical blue, reversing those
axes for 0x01. The thin-image loop instead accumulates all matching
colors, with no possible diagonal. `same` compares the membership tests
for every pattern, center parity, displacement and channel against
`bayer_reference`, including the reference's center override.
Both paths use the center on an empty result. Every address is in range.
Sums of at most four 8- or 16-bit samples are exact in double. The
positive integer quotient models truncation, followed for 16-bit data by
dropping the low byte. Assume representable int index calculations.
Stretch, threading and wrapper allocation are outside the model.

### 6. [GP guider buffer](Buffer.lean)

`indigo_gp_guider.c` · `cb_clear`, `cb_push`, `cb_at`, `cb_last`,
`cb_second_last`

At capacity 8192, `clear_valid` resets the cursors. `push_valid`, `older`
and `last_zero` give the logical sequence after inserting a zeroed record.
All older records remain in order except the single oldest record evicted
on a full push. Modulo arithmetic covers wraparound. Reading requires
0 ≤ n < size. For the last two accessors this requires size ≥ 1 and ≥ 2
respectively. `address` also covers the write cursor at size.
Caller updates to fields use the same physical slot. `test_gp_guider_alloc.c`
exercises the enclosing guider, with no direct exhaustive wraparound test.

### 7. [Detector geometry](Geometry.lean)

`indigo_raw_utils.c` · `star_detection_geometry` and the two scans in item 4

Successful guards give positive dimensions and stars_max, radius 0–128,
and room for converted samples, the initial candidate allocation, two
candidates per pixel and the square window. The constant 512-record minimum
must fit size_t. `limits`, `format`, `grid`, `cell`, `index` and `lookup`
bound products, input channel strides, cell sizes and both 12-way index
calculations. Clipping is at least one on each side, so even the extreme
diagonals are safe. The local loops encode offsets by adding radius.
`local_count` includes the center and bounds the count by the square,
at most 66049 samples. At most one candidate is considered per pixel.
`candidate` proves the append and doubling step while a pixel remains.
A failed realloc skips the write. `compact` covers the fast path's in-place
filter and `evaluation` its saturating fourfold limit. Assume valid source
format, initial allocations and caller-provided star list. Arbitrary
floating threshold conversions, centroid routines and photometry are
outside these index proofs. See `test_star_detection.c`.

### 8. [Resist switch](Resist.lean)

`indigo_raw_utils.c` · `indigo_guider_resist_switch_push` and
`indigo_guider_resist_switch_response`

For a zero-initialized history and side, `history` and `invariant` preserve
the ten-entry sliding window bound and side in {−1,0,1}. Use exact rational
samples, nonnegative min_move and gain in [0,1]. An empty history or
subminimum drift returns zero. `count_votes` subtracts negative from
positive strict votes. A side change needs at least three net votes and a
strict increase in the magnitude of the newest three-sample sum over the
oldest. For at most three samples the two sums agree in exact arithmetic.
A strict fast switch resets the side, zeros older entries and fills up to
three final entries with the drift. For drift above min_move this establishes
the new side immediately at lengths 4–10, while shorter histories fail the
trend check. Equality with min_move casts no vote but can still yield a
correction on the established side. Equality with the fast threshold
does not reset. `direction` proves every nonzero response agrees with the
chosen drift side and acts against the drift. Rounded sums in opposite
orders may differ near a tie. No direct resist-switch unit case was found.

### 9. [FFT](FFT.lean)

`indigo_raw_utils.c` · `fft`, `_fft`, `ifft`

Depth d gives N = 2^(d+1), with the two-point sum and difference as
base case. Require disjoint input, output and scratch storage, signed
2N representable, and room for 2N doubles per array. `descend` preserves
offset < stride and N × stride = total when the output and scratch roles
swap. `coverage`, `unique`, `indices`, `address` and `injective` cover
the two output halves and two input parities. The recursive depth drops
by one at each call.

Use exact complex numbers as the commutative ring, with the four elementary
twiddle identities in `Roots`. Multiplying by cos − i sin gives the two
C temporaries. `split_sum` derives the even/odd decomposition of the direct
sum of x[j] times the j-th power of the twiddle. `dft` proves equality for
each output frequency. `reversal` and `normalized` show that the two fixed
bins and the i,N−i swaps give the reciprocal twiddle at every bin and the
inverse DFT sum scaled by 1/N. The proof does not quantify approximation
of π or trig functions. `test_image_math.c` exercises the DONUTS caller.

### 10. [Timer lifecycle](Timer.lean)

`indigo_timer.c` · scheduler, callback, reschedule, cancel, cancel-all,
`complete_timer_locked` and `free_timer_if_unused_locked`

`Step` projects a mutex-serialized action onto one timer allocation.
`Trace` admits arbitrary finite interleavings. Assume a working scheduler
mutex, thread-local callback identity, correct registry and device-list
links, valid reference slots, balanced waiters, and no counter overflow.
Rejected operations, pending reschedule and spurious wakes leave the
projected state unchanged. A started callback owns the running allocation
even before entering user code. The running phase ends when the worker
reacquires the lock. The cached worker_started flag may remain set after
completion. The model uses actual ownership for this distinction.

`lifecycle` relates queue membership to pending status and registry
membership to lifetime. Only the running worker can request requeue.
Asynchronous cancellation can leave that request set, and an external
synchronous cancellation can be followed by worker rescheduling.
`requeue` and `cancellation_sticks` show cancellation still wins.
A self-cancel detaches without waiting. Other synchronous callers register
a waiter before releasing the mutex, including each running timer in the
cancel-all snapshot. Completion clears links. `reclamation` shows freeing
can only occur on pending cancellation, creation failure, a completing
worker without waiters or the final waiter departure. Freed is absorbing.
This is a safety result. Scheduling fairness, callback termination, fork,
thread joining and arbitrary user code are outside the model. See
`test_timer.c`, including simultaneous cancellation and callback tests.

### 11. [Polar correction](Polar.lean)

`indigo_align.c` · `indigo_apply_polar_error`, `indigo_correct_polar_error`
and their `2` variants

Represent an angle by a cosine/sine pair with squared norm one. Negation
reverses sine. The first pair applies Z(v), X(v), Y(u), undoing them in
reverse order. `conjugate` rewrites the second pair's Rodrigues expression
as a change of basis to the zenith, X rotation and return. `clamp` proves
the shared latitude bound and idempotence. At ±89° and between, cosine
is positive, so v / cos(latitude) and its negative form the angle pair.
`first` and `second` prove squared norm preservation and both inverse
orders over exact Cartesian coordinates.

`spherical` uses the ordinary unit-sphere chart identity. `chart_interior`
spells out the horizontal normalization and elevation assumptions for
atan2 and hypot. At a pole the horizontal radius is zero and `pole`
makes longitude immaterial. The C conversion returns radius one and
assigns longitude zero at a pole. Inversion is stated on unit directions,
with no equality claim for raw angle representations or arbitrary radii.
See both inverse tests in `test_align_math.c`.

### 12. [Universal Kepler equation](Kepler.lean)

`indigocat/indigocat_orbit.c` · `indigocat_orbit_heliocentric` ·
[`indigocat_kepler.h`](../indigocat/indigocat_kepler.h) · `kepler_solve`

Use an exact complete ordered real field with q > 0, e ≥ 0,
α = (1−e)/q, T = k |dt| ≥ 0 and C(x) = x³ c₃(α x²). Products specify
division by positive denominators. `residual` is qx + eC(x) − T.
For x ≥ 0 the analytic inputs and derived results are as follows.

* For an ellipse, s = √α and s³C(x) = sx − sin(sx). The sine increment
  is at most the argument increment because cos ≤ 1.
* For a parabola, 6C(x) = x³.
* For a hyperbola, s = √(−α) and s³C(x) = sinh(sx) − sx. The sinh
  increment is at least the argument increment because cosh ≥ 1.

`ellipse`, `parabola` and `hyperbola` give zero at the origin and
monotonicity. `strict` uses q > 0 for strict increase. `linear` brackets
the root by 0 and T/q. `period` shows that centering the fmod remainder
changes the revolution count by at most one, retaining both half-period
endpoints. `period_target` then supplies s³T ≤ π, so `aphelion` gives
the tighter elliptic upper bound π/s. For a hyperbola the nonnegative
B = asinh(s³T/(e−1))/s satisfies (e−1)sinh(sB) = s³T. The remaining
scaled residual is sinh(sB) − sB ≥ 0 (`hyperbolic_bound`).
`initial` takes the smaller valid bound, reusing T/q for the parabola.
`root` proves existence by taking a supremum and excluding either strict
sign by one-sided continuity. Uniqueness holds on the entire nonnegative
axis. Real completeness, those continuity consequences, elementary function
identities and increment inequalities are explicit inputs to Lean.

**Computed enclosure.** The solver starts at a finite nonnegative high
with low = 0. A finite nonzero residual replaces one endpoint by x.
For a finite proposal with |step| < 1e−12 max(1,x), `tiny_exit` proves
that clamping the already rounded candidate to the new closed bracket
preserves any in-range value, including a rounded endpoint, and returns
an in-range value even if the bounds coincide. No midpoint jump occurs.
Other proposals must be finite and strictly interior. A rejected proposal
(including an unusable denominator) uses low + (high − low)/2.
`midpoint` assumes that the rounded half-width is between zero and the
full width, and that final addition rounds monotonically and fixes both
representable endpoints. The midpoint can round to an endpoint.

A **nonfinite residual** supplies no sign. The solver tries
low + (x − low)/2 and keeps both endpoints. `retry_safe` uses the actual
strict interior check to show that x decreases while the bracket stays
unchanged. If no such probe is obtained, `retry_failed` gives failure.
`computed_run` proves containment of the unsigned iterate after at most
100 updates under the midpoint assumptions, without any accuracy
assumption on residual signs. The model overapproximates the updates
through the last one and does not prove convergence. An unusable initial
target or bound, a failed retry or exhaustion without a stopping test
returns three NaNs through the existing void API. Zero elapsed time
bypasses iteration with x = 0. The sign of dt is restored after solving.

**Mathematical root.** Given a valid initial root bracket and agreement
of the finite signs with the strictly increasing exact residual, `shrink`
and `bounded` preserve the root too. A retry needs no upper-bound
hypothesis on x. An exact zero selects the unique root, and a narrow
bracket bounds the error by its width limit (1e−15 times max(1,x)).
A tiny correction by itself provides no such root error bound.

**Historical counterexample.** The old tiny-step exit subtracted the
step without checking the proposal. With q = 0.9, e = 0, perihelion JD 2451545,
JDE 2451572 and the other elements zero, a diagnostic of the original
prepare, Stumpff and solver code built with Clang -O2, also with contraction
disabled, found at iteration zero

```text
low = high = x = 0.5160629685
step = -6.1679056923619811e-17
x - step = 0.51606296850000011
```

This is one representable value above high. `historical_overshoot`
compares the observed old and clamped exits in units of 2⁻⁵³.
The repaired exit equals high. This discrepancy alone establishes no
material position error. The proof does not verify binary64 rounding,
the Stumpff approximations, libm, finite sign accuracy or spatial
coordinates. The audit requires the counterexample, the proposal and
retry guarantees and both run invariants. See `kepler_closed_bracket`,
`kepler_nonfinite_fallbacks`, `kepler_solver_round_trip`,
`parabolic_matches_barker` and the ephemeris comparisons in
[`test_indigocat_orbit.c`](../../indigo_test/unit/test_indigocat_orbit.c).

### 13. [Polynomial minimum](PolynomialMin.lean)

`indigo_polynomial_fit.c` · `indigo_polynomial_value`, `indigo_polynomial_min_x` · `PolynomialMin.correct`

[The API](../indigo/indigo_polynomial_fit.h) returns the leftmost global
minimum over the finite binary64 points of the closed interval. Values are
compared as exact polynomials in the supplied coefficients. Leading zero
terms are discarded. The effective degree limit is 32, covering all fits
produced here (degree at most 20), including Imager's degree-four U-curve.
The inputs must be finite, ordered, with positive count, readable
coefficients and positive absolute x tolerance. Invalid arguments and
unsupported degrees return NaN. Imager rejects nonfinite results before
computing a move.

**Partition proof.** A key is the rank of a representable coordinate.
`Ordered` maps keys monotonically to an exact ordered field. The model
includes the real interval between consecutive coordinates. The C search
orders finite IEEE bit patterns as unsigned integers, reversing negative
magnitudes and merging the two zeros. The model assumes this mapping
and exact comparisons of the polynomial and its scaled derivatives.

* Start with both endpoints. For degree d > 0 the highest level used
  is p⁽ᵈ⁻¹⁾/(d−1)!, a linear function. `Piece` means the current function
  is monotone on a whole interval or that its keys are adjacent.
  `Levels` supplies the derivatives in descending order, ending in p.
  The calculus hypothesis `Link` states that if the upper function has
  one weak sign throughout, the next is monotone. For real polynomials
  this follows by the mean value theorem, since the derivative of
  p⁽ᵏ⁻¹⁾/(k−1)! is k times p⁽ᵏ⁾/k!.
* On a monotone piece, endpoints of the same weak sign suffice to apply
  `Link` (`descend`). Opposite signs require a split. `bracket` proves
  integer bisection returns either an exact root or two adjacent keys,
  with the required signs on both outer pieces. Its termination measure
  is key distance. `half_bound` halves a power-of-two bound at each step,
  hence at most 64 iterations, even where subtracting doubles overflows.
* `refine_partition` retains old cuts and inserts only the new interior
  ones. If roots cluster inside one grid gap the algorithm need not
  separate them. There is no eligible point inside it. `partitioned`
  proves the invariant down to p. A constant or singleton needs only
  the lower endpoint in C.
* `endpoints` shows that one endpoint of each final piece precedes
  or matches every grid point there in value, breaking ties by lower
  key. `NoPlateau` is a separate hypothesis because `Ordered` allows
  repeated coordinates. After merging signed zeros, the C mapping gives
  strictly increasing coordinates for distinct finite ranks. Thus j < b
  yields a real interval of positive length. On a nonincreasing piece,
  equal values at these endpoints force the polynomial to be constant
  throughout that interval and hence everywhere. A singleton gives no
  such conclusion. `scanned` proves the strict-improvement scan, and
  `correct` combines these results for all keys in range.

**Numerical limits.** The binary64 search always refines sign changes
to exact roots or adjacent doubles, even if the absolute x tolerance
would allow stopping earlier. A representable real global minimizer
wins exactly. If no such point is representable, a different well can
win on the grid, even with arbitrarily small requested tolerance.
Neither the proof nor the API bounds distance to an unrepresentable
real minimizer in that case. No error estimate for polynomial fitting
or the separate `indigo_polynomial_value` function is implied.

**C correspondence.** The search uses Horner evaluation with signed
digits in base B = 2³⁰. Each binary64 number splits into at most three
digits after power-of-two alignment. This assumes ordinary IEEE storage
with the byte order of uint64_t and gradual underflow. Scaling derivatives
by 1/k! gives weights binomial(i,k). The largest through degree 32 is
601080390 < B. Four digit products and the incoming carry fit int64_t
(`carry_bound`), so truncating division by B leaves the next carry
bounded by 4B and a remainder of magnitude below B. The highest nonzero
digit determines the sign since all lower digits sum to less than its
place value in magnitude. The scan subtracts two expansions before
taking this sign. `span_bound` checks the per-step array offsets,
including zero padding and two carry positions. Each derivative of
degree j has at most j distinct real roots, so the two cut buffers
each need at most 2 + 2(1 + … + 31) = 994 entries.

Lean checks the search and these local integer bounds. The calculus
hypotheses, root count, bit mapping, coefficient splitting, digit
arithmetic equivalence, buffer usage and C correspondence are justified
by inspection. The [native tests](../../indigo_test/unit/test_polynomial_fit.c)
exercise these paths with a watchdog. The proof audit also requires the
historical counterexample, its repaired counterpart and the three
integer-bound theorems.

**Historical counterexample.** For p(x) = (x − 1)²(4x² − 50x + 161)
the second factor is positive since four times it is (4x − 25)² + 19.
Thus 1 is the unique global minimizer (`global_well`), while 6 strictly
minimizes p on [3, 9] (`other_well`). The former ternary search on [0, 9]
discarded 1 because p(3) = 188 > p(6) = 125. For 0 < tol ≤ 1,
`wrong_well` proves the loss even in exact arithmetic. `repaired_well`
applies the new theorem when the grid contains 1.

**Bounded C replay.** From the repository root with Python 3 and a C
compiler, the diagnostic below prints the former ternary probes for
comparison and invokes the current minimizer in a subprocess. Expect
3, 1, 0, 1, −10³⁰⁸, 1 + u twice and NaN twice, with no timeouts.
The former code lost the minimum to a false tie in 2⁵⁵ + x and to
infinite evaluations of 2¹⁰²³·x², overflowed the wide interval, rounded
away the adjacent high endpoint at tolerance u, and stalled on the
last three calls.

```python
import subprocess, tempfile
from pathlib import Path

with tempfile.TemporaryDirectory() as d:
    exe = Path(d) / "probe"
    subprocess.run(["cc", "-O2", "-ffp-contract=off", "-Iindigo_libs",
                    "indigo_libs/indigo_polynomial_fit.c", "-x", "c", "-",
                    "-lm", "-o", exe], text=True, check=True, input=r"""
#include <indigo/indigo_polynomial_fit.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
	if (argc < 5 || argc > 9) {
		return 1;
	}
	double c[5], l = atof(argv[1]), h = atof(argv[2]), t = atof(argv[3]);
	int n = argc - 4;
	for (int i = 0; i < n; i++) {
		c[i] = atof(argv[i + 4]);
	}
	if (h - l > t) {
		double a = l + (h - l) / 3, b = h - (h - l) / 3;
		printf("a=%a b=%a f(a)=%a f(b)=%a\n", a, b, indigo_polynomial_value(a, n, c), indigo_polynomial_value(b, n, c));
		fflush(stdout);
	}
	printf("x=%.17g\n", indigo_polynomial_min_x(n, c, l, h, t));
}
""")
    u = 2.0**-52
    for args in [
        (-10, 10, 1e-6, 9, -6, 1),
        (0, 9, 1e-5, 161, -372, 265, -58, 4),
        (0, 3, 0.125, 2**55, 1),
        (1, 4, 0.125, 0, 0, 2.0**1023),
        (-1e308, 1e308, 1, 0, 1),
        (1, 1+u, u, 0, -1),
        (1, 1+u, u/2, 0, -1),
        (1, 1+u, 0, 0, -1),
        (1, 1, -1, 0, -1),
    ]:
        print(args, flush=True)
        try:
            subprocess.run([exe, *map(str, args)], check=True, timeout=1)
        except subprocess.TimeoutExpired:
            print("timeout")
```
