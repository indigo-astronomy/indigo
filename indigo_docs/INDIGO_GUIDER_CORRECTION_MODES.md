# INDIGO Guider Agent - Drift Correction Modes

Revision: 26.09.2026 (draft)

Author: **Rumen G. Bogdanovski**

e-mail: *rumenastro@gmail.com*

## Overview

This guide describes the correction algorithms used for mount-only guiding. Selecting an AO device changes the control path: AO uses its own proportional controller, and combined AO/mount guiding uses mount offload pulses. See [AO Guiding](AO_GUIDING.md) for device selection, calibration, settings and limitations of all three output modes.

INDIGO Guider Agent provides six drift correction modes. They can be selected independently for the Right Ascension and Declination axes.

* **RA** supports: **Proportional-Integral**, **Hysteresis**, **Linear Trend**, **Predictive PEC**, and **Multi Kernel GP**.
* **Dec** supports: **Proportional-Integral**, **Hysteresis**, **Linear Trend**, and **Resist Switch**.

Each mode converts the measured guide-star drift into a correction pulse in a different way. No single mode is always best. The best choice depends on the mount mechanics, guide exposure, seeing, backlash, and the shape of the tracking error.

These correction modes operate on drift measured by one of the drift detection modes described in [INDIGO_GUIDER_DETECTION_MODES.md](INDIGO_GUIDER_DETECTION_MODES.md). In short:

* the **drift detection mode** decides how drift is measured from the image,
* the **drift correction mode** decides how that measured drift is converted into correction pulses.

As a rule:

* Start with **PI**.
* Switch only when you have a clear reason.
* Choose by **measured mount behavior**, not only by the mount's advertised drive type.

If the guide graph looks poor, first decide whether the problem is a bad **measurement** of drift or a bad **response** to a good measurement. See [INDIGO_GUIDER_DETECTION_MODES.md](INDIGO_GUIDER_DETECTION_MODES.md) for the measurement side of that choice.

## Mode 1: Proportional-Integral (PI)

*Available for: RA and Dec. **This is the default mode.***

### How It Works

The PI controller is described in detail in [GUIDING_PI_CONTROLLER_TUNING.md](GUIDING_PI_CONTROLLER_TUNING.md). In brief:

* The **Proportional** term (P) reacts to the current measured drift. It corrects a fraction of the present error immediately.
* The **Integral** term (I) uses the recent average drift history to add correction for residual systematic error that the P term did not fully remove.

In simplified form:

```math
correction = -\left(P \cdot \text{drift} + I \cdot \text{avg\_drift} \cdot \text{guide\_cycle}\right)
```

The P term is fast. The I term is slower, but it helps with steady trends such as residual periodic error or slow Dec drift.

### Parameters

* **RA Proportional aggressiveness (%)** and **Dec Proportional aggressiveness (%)** — Fraction of the measured drift corrected immediately. Default: 80%.
* **RA Integral gain** and **Dec Integral gain** — Strength of the integral term. Setting either one to 0 disables the I term for that axis. Default: 0.5.
* **Integral stack size (frames)** — Number of frames used to build the drift average for the I term. If this is set to 1, the controller behaves as pure P regardless of the gain values. Default: 1.

### When to Use

* **General-purpose guiding** — This is the best starting point for most mounts.
* **Moderate periodic error** — Especially in RA, a small I term can help remove slow residual PE.
* **Slow monotonic drift** — Useful for gentle Dec drift from minor polar misalignment or refraction.
* **Well-characterized systems** — PI is the easiest mode to tune systematically.

### When Not to Use

* **Large Dec backlash with I enabled** — The integral term can accumulate error across reversals and may cause overshoot or oscillation. In such cases use P-only, **Hysteresis**, or **Resist Switch** for Dec.
* **Strongly noisy drift measurements** — If seeing or centroid noise dominates, the I term may slowly integrate noise. Reduce the I gain or disable it.
* **As a substitute for poor polar alignment** — Guiding can hide some drift, but it cannot eliminate field rotation.

---

## Mode 2: Hysteresis

*Available for: RA and Dec.*

### How It Works

The Hysteresis controller blends the current drift with the previous controller output before computing the new correction:

```math
blended = (1 - h) \cdot \text{drift} + h \cdot \text{prev\_output}
```

```math
correction = -\text{aggressiveness} \cdot \text{blended}
```

