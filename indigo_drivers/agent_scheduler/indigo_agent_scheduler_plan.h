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
 \file indigo_agent_scheduler_plan.h
 */

#ifndef agent_scheduler_plan_h
#define agent_scheduler_plan_h

#include <stdbool.h>
#include <time.h>

#include "indigo_agent_scheduler_header.h"
#include "indigo_agent_scheduler_sky.h"
#include "indigo_agent_scheduler_conditions.h"

#ifdef __cplusplus
extern "C" {
#endif

/** The most tasks a plan takes, the task limit of the agent. A call with more plans only the first SCHEDULER_PLAN_MAX_TASKS tasks; the agent never passes more, its task table has exactly this size.
 */
#define SCHEDULER_PLAN_MAX_TASKS	1024

/** The most task runs the VISIBILITY plan arranges; a night with more is planned as COMPACT.
 */
#define SCHEDULER_VISIBILITY_MAX_RUNS	64

/** The work budget of one VISIBILITY plan, counted in cell updates of its dynamic programme, not timed, so the plan is the same on every machine.
 */
#define SCHEDULER_VISIBILITY_BUDGET	20000000L

/** The most accounts of a plan, the projects of the accounting.
 */
#define SCHEDULER_PLAN_MAX_ACCOUNTS	256

/** A task as the plan sees it.
 */
typedef struct {
	const scheduler_header *header;
	const scheduler_target_grid *target;
	const scheduler_task_points *points;
	bool selectable;
	bool running;
	int duration;
	int runs_left;
	time_t available_from;
	unsigned long urgent_order;
	time_t running_start, running_end;
	// no urgent task interrupts the running run, for example during a graceful stop: it goes on to its end
	bool running_to_end;
	// the lookahead bonus of indigo_scheduler_lookahead_bonus(), in score points; 0 leaves the plans as without the lookahead
	double lookahead;
	// the measured sky conditions as they are now, assumed to persist: the task is blocked by them for the whole plan, or its seeing allows a start only up to this airmass of its target (0 for no limit, see scheduler_conditions_seeing_airmass())
	bool conditions_blocked;
	double seeing_airmass;
	// the project time accounting, all 0 for a task that is not accounted, which leaves the plans as without the accounting: the account (project slot + 1, at most SCHEDULER_PLAN_MAX_ACCOUNTS), the REMAINING of its project in seconds, the same in every task of the account, and the time before which a run starts, the first second after the END of the current semester (0 for an open semester); the run may end after it. A run starts only while the balance of its account is above 0, see indigo_scheduler_plan_with_hooks() and indigo_scheduler_plan_visibility()
	int account;
	long long account_left;
	time_t start_until;
	// the running run started in an earlier semester and is charged to it, not to the account
	bool running_uncharged;
	// the cadence of @repeat ... tolerance, see indigo_scheduler_header_cadence(): the window of the next run, its earliest and its latest start (0 and 0 while none is pending; for the running task the window its run started in), and the windows missed before, which runs_left already leaves out; the next run is the first of the series when the task has a cadence, no runs made and no window missed; it starts only when the whole series fits, checked on the sky grid and beyond it on the lookahead grid and points (NULL for none), see indigo_scheduler_series_fits()
	time_t cadence_from, cadence_until;
	int missed;
	const scheduler_lookahead_grid *lookahead_grid;
	const scheduler_lookahead_points *lookahead_points;
} scheduler_plan_task;

/** The score points a task with an open cadence window gains as the window closes: up to this many at its latest start, growing linearly from its earliest start.
 */
#define SCHEDULER_CADENCE_PULL	50

/** A hook run expected at a time, for example at the start of the night. A running hook (it has to precede the other hooks) started at time; it ends at time + duration, but not earlier than a minute from now.
 */
typedef struct {
	time_t time;
	int duration;
	bool running;
} scheduler_plan_hook;

/** One planned run: of a task, or of a hook when hook is not -1 (task is -1 then).
 */
typedef struct {
	int task;
	int hook;
	int run;
	time_t start, end;
	bool running;
} scheduler_plan_run;

/** How a VISIBILITY plan was decided.
 */
typedef enum {
	SCHEDULER_VISIBILITY_PLANNED,
	SCHEDULER_VISIBILITY_NOT_BETTER,
	SCHEDULER_VISIBILITY_NO_ARRANGEMENT,
	SCHEDULER_VISIBILITY_TOO_LARGE
} scheduler_visibility_result;

/** The meridian flip as the VISIBILITY plan sees it: whether the flip is enabled, its offset to the meridian in hours (negative before it) and the cost of one flip in hours of full-quality imaging.
 */
typedef struct {
	bool enabled;
	double offset;
	double penalty;
} scheduler_flip;

/** What indigo_scheduler_plan_visibility() did: the task runs and the summed quality (percent of the transit altitude times hours, less the flip costs of the runs that are not urgent) of the COMPACT plan and of the plan returned, whether the COMPACT plan was kept and why, the work used and the time taken.
 */
typedef struct {
	int compact_runs;
	double compact_value;
	int runs;
	double value;
	scheduler_visibility_result result;
	long work;
	double seconds;
} scheduler_plan_info;

/** Score of a task at time t: the class base, the level, the setting and altitude terms and lookahead, the bonus of indigo_scheduler_lookahead_bonus(). The class decides first: a task of a higher class is selected first whatever the scores (indigo_scheduler_score_better()), then the higher score.
 */
extern double indigo_scheduler_score(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_task_points *points, const scheduler_header *header, time_t t, double setting_weight, double altitude_weight, double lookahead);

/** True when a task of priority class class_a with score a is selected before one of class_b with score b: the higher class, then the higher score. With a lookahead bonus of 0 the scores alone give the same order, their class bases are 1000 apart and the other terms add at most 900.
 */
extern bool indigo_scheduler_score_better(int class_a, double a, int class_b, double b);

/** The forecast start of a run of the task: the earliest time at or after from at which it is available and its constraints hold for its duration, up to the end of the search of indigo_scheduler_next_eligible(); 0 when there is none. A task that is not selectable, is blocked by the measured sky conditions or has no runs left has none; its seeing_airmass limits the start. A run in a cadence window starts by its latest start, the first run of a series only where the whole series fits.
 */
extern time_t indigo_scheduler_next_start(const scheduler_sky_grid *sky, const scheduler_plan_task *task, time_t from);

/** Whether the next run of the task is the first run of a cadence series: the task has a cadence, no run made and no window missed.
 */
extern bool indigo_scheduler_series_first(const scheduler_plan_task *task);

/** The pull of a cadence window at t, in score points: SCHEDULER_CADENCE_PULL times the part of the window from cadence_from to cadence_until passed at t, 0 outside the window or without one.
 */
extern double indigo_scheduler_cadence_pull(time_t cadence_from, time_t cadence_until, time_t t);

/** The time a pending cadence window keeps free for the task from from on: the last start within its window, up to cadence_until, at which its constraints still hold for its duration after its forecast start (indigo_scheduler_next_start()), so that a run of another task that is still in progress then would make it miss the window (indigo_scheduler_run_interrupted()); 0 when the task has no pending window or no start in it.
 */
extern time_t indigo_scheduler_cadence_reservation(const scheduler_sky_grid *sky, const scheduler_plan_task *task, time_t from);

/** Whether the pending cadence window of task b, reserved at b_reservation (0 for none), holds back a run of task a, whose own window is reserved at a_reservation (0 for none): b has a higher priority class, or the same class and a higher level, or the same priority and a's run keeps no window of its own or one reserved later (ties to b_first, the lower task ID). Urgent tasks are kept free by their forecast starts instead.
 */
extern bool indigo_scheduler_cadence_outranks(const scheduler_header *b, time_t b_reservation, const scheduler_header *a, time_t a_reservation, bool b_first);

/** The rule that keeps a run clear of the urgent tasks, used by the plan and by the selection: true when a run of a task that is not urgent, started at start, would still be in progress at urgent_start, the forecast start of the first urgent run (0 for none), and would be interrupted by it. A run that ends at urgent_start is not interrupted.
 */
extern bool indigo_scheduler_run_interrupted(time_t start, int duration, time_t urgent_start);

/** The lookahead bonus of a task, in score points: weight x 100 / good_nights, the runnable nights of indigo_scheduler_lookahead_count() (at least 1, so a task with no runnable night found on the coarse grid gets the full bonus), and 0 for a weight of 0 or less or a count of -1 (no @target, no site).
 */
extern double indigo_scheduler_lookahead_bonus(int good_nights, double weight);

/** Mean altitude of the target over a run from start to start + duration, in percent of its transit altitude, on the grid points of the run (each clamped to 0..100); -1 for a task without a usable target or beyond the grid.
 */
extern double indigo_scheduler_run_quality(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t start, int duration);

/** True when a run from start to start + duration needs a meridian flip: it starts east of the meridian (hour angle < 0) and reaches flip->offset hours of hour angle before it ends. False for a disabled or NULL flip, a task without a usable target or a start outside the grid.
 */
extern bool indigo_scheduler_run_flips(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t start, int duration, const scheduler_flip *flip);

/** The cost in hours of a run's meridian flip: 0 without a flip or with flip->penalty 0, otherwise flip->penalty plus, for a negative offset, the wait -max(HA_start, offset) until the meridian.
 */
extern double indigo_scheduler_flip_loss(const scheduler_sky_grid *sky, const scheduler_target_grid *target, const scheduler_header *header, time_t start, int duration, const scheduler_flip *flip);

/** Simulate the scheduling of tasks from now until end, assuming every run takes its duration and succeeds. A task that is not urgent starts only when its run ends before the next forecast start of an urgent task, see indigo_scheduler_run_interrupted(); when no task fits, the plan is idle until then. A running task that is not urgent and has no running_to_end ends at that start when it is due before its end, and is planned again after its retry delay, or not with @preempted fail. A task that becomes available again after a repeat or retry delay queues behind the urgent tasks already waiting, as in the scheduler. An accounted task starts only while the balance of its account, its account_left less the running run (unless it is interrupted or running_uncharged) and the runs planned before, is above 0, and only before its start_until; the run need not fit into the balance and may end after start_until. Returns the number of runs stored, at most max_runs.
 */
extern int indigo_scheduler_plan(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, time_t now, time_t end, double setting_weight, double altitude_weight, scheduler_plan_run *runs, int max_runs);

/** Same as indigo_scheduler_plan(), with hook runs sorted by time. A hook runs at its time or, when a run is in progress then, after it; it takes its duration. The runs after a running hook are simulated from its end. Hooks due at end are still planned.
 */
extern int indigo_scheduler_plan_with_hooks(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, const scheduler_plan_hook *hooks, int hook_count, time_t now, time_t end, double setting_weight, double altitude_weight, scheduler_plan_run *runs, int max_runs);

/** The night plan of the VISIBILITY strategy, with the same inputs and runs as indigo_scheduler_plan_with_hooks(). It never plans fewer task runs than the COMPACT plan, starts from its runs, adds the runs COMPACT leaves out where they fit, and chooses their order and start times, on whole UTC minutes, so that the summed run quality weighted by the run duration is highest. Runs of urgent tasks keep their COMPACT start and no other run is in progress then. The COMPACT plan is returned when no arrangement is better. previous (may be NULL) is the rest of the last VISIBILITY plan, with task indexes into tasks; it seeds the search and wins ties. With their starts, passed while no input of the plan changed, it is kept unless a plan with more task runs is found, also when the COMPACT plan has a higher value at the same runs, and with the same runs in the same order and starts that are still valid it keeps those starts exactly, so a plan computed again while nothing changes does not move. Without starts (0) it is replaced by a plan with a higher value, as a new plan. flip (may be NULL) adds the cost of a meridian flip to every run that is not urgent. A set of runs is feasible only when, for every account, its planned runs less the shortest of them stay below the balance after the running run, which holds in every order the runs may take; a COMPACT plan that breaks this rule leaves no arrangement and is returned as it is. info (may be NULL) tells what was decided.
 */
extern int indigo_scheduler_plan_visibility(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, const scheduler_plan_hook *hooks, int hook_count, time_t now, time_t end, double setting_weight, double altitude_weight, const scheduler_flip *flip, const scheduler_plan_run *previous, int previous_count, scheduler_plan_run *runs, int max_runs, scheduler_plan_info *info);

/** Where a plan of stored runs was cut off by its run limit max_runs before end: the latest end of its task runs, 0 when the plan was not cut. A plan is cut when it holds max_runs runs not counting the final hooks that start at or after end, which are added after the simulation ended at end. A task left out of a cut plan was left out by the limit only when it can still start between the cut and end.
 */
extern time_t indigo_scheduler_plan_cut(const scheduler_plan_run *runs, int stored, int max_runs, time_t end);

/** Whether one more run of task i would break the budget of its account given the stored runs of the plan: COMPACT (visibility false) when the balance after the running run, unless it is interrupted or running_uncharged, and the planned runs of the account is 0 or less; VISIBILITY when the planned runs of the account with one more run of task i, less the shortest of them, are not below the balance after the running run. False for a task that is not accounted.
 */
extern bool indigo_scheduler_plan_account_full(const scheduler_plan_task *tasks, int count, const scheduler_plan_run *runs, int stored, int i, bool visibility);

/** The best start times of the VISIBILITY plan for task runs in a fixed order, given as task indexes into tasks, without urgent runs; for tests. Stores the starts and returns the summed quality weighted by the run duration, or -1 when the order has no feasible arrangement.
 */
extern double indigo_scheduler_plan_order(const scheduler_sky_grid *sky, const scheduler_plan_task *tasks, int count, const scheduler_plan_hook *hooks, int hook_count, time_t now, time_t end, const int *order, int order_count, time_t *starts);

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_plan_h */
