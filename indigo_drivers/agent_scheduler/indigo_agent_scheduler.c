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

// TODO: make it filter agent and add related agents

/** INDIGO Scheduler agent
 \file indigo_agent_scheduler.c
 */

#define DRIVER_VERSION 0x03000031

#include "indigo_agent_scheduler_internal.h"

const char *role_item_names[ROLE_COUNT] = { AGENT_SCHEDULER_AGENTS_SCRIPTING_ITEM_NAME, AGENT_SCHEDULER_AGENTS_IMAGER_ITEM_NAME, AGENT_SCHEDULER_AGENTS_MOUNT_ITEM_NAME, AGENT_SCHEDULER_AGENTS_GUIDER_ITEM_NAME, AGENT_SCHEDULER_AGENTS_AUX_ITEM_NAME, AGENT_SCHEDULER_AGENTS_SOLVER_ITEM_NAME };

const char *role_item_labels[ROLE_COUNT] = { "Scripting agent", "Imager agent", "Mount agent", "Guider agent", "Auxiliary agent", "Solver agent (empty = automatic)" };

const char *role_nouns[ROLE_COUNT] = { "scripting agent", "imager agent", "mount agent", "guider agent", "auxiliary agent", "solver agent" };

// today's fixed names, the defaults; the names of a role start with them, optionally followed by " @ host"
static const char *role_defaults[ROLE_COUNT] = { "Scripting Agent", "Imager Agent", "Mount Agent", "Guider Agent", "Auxiliary Agent", "" };

static const char *solver_prefixes[] = { "Astrometry Agent", "Platesolver Agent", "ASTAP Agent" };

static const char *role_list_names[ROLE_COUNT] = { AGENT_SCHEDULER_SCRIPTING_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_IMAGER_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_MOUNT_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_GUIDER_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_AUX_AGENT_LIST_PROPERTY_NAME, AGENT_SCHEDULER_SOLVER_AGENT_LIST_PROPERTY_NAME };

static const char *role_list_labels[ROLE_COUNT] = { "Scripting agents", "Imager agents", "Mount agents", "Guider agents", "Auxiliary agents", "Solver agents" };

static const char *owner_item_names[OWNER_COUNT] = { "OWNER", "IMAGER", "MOUNT", "GUIDER", "SOLVER" };

const agent_role owner_item_roles[OWNER_COUNT] = { ROLE_SCRIPTING, ROLE_IMAGER, ROLE_MOUNT, ROLE_GUIDER, ROLE_SOLVER };

const char *task_state_names[] = { "QUEUED", "WAITING", "RUNNING", "RETRY", "REPEAT", "DONE", "FAILED", "EXPIRED" };

const char *run_result_names[] = { "succeeded", "failed", "preempted", "aborted", "unsafe" };

static const char *run_result_labels[] = { "SUCCEEDED", "FAILED", "PREEMPTED", "ABORTED", "UNSAFE" };

char sequencer_js[] = {
#include "Sequencer.js.dat"
	0
};

static indigo_device *agent_device = NULL;
indigo_client *agent_client = NULL;

// -------------------------------------------------------------------------------- Helpers

bool is_urgent(scheduler_task *task) {
	return task->header.priority_class == SCHEDULER_PRIORITY_URGENT;
}

bool is_selectable_state(task_state state) {
	return state == TASK_QUEUED || state == TASK_WAITING;
}

bool is_terminal_state(task_state state) {
	return state == TASK_DONE || state == TASK_FAILED || state == TASK_EXPIRED;
}

bool is_enabled(scheduler_task *task) {
	return task->header.enabled && !task->disabled;
}

// a task that can never run within the altitude limits; a running or finished task keeps its state
bool is_unreachable(scheduler_task *task) {
	return *task->unreachable && task->state != TASK_RUNNING && !is_terminal_state(task->state);
}

// a task without a run in the latest plan that could run otherwise; a running or finished task keeps its state
bool is_unplanned(scheduler_task *task) {
	return task->unplanned && is_enabled(task) && !task->script_error && !is_unreachable(task) && task->state != TASK_RUNNING && !is_terminal_state(task->state);
}

// the hook a task serves, RUN_TASK for an ordinary task
run_kind hook_kind(indigo_device *device, scheduler_task *task) {
	if (*indigo_get_text_item_value(HOOKS_STARTUP_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_STARTUP_ITEM), task->header.name)) {
		return RUN_STARTUP_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_SHUTDOWN_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_SHUTDOWN_ITEM), task->header.name)) {
		return RUN_SHUTDOWN_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_NIGHT_START_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_NIGHT_START_ITEM), task->header.name)) {
		return RUN_NIGHT_START_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_NIGHT_END_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_NIGHT_END_ITEM), task->header.name)) {
		return RUN_NIGHT_END_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_IDLE_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_IDLE_ITEM), task->header.name)) {
		return RUN_IDLE_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_RESUME_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_RESUME_ITEM), task->header.name)) {
		return RUN_RESUME_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_UNSAFE_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_UNSAFE_ITEM), task->header.name)) {
		return RUN_UNSAFE_HOOK;
	}
	if (*indigo_get_text_item_value(HOOKS_SAFE_ITEM) && !strcasecmp(indigo_get_text_item_value(HOOKS_SAFE_ITEM), task->header.name)) {
		return RUN_SAFE_HOOK;
	}
	return RUN_TASK;
}

// a task named in AGENT_SCHEDULER_HOOKS or of the hook priority class, neither is ever selected as an ordinary task
bool is_hook(indigo_device *device, scheduler_task *task) {
	return task->header.priority_class == SCHEDULER_PRIORITY_HOOK || hook_kind(device, task) != RUN_TASK;
}

// effective duration in seconds: @duration, the measured duration, the estimate, or the default
int task_duration(scheduler_task *task, const char **source) {
	int duration;
	const char *from;
	if (task->header.has_duration) {
		duration = task->header.duration * 60;
		from = "set";
	} else if (task->measured > 0) {
		duration = task->measured;
		from = "measured";
	} else if (task->estimated) {
		duration = task->estimate;
		from = "estimated";
	} else {
		duration = SCHEDULER_DEFAULT_DURATION * 60;
		from = "default";
	}
	if (source) {
		*source = from;
	}
	if (duration < 60) {
		duration = 60;
	} else if (duration > MAX_DURATION) {
		duration = MAX_DURATION;
	}
	return duration;
}

int find_task(indigo_device *device, const char *name) {
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && !strcasecmp(task->header.name, name)) {
			return i;
		}
	}
	return -1;
}

// a name is taken by a task or by the pending rename of a running task
bool name_taken(indigo_device *device, const char *name, int except) {
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (i == except || !task->used) {
			continue;
		}
		if (!strcasecmp(task->header.name, name) || (task->pending_text && !strcasecmp(task->pending_header.name, name))) {
			return true;
		}
	}
	return false;
}

int order_index(indigo_device *device, int slot) {
	for (int i = 0; i < PRIVATE_DATA->order_count; i++) {
		if (PRIVATE_DATA->order[i] == slot) {
			return i;
		}
	}
	return -1;
}

static void cut_label(const char *text, char *label, size_t size) {
	// labels are limited to INDIGO_VALUE_SIZE - 1 bytes, do not cut a UTF-8 sequence
	size_t length = strlen(text);
	if (length >= size) {
		length = size - 1;
		while (length > 0 && ((unsigned char)text[length] & 0xC0) == 0x80) {
			length--;
		}
	}
	memcpy(label, text, length);
	label[length] = 0;
}

// light labels of the task list, the night plan and the history: columns joined by " | ", an empty column is "-", the last column is the only one cut
void join_label(char *label, size_t size, int count, const char **columns) {
	char text[INDIGO_VALUE_SIZE * 2];
	size_t length = 0;
	text[0] = 0;
	for (int i = 0; i < count; i++) {
		const char *column = columns[i] != NULL && *columns[i] ? columns[i] : "-";
		length += snprintf(text + length, sizeof(text) - length, "%s%s", i > 0 ? " | " : "", column);
		if (length >= sizeof(text)) {
			break;
		}
	}
	cut_label(text, label, size);
}

// "YYYY-MM-DD HH:MM-HH:MM" in UTC, dated by the start
void time_range(time_t start_time, time_t end_time, char *text, size_t size) {
	struct tm start, end;
	indigo_gmtime(&start_time, &start);
	indigo_gmtime(&end_time, &end);
	snprintf(text, size, "%04d-%02d-%02d %02d:%02d-%02d:%02d", start.tm_year + 1900, start.tm_mon + 1, start.tm_mday, start.tm_hour, start.tm_min, end.tm_hour, end.tm_min);
}

