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
 \file indigo_agent_scheduler_phase.c
 */

#include "indigo_agent_scheduler_phase.h"

#define PHASE_BIT(phase)					(1u << (phase))
#define STOP_BIT(reason)					(1u << (reason))
#define ANY_STOP									(STOP_BIT(STOP_REASON_COUNT) - 1)
#define PROCESS_BIT(state)				(1u << (state))

// the run phase transitions of a task or hook run
const scheduler_phase_transition scheduler_phase_transitions[] = {
	// a task or hook is started
	{ PHASE_BIT(RUN_IDLE), 0, RUN_STARTING, 0 },
	// an eligible urgent task while a sequence started by hand runs; the hold begins while one runs
	{ PHASE_BIT(RUN_IDLE), 0, RUN_STOPPING, STOP_BIT(STOP_PREEMPT) | STOP_BIT(STOP_UNSAFE) },
	// the ok result, which confirms the start of the body's own sequence
	{ PHASE_BIT(RUN_STARTING), 0, RUN_RUNNING, 0 },
	// the busy result of a run the wrapper refused, the error result before a start, the deadline without a start
	{ PHASE_BIT(RUN_STARTING), 0, RUN_IDLE, 0 },
	// the error result after the start, the deadline after a Busy transition
	{ PHASE_BIT(RUN_STARTING), 0, RUN_STOPPING, STOP_BIT(STOP_FAILURE) },
	// ABORT, the delete of the running task, the hold (not for the shutdown, night end and unsafe hooks), ABORT_TASK of a running task
	{ PHASE_BIT(RUN_STARTING) | PHASE_BIT(RUN_RUNNING), 0, RUN_STOPPING, STOP_BIT(STOP_ABORT) | STOP_BIT(STOP_DELETE) | STOP_BIT(STOP_UNSAFE) | STOP_BIT(STOP_ABORT_TASK) },
	// the sequence ended, Ok as a success and Alert as a failure; the Scripting Agent or the library is gone
	{ PHASE_BIT(RUN_RUNNING), 0, RUN_IDLE, 0 },
	// an eligible urgent task preempts a task that is not urgent
	{ PHASE_BIT(RUN_RUNNING), 0, RUN_STOPPING, STOP_BIT(STOP_PREEMPT) },
	// a preemption becomes an abort on ABORT, an unsafe stop on the hold
	{ PHASE_BIT(RUN_STOPPING), STOP_BIT(STOP_PREEMPT), RUN_STOPPING, STOP_BIT(STOP_ABORT) | STOP_BIT(STOP_UNSAFE) },
	// ABORT wins over ABORT_TASK
	{ PHASE_BIT(RUN_STOPPING), STOP_BIT(STOP_ABORT_TASK), RUN_STOPPING, STOP_BIT(STOP_ABORT) },
	// any stop becomes a delete on the delete of the running task
	{ PHASE_BIT(RUN_STOPPING), ANY_STOP, RUN_STOPPING, STOP_BIT(STOP_DELETE) },
	// the sequence and the agents are idle; the busy result of a run the wrapper refused, which ends a stop begun while it was starting without a run; the deadline, after which the scheduler stops Alert
	{ PHASE_BIT(RUN_STOPPING), ANY_STOP, RUN_IDLE, 0 }
};

const int scheduler_phase_transition_count = (int)(sizeof(scheduler_phase_transitions) / sizeof(scheduler_phase_transitions[0]));

bool scheduler_phase_transition_listed(run_phase from, stop_reason from_stop, run_phase to, stop_reason to_stop) {
	if (from == to && (from != RUN_STOPPING || from_stop == to_stop)) {
		return true;
	}
	for (int i = 0; i < scheduler_phase_transition_count; i++) {
		const scheduler_phase_transition *transition = scheduler_phase_transitions + i;
		if ((transition->from & PHASE_BIT(from)) && (from != RUN_STOPPING || (transition->from_stops & STOP_BIT(from_stop))) && transition->to == to && (to != RUN_STOPPING || (transition->to_stops & STOP_BIT(to_stop)))) {
			return true;
		}
	}
	return false;
}

