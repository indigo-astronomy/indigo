// Copyright (c) 2026 CloudMakers, s. r. o.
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
// 3.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO Planner agent, planning: the COMPACT and ALTITUDE strategies, the meridian flip, record reuse and withdrawal,
 and the reasons (6)
 \file indigo_agent_planner_plan.c
 */

// Pure computation on the task store handed in: no bus calls, no shared mutable state, no wall clock. The caller
// serializes it with every other mutation of the store (the device queue, design 2.2).
//
// A run has four steps:
// 1. settle: window expiry, retry pending failures and surplus PLANNED records (4.6, 4.7);
// 2. prepare: the candidates of 6.1 with their duration, sky track, feasible spans, earliest start and slots, and the
//    occupied time of RUNNING executions, reserved night hook time and the forecast runs of the urgent tasks (6.1);
// 3. place: the strategy fills each candidate's list of starts: COMPACT always, and ALTITUDE, when selected, improves
//    that COMPACT placement by a bounded local search and writes its result back into the same lists;
// 4. commit: the starts are assigned to the task's records in record order with their flip flags, unassigned PLANNED
//    records are withdrawn and the reasons are derived.
// Every step may be aborted between placements; the snapshot taken first then restores every record.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigo_align.h>
#include <indigo/indigocat/indigocat_dynamical_time.h>

#include "indigo_agent_planner_internal.h"

#define NO_TIME		((time_t)-1)
#define EPSILON		1						// 10^-6 of J in its unit of millionths: a move is kept when J rises by more (6.5)

// [start, end) in seconds, occupied by a RUNNING execution, reserved hook time or a placed execution.
typedef struct {
	time_t start, end;
} plan_interval;

// An ordinary task that takes part in the run (6.1) and its placement.
typedef struct {
	planner_task *task;
	time_t duration;							// effective duration, whole seconds
	planner_sky_track *track;
	planner_sky_span *spans;
	int span_count;
	time_t earliest;							// the retry delay and the spacing after the previous start (4.6, 6.3)
	time_t first_earliest;				// earliest before the first placement, for the reasons
	int slots;										// P + O: the executions to place, in record order
	int placed;
	time_t *start;								// the placed starts in time order
	time_t *latest;								// their latest admissible starts
	int *record;									// the index of the PLANNED record a start was kept for, -1 for any record
	bool exhausted;								// no further start exists on this priority level
	time_t quality_at;						// the instant of the cached quality, NO_TIME without one
	long quality;									// quality at that instant, in thousandths
	double *prefix;								// ALTITUDE: prefix sums of the point quality over the grid, NULL without a target
} plan_candidate;

// The forecast run of an urgent task.
typedef struct {
	const planner_task *task;
	time_t start, end;
} plan_reservation;

typedef struct {
	planner_task *task;
	planner_execution *execution;
	int count;
	char reason[INDIGO_VALUE_SIZE];
} plan_snapshot;

typedef struct {
	const planner_plan_settings *settings;
	time_t t0;
	planner_horizon horizon;
	planner_sky_ephemeris ephemeris;	// for the reachability of the orbits, then taken over by the grid
	planner_sky_grid *grid;
	plan_interval *occupied;			// sorted by start
	int occupied_count, occupied_allocated;
	plan_interval *fixed;					// the occupied time before placement: RUNNING executions, reserved hook time and urgent runs
	int fixed_count;
	plan_candidate *candidate;
	int candidate_count;
	plan_candidate *urgent;				// the urgent tasks that can run, for their forecast
	int urgent_count;
	plan_reservation *reserved;		// the forecast urgent runs in start order
	int reserved_count, reserved_allocated;
	time_t resume_end;						// in standby: when the RESUME hooks before the first execution are over, 0 without
	planner_plan_abort aborted;
	void *context;
	planner_plan_result *result;
} plan_run;

// -------------------------------------------------------------------------------- Helpers

static void add_message(planner_plan_result *result, const char *format, const char *uuid, const char *text) {
	char message[INDIGO_VALUE_SIZE];
	snprintf(message, sizeof(message), format, uuid, text);
	result->messages = indigo_safe_realloc(result->messages, (result->message_count + 1) * sizeof(char *));
	result->messages[result->message_count++] = indigo_safe_malloc_copy(strlen(message) + 1, message);
}

static bool run_aborted(plan_run *run) {
	return run->aborted != NULL && run->aborted(run->context);
}

static void withdraw_planned(planner_task *task) {
	for (int i = task->execution_count - 1; i >= 0; i--) {
		if (task->execution[i].state == PLANNER_PLANNED) {
			planner_task_withdraw(task, i);
		}
	}
}

static void occupy(plan_run *run, time_t start, time_t end) {
	if (end <= start) {
		return;
	}
	if (run->occupied_count == run->occupied_allocated) {
		run->occupied_allocated = run->occupied_allocated ? 2 * run->occupied_allocated : 16;
		run->occupied = indigo_safe_realloc(run->occupied, run->occupied_allocated * sizeof(plan_interval));
	}
	int index = run->occupied_count;
	while (index > 0 && run->occupied[index - 1].start > start) {
		run->occupied[index] = run->occupied[index - 1];
		index--;
	}
	run->occupied[index].start = start;
	run->occupied[index].end = end;
	run->occupied_count++;
}

// -------------------------------------------------------------------------------- Snapshot (6.7: ABORT restores the records)

static plan_snapshot *take_snapshots(planner_store *store) {
	plan_snapshot *snapshots = indigo_safe_malloc((store->count + 1) * sizeof(plan_snapshot));
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		snapshots[i].task = task;
		snapshots[i].count = task->execution_count;
		snapshots[i].execution = task->execution_count ? indigo_safe_malloc_copy(task->execution_count * sizeof(planner_execution), task->execution) : NULL;
		planner_copy_value(snapshots[i].reason, sizeof(snapshots[i].reason), task->reason);
	}
	return snapshots;
}

static void restore_snapshots(plan_snapshot *snapshots, int count) {
	for (int i = 0; i < count; i++) {
		planner_task *task = snapshots[i].task;
		indigo_safe_free(task->execution);
		task->execution = snapshots[i].execution;
		task->execution_count = task->execution_allocated = snapshots[i].count;
		planner_copy_value(task->reason, sizeof(task->reason), snapshots[i].reason);
		snapshots[i].execution = NULL;
	}
}

static bool record_removed(const plan_snapshot *snapshot) {
	for (int i = 0; i < snapshot->count; i++) {
		bool found = false;
		for (int j = 0; j < snapshot->task->execution_count && !found; j++) {
			found = !strcmp(snapshot->execution[i].uuid, snapshot->task->execution[j].uuid);
		}
		if (!found) {
			return true;
		}
	}
	return false;
}

static void free_snapshots(plan_snapshot *snapshots, int count) {
	for (int i = 0; i < count; i++) {
		indigo_safe_free(snapshots[i].execution);
	}
	indigo_safe_free(snapshots);
}

// -------------------------------------------------------------------------------- Candidates (6.1)

static bool has_script_error(const planner_task *task) {
	return task->estimate_state == PLANNER_ESTIMATE_SCRIPT_ERROR && task->estimate_body == task->body_hash;
}

bool planner_plan_is_candidate(const planner_task *task) {
	if (task->kind != PLANNER_ORDINARY || !task->enabled || has_script_error(task)) {
		return false;
	}
	planner_counts counts;
	planner_task_counts(task, &counts);
	return counts.planned + counts.outstanding > 0;
}

// The seam where planning awaits estimates (6.1, 6.6): a candidate, or an urgent task with outstanding executions, whose
// forecast needs its duration, whose duration would come from an estimate of its current body that has been requested and
// not answered. A failed estimate is not pending; it is retried only when a Scripting Agent with the embedded library
// appears.
bool planner_plan_estimate_pending(const planner_task *task) {
	bool needed = planner_plan_is_candidate(task);
	if (task->kind == PLANNER_URGENT && task->enabled && !has_script_error(task)) {
		planner_counts counts;
		planner_task_counts(task, &counts);
		needed = counts.outstanding > 0;
	}
	if (!needed || task->estimate_state == PLANNER_ESTIMATE_FAILED) {
		return false;
	}
	planner_duration_source source;
	planner_task_duration(task, &source);
	return source == PLANNER_DURATION_DEFAULT && (task->estimate_state == PLANNER_ESTIMATE_NONE || task->estimate_body != task->body_hash);
}

