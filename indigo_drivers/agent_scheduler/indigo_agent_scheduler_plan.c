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

/** INDIGO Scheduler agent task score and night plan
 \file indigo_agent_scheduler_plan.c
 */

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigo_timer.h>

#include "indigo_agent_scheduler_plan.h"

#define MAX_PLAN_TASKS	SCHEDULER_PLAN_MAX_TASKS
#define DAY							86400

// hours of hour angle per hour of time
#define SIDEREAL_RATE	1.00273790935

// summed qualities closer than this are equal, a start must be better by more than this to be the best one
#define QUALITY_EPSILON	1e-6

// the inputs of a simulation
typedef struct {
	const scheduler_sky_grid *sky;
	const scheduler_plan_task *tasks;
	int count;
	const scheduler_plan_hook *hooks;
	int hook_count;
	time_t now, end;
	double setting_weight, altitude_weight;
	// the meridian flip of a VISIBILITY plan, NULL otherwise
	const scheduler_flip *flip;
	unsigned long requeue_base;
	// per task, a stretch [from, until) of start times at which the task is known not to be eligible; it depends only on the constraints; for an urgent task until is its next forecast start, see urgent_start()
	time_t *ineligible_from, *ineligible_until;
	// the forecast start of an urgent task that has none, later than every time of the plan
	time_t never;
	// the urgent starts no other run of a VISIBILITY plan may straddle, see vis_reserve_urgent()
	time_t reserved[SCHEDULER_VISIBILITY_MAX_RUNS + 1];
	int reserved_count;
	// a task has a cadence, the plan follows the cadence windows; without one the plan is as before
	bool cadence;
	// per run stored by the COMPACT simulation, the cadence windows it forecasts as missed since the previous run of the task (or before its first run), -1 when the series restarted after a missed window; NULL when they are not recorded, see vis_cadence_prepare()
	signed char *forecast;
} plan_context;

// the counters of a simulation
typedef struct {
	time_t t;
	int next_hook;
	int runs_left[MAX_PLAN_TASKS];
	time_t available_from[MAX_PLAN_TASKS];
	unsigned long urgent_order[MAX_PLAN_TASKS];
	// the balance of each account, see scheduler_plan_task: the runs of an accounted task start while it is above 0
	long long balance[SCHEDULER_PLAN_MAX_ACCOUNTS + 1];
	// the pending cadence window of each task, the windows missed and the time each pending window keeps free at the time of the simulation (0 for none)
	time_t cadence_from[MAX_PLAN_TASKS], cadence_until[MAX_PLAN_TASKS], cadence_reserved[MAX_PLAN_TASKS];
	int missed[MAX_PLAN_TASKS];
	// the windows missed and whether the series restarted since the last run stored, for plan_context.forecast
	int forecast_missed[MAX_PLAN_TASKS];
	bool forecast_restart[MAX_PLAN_TASKS];
} plan_state;

double indigo_scheduler_score(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_task_points *points, const scheduler_header *header, time_t t, double setting_weight, double altitude_weight, double lookahead) {
	static const double class_base[] = { 0, 1000, 2000, 3000, 0 };
	double result = class_base[header->priority_class] + header->level;
	int to_set = indigo_scheduler_points_time_to_set(sky, points, header, t);
	result += setting_weight * 100 * (1 - (double)to_set / SCHEDULER_SETTING_HORIZON);
	if (header->has_target && target != NULL && target->valid && indigo_scheduler_sky_covers(sky, t, t)) {
		int index = (int)((t - sky->start) / SCHEDULER_GRID_STEP);
		double altitude = target->altitude[index];
		if (altitude > 0 && target->transit_altitude > 0) {
			double relative = 100 * altitude / target->transit_altitude;
			result += altitude_weight * (relative < 100 ? relative : 100);
		}
	}
	// added last, so a bonus of 0 leaves the score bit for bit
	return result + lookahead;
}

bool indigo_scheduler_score_better(int class_a, double a, int class_b, double b) {
	return class_a > class_b || (class_a == class_b && a > b);
}

double indigo_scheduler_lookahead_bonus(int good_nights, double weight) {
	if (weight <= 0 || good_nights < 0) {
		return 0;
	}
	return weight * 100 / (good_nights > 1 ? good_nights : 1);
}

// the altitude at a grid point in percent of the transit altitude, clamped to 0..100
static double relative_altitude(const scheduler_target_grid *target, int index) {
	double altitude = target->altitude[index];
	if (altitude <= 0) {
		return 0;
	}
	double relative = 100 * altitude / target->transit_altitude;
	return relative < 100 ? relative : 100;
}

static bool quality_known(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t start) {
	return header->has_target && target != NULL && target->valid && target->transit_altitude > 0 && sky->valid && start >= sky->start;
}

double indigo_scheduler_run_quality(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t start, int duration) {
	if (!quality_known(sky, target, header, start)) {
		return -1;
	}
	// the grid points start, start + step, ... up to start + duration
	int first = (int)((start - sky->start) / SCHEDULER_GRID_STEP);
	int last = first + duration / SCHEDULER_GRID_STEP;
	if (last >= SCHEDULER_GRID_POINTS) {
		return -1;
	}
	double sum = 0;
	for (int k = first; k <= last; k++) {
		sum += relative_altitude(target, k);
	}
	return sum / (last - first + 1);
}

// the hour angle of the target at start, normalised to [-12, 12), from the grid point before it; false when the run cannot flip: a disabled or NULL flip, a task without a usable target or a start outside the grid
static bool flip_hour_angle(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t start, const scheduler_flip *flip, double *ha) {
	if (flip == NULL || !flip->enabled || !header->has_target || target == NULL || !target->valid || !sky->valid || start < sky->start) {
		return false;
	}
	int k = (int)((start - sky->start) / SCHEDULER_GRID_STEP);
	if (k >= SCHEDULER_GRID_POINTS) {
		return false;
	}
	double value = target->hour_angle[k] + (double)(start - sky->start - (time_t)k * SCHEDULER_GRID_STEP) / 3600.0 * SIDEREAL_RATE;
	if (value >= 12) {
		value -= 24;
	} else if (value < -12) {
		value += 24;
	}
	*ha = value;
	return true;
}

// a run started west of the meridian is slewed to the west side and does not flip; one started east of it flips when the hour angle reaches the offset before the run ends
static bool flip_needed(double ha, int duration, const scheduler_flip *flip) {
	return ha < 0 && ha + duration / 3600.0 * SIDEREAL_RATE >= flip->offset;
}

bool indigo_scheduler_run_flips(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t start, int duration, const scheduler_flip *flip) {
	double ha;
	return flip_hour_angle(sky, target, header, start, flip, &ha) && flip_needed(ha, duration, flip);
}

double indigo_scheduler_flip_loss(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t start, int duration, const scheduler_flip *flip) {
	double ha;
	if (flip == NULL || flip->penalty <= 0 || !flip_hour_angle(sky, target, header, start, flip, &ha) || !flip_needed(ha, duration, flip)) {
		return 0;
	}
	// with a negative offset the capture also waits from the pause (at the offset, or at the start when it is later) until the meridian
	double wait = 0;
	if (flip->offset < 0) {
		wait = -(ha > flip->offset ? ha : flip->offset);
	}
	return flip->penalty + wait;
}

// the measured seeing allows a start: the airmass of the target at the start is within the limit of the current zenith seeing, which the plan assumes to persist
static bool seeing_ok(const scheduler_sky_grid *sky, const scheduler_plan_task *task, time_t start) {
	if (task->seeing_airmass <= 0) {
		return true;
	}
	double airmass = scheduler_conditions_airmass(sky, task->target, task->header, start);
	return airmass <= 0 || airmass <= task->seeing_airmass;
}

bool indigo_scheduler_series_first(const scheduler_plan_task *task) {
	return indigo_scheduler_header_cadence(task->header) && task->runs_left >= task->header->repeat;
}

double indigo_scheduler_cadence_pull(time_t cadence_from, time_t cadence_until, time_t t) {
	if (cadence_until == 0 || t < cadence_from || t > cadence_until || cadence_until <= cadence_from) {
		return 0;
	}
	return SCHEDULER_CADENCE_PULL * (double)(t - cadence_from) / (double)(cadence_until - cadence_from);
}

// the whole series of a first run starting at start fits, with runs_left runs of the series to make
static bool series_fits(const scheduler_sky_grid *sky, const scheduler_plan_task *task, int runs_left, time_t start) {
	return indigo_scheduler_series_fits(sky, task->points, task->lookahead_grid, task->lookahead_points, task->header, start, task->duration, runs_left - 1, NULL, NULL, NULL);
}

// the first start at or after start at which the constraints hold and the seeing allows the start, 0 for none; a run ends by limit, 0 for the end of the search from start
static time_t next_sky_start(const scheduler_sky_grid *sky, const scheduler_plan_task *task, time_t start, time_t limit) {
	while (start > 0) {
		const char *reason;
		if (limit > 0 && start + task->duration > limit) {
			start = 0;
		} else if (!indigo_scheduler_points_ok(sky, task->points, task->header, start, start + task->duration, &reason)) {
			start = indigo_scheduler_points_next(sky, task->points, task->header, start, task->duration, limit, NULL);
		} else if (seeing_ok(sky, task, start)) {
			break;
		} else {
			// the altitude is interpolated between the grid points, so the airmass crosses the limit of the seeing at most once up to the next one
			time_t next = start - start % SCHEDULER_GRID_STEP + SCHEDULER_GRID_STEP;
			if (seeing_ok(sky, task, next)) {
				while (next - start > 1) {
					time_t middle = start + (next - start) / 2;
					if (seeing_ok(sky, task, middle)) {
						next = middle;
					} else {
						start = middle;
					}
				}
			}
			start = next;
		}
	}
	return start;
}

time_t indigo_scheduler_next_start(const scheduler_sky_grid *sky, const scheduler_plan_task *task, time_t from) {
	if (!task->selectable || task->conditions_blocked || task->runs_left <= 0) {
		return 0;
	}
	time_t origin = from > task->available_from ? from : task->available_from;
	time_t start = next_sky_start(sky, task, origin, 0);
	// a run in a cadence window starts by its latest start, the first run of a series where the whole series fits; the search ends where the search from the origin ends
	if (indigo_scheduler_header_cadence(task->header)) {
		bool first = indigo_scheduler_series_first(task);
		time_t limit = indigo_scheduler_search_end(sky, task->header, origin);
		while (start > 0) {
			if (task->cadence_until > 0 && start > task->cadence_until) {
				start = 0;
			} else if (!first || series_fits(sky, task, task->runs_left, start)) {
				break;
			} else {
				start = next_sky_start(sky, task, start - start % SCHEDULER_GRID_STEP + SCHEDULER_GRID_STEP, limit);
			}
		}
	}
	// a run must start in the semester, it may end after its END
	if (task->start_until > 0 && start >= task->start_until) {
		return 0;
	}
	return start;
}

time_t indigo_scheduler_cadence_reservation(const scheduler_sky_grid *sky, const scheduler_plan_task *task, time_t from) {
	if (task->cadence_until == 0 || task->runs_left <= 0) {
		return 0;
	}
	time_t start = indigo_scheduler_next_start(sky, task, from);
	if (start == 0) {
		return 0;
	}
	// the constraints hold from the forecast start on for hold seconds, the run may start up to its duration before they fail
	time_t last = start + indigo_scheduler_points_time_to_set(sky, task->points, task->header, start) - task->duration;
	if (last < start) {
		last = start;
	}
	return last < task->cadence_until ? last : task->cadence_until;
}

bool indigo_scheduler_cadence_outranks(const scheduler_header *b, time_t b_reservation, const scheduler_header *a, time_t a_reservation, bool b_first) {
	if (b_reservation == 0 || b->priority_class == SCHEDULER_PRIORITY_URGENT || a->priority_class == SCHEDULER_PRIORITY_URGENT) {
		return false;
	}
	if (b->priority_class != a->priority_class) {
		return b->priority_class > a->priority_class;
	}
	if (b->level != a->level) {
		return b->level > a->level;
	}
	if (a_reservation == 0) {
		return true;
	}
	return b_reservation < a_reservation || (b_reservation == a_reservation && b_first);
}

bool indigo_scheduler_run_interrupted(time_t start, int duration, time_t urgent_start) {
	return urgent_start > 0 && start + duration > urgent_start;
}

static bool is_urgent_task(const plan_context *ctx, int i) {
	return ctx->tasks[i].header->priority_class == SCHEDULER_PRIORITY_URGENT;
}

// the number of the next run of task i counted in successful runs, the REPEAT column: runs made, not the missed windows, + 1
static int run_number(const plan_context *ctx, const plan_state *state, int i) {
	return ctx->tasks[i].header->repeat - state->runs_left[i] - state->missed[i] + 1;
}

// the cadence window of the run after a run of task i ending at end, none without a cadence or when no run is left
static void cadence_next(const plan_context *ctx, plan_state *state, int i, time_t end) {
	const scheduler_header *header = ctx->tasks[i].header;
	if (indigo_scheduler_header_cadence(header) && state->runs_left[i] > 0) {
		state->cadence_from[i] = end + (time_t)header->repeat_every * 60;
		state->cadence_until[i] = state->cadence_from[i] + (time_t)header->repeat_tolerance * 60;
	} else {
		state->cadence_from[i] = state->cadence_until[i] = 0;
	}
}

// the forecast of a missed cadence window at t, as scheduler_task_tick() decides it: the window has passed or the task is available only after it
static void cadence_missed(const plan_context *ctx, plan_state *state, time_t t) {
	for (int i = 0; i < ctx->count; i++) {
		// the windows passed by t are missed one after the other, as the passes of the agent miss them before the task can start again; a window missed with continue takes a run, so the loop ends
		while (state->cadence_until[i] > 0 && state->runs_left[i] > 0 && (t > state->cadence_until[i] || state->available_from[i] > state->cadence_until[i])) {
			time_t until = state->cadence_until[i];
			const scheduler_plan_task *task = ctx->tasks + i;
			switch (task->header->repeat_missed) {
				case SCHEDULER_MISSED_RESTART:
					state->runs_left[i] = task->header->repeat;
					state->missed[i] = 0;
					state->cadence_from[i] = state->cadence_until[i] = 0;
					state->forecast_missed[i] = 0;
					state->forecast_restart[i] = true;
					if (state->available_from[i] > t) {
						state->available_from[i] = t;
					}
					break;
				case SCHEDULER_MISSED_FAIL:
					state->runs_left[i] = 0;
					state->cadence_from[i] = state->cadence_until[i] = 0;
					break;
				default:
					// as if the run had started at the latest start and taken its duration
					state->runs_left[i]--;
					state->missed[i]++;
					state->forecast_missed[i]++;
					state->available_from[i] = until + task->duration + (time_t)task->header->repeat_every * 60;
					cadence_next(ctx, state, i, until + task->duration);
					break;
			}
			state->urgent_order[i] = ctx->requeue_base + (unsigned long)(state->available_from[i] > ctx->now ? state->available_from[i] - ctx->now : 0);
		}
	}
}

