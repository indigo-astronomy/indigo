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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <indigo/indigo_names.h>

#include "indigo_agent_scheduler_script.h"
#include "indigo_agent_scheduler_task.h"

// the size of the buffer of a take, release or load script, the longer text is cut
#define OWNER_SCRIPT_SIZE				8192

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

// the script that runs a task or, in estimation mode, only builds its sequence and reports the counts of estimate()
char *wrapper_script(const char *scripting_agent, const scheduler_script_task *task, int token, bool estimate) {
	char view[INDIGO_NAME_SIZE];
	// the script defines its properties under the local name of the Scripting Agent, a JSON string literal like every name sent in a script
	scripting_view(scripting_agent, scripting_agent, view);
	char *scripting = json_string(view);
	char *body = json_string(task->text);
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
	char report[2048];
	snprintf(report, sizeof(report), "var scheduler_report = function(result, message) { indigo_define_text_property(%s, \"%s\", \"%s\", \"Scheduler result\", { TOKEN: \"%d\", RESULT: result, MESSAGE: message }, { TOKEN: { label: \"Token\" }, RESULT: { label: \"Result\" }, MESSAGE: { label: \"Message\" }}, result == \"ok\" ? \"Ok\" : \"Alert\", \"RO\"); };\n", scripting, SCHEDULER_RESULT_PROPERTY, SCHEDULER_GROUP, token);
	char counts[8192] = "";
	char restore[128] = "";
	// a run checks the sequencer in the same evaluation as its body, so no other script comes in between: a sequence that runs already refuses the run without evaluating the body, and the ok result confirms that the body started its own sequence
	const char *refuse = "";
	const char *confirm = "";
	if (!estimate) {
		refuse = "if (typeof indigo_sequencer === \"undefined\" || indigo_sequencer == null) {\nthrow \"Sequencer.js is not loaded\";\n}\nif (indigo_sequencer.sequence != null) {\nscheduler_report(\"" SCHEDULER_RESULT_BUSY "\", \"another sequence is running\");\nreturn;\n}\n";
		confirm = "if (indigo_sequencer.sequence == null) {\nthrow \"the task did not start a sequence\";\n}\n";
	} else {
		// a Sequencer.js without estimate().slow counts its slow steps in operations, its slow counts are 0
		char slow_values[1024] = "", slow_items[2048] = "";
		for (int i = ESTIMATE_SLOW_FIRST; i < ESTIMATE_VALUE_COUNT; i++) {
			size_t length = strlen(slow_values);
			snprintf(slow_values + length, sizeof(slow_values) - length, ", %s: s.%s || 0", estimate_value_names[i], estimate_value_names[i]);
			length = strlen(slow_items);
			snprintf(slow_items + length, sizeof(slow_items) - length, ", %s: { label: \"%s\", format: \"%%g\", min: 0, max: 1e9, step: 1 }", estimate_value_names[i], estimate_slow_labels[i - ESTIMATE_SLOW_FIRST]);
		}
		snprintf(counts, sizeof(counts), "var scheduler_start = Sequence.prototype.start;\nSequence.prototype.start = function() { var e = typeof this.estimate == \"function\" ? this.estimate() : null; var s = e && e.slow ? e.slow : {}; indigo_define_number_property(%s, \"%s\", \"%s\", \"Scheduler estimate\", { TOKEN: %d, SUPPORTED: e ? 1 : 0, EXPOSURE: e ? e.exposure : 0, FRAMES: e ? e.frames : 0, OPERATIONS: e ? e.operations : 0, WAITS: e ? e.waits : 0, UNKNOWN: e && e.unknown ? 1 : 0%s }, { TOKEN: { label: \"Token\", format: \"%%g\", min: 0, max: 1e12, step: 1 }, SUPPORTED: { label: \"Supported\", format: \"%%g\", min: 0, max: 1, step: 1 }, EXPOSURE: { label: \"Exposure (s)\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, FRAMES: { label: \"Frames\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, OPERATIONS: { label: \"Operations\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, WAITS: { label: \"Waits (s)\", format: \"%%g\", min: 0, max: 1e9, step: 1 }, UNKNOWN: { label: \"Unknown\", format: \"%%g\", min: 0, max: 1, step: 1 }%s}, \"Ok\", \"RO\"); };\n", scripting, SCHEDULER_ESTIMATE_PROPERTY, SCHEDULER_GROUP, token, slow_values, slow_items);
		strcpy(restore, "Sequence.prototype.start = scheduler_start;\n");
	}
	// the task defaults, after the refusal and the estimate patch: evaluated with start() capturing their sequence, then the body's start() merges them in front of its own steps; the merge patch wraps the estimate patch and is restored first
	char *defaults = NULL;
	const char *merge_restore = "";
	const char *defaults_prologue = "";
	const char *ok_message = "\"\"";
	if (task->defaults != NULL) {
		char *text = json_string(task->defaults);
		const char *defaults_format =
			"var scheduler_defaults = null;\n"
			"if (typeof Sequence.prototype.prepend_defaults == \"function\") {\n"
			"var scheduler_start_saved = Sequence.prototype.start;\n"
			"Sequence.prototype.start = function() { scheduler_defaults = this; };\n"
			"try {\n"
			"(function(scheduler_task) { eval(%s); })(scheduler_task);\n"
			"} finally {\n"
			"Sequence.prototype.start = scheduler_start_saved;\n"
			"}\n"
			"if (scheduler_defaults == null) {\n"
			"throw \"the defaults did not build a sequence\";\n"
			"}\n"
			"Sequence.prototype.start = function() { this.prepend_defaults(scheduler_defaults); return scheduler_start_merge.apply(this, arguments); };\n"
			"} else {\n"
			"scheduler_unsupported = true;\n"
			"}\n";
		size_t length = strlen(defaults_format) + strlen(text) + 1;
		defaults = indigo_safe_malloc(length);
		snprintf(defaults, length, defaults_format, text);
		free(text);
		// taken before the inner try, so that its finally restores the start() the merge patch replaces, the estimate patch in estimation mode
		defaults_prologue = "var scheduler_unsupported = false;\nvar scheduler_start_merge = Sequence.prototype.start;\n";
		merge_restore = "Sequence.prototype.start = scheduler_start_merge;\n";
		ok_message = "scheduler_unsupported ? \"" SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED "\" : \"\"";
	}
	const char *format =
		"(function() {\n"
		"var scheduler_task = { name: %s,%s run: %d, token: %d%s };\n"
		"%s"
		"try {\n"
		"%s"
		"%s"
		"%s"
		"try {\n"
		"%s"
		"(function(scheduler_task) { eval(%s); })(scheduler_task);\n"
		"} finally {\n"
		"%s"
		"%s"
		"}\n"
		"%s"
		"scheduler_report(\"ok\", %s);\n"
		"} catch (error) {\n"
		"scheduler_report(\"error\", String(error));\n"
		"}\n"
		"})();\n";
	size_t size = strlen(format) + strlen(body) + strlen(name) + strlen(target) + strlen(report) + strlen(counts) + strlen(restore) + strlen(refuse) + strlen(confirm) + (defaults ? strlen(defaults) : 0) + strlen(merge_restore) + strlen(defaults_prologue) + strlen(ok_message) + 256;
	char *script = indigo_safe_malloc(size);
	snprintf(script, size, format, name, target, task->run, token, estimate ? ", estimate: true" : "", report, refuse, counts, defaults_prologue, defaults ? defaults : "", body, merge_restore, restore, confirm, ok_message);
	free(defaults);
	free(body);
	free(name);
	free(scripting);
	return script;
}

