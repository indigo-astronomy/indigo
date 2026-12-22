# Design: plan comets and asteroids from orbital elements

Ticket 9f82cc08-2288-469d-a5a7-28652d925844, branch `moving_targets`.

All citations are `file:line` on the `moving_targets` checkout at the time of writing.

## 1. Summary

- **libindigocat** gets one new source file, `indigocat_orbit.c`, with header
  `indigo/indigocat/indigocat_orbit.h`: MPC one-line parser (MPCORB and CometEls.txt),
  conversion of mean-anomaly elements to perihelion elements, a two-body propagator
  with universal variables (all eccentricities), and astrometric J2000 RA/Dec with
  light time, optional topocentric parallax and on-sky rates.
- `indigocat_earth.c` gets one new exported function that returns the Earth's
  heliocentric position as a J2000 equatorial vector. The existing
  `indigocat_earth_heliocentric_coords()` is not changed (see 3.2).
- The scheduler gets one new header key, `@orbit`. It is exclusive with `@target` and
  `@motion` and sets `has_target`. The header stores the prepared orbit. The scheduler
  does no orbit math itself.
- Sky: the Earth vectors are sampled once per grid (hourly on the 48 h grid, every 3 h on
  the look-ahead grid). This happens only when at least one task has `@orbit`. The
  target position is computed at the same samples and interpolated linearly in
  between, as the Moon already is. Fixed `@target` tasks run the old code unchanged.
- Run start: `scheduler_task.ra/dec` holds the topocentric astrometric J2000 position
  at the moment the wrapper is built. `ra_rate/dec_rate/rate_unit` hold its on-sky
  rates in arcsec/h, so existing bodies that call `set_object_motion()` work unchanged.

## 2. Ground truth from the code

| What | Where | Consequence |
|---|---|---|
| The target grid uses one fixed J2000 position, precessed to the equinox of `sky->start` | `indigo_agent_scheduler_sky.c:142-162` | Add an orbit branch. The fixed branch stays byte-for-byte as it is |
| Reachability uses the culminations of a fixed Dec | `indigo_agent_scheduler_sky.c:232-270` | New function for orbit tasks. The existing one stays |
| The look-ahead count uses a fixed RA/Dec | `indigo_agent_scheduler_sky.c:591-628` | Orbit branch inside the function. The signature stays |
| `transit_altitude` is a scalar used for relative altitude | `indigo_agent_scheduler_plan.c:75-76, 101, 106` | For orbit tasks it holds the maximum culmination over the grid samples, see 5.3 |
| Sun and Moon are sampled every `SOLAR_SYSTEM_STEP` = 12 points (1 h) and interpolated | `indigo_agent_scheduler_sky.c:65, 83-129` | The orbit samples use the same cadence idea, with their own constants |
| Look-ahead solar step is 3 h | `indigo_agent_scheduler_sky.c:560` | The orbit look-ahead samples are also 3 h |
| Sky, look-ahead and every target are rebuilt hourly or when the site changes | `indigo_agent_scheduler_exec.c:939-955` | Earth samples are built here when needed |
| Per-task sky data and the look-ahead count are built here; reachability is computed after | `indigo_agent_scheduler_commands.c:43-53, 68-85` | Orbit hooks go here |
| The wrapper gets the header's `ra/dec` and `@motion` | `indigo_agent_scheduler_exec.c:817-820`, `indigo_agent_scheduler_script.h:47-62`, `indigo_agent_scheduler_script.c:201-208` | Orbit tasks fill `scheduler_script_task` from indigocat |
| Header line limit is 255 bytes, and the value has its leading blanks stripped | `indigo_agent_scheduler_header.c:36, 606-668` | The MPC parser must be token-based, see 3.5. MPCORB is 202 columns, so `// @orbit ` plus 202 = 212 bytes fits |
| `@motion requires @target`, and an astronomical twilight default is applied when `has_target` is set | `indigo_agent_scheduler_header.c:685-698` | `@orbit` sets `has_target` and inherits the twilight default. An exclusivity check is added before the `@motion` check |
| Unreachable tasks are excluded from selection and turn `AGENT_SCHEDULER_TASKS` Alert | `indigo_agent_scheduler_select.c:99, 317, 381`, `indigo_agent_scheduler_task.c:62` | Relevant to orbit reachability, see Q3 |
| libindigocat builds every `*.c` by wildcard | `indigo_libs/indigocat/Makefile:3` | No Makefile change |
| On Windows indigocat is compiled into `indigo.vcxproj`. `indigo.def` lists no indigocat symbols; exports use `INDIGO_EXTERN` dllexport | `indigo_libs/indigo.vcxproj:206-209, 344`, `.filters:298, 660-669` | Add ClCompile and ClInclude entries. No `.def` change |
| Scheduler unit tests already link `-lindigocat` | `indigo_test/Makefile:601-605`, `indigo_drivers/agent_scheduler/Makefile.inc` | No link change for the scheduler tests |

## 3. indigocat

### 3.1 Frames (verified in the source)

`indigocat_earth_heliocentric_coords()` (`indigocat_earth.c`) behaves as follows:

- **Series:** it evaluates **VSOP87B**, heliocentric, referred to the ecliptic and
  equinox **J2000** (dynamical).
  - Proof: the first L1 term is `6283.07584999140` (`indigocat_earth.c:677`). VSOP87D,
    which is of date, would have 6283.31966747 there, including 0.2438 rad per
    millennium of general precession. B1[0] = `0.00227777722` (`:1446`) is the J2000
    ecliptic's tilt term, which VSOP87D does not have.
  - The term counts (623/379/144/…) are those of the full VSOP87B Earth file.
- **Time argument:** the time is `t = (JD - 2451545) / 365250`, so the argument is
  **JDE (TT/TDB)**. The existing callers pass UT; the Sun is still within its 30"
  test tolerance.