// The earliest next start at or after t0, from the latest actual start of the task and the time of its latest retried
// failure (4.6, 6.3).
time_t planner_plan_earliest(const planner_task *task, time_t t0) {
	time_t earliest = t0;
	for (int i = 0; i < task->execution_count; i++) {
		const planner_execution *execution = task->execution + i;
		time_t start = execution->start ? execution->start : execution->started;
		if (task->spacing > 0 && start > 0 && (execution->state == PLANNER_RUNNING || execution->state == PLANNER_SUCCEEDED || execution->state == PLANNER_FAILED)) {
			time_t spaced = start + (time_t)llround(task->spacing * 60.0);
			if (spaced > earliest) {
				earliest = spaced;
			}
		}
		if (task->retry_after > 0 && execution->state == PLANNER_FAILED && execution->disposition == PLANNER_RETRIED && execution->timestamp > 0) {
			time_t delayed = execution->timestamp + (time_t)llround(task->retry_after * 60.0);
			if (delayed > earliest) {
				earliest = delayed;
			}
		}
	}
	return earliest;
}

static time_t effective_duration(const planner_task *task) {
	time_t duration = (time_t)llround(planner_task_duration(task, NULL));
	return duration > 0 ? duration : 1;
}

#define RUNNING_MARGIN		60		// seconds a RUNNING execution past its expected end still occupies after t0

// The time RUNNING executions occupy and the night hook time reserved at the night boundaries (6.1, 9.2). A RUNNING
// execution that has run past its expected end has not ended: it occupies the time until a minute after t0.
static void occupy_fixed(plan_run *run, planner_store *store) {
	time_t night_start_reserve = 0, night_end_reserve = 0, running_end = 0;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		for (int j = 0; j < task->execution_count; j++) {
			planner_execution *execution = task->execution + j;
			if (execution->state == PLANNER_RUNNING) {
				time_t start = execution->start ? execution->start : execution->started;
				time_t end = start + effective_duration(task);
				if (end < run->t0 + RUNNING_MARGIN) {
					end = run->t0 + RUNNING_MARGIN;
				}
				occupy(run, start, end);
				if (end > running_end) {
					running_end = end;
				}
			}
		}
		// The reservation is the explicit @duration of the hook (3.2); a hook without one reserves nothing.
		if (task->kind == PLANNER_HOOK && task->enabled && task->duration_set > 0) {
			time_t duration = (time_t)llround(task->duration_set);
			if (task->trigger_mask & (1u << PLANNER_TRIGGER_NIGHT_START)) {
				night_start_reserve += duration;
			}
			if (task->trigger_mask & (1u << PLANNER_TRIGGER_NIGHT_END)) {
				night_end_reserve += duration;
			}
		}
	}
	const planner_night *night = &run->horizon.night;
	if (run->horizon.no_night || !night->found) {
		return;
	}
	// In EXECUTE_PLAN nothing is reserved at the start of a night whose NIGHT_START occurrence has begun: its hooks run as
	// RUNNING records or have ended. In a night that started before t0 without it, the occurrence runs right after t0, and
	// in either night not before the RUNNING executions have ended: the executor starts hooks only between executions.
	if (!night->open_start && !(run->settings->executing && planner_sky_same_night(night, run->settings->night_start_done, run->settings->night_done_end))) {
		time_t start = night->start;
		if (run->settings->executing) {
			if (start < run->t0) {
				start = run->t0;
			}
			if (start < running_end) {
				start = running_end;
			}
		}
		occupy(run, start, start + night_start_reserve);
	}
	if (!night->open_end) {
		occupy(run, night->end - night_end_reserve, night->end);
	}
}

// In standby the executor runs the RESUME hooks before it starts the first execution (9.2): the end of their time from t0,
// 0 without. A NIGHT_START occurrence with hooks still to come ends the standby itself. The time only counts against the
// first forecast urgent start (clear_urgent()): the hooks may take less, so it never occupies anything.
static time_t resume_end(const plan_run *run, const planner_store *store) {
	const planner_night *night = &run->horizon.night;
	time_t end = run->settings->resume_lead > 0 ? run->t0 + run->settings->resume_lead : 0;
	if (!run->horizon.no_night && night->found && !night->open_start && !planner_sky_same_night(night, run->settings->night_start_done, run->settings->night_done_end) && planner_hook_declared(store, PLANNER_TRIGGER_NIGHT_START) && night->start < end) {
		end = night->start;
	}
	return end;
}

// -------------------------------------------------------------------------------- Feasibility (6.3)

// The span of the candidate that contains the run [start, start + duration], or NULL.
static const planner_sky_span *span_of(const plan_candidate *candidate, time_t start) {
	for (int i = 0; i < candidate->span_count; i++) {
		const planner_sky_span *span = candidate->spans + i;
		if (span->start <= start && start + candidate->duration <= span->end) {
			return span;
		}
	}
	return NULL;
}

// The start, or that of the first forecast urgent run when the execution, dispatched at start after the RESUME hooks but no
// later than its latest start in the span, would still run by then. The check at the dispatch (9.2 step 10) is the same.
static time_t clear_urgent(const plan_run *run, const plan_candidate *candidate, const planner_sky_span *span, time_t start) {
	time_t latest = span->end - candidate->duration, begin = run->resume_end < latest ? run->resume_end : latest;
	if (run->reserved_count > 0 && start < begin && start < run->reserved[0].start && begin + candidate->duration > run->reserved[0].start) {
		return run->reserved[0].start;
	}
	return start;
}

// The earliest start at or after from whose run lies in one feasible span and overlaps no occupied time, or NO_TIME.
static time_t earliest_start(plan_run *run, const plan_candidate *candidate, time_t from) {
	time_t duration = candidate->duration;
	for (int i = 0; i < candidate->span_count; i++) {
		const planner_sky_span *span = candidate->spans + i;
		time_t start = clear_urgent(run, candidate, span, from > span->start ? from : span->start);
		// The intervals are sorted by start and the start only advances, so one pass passes every overlap.
		for (int j = 0; j < run->occupied_count && run->occupied[j].start < start + duration && start + duration <= span->end; j++) {
			if (run->occupied[j].end > start) {
				start = run->occupied[j].end;
			}
		}
		if (start + duration <= span->end) {
			return start;
		}
	}
	return NO_TIME;
}

// The latest admissible start: the last start of the feasible run that contains the placed start (6.3).
static time_t latest_start(const plan_candidate *candidate, time_t start) {
	const planner_sky_span *span = span_of(candidate, start);
	time_t latest = span != NULL ? span->end - candidate->duration : start;
	return latest > start ? latest : start;
}

// -------------------------------------------------------------------------------- Ordering criteria (6.4)

// Quality in thousandths, so that differences in the last bits of a platform's floating point never decide.
static long candidate_quality(plan_candidate *candidate, time_t start) {
	if (candidate->quality_at != start) {
		candidate->quality = lround(planner_sky_quality(candidate->track, start, start + candidate->duration) * 1000.0);
		candidate->quality_at = start;
	}
	return candidate->quality;
}

// The feasible start minutes left in the horizon from the instant on: grid points whose run lies in a span.
static long candidate_slack(const plan_run *run, const plan_candidate *candidate, time_t from) {
	long slack = 0;
	time_t t0 = run->grid->start;
	for (int i = 0; i < candidate->span_count; i++) {
		const planner_sky_span *span = candidate->spans + i;
		time_t low = from > span->start ? from : span->start;
		time_t high = span->end - candidate->duration;
		if (high < low) {
			continue;
		}
		long first = (long)((low - t0 + PLANNER_SKY_STEP - 1) / PLANNER_SKY_STEP);
		long last = (long)((high - t0) / PLANNER_SKY_STEP);
		if (last >= first) {
			slack += last - first + 1;
		}
	}
	return slack;
}

// Negative when a goes first at the instant: setting soonest, altitude quality, slack, @created, UUID (criteria 2-6).
static int compare_candidates(const plan_run *run, plan_candidate *a, plan_candidate *b, time_t start) {
	time_t a_end = span_of(a, start)->end, b_end = span_of(b, start)->end;
	if (a_end != b_end) {
		return a_end < b_end ? -1 : 1;
	}
	long a_quality = candidate_quality(a, start), b_quality = candidate_quality(b, start);
	if (a_quality != b_quality) {
		return a_quality > b_quality ? -1 : 1;
	}
	long a_slack = candidate_slack(run, a, start), b_slack = candidate_slack(run, b, start);
	if (a_slack != b_slack) {
		return a_slack < b_slack ? -1 : 1;
	}
	if (a->task->created != b->task->created) {
		return a->task->created < b->task->created ? -1 : 1;
	}
	return strcmp(a->task->uuid, b->task->uuid);
}

// -------------------------------------------------------------------------------- Forecast of the urgent runs (6.1, 8.1)

// The earliest start of the urgent task at or after from: its run lies in one feasible span and its start in no fixed
// interval, because the executor starts nothing during a run or a hook. The run itself may extend over a later one.
static time_t urgent_start(const plan_run *run, const plan_candidate *urgent, time_t from) {
	for (int i = 0; i < urgent->span_count; i++) {
		const planner_sky_span *span = urgent->spans + i;
		time_t start = from > span->start ? from : span->start;
		for (int j = 0; j < run->fixed_count && run->fixed[j].start <= start; j++) {
			if (run->fixed[j].end > start) {
				start = run->fixed[j].end;
			}
		}
		if (start + urgent->duration <= span->end) {
			return start;
		}
	}
	return NO_TIME;
}

