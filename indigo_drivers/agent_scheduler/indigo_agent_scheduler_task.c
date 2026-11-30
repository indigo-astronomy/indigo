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

/** INDIGO Scheduler agent task record, its predicates and its saved status
 \file indigo_agent_scheduler_task.c
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "indigo_agent_scheduler_task.h"

const char *task_state_names[] = { "QUEUED", "WAITING", "RUNNING", "RETRY", "REPEAT", "DONE", "FAILED", "EXPIRED" };

// -------------------------------------------------------------------------------- Predicates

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

// -------------------------------------------------------------------------------- Saved status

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
