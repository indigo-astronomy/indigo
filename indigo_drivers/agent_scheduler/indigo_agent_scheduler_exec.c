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

/** INDIGO Scheduler agent, sequencer ownership, runs, observation data, selection, state machine and the pass
 \file indigo_agent_scheduler_exec.c
 */

#include "indigo_agent_scheduler_internal.h"

// -------------------------------------------------------------------------------- Sequencer owner

// SEQUENCER_OWNER names the scheduler and the configured agents as the Scripting Agent knows them; the solver counts only when one is configured
static bool owner_matches(indigo_device *device, char owner[OWNER_COUNT][INDIGO_NAME_SIZE]) {
	if (strcmp(owner[OWNER_NAME], device->name)) {
		return false;
	}
	for (int i = OWNER_IMAGER; i < OWNER_COUNT; i++) {
		agent_role role = owner_item_roles[i];
		if (role == ROLE_SOLVER && *agent_name(device, ROLE_SOLVER) == 0) {
			continue;
		}
		char expected[INDIGO_NAME_SIZE];
		scripting_view(agent_name(device, ROLE_SCRIPTING), agent_name(device, role), expected);
		if (strcmp(owner[i], expected)) {
			return false;
		}
	}
	return true;
}

static bool owner_is_current(indigo_device *device) {
	char owner[OWNER_COUNT][INDIGO_NAME_SIZE];
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	memcpy(owner, PRIVATE_DATA->observed.owner, sizeof(owner));
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	return owner_matches(device, owner);
}

// takes the sequencer for the scheduler with the configured agents, or releases it; a Scripting Agent with an older Sequencer.js ignores both
static void send_owner_script(indigo_device *device, bool take) {
	int token = ++PRIVATE_DATA->token;
	const char *scripting = agent_name(device, ROLE_SCRIPTING);
	char *script = take ? take_script(scripting, device->name, agent_name(device, owner_item_roles[OWNER_IMAGER]), agent_name(device, owner_item_roles[OWNER_MOUNT]), agent_name(device, owner_item_roles[OWNER_GUIDER]), agent_name(device, owner_item_roles[OWNER_SOLVER]), token) : release_script(scripting, device->name, token);
	// recorded before it is sent, so that its effect always finds it; a script like the last one recorded adds nothing to match, it only extends that one to its token
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	char kind = take ? 'T' : 'R';
	pthread_mutex_lock(&observed->mutex);
	if (observed->owner_script_count == 0 || observed->owner_scripts[observed->owner_script_count - 1] != kind) {
		if (observed->owner_script_count == MAX_OWNER_SCRIPTS) {
			remove_owner_scripts(observed, 1);
		}
		observed->owner_scripts[observed->owner_script_count++] = kind;
	}
	observed->owner_script_tokens[observed->owner_script_count - 1] = token;
	pthread_mutex_unlock(&observed->mutex);
	PRIVATE_DATA->owner_sent = indigo_monotonic_time();
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "%s the sequencer of %s", take ? "Taking" : "Releasing", agent_name(device, ROLE_SCRIPTING));
	const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
	const char *values[] = { script };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
	free(script);
}

// the release at the end of a run; a release by hand lasts until the next START, the scheduler then releases nothing
void release_owner(indigo_device *device) {
	if (PRIVATE_DATA->owner_held && !PRIVATE_DATA->owner_released) {
		pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
		bool present = PRIVATE_DATA->observed.scripting_present;
		pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
		if (present) {
			send_owner_script(device, false);
		}
	}
	PRIVATE_DATA->owner_held = false;
}

// -------------------------------------------------------------------------------- Run phase and process

// the run phase changes only here and in begin_stop(), the stop reason of a STOPPING run in set_stop_reason() and begin_stop(); the debug check that the change is listed has no side effect
static void set_phase(indigo_device *device, run_phase phase) {
	assert(scheduler_phase_transition_listed(PRIVATE_DATA->phase, PRIVATE_DATA->stop, phase, PRIVATE_DATA->stop));
	PRIVATE_DATA->phase = phase;
}

// another reason of a stop already in progress
void set_stop_reason(indigo_device *device, stop_reason reason) {
	assert(scheduler_phase_transition_listed(PRIVATE_DATA->phase, PRIVATE_DATA->stop, PRIVATE_DATA->phase, reason));
	PRIVATE_DATA->stop = reason;
}

scheduler_process_state process_state(indigo_device *device) {
	return scheduler_process_state_of(PRIVATE_DATA->started, PRIVATE_DATA->stop_requested, PRIVATE_DATA->automatic_stop, PRIVATE_DATA->hold);
}

// the debug check that a change of the process state from the state given is listed; it has no side effect
void check_process_transition(indigo_device *device, scheduler_process_state from) {
	assert(scheduler_process_transition_listed(from, process_state(device)));
	(void)device;
	(void)from;
}

// -------------------------------------------------------------------------------- Running tasks

void set_reason(indigo_device *device, const char *reason) {
	INDIGO_COPY_VALUE(PRIVATE_DATA->reason, reason ? reason : "");
	PRIVATE_DATA->reason_follows_plan = false;
}

// an edit made while the task ran replaces the text when the run ends; after_abort_task is set only when ABORT_TASK ended this run, the task then stays ABORTED until a later edit or a reset.
// A hook run of a task left ABORTED earlier is not such a run, its edit queues the task as every edit does
static void apply_pending_edit(indigo_device *device, scheduler_task *task, int slot, bool after_abort_task) {
	if (task->pending_text) {
		char *text = task->pending_text;
		task->pending_text = NULL;
		replace_text(device, slot, text, &task->pending_header, after_abort_task);
		free(text);
	}
}

// a stop with Ok never lowers a pending stop with Alert, an abort or a failed hook, which keeps its state and text; returns false then
bool request_stop(indigo_device *device, indigo_property_state state, const char *text) {
	if (PRIVATE_DATA->stop_requested && PRIVATE_DATA->stop_state == INDIGO_ALERT_STATE && state != INDIGO_ALERT_STATE) {
		return false;
	}
	scheduler_process_state from = process_state(device);
	if (!PRIVATE_DATA->stop_requested) {
		PRIVATE_DATA->shutdown_state = SHUTDOWN_DUE;
		PRIVATE_DATA->shutdown_retry = 0;
	}
	PRIVATE_DATA->stop_requested = true;
	PRIVATE_DATA->automatic_stop = false;
	PRIVATE_DATA->stop_state = state;
	INDIGO_COPY_VALUE(PRIVATE_DATA->stop_text, text);
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	check_process_transition(device, from);
	return true;
}

// -------------------------------------------------------------------------------- Observation data

// the Imager Agent as it is before the scheduler labels a run, so that all folders hang off the same base
void capture_original(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	PRIVATE_DATA->original_valid = observed->imager_known;
	PRIVATE_DATA->original_has_subdir = observed->imager_has_subdir;
	INDIGO_COPY_VALUE(PRIVATE_DATA->original_dir, observed->imager_dir);
	INDIGO_COPY_VALUE(PRIVATE_DATA->original_subdir, observed->imager_subdir);
	INDIGO_COPY_VALUE(PRIVATE_DATA->original_object, observed->imager_object);
	pthread_mutex_unlock(&observed->mutex);
}

static bool absolute_path(const char *path) {
	return path[0] == '/' || path[0] == '\\' || (isalpha((unsigned char)path[0]) && path[1] == ':');
}

// the part of path below the folder dir, without leading separators; NULL when path is neither dir nor below it
static const char *path_below(const char *path, const char *dir) {
	size_t length = strlen(dir);
	if (length == 0) {
		return NULL;
	}
	while (length > 0 && (dir[length - 1] == '/' || dir[length - 1] == '\\')) {
		length--;
	}
	if (strncmp(path, dir, length) || (path[length] && path[length] != '/' && path[length] != '\\')) {
		return NULL;
	}
	for (path += length; *path == '/' || *path == '\\'; path++)
		;
	return path;
}

// BASE as a SUBDIR prefix: '/' separates the folders, repeated and trailing separators are dropped, the characters the CCD driver does not keep in a folder name become '_';
// false for a BASE that the CCD driver refuses in SUBDIR: absolute, with a '.' or '..' folder or with %nS, %I or %M
static bool scheduler_relative_base(const char *base, char *relative, size_t size) {
	size_t length = 0;
	if (absolute_path(base)) {
		return false;
	}
	for (const char *p = base; *p;) {
		if (*p == '/' || *p == '\\') {
			p++;
			continue;
		}
		size_t segment = strcspn(p, "/\\");
		if ((segment == 1 && p[0] == '.') || (segment == 2 && p[0] == '.' && p[1] == '.')) {
			return false;
		}
		if (length > 0 && length < size - 1) {
			relative[length++] = '/';
		}
		for (size_t i = 0; i < segment && length < size - 1; i++) {
			unsigned char c = (unsigned char)p[i];
			if (c == '%') {
				// the placeholder and its modifier, as the CCD driver reads them
				char next = p[i + 1], token = next, modifier = 0;
				if (next && p[i + 2] && ((isdigit((unsigned char)next) && strchr("EtTSI", p[i + 2])) || ((next == '.' || next == '-') && strchr("DNHdh", p[i + 2])))) {
					modifier = next;
					token = p[i + 2];
				}
				if ((token == 'S' && modifier) || token == 'I' || token == 'M') {
					return false;
				}
			}
			relative[length++] = isalnum(c) || strchr("-_. ()[]{}+=@#$%&!~^", c) ? (char)c : '_';
		}
		p += segment;
	}
	relative[length] = 0;
	return true;
}

bool scheduler_base_valid(const char *base) {
	char relative[INDIGO_VALUE_SIZE];
	return absolute_path(base) || scheduler_relative_base(base, relative, sizeof(relative));
}

typedef enum {
	FOLDER_NONE = 0,
	// the folder is set in SUBDIR, relative to DIR
	FOLDER_SUBDIR,
	// the folder is set in DIR: a camera without SUBDIR or a BASE outside DIR
	FOLDER_DIR
} folder_kind;

// an absolute BASE of an earlier version below the folder of the Imager Agent is kept as the part after that folder
static void migrate_base(indigo_device *device) {
	const char *base = indigo_get_text_item_value(DATA_DIR_BASE_ITEM);
	char relative[INDIGO_VALUE_SIZE];
	const char *below;
	if (!PRIVATE_DATA->original_has_subdir || !absolute_path(base) || (below = path_below(base, PRIVATE_DATA->original_dir)) == NULL || !scheduler_relative_base(below, relative, sizeof(relative))) {
		return;
	}
	char previous[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(previous, base);
	indigo_set_text_item_value(DATA_DIR_BASE_ITEM, relative);
	DATA_DIR_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, DATA_DIR_PROPERTY, "The base folder '%s' is below the Imager Agent folder '%s', it is kept as '%s'", previous, PRIVATE_DATA->original_dir, relative);
	schedule_save(device);
}

// the folder of the task: the @folder key decides, the FOLDER setting gives every task its own folder named after it, the PROJECT setting puts it below a folder named after @project; a hook gets a folder only from @folder
// the folder is BASE/[<project>/]<name> in SUBDIR; a camera without SUBDIR or an absolute BASE outside DIR sets <base>/[<project>/]<name>/ in DIR as before SUBDIR, where an empty BASE is DIR and a relative one is below DIR
static folder_kind data_directory(indigo_device *device, scheduler_task *task, bool hook, char *directory, size_t size) {
	char folder[SCHEDULER_RUN_FOLDER_SIZE];
	if (!indigo_scheduler_run_folder(&task->header, hook, DATA_FOLDER_ITEM->sw.value, DATA_PROJECT_ITEM->sw.value, folder, sizeof(folder))) {
		return FOLDER_NONE;
	}
	migrate_base(device);
	const char *base = indigo_get_text_item_value(DATA_DIR_BASE_ITEM);
	char relative[INDIGO_VALUE_SIZE];
	if (PRIVATE_DATA->original_has_subdir && scheduler_relative_base(base, relative, sizeof(relative))) {
		int length = snprintf(directory, size, "%s%s%s", relative, *relative ? "/" : "", folder);
		return length > 0 && (size_t)length < size ? FOLDER_SUBDIR : FOLDER_NONE;
	}
	if (!PRIVATE_DATA->original_has_subdir) {
		indigo_send_message(device, BUSY_PROPERTY, "Warning: the camera of the Imager Agent has no subfolder (CCD_LOCAL_MODE.SUBDIR), the folder of '%s' is set in its directory", task->header.name);
	} else {
		indigo_send_message(device, BUSY_PROPERTY, "Warning: the base folder '%s' is not below the Imager Agent folder '%s', the folder of '%s' is set in its directory and its frames are not listed by the Imager Agent", base, PRIVATE_DATA->original_dir, task->header.name);
	}
	char parent[INDIGO_VALUE_SIZE];
	if (*base == 0 || absolute_path(base)) {
		INDIGO_COPY_VALUE(parent, *base ? base : PRIVATE_DATA->original_dir);
	} else {
		size_t length = strlen(PRIVATE_DATA->original_dir);
		bool terminated = length == 0 || PRIVATE_DATA->original_dir[length - 1] == '/' || PRIVATE_DATA->original_dir[length - 1] == INDIGO_PATH_SEPATATOR;
		int written = snprintf(parent, sizeof(parent), "%s%s%s", PRIVATE_DATA->original_dir, terminated ? "" : (char[]){ INDIGO_PATH_SEPATATOR, 0 }, base);
		if (written < 0 || (size_t)written >= sizeof(parent)) {
			return FOLDER_NONE;
		}
	}
	size_t length = strlen(parent);
	bool terminated = length == 0 || parent[length - 1] == '/' || parent[length - 1] == INDIGO_PATH_SEPATATOR;
	int written = snprintf(directory, size, "%s%s%s%c", parent, terminated ? "" : (char[]){ INDIGO_PATH_SEPATATOR, 0 }, folder, INDIGO_PATH_SEPATATOR);
	return written > 0 && (size_t)written < size ? FOLDER_DIR : FOLDER_NONE;
}

