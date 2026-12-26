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

/** INDIGO Planner agent, scripting protocol, estimation and executor record transitions
 \file indigo_agent_planner_exec.c
 */

// This module has no bus dependency. It builds the scripts the agent sends to the Scripting Agent (2.5, 2.6, 7.11), turns
// the answers of estimates into durations (6.6) and applies the executor's record transitions and outcome rules to the
// task model (7.3-7.5, 11.3). The agent's queue sends the scripts, observes AGENT_PLANNER_DISPATCH, SEQUENCE_STATE and the
// other remote properties, and calls these functions; it also owns the decision loop.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#include <indigo/indigo_bus.h>

#include "indigo_agent_planner_internal.h"
#include "indigo_agent_planner.h"

const char *planner_slow_names[PLANNER_SLOW_COUNT] = { AGENT_PLANNER_OPERATION_DURATIONS_FOCUS_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_PRECISE_GOTO_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_SLEW_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_SYNC_CENTER_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_PARK_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_HOME_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_DOME_SLEW_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_DOME_PARK_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_DOME_OPEN_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_DOME_CLOSE_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_CALIBRATE_GUIDING_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_COOLER_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_FILTER_CHANGE_ITEM_NAME, AGENT_PLANNER_OPERATION_DURATIONS_ROTATOR_GOTO_ITEM_NAME };

// -------------------------------------------------------------------------------- Clock

time_t (*planner_test_clock)(void) = NULL;

time_t planner_time(void) {
	return planner_test_clock != NULL ? planner_test_clock() : time(NULL);
}

// -------------------------------------------------------------------------------- Text

typedef struct {
	char *data;
	size_t length, allocated;
} script_text;

static void text_reserve(script_text *text, size_t length) {
	if (text->length + length + 1 > text->allocated) {
		size_t allocated = text->allocated ? text->allocated : 1024;
		while (text->length + length + 1 > allocated) {
			allocated *= 2;
		}
		text->data = indigo_safe_realloc(text->data, allocated);
		text->allocated = allocated;
	}
}

static void text_append(script_text *text, const char *format, ...) {
	va_list args;
	va_start(args, format);
	int length = vsnprintf(NULL, 0, format, args);
	va_end(args);
	if (length <= 0) {
		return;
	}
	text_reserve(text, (size_t)length);
	va_start(args, format);
	vsnprintf(text->data + text->length, (size_t)length + 1, format, args);
	va_end(args);
	text->length += (size_t)length;
}

static void text_append_json(script_text *text, const char *value) {
	text_reserve(text, 2);
	text->data[text->length++] = '"';
	for (const unsigned char *p = (const unsigned char *)value; *p; p++) {
		unsigned char c = *p;
		if (c == '"' || c == '\\') {
			text_append(text, "\\%c", c);
		} else if (c == '\n') {
			text_append(text, "\\n");
		} else if (c == '\r') {
			text_append(text, "\\r");
		} else if (c == '\t') {
			text_append(text, "\\t");
		} else if (c < 0x20 || c == 0x7f) {
			text_append(text, "\\u%04x", c);
		} else if (c == 0xe2 && p[1] == 0x80 && (p[2] == 0xa8 || p[2] == 0xa9)) {
			// U+2028 and U+2029 end a line in an ECMAScript 5 string literal, so they are escaped as well.
			text_append(text, "\\u%04x", p[2] == 0xa8 ? 0x2028 : 0x2029);
			p += 2;
		} else {
			text_reserve(text, 1);
			text->data[text->length++] = (char)c;
		}
	}
	text_reserve(text, 1);
	text->data[text->length++] = '"';
	text->data[text->length] = 0;
}

// A JSON string literal, which is also a valid JavaScript string literal: a quote, a backslash or a line break in a name
// or a body cannot break the script (7.11).
char *planner_script_json(const char *text) {
	script_text result = { 0 };
	text_append_json(&result, text);
	return result.data;
}

// -------------------------------------------------------------------------------- Scripts (2.5, 2.6)

static void append_running(script_text *text) {
	text_append(text, "\tvar running = typeof indigo_sequencer !== \"undefined\" && indigo_sequencer != null && indigo_sequencer.sequence != null;\n");
}

// Defines AGENT_PLANNER_DISPATCH on the first answer and updates it afterwards. The property outlives library reloads and
// planner restarts; a global flag of the interpreter tells whether it was defined, so the cached property of the
// Scripting Agent is updated rather than defined again (2.6). RUN names the run whose sequence is the one the sequencer runs
// now, whatever this answer is for: an estimate answered during a run replaces TOKEN, and a restarted planner still finds its
// run (planner_dispatch_runs()). A confirmed run keeps its token with its sequence, so a later sequence isn't taken for it.
static void append_dispatch(script_text *text, const char *owner) {
	text_append(text, "\tvar current = typeof indigo_sequencer !== \"undefined\" && indigo_sequencer != null ? indigo_sequencer.sequence : null;\n");
	text_append(text, "\tif (kind == \"run\" && result == \"\") { indigo_planner_run = { token: token, sequence: current }; }\n");
	text_append(text, "\tvar run = current != null && typeof indigo_planner_run !== \"undefined\" && indigo_planner_run.sequence === current ? indigo_planner_run.token : \"\";\n");
	text_append(text, "\tvar items = { OWNER: ");
	text_append_json(text, owner);
	text_append(text, ", TOKEN: token, RUN: run, KIND: kind, RESULT: result, WARNING: warning, EXPOSURE: counts != null ? String(counts.exposure) : \"\", FRAMES: counts != null ? String(counts.frames) : \"\", OPERATIONS: counts != null ? String(counts.operations) : \"\", WAITS: counts != null ? String(counts.waits) : \"\", UNKNOWN: counts != null ? (counts.unknown ? \"true\" : \"false\") : \"\", SUPPORTED: supported };\n");
	// the counts of the slow steps; a library whose estimate() has no slow object counts them in OPERATIONS and gives 0 here
	text_append(text, "\tvar slow = counts != null && counts.slow != null ? counts.slow : {};\n");
	script_text labels = { 0 };
	for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
		text_append(text, "\titems.%s = counts != null ? String(slow.%s || 0) : \"\";\n", planner_slow_names[i], planner_slow_names[i]);
		text_append(&labels, ", %s: { label: \"%s\" }", planner_slow_names[i], planner_slow_names[i]);
	}
	text_append(text, "\tif (typeof indigo_planner_dispatch_defined === \"undefined\") {\n");
	text_append(text, "\t\tindigo_define_text_property(\"%s\", \"%s\", \"Planner\", \"Planner dispatch\", items, { OWNER: { label: \"Owner\" }, TOKEN: { label: \"Token\" }, RUN: { label: \"Running execution\" }, KIND: { label: \"Kind\" }, RESULT: { label: \"Result\" }, WARNING: { label: \"Warning\" }, EXPOSURE: { label: \"Exposure (s)\" }, FRAMES: { label: \"Frames\" }, OPERATIONS: { label: \"Operations\" }, WAITS: { label: \"Waits (s)\" }, UNKNOWN: { label: \"Unknown length\" }, SUPPORTED: { label: \"Estimate supported\" }%s }, \"Ok\", \"RO\");\n", PLANNER_SCRIPTING_DEVICE_NAME, PLANNER_DISPATCH_PROPERTY_NAME, labels.data);
	free(labels.data);
	text_append(text, "\t\tindigo_planner_dispatch_defined = true;\n");
	text_append(text, "\t} else {\n");
	text_append(text, "\t\tindigo_update_text_property(\"%s\", \"%s\", items, \"Ok\");\n", PLANNER_SCRIPTING_DEVICE_NAME, PLANNER_DISPATCH_PROPERTY_NAME);
	text_append(text, "\t}\n");
}

