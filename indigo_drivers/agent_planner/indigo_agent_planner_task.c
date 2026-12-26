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

/** INDIGO Planner agent, task and record model, task text parser and serializer
 \file indigo_agent_planner_task.c
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <math.h>
#include <pthread.h>

#include <indigo/indigo_bus.h>
#include <indigo/indigo_driver.h>
#include <indigo/indigocat/indigocat_orbit.h>

#include "indigo_agent_planner_internal.h"

#define KIND_O	0x01
#define KIND_U	0x02
#define KIND_H	0x04
#define KIND_ALL	(KIND_O | KIND_U | KIND_H)
#define KIND_OU	(KIND_O | KIND_U)

#define LINE_SIZE	INDIGO_VALUE_SIZE

typedef enum {
	KEY_EDITABLE,
	KEY_READ_ONLY,
	KEY_STORE_ONLY
} key_class;

typedef enum {
	KEY_TASK = 0,
	KEY_NAME,
	KEY_KIND,
	KEY_ENABLED,
	KEY_PRIORITY,
	KEY_EXECUTIONS,
	KEY_RETRY,
	KEY_DEFAULTS,
	KEY_DURATION,
	KEY_TARGET,
	KEY_MOTION,
	KEY_ORBIT,
	KEY_ALTITUDE,
	KEY_AIRMASS,
	KEY_HOUR_ANGLE,
	KEY_MOON_SEPARATION,
	KEY_MOON_ILLUMINATION,
	KEY_TWILIGHT,
	KEY_WINDOW,
	KEY_INTERRUPT,
	KEY_TRIGGER,
	KEY_CREATED,
	KEY_STATE,
	KEY_EFFECTIVE_DURATION,
	KEY_REASON,
	KEY_LAST_EVENT,
	KEY_EXECUTION,
	KEY_POSITION,
	KEY_RECORD,
	KEY_ESTIMATE,
	KEY_COUNT,
	KEY_UNKNOWN = -1
} key_id;

static const struct {
	const char *name;
	unsigned kinds;
	key_class class;
} keys[KEY_COUNT] = {
	{ "task", KIND_ALL, KEY_EDITABLE },
	{ "name", KIND_ALL, KEY_EDITABLE },
	{ "kind", KIND_ALL, KEY_EDITABLE },
	{ "enabled", KIND_ALL, KEY_EDITABLE },
	{ "priority", KIND_ALL, KEY_EDITABLE },
	{ "executions", KIND_OU, KEY_EDITABLE },
	{ "retry", KIND_OU, KEY_EDITABLE },
	{ "defaults", KIND_OU, KEY_EDITABLE },
	{ "duration", KIND_ALL, KEY_EDITABLE },
	{ "target", KIND_OU, KEY_EDITABLE },
	{ "motion", KIND_OU, KEY_EDITABLE },
	{ "orbit", KIND_OU, KEY_EDITABLE },
	{ "altitude", KIND_OU, KEY_EDITABLE },
	{ "airmass", KIND_OU, KEY_EDITABLE },
	{ "hour_angle", KIND_OU, KEY_EDITABLE },
	{ "moon_separation", KIND_OU, KEY_EDITABLE },
	{ "moon_illumination", KIND_OU, KEY_EDITABLE },
	{ "twilight", KIND_OU, KEY_EDITABLE },
	{ "window", KIND_OU, KEY_EDITABLE },
	{ "interrupt", KIND_U, KEY_EDITABLE },
	{ "trigger", KIND_H, KEY_EDITABLE },
	{ "created", KIND_ALL, KEY_READ_ONLY },
	{ "state", KIND_ALL, KEY_READ_ONLY },
	{ "effective_duration", KIND_ALL, KEY_READ_ONLY },
	{ "reason", KIND_ALL, KEY_READ_ONLY },
	{ "last_event", KIND_ALL, KEY_READ_ONLY },
	{ "execution", KIND_ALL, KEY_READ_ONLY },
	{ "position", KIND_OU, KEY_READ_ONLY },
	{ "record", KIND_ALL, KEY_STORE_ONLY },
	{ "estimate", KIND_ALL, KEY_STORE_ONLY }
};

static const char *kind_names[] = { "ordinary", "urgent", "hook" };
static const char *state_names[] = { "UNPLANNED", "PLANNED", "RUNNING", "SUCCEEDED", "FAILED" };
static const char *disposition_names[] = { "none", "final", "retried", "pending", "expired", "cancelled" };
static const char *disposition_texts[] = { "", "final", "retried", "retry pending", "window expired", "cancelled" };
static const char *rate_units[] = { "s", "min", "h" };
static const double rate_unit_seconds[] = { 1, 60, 3600 };
static const char *twilight_names[] = { "none", "civil", "nautical", "astronomical" };
static const char *interrupt_names[] = { "after_current", "abort_current" };
static const char *trigger_names[PLANNER_TRIGGER_COUNT] = { "STARTUP", "SHUTDOWN", "NIGHT_START", "NIGHT_END", "IDLE", "RESUME", "UNSAFE", "SAFE", "DEFAULTS" };
static const char *duration_source_names[] = { "set", "measured", "estimated", "default" };

typedef struct {
	int line;
	key_id key;
	char key_text[64];
	bool malformed;
	char *value;
} header_line;

// -------------------------------------------------------------------------------- Identity, hashing and timestamps

static pthread_mutex_t uuid_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint64_t uuid_state = 0;

static uint64_t uuid_next(void) {
	uint64_t z = (uuid_state += 0x9E3779B97F4A7C15ULL);
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
	return z ^ (z >> 31);
}

void planner_new_uuid(char *uuid) {
	pthread_mutex_lock(&uuid_mutex);
	if (uuid_state == 0) {
		uuid_state = ((uint64_t)time(NULL) << 32) ^ (uint64_t)(indigo_monotonic_time() * 1e9) ^ (uint64_t)(uintptr_t)&uuid_state ^ (uint64_t)(uintptr_t)uuid;
	}
	uint64_t high = uuid_next();
	uint64_t low = uuid_next();
	pthread_mutex_unlock(&uuid_mutex);
	high = (high & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
	low = (low & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
	snprintf(uuid, PLANNER_UUID_SIZE, "%08x-%04x-%04x-%04x-%012llx", (unsigned)(high >> 32), (unsigned)((high >> 16) & 0xFFFF), (unsigned)(high & 0xFFFF), (unsigned)(low >> 48), (unsigned long long)(low & 0xFFFFFFFFFFFFULL));
}

bool planner_parse_uuid(const char *text, char *uuid) {
	if (strlen(text) != 36) {
		return false;
	}
	for (int i = 0; i < 36; i++) {
		char c = text[i];
		if (i == 8 || i == 13 || i == 18 || i == 23) {
			if (c != '-') {
				return false;
			}
		} else if (!isxdigit((unsigned char)c)) {
			return false;
		}
	}
	if (uuid != NULL) {
		for (int i = 0; i < 36; i++) {
			uuid[i] = (char)tolower((unsigned char)text[i]);
		}
		uuid[36] = 0;
	}
	return true;
}

uint32_t planner_hash(const char *text) {
	uint32_t hash = 2166136261u;
	for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
		hash ^= *p;
		hash *= 16777619u;
	}
	return hash;
}

bool planner_parse_timestamp(const char *text, time_t *time) {
	static const char *pattern = "dddd-dd-ddTdd:dd:ddZ";
	if (strlen(text) != 20) {
		return false;
	}
	for (int i = 0; i < 20; i++) {
		if (pattern[i] == 'd' ? !isdigit((unsigned char)text[i]) : text[i] != pattern[i]) {
			return false;
		}
	}
	char buffer[32];
	memcpy(buffer, text, 19);
	buffer[19] = 0;
	time_t value = indigo_isogmtotime(buffer);
	if (value <= 0) {
		return false;
	}
	char check[32];
	planner_format_timestamp(value, check, sizeof(check));
	if (strcmp(check, text)) {
		return false;
	}
	*time = value;
	return true;
}

void planner_format_timestamp(time_t time, char *buffer, size_t size) {
	if (time <= 0) {
		snprintf(buffer, size, "-");
		return;
	}
	char iso[32];
	indigo_timetoisogm(time, iso, sizeof(iso));
	snprintf(buffer, size, "%sZ", iso);
}

// -------------------------------------------------------------------------------- Text helpers

static bool is_blank(char c) {
	return c == ' ' || c == '\t';
}

static void set_error(char *error, size_t size, int line, const char *key, const char *format, ...) {
	if (error == NULL || size == 0 || *error) {
		return;
	}
	int length = snprintf(error, size, "line %d: %s: ", line, key);
	if (length < 0 || (size_t)length >= size) {
		return;
	}
	va_list args;
	va_start(args, format);
	vsnprintf(error + length, size - length, format, args);
	va_end(args);
}

// Appends to a growing buffer.
typedef struct {
	char *data;
	size_t length, allocated;
} text_buffer;

static void buffer_append(text_buffer *buffer, const char *format, ...) {
	va_list args;
	va_start(args, format);
	int needed = vsnprintf(NULL, 0, format, args);
	va_end(args);
	if (needed < 0) {
		return;
	}
	if (buffer->length + needed + 1 > buffer->allocated) {
		size_t allocated = buffer->allocated ? buffer->allocated : 1024;
		while (buffer->length + needed + 1 > allocated) {
			allocated *= 2;
		}
		buffer->data = indigo_safe_realloc(buffer->data, allocated);
		buffer->allocated = allocated;
	}
	va_start(args, format);
	vsnprintf(buffer->data + buffer->length, buffer->allocated - buffer->length, format, args);
	va_end(args);
	buffer->length += needed;
}

static void buffer_append_raw(text_buffer *buffer, const char *text) {
	size_t length = strlen(text);
	if (buffer->length + length + 1 > buffer->allocated) {
		size_t allocated = buffer->allocated ? buffer->allocated : 1024;
		while (buffer->length + length + 1 > allocated) {
			allocated *= 2;
		}
		buffer->data = indigo_safe_realloc(buffer->data, allocated);
		buffer->allocated = allocated;
	}
	memcpy(buffer->data + buffer->length, text, length + 1);
	buffer->length += length;
}

// Ends a copied text of the given length, dropping a partial UTF-8 character at its end, left by the cut of the copy or
// by an earlier one.
static void end_at_character(char *target, size_t i) {
	size_t lead = i;
	while (lead > 0 && i - lead < 4 && ((unsigned char)target[lead - 1] & 0xC0) == 0x80) {
		lead--;
	}
	if (lead > 0 && (unsigned char)target[lead - 1] >= 0xC0) {
		unsigned char c = (unsigned char)target[lead - 1];
		size_t length = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
		if (i - (lead - 1) < length) {
			i = lead - 1;
		}
	}
	target[i] = 0;
}

// Single line descriptions: control characters become blanks, the text is cut to INDIGO_VALUE_SIZE at a character.
static void copy_description(char *target, const char *source) {
	size_t i = 0;
	for (; source[i] && i < INDIGO_VALUE_SIZE - 1; i++) {
		unsigned char c = (unsigned char)source[i];
		target[i] = (c < 0x20 || c == 0x7f) ? ' ' : (char)c;
	}
	end_at_character(target, i);
}

// A text copied into a buffer of the given size, cut at a character; the planner's replacement of INDIGO_COPY_VALUE().
void planner_copy_value(char *target, size_t size, const char *source) {
	size_t i = 0;
	for (; source[i] && i < size - 1; i++) {
		target[i] = source[i];
	}
	end_at_character(target, i);
}

// A description or event text: one line of at most INDIGO_VALUE_SIZE bytes (3.4, 4.9).
void planner_copy_text(char *target, const char *source) {
	copy_description(target, source);
}

// -------------------------------------------------------------------------------- Value syntax (3.3)

static int count_digits(const char *text, const char **end) {
	int digits = 0;
	while (isdigit((unsigned char)*text)) {
		text++;
		digits++;
	}
	*end = text;
	return digits;
}

#define MAX_DECIMAL_DIGITS		18
#define MAX_FORMAT_PRECISION	6

// Decimal parser, independent of the locale. Up to 15 digits the mantissa and the power of ten are exact, so the
// single division rounds correctly; up to 18 digits, which covers every value format_number() writes, it is close.
static bool parse_decimal(const char *text, double *value) {
	const char *p = text;
	bool negative = false;
	if (*p == '+' || *p == '-') {
		negative = *p == '-';
		p++;
	}
	uint64_t mantissa = 0;
	int digits = 0, fraction = 0;
	while (isdigit((unsigned char)*p)) {
		if (digits >= MAX_DECIMAL_DIGITS) {
			return false;
		}
		mantissa = mantissa * 10 + (*p - '0');
		digits++;
		p++;
	}
	if (*p == '.') {
		p++;
		while (isdigit((unsigned char)*p)) {
			if (digits >= MAX_DECIMAL_DIGITS) {
				return false;
			}
			mantissa = mantissa * 10 + (*p - '0');
			digits++;
			fraction++;
			p++;
		}
	}
	if (digits == 0 || *p) {
		return false;
	}
	double result = (double)mantissa;
	if (fraction) {
		result /= pow(10, fraction);
	}
	*value = negative ? -result : result;
	return true;
}

static bool parse_integer(const char *text, int *value) {
	const char *p = text;
	if (*p == '+' || *p == '-') {
		p++;
	}
	const char *end;
	int digits = count_digits(p, &end);
	if (digits == 0 || digits > 9 || *end) {
		return false;
	}
	*value = atoi(text);
	return true;
}

static void print_fixed(double value, int precision, char *buffer, size_t size) {
	snprintf(buffer, size, "%.*f", precision, value);
	for (char *p = buffer; *p; p++) {
		if (*p == ',') {
			*p = '.';
		}
	}
}

// The shortest decimal (fixed notation, at most 6 decimals) that reads back as the same value. A value that needs
// more, such as a computed estimate, is rounded to 6 decimals; the written text reads back and is written again unchanged.
static void format_number(double value, char *buffer, size_t size) {
	if (value == 0) {
		value = 0;
	}
	double check;
	for (int precision = 0; precision <= MAX_FORMAT_PRECISION; precision++) {
		print_fixed(value, precision, buffer, size);
		if (parse_decimal(buffer, &check) && check == value) {
			return;
		}
	}
	print_fixed(value, MAX_FORMAT_PRECISION, buffer, size);
	size_t length = strlen(buffer);
	while (length > 0 && buffer[length - 1] == '0') {
		buffer[--length] = 0;
	}
	if (length > 0 && buffer[length - 1] == '.') {
		buffer[--length] = 0;
	}
}

// [+-]D[.f] | [+-]D:M[.f] | [+-]D:M:S[.f]; only the last field may have a fraction.
static bool parse_sexagesimal(const char *text, double *value) {
	const char *p = text;
	bool negative = false;
	if (*p == '+' || *p == '-') {
		negative = *p == '-';
		p++;
	}
	const char *start = p;
	int fields = 0;
	while (true) {
		const char *end;
		int digits = count_digits(p, &end);
		if (digits == 0) {
			return false;
		}
		fields++;
		if (fields > 1) {
			char field[16];
			int length = (int)(end - p);
			if (length > 2) {
				return false;
			}
			memcpy(field, p, length);
			field[length] = 0;
			if (atoi(field) >= 60) {
				return false;
			}
		}
		p = end;
		if (*p == '.') {
			p++;
			if (count_digits(p, &end) == 0) {
				return false;
			}
			p = end;
			if (*p) {
				return false;
			}
			break;
		}
		if (*p == 0) {
			break;
		}
		if (*p != ':' || fields == 3) {
			return false;
		}
		p++;
	}
	double magnitude;
	if (fields == 1) {
		if (!parse_decimal(start, &magnitude)) {
			return false;
		}
	} else {
		magnitude = indigo_stod(start);
	}
	*value = negative ? -magnitude : magnitude;
	return true;
}

static void format_ra(double ra, char *buffer, size_t size) {
	long long tenths = llround(ra * 36000.0) % 864000;
	snprintf(buffer, size, "%02lld:%02lld:%02lld.%lld", tenths / 36000, (tenths / 600) % 60, (tenths / 10) % 60, tenths % 10);
}

static void format_dec(double dec, char *buffer, size_t size) {
	long long seconds = llround(fabs(dec) * 3600.0);
	snprintf(buffer, size, "%c%02lld:%02lld:%02lld", dec < 0 && seconds > 0 ? '-' : '+', seconds / 3600, (seconds / 60) % 60, seconds % 60);
}

static void format_duration(double seconds, char *buffer, size_t size) {
	long long total = llround(seconds);
	if (total < 0) {
		total = 0;
	}
	snprintf(buffer, size, "%02lld:%02lld:%02lld", total / 3600, (total / 60) % 60, total % 60);
}

// HH:MM[:SS] with two-digit minutes and seconds.
static bool parse_clock(const char *text, bool allow_seconds, long *seconds) {
	const char *end;
	int digits = count_digits(text, &end);
	if (digits == 0 || digits > 2 || *end != ':') {
		return false;
	}
	long hours = atol(text);
	const char *p = end + 1;
	if (count_digits(p, &end) != 2) {
		return false;
	}
	long minutes = atol(p);
	long secs = 0;
	if (*end == ':') {
		if (!allow_seconds) {
			return false;
		}
		p = end + 1;
		if (count_digits(p, &end) != 2) {
			return false;
		}
		secs = atol(p);
	}
	if (*end || minutes >= 60 || secs >= 60) {
		return false;
	}
	*seconds = hours * 3600 + minutes * 60 + secs;
	return true;
}

static bool equals_ignore_case(const char *a, const char *b) {
	while (*a && *b) {
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
			return false;
		}
		a++;
		b++;
	}
	return *a == *b;
}

static int split_tokens(char *value, char **tokens, int max) {
	int count = 0;
	char *p = value;
	while (*p) {
		while (is_blank(*p)) {
			p++;
		}
		if (*p == 0) {
			break;
		}
		if (count == max) {
			return max + 1;
		}
		tokens[count++] = p;
		while (*p && !is_blank(*p)) {
			p++;
		}
		if (*p) {
			*p++ = 0;
		}
	}
	return count;
}

static bool valid_utf8_text(const char *text) {
	const unsigned char *p = (const unsigned char *)text;
	while (*p) {
		if (*p < 0x20 || *p == 0x7f) {
			return false;
		}
		int follow = 0;
		if (*p >= 0xF5) {
			return false;
		} else if (*p >= 0xF0) {
			follow = 3;
		} else if (*p >= 0xE0) {
			follow = 2;
		} else if (*p >= 0xC2 && *p < 0xE0) {
			follow = 1;
		} else if (*p >= 0x80) {
			return false;
		}
		p++;
		for (int i = 0; i < follow; i++, p++) {
			if ((*p & 0xC0) != 0x80) {
				return false;
			}
		}
	}
	return true;
}

// -------------------------------------------------------------------------------- Task lifecycle

static void task_defaults(planner_task *task) {
	task->kind = PLANNER_ORDINARY;
	task->enabled = true;
	task->executions = 1;
	task->twilight = PLANNER_TWILIGHT_NONE;
	task->interrupt = PLANNER_INTERRUPT_AFTER_CURRENT;
	task->defaults = true;
	strcpy(task->reason, "-");
}

planner_task *planner_task_new(void) {
	planner_task *task = indigo_safe_malloc(sizeof(planner_task));
	task_defaults(task);
	return task;
}

void planner_task_free(planner_task *task) {
	if (task != NULL) {
		indigo_safe_free(task->body);
		indigo_safe_free(task->execution);
		indigo_safe_free(task);
	}
}

const char *planner_state_text(planner_execution_state state) {
	return state_names[state];
}

planner_execution *planner_task_add_execution(planner_task *task, planner_execution_state state) {
	if (task->execution_count == task->execution_allocated) {
		task->execution_allocated = task->execution_allocated ? task->execution_allocated * 2 : 4;
		task->execution = indigo_safe_realloc(task->execution, task->execution_allocated * sizeof(planner_execution));
	}
	planner_execution *execution = task->execution + task->execution_count++;
	memset(execution, 0, sizeof(planner_execution));
	planner_new_uuid(execution->uuid);
	execution->state = state;
	execution->body = task->body_hash;
	return execution;
}

static void remove_execution(planner_task *task, int index) {
	memmove(task->execution + index, task->execution + index + 1, (task->execution_count - index - 1) * sizeof(planner_execution));
	task->execution_count--;
}

void planner_task_remove_execution(planner_task *task, int index) {
	remove_execution(task, index);
}

const char *planner_trigger_name(planner_trigger trigger) {
	return (int)trigger >= 0 && (int)trigger < PLANNER_TRIGGER_COUNT ? trigger_names[trigger] : "";
}

// -------------------------------------------------------------------------------- Parser (3.1-3.6)

static key_id find_key(const char *name) {
	for (int i = 0; i < KEY_COUNT; i++) {
		if (equals_ignore_case(name, keys[i].name)) {
			return (key_id)i;
		}
	}
	return KEY_UNKNOWN;
}

static unsigned kind_mask(planner_task_kind kind) {
	return kind == PLANNER_URGENT ? KIND_U : kind == PLANNER_HOOK ? KIND_H : KIND_O;
}

static bool parse_kind(const char *value, planner_task_kind *kind) {
	for (int i = 0; i < 3; i++) {
		if (equals_ignore_case(value, kind_names[i])) {
			*kind = (planner_task_kind)i;
			return true;
		}
	}
	return false;
}

static bool parse_execution_state(const char *value, planner_execution_state *state) {
	for (int i = 0; i < 5; i++) {
		if (!strcmp(value, state_names[i])) {
			*state = (planner_execution_state)i;
			return true;
		}
	}
	return false;
}

static bool parse_time_field(const char *value, time_t *time) {
	if (!strcmp(value, "-")) {
		*time = 0;
		return true;
	}
	return planner_parse_timestamp(value, time);
}

static bool parse_hex32(const char *value, uint32_t *hash) {
	if (strlen(value) != 8) {
		return false;
	}
	for (int i = 0; i < 8; i++) {
		if (!isxdigit((unsigned char)value[i])) {
			return false;
		}
	}
	*hash = (uint32_t)strtoul(value, NULL, 16);
	return true;
}

static bool strip_suffix(char *text, const char *suffix) {
	size_t length = strlen(text), suffix_length = strlen(suffix);
	if (length >= suffix_length && !strcmp(text + length - suffix_length, suffix)) {
		text[length - suffix_length] = 0;
		return true;
	}
	return false;
}

static void format_return_count(int returns, char *buffer, size_t size) {
	snprintf(buffer, size, "(%d %s)", returns, returns == 1 ? "return" : "returns");
}

// Strips what format_description() adds to an UNPLANNED or FAILED description, using the record's own
// disposition and return count, so the description reads back exactly as it was stored.
static void strip_description(planner_execution *execution) {
	char *description = execution->description;
	if (execution->state == PLANNER_FAILED && execution->disposition != PLANNER_NONE) {
		const char *prefix = disposition_texts[execution->disposition];
		size_t length = strlen(prefix);
		if (!strcmp(description, prefix)) {
			description[0] = 0;
		} else if (!strncmp(description, prefix, length) && description[length] == ':') {
			const char *rest = description + length + 1;
			while (is_blank(*rest)) {
				rest++;
			}
			memmove(description, rest, strlen(rest) + 1);
		}
	} else if (execution->state == PLANNER_UNPLANNED) {
		if (!strcmp(description, "not required")) {
			description[0] = 0;
		} else {
			strip_suffix(description, ", not required");
		}
		if (execution->returns > 0) {
			char count[32];
			format_return_count(execution->returns, count, sizeof(count));
			if (strip_suffix(description, count)) {
				size_t length = strlen(description);
				while (length > 0 && is_blank(description[length - 1])) {
					description[--length] = 0;
				}
			}
		}
	}
}

static bool parse_execution_line(char *value, planner_task *task, int line, char *error, size_t error_size) {
	char *fields[7];
	char *p = value;
	for (int i = 0; i < 7; i++) {
		while (is_blank(*p)) {
			p++;
		}
		if (*p == 0) {
			set_error(error, error_size, line, "@execution", "too few fields");
			return false;
		}
		fields[i] = p;
		while (*p && !is_blank(*p)) {
			p++;
		}
		if (*p) {
			*p++ = 0;
		}
	}
	while (is_blank(*p)) {
		p++;
	}
	char uuid[PLANNER_UUID_SIZE];
	if (!planner_parse_uuid(fields[0], uuid)) {
		set_error(error, error_size, line, "@execution", "invalid UUID '%s'", fields[0]);
		return false;
	}
	for (int i = 0; i < task->execution_count; i++) {
		if (!strcmp(task->execution[i].uuid, uuid)) {
			set_error(error, error_size, line, "@execution", "duplicate execution %s", uuid);
			return false;
		}
	}
	time_t timestamp, start, end, latest;
	if (!parse_time_field(fields[1], &timestamp) || !parse_time_field(fields[3], &start) || !parse_time_field(fields[4], &end) || !parse_time_field(fields[5], &latest)) {
		set_error(error, error_size, line, "@execution", "invalid timestamp");
		return false;
	}
	planner_execution_state state;
	if (!parse_execution_state(fields[2], &state)) {
		set_error(error, error_size, line, "@execution", "unknown state '%s'", fields[2]);
		return false;
	}
	bool flip = false;
	if (strcmp(fields[6], "-")) {
		char *flag = fields[6];
		while (flag != NULL) {
			char *comma = strchr(flag, ',');
			if (comma != NULL) {
				*comma = 0;
			}
			if (!strcmp(flag, "flip")) {
				flip = true;
			} else {
				set_error(error, error_size, line, "@execution", "unknown flag '%s'", flag);
				return false;
			}
			flag = comma != NULL ? comma + 1 : NULL;
		}
	}
	planner_execution *execution = planner_task_add_execution(task, state);
	strcpy(execution->uuid, uuid);
	execution->timestamp = timestamp;
	execution->start = start;
	execution->end = end;
	execution->latest = latest;
	execution->flip = flip;
	copy_description(execution->description, p);
	return true;
}

// Coordinates at the precision of their canonical output, so a value does not change across a save and load.
static void round_position(double *ra, double *dec) {
	*ra = (double)(llround(*ra * 36000.0) % 864000) / 36000.0;
	*dec = (double)llround(*dec * 3600.0) / 3600.0;
}

// The position of an execution as its @position line keeps it, or none with NULL or without a position.
void planner_execution_set_position(planner_execution *execution, const planner_position *position) {
	execution->has_position = position != NULL && position->valid;
	execution->ra = execution->has_position ? position->ra : 0;
	execution->dec = execution->has_position ? position->dec : 0;
	round_position(&execution->ra, &execution->dec);
}

// @position <uuid> <ra> <dec>, once for an execution that is already read.
static bool parse_position_line(char *value, planner_task *task, int line, char *error, size_t error_size) {
	char *tokens[3];
	char uuid[PLANNER_UUID_SIZE];
	if (split_tokens(value, tokens, 3) != 3) {
		set_error(error, error_size, line, "@position", "expected <uuid> <ra> <dec>");
		return false;
	}
	if (!planner_parse_uuid(tokens[0], uuid)) {
		set_error(error, error_size, line, "@position", "invalid UUID '%s'", tokens[0]);
		return false;
	}
	planner_execution *execution = NULL;
	for (int i = 0; i < task->execution_count && execution == NULL; i++) {
		if (!strcmp(task->execution[i].uuid, uuid)) {
			execution = task->execution + i;
		}
	}
	if (execution == NULL) {
		set_error(error, error_size, line, "@position", "no execution %s", uuid);
		return false;
	}
	if (execution->has_position) {
		set_error(error, error_size, line, "@position", "duplicate position %s", uuid);
		return false;
	}
	double ra, dec;
	if (!parse_sexagesimal(tokens[1], &ra) || ra < 0 || ra >= 24 || !parse_sexagesimal(tokens[2], &dec) || dec < -90 || dec > 90) {
		set_error(error, error_size, line, "@position", "invalid position '%s %s'", tokens[1], tokens[2]);
		return false;
	}
	execution->has_position = true;
	execution->ra = ra;
	execution->dec = dec;
	round_position(&execution->ra, &execution->dec);
	return true;
}

static bool parse_record_line(char *value, planner_task *task, bool *seen, int line, char *error, size_t error_size) {
	char *tokens[10];
	int count = split_tokens(value, tokens, 9);
	if (count < 1 || count > 9) {
		set_error(error, error_size, line, "@record", "malformed record");
		return false;
	}
	char uuid[PLANNER_UUID_SIZE];
	if (!planner_parse_uuid(tokens[0], uuid)) {
		set_error(error, error_size, line, "@record", "invalid UUID '%s'", tokens[0]);
		return false;
	}
	int index = -1;
	for (int i = 0; i < task->execution_count; i++) {
		if (!strcmp(task->execution[i].uuid, uuid)) {
			index = i;
			break;
		}
	}
	if (index < 0) {
		set_error(error, error_size, line, "@record", "no execution %s", uuid);
		return false;
	}
	if (seen[index]) {
		set_error(error, error_size, line, "@record", "duplicate record %s", uuid);
		return false;
	}
	seen[index] = true;
	planner_execution *execution = task->execution + index;
	for (int i = 1; i < count; i++) {
		char *equals = strchr(tokens[i], '=');
		if (equals == NULL) {
			set_error(error, error_size, line, "@record", "malformed field '%s'", tokens[i]);
			return false;
		}
		*equals = 0;
		const char *field = tokens[i];
		const char *field_value = equals + 1;
		bool ok = true;
		if (!strcmp(field, "disposition")) {
			ok = false;
			for (int d = 0; d <= PLANNER_CANCELLED; d++) {
				if (!strcmp(field_value, disposition_names[d])) {
					execution->disposition = (planner_disposition)d;
					ok = true;
				}
			}
		} else if (!strcmp(field, "started")) {
			ok = parse_time_field(field_value, &execution->started);
		} else if (!strcmp(field, "latest")) {
			ok = parse_time_field(field_value, &execution->latest);
		} else if (!strcmp(field, "returned")) {
			ok = parse_time_field(field_value, &execution->returned);
		} else if (!strcmp(field, "returns")) {
			ok = parse_integer(field_value, &execution->returns) && execution->returns >= 0;
		} else if (!strcmp(field, "ran")) {
			execution->ran = 0;
			if (strcmp(field_value, "-")) {
				ok = parse_decimal(field_value, &execution->ran) && execution->ran >= 0;
			}
		} else if (!strcmp(field, "body")) {
			ok = parse_hex32(field_value, &execution->body);
		} else {
			set_error(error, error_size, line, "@record", "unknown field '%s'", field);
			return false;
		}
		if (!ok) {
			set_error(error, error_size, line, "@record", "invalid %s '%s'", field, field_value);
			return false;
		}
	}
	if (execution->disposition != PLANNER_NONE && execution->state != PLANNER_FAILED) {
		set_error(error, error_size, line, "@record", "disposition of a record that is not FAILED");
		return false;
	}
	return true;
}

// The slow= field of @estimate: "-" without slow steps, otherwise TYPE:count pairs joined by commas (6.6).
static bool parse_slow_counts(char *text, double counts[PLANNER_SLOW_COUNT]) {
	for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
		counts[i] = 0;
	}
	if (!strcmp(text, "-")) {
		return true;
	}
	char *pair = text;
	while (pair != NULL) {
		char *next = strchr(pair, ',');
		if (next != NULL) {
			*next++ = 0;
		}
		char *colon = strchr(pair, ':');
		if (colon == NULL) {
			return false;
		}
		*colon = 0;
		int type = -1;
		for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
			if (!strcmp(pair, planner_slow_names[i])) {
				type = i;
			}
		}
		if (type < 0 || !parse_decimal(colon + 1, counts + type) || counts[type] < 0) {
			return false;
		}
		pair = next;
	}
	return true;
}

static bool parse_estimate_line(char *value, planner_task *task, int line, char *error, size_t error_size) {
	char *p = value;
	char *tokens[2];
	for (int i = 0; i < 2; i++) {
		while (is_blank(*p)) {
			p++;
		}
		if (*p == 0) {
			set_error(error, error_size, line, "@estimate", "too few fields");
			return false;
		}
		tokens[i] = p;
		while (*p && !is_blank(*p)) {
			p++;
		}
		if (*p) {
			*p++ = 0;
		}
	}
	while (is_blank(*p)) {
		p++;
	}
	if (!parse_hex32(tokens[0], &task->estimate_body)) {
		set_error(error, error_size, line, "@estimate", "invalid body hash '%s'", tokens[0]);
		return false;
	}
	if (!strcmp(tokens[1], "unknown")) {
		task->estimate_state = PLANNER_ESTIMATE_UNKNOWN;
	} else if (!strcmp(tokens[1], "error")) {
		task->estimate_state = PLANNER_ESTIMATE_SCRIPT_ERROR;
	} else if (parse_decimal(tokens[1], &task->estimate) && task->estimate > 0) {
		task->estimate_state = PLANNER_ESTIMATE_KNOWN;
		// The counts the duration is computed from with the current overheads (6.6). A line without them, written by an
		// earlier version, gives no known estimate: the body is estimated again.
		if (*p == 0) {
			task->estimate_state = PLANNER_ESTIMATE_NONE;
			task->estimate = 0;
			return true;
		}
		const char *names[] = { "exposure=", "frames=", "operations=", "waits=" };
		double *counts[] = { &task->estimate_exposure, &task->estimate_frames, &task->estimate_operations, &task->estimate_waits };
		for (int i = 0; i < 4; i++) {
			while (is_blank(*p)) {
				p++;
			}
			char *field = p;
			while (*p && !is_blank(*p)) {
				p++;
			}
			if (*p) {
				*p++ = 0;
			}
			size_t length = strlen(names[i]);
			if (strncmp(field, names[i], length) || !parse_decimal(field + length, counts[i]) || *counts[i] < 0) {
				set_error(error, error_size, line, "@estimate", "invalid count '%s'", field);
				return false;
			}
		}
		while (is_blank(*p)) {
			p++;
		}
		// The counts of the slow steps. A line without them, written by an earlier version whose operations included the
		// slow steps, gives no known estimate: the body is estimated again.
		if (*p == 0) {
			task->estimate_state = PLANNER_ESTIMATE_NONE;
			task->estimate = 0;
			return true;
		}
		char *field = p;
		while (*p && !is_blank(*p)) {
			p++;
		}
		if (*p) {
			*p++ = 0;
		}
		if (strncmp(field, "slow=", 5) || !parse_slow_counts(field + 5, task->estimate_slow)) {
			set_error(error, error_size, line, "@estimate", "invalid count '%s'", field);
			return false;
		}
		while (is_blank(*p)) {
			p++;
		}
		if (*p) {
			set_error(error, error_size, line, "@estimate", "unexpected '%s'", p);
			return false;
		}
		return true;
	} else {
		set_error(error, error_size, line, "@estimate", "invalid duration '%s'", tokens[1]);
		return false;
	}
	copy_description(task->estimate_message, p);
	return true;
}

static bool parse_window(char **tokens, int count, planner_task *task, int line, char *error, size_t error_size) {
	if (count != 2) {
		set_error(error, error_size, line, "@window", "expected <start> <end>");
		return false;
	}
	long start_seconds, end_seconds;
	bool start_clock = parse_clock(tokens[0], false, &start_seconds);
	bool end_clock = parse_clock(tokens[1], false, &end_seconds);
	if (start_clock || end_clock) {
		if (!start_clock || !end_clock) {
			set_error(error, error_size, line, "@window", "both ends must use the same form");
			return false;
		}
		if (start_seconds >= 86400 || end_seconds >= 86400) {
			set_error(error, error_size, line, "@window", "time of day out of range 00:00..23:59");
			return false;
		}
		if (start_seconds == end_seconds) {
			set_error(error, error_size, line, "@window", "the nightly window is empty");
			return false;
		}
		task->window_nightly = true;
		task->nightly_start = (int)(start_seconds / 60);
		task->nightly_end = (int)(end_seconds / 60);
		return true;
	}
	time_t start = 0, end = 0;
	bool has_start = strcmp(tokens[0], "-") != 0;
	bool has_end = strcmp(tokens[1], "-") != 0;
	if ((has_start && !planner_parse_timestamp(tokens[0], &start)) || (has_end && !planner_parse_timestamp(tokens[1], &end))) {
		set_error(error, error_size, line, "@window", "expected YYYY-MM-DDTHH:MM:SSZ, - or HH:MM");
		return false;
	}
	if (has_start && has_end && end <= start) {
		set_error(error, error_size, line, "@window", "the end is not after the start");
		return false;
	}
	task->has_window_start = has_start;
	task->has_window_end = has_end;
	task->window_start = start;
	task->window_end = end;
	return true;
}

static bool parse_number_in(const char *text, double min, double max, double *value) {
	return parse_decimal(text, value) && *value >= min && *value <= max;
}

// @motion <ra_rate> <dec_rate> <unit>, the rates at the precision of their canonical output.
static bool parse_motion(char *value, planner_task *task) {
	char *tokens[3];
	if (split_tokens(value, tokens, 3) != 3) {
		return false;
	}
	double *rates[] = { &task->ra_rate, &task->dec_rate };
	for (int unit = 0; unit < 3; unit++) {
		char name[16], text[64];
		snprintf(name, sizeof(name), "arcsec/%s", rate_units[unit]);
		if (!equals_ignore_case(tokens[2], name)) {
			continue;
		}
		double limit = PLANNER_MAX_RATE * rate_unit_seconds[unit];
		for (int i = 0; i < 2; i++) {
			if (!parse_number_in(tokens[i], -limit, limit, rates[i])) {
				return false;
			}
			format_number(*rates[i], text, sizeof(text));
			parse_decimal(text, rates[i]);
		}
		strcpy(task->rate_unit, rate_units[unit]);
		task->has_motion = true;
		return true;
	}
	return false;
}

// A date of @orbit in TT: YYYY-MM-DD with an optional fraction of the day, or a Julian day.
static bool parse_orbit_date(const char *text, double *jd) {
	const char *end;
	if (count_digits(text, &end) != 4 || *end != '-') {
		return parse_number_in(text, 2000000, 4000000, jd);
	}
	const char *month_text = end + 1, *day_text;
	if (count_digits(month_text, &day_text) != 2 || *day_text != '-') {
		return false;
	}
	day_text++;
	if (count_digits(day_text, &end) != 2) {
		return false;
	}
	static const int month_days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	int year = atoi(text), month = atoi(month_text);
	double day;
	if (year < 1000 || year > 2999 || month < 1 || month > 12) {
		return false;
	}
	bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0 || year < 1583);
	int days = month_days[month - 1] + (month == 2 && leap ? 1 : 0);
	if (!parse_number_in(day_text, 1, days + 1, &day) || day >= days + 1) {
		return false;
	}
	*jd = indigocat_calendar_to_jd(year, month, day);
	return true;
}

// The keyword forms of @orbit: pairs of a name and a value, the first one q or a, the others in any order.
static bool parse_orbit_pairs(char *value, indigocat_orbit_elements_s *elements) {
	enum { ORBIT_Q = 0, ORBIT_A, ORBIT_E, ORBIT_I, ORBIT_NODE, ORBIT_PERI, ORBIT_T, ORBIT_M, ORBIT_EPOCH, ORBIT_COUNT };
	static const struct {
		const char *name;
		double min, max;
	} pairs[ORBIT_COUNT] = { { "q", 0, 1000000 }, { "a", 0, 1000000 }, { "e", 0, 100 }, { "i", 0, 180 }, { "node", -360, 360 }, { "peri", -360, 360 }, { "T", 0, 0 }, { "M", -360, 360 }, { "epoch", 0, 0 } };
	const unsigned common = 1u << ORBIT_E | 1u << ORBIT_I | 1u << ORBIT_NODE | 1u << ORBIT_PERI;
	const unsigned perihelion = common | 1u << ORBIT_Q | 1u << ORBIT_T, mean = common | 1u << ORBIT_A | 1u << ORBIT_M | 1u << ORBIT_EPOCH;
	char *tokens[2 * ORBIT_COUNT];
	double values[ORBIT_COUNT] = { 0 };
	unsigned seen = 0;
	int count = split_tokens(value, tokens, 2 * ORBIT_COUNT);
	if (count > 2 * ORBIT_COUNT || count % 2 != 0) {
		return false;
	}
	for (int i = 0; i < count; i += 2) {
		int key = 0;
		while (key < ORBIT_COUNT && !equals_ignore_case(tokens[i], pairs[key].name)) {
			key++;
		}
		if (key == ORBIT_COUNT || (seen & 1u << key)) {
			return false;
		}
		seen |= 1u << key;
		if (key == ORBIT_T || key == ORBIT_EPOCH) {
			if (!parse_orbit_date(tokens[i + 1], values + key)) {
				return false;
			}
		} else if (!parse_number_in(tokens[i + 1], pairs[key].min, pairs[key].max, values + key)) {
			return false;
		}
	}
	if (seen == mean) {
		return indigocat_orbit_from_mean_anomaly(values[ORBIT_A], values[ORBIT_E], values[ORBIT_I], values[ORBIT_NODE], values[ORBIT_PERI], values[ORBIT_M], values[ORBIT_EPOCH], elements);
	}
	if ((seen & ~(1u << ORBIT_EPOCH)) != perihelion) {
		return false;
	}
	memset(elements, 0, sizeof(*elements));
	elements->q = values[ORBIT_Q];
	elements->e = values[ORBIT_E];
	elements->i = values[ORBIT_I];
	elements->node = values[ORBIT_NODE];
	elements->peri = values[ORBIT_PERI];
	elements->tp = values[ORBIT_T];
	elements->epoch = values[ORBIT_EPOCH];
	return true;
}

// @orbit: one line of MPCORB.DAT or CometEls.txt, or elements by keyword. The text is kept as written.
static bool parse_orbit(const char *value, planner_task *task) {
	char text[PLANNER_MAX_ORBIT_LENGTH + 1];
	size_t length = strlen(value);
	if (length > PLANNER_MAX_ORBIT_LENGTH) {
		return false;
	}
	for (size_t i = 0; i <= length; i++) {
		text[i] = value[i] == '\t' ? ' ' : value[i];
	}
	if (!valid_utf8_text(text)) {
		return false;
	}
	indigocat_orbit_elements_s elements;
	bool pairs = strchr("qQaA", *text) != NULL && text[0] != 0 && text[1] == ' ';
	if (!(pairs ? parse_orbit_pairs(text, &elements) : indigocat_orbit_parse_mpc(text, &elements)) || !indigocat_orbit_prepare(&elements, &task->orbit)) {
		return false;
	}
	strcpy(task->orbit_text, value);
	task->has_orbit = true;
	return true;
}

static bool parse_editable(key_id key, char *value, planner_task *task, int line, char *error, size_t error_size) {
	char name[64];
	snprintf(name, sizeof(name), "@%s", keys[key].name);
	char *tokens[PLANNER_TRIGGER_COUNT + 2];
	int count;
	long seconds;
	switch (key) {
		case KEY_TASK:
			if (!planner_parse_uuid(value, task->uuid)) {
				set_error(error, error_size, line, name, "invalid UUID '%s'", value);
				return false;
			}
			return true;
		case KEY_NAME:
			if (strlen(value) > PLANNER_MAX_NAME_LENGTH) {
				set_error(error, error_size, line, name, "longer than %d characters", PLANNER_MAX_NAME_LENGTH);
				return false;
			}
			if (!valid_utf8_text(value)) {
				set_error(error, error_size, line, name, "control character or invalid UTF-8");
				return false;
			}
			strcpy(task->name, value);
			return true;
		case KEY_KIND:
			return true;
		case KEY_ENABLED:
			if (equals_ignore_case(value, "yes")) {
				task->enabled = true;
			} else if (equals_ignore_case(value, "no")) {
				task->enabled = false;
			} else {
				set_error(error, error_size, line, name, "expected yes or no");
				return false;
			}
			return true;
		case KEY_DEFAULTS:
			if (equals_ignore_case(value, "yes")) {
				task->defaults = true;
			} else if (equals_ignore_case(value, "no")) {
				task->defaults = false;
			} else {
				set_error(error, error_size, line, name, "expected yes or no");
				return false;
			}
			return true;
		case KEY_PRIORITY:
			if (!parse_integer(value, &task->priority) || task->priority < -1000 || task->priority > 1000) {
				set_error(error, error_size, line, name, "expected an integer -1000..1000");
				return false;
			}
			return true;
		case KEY_EXECUTIONS:
			count = split_tokens(value, tokens, 3);
			if ((count != 1 && count != 3) || !parse_integer(tokens[0], &task->executions) || task->executions < 1 || task->executions > 1000) {
				set_error(error, error_size, line, name, "expected <N> [every <minutes>] with N 1..1000");
				return false;
			}
			if (count == 3 && (!equals_ignore_case(tokens[1], "every") || !parse_number_in(tokens[2], 0, 1e9, &task->spacing))) {
				set_error(error, error_size, line, name, "expected every <minutes> with minutes >= 0");
				return false;
			}
			return true;
		case KEY_RETRY:
			count = split_tokens(value, tokens, 3);
			if ((count != 1 && count != 3) || !parse_integer(tokens[0], &task->retry) || task->retry < 0 || task->retry > 100) {
				set_error(error, error_size, line, name, "expected <count> [after <minutes>] with count 0..100");
				return false;
			}
			if (count == 3 && (!equals_ignore_case(tokens[1], "after") || !parse_number_in(tokens[2], 0, 1e9, &task->retry_after))) {
				set_error(error, error_size, line, name, "expected after <minutes> with minutes >= 0");
				return false;
			}
			return true;
		case KEY_DURATION:
			if (strchr(value, ':')) {
				if (!parse_clock(value, true, &seconds)) {
					set_error(error, error_size, line, name, "expected <minutes> or HH:MM[:SS]");
					return false;
				}
				task->duration_set = (double)seconds;
			} else {
				double minutes;
				if (!parse_decimal(value, &minutes)) {
					set_error(error, error_size, line, name, "expected <minutes> or HH:MM[:SS]");
					return false;
				}
				task->duration_set = round(minutes * 60.0);
			}
			if (task->duration_set <= 0 || task->duration_set > 86400) {
				set_error(error, error_size, line, name, "must be above 0 and at most 24 h");
				return false;
			}
			return true;
		case KEY_TARGET:
			count = split_tokens(value, tokens, 2);
			if (count != 2) {
				set_error(error, error_size, line, name, "expected <ra> <dec>");
				return false;
			}
			if (!parse_sexagesimal(tokens[0], &task->ra) || task->ra < 0 || task->ra >= 24) {
				set_error(error, error_size, line, name, "RA must be 0..24 h");
				return false;
			}
			if (!parse_sexagesimal(tokens[1], &task->dec) || task->dec < -90 || task->dec > 90) {
				set_error(error, error_size, line, name, "Dec must be -90..90°");
				return false;
			}
			round_position(&task->ra, &task->dec);
			task->has_target = true;
			return true;
		case KEY_MOTION:
			if (!parse_motion(value, task)) {
				set_error(error, error_size, line, name, "expected '<ra_rate> <dec_rate> <unit>' with rates of at most 3600 arcsec/s and the unit arcsec/s, arcsec/min or arcsec/h");
				return false;
			}
			return true;
		case KEY_ORBIT:
			if (!parse_orbit(value, task)) {
				set_error(error, error_size, line, name, "expected an MPC one-line orbit (MPCORB.DAT or CometEls.txt), 'q AU e ecc i deg node deg peri deg T date [epoch date]' or 'a AU e ecc i deg node deg peri deg M deg epoch date'");
				return false;
			}
			return true;
		case KEY_ALTITUDE:
			count = split_tokens(value, tokens, 2);
			if (count < 1 || count > 2 || !parse_number_in(tokens[0], 0, 90, &task->altitude_min) || (count == 2 && !parse_number_in(tokens[1], 0, 90, &task->altitude_max))) {
				set_error(error, error_size, line, name, "expected <min> [<max>] in degrees 0..90");
				return false;
			}
			task->has_altitude = true;
			task->has_altitude_max = count == 2;
			return true;
		case KEY_AIRMASS:
			if (!parse_number_in(value, 1, 1e9, &task->airmass)) {
				set_error(error, error_size, line, name, "expected a number >= 1");
				return false;
			}
			task->has_airmass = true;
			return true;
		case KEY_HOUR_ANGLE:
			count = split_tokens(value, tokens, 2);
			if (count != 2 || !parse_number_in(tokens[0], -12, 12, &task->hour_angle_from) || !parse_number_in(tokens[1], -12, 12, &task->hour_angle_to)) {
				set_error(error, error_size, line, name, "expected <from> <to> in hours -12..12");
				return false;
			}
			task->has_hour_angle = true;
			return true;
		case KEY_MOON_SEPARATION:
			count = split_tokens(value, tokens, 3);
			if ((count != 1 && count != 3) || !parse_number_in(tokens[0], 0, 180, &task->moon_separation)) {
				set_error(error, error_size, line, name, "expected <degrees> [width <days>] with degrees 0..180");
				return false;
			}
			if (count == 3 && (!equals_ignore_case(tokens[1], "width") || !parse_number_in(tokens[2], 0.5, 30, &task->moon_width))) {
				set_error(error, error_size, line, name, "expected width <days> with days 0.5..30");
				return false;
			}
			task->has_moon_separation = true;
			task->has_moon_width = count == 3;
			return true;
		case KEY_MOON_ILLUMINATION:
			if (!parse_number_in(value, 0, 100, &task->moon_illumination)) {
				set_error(error, error_size, line, name, "expected percent 0..100");
				return false;
			}
			task->has_moon_illumination = true;
			return true;
		case KEY_TWILIGHT:
			for (int i = 0; i < 4; i++) {
				if (equals_ignore_case(value, twilight_names[i])) {
					task->twilight = (planner_twilight)i;
					return true;
				}
			}
			if (!parse_number_in(value, -90, 90, &task->twilight_altitude)) {
				set_error(error, error_size, line, name, "expected civil, nautical, astronomical, none or degrees -90..90");
				return false;
			}
			task->twilight = PLANNER_TWILIGHT_DEGREES;
			return true;
		case KEY_WINDOW:
			count = split_tokens(value, tokens, 2);
			return parse_window(tokens, count, task, line, error, error_size);
		case KEY_INTERRUPT:
			for (int i = 0; i < 2; i++) {
				if (equals_ignore_case(value, interrupt_names[i])) {
					task->interrupt = (planner_interrupt)i;
					return true;
				}
			}
			set_error(error, error_size, line, name, "expected after_current or abort_current");
			return false;
		case KEY_TRIGGER:
			count = split_tokens(value, tokens, PLANNER_TRIGGER_COUNT + 1);
			if (count == 0) {
				set_error(error, error_size, line, name, "no trigger given");
				return false;
			}
			for (int i = 0; i < count; i++) {
				int trigger = -1;
				for (int j = 0; j < PLANNER_TRIGGER_COUNT; j++) {
					if (equals_ignore_case(tokens[i], trigger_names[j])) {
						trigger = j;
						break;
					}
				}
				if (trigger < 0) {
					set_error(error, error_size, line, name, "unknown trigger '%s'", tokens[i]);
					return false;
				}
				if (task->trigger_mask & (1u << trigger)) {
					set_error(error, error_size, line, name, "repeated trigger %s", trigger_names[trigger]);
					return false;
				}
				task->trigger_mask |= 1u << trigger;
			}
			task->has_trigger = true;
			return true;
		default:
			return true;
	}
}

static bool parse_store_line(key_id key, char *value, planner_task *task, bool *record_seen, int line, char *error, size_t error_size) {
	switch (key) {
		case KEY_CREATED:
			if (!planner_parse_timestamp(value, &task->created)) {
				set_error(error, error_size, line, "@created", "expected YYYY-MM-DDTHH:MM:SSZ");
				return false;
			}
			return true;
		case KEY_LAST_EVENT: {
			if (!strcmp(value, "-")) {
				task->last_event_time = 0;
				task->last_event[0] = 0;
				return true;
			}
			char *space = value;
			while (*space && !is_blank(*space)) {
				space++;
			}
			char *text = space;
			if (*space) {
				*space = 0;
				text = space + 1;
				while (is_blank(*text)) {
					text++;
				}
			}
			if (!planner_parse_timestamp(value, &task->last_event_time)) {
				set_error(error, error_size, line, "@last_event", "expected <timestamp> <text>");
				return false;
			}
			copy_description(task->last_event, text);
			return true;
		}
		case KEY_EXECUTION:
			return parse_execution_line(value, task, line, error, error_size);
		case KEY_POSITION:
			return parse_position_line(value, task, line, error, error_size);
		case KEY_RECORD:
			return parse_record_line(value, task, record_seen, line, error, error_size);
		case KEY_ESTIMATE:
			return parse_estimate_line(value, task, line, error, error_size);
		default:
			return true;
	}
}

// Splits the normalized text into header lines and the body (3.1). Returns the offset of the body.
static int collect_header(char *text, header_line **lines, int *line_count, int *body_line) {
	int allocated = 0;
	int line = 1;
	char *p = text;
	*lines = NULL;
	*line_count = 0;
	while (*p) {
		char *end = strchr(p, '\n');
		char *next = end ? end + 1 : p + strlen(p);
		if (p[0] != '/' || p[1] != '/') {
			break;
		}
		char *q = p + 2;
		while (q < next && is_blank(*q)) {
			q++;
		}
		bool empty_comment = q == next || *q == '\n';
		if (!empty_comment && *q != '@') {
			break;
		}
		if (!empty_comment) {
			if (end) {
				*end = 0;
			}
			q++;
			char *key_start = q;
			while (isalnum((unsigned char)*q) || *q == '_') {
				q++;
			}
			if (*line_count == allocated) {
				allocated = allocated ? allocated * 2 : 32;
				*lines = indigo_safe_realloc(*lines, allocated * sizeof(header_line));
			}
			header_line *header = *lines + (*line_count)++;
			memset(header, 0, sizeof(header_line));
			header->line = line;
			size_t key_length = q - key_start;
			if (key_length >= sizeof(header->key_text)) {
				key_length = sizeof(header->key_text) - 1;
			}
			memcpy(header->key_text, key_start, key_length);
			header->key_text[key_length] = 0;
			for (char *k = header->key_text; *k; k++) {
				*k = (char)tolower((unsigned char)*k);
			}
			if (key_length == 0 || (*q && !is_blank(*q))) {
				header->malformed = true;
				header->key = KEY_UNKNOWN;
			} else {
				header->key = find_key(header->key_text);
			}
			while (is_blank(*q)) {
				q++;
			}
			char *value_end = q + strlen(q);
			while (value_end > q && is_blank(value_end[-1])) {
				value_end--;
			}
			*value_end = 0;
			header->value = q;
		}
		p = next;
		line++;
	}
	// One empty line after the header separates it from the body.
	if (*p) {
		char *end = strchr(p, '\n');
		char *q = p;
		while (is_blank(*q)) {
			q++;
		}
		if (*q == '\n' || *q == 0) {
			p = end ? end + 1 : q;
			line++;
		}
	}
	*body_line = line;
	return (int)(p - text);
}

// Applies the defaults that depend on other keys.
static void finish_defaults(planner_task *task, bool has_twilight) {
	if (!has_twilight) {
		task->twilight = planner_task_has_position(task) ? PLANNER_TWILIGHT_ASTRONOMICAL : PLANNER_TWILIGHT_NONE;
	}
}

// The problem of a key at a line that follows a key it excludes, or NULL.
static const char *exclusive_keys(key_id key, int line, const int *first_line) {
	int target = first_line[KEY_TARGET], motion = first_line[KEY_MOTION], orbit = first_line[KEY_ORBIT];
	if ((key == KEY_ORBIT && target && target < line) || (key == KEY_TARGET && orbit && orbit < line)) {
		return "@orbit and @target are exclusive";
	}
	if ((key == KEY_ORBIT && motion && motion < line) || (key == KEY_MOTION && orbit && orbit < line)) {
		return "@orbit and @motion are exclusive, the motion is computed from the orbit";
	}
	return NULL;
}

static size_t text_size(const planner_task *task);

bool planner_task_parse(const char *source, planner_parse_mode mode, planner_task *task, char *error, size_t error_size) {
	if (error != NULL && error_size > 0) {
		*error = 0;
	}
	if (!strncmp(source, "\xEF\xBB\xBF", 3)) {
		source += 3;
	}
	// CRLF is normalized to LF.
	size_t source_length = strlen(source);
	char *text = indigo_safe_malloc(source_length + 1);
	size_t length = 0;
	for (size_t i = 0; i < source_length; i++) {
		if (source[i] == '\r' && source[i + 1] == '\n') {
			continue;
		}
		text[length++] = source[i];
	}
	text[length] = 0;
	header_line *lines;
	int line_count, body_line;
	int body_offset = collect_header(text, &lines, &line_count, &body_line);
	int first_line[KEY_COUNT] = { 0 };
	planner_task_kind kind = PLANNER_ORDINARY;
	bool kind_valid = true;
	int kind_line = 0;
	// Pass 1: presence of keys and the kind, which decides which keys are allowed.
	for (int i = 0; i < line_count; i++) {
		header_line *header = lines + i;
		if (header->key == KEY_UNKNOWN) {
			continue;
		}
		if (!first_line[header->key]) {
			first_line[header->key] = header->line;
		}
		if (header->key == KEY_KIND && kind_line == 0) {
			kind_line = header->line;
			kind_valid = parse_kind(header->value, &kind);
		}
	}
	task->kind = kind_valid ? kind : PLANNER_ORDINARY;
	task->kind_line = kind_line;
	task->task_line = first_line[KEY_TASK];
	// A valid @task is reported even when the text is refused later.
	if (first_line[KEY_TASK]) {
		for (int i = 0; i < line_count; i++) {
			if (lines[i].key == KEY_TASK) {
				planner_parse_uuid(lines[i].value, task->uuid);
				break;
			}
		}
	}
	bool *record_seen = NULL;
	// Pass 2: every line in order, the first error wins.
	for (int i = 0; i < line_count; i++) {
		header_line *header = lines + i;
		char name[80];
		snprintf(name, sizeof(name), "@%s", header->key_text);
		if (header->key == KEY_UNKNOWN) {
			set_error(error, error_size, header->line, name, header->malformed ? "malformed key" : "unknown key");
			continue;
		}
		key_class class = keys[header->key].class;
		if (class == KEY_STORE_ONLY && mode == PLANNER_PARSE_CLIENT) {
			set_error(error, error_size, header->line, name, "unknown key");
			continue;
		}
		if (class == KEY_READ_ONLY && mode == PLANNER_PARSE_CLIENT) {
			continue;
		}
		if (header->key != KEY_EXECUTION && header->key != KEY_POSITION && header->key != KEY_RECORD && first_line[header->key] != header->line) {
			set_error(error, error_size, header->line, name, "duplicated key");
			continue;
		}
		if (class == KEY_EDITABLE) {
			if (!(keys[header->key].kinds & kind_mask(task->kind))) {
				set_error(error, error_size, header->line, name, "not allowed for %s %s task", task->kind == PLANNER_HOOK ? "a" : "an", kind_names[task->kind]);
				continue;
			}
			if (header->key == KEY_KIND && !kind_valid) {
				set_error(error, error_size, header->line, name, "expected ordinary, urgent or hook");
				continue;
			}
			bool needs_target = header->key == KEY_ALTITUDE || header->key == KEY_AIRMASS || header->key == KEY_HOUR_ANGLE || header->key == KEY_MOON_SEPARATION;
			if (needs_target && !first_line[KEY_TARGET] && !first_line[KEY_ORBIT]) {
				set_error(error, error_size, header->line, name, "requires @target or @orbit");
				continue;
			}
			// Keys that exclude each other are reported at the later line.
			const char *conflict = exclusive_keys(header->key, header->line, first_line);
			if (conflict != NULL) {
				set_error(error, error_size, header->line, name, "%s", conflict);
				continue;
			}
			if (header->key == KEY_MOTION && !first_line[KEY_TARGET] && !first_line[KEY_ORBIT]) {
				set_error(error, error_size, header->line, name, "requires @target");
				continue;
			}
			parse_editable(header->key, header->value, task, header->line, error, error_size);
		} else {
			if (header->key == KEY_RECORD && record_seen == NULL) {
				record_seen = indigo_safe_malloc((task->execution_count + 1) * sizeof(bool));
			}
			if (header->key == KEY_EXECUTION && record_seen != NULL) {
				set_error(error, error_size, header->line, name, "after a @record line");
				continue;
			}
			parse_store_line(header->key, header->value, task, record_seen, header->line, error, error_size);
		}
	}
	finish_defaults(task, first_line[KEY_TWILIGHT] != 0);
	const char *body = text + body_offset;
	const char *b = body;
	while (*b && isspace((unsigned char)*b)) {
		b++;
	}
	if (*b == 0) {
		set_error(error, error_size, body_line, "body", "empty body");
	}
	for (int i = 0; i < task->execution_count; i++) {
		strip_description(task->execution + i);
	}
	indigo_safe_free(record_seen);
	indigo_safe_free(lines);
	// Trailing white space is dropped: the XML adapters and the configuration reader trim text values, so a body
	// that ended with a newline would come back changed from every XML client and from every restart.
	size_t body_length = strlen(body);
	while (body_length > 0 && isspace((unsigned char)body[body_length - 1])) {
		body_length--;
	}
	indigo_safe_free(task->body);
	task->body = indigo_safe_malloc(body_length + 1);
	memcpy(task->body, body, body_length);
	task->body[body_length] = 0;
	task->body_hash = planner_hash(task->body);
	if (text_size(task) > PLANNER_MAX_TASK_TEXT) {
		set_error(error, error_size, 1, "task", "header and body longer than %d bytes", PLANNER_MAX_TASK_TEXT);
	}
	// A record without a body hash of its own was planned or run with the current body.
	for (int i = 0; i < task->execution_count; i++) {
		if (task->execution[i].body == 0) {
			task->execution[i].body = task->body_hash;
		}
	}
	indigo_safe_free(text);
	return error == NULL || *error == 0;
}

// -------------------------------------------------------------------------------- Derived counts and state (4.2, 4.4)

static bool counts_towards_n(const planner_execution *execution) {
	return execution->state == PLANNER_FAILED && execution->disposition != PLANNER_RETRIED;
}

bool planner_record_has_data(const planner_execution *execution) {
	return execution->started != 0 || execution->returns > 0 || execution->state == PLANNER_SUCCEEDED || execution->state == PLANNER_FAILED || execution->state == PLANNER_RUNNING;
}

void planner_task_counts(const planner_task *task, planner_counts *counts) {
	memset(counts, 0, sizeof(planner_counts));
	for (int i = 0; i < task->execution_count; i++) {
		const planner_execution *execution = task->execution + i;
		switch (execution->state) {
			case PLANNER_SUCCEEDED:
				counts->succeeded++;
				break;
			case PLANNER_FAILED:
				if (counts_towards_n(execution)) {
					counts->counting_failed++;
				} else {
					counts->retried++;
				}
				break;
			case PLANNER_PLANNED:
				counts->planned++;
				break;
			case PLANNER_RUNNING:
				counts->running++;
				break;
			case PLANNER_UNPLANNED:
				counts->unplanned++;
				break;
		}
	}
	if (task->kind == PLANNER_HOOK) {
		return;
	}
	int outstanding = task->executions - counts->succeeded - counts->counting_failed - counts->planned - counts->running;
	counts->outstanding = outstanding > 0 ? outstanding : 0;
	counts->derived = counts->outstanding - (counts->unplanned < counts->outstanding ? counts->unplanned : counts->outstanding);
}

planner_execution_state planner_task_state(const planner_task *task) {
	planner_counts counts;
	planner_task_counts(task, &counts);
	if (counts.running > 0) {
		return PLANNER_RUNNING;
	}
	if (task->kind == PLANNER_HOOK) {
		for (int i = task->execution_count - 1; i >= 0; i--) {
			planner_execution_state state = task->execution[i].state;
			if (state == PLANNER_SUCCEEDED || state == PLANNER_FAILED) {
				return state;
			}
		}
		return PLANNER_UNPLANNED;
	}
	if (counts.succeeded >= task->executions) {
		return PLANNER_SUCCEEDED;
	}
	if (counts.outstanding == 0 && counts.planned == 0) {
		return PLANNER_FAILED;
	}
	if (counts.planned > 0) {
		return PLANNER_PLANNED;
	}
	return PLANNER_UNPLANNED;
}

// The task has a place in the sky, a fixed @target or an @orbit.
bool planner_task_has_position(const planner_task *task) {
	return task->has_target || task->has_orbit;
}

bool planner_task_is_running(const planner_task *task) {
	for (int i = 0; i < task->execution_count; i++) {
		if (task->execution[i].state == PLANNER_RUNNING) {
			return true;
		}
	}
	return false;
}

double planner_task_duration(const planner_task *task, planner_duration_source *source) {
	planner_duration_source result = PLANNER_DURATION_DEFAULT;
	double duration = PLANNER_DEFAULT_DURATION;
	if (task->duration_set > 0) {
		result = PLANNER_DURATION_SET;
		duration = task->duration_set;
	} else {
		bool measured = false;
		for (int i = task->execution_count - 1; i >= 0; i--) {
			const planner_execution *execution = task->execution + i;
			if (execution->state == PLANNER_SUCCEEDED && execution->body == task->body_hash && execution->ran > 0) {
				result = PLANNER_DURATION_MEASURED;
				duration = execution->ran;
				measured = true;
				break;
			}
		}
		// The estimate of a hook is only the validation of its task defaults, not a duration.
		if (!measured && task->kind != PLANNER_HOOK && task->estimate_state == PLANNER_ESTIMATE_KNOWN && task->estimate_body == task->body_hash) {
			result = PLANNER_DURATION_ESTIMATED;
			duration = task->estimate;
		}
	}
	if (source != NULL) {
		*source = result;
	}
	return duration;
}

void planner_task_reason(const planner_task *task, char *buffer, size_t size) {
	if (task->kind == PLANNER_HOOK) {
		if (planner_defaults_invalid(task)) {
			snprintf(buffer, size, "invalid defaults: %s", task->estimate_message);
		} else {
			snprintf(buffer, size, "%s", task->has_trigger ? task->reason : "no trigger");
		}
		return;
	}
	planner_counts counts;
	planner_task_counts(task, &counts);
	if (counts.outstanding == 0) {
		snprintf(buffer, size, "-");
	} else if (!task->enabled) {
		snprintf(buffer, size, "disabled");
	} else if (task->estimate_state == PLANNER_ESTIMATE_SCRIPT_ERROR && task->estimate_body == task->body_hash) {
		snprintf(buffer, size, "script error: %s", task->estimate_message);
	} else {
		snprintf(buffer, size, "%s", task->reason);
	}
}

// -------------------------------------------------------------------------------- Record transitions (4.2-4.8)

// 4.2: a withdrawn planned time records nothing; a record with data keeps its UUID, return time and reason.
void planner_task_withdraw(planner_task *task, int index) {
	planner_execution *execution = task->execution + index;
	if (execution->state != PLANNER_PLANNED) {
		return;
	}
	if (!planner_record_has_data(execution)) {
		remove_execution(task, index);
		return;
	}
	execution->state = PLANNER_UNPLANNED;
	execution->timestamp = execution->returned;
	execution->start = execution->end = execution->latest = 0;
	execution->flip = false;
	planner_execution_set_position(execution, NULL);
}

// 4.7: while S + C + R + P > N, the PLANNED record with the latest start is withdrawn.
void planner_task_withdraw_surplus(planner_task *task) {
	if (task->kind == PLANNER_HOOK) {
		return;
	}
	while (true) {
		planner_counts counts;
		planner_task_counts(task, &counts);
		if (counts.planned == 0 || counts.succeeded + counts.counting_failed + counts.running + counts.planned <= task->executions) {
			return;
		}
		int latest = -1;
		for (int i = 0; i < task->execution_count; i++) {
			if (task->execution[i].state == PLANNER_PLANNED && (latest < 0 || task->execution[i].start >= task->execution[latest].start)) {
				latest = i;
			}
		}
		planner_task_withdraw(task, latest);
	}
}

static int retried_count(const planner_task *task) {
	int count = 0;
	for (int i = 0; i < task->execution_count; i++) {
		if (task->execution[i].state == PLANNER_FAILED && task->execution[i].disposition == PLANNER_RETRIED) {
			count++;
		}
	}
	return count;
}

// 4.6: an automatic failure decides at once.
void planner_task_fail(planner_task *task, int index, const char *reason, time_t now, bool window_can_host) {
	planner_execution *execution = task->execution + index;
	execution->state = PLANNER_FAILED;
	execution->disposition = retried_count(task) < task->retry && window_can_host ? PLANNER_RETRIED : PLANNER_FINAL;
	execution->timestamp = execution->end = now;
	execution->latest = 0;
	execution->flip = false;
	copy_description(execution->description, reason);
}

// 4.6: a user ABORT counts towards N until the next planning run settles it.
// A hook has no retries: its record is FAILED without a disposition, and its description names the triggers (9.1).
void planner_task_abort_by_user(planner_task *task, int index, time_t now) {
	planner_execution *execution = task->execution + index;
	execution->state = PLANNER_FAILED;
	execution->disposition = task->kind == PLANNER_HOOK ? PLANNER_NONE : PLANNER_PENDING;
	execution->timestamp = execution->end = now;
	execution->latest = 0;
	execution->flip = false;
	if (task->kind == PLANNER_HOOK) {
		char text[2 * INDIGO_VALUE_SIZE];
		strip_suffix(execution->description, ", paused");
		snprintf(text, sizeof(text), "%s%saborted by user", execution->description, *execution->description ? ": " : "");
		copy_description(execution->description, text);
	} else {
		copy_description(execution->description, "aborted by user");
	}
}

// ABORT_TASK cancels one ordinary or urgent execution: its record counts towards N for good, so neither a planning run nor
// the retry budget brings it back, and the other executions of the task are not affected.
void planner_task_cancel(planner_task *task, int index, time_t now) {
	planner_task_abort_by_user(task, index, now);
	task->execution[index].disposition = PLANNER_CANCELLED;
}

void planner_task_settle_pending(planner_task *task, bool window_can_host) {
	for (int i = 0; i < task->execution_count; i++) {
		planner_execution *execution = task->execution + i;
		if (execution->state == PLANNER_FAILED && execution->disposition == PLANNER_PENDING) {
			execution->disposition = retried_count(task) < task->retry && window_can_host ? PLANNER_RETRIED : PLANNER_FINAL;
		}
	}
}

// 4.7: a task with an absolute window end has expired when end - effective duration < now.
bool planner_task_window_expired(const planner_task *task, time_t now) {
	if (task->kind == PLANNER_HOOK || task->window_nightly || !task->has_window_end) {
		return false;
	}
	return (double)task->window_end - planner_task_duration(task, NULL) < (double)now;
}

// 4.7, decision Q7: the outstanding executions of an expired task end as FAILED window expired.
bool planner_task_apply_expiry(planner_task *task, time_t now) {
	if (!planner_task_window_expired(task, now)) {
		return false;
	}
	bool changed = false;
	for (int i = 0; i < task->execution_count; i++) {
		planner_execution *execution = task->execution + i;
		if (execution->state == PLANNER_PLANNED) {
			execution->state = PLANNER_UNPLANNED;
			execution->returns++;
			execution->timestamp = execution->returned = now;
			long day_seconds = (long)(execution->latest % 86400);
			snprintf(execution->description, sizeof(execution->description), "missed window, latest start %02ld:%02ld", day_seconds / 3600, (day_seconds / 60) % 60);
			execution->start = execution->end = execution->latest = 0;
			execution->flip = false;
			planner_execution_set_position(execution, NULL);
			changed = true;
		}
	}
	planner_counts counts;
	planner_task_counts(task, &counts);
	int outstanding = counts.outstanding;
	for (int i = 0; i < task->execution_count && outstanding > 0; i++) {
		planner_execution *execution = task->execution + i;
		if (execution->state == PLANNER_UNPLANNED) {
			execution->state = PLANNER_FAILED;
			execution->disposition = PLANNER_EXPIRED;
			execution->timestamp = execution->end = now;
			copy_description(execution->description, "window ended");
			outstanding--;
			changed = true;
		}
	}
	while (outstanding-- > 0) {
		planner_execution *execution = planner_task_add_execution(task, PLANNER_FAILED);
		execution->disposition = PLANNER_EXPIRED;
		execution->timestamp = execution->end = now;
		copy_description(execution->description, "window ended");
		changed = true;
	}
	return changed;
}

// 4.7: an edit that moves the window end into the future reverses the expiry.
static void reverse_expiry(planner_task *task, time_t now) {
	if (planner_task_window_expired(task, now)) {
		return;
	}
	for (int i = task->execution_count - 1; i >= 0; i--) {
		planner_execution *execution = task->execution + i;
		if (execution->state == PLANNER_FAILED && execution->disposition == PLANNER_EXPIRED) {
			if (execution->started != 0 || execution->returns > 0) {
				execution->state = PLANNER_UNPLANNED;
				execution->disposition = PLANNER_NONE;
				execution->timestamp = execution->returned;
				execution->end = 0;
				copy_description(execution->description, "window reopened");
			} else {
				remove_execution(task, i);
			}
		}
	}
}

static bool same_double(double a, double b) {
	return a == b;
}

// Attributes that affect planning: everything except @name, @motion, whose rates only the script gets, @defaults, whose steps no duration counts, and the @priority of
// a hook, which only orders the hooks of an occurrence when they run.
static bool same_plan_attributes(const planner_task *a, const planner_task *b) {
	bool hooks = a->kind == PLANNER_HOOK && b->kind == PLANNER_HOOK;
	if (a->enabled != b->enabled || (a->priority != b->priority && !hooks) || a->executions != b->executions || a->retry != b->retry) {
		return false;
	}
	if (!same_double(a->spacing, b->spacing) || !same_double(a->retry_after, b->retry_after) || !same_double(a->duration_set, b->duration_set)) {
		return false;
	}
	if (a->has_target != b->has_target || (a->has_target && (!same_double(a->ra, b->ra) || !same_double(a->dec, b->dec)))) {
		return false;
	}
	if (a->has_orbit != b->has_orbit || strcmp(a->orbit_text, b->orbit_text)) {
		return false;
	}
	if (a->has_altitude != b->has_altitude || a->has_altitude_max != b->has_altitude_max || !same_double(a->altitude_min, b->altitude_min) || !same_double(a->altitude_max, b->altitude_max)) {
		return false;
	}
	if (a->has_airmass != b->has_airmass || !same_double(a->airmass, b->airmass)) {
		return false;
	}
	if (a->has_hour_angle != b->has_hour_angle || !same_double(a->hour_angle_from, b->hour_angle_from) || !same_double(a->hour_angle_to, b->hour_angle_to)) {
		return false;
	}
	if (a->has_moon_separation != b->has_moon_separation || a->has_moon_width != b->has_moon_width || !same_double(a->moon_separation, b->moon_separation) || !same_double(a->moon_width, b->moon_width)) {
		return false;
	}
	if (a->has_moon_illumination != b->has_moon_illumination || !same_double(a->moon_illumination, b->moon_illumination)) {
		return false;
	}
	if (a->twilight != b->twilight || !same_double(a->twilight_altitude, b->twilight_altitude)) {
		return false;
	}
	if (a->window_nightly != b->window_nightly || a->has_window_start != b->has_window_start || a->has_window_end != b->has_window_end || a->window_start != b->window_start || a->window_end != b->window_end || a->nightly_start != b->nightly_start || a->nightly_end != b->nightly_end) {
		return false;
	}
	if (a->interrupt != b->interrupt || a->has_trigger != b->has_trigger || a->trigger_mask != b->trigger_mask) {
		return false;
	}
	return !strcmp(a->body, b->body);
}

// 3.7, 4.8: the attributes and the body are replaced; the records, @created and the other read-only lines stay.
unsigned planner_task_edit(planner_task *task, planner_task *edited, time_t now) {
	unsigned result = 0;
	bool body_changed = strcmp(task->body, edited->body) != 0;
	if (!same_plan_attributes(task, edited)) {
		result |= PLANNER_EDIT_PLAN_AFFECTING;
	}
	if (body_changed) {
		result |= PLANNER_EDIT_BODY_CHANGED;
	}
	if (body_changed || task->estimate_state == PLANNER_ESTIMATE_SCRIPT_ERROR || task->estimate_state == PLANNER_ESTIMATE_FAILED || task->estimate_state == PLANNER_ESTIMATE_NONE) {
		result |= PLANNER_EDIT_ESTIMATE_REQUESTED;
		if (task->estimate_state != PLANNER_ESTIMATE_KNOWN && task->estimate_state != PLANNER_ESTIMATE_UNKNOWN) {
			task->estimate_state = PLANNER_ESTIMATE_NONE;
			task->estimate_message[0] = 0;
		}
	}
	strcpy(task->name, edited->name);
	task->enabled = edited->enabled;
	task->priority = edited->priority;
	task->executions = edited->executions;
	task->retry = edited->retry;
	task->spacing = edited->spacing;
	task->retry_after = edited->retry_after;
	task->duration_set = edited->duration_set;
	task->has_target = edited->has_target;
	task->ra = edited->ra;
	task->dec = edited->dec;
	task->has_motion = edited->has_motion;
	task->ra_rate = edited->ra_rate;
	task->dec_rate = edited->dec_rate;
	strcpy(task->rate_unit, edited->rate_unit);
	if (strcmp(task->orbit_text, edited->orbit_text)) {
		task->orbit_reported = false;
	}
	task->has_orbit = edited->has_orbit;
	task->orbit = edited->orbit;
	strcpy(task->orbit_text, edited->orbit_text);
	task->has_altitude = edited->has_altitude;
	task->has_altitude_max = edited->has_altitude_max;
	task->altitude_min = edited->altitude_min;
	task->altitude_max = edited->altitude_max;
	task->has_airmass = edited->has_airmass;
	task->airmass = edited->airmass;
	task->has_hour_angle = edited->has_hour_angle;
	task->hour_angle_from = edited->hour_angle_from;
	task->hour_angle_to = edited->hour_angle_to;
	task->has_moon_separation = edited->has_moon_separation;
	task->has_moon_width = edited->has_moon_width;
	task->moon_separation = edited->moon_separation;
	task->moon_width = edited->moon_width;
	task->has_moon_illumination = edited->has_moon_illumination;
	task->moon_illumination = edited->moon_illumination;
	task->twilight = edited->twilight;
	task->twilight_altitude = edited->twilight_altitude;
	task->window_nightly = edited->window_nightly;
	task->has_window_start = edited->has_window_start;
	task->has_window_end = edited->has_window_end;
	task->window_start = edited->window_start;
	task->window_end = edited->window_end;
	task->nightly_start = edited->nightly_start;
	task->nightly_end = edited->nightly_end;
	task->interrupt = edited->interrupt;
	task->defaults = edited->defaults;
	task->has_trigger = edited->has_trigger;
	task->trigger_mask = edited->trigger_mask;
	char *body = task->body;
	task->body = edited->body;
	edited->body = body;
	task->body_hash = planner_hash(task->body);
	if (result & PLANNER_EDIT_PLAN_AFFECTING) {
		for (int i = task->execution_count - 1; i >= 0; i--) {
			if (task->execution[i].state == PLANNER_PLANNED) {
				planner_task_withdraw(task, i);
			}
		}
	}
	reverse_expiry(task, now);
	planner_task_withdraw_surplus(task);
	return result;
}

// -------------------------------------------------------------------------------- Serializer (3.4, 3.5)

static void format_description(const planner_execution *execution, bool not_required, char *buffer) {
	char text[2 * INDIGO_VALUE_SIZE];
	switch (execution->state) {
		case PLANNER_FAILED:
			if (execution->disposition != PLANNER_NONE && *execution->description) {
				snprintf(text, sizeof(text), "%s: %s", disposition_texts[execution->disposition], execution->description);
			} else if (execution->disposition != PLANNER_NONE) {
				snprintf(text, sizeof(text), "%s", disposition_texts[execution->disposition]);
			} else {
				snprintf(text, sizeof(text), "%s", execution->description);
			}
			break;
		case PLANNER_UNPLANNED: {
			char count[32] = "";
			if (execution->returns > 0) {
				format_return_count(execution->returns, count, sizeof(count));
			}
			snprintf(text, sizeof(text), "%s%s%s", execution->description, *execution->description && *count ? " " : "", count);
			if (not_required) {
				size_t length = strlen(text);
				snprintf(text + length, sizeof(text) - length, "%s", length ? ", not required" : "not required");
			}
			break;
		}
		default:
			snprintf(text, sizeof(text), "%s", execution->description);
			break;
	}
	copy_description(buffer, text);
}

static void append_header(text_buffer *buffer, const char *key, const char *format, ...) {
	char value[2 * INDIGO_VALUE_SIZE];
	va_list args;
	va_start(args, format);
	vsnprintf(value, sizeof(value), format, args);
	va_end(args);
	if (*value) {
		buffer_append(buffer, "// @%s %s\n", key, value);
	} else {
		buffer_append(buffer, "// @%s\n", key);
	}
}

// The editable header lines as the planner writes them (4.3): @task, @name, @kind and @enabled always, @executions for
// an ordinary or urgent task, the other keys when they differ from their default, values in their canonical form.
static void append_editable(text_buffer *buffer, const planner_task *task) {
	char a[64], b[64];
	append_header(buffer, "task", "%s", task->uuid);
	append_header(buffer, "name", "%s", task->name);
	append_header(buffer, "kind", "%s", kind_names[task->kind]);
	append_header(buffer, "enabled", "%s", task->enabled ? "yes" : "no");
	if (task->priority != 0) {
		append_header(buffer, "priority", "%d", task->priority);
	}
	if (task->kind != PLANNER_HOOK) {
		if (task->spacing > 0) {
			format_number(task->spacing, a, sizeof(a));
			append_header(buffer, "executions", "%d every %s", task->executions, a);
		} else {
			append_header(buffer, "executions", "%d", task->executions);
		}
		if (task->retry != 0 || task->retry_after > 0) {
			if (task->retry_after > 0) {
				format_number(task->retry_after, a, sizeof(a));
				append_header(buffer, "retry", "%d after %s", task->retry, a);
			} else {
				append_header(buffer, "retry", "%d", task->retry);
			}
		}
		if (!task->defaults) {
			append_header(buffer, "defaults", "no");
		}
	}
	if (task->duration_set > 0) {
		format_duration(task->duration_set, a, sizeof(a));
		append_header(buffer, "duration", "%s", a);
	}
	if (task->kind != PLANNER_HOOK) {
		if (task->has_target) {
			format_ra(task->ra, a, sizeof(a));
			format_dec(task->dec, b, sizeof(b));
			append_header(buffer, "target", "%s %s", a, b);
		}
		if (task->has_motion) {
			format_number(task->ra_rate, a, sizeof(a));
			format_number(task->dec_rate, b, sizeof(b));
			append_header(buffer, "motion", "%s %s arcsec/%s", a, b, task->rate_unit);
		}
		if (task->has_orbit) {
			append_header(buffer, "orbit", "%s", task->orbit_text);
		}
		if (task->has_altitude) {
			format_number(task->altitude_min, a, sizeof(a));
			if (task->has_altitude_max) {
				format_number(task->altitude_max, b, sizeof(b));
				append_header(buffer, "altitude", "%s %s", a, b);
			} else {
				append_header(buffer, "altitude", "%s", a);
			}
		}
		if (task->has_airmass) {
			format_number(task->airmass, a, sizeof(a));
			append_header(buffer, "airmass", "%s", a);
		}
		if (task->has_hour_angle) {
			format_number(task->hour_angle_from, a, sizeof(a));
			format_number(task->hour_angle_to, b, sizeof(b));
			append_header(buffer, "hour_angle", "%s %s", a, b);
		}
		if (task->has_moon_separation) {
			format_number(task->moon_separation, a, sizeof(a));
			if (task->has_moon_width) {
				format_number(task->moon_width, b, sizeof(b));
				append_header(buffer, "moon_separation", "%s width %s", a, b);
			} else {
				append_header(buffer, "moon_separation", "%s", a);
			}
		}
		if (task->has_moon_illumination) {
			format_number(task->moon_illumination, a, sizeof(a));
			append_header(buffer, "moon_illumination", "%s", a);
		}
		planner_twilight default_twilight = planner_task_has_position(task) ? PLANNER_TWILIGHT_ASTRONOMICAL : PLANNER_TWILIGHT_NONE;
		if (task->twilight == PLANNER_TWILIGHT_DEGREES) {
			format_number(task->twilight_altitude, a, sizeof(a));
			append_header(buffer, "twilight", "%s", a);
		} else if (task->twilight != default_twilight) {
			append_header(buffer, "twilight", "%s", twilight_names[task->twilight]);
		}
		if (task->window_nightly) {
			append_header(buffer, "window", "%02d:%02d %02d:%02d", task->nightly_start / 60, task->nightly_start % 60, task->nightly_end / 60, task->nightly_end % 60);
		} else if (task->has_window_start || task->has_window_end) {
			planner_format_timestamp(task->has_window_start ? task->window_start : 0, a, sizeof(a));
			planner_format_timestamp(task->has_window_end ? task->window_end : 0, b, sizeof(b));
			append_header(buffer, "window", "%s %s", a, b);
		}
	}
	if (task->kind == PLANNER_URGENT && task->interrupt != PLANNER_INTERRUPT_AFTER_CURRENT) {
		append_header(buffer, "interrupt", "%s", interrupt_names[task->interrupt]);
	}
	if (task->kind == PLANNER_HOOK && task->has_trigger) {
		char triggers[256] = "";
		for (int i = 0; i < PLANNER_TRIGGER_COUNT; i++) {
			if (task->trigger_mask & (1u << i)) {
				if (*triggers) {
					strcat(triggers, " ");
				}
				strcat(triggers, trigger_names[i]);
			}
		}
		append_header(buffer, "trigger", "%s", triggers);
	}
}

// The size of a task text that the limit of 4.1 counts: the editable header lines as append_editable() writes them, each
// with its line feed, the empty line and the body. It is the same for the parsed client text and for the stored form of
// the task, so every task that ADD or an edit accepts is restored from its stored form. A task without @task yet counts
// the UUID that ADD gives it.
static size_t text_size(const planner_task *task) {
	planner_task copy = *task;
	if (!*copy.uuid) {
		strcpy(copy.uuid, "00000000-0000-4000-8000-000000000000");
	}
	text_buffer buffer = { 0 };
	append_editable(&buffer, &copy);
	size_t size = buffer.length + 1 + (task->body != NULL ? strlen(task->body) : 0);
	indigo_safe_free(buffer.data);
	return size;
}

char *planner_task_serialize(const planner_task *task, bool store) {
	text_buffer buffer = { 0 };
	char a[64], b[64], c[64], d[64];
	append_editable(&buffer, task);
	planner_format_timestamp(task->created, a, sizeof(a));
	append_header(&buffer, "created", "%s", a);
	planner_counts counts;
	planner_task_counts(task, &counts);
	planner_execution_state state = planner_task_state(task);
	if (task->kind == PLANNER_HOOK) {
		append_header(&buffer, "state", "%s", state_names[state]);
	} else {
		append_header(&buffer, "state", "%s succeeded %d/%d planned %d outstanding %d", state_names[state], counts.succeeded, task->executions, counts.planned, counts.outstanding);
	}
	planner_duration_source source;
	format_duration(planner_task_duration(task, &source), a, sizeof(a));
	append_header(&buffer, "effective_duration", "%s %s", a, duration_source_names[source]);
	char reason[INDIGO_VALUE_SIZE];
	planner_task_reason(task, reason, sizeof(reason));
	append_header(&buffer, "reason", "%s", reason);
	if (task->last_event_time > 0) {
		planner_format_timestamp(task->last_event_time, a, sizeof(a));
		append_header(&buffer, "last_event", "%s %s", a, task->last_event);
	} else {
		append_header(&buffer, "last_event", "-");
	}
	// Required recorded UNPLANNED executions come first in record order; the rest are not required (4.2).
	int required_unplanned = counts.unplanned < counts.outstanding ? counts.unplanned : counts.outstanding;
	for (int i = 0; i < task->execution_count; i++) {
		const planner_execution *execution = task->execution + i;
		bool not_required = false;
		if (execution->state == PLANNER_UNPLANNED && task->kind != PLANNER_HOOK) {
			not_required = required_unplanned-- <= 0;
		}
		char description[INDIGO_VALUE_SIZE];
		format_description(execution, not_required, description);
		planner_format_timestamp(execution->timestamp, a, sizeof(a));
		planner_format_timestamp(execution->state == PLANNER_UNPLANNED ? 0 : execution->start, b, sizeof(b));
		planner_format_timestamp(execution->state == PLANNER_UNPLANNED ? 0 : execution->end, c, sizeof(c));
		planner_format_timestamp(execution->state == PLANNER_PLANNED ? execution->latest : 0, d, sizeof(d));
		bool flip = execution->flip && (execution->state == PLANNER_PLANNED || execution->state == PLANNER_RUNNING);
		if (*description) {
			buffer_append(&buffer, "// @execution %s %s %s %s %s %s %s %s\n", execution->uuid, a, state_names[execution->state], b, c, d, flip ? "flip" : "-", description);
		} else {
			buffer_append(&buffer, "// @execution %s %s %s %s %s %s %s\n", execution->uuid, a, state_names[execution->state], b, c, d, flip ? "flip" : "-");
		}
	}
	for (int i = 0; i < task->execution_count; i++) {
		const planner_execution *execution = task->execution + i;
		if (execution->has_position) {
			format_ra(execution->ra, a, sizeof(a));
			format_dec(execution->dec, b, sizeof(b));
			buffer_append(&buffer, "// @position %s %s %s\n", execution->uuid, a, b);
		}
	}
	if (store) {
		for (int i = 0; i < task->execution_count; i++) {
			const planner_execution *execution = task->execution + i;
			planner_format_timestamp(execution->started, a, sizeof(a));
			planner_format_timestamp(execution->latest, b, sizeof(b));
			planner_format_timestamp(execution->returned, c, sizeof(c));
			if (execution->ran > 0) {
				format_number(execution->ran, d, sizeof(d));
			} else {
				strcpy(d, "-");
			}
			buffer_append(&buffer, "// @record %s disposition=%s started=%s latest=%s returned=%s returns=%d ran=%s body=%08x\n", execution->uuid, disposition_names[execution->disposition], a, b, c, execution->returns, d, execution->body);
		}
		// The validation of task defaults is not stored: it belongs to the library of the present Scripting Agent.
		if (task->kind != PLANNER_HOOK && (task->estimate_state == PLANNER_ESTIMATE_KNOWN || task->estimate_state == PLANNER_ESTIMATE_UNKNOWN || task->estimate_state == PLANNER_ESTIMATE_SCRIPT_ERROR)) {
			if (task->estimate_state == PLANNER_ESTIMATE_KNOWN) {
				char e[32], f[32], o[32], w[32];
				format_number(task->estimate, a, sizeof(a));
				format_number(task->estimate_exposure, e, sizeof(e));
				format_number(task->estimate_frames, f, sizeof(f));
				format_number(task->estimate_operations, o, sizeof(o));
				format_number(task->estimate_waits, w, sizeof(w));
				// slow=- without slow steps, otherwise TYPE:count pairs of the types counted
				char slow[PLANNER_SLOW_COUNT * 48] = "-";
				size_t length = 0;
				for (int i = 0; i < PLANNER_SLOW_COUNT; i++) {
					if (task->estimate_slow[i] > 0) {
						char count[32];
						format_number(task->estimate_slow[i], count, sizeof(count));
						length += snprintf(slow + length, sizeof(slow) - length, "%s%s:%s", length ? "," : "", planner_slow_names[i], count);
					}
				}
				buffer_append(&buffer, "// @estimate %08x %s exposure=%s frames=%s operations=%s waits=%s slow=%s\n", task->estimate_body, a, e, f, o, w, slow);
			} else {
				strcpy(a, task->estimate_state == PLANNER_ESTIMATE_UNKNOWN ? "unknown" : "error");
				if (*task->estimate_message) {
					buffer_append(&buffer, "// @estimate %08x %s %s\n", task->estimate_body, a, task->estimate_message);
				} else {
					buffer_append(&buffer, "// @estimate %08x %s\n", task->estimate_body, a);
				}
			}
		}
	}
	buffer_append_raw(&buffer, "\n");
	buffer_append_raw(&buffer, task->body);
	return buffer.data;
}

// -------------------------------------------------------------------------------- Task store

planner_task *planner_store_find(const planner_store *store, const char *uuid) {
	for (int i = 0; i < store->count; i++) {
		if (!strcmp(store->task[i]->uuid, uuid)) {
			return store->task[i];
		}
	}
	return NULL;
}

// Tasks are kept sorted by @created; tasks created in the same second keep their insertion order.
bool planner_store_insert(planner_store *store, planner_task *task) {
	if (store->count >= PLANNER_MAX_TASKS) {
		return false;
	}
	int index = store->count;
	while (index > 0 && store->task[index - 1]->created > task->created) {
		index--;
	}
	memmove(store->task + index + 1, store->task + index, (store->count - index) * sizeof(planner_task *));
	store->task[index] = task;
	store->count++;
	return true;
}

void planner_store_remove(planner_store *store, planner_task *task) {
	for (int i = 0; i < store->count; i++) {
		if (store->task[i] == task) {
			memmove(store->task + i, store->task + i + 1, (store->count - i - 1) * sizeof(planner_task *));
			store->count--;
			return;
		}
	}
}

void planner_store_clear(planner_store *store) {
	for (int i = 0; i < store->count; i++) {
		planner_task_free(store->task[i]);
		store->task[i] = NULL;
	}
	store->count = 0;
}

bool planner_store_uuid_used(const planner_store *store, const char *uuid) {
	for (int i = 0; i < store->count; i++) {
		const planner_task *task = store->task[i];
		if (!strcmp(task->uuid, uuid)) {
			return true;
		}
		for (int j = 0; j < task->execution_count; j++) {
			if (!strcmp(task->execution[j].uuid, uuid)) {
				return true;
			}
		}
	}
	return false;
}

// -------------------------------------------------------------------------------- Configuration replay (11.1)

// A request is a replay when it comes from the in-process restore client while the planner's CONFIG is BUSY.
// A network client can choose the name CONFIG_READER, but the server adapters mark it remote.
bool planner_is_replay(const indigo_client *client, bool config_busy) {
	return client != NULL && !client->is_remote && !strcmp(client->name, CONFIG_READER) && config_busy;
}