- **Two post-steps** (`indigocat_earth.c:2726-2731`):
  - `B` is negated: `position->B = RAD2DEG * position->B * -1.0`.
  - Meeus' VSOP→FK5 correction is applied (`indigocat_vsop87.c`, ΔL ≈ −0.09",
    ΔB ≈ ±0.04"). That correction is meant for VSOP87D of date.
- **B sign:** in VSOP87B the latitude needs no sign change. In 2026 the J2000-ecliptic
  latitude of the Earth reaches about ±12.7" (B1 × t = 0.002278 × 0.027 rad). The
  negation therefore puts the Earth about 25" × 1 AU ≈ 18 000 km out of plane.
  - For a body at 1 AU that is up to about 25". For a close NEO it is much more.
  - `indigocat_sun_geometric_coords()` negates `B` again (`indigocat_sun.c:29-35`), so
    the Sun's geocentric latitude has the wrong sign too. It stays inside the 30" test
    tolerance.

**Decision:**

- The orbit code does **not** use `indigocat_earth_heliocentric_coords()`.
- A new function in `indigocat_earth.c` evaluates the same static VSOP87B tables and
  returns them unchanged: B unnegated, no FK5 step. It then rotates the ecliptic J2000
  vector to the equatorial J2000 frame by ε0 = 84381.448" (23.4392911°). These are the
  same constants as `indigocat_heliocentric_to_cartesian_coords()`
  (`indigocat_transform.c:32-33`).
- The shared series evaluation becomes a static helper. The existing function calls it
  with the same arithmetic in the same order, so its results stay bit-identical. The
  `moon_sun_and_nutation_match_captured_values_bit_for_bit` test in
  `test_indigocat_corrections.c` guards this.
- The suspected `B` sign defect of the existing function and of the Sun is **out of
  scope**: changing it would break the bit-for-bit Sun reference. The reviewer or
  implementer records it as a finding or reservation. The new Earth unit test (7.1 T1)
  settles which sign is right against Horizons.

**Element frame:**