// Evaluates the text of the task defaults in the variable setup with start() capturing their sequence instead of starting
// it, and checks the sequence. The result is empty for usable defaults.
static void append_defaults(script_text *text) {
	text_append(text, "\t\t\tSequence.prototype.start = function() { defaults = this; };\n");
	text_append(text, "\t\t\ttry { (0, eval)(setup); result = defaults == null ? \"the defaults did not build a sequence\" : defaults.check_defaults() || \"\"; } catch (error) { result = \"script error: \" + error; }\n");
	text_append(text, "\t\t\tSequence.prototype.start = start;\n");
}

// The dispatch wrapper of 2.6 for the record index, or the estimate wrapper for index -1. It loads the embedded library
// into an idle sequencer, defines planner_task (7.11) and evaluates the body in global scope; in estimation mode
// Sequence.prototype.start() only takes the counts of estimate(). planner_task is a global, not a variable of the
// wrapper's function as in the sketch of 2.6, because the indirect eval of the body does not see the function's variables.
// An estimate may run while a sequence of the planner runs and reads planner_task in its steps, so the estimate wrapper
// restores the previous value when it ends, also after a throw.
// A run with the text of the task defaults builds their sequence first, and the start() of the body puts its steps in front
// of its own; the text is checked again, because the validation may have failed for lack of an answer. An estimate of a hook
// is the validation of its body as task defaults (11.3 of DESIGN.md); estimates of the other tasks never get the defaults.
// position is that of planner_sky_position() for the time of the call, NULL for none.
char *planner_script_run(const planner_task *task, int index, const char *owner, const char *token, const char *defaults, const planner_position *position) {
	bool estimate = index < 0;
	bool validation = estimate && task->kind == PLANNER_HOOK;
	script_text text = { 0 };
	text_append(&text, "(function() {\n");
	// The body is evaluated in global scope, so planner_task is a global of the interpreter.
	text_append(&text, "\tvar planner_global = (0, eval)(\"this\");\n");
	if (estimate) {
		text_append(&text, "\tvar planner_had = Object.prototype.hasOwnProperty.call(planner_global, \"planner_task\"), planner_saved = planner_global.planner_task;\n");
	}
	text_append(&text, "\tplanner_global.planner_task = { task: ");
	text_append_json(&text, task->uuid);
	text_append(&text, ", execution: ");
	text_append_json(&text, estimate ? "" : task->execution[index].uuid);
	text_append(&text, ", name: ");
	text_append_json(&text, *task->name ? task->name : task->uuid);
	if (position != NULL && position->valid) {
		text_append(&text, ", ra: %.10g, dec: %.10g", position->ra, position->dec);
		if (position->has_rates) {
			text_append(&text, ", ra_rate: %.10g, dec_rate: %.10g, rate_unit: ", position->ra_rate, position->dec_rate);
			text_append_json(&text, position->rate_unit);
		}
	}
	text_append(&text, ", run: %d, estimate: %s };\n", estimate ? task->execution_count + 1 : index + 1, estimate ? "true" : "false");
	text_append(&text, "\tvar token = ");
	text_append_json(&text, token);
	text_append(&text, ", kind = \"%s\", result = \"\", warning = \"\", counts = null, supported = \"\";\n", estimate ? "estimate" : "run");
	append_running(&text);
	if (estimate) {
		text_append(&text, "\ttry {\n");
	}
	text_append(&text, "\tif (typeof indigo_sequencer_source !== \"string\") {\n");
	text_append(&text, "\t\tresult = \"%s\";\n", PLANNER_RESULT_NO_LIBRARY);
	text_append(&text, "\t} else if (running && %s) {\n", estimate ? "false" : "true");
	text_append(&text, "\t\tresult = \"%s\";\n", PLANNER_RESULT_ANOTHER_SEQUENCE);
	text_append(&text, "\t} else {\n");
	text_append(&text, "\t\tif (!running) {\n");
	text_append(&text, "\t\t\t(0, eval)(indigo_sequencer_source);\n");
	text_append(&text, "\t\t}\n");
	text_append(&text, "\t\tvar body = ");
	text_append_json(&text, task->body);
	text_append(&text, ";\n");
	if (validation) {
		text_append(&text, "\t\tsupported = typeof Sequence === \"function\" && typeof Sequence.prototype.prepend_defaults === \"function\" ? \"true\" : \"false\";\n");
		text_append(&text, "\t\tif (supported == \"true\") {\n");
		text_append(&text, "\t\t\tvar start = Sequence.prototype.start, defaults = null, setup = body;\n");
		append_defaults(&text);
		text_append(&text, "\t\t}\n");
	} else if (estimate) {
		text_append(&text, "\t\tsupported = typeof Sequence === \"function\" && typeof Sequence.prototype.estimate === \"function\" ? \"true\" : \"false\";\n");
		text_append(&text, "\t\tvar start = Sequence.prototype.start, started = false;\n");
		text_append(&text, "\t\tSequence.prototype.start = function() { started = true; counts = typeof this.estimate === \"function\" ? this.estimate() : null; };\n");
		text_append(&text, "\t\ttry { (0, eval)(body); } catch (error) { result = \"%s\" + error; }\n", PLANNER_RESULT_SCRIPT_ERROR);
		text_append(&text, "\t\tSequence.prototype.start = start;\n");
		text_append(&text, "\t\tif (result == \"\" && !started) { result = \"%s\"; }\n", PLANNER_RESULT_NO_SEQUENCE);
	} else if (defaults != NULL) {
		text_append(&text, "\t\tvar start = Sequence.prototype.start, defaults = null, invalid = \"\", setup = ");
		text_append_json(&text, defaults);
		text_append(&text, ";\n");
		text_append(&text, "\t\tif (typeof Sequence.prototype.prepend_defaults === \"function\") {\n");
		append_defaults(&text);
		text_append(&text, "\t\t\tif (result != \"\") { invalid = \"%s\" + result.replace(/\\s+/g, \" \"); defaults = null; result = \"\"; }\n", PLANNER_WARNING_DEFAULTS_INVALID);
		text_append(&text, "\t\t} else {\n");
		text_append(&text, "\t\t\twarning = \"%sthe Sequencer library of the Scripting Agent does not support them, the task runs without them\";\n", PLANNER_RESULT_DEFAULTS);
		text_append(&text, "\t\t}\n");
		text_append(&text, "\t\tif (defaults != null) { Sequence.prototype.start = function() { this.prepend_defaults(defaults); return start.apply(this, arguments); }; }\n");
		text_append(&text, "\t\ttry { (0, eval)(body); } catch (error) { warning = \"%s\" + error; }\n", PLANNER_RESULT_SCRIPT_ERROR);
		text_append(&text, "\t\tSequence.prototype.start = start;\n");
		text_append(&text, "\t\tif (indigo_sequencer.sequence == null) { result = warning.indexOf(\"%s\") == 0 ? warning : \"%s\"; warning = \"\"; }\n", PLANNER_RESULT_SCRIPT_ERROR, PLANNER_RESULT_NO_SEQUENCE);
		text_append(&text, "\t\tif (invalid != \"\") { warning = invalid + (warning != \"\" ? \"\\n\" + warning : \"\"); }\n");
	} else {
		text_append(&text, "\t\ttry { (0, eval)(body); } catch (error) { warning = \"%s\" + error; }\n", PLANNER_RESULT_SCRIPT_ERROR);
		text_append(&text, "\t\tif (indigo_sequencer.sequence == null) { result = warning != \"\" ? warning : \"%s\"; warning = \"\"; }\n", PLANNER_RESULT_NO_SEQUENCE);
	}
	text_append(&text, "\t}\n");
	if (estimate) {
		text_append(&text, "\t} finally {\n");
		text_append(&text, "\t\tif (planner_had) { planner_global.planner_task = planner_saved; } else { delete planner_global.planner_task; }\n");
		text_append(&text, "\t}\n");
	}
	append_dispatch(&text, owner);
	text_append(&text, "})();\n");
	return text.data;
}