// a FITS string value is quoted, a quote inside it is doubled, the whole value is at most 58 characters long
static void fits_string(const char *text, char *value, size_t size) {
	size_t length = 0;
	value[length++] = '\'';
	for (; *text; text++) {
		size_t needed = *text == '\'' ? 2 : 1;
		if (length + needed > 57 || length + needed + 2 > size) {
			break;
		}
		while (needed--) {
			value[length++] = *text;
		}
	}
	value[length++] = '\'';
	value[length] = 0;
}

static void set_fits_header(indigo_device *device, const char *keyword, const char *value) {
	const char *items[] = { CCD_SET_FITS_HEADER_KEYWORD_ITEM_NAME, CCD_SET_FITS_HEADER_VALUE_ITEM_NAME };
	const char *values[] = { keyword, value };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_IMAGER), CCD_SET_FITS_HEADER_PROPERTY_NAME, 2, items, values);
}

// the data headers a task can set, the bit of each one is its index
static const struct {
	const char *keyword;
	size_t offset;
} data_headers[] = {
	{ "OBSERVER", offsetof(scheduler_header, observer) },
	{ "PI_NAME", offsetof(scheduler_header, pi) },
	{ "PROPID", offsetof(scheduler_header, project) }
};

// labels the data of a run with its task, before the script runs; nothing is applied when the Imager Agent is not known
// a hook may deselect the camera, which takes CCD_LOCAL_MODE from the Imager Agent and loses the restore, so a hook is not labelled; only its @folder sets the folder
static void apply_context(indigo_device *device, scheduler_task *task) {
	bool hook = PRIVATE_DATA->kind != RUN_TASK;
	PRIVATE_DATA->context_applied = PRIVATE_DATA->context_fits = false;
	PRIVATE_DATA->context_headers = 0;
	if (!PRIVATE_DATA->original_valid) {
		capture_original(device);
	}
	if (!PRIVATE_DATA->original_valid) {
		return;
	}
	const char *items[2];
	const char *values[2];
	int count = 0;
	char directory[INDIGO_VALUE_SIZE];
	if (DATA_OBJECT_ITEM->sw.value && !hook) {
		items[count] = CCD_LOCAL_MODE_OBJECT_ITEM_NAME;
		values[count++] = task->header.name;
	}
	folder_kind kind = data_directory(device, task, hook, directory, sizeof(directory));
	if (kind != FOLDER_NONE) {
		items[count] = kind == FOLDER_SUBDIR ? CCD_LOCAL_MODE_SUBDIR_ITEM_NAME : CCD_LOCAL_MODE_DIR_ITEM_NAME;
		values[count++] = directory;
	}
	if (count > 0) {
		indigo_change_text_property(agent_client, agent_name(device, ROLE_IMAGER), CCD_LOCAL_MODE_PROPERTY_NAME, count, items, values);
		PRIVATE_DATA->context_applied = true;
	}
	if (DATA_FITS_ITEM->sw.value && !hook) {
		char value[INDIGO_VALUE_SIZE];
		fits_string(task->header.name, value, sizeof(value));
		set_fits_header(device, "SCHTASK", value);
		// the run ID, "#<task ID>.<run>"
		char run[32];
		snprintf(run, sizeof(run), "#%d.%d", task->id, PRIVATE_DATA->run_id);
		fits_string(run, value, sizeof(value));
		set_fits_header(device, "SCHRUN", value);
		// the NIGHT column of the running record, begun just before, so that the frames and the history name the same night
		fits_string(PRIVATE_DATA->records.running.night, value, sizeof(value));
		set_fits_header(device, "SCHNIGHT", value);
		for (int i = 0; i < 3; i++) {
			const char *text = (const char *)&task->header + data_headers[i].offset;
			if (*text) {
				fits_string(text, value, sizeof(value));
				set_fits_header(device, data_headers[i].keyword, value);
				PRIVATE_DATA->context_headers |= 1 << i;
			}
		}
		PRIVATE_DATA->context_applied = PRIVATE_DATA->context_fits = true;
	}
}

// puts the Imager Agent back as it was found, after a run of any outcome
static void restore_context(indigo_device *device) {
	if (!PRIVATE_DATA->context_applied) {
		return;
	}
	PRIVATE_DATA->context_applied = false;
	// the directory, the subfolder and the object name captured at the start, so that neither the folder of the run nor a set_directory() of its script outlives it
	const char *items[3];
	const char *values[3];
	int count = 0;
	items[count] = CCD_LOCAL_MODE_DIR_ITEM_NAME;
	values[count++] = PRIVATE_DATA->original_dir;
	if (PRIVATE_DATA->original_has_subdir) {
		items[count] = CCD_LOCAL_MODE_SUBDIR_ITEM_NAME;
		values[count++] = PRIVATE_DATA->original_subdir;
	}
	items[count] = CCD_LOCAL_MODE_OBJECT_ITEM_NAME;
	values[count++] = PRIVATE_DATA->original_object;
	indigo_change_text_property(agent_client, agent_name(device, ROLE_IMAGER), CCD_LOCAL_MODE_PROPERTY_NAME, count, items, values);
	if (PRIVATE_DATA->context_fits) {
		static const char *keywords[] = { "SCHTASK", "SCHRUN", "SCHNIGHT" };
		for (int i = 0; i < 3; i++) {
			indigo_change_text_property_1(agent_client, agent_name(device, ROLE_IMAGER), CCD_REMOVE_FITS_HEADERS_PROPERTY_NAME, CCD_REMOVE_FITS_HEADER_KEYWORD_ITEM_NAME, "%s", keywords[i]);
		}
		for (int i = 0; i < 3; i++) {
			if (PRIVATE_DATA->context_headers & (1 << i)) {
				indigo_change_text_property_1(agent_client, agent_name(device, ROLE_IMAGER), CCD_REMOVE_FITS_HEADERS_PROPERTY_NAME, CCD_REMOVE_FITS_HEADER_KEYWORD_ITEM_NAME, "%s", data_headers[i].keyword);
			}
		}
		PRIVATE_DATA->context_headers = 0;
		PRIVATE_DATA->context_fits = false;
	}
	// a stopped scheduler takes the Imager Agent as it is the next time
	if (!PRIVATE_DATA->started) {
		PRIVATE_DATA->original_valid = false;
	}
}

// a track rate offset that a run set, e.g. by set_object_motion() of a task with @motion, never carries into another run: MOUNT_TRACK_RATE_OFFSET of the Mount Agent is set to 0 before every run and after every run of a task or a hook, whatever ended it;
// it is sent whenever the Mount Agent has the property, so that it follows a change still on its way to the mount; a mount without a track rate offset has no such property, nothing is sent then and that is no error
static void clear_track_rate_offset(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	bool defined = PRIVATE_DATA->observed.track_offset_defined;
	bool dec = PRIVATE_DATA->observed.track_offset_dec;
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	if (!defined) {
		return;
	}
	const char *items[] = { MOUNT_TRACK_RATE_OFFSET_RA_ITEM_NAME, MOUNT_TRACK_RATE_OFFSET_DEC_ITEM_NAME };
	const double values[] = { 0, 0 };
	indigo_change_number_property(agent_client, agent_name(device, ROLE_MOUNT), MOUNT_TRACK_RATE_OFFSET_PROPERTY_NAME, dec ? 2 : 1, items, values);
}

void stop_scheduler(indigo_device *device, indigo_property_state state, const char *message) {
	scheduler_process_state from = process_state(device);
	// the hold ends with the stop, and the stopped period lasts until the next START
	end_event(device, RECORD_KIND_HOLD);
	if (PRIVATE_DATA->started) {
		begin_event(device, RECORD_KIND_STOPPED, message);
	}
	release_owner(device);
	PRIVATE_DATA->started = false;
	if (!PRIVATE_DATA->context_applied) {
		PRIVATE_DATA->original_valid = false;
	}
	PRIVATE_DATA->stop_requested = false;
	PRIVATE_DATA->startup_pending = false;
	PRIVATE_DATA->shutdown_ran = false;
	// last_unsafe stays, a later START waits again if needed
	PRIVATE_DATA->hold = HOLD_NONE;
	// the last reason stays, a stopped scheduler does not follow the plan
	PRIVATE_DATA->reason_follows_plan = false;
	// the pause ends with the stop
	if (PRIVATE_DATA->paused || PAUSE_PROCESS_PROPERTY->state != INDIGO_OK_STATE) {
		set_paused(device, false, NULL);
	}
	check_process_transition(device, from);
	set_scheduler_state(device, state, message);
}

// AGENT_PAUSE_PROCESS is Busy with PAUSE_WAIT on while the scheduler is paused, Ok with it off otherwise
// the pauses of the current run are left out of AGENT_SCHEDULER_TASK_PROGRESS and the measured duration; a hook exempt from the pause goes on, so its time counts
static void count_pause(indigo_device *device, bool paused) {
	time_t now = time(NULL);
	if (paused && PRIVATE_DATA->run_pause_start == 0 && PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->current >= 0 && !scheduler_pause_exempt(PRIVATE_DATA->kind)) {
		PRIVATE_DATA->run_pause_start = now;
	} else if (!paused && PRIVATE_DATA->run_pause_start != 0) {
		PRIVATE_DATA->run_paused += now - PRIVATE_DATA->run_pause_start;
		PRIVATE_DATA->run_pause_start = 0;
	}
}

void set_paused(indigo_device *device, bool paused, const char *message) {
	count_pause(device, paused);
	PRIVATE_DATA->paused = paused;
	PAUSE_PROCESS_WAIT_ITEM->sw.value = paused;
	PAUSE_PROCESS_PROPERTY->state = paused ? INDIGO_BUSY_STATE : INDIGO_OK_STATE;
	if (message != NULL) {
		indigo_update_property(device, PAUSE_PROCESS_PROPERTY, "%s", message);
	} else {
		indigo_update_property(device, PAUSE_PROCESS_PROPERTY, NULL);
	}
}

// the pause of the scheduler is set on the Scripting Agent for a running task or hook, from the start of its sequence to its end; Sequencer.js pauses before the next operation and clears the pause when the sequence ends or is aborted, a hook exempt from the pause is never paused
void forward_pause(indigo_device *device) {
	if (PRIVATE_DATA->phase != RUN_RUNNING || scheduler_pause_exempt(PRIVATE_DATA->kind) || PRIVATE_DATA->paused == PRIVATE_DATA->pause_forwarded) {
		return;
	}
	PRIVATE_DATA->pause_forwarded = PRIVATE_DATA->paused;
	indigo_change_switch_property_1(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_PAUSE_PROCESS_PROPERTY_NAME, AGENT_PAUSE_PROCESS_WAIT_ITEM_NAME, PRIVATE_DATA->paused);
}

// the running record of a run that starts, SCHEDULER_DATA_MODEL.md section 3, with the priority column of the plan, the expected end and quality and the type of the target and the position given to the run (empty for none)
static void begin_run_record(indigo_device *device, scheduler_task *task, run_kind kind, const char *target) {
	scheduler_record *run = &PRIVATE_DATA->records.running;
	char priority[SCHEDULER_PRIORITY_SIZE], text[SCHEDULER_PRIORITY_SIZE];
	memset(run, 0, sizeof(*run));
	run->task = task->id;
	run->number = PRIVATE_DATA->run_id;
	run->start = PRIVATE_DATA->run_start;
	if (kind != RUN_TASK) {
		run->kind = RECORD_KIND_HOOK;
		snprintf(priority, sizeof(priority), "hook %s", plan_hook_name(kind));
	} else {
		run->kind = is_urgent(task) ? RECORD_KIND_URGENT : RECORD_KIND_TASK;
		snprintf(priority, sizeof(priority), "%s", task_priority_text(device, task, text, sizeof(text)));
		run->done = task->runs;
		run->repeat = task->header.repeat;
		run->target_type = indigo_scheduler_header_target_type(&task->header);
		// the project of the run, whatever the accounting mode and a later edit: the stored spelling of a known project, otherwise the @project text; the run is bound to the project and the current semester it is charged to at its end
		accounting_run_started(device, task, run);
	}
	run->end = run->start + task_duration(task, NULL);
	run->state = RECORD_RUNNING;
	run->quality = run_quality(device, task, run->start, run->end);
	scheduler_night_date(run->start, site_longitude(device), run->night, sizeof(run->night));
	scheduler_record_set_text(run, task->header.name, priority, "");
	snprintf(run->target, sizeof(run->target), "%s", target);
	PRIVATE_DATA->records.running_valid = true;
	scheduler_records_touch(&PRIVATE_DATA->records);
}