where $h$ is the **Hysteresis (%)** value expressed as a fraction from 0 to 1.

This acts as a low-pass filter on the correction signal. Short-lived spikes are softened, while persistent drift is still corrected. If the drift falls below **Min error**, no correction is issued and the stored output naturally resets to zero.

### Parameters

* **RA Hysteresis aggressiveness (%)** and **Dec Hysteresis aggressiveness (%)** — Overall correction gain. Default: 70%.
* **RA Hysteresis (%)** and **Dec Hysteresis (%)** — How much of the previous output is blended into the new correction. 0% means no memory. 100% means maximum memory. Default: 10%.

### When to Use

* **Noisy centroid measurements** — Good when seeing, short exposures, or camera noise make the drift jump around.
* **Mounts that guide well but the graph looks noisy** — Hysteresis often calms the guide graph without over-complicating tuning.
* **Dec guiding with modest backlash** — It adds memory without the windup risk of an integral term.

### When Not to Use

* **Strong systematic drift** — The smoothing delays the response. PI usually handles real drift better.
* **Fast disturbances** — Wind gusts or rapid PE need a quicker controller.
* **Excessive hysteresis values** — High values can make the response sluggish and can leave the controller lagging behind the real error.

---

## Mode 3: Linear Trend

*Available for: RA and Dec.*

### How It Works

The Linear Trend controller keeps a short history of recent drift measurements and fits an Ordinary Least Squares (OLS) line through them. The slope of that line estimates how quickly the drift is changing.

For a populated history, the internal correction is approximately:

```math
correction = -\text{slope} \cdot N \cdot \text{aggressiveness}
```

where $N$ is the number of samples currently stored in the trend history.

In other words, the controller tries to follow the **trend**, not only the current error. It can therefore anticipate smooth drift better than a purely reactive controller.

Important implementation details:

* With fewer than four samples in history, the mode behaves like a simple proportional controller.
* If the drift is below **Min error**, no correction is issued, but the history is kept.
* If the current drift is a large outlier (more than about four times **Min error**), the history is cleared and the controller falls back to a proportional-style response for that sample.
* If the calculated trend correction is larger than the observed drift, the controller falls back to a proportional-style response and repeated rejections eventually clear the history.
* If the calculated trend would push in the wrong direction, the correction is suppressed.

### Parameters

* **RA Linear Trend aggressiveness (%)** and **Dec Linear Trend aggressiveness (%)** — Overall gain applied to the trend estimate. Default: 80%.

### When to Use

* **Smooth monotonic drift** — For example mild Dec drift, refraction-related drift, or very smooth long-period PE.
* **Predictable slow error** — Works best when the drift evolves approximately linearly over several guide samples.
* **Cases where PI with I becomes unstable** — Linear Trend can be cleaner than a strong integral term when the error is smooth but the system is sensitive.

### When Not to Use

* **Poor seeing or noisy guiding data** — The slope estimate becomes unreliable.
* **Backlash-dominated Dec behavior** — The trend assumption breaks down when reversals are absorbed by backlash.
* **Fast or irregular PE** — Rough, asymmetric, or high-frequency error is usually a poor fit for this mode.
* **Very short guide exposures** — The history fills with atmospheric noise rather than real mount behavior.

---

## Mode 4: Resist Switch

*Available for: **Dec only**.*

### How It Works

Resist Switch is designed specifically for backlash-prone Dec guiding. It is inspired by the approach used in PHD2.

The controller keeps a short history of recent Dec drifts and forms **direction votes** from samples that exceed **Min error**. Once it establishes a preferred correction side, it tries hard to stay on that side. It will switch only when there is enough evidence that:

1. the star is consistently drifting to the opposite side, and
2. the drift is getting worse rather than improving.

This prevents unnecessary North/South reversals that would repeatedly take up backlash.

An optional **fast-switch threshold** can override the normal conservatism. If the drift suddenly becomes large in the opposite direction, the controller can force a quick side re-evaluation.

### Parameters

* **Dec Resist Switch aggressiveness (%)** — Overall correction gain. Default: 100%.
* **Dec Resist Switch fast-switch threshold (px)** — If non-zero, a sufficiently large opposite-direction drift forces a fast re-evaluation of the preferred correction side. Set to 0 to disable. Default: 0.6 px.

### When to Use