// The prepare script of 2.5: in one evaluation it checks the embedded library and that no sequence runs, loads the
// library, refuses another owner and takes the sequencer.
char *planner_script_prepare(const char *owner, const char *token, const char *imager, const char *mount, const char *guider, const char *solver) {
	script_text text = { 0 };
	text_append(&text, "(function() {\n");
	text_append(&text, "\tvar owner = ");
	text_append_json(&text, owner);
	text_append(&text, ", token = ");
	text_append_json(&text, token);
	text_append(&text, ", kind = \"prepare\", result = \"\", warning = \"\", counts = null, supported = \"\";\n");
	append_running(&text);
	text_append(&text, "\tif (typeof indigo_sequencer_source !== \"string\") {\n");
	text_append(&text, "\t\tresult = \"%s\";\n", PLANNER_RESULT_NO_LIBRARY);
	text_append(&text, "\t} else if (running) {\n");
	text_append(&text, "\t\tresult = \"%s\";\n", PLANNER_RESULT_ANOTHER_SEQUENCE);
	text_append(&text, "\t} else {\n");
	text_append(&text, "\t\t(0, eval)(indigo_sequencer_source);\n");
	text_append(&text, "\t\tif (indigo_sequencer_owner != null && indigo_sequencer_owner.name != owner) {\n");
	text_append(&text, "\t\t\tresult = \"%s\" + indigo_sequencer_owner.name;\n", PLANNER_RESULT_OWNED_BY);
	text_append(&text, "\t\t} else {\n");
	text_append(&text, "\t\t\tindigo_sequencer_take({ name: owner, imager: ");
	text_append_json(&text, imager);
	text_append(&text, ", mount: ");
	text_append_json(&text, mount);
	text_append(&text, ", guider: ");
	text_append_json(&text, guider);
	text_append(&text, ", solver: ");
	text_append_json(&text, solver);
	text_append(&text, " });\n");
	text_append(&text, "\t\t}\n");
	text_append(&text, "\t}\n");
	append_dispatch(&text, owner);
	text_append(&text, "})();\n");
	return text.data;
}

// Sets the track rate offset of the Mount Agent to 0. The check and the change are one evaluation, so nothing is sent while
// a sequence runs or another client owns the sequencer. A mount with an offset in RA only gets no DEC item.
char *planner_script_clear_offset(const char *owner, const char *mount, bool has_dec) {
	script_text text = { 0 };
	text_append(&text, "(function() {\n");
	text_append(&text, "\tif (typeof indigo_sequencer !== \"undefined\" && indigo_sequencer != null && indigo_sequencer.sequence == null && typeof indigo_sequencer_owner !== \"undefined\" && (indigo_sequencer_owner == null || indigo_sequencer_owner.name == ");
	text_append_json(&text, owner);
	text_append(&text, ")) {\n");
	text_append(&text, "\t\tindigo_change_number_property(");
	text_append_json(&text, mount);
	text_append(&text, ", \"MOUNT_TRACK_RATE_OFFSET\", ");
	text_append(&text, has_dec ? "{ RA: 0, DEC: 0 }" : "{ RA: 0 }");
	text_append(&text, ");\n");
	text_append(&text, "\t}\n");
	text_append(&text, "})();\n");
	return text.data;
}

// The release of 2.5.4; it releases only an ownership of this planner and does nothing without the library.
char *planner_script_release(const char *owner) {
	script_text text = { 0 };
	text_append(&text, "if (typeof indigo_sequencer_release === \"function\") { indigo_sequencer_release(");
	text_append_json(&text, owner);
	text_append(&text, "); }\n");
	return text.data;
}

void planner_dispatch_set(planner_dispatch *dispatch, const char *item, const char *value) {
	static const struct {
		const char *name;
		size_t offset, size;
	} fields[] = {
		{ "OWNER", offsetof(planner_dispatch, owner), sizeof(((planner_dispatch *)0)->owner) },
		{ "TOKEN", offsetof(planner_dispatch, token), sizeof(((planner_dispatch *)0)->token) },
		{ "RUN", offsetof(planner_dispatch, run), sizeof(((planner_dispatch *)0)->run) },
		{ "KIND", offsetof(planner_dispatch, kind), sizeof(((planner_dispatch *)0)->kind) },
		{ "RESULT", offsetof(planner_dispatch, result), sizeof(((planner_dispatch *)0)->result) },
		{ "WARNING", offsetof(planner_dispatch, warning), sizeof(((planner_dispatch *)0)->warning) },
		{ "EXPOSURE", offsetof(planner_dispatch, exposure), sizeof(((planner_dispatch *)0)->exposure) },
		{ "FRAMES", offsetof(planner_dispatch, frames), sizeof(((planner_dispatch *)0)->frames) },
		{ "OPERATIONS", offsetof(planner_dispatch, operations), sizeof(((planner_dispatch *)0)->operations) },
		{ "WAITS", offsetof(planner_dispatch, waits), sizeof(((planner_dispatch *)0)->waits) },
		{ "UNKNOWN", offsetof(planner_dispatch, unknown), sizeof(((planner_dispatch *)0)->unknown) },
		{ "SUPPORTED", offsetof(planner_dispatch, supported), sizeof(((planner_dispatch *)0)->supported) }
	};
	for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		if (!strcmp(fields[i].name, item)) {
			planner_copy_value((char *)dispatch + fields[i].offset, fields[i].size, value);
			return;
		}
	}
	for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
		if (!strcmp(planner_slow_names[i], item)) {
			planner_copy_value(dispatch->slow[i], sizeof(dispatch->slow[i]), value);
			return;
		}
	}
}

// 11.3: the marker names the execution uuid of owner as the run of the current sequence. A property an earlier version of the
// planner defined has no RUN; there the last answer has to be that of the run.
bool planner_dispatch_runs(const planner_dispatch *dispatch, const char *owner, const char *uuid) {
	return !strcmp(dispatch->run, uuid) || (!strcmp(dispatch->owner, owner) && !strcmp(dispatch->token, uuid) && !*dispatch->result);
}

// -------------------------------------------------------------------------------- Estimation (6.6)

// An ordinary or urgent task needs an estimate when none of its current body exists. A failure of the environment is
// not retried by this rule; it is retried when a Scripting Agent appears (planner_estimate_retry_environment()). The
// estimate of a hook is the validation of its body as task defaults, so only a hook that declares them needs one.
bool planner_estimate_needed(const planner_task *task) {
	if (task->kind == PLANNER_HOOK && !planner_defaults_declared(task)) {
		return false;
	}
	if (task->estimate_state == PLANNER_ESTIMATE_NONE) {
		return true;
	}
	return task->estimate_body != task->body_hash;
}

void planner_estimate_token(const planner_task *task, char *token, size_t size) {
	snprintf(token, size, "%s%s:%08x", PLANNER_TOKEN_ESTIMATE, task->uuid, task->body_hash);
}

static double count_value(const char *text) {
	char *end = NULL;
	double value = strtod(text, &end);
	return end != text && isfinite(value) && value > 0 ? value : 0;
}

// The duration of a known estimate from its counts, the current overheads and operation durations: exposure + frames ×
// FRAME_OVERHEAD + Σ count × duration of each slow step type + operations × OPERATION_OVERHEAD + waits, at least one
// second. It is computed again whenever an overhead or an operation duration changes, so only the counts are kept.
// Returns whether the duration changed.
bool planner_estimate_overheads(planner_task *task, double frame_overhead, double operation_overhead, const double durations[PLANNER_SLOW_COUNT]) {
	if (task->estimate_state != PLANNER_ESTIMATE_KNOWN) {
		return false;
	}
	double duration = task->estimate_exposure + task->estimate_frames * frame_overhead + task->estimate_operations * operation_overhead + task->estimate_waits;
	for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
		duration += task->estimate_slow[i] * durations[i];
	}
	duration = duration < 1 ? 1 : round(duration);
	bool changed = duration != task->estimate;
	task->estimate = duration;
	return changed;
}