// the validation of the task defaults: the sequence they build, captured instead of started, must be accepted by check_defaults(); a Sequencer.js without the defaults says so in an ok result
char *defaults_script(const char *scripting_agent, const char *name, const char *text, int token) {
	char view[INDIGO_NAME_SIZE];
	scripting_view(scripting_agent, scripting_agent, view);
	char *scripting = json_string(view);
	char *json_text = json_string(text);
	char *json_name = json_string(name);
	const char *format =
		"(function() {\n"
		"var scheduler_report = function(result, message) { indigo_define_text_property(%s, \"%s\", \"%s\", \"Scheduler result\", { TOKEN: \"%d\", RESULT: result, MESSAGE: message }, { TOKEN: { label: \"Token\" }, RESULT: { label: \"Result\" }, MESSAGE: { label: \"Message\" }}, result == \"ok\" ? \"Ok\" : \"Alert\", \"RO\"); };\n"
		"try {\n"
		"if (typeof Sequence === \"undefined\" || typeof Sequence.prototype.prepend_defaults != \"function\") {\n"
		"scheduler_report(\"ok\", \"" SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED "\");\n"
		"return;\n"
		"}\n"
		"var scheduler_defaults = null;\n"
		"var scheduler_start_saved = Sequence.prototype.start;\n"
		"Sequence.prototype.start = function() { scheduler_defaults = this; };\n"
		"try {\n"
		"(function(scheduler_task) { eval(%s); })({ name: %s, run: 0, token: %d, estimate: true });\n"
		"} finally {\n"
		"Sequence.prototype.start = scheduler_start_saved;\n"
		"}\n"
		"if (scheduler_defaults == null) {\n"
		"throw \"the defaults did not build a sequence\";\n"
		"}\n"
		"var scheduler_reason = scheduler_defaults.check_defaults();\n"
		"if (scheduler_reason != null) {\n"
		"throw scheduler_reason;\n"
		"}\n"
		"scheduler_report(\"ok\", \"\");\n"
		"} catch (error) {\n"
		"scheduler_report(\"error\", String(error));\n"
		"}\n"
		"})();\n";
	size_t size = strlen(format) + strlen(scripting) + strlen(json_text) + strlen(json_name) + 256;
	char *script = indigo_safe_malloc(size);
	snprintf(script, size, format, scripting, SCHEDULER_RESULT_PROPERTY, SCHEDULER_GROUP, token, json_text, json_name, token);
	free(json_name);
	free(json_text);
	free(scripting);
	return script;
}

