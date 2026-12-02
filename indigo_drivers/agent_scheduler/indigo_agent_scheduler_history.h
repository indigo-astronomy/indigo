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
 \file indigo_agent_scheduler_history.h
 */

#ifndef agent_scheduler_history_h
#define agent_scheduler_history_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_records.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_URGENT_COUNT					1000000

typedef enum {
	RESULT_SUCCEEDED = 0,
	RESULT_FAILED,
	RESULT_PREEMPTED,
	RESULT_ABORTED,
	RESULT_UNSAFE
} run_result;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The names of the run results, used in messages.
 */
extern const char *run_result_names[];

/** The state of the record of a run that ended with the result.
 */
extern scheduler_record_state run_result_state(run_result result);

/** The SAFETY item of AGENT_SCHEDULER_RESTORE_STATE: "unsafe <time>" when the conditions were unsafe at the save, "safe <time>" otherwise, with the time of the latest unsafe report in ISO 8601 UTC ("2026-12-01T18:02:15Z"); empty when the conditions have never been unsafe.
 */
extern void scheduler_safety_text(time_t last_unsafe, bool unsafe, char *text, size_t size);

/** Restore the SAFETY item: "unsafe" sets saved_unsafe and last_unsafe to now, because the conditions while the server was down are unknown; "safe" sets last_unsafe to the saved time. An empty or invalid value leaves both unchanged and returns false.
 */
extern bool scheduler_safety_restore(const char *text, time_t now, bool *saved_unsafe, time_t *last_unsafe);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_history_h */