// Simulates the urgent runs of the horizon as the executor would start them, each at its earliest start, every run
// successful, and occupies their time, so that the strategies place ordinary executions around them. Free time shorter
// than every ordinary execution is occupied too, which keeps the intervals few. Returns false when aborted.
static bool reserve_urgent(plan_run *run) {
	time_t now = run->t0, shortest = 0;
	for (int i = 0; i < run->candidate_count; i++) {
		if (shortest == 0 || run->candidate[i].duration < shortest) {
			shortest = run->candidate[i].duration;
		}
	}
	time_t *next = indigo_safe_malloc((run->urgent_count + 1) * sizeof(time_t));
	plan_interval merged = { 0, 0 };
	bool aborted = false;
	while (!(aborted = run_aborted(run))) {
		int best = -1;
		for (int i = 0; i < run->urgent_count; i++) {
			plan_candidate *urgent = run->urgent + i;
			if (urgent->placed == urgent->slots || next[i] == NO_TIME) {
				continue;
			}
			time_t from = now > urgent->earliest ? now : urgent->earliest;
			if (next[i] < from) {
				next[i] = urgent_start(run, urgent, from);
				if (next[i] >= run->horizon.end) {
					next[i] = NO_TIME;
				}
				if (next[i] == NO_TIME) {
					continue;
				}
			}
			if (best >= 0 && next[i] == next[best]) {
				int priority = urgent->task->priority, best_priority = run->urgent[best].task->priority;
				if (priority > best_priority || (priority == best_priority && compare_candidates(run, urgent, run->urgent + best, next[i]) < 0)) {
					best = i;
				}
			} else if (best < 0 || next[i] < next[best]) {
				best = i;
			}
		}
		if (best < 0) {
			break;
		}
		plan_candidate *urgent = run->urgent + best;
		if (run->reserved_count == run->reserved_allocated) {
			run->reserved_allocated = run->reserved_allocated ? 2 * run->reserved_allocated : 16;
			run->reserved = indigo_safe_realloc(run->reserved, run->reserved_allocated * sizeof(plan_reservation));
		}
		plan_reservation *reservation = run->reserved + run->reserved_count++;
		reservation->task = urgent->task;
		reservation->start = next[best];
		reservation->end = now = next[best] + urgent->duration;
		urgent->placed++;
		urgent->earliest = reservation->start + (time_t)llround(urgent->task->spacing * 60.0);
		if (merged.end == 0 || reservation->start - merged.end >= shortest) {
			occupy(run, merged.start, merged.end);
			merged.start = reservation->start;
		}
		merged.end = reservation->end;
	}
	occupy(run, merged.start, merged.end);
	indigo_safe_free(next);
	return !aborted;
}

// The first forecast urgent run that keeps a remaining execution of the candidate from a slot: the execution would fit
// after the others of the candidate if no urgent run were reserved. unreserved is the run with the occupied time without
// the urgent runs. NULL when the execution has no slot either way.
static const plan_reservation *blocking_reservation(plan_run *unreserved, const plan_candidate *candidate) {
	time_t start = unreserved->reserved_count > 0 ? earliest_start(unreserved, candidate, candidate->earliest) : NO_TIME;
	for (int i = 0; start != NO_TIME && i < unreserved->reserved_count; i++) {
		const plan_reservation *reservation = unreserved->reserved + i;
		if (reservation->start < start + candidate->duration && reservation->end > start) {
			return reservation;
		}
	}
	return NULL;
}

// -------------------------------------------------------------------------------- COMPACT (6.5)

static void place(plan_run *run, plan_candidate *candidate, time_t start) {
	candidate->start[candidate->placed] = start;
	candidate->latest[candidate->placed] = latest_start(candidate, start);
	candidate->record[candidate->placed] = -1;
	candidate->placed++;
	candidate->earliest = start + (time_t)llround(candidate->task->spacing * 60.0);
	occupy(run, start, start + candidate->duration);
}

static int compare_levels(const void *a, const void *b) {
	const plan_candidate *x = a, *y = b;
	return x->task->priority != y->task->priority ? (x->task->priority > y->task->priority ? -1 : 1) : 0;
}

// Earliest fit by priority level: each level simulates time from t0 over the time the higher levels left free, places
// the first candidate by criteria 2-6 that can start at the instant, and moves the instant to its end, or, when none can
// start, to the next instant at which one can. Returns false when aborted.
static bool place_compact(plan_run *run) {
	// Candidates of a level are adjacent; within a level the order is irrelevant, because criterion 6 is unique.
	qsort(run->candidate, run->candidate_count, sizeof(plan_candidate), compare_levels);
	for (int first = 0; first < run->candidate_count;) {
		int end = first;
		while (end < run->candidate_count && run->candidate[end].task->priority == run->candidate[first].task->priority) {
			end++;
		}
		time_t now = run->t0;
		while (true) {
			if (run_aborted(run)) {
				return false;
			}
			plan_candidate *best = NULL;
			time_t next = NO_TIME;
			for (int i = first; i < end; i++) {
				plan_candidate *candidate = run->candidate + i;
				if (candidate->exhausted || candidate->placed == candidate->slots) {
					continue;
				}
				time_t start = earliest_start(run, candidate, now > candidate->earliest ? now : candidate->earliest);
				run->result->evaluations++;
				if (start == NO_TIME) {
					// Occupied time only grows and the instant only advances, so no later start appears on this level.
					candidate->exhausted = true;
				} else if (start == now) {
					if (best == NULL || compare_candidates(run, candidate, best, now) < 0) {
						best = candidate;
					}
				} else if (next == NO_TIME || start < next) {
					next = start;
				}
			}
			if (best != NULL) {
				place(run, best, now);
				now += best->duration;
			} else if (next != NO_TIME) {
				now = next;
			} else {
				break;
			}
		}
		first = end;
	}
	return true;
}

// -------------------------------------------------------------------------------- Meridian flip (6.3)

// Hours in millionths, so that the last bits of a platform's floating point never decide a flip.
static long long micro_hours(double hours) {
	return llround(hours * 1e6);
}

// Hours in (-12, 12].
static double half_day(double hours) {
	hours = fmod(hours, 24.0);
	if (hours > 12.0) {
		hours -= 24.0;
	} else if (hours <= -12.0) {
		hours += 24.0;
	}
	return hours;
}

// The pause before the meridian of a run in millionths of an hour, or -1 when the run does not flip. A run flips when its
// hour angle at the start is negative and its hour angle at the end reaches the offset; under a negative offset the
// Imager Agent pauses from max(HA_start, OFFSET) until the meridian. ra_change is the change of the target's RA during the
// run, 0 for a fixed target.
static long long flip_pause(long long ha_start, time_t duration, long long ra_change, long long offset) {
	long long ha_end = ha_start + micro_hours((double)duration * PLANNER_SIDEREAL_RATE / 3600.0) - ra_change;
	if (ha_start >= 0 || ha_end < offset) {
		return -1;
	}
	if (offset >= 0) {
		return 0;
	}
	return -(ha_start > offset ? ha_start : offset);
}

bool planner_plan_flip(double ha_start, double duration, double offset, double penalty, double *loss) {
	long long pause = flip_pause(micro_hours(ha_start), (time_t)llround(duration), 0, micro_hours(offset));
	if (loss != NULL) {
		*loss = pause < 0 ? 0 : penalty / 60.0 + (double)pause / 1e6;
	}
	return pause >= 0;
}

// The pause of the candidate's run at start as flip_pause(), always -1 without MERIDIAN_FLIP.ENABLED or a target.
static long long run_flip(const plan_run *run, const plan_candidate *candidate, time_t start) {
	if (!run->settings->meridian_flip || !candidate->track->target.valid) {
		return -1;
	}
	double ra, dec, end_ra, end_dec;
	planner_sky_track_position(candidate->track, start, &ra, &dec);
	planner_sky_track_position(candidate->track, start + candidate->duration, &end_ra, &end_dec);
	double hour_angle = half_day(indigo_lst(&start, run->settings->site.longitude) - ra);
	return flip_pause(micro_hours(hour_angle), candidate->duration, micro_hours(half_day(end_ra - ra)), micro_hours(run->settings->meridian_offset));
}

// -------------------------------------------------------------------------------- ALTITUDE (6.5)

// The search works on a list of placed executions sorted by start. Values and J are integers in millionths: the value of
// a run is quality × d / 3600 − 100 × flip loss in hours, with the quality in thousandths as COMPACT uses it, so every
// comparison is exact and the same inputs give the same plan on every platform. The work is counted in evaluated starts
// and bounded by the budget, never by time.

