// Copyright (c) 2019-2026 CloudMakers, s. r. o.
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
// Sexagesimal buffer handling refactored by OpenAI Codex (2026).

// version history
// 2.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>
// 3.0 refactoring by Peter Polakovic <peter.polakovic@cloudmakers.eu>

/** INDIGO Guider agent
 \file indigo_agent_guider.c
 */

#define DRIVER_VERSION 0x0300004A
#define DRIVER_NAME	"indigo_agent_guider"

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>
#include <errno.h>
#include <limits.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#if defined(INDIGO_MACOS) || defined(INDIGO_LINUX)
#include <sys/time.h>
#endif

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_filter.h>
#include <indigo/indigo_ccd_driver.h>
#include <indigo/indigo_raw_utils.h>
#include <indigo/indigo_gp_guider.h>
#include <indigo/indigo_server_tcp.h>

#include "indigo_agent_guider.h"

#define PI (3.14159265358979)
#define PI2 (PI/2)

#define DONUTS_MIN_SNR (19.0)      /* Minimum SNR for donuts detection */

#define MIN_COS_DEC (0.017)       /* DEC = ~89 degrees */

#define SAFE_RADIUS_FACTOR (0.9)   /* factor to multiply SELECTION_RADIUS in which the star will not be lost */

#define GP_RETAIN_MODEL_PCT (40.0)     /* max worm rotation (% of period) to retain the Predictive PEC / Multi Kernel GP model on restart */

#define GUIDE_CYCLE_TIME_SMOOTHING (0.25)     /* how far a new sample pulls the estimate towards it: 0 = ignore it, 1 = jump to it */
#define GUIDE_CYCLE_TIME_OUTLIER_FACTOR (2.0) /* sample/estimate ratio beyond which a sample is rejected as a one-off stall */
#define GUIDE_CYCLE_TIME_MAX_REJECTS (3)      /* consecutive rejections after which the cadence is assumed to have really changed */

#define CALIBRATION_STEP_MIN (0.05)           /* shortest calibration step (s) */
#define CALIBRATION_STEP_MAX (2.0)            /* longest calibration step (s) */
#define CALIBRATION_STEP_DEFAULT (0.2)        /* first calibration pulse (s) when auto mode has no pixel scale to estimate it from */
#define CALIBRATION_GUIDE_RATE (0.5 * 15.041) /* guide rate assumed by the first calibration pulse estimate ("/s), 0.5x sidereal */
#define CALIBRATION_STEPS_FRACTION (0.4)      /* part of MAX_CALIBRATION_STEPS a calibration leg aims to take, 8 of the default 20 */
#define CALIBRATION_STEPS_FRACTION_MIN (0.25) /* fewest pulses, as part of MAX_CALIBRATION_STEPS, a step set for backlash clearing aims at */
#define CALIBRATION_FIT_MIN (0.2)             /* a step fits when a calibration leg takes this part of MAX_CALIBRATION_STEPS or more */
#define CALIBRATION_FIT_MAX (0.8)             /* ... and this part or less */
#define CALIBRATION_BACKLASH_MARGIN (1.2)     /* a step set for backlash clearing aims at this multiple of the drift per pulse it needs */
#define CALIBRATION_MIN_MEASURED_MOVE (0.2)   /* smallest move (px) of the measuring pulse the calibration step is set from */
#define CALIBRATION_PULSE_MARGIN (1.5)        /* a lengthened calibration pulse aims at this multiple of the move it missed */
#define CALIBRATION_PULSE_FACTOR_MIN (1.5)    /* smallest factor a calibration pulse is lengthened by */
#define CALIBRATION_PULSE_FACTOR_MAX (8.0)    /* largest factor a calibration pulse is lengthened by */

#define OUTPUT_GUIDER (1)                     /* the selected outputs of a process: guider only */
#define OUTPUT_AO (2)                         /* ... AO only */
#define OUTPUT_BOTH (3)                       /* ... guider and AO */

#define AO_MOVE_TIMEOUT (5.0)                 /* longest wait (s) for one AO_GUIDE_RA/DEC request */
#define AO_CENTER_TIMEOUT (20.0)              /* longest wait (s) for AO_RESET.CENTER; SX waits 15 s for its reply */
#define AO_TRAVEL_STEP_FRACTION (0.02)        /* travel search step as a part of the largest AO request, at least one quantum */
#define AO_TRAVEL_MAX_MOVES (1000)            /* most travel search moves in one direction */
#define AO_LIMIT_CONFIRMATIONS (2)            /* consecutive ALERT moves that establish a travel limit */
#define AO_TRAVEL_RETRIES (2)                 /* repeats of a suspect travel measurement */
#define AO_TRAVEL_ASYMMETRY (0.2)             /* opposite travels differing by more than this part of the larger, plus one step, are suspect */
#define AO_TRAVEL_REPEATABILITY (0.05)        /* a repeated travel agrees within one step plus this part of the first measurement */
#define AO_SAFE_RANGE_FRACTION (0.5)          /* part of the measured travel an AO calibration direction uses at most */
#define AO_PROBE_FRACTION (0.03)              /* first probe of an AO calibration direction, part of its travel, at least one quantum */
#define AO_PROBE_GROWTH (4.0)                 /* factor a probe that moves the star too little is enlarged by */
#define AO_PROBE_MIN_MOVE (1.5)               /* star shift (px) a probe must reach to estimate the response */
#define AO_STEP_SELECTION_FRACTION (0.5)      /* largest star shift of one AO calibration step, part of the selection radius */
#define AO_LINEARITY_ABS (0.5)                /* linearity tolerance (px), fixed part */
#define AO_LINEARITY_REL (0.1)                /* linearity tolerance, part of the displacement at the last calibration point */
#define AO_AXIS_ANGLE_TOLERANCE (10.0)        /* maximum deviation (degrees) from perpendicular measured AO axes */
#define AO_AGREEMENT_REL (0.2)                /* allowed difference of the per unit responses of opposite AO directions */
#define AO_MIN_CALIBRATION_MOVE (1.0)         /* smallest displacement (px) at the last calibration point */
#define AO_BUMP_RELEASE_FRACTION (0.5)        /* mount offload stops when the smoothed travel used falls to this part of AO_BUMP_THRESHOLD */
#define AO_BUMP_SMOOTHING (0.2)               /* weight of the newest AO position in the smoothed one that decides and sizes the mount offload */
#define AO_BUMP_URGENT (90.0)                 /* travel used (%) at which the mount offload starts at once from the actual AO position */
#define AO_BUMP_STALLED_PULSES (3)            /* consecutive completed offload pulses without a fall of the travel used that show the offload does not keep up */
#define AO_ABS_TOLERANCE (1e-6)               /* AO units by which a rounded absolute target may pass its item limit and still be sent, clamped */
#define BUMP_TIMEOUT_MARGIN (10.0)            /* time (s) a mount offload pulse may take beyond its duration */

#define DEVICE_PRIVATE_DATA										((guider_agent_private_data *)device->private_data)
#define CLIENT_PRIVATE_DATA										((guider_agent_private_data *)FILTER_CLIENT_CONTEXT->device->private_data)

#define AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY	(DEVICE_PRIVATE_DATA->agent_guider_correction_mode_ra_property)
#define AGENT_GUIDER_CORRECTION_MODE_RA_PI_ITEM		(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->items+0)
#define AGENT_GUIDER_CORRECTION_MODE_RA_HYSTERESIS_ITEM	(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->items+1)
#define AGENT_GUIDER_CORRECTION_MODE_RA_LINEAR_TREND_ITEM	(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->items+2)
#define AGENT_GUIDER_CORRECTION_MODE_RA_PPEC_ITEM	(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->items+3)
#define AGENT_GUIDER_CORRECTION_MODE_RA_MKGP_ITEM	(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->items+4)

#define AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY	(DEVICE_PRIVATE_DATA->agent_guider_correction_mode_dec_property)
#define AGENT_GUIDER_CORRECTION_MODE_DEC_PI_ITEM		(AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY->items+0)
#define AGENT_GUIDER_CORRECTION_MODE_DEC_HYSTERESIS_ITEM	(AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY->items+1)
#define AGENT_GUIDER_CORRECTION_MODE_DEC_LINEAR_TREND_ITEM	(AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY->items+2)
#define AGENT_GUIDER_CORRECTION_MODE_DEC_RESIST_SWITCH_ITEM	(AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY->items+3)

#define AGENT_GUIDER_DETECTION_MODE_PROPERTY	(DEVICE_PRIVATE_DATA->agent_guider_detection_mode_property)
#define AGENT_GUIDER_DETECTION_SELECTION_ITEM 	(AGENT_GUIDER_DETECTION_MODE_PROPERTY->items+0)
#define AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM 	(AGENT_GUIDER_DETECTION_MODE_PROPERTY->items+1)
#define AGENT_GUIDER_DETECTION_DONUTS_ITEM  		(AGENT_GUIDER_DETECTION_MODE_PROPERTY->items+2)
#define AGENT_GUIDER_DETECTION_CENTROID_ITEM  	(AGENT_GUIDER_DETECTION_MODE_PROPERTY->items+3)

#define AGENT_GUIDER_DEC_MODE_PROPERTY				(DEVICE_PRIVATE_DATA->agent_guider_dec_mode_property)
#define AGENT_GUIDER_DEC_MODE_BOTH_ITEM    		(AGENT_GUIDER_DEC_MODE_PROPERTY->items+0)
#define AGENT_GUIDER_DEC_MODE_NORTH_ITEM    	(AGENT_GUIDER_DEC_MODE_PROPERTY->items+1)
#define AGENT_GUIDER_DEC_MODE_SOUTH_ITEM    	(AGENT_GUIDER_DEC_MODE_PROPERTY->items+2)
#define AGENT_GUIDER_DEC_MODE_NONE_ITEM    		(AGENT_GUIDER_DEC_MODE_PROPERTY->items+3)

#define AGENT_GUIDER_OUTPUT_PROPERTY					(DEVICE_PRIVATE_DATA->agent_guider_output_property)
#define AGENT_GUIDER_OUTPUT_GUIDER_ITEM				(AGENT_GUIDER_OUTPUT_PROPERTY->items+0)
#define AGENT_GUIDER_OUTPUT_AO_ITEM						(AGENT_GUIDER_OUTPUT_PROPERTY->items+1)
#define AGENT_GUIDER_OUTPUT_BOTH_ITEM					(AGENT_GUIDER_OUTPUT_PROPERTY->items+2)

#define AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY	(DEVICE_PRIVATE_DATA->agent_guider_apply_dec_backlash_property)
#define AGENT_GUIDER_APPLY_DEC_BACKLASH_DISABLED_ITEM    		(AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY->items+0)
#define AGENT_GUIDER_APPLY_DEC_BACKLASH_ENABLED_ITEM    		(AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY->items+1)

#define AGENT_START_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->agent_start_process_property)
#define AGENT_GUIDER_START_PREVIEW_1_ITEM  		(AGENT_START_PROCESS_PROPERTY->items+0)
#define AGENT_GUIDER_START_PREVIEW_ITEM  			(AGENT_START_PROCESS_PROPERTY->items+1)
#define AGENT_GUIDER_START_CALIBRATION_ITEM 	(AGENT_START_PROCESS_PROPERTY->items+2)
#define AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM 	(AGENT_START_PROCESS_PROPERTY->items+3)
#define AGENT_GUIDER_START_GUIDING_ITEM 			(AGENT_START_PROCESS_PROPERTY->items+4)
#define AGENT_GUIDER_CLEAR_SELECTION_ITEM 		(AGENT_START_PROCESS_PROPERTY->items+5)
#define AGENT_RESET_ITEM 											(AGENT_START_PROCESS_PROPERTY->items+6)
#define AGENT_GUIDER_START_CAPTURE_DARK_ITEM 	(AGENT_START_PROCESS_PROPERTY->items+7)
#define AGENT_GUIDER_START_CLEAR_DARK_ITEM 		(AGENT_START_PROCESS_PROPERTY->items+8)

#define AGENT_ABORT_PROCESS_PROPERTY					(DEVICE_PRIVATE_DATA->agent_abort_process_property)
#define AGENT_ABORT_PROCESS_ITEM      				(AGENT_ABORT_PROCESS_PROPERTY->items+0)

#define AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY       (DEVICE_PRIVATE_DATA->agent_mount_coordinates_property)
#define AGENT_GUIDER_MOUNT_COORDINATES_RA_ITEM        (AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY->items+0)
#define AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM       (AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY->items+1)
#define AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM       (AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY->items+2)

#define AGENT_GUIDER_SETTINGS_PROPERTY				(DEVICE_PRIVATE_DATA->agent_settings_property)
#define AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM   (AGENT_GUIDER_SETTINGS_PROPERTY->items+0)
#define AGENT_GUIDER_SETTINGS_DELAY_ITEM   		(AGENT_GUIDER_SETTINGS_PROPERTY->items+1)
#define AGENT_GUIDER_SETTINGS_STEP_ITEM       (AGENT_GUIDER_SETTINGS_PROPERTY->items+2)
#define AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM  	(AGENT_GUIDER_SETTINGS_PROPERTY->items+3)
#define AGENT_GUIDER_SETTINGS_BL_DRIFT_ITEM  	(AGENT_GUIDER_SETTINGS_PROPERTY->items+4)
#define AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM  (AGENT_GUIDER_SETTINGS_PROPERTY->items+5)
#define AGENT_GUIDER_SETTINGS_CAL_DRIFT_ITEM  (AGENT_GUIDER_SETTINGS_PROPERTY->items+6)
#define AGENT_GUIDER_SETTINGS_ANGLE_ITEM      (AGENT_GUIDER_SETTINGS_PROPERTY->items+7)
#define AGENT_GUIDER_SETTINGS_SOP_ITEM        (AGENT_GUIDER_SETTINGS_PROPERTY->items+8)
#define AGENT_GUIDER_SETTINGS_BACKLASH_ITEM   (AGENT_GUIDER_SETTINGS_PROPERTY->items+9)
#define AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM   (AGENT_GUIDER_SETTINGS_PROPERTY->items+10)
#define AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM  (AGENT_GUIDER_SETTINGS_PROPERTY->items+11)
#define AGENT_GUIDER_SETTINGS_MIN_ERR_ITEM  	(AGENT_GUIDER_SETTINGS_PROPERTY->items+12)
#define AGENT_GUIDER_SETTINGS_MIN_PULSE_ITEM  (AGENT_GUIDER_SETTINGS_PROPERTY->items+13)
#define AGENT_GUIDER_SETTINGS_MAX_PULSE_ITEM  (AGENT_GUIDER_SETTINGS_PROPERTY->items+14)
#define AGENT_GUIDER_SETTINGS_AGG_RA_ITEM  		(AGENT_GUIDER_SETTINGS_PROPERTY->items+15)
#define AGENT_GUIDER_SETTINGS_AGG_DEC_ITEM  	(AGENT_GUIDER_SETTINGS_PROPERTY->items+16)
#define AGENT_GUIDER_SETTINGS_I_GAIN_RA_ITEM		(AGENT_GUIDER_SETTINGS_PROPERTY->items+17)
#define AGENT_GUIDER_SETTINGS_I_GAIN_DEC_ITEM  	(AGENT_GUIDER_SETTINGS_PROPERTY->items+18)
#define AGENT_GUIDER_SETTINGS_STACK_ITEM  		(AGENT_GUIDER_SETTINGS_PROPERTY->items+19)
#define AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+20)
#define AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_DEC_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+21)
#define AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_RA_ITEM		(AGENT_GUIDER_SETTINGS_PROPERTY->items+22)
#define AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_DEC_ITEM		(AGENT_GUIDER_SETTINGS_PROPERTY->items+23)
#define AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+24)
#define AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_DEC_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+25)
#define AGENT_GUIDER_SETTINGS_RESIST_SWITCH_AGG_DEC_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+26)
#define AGENT_GUIDER_SETTINGS_RESIST_SWITCH_FAST_THRSH_DEC_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+27)
#define AGENT_GUIDER_SETTINGS_DITHERING_AMOUNT_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+28)
#define AGENT_GUIDER_SETTINGS_DITHERING_TIME_LIMIT_ITEM 		(AGENT_GUIDER_SETTINGS_PROPERTY->items+29)
#define AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+30)
#define AGENT_GUIDER_SETTINGS_PPEC_REACTIVE_GAIN_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+31)
#define AGENT_GUIDER_SETTINGS_PPEC_PRED_GAIN_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+32)
#define AGENT_GUIDER_SETTINGS_PPEC_PERIOD_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+33)
#define AGENT_GUIDER_SETTINGS_PPEC_PERIOD_FIXED_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+34)
#define AGENT_GUIDER_SETTINGS_PPEC_RETAIN_MODEL_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+35)
#define AGENT_GUIDER_SETTINGS_MKGP_REACTIVE_GAIN_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+36)
#define AGENT_GUIDER_SETTINGS_MKGP_PRED_GAIN_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+37)
#define AGENT_GUIDER_SETTINGS_MKGP_PERIOD_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+38)
#define AGENT_GUIDER_SETTINGS_MKGP_PERIOD_FIXED_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+39)
#define AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+40)
#define AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_FIXED_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+41)
#define AGENT_GUIDER_SETTINGS_MKGP_RETAIN_MODEL_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+42)
#define AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+43)
#define AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+44)
#define AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+45)
#define AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+46)
#define AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+47)
#define AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+48)
#define AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+49)
#define AGENT_GUIDER_SETTINGS_AO_AGGRESSIVITY_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+50)
#define AGENT_GUIDER_SETTINGS_AO_MIN_ERROR_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+51)
#define AGENT_GUIDER_SETTINGS_AO_BUMP_THRESHOLD_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+52)
#define AGENT_GUIDER_SETTINGS_DARK_FRAMES_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+53)
#define AGENT_GUIDER_SETTINGS_STREAM_SKIP_FRAMES_ITEM	(AGENT_GUIDER_SETTINGS_PROPERTY->items+54)

#define AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM_NAME	"AO_ANGLE"
#define AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM_NAME	"AO_SCALE_RA"
#define AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM_NAME	"AO_SCALE_DEC"
#define AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM_NAME	"AO_TRAVEL_NORTH"
#define AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM_NAME	"AO_TRAVEL_SOUTH"
#define AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM_NAME	"AO_TRAVEL_EAST"
#define AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM_NAME	"AO_TRAVEL_WEST"
#define AGENT_GUIDER_SETTINGS_AO_AGGRESSIVITY_ITEM_NAME	"AO_AGGRESSIVITY"
#define AGENT_GUIDER_SETTINGS_AO_MIN_ERROR_ITEM_NAME	"AO_MIN_ERROR"
#define AGENT_GUIDER_SETTINGS_AO_BUMP_THRESHOLD_ITEM_NAME	"AO_BUMP_THRESHOLD"

#define AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY	(DEVICE_PRIVATE_DATA->agent_flip_reverses_dec_property)
#define AGENT_GUIDER_FLIP_REVERSES_DEC_ENABLED_ITEM		(AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY->items+0)
#define AGENT_GUIDER_FLIP_REVERSES_DEC_DISABLED_ITEM		(AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY->items+1)

#define MAX_STAR_COUNT												75
#define AGENT_GUIDER_STARS_PROPERTY						(DEVICE_PRIVATE_DATA->agent_stars_property)
#define AGENT_GUIDER_STARS_REFRESH_ITEM  			(AGENT_GUIDER_STARS_PROPERTY->items+0)

#define AGENT_GUIDER_SELECTION_PROPERTY							(DEVICE_PRIVATE_DATA->agent_selection_property)
#define AGENT_GUIDER_SELECTION_RADIUS_ITEM  				(AGENT_GUIDER_SELECTION_PROPERTY->items+0)
#define AGENT_GUIDER_SELECTION_SUBFRAME_ITEM				(AGENT_GUIDER_SELECTION_PROPERTY->items+1)
#define AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM		(AGENT_GUIDER_SELECTION_PROPERTY->items+2)
#define AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM		(AGENT_GUIDER_SELECTION_PROPERTY->items+3)
#define AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM			(AGENT_GUIDER_SELECTION_PROPERTY->items+4)
#define AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM		(AGENT_GUIDER_SELECTION_PROPERTY->items+5)
#define AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM	(AGENT_GUIDER_SELECTION_PROPERTY->items+6)
#define AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM		(AGENT_GUIDER_SELECTION_PROPERTY->items+7)
#define AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM			(AGENT_GUIDER_SELECTION_PROPERTY->items+8)
#define AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM		(AGENT_GUIDER_SELECTION_PROPERTY->items+9)
#define AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM	(AGENT_GUIDER_SELECTION_PROPERTY->items+10)
#define AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM 			(AGENT_GUIDER_SELECTION_PROPERTY->items+11)
#define AGENT_GUIDER_SELECTION_X_ITEM  							(AGENT_GUIDER_SELECTION_PROPERTY->items+12)
#define AGENT_GUIDER_SELECTION_Y_ITEM  							(AGENT_GUIDER_SELECTION_PROPERTY->items+13)

#define MAX_STACK															20

#define AGENT_GUIDER_STATS_PROPERTY						(DEVICE_PRIVATE_DATA->agent_stats_property)
#define AGENT_GUIDER_STATS_PHASE_ITEM      		(AGENT_GUIDER_STATS_PROPERTY->items+0)
#define AGENT_GUIDER_STATS_FRAME_ITEM      		(AGENT_GUIDER_STATS_PROPERTY->items+1)
#define AGENT_GUIDER_STATS_REFERENCE_X_ITEM		(AGENT_GUIDER_STATS_PROPERTY->items+2)
#define AGENT_GUIDER_STATS_REFERENCE_Y_ITEM		(AGENT_GUIDER_STATS_PROPERTY->items+3)
#define AGENT_GUIDER_STATS_DRIFT_X_ITEM      	(AGENT_GUIDER_STATS_PROPERTY->items+4)
#define AGENT_GUIDER_STATS_DRIFT_Y_ITEM      	(AGENT_GUIDER_STATS_PROPERTY->items+5)
#define AGENT_GUIDER_STATS_DRIFT_RA_ITEM      (AGENT_GUIDER_STATS_PROPERTY->items+6)
#define AGENT_GUIDER_STATS_DRIFT_DEC_ITEM     (AGENT_GUIDER_STATS_PROPERTY->items+7)
#define AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM      (AGENT_GUIDER_STATS_PROPERTY->items+8)
#define AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM     (AGENT_GUIDER_STATS_PROPERTY->items+9)
#define AGENT_GUIDER_STATS_CORR_RA_ITEM      	(AGENT_GUIDER_STATS_PROPERTY->items+10)
#define AGENT_GUIDER_STATS_CORR_DEC_ITEM      (AGENT_GUIDER_STATS_PROPERTY->items+11)
#define AGENT_GUIDER_STATS_RMSE_RA_ITEM      	(AGENT_GUIDER_STATS_PROPERTY->items+12)
#define AGENT_GUIDER_STATS_RMSE_DEC_ITEM      (AGENT_GUIDER_STATS_PROPERTY->items+13)
#define AGENT_GUIDER_STATS_RMSE_RA_S_ITEM      	(AGENT_GUIDER_STATS_PROPERTY->items+14)
#define AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM      (AGENT_GUIDER_STATS_PROPERTY->items+15)
#define AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM		(AGENT_GUIDER_STATS_PROPERTY->items+16)
#define AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM		(AGENT_GUIDER_STATS_PROPERTY->items+17)
#define AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM		(AGENT_GUIDER_STATS_PROPERTY->items+18)
#define AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM		(AGENT_GUIDER_STATS_PROPERTY->items+19)
#define AGENT_GUIDER_STATS_SNR_ITEM      			(AGENT_GUIDER_STATS_PROPERTY->items+20)
#define AGENT_GUIDER_STATS_DELAY_ITEM      		(AGENT_GUIDER_STATS_PROPERTY->items+21)
#define AGENT_GUIDER_STATS_DITHERING_ITEM			(AGENT_GUIDER_STATS_PROPERTY->items+22)
#define AGENT_GUIDER_STATS_PPEC_LEARNING_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+23)
#define AGENT_GUIDER_STATS_PPEC_PERIOD_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+24)
#define AGENT_GUIDER_STATS_MKGP_LEARNING_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+25)
#define AGENT_GUIDER_STATS_MKGP_PERIOD_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+26)
#define AGENT_GUIDER_STATS_MKGP_PERIOD2_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+27)
#define AGENT_GUIDER_STATS_MKGP_STRENGTH2_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+28)
#define AGENT_GUIDER_STATS_CORR_RESPONSE_RA_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+29)
#define AGENT_GUIDER_STATS_CORR_RESPONSE_DEC_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+30)
#define AGENT_GUIDER_STATS_AO_CORR_RA_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+31)
#define AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+32)
#define AGENT_GUIDER_STATS_AO_OFFSET_RA_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+33)
#define AGENT_GUIDER_STATS_AO_OFFSET_DEC_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+34)
#define AGENT_GUIDER_STATS_AO_TRAVEL_RA_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+35)
#define AGENT_GUIDER_STATS_AO_TRAVEL_DEC_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+36)
#define AGENT_GUIDER_STATS_SKIPPED_FRAMES_ITEM	(AGENT_GUIDER_STATS_PROPERTY->items+37)

#define AGENT_GUIDER_STATS_AO_CORR_RA_ITEM_NAME	"AO_CORR_RA"
#define AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM_NAME	"AO_CORR_DEC"
#define AGENT_GUIDER_STATS_AO_OFFSET_RA_ITEM_NAME	"AO_OFFSET_RA"
#define AGENT_GUIDER_STATS_AO_OFFSET_DEC_ITEM_NAME	"AO_OFFSET_DEC"
#define AGENT_GUIDER_STATS_AO_TRAVEL_RA_ITEM_NAME	"AO_TRAVEL_RA"
#define AGENT_GUIDER_STATS_AO_TRAVEL_DEC_ITEM_NAME	"AO_TRAVEL_DEC"

#define AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY			(DEVICE_PRIVATE_DATA->agent_dithering_strategy_property)
#define AGENT_GUIDER_DITHERING_STRATEGY_RANDOM_SPIRAL_ITEM	(AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY->items+0)
#define AGENT_GUIDER_DITHERING_STRATEGY_RANDOM_ITEM			(AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY->items+1)
#define AGENT_GUIDER_DITHERING_STRATEGY_SPIRAL_ITEM			(AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY->items+2)

#define AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY		(DEVICE_PRIVATE_DATA->agent_dithering_offsets_property)
#define AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM  		(AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY->items+0)
#define AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM  		(AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY->items+1)

#define AGENT_GUIDER_DITHER_PROPERTY				(DEVICE_PRIVATE_DATA->agent_dither_property)
#define AGENT_GUIDER_DITHER_TRIGGER_ITEM					(AGENT_GUIDER_DITHER_PROPERTY->items+0)
#define AGENT_GUIDER_DITHER_RESET_ITEM					(AGENT_GUIDER_DITHER_PROPERTY->items+1)

#define AGENT_GUIDER_RESET_PPEC_PROPERTY		(DEVICE_PRIVATE_DATA->agent_reset_ppec_property)
#define AGENT_GUIDER_RESET_PPEC_ITEM				(AGENT_GUIDER_RESET_PPEC_PROPERTY->items+0)

#define AGENT_GUIDER_RESET_MKGP_PROPERTY		(DEVICE_PRIVATE_DATA->agent_reset_mkgp_property)
#define AGENT_GUIDER_RESET_MKGP_ITEM				(AGENT_GUIDER_RESET_MKGP_PROPERTY->items+0)

#define AGENT_GUIDER_LOG_PROPERTY           (DEVICE_PRIVATE_DATA->agent_log_property)
#define AGENT_GUIDER_LOG_DIR_ITEM           (AGENT_GUIDER_LOG_PROPERTY->items+0)
#define AGENT_GUIDER_LOG_TEMPLATE_ITEM        (AGENT_GUIDER_LOG_PROPERTY->items+1)

#define AGENT_PROCESS_FEATURES_PROPERTY				(DEVICE_PRIVATE_DATA->agent_process_features_property)
#define AGENT_GUIDER_ENABLE_LOGGING_FEATURE_ITEM			(AGENT_PROCESS_FEATURES_PROPERTY->items+0)
#define AGENT_GUIDER_FAIL_ON_CALIBRATION_ERROR_ITEM		(AGENT_PROCESS_FEATURES_PROPERTY->items+1)
#define AGENT_GUIDER_RESET_ON_CALIBRATION_ERROR_ITEM	(AGENT_PROCESS_FEATURES_PROPERTY->items+2)
#define AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM				(AGENT_PROCESS_FEATURES_PROPERTY->items+3)
#define AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM		(AGENT_PROCESS_FEATURES_PROPERTY->items+4)
#define AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM			(AGENT_PROCESS_FEATURES_PROPERTY->items+5)
#define AGENT_GUIDER_RESET_ON_GUIDING_ERROR_WAIT_ALL_STARS_ITEM			(AGENT_PROCESS_FEATURES_PROPERTY->items+6)
#define AGENT_GUIDER_USE_INCLUDE_FOR_DONUTS_ITEM			(AGENT_PROCESS_FEATURES_PROPERTY->items+7)
#define AGENT_GUIDER_SUBTRACT_DARK_ITEM							(AGENT_PROCESS_FEATURES_PROPERTY->items+8)
#define AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM				(AGENT_PROCESS_FEATURES_PROPERTY->items+9)
#define AGENT_GUIDER_USE_STREAMING_ITEM							(AGENT_PROCESS_FEATURES_PROPERTY->items+10)

#define IS_DITHERING (AGENT_GUIDER_STATS_DITHERING_ITEM->number.value != 0)
#define NOT_DITHERING (AGENT_GUIDER_STATS_DITHERING_ITEM->number.value == 0)

#define BUSY_TIMEOUT 5
#define STREAM_FRAME_TIMEOUT 10               /* s beyond the exposure without a stream frame after which the stream is restarted once, then the capture fails */

#define DARK_DEFECT_SIGMA (5.0)                /* a master dark pixel above its median by this many robust standard deviations is a defect */
#define DARK_TEMPERATURE_TOLERANCE (2.0)       /* temperature difference (°C) from the master dark that is warned about */
#define DARK_FILE_MAGIC "INDIGODK"
#define DARK_FILE_VERSION 1
#define DARK_PRELOAD_PERIOD (0.5)              /* s between the checks whether the persisted master of new settings is to be loaded */

#define DIGEST_CONVERGE_ITERATIONS 3
#define GRID	32

#if defined(INDIGO_WINDOWS)
double drand48() {
	return (double)rand() / (RAND_MAX + 1.0);
}
#endif

/* master dark of one camera, exposure, binning and mode, see capture_dark_process() */
typedef struct {
	char camera[INDIGO_NAME_SIZE];
	char mode[INDIGO_NAME_SIZE];           /* selected CCD_MODE item, empty for a camera without CCD_MODE */
	double exposure;                       /* AGENT_GUIDER_SETTINGS.EXPOSURE it was captured with (s) */
	double temperature;                    /* CCD_TEMPERATURE at the capture, valid with has_temperature */
	bool has_temperature;
	int bin_x, bin_y;
	int width, height;                     /* full frame at bin_x x bin_y */
	unsigned signature;                    /* INDIGO_RAW_* of the frames */
	int frames;
	void *pixels;                          /* per-pixel median of the frames, NULL without a master */
	uint8_t *defects;                      /* per sample: above the median by DARK_DEFECT_SIGMA robust standard deviations */
	int defect_count;
	double median;                         /* median of all samples, the pedestal the subtraction keeps */
} guider_dark;

/* persisted master dark: this header followed by the pixels */
typedef struct {
	char magic[8];
	uint32_t version, width, height, signature, frames, bin_x, bin_y, has_temperature;
	double exposure, temperature;
	char camera[INDIGO_NAME_SIZE];
	char mode[INDIGO_NAME_SIZE];
} guider_dark_file_header;

/* learned RA model of one GP based correction mode */
typedef struct {
	indigo_gp_guider *model;
	bool reset_requested; /* user asked to clear the learned model; consumed by the guiding loop */
} guider_gp_state;

typedef struct {
	indigo_property *agent_guider_correction_mode_ra_property;
	indigo_property *agent_guider_correction_mode_dec_property;
	indigo_property *agent_guider_detection_mode_property;
	indigo_property *agent_guider_dec_mode_property;
	indigo_property *agent_guider_output_property;
	indigo_property *agent_guider_apply_dec_backlash_property;
	indigo_property *agent_start_process_property;
	indigo_property *agent_abort_process_property;
	indigo_property *agent_mount_coordinates_property;
	indigo_property *agent_settings_property;
	indigo_property *agent_flip_reverses_dec_property;
	indigo_property *agent_stars_property;
	indigo_property *agent_selection_property;
	indigo_property *agent_stats_property;
	indigo_property *agent_dithering_strategy_property;
	indigo_property *agent_dithering_offsets_property;
	indigo_property *agent_dither_property;
	indigo_property *agent_reset_ppec_property;
	indigo_property *agent_reset_mkgp_property;
	indigo_property *agent_log_property;
	indigo_property *agent_process_features_property;
	indigo_property_state guide_ra_state, guide_dec_state;
	double remaining_exposure_time;
	indigo_property_state exposure_state;
	int bin_x, bin_y;
	double frame[4];
	double saved_frame[4];
	double saved_include_region[4], saved_exclude_region[4];
	double saved_selection_x, saved_selection_y;
	bool autosubframing;
	indigo_star_detection stars[MAX_STAR_COUNT];
	indigo_frame_digest reference[INDIGO_MAX_MULTISTAR_COUNT + 1];
	double drift_x, drift_y, drift;
	double avg_drift_x, avg_drift_y;
	double hysteresis_prev_drift_ra, hysteresis_prev_drift_dec;
	indigo_linear_trend_history trend_ra, trend_dec;
	indigo_resist_switch_history resist_switch_dec;
	guider_gp_state ppec_ra, mkgp_ra; /* Predictive PEC and Multi Kernel GP each learn their own model */
	double rmse_ra_sum, rmse_dec_sum;
	double rmse_ra_s_sum, rmse_dec_s_sum;
	double rmse_ra_threshold, rmse_dec_threshold;
	double cos_dec;                                      /* cos of the mount declination, never below MIN_COS_DEC: guiding goes on when the mount passes 89 degrees */
	unsigned long rmse_count;
	double corr_resp_ra[INDIGO_CORR_RESPONSE_WINDOW];    /* ring buffer of RA residuals (px) for the correction-response and short-term RMSE estimates */
	double corr_resp_dec[INDIGO_CORR_RESPONSE_WINDOW];   /* ring buffer of Dec residuals (px) */
	double corr_resp_ra_s[INDIGO_CORR_RESPONSE_WINDOW];  /* ring buffer of RA residuals (arcsec) for the short-term RMSE estimate */
	double corr_resp_dec_s[INDIGO_CORR_RESPONSE_WINDOW]; /* ring buffer of Dec residuals (arcsec) */
	int corr_resp_count;                                 /* valid samples in the ring (<= INDIGO_CORR_RESPONSE_WINDOW) */
	int corr_resp_head;                                  /* index of the next write slot */
	double guide_cycle_time;                             /* smoothed measured duration of one guiding iteration (s), 0 until the first one completes */
	double guide_cycle_nominal;                          /* exposure + delay the estimate was seeded against, to detect a settings change */
	int guide_cycle_rejects;                             /* consecutive samples rejected as one-off stalls */
	void *last_image;                                    /* frame the worker analyses, only the worker replaces or frees it */
	long last_image_size;
	void *received_image;                                /* CCD_IMAGE copied by agent_update_property(), taken by capture_single_frame() */
	long received_image_size;
	char last_image_url[INDIGO_VALUE_SIZE];
	pthread_mutex_t last_image_mutex;
	int last_width;
	int last_height;
	int phase;
	double calibration_pulse; // backlash clearing and measuring pulse (s)
	double stack_x[MAX_STACK], stack_y[MAX_STACK];
	int stack_size;
	unsigned int dither_num;
	pthread_mutex_t mutex;
	indigo_uni_handle *log_file;
	char log_file_name[PATH_MAX];
	size_t log_dir_length;
	int stars_used_at_start;
	bool no_guiding_star;
	bool first_frame;
	bool has_camera;
	bool silence_warnings;
	bool preview_1_aborted;
	int outputs;                                         /* selected_outputs() of the running process, 0 when idle */
	indigo_property_state ao_ra_state, ao_dec_state, ao_reset_state; /* snooped like guide_ra_state */
	double ao_max_ra, ao_max_dec;                        /* item max of AO_GUIDE_RA/DEC, the largest single request */
	double ao_quantum_ra, ao_quantum_dec;                /* item step of AO_GUIDE_RA/DEC, 0 = fractional moves */
	bool ao_rel_ra, ao_rel_dec;                          /* AO_GUIDE_RA / AO_GUIDE_DEC of the selected AO are defined */
	bool ao_abs_ra, ao_abs_dec;                          /* AO_ABS_GUIDE_RA / AO_ABS_GUIDE_DEC of the selected AO are defined */
	bool ao_absolute;                                    /* AO driven with absolute targets, see ao_update_kind() */
	double ao_abs_west, ao_abs_east, ao_abs_north, ao_abs_south; /* item max of AO_ABS_GUIDE_*, the deflection range per direction */
	double ao_abs_quantum_ra, ao_abs_quantum_dec;        /* item step of AO_ABS_GUIDE_RA.WEST / AO_ABS_GUIDE_DEC.NORTH, 0 = fractional */
	double ao_deflection_ra, ao_deflection_dec;          /* deflection the absolute AO confirmed (+ = west/north), valid while ao_position_known */
	bool ao_position_known;                              /* false until a confirmed centre and after an unconfirmed move */
	double ao_offset_ra, ao_offset_dec;                  /* confirmed displacement from centre (AO units, + = west/north) */
	double ao_remainder_ra, ao_remainder_dec;            /* whole-step remainder carried between guiding cycles */
	bool ao_travel_exhausted;                            /* AO-only travel exhaustion reported for the current episode */
	bool bump_active, bump_ra, bump_dec, bumping;        /* mount offload pulse in flight / axes sent / hysteresis state */
	double ao_average_ra, ao_average_dec;                /* exponentially smoothed ao_offset_ra/dec, the AO position the mount offload follows */
	double bump_end, bump_deadline;                      /* earliest completion and timeout in indigo_monotonic_time() */
	double bump_prev_dec;                                /* last non-zero Dec mount pulse of guide_ao() including backlash (s), for the Dec backlash compensation */
	unsigned long ao_frames;                             /* frames guide_ao() processed, unlike AGENT_GUIDER_STATS_FRAME never reset by a star loss */
	unsigned long bump_next_frame;                       /* first ao_frames value a new offload pulse may use */
	bool bump_offload, bump_judge, bump_warned;          /* pulse in flight is an offload, not a dither move / completed offload pulse awaits its judgement / drift warning sent in this offload episode */
	double bump_start_used;                              /* actual travel used (%) when the offload pulse in flight was sent */
	int bump_stalled;                                    /* consecutive completed offload pulses after which the actual travel used did not fall */
	double ao_selection[2 * INDIGO_MAX_MULTISTAR_COUNT]; /* selection X/Y saved at the last centred AO calibration frame */
	bool restoring;                                      /* a configuration load is replaying a saved setting */
	bool instances_restoring;                            /* the pending update_instances() serves a replayed setting */
	guider_dark dark;                                    /* master dark and defect map of SUBTRACT_DARK / USE_DARK_DEFECT_MAP */
	bool dark_cover_requested;                           /* CAPTURE_DARK asked to cover a camera without a DARK frame type */
	char dark_cover_camera[INDIGO_NAME_SIZE];            /* camera that request was sent for */
	pthread_mutex_t dark_mutex;                          /* serialises loading and replacing the master, see dark_prepare() */
	guider_dark dark_attempt;                            /* settings the last load without force was tried for, no pixels */
	indigo_timer *dark_preload_timer;
	pthread_mutex_t stream_process_mutex;                /* held by a process that may stream until its stream is stopped, see stream_process() */
	pthread_mutex_t stream_control_mutex;                /* serialises starting and stopping the stream */
	pthread_mutex_t stream_mutex;                        /* guards the stream slot below, filled by stream_store_frame() */
	pthread_cond_t stream_cond;                          /* broadcast on every stream frame and CCD_STREAMING update */
	bool stream_active;                                  /* the agent started CCD_STREAMING and has not stopped it */
	int stream_state;                                    /* last CCD_STREAMING state, -1 = none since the stream was requested */
	void *stream_image;                                  /* latest stream frame not yet taken, NULL when taken */
	long stream_image_size;
	char stream_url[INDIGO_VALUE_SIZE];                  /* its URL, used for remote cameras that send no BLOB value */
	unsigned long stream_seq;                            /* stream frames received since attach */
	unsigned long stream_used_seq;                       /* last frame taken by stream_capture_frame() */
	double stream_gate_time;                             /* frames arriving before this indigo_monotonic_time() are stale, 0 = no gate */
	unsigned long stream_gate_seq;                       /* first frame that passed the gate, 0 = none yet */
	int stream_gate_skip;                                /* frames after stream_gate_seq that are skipped too */
	double stream_exposure, stream_frame[4];             /* geometry the stream was started with */
	int stream_bin_x, stream_bin_y;
	char stream_mode[INDIGO_NAME_SIZE];
	bool stream_limit_changed;                           /* CCD_STREAMING_SETTINGS.UPDATE_LIMIT set to 0 by the agent */
	double stream_saved_limit;
	bool stream_enabled;                                 /* USE_STREAMING as the running process read it at its start */
	bool stream_fallback;                                /* the camera has no CCD_STREAMING, the process uses single exposures */
	double stream_fp_ao_ra, stream_fp_ao_dec, stream_fp_dither_x, stream_fp_dither_y, stream_fp_bump_end; /* correction fingerprint, see stream_correction() */
	bool stream_fp_bump_active;
} guider_agent_private_data;

static char default_log_path[PATH_MAX] = { 0 };

/* Predictive PEC and Multi Kernel GP are the same controller - the second only
   adds a further periodic kernel - so dithering and session handling treat them
   alike. Each has its own settings, statistics, reset and learned model, so
   switching between them keeps what either one has learned. This returns the
   model of the selected RA correction mode, NULL unless it is one of them. */
static guider_gp_state *active_gp(indigo_device *device) {
	if (AGENT_GUIDER_CORRECTION_MODE_RA_MKGP_ITEM->sw.value) {
		return &DEVICE_PRIVATE_DATA->mkgp_ra;
	}
	if (AGENT_GUIDER_CORRECTION_MODE_RA_PPEC_ITEM->sw.value) {
		return &DEVICE_PRIVATE_DATA->ppec_ra;
	}
	return NULL;
}

/* Which outputs a process drives: OUTPUT_GUIDER, OUTPUT_AO or OUTPUT_BOTH, as AGENT_GUIDER_OUTPUT selects them. The device
   lists select only which devices are used. */
static int selected_outputs(indigo_device *device) {
	if (AGENT_GUIDER_OUTPUT_BOTH_ITEM->sw.value) {
		return OUTPUT_BOTH;
	}
	if (AGENT_GUIDER_OUTPUT_AO_ITEM->sw.value) {
		return OUTPUT_AO;
	}
	return OUTPUT_GUIDER;
}

/* Snapshot the outputs of a starting process. When a device they need is not selected and available the process does not
   start: AGENT_START_PROCESS ends in ALERT and no other output is used instead. */
static bool start_outputs(indigo_device *device) {
	DEVICE_PRIVATE_DATA->outputs = selected_outputs(device);
	const char *output = DEVICE_PRIVATE_DATA->outputs == OUTPUT_BOTH ? "Guider and AO" : DEVICE_PRIVATE_DATA->outputs == OUTPUT_AO ? "AO" : "Guider";
	const char *missing = NULL;
	if ((DEVICE_PRIVATE_DATA->outputs & OUTPUT_GUIDER) && !INDIGO_FILTER_GUIDER_SELECTED) {
		missing = "guider";
	} else if ((DEVICE_PRIVATE_DATA->outputs & OUTPUT_AO) && !INDIGO_FILTER_AO_SELECTED) {
		missing = "AO";
	}
	if (missing == NULL) {
		return true;
	}
	DEVICE_PRIVATE_DATA->outputs = 0;
	AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_GUIDING_ITEM->sw.value = false;
	AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "%s output selected but no %s device is available", output, missing);
	return false;
}

/* Clear the AO statistics wherever the other statistics are reset. */
static void reset_ao_stats(indigo_device *device) {
	AGENT_GUIDER_STATS_AO_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM->number.value = AGENT_GUIDER_STATS_AO_OFFSET_RA_ITEM->number.value = AGENT_GUIDER_STATS_AO_OFFSET_DEC_ITEM->number.value = AGENT_GUIDER_STATS_AO_TRAVEL_RA_ITEM->number.value = AGENT_GUIDER_STATS_AO_TRAVEL_DEC_ITEM->number.value = 0;
}

// -------------------------------------------------------------------------------- INDIGO agent common code

// Returns false when the configuration is locked by a load or another save and nothing was saved.
static bool save_config(indigo_device *device) {
	// A configuration load replays the saved files property by property, the common file first; saving its intermediate state
	// would overwrite the configuration file being loaded.
	if (DEVICE_PRIVATE_DATA->restoring) {
		return true;
	}
	if (pthread_mutex_trylock(&DEVICE_CONTEXT->config_mutex) == 0) {
		pthread_mutex_unlock(&DEVICE_CONTEXT->config_mutex);
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->mutex);
		indigo_save_property(device, NULL, AGENT_GUIDER_SETTINGS_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_DETECTION_MODE_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_DEC_MODE_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_OUTPUT_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY);
		indigo_save_property(device, NULL, ADDITIONAL_INSTANCES_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY);
		indigo_save_property(device, NULL, AGENT_GUIDER_LOG_PROPERTY);
		indigo_save_property(device, NULL, AGENT_PROCESS_FEATURES_PROPERTY);
		char *selection_property_items[] = { AGENT_GUIDER_SELECTION_RADIUS_ITEM_NAME, AGENT_GUIDER_SELECTION_SUBFRAME_ITEM_NAME, AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM_NAME, AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM_NAME };
		indigo_save_property_items(device, NULL, AGENT_GUIDER_SELECTION_PROPERTY, 4, (const char **)selection_property_items);
		bool saved = DEVICE_CONTEXT->property_save_file_handle != NULL;
		if (saved) {
			indigo_uni_close(&DEVICE_CONTEXT->property_save_file_handle);
			// With a saved file LOAD and REMOVE apply, a later CONFIG.LOAD reads the file only with them.
			if (CONFIG_PROPERTY->count != 3) {
				indigo_delete_property(device, CONFIG_PROPERTY, NULL);
				CONFIG_PROPERTY->count = 3;
				indigo_define_property(device, CONFIG_PROPERTY, NULL);
			}
		}
		// A running configuration load keeps CONFIG BUSY until it ends.
		if (CONFIG_PROPERTY->state != INDIGO_BUSY_STATE) {
			CONFIG_PROPERTY->state = saved ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
			CONFIG_SAVE_ITEM->sw.value = false;
			indigo_update_property(device, CONFIG_PROPERTY, NULL);
		}
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->mutex);
		return true;
	}
	return false;
}

static bool validate_related_agent(indigo_device *device, indigo_property *info_property, int mask) {
	if (!strncmp(info_property->device, "Imager Agent", 12)) {
		return true;
	}
	if (!strncmp(info_property->device, "Mount Agent", 11)) {
		return true;
	}
	return false;
}

// The log directory part of log_file_name, the prefix of the log's /files record.
static void log_prefix(indigo_device *device, char *prefix) {
	memcpy(prefix, DEVICE_PRIVATE_DATA->log_file_name, DEVICE_PRIVATE_DATA->log_dir_length);
	prefix[DEVICE_PRIVATE_DATA->log_dir_length] = 0;
}

static void close_log(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->log_file != NULL) {
		indigo_uni_close(&DEVICE_PRIVATE_DATA->log_file);
		char prefix[PATH_MAX];
		log_prefix(device, prefix);
		indigo_start_serving(prefix, DEVICE_PRIVATE_DATA->log_file_name + DEVICE_PRIVATE_DATA->log_dir_length);
	}
}

static void open_log(indigo_device *device) {
	close_log(device);
	time_t now = time(NULL);
	struct tm *local = localtime(&now);
	strncpy(DEVICE_PRIVATE_DATA->log_file_name, AGENT_GUIDER_LOG_DIR_ITEM->text.value, PATH_MAX);
	DEVICE_PRIVATE_DATA->log_file_name[PATH_MAX - 1] = 0;
	int len = (int)strlen(DEVICE_PRIVATE_DATA->log_file_name);
	DEVICE_PRIVATE_DATA->log_dir_length = len;
	strftime(DEVICE_PRIVATE_DATA->log_file_name + len, PATH_MAX - len, AGENT_GUIDER_LOG_TEMPLATE_ITEM->text.value, local);
	if (indigo_uni_is_readable(DEVICE_PRIVATE_DATA->log_file_name)) {
		char prefix[PATH_MAX];
		log_prefix(device, prefix);
		indigo_stop_serving(prefix, DEVICE_PRIVATE_DATA->log_file_name + len);
	}
	DEVICE_PRIVATE_DATA->log_file = indigo_uni_create_file(DEVICE_PRIVATE_DATA->log_file_name, INDIGO_LOG_TRACE);
	if (DEVICE_PRIVATE_DATA->log_file == NULL) {
		indigo_send_message(device, ALERT_PROPERTY, "Failed to create guiding log file");
	}
	indigo_server_remove_resource("/guiding");
	indigo_server_add_file_resource("/guiding", DEVICE_PRIVATE_DATA->log_file_name, "text/csv; charset=UTF-8");
}

static void get_log_timestamp(char *timestamp_str) {
	struct timeval tmnow;
	gettimeofday(&tmnow, NULL);
	strftime(timestamp_str, 32, "%Y-%m-%d %H:%M:%S", localtime((const time_t *)&tmnow.tv_sec));
	snprintf(timestamp_str + strlen(timestamp_str), 32 - strlen(timestamp_str), ".%03ld", (long)tmnow.tv_usec / 1000);
}

static void write_log_calibration(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->log_file != NULL) {
		indigo_uni_printf(
			DEVICE_PRIVATE_DATA->log_file,
			"Calibration: RA = %.4f px/s, Dec = %.4f px/s, Angle = %.3f deg\r\n",
			AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value,
			AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.value,
			AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.value
		);
	}
}

static void write_log_ao_calibration(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->log_file != NULL) {
		indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "AO Calibration: Angle = %.3f deg, RA = %.4f px/unit, Dec = %.4f px/unit, Travel N = %g, S = %g, E = %g, W = %g units\r\n", AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.value);
	}
}

static void write_log_header(indigo_device *device, const char *log_type) {
	char sexagesimal[128], sexagesimal2[128];
	if (DEVICE_PRIVATE_DATA->log_file != NULL) {
		char timestamp[32];
		get_log_timestamp(timestamp);
		indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "\r\n%s started at %s\r\n", log_type, timestamp);
		indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "Camera: '%s', Guider: '%s'\r\n", FILTER_DEVICE_CONTEXT->device_name[INDIGO_FILTER_CCD_INDEX], FILTER_DEVICE_CONTEXT->device_name[INDIGO_FILTER_GUIDER_INDEX]);
		if (DEVICE_PRIVATE_DATA->outputs & OUTPUT_AO) {
			indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "AO: '%s'\r\n", FILTER_DEVICE_CONTEXT->device_name[INDIGO_FILTER_AO_INDEX]);
		}

		indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "Mount Coordinates: RA = %s, Dec = %s\r\n", indigo_dtos_r(AGENT_GUIDER_MOUNT_COORDINATES_RA_ITEM->number.value, "%02d:%02d:%04.1f", sexagesimal, sizeof(sexagesimal)), indigo_dtos_r(AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.value, "%03d:%02d:%04.1f", sexagesimal2, sizeof(sexagesimal2)));

		const char *method = "";
		for (int i = 0; i < AGENT_GUIDER_DETECTION_MODE_PROPERTY->count; i++) {
			if (AGENT_GUIDER_DETECTION_MODE_PROPERTY->items[i].sw.value) {
				method = AGENT_GUIDER_DETECTION_MODE_PROPERTY->items[i].label;
				break;
			}
		}
		indigo_uni_printf(
			DEVICE_PRIVATE_DATA->log_file,
			"Method: '%s', Parameters: Radius = %d px, Star count = %d, Edge clipping = %d px\r\n",
			method,
			(int)round(AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value),
			(int)AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value,
			(int)AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM->number.value
		);

		indigo_uni_printf(
			DEVICE_PRIVATE_DATA->log_file,
			"Guider Settings: Exp = %.3f s, Delay = %.3f s, Min Error = %.3f px, Min Pulse = %.3f s, Max Pulse = %.3f s\r\n",
			AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.value,
			AGENT_GUIDER_SETTINGS_DELAY_ITEM->number.value,
			AGENT_GUIDER_SETTINGS_MIN_ERR_ITEM->number.value,
			AGENT_GUIDER_SETTINGS_MIN_PULSE_ITEM->number.value,
			AGENT_GUIDER_SETTINGS_MAX_PULSE_ITEM->number.value
		);
		if (DEVICE_PRIVATE_DATA->outputs & OUTPUT_AO) {
			indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "AO Settings: Aggr = %.1f %%, Min Error = %.3f px, Bump Threshold = %.0f %%\r\n", AGENT_GUIDER_SETTINGS_AO_AGGRESSIVITY_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_MIN_ERROR_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_BUMP_THRESHOLD_ITEM->number.value);
		}

		// For guiding the calibration is already known.
		// For calibration data will be known at the end end of the process.
		if (!strcasecmp(log_type, "Guiding")) {
			write_log_calibration(device);
			if (DEVICE_PRIVATE_DATA->outputs & OUTPUT_AO) {
				write_log_ao_calibration(device);
			}
		}

		if (!strcasecmp(log_type, "Guiding")) {
			if (AGENT_GUIDER_CORRECTION_MODE_RA_PI_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "RA Settings [%s]: Aggr = %.3f %%, I Gain = %.3f, PI Stack = %.0f\r\n", AGENT_GUIDER_CORRECTION_MODE_RA_PI_ITEM->label, AGENT_GUIDER_SETTINGS_AGG_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_I_GAIN_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value);
			} else if (AGENT_GUIDER_CORRECTION_MODE_RA_HYSTERESIS_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "RA Settings [%s]: Aggr = %.3f %%, Hysteresis = %.3f %%\r\n", AGENT_GUIDER_CORRECTION_MODE_RA_HYSTERESIS_ITEM->label, AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_RA_ITEM->number.value);
			} else if (AGENT_GUIDER_CORRECTION_MODE_RA_LINEAR_TREND_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "RA Settings [%s]: Aggr = %.3f %%\r\n", AGENT_GUIDER_CORRECTION_MODE_RA_LINEAR_TREND_ITEM->label, AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_RA_ITEM->number.value);
			} else if (AGENT_GUIDER_CORRECTION_MODE_RA_PPEC_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "RA Settings [%s]: Reactive Gain = %.3f %%, Predictive Gain = %.3f %%, Worm Period = %.3f s\r\n", AGENT_GUIDER_CORRECTION_MODE_RA_PPEC_ITEM->label, AGENT_GUIDER_SETTINGS_PPEC_REACTIVE_GAIN_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_PPEC_PRED_GAIN_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_PPEC_PERIOD_RA_ITEM->number.value);
			} else if (AGENT_GUIDER_CORRECTION_MODE_RA_MKGP_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "RA Settings [%s]: Reactive Gain = %.3f %%, Predictive Gain = %.3f %%, Worm Period = %.3f s, 2nd Stage Period = %.3f s\r\n", AGENT_GUIDER_CORRECTION_MODE_RA_MKGP_ITEM->label, AGENT_GUIDER_SETTINGS_MKGP_REACTIVE_GAIN_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_MKGP_PRED_GAIN_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_MKGP_PERIOD_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_RA_ITEM->number.value);
			} else {
				const char *ra_mode = "Unknown";
				for (int i = 0; i < AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->count; i++) {
					if (AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->items[i].sw.value) {
						ra_mode = AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->items[i].label;
						break;
					}
				}
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "RA Settings [%s]: Correction algorithm not logged\r\n", ra_mode);
			}

			if (AGENT_GUIDER_CORRECTION_MODE_DEC_PI_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "Dec Settings [%s]: Aggr = %.3f %%, I Gain = %.3f, PI Stack = %.0f\r\n", AGENT_GUIDER_CORRECTION_MODE_DEC_PI_ITEM->label, AGENT_GUIDER_SETTINGS_AGG_DEC_ITEM->number.value, AGENT_GUIDER_SETTINGS_I_GAIN_DEC_ITEM->number.value, AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value);
			} else if (AGENT_GUIDER_CORRECTION_MODE_DEC_HYSTERESIS_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "Dec Settings [%s]: Aggr = %.3f %%, Hysteresis = %.3f %%\r\n", AGENT_GUIDER_CORRECTION_MODE_DEC_HYSTERESIS_ITEM->label, AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_DEC_ITEM->number.value, AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_DEC_ITEM->number.value);
			} else if (AGENT_GUIDER_CORRECTION_MODE_DEC_LINEAR_TREND_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "Dec Settings [%s]: Aggr = %.3f %%\r\n", AGENT_GUIDER_CORRECTION_MODE_DEC_LINEAR_TREND_ITEM->label, AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_DEC_ITEM->number.value);
			} else if (AGENT_GUIDER_CORRECTION_MODE_DEC_RESIST_SWITCH_ITEM->sw.value) {
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "Dec Settings [%s]: Aggr = %.3f %%, Fast-switch Threshold = %.3f px\r\n", AGENT_GUIDER_CORRECTION_MODE_DEC_RESIST_SWITCH_ITEM->label, AGENT_GUIDER_SETTINGS_RESIST_SWITCH_AGG_DEC_ITEM->number.value, AGENT_GUIDER_SETTINGS_RESIST_SWITCH_FAST_THRSH_DEC_ITEM->number.value);
			} else {
				const char *dec_mode = "Unknown";
				for (int i = 0; i < AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY->count; i++) {
					if (AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY->items[i].sw.value) {
						dec_mode = AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY->items[i].label;
						break;
					}
				}
				indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "Dec Settings [%s]: Correction algorithm not logged\r\n", dec_mode);
			}
		}

		if (DEVICE_PRIVATE_DATA->outputs & OUTPUT_AO) {
			indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "\"Timestamp\",\"X Dif\",\"Y Dif\",\"RA Dif\",\"Dec Dif\",\"RA Dif(\"\")\",\"Dec Dif(\"\")\",\"RMSE RA\",\"RMSE Dec\",\"RMSE RA(\"\")\",\"RMSE Dec(\"\")\",\"RA Corr\",\"Dec Corr\",\"Dither\",\"AO RA Corr\",\"AO Dec Corr\",\"AO RA Offset\",\"AO Dec Offset\"\r\n");
		} else {
			indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "\"Timestamp\",\"X Dif\",\"Y Dif\",\"RA Dif\",\"Dec Dif\",\"RA Dif(\"\")\",\"Dec Dif(\"\")\",\"RMSE RA\",\"RMSE Dec\",\"RMSE RA(\"\")\",\"RMSE Dec(\"\")\",\"RA Corr\",\"Dec Corr\",\"Dither\"\r\n");
		}
	}
}

static void write_log_record(indigo_device *device) {
	/* frame <= 1 is the reference frame - all drift/correction values are still 0 */
	if (DEVICE_PRIVATE_DATA->log_file != NULL && AGENT_GUIDER_STATS_FRAME_ITEM->number.value > 1) {
		char timestamp[32];
		get_log_timestamp(timestamp);
		if (DEVICE_PRIVATE_DATA->outputs & OUTPUT_AO) {
			indigo_uni_printf(DEVICE_PRIVATE_DATA->log_file, "\"%s\",%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%.3f,%.3f,%.3f,%.3f\r\n", timestamp, AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value, AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value, AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value, AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value, AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value, AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value, AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value, AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value, AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value, AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value, AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value, AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value, AGENT_GUIDER_STATS_DITHERING_ITEM->number.value != 0 ? 1 : 0, AGENT_GUIDER_STATS_AO_CORR_RA_ITEM->number.value, AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM->number.value, AGENT_GUIDER_STATS_AO_OFFSET_RA_ITEM->number.value, AGENT_GUIDER_STATS_AO_OFFSET_DEC_ITEM->number.value);
			return;
		}
		indigo_uni_printf(
			DEVICE_PRIVATE_DATA->log_file,
			"\"%s\",%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d\r\n",
			timestamp,
			AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value,
			AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value,
			AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value,
			AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value,
			AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value,
			AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value,
			AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value,
			AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value,
			AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value,
			AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value,
			AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value,
			AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value,
			AGENT_GUIDER_STATS_DITHERING_ITEM->number.value != 0 ? 1 : 0
		);
	}
}

static void allow_abort_by_mount_agent(indigo_device *device, bool state) {
	char *related_agent_name = indigo_filter_first_related_agent(device, "Mount Agent");
	if (related_agent_name) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, related_agent_name, AGENT_ABORT_RELATED_PROCESS_PROPERTY_NAME, AGENT_ABORT_GUIDER_ITEM_NAME, state);
	}
}

static inline bool after_meridian_flip(indigo_device *device) {
	return (AGENT_GUIDER_SETTINGS_SOP_ITEM->number.value != 0 && AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.value != 0 && AGENT_GUIDER_SETTINGS_SOP_ITEM->number.value != AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.value);
}

static inline double get_rotation_angle(indigo_device *device) {
	double angle = AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.value;
	if (after_meridian_flip(device)) {
		angle += 180;
		if (angle > 180) {
			angle -= 360;
		}
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Calibration Rotation Angle = %.3f (SOP = %d), Current SOP = %d => Effective angle = %.3f", AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.value, (int)AGENT_GUIDER_SETTINGS_SOP_ITEM->number.value, (int)AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.value, angle);
	return angle;
}

static inline double get_dec_speed(indigo_device *device) {
	if (after_meridian_flip(device) && AGENT_GUIDER_FLIP_REVERSES_DEC_ENABLED_ITEM->sw.value) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Declination speed reversed");
		return -AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.value;
	}
	return AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.value;
}

static void random_dither_values(double amount, double *dither_x, double *dither_y) {
	*dither_x = fabs(amount) * (drand48() - 0.5);
	*dither_y = fabs(amount) * (drand48() - 0.5);
}

static void spiral_dither_values(unsigned int dither_number, double amount, bool randomize, double *dither_x, double *dither_y) {
	int dx = -1;
	int dy = -1;
	int dither_num = dither_number / 4;
	int corner_num = dither_number % 4;
	if (corner_num == 0) {
		dx = -1;
		dy = 1;
	} else if (corner_num == 1) {
		dx = 1;
		dy = 1;
	} else if (corner_num == 2) {
		dx = 1;
		dy = -1;
	} else {
		dx = -1;
		dy = -1;
	}
	int amount2 = (int)round(amount/2);
	if (amount2 == 0) {
		*dither_x = 0;
		*dither_y = 0;
	} else {
		*dither_x = (double)(dx * dither_num % amount2 + dx);
		*dither_y = (double)(dy * dither_num % amount2 + dy);
	}
	if (randomize) {
		*dither_x = *dither_x - dx * (drand48()/1.1);
		*dither_y = *dither_y - dy * (drand48()/1.1);
	}
}

static void do_dither(indigo_device *device) {
	// if not guiding clear state and return
	if ((int)AGENT_GUIDER_STATS_PHASE_ITEM->number.value != INDIGO_GUIDER_PHASE_GUIDING) {
		AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value = false;
		AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
		AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, NULL);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dither request ignored, not guiding");
		return;
	}
	if (DEVICE_PRIVATE_DATA->outputs == OUTPUT_AO) {
		AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value = false;
		AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
		AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, "Dithering needs a guider, it is not available with AO only");
		return;
	}
	AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
	AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_BUSY_STATE;
	indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, NULL);
	double x_value = 0;
	double y_value = 0;
	if (AGENT_GUIDER_DITHERING_STRATEGY_RANDOM_SPIRAL_ITEM->sw.value) {
		spiral_dither_values(DEVICE_PRIVATE_DATA->dither_num++, AGENT_GUIDER_SETTINGS_DITHERING_AMOUNT_ITEM->number.target * 2, true, &x_value, &y_value);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dithering RANDOMIZED_SPIRAL x_value = %.4f y_value = %.4f dither_num = %d", x_value, y_value, DEVICE_PRIVATE_DATA->dither_num - 1);
	} else if (AGENT_GUIDER_DITHERING_STRATEGY_SPIRAL_ITEM->sw.value) {
		spiral_dither_values(DEVICE_PRIVATE_DATA->dither_num++, AGENT_GUIDER_SETTINGS_DITHERING_AMOUNT_ITEM->number.target * 2, false, &x_value, &y_value);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dithering SPIRAL x_value = %.4f y_value = %.4f dither_num = %d", x_value, y_value, DEVICE_PRIVATE_DATA->dither_num - 1);
	} else {
		random_dither_values(AGENT_GUIDER_SETTINGS_DITHERING_AMOUNT_ITEM->number.target * 2, &x_value, &y_value);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dithering RANDOM x_value = %.4f y_value = %.4f", x_value, y_value);
	}
	static const char *names[] = { AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM_NAME, AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM_NAME };
	double item_values[] = { x_value, y_value };
	indigo_change_number_property(NULL, device->name, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY_NAME, 2, names, item_values);
	/* Tell the Predictive PEC / Multi Kernel GP model a dither was applied. Until
	   the dither settles it corrects proportionally only. */
	guider_gp_state *gp = active_gp(device);
	if (gp != NULL && gp->model != NULL) {
		double angle = -PI * get_rotation_angle(device) / 180;
		double dither_ra = x_value * cos(angle) + y_value * sin(angle);
		double ra_rate = AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value * DEVICE_PRIVATE_DATA->cos_dec;
		indigo_gp_guider_dithered(gp->model, dither_ra, ra_rate);
	}
	for (int i = 0; i < 15; i++) { // wait up to 3s to start dithering
		if (IS_DITHERING) {
			break;
		}
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_ALERT_STATE;
			AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value = false;
			AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
			indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, NULL);
			return;
		}
		indigo_usleep(200000);
	}
	if (IS_DITHERING) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dithering started");
		double time_limit = AGENT_GUIDER_SETTINGS_DITHERING_TIME_LIMIT_ITEM->number.value * 5;
		for (int i = 0; i < time_limit; i++) { // wait up to time limit to finish dithering
			if (NOT_DITHERING) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dithering finished");
				if (gp != NULL && gp->model != NULL) {
					indigo_gp_guider_dither_settle_done(gp->model, true);
				}
				break;
			}
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_ALERT_STATE;
				AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value = false;
				AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
				indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, NULL);
				return;
			}
			indigo_usleep(200000);
		}
		if (IS_DITHERING) {
			AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_ALERT_STATE;
			AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value = false;
			AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
			AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
			indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
			indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, NULL);
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "Dithering failed");
			indigo_send_message(device, BUSY_PROPERTY, "Dithering failed to settle down, maybe the timeout is too short");
			indigo_usleep(200000);
			return;
		}
	}
	AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_OK_STATE;
	AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value = false;
	AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
	indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, NULL);
	return;
}

/* A capture ends on an aborted process and, in the single frame preview a plate solver requests, on an
   exposure aborted through the agent, which it would otherwise take for a failed one and repeat */
static bool capture_aborted(indigo_device *device) {
	return AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE || DEVICE_PRIVATE_DATA->preview_1_aborted;
}

static bool capture_single_frame(indigo_device *device) {
	indigo_property_state state = INDIGO_ALERT_STATE;
	if (DEVICE_PRIVATE_DATA->last_image) {
		free (DEVICE_PRIVATE_DATA->last_image);
		DEVICE_PRIVATE_DATA->last_image = NULL;
		DEVICE_PRIVATE_DATA->last_image_size = 0;
	}
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->last_image_mutex);
	indigo_safe_free(DEVICE_PRIVATE_DATA->received_image);
	DEVICE_PRIVATE_DATA->received_image = NULL;
	DEVICE_PRIVATE_DATA->received_image_size = 0;
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
	for (int exposure_attempt = 0; exposure_attempt < 3; exposure_attempt++) {
		if (capture_aborted(device)) {
			return false;
		}
		indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_EXPOSURE_PROPERTY_NAME, CCD_EXPOSURE_ITEM_NAME, AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.target);
		for (int i = 0; i < BUSY_TIMEOUT * 1000 && (state = DEVICE_PRIVATE_DATA->exposure_state) != INDIGO_BUSY_STATE && !capture_aborted(device); i++)
			indigo_usleep(1000);
		if (capture_aborted(device)) {
			return false;
		}
		if (state != INDIGO_BUSY_STATE) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE didn't become busy in %d second(s)", BUSY_TIMEOUT);
			indigo_sleep(1);
			continue;
		}
		double remaining_exposure_time = DEVICE_PRIVATE_DATA->remaining_exposure_time;
		while ((state = DEVICE_PRIVATE_DATA->exposure_state) == INDIGO_BUSY_STATE) {
			if (capture_aborted(device)) {
				return false;
			}
			if (remaining_exposure_time > 1) {
				indigo_usleep(200000);
			} else {
				indigo_usleep(10000);
			}
		}
		if (capture_aborted(device)) {
			return false;
		}
		if (state != INDIGO_OK_STATE) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_EXPOSURE_PROPERTY didn't become OK");
			indigo_sleep(1);
			continue;
		}
		// the worker takes the received frame over, so a later CCD_IMAGE update cannot replace or free the frame it analyses
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->last_image_mutex);
		DEVICE_PRIVATE_DATA->last_image = DEVICE_PRIVATE_DATA->received_image;
		DEVICE_PRIVATE_DATA->last_image_size = DEVICE_PRIVATE_DATA->received_image_size;
		DEVICE_PRIVATE_DATA->received_image = NULL;
		DEVICE_PRIVATE_DATA->received_image_size = 0;
		if (DEVICE_PRIVATE_DATA->last_image == NULL) {
			if (!indigo_download_blob(DEVICE_PRIVATE_DATA->last_image_url, &DEVICE_PRIVATE_DATA->last_image, &DEVICE_PRIVATE_DATA->last_image_size, NULL)) {
				indigo_send_message(device, ALERT_PROPERTY, "Image download failed");
				pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
				return false;
			}
		}
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
		indigo_raw_header *header = (indigo_raw_header *)(DEVICE_PRIVATE_DATA->last_image);
		if (header == NULL || DEVICE_PRIVATE_DATA->last_image_size < (long)sizeof(indigo_raw_header)) {
			indigo_send_message(device, ALERT_PROPERTY, "Incomplete RAW image header");
			return false;
		}
		size_t bytes_per_pixel;
		switch (header->signature) {
			case INDIGO_RAW_MONO8: bytes_per_pixel = 1; break;
			case INDIGO_RAW_MONO16: bytes_per_pixel = 2; break;
			case INDIGO_RAW_RGB24: bytes_per_pixel = 3; break;
			case INDIGO_RAW_RGB48: bytes_per_pixel = 6; break;
			default:
				indigo_send_message(device, ALERT_PROPERTY, "RAW image not received");
				return false;
		}
		// Image analysis uses signed int dimensions/offsets; Bayer metadata uses an int length.
		// Bound both the pixels and the complete BLOB before multiplying or inspecting metadata.
		if (header->width == 0 || header->height == 0 || header->width > INT_MAX / bytes_per_pixel || header->height > INT_MAX / bytes_per_pixel / header->width || DEVICE_PRIVATE_DATA->last_image_size > INT_MAX) {
			indigo_send_message(device, ALERT_PROPERTY, "Invalid RAW image dimensions or size");
			return false;
		}
		size_t pixel_bytes = (size_t)header->width * header->height * bytes_per_pixel;
		if (pixel_bytes > (size_t)DEVICE_PRIVATE_DATA->last_image_size - sizeof(indigo_raw_header)) {
			indigo_send_message(device, ALERT_PROPERTY, "Incomplete RAW image pixels");
			return false;
		}
		DEVICE_PRIVATE_DATA->last_width = header->width;
		DEVICE_PRIVATE_DATA->last_height = header->height;
		/* This is potentially bayered image, if so we need to equalize the channels */
		if (indigo_is_bayered_image(header, DEVICE_PRIVATE_DATA->last_image_size)) {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Bayered image detected, equalizing channels");
			indigo_equalize_bayer_channels(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height);
		}
		return true;
	}
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "Exposure failed");
	return false;
}

// -------------------------------------------------------------------------------- Master dark and defect map

static int dark_sample_bytes(unsigned signature) {
	return signature == INDIGO_RAW_MONO8 || signature == INDIGO_RAW_RGB24 ? 1 : 2;
}

static int dark_channels(unsigned signature) {
	return signature == INDIGO_RAW_RGB24 || signature == INDIGO_RAW_RGB48 ? 3 : 1;
}

static size_t dark_samples(guider_dark *dark) {
	return (size_t)dark->width * dark->height * dark_channels(dark->signature);
}

static unsigned dark_sample(const void *pixels, int bytes, size_t index) {
	return bytes == 1 ? ((const uint8_t *)pixels)[index] : ((const uint16_t *)pixels)[index];
}

static void dark_set_sample(void *pixels, int bytes, size_t index, unsigned value) {
	if (bytes == 1) {
		((uint8_t *)pixels)[index] = (uint8_t)value;
	} else {
		((uint16_t *)pixels)[index] = (uint16_t)value;
	}
}

static void dark_free(guider_dark *dark) {
	indigo_safe_free(dark->pixels);
	indigo_safe_free(dark->defects);
	memset(dark, 0, sizeof(guider_dark));
}

/* A property of the selected camera as the filter caches it, NULL when the camera does not define it. */
static indigo_property *camera_property(indigo_device *device, const char *name) {
	if (!INDIGO_FILTER_CCD_SELECTED) {
		return NULL;
	}
	char *camera = FILTER_DEVICE_CONTEXT->device_name[INDIGO_FILTER_CCD_INDEX];
	for (int i = 0; i < INDIGO_FILTER_MAX_CACHED_PROPERTIES; i++) {
		indigo_property *property = FILTER_DEVICE_CONTEXT->device_property_cache[i];
		if (property != NULL && !strcmp(property->device, camera) && !strcmp(property->name, name)) {
			return property;
		}
	}
	return NULL;
}

static bool camera_number(indigo_device *device, const char *property_name, const char *item_name, double *value) {
	indigo_property *property = camera_property(device, property_name);
	indigo_item *item = property != NULL ? indigo_get_item(property, item_name) : NULL;
	if (item == NULL) {
		return false;
	}
	*value = item->number.value;
	return true;
}

/* The camera, exposure, binning, mode and temperature a master dark captured now would belong to; no pixels. */
static void dark_current_settings(indigo_device *device, guider_dark *settings) {
	memset(settings, 0, sizeof(guider_dark));
	INDIGO_COPY_NAME(settings->camera, FILTER_DEVICE_CONTEXT->device_name[INDIGO_FILTER_CCD_INDEX]);
	settings->exposure = AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.target;
	double bin;
	settings->bin_x = camera_number(device, CCD_BIN_PROPERTY_NAME, CCD_BIN_HORIZONTAL_ITEM_NAME, &bin) && bin >= 1 ? (int)bin : 1;
	settings->bin_y = camera_number(device, CCD_BIN_PROPERTY_NAME, CCD_BIN_VERTICAL_ITEM_NAME, &bin) && bin >= 1 ? (int)bin : 1;
	indigo_property *mode = camera_property(device, CCD_MODE_PROPERTY_NAME);
	for (int i = 0; mode != NULL && i < mode->count; i++) {
		if (mode->items[i].sw.value) {
			INDIGO_COPY_NAME(settings->mode, mode->items[i].name);
		}
	}
	settings->has_temperature = camera_number(device, CCD_TEMPERATURE_PROPERTY_NAME, CCD_TEMPERATURE_ITEM_NAME, &settings->temperature);
}

/* Explains in reason why a master does not belong to the current settings; false when it does. */
static bool dark_mismatch(guider_dark *dark, guider_dark *current, char *reason, size_t size) {
	if (strcmp(dark->camera, current->camera)) {
		snprintf(reason, size, "captured with %s, current camera %s", dark->camera, current->camera);
	} else if (dark->exposure != current->exposure) {
		snprintf(reason, size, "captured for exposure %g s, current %g s", dark->exposure, current->exposure);
	} else if (dark->bin_x != current->bin_x || dark->bin_y != current->bin_y) {
		snprintf(reason, size, "captured at binning %dx%d, current %dx%d", dark->bin_x, dark->bin_y, current->bin_x, current->bin_y);
	} else if (strcmp(dark->mode, current->mode)) {
		snprintf(reason, size, "captured in mode %s, current %s", *dark->mode ? dark->mode : "none", *current->mode ? current->mode : "none");
	} else {
		return false;
	}
	return true;
}

/* <config folder>/darks/<agent>__<camera>__<exposure ms>ms_<bin x>x<bin y>[_<mode>].dark, the folder with a trailing separator
   when name is NULL. Characters a file name may not contain on any platform become '_'. */
static void dark_file_name(indigo_device *device, guider_dark *settings, char *path, size_t size) {
	char name[PATH_MAX] = { 0 };
	if (settings != NULL) {
		int length = snprintf(name, sizeof(name), "%s__%s__%ldms_%dx%d", device->name, settings->camera, lround(settings->exposure * 1000), settings->bin_x, settings->bin_y);
		if (*settings->mode && length > 0 && length < (int)sizeof(name)) {
			snprintf(name + length, sizeof(name) - length, "_%s", settings->mode);
		}
		for (char *c = name; *c; c++) {
			if (strchr(" \\/:*?\"<>|", *c)) {
				*c = '_';
			}
		}
		strncat(name, ".dark", sizeof(name) - strlen(name) - 1);
	}
	snprintf(path, size, "%s%cdarks%c%s", indigo_uni_config_folder(), INDIGO_PATH_SEPATATOR, INDIGO_PATH_SEPATATOR, name);
}

/* k-th smallest of count values, which it reorders */
static unsigned dark_select(unsigned *values, int count, int k) {
	int left = 0, right = count - 1;
	while (left < right) {
		unsigned pivot = values[(left + right) / 2];
		int i = left, j = right;
		while (i <= j) {
			while (values[i] < pivot) {
				i++;
			}
			while (values[j] > pivot) {
				j--;
			}
			if (i <= j) {
				unsigned swap = values[i];
				values[i++] = values[j];
				values[j--] = swap;
			}
		}
		if (k <= j) {
			right = j;
		} else if (k >= i) {
			left = i;
		} else {
			break;
		}
	}
	return values[k];
}

/* median of count values, which it reorders */
static unsigned dark_median(unsigned *values, int count) {
	unsigned upper = dark_select(values, count, count / 2);
	if (count % 2) {
		return upper;
	}
	unsigned lower = values[0];
	for (int i = 1; i < count / 2; i++) {
		lower = values[i] > lower ? values[i] : lower;
	}
	return (lower + upper + 1) / 2;
}

static unsigned dark_histogram_median(const unsigned *histogram, int range, size_t count) {
	size_t sum = 0;
	for (int i = 0; i < range; i++) {
		sum += histogram[i];
		if (2 * sum >= count) {
			return i;
		}
	}
	return range - 1;
}

/* The median of the master, the pedestal kept by the subtraction, and the defect map: samples above the median by more than
   DARK_DEFECT_SIGMA robust standard deviations (1.4826 x median absolute deviation, at least 1 ADU). */
static void dark_analyse(guider_dark *dark) {
	size_t samples = dark_samples(dark);
	int bytes = dark_sample_bytes(dark->signature);
	int range = bytes == 1 ? 256 : 65536;
	unsigned *histogram = indigo_safe_malloc(range * sizeof(unsigned));
	for (size_t i = 0; i < samples; i++) {
		histogram[dark_sample(dark->pixels, bytes, i)]++;
	}
	unsigned median = dark_histogram_median(histogram, range, samples);
	memset(histogram, 0, range * sizeof(unsigned));
	for (size_t i = 0; i < samples; i++) {
		unsigned sample = dark_sample(dark->pixels, bytes, i);
		histogram[sample > median ? sample - median : median - sample]++;
	}
	double sigma = fmax(1, 1.4826 * dark_histogram_median(histogram, range, samples));
	free(histogram);
	double threshold = median + DARK_DEFECT_SIGMA * sigma;
	indigo_safe_free(dark->defects);
	dark->defects = indigo_safe_malloc(samples);
	dark->defect_count = 0;
	for (size_t i = 0; i < samples; i++) {
		if (dark_sample(dark->pixels, bytes, i) > threshold) {
			dark->defects[i] = 1;
			dark->defect_count++;
		}
	}
	dark->median = median;
}

/* Writes the master to its file through a temporary file, so a crash never leaves a truncated master. A failure is reported
   and the master stays in use until the agent stops. */
static void dark_save(indigo_device *device) {
	guider_dark *dark = &DEVICE_PRIVATE_DATA->dark;
	char folder[PATH_MAX], path[PATH_MAX], temporary[PATH_MAX + 8];
	dark_file_name(device, NULL, folder, sizeof(folder));
	dark_file_name(device, dark, path, sizeof(path));
	snprintf(temporary, sizeof(temporary), "%s.tmp", path);
	guider_dark_file_header header = { 0 };
	memcpy(header.magic, DARK_FILE_MAGIC, sizeof(header.magic));
	header.version = DARK_FILE_VERSION;
	header.width = dark->width;
	header.height = dark->height;
	header.signature = dark->signature;
	header.frames = dark->frames;
	header.bin_x = dark->bin_x;
	header.bin_y = dark->bin_y;
	header.has_temperature = dark->has_temperature;
	header.exposure = dark->exposure;
	header.temperature = dark->temperature;
	INDIGO_COPY_NAME(header.camera, dark->camera);
	INDIGO_COPY_NAME(header.mode, dark->mode);
	long size = (long)(dark_samples(dark) * dark_sample_bytes(dark->signature));
	bool result = false;
	if (indigo_uni_mkdir(folder)) {
		indigo_uni_handle *handle = indigo_uni_create_file(temporary, -INDIGO_LOG_TRACE);
		if (handle != NULL) {
			result = indigo_uni_write(handle, (const char *)&header, sizeof(header)) == sizeof(header) && indigo_uni_write(handle, dark->pixels, size) == size && indigo_uni_sync_file(handle);
			indigo_uni_close(&handle);
			result = result && indigo_uni_replace_file(temporary, path);
			if (!result) {
				indigo_uni_remove(temporary);
			}
		}
	}
	if (!result) {
		indigo_send_message(device, BUSY_PROPERTY, "Warning: dark frame not saved to %s, it is kept only until the agent stops", path);
	}
}

/* Loads the persisted master for the current settings, if there is one, in place of the master in memory. A file that is
   incomplete or does not belong to the settings it is named after is ignored with a warning. */
static void dark_load(indigo_device *device, guider_dark *current) {
	char path[PATH_MAX], mismatch[INDIGO_VALUE_SIZE];
	dark_file_name(device, current, path, sizeof(path));
	if (!indigo_uni_is_readable(path)) {
		return;
	}
	indigo_uni_handle *handle = indigo_uni_open_file(path, -INDIGO_LOG_TRACE);
	if (handle == NULL) {
		return;
	}
	guider_dark_file_header header = { 0 };
	guider_dark dark = { 0 };
	bool result = indigo_uni_read(handle, &header, sizeof(header)) == sizeof(header) && !memcmp(header.magic, DARK_FILE_MAGIC, sizeof(header.magic)) && header.version == DARK_FILE_VERSION;
	result = result && (header.signature == INDIGO_RAW_MONO8 || header.signature == INDIGO_RAW_MONO16 || header.signature == INDIGO_RAW_RGB24 || header.signature == INDIGO_RAW_RGB48) && header.width > 0 && header.height > 0 && header.width <= 0xFFFF && header.height <= 0xFFFF;
	if (result) {
		header.camera[INDIGO_NAME_SIZE - 1] = header.mode[INDIGO_NAME_SIZE - 1] = 0;
		INDIGO_COPY_NAME(dark.camera, header.camera);
		INDIGO_COPY_NAME(dark.mode, header.mode);
		dark.exposure = header.exposure;
		dark.temperature = header.temperature;
		dark.has_temperature = header.has_temperature != 0;
		dark.bin_x = header.bin_x;
		dark.bin_y = header.bin_y;
		dark.width = header.width;
		dark.height = header.height;
		dark.signature = header.signature;
		dark.frames = header.frames;
		result = !dark_mismatch(&dark, current, mismatch, sizeof(mismatch));
	}
	if (result) {
		long size = (long)(dark_samples(&dark) * dark_sample_bytes(dark.signature));
		dark.pixels = malloc(size);
		result = dark.pixels != NULL && indigo_uni_read(handle, dark.pixels, size) == size;
	}
	indigo_uni_close(&handle);
	if (!result) {
		dark_free(&dark);
		indigo_send_message(device, BUSY_PROPERTY, "Warning: dark frame file %s ignored, it is incomplete or belongs to other settings", path);
		return;
	}
	dark_analyse(&dark);
	dark_free(&DEVICE_PRIVATE_DATA->dark);
	DEVICE_PRIVATE_DATA->dark = dark;
}

/* Whether a process that analyses frames may start: with SUBTRACT_DARK or USE_DARK_DEFECT_MAP on there has to be a master in
   memory for the selected camera, the current exposure, binning, mode and pixel size, and the current frame has to lie inside
   it. Compares only, the master is loaded by dark_prepare(). A temperature difference only warns. Without a camera nothing is
   checked, the process fails as it always did. */
static bool dark_usable(indigo_device *device, char *reason, size_t size) {
	bool subtract = AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value;
	if ((!subtract && !AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value) || !INDIGO_FILTER_CCD_SELECTED) {
		return true;
	}
	const char *what = subtract ? "Dark frame" : "Dark defect map";
	guider_dark *dark = &DEVICE_PRIVATE_DATA->dark;
	guider_dark current;
	char mismatch[INDIGO_VALUE_SIZE];
	dark_current_settings(device, &current);
	if (dark->pixels == NULL) {
		snprintf(reason, size, "%s not usable: no dark frame captured with %s for exposure %g s, binning %dx%d", what, current.camera, current.exposure, current.bin_x, current.bin_y);
		return false;
	}
	if (dark_mismatch(dark, &current, mismatch, sizeof(mismatch))) {
		snprintf(reason, size, "%s not usable: %s", what, mismatch);
		return false;
	}
	double bits = 0, left = 0, top = 0, width = 0, height = 0;
	// BITS_PER_PIXEL counts all three samples of a colour pixel (24 or 48)
	int sample_bits = camera_number(device, CCD_FRAME_PROPERTY_NAME, CCD_FRAME_BITS_PER_PIXEL_ITEM_NAME, &bits) && bits > 0 ? (bits > 16 ? (int)bits / 3 : (int)bits) : 0;
	if (sample_bits > 0 && (sample_bits <= 8 ? 1 : 2) != dark_sample_bytes(dark->signature)) {
		snprintf(reason, size, "%s not usable: captured with %d bits per sample, current %d", what, 8 * dark_sample_bytes(dark->signature), sample_bits);
		return false;
	}
	camera_number(device, CCD_FRAME_PROPERTY_NAME, CCD_FRAME_LEFT_ITEM_NAME, &left);
	camera_number(device, CCD_FRAME_PROPERTY_NAME, CCD_FRAME_TOP_ITEM_NAME, &top);
	camera_number(device, CCD_FRAME_PROPERTY_NAME, CCD_FRAME_WIDTH_ITEM_NAME, &width);
	camera_number(device, CCD_FRAME_PROPERTY_NAME, CCD_FRAME_HEIGHT_ITEM_NAME, &height);
	if ((int)left / current.bin_x + (int)width / current.bin_x > dark->width || (int)top / current.bin_y + (int)height / current.bin_y > dark->height) {
		snprintf(reason, size, "%s not usable: the frame lies outside the %dx%d dark frame", what, dark->width, dark->height);
		return false;
	}
	if (dark->has_temperature && current.has_temperature && fabs(dark->temperature - current.temperature) > DARK_TEMPERATURE_TOLERANCE) {
		indigo_send_message(device, BUSY_PROPERTY, "Warning: dark frame captured at %.1f°C, the camera is at %.1f°C", dark->temperature, current.temperature);
	}
	return true;
}

/* Corrects the agent's copy of the frame just received with SUBTRACT_DARK (frame - master + master median, clamped) or
   USE_DARK_DEFECT_MAP (a defect becomes the median of the good pixels around it, the 8 neighbours or, inside a cluster,
   the 5 x 5 block). Usability is checked when a process starts; here a frame that does not fit inside the master, after a
   change during a run, is only left as it is. */
static void dark_apply(indigo_device *device) {
	guider_dark *dark = &DEVICE_PRIVATE_DATA->dark;
	bool subtract = AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value;
	indigo_raw_header *header = (indigo_raw_header *)DEVICE_PRIVATE_DATA->last_image;
	if ((!subtract && !AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value) || dark->pixels == NULL || dark->defects == NULL || header == NULL || header->signature != dark->signature) {
		return;
	}
	double number;
	int bin_x = camera_number(device, CCD_BIN_PROPERTY_NAME, CCD_BIN_HORIZONTAL_ITEM_NAME, &number) && number >= 1 ? (int)number : 1;
	int bin_y = camera_number(device, CCD_BIN_PROPERTY_NAME, CCD_BIN_VERTICAL_ITEM_NAME, &number) && number >= 1 ? (int)number : 1;
	int left = camera_number(device, CCD_FRAME_PROPERTY_NAME, CCD_FRAME_LEFT_ITEM_NAME, &number) ? (int)number / bin_x : 0;
	int top = camera_number(device, CCD_FRAME_PROPERTY_NAME, CCD_FRAME_TOP_ITEM_NAME, &number) ? (int)number / bin_y : 0;
	int width = (int)header->width, height = (int)header->height;
	if (left < 0 || top < 0 || left + width > dark->width || top + height > dark->height) {
		return;
	}
	int bytes = dark_sample_bytes(dark->signature), channels = dark_channels(dark->signature);
	unsigned maximum = bytes == 1 ? 0xFF : 0xFFFF;
	void *image = (char *)header + sizeof(indigo_raw_header);
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			for (int c = 0; c < channels; c++) {
				size_t index = ((size_t)y * width + x) * channels + c;
				size_t master = ((size_t)(top + y) * dark->width + left + x) * channels + c;
				if (subtract) {
					double value = (double)dark_sample(image, bytes, index) - dark_sample(dark->pixels, bytes, master) + dark->median;
					dark_set_sample(image, bytes, index, value <= 0 ? 0 : value >= maximum ? maximum : (unsigned)lround(value));
				} else if (dark->defects[master]) {
					unsigned neighbours[24];
					int count = 0;
					for (int radius = 1; radius <= 2 && count == 0; radius++) {
						for (int dy = -radius; dy <= radius; dy++) {
							for (int dx = -radius; dx <= radius; dx++) {
								int xx = x + dx, yy = y + dy;
								if ((dx == 0 && dy == 0) || xx < 0 || yy < 0 || xx >= width || yy >= height || dark->defects[((size_t)(top + yy) * dark->width + left + xx) * channels + c]) {
									continue;
								}
								neighbours[count++] = dark_sample(image, bytes, ((size_t)yy * width + xx) * channels + c);
							}
						}
					}
					if (count > 0) {
						dark_set_sample(image, bytes, index, dark_median(neighbours, count));
					}
				}
			}
		}
	}
}

// -------------------------------------------------------------------------------- Stream acquisition (USE_STREAMING)

static bool validate_include_region(indigo_device *device, bool force);

typedef enum {
	STREAM_STARTED,
	STREAM_UNAVAILABLE,
	STREAM_FAILED
} stream_start_result;

/* Called from agent_update_property() for every update of the agent's copy of a camera property: a CCD_STREAMING update is
   recorded and wakes the waiting worker, an OK CCD_IMAGE is kept in the stream slot while the agent streams. Only the latest
   frame is kept, a frame the worker has not taken yet is overwritten, so frames never queue up. True when the frame went to
   the slot and the single exposure hand-off must not see it. */
static bool stream_store_frame(indigo_device *device, indigo_property *property) {
	bool stored = false;
	if (!strcmp(property->name, CCD_STREAMING_PROPERTY_NAME)) {
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_mutex);
		DEVICE_PRIVATE_DATA->stream_state = property->state;
		pthread_cond_broadcast(&DEVICE_PRIVATE_DATA->stream_cond);
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_mutex);
	} else if (!strcmp(property->name, CCD_IMAGE_PROPERTY_NAME) && property->state == INDIGO_OK_STATE) {
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_mutex);
		if (DEVICE_PRIVATE_DATA->stream_active) {
			indigo_item *item = property->items;
			INDIGO_COPY_VALUE(DEVICE_PRIVATE_DATA->stream_url, item->blob.url);
			if (item->blob.value) {
				DEVICE_PRIVATE_DATA->stream_image = indigo_safe_realloc(DEVICE_PRIVATE_DATA->stream_image, item->blob.size);
				memcpy(DEVICE_PRIVATE_DATA->stream_image, item->blob.value, item->blob.size);
				DEVICE_PRIVATE_DATA->stream_image_size = item->blob.size;
			} else {
				indigo_safe_free(DEVICE_PRIVATE_DATA->stream_image);
				DEVICE_PRIVATE_DATA->stream_image = NULL;
				DEVICE_PRIVATE_DATA->stream_image_size = 0;
			}
			DEVICE_PRIVATE_DATA->stream_seq++;
			if (DEVICE_PRIVATE_DATA->stream_gate_time > 0 && DEVICE_PRIVATE_DATA->stream_gate_seq == 0 && indigo_monotonic_time() >= DEVICE_PRIVATE_DATA->stream_gate_time) {
				DEVICE_PRIVATE_DATA->stream_gate_seq = DEVICE_PRIVATE_DATA->stream_seq;
			}
			pthread_cond_broadcast(&DEVICE_PRIVATE_DATA->stream_cond);
			stored = true;
		}
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_mutex);
	}
	return stored;
}

/* Frames are streamed in the guiding phase of AO and BOTH outputs and in PREVIEW, when USE_STREAMING was on at the start of
   the process; GUIDER output, PREVIEW_1, calibration and dark capture use single exposures. */
static bool stream_wanted(indigo_device *device) {
	if (!DEVICE_PRIVATE_DATA->stream_enabled) {
		return false;
	}
	if (AGENT_GUIDER_START_PREVIEW_ITEM->sw.value) {
		return true;
	}
	return (AGENT_GUIDER_START_GUIDING_ITEM->sw.value || AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value) && AGENT_GUIDER_STATS_PHASE_ITEM->number.value == INDIGO_GUIDER_PHASE_GUIDING && (DEVICE_PRIVATE_DATA->outputs & OUTPUT_AO);
}

/* The selected CCD_MODE item, empty for a camera without CCD_MODE */
static void stream_mode(indigo_device *device, char *mode) {
	*mode = 0;
	indigo_property *property = camera_property(device, CCD_MODE_PROPERTY_NAME);
	for (int i = 0; property != NULL && i < property->count; i++) {
		if (property->items[i].sw.value) {
			INDIGO_COPY_NAME(mode, property->items[i].name);
		}
	}
}

/* The camera's CCD_FRAME, CCD_BIN and CCD_MODE as the camera published them; the snooped frame[] is not used, it keeps the
   frame to restore while the agent selects a subframe. */
static void stream_geometry(indigo_device *device, double *frame, int *bin_x, int *bin_y, char *mode) {
	static const char *names[] = { CCD_FRAME_LEFT_ITEM_NAME, CCD_FRAME_TOP_ITEM_NAME, CCD_FRAME_WIDTH_ITEM_NAME, CCD_FRAME_HEIGHT_ITEM_NAME };
	for (int i = 0; i < 4; i++) {
		frame[i] = 0;
		camera_number(device, CCD_FRAME_PROPERTY_NAME, names[i], frame + i);
	}
	double bin;
	*bin_x = camera_number(device, CCD_BIN_PROPERTY_NAME, CCD_BIN_HORIZONTAL_ITEM_NAME, &bin) ? (int)bin : 1;
	*bin_y = camera_number(device, CCD_BIN_PROPERTY_NAME, CCD_BIN_VERTICAL_ITEM_NAME, &bin) ? (int)bin : 1;
	stream_mode(device, mode);
}

/* True when the guiding exposure, CCD_FRAME, CCD_BIN or CCD_MODE differ from what the running stream was started with */
static bool stream_geometry_changed(indigo_device *device) {
	double frame[4];
	int bin_x, bin_y;
	char mode[INDIGO_NAME_SIZE];
	stream_geometry(device, frame, &bin_x, &bin_y, mode);
	return DEVICE_PRIVATE_DATA->stream_exposure != AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.target || memcmp(DEVICE_PRIVATE_DATA->stream_frame, frame, sizeof(frame)) || DEVICE_PRIVATE_DATA->stream_bin_x != bin_x || DEVICE_PRIVATE_DATA->stream_bin_y != bin_y || strcmp(DEVICE_PRIVATE_DATA->stream_mode, mode);
}

/* Reads the state the guiding code keeps about its corrections: the confirmed AO displacement, the dithering target and the
   mount offload pulse. True when a correction completed since the previous call; AO moves are synchronous, so it is complete
   when the next frame is requested. */
static bool stream_correction(indigo_device *device) {
	bool correction = DEVICE_PRIVATE_DATA->stream_fp_ao_ra != DEVICE_PRIVATE_DATA->ao_offset_ra || DEVICE_PRIVATE_DATA->stream_fp_ao_dec != DEVICE_PRIVATE_DATA->ao_offset_dec;
	correction = correction || DEVICE_PRIVATE_DATA->stream_fp_dither_x != AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value || DEVICE_PRIVATE_DATA->stream_fp_dither_y != AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value;
	correction = correction || (DEVICE_PRIVATE_DATA->stream_fp_bump_active && !DEVICE_PRIVATE_DATA->bump_active) || (!DEVICE_PRIVATE_DATA->bump_active && DEVICE_PRIVATE_DATA->stream_fp_bump_end != DEVICE_PRIVATE_DATA->bump_end);
	DEVICE_PRIVATE_DATA->stream_fp_ao_ra = DEVICE_PRIVATE_DATA->ao_offset_ra;
	DEVICE_PRIVATE_DATA->stream_fp_ao_dec = DEVICE_PRIVATE_DATA->ao_offset_dec;
	DEVICE_PRIVATE_DATA->stream_fp_dither_x = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value;
	DEVICE_PRIVATE_DATA->stream_fp_dither_y = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value;
	DEVICE_PRIVATE_DATA->stream_fp_bump_active = DEVICE_PRIVATE_DATA->bump_active;
	DEVICE_PRIVATE_DATA->stream_fp_bump_end = DEVICE_PRIVATE_DATA->bump_end;
	return correction;
}

/* From now on only frames that arrive one exposure later, and then the skip frames after the first of them, are used. */
static void stream_set_gate(indigo_device *device, int skip) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_mutex);
	DEVICE_PRIVATE_DATA->stream_gate_time = indigo_monotonic_time() + AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.target;
	DEVICE_PRIVATE_DATA->stream_gate_seq = 0;
	DEVICE_PRIVATE_DATA->stream_gate_skip = skip;
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_mutex);
}

/* Stops the stream the agent started with CCD_ABORT_EXPOSURE. Returns at once when no stream runs. UPDATE_LIMIT stays at 0 for
   a restart within the process, stream_restore_limit() restores it when the process ends. */
static void stream_stop(indigo_device *device) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_control_mutex);
	if (DEVICE_PRIVATE_DATA->stream_active) {
		if (DEVICE_PRIVATE_DATA->stream_state == INDIGO_BUSY_STATE && camera_property(device, CCD_STREAMING_PROPERTY_NAME) != NULL) {
			indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_ABORT_EXPOSURE_PROPERTY_NAME, CCD_ABORT_EXPOSURE_ITEM_NAME, true);
			for (int i = 0; i < BUSY_TIMEOUT * 1000 && DEVICE_PRIVATE_DATA->stream_state == INDIGO_BUSY_STATE && camera_property(device, CCD_STREAMING_PROPERTY_NAME) != NULL; i++) {
				indigo_usleep(1000);
			}
		}
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_mutex);
		DEVICE_PRIVATE_DATA->stream_active = false;
		indigo_safe_free(DEVICE_PRIVATE_DATA->stream_image);
		DEVICE_PRIVATE_DATA->stream_image = NULL;
		DEVICE_PRIVATE_DATA->stream_image_size = 0;
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_mutex);
	}
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_control_mutex);
}

/* Restores the CCD_STREAMING_SETTINGS.UPDATE_LIMIT saved by the first stream_start() of the process, once, at its end. */
static void stream_restore_limit(indigo_device *device) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_control_mutex);
	if (DEVICE_PRIVATE_DATA->stream_limit_changed && camera_property(device, CCD_STREAMING_SETTINGS_PROPERTY_NAME) != NULL) {
		indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_STREAMING_SETTINGS_PROPERTY_NAME, CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM_NAME, DEVICE_PRIVATE_DATA->stream_saved_limit);
	}
	DEVICE_PRIVATE_DATA->stream_limit_changed = false;
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_control_mutex);
}

/* Starts CCD_STREAMING with the guiding exposure and unlimited count, after setting CCD_STREAMING_SETTINGS.UPDATE_LIMIT to 0
   so the camera does not withhold frames. Frames of an earlier stream are never used. */
static stream_start_result stream_start(indigo_device *device) {
	indigo_property *streaming = camera_property(device, CCD_STREAMING_PROPERTY_NAME);
	if (streaming == NULL || streaming->hidden || streaming->perm == INDIGO_RO_PERM) {
		return STREAM_UNAVAILABLE;
	}
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_control_mutex);
	indigo_property *settings = camera_property(device, CCD_STREAMING_SETTINGS_PROPERTY_NAME);
	double limit = 0;
	// the user's value is saved by the first start of the process only: after a restart the cached value may still be the 0
	// this agent set, and the restore waits for the end of the process
	if (settings != NULL && settings->perm != INDIGO_RO_PERM && !DEVICE_PRIVATE_DATA->stream_limit_changed && camera_number(device, CCD_STREAMING_SETTINGS_PROPERTY_NAME, CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM_NAME, &limit) && limit != 0) {
		DEVICE_PRIVATE_DATA->stream_saved_limit = limit;
		DEVICE_PRIVATE_DATA->stream_limit_changed = true;
	}
	if (settings != NULL && settings->perm != INDIGO_RO_PERM && DEVICE_PRIVATE_DATA->stream_limit_changed) {
		indigo_change_number_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_STREAMING_SETTINGS_PROPERTY_NAME, CCD_STREAMING_SETTINGS_UPDATE_LIMIT_ITEM_NAME, 0);
	}
	DEVICE_PRIVATE_DATA->stream_exposure = AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.target;
	stream_geometry(device, DEVICE_PRIVATE_DATA->stream_frame, &DEVICE_PRIVATE_DATA->stream_bin_x, &DEVICE_PRIVATE_DATA->stream_bin_y, DEVICE_PRIVATE_DATA->stream_mode);
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_mutex);
	DEVICE_PRIVATE_DATA->stream_active = true;
	DEVICE_PRIVATE_DATA->stream_state = -1;
	DEVICE_PRIVATE_DATA->stream_used_seq = DEVICE_PRIVATE_DATA->stream_seq;
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_mutex);
	stream_set_gate(device, 0);
	static const char *names[] = { CCD_STREAMING_EXPOSURE_ITEM_NAME, CCD_STREAMING_COUNT_ITEM_NAME };
	double values[] = { DEVICE_PRIVATE_DATA->stream_exposure, -1 };
	indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, CCD_STREAMING_PROPERTY_NAME, 2, names, values);
	for (int i = 0; i < BUSY_TIMEOUT * 1000 && DEVICE_PRIVATE_DATA->stream_state != INDIGO_BUSY_STATE && !capture_aborted(device); i++) {
		indigo_usleep(1000);
	}
	bool started = DEVICE_PRIVATE_DATA->stream_state == INDIGO_BUSY_STATE;
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_control_mutex);
	if (!started) {
		stream_stop(device);
		if (!capture_aborted(device)) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "CCD_STREAMING didn't become busy in %d second(s)", BUSY_TIMEOUT);
			indigo_send_message(device, ALERT_PROPERTY, "Camera stream failed to start");
		}
		return STREAM_FAILED;
	}
	stream_correction(device);
	return STREAM_STARTED;
}

/* The checks of capture_single_frame() for the frame stream_capture_frame() put into last_image. */
static bool stream_validate_frame(indigo_device *device) {
	indigo_raw_header *header = (indigo_raw_header *)(DEVICE_PRIVATE_DATA->last_image);
	if (header == NULL || DEVICE_PRIVATE_DATA->last_image_size < (long)sizeof(indigo_raw_header)) {
		indigo_send_message(device, ALERT_PROPERTY, "Incomplete RAW image header");
		return false;
	}
	size_t bytes_per_pixel;
	switch (header->signature) {
		case INDIGO_RAW_MONO8: bytes_per_pixel = 1; break;
		case INDIGO_RAW_MONO16: bytes_per_pixel = 2; break;
		case INDIGO_RAW_RGB24: bytes_per_pixel = 3; break;
		case INDIGO_RAW_RGB48: bytes_per_pixel = 6; break;
		default:
			indigo_send_message(device, ALERT_PROPERTY, "RAW image not received");
			return false;
	}
	if (header->width == 0 || header->height == 0 || header->width > INT_MAX / bytes_per_pixel || header->height > INT_MAX / bytes_per_pixel / header->width || DEVICE_PRIVATE_DATA->last_image_size > INT_MAX) {
		indigo_send_message(device, ALERT_PROPERTY, "Invalid RAW image dimensions or size");
		return false;
	}
	size_t pixel_bytes = (size_t)header->width * header->height * bytes_per_pixel;
	if (pixel_bytes > (size_t)DEVICE_PRIVATE_DATA->last_image_size - sizeof(indigo_raw_header)) {
		indigo_send_message(device, ALERT_PROPERTY, "Incomplete RAW image pixels");
		return false;
	}
	DEVICE_PRIVATE_DATA->last_width = header->width;
	DEVICE_PRIVATE_DATA->last_height = header->height;
	if (indigo_is_bayered_image(header, DEVICE_PRIVATE_DATA->last_image_size)) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Bayered image detected, equalizing channels");
		indigo_equalize_bayer_channels(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height);
	}
	return true;
}

/* Waits for a stream frame that passes the gate: the newest frame not used yet, or after a correction a frame that arrived one
   exposure after the request plus STREAM_SKIP_FRAMES further frames. A camera that sends no frame for the exposure plus
   STREAM_FRAME_TIMEOUT gets one stream restart. */
static bool stream_wait_frame(indigo_device *device) {
	double deadline = indigo_monotonic_time() + DEVICE_PRIVATE_DATA->stream_exposure + STREAM_FRAME_TIMEOUT;
	bool restarted = false;
	const char *failure = NULL;
	void *image = NULL;
	long image_size = 0;
	char url[INDIGO_VALUE_SIZE] = { 0 };
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_mutex);
	while (true) {
		unsigned long seq = DEVICE_PRIVATE_DATA->stream_seq;
		bool gate_passed = DEVICE_PRIVATE_DATA->stream_gate_time == 0 || (DEVICE_PRIVATE_DATA->stream_gate_seq != 0 && seq >= DEVICE_PRIVATE_DATA->stream_gate_seq + DEVICE_PRIVATE_DATA->stream_gate_skip);
		if (seq > DEVICE_PRIVATE_DATA->stream_used_seq && gate_passed) {
			// every frame of this stream between the previous frame used and this one was discarded after a correction or
			// replaced in the slot by a newer one before the worker took it
			AGENT_GUIDER_STATS_SKIPPED_FRAMES_ITEM->number.value += seq - DEVICE_PRIVATE_DATA->stream_used_seq - 1;
			image = DEVICE_PRIVATE_DATA->stream_image;
			image_size = DEVICE_PRIVATE_DATA->stream_image_size;
			INDIGO_COPY_VALUE(url, DEVICE_PRIVATE_DATA->stream_url);
			DEVICE_PRIVATE_DATA->stream_image = NULL;
			DEVICE_PRIVATE_DATA->stream_image_size = 0;
			DEVICE_PRIVATE_DATA->stream_used_seq = seq;
			DEVICE_PRIVATE_DATA->stream_gate_time = 0;
			break;
		}
		if (capture_aborted(device)) {
			failure = "";
			break;
		}
		if (DEVICE_PRIVATE_DATA->stream_state != INDIGO_BUSY_STATE || !DEVICE_PRIVATE_DATA->has_camera || camera_property(device, CCD_STREAMING_PROPERTY_NAME) == NULL) {
			failure = "Camera stream ended";
			break;
		}
		if (indigo_monotonic_time() > deadline) {
			if (restarted) {
				failure = "No frame from the camera stream";
				break;
			}
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_mutex);
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "No stream frame in %g s, restarting the stream", DEVICE_PRIVATE_DATA->stream_exposure + STREAM_FRAME_TIMEOUT);
			stream_stop(device);
			bool started = stream_start(device) == STREAM_STARTED;
			pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_mutex);
			if (!started) {
				failure = capture_aborted(device) ? "" : "Camera stream ended";
				break;
			}
			restarted = true;
			deadline = indigo_monotonic_time() + DEVICE_PRIVATE_DATA->stream_exposure + STREAM_FRAME_TIMEOUT;
			continue;
		}
		// the default condition variable clock is the wall clock (gettimeofday() as in get_log_timestamp()); the 100 ms step only
		// bounds how often the conditions above are checked, all deadlines use indigo_monotonic_time()
		struct timeval now;
		gettimeofday(&now, NULL);
		struct timespec until = { now.tv_sec, (now.tv_usec + 100000) * 1000L };
		if (until.tv_nsec >= 1000000000L) {
			until.tv_sec++;
			until.tv_nsec -= 1000000000L;
		}
		pthread_cond_timedwait(&DEVICE_PRIVATE_DATA->stream_cond, &DEVICE_PRIVATE_DATA->stream_mutex, &until);
	}
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_mutex);
	if (failure != NULL) {
		stream_stop(device);
		if (*failure) {
			INDIGO_DRIVER_ERROR(DRIVER_NAME, "%s", failure);
			indigo_send_message(device, ALERT_PROPERTY, "%s", failure);
		}
		return false;
	}
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->last_image_mutex);
	indigo_safe_free(DEVICE_PRIVATE_DATA->last_image);
	DEVICE_PRIVATE_DATA->last_image = image;
	DEVICE_PRIVATE_DATA->last_image_size = image_size;
	if (image == NULL) {
		// a remote camera sends the URL only; the newest one is downloaded, intermediate frames are skipped
		if (!indigo_download_blob(url, &DEVICE_PRIVATE_DATA->last_image, &DEVICE_PRIVATE_DATA->last_image_size, NULL)) {
			pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
			indigo_send_message(device, ALERT_PROPERTY, "Image download failed");
			return false;
		}
	}
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
	if (!stream_validate_frame(device)) {
		return false;
	}
	if (validate_include_region(device, false)) {
		indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
	}
	return true;
}

/* The stream path of capture_frame(): the stream is started on first use and restarted when the exposure, frame, binning or
   mode changed; a camera without CCD_STREAMING falls back to single exposures for the rest of the process. */
static bool stream_capture_frame(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->stream_fallback) {
		return capture_single_frame(device);
	}
	if (capture_aborted(device)) {
		return false;
	}
	if (DEVICE_PRIVATE_DATA->stream_active && stream_geometry_changed(device)) {
		stream_stop(device);
	}
	if (!DEVICE_PRIVATE_DATA->stream_active) {
		if (!DEVICE_PRIVATE_DATA->has_camera) {
			// a camera that disconnected has no CCD_STREAMING either, that is no reason to fall back to single exposures
			return false;
		}
		stream_start_result result = stream_start(device);
		if (result == STREAM_UNAVAILABLE) {
			DEVICE_PRIVATE_DATA->stream_fallback = true;
			indigo_send_message(device, BUSY_PROPERTY, "The camera has no CCD_STREAMING, using single exposures");
			return capture_single_frame(device);
		}
		if (result == STREAM_FAILED) {
			return false;
		}
	}
	if (stream_correction(device) && !AGENT_GUIDER_START_PREVIEW_ITEM->sw.value) {
		stream_set_gate(device, (int)AGENT_GUIDER_SETTINGS_STREAM_SKIP_FRAMES_ITEM->number.value);
	}
	return stream_wait_frame(device);
}

/* PREVIEW, GUIDING and CALIBRATION_AND_GUIDING run through here: USE_STREAMING is read once at the start, a change applies to
   the next process, and the stream is stopped when the process function returns. */
static void stream_process(indigo_device *device, void (*process)(indigo_device *device)) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->stream_process_mutex);
	DEVICE_PRIVATE_DATA->stream_enabled = AGENT_GUIDER_USE_STREAMING_ITEM->sw.value;
	DEVICE_PRIVATE_DATA->stream_fallback = false;
	process(device);
	stream_stop(device);
	stream_restore_limit(device);
	DEVICE_PRIVATE_DATA->stream_enabled = false;
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->stream_process_mutex);
}

/* Every frame a process analyses comes from here: it comes from the camera stream or from a single exposure, and the master
   dark or defect map is applied to the agent's copy of the received frame, the camera's CCD_IMAGE stays as the camera sent it. */
static bool capture_frame(indigo_device *device) {
	bool result;
	if (stream_wanted(device)) {
		result = stream_capture_frame(device);
	} else {
		stream_stop(device);
		result = capture_single_frame(device);
	}
	// dark_mutex keeps a background load by dark_preload() from replacing the master while it is applied; capture_single_frame()
	// has released last_image_mutex and no start worker holds dark_mutex while its process runs
	if (result && (AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value || AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value)) {
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->dark_mutex);
		dark_apply(device);
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->dark_mutex);
	}
	return result;
}

/* Waits (bounded) until the cached CCD_FRAME of the camera shows the frame requested. */
static void dark_wait_frame(indigo_device *device, double *frame) {
	static const char *names[] = { CCD_FRAME_LEFT_ITEM_NAME, CCD_FRAME_TOP_ITEM_NAME, CCD_FRAME_WIDTH_ITEM_NAME, CCD_FRAME_HEIGHT_ITEM_NAME };
	for (int wait = 0; wait < BUSY_TIMEOUT * 100; wait++) {
		bool done = true;
		double number;
		for (int i = 0; i < 4; i++) {
			done = done && camera_number(device, CCD_FRAME_PROPERTY_NAME, names[i], &number) && number == frame[i];
		}
		indigo_property *property = camera_property(device, CCD_FRAME_PROPERTY_NAME);
		if (property == NULL || (done && property->state != INDIGO_BUSY_STATE)) {
			return;
		}
		indigo_usleep(10000);
	}
}

/* Switches the camera to its full frame for the dark capture, saved gets the frame to restore. The agent keeps its snooped
   frame and selection regions meanwhile, as for its own subframes (see snoop_changes()). False when nothing changed. */
static bool dark_full_frame(indigo_device *device, double *saved) {
	static const char *names[] = { CCD_FRAME_LEFT_ITEM_NAME, CCD_FRAME_TOP_ITEM_NAME, CCD_FRAME_WIDTH_ITEM_NAME, CCD_FRAME_HEIGHT_ITEM_NAME };
	indigo_property *property = camera_property(device, CCD_FRAME_PROPERTY_NAME);
	double full[4] = { 0 };
	bool changed = false;
	for (int i = 0; property != NULL && property->perm != INDIGO_RO_PERM && i < 4; i++) {
		indigo_item *item = indigo_get_item(property, names[i]);
		saved[i] = item != NULL ? item->number.value : 0;
		full[i] = item == NULL || i < 2 ? 0 : item->number.max;
		changed |= item != NULL && saved[i] != full[i];
	}
	if (changed) {
		DEVICE_PRIVATE_DATA->autosubframing = true;
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, CCD_FRAME_PROPERTY_NAME, 4, (const char **)names, full);
		dark_wait_frame(device, full);
	}
	return changed;
}

static void dark_restore_frame(indigo_device *device, double *saved) {
	static const char *names[] = { CCD_FRAME_LEFT_ITEM_NAME, CCD_FRAME_TOP_ITEM_NAME, CCD_FRAME_WIDTH_ITEM_NAME, CCD_FRAME_HEIGHT_ITEM_NAME };
	indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, CCD_FRAME_PROPERTY_NAME, 4, (const char **)names, saved);
	dark_wait_frame(device, saved);
	DEVICE_PRIVATE_DATA->autosubframing = false;
}

/* CLEAR_DARK: the master in memory and its file are removed; without a master in memory the file for the current settings
   of the selected camera, if any. Files for other settings are kept. */
static void clear_dark(indigo_device *device) {
	guider_dark *dark = &DEVICE_PRIVATE_DATA->dark;
	char path[PATH_MAX];
	if (dark->pixels != NULL) {
		dark_file_name(device, dark, path, sizeof(path));
		indigo_uni_remove(path);
	} else if (INDIGO_FILTER_CCD_SELECTED) {
		guider_dark current;
		dark_current_settings(device, &current);
		dark_file_name(device, &current, path, sizeof(path));
		indigo_uni_remove(path);
	}
	dark_free(dark);
}

static int usable_star_count(indigo_device *device) {
	int star_count = 0;
	for (star_count = 0; star_count < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; star_count++) {
		if ((AGENT_GUIDER_SELECTION_X_ITEM + star_count)->number.value == 0 && (AGENT_GUIDER_SELECTION_Y_ITEM + star_count)->number.value == 0) {
			return star_count;
		}
	}
	return star_count;
}

static void clear_selection(indigo_device *device) {
	if (AGENT_GUIDER_STARS_PROPERTY->count > 1) {
		indigo_delete_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
		AGENT_GUIDER_STARS_PROPERTY->count = 1;
		indigo_define_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
	}
	indigo_update_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
	for (int i = (int)(AGENT_GUIDER_SELECTION_X_ITEM - AGENT_GUIDER_SELECTION_PROPERTY->items); i < AGENT_GUIDER_SELECTION_PROPERTY->count; i++) {
		indigo_item *item = AGENT_GUIDER_SELECTION_PROPERTY->items + i;
		item->number.value = item->number.target = 0;
	}
	indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
}

static bool find_stars(indigo_device *device) {
	int star_count;
	indigo_raw_header *header = (indigo_raw_header *)(DEVICE_PRIVATE_DATA->last_image);
	indigo_delete_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
	indigo_find_stars_precise_clipped(header->signature, (char *)header + sizeof(indigo_raw_header), (int)AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value, header->width, header->height, (int)MAX_STAR_COUNT, (int)AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value, (indigo_star_detection *)&DEVICE_PRIVATE_DATA->stars, &star_count);
	AGENT_GUIDER_STARS_PROPERTY->count = star_count + 1;
	for (int i = 0; i < star_count; i++) {
		char name[8];
		char label[INDIGO_NAME_SIZE];
		snprintf(name, sizeof(name), "%d", i);
		snprintf(label, sizeof(label), "[%d, %d]", (int)DEVICE_PRIVATE_DATA->stars[i].x, (int)DEVICE_PRIVATE_DATA->stars[i].y);
		indigo_init_switch_item(AGENT_GUIDER_STARS_PROPERTY->items + i + 1, name, label, false);
	}
	AGENT_GUIDER_STARS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_define_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
	if (star_count == 0) {
		if (!DEVICE_PRIVATE_DATA->silence_warnings) {
			indigo_send_message(device, ALERT_PROPERTY, "No stars detected");
		}
		return false;
	}
	return true;
}

static bool validate_include_region(indigo_device *device, bool force) {
	if (!DEVICE_PRIVATE_DATA->autosubframing && DEVICE_PRIVATE_DATA->last_width > 0 && DEVICE_PRIVATE_DATA->last_height > 0) {
		int safety_margin = (int)(DEVICE_PRIVATE_DATA->last_width < DEVICE_PRIVATE_DATA->last_height ? DEVICE_PRIVATE_DATA->last_width * 0.05 : DEVICE_PRIVATE_DATA->last_height * 0.05);
		int safety_limit_left = safety_margin;
		int safety_limit_top = safety_margin;
		int safety_limit_right = DEVICE_PRIVATE_DATA->last_width - safety_margin;
		int safety_limit_bottom = DEVICE_PRIVATE_DATA->last_height - safety_margin;
		int include_left = (int)AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value;
		int include_top = (int)AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value;
		int include_width = (int)AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value;
		int include_height = (int)AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value;
		bool update = false;
		if (include_width > 0 && include_height > 0) {
			if (include_left < safety_limit_left) {
				AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value = include_left = safety_limit_left;
				update = true;
			}
			int include_right = include_left + include_width;
			if (include_right > safety_limit_right) {
				AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = include_width = safety_limit_right - include_left;
				update = true;
			}
			if (include_top < safety_limit_top) {
				AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value = include_top = safety_limit_top;
				update = true;
			}
			int include_bottom = include_top + include_height;
			if (include_bottom > safety_limit_bottom) {
				AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = include_height = safety_limit_bottom - include_top;
				update = true;
			}
		} else {
			AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value = safety_limit_left;
			AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value = safety_limit_top;
			AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = safety_limit_right - safety_limit_left;
			AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = safety_limit_bottom - safety_limit_top;
			update = true;
		}
		if (update || force) {
			if (AGENT_GUIDER_STARS_PROPERTY->count > 1) {
				indigo_delete_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
				AGENT_GUIDER_STARS_PROPERTY->count = 1;
				indigo_define_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
			}
			indigo_update_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
			for (int i = (int)(AGENT_GUIDER_SELECTION_X_ITEM - AGENT_GUIDER_SELECTION_PROPERTY->items); i < AGENT_GUIDER_SELECTION_PROPERTY->count; i++) {
				indigo_item *item = AGENT_GUIDER_SELECTION_PROPERTY->items + i;
				item->number.value = item->number.target = 0;
			}
		}
		return update;
	}
	return false;
}

static int select_stars(indigo_device *device) {
	int star_count = 0;
	for (int i = 0; i < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
		indigo_item *item_x = AGENT_GUIDER_SELECTION_X_ITEM + 2 * i;
		indigo_item *item_y = AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i;
		if (i == AGENT_GUIDER_STARS_PROPERTY->count - 1) {
			if (!DEVICE_PRIVATE_DATA->silence_warnings) {
				indigo_send_message(device, BUSY_PROPERTY, "Only %d suitable %s found (%d requested).", star_count, star_count == 1 ? "star" : "stars", (int)AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value);
			}
			break;
		}
		item_x->number.target = item_x->number.value = DEVICE_PRIVATE_DATA->stars[i].x;
		item_y->number.target = item_y->number.value = DEVICE_PRIVATE_DATA->stars[i].y;
		star_count++;
	}
	/* In case the number of the stars found is less than AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM
	 set remaining selections to 0. Otherwise we will have leftover "ghost" stars from the
	 previous search.
	 */
	for (int i = star_count; i < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
		indigo_item *item_x = AGENT_GUIDER_SELECTION_X_ITEM + 2 * i;
		indigo_item *item_y = AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i;
		item_x->number.target = item_x->number.value = 0;
		item_y->number.target = item_y->number.value = 0;
	}
	indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Selected %d of %d stars (needed %d)", star_count, (int)AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value, DEVICE_PRIVATE_DATA->stars_used_at_start);
	return star_count;
}

static bool check_selection(indigo_device *device) {
	if (AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value || AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM->sw.value) {
		for (int i = 0; i < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
			if ((AGENT_GUIDER_SELECTION_X_ITEM + 2 * i)->number.value != 0 && (AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i)->number.value != 0) {
				return true;
			}
		}
	}
	bool result;
	if ((result = capture_frame(device)) && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
		AGENT_GUIDER_STARS_PROPERTY->count = 1;
		result = find_stars(device);
	}
	if (result && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
		result = select_stars(device) > 0;
	}
	return result;
}

static bool capture_and_process_frame(indigo_device *device) {
	DEVICE_PRIVATE_DATA->no_guiding_star = false;
	if (!capture_frame(device)) {
		return false;
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		return false;
	}
	indigo_raw_header *header = (indigo_raw_header *)(DEVICE_PRIVATE_DATA->last_image);
	if (AGENT_GUIDER_STATS_FRAME_ITEM->number.value <= 0) {
		AGENT_GUIDER_STATS_SNR_ITEM->number.value = 0;
		AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = 0;
		AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = 0;
		for (int i = 0; i <= INDIGO_MAX_MULTISTAR_COUNT; i++) {
			indigo_delete_frame_digest(DEVICE_PRIVATE_DATA->reference + i);
		}
		DEVICE_PRIVATE_DATA->stack_size = 0;
		DEVICE_PRIVATE_DATA->drift_x = DEVICE_PRIVATE_DATA->drift_y = 0;
		if (AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
			indigo_result result;
			if (AGENT_GUIDER_USE_INCLUDE_FOR_DONUTS_ITEM->sw.value) {
				result = indigo_donuts_frame_digest_clipped(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height, (int)AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value, DEVICE_PRIVATE_DATA->reference);
			} else {
				result = indigo_donuts_frame_digest(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height, (int)AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM->number.value, DEVICE_PRIVATE_DATA->reference);
			}
			if (result != INDIGO_OK) {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "Failed to compute DONUTS digest");
				}
				DEVICE_PRIVATE_DATA->no_guiding_star = true;
				return false;
			}
			AGENT_GUIDER_STATS_SNR_ITEM->number.value = DEVICE_PRIVATE_DATA->reference->snr;
			if ((int)AGENT_GUIDER_STATS_PHASE_ITEM->number.value >= INDIGO_GUIDER_PHASE_GUIDING && DEVICE_PRIVATE_DATA->reference->snr < DONUTS_MIN_SNR) {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "Signal to noise ratio is poor, increase exposure time or use different star detection mode");
				}
				DEVICE_PRIVATE_DATA->no_guiding_star = true;
				return false;
			}
		} else if (AGENT_GUIDER_DETECTION_CENTROID_ITEM->sw.value) {
			indigo_result result = indigo_centroid_frame_digest(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height, DEVICE_PRIVATE_DATA->reference);
			if (result != INDIGO_OK) {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "Failed to compute centroid digest");
				}
				DEVICE_PRIVATE_DATA->no_guiding_star = true;
				return false;
			}
			AGENT_GUIDER_STATS_SNR_ITEM->number.value = DEVICE_PRIVATE_DATA->reference->snr;
		} else if (AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value || AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM->sw.value) {
			int count = (int)AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value;
			int used = 0;
			indigo_result result = INDIGO_OK;
			DEVICE_PRIVATE_DATA->reference->algorithm = centroid;
			DEVICE_PRIVATE_DATA->reference->width = header->width;
			DEVICE_PRIVATE_DATA->reference->height = header->height;
			DEVICE_PRIVATE_DATA->reference->centroid_x = 0;
			DEVICE_PRIVATE_DATA->reference->centroid_y = 0;
			DEVICE_PRIVATE_DATA->reference->snr = 0;
			for (int i = 0; i < count && result == INDIGO_OK; i++) {
				indigo_item *item_x = AGENT_GUIDER_SELECTION_X_ITEM + 2 * i;
				indigo_item *item_y = AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i;
				if (item_x->number.value != 0 && item_y->number.value != 0) {
					used++;
					result = indigo_selection_frame_digest_iterative(header->signature, (char *)header + sizeof(indigo_raw_header), &item_x->number.value, &item_y->number.value, (int)AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value, header->width, header->height, DEVICE_PRIVATE_DATA->reference + used, DIGEST_CONVERGE_ITERATIONS);
					DEVICE_PRIVATE_DATA->reference->centroid_x += DEVICE_PRIVATE_DATA->reference[used].centroid_x;
					DEVICE_PRIVATE_DATA->reference->centroid_y += DEVICE_PRIVATE_DATA->reference[used].centroid_y;
				}
			}
			if (used > 0) {
				DEVICE_PRIVATE_DATA->reference->centroid_x /= used;
				DEVICE_PRIVATE_DATA->reference->centroid_y /= used;
				DEVICE_PRIVATE_DATA->reference->snr = DEVICE_PRIVATE_DATA->reference[1].snr;
			} else {
				result = INDIGO_FAILED;
			}
			AGENT_GUIDER_STATS_SNR_ITEM->number.value = DEVICE_PRIVATE_DATA->reference->snr;
			if (result == INDIGO_OK) {
				indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
			} else {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "No stars detected");
				}
				DEVICE_PRIVATE_DATA->no_guiding_star = true;
				return false;
			}
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "No detection mode");
			return false;
		}
		if (DEVICE_PRIVATE_DATA->reference->algorithm == centroid) {
			AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = DEVICE_PRIVATE_DATA->reference->centroid_x + AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value;
			AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = DEVICE_PRIVATE_DATA->reference->centroid_y + AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value;
		}
		AGENT_GUIDER_STATS_FRAME_ITEM->number.value++;
		//indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
		return true;
	} else if (AGENT_GUIDER_STATS_FRAME_ITEM->number.value > 0) {
		indigo_frame_digest digest = { 0 };
		if (AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
			indigo_result result;
			if (AGENT_GUIDER_USE_INCLUDE_FOR_DONUTS_ITEM->sw.value) {
				result = indigo_donuts_frame_digest_clipped(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height, (int)AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value, (int)AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value, &digest);
			} else {
				result = indigo_donuts_frame_digest(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height, (int)AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM->number.value, &digest);
			}
			if (result != INDIGO_OK) {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "Failed to compute DONUTS digest");
				}
				DEVICE_PRIVATE_DATA->no_guiding_star = true;
				return false;
			}
			AGENT_GUIDER_STATS_SNR_ITEM->number.value = digest.snr;
			if ((int)AGENT_GUIDER_STATS_PHASE_ITEM->number.value >= INDIGO_GUIDER_PHASE_GUIDING && digest.snr < DONUTS_MIN_SNR) {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "Signal to noise ratio is poor, increase exposure time or use different star detection mode");
				}
				DEVICE_PRIVATE_DATA->no_guiding_star = true;
				return false;
			}
		} else if (AGENT_GUIDER_DETECTION_CENTROID_ITEM->sw.value) {
			indigo_result result = indigo_centroid_frame_digest(header->signature, (char *)header + sizeof(indigo_raw_header), header->width, header->height, &digest);
			if (result != INDIGO_OK) {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "Failed to compute centroid digest");
				}
				DEVICE_PRIVATE_DATA->no_guiding_star = true;
				return false;
			}
			AGENT_GUIDER_STATS_SNR_ITEM->number.value = digest.snr;
		} else if (AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value || AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM->sw.value) {
			int count = (int)AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value;
			int used = 0;
			indigo_frame_digest digests[INDIGO_MAX_MULTISTAR_COUNT] = { 0 };
			indigo_result result = INDIGO_OK;
			digest.algorithm = centroid;
			digest.centroid_x = 0;
			digest.centroid_y = 0;
			for (int i = 0; i < count && result == INDIGO_OK; i++) {
				indigo_item *item_x = AGENT_GUIDER_SELECTION_X_ITEM + 2 * i;
				indigo_item *item_y = AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i;
				if (item_x->number.value != 0 && item_y->number.value != 0) {
					digests[used].algorithm = centroid;
					result = indigo_selection_frame_digest_iterative(header->signature, (char *)header + sizeof(indigo_raw_header), &item_x->number.value, &item_y->number.value, (int)AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value, header->width, header->height, &digests[used], DIGEST_CONVERGE_ITERATIONS);
					used++;
				}
			}
			if (result == INDIGO_OK) {
				if (AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value) {
					result = indigo_reduce_multistar_digest(DEVICE_PRIVATE_DATA->reference, DEVICE_PRIVATE_DATA->reference + 1, digests, used, &digest);
				} else {
					result = indigo_reduce_weighted_multistar_digest(DEVICE_PRIVATE_DATA->reference, DEVICE_PRIVATE_DATA->reference + 1, digests, used, &digest);
				}
			}
			AGENT_GUIDER_STATS_SNR_ITEM->number.value = digest.snr;
			if (result == INDIGO_OK) {
				indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
			} else {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "No stars detected");
				}
				DEVICE_PRIVATE_DATA->no_guiding_star = true;
				return false;
			}
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "No detection mode");
			return false;
		}
		double drift_x, drift_y;
		indigo_result result = indigo_calculate_drift(DEVICE_PRIVATE_DATA->reference, &digest, &drift_x, &drift_y);
		if (result != INDIGO_OK) {
			indigo_send_message(device, BUSY_PROPERTY, "Can't calculate drift");
			return false;
		}
		DEVICE_PRIVATE_DATA->drift_x = drift_x - AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value;
		DEVICE_PRIVATE_DATA->drift_y = drift_y - AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value;
		int count = (int)fmin(AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value, DEVICE_PRIVATE_DATA->stack_size);
		double stddev_x = indigo_stddev(DEVICE_PRIVATE_DATA->stack_x, count);
		double stddev_y = indigo_stddev(DEVICE_PRIVATE_DATA->stack_y, count);
		/* Use Modified PID controller - Large random errors are not used in I, to prevent overshoots */
		if (fabs(DEVICE_PRIVATE_DATA->drift_x) < 5 * stddev_x || AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value > DEVICE_PRIVATE_DATA->stack_size || AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value == 1) {
			memmove(DEVICE_PRIVATE_DATA->stack_x + 1, DEVICE_PRIVATE_DATA->stack_x, sizeof(double) * (MAX_STACK - 1));
			DEVICE_PRIVATE_DATA->stack_x[0] = DEVICE_PRIVATE_DATA->drift_x;
		} else {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Drift X = %.3f (avg = %.3f, stddev = %.3f) jump detected - not used in the I-term", DEVICE_PRIVATE_DATA->drift_x, DEVICE_PRIVATE_DATA->avg_drift_x, stddev_x);
		}
		if (fabs(DEVICE_PRIVATE_DATA->drift_y) < 5 * stddev_y || AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value > DEVICE_PRIVATE_DATA->stack_size || AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value == 1) {
			memmove(DEVICE_PRIVATE_DATA->stack_y + 1, DEVICE_PRIVATE_DATA->stack_y, sizeof(double) * (MAX_STACK - 1));
			DEVICE_PRIVATE_DATA->stack_y[0] = DEVICE_PRIVATE_DATA->drift_y;
		} else {
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Drift Y = %.3f (avg = %.3f, stddev = %.3f) jump detected - not used in the I-term", DEVICE_PRIVATE_DATA->drift_y, DEVICE_PRIVATE_DATA->avg_drift_y, stddev_y);
		}
		if (DEVICE_PRIVATE_DATA->stack_size < MAX_STACK) {
			DEVICE_PRIVATE_DATA->stack_size++;
		}
		if (AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value == 1 || (int)AGENT_GUIDER_STATS_PHASE_ITEM->number.value != INDIGO_GUIDER_PHASE_GUIDING) {
			DEVICE_PRIVATE_DATA->avg_drift_x = 0;
			DEVICE_PRIVATE_DATA->avg_drift_y = 0;
		} else {
			double avg_x, avg_y;
			avg_x = DEVICE_PRIVATE_DATA->stack_x[0];
			avg_y = DEVICE_PRIVATE_DATA->stack_y[0];
			for (int i = 1; i < count; i++) {
				avg_x += DEVICE_PRIVATE_DATA->stack_x[i];
				avg_y += DEVICE_PRIVATE_DATA->stack_y[i];
			}
			/* Regardless if the stack is full we devide on stack size.
				This allows smooth error integration and proper I term operation at startup.
				*/
			DEVICE_PRIVATE_DATA->avg_drift_x = avg_x / AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value;
			DEVICE_PRIVATE_DATA->avg_drift_y = avg_y / AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value;
		}
		AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = round(1000 * DEVICE_PRIVATE_DATA->drift_x) / 1000;
		AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = round(1000 * DEVICE_PRIVATE_DATA->drift_y) / 1000;
		DEVICE_PRIVATE_DATA->drift = sqrt(DEVICE_PRIVATE_DATA->drift_x * DEVICE_PRIVATE_DATA->drift_x + DEVICE_PRIVATE_DATA->drift_y * DEVICE_PRIVATE_DATA->drift_y);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Drift %.4gpx (%.4g, %.4g)", DEVICE_PRIVATE_DATA->drift, DEVICE_PRIVATE_DATA->drift_x, DEVICE_PRIVATE_DATA->drift_y);
		indigo_delete_frame_digest(&digest);
	}
	AGENT_GUIDER_STATS_FRAME_ITEM->number.value++;
	//indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	return true;
}

static bool select_subframe(indigo_device *device) {
	int selection_x = (int)AGENT_GUIDER_SELECTION_X_ITEM->number.value;
	int selection_y = (int)AGENT_GUIDER_SELECTION_Y_ITEM->number.value;
	if (selection_x == 0 || selection_y == 0) {
		indigo_send_message(device, BUSY_PROPERTY, "Failed to select subframe.");
		return false;
	}
	if (AGENT_GUIDER_SELECTION_SUBFRAME_ITEM->number.value && DEVICE_PRIVATE_DATA->saved_frame[2] == 0 && DEVICE_PRIVATE_DATA->saved_frame[3] == 0) {
		DEVICE_PRIVATE_DATA->autosubframing = true;
		DEVICE_PRIVATE_DATA->saved_selection_x = selection_x;
		DEVICE_PRIVATE_DATA->saved_selection_y = selection_y;
		memcpy(DEVICE_PRIVATE_DATA->saved_frame, DEVICE_PRIVATE_DATA->frame, 4 * sizeof(double));
		int bin_x = DEVICE_PRIVATE_DATA->bin_x;
		int bin_y = DEVICE_PRIVATE_DATA->bin_y;
		selection_x += (int)(DEVICE_PRIVATE_DATA->frame[0] / bin_x); // left
		selection_y += (int)(DEVICE_PRIVATE_DATA->frame[1] / bin_y); // top
		int window_size = (int)(AGENT_GUIDER_SELECTION_SUBFRAME_ITEM->number.value * AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value);
		if (window_size < GRID) {
			window_size = GRID;
		}
		int frame_left = (int)(rint((selection_x - window_size) / (double)GRID) * GRID);
		int frame_top = (int)(rint((selection_y - window_size) / (double)GRID) * GRID);
		if (selection_x - frame_left < AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value) {
			frame_left -= GRID;
		}
		if (selection_y - frame_top < AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value) {
			frame_top -= GRID;
		}
		int frame_width = (2 * window_size / GRID + 1) * GRID;
		int frame_height = (2 * window_size / GRID + 1) * GRID;
		AGENT_GUIDER_SELECTION_X_ITEM->number.value = selection_x -= frame_left;
		AGENT_GUIDER_SELECTION_Y_ITEM->number.value = selection_y -= frame_top;
		DEVICE_PRIVATE_DATA->saved_include_region[0] = AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_include_region[1] = AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_include_region[2] = AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_include_region[3] = AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_exclude_region[0] = AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_exclude_region[1] = AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_exclude_region[2] = AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value;
		DEVICE_PRIVATE_DATA->saved_exclude_region[3] = AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value;
		AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = 0;
		indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
		if (frame_width - selection_x < AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value) {
			frame_width += GRID;
		}
		if (frame_height - selection_y < AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value) {
			frame_height += GRID;
		}
		static const char *names[] = { CCD_FRAME_LEFT_ITEM_NAME, CCD_FRAME_TOP_ITEM_NAME, CCD_FRAME_WIDTH_ITEM_NAME, CCD_FRAME_HEIGHT_ITEM_NAME };
		double values[] = { frame_left * bin_x, frame_top * bin_y,  frame_width * bin_x, frame_height * bin_y };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, CCD_FRAME_PROPERTY_NAME, 4, (const char **)names, values);
		return true;
	}
	return false;
}

static void restore_subframe(indigo_device *device) {
	if (DEVICE_PRIVATE_DATA->autosubframing) {
		static const char *names[] = { CCD_FRAME_LEFT_ITEM_NAME, CCD_FRAME_TOP_ITEM_NAME, CCD_FRAME_WIDTH_ITEM_NAME, CCD_FRAME_HEIGHT_ITEM_NAME };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, CCD_FRAME_PROPERTY_NAME, 4, (const char **)names, DEVICE_PRIVATE_DATA->saved_frame);
		memset(DEVICE_PRIVATE_DATA->saved_frame, 0, 4 * sizeof(double));
		AGENT_GUIDER_SELECTION_X_ITEM->number.target = AGENT_GUIDER_SELECTION_X_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_selection_x;
		AGENT_GUIDER_SELECTION_Y_ITEM->number.target = AGENT_GUIDER_SELECTION_Y_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_selection_y;
		AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_include_region[0];
		AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_include_region[1];
		AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_include_region[2];
		AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_include_region[3];
		AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_exclude_region[0];
		AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_exclude_region[1];
		AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_exclude_region[2];
		AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = DEVICE_PRIVATE_DATA->saved_exclude_region[3];
		/* capture_frame() should be here in order to have the correct frame and correct selection */
		indigo_property_state state = AGENT_ABORT_PROCESS_PROPERTY->state;
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_sleep(0.5);
		capture_frame(device);
		AGENT_ABORT_PROCESS_PROPERTY->state = state;
		indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
		DEVICE_PRIVATE_DATA->saved_selection_x = 0;
		DEVICE_PRIVATE_DATA->saved_selection_y = 0;
		DEVICE_PRIVATE_DATA->autosubframing = false;
	}
}

static indigo_property_state pulse_guide(indigo_device *device, double ra, double dec) {
	double ra_duration = 0, dec_duration = 0;
	if (ra) {
		static const char *names[] = { GUIDER_GUIDE_WEST_ITEM_NAME, GUIDER_GUIDE_EAST_ITEM_NAME };
		double values[] = { ra > 0 ? ra * 1000 : 0, ra < 0 ? -ra * 1000 : 0 };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, GUIDER_GUIDE_RA_PROPERTY_NAME, 2, names, values);
		ra_duration = fabs(ra) * 1000000;
	}
	if (dec) {
		static const char *names[] = { GUIDER_GUIDE_NORTH_ITEM_NAME, GUIDER_GUIDE_SOUTH_ITEM_NAME };
		double values[] = { dec > 0 ? dec * 1000 : 0, dec < 0 ? -dec * 1000 : 0 };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, GUIDER_GUIDE_DEC_PROPERTY_NAME, 2, names, values);
		dec_duration =fabs(dec) * 1000000;
	}
	if (ra_duration || dec_duration) {
		indigo_usleep(ra_duration > dec_duration ? (unsigned)ra_duration : (unsigned)dec_duration);
		for (int i = 0; i < 200 && ((ra && DEVICE_PRIVATE_DATA->guide_ra_state == INDIGO_BUSY_STATE) || (dec && DEVICE_PRIVATE_DATA->guide_dec_state == INDIGO_BUSY_STATE)) && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE; i++) {
			indigo_usleep(50000);
		}
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		return INDIGO_ALERT_STATE;
	}
	if ((ra && DEVICE_PRIVATE_DATA->guide_ra_state != INDIGO_OK_STATE) || (dec && DEVICE_PRIVATE_DATA->guide_dec_state != INDIGO_OK_STATE)) {
		indigo_send_message(device, ALERT_PROPERTY, "Guide pulse failed or timed out");
		return INDIGO_ALERT_STATE;
	}
	return INDIGO_OK_STATE;
}

/* Mount offload pulse of the guider and AO mode. Unlike pulse_guide() it returns as soon as the requests are sent;
   guide_ao() watches the pulse with ao_bump_poll() while it keeps exposing and correcting with the AO. */
static void ao_bump(indigo_device *device, double ra, double dec) {
	if (ra) {
		static const char *names[] = { GUIDER_GUIDE_WEST_ITEM_NAME, GUIDER_GUIDE_EAST_ITEM_NAME };
		double values[] = { ra > 0 ? ra * 1000 : 0, ra < 0 ? -ra * 1000 : 0 };
		DEVICE_PRIVATE_DATA->guide_ra_state = INDIGO_BUSY_STATE;
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, GUIDER_GUIDE_RA_PROPERTY_NAME, 2, names, values);
	}
	if (dec) {
		static const char *names[] = { GUIDER_GUIDE_NORTH_ITEM_NAME, GUIDER_GUIDE_SOUTH_ITEM_NAME };
		double values[] = { dec > 0 ? dec * 1000 : 0, dec < 0 ? -dec * 1000 : 0 };
		DEVICE_PRIVATE_DATA->guide_dec_state = INDIGO_BUSY_STATE;
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, GUIDER_GUIDE_DEC_PROPERTY_NAME, 2, names, values);
	}
	DEVICE_PRIVATE_DATA->bump_active = true;
	DEVICE_PRIVATE_DATA->bump_ra = ra != 0;
	DEVICE_PRIVATE_DATA->bump_dec = dec != 0;
	DEVICE_PRIVATE_DATA->bump_end = indigo_monotonic_time() + fmax(fabs(ra), fabs(dec));
	DEVICE_PRIVATE_DATA->bump_deadline = DEVICE_PRIVATE_DATA->bump_end + BUMP_TIMEOUT_MARGIN;
}

typedef enum {
	BUMP_NONE,
	BUMP_ACTIVE,
	BUMP_DONE,
	BUMP_FAILED
} bump_state;

/* State of the mount offload pulse. A finished pulse lets the next one use only a frame exposed entirely after it. */
static bump_state ao_bump_poll(indigo_device *device) {
	if (!DEVICE_PRIVATE_DATA->bump_active) {
		return BUMP_NONE;
	}
	bool ra = DEVICE_PRIVATE_DATA->bump_ra, dec = DEVICE_PRIVATE_DATA->bump_dec;
	bump_state result;
	if ((ra && DEVICE_PRIVATE_DATA->guide_ra_state == INDIGO_BUSY_STATE) || (dec && DEVICE_PRIVATE_DATA->guide_dec_state == INDIGO_BUSY_STATE)) {
		if (indigo_monotonic_time() <= DEVICE_PRIVATE_DATA->bump_deadline) {
			return BUMP_ACTIVE;
		}
		result = BUMP_FAILED;
	} else if ((ra && DEVICE_PRIVATE_DATA->guide_ra_state != INDIGO_OK_STATE) || (dec && DEVICE_PRIVATE_DATA->guide_dec_state != INDIGO_OK_STATE)) {
		result = BUMP_FAILED;
	} else if (indigo_monotonic_time() < DEVICE_PRIVATE_DATA->bump_end) {
		// Some guiders report OK on command acceptance, before the requested pulse has ended.
		return BUMP_ACTIVE;
	} else {
		result = BUMP_DONE;
	}
	DEVICE_PRIVATE_DATA->bump_active = false;
	DEVICE_PRIVATE_DATA->bump_next_frame = DEVICE_PRIVATE_DATA->ao_frames + 1;
	if (result == BUMP_FAILED) {
		indigo_send_message(device, ALERT_PROPERTY, "Guide pulse failed or timed out");
	}
	return result;
}

/* Restart the check whether the mount offload keeps up with the drift. The check works per offload episode: the frames
   without a dither from the start of an offload (smoothed travel used at AO_BUMP_THRESHOLD, or actual travel used at
   AO_BUMP_URGENT) until the smoothed travel used has fallen to AO_BUMP_RELEASE_FRACTION of AO_BUMP_THRESHOLD and the
   actual travel used is below AO_BUMP_URGENT. It counts the completed offload pulses of the episode after which
   the actual travel used did not fall and warns once per episode; it also restarts with a guiding run, an AO centre and
   an uncertain AO position, and an offload pulse in flight at the restart is not judged. */
static void ao_bump_reset_check(indigo_device *device) {
	DEVICE_PRIVATE_DATA->bump_offload = DEVICE_PRIVATE_DATA->bump_judge = DEVICE_PRIVATE_DATA->bump_warned = false;
	DEVICE_PRIVATE_DATA->bump_stalled = 0;
}

typedef enum {
	AO_OK,
	AO_LIMIT,
	AO_FAILED
} ao_result;

/* One absolute AO request: the confirmed deflection plus units, + = west (RA) or north (Dec). A target outside the item
   limits is not sent; it is AO_LIMIT and leaves the deflection and the position as they are. An ALERT or a missing reply
   leaves the position unknown until the next confirmed centre, and without a known position no target is formed. */
static ao_result ao_absolute_command(indigo_device *device, bool ra, double units) {
	if (!DEVICE_PRIVATE_DATA->ao_position_known) {
		INDIGO_DRIVER_ERROR(DRIVER_NAME, "AO_ABS_GUIDE_%s request of %g units without a known deflection", ra ? "RA" : "DEC", units);
		return AO_FAILED;
	}
	double *deflection = ra ? &DEVICE_PRIVATE_DATA->ao_deflection_ra : &DEVICE_PRIVATE_DATA->ao_deflection_dec;
	double quantum = ra ? DEVICE_PRIVATE_DATA->ao_quantum_ra : DEVICE_PRIVATE_DATA->ao_quantum_dec;
	double high = ra ? DEVICE_PRIVATE_DATA->ao_abs_west : DEVICE_PRIVATE_DATA->ao_abs_north;
	double low = -(ra ? DEVICE_PRIVATE_DATA->ao_abs_east : DEVICE_PRIVATE_DATA->ao_abs_south);
	double target = *deflection + units;
	if (quantum > 0) {
		target = quantum * round(target / quantum);
	}
	if (target > high + AO_ABS_TOLERANCE || target < low - AO_ABS_TOLERANCE) {
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "AO_ABS_GUIDE_%s target %g outside %g..%g not sent", ra ? "RA" : "DEC", target, low, high);
		return AO_LIMIT;
	}
	target = fmax(low, fmin(high, target));
	indigo_property_state *state = ra ? &DEVICE_PRIVATE_DATA->ao_ra_state : &DEVICE_PRIVATE_DATA->ao_dec_state;
	double deadline = indigo_monotonic_time() + AO_MOVE_TIMEOUT;
	while (*state == INDIGO_BUSY_STATE && indigo_monotonic_time() < deadline) {
		indigo_usleep(1000);
	}
	// BUSY before the request goes out, so an earlier final state is never taken for this request's result
	*state = INDIGO_BUSY_STATE;
	if (ra) {
		static const char *names[] = { AO_ABS_GUIDE_WEST_ITEM_NAME, AO_ABS_GUIDE_EAST_ITEM_NAME };
		double values[] = { target > 0 ? target : 0, target < 0 ? -target : 0 };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, AO_ABS_GUIDE_RA_PROPERTY_NAME, 2, names, values);
	} else {
		static const char *names[] = { AO_ABS_GUIDE_NORTH_ITEM_NAME, AO_ABS_GUIDE_SOUTH_ITEM_NAME };
		double values[] = { target > 0 ? target : 0, target < 0 ? -target : 0 };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, AO_ABS_GUIDE_DEC_PROPERTY_NAME, 2, names, values);
	}
	deadline = indigo_monotonic_time() + AO_MOVE_TIMEOUT;
	while (*state == INDIGO_BUSY_STATE && indigo_monotonic_time() < deadline) {
		indigo_usleep(1000);
	}
	if (*state == INDIGO_OK_STATE) {
		*deflection = target;
		return AO_OK;
	}
	DEVICE_PRIVATE_DATA->ao_position_known = false;
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "AO_ABS_GUIDE_%s target %g %s", ra ? "RA" : "DEC", target, *state == INDIGO_ALERT_STATE ? "failed" : "not confirmed");
	return AO_FAILED;
}

/* One relative AO request of at most the item max, + = west (RA) or north (Dec). The device reports no position, so the
   agent counts only the moves it confirmed; anything else leaves the position unknown until the next confirmed centre. */
static ao_result ao_command(indigo_device *device, bool ra, double units) {
	if (!INDIGO_FILTER_AO_SELECTED) {
		DEVICE_PRIVATE_DATA->ao_position_known = false;
		return AO_FAILED;
	}
	if (units == 0) {
		return AO_OK;
	}
	if (DEVICE_PRIVATE_DATA->ao_absolute) {
		return ao_absolute_command(device, ra, units);
	}
	indigo_property_state *state = ra ? &DEVICE_PRIVATE_DATA->ao_ra_state : &DEVICE_PRIVATE_DATA->ao_dec_state;
	double deadline = indigo_monotonic_time() + AO_MOVE_TIMEOUT;
	while (*state == INDIGO_BUSY_STATE && indigo_monotonic_time() < deadline) {
		indigo_usleep(1000);
	}
	// BUSY before the request goes out, so an earlier final state is never taken for this request's result
	*state = INDIGO_BUSY_STATE;
	if (ra) {
		static const char *names[] = { AO_GUIDE_WEST_ITEM_NAME, AO_GUIDE_EAST_ITEM_NAME };
		double values[] = { units > 0 ? units : 0, units < 0 ? -units : 0 };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, AO_GUIDE_RA_PROPERTY_NAME, 2, names, values);
	} else {
		static const char *names[] = { AO_GUIDE_NORTH_ITEM_NAME, AO_GUIDE_SOUTH_ITEM_NAME };
		double values[] = { units > 0 ? units : 0, units < 0 ? -units : 0 };
		indigo_change_number_property(FILTER_DEVICE_CONTEXT->client, device->name, AO_GUIDE_DEC_PROPERTY_NAME, 2, names, values);
	}
	deadline = indigo_monotonic_time() + AO_MOVE_TIMEOUT;
	while (*state == INDIGO_BUSY_STATE && indigo_monotonic_time() < deadline) {
		indigo_usleep(1000);
	}
	if (*state == INDIGO_OK_STATE) {
		return AO_OK;
	}
	DEVICE_PRIVATE_DATA->ao_position_known = false;
	if (*state == INDIGO_ALERT_STATE) {
		return AO_LIMIT;
	}
	INDIGO_DRIVER_ERROR(DRIVER_NAME, "AO_GUIDE_%s request of %g units not confirmed", ra ? "RA" : "DEC", units);
	return AO_FAILED;
}

/* A relative AO move split into requests the device accepts whole; *confirmed grows by every confirmed request. */
static ao_result ao_move(indigo_device *device, bool ra, double units, double *confirmed) {
	double max = ra ? DEVICE_PRIVATE_DATA->ao_max_ra : DEVICE_PRIVATE_DATA->ao_max_dec;
	double quantum = ra ? DEVICE_PRIVATE_DATA->ao_quantum_ra : DEVICE_PRIVATE_DATA->ao_quantum_dec;
	double chunk = quantum > 0 ? quantum * floor(max / quantum) : max;
	if (chunk <= 0) {
		DEVICE_PRIVATE_DATA->ao_position_known = false;
		return AO_FAILED;
	}
	double remaining = units;
	while (fabs(remaining) > 1e-9) {
		double request = fabs(remaining) > chunk ? copysign(chunk, remaining) : remaining;
		ao_result result = ao_command(device, ra, request);
		if (result != AO_OK) {
			return result;
		}
		*confirmed += request;
		remaining -= request;
	}
	return AO_OK;
}

/* AO_RESET.CENTER returns the mechanism to its repeatable centre. The wait is bounded and not abortable: finishing it
   keeps the position known. */
static bool ao_center(indigo_device *device) {
	if (!INDIGO_FILTER_AO_SELECTED) {
		DEVICE_PRIVATE_DATA->ao_position_known = false;
		return false;
	}
	double deadline = indigo_monotonic_time() + AO_MOVE_TIMEOUT;
	while ((DEVICE_PRIVATE_DATA->ao_ra_state == INDIGO_BUSY_STATE || DEVICE_PRIVATE_DATA->ao_dec_state == INDIGO_BUSY_STATE || DEVICE_PRIVATE_DATA->ao_reset_state == INDIGO_BUSY_STATE) && indigo_monotonic_time() < deadline) {
		indigo_usleep(1000);
	}
	DEVICE_PRIVATE_DATA->ao_reset_state = INDIGO_BUSY_STATE;
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, AO_RESET_PROPERTY_NAME, AO_CENTER_ITEM_NAME, true);
	deadline = indigo_monotonic_time() + AO_CENTER_TIMEOUT;
	while (DEVICE_PRIVATE_DATA->ao_reset_state == INDIGO_BUSY_STATE && indigo_monotonic_time() < deadline) {
		indigo_usleep(1000);
	}
	if (DEVICE_PRIVATE_DATA->ao_reset_state != INDIGO_OK_STATE) {
		DEVICE_PRIVATE_DATA->ao_position_known = false;
		return false;
	}
	// a confirmed centre replaces any outstanding move, so a move still BUSY from a lost reply is over
	if (DEVICE_PRIVATE_DATA->ao_ra_state == INDIGO_BUSY_STATE) {
		DEVICE_PRIVATE_DATA->ao_ra_state = INDIGO_OK_STATE;
	}
	if (DEVICE_PRIVATE_DATA->ao_dec_state == INDIGO_BUSY_STATE) {
		DEVICE_PRIVATE_DATA->ao_dec_state = INDIGO_OK_STATE;
	}
	DEVICE_PRIVATE_DATA->ao_position_known = true;
	DEVICE_PRIVATE_DATA->ao_offset_ra = DEVICE_PRIVATE_DATA->ao_offset_dec = 0;
	DEVICE_PRIVATE_DATA->ao_deflection_ra = DEVICE_PRIVATE_DATA->ao_deflection_dec = 0;
	DEVICE_PRIVATE_DATA->ao_average_ra = DEVICE_PRIVATE_DATA->ao_average_dec = 0;
	DEVICE_PRIVATE_DATA->ao_remainder_ra = DEVICE_PRIVATE_DATA->ao_remainder_dec = 0;
	ao_bump_reset_check(device);
	return true;
}

/* Centre request without waiting, for calibration exits that did not succeed. */
static void ao_request_center(indigo_device *device) {
	DEVICE_PRIVATE_DATA->ao_position_known = false;
	if (INDIGO_FILTER_AO_SELECTED) {
		indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, AO_RESET_PROPERTY_NAME, AO_CENTER_ITEM_NAME, true);
	}
}

/* Command for a whole-step device (quantum > 0) or one with fractional moves (quantum 0, 0.001 units resolution).
   The part a whole-step command leaves out is carried to the next one in *remainder. */
static double ao_quantize(double units, double quantum, double *remainder) {
	double command = units + *remainder;
	double sent;
	if (quantum > 0) {
		sent = quantum * round(command / quantum);
		*remainder = command - sent;
	} else {
		sent = round(1000 * command) / 1000;
		*remainder = 0;
	}
	return sent;
}

/* Unit vectors of the AO RA and Dec axes in image coordinates (x right, y down), with AO_ANGLE in the convention of ANGLE. */
static void ao_axes(indigo_device *device, double *ra_x, double *ra_y, double *dec_x, double *dec_y) {
	double angle = PI * AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM->number.value / 180;
	*ra_x = cos(angle);
	*ra_y = -sin(angle);
	*dec_x = -sin(angle);
	*dec_y = -cos(angle);
}

/* Image displacement (px) of the AO moved ra units west and dec units north of its centre. */
static void ao_image_offset(indigo_device *device, double ra, double dec, double *x, double *y) {
	double ra_x, ra_y, dec_x, dec_y;
	ao_axes(device, &ra_x, &ra_y, &dec_x, &dec_y);
	double ra_px = ra * AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM->number.value;
	double dec_px = dec * AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM->number.value;
	*x = ra_px * ra_x + dec_px * dec_x;
	*y = ra_px * ra_y + dec_px * dec_y;
}

static bool ao_calibrated(indigo_device *device) {
	return AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM->number.value != 0 && AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM->number.value != 0 && AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.value > 0 && AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.value > 0 && AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.value > 0 && AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.value > 0;
}

/* Displacement from centre as a part (%) of the travel measured in its direction. */
static double ao_travel_used(double offset, double positive_travel, double negative_travel) {
	double travel = offset >= 0 ? positive_travel : negative_travel;
	return travel > 0 ? fmin(100, 100 * fabs(offset) / travel) : 0;
}

/* The part of the smoothed AO position on one axis the mount may take over: never beyond the actual position, so an
   offload never drives the AO past its centre. */
static double ao_offload_part(double average, double actual) {
	if (average * actual <= 0) {
		return 0;
	}
	return copysign(fmin(fabs(average), fabs(actual)), actual);
}

/* Publishable AO displacement statistics from the tracked offsets. */
static void update_ao_offset_stats(indigo_device *device) {
	AGENT_GUIDER_STATS_AO_OFFSET_RA_ITEM->number.value = round(1000 * DEVICE_PRIVATE_DATA->ao_offset_ra) / 1000;
	AGENT_GUIDER_STATS_AO_OFFSET_DEC_ITEM->number.value = round(1000 * DEVICE_PRIVATE_DATA->ao_offset_dec) / 1000;
	AGENT_GUIDER_STATS_AO_TRAVEL_RA_ITEM->number.value = round(10 * ao_travel_used(DEVICE_PRIVATE_DATA->ao_offset_ra, AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.value)) / 10;
	AGENT_GUIDER_STATS_AO_TRAVEL_DEC_ITEM->number.value = round(10 * ao_travel_used(DEVICE_PRIVATE_DATA->ao_offset_dec, AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.value)) / 10;
}

static void preview_1_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	DEVICE_PRIVATE_DATA->preview_1_aborted = false;
	AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_PREVIEWING;
	AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_SNR_ITEM->number.value = AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	reset_ao_stats(device);
	AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, NULL);
	allow_abort_by_mount_agent(device, false);
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	bool captured = capture_frame(device);
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	bool aborted = AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE;
	DEVICE_PRIVATE_DATA->preview_1_aborted = false;
	AGENT_GUIDER_STATS_PHASE_ITEM->number.value = captured || aborted ? INDIGO_GUIDER_PHASE_DONE : INDIGO_GUIDER_PHASE_FAILED;
	AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	AGENT_GUIDER_START_PREVIEW_1_ITEM->sw.value = false;
	AGENT_START_PROCESS_PROPERTY->state = captured || aborted ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	if (aborted) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	}
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void preview_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_PREVIEWING;
	AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_SNR_ITEM->number.value = AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	reset_ao_stats(device);
	AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, NULL);
	allow_abort_by_mount_agent(device, false);
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	while (capture_frame(device)) {
	}
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	bool aborted = AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE;
	if (aborted) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	}
	AGENT_GUIDER_STATS_PHASE_ITEM->number.value = aborted ? INDIGO_GUIDER_PHASE_DONE : INDIGO_GUIDER_PHASE_FAILED;
	AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	AGENT_GUIDER_START_PREVIEW_ITEM->sw.value = false;
	AGENT_START_PROCESS_PROPERTY->state = aborted ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

/* A round of backlash clearing pulses that leaves the star short of MIN_BL_DRIFT, or a measuring pulse that moves it
   less than CALIBRATION_MIN_MEASURED_MOVE, lengthens the clearing and measuring pulse by the move the next round has to
   make against the move this one made, with a margin, up to CALIBRATION_STEP_MAX. The factor is at least
   CALIBRATION_PULSE_FACTOR_MIN, to make progress, and at most CALIBRATION_PULSE_FACTOR_MAX: a star that did not move
   at all, in backlash or behind a wrong guider, would otherwise jump to the longest pulse, and one such pulse on a fast
   mount can move the star out of its search area. Longer pulses, not more of them, also move mounts that ignore very
   short pulses. A star that does not move even with the longest pulses fails calibration: the pulses more likely go to
   a guider that does not drive this mount than through backlash that large. */
static void lengthen_calibration_pulse(indigo_device *device, double moved, double needed) {
	indigo_send_message(device, BUSY_PROPERTY, "Drift is too slow");
	if (DEVICE_PRIVATE_DATA->calibration_pulse < CALIBRATION_STEP_MAX) {
		double factor = moved > 0 ? CALIBRATION_PULSE_MARGIN * needed / moved : CALIBRATION_PULSE_FACTOR_MAX;
		factor = fmin(CALIBRATION_PULSE_FACTOR_MAX, fmax(CALIBRATION_PULSE_FACTOR_MIN, factor));
		DEVICE_PRIVATE_DATA->calibration_pulse = round(1000 * fmin(CALIBRATION_STEP_MAX, factor * DEVICE_PRIVATE_DATA->calibration_pulse)) / 1000;
		indigo_send_message(device, IDLE_PROPERTY, "Increasing calibration pulse to %.3g s, the star moved %.2g px and needs %.2g px more", DEVICE_PRIVATE_DATA->calibration_pulse, fmax(0, moved), needed);
	} else {
		indigo_send_message(device, ALERT_PROPERTY, "The star does not move with %.3g s pulses, check that the selected guider drives this mount", DEVICE_PRIVATE_DATA->calibration_pulse);
		DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
	}
}

static bool guide_and_capture_frame(indigo_device *device, double ra, double dec, char *message) {
	write_log_record(device);
	if ((ra != 0 || dec != 0) && pulse_guide(device, ra, dec) != INDIGO_OK_STATE) {
		DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
		return false;
	}
	if (!capture_and_process_frame(device)) {
		if (DEVICE_PRIVATE_DATA->no_guiding_star) {
			if (DEVICE_PRIVATE_DATA->first_frame) {
				if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
					clear_selection(device);
					if (check_selection(device)) {
						indigo_send_message(device, BUSY_PROPERTY, "Selection changed");
					}
				}
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = 0;
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_INITIALIZING;
			} else if (AGENT_GUIDER_FAIL_ON_CALIBRATION_ERROR_ITEM->sw.value) {
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
			} else if (AGENT_GUIDER_RESET_ON_CALIBRATION_ERROR_ITEM->sw.value) {
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_INITIALIZING;
				indigo_send_message(device, BUSY_PROPERTY, "Resetting and waiting for stars to reappear");
				DEVICE_PRIVATE_DATA->silence_warnings = true;
				clear_selection(device);
				if (AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
					while (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && (!capture_and_process_frame(device) || DEVICE_PRIVATE_DATA->no_guiding_star)) {
						indigo_usleep(1000000);
					}
				} else {
					while (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && (!capture_frame(device) || !find_stars(device) || !select_stars(device))) {
						indigo_usleep(1000000);
					}
				}
			}
		} else {
			DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
		}
		DEVICE_PRIVATE_DATA->first_frame = false;
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, message);
		return false;
	}
	DEVICE_PRIVATE_DATA->first_frame = false;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, message);
	return true;
}

/* Show the current state of the selected mode's model in its statistics; the
   items of the other GP mode, or of both when neither is selected, read 0. */
static void update_gp_stats(indigo_device *device) {
	AGENT_GUIDER_STATS_PPEC_LEARNING_ITEM->number.value = AGENT_GUIDER_STATS_PPEC_PERIOD_ITEM->number.value = 0;
	AGENT_GUIDER_STATS_MKGP_LEARNING_ITEM->number.value = AGENT_GUIDER_STATS_MKGP_PERIOD_ITEM->number.value = AGENT_GUIDER_STATS_MKGP_PERIOD2_ITEM->number.value = AGENT_GUIDER_STATS_MKGP_STRENGTH2_ITEM->number.value = 0;
	guider_gp_state *gp = active_gp(device);
	if (gp != NULL && gp->model != NULL) {
		double learning = 100.0 * indigo_gp_guider_get_learning_progress(gp->model);
		double period = indigo_gp_guider_get_stage_period(gp->model, 0);
		if (gp == &DEVICE_PRIVATE_DATA->mkgp_ra) {
			AGENT_GUIDER_STATS_MKGP_LEARNING_ITEM->number.value = learning;
			AGENT_GUIDER_STATS_MKGP_PERIOD_ITEM->number.value = period;
			AGENT_GUIDER_STATS_MKGP_PERIOD2_ITEM->number.value = indigo_gp_guider_get_stage_period(gp->model, 1);
			AGENT_GUIDER_STATS_MKGP_STRENGTH2_ITEM->number.value = 100.0 * indigo_gp_guider_get_stage_weight(gp->model, 1);
		} else {
			AGENT_GUIDER_STATS_PPEC_LEARNING_ITEM->number.value = learning;
			AGENT_GUIDER_STATS_PPEC_PERIOD_ITEM->number.value = period;
		}
	}
}

/* Forget the model learned by Predictive PEC (mkgp = false) or Multi Kernel GP
   (mkgp = true). Call it only from the guiding loop or when the guiding loop
   does not drive that model, so it never races indigo_gp_guider_response(). */
static void reset_gp_model(indigo_device *device, bool mkgp) {
	guider_gp_state *gp = mkgp ? &DEVICE_PRIVATE_DATA->mkgp_ra : &DEVICE_PRIVATE_DATA->ppec_ra;
	if (gp->model != NULL) {
		indigo_gp_guider_reset_model(gp->model);
	}
	gp->reset_requested = false;
	update_gp_stats(device);
}

/* Handle AGENT_GUIDER_RESET_PPEC (mkgp = false) or AGENT_GUIDER_RESET_MKGP (mkgp = true). */
static void handle_gp_reset(indigo_device *device, indigo_property *reset_property, bool mkgp) {
	const char *name = mkgp ? "Multi Kernel GP" : "Predictive PEC";
	guider_gp_state *gp = mkgp ? &DEVICE_PRIVATE_DATA->mkgp_ra : &DEVICE_PRIVATE_DATA->ppec_ra;
	reset_property->state = INDIGO_OK_STATE;
	if (!reset_property->items[0].sw.value) {
		indigo_update_property(device, reset_property, NULL);
	} else {
		reset_property->items[0].sw.value = false;
		if (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE && active_gp(device) == gp) {
			/* defer the actual reset to the guiding loop to avoid racing the worker thread */
			gp->reset_requested = true;
			indigo_update_property(device, reset_property, "%s model will be reset", name);
		} else {
			/* no worker thread drives this model (the RA correction mode can not
			   change while a process runs): reset directly */
			reset_gp_model(device, mkgp);
			indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
			indigo_update_property(device, reset_property, "%s model reset", name);
		}
	}
}

/* Drift per pulse (px) the calibration step aims at, and the range it fits in. A calibration leg reaches
   MIN_CALIBRATION_DRIFT in CALIBRATION_STEPS_FRACTION of MAX_CALIBRATION_STEPS pulses, and fits taking between
   CALIBRATION_FIT_MIN and CALIBRATION_FIT_MAX of them. Backlash clearing needs more than MIN_BL_DRIFT in MAX_BL_STEPS
   pulses (20 times as many on RA only); when a step can give that, with CALIBRATION_BACKLASH_MARGIN, and still leave a
   calibration leg CALIBRATION_STEPS_FRACTION_MIN of MAX_CALIBRATION_STEPS pulses, the step is chosen for both, so
   backlash clearing does not have to lengthen its pulse. Otherwise the step suits the calibration legs alone. */
static void calibration_drift_per_pulse(indigo_device *device, double *low, double *target, double *high) {
	double cal_drift = AGENT_GUIDER_SETTINGS_CAL_DRIFT_ITEM->number.value, cal_steps = AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.value;
	double bl_steps = AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM->number.value * (AGENT_GUIDER_DEC_MODE_NONE_ITEM->sw.value ? 20 : 1);
	*low = cal_drift / (CALIBRATION_FIT_MAX * cal_steps);
	*target = cal_drift / (CALIBRATION_STEPS_FRACTION * cal_steps);
	*high = cal_drift / (CALIBRATION_FIT_MIN * cal_steps);
	double backlash = bl_steps > 0 ? AGENT_GUIDER_SETTINGS_BL_DRIFT_ITEM->number.value / bl_steps : 0;
	if (CALIBRATION_BACKLASH_MARGIN * backlash <= cal_drift / (CALIBRATION_STEPS_FRACTION_MIN * cal_steps)) {
		*low = fmax(*low, backlash);
		*target = fmax(*target, CALIBRATION_BACKLASH_MARGIN * backlash);
	}
}

// Calibration step for a star moving speed px/s
static double calibration_step_for_speed(indigo_device *device, double speed) {
	double low, target, high;
	calibration_drift_per_pulse(device, &low, &target, &high);
	return round(1000 * fmin(CALIBRATION_STEP_MAX, fmax(CALIBRATION_STEP_MIN, target / speed))) / 1000;
}

/* A calibration step of 0 asks for the step to be estimated from the pixel scale at an assumed 0.5x sidereal guide rate,
   or set to CALIBRATION_STEP_DEFAULT without one. The step replaces the 0 and is saved with the calibration, so only the
   first calibration estimates it; like an entered step it is checked against the speed measured after backlash clearing. */
static void seed_calibration_step(indigo_device *device) {
	if (AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value > 0) {
		return;
	}
	double scale = 3600 * sqrt(CCD_LENS_FOV_PIXEL_SCALE_WIDTH_ITEM->number.value * CCD_LENS_FOV_PIXEL_SCALE_HEIGHT_ITEM->number.value);
	if (scale > 0 && AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.value > 0) {
		AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value = AGENT_GUIDER_SETTINGS_STEP_ITEM->number.target = calibration_step_for_speed(device, CALIBRATION_GUIDE_RATE / scale);
		indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, "Calibration step estimated to %.3g s for %.3g\"/px", AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value, scale);
	} else {
		AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value = AGENT_GUIDER_SETTINGS_STEP_ITEM->number.target = CALIBRATION_STEP_DEFAULT;
		indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, "Pixel scale is unknown, calibration step set to %.3g s", AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value);
	}
}

/* Once backlash is cleared, one more pulse along the same axis measures how fast the star moves. The calibration step,
   entered or estimated, is kept when the drift per pulse it gives fits calibration_drift_per_pulse(), and otherwise set
   for its target, so the legs never have to change it and a step saved for the next calibration clears its backlash
   too. A pulse that moves the star less than CALIBRATION_MIN_MEASURED_MOVE is lengthened and the backlash clearing
   phase retried. Returns false when the step is not checked. */
static bool measure_calibration_step(indigo_device *device, bool ra) {
	double x = DEVICE_PRIVATE_DATA->drift_x, y = DEVICE_PRIVATE_DATA->drift_y, pulse = DEVICE_PRIVATE_DATA->calibration_pulse;
	if (!guide_and_capture_frame(device, ra ? pulse : 0, ra ? 0 : pulse, NULL)) {
		return false;
	}
	double move = hypot(DEVICE_PRIVATE_DATA->drift_x - x, DEVICE_PRIVATE_DATA->drift_y - y);
	if (move < CALIBRATION_MIN_MEASURED_MOVE) {
		lengthen_calibration_pulse(device, move, CALIBRATION_MIN_MEASURED_MOVE);
		return false;
	}
	double speed = move / pulse, step = AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value, low, target, high;
	calibration_drift_per_pulse(device, &low, &target, &high);
	if (speed * step >= low && speed * step <= high) {
		indigo_send_message(device, IDLE_PROPERTY, "Calibration step %.3g s fits, the star moves %.3g px/s", step, speed);
	} else {
		AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value = AGENT_GUIDER_SETTINGS_STEP_ITEM->number.target = calibration_step_for_speed(device, speed);
		indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, "Calibration step changed from %.3g to %.3g s, the star moves %.3g px/s", step, AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value, speed);
	}
	return true;
}

/* Pulses along one axis until the star drifts MIN_BL_DRIFT from the phase's reference frame. A round of round_pulses
   pulses that falls short lengthens the pulse by what is still missing against what the round moved the star, and the
   pulses go on from the same reference, so the drift already made counts. Returns true when backlash is cleared, false
   when the phase changed, the star was lost or calibration was aborted. */
static bool clear_backlash(indigo_device *device, bool ra, int round_pulses) {
	int phase = DEVICE_PRIVATE_DATA->phase;
	// the reference frame does not update the drift, the first round starts at 0
	double bl_drift = AGENT_GUIDER_SETTINGS_BL_DRIFT_ITEM->number.value, start = 0;
	while (DEVICE_PRIVATE_DATA->phase == phase) {
		for (int i = 0; i < round_pulses; i++) {
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
				return false;
			}
			double pulse = DEVICE_PRIVATE_DATA->calibration_pulse;
			if (!guide_and_capture_frame(device, ra ? pulse : 0, ra ? 0 : pulse, NULL)) {
				return false;
			}
			if (ra) {
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
			}
			if (DEVICE_PRIVATE_DATA->drift > bl_drift) {
				return true;
			}
		}
		lengthen_calibration_pulse(device, DEVICE_PRIVATE_DATA->drift - start, bl_drift - DEVICE_PRIVATE_DATA->drift);
		start = DEVICE_PRIVATE_DATA->drift;
	}
	return false;
}

/* A mount calibration does not start above the declination guide() refuses, where the RA speed can not be measured. The
   process ends in ALERT and the previous calibration stays. calibrate() handles a mount that gets there later. */
static bool calibration_refused(indigo_device *device) {
	if (fabs(AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.value) <= 89) {
		return false;
	}
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	}
	AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
	AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = false;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	indigo_send_message(device, ALERT_PROPERTY, "Calibration failed (too close to the pole)");
	return true;
}

/* Mount calibration. With last_phase false a successful calibration leaves AGENT_START_PROCESS BUSY for the next phase. */
static bool calibrate(indigo_device *device, bool last_phase) {
	if (calibration_refused(device)) {
		return false;
	}
	bool success = false;
	double last_drift = 0, dec_angle = 0;
	int last_count = 0; // Number of completed pulses in the preceding outward leg.
	DEVICE_PRIVATE_DATA->silence_warnings = false;
	AGENT_GUIDER_STATS_PHASE_ITEM->number.value = DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_INITIALIZING;
	AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_SNR_ITEM->number.value = AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, NULL);
	indigo_send_message(device, IDLE_PROPERTY, "Calibration started");
	allow_abort_by_mount_agent(device, true);
	if (AGENT_GUIDER_ENABLE_LOGGING_FEATURE_ITEM->sw.value) {
		open_log(device);
		write_log_header(device, "Calibration");
		write_log_record(device);
	}
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
		check_selection(device);
	}
	seed_calibration_step(device);
	DEVICE_PRIVATE_DATA->calibration_pulse = AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value;
	DEVICE_PRIVATE_DATA->first_frame = true;
	indigo_item *results[5] = { AGENT_GUIDER_SETTINGS_ANGLE_ITEM, AGENT_GUIDER_SETTINGS_SOP_ITEM, AGENT_GUIDER_SETTINGS_BACKLASH_ITEM, AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM, AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM };
	double previous[5];
	for (int i = 0; i < 5; i++) {
		previous[i] = results[i]->number.value;
	}
	while (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE && !success) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
		}
		// the mount may get too close to the pole before a restart after a star loss or before the end: the previous calibration
		// comes back, the values measured so far would be saved with the next change of the settings or at the shutdown
		if ((DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_INITIALIZING || DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_DONE) && fabs(AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.value) > 89) {
			for (int i = 0; i < 5; i++) {
				results[i]->number.value = results[i]->number.target = previous[i];
			}
			indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
			indigo_send_message(device, ALERT_PROPERTY, "Calibration failed (too close to the pole)");
			AGENT_GUIDER_STATS_PHASE_ITEM->number.value = DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
			AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
			break;
		}
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = DEVICE_PRIVATE_DATA->phase;
		switch (DEVICE_PRIVATE_DATA->phase) {
			case INDIGO_GUIDER_PHASE_INITIALIZING: {
				AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.value = AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.target = AGENT_GUIDER_SETTINGS_SOP_ITEM->number.value = AGENT_GUIDER_SETTINGS_SOP_ITEM->number.target = AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.value = AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.target = AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value = AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.target = AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.value = AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.target = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target = 0;
				indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
				indigo_update_property(device, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, NULL);
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, "Initializing calibration");
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_CLEARING_DEC;
				break;
			}
			case INDIGO_GUIDER_PHASE_CLEARING_DEC: {
				if (AGENT_GUIDER_DEC_MODE_NONE_ITEM->sw.value) {
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_CLEARING_RA;
					break;
				}
				if (AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.value == 0) {
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_MOVING_NORTH;
					break;
				}
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = 0;
				if (!guide_and_capture_frame(device, 0, 0, "Clearing DEC backlash")) {
					break;
				}
				// RA backlash clearing keeps the pulse that moved the mount, a shorter step might not move it
				if (clear_backlash(device, false, (int)AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM->number.value) && measure_calibration_step(device, false)) {
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_CLEARING_RA;
				}
				break;
			}
			case INDIGO_GUIDER_PHASE_CLEARING_RA: {
				if (AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.value == 0) {
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_MOVING_NORTH;
					break;
				}
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = 0;
				if (!guide_and_capture_frame(device, 0, 0, "Clearing RA backlash")) {
					break;
				}
				/* cos(87deg) = 0.05 => so 20 is ok for 87 declination; without the Dec leg the step is measured on RA */
				if (clear_backlash(device, true, (int)AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM->number.value * 20) && (!AGENT_GUIDER_DEC_MODE_NONE_ITEM->sw.value || measure_calibration_step(device, true))) {
					indigo_send_message(device, IDLE_PROPERTY, "Backlash cleared");
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_MOVING_NORTH;
				}
				break;
			}
			case INDIGO_GUIDER_PHASE_MOVING_NORTH: {
				if (AGENT_GUIDER_DEC_MODE_NONE_ITEM->sw.value) {
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_MOVING_WEST;
					break;
				}
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = 0;
				if (!guide_and_capture_frame(device, 0, 0, "Moving north")) {
					break;
				}
				for (int i = 0; i < AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.value; i++) {
					if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
						DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
						break;
					}
					if (!guide_and_capture_frame(device, 0, AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value, NULL)) {
						break;
					}
					if (DEVICE_PRIVATE_DATA->drift > AGENT_GUIDER_SETTINGS_CAL_DRIFT_ITEM->number.value) {
						last_drift = DEVICE_PRIVATE_DATA->drift;
						dec_angle = atan2(-AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value, AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value);
						AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.value = AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.target = round(180 * dec_angle / PI);
						last_count = i + 1;
						AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.value = AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.target = round(1000 * last_drift / (last_count * AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value)) / 1000;
						indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
						if (AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.value == 0) {
							indigo_send_message(device, IDLE_PROPERTY, "DEC speed is 0 px/s");
							DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
						} else {
							DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_MOVING_SOUTH;
						}
						break;
					}
				}
				// the step was measured to reach the drift in well under MAX_CALIBRATION_STEPS: the mount stopped moving
				if (DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_MOVING_NORTH) {
					indigo_send_message(device, BUSY_PROPERTY, "Drift is too slow");
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
				}
				break;
			}
			case INDIGO_GUIDER_PHASE_MOVING_SOUTH: {
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = 0;
				if (!guide_and_capture_frame(device, 0, 0, "Moving south")) {
					break;
				}
				for (int i = 0; i < last_count; i++) {
					if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
						DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
						break;
					}
					if (!guide_and_capture_frame(device, 0, -AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value, NULL)) {
						break;
					}
				}
				if (DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_MOVING_SOUTH) {
					/* allow for 1 step measurement error  */
					if (DEVICE_PRIVATE_DATA->drift < last_drift + last_drift / last_count) {
						double backlash = round(1000 * (last_drift - DEVICE_PRIVATE_DATA->drift)) / 1000;
						if (backlash < 0) {
							indigo_error("Warning: Negative backlash %.3fpx, set to 0", backlash);
							backlash = 0;
						}
						AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.value = AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.target = backlash;
					} else {
						AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.value = AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.target = 0;
						indigo_send_message(device, BUSY_PROPERTY, "Inconsistent backlash");
					}
					indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_MOVING_WEST;
				}
				break;
			}
			case INDIGO_GUIDER_PHASE_MOVING_WEST: {
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = 0;
				if (!guide_and_capture_frame(device, 0, 0, "Moving west")) {
					break;
				}
				/* we need more iterations closer to the pole */
				for (int i = 0; i < AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.value * 5; i++) {
					if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
						DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
						break;
					}
					if (!guide_and_capture_frame(device, AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value, 0, NULL)) {
						break;
					}
					/* even if we do not reach AGENT_GUIDER_SETTINGS_CAL_DRIFT it is ok. We are close enough to te pole and tracking is less sensitive to RA errors */
					if (DEVICE_PRIVATE_DATA->drift > AGENT_GUIDER_SETTINGS_CAL_DRIFT_ITEM->number.value || i+1 >= AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.value * 5) {
						last_drift = DEVICE_PRIVATE_DATA->drift;
						double ra_angle = atan2(-AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value, AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value);
						if (!AGENT_GUIDER_DEC_MODE_NONE_ITEM->sw.value) {
							double dif_p = PI - fabs(fabs(ra_angle - dec_angle + PI2) - PI);
							double dif_m = PI - fabs(fabs(ra_angle - dec_angle - PI2) - PI);
							//indigo_send_message(device, IDLE_PROPERTY, "ra angle = %g, dec angle = %g, dif_p = %g, dif_m = %g", 180.0 * ra_angle / M_PI, 180.0 * dec_angle / M_PI, dif_p, dif_m);
							if (dif_p < dif_m) {
								dec_angle -= PI2;
							} else {
								dec_angle += PI2;
								AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.value = AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.target = -AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM->number.target;
							}
							AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.value = AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.target = round(180 * atan2((sin(dec_angle) + sin(ra_angle)) / 2, (cos(dec_angle) + cos(ra_angle)) / 2) / PI);
						} else {
							AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.value = AGENT_GUIDER_SETTINGS_ANGLE_ITEM->number.target = round(180 * atan2(sin(ra_angle), cos(ra_angle)) / PI);
						}
						last_count = i + 1;
						AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value = AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.target = round(1000 * last_drift / (last_count * AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value)) / 1000;
						indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
						if (fabs(AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value) < 0.1) {
							indigo_send_message(device, BUSY_PROPERTY, "RA drift speed is too slow");
							DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
						} else {
							DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_MOVING_EAST;
						}
						break;
					}
				}
				break;
			}
			case INDIGO_GUIDER_PHASE_MOVING_EAST: {
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = 0;
				if (!guide_and_capture_frame(device, 0, 0, "Moving east")) {
					break;
				}
				for (int i = 0; i < last_count; i++) {
					if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
						DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
						break;
					}
					if (!guide_and_capture_frame(device, -AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value, 0, NULL)) {
						break;
					}
					indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
				}
				if (DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_MOVING_EAST) {
					/* Large periodoc error like in harmonic drive mounts can result in RA speed over or under estimation.
					 The average of West and East measured speeds should be the precise speed.
					 */
					last_drift = DEVICE_PRIVATE_DATA->drift;
					double east_speed = round(1000 * last_drift / (last_count * AGENT_GUIDER_SETTINGS_STEP_ITEM->number.value)) / 1000;
					/* West speed is already stored in AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM */
					INDIGO_DRIVER_DEBUG(DRIVER_NAME, "RA speeds: West = %.3lf px/sec, East = %.3lf px/sec", AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value, east_speed);
					AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value = AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.target = (east_speed + AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value) / 2;

					INDIGO_DRIVER_DEBUG(DRIVER_NAME, "RA speed (without PE) = %.3lf px/sec", AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value);
					indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_DONE;
				}
				break;
			}
			case INDIGO_GUIDER_PHASE_FAILED: {
				indigo_send_message(device, ALERT_PROPERTY, "Calibration failed");
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
				break;
			}
			case INDIGO_GUIDER_PHASE_DONE: {
				double pole_distance = 90 - fabs(AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.value);
				/* Declination is > 85deg or < -85deg */
				if (pole_distance < 5) {
					indigo_send_message(device, BUSY_PROPERTY, "Pole distance %.1f°. RA calibration may be off", pole_distance);
				}
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Calculated RA speed = %.3f, RA speed at equator = %.3f (cos_dec = %.3f)", AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value, AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value / DEVICE_PRIVATE_DATA->cos_dec, DEVICE_PRIVATE_DATA->cos_dec);
				AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value =
				AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.target = AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value / DEVICE_PRIVATE_DATA->cos_dec;
				AGENT_GUIDER_SETTINGS_SOP_ITEM->number.value =
				AGENT_GUIDER_SETTINGS_SOP_ITEM->number.target = AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.value;
				indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
				write_log_calibration(device);
				indigo_send_message(device, IDLE_PROPERTY, "Calibration complete");
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
				save_config(device);
				success = true;
				if (last_phase) {
					AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
				}
				break;
			}
			default:
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
				break;
		}
	}
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	// a success with another phase to follow publishes no completion and leaves a pending abort to abort_before_next_phase()
	bool finished = !success || last_phase;
	bool result = success;
	if (finished && AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		result = false;
	}
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	if (finished) {
		AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = false;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	close_log(device);
	allow_abort_by_mount_agent(device, false);
	return result;
}

typedef struct {
	const char *name;
	bool ra;
	double sign;
	int phase;
} ao_direction;

/* The AO calibration directions in the order they are measured; + = west and north, as for CORR_RA and CORR_DEC. */
static const ao_direction ao_directions[] = {
	{ "west", true, 1, INDIGO_GUIDER_PHASE_MOVING_WEST },
	{ "east", true, -1, INDIGO_GUIDER_PHASE_MOVING_EAST },
	{ "north", false, 1, INDIGO_GUIDER_PHASE_MOVING_NORTH },
	{ "south", false, -1, INDIGO_GUIDER_PHASE_MOVING_SOUTH }
};

/* Travel search step: AO_TRAVEL_STEP_FRACTION of the largest request, a whole number of quanta and at least one. */
static double ao_travel_step(indigo_device *device, bool ra) {
	double quantum = ra ? DEVICE_PRIVATE_DATA->ao_quantum_ra : DEVICE_PRIVATE_DATA->ao_quantum_dec;
	double step = AO_TRAVEL_STEP_FRACTION * (ra ? DEVICE_PRIVATE_DATA->ao_max_ra : DEVICE_PRIVATE_DATA->ao_max_dec);
	if (quantum > 0) {
		step = fmax(quantum, quantum * round(step / quantum));
	}
	return step;
}

/* Travel from centre in one direction, counted in confirmed steps. Only AO_LIMIT_CONFIRMATIONS consecutive ALERT moves
   establish the limit; an isolated ALERT or an unconfirmed move makes the measurement suspect and it is repeated. */
static bool measure_ao_travel(indigo_device *device, int direction, double *travel) {
	const ao_direction *d = ao_directions + direction;
	double step = ao_travel_step(device, d->ra);
	if (step <= 0) {
		indigo_send_message(device, ALERT_PROPERTY, "AO does not report its range (%s)", d->name);
		return false;
	}
	for (int attempt = 0; attempt <= AO_TRAVEL_RETRIES; attempt++) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			return false;
		}
		if (!ao_center(device)) {
			indigo_send_message(device, ALERT_PROPERTY, "AO centre failed");
			return false;
		}
		int confirmed = 0, alerts = 0;
		bool suspect = false, limit = false;
		for (int move = 0; move < AO_TRAVEL_MAX_MOVES; move++) {
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				return false;
			}
			ao_result result = ao_command(device, d->ra, d->sign * step);
			if (result == AO_OK) {
				if (alerts > 0) {
					suspect = true;
				}
				alerts = 0;
				confirmed++;
			} else if (result == AO_LIMIT) {
				if (++alerts >= AO_LIMIT_CONFIRMATIONS) {
					limit = true;
					break;
				}
			} else {
				// timeout or disconnect, the position is unknown
				suspect = true;
				break;
			}
		}
		if (!limit && !suspect) {
			indigo_send_message(device, ALERT_PROPERTY, "AO travel limit not found in %d moves (%s)", AO_TRAVEL_MAX_MOVES, d->name);
			return false;
		}
		if (!suspect) {
			*travel = confirmed * step;
			if (*travel == 0) {
				indigo_send_message(device, ALERT_PROPERTY, "AO does not move (%s)", d->name);
				return false;
			}
			return true;
		}
		indigo_send_message(device, BUSY_PROPERTY, "Suspect AO travel measurement (%s), repeating", d->name);
	}
	indigo_send_message(device, ALERT_PROPERTY, "AO travel measurement failed (%s)", d->name);
	return false;
}

/* Opposite directions of one axis that differ too much are measured once more. A difference that repeats is a real
   asymmetry and the smaller measurement of each direction is kept, one that does not fails the calibration. */
static bool check_ao_travel_axis(indigo_device *device, int positive, int negative, double *travel) {
	double step = ao_travel_step(device, ao_directions[positive].ra);
	double first_positive = travel[positive], first_negative = travel[negative];
	if (fabs(first_positive - first_negative) <= AO_TRAVEL_ASYMMETRY * fmax(first_positive, first_negative) + step) {
		return true;
	}
	double second_positive = 0, second_negative = 0;
	if (!measure_ao_travel(device, positive, &second_positive) || !measure_ao_travel(device, negative, &second_negative)) {
		return false;
	}
	if (fabs(second_positive - first_positive) <= step + AO_TRAVEL_REPEATABILITY * first_positive && fabs(second_negative - first_negative) <= step + AO_TRAVEL_REPEATABILITY * first_negative) {
		travel[positive] = fmin(first_positive, second_positive);
		travel[negative] = fmin(first_negative, second_negative);
		indigo_send_message(device, BUSY_PROPERTY, "AO travel is asymmetric: %s = %g, %s = %g units", ao_directions[positive].name, travel[positive], ao_directions[negative].name, travel[negative]);
		return true;
	}
	indigo_send_message(device, ALERT_PROPERTY, "AO travel measurement is not repeatable");
	return false;
}

/* Star position (px from the reference, as drift_x and drift_y) of one AO calibration frame and the middle of its exposure. */
typedef struct {
	double x, y, t;
} ao_sample;

/* Units rounded down to the quantum of the device, or to 0.001 units for one with fractional moves. */
static double ao_floor_units(double units, double quantum) {
	return quantum > 0 ? quantum * floor(units / quantum + 1e-9) : floor(1000 * units + 1e-9) / 1000;
}

static bool ao_selection_detection(indigo_device *device) {
	return AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value || AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM->sw.value;
}

static void ao_save_selection(indigo_device *device) {
	for (int i = 0; i < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
		DEVICE_PRIVATE_DATA->ao_selection[2 * i] = (AGENT_GUIDER_SELECTION_X_ITEM + 2 * i)->number.value;
		DEVICE_PRIVATE_DATA->ao_selection[2 * i + 1] = (AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i)->number.value;
	}
}

/* The selection back where the star was in the last centred frame, before the AO centre moves it back there. */
static void ao_restore_selection(indigo_device *device) {
	if (ao_selection_detection(device)) {
		for (int i = 0; i < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
			(AGENT_GUIDER_SELECTION_X_ITEM + 2 * i)->number.value = (AGENT_GUIDER_SELECTION_X_ITEM + 2 * i)->number.target = DEVICE_PRIVATE_DATA->ao_selection[2 * i];
			(AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i)->number.value = (AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i)->number.target = DEVICE_PRIVATE_DATA->ao_selection[2 * i + 1];
		}
		indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
	}
}

static bool ao_calibration_frame(indigo_device *device, ao_sample *sample) {
	write_log_record(device);
	double start = indigo_monotonic_time();
	if (!capture_and_process_frame(device)) {
		return false;
	}
	sample->x = DEVICE_PRIVATE_DATA->drift_x;
	sample->y = DEVICE_PRIVATE_DATA->drift_y;
	sample->t = start + AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.target / 2;
	return true;
}

/* A move of the AO by units in direction d from where it is, and one exposure there. */
static bool ao_calibration_point(indigo_device *device, const ao_direction *d, double units, ao_sample *sample) {
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		return false;
	}
	double confirmed = 0;
	if (ao_move(device, d->ra, d->sign * units, &confirmed) != AO_OK) {
		indigo_send_message(device, ALERT_PROPERTY, "AO move failed during calibration");
		return false;
	}
	if (!ao_calibration_frame(device, sample)) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->no_guiding_star) {
			indigo_send_message(device, ALERT_PROPERTY, "Guide star left the selection during AO calibration (%s), increase the selection radius or use Donuts or Centroid detection", d->name);
		}
		return false;
	}
	return true;
}

/* The centred frame that ends the series of direction after and starts the next one; the selection follows the star. */
static bool ao_calibration_centre(indigo_device *device, const char *after, ao_sample *centre) {
	if (!ao_center(device)) {
		indigo_send_message(device, ALERT_PROPERTY, "AO centre failed");
		return false;
	}
	ao_restore_selection(device);
	if (!ao_calibration_frame(device, centre)) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && DEVICE_PRIVATE_DATA->no_guiding_star) {
			indigo_send_message(device, ALERT_PROPERTY, "Guide star lost in the centred AO calibration frame after %s", after);
		}
		return false;
	}
	ao_save_selection(device);
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, "AO calibration centre after %s", after);
	return true;
}

/* One direction from the centred frame *centre: probes from AO_PROBE_FRACTION of the travel on, enlarged until the star
   moves AO_PROBE_MIN_MOVE px, estimate the response; three exposures at 1, 2 and 3 steps follow, each step within a third of
   the safe range and, with selection detection, moving the star at most AO_STEP_SELECTION_FRACTION of the selection radius.
   A centred frame ends the series. The star position interpolated between both centred frames at the time of each exposure
   is the drift, which is subtracted; the points must then lie on a line through the centre and v is the displacement (px) per
   signed AO unit. *centre becomes the closing frame and velocity the drift (px/s) between both, used for the next probes. */
static bool ao_calibration_direction(indigo_device *device, int direction, double travel, ao_sample *centre, double *velocity, double *k, double (*p)[2], double *v) {
	const ao_direction *d = ao_directions + direction;
	double quantum = d->ra ? DEVICE_PRIVATE_DATA->ao_quantum_ra : DEVICE_PRIVATE_DATA->ao_quantum_dec;
	double resolution = quantum > 0 ? quantum : 0.001;
	double largest = ao_floor_units(AO_SAFE_RANGE_FRACTION * travel / 3, quantum);
	if (largest <= 0) {
		indigo_send_message(device, ALERT_PROPERTY, "AO travel too small (%s)", d->name);
		return false;
	}
	double probe = fmin(largest, fmax(resolution, ao_floor_units(AO_PROBE_FRACTION * travel, quantum))), position = 0, shift = 0;
	ao_sample samples[4];
	while (true) {
		if (!ao_calibration_point(device, d, probe - position, samples)) {
			return false;
		}
		position = probe;
		double dt = samples[0].t - centre->t;
		shift = hypot(samples[0].x - centre->x - velocity[0] * dt, samples[0].y - centre->y - velocity[1] * dt);
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, "AO calibration %s probe %g units: %.2f px", d->name, probe, shift);
		if (shift >= AO_PROBE_MIN_MOVE || probe >= largest) {
			break;
		}
		probe = fmin(largest, fmax(probe + resolution, ao_floor_units(AO_PROBE_GROWTH * probe, quantum)));
	}
	double step = largest;
	if (ao_selection_detection(device) && shift > 0) {
		step = fmin(step, fmax(resolution, ao_floor_units(AO_STEP_SELECTION_FRACTION * AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value * probe / shift, quantum)));
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "AO calibration %s: probe %g units moved %.2f px, step %g units", d->name, probe, shift, step);
	k[0] = p[0][0] = p[0][1] = 0;
	for (int i = 1; i <= 3; i++) {
		if (!ao_calibration_point(device, d, i * step - position, samples + i)) {
			return false;
		}
		position = i * step;
		k[i] = d->sign * position;
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, "AO calibration %s %d/3", d->name, i);
	}
	ao_sample after;
	if (!ao_calibration_centre(device, d->name, &after)) {
		return false;
	}
	double span = after.t - centre->t;
	for (int i = 1; i <= 3; i++) {
		double f = span > 0 ? (samples[i].t - centre->t) / span : 0;
		p[i][0] = samples[i].x - (centre->x + f * (after.x - centre->x));
		p[i][1] = samples[i].y - (centre->y + f * (after.y - centre->y));
	}
	velocity[0] = span > 0 ? (after.x - centre->x) / span : 0;
	velocity[1] = span > 0 ? (after.y - centre->y) / span : 0;
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "AO calibration %s: drift %.2f, %.2f px in %.1f s", d->name, after.x - centre->x, after.y - centre->y, span);
	*centre = after;
	double kk = 0, kx = 0, ky = 0;
	for (int i = 1; i <= 3; i++) {
		kk += k[i] * k[i];
		kx += k[i] * p[i][0];
		ky += k[i] * p[i][1];
	}
	v[0] = kx / kk;
	v[1] = ky / kk;
	double moved = fabs(k[3]) * hypot(v[0], v[1]);
	if (moved < AO_MIN_CALIBRATION_MOVE) {
		indigo_send_message(device, ALERT_PROPERTY, "AO moves the star too little (%s): %.2f px", d->name, moved);
		return false;
	}
	double worst = 0;
	for (int i = 1; i <= 3; i++) {
		worst = fmax(worst, hypot(p[i][0] - k[i] * v[0], p[i][1] - k[i] * v[1]));
	}
	double allowed = AO_LINEARITY_ABS + AO_LINEARITY_REL * moved;
	if (worst > allowed) {
		indigo_send_message(device, ALERT_PROPERTY, "AO response is not linear (%s): %.2f px off the line, %.2f px allowed", d->name, worst, allowed);
		return false;
	}
	return true;
}

static bool ao_axes_are_perpendicular(const double v_ra[2], const double v_dec[2], double *angle) {
	// The unsigned angle is independent of response scale, image rotation and mirroring.
	double cross = v_ra[0] * v_dec[1] - v_ra[1] * v_dec[0];
	double dot = v_ra[0] * v_dec[0] + v_ra[1] * v_dec[1];
	*angle = atan2(fabs(cross), dot) * 180 / M_PI;
	return *angle >= 90 - AO_AXIS_ANGLE_TOLERANCE && *angle <= 90 + AO_AXIS_ANGLE_TOLERANCE;
}

/* AO calibration: travel from centre in all four directions, then the image displacement per AO unit on both axes, from
   the series C-W-C-E-C-N-C-S-C of centred frames C bracketing each direction (see ao_calibration_direction()).
   With last_phase false a successful calibration leaves AGENT_START_PROCESS BUSY for the next phase. */
static bool calibrate_ao(indigo_device *device, bool last_phase) {
	double travel[4] = { 0 }, k[4][4] = { { 0 } }, p[4][4][2] = { { { 0 } } }, v[4][2] = { { 0 } }, velocity[2] = { 0 };
	ao_sample centre = { 0 };
	bool travel_measured = false, accepted = false;
	DEVICE_PRIVATE_DATA->silence_warnings = false;
	AGENT_GUIDER_STATS_PHASE_ITEM->number.value = DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_INITIALIZING;
	AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_SNR_ITEM->number.value = AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	reset_ao_stats(device);
	AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	indigo_update_property(device, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, NULL);
	indigo_send_message(device, IDLE_PROPERTY, "AO calibration started");
	allow_abort_by_mount_agent(device, true);
	if (AGENT_GUIDER_ENABLE_LOGGING_FEATURE_ITEM->sw.value) {
		open_log(device);
		write_log_header(device, "AO Calibration");
		write_log_record(device);
	}
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
		check_selection(device);
	}
	DEVICE_PRIVATE_DATA->first_frame = true;
	// as calibrate() does with ANGLE and SPEED_*, a failed or aborted AO calibration leaves the AO not calibrated
	AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM->number.target = AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM->number.target = AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM->number.target = AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.target = AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.target = AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.target = AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.target = 0;
	indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
	while (DEVICE_PRIVATE_DATA->phase != INDIGO_GUIDER_PHASE_DONE && DEVICE_PRIVATE_DATA->phase != INDIGO_GUIDER_PHASE_FAILED) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
			break;
		}
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = DEVICE_PRIVATE_DATA->phase;
		if (DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_INITIALIZING) {
			if (!travel_measured) {
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, "Measuring AO travel");
				if (!measure_ao_travel(device, 0, travel + 0) || !measure_ao_travel(device, 1, travel + 1) || !check_ao_travel_axis(device, 0, 1, travel) || !measure_ao_travel(device, 2, travel + 2) || !measure_ao_travel(device, 3, travel + 3) || !check_ao_travel_axis(device, 2, 3, travel)) {
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
					continue;
				}
				indigo_send_message(device, IDLE_PROPERTY, "AO travel: N = %g, S = %g, E = %g, W = %g units", travel[2], travel[3], travel[1], travel[0]);
				travel_measured = true;
			}
			if (!ao_center(device)) {
				indigo_send_message(device, ALERT_PROPERTY, "AO centre failed");
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
				continue;
			}
			AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = 0;
			// the existing first frame and star loss handling may return to INITIALIZING, which repeats the reference frame only
			double start = indigo_monotonic_time();
			if (!guide_and_capture_frame(device, 0, 0, "AO reference frame")) {
				continue;
			}
			// the reference frame is the first centred frame, the star is at 0, 0 there
			centre = (ao_sample){ 0, 0, start + AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.target / 2 };
			velocity[0] = velocity[1] = 0;
			ao_save_selection(device);
			DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_MOVING_WEST;
			continue;
		}
		int direction = 0;
		while (direction < 4 && ao_directions[direction].phase != DEVICE_PRIVATE_DATA->phase) {
			direction++;
		}
		if (direction == 4 || !ao_calibration_direction(device, direction, travel[direction], &centre, velocity, k[direction], p[direction], v[direction])) {
			DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
		} else {
			DEVICE_PRIVATE_DATA->phase = direction == 3 ? INDIGO_GUIDER_PHASE_DONE : ao_directions[direction + 1].phase;
		}
	}
	if (DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_DONE) {
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_DONE;
		double v_ra[2] = { 0 }, v_dec[2] = { 0 };
		for (int axis = 0; axis < 2; axis++) {
			double *forward = v[2 * axis], *backward = v[2 * axis + 1];
			double difference = hypot(forward[0] - backward[0], forward[1] - backward[1]);
			if (difference > AO_AGREEMENT_REL * (hypot(forward[0], forward[1]) + hypot(backward[0], backward[1])) / 2) {
				indigo_send_message(device, ALERT_PROPERTY, "AO response differs between %s and %s", ao_directions[2 * axis].name, ao_directions[2 * axis + 1].name);
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
				break;
			}
			// both directions of the axis, with signed positions, fit one line through the centre
			double kk = 0, kx = 0, ky = 0;
			for (int d = 2 * axis; d <= 2 * axis + 1; d++) {
				for (int i = 1; i <= 3; i++) {
					kk += k[d][i] * k[d][i];
					kx += k[d][i] * p[d][i][0];
					ky += k[d][i] * p[d][i][1];
				}
			}
			double *axis_vector = axis == 0 ? v_ra : v_dec;
			axis_vector[0] = kx / kk;
			axis_vector[1] = ky / kk;
		}
		if (DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_DONE) {
			double axis_angle;
			if (!ao_axes_are_perpendicular(v_ra, v_dec, &axis_angle)) {
				indigo_send_message(device, ALERT_PROPERTY, "AO axes are not perpendicular: %.2f° (expected 80° to 100°)", axis_angle);
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
			}
		}
		if (DEVICE_PRIVATE_DATA->phase == INDIGO_GUIDER_PHASE_DONE) {
			double ra_angle = atan2(-v_ra[1], v_ra[0]);
			double dec_angle = atan2(-v_dec[1], v_dec[0]);
			// positive when the Dec axis is 90 degrees counterclockwise from the RA axis (y up), negative when mirrored
			double mirror = v_ra[0] * -v_dec[1] - -v_ra[1] * v_dec[0] >= 0 ? 1 : -1;
			dec_angle -= mirror * PI2;
			double angle = round(10 * 180 * atan2((sin(ra_angle) + sin(dec_angle)) / 2, (cos(ra_angle) + cos(dec_angle)) / 2) / PI) / 10;
			if (angle <= -180) {
				angle += 360;
			}
			if (!ao_center(device)) {
				indigo_send_message(device, ALERT_PROPERTY, "AO centre failed");
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_FAILED;
			} else {
				AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM->number.target = angle;
				AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM->number.target = round(10000 * hypot(v_ra[0], v_ra[1])) / 10000;
				AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM->number.target = mirror * round(10000 * hypot(v_dec[0], v_dec[1])) / 10000;
				AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.target = travel[0];
				AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.target = travel[1];
				AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.target = travel[2];
				AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.value = AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.target = travel[3];
				indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
				write_log_ao_calibration(device);
				indigo_send_message(device, IDLE_PROPERTY, "AO calibration complete");
				save_config(device);
				accepted = true;
			}
		}
	}
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	bool aborted = AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE;
	if (!accepted) {
		if (aborted) {
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		}
		ao_request_center(device);
		indigo_send_message(device, ALERT_PROPERTY, "AO calibration failed");
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_FAILED;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = false;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	} else if (last_phase) {
		// an abort that came during the final centre does not undo the saved calibration, as in calibrate()
		if (aborted) {
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		}
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = false;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	}
	// accepted with another phase to follow: nothing is published and a pending abort is left to abort_before_next_phase()
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	close_log(device);
	allow_abort_by_mount_agent(device, false);
	return accepted;
}

static double nominal_guide_cycle_time(indigo_device *device) {
	return AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM->number.target + AGENT_GUIDER_SETTINGS_DELAY_ITEM->number.target;
}

/* Update the smoothed guide cycle time from the duration the last cycle actually took.
   get_guide_cycle_time() hands that estimate to the correction algorithms. */
static void update_guide_cycle_time(indigo_device *device, double sample) {
	double nominal = nominal_guide_cycle_time(device);
	if (sample < nominal) {
		sample = nominal;
	}
	double current = DEVICE_PRIVATE_DATA->guide_cycle_time;
	bool settings_changed = fabs(nominal - DEVICE_PRIVATE_DATA->guide_cycle_nominal) > 0.001;

	bool outlier = current > 0 && !settings_changed && (sample > GUIDE_CYCLE_TIME_OUTLIER_FACTOR * current || GUIDE_CYCLE_TIME_OUTLIER_FACTOR * sample < current);
	if (outlier && DEVICE_PRIVATE_DATA->guide_cycle_rejects < GUIDE_CYCLE_TIME_MAX_REJECTS) {
		DEVICE_PRIVATE_DATA->guide_cycle_rejects++;
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Guide cycle time sample = %.3fs rejected (estimate = %.3fs, reject %d)", sample, current, DEVICE_PRIVATE_DATA->guide_cycle_rejects);
		return;
	}
	DEVICE_PRIVATE_DATA->guide_cycle_rejects = 0;
	DEVICE_PRIVATE_DATA->guide_cycle_nominal = nominal;
	/* re-seed on the first sample, on a settings change, and on an outlier that survived GUIDE_CYCLE_TIME_MAX_REJECTS rejections */
	if (current <= 0 || settings_changed || outlier) {
		DEVICE_PRIVATE_DATA->guide_cycle_time = sample;
	} else {
		DEVICE_PRIVATE_DATA->guide_cycle_time = current + GUIDE_CYCLE_TIME_SMOOTHING * (sample - current);
	}
	INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Guide cycle time sample = %.3fs, smoothed = %.3fs, nominal = %.3fs", sample, DEVICE_PRIVATE_DATA->guide_cycle_time, nominal);
}

static double get_guide_cycle_time(indigo_device *device) {
	double nominal = nominal_guide_cycle_time(device);
	double measured = DEVICE_PRIVATE_DATA->guide_cycle_time;
	return measured > nominal ? measured : nominal;
}

static bool guide(indigo_device *device) {
	if (AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value == 0 || fabs(AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.value) > 89) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_GUIDING_ITEM->sw.value = false;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		if (AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value == 0) {
			indigo_send_message(device, ALERT_PROPERTY, "Guiding failed (not calibrated)");
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Guiding failed (too close to the pole)");
		}
		return false;
	}
	indigo_send_message(device, IDLE_PROPERTY, "Guiding started");
	DEVICE_PRIVATE_DATA->silence_warnings = false;
	AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_GUIDING;
	AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_SNR_ITEM->number.value = AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	DEVICE_PRIVATE_DATA->rmse_ra_threshold = DEVICE_PRIVATE_DATA->rmse_dec_threshold = 0;
	allow_abort_by_mount_agent(device, true);
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
		check_selection(device);
		DEVICE_PRIVATE_DATA->stars_used_at_start = usable_star_count(device);
	}
	double prev_correction_dec = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target = 0;
	indigo_update_property(device, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, NULL);
	DEVICE_PRIVATE_DATA->rmse_ra_sum = DEVICE_PRIVATE_DATA->rmse_dec_sum = DEVICE_PRIVATE_DATA->rmse_ra_s_sum = DEVICE_PRIVATE_DATA->rmse_dec_s_sum = DEVICE_PRIVATE_DATA->rmse_count = 0;
	DEVICE_PRIVATE_DATA->corr_resp_count = DEVICE_PRIVATE_DATA->corr_resp_head = 0;
	DEVICE_PRIVATE_DATA->guide_cycle_time = DEVICE_PRIVATE_DATA->guide_cycle_nominal = 0;
	DEVICE_PRIVATE_DATA->guide_cycle_rejects = 0;
	AGENT_GUIDER_STATS_CORR_RESPONSE_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RESPONSE_DEC_ITEM->number.value = 0;
	DEVICE_PRIVATE_DATA->hysteresis_prev_drift_ra = DEVICE_PRIVATE_DATA->hysteresis_prev_drift_dec = 0;
	memset(&DEVICE_PRIVATE_DATA->trend_ra, 0, sizeof(DEVICE_PRIVATE_DATA->trend_ra));
	memset(&DEVICE_PRIVATE_DATA->trend_dec, 0, sizeof(DEVICE_PRIVATE_DATA->trend_dec));
	memset(&DEVICE_PRIVATE_DATA->resist_switch_dec, 0, sizeof(DEVICE_PRIVATE_DATA->resist_switch_dec));
	DEVICE_PRIVATE_DATA->resist_switch_dec.count = INDIGO_RESIST_SWITCH_HISTORY_SIZE;
	/* Only the model of the selected mode takes part in this session; the other
	   one keeps its stop time, so its next start still measures the whole time
	   the worm has turned since it last guided. */
	guider_gp_state *gp = active_gp(device);
	if (gp != NULL && gp->model == NULL) {
		gp->model = indigo_gp_guider_create();
	}
	/* Decide whether to retain the learned Predictive PEC / Multi Kernel GP
	   model across a stop/restart. Retain only with a known, unchanged side of
	   pier; if the mount feeds no usable pointing info (SOP = 0) the RA is
	   passed as unknown which forces a reset (the safe default). */
	if (gp != NULL && gp->model != NULL) {
		bool mkgp = AGENT_GUIDER_CORRECTION_MODE_RA_MKGP_ITEM->sw.value;
		int sop = (int)AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.value;
		double ra = (sop != 0) ? AGENT_GUIDER_MOUNT_COORDINATES_RA_ITEM->number.value : NAN;
		double retain_pct = (mkgp ? AGENT_GUIDER_SETTINGS_MKGP_RETAIN_MODEL_RA_ITEM : AGENT_GUIDER_SETTINGS_PPEC_RETAIN_MODEL_RA_ITEM)->number.value;
		bool retained = indigo_gp_guider_session_start(gp->model, ra, sop, retain_pct);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "%s model %s on guiding start (RA = %.4f h, SOP = %d)", mkgp ? "Multi Kernel GP" : "Predictive PEC", retained ? "retained" : "reset", ra, sop);
	}
	update_gp_stats(device);
	if (AGENT_GUIDER_ENABLE_LOGGING_FEATURE_ITEM->sw.value) {
		open_log(device);
		write_log_header(device, "Guiding");
		write_log_record(device);
	}
	DEVICE_PRIVATE_DATA->first_frame = true;
	while (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		double cycle_start = indigo_monotonic_time();
		if (!capture_and_process_frame(device)) {
			if (DEVICE_PRIVATE_DATA->no_guiding_star) {
				if (DEVICE_PRIVATE_DATA->first_frame) {
					AGENT_GUIDER_STATS_FRAME_ITEM->number.value = 0;
					DEVICE_PRIVATE_DATA->first_frame = false;
					DEVICE_PRIVATE_DATA->silence_warnings = true;
					if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
						clear_selection(device);
						if (!find_stars(device) || !select_stars(device)) {
							indigo_send_message(device, ALERT_PROPERTY, "No guide stars found");
							break;
						}
						DEVICE_PRIVATE_DATA->stars_used_at_start = usable_star_count(device);
					} else {
						break;
					}
				} else if (AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM->sw.value) {
					indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
					break;
				} else if (AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value) {
					if (!DEVICE_PRIVATE_DATA->silence_warnings) {
						indigo_send_message(device, BUSY_PROPERTY, "Pausing and waiting for stars to reappear");
					}
					indigo_usleep(1000000);
					DEVICE_PRIVATE_DATA->silence_warnings = true;
				} else if (AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM->sw.value) {
					DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_INITIALIZING;
					if (AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
						if (!DEVICE_PRIVATE_DATA->silence_warnings) {
							indigo_send_message(device, BUSY_PROPERTY, "Resetting and waiting for stars to reappear");
						}
						DEVICE_PRIVATE_DATA->silence_warnings = true;
						while (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && (!capture_and_process_frame(device) || DEVICE_PRIVATE_DATA->no_guiding_star)) {
							indigo_usleep(1000000);
						}
					} else {
						int min_usable_stars = 1;
						if (AGENT_GUIDER_RESET_ON_GUIDING_ERROR_WAIT_ALL_STARS_ITEM->sw.value) {
							min_usable_stars = DEVICE_PRIVATE_DATA->stars_used_at_start;
						}
						if (!DEVICE_PRIVATE_DATA->silence_warnings) {
							indigo_send_message(device, BUSY_PROPERTY, "Resetting and waiting for %d %s to reappear", min_usable_stars, min_usable_stars == 1 ? "star" : "stars");
						}
						restore_subframe(device);
						clear_selection(device);
						DEVICE_PRIVATE_DATA->silence_warnings = true;
						while (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && (!capture_frame(device) || !find_stars(device) || min_usable_stars > select_stars(device))) {
							indigo_usleep(1000000);
						}
					}
					AGENT_GUIDER_STATS_FRAME_ITEM->number.value = 0;
				}
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
				continue;
			} else {
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
				break;
			}
		} else {
			if (AGENT_GUIDER_STATS_FRAME_ITEM->number.value == 1 && !DEVICE_PRIVATE_DATA->autosubframing && AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value == 1) {
				if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
					if (select_subframe(device)) {
						AGENT_GUIDER_STATS_FRAME_ITEM->number.value = 0;
					}
				}
			}
		}
		DEVICE_PRIVATE_DATA->first_frame = false;
		if (DEVICE_PRIVATE_DATA->silence_warnings) {
			indigo_send_message(device, BUSY_PROPERTY, "Guiding recovered");
			DEVICE_PRIVATE_DATA->silence_warnings = false;
		}
		/* consume a user-requested Predictive PEC / Multi Kernel GP reset here, on
		   the worker thread, so it never races indigo_gp_guider_response() */
		if (gp != NULL && gp->reset_requested) {
			reset_gp_model(device, gp == &DEVICE_PRIVATE_DATA->mkgp_ra);
			if (gp == &DEVICE_PRIVATE_DATA->mkgp_ra) {
				indigo_update_property(device, AGENT_GUIDER_RESET_MKGP_PROPERTY, "Multi Kernel GP model reset");
			} else {
				indigo_update_property(device, AGENT_GUIDER_RESET_PPEC_PROPERTY, "Predictive PEC model reset");
			}
		}
		double angle = -PI * get_rotation_angle(device) / 180;
		double sin_angle = sin(angle);
		double cos_angle = cos(angle);
		double pix_scale_x = CCD_LENS_FOV_PIXEL_SCALE_WIDTH_ITEM->number.value * 3600;
		double pix_scale_y = CCD_LENS_FOV_PIXEL_SCALE_HEIGHT_ITEM->number.value * 3600;
		double min_error = AGENT_GUIDER_SETTINGS_MIN_ERR_ITEM->number.value;
		double min_pulse = AGENT_GUIDER_SETTINGS_MIN_PULSE_ITEM->number.value;
		double max_pulse = AGENT_GUIDER_SETTINGS_MAX_PULSE_ITEM->number.value;
		double drift_ra = DEVICE_PRIVATE_DATA->drift_x * cos_angle + DEVICE_PRIVATE_DATA->drift_y * sin_angle;
		double drift_dec = DEVICE_PRIVATE_DATA->drift_x * sin_angle - DEVICE_PRIVATE_DATA->drift_y * cos_angle;
		double drift_ra_s = DEVICE_PRIVATE_DATA->drift_x * cos_angle * pix_scale_x + DEVICE_PRIVATE_DATA->drift_y * sin_angle * pix_scale_y;
		double drift_dec_s = DEVICE_PRIVATE_DATA->drift_x * sin_angle * pix_scale_x - DEVICE_PRIVATE_DATA->drift_y * cos_angle * pix_scale_y;
		double avg_drift_ra = DEVICE_PRIVATE_DATA->avg_drift_x * cos_angle + DEVICE_PRIVATE_DATA->avg_drift_y * sin_angle;
		double avg_drift_dec = DEVICE_PRIVATE_DATA->avg_drift_x * sin_angle - DEVICE_PRIVATE_DATA->avg_drift_y * cos_angle;
		AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value = round(1000 * drift_ra) / 1000;
		AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value = round(1000 * drift_dec) / 1000;
		AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value = round(1000 * drift_ra_s) / 1000;
		AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value = round(1000 * drift_dec_s) / 1000;
		/* Always feed linear-trend history so the trend is built from every frame,
		   regardless of whether the drift is above the correction threshold. */
		if (AGENT_GUIDER_CORRECTION_MODE_RA_LINEAR_TREND_ITEM->sw.value) {
			indigo_guider_linear_trend_push(drift_ra, &DEVICE_PRIVATE_DATA->trend_ra);
		}
		if (AGENT_GUIDER_CORRECTION_MODE_DEC_LINEAR_TREND_ITEM->sw.value) {
			indigo_guider_linear_trend_push(drift_dec, &DEVICE_PRIVATE_DATA->trend_dec);
		}
		if (AGENT_GUIDER_CORRECTION_MODE_DEC_RESIST_SWITCH_ITEM->sw.value) {
			indigo_guider_resist_switch_push(drift_dec, &DEVICE_PRIVATE_DATA->resist_switch_dec);
		}
		double correction_ra = 0, correction_dec = 0;
		double max_safe_correction = AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value * SAFE_RADIUS_FACTOR;
		// RA correction
		if (AGENT_GUIDER_CORRECTION_MODE_RA_PI_ITEM->sw.value) {
			correction_ra = indigo_guider_pi_response(AGENT_GUIDER_SETTINGS_AGG_RA_ITEM->number.value / 100, AGENT_GUIDER_SETTINGS_I_GAIN_RA_ITEM->number.value, get_guide_cycle_time(device), min_error, drift_ra, avg_drift_ra);
		} else if (AGENT_GUIDER_CORRECTION_MODE_RA_HYSTERESIS_ITEM->sw.value) {
			correction_ra = indigo_guider_hysteresis_response(AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_RA_ITEM->number.value / 100, AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_RA_ITEM->number.value / 100, min_error, drift_ra, &DEVICE_PRIVATE_DATA->hysteresis_prev_drift_ra);
		} else if (AGENT_GUIDER_CORRECTION_MODE_RA_LINEAR_TREND_ITEM->sw.value) {
			correction_ra = indigo_guider_linear_trend_response(AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_RA_ITEM->number.value / 100, min_error, drift_ra, &DEVICE_PRIVATE_DATA->trend_ra);
		} else if (gp != NULL && gp->model != NULL) {
			/* With period 0 the worm period is estimated online from the default;
			   with a fixed period > 0 the estimate is still refined (allowed to drift)
			   unless the fixed-period item is set, in which case it is held constant.
			 */
			/* Multi Kernel GP adds a second periodic stage for a further gear
			   stage. Plain Predictive PEC leaves it disabled, so selecting that
			   mode gives exactly the single-kernel behaviour. Each mode takes its
			   tuning from its own settings items and has its own statistics.
			   Both stages take the same 0 = auto convention; note a stage only
			   engages if its spectral line is actually strong enough, whatever
			   the user asks. */
			bool mkgp = AGENT_GUIDER_CORRECTION_MODE_RA_MKGP_ITEM->sw.value;
			double reactive_gain = (mkgp ? AGENT_GUIDER_SETTINGS_MKGP_REACTIVE_GAIN_RA_ITEM : AGENT_GUIDER_SETTINGS_PPEC_REACTIVE_GAIN_RA_ITEM)->number.value;
			double prediction_gain = (mkgp ? AGENT_GUIDER_SETTINGS_MKGP_PRED_GAIN_RA_ITEM : AGENT_GUIDER_SETTINGS_PPEC_PRED_GAIN_RA_ITEM)->number.value;
			double period = (mkgp ? AGENT_GUIDER_SETTINGS_MKGP_PERIOD_RA_ITEM : AGENT_GUIDER_SETTINGS_PPEC_PERIOD_RA_ITEM)->number.value;
			bool period_fixed = (mkgp ? AGENT_GUIDER_SETTINGS_MKGP_PERIOD_FIXED_RA_ITEM : AGENT_GUIDER_SETTINGS_PPEC_PERIOD_FIXED_RA_ITEM)->number.value > 0.5;
			double period2 = AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_RA_ITEM->number.value;
			bool period2_fixed = AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_FIXED_RA_ITEM->number.value > 0.5;
			indigo_gp_guider_set_parameters(gp->model, reactive_gain / 100, prediction_gain / 100, min_error);
			indigo_gp_guider_set_stage(gp->model, 0, true, period <= 0 || !period_fixed, period);
			indigo_gp_guider_set_stage(gp->model, 1, mkgp, period2 <= 0 || !period2_fixed, mkgp ? period2 : 0);
			/* The horizon the feed-forward term must cover is the real guiding period, not the nominal exposure + delay. */
			double time_step = get_guide_cycle_time(device);
			correction_ra = indigo_gp_guider_response(gp->model, drift_ra, AGENT_GUIDER_STATS_SNR_ITEM->number.value, time_step);
			update_gp_stats(device);
		} else {
			// should not happen, but just a safety measure fallback to PI if no RA correction mode is selected
			correction_ra = indigo_guider_pi_response(AGENT_GUIDER_SETTINGS_AGG_RA_ITEM->number.value / 100, AGENT_GUIDER_SETTINGS_I_GAIN_RA_ITEM->number.value, get_guide_cycle_time(device), min_error, drift_ra, avg_drift_ra);
		}
		if (correction_ra != 0) {
			/* Limit correction_ra, so that we will not lose the stars in the selection if we apply it and let the next cycle complete it */
			if ((AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value || AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM->sw.value) && (fabs(correction_ra) > max_safe_correction)) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "RA correction = %.4fpx will lose stars with radius = %.2fpx, reduced RA correction = %.4fpx", correction_ra, AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value, copysign(1.0, correction_ra) * max_safe_correction);
				correction_ra = copysign(1.0, correction_ra) * max_safe_correction;
			}
			correction_ra = correction_ra / (AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value * DEVICE_PRIVATE_DATA->cos_dec);
			if (correction_ra > max_pulse) {
				correction_ra = max_pulse;
			} else if (correction_ra < -max_pulse) {
				correction_ra = -max_pulse;
			} else if (fabs(correction_ra) < min_pulse) {
				correction_ra = 0;
			}
		}
		// Dec correction
		/* Dec speed is read once per cycle, so that the zero check, the Dec correction and the backlash below use the same value; get_dec_speed() reads the property and applies the meridian flip reversal */
		double speed_dec = get_dec_speed(device);
		if (AGENT_GUIDER_CORRECTION_MODE_DEC_PI_ITEM->sw.value) {
			correction_dec = indigo_guider_pi_response(AGENT_GUIDER_SETTINGS_AGG_DEC_ITEM->number.value / 100, AGENT_GUIDER_SETTINGS_I_GAIN_DEC_ITEM->number.value, get_guide_cycle_time(device), min_error, drift_dec, avg_drift_dec);
		} else if (AGENT_GUIDER_CORRECTION_MODE_DEC_HYSTERESIS_ITEM->sw.value) {
			correction_dec = indigo_guider_hysteresis_response(AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_DEC_ITEM->number.value / 100, AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_DEC_ITEM->number.value / 100, min_error, drift_dec, &DEVICE_PRIVATE_DATA->hysteresis_prev_drift_dec);
		} else if (AGENT_GUIDER_CORRECTION_MODE_DEC_RESIST_SWITCH_ITEM->sw.value) {
			correction_dec = indigo_guider_resist_switch_response(AGENT_GUIDER_SETTINGS_RESIST_SWITCH_AGG_DEC_ITEM->number.value / 100, AGENT_GUIDER_SETTINGS_RESIST_SWITCH_FAST_THRSH_DEC_ITEM->number.value, min_error, &DEVICE_PRIVATE_DATA->resist_switch_dec);
		} else if (AGENT_GUIDER_CORRECTION_MODE_DEC_LINEAR_TREND_ITEM->sw.value) {
			correction_dec = indigo_guider_linear_trend_response(AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_DEC_ITEM->number.value / 100, min_error, drift_dec, &DEVICE_PRIVATE_DATA->trend_dec);
		} else {
			// should not happen, but just a safety measure fallback to PI if no Dec correction mode is selected
			correction_dec = indigo_guider_pi_response(AGENT_GUIDER_SETTINGS_AGG_DEC_ITEM->number.value / 100, AGENT_GUIDER_SETTINGS_I_GAIN_DEC_ITEM->number.value, get_guide_cycle_time(device), min_error, drift_dec, avg_drift_dec);
		}
		if (correction_dec != 0) {
			/* Limit correction_dec, so that we will not lose the stars in the selection if we apply it and let the next cycle complete it */
			if ((AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value || AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM->sw.value) && (fabs(correction_dec) > max_safe_correction)) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dec correction = %.4fpx will lose stars with radius = %.2fpx, reduced Dec correction = %.4fpx", correction_dec, AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value, copysign(1.0, correction_dec) * max_safe_correction);
				correction_dec = copysign(1.0, correction_dec) * max_safe_correction;
			}
			if (speed_dec == 0) {
				/* Dec correction / Dec speed would be infinite, as in guide_ao() no Dec pulse is sent */
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dec speed is 0px/s, no Dec correction applied: correction_dec = %.4fpx", correction_dec);
				correction_dec = 0;
			} else {
				correction_dec = correction_dec / speed_dec;
			}
			if (correction_dec > max_pulse) {
				correction_dec = max_pulse;
			} else if (correction_dec < -max_pulse) {
				correction_dec = -max_pulse;
			} else if (fabs(correction_dec) < min_pulse) {
				correction_dec = 0;
			}
		}
		if (AGENT_GUIDER_DEC_MODE_NONE_ITEM->sw.value) {
			correction_dec = 0;
		} else if (AGENT_GUIDER_DEC_MODE_NORTH_ITEM->sw.value && correction_dec < 0) {
			correction_dec = 0;
		} else if (AGENT_GUIDER_DEC_MODE_SOUTH_ITEM->sw.value && correction_dec > 0) {
			correction_dec = 0;
		}
		AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = round(1000 * correction_ra) / 1000;
		AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = round(1000 * correction_dec) / 1000;
		/* Apply DEC backlash. It is after AGENT_GUIDER_STATS_CORR_DEC_ITEM assignment, so that it will not show on the correction graph. */
		if (AGENT_GUIDER_APPLY_DEC_BACKLASH_ENABLED_ITEM->sw.value) {
			if ((prev_correction_dec <= 0 && correction_dec <= 0) || (prev_correction_dec >= 0 && correction_dec >= 0)) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "(-) No Dec backlash applied: prev_correction_dec = %.3fs, correction_dec = %.3fs", prev_correction_dec, correction_dec);
			} else if (AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.value == 0) {
				/* Backlash / Dec speed would be zero. speed_dec cannot be 0 here: for a zero speed_dec the Dec correction above is set to 0, so the first branch is taken, and the division below uses the same speed_dec value. */
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "(-) No Dec backlash applied: Dec backlash is 0");
			} else {
				double backlash = fabs(AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.value / speed_dec);
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "(+) Dec backlash applied: prev_correction_dec = %.3fs, correction_dec = %.3fs, backlash = %.3fs", prev_correction_dec, correction_dec, backlash);
				/* apply backlash only if correction_dec != 0 (+0 or -0 are excluded too) */
				if (correction_dec > 0) {
					correction_dec += backlash;
				} else if (correction_dec < 0) {
					correction_dec -= backlash;
				}
				INDIGO_DRIVER_DEBUG(DRIVER_NAME, "(+) correction_dec + backlash = %.3fs", correction_dec);
			}
		}
		/* save current dec correction as previous dec correction only if it will be applied */
		/* It is saved regardless if BL is applied or not because we need to be able to turn BL on and off any time */
		if (fabs(correction_dec) > 0) {
			prev_correction_dec = correction_dec;
		}
		if (pulse_guide(device, correction_ra, correction_dec) != INDIGO_OK_STATE) {
			if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
				break;
			}
			if (AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value) {
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
				for (int i = 0; i < 10 && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE; i++) {
					indigo_usleep(100000);
				}
				// Measure a fresh frame before attempting another correction.
				continue;
			}
			AGENT_START_PROCESS_PROPERTY->state = AGENT_START_PROCESS_PROPERTY->state == INDIGO_OK_STATE ? INDIGO_OK_STATE : INDIGO_ALERT_STATE;
			break;
		}
		/* Snapshot once so both the branch selection and the settle check below
		   see the same value within a single frame iteration. Fixes race with the timer-thread
		   property handler that sets DITHERING concurrently.
		*/
		int dithering_active = IS_DITHERING;
		if (dithering_active == 0) {
			DEVICE_PRIVATE_DATA->rmse_ra_sum += drift_ra * drift_ra;
			DEVICE_PRIVATE_DATA->rmse_dec_sum += drift_dec * drift_dec;
			DEVICE_PRIVATE_DATA->rmse_ra_s_sum += drift_ra_s * drift_ra_s;
			DEVICE_PRIVATE_DATA->rmse_dec_s_sum += drift_dec_s * drift_dec_s;
			DEVICE_PRIVATE_DATA->rmse_count++;
			/* Feed the correction-response ring buffers with this frame's residual, in pixels and
			   arcsec (dithering frames are intentional offsets, so they are excluded). */
			DEVICE_PRIVATE_DATA->corr_resp_ra[DEVICE_PRIVATE_DATA->corr_resp_head] = drift_ra;
			DEVICE_PRIVATE_DATA->corr_resp_dec[DEVICE_PRIVATE_DATA->corr_resp_head] = drift_dec;
			DEVICE_PRIVATE_DATA->corr_resp_ra_s[DEVICE_PRIVATE_DATA->corr_resp_head] = drift_ra_s;
			DEVICE_PRIVATE_DATA->corr_resp_dec_s[DEVICE_PRIVATE_DATA->corr_resp_head] = drift_dec_s;
			DEVICE_PRIVATE_DATA->corr_resp_head = (DEVICE_PRIVATE_DATA->corr_resp_head + 1) % INDIGO_CORR_RESPONSE_WINDOW;
			if (DEVICE_PRIVATE_DATA->corr_resp_count < INDIGO_CORR_RESPONSE_WINDOW) {
				DEVICE_PRIVATE_DATA->corr_resp_count++;
			}
		} else {
			DEVICE_PRIVATE_DATA->rmse_ra_sum = DEVICE_PRIVATE_DATA->rmse_dec_sum = DEVICE_PRIVATE_DATA->rmse_ra_s_sum = DEVICE_PRIVATE_DATA->rmse_dec_s_sum = 0;
			/* We use RMSE moving average during dithering over the last AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM frames to determine
			   when it settles.
			   NB: We need a moving average because the first frames after dithering starts have large deviations and it will take
			   a lot of frames for RMSE to drop below the threshold. Way more than the timeout.
			*/
			if (DEVICE_PRIVATE_DATA->rmse_count > (unsigned long)AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value) {
				DEVICE_PRIVATE_DATA->rmse_count = 0;
			}
			if (DEVICE_PRIVATE_DATA->rmse_count < AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value) {
				DEVICE_PRIVATE_DATA->rmse_count++;
			}
			int count = (int)DEVICE_PRIVATE_DATA->rmse_count;
			if (count > MAX_STACK) {
				count = MAX_STACK;
			}
			for (int i = 0; i < count; i++) {
				double drift_ra_i =  DEVICE_PRIVATE_DATA->stack_x[i] * cos_angle + DEVICE_PRIVATE_DATA->stack_y[i] * sin_angle;
				double drift_dec_i = DEVICE_PRIVATE_DATA->stack_x[i] * sin_angle - DEVICE_PRIVATE_DATA->stack_y[i] * cos_angle;
				DEVICE_PRIVATE_DATA->rmse_ra_sum += drift_ra_i * drift_ra_i;
				DEVICE_PRIVATE_DATA->rmse_dec_sum += drift_dec_i * drift_dec_i;
				double drift_ra_s_i = DEVICE_PRIVATE_DATA->stack_x[i] * cos_angle * pix_scale_x + DEVICE_PRIVATE_DATA->stack_y[i] * sin_angle * pix_scale_y;
				double drift_dec_s_i = DEVICE_PRIVATE_DATA->stack_x[i] * sin_angle * pix_scale_x - DEVICE_PRIVATE_DATA->stack_y[i] * cos_angle * pix_scale_y;
				DEVICE_PRIVATE_DATA->rmse_ra_s_sum += drift_ra_s_i * drift_ra_s_i;
				DEVICE_PRIVATE_DATA->rmse_dec_s_sum += drift_dec_s_i * drift_dec_s_i;
			}
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dithering frames in stack = %lu, stack size = %d", DEVICE_PRIVATE_DATA->rmse_count, (int)AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value);
		}
		double rmse_ra = round(1000 * sqrt(DEVICE_PRIVATE_DATA->rmse_ra_sum / DEVICE_PRIVATE_DATA->rmse_count)) / 1000;
		double rmse_dec = round(1000 * sqrt(DEVICE_PRIVATE_DATA->rmse_dec_sum / DEVICE_PRIVATE_DATA->rmse_count)) / 1000;
		if (dithering_active != 0) { /* During dithering, RMSE values are used to determine when it settles. Do not show them to the user. */
			bool dithering_finished = false;
			if (AGENT_GUIDER_DEC_MODE_BOTH_ITEM->sw.value) {
				if (DEVICE_PRIVATE_DATA->rmse_ra_threshold > 0 && DEVICE_PRIVATE_DATA->rmse_dec_threshold > 0) {
					dithering_finished = DEVICE_PRIVATE_DATA->rmse_count >= AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value && rmse_ra < DEVICE_PRIVATE_DATA->rmse_ra_threshold && rmse_dec < DEVICE_PRIVATE_DATA->rmse_dec_threshold;
				} else {
					dithering_finished = DEVICE_PRIVATE_DATA->rmse_count >= AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value;
				}
			} else {
				if (DEVICE_PRIVATE_DATA->rmse_ra_threshold > 0) {
					dithering_finished = DEVICE_PRIVATE_DATA->rmse_count >= AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value && rmse_ra < DEVICE_PRIVATE_DATA->rmse_ra_threshold;
				} else {
					dithering_finished = DEVICE_PRIVATE_DATA->rmse_count >= AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value;
				}
			}
			if (dithering_finished) {
				AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
			} else {
				AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = fmax(rmse_ra, rmse_dec);
			}
		} else { /* Not dithering, just update RMSE values as usual. */
			/* Long-term (session-cumulative) RMSE in pixels and arcsec. */
			AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value = rmse_ra;
			AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value = rmse_dec;
			AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value = round(1000 * sqrt(DEVICE_PRIVATE_DATA->rmse_ra_s_sum / DEVICE_PRIVATE_DATA->rmse_count)) / 1000;
			AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value = round(1000 * sqrt(DEVICE_PRIVATE_DATA->rmse_dec_s_sum / DEVICE_PRIVATE_DATA->rmse_count)) / 1000;
			/* Short-term RMSE: sliding-window RMSE over the last (up to INDIGO_CORR_RESPONSE_WINDOW)
			   non-dithering residuals held in the correction-response ring buffers (unfiltered), in
			   pixels and arcsec. More sensitive to recent guiding changes than the session-cumulative
			   RMSE above. */
			AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM->number.value = round(1000 * indigo_rmse(DEVICE_PRIVATE_DATA->corr_resp_ra, DEVICE_PRIVATE_DATA->corr_resp_count)) / 1000;
			AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM->number.value = round(1000 * indigo_rmse(DEVICE_PRIVATE_DATA->corr_resp_dec, DEVICE_PRIVATE_DATA->corr_resp_count)) / 1000;
			AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM->number.value = round(1000 * indigo_rmse(DEVICE_PRIVATE_DATA->corr_resp_ra_s, DEVICE_PRIVATE_DATA->corr_resp_count)) / 1000;
			AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM->number.value = round(1000 * indigo_rmse(DEVICE_PRIVATE_DATA->corr_resp_dec_s, DEVICE_PRIVATE_DATA->corr_resp_count)) / 1000;
			/* Correction response: robust lag-1 autocorrelation of the residual. Published
			   once at least INDIGO_CORR_RESPONSE_MIN samples are collected; 0 until then. */
			bool corr_ra_ok = false, corr_dec_ok = false;
			double corr_resp_ra = indigo_guider_correction_response(DEVICE_PRIVATE_DATA->corr_resp_ra, DEVICE_PRIVATE_DATA->corr_resp_count, DEVICE_PRIVATE_DATA->corr_resp_head, &corr_ra_ok);
			double corr_resp_dec = indigo_guider_correction_response(DEVICE_PRIVATE_DATA->corr_resp_dec, DEVICE_PRIVATE_DATA->corr_resp_count, DEVICE_PRIVATE_DATA->corr_resp_head, &corr_dec_ok);
			AGENT_GUIDER_STATS_CORR_RESPONSE_RA_ITEM->number.value = corr_ra_ok ? round(1000 * corr_resp_ra) / 1000 : 0;
			AGENT_GUIDER_STATS_CORR_RESPONSE_DEC_ITEM->number.value = corr_dec_ok ? round(1000 * corr_resp_dec) / 1000 : 0;
		}
		double reported_delay_time = AGENT_GUIDER_SETTINGS_DELAY_ITEM->number.target;
		if (reported_delay_time > 0) {
			AGENT_GUIDER_STATS_DELAY_ITEM->number.value = reported_delay_time;
			indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
			while (reported_delay_time > 0 && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
				if (reported_delay_time < floor(AGENT_GUIDER_STATS_DELAY_ITEM->number.value)) {
					double c = ceil(reported_delay_time);
					if (AGENT_GUIDER_STATS_DELAY_ITEM->number.value > c) {
						AGENT_GUIDER_STATS_DELAY_ITEM->number.value = c;
						indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
					}
				}
				if (reported_delay_time > 1) {
					reported_delay_time -= 0.2;
					indigo_usleep(200000);
				} else {
					reported_delay_time -= 0.01;
					indigo_usleep(10000);
				}
			}
			AGENT_GUIDER_STATS_DELAY_ITEM->number.value = 0;
		}
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
		write_log_record(device);
		/* The iteration completed, so its duration is a valid cadence sample. */
		update_guide_cycle_time(device, indigo_monotonic_time() - cycle_start);
	}
	DEVICE_PRIVATE_DATA->silence_warnings = false;
	/* record stop time so the Predictive PEC / Multi Kernel GP model can decide
	   whether it may be retained on the next guiding start */
	if (gp != NULL && gp->model != NULL) {
		indigo_gp_guider_session_stop(gp->model);
	}
	close_log(device);
	allow_abort_by_mount_agent(device, false);
	if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
		restore_subframe(device);
	}
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	bool result;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_DONE;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_send_message(device, IDLE_PROPERTY, "Guiding aborted");
		result = true;
	} else {
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_FAILED;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_send_message(device, ALERT_PROPERTY, "Guiding failed");
		result = false;
	}
	AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_GUIDING_ITEM->sw.value = false;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	return result;
}

typedef enum {
	AO_FRAME_OK,
	AO_FRAME_RETRY,
	AO_FRAME_STOP
} ao_frame_result;

/* AO-side copy of the frame capture and star loss handling of guide(), kept separate so that the guider-only path stays
   untouched; a break of the guiding loop is AO_FRAME_STOP and a continue AO_FRAME_RETRY. */
static ao_frame_result ao_capture_guiding_frame(indigo_device *device) {
	if (!capture_and_process_frame(device)) {
		if (DEVICE_PRIVATE_DATA->no_guiding_star) {
			if (DEVICE_PRIVATE_DATA->first_frame) {
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = 0;
				DEVICE_PRIVATE_DATA->first_frame = false;
				DEVICE_PRIVATE_DATA->silence_warnings = true;
				if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
					clear_selection(device);
					if (!find_stars(device) || !select_stars(device)) {
						indigo_send_message(device, ALERT_PROPERTY, "No guide stars found");
						return AO_FRAME_STOP;
					}
					DEVICE_PRIVATE_DATA->stars_used_at_start = usable_star_count(device);
				} else {
					return AO_FRAME_STOP;
				}
			} else if (AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM->sw.value) {
				indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
				return AO_FRAME_STOP;
			} else if (AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value) {
				if (!DEVICE_PRIVATE_DATA->silence_warnings) {
					indigo_send_message(device, BUSY_PROPERTY, "Pausing and waiting for stars to reappear");
				}
				indigo_usleep(1000000);
				DEVICE_PRIVATE_DATA->silence_warnings = true;
			} else if (AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM->sw.value) {
				DEVICE_PRIVATE_DATA->phase = INDIGO_GUIDER_PHASE_INITIALIZING;
				if (AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
					if (!DEVICE_PRIVATE_DATA->silence_warnings) {
						indigo_send_message(device, BUSY_PROPERTY, "Resetting and waiting for stars to reappear");
					}
					DEVICE_PRIVATE_DATA->silence_warnings = true;
					while (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && (!capture_and_process_frame(device) || DEVICE_PRIVATE_DATA->no_guiding_star)) {
						indigo_usleep(1000000);
					}
				} else {
					int min_usable_stars = 1;
					if (AGENT_GUIDER_RESET_ON_GUIDING_ERROR_WAIT_ALL_STARS_ITEM->sw.value) {
						min_usable_stars = DEVICE_PRIVATE_DATA->stars_used_at_start;
					}
					if (!DEVICE_PRIVATE_DATA->silence_warnings) {
						indigo_send_message(device, BUSY_PROPERTY, "Resetting and waiting for %d %s to reappear", min_usable_stars, min_usable_stars == 1 ? "star" : "stars");
					}
					restore_subframe(device);
					clear_selection(device);
					DEVICE_PRIVATE_DATA->silence_warnings = true;
					while (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && (!capture_frame(device) || !find_stars(device) || min_usable_stars > select_stars(device))) {
						indigo_usleep(1000000);
					}
				}
				AGENT_GUIDER_STATS_FRAME_ITEM->number.value = 0;
			}
			indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
			return AO_FRAME_RETRY;
		} else {
			indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
			return AO_FRAME_STOP;
		}
	} else {
		if (AGENT_GUIDER_STATS_FRAME_ITEM->number.value == 1 && !DEVICE_PRIVATE_DATA->autosubframing && AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value == 1) {
			if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
				if (select_subframe(device)) {
					AGENT_GUIDER_STATS_FRAME_ITEM->number.value = 0;
				}
			}
		}
	}
	DEVICE_PRIVATE_DATA->first_frame = false;
	if (DEVICE_PRIVATE_DATA->silence_warnings) {
		indigo_send_message(device, BUSY_PROPERTY, "Guiding recovered");
		DEVICE_PRIVATE_DATA->silence_warnings = false;
	}
	return AO_FRAME_OK;
}

/* AO-side copy of the RMSE, correction response and dither settling statistics of guide(); the caller takes the
   IS_DITHERING snapshot and the projection angle. */
static void ao_update_guiding_statistics(indigo_device *device, int dithering_active, double drift_ra, double drift_dec, double drift_ra_s, double drift_dec_s, double cos_angle, double sin_angle, double pix_scale_x, double pix_scale_y) {
	if (dithering_active == 0) {
		DEVICE_PRIVATE_DATA->rmse_ra_sum += drift_ra * drift_ra;
		DEVICE_PRIVATE_DATA->rmse_dec_sum += drift_dec * drift_dec;
		DEVICE_PRIVATE_DATA->rmse_ra_s_sum += drift_ra_s * drift_ra_s;
		DEVICE_PRIVATE_DATA->rmse_dec_s_sum += drift_dec_s * drift_dec_s;
		DEVICE_PRIVATE_DATA->rmse_count++;
		/* Feed the correction-response ring buffers with this frame's residual, in pixels and
		   arcsec (dithering frames are intentional offsets, so they are excluded). */
		DEVICE_PRIVATE_DATA->corr_resp_ra[DEVICE_PRIVATE_DATA->corr_resp_head] = drift_ra;
		DEVICE_PRIVATE_DATA->corr_resp_dec[DEVICE_PRIVATE_DATA->corr_resp_head] = drift_dec;
		DEVICE_PRIVATE_DATA->corr_resp_ra_s[DEVICE_PRIVATE_DATA->corr_resp_head] = drift_ra_s;
		DEVICE_PRIVATE_DATA->corr_resp_dec_s[DEVICE_PRIVATE_DATA->corr_resp_head] = drift_dec_s;
		DEVICE_PRIVATE_DATA->corr_resp_head = (DEVICE_PRIVATE_DATA->corr_resp_head + 1) % INDIGO_CORR_RESPONSE_WINDOW;
		if (DEVICE_PRIVATE_DATA->corr_resp_count < INDIGO_CORR_RESPONSE_WINDOW) {
			DEVICE_PRIVATE_DATA->corr_resp_count++;
		}
	} else {
		DEVICE_PRIVATE_DATA->rmse_ra_sum = DEVICE_PRIVATE_DATA->rmse_dec_sum = DEVICE_PRIVATE_DATA->rmse_ra_s_sum = DEVICE_PRIVATE_DATA->rmse_dec_s_sum = 0;
		/* We use RMSE moving average during dithering over the last AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM frames to determine
		   when it settles.
		   NB: We need a moving average because the first frames after dithering starts have large deviations and it will take
		   a lot of frames for RMSE to drop below the threshold. Way more than the timeout.
		*/
		if (DEVICE_PRIVATE_DATA->rmse_count > (unsigned long)AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value) {
			DEVICE_PRIVATE_DATA->rmse_count = 0;
		}
		if (DEVICE_PRIVATE_DATA->rmse_count < AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value) {
			DEVICE_PRIVATE_DATA->rmse_count++;
		}
		int count = (int)DEVICE_PRIVATE_DATA->rmse_count;
		if (count > MAX_STACK) {
			count = MAX_STACK;
		}
		for (int i = 0; i < count; i++) {
			double drift_ra_i =  DEVICE_PRIVATE_DATA->stack_x[i] * cos_angle + DEVICE_PRIVATE_DATA->stack_y[i] * sin_angle;
			double drift_dec_i = DEVICE_PRIVATE_DATA->stack_x[i] * sin_angle - DEVICE_PRIVATE_DATA->stack_y[i] * cos_angle;
			DEVICE_PRIVATE_DATA->rmse_ra_sum += drift_ra_i * drift_ra_i;
			DEVICE_PRIVATE_DATA->rmse_dec_sum += drift_dec_i * drift_dec_i;
			double drift_ra_s_i = DEVICE_PRIVATE_DATA->stack_x[i] * cos_angle * pix_scale_x + DEVICE_PRIVATE_DATA->stack_y[i] * sin_angle * pix_scale_y;
			double drift_dec_s_i = DEVICE_PRIVATE_DATA->stack_x[i] * sin_angle * pix_scale_x - DEVICE_PRIVATE_DATA->stack_y[i] * cos_angle * pix_scale_y;
			DEVICE_PRIVATE_DATA->rmse_ra_s_sum += drift_ra_s_i * drift_ra_s_i;
			DEVICE_PRIVATE_DATA->rmse_dec_s_sum += drift_dec_s_i * drift_dec_s_i;
		}
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dithering frames in stack = %lu, stack size = %d", DEVICE_PRIVATE_DATA->rmse_count, (int)AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value);
	}
	double rmse_ra = round(1000 * sqrt(DEVICE_PRIVATE_DATA->rmse_ra_sum / DEVICE_PRIVATE_DATA->rmse_count)) / 1000;
	double rmse_dec = round(1000 * sqrt(DEVICE_PRIVATE_DATA->rmse_dec_sum / DEVICE_PRIVATE_DATA->rmse_count)) / 1000;
	if (dithering_active != 0) { /* During dithering, RMSE values are used to determine when it settles. Do not show them to the user. */
		bool dithering_finished = false;
		if (AGENT_GUIDER_DEC_MODE_BOTH_ITEM->sw.value) {
			if (DEVICE_PRIVATE_DATA->rmse_ra_threshold > 0 && DEVICE_PRIVATE_DATA->rmse_dec_threshold > 0) {
				dithering_finished = DEVICE_PRIVATE_DATA->rmse_count >= AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value && rmse_ra < DEVICE_PRIVATE_DATA->rmse_ra_threshold && rmse_dec < DEVICE_PRIVATE_DATA->rmse_dec_threshold;
			} else {
				dithering_finished = DEVICE_PRIVATE_DATA->rmse_count >= AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value;
			}
		} else {
			if (DEVICE_PRIVATE_DATA->rmse_ra_threshold > 0) {
				dithering_finished = DEVICE_PRIVATE_DATA->rmse_count >= AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value && rmse_ra < DEVICE_PRIVATE_DATA->rmse_ra_threshold;
			} else {
				dithering_finished = DEVICE_PRIVATE_DATA->rmse_count >= AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM->number.value;
			}
		}
		if (dithering_finished) {
			AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
		} else {
			AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = fmax(rmse_ra, rmse_dec);
		}
	} else { /* Not dithering, just update RMSE values as usual. */
		/* Long-term (session-cumulative) RMSE in pixels and arcsec. */
		AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value = rmse_ra;
		AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value = rmse_dec;
		AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value = round(1000 * sqrt(DEVICE_PRIVATE_DATA->rmse_ra_s_sum / DEVICE_PRIVATE_DATA->rmse_count)) / 1000;
		AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value = round(1000 * sqrt(DEVICE_PRIVATE_DATA->rmse_dec_s_sum / DEVICE_PRIVATE_DATA->rmse_count)) / 1000;
		/* Short-term RMSE: sliding-window RMSE over the last (up to INDIGO_CORR_RESPONSE_WINDOW)
		   non-dithering residuals held in the correction-response ring buffers (unfiltered), in
		   pixels and arcsec. More sensitive to recent guiding changes than the session-cumulative
		   RMSE above. */
		AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM->number.value = round(1000 * indigo_rmse(DEVICE_PRIVATE_DATA->corr_resp_ra, DEVICE_PRIVATE_DATA->corr_resp_count)) / 1000;
		AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM->number.value = round(1000 * indigo_rmse(DEVICE_PRIVATE_DATA->corr_resp_dec, DEVICE_PRIVATE_DATA->corr_resp_count)) / 1000;
		AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM->number.value = round(1000 * indigo_rmse(DEVICE_PRIVATE_DATA->corr_resp_ra_s, DEVICE_PRIVATE_DATA->corr_resp_count)) / 1000;
		AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM->number.value = round(1000 * indigo_rmse(DEVICE_PRIVATE_DATA->corr_resp_dec_s, DEVICE_PRIVATE_DATA->corr_resp_count)) / 1000;
		/* Correction response: robust lag-1 autocorrelation of the residual. Published
		   once at least INDIGO_CORR_RESPONSE_MIN samples are collected; 0 until then. */
		bool corr_ra_ok = false, corr_dec_ok = false;
		double corr_resp_ra = indigo_guider_correction_response(DEVICE_PRIVATE_DATA->corr_resp_ra, DEVICE_PRIVATE_DATA->corr_resp_count, DEVICE_PRIVATE_DATA->corr_resp_head, &corr_ra_ok);
		double corr_resp_dec = indigo_guider_correction_response(DEVICE_PRIVATE_DATA->corr_resp_dec, DEVICE_PRIVATE_DATA->corr_resp_count, DEVICE_PRIVATE_DATA->corr_resp_head, &corr_dec_ok);
		AGENT_GUIDER_STATS_CORR_RESPONSE_RA_ITEM->number.value = corr_ra_ok ? round(1000 * corr_resp_ra) / 1000 : 0;
		AGENT_GUIDER_STATS_CORR_RESPONSE_DEC_ITEM->number.value = corr_dec_ok ? round(1000 * corr_resp_dec) / 1000 : 0;
	}
}

/* AO-side copy of the guiding delay countdown of guide(). */
static void ao_wait_guiding_delay(indigo_device *device) {
	double reported_delay_time = AGENT_GUIDER_SETTINGS_DELAY_ITEM->number.target;
	if (reported_delay_time > 0) {
		AGENT_GUIDER_STATS_DELAY_ITEM->number.value = reported_delay_time;
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
		while (reported_delay_time > 0 && AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
			if (reported_delay_time < floor(AGENT_GUIDER_STATS_DELAY_ITEM->number.value)) {
				double c = ceil(reported_delay_time);
				if (AGENT_GUIDER_STATS_DELAY_ITEM->number.value > c) {
					AGENT_GUIDER_STATS_DELAY_ITEM->number.value = c;
					indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
				}
			}
			if (reported_delay_time > 1) {
				reported_delay_time -= 0.2;
				indigo_usleep(200000);
			} else {
				reported_delay_time -= 0.01;
				indigo_usleep(10000);
			}
		}
		AGENT_GUIDER_STATS_DELAY_ITEM->number.value = 0;
	}
}

/* AO guiding: the AO holds the guide star; with the guider selected too, the mount takes over the AO displacement with
   offload pulses that do not block the exposures and AO corrections. */
static bool guide_ao(indigo_device *device) {
	bool both = DEVICE_PRIVATE_DATA->outputs == OUTPUT_BOTH;
	bool not_calibrated = !ao_calibrated(device) || (both && AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value == 0);
	if (not_calibrated || (both && fabs(AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.value) > 89)) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_GUIDING_ITEM->sw.value = false;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		if (not_calibrated) {
			indigo_send_message(device, ALERT_PROPERTY, "Guiding failed (not calibrated)");
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Guiding failed (too close to the pole)");
		}
		return false;
	}
	indigo_send_message(device, IDLE_PROPERTY, "Guiding started");
	DEVICE_PRIVATE_DATA->silence_warnings = false;
	AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_GUIDING;
	AGENT_GUIDER_STATS_FRAME_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_X_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_Y_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM->number.value = AGENT_GUIDER_STATS_SNR_ITEM->number.value = AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	reset_ao_stats(device);
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	DEVICE_PRIVATE_DATA->rmse_ra_threshold = DEVICE_PRIVATE_DATA->rmse_dec_threshold = 0;
	allow_abort_by_mount_agent(device, true);
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	DEVICE_PRIVATE_DATA->bump_active = DEVICE_PRIVATE_DATA->bumping = false;
	DEVICE_PRIVATE_DATA->bump_end = 0;
	DEVICE_PRIVATE_DATA->bump_prev_dec = 0;
	DEVICE_PRIVATE_DATA->bump_next_frame = DEVICE_PRIVATE_DATA->ao_frames = 0;
	DEVICE_PRIVATE_DATA->ao_average_ra = DEVICE_PRIVATE_DATA->ao_average_dec = 0;
	DEVICE_PRIVATE_DATA->ao_travel_exhausted = false;
	ao_bump_reset_check(device);
	bool centered = ao_center(device);
	if (!centered) {
		indigo_send_message(device, ALERT_PROPERTY, "AO centre failed");
	}
	if (centered && !AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
		check_selection(device);
		DEVICE_PRIVATE_DATA->stars_used_at_start = usable_star_count(device);
	}
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target = 0;
	indigo_update_property(device, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, NULL);
	DEVICE_PRIVATE_DATA->rmse_ra_sum = DEVICE_PRIVATE_DATA->rmse_dec_sum = DEVICE_PRIVATE_DATA->rmse_ra_s_sum = DEVICE_PRIVATE_DATA->rmse_dec_s_sum = DEVICE_PRIVATE_DATA->rmse_count = 0;
	DEVICE_PRIVATE_DATA->corr_resp_count = DEVICE_PRIVATE_DATA->corr_resp_head = 0;
	AGENT_GUIDER_STATS_CORR_RESPONSE_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RESPONSE_DEC_ITEM->number.value = 0;
	if (AGENT_GUIDER_ENABLE_LOGGING_FEATURE_ITEM->sw.value) {
		open_log(device);
		write_log_header(device, "Guiding");
		write_log_record(device);
	}
	DEVICE_PRIVATE_DATA->first_frame = true;
	while (centered && AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			break;
		}
		ao_frame_result frame = ao_capture_guiding_frame(device);
		if (frame == AO_FRAME_STOP) {
			break;
		}
		if (frame == AO_FRAME_RETRY) {
			continue;
		}
		DEVICE_PRIVATE_DATA->ao_frames++;
		if (!INDIGO_FILTER_AO_SELECTED) {
			indigo_send_message(device, ALERT_PROPERTY, "AO is not available");
			break;
		}
		bump_state bump = both ? ao_bump_poll(device) : BUMP_NONE;
		if (bump == BUMP_DONE) {
			// a completed offload pulse is judged on the first frame exposed entirely after it
			DEVICE_PRIVATE_DATA->bump_judge = DEVICE_PRIVATE_DATA->bump_offload;
		} else if (bump == BUMP_FAILED) {
			// a failed pulse is not judged and ends the run of completed pulses after which the travel used did not fall
			DEVICE_PRIVATE_DATA->bump_judge = false;
			DEVICE_PRIVATE_DATA->bump_stalled = 0;
			if (!AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value) {
				break;
			}
		}
		if (!DEVICE_PRIVATE_DATA->ao_position_known) {
			// no correction comes from a frame taken before the centre; the star jumps by the AO displacement
			ao_bump_reset_check(device);
			indigo_send_message(device, BUSY_PROPERTY, "AO position is uncertain, centring the AO");
			double jump_x, jump_y;
			ao_image_offset(device, DEVICE_PRIVATE_DATA->ao_offset_ra, DEVICE_PRIVATE_DATA->ao_offset_dec, &jump_x, &jump_y);
			if (ao_center(device)) {
				if (AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value || AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM->sw.value) {
					for (int i = 0; i < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
						indigo_item *item_x = AGENT_GUIDER_SELECTION_X_ITEM + 2 * i;
						indigo_item *item_y = AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i;
						if (item_x->number.value != 0 && item_y->number.value != 0) {
							item_x->number.value = item_x->number.target = item_x->number.value - jump_x;
							item_y->number.value = item_y->number.target = item_y->number.value - jump_y;
						}
					}
					indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
				}
			} else {
				indigo_send_message(device, ALERT_PROPERTY, "AO centre failed");
				if (!AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value) {
					break;
				}
			}
			AGENT_GUIDER_STATS_AO_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM->number.value = AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = 0;
			update_ao_offset_stats(device);
			indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
			continue;
		}
		double angle = both ? -PI * get_rotation_angle(device) / 180 : -PI * AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM->number.value / 180;
		double sin_angle = sin(angle);
		double cos_angle = cos(angle);
		double pix_scale_x = CCD_LENS_FOV_PIXEL_SCALE_WIDTH_ITEM->number.value * 3600;
		double pix_scale_y = CCD_LENS_FOV_PIXEL_SCALE_HEIGHT_ITEM->number.value * 3600;
		double drift_x = DEVICE_PRIVATE_DATA->drift_x, drift_y = DEVICE_PRIVATE_DATA->drift_y;
		double drift_ra = drift_x * cos_angle + drift_y * sin_angle;
		double drift_dec = drift_x * sin_angle - drift_y * cos_angle;
		double drift_ra_s = drift_x * cos_angle * pix_scale_x + drift_y * sin_angle * pix_scale_y;
		double drift_dec_s = drift_x * sin_angle * pix_scale_x - drift_y * cos_angle * pix_scale_y;
		AGENT_GUIDER_STATS_DRIFT_RA_ITEM->number.value = round(1000 * drift_ra) / 1000;
		AGENT_GUIDER_STATS_DRIFT_DEC_ITEM->number.value = round(1000 * drift_dec) / 1000;
		AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM->number.value = round(1000 * drift_ra_s) / 1000;
		AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM->number.value = round(1000 * drift_dec_s) / 1000;
		bool selection = AGENT_GUIDER_DETECTION_SELECTION_ITEM->sw.value || AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM->sw.value;
		double max_safe_correction = AGENT_GUIDER_SELECTION_RADIUS_ITEM->number.value * SAFE_RADIUS_FACTOR;
		/* Snapshot once, so the same value holds the AO and decides the dither settling of this frame. */
		int dithering_active = IS_DITHERING;
		double ao_x, ao_y; // image displacement of the AO before this frame's correction
		ao_image_offset(device, DEVICE_PRIVATE_DATA->ao_offset_ra, DEVICE_PRIVATE_DATA->ao_offset_dec, &ao_x, &ao_y);
		double pulse_ra = 0, pulse_dec = 0;
		bool aborted = false, failed = false;
		AGENT_GUIDER_STATS_AO_CORR_RA_ITEM->number.value = AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM->number.value = 0;
		// with the guider the mount makes the dither shift while the AO holds; with the AO alone the AO follows it
		if (!both || !dithering_active) {
			double ra_x, ra_y, dec_x, dec_y;
			ao_axes(device, &ra_x, &ra_y, &dec_x, &dec_y);
			bool exhausted = false;
			for (int axis = 0; axis < 2 && !aborted; axis++) {
				bool ra = axis == 0;
				double error = ra ? drift_x * ra_x + drift_y * ra_y : drift_x * dec_x + drift_y * dec_y;
				double *offset = ra ? &DEVICE_PRIVATE_DATA->ao_offset_ra : &DEVICE_PRIVATE_DATA->ao_offset_dec;
				double *remainder = ra ? &DEVICE_PRIVATE_DATA->ao_remainder_ra : &DEVICE_PRIVATE_DATA->ao_remainder_dec;
				double correction = 0;
				if (fabs(error) < AGENT_GUIDER_SETTINGS_AO_MIN_ERROR_ITEM->number.value) {
					*remainder = 0;
				} else {
					double correction_px = -AGENT_GUIDER_SETTINGS_AO_AGGRESSIVITY_ITEM->number.value / 100 * error;
					if (selection && fabs(correction_px) > max_safe_correction) {
						correction_px = copysign(max_safe_correction, correction_px);
					}
					// the signed Dec scale takes care of a mirrored image
					correction = correction_px / (ra ? AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM : AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM)->number.value;
					double high = (ra ? AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM : AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM)->number.value;
					double low = -(ra ? AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM : AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM)->number.value;
					if (*offset + correction > high) {
						correction = high - *offset;
						*remainder = 0;
						exhausted = true;
					} else if (*offset + correction < low) {
						correction = low - *offset;
						*remainder = 0;
						exhausted = true;
					}
					correction = ao_quantize(correction, ra ? DEVICE_PRIVATE_DATA->ao_quantum_ra : DEVICE_PRIVATE_DATA->ao_quantum_dec, remainder);
				}
				if (correction != 0) {
					if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
						aborted = true;
						break;
					}
					double confirmed = 0;
					ao_result result = ao_move(device, ra, correction, &confirmed);
					*offset += confirmed;
					if (result != AO_OK) {
						// the next frame centres the AO before any further correction
						DEVICE_PRIVATE_DATA->ao_position_known = false;
						*remainder = 0;
						failed = true;
						indigo_send_message(device, ALERT_PROPERTY, "AO correction failed");
					}
				}
				(ra ? AGENT_GUIDER_STATS_AO_CORR_RA_ITEM : AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM)->number.value = round(1000 * correction) / 1000;
				if (failed) {
					break;
				}
			}
			if (!both && exhausted) {
				if (!DEVICE_PRIVATE_DATA->ao_travel_exhausted) {
					indigo_send_message(device, ALERT_PROPERTY, "AO travel exhausted, the requested correction exceeds the available travel");
					DEVICE_PRIVATE_DATA->ao_travel_exhausted = true;
				}
			} else if (!exhausted) {
				DEVICE_PRIVATE_DATA->ao_travel_exhausted = false;
			}
		}
		if (aborted) {
			break;
		}
		if (failed && !AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value) {
			break;
		}
		update_ao_offset_stats(device);
		if (both) {
			// the offload follows the smoothed AO position, so the AO keeps the fast part of the displacement and the mount
			// takes over the slow one; a dither, an uncertain position and the first frame exposed after an offload pulse,
			// which no longer shows what that pulse took over, restart the average from the actual position
			if (dithering_active || !DEVICE_PRIVATE_DATA->ao_position_known || DEVICE_PRIVATE_DATA->ao_frames == DEVICE_PRIVATE_DATA->bump_next_frame) {
				DEVICE_PRIVATE_DATA->ao_average_ra = DEVICE_PRIVATE_DATA->ao_offset_ra;
				DEVICE_PRIVATE_DATA->ao_average_dec = DEVICE_PRIVATE_DATA->ao_offset_dec;
			} else {
				DEVICE_PRIVATE_DATA->ao_average_ra += AO_BUMP_SMOOTHING * (DEVICE_PRIVATE_DATA->ao_offset_ra - DEVICE_PRIVATE_DATA->ao_average_ra);
				DEVICE_PRIVATE_DATA->ao_average_dec += AO_BUMP_SMOOTHING * (DEVICE_PRIVATE_DATA->ao_offset_dec - DEVICE_PRIVATE_DATA->ao_average_dec);
			}
			double move_x = 0, move_y = 0;
			bool move = false;
			double used_now = fmax(ao_travel_used(DEVICE_PRIVATE_DATA->ao_offset_ra, AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.value), ao_travel_used(DEVICE_PRIVATE_DATA->ao_offset_dec, AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.value));
			if (dithering_active) {
				// the mount makes the requested field shift, the residual drift tells when it settled; the drift check judges
				// neither the dither moves nor an offload pulse that overlaps them
				DEVICE_PRIVATE_DATA->bump_offload = DEVICE_PRIVATE_DATA->bump_judge = false;
				move_x = -drift_x;
				move_y = -drift_y;
				move = true;
			} else {
				double used = fmax(ao_travel_used(DEVICE_PRIVATE_DATA->ao_average_ra, AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM->number.value), ao_travel_used(DEVICE_PRIVATE_DATA->ao_average_dec, AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM->number.value, AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM->number.value));
				if (used >= AGENT_GUIDER_SETTINGS_AO_BUMP_THRESHOLD_ITEM->number.value) {
					DEVICE_PRIVATE_DATA->bumping = true;
				} else if (used <= AO_BUMP_RELEASE_FRACTION * AGENT_GUIDER_SETTINGS_AO_BUMP_THRESHOLD_ITEM->number.value) {
					DEVICE_PRIVATE_DATA->bumping = false;
				}
				// the drift check of the offload episode (see ao_bump_reset_check()), on the actual travel used
				if (!DEVICE_PRIVATE_DATA->ao_position_known || (used <= AO_BUMP_RELEASE_FRACTION * AGENT_GUIDER_SETTINGS_AO_BUMP_THRESHOLD_ITEM->number.value && used_now < AO_BUMP_URGENT)) {
					ao_bump_reset_check(device);
				} else {
					if (DEVICE_PRIVATE_DATA->bump_judge && DEVICE_PRIVATE_DATA->ao_frames == DEVICE_PRIVATE_DATA->bump_next_frame) {
						DEVICE_PRIVATE_DATA->bump_judge = false;
						DEVICE_PRIVATE_DATA->bump_stalled = used_now >= DEVICE_PRIVATE_DATA->bump_start_used ? DEVICE_PRIVATE_DATA->bump_stalled + 1 : 0;
					}
					if (!DEVICE_PRIVATE_DATA->bump_warned && (DEVICE_PRIVATE_DATA->bump_stalled >= AO_BUMP_STALLED_PULSES || used_now >= AO_BUMP_URGENT)) {
						// a warning only: guiding and the offload go on unchanged
						indigo_send_message(device, BUSY_PROPERTY, "AO mount offload does not keep up with the drift (%.0f %% of AO travel used), check polar alignment, guide rate and mount calibration", used_now);
						DEVICE_PRIVATE_DATA->bump_warned = true;
					}
				}
				if (used_now >= AO_BUMP_URGENT) {
					// close to the end of the travel the mount takes over the actual AO displacement and the residual drift at once
					move_x = ao_x - drift_x;
					move_y = ao_y - drift_y;
					move = true;
				} else if (DEVICE_PRIVATE_DATA->bumping) {
					// the mount moves the star by the smoothed part of what the AO holds, at most what it holds on each axis, and
					// leaves the residual star error to the AO, so it only returns the AO towards its centre and never past it
					ao_image_offset(device, ao_offload_part(DEVICE_PRIVATE_DATA->ao_average_ra, DEVICE_PRIVATE_DATA->ao_offset_ra), ao_offload_part(DEVICE_PRIVATE_DATA->ao_average_dec, DEVICE_PRIVATE_DATA->ao_offset_dec), &move_x, &move_y);
					move = true;
				}
			}
			// Even after an early failure, another dispatched axis may still be executing its pulse.
			if (move && !DEVICE_PRIVATE_DATA->bump_active && indigo_monotonic_time() >= DEVICE_PRIVATE_DATA->bump_end && DEVICE_PRIVATE_DATA->ao_frames >= DEVICE_PRIVATE_DATA->bump_next_frame && DEVICE_PRIVATE_DATA->ao_position_known) {
				double move_ra = move_x * cos_angle + move_y * sin_angle;
				double move_dec = move_x * sin_angle - move_y * cos_angle;
				if (selection) {
					move_ra = fmax(-max_safe_correction, fmin(max_safe_correction, move_ra));
					move_dec = fmax(-max_safe_correction, fmin(max_safe_correction, move_dec));
				}
				double min_pulse = AGENT_GUIDER_SETTINGS_MIN_PULSE_ITEM->number.value;
				double max_pulse = AGENT_GUIDER_SETTINGS_MAX_PULSE_ITEM->number.value;
				pulse_ra = fmax(-max_pulse, fmin(max_pulse, move_ra / (AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM->number.value * DEVICE_PRIVATE_DATA->cos_dec)));
				/* Dec speed is read once per offload pulse, so that the zero check, the Dec pulse and the backlash below use the same value; get_dec_speed() reads the property and applies the meridian flip reversal, and == 0 also matches -0 */
				double speed_dec = get_dec_speed(device);
				pulse_dec = speed_dec == 0 ? 0 : fmax(-max_pulse, fmin(max_pulse, move_dec / speed_dec));
				if (fabs(pulse_ra) < min_pulse) {
					pulse_ra = 0;
				}
				if (fabs(pulse_dec) < min_pulse) {
					pulse_dec = 0;
				}
				if (AGENT_GUIDER_DEC_MODE_NONE_ITEM->sw.value) {
					pulse_dec = 0;
				} else if (AGENT_GUIDER_DEC_MODE_NORTH_ITEM->sw.value && pulse_dec < 0) {
					pulse_dec = 0;
				} else if (AGENT_GUIDER_DEC_MODE_SOUTH_ITEM->sw.value && pulse_dec > 0) {
					pulse_dec = 0;
				}
				pulse_ra = round(1000 * pulse_ra) / 1000;
				pulse_dec = round(1000 * pulse_dec) / 1000;
				/* Dec backlash as in guide(): a Dec pulse opposite to the previous non-zero one is extended by Backlash / Dec speed.
				   It is added after the Dec guiding mode filter and only to the pulse sent, so AGENT_GUIDER_STATS_CORR_DEC shows the
				   pulse without it. Like guide(), the extended pulse is not clamped to Max pulse: the gear backlash has to be taken up
				   in full before the mount moves, and ao_bump() derives bump_end and bump_deadline from the pulse actually sent, so the
				   next offload pulse and the stall check of the offload episode wait for the whole extended pulse. */
				double bump_dec = pulse_dec;
				if (AGENT_GUIDER_APPLY_DEC_BACKLASH_ENABLED_ITEM->sw.value && bump_dec != 0) {
					if ((DEVICE_PRIVATE_DATA->bump_prev_dec <= 0 && bump_dec < 0) || (DEVICE_PRIVATE_DATA->bump_prev_dec >= 0 && bump_dec > 0)) {
						INDIGO_DRIVER_DEBUG(DRIVER_NAME, "(-) No Dec backlash applied to AO offload: prev_pulse_dec = %.3fs, pulse_dec = %.3fs", DEVICE_PRIVATE_DATA->bump_prev_dec, bump_dec);
					} else if (AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.value == 0) {
						/* Backlash / Dec speed would be zero. speed_dec cannot be 0 here: for a zero speed_dec pulse_dec above is set to 0, so the bump_dec != 0 guard excludes it, and the division below uses the same speed_dec value. */
						INDIGO_DRIVER_DEBUG(DRIVER_NAME, "(-) No Dec backlash applied to AO offload: Dec backlash is 0");
					} else {
						double backlash = fabs(AGENT_GUIDER_SETTINGS_BACKLASH_ITEM->number.value / speed_dec);
						bump_dec += bump_dec > 0 ? backlash : -backlash;
						INDIGO_DRIVER_DEBUG(DRIVER_NAME, "(+) Dec backlash applied to AO offload: prev_pulse_dec = %.3fs, pulse_dec = %.3fs, backlash = %.3fs, pulse_dec + backlash = %.3fs", DEVICE_PRIVATE_DATA->bump_prev_dec, pulse_dec, backlash, bump_dec);
					}
				}
				// saved whether or not backlash is applied, so that it can be switched on and off at any time
				if (bump_dec != 0) {
					DEVICE_PRIVATE_DATA->bump_prev_dec = bump_dec;
				}
				if (pulse_ra != 0 || bump_dec != 0) {
					ao_bump(device, pulse_ra, bump_dec);
					DEVICE_PRIVATE_DATA->bump_offload = !dithering_active;
					DEVICE_PRIVATE_DATA->bump_start_used = used_now;
				}
			}
		}
		AGENT_GUIDER_STATS_CORR_RA_ITEM->number.value = pulse_ra;
		AGENT_GUIDER_STATS_CORR_DEC_ITEM->number.value = pulse_dec;
		ao_update_guiding_statistics(device, dithering_active, drift_ra, drift_dec, drift_ra_s, drift_dec_s, cos_angle, sin_angle, pix_scale_x, pix_scale_y);
		ao_wait_guiding_delay(device);
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
		write_log_record(device);
	}
	DEVICE_PRIVATE_DATA->silence_warnings = false;
	close_log(device);
	allow_abort_by_mount_agent(device, false);
	if (!AGENT_GUIDER_DETECTION_DONUTS_ITEM->sw.value) {
		restore_subframe(device);
	}
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	// the AO stays where it is so that stopping guiding does not shift the image; the next AO process centres it
	bool result;
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_DONE;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_send_message(device, IDLE_PROPERTY, "Guiding aborted");
		result = true;
	} else {
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_FAILED;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_send_message(device, ALERT_PROPERTY, "Guiding failed");
		result = false;
	}
	AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_GUIDING_ITEM->sw.value = false;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	return result;
}

/* An abort that arrives between two phases of a process ends it before the next one starts. */
static bool abort_before_next_phase(indigo_device *device, bool calibration_follows) {
	if (AGENT_ABORT_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE) {
		return false;
	}
	AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_GUIDING_ITEM->sw.value = false;
	if (calibration_follows) {
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_FAILED;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Calibration aborted");
	} else {
		AGENT_GUIDER_STATS_PHASE_ITEM->number.value = INDIGO_GUIDER_PHASE_DONE;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Guiding aborted");
	}
	return true;
}

static void calibrate_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	if (!start_outputs(device)) {
		FILTER_DEVICE_CONTEXT->running_process = false;
		return;
	}
	if (DEVICE_PRIVATE_DATA->outputs == OUTPUT_AO) {
		calibrate_ao(device, true);
	} else if (DEVICE_PRIVATE_DATA->outputs == OUTPUT_BOTH) {
		// refused before the AO calibration, which would be measured and stored in vain
		if (!calibration_refused(device) && calibrate_ao(device, false) && !abort_before_next_phase(device, true)) {
			calibrate(device, true);
		}
	} else {
		reset_ao_stats(device);
		calibrate(device, true);
	}
	DEVICE_PRIVATE_DATA->outputs = 0;
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void calibrate_and_guide_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	if (!start_outputs(device)) {
		FILTER_DEVICE_CONTEXT->running_process = false;
		return;
	}
	if (DEVICE_PRIVATE_DATA->outputs == OUTPUT_AO) {
		if (calibrate_ao(device, false) && !abort_before_next_phase(device, false)) {
			// the process stays BUSY from the calibration into guiding
			AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = false;
			AGENT_GUIDER_START_GUIDING_ITEM->sw.value = true;
			indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
			guide_ao(device);
		}
	} else if (DEVICE_PRIVATE_DATA->outputs == OUTPUT_BOTH) {
		// refused before the AO calibration, which would be measured and stored in vain
		if (!calibration_refused(device) && calibrate_ao(device, false) && !abort_before_next_phase(device, true) && calibrate(device, false) && !abort_before_next_phase(device, false)) {
			// the process stays BUSY from both calibrations into guiding
			AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = false;
			AGENT_GUIDER_START_GUIDING_ITEM->sw.value = true;
			indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
			guide_ao(device);
		}
	} else {
		reset_ao_stats(device);
		if (calibrate(device, false) && !abort_before_next_phase(device, false)) {
			// the process stays BUSY from the calibration into guiding
			AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = false;
			AGENT_GUIDER_START_GUIDING_ITEM->sw.value = true;
			indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
			guide(device);
		}
	}
	DEVICE_PRIVATE_DATA->outputs = 0;
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void guide_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	if (!start_outputs(device)) {
		FILTER_DEVICE_CONTEXT->running_process = false;
		return;
	}
	if (DEVICE_PRIVATE_DATA->outputs & OUTPUT_AO) {
		guide_ao(device);
	} else {
		reset_ao_stats(device);
		guide(device);
	}
	DEVICE_PRIVATE_DATA->outputs = 0;
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void preview_process_stream(indigo_device *device) {
	stream_process(device, preview_process);
}

static void calibrate_and_guide_process_stream(indigo_device *device) {
	stream_process(device, calibrate_and_guide_process);
}

static void guide_process_stream(indigo_device *device) {
	stream_process(device, guide_process);
}

static void find_stars_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	if (capture_frame(device) && find_stars(device)) {
		AGENT_GUIDER_STARS_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		AGENT_GUIDER_STARS_PROPERTY->state = INDIGO_ALERT_STATE;
	}
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	if (AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
	}
	indigo_update_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

static void clear_selection_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	clear_selection(device);
	AGENT_GUIDER_CLEAR_SELECTION_ITEM->sw.value = false;
	AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
	FILTER_DEVICE_CONTEXT->running_process = false;
}

/* CAPTURE_DARK: DARK_FRAMES full frames with the guiding exposure, the current binning and mode, combined into a per-pixel
   median master dark and saved. A camera without CCD_FRAME_TYPE.DARK is asked to be covered first and captures when the
   process is started again; any other start or another camera cancels that request. An abort or a failure keeps the previous
   master. */
static void capture_dark_process(indigo_device *device) {
	FILTER_DEVICE_CONTEXT->running_process = true;
	char *camera = FILTER_DEVICE_CONTEXT->device_name[INDIGO_FILTER_CCD_INDEX];
	indigo_property *frame_type = camera_property(device, CCD_FRAME_TYPE_PROPERTY_NAME);
	bool has_dark = frame_type != NULL && indigo_get_item(frame_type, CCD_FRAME_TYPE_DARK_ITEM_NAME) != NULL;
	if (!has_dark && (!DEVICE_PRIVATE_DATA->dark_cover_requested || strcmp(DEVICE_PRIVATE_DATA->dark_cover_camera, camera))) {
		DEVICE_PRIVATE_DATA->dark_cover_requested = true;
		INDIGO_COPY_NAME(DEVICE_PRIVATE_DATA->dark_cover_camera, camera);
		indigo_send_message(device, BUSY_PROPERTY, "Cover the guide camera and start CAPTURE_DARK again");
		AGENT_GUIDER_START_CAPTURE_DARK_ITEM->sw.value = false;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
		FILTER_DEVICE_CONTEXT->running_process = false;
		return;
	}
	DEVICE_PRIVATE_DATA->dark_cover_requested = false;
	guider_dark dark;
	dark_current_settings(device, &dark);
	int frames = (int)AGENT_GUIDER_SETTINGS_DARK_FRAMES_ITEM->number.value;
	int upload_mode = indigo_save_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, CCD_UPLOAD_MODE_CLIENT_ITEM_NAME);
	int image_format = indigo_save_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, CCD_IMAGE_FORMAT_RAW_ITEM_NAME);
	int saved_frame_type = has_dark ? indigo_save_switch_state(device, CCD_FRAME_TYPE_PROPERTY_NAME, CCD_FRAME_TYPE_DARK_ITEM_NAME) : -1;
	double saved_frame[4] = { 0 };
	// the full frames set last_width / last_height, which snoop_changes() does not recompute while the frame is restored under
	// autosubframing; the include region is validated against them on the next image
	int last_width = DEVICE_PRIVATE_DATA->last_width, last_height = DEVICE_PRIVATE_DATA->last_height;
	bool frame_changed = dark_full_frame(device, saved_frame);
	AGENT_GUIDER_STATS_FRAME_ITEM->number.value = 0;
	indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	// the frames are kept until the median of every pixel is known: plain malloc(), a stack too large for the memory fails the capture
	char *stack = NULL;
	size_t frame_size = 0;
	const char *failure = NULL;
	for (int i = 0; i < frames && failure == NULL; i++) {
		if (!capture_single_frame(device)) {
			failure = "Dark frame capture failed";
			break;
		}
		indigo_raw_header *header = (indigo_raw_header *)DEVICE_PRIVATE_DATA->last_image;
		if (i == 0) {
			dark.width = header->width;
			dark.height = header->height;
			dark.signature = header->signature;
			frame_size = dark_samples(&dark) * dark_sample_bytes(dark.signature);
			stack = malloc(frame_size * frames);
			if (stack == NULL) {
				failure = "Not enough memory for the dark frames";
				break;
			}
		} else if ((int)header->width != dark.width || (int)header->height != dark.height || header->signature != dark.signature) {
			failure = "Dark frames differ in size or format";
			break;
		}
		memcpy(stack + i * frame_size, (char *)header + sizeof(indigo_raw_header), frame_size);
		AGENT_GUIDER_STATS_FRAME_ITEM->number.value = i + 1;
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
	}
	if (saved_frame_type >= 0) {
		indigo_restore_switch_state(device, CCD_FRAME_TYPE_PROPERTY_NAME, saved_frame_type);
	}
	if (frame_changed) {
		dark_restore_frame(device, saved_frame);
		DEVICE_PRIVATE_DATA->last_width = last_width;
		DEVICE_PRIVATE_DATA->last_height = last_height;
	}
	indigo_restore_switch_state(device, CCD_UPLOAD_MODE_PROPERTY_NAME, upload_mode);
	indigo_restore_switch_state(device, CCD_IMAGE_FORMAT_PROPERTY_NAME, image_format);
	bool aborted = AGENT_ABORT_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE;
	if (failure == NULL && !aborted) {
		dark.frames = frames;
		dark.pixels = malloc(frame_size);
		if (dark.pixels == NULL) {
			failure = "Not enough memory for the dark frame";
		}
	}
	if (failure == NULL && !aborted) {
		int bytes = dark_sample_bytes(dark.signature);
		size_t samples = dark_samples(&dark);
		unsigned *values = indigo_safe_malloc(frames * sizeof(unsigned));
		for (size_t s = 0; s < samples; s++) {
			for (int i = 0; i < frames; i++) {
				values[i] = dark_sample(stack + i * frame_size, bytes, s);
			}
			dark_set_sample(dark.pixels, bytes, s, dark_median(values, frames));
		}
		free(values);
		dark_analyse(&dark);
		pthread_mutex_lock(&DEVICE_PRIVATE_DATA->dark_mutex);
		dark_free(&DEVICE_PRIVATE_DATA->dark);
		DEVICE_PRIVATE_DATA->dark = dark;
		dark_save(device);
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->dark_mutex);
	} else {
		dark_free(&dark);
	}
	free(stack);
	AGENT_GUIDER_START_CAPTURE_DARK_ITEM->sw.value = false;
	if (aborted) {
		AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Dark frame capture aborted");
	} else if (failure != NULL) {
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, failure);
	} else {
		guider_dark *master = &DEVICE_PRIVATE_DATA->dark;
		char temperature[32] = "unknown";
		if (master->has_temperature) {
			snprintf(temperature, sizeof(temperature), "%.1f°C", master->temperature);
		}
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Dark frame captured: %d frames of %g s, binning %dx%d, temperature %s, %d defect pixels%s", master->frames, master->exposure, master->bin_x, master->bin_y, temperature, master->defect_count, has_dark ? "" : ", uncover the guide camera");
	}
	FILTER_DEVICE_CONTEXT->running_process = false;
}

/* Loads the master persisted for the current settings when the one in memory does not match them. Without force a load is
   tried once per settings, so a missing or damaged file is not read again on every preload tick. Called with dark_mutex held
   from a timer or a process, never from a bus callback. */
static void dark_prepare(indigo_device *device, bool force) {
	guider_dark *dark = &DEVICE_PRIVATE_DATA->dark;
	guider_dark current;
	char mismatch[INDIGO_VALUE_SIZE];
	dark_current_settings(device, &current);
	if (dark->pixels != NULL && !dark_mismatch(dark, &current, mismatch, sizeof(mismatch))) {
		return;
	}
	if (!force && !dark_mismatch(&DEVICE_PRIVATE_DATA->dark_attempt, &current, mismatch, sizeof(mismatch))) {
		return;
	}
	DEVICE_PRIVATE_DATA->dark_attempt = current;
	dark_load(device, &current);
}

/* While SUBTRACT_DARK or USE_DARK_DEFECT_MAP is on and no process runs, loads the master of the selected camera when the
   camera or its settings change, so a start finds it in memory. */
static void dark_preload(indigo_device *device) {
	if ((AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value || AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value) && INDIGO_FILTER_CCD_SELECTED && pthread_mutex_trylock(&DEVICE_PRIVATE_DATA->dark_mutex) == 0) {
		if (!FILTER_DEVICE_CONTEXT->running_process && AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && AGENT_GUIDER_STARS_PROPERTY->state != INDIGO_BUSY_STATE) {
			dark_prepare(device, false);
		}
		pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->dark_mutex);
	}
	indigo_reschedule_timer(device, DARK_PRELOAD_PERIOD, &DEVICE_PRIVATE_DATA->dark_preload_timer);
}

/* The start check of a process that analyses frames, run by the process' own timer: a master for the settings of this moment
   is loaded if it is not in memory yet, then compared, so a start right after a settings change never uses a stale master. */
static bool dark_check(indigo_device *device, char *reason, size_t size) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->dark_mutex);
	if ((AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value || AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value) && INDIGO_FILTER_CCD_SELECTED) {
		dark_prepare(device, true);
	}
	bool result = dark_usable(device, reason, size);
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->dark_mutex);
	return result;
}

/* PREVIEW_1, PREVIEW, CALIBRATION, CALIBRATION_AND_GUIDING or GUIDING with SUBTRACT_DARK or USE_DARK_DEFECT_MAP on: the
   process starts after dark_check(), or the start fails with its reason. */
static void dark_checked_start(indigo_device *device) {
	char reason[INDIGO_VALUE_SIZE];
	if (!dark_check(device, reason, sizeof(reason))) {
		AGENT_GUIDER_START_PREVIEW_1_ITEM->sw.value = AGENT_GUIDER_START_PREVIEW_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_GUIDING_ITEM->sw.value = false;
		AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "%s", reason);
	} else if (AGENT_GUIDER_START_PREVIEW_1_ITEM->sw.value) {
		preview_1_process(device);
	} else if (AGENT_GUIDER_START_PREVIEW_ITEM->sw.value) {
		preview_process_stream(device);
	} else if (AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value) {
		calibrate_process(device);
	} else if (AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value) {
		calibrate_and_guide_process_stream(device);
	} else if (AGENT_GUIDER_START_GUIDING_ITEM->sw.value) {
		guide_process_stream(device);
	}
}

/* AGENT_GUIDER_STARS.REFRESH with SUBTRACT_DARK or USE_DARK_DEFECT_MAP on */
static void dark_checked_find_stars(indigo_device *device) {
	char reason[INDIGO_VALUE_SIZE];
	if (!dark_check(device, reason, sizeof(reason))) {
		AGENT_GUIDER_STARS_PROPERTY->state = INDIGO_ALERT_STATE;
		indigo_update_property(device, AGENT_GUIDER_STARS_PROPERTY, "%s", reason);
		return;
	}
	find_stars_process(device);
}

static void clear_dark_process(indigo_device *device) {
	pthread_mutex_lock(&DEVICE_PRIVATE_DATA->dark_mutex);
	clear_dark(device);
	memset(&DEVICE_PRIVATE_DATA->dark_attempt, 0, sizeof(guider_dark));
	pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->dark_mutex);
	AGENT_GUIDER_START_CLEAR_DARK_ITEM->sw.value = false;
	AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
	indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Dark frame cleared");
}

static void factory_reset(indigo_device *device) {
	indigo_reset_property(device, AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_DETECTION_MODE_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_DEC_MODE_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_OUTPUT_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY);
	indigo_reset_property(device, AGENT_PROCESS_FEATURES_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_SETTINGS_PROPERTY);
	indigo_reset_property(device, AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY);
	indigo_delete_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
	AGENT_GUIDER_STARS_PROPERTY->count = 1;
	indigo_reset_property(device, AGENT_GUIDER_STARS_PROPERTY);
	indigo_define_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
	indigo_delete_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
	AGENT_GUIDER_SELECTION_PROPERTY->count = 14;
	indigo_reset_property(device, AGENT_GUIDER_SELECTION_PROPERTY);
	indigo_define_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
	save_config(device);
}

static void abort_process(indigo_device *device) {
	indigo_change_switch_property_1(FILTER_DEVICE_CONTEXT->client, device->name, CCD_ABORT_EXPOSURE_PROPERTY_NAME, CCD_ABORT_EXPOSURE_ITEM_NAME, true);
}

/* An AO is driven with absolute targets when it publishes AO_ABS_GUIDE_RA and AO_ABS_GUIDE_DEC and neither relative
   property; any AO that publishes AO_GUIDE_RA or AO_GUIDE_DEC keeps the relative requests. A change of the kind makes the
   position unknown, the kept deflection and the snooped request states belonged to the other properties. */
static void ao_update_kind(indigo_device *device) {
	bool absolute = DEVICE_PRIVATE_DATA->ao_abs_ra && DEVICE_PRIVATE_DATA->ao_abs_dec && !DEVICE_PRIVATE_DATA->ao_rel_ra && !DEVICE_PRIVATE_DATA->ao_rel_dec;
	if (absolute != DEVICE_PRIVATE_DATA->ao_absolute) {
		DEVICE_PRIVATE_DATA->ao_absolute = absolute;
		DEVICE_PRIVATE_DATA->ao_position_known = false;
		DEVICE_PRIVATE_DATA->ao_ra_state = DEVICE_PRIVATE_DATA->ao_dec_state = INDIGO_IDLE_STATE;
	}
	if (absolute) {
		DEVICE_PRIVATE_DATA->ao_max_ra = fmax(DEVICE_PRIVATE_DATA->ao_abs_west, DEVICE_PRIVATE_DATA->ao_abs_east);
		DEVICE_PRIVATE_DATA->ao_max_dec = fmax(DEVICE_PRIVATE_DATA->ao_abs_north, DEVICE_PRIVATE_DATA->ao_abs_south);
		DEVICE_PRIVATE_DATA->ao_quantum_ra = DEVICE_PRIVATE_DATA->ao_abs_quantum_ra;
		DEVICE_PRIVATE_DATA->ao_quantum_dec = DEVICE_PRIVATE_DATA->ao_abs_quantum_dec;
	}
}

/* A deleted mirror copy of an AO property of the selected AO; an empty name deletes all of them. */
static void ao_forget_property(indigo_device *device, indigo_property *property) {
	bool all = *property->name == 0;
	if (all || !strcmp(property->name, AO_GUIDE_RA_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->ao_rel_ra = false;
	}
	if (all || !strcmp(property->name, AO_GUIDE_DEC_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->ao_rel_dec = false;
	}
	if (all || !strcmp(property->name, AO_ABS_GUIDE_RA_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->ao_abs_ra = false;
	}
	if (all || !strcmp(property->name, AO_ABS_GUIDE_DEC_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->ao_abs_dec = false;
	}
	if (all || !strcmp(property->name, AO_GUIDE_RA_PROPERTY_NAME) || !strcmp(property->name, AO_GUIDE_DEC_PROPERTY_NAME) || !strcmp(property->name, AO_ABS_GUIDE_RA_PROPERTY_NAME) || !strcmp(property->name, AO_ABS_GUIDE_DEC_PROPERTY_NAME)) {
		ao_update_kind(device);
	}
}

static void snoop_changes(indigo_client *client, indigo_device *device, indigo_property *property) {
	if (!strcmp(property->name, FILTER_CCD_LIST_PROPERTY_NAME)) { // Snoop CCD
		if (!INDIGO_FILTER_CCD_SELECTED) {
			DEVICE_PRIVATE_DATA->exposure_state = INDIGO_IDLE_STATE;
		}
	} else if (!strcmp(property->name, CCD_EXPOSURE_PROPERTY_NAME)) {
		if (!DEVICE_PRIVATE_DATA->has_camera) {
			DEVICE_PRIVATE_DATA->has_camera = true;
			clear_selection(device);
		}
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			if (!strcmp(item->name, CCD_EXPOSURE_ITEM_NAME)) {
				DEVICE_PRIVATE_DATA->remaining_exposure_time = item->number.value;
				break;
			}
		}
		DEVICE_PRIVATE_DATA->exposure_state = property->state;
	} else if (!strcmp(property->name, CCD_FRAME_PROPERTY_NAME)) {
		if (!DEVICE_PRIVATE_DATA->autosubframing) {
			bool reset_selection = false;
			for (int i = 0; i < property->count; i++) {
				indigo_item *item = property->items + i;
				if (strcmp(item->name, CCD_FRAME_LEFT_ITEM_NAME) == 0) {
					if (DEVICE_PRIVATE_DATA->frame[0] != item->number.value) {
						DEVICE_PRIVATE_DATA->frame[0] = item->number.value;
						reset_selection = true;
					}
				} else if (strcmp(item->name, CCD_FRAME_TOP_ITEM_NAME) == 0) {
					if (DEVICE_PRIVATE_DATA->frame[1] != item->number.value) {
						DEVICE_PRIVATE_DATA->frame[1] = item->number.value;
						reset_selection = true;
					}
				} else if (strcmp(item->name, CCD_FRAME_WIDTH_ITEM_NAME) == 0) {
					if (DEVICE_PRIVATE_DATA->frame[2] != item->number.value) {
						DEVICE_PRIVATE_DATA->frame[2] = item->number.value;
						reset_selection = true;
					}
				} else if (strcmp(item->name, CCD_FRAME_HEIGHT_ITEM_NAME) == 0) {
					if (DEVICE_PRIVATE_DATA->frame[3] != item->number.value) {
						DEVICE_PRIVATE_DATA->frame[3] = item->number.value;
						reset_selection = true;
					}
				}
			}
			if (reset_selection && DEVICE_PRIVATE_DATA->bin_x > 0 && DEVICE_PRIVATE_DATA->bin_y > 0) {
				DEVICE_PRIVATE_DATA->last_width = (int)(DEVICE_PRIVATE_DATA->frame[2] / DEVICE_PRIVATE_DATA->bin_x);
				DEVICE_PRIVATE_DATA->last_height = (int)(DEVICE_PRIVATE_DATA->frame[3] / DEVICE_PRIVATE_DATA->bin_y);
				AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = 0;
				validate_include_region(device, false);
				indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
			}
		}
	} else if (!strcmp(property->name, FILTER_GUIDER_LIST_PROPERTY_NAME)) { // Snoop guider
		if (!INDIGO_FILTER_GUIDER_SELECTED) {
			DEVICE_PRIVATE_DATA->guide_ra_state = INDIGO_IDLE_STATE;
			DEVICE_PRIVATE_DATA->guide_dec_state = INDIGO_IDLE_STATE;
		}
	} else if (!strcmp(property->name, GUIDER_GUIDE_RA_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->guide_ra_state = property->state;
	} else if (!strcmp(property->name, GUIDER_GUIDE_DEC_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->guide_dec_state = property->state;
	} else if (!strcmp(property->name, FILTER_AO_LIST_PROPERTY_NAME)) { // Snoop AO
		if (!INDIGO_FILTER_AO_SELECTED) {
			DEVICE_PRIVATE_DATA->ao_ra_state = DEVICE_PRIVATE_DATA->ao_dec_state = DEVICE_PRIVATE_DATA->ao_reset_state = INDIGO_IDLE_STATE;
			DEVICE_PRIVATE_DATA->ao_position_known = false;
			DEVICE_PRIVATE_DATA->ao_rel_ra = DEVICE_PRIVATE_DATA->ao_rel_dec = DEVICE_PRIVATE_DATA->ao_abs_ra = DEVICE_PRIVATE_DATA->ao_abs_dec = DEVICE_PRIVATE_DATA->ao_absolute = false;
		}
	} else if (!strcmp(property->name, AO_GUIDE_RA_PROPERTY_NAME) || !strcmp(property->name, AO_GUIDE_DEC_PROPERTY_NAME)) {
		bool ra = !strcmp(property->name, AO_GUIDE_RA_PROPERTY_NAME);
		*(ra ? &DEVICE_PRIVATE_DATA->ao_rel_ra : &DEVICE_PRIVATE_DATA->ao_rel_dec) = true;
		ao_update_kind(device);
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			// an update without item limits keeps the limits of the definition
			if (!strcmp(item->name, ra ? AO_GUIDE_WEST_ITEM_NAME : AO_GUIDE_NORTH_ITEM_NAME) && item->number.max > 0) {
				*(ra ? &DEVICE_PRIVATE_DATA->ao_max_ra : &DEVICE_PRIVATE_DATA->ao_max_dec) = item->number.max;
				*(ra ? &DEVICE_PRIVATE_DATA->ao_quantum_ra : &DEVICE_PRIVATE_DATA->ao_quantum_dec) = item->number.step;
				break;
			}
		}
		*(ra ? &DEVICE_PRIVATE_DATA->ao_ra_state : &DEVICE_PRIVATE_DATA->ao_dec_state) = property->state;
	} else if (!strcmp(property->name, AO_ABS_GUIDE_RA_PROPERTY_NAME) || !strcmp(property->name, AO_ABS_GUIDE_DEC_PROPERTY_NAME)) {
		bool ra = !strcmp(property->name, AO_ABS_GUIDE_RA_PROPERTY_NAME);
		*(ra ? &DEVICE_PRIVATE_DATA->ao_abs_ra : &DEVICE_PRIVATE_DATA->ao_abs_dec) = true;
		for (int i = 0; i < property->count; i++) {
			indigo_item *item = property->items + i;
			// an update without item limits keeps the limits of the definition
			if (item->number.max > 0) {
				if (!strcmp(item->name, ra ? AO_ABS_GUIDE_WEST_ITEM_NAME : AO_ABS_GUIDE_NORTH_ITEM_NAME)) {
					*(ra ? &DEVICE_PRIVATE_DATA->ao_abs_west : &DEVICE_PRIVATE_DATA->ao_abs_north) = item->number.max;
					*(ra ? &DEVICE_PRIVATE_DATA->ao_abs_quantum_ra : &DEVICE_PRIVATE_DATA->ao_abs_quantum_dec) = item->number.step;
				} else if (!strcmp(item->name, ra ? AO_ABS_GUIDE_EAST_ITEM_NAME : AO_ABS_GUIDE_SOUTH_ITEM_NAME)) {
					*(ra ? &DEVICE_PRIVATE_DATA->ao_abs_east : &DEVICE_PRIVATE_DATA->ao_abs_south) = item->number.max;
				}
			}
		}
		ao_update_kind(device);
		// a device that also publishes the relative properties is driven with them, their states are the ones to wait on
		if (DEVICE_PRIVATE_DATA->ao_absolute) {
			*(ra ? &DEVICE_PRIVATE_DATA->ao_ra_state : &DEVICE_PRIVATE_DATA->ao_dec_state) = property->state;
		}
	} else if (!strcmp(property->name, AO_RESET_PROPERTY_NAME)) {
		DEVICE_PRIVATE_DATA->ao_reset_state = property->state;
	}
}

// -------------------------------------------------------------------------------- INDIGO agent device implementation

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property);

static indigo_result agent_device_attach(indigo_device *device) {
	assert(device != NULL);
	assert(DEVICE_PRIVATE_DATA != NULL);
	if (indigo_is_sandboxed) {
		snprintf(default_log_path, PATH_MAX, "%s%c", indigo_uni_home_folder(), INDIGO_PATH_SEPATATOR);
	} else {
		snprintf(default_log_path, PATH_MAX, "%s%cindigo_image_cache%c", indigo_uni_home_folder(), INDIGO_PATH_SEPATATOR, INDIGO_PATH_SEPATATOR);
	}
	if (indigo_filter_device_attach(device, DRIVER_NAME, DRIVER_VERSION, INDIGO_INTERFACE_CCD | INDIGO_INTERFACE_GUIDER) == INDIGO_OK) {
		// -------------------------------------------------------------------------------- Device properties
		FILTER_CCD_LIST_PROPERTY->hidden = false;
		FILTER_GUIDER_LIST_PROPERTY->hidden = false;
		FILTER_AO_LIST_PROPERTY->hidden = false;
		FILTER_DEVICE_CONTEXT->validate_related_agent = validate_related_agent;
		FILTER_RELATED_AGENT_LIST_PROPERTY->hidden = false;
		// -------------------------------------------------------------------------------- Drift correction mode
		AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY_NAME, "Agent", "RA drift correction mode", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 5);
		if (AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY == NULL)
			return INDIGO_FAILED;
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_RA_PI_ITEM, AGENT_GUIDER_CORRECTION_MODE_PI_ITEM_NAME, "Proportional-Integral", true);
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_RA_HYSTERESIS_ITEM, AGENT_GUIDER_CORRECTION_MODE_HYSTERESIS_ITEM_NAME, "Hysteresis", false);
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_RA_LINEAR_TREND_ITEM, AGENT_GUIDER_CORRECTION_MODE_LINEAR_TREND_ITEM_NAME, "Linear Trend", false);
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_RA_PPEC_ITEM, AGENT_GUIDER_CORRECTION_MODE_PPEC_ITEM_NAME, "Predictive PEC", false);
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_RA_MKGP_ITEM, AGENT_GUIDER_CORRECTION_MODE_MKGP_ITEM_NAME, "Multi Kernel GP", false);

		AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY_NAME, "Agent", "Dec drift correction mode", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 4);
		if (AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY == NULL)
			return INDIGO_FAILED;
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_DEC_PI_ITEM, AGENT_GUIDER_CORRECTION_MODE_PI_ITEM_NAME, "Proportional-Integral", true);
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_DEC_HYSTERESIS_ITEM, AGENT_GUIDER_CORRECTION_MODE_HYSTERESIS_ITEM_NAME, "Hysteresis", false);
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_DEC_LINEAR_TREND_ITEM, AGENT_GUIDER_CORRECTION_MODE_LINEAR_TREND_ITEM_NAME, "Linear Trend", false);
		indigo_init_switch_item(AGENT_GUIDER_CORRECTION_MODE_DEC_RESIST_SWITCH_ITEM, AGENT_GUIDER_CORRECTION_MODE_RESIST_SWITCH_ITEM_NAME, "Resist Switch", false);
		// -------------------------------------------------------------------------------- Drift detection mode
		AGENT_GUIDER_DETECTION_MODE_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_DETECTION_MODE_PROPERTY_NAME, "Agent", "Drift detection mode", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 4);
		if (AGENT_GUIDER_DETECTION_MODE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_DETECTION_SELECTION_ITEM, AGENT_GUIDER_DETECTION_SELECTION_ITEM_NAME, "Selection", true);
		indigo_init_switch_item(AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM, AGENT_GUIDER_DETECTION_WEIGHTED_SELECTION_ITEM_NAME, "Weighted selection", false);
		indigo_init_switch_item(AGENT_GUIDER_DETECTION_DONUTS_ITEM, AGENT_GUIDER_DETECTION_DONUTS_ITEM_NAME, "Donuts", false);
		indigo_init_switch_item(AGENT_GUIDER_DETECTION_CENTROID_ITEM, AGENT_GUIDER_DETECTION_CENTROID_ITEM_NAME, "Centroid", false);

		AGENT_GUIDER_DEC_MODE_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_DEC_MODE_PROPERTY_NAME, "Agent", "Dec guiding mode", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 4);
		if (AGENT_GUIDER_DEC_MODE_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_DEC_MODE_BOTH_ITEM, AGENT_GUIDER_DEC_MODE_BOTH_ITEM_NAME, "North and south", true);
		indigo_init_switch_item(AGENT_GUIDER_DEC_MODE_NORTH_ITEM, AGENT_GUIDER_DEC_MODE_NORTH_ITEM_NAME, "North only", false);
		indigo_init_switch_item(AGENT_GUIDER_DEC_MODE_SOUTH_ITEM, AGENT_GUIDER_DEC_MODE_SOUTH_ITEM_NAME, "South only", false);
		indigo_init_switch_item(AGENT_GUIDER_DEC_MODE_NONE_ITEM, AGENT_GUIDER_DEC_MODE_NONE_ITEM_NAME, "None", false);
		// -------------------------------------------------------------------------------- Guiding outputs
		AGENT_GUIDER_OUTPUT_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_OUTPUT_PROPERTY_NAME, "Agent", "Guiding outputs", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 3);
		if (AGENT_GUIDER_OUTPUT_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_OUTPUT_GUIDER_ITEM, AGENT_GUIDER_OUTPUT_GUIDER_ITEM_NAME, "Guider", true);
		indigo_init_switch_item(AGENT_GUIDER_OUTPUT_AO_ITEM, AGENT_GUIDER_OUTPUT_AO_ITEM_NAME, "AO", false);
		indigo_init_switch_item(AGENT_GUIDER_OUTPUT_BOTH_ITEM, AGENT_GUIDER_OUTPUT_BOTH_ITEM_NAME, "Guider and AO", false);

		AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY = indigo_init_switch_property(NULL, device->name,AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY_NAME, "Agent", "Apply Dec backlash", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_APPLY_DEC_BACKLASH_DISABLED_ITEM, AGENT_GUIDER_APPLY_DEC_BACKLASH_DISABLED_ITEM_NAME, "Disabled", true);
		indigo_init_switch_item(AGENT_GUIDER_APPLY_DEC_BACKLASH_ENABLED_ITEM, AGENT_GUIDER_APPLY_DEC_BACKLASH_ENABLED_ITEM_NAME, "Enabled", false);

		AGENT_START_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_START_PROCESS_PROPERTY_NAME, "Agent", "Start process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 9);
		if (AGENT_START_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_START_PREVIEW_1_ITEM, AGENT_GUIDER_START_PREVIEW_1_ITEM_NAME, "Preview single frame", false);
		indigo_init_switch_item(AGENT_GUIDER_START_PREVIEW_ITEM, AGENT_GUIDER_START_PREVIEW_ITEM_NAME, "Start preview", false);
		indigo_init_switch_item(AGENT_GUIDER_START_CALIBRATION_ITEM, AGENT_GUIDER_START_CALIBRATION_ITEM_NAME, "Start calibration", false);
		indigo_init_switch_item(AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM, AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM_NAME, "Start calibration and guiding", false);
		indigo_init_switch_item(AGENT_GUIDER_START_GUIDING_ITEM, AGENT_GUIDER_START_GUIDING_ITEM_NAME, "Start guiding", false);
		indigo_init_switch_item(AGENT_GUIDER_CLEAR_SELECTION_ITEM, AGENT_GUIDER_CLEAR_SELECTION_ITEM_NAME, "Clear star selection", false);
		indigo_init_switch_item(AGENT_RESET_ITEM, AGENT_RESET_ITEM_NAME, "Reset to defaults", false);
		indigo_init_switch_item(AGENT_GUIDER_START_CAPTURE_DARK_ITEM, AGENT_GUIDER_START_CAPTURE_DARK_ITEM_NAME, "Capture dark frame", false);
		indigo_init_switch_item(AGENT_GUIDER_START_CLEAR_DARK_ITEM, AGENT_GUIDER_START_CLEAR_DARK_ITEM_NAME, "Clear dark frame", false);

		AGENT_ABORT_PROCESS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_ABORT_PROCESS_PROPERTY_NAME, "Agent", "Abort process", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (AGENT_ABORT_PROCESS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_ABORT_PROCESS_ITEM, AGENT_ABORT_PROCESS_ITEM_NAME, "Abort", false);

		AGENT_PROCESS_FEATURES_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_PROCESS_FEATURES_PROPERTY_NAME, "Agent", "Process features", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ANY_OF_MANY_RULE, 11);
		if (AGENT_PROCESS_FEATURES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_ENABLE_LOGGING_FEATURE_ITEM, AGENT_GUIDER_ENABLE_LOGGING_FEATURE_ITEM_NAME, "Enable logging", false);
		indigo_init_switch_item(AGENT_GUIDER_FAIL_ON_CALIBRATION_ERROR_ITEM, AGENT_GUIDER_FAIL_ON_CALIBRATION_ERROR_ITEM_NAME, "Fail on calibration error", false);
		indigo_init_switch_item(AGENT_GUIDER_RESET_ON_CALIBRATION_ERROR_ITEM, AGENT_GUIDER_RESET_ON_CALIBRATION_ERROR_ITEM_NAME, "Reset selection on calibration error", true);
		indigo_init_switch_item(AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM, AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM_NAME, "Fail on guiding error", false);
		indigo_init_switch_item(AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM, AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM_NAME, "Continue on guiding error", true);
		indigo_init_switch_item(AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM, AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM_NAME, "Reset selection on guiding error", false);
		indigo_init_switch_item(AGENT_GUIDER_RESET_ON_GUIDING_ERROR_WAIT_ALL_STARS_ITEM, AGENT_GUIDER_RESET_ON_GUIDING_ERROR_WAIT_ALL_STARS_ITEM_NAME, "Reset selection should wait for all stars before resuming", true);
		indigo_init_switch_item(AGENT_GUIDER_USE_INCLUDE_FOR_DONUTS_ITEM, AGENT_GUIDER_USE_INCLUDE_FOR_DONUTS_ITEM_NAME, "Use include region for DONUTS", false);
		indigo_init_switch_item(AGENT_GUIDER_SUBTRACT_DARK_ITEM, AGENT_GUIDER_SUBTRACT_DARK_ITEM_NAME, "Subtract dark frame", false);
		indigo_init_switch_item(AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM, AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM_NAME, "Use dark frame as defect map", false);
		indigo_init_switch_item(AGENT_GUIDER_USE_STREAMING_ITEM, AGENT_GUIDER_USE_STREAMING_ITEM_NAME, "Guide from camera stream", false);
		//------------------------------------------------------------------------------- Mount orientation
		AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY_NAME, "Agent", "Telescope coordinates", INDIGO_OK_STATE, INDIGO_RW_PERM, 3);
		if (AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_sexagesimal_number_item(AGENT_GUIDER_MOUNT_COORDINATES_RA_ITEM, AGENT_GUIDER_MOUNT_COORDINATES_RA_ITEM_NAME, "Right ascension (0 to 24 hrs)", 0, 24, 1, 0);
		indigo_init_sexagesimal_number_item(AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM, AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM_NAME, "Declination (-90° to +90°)", -90, 90, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM, AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM_NAME, "Side of Pier (-1=E, 1=W, 0=undef)", -1, 1, 1, 0);
		DEVICE_PRIVATE_DATA->cos_dec = 1; /* default dec is 0 until set */
		// -------------------------------------------------------------------------------- Guiding settings
		AGENT_GUIDER_SETTINGS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_GUIDER_SETTINGS_PROPERTY_NAME, "Agent", "Settings", INDIGO_OK_STATE, INDIGO_RW_PERM, 55);
		if (AGENT_GUIDER_SETTINGS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM, AGENT_GUIDER_SETTINGS_EXPOSURE_ITEM_NAME, "Exposure time (s)", 0, 120, 0.1, 1);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_DELAY_ITEM, AGENT_GUIDER_SETTINGS_DELAY_ITEM_NAME, "Delay time (s)", 0, 120, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_STEP_ITEM, AGENT_GUIDER_SETTINGS_STEP_ITEM_NAME, "Calibration step (s, 0 = auto)", 0, CALIBRATION_STEP_MAX, 0.05, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM, AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM_NAME, "Max clear backlash steps", 0, 50, 1, 10);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_BL_DRIFT_ITEM, AGENT_GUIDER_SETTINGS_BL_DRIFT_ITEM_NAME, "Min clear backlash drift (px)", 0, 25, 1, 3);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM, AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM_NAME, "Max calibration steps", 0, 50, 1, 20);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_CAL_DRIFT_ITEM, AGENT_GUIDER_SETTINGS_CAL_DRIFT_ITEM_NAME, "Min calibration drift (px)", 0, 100, 1, 5);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_ANGLE_ITEM, AGENT_GUIDER_SETTINGS_ANGLE_ITEM_NAME, "Angle (°)", -180, 180, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_SOP_ITEM, AGENT_GUIDER_SETTINGS_SOP_ITEM_NAME, "Side of Pier (-1=E, 1=W, 0=undef)", -1, 1, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_BACKLASH_ITEM, AGENT_GUIDER_SETTINGS_BACKLASH_ITEM_NAME, "Dec backlash (px)", 0, 100, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM, AGENT_GUIDER_SETTINGS_SPEED_RA_ITEM_NAME, "RA speed at equator (px/s)", -500, 500, 0.1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM, AGENT_GUIDER_SETTINGS_SPEED_DEC_ITEM_NAME, "Dec speed (px/s)", -500, 500, 0.1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MIN_ERR_ITEM, AGENT_GUIDER_SETTINGS_MIN_ERR_ITEM_NAME, "Min error (px)", 0, 5, 0.1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MIN_PULSE_ITEM, AGENT_GUIDER_SETTINGS_MIN_PULSE_ITEM_NAME, "Min pulse (s)", 0, 1, 0.001, 0.01);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MAX_PULSE_ITEM, AGENT_GUIDER_SETTINGS_MAX_PULSE_ITEM_NAME, "Max pulse (s)", 0, 5, 0.1, 1);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AGG_RA_ITEM, AGENT_GUIDER_SETTINGS_AGG_RA_ITEM_NAME, "RA Proportional aggressiveness (%)", 0, 150, 5, 80);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AGG_DEC_ITEM, AGENT_GUIDER_SETTINGS_AGG_DEC_ITEM_NAME, "Dec Proportional aggressiveness (%)", 0, 150, 5, 80);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_I_GAIN_RA_ITEM, AGENT_GUIDER_SETTINGS_I_GAIN_RA_ITEM_NAME, "RA Integral gain", 0, 10, 0.05, 0.5);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_I_GAIN_DEC_ITEM, AGENT_GUIDER_SETTINGS_I_GAIN_DEC_ITEM_NAME, "Dec Integral gain", 0, 10, 0.05, 0.5);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_STACK_ITEM, AGENT_GUIDER_SETTINGS_STACK_ITEM_NAME, "Integral stack size (frames)", 1, MAX_STACK, 1, 1);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_RA_ITEM, AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_RA_ITEM_NAME, "RA Hysteresis aggressiveness (%)", 0, 150, 5, 70);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_DEC_ITEM, AGENT_GUIDER_SETTINGS_HYSTERESIS_AGG_DEC_ITEM_NAME, "Dec Hysteresis aggressiveness (%)", 0, 150, 5, 70);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_RA_ITEM, AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_RA_ITEM_NAME, "RA Hysteresis (%)", 0, 100, 1, 10);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_DEC_ITEM, AGENT_GUIDER_SETTINGS_HYSTERESIS_HIST_DEC_ITEM_NAME, "Dec Hysteresis (%)", 0, 100, 1, 10);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_RA_ITEM, AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_RA_ITEM_NAME, "RA Linear Trend aggressiveness (%)", 0, 150, 5, 80.0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_DEC_ITEM, AGENT_GUIDER_SETTINGS_LINEAR_TREND_AGG_DEC_ITEM_NAME, "Dec Linear Trend aggressiveness (%)", 0, 150, 5, 80.0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_RESIST_SWITCH_AGG_DEC_ITEM, AGENT_GUIDER_SETTINGS_RESIST_SWITCH_AGG_DEC_ITEM_NAME, "Dec Resist Switch aggressiveness (%)", 0, 150, 5, 100);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_RESIST_SWITCH_FAST_THRSH_DEC_ITEM, AGENT_GUIDER_SETTINGS_RESIST_SWITCH_FAST_THRSH_DEC_ITEM_NAME, "Dec Resist Switch fast-switch threshold (px, 0=disabled)", 0, 20, 0.1, 0.6);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_DITHERING_AMOUNT_ITEM, AGENT_GUIDER_SETTINGS_DITHERING_AMOUNT_ITEM_NAME, "Dithering max amount (px)", 0, 15, 1, 1);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_DITHERING_TIME_LIMIT_ITEM, AGENT_GUIDER_SETTINGS_DITHERING_TIME_LIMIT_ITEM_NAME, "Dithering Settle time limit (s)", 0, 300, 1, 60);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM, AGENT_GUIDER_SETTINGS_DITH_LIMIT_ITEM_NAME, "Dithering min settling limit (frames)", 1, 50, 1, 5);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_PPEC_REACTIVE_GAIN_RA_ITEM, AGENT_GUIDER_SETTINGS_PPEC_REACTIVE_GAIN_RA_ITEM_NAME, "RA PPEC reactive gain (%)", 0, 100, 5, 60);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_PPEC_PRED_GAIN_RA_ITEM, AGENT_GUIDER_SETTINGS_PPEC_PRED_GAIN_RA_ITEM_NAME, "RA PPEC predictive gain (%)", 0, 100, 5, 50);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_PPEC_PERIOD_RA_ITEM, AGENT_GUIDER_SETTINGS_PPEC_PERIOD_RA_ITEM_NAME, "RA PPEC period (s, 0=auto)", 0, 2000, 10, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_PPEC_PERIOD_FIXED_RA_ITEM, AGENT_GUIDER_SETTINGS_PPEC_PERIOD_FIXED_RA_ITEM_NAME, "RA PPEC fixed period (0=auto-adjust, 1=fixed)", 0, 1, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_PPEC_RETAIN_MODEL_RA_ITEM, AGENT_GUIDER_SETTINGS_PPEC_RETAIN_MODEL_RA_ITEM_NAME, "RA PPEC retain model (% of period)", 0, 80, 5, GP_RETAIN_MODEL_PCT);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MKGP_REACTIVE_GAIN_RA_ITEM, AGENT_GUIDER_SETTINGS_MKGP_REACTIVE_GAIN_RA_ITEM_NAME, "RA MKGP reactive gain (%)", 0, 100, 5, 60);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MKGP_PRED_GAIN_RA_ITEM, AGENT_GUIDER_SETTINGS_MKGP_PRED_GAIN_RA_ITEM_NAME, "RA MKGP predictive gain (%)", 0, 100, 5, 50);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MKGP_PERIOD_RA_ITEM, AGENT_GUIDER_SETTINGS_MKGP_PERIOD_RA_ITEM_NAME, "RA MKGP period (s, 0=auto)", 0, 2000, 10, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MKGP_PERIOD_FIXED_RA_ITEM, AGENT_GUIDER_SETTINGS_MKGP_PERIOD_FIXED_RA_ITEM_NAME, "RA MKGP fixed period (0=auto-adjust, 1=fixed)", 0, 1, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_RA_ITEM, AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_RA_ITEM_NAME, "RA MKGP 2nd stage period (s, 0=auto)", 0, 2000, 10, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_FIXED_RA_ITEM, AGENT_GUIDER_SETTINGS_MKGP_PERIOD2_FIXED_RA_ITEM_NAME, "RA MKGP 2nd stage fixed period (0=auto-adjust, 1=fixed)", 0, 1, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_MKGP_RETAIN_MODEL_RA_ITEM, AGENT_GUIDER_SETTINGS_MKGP_RETAIN_MODEL_RA_ITEM_NAME, "RA MKGP retain model (% of period)", 0, 80, 5, GP_RETAIN_MODEL_PCT);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM, AGENT_GUIDER_SETTINGS_AO_ANGLE_ITEM_NAME, "AO angle (°)", -180, 180, 0.1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM, AGENT_GUIDER_SETTINGS_AO_SCALE_RA_ITEM_NAME, "AO RA scale (px/unit)", -100, 100, 0.001, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM, AGENT_GUIDER_SETTINGS_AO_SCALE_DEC_ITEM_NAME, "AO Dec scale (px/unit)", -100, 100, 0.001, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM, AGENT_GUIDER_SETTINGS_AO_TRAVEL_NORTH_ITEM_NAME, "AO travel north (units)", 0, 10000, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM, AGENT_GUIDER_SETTINGS_AO_TRAVEL_SOUTH_ITEM_NAME, "AO travel south (units)", 0, 10000, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM, AGENT_GUIDER_SETTINGS_AO_TRAVEL_EAST_ITEM_NAME, "AO travel east (units)", 0, 10000, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM, AGENT_GUIDER_SETTINGS_AO_TRAVEL_WEST_ITEM_NAME, "AO travel west (units)", 0, 10000, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_AGGRESSIVITY_ITEM, AGENT_GUIDER_SETTINGS_AO_AGGRESSIVITY_ITEM_NAME, "AO aggressiveness (%)", 0, 150, 5, 80);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_MIN_ERROR_ITEM, AGENT_GUIDER_SETTINGS_AO_MIN_ERROR_ITEM_NAME, "AO min error (px)", 0, 5, 0.05, 0.1);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_AO_BUMP_THRESHOLD_ITEM, AGENT_GUIDER_SETTINGS_AO_BUMP_THRESHOLD_ITEM_NAME, "AO bump threshold (% of travel)", 5, 95, 5, 50);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_DARK_FRAMES_ITEM, AGENT_GUIDER_SETTINGS_DARK_FRAMES_ITEM_NAME, "Dark frames", 1, 100, 1, 10);
		indigo_init_number_item(AGENT_GUIDER_SETTINGS_STREAM_SKIP_FRAMES_ITEM, AGENT_GUIDER_SETTINGS_STREAM_SKIP_FRAMES_ITEM_NAME, "Frames skipped after correction", 0, 10, 1, 1);
		// -------------------------------------------------------------------------------- FLIP_REVERSE_DEC
		AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY_NAME, "Agent", "Reverse Dec speed after meridian flip", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 2);
		if (AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_FLIP_REVERSES_DEC_ENABLED_ITEM, AGENT_GUIDER_FLIP_REVERSES_DEC_ENABLED_ITEM_NAME, "Enabled", true);
		indigo_init_switch_item(AGENT_GUIDER_FLIP_REVERSES_DEC_DISABLED_ITEM, AGENT_GUIDER_FLIP_REVERSES_DEC_DISABLED_ITEM_NAME, "Disabled", false);
		// -------------------------------------------------------------------------------- Detected stars
		AGENT_GUIDER_STARS_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_STARS_PROPERTY_NAME, "Agent", "Stars", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, MAX_STAR_COUNT + 1);
		if (AGENT_GUIDER_STARS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		AGENT_GUIDER_STARS_PROPERTY->count = 1;
		indigo_init_switch_item(AGENT_GUIDER_STARS_REFRESH_ITEM, AGENT_GUIDER_STARS_REFRESH_ITEM_NAME, "Refresh", false);
		// -------------------------------------------------------------------------------- Selected star
		AGENT_GUIDER_SELECTION_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_GUIDER_SELECTION_PROPERTY_NAME, "Agent", "Selection", INDIGO_OK_STATE, INDIGO_RW_PERM, 12 + 2 * INDIGO_MAX_MULTISTAR_COUNT);
		if (AGENT_GUIDER_SELECTION_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_GUIDER_SELECTION_RADIUS_ITEM, AGENT_GUIDER_SELECTION_RADIUS_ITEM_NAME, "Radius (px)", 1, 50, 1, 8);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_SUBFRAME_ITEM, AGENT_GUIDER_SELECTION_SUBFRAME_ITEM_NAME, "Subframe", 0, 20, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM, AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM_NAME, "Edge Clipping (px)", 0, 500, 1, 8);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM, AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM_NAME, "Include left (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM, AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM_NAME, "Include top (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM, AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM_NAME, "Include width (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM, AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM_NAME, "Include height (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM, AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM_NAME, "Exclude left (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM, AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM_NAME, "Exclude top (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM, AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM_NAME, "Exclude width (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM, AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM_NAME, "Exclude height (px)", 0, 0xFFFF, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM, AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM_NAME, "Maximum number of stars", 1, INDIGO_MAX_MULTISTAR_COUNT, 1, 1);
		for (int i = 0; i < INDIGO_MAX_MULTISTAR_COUNT; i++) {
			indigo_item *item_x = AGENT_GUIDER_SELECTION_X_ITEM + 2 * i;
			indigo_item *item_y = AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i;
			char name[INDIGO_NAME_SIZE], label[INDIGO_VALUE_SIZE];
			sprintf(name, i ? "%s_%d" : "%s", AGENT_GUIDER_SELECTION_X_ITEM_NAME, i + 1);
			sprintf(label, i ? "Selection #%d X (px)" : "Selection X (px)", i + 1);
			indigo_init_number_item(item_x, name, label, 0, 0xFFFF, 1, 0);
			sprintf(name, i ? "%s_%d" : "%s", AGENT_GUIDER_SELECTION_Y_ITEM_NAME, i + 1);
			sprintf(label, i ? "Selection #%d Y (px)" : "Selection Y (px)", i + 1);
			indigo_init_number_item(item_y, name, label, 0, 0xFFFF, 1, 0);
		}
		AGENT_GUIDER_SELECTION_PROPERTY->count = 14;
		// -------------------------------------------------------------------------------- Guiding stats
		AGENT_GUIDER_STATS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_GUIDER_STATS_PROPERTY_NAME, "Agent", "Statistics", INDIGO_OK_STATE, INDIGO_RO_PERM, 38);
		if (AGENT_GUIDER_STATS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_GUIDER_STATS_PHASE_ITEM, AGENT_GUIDER_STATS_PHASE_ITEM_NAME, "Phase #", -1, 100, 0, INDIGO_GUIDER_PHASE_DONE);
		indigo_init_number_item(AGENT_GUIDER_STATS_FRAME_ITEM, AGENT_GUIDER_STATS_FRAME_ITEM_NAME, "Frame #", 0, 0xFFFFFFFF, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_REFERENCE_X_ITEM, AGENT_GUIDER_STATS_REFERENCE_X_ITEM_NAME, "Reference X (px)", 0, 100000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_REFERENCE_Y_ITEM, AGENT_GUIDER_STATS_REFERENCE_Y_ITEM_NAME, "Reference Y (px)", 0, 100000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_DRIFT_X_ITEM, AGENT_GUIDER_STATS_DRIFT_X_ITEM_NAME, "Drift X (px)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_DRIFT_Y_ITEM, AGENT_GUIDER_STATS_DRIFT_Y_ITEM_NAME, "Drift Y (px)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_DRIFT_RA_ITEM, AGENT_GUIDER_STATS_DRIFT_RA_ITEM_NAME, "Drift RA (px)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_DRIFT_DEC_ITEM, AGENT_GUIDER_STATS_DRIFT_DEC_ITEM_NAME, "Drift Dec (px)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM, AGENT_GUIDER_STATS_DRIFT_RA_S_ITEM_NAME, "Drift RA (\")", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM, AGENT_GUIDER_STATS_DRIFT_DEC_S_ITEM_NAME, "Drift Dec (\")", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_CORR_RA_ITEM, AGENT_GUIDER_STATS_CORR_RA_ITEM_NAME, "Correction RA (s)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_CORR_DEC_ITEM, AGENT_GUIDER_STATS_CORR_DEC_ITEM_NAME, "Correction Dec (s)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_RMSE_RA_ITEM, AGENT_GUIDER_STATS_RMSE_RA_ITEM_NAME, "RMSE RA (px)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_RMSE_DEC_ITEM, AGENT_GUIDER_STATS_RMSE_DEC_ITEM_NAME, "RMSE Dec (px)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_RMSE_RA_S_ITEM, AGENT_GUIDER_STATS_RMSE_RA_S_ITEM_NAME, "RMSE RA (\")", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM, AGENT_GUIDER_STATS_RMSE_DEC_S_ITEM_NAME, "RMSE Dec (\")", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM, AGENT_GUIDER_STATS_RMSE_RA_ST_ITEM_NAME, "RMSE RA short-term (px)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM, AGENT_GUIDER_STATS_RMSE_DEC_ST_ITEM_NAME, "RMSE Dec short-term (px)", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM, AGENT_GUIDER_STATS_RMSE_RA_S_ST_ITEM_NAME, "RMSE RA short-term (\")", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM, AGENT_GUIDER_STATS_RMSE_DEC_S_ST_ITEM_NAME, "RMSE Dec short-term (\")", -1000, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_SNR_ITEM, AGENT_GUIDER_STATS_SNR_ITEM_NAME, "Frame digest SNR", 0, 1000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_DELAY_ITEM, AGENT_GUIDER_STATS_DELAY_ITEM_NAME, "Remaining delay (s)", 0, 100, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_DITHERING_ITEM, AGENT_GUIDER_STATS_DITHERING_ITEM_NAME, "Dithering offset (px)", 0, 100, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_PPEC_LEARNING_ITEM, AGENT_GUIDER_STATS_PPEC_LEARNING_ITEM_NAME, "Predictive PEC learning (%)", 0, 100, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_PPEC_PERIOD_ITEM, AGENT_GUIDER_STATS_PPEC_PERIOD_ITEM_NAME, "Predictive PEC period (s)", 0, 2000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_MKGP_LEARNING_ITEM, AGENT_GUIDER_STATS_MKGP_LEARNING_ITEM_NAME, "Multi Kernel GP learning (%)", 0, 100, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_MKGP_PERIOD_ITEM, AGENT_GUIDER_STATS_MKGP_PERIOD_ITEM_NAME, "Multi Kernel GP period (s)", 0, 2000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_MKGP_PERIOD2_ITEM, AGENT_GUIDER_STATS_MKGP_PERIOD2_ITEM_NAME, "Multi Kernel GP 2nd stage period (s)", 0, 2000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_MKGP_STRENGTH2_ITEM, AGENT_GUIDER_STATS_MKGP_STRENGTH2_ITEM_NAME, "Multi Kernel GP 2nd stage weight (%)", 0, 100, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_CORR_RESPONSE_RA_ITEM, AGENT_GUIDER_STATS_CORR_RESPONSE_RA_ITEM_NAME, "Correction response RA", -1, 1, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_CORR_RESPONSE_DEC_ITEM, AGENT_GUIDER_STATS_CORR_RESPONSE_DEC_ITEM_NAME, "Correction response Dec", -1, 1, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_AO_CORR_RA_ITEM, AGENT_GUIDER_STATS_AO_CORR_RA_ITEM_NAME, "AO correction RA (units)", -10000, 10000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM, AGENT_GUIDER_STATS_AO_CORR_DEC_ITEM_NAME, "AO correction Dec (units)", -10000, 10000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_AO_OFFSET_RA_ITEM, AGENT_GUIDER_STATS_AO_OFFSET_RA_ITEM_NAME, "AO offset RA (units)", -10000, 10000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_AO_OFFSET_DEC_ITEM, AGENT_GUIDER_STATS_AO_OFFSET_DEC_ITEM_NAME, "AO offset Dec (units)", -10000, 10000, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_AO_TRAVEL_RA_ITEM, AGENT_GUIDER_STATS_AO_TRAVEL_RA_ITEM_NAME, "AO travel used RA (%)", 0, 100, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_AO_TRAVEL_DEC_ITEM, AGENT_GUIDER_STATS_AO_TRAVEL_DEC_ITEM_NAME, "AO travel used Dec (%)", 0, 100, 0, 0);
		indigo_init_number_item(AGENT_GUIDER_STATS_SKIPPED_FRAMES_ITEM, AGENT_GUIDER_STATS_SKIPPED_FRAMES_ITEM_NAME, "Stream frames skipped", 0, 0xFFFFFFFF, 0, 0);
		// -------------------------------------------------------------------------------- Logging
		AGENT_GUIDER_LOG_PROPERTY = indigo_init_text_property(NULL, device->name, AGENT_GUIDER_LOG_PROPERTY_NAME, "Agent", "Logging", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (AGENT_GUIDER_LOG_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_text_item(AGENT_GUIDER_LOG_DIR_ITEM, AGENT_GUIDER_LOG_DIR_ITEM_NAME, "Directory", default_log_path);
		indigo_init_text_item(AGENT_GUIDER_LOG_TEMPLATE_ITEM, AGENT_GUIDER_LOG_TEMPLATE_ITEM_NAME, "Name template", "GUIDING_%%y%%m%%d_%%H%%M%%S.csv"); // strftime format specifiers accepted
		// -------------------------------------------------------------------------------- Dithering offsets
		AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY = indigo_init_number_property(NULL, device->name, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY_NAME, "Agent", "Dithering offsets", INDIGO_OK_STATE, INDIGO_RW_PERM, 2);
		if (AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_number_item(AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM, AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM_NAME, "Offset X (px)", -15, 15, 1, 0);
		indigo_init_number_item(AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM, AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM_NAME, "Offset Y (px)", -15, 15, 1, 0);
		// -------------------------------------------------------------------------------- Dithering strategy
		AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY_NAME, "Agent", "Dithering strategy", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_ONE_OF_MANY_RULE, 3);
		if (AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_DITHERING_STRATEGY_RANDOM_SPIRAL_ITEM, AGENT_GUIDER_DITHERING_STRATEGY_RANDOM_SPIRAL_ITEM_NAME, "Randomized spiral", true);
		indigo_init_switch_item(AGENT_GUIDER_DITHERING_STRATEGY_RANDOM_ITEM, AGENT_GUIDER_DITHERING_STRATEGY_RANDOM_ITEM_NAME, "Random", false);
		indigo_init_switch_item(AGENT_GUIDER_DITHERING_STRATEGY_SPIRAL_ITEM, AGENT_GUIDER_DITHERING_STRATEGY_SPIRAL_ITEM_NAME, "Spiral", false);
		// -------------------------------------------------------------------------------- Dither now
		AGENT_GUIDER_DITHER_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_DITHER_PROPERTY_NAME, "Agent", "Dithering", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 2);
		if (AGENT_GUIDER_DITHER_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_DITHER_TRIGGER_ITEM, AGENT_GUIDER_DITHER_TRIGGER_ITEM_NAME, "Trigger", false);
		indigo_init_switch_item(AGENT_GUIDER_DITHER_RESET_ITEM, AGENT_GUIDER_DITHER_RESET_ITEM_NAME, "Reset", false);
		// -------------------------------------------------------------------------------- Reset Predictive PEC
		AGENT_GUIDER_RESET_PPEC_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_RESET_PPEC_PROPERTY_NAME, "Agent", "Reset Predictive PEC", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (AGENT_GUIDER_RESET_PPEC_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_RESET_PPEC_ITEM, AGENT_GUIDER_RESET_PPEC_ITEM_NAME, "Reset learned model", false);
		// -------------------------------------------------------------------------------- Reset Multi Kernel GP
		AGENT_GUIDER_RESET_MKGP_PROPERTY = indigo_init_switch_property(NULL, device->name, AGENT_GUIDER_RESET_MKGP_PROPERTY_NAME, "Agent", "Reset Multi Kernel GP", INDIGO_OK_STATE, INDIGO_RW_PERM, INDIGO_AT_MOST_ONE_RULE, 1);
		if (AGENT_GUIDER_RESET_MKGP_PROPERTY == NULL) {
			return INDIGO_FAILED;
		}
		indigo_init_switch_item(AGENT_GUIDER_RESET_MKGP_ITEM, AGENT_GUIDER_RESET_MKGP_ITEM_NAME, "Reset learned model", false);

		// --------------------------------------------------------------------------------
		CONNECTION_PROPERTY->hidden = true;
		ADDITIONAL_INSTANCES_PROPERTY->hidden = device->base_device != NULL;
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->mutex, NULL);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->last_image_mutex, NULL);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->dark_mutex, NULL);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->stream_process_mutex, NULL);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->stream_control_mutex, NULL);
		pthread_mutex_init(&DEVICE_PRIVATE_DATA->stream_mutex, NULL);
		pthread_cond_init(&DEVICE_PRIVATE_DATA->stream_cond, NULL);
		indigo_load_properties(device, false);
		indigo_set_timer(device, DARK_PRELOAD_PERIOD, dark_preload, &DEVICE_PRIVATE_DATA->dark_preload_timer);
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return agent_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result agent_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (client != NULL && client == FILTER_DEVICE_CONTEXT->client) {
		return INDIGO_OK;
	}
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_DETECTION_MODE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_SETTINGS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_STARS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_SELECTION_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_STATS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_DEC_MODE_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_OUTPUT_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_START_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_ABORT_PROCESS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_DITHER_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_RESET_PPEC_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_RESET_MKGP_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_GUIDER_LOG_PROPERTY);
	INDIGO_DEFINE_MATCHING_PROPERTY(AGENT_PROCESS_FEATURES_PROPERTY);
	return indigo_filter_enumerate_properties(device, client, property);
}

static void stop_process(indigo_device *device) {
	AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
	indigo_cancel_pending_handlers(device);
	if (FILTER_DEVICE_CONTEXT->running_process) {
		abort_process(device);
	}
	indigo_cancel_all_timers(device);
}

static void update_instances(indigo_device *device) {
	// Read before the change below makes ADDITIONAL_INSTANCES OK, a request accepted after it sets the flag again.
	bool restoring = DEVICE_PRIVATE_DATA->instances_restoring;
	for (int i = (int)ADDITIONAL_INSTANCES_COUNT_ITEM->number.value; i < MAX_ADDITIONAL_INSTANCES; i++) {
		indigo_device *additional_device = DEVICE_CONTEXT->additional_device_instances[i];
		if (additional_device != NULL) {
			stop_process(additional_device);
		}
	}
	if (indigo_filter_change_property(device, FILTER_DEVICE_CONTEXT->client, ADDITIONAL_INSTANCES_PROPERTY) == INDIGO_OK && !restoring) {
		save_config(device);
	}
}

static indigo_result agent_change_property(indigo_device *device, indigo_client *client, indigo_property *property) {
	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match(FILTER_CCD_LIST_PROPERTY, property)) {
// -------------------------------------------------------------------------------- FILTER_CCD_LIST_PROPERTY
		if (!FILTER_DEVICE_CONTEXT->running_process) {
			bool reset_selection = true;
			for (int i = 0; i < property->count; i++) {
				if (property->items[i].sw.value) {
					for (int j = 0; j < FILTER_CCD_LIST_PROPERTY->count; j++) {
						if (FILTER_CCD_LIST_PROPERTY->items[j].sw.value) {
							if (!strcmp(property->items[i].name, FILTER_CCD_LIST_PROPERTY->items[j].name))
								reset_selection = false;
							break;
						}
					}
				}
			}
			if (reset_selection) {
				for (int i = 0; i < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
					indigo_item *item_x = AGENT_GUIDER_SELECTION_X_ITEM + 2 * i;
					indigo_item *item_y = AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i;
					item_x->number.target = item_x->number.value = 0;
					item_y->number.target = item_y->number.value = 0;
				}
				indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
			}
		}
	} else if (indigo_property_match(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_CORRECTION_MODE_RA
		if (FILTER_DEVICE_CONTEXT->running_process) {
			indigo_update_property(device, AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY, "Warning: RA correction mode can not be changed while process is running!");
			return INDIGO_OK;
		}
		indigo_property_copy_values(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY, property, false);
		/* no process runs, so the selected mode's model can be read directly */
		update_gp_stats(device);
		indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
		AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_CORRECTION_MODE_DEC
		if (FILTER_DEVICE_CONTEXT->running_process) {
			indigo_update_property(device, AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY, "Warning: Dec correction mode can not be changed while process is running!");
			return INDIGO_OK;
		}
		indigo_property_copy_values(AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY, property, false);
		AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_DETECTION_MODE_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_DETECTION_MODE
		if (FILTER_DEVICE_CONTEXT->running_process) {
			indigo_update_property(device, AGENT_GUIDER_DETECTION_MODE_PROPERTY, "Warning: Detection mode can not be changed while process is running!");
			return INDIGO_OK;
		}
		indigo_property_copy_values(AGENT_GUIDER_DETECTION_MODE_PROPERTY, property, false);
		AGENT_GUIDER_DETECTION_MODE_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_GUIDER_DETECTION_MODE_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_DEC_MODE_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_DEC_MODE
		bool is_current_dec_guiding_both = AGENT_GUIDER_DEC_MODE_BOTH_ITEM->sw.value;
		bool is_requested_dec_guiding_both = indigo_get_switch(property, AGENT_GUIDER_DEC_MODE_BOTH_ITEM_NAME);
		if ((!FILTER_DEVICE_CONTEXT->running_process) || (FILTER_DEVICE_CONTEXT->running_process && !AGENT_GUIDER_START_GUIDING_ITEM->sw.value) || (FILTER_DEVICE_CONTEXT->running_process && AGENT_GUIDER_START_GUIDING_ITEM->sw.value && !(is_current_dec_guiding_both || is_requested_dec_guiding_both))) {
			indigo_property_copy_values(AGENT_GUIDER_DEC_MODE_PROPERTY, property, false);
			AGENT_GUIDER_DEC_MODE_PROPERTY->state = INDIGO_OK_STATE;
			save_config(device);
			indigo_update_property(device, AGENT_GUIDER_DEC_MODE_PROPERTY, NULL);
		} else {
			indigo_update_property(device, AGENT_GUIDER_DEC_MODE_PROPERTY, "Warning: Can not change declination guiding method to/from 'North and South' while guiding!");
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_OUTPUT_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_OUTPUT
		if (FILTER_DEVICE_CONTEXT->running_process || AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			indigo_update_property(device, AGENT_GUIDER_OUTPUT_PROPERTY, "Warning: Guiding outputs can not be changed while process is running!");
			return INDIGO_OK;
		}
		indigo_property_copy_values(AGENT_GUIDER_OUTPUT_PROPERTY, property, false);
		AGENT_GUIDER_OUTPUT_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_GUIDER_OUTPUT_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_APPLY_DEC_BACKLASH
		indigo_property_copy_values(AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY, property, false);
		AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_MOUNT_COORDINATES
		double dec = AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.value;
		indigo_property_copy_values(AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY, property, false);
		AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY->state = INDIGO_OK_STATE;
		if (dec != AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.target) {
			DEVICE_PRIVATE_DATA->cos_dec = fmax(cos(-PI * AGENT_GUIDER_MOUNT_COORDINATES_DEC_ITEM->number.value / 180), MIN_COS_DEC);
		}
		/* force -1, 0, 1 */
		if (AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.target != 0) {
			AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.value =
			AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.target = copysign(1.0, AGENT_GUIDER_MOUNT_COORDINATES_SOP_ITEM->number.target);
		}
		indigo_update_property(device, AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_DITHERING_OFFSETS
		double dith_x = AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target;
		double dith_y = AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target;
		indigo_property_copy_values(AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, property, false);
		if (!AGENT_GUIDER_DEC_MODE_BOTH_ITEM->sw.value) {
			/* If Dec guiding is not "North and South" do not dither in Dec.
			   Note: we preserve the requested amount of dithering but we do it in RA only.
			*/
			double angle = -PI * get_rotation_angle(device) / 180;
			double sign = copysign(1.0, AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target) * copysign(1.0, AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target);
			double dith_total = sign * sqrt(AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target * AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target + AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target * AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target);
			AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value = dith_total * cos(angle);
			AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value = dith_total * sin(angle);
			if (dith_x != AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target || dith_y != AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME,
					"Dithering request altered as Dec dithering is disabled, requested X/Y: %.3f/%.3f calculated X/Y: %.3f/%.3f",
					AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target,
					AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target,
					AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value,
					AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value
				);
			}
		} else {
			if (dith_x != AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target || dith_y != AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target) {
				INDIGO_DRIVER_DEBUG(DRIVER_NAME,
					"Dithering requested X/Y: %.3f/%.3f",
					AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value,
					AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value
				);
			}
		}
		bool update_stats = false;
		if (DEVICE_PRIVATE_DATA->reference->algorithm == centroid) {
			AGENT_GUIDER_STATS_REFERENCE_X_ITEM->number.value = DEVICE_PRIVATE_DATA->reference->centroid_x + AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value;
			AGENT_GUIDER_STATS_REFERENCE_Y_ITEM->number.value = DEVICE_PRIVATE_DATA->reference->centroid_y + AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value;
			update_stats = true;
		}
		/* Important: We compare dithering X and Y targets because values will be changed in case we dither in RA only and in this case
		   every guider settings item update (not only dithering related) will trigger dithering. Changing guider settings may happen in
		   the middle of the exposure.
		*/
		if ((int)AGENT_GUIDER_STATS_PHASE_ITEM->number.value == INDIGO_GUIDER_PHASE_GUIDING && (dith_x != AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.target || dith_y != AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.target)) {
			double diff_x = fabs(AGENT_GUIDER_DITHERING_OFFSETS_X_ITEM->number.value - dith_x);
			double diff_y = fabs(AGENT_GUIDER_DITHERING_OFFSETS_Y_ITEM->number.value - dith_y);
			DEVICE_PRIVATE_DATA->rmse_ra_sum =
			DEVICE_PRIVATE_DATA->rmse_dec_sum =
			DEVICE_PRIVATE_DATA->rmse_ra_s_sum =
			DEVICE_PRIVATE_DATA->rmse_dec_s_sum = 0;
			DEVICE_PRIVATE_DATA->rmse_ra_threshold = 1.5 * AGENT_GUIDER_STATS_RMSE_RA_ITEM->number.value + AGENT_GUIDER_SETTINGS_MIN_ERR_ITEM->number.value/2.0;
			DEVICE_PRIVATE_DATA->rmse_dec_threshold = 1.5 * AGENT_GUIDER_STATS_RMSE_DEC_ITEM->number.value + AGENT_GUIDER_SETTINGS_MIN_ERR_ITEM->number.value/2.0;
			INDIGO_DRIVER_DEBUG(DRIVER_NAME, "Dithering RMSE RA threshold = %g, RMSE DEC threshold = %g ", DEVICE_PRIVATE_DATA->rmse_ra_threshold, DEVICE_PRIVATE_DATA->rmse_dec_threshold);
			AGENT_GUIDER_STATS_DITHERING_ITEM->number.value = round(1000 * fmax(fabs(diff_x), fabs(diff_y))) / 1000;
			update_stats = true;
		}
		if (update_stats) {
			indigo_update_property(device, AGENT_GUIDER_STATS_PROPERTY, NULL);
		}
		AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_SETTINGS_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_SETTINGS
		indigo_property_copy_values(AGENT_GUIDER_SETTINGS_PROPERTY, property, false);
		AGENT_GUIDER_SETTINGS_STACK_ITEM->number.value = AGENT_GUIDER_SETTINGS_STACK_ITEM->number.target = (int)AGENT_GUIDER_SETTINGS_STACK_ITEM->number.target;
		AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM->number.value = AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM->number.target = (int)AGENT_GUIDER_SETTINGS_BL_STEPS_ITEM->number.target;
		AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.value = AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.target = (int)AGENT_GUIDER_SETTINGS_CAL_STEPS_ITEM->number.target;
		/* force -1, 0, 1 */
		if (AGENT_GUIDER_SETTINGS_SOP_ITEM->number.target != 0) {
			AGENT_GUIDER_SETTINGS_SOP_ITEM->number.value =
			AGENT_GUIDER_SETTINGS_SOP_ITEM->number.target = copysign(1.0, AGENT_GUIDER_SETTINGS_SOP_ITEM->number.target);
		}
		save_config(device);
		AGENT_GUIDER_SETTINGS_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_GUIDER_SETTINGS_PROPERTY, NULL);
	} else if (indigo_property_match(AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY, property)) {
	// -------------------------------------------------------------------------------- AGENT_GUIDER_FLIP_REVERSES_DEC
		indigo_property_copy_values(AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY, property, false);
		AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY->state = INDIGO_OK_STATE;
		save_config(device);
		indigo_update_property(device, AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_STARS_PROPERTY, property)) {
	// -------------------------------------------------------------------------------- AGENT_GUIDER_STARS
		if (AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && AGENT_GUIDER_STARS_PROPERTY->state != INDIGO_BUSY_STATE) {
			indigo_property_copy_values(AGENT_GUIDER_STARS_PROPERTY, property, false);
			if (AGENT_GUIDER_STARS_REFRESH_ITEM->sw.value) {
				AGENT_GUIDER_STARS_REFRESH_ITEM->sw.value = false;
				AGENT_GUIDER_STARS_PROPERTY->state = INDIGO_BUSY_STATE;
				indigo_update_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
				indigo_set_timer(device, 0, AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value || AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value ? dark_checked_find_stars : find_stars_process, NULL);
			} else {
				for (int i = 1; i < AGENT_GUIDER_STARS_PROPERTY->count; i++) {
					if (AGENT_GUIDER_STARS_PROPERTY->items[i].sw.value) {
						int j = atoi(AGENT_GUIDER_STARS_PROPERTY->items[i].name);
						AGENT_GUIDER_SELECTION_X_ITEM->number.target = AGENT_GUIDER_SELECTION_X_ITEM->number.value = DEVICE_PRIVATE_DATA->stars[j].x;
						AGENT_GUIDER_SELECTION_Y_ITEM->number.target = AGENT_GUIDER_SELECTION_Y_ITEM->number.value = DEVICE_PRIVATE_DATA->stars[j].y;
						indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
						AGENT_GUIDER_STARS_PROPERTY->items[i].sw.value = false;
					}
				}
				AGENT_GUIDER_STARS_PROPERTY->state = INDIGO_OK_STATE;
			}
		}
		indigo_update_property(device, AGENT_GUIDER_STARS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_SELECTION_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_SELECTION
		if (FILTER_DEVICE_CONTEXT->running_process) {
			indigo_item *item = indigo_get_item(property, AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM_NAME);
			if (item && AGENT_GUIDER_SELECTION_EDGE_CLIPPING_ITEM->number.value != item->number.value) {
				indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, "Warning: Edge clipping can not be changed while process is running!");
				return INDIGO_OK;
			}
			item = indigo_get_item(property, AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM_NAME);
			if (item && AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value != item->number.value) {
				indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, "Warning: Star count can not be changed while process is running!");
				return INDIGO_OK;
			}
		}
		int count = (int)AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value;
		double include_left = AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value;
		double include_top = AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value;
		double include_width = AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value;
		double include_height = AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value;
		double exclude_left = AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value;
		double exclude_top = AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value;
		double exclude_width = AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value;
		double exclude_height = AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value;
		indigo_property_copy_values(AGENT_GUIDER_SELECTION_PROPERTY, property, false);
		bool force = include_left != AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value || include_top != AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value || include_width != AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value || include_height != AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value || exclude_left != AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value|| exclude_top != AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value || exclude_width != AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value || exclude_height != AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value;
		validate_include_region(device, force);
		AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value = AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.target = (int)AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.target;
		if (count != AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value) {
			indigo_delete_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
			AGENT_GUIDER_SELECTION_PROPERTY->count = (int)((AGENT_GUIDER_SELECTION_X_ITEM - AGENT_GUIDER_SELECTION_PROPERTY->items) + 2 * AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value);
			for (int i = 0; i < AGENT_GUIDER_SELECTION_STAR_COUNT_ITEM->number.value; i++) {
				indigo_item *item_x = AGENT_GUIDER_SELECTION_X_ITEM + 2 * i;
				indigo_item *item_y = AGENT_GUIDER_SELECTION_Y_ITEM + 2 * i;
				item_x->number.value = item_x->number.target = 0;
				item_y->number.value = item_y->number.target = 0;
			}
			indigo_define_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
		}
		save_config(device);
		AGENT_GUIDER_SELECTION_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_START_PROCESS_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_START_PROCESS
		if (AGENT_START_PROCESS_PROPERTY->state != INDIGO_BUSY_STATE && AGENT_GUIDER_STARS_PROPERTY->state != INDIGO_BUSY_STATE) {
			indigo_property_copy_values(AGENT_START_PROCESS_PROPERTY, property, false);
			bool operation_selected = false;
			for (int i = 0; i < AGENT_START_PROCESS_PROPERTY->count; i++) {
				operation_selected |= AGENT_START_PROCESS_PROPERTY->items[i].sw.value;
			}
			if (!operation_selected) {
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
				return INDIGO_OK;
			}
			AGENT_START_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
			indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, NULL);
			if (!AGENT_GUIDER_START_CAPTURE_DARK_ITEM->sw.value) {
				DEVICE_PRIVATE_DATA->dark_cover_requested = false;
			}
			AGENT_GUIDER_STATS_SKIPPED_FRAMES_ITEM->number.value = 0;
			if (AGENT_RESET_ITEM->sw.value) {
				factory_reset(device);
				AGENT_RESET_ITEM->sw.value = false;
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "Reset to defaults");
			} else if (AGENT_GUIDER_CLEAR_SELECTION_ITEM->sw.value) {
				indigo_set_timer(device, 0, clear_selection_process, NULL);
			} else if (AGENT_GUIDER_START_CLEAR_DARK_ITEM->sw.value) {
				indigo_set_timer(device, 0, clear_dark_process, NULL);
			} else if (INDIGO_FILTER_CCD_SELECTED) {
				if (AGENT_GUIDER_START_CAPTURE_DARK_ITEM->sw.value) {
					indigo_set_timer(device, 0, capture_dark_process, NULL);
				} else if (AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value || AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value) {
					indigo_set_timer(device, 0, dark_checked_start, NULL);
				} else if (AGENT_GUIDER_START_PREVIEW_1_ITEM->sw.value) {
					indigo_set_timer(device, 0, preview_1_process, NULL);
				} else if (AGENT_GUIDER_START_PREVIEW_ITEM->sw.value) {
					indigo_set_timer(device, 0, preview_process_stream, NULL);
				} else if (AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value) {
					indigo_set_timer(device, 0, calibrate_process, NULL);
				} else if (AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value) {
					indigo_set_timer(device, 0, calibrate_and_guide_process_stream, NULL);
				} else if (AGENT_GUIDER_START_GUIDING_ITEM->sw.value) {
					indigo_set_timer(device, 0, guide_process_stream, NULL);
				}
			} else {
				AGENT_GUIDER_START_PREVIEW_1_ITEM->sw.value = AGENT_GUIDER_START_PREVIEW_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_ITEM->sw.value = AGENT_GUIDER_START_CALIBRATION_AND_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_GUIDING_ITEM->sw.value = AGENT_GUIDER_START_CAPTURE_DARK_ITEM->sw.value = false;
				AGENT_START_PROCESS_PROPERTY->state = INDIGO_ALERT_STATE;
				indigo_update_property(device, AGENT_START_PROCESS_PROPERTY, "No guider camera is selected");
			}
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_ABORT_PROCESS_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_ABORT_PROCESS
		if (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE || AGENT_GUIDER_STARS_PROPERTY->state == INDIGO_BUSY_STATE) {
			indigo_property_copy_values(AGENT_ABORT_PROCESS_PROPERTY, property, false);
			AGENT_ABORT_PROCESS_PROPERTY->state = INDIGO_BUSY_STATE;
			abort_process(device);
		}
		AGENT_ABORT_PROCESS_ITEM->sw.value = false;
		indigo_update_property(device, AGENT_ABORT_PROCESS_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_DITHERING_STRATEGY
		indigo_property_copy_values(AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY, property, false);
		AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY->state = INDIGO_OK_STATE;
		srand((unsigned int)time(NULL));
		DEVICE_PRIVATE_DATA->dither_num = 0;
		save_config(device);
		indigo_update_property(device, AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY, NULL);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_DITHER_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_DITHER
		if (AGENT_GUIDER_DITHER_PROPERTY->state != INDIGO_BUSY_STATE) {
			indigo_property_copy_values(AGENT_GUIDER_DITHER_PROPERTY, property, false);
			if (AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value) {
				AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_BUSY_STATE;
				indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, NULL);
				indigo_set_timer(device, 0, do_dither, NULL);
			} else if (AGENT_GUIDER_DITHER_RESET_ITEM->sw.value) {
				srand((unsigned int)time(NULL));
				DEVICE_PRIVATE_DATA->dither_num = 0;
				AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value = false;
				AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
				AGENT_GUIDER_DITHER_PROPERTY->state = INDIGO_OK_STATE;
				indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, "Dithering reset");
			} else {
				AGENT_GUIDER_DITHER_TRIGGER_ITEM->sw.value = false;
				AGENT_GUIDER_DITHER_RESET_ITEM->sw.value = false;
				indigo_update_property(device, AGENT_GUIDER_DITHER_PROPERTY, NULL);
			}
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_RESET_PPEC_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_GUIDER_RESET_PPEC
		indigo_property_copy_values(AGENT_GUIDER_RESET_PPEC_PROPERTY, property, false);
		handle_gp_reset(device, AGENT_GUIDER_RESET_PPEC_PROPERTY, false);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_RESET_MKGP_PROPERTY, property)) {
		// -------------------------------------------------------------------------------- AGENT_GUIDER_RESET_MKGP
		indigo_property_copy_values(AGENT_GUIDER_RESET_MKGP_PROPERTY, property, false);
		handle_gp_reset(device, AGENT_GUIDER_RESET_MKGP_PROPERTY, true);
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_GUIDER_LOG_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_GUIDER_LOG
		if (AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE) {
			AGENT_GUIDER_LOG_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, AGENT_GUIDER_LOG_PROPERTY, "Guider log settings can't be changed while any process is in progress");
		} else {
			indigo_property_copy_values(AGENT_GUIDER_LOG_PROPERTY, property, false);
			char *path = AGENT_GUIDER_LOG_DIR_ITEM->text.value;
			int len = (int)strlen(path);
			if (path[len - 1] != '/') {
				path[len++] = '/';
				path[len] = 0;
			}
			AGENT_GUIDER_LOG_PROPERTY->state = INDIGO_OK_STATE;
			indigo_update_property(device, AGENT_GUIDER_LOG_PROPERTY, NULL);
			save_config(device);
		}
		return INDIGO_OK;
	} else if (indigo_property_match(AGENT_PROCESS_FEATURES_PROPERTY, property)) {
// -------------------------------------------------------------------------------- AGENT_PROCESS_FEATURES
		bool fail_on_calibration_error = AGENT_GUIDER_FAIL_ON_CALIBRATION_ERROR_ITEM->sw.value;
		bool reset_on_calibration_error = AGENT_GUIDER_RESET_ON_CALIBRATION_ERROR_ITEM->sw.value;
		bool fail_on_guiding_error = AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM->sw.value;
		bool continue_on_guiding_error = AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value;
		bool reset_on_guiding_error = AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM->sw.value;
		bool subtract_dark = AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value;
		bool use_dark_defect_map = AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value;
		indigo_property_copy_values(AGENT_PROCESS_FEATURES_PROPERTY, property, false);
		if (!reset_on_calibration_error && AGENT_GUIDER_RESET_ON_CALIBRATION_ERROR_ITEM->sw.value) {
			AGENT_GUIDER_FAIL_ON_CALIBRATION_ERROR_ITEM->sw.value = false;
		} else if (!fail_on_calibration_error && AGENT_GUIDER_FAIL_ON_CALIBRATION_ERROR_ITEM->sw.value) {
			AGENT_GUIDER_RESET_ON_CALIBRATION_ERROR_ITEM->sw.value = false;
		}
		if (!reset_on_guiding_error && AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM->sw.value) {
			AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM->sw.value = false;
			AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value = false;
		} else if (!continue_on_guiding_error && AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value) {
			AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM->sw.value = false;
			AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM->sw.value = false;
		} else if (!fail_on_guiding_error && AGENT_GUIDER_FAIL_ON_GUIDING_ERROR_ITEM->sw.value) {
			AGENT_GUIDER_CONTINUE_ON_GUIDING_ERROR_ITEM->sw.value = false;
			AGENT_GUIDER_RESET_ON_GUIDING_ERROR_ITEM->sw.value = false;
		}
		if (!subtract_dark && AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value) {
			AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value = false;
		} else if (!use_dark_defect_map && AGENT_GUIDER_USE_DARK_DEFECT_MAP_ITEM->sw.value) {
			AGENT_GUIDER_SUBTRACT_DARK_ITEM->sw.value = false;
		}
		AGENT_PROCESS_FEATURES_PROPERTY->state = INDIGO_OK_STATE;
		indigo_update_property(device, AGENT_PROCESS_FEATURES_PROPERTY, NULL);
		save_config(device);
		return INDIGO_OK;
	} else if (!strcmp(property->device, device->name) && !strcmp(property->name, CCD_ABORT_EXPOSURE_PROPERTY_NAME)) {
// -------------------------------------------------------------------------------- CCD_ABORT_EXPOSURE of the selected camera
		indigo_item *abort_item = indigo_get_item(property, CCD_ABORT_EXPOSURE_ITEM_NAME);
		if (abort_item && abort_item->sw.value && AGENT_START_PROCESS_PROPERTY->state == INDIGO_BUSY_STATE && AGENT_GUIDER_START_PREVIEW_1_ITEM->sw.value) {
			DEVICE_PRIVATE_DATA->preview_1_aborted = true;
		}
		return indigo_filter_change_property(device, client, property);
	} else if (indigo_property_match(ADDITIONAL_INSTANCES_PROPERTY, property)) {
// -------------------------------------------------------------------------------- ADDITIONAL_INSTANCES
		if (FILTER_DEVICE_CONTEXT->client == NULL) {
			// During configuration loading, client attach owns initial instance creation.
			return indigo_filter_change_property(device, client, property);
		}
		if (ADDITIONAL_INSTANCES_PROPERTY->state != INDIGO_BUSY_STATE) {
			indigo_property_copy_values(ADDITIONAL_INSTANCES_PROPERTY, property, false);
			ADDITIONAL_INSTANCES_PROPERTY->state = INDIGO_BUSY_STATE;
			indigo_update_property(device, ADDITIONAL_INSTANCES_PROPERTY, NULL);
			// The timer runs after the replay of a configuration load has returned, it must not save for it either.
			DEVICE_PRIVATE_DATA->instances_restoring = DEVICE_PRIVATE_DATA->restoring;
			// Joining workers must run outside the bus change callback's device lock.
			indigo_set_timer(device, 0, update_instances, NULL);
		}
		return INDIGO_OK;
	}
	// -------------------------------------------------------------------------------- CONFIG.SAVE
	if (indigo_property_match(CONFIG_PROPERTY, property) && property->type == INDIGO_SWITCH_VECTOR && indigo_switch_match(CONFIG_SAVE_ITEM, property) && CONFIG_PROPERTY->state != INDIGO_BUSY_STATE) {
		/* The generic save writes ADDITIONAL_INSTANCES only and would truncate the file to it, dropping the agent settings. */
		if (!save_config(device)) {
			CONFIG_SAVE_ITEM->sw.value = false;
			CONFIG_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_update_property(device, CONFIG_PROPERTY, "Configuration is being loaded or saved, it was not saved");
		}
		return INDIGO_OK;
	}
	return indigo_filter_change_property(device, client, property);
}

// Settings replayed by a configuration load (the CONFIG_READER client) are applied without saving them again.
static indigo_result agent_change_property_or_restore(indigo_device *device, indigo_client *client, indigo_property *property) {
	if (client != NULL && !strcmp(client->name, CONFIG_READER)) {
		DEVICE_PRIVATE_DATA->restoring = true;
		indigo_result result = agent_change_property(device, client, property);
		DEVICE_PRIVATE_DATA->restoring = false;
		return result;
	}
	return agent_change_property(device, client, property);
}

static indigo_result agent_device_detach(indigo_device *device) {
	assert(device != NULL);
	indigo_cancel_timer_sync(device, &DEVICE_PRIVATE_DATA->dark_preload_timer);
	stop_process(device);
	save_config(device);
	indigo_release_property(AGENT_GUIDER_CORRECTION_MODE_RA_PROPERTY);
	indigo_release_property(AGENT_GUIDER_CORRECTION_MODE_DEC_PROPERTY);
	indigo_release_property(AGENT_GUIDER_DETECTION_MODE_PROPERTY);
	indigo_release_property(AGENT_START_PROCESS_PROPERTY);
	indigo_release_property(AGENT_ABORT_PROCESS_PROPERTY);
	indigo_release_property(AGENT_GUIDER_MOUNT_COORDINATES_PROPERTY);
	indigo_release_property(AGENT_GUIDER_SETTINGS_PROPERTY);
	indigo_release_property(AGENT_GUIDER_FLIP_REVERSES_DEC_PROPERTY);
	indigo_release_property(AGENT_GUIDER_STARS_PROPERTY);
	indigo_release_property(AGENT_GUIDER_SELECTION_PROPERTY);
	indigo_release_property(AGENT_GUIDER_STATS_PROPERTY);
	indigo_release_property(AGENT_GUIDER_DEC_MODE_PROPERTY);
	indigo_release_property(AGENT_GUIDER_OUTPUT_PROPERTY);
	indigo_release_property(AGENT_GUIDER_APPLY_DEC_BACKLASH_PROPERTY);
	indigo_release_property(AGENT_GUIDER_DITHERING_OFFSETS_PROPERTY);
	indigo_release_property(AGENT_GUIDER_DITHERING_STRATEGY_PROPERTY);
	indigo_release_property(AGENT_GUIDER_DITHER_PROPERTY);
	indigo_release_property(AGENT_GUIDER_RESET_PPEC_PROPERTY);
	indigo_release_property(AGENT_GUIDER_RESET_MKGP_PROPERTY);
	indigo_release_property(AGENT_GUIDER_LOG_PROPERTY);
	indigo_release_property(AGENT_PROCESS_FEATURES_PROPERTY);
	for (int i = 0; i <= INDIGO_MAX_MULTISTAR_COUNT; i++) {
		indigo_delete_frame_digest(DEVICE_PRIVATE_DATA->reference + i);
	}
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->mutex);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->last_image_mutex);
	indigo_safe_free(DEVICE_PRIVATE_DATA->last_image);
	DEVICE_PRIVATE_DATA->last_image_size = 0;
	indigo_safe_free(DEVICE_PRIVATE_DATA->received_image);
	DEVICE_PRIVATE_DATA->received_image_size = 0;
	dark_free(&DEVICE_PRIVATE_DATA->dark);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->dark_mutex);
	indigo_safe_free(DEVICE_PRIVATE_DATA->stream_image);
	DEVICE_PRIVATE_DATA->stream_image = NULL;
	pthread_cond_destroy(&DEVICE_PRIVATE_DATA->stream_cond);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->stream_mutex);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->stream_control_mutex);
	pthread_mutex_destroy(&DEVICE_PRIVATE_DATA->stream_process_mutex);
	indigo_gp_guider_destroy(DEVICE_PRIVATE_DATA->ppec_ra.model);
	DEVICE_PRIVATE_DATA->ppec_ra.model = NULL;
	indigo_gp_guider_destroy(DEVICE_PRIVATE_DATA->mkgp_ra.model);
	DEVICE_PRIVATE_DATA->mkgp_ra.model = NULL;
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_filter_device_detach(device);
}

// -------------------------------------------------------------------------------- INDIGO agent client implementation

static indigo_result agent_define_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device) {
		if (!strcmp(property->name, CCD_BIN_PROPERTY_NAME)) {
			if (property->state == INDIGO_OK_STATE) {
				bool reset_selection = false;
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (strcmp(item->name, CCD_BIN_HORIZONTAL_ITEM_NAME) == 0) {
						if (CLIENT_PRIVATE_DATA->bin_x != item->number.value) {
							CLIENT_PRIVATE_DATA->bin_x = (int)item->number.value;
							reset_selection = true;
						}
					} else if (strcmp(item->name, CCD_BIN_VERTICAL_ITEM_NAME) == 0) {
						if (CLIENT_PRIVATE_DATA->bin_y != item->number.value) {
							CLIENT_PRIVATE_DATA->bin_y = (int)item->number.value;
							reset_selection = true;
						}
					}
				}
				if (reset_selection) {
					CLIENT_PRIVATE_DATA->last_width = (int)(CLIENT_PRIVATE_DATA->frame[2] / CLIENT_PRIVATE_DATA->bin_x);
					CLIENT_PRIVATE_DATA->last_height = (int)(CLIENT_PRIVATE_DATA->frame[3] / CLIENT_PRIVATE_DATA->bin_y);
					AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = 0;
					validate_include_region(device, false);
					clear_selection(device);
				}
			}
		} else {
			snoop_changes(client, device, property);
		}
	}
	return indigo_filter_define_property(client, device, property, message);
}

static indigo_result agent_update_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device && stream_store_frame(device, property)) {
		return indigo_filter_update_property(client, device, property, message);
	}
	if (device == FILTER_CLIENT_CONTEXT->device) {
		if (!strcmp(property->name, CCD_IMAGE_PROPERTY_NAME)) {
			if (property->state == INDIGO_OK_STATE) {
				indigo_item *item = property->items;
				INDIGO_COPY_VALUE(CLIENT_PRIVATE_DATA->last_image_url, item->blob.url);
				if (pthread_mutex_trylock(&DEVICE_PRIVATE_DATA->last_image_mutex) == 0) {
					if (item->blob.value) {
						CLIENT_PRIVATE_DATA->received_image = indigo_safe_realloc(CLIENT_PRIVATE_DATA->received_image, item->blob.size);
						memcpy(CLIENT_PRIVATE_DATA->received_image, item->blob.value, item->blob.size);
						CLIENT_PRIVATE_DATA->received_image_size = item->blob.size;
						if (validate_include_region(device, false)) {
							indigo_update_property(device, AGENT_GUIDER_SELECTION_PROPERTY, NULL);
						}
					} else if (CLIENT_PRIVATE_DATA->received_image) {
						free(CLIENT_PRIVATE_DATA->received_image);
						CLIENT_PRIVATE_DATA->received_image_size = 0;
						CLIENT_PRIVATE_DATA->received_image = NULL;
					}
					pthread_mutex_unlock(&DEVICE_PRIVATE_DATA->last_image_mutex);
				}
			}
		} else if (!strcmp(property->name, CCD_BIN_PROPERTY_NAME)) {
			if (property->state == INDIGO_OK_STATE) {
				bool reset_selection = false;
				for (int i = 0; i < property->count; i++) {
					indigo_item *item = property->items + i;
					if (strcmp(item->name, CCD_BIN_HORIZONTAL_ITEM_NAME) == 0) {
						if (CLIENT_PRIVATE_DATA->bin_x != item->number.value) {
							CLIENT_PRIVATE_DATA->bin_x = (int)item->number.value;
							reset_selection = true;
						}
					} else if (strcmp(item->name, CCD_BIN_VERTICAL_ITEM_NAME) == 0) {
						if (CLIENT_PRIVATE_DATA->bin_y != item->number.value) {
							CLIENT_PRIVATE_DATA->bin_y = (int)item->number.value;
							reset_selection = true;
						}
					}
				}
				if (reset_selection) {
					CLIENT_PRIVATE_DATA->last_width = (int)(CLIENT_PRIVATE_DATA->frame[2] / CLIENT_PRIVATE_DATA->bin_x);
					CLIENT_PRIVATE_DATA->last_height = (int)(CLIENT_PRIVATE_DATA->frame[3] / CLIENT_PRIVATE_DATA->bin_y);
					AGENT_GUIDER_SELECTION_INCLUDE_LEFT_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_TOP_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_WIDTH_ITEM->number.value = AGENT_GUIDER_SELECTION_INCLUDE_HEIGHT_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_LEFT_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_TOP_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_WIDTH_ITEM->number.value = AGENT_GUIDER_SELECTION_EXCLUDE_HEIGHT_ITEM->number.value = 0;
					validate_include_region(device, false);
					clear_selection(device);
				}
			}
		} else {
			snoop_changes(client, device, property);
		}
	}
	return indigo_filter_update_property(client, device, property, message);
}

static indigo_result agent_delete_property(indigo_client *client, indigo_device *device, indigo_property *property, const char *message) {
	if (device == FILTER_CLIENT_CONTEXT->device) {
		if (!strcmp(property->name, CCD_EXPOSURE_PROPERTY_NAME) || *property->name == 0) {
			DEVICE_PRIVATE_DATA->has_camera = false;
		}
		ao_forget_property(device, property);
	}
	return indigo_filter_delete_property(client, device, property, message);
}

// -------------------------------------------------------------------------------- Initialization

static guider_agent_private_data *private_data = NULL;

static indigo_device *agent_device = NULL;
static indigo_client *agent_client = NULL;

indigo_result indigo_agent_guider(indigo_driver_action action, indigo_driver_info *info) {
	static indigo_device agent_device_template = INDIGO_DEVICE_INITIALIZER(
		GUIDER_AGENT_NAME,
		agent_device_attach,
		agent_enumerate_properties,
		agent_change_property_or_restore,
		NULL,
		agent_device_detach
	);

	static indigo_client agent_client_template = {
		GUIDER_AGENT_NAME, false, NULL, INDIGO_OK, INDIGO_VERSION_CURRENT, NULL,
		indigo_filter_client_attach,
		agent_define_property,
		agent_update_property,
		agent_delete_property,
		NULL,
		indigo_filter_client_detach
	};

	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

	SET_DRIVER_INFO(info, GUIDER_AGENT_NAME, __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action) {
		return INDIGO_OK;
	}

	switch(action) {
		case INDIGO_DRIVER_INIT:
			last_action = action;
			private_data = indigo_safe_malloc(sizeof(guider_agent_private_data));
			agent_device = indigo_safe_malloc_copy(sizeof(indigo_device), &agent_device_template);
			agent_device->private_data = private_data;
			indigo_attach_device(agent_device);
			agent_client = indigo_safe_malloc_copy(sizeof(indigo_client), &agent_client_template);
			agent_client->client_context = agent_device->device_context;
			indigo_attach_client(agent_client);
			break;

		case INDIGO_DRIVER_SHUTDOWN:
			last_action = action;
			if (agent_device != NULL) {
				// Workers restore camera settings through the client/cache, so join them before either is detached.
				indigo_device *device = agent_device;
				stop_process(device);
				for (int i = 0; i < MAX_ADDITIONAL_INSTANCES; i++) {
					indigo_device *additional_device = DEVICE_CONTEXT->additional_device_instances[i];
					if (additional_device != NULL) {
						stop_process(additional_device);
					}
				}
			}
			if (agent_client != NULL) {
				indigo_detach_client(agent_client);
				free(agent_client);
				agent_client = NULL;
			}
			if (agent_device != NULL) {
				indigo_detach_device(agent_device);
				free(agent_device);
				agent_device = NULL;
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