// the account of the task has no time left: its runs do not start
static bool budget_spent(const plan_context *ctx, const plan_state *state, int i) {
	int account = ctx->tasks[i].account;
	return account > 0 && state->balance[account] <= 0;
}

// the time the pending cadence window of each task keeps free from t on
static void cadence_reserve(const plan_context *ctx, plan_state *state, time_t t) {
	for (int i = 0; i < ctx->count; i++) {
		state->cadence_reserved[i] = 0;
		// a task whose project hours the simulated runs have spent cannot start, as the live selection leaves out a deferred task
		if (state->cadence_until[i] == 0 || state->runs_left[i] <= 0 || is_urgent_task(ctx, i) || budget_spent(ctx, state, i)) {
			continue;
		}
		scheduler_plan_task task = ctx->tasks[i];
		task.runs_left = state->runs_left[i];
		task.available_from = state->available_from[i];
		task.cadence_from = state->cadence_from[i];
		task.cadence_until = state->cadence_until[i];
		state->cadence_reserved[i] = indigo_scheduler_cadence_reservation(ctx->sky, &task, t);
	}
}

// a run of task i from t on would make a task with a pending window that outranks it miss that window
static bool cadence_held(const plan_context *ctx, const plan_state *state, int i, time_t t) {
	for (int b = 0; b < ctx->count; b++) {
		if (b != i && state->cadence_reserved[b] > 0 && indigo_scheduler_run_interrupted(t, ctx->tasks[i].duration, state->cadence_reserved[b]) && indigo_scheduler_cadence_outranks(ctx->tasks[b].header, state->cadence_reserved[b], ctx->tasks[i].header, state->cadence_reserved[i], b < i)) {
			return true;
		}
	}
	return false;
}

// the first run of a series starts only where the whole series fits
static bool series_ok(const plan_context *ctx, const plan_state *state, int i, time_t t) {
	const scheduler_plan_task *task = ctx->tasks + i;
	return !indigo_scheduler_header_cadence(task->header) || state->runs_left[i] < task->header->repeat || series_fits(ctx->sky, task, state->runs_left[i], t);
}

// a run of an accounted task starting at t is charged to its account
static void charge_run(const plan_context *ctx, plan_state *state, int i) {
	int account = ctx->tasks[i].account;
	if (account > 0) {
		state->balance[account] -= ctx->tasks[i].duration;
	}
}

// a run of the task may start: the sky constraints hold for its duration, the measured seeing allows the start and, unless it is urgent, no reserved urgent start interrupts it
static bool start_ok(const plan_context *ctx, int i, time_t start) {
	const char *reason;
	const scheduler_plan_task *task = ctx->tasks + i;
	if (!indigo_scheduler_points_ok(ctx->sky, task->points, task->header, start, start + task->duration, &reason) || !seeing_ok(ctx->sky, task, start)) {
		return false;
	}
	if (task->start_until > 0 && start >= task->start_until) {
		return false;
	}
	if (!is_urgent_task(ctx, i)) {
		for (int k = 0; k < ctx->reserved_count; k++) {
			if (ctx->reserved[k] > start && indigo_scheduler_run_interrupted(start, task->duration, ctx->reserved[k])) {
				return false;
			}
		}
	}
	return true;
}

// the forecast start of an urgent task from from on, ctx->never for none; a start found holds for every later time up to it, so a search is made once for each start
static time_t urgent_start(const plan_context *ctx, const plan_state *state, int i, time_t from) {
	if (from < ctx->ineligible_from[i] || from > ctx->ineligible_until[i]) {
		scheduler_plan_task task = ctx->tasks[i];
		// with a cadence the runs and the window of the simulation decide
		if (ctx->cadence) {
			task.runs_left = state->runs_left[i];
			task.cadence_from = state->cadence_from[i];
			task.cadence_until = state->cadence_until[i];
		}
		time_t start = indigo_scheduler_next_start(ctx->sky, &task, from);
		ctx->ineligible_from[i] = from;
		ctx->ineligible_until[i] = start > 0 ? start : ctx->never;
	}
	return ctx->ineligible_until[i];
}

// the first forecast start of an urgent task with runs left from t on, ctx->never for none
static time_t next_urgent(const plan_context *ctx, const plan_state *state, time_t t) {
	time_t result = ctx->never;
	for (int i = 0; i < ctx->count; i++) {
		if (state->runs_left[i] > 0 && is_urgent_task(ctx, i) && !budget_spent(ctx, state, i)) {
			time_t start = urgent_start(ctx, state, i, state->available_from[i] > t ? state->available_from[i] : t);
			if (start < result) {
				result = start;
			}
		}
	}
	return result;
}

static void init_context(plan_context *ctx, const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, const scheduler_plan_hook *hooks, int hook_count, time_t now, time_t end, double setting_weight, double altitude_weight) {
	ctx->sky = sky;
	ctx->tasks = tasks;
	ctx->count = count > MAX_PLAN_TASKS ? MAX_PLAN_TASKS : count;
	ctx->hooks = hooks;
	ctx->hook_count = hook_count;
	ctx->now = now;
	ctx->end = end;
	ctx->setting_weight = setting_weight;
	ctx->altitude_weight = altitude_weight;
	ctx->flip = NULL;
	ctx->never = end + 366 * DAY;
	ctx->reserved_count = 0;
	ctx->cadence = false;
	ctx->forecast = NULL;
	for (int i = 0; i < ctx->count; i++) {
		ctx->ineligible_from[i] = ctx->ineligible_until[i] = 0;
		ctx->cadence = ctx->cadence || indigo_scheduler_header_cadence(tasks[i].header);
	}
	unsigned long last_order = 0;
	for (int i = 0; i < ctx->count; i++) {
		if (tasks[i].urgent_order > last_order) {
			last_order = tasks[i].urgent_order;
		}
	}
	// a task queued again after a delay gets the next urgent order at that time, later delays get later orders
	ctx->requeue_base = last_order + 1;
}

// the state at now: the running hooks and the running task come first and the simulation continues from their end; stores their runs when runs is not NULL
static int init_state(const plan_context *ctx, plan_state *state, scheduler_plan_run *runs, int max_runs) {
	const scheduler_plan_task *tasks = ctx->tasks;
	const scheduler_plan_hook *hooks = ctx->hooks;
	time_t now = ctx->now;
	for (int i = 0; i < ctx->count; i++) {
		state->runs_left[i] = tasks[i].selectable && !tasks[i].conditions_blocked ? tasks[i].runs_left : 0;
		state->available_from[i] = tasks[i].available_from;
		state->urgent_order[i] = state->available_from[i] > now ? ctx->requeue_base + (unsigned long)(state->available_from[i] - now) : tasks[i].urgent_order;
		state->balance[tasks[i].account > 0 && tasks[i].account <= SCHEDULER_PLAN_MAX_ACCOUNTS ? tasks[i].account : 0] = tasks[i].account_left;
		state->cadence_from[i] = tasks[i].cadence_from;
		state->cadence_until[i] = tasks[i].cadence_until;
		state->cadence_reserved[i] = 0;
		state->missed[i] = tasks[i].missed;
		state->forecast_missed[i] = 0;
		state->forecast_restart[i] = false;
	}
	state->balance[0] = 0;
	int stored = 0;
	state->t = now;
	state->next_hook = 0;
	while (state->next_hook < ctx->hook_count && hooks[state->next_hook].running && (runs == NULL || stored < max_runs)) {
		const scheduler_plan_hook *hook = hooks + state->next_hook;
		time_t end = hook->time + hook->duration;
		if (end < now + 60) {
			end = now + 60;
		}
		if (runs != NULL) {
			runs[stored].task = -1;
			runs[stored].hook = state->next_hook;
			runs[stored].run = 1;
			runs[stored].start = hook->time;
			runs[stored].end = end;
			runs[stored].running = true;
			stored++;
		}
		if (end > state->t) {
			state->t = end;
		}
		state->next_hook++;
	}
	for (int i = 0; i < ctx->count && (runs == NULL || stored < max_runs); i++) {
		if (tasks[i].running) {
			const scheduler_header *header = tasks[i].header;
			// an urgent task that can start before the run ends interrupts it, which can no longer be avoided, unless the scheduler lets the run finish
			time_t end = is_urgent_task(ctx, i) || tasks[i].running_to_end ? ctx->never : next_urgent(ctx, state, now);
			bool interrupted = end < tasks[i].running_end;
			if (!interrupted) {
				end = tasks[i].running_end;
			}
			if (runs != NULL) {
				runs[stored].task = i;
				runs[stored].hook = -1;
				runs[stored].run = header->repeat - tasks[i].runs_left - tasks[i].missed + 1;
				runs[stored].start = tasks[i].running_start;
				runs[stored].end = end;
				runs[stored].running = true;
				stored++;
			}
			if (end > state->t) {
				state->t = end;
			}
			if (interrupted) {
				// as the end of a preempted run: it is not counted and is retried after the retry delay, or the task fails
				if (header->preempted_fail) {
					state->runs_left[i] = 0;
				}
				state->available_from[i] = end + header->retry_after * 60;
			} else {
				// the running run is charged at its end, its time is reserved, also when the task itself is no longer selectable, deferred or blocked, as the run goes on
				if (!tasks[i].running_uncharged) {
					charge_run(ctx, state, i);
				}
				if (state->runs_left[i] > 0) {
					state->runs_left[i]--;
					state->available_from[i] = tasks[i].running_end + header->repeat_every * 60;
					state->urgent_order[i] = ctx->requeue_base + (unsigned long)(state->available_from[i] - now);
					cadence_next(ctx, state, i, tasks[i].running_end);
				}
			}
		}
	}
	return stored;
}

// simulates the greedy schedule from the state until the end and stores the runs
static int simulate(const plan_context *ctx, plan_state *state, scheduler_plan_run *runs, int stored, int max_runs) {
	const scheduler_sky_grid *sky = ctx->sky;
	const scheduler_plan_task *tasks = ctx->tasks;
	const scheduler_plan_hook *hooks = ctx->hooks;
	int count = ctx->count;
	while (state->t < ctx->end && stored < max_runs) {
		time_t t = state->t;
		// a hook never interrupts a run, it runs when the run ends
		if (state->next_hook < ctx->hook_count && hooks[state->next_hook].time <= t) {
			runs[stored].task = -1;
			runs[stored].hook = state->next_hook;
			runs[stored].run = 1;
			runs[stored].start = t;
			runs[stored].end = t + hooks[state->next_hook].duration;
			runs[stored].running = false;
			stored++;
			state->t += hooks[state->next_hook].duration;
			state->next_hook++;
			continue;
		}
		// the cadence windows missed by now, and the times the pending ones keep free
		if (ctx->cadence) {
			cadence_missed(ctx, state, t);
			cadence_reserve(ctx, state, t);
		}
		// the first urgent run from now on, no other run may be in progress then
		time_t reserved = next_urgent(ctx, state, t);
		int best = -1;
		double best_score = 0;
		for (int i = 0; i < count; i++) {
			if (state->runs_left[i] <= 0 || state->available_from[i] > t || budget_spent(ctx, state, i)) {
				continue;
			}
			if (tasks[i].start_until > 0 && t >= tasks[i].start_until) {
				continue;
			}
			bool urgent = is_urgent_task(ctx, i);
			if (urgent ? urgent_start(ctx, state, i, t) > t : indigo_scheduler_run_interrupted(t, tasks[i].duration, reserved)) {
				continue;
			}
			if (!urgent && t >= ctx->ineligible_from[i] && t < ctx->ineligible_until[i]) {
				continue;
			}
			const char *reason;
			if (!urgent && !indigo_scheduler_points_ok(sky, tasks[i].points, tasks[i].header, t, t + tasks[i].duration, &reason)) {
				// the search for the next start skips only starts that cannot pass
				time_t start = indigo_scheduler_points_next(sky, tasks[i].points, tasks[i].header, t, tasks[i].duration, ctx->end + tasks[i].duration, NULL);
				ctx->ineligible_from[i] = t;
				ctx->ineligible_until[i] = start > 0 ? start : ctx->end + 1;
				continue;
			}
			// the seeing changes with the airmass of the target, the search for the next start goes on at the next step
			if (!urgent && !seeing_ok(sky, tasks + i, t)) {
				continue;
			}
			// the first run of a series where the whole series fits, no run over a window another task keeps free
			if (ctx->cadence && ((!urgent && !series_ok(ctx, state, i, t)) || (!urgent && cadence_held(ctx, state, i, t)))) {
				continue;
			}
			// the same order as the scheduler: urgent tasks as submitted, then the highest score, ties to the earlier task
			double value = urgent ? 0 : indigo_scheduler_score(sky, tasks[i].target, tasks[i].points, tasks[i].header, t, ctx->setting_weight, ctx->altitude_weight, tasks[i].lookahead) + indigo_scheduler_cadence_pull(state->cadence_from[i], state->cadence_until[i], t);
			if (best < 0) {
				best = i;
				best_score = value;
			} else if (is_urgent_task(ctx, best)) {
				if (urgent && state->urgent_order[i] < state->urgent_order[best]) {
					best = i;
				}
			} else if (urgent || indigo_scheduler_score_better(tasks[i].header->priority_class, value, tasks[best].header->priority_class, best_score)) {
				best = i;
				best_score = value;
			}
		}
		if (best >= 0) {
			const scheduler_header *header = tasks[best].header;
			runs[stored].task = best;
			runs[stored].hook = -1;
			runs[stored].run = run_number(ctx, state, best);
			runs[stored].start = t;
			runs[stored].end = t + tasks[best].duration;
			runs[stored].running = false;
			if (ctx->forecast != NULL) {
				ctx->forecast[stored] = state->forecast_restart[best] ? -1 : (signed char)(state->forecast_missed[best] < 127 ? state->forecast_missed[best] : 127);
			}
			state->forecast_missed[best] = 0;
			state->forecast_restart[best] = false;
			stored++;
			state->t += tasks[best].duration;
			charge_run(ctx, state, best);
			state->runs_left[best]--;
			state->available_from[best] = state->t + header->repeat_every * 60;
			state->urgent_order[best] = ctx->requeue_base + (unsigned long)(state->available_from[best] - ctx->now);
			cadence_next(ctx, state, best, state->t);
			continue;
		}
		// nothing can start now, continue at the first time a task can
		time_t next = 0;
		for (int i = 0; i < count; i++) {
			// the urgent tasks start at reserved at the earliest
			if (state->runs_left[i] <= 0 || is_urgent_task(ctx, i) || budget_spent(ctx, state, i)) {
				continue;
			}
			time_t from = state->available_from[i] > t ? state->available_from[i] : t;
			// a start at or after the end ends the simulation like no start, so the search stops there
			time_t start = indigo_scheduler_points_next(sky, tasks[i].points, tasks[i].header, from, tasks[i].duration, ctx->end + tasks[i].duration, NULL);
			// a task held only by the seeing is tried again at the next step, a start of another task before it is not stepped over
			if (start == t) {
				start = t - t % SCHEDULER_GRID_STEP + SCHEDULER_GRID_STEP;
			}
			// a run that does not end before the urgent start cannot start later before it either
			if (tasks[i].start_until > 0 && start >= tasks[i].start_until) {
				start = 0;
			}
			if (start > 0 && !indigo_scheduler_run_interrupted(start, tasks[i].duration, reserved) && (next == 0 || start < next)) {
				next = start;
			}
			// the simulation looks again when a cadence window has passed, the next window or the restart of the series follows
			if (state->cadence_until[i] > 0 && state->cadence_until[i] >= t && (next == 0 || state->cadence_until[i] + 1 < next)) {
				next = state->cadence_until[i] + 1;
			}
		}
		if (next == 0 || reserved < next) {
			next = reserved;
		}
		if (state->next_hook < ctx->hook_count && hooks[state->next_hook].time < ctx->end && (next == 0 || hooks[state->next_hook].time < next)) {
			next = hooks[state->next_hook].time;
		}
		if (next >= ctx->end) {
			break;
		}
		state->t = next > t ? next : (t + SCHEDULER_GRID_STEP < reserved ? t + SCHEDULER_GRID_STEP : reserved);
	}
	return stored;
}