* **Substantial Dec backlash** — This is the main use case.
* **One-direction Dec guiding** — Especially useful with *North only* or *South only* Dec guiding.
* **Well-polar-aligned systems with infrequent Dec corrections** — It avoids unnecessary reversals and keeps the mount loaded in one direction.

### When Not to Use

* **RA guiding** — It is not available for RA and would be inappropriate there.
* **Tight, low-backlash mounts** — On these mounts it is usually too conservative.
* **Large continuous Dec drift** — If polar alignment is poor, a more direct controller is usually better.
* **Wildly alternating seeing excursions** — Repeated large sign changes can prevent timely correction.

---

## Mode 5: Predictive PEC (PPEC)

*Available for: **RA only**.*

### How It Works

Predictive PEC is designed specifically for the smooth, repeating periodic error (PE) of a worm-driven RA axis. Unlike the other modes, which only react to the drift measured *now*, it learns the **shape** of the periodic error over time and corrects the error it expects on the *next* frame before that error actually appears.

It is built on a Gaussian Process (GP) guiding algorithm originally developed at the Max Planck Institute for Intelligent Systems and also used by PHD2. As guiding proceeds, the controller keeps a history of the accumulated gear error, fits a GP model that combines a long smooth trend, a periodic component (the worm error), and a short-term component, and uses that model to predict the error one guide cycle ahead.

The correction issued each frame is the sum of two parts:

```math
correction = -\left(\text{reactive\_gain} \cdot \text{drift} + \text{prediction\_gain} \cdot \text{predicted\_error}\right)
```

* The **reactive** part is an immediate proportional response to the current drift, much like a simple P controller. It is also lightly smoothed (a small fixed hysteresis) so the response is not jumpy.
* The **predictive** part comes from the GP model and anticipates the periodic error of the coming cycle.

The model needs to observe the mount before it can predict. While it is still **learning**, the predictive part is blended in gradually and the controller behaves mostly like a reactive proportional/hysteresis controller. Roughly two worm periods of data are needed before the prediction is fully trusted. A **Predictive PEC learning (%)** indicator reports this warm-up progress, combining how much of the inference window has been observed with how well the estimated worm period has converged.

The worm period can be entered manually or estimated automatically. With **worm period 0** the model is seeded with a sensible built-in default and the controller analyses the recorded error with an FFT to slowly track the dominant period, so it converges on the true worm period on its own. A known period can be entered instead: the model is seeded with that value and, by default, still keeps **auto-adjusting** it online — refining the period toward what the FFT measures. Changing the entered value re-seeds the model to the new period (and it then auto-adjusts again from there); turning **fixed period** on holds the entered value constant instead.

The learned model is also retained across short interruptions. If guiding is stopped and restarted on the same side of the pier at a similar RA, and the worm has not rotated too far in the meantime (up to a configurable fraction of a period, 40% by default), the model is kept and gear time is shifted to match, instead of relearning from scratch. Larger moves, a meridian flip, or a long pause cause a clean reset. When the model is retained, the first 4 frames after the restart apply only the reactive part while guiding locks on again. Dithering is handled the same way: the model is preserved and only the reactive part is applied until the dither has settled.

A **Reset Predictive PEC** action is available to discard the learned model manually (including the learned worm period) and start learning again from the default prior. The worm period returns to the built-in default, and your current period setting is re-applied on the next guiding frame — so an entered or fixed period is preserved across a reset, while an auto (0) period simply relearns from the default.

Predictive PEC and **Multi Kernel GP** (Mode 6) keep separate learned models, settings, and statistics. Switching between the two modes does not discard either model.

### Parameters

* **RA Predictive PEC reactive gain (%)** — Gain of the immediate proportional response to the current drift. This is the part that carries guiding before and while the model learns. Default: 60%.
* **RA Predictive PEC prediction gain (%)** — How much of the model's predicted periodic error is applied. Setting this to 0 disables the prediction and leaves a plain reactive controller. Default: 50%.
* **RA Predictive PEC worm period (s, 0=auto)** — The RA worm period in seconds. Set to 0 to seed the model with the default period and let the controller estimate and track it automatically via FFT. Enter a known value to seed the model with that period; by default the estimate is still auto-adjusted online as more data arrives. Default: 0 (auto).
* **RA PPEC fixed period (0=auto-adjust, 1=fixed)** — Controls whether the worm period is auto-adjusted online or held fixed once seeded. Set to 0 (default, **auto-adjust**) to let the controller keep tracking and refining the period via FFT. Set to 1 (**fixed**) to hold the period constant at the entered value. This has effect only when a worm period is entered (worm period > 0); when the worm period is 0 the model auto-adjusts from the default regardless of this setting. Default: 0 (auto-adjust).
* **RA Predictive PEC retain model (% of period)** — How far the worm may rotate during a guiding interruption while still keeping the learned model, expressed as a percentage of the worm period. If guiding restarts on the same side of the pier and the worm has rotated less than this amount, the model is retained and gear time is shifted to match; larger moves force a clean relearn. Set to 0 to always relearn from scratch on restart. Default: 40%.