// the end of the current run: its record is appended to the log and the history, with the successful runs counted and the quality achieved, or the expected one when the sky grid no longer covers the start
static void add_history(indigo_device *device, scheduler_task *task, run_result result, const char *reason) {
	scheduler_record *run = &PRIVATE_DATA->records.running;
	if (!PRIVATE_DATA->records.running_valid) {
		begin_run_record(device, task, PRIVATE_DATA->kind, "");
	}
	PRIVATE_DATA->records.running_valid = false;
	scheduler_records_touch(&PRIVATE_DATA->records);
	run->end = time(NULL);
	run->state = run_result_state(result);
	if (run->repeat > 0 && result == RESULT_SUCCEEDED) {
		run->done = task->runs + 1;
	}
	int quality = run_quality(device, task, run->start, run->end);
	if (quality >= 0) {
		run->quality = quality;
	}
	scheduler_record_set_text(run, run->name, run->priority, reason);
	finish_record(device, run);
}

// a run or hook that ends RUN_END_TOLERANCE or more before or after its planned end changes the plan, which is computed anew from its end; one that ends on time keeps it
static void check_run_end(indigo_device *device, scheduler_task *task, time_t now) {
	time_t planned = PRIVATE_DATA->run_start + task_duration(task, NULL);
	// a run the plan ends earlier, at the start of an urgent task, is planned again after it, which it no longer needs
	if (labs((long)(now - planned)) >= RUN_END_TOLERANCE || planned_run_end(device) < planned) {
		PRIVATE_DATA->due.plan_changed = true;
	}
}

// a hook runs outside the state machine of its task
static void finish_hook(indigo_device *device, run_result result, const char *message) {
	int slot = PRIVATE_DATA->current;
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	run_kind kind = PRIVATE_DATA->kind;
	check_run_end(device, task, time(NULL));
	restore_context(device);
	clear_track_rate_offset(device);
	add_history(device, task, result, message);
	set_phase(device, RUN_IDLE);
	PRIVATE_DATA->current = -1;
	PRIVATE_DATA->kind = RUN_TASK;
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = true;
	if (result == RESULT_UNSAFE) {
		indigo_send_message(device, NULL, "Hook '%s' aborted by unsafe conditions", task->header.name);
	} else if (result != RESULT_SUCCEEDED) {
		indigo_send_message(device, NULL, "Hook '%s' %s%s%s", task->header.name, run_result_names[result], message && *message ? ": " : "", message ? message : "");
	} else {
		indigo_send_message(device, NULL, "Hook '%s' completed", task->header.name);
	}
	switch (kind) {
		case RUN_STARTUP_HOOK:
			if (result == RESULT_UNSAFE) {
				// interrupted by the unsafe hold, the startup hook runs again after it
				PRIVATE_DATA->startup_pending = true;
			} else if (result != RESULT_SUCCEEDED && !PRIVATE_DATA->stop_requested) {
				// an ABORT during the startup hook already requested the stop, which runs the shutdown hook
				stop_scheduler(device, INDIGO_ALERT_STATE, "The startup hook failed, the scheduler stopped");
			}
			break;
		case RUN_SHUTDOWN_HOOK:
			if (PRIVATE_DATA->stop_requested) {
				stop_scheduler(device, result == RESULT_SUCCEEDED ? PRIVATE_DATA->stop_state : INDIGO_ALERT_STATE, PRIVATE_DATA->stop_text);
			} else {
				// START during the shutdown hook continues scheduling, after the startup hook prepares again
				PRIVATE_DATA->shutdown_ran = false;
				PRIVATE_DATA->startup_pending = *indigo_get_text_item_value(HOOKS_STARTUP_ITEM) != 0;
			}
			break;
		case RUN_IDLE_HOOK:
			PRIVATE_DATA->idle_hook_done = true;
			break;
		case RUN_NIGHT_START_HOOK:
		case RUN_RESUME_HOOK:
		case RUN_SAFE_HOOK:
			if (result == RESULT_SUCCEEDED) {
				PRIVATE_DATA->standby = false;
			} else if (result != RESULT_UNSAFE && !PRIVATE_DATA->stop_requested) {
				// the equipment is half prepared, the shutdown hook puts it away; an unsafe hold leaves the standby as it is, the safe or resume hook prepares later
				request_stop(device, INDIGO_ALERT_STATE, kind == RUN_NIGHT_START_HOOK ? "The night start hook failed, the scheduler stopped" : kind == RUN_RESUME_HOOK ? "The resume hook failed, the scheduler stopped" : "The safe hook failed, the scheduler stopped");
			}
			break;
		case RUN_UNSAFE_HOOK:
			if (result == RESULT_FAILED && !PRIVATE_DATA->stop_requested) {
				request_stop(device, INDIGO_ALERT_STATE, "The unsafe hook failed, the scheduler stopped");
			}
			break;
		case RUN_NIGHT_END_HOOK:
		case RUN_TASK:
			break;
	}
	// a hook interrupted by the unsafe hold ends no chain, a following hook naming the same task runs again
	PRIVATE_DATA->chain_slot = result == RESULT_UNSAFE ? -1 : slot;
	PRIVATE_DATA->chain_ok = result == RESULT_SUCCEEDED;
	apply_pending_edit(device, task, slot, false);
	schedule_save(device);
}

// a one-off urgent task that ends leaves the task list, its outcome is counted apart
static void count_urgent(indigo_device *device, bool success) {
	if (success) {
		if (PRIVATE_DATA->urgent_done < MAX_URGENT_COUNT) {
			PRIVATE_DATA->urgent_done++;
		}
	} else if (PRIVATE_DATA->urgent_failed < MAX_URGENT_COUNT) {
		PRIVATE_DATA->urgent_failed++;
	}
}

// the message of a task state transition, sent right after the transition; message is the reason of a failure
static void send_task_message(indigo_device *device, scheduler_task *task, scheduler_task_message kind, const char *message) {
	switch (kind) {
		case TASK_MESSAGE_NONE:
			break;
		case TASK_MESSAGE_COMPLETED:
			indigo_send_message(device, NULL, "Task '%s' completed", task->header.name);
			break;
		case TASK_MESSAGE_COMPLETED_RUN:
			indigo_send_message(device, NULL, "Task '%s' completed run %d of %d", task->header.name, task->runs + task->cadence_missed, task->header.repeat);
			break;
		case TASK_MESSAGE_FAILED_RETRIED:
			indigo_send_message(device, NULL, "Task '%s' failed%s%s, it will be retried", task->header.name, message && *message ? ": " : "", message ? message : "");
			break;
		case TASK_MESSAGE_FAILED:
			indigo_send_message(device, NULL, "Task '%s' failed%s%s", task->header.name, message && *message ? ": " : "", message ? message : "");
			break;
		case TASK_MESSAGE_PREEMPTED_FAILED:
			indigo_send_message(device, NULL, "Task '%s' preempted by an urgent task and failed", task->header.name);
			break;
		case TASK_MESSAGE_PREEMPTED_RETRIED:
			indigo_send_message(device, NULL, "Task '%s' preempted by an urgent task, it will be retried", task->header.name);
			break;
		case TASK_MESSAGE_ABORTED:
			indigo_send_message(device, NULL, "Task '%s' aborted", task->header.name);
			break;
		case TASK_MESSAGE_ABORTED_DELETED:
			indigo_send_message(device, NULL, "Task '%s' aborted and deleted", task->header.name);
			break;
		case TASK_MESSAGE_UNSAFE_FAILED:
			indigo_send_message(device, NULL, "Task '%s' aborted by unsafe conditions and failed", task->header.name);
			break;
		case TASK_MESSAGE_UNSAFE_RETRIED:
			indigo_send_message(device, NULL, "Task '%s' aborted by unsafe conditions, it will be retried", task->header.name);
			break;
		case TASK_MESSAGE_EXPIRED:
			indigo_send_message(device, NULL, "Task '%s' expired", task->header.name);
			break;
		case TASK_MESSAGE_CONDITIONS_FAILED:
			indigo_send_message(device, NULL, "Task '%s' aborted by the sky conditions and failed", task->header.name);
			break;
		case TASK_MESSAGE_CONDITIONS_RETRIED:
			indigo_send_message(device, NULL, "Task '%s' aborted by the sky conditions, it will be retried", task->header.name);
			break;
		case TASK_MESSAGE_ABORTED_TASK:
			indigo_send_message(device, NULL, "Task '%s' aborted, it runs again after a reset or an edit", task->header.name);
			break;
		case TASK_MESSAGE_MISSED_CONTINUED:
		case TASK_MESSAGE_MISSED_COMPLETED:
		case TASK_MESSAGE_MISSED_RESTARTED:
		case TASK_MESSAGE_MISSED_FAILED:
			// told by missed_window() with the window
			break;
	}
}

// removes a task the transition took out of the list, a one-off urgent task is counted; returns whether the task was removed
static bool remove_finished_task(indigo_device *device, int slot, scheduler_task_removal removal) {
	switch (removal) {
		case TASK_KEEP:
			return false;
		case TASK_REMOVE_DONE:
			count_urgent(device, true);
			break;
		case TASK_REMOVE_FAILED:
			count_urgent(device, false);
			break;
		case TASK_REMOVE:
			break;
	}
	remove_task(device, slot);
	return true;
}

// a SUCCEEDED run is charged with its measured time to the project and the semester it started with, SCHEDULER.md "Charge"; the history row carries the charge
static void charge_run(indigo_device *device, scheduler_task *task, bool success, long long measured) {
	if (!PRIVATE_DATA->records.running_valid) {
		begin_run_record(device, task, PRIVATE_DATA->kind, "");
	}
	accounting_run_finished(device, task, &PRIVATE_DATA->records.running, success, measured);
}

static void finish_task(indigo_device *device, bool success, const char *message) {
	if (PRIVATE_DATA->kind != RUN_TASK) {
		finish_hook(device, success ? RESULT_SUCCEEDED : RESULT_FAILED, message);
		return;
	}
	int slot = PRIVATE_DATA->current;
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	time_t now = time(NULL);
	check_run_end(device, task, now);
	restore_context(device);
	clear_track_rate_offset(device);
	// the measured duration leaves out the pauses of the run, as AGENT_SCHEDULER_TASK_PROGRESS does
	time_t paused = PRIVATE_DATA->run_paused + (PRIVATE_DATA->run_pause_start != 0 ? now - PRIVATE_DATA->run_pause_start : 0);
	charge_run(device, task, success, now - (PRIVATE_DATA->run_start + paused));
	add_history(device, task, success ? RESULT_SUCCEEDED : RESULT_FAILED, message);
	scheduler_task_outcome outcome = scheduler_task_finish_run(task, success, PRIVATE_DATA->run_start + paused, now);
	send_task_message(device, task, outcome.message, message);
	set_phase(device, RUN_IDLE);
	PRIVATE_DATA->current = -1;
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = true;
	if (!remove_finished_task(device, slot, outcome.removal)) {
		apply_pending_edit(device, task, slot, false);
	}
	schedule_save(device);
}

// AGENT_ABORT_PROCESS of ABORT_TASK ends Ok when the stop of the task has ended, whatever ended it; a graceful stop on its way keeps it Busy with GRACEFUL_STOP on
static void end_abort_task(indigo_device *device) {
	if (!PRIVATE_DATA->abort_task_pending) {
		return;
	}
	PRIVATE_DATA->abort_task_pending = false;
	if (ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE && !graceful_stop_pending(device)) {
		ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, ABORT_PROCESS_PROPERTY, NULL);
	}
}

