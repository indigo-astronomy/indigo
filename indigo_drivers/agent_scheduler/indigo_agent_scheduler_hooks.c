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

/** INDIGO Scheduler agent, hooks, night hooks and the unsafe hold
 \file indigo_agent_scheduler_hooks.c
 */

#include "indigo_agent_scheduler_internal.h"

// the slot of a configured hook, -1 if it is not set, names no task or names a disabled task
int hook_slot(indigo_device *device, indigo_item *item) {
	const char *name = indigo_get_text_item_value(item);
	int slot = *name ? find_task(device, name) : -1;
	return slot >= 0 && is_enabled(PRIVATE_DATA->tasks + slot) ? slot : -1;
}

// tells why a configured hook has no task to run
void send_hook_notice(indigo_device *device, const char *role, indigo_item *item) {
	const char *name = indigo_get_text_item_value(item);
	if (find_task(device, name) < 0) {
		indigo_send_message(device, NULL, "The %s hook '%s' names no task, skipped", role, name);
	} else {
		indigo_send_message(device, NULL, "The %s hook '%s' is disabled, skipped", role, name);
	}
}

// the text of the task named by AGENT_SCHEDULER_HOOKS.DEFAULTS, NULL when the item is empty, names no task or names a disabled task
const char *configured_defaults(indigo_device *device) {
	int slot = hook_slot(device, HOOKS_DEFAULTS_ITEM);
	return slot >= 0 ? PRIVATE_DATA->tasks[slot].text : NULL;
}

static unsigned scripting_appearance(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	unsigned appearance = PRIVATE_DATA->observed.scripting_appearances;
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	return appearance;
}

// the configured task defaults are validated when their text changed or the Scripting Agent appeared since the last validation
bool defaults_need_validation(indigo_device *device, unsigned appearance) {
	const char *text = configured_defaults(device);
	return text != NULL && (PRIVATE_DATA->defaults_text == NULL || strcmp(text, PRIVATE_DATA->defaults_text) || appearance != PRIVATE_DATA->defaults_appearance);
}

// the validation of the configured text by the present Scripting Agent has its answer, defaults_state; an edit, another task, a new appearance of the Scripting Agent and a lost answer make it unanswered at once
bool defaults_answered(indigo_device *device) {
	return configured_defaults(device) != NULL && !PRIVATE_DATA->defaults_validating && !defaults_need_validation(device, scripting_appearance(device));
}

// the non-empty items of AGENT_SCHEDULER_HOOKS that name no task, as "the <role> hook '<name>', ... and the restore defaults task '<name>' name no task", followed by "; the restore defaults task '<name>' is invalid: <reason>" when the validation of the configured task defaults failed; false with an empty text when there is no problem. An item naming a disabled task names a task
bool hooks_problems(indigo_device *device, char *text, size_t size) {
	int unmatched[RUN_KIND_COUNT];
	int count = 0;
	for (int i = 0; i < HOOKS_PROPERTY->count; i++) {
		const char *name = indigo_get_text_item_value(HOOKS_PROPERTY->items + i);
		if (*name && find_task(device, name) < 0) {
			unmatched[count++] = i;
		}
	}
	*text = 0;
	for (int i = 0; i < count; i++) {
		size_t length = strlen(text);
		const char *separator = i == 0 ? "" : i == count - 1 ? " and " : ", ";
		if (unmatched[i] < HOOKS_HOOK_COUNT) {
			// the hook items are in the order of the hook run kinds
			snprintf(text + length, size - length, "%sthe %s hook '%s'", separator, plan_hook_name((run_kind)(RUN_STARTUP_HOOK + unmatched[i])), indigo_get_text_item_value(HOOKS_PROPERTY->items + unmatched[i]));
		} else {
			snprintf(text + length, size - length, "%sthe restore defaults task '%s'", separator, indigo_get_text_item_value(HOOKS_PROPERTY->items + unmatched[i]));
		}
	}
	if (count > 0) {
		size_t length = strlen(text);
		snprintf(text + length, size - length, "%s", count == 1 ? " names no task" : " name no task");
	}
	bool invalid = PRIVATE_DATA->defaults_state == DEFAULTS_INVALID && defaults_answered(device);
	if (invalid) {
		size_t length = strlen(text);
		snprintf(text + length, size - length, "%sthe restore defaults task '%s' is invalid: %s", count > 0 ? "; " : "", indigo_get_text_item_value(HOOKS_DEFAULTS_ITEM), PRIVATE_DATA->defaults_error);
	}
	return count > 0 || invalid;
}