The shared **Min error** (min move) applies as in the other modes: drift below it issues no correction.

### When to Use

* **Worm-gear RA with significant periodic error** — This is the main use case. PPEC excels when the RA error is dominated by smooth, repeating worm PE.
* **Mounts left guiding for long sessions** — The longer it runs, the better the model and the smoother the RA trace.
* **Smooth PE that a reactive controller chases** — Because it anticipates the error, it can correct earlier and with less lag than PI or Hysteresis.
* **Strain-wave / harmonic mounts with few strong harmonics** — Many harmonic drives have an RA error built from only a few dominant, regularly repeating harmonics. Those can benefit noticeably from Predictive PEC. This is not universal, though: not every strain-wave mount will benefit (see *When Not to Use*).

### When Not to Use

* **Dec guiding** — It is not available for Dec and would be inappropriate there.
* **Mounts without real periodic error** — Friction or direct drives with little classical worm PE gain little from the predictive part; PI or Hysteresis is simpler.
* **Harmonic drives with rough or many-harmonic error** — Strain-wave mounts whose RA error is rough, broadband, or composed of many harmonics rather than a few dominant ones leave the model little to predict, so the predictive part helps little.
* **Very short or interrupted sessions** — There may not be enough data (about two worm periods) for the model to become useful before guiding ends.
* **Rough, irregular, or non-repeating RA error** — If the error is not genuinely periodic, the prediction has little to model and a reactive controller is usually a better choice.

---

## Mode 6: Multi Kernel GP (MKGP)

*Available for: **RA only**.*

### How It Works

Multi Kernel GP extends Predictive PEC to mounts whose RA error comes from **two gear stages** rather than one. Typical examples are a worm driven through a belt or a transfer gear, or a strain-wave drive with a separate input stage. Each stage repeats with its own period. When the two periods are not simple multiples of each other, their errors **beat** against each other, and the combined error never repeats on a single cycle. Predictive PEC models only one periodic component, so on such a mount it learns the dominant stage and the reactive part has to chase the rest.

Multi Kernel GP is the same controller as Predictive PEC with one more periodic component in the model:

* The **first stage** is the worm, or the dominant stage. It is modelled exactly as in Predictive PEC and has the same period handling.
* The **second stage** is a separate periodic component with its own period. It represents the whole repeating shape of that stage, including its harmonics, not just a single sine wave.

The correction is formed as in Predictive PEC:

```math
correction = -\left(\text{reactive\_gain} \cdot \text{drift} + \text{prediction\_gain} \cdot \text{predicted\_error}\right)
```

The only difference is that $\text{predicted\_error}$ now includes both stages.

The second stage is used only when the guiding data supports it:

* **Evidence gate** — The controller measures how strong the second stage's line in the error spectrum is, relative to the first stage's. Below about 15% of the first stage's amplitude, the second stage is switched off entirely. It is fully engaged at about 35%. The **Multi Kernel GP 2nd stage weight (%)** indicator shows where the gate currently stands. A mount without a second gear stage therefore guides exactly as with Predictive PEC.
* **Harmonic rejection** — A candidate period that is a simple multiple or fraction (up to 5×) of the first stage's period is refused. That error is a harmonic of the first stage, which the first stage already models.
* **Search range** — With the second-stage period set to 0 (auto), the period is found from the spectrum. The first stage's line and its harmonics are excluded, and the search is limited to periods between 20 s and 1.2 × the first stage's period. Anything slower than the worm is treated as drift, not as a gear stage.
* **Tolerance to period error** — A second stage is often much faster than the worm, so many of its cycles fit into the learning window. A strictly periodic model would then need its period to within about 0.2%. The second stage therefore gradually forgets data older than about 20 of its own periods. This keeps prediction accurate even when the auto-detected period is off by a percent or two.