static void finish_stopped_run(indigo_device *device) {
	int slot = PRIVATE_DATA->current;
	if (slot < 0) {
		set_phase(device, RUN_IDLE);
		PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	if (PRIVATE_DATA->stop == STOP_FAILURE) {
		// the sequence the failed body had started was aborted, or not confirmed as its own and left running, see process_stopping(); the failure follows the retry rules
		finish_task(device, false, PRIVATE_DATA->stop_message);
		return;
	}
	if (PRIVATE_DATA->kind != RUN_TASK) {
		if (PRIVATE_DATA->stop == STOP_UNSAFE) {
			finish_hook(device, RESULT_UNSAFE, "unsafe conditions");
			return;
		}
		bool deleted = PRIVATE_DATA->stop == STOP_DELETE;
		finish_hook(device, RESULT_ABORTED, deleted ? "deleted" : "");
		if (deleted) {
			remove_task(device, slot);
		}
		return;
	}
	restore_context(device);
	clear_track_rate_offset(device);
	set_phase(device, RUN_IDLE);
	PRIVATE_DATA->current = -1;
	PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	// the history entry comes before the transition, its message right after it
	switch (PRIVATE_DATA->stop) {
		case STOP_DELETE:
			add_history(device, task, RESULT_ABORTED, "deleted");
			break;
		case STOP_PREEMPT:
			add_history(device, task, RESULT_PREEMPTED, PRIVATE_DATA->stop_message);
			break;
		case STOP_ABORT:
		case STOP_ABORT_TASK:
			add_history(device, task, RESULT_ABORTED, PRIVATE_DATA->stop_message);
			break;
		case STOP_UNSAFE:
			add_history(device, task, RESULT_UNSAFE, "unsafe conditions");
			break;
		case STOP_FAILURE:
			break;
	}
	// @conditions abort stops the run as a preemption, with its own transition
	bool conditions = PRIVATE_DATA->stop == STOP_PREEMPT && PRIVATE_DATA->stop_conditions;
	scheduler_task_outcome outcome = conditions ? scheduler_task_finish_conditions(task, time(NULL)) : scheduler_task_finish_stop(task, PRIVATE_DATA->stop, time(NULL));
	send_task_message(device, task, outcome.message, NULL);
	if (!remove_finished_task(device, slot, outcome.removal)) {
		apply_pending_edit(device, task, slot, PRIVATE_DATA->stop == STOP_ABORT_TASK);
	}
	schedule_save(device);
}

static void finish_stop(indigo_device *device) {
	finish_stopped_run(device);
	end_abort_task(device);
}

// the abort requests are sent from the handler without holding any lock of the agent
static void send_abort(indigo_device *device) {
	indigo_change_switch_property_1(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
	indigo_change_switch_property_1(agent_client, agent_name(device, ROLE_GUIDER), AGENT_ABORT_PROCESS_PROPERTY_NAME, AGENT_ABORT_PROCESS_ITEM_NAME, true);
}

void begin_stop(indigo_device *device, stop_reason reason) {
	// the abort goes only to a sequence the wrapper's result confirmed as the run's own: while the run is starting without that result, a Busy sequence may be another client's, and the wrapper may have refused the run or started nothing, so the abort waits for the result; this includes the failure at START_TIMEOUT after a Busy transition
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	bool confirmed = PRIVATE_DATA->observed.run_received && PRIVATE_DATA->observed.run_started;
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	PRIVATE_DATA->stop_awaits_result = PRIVATE_DATA->phase == RUN_STARTING && !confirmed;
	assert(scheduler_phase_transition_listed(PRIVATE_DATA->phase, PRIVATE_DATA->stop, RUN_STOPPING, reason));
	PRIVATE_DATA->stop = reason;
	PRIVATE_DATA->phase = RUN_STOPPING;
	PRIVATE_DATA->deadline = indigo_monotonic_time() + SETTINGS_STOP_TIMEOUT_ITEM->number.value;
	set_reason(device, "stopping the running sequence");
	if (!PRIVATE_DATA->stop_awaits_result) {
		send_abort(device);
	}
}

// the wrapper script of a task, the run number is that of its next run; target, when not NULL, gets the TARGET column of the position given to the script, empty for none
static char *task_script(indigo_device *device, scheduler_task *task, int token, bool estimate, char *target, size_t size) {
	scheduler_script_task script_task = { task->header.name, task->text, task->header.has_target, task->header.ra, task->header.dec, task->runs + task->cadence_missed + 1, task->header.has_motion, task->header.ra_rate, task->header.dec_rate, task->header.rate_unit, run_defaults(device, task) };
	// an orbit gets its position and rates of now, topocentric at a known site
	if (task->header.has_orbit) {
		scheduler_observed *observed = &PRIVATE_DATA->observed;
		pthread_mutex_lock(&observed->mutex);
		bool known = observed->site_known;
		double latitude = observed->latitude, longitude = observed->longitude, elevation = observed->elevation;
		pthread_mutex_unlock(&observed->mutex);
		if (scheduler_orbit_script_target(&task->header, time(NULL), known, latitude, longitude, elevation, &script_task)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Task '%s': the motion of its orbit exceeds %d arcsec/s, it is clamped", task->header.name, SCHEDULER_MAX_MOTION_RATE);
		}
	}
	if (target != NULL) {
		*target = 0;
		if (script_task.has_target) {
			scheduler_target_text(script_task.ra, script_task.dec, target, size);
		}
	}
	return wrapper_script(agent_name(device, ROLE_SCRIPTING), &script_task, token, estimate);
}

// a Scripting Agent whose Sequencer.js has no prepend_defaults() runs the tasks without the task defaults, told once per its appearance
static void tell_defaults_unsupported(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	unsigned appearance = PRIVATE_DATA->observed.scripting_appearances;
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	if (appearance != PRIVATE_DATA->defaults_unsupported_told) {
		PRIVATE_DATA->defaults_unsupported_told = appearance;
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "The Scripting Agent '%s' does not support the restore defaults task, update INDIGO on its host; tasks run without it", agent_name(device, ROLE_SCRIPTING));
		indigo_send_message(device, NULL, "The Scripting Agent '%s' does not support the restore defaults task, update INDIGO on its host; tasks run without it", agent_name(device, ROLE_SCRIPTING));
	}
}

void start_task(indigo_device *device, int slot, run_kind kind) {
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	int token = ++PRIVATE_DATA->token;
	char target[SCHEDULER_TARGET_SIZE];
	char *script = task_script(device, task, token, false, target, sizeof(target));
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	PRIVATE_DATA->busy_baseline = PRIVATE_DATA->observed.busy_events;
	PRIVATE_DATA->finish_baseline = PRIVATE_DATA->observed.finish_events;
	PRIVATE_DATA->observed.failure_message[0] = 0;
	PRIVATE_DATA->observed.run_token = token;
	PRIVATE_DATA->observed.run_received = false;
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	PRIVATE_DATA->start_standby = PRIVATE_DATA->standby;
	PRIVATE_DATA->start_hold = PRIVATE_DATA->hold;
	// the new sequence starts without a pause, see forward_pause()
	PRIVATE_DATA->pause_forwarded = false;
	PRIVATE_DATA->current = slot;
	PRIVATE_DATA->kind = kind;
	PRIVATE_DATA->stop_conditions = false;
	PRIVATE_DATA->run_start = time(NULL);
	PRIVATE_DATA->run_paused = PRIVATE_DATA->run_pause_start = 0;
	// every start, of a task or a hook, takes the next run number of the task; it is saved with the status at the end of the run
	PRIVATE_DATA->run_id = task->next_run++;
	// a hook shows no target, as in the plan
	begin_run_record(device, task, kind, kind == RUN_TASK ? target : "");
	apply_context(device, task);
	set_phase(device, RUN_STARTING);
	// a run that starts while the scheduler is paused is paused from its start, except a hook exempt from the pause
	count_pause(device, PRIVATE_DATA->paused);
	PRIVATE_DATA->deadline = indigo_monotonic_time() + SETTINGS_START_TIMEOUT_ITEM->number.value;
	PRIVATE_DATA->due.plan_dirty = true;
	set_reason(device, "");
	if (kind == RUN_TASK) {
		scheduler_task_start(task);
		PRIVATE_DATA->idle_since = 0;
		PRIVATE_DATA->idle_hook_done = false;
		PRIVATE_DATA->idle_hook_reported = false;
		// a task start ends the standby, after the resume hook when there is one
		PRIVATE_DATA->standby = false;
		PRIVATE_DATA->chain_slot = -1;
		indigo_send_message(device, NULL, "Starting task '%s'", task->header.name);
	} else {
		if (kind == RUN_IDLE_HOOK || kind == RUN_NIGHT_END_HOOK) {
			PRIVATE_DATA->standby = true;
		}
		if (kind == RUN_NIGHT_START_HOOK || kind == RUN_NIGHT_END_HOOK) {
			// the night hooks begin a new idle period
			PRIVATE_DATA->idle_since = 0;
			PRIVATE_DATA->idle_hook_done = false;
			PRIVATE_DATA->idle_hook_reported = false;
		}
		indigo_send_message(device, NULL, "Starting hook '%s'", task->header.name);
	}
	// a leftover offset of an earlier run or of a client is cleared before the body runs
	clear_track_rate_offset(device);
	// the Scripting Agent runs the scripts in the order they are sent, the take comes before the task when the tick has not sent it yet
	if (PRIVATE_DATA->started && !PRIVATE_DATA->owner_released && !owner_is_current(device)) {
		send_owner_script(device, true);
	}
	const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
	const char *values[] = { script };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
	free(script);
}

// the Scripting Agent evaluates its embedded Sequencer.js; the script is sent only while SEQUENCE_STATE is not defined, so no sequence of the library runs
static void load_library(indigo_device *device) {
	PRIVATE_DATA->library_sent = indigo_monotonic_time();
	INDIGO_DRIVER_LOG(DRIVER_NAME, "Loading Sequencer.js into %s", agent_name(device, ROLE_SCRIPTING));
	int token = ++PRIVATE_DATA->token;
	char *script = load_script(agent_name(device, ROLE_SCRIPTING), token);
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	PRIVATE_DATA->observed.library_token = token;
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
	const char *values[] = { script };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
	free(script);
}

// -------------------------------------------------------------------------------- Selection

// a VISIBILITY plan is kept from one plan to the next while nothing changes, see scheduler_pass()
bool visibility_plan_kept(indigo_device *device) {
	return STRATEGY_VISIBILITY_ITEM->sw.value && PRIVATE_DATA->visibility_count > 0;
}

static void refresh_sky(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool known = observed->site_known;
	double latitude = observed->latitude, longitude = observed->longitude, elevation = observed->elevation;
	pthread_mutex_unlock(&observed->mutex);
	scheduler_sky_grid *sky = &PRIVATE_DATA->sky;
	if (!known) {
		if (sky->valid) {
			sky->valid = false;
			for (int i = 0; i < MAX_TASKS; i++) {
				if (PRIVATE_DATA->tasks[i].sky != NULL) {
					PRIVATE_DATA->tasks[i].sky->target.valid = false;
					PRIVATE_DATA->tasks[i].sky->points.valid = false;
					PRIVATE_DATA->tasks[i].sky->good_nights = -1;
					if (PRIVATE_DATA->tasks[i].sky->lookahead != NULL) {
						PRIVATE_DATA->tasks[i].sky->lookahead->valid = false;
					}
				}
			}
			PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
		}
		return;
	}
	if (sky->valid && sky->latitude == latitude && sky->longitude == longitude && sky->elevation == elevation && now - sky->start < SKY_REFRESH_INTERVAL) {
		return;
	}
	// a new site changes the plan; the hourly rebuild only moves the grid, so it keeps a VISIBILITY plan, see scheduler_pass()
	bool moved = !sky->valid || sky->latitude != latitude || sky->longitude != longitude || sky->elevation != elevation;
	bool plan_dirty = PRIVATE_DATA->due.plan_dirty;
	indigo_scheduler_sky_build(sky, now, latitude, longitude, elevation);
	build_lookahead(device);
	set_altitude_limits(device);
	for (int i = 0; i < MAX_TASKS; i++) {
		if (PRIVATE_DATA->tasks[i].used) {
			build_target(device, PRIVATE_DATA->tasks + i);
		}
	}
	if (!moved && visibility_plan_kept(device)) {
		PRIVATE_DATA->due.plan_dirty = plan_dirty;
	}
	if (moved) {
		PRIVATE_DATA->due.plan_changed = true;
	}
}

// a task waits for its estimate, which also finds script errors before the first run
static bool estimate_pending(indigo_device *device, int slot) {
	scheduler_model model;
	build_model(device, &model);
	return scheduler_estimate_pending(&model, slot);
}

// a missed cadence window: the message and the history row, whose START and END are the earliest and the latest start of the window and whose ID is the number the run would have had
static void missed_window(indigo_device *device, scheduler_task *task, const scheduler_task_outcome *outcome) {
	static const char *follows[] = { "the series continues", "and completed", "the series starts again" };
	char window[64], reason[INDIGO_VALUE_SIZE], text[SCHEDULER_PRIORITY_SIZE];
	scheduler_cadence_window_text(outcome->missed_from, outcome->missed_until, window, sizeof(window));
	if (outcome->message == TASK_MESSAGE_MISSED_FAILED) {
		indigo_send_message(device, NULL, "Task '%s' failed: it missed the window of run %d of %d, %s", task->header.name, outcome->missed_run, task->header.repeat, window);
	} else {
		int follow = outcome->message == TASK_MESSAGE_MISSED_CONTINUED ? 0 : outcome->message == TASK_MESSAGE_MISSED_COMPLETED ? 1 : 2;
		indigo_send_message(device, NULL, "Task '%s' missed the window of run %d of %d, %s, %s", task->header.name, outcome->missed_run, task->header.repeat, window, follows[follow]);
	}
	scheduler_record record;
	memset(&record, 0, sizeof(record));
	record.task = task->id;
	record.number = task->next_run;
	if (task->next_run < INT_MAX) {
		task->next_run++;
	}
	record.kind = is_urgent(task) ? RECORD_KIND_URGENT : RECORD_KIND_TASK;
	record.start = outcome->missed_from;
	record.end = outcome->missed_until;
	record.state = RECORD_MISSED;
	record.done = outcome->missed_done;
	record.repeat = task->header.repeat;
	record.quality = -1;
	record.target_type = indigo_scheduler_header_target_type(&task->header);
	snprintf(record.project, sizeof(record.project), "%s", task->header.project);
	scheduler_night_date(record.start, site_longitude(device), record.night, sizeof(record.night));
	snprintf(reason, sizeof(reason), "window %s missed", window);
	scheduler_record_set_text(&record, task->header.name, task_priority_text(device, task, text, sizeof(text)), reason);
	finish_record(device, &record);
}

// updates delays, missed cadence windows and expiry of all tasks
static void update_task_states(indigo_device *device, time_t now) {
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		int slot = PRIVATE_DATA->slots[i];
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		if (is_hook(device, task)) {
			continue;
		}
		scheduler_task_outcome outcome = scheduler_task_tick(task, now, &PRIVATE_DATA->urgent_counter);
		if (outcome.requeued) {
			PRIVATE_DATA->due.plan_dirty = true;
		}
		if (outcome.message == TASK_MESSAGE_EXPIRED) {
			PRIVATE_DATA->due.plan_dirty = true;
			send_task_message(device, task, outcome.message, NULL);
			schedule_save(device);
			if (remove_finished_task(device, slot, outcome.removal)) {
				i--;
			}
		} else if (outcome.missed_run > 0) {
			PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = PRIVATE_DATA->due.dirty = true;
			missed_window(device, task, &outcome);
			schedule_save(device);
			if (remove_finished_task(device, slot, outcome.removal)) {
				i--;
			}
		}
	}
}