// JSON string literal, the result is allocated
char *json_string(const char *text) {
	size_t length = strlen(text);
	char *result = indigo_safe_malloc(length * 6 + 3);
	char *out = result;
	*out++ = '"';
	for (const unsigned char *in = (const unsigned char *)text; *in; in++) {
		if (*in == '"' || *in == '\\') {
			*out++ = '\\';
			*out++ = *in;
		} else if (*in == '\n') {
			*out++ = '\\';
			*out++ = 'n';
		} else if (*in == '\r') {
			*out++ = '\\';
			*out++ = 'r';
		} else if (*in == '\t') {
			*out++ = '\\';
			*out++ = 't';
		} else if (*in < 0x20 || *in == 0x7f) {
			out += sprintf(out, "\\u%04x", *in);
		} else if (in[0] == 0xE2 && in[1] == 0x80 && (in[2] == 0xA8 || in[2] == 0xA9)) {
			// line and paragraph separators are not allowed in ES5 string literals
			out += sprintf(out, "\\u%04x", in[2] == 0xA8 ? 0x2028 : 0x2029);
			in += 2;
		} else {
			*out++ = *in;
		}
	}
	*out++ = '"';
	*out = 0;
	return result;
}

// -------------------------------------------------------------------------------- Agents

// the configured agent of a role, read by the handler
const char *agent_name(indigo_device *device, agent_role role) {
	return indigo_get_text_item_value(AGENTS_PROPERTY->items + role);
}

// the name is the prefix, alone or followed by " #<n>" of an additional instance of a filter agent, then optionally by " @ host"
static bool name_has_prefix(const char *name, const char *prefix) {
	size_t length = strlen(prefix);
	if (strncmp(name, prefix, length)) {
		return false;
	}
	const char *rest = name + length;
	if (!strncmp(rest, " #", 2) && isdigit((unsigned char)rest[2])) {
		rest += 2;
		while (isdigit((unsigned char)*rest)) {
			rest++;
		}
	}
	return *rest == 0 || !strncmp(rest, " @ ", 3);
}

// the name follows the naming convention of the role
bool role_matches(agent_role role, const char *name) {
	if (role != ROLE_SOLVER) {
		return name_has_prefix(name, role_defaults[role]);
	}
	for (int i = 0; i < (int)(sizeof(solver_prefixes) / sizeof(solver_prefixes[0])); i++) {
		if (name_has_prefix(name, solver_prefixes[i])) {
			return true;
		}
	}
	return false;
}

bool has_control_character(const char *name) {
	for (const unsigned char *c = (const unsigned char *)name; *c; c++) {
		if (*c < 0x20 || *c == 0x7f) {
			return true;
		}
	}
	return false;
}

// the " @ host" suffix of a device name, empty for a local one
static const char *host_suffix(const char *name) {
	const char *at = strstr(name, " @ ");
	return at ? at : "";
}

// the name of an agent as the Scripting Agent knows it: the suffix of the Scripting Agent's own host is stripped, other names stay as they are
void scripting_view(indigo_device *device, const char *name, char *result) {
	const char *suffix = host_suffix(agent_name(device, ROLE_SCRIPTING));
	const char *own = host_suffix(name);
	int length = *suffix && !strcmp(own, suffix) ? (int)(own - name) : (int)strlen(name);
	snprintf(result, INDIGO_NAME_SIZE, "%.*s", length, name);
}

// the script that runs a task or, in estimation mode, only builds its sequence and reports the counts of estimate()
char *wrapper_script(indigo_device *device, scheduler_task *task, int token, bool estimate) {
	char view[INDIGO_NAME_SIZE];
	// the script defines its properties under the local name of the Scripting Agent, a JSON string literal like every name sent in a script
	scripting_view(device, agent_name(device, ROLE_SCRIPTING), view);
	char *scripting = json_string(view);
	char *body = json_string(task->text);
	char *name = json_string(task->header.name);
	char target[128] = "";
	if (task->header.has_target) {
		snprintf(target, sizeof(target), " ra: %.8f, dec: %.8f,", task->header.ra, task->header.dec);
	}
	char report[2048];
	snprintf(report, sizeof(report), "var scheduler_report = function(result, message) { indigo_define_text_property(%s, \"%s\", \"%s\", \"Scheduler result\", { TOKEN: \"%d\", RESULT: result, MESSAGE: message }, { TOKEN: { label: \"Token\" }, RESULT: { label: \"Result\" }, MESSAGE: { label: \"Message\" }}, result == \"ok\" ? \"Ok\" : \"Alert\", \"RO\"); };\n", scripting, SCHEDULER_RESULT_PROPERTY, SCHEDULER_GROUP, token);
	char counts[3072] = "";
	char restore[128] = "";
	if (estimate) {
		snprintf(counts, sizeof(counts), "var scheduler_start = Sequence.prototype.start;\nSequence.prototype.start = function() { var e = typeof this.estimate == \"function\" ? this.estimate() : null; indigo_define_number_property(%s, \"%s\", \"%s\", \"Scheduler estimate\", { TOKEN: %d, SUPPORTED: e ? 1 : 0, EXPOSURE: e ? e.exposure : 0, FRAMES: e ? e.frames : 0, OPERATIONS: e ? e.operations : 0, WAITS: e ? e.waits : 0, UNKNOWN: e && e.unknown ? 1 : 0 }, { TOKEN: { label: \"Token\", format: \"%%g\", min: 0, max: 1e12, step: 1 }, SUPPORTED: { label: \"Supported\", format: \"%%g\", min: 0, max: 1, step: 1 }, EXPOSURE: { label: \"Exposure (s)\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, FRAMES: { label: \"Frames\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, OPERATIONS: { label: \"Operations\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, WAITS: { label: \"Waits (s)\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, UNKNOWN: { label: \"Unknown\", format: \"%%g\", min: 0, max: 1, step: 1 }}, \"Ok\", \"RO\"); };\n", scripting, SCHEDULER_ESTIMATE_PROPERTY, SCHEDULER_GROUP, token);
		strcpy(restore, "Sequence.prototype.start = scheduler_start;\n");
	}
	const char *format =
		"(function() {\n"
		"var scheduler_task = { name: %s,%s run: %d, token: %d%s };\n"
		"%s"
		"try {\n"
		"%s"
		"try {\n"
		"(function(scheduler_task) { eval(%s); })(scheduler_task);\n"
		"} finally {\n"
		"%s"
		"}\n"
		"scheduler_report(\"ok\", \"\");\n"
		"} catch (error) {\n"
		"scheduler_report(\"error\", String(error));\n"
		"}\n"
		"})();\n";
	size_t size = strlen(format) + strlen(body) + strlen(name) + strlen(target) + strlen(report) + strlen(counts) + strlen(restore) + 256;
	char *script = indigo_safe_malloc(size);
	snprintf(script, size, format, name, target, task->runs + 1, token, estimate ? ", estimate: true" : "", report, counts, body, restore);
	free(body);
	free(name);
	free(scripting);
	return script;
}

void status_string(scheduler_task *task, char *status, size_t size) {
	task_state state = task->state;
	if (state == TASK_RUNNING) {
		state = TASK_RETRY;
	} else if (state == TASK_WAITING) {
		state = TASK_QUEUED;
	}
	snprintf(status, size, "state=%s runs=%d retries=%d disabled=%d measured=%d", task_state_names[state], task->runs, task->retries_used, task->disabled ? 1 : 0, task->measured);
}

static bool status_value(const char *status, const char *key, char *value, size_t size) {
	const char *s = status;
	size_t length = strlen(key);
	while ((s = strstr(s, key)) != NULL) {
		if ((s == status || s[-1] == ' ') && s[length] == '=') {
			s += length + 1;
			size_t n = strcspn(s, " ");
			if (n >= size) {
				n = size - 1;
			}
			memcpy(value, s, n);
			value[n] = 0;
			return true;
		}
		s += length;
	}
	return false;
}

void apply_status(scheduler_task *task, const char *status) {
	char value[32];
	if (status_value(status, "state", value, sizeof(value))) {
		for (int i = 0; i < (int)(sizeof(task_state_names) / sizeof(task_state_names[0])); i++) {
			if (!strcmp(value, task_state_names[i])) {
				task->state = (task_state)i;
			}
		}
	}
	if (status_value(status, "runs", value, sizeof(value))) {
		task->runs = atoi(value);
	}
	if (status_value(status, "retries", value, sizeof(value))) {
		task->retries_used = atoi(value);
	}
	if (status_value(status, "disabled", value, sizeof(value))) {
		task->disabled = atoi(value) != 0;
	}
	if (status_value(status, "measured", value, sizeof(value))) {
		task->measured = atoi(value);
	}
	if (task->state == TASK_RUNNING) {
		task->state = TASK_RETRY;
	} else if (task->state == TASK_WAITING) {
		task->state = TASK_QUEUED;
	}
	task->delay_until = 0;
}

// -------------------------------------------------------------------------------- Run history

// the light of a history entry in the timeline: Ok for a success, Alert for a failure and an interrupted run, so that Busy marks only the running entry
indigo_property_state history_light(run_result result) {
	return result == RESULT_SUCCEEDED ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
}