// the hooks due at the end, such as the night end hook, are planned when no run is in progress then
static int store_final_hooks(const plan_context *ctx, plan_state *state, scheduler_plan_run *runs, int stored, int max_runs) {
	const scheduler_plan_hook *hooks = ctx->hooks;
	while (state->next_hook < ctx->hook_count && stored < max_runs && hooks[state->next_hook].time <= ctx->end) {
		time_t start = hooks[state->next_hook].time > state->t ? hooks[state->next_hook].time : state->t;
		runs[stored].task = -1;
		runs[stored].hook = state->next_hook;
		runs[stored].run = 1;
		runs[stored].start = start;
		runs[stored].end = start + hooks[state->next_hook].duration;
		runs[stored].running = false;
		stored++;
		state->t = runs[stored - 1].end;
		state->next_hook++;
	}
	return stored;
}

time_t indigo_scheduler_plan_cut(const scheduler_plan_run *runs, int stored, int max_runs, time_t end) {
	int counted = 0;
	time_t cut = 0;
	for (int i = 0; i < stored; i++) {
		if (runs[i].task >= 0 || runs[i].start < end) {
			counted++;
		}
		if (runs[i].task >= 0 && runs[i].end > cut) {
			cut = runs[i].end;
		}
	}
	return counted >= max_runs ? cut : 0;
}

int indigo_scheduler_plan(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, time_t now, time_t end, double setting_weight, double altitude_weight, scheduler_plan_run *runs, int max_runs) {
	return indigo_scheduler_plan_with_hooks(sky, tasks, count, NULL, 0, now, end, setting_weight, altitude_weight, runs, max_runs);
}

// the COMPACT plan, with the missed cadence windows it forecasts before each stored run in forecast (NULL for none)
static int plan_compact(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, const scheduler_plan_hook *hooks, int hook_count, time_t now, time_t end, double setting_weight, double altitude_weight, scheduler_plan_run *runs, int max_runs, signed char *forecast) {
	plan_context ctx;
	time_t ineligible_from[MAX_PLAN_TASKS], ineligible_until[MAX_PLAN_TASKS];
	ctx.ineligible_from = ineligible_from;
	ctx.ineligible_until = ineligible_until;
	init_context(&ctx, sky, tasks, count, hooks, hook_count, now, end, setting_weight, altitude_weight);
	ctx.forecast = forecast;
	// the state is large, it stays off the stack of the caller's thread
	plan_state *state = indigo_safe_malloc(sizeof(plan_state));
	int stored = init_state(&ctx, state, runs, max_runs);
	stored = simulate(&ctx, state, runs, stored, max_runs);
	stored = store_final_hooks(&ctx, state, runs, stored, max_runs);
	free(state);
	return stored;
}

int indigo_scheduler_plan_with_hooks(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, const scheduler_plan_hook *hooks, int hook_count, time_t now, time_t end, double setting_weight, double altitude_weight, scheduler_plan_run *runs, int max_runs) {
	return plan_compact(sky, tasks, count, hooks, hook_count, now, end, setting_weight, altitude_weight, runs, max_runs, NULL);
}

// -------------------------------------------------------------------------------- VISIBILITY

// the dynamic programme places the starts on whole minutes, which windows and the sky grid share; a run placed within a minute after t0 or the previous run or hook starts at its end
#define VIS_STEP	60
// the longest plan arranged, in minutes
#define VIS_MAX_MINUTES	1440
// the states of the remaining repeat spacing within one span of runs
#define VIS_MAX_UNITS	120
// the most states of one dynamic programme, which bounds its memory
#define VIS_MAX_STATES	2000000L
#define VIS_MAX_HOOKS	8
// the value of an infeasible start or order
#define VIS_NONE	-1e300
// a minute before every start
#define VIS_NO_MINUTE	-1000000
// the arrangements of one order that fix a pair of runs of a cadence the spans do not count
#define VIS_LOOSE_PASSES	4

// a task run in an order, pinned to the minute pin when it is not -1, which holds its exact COMPACT start at
typedef struct {
	int task;
	int pin;
	time_t at;
} vis_run;

// task runs in an order with their best starts and the summed value, VIS_NONE when they have no feasible arrangement
typedef struct {
	vis_run runs[SCHEDULER_VISIBILITY_MAX_RUNS];
	int minutes[SCHEDULER_VISIBILITY_MAX_RUNS];
	int count;
	double value;
} vis_order;

// the inputs and buffers of the dynamic programme of one plan
typedef struct {
	const plan_context *ctx;
	const plan_state *state;
	// minute g starts at base + g * VIS_STEP, the starts are the minutes 0 to minutes - 1; the plan starts at the minute origin (0 or negative), the first whole minute after the running task or hook, and base is the first minute a run may start
	time_t base;
	int minutes;
	int origin;
	// per task: the run length in minutes, the first minute of its first run, the repeat spacing in minutes, whether its run may start at each minute and its run quality there weighted by the run duration (NULL for a task without runs to plan), the minute of the best value and whether it may start at all
	int length[MAX_PLAN_TASKS];
	int lower[MAX_PLAN_TASKS];
	int spacing[MAX_PLAN_TASKS];
	unsigned char *ok[MAX_PLAN_TASKS];
	double *value[MAX_PLAN_TASKS];
	int best_minute[MAX_PLAN_TASKS];
	bool startable[MAX_PLAN_TASKS];
	// the hooks not yet run, by time, as their first minute; the hooks i to j - 1 move the end x of a run to max(x + shift[i][j], floor[i][j])
	int hook_count;
	int hook_minute[VIS_MAX_HOOKS];
	int hook_shift[VIS_MAX_HOOKS + 1][VIS_MAX_HOOKS + 1];
	int hook_floor[VIS_MAX_HOOKS + 1][VIS_MAX_HOOKS + 1];
	// buffers, grown as needed
	double *layers[2];
	size_t layer_size;
	int *back;
	size_t back_size;
	double *prefix;
	int *prefix_arg;
	double *window;
	int *window_arg;
	size_t window_size;
	double *keys;
	int *keys_arg;
	size_t keys_size;
	double *diagonals;
	int *diagonals_arg;
	size_t diagonals_size;
	// per task with a cadence, see vis_cadence_prepare(): the windows COMPACT forecasts as missed before the n-th run of the task in an order, -1 for a restart of the series (NULL without a cadence), and whether a run may start at each minute as the first run of a series, where the whole series fits (NULL for a task without one); per task, the most runs of the task in an order
	signed char (*missed)[SCHEDULER_VISIBILITY_MAX_RUNS];
	unsigned char *series[MAX_PLAN_TASKS];
	int cap[MAX_PLAN_TASKS];
	// COMPACT forecasts a missed window before a run, and the arrangement follows the forecast (missed and cap) or keeps every window
	bool forecast, use_forecast;
	// the range maxima of a layer for the latest start of a cadence, see vis_sparse_build()
	double *sparse;
	int *sparse_arg;
	size_t sparse_size;
	// the cell updates done and allowed
	long work, limit;
	bool exhausted;
} vis_context;

static int max_int(int a, int b) {
	return a > b ? a : b;
}

static int min_int(int a, int b) {
	return a < b ? a : b;
}

// the first minute at or after t, negative before the first start
static int vis_minute(const vis_context *vc, time_t t) {
	if (t <= vc->base) {
		return -(int)((vc->base - t) / VIS_STEP);
	}
	return (int)((t - vc->base + VIS_STEP - 1) / VIS_STEP);
}

// the value J of a run of task i starting at start is vis_run_gain() - vis_run_cost(), the cost only for a run that is not urgent; every VISIBILITY value (the tables, the COMPACT plan and a kept plan at its exact starts) is summed from these two, in this order, so the values compare bit for bit; the lookahead bonus of the task counts as quality points of every run, the same at every start, so it decides which runs are planned, not where they start, and a bonus of 0 leaves J bit for bit
static double vis_run_gain(const plan_context *ctx, int i, time_t start) {
	const scheduler_plan_task *task = ctx->tasks + i;
	double quality = indigo_scheduler_run_quality(ctx->sky, task->target, task->header, start, task->duration);
	return ((quality > 0 ? quality : 0) + task->lookahead) * task->duration / 3600.0;
}

// an hour lost to a flip costs as much as an hour of full-quality imaging; an urgent run keeps its COMPACT start, its flip cannot be avoided and is not counted
static double vis_run_cost(const plan_context *ctx, int i, time_t start) {
	const scheduler_plan_task *task = ctx->tasks + i;
	return 100 * indigo_scheduler_flip_loss(ctx->sky, task->target, task->header, start, task->duration, ctx->flip);
}

// the tables of a task with runs to plan
static void vis_table(vis_context *vc, int i) {
	const plan_context *ctx = vc->ctx;
	const scheduler_plan_task *task = ctx->tasks + i;
	vc->ok[i] = indigo_safe_malloc(vc->minutes);
	vc->value[i] = indigo_safe_malloc(sizeof(double) * vc->minutes);
	vc->best_minute[i] = -1;
	vc->startable[i] = false;
	// an urgent run keeps its COMPACT start, its value is needed there whatever the constraints say at the whole minute
	bool urgent = is_urgent_task(ctx, i);
	// a flip cost can make every value negative
	double best = VIS_NONE;
	for (int g = 0; g < vc->minutes; g++) {
		time_t start = vc->base + (time_t)g * VIS_STEP;
		vc->ok[i][g] = start < ctx->end && start_ok(ctx, i, start);
		vc->value[i][g] = 0;
		if (vc->ok[i][g] || urgent) {
			vc->value[i][g] = vis_run_gain(ctx, i, start);
			if (!urgent) {
				vc->value[i][g] -= vis_run_cost(ctx, i, start);
			}
		}
		if (vc->ok[i][g] && g >= vc->lower[i]) {
			vc->startable[i] = true;
			if (vc->value[i][g] > best + QUALITY_EPSILON) {
				best = vc->value[i][g];
				vc->best_minute[i] = g;
			}
		}
	}
}

// the first whole minute from origin on at which a run may start: the first whole minute at which a task with runs to plan is past its delay and its constraints hold for its duration, as vis_table() checks them, or the minute of an urgent run pinned at pinned (0 for none); the end of the plan when no run may start
static time_t vis_first_start(const plan_context *ctx, const plan_state *state, time_t origin, time_t pinned) {
	time_t first = ctx->end;
	if (pinned > 0) {
		first = (pinned + VIS_STEP - 1) / VIS_STEP * VIS_STEP;
	}
	for (int i = 0; i < ctx->count && first > origin; i++) {
		if (state->runs_left[i] <= 0) {
			continue;
		}
		time_t from = state->available_from[i] > origin ? (state->available_from[i] + VIS_STEP - 1) / VIS_STEP * VIS_STEP : origin;
		if (from >= first) {
			continue;
		}
		const scheduler_header *header = ctx->tasks[i].header;
		if (header->window_kind == SCHEDULER_WINDOW_NONE) {
			// without a window the constraints change only on the sky grid points, which the search visits
			time_t start = indigo_scheduler_points_next(ctx->sky, ctx->tasks[i].points, header, from, ctx->tasks[i].duration, first + ctx->tasks[i].duration, NULL);
			start = start / VIS_STEP * VIS_STEP;
			if (start > 0 && start < first) {
				first = start;
			}
		} else {
			// a window opens on any whole minute, every minute is checked
			const char *reason;
			for (time_t start = from; start < first; start += VIS_STEP) {
				if (indigo_scheduler_points_ok(ctx->sky, ctx->tasks[i].points, header, start, start + ctx->tasks[i].duration, &reason)) {
					first = start;
					break;
				}
			}
		}
	}
	return first > origin ? first : origin;
}

