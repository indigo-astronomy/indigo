// Copyright (c) 2024-2025 Rumen G.Bogdanvski
// All rights reserved.
//
// You can use this software under the terms of 'INDIGO Astronomy
// open-source license' (see LICENSE.md).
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

// version history
// 2.0 by Rumen G. Bogdanovski <rumenastro@gmail.com>

/** Least Squares Polynomial Fitting
 \file indigo_polynomial_fit.c
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <indigo/indigo_bus.h>

#include <indigo/indigo_polynomial_fit.h>

/**
 Computes polynomial coefficients that best fit a set
 of input points using Least Squares.

 Returns 0 if success.

 Based on polyfit() by Nate Domin
*/
int indigo_polynomial_fit(int point_count, double *x_values, double *y_values, int coefficient_count, double *polynomial_coefficients) {
	enum {max_order = 20};

	long double B[max_order + 1] = {0.0f};
	long double P[((max_order + 1) * 2) + 1] = {0.0f};
  long double A[(max_order + 1)*2*(max_order + 1)] = {0.0f};

	const int order = coefficient_count - 1;
	long double x, y, powx;
	int ii, jj, kk;

	// This method requires that the point_count > (order+1)
	if (point_count <= order) {
		return -1;
	}

	if (order > max_order) {
		return -1;
	}

	// Identify the column vector
	for (ii = 0; ii < point_count; ii++) {
		x = x_values[ii];
		y = y_values[ii];
		powx = 1;

		for (jj = 0; jj < (order + 1); jj++) {
			B[jj] = B[jj] + (y * powx);
			powx = powx * x;
		}
	}

	// Initialize the PowX array
	P[0] = point_count;

	// Compute the sum of the Powers of X
	for (ii = 0; ii < point_count; ii++) {
		x = x_values[ii];
		powx = x_values[ii];

		for (jj = 1; jj < ((2 * (order + 1)) + 1); jj++) {
			P[jj] = P[jj] + powx;
			powx = powx * x;
		}
	}

	// Initialize the reduction matrix
	for (ii = 0; ii < (order + 1); ii++) {
		for (jj = 0; jj < (order + 1); jj++) {
			A[(ii * (2 * (order + 1))) + jj] = P[ii+jj];
		}
		A[(ii*(2 * (order + 1))) + (ii + (order + 1))] = 1;
	}

	// Move the Identity matrix portion of the redux matrix
	// to the left side (find the inverse of the left side
	// of the redux matrix
	for (ii = 0; ii < (order + 1); ii++) {
		x = A[(ii * (2 * (order + 1))) + ii];
		if (x != 0) {
			for (kk = 0; kk < (2 * (order + 1)); kk++) {
				A[(ii * (2 * (order + 1))) + kk] = A[(ii * (2 * (order + 1))) + kk] / x;
			}

			for (jj = 0; jj < (order + 1); jj++) {
				if ((jj - ii) != 0) {
					y = A[(jj * (2 * (order + 1))) + ii];
					for (kk = 0; kk < (2 * (order + 1)); kk++) {
						A[(jj * (2 * (order + 1))) + kk] = A[(jj * (2 * (order + 1))) + kk] - y * A[(ii * (2 * (order + 1))) + kk];
					}
				}
			}
		} else {
			// Cannot work with singular matrices
			return -1;
		}
	}

	// Calculate and Identify the polynomial_coefficients
	for (ii = 0; ii < (order + 1); ii++) {
		for (jj = 0; jj < (order + 1); jj++) {
			x = 0;
			for (kk = 0; kk < (order + 1); kk++) {
				x = x + (A[(ii * (2 * (order + 1))) + (kk + (order + 1))] * B[kk]);
			}
			polynomial_coefficients[ii] = x;
		}
	}

	return 0;
}

/**
 Calculate polynomial value for a given x
*/
double indigo_polynomial_value(double x, int coefficient_count, double *polynomial_coefficients) {
	double t = 1;
	double value = 0;
	for (int i = 0; i < coefficient_count; i++) {
		value += polynomial_coefficients[i] * t;
		t *= x;
	}
	return value;
}

/**
 Calculate polynomial derivative (returns a polynomial of order - 1)
*/
void indigo_polynomial_derivative(int coefficient_count, double *polynomial_coefficients, double *derivative_polynomial_coefficients) {
	for (int i = 1; i < coefficient_count; i++) {
		derivative_polynomial_coefficients[i - 1] = i * polynomial_coefficients[i];
	}
}