- MPC and Horizons elements refer to the J2000 ecliptic and equinox (ICRF-based,
  ε0 = 84381.448"), heliocentric and osculating. Elements are rotated with the same ε0,
  so Earth and body share one frame.
- The residual between the VSOP87 dynamical frame and ICRF is ≤ 0.1"; it is ignored.

**Corrections:**

- The output is the **astrometric J2000** position: light time applied; no aberration,
  no gravitational deflection, no nutation. This is the same kind of coordinate as a
  catalog `@target`. Horizons quantity 1, "Astrometric RA & DEC", is the same quantity.
- The scheduler then precesses it with `indigo_j2k_to_eq()` exactly as for fixed
  targets. The mount agent does its own J2000→JNow at the slew.

**Time:**

- API inputs are JD in **UT**, as for the existing `*_equatorial_coords()` functions.
- Internally the code converts with `indigocat_jd_to_jde()`
  (`indigocat_dynamical_time.c`, ΔT held at the last observed value).
- Element epochs and perihelion times are TT, which is the MPC convention.

### 3.2 New files and functions

New files:

- `indigo_libs/indigocat/indigocat_orbit.c`
- `indigo_libs/indigo/indigocat/indigocat_orbit.h`

The header uses the same `INDIGO_EXTERN` block as `indigocat_solar_system.h`, includes
`<stdbool.h>` and `indigocat_transform.h`, and uses `extern "C"`. The Earth function is
declared in `indigocat_solar_system.h` next to `indigocat_earth_heliocentric_coords()`.

```c
typedef struct {
	char designation[16];      // as found in the MPC line (packed or readable), informative only
	double q;                  // perihelion distance, AU
	double e;                  // eccentricity, 0 <= e
	double i, node, peri;      // inclination, longitude of the ascending node, argument of perihelion; degrees, J2000 ecliptic and equinox
	double tp;                 // time of perihelion passage, JDE (TT)
	double epoch;              // osculation epoch, JDE (TT), 0 when the source has none
} indigocat_orbit_elements_s;

typedef struct {
	indigocat_orbit_elements_s elements;
	double p[3], q[3];         // unit vectors to perihelion and 90 deg ahead in the orbit plane, J2000 equatorial
	double alpha;              // 1 / a = (1 - e) / q, 1/AU (0 parabolic, < 0 hyperbolic)
	double vp;                 // speed at perihelion, AU/day
	double period;             // days, 0 for e >= 1
} indigocat_orbit_s;

typedef struct {
	double latitude, longitude, elevation;   // geodetic degrees, east longitude degrees, metres
} indigocat_observer_s;

typedef struct {
	double ra, dec;            // astrometric J2000, degrees (as equatorial_coords_s)
	double distance;           // observer to body at the light-time corrected time, AU
	double r;                  // Sun to body, AU
	double ra_rate, dec_rate;  // dRA*cos(dec) and dDec, arcsec/hour; set only by indigocat_orbit_motion()
} indigocat_orbit_position_s;

/* JD of a calendar date (Gregorian after 1582-10-15), day with fraction; Meeus 7.1 */
INDIGO_EXTERN double indigocat_calendar_to_jd(int year, int month, double day);

/* One line of MPCORB.DAT or of CometEls.txt, with or without leading blanks; false when it is neither */
INDIGO_EXTERN bool indigocat_orbit_parse_mpc(const char *line, indigocat_orbit_elements_s *elements);

/* Elliptic elements with mean anomaly m (degrees) at epoch (JDE) and semi-major axis a (AU) to perihelion form; false unless 0 <= e < 1 and a > 0 */
INDIGO_EXTERN bool indigocat_orbit_from_mean_anomaly(double a, double e, double i, double node, double peri, double m, double epoch, indigocat_orbit_elements_s *elements);

/* Validates (q > 0, 0 <= e < 100, 0 <= i <= 180, finite values) and precomputes the orbit; false on invalid elements */
INDIGO_EXTERN bool indigocat_orbit_prepare(const indigocat_orbit_elements_s *elements, indigocat_orbit_s *orbit);

/* Heliocentric position, J2000 equatorial, AU, at jde (TT) */
INDIGO_EXTERN void indigocat_orbit_heliocentric(const indigocat_orbit_s *orbit, double jde, cartesian_coords_s *position);

/* Heliocentric Earth from VSOP87B as published, J2000 equatorial, AU, at jde (TT) */
INDIGO_EXTERN void indigocat_earth_heliocentric_j2000(double jde, cartesian_coords_s *position);

/* Geocentric position of an observer, J2000 equatorial (precession of the vector ignored), AU, at jd (UT) */
INDIGO_EXTERN void indigocat_observer_geocentric(const indigocat_observer_s *observer, double jd, cartesian_coords_s *position);

/* Astrometric J2000 position at jd (UT). earth: indigocat_earth_heliocentric_j2000(indigocat_jd_to_jde(jd)) precomputed by the caller, or NULL to compute it.
   observer: geocentric observer vector from indigocat_observer_geocentric(), or NULL for the geocentric position. ra_rate and dec_rate are set to 0. */
INDIGO_EXTERN void indigocat_orbit_astrometric(const indigocat_orbit_s *orbit, double jd, const cartesian_coords_s *earth, const cartesian_coords_s *observer, indigocat_orbit_position_s *position);

/* indigocat_orbit_astrometric() with its own Earth and, when observer is not NULL, topocentric, plus the on-sky rates by central difference over +-300 s */
INDIGO_EXTERN void indigocat_orbit_motion(const indigocat_orbit_s *orbit, double jd, const indigocat_observer_s *observer, indigocat_orbit_position_s *position);
```

Notes:

- **Why the Earth is passed in:** Earth (13 µs) costs 50× the Kepler step (0.23 µs).
  A caller that evaluates many bodies or many times shares Earth samples; the scheduler
  does that (see 5.1). `NULL` keeps the simple use simple for Ain Imager or the mount
  agent.
- **Observer:**
  - GMST comes from Meeus 12.4 inside indigocat. indigocat does not link libindigo, so
    `indigo_lst()` is not available. The equation of the equinoxes (≤ 1.2 s) is
    ignored.
  - Geodetic to geocentric conversion uses the Meeus chapter 11 terms (WGS84 flattening).
  - The vector is not precessed from the equator of date to J2000. The error is
    ≤ 0.4 % of the parallax, about 0.03" at 0.01 AU.
- **No magnitude parameters (H, G, comet M1/K1):** the parser skips them. They are out
  of scope because no constraint uses brightness.
- **Return types:** `bool` returns with `<stdbool.h>` are an addition. No existing
  signature changes.

### 3.3 Two-body solver

- **Constants:** μ = k², with k = 0.01720209895 (Gaussian; AU, day). c = 173.1446327 AU/day.
- **State at perihelion:** r0 = q·p̂, v0 = vp·q̂, vp = √(μ(1+e)/q), α = (1−e)/q.
- **p̂ and q̂:** built from (node, i, peri) in the J2000 ecliptic, then rotated by ε0.
  `indigocat_orbit_prepare()` computes them once, so a propagation does no trig on the
  angles.
- **Propagation over Δt = jde − tp:**
  - For e < 1, Δt is first reduced modulo the period, keeping the sign, so many
    revolutions do not lose precision.
  - The universal Kepler equation is solved with Stumpff functions c2(z), c3(z),
    z = αχ², using Laguerre–Conway iteration:
    `√μ·Δt = r0·χ·(1 − z·c3)·… ` (Danby/Goodyear form with σ0 = 0 because r0 ⊥ v0).
  - **Near-parabolic case:** for |z| < 1e-3, c2 and c3 come from their power series
    (6 terms), which avoids the cancellation in (1 − cos√z)/z near e = 1.
  - Initial guess χ0 = √μ·Δt/q, clamped for the hyperbolic case.
  - Convergence: |Δχ| < 1e-12·max(1,|χ|), at most 50 iterations. The last iterate is
    used if the limit is reached. The tests prove convergence over the test domain.
- **Position:** f = 1 − χ²c2/r0, g = Δt − χ³c3/√μ, then r = f·r0 + g·v0. Only the
  position is needed (rates come from differences).
- **Light time:**
  - Iteration: τ0 = 0, then τ_{k+1} = |r_body(jde − τ_k) − R_earth(jde) − ρ_obs|/c.
  - Two iterations, three body evaluations in total. The residual is < 1e-9 d for
    Δ < 10 AU.
  - The Earth is evaluated once at jde. Horizons' astrometric convention evaluates the
    observer at t.
- **Elliptic elements given with a mean anomaly:** q = a(1−e), n = k/a^1.5 rad/day,
  tp = epoch − M/n, with M normalised to (−180°, 180°] so that tp is the perihelion
  nearest the epoch. The MPC's own n is not used, to stay self-consistent with a.

### 3.4 Parallax and rates

- **Topocentric:** subtract the observer vector before RA/Dec. The effect is
  8.8"/Δ[AU]: 0.2° at 0.01 AU, 15" at 0.6 AU.
- **Rates in `indigocat_orbit_motion()`:**
  - Positions at jd−300 s, jd and jd+300 s, each with its own Earth (3 × 13 µs) and its
    own observer (rotating with the LST), so diurnal parallax motion is included.
  - Rates: dRA·cos(dec) and dDec in arcsec/hour, unwrapping RA across 0/360. This is
    the Horizons `dRA*cosD`, `d(DEC)/dt` convention, which `@motion` already uses.

### 3.5 MPC parser

The value reaches the scheduler with its leading blanks stripped
(`indigo_agent_scheduler_header.c:666`), and non-periodic comet lines start with 4
blanks. A strictly column-based parser would therefore fail. The parser is **token
based with anchors** and accepts the line both as in the file and with leading or
trailing blanks removed.

- **MPCORB.DAT** (MPC "Export Format": designation; H; G; packed epoch; M; peri; node;
  incl; e; n; a; …):
  - **Anchor:** the first token that matches a packed date: `[I-L]` century (18–21),
    two digits, month `[1-9A-C]`, day `[1-9A-V]`. Epoch 0h TT.
  - The 7 tokens after the anchor are M, peri, node, incl, e, n, a; n is read and
    ignored.
  - H and G before it are optional, because they are blank for some objects.
  - The first token is the designation.
- **CometEls.txt** (designation; perihelion year, month, day.dddd; q; e; peri; node;
  incl; epoch YYYYMMDD; H; G; name; reference):
  - **Anchor:** the first token that is a 4-digit year (1000–2999), followed by a 1–2
    digit month (1–12) and a day token with a decimal point.
  - Then 5 numbers: q, e, peri, node, incl.
  - Then an optional 8-digit epoch. When the next token is not 8 digits, the epoch is 0.
  - The tokens before the year are joined as the designation.
- Format detection: try MPCORB first (the packed-epoch anchor must come before any
  4-digit year), then CometEls.
- Every number goes through `strtod` with a full-token check. Exponents and non-finite
  values are rejected.
- An MPCORB line gives e < 1 and passes through `indigocat_orbit_from_mean_anomaly()`.
  A comet line gives the perihelion form directly.

## 4. Scheduler header: `@orbit`

### 4.1 Syntax

`@orbit` accepts exactly one of three value forms, detected by the first token:

```
// @orbit <one MPCORB.DAT or CometEls.txt line, pasted as is>
// @orbit q <AU> e <ecc> i <deg> node <deg> peri <deg> T <date> [epoch <date>]
// @orbit a <AU> e <ecc> i <deg> node <deg> peri <deg> M <deg> epoch <date>
```

- **Form detection:** the explicit forms start with the keyword `q` or `a`
  (case-insensitive). Anything else is passed to `indigocat_orbit_parse_mpc()`.
- **Explicit forms:**
  - Keyword–value pairs, in any order, each at most once. All keywords of the form are
    required except `epoch` in the `q` form.
  - Values go through the existing `parse_number()`, so they are plain decimal.
  - A `<date>` is `YYYY-MM-DD.ddddd` in TT, converted with
    `indigocat_calendar_to_jd()`, or a plain JD number of at least 2000000.
  - The `a` form calls `indigocat_orbit_from_mean_anomaly()`.
- **Preparation:** in every form the result goes through `indigocat_orbit_prepare()`,
  which rejects invalid elements.
- **Header struct** (`indigo_agent_scheduler_header.h`): add `bool has_orbit;` and
  `indigocat_orbit_s orbit;` (POD, about 170 bytes), and include
  `<indigo/indigocat/indigocat_orbit.h>`.
  - `set_defaults()` clears them with `memset`.
  - `header->ra/dec` stay 0 for an orbit task. No code reads them when `has_orbit` is
    set (see 5 and 6).
- **New key:** `KEY_ORBIT 0x2000000` is added to `keys[]`. It is **not** in
  `HOOK_REJECTED_KEYS`, because `@target` is allowed for hooks too.
- **`parse_value()` case:** on success it sets `has_orbit = true` and
  `has_target = true`, so `point_ok()`, `needs_sky()`, the `@altitude/@airmass/@ha/
  @moon/@illumination` dependency check (`header.c:678`) and the default
  `@twilight astronomical` (`header.c:697`) apply unchanged.

### 4.2 Errors, in the existing style

- **Malformed value:** `line <n>: @orbit: expected an MPC one-line orbit (MPCORB.DAT or
  CometEls.txt) or 'q AU e ecc i deg node deg peri deg T date [epoch date]' or 'a AU e
  ecc i deg node deg peri deg M deg epoch date' with dates YYYY-MM-DD.ddd TT or JD`.
  The same message covers elements that `indigocat_orbit_prepare()` rejects.
- **Exclusivity:** checked after the key loop, before the `@motion requires @target`
  check (`header.c:686`):
  - `@orbit and @target are exclusive`
  - `@orbit and @motion are exclusive: the scheduler computes the motion from the orbit`
    (owner decision Q1)
- The 255-byte header line limit stays. The longest legal value is a 202-column MPCORB
  line, which fits.

## 5. Scheduler sky

### 5.1 Earth samples, built only when needed

Additions to `indigo_agent_scheduler_sky.h`:

```c
#define SCHEDULER_ORBIT_STEP					12	// grid points per orbit sample on the sky grid (1 h)
#define SCHEDULER_ORBIT_SAMPLES				((SCHEDULER_GRID_POINTS - 1) / SCHEDULER_ORBIT_STEP + 1)	// 49
#define SCHEDULER_LOOKAHEAD_ORBIT_STEP	6		// lookahead points per orbit sample (3 h)
#define SCHEDULER_LOOKAHEAD_ORBIT_SAMPLES	((SCHEDULER_LOOKAHEAD_POINTS - 2) / SCHEDULER_LOOKAHEAD_ORBIT_STEP + 2)	// 486, the last sample at or after the last point
```

- `scheduler_sky_grid` gets `bool earth_valid; double earth[SCHEDULER_ORBIT_SAMPLES][3];`
  (+1.2 KB).
- `scheduler_lookahead_grid` gets the same with `SCHEDULER_LOOKAHEAD_ORBIT_SAMPLES`
  (+11.7 KB).
- Both exist once, in `PRIVATE_DATA`.
- `indigo_scheduler_sky_build()` and `indigo_scheduler_lookahead_build()` set
  `earth_valid = false`. No Earth work happens in them, so the cost without orbit tasks
  is zero.
- New functions `indigo_scheduler_sky_earth_build(scheduler_sky_grid *)` and
  `indigo_scheduler_lookahead_earth_build(scheduler_lookahead_grid *)`:
  - Sample s lies at `start + s·STEP·grid_step`.
  - Each sample is `indigocat_earth_heliocentric_j2000(indigocat_jd_to_jde(UT2JD(t)))`.
  - Each sets `earth_valid = true`.
- Callers:
  - `indigo_agent_scheduler_commands.c`: a new static `ensure_orbit_earth(device)`
    builds whichever of the two is not valid while the site is known.
  - `build_sky_data()` (`commands.c:68`) calls it before the target build of a task
    with `has_orbit`.
  - The hourly rebuild loop (`exec.c:945-951`) reaches the same call through
    `build_target()`.
  - A task with `@orbit` added later between rebuilds also reaches it.

### 5.2 Target grid (`indigo_scheduler_target_build`, `sky.c:142`)

- The function starts with `if (header->has_orbit) { orbit_target_build(sky, header,
  target); return; }`. The rest of the function is untouched.
- **Without Earth samples:** if `!sky->earth_valid`, the target grid is invalid. That
  is the same outcome as an unknown site: "site coordinates unknown".
- **Per sample s:**
  - `indigocat_orbit_astrometric(&header->orbit, UT2JD(t_s), &earth[s], NULL, &p)`,
    geocentric (see Q2).
  - Then `indigo_j2k_to_eq(indigo_eq_of_date(UT2JD(sky->start)), …)`, with the same
    equinox as the fixed path.
- **Per point i:** RA and Dec are interpolated linearly between samples ⌊i/12⌋ and
  ⌊i/12⌋+1 with the existing `interpolate_ra()`. Altitude, hour angle and Moon
  separation are computed exactly as in the fixed loop.
- **Accuracy of the interpolation:** the deviation from linear motion over 1 h is about
  ½·(angular acceleration)·(30 min)².
  - It is below 0.1" for any main-belt asteroid or comet beyond 0.2 AU.
  - It is still below 1' for a 0.01 AU NEO.
  - Planning limits are in degrees.
- **Why samples and not every point:** every point would need 577 light-time solves
  per task instead of 49. With the Earth interpolated the gain is about 0.4 ms per task
  and no accuracy that matters. Sampling also mirrors how the Moon is treated, at
  `sky.c:102-129`.

### 5.3 `transit_altitude`

- For an orbit task: `max over samples of (90 − |latitude − dec_s|)`, the best upper
  culmination within the 48 h grid.
- `plan.c` keeps reading one scalar, so the plan code and the fixed path are unchanged.
- Within 48 h a comet's Dec changes by about 1–2°, so the relative-altitude score (a
  soft term, clamped at 100) changes by at most a few percent.