static vis_context *vis_prepare(const plan_context *ctx, const plan_state *state, time_t pinned) {
	int pending = ctx->hook_count - state->next_hook;
	time_t origin = (state->t + VIS_STEP - 1) / VIS_STEP * VIS_STEP;
	// the grid starts at the first minute a run may start, not at now: a plan made by day to the end of the next night may last longer than VIS_MAX_MINUTES
	time_t base = vis_first_start(ctx, state, origin, pinned);
	int minutes = ctx->end > base ? (int)((ctx->end - base + VIS_STEP - 1) / VIS_STEP) : 0;
	if (pending > VIS_MAX_HOOKS || minutes > VIS_MAX_MINUTES) {
		return NULL;
	}
	vis_context *vc = indigo_safe_malloc(sizeof(vis_context));
	memset(vc, 0, sizeof(vis_context));
	vc->ctx = ctx;
	vc->state = state;
	vc->base = base;
	vc->minutes = minutes;
	vc->origin = -(int)((base - origin) / VIS_STEP);
	if (minutes <= 0) {
		return vc;
	}
	for (int i = 0; i < ctx->count; i++) {
		int length = (ctx->tasks[i].duration + VIS_STEP - 1) / VIS_STEP;
		vc->length[i] = length > 0 ? length : 1;
		vc->lower[i] = max_int(vis_minute(vc, state->available_from[i]), 0);
		vc->spacing[i] = ctx->tasks[i].header->repeat_every > 0 ? ctx->tasks[i].header->repeat_every : 0;
		vc->cap[i] = state->runs_left[i];
		if (state->runs_left[i] > 0) {
			vis_table(vc, i);
		}
	}
	vc->hook_count = pending;
	int length[VIS_MAX_HOOKS];
	for (int h = 0; h < pending; h++) {
		const scheduler_plan_hook *hook = ctx->hooks + state->next_hook + h;
		vc->hook_minute[h] = vis_minute(vc, hook->time);
		length[h] = (hook->duration + VIS_STEP - 1) / VIS_STEP;
	}
	for (int i = 0; i < pending; i++) {
		int shift = 0, floor = VIS_NO_MINUTE;
		for (int j = i + 1; j <= pending; j++) {
			shift += length[j - 1];
			floor = max_int(floor, vc->hook_minute[j - 1]) + length[j - 1];
			vc->hook_shift[i][j] = shift;
			vc->hook_floor[i][j] = floor;
		}
	}
	vc->prefix = indigo_safe_malloc(sizeof(double) * minutes);
	vc->prefix_arg = indigo_safe_malloc(sizeof(int) * minutes);
	return vc;
}

static void vis_release(vis_context *vc) {
	if (vc == NULL) {
		return;
	}
	for (int i = 0; i < MAX_PLAN_TASKS; i++) {
		indigo_safe_free(vc->ok[i]);
		indigo_safe_free(vc->value[i]);
		indigo_safe_free(vc->series[i]);
	}
	indigo_safe_free(vc->missed);
	indigo_safe_free(vc->sparse);
	indigo_safe_free(vc->sparse_arg);
	indigo_safe_free(vc->layers[0]);
	indigo_safe_free(vc->layers[1]);
	indigo_safe_free(vc->back);
	indigo_safe_free(vc->prefix);
	indigo_safe_free(vc->prefix_arg);
	indigo_safe_free(vc->window);
	indigo_safe_free(vc->window_arg);
	indigo_safe_free(vc->keys);
	indigo_safe_free(vc->keys_arg);
	indigo_safe_free(vc->diagonals);
	indigo_safe_free(vc->diagonals_arg);
	free(vc);
}

// grows a pair of buffers of size elements each
static void vis_reserve(double **values, int **args, size_t *size, size_t needed) {
	if (needed > *size) {
		*values = indigo_safe_realloc(*values, sizeof(double) * needed);
		*args = indigo_safe_realloc(*args, sizeof(int) * needed);
		*size = needed;
	}
}

// the cadence window of the run n (from 0) of task i in an order: after the previous run of the task ending at last_end (seen) or as its first run, the earliest start from, the latest start until (0 for none) and whether it is the first run of a series, which starts only where the whole series fits; the windows COMPACT forecasts as missed before the run move the window as the missed action does: continue by as many windows, restart makes it a first run after the missed window
static void vis_cadence_window(const vis_context *vc, int i, int n, bool seen, time_t last_end, time_t *from, time_t *until, bool *series) {
	const plan_context *ctx = vc->ctx;
	const plan_state *state = vc->state;
	const scheduler_plan_task *task = ctx->tasks + i;
	const scheduler_header *header = task->header;
	int missed = vc->use_forecast && n < SCHEDULER_VISIBILITY_MAX_RUNS ? vc->missed[i][n] : 0;
	time_t every = (time_t)header->repeat_every * 60, tolerance = (time_t)header->repeat_tolerance * 60;
	*series = false;
	if (seen) {
		if (missed < 0) {
			*from = last_end + every + tolerance + 1;
			*until = 0;
			*series = true;
		} else {
			// a missed window is followed by the next one after its latest start, the run assumed then and the pause
			*from = last_end + every + (time_t)missed * (tolerance + task->duration + every);
			*until = *from + tolerance;
		}
		return;
	}
	*from = state->available_from[i];
	*until = 0;
	if (missed < 0) {
		if (state->cadence_until[i] > 0 && *from <= state->cadence_until[i]) {
			*from = state->cadence_until[i] + 1;
		}
		*series = true;
	} else {
		if (state->cadence_until[i] > 0) {
			time_t shift = (time_t)missed * (state->cadence_until[i] - state->cadence_from[i] + task->duration + every);
			if (*from < state->cadence_from[i] + shift) {
				*from = state->cadence_from[i] + shift;
			}
			*until = state->cadence_until[i] + shift;
		}
		*series = state->runs_left[i] >= header->repeat;
	}
}

// the run n of task i at start keeps its cadence window, see vis_cadence_window(); the whole series of a first run is looked up at the grid minute g, or computed when g is -1
static bool vis_cadence_start_ok(const vis_context *vc, int i, int n, bool seen, time_t last_end, time_t start, int g) {
	const scheduler_plan_task *task = vc->ctx->tasks + i;
	if (!indigo_scheduler_header_cadence(task->header)) {
		return true;
	}
	time_t from, until;
	bool series;
	vis_cadence_window(vc, i, n, seen, last_end, &from, &until, &series);
	if (start < from || (until > 0 && start > until)) {
		return false;
	}
	if (!series) {
		return true;
	}
	if (g >= 0 && g < vc->minutes && vc->series[i] != NULL) {
		return vc->series[i][g];
	}
	return series_fits(vc->ctx->sky, task, task->header->repeat, start);
}

// the last whole minute at or before t, -1 before the first start
static int vis_minute_floor(const vis_context *vc, time_t t) {
	return t < vc->base ? -1 : (int)((t - vc->base) / VIS_STEP);
}

// the cadences of an order, from the runs of the COMPACT plan from fixed to stored and its forecast (NULL for none): the windows missed before each run of a task, the most runs of a task that misses one (the runs COMPACT plans, no run is added in a window COMPACT gives away), the minutes a first run of a series may start at and the first start and best minute of a task within the window of its first run
static void vis_cadence_prepare(vis_context *vc, const scheduler_plan_run *runs, int fixed, int stored, const signed char *forecast) {
	const plan_context *ctx = vc->ctx;
	if (!ctx->cadence || vc->minutes <= 0) {
		return;
	}
	vc->missed = indigo_safe_malloc(sizeof(*vc->missed) * ctx->count);
	memset(vc->missed, 0, sizeof(*vc->missed) * ctx->count);
	if (forecast != NULL) {
		int nth[MAX_PLAN_TASKS] = { 0 };
		bool missing[MAX_PLAN_TASKS] = { false };
		for (int k = fixed; k < stored; k++) {
			int i = runs[k].task;
			if (i < 0 || runs[k].running || !indigo_scheduler_header_cadence(ctx->tasks[i].header)) {
				continue;
			}
			if (nth[i] < SCHEDULER_VISIBILITY_MAX_RUNS) {
				vc->missed[i][nth[i]] = forecast[k];
			}
			missing[i] = missing[i] || forecast[k] != 0;
			vc->forecast = vc->forecast || forecast[k] != 0;
			nth[i]++;
		}
		// following the forecast, a task keeps the runs COMPACT plans after a missed window: a window COMPACT gives away gets no run
		for (int i = 0; i < ctx->count; i++) {
			if (missing[i]) {
				vc->cap[i] = nth[i];
			}
		}
	}
	for (int i = 0; i < ctx->count; i++) {
		const scheduler_plan_task *task = ctx->tasks + i;
		if (vc->ok[i] == NULL || !indigo_scheduler_header_cadence(task->header)) {
			continue;
		}
		bool restart = false;
		for (int n = 0; n < SCHEDULER_VISIBILITY_MAX_RUNS && !restart; n++) {
			restart = vc->missed[i][n] < 0;
		}
		time_t from, until;
		bool series;
		vis_cadence_window(vc, i, 0, false, 0, &from, &until, &series);
		if (series || restart) {
			vc->series[i] = indigo_safe_malloc(vc->minutes);
			for (int g = 0; g < vc->minutes; g++) {
				vc->series[i][g] = vc->ok[i][g] && series_fits(ctx->sky, task, task->header->repeat, vc->base + (time_t)g * VIS_STEP);
			}
			vc->work += vc->minutes;
		}
		// the first run starts within its window
		int lower = max_int(vc->lower[i], vis_minute(vc, from)), upper = until > 0 ? vis_minute_floor(vc, until) : vc->minutes - 1;
		double best = VIS_NONE;
		vc->startable[i] = false;
		vc->best_minute[i] = -1;
		for (int g = max_int(lower, 0); g <= upper && g < vc->minutes; g++) {
			if (vc->ok[i][g] && (!series || vc->series[i][g])) {
				vc->startable[i] = true;
				if (vc->value[i][g] > best + QUALITY_EPSILON) {
					best = vc->value[i][g];
					vc->best_minute[i] = g;
				}
			}
		}
	}
}

// the value of a run starting at minute g, VIS_NONE when it may not start there: from lower on where ok allows it, the table of vis_ok()
static double vis_value(const vis_context *vc, const vis_run *run, int g, int lower, const unsigned char *ok) {
	if (g < lower) {
		return VIS_NONE;
	}
	if (run->pin >= 0) {
		return g == run->pin ? vc->value[run->task][g] : VIS_NONE;
	}
	return ok[g] ? vc->value[run->task][g] : VIS_NONE;
}

// the minutes a run may start at: where its constraints hold or, as the first run of a series (series), where the whole series fits as well
static const unsigned char *vis_ok(const vis_context *vc, const vis_run *run, bool series) {
	return series && vc->series[run->task] != NULL ? vc->series[run->task] : vc->ok[run->task];
}

// the last minute a run may start at: the end of the grid, or the latest start upper of a cadence for a run that is not pinned
static int vis_top(const vis_context *vc, const vis_run *run, int upper) {
	return run->pin >= 0 || upper >= vc->minutes ? vc->minutes - 1 : upper;
}

// the range maxima of a layer of n minutes: level p holds the maximum over [g, g + 2^p) and its earliest minute, for vis_sparse_max()
static void vis_sparse_build(vis_context *vc, const double *layer, int n) {
	int levels = 1;
	while ((1 << levels) <= n) {
		levels++;
	}
	vis_reserve(&vc->sparse, &vc->sparse_arg, &vc->sparse_size, (size_t)n * levels);
	for (int g = 0; g < n; g++) {
		vc->sparse[g] = layer[g];
		vc->sparse_arg[g] = g;
	}
	for (int p = 1; p < levels; p++) {
		int half = 1 << (p - 1);
		for (int g = 0; g + (1 << p) <= n; g++) {
			long a = (long)(p - 1) * n + g, b = a + half, c = (long)p * n + g;
			long take = vc->sparse[a] >= vc->sparse[b] ? a : b;
			vc->sparse[c] = vc->sparse[take];
			vc->sparse_arg[c] = vc->sparse_arg[take];
		}
	}
	vc->work += (long)n * levels;
}

// the maximum of the layer of vis_sparse_build() over [from, to] with its earliest minute in arg
static double vis_sparse_max(const vis_context *vc, int n, int from, int to, int *arg) {
	int p = 0;
	while ((2 << p) <= to - from + 1) {
		p++;
	}
	long a = (long)p * n + from, b = (long)p * n + to - (1 << p) + 1;
	long take = vc->sparse[a] >= vc->sparse[b] ? a : b;
	*arg = vc->sparse_arg[take];
	return vc->sparse[take];
}

// checks an arrangement in seconds against the hooks, the night end, the delays and the repeat spacing, as the scheduler would run it
static bool vis_valid(const vis_context *vc, const vis_run *runs, const int *minutes, int count) {
	const plan_context *ctx = vc->ctx;
	const scheduler_plan_hook *hooks = ctx->hooks;
	time_t x = vc->state->t;
	int next_hook = vc->state->next_hook;
	time_t last_end[MAX_PLAN_TASKS];
	bool seen[MAX_PLAN_TASKS] = { false };
	unsigned char nth[MAX_PLAN_TASKS];
	if (ctx->cadence) {
		memset(nth, 0, sizeof(unsigned char) * ctx->count);
	}
	for (int k = 0; k < count; k++) {
		int i = runs[k].task;
		const scheduler_plan_task *task = ctx->tasks + i;
		time_t start = vc->base + (time_t)minutes[k] * VIS_STEP;
		while (next_hook < ctx->hook_count && hooks[next_hook].time <= start) {
			x = (hooks[next_hook].time > x ? hooks[next_hook].time : x) + hooks[next_hook].duration;
			next_hook++;
		}
		if (start < x || start >= ctx->end) {
			return false;
		}
		if (seen[i] ? start < last_end[i] + task->header->repeat_every * 60 : start < vc->state->available_from[i]) {
			return false;
		}
		// an urgent run keeps its exact COMPACT start, in its window
		if (ctx->cadence && !vis_cadence_start_ok(vc, i, nth[i]++, seen[i], last_end[i], runs[k].pin >= 0 ? runs[k].at : start, runs[k].pin >= 0 ? -1 : minutes[k])) {
			return false;
		}
		seen[i] = true;
		last_end[i] = x = start + task->duration;
	}
	return true;
}

