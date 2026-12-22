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

/** INDIGO Scheduler agent scripting protocol: the scripts sent to the Scripting Agent and the reading of an estimate
 \file indigo_agent_scheduler_script.c
 */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <indigo/indigo_names.h>
#include <indigo/indigo_align.h>
#include <indigo/indigocat/indigocat_orbit.h>

#include "indigo_agent_scheduler_script.h"
#include "indigo_agent_scheduler_task.h"

// -------------------------------------------------------------------------------- Names

const char *estimate_value_names[ESTIMATE_VALUE_COUNT] = { "SUPPORTED", "EXPOSURE", "FRAMES", "OPERATIONS", "WAITS", "UNKNOWN", AGENT_SCHEDULER_OPERATION_DURATIONS_FOCUS_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_PRECISE_GOTO_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_SLEW_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_SYNC_CENTER_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_PARK_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_HOME_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_DOME_SLEW_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_DOME_PARK_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_DOME_OPEN_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_DOME_CLOSE_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_CALIBRATE_GUIDING_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_COOLER_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_FILTER_CHANGE_ITEM_NAME, AGENT_SCHEDULER_OPERATION_DURATIONS_ROTATOR_GOTO_ITEM_NAME };

// the labels of the slow step counts of SCHEDULER_ESTIMATE, in the order of estimate_value from ESTIMATE_SLOW_FIRST
static const char *estimate_slow_labels[ESTIMATE_SLOW_COUNT] = { "Focus", "Precise goto", "Slew", "Sync and center", "Park", "Home", "Dome slew", "Dome park", "Dome open", "Dome close", "Guiding calibration", "Cooler", "Filter change", "Rotator goto" };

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

// the " @ host" suffix of a device name, empty for a local one
const char *host_suffix(const char *name) {
	const char *at = strstr(name, " @ ");
	return at ? at : "";
}

// the name of an agent as the Scripting Agent knows it: the suffix of the Scripting Agent's own host is stripped, other names stay as they are
void scripting_view(const char *scripting, const char *name, char *result) {
	const char *suffix = host_suffix(scripting);
	const char *own = host_suffix(name);
	int length = *suffix && !strcmp(own, suffix) ? (int)(own - name) : (int)strlen(name);
	snprintf(result, INDIGO_NAME_SIZE, "%.*s", length, name);
}

// -------------------------------------------------------------------------------- Scripts

// the scripts are read by people too, the Scripting Agent shows and logs them: every block is indented with tabs, long calls are split over lines
// and the task body and the task defaults keep their own lines

// a script under construction, its text grows as lines are added
typedef struct {
	char *text;
	size_t length;
	size_t size;
} script_text;

static const char script_tabs[] = "\t\t\t\t\t\t\t\t\t\t\t\t\t\t\t\t";

static void script_init(script_text *script) {
	script->size = 4096;
	script->text = indigo_safe_malloc(script->size);
	script->length = 0;
	script->text[0] = 0;
}

static void script_vappend(script_text *script, const char *format, va_list args) {
	va_list copy;
	va_copy(copy, args);
	int needed = vsnprintf(NULL, 0, format, copy);
	va_end(copy);
	if (needed <= 0) {
		return;
	}
	if (script->length + needed + 1 > script->size) {
		while (script->length + needed + 1 > script->size) {
			script->size *= 2;
		}
		script->text = indigo_safe_realloc(script->text, script->size);
	}
	vsnprintf(script->text + script->length, script->size - script->length, format, args);
	script->length += needed;
}

static void script_append(script_text *script, const char *format, ...) {
	va_list args;
	va_start(args, format);
	script_vappend(script, format, args);
	va_end(args);
}

// a line of the script: depth tabs, the formatted text and a line feed
static void script_line(script_text *script, int depth, const char *format, ...) {
	script_append(script, "%.*s", depth, script_tabs);
	va_list args;
	va_start(args, format);
	script_vappend(script, format, args);
	va_end(args);
	script_append(script, "\n");
}