// AGENT_SCHEDULER_HOOKS is Alert while a non-empty item names no task or the task defaults are invalid, with a message naming them, and Ok otherwise; published only when its state or the message changes
void check_hooks(indigo_device *device) {
	char text[INDIGO_VALUE_SIZE];
	PRIVATE_DATA->hooks_dirty = false;
	indigo_property_state state = hooks_problems(device, text, sizeof(text)) ? INDIGO_ALERT_STATE : INDIGO_OK_STATE;
	if (state == HOOKS_PROPERTY->state && !strcmp(text, PRIVATE_DATA->hooks_message)) {
		return;
	}
	INDIGO_COPY_VALUE(PRIVATE_DATA->hooks_message, text);
	HOOKS_PROPERTY->state = state;
	if (*text) {
		text[0] = (char)toupper((unsigned char)text[0]);
		indigo_update_property(device, HOOKS_PROPERTY, "%s", text);
	} else {
		indigo_update_property(device, HOOKS_PROPERTY, NULL);
	}
}

// -------------------------------------------------------------------------------- Task defaults

// whether the task gets the task defaults, whatever their validation says: ordinary and urgent tasks unless @defaults no; a hook, which the defaults task is too, never
bool gets_defaults(indigo_device *device, scheduler_task *task) {
	return hook_slot(device, HOOKS_DEFAULTS_ITEM) >= 0 && indigo_scheduler_header_defaults(&task->header) && !is_hook(device, task);
}

// the defaults a run of the task gets, NULL for none; an estimate never gets them, see gets_defaults(). They are the configured text once it passed the validation. Invalid defaults, and DEFAULTS that is empty, names no task or a disabled one, give none; a run is held until the answer, see defaults_awaited(), so a text that is not validated or invalid never reaches a run. A Scripting Agent found without support of the task defaults gets the text in a run, so that its wrapper reports the run without them
const char *run_defaults(indigo_device *device, scheduler_task *task) {
	if (!gets_defaults(device, task) || !defaults_answered(device)) {
		return NULL;
	}
	bool given = PRIVATE_DATA->defaults_state == DEFAULTS_VALID || PRIVATE_DATA->defaults_state == DEFAULTS_UNSUPPORTED;
	return given ? configured_defaults(device) : NULL;
}

// a run of the task gets the task defaults, but their validation is not answered. Such a run is held until the answer: valid defaults, invalid ones, which give a run without defaults, or a Scripting Agent without support. A lost answer is asked for again after ESTIMATE_TIMEOUT
bool defaults_awaited(indigo_device *device, scheduler_task *task) {
	return gets_defaults(device, task) && !defaults_answered(device);
}

// true when the run of a task must wait for the validation of the task defaults, with the reason; the decision is made again at the next pass
bool hold_for_defaults(indigo_device *device, int slot) {
	if (!defaults_awaited(device, PRIVATE_DATA->tasks + slot)) {
		return false;
	}
	set_reason(device, "validating the restore defaults task");
	PRIVATE_DATA->due.dirty = true;
	return true;
}

// -------------------------------------------------------------------------------- Night hooks

static double night_limit(indigo_device *device) {
	if (NIGHT_CIVIL_ITEM->sw.value) {
		return -6;
	}
	if (NIGHT_ASTRONOMICAL_ITEM->sw.value) {
		return -18;
	}
	return -12;
}

static bool night_hooks_named(indigo_device *device) {
	return *indigo_get_text_item_value(HOOKS_NIGHT_START_ITEM) || *indigo_get_text_item_value(HOOKS_NIGHT_END_ITEM);
}

// the nights follow the site, the night limit and the offsets, and are computed again every hour
void refresh_nights(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool known = observed->site_known;
	double latitude = observed->latitude, longitude = observed->longitude, elevation = observed->elevation;
	pthread_mutex_unlock(&observed->mutex);
	scheduler_nights *nights = &PRIVATE_DATA->nights;
	if (!known) {
		if (nights->valid) {
			nights->valid = false;
			PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
		}
		return;
	}
	double limit = night_limit(device);
	int start_offset = (int)SETTINGS_NIGHT_START_OFFSET_ITEM->number.value, end_offset = (int)SETTINGS_NIGHT_END_OFFSET_ITEM->number.value;
	// a new site, limit or offset changes the plan; the hourly rebuild only moves the time, so it keeps a VISIBILITY plan, see scheduler_pass()
	bool changed = indigo_scheduler_nights_changed(nights, latitude, longitude, elevation, limit, start_offset, end_offset);
	if (!changed && now - nights->built < SKY_REFRESH_INTERVAL) {
		return;
	}
	indigo_scheduler_nights_build(nights, now, latitude, longitude, elevation, limit, start_offset, end_offset);
	if (changed || !visibility_plan_kept(device)) {
		PRIVATE_DATA->due.plan_dirty = true;
		PRIVATE_DATA->due.plan_changed = PRIVATE_DATA->due.plan_changed || changed;
	}
}