Learning works as in Predictive PEC. The prediction is blended in gradually, and roughly two first-stage periods of data are needed before it is fully trusted. While the second stage is engaged, the **Multi Kernel GP learning (%)** indicator also accounts for how well its period has converged.

Retaining the model across short interruptions, dither handling, and the restart settling frames all work exactly as in Predictive PEC. The Multi Kernel GP model is separate from the Predictive PEC model, so switching between the two modes keeps both. The statistics always show the model of the selected mode.

A **Reset Multi Kernel GP** action discards the learned model, including both learned periods. Your period settings are re-applied on the next guiding frame, as for Predictive PEC.

Guidance on the second-stage period:

* **Auto (0) usually finds the second stage on its own.** In simulations of a 130 s worm combined with a 47 s second stage, Multi Kernel GP cut the residual RA error by about a third compared with Predictive PEC when it found the second-stage period itself, and roughly halved it when the period was entered. With a single periodic component, the residual was unchanged.
* **Enter the period when you know it.** If the second stage's own harmonic is stronger than its fundamental, the automatic search locks onto the harmonic. That still helps compared with Predictive PEC, but noticeably less than a correctly entered period. Entering a known period limits the search to ±30% around it, so a harmonic cannot be picked instead.

### Parameters

* **RA MKGP reactive gain (%)** — Gain of the immediate proportional response to the current drift, as in Predictive PEC. Default: 60%.
* **RA MKGP predictive gain (%)** — How much of the predicted error of both stages is applied. Setting this to 0 disables the prediction. Default: 50%.
* **RA MKGP period (s, 0=auto)** — Period of the first stage (normally the worm), handled exactly like the Predictive PEC worm period. Default: 0 (auto).
* **RA MKGP fixed period (0=auto-adjust, 1=fixed)** — Holds the entered first-stage period constant instead of refining it online. Has effect only when a period is entered. Default: 0 (auto-adjust).
* **RA MKGP 2nd stage period (s, 0=auto)** — Period of the second stage. Set to 0 to find it from the spectrum within the search range described above. Enter a known value to seed it. By default the seeded period is still refined online within ±30% of the entered value. Default: 0 (auto).
* **RA MKGP 2nd stage fixed period (0=auto-adjust, 1=fixed)** — Holds the entered second-stage period constant. Has effect only when a second-stage period is entered. Default: 0 (auto-adjust).
* **RA MKGP retain model (% of period)** — How far the first stage may rotate during a guiding interruption while still keeping the learned model, as for Predictive PEC. Default: 40%.

The shared **Min error** (min move) applies as in the other modes.

Statistics:

* **Multi Kernel GP learning (%)** — Learning progress of the model.
* **Multi Kernel GP period (s)** — Current first-stage period estimate.
* **Multi Kernel GP 2nd stage period (s)** — Current second-stage period estimate.
* **Multi Kernel GP 2nd stage weight (%)** — How strongly the second stage contributes: 0% means it is switched off, 100% means it is fully engaged. This tells you whether the mount actually shows a second gear stage.

### When to Use

* **RA error that beats or never quite repeats** — The guide graph shows the worm period, but its amplitude or shape changes from cycle to cycle. This is the typical signature of two gear stages with unrelated periods.
* **Worm plus belt or transfer-gear drives** — The worm is the first stage, and the belt pulley or the transfer gear is the second.
* **Strain-wave mounts with a distinct input stage** — Their error is dominated by two regular periodic components rather than one.
* **Predictive PEC helps but leaves a periodic residual** — If the RA residual under Predictive PEC still shows a clear period, try Multi Kernel GP and watch the **2nd stage weight (%)** indicator.

### When Not to Use

* **Dec guiding** — It is not available for Dec.
* **Mounts with a single periodic component** — It guides the same as Predictive PEC there, because the evidence gate keeps the second stage off. The only cost is a little extra computation per frame, which is negligible. Predictive PEC is the simpler choice.
* **Error that is a worm with harmonics** — Harmonics of the worm are already modelled by the first stage and are deliberately refused as a second stage.
* **Rough, broadband, or non-repeating RA error**, **mounts without real periodic error**, and **very short sessions** — The same limits as Predictive PEC apply.

