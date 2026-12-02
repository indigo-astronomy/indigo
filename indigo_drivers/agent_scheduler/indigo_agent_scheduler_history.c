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

/** INDIGO Scheduler agent run results and the saved safety
 \file indigo_agent_scheduler_history.c
 */

#define DRIVER_NAME	"indigo_agent_scheduler"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <indigo/indigo_driver.h>
#include <indigo/indigo_uni_io.h>

#include "indigo_agent_scheduler_history.h"

const char *run_result_names[] = { "succeeded", "failed", "preempted", "aborted", "unsafe" };

scheduler_record_state run_result_state(run_result result) {
	return (scheduler_record_state)(RECORD_SUCCEEDED + result);
}

// -------------------------------------------------------------------------------- Saved safety

void scheduler_safety_text(time_t last_unsafe, bool unsafe, char *text, size_t size) {
	if (last_unsafe == 0) {
		*text = 0;
		return;
	}
	char iso[SCHEDULER_ISO_SIZE];
	scheduler_time_to_iso(last_unsafe, iso, sizeof(iso));
	snprintf(text, size, "%s %s", unsafe ? "unsafe" : "safe", iso);
}

bool scheduler_safety_restore(const char *text, time_t now, bool *saved_unsafe, time_t *last_unsafe) {
	char state[16], iso[32];
	time_t saved;
	if (sscanf(text, "%15s %31s", state, iso) != 2 || !scheduler_iso_to_time(iso, &saved)) {
		return false;
	}
	bool unsafe = !strcmp(state, "unsafe");
	if ((!unsafe && strcmp(state, "safe")) || saved <= 0) {
		return false;
	}
	// the conditions while the server was down are unknown, an unsafe save counts as unsafe until now
	*saved_unsafe = unsafe;
	*last_unsafe = unsafe ? now : saved;
	return true;
}