// a text evaluated in a function that gets scheduler_task: one string literal per line of the text, joined with +, so that the text reads as it was written;
// eval() keeps a syntax error of the text an error of this evaluation, which the surrounding try reports
static void script_eval(script_text *script, int depth, const char *text, const char *argument) {
	script_line(script, depth, "(function(scheduler_task) {");
	script_line(script, depth + 1, "eval(");
	if (*text == 0) {
		script_line(script, depth + 2, "\"\"");
	}
	for (const char *line = text; *line;) {
		const char *end = strchr(line, '\n');
		size_t length = end ? (size_t)(end - line) + 1 : strlen(line);
		char *piece = indigo_safe_malloc(length + 1);
		memcpy(piece, line, length);
		piece[length] = 0;
		char *literal = json_string(piece);
		line += length;
		script_line(script, depth + 2, "%s%s", literal, *line ? " +" : "");
		free(literal);
		free(piece);
	}
	script_line(script, depth + 1, ");");
	script_line(script, depth, "})(%s);", argument);
}

// a definition of SCHEDULER_RESULT under the token; result and message are JavaScript expressions, state the property state as an expression
static void script_result(script_text *script, int depth, const char *scripting, int token, const char *result, const char *message, const char *state) {
	script_line(script, depth, "indigo_define_text_property(%s, \"%s\", \"%s\", \"Scheduler result\",", scripting, SCHEDULER_RESULT_PROPERTY, SCHEDULER_GROUP);
	script_line(script, depth + 1, "{ TOKEN: \"%d\", RESULT: %s, MESSAGE: %s },", token, result, message);
	script_line(script, depth + 1, "{ TOKEN: { label: \"Token\" }, RESULT: { label: \"Result\" }, MESSAGE: { label: \"Message\" } },");
	script_line(script, depth + 1, "%s, \"RO\");", state);
}

// scheduler_report(result, message), the result of the script under its token
static void script_report(script_text *script, int depth, const char *scripting, int token) {
	script_line(script, depth, "var scheduler_report = function(result, message) {");
	script_result(script, depth + 1, scripting, token, "result", "message", "result == \"ok\" ? \"Ok\" : \"Alert\"");
	script_line(script, depth, "};");
}

// the name of the Scripting Agent as a JSON string literal under its local name, the name the script defines its properties under
static char *scripting_literal(const char *scripting_agent) {
	char view[INDIGO_NAME_SIZE];
	scripting_view(scripting_agent, scripting_agent, view);
	return json_string(view);
}

bool scheduler_orbit_script_target(const scheduler_header *header, time_t now, bool site_known, double latitude, double longitude, double elevation, scheduler_script_task *task) {
	indigocat_observer_s site = { latitude, longitude, elevation };
	indigocat_orbit_position_s position;
	indigocat_orbit_motion(&header->orbit, UT2JD(now), site_known ? &site : NULL, &position);
	task->has_target = true;
	task->ra = position.ra / 15.0;
	task->dec = position.dec;
	task->has_motion = true;
	task->rate_unit = "h";
	// the range of MOUNT_TRACK_RATE_OFFSET, reached only by an object grazing the Earth
	double limit = SCHEDULER_MAX_MOTION_RATE * 3600.0;
	task->ra_rate = fmax(-limit, fmin(limit, position.ra_rate));
	task->dec_rate = fmax(-limit, fmin(limit, position.dec_rate));
	return task->ra_rate != position.ra_rate || task->dec_rate != position.dec_rate;
}