// the runs of an order at their starts keep their cadences
static bool vis_cadence_ok(const vis_context *vc, const vis_order *order, const time_t *starts) {
	const plan_context *ctx = vc->ctx;
	time_t last_end[MAX_PLAN_TASKS];
	bool seen[MAX_PLAN_TASKS] = { false };
	unsigned char nth[MAX_PLAN_TASKS] = { 0 };
	for (int k = 0; k < order->count; k++) {
		int i = order->runs[k].task;
		int g = (starts[k] - vc->base) % VIS_STEP == 0 && starts[k] >= vc->base ? (int)((starts[k] - vc->base) / VIS_STEP) : -1;
		if (!vis_cadence_start_ok(vc, i, nth[i]++, seen[i], last_end[i], starts[k], g)) {
			return false;
		}
		seen[i] = true;
		last_end[i] = starts[k] + ctx->tasks[i].duration;
	}
	return true;
}

// the layer of a run adjacent to the previous run of its cadence, which it follows by the pause local at least and whose start it follows by reach minutes at most: as in vis_arrange(), the best previous start in each stretch between hook minutes, here from g - reach on, a range maximum of the previous layer (width 1)
static void vis_reach_layer(vis_context *vc, const vis_run *run, const double *previous_layer, double *layer, int w, int *back, int lower, const unsigned char *ok, int top, int d, int local, int reach) {
	int grid = vc->minutes, hook_count = vc->hook_count, due = 0;
	vis_sparse_build(vc, previous_layer, grid);
	for (int g = 0; g <= top; g++) {
		while (due < hook_count && vc->hook_minute[due] <= g) {
			due++;
		}
		double value = vis_value(vc, run, g, lower, ok);
		if (value <= VIS_NONE) {
			continue;
		}
		double best = VIS_NONE;
		int arg = -1;
		for (int i = 0; i <= due; i++) {
			int from = max_int(i == 0 ? 0 : max_int(vc->hook_minute[i - 1], 0), g - reach);
			int to = i < due ? vc->hook_minute[i] - 1 : grid - 1;
			int shift = i < due ? vc->hook_shift[i][due] : 0;
			if (i < due && vc->hook_floor[i][due] > g) {
				continue;
			}
			to = min_int(to, g - d - max_int(shift, local));
			int at;
			double found = to >= from ? vis_sparse_max(vc, grid, from, to, &at) : VIS_NONE;
			if (found > best) {
				best = found;
				arg = at;
			}
		}
		if (best > VIS_NONE) {
			layer[g * w] = value + best;
			back[g * w] = arg;
		}
	}
}

// the layer of a run in a span that keeps the latest start of a cadence, or of the run after it (left, the room that may be left at the end, -1 within the span): the room left falls by the whole units u of each gap and lands exactly on the room left, none below 0, along the diagonals of vis_arrange(); at the end of the span at most left units may be left, so the gaps fill the pause
static void vis_room_layer(vis_context *vc, const vis_run *run, double *layer, int w, int *back, int lower, const unsigned char *ok, int top, int d, int u, int pw, int key_count, int left, int initial) {
	for (int g = 0; g <= top; g++) {
		double value = vis_value(vc, run, g, lower, ok);
		int c = g - d;
		if (value <= VIS_NONE || c < 0) {
			continue;
		}
		if (left < 0) {
			for (int r = 0; r < w && c + r * u < key_count; r++) {
				int diagonal = (c + r * u) * pw + r;
				if (vc->diagonals[diagonal] > VIS_NONE) {
					layer[g * w + r] = value + vc->diagonals[diagonal];
					back[g * w + r] = vc->diagonals_arg[diagonal];
				}
			}
		} else {
			double best = VIS_NONE;
			int arg = -1;
			for (int r = 0; r <= left && c + r * u < key_count; r++) {
				int diagonal = (c + r * u) * pw + r;
				if (vc->diagonals[diagonal] > best) {
					best = vc->diagonals[diagonal];
					arg = vc->diagonals_arg[diagonal];
				}
			}
			if (best > VIS_NONE) {
				layer[g * w + initial] = value + best;
				back[g * w + initial] = arg;
			}
		}
	}
	vc->work += (long)vc->minutes * (left < 0 ? w : left + 1);
}

// the best previous start of a span layer of width pw by the key g + r * u of its start g and remaining spacing r, the best of all keys up to each key, see vis_arrange()
static void vis_keys(vis_context *vc, const double *previous_layer, int grid, int pw, int u, int key_count) {
	for (int key = 0; key < key_count; key++) {
		vc->keys[key] = VIS_NONE;
		vc->keys_arg[key] = -1;
	}
	for (int g = 0; g < grid; g++) {
		for (int r = 0; r < pw; r++) {
			int key = g + r * u;
			if (previous_layer[g * pw + r] > vc->keys[key]) {
				vc->keys[key] = previous_layer[g * pw + r];
				vc->keys_arg[key] = g * pw + r;
			}
		}
	}
	for (int key = 1; key < key_count; key++) {
		if (!(vc->keys[key] > vc->keys[key - 1])) {
			vc->keys[key] = vc->keys[key - 1];
			vc->keys_arg[key] = vc->keys_arg[key - 1];
		}
	}
}

// the bounds of the run n of task i with a cadence in an order, see vis_cadence_window(), in whole minutes rounded to the safe side: as the first run of the task (not seen) the first and the last minute of its window; after the previous run the pause in minutes and the most minutes from the start of the previous run to its latest start (-1 for none); whether it is the first run of a series
static void vis_cadence_run(const vis_context *vc, int i, int n, bool seen, int *lower, int *upper, bool *series, int *spacing, int *most) {
	time_t from, until;
	vis_cadence_window(vc, i, n, seen, 0, &from, &until, series);
	if (!seen) {
		*lower = max_int(vc->lower[i], vis_minute(vc, from));
		*upper = until > 0 ? vis_minute_floor(vc, until) : INT_MAX;
	} else {
		*spacing = (int)((from + VIS_STEP - 1) / VIS_STEP);
		*most = until > 0 ? (int)((vc->ctx->tasks[i].duration + until) / VIS_STEP) : -1;
	}
}

// the span from the run previous to the run k of a task with a cadence: its gaps add up to at least need and at most limit minutes, limit from most minutes between the two starts; the span counts the room left below the limit in units of u minutes, the gaps rounded down and the room reduced by what that can miss, so both bounds hold; false when the order cannot keep them; a span over a run of another span, or without room because its runs fill the time up to the latest start, is not counted, *loose tells that the pair is checked after the arrangement, see vis_arrange()
static bool vis_room_span(const int *length, int previous, int k, int most, int need, int *span, int *units, int *unit, bool *room, int *room_left, bool *loose) {
	int limit = most, gaps = k - previous;
	for (int j = previous; j < k; j++) {
		limit -= length[j];
	}
	if (limit < 0 || limit < need) {
		return false;
	}
	int u = max_int((limit + VIS_MAX_UNITS - 1) / VIS_MAX_UNITS, 1);
	int total = limit - (u - 1) * gaps < 0 ? -1 : (limit - (u - 1) * gaps) / u, low = need > 0 ? (need + u - 1) / u : 0;
	if (total < low) {
		return false;
	}
	bool overlaps = false;
	for (int j = previous; j < k; j++) {
		overlaps = overlaps || span[j] >= 0;
	}
	*loose = overlaps || total == 0;
	if (overlaps) {
		return true;
	}
	for (int j = previous; j < k && total > 0; j++) {
		span[j] = previous;
		units[j] = total;
		unit[j] = u;
		room[j] = true;
		room_left[j] = total - low;
	}
	return true;
}

