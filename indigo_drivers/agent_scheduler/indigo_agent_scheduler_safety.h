// Copyright (c) 2026 Rumen G. Bogdanovski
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
// 3.0 by Rumen G. Bogdanovski <rumenastro@gmail.com>

/** INDIGO Scheduler agent safety: AGENT_AUX_SAFETY reduced to safe or unsafe, and the timing of the unsafe hold
 \file indigo_agent_scheduler_safety.h
 */

#ifndef agent_scheduler_safety_h
#define agent_scheduler_safety_h

#include <stdbool.h>
#include <time.h>

#include <indigo/indigo_bus.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The result of the safety evaluation, kept between the passes.
 */
typedef struct {
	// the time of the latest unsafe report, 0 = never; saved
	time_t last_unsafe;
	// the last evaluation: unsafe, unsafe because the information is missing, and the first safety information since the attach is awaited
	bool unsafe_now;
	bool unsafe_missing;
	bool safety_awaited;
	// the baseline of the ALERT count
	unsigned safety_alerts_seen;
} scheduler_safety;

/** AGENT_AUX_SAFETY of the Auxiliary Agent as observed: whether it is defined, whether it has reported Ok or Alert since the agent attached, the light of its SAFE item (IDLE when the item is absent) and the count of ALERT reports.
 */
typedef struct {
	bool defined;
	bool seen;
	indigo_property_state light;
	unsigned alerts;
} scheduler_safety_input;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** Reduces the input to safe or unsafe at time now and keeps the time of the latest unsafe report; missing information counts as unsafe when missing_is_unsafe is set. Returns true when unsafe_now, unsafe_missing or safety_awaited changed.
 */
extern bool scheduler_safety_evaluate(scheduler_safety *safety, const scheduler_safety_input *input, bool missing_is_unsafe, time_t now);

/** The seconds until the hold may end, safe_delay minutes after the latest unsafe report, 0 when it may end now.
 */
extern double scheduler_safety_hold_remaining(const scheduler_safety *safety, double safe_delay, time_t now);

/** The conditions are safe and have been safe for safe_delay minutes.
 */
extern bool scheduler_safety_hold_safe(const scheduler_safety *safety, double safe_delay, time_t now);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_safety_h */