---

## Comparison Summary

| Mode | Axes | Usually best for | Usually not ideal for |
|------|------|------------------|-----------------------|
| **Proportional-Integral** | RA, Dec | General-purpose guiding; moderate PE; slow systematic drift | Dec backlash with a strong I term; very noisy guide data |
| **Hysteresis** | RA, Dec | Noisy centroids; smoother response; good general-purpose alternative when guiding is noisy; moderate backlash sensitivity | Fast real drift; rapid disturbances; high-PE slopes |
| **Linear Trend** | RA, Dec | Smooth monotonic drift; long, gentle trends | Rough PE; turbulent seeing; backlash-dominated Dec |
| **Resist Switch** | Dec | Significant Dec backlash; conservative one-side Dec guiding | Low-backlash systems; continuous Dec drift; RA |
| **Predictive PEC** | RA | Worm-gear RA with smooth, repeating periodic error; long sessions | Mounts without real worm PE; rough or non-periodic RA error; short sessions; Dec |
| **Multi Kernel GP** | RA | RA error from two gear stages with unrelated periods (worm plus belt or transfer gear, strain wave with an input stage); beating PE; long sessions | Single-stage PE, where Predictive PEC is simpler; rough or non-periodic RA error; short sessions; Dec |

---

## Mount Type Guidance

The table below gives **typical** recommendations. It is intentionally conservative. Real mounts vary widely, and the guiding graph should always overrule the drive label.

| Mount / drive type | Typical behavior | Usually suitable modes | Usually not the first choice | Notes |
|--------------------|------------------|------------------------|------------------------------|-------|
| **Worm gear** | Often smooth RA periodic error; Dec backlash is common; behavior is usually predictable | **RA:** PI, **Predictive PEC** when the worm PE is strong and the session is long enough to learn it, sometimes Linear Trend if PE is smooth and guide cadence is short enough. **Dec:** PI, Hysteresis, or Resist Switch if backlash is significant | **Dec:** Linear Trend on backlash-heavy mounts; Hysteresis with high $h$ when clear systematic drift is present | This is the most common case. If the mount is mechanically sound, PI is usually the best starting point on both axes; Predictive PEC is the natural next step for the RA axis when the dominant error is repeating worm PE, and Multi Kernel GP when the worm error beats with a second gear stage |
| **Strain wave / harmonic drive** | Usually little classical backlash, but RA error can be rough, asymmetric, and steep; some mounts show elasticity or high-frequency components | **RA:** PI, often P-only or with a small I term; Hysteresis can also help if the RA trace is dominated by high-frequency jitter or centroid noise. **Dec:** PI or Hysteresis. | Linear Trend is often a poor fit for rough or jagged RA error. Resist Switch is usually unnecessary unless Dec backlash is actually observed | Predictive PEC can help appreciably on strain-wave mounts whose RA error is dominated by a few strong harmonics (a fairly regular, repeating pattern), but it will not benefit every harmonic-drive mount: those whose error is rough, broadband, or rich in many harmonics give the model little to predict. Multi Kernel GP is worth trying when the error is dominated by two such regular components with unrelated periods, such as a separate input stage. Use short enough guide exposures to sample the steeper RA error. If the high-frequency oscillation is real mount motion rather than guide noise, PI is usually safer than Hysteresis. Choose by measured behavior, not by the harmonic label alone |
| **Friction drive / roller drive** | Very low backlash and little classical gear PE, but slip, stiction, or wind sensitivity may appear | **RA/Dec:** PI or Hysteresis; Linear Trend if the drift is smooth and monotonic | Resist Switch unless there is real Dec reversal deadband | These mounts often do not need backlash-specific strategies, but may benefit from a calmer controller if the centroid is noisy |
| **Direct drive** | Very low backlash; no worm PE, but servo jitter, encoder noise, or external disturbances may dominate | **RA/Dec:** PI or Hysteresis | Resist Switch in most cases; Linear Trend as a default | If the mount already tracks very smoothly, Hysteresis can reduce chasing tiny noise. Use PI if there is real low-frequency drift |
| **Belt-reduced / hybrid gear trains** | Behavior depends strongly on what the belt drives; backlash can be low, but compliance and irregular error may appear | Usually PI first, then Hysteresis if the guide data is noisy; **Multi Kernel GP** on RA when a worm and a belt stage both leave clear periodic error | Linear Trend if the error is irregular; Resist Switch unless Dec backlash is confirmed | Treat these mounts by their measured guide behavior, not by the presence of a belt alone |