typedef struct {
	int id;												// identity across moves
	int candidate;								// index into run->candidate
	time_t start;
	long long value;							// in millionths
	int record;										// kept by the stability rule for this PLANNED record of the task, never moved; -1 otherwise
} plan_item;

typedef struct {
	plan_run *run;
	plan_item *item;							// sorted by start, ties by task UUID
	int count, allocated, next_id;
	int *placed;									// items of each candidate
	long long value;							// J
	long evaluations, budget;
	bool exhausted, aborted;
	plan_interval *busy;					// scratch: the occupied time without the item being moved
	int busy_allocated;
} altitude_search;

static void prepare_prefix(plan_run *run, plan_candidate *candidate) {
	const planner_sky_track *track = candidate->track;
	if (!track->target.valid || candidate->prefix != NULL) {
		return;
	}
	const planner_sky_grid *grid = run->grid;
	double transit = track->target.transit_altitude;
	candidate->prefix = indigo_safe_malloc((grid->count + 1) * sizeof(double));
	candidate->prefix[0] = 0;
	for (int k = 0; k < grid->count; k++) {
		double altitude = track->sample[k].altitude, quality = 0;
		if (transit > 0 && altitude > 0) {
			quality = 100.0 * altitude / transit;
			if (quality > 100.0) {
				quality = 100.0;
			}
		}
		candidate->prefix[k + 1] = candidate->prefix[k] + quality;
	}
}

// The quality of the run at start in thousandths: the mean over the grid points of the run (6.3).
static long run_quality(const plan_run *run, const plan_candidate *candidate, time_t start) {
	if (candidate->prefix == NULL) {
		return 0;
	}
	const planner_sky_grid *grid = run->grid;
	time_t end = start + candidate->duration;
	long first = start > grid->start ? (long)((start - grid->start + PLANNER_SKY_STEP - 1) / PLANNER_SKY_STEP) : 0;
	long last = end >= grid->start ? (long)((end - grid->start) / PLANNER_SKY_STEP) : -1;
	if (last > grid->count - 1) {
		last = grid->count - 1;
	}
	if (last < first) {
		return lround(planner_sky_quality(candidate->track, start, end) * 1000.0);
	}
	return lround((candidate->prefix[last + 1] - candidate->prefix[first]) / (double)(last - first + 1) * 1000.0);
}

static long long run_value(const plan_run *run, const plan_candidate *candidate, time_t start) {
	long long value = llround((double)run_quality(run, candidate, start) * (double)candidate->duration / 3.6);
	long long pause = run_flip(run, candidate, start);
	if (pause >= 0) {
		value -= llround(run->settings->flip_penalty * 1e8 / 60.0) + 100 * pause;
	}
	return value;
}

// Counts one evaluated start; false when the budget is spent or the run was aborted, which ends the search.
static bool count_evaluation(altitude_search *search) {
	if (search->exhausted || search->aborted) {
		return false;
	}
	if (search->evaluations >= search->budget) {
		search->exhausted = true;
		return false;
	}
	search->evaluations++;
	if ((search->evaluations & 1023) == 0 && run_aborted(search->run)) {
		search->aborted = true;
		return false;
	}
	return true;
}

static bool search_stopped(const altitude_search *search) {
	return search->exhausted || search->aborted;
}

static int compare_items(const plan_run *run, const plan_item *a, const plan_item *b) {
	if (a->start != b->start) {
		return a->start < b->start ? -1 : 1;
	}
	return strcmp(run->candidate[a->candidate].task->uuid, run->candidate[b->candidate].task->uuid);
}

static void add_item(altitude_search *search, int candidate, time_t start, long long value, int record, int id) {
	if (search->count == search->allocated) {
		search->allocated = search->allocated ? 2 * search->allocated : 64;
		search->item = indigo_safe_realloc(search->item, search->allocated * sizeof(plan_item));
	}
	plan_item item = { id, candidate, start, value, record };
	int index = search->count;
	while (index > 0 && compare_items(search->run, search->item + index - 1, &item) > 0) {
		search->item[index] = search->item[index - 1];
		index--;
	}
	search->item[index] = item;
	search->count++;
	search->placed[candidate]++;
	search->value += value;
}

static void remove_item(altitude_search *search, int index) {
	search->placed[search->item[index].candidate]--;
	search->value -= search->item[index].value;
	memmove(search->item + index, search->item + index + 1, (search->count - index - 1) * sizeof(plan_item));
	search->count--;
}

// Spacing and the retry delay (4.6, 6.3): every start of a task at or after its earliest start, and the starts of the
// task at least the spacing apart, which holds for consecutive starts exactly when it holds for every pair.
static bool chain_holds(const altitude_search *search, int candidate, time_t start, int skip1, int skip2) {
	const plan_candidate *subject = search->run->candidate + candidate;
	if (start < subject->first_earliest) {
		return false;
	}
	time_t spacing = (time_t)llround(subject->task->spacing * 60.0);
	for (int i = 0; i < search->count && spacing > 0; i++) {
		const plan_item *item = search->item + i;
		if (i != skip1 && i != skip2 && item->candidate == candidate) {
			time_t difference = item->start > start ? item->start - start : start - item->start;
			if (difference < spacing) {
				return false;
			}
		}
	}
	return true;
}

static bool overlap_free(const altitude_search *search, time_t start, time_t end, int skip1, int skip2) {
	const plan_run *run = search->run;
	for (int i = 0; i < run->fixed_count; i++) {
		if (run->fixed[i].start < end && run->fixed[i].end > start) {
			return false;
		}
	}
	for (int i = 0; i < search->count; i++) {
		const plan_item *item = search->item + i;
		if (i != skip1 && i != skip2 && item->start < end && item->start + run->candidate[item->candidate].duration > start) {
			return false;
		}
	}
	return true;
}

// The whole run in one feasible span of the task, spacing and retry delay kept, no overlap with reserved hook time,
// RUNNING executions or other placed executions.
static bool item_feasible(const altitude_search *search, int candidate, time_t start, int skip1, int skip2) {
	const plan_candidate *subject = search->run->candidate + candidate;
	const planner_sky_span *span = span_of(subject, start);
	return span != NULL && clear_urgent(search->run, subject, span, start) == start && chain_holds(search, candidate, start, skip1, skip2) && overlap_free(search, start, start + subject->duration, skip1, skip2);
}

// The occupied time without the item skip, sorted by start; the free time is what lies between.
static int collect_busy(altitude_search *search, int skip) {
	const plan_run *run = search->run;
	int needed = run->fixed_count + search->count;
	if (needed > search->busy_allocated) {
		search->busy_allocated = needed + 64;
		search->busy = indigo_safe_realloc(search->busy, search->busy_allocated * sizeof(plan_interval));
	}
	int count = 0, f = 0, i = 0;
	while (f < run->fixed_count || i < search->count) {
		if (i == skip) {
			i++;
			continue;
		}
		if (i < search->count && (f == run->fixed_count || search->item[i].start < run->fixed[f].start)) {
			search->busy[count].start = search->item[i].start;
			search->busy[count++].end = search->item[i].start + run->candidate[search->item[i].candidate].duration;
			i++;
		} else {
			search->busy[count++] = run->fixed[f++];
		}
	}
	return count;
}

typedef struct {
	bool found;
	time_t start;
	long long value;
} best_start;

static void evaluate_start(altitude_search *search, int candidate, time_t start, int skip, best_start *best) {
	if (!count_evaluation(search) || !chain_holds(search, candidate, start, skip, -1)) {
		return;
	}
	long long value = run_value(search->run, search->run->candidate + candidate, start);
	if (!best->found || value > best->value || (value == best->value && start < best->start)) {
		best->found = true;
		best->start = start;
		best->value = value;
	}
}

// The starts evaluated in [low, high], all free and inside one span: both ends, the grid points and the starts whose
// run ends on a grid point, where the quality changes, and the starts the spacing allows next to the task's other
// executions. The quality is sampled on the grid, so the grid is the resolution of the search.
static void evaluate_interval(altitude_search *search, int candidate, time_t low, time_t high, int skip, best_start *best) {
	const plan_run *run = search->run;
	const plan_candidate *subject = run->candidate + candidate;
	time_t origin = run->grid->start, duration = subject->duration;
	evaluate_start(search, candidate, low, skip, best);
	for (time_t k = (low - origin) / PLANNER_SKY_STEP + 1; origin + k * PLANNER_SKY_STEP < high && !search_stopped(search); k++) {
		evaluate_start(search, candidate, origin + k * PLANNER_SKY_STEP, skip, best);
	}
	for (time_t k = (low + duration - origin) / PLANNER_SKY_STEP + 1; origin + k * PLANNER_SKY_STEP - duration < high && !search_stopped(search); k++) {
		evaluate_start(search, candidate, origin + k * PLANNER_SKY_STEP - duration, skip, best);
	}
	time_t spacing = (time_t)llround(subject->task->spacing * 60.0);
	for (int i = 0; i < search->count && spacing > 0 && !search_stopped(search); i++) {
		const plan_item *item = search->item + i;
		if (i != skip && item->candidate == candidate) {
			time_t points[2] = { item->start - spacing, item->start + spacing };
			for (int j = 0; j < 2; j++) {
				if (points[j] > low && points[j] < high) {
					evaluate_start(search, candidate, points[j], skip, best);
				}
			}
		}
	}
	if (high > low) {
		evaluate_start(search, candidate, high, skip, best);
	}
}