// the best starts of task runs in a fixed order and their summed value, VIS_NONE when the order has no feasible arrangement or the work budget is used up; a dynamic programme over the start minute of each run, extended by the remaining repeat spacing within a span of runs between two runs of a task
static double vis_arrange(vis_context *vc, const vis_run *runs, int count, int *minutes) {
	if (count <= 0) {
		return 0;
	}
	if (vc->minutes <= 0) {
		return VIS_NONE;
	}
	if (vc->work >= vc->limit) {
		vc->exhausted = true;
		return VIS_NONE;
	}
	int grid = vc->minutes;
	int length[SCHEDULER_VISIBILITY_MAX_RUNS], local[SCHEDULER_VISIBILITY_MAX_RUNS], lower[SCHEDULER_VISIBILITY_MAX_RUNS], span[SCHEDULER_VISIBILITY_MAX_RUNS], units[SCHEDULER_VISIBILITY_MAX_RUNS], unit[SCHEDULER_VISIBILITY_MAX_RUNS], width[SCHEDULER_VISIBILITY_MAX_RUNS];
	// with a cadence: the last minute of the first run of a task, the most minutes from the start of the previous run of the task to an adjacent run (-1 for no limit), a first run of a series, and per run of a span that keeps the latest start, the units of it left at most when the span ends
	int upper[SCHEDULER_VISIBILITY_MAX_RUNS], reach[SCHEDULER_VISIBILITY_MAX_RUNS], room_left[SCHEDULER_VISIBILITY_MAX_RUNS];
	bool series[SCHEDULER_VISIBILITY_MAX_RUNS], room[SCHEDULER_VISIBILITY_MAX_RUNS];
	// with a cadence, the pairs of runs of a task the spans cannot count (over a run of another span): the earlier and the later run, the fewest and the most minutes between their starts (-1 for no limit), checked after the arrangement
	int loose_from[SCHEDULER_VISIBILITY_MAX_RUNS], loose_to[SCHEDULER_VISIBILITY_MAX_RUNS], loose_low[SCHEDULER_VISIBILITY_MAX_RUNS], loose_high[SCHEDULER_VISIBILITY_MAX_RUNS], loose_count = 0;
	long offset[SCHEDULER_VISIBILITY_MAX_RUNS];
	bool cadences = vc->ctx->cadence;
	for (int k = 0; k < count; k++) {
		length[k] = vc->length[runs[k].task];
		local[k] = lower[k] = units[k] = 0;
		span[k] = -1;
		unit[k] = 1;
	}
	for (int k = 0; k < count && cadences; k++) {
		room_left[k] = 0;
		reach[k] = -1;
		upper[k] = INT_MAX;
		series[k] = room[k] = false;
	}
	// the first run of a task starts after its delay; the next one keeps the repeat spacing after the previous one: as a minimal gap when they are adjacent, otherwise the gaps of the span of runs from the previous one must add up to the part of the spacing the runs between do not fill
	for (int k = 0; k < count; k++) {
		int i = runs[k].task, previous = -1, n = 0;
		bool cadence = cadences && indigo_scheduler_header_cadence(vc->ctx->tasks[i].header);
		for (int j = k - 1; j >= 0 && (previous < 0 || cadence); j--) {
			if (runs[j].task == i) {
				if (previous < 0) {
					previous = j;
				}
				n++;
			}
		}
		int spacing = vc->spacing[i], most = -1;
		if (cadence) {
			vis_cadence_run(vc, i, n, previous >= 0, lower + k, upper + k, series + k, &spacing, &most);
		}
		if (previous < 0) {
			if (!cadence) {
				lower[k] = vc->lower[i];
			}
		} else if (previous == k - 1) {
			local[k] = spacing;
			if (cadence) {
				reach[k] = most;
			}
		} else {
			int need = length[previous] + spacing;
			for (int j = previous; j < k; j++) {
				need -= length[j];
			}
			if (need > grid) {
				return VIS_NONE;
			}
			bool loose = false;
			if (most >= 0) {
				if (!vis_room_span(length, previous, k, most, need, span, units, unit, room, room_left, &loose)) {
					return VIS_NONE;
				}
			} else if (need > 0) {
				// a longer spacing is counted in units of several minutes, the gaps rounded down
				int u = (need + VIS_MAX_UNITS - 1) / VIS_MAX_UNITS;
				for (int j = previous; j < k && cadences && !loose; j++) {
					loose = span[j] >= 0;
				}
				for (int j = previous; j < k && !loose; j++) {
					// two spans over the same run are not arranged
					if (span[j] >= 0) {
						return VIS_NONE;
					}
					span[j] = previous;
					units[j] = (need + u - 1) / u;
					unit[j] = u;
				}
			}
			if (loose) {
				loose_from[loose_count] = previous;
				loose_to[loose_count] = k;
				loose_low[loose_count] = length[previous] + spacing;
				loose_high[loose_count++] = most;
			}
		}
	}
	long states = 0;
	int widest = 1;
	for (int k = 0; k < count; k++) {
		// neither is a minimal gap within a span; with a cadence the pair is checked after the arrangement
		if (cadences && k > 0 && span[k - 1] >= 0 && (local[k] > 0 || reach[k] >= 0)) {
			loose_from[loose_count] = k - 1;
			loose_to[loose_count] = k;
			loose_low[loose_count] = length[k - 1] + local[k];
			loose_high[loose_count++] = reach[k];
			local[k] = 0;
			reach[k] = -1;
		}
		if (k > 0 && span[k - 1] >= 0 && local[k] > 0) {
			return VIS_NONE;
		}
		width[k] = (span[k] >= 0 ? units[k] : 0) + 1;
		widest = max_int(widest, width[k]);
		offset[k] = states;
		states += (long)grid * width[k];
	}
	if (states > VIS_MAX_STATES) {
		return VIS_NONE;
	}
	if (states > (long)vc->back_size) {
		vc->back = indigo_safe_realloc(vc->back, sizeof(int) * states);
		vc->back_size = (size_t)states;
	}
	if ((size_t)grid * widest > vc->layer_size) {
		vc->layer_size = (size_t)grid * widest;
		vc->layers[0] = indigo_safe_realloc(vc->layers[0], sizeof(double) * vc->layer_size);
		vc->layers[1] = indigo_safe_realloc(vc->layers[1], sizeof(double) * vc->layer_size);
	}
	int hook_count = vc->hook_count;
	// a pair the spans do not count that the arrangement breaks gets its earlier run fixed at its start and its later run bounded by it, and the runs are arranged again, up to VIS_LOOSE_PASSES times
	double best = VIS_NONE;
	int fixed = 0, fixed_pair = -1, fixed_lower[2], fixed_upper[2], fixed_at[2];
	for (int pass = 0; ; pass++) {
		double *previous_layer = NULL;
		for (int k = 0; k < count; k++) {
			int w = width[k];
			// the first run of a span starts it with the whole spacing to fill
			int initial = span[k] == k ? w - 1 : 0;
			double *layer = vc->layers[k & 1];
			int *back = vc->back + offset[k];
			for (long x = 0; x < (long)grid * w; x++) {
				layer[x] = VIS_NONE;
				back[x] = -1;
			}
			if (k == 0) {
				// the hooks due up to the first start run before it, after the running task or hook at the minute origin
				int due = 0, top = cadences ? vis_top(vc, runs, upper[0]) : grid - 1;
				const unsigned char *ok = cadences ? vis_ok(vc, runs, series[0]) : vc->ok[runs[0].task];
				for (int g = 0; g <= top; g++) {
					while (due < hook_count && vc->hook_minute[due] <= g) {
						due++;
					}
					double value = vis_value(vc, runs, g, lower[0], ok);
					if (value > VIS_NONE && (due == 0 || max_int(vc->origin + vc->hook_shift[0][due], vc->hook_floor[0][due]) <= g)) {
						layer[g * w + initial] = value;
					}
				}
				vc->work += grid;
			} else if (width[k - 1] == 1) {
				// the hooks due after the start of the previous run and up to this start run between them; the best previous start is taken in each stretch between hook minutes, followed by the hooks after the stretch
				int d = length[k - 1];
				double *prefix = vc->prefix;
				int *prefix_arg = vc->prefix_arg;
				int h = 0;
				for (int g = 0; g < grid; g++) {
					bool restart = g == 0;
					while (h < hook_count && vc->hook_minute[h] <= g) {
						restart = restart || vc->hook_minute[h] == g;
						h++;
					}
					if (restart || previous_layer[g] > prefix[g - 1]) {
						prefix[g] = previous_layer[g];
						prefix_arg[g] = g;
					} else {
						prefix[g] = prefix[g - 1];
						prefix_arg[g] = prefix_arg[g - 1];
					}
				}
				int due = 0, top = cadences ? vis_top(vc, runs + k, upper[k]) : grid - 1;
				const unsigned char *ok = cadences ? vis_ok(vc, runs + k, series[k]) : vc->ok[runs[k].task];
				bool reaching = cadences && reach[k] >= 0;
				if (reaching) {
					vis_reach_layer(vc, runs + k, previous_layer, layer + initial, w, back + initial, lower[k], ok, top, d, local[k], reach[k]);
				}
				for (int g = 0; g <= top && !reaching; g++) {
					while (due < hook_count && vc->hook_minute[due] <= g) {
						due++;
					}
					double value = vis_value(vc, runs + k, g, lower[k], ok);
					if (value <= VIS_NONE) {
						continue;
					}
					double best = VIS_NONE;
					int arg = -1;
					for (int i = 0; i <= due; i++) {
						int from = i == 0 ? 0 : max_int(vc->hook_minute[i - 1], 0);
						int to = i < due ? vc->hook_minute[i] - 1 : grid - 1;
						int shift = i < due ? vc->hook_shift[i][due] : 0;
						if (i < due && vc->hook_floor[i][due] > g) {
							continue;
						}
						to = min_int(to, g - d - max_int(shift, local[k]));
						if (to >= from && prefix[to] > best) {
							best = prefix[to];
							arg = prefix_arg[to];
						}
					}
					if (best > VIS_NONE) {
						layer[g * w + initial] = value + best;
						back[g * w + initial] = arg;
					}
				}
				vc->work += (long)grid * (hook_count + 2);
			} else {
				// within a span the remaining spacing r of the previous run falls by the whole units u in the gap; a hook due within a span is rejected by the check of the result
				int d = length[k - 1], pw = width[k - 1], np = pw - 1, u = unit[k - 1];
				bool continues = span[k] >= 0 && span[k] == span[k - 1];
				bool roomy = cadences && room[k - 1];
				int key_count = grid + np * u;
				// the best previous start over the u minutes up to each minute, for each remaining spacing
				const double *window = previous_layer;
				const int *window_arg = NULL;
				if (u > 1) {
					vis_reserve(&vc->window, &vc->window_arg, &vc->window_size, (size_t)grid * pw);
					for (int e = 0; e < grid; e++) {
						for (int r = 0; r < pw; r++) {
							double best = VIS_NONE;
							int arg = -1;
							for (int g = max_int(e - u + 1, 0); g <= e; g++) {
								if (previous_layer[g * pw + r] > best) {
									best = previous_layer[g * pw + r];
									arg = g * pw + r;
								}
							}
							vc->window[e * pw + r] = best;
							vc->window_arg[e * pw + r] = arg;
						}
					}
					window = vc->window;
					window_arg = vc->window_arg;
					vc->work += (long)grid * pw * u;
				}
				// the spacing is filled when start + r * u of the previous run is at most this start minus the previous run: the best such previous start by that key
				vis_reserve(&vc->keys, &vc->keys_arg, &vc->keys_size, (size_t)key_count);
				if (!roomy) {
					vis_keys(vc, previous_layer, grid, pw, u, key_count);
				}
				// r units remain when the previous start in window e with r' >= r units lies on the diagonal e + r' * u = this start minus the previous run + r * u: the best along each diagonal from r' up
				if (continues || roomy) {
					vis_reserve(&vc->diagonals, &vc->diagonals_arg, &vc->diagonals_size, (size_t)key_count * pw);
					for (int key = 0; key < key_count; key++) {
						double best = VIS_NONE;
						int arg = -1;
						for (int r = np; r >= 0; r--) {
							int e = key - r * u;
							if (e >= 0 && e < grid && window[e * pw + r] > best) {
								best = window[e * pw + r];
								arg = window_arg != NULL ? window_arg[e * pw + r] : e * pw + r;
							}
							vc->diagonals[key * pw + r] = best;
							vc->diagonals_arg[key * pw + r] = arg;
						}
					}
				}
				int top = cadences ? vis_top(vc, runs + k, upper[k]) : grid - 1;
				const unsigned char *ok = cadences ? vis_ok(vc, runs + k, series[k]) : vc->ok[runs[k].task];
				if (roomy) {
					vis_room_layer(vc, runs + k, layer, w, back, lower[k], ok, top, d, u, pw, key_count, continues ? -1 : room_left[k - 1], initial);
				}
				for (int g = 0; g <= top && !roomy; g++) {
					double value = vis_value(vc, runs + k, g, lower[k], ok);
					int c = g - d;
					if (value <= VIS_NONE || c < 0) {
						continue;
					}
					int key = min_int(c, key_count - 1);
					if (vc->keys[key] > VIS_NONE) {
						int r = continues ? 0 : initial;
						layer[g * w + r] = value + vc->keys[key];
						back[g * w + r] = vc->keys_arg[key];
					}
					for (int r = 1; continues && r < w && c + r * u < key_count; r++) {
						int diagonal = (c + r * u) * pw + r;
						if (vc->diagonals[diagonal] > VIS_NONE) {
							layer[g * w + r] = value + vc->diagonals[diagonal];
							back[g * w + r] = vc->diagonals_arg[diagonal];
						}
					}
				}
				vc->work += roomy ? (long)key_count * pw : (long)key_count * pw * (continues ? 2 : 1) + (long)grid * w;
			}
			previous_layer = layer;
		}
		// the earliest best start of the last run, then back to the first one
		int last = count - 1;
		best = VIS_NONE;
		long arg = -1;
		for (int g = 0; g < grid; g++) {
			if (previous_layer[g * width[last]] > best) {
				best = previous_layer[g * width[last]];
				arg = g * width[last];
			}
		}
		if (arg < 0) {
			// the earlier run fixed leaves no arrangement: the later run is fixed instead, the earlier one bounded by it
			if (fixed == 1 && pass <= VIS_LOOSE_PASSES && vc->work < vc->limit) {
				int earlier = loose_from[fixed_pair], later = loose_to[fixed_pair];
				lower[earlier] = max_int(fixed_lower[0], fixed_at[1] - (loose_high[fixed_pair] >= 0 ? loose_high[fixed_pair] : fixed_at[1]));
				upper[earlier] = min_int(fixed_upper[0], fixed_at[1] - loose_low[fixed_pair]);
				lower[later] = max_int(fixed_lower[1], fixed_at[1]);
				upper[later] = min_int(fixed_upper[1], fixed_at[1]);
				fixed = 2;
				continue;
			}
			return VIS_NONE;
		}
		for (int k = last; k >= 0; k--) {
			minutes[k] = (int)(arg / width[k]);
			arg = vc->back[offset[k] + arg];
		}
		int broken = -1;
		for (int p = 0; p < loose_count && broken < 0; p++) {
			int gap = minutes[loose_to[p]] - minutes[loose_from[p]];
			if (gap < loose_low[p] || (loose_high[p] >= 0 && gap > loose_high[p])) {
				broken = p;
			}
		}
		if (broken < 0) {
			break;
		}
		if (pass >= VIS_LOOSE_PASSES || vc->work >= vc->limit) {
			return VIS_NONE;
		}
		// the earlier run is fixed at its start, the later one bounded by it; the bounds before are kept for the other way round
		int earlier = loose_from[broken], later = loose_to[broken];
		fixed = 1;
		fixed_pair = broken;
		fixed_lower[0] = lower[earlier];
		fixed_upper[0] = upper[earlier];
		fixed_lower[1] = lower[later];
		fixed_upper[1] = upper[later];
		fixed_at[0] = minutes[earlier];
		fixed_at[1] = minutes[later];
		lower[earlier] = max_int(lower[earlier], fixed_at[0]);
		upper[earlier] = min_int(upper[earlier], fixed_at[0]);
		lower[later] = max_int(lower[later], fixed_at[0] + loose_low[broken]);
		if (loose_high[broken] >= 0) {
			upper[later] = min_int(upper[later], fixed_at[0] + loose_high[broken]);
		}
	}
	if (!vis_valid(vc, runs, minutes, count)) {
		return VIS_NONE;
	}
	return best;
}

// the budgets of the accounts allow the runs in every order: per account, the planned runs less the shortest of them stay below the balance after the running run, so the last run always starts while the balance is above 0
static bool vis_budget_ok(const vis_context *vc, const vis_run *runs, int count) {
	const plan_context *ctx = vc->ctx;
	bool accounted = false;
	for (int k = 0; k < count && !accounted; k++) {
		accounted = ctx->tasks[runs[k].task].account > 0;
	}
	if (!accounted) {
		return true;
	}
	long long total[SCHEDULER_PLAN_MAX_ACCOUNTS + 1], shortest[SCHEDULER_PLAN_MAX_ACCOUNTS + 1];
	for (int k = 0; k < count; k++) {
		int account = ctx->tasks[runs[k].task].account;
		total[account] = 0;
		shortest[account] = LLONG_MAX;
	}
	for (int k = 0; k < count; k++) {
		const scheduler_plan_task *task = ctx->tasks + runs[k].task;
		total[task->account] += task->duration;
		if (task->duration < shortest[task->account]) {
			shortest[task->account] = task->duration;
		}
	}
	for (int k = 0; k < count; k++) {
		int account = ctx->tasks[runs[k].task].account;
		if (account > 0 && total[account] - shortest[account] >= vc->state->balance[account]) {
			return false;
		}
	}
	return true;
}

static void vis_evaluate(vis_context *vc, vis_order *order) {
	if (!vis_budget_ok(vc, order->runs, order->count)) {
		order->value = VIS_NONE;
		return;
	}
	order->value = vis_arrange(vc, order->runs, order->count, order->minutes);
}

// order with the run at position from moved to position to
static void vis_move(const vis_order *order, int from, int to, vis_order *result) {
	vis_run run = order->runs[from];
	int n = 0;
	for (int k = 0; k < order->count; k++) {
		if (k != from) {
			result->runs[n++] = order->runs[k];
		}
	}
	for (int k = n; k > to; k--) {
		result->runs[k] = result->runs[k - 1];
	}
	result->runs[to] = run;
	result->count = order->count;
}

// order with run inserted at position
static void vis_insert(const vis_order *order, int position, vis_run run, vis_order *result) {
	for (int k = 0; k < position; k++) {
		result->runs[k] = order->runs[k];
	}
	result->runs[position] = run;
	for (int k = position; k < order->count; k++) {
		result->runs[k + 1] = order->runs[k];
	}
	result->count = order->count + 1;
}

// inserts a run at the position with the highest value; false when it fits nowhere
static bool vis_insert_best(vis_context *vc, vis_order *order, vis_run run) {
	if (order->count >= SCHEDULER_VISIBILITY_MAX_RUNS) {
		return false;
	}
	vis_order *best = indigo_safe_malloc(sizeof(vis_order)), *trial = indigo_safe_malloc(sizeof(vis_order));
	best->value = VIS_NONE;
	for (int position = 0; position <= order->count; position++) {
		vis_insert(order, position, run, trial);
		vis_evaluate(vc, trial);
		if (trial->value > VIS_NONE && (best->value <= VIS_NONE || trial->value > best->value + QUALITY_EPSILON)) {
			*best = *trial;
		}
	}
	bool found = best->value > VIS_NONE;
	if (found) {
		*order = *best;
	}
	free(best);
	free(trial);
	return found;
}

static int vis_runs_of(const vis_order *order, int i) {
	int result = 0;
	for (int k = 0; k < order->count; k++) {
		if (order->runs[k].task == i) {
			result++;
		}
	}
	return result;
}

// adds the runs COMPACT left out, each where the value is highest, as long as one fits
static void vis_add_left_out(vis_context *vc, vis_order *order) {
	const plan_context *ctx = vc->ctx;
	vis_order *best = indigo_safe_malloc(sizeof(vis_order)), *trial = indigo_safe_malloc(sizeof(vis_order));
	while (order->count < SCHEDULER_VISIBILITY_MAX_RUNS && !vc->exhausted) {
		best->value = VIS_NONE;
		for (int i = 0; i < ctx->count; i++) {
			if (vc->ok[i] == NULL || !vc->startable[i] || is_urgent_task(ctx, i) || vis_runs_of(order, i) >= (vc->use_forecast ? vc->cap[i] : vc->state->runs_left[i])) {
				continue;
			}
			vis_run run = { i, -1 };
			for (int position = 0; position <= order->count; position++) {
				vis_insert(order, position, run, trial);
				vis_evaluate(vc, trial);
				if (trial->value > VIS_NONE && (best->value <= VIS_NONE || trial->value > best->value + QUALITY_EPSILON)) {
					*best = *trial;
				}
			}
		}
		if (best->value <= VIS_NONE) {
			break;
		}
		*order = *best;
	}
	free(best);
	free(trial);
}

