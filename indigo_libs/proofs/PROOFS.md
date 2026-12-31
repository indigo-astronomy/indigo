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
Input, metadata and output allocations must be independent. The keyword
array ends at a zero type. Names contain 1–8 uppercase ASCII letters,
digits, underscores or hyphens. The converter reserves its structural
cards, axis lengths, scaling, row order and END. Typed strings double
apostrophes. `escaped` bounds each write, the terminator and the delimiters.
The formatter rejects nonfinite numbers, nonprintable text, negative
formatting results and cards longer than 80 bytes.

A `SIMPLE=T;` trailer contains semicolon-terminated fields with optional
space padding and slash comments. Quoted values can contain delimiters
and doubled quotes. Complex values have two decimal components. Legacy
bare tokens remain opaque. A trailing NUL run is allowed. Unrelated
trailers are ignored. `extension` proves cursor progress and the value
length bound given the parser guards. Parsing and libc are checked by
inspection and [native tests](../../indigo_test/unit/test_raw_to_fits.c).
The temporary header owns each successful growth. Its cleanup preserves
errno. The output reallocation is the last fallible step, so earlier
failures and a failed reallocation preserve the caller's pointer, bytes
and size. Fault injection checks each allocation and card position across
three header records. This does not claim general FITS conformance.

### 4. [Cell statistics](Cells.lean)

`indigo_raw_utils.c` · `star_cell` and `star_background` shared by
`indigo_find_stars_precise_threshold` and `indigo_find_stars_fast_threshold`

The cell list contains all converted luminances, with bounds given by the
min/max pass. Only values strictly below max_luminance enter the histogram.
Each increment contributes one count. The first bin with cumulative count
strictly greater than m/2 is the sorted upper middle (`crossing`).
`partial_bucket` tracks the counts contributed to a deviation bucket
by all source bins below a cursor. In absolute coordinates bins below
the cell minimum have zero count and subtracting the minimum from both
arguments leaves their distance unchanged. `histogram` proves both sorted
results together, including ties. The C scale factor 1.4826 follows the
integer MAD computation.

`fallback` classifies empty cells (both outputs zero), failed allocations
and insufficient unsaturated samples. The histogram path requires a
positive count **and** at least floor(cell size / 10) samples. Thus
`saturated` applies even to 1–9 pixels. No histogram is allocated for
these cells. The fallback uses all samples, including saturated pixels,
and accumulates squared differences from their mean in a second pass.
This avoids cancellation near a bright constant background. The sample
width limits the histogram to 65536 bins. Floating rounding is outside
the proof. [Direct cell and detector cases](../../indigo_test/unit/test_raw_numerics.c)
cover empty, mixed and saturated cells, both allocation failures and the
cutoffs at 9, 10, 19 and 20 pixels.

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
dropping the low byte.

`geometry` proves that positive dimensions satisfying
width ≤ INT_MAX / 3 / height give representable signed RGB indices and
room in size_t for both sample widths. Sampling requires a positive step
≤ INT_MAX / 2. The inner loop increments a size_t column and forms row
pointers only for visited rows. `partition` bounds the 64-bit products
and row endpoints for each worker. The end of one range starts the next,
so short images can have empty ranges without out-of-frame offsets.

Invalid geometry leaves Bayer outputs untouched. The JPEG preview checks
the library dimension limit and input size, and allocates one byte per
output component. Before swapping any pixels, the CCD caller checks
the signed pixel range and the payload size. `payload` proves that the
bytes plus the 8640-byte header and up to 2879 bytes of padding fit
both size_t and the signed long BLOB length. A required JPEG or JPEG AVI
frame must pass the geometry check and produce a nonempty JPEG within
the buffer. A failure alerts the selected consumers and skips file,
stream and client output. An optional preview failure still permits the
primary image. The [CCD cases](../../indigo_test/unit/test_ccd_dslr_raw.c)
exercise these paths including scratch allocation failure.
Callers must still supply the full buffers and metadata space. Assume
available C++ vector and worker resources. The stretch transfer function,
thread execution and JPEG codec are outside Lean. See
[test_image_math.c](../../indigo_test/unit/test_image_math.c) for both
widths, all patterns, exact guard boundaries and parallel thin images.

### 6. [GP guider buffer](Buffer.lean)

`indigo_gp_guider.c` · `cb_clear`, `cb_push`, `cb_at`, `cb_last`,
`cb_second_last`

At capacity 8192, `clear_valid` resets the cursors. `push_valid`, `older`
and `last_zero` give the logical sequence after inserting a zeroed record.
All older records remain in order except the single oldest record evicted
on a full push. Modulo arithmetic covers wraparound. Reading requires
0 ≤ n < size. For the last two accessors this requires size ≥ 1 and ≥ 2
respectively. `address` also covers the write cursor at size.
`reset` models the only clear site, immediately followed by a push.
Creation also runs that reset. Under serialized access, all frame,
timestamp and control writers therefore have a last slot. The two
progress calculations and dark-frame inference require size > 10.
`update_gp` returns early below two records and iterates through size−2,
omitting the last slot. `gp_result` reads the previous control only above
one record. `update` proves the resulting accessor bounds. Subsequent
writes use the same physical slot. [The direct test](../../indigo_test/unit/test_gp_guider_alloc.c)
checks empty and short histories, zeroed records, eviction, ordered reads
over repeated wraps and public reset.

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
format, initial allocations and caller-provided star list.

`lookup` also proves that ((coordinate + 1) × 12 − 1) / length selects
the interval containing that pixel when both cell boundaries round down.
Both scans and the fast evaluation pass use this inverse. Rounding down
coordinate × 12 / length instead can select the previous, brighter cell.