// tells once when the coming day has no night or the night does not end, on START and when it changes
static void night_notice_check(indigo_device *device, time_t now) {
	if (!night_hooks_named(device)) {
		// the notice is given when a night hook is named later
		PRIVATE_DATA->notice = NIGHT_NOTICE_NONE;
		return;
	}
	const scheduler_night *night = indigo_scheduler_night_next(&PRIVATE_DATA->nights, now);
	night_notice notice = NIGHT_NOTICE_OK;
	if (night == NULL || night->start >= now + NIGHT_NOTICE_HORIZON) {
		notice = NIGHT_NOTICE_NO_NIGHT;
	} else if (!night->end_known) {
		notice = NIGHT_NOTICE_ENDLESS;
	}
	if (notice != PRIVATE_DATA->notice) {
		if (notice == NIGHT_NOTICE_NO_NIGHT) {
			indigo_send_message(device, NULL, "The Sun does not go below the night limit within a day, the night hooks do not run");
		} else if (notice == NIGHT_NOTICE_ENDLESS) {
			indigo_send_message(device, NULL, "The Sun does not rise above the night limit, the night does not end");
		}
	}
	PRIVATE_DATA->notice = notice;
}

// runs the hook of a night boundary; false when the item is empty or names no task, or when its task has just run
bool start_night_hook(indigo_device *device, indigo_item *item, run_kind kind) {
	const char *name = indigo_get_text_item_value(item);
	if (*name == 0) {
		return false;
	}
	int slot = hook_slot(device, item);
	if (slot < 0) {
		send_hook_notice(device, kind == RUN_NIGHT_START_HOOK ? "night start" : kind == RUN_NIGHT_END_HOOK ? "night end" : "resume", item);
		return false;
	}
	if (slot == PRIVATE_DATA->chain_slot) {
		// the task has just run as the previous hook, it runs once
		if (PRIVATE_DATA->chain_ok && (kind == RUN_NIGHT_START_HOOK || kind == RUN_RESUME_HOOK)) {
			PRIVATE_DATA->standby = false;
		} else if (kind == RUN_NIGHT_END_HOOK) {
			PRIVATE_DATA->standby = true;
		}
		return false;
	}
	start_task(device, slot, kind);
	return true;
}

// the night end hook puts the equipment away at its boundary, also during the unsafe hold and the pause; true when it was started
bool process_night_end(indigo_device *device, time_t now) {
	if (PRIVATE_DATA->nights.valid && PRIVATE_DATA->night_state.handled && PRIVATE_DATA->night_state.started) {
		PRIVATE_DATA->night_decided = PRIVATE_DATA->night_state;
		if (indigo_scheduler_night_decide(&PRIVATE_DATA->night_state, &PRIVATE_DATA->nights, now, false) == SCHEDULER_NIGHT_END) {
			PRIVATE_DATA->due.plan_dirty = true;
			return start_night_hook(device, HOOKS_NIGHT_END_ITEM, RUN_NIGHT_END_HOOK);
		}
	}
	return false;
}

// handles the night boundaries at a decision; true when a hook was started
bool process_night(indigo_device *device, time_t now, int slot) {
	if (!PRIVATE_DATA->nights.valid) {
		return false;
	}
	// whether the night has work comes from the plan, which must include the latest changes
	if (PRIVATE_DATA->due.plan_dirty) {
		plan_now(device, now);
	}
	night_notice_check(device, now);
	// at most an end and a start can be due at one decision
	for (int i = 0; i < 3; i++) {
		const scheduler_night *night = indigo_scheduler_night_at(&PRIVATE_DATA->nights, now);
		bool has_work = slot >= 0 || (night != NULL && PRIVATE_DATA->plan_first_run > 0 && PRIVATE_DATA->plan_first_run < night->end);
		PRIVATE_DATA->night_decided = PRIVATE_DATA->night_state;
		scheduler_night_action action = indigo_scheduler_night_decide(&PRIVATE_DATA->night_state, &PRIVATE_DATA->nights, now, has_work);
		switch (action) {
			case SCHEDULER_NIGHT_NONE:
				return false;
			case SCHEDULER_NIGHT_SKIP:
				if (night_hooks_named(device)) {
					indigo_send_message(device, NULL, "No task can run tonight, the night start hook is skipped");
				} else {
					// told when a night hook is named later in the night
					PRIVATE_DATA->night_state.skip_reported = false;
				}
				return false;
			case SCHEDULER_NIGHT_END:
				PRIVATE_DATA->due.plan_dirty = true;
				if (start_night_hook(device, HOOKS_NIGHT_END_ITEM, RUN_NIGHT_END_HOOK)) {
					return true;
				}
				break;
			case SCHEDULER_NIGHT_START:
				PRIVATE_DATA->due.plan_dirty = true;
				if (start_night_hook(device, HOOKS_NIGHT_START_ITEM, RUN_NIGHT_START_HOOK)) {
					return true;
				}
				break;
		}
	}
	return false;
}

