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
 \file indigo_agent_scheduler_safety.c
 */

#include "indigo_agent_scheduler_safety.h"

// reduces AGENT_AUX_SAFETY of the Auxiliary Agent to safe or unsafe and keeps the time of the latest unsafe report; runs at every pass, also while the scheduler is stopped
bool scheduler_safety_evaluate(scheduler_safety *safety, const scheduler_safety_input *input, bool missing_is_unsafe, time_t now) {
	// IDLE is no information, BUSY is no safety value; both count as missing like an absent property
	bool missing = !input->defined || input->light == INDIGO_IDLE_STATE || input->light == INDIGO_BUSY_STATE;
	// an ALERT reverted to OK between two passes still counts
	bool alerted = input->light == INDIGO_ALERT_STATE || input->alerts != safety->safety_alerts_seen;
	bool unsafe = alerted || (missing && missing_is_unsafe);
	safety->safety_alerts_seen = input->alerts;
	// before the first Ok or Alert since the attach, e.g. after a restart, the scheduler holds until the safety is available, but the wait starts no SAFE_DELAY
	bool awaited = unsafe && !alerted && !input->seen;
	if (unsafe && !awaited) {
		safety->last_unsafe = now;
	}
	bool unsafe_missing = unsafe && !alerted;
	if (unsafe != safety->unsafe_now || unsafe_missing != safety->unsafe_missing || awaited != safety->safety_awaited) {
		safety->unsafe_now = unsafe;
		safety->unsafe_missing = unsafe_missing;
		safety->safety_awaited = awaited;
		return true;
	}
	return false;
}

// the seconds until the hold may end, SAFE_DELAY after the latest unsafe report
double scheduler_safety_hold_remaining(const scheduler_safety *safety, double safe_delay, time_t now) {
	double remaining = (double)(safety->last_unsafe - now) + safe_delay * 60;
	return remaining > 0 ? remaining : 0;
}

// the conditions have been safe for SAFE_DELAY
bool scheduler_safety_hold_safe(const scheduler_safety *safety, double safe_delay, time_t now) {
	return !safety->unsafe_now && scheduler_safety_hold_remaining(safety, safe_delay, now) <= 0;
}