// selects the eligible urgent task submitted first, -1 if none
static int select_urgent(indigo_device *device, time_t now) {
	scheduler_model model;
	build_model(device, &model);
	return scheduler_select_urgent(&model, now);
}

// selects the task to run now, -1 if none; keeps why each task waits and publishes why nothing can run
int select_task(indigo_device *device, time_t now) {
	scheduler_model model;
	build_model(device, &model);
	scheduler_selection selection;
	scheduler_select_task(&model, now, &selection);
	// a task waiting for its estimate is checked again at the next pass
	if (selection.estimating) {
		PRIVATE_DATA->due.dirty = true;
	}
	int best = selection.slot;
	PRIVATE_DATA->due.held = selection.reason == SELECTION_HELD;
	if (best < 0 && selection.urgent_start > 0) {
		check_at_start(device, now, selection.urgent_start);
	}
	// VISIBILITY starts the plan's first run at its planned time; urgent tasks never wait for it
	if (selection.reason == SELECTION_PLANNED) {
		best = select_planned(device, now, selection.candidates, best);
		if (best < 0) {
			// the reason names the planned run
			return -1;
		}
	}
	switch (selection.reason) {
		case SELECTION_TASK:
		case SELECTION_PLANNED:
			set_reason(device, "");
			return best;
		case SELECTION_NO_TASKS:
			set_reason(device, "no tasks");
			break;
		case SELECTION_ESTIMATING:
			set_reason(device, "estimating the task duration");
			break;
		case SELECTION_HELD: {
			// the plan with the latest changes comes first, the idle hook looks at its first run
			if (PRIVATE_DATA->due.plan_dirty) {
				plan_now(device, now);
			}
			scheduler_task *task = PRIVATE_DATA->tasks + selection.held;
			char reason[INDIGO_VALUE_SIZE];
			snprintf(reason, sizeof(reason), "%s %s", task->header.name, task->waiting_reason);
			set_reason(device, reason);
			break;
		}
		case SELECTION_WAITING:
			// the tasks wait for their constraints, their reasons are in the task list; the plan made with the latest changes names the next run, so the plan comes first
			if (PRIVATE_DATA->due.plan_dirty) {
				plan_now(device, now);
			}
			set_next_run_reason(device);
			break;
		case SELECTION_NOT_READY:
			set_reason(device, "no task is ready");
			break;
	}
	return -1;
}

// an empty list keeps the scheduler running, ready for urgent tasks
static bool all_tasks_finished(indigo_device *device) {
	scheduler_model model;
	build_model(device, &model);
	return scheduler_all_tasks_finished(&model);
}

// -------------------------------------------------------------------------------- State machine

// the wrapper refused the run because another sequence was running: no run took place. The run number goes back to the task and the running record is dropped, so the history has neither a row nor a gap for it; the task keeps its retries and is QUEUED again, a hook is due again as before its start, and both are selected at a later decision
static void refuse_start(indigo_device *device) {
	int slot = PRIVATE_DATA->current;
	scheduler_task *task = PRIVATE_DATA->tasks + slot;
	run_kind kind = PRIVATE_DATA->kind;
	// ABORT_TASK of a run the wrapper refused still drops the task, without a run in the history
	bool abort_task = PRIVATE_DATA->phase == RUN_STOPPING && PRIVATE_DATA->stop == STOP_ABORT_TASK;
	restore_context(device);
	task->next_run = PRIVATE_DATA->run_id;
	PRIVATE_DATA->records.running_valid = false;
	scheduler_records_touch(&PRIVATE_DATA->records);
	// the hold ended before the refused safe hook, the scheduler continues in standby as without one, so the resume hook prepares before the next task
	PRIVATE_DATA->standby = kind == RUN_SAFE_HOOK ? true : PRIVATE_DATA->start_standby;
	switch (kind) {
		case RUN_STARTUP_HOOK:
			PRIVATE_DATA->startup_pending = true;
			break;
		case RUN_SHUTDOWN_HOOK:
			PRIVATE_DATA->shutdown_ran = false;
			PRIVATE_DATA->shutdown_retry = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
			// the hold that began during the start has not aborted the other sequence, which counts as one started by hand before the hold, as in finish_refused_stop()
			if (PRIVATE_DATA->hold == HOLD_RUN && PRIVATE_DATA->start_hold != HOLD_RUN) {
				PRIVATE_DATA->hand_abort_done = false;
			}
			break;
		case RUN_UNSAFE_HOOK:
			PRIVATE_DATA->unsafe_hook_done = false;
			break;
		case RUN_NIGHT_START_HOOK:
		case RUN_NIGHT_END_HOOK:
			PRIVATE_DATA->night_state = PRIVATE_DATA->night_decided;
			break;
		case RUN_IDLE_HOOK:
		case RUN_RESUME_HOOK:
		case RUN_SAFE_HOOK:
		case RUN_TASK:
			break;
	}
	set_phase(device, RUN_IDLE);
	PRIVATE_DATA->current = -1;
	PRIVATE_DATA->kind = RUN_TASK;
	PRIVATE_DATA->chain_slot = -1;
	// the Busy update of the other sequence may still be on its way, so the next decision comes at the regular check, not at once
	PRIVATE_DATA->due.next_check = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	PRIVATE_DATA->due.plan_dirty = true;
	set_reason(device, "another sequence is running");
	if (kind == RUN_TASK) {
		if (abort_task) {
			indigo_send_message(device, NULL, "Task '%s' not started, another sequence is running", task->header.name);
			send_task_message(device, task, scheduler_task_finish_stop(task, STOP_ABORT_TASK, time(NULL)).message, NULL);
		} else {
			scheduler_task_refuse(task);
			indigo_send_message(device, NULL, "Task '%s' not started, another sequence is running", task->header.name);
		}
	} else {
		indigo_send_message(device, NULL, "Hook '%s' not started, another sequence is running", task->header.name);
	}
	apply_pending_edit(device, task, slot, abort_task);
	schedule_save(device);
}

// true when the wrapper refused the run
static bool process_starting(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool result = observed->run_received;
	bool result_ok = observed->run_ok;
	bool refused = observed->run_refused;
	bool own_started = observed->run_started;
	unsigned result_finish_events = observed->run_finish_events;
	char message[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(message, observed->run_message);
	bool started = observed->busy_events != PRIVATE_DATA->busy_baseline;
	pthread_mutex_unlock(&observed->mutex);
	if (result) {
		if (refused) {
			refuse_start(device);
			return true;
		}
		// only the result tells whether the body started its own sequence: a Busy transition before it may belong to a sequence another client started, and the ends counted before it are not this run's
		PRIVATE_DATA->finish_baseline = result_finish_events;
		if (result_ok && !strcmp(message, SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED)) {
			tell_defaults_unsupported(device);
		}
		if (!result_ok) {
			if (own_started) {
				// the body threw after starting its sequence, which must not keep running unowned
				INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, message);
				begin_stop(device, STOP_FAILURE);
			} else {
				finish_task(device, false, message);
			}
			return false;
		}
		set_phase(device, RUN_RUNNING);
		// a run started while the scheduler is paused, or paused while it was starting, waits on the Scripting Agent
		forward_pause(device);
		return false;
	}
	if (indigo_monotonic_time() > PRIVATE_DATA->deadline) {
		if (started) {
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "no result from the Scripting Agent");
			begin_stop(device, STOP_FAILURE);
		} else {
			finish_task(device, false, "no result from the Scripting Agent");
		}
	}
	return false;
}

static void process_running(indigo_device *device, time_t now) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool finished = observed->finish_events != PRIVATE_DATA->finish_baseline;
	bool success = observed->finish_state == INDIGO_OK_STATE;
	bool present = observed->scripting_present && observed->sequencer_present;
	char message[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(message, observed->finish_message);
	pthread_mutex_unlock(&observed->mutex);
	if (finished) {
		finish_task(device, success, message);
		return;
	}
	if (!present) {
		finish_task(device, false, "the Scripting Agent or Sequencer.js disappeared");
		return;
	}
	scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->current;
	// @conditions abort: a measured sky condition of the task has failed for CONDITIONS_HOLD, the run is stopped as a preemption, also of an urgent task; a pause holds it until the resume
	if (PRIVATE_DATA->kind == RUN_TASK && !PRIVATE_DATA->paused && task->header.conditions_abort && scheduler_conditions_settled(&task->conditions, SETTINGS_CONDITIONS_HOLD_ITEM->number.value * 60, now) < 0) {
		snprintf(PRIVATE_DATA->stop_message, sizeof(PRIVATE_DATA->stop_message), "%s", task->conditions.reason);
		PRIVATE_DATA->stop_conditions = true;
		indigo_send_message(device, NULL, "Task '%s' fails its sky conditions, %s, the run is aborted", task->header.name, task->conditions.reason);
		begin_stop(device, STOP_PREEMPT);
		return;
	}
	if (PRIVATE_DATA->kind == RUN_TASK && !is_urgent(task) && (PRIVATE_DATA->due.dirty || indigo_monotonic_time() >= PRIVATE_DATA->due.next_check)) {
		PRIVATE_DATA->due.dirty = false;
		PRIVATE_DATA->due.next_check = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
		// a pause holds the urgent tasks
		int urgent = preemption_allowed(device) && !PRIVATE_DATA->paused ? select_urgent(device, now) : -1;
		if (urgent >= 0 && defaults_awaited(device, PRIVATE_DATA->tasks + urgent)) {
			// the urgent task could not start yet, the running one goes on meanwhile
			PRIVATE_DATA->due.dirty = true;
		} else if (urgent >= 0) {
			snprintf(PRIVATE_DATA->stop_message, sizeof(PRIVATE_DATA->stop_message), "by %s", PRIVATE_DATA->tasks[urgent].header.name);
			begin_stop(device, STOP_PREEMPT);
		}
	}
}

// a stop of a run the wrapper refused: no run took place, as after refuse_start(), and the delete removes the task; the sequence of the other client is not the scheduler's and was not aborted. The hold treats it as a sequence started by hand before the hold
static void finish_refused_stop(indigo_device *device) {
	int slot = PRIVATE_DATA->current;
	stop_reason reason = PRIVATE_DATA->stop;
	refuse_start(device);
	end_abort_task(device);
	if (reason == STOP_UNSAFE) {
		PRIVATE_DATA->hand_abort_done = false;
	} else if (reason == STOP_DELETE) {
		remove_task(device, slot);
		schedule_save(device);
	}
}