// The best-value feasible start of the candidate in free time, the item skip not counted as occupied; ties go to the
// earlier start.
static best_start find_best_start(altitude_search *search, int candidate, int skip) {
	best_start best = { false, 0, 0 };
	const plan_run *run = search->run;
	const plan_candidate *subject = run->candidate + candidate;
	int busy_count = collect_busy(search, skip);
	time_t free_start = run->t0;
	for (int b = 0; b <= busy_count && !search_stopped(search); b++) {
		time_t free_end = b < busy_count ? search->busy[b].start : run->horizon.end;
		for (int s = 0; s < subject->span_count && !search_stopped(search); s++) {
			const planner_sky_span *span = subject->spans + s;
			time_t low = free_start > span->start ? free_start : span->start;
			if (low < subject->first_earliest) {
				low = subject->first_earliest;
			}
			low = clear_urgent(run, subject, span, low);
			time_t high = (free_end < span->end ? free_end : span->end) - subject->duration;
			if (high >= low) {
				evaluate_interval(search, candidate, low, high, skip, &best);
			}
		}
		if (b < busy_count && search->busy[b].end > free_start) {
			free_start = search->busy[b].end;
		}
	}
	if (search_stopped(search)) {
		best.found = false;
	}
	return best;
}

// Move 1: one execution to its best-value feasible start in free time.
static bool move_execution(altitude_search *search, int index) {
	plan_item item = search->item[index];
	if (item.record >= 0) {
		return false;
	}
	best_start best = find_best_start(search, item.candidate, index);
	if (!best.found || best.value - item.value <= EPSILON || best.start == item.start) {
		return false;
	}
	remove_item(search, index);
	add_item(search, item.candidate, best.start, best.value, -1, item.id);
	return true;
}

// Move 2: two adjacent executions of different tasks exchanged inside the interval they occupy: the later one starts
// where the earlier one started, the earlier one ends where the later one ended.
static bool exchange_executions(altitude_search *search, int index) {
	plan_item a = search->item[index], b = search->item[index + 1];
	if (a.candidate == b.candidate || a.record >= 0 || b.record >= 0) {
		return false;
	}
	const plan_run *run = search->run;
	time_t b_start = a.start, a_start = b.start + run->candidate[b.candidate].duration - run->candidate[a.candidate].duration;
	if (!count_evaluation(search) || !count_evaluation(search)) {
		return false;
	}
	if (!item_feasible(search, b.candidate, b_start, index, index + 1) || !item_feasible(search, a.candidate, a_start, index, index + 1)) {
		return false;
	}
	long long a_value = run_value(run, run->candidate + a.candidate, a_start), b_value = run_value(run, run->candidate + b.candidate, b_start);
	if (a_value + b_value - a.value - b.value <= EPSILON) {
		return false;
	}
	remove_item(search, index + 1);
	remove_item(search, index);
	add_item(search, b.candidate, b_start, b_value, -1, b.id);
	add_item(search, a.candidate, a_start, a_value, -1, a.id);
	return true;
}

// Criteria 1-6 of 6.4 for two outstanding executions at their best starts: negative when a is taken first.
static int compare_outstanding(const plan_run *run, int a, time_t a_start, int b, time_t b_start) {
	plan_candidate *x = run->candidate + a, *y = run->candidate + b;
	if (x->task->priority != y->task->priority) {
		return x->task->priority > y->task->priority ? -1 : 1;
	}
	time_t x_end = span_of(x, a_start)->end, y_end = span_of(y, b_start)->end;
	if (x_end != y_end) {
		return x_end < y_end ? -1 : 1;
	}
	long x_quality = run_quality(run, x, a_start), y_quality = run_quality(run, y, b_start);
	if (x_quality != y_quality) {
		return x_quality > y_quality ? -1 : 1;
	}
	long x_slack = candidate_slack(run, x, a_start), y_slack = candidate_slack(run, y, b_start);
	if (x_slack != y_slack) {
		return x_slack < y_slack ? -1 : 1;
	}
	if (x->task->created != y->task->created) {
		return x->task->created < y->task->created ? -1 : 1;
	}
	return strcmp(x->task->uuid, y->task->uuid);
}

// Move 3: outstanding executions the plan does not hold, one at a time, the first by criteria 1-6 at its best-value
// start in free time, while an insertion raises J.
static bool insert_outstanding(altitude_search *search) {
	plan_run *run = search->run;
	bool *blocked = indigo_safe_malloc((run->candidate_count + 1) * sizeof(bool));
	memset(blocked, 0, (run->candidate_count + 1) * sizeof(bool));
	bool inserted = false;
	while (!search_stopped(search)) {
		int chosen = -1;
		best_start chosen_start = { false, 0, 0 };
		for (int c = 0; c < run->candidate_count && !search_stopped(search); c++) {
			if (blocked[c] || search->placed[c] >= run->candidate[c].slots) {
				continue;
			}
			// Free time only shrinks while executions are inserted, so a candidate without a gain now has none later.
			best_start best = find_best_start(search, c, -1);
			if (!best.found || best.value <= EPSILON) {
				blocked[c] = true;
			} else if (chosen < 0 || compare_outstanding(run, c, best.start, chosen, chosen_start.start) < 0) {
				chosen = c;
				chosen_start = best;
			}
		}
		if (chosen < 0 || search_stopped(search)) {
			break;
		}
		add_item(search, chosen, chosen_start.start, chosen_start.value, -1, search->next_id++);
		inserted = true;
	}
	indigo_safe_free(blocked);
	return inserted;
}

// Passes of the three move types in their fixed order until a pass keeps no move or the budget is spent. Every kept
// move raises J by more than EPSILON, so the search ends.
static void search_run(altitude_search *search) {
	int *order = NULL;
	while (!search_stopped(search)) {
		bool improved = false;
		order = indigo_safe_realloc(order, (search->count + 1) * sizeof(int));
		int count = search->count;
		for (int i = 0; i < count; i++) {
			order[i] = search->item[i].id;
		}
		for (int i = 0; i < count && !search_stopped(search); i++) {
			for (int j = 0; j < search->count; j++) {
				if (search->item[j].id == order[i]) {
					improved = move_execution(search, j) || improved;
					break;
				}
			}
		}
		for (int i = 0; i + 1 < search->count && !search_stopped(search); i++) {
			improved = exchange_executions(search, i) || improved;
		}
		if (!search_stopped(search)) {
			improved = insert_outstanding(search) || improved;
		}
		if (!improved) {
			break;
		}
	}
	indigo_safe_free(order);
}

static void search_init(altitude_search *search, plan_run *run, long budget) {
	memset(search, 0, sizeof(altitude_search));
	search->run = run;
	search->budget = budget;
	search->placed = indigo_safe_malloc((run->candidate_count + 1) * sizeof(int));
	memset(search->placed, 0, (run->candidate_count + 1) * sizeof(int));
}

static void search_free(altitude_search *search) {
	indigo_safe_free(search->item);
	indigo_safe_free(search->placed);
	indigo_safe_free(search->busy);
}

// The seed: the COMPACT placement in the candidate lists.
static void seed_compact(altitude_search *search) {
	plan_run *run = search->run;
	for (int c = 0; c < run->candidate_count; c++) {
		plan_candidate *candidate = run->candidate + c;
		for (int i = 0; i < candidate->placed; i++) {
			add_item(search, c, candidate->start[i], run_value(run, candidate, candidate->start[i]), -1, search->next_id++);
		}
	}
}

typedef struct {
	int candidate;
	int record;										// index of the PLANNED record in the task's records
	time_t start;
	const char *uuid;
} kept_record;

static int compare_kept(const void *a, const void *b) {
	const kept_record *x = a, *y = b;
	if (x->start != y->start) {
		return x->start < y->start ? -1 : 1;
	}
	return strcmp(x->uuid, y->uuid);
}

// The earliest time a kept record of the candidate may follow at: the end of the records kept before it (follow), the
// earliest start of the task and the spacing after its records kept before it (4.6, 6.3).
static time_t kept_from(const altitude_search *search, int candidate, time_t follow) {
	const plan_candidate *subject = search->run->candidate + candidate;
	time_t from = follow > subject->first_earliest ? follow : subject->first_earliest;
	time_t spacing = (time_t)llround(subject->task->spacing * 60.0);
	for (int i = 0; i < search->count && spacing > 0; i++) {
		if (search->item[i].candidate == candidate && search->item[i].start + spacing > from) {
			from = search->item[i].start + spacing;
		}
	}
	return from;
}

