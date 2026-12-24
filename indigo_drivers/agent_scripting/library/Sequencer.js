// MARK: Sequence class

const SCRIPTING_AGENT = 0;
const CONFIGURATION_AGENT = 1;
const IMAGER_AGENT = 2;
const MOUNT_AGENT = 3;
const GUIDER_AGENT = 4;
const SOLVER_AGENT = 5;
const ASTROMETRY_AGENT = SOLVER_AGENT;
const SERVER = 6;

function Sequence(name) {
	this.name = name == undefined ? "" : name;
	this.step = 0;
	this.recovery_point_index = 0;
	this.progress = 0;
	this.exposure = 0;
	// counted by the builders for estimate()
	this.frames = 0;
	this.operations = 0;
	// slow steps counted per type, the caller multiplies each count by its own average duration
	this.slow = { FOCUS: 0, PRECISE_GOTO: 0, SLEW: 0, SYNC_CENTER: 0, PARK: 0, HOME: 0, DOME_SLEW: 0, DOME_PARK: 0, DOME_OPEN: 0, DOME_CLOSE: 0, CALIBRATE_GUIDING: 0, COOLER: 0, FILTER_CHANGE: 0, ROTATOR_GOTO: 0 };
	this.waits = 0;
	this.unknown_duration = false;
	this.sequence = [];
	this.reset_loop_content_state = true;
	this.warn_break_at_12 = true;
	this.warn_wait_until_12 = true;
}

function sequencer_agent_host(agent) {
	var at = agent.indexOf(" @ ");
	return at < 0 ? "" : agent.substring(at);
}

// solver agents are mutually exclusive on one server, the one on the host of the loaded imager agent is preferred, then the local one, then one on any other host
function sequencer_solver_agent(imager_agent) {
	var imager = indigo_devices[imager_agent];
	var host = imager != null && imager.AGENT_IMAGER_BATCH != null ? sequencer_agent_host(imager_agent) : "";
	var names = [ "Platesolver Agent", "Astrometry Agent", "ASTAP Agent" ];
	var other = null;
	for (var device in indigo_devices) {
		for (var i = 0; i < names.length; i++) {
			if (device.startsWith(names[i]) && sequencer_is_solver_agent(device)) {
				if (sequencer_agent_host(device) == host) {
					return device;
				}
				if (other == null || sequencer_agent_host(device) == "") {
					other = device;
				}
			}
		}
	}
	return other != null ? other : "Astrometry Agent" + host;
}

function sequencer_is_solver_agent(agent) {
	var device = indigo_devices[agent];
	return device != null && device.AGENT_PLATESOLVER_EXPOSURE != null;
}

// the solver agent selected when the sequence started may have been replaced since, e.g. before a meridian flip enabled by a finished sequence; null if no solver agent is loaded
// the solver agent set by the owner of the sequencer is used without a fallback to another one
function sequencer_loaded_solver_agent(solver_agent, imager_agent) {
	if (indigo_sequencer_owner != null && indigo_sequencer_owner.solver != "") {
		return sequencer_is_solver_agent(indigo_sequencer_owner.solver) ? indigo_sequencer_owner.solver : null;
	}
	if (sequencer_is_solver_agent(solver_agent)) {
		return solver_agent;
	}
	solver_agent = sequencer_solver_agent(imager_agent);
	return sequencer_is_solver_agent(solver_agent) ? solver_agent : null;
}

function sequencer_string(value) {
	return JSON.stringify(String(value));
}

Sequence.prototype.enable_reset_loop_content_state = function() {
	this.reset_loop_content_state = true;
}

Sequence.prototype.disable_reset_loop_content_state = function() {
	this.reset_loop_content_state = false;
}

Sequence.prototype.repeat = function(count, block) {
	var loop = this.step;
	var recovery_point_index_backup = this.recovery_point_index;
	var i = 0;
	this.sequence.push({ execute: 'enter_loop()', step: loop, progress: this.progress, exposure: this.exposure });
	while (i < count) {
		if (this.reset_loop_content_state) {
			this.sequence.push({ execute: 'reset_loop_content()', step: loop, progress: this.progress, exposure: this.exposure });
		}
		this.step = loop + 1;
		this.recovery_point_index = recovery_point_index_backup;
		block();
		i++;
		if (i < count) {
			this.sequence.push({ execute: 'increment_loop(' + i + ')', step: loop, progress: this.progress, exposure: this.exposure });
		}
	}
	this.sequence.push({ execute: 'exit_loop()', step: this.step, progress: this.progress, exposure: this.exposure });
	if (count <= 0) {
		this.step++;
	}
};

