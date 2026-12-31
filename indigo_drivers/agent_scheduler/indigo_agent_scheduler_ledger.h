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

/** INDIGO Scheduler agent ledger: the allocations of the projects in the semesters with their hours, charged runs and adjustments, the hours texts and the texts of the allocation, adjust and balance events, see SCHEDULER.md "Projects and allocations"
 \file indigo_agent_scheduler_ledger.h
 */

#ifndef agent_scheduler_ledger_h
#define agent_scheduler_ledger_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include "indigo_agent_scheduler_semesters.h"
#include "indigo_agent_scheduler_projects.h"

#ifdef __cplusplus
extern "C" {
#endif

// the largest hours of an allocation and of an adjustment
#define SCHEDULER_HOURS_LIMIT						100000

/** An allocation: whether it is set, its hours, the time of its charged runs and its signed adjustments, in seconds; USED = runs + adjusted, REMAINING = hours - USED.
 */
typedef struct {
	bool set;
	long long hours, runs, adjusted;
} scheduler_allocation;

/** The allocations by project slot and semester slot, dense.
 */
typedef struct {
	scheduler_allocation cells[SCHEDULER_MAX_PROJECTS][SCHEDULER_MAX_SEMESTERS];
} scheduler_ledger;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** USED of an allocation, runs + adjusted.
 */
extern long long scheduler_allocation_used(const scheduler_allocation *allocation);

/** REMAINING of an allocation, hours - USED, negative after an overrun.
 */
extern long long scheduler_allocation_remaining(const scheduler_allocation *allocation);

/** Set the hours of an allocation (set) or remove it (!set), which is refused while it has runs or adjustments; false with the reason in error and the allocation unchanged.
 */
extern bool scheduler_ledger_set_hours(scheduler_ledger *ledger, int project, int semester, bool set, long long hours, char *error, size_t size);

/** Charge seconds of a run to the allocation; false when it is not set.
 */
extern bool scheduler_ledger_charge(scheduler_ledger *ledger, int project, int semester, long long seconds);

/** Add a signed adjustment to the allocation; refused without the allocation and when USED would become negative. False with the reason in error and the allocation unchanged.
 */
extern bool scheduler_ledger_adjust(scheduler_ledger *ledger, int project, int semester, long long seconds, char *error, size_t size);

/** Copy the hours of every allocation of semester from into semester to, with nothing used; the project slots into projects, returns their count.
 */
extern int scheduler_ledger_copy(scheduler_ledger *ledger, int from, int to, int *projects);

/** Remove every allocation of the project.
 */
extern void scheduler_ledger_clear_project(scheduler_ledger *ledger, int project);

/** Remove every allocation in the semester.
 */
extern void scheduler_ledger_clear_semester(scheduler_ledger *ledger, int semester);

/** Parse hours as a decimal number, an optional sign, digits and an optional fraction, locale independent, within min to max hours; the result in whole seconds. False for any other text, an empty one included.
 */
extern bool scheduler_hours_parse(const char *text, double min, double max, long long *seconds);

/** The hours of seconds as "<h>.<6 digits>", locale independent, as the configuration saves them.
 */
extern void scheduler_hours_decimal(long long seconds, char *text, size_t size);

/** The hours of seconds as the shortest decimal, "20", "1.5", "0.25", as the items of AGENT_SCHEDULER_PROJECT_<id> show them.
 */
extern void scheduler_hours_value(long long seconds, char *text, size_t size);

/** Signed hours of seconds as an adjustment shows them, "+0h15", "-1h00", and "0h00" for none.
 */
extern void scheduler_hours_signed(long long seconds, char *text, size_t size);

/** An allocation as the configuration saves it: "<hours> <runs> <adjusted>" in decimal hours.
 */
extern void scheduler_allocation_encode(const scheduler_allocation *allocation, char *text, size_t size);

/** An allocation from its saved text, see scheduler_allocation_encode(): hours 0 to SCHEDULER_HOURS_LIMIT, runs not negative and USED not negative; false for any other text.
 */
extern bool scheduler_allocation_decode(const char *text, scheduler_allocation *allocation);

/** The REASON of an allocation event: "project '<id>' semester '<sem>' hours 20h00 (new)", "... hours 20h00 (was 15h00)", "... hours cleared (was 20h00)", with ", copied from '<from>'" when copied_from is not NULL.
 */
extern void scheduler_ledger_allocation_text(const char *project, const char *semester, const scheduler_allocation *before, const scheduler_allocation *after, const char *copied_from, char *text, size_t size);

/** The REASON of an adjust event: "project '<id>' semester '<sem>' adjusted by +1h30: <note>".
 */
extern void scheduler_ledger_adjust_text(const char *project, const char *semester, long long seconds, const char *note, char *text, size_t size);

/** The REASON of a balance event: "project '<id>' semester '<sem>' ended at <ISO>: hours 20h00, runs 3h00, adjusted +0h15, used 3h15, remaining 16h45".
 */
extern void scheduler_ledger_balance_text(const char *project, const char *semester, time_t ended, const scheduler_allocation *allocation, char *text, size_t size);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_ledger_h */