// -------------------------------------------------------------------------------- Unsafe hold

// evaluates AGENT_AUX_SAFETY of the Auxiliary Agent at every pass, also while the scheduler is stopped
void evaluate_safety(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	scheduler_safety_input input;
	pthread_mutex_lock(&observed->mutex);
	input.defined = observed->safety_defined;
	input.seen = observed->safety_seen;
	input.light = observed->safety_light;
	input.alerts = observed->safety_alerts;
	pthread_mutex_unlock(&observed->mutex);
	if (scheduler_safety_evaluate(&PRIVATE_DATA->safety, &input, SAFETY_MISSING_UNSAFE_ITEM->sw.value, now)) {
		PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
		schedule_save(device);
	}
}

// the conditions have been safe for SAFE_DELAY
bool hold_safe(indigo_device *device, time_t now) {
	return scheduler_safety_hold_safe(&PRIVATE_DATA->safety, SETTINGS_SAFE_DELAY_ITEM->number.value, now);
}

// enters the hold while the scheduler runs: everything that runs is aborted except the hooks that put the equipment away
void enter_hold(indigo_device *device) {
	scheduler_process_state from = process_state(device);
	if (PRIVATE_DATA->safety.unsafe_missing) {
		indigo_send_message(device, NULL, "No safety information, treated as unsafe, the scheduler holds");
	} else {
		indigo_send_message(device, NULL, "Unsafe conditions, the scheduler holds");
	}
	PRIVATE_DATA->hold = HOLD_RUN;
	begin_event(device, RECORD_KIND_HOLD, PRIVATE_DATA->safety.unsafe_missing ? "no safety information" : "unsafe conditions");
	PRIVATE_DATA->unsafe_hook_done = false;
	// the Scripting Agent runs one sequence, a sequence started by hand can run only while the scheduler runs nothing
	PRIVATE_DATA->hand_abort_done = PRIVATE_DATA->phase != RUN_IDLE;
	// the hold is not an idle period
	PRIVATE_DATA->idle_since = 0;
	PRIVATE_DATA->idle_hook_done = false;
	PRIVATE_DATA->idle_hook_reported = false;
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	schedule_save(device);
	if (PRIVATE_DATA->phase == RUN_STARTING || PRIVATE_DATA->phase == RUN_RUNNING) {
		run_kind kind = PRIVATE_DATA->kind;
		if (kind != RUN_SHUTDOWN_HOOK && kind != RUN_NIGHT_END_HOOK && kind != RUN_UNSAFE_HOOK) {
			begin_stop(device, STOP_UNSAFE);
		}
	} else if (PRIVATE_DATA->phase == RUN_STOPPING && PRIVATE_DATA->stop == STOP_PREEMPT) {
		// the preempting urgent task cannot start during the hold, the run counts as unsafe and its @preempted applies
		set_stop_reason(device, STOP_UNSAFE);
	}
	check_process_transition(device, from);
}