// The answer of an estimate of the current body: its counts, and the duration they give with the current overheads.
planner_estimate_result planner_estimate_apply(planner_task *task, const planner_dispatch *dispatch, double frame_overhead, double operation_overhead, const double durations[PLANNER_SLOW_COUNT]) {
	task->estimate_body = task->body_hash;
	task->estimate = 0;
	if (!strcmp(dispatch->result, PLANNER_RESULT_NO_LIBRARY)) {
		task->estimate_state = PLANNER_ESTIMATE_FAILED;
		planner_copy_text(task->estimate_message, "the Scripting Agent has no embedded Sequencer library");
		return PLANNER_ESTIMATED_ENVIRONMENT;
	}
	if (*dispatch->result) {
		const char *message = dispatch->result;
		size_t prefix = strlen(PLANNER_RESULT_SCRIPT_ERROR);
		if (!strncmp(message, PLANNER_RESULT_SCRIPT_ERROR, prefix)) {
			message += prefix;
		}
		task->estimate_state = PLANNER_ESTIMATE_SCRIPT_ERROR;
		planner_copy_text(task->estimate_message, message);
		return PLANNER_ESTIMATED_SCRIPT_ERROR;
	}
	if (strcmp(dispatch->supported, "true")) {
		task->estimate_state = PLANNER_ESTIMATE_FAILED;
		planner_copy_text(task->estimate_message, task->kind == PLANNER_HOOK ? "the Sequencer library of the Scripting Agent does not support task defaults" : "the loaded Sequencer library has no estimate()");
		return PLANNER_ESTIMATED_ENVIRONMENT;
	}
	if (!strcmp(dispatch->unknown, "true")) {
		task->estimate_state = PLANNER_ESTIMATE_UNKNOWN;
		planner_copy_text(task->estimate_message, "the body has steps of unknown length");
		return PLANNER_ESTIMATED_UNKNOWN;
	}
	task->estimate_exposure = count_value(dispatch->exposure);
	task->estimate_frames = count_value(dispatch->frames);
	task->estimate_operations = count_value(dispatch->operations);
	task->estimate_waits = count_value(dispatch->waits);
	// a library without per-type counts leaves the slow items empty: its slow steps are in OPERATIONS
	for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
		task->estimate_slow[i] = count_value(dispatch->slow[i]);
	}
	task->estimate_state = PLANNER_ESTIMATE_KNOWN;
	task->estimate_message[0] = 0;
	planner_estimate_overheads(task, frame_overhead, operation_overhead, durations);
	return PLANNER_ESTIMATED;
}

// An estimate that failed because of the environment, for example without an answer (6.6); not persisted.
void planner_estimate_fail(planner_task *task, const char *reason) {
	task->estimate_body = task->body_hash;
	task->estimate = 0;
	task->estimate_state = PLANNER_ESTIMATE_FAILED;
	planner_copy_text(task->estimate_message, reason);
}

// A Scripting Agent appeared: the estimates that failed because of the environment are requested again.
int planner_estimate_retry_environment(planner_store *store) {
	int count = 0;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		if (task->estimate_state == PLANNER_ESTIMATE_FAILED) {
			task->estimate_state = PLANNER_ESTIMATE_NONE;
			task->estimate_message[0] = 0;
			count++;
		}
	}
	return count;
}

// -------------------------------------------------------------------------------- Records (7.3-7.5)

int planner_exec_find(const planner_store *store, const char *uuid, planner_task **task) {
	for (int i = 0; i < store->count; i++) {
		for (int j = 0; j < store->task[i]->execution_count; j++) {
			if (!strcmp(store->task[i]->execution[j].uuid, uuid)) {
				*task = store->task[i];
				return j;
			}
		}
	}
	*task = NULL;
	return -1;
}

// The earliest PLANNED record by planned start, ties by record UUID, so the choice is deterministic (7.2 step 10).
int planner_exec_earliest(const planner_store *store, planner_task **task) {
	int found = -1;
	*task = NULL;
	for (int i = 0; i < store->count; i++) {
		planner_task *candidate = store->task[i];
		for (int j = 0; j < candidate->execution_count; j++) {
			const planner_execution *execution = candidate->execution + j;
			if (execution->state != PLANNER_PLANNED) {
				continue;
			}
			if (found < 0 || execution->start < (*task)->execution[found].start || (execution->start == (*task)->execution[found].start && strcmp(execution->uuid, (*task)->execution[found].uuid) < 0)) {
				*task = candidate;
				found = j;
			}
		}
	}
	return found;
}

bool planner_exec_has_planned(const planner_store *store) {
	planner_task *task;
	return planner_exec_earliest(store, &task) >= 0;
}

// 7.2 step 11: at least one ordinary or urgent task exists, and every one of them is SUCCEEDED, FAILED or disabled.
bool planner_exec_finished(const planner_store *store) {
	int count = 0;
	for (int i = 0; i < store->count; i++) {
		const planner_task *task = store->task[i];
		if (task->kind == PLANNER_HOOK) {
			continue;
		}
		count++;
		planner_execution_state state = planner_task_state(task);
		if (task->enabled && state != PLANNER_SUCCEEDED && state != PLANNER_FAILED) {
			return false;
		}
	}
	return count > 0;
}

// 7.3: the record becomes RUNNING; the first start sets started, the expected end follows the effective duration, and the
// record keeps the hash of the body it runs.
void planner_exec_run(planner_task *task, int index, time_t now) {
	planner_execution *execution = task->execution + index;
	execution->state = PLANNER_RUNNING;
	execution->disposition = PLANNER_NONE;
	execution->timestamp = execution->start = now;
	if (execution->started == 0) {
		execution->started = now;
	}
	execution->end = now + (time_t)llround(planner_task_duration(task, NULL));
	execution->latest = 0;
	execution->body = task->body_hash;
	execution->description[0] = 0;
	execution->pause_start = execution->paused = 0;
}

// 9.6: a pause of a RUNNING record starts or ends; the time it was paused is left out of its run length and of
// AGENT_PLANNER_TASK_PROGRESS.
void planner_exec_pause(planner_task *task, int index, bool paused, time_t now) {
	planner_execution *execution = task->execution + index;
	if (paused && execution->pause_start == 0) {
		execution->pause_start = now;
	} else if (!paused && execution->pause_start != 0) {
		execution->paused += now > execution->pause_start ? now - execution->pause_start : 0;
		execution->pause_start = 0;
	}
}

// The seconds a RUNNING record has run since its start, without the time it was paused, also a pause still in progress.
time_t planner_exec_elapsed(const planner_execution *execution, time_t now) {
	time_t paused = execution->paused + (execution->pause_start != 0 && now > execution->pause_start ? now - execution->pause_start : 0);
	time_t elapsed = now - execution->start - paused;
	return elapsed > 0 ? elapsed : 0;
}

static void hook_end(planner_task *task, int index, planner_execution_state state, const char *reason, time_t now);

// A return to UNPLANNED with the same UUID and no retry consumed (4.2, 4.3, 7.4, 7.5). A hook record keeps its triggers
// and counts no return.
void planner_exec_return(planner_task *task, int index, const char *reason, time_t now) {
	if (task->kind == PLANNER_HOOK) {
		hook_end(task, index, PLANNER_UNPLANNED, reason, now);
		return;
	}
	planner_execution *execution = task->execution + index;
	execution->state = PLANNER_UNPLANNED;
	execution->disposition = PLANNER_NONE;
	execution->returns++;
	execution->timestamp = execution->returned = now;
	execution->start = execution->end = execution->latest = 0;
	execution->flip = false;
	planner_execution_set_position(execution, NULL);
	planner_copy_text(execution->description, reason);
}

// 7.5: the latest start passed, or the constraints fail at the dispatch check.
void planner_exec_missed(planner_task *task, int index, time_t now) {
	char reason[INDIGO_VALUE_SIZE];
	long day_seconds = (long)(task->execution[index].latest % 86400);
	snprintf(reason, sizeof(reason), "missed window, latest start %02ld:%02ld", day_seconds / 3600, (day_seconds / 60) % 60);
	planner_exec_return(task, index, reason, now);
}

