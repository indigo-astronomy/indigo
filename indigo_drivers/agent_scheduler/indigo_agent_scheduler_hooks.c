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
		indigo_send_message(device, NULL, "The %s hook '%s' names no task", role, name);
	} else {
		indigo_send_message(device, NULL, "The %s hook '%s' is disabled, skipped", role, name);
	}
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
			PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		}
		return;
	}
	double limit = night_limit(device);
	int start_offset = (int)SETTINGS_NIGHT_START_OFFSET_ITEM->number.value, end_offset = (int)SETTINGS_NIGHT_END_OFFSET_ITEM->number.value;
	// a new site, limit or offset changes the plan; the hourly rebuild only moves the time, so it keeps a VISIBILITY plan, see process()
	bool changed = indigo_scheduler_nights_changed(nights, latitude, longitude, elevation, limit, start_offset, end_offset);
	if (!changed && now - nights->built < SKY_REFRESH_INTERVAL) {
		return;
	}
	indigo_scheduler_nights_build(nights, now, latitude, longitude, elevation, limit, start_offset, end_offset);
	if (changed || !visibility_plan_kept(device)) {
		PRIVATE_DATA->plan_dirty = true;
		PRIVATE_DATA->plan_changed = PRIVATE_DATA->plan_changed || changed;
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

// handles the night boundaries at a decision; true when a hook was started
bool process_night(indigo_device *device, time_t now, int slot) {
	if (!PRIVATE_DATA->nights.valid) {
		return false;
	}
	// whether the night has work comes from the plan, which must include the latest changes
	if (PRIVATE_DATA->plan_dirty) {
		update_plan(device, now);
		PRIVATE_DATA->plan_dirty = false;
		PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	}
	night_notice_check(device, now);
	// at most an end and a start can be due at one decision
	for (int i = 0; i < 3; i++) {
		const scheduler_night *night = indigo_scheduler_night_at(&PRIVATE_DATA->nights, now);
		bool has_work = slot >= 0 || (night != NULL && PRIVATE_DATA->plan_first_run > 0 && PRIVATE_DATA->plan_first_run < night->end);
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
				PRIVATE_DATA->plan_dirty = true;
				if (start_night_hook(device, HOOKS_NIGHT_END_ITEM, RUN_NIGHT_END_HOOK)) {
					return true;
				}
				break;
			case SCHEDULER_NIGHT_START:
				PRIVATE_DATA->plan_dirty = true;
				if (start_night_hook(device, HOOKS_NIGHT_START_ITEM, RUN_NIGHT_START_HOOK)) {
					return true;
				}
				break;
		}
	}
	return false;
}

// -------------------------------------------------------------------------------- Unsafe hold

// reduces AGENT_AUX_SAFETY of the Auxiliary Agent to safe or unsafe and keeps the time of the latest unsafe report; runs at every pass, also while the scheduler is stopped
void evaluate_safety(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool defined = observed->safety_defined;
	bool seen = observed->safety_seen;
	indigo_property_state light = observed->safety_light;
	unsigned alerts = observed->safety_alerts;
	pthread_mutex_unlock(&observed->mutex);
	// IDLE is no information, BUSY is no safety value; both count as missing like an absent property
	bool missing = !defined || light == INDIGO_IDLE_STATE || light == INDIGO_BUSY_STATE;
	// an ALERT reverted to OK between two passes still counts
	bool alerted = light == INDIGO_ALERT_STATE || alerts != PRIVATE_DATA->safety_alerts_seen;
	bool unsafe = alerted || (missing && SAFETY_MISSING_UNSAFE_ITEM->sw.value);
	PRIVATE_DATA->safety_alerts_seen = alerts;
	// before the first Ok or Alert since the attach, e.g. after a restart, the scheduler holds until the safety is available, but the wait starts no SAFE_DELAY
	bool awaited = unsafe && !alerted && !seen;
	if (unsafe && !awaited) {
		PRIVATE_DATA->last_unsafe = now;
	}
	bool unsafe_missing = unsafe && !alerted;
	if (unsafe != PRIVATE_DATA->unsafe_now || unsafe_missing != PRIVATE_DATA->unsafe_missing || awaited != PRIVATE_DATA->safety_awaited) {
		PRIVATE_DATA->unsafe_now = unsafe;
		PRIVATE_DATA->unsafe_missing = unsafe_missing;
		PRIVATE_DATA->safety_awaited = awaited;
		PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
		schedule_save(device);
	}
}

// the seconds until the hold may end, SAFE_DELAY after the latest unsafe report
static double hold_remaining(indigo_device *device, time_t now) {
	double remaining = (double)(PRIVATE_DATA->last_unsafe - now) + SETTINGS_SAFE_DELAY_ITEM->number.value * 60;
	return remaining > 0 ? remaining : 0;
}

// the conditions have been safe for SAFE_DELAY
bool hold_safe(indigo_device *device, time_t now) {
	return !PRIVATE_DATA->unsafe_now && hold_remaining(device, now) <= 0;
}