// the script that runs a task or, in estimation mode, only builds its sequence, without the task defaults, and reports the counts of estimate()
char *wrapper_script(const char *scripting_agent, const scheduler_script_task *task, int token, bool estimate) {
	char *scripting = scripting_literal(scripting_agent);
	// an estimate is made without the task defaults: the steps they allow take no estimated time
	const char *defaults = estimate ? NULL : task->defaults;
	char *name = json_string(task->name);
	char target[256] = "";
	if (task->has_target) {
		snprintf(target, sizeof(target), " ra: %.8f, dec: %.8f,", task->ra, task->dec);
	}
	// the rates and the unit of @motion as the header writes them, for set_object_motion(scheduler_task.ra_rate, scheduler_task.dec_rate, scheduler_task.rate_unit)
	if (task->has_motion) {
		size_t length = strlen(target);
		snprintf(target + length, sizeof(target) - length, " ra_rate: %.12g, dec_rate: %.12g, rate_unit: \"%s\",", task->ra_rate, task->dec_rate, task->rate_unit);
	}
	script_text script;
	script_init(&script);
	script_line(&script, 0, "(function() {");
	script_line(&script, 1, "var scheduler_task = { name: %s,%s run: %d, token: %d%s };", name, target, task->run, token, estimate ? ", estimate: true" : "");
	script_report(&script, 1, scripting, token);
	script_line(&script, 1, "try {");
	if (!estimate) {
		// a run checks the sequencer in the same evaluation as its body, so no other script comes in between
		script_line(&script, 2, "// a sequence that runs already refuses the run, the task is not evaluated");
		script_line(&script, 2, "if (typeof indigo_sequencer === \"undefined\" || indigo_sequencer == null) {");
		script_line(&script, 3, "throw \"Sequencer.js is not loaded\";");
		script_line(&script, 2, "}");
		script_line(&script, 2, "if (indigo_sequencer.sequence != null) {");
		script_line(&script, 3, "scheduler_report(\"%s\", \"another sequence is running\");", SCHEDULER_RESULT_BUSY);
		script_line(&script, 3, "return;");
		script_line(&script, 2, "}");
	} else {
		// a Sequencer.js without estimate().slow counts its slow steps in operations, its slow counts are 0
		script_line(&script, 2, "// an estimate: start() reports the counts of the sequence instead of starting it");
		script_line(&script, 2, "var scheduler_start = Sequence.prototype.start;");
		script_line(&script, 2, "Sequence.prototype.start = function() {");
		script_line(&script, 3, "var e = typeof this.estimate == \"function\" ? this.estimate() : null;");
		script_line(&script, 3, "var s = e && e.slow ? e.slow : {};");
		script_line(&script, 3, "indigo_define_number_property(%s, \"%s\", \"%s\", \"Scheduler estimate\", {", scripting, SCHEDULER_ESTIMATE_PROPERTY, SCHEDULER_GROUP);
		script_line(&script, 4, "TOKEN: %d,", token);
		script_line(&script, 4, "SUPPORTED: e ? 1 : 0,");
		script_line(&script, 4, "EXPOSURE: e ? e.exposure : 0,");
		script_line(&script, 4, "FRAMES: e ? e.frames : 0,");
		script_line(&script, 4, "OPERATIONS: e ? e.operations : 0,");
		script_line(&script, 4, "WAITS: e ? e.waits : 0,");
		script_line(&script, 4, "UNKNOWN: e && e.unknown ? 1 : 0,");
		for (int i = ESTIMATE_SLOW_FIRST; i < ESTIMATE_VALUE_COUNT; i++) {
			script_line(&script, 4, "%s: s.%s || 0%s", estimate_value_names[i], estimate_value_names[i], i + 1 < ESTIMATE_VALUE_COUNT ? "," : "");
		}
		script_line(&script, 3, "}, {");
		script_line(&script, 4, "TOKEN: { label: \"Token\", format: \"%%g\", min: 0, max: 1e12, step: 1 },");
		script_line(&script, 4, "SUPPORTED: { label: \"Supported\", format: \"%%g\", min: 0, max: 1, step: 1 },");
		script_line(&script, 4, "EXPOSURE: { label: \"Exposure (s)\", format: \"%%g\", min: 0, max: 1e9, step: 1 },");
		script_line(&script, 4, "FRAMES: { label: \"Frames\", format: \"%%g\", min: 0, max: 1e9, step: 1 },");
		script_line(&script, 4, "OPERATIONS: { label: \"Operations\", format: \"%%g\", min: 0, max: 1e9, step: 1 },");
		script_line(&script, 4, "WAITS: { label: \"Waits (s)\", format: \"%%g\", min: 0, max: 1e9, step: 1 },");
		script_line(&script, 4, "UNKNOWN: { label: \"Unknown\", format: \"%%g\", min: 0, max: 1, step: 1 },");
		for (int i = ESTIMATE_SLOW_FIRST; i < ESTIMATE_VALUE_COUNT; i++) {
			script_line(&script, 4, "%s: { label: \"%s\", format: \"%%g\", min: 0, max: 1e9, step: 1 }%s", estimate_value_names[i], estimate_slow_labels[i - ESTIMATE_SLOW_FIRST], i + 1 < ESTIMATE_VALUE_COUNT ? "," : "");
		}
		script_line(&script, 3, "}, \"Ok\", \"RO\");");
		script_line(&script, 2, "};");
	}
	// the start() the merge patch replaces is taken before the inner try, so that its finally restores it
	if (defaults != NULL) {
		script_line(&script, 2, "var scheduler_unsupported = false;");
		script_line(&script, 2, "var scheduler_start_merge = Sequence.prototype.start;");
	}
	// the inner try restores start() after the task: the merge patch of a run with defaults or the estimate patch; a run without defaults has nothing to restore
	bool restore = defaults != NULL || estimate;
	int depth = restore ? 3 : 2;
	if (restore) {
		script_line(&script, 2, "try {");
	}
	if (defaults != NULL) {
		script_line(&script, 3, "// the task defaults: start() captures their sequence, then the start() of the task puts it in front of its own steps");
		script_line(&script, 3, "var scheduler_defaults = null;");
		script_line(&script, 3, "if (typeof Sequence.prototype.prepend_defaults == \"function\") {");
		script_line(&script, 4, "var scheduler_start_saved = Sequence.prototype.start;");
		script_line(&script, 4, "Sequence.prototype.start = function() { scheduler_defaults = this; };");
		script_line(&script, 4, "try {");
		script_eval(&script, 5, defaults, "scheduler_task");
		script_line(&script, 4, "} finally {");
		script_line(&script, 5, "Sequence.prototype.start = scheduler_start_saved;");
		script_line(&script, 4, "}");
		script_line(&script, 4, "if (scheduler_defaults == null) {");
		script_line(&script, 5, "throw \"the defaults did not build a sequence\";");
		script_line(&script, 4, "}");
		script_line(&script, 4, "Sequence.prototype.start = function() {");
		script_line(&script, 5, "this.prepend_defaults(scheduler_defaults);");
		script_line(&script, 5, "return scheduler_start_merge.apply(this, arguments);");
		script_line(&script, 4, "};");
		script_line(&script, 3, "} else {");
		script_line(&script, 4, "scheduler_unsupported = true;");
		script_line(&script, 3, "}");
	}
	script_line(&script, depth, "// the task");
	script_eval(&script, depth, task->text, "scheduler_task");
	if (restore) {
		script_line(&script, 2, "} finally {");
		script_line(&script, 3, "Sequence.prototype.start = %s;", defaults != NULL ? "scheduler_start_merge" : "scheduler_start");
		script_line(&script, 2, "}");
	}
	// the ok result of a run confirms that the task started its own sequence
	if (!estimate) {
		script_line(&script, 2, "if (indigo_sequencer.sequence == null) {");
		script_line(&script, 3, "throw \"the task did not start a sequence\";");
		script_line(&script, 2, "}");
	}
	script_line(&script, 2, "scheduler_report(\"ok\", %s);", defaults != NULL ? "scheduler_unsupported ? \"" SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED "\" : \"\"" : "\"\"");
	script_line(&script, 1, "} catch (error) {");
	script_line(&script, 2, "scheduler_report(\"error\", String(error));");
	script_line(&script, 1, "}");
	script_line(&script, 0, "})();");
	free(name);
	free(scripting);
	return script.text;
}

