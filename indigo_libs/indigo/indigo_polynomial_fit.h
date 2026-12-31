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
 \file indigo_polynomial_fit.h
 */

#ifndef indigo_polynomial_fit_h
#define indigo_polynomial_fit_h

#if defined(INDIGO_WINDOWS)
#if defined(INDIGO_WINDOWS_DLL)
#define INDIGO_EXTERN __declspec(dllexport)
#else
#define INDIGO_EXTERN __declspec(dllimport)
#endif
#else
#define INDIGO_EXTERN extern
#endif

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Computes polynomial coefficients that best fit a set of input points using Least Squares.
 *
 * \param point_count - number of points
 * \param x_values - array of x values
 * \param y_values - array of y values
 * \param coefficient_count - number of coefficients (order + 1)
 * \param polynomial_coefficients - array of coefficients (order + 1)
 *
 * polynomial_coefficients[0..order] - indexed by term (the (coef*x^3) is polynomial_coefficients[3])
 *
 * Returns 0 if success.
 */
INDIGO_EXTERN int indigo_polynomial_fit(int point_count, double *x_values, double *y_values, int coefficient_count, double *polynomial_coefficients);

/**
 * Calculate polynomial value for a given x
 *
 * \param x - x value
 * \param coefficient_count - number of coefficients (order + 1)
 * \param polynomial_coefficients - array of coefficients (order + 1)
 */
INDIGO_EXTERN double indigo_polynomial_value(double x, int coefficient_count, double *polynomial_coefficients);

/**
 * Calculate polynomial derivative (returns a polinomial of degree - 1)
 *
 * \param coefficient_count - number of coefficients (order + 1)
 * \param polynomial_coefficients - array of coefficients (order + 1)
 * \param derivative_coefficients - array of the coefficients of the first derivative (order)
 */
INDIGO_EXTERN void indigo_polynomial_derivative(int coefficient_count, double *polynomial_coefficients, double *derivative_coefficients);

/**
 * Calculate polynomial extremums (minimums and maximums)
 * NOTE: Works for polynomials of order 2 and 3 only

 * \param coefficient_count - number of coefficients (order + 1)
 * \param polynomial_coefficients - array of coefficients (order + 1)
 * \param extremums - array of the extremums
 */
INDIGO_EXTERN int indigo_polynomial_extremums(int coefficient_count, double *polynomial_coefficients, double *extremums);

/**
 * Return the smallest representable x minimizing the polynomial on the
 * closed binary64 grid [low, high]. A constant polynomial returns low.
 * Coefficients in ascending powers are interpreted exactly as supplied,
 * including any rounding already introduced by fitting. The effective
 * degree after trimming high zero coefficients must be at most 32.
 *
 * Successive derivatives partition the interval into monotone pieces.
 * Bisection preserves both neighbors of a zero between grid points. Exact
 * radix arithmetic compares signs and candidate values even when evaluating
 * with indigo_polynomial_value() would overflow or round to a tie.
 *
 * tolerance is an absolute x resolution, finite and strictly positive.
 * To compare distinct wells the search always refines through that target
 * to adjacent doubles, even for an interval shorter than tolerance.
 * A representable real global minimizer is therefore found exactly. When
 * the real optimum lies between doubles, grid spacing can exceed tolerance
 * and a different well can win on the grid. In that case there is no
 * general distance bound to the real minimizer.
 *
 * Requires IEEE binary64 with gradual underflow and the same byte order
 * as uint64_t. Returns NaN for null coefficients, nonpositive count,
 * unsupported degree, nonfinite inputs, low > high or invalid tolerance.
 */
INDIGO_EXTERN double indigo_polynomial_min_x(int coefficient_count, double* polynomial_coefficients, double low, double high, double tolerance);

/**
 * Converts the polynomial coefficients into a string representation.
 *
 * \param coefficient_count The number of coefficients in the polynomial.
 * \param polynomial_coefficients An array of polynomial coefficients.
 * \param polynomial_string The buffer to store the string representation of the polynomial.
 */
INDIGO_EXTERN void indigo_polynomial_string(int coefficient_count, double *polynomial_coefficients, char *polynomial_string);

#ifdef __cplusplus
}
#endif

#endif /* indigo_polynomial_fit_h */
