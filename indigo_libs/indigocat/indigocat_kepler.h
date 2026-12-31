// Copyright (c) 2026 Rumen G. Bogdanovski
// All rights reserved.
//
// THIS SOFTWARE IS PROVIDED BY THE AUTHORS 'AS IS' AND ANY EXPRESS
// OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
// DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
// GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
// WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
//
// Private unsigned universal-anomaly iteration, also used by the bracket regression tests.

#ifndef INDIGOCAT_KEPLER_H
#define INDIGOCAT_KEPLER_H

#include <math.h>

typedef struct {
	double low, high, x;
} kepler_state;

typedef enum {
	KEPLER_CONTINUE,
	KEPLER_EXACT,
	KEPLER_TINY,
	KEPLER_NARROW,
	KEPLER_INVALID,
	KEPLER_EXHAUSTED
} kepler_result;

/* Stumpff functions c2 and c3, from their series near z = 0 where the closed forms cancel */
static inline void kepler_stumpff(double z, double *c2, double *c3) {
	if (fabs(z) < 1e-3) {
		*c2 = 1.0 / 2 - z * (1.0 / 24 - z * (1.0 / 720 - z * (1.0 / 40320 - z * (1.0 / 3628800 - z / 479001600))));
		*c3 = 1.0 / 6 - z * (1.0 / 120 - z * (1.0 / 5040 - z * (1.0 / 362880 - z * (1.0 / 39916800 - z / 6227020800.0))));
	} else if (z > 0) {
		double s = sqrt(z);
		*c2 = (1 - cos(s)) / z;
		*c3 = (s - sin(s)) / (z * s);
	} else {
		double s = sqrt(-z);
		*c2 = (cosh(s) - 1) / -z;
		*c3 = (sinh(s) - s) / (-z * s);
	}
}

/* The sign update has already placed x at one endpoint. A tiny correction
   may round back to it, even when the opposite endpoint is still far away. */
static inline kepler_result kepler_propose(kepler_state *s, double step) {
	double next = s->x - step;
	if (isfinite(next) && fabs(step) < 1e-12 * (s->x > 1 ? s->x : 1)) {
		s->x = next < s->low ? s->low : next > s->high ? s->high : next;
		return KEPLER_TINY;
	}
	if (!isfinite(next) || next <= s->low || next >= s->high) {
		next = s->low + (s->high - s->low) / 2;
	}
	s->x = next;
	return s->high - s->low < 1e-15 * (next > 1 ? next : 1) ? KEPLER_NARROW : KEPLER_CONTINUE;
}

static inline kepler_result kepler_iteration(kepler_state *s, double q, double e, double alpha, double target) {
	double x = s->x, z = alpha * x * x, c2, c3;
	kepler_stumpff(z, &c2, &c3);
	double f = e * x * x * x * c3 + q * x - target;
	if (!isfinite(f)) {
		/* No sign information. Probe toward low without discarding either endpoint. */
		double probe = s->low + (x - s->low) / 2;
		if (probe <= s->low || probe >= x) {
			return KEPLER_INVALID;
		}
		s->x = probe;
		return KEPLER_CONTINUE;
	}
	if (f == 0) {
		return KEPLER_EXACT;
	}
	if (f > 0) {
		s->high = x;
	} else {
		s->low = x;
	}
	double f1 = e * x * x * c2 + q;
	double f2 = e * x * (1 - z * c3);
	double denominator = f1 + sqrt(fabs(16 * f1 * f1 - 20 * f * f2));
	/* An overflowing denominator would make a spurious zero step. */
	return kepler_propose(s, isfinite(denominator) && denominator > 0 ? 5 * f / denominator : NAN);
}

static inline kepler_result kepler_solve(kepler_state *s, double q, double e, double alpha, double target, double high) {
	if (!isfinite(target) || !isfinite(high) || high < 0) {
		return KEPLER_INVALID;
	}
	s->low = 0;
	s->high = s->x = high;
	for (int iteration = 0; iteration < 100; iteration++) {
		kepler_result result = kepler_iteration(s, q, e, alpha, target);
		if (result != KEPLER_CONTINUE) {
			return result;
		}
	}
	return KEPLER_EXHAUSTED;
}

#endif
