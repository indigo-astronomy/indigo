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
// 2.0 by Peter Polakovic <peter.polakovic@cloudmakers.eu>
// 3.0 by Feliks Borzik

/** INDIGO PTP Panasonic implementation
 \file indigo_ptp_panasonic.h
 */

#ifndef indigo_ptp_panasonic_h
#define indigo_ptp_panasonic_h

#include <indigo/indigo_driver.h>

// Panasonic vendor extension (vendor extension id 0x1c), operation, event and
// property codes as documented by libgphoto2 camlibs/ptp2/ptp.h; the bodies
// sharing USB id 04da:2382 (GH5, G9, S1, S5, ...) do not list these operations
// in their device info

typedef enum {
	ptp_operation_panasonic_9401 = 0x9401,
	ptp_operation_panasonic_GetProperty = 0x9402,
	ptp_operation_panasonic_SetProperty = 0x9403,
	ptp_operation_panasonic_InitiateCapture = 0x9404,
	ptp_operation_panasonic_ListProperty = 0x9108
} ptp_operation_panasonic_code;

typedef enum {
	ptp_event_panasonic_C101 = 0xC101,
	ptp_event_panasonic_C107 = 0xC107,
	ptp_event_panasonic_ObjectAdded = 0xC108,
	ptp_event_panasonic_ObjectAddedSDRAM = 0xC109
} ptp_event_panasonic_code;

// 32-bit vendor property codes, the camera describes each setting with the
// first code and takes the new value through the "param" code
#define PANASONIC_ISO									0x02000020
#define PANASONIC_ISO_PARAM						0x02000021
#define PANASONIC_SHUTTER_SPEED				0x02000030
#define PANASONIC_SHUTTER_SPEED_PARAM	0x02000031
#define PANASONIC_APERTURE						0x02000040
#define PANASONIC_APERTURE_PARAM			0x02000041
#define PANASONIC_WHITE_BALANCE_PARAM	0x02000051
#define PANASONIC_EXPOSURE						0x02000060
#define PANASONIC_EXPOSURE_PARAM			0x02000061
#define PANASONIC_IMAGE_FORMAT				0x020000A2

// InitiateCapture parameters
#define PANASONIC_CAPTURE							0x03000011
#define PANASONIC_BULB_START					0x03000012
#define PANASONIC_BULB_END						0x03000013
#define PANASONIC_BULB_CLOSE					0x03000019

#define PANASONIC_SHUTTER_BULB				0xFFFFFFFF
#define PANASONIC_SHUTTER_LONG				0x80000000

extern char *ptp_operation_panasonic_code_label(uint16_t code);
extern char *ptp_event_panasonic_code_label(uint16_t code);
extern char *ptp_property_panasonic_code_name(uint16_t code);
extern char *ptp_property_panasonic_code_label(uint16_t code);
extern char *ptp_property_panasonic_value_code_label(indigo_device *device, uint16_t property, uint64_t code);

extern bool ptp_panasonic_initialise(indigo_device *device);
extern bool ptp_panasonic_handle_event(indigo_device *device, ptp_event_code code, uint32_t *params);
extern bool ptp_panasonic_set_property(indigo_device *device, ptp_property *property);
extern bool ptp_panasonic_exposure(indigo_device *device);
extern bool ptp_panasonic_check_dual_compression(indigo_device *device);

#endif /* indigo_ptp_panasonic_h */