// local search: moves one run to another position while that raises the value, the first improvement found in a fixed scan order
static void vis_improve(vis_context *vc, vis_order *order) {
	vis_order *trial = indigo_safe_malloc(sizeof(vis_order));
	bool improved = true;
	while (improved && !vc->exhausted) {
		improved = false;
		for (int from = 0; from < order->count && !improved && !vc->exhausted; from++) {
			if (order->runs[from].pin >= 0) {
				continue;
			}
			for (int to = 0; to < order->count && !improved && !vc->exhausted; to++) {
				if (to == from || order->runs[to].task == order->runs[from].task) {
					continue;
				}
				vis_move(order, from, to, trial);
				vis_evaluate(vc, trial);
				if (trial->value > VIS_NONE && trial->value > order->value + QUALITY_EPSILON) {
					*order = *trial;
					improved = true;
				}
			}
		}
	}
	free(trial);
}

// the search from one seed within the work allowed up to limit
static void vis_search(vis_context *vc, vis_order *order, long limit) {
	vc->limit = limit;
	vc->exhausted = false;
	vis_evaluate(vc, order);
	bool feasible = order->value > VIS_NONE;
	vis_add_left_out(vc, order);
	vis_improve(vc, order);
	// with a cadence a seed that only a move makes feasible, such as a COMPACT order with a missed window, takes the runs left out then
	if (vc->ctx->cadence && !feasible && order->value > VIS_NONE && !vc->exhausted) {
		vis_add_left_out(vc, order);
		vis_improve(vc, order);
	}
}

// a better candidate: feasible, then more task runs, then a higher value; on a tie the earlier candidate stays
static bool vis_better(const vis_order *order, const vis_order *other) {
	if (order->value <= VIS_NONE) {
		return false;
	}
	if (other->value <= VIS_NONE) {
		return true;
	}
	return order->count > other->count || (order->count == other->count && order->value > other->value + QUALITY_EPSILON);
}

// what the rest of the previous plan means for the new plan
typedef enum {
	// no previous plan, or one that cannot take a COMPACT run of a higher class or an urgent run it lacks
	VIS_PREVIOUS_NONE,
	// an order alone, passed after an input changed: the first seed of the search
	VIS_PREVIOUS_SEED,
	// with its starts, passed while no input changed, but with runs inserted or starts no longer valid: kept with the runs it lacks inserted and the runs COMPACT leaves out added, not searched
	VIS_PREVIOUS_REPAIRED,
	// with its starts, the same runs in the same order and its starts still valid: kept at those starts
	VIS_PREVIOUS_EXACT
} vis_previous;

// the seed from the previous plan: its runs that can still run, also returned as their tasks and previous starts, and the COMPACT runs it lacks inserted where they fit best; a lacking run that fits nowhere is left out when its priority class is not above the class of a run of the previous plan, so the plan keeps the runs it promised; false when such a run of a higher class or an urgent run fits nowhere
static bool vis_previous_seed(vis_context *vc, const vis_order *compact, const scheduler_plan_run *previous, int previous_count, vis_order *seed, int *tasks, time_t *starts, int *kept_count) {
	const plan_context *ctx = vc->ctx;
	int extra[MAX_PLAN_TASKS] = { 0 };
	seed->count = 0;
	for (int k = 0; k < previous_count; k++) {
		int i = previous[k].task;
		if (i >= 0 && i < ctx->count && !previous[k].running && !is_urgent_task(ctx, i)) {
			extra[i]++;
		}
	}
	// the runs made since the previous plan came first in it
	for (int i = 0; i < ctx->count; i++) {
		extra[i] = max_int(extra[i] - vc->state->runs_left[i], 0);
	}
	for (int k = 0; k < previous_count && seed->count < SCHEDULER_VISIBILITY_MAX_RUNS; k++) {
		int i = previous[k].task;
		if (i < 0 || i >= ctx->count || previous[k].running || is_urgent_task(ctx, i) || vc->state->runs_left[i] <= 0) {
			continue;
		}
		if (extra[i] > 0) {
			extra[i]--;
			continue;
		}
		seed->runs[seed->count].task = i;
		seed->runs[seed->count].pin = -1;
		tasks[seed->count] = i;
		starts[seed->count] = previous[k].start;
		seed->count++;
	}
	*kept_count = seed->count;
	vis_evaluate(vc, seed);
	int lowest = SCHEDULER_PRIORITY_HOOK;
	for (int k = 0; k < seed->count; k++) {
		lowest = min_int(lowest, ctx->tasks[seed->runs[k].task].header->priority_class);
	}
	int missing[MAX_PLAN_TASKS];
	for (int i = 0; i < ctx->count; i++) {
		missing[i] = vis_runs_of(compact, i) - vis_runs_of(seed, i);
	}
	for (int k = 0; k < compact->count; k++) {
		const vis_run *run = compact->runs + k;
		if (run->pin >= 0 || missing[run->task] > 0) {
			missing[run->task]--;
			if (!vis_insert_best(vc, seed, *run) && (run->pin >= 0 || (int)ctx->tasks[run->task].header->priority_class > lowest)) {
				return false;
			}
		}
	}
	return true;
}

// the run k of an order, the run n of its task, may start earlier at start than at its grid minute: it starts in its window, as the first run of a series where the whole series fits, and the next run of the task at its grid minute stays within the latest start after it; a later run of the task only starts earlier still
static bool vis_cadence_earlier_ok(const vis_context *vc, const vis_order *order, int k, int n, bool seen, time_t last_end, time_t start) {
	int i = order->runs[k].task;
	if (!indigo_scheduler_header_cadence(vc->ctx->tasks[i].header) || !vis_cadence_start_ok(vc, i, n, seen, last_end, start, -1)) {
		return !indigo_scheduler_header_cadence(vc->ctx->tasks[i].header);
	}
	for (int next = k + 1; next < order->count; next++) {
		if (order->runs[next].task == i) {
			time_t from, until;
			bool series;
			vis_cadence_window(vc, i, n + 1, true, start + vc->ctx->tasks[i].duration, &from, &until, &series);
			return until == 0 || vc->base + (time_t)order->minutes[next] * VIS_STEP <= until;
		}
	}
	return true;
}

// the exact starts of an arranged order: a run that follows t0 or the previous run or hook on the grid within a minute starts at the end of that run or hook instead of the later whole minute when all its constraints still hold there and its flip cost does not rise; a pinned urgent run starts at its exact COMPACT start, or at that end when it is later
static void vis_starts(const vis_context *vc, const vis_order *order, time_t *starts) {
	const plan_context *ctx = vc->ctx;
	const scheduler_plan_hook *hooks = ctx->hooks;
	time_t grid_x = vc->state->t, x = vc->state->t;
	int grid_hook = vc->state->next_hook, next_hook = vc->state->next_hook;
	time_t last_end[MAX_PLAN_TASKS];
	bool seen[MAX_PLAN_TASKS] = { false };
	unsigned char nth[MAX_PLAN_TASKS];
	if (ctx->cadence) {
		memset(nth, 0, sizeof(unsigned char) * ctx->count);
	}
	for (int k = 0; k < order->count; k++) {
		const vis_run *run = order->runs + k;
		int i = run->task;
		const scheduler_plan_task *task = ctx->tasks + i;
		time_t grid = vc->base + (time_t)order->minutes[k] * VIS_STEP;
		while (grid_hook < ctx->hook_count && hooks[grid_hook].time <= grid) {
			grid_x = (hooks[grid_hook].time > grid_x ? hooks[grid_hook].time : grid_x) + hooks[grid_hook].duration;
			grid_hook++;
		}
		while (next_hook < ctx->hook_count && hooks[next_hook].time <= grid) {
			x = (hooks[next_hook].time > x ? hooks[next_hook].time : x) + hooks[next_hook].duration;
			next_hook++;
		}
		time_t start = grid;
		time_t target = x;
		if (run->pin >= 0 && run->at > target) {
			target = run->at;
		}
		if (target < grid && (run->pin >= 0 || grid - grid_x < VIS_STEP)) {
			time_t from = seen[i] ? last_end[i] + task->header->repeat_every * 60 : vc->state->available_from[i];
			// an urgent run keeps its COMPACT start whatever the constraints say; another run does not start earlier into a meridian flip its whole minute avoids
			if (target >= from && target < ctx->end && (run->pin >= 0 || (start_ok(ctx, i, target) && indigo_scheduler_flip_loss(ctx->sky, task->target, task->header, target, task->duration, ctx->flip) <= indigo_scheduler_flip_loss(ctx->sky, task->target, task->header, grid, task->duration, ctx->flip))) && (!ctx->cadence || run->pin >= 0 || vis_cadence_earlier_ok(vc, order, k, nth[i], seen[i], last_end[i], target))) {
				start = target;
			}
		}
		if (ctx->cadence) {
			nth[i]++;
		}
		starts[k] = start;
		seen[i] = true;
		last_end[i] = x = start + task->duration;
		grid_x = grid + task->duration;
	}
}

// whether the runs of an order can keep their previous starts: in seconds against the hooks, the night end, the delays, the repeat spacing and the constraints; a run less than a minute late, after now, the end of the run or hook before it, its delay or its repeat spacing, starts at that time instead
static bool vis_exact_starts(const vis_context *vc, const vis_order *order, time_t *starts) {
	const plan_context *ctx = vc->ctx;
	const scheduler_plan_hook *hooks = ctx->hooks;
	time_t x = vc->state->t;
	int next_hook = vc->state->next_hook;
	time_t last_end[MAX_PLAN_TASKS];
	bool seen[MAX_PLAN_TASKS] = { false };
	unsigned char nth[MAX_PLAN_TASKS];
	if (ctx->cadence) {
		memset(nth, 0, sizeof(unsigned char) * ctx->count);
	}
	for (int k = 0; k < order->count; k++) {
		int i = order->runs[k].task;
		const scheduler_plan_task *task = ctx->tasks + i;
		time_t start = starts[k];
		while (next_hook < ctx->hook_count && hooks[next_hook].time <= start) {
			x = (hooks[next_hook].time > x ? hooks[next_hook].time : x) + hooks[next_hook].duration;
			next_hook++;
		}
		time_t from = seen[i] ? last_end[i] + task->header->repeat_every * 60 : vc->state->available_from[i];
		// a cadence starts its run in its window, a run less than a minute before the window opens starts when it opens
		bool cadence = ctx->cadence && indigo_scheduler_header_cadence(task->header);
		if (cadence) {
			time_t opens, until;
			bool series;
			vis_cadence_window(vc, i, nth[i], seen[i], last_end[i], &opens, &until, &series);
			if (opens > from) {
				from = opens;
			}
		}
		if (from < x) {
			from = x;
		}
		if (start < from && from - start < VIS_STEP) {
			starts[k] = start = from;
			// a hook due up to the later start would run before the run and move it again
			if (next_hook < ctx->hook_count && hooks[next_hook].time <= start) {
				return false;
			}
		}
		if (start < from || start >= ctx->end || !start_ok(ctx, i, start)) {
			return false;
		}
		if (cadence && !vis_cadence_start_ok(vc, i, nth[i], seen[i], last_end[i], start, -1)) {
			return false;
		}
		if (ctx->cadence) {
			nth[i]++;
		}
		seen[i] = true;
		last_end[i] = x = start + task->duration;
	}
	return true;
}

// the summed value of an order at given starts, as vis_table values a run
static double vis_exact_value(const vis_context *vc, const vis_order *order, const time_t *starts) {
	const plan_context *ctx = vc->ctx;
	double value = 0;
	for (int k = 0; k < order->count; k++) {
		int i = order->runs[k].task;
		value += vis_run_gain(ctx, i, starts[k]);
		if (!is_urgent_task(ctx, i)) {
			value -= vis_run_cost(ctx, i, starts[k]);
		}
	}
	return value;
}

// the previous plan as a candidate, see vis_previous; the exact starts of VIS_PREVIOUS_EXACT are stored in starts
static vis_previous vis_previous_plan(vis_context *vc, const vis_order *compact, const scheduler_plan_run *previous, int previous_count, long limit, vis_order *order, time_t *starts) {
	int tasks[SCHEDULER_VISIBILITY_MAX_RUNS], kept_count = 0;
	if (previous == NULL || previous_count <= 0 || !vis_previous_seed(vc, compact, previous, previous_count, order, tasks, starts, &kept_count)) {
		return VIS_PREVIOUS_NONE;
	}
	// previous starts mean that no input changed: the plan is kept, an order alone only seeds the search
	bool committed = false;
	for (int k = 0; k < kept_count && !committed; k++) {
		committed = starts[k] > 0;
	}
	if (!committed) {
		vis_search(vc, order, limit);
		return VIS_PREVIOUS_SEED;
	}
	// with no run to insert and its starts still valid it is kept exactly, also where the grid of the dynamic programme cannot place it
	bool same = order->count == kept_count;
	for (int k = 0; same && k < kept_count; k++) {
		same = order->runs[k].task == tasks[k] && starts[k] > 0;
	}
	if (same && vis_budget_ok(vc, order->runs, order->count) && vis_exact_starts(vc, order, starts)) {
		order->value = vis_exact_value(vc, order, starts);
		return VIS_PREVIOUS_EXACT;
	}
	// the runs COMPACT leaves out are added where they fit, its order is not searched again
	vc->limit = limit;
	vc->exhausted = false;
	vis_evaluate(vc, order);
	vis_add_left_out(vc, order);
	return VIS_PREVIOUS_REPAIRED;
}