// the columns of the night plan: when, name, run, priority, result and reason; a hook and an entry restored without the repeat count have "-" as the run
void history_label(history_entry *entry, char *label, size_t size) {
	char when[48], run[32] = "";
	time_range(entry->start, entry->end, when, sizeof(when));
	if (entry->repeat > 0) {
		snprintf(run, sizeof(run), "run %d/%d", entry->run, entry->repeat);
	}
	const char *columns[] = { when, entry->task, run, entry->priority, run_result_labels[entry->result], entry->reason };
	join_label(label, size, 6, columns);
}

// the history is the text of all stored runs, one line per run, oldest first and newest last, while the array keeps the newest first; the timeline follows it
void update_history_property(indigo_device *device) {
	char *text = indigo_safe_malloc(PRIVATE_DATA->history_count * INDIGO_VALUE_SIZE + 1);
	char *out = text;
	*out = 0;
	for (int i = PRIVATE_DATA->history_count - 1; i >= 0; i--) {
		char label[INDIGO_VALUE_SIZE];
		history_label(PRIVATE_DATA->history + i, label, sizeof(label));
		out += sprintf(out, "%s%s", out > text ? "\n" : "", label);
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_set_text_item_value(HISTORY_ENTRIES_ITEM, text);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	free(text);
	indigo_update_property(device, HISTORY_PROPERTY, NULL);
	PRIVATE_DATA->timeline_dirty = true;
}

static void insert_history(indigo_device *device, const char *task, int run, int repeat, const char *priority, time_t start, time_t end, run_result result, char mark, const char *reason) {
	if (PRIVATE_DATA->history_count == MAX_HISTORY) {
		PRIVATE_DATA->history_count--;
	}
	memmove(PRIVATE_DATA->history + 1, PRIVATE_DATA->history, PRIVATE_DATA->history_count * sizeof(history_entry));
	history_entry *entry = PRIVATE_DATA->history;
	memset(entry, 0, sizeof(*entry));
	// the name field is shorter than INDIGO_NAME_SIZE, and a restored name may be longer than a valid one
	snprintf(entry->task, sizeof(entry->task), "%s", task);
	entry->run = run;
	entry->repeat = repeat < 0 ? 0 : repeat;
	snprintf(entry->priority, sizeof(entry->priority), "%s", priority ? priority : "");
	entry->start = start;
	entry->end = end;
	entry->result = result;
	entry->mark = mark;
	// tabs and line breaks would break the saved form, one line per entry
	INDIGO_COPY_VALUE(entry->reason, reason ? reason : "");
	for (char *c = entry->reason; *c; c++) {
		if (*c == '\t' || *c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
	for (char *c = entry->priority; *c; c++) {
		if (*c == '\t' || *c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
	PRIVATE_DATA->history_count++;
}

// records the end of the current run with the run and priority columns the plan shows for it
void add_history(indigo_device *device, scheduler_task *task, run_result result, const char *reason) {
	char mark = PRIVATE_DATA->kind != RUN_TASK ? 'H' : is_urgent(task) ? 'U' : ' ';
	char priority[48], text[48];
	int repeat = 0;
	if (PRIVATE_DATA->kind != RUN_TASK) {
		snprintf(priority, sizeof(priority), "hook %s", plan_hook_name(PRIVATE_DATA->kind));
	} else {
		snprintf(priority, sizeof(priority), "%s", task_priority_text(device, task, text, sizeof(text)));
		repeat = task->header.repeat;
	}
	insert_history(device, task->header.name, PRIVATE_DATA->run_number, repeat, priority, PRIVATE_DATA->run_start, time(NULL), result, mark, reason);
	update_history_property(device);
}

// appends a whole line to the text of size bytes, of which used are taken; a line that does not fit is left out, the text stays terminated
static void append_line(char *text, size_t size, size_t *used, const char *format, ...) {
	va_list args;
	va_start(args, format);
	int length = vsnprintf(text + *used, size - *used, format, args);
	va_end(args);
	if (length < 0 || (size_t)length >= size - *used) {
		text[*used] = 0;
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "A history line does not fit into the saved history");
		return;
	}
	*used += length;
}

char *history_text(indigo_device *device) {
	// an entry takes at most the name, the reason, the priority, five numbers, the result, the mark and the separators, well below INDIGO_VALUE_SIZE + 256 bytes
	size_t size = PRIVATE_DATA->history_count * (INDIGO_VALUE_SIZE + 256) + 256;
	size_t used = 0;
	char *text = indigo_safe_malloc(size);
	*text = 0;
	// the urgent counters go first; a version without them skips the line, which has too few fields for an entry
	if (PRIVATE_DATA->urgent_done || PRIVATE_DATA->urgent_failed) {
		append_line(text, size, &used, "#urgent\t%d\t%d\n", PRIVATE_DATA->urgent_done, PRIVATE_DATA->urgent_failed);
	}
	// the safety at the save and the time of the latest unsafe report, so that START waits for SAFE_DELAY after a restart; CLEAR_HISTORY keeps it
	if (PRIVATE_DATA->last_unsafe != 0) {
		// a hold that only awaits the first safety information is no unsafe report, it keeps the saved state
		bool unsafe = PRIVATE_DATA->safety_awaited ? PRIVATE_DATA->saved_unsafe : PRIVATE_DATA->unsafe_now;
		append_line(text, size, &used, "#safety\t%s\t%ld\n", unsafe ? "unsafe" : "safe", (long)PRIVATE_DATA->last_unsafe);
	}
	for (int i = PRIVATE_DATA->history_count - 1; i >= 0; i--) {
		history_entry *entry = PRIVATE_DATA->history + i;
		// the configuration reader trims trailing whitespace, so no field is saved as a space; the repeat count and the priority are appended after the reason, which an older version reads as part of the reason, with the tabs turned into spaces
		append_line(text, size, &used, "%s\t%d\t%ld\t%ld\t%s\t%c\t%s\t%d\t%s\n", entry->task, entry->run, (long)entry->start, (long)entry->end, run_result_names[entry->result], entry->mark == ' ' ? '-' : entry->mark, entry->reason, entry->repeat, entry->priority);
	}
	return text;
}

void restore_history(indigo_device *device, const char *text) {
	PRIVATE_DATA->history_count = 0;
	PRIVATE_DATA->urgent_done = PRIVATE_DATA->urgent_failed = 0;
	const char *line = text;
	while (line && *line) {
		const char *end = strchr(line, '\n');
		size_t length = end ? (size_t)(end - line) : strlen(line);
		char buffer[INDIGO_VALUE_SIZE + 256];
		if (length < sizeof(buffer)) {
			memcpy(buffer, line, length);
			buffer[length] = 0;
			char *fields[HISTORY_FIELDS];
			int count = 0;
			char *field = buffer;
			while (count < HISTORY_FIELDS) {
				fields[count++] = field;
				char *tab = count < HISTORY_FIELDS ? strchr(field, '\t') : NULL;
				if (tab == NULL) {
					break;
				}
				*tab = 0;
				field = tab + 1;
			}
			// trailing empty fields may have been trimmed, and an entry of an older version has no repeat count and priority
			if (count >= 3 && !strcmp(fields[0], "#urgent")) {
				int done = atoi(fields[1]), failed = atoi(fields[2]);
				PRIVATE_DATA->urgent_done = done < 0 ? 0 : done > MAX_URGENT_COUNT ? MAX_URGENT_COUNT : done;
				PRIVATE_DATA->urgent_failed = failed < 0 ? 0 : failed > MAX_URGENT_COUNT ? MAX_URGENT_COUNT : failed;
			} else if (count >= 3 && !strcmp(fields[0], "#safety")) {
				// the conditions while the server was down are unknown, an unsafe save counts as unsafe until now
				PRIVATE_DATA->saved_unsafe = !strcmp(fields[1], "unsafe");
				PRIVATE_DATA->last_unsafe = PRIVATE_DATA->saved_unsafe ? time(NULL) : (time_t)atol(fields[2]);
			} else if (count >= 5) {
				run_result result = RESULT_FAILED;
				for (int i = 0; i < (int)(sizeof(run_result_names) / sizeof(run_result_names[0])); i++) {
					if (!strcmp(fields[4], run_result_names[i])) {
						result = (run_result)i;
					}
				}
				char mark = count > 5 && (*fields[5] == 'H' || *fields[5] == 'U') ? *fields[5] : ' ';
				insert_history(device, fields[0], atoi(fields[1]), count > 7 ? atoi(fields[7]) : 0, count > 8 ? fields[8] : "", (time_t)atol(fields[2]), (time_t)atol(fields[3]), result, mark, count > 6 ? fields[6] : "");
			}
		}
		line = end ? end + 1 : NULL;
	}
	update_history_property(device);
}

// -------------------------------------------------------------------------------- INDIGO agent device implementation

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result agent_device_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_AGENT) == INDIGO_OK) {
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_ADD_TASK
		ADD_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_ADD_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Add task", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (ADD_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(ADD_TASK_TASK_ITEM, AGENT_SCHEDULER_ADD_TASK_TASK_ITEM_NAME, "Task", "");
		indigo_init_text_item(ADD_TASK_STATUS_ITEM, AGENT_SCHEDULER_ADD_TASK_STATUS_ITEM_NAME, "Status (configuration only)", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DELETE_TASK
		DELETE_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DELETE_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Delete task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (DELETE_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(DELETE_TASK_NAME_ITEM, AGENT_SCHEDULER_DELETE_TASK_NAME_ITEM_NAME, "Name", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_URGENT_TASK
		URGENT_TASK_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_URGENT_TASK_PROPERTY_NAME, SCHEDULER_GROUP, "Submit urgent task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (URGENT_TASK_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(URGENT_TASK_TASK_ITEM, AGENT_SCHEDULER_URGENT_TASK_TASK_ITEM_NAME, "Task", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_STATE
		TASK_STATE_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_SCHEDULER_TASK_STATE_PROPERTY_NAME, SCHEDULER_GROUP, "Tasks", INDIGO_OK_STATE, MAX_TASKS);
		if (TASK_STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		TASK_STATE_PROPERTY->count = 0;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_NAME
		TASK_NAME_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_TASK_NAME_PROPERTY_NAME, SCHEDULER_GROUP, "Selected task", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (TASK_NAME_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(TASK_NAME_NAME_ITEM, AGENT_SCHEDULER_TASK_NAME_NAME_ITEM_NAME, "Name", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_COMMAND
		TASK_COMMAND_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_TASK_COMMAND_PROPERTY_NAME, SCHEDULER_GROUP, "Task command", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 7);
		if (TASK_COMMAND_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(TASK_COMMAND_RESET_ITEM, AGENT_SCHEDULER_TASK_COMMAND_RESET_ITEM_NAME, "Reset", false);
		indigo_init_switch_item(TASK_COMMAND_ENABLE_ITEM, AGENT_SCHEDULER_TASK_COMMAND_ENABLE_ITEM_NAME, "Enable", false);
		indigo_init_switch_item(TASK_COMMAND_DISABLE_ITEM, AGENT_SCHEDULER_TASK_COMMAND_DISABLE_ITEM_NAME, "Disable", false);
		indigo_init_switch_item(TASK_COMMAND_UP_ITEM, AGENT_SCHEDULER_TASK_COMMAND_MOVE_UP_ITEM_NAME, "Move up", false);
		indigo_init_switch_item(TASK_COMMAND_DOWN_ITEM, AGENT_SCHEDULER_TASK_COMMAND_MOVE_DOWN_ITEM_NAME, "Move down", false);
		indigo_init_switch_item(TASK_COMMAND_RESET_ALL_ITEM, AGENT_SCHEDULER_TASK_COMMAND_RESET_ALL_ITEM_NAME, "Reset all", false);
		indigo_init_switch_item(TASK_COMMAND_DELETE_ALL_ITEM, AGENT_SCHEDULER_TASK_COMMAND_DELETE_ALL_ITEM_NAME, "Delete all", false);
		INDIGO_COPY_VALUE(TASK_COMMAND_RESET_ALL_ITEM->hints, "warn_on_set:\"Reset the progress of all tasks?\";");
		INDIGO_COPY_VALUE(TASK_COMMAND_DELETE_ALL_ITEM->hints, "warn_on_set:\"Delete all tasks except the hooks?\";");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_CONTROL
		CONTROL_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_CONTROL_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduler control", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 3);
		if (CONTROL_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(CONTROL_START_ITEM, AGENT_SCHEDULER_CONTROL_START_ITEM_NAME, "Start", false);
		indigo_init_switch_item(CONTROL_STOP_ITEM, AGENT_SCHEDULER_CONTROL_STOP_ITEM_NAME, "Stop after the running task", false);
		indigo_init_switch_item(CONTROL_ABORT_ITEM, AGENT_SCHEDULER_CONTROL_ABORT_ITEM_NAME, "Abort", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_STATE
		STATE_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_STATE_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduler state", INDIGO_IDLE_STATE, INDIGO_RO_PERM, 5);
		if (STATE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(STATE_DONE_ITEM, AGENT_SCHEDULER_STATE_DONE_ITEM_NAME, "Done", 0, MAX_TASKS, 1, 0);
		indigo_init_number_item(STATE_FAILED_ITEM, AGENT_SCHEDULER_STATE_FAILED_ITEM_NAME, "Failed or expired", 0, MAX_TASKS, 1, 0);
		indigo_init_number_item(STATE_URGENT_DONE_ITEM, AGENT_SCHEDULER_STATE_URGENT_DONE_ITEM_NAME, "Urgent done", 0, MAX_URGENT_COUNT, 1, 0);
		indigo_init_number_item(STATE_URGENT_FAILED_ITEM, AGENT_SCHEDULER_STATE_URGENT_FAILED_ITEM_NAME, "Urgent failed or expired", 0, MAX_URGENT_COUNT, 1, 0);
		indigo_init_number_item(STATE_TOTAL_ITEM, AGENT_SCHEDULER_STATE_TOTAL_ITEM_NAME, "Total", 0, MAX_TASKS, 1, 0);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_CURRENT
		CURRENT_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_CURRENT_PROPERTY_NAME, SCHEDULER_GROUP, "Current task", INDIGO_OK_STATE, INDIGO_RO_PERM, 2);
		if (CURRENT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(CURRENT_CURRENT_ITEM, AGENT_SCHEDULER_CURRENT_CURRENT_ITEM_NAME, "Running task", "");
		indigo_init_text_item(CURRENT_REASON_ITEM, AGENT_SCHEDULER_CURRENT_REASON_ITEM_NAME, "Waiting because", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_SETTINGS
		SETTINGS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_SETTINGS_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduler settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 14);
		if (SETTINGS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(SETTINGS_IDLE_CHECK_ITEM, AGENT_SCHEDULER_SETTINGS_IDLE_CHECK_INTERVAL_ITEM_NAME, "Check interval (s)", 1, 3600, 1, 30);
		indigo_init_number_item(SETTINGS_STOP_TIMEOUT_ITEM, AGENT_SCHEDULER_SETTINGS_STOP_TIMEOUT_ITEM_NAME, "Stop timeout (s)", 1, 3600, 1, 60);
		indigo_init_number_item(SETTINGS_START_TIMEOUT_ITEM, AGENT_SCHEDULER_SETTINGS_START_TIMEOUT_ITEM_NAME, "Start timeout (s)", 1, 600, 1, 10);
		indigo_init_number_item(SETTINGS_SETTING_WEIGHT_ITEM, AGENT_SCHEDULER_SETTINGS_SETTING_WEIGHT_ITEM_NAME, "Setting soonest weight", 0, 4, 0.1, 1);
		indigo_init_number_item(SETTINGS_ALTITUDE_WEIGHT_ITEM, AGENT_SCHEDULER_SETTINGS_ALTITUDE_WEIGHT_ITEM_NAME, "Altitude weight", 0, 4, 0.1, 1);
		indigo_init_number_item(SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM, AGENT_SCHEDULER_SETTINGS_VISIBILITY_FLIP_PENALTY_ITEM_NAME, "Best visibility: meridian flip penalty (min)", 0, 120, 1, 10);
		indigo_init_number_item(SETTINGS_IDLE_HOOK_DELAY_ITEM, AGENT_SCHEDULER_SETTINGS_IDLE_HOOK_DELAY_ITEM_NAME, "Idle hook delay (min)", 0, 1440, 1, 30);
		indigo_init_number_item(SETTINGS_FRAME_OVERHEAD_ITEM, AGENT_SCHEDULER_SETTINGS_FRAME_OVERHEAD_ITEM_NAME, "Estimate overhead per frame (s)", 0, 600, 1, 10);
		indigo_init_number_item(SETTINGS_OPERATION_OVERHEAD_ITEM, AGENT_SCHEDULER_SETTINGS_OPERATION_OVERHEAD_ITEM_NAME, "Estimate overhead per operation (s)", 0, 3600, 1, 120);
		indigo_init_number_item(SETTINGS_NIGHT_START_OFFSET_ITEM, AGENT_SCHEDULER_SETTINGS_NIGHT_START_OFFSET_ITEM_NAME, "Night start offset (min)", -SCHEDULER_NIGHT_OFFSET_LIMIT, SCHEDULER_NIGHT_OFFSET_LIMIT, 1, 0);
		indigo_init_number_item(SETTINGS_NIGHT_END_OFFSET_ITEM, AGENT_SCHEDULER_SETTINGS_NIGHT_END_OFFSET_ITEM_NAME, "Night end offset (min)", -SCHEDULER_NIGHT_OFFSET_LIMIT, SCHEDULER_NIGHT_OFFSET_LIMIT, 1, 0);
		indigo_init_number_item(SETTINGS_SAFE_DELAY_ITEM, AGENT_SCHEDULER_SETTINGS_SAFE_DELAY_ITEM_NAME, "Safe delay (min)", 0, 1440, 0.1, 10);
		indigo_init_number_item(SETTINGS_MIN_ALTITUDE_ITEM, AGENT_SCHEDULER_SETTINGS_MIN_ALTITUDE_ITEM_NAME, "Minimum altitude (°)", 0, 90, 1, 20);
		indigo_init_number_item(SETTINGS_MAX_ALTITUDE_ITEM, AGENT_SCHEDULER_SETTINGS_MAX_ALTITUDE_ITEM_NAME, "Maximum altitude (°)", 0, 90, 1, 90);
		set_altitude_limits(device);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DATA
		DATA_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_DATA_PROPERTY_NAME, SCHEDULER_GROUP, "Observation data", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 3);
		if (DATA_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(DATA_OBJECT_ITEM, AGENT_SCHEDULER_DATA_OBJECT_ITEM_NAME, "Task name as object", true);
		indigo_init_switch_item(DATA_FITS_ITEM, AGENT_SCHEDULER_DATA_FITS_ITEM_NAME, "Task FITS keywords", true);
		indigo_init_switch_item(DATA_FOLDER_ITEM, AGENT_SCHEDULER_DATA_FOLDER_ITEM_NAME, "Folder per task", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_DATA_DIR
		DATA_DIR_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_DATA_DIR_PROPERTY_NAME, SCHEDULER_GROUP, "Observation data folder", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (DATA_DIR_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(DATA_DIR_BASE_ITEM, AGENT_SCHEDULER_DATA_DIR_BASE_ITEM_NAME, "Base folder (empty = Imager Agent folder)", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_HOOKS
		HOOKS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_HOOKS_PROPERTY_NAME, SCHEDULER_GROUP, "Hooks", INDIGO_OK_STATE, INDIGO_RW_PERM, 8);
		if (HOOKS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(HOOKS_STARTUP_ITEM, AGENT_SCHEDULER_HOOKS_STARTUP_ITEM_NAME, "Startup task", "");
		indigo_init_text_item(HOOKS_SHUTDOWN_ITEM, AGENT_SCHEDULER_HOOKS_SHUTDOWN_ITEM_NAME, "Shutdown task", "");
		indigo_init_text_item(HOOKS_NIGHT_START_ITEM, AGENT_SCHEDULER_HOOKS_NIGHT_START_ITEM_NAME, "Night start task", "");
		indigo_init_text_item(HOOKS_NIGHT_END_ITEM, AGENT_SCHEDULER_HOOKS_NIGHT_END_ITEM_NAME, "Night end task", "");
		indigo_init_text_item(HOOKS_IDLE_ITEM, AGENT_SCHEDULER_HOOKS_IDLE_ITEM_NAME, "Idle task", "");
		indigo_init_text_item(HOOKS_RESUME_ITEM, AGENT_SCHEDULER_HOOKS_RESUME_ITEM_NAME, "Resume task", "");
		indigo_init_text_item(HOOKS_UNSAFE_ITEM, AGENT_SCHEDULER_HOOKS_UNSAFE_ITEM_NAME, "Unsafe task", "");
		indigo_init_text_item(HOOKS_SAFE_ITEM, AGENT_SCHEDULER_HOOKS_SAFE_ITEM_NAME, "Safe task", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_NIGHT
		NIGHT_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_NIGHT_PROPERTY_NAME, SCHEDULER_GROUP, "Night limit", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 3);
		if (NIGHT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(NIGHT_CIVIL_ITEM, AGENT_SCHEDULER_NIGHT_CIVIL_ITEM_NAME, "Civil (Sun below -6°)", false);
		indigo_init_switch_item(NIGHT_NAUTICAL_ITEM, AGENT_SCHEDULER_NIGHT_NAUTICAL_ITEM_NAME, "Nautical (Sun below -12°)", true);
		indigo_init_switch_item(NIGHT_ASTRONOMICAL_ITEM, AGENT_SCHEDULER_NIGHT_ASTRONOMICAL_ITEM_NAME, "Astronomical (Sun below -18°)", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_STRATEGY
		STRATEGY_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_STRATEGY_PROPERTY_NAME, SCHEDULER_GROUP, "Scheduling strategy", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (STRATEGY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(STRATEGY_COMPACT_ITEM, AGENT_SCHEDULER_STRATEGY_COMPACT_ITEM_NAME, "Compact (start tasks as soon as they can run)", true);
		indigo_init_switch_item(STRATEGY_VISIBILITY_ITEM, AGENT_SCHEDULER_STRATEGY_VISIBILITY_ITEM_NAME, "Best visibility (plan runs nearer their culmination)", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_SAFETY_MISSING
		SAFETY_MISSING_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_SAFETY_MISSING_PROPERTY_NAME, SCHEDULER_GROUP, "Missing safety information", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (SAFETY_MISSING_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(SAFETY_MISSING_SAFE_ITEM, AGENT_SCHEDULER_SAFETY_MISSING_SAFE_ITEM_NAME, "Treat as safe", true);
		indigo_init_switch_item(SAFETY_MISSING_UNSAFE_ITEM, AGENT_SCHEDULER_SAFETY_MISSING_UNSAFE_ITEM_NAME, "Treat as unsafe", false);
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_HISTORY
		HISTORY_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_HISTORY_PROPERTY_NAME, SCHEDULER_GROUP, "Run history", INDIGO_OK_STATE, INDIGO_RO_PERM, 1);
		if (HISTORY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(HISTORY_ENTRIES_ITEM, AGENT_SCHEDULER_HISTORY_ENTRIES_ITEM_NAME, "Entries", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW
		TIMELINE_HISTORY_WINDOW_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW_PROPERTY_NAME, SCHEDULER_GROUP, "Timeline history window", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (TIMELINE_HISTORY_WINDOW_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(TIMELINE_HISTORY_WINDOW_HOURS_ITEM, AGENT_SCHEDULER_TIMELINE_HISTORY_WINDOW_HOURS_ITEM_NAME, "History in the timeline (h, -1 = all)", -1, 8760, 1, 16);
		CLEAR_HISTORY_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_SCHEDULER_CLEAR_HISTORY_PROPERTY_NAME, SCHEDULER_GROUP, "Clear history", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (CLEAR_HISTORY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(CLEAR_HISTORY_ITEM, AGENT_SCHEDULER_CLEAR_HISTORY_CLEAR_ITEM_NAME, "Clear", false);
		// used only by the configuration restore, so it is published empty
		RESTORE_HISTORY_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_RESTORE_HISTORY_PROPERTY_NAME, SCHEDULER_GROUP, "Restore history", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
		if (RESTORE_HISTORY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item_raw(RESTORE_HISTORY_ITEM, AGENT_SCHEDULER_RESTORE_HISTORY_ENTRIES_ITEM_NAME, "Entries", "");
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_PLAN
		PLAN_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_SCHEDULER_PLAN_PROPERTY_NAME, SCHEDULER_GROUP, "Night plan", INDIGO_OK_STATE, MAX_PLAN_ITEMS);
		if (PLAN_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		PLAN_PROPERTY->count = 0;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TIMELINE
		TIMELINE_PROPERTY = indigo_init_light_property(NULL, device->name, AGENT_SCHEDULER_TIMELINE_PROPERTY_NAME, SCHEDULER_GROUP, "Timeline", INDIGO_OK_STATE, MAX_TIMELINE_ITEMS);
		if (TIMELINE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		TIMELINE_PROPERTY->count = 0;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_AGENTS
		AGENTS_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_SCHEDULER_AGENTS_PROPERTY_NAME, AGENTS_GROUP, "Agents", INDIGO_OK_STATE, INDIGO_RW_PERM, ROLE_COUNT);
		if (AGENTS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		for (int role = 0; role < ROLE_COUNT; role++) {
			indigo_init_text_item(AGENTS_PROPERTY->items + role, role_item_names[role], role_item_labels[role], role_defaults[role]);
			INDIGO_COPY_NAME(PRIVATE_DATA->observed.agents[role], role_defaults[role]);
		}
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_<role>_AGENT_LIST
		for (int role = 0; role < ROLE_COUNT; role++) {
			AGENT_LIST_PROPERTY(role) = indigo_init_switch_property(NULL, device->name, role_list_names[role], AGENTS_GROUP, role_list_labels[role], INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, MAX_ROLE_AGENTS + 1);
			if (AGENT_LIST_PROPERTY(role) == NULL) {
				return INDIGO_FAILED;
			}
			AGENT_LIST_PROPERTY(role)->count = 0;
		}
		indigo_init_switch_item(AGENT_LIST_PROPERTY(ROLE_SOLVER)->items, AGENT_SCHEDULER_SOLVER_AGENT_LIST_AUTOMATIC_ITEM_NAME, "Automatic", true);
		AGENT_LIST_PROPERTY(ROLE_SOLVER)->count = 1;
		// -------------------------------------------------------------------------------- AGENT_SCHEDULER_TASK_<n>
		for (int i = 0; i < MAX_TASKS; i++) {
			char name[INDIGO_NAME_SIZE];
			snprintf(name, sizeof(name), AGENT_SCHEDULER_TASK_PROPERTY_NAME, i);
			indigo_property *property = indigo_init_text_property(NULL, device->name, name, TASKS_GROUP, "", INDIGO_OK_STATE, INDIGO_RW_PERM, 1);
			if (property == NULL) {
				return INDIGO_FAILED;
			}
			indigo_init_text_item_raw(property->items, AGENT_SCHEDULER_TASK_TASK_ITEM_NAME, "Task", "");
			PRIVATE_DATA->tasks[i].property = property;
		}
		// --------------------------------------------------------------------------------
		CONNECTION_PROPERTY->hidden = true;
		CONFIG_PROPERTY->hidden = true;
		PROFILE_PROPERTY->hidden = true;
		pthread_mutex_init(&PRIVATE_DATA->observed.mutex, NULL);
		pthread_mutex_init(&PRIVATE_DATA->property_mutex, NULL);
		pthread_mutex_init(&PRIVATE_DATA->command_mutex, NULL);
		PRIVATE_DATA->observed.sequence_state = INDIGO_IDLE_STATE;
		PRIVATE_DATA->observed.safety_light = INDIGO_IDLE_STATE;
		// a result left on the Scripting Agent by an earlier instance never matches a new token
		PRIVATE_DATA->token = (int)(time(NULL) % 100000) * 1000;
		PRIVATE_DATA->current = -1;
		PRIVATE_DATA->estimate_slot = -1;
		PRIVATE_DATA->chain_slot = -1;
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		// the live properties are defined here, before any handler can change them
		indigo_define_property(device, ADD_TASK_PROPERTY, NULL);
		indigo_define_property(device, DELETE_TASK_PROPERTY, NULL);
		indigo_define_property(device, URGENT_TASK_PROPERTY, NULL);
		indigo_define_property(device, TASK_STATE_PROPERTY, NULL);
		indigo_define_property(device, TASK_NAME_PROPERTY, NULL);
		indigo_define_property(device, TASK_COMMAND_PROPERTY, NULL);
		indigo_define_property(device, CONTROL_PROPERTY, NULL);
		indigo_define_property(device, STATE_PROPERTY, NULL);
		indigo_define_property(device, CURRENT_PROPERTY, NULL);
		indigo_define_property(device, SETTINGS_PROPERTY, NULL);
		indigo_define_property(device, DATA_PROPERTY, NULL);
		indigo_define_property(device, DATA_DIR_PROPERTY, NULL);
		indigo_define_property(device, HOOKS_PROPERTY, NULL);
		indigo_define_property(device, NIGHT_PROPERTY, NULL);
		indigo_define_property(device, STRATEGY_PROPERTY, NULL);
		indigo_define_property(device, SAFETY_MISSING_PROPERTY, NULL);
		indigo_define_property(device, HISTORY_PROPERTY, NULL);
		indigo_define_property(device, TIMELINE_HISTORY_WINDOW_PROPERTY, NULL);
		indigo_define_property(device, CLEAR_HISTORY_PROPERTY, NULL);
		indigo_define_property(device, RESTORE_HISTORY_PROPERTY, NULL);
		indigo_define_property(device, PLAN_PROPERTY, NULL);
		indigo_define_property(device, TIMELINE_PROPERTY, NULL);
		indigo_define_property(device, AGENTS_PROPERTY, NULL);
		for (int role = 0; role < ROLE_COUNT; role++) {
			indigo_define_property(device, AGENT_LIST_PROPERTY(role), NULL);
		}
		indigo_execute_handler_in(device, TICK_INTERVAL, tick_handler);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return indigo_device_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

// clients get copies, the handler may change a task text or the task list at the same time
static void define_copy(indigo_device *device, indigo_client *client, indigo_property *property, indigo_property *selector) {
	if (!indigo_property_match(property, selector)) {
		return;
	}
	pthread_mutex_lock(&PRIVATE_DATA->property_mutex);
	indigo_property *copy = indigo_copy_property(NULL, property);
	pthread_mutex_unlock(&PRIVATE_DATA->property_mutex);
	if (client != NULL) {
		indigo_define_property_to_client(device, client, copy, NULL);
	} else {
		indigo_define_property(device, copy, NULL);
	}
	indigo_release_property(copy);
}

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	define_copy(device, client, ADD_TASK_PROPERTY, property);
	define_copy(device, client, DELETE_TASK_PROPERTY, property);
	define_copy(device, client, URGENT_TASK_PROPERTY, property);
	define_copy(device, client, TASK_STATE_PROPERTY, property);
	define_copy(device, client, TASK_NAME_PROPERTY, property);
	define_copy(device, client, TASK_COMMAND_PROPERTY, property);
	define_copy(device, client, CONTROL_PROPERTY, property);
	define_copy(device, client, STATE_PROPERTY, property);
	define_copy(device, client, CURRENT_PROPERTY, property);
	define_copy(device, client, SETTINGS_PROPERTY, property);
	define_copy(device, client, DATA_PROPERTY, property);
	define_copy(device, client, DATA_DIR_PROPERTY, property);
	define_copy(device, client, HOOKS_PROPERTY, property);
	define_copy(device, client, NIGHT_PROPERTY, property);
	define_copy(device, client, STRATEGY_PROPERTY, property);
	define_copy(device, client, SAFETY_MISSING_PROPERTY, property);
	define_copy(device, client, HISTORY_PROPERTY, property);
	define_copy(device, client, TIMELINE_HISTORY_WINDOW_PROPERTY, property);
	define_copy(device, client, CLEAR_HISTORY_PROPERTY, property);
	define_copy(device, client, RESTORE_HISTORY_PROPERTY, property);
	define_copy(device, client, PLAN_PROPERTY, property);
	define_copy(device, client, TIMELINE_PROPERTY, property);
	define_copy(device, client, AGENTS_PROPERTY, property);
	for (int role = 0; role < ROLE_COUNT; role++) {
		define_copy(device, client, AGENT_LIST_PROPERTY(role), property);
	}
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && task->stored) {
			define_copy(device, client, task->property, property);
		}
	}
	return indigo_device_enumerate_properties(device, client, property);
}

// returns the property of the agent the request changes, NULL for other properties
static indigo_property *own_property(indigo_device *device, indigo_property *property) {
	indigo_property *properties[] = { ADD_TASK_PROPERTY, DELETE_TASK_PROPERTY, URGENT_TASK_PROPERTY, TASK_NAME_PROPERTY, TASK_COMMAND_PROPERTY, CONTROL_PROPERTY, SETTINGS_PROPERTY, DATA_PROPERTY, DATA_DIR_PROPERTY, HOOKS_PROPERTY, NIGHT_PROPERTY, STRATEGY_PROPERTY, SAFETY_MISSING_PROPERTY, TIMELINE_HISTORY_WINDOW_PROPERTY, CLEAR_HISTORY_PROPERTY, RESTORE_HISTORY_PROPERTY, AGENTS_PROPERTY, AGENT_LIST_PROPERTY(ROLE_SCRIPTING), AGENT_LIST_PROPERTY(ROLE_IMAGER), AGENT_LIST_PROPERTY(ROLE_MOUNT), AGENT_LIST_PROPERTY(ROLE_GUIDER), AGENT_LIST_PROPERTY(ROLE_AUX), AGENT_LIST_PROPERTY(ROLE_SOLVER) };
	for (int i = 0; i < (int)(sizeof(properties) / sizeof(properties[0])); i++) {
		if (indigo_property_match_changeable(properties[i], property)) {
			return properties[i];
		}
	}
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && task->stored && indigo_property_match_changeable(task->property, property)) {
			return task->property;
		}
	}
	return NULL;
}

static indigo_result agent_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	indigo_property *target = own_property(device, property);
	if (target != NULL) {
		// the request is queued and acknowledged by the handler, which alone changes the properties,
		// so a caller holding another agent's lock never waits for the scheduler
		pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
		if (!PRIVATE_DATA->shutting_down) {
			scheduler_command *command = indigo_safe_malloc(sizeof(scheduler_command));
			command->property = indigo_copy_property(NULL, property);
			command->target = target;
			command->config_reader = client != NULL && !strcmp(client->name, CONFIG_READER);
			command->previous = NULL;
			command->next = PRIVATE_DATA->commands;
			if (command->next != NULL) {
				command->next->previous = command;
			}
			PRIVATE_DATA->commands = command;
			indigo_execute_handler_with_data(device, command_handler, command);
		}
		pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
		return INDIGO_OK;
	}
	return indigo_device_change_property(device, client, property);
}

static indigo_result agent_device_detach(indigo_device *device) {
	assert(device != NULL);
	stop_commands(device);
	// a change made less than SAVE_DELAY before the shutdown is still written
	if (PRIVATE_DATA->save_due > 0) {
		save_config(device);
	}
	indigo_release_property(ADD_TASK_PROPERTY);
	indigo_release_property(DELETE_TASK_PROPERTY);
	indigo_release_property(URGENT_TASK_PROPERTY);
	indigo_release_property(TASK_STATE_PROPERTY);
	indigo_release_property(TASK_NAME_PROPERTY);
	indigo_release_property(TASK_COMMAND_PROPERTY);
	indigo_release_property(CONTROL_PROPERTY);
	indigo_release_property(STATE_PROPERTY);
	indigo_release_property(CURRENT_PROPERTY);
	indigo_release_property(SETTINGS_PROPERTY);
	indigo_release_property(DATA_PROPERTY);
	indigo_release_property(DATA_DIR_PROPERTY);
	indigo_release_property(HOOKS_PROPERTY);
	indigo_release_property(NIGHT_PROPERTY);
	indigo_release_property(STRATEGY_PROPERTY);
	indigo_release_property(SAFETY_MISSING_PROPERTY);
	indigo_release_property(HISTORY_PROPERTY);
	indigo_release_property(TIMELINE_HISTORY_WINDOW_PROPERTY);
	indigo_release_property(CLEAR_HISTORY_PROPERTY);
	indigo_release_property(RESTORE_HISTORY_PROPERTY);
	indigo_release_property(PLAN_PROPERTY);
	indigo_release_property(TIMELINE_PROPERTY);
	indigo_release_property(AGENTS_PROPERTY);
	for (int role = 0; role < ROLE_COUNT; role++) {
		indigo_release_property(AGENT_LIST_PROPERTY(role));
	}
	for (int i = 0; i < MAX_TASKS; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + i;
		if (task->used && task->stored) {
			indigo_delete_property(device, task->property, NULL);
		}
		free(task->text);
		free(task->pending_text);
		indigo_release_property(task->property);
	}
	pthread_mutex_destroy(&PRIVATE_DATA->observed.mutex);
	pthread_mutex_destroy(&PRIVATE_DATA->property_mutex);
	pthread_mutex_destroy(&PRIVATE_DATA->command_mutex);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_device_detach(device);
}

// -------------------------------------------------------------------------------- INDIGO agent client implementation

// the solver is the configured one, otherwise the one Sequencer.js selected for the scheduler; called with the mutex locked
static unsigned agent_busy_bit(scheduler_observed *observed, const char *device_name) {
	if (!strcmp(device_name, observed->agents[ROLE_IMAGER])) {
		return AGENT_IMAGER_BUSY;
	}
	if (!strcmp(device_name, observed->agents[ROLE_MOUNT])) {
		return AGENT_MOUNT_BUSY;
	}
	if (!strcmp(device_name, observed->agents[ROLE_GUIDER])) {
		return AGENT_GUIDER_BUSY;
	}
	if (*observed->agents[ROLE_SOLVER]) {
		return !strcmp(device_name, observed->agents[ROLE_SOLVER]) ? AGENT_SOLVER_BUSY : 0;
	}
	// SEQUENCER_OWNER names the solver as the Scripting Agent knows it, a name without a suffix is on the host of the Scripting Agent
	const char *solver = observed->owner[OWNER_SOLVER];
	if (*solver == 0) {
		return 0;
	}
	char name[INDIGO_NAME_SIZE];
	snprintf(name, sizeof(name), "%s%s", solver, *host_suffix(solver) ? "" : host_suffix(observed->agents[ROLE_SCRIPTING]));
	return !strcmp(device_name, name) ? AGENT_SOLVER_BUSY : 0;
}

// the scripts up to the reported token have run and had their effect; called with the mutex locked
static void end_owner_scripts(scheduler_observed *observed, int token) {
	int count = 0;
	while (count < observed->owner_script_count && observed->owner_script_tokens[count] <= token) {
		count++;
	}
	remove_owner_scripts(observed, count);
}

// the scheduler became the owner: this is the first take not matched yet, the releases recorded before it changed nothing; called with the mutex locked
static void match_owner_take(scheduler_observed *observed) {
	for (int i = 0; i < observed->owner_script_count; i++) {
		if (observed->owner_scripts[i] == 'T') {
			remove_owner_scripts(observed, i + 1);
			return;
		}
	}
}

// the scheduler's ownership ended: takes before the next release changed nothing, as the scheduler already owned the sequencer; that release is the end, without one the sequencer was released by hand or by another script; called with the mutex locked
static void match_owner_release(scheduler_observed *observed) {
	int i = 0;
	while (i < observed->owner_script_count && observed->owner_scripts[i] == 'T') {
		i++;
	}
	if (i < observed->owner_script_count) {
		remove_owner_scripts(observed, i + 1);
	} else {
		observed->manual_releases++;
	}
}

// the agents on the bus are recognised by their INFO; called with the mutex locked
static void add_present_agent(scheduler_observed *observed, const char *name) {
	for (int role = 0; role < ROLE_COUNT; role++) {
		if (!role_matches((agent_role)role, name)) {
			continue;
		}
		for (int i = 0; i < observed->present_count[role]; i++) {
			if (!strcmp(observed->present[role][i], name)) {
				return;
			}
		}
		if (observed->present_count[role] < MAX_ROLE_AGENTS) {
			snprintf(observed->present[role][observed->present_count[role]++], INDIGO_NAME_SIZE, "%s", name);
			observed->agents_generation++;
		} else if (!observed->present_full[role]) {
			observed->present_full[role] = true;
			INDIGO_DRIVER_LOG(DRIVER_NAME, "At most %d %ss are listed, '%s' and further ones are not", MAX_ROLE_AGENTS, role_nouns[role], name);
		}
	}
}

static void remove_present_agent(scheduler_observed *observed, const char *name) {
	for (int role = 0; role < ROLE_COUNT; role++) {
		for (int i = 0; i < observed->present_count[role]; i++) {
			if (!strcmp(observed->present[role][i], name)) {
				memmove(observed->present[role] + i, observed->present[role] + i + 1, (observed->present_count[role] - i - 1) * INDIGO_NAME_SIZE);
				observed->present_count[role]--;
				observed->agents_generation++;
				break;
			}
		}
	}
}

static void observe_property(indigo_property *property) {
	if (agent_device == NULL || !strcmp(property->device, agent_device->name)) {
		return;
	}
	indigo_device *device = agent_device;
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	if (!strcmp(property->name, INFO_PROPERTY_NAME)) {
		add_present_agent(observed, property->device);
	}
	if (!strcmp(property->device, observed->agents[ROLE_SCRIPTING])) {
		if (!strcmp(property->name, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME)) {
			observed->scripting_present = true;
		} else if (!strcmp(property->name, "SEQUENCE_STATE")) {
			observed->sequencer_present = true;
			if (property->state == INDIGO_BUSY_STATE && observed->sequence_state != INDIGO_BUSY_STATE) {
				observed->busy_events++;
				observed->failure_message[0] = 0;
			} else if (property->state != INDIGO_BUSY_STATE && observed->sequence_state == INDIGO_BUSY_STATE) {
				observed->finish_events++;
				observed->finish_state = property->state;
				INDIGO_COPY_VALUE(observed->finish_message, property->state == INDIGO_ALERT_STATE ? observed->failure_message : "");
			}
			observed->sequence_state = property->state;
		} else if (!strcmp(property->name, "SEQUENCE_FAILURE")) {
			indigo_item *item = indigo_get_item(property, "MESSAGE");
			if (item) {
				INDIGO_COPY_VALUE(observed->failure_message, indigo_get_text_item_value(item));
			}
		} else if (!strcmp(property->name, SCHEDULER_RESULT_PROPERTY)) {
			indigo_item *token = indigo_get_item(property, "TOKEN");
			indigo_item *result = indigo_get_item(property, "RESULT");
			indigo_item *result_message = indigo_get_item(property, "MESSAGE");
			if (token && result) {
				int value = atoi(indigo_get_text_item_value(token));
				bool ok = !strcmp(indigo_get_text_item_value(result), "ok");
				// every script, also a task or an estimate, runs after the scripts sent before it
				end_owner_scripts(observed, value);
				const char *text = result_message ? indigo_get_text_item_value(result_message) : "";
				if (value == observed->run_token) {
					observed->run_received = true;
					observed->run_ok = ok;
					INDIGO_COPY_VALUE(observed->run_message, text);
				} else if (value == observed->estimate_token) {
					observed->estimate_received = true;
					observed->estimate_ok = ok;
					INDIGO_COPY_VALUE(observed->estimate_message, text);
				}
			}
		} else if (!strcmp(property->name, SCHEDULER_ESTIMATE_PROPERTY)) {
			static const char *names[] = { "SUPPORTED", "EXPOSURE", "FRAMES", "OPERATIONS", "WAITS", "UNKNOWN" };
			indigo_item *token = indigo_get_item(property, "TOKEN");
			if (token && (int)token->number.value == observed->estimate_token) {
				for (int i = 0; i < 6; i++) {
					indigo_item *item = indigo_get_item(property, names[i]);
					observed->estimate_values[i] = item ? item->number.value : 0;
				}
				observed->estimate_counts = true;
			}
		} else if (!strcmp(property->name, MERIDIAN_FLIP_PROPERTY)) {
			indigo_item *enabled_item = indigo_get_item(property, "ENABLED");
			indigo_item *offset_item = indigo_get_item(property, "OFFSET");
			if (enabled_item && offset_item) {
				bool enabled = enabled_item->number.value > 0.5;
				double offset = offset_item->number.value;
				offset = offset < -2 ? -2 : (offset > 2 ? 2 : offset);
				if (enabled != observed->flip_enabled || offset != observed->flip_offset) {
					observed->flip_enabled = enabled;
					observed->flip_offset = offset;
					observed->flip_generation++;
				}
			}
		} else if (!strcmp(property->name, SEQUENCER_OWNER_PROPERTY)) {
			char values[OWNER_COUNT][INDIGO_NAME_SIZE];
			for (int i = 0; i < OWNER_COUNT; i++) {
				indigo_item *item = indigo_get_item(property, owner_item_names[i]);
				INDIGO_COPY_NAME(values[i], item ? indigo_get_text_item_value(item) : "");
			}
			bool was_ours = !strcmp(observed->owner[OWNER_NAME], device->name);
			if (!was_ours && !strcmp(values[OWNER_NAME], device->name)) {
				match_owner_take(observed);
			} else if (was_ours && *values[OWNER_NAME] == 0) {
				match_owner_release(observed);
			}
			// another solver starts with its own Busy update
			if (strcmp(values[OWNER_SOLVER], observed->owner[OWNER_SOLVER])) {
				observed->agents_busy &= ~AGENT_SOLVER_BUSY;
			}
			memcpy(observed->owner, values, sizeof(values));
			observed->owner_defined = true;
		}
	} else if (!strcmp(property->device, observed->agents[ROLE_AUX]) && !strcmp(property->name, AUX_SAFETY_PROPERTY)) {
		// only the light of the SAFE item counts, not the property state
		indigo_item *item = property->type == INDIGO_LIGHT_VECTOR ? indigo_get_item(property, AUX_SAFETY_SAFE_ITEM) : NULL;
		observed->safety_defined = true;
		observed->safety_light = item ? item->light.value : INDIGO_IDLE_STATE;
		if (observed->safety_light == INDIGO_OK_STATE || observed->safety_light == INDIGO_ALERT_STATE) {
			observed->safety_seen = true;
		}
		if (observed->safety_light == INDIGO_ALERT_STATE) {
			observed->safety_alerts++;
		}
	} else if (!strcmp(property->device, observed->agents[ROLE_MOUNT]) && !strcmp(property->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME)) {
		indigo_item *latitude = indigo_get_item(property, GEOGRAPHIC_COORDINATES_LATITUDE_ITEM_NAME);
		indigo_item *longitude = indigo_get_item(property, GEOGRAPHIC_COORDINATES_LONGITUDE_ITEM_NAME);
		indigo_item *elevation = indigo_get_item(property, GEOGRAPHIC_COORDINATES_ELEVATION_ITEM_NAME);
		if (latitude && longitude) {
			observed->latitude = latitude->number.value;
			observed->longitude = longitude->number.value;
			observed->elevation = elevation ? elevation->number.value : 0;
			observed->site_known = true;
		}
	}
	if (!strcmp(property->device, observed->agents[ROLE_IMAGER]) && !strcmp(property->name, CCD_LOCAL_MODE_PROPERTY_NAME)) {
		indigo_item *dir = indigo_get_item(property, CCD_LOCAL_MODE_DIR_ITEM_NAME);
		indigo_item *object = indigo_get_item(property, CCD_LOCAL_MODE_OBJECT_ITEM_NAME);
		if (dir && object) {
			INDIGO_COPY_VALUE(observed->imager_dir, indigo_get_text_item_value(dir));
			INDIGO_COPY_VALUE(observed->imager_object, indigo_get_text_item_value(object));
			observed->imager_known = true;
		}
	}
	if (!strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
		unsigned bit = agent_busy_bit(observed, property->device);
		if (property->state == INDIGO_BUSY_STATE) {
			observed->agents_busy |= bit;
		} else {
			observed->agents_busy &= ~bit;
		}
	}
	pthread_mutex_unlock(&observed->mutex);
}

static indigo_result agent_client_attach(indigo_client *client) {
	assert(client != NULL);
	indigo_property all_properties;
	memset(&all_properties, 0, sizeof(all_properties));
	indigo_enumerate_properties(client, &all_properties);
	return INDIGO_OK;
}

static indigo_result agent_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	observe_property(property);
	return INDIGO_OK;
}

static indigo_result agent_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	observe_property(property);
	return INDIGO_OK;
}

static indigo_result agent_delete_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (agent_device == NULL || !strcmp(property->device, agent_device->name)) {
		return INDIGO_OK;
	}
	indigo_device *scheduler = agent_device;
	scheduler_observed *observed = &((scheduler_private_data *)scheduler->private_data)->observed;
	pthread_mutex_lock(&observed->mutex);
	if (*property->name == 0 || !strcmp(property->name, INFO_PROPERTY_NAME)) {
		remove_present_agent(observed, property->device);
	}
	if (!strcmp(property->device, observed->agents[ROLE_SCRIPTING])) {
		if (*property->name == 0 || !strcmp(property->name, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME)) {
			observed->scripting_present = false;
			observed->sequencer_present = false;
		} else if (!strcmp(property->name, "SEQUENCE_STATE")) {
			observed->sequencer_present = false;
		}
		// a restart of the Scripting Agent loses the owner and the releases on their way
		if (*property->name == 0 || !strcmp(property->name, AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME) || !strcmp(property->name, SEQUENCER_OWNER_PROPERTY)) {
			if (*observed->owner[OWNER_SOLVER]) {
				observed->agents_busy &= ~AGENT_SOLVER_BUSY;
			}
			observed->owner_defined = false;
			memset(observed->owner, 0, sizeof(observed->owner));
			observed->owner_script_count = 0;
		}
		// the plan then assumes no meridian flip
		if ((*property->name == 0 || !strcmp(property->name, MERIDIAN_FLIP_PROPERTY)) && observed->flip_enabled) {
			observed->flip_enabled = false;
			observed->flip_generation++;
		}
	} else if (!strcmp(property->device, observed->agents[ROLE_MOUNT]) && (*property->name == 0 || !strcmp(property->name, GEOGRAPHIC_COORDINATES_PROPERTY_NAME))) {
		observed->site_known = false;
	} else if (!strcmp(property->device, observed->agents[ROLE_AUX]) && (*property->name == 0 || !strcmp(property->name, AUX_SAFETY_PROPERTY))) {
		observed->safety_defined = false;
		observed->safety_light = INDIGO_IDLE_STATE;
	}
	if (!strcmp(property->device, observed->agents[ROLE_IMAGER]) && (*property->name == 0 || !strcmp(property->name, CCD_LOCAL_MODE_PROPERTY_NAME))) {
		observed->imager_known = false;
	}
	if (*property->name == 0 || !strcmp(property->name, AGENT_START_PROCESS_PROPERTY_NAME)) {
		observed->agents_busy &= ~agent_busy_bit(observed, property->device);
	}
	pthread_mutex_unlock(&observed->mutex);
	return INDIGO_OK;
}

static indigo_result agent_client_detach(indigo_client *client) {
	assert(client != NULL);
	return INDIGO_OK;
}

// -------------------------------------------------------------------------------- Initialization

static scheduler_private_data *private_data = NULL;

indigo_result indigo_agent_scheduler(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device agent_device_template = INDIGO_DEVICE_INITIALIZER(SCHEDULER_AGENT_NAME, agent_device_attach, agent_enumerate_properties, agent_change_property, NULL, agent_device_detach);
	static indigo_client agent_client_template = { SCHEDULER_AGENT_NAME, false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL, agent_client_attach, agent_define_property, agent_update_property, agent_delete_property, NULL, agent_client_detach };
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;
	SET_DRIVER_INFO(info, SCHEDULER_AGENT_NAME, __FUNCTION__, DRIVER_VERSION, false, last_action);
	if (action == last_action) {
		return INDIGO_OK;
	}
	switch (action) {
		case INDIGO_DRIVER_INIT:
			last_action = action;
			private_data = indigo_safe_malloc(sizeof(scheduler_private_data));
			agent_device = indigo_safe_malloc_copy(sizeof(indigo_device), &agent_device_template);
			agent_device->private_data = private_data;
			indigo_attach_device(agent_device);
			agent_client = indigo_safe_malloc_copy(sizeof(indigo_client), &agent_client_template);
			agent_client->client_context = agent_device->device_context;
			indigo_attach_client(agent_client);
			break;
		case INDIGO_DRIVER_SHUTDOWN:
			last_action = action;
			// the handlers use the client, so they stop before it is detached; the sequencer is released while the client can still send
			if (agent_device != NULL) {
				stop_commands(agent_device);
				release_owner(agent_device);
			}
			if (agent_client != NULL) {
				indigo_detach_client(agent_client);
				free(agent_client);
				agent_client = NULL;
			}
			if (agent_device != NULL) {
				indigo_device *device = agent_device;
				agent_device = NULL;
				indigo_detach_device(device);
				free(device);
			}
			if (private_data != NULL) {
				free(private_data);
				private_data = NULL;
			}
			break;
		case INDIGO_DRIVER_INFO:
			break;
	}
	return INDIGO_OK;
}