// the process transitions: started, stop requested and the unsafe hold
const scheduler_process_transition scheduler_process_transitions[] = {
	// START, safe for SAFE_DELAY
	{ PROCESS_BIT(PROCESS_STOPPED), PROCESS_RUNNING },
	// START otherwise, the start waits for safe conditions
	{ PROCESS_BIT(PROCESS_STOPPED), PROCESS_HOLD_START },
	// unsafe at a pass
	{ PROCESS_BIT(PROCESS_RUNNING), PROCESS_HOLD_RUN },
	// safe for SAFE_DELAY at a decision
	{ PROCESS_BIT(PROCESS_HOLD_START) | PROCESS_BIT(PROCESS_HOLD_RUN), PROCESS_RUNNING },
	// GRACEFUL_STOP, ABORT, a failed night start, resume, safe or unsafe hook
	{ PROCESS_BIT(PROCESS_RUNNING) | PROCESS_BIT(PROCESS_HOLD_START) | PROCESS_BIT(PROCESS_HOLD_RUN) | PROCESS_BIT(PROCESS_AUTOMATIC_STOP), PROCESS_STOP_REQUESTED },
	// all tasks finished
	{ PROCESS_BIT(PROCESS_RUNNING), PROCESS_AUTOMATIC_STOP },
	// a task becomes runnable before the shutdown hook ran, also after the hold began
	{ PROCESS_BIT(PROCESS_AUTOMATIC_STOP), PROCESS_RUNNING },
	{ PROCESS_BIT(PROCESS_AUTOMATIC_STOP), PROCESS_HOLD_RUN },
	// START before the stop completed, for example while the shutdown hook runs
	{ PROCESS_BIT(PROCESS_STOP_REQUESTED) | PROCESS_BIT(PROCESS_AUTOMATIC_STOP), PROCESS_RUNNING },
	{ PROCESS_BIT(PROCESS_STOP_REQUESTED) | PROCESS_BIT(PROCESS_AUTOMATIC_STOP), PROCESS_HOLD_START },
	{ PROCESS_BIT(PROCESS_STOP_REQUESTED) | PROCESS_BIT(PROCESS_AUTOMATIC_STOP), PROCESS_HOLD_RUN },
	// the shutdown hook finished or none can run; a failed startup hook; the stop timeout
	{ PROCESS_BIT(PROCESS_RUNNING) | PROCESS_BIT(PROCESS_HOLD_START) | PROCESS_BIT(PROCESS_HOLD_RUN) | PROCESS_BIT(PROCESS_STOP_REQUESTED) | PROCESS_BIT(PROCESS_AUTOMATIC_STOP), PROCESS_STOPPED }
};

const int scheduler_process_transition_count = (int)(sizeof(scheduler_process_transitions) / sizeof(scheduler_process_transitions[0]));

bool scheduler_process_transition_listed(scheduler_process_state from, scheduler_process_state to) {
	if (from == to) {
		return true;
	}
	for (int i = 0; i < scheduler_process_transition_count; i++) {
		if ((scheduler_process_transitions[i].from & PROCESS_BIT(from)) && scheduler_process_transitions[i].to == to) {
			return true;
		}
	}
	return false;
}

scheduler_process_state scheduler_process_state_of(bool started, bool stop_requested, bool automatic_stop, hold_kind hold) {
	if (!started) {
		return PROCESS_STOPPED;
	}
	if (stop_requested) {
		return automatic_stop ? PROCESS_AUTOMATIC_STOP : PROCESS_STOP_REQUESTED;
	}
	if (hold == HOLD_START) {
		return PROCESS_HOLD_START;
	}
	return hold == HOLD_RUN ? PROCESS_HOLD_RUN : PROCESS_RUNNING;
}

const char *scheduler_current_state_names[CURRENT_STATE_COUNT] = { "IDLE", "STARTING", "RUNNING", "HOOK", "STOPPING", "PAUSED", "UNSAFE_HOLD", "STANDBY", "WAITING" };

// a stop requested waits for the running task or runs the shutdown hook; the waits for the Scripting Agent and Sequencer.js precede the start of every run
scheduler_current_state scheduler_current_state_of(scheduler_process_state process, bool paused, run_phase phase, run_kind kind, bool scripting_ready, bool standby) {
	if (process == PROCESS_STOPPED) {
		return SCHEDULER_IDLE;
	}
	if (phase == RUN_STOPPING || process == PROCESS_STOP_REQUESTED || process == PROCESS_AUTOMATIC_STOP) {
		return SCHEDULER_STOPPING;
	}
	if (paused) {
		return SCHEDULER_PAUSED;
	}
	if (phase == RUN_STARTING || (phase == RUN_IDLE && !scripting_ready)) {
		return SCHEDULER_STARTING;
	}
	if (phase == RUN_RUNNING) {
		return kind == RUN_TASK ? SCHEDULER_RUNNING : SCHEDULER_HOOK;
	}
	if (process == PROCESS_HOLD_START || process == PROCESS_HOLD_RUN) {
		return SCHEDULER_UNSAFE_HOLD;
	}
	return standby ? SCHEDULER_STANDBY : SCHEDULER_WAITING;
}