// ends the hold at a decision; true when the safe hook was started
static bool end_hold(indigo_device *device, time_t now) {
	scheduler_process_state from = process_state(device);
	hold_kind kind = PRIVATE_DATA->hold;
	PRIVATE_DATA->hold = HOLD_NONE;
	end_event(device, RECORD_KIND_HOLD);
	check_process_transition(device, from);
	PRIVATE_DATA->idle_since = 0;
	PRIVATE_DATA->idle_hook_done = false;
	PRIVATE_DATA->idle_hook_reported = false;
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	schedule_save(device);
	if (PRIVATE_DATA->startup_pending || kind == HOLD_START) {
		// a postponed start or a startup hook interrupted by the hold: the startup hook prepares, then the night start hook
		indigo_send_message(device, NULL, "Safe conditions, the scheduler starts");
		return false;
	}
	// whether the night has work comes from the plan made without the hold
	plan_now(device, now);
	int slot = select_task(device, now);
	const scheduler_night *night = PRIVATE_DATA->nights.valid ? indigo_scheduler_night_at(&PRIVATE_DATA->nights, now) : NULL;
	// without a site there is no night, the whole time counts as night
	bool in_night = !PRIVATE_DATA->nights.valid || night != NULL;
	// a planned run counts when it starts before the night ends; the night without a site does not end, the plan reaches 24 hours ahead
	bool has_work = slot >= 0 || (in_night && PRIVATE_DATA->plan_first_run > 0 && (night == NULL || PRIVATE_DATA->plan_first_run < night->end));
	if (in_night && has_work) {
		int safe = hook_slot(device, HOOKS_SAFE_ITEM);
		if (safe >= 0) {
			indigo_send_message(device, NULL, "Safe conditions, the unsafe hold ends");
			start_task(device, safe, RUN_SAFE_HOOK);
			return true;
		}
		if (*indigo_get_text_item_value(HOOKS_SAFE_ITEM)) {
			send_hook_notice(device, "safe", HOOKS_SAFE_ITEM);
		}
	}
	// the night start or the resume hook prepares the equipment when it is needed
	PRIVATE_DATA->standby = true;
	indigo_send_message(device, NULL, "Safe conditions, the unsafe hold ends, the scheduler continues in standby");
	return false;
}

// a sequence started by hand that runs when the hold begins is aborted, once per hold; true when it was aborted, the next decision comes after its stop
bool abort_hand_sequence(indigo_device *device) {
	if (PRIVATE_DATA->hold != HOLD_RUN || PRIVATE_DATA->hand_abort_done) {
		return false;
	}
	PRIVATE_DATA->hand_abort_done = true;
	PRIVATE_DATA->current = -1;
	PRIVATE_DATA->kind = RUN_TASK;
	INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
	indigo_send_message(device, NULL, "A sequence started by hand was aborted by unsafe conditions");
	begin_stop(device, STOP_UNSAFE);
	return true;
}

// a decision during the hold; true when it is taken, false when the hold ended and the normal decision follows
bool process_hold(indigo_device *device, time_t now, bool occupied) {
	if (occupied) {
		if (abort_hand_sequence(device)) {
			return true;
		}
		// a sequence started by hand during the hold may be the operator closing the roof, it is left alone
		set_reason(device, "another sequence is running");
		return true;
	}
	PRIVATE_DATA->hand_abort_done = true;
	if (PRIVATE_DATA->hold == HOLD_RUN && !PRIVATE_DATA->unsafe_hook_done) {
		// once per hold; a task that has just run as the previous hook does not run again
		PRIVATE_DATA->unsafe_hook_done = true;
		int slot = hook_slot(device, HOOKS_UNSAFE_ITEM);
		if (slot < 0 && *indigo_get_text_item_value(HOOKS_UNSAFE_ITEM)) {
			send_hook_notice(device, "unsafe", HOOKS_UNSAFE_ITEM);
		} else if (slot >= 0 && !(slot == PRIVATE_DATA->chain_slot && PRIVATE_DATA->chain_ok)) {
			start_task(device, slot, RUN_UNSAFE_HOOK);
			return true;
		}
	}
	// a night start waits for the end of the hold
	if (process_night_end(device, now)) {
		return true;
	}
	if (hold_safe(device, now)) {
		if (!PRIVATE_DATA->paused) {
			return end_hold(device, now);
		}
		// the hold ends after the pause, when the safe hook may run
		set_reason(device, "paused");
	} else if (PRIVATE_DATA->safety.unsafe_now) {
		set_reason(device, PRIVATE_DATA->safety.unsafe_missing ? "no safety information, treated as unsafe" : "unsafe conditions");
	} else {
		double remaining = scheduler_safety_hold_remaining(&PRIVATE_DATA->safety, SETTINGS_SAFE_DELAY_ITEM->number.value, now);
		char reason[INDIGO_VALUE_SIZE];
		snprintf(reason, sizeof(reason), "unsafe hold ends in %d min", (int)ceil(remaining / 60));
		set_reason(device, reason);
		// the next check comes when the delay ends
		double check = indigo_monotonic_time() + remaining;
		if (check < PRIVATE_DATA->due.next_check) {
			PRIVATE_DATA->due.next_check = check;
		}
	}
	// a decision without a hook ends a chain of hooks
	PRIVATE_DATA->chain_slot = -1;
	return true;
}