// stores the runs of an order with the hooks between them and after them, at the given starts or, without them, at the starts of its arrangement
static int vis_store(const vis_context *vc, const vis_order *order, const time_t *exact, scheduler_plan_run *runs, int stored, int max_runs) {
	const plan_context *ctx = vc->ctx;
	const scheduler_plan_hook *hooks = ctx->hooks;
	plan_state *state = indigo_safe_malloc(sizeof(plan_state));
	*state = *vc->state;
	time_t starts[SCHEDULER_VISIBILITY_MAX_RUNS];
	if (exact != NULL) {
		memcpy(starts, exact, sizeof(time_t) * order->count);
	} else {
		vis_starts(vc, order, starts);
	}
	int nth[MAX_PLAN_TASKS] = { 0 };
	for (int k = 0; k < order->count && stored < max_runs; k++) {
		int i = order->runs[k].task;
		time_t start = starts[k];
		// following the forecast, the windows missed before the run count as cadence_missed() counts them: continue takes a run each, restart starts the series again
		if (vc->use_forecast && vc->missed != NULL && nth[i] < SCHEDULER_VISIBILITY_MAX_RUNS) {
			int missed = vc->missed[i][nth[i]];
			if (missed < 0) {
				state->runs_left[i] = ctx->tasks[i].header->repeat;
				state->missed[i] = 0;
			} else {
				state->runs_left[i] -= missed;
				state->missed[i] += missed;
			}
		}
		nth[i]++;
		while (state->next_hook < ctx->hook_count && hooks[state->next_hook].time <= start && stored < max_runs) {
			time_t from = hooks[state->next_hook].time > state->t ? hooks[state->next_hook].time : state->t;
			runs[stored].task = -1;
			runs[stored].hook = state->next_hook;
			runs[stored].run = 1;
			runs[stored].start = from;
			runs[stored].end = from + hooks[state->next_hook].duration;
			runs[stored].running = false;
			stored++;
			state->t = from + hooks[state->next_hook].duration;
			state->next_hook++;
		}
		if (stored >= max_runs) {
			break;
		}
		runs[stored].task = i;
		runs[stored].hook = -1;
		runs[stored].run = run_number(ctx, state, i);
		runs[stored].start = start;
		runs[stored].end = start + ctx->tasks[i].duration;
		runs[stored].running = false;
		stored++;
		state->runs_left[i]--;
		state->t = start + ctx->tasks[i].duration;
	}
	stored = store_final_hooks(ctx, state, runs, stored, max_runs);
	free(state);
	return stored;
}

// the urgent starts no other run may straddle: the starts of the urgent runs of the COMPACT plan, which they keep, and the first one after the plan
static void vis_reserve_urgent(plan_context *ctx, const plan_state *state, const scheduler_plan_run *runs, int stored) {
	plan_state *after = indigo_safe_malloc(sizeof(plan_state));
	*after = *state;
	for (int k = 0; k < stored; k++) {
		int i = runs[k].task;
		if (i >= 0 && !runs[k].running && is_urgent_task(ctx, i) && ctx->reserved_count < SCHEDULER_VISIBILITY_MAX_RUNS) {
			ctx->reserved[ctx->reserved_count++] = runs[k].start;
			after->runs_left[i]--;
			charge_run(ctx, after, i);
			after->available_from[i] = runs[k].end + ctx->tasks[i].header->repeat_every * 60;
			// the next urgent run of a cadence starts in the window after its run
			if (ctx->cadence) {
				cadence_next(ctx, after, i, runs[k].end);
			}
		}
	}
	ctx->reserved[ctx->reserved_count++] = next_urgent(ctx, after, ctx->end);
	free(after);
}

int indigo_scheduler_plan_visibility(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, const scheduler_plan_hook *hooks, int hook_count, time_t now, time_t end, double setting_weight, double altitude_weight, const scheduler_flip *flip, const scheduler_plan_run *previous, int previous_count, scheduler_plan_run *runs, int max_runs, scheduler_plan_info *info) {
	double started = indigo_monotonic_time();
	scheduler_plan_info local_info;
	if (info == NULL) {
		info = &local_info;
	}
	memset(info, 0, sizeof(scheduler_plan_info));
	// the COMPACT plan decides which runs are planned at least, with the cadence windows it forecasts as missed
	signed char *forecast = indigo_safe_malloc(max_runs > 0 ? max_runs : 1);
	memset(forecast, 0, max_runs > 0 ? max_runs : 1);
	int stored = plan_compact(sky, tasks, count, hooks, hook_count, now, end, setting_weight, altitude_weight, runs, max_runs, forecast);
	plan_context ctx;
	time_t ineligible_from[MAX_PLAN_TASKS], ineligible_until[MAX_PLAN_TASKS];
	ctx.ineligible_from = ineligible_from;
	ctx.ineligible_until = ineligible_until;
	init_context(&ctx, sky, tasks, count, hooks, hook_count, now, end, setting_weight, altitude_weight);
	ctx.flip = flip;
	plan_state *state = indigo_safe_malloc(sizeof(plan_state));
	init_state(&ctx, state, NULL, 0);
	int fixed = 0;
	while (fixed < stored && runs[fixed].running) {
		fixed++;
	}
	vis_order *compact = indigo_safe_malloc(sizeof(vis_order));
	time_t compact_start[SCHEDULER_VISIBILITY_MAX_RUNS];
	compact->count = 0;
	compact->value = 0;
	bool too_large = stored >= max_runs;
	for (int k = fixed; k < stored; k++) {
		int i = runs[k].task;
		if (i < 0) {
			continue;
		}
		info->compact_runs++;
		// COMPACT is compared by the same value, with the same flip costs
		info->compact_value += vis_run_gain(&ctx, i, runs[k].start);
		if (!is_urgent_task(&ctx, i)) {
			info->compact_value -= vis_run_cost(&ctx, i, runs[k].start);
		}
		if (compact->count < SCHEDULER_VISIBILITY_MAX_RUNS) {
			compact->runs[compact->count].task = i;
			compact->runs[compact->count].pin = -1;
			compact_start[compact->count] = runs[k].start;
			compact->count++;
		} else {
			too_large = true;
		}
	}
	info->runs = info->compact_runs;
	info->value = info->compact_value;
	vis_reserve_urgent(&ctx, state, runs, stored);
	// the earliest start of an urgent run, which keeps its COMPACT start
	time_t pinned = 0;
	for (int k = 0; k < compact->count; k++) {
		if (is_urgent_task(&ctx, compact->runs[k].task) && (pinned == 0 || compact_start[k] < pinned)) {
			pinned = compact_start[k];
		}
	}
	vis_context *vc = too_large ? NULL : vis_prepare(&ctx, state, pinned);
	if (vc != NULL) {
		vis_cadence_prepare(vc, runs, fixed, stored, forecast);
	}
	free(forecast);
	if (vc == NULL) {
		// without task runs to arrange the empty COMPACT plan is not worse, however long the night
		info->result = compact->count == 0 && !too_large ? SCHEDULER_VISIBILITY_NOT_BETTER : SCHEDULER_VISIBILITY_TOO_LARGE;
	} else {
		// an urgent run keeps its COMPACT start, the others are free
		bool pins_ok = true;
		for (int k = 0; k < compact->count; k++) {
			vis_run *run = compact->runs + k;
			if (is_urgent_task(&ctx, run->task)) {
				run->pin = vis_minute(vc, compact_start[k]);
				run->at = compact_start[k];
				pins_ok = pins_ok && run->pin >= 0 && run->pin < vc->minutes;
			}
		}
		compact->value = info->compact_value;
		// the candidates, best of them by vis_better: the previous plan, then the searches from the COMPACT order and from the COMPACT runs by the minute of their best quality
		vis_order *best = indigo_safe_malloc(sizeof(vis_order)), *seed = indigo_safe_malloc(sizeof(vis_order)), *previous_plan = indigo_safe_malloc(sizeof(vis_order));
		best->count = 0;
		best->value = VIS_NONE;
		vis_previous kind = VIS_PREVIOUS_NONE;
		time_t exact_starts[SCHEDULER_VISIBILITY_MAX_RUNS];
		// with a window COMPACT forecasts as missed, a plan that keeps every window is looked for first, with half the budget; the forecast is followed only when none has as many task runs as COMPACT
		int models = vc->forecast ? 2 : 1;
		for (int model = 0; model < models && pins_ok && vc->minutes > 0; model++) {
			vc->use_forecast = model == 1;
			best->count = 0;
			best->value = VIS_NONE;
			kind = VIS_PREVIOUS_NONE;
			// the previous plan gets a third of the budget, the COMPACT order half of what remains, the last seed the rest
			long budget = vc->work + (SCHEDULER_VISIBILITY_BUDGET - vc->work) / (models - model);
			long limit = vc->work + (budget - vc->work) / 3;
			vc->limit = limit;
			kind = vis_previous_plan(vc, compact, previous, previous_count, limit, previous_plan, exact_starts);
			if (kind != VIS_PREVIOUS_NONE) {
				*best = *previous_plan;
			}
			*seed = *compact;
			vis_search(vc, seed, vc->work + (budget - vc->work) / 2);
			if (vis_better(seed, best)) {
				*best = *seed;
			}
			*seed = *compact;
			for (int a = 1; a < seed->count; a++) {
				for (int b = a; b > 0; b--) {
					const vis_run *x = seed->runs + b - 1, *y = seed->runs + b;
					int key_x = x->pin >= 0 ? x->pin : vc->best_minute[x->task], key_y = y->pin >= 0 ? y->pin : vc->best_minute[y->task];
					if (key_y >= key_x) {
						break;
					}
					vis_run swap = *x;
					seed->runs[b - 1] = *y;
					seed->runs[b] = swap;
				}
			}
			vis_search(vc, seed, budget);
			if (vis_better(seed, best)) {
				*best = *seed;
			}
			if (best->value > VIS_NONE && best->count >= compact->count) {
				break;
			}
		}
		// the decision, see "Algorithm" in doc/SCHEDULER.md: a feasible EXACT or REPAIRED previous plan stays unless a candidate has more task runs, so a plan computed again while nothing changes does not move its runs for a value found from a COMPACT plan that differs only by the time
		bool kept = (kind == VIS_PREVIOUS_EXACT || kind == VIS_PREVIOUS_REPAIRED) && previous_plan->value > VIS_NONE && best->count == previous_plan->count;
		if (kept) {
			*best = *previous_plan;
		}
		// the COMPACT plan is the plan when the winner is infeasible, has fewer task runs than COMPACT or, unless kept, is not better than COMPACT
		if (compact->count == 0 && best->count == 0) {
			info->result = SCHEDULER_VISIBILITY_NOT_BETTER;
		} else if (best->value <= VIS_NONE || best->count < compact->count) {
			info->result = SCHEDULER_VISIBILITY_NO_ARRANGEMENT;
		} else if (!kept && !vis_better(best, compact)) {
			info->result = SCHEDULER_VISIBILITY_NOT_BETTER;
		} else {
			// a cadence is checked at the starts the plan gets, in seconds: an arrangement that leaves a window is not taken, the COMPACT plan keeps it
			time_t starts[SCHEDULER_VISIBILITY_MAX_RUNS];
			const time_t *exact = kept && kind == VIS_PREVIOUS_EXACT ? exact_starts : NULL;
			if (ctx.cadence) {
				if (exact != NULL) {
					memcpy(starts, exact, sizeof(time_t) * best->count);
				} else {
					vis_starts(vc, best, starts);
				}
			}
			if (ctx.cadence && !vis_cadence_ok(vc, best, starts)) {
				info->result = SCHEDULER_VISIBILITY_NO_ARRANGEMENT;
			} else {
				info->result = SCHEDULER_VISIBILITY_PLANNED;
				info->runs = best->count;
				info->value = best->value;
				stored = vis_store(vc, best, exact, runs, fixed, max_runs);
			}
		}
		info->work = vc->work;
		free(best);
		free(seed);
		free(previous_plan);
		vis_release(vc);
	}
	free(compact);
	free(state);
	info->seconds = indigo_monotonic_time() - started;
	return stored;
}

double indigo_scheduler_plan_order(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, const scheduler_plan_hook *hooks, int hook_count, time_t now, time_t end, const int *order, int order_count, time_t *starts) {
	if (order_count > SCHEDULER_VISIBILITY_MAX_RUNS) {
		return -1;
	}
	plan_context ctx;
	time_t ineligible_from[MAX_PLAN_TASKS], ineligible_until[MAX_PLAN_TASKS];
	ctx.ineligible_from = ineligible_from;
	ctx.ineligible_until = ineligible_until;
	init_context(&ctx, sky, tasks, count, hooks, hook_count, now, end, 0, 0);
	plan_state *state = indigo_safe_malloc(sizeof(plan_state));
	init_state(&ctx, state, NULL, 0);
	vis_context *vc = vis_prepare(&ctx, state, 0);
	double result = -1;
	if (vc != NULL) {
		vis_cadence_prepare(vc, NULL, 0, 0, NULL);
		vis_order *arranged = indigo_safe_malloc(sizeof(vis_order));
		arranged->count = 0;
		for (int k = 0; k < order_count; k++) {
			int i = order[k];
			if (i < 0 || i >= ctx.count || vc->ok[i] == NULL) {
				arranged->count = -1;
				break;
			}
			arranged->runs[k].task = i;
			arranged->runs[k].pin = -1;
			arranged->count++;
		}
		if (arranged->count == order_count && vis_budget_ok(vc, arranged->runs, arranged->count)) {
			vc->limit = SCHEDULER_VISIBILITY_BUDGET * 1000;
			vis_evaluate(vc, arranged);
			if (arranged->value > VIS_NONE) {
				result = arranged->value;
				vis_starts(vc, arranged, starts);
			}
		}
		free(arranged);
		vis_release(vc);
	}
	free(state);
	return result;
}

bool indigo_scheduler_plan_account_full(const scheduler_plan_task *tasks, int count, const scheduler_plan_run *runs, int stored, int i, bool visibility) {
	int account = tasks[i].account;
	if (account <= 0) {
		return false;
	}
	long long balance = tasks[i].account_left, planned = 0, shortest = tasks[i].duration;
	for (int k = 0; k < stored; k++) {
		int task = runs[k].task;
		if (task < 0 || task >= count || tasks[task].account != account) {
			continue;
		}
		if (runs[k].running) {
			// an interrupted running run is a preemption, which is free; a run of an earlier semester is charged to that one
			if (runs[k].end >= tasks[task].running_end && !tasks[task].running_uncharged) {
				balance -= tasks[task].duration;
			}
		} else {
			planned += tasks[task].duration;
			if (tasks[task].duration < shortest) {
				shortest = tasks[task].duration;
			}
		}
	}
	if (visibility) {
		return planned + tasks[i].duration - shortest >= balance;
	}
	return balance - planned <= 0;
}
