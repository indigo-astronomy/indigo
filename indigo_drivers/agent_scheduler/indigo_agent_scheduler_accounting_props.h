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

/** INDIGO Scheduler agent, the properties of the project time accounting: their requests, the dynamic AGENT_SCHEDULER_SEMESTER_<name> and AGENT_SCHEDULER_PROJECT_<id>, the views AGENT_SCHEDULER_CURRENT_SEMESTER and AGENT_SCHEDULER_PROJECTS, the pass step, the charge of the runs and the save, see SCHEDULER.md "Project time accounting"
 \file indigo_agent_scheduler_accounting_props.h
 */

#ifndef indigo_agent_scheduler_accounting_props_h
#define indigo_agent_scheduler_accounting_props_h

#include <indigo/indigo_bus.h>

#include "indigo_agent_scheduler_accounting.h"
#include "indigo_agent_scheduler_records.h"
#include "indigo_agent_scheduler_select.h"

/** The bus side of the accounting, read and written on the handler only; the property pointers and the dynamic properties are changed under the property mutex, which the enumerations and the request matching of the client threads take.
 */
typedef struct {
	scheduler_accounting model;
	indigo_property *accounting_property;
	indigo_property *current_semester_property;
	indigo_property *add_semester_property;
	indigo_property *delete_semester_property;
	indigo_property *add_project_property;
	indigo_property *delete_project_property;
	indigo_property *adjust_property;
	indigo_property *projects_property;
	// AGENT_SCHEDULER_SEMESTER_<name> and AGENT_SCHEDULER_PROJECT_<id> by slot, NULL for a free slot
	indigo_property *semester_properties[SCHEDULER_MAX_SEMESTERS];
	indigo_property *project_properties[SCHEDULER_MAX_PROJECTS];
	// the semester layout the items of the project properties follow, and the project generation AGENT_SCHEDULER_PROJECTS was defined for (0 before the first one)
	unsigned project_layout;
	unsigned projects_listed;
	// AGENT_SCHEDULER_PROJECTS is built again at the next pass
	bool projects_dirty;
	// the serial of the current semester the last pass found (0 for none) and whether a pass has judged it; the message of a change at a boundary, sent with the next update of AGENT_SCHEDULER_CURRENT_SEMESTER
	bool current_judged;
	unsigned current_serial;
	char current_message[INDIGO_VALUE_SIZE];
	// the task run in progress is charged at its end to this project and semester, taken at its start
	bool run_bound;
	char run_project[SCHEDULER_FITS_TEXT_SIZE];
	char run_semester[SCHEDULER_SEMESTER_NAME_SIZE];
	unsigned run_serial;
} scheduler_accounting_agent;

// the shared functions are internal to the agent; hidden, so a loaded driver library neither exports nor interposes them
#if defined(__GNUC__)
#pragma GCC visibility push(hidden)
#endif

/** The fixed properties and the empty tables; false when a property could not be allocated.
 */
extern bool accounting_attach(indigo_device *device);

/** Define the fixed properties at the attach, in the order generic clients show them.
 */
extern void accounting_define(indigo_device *device);

/** Delete the dynamic properties and release every accounting property.
 */
extern void accounting_detach(indigo_device *device);

/** Define copies of the accounting properties that match the selector to the client (NULL for all).
 */
extern void accounting_enumerate(indigo_device *device, indigo_client *client, indigo_property *property);

/** The accounting property a request changes, fixed or dynamic, NULL for any other property; matched by name, so a request queued for a property that was deleted or reallocated meanwhile finds the current one on the handler.
 */
extern indigo_property *accounting_target(indigo_device *device, indigo_property *property);

/** Handle a request to an accounting property; false when the target is no accounting property.
 */
extern bool accounting_request(indigo_device *device, indigo_property *target, indigo_property *request, bool config_reader);

/** Write the accounting to the configuration: the switch while it is on, one AGENT_SCHEDULER_ADD_SEMESTER per semester and one AGENT_SCHEDULER_ADD_PROJECT per project with its allocations.
 */
extern void accounting_save(indigo_device *device);

/** The pass step: the current semester at now, the change at a boundary and the balances of the semesters that ended.
 */
extern void accounting_step(indigo_device *device, time_t now);

/** AGENT_SCHEDULER_PROJECTS is built again at the next pass, after a new plan.
 */
extern void accounting_touch(indigo_device *device);

/** The values of AGENT_SCHEDULER_CURRENT_SEMESTER and, when dirty, AGENT_SCHEDULER_PROJECTS at the end of a pass, published by accounting_publish_pending().
 */
extern void accounting_publish(indigo_device *device, const scheduler_model *model, time_t now);

/** The bus publications of the accounting views pending in the publication mask.
 */
extern void accounting_publish_pending(indigo_device *device, unsigned mask);

/** A task run starts: its record gets the project as it is stored (the @project text for an unknown one) and, while the accounting is on, the run is bound to the project and the semester accounting_step() found current in this pass, in which the start was decided, also when its END has passed since.
 */
extern void accounting_run_started(indigo_device *device, scheduler_task *task, scheduler_record *run);

/** A task run ends: a SUCCEEDED run bound at its start is charged the measured seconds, to the semester it started in.
 */
extern void accounting_run_finished(indigo_device *device, scheduler_task *task, scheduler_record *run, bool success, long long measured);

/** The accounting for the selection, NULL while it is off.
 */
extern const scheduler_accounting *accounting_model(indigo_device *device);

#if defined(__GNUC__)
#pragma GCC visibility pop
#endif

#endif /* indigo_agent_scheduler_accounting_props_h */