static void process_stopping(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool result = observed->run_received;
	bool refused = observed->run_refused;
	bool own_started = observed->run_started;
	bool own_finished = observed->finish_events != observed->run_finish_events;
	bool sequence_idle = observed->sequence_state != INDIGO_BUSY_STATE;
	bool agents_idle = observed->agents_busy == 0;
	char message[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(message, observed->run_message);
	pthread_mutex_unlock(&observed->mutex);
	if (PRIVATE_DATA->current >= 0) {
		if (result && refused) {
			finish_refused_stop(device);
			return;
		}
		if (result && !own_started) {
			// the body started no sequence, the run has nothing to stop: a sequence or an agent that runs is another client's and is not aborted, as in process_starting(); a failure at START_TIMEOUT takes the error of the late result
			if (PRIVATE_DATA->stop == STOP_FAILURE) {
				INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, message);
			}
			finish_stop(device);
			return;
		}
		if (PRIVATE_DATA->stop_awaits_result) {
			if (!result) {
				if (indigo_monotonic_time() <= PRIVATE_DATA->deadline) {
					// a Busy transition before the result may belong to a sequence of another client, only the result tells
					return;
				}
				// no result in STOP_TIMEOUT: whose a running sequence is stays unknown, so it is not aborted. The run ends, a later end of a sequence is not counted for it, and the scheduler stops, so that no run starts while it runs and the operator decides about it
				if (PRIVATE_DATA->stop != STOP_FAILURE) {
					INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "no result from the Scripting Agent");
				}
				finish_stop(device);
				stop_scheduler(device, INDIGO_ALERT_STATE, "No result from the Scripting Agent, a running sequence was not aborted, the scheduler stopped");
				return;
			}
			// the result confirms the body's own sequence, the abort goes now and the stop has STOP_TIMEOUT from now
			PRIVATE_DATA->stop_awaits_result = false;
			send_abort(device);
			PRIVATE_DATA->deadline = indigo_monotonic_time() + SETTINGS_STOP_TIMEOUT_ITEM->number.value;
		}
		// every stop of a run has the result by now, which confirmed the body's own sequence; its end comes after the result, a sequence of another client is not waited for
		sequence_idle = own_finished;
	}
	if (sequence_idle && agents_idle) {
		finish_stop(device);
		return;
	}
	if (indigo_monotonic_time() > PRIVATE_DATA->deadline) {
		if (PRIVATE_DATA->stop != STOP_FAILURE) {
			INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "did not stop in time");
		}
		finish_stop(device);
		// another task or hook cannot start while the old sequence runs
		stop_scheduler(device, INDIGO_ALERT_STATE, "The sequence or an agent did not stop in time, the scheduler stopped");
	}
}

// the outcome of a validation: valid defaults are used by the next run; invalid ones turn AGENT_SCHEDULER_HOOKS Alert, see check_hooks(), and are told once per change; without an answer the defaults are validated again
static void end_defaults_validation(indigo_device *device, bool result, bool ok, const char *message, unsigned appearance) {
	const char *text = configured_defaults(device);
	PRIVATE_DATA->defaults_validating = false;
	PRIVATE_DATA->defaults_unanswered = !result;
	// a held run is decided again
	PRIVATE_DATA->due.dirty = true;
	// no answer, or the answer about a text or by a Scripting Agent replaced meanwhile
	if (!result || text == NULL || strcmp(text, PRIVATE_DATA->defaults_text) || appearance != PRIVATE_DATA->defaults_appearance) {
		PRIVATE_DATA->defaults_appearance = 0;
		return;
	}
	defaults_check previous = PRIVATE_DATA->defaults_state;
	bool changed = PRIVATE_DATA->defaults_changed;
	PRIVATE_DATA->defaults_changed = false;
	if (ok && !strcmp(message, SCHEDULER_RESULT_DEFAULTS_UNSUPPORTED)) {
		PRIVATE_DATA->defaults_state = DEFAULTS_UNSUPPORTED;
		tell_defaults_unsupported(device);
	} else if (ok) {
		PRIVATE_DATA->defaults_state = DEFAULTS_VALID;
	} else {
		PRIVATE_DATA->defaults_state = DEFAULTS_INVALID;
		if (changed || previous != DEFAULTS_INVALID || strcmp(message, PRIVATE_DATA->defaults_error)) {
			INDIGO_COPY_VALUE(PRIVATE_DATA->defaults_error, message);
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "The restore defaults task '%s' is invalid: %s; no defaults are restored", indigo_get_text_item_value(HOOKS_DEFAULTS_ITEM), message);
			indigo_send_message(device, NULL, "The restore defaults task '%s' is invalid: %s; no defaults are restored", indigo_get_text_item_value(HOOKS_DEFAULTS_ITEM), message);
		}
	}
	PRIVATE_DATA->hooks_dirty = true;
}

// DEFAULTS that is empty, names no task or a disabled one gives no defaults: the validation, also a pending one, whose late result nobody reads, is forgotten
static void drop_cleared_defaults(indigo_device *device) {
	if (PRIVATE_DATA->defaults_text == NULL || configured_defaults(device) != NULL) {
		return;
	}
	free(PRIVATE_DATA->defaults_text);
	PRIVATE_DATA->defaults_text = NULL;
	PRIVATE_DATA->defaults_state = DEFAULTS_NONE;
	PRIVATE_DATA->defaults_validating = PRIVATE_DATA->defaults_unanswered = false;
	PRIVATE_DATA->hooks_dirty = true;
}

// DEFAULTS that names no task while the scheduler runs is told once per change of its value; a stopped scheduler does not start with it
static void tell_missing_defaults(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	bool restoring = PRIVATE_DATA->restore != RESTORE_NONE;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	if (restoring) {
		// the restore replays the hooks before the tasks
		return;
	}
	const char *name = indigo_get_text_item_value(HOOKS_DEFAULTS_ITEM);
	if (!PRIVATE_DATA->started || *name == 0 || find_task(device, name) >= 0) {
		PRIVATE_DATA->defaults_missing_told[0] = 0;
	} else if (strcmp(name, PRIVATE_DATA->defaults_missing_told)) {
		INDIGO_COPY_VALUE(PRIVATE_DATA->defaults_missing_told, name);
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "The restore defaults task '%s' names no task; no defaults are restored", name);
		indigo_send_message(device, NULL, "The restore defaults task '%s' names no task; no defaults are restored", name);
	}
}

// true when a validation of the task defaults was sent
static bool validate_defaults(indigo_device *device, bool ready, unsigned appearance) {
	const char *text = configured_defaults(device);
	if (!ready || !defaults_need_validation(device, appearance)) {
		return false;
	}
	if (PRIVATE_DATA->defaults_text == NULL || strcmp(text, PRIVATE_DATA->defaults_text)) {
		free(PRIVATE_DATA->defaults_text);
		PRIVATE_DATA->defaults_text = indigo_safe_malloc_copy(strlen(text) + 1, (void *)text);
		PRIVATE_DATA->defaults_changed = true;
	}
	PRIVATE_DATA->defaults_appearance = appearance;
	PRIVATE_DATA->defaults_validating = true;
	// an earlier invalid outcome does not count any more
	PRIVATE_DATA->hooks_dirty = true;
	int token = ++PRIVATE_DATA->token;
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	observed->estimate_token = token;
	observed->estimate_received = false;
	observed->estimate_counts = false;
	pthread_mutex_unlock(&observed->mutex);
	PRIVATE_DATA->estimate_deadline = indigo_monotonic_time() + ESTIMATE_TIMEOUT;
	char *script = defaults_script(agent_name(device, ROLE_SCRIPTING), PRIVATE_DATA->tasks[hook_slot(device, HOOKS_DEFAULTS_ITEM)].header.name, text, token);
	const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
	const char *values[] = { script };
	indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
	free(script);
	return true;
}

// sends the estimate of the first task that needs one; true when one was sent
static bool send_estimate(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		scheduler_task *task = PRIVATE_DATA->tasks + PRIVATE_DATA->slots[i];
		if (task->estimate_needed && task->state != TASK_RUNNING) {
			task->estimate_needed = false;
			int token = ++PRIVATE_DATA->token;
			char *script = task_script(device, task, token, true, NULL, 0);
			pthread_mutex_lock(&observed->mutex);
			observed->estimate_token = token;
			observed->estimate_received = false;
			observed->estimate_counts = false;
			pthread_mutex_unlock(&observed->mutex);
			PRIVATE_DATA->estimate_slot = PRIVATE_DATA->slots[i];
			PRIVATE_DATA->estimate_deadline = indigo_monotonic_time() + ESTIMATE_TIMEOUT;
			const char *items[] = { AGENT_SCRIPTING_RUN_SCRIPT_ITEM_NAME };
			const char *values[] = { script };
			indigo_change_text_property(agent_client, agent_name(device, ROLE_SCRIPTING), AGENT_SCRIPTING_RUN_SCRIPT_PROPERTY_NAME, 1, items, values);
			free(script);
			return true;
		}
	}
	return false;
}

// estimates run one at a time, also while a task runs, because they never start a sequence; the validation of the task defaults shares their token
static void process_estimation(indigo_device *device) {
	drop_cleared_defaults(device);
	tell_missing_defaults(device);
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool ready = observed->scripting_present && observed->sequencer_present;
	unsigned appearance = observed->scripting_appearances;
	bool result = observed->estimate_received;
	bool ok = observed->estimate_ok;
	bool counted = observed->estimate_counts;
	double values[ESTIMATE_VALUE_COUNT];
	memcpy(values, observed->estimate_values, sizeof(values));
	char message[INDIGO_VALUE_SIZE];
	INDIGO_COPY_VALUE(message, observed->estimate_message);
	pthread_mutex_unlock(&observed->mutex);
	if (PRIVATE_DATA->defaults_validating) {
		if (!result && indigo_monotonic_time() < PRIVATE_DATA->estimate_deadline) {
			return;
		}
		end_defaults_validation(device, result, ok, message, appearance);
		queue_pass(device, false);
		return;
	}
	int slot = PRIVATE_DATA->estimate_slot;
	if (slot >= 0) {
		scheduler_task *task = PRIVATE_DATA->tasks + slot;
		if (!result && indigo_monotonic_time() < PRIVATE_DATA->estimate_deadline) {
			return;
		}
		PRIVATE_DATA->estimate_slot = -1;
		int duration = 0;
		double durations[ESTIMATE_SLOW_COUNT];
		for (int i = 0; i < ESTIMATE_SLOW_COUNT; i++) {
			durations[i] = OPERATION_DURATIONS_PROPERTY->items[i].number.value;
		}
		estimate_outcome outcome = estimate_result(result, ok, counted, values, OPERATION_DURATIONS_FRAME_OVERHEAD_ITEM->number.value, OPERATION_DURATIONS_OPERATION_OVERHEAD_ITEM->number.value, durations, &duration);
		// the task property, Busy while the estimate was pending, shows its outcome: Alert with the script error, Ok otherwise; an edit waiting for the end of a run keeps it Busy, the estimate of the new text follows
		bool shown = task->stored && task->pending_text == NULL;
		if (outcome == ESTIMATE_SCRIPT_ERROR) {
			// the body cannot run, the task stays out of the schedule until it is edited or reset
			task->script_error = true;
			task->estimated = false;
			if (shown) {
				update_task_property_state(device, slot, INDIGO_ALERT_STATE, "Task '%s' has a script error: %s", task->header.name, message);
			} else {
				indigo_send_message(device, NULL, "Task '%s' has a script error: %s", task->header.name, message);
			}
		} else if (outcome == ESTIMATE_DURATION) {
			task->script_error = false;
			task->estimated = true;
			task->estimate = duration;
		} else {
			task->script_error = false;
			task->estimated = false;
			if (!task->header.has_duration && !is_hook(device, task)) {
				indigo_send_message(device, NULL, "The duration of task '%s' cannot be estimated, %d minutes are assumed until it has run; set @duration", task->header.name, SCHEDULER_DEFAULT_DURATION);
			}
		}
		if (shown && outcome != ESTIMATE_SCRIPT_ERROR) {
			update_task_property_state(device, slot, INDIGO_OK_STATE, NULL);
		}
		PRIVATE_DATA->due.dirty = PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
		// the next estimate is sent by the next pass, which need not wait for the tick
		queue_pass(device, false);
		return;
	}
	// the validation of the task defaults, which runs wait for, comes before the estimates, unless its last answer was lost: then the estimates are made first, so that a Scripting Agent that does not answer the validation does not keep the tasks waiting for an estimate
	if (ready && PRIVATE_DATA->defaults_unanswered && send_estimate(device)) {
		return;
	}
	if (validate_defaults(device, ready, appearance)) {
		return;
	}
	if (ready) {
		send_estimate(device);
	}
}