- A per-point array would add 4.6 KB to every task's sky data, fixed ones included, for
  no planning benefit. It was rejected.

### 5.4 Look-ahead count (`indigo_scheduler_lookahead_count`, `sky.c:591`)

- The signature stays.
- New branch: `if (header->has_orbit)`:
  - Return −1 unless `grid->earth_valid`.
  - The backward loop over k (`sky.c:604`) keeps a two-sample window: samples
    ⌊k/6⌋ and ⌊k/6⌋+1, computed when k crosses a sample boundary. No array is needed.
  - RA and Dec are interpolated per point. Altitude, HA and separation use the same
    formulas as the fixed branch, and the same `point_ok()` is called.
- The night counting after `next_bad` is shared.
- The fixed branch is untouched.

### 5.5 Reachability

- New function:

  ```c
  scheduler_reachability indigo_scheduler_orbit_reachability(const scheduler_lookahead_grid *grid, const scheduler_sky_grid *sky, const scheduler_header *header, char *reason, size_t size);
  ```

- It computes the culmination extremes over the look-ahead samples (default 30
  nights, at most 60):
  - upper = max(90 − |φ − δ_s|)
  - lower = min(|φ + δ_s| − 90)
- It then applies the same verdicts as the existing function. That tail
  (`sky.c:248-268`) is factored out into a static helper, which the existing function
  also calls with its own upper and lower. The arithmetic and messages of the fixed
  case do not change.
