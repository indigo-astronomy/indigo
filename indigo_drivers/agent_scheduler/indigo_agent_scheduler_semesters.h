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

/** INDIGO Scheduler agent semesters: the semester table with its rules, its order by START and the cached current semester, see SCHEDULER.md "Semesters"
 \file indigo_agent_scheduler_semesters.h
 */

#ifndef agent_scheduler_semesters_h
#define agent_scheduler_semesters_h

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

// the most semesters
#define SCHEDULER_MAX_SEMESTERS					64
// a semester name, 1 to 32 bytes with its terminating NUL
#define SCHEDULER_SEMESTER_NAME_SIZE		33

/** A semester: its name as it was given, trimmed, START to END inclusive (END 0 for an open semester), whether its balance rows are written and a serial never given twice, which binds a run to it.
 */
typedef struct {
	bool used;
	char name[SCHEDULER_SEMESTER_NAME_SIZE];
	time_t start, end;
	bool balanced;
	unsigned serial;
} scheduler_semester;

/** The semesters: the slots, the used slots by START, the last serial given, layout, which changes when a semester is added or deleted or the order changes, edits, which changes with every add, edit and delete, and the cache of the current semester: the slot (-1 for none) valid for every time in [valid_from, valid_until) while edits equals cached_edits; valid_until 0 has no end.
 */
typedef struct {
	scheduler_semester slots[SCHEDULER_MAX_SEMESTERS];
	int order[SCHEDULER_MAX_SEMESTERS];
	int count;
	unsigned serial;
	unsigned layout;
	unsigned edits;
	int current;
	time_t valid_from, valid_until;
	unsigned cached_edits;
} scheduler_semesters;

// the functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The text without the leading and trailing spaces and tabs, cut to size; text NULL is empty.
 */
extern void scheduler_trimmed(const char *text, char *result, size_t size);

/** Whether the text is 1 to max ASCII letters, digits, dots and dashes, independent of the locale: the characters of project IDs and semester names.
 */
extern bool scheduler_id_text_valid(const char *text, size_t max);

/** No semester, the cache not valid.
 */
extern void scheduler_semesters_init(scheduler_semesters *set);

/** Whether the name, trimmed, is a semester name: 1 to 32 ASCII letters, digits, dots and dashes, not TITLE or PROJECT in any case.
 */
extern bool scheduler_semester_name_valid(const char *name);

/** The slot of the semester of the name, trimmed and compared without regard to ASCII case; -1 when none.
 */
extern int scheduler_semesters_find(const scheduler_semesters *set, const char *name);

/** The slot of the semester with the serial, -1 when none.
 */
extern int scheduler_semesters_by_serial(const scheduler_semesters *set, unsigned serial);

/** The first second after the semester, 0 for an open one.
 */
extern time_t scheduler_semester_until(const scheduler_semester *semester);

/** Whether a semester of START and END (0 = open) may replace the semester of the slot (-1 for a new one): END not before START, an open semester only after every other one and no overlap with another semester. With fix_open, as an add does, an open semester that starts before START counts as ending one second before START. False with the reason in error.
 */
extern bool scheduler_semesters_check(const scheduler_semesters *set, int slot, time_t start, time_t end, bool fix_open, char *error, size_t size);

/** Add a semester of a valid name that is not taken, see scheduler_semesters_check() with fix_open: the open semester that starts before START then ends one second before START, its slot in fixed (-1 for none). Returns the new slot, or -1 with the reason in error and the table unchanged.
 */
extern int scheduler_semesters_add(scheduler_semesters *set, const char *name, time_t start, time_t end, int *fixed, char *error, size_t size);

/** Change START and END of the semester of the slot, see scheduler_semesters_check(); false with the reason in error and the semester unchanged.
 */
extern bool scheduler_semesters_edit(scheduler_semesters *set, int slot, time_t start, time_t end, char *error, size_t size);

/** Delete the semester of the slot.
 */
extern void scheduler_semesters_delete(scheduler_semesters *set, int slot);

/** The current semester at now, the cache brought up to date: O(1) while it holds, otherwise a binary search over the order. Returns the slot or -1.
 */
extern int scheduler_semesters_refresh(scheduler_semesters *set, time_t now);

/** The current semester at now from the cache when it holds for now, otherwise by a search; the slot or -1.
 */
extern int scheduler_semesters_at(const scheduler_semesters *set, time_t now);

/** The first semester that starts after now, -1 when none.
 */
extern int scheduler_semesters_next(const scheduler_semesters *set, time_t now);

/** The semesters that ended at or before now and are not balanced, in START order, into slots; returns their count.
 */
extern int scheduler_semesters_due(const scheduler_semesters *set, time_t now, int *slots);

/** The START of a semester, or with end its END, from "YYYY-MM-DDTHH:MM:SSZ" or, with the longitude of the site (NULL while it is not known), from the evening date "YYYY-MM-DD" of its first or last night, trimmed: START is the local noon of the date, scheduler_date_noon(), END one second before the noon of the following date. An empty END is 0. False for any other text and for a date whose time is after 9999-12-31T23:59:59Z, which no text can hold.
 */
extern bool scheduler_semester_time_parse(const char *text, bool end, const double *longitude, time_t *time);

/** A time as "YYYY-MM-DDTHH:MM:SSZ", empty for 0.
 */
extern void scheduler_semester_time_text(time_t time, char *text, size_t size);

/** "<start> to <end>", "open" for an open END.
 */
extern void scheduler_semester_span_text(const scheduler_semester *semester, char *text, size_t size);

/** The time left in the semester at now: "12d 05h", "5h12" in the last day, "open" for an open semester.
 */
extern void scheduler_semester_left_text(const scheduler_semester *semester, time_t now, char *text, size_t size);

/** The name of the property of a semester: AGENT_SCHEDULER_SEMESTER_ followed by the name with each '.' written as '_'.
 */
extern void scheduler_semester_property_name(const char *name, char *property, size_t size);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#ifdef __cplusplus
}
#endif

#endif /* agent_scheduler_semesters_h */
