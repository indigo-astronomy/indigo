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

/** INDIGO Scheduler agent run phase and process transitions: the tables the executor checks every transition against
 \file indigo_agent_scheduler_phase.h
 */

#ifndef agent_scheduler_phase_h
#define agent_scheduler_phase_h

#include <stdbool.h>

#include "indigo_agent_scheduler_task.h"
#include "indigo_agent_scheduler_select.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RUN_PHASE_COUNT						4
#define STOP_REASON_COUNT					5

// the unsafe hold: none, a START postponed until the conditions are safe, or entered while the scheduler runs
typedef enum {
	HOLD_NONE = 0,
	HOLD_START,
	HOLD_RUN
} hold_kind;

/** The state of the scheduler process, derived from whether it is started, a stop is requested (by the scheduler itself when all tasks finished) and the unsafe hold.
 */
typedef enum {
	PROCESS_STOPPED = 0,
	PROCESS_RUNNING,
	PROCESS_HOLD_START,
	PROCESS_HOLD_RUN,
	PROCESS_STOP_REQUESTED,
	PROCESS_AUTOMATIC_STOP
} scheduler_process_state;

#define PROCESS_STATE_COUNT				6

/** A row of the run phase transition table: the phases it applies to as a mask of 1 << phase, the stop reasons of a STOPPING phase it applies to as a mask of 1 << reason (0 when from has no STOPPING), the new phase and the stop reasons it may have when it is STOPPING (0 otherwise).
 */
typedef struct {
	unsigned from;
	unsigned from_stops;
	run_phase to;
	unsigned to_stops;
} scheduler_phase_transition;

/** A row of the process transition table: the states it applies to as a mask of 1 << state and the new state.
 */
typedef struct {
	unsigned from;
	scheduler_process_state to;
} scheduler_process_transition;

// the functions and data are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The run phase transition table; every change of the phase or of the stop reason of a STOPPING phase the executor makes is listed, checked by assert().
 */
extern const scheduler_phase_transition scheduler_phase_transitions[];
extern const int scheduler_phase_transition_count;

/** Whether the table lists the change from phase from with stop reason from_stop to phase to with stop reason to_stop; a stop reason counts only in the STOPPING phase. A change that changes nothing is always listed.
 */
extern bool scheduler_phase_transition_listed(run_phase from, stop_reason from_stop, run_phase to, stop_reason to_stop);

/** The process transition table; every change of the process state the executor and the commands make is listed, checked by assert().
 */
extern const scheduler_process_transition scheduler_process_transitions[];
extern const int scheduler_process_transition_count;

/** Whether the table lists the change from state from to state to. A change that changes nothing is always listed.
 */
extern bool scheduler_process_transition_listed(scheduler_process_state from, scheduler_process_state to);

/** The process state of a scheduler: stopped when not started, else a requested stop (automatic or not), else the hold, else running.
 */
extern scheduler_process_state scheduler_process_state_of(bool started, bool stop_requested, bool automatic_stop, hold_kind hold);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_phase_h */