// the library is loaded when the scheduler runs, a task needs an estimate or the task defaults need a validation
static void process_library(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool scripting = observed->scripting_present;
	bool sequencer = observed->sequencer_present;
	unsigned missing = observed->library_missing;
	unsigned appearance = observed->scripting_appearances;
	pthread_mutex_unlock(&observed->mutex);
	// an older Scripting Agent has no embedded library, told once per its appearance; the load is retried in case a client loads Sequencer.js
	if (missing != 0 && missing != PRIVATE_DATA->library_missing_told) {
		PRIVATE_DATA->library_missing_told = missing;
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "The Scripting Agent '%s' has no embedded Sequencer.js, update INDIGO on its host or load Sequencer.js from a client", agent_name(device, ROLE_SCRIPTING));
		indigo_send_message(device, NULL, "The Scripting Agent '%s' has no embedded Sequencer.js, update INDIGO on its host or load Sequencer.js from a client", agent_name(device, ROLE_SCRIPTING));
	}
	if (!scripting || sequencer) {
		return;
	}
	bool needed = PRIVATE_DATA->started || defaults_need_validation(device, appearance);
	for (int i = 0; i < PRIVATE_DATA->slot_count && !needed; i++) {
		needed = PRIVATE_DATA->tasks[PRIVATE_DATA->slots[i]].estimate_needed;
	}
	if (needed && (PRIVATE_DATA->library_sent == 0 || indigo_monotonic_time() - PRIVATE_DATA->library_sent > LIBRARY_RETRY_INTERVAL)) {
		load_library(device);
	}
}

// the selectors follow the agents recorded by the client callbacks
static void process_agents(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	bool changed = observed->agents_generation != PRIVATE_DATA->agents_generation;
	if (changed) {
		PRIVATE_DATA->agents_generation = observed->agents_generation;
		memcpy(PRIVATE_DATA->listed, observed->present, sizeof(PRIVATE_DATA->listed));
		memcpy(PRIVATE_DATA->listed_count, observed->present_count, sizeof(PRIVATE_DATA->listed_count));
	}
	pthread_mutex_unlock(&observed->mutex);
	if (changed) {
		for (int role = 0; role < ROLE_COUNT; role++) {
			qsort(PRIVATE_DATA->listed[role], PRIVATE_DATA->listed_count[role], INDIGO_NAME_SIZE, compare_names);
			update_selector(device, (agent_role)role);
		}
	}
}

// from START to the stop the scheduler owns the sequencer, taken again when it is lost; a stale ownership is released while the scheduler is stopped
static void process_owner(indigo_device *device) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	char owner[OWNER_COUNT][INDIGO_NAME_SIZE];
	pthread_mutex_lock(&observed->mutex);
	bool present = observed->scripting_present && observed->sequencer_present;
	unsigned manual = observed->manual_releases;
	memcpy(owner, observed->owner, sizeof(owner));
	pthread_mutex_unlock(&observed->mutex);
	bool ours = !strcmp(owner[OWNER_NAME], device->name);
	bool due = PRIVATE_DATA->owner_sent == 0 || indigo_monotonic_time() - PRIVATE_DATA->owner_sent >= OWNER_RETRY_INTERVAL;
	if (PRIVATE_DATA->started) {
		if (manual != PRIVATE_DATA->manual_release_baseline) {
			PRIVATE_DATA->manual_release_baseline = manual;
			if (!PRIVATE_DATA->owner_released) {
				PRIVATE_DATA->owner_released = true;
				indigo_send_message(device, NULL, "The sequencer was released on the Scripting Agent, the scheduler leaves the agents to the tasks until the next START");
			}
		}
		if (!PRIVATE_DATA->owner_released && present && due && !owner_matches(device, owner)) {
			send_owner_script(device, true);
		}
	} else if (present && ours && due) {
		send_owner_script(device, false);
	}
}

// -------------------------------------------------------------------------------- Idle decision

// what the idle decision reads: the time of the pass, the Scripting Agent as observed, and the task selected
typedef struct {
	time_t now;
	bool scripting;
	bool sequencer;
	bool occupied;
	int slot;
} scheduler_idle;

// a step of the idle decision; true when it decided, which ends the decision
typedef bool (*scheduler_idle_step)(indigo_device *device, scheduler_idle *idle);

// a stopped scheduler decides nothing; a started one reads the Scripting Agent for the following steps
static bool idle_not_started(indigo_device *device, scheduler_idle *idle) {
	if (!PRIVATE_DATA->started) {
		return true;
	}
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	idle->scripting = observed->scripting_present;
	idle->sequencer = observed->sequencer_present;
	idle->occupied = observed->sequence_state == INDIGO_BUSY_STATE;
	pthread_mutex_unlock(&observed->mutex);
	return false;
}

// a task added before the automatic stop completed cancels it
static bool idle_cancel_automatic_stop(indigo_device *device, scheduler_idle *idle) {
	scheduler_process_state from = process_state(device);
	if (PRIVATE_DATA->stop_requested && PRIVATE_DATA->automatic_stop && !PRIVATE_DATA->shutdown_ran && !all_tasks_finished(device)) {
		PRIVATE_DATA->stop_requested = false;
		PRIVATE_DATA->automatic_stop = false;
	}
	check_process_transition(device, from);
	return false;
}

// the shutdown hook can start when no sequence of another client runs; otherwise it waits for its end, which is told once per stop and looked for at every pass. The stop aborts no such sequence, the unsafe hold does as usual.
// After a refused start the Busy update of the other sequence may still be on its way, until it arrives the hook is tried again only at the regular check
static bool shutdown_must_wait(indigo_device *device, scheduler_idle *idle, int slot) {
	if (idle->occupied) {
		PRIVATE_DATA->shutdown_retry = 0;
		if (abort_hand_sequence(device)) {
			return true;
		}
	} else if (indigo_monotonic_time() >= PRIVATE_DATA->shutdown_retry) {
		return false;
	}
	set_reason(device, "another sequence is running");
	if (PRIVATE_DATA->shutdown_state == SHUTDOWN_DUE) {
		PRIVATE_DATA->shutdown_state = SHUTDOWN_WAITS;
		indigo_send_message(device, NULL, "The shutdown hook '%s' waits, another sequence is running", PRIVATE_DATA->tasks[slot].header.name);
	}
	return true;
}

// every stop runs the shutdown hook once, when it can run
static bool idle_stop_requested(indigo_device *device, scheduler_idle *idle) {
	if (!PRIVATE_DATA->stop_requested) {
		return false;
	}
	int slot = hook_slot(device, HOOKS_SHUTDOWN_ITEM);
	if (slot >= 0 && slot == PRIVATE_DATA->chain_slot && PRIVATE_DATA->chain_ok) {
		// the task has just run as the night end or idle hook, it runs once
		PRIVATE_DATA->shutdown_ran = true;
	}
	bool present = idle->scripting && idle->sequencer;
	if (slot >= 0 && !PRIVATE_DATA->shutdown_ran && present && PRIVATE_DATA->shutdown_state != SHUTDOWN_GIVEN_UP) {
		if (!shutdown_must_wait(device, idle, slot)) {
			PRIVATE_DATA->shutdown_ran = true;
			// nothing runs now, so a sequence that refuses this start during the hold started during it and is left alone; not so after a refused start whose other sequence was never seen
			if (PRIVATE_DATA->shutdown_retry == 0) {
				PRIVATE_DATA->hand_abort_done = true;
			}
			start_task(device, slot, RUN_SHUTDOWN_HOOK);
		}
	} else {
		if (slot < 0 && *indigo_get_text_item_value(HOOKS_SHUTDOWN_ITEM)) {
			send_hook_notice(device, "shutdown", HOOKS_SHUTDOWN_ITEM);
		} else if (slot >= 0 && !PRIVATE_DATA->shutdown_ran) {
			indigo_send_message(device, NULL, "The shutdown hook '%s' could not run, %s", PRIVATE_DATA->tasks[slot].header.name, present ? "another sequence is running" : "the Scripting Agent or Sequencer.js is missing");
		}
		stop_scheduler(device, PRIVATE_DATA->stop_state, PRIVATE_DATA->stop_text);
	}
	return true;
}

// the decision waits for a change or for the next check
static bool idle_throttle(indigo_device *device, scheduler_idle *idle) {
	if (!PRIVATE_DATA->due.dirty && indigo_monotonic_time() < PRIVATE_DATA->due.next_check) {
		return true;
	}
	PRIVATE_DATA->due.dirty = false;
	PRIVATE_DATA->due.next_check = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
	return false;
}

static bool idle_scripting_missing(indigo_device *device, scheduler_idle *idle) {
	if (!idle->scripting) {
		set_reason(device, "waiting for the Scripting Agent");
		return true;
	}
	return false;
}

static bool idle_library_missing(indigo_device *device, scheduler_idle *idle) {
	if (!idle->sequencer) {
		set_reason(device, "loading Sequencer.js");
		PRIVATE_DATA->due.dirty = true;
		return true;
	}
	return false;
}

// during the unsafe hold no task, urgent task or hook other than the unsafe and night end hooks starts
static bool idle_hold(indigo_device *device, scheduler_idle *idle) {
	return PRIVATE_DATA->hold != HOLD_NONE && process_hold(device, idle->now, idle->occupied);
}

// while paused no task, urgent task or hook starts but the night end hook; the shutdown and unsafe hooks have been started by the steps before
static bool idle_paused(indigo_device *device, scheduler_idle *idle) {
	if (!PRIVATE_DATA->paused) {
		return false;
	}
	if (!idle->occupied && process_night_end(device, idle->now)) {
		return true;
	}
	set_reason(device, "paused");
	// the pause is not an idle period, and a decision without a hook ends a chain of hooks
	PRIVATE_DATA->idle_since = 0;
	PRIVATE_DATA->chain_slot = -1;
	return true;
}

static bool idle_startup_hook(indigo_device *device, scheduler_idle *idle) {
	if (PRIVATE_DATA->startup_pending) {
		if (idle->occupied) {
			set_reason(device, "another sequence is running");
			return true;
		}
		PRIVATE_DATA->startup_pending = false;
		int slot = hook_slot(device, HOOKS_STARTUP_ITEM);
		if (slot >= 0) {
			start_task(device, slot, RUN_STARTUP_HOOK);
			return true;
		}
		send_hook_notice(device, "startup", HOOKS_STARTUP_ITEM);
	}
	return false;
}

static bool idle_all_finished(indigo_device *device, scheduler_idle *idle) {
	if (all_tasks_finished(device)) {
		scheduler_process_state from = process_state(device);
		scheduler_model model;
		build_model(device, &model);
		// the tasks the accounting keeps from starting count as finished, unless they wait for the next semester
		bool deferred = scheduler_any_deferred(&model);
		set_reason(device, deferred ? "all tasks deferred by accounting" : "all tasks finished");
		request_stop(device, INDIGO_OK_STATE, deferred ? "All remaining tasks are deferred by accounting, the scheduler stopped" : "All tasks finished, the scheduler stopped");
		PRIVATE_DATA->automatic_stop = true;
		check_process_transition(device, from);
		return true;
	}
	return false;
}

static bool idle_select(indigo_device *device, scheduler_idle *idle) {
	idle->slot = select_task(device, idle->now);
	return false;
}

// a sequence started by hand occupies the Scripting Agent, only an urgent task may abort it
static bool idle_foreign_sequence(indigo_device *device, scheduler_idle *idle) {
	if (!idle->occupied) {
		return false;
	}
	if (idle->slot >= 0 && is_urgent(PRIVATE_DATA->tasks + idle->slot)) {
		if (hold_for_defaults(device, idle->slot)) {
			return true;
		}
		PRIVATE_DATA->current = -1;
		PRIVATE_DATA->kind = RUN_TASK;
		INDIGO_COPY_VALUE(PRIVATE_DATA->stop_message, "");
		begin_stop(device, STOP_PREEMPT);
	} else {
		set_reason(device, "another sequence is running");
	}
	return true;
}

static bool idle_night_hooks(indigo_device *device, scheduler_idle *idle) {
	return process_night(device, idle->now, idle->slot);
}

// the resume hook prepares what the idle or night end hook put away; the task is selected again after it. A task held for the validation of the task defaults keeps its place, no task selected after it starts instead
static bool idle_task(indigo_device *device, scheduler_idle *idle) {
	if (idle->slot < 0) {
		return false;
	}
	if (PRIVATE_DATA->standby && start_night_hook(device, HOOKS_RESUME_ITEM, RUN_RESUME_HOOK)) {
		return true;
	}
	if (hold_for_defaults(device, idle->slot)) {
		// waiting for the validation is not idle
		PRIVATE_DATA->idle_since = 0;
		return true;
	}
	start_task(device, idle->slot, RUN_TASK);
	return true;
}