### Practical interpretation

* **If the mount has obvious Dec backlash**, prefer **Resist Switch** or sometimes **Hysteresis** for Dec.
* **If the mount has smooth, slow error**, **PI** or **Linear Trend** can work well.
* **If the mount has rough or jagged RA error**, **PI** is usually the safest first choice. **Hysteresis** can also work well when part of the roughness is guide-star noise or short-term jitter, but **Linear Trend** is usually a poor fit.
* **If the RA error is dominated by smooth, repeating worm periodic error**, **Predictive PEC** can outperform the reactive modes once it has learned the mount, especially over long sessions.
* **If the RA periodic error beats, so its amplitude or shape changes from one worm cycle to the next**, the mount probably has a second gear stage, and **Multi Kernel GP** is the mode to try.
* **If the graph is mostly noisy rather than drifting**, **Hysteresis** is often the right mode to try.

---

## Typical Starting Configurations

The examples below assume an appropriate detection mode is already chosen. For that part of the setup, see [INDIGO_GUIDER_DETECTION_MODES.md](INDIGO_GUIDER_DETECTION_MODES.md).

### General use (well-polar-aligned mount, no obvious special issues)

* **RA:** Proportional-Integral, aggressiveness 90%, Integral gain 0, Integral stack size 1
* **Dec:** Proportional-Integral, aggressiveness 90%, Integral gain 0, Integral stack size 1

Refer to [GUIDING_PI_CONTROLLER_TUNING.md](GUIDING_PI_CONTROLLER_TUNING.md) for the full tuning procedure.

### Mount with noticeable Dec backlash

* **RA:** Proportional-Integral, P-only, aggressiveness about 70-80%
* **Dec:** Resist Switch, aggressiveness 90-100%, fast-switch threshold 0.6 px

### Turbulent seeing or noisy guide star centroid

* **RA:** Hysteresis, aggressiveness 70%, Hysteresis 10-15%
* **Dec:** Hysteresis, aggressiveness 70%, Hysteresis 10-15%

### Smooth but measurable Dec drift

* **RA:** Proportional-Integral, P-only, aggressiveness about 70-80%
* **Dec:** Linear Trend, aggressiveness 80%

### Worm-gear mount with strong RA periodic error (long session)

* **RA:** Predictive PEC, reactive gain 60%, prediction gain 50%, worm period 0 (auto)
* **Dec:** Proportional-Integral, or Resist Switch if Dec backlash is significant

Let the **Predictive PEC learning (%)** indicator climb before judging the RA trace; the prediction is only fully trusted after roughly two worm periods. If the worm period is known, entering it directly speeds up learning.

### Mount with two gear stages (worm plus belt or transfer gear, long session)

* **RA:** Multi Kernel GP, reactive gain 60%, predictive gain 50%, period 0 (auto), 2nd stage period 0 (auto)
* **Dec:** Proportional-Integral, or Resist Switch if Dec backlash is significant

Enter the worm period and the second-stage period if you know them, for example from the mount's documentation or from a periodic error analysis. After a few worm periods, check the **Multi Kernel GP 2nd stage weight (%)** indicator. If it stays near 0%, the mount shows no significant second stage, and Predictive PEC is the simpler choice.

### Typical harmonic / strain-wave mount starting point

* **RA:** Proportional-Integral, usually P-only first, aggressiveness about 70-80%; **Hysteresis** is also a reasonable starting choice if the RA graph is dominated by noise or short-term jitter
* **Dec:** Proportional-Integral or Hysteresis depending on noise level

### Typical low-backlash direct-drive or friction-drive starting point

* **RA:** Proportional-Integral or Hysteresis
* **Dec:** Proportional-Integral or Hysteresis

Avoid **Resist Switch** on these mounts unless you have measured real Dec reversal deadband.

---

## See Also

* [INDIGO_GUIDER_DETECTION_MODES.md](INDIGO_GUIDER_DETECTION_MODES.md) — how the guider measures drift from the image.
* [GUIDING_PI_CONTROLLER_TUNING.md](GUIDING_PI_CONTROLLER_TUNING.md) — how to tune the PI controller in detail.

---

Clear skies!