- The orbit messages add the span, for example `culminates at most at 12.3° in the next
  30 nights, below the task's @altitude 20°` and `stays below the horizon in the next
  30 nights`.
- **Returns `SCHEDULER_REACHABLE`** (unknown) when the look-ahead grid or its Earth
  samples are not valid.
- `update_reachability()` (`commands.c:43`) dispatches on `task->header.has_orbit`.
  For an orbit task it first calls `ensure_orbit_earth()`.

### 5.6 Fixed tasks stay bit-identical

- Every change is either a new function or an `if (header->has_orbit)` branch placed
  before the unchanged code. The only shared refactor is the reachability tail (5.5);
  the existing reachability tests cover it.
- Earth samples are built only when `has_orbit` occurs, and no fixed-target code reads
  them.
- The existing unit tests stay unchanged and must pass: `points_match_reference`,
  `test_agent_scheduler_plan_differential` against `test_agent_scheduler_plan_reference.h`,
  and the sky and reachability tests.
- A new test builds a fixed target with `earth_valid` false and with it true, and
  `memcmp`s the two target grids.

### 5.7 Cost

Measured numbers: Earth 13 µs, Kepler with rotation 0.23 µs, alt/az 0.18 µs,
`j2k_to_eq` 0.05 µs.

| Item | When | Cost |
|---|---|---|
| Earth samples, sky grid | hourly rebuild, only with ≥ 1 orbit task, shared | 49 × 13 µs ≈ 0.64 ms |
| Earth samples, look-ahead | hourly rebuild, only with ≥ 1 orbit task, shared | ≤ 486 × 13 µs ≈ 6.3 ms at 60 nights; 3.2 ms at the default 30 |
| Orbit target grid | per orbit task per rebuild or edit | 49 × (3 × 0.23 + 0.05) µs + 577 × 0.18 µs ≈ 0.14 ms |
| Look-ahead count plus reachability | per orbit task per rebuild or edit | 2 × 486 × 0.75 µs ≈ 0.73 ms |
| Scheduling pass | every pass | 0: everything is read from the tables |
| Run start or estimate | per run or estimate of an orbit task | `indigocat_orbit_motion()` ≈ 45 µs |
| No orbit tasks | always | 0: one `has_orbit` test per task build |