/**
 Calculate polynomial extremums (minimums and maximums)
 NOTE: Works for polynomials of order 2 and 3 only
*/
int indigo_polynomial_extremums(int coefficient_count, double *polynomial_coefficients, double *extremums) {
	double *derivative = indigo_safe_malloc((coefficient_count - 1) * sizeof(double));
	indigo_polynomial_derivative(coefficient_count, polynomial_coefficients, derivative);
	if (coefficient_count == 3) {  // order = 2
		extremums[0] = -derivative[0] / derivative[1];
		indigo_safe_free(derivative);
		return 0;
	}
	if (coefficient_count == 4) {  // order = 3
		double det = sqrt(derivative[1] * derivative[1] - 4 * derivative[0] * derivative[2]);
		extremums[0] = (-derivative[1] + det)/(2*derivative[2]);
		extremums[1] = (-derivative[1] - det)/(2*derivative[2]);
		indigo_safe_free(derivative);
		return 0;
	}
	indigo_safe_free(derivative);
	return 1;
}

// All binomial coefficients through degree 32 fit in one radix-2^30 digit.
// frexp exponents -1073..1024 give digit offsets -38..34, including
// padding zeros. Each Horner step extends the range by at most 38 below
// or 34 above plus two carry digits. There are at most degree + 1 steps.
enum { polynomial_degree_limit = 32, radix = 1 << 30, span = 38 * (polynomial_degree_limit + 1) };

typedef struct {
	int first;
	int32_t digit[3];
} polynomial_factor;

typedef struct {
	int first, end;
	int32_t digit[2 * span];
} polynomial_sum;

// Align the 53 significand bits to a multiple of 30, then extract signed
// digits, most significant first. Scaling by powers of two is exact.
static polynomial_factor split_factor(double x) {
	int exponent;
	double fraction = frexp(x, &exponent);
	int top = exponent > 0 ? (exponent + 29) / 30 : exponent / 30;
	polynomial_factor factor = { .first = top - 3 };
	double part = ldexp(fraction, exponent - 30 * (top - 1));
	for (int j = 2; j >= 0; j--) {
		factor.digit[j] = (int32_t)part;
		part = (part - factor.digit[j]) * radix;
	}
	return factor;
}

static int32_t sum_digit(const polynomial_sum *sum, int i) {
	return i >= sum->first && i < sum->end ? sum->digit[i + span] : 0;
}

// Exact Horner step: out = in * x + weight * c. At most four products
// of signed digits plus carry fit in int64_t. Truncating division leaves
// signed remainders, so the highest nonzero digit determines the sign.
static void horner_step(polynomial_sum *out, const polynomial_sum *in, polynomial_factor x, int weight, polynomial_factor c) {
	int first = in->first + x.first;
	int end = in->end + x.first + 2;
	if (first > c.first || in->first == in->end) {
		first = c.first;
	}
	if (end < c.first + 3 || in->first == in->end) {
		end = c.first + 3;
	}
	int64_t carry = 0;
	int i = first;
	for (; i < end || carry; i++) {
		for (int j = 0; j < 3; j++) {
			carry += (int64_t)x.digit[j] * sum_digit(in, i - x.first - j);
		}
		if (i >= c.first && i < c.first + 3) {
			carry += (int64_t)weight * c.digit[i - c.first];
		}
		out->digit[i + span] = carry % radix;
		carry /= radix;
	}
	while (first < i && !out->digit[first + span]) {
		first++;
	}
	while (first < i && !out->digit[i - 1 + span]) {
		i--;
	}
	out->first = first;
	out->end = i;
}

// Evaluate p^(order) / order! at x. The coefficient of x^(i - order)
// is binomial(i, order) * c[i]. No floating point products or sums.
static int polynomial_sign(const polynomial_factor *c, int degree, int order, double x, polynomial_sum *result) {
	polynomial_factor factor = split_factor(x);
	int weight[polynomial_degree_limit + 1];
	weight[order] = 1;
	for (int i = order + 1; i <= degree; i++) {
		weight[i] = (int64_t)weight[i - 1] * i / (i - order);
	}
	polynomial_sum scratch;
	polynomial_sum *in = &scratch, *out = result;
	if ((degree - order) % 2) {
		in = result;
		out = &scratch;
	}
	in->first = in->end = 0;
	for (int i = degree; i >= order; i--) {
		horner_step(out, in, factor, weight[i], c[i]);
		polynomial_sum *swap = in;
		in = out;
		out = swap;
	}
	int32_t top = sum_digit(result, result->end - 1);
	return (top > 0) - (top < 0);
}