// The stability seed: the PLANNED records of the candidates in start order, each kept as a fixed item of its own record
// while it is still feasible with the records kept before it. A record that starts before t0, before the end of the
// record kept before it, as the successor of a run that ended late or of a run whose measured duration grew, or within
// the spacing after a record of its task that moved, follows at the earliest such time when it moves by at most
// shift_limit, so the chain behind a late run moves as far as it must and gaps absorb the delay. After a run that ended
// early, the record that started at its planned end (progress_end) starts at t0. A record that is not feasible at its
// shifted start is left to the search.
static void seed_kept(altitude_search *search) {
	plan_run *run = search->run;
	int count = 0, allocated = 16;
	kept_record *records = indigo_safe_malloc(allocated * sizeof(kept_record));
	for (int c = 0; c < run->candidate_count; c++) {
		planner_task *task = run->candidate[c].task;
		for (int i = 0; i < task->execution_count; i++) {
			if (task->execution[i].state == PLANNER_PLANNED && task->execution[i].start > 0) {
				if (count == allocated) {
					allocated *= 2;
					records = indigo_safe_realloc(records, allocated * sizeof(kept_record));
				}
				records[count].candidate = c;
				records[count].record = i;
				records[count].start = task->execution[i].start;
				records[count++].uuid = task->execution[i].uuid;
			}
		}
	}
	qsort(records, count, sizeof(kept_record), compare_kept);
	time_t follow = run->t0;
	for (int i = 0; i < count; i++) {
		int c = records[i].candidate;
		time_t start = records[i].start, from = kept_from(search, c, follow);
		if (start < from && from - start <= run->settings->shift_limit) {
			start = from;
		} else if (run->settings->progress_end > run->t0 && start == run->settings->progress_end && item_feasible(search, c, run->t0, -1, -1)) {
			start = run->t0;
		}
		if (search->placed[c] < run->candidate[c].slots && item_feasible(search, c, start, -1, -1)) {
			add_item(search, c, start, run_value(run, run->candidate + c, start), records[i].record, search->next_id++);
			if (start + run->candidate[c].duration > follow) {
				follow = start + run->candidate[c].duration;
			}
		}
	}
	indigo_safe_free(records);
}

// The result never drops an execution COMPACT placed: a task keeps at least as many executions, and its first ones in
// record order are those COMPACT planned.
static bool holds_compact(const altitude_search *search) {
	for (int c = 0; c < search->run->candidate_count; c++) {
		if (search->placed[c] < search->run->candidate[c].placed) {
			return false;
		}
	}
	return true;
}

static void write_back(altitude_search *search) {
	plan_run *run = search->run;
	for (int c = 0; c < run->candidate_count; c++) {
		run->candidate[c].placed = 0;
	}
	for (int i = 0; i < search->count; i++) {
		plan_candidate *candidate = run->candidate + search->item[i].candidate;
		candidate->start[candidate->placed] = search->item[i].start;
		candidate->latest[candidate->placed] = latest_start(candidate, search->item[i].start);
		candidate->record[candidate->placed] = search->item[i].record;
		candidate->placed++;
	}
}

// ALTITUDE: from the COMPACT seed, or, when only time passed, from the PLANNED times still feasible, the three moves
// raise J within the budget. A search from the seed is committed only when J rises above COMPACT's. Returns false when
// aborted.
static bool place_altitude(plan_run *run) {
	planner_plan_result *result = run->result;
	long budget = run->settings->budget > 0 ? run->settings->budget : PLANNER_ALTITUDE_BUDGET;
	for (int c = 0; c < run->candidate_count; c++) {
		prepare_prefix(run, run->candidate + c);
	}
	altitude_search search;
	search_init(&search, run, budget);
	seed_compact(&search);
	result->compact_value = result->plan_value = search.value;
	bool committed = false, aborted = false;
	// The caller sets keep_planned only when nothing but time changed; a new night must make the plan dirty in the
	// executor (6.9), so a kept plan never carries over a previous night.
	if (run->settings->keep_planned) {
		altitude_search kept;
		search_init(&kept, run, budget);
		kept.next_id = search.next_id;
		seed_kept(&kept);
		search_run(&kept);
		aborted = kept.aborted;
		result->altitude_evaluations = kept.evaluations;
		result->budget_exhausted = kept.exhausted;
		if (!aborted && holds_compact(&kept)) {
			write_back(&kept);
			result->plan_value = kept.value;
			result->altitude_used = result->kept = committed = true;
		}
		search.budget = budget - kept.evaluations;
		search_free(&kept);
	}
	if (!aborted && !committed) {
		search_run(&search);
		aborted = search.aborted;
		result->altitude_evaluations += search.evaluations;
		result->budget_exhausted = search.exhausted;
		if (!aborted && search.value - result->compact_value > EPSILON) {
			write_back(&search);
			result->plan_value = search.value;
			result->altitude_used = true;
		}
	}
	search_free(&search);
	return !aborted;
}

// -------------------------------------------------------------------------------- Strategy (6.5) and RESUME time (9.2)

// OPTIMIZE_ALTITUDE selects the ALTITUDE strategy, which starts from the COMPACT placement. Returns false when aborted.
static bool place_strategy(plan_run *run) {
	return place_compact(run) && (!run->settings->optimize_altitude || run->candidate_count == 0 || place_altitude(run));
}

// An execution before the first forecast urgent start would still run by then when the RESUME hooks take their whole time.
static bool resume_matters(const plan_run *run) {
	for (int i = 0; i < run->candidate_count; i++) {
		const plan_candidate *candidate = run->candidate + i;
		for (int j = 0; j < candidate->placed; j++) {
			if (clear_urgent(run, candidate, span_of(candidate, candidate->start[j]), candidate->start[j]) != candidate->start[j]) {
				return true;
			}
		}
	}
	return false;
}

// Every task has at least as many placed executions as in the other placement, whose candidates may be ordered otherwise.
static bool places_all(const plan_run *run, const plan_candidate *other) {
	for (int i = 0; i < run->candidate_count; i++) {
		for (int j = 0; j < run->candidate_count; j++) {
			if (run->candidate[j].task == other[i].task && run->candidate[j].placed < other[i].placed) {
				return false;
			}
		}
	}
	return true;
}

// The complete plan is made without the RESUME time. Only when that time, which ends at end, matters for it, a second one
// is made with it, and that one is taken only when it places every execution the first one places; otherwise the first
// stays as it is, and the dispatch decides (9.2 step 10). So the RESUME time never costs an execution its place. Returns
// false when aborted.
static bool place_executions(plan_run *run, time_t end) {
	if (!place_strategy(run)) {
		return false;
	}
	run->resume_end = end;
	if (!resume_matters(run)) {
		return true;
	}
	int count = run->candidate_count;
	planner_plan_result first_result = *run->result;
	plan_candidate *first = indigo_safe_malloc_copy(count * sizeof(plan_candidate), run->candidate);
	for (int i = 0; i < count; i++) {
		plan_candidate *candidate = run->candidate + i;
		candidate->start = indigo_safe_malloc(candidate->slots * sizeof(time_t));
		candidate->latest = indigo_safe_malloc(candidate->slots * sizeof(time_t));
		candidate->record = indigo_safe_malloc(candidate->slots * sizeof(int));
		candidate->placed = 0;
		candidate->earliest = candidate->first_earliest;
		candidate->exhausted = false;
	}
	run->occupied_count = 0;
	for (int i = 0; i < run->fixed_count; i++) {
		occupy(run, run->fixed[i].start, run->fixed[i].end);
	}
	run->result->altitude_evaluations = 0;
	run->result->budget_exhausted = run->result->altitude_used = run->result->kept = false;
	bool completed = place_strategy(run);
	if (completed && !places_all(run, first)) {
		first_result.evaluations = run->result->evaluations;
		*run->result = first_result;
		plan_candidate *second = run->candidate;
		run->candidate = first;
		first = second;
	}
	// The track, the spans and the prefix sums belong to both.
	for (int i = 0; i < count; i++) {
		indigo_safe_free(first[i].start);
		indigo_safe_free(first[i].latest);
		indigo_safe_free(first[i].record);
	}
	indigo_safe_free(first);
	return completed;
}

// -------------------------------------------------------------------------------- Commit (4.2, 4.3)

static void assign(planner_execution *execution, const plan_run *run, const plan_candidate *candidate, int slot) {
	execution->state = PLANNER_PLANNED;
	execution->disposition = PLANNER_NONE;
	execution->timestamp = execution->start = candidate->start[slot];
	execution->end = candidate->start[slot] + candidate->duration;
	execution->latest = candidate->latest[slot];
	execution->flip = run_flip(run, candidate, candidate->start[slot]) >= 0;
	execution->body = candidate->task->body_hash;
	planner_position position;
	planner_sky_position(candidate->task, &run->settings->site, candidate->start[slot], false, &position);
	planner_execution_set_position(execution, &position);
}