// the validation of the task defaults: the sequence they build, captured instead of started, must be accepted by check_defaults(); a Sequencer.js without the defaults says so in an ok result
char *defaults_script(const char *scripting_agent, const char *name, const char *text, int token) {
	char *scripting = scripting_literal(scripting_agent);
	char *json_name = json_string(name);
	size_t size = strlen(json_name) + 64;
	char *argument = indigo_safe_malloc(size);
	snprintf(argument, size, "{ name: %s, run: 0, token: %d, estimate: true }", json_name, token);
	script_text script;
	script_init(&script);
	script_line(&script, 0, "(function() {");
	script_report(&script, 1, scripting, token);
	script_line(&script, 1, "try {");
	script_line(&script, 2, "if (typeof Sequence === \"undefined\" || typeof Sequence.prototype.prepend_defaults != \"function\") {");
	script_line(&script, 3, "scheduler_report(\"ok\", \"%s\");", SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED);
	script_line(&script, 3, "return;");
	script_line(&script, 2, "}");
	script_line(&script, 2, "// the task defaults: start() captures their sequence instead of starting it");
	script_line(&script, 2, "var scheduler_defaults = null;");
	script_line(&script, 2, "var scheduler_start_saved = Sequence.prototype.start;");
	script_line(&script, 2, "Sequence.prototype.start = function() { scheduler_defaults = this; };");
	script_line(&script, 2, "try {");
	script_eval(&script, 3, text, argument);
	script_line(&script, 2, "} finally {");
	script_line(&script, 3, "Sequence.prototype.start = scheduler_start_saved;");
	script_line(&script, 2, "}");
	script_line(&script, 2, "if (scheduler_defaults == null) {");
	script_line(&script, 3, "throw \"the defaults did not build a sequence\";");
	script_line(&script, 2, "}");
	script_line(&script, 2, "var scheduler_reason = scheduler_defaults.check_defaults();");
	script_line(&script, 2, "if (scheduler_reason != null) {");
	script_line(&script, 3, "throw scheduler_reason;");
	script_line(&script, 2, "}");
	script_line(&script, 2, "scheduler_report(\"ok\", \"\");");
	script_line(&script, 1, "} catch (error) {");
	script_line(&script, 2, "scheduler_report(\"error\", String(error));");
	script_line(&script, 1, "}");
	script_line(&script, 0, "})();");
	free(argument);
	free(json_name);
	free(scripting);
	return script.text;
}

