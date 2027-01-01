# INDIGO Guider Agent - Dithering

Revision: 31.03.2026 (draft)

Author: **Rumen G. Bogdanovski**

e-mail: *rumenastro@gmail.com*

## Overview

Normal triggered dithering requires a selected mount guider. In combined AO/mount guiding, the AO holds its position while the mount makes the dither; AO-only guiding rejects the trigger. See [AO Guiding](AO_GUIDING.md) for setup and the distinction between triggered dithers and direct reference-offset writes.

Dithering is the deliberate shifting of the guide star's reference position between frames. The guider moves the telescope by a small, controlled amount after each (or every N-th) frame, then waits for the guide star to settle back to the new reference before the imager takes the next exposure.

INDIGO Guider Agent provides three dithering strategies:

* **Randomized Spiral** *(default)*
* **Random**
* **Spiral**

The strategy controls **where** the next dither position is placed. The settle detection algorithm is the same for all three strategies.

Both spirals place the dithers in the shape of an **X**, along the two diagonals of the dither area, and not over its whole surface. This is intended, see [The X shape](#the-x-shape).

Dithering is orthogonal to the drift correction and detection modes described in [INDIGO_GUIDER_CORRECTION_MODES.md](INDIGO_GUIDER_CORRECTION_MODES.md) and [INDIGO_GUIDER_DETECTION_MODES.md](INDIGO_GUIDER_DETECTION_MODES.md). It adds a controlled offset to the guiding reference point; the correction modes then guide the telescope to that new reference point as they would guide to any target.

### Why dither?

Without dithering, the same patch of sky falls onto the exact same pixels in every frame. This makes the stacked result vulnerable to:

* **Fixed-pattern noise** — Pixel-to-pixel response variations, column or row defects, and amp glow are mapped identically onto the same position in every frame. They cannot be removed by averaging alone.
* **Hot pixels and bad columns** — A hot pixel always appears at the same position in every frame and survives stacking unless dithering moves the target off it.
* **Walking noise** — Low-spatial-frequency noise that repeats at the same sky position across many frames correlates into the stack.
* **Drizzle under-sampling** — Drizzle needs different sub-pixel sampling positions across input frames. Without dithering, all frames contribute only from the same sub-pixel position and the reconstructed image is not improved.
* **Read noise patterns** — Certain CMOS sensors exhibit fixed read-noise patterns (e.g., horizontal banding). Dithering shifts those bands to different sky positions and they partially average out in the stack.

---

## How Dithering is Triggered

The guider agent owns the dithering mechanics — the strategy, the offset calculation, and the settle detection. However, **dithering is triggered by the imager agent**, not by the guider agent itself.

The imager agent decides after each captured frame whether to request a dither from the guider, based on the following parameters found in the imager agent **Batch** settings:

* **Frames to skip before dither** — Controls how many frames are captured between successive dither moves. Range: −1 to 1000. Default: 0.

  | Value | Behaviour |
  |-------|-----------|
  | `−1` | Dithering disabled entirely |
  | `0` | Dither after every frame |
  | `N > 0` | Capture N frames, then dither; repeat — i.e., dither every $(N+1)$-th frame |

  The imager tracks the countdown in real time in the **Frames to dithering** statistics item so you can see how many frames remain before the next dither.

* **Dither after last frame** (feature switch) — When enabled, the imager also triggers a dither after the very last exposure in a batch. Useful when a subsequent batch should start from a fresh dither position.

* **Enable dithering** (feature switch) — Global enable for the imager-side dithering. When disabled, no dither requests are sent to the guider regardless of the other settings.

### Choosing the Skip Count

The optimal skip count depends on how long each exposure is relative to the guider's settle time:

| Exposure time | Settle time | Typical skip count | Notes |
|---------------|-------------|-------------------|-------|
| Short (< 30 s) | Longer than the exposure | 1–3 | Dithering after every frame would dominate imaging time |
| Medium (1–5 min) | Much shorter than the exposure | 0–1 | Settle overhead is small; dither freely |
| Long (> 5 min) | Negligible fraction of exposure | 0 | Dither after every frame costs almost nothing |

A higher skip count reduces the fraction of total imaging time spent waiting for settle, at the cost of fewer distinct dither positions in the stack.

---

## Strategy 1: Randomized Spiral

*This is the default strategy.*

### How It Works

Randomized Spiral visits the same corners in the same order as the plain [Spiral](#strategy-3-spiral): four dithers per ring, one in each quarter, then the next ring outwards, and ring 1 again after the last one. It shifts every corner inward by a random amount, independent for X and Y:

```math
x_k = x_{\text{spiral},k} - d_x \cdot U_x, \qquad
y_k = y_{\text{spiral},k} - d_y \cdot U_y
```

where $(x_{\text{spiral},k}, y_{\text{spiral},k})$ is the corner of the plain Spiral for the $k$-th dither, $(d_x, d_y)$ are the direction signs of its quarter, and the shifts depend on the ring $r$:

```math
U_x, U_y \sim \begin{cases}
\mathrm{Uniform}(0,\ 1/1.1) & r = 1 \\
\mathrm{Uniform}(0,\ 1.5) & r \ge 2
\end{cases}
```

The shift on ring 1 is smaller because that ring is only 1 px away from the centre lines. A dither therefore never leaves its quarter and never exceeds **Dithering max amount (px)**. With the default amount of 1 px there is only ring 1. The two coordinates of a dither differ in size by less than 1/1.1 px on ring 1 and by less than 1.5 px on the other rings, so the dithers form a blurred X.

The random numbers are seeded from the clock when the agent starts, when the strategy is changed and on a dithering reset, so the shifts differ from one start to the next.

### The X Shape

Every corner of a spiral is the same number of pixels away from the guiding reference in X and in Y, so each dithered frame is shifted across the rows **and** across the columns of the sensor. Over one cycle of the plain Spiral every whole offset from $-A$ to $+A$ except 0 is used twice in X and twice in Y, so the dithers are spread evenly over rows and columns. This helps against noise that follows rows or columns, such as banding and bad columns. Randomized Spiral keeps this property approximately and adds fractional offsets that do not repeat.

The price is that the outer areas between the arms of the X are not visited. Use **Random** if the dithers should fill the whole square.

The offsets are applied along the axes of the guider camera. On the imaging camera the X is rotated by the angle between the two cameras, so its arms are diagonal to the rows and columns only if that angle is near a multiple of 90°. In Dec modes other than **Both** all dithers are placed on the RA axis and there is no X, see [Applied offsets and predictive guiding](#applied-offsets-and-predictive-guiding).

### When to Use

* **General-purpose dithering** — This is the best default for most sessions.
* **Row and column noise** — The dithers are spread evenly over rows and columns.
* **Drizzle** — The random shifts give a variety of sub-pixel positions.
* **Fixed-pattern and walking noise rejection** — Non-repeating positions prevent the noise from correlating back into the stack.
* **Long imaging sessions** — The corners repeat after the last ring, but the random shifts do not.

### When Not to Use

* If you need a perfectly deterministic, reproducible sequence — use **Spiral**.
* If you need pure statistical randomness without any spiral tendency — use **Random**.

---

## Strategy 2: Random

### How It Works

Each dither offset is drawn independently and uniformly:

```math
x_k \sim \mathrm{Uniform}\!\left(-A, +A\right), \qquad
y_k \sim \mathrm{Uniform}\!\left(-A, +A\right)
```

where $A$ is the **Dithering max amount (px)**. There is no memory of previous positions — each dither is independent of the last.

### When to Use

* **Short sessions where an ordered sequence is unnecessary** — A few frames dithered randomly performs about as well as Randomized Spiral.
* **Hot pixel and bad column rejection** — A shift of even 1–2 px is sufficient; pure random is ideal.
* **Read noise pattern rejection** — Random shifts break detector banding patterns reliably.
* **When you want no structured spatial bias** — Pure random has no preferred direction or quadrant and can reach every point of the dither square.

### When Not to Use

* **Very long sessions** — Pure random has no coverage guarantee. A few percent of frames may cluster near already-visited positions, slightly wasting dither moves.

---

## Strategy 3: Spiral

### How It Works

For a positive integer amount $A$, Spiral visits four corners at each distance from 1 to $A$ pixels per image axis, starting at $k=0$.

```math
x_k = d_x \cdot \left( \lfloor k/4 \rfloor \bmod A + 1 \right), \qquad
y_k = d_y \cdot \left( \lfloor k/4 \rfloor \bmod A + 1 \right)
```

The signs $(d_x,d_y)$ repeat in the order $(-,+),(+,+),(+,-),(-,-)$. The position repeats after $4A$ triggers. All positions lie on the two diagonals, which is the intended [X shape](#the-x-shape). Randomized Spiral uses the same base positions with independent inward shifts. At zero amount all three strategies request the origin, without jitter.

### When to Use

* **Repeatable sessions** — If you want the same dither sequence every session (e.g., for systematic testing or comparison between nights).
* **A fixed number of frames** — Every four dithers visit each quarter once, and every $4A$ dithers visit each corner once.
* **Careful systematic dithering** — The deterministic pattern is easy to reason about and verify.

### When Not to Use

* **Sessions where exact reproducibility is not needed** — Randomized Spiral is usually a better default.
* **Very long sessions beyond $4A$ dithers** — The pattern repeats exactly, which reintroduces positional correlation.

---

## Comparison Summary

| Strategy | Dither positions | Randomness | Main use case |
|----------|------------------|------------|---------------|
| **Randomized Spiral** | Blurred X — all quarters in turn, ring by ring | Moderate — each corner shifted inward at random | General purpose; row and column noise; drizzle; long sessions |
| **Random** | Anywhere in the square, no guarantee | Full | Short sessions; hot pixel / banding rejection |
| **Spiral** | X — $4A$ corners on the diagonals in a fixed order | None | Reproducible sequences; fixed number of frames |

---

## Applied offsets and predictive guiding

Offsets are absolute positions relative to the guiding reference. Each guiding session resets them to zero before announcing the guiding phase. With bidirectional Dec guiding, the requested image coordinates become the applied offset. In other Dec modes the agent keeps the length of the requested vector and places it on the calibrated RA axis. Equal coordinate signs give positive RA and opposite signs give negative RA. The axis includes the current meridian-flip adjustment.

In mount-only guiding, Predictive PEC and Multi Kernel GP shift gear time by the **change** in applied RA position divided by the signed RA guide rate at the current declination. This applies to triggered dithers and direct offset changes. At camera angle zero, RA-only requests of $(3,4)$ then $(-3,4)$ move the reference to $+5$ then $-5$ pixels. At 2 px/s the model adds 2.5 s then subtracts 5 s. A repeated unchanged offset adds nothing. These are commanded reference changes. The agent cannot measure physical gear phase directly.

## Settle Detection

After the telescope is moved to the new dither position, the guider must bring the guide star back to that new reference and confirm the image has stabilized before signalling the imager to take the next frame.

INDIGO Guider Agent settle detection works as follows:

1. **At dither start**, the current RA and Dec RMSE (computed over the previous guiding frames) is captured. The settle thresholds are set to:

```math
\sigma_{\text{RA,thr}} = 1.5 \cdot \sigma_{\text{RA}} + \frac{e_{\min}}{2}, \qquad
\sigma_{\text{Dec,thr}} = 1.5 \cdot \sigma_{\text{Dec}} + \frac{e_{\min}}{2}
```

where $\sigma_{\text{RA}}, \sigma_{\text{Dec}}$ are the pre-dither RMSE values and $e_{\min}$ is **Min error**.

2. **During settling**, each change starts a fresh window of up to **Dithering settling limit** paired RA and Dec residuals. Mount and combined AO guiding use the same calculation. Reference-only frames and measurements spanning another offset change are excluded. Both axes come from the same measured frame, independent of the PI outlier filter. Each RMSE uses the number of samples in its window, up to 50.
3. **Completion** requires a full window even if every residual is zero. With bidirectional Dec guiding both RMSE values must be strictly below their respective thresholds. Other Dec modes test RA alone. If any required threshold is nonpositive, only the frame count is required. RMSE is rounded to 0.001 px for comparison. The public `DITHERING` value remains at least 0.001 while settling, reserving zero for inactive status.
4. **Trigger status** returns OK after settling and ALERT on abort, loss of guiding or timeout. Direct reference changes have no separate trigger timer. A trigger that leaves the reference unchanged need not start a new window. A replacement offset or a new guiding session supersedes the pending trigger. It returns ALERT and leaves the new settling window intact.

The final window seeds subsequent long-term RMSE in pixels and arcseconds. The short-term RMSE and correction-response histories exclude dithering frames.

---

## Parameters

* **Dithering max amount (px)** — Maximum requested offset per image axis in guider pixels. The vector length can reach $A\sqrt{2}$, including after RA-only projection. Range: 0–15 px. Default: 1 px.
* **Dithering settle time limit (s)** — Maximum time allowed for the guide star to settle after a dither before reporting a failure. Range: 0–300 s. Default: 60 s.
* **Dithering settling limit (frames)** — Minimum number of guide frames that must be accumulated post-dither before settle can be declared, regardless of RMSE. Range: 1–50 frames. Default: 5 frames.

---

## Choosing the Dither Amount

> **Note:** All pixel amounts in this section refer to **imaging camera pixels**. The dither amount parameter is expressed in **guider camera pixels**. See [Converting imager pixels to guider pixels](#converting-imager-pixels-to-guider-pixels) below for how to translate between the two.

The right amount depends on what you are trying to achieve:

| Goal | Minimum amount | Typical amount | Notes |
|------|---------------|----------------|-------|
| Hot pixel / bad pixel rejection | 1 px | 1–2 px | Even 1 px is sufficient to move a point source off a single bad pixel |
| Read noise pattern / banding rejection | 2 px | 2–5 px | More shift breaks the pattern more effectively |
| Fixed-pattern noise and amp glow | 3 px | 3–7 px | The larger the feature, the larger the shift needed |
| Drizzle sub-pixel sampling | 1 px | 2–5 px | Need enough variety of sub-pixel positions; more frames compensate for smaller amount |
| Bad column / row rejection | equal to column width | 5–10 px | Shift must exceed the defect width |

Larger amounts increase the dither hop and require more settle time. If guiding is marginally stable, prefer smaller amounts (1–3 px) with a larger settling limit.

### Converting imager pixels to guider pixels

The **Dithering max amount (px)** parameter is in **guider camera pixels**. To convert from **imaging camera pixels** we define the **guide ratio** as:

$$
R = \frac{s_{\text{imager}} \cdot f_{\text{guider}}}{s_{\text{guider}} \cdot f_{\text{imager}}}
$$

where:
- $s_{\text{imager}}, s_{\text{guider}}$ — pixel size of the imaging / guider camera (µm)
- $f_{\text{imager}}, f_{\text{guider}}$ — focal length of the imaging / guider optical system (mm)

The guide ratio is a constant for a given optical setup. Once calculated, converting any desired imager shift to guider pixels is simply:

$$
N_{\text{guider}} = N_{\text{imager}} \cdot R
$$

**Example:** imager 3.76 µm / 560 mm; guider 2.9 µm / 130 mm:

$$
R = \frac{3.76 \cdot 130}{2.9 \cdot 560} \approx 0.30
$$

To achieve a 3 px shift on the imager: $N_{\text{guider}} = 3 \cdot 0.30 \approx 0.9$ px — set **Dithering max amount** to **1 px**.

---

## Effect on Stacked Images

### Drizzle

Drizzle combines undersampled frames by placing each input pixel's flux at its specific sky coordinate on a finer output grid. Without dithering, all input frames contribute from identical sub-pixel offsets and drizzle cannot recover any additional resolution. With dithering, each frame comes from a different sub-pixel position. The more varied the positions, the better the reconstructed resolution.

* **Randomized Spiral** or **Random** with amount 2–5 px typically provides good sub-pixel coverage over 10–20 frames.
* Very small amounts (0.5 px or less in the main camera equivalent) barely help drizzle.
* Very large amounts increase effective PSF motion and require more frames to fill the output grid.

### Read Noise / Fixed Pattern Noise

Dithering is particularly effective on CMOS sensors that exhibit:

* **Horizontal or vertical banding** — Periodic read noise at fixed rows or columns. After dithering, a given sky position falls on a different row/column in each frame. Sigma-clipping or simple averaging then rejects or attenuates the band.
* **Salt-and-pepper hot pixels** — Any shift ≥ 1 px moves these to a different sky position in each frame and they are trivially rejected by sigma-clipping or minimum-rejection combining.

### Walking Noise

Walking noise (also called correlated noise or low-frequency noise) refers to noise whose power spectrum is concentrated at low spatial frequencies. Without dithering, the same low-frequency noise pattern repeats at the same sky position in every frame and adds coherently. With dithering, the noise pattern shifts relative to the sky between frames and is partially averaged out.

---

## Typical Starting Configurations

### General multi-frame imaging session

* **Strategy:** Randomized Spiral
* **Amount:** 2–3 px
* **Settling limit:** 5 frames
* **Settle time limit:** 60 s

### Drizzle session with 20+ frames

* **Strategy:** Randomized Spiral or Random
* **Amount:** 3–5 px
* **Settling limit:** 5–8 frames
* **Settle time limit:** 60–90 s

### Short session, mostly hot pixel rejection

* **Strategy:** Random
* **Amount:** 1–2 px
* **Settling limit:** 3–5 frames
* **Settle time limit:** 30–60 s

### Sensor with strong banding noise

* **Strategy:** Random or Randomized Spiral
* **Amount:** 5–10 px
* **Settling limit:** 5–8 frames
* **Settle time limit:** 60–120 s

### Reproducible test session

* **Strategy:** Spiral
* **Amount:** 3–5 px
* **Settling limit:** 5 frames
* **Settle time limit:** 60 s

---

## See Also

* [INDIGO_GUIDER_CORRECTION_MODES.md](INDIGO_GUIDER_CORRECTION_MODES.md) — how the guider converts drift into correction pulses.
* [INDIGO_GUIDER_DETECTION_MODES.md](INDIGO_GUIDER_DETECTION_MODES.md) — how drift is measured from the guide frames.

---

Clear skies!