// The next slot in time order that no kept record holds, or placed when none is left.
static int next_slot(const plan_candidate *candidate, const bool *taken, int slot) {
	while (slot < candidate->placed && taken[slot]) {
		slot++;
	}
	return slot;
}

// A start kept by the stability rule goes back to the record it was kept for, so a plan that only time has passed
// keeps every record's times. The other slots go in time order and record order: existing PLANNED records keep their
// UUIDs, required recorded UNPLANNED records are planned under theirs, and derived executions get new records; PLANNED
// records left without a start are withdrawn.
static void commit(const plan_run *run, plan_candidate *candidate) {
	planner_task *task = candidate->task;
	planner_counts counts;
	planner_task_counts(task, &counts);
	int required_unplanned = counts.unplanned < counts.outstanding ? counts.unplanned : counts.outstanding;
	int count = task->execution_count;
	bool *withdraw = indigo_safe_malloc((count + 1) * sizeof(bool));
	bool *kept = indigo_safe_malloc((count + 1) * sizeof(bool));
	bool *taken = indigo_safe_malloc((candidate->placed + 1) * sizeof(bool));
	memset(kept, 0, (count + 1) * sizeof(bool));
	for (int slot = 0; slot < candidate->placed; slot++) {
		taken[slot] = candidate->record[slot] >= 0;
		if (taken[slot]) {
			assign(task->execution + candidate->record[slot], run, candidate, slot);
			kept[candidate->record[slot]] = true;
		}
	}
	int slot = next_slot(candidate, taken, 0);
	for (int i = 0; i < count; i++) {
		withdraw[i] = false;
		if (task->execution[i].state == PLANNER_PLANNED && !kept[i]) {
			if (slot < candidate->placed) {
				assign(task->execution + i, run, candidate, slot);
				slot = next_slot(candidate, taken, slot + 1);
			} else {
				withdraw[i] = true;
			}
		}
	}
	for (int i = 0; i < count && required_unplanned > 0; i++) {
		if (task->execution[i].state == PLANNER_UNPLANNED) {
			required_unplanned--;
			if (slot < candidate->placed) {
				assign(task->execution + i, run, candidate, slot);
				slot = next_slot(candidate, taken, slot + 1);
			}
		}
	}
	while (slot < candidate->placed) {
		assign(planner_task_add_execution(task, PLANNER_PLANNED), run, candidate, slot);
		slot = next_slot(candidate, taken, slot + 1);
	}
	for (int i = count - 1; i >= 0; i--) {
		if (withdraw[i]) {
			planner_task_withdraw(task, i);
		}
	}
	indigo_safe_free(taken);
	indigo_safe_free(kept);
	indigo_safe_free(withdraw);
}

// -------------------------------------------------------------------------------- Reasons (6.8)

// The first check that keeps the remaining executions from a slot: over the grid starts of the horizon, the check that
// fails latest in the order of 6.8 at the start that passes the most checks, with " before the end of the run" when it
// holds at such a start. When some start passes every check, occupied time, the spacing or the retry delay leave no slot;
// a forecast urgent run that takes the slot is named. run has the occupied time without the urgent runs.
// The run end is rounded up to the grid here unless the exact spans contain the run: the text is a diagnosis, the
// placement itself uses the exact spans.
static void unplaced_reason(plan_run *run, const plan_candidate *candidate, char *buffer, size_t size) {
	const planner_sky_track *track = candidate->track;
	const planner_sky_grid *grid = track->grid;
	const planner_task *task = candidate->task;
	time_t duration = candidate->duration, t0 = grid->start;
	int *next_bad = indigo_safe_malloc((grid->count + 1) * sizeof(int));
	next_bad[grid->count] = grid->count;
	for (int k = grid->count - 1; k >= 0; k--) {
		next_bad[k] = track->check[k] == PLANNER_SKY_OK ? next_bad[k + 1] : k;
	}
	time_t from = candidate->first_earliest > t0 ? candidate->first_earliest : t0;
	long first = (long)((from - t0 + PLANNER_SKY_STEP - 1) / PLANNER_SKY_STEP);
	long last = run->horizon.end - duration >= t0 ? (long)((run->horizon.end - duration - t0) / PLANNER_SKY_STEP) : -1;
	if (last > grid->count - 1) {
		last = grid->count - 1;
	}
	int best = -1;
	bool best_later = false, passed = false;
	for (long k = first; k <= last; k++) {
		time_t start = t0 + k * PLANNER_SKY_STEP, end = start + duration;
		int check = PLANNER_SKY_OK;
		bool later = false;
		if (!task->window_nightly && task->has_window_start && start < task->window_start) {
			check = PLANNER_SKY_WINDOW_NOT_OPEN;
		} else if (!task->window_nightly && task->has_window_end && end > task->window_end) {
			check = PLANNER_SKY_WINDOW_ENDS;
		} else if (track->check[k] != PLANNER_SKY_OK) {
			check = track->check[k];
		} else {
			long m = (long)((end - t0 + PLANNER_SKY_STEP - 1) / PLANNER_SKY_STEP);
			if (m > grid->count - 1) {
				m = grid->count - 1;
			}
			int bad = next_bad[k + 1];
			// The grid point after the exact end may fail although the run itself lies in a feasible span; such a start
			// only lacks free time, so no constraint is named for it.
			if (bad <= m && span_of(candidate, start) == NULL) {
				check = track->check[bad];
				later = true;
			}
		}
		passed = passed || check == PLANNER_SKY_OK;
		// A run that holds the check at its start and fails it later tells that the run is too long there.
		if (check > best || (check == best && later && !best_later)) {
			best = check;
			best_later = later;
		}
	}
	indigo_safe_free(next_bad);
	const plan_reservation *reservation = passed ? blocking_reservation(run, candidate) : NULL;
	if (reservation != NULL) {
		planner_urgent_text(reservation->task, reservation->start, buffer, size);
		return;
	}
	if (passed || best < 0) {
		best = PLANNER_SKY_HORIZON;
		best_later = false;
	}
	planner_sky_check_text((planner_sky_check)best, task, run->horizon.end, best_later, buffer, size);
}

static void derive_reason(plan_run *run, const plan_candidate *candidate) {
	planner_task *task = candidate->task;
	if (candidate->placed == candidate->slots) {
		planner_copy_value(task->reason, sizeof(task->reason), "-");
	} else {
		unplaced_reason(run, candidate, task->reason, sizeof(task->reason));
	}
}

// -------------------------------------------------------------------------------- Run

static void free_candidates(plan_candidate *candidates, int count) {
	for (int i = 0; i < count; i++) {
		planner_sky_track_free(candidates[i].track);
		indigo_safe_free(candidates[i].spans);
		indigo_safe_free(candidates[i].start);
		indigo_safe_free(candidates[i].latest);
		indigo_safe_free(candidates[i].record);
		indigo_safe_free(candidates[i].prefix);
	}
	indigo_safe_free(candidates);
}

static void free_run(plan_run *run) {
	free_candidates(run->candidate, run->candidate_count);
	free_candidates(run->urgent, run->urgent_count);
	indigo_safe_free(run->reserved);
	indigo_safe_free(run->occupied);
	indigo_safe_free(run->fixed);
	planner_sky_ephemeris_free(&run->ephemeris);
	planner_sky_grid_free(run->grid);
}

// Step 1: the records the run settles before it plans (4.6, 4.7).
static void settle(planner_store *store, time_t t0) {
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		if (task->kind == PLANNER_HOOK) {
			continue;
		}
		planner_task_apply_expiry(task, t0);
		planner_task_settle_pending(task, !planner_task_window_expired(task, t0));
		planner_task_withdraw_surplus(task);
	}
}

// The target of the task for its reachability: of an orbit over the horizon of the run.
static void prepare_target(plan_run *run, const planner_task *task, planner_sky_target *target) {
	if (task->has_orbit) {
		planner_sky_ephemeris_cover(&run->ephemeris, &run->settings->site, run->t0, run->horizon.end);
		planner_sky_orbit_prepare(task, &run->ephemeris, run->horizon.end, target);
	} else {
		planner_sky_target_prepare(task, &run->settings->site, run->t0, target);
	}
}