// the report follows the effect of an ownership script on SEQUENCER_OWNER, both are published by the Scripting Agent in this order
static void owner_report(const char *scripting_agent, int token, char *report, size_t size) {
	char view[INDIGO_NAME_SIZE];
	scripting_view(scripting_agent, scripting_agent, view);
	char *scripting = json_string(view);
	snprintf(report, size, " indigo_define_text_property(%s, \"%s\", \"%s\", \"Scheduler result\", { TOKEN: \"%d\", RESULT: \"ok\", MESSAGE: \"\" }, { TOKEN: { label: \"Token\" }, RESULT: { label: \"Result\" }, MESSAGE: { label: \"Message\" }}, \"Ok\", \"RO\");", scripting, SCHEDULER_RESULT_PROPERTY, SCHEDULER_GROUP, token);
	free(scripting);
}

// a Scripting Agent with an older Sequencer.js ignores the take and the release
char *take_script(const char *scripting_agent, const char *name, const char *imager, const char *mount, const char *guider, const char *solver, int token) {
	char report[1024];
	owner_report(scripting_agent, token, report, sizeof(report));
	char *json_name = json_string(name);
	const char *agents[] = { imager, mount, guider, solver };
	char *names[4];
	for (int i = 0; i < 4; i++) {
		char view[INDIGO_NAME_SIZE];
		scripting_view(scripting_agent, agents[i], view);
		names[i] = json_string(view);
	}
	char *script = indigo_safe_malloc(OWNER_SCRIPT_SIZE);
	snprintf(script, OWNER_SCRIPT_SIZE, "if (typeof indigo_sequencer_take == \"function\") { indigo_sequencer_take({ name: %s, imager: %s, mount: %s, guider: %s, solver: %s }); }%s", json_name, names[0], names[1], names[2], names[3], report);
	for (int i = 0; i < 4; i++) {
		free(names[i]);
	}
	free(json_name);
	return script;
}

char *release_script(const char *scripting_agent, const char *name, int token) {
	char report[1024];
	owner_report(scripting_agent, token, report, sizeof(report));
	char *json_name = json_string(name);
	char *script = indigo_safe_malloc(OWNER_SCRIPT_SIZE);
	snprintf(script, OWNER_SCRIPT_SIZE, "if (typeof indigo_sequencer_release == \"function\") { indigo_sequencer_release(%s); }%s", json_name, report);
	free(json_name);
	return script;
}

// the library embedded in the Scripting Agent, evaluated in global scope as if its text were sent; an older Scripting Agent without it reports an error under the token
char *load_script(const char *scripting_agent, int token) {
	char view[INDIGO_NAME_SIZE];
	scripting_view(scripting_agent, scripting_agent, view);
	char *scripting = json_string(view);
	char *script = indigo_safe_malloc(OWNER_SCRIPT_SIZE);
	snprintf(script, OWNER_SCRIPT_SIZE, "if (typeof indigo_sequencer_source === \"string\") {\n\t(0, eval)(indigo_sequencer_source);\n} else {\n\tindigo_define_text_property(%s, \"%s\", \"%s\", \"Scheduler result\", { TOKEN: \"%d\", RESULT: \"error\", MESSAGE: \"no embedded Sequencer library\" }, { TOKEN: { label: \"Token\" }, RESULT: { label: \"Result\" }, MESSAGE: { label: \"Message\" }}, \"Alert\", \"RO\");\n}\n", scripting, SCHEDULER_RESULT_PROPERTY, SCHEDULER_GROUP, token);
	free(scripting);
	return script;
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