Threshold factors must be finite and nonnegative. Strict comparisons with
double cutoffs preserve integer decisions for nonnegative representable
cutoffs. A local spread contribution above 65535 can reject every sample
before multiplication overflows. A zero spread leaves the local background
unchanged. [Numerical cases](../../indigo_test/unit/test_raw_numerics.c)
bracket the exact neighbor threshold and include DBL_MAX and invalid factors.

The [detector tests](../../indigo_test/unit/test_star_detection.c) use a
3×3 source with shoulders s and central excess 2s on a flat 15×15 window.
The border has zero spread, giving digest luminance 10s(1−9/225) after
subtracting the window mean. Symmetry fixes the centroid at pixel center.
The tolerances of 1e−8 ADU and 1e−10 pixel cover subtraction and moment
rounding, including s = 1 on a 65000 background. Separate tests check
saturation, clipping, flat images and a Gaussian across uneven grid
boundaries. These are fixture bounds. No general photometric accuracy or
completeness guarantee follows from the index proof.

### 8. [Resist switch](Resist.lean)

`indigo_raw_utils.c` · `indigo_guider_resist_switch_push` and
`indigo_guider_resist_switch_response`

For a zero-initialized history and side, `history` and `invariant` preserve
the ten-entry sliding window bound and side in {−1,0,1}. Use exact rational
samples, nonnegative min_move and gain in [0,1]. An empty history or
subminimum drift returns zero. `count_votes` subtracts negative from
positive strict votes. Ordinary side changes require three net votes
and a strictly larger magnitude of the newest triple sum than of the
oldest. The triples coincide at length three. Equality with min_move
casts no vote but permits correction. A positive fast threshold must be
strictly exceeded, with eligible drift opposite an established side.
`immediate` proves this bypasses both votes and trend for every nonempty
length, including |drift| = min_move > fast threshold > 0. Older
entries become zero and up to three final entries become
the drift. Zero disables the override. `direction` proves that a nonzero
correction acts against the drift on the selected side.

`trend_signs` rewrites |new| > |old| as matching nonzero signs of
new − old and new + old. C builds each sign from a six-component
floating expansion. TwoSum returns a rounded sum and its exact residual.
Growing a nonoverlapping expansion from low to high and dropping zeros
leaves the sign in the highest surviving component. This assumes ordinary
binary64 round-to-nearest, gradual underflow, no reassociation or excess
precision, and finite pixel drifts small enough to avoid intermediate
overflow. The guarantee concerns the supplied binary64 values. It cannot
recover information lost before the call. Lean assumes the expansion signs
are exact. [Native tests](../../indigo_test/unit/test_raw_numerics.c) cover
ties in both directions, cancellation, a one-ulp input change, short and
full histories, sliding, reset, gains and strict threshold boundaries.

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

[Direct tests](../../indigo_test/unit/test_raw_numerics.c) compare both
directions to a compensated DFT with reduced phase and long double math
(which may have binary64 precision). All bins through N = 256 and seven
bins at each larger power of two through 65536 are checked. Every sample
is checked on the round trip, and a strided recursion checks untouched
slots. Signal scales span 2⁻⁵⁰⁰ to 2⁵⁰⁰ with impulses, complex sequences
and nearly cancelling alternating terms.

Use absolute tolerance 16 ε log₂(N) times the input component scale,
multiplied by N for the unnormalized forward transform or by two for a
round trip. Here ε = DBL_EPSILON. Each stage adds bounded-angle twiddle
rounding, two products and additions per component. The factor 16 allows
several ulps for phase, libm and reference error per stage. The forward
scale covers coherent addition and remains meaningful at zero bins.
This is an empirical budget for normal, finite intermediates. It does
not certify every size, signal, compiler or libm.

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

`wait_acyclic` proves that adding a directed wait edge preserves
acyclicity when the target cannot reach the caller, including a zero-step
path. A node is a callback or its shared callback mutex. Each callback
holds that mutex throughout user code and has at most one active wait.
The scheduler lock serializes the chain scan, insertion and removal.
A completed target ends the chain. For cancel-all the edges are considered
one at a time, while the snapshot pins all selected allocations.
`deferred` covers dropping the pin when a cycle prevents waiting.
Cancellation still suppresses requeue. A cyclic sync call returns false,
and cancel-all skips that wait. Such targets may still execute.
An external caller without callback locks waits for the selected running
callbacks only. The snapshot excludes already detached callbacks and
timers added later. Before freeing shared state, stop new submissions
and separately ensure any detached callbacks have completed.

The [watchdog tests](../../indigo_test/unit/test_timer.c) exercise a
three-callback cycle after rescheduling, same-mutex cancellation through
both APIs and a low-priority task behind a finite higher-priority burst.
Progress requires eventual worker scheduling and lock acquisition,
terminating callbacks and no hidden lock, queue, join or other user
dependencies. Endless higher-priority arrivals may starve a queued task.
Lean does not verify the C list traversal, OS fairness or thread lifecycle.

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
[The direction tests](../../indigo_test/unit/test_align_math.c)
compare both operations and both inverse orders in Cartesian space.
They use independent plane rotations, conjugating the zenith rotation
by the clamped latitude, and direct chord differences instead of acos.
Inputs include both exact poles, offsets down to 2⁻⁵² radians and each
neighbor of both clamp limits. Empirical tolerances are 4e−15 for chord
error and 1e−15 for unit norm, allowing several binary64 rounding steps
in a small sequence of rotations. Longitude recovery at a pole is excluded.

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