// The urgent tasks whose runs are forecast: those the executor will start once their constraints hold (8.1). A disabled,
// finished, expired or unreachable one, and one whose script fails, reserves nothing. Returns the longest duration.
static time_t prepare_urgent(plan_run *run, planner_store *store) {
	const planner_plan_settings *settings = run->settings;
	run->urgent = indigo_safe_malloc((store->count + 1) * sizeof(plan_candidate));
	time_t longest = 0;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		planner_sky_target target;
		char reason[INDIGO_VALUE_SIZE];
		if (!planner_urgent_possible(task, run->t0)) {
			continue;
		}
		prepare_target(run, task, &target);
		if (!planner_sky_reachable(task, &target, &settings->sky, settings->site.latitude, reason, sizeof(reason))) {
			continue;
		}
		planner_counts counts;
		planner_task_counts(task, &counts);
		plan_candidate *urgent = run->urgent + run->urgent_count++;
		memset(urgent, 0, sizeof(plan_candidate));
		urgent->task = task;
		urgent->duration = effective_duration(task);
		urgent->slots = counts.outstanding;
		urgent->earliest = urgent->first_earliest = planner_plan_earliest(task, run->t0);
		urgent->quality_at = NO_TIME;
		if (urgent->duration > longest) {
			longest = urgent->duration;
		}
	}
	return longest;
}

// Step 2: the candidates of 6.1; the tasks that are not candidates lose their PLANNED records.
static void prepare(plan_run *run, planner_store *store) {
	const planner_plan_settings *settings = run->settings;
	run->candidate = indigo_safe_malloc((store->count + 1) * sizeof(plan_candidate));
	time_t longest = 0;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		if (task->kind != PLANNER_ORDINARY) {
			continue;
		}
		planner_counts counts;
		planner_task_counts(task, &counts);
		if (task->enabled) {
			run->result->requested += counts.planned + counts.outstanding;
		}
		if (!planner_plan_is_candidate(task)) {
			withdraw_planned(task);
			planner_copy_value(task->reason, sizeof(task->reason), "-");
			continue;
		}
		planner_sky_target target;
		prepare_target(run, task, &target);
		char reason[INDIGO_VALUE_SIZE];
		if (!planner_sky_reachable(task, &target, &settings->sky, settings->site.latitude, reason, sizeof(reason))) {
			// 4.7: a message when the condition appears or its reason changes; the executions stay outstanding.
			if (strcmp(task->reason, reason)) {
				add_message(run->result, "Task %s is %s", task->uuid, reason);
			}
			withdraw_planned(task);
			planner_copy_value(task->reason, sizeof(task->reason), reason);
			continue;
		}
		plan_candidate *candidate = run->candidate + run->candidate_count++;
		memset(candidate, 0, sizeof(plan_candidate));
		candidate->task = task;
		candidate->duration = effective_duration(task);
		candidate->slots = counts.planned + counts.outstanding;
		candidate->earliest = candidate->first_earliest = planner_plan_earliest(task, run->t0);
		candidate->start = indigo_safe_malloc(candidate->slots * sizeof(time_t));
		candidate->latest = indigo_safe_malloc(candidate->slots * sizeof(time_t));
		candidate->record = indigo_safe_malloc(candidate->slots * sizeof(int));
		candidate->quality_at = NO_TIME;
		if (candidate->duration > longest) {
			longest = candidate->duration;
		}
	}
	if (run->candidate_count == 0) {
		return;
	}
	time_t longest_urgent = prepare_urgent(run, store);
	run->grid = planner_sky_grid_new(&settings->site, run->t0, run->horizon.end + (longest_urgent > longest ? longest_urgent : longest));
	run->grid->horizon_end = run->horizon.end;
	if (run->ephemeris.count > 0) {
		run->grid->ephemeris = run->ephemeris;
		memset(&run->ephemeris, 0, sizeof(run->ephemeris));
		planner_sky_grid_orbits(run->grid);
	}
	for (int i = 0; i < run->urgent_count; i++) {
		plan_candidate *urgent = run->urgent + i;
		urgent->track = planner_sky_track_new(run->grid, urgent->task, &settings->sky);
		urgent->span_count = planner_sky_track_spans(urgent->track, run->horizon.end + urgent->duration, &urgent->spans);
	}
	for (int i = 0; i < run->candidate_count; i++) {
		plan_candidate *candidate = run->candidate + i;
		candidate->track = planner_sky_track_new(run->grid, candidate->task, &settings->sky);
		candidate->span_count = planner_sky_track_spans(candidate->track, run->horizon.end, &candidate->spans);
	}
}

// The occupied time so far becomes the fixed time of the run.
static void fix_occupied(plan_run *run) {
	indigo_safe_free(run->fixed);
	run->fixed = run->occupied_count > 0 ? indigo_safe_malloc_copy(run->occupied_count * sizeof(plan_interval), run->occupied) : NULL;
	run->fixed_count = run->occupied_count;
}

// The reasons of all candidates (6.8), after the commit. The free time without the urgent runs tells whether one of them
// keeps an execution from its slot.
static void derive_reasons(plan_run *run, planner_store *store) {
	plan_run unreserved = *run;
	unreserved.occupied = NULL;
	unreserved.resume_end = 0;
	unreserved.occupied_count = unreserved.occupied_allocated = 0;
	if (run->reserved_count > 0) {
		occupy_fixed(&unreserved, store);
		for (int i = 0; i < run->candidate_count; i++) {
			for (int j = 0; j < run->candidate[i].placed; j++) {
				occupy(&unreserved, run->candidate[i].start[j], run->candidate[i].start[j] + run->candidate[i].duration);
			}
		}
	}
	for (int i = 0; i < run->candidate_count; i++) {
		derive_reason(&unreserved, run->candidate + i);
	}
	indigo_safe_free(unreserved.occupied);
}

// Tells once about the elements of an orbit that are far from t0; again only after an edit of the elements or a restart.
static void report_old_elements(planner_store *store, time_t t0, planner_plan_result *result) {
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		if (!task->enabled || !task->has_orbit || task->orbit_reported || task->orbit.elements.epoch <= 0) {
			continue;
		}
		planner_counts counts;
		planner_task_counts(task, &counts);
		double days = fabs(indigocat_jd_to_jde(UT2JD(t0)) - task->orbit.elements.epoch);
		if (counts.planned + counts.outstanding <= 0 || days <= PLANNER_ORBIT_MAX_AGE) {
			continue;
		}
		double epoch = task->orbit.elements.epoch;
		char text[INDIGO_VALUE_SIZE], date[32];
		if (epoch >= 2440587.5 && epoch < 2816787.5) {
			time_t time = (time_t)llround((epoch - 2440587.5) * 86400.0);
			struct tm tm;
			indigo_gmtime(&time, &tm);
			strftime(date, sizeof(date), "%Y-%m-%d", &tm);
		} else {
			// Not every C library converts times before 1970 or after 3000.
			snprintf(date, sizeof(date), "JD %.1f", epoch);
		}
		snprintf(text, sizeof(text), "its orbital elements are for %s, %lld days from now; the computed positions may be off, update the elements", date, llround(days));
		add_message(result, "Task %s: %s", task->uuid, text);
		task->orbit_reported = true;
	}
}

bool planner_plan(planner_store *store, const planner_plan_settings *settings, time_t t0, planner_plan_abort aborted, void *context, planner_plan_result *result) {
	memset(result, 0, sizeof(planner_plan_result));
	plan_run run;
	memset(&run, 0, sizeof(run));
	run.settings = settings;
	run.t0 = t0;
	run.aborted = aborted;
	run.context = context;
	run.result = result;
	plan_snapshot *snapshots = take_snapshots(store);
	int snapshot_count = store->count;
	planner_sky_horizon(&settings->site, &settings->sky, t0, &run.horizon);
	result->horizon = run.horizon;
	settle(store, t0);
	prepare(&run, store);
	occupy_fixed(&run, store);
	fix_occupied(&run);
	bool completed = reserve_urgent(&run);
	if (run.reserved_count > 0) {
		fix_occupied(&run);
		result->reserved_start = run.reserved[0].start;
		result->reserved_end = run.reserved[0].end;
		snprintf(result->reserved_urgent, sizeof(result->reserved_urgent), "%s", run.reserved[0].task->uuid);
	}
	completed = completed && place_executions(&run, resume_end(&run, store));
	if (completed) {
		for (int i = 0; i < run.candidate_count; i++) {
			commit(&run, run.candidate + i);
		}
		derive_reasons(&run, store);
		report_old_elements(store, t0, result);
		for (int i = 0; i < store->count; i++) {
			planner_task *task = store->task[i];
			planner_counts counts;
			planner_task_counts(task, &counts);
			if (task->kind == PLANNER_ORDINARY) {
				result->placed += counts.planned;
			}
		}
		for (int i = 0; i < snapshot_count && !result->records_removed; i++) {
			result->records_removed = record_removed(snapshots + i);
		}
	} else {
		restore_snapshots(snapshots, snapshot_count);
		planner_plan_result_free(result);
		result->aborted = true;
		result->horizon = run.horizon;
	}
	free_run(&run);
	free_snapshots(snapshots, snapshot_count);
	return completed;
}

void planner_plan_result_free(planner_plan_result *result) {
	for (int i = 0; i < result->message_count; i++) {
		indigo_safe_free(result->messages[i]);
	}
	indigo_safe_free(result->messages);
	result->messages = NULL;
	result->message_count = 0;
}