// the report follows the effect of an ownership script on SEQUENCER_OWNER, both are published by the Scripting Agent in this order
static void owner_report(script_text *script, const char *scripting_agent, int token) {
	char *scripting = scripting_literal(scripting_agent);
	script_result(script, 0, scripting, token, "\"ok\"", "\"\"", "\"Ok\"");
	free(scripting);
}

// a Scripting Agent with an older Sequencer.js ignores the take and the release
char *take_script(const char *scripting_agent, const char *name, const char *imager, const char *mount, const char *guider, const char *solver, int token) {
	char *json_name = json_string(name);
	const char *agents[] = { imager, mount, guider, solver };
	char *names[4];
	for (int i = 0; i < 4; i++) {
		char view[INDIGO_NAME_SIZE];
		scripting_view(scripting_agent, agents[i], view);
		names[i] = json_string(view);
	}
	script_text script;
	script_init(&script);
	script_line(&script, 0, "if (typeof indigo_sequencer_take == \"function\") {");
	script_line(&script, 1, "indigo_sequencer_take({ name: %s, imager: %s, mount: %s, guider: %s, solver: %s });", json_name, names[0], names[1], names[2], names[3]);
	script_line(&script, 0, "}");
	owner_report(&script, scripting_agent, token);
	for (int i = 0; i < 4; i++) {
		free(names[i]);
	}
	free(json_name);
	return script.text;
}

char *release_script(const char *scripting_agent, const char *name, int token) {
	char *json_name = json_string(name);
	script_text script;
	script_init(&script);
	script_line(&script, 0, "if (typeof indigo_sequencer_release == \"function\") {");
	script_line(&script, 1, "indigo_sequencer_release(%s);", json_name);
	script_line(&script, 0, "}");
	owner_report(&script, scripting_agent, token);
	free(json_name);
	return script.text;
}

// the library embedded in the Scripting Agent, evaluated in global scope as if its text were sent; an older Scripting Agent without it reports an error under the token
char *load_script(const char *scripting_agent, int token) {
	char *scripting = scripting_literal(scripting_agent);
	script_text script;
	script_init(&script);
	script_line(&script, 0, "if (typeof indigo_sequencer_source === \"string\") {");
	script_line(&script, 1, "(0, eval)(indigo_sequencer_source);");
	script_line(&script, 0, "} else {");
	script_result(&script, 1, scripting, token, "\"error\"", "\"no embedded Sequencer library\"", "\"Alert\"");
	script_line(&script, 0, "}");
	free(scripting);
	return script.text;
}

// -------------------------------------------------------------------------------- Estimates

estimate_outcome estimate_result(bool received, bool ok, bool counted, const double values[ESTIMATE_VALUE_COUNT], double frame_overhead, double operation_overhead, const double durations[ESTIMATE_SLOW_COUNT], int *duration) {
	if (received && !ok) {
		// the body cannot run
		return ESTIMATE_SCRIPT_ERROR;
	}
	double estimate = values[ESTIMATE_EXPOSURE] + values[ESTIMATE_FRAMES] * frame_overhead + values[ESTIMATE_OPERATIONS] * operation_overhead + values[ESTIMATE_WAITS];
	for (int i = 0; i < ESTIMATE_SLOW_COUNT; i++) {
		estimate += values[ESTIMATE_SLOW_FIRST + i] * durations[i];
	}
	if (received && counted && values[ESTIMATE_SUPPORTED] > 0 && values[ESTIMATE_UNKNOWN] == 0 && isfinite(estimate)) {
		*duration = (int)(estimate < 0 ? 0 : estimate > MAX_DURATION ? MAX_DURATION : estimate);
		return ESTIMATE_DURATION;
	}
	return ESTIMATE_NONE;
}