// The end of a hook record: no retries and no disposition; the description keeps the triggers it ran for (9.1), followed
// by the reason. A hook stopped by the unsafe hold returns to UNPLANNED, which is not a failure (9.2).
static void hook_end(planner_task *task, int index, planner_execution_state state, const char *reason, time_t now) {
	planner_execution *execution = task->execution + index;
	char text[2 * INDIGO_VALUE_SIZE];
	size_t length = strlen(execution->description);
	static const char paused[] = ", paused";
	if (length >= sizeof(paused) - 1 && !strcmp(execution->description + length - (sizeof(paused) - 1), paused)) {
		execution->description[length - (sizeof(paused) - 1)] = 0;
	}
	if (reason != NULL && *reason) {
		snprintf(text, sizeof(text), "%s%s%s", execution->description, *execution->description ? ": " : "", reason);
	} else {
		snprintf(text, sizeof(text), "%s", execution->description);
	}
	execution->state = state;
	execution->disposition = PLANNER_NONE;
	execution->latest = 0;
	execution->flip = false;
	if (state == PLANNER_UNPLANNED) {
		execution->timestamp = execution->returned = now;
		execution->start = execution->end = 0;
	} else {
		execution->timestamp = execution->end = now;
		if (state == PLANNER_SUCCEEDED) {
			time_t elapsed = planner_exec_elapsed(execution, now);
			execution->ran = elapsed > 0 ? (double)elapsed : 1;
		}
	}
	planner_copy_text(execution->description, text);
}

// An automatic failure decided at once by the retry rules (4.6); returns whether it was retried. A hook fails without
// a retry.
bool planner_exec_fail(planner_task *task, int index, const char *reason, time_t now) {
	if (task->kind == PLANNER_HOOK) {
		hook_end(task, index, PLANNER_FAILED, reason, now);
		return false;
	}
	planner_task_fail(task, index, reason, now, !planner_task_window_expired(task, now));
	return task->execution[index].disposition == PLANNER_RETRIED;
}

// 7.4: the first SEQUENCE_STATE that is no longer BUSY ends a started sequence; the rules are applied once per record.
// urgent names the urgent task an URGENT interruption was made for (8.2).
planner_outcome planner_exec_outcome(planner_task *task, int index, bool ok, const char *message, planner_cause cause, bool abort_observed, const char *urgent, time_t now) {
	planner_execution *execution = task->execution + index;
	if (execution->state != PLANNER_RUNNING) {
		return PLANNER_OUTCOME_KEPT;
	}
	if (ok) {
		if (task->kind == PLANNER_HOOK) {
			hook_end(task, index, PLANNER_SUCCEEDED, NULL, now);
			return PLANNER_OUTCOME_SUCCEEDED;
		}
		execution->state = PLANNER_SUCCEEDED;
		execution->disposition = PLANNER_NONE;
		time_t elapsed = planner_exec_elapsed(execution, now);
		execution->timestamp = execution->end = now;
		execution->ran = elapsed > 0 ? (double)elapsed : 1;
		execution->latest = 0;
		execution->flip = false;
		execution->description[0] = 0;
		return PLANNER_OUTCOME_SUCCEEDED;
	}
	if (message != NULL && *message) {
		planner_exec_fail(task, index, message, now);
		return PLANNER_OUTCOME_FAILED;
	}
	char reason[INDIGO_VALUE_SIZE];
	switch (cause) {
		case PLANNER_CAUSE_USER:
			return PLANNER_OUTCOME_KEPT;
		case PLANNER_CAUSE_URGENT:
			if (task->kind == PLANNER_HOOK) {
				break;
			}
			if (urgent != NULL && *urgent) {
				snprintf(reason, sizeof(reason), "interrupted by urgent task %s", urgent);
			} else {
				snprintf(reason, sizeof(reason), "interrupted by urgent task");
			}
			planner_exec_return(task, index, reason, now);
			return PLANNER_OUTCOME_INTERRUPTED;
		case PLANNER_CAUSE_UNSAFE:
			if (task->kind == PLANNER_HOOK) {
				hook_end(task, index, PLANNER_UNPLANNED, "aborted: unsafe", now);
			} else {
				planner_exec_return(task, index, "interrupted: unsafe", now);
			}
			return PLANNER_OUTCOME_INTERRUPTED;
		default:
			break;
	}
	if (abort_observed) {
		planner_exec_fail(task, index, "aborted externally", now);
		return PLANNER_OUTCOME_EXTERNAL;
	}
	planner_exec_fail(task, index, "Sequence failed", now);
	return PLANNER_OUTCOME_FAILED;
}

// The run duration the checks of [now, now + d] use, at least a second.
static time_t run_duration(const planner_task *task) {
	time_t duration = (time_t)llround(planner_task_duration(task, NULL));
	return duration < 1 ? 1 : duration;
}

// The run check of [now, now + duration] on a grid that starts at now and covers at least now + duration + one step. The
// track is made on a view of the first points of the grid, the points a grid over [now, now + duration + one step] has,
// so a grid shared by several tasks gives each the result of its own grid.
static bool runnable_on(const planner_sky_grid *grid, const planner_task *task, const planner_sky_settings *settings, time_t now, time_t duration) {
	planner_sky_grid view = *grid;
	view.count = (int)((duration + PLANNER_SKY_STEP) / PLANNER_SKY_STEP) + 1;
	planner_sky_track *track = planner_sky_track_new(&view, task, settings);
	bool runnable = planner_sky_check_run(track, now, now + duration, now + duration, NULL) == PLANNER_SKY_OK;
	planner_sky_track_free(track);
	return runnable;
}

// 7.2 step 10: the constraints hold on [now, now + d] with fresh ephemeris.
bool planner_exec_runnable(const planner_task *task, const planner_site *site, const planner_sky_settings *settings, time_t now) {
	time_t duration = run_duration(task);
	planner_sky_grid *grid = planner_sky_grid_new(site, now, now + duration + PLANNER_SKY_STEP);
	bool runnable = runnable_on(grid, task, settings, now, duration);
	planner_sky_grid_free(grid);
	return runnable;
}

// The first checks of planner_sky_check_run() on [now, now + duration]: the absolute window and the point check at now,
// with the Sun and the Moon at now computed once for all tasks. A task that fails them fails the run check, so most
// tasks that wait for their target or window cost no grid (8.1).
static bool runnable_at_now(const planner_task *task, const planner_site *site, const planner_sky_settings *settings, const planner_sky_state *state, time_t now, time_t duration) {
	if (!task->window_nightly) {
		if ((task->has_window_start && now < task->window_start) || (task->has_window_end && now + duration > task->window_end)) {
			return false;
		}
	}
	planner_sky_target target;
	planner_sky_sample sample;
	planner_sky_target_prepare(task, site, now, &target);
	if (target.valid) {
		planner_sky_sample_at(site, &target, state, &sample);
	}
	return planner_sky_check_point(task, settings, state, target.valid ? &sample : NULL) == PLANNER_SKY_OK;
}

// -------------------------------------------------------------------------------- Urgent tasks (8)

// The estimate of an urgent task is known when its duration does not wait for an estimate of its current body: an
// explicit or measured duration, an estimate, or the default after an estimate that reported unknown steps or failed
// because of the environment. A body that throws is never eligible (6.6, 8.1).
bool planner_urgent_estimate_known(const planner_task *task) {
	if (task->estimate_state == PLANNER_ESTIMATE_SCRIPT_ERROR && task->estimate_body == task->body_hash) {
		return false;
	}
	planner_duration_source source;
	planner_task_duration(task, &source);
	if (source != PLANNER_DURATION_DEFAULT) {
		return true;
	}
	return task->estimate_body == task->body_hash && (task->estimate_state == PLANNER_ESTIMATE_UNKNOWN || task->estimate_state == PLANNER_ESTIMATE_FAILED);
}

// An urgent task the executor starts once its time and constraints allow it: enabled, outstanding executions, the window
// not over and the estimate known.
bool planner_urgent_possible(const planner_task *task, time_t now) {
	if (task->kind != PLANNER_URGENT || !task->enabled || !planner_urgent_estimate_known(task) || planner_task_window_expired(task, now)) {
		return false;
	}
	planner_counts counts;
	planner_task_counts(task, &counts);
	return counts.outstanding > 0;
}