static bool polynomial_less(const polynomial_sum *a, const polynomial_sum *b) {
	int first = a->first < b->first ? a->first : b->first;
	int end = a->end > b->end ? a->end : b->end;
	int64_t carry = 0;
	bool negative = false;
	for (int i = first; i < end || carry; i++) {
		carry += sum_digit(a, i) - sum_digit(b, i);
		int32_t digit = carry % radix;
		carry /= radix;
		if (digit) {
			negative = digit < 0;
		}
	}
	return negative;
}

// Consecutive keys in increasing numerical order, with a single zero.
// Midpoint subtraction is unsigned even across the full binary64 range.
static uint64_t point_key(double x) {
	uint64_t bits;
	memcpy(&bits, &x, sizeof(bits));
	uint64_t sign = UINT64_C(1) << 63;
	return bits & sign ? 0 - bits : bits + sign;
}

static double point_value(uint64_t key) {
	uint64_t sign = UINT64_C(1) << 63;
	uint64_t bits = key < sign ? 0 - key : key - sign;
	double x;
	memcpy(&x, &bits, sizeof(x));
	return x;
}

double indigo_polynomial_min_x(int coefficient_count, double *polynomial_coefficients, double low, double high, double tolerance) {
	if (coefficient_count <= 0 || !polynomial_coefficients || !isfinite(low) || !isfinite(high) || low > high || !isfinite(tolerance) || tolerance <= 0) {
		return NAN;
	}
	int degree = coefficient_count - 1;
	while (degree && polynomial_coefficients[degree] == 0) {
		degree--;
	}
	if (degree > polynomial_degree_limit) {
		return NAN;
	}
	polynomial_factor c[polynomial_degree_limit + 1];
	for (int i = 0; i <= degree; i++) {
		if (!isfinite(polynomial_coefficients[i])) {
			return NAN;
		}
		c[i] = split_factor(polynomial_coefficients[i]);
	}
	if (degree == 0 || low == high) {
		return low;
	}
	// Keep every cut. Each derivative of degree d adds at most 2d points.
	// Between cuts it is monotone, or there is no representable interior.
	enum { capacity = polynomial_degree_limit * (polynomial_degree_limit - 1) + 2 };
	uint64_t points[2][capacity];
	uint64_t *cuts = points[0], *next = points[1];
	cuts[0] = point_key(low);
	cuts[1] = point_key(high);
	int count = 2;
	polynomial_sum a, b;
	for (int order = degree - 1; order > 0; order--) {
		int n = 0;
		for (int i = 1; i < count; i++) {
			uint64_t l = cuts[i - 1], r = cuts[i];
			next[n++] = l;
			if (r - l <= 1) {
				continue;
			}
			int left = polynomial_sign(c, degree, order, point_value(l), &a);
			int right = polynomial_sign(c, degree, order, point_value(r), &a);
			if (left * right >= 0) {
				continue;
			}
			// Refine past the requested tolerance to avoid comparing
			// different wells at unequal accuracy. At most 64 halvings.
			while (r - l > 1) {
				uint64_t mid = l + (r - l) / 2;
				int sign = polynomial_sign(c, degree, order, point_value(mid), &a);
				if (!sign) {
					l = r = mid;
				} else if (sign == left) {
					l = mid;
				} else {
					r = mid;
				}
			}
			if (l > cuts[i - 1]) {
				next[n++] = l;
			}
			if (r > l && r < cuts[i]) {
				next[n++] = r;
			}
		}
		next[n++] = cuts[count - 1];
		count = n;
		uint64_t *swap = cuts;
		cuts = next;
		next = swap;
	}
	polynomial_sum *best = &a, *current = &b;
	double result = low;
	polynomial_sign(c, degree, 0, low, best);
	for (int i = 1; i < count; i++) {
		double x = point_value(cuts[i]);
		polynomial_sign(c, degree, 0, x, current);
		if (polynomial_less(current, best)) {
			result = x;
			polynomial_sum *swap = best;
			best = current;
			current = swap;
		}
	}
	return result;
}

/**
 Reprent polynomial as string
*/
void indigo_polynomial_string(int coefficient_count, double *polynomial_coefficients, char *polynomial_string) {
	char *p = polynomial_string;
	if (coefficient_count > 0) {
		p += sprintf(p, "y =");
	}
	for (int i = coefficient_count-1; i >= 0; i--) {
		if (i > 1) {
			p += sprintf(p, " %+.15e*x^%d", polynomial_coefficients[i], i);
		} else if (i == 1) {
			p += sprintf(p, " %+.15e*x", polynomial_coefficients[i]);
		} else {
			p += sprintf(p, " %+.15e", polynomial_coefficients[i]);
		}
	}
}