Sequence.prototype.enable_verbose = function() {
	this.sequence.push({ execute: 'set_verbose(true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_verbose = function() {
	this.sequence.push({ execute: 'set_verbose(false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.recovery_point = function() {
	this.sequence.push({ execute: 'recovery_point(' + (++this.recovery_point_index) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.wait = function(delay) {
	this.waits += delay;
	this.sequence.push({ execute: 'wait(' + delay + ',' + false + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.wait_until = function(time) {
	this.unknown_duration = true;
	var estimated_delay = (typeof time === 'string') ? indigo_utc_to_delay(time) : indigo_time_to_delay(time);
	if (this.warn_wait_until_12 && estimated_delay > 12 * 60 * 60) {
		indigo_send_message("Possible error - 'wait_until' will block for more than 12 hours!");
		this.warn_wait_until_12 = false;
	}
	if (typeof time === 'string') {
		this.sequence.push({ execute: 'wait_until_utc(' + sequencer_string(time) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
	} else {
		this.sequence.push({ execute: 'wait_until_time(' + time + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
	}
};

Sequence.prototype.continue_on_failure = function() {
	this.sequence.push({ execute: 'set_failure_handling(2)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.recover_on_failure = function() {
	this.sequence.push({ execute: 'set_failure_handling(1)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.abort_on_failure = function() {
	this.sequence.push({ execute: 'set_failure_handling(0)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.break_at = function(time) {
	var t = (typeof time === 'string') ? indigo_utc_to_time(time) : time;
	if (this.warn_break_at_12 && indigo_time_to_delay(t) > 12 * 60 * 60) {
		indigo_send_message("Possible error - 'break_at' will fire in more than 12 hours!");
		this.warn_break_at_12 = false;
	}
	this.sequence.push({ execute: 'break_at(' + t + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.break_at_ha = function(limit) {
	var l = (typeof limit === 'string') ? indigo_stod(limit) : limit;
	this.sequence.push({ execute: 'break_at_ha(' + l + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.wait_until_solar_altitude_below = function(limit) {
	this.unknown_duration = true;
	this.sequence.push({ execute: 'wait_until_solar_altitude_below(' + limit + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.wait_until_target_altitude_above = function(limit, ra, dec) {
	this.unknown_duration = true;
	this.sequence.push({ execute: 'wait_until_target_altitude_above(' + ra + ',' + dec + ',' + limit + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.break_if_solar_altitude_above = function(limit) {
	this.sequence.push({ execute: 'break_if_solar_altitude_above(' + limit + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.break_if_target_altitude_below = function(limit, ra, dec) {
	this.sequence.push({ execute: 'break_if_target_altitude_below(' + ra + ',' + dec + ',' + limit + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.resume_point = function() {
	this.sequence.push({ execute: 'resume_point(' + (++this.recovery_point_index) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.evaluate = function(code) {
	this.sequence.push({ execute: 'evaluate(' + sequencer_string(code) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.send_message = function(message) {
	this.sequence.push({ execute: 'send_message(' + sequencer_string(message) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.load_config = function(name) {
	this.sequence.push({ execute: 'load_config(' + sequencer_string(name) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.load_driver = function(name) {
	this.sequence.push({ execute: 'load_driver(' + sequencer_string(name) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.unload_driver = function(name) {
	this.sequence.push({ execute: 'unload_driver(' + sequencer_string(name) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_imager_agent = function(agent) {
	this.sequence.push({ execute: 'select_imager_agent(' + sequencer_string(agent) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_mount_agent = function(agent) {
	this.sequence.push({ execute: 'select_mount_agent(' + sequencer_string(agent) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_guider_agent = function(agent) {
	this.sequence.push({ execute: 'select_guider_agent(' + sequencer_string(agent) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_solver_agent = function(agent) {
	this.sequence.push({ execute: 'select_solver_agent(' + sequencer_string(agent) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_imager_camera = function(camera) {
	this.sequence.push({ execute: 'select_imager_camera(' + sequencer_string(camera) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_filter_wheel = function(wheel) {
	this.sequence.push({ execute: 'select_filter_wheel(' + sequencer_string(wheel) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_focuser = function(focuser) {
	this.sequence.push({ execute: 'select_focuser(' + sequencer_string(focuser) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_rotator = function(rotator) {
	this.sequence.push({ execute: 'select_rotator(' + sequencer_string(rotator) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_mount = function(mount) {
	this.sequence.push({ execute: 'select_mount(' + sequencer_string(mount) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_dome = function(dome) {
	this.sequence.push({ execute: 'select_dome(' + sequencer_string(dome) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_gps = function(gps) {
	this.sequence.push({ execute: 'select_gps(' + sequencer_string(gps) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_guider_camera = function(camera) {
	this.sequence.push({ execute: 'select_guider_camera(' + sequencer_string(camera) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_guider = function(guider) {
	this.sequence.push({ execute: 'select_guider(' + sequencer_string(guider) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_frame_type = function(type) {
	this.sequence.push({ execute: 'select_frame_type(' + sequencer_string(type) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_image_format = function(format) {
	this.sequence.push({ execute: 'select_image_format(' + sequencer_string(format) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_frame = function(left, top, width, height) {
	this.sequence.push({ execute: 'set_frame(' + left + ',' + top + ',' + width + ',' + height + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.reset_frame = function() {
	this.sequence.push({ execute: 'reset_frame()', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_camera_mode = function(mode) {
	this.sequence.push({ execute: 'select_camera_mode(' + sequencer_string(mode) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_gain = function(value) {
	this.sequence.push({ execute: 'set_gain(' + value + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_offset = function(value) {
	this.sequence.push({ execute: 'set_offset(' + value + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_gamma = function(value) {
	this.sequence.push({ execute: 'set_gamma(' + value + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_program = function(program) {
	this.sequence.push({ execute: 'select_program(' + sequencer_string(program) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_aperture = function(aperture) {
	this.sequence.push({ execute: 'select_aperture(' + sequencer_string(aperture) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_shutter = function(shutter) {
	this.sequence.push({ execute: 'select_shutter(' + sequencer_string(shutter) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_iso = function(iso) {
	this.sequence.push({ execute: 'select_iso(' + sequencer_string(iso) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_cooler = function(temperature) {
	this.slow.COOLER++;
	this.sequence.push({ execute: 'select_cooler("ON")', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_temperature(' + temperature + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_cooler = function() {
	this.sequence.push({ execute: 'select_cooler("OFF")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_dithering = function(amount, time_limit, skip_frames) {
	this.sequence.push({ execute: 'set_imager_dithering(' + skip_frames + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_guider_dithering(' + amount + ',' + time_limit + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_imager_feature("ENABLE_DITHERING", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_dithering = function() {
	this.sequence.push({ execute: 'set_imager_feature("ENABLE_DITHERING", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_meridian_flip = function(use_solver, time) {
	this.sequence.push({ execute: 'set_use_solver(' + use_solver + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_pause_after_transit(' + time + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_meridian_flip(true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_meridian_flip = function() {
	this.sequence.push({ execute: 'set_meridian_flip(false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_filter_offsets = function() {
	this.sequence.push({ execute: 'set_imager_feature("APPLY_FILTER_OFFSETS", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_filter_offsets = function() {
	this.sequence.push({ execute: 'set_imager_feature("APPLY_FILTER_OFFSETS", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_fits_header = function(keyword, value) {
	this.sequence.push({ execute: 'set_fits_header(' + sequencer_string(keyword) + ',' + sequencer_string(value) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.remove_fits_header = function(keyword) {
	this.sequence.push({ execute: 'remove_fits_header(' + sequencer_string(keyword) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.select_filter = function(filter) {
	this.slow.FILTER_CHANGE++;
	this.sequence.push({ execute: 'select_filter(' + sequencer_string(filter) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

// changes CCD_LOCAL_MODE.DIR, the storage root of the Imager Agent; under an owner, e.g. the Scheduler Agent, a step that changes it warns that frames saved there drop out of the download list once DIR changes again
Sequence.prototype.set_directory = function(directory) {
	this.sequence.push({ execute: 'set_local_mode(' + sequencer_string(directory) + ',null,null)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

// sets CCD_LOCAL_MODE.SUBDIR, a folder template relative to DIR with the placeholders of the file name template, "" saves into DIR again
Sequence.prototype.set_subdirectory = function(template) {
	this.sequence.push({ execute: 'set_local_mode(null,null,null,' + sequencer_string(template) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_file_template = function(template) {
	this.sequence.push({ execute: 'set_file_template(' + sequencer_string(template) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_object_name = function(name) {
	this.sequence.push({ execute: 'set_local_mode(null,null,' + sequencer_string(name) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.start_preview = function(exposure) {
	this.sequence.push({ execute: 'set_batch(0,' + exposure + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'start_imager_process("PREVIEW", "Busy")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.stop_preview = function() {
	this.sequence.push({ execute: 'stop_preview()', step: this.step++, progress: this.progress++, exposure: this.exposure });
}

Sequence.prototype.capture_batch = function(p1, p2, p3) {
	// If p1 is not string, treat p1 as count and p2 as exposure
	// Else treat p1 as name_template, p2 as count, and p3 as exposure
	var name_template = null;
	var count = 0;
	var exposure = 0;
	if (typeof p1 === 'string') {
		name_template = p1;
		count = p2;
		exposure = p3;
	} else {
		count = p1;
		exposure = p2;
	}
	if (arguments.length === 3 && typeof p1 === 'string') {
		this.sequence.push({ execute: 'set_local_mode(null,' + sequencer_string(name_template) + ',null)', step: this.step, progress: this.progress++, exposure: this.exposure });
	}
	this.sequence.push({ execute: 'set_batch(' + count + ',' + exposure + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_upload_mode("BOTH")', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'capture_batch()', step: this.step++, progress: this.progress++, exposure: this.exposure });
	this.exposure += exposure * count;
	this.frames += count;
};

Sequence.prototype.capture_stream = function(p1, p2, p3) {
	// If p1 is not string, treat p1 as count and p2 as exposure
	// Else treat p1 as name_template, p2 as count, and p3 as exposure
	var name_template = null;
	var count = 0;
	var exposure = 0;
	if (typeof p1 === 'string') {
		name_template = p1;
		count = p2;
		exposure = p3;
	} else {
		count = p1;
		exposure = p2;
	}
	if (arguments.length === 3 && typeof p1 === 'string') {
		this.sequence.push({ execute: 'set_local_mode(null,' + sequencer_string(name_template) + ',null)', step: this.step, progress: this.progress++, exposure: this.exposure });
	}
	this.sequence.push({ execute: 'set_batch(' + count + ',' + exposure + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_upload_mode("BOTH")', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'start_imager_process("STREAMING")', step: this.step++, progress: this.progress++, exposure: this.exposure });
	this.exposure += exposure * count;
	this.frames += count;
};

Sequence.prototype.set_manual_focuser_mode = function() {
	this.sequence.push({ execute: 'set_focuser_mode("MANUAL")', step: this.step++, progress: this.progress++, exposure: this.exposure });
}

Sequence.prototype.set_automatic_focuser_mode = function() {
	this.sequence.push({ execute: 'set_focuser_mode("AUTOMATIC")', step: this.step++, progress: this.progress++, exposure: this.exposure });
}

Sequence.prototype.focus = function(exposure) {
	this.slow.FOCUS++;
	this.sequence.push({ execute: 'save_batch()', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_batch(1, ' + exposure + ', 0)', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'focus(false)', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'restore_batch()', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.focus_ignore_failure = function(exposure) {
	this.slow.FOCUS++;
	this.sequence.push({ execute: 'save_batch()', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_batch(1, ' + exposure + ', 0)', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'focus(true)', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'restore_batch()', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.clear_focuser_selection = function() {
	this.sequence.push({ execute: 'start_imager_process("CLEAR_SELECTION")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_focuser_position = function(position) {
	this.sequence.push({ execute: 'set_focuser_goto()', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_focuser_position(' + position + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.slew = function(ra, dec) {
	this.slow.SLEW++;
	this.sequence.push({ execute: 'set_coordinates(' + ra + ',' + dec + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'start_mount_process("SLEW")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.park = function() {
	this.slow.PARK++;
	this.sequence.push({ execute: 'start_mount_process("PARK")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.unpark = function() {
	this.operations++;
	this.sequence.push({ execute: 'start_mount_process("UNPARK")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.home = function() {
	this.slow.HOME++;
	this.sequence.push({ execute: 'start_mount_process("HOME")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_tracking = function() {
	this.sequence.push({ execute: 'start_mount_process("TRACK_ON")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_tracking = function() {
	this.sequence.push({ execute: 'start_mount_process("TRACK_OFF")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_track_rate = function(rate) {
	this.sequence.push({ execute: 'set_track_rate(' + sequencer_string(rate) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

// ra and dec in arcsec per second, ra is the rate of the RA coordinate as MOUNT_TRACK_RATE_OFFSET defines it
Sequence.prototype.set_track_rate_offset = function(ra, dec) {
	this.sequence.push({ execute: 'set_track_rate_offset(' + ra + ', ' + (dec == undefined ? 0 : dec) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.reset_track_rate_offset = function() {
	this.sequence.push({ execute: 'set_track_rate_offset(0, 0)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

// ephemeris rates as JPL Horizons and the MPC publish them, ra_rate is dRA * cos(dec), in arcsec per unit ("s", "min" or "h"); converted with the mount's DEC when the step runs
// invalid arguments are rejected by an exception when the sequence is built, before start()
Sequence.prototype.set_object_motion = function(ra_rate, dec_rate, unit) {
	if (typeof ra_rate !== "number" || !isFinite(ra_rate)) {
		throw "set_object_motion(): ra_rate '" + ra_rate + "' is not a finite number";
	}
	if (typeof dec_rate !== "number" || !isFinite(dec_rate)) {
		throw "set_object_motion(): dec_rate '" + dec_rate + "' is not a finite number";
	}
	if (unit !== "s" && unit !== "min" && unit !== "h") {
		throw "set_object_motion(): unknown object motion unit '" + unit + "', use 's', 'min' or 'h'";
	}
	this.sequence.push({ execute: 'set_object_motion(' + ra_rate + ', ' + dec_rate + ', ' + sequencer_string(unit) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.dome_slew = function(az) {
	this.slow.DOME_SLEW++;
	this.sequence.push({ execute: 'set_dome_goto()', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'dome_slew(' + az + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.dome_park = function() {
	this.slow.DOME_PARK++;
	this.sequence.push({ execute: 'start_mount_process("DOME_PARK")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.dome_unpark = function() {
	this.operations++;
	this.sequence.push({ execute: 'start_mount_process("DOME_UNPARK")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.dome_open = function() {
	this.slow.DOME_OPEN++;
	this.sequence.push({ execute: 'start_mount_process("DOME_OPEN")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.dome_close = function() {
	this.slow.DOME_CLOSE++;
	this.sequence.push({ execute: 'start_mount_process("DOME_CLOSE")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_ha_limit = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_HA_LIMIT", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_ha_limit = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_HA_LIMIT", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_time_limit = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_TIME_LIMIT", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_time_limit = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_TIME_LIMIT", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_dome_slaving = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_DOME_SLAVING", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_dome_slaving = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_DOME_SLAVING", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.make_dome_slaving_persistent = function() {
	this.sequence.push({ execute: 'set_mount_feature("MAKE_DOME_SLAVING_PERSISTENT", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.make_dome_slaving_not_persistent = function() {
	this.sequence.push({ execute: 'set_mount_feature("MAKE_DOME_SLAVING_PERSISTENT", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_field_derotation = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_FIELD_DEROTATION", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_field_derotation = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_FIELD_DEROTATION", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.make_field_derotation_persistent = function() {
	this.sequence.push({ execute: 'set_mount_feature("MAKE_FIELD_DEROTATION_PERSISTENT", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.make_field_derotation_not_persistent = function() {
	this.sequence.push({ execute: 'set_mount_feature("MAKE_FIELD_DEROTATION_PERSISTENT", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.enable_joystick_control = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_JOYSTICK_CONTROL", true)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.disable_joystick_control = function() {
	this.sequence.push({ execute: 'set_mount_feature("ENABLE_JOYSTICK_CONTROL", false)', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.wait_for_gps = function() {
	this.sequence.push({ execute: 'wait_for_gps()', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.calibrate_guiding = function(exposure, step) {
	this.slow.CALIBRATE_GUIDING++;
	if (exposure != undefined) {
		this.sequence.push({ execute: 'set_guider_exposure(' + exposure + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	}
	if (step != undefined) {
		this.sequence.push({ execute: 'set_guider_calibration_step(' + step + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	}
	this.sequence.push({ execute: 'start_guider_process("CALIBRATION")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.start_guiding = function(exposure) {
	this.operations++;
	if (exposure != undefined) {
		this.sequence.push({ execute: 'set_guider_exposure(' + exposure + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	}
	this.sequence.push({ execute: 'start_guiding()', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

// TO BE REMOVED IN FUTURE RELEASE - USE start_guiding() INSTEAD
Sequence.prototype.start_guiding_exposure = function(exposure) {
	this.operations++;
	this.sequence.push({ execute: 'set_guider_exposure(' + exposure + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'start_guiding()', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.stop_guiding = function() {
	this.sequence.push({ execute: 'stop_guiding()', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.clear_guider_selection = function() {
	this.sequence.push({ execute: 'start_guider_process("CLEAR_SELECTION")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.sync_center = function(exposure) {
	this.slow.SYNC_CENTER++;
	this.sequence.push({ execute: 'set_solver_exposure(' + exposure + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'start_astrometry_process("CENTER")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_solver_filter = function(filter) {
	this.sequence.push({ execute: 'set_solver_filter(' + sequencer_string(filter) + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.precise_goto = function(exposure, ra, dec) {
	this.slow.PRECISE_GOTO++;
	this.sequence.push({ execute: 'set_solver_exposure(' + exposure + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_solver_target(' + ra + ', ' + dec + ')', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'start_astrometry_process("PRECISE_GOTO")', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

Sequence.prototype.set_rotator_angle = function(value) {
	this.slow.ROTATOR_GOTO++;
	this.sequence.push({ execute: 'set_rotator_goto()', step: this.step, progress: this.progress++, exposure: this.exposure });
	this.sequence.push({ execute: 'set_rotator_angle(' + value + ')', step: this.step++, progress: this.progress++, exposure: this.exposure });
};

// counts for a duration estimate of the built sequence, the caller adds its own overheads; slow holds the counts of the slow steps by type, operations the other equipment steps
Sequence.prototype.estimate = function() {
	var slow = {};
	for (var type in this.slow) {
		slow[type] = this.slow[type];
	}
	return { exposure: this.exposure, frames: this.frames, operations: this.operations, slow: slow, waits: this.waits, unknown: this.unknown_duration };
};

// MARK: Task defaults

// the steps task defaults may build, by the name of the function of indigo_sequencer they execute: the device selections and the setters of the agents,
// with the internal steps of enable_dithering(), disable_dithering(), enable_filter_offsets() and disable_filter_offsets(), and send_message() and set_verbose(), which change no equipment; select_filter() and the cooler are left out, both are slow,
// so are the folders and the object name, which the Scheduler Agent sets for every run, the agent selections, which it overrides, and the track rate offset, which the Scheduler Agent clears around every run
Sequence.defaults_allowed = [ "select_imager_camera", "select_filter_wheel", "select_focuser", "select_rotator", "select_mount", "select_dome", "select_gps", "select_guider_camera", "select_guider", "select_camera_mode", "select_frame_type", "select_image_format", "set_frame", "reset_frame", "set_gain", "set_offset", "set_gamma", "select_program", "select_aperture", "select_shutter", "select_iso", "set_imager_feature", "set_imager_dithering", "set_guider_dithering", "set_file_template", "set_track_rate", "set_solver_filter", "set_fits_header", "remove_fits_header", "send_message", "set_verbose" ];

// the steps task defaults may build by their whole execute text, for functions of indigo_sequencer that also run steps the defaults refuse: enable_tracking() and disable_tracking(),
// start_mount_process() also runs the slew, park, unpark and home steps and dome_park(), dome_unpark(), dome_open() and dome_close()
Sequence.defaults_allowed_steps = [ 'start_mount_process("TRACK_ON")', 'start_mount_process("TRACK_OFF")' ];

// null when the sequence can serve as task defaults, otherwise the reason; a step is named by the last of its internal steps, a loop by repeat
Sequence.prototype.check_defaults = function() {
	for (var i = 0; i < this.sequence.length; i++) {
		var execute = this.sequence[i].execute;
		var name = execute.substring(0, execute.indexOf("("));
		if (Sequence.defaults_allowed.indexOf(name) < 0 && Sequence.defaults_allowed_steps.indexOf(execute) < 0) {
			var j = i;
			while (j + 1 < this.sequence.length && this.sequence[j + 1].step == this.sequence[i].step) {
				j++;
			}
			var last = this.sequence[j].execute;
			last = last.substring(0, last.indexOf("("));
			if (name == "enter_loop" || last == "reset_loop_content" || last == "exit_loop" || last.startsWith("increment_loop")) {
				last = "repeat";
			}
			return "step '" + last + "' is not allowed";
		}
	}
	if (this.frames != 0 || this.exposure != 0) {
		return "the defaults capture frames";
	}
	for (var type in this.slow) {
		if (this.slow[type] != 0) {
			return "the defaults have a slow step";
		}
	}
	return null;
};

// puts the steps of the defaults, a sequence that check_defaults() accepts, in front of the steps of this sequence as hidden steps of step 0, so that the step numbers stay those of this sequence;
// the progress of the steps of this sequence and its total move by the count of the default steps, the counts of estimate() include the defaults; a second call does nothing
Sequence.prototype.prepend_defaults = function(defaults) {
	if (this.defaults_merged) {
		return;
	}
	var reason = defaults.check_defaults();
	if (reason != null) {
		throw "Defaults: " + reason;
	}
	var count = defaults.sequence.length;
	var items = [];
	for (var i = 0; i < count; i++) {
		items.push({ execute: defaults.sequence[i].execute, step: 0, progress: i, exposure: 0, defaults: true });
	}
	for (var i = 0; i < this.sequence.length; i++) {
		this.sequence[i].progress += count;
	}
	this.sequence = items.concat(this.sequence);
	this.progress += count;
	this.operations += defaults.operations;
	for (var type in defaults.slow) {
		this.slow[type] = (this.slow[type] || 0) + defaults.slow[type];
	}
	this.waits += defaults.waits;
	this.defaults_merged = true;
};

// with an owner the agents of the owner are used, the requested ones are ignored with one warning; a running sequence keeps its agents
Sequence.prototype.start = function(imager_agent, mount_agent, guider_agent) {
	var owner = indigo_sequencer_owner;
	if (owner == null) {
		indigo_sequencer.devices[IMAGER_AGENT] = imager_agent == undefined ? "Imager Agent" : imager_agent;
		indigo_sequencer.devices[MOUNT_AGENT] = mount_agent == undefined ? "Mount Agent" : mount_agent;
		indigo_sequencer.devices[GUIDER_AGENT] = guider_agent == undefined ? "Guider Agent" : guider_agent;
		indigo_sequencer.devices[SOLVER_AGENT] = sequencer_solver_agent(indigo_sequencer.devices[IMAGER_AGENT]);
	} else if (indigo_sequencer.sequence == null) {
		var requested = [ [ "imager", imager_agent, owner.imager ], [ "mount", mount_agent, owner.mount ], [ "guider", guider_agent, owner.guider ] ];
		var parts = [];
		for (var i = 0; i < requested.length; i++) {
			if (requested[i][1] != undefined && String(requested[i][1]) != requested[i][2]) {
				parts.push(requested[i][0] + " agent '" + requested[i][1] + "' ignored, '" + requested[i][2] + "' is used");
			}
		}
		if (parts.length > 0) {
			indigo_send_message("Sequence '" + this.name + "': " + parts.join("; ") + " (agents of " + owner.name + ")");
		}
		indigo_sequencer_apply_owner();
		indigo_sequencer_publish_owner();
	}
	indigo_sequencer.start(this.sequence, this.name, this.progress, this.exposure);
};

// MARK: Library reload

// clients send the library before every script they run; a reload keeps a running sequence and an enabled flip,
// the objects defined below replace them only when they are idle
var indigo_sequencer_running = typeof indigo_sequencer !== "undefined" && indigo_sequencer != null && indigo_sequencer.sequence != null ? indigo_sequencer : null;
var indigo_flipper_enabled = typeof indigo_flipper !== "undefined" && indigo_flipper != null && indigo_event_handlers.indigo_flipper === indigo_flipper ? indigo_flipper : null;

// MARK: Meridian flip settings

// published by MERIDIAN_FLIP and used by the flip, kept by a reload like the Imager Agent keeps the flip enabled;
// use_solver is the published USE_SOLVER (0 = no solver), solver_exposure the exposure the flip sets before recentering (0 = the solver's current one)
var indigo_meridian_flip = typeof indigo_meridian_flip !== "undefined" && indigo_meridian_flip != null ? indigo_meridian_flip : { enabled: false, use_solver: 0, solver_exposure: 0, offset: 0 };

function indigo_meridian_flip_items() {
	return { ENABLED: indigo_meridian_flip.enabled ? 1 : 0, USE_SOLVER: indigo_meridian_flip.use_solver, OFFSET: indigo_meridian_flip.offset };
}

// MARK: Sequencer owner

// the client that controls the agents of the sequencer, e.g. { name: "Scheduler Agent", imager: "...", mount: "...", guider: "...", solver: "" } with "" for an automatic solver;
// kept by a reload like the running sequence and the flip, null when the sequencer is free; published by SEQUENCER_OWNER
var indigo_sequencer_owner = typeof indigo_sequencer_owner !== "undefined" && indigo_sequencer_owner != null ? indigo_sequencer_owner : null;

// the DIR of a camera without CCD_LOCAL_MODE.SUBDIR before set_subdirectory() appended a folder to it, and the DIR it set, e.g. { agent: "Imager Agent", root: "/data/", dir: "/data/M31/" };
// kept by a reload, so that the folder of the next task replaces that of the previous one instead of nesting in it
var indigo_sequencer_subdir_fallback = typeof indigo_sequencer_subdir_fallback !== "undefined" ? indigo_sequencer_subdir_fallback : null;

// true when two folders differ at most in a trailing separator, '/' or '\', e.g. "/data" and "/data/" as the CCD driver stores DIR
function sequencer_same_directory(a, b) {
	return a != null && b != null && String(a).replace(/[\/\\]+$/, "") == String(b).replace(/[\/\\]+$/, "");
}

// the values of SEQUENCER_OWNER last published, as JSON
var indigo_sequencer_owner_published = null;

// the solver is the one set by the owner, otherwise the one selected automatically (given, or that of the sequencer)
function indigo_sequencer_owner_items(solver) {
	var owner = indigo_sequencer_owner;
	if (owner == null) {
		return { OWNER: "", IMAGER: "", MOUNT: "", GUIDER: "", SOLVER: "" };
	}
	return { OWNER: owner.name, IMAGER: owner.imager, MOUNT: owner.mount, GUIDER: owner.guider, SOLVER: owner.solver != "" ? owner.solver : String(solver == undefined ? indigo_sequencer.devices[SOLVER_AGENT] : solver) };
}

function indigo_sequencer_publish_owner(solver) {
	var items = indigo_sequencer_owner_items(solver);
	var text = JSON.stringify(items);
	if (text != indigo_sequencer_owner_published) {
		indigo_sequencer_owner_published = text;
		indigo_update_text_property(indigo_sequencer.devices[SCRIPTING_AGENT], "SEQUENCER_OWNER", items, "Ok");
	}
}

// the agents of the owner become the agents of the sequencer, which must not run a sequence
function indigo_sequencer_apply_owner() {
	var owner = indigo_sequencer_owner;
	if (owner != null) {
		indigo_sequencer.devices[IMAGER_AGENT] = owner.imager;
		indigo_sequencer.devices[MOUNT_AGENT] = owner.mount;
		indigo_sequencer.devices[GUIDER_AGENT] = owner.guider;
		indigo_sequencer.devices[SOLVER_AGENT] = owner.solver != "" ? owner.solver : sequencer_solver_agent(owner.imager);
	}
}

// called by a client which controls the sequencer, e.g. the Scheduler Agent; every sequence started afterwards runs on its agents
function indigo_sequencer_take(owner) {
	var previous = indigo_sequencer_owner != null ? indigo_sequencer_owner.name : "";
	indigo_sequencer_owner = { name: String(owner.name), imager: String(owner.imager), mount: String(owner.mount), guider: String(owner.guider), solver: owner.solver == undefined || owner.solver == null ? "" : String(owner.solver) };
	if (indigo_sequencer.sequence == null) {
		indigo_sequencer_apply_owner();
	}
	indigo_sequencer_publish_owner();
	if (previous != indigo_sequencer_owner.name) {
		indigo_send_message("The sequencer is controlled by " + indigo_sequencer_owner.name);
	}
}

// releases the sequencer only when it is controlled by the named client; the agents of the sequencer stay as they are
function indigo_sequencer_release(name) {
	if (indigo_sequencer_owner != null && indigo_sequencer_owner.name == name) {
		indigo_sequencer_owner = null;
		indigo_sequencer_publish_owner();
		indigo_send_message("The sequencer is released by " + name);
	}
}

// MARK: Flipper object

var indigo_flipper = {
	devices: [ "Scripting Agent", "Configuration Agent", "Imager Agent", "Mount Agent", "Guider Agent", "Astrometry Agent", "Server" ],
	waiting_for_transit: false,
	waiting_for_slew: false,
	waiting_for_sync_and_center: false,
	waiting_for_guiding: false,
	waiting_for_settle_down: false,
	resume_guiding: false,
	resume_ha_limit: false,
	use_solver: false,
	solver_exposure: 0,
	state: "Ok",

	on_update: function(property) {
		if (this.waiting_for_transit) {
			indigo_log("waiting_for_transit " + property.name + " -> " + property.state);
		} else if (this.waiting_for_slew) {
			indigo_log("waiting_for_slew " + property.name + " -> " + property.state);
		} else if (this.waiting_for_sync_and_center) {
			indigo_log("waiting_for_sync_and_center " + property.name + " -> " + property.state);
		} else if (this.waiting_for_guiding) {
			indigo_log("waiting_for_guiding " + property.name + " -> " + property.state);
		} else if (this.waiting_for_settle_down) {
			indigo_log("waiting_for_settle_down " + property.name + " -> " + property.state);
		}
		if (this.waiting_for_transit && property.device == this.devices[MOUNT_AGENT] && property.name == "AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY") {
			if (property.items.FLIP_REQUIRED == 1) {
				this.waiting_for_transit = false;
				indigo_send_message("Meridian flip started");
				this.resume_guiding = false;
				this.resume_ha_limit = false;
				var guider_agent = indigo_devices[this.devices[GUIDER_AGENT]];
				if (guider_agent != null) {
					var guider_process = guider_agent.AGENT_START_PROCESS;
					if (guider_process && (guider_process.items.CALIBRATION_AND_GUIDING || guider_process.items.GUIDING)) {
						this.resume_guiding = true;
					}
				}
				indigo_log("resume_guiding = " + this.resume_guiding);
				var mount_agent = indigo_devices[this.devices[MOUNT_AGENT]];
				if (mount_agent != null) {
					var mount_process_features = mount_agent.AGENT_PROCESS_FEATURES;
					if (mount_process_features.items.ENABLE_HA_LIMIT) {
						this.resume_ha_limit = true;
						indigo_change_switch_property(this.devices[MOUNT_AGENT], "AGENT_PROCESS_FEATURES", { ENABLE_HA_LIMIT: false });
					}
				}
				indigo_log("resume_ha_limit = " + this.resume_ha_limit);
				this.waiting_for_slew = true;
				indigo_change_switch_property(this.devices[MOUNT_AGENT], "AGENT_START_PROCESS", { SLEW: true });
				indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Busy");
			}
		} else if (this.waiting_for_slew && property.device == this.devices[MOUNT_AGENT] && property.name == "AGENT_START_PROCESS") {
			if (property.state == "Alert") {
				this.fail("Meridian flip failed (due to slew failure)");
			} else if (property.state == "Ok") {
				this.waiting_for_slew = false;
				if (this.use_solver) {
					var solver_agent = sequencer_loaded_solver_agent(this.devices[SOLVER_AGENT], this.devices[IMAGER_AGENT]);
					if (solver_agent == null) {
						this.fail("Meridian flip failed (no solver agent is loaded)");
						return;
					}
					this.devices[SOLVER_AGENT] = solver_agent;
					indigo_sequencer_publish_owner(solver_agent);
					this.waiting_for_sync_and_center = true;
					if (this.solver_exposure > 0) {
						indigo_change_number_property(this.devices[SOLVER_AGENT], "AGENT_PLATESOLVER_EXPOSURE", { EXPOSURE: this.solver_exposure });
					}
					indigo_change_switch_property(this.devices[SOLVER_AGENT], "AGENT_START_PROCESS", { CENTER: true});
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Busy");
				} else if (this.resume_guiding) {
					this.waiting_for_guiding = true;
					indigo_change_switch_property(this.devices[GUIDER_AGENT], "AGENT_START_PROCESS", { GUIDING: true});
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Busy");
				} else {
					delete indigo_event_handlers.indigo_flipper;
					if (this.resume_ha_limit) {
						indigo_change_switch_property(this.devices[MOUNT_AGENT], "AGENT_PROCESS_FEATURES", { ENABLE_HA_LIMIT: true });
					}
					indigo_change_switch_property(this.devices[IMAGER_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_AFTER_TRANSIT: false});
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Ok");
					indigo_send_message("Meridian flip finished");
				}
			}
		} else if (this.waiting_for_sync_and_center && property.device == this.devices[SOLVER_AGENT] && property.name == "AGENT_START_PROCESS") {
			if (property.state == "Alert") {
				this.fail("Meridian flip failed (due to sync & center failure)");
			} else if (property.state == "Ok") {
				this.waiting_for_sync_and_center = false;
				if (this.resume_guiding) {
					this.waiting_for_guiding = true;
					indigo_change_switch_property(this.devices[GUIDER_AGENT], "AGENT_START_PROCESS", { GUIDING: true});
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Busy");
				} else {
					delete indigo_event_handlers.indigo_flipper;
					if (this.resume_ha_limit) {
						indigo_change_switch_property(this.devices[MOUNT_AGENT], "AGENT_PROCESS_FEATURES", { ENABLE_HA_LIMIT: true });
					}
					indigo_change_switch_property(this.devices[IMAGER_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_AFTER_TRANSIT: false});
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Ok");
					indigo_send_message("Meridian flip finished");
				}
			}
		} else if (this.waiting_for_guiding && property.device == this.devices[GUIDER_AGENT] && property.name == "AGENT_START_PROCESS") {
			if (property.state == "Alert") {
				this.fail("Meridian flip failed (due to guiding failure)");
			} else if (property.state == "Busy") {
				this.waiting_for_guiding = false;
				indigo_send_message("Settling down...");
				this.waiting_for_settle_down = true;
				indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Busy");
			}
		} else if (this.waiting_for_settle_down && property.device == this.devices[GUIDER_AGENT] && property.name == "AGENT_GUIDER_STATS") {
			if (property.items.FRAME > 3) {
				this.waiting_for_settle_down = false;
				delete indigo_event_handlers.indigo_flipper;
				if (this.resume_ha_limit) {
					indigo_change_switch_property(this.devices[MOUNT_AGENT], "AGENT_PROCESS_FEATURES", { ENABLE_HA_LIMIT: true });
				}
				indigo_change_switch_property(this.devices[IMAGER_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_AFTER_TRANSIT: false});
				indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Ok");
				indigo_send_message("Meridian flip finished");
			}
		}
	},

	// the HA limit is restored and the sequencer applies its failure policy to the step during which the flip ran
	fail: function(message) {
		delete indigo_event_handlers.indigo_flipper;
		if (this.resume_ha_limit) {
			indigo_change_switch_property(this.devices[MOUNT_AGENT], "AGENT_PROCESS_FEATURES", { ENABLE_HA_LIMIT: true });
		}
		indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Alert");
		indigo_sequencer.flip_failed(message);
	},

	start: function(use_solver, solver_exposure) {
		var guider_agent = indigo_devices[this.devices[GUIDER_AGENT]];
		indigo_flipper.use_solver = use_solver;
		indigo_flipper.solver_exposure = solver_exposure;
		indigo_event_handlers.indigo_flipper = indigo_flipper;
		this.waiting_for_transit = false;
		this.waiting_for_slew = false;
		this.waiting_for_sync_and_center = false;
		this.waiting_for_guiding = false;
		this.waiting_for_settle_down = false;
		indigo_send_message("Meridian flip waits for transit");
		indigo_log("use_solver = " + this.use_solver + ", solver_exposure = " + this.solver_exposure);
		this.waiting_for_transit = true;
		indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "FLIPPER_STATE", { WAITING_FOR_TRANSIT: this.waiting_for_transit, WAITING_FOR_SLEW: this.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: this.waiting_for_sync_and_center, WAITING_FOR_GUIDING: this.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: this.waiting_for_settle_down, RESUME_GUIDING: this.resume_guiding, USE_SOLVER: this.use_solver }, this.state = "Busy");
	}
};

// MARK: Sequencer object

var indigo_sequencer = {
	devices: [ "Scripting Agent", "Configuration Agent", "Imager Agent", "Mount Agent", "Guider Agent", "Astrometry Agent", "Server" ],
	name: "",
	sequence_state: "Ok",
	abort_state: "Ok",
	pause_state: "Ok",
	step: -1,
	progress: 0,
	progress_total: 0,
	exposure: 0,
	exposure_total: 0,
	index: -1,
	loop_level: -1,
	loop_step: [ ],
	loop_count: [ ],
	sequence: null,
	step_states: { },
	step_states_defs: { },
	wait_for_device: null,
	wait_for_property: null,
	wait_for_property_state: "Ok",
	wait_for_timer: null,
	ignore_failure: false,
	allow_busy_state: false,
	allow_same_value: false,
	allow_missing_property: false,
	skip_to_recovery_point: false,
	failure_handling: 0,
	skip_to_resume_point: false,
	flip_failure: null,
	failure_message: "",
	recovery_failure: "",
	timer_generation: 0,
	paused: false,
	capturing_batch: false,
	batch_exposure: 0,
	// off by default; set_verbose() changes it for this and every later sequence, until another set_verbose() or a new load of the library
	verbose: false,
	altitude_poll: null,

	update_step_state: function(step, state) {
		var name = "" + step;
		// steps without definition (e.g. exit_loop() of a trailing loop) would break SEQUENCE_STEP_STATE enumeration
		if (this.step_states_defs[name] == undefined) {
			return;
		}
		this.step_states[name] = state;
		indigo_update_light_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STEP_STATE", this.step_states, "Ok");
	},

	// SEQUENCE_FAILURE.MESSAGE is the reason of the failure that ended the sequence Alert, published before that SEQUENCE_STATE update; it is empty while a sequence runs, after it finished, after an abort and after a reset
	update_failure: function(message) {
		this.failure_message = message;
		indigo_update_text_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_FAILURE", { MESSAGE: message }, "Ok");
	},

	on_update: function(property) {
		if (property.device == this.devices[IMAGER_AGENT] && property.name == "AGENT_PAUSE_PROCESS" && property.state == "Busy" && property.items.PAUSE_AFTER_TRANSIT) {
			// with an owner the flip uses its agents, also when it was enabled by an earlier sequence
			if (indigo_sequencer_owner != null && this.sequence == null) {
				indigo_sequencer_apply_owner();
				indigo_sequencer_publish_owner();
			}
			indigo_flipper.devices = this.devices;
			indigo_flipper.start(indigo_meridian_flip.use_solver > 0, indigo_meridian_flip.solver_exposure);
		} else if (this.sequence != null) {
			if (property.device == this.wait_for_device && property.name == this.wait_for_property) {
				indigo_log("wait_for '" + property.device + " -> " + property.name + "' -> " + property.state);
				if (property.state == "Alert") {
					this.wait_for_device = null;
					this.wait_for_property = null;
					this.wait_for_property_state = "Ok";
					this.failure(property.name + " reports alert");
				} else if (property.state == this.wait_for_property_state) {
					var delay = 0;
					// NOTE: this avoids a race condition with reseting the star selection process in imager and guider agents !!!
					if (property.device == this.devices[MOUNT_AGENT] && property.state == "Ok" && (property.name == "AGENT_START_PROCESS" || property.name == "MOUNT_PARK" || property.name == "MOUNT_HOME")) {
						delay = 0.5;
					}
					this.wait_for_device = null;
					this.wait_for_property = null;
					this.wait_for_property_state = "Ok";
					this.ignore_failure = false;
					indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, delay);
				}
			} else if (this.capturing_batch && property.device == this.wait_for_device) {
				if (property.name == "AGENT_IMAGER_STATS") {
					var remaining_exposure = property.items.EXPOSURE;
					var frame = property.items.FRAME;
					this.exposure = this.sequence[this.index].exposure + frame * this.batch_exposure - remaining_exposure;
					indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, this.sequence_state = "Busy");
				}
			}
		}
	},

	on_enumerate_properties: function(property) {
		if (property.device == null || property.device == this.devices[SCRIPTING_AGENT]) {
			if (property.name == null || property.name == "SEQUENCE_NAME") {
				indigo_define_text_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_NAME", "Sequencer", "Sequence name", { NAME: this.name }, { NAME: { label: "Name" }}, "Ok", "RO");
			}
			if (property.name == null || property.name == "SEQUENCE_STATE") {
				indigo_define_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", "Sequencer", "State", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, { STEP: { label: "Executing step", format: "%g", min: -1, max: 1000000, step: 1 }, PROGRESS: { label: "Progress", format: "%g", min: 0, max: 1000000, step: 1 }, PROGRESS_TOTAL: { label: "Progress total", format: "%g", min: 0, max: 1000000, step: 1 }, EXPOSURE: { label: "Exposure time elapsed", format: "%g", min: 0, max: 1000000, step: 1 }, EXPOSURE_TOTAL: { label: "Exposure time total", format: "%g", min: 0, max: 1000000, step: 1 }}, this.sequence_state, "RO");
			}
			if (property.name == null || property.name == "SEQUENCE_FAILURE") {
				indigo_define_text_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_FAILURE", "Sequencer", "Failure", { MESSAGE: this.failure_message }, { MESSAGE: { label: "Reason" }}, "Ok", "RO");
			}
			if (property.name == null || property.name == "SEQUENCE_STEP_STATE") {
				indigo_define_light_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STEP_STATE", "Sequencer", "Step state", this.step_states, this.step_states_defs, "Ok");
			}
			if (property.name == null || property.name == "AGENT_ABORT_PROCESS") {
				indigo_define_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_ABORT_PROCESS", "Sequencer", "Abort sequence", { ABORT: false }, { ABORT: { label: "Abort" }}, this.abort_state, "RW", "ONE_OF_MANY");
			}
			if (property.name == null || property.name == "AGENT_PAUSE_PROCESS") {
				indigo_define_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", "Sequencer", "Pause sequence", { PAUSE_WAIT: this.paused }, { PAUSE_WAIT: { label: "Pause (before next operation)" }}, this.pause_state, "RW", "ONE_OF_MANY");
			}
			if (property.name == null || property.name == "SEQUENCE_RESET") {
				indigo_define_switch_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_RESET", "Sequencer", "Reset sequence", { RESET: false }, { RESET: { label: "Reset" }}, "Ok", "RW", "ONE_OF_MANY");
			}
			if (property.name == null || property.name == "SEQUENCER_OWNER") {
				var owner_items = indigo_sequencer_owner_items();
				indigo_sequencer_owner_published = JSON.stringify(owner_items);
				indigo_define_text_property(this.devices[SCRIPTING_AGENT], "SEQUENCER_OWNER", "Sequencer", "Owner", owner_items, { OWNER: { label: "Owner" }, IMAGER: { label: "Imager agent" }, MOUNT: { label: "Mount agent" }, GUIDER: { label: "Guider agent" }, SOLVER: { label: "Solver agent" }}, "Ok", "RO");
			}
			if (property.name == null || property.name == "SEQUENCER_RELEASE") {
				indigo_define_switch_property(this.devices[SCRIPTING_AGENT], "SEQUENCER_RELEASE", "Sequencer", "Release owner", { RELEASE: false }, { RELEASE: { label: "Release" }}, "Ok", "RW", "ONE_OF_MANY");
			}
			for (var i = 0; i < this.loop_level; i++) {
				if (property.name == null || property.name == "LOOP_" + i) {
					indigo_define_number_property(this.devices[SCRIPTING_AGENT], "LOOP_" + i, "Sequencer", "Loop " + i, { STEP: this.loop_step[i], COUNT: this.loop_count[i] }, { STEP: { label: "Loop at", format: "%g", min: 0, max: 10000, step: 1 }, COUNT: { label: "Iterations elapsed", format: "%g", min: 0, max: 10000, step: 1 }}, "Ok", "RO");
				}
			}
			if (property.name == null || property.name == "FLIPPER_STATE") {
				indigo_define_switch_property(indigo_flipper.devices[SCRIPTING_AGENT], "FLIPPER_STATE", "Sequencer", "Flipper state", { WAITING_FOR_TRANSIT: indigo_flipper.waiting_for_transit, WAITING_FOR_SLEW: indigo_flipper.waiting_for_slew, WAITING_FOR_SYNC_AND_CENTER: indigo_flipper.waiting_for_sync_and_center, WAITING_FOR_GUIDING: indigo_flipper.waiting_for_guiding, WAITING_FOR_SETTLE_DOWN: indigo_flipper.waiting_for_settle_down, RESUME_GUIDING: indigo_flipper.resume_guiding, USE_SOLVER: indigo_flipper.use_solver }, { WAITING_FOR_TRANSIT: { label: "Waiting for transit" }, WAITING_FOR_SLEW: { label: "Waiting for slew" }, WAITING_FOR_SYNC_AND_CENTER: { label: "Waiting for sync & center" }, WAITING_FOR_GUIDING: { label: "Waiting for guiding" }, WAITING_FOR_SETTLE_DOWN: { label: "Waiting for settle down" }, RESUME_GUIDING: { label: "Resume guiding" }, USE_SOLVER: { label: "Use solver" }}, indigo_flipper.state, "RO", "AnyOfMany");
			}
			if (property.name == null || property.name == "MERIDIAN_FLIP") {
				indigo_define_number_property(this.devices[SCRIPTING_AGENT], "MERIDIAN_FLIP", "Sequencer", "Meridian flip", indigo_meridian_flip_items(), { ENABLED: { label: "Enabled", format: "%g", min: 0, max: 1, step: 1 }, USE_SOLVER: { label: "Use solver (exposure s)", format: "%g", min: 0, max: 60, step: 0 }, OFFSET: { label: "Offset to meridian (h)", format: "%g", min: -2, max: 2, step: 0 }}, "Ok", "RO");
			}
		}
	},

	on_change_property: function(property) {
		if (property.device == this.devices[SCRIPTING_AGENT]) {
			if (property.name == "AGENT_ABORT_PROCESS") {
				if (this.sequence != null) {
					if (property.items.ABORT) {
						indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_ABORT_PROCESS", { ABORT: false }, this.abort_state = "Busy");
						indigo_set_timer(indigo_sequencer_abort_handler, 0);
					}
				} else {
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_ABORT_PROCESS", { ABORT: false }, this.abort_state = "Alert");
				}
			} else if (property.name == "AGENT_PAUSE_PROCESS") {
				if (this.sequence != null) {
					if (property.items.PAUSE_WAIT) {
						if (!this.paused) {
							if (this.capturing_batch) {
								indigo_change_switch_property(this.devices[IMAGER_AGENT], "AGENT_PAUSE_PROCESS", { "PAUSE_WAIT": true });
							}
							this.paused = true;
							indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_WAIT: true }, this.pause_state = "Busy");
							indigo_send_message("Sequence paused");
						}
					} else {
						if (this.paused) {
							if (this.capturing_batch) {
								indigo_change_switch_property(this.devices[IMAGER_AGENT], "AGENT_PAUSE_PROCESS", { "PAUSE_WAIT": false });
							}
							this.paused = false;
							indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_WAIT: false }, this.pause_state = "Ok");
							indigo_send_message("Sequence resumed");
						}
					}
				} else {
					this.paused = false;
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_WAIT: false }, this.pause_state = "Alert");
				}
			} else if (property.name == "SEQUENCE_RESET") {
				if (property.items.RESET) {
					this.step = -1;
					this.recovery_failure = "";
					this.update_failure("");
					indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step }, this.sequence_state = "Ok");
					this.paused = false;
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_WAIT: false }, this.pause_state = "Ok");
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_ABORT_PROCESS", { ABORT: false }, this.abort_state = "Ok");
					while (this.loop_level >= 0) {
						indigo_delete_property(this.devices[SCRIPTING_AGENT], "LOOP_" + this.loop_level--);
					}
					this.step_states = {};
					this.step_states_defs = {};
					indigo_redefine_light_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STEP_STATE", "Sequencer", "Step state", this.step_states, this.step_states_defs, "Ok");
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_RESET", { RESET: false }, "Ok");
				}
			} else if (property.name == "SEQUENCER_RELEASE") {
				if (property.items.RELEASE) {
					// a running sequence keeps its agents, the sequences started afterwards use the agents they ask for
					if (indigo_sequencer_owner != null) {
						var owner_name = indigo_sequencer_owner.name;
						indigo_sequencer_owner = null;
						indigo_sequencer_publish_owner();
						indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "SEQUENCER_RELEASE", { RELEASE: false }, "Ok");
						indigo_send_message("The sequencer was released from " + owner_name + " by hand");
					} else {
						indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "SEQUENCER_RELEASE", { RELEASE: false }, "Alert");
						indigo_send_message("The sequencer has no owner");
					}
				}
			}
		}
	},

	// returns true when the stored timer was cancelled; one which can't be cancelled is normally already firing, it does nothing when timer_generation changed, otherwise it still runs
	cancel_wait_timer: function() {
		if (this.wait_for_timer == null) {
			return false;
		}
		var timer = this.wait_for_timer;
		this.wait_for_timer = null;
		try {
			indigo_cancel_timer(timer);
			return true;
		} catch (error) {
			indigo_log("Timer " + timer + " can't be cancelled");
			return false;
		}
	},

	// the reason is given only by a failed meridian flip which aborts the sequence, an abort by AGENT_ABORT_PROCESS has none
	abort: function(reason) {
		// a failed meridian flip or a pending abort timer also gets here after the sequence has ended, its result is kept then
		var sequence_running = this.sequence != null;
		this.timer_generation++;
		this.flip_failure = null;
		this.wait_for_device = null;
		this.wait_for_property = null;
		this.wait_for_property_state = "Ok";
		this.altitude_poll = null;
		this.sequence = null;
		if (this.paused) {
			this.paused = false;
			indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_WAIT: false }, this.pause_state = "Ok");
		}
		for (var device in this.devices) {
			if (device == 0) {
				continue;
			}
			if (this.devices[device].startsWith("Guider Agent")) {
				var dev = indigo_devices[this.devices[device]];
				if (dev != null) {
					var property = dev.AGENT_START_PROCESS;
					if (property != null && property.items.GUIDING) {
						continue;
					}
					indigo_change_switch_property(this.devices[device], "AGENT_ABORT_PROCESS", { "ABORT": true });
				}
			} else if (device == SOLVER_AGENT) {
				indigo_change_switch_property(this.loaded_solver_agent(), "AGENT_PLATESOLVER_ABORT", { "ABORT": true });
			} else {
				indigo_change_switch_property(this.devices[device], "AGENT_ABORT_PROCESS", { "ABORT": true });
			}
		}
		this.cancel_wait_timer();
		if (sequence_running) {
			indigo_sequencer.update_step_state(indigo_sequencer.step, "Alert");
			this.update_failure(reason == undefined ? "" : reason);
			indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, this.sequence_state = "Alert", "Sequence aborted");
		}
		indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_ABORT_PROCESS", { ABORT: false }, this.abort_state = "Ok");
	},

	start: function(sequence, name, progress_total, exposure_total) {
		if (this.sequence != null) {
			indigo_send_message("Other sequence is executed");
		} else {
			this.index = -1;
			this.step = 0;
			this.progress = 0;
			this.progress_total = progress_total;
			this.exposure = 0;
			this.exposure_total = exposure_total;
			this.paused = false;
			this.capturing_batch = false;
			this.flip_failure = null;
			this.failure_handling = 0;
			this.skip_to_recovery_point = false;
			this.recovery_failure = "";
			this.ignore_failure = false;
			this.skip_to_resume_point = false;
			this.altitude_poll = null;
			indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_WAIT: false }, this.pause_state = "Ok");
			indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_ABORT_PROCESS", { ABORT: false }, this.abort_state = "Ok");
			this.update_failure("");
			indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, this.sequence_state = "Busy");
			this.name = name;
			indigo_update_text_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_NAME", { NAME: this.name }, "Ok");
			while (this.loop_level >= 0) {
				indigo_delete_property(this.devices[SCRIPTING_AGENT], "LOOP_" + this.loop_level--);
			}
			this.sequence = sequence;
			var last_step = -1;
			this.step_states = {};
			this.step_states_defs = {};
			for (var i = 0; i < sequence.length; i++) {
				var entry = sequence[i];
				if (entry.execute.startsWith("increment_loop(") || entry.execute.startsWith("exit_loop(")) {
					continue;
				}
				if (entry.step > last_step) {
					last_step = entry.step;
					var name = "" + last_step;
					this.step_states[name] = "Idle";
					this.step_states_defs[name] = { label: name }
				}
			}
			indigo_redefine_light_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STEP_STATE", "Sequencer", "Step state", this.step_states, this.step_states_defs, "Ok");
			indigo_send_message("Sequence started");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0.1);
		}
	},

	execute_next: function() {
		var nesting = 0;
		if (this.paused) {
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0.01);
		} else if (this.flip_failure != null && this.sequence != null) {
			this.failure(this.flip_failure);
		} else if (this.sequence != null) {
			var previous = this.sequence[this.index];
			var current = null;
			while (true) {
				current = this.sequence[++this.index];
				if (current == null) {
					break;
				}
				if (!this.skip_to_recovery_point && !this.skip_to_resume_point) {
					break;
				}
				if (this.skip_to_recovery_point && current.execute.startsWith("recovery_point(")) {
					break;
				}
				if (this.skip_to_resume_point && current.execute.startsWith("resume_point(")) {
					break;
				}
				if (current.execute == "enter_loop()") {
					nesting++;
				}
				if (current.execute == "exit_loop()") {
					nesting--;
					if (nesting <= 0) {
						indigo_delete_property(this.devices[SCRIPTING_AGENT], "LOOP_" + this.loop_level--);
						this.loop_count.pop();
						this.update_step_state(this.loop_step.pop(), this.skip_to_recovery_point ? "Alert" : "Ok");
					}
				}
				if (previous.step < current.step) {
					this.update_step_state(current.step, "Idle");
				}
			}
			if (current != null) {
				this.step = current.step;
				this.progress = current.progress;
				this.exposure = current.exposure;
				this.capturing_batch = false;
				indigo_log(current.execute);
				indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, this.sequence_state = "Busy");
				this.update_step_state(this.step, "Busy");
				try {
					eval("indigo_sequencer." + current.execute);
				} catch (error) {
					this.failure("Step failed: " + error);
				}
			} else {
				this.progress = this.progress_total;
				this.exposure = this.exposure_total;
				this.sequence = null;
				if (this.paused) {
					this.paused = false;
					indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_WAIT: false }, this.pause_state = "Ok");
				}
				if (this.skip_to_recovery_point) {
					this.update_failure(this.recovery_failure);
					indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, this.sequence_state = "Alert");
					indigo_send_message("Sequence failed, no recovery point found");
				} else if (this.skip_to_resume_point) {
					indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, this.sequence_state = "Ok");
					indigo_send_message("Sequence finished, no resume point found");
				} else {
					indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, this.sequence_state = "Ok");
					indigo_send_message("Sequence finished");
				}
			}
		}
	},

	enter_loop: function() {
		this.loop_level++;
		this.loop_count.push(0);
		this.loop_step.push(this.step);
		indigo_define_number_property(this.devices[SCRIPTING_AGENT], "LOOP_" + this.loop_level, "Sequencer", "Loop " + this.loop_level, { STEP: this.step, COUNT: this.loop_count[this.loop_level] }, { STEP: { label: "Loop at", format: "%g", min: 0, max: 10000, step: 1 }, COUNT: { label: "Iterations elapsed", format: "%g", min: 0, max: 10000, step: 1 }}, "Ok", "RO");
		indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0.1);
	},

	reset_loop_content: function() {
		var nesting = 0;
		for (var i = this.index + 1; i < this.sequence.length; i++) {
			var next = this.sequence[i];
			if (nesting == 0 && next.execute.startsWith("increment_loop(")) {
				break;
			} else if (next.execute == "enter_loop()") {
				nesting++;
			} else if (next.execute == "exit_loop()") {
				nesting--;
			}
			if (this.step_states_defs["" + next.step] != undefined) {
				this.step_states["" + next.step] = "Idle";
			}
		}
		indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
	},

	increment_loop: function(i) {
		indigo_update_number_property(this.devices[SCRIPTING_AGENT], "LOOP_" + this.loop_level, { COUNT: this.loop_count[this.loop_level] = i }, "Ok");
		indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0.1);
	},

	exit_loop: function() {
		indigo_delete_property(this.devices[SCRIPTING_AGENT], "LOOP_" + this.loop_level--);
		this.loop_count.pop();
		this.update_step_state(this.loop_step.pop(), "Ok");
		indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0.1);
	},

	set_verbose: function(value) {
		this.verbose = value;
		indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
	},

	recovery_point: function(index) {
		if (this.skip_to_recovery_point) {
			this.skip_to_recovery_point = false;
			this.recovery_failure = "";
			indigo_send_message("Recovered from failure at recovery point #" + index);
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
		} else {
			indigo_sequencer.update_step_state(indigo_sequencer.step, "Idle");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
		}
	},

	resume_point: function(index) {
		if (this.skip_to_resume_point) {
			this.skip_to_resume_point = false;
			indigo_send_message("Resumed from break at resume point #" + index);
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
		} else {
			indigo_sequencer.update_step_state(indigo_sequencer.step, "Idle");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
		}
	},

	// the current step is one of the task defaults prepend_defaults() put in front of the sequence
	defaults_step: function() {
		var current = this.sequence != null && this.index >= 0 ? this.sequence[this.index] : null;
		return current != null && current.defaults === true;
	},

	// a default step whose property or switch item the equipment does not have is skipped
	skip_defaults_step: function(what, device) {
		indigo_send_message("Defaults: " + what + " is not present on '" + device + "', skipped");
		indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
	},

	set_switch: function(device, property_name, item, value, state) {
		var peer = indigo_devices[device];
		var property = peer == null ? null : peer[property_name];

		var allow_busy_state = this.allow_busy_state;
		var allow_missing_property = this.allow_missing_property;
		var allow_same_value = this.allow_same_value;

		this.allow_busy_state = false;
		this.allow_missing_property = false;
		this.allow_same_value = false;

		if (property == null) {
			if (allow_missing_property) {
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
				return;
			}
			if (this.defaults_step()) {
				this.skip_defaults_step("'" + property_name + "'", device);
				return;
			}
			this.failure("Failed to set '" + property_name + "' on '" + device + "'");
			return;
		}
		if (property.state == "Busy") {
			if (!allow_busy_state) {
				this.failure("Failed to set '" + property.label + "', '" + device + "' is busy");
				return;
			}
		}
		var current_value = property.items[item];
		if (current_value == null) {
			var found = false;
			for (var name in property.item_defs) {
				if (property.item_defs[name].label === item) {
					item = name;
					current_value = property.items[item];
					found = true;
					break;
				}
			}
			if (!found) {
				if (this.defaults_step()) {
					this.skip_defaults_step("'" + item + "' of '" + property_name + "'", device);
					return;
				}
				this.failure("Failed to set non-existent option '" +item + "' for '" + device + " -> " + property.label + "'");
				return;
			}
		}
		if (current_value == value) {
			if (allow_same_value) {
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
			} else {
				this.warning("'" + device + " -> " + property.label + " -> " + property.item_defs[item].label + "' is already " + (value ? "selected" : "unselected"));
			}
			return;
		}
		var items = { };
		items[item] = value;
		this.wait_for_device = device;
		this.wait_for_property = this.wait_for_property == null ? property_name : this.wait_for_property;
		this.wait_for_property_state = state != null ? state : "Ok";
		indigo_change_switch_property(device, property_name, items);
	},

	select_switch: function(device, property, item, state) {
		this.set_switch(device, property, item, true, state);
	},

	deselect_switch: function(device, property, item, state) {
		this.set_switch(device, property, item, false, state);
	},

	change_texts: function(device, property_name, items) {
		var peer = indigo_devices[device];
		var property = peer == null ? null : peer[property_name];

		var allow_busy_state = this.allow_busy_state;
		var allow_missing_property = this.allow_missing_property;

		this.allow_busy_state = false;
		this.allow_missing_property = false;
		this.allow_same_value = false;

		if (property == null) {
			if (allow_missing_property) {
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
				return;
			}
			if (this.defaults_step()) {
				this.skip_defaults_step("'" + property_name + "'", device);
				return;
			}
			this.failure("There is no " + property_name + " on " + device);
			return;
		}
		if (property.state == "Busy") {
			if (!allow_busy_state) {
				this.failure("Failed to set '" + property.label + "', '" + device + "' is busy");
				return;
			}
		}
		var empty = true;
		for (var name in items) {
			if (items[name] == undefined) {
				delete items[name];
			} else {
				empty = false;
			}
		}
		if (empty) {
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
			return;
		}
		this.wait_for_device = device;
		this.wait_for_property = this.wait_for_property == null ? property_name : this.wait_for_property;
		indigo_change_text_property(device, property_name, items);
	},

	change_numbers: function(device, property_name, items) {
		var peer = indigo_devices[device];
		var property = peer == null ? null : peer[property_name];

		var allow_busy_state = this.allow_busy_state;
		var allow_missing_property = this.allow_missing_property;

		this.allow_busy_state = false;
		this.allow_missing_property = false;
		this.allow_same_value = false;

		if (property == null) {
			if (allow_missing_property) {
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
				return;
			}
			if (this.defaults_step()) {
				this.skip_defaults_step("'" + property_name + "'", device);
				return;
			}
			this.failure("There is no " + property_name + " on " + device);
			return;
		}
		if (property.state == "Busy") {
			if (!allow_busy_state) {
				this.failure("Failed to set '" + property.label + "', '" + device + "' is busy");
				return;
			}
		}
		var empty = true;
		for (var name in items) {
			if (items[name] == undefined) {
				delete items[name];
			} else {
				empty = false;
			}
		}
		if (empty) {
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
			return;
		}
		this.wait_for_device = device;
		this.wait_for_property = this.wait_for_property == null ? property_name : this.wait_for_property;
		indigo_change_number_property(device, property_name, items);
	},

	warning: function(message) {
		if (this.verbose) {
			indigo_send_message(message);
		}
		indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
	},

	// a failed meridian flip aborts the sequence under abort_on_failure(), with the flip failure as its reason, and the agents when no sequence runs, otherwise the step during which the flip ran fails
	flip_failed: function(message) {
		if (this.sequence == null || this.failure_handling == 0) {
			indigo_send_message(message);
			this.abort(message);
			return;
		}
		indigo_change_switch_property(this.devices[IMAGER_AGENT], "AGENT_ABORT_PROCESS", { ABORT: true });
		if (this.cancel_wait_timer()) {
			this.altitude_poll = null;
			this.failure(message);
		} else {
			// the step fails when it ends, e.g. when the imager aborted the capture paused by the flip, so that the next step starts with the imager stopped, or when its timer already firing runs
			this.flip_failure = message;
		}
	},

	failure: function(message) {
		if (this.flip_failure != null) {
			message = this.flip_failure;
			this.flip_failure = null;
		}
		// a failure of a default step says so, see prepend_defaults()
		if (this.defaults_step()) {
			message = "Defaults: " + message;
		}
		indigo_send_message(message);
		if (this.ignore_failure || this.failure_handling == 2) {
			this.ignore_failure = false;
			this.update_step_state(this.step, "Alert");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
		} else if (this.failure_handling == 1) {
			// the reason of the end when no recovery point follows
			this.skip_to_recovery_point = true;
			this.recovery_failure = message;
			this.update_step_state(this.step, "Alert");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
		} else {
			this.wait_for_device = null;
			this.wait_for_property = null;
			this.wait_for_property_state = "Ok";
			this.altitude_poll = null;
			this.sequence = null;
			this.timer_generation++;
			this.cancel_wait_timer();
			this.update_step_state(this.step, "Alert");
			if (this.paused) {
				this.paused = false;
				indigo_update_switch_property(this.devices[SCRIPTING_AGENT], "AGENT_PAUSE_PROCESS", { PAUSE_WAIT: false }, this.pause_state = "Ok");
			}
			this.update_failure(message);
			indigo_update_number_property(this.devices[SCRIPTING_AGENT], "SEQUENCE_STATE", { STEP: this.step, PROGRESS: this.progress, PROGRESS_TOTAL: this.progress_total, EXPOSURE: this.exposure, EXPOSURE_TOTAL: this.exposure_total }, this.sequence_state = "Alert", "Sequence failed");
		}
	},

	wait: function(delay, until) {
		var result = indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, delay);
		var utc = indigo_delay_to_utc(delay);
		if (result >= 0) {
			this.wait_for_timer = result;
			indigo_send_message("Suspended " + (until ? "until " + utc + " UTC" : "for " + delay + "s"));
		} else {
			this.failure("Can't schedule timer " + (until ? "at " + utc + " UTC" : "in " + delay + "s"));
		}
	},

	wait_until_utc: function(utc_time) {
		var delay = indigo_utc_to_delay(utc_time);
		if (delay <= 0) {
			indigo_send_message("Target time has passed");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			return;
		}
		this.wait(delay, true);
	},

	wait_until_time: function(target_time) {
		var delay = indigo_time_to_delay(target_time);
		if (delay <= 0) {
			indigo_send_message("Target time has passed");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			return;
		}
		this.wait(delay, true);
	},

	set_failure_handling: function(failure_handling) {
		this.failure_handling = failure_handling;
		indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
	},

	break_at: function(time) {
		if (indigo_time_to_delay(time) == 0) {
			this.skip_to_resume_point = true;
			indigo_send_message("Break executed");
			indigo_sequencer.update_step_state(indigo_sequencer.step, "Alert");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
		} else {
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
		}
	},

	break_at_ha: function(limit) {
		var agent = indigo_devices[this.devices[MOUNT_AGENT]];
		var should_break = false;
		if (agent != null) {
			var property = agent.AGENT_MOUNT_DISPLAY_COORDINATES_PROPERTY;
			if (property != null) {
				var ha = property.items.HA;
				// Normalize limit to 0..24 range (just in case).
				limit = (limit + 24) % 24;
				if (Math.abs(ha - limit) < 12) {
					// Bboth are on same side of meridian.
					// Larger value is ahead of the smaller one.
					should_break = ha > limit;
				} else {
					// One is east of meridian, one is west.
					// Smaller value is ahead of the larger one.
					should_break = ha < limit;
				}
				if (should_break) {
					this.skip_to_resume_point = true;
					indigo_send_message("Break executed: HA " + ha.toFixed(3) + " past limit " + limit.toFixed(3));
					indigo_sequencer.update_step_state(indigo_sequencer.step, "Alert");
					indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
				}
			}
		}
		if (!should_break) {
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
		}
	},

	get_site_coordinates: function() {
		var lat = 0, lon = 0;
		var mount_agent = indigo_devices[this.devices[MOUNT_AGENT]];
		if (mount_agent != null) {
			var geo = mount_agent.GEOGRAPHIC_COORDINATES;
			if (geo != null) {
				lat = geo.items.LATITUDE;
				lon = geo.items.LONGITUDE;
			}
		}
		return { lat: lat, lon: lon };
	},

	wait_until_solar_altitude_below: function(limit) {
		var site = this.get_site_coordinates();
		var lat = site.lat, lon = site.lon;
		var alt = indigo_solar_altitude(lat, lon);
		if (alt < limit) {
			indigo_send_message("Solar altitude " + alt.toFixed(1) + "° is already below " + limit + "°");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			return;
		}
		indigo_send_message("Waiting for solar altitude to drop below " + limit + "° (currently " + alt.toFixed(1) + "°)");
		this.altitude_poll = function() {
			var a = indigo_solar_altitude(lat, lon);
			if (a < limit) {
				indigo_sequencer.altitude_poll = null;
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			} else {
				indigo_send_message("Solar altitude " + a.toFixed(1) + "°, waiting for < " + limit + "°");
				indigo_sequencer.wait_for_timer = indigo_sequencer_set_step_timer(indigo_sequencer_altitude_poll_handler, 60);
			}
		};
		this.wait_for_timer = indigo_sequencer_set_step_timer(indigo_sequencer_altitude_poll_handler, 60);
	},

	wait_until_target_altitude_above: function(ra, dec, limit) {
		var site = this.get_site_coordinates();
		var lat = site.lat, lon = site.lon;
		var alt = indigo_target_altitude(ra, dec, lat, lon);
		if (alt > limit) {
			indigo_send_message("Target altitude " + alt.toFixed(1) + "° is already above " + limit + "°");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			return;
		}
		indigo_send_message("Waiting for target altitude to rise above " + limit + "° (currently " + alt.toFixed(1) + "°)");
		this.altitude_poll = function() {
			var a = indigo_target_altitude(ra, dec, lat, lon);
			if (a > limit) {
				indigo_sequencer.altitude_poll = null;
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			} else {
				indigo_send_message("Target altitude " + a.toFixed(1) + "°, waiting for > " + limit + "°");
				indigo_sequencer.wait_for_timer = indigo_sequencer_set_step_timer(indigo_sequencer_altitude_poll_handler, 60);
			}
		};
		this.wait_for_timer = indigo_sequencer_set_step_timer(indigo_sequencer_altitude_poll_handler, 60);
	},

	break_if_solar_altitude_above: function(limit) {
		var site = this.get_site_coordinates();
		var alt = indigo_solar_altitude(site.lat, site.lon);
		if (alt > limit) {
			this.skip_to_resume_point = true;
			indigo_send_message("Break executed: solar altitude " + alt.toFixed(1) + "° above " + limit + "°");
			indigo_sequencer.update_step_state(indigo_sequencer.step, "Alert");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
		} else {
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
		}
	},

	break_if_target_altitude_below: function(ra, dec, limit) {
		var site = this.get_site_coordinates();
		var alt = indigo_target_altitude(ra, dec, site.lat, site.lon);
		if (alt < limit) {
			this.skip_to_resume_point = true;
			indigo_send_message("Break executed: target altitude " + alt.toFixed(1) + "° below " + limit + "°");
			indigo_sequencer.update_step_state(indigo_sequencer.step, "Alert");
			indigo_sequencer_set_step_timer(indigo_sequencer_next_handler, 0);
		} else {
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
		}
	},

	evaluate: function(code) {
		eval(code);
		indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
	},

	send_message: function(message) {
		indigo_send_message(message);
		indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
	},

	load_config: function(name) {
		this.select_switch(this.devices[CONFIGURATION_AGENT], "AGENT_CONFIG_LOAD", name);
	},

	load_driver: function(name) {
		this.select_switch("Server", "DRIVERS", name);
	},

	unload_driver: function(name) {
		this.deselect_switch("Server", "DRIVERS", name);
	},

	// with an owner the agent is not changed, a different one is ignored with a warning; an automatic solver is compared with the one selected
	select_agent: function(index, role, agent) {
		var owner = indigo_sequencer_owner;
		if (owner == null) {
			this.devices[index] = agent;
		} else {
			var used = index == IMAGER_AGENT ? owner.imager : index == MOUNT_AGENT ? owner.mount : index == GUIDER_AGENT ? owner.guider : owner.solver != "" ? owner.solver : this.devices[SOLVER_AGENT];
			if (String(agent) != used) {
				indigo_send_message("Step select_" + role + "_agent('" + agent + "') ignored, '" + used + "' of " + owner.name + " is used");
			}
		}
		indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
	},

	select_imager_agent: function(agent) {
		this.select_agent(IMAGER_AGENT, "imager", agent);
	},

	select_mount_agent: function(agent) {
		this.select_agent(MOUNT_AGENT, "mount", agent);
	},

	select_guider_agent: function(agent) {
		this.select_agent(GUIDER_AGENT, "guider", agent);
	},

	select_solver_agent: function(agent) {
		this.select_agent(SOLVER_AGENT, "solver", agent);
	},

	// the solver agent selected by start() or select_solver_agent() is used while it is loaded, otherwise another loaded one is selected again
	loaded_solver_agent: function() {
		var agent = sequencer_loaded_solver_agent(this.devices[SOLVER_AGENT], this.devices[IMAGER_AGENT]);
		if (agent != null) {
			this.devices[SOLVER_AGENT] = agent;
			if (indigo_sequencer_owner != null) {
				indigo_sequencer_publish_owner(agent);
			}
		}
		return this.devices[SOLVER_AGENT];
	},

	select_device: function(agent, filter_property, device) {
		if (agent == undefined) {
			agent = "NONE";
		}
		this.select_switch(agent, filter_property, device);
	},

	select_imager_camera: function(camera) {
		this.select_device(this.devices[IMAGER_AGENT], "FILTER_CCD_LIST", camera);
	},

	select_filter_wheel: function(wheel) {
		this.select_device(this.devices[IMAGER_AGENT], "FILTER_WHEEL_LIST", wheel);
	},

	select_focuser: function(focuser) {
		this.select_device(this.devices[IMAGER_AGENT], "FILTER_FOCUSER_LIST", focuser);
	},

	select_rotator: function(rotator) {
		this.select_device(this.devices[MOUNT_AGENT], "FILTER_ROTATOR_LIST", rotator);
	},

	select_mount: function(mount) {
		this.select_device(this.devices[MOUNT_AGENT], "FILTER_MOUNT_LIST", mount);
	},

	select_dome: function(dome) {
		this.select_device(this.devices[MOUNT_AGENT], "FILTER_DOME_LIST", dome);
	},

	select_gps: function(gps) {
		this.select_device(this.devices[MOUNT_AGENT], "FILTER_GPS_LIST", gps);
	},

	select_guider_camera: function(camera) {
		this.select_device(this.devices[GUIDER_AGENT], "FILTER_CCD_LIST", camera);
	},

	select_guider: function(guider) {
		this.select_device(this.devices[GUIDER_AGENT], "FILTER_GUIDER_LIST", guider);
	},

	select_frame_type: function(type) {
		this.select_switch(this.devices[IMAGER_AGENT], "CCD_FRAME_TYPE", type);
	},

	select_image_format: function(format) {
		this.select_switch(this.devices[IMAGER_AGENT], "CCD_IMAGE_FORMAT", format);
	},

	set_frame: function(left, top, width, height) {
		this.change_numbers(this.devices[IMAGER_AGENT], "CCD_FRAME", { LEFT: left, TOP: top, WIDTH: width, HEIGHT: height });
	},

	reset_frame: function() {
		// values are adjusted to max values automatically
		this.change_numbers(this.devices[IMAGER_AGENT], "CCD_FRAME", { LEFT: 0, TOP: 0, WIDTH: 100000, HEIGHT: 100000 });
	},

	select_camera_mode: function(mode) {
		this.select_switch(this.devices[IMAGER_AGENT], "CCD_MODE", mode);
	},

	set_gain: function(value) {
		this.change_numbers(this.devices[IMAGER_AGENT], "CCD_GAIN", { GAIN: value });
	},

	set_offset: function(value) {
		this.change_numbers(this.devices[IMAGER_AGENT], "CCD_OFFSET", { OFFSET: value });
	},

	set_gamma: function(value) {
		this.change_numbers(this.devices[IMAGER_AGENT], "CCD_GAMMA", { GAMMA: value });
	},

	select_program: function(program) {
		this.select_switch(this.devices[IMAGER_AGENT], "DSLR_PROGRAM", program);
	},

	select_aperture: function(aperture) {
		this.select_switch(this.devices[IMAGER_AGENT], "DSLR_APERTURE", aperture);
	},

	select_shutter: function(shutter) {
		this.select_switch(this.devices[IMAGER_AGENT], "DSLR_SHUTTER", shutter);
	},

	select_iso: function(iso) {
		this.select_switch(this.devices[IMAGER_AGENT], "DSLR_ISO", iso);
	},

	select_cooler: function(name) {
		this.select_switch(this.devices[IMAGER_AGENT], "CCD_COOLER", name);
	},

	set_temperature: function(temperature) {
		this.allow_busy_state = true;
		this.change_numbers(this.devices[IMAGER_AGENT], "CCD_TEMPERATURE", { TEMPERATURE: temperature });
	},

	// a number is the solver exposure the flip sets before recentering, true keeps the solver's current exposure, which is published then (1 when no solver agent is loaded)
	set_use_solver: function(use_solver) {
		// the solver agents limit AGENT_PLATESOLVER_EXPOSURE.EXPOSURE to 0..60 s, the published and stored exposure is the one they use
		if (typeof use_solver === "number") {
			indigo_meridian_flip.solver_exposure = use_solver > 0 ? Math.min(60, use_solver) : 0;
			indigo_meridian_flip.use_solver = indigo_meridian_flip.solver_exposure;
		} else if (use_solver) {
			var agent = sequencer_loaded_solver_agent(this.devices[SOLVER_AGENT], this.devices[IMAGER_AGENT]);
			var exposure = agent != null ? indigo_devices[agent].AGENT_PLATESOLVER_EXPOSURE.items.EXPOSURE : 0;
			indigo_meridian_flip.solver_exposure = 0;
			indigo_meridian_flip.use_solver = exposure > 0 ? Math.min(60, exposure) : 1;
		} else {
			indigo_meridian_flip.solver_exposure = 0;
			indigo_meridian_flip.use_solver = 0;
		}
		indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
	},

	set_pause_after_transit: function(time) {
		// the Imager Agent limits AGENT_IMAGER_BATCH.PAUSE_AFTER_TRANSIT to -2..2 h, the published offset is the one it uses
		indigo_meridian_flip.offset = Math.min(2, Math.max(-2, time));
		this.change_numbers(this.devices[IMAGER_AGENT], "AGENT_IMAGER_BATCH", { PAUSE_AFTER_TRANSIT: time });
	},

	set_imager_dithering: function(skip_frames) {
		this.change_numbers(this.devices[IMAGER_AGENT], "AGENT_IMAGER_BATCH", { FRAMES_TO_SKIP_BEFORE_DITHER: skip_frames });
	},

	set_fits_header: function(keyword, value) {
		this.change_texts(this.devices[IMAGER_AGENT], "CCD_SET_FITS_HEADER", { "KEYWORD": keyword, "VALUE": value });
	},

	remove_fits_header: function(keyword) {
		this.change_texts(this.devices[IMAGER_AGENT], "CCD_REMOVE_FITS_HEADER", { "KEYWORD": keyword });
	},

	set_guider_dithering: function(amount, time_limit) {
		this.change_numbers(this.devices[GUIDER_AGENT], "AGENT_GUIDER_SETTINGS", { DITHERING_MAX_AMOUNT: amount, DITHERING_SETTLE_TIME_LIMIT: time_limit});
	},

	set_imager_feature: function(name, value) {
		this.set_switch(this.devices[IMAGER_AGENT], "AGENT_PROCESS_FEATURES", name, value);
	},

	// the last step of enable_meridian_flip() and disable_meridian_flip(), MERIDIAN_FLIP keeps the solver and the offset of the last enable_meridian_flip()
	set_meridian_flip: function(enabled) {
		indigo_meridian_flip.enabled = enabled;
		indigo_update_number_property(this.devices[SCRIPTING_AGENT], "MERIDIAN_FLIP", indigo_meridian_flip_items(), "Ok");
		this.set_imager_feature("PAUSE_AFTER_TRANSIT", enabled);
	},

	select_filter: function(filter) {
		this.select_switch(this.devices[IMAGER_AGENT], "AGENT_WHEEL_FILTER", filter);
	},

	// subdir sets SUBDIR; a camera without SUBDIR (an older driver) gets the folder appended to DIR instead, without expanding placeholders,
	// and a folder that is not relative (a leading separator, a drive letter, a '.' or '..' segment) fails the step as the driver refuses it
	set_local_mode: function(directory, prefix, object, subdir) {
		var agent = this.devices[IMAGER_AGENT];
		var property = indigo_devices[agent] == null ? null : indigo_devices[agent].CCD_LOCAL_MODE;
		if (directory != null && indigo_sequencer_owner != null && (property == null || !sequencer_same_directory(property.items.DIR, directory))) {
			indigo_send_message("Warning: the storage root is changed to '" + directory + "' while " + indigo_sequencer_owner.name + " controls the sequencer, frames saved there are not listed for download once it changes again, use set_subdirectory()");
		}
		if (subdir != null && property != null && property.items.SUBDIR === undefined) {
			if (/^[\/\\]|^[A-Za-z]:/.test(subdir) || subdir.split(/[\/\\]/).some(function(segment) { return segment == "." || segment == ".."; })) {
				this.failure("Subfolder '" + subdir + "' must be relative to the directory, without '.' or '..'");
				return;
			}
			var fallback = indigo_sequencer_subdir_fallback;
			var root = directory != null ? directory : (fallback != null && fallback.agent == agent && sequencer_same_directory(fallback.dir, property.items.DIR) ? fallback.root : property.items.DIR);
			directory = subdir == "" ? root : root + (/[\/\\]$/.test(root) ? "" : "/") + subdir + (/[\/\\]$/.test(subdir) ? "" : "/");
			indigo_sequencer_subdir_fallback = { agent: agent, root: root, dir: directory };
			indigo_send_message("Warning: " + agent + " has no subfolder setting, the storage root is changed to '" + directory + "' instead, frames saved there are not listed for download once it changes again");
			subdir = undefined;
		}
		this.change_texts(agent, "CCD_LOCAL_MODE", { DIR: directory, PREFIX: prefix, OBJECT: object, SUBDIR: subdir });
	},

	save_batch: function() {
		var agent = this.devices[IMAGER_AGENT];
		var property = indigo_devices[agent].AGENT_IMAGER_BATCH;
		if (property != null) {
			this.saved_batch = {};
			for (var name in property.items) {
				if (Object.prototype.hasOwnProperty.call(property.items, name)) {
					this.saved_batch[name] = property.items[name];
				}
			}
			indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
		} else {
			this.failure("Can't save batch");
		}
	},

	restore_batch: function() {
		this.change_numbers(this.devices[IMAGER_AGENT], "AGENT_IMAGER_BATCH", this.saved_batch);
	},

	set_upload_mode: function(mode) {
		this.allow_same_value = true;
		this.select_switch(this.devices[IMAGER_AGENT], "CCD_UPLOAD_MODE", mode);
	},

	set_batch: function(count, exposure) {
		this.batch_exposure = exposure;
		this.change_numbers(this.devices[IMAGER_AGENT], "AGENT_IMAGER_BATCH", { COUNT: count, EXPOSURE: exposure});
	},

	start_imager_process: function(name, state) {
		this.select_switch(this.devices[IMAGER_AGENT], "AGENT_START_PROCESS", name, state);
	},

	capture_batch: function() {
		this.capturing_batch = true;
		this.start_imager_process("EXPOSURE");
	},

	stop_preview: function() {
		var agent = this.devices[IMAGER_AGENT];
		var property = indigo_devices[agent].AGENT_START_PROCESS;
		if (property != null) {
			if (property.state == "Busy") {
				this.wait_for_property = "AGENT_START_PROCESS";
				this.select_switch(this.devices[IMAGER_AGENT], "AGENT_ABORT_PROCESS", "ABORT");
			} else {
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			}
		} else {
			this.failure("There is no AGENT_START_PROCESS on " + agent);
		}
	},

	set_focuser_mode: function(mode) {
		this.select_switch(this.devices[IMAGER_AGENT], "FOCUSER_MODE", mode);
	},

	focus: function(ignore_failure) {
		this.ignore_failure = ignore_failure;
		this.start_imager_process("FOCUSING");
	},

	set_coordinates: function(ra, dec) {
		this.change_numbers(this.devices[MOUNT_AGENT], "AGENT_MOUNT_EQUATORIAL_COORDINATES", { RA: ra, DEC: dec});
	},

	// the file name template only, a step of its own because the task defaults may set it but not the folders and the object name
	set_file_template: function(template) {
		this.set_local_mode(null, template, null);
	},

	start_mount_process: function(name) {
		this.select_switch(this.devices[MOUNT_AGENT], "AGENT_START_PROCESS", name);
	},

	set_track_rate: function(rate) {
		this.allow_same_value = true;
		this.select_switch(this.devices[MOUNT_AGENT], "MOUNT_TRACK_RATE", rate);
	},

	// a mount without the offset (the proxy is missing) accepts only a zero request, a mount without the DEC item only a zero DEC request
	set_track_rate_offset: function(ra, dec) {
		var agent = this.devices[MOUNT_AGENT];
		var peer = indigo_devices[agent];
		var property = peer == null ? null : peer.MOUNT_TRACK_RATE_OFFSET;
		if (property == null) {
			if (ra == 0 && dec == 0) {
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0.1);
			} else {
				this.failure("The mount does not support a track rate offset");
			}
			return;
		}
		var items = { RA: ra };
		if (property.items.DEC != undefined) {
			items.DEC = dec;
		} else if (dec != 0) {
			this.failure("The mount does not support a DEC rate offset");
			return;
		}
		this.change_numbers(agent, "MOUNT_TRACK_RATE_OFFSET", items);
	},

	// the DEC is the mount's current MOUNT_EQUATORIAL_COORDINATES.DEC, published by the mount itself and missing when no mount is selected
	set_object_motion: function(ra_rate, dec_rate, unit) {
		var seconds = { s: 1, min: 60, h: 3600 }[unit];
		if (seconds == undefined) {
			this.failure("Unknown object motion unit '" + unit + "', use 's', 'min' or 'h'");
			return;
		}
		var peer = indigo_devices[this.devices[MOUNT_AGENT]];
		var coordinates = peer == null ? null : peer.MOUNT_EQUATORIAL_COORDINATES;
		var dec = coordinates == null ? undefined : coordinates.items.DEC;
		if (dec == undefined) {
			this.failure("The mount coordinates are not available");
			return;
		}
		if (Math.abs(dec) > 89) {
			this.failure("The object motion can't be converted at DEC " + dec.toFixed(2) + ", closer than 1 degree to the pole");
			return;
		}
		this.set_track_rate_offset(ra_rate / Math.cos(dec * Math.PI / 180) / seconds, dec_rate / seconds);
	},

	set_dome_goto: function() {
		this.allow_same_value = true;
		this.allow_missing_property = true;
		this.select_switch(this.devices[MOUNT_AGENT], "DOME_ON_COORDINATES_SET", "GOTO");
	},

	dome_slew: function(az) {
		this.change_numbers(this.devices[MOUNT_AGENT], "DOME_HORIZONTAL_COORDINATES", { AZ: az });
	},

	set_mount_feature: function(name, value) {
		this.set_switch(this.devices[MOUNT_AGENT], "AGENT_PROCESS_FEATURES", name, value);
	},

	wait_for_gps: function() {
		var agent = this.devices[MOUNT_AGENT];
		var property = indigo_devices[agent].GPS_GEOGRAPHIC_COORDINATES;
		if (property != null) {
			if (property.state == "Busy") {
				indigo_send_message("Waiting for GPS");
				this.wait_for_device = agent;
				this.wait_for_property =  "GPS_GEOGRAPHIC_COORDINATES";
			} else {
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			}
		} else {
			this.failure("Can't wait for GPS");
		}
	},

	set_guider_exposure: function(exposure) {
		this.change_numbers(this.devices[GUIDER_AGENT], "AGENT_GUIDER_SETTINGS", { EXPOSURE: exposure });
	},

	set_guider_calibration_step: function(step) {
		this.change_numbers(this.devices[GUIDER_AGENT], "AGENT_GUIDER_SETTINGS", { STEP0: step });
	},

	start_guider_process: function(name, state) {
		this.select_switch(this.devices[GUIDER_AGENT], "AGENT_START_PROCESS", name, state);
	},

	start_guiding: function() {
		this.allow_busy_state = true;
		this.start_guider_process("GUIDING", "Busy");
	},

	stop_guiding: function() {
		var agent = this.devices[GUIDER_AGENT];
		var property = indigo_devices[agent].AGENT_START_PROCESS;
		if (property != null) {
			if (property.state == "Busy") {
				this.wait_for_property = "AGENT_START_PROCESS";
				this.select_switch(this.devices[GUIDER_AGENT], "AGENT_ABORT_PROCESS", "ABORT");
			} else {
				indigo_sequencer_set_step_timer(indigo_sequencer_next_ok_handler, 0);
			}
		} else {
			this.failure("There is no AGENT_START_PROCESS on " + agent);
		}
	},

	set_solver_exposure: function(exposure) {
		this.change_numbers(this.loaded_solver_agent(), "AGENT_PLATESOLVER_EXPOSURE", { EXPOSURE: exposure });
	},

	set_solver_filter: function(filter) {
		this.select_switch(this.loaded_solver_agent(), "AGENT_PLATESOLVER_FILTER", String(filter) === "0" ? "CURRENT" : filter);
	},

	set_solver_target: function(ra, dec) {
		this.change_numbers(this.loaded_solver_agent(), "AGENT_PLATESOLVER_GOTO_SETTINGS", { RA: ra, DEC: dec });
	},

	start_astrometry_process: function(name) {
		this.select_switch(this.loaded_solver_agent(), "AGENT_START_PROCESS", name);
	},

	set_rotator_goto: function() {
		this.allow_same_value = true;
		this.allow_missing_property = true;
		this.select_switch(this.devices[MOUNT_AGENT], "ROTATOR_ON_POSITION_SET", "GOTO");
	},

	set_rotator_angle: function(angle) {
		this.change_numbers(this.devices[MOUNT_AGENT], "ROTATOR_POSITION", { POSITION: angle });
	},

	set_focuser_goto: function() {
		this.allow_same_value = true;
		this.allow_missing_property = true;
		this.select_switch(this.devices[IMAGER_AGENT], "FOCUSER_ON_POSITION_SET", "GOTO");
	},

	set_focuser_position: function(position) {
		this.change_numbers( this.devices[IMAGER_AGENT], "FOCUSER_POSITION", { POSITION: position });
	}
};

// MARK: Timers callback functions

// the timer does nothing when the sequence which scheduled it was aborted or failed in the meantime, otherwise it would change the step state or advance the next sequence
function indigo_sequencer_set_step_timer(handler, delay) {
	var generation = indigo_sequencer.timer_generation;
	return indigo_set_timer(function() {
		if (generation == indigo_sequencer.timer_generation) {
			handler();
		}
	}, delay);
}

function indigo_sequencer_next_handler() {
	indigo_sequencer.wait_for_timer = null;
	indigo_sequencer.execute_next();
}

function indigo_sequencer_next_ok_handler() {
	indigo_sequencer.wait_for_timer = null;
	// the light of a default step stays Busy when the next item has its step, another default step or the first step of the sequence, see prepend_defaults()
	var next = indigo_sequencer.sequence != null ? indigo_sequencer.sequence[indigo_sequencer.index + 1] : null;
	if (!indigo_sequencer.defaults_step() || next == null || next.step != indigo_sequencer.step) {
		indigo_sequencer.update_step_state(indigo_sequencer.step, "Ok");
	}
	indigo_sequencer.execute_next();
}

function indigo_sequencer_abort_handler() {
	indigo_sequencer.abort();
}

function indigo_sequencer_altitude_poll_handler() {
	indigo_sequencer.wait_for_timer = null;
	if (indigo_sequencer.flip_failure != null) {
		indigo_sequencer.altitude_poll = null;
		indigo_sequencer.execute_next();
	} else if (indigo_sequencer.altitude_poll != null) {
		indigo_sequencer.altitude_poll();
	}
}

// MARK: Main code

if (indigo_flipper_enabled != null) {
	indigo_flipper = indigo_flipper_enabled;
}
if (indigo_sequencer_running != null) {
	indigo_sequencer = indigo_sequencer_running;
	indigo_send_message("Sequencer reloaded, the running sequence continues");
} else {
	if (indigo_event_handlers.indigo_sequencer == null) {
		indigo_send_message("Sequencer installed");
	}
	indigo_delete_property("Scripting Agent", "LOOP_0");
	indigo_delete_property("Scripting Agent", "LOOP_1");
	indigo_delete_property("Scripting Agent", "LOOP_2");
	indigo_delete_property("Scripting Agent", "LOOP_3");
	indigo_delete_property("Scripting Agent", "LOOP_4");
	indigo_delete_property("Scripting Agent", "LOOP_5");
	indigo_delete_property("Scripting Agent", "LOOP_6");
	indigo_delete_property("Scripting Agent", "LOOP_7");
	indigo_delete_property("Scripting Agent", "LOOP_8");
	indigo_delete_property("Scripting Agent", "LOOP_9");
}
// an idle sequencer replaced by the reload uses the agents of the owner
if (indigo_sequencer_owner != null && indigo_sequencer_running == null) {
	indigo_sequencer_apply_owner();
}
indigo_sequencer_running = null;
indigo_flipper_enabled = null;
indigo_event_handlers.indigo_sequencer = indigo_sequencer;
indigo_enumerate_properties();