// 8.1 without the sky: possible, not running, and the retry delay and the spacing of @executions have passed.
static bool urgent_due(const planner_task *task, time_t now) {
	return planner_urgent_possible(task, now) && !planner_task_is_running(task) && planner_plan_earliest(task, now) <= now;
}

// 8.1: due, and the window and every constraint hold on [now, now + d].
bool planner_urgent_eligible(const planner_task *task, const planner_site *site, const planner_sky_settings *settings, time_t now) {
	return urgent_due(task, now) && planner_exec_runnable(task, site, settings, now);
}

typedef struct {
	planner_task *task;
	time_t duration, setting;
	long quality, slack;
	bool checked;
} urgent_candidate;

// Criteria 2-6 of 6.4 at now: setting soonest, altitude quality, slack, @created, UUID.
static int compare_urgent(const urgent_candidate *a, const urgent_candidate *b) {
	if (a->setting != b->setting) {
		return a->setting < b->setting ? -1 : 1;
	}
	if (a->quality != b->quality) {
		return a->quality > b->quality ? -1 : 1;
	}
	if (a->slack != b->slack) {
		return a->slack < b->slack ? -1 : 1;
	}
	if (a->task->created != b->task->created) {
		return a->task->created < b->task->created ? -1 : 1;
	}
	return strcmp(a->task->uuid, b->task->uuid);
}

// The tracks of several orbits on one grid share its hourly positions of the Earth, made for the first of them.
static void shared_orbits(planner_sky_grid *grid, const planner_task *task) {
	if (task->has_orbit) {
		planner_sky_grid_orbits(grid);
	}
}

// The setting time, quality and slack of the candidates of the highest priority, over a horizon of 24 h from now.
static void rank_urgent(urgent_candidate *candidates, int count, const planner_site *site, const planner_sky_settings *settings, time_t now) {
	time_t longest = 0;
	for (int i = 0; i < count; i++) {
		longest = candidates[i].duration > longest ? candidates[i].duration : longest;
	}
	time_t horizon_end = now + PLANNER_SKY_DAY;
	planner_sky_grid *grid = planner_sky_grid_new(site, now, horizon_end + longest + PLANNER_SKY_STEP);
	grid->horizon_end = horizon_end;
	for (int i = 0; i < count; i++) {
		urgent_candidate *candidate = candidates + i;
		shared_orbits(grid, candidate->task);
		planner_sky_track *track = planner_sky_track_new(grid, candidate->task, settings);
		planner_sky_span *spans = NULL;
		int span_count = planner_sky_track_spans(track, horizon_end + candidate->duration, &spans);
		candidate->setting = horizon_end + candidate->duration;
		candidate->slack = 0;
		for (int j = 0; j < span_count; j++) {
			if (spans[j].start <= now && now <= spans[j].end) {
				candidate->setting = spans[j].end;
			}
			time_t low = now > spans[j].start ? now : spans[j].start;
			time_t high = spans[j].end - candidate->duration;
			if (high > horizon_end) {
				high = horizon_end;
			}
			if (high >= low) {
				candidate->slack += (long)((high - now) / PLANNER_SKY_STEP) - (long)((low - now + PLANNER_SKY_STEP - 1) / PLANNER_SKY_STEP) + 1;
			}
		}
		candidate->quality = lround(planner_sky_quality(track, now, now + candidate->duration) * 1000.0);
		indigo_safe_free(spans);
		planner_sky_track_free(track);
	}
	planner_sky_grid_free(grid);
}

// 8.1: the first eligible urgent task by priority, then criteria 2-6 of 6.4, NULL without one. Its @interrupt decides
// whether it interrupts the running work (8.2). The selection runs on every decision and every CHECK_INTERVAL of a run,
// so the eligibility is decided cheapest first: the due tasks, then the window and the point check at now with one Sun
// and Moon state, then the run check of the tasks of the highest priority left on one grid shared by all of them, a
// lower priority only when no task of a higher one is runnable. The result is that of planner_urgent_eligible() for every
// task.
planner_task *planner_urgent_select(const planner_store *store, const planner_site *site, const planner_sky_settings *settings, time_t now) {
	urgent_candidate *candidates = indigo_safe_malloc((store->count + 1) * sizeof(urgent_candidate));
	planner_sky_state state;
	bool have_state = false;
	int pending = 0;
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		if (!urgent_due(task, now)) {
			continue;
		}
		if (!have_state) {
			planner_sky_state_at(site, now, &state);
			have_state = true;
		}
		time_t duration = run_duration(task);
		if (!runnable_at_now(task, site, settings, &state, now, duration)) {
			continue;
		}
		memset(candidates + pending, 0, sizeof(urgent_candidate));
		candidates[pending].task = task;
		candidates[pending].duration = duration;
		pending++;
	}
	planner_sky_grid *grid = NULL;
	int count = 0;
	for (int left = pending; left > 0 && count == 0;) {
		int priority = 0;
		bool found = false;
		for (int i = 0; i < pending; i++) {
			if (!candidates[i].checked && (!found || candidates[i].task->priority > priority)) {
				priority = candidates[i].task->priority;
				found = true;
			}
		}
		time_t longest = 0;
		for (int i = 0; i < pending; i++) {
			if (!candidates[i].checked && candidates[i].task->priority == priority && candidates[i].duration > longest) {
				longest = candidates[i].duration;
			}
		}
		// one grid for the whole priority, made again only when a lower priority needs a longer one
		if (grid != NULL && grid->count < (int)((longest + PLANNER_SKY_STEP) / PLANNER_SKY_STEP) + 1) {
			planner_sky_grid_free(grid);
			grid = NULL;
		}
		if (grid == NULL) {
			grid = planner_sky_grid_new(site, now, now + longest + PLANNER_SKY_STEP);
		}
		for (int i = 0; i < pending; i++) {
			urgent_candidate *candidate = candidates + i;
			if (candidate->checked || candidate->task->priority != priority) {
				continue;
			}
			candidate->checked = true;
			left--;
			// the runnable ones move to the front, over candidates of this pass already checked or of a lower priority,
			// which are not needed once one is runnable
			shared_orbits(grid, candidate->task);
			if (runnable_on(grid, candidate->task, settings, now, candidate->duration)) {
				candidates[count++] = *candidate;
			}
		}
	}
	planner_sky_grid_free(grid);
	planner_task *selected = NULL;
	if (count == 1) {
		selected = candidates[0].task;
	} else if (count > 1) {
		rank_urgent(candidates, count, site, settings, now);
		int best = 0;
		for (int i = 1; i < count; i++) {
			if (compare_urgent(candidates + i, candidates + best) < 0) {
				best = i;
			}
		}
		selected = candidates[best].task;
	}
	indigo_safe_free(candidates);
	return selected;
}

// 6.1, 7.2 step 10: the urgent task forecast to start first after now and before until, and its start, with fresh
// ephemeris; NULL without one. Starts not after now are left out: planner_urgent_select() has just refused them, so they
// never hold an ordinary execution. Tasks whose delay or window ends too late cost no grid.
planner_task *planner_urgent_next(const planner_store *store, const planner_site *site, const planner_sky_settings *settings, time_t now, time_t until, time_t *start) {
	planner_task *next = NULL;
	time_t longest = 0;
	for (int pass = 0; pass < 2; pass++) {
		planner_sky_grid *grid = pass == 1 ? planner_sky_grid_new(site, now, until + longest + PLANNER_SKY_STEP) : NULL;
		for (int i = 0; i < store->count; i++) {
			planner_task *task = store->task[i];
			if (!planner_urgent_possible(task, now) || planner_task_is_running(task) || (!task->window_nightly && task->has_window_start && task->window_start >= until)) {
				continue;
			}
			time_t duration = run_duration(task), earliest = planner_plan_earliest(task, now);
			if (earliest >= until) {
				continue;
			}
			if (pass == 0) {
				longest = duration > longest ? duration : longest;
				continue;
			}
			shared_orbits(grid, task);
			planner_sky_track *track = planner_sky_track_new(grid, task, settings);
			planner_sky_span *spans = NULL;
			int count = planner_sky_track_spans(track, until + duration, &spans);
			for (int j = 0; j < count; j++) {
				time_t first = earliest > spans[j].start ? earliest : spans[j].start;
				if (first <= now || first + duration > spans[j].end) {
					continue;
				}
				if (first < until && (next == NULL || first < *start || (first == *start && task->priority > next->priority))) {
					next = task;
					*start = first;
				}
				break;
			}
			indigo_safe_free(spans);
			planner_sky_track_free(track);
		}
		planner_sky_grid_free(grid);
		if (longest == 0) {
			break;
		}
	}
	return next;
}