// enters the hold while the scheduler runs: everything that runs is aborted except the hooks that put the equipment away
void enter_hold(indigo_device *device) {
	if (PRIVATE_DATA->unsafe_missing) {
		indigo_send_message(device, NULL, "No safety information, treated as unsafe, the scheduler holds");
	} else {
		indigo_send_message(device, NULL, "Unsafe conditions, the scheduler holds");
	}
	PRIVATE_DATA->hold = HOLD_RUN;
	PRIVATE_DATA->unsafe_hook_done = false;
	// the Scripting Agent runs one sequence, a sequence started by hand can run only while the scheduler runs nothing
	PRIVATE_DATA->hand_abort_done = PRIVATE_DATA->phase != RUN_IDLE;
	// the hold is not an idle period
	PRIVATE_DATA->idle_since = 0;
	PRIVATE_DATA->idle_hook_done = false;
	PRIVATE_DATA->idle_hook_reported = false;
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	schedule_save(device);
	if (PRIVATE_DATA->phase == RUN_STARTING || PRIVATE_DATA->phase == RUN_RUNNING) {
		run_kind kind = PRIVATE_DATA->kind;
		if (kind != RUN_SHUTDOWN_HOOK && kind != RUN_NIGHT_END_HOOK && kind != RUN_UNSAFE_HOOK) {
			begin_stop(device, STOP_UNSAFE);
		}
	} else if (PRIVATE_DATA->phase == RUN_STOPPING && PRIVATE_DATA->stop == STOP_PREEMPT) {
		// the preempting urgent task cannot start during the hold, the run counts as unsafe and its @preempted applies
		PRIVATE_DATA->stop = STOP_UNSAFE;
	}
}

// ends the hold at a decision; true when the safe hook was started
static bool end_hold(indigo_device *device, time_t now) {
	hold_kind kind = PRIVATE_DATA->hold;
	PRIVATE_DATA->hold = HOLD_NONE;
	PRIVATE_DATA->idle_since = 0;
	PRIVATE_DATA->idle_hook_done = false;
	PRIVATE_DATA->idle_hook_reported = false;
	PRIVATE_DATA->dirty = PRIVATE_DATA->plan_dirty = PRIVATE_DATA->plan_changed = true;
	schedule_save(device);
	if (PRIVATE_DATA->startup_pending || kind == HOLD_START) {
		// a postponed start or a startup hook interrupted by the hold: the startup hook prepares, then the night start hook
		indigo_send_message(device, NULL, "Safe conditions, the scheduler starts");
		return false;
	}
	// whether the night has work comes from the plan made without the hold
	update_plan(device, now);
	PRIVATE_DATA->plan_dirty = false;
	PRIVATE_DATA->plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	int slot = select_task(device, now);
	const scheduler_night *night = PRIVATE_DATA->nights.valid ? indigo_scheduler_night_at(&PRIVATE_DATA->nights, now) : NULL;
	// without a site there is no night, the whole time counts as night
	bool in_night = !PRIVATE_DATA->nights.valid || night != NULL;
	bool has_work = slot >= 0 || (night != NULL && PRIVATE_DATA->plan_first_run > 0 && PRIVATE_DATA->plan_first_run < night->end);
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

// a decision during the hold; true when it is taken, false when the hold ended and the normal decision follows
bool process_hold(indigo_device *device, time_t now, bool occupied) {
	if (occupied) {
		if (PRIVATE_DATA->hold == HOLD_RUN && !PRIVATE_DATA->hand_abort_done) {
			PRIVATE_DATA->hand_abort_done = true;
			PRIVATE_DATA->current = -1;
			PRIVATE_DATA->kind = RUN_TASK;
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
			indigo_send_message(device, NULL, "A sequence started by hand was aborted by unsafe conditions");
			begin_stop(device, STOP_UNSAFE);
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
	// the night end hook puts the equipment away at its boundary; a night start waits for the end of the hold
	if (PRIVATE_DATA->nights.valid && PRIVATE_DATA->night_state.handled && PRIVATE_DATA->night_state.started) {
		if (indigo_scheduler_night_decide(&PRIVATE_DATA->night_state, &PRIVATE_DATA->nights, now, false) == SCHEDULER_NIGHT_END) {
			PRIVATE_DATA->plan_dirty = true;
			if (start_night_hook(device, HOOKS_NIGHT_END_ITEM, RUN_NIGHT_END_HOOK)) {
				return true;
			}
		}
	}
	if (hold_safe(device, now)) {
		return end_hold(device, now);
	}
	if (PRIVATE_DATA->unsafe_now) {
		set_reason(device, PRIVATE_DATA->unsafe_missing ? "no safety information, treated as unsafe" : "unsafe conditions");
	} else {
		double remaining = hold_remaining(device, now);
		char reason[INDIGO_VALUE_SIZE];
		snprintf(reason, sizeof(reason), "unsafe hold ends in %d min", (int)ceil(remaining / 60));
		set_reason(device, reason);
		// the next check comes when the delay ends
		double check = indigo_monotonic_time() + remaining;
		if (check < PRIVATE_DATA->next_check) {
			PRIVATE_DATA->next_check = check;
		}
	}
	// a decision without a hook ends a chain of hooks
	PRIVATE_DATA->chain_slot = -1;
	return true;
}