Per moving task this is about 0.9 ms, inside the 1–2 ms budget. The one-off shared Earth
cost of 3–7 ms per hour is separate. If it is unwanted, the look-ahead Earth samples can
be made 12-hourly and interpolated (error about 1400 km, < 40" at 0.05 AU), but that
needs more code. It is not proposed.

## 6. Run start, estimates and runs by hand

- **Testable helper:** a new pure function goes in `indigo_agent_scheduler_script.c`:

  ```c
  void scheduler_orbit_script_target(const scheduler_header *header, time_t now, bool site_known, double latitude, double longitude, double elevation, scheduler_script_task *task);
  ```

  - It calls `indigocat_orbit_motion()` at `UT2JD(now)`, topocentric when the site is
    known, geocentric otherwise.
  - It sets `has_target = true`, `ra = position.ra / 15` (hours, J2000) and
    `dec = position.dec`.
  - It sets `has_motion = true`, `ra_rate = position.ra_rate`,
    `dec_rate = position.dec_rate` and `rate_unit = "h"`.
- **`task_script()`** (`exec.c:817`) builds `script_task` as today. When
  `task->header.has_orbit` is set, it then calls this helper with `time(NULL)` and the
  site, which it reads under `observed.mutex` as `exec.c:920-923` does.
- The wrapper (`script.c:201-208`) is unchanged and prints `ra, dec, ra_rate, dec_rate,
  rate_unit`. An existing body that calls `slew()` and `set_object_motion()` therefore
  works for an orbit task without edits, so `@motion` becomes unnecessary.
- **Rate limit:** the rates are bounded by `SCHEDULER_MAX_MOTION_RATE`. The helper
  clamps them to ±3600 arcsec/s and logs a warning when it clamps; only an Earth
  grazer could exceed the limit.
- **Constant rates during a run:** they hold for the whole run, as with `@motion`.
  Curvature over long runs of fast NEOs is out of scope, and the docs say so.
- **Estimates** use the same path at the time of the estimate. The values do not
  matter to the estimate.
- **Runs by hand:**
  - The body sees no orbit. As for `@target` today, a hand run must define
    `scheduler_task` itself (SCHEDULER.md "The `scheduler_task` object").
  - The docs add that the user takes RA, Dec and rates from an ephemeris for that
    case.
  - Slewing to an orbit from Sequencer.js or the mount agent is out of scope (ticket).
- `DRIVER_VERSION` in `indigo_agent_scheduler.c:28` goes from 0x03000060 to 0x03000061.

## 7. Epoch staleness warning

- The constant `SCHEDULER_ORBIT_STALE_DAYS` (proposed 120, see Q4) goes in
  `indigo_agent_scheduler_header.h`.
- `scheduler_task` gets `bool orbit_stale`, which `memset` clears in
  `scheduler_task_create()`.
- **Check:** in `build_target()` (`commands.c:88`), after `update_reachability()`, for
  a task with `has_orbit` and `elements.epoch != 0`:
  - Evaluate `stale = fabs(jde(sky->start or now) − epoch) > SCHEDULER_ORBIT_STALE_DAYS`.
  - Use `sky->start` when the sky is valid, otherwise `time(NULL)`.
- **When stale becomes true:** `indigo_send_message(device, NULL, "Task '%s': its
  orbital elements are for %s, %d days from now; the computed positions may be off,
  update the elements", …)`, with the epoch as `YYYY-MM-DD`. The same text goes to
  `INDIGO_DRIVER_LOG`.
- The message is sent only when the flag changes, following the "told only when it
  changes" pattern of `update_reachability()` (`commands.c:42-53`). It therefore
  appears at upload, edit and restore, and at the hourly rebuild that crosses the
  threshold.
- **No effect on state:** a stale task is not blocked, its state does not change, and
  no FLAGS column entry is added.
- A comet line without an epoch gets no warning.

## 8. Documentation

- **`indigo_drivers/agent_scheduler/doc/SCHEDULER.md`:**
  - Header-key table (line 333 area): new `@orbit` row. The `@target` and `@motion`
    rows say they are exclusive with `@orbit`.
  - "The `scheduler_task` object" (line 300): for `@orbit`, `ra/dec` are computed at
    run start, topocentric and astrometric J2000, and the rates are filled in with unit
    `"h"`.
  - Validation (line 392): the new errors.
  - Ephemeris grid (line 747): orbit tasks, samples, interpolation, Earth samples only
    with orbit tasks, and the cost.
  - Moving targets (line 1348): rewritten. `@orbit` is the recommended way, with an MPC
    line example. `@target` plus `@motion` stays for an ephemeris-only workflow. The
    paragraph "Planning uses the fixed `@target`" is limited to that case. Topocentric
    parallax at run start, the staleness warning, and what is out of scope.
  - Reachability: the orbit wording.
- **`indigo_docs/INDIGO_SCHEDULER_GUIDE.md`:**
  - "Comets and asteroids" (lines 792-817): `@orbit` first.
  - The `scheduler_task` table (line 241).
  - The header-key table (line 1112).
  - Line 40, the feature list.
- **`indigo_docs/SCHEDULER_TASK_RULES_CHEATSHEET.md`:** the key table (line 66 area)
  and the body note (line 44).
- **`indigo_drivers/agent_scheduler/README.md`** (line 44) also lists
  `scheduler_task` fields. A README change needs the owner's approval (AGENTS.md), so
  the implementer asks or leaves it (Q6).
- **`indigo_server/resource/scheduler.html`:** not changed in this ticket (Q5).
  `@orbit` is edited in the Text tab. Unknown keys are kept and listed
  (`scheduler.html:1694`), and only `@motion` has `requires: "target"`
  (`scheduler.html:1545`), so an orbit task shows no false warning. The implementer
  confirms this with `test_scheduler_page.js`.
- **`indigo_docs/PROPERTIES.md`:** not affected. No property is added, removed or
  changed; `@orbit` is task text. The implementer confirms with a grep of the diff for
  `indigo_init_*_property`.
- **`SCHEDULER_COMPARISON.md`:** it has no moving-target row (grep found none), so it
  needs no change.

## 9. Build and project bookkeeping

- `indigo_libs/indigocat/Makefile`: no change (wildcard).
- `indigo_libs/indigo.vcxproj`:
  - `<ClCompile Include="indigocat\indigocat_orbit.c" />` next to line 344.
  - `<ClInclude Include="indigo\indigocat\indigocat_orbit.h" />` next to lines 206-209.
- `indigo_libs/indigo.vcxproj.filters`: the same two entries, in the filters of their
  neighbours (lines 298, 660-669).
- No `.def` change: indigocat symbols are not listed in `indigo.def`.
- `indigo.xcodeproj/project.pbxproj`:
  - `indigocat_orbit.c`: a file reference in the indigocat group (next to
    `indigocat_sun.c`, line 6514) and build files in **both** Sources phases where
    `indigocat_sun.c` is (lines 55 and 70).
  - `indigocat_orbit.h`: the header group (line 7597) and both Headers phases
    (lines 89 and 94).
  - `indigo_test/unit/test_indigocat_orbit.c`: the unit test group (line 14642).
  - No `.factory2` references.
- `indigo_test/Makefile`:
  - Add `$(UNIT_BUILD)/test_indigocat_orbit` to `UNIT_TESTS`.
  - Its rule follows `test_indigocat_corrections` (line 4207) but links
    `$(BUILD_LIB)/libindigocat.a` without including `.c` files, per the
    `indigo_test/AGENTS.md` unit rules.
  - Add a `_sanitize` variant only if the corrections test has one wired the same way.
- `install`: the Makefile copies `../indigo/indigocat/*.h`, so the new header installs
  automatically.

## 10. Test plan

### 10.1 Reference data (needs the owner's permission for network access)

The implementer must obtain reference values from **JPL Horizons** and two MPC lines.
The design worker fetched nothing. The owner is asked to allow access to
`ssd.jpl.nasa.gov` (Horizons API) and `minorplanetcenter.net` (one line each from
MPCORB.DAT and CometEls.txt), or to supply the values. The values are stored as literals
in the test source, with a comment giving the query parameters, as
`test_indigocat_corrections.c:52-75` does.

Horizons settings:

- **Elements:** `EPHEM_TYPE=ELEMENTS`, `CENTER=500@10` (Sun), `REF_PLANE=ECLIPTIC`,
  `REF_SYSTEM=ICRF`, `TP_TYPE=ABSOLUTE`, one epoch.
- **Positions:** `EPHEM_TYPE=OBSERVER`, `QUANTITIES=1,3` (astrometric RA/Dec and
  rates), `CENTER=500` (geocentric) and, for one case, a topocentric site code,
  `TIME_TYPE=UT`, `ANG_FORMAT=DEG`.
- **Earth:** `EPHEM_TYPE=VECTORS`, `COMMAND=399`, `CENTER=500@10`, ecliptic, ICRF.

Proposed objects (the implementer may substitute equivalents):

| Case | Object | Epoch and dates |
|---|---|---|
| Earth frame | Earth (399) | 2000-01-01, 2026-06-21, 2040-03-01 |
| Asteroid, elliptic | (4) Vesta | elements at 2026-11-21.0 TT; positions at the epoch and at ±30 d |
| Close NEO, topocentric | (99942) Apophis | elements at 2029-04-12.0 TT; geocentric and topocentric positions within ±6 h |
| Periodic comet | 12P/Pons–Brooks | elements at 2024-04-21 (perihelion); positions at ±20 d |
| Near-parabolic | C/2023 A3 (Tsuchinshan–ATLAS), e ≈ 1.0001 | elements near 2024-09-27; positions at ±10 d |
| Hyperbolic | 2I/Borisov (C/2019 Q4), e ≈ 3.36 | elements at 2019-12-08; positions at ±10 d |

### 10.2 `indigo_test/unit/test_indigocat_orbit.c` (new)

The file uses the `indigo_test/AGENTS.md` header and AI notice, and `test_runner.h`.

| # | Test | Acceptance |
|---|---|---|
| T1 | `earth_j2000_matches_horizons_vectors` | \|Δr\| < 2e-7 AU. This settles the frame and the B sign (3.1) |
| T2 | `kepler_solver_round_trip` | e ∈ {0, 0.5, 0.99, 0.999999, 1, 1.000001, 1.5, 3.4}, Δt over ±10 periods or ±50 y: the position satisfies energy and angular momentum to 1e-10 relative; continuity across e = 1 within 1e-9 AU |
| T3 | `parabolic_matches_barker` | e = 1 against Barker's equation in closed form, 1e-10 AU |
| T4 | `mean_anomaly_conversion` | a/e/M/epoch gives the same position at epoch as the direct elliptic solution, 1e-10 AU |
| T5 | `asteroid_matches_horizons` | Vesta: < 2" at the epoch, < 30" at ±30 d |
| T6 | `periodic_comet_matches_horizons` | 12P: < 2" at the epoch, < 60" at ±20 d |
| T7 | `near_parabolic_comet_matches_horizons` | C/2023 A3: < 2" at the epoch, < 60" at ±10 d |
| T8 | `hyperbolic_matches_horizons` | 2I: < 2" at the epoch, < 60" at ±10 d |
| T9 | `topocentric_parallax_matches_horizons` | Apophis, topocentric < 5" within ±6 h; and the topocentric minus geocentric difference is larger than 100× the tolerance, so the parallax is really applied |
| T10 | `rates_match_horizons` | `dRA*cosD` and `dDEC` within 1 % or 0.5"/h, whichever is larger, for T5–T9 |
| T11 | `mpc_parser_mpcorb_and_comet_lines` | the real lines, the same lines with leading blanks stripped, a line without H/G, a comet without an epoch; elements equal to the expected fields; malformed lines (truncated, letters in numbers, exponent, e < 0) rejected |
| T12 | `prepare_rejects_invalid` | q ≤ 0, e < 0, i > 180, NaN |
| T13 | `existing_earth_unchanged` | `indigocat_earth_heliocentric_coords()` gives the same bits as captured before the refactor, at 4 dates (hex literals, as in `test_indigocat_corrections.c:166-172`) |

The "< 2" at the epoch" tolerances test the mathematics, because at the osculation epoch
two-body and n-body agree. The ± dates bound the drift and so document the staleness
risk. The implementer tightens or loosens a tolerance only with a recorded reason.

`test_indigocat_corrections` stays unchanged and must pass.

### 10.3 Scheduler unit tests

- **`test_agent_scheduler_header.c`**:
  - `@orbit` with an MPCORB line, with a comet line, with the `q` and `a` explicit
    forms, and with a JD date.
  - `has_target` and `has_orbit` are set, and the default `@twilight astronomical`
    applies.
  - Errors: a malformed line, a missing keyword, a repeated keyword, an invalid
    eccentricity, `@orbit` with `@target`, `@orbit` with `@motion`, and a line longer
    than 255 bytes.
  - `@orbit` with `@priority hook` is accepted.
  - The existing `test_motion_key` stays unchanged.
- **`test_agent_scheduler_sky.c`**:
  - `orbit_target_grid_matches_direct_positions`: every point within 1" of a direct
    per-point `indigocat_orbit_astrometric()` with its own Earth, for a main-belt
    orbit; within 60" for an orbit at 0.02 AU.
  - `orbit_target_grid_needs_earth`: invalid without `earth_valid`.
  - `fixed_target_grid_bit_identical_with_earth_samples`: `memcmp`, see 5.6.
  - `orbit_transit_altitude_is_best_culmination`.
  - `orbit_lookahead_count_follows_motion`: a synthetic orbit that rises over the
    look-ahead span counts nights only from where it becomes observable, and the count
    differs from a fixed target at its initial position.
  - `orbit_reachability_over_lookahead`: all verdicts, the message texts, and
    REACHABLE without Earth samples.
  - The existing tests stay unchanged, `points_match_reference` included.
- **`test_agent_scheduler_script.c`**:
  - `orbit_script_target`: `scheduler_orbit_script_target()` at a fixed `now` and site
    gives the indigocat `ra/15`, `dec`, rates and unit `"h"`, and the wrapper text
    contains them.
  - The geocentric fallback without a site.
- **`test_agent_scheduler_plan_differential`** and the plan reference: unchanged and
  passing.
- **Staleness:** a test of the check function's threshold boundary, if the check is
  factored into a pure function. Otherwise the message is checked in the scheduler
  integration test.

### 10.4 Integration

- In `indigo_test/integration/test_agent_scheduler.c` (driven by
  `run_scheduler_simulators.py`), add a case: an `@orbit` task with a body that records
  `scheduler_task.ra/dec/ra_rate` runs, and the recorded values match the helper's
  values for the run start within 1".
- The staleness message is checked once.
- The final verdict comes from the existing scheduler test targets. The agent is not a
  device driver, so `tools/run_driver_test.py` recording does not apply unless the owner
  says otherwise.

### 10.5 Performance

- Not asserted.
- The implementer times `indigo_scheduler_target_build()`,
  `indigo_scheduler_lookahead_count()` and both Earth builds for one orbit task. The
  numbers go in the ticket and are compared with 5.7.
- `bench_scheduler_plan` is optionally run with and without one orbit task.

## 11. Risks

- **Earth latitude sign.** If T1 shows that the published VSOP87B sign is the one
  `indigocat_earth_heliocentric_coords()` uses, the new function follows T1. Either
  way the existing function is untouched and its suspected defect is recorded
  separately.
- **Stale elements.** Two-body drift from old elements is the main accuracy limit,
  mitigated by the warning. The error is typically arcseconds after 30 days and
  arcminutes after a year; near Jupiter encounters it is worse. Planning tolerates
  this; slewing with a small field may not.
- **Header line length.** MPC lines are 160-202 columns, so the 255-byte limit holds.
  User-edited explicit forms are short.
- **Unreachable for weeks.** An orbit task that is not observable in the look-ahead
  span is flagged unreachable, which makes `AGENT_SCHEDULER_TASKS` Alert until it
  becomes reachable (see Q3).
- **Shared Earth cost** of up to 6.3 ms per hour at 60 look-ahead nights (5.7).
- **Rates.** Rates computed at run start are constant during the run. Fast NEOs over
  long runs drift, as with `@motion` today.

## 12. Open questions for the owner

- **Q1. `@orbit` with `@motion`:** reject as exclusive (proposed), or allow `@motion` to
  override the computed rates?
- **Q2. Topocentric parallax:** proposed: topocentric at run start (the slew and the
  rates), geocentric on the planning grids, where it changes altitudes by < 0.25° even
  at 0.01 AU. Should the planning grids also be topocentric (slightly more code, same
  cost)?
- **Q3. Reachability of an orbit task:** proposed: evaluate it over the look-ahead span
  (default 30 nights) and flag "unreachable" (Alert) when the object cannot culminate
  within the limits in that span. Alternative: never flag orbit tasks unreachable,
  except for the settings conflict `SCHEDULER_UNREACHABLE_RANGE`, and let the waiting
  reason and `good_nights = 0` show it.
- **Q4. Epoch staleness threshold:** proposed 120 days from the planning time; a fresh
  MPCORB.DAT has epochs up to about 100 days away. Message only, no flag in the FLAGS
  column. Is a different threshold or a FLAGS entry wanted?
- **Q5. Web task editor (`scheduler.html`):** leave `@orbit` to the Text tab in this
  ticket (proposed), or add an "Orbit" field to the Target group now?
- **Q6. README:** may `indigo_drivers/agent_scheduler/README.md` line 44 (the
  `scheduler_task` fields) be updated for `@orbit`?
- **Q7. Network access:** may the implementer query JPL Horizons and download one line
  each from MPCORB.DAT and CometEls.txt (minorplanetcenter.net) for the test reference
  values (10.1)?