// a decision without a hook or a task ends a chain of hooks; the idle hook runs once per idle period, for example to park and close; waiting for estimates is not idle
static bool idle_hook(indigo_device *device, scheduler_idle *idle) {
	time_t now = idle->now;
	PRIVATE_DATA->chain_slot = -1;
	for (int i = 0; i < PRIVATE_DATA->slot_count; i++) {
		if (estimate_pending(device, PRIVATE_DATA->slots[i])) {
			PRIVATE_DATA->idle_since = 0;
			return true;
		}
	}
	if (PRIVATE_DATA->idle_since == 0) {
		PRIVATE_DATA->idle_since = now;
	}
	int slot = hook_slot(device, HOOKS_IDLE_ITEM);
	// in standby the equipment is already put away; with VISIBILITY, or while the tasks are held back for an urgent one, a planned run within the idle time keeps it out
	bool run_soon = (STRATEGY_VISIBILITY_ITEM->sw.value || PRIVATE_DATA->due.held) && PRIVATE_DATA->plan_first_run > 0 && PRIVATE_DATA->plan_first_run - now <= SETTINGS_IDLE_HOOK_DELAY_ITEM->number.value * 60;
	if (*indigo_get_text_item_value(HOOKS_IDLE_ITEM) && !PRIVATE_DATA->idle_hook_done && !PRIVATE_DATA->standby && !run_soon && now - PRIVATE_DATA->idle_since >= SETTINGS_IDLE_HOOK_DELAY_ITEM->number.value * 60) {
		if (slot >= 0) {
			start_task(device, slot, RUN_IDLE_HOOK);
		} else if (!PRIVATE_DATA->idle_hook_reported) {
			PRIVATE_DATA->idle_hook_reported = true;
			send_hook_notice(device, "idle", HOOKS_IDLE_ITEM);
		}
	}
	return true;
}

// the idle decision, SCHEDULER.md "The decision point": the steps in this order, the first that decides ends it
static const scheduler_idle_step idle_steps[] = { idle_not_started, idle_cancel_automatic_stop, idle_stop_requested, idle_throttle, idle_scripting_missing, idle_library_missing, idle_hold, idle_paused, idle_startup_hook, idle_all_finished, idle_select, idle_foreign_sequence, idle_night_hooks, idle_task, idle_hook };

// -------------------------------------------------------------------------------- Pass

// what a pass reads at its start and carries from one step to the next: its time, whether the plan is due, and whether a stop finished or a start was refused in it
typedef struct {
	time_t now;
	bool plan;
	bool stopped_now;
} scheduler_pass_state;

// a step of the pass
typedef void (*scheduler_step)(indigo_device *device, scheduler_pass_state *pass);

// computes the plan: every plan entry clears plan_dirty and sets the next regular plan check
void plan_now(indigo_device *device, time_t now) {
	update_plan(device, now);
	PRIVATE_DATA->due.plan_dirty = false;
	PRIVATE_DATA->due.plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
}

// a changed MERIDIAN_FLIP replans; the plan is due when it is dirty or at its regular check
static void step_flip(indigo_device *device, scheduler_pass_state *pass) {
	scheduler_observed *observed = &PRIVATE_DATA->observed;
	pthread_mutex_lock(&observed->mutex);
	if (observed->flip_generation != PRIVATE_DATA->plan_flip_generation) {
		PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	}
	pthread_mutex_unlock(&observed->mutex);
	pass->plan = PRIVATE_DATA->due.plan_dirty || indigo_monotonic_time() >= PRIVATE_DATA->due.plan_due;
}

// the sky grid, then the sky data of the tasks that need it, before any step reads it
static void step_sky(indigo_device *device, scheduler_pass_state *pass) {
	refresh_sky(device, pass->now);
	update_sky_data(device);
}

static void step_nights(indigo_device *device, scheduler_pass_state *pass) {
	refresh_nights(device, pass->now);
}

static void step_agents(indigo_device *device, scheduler_pass_state *pass) {
	process_agents(device);
}

static void step_library(indigo_device *device, scheduler_pass_state *pass) {
	process_library(device);
}

static void step_owner(indigo_device *device, scheduler_pass_state *pass) {
	process_owner(device);
}

static void step_estimation(indigo_device *device, scheduler_pass_state *pass) {
	process_estimation(device);
}

// a task run is charged when it ends, so it holds the balances of its semester back; a hook does not
bool task_run_in_progress(indigo_device *device) {
	return PRIVATE_DATA->phase != RUN_IDLE && PRIVATE_DATA->kind == RUN_TASK && PRIVATE_DATA->current >= 0;
}

// the current semester at now, a boundary changes the next decision and the plan at once; the balances of the semesters that ended, SCHEDULER.md "End of a semester and balances"
static void step_accounting(indigo_device *device, scheduler_pass_state *pass) {
	accounting_step(device, pass->now);
}

// delays and expiry, at every idle pass and at the checks while a task runs
static void step_task_timers(indigo_device *device, scheduler_pass_state *pass) {
	if (PRIVATE_DATA->phase == RUN_IDLE || PRIVATE_DATA->due.dirty || indigo_monotonic_time() >= PRIVATE_DATA->due.next_check) {
		update_task_states(device, pass->now);
	}
}

// the measured sky conditions: the readings of AUX_CLOUD and AUX_WEATHER since the last pass and the verdict of every task, also while the scheduler is stopped; the plan follows a verdict that has lasted CONDITIONS_HOLD
static void step_conditions(indigo_device *device, scheduler_pass_state *pass) {
	scheduler_conditions_input input;
	pthread_mutex_lock(&PRIVATE_DATA->observed.mutex);
	scheduler_observe_take_conditions(&PRIVATE_DATA->observed, &input);
	pthread_mutex_unlock(&PRIVATE_DATA->observed.mutex);
	scheduler_conditions_update(&PRIVATE_DATA->conditions, &input, SETTINGS_CONDITIONS_STALE_ITEM->number.value, pass->now);
	scheduler_model model;
	build_model(device, &model);
	int changed = scheduler_track_conditions(&model, pass->now);
	if (changed != 0) {
		PRIVATE_DATA->due.dirty = true;
	}
	if (changed > 0) {
		PRIVATE_DATA->due.plan_dirty = PRIVATE_DATA->due.plan_changed = true;
	}
}

static void step_safety(indigo_device *device, scheduler_pass_state *pass) {
	evaluate_safety(device, pass->now);
	if (PRIVATE_DATA->started && PRIVATE_DATA->hold == HOLD_NONE && PRIVATE_DATA->safety.unsafe_now) {
		enter_hold(device);
	}
}

// a stop finished in this pass lets late updates of the aborted sequence arrive before the next start, a start the wrapper refused the update of the other sequence
static void step_phase(indigo_device *device, scheduler_pass_state *pass) {
	switch (PRIVATE_DATA->phase) {
		case RUN_STARTING:
			pass->stopped_now = process_starting(device);
			break;
		case RUN_RUNNING:
			process_running(device, pass->now);
			break;
		case RUN_STOPPING:
			process_stopping(device);
			pass->stopped_now = PRIVATE_DATA->phase == RUN_IDLE;
			break;
		case RUN_IDLE:
			break;
	}
}

static void step_idle(indigo_device *device, scheduler_pass_state *pass) {
	if (PRIVATE_DATA->phase == RUN_IDLE && !pass->stopped_now) {
		scheduler_idle idle = { pass->now, false, false, false, -1 };
		for (int i = 0; i < (int)(sizeof(idle_steps) / sizeof(idle_steps[0])); i++) {
			if (idle_steps[i](device, &idle)) {
				break;
			}
		}
	}
}

// the pass, SCHEDULER.md "The decision point": the steps in this order, then the publication
static const scheduler_step pass_steps[] = { step_flip, step_sky, step_nights, step_agents, step_library, step_owner, step_estimation, step_accounting, step_task_timers, step_conditions, step_safety, step_phase, step_idle };

void scheduler_pass(indigo_device *device) {
	scheduler_pass_state pass = { time(NULL), false, false };
	PRIVATE_DATA->publication.deferred = true;
	for (int i = 0; i < (int)(sizeof(pass_steps) / sizeof(pass_steps[0])); i++) {
		pass_steps[i](device, &pass);
	}
	// a valid VISIBILITY plan is kept, it is not computed again at every check
	if (pass.plan && !PRIVATE_DATA->due.plan_dirty && visibility_plan_valid(device, pass.now)) {
		PRIVATE_DATA->due.plan_due = indigo_monotonic_time() + SETTINGS_IDLE_CHECK_ITEM->number.value;
		// the waiting reasons are refreshed as at a new plan
		scheduler_model model;
		build_model(device, &model);
		scheduler_refresh_waiting(&model, pass.now);
	} else if (pass.plan || PRIVATE_DATA->due.plan_dirty) {
		plan_now(device, pass.now);
	}
	publish_views(device, pass.now);
	PRIVATE_DATA->publication.deferred = false;
	publish_pending(device);
	if (PRIVATE_DATA->due.save_due > 0 && indigo_monotonic_time() >= PRIVATE_DATA->due.save_due) {
		save_config(device);
	}
}

// SCHEDULER.md "Persistence": while the restore replays the saved changes and the scheduler is stopped with nothing running, as at every attach, no pass runs; the first request, tick or queued pass after its end runs one pass for all of them.
// While the scheduler is started, or a run goes on, every pass runs during the restore, so the safety, the unsafe hold and its hooks, the run ends, the stops and the next decision never wait for it; a stopped scheduler starts no run.
static bool restore_holds_passes(indigo_device *device) {
	return !PRIVATE_DATA->started && PRIVATE_DATA->phase == RUN_IDLE;
}

// The restore has ended when CONFIG is no longer Busy; CONFIG is hidden, its end is published to nobody, so every handler that would run a pass looks, and watch_restore() looks every RESTORE_CHECK_INTERVAL. RESTORE_LIMIT ends the wait whatever CONFIG says
void pass_unless_restoring(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	restore_phase restore = PRIVATE_DATA->restore;
	bool expired = restore != RESTORE_NONE && indigo_monotonic_time() >= PRIVATE_DATA->restore_limit;
	if (expired || (restore == RESTORE_REPLAYING && CONFIG_PROPERTY->state != INDIGO_BUSY_STATE)) {
		PRIVATE_DATA->restore = RESTORE_NONE;
	}
	bool restoring = PRIVATE_DATA->restore != RESTORE_NONE;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	if (restoring && restore_holds_passes(device)) {
		return;
	}
	if (expired) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "The configuration restore did not end within %d s, the scheduler goes on", RESTORE_LIMIT);
	} else if (restore != RESTORE_NONE && !restoring) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Configuration restore ended");
	}
	scheduler_pass(device);
}

static void restore_watch_handler(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	bool watch = !PRIVATE_DATA->shutting_down && PRIVATE_DATA->restore != RESTORE_NONE;
	PRIVATE_DATA->restore_watched = false;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	// a restore ended by another handler has had its pass
	if (!watch) {
		return;
	}
	// while the scheduler is started or a run goes on, the requests and the ticks run the passes as without a restore
	if (restore_holds_passes(device)) {
		pass_unless_restoring(device);
	}
	watch_restore(device);
}

// looks for the end of the restore every RESTORE_CHECK_INTERVAL until it is found, so the pass after the restore need not wait for the tick; queued under command_mutex like the tick
void watch_restore(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	if (!PRIVATE_DATA->shutting_down && PRIVATE_DATA->restore != RESTORE_NONE && !PRIVATE_DATA->restore_watched) {
		PRIVATE_DATA->restore_watched = true;
		indigo_execute_handler_in(device, RESTORE_CHECK_INTERVAL, restore_watch_handler);
	}
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
}

static void pass_handler(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	bool shutting_down = PRIVATE_DATA->shutting_down;
	bool estimate = PRIVATE_DATA->pass_for_estimate;
	PRIVATE_DATA->pass_queued = PRIVATE_DATA->pass_for_estimate = false;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	if (shutting_down) {
		return;
	}
	if (estimate) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Pass for an estimate result");
	}
	pass_unless_restoring(device);
}

// a pass on the handler at once instead of at the next tick, queued under command_mutex like a request; requests made before the queued pass starts share it, so a burst of them runs one pass
void queue_pass(indigo_device *device, bool estimate) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	if (!PRIVATE_DATA->shutting_down) {
		PRIVATE_DATA->pass_for_estimate = PRIVATE_DATA->pass_for_estimate || estimate;
		if (!PRIVATE_DATA->pass_queued) {
			PRIVATE_DATA->pass_queued = true;
			indigo_execute_handler(device, pass_handler);
		}
	}
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
}

// the next tick is queued under command_mutex like a request, so stop_commands() either removes it or it is not queued at all
void tick_handler(indigo_device *device) {
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	bool shutting_down = PRIVATE_DATA->shutting_down;
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
	if (shutting_down) {
		return;
	}
	pass_unless_restoring(device);
	pthread_mutex_lock(&PRIVATE_DATA->command_mutex);
	if (!PRIVATE_DATA->shutting_down) {
		indigo_execute_handler_in(device, TICK_INTERVAL, tick_handler);
	}
	pthread_mutex_unlock(&PRIVATE_DATA->command_mutex);
}