// The reason of an ordinary execution that waits for a forecast urgent start (6.8).
void planner_urgent_text(const planner_task *urgent, time_t start, char *buffer, size_t size) {
	long day_seconds = (long)(start % PLANNER_SKY_DAY);
	snprintf(buffer, size, "would be interrupted by urgent task %s at %02ld:%02ld UTC", urgent->uuid, day_seconds / 3600, (day_seconds / 60) % 60);
}

// When a record dispatched at now begins: at its start, or after the lead the RESUME hooks take first, but never after its
// latest start, since later it does not run at all.
time_t planner_exec_begin(const planner_execution *execution, time_t now, time_t lead) {
	time_t begin = execution->start > now + lead ? execution->start : now + lead;
	return begin > execution->latest ? execution->latest : begin;
}

// The first PLANNED record due after the lead of the RESUME hooks that is runnable and ends by until, or -1.
int planner_exec_fitting(const planner_store *store, const planner_site *site, const planner_sky_settings *settings, time_t now, time_t lead, time_t until, planner_task **task) {
	int index = -1;
	for (int i = 0; i < store->count; i++) {
		planner_task *candidate = store->task[i];
		for (int j = 0; j < candidate->execution_count; j++) {
			const planner_execution *execution = candidate->execution + j;
			if (execution->state != PLANNER_PLANNED || execution->start > now + lead || execution->latest < now || planner_exec_begin(execution, now, lead) + run_duration(candidate) > until) {
				continue;
			}
			if ((index < 0 || execution->start < (*task)->execution[index].start) && planner_exec_runnable(candidate, site, settings, execution->start > now ? execution->start : now)) {
				*task = candidate;
				index = j;
			}
		}
	}
	return index;
}

// The ordinary task that waits because of an urgent start at until: runnable at begin but not over by until, the first by
// priority, @created and UUID. NULL without one, and when some task runnable at begin is over by then: nothing but the plan
// makes that one wait.
planner_task *planner_exec_held(const planner_store *store, const planner_site *site, const planner_sky_settings *settings, time_t begin, time_t until) {
	planner_task *held = NULL;
	planner_sky_grid *grid = NULL;
	planner_sky_state state;
	planner_sky_state_at(site, begin, &state);
	time_t longest = 0;
	for (int i = 0; i < store->count; i++) {
		if (planner_plan_is_candidate(store->task[i]) && run_duration(store->task[i]) > longest) {
			longest = run_duration(store->task[i]);
		}
	}
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		if (!planner_plan_is_candidate(task) || planner_plan_earliest(task, begin) > begin) {
			continue;
		}
		time_t duration = run_duration(task);
		bool fits = begin + duration <= until;
		if (!fits && held != NULL && (held->priority > task->priority || (held->priority == task->priority && (held->created < task->created || (held->created == task->created && strcmp(held->uuid, task->uuid) < 0))))) {
			continue;
		}
		if (!runnable_at_now(task, site, settings, &state, begin, duration)) {
			continue;
		}
		if (grid == NULL) {
			grid = planner_sky_grid_new(site, begin, begin + longest + PLANNER_SKY_STEP);
		}
		shared_orbits(grid, task);
		if (runnable_on(grid, task, settings, begin, duration)) {
			held = task;
			if (fits) {
				held = NULL;
				break;
			}
		}
	}
	planner_sky_grid_free(grid);
	return held;
}

// 4.3, 8.1: an urgent dispatch takes the first recorded UNPLANNED execution of the task, otherwise it creates a record.
int planner_urgent_record(planner_task *task) {
	for (int i = 0; i < task->execution_count; i++) {
		if (task->execution[i].state == PLANNER_UNPLANNED) {
			return i;
		}
	}
	planner_task_add_execution(task, PLANNER_UNPLANNED);
	return task->execution_count - 1;
}

// -------------------------------------------------------------------------------- Hooks (9)

// Precedence of simultaneous occurrences (9.3). DEFAULTS is not an event and has none.
static const planner_trigger trigger_precedence[] = { PLANNER_TRIGGER_UNSAFE, PLANNER_TRIGGER_NIGHT_END, PLANNER_TRIGGER_SHUTDOWN, PLANNER_TRIGGER_SAFE, PLANNER_TRIGGER_STARTUP, PLANNER_TRIGGER_NIGHT_START, PLANNER_TRIGGER_RESUME, PLANNER_TRIGGER_IDLE };

// The triggers of a mask in the canonical order of the @trigger line, joined by blanks.
void planner_trigger_text(unsigned mask, char *buffer, size_t size) {
	size_t length = 0;
	buffer[0] = 0;
	for (int i = 0; i < PLANNER_TRIGGER_COUNT && length < size; i++) {
		if (mask & PLANNER_TRIGGER_BIT(i)) {
			length += snprintf(buffer + length, size - length, "%s%s", length ? " " : "", planner_trigger_name((planner_trigger)i));
		}
	}
}

// The triggers a hook record names, read back from its description as planner_trigger_text() wrote it: the leading
// blank-separated trigger names, ended by the end of the text, the ", paused" of a paused record or the ": " of a reason.
// A description that does not start that way names no trigger and gives 0 (11.3).
unsigned planner_trigger_parse(const char *text) {
	unsigned mask = 0;
	const char *cursor = text;
	while (*cursor) {
		size_t length = strcspn(cursor, " ,:");
		int trigger = -1;
		for (int i = 0; i < PLANNER_TRIGGER_COUNT && trigger < 0; i++) {
			const char *name = planner_trigger_name((planner_trigger)i);
			if (strlen(name) == length && !strncmp(cursor, name, length)) {
				trigger = i;
			}
		}
		if (trigger < 0) {
			return 0;
		}
		mask |= PLANNER_TRIGGER_BIT(trigger);
		cursor += length;
		if (*cursor != ' ') {
			break;
		}
		cursor++;
	}
	return mask;
}

// The next pending occurrence by precedence among the allowed triggers, -1 without one.
int planner_trigger_next(unsigned pending, unsigned allowed) {
	for (int i = 0; i < (int)(sizeof(trigger_precedence) / sizeof(trigger_precedence[0])); i++) {
		if (pending & allowed & PLANNER_TRIGGER_BIT(trigger_precedence[i])) {
			return trigger_precedence[i];
		}
	}
	return -1;
}

// 9.2: a failure of NIGHT_END and IDLE is only reported; a failure of any other trigger stops the occurrence, and a hook
// that serves several triggers follows the strictest of their rules.
bool planner_trigger_stops(unsigned mask) {
	return (mask & ~(PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_NIGHT_END) | PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_IDLE))) != 0;
}

// The hooks of one occurrence run by @priority, the higher level first as ordinary tasks are ranked (owner decision of
// 2026-11-29, extending 9.1), then by @created, then by UUID.
static int compare_hooks(const void *a, const void *b) {
	const planner_task *x = *(const planner_task * const *)a, *y = *(const planner_task * const *)b;
	if (x->priority != y->priority) {
		return x->priority > y->priority ? -1 : 1;
	}
	if (x->created != y->created) {
		return x->created < y->created ? -1 : 1;
	}
	return strcmp(x->uuid, y->uuid);
}

// 9.1: the hook tasks that declare the trigger, enabled or disabled as asked, ordered by @priority, @created, then UUID.
int planner_hook_select(const planner_store *store, planner_trigger trigger, bool enabled, planner_task **hooks, int size) {
	int count = 0;
	for (int i = 0; i < store->count && count < size; i++) {
		planner_task *task = store->task[i];
		if (task->kind == PLANNER_HOOK && task->has_trigger && (task->trigger_mask & PLANNER_TRIGGER_BIT(trigger)) && task->enabled == enabled) {
			hooks[count++] = task;
		}
	}
	qsort(hooks, count, sizeof(planner_task *), compare_hooks);
	return count;
}

bool planner_hook_declared(const planner_store *store, planner_trigger trigger) {
	planner_task *hook = NULL;
	return planner_hook_select(store, trigger, true, &hook, 1) > 0;
}

// The summed @duration of the enabled hooks of a trigger, seconds; a hook gets no estimate, so only an explicit duration
// counts (6.1, 7.2 step 10).
double planner_hook_lead(const planner_store *store, planner_trigger trigger) {
	double lead = 0;
	for (int i = 0; i < store->count; i++) {
		const planner_task *task = store->task[i];
		if (task->kind == PLANNER_HOOK && task->enabled && task->has_trigger && (task->trigger_mask & PLANNER_TRIGGER_BIT(trigger)) && task->duration_set > 0) {
			lead += task->duration_set;
		}
	}
	return lead;
}

// 4.3, 9.1: a new record for an occurrence, after the oldest terminal records beyond the last 15 were dropped, so that at
// most 16 terminal records remain once it ends. Returns its index; the record has no data until it is dispatched.
int planner_hook_add_record(planner_task *task) {
	int terminal = 0;
	for (int i = 0; i < task->execution_count; i++) {
		terminal += task->execution[i].state != PLANNER_RUNNING;
	}
	for (int i = 0; i < task->execution_count && terminal >= PLANNER_HOOK_RECORDS; ) {
		if (task->execution[i].state != PLANNER_RUNNING) {
			planner_task_remove_execution(task, i);
			terminal--;
		} else {
			i++;
		}
	}
	planner_task_add_execution(task, PLANNER_UNPLANNED);
	return task->execution_count - 1;
}

// -------------------------------------------------------------------------------- Task defaults (11.3 of DESIGN.md)

bool planner_defaults_declared(const planner_task *task) {
	return task->kind == PLANNER_HOOK && task->has_trigger && (task->trigger_mask & PLANNER_TRIGGER_BIT(PLANNER_TRIGGER_DEFAULTS));
}

// The present text was validated and can't serve as task defaults; the reason is its estimate_message.
bool planner_defaults_invalid(const planner_task *task) {
	return planner_defaults_declared(task) && task->estimate_state == PLANNER_ESTIMATE_SCRIPT_ERROR && task->estimate_body == task->body_hash;
}

// The verdict in the WARNING of a run whose wrapper found the task defaults invalid and went on without them: its reason,
// and in rest the other warning of the run; false without a verdict, rest is the whole warning then.
bool planner_defaults_verdict(const char *warning, char reason[INDIGO_VALUE_SIZE], char rest[INDIGO_VALUE_SIZE]) {
	size_t prefix = strlen(PLANNER_WARNING_DEFAULTS_INVALID);
	if (strncmp(warning, PLANNER_WARNING_DEFAULTS_INVALID, prefix)) {
		reason[0] = 0;
		planner_copy_value(rest, INDIGO_VALUE_SIZE, warning);
		return false;
	}
	const char *end = strchr(warning, '\n');
	planner_copy_value(rest, INDIGO_VALUE_SIZE, end != NULL ? end + 1 : "");
	planner_copy_value(reason, INDIGO_VALUE_SIZE, warning + prefix);
	reason[strcspn(reason, "\n")] = 0;
	return true;
}

// Keeps the verdict of a run like that of a validation and returns the setup it marks. NULL when the setup was deleted or its
// text edited since the run was sent, when it is already invalid, and when its validation found it valid: then it is
// unusable for that run only, because it reads planner_task.
planner_task *planner_defaults_refute(const planner_store *store, const char *uuid, uint32_t body, const char *reason) {
	planner_task *task = *uuid ? planner_store_find(store, uuid) : NULL;
	if (task == NULL || task->body_hash != body || !planner_defaults_declared(task)) {
		return NULL;
	}
	if (task->estimate_state != PLANNER_ESTIMATE_FAILED && !planner_estimate_needed(task)) {
		return NULL;
	}
	planner_estimate_fail(task, reason);
	task->estimate_state = PLANNER_ESTIMATE_SCRIPT_ERROR;
	return task;
}

// The one hook whose body is the task defaults: the first enabled one in the order of planner_hook_select(), NULL without one.
planner_task *planner_defaults_select(const planner_store *store) {
	planner_task *hooks[PLANNER_MAX_TASKS];
	return planner_hook_select(store, PLANNER_TRIGGER_DEFAULTS, true, hooks, PLANNER_MAX_TASKS) > 0 ? hooks[0] : NULL;
}

// Another Scripting Agent is related: its library validates the task defaults anew, whatever the result was.
void planner_defaults_forget(planner_store *store) {
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		if (task->kind == PLANNER_HOOK) {
			task->estimate_state = PLANNER_ESTIMATE_NONE;
			task->estimate_message[0] = 0;
		}
	}
}

// The @reason of the hooks: an enabled one that declares DEFAULTS but isn't the one in use names the one that is.
void planner_defaults_reasons(planner_store *store) {
	const planner_task *used = planner_defaults_select(store);
	for (int i = 0; i < store->count; i++) {
		planner_task *task = store->task[i];
		if (task->kind != PLANNER_HOOK) {
			continue;
		}
		if (used != NULL && task != used && task->enabled && planner_defaults_declared(task)) {
			snprintf(task->reason, sizeof(task->reason), "defaults not used: task %s provides them", used->uuid);
		} else {
			strcpy(task->reason, "-");
		}
	}
}

// -------------------------------------------------------------------------------- Safety (10)

// AGENT_AUX_SAFETY.SAFE of the related Auxiliary Agent: OK safe, ALERT unsafe; an absent property, an IDLE or BUSY light
// or the property in ALERT (every source lost) is missing information.
planner_safety planner_safety_state(bool monitored, bool defined, indigo_property_state property_state, indigo_property_state light) {
	if (!monitored) {
		return PLANNER_SAFETY_NOT_MONITORED;
	}
	if (!defined || property_state == INDIGO_ALERT_STATE) {
		return PLANNER_SAFETY_MISSING;
	}
	if (light == INDIGO_OK_STATE) {
		return PLANNER_SAFETY_SAFE;
	}
	if (light == INDIGO_ALERT_STATE) {
		return PLANNER_SAFETY_UNSAFE;
	}
	return PLANNER_SAFETY_MISSING;
}

// Whether the conditions count as unsafe now: UNSAFE, and MISSING unless MISSING_SAFETY_IS_SAFE is on.
bool planner_safety_unsafe(planner_safety safety, bool missing_is_safe) {
	return safety == PLANNER_SAFETY_UNSAFE || (safety == PLANNER_SAFETY_MISSING && !missing_is_safe);
}

// Whether the conditions are an unsafe report, which refreshes the time of the last unsafe report: missing information
// is one only after the light has been OK or ALERT once since attach (10).
bool planner_safety_report(planner_safety safety, bool missing_is_safe, bool seen) {
	return safety == PLANNER_SAFETY_UNSAFE || (safety == PLANNER_SAFETY_MISSING && !missing_is_safe && seen);
}

// Seconds until the unsafe hold may end: the conditions must have been safe for SAFE_DELAY minutes without interruption
// since the last unsafe report; 0 when it may end now, a negative value while the conditions count as unsafe.
double planner_hold_remaining(planner_safety safety, bool missing_is_safe, time_t last_unsafe, double safe_delay, time_t now) {
	if (planner_safety_unsafe(safety, missing_is_safe)) {
		return -1;
	}
	if (safety == PLANNER_SAFETY_NOT_MONITORED) {
		return 0;
	}
	double remaining = (double)last_unsafe + safe_delay * 60.0 - (double)now;
	return remaining > 0 ? remaining : 0;
}
