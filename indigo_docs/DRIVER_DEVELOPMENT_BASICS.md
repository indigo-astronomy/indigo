# Basics of INDIGO Driver Development
Revision: 13.07.2026 (draft)

Author: **Rumen G. Bogdanovski**

e-mail: *rumenastro@gmail.com*

## INDIGO Concepts

INDIGO is a platform for the communication between software entities over a software **bus**. These entities are typically either in a **device** or a **client** role, but there are special entities often referred as **agents** which are in both **device** and **client** role. A piece of code registering one or more **devices** on the **bus** is referred as the **driver**.

INDIGO is asynchronous in its nature, so to be able to communicate over the **bus**, the client and device have to register a structure containing pointers to **callback functions** which are called by the INDIGO **bus** upon specific events.

The communication between different entities attached to the **bus** is done by INDIGO **messages** which contain **property** events. Properties on the other hand contain one or more **items** of a specified type. One can think of the properties as both set of variables and routines. Set of variables as they may store values like the *width* and *height* of the CCD frame or routines like *start 1 second exposure*. Messages sent over the INDIGO **bus** are abstraction of INDI messages.

The messages sent from the **device** to a **client** may contain one of the following events:
- **definition** of a property - lets the client know that the property can be used, the message contains the property definition: name, type, list of items etc...
- **update** of property item values - lets the client know that certain property items have changed their values.
- **deletion** of a property - lets the client know that the property is removed and can not be used any more.

The messages sent from a **client** to the **device** can be:
- **request for enumeration** of available properties - client can request the definitions of one or all available properties associated with the device.
- **request for change** of property item values - client can request change of the values of one or several property items.

There are three classes of properties: mandatory, optional, and device specific. Each device class has a set of mandatory properties that should always be defined, a set of optional properties that may or may not be defined and a set of **device** specific properties which may not exist if there is no need. The list of the well known properties is available in [PROPERTIES.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/PROPERTIES.md).

Different instances of the INDIGO **bus** can be connected in a hierarchical structure, but from a **driver** or a **client** point of view it is fully transparent.

INDIGO uses XML or JSON transport protocols for message passing. The description of the INDIGO protocols used for communication is available in [PROTOCOLS.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/PROTOCOLS.md).

## Basics of INDIGO API

A basic common API shared by both **driver** and **client** roles is defined in [indigo_bus.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_bus.h). The most important structures are:
- *indigo_item* - definition of property item container
- *indigo_property* - definition of property container
- *indigo_device* - definition of a logical device made available by *driver* containing both driver private data and pointers to callback functions
- *indigo_client* - definition of a client containing both client private data and pointers to callback functions

The **bus** instance should be initialized and started by *indigo_start()* call and stopped by *indigo_stop()* call.
A **device** should be attached to the **bus** by calling *indigo_attach_device()* and detached with *indigo_detach_device()* call.

There are four functions that can be used by the **device** to send messages to the **client**:
- *indigo_define_property()* - defines a new property
- *indigo_update_property()* - one or more item values of the property are changed
- *indigo_delete_property()* - property is not needed any more and shall not be used
- *indigo_send_message()*  - broadcast a human readable text message

Calls *indigo_define_property()*, *indigo_update_property()* and *indigo_delete_property()* can also send an optional human readable text message associated with the event. A common use for this message is in case of failure. For example, if the client request fails, the driver must set the property state to indicate error (ALERT state) and optionally can send the reason for the failure as a text message along with the update.

Properties and items within the driver are defined with a group of functions:
- *indigo_init_XXX_property()*
- *indigo_init_XXX_item()*

and released with:
- *indigo_release_property()*

For structure definitions and function prototypes please refer to [indigo_bus.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_bus.h) and [indigo_driver.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_driver.h).

## The INDIGO 3.0 (indigo3) API

INDIGO 3.0 raised the API version to **3.0** and introduced several framework wide changes that a driver author should be aware of. The API stays backward source compatible with the vast majority of INDIGO 2.0 drivers - existing drivers keep building and working - but new drivers should be written against the 3.0 additions described below. The most important ones are:

- **Unified (portable) I/O layer** - a single, platform independent I/O abstraction ([indigo_uni_io.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_uni_io.h)) that replaces the direct use of platform specific socket, serial and file calls. It is what makes the same driver source build and run on Linux, macOS **and Windows**. See [Communication with the Hardware](#communication-with-the-hardware).
- **Per device asynchronous handler queues with priorities** - instead of handling every property change on the bus thread (or spawning ad-hoc threads), each device owns a serialized task queue on which change handlers, finalizers and polling callbacks run in the background. Tasks can be scheduled with a priority so that time critical operations (guiding, abort) overtake ordinary ones. See [Timers, Handler Queues and Prolonged Operations](#timers-handler-queues-and-prolonged-operations).
- **State in `indigo_send_message()`** - a broadcast message can now carry a state. `indigo_send_message()` takes an extra property argument to which one of the predefined properties *IDLE_PROPERTY*, *OK_PROPERTY*, *BUSY_PROPERTY* or *ALERT_PROPERTY* is passed, and its state is attached to the message so a stand-alone message can convey a state (e.g. an error) to the client. (Property definitions and updates have always carried both state and message; this adds a state to `indigo_send_message()` too.)
- **Driver code generator** - most base drivers are now produced by a code generator from a compact device description. The generator emits exactly the 3.0 style code shown in this document (uni I/O + handler queues). Migration is documented in [DRIVER_GENERATOR_MIGRATION.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/DRIVER_GENERATOR_MIGRATION.md). Understanding the API in this chapter is a prerequisite for understanding the generated code.

Two convenience macros used pervasively by 3.0 style drivers are worth introducing early, they are defined in [indigo_bus.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_bus.h):

- *INDIGO_UPDATE_PROPERTY_STATE(property, state, message, ...)* - set the property state and notify the clients in one step (optionally with a `printf` style message).
- *INDIGO_COPY_VALUES_PROCESS_CHANGE(property, handler)* - the canonical body of a **change property** branch: it copies the requested values into the property, sets it to <span style="color:orange">**BUSY**</span>, notifies the clients and schedules *handler* on the device queue - but only if the property is not already <span style="color:orange">**BUSY**</span> (which protects against overlapping requests). A `..._ANYTIME` variant omits the busy guard and `..._SYNC_CHANGE`/`..._TARGETS_...` variants run the handler synchronously or copy targets instead of values.

## Properties

Standard property names are defined in [indigo_names.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_names.h)

### Property States, Types and Permissions

Properties can be in one of the four states:
- *INDIGO_IDLE_STATE* - the values may not be initialized
- *INDIGO_OK_STATE* - the property item values are valid and it is safe to read or set them
- *INDIGO_BUSY_STATE* - the values are not reliable, some operation is in progress (like exposure is in progress)
- *INDIGO_ALERT_STATE* - the values are not reliable, some operation has failed or the values set are not valid

Each property has predefined type which is one of the following:
- *INDIGO_TEXT_VECTOR* - strings of limited width
- *INDIGO_NUMBER_VECTOR* - floating point numbers with defined min and max values and increment
- *INDIGO_SWITCH_VECTOR* - logical values representing “on” and “off” state, there are several behavior rules for this type: *INDIGO_ONE_OF_MANY_RULE* (only one switch can be "on" at a time), *INDIGO_AT_MOST_ONE_RULE* (none or one switch can be "on" at a time) and *INDIGO_ANY_OF_MANY_RULE* (independent checkbox group)
- *INDIGO_LIGHT_VECTOR* - status values with four possible values *INDIGO_IDLE_STATE*, *INDIGO_OK_STATE*, *INDIGO_BUSY_STATE* and *INDIGO_ALERT_STATE*
- *INDIGO_BLOB_VECTOR* - binary data of any type and any length usually image data

Properties have permissions assigned to them:
- *INDIGO_RO_PERM* - Read only permission, which means that the client can not modify their item values
- *INDIGO_RW_PERM* - Read and write permission, client can read the value and can change it
- *INDIGO_WO_PERM* - Write only permission, client can change it but can not read its value (can be used for passwords)

The properties have a *hidden* flag, if set to *true* the property will not be enumerated, This is useful for non mandatory standard properties which are defined in the base device class but not applicable for some specific device. There are many examples for this in the INDIGO driver base.

### Property Life Cycle

In general the life cycle of a property is:
1. *indigo_init_XXX_property()*, *indigo_init_XXX_item()* ... *indigo_init_XXX_item()* - allocate resources and initialize the property
2. *indigo_define_property()* - notify clients of a new property
3. *indigo_update_property()* - notify clients of a value change or the state is changed etc.
4. *indigo_delete_property()* - notify clients that the property can not be used any more
5. *indigo_release_property()* - release the driver resources used by the propriety

### State Descriptions and State Transitions

As mentioned above properties can be in one of the 4 states: <span style="color:grey">**IDLE**</span>, <span style="color:green">**OK**</span>, <span style="color:orange">**BUSY**</span> and <span style="color:red">**ALERT**</span>.

State <span style="color:grey">**IDLE**</span> is rarely used, it is intended for properties that are not always applicable. For example some focusers have temperature sensor that can be plugged and unplugged while device is connected. If the sensor is plugged and gives readings the property showing the temperature must be <span style="color:green">**OK**</span>, and if the the sensor is unplugged it must be in <span style="color:grey">**IDLE**</span> state.
In this state the property data is not reliable.

State <span style="color:green">**OK**</span> is used when the property is in established stable state without any errors. For example image is retrieved from the camera and can be read by the client. <span style="color:green">**OK**</span> state is the only state when the property data is valid.

State <span style="color:orange">**BUSY**</span> is used for lengthy operations still in progress. For example if the exposure is in progress, the image data property must be <span style="color:orange">**BUSY**</span>. In this state the property data can be valid but it is transient. Good example for this is a mount slewing to coordinates. The property will contain the current position but it is not final.

State <span style="color:red">**ALERT**</span> indicates an error. For example image download from the camera failed. In this state the property data must be considered garbage.

Pretty much all possible state transitions are permitted in INDIGO but the normal and most common state transition is:

- <span style="color:green">**OK**</span> -> <span style="color:orange">**BUSY**</span> -> <span style="color:green">**OK**</span>

If the operation is instant, <span style="color:orange">**BUSY**</span> state can be skipped for example setting a variable:

- <span style="color:green">**OK**</span> -> <span style="color:green">**OK**</span>

However in case of error the state transition can be:

- <span style="color:green">**OK**</span> -> <span style="color:orange">**BUSY**</span> -> <span style="color:red">**ALERT**</span>

And respectively for instant operations:

- <span style="color:green">**OK**</span> -> <span style="color:red">**ALERT**</span>

In case of error recovery the following state transitions are allowed:
- <span style="color:red">**ALERT**</span> -> <span style="color:orange">**BUSY**</span> -> <span style="color:green">**OK**</span>
- <span style="color:red">**ALERT**</span> -> <span style="color:green">**OK**</span>

If the error is persistent on update retry the state transtions can be:
- <span style="color:red">**ALERT**</span> -> <span style="color:orange">**BUSY**</span> -> <span style="color:red">**ALERT**</span>
- <span style="color:red">**ALERT**</span> -> <span style="color:red">**ALERT**</span>

In case of a persistent error on update retry <span style="color:red">**ALERT**</span> -> <span style="color:green">**OK**</span> -> <span style="color:red">**ALERT**</span> is **NOT** permitted!

It is **MANDATORY** to use the property states as intended. The states are used by the client software to determine errors, and when the data in the property is valid. Using property states improperly will result in erratic behavior of the client, like reading wrong data etc.

### Item Value vs Item Target
The items of the numeric INDIGO properties have several fields like *min*, *max* etc. However the most used by the driver are *target* and *value*. If a client requests change of some property item, the requested value should be stored in the *target* filed on the drivers end, and the *value* should be set to the current value (as read from the device). For example if the client requests CCD to be cooled to -20<sup>0</sup>C and the current CCD temperature is +10<sup>0</sup>C the update to the client must have *target* set to -20<sup>0</sup>C and *value* set to +10<sup>0</sup>C. On the other hand when a property update is received from the client both *value* and *target* are set to the requested value. So in general the driver does not need to update the *target*, but only the *value*. Comparing *target* and *value* can be used to determine if the operation is complete, as shown in the Atik filter wheel driver:
```C
/* get the current filter */
libatik_wheel_query(
	PRIVATE_DATA->handle,
	&PRIVATE_DATA->slot_count,
	&PRIVATE_DATA->current_slot
);

/* assign current value to the item value */
WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->current_slot;

/* if target == value => requested filter is set and
   we change property state to OK
*/
if (WHEEL_SLOT_ITEM->number.value == WHEEL_SLOT_ITEM->number.target) {
	WHEEL_SLOT_PROPERTY->state = INDIGO_OK_STATE;
}
...
/* no matter if we are done or not we let the clients know what is \
   going on with the request.
*/
indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
```

#### Switch Item Target
Switch items have an internal *sw.target* as well, but unlike the numeric target it is never sent to the clients: they see exactly what they saw before, the requested value during <span style="color:orange">**BUSY**</span> and the device state afterwards. `indigo_property_copy_values()` writes the target together with the value (including the reset of the other items of a one-of-many property), `indigo_set_switch()` writes only the value.

The target solves one race. A status poll on the device queue checks that the property is not <span style="color:orange">**BUSY**</span> and then writes the device state into the items, while a client request is copied on the bus thread. A request copied between that check and that write is overwritten, and a handler that reads *sw.value* then sends the device the poll's state instead of the request. A handler of a property that a poll writes therefore reads the request with `indigo_get_switch_target()`, calls `indigo_apply_switch_targets()` when the device accepted it, and on failure sets the values to the state the device reports before publishing <span style="color:red">**ALERT**</span>:

```C
bool on = indigo_get_switch_target(MOUNT_TRACKING_PROPERTY, MOUNT_TRACKING_ON_ITEM_NAME);
if (set_tracking(device, on)) {
	indigo_apply_switch_targets(MOUNT_TRACKING_PROPERTY);
} else {
	indigo_set_switch(MOUNT_TRACKING_PROPERTY, PRIVATE_DATA->tracking ? MOUNT_TRACKING_ON_ITEM : MOUNT_TRACKING_OFF_ITEM, true);
	MOUNT_TRACKING_PROPERTY->state = INDIGO_ALERT_STATE;
}
```

The poll keeps its <span style="color:orange">**BUSY**</span> check. Only requests guarded by <span style="color:orange">**BUSY**</span> (`INDIGO_COPY_VALUES_PROCESS_CHANGE`) may rely on the target: a request accepted while <span style="color:orange">**BUSY**</span> (the `_ANYTIME` variants) may overwrite the targets while the handler reads them. Selector properties that an action reads right after them on the bus thread (for example `MOUNT_ON_COORDINATES_SET`) stay synchronous and do not need the target. `MOUNT_ON_COORDINATES_SET` cannot change while `MOUNT_EQUATORIAL_COORDINATES` is <span style="color:orange">**BUSY**</span> (`indigo_mount_change_property()` refuses the change), so the queued coordinates handler and its finalizer read the mode selected when the request was admitted, provided the coordinates stay <span style="color:orange">**BUSY**</span> from the admission of the request until the handler has read the mode for the last time. Text items have no target.

## Types of INDIGO Drivers

There are three types of INDIGO drivers. The build system of INDIGO automatically produces the three of them:
- **dynamic driver** - driver that can be loaded and unloaded at any given time
- **static driver** - this driver can be statically linked in the application it can not be unloaded or loaded however they can be enabled and disabled on the fly.
- **executable driver** - these are standard executable programs that communicate over pipes (*stdin* and *stdout*), **legacy** INDI style drivers that can be loaded on startup and they are supported only for INDI compatibility.

The **dynamic drivers** and the **static drivers** are orders of magnitude more effective, as they use shared memory for communication compared to **executable drivers** which use pipes. Therefore they should always be preferred.

In INDIGO the drivers can be used remotely using the INDIGO server or the **clients** can load them locally which makes the communication even faster sacrificing the network capability. However this is not exactly correct as the **client** can also act as a **server** for the locally connected devices and some remote **client** can also use these devices.

## Anatomy of the INDIGO Driver
### Driver Entry Point
Like every software program the INDIGO drivers have and entry point. As **executable drivers** are standalone programs their entry point is *int main()*, but this is not the case with **dynamic drivers** and **static drivers**. They need to have a function called with the name of the driver for example if the driver is a CCD driver by convention the driver name should start with **indigo_ccd_** flowed by the model or the vendor name or abbreviation for example **indigo_ccd_atik** - the driver for Atik cameras has an entry point *indigo_ccd_atik()* or **indigo_ccd_asi** - the driver for ZWO ASI cameras has an entry point *indigo_ccd_asi()*. The prototype of the driver entry point is:

```C
indigo_result indigo_XXX_YYY(indigo_driver_action action,
	indigo_driver_info *info);
```

It accepts 2 parameters *action* which can be *INDIGO_DRIVER_INIT*, *INDIGO_DRIVER_SHUTDOWN* or *INDIGO_DRIVER_INFO*. The framework calls this function with those parameters at driver loading, unloading and when only driver info is requested. it is a good idea to populate *indigo_driver_info* sructure at every call. Here is an example code how this function may look like for the Atik filter wheel driver(**indigo_wheel_atik**):

```C
indigo_result indigo_wheel_atik(indigo_driver_action action,
	indigo_driver_info *info) {
	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

	SET_DRIVER_INFO(
		info,
		"Atik Filter Wheel",
		__FUNCTION__,
		DRIVER_VERSION,
		false,
		last_action
	);

	if (action == last_action)
		return INDIGO_OK;

	switch (action) {
	case INDIGO_DRIVER_INIT:
		last_action = action;

		/* Initialize the exported devices here with indigo_attach_device(),
		   if the driver does not support hot-plug or register hot-plug
		   callback which will be called when device is connected.
		*/

		break;

	case INDIGO_DRIVER_SHUTDOWN:
		last_action = action;

		/* Detach devices if hot-plug is not supported with
		   indigo_detach_device() or deregister the hot-plug callback
		   in case hot-plug is supported and release all driver resources.
		*/

		break;

	case INDIGO_DRIVER_INFO:
		/* info is already initialized at the beginning */
		break;
	}

	return INDIGO_OK;
}
```
One of the few synchronous parts of INDIGO are the driver entry points. They are executed synchronously and if they block or take too long to return, this will block or slowdown the entire INDIGO **bus**. For that reason the driver entry point functions must return immediately. If a prolonged operation should be performed, it must be started in a background thread or process. The easiest way to achieve this is via *indigo_async()* call.

The main function for the **executable driver** is pretty much a boiler plate code that connects to the INDIGO **bus** and calls the driver entry point with *INDIGO_DRIVER_INIT* and when done it calls it again with *INDIGO_DRIVER_SHUTDOWN*:

```C
int main(int argc, const char * argv[]) {
	indigo_main_argc = argc;
	indigo_main_argv = argv;
	indigo_client *protocol_adapter = indigo_xml_device_adapter(indigo_stdin_handle, indigo_stdout_handle);
	indigo_start();
	indigo_wheel_atik(INDIGO_DRIVER_INIT, NULL);
	indigo_attach_client(protocol_adapter);
	indigo_xml_parse(NULL, protocol_adapter);
	indigo_wheel_atik(INDIGO_DRIVER_SHUTDOWN, NULL);
	indigo_stop();
	return 0;
}
```

### Device Initialization and Attaching

As mentioned above the devices that the driver will handle should be initialized and attached to the INDIGO **bus**. As indigo is asynchronous the device should register several callbacks to handle several events:
- **device attach** - device is attached to the bus
- **enumerate properties** - client requests enumerate (define) properties
- **change property** - client requests property change
- **enable BLOB** - client requests enableBLOB mode change (BLOBs are explained in [CLIENT_DEVELOPMENT_BASICS.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/CLIENT_DEVELOPMENT_BASICS.md))
- **device detach** - device is detached from the bus

For each of these events a callback should be registered and if ignored the callback shall be set to *NULL*, however there are predefined callbacks for each device class that can be used if the driver does not need to handle this event. Also if the device does not need to handle some event it can be left to the base class handler. It is important to note that if the device registers its own callback it should call the base class callback for all not handled cases.
The following example illustrates this:

```C
static indigo_result atik_wheel_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_wheel_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return indigo_wheel_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

static indigo_result atik_wheel_change_property(indigo_device *device,
	indigo_client *client, indigo_property *property) {

	assert(device != NULL);
	assert(DEVICE_CONTEXT != NULL);
	assert(property != NULL);
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		// ---------------------------------------------------------- CONNECTION
		indigo_property_copy_values(CONNECTION_PROPERTY, property, false);
		if (CONNECTION_CONNECTED_ITEM->sw.value) {

			... // connect device here

			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
		} else {
			// disconnect device here
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
		}
		// do not return here, let the baseclass callback do its job...
	} else if (indigo_property_match_changeable(WHEEL_SLOT_PROPERTY, property)) {
		// ---------------------------------------------------------- WHEEL_SLOT
		indigo_property_copy_values(WHEEL_SLOT_PROPERTY, property, false);

		... // change wheel slot here

		// notify the clients about the property update
		indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
		// we fully handled the situation so we can return
		return INDIGO_OK;
		// ---------------------------------------------------------------------
	}
	// let the base calss do its job
	return indigo_wheel_change_property(device, client, property);
}

static indigo_result atik_wheel_detach(indigo_device *device) {
	assert(device != NULL);
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_wheel_detach(device);
}
```

In the example above we handle only  **device attach**, **change property** and **device detach**. Since we do not have any custom properties, we will rely on the base class handler for the property enumeration; we also do not have any BLOBs so we will ignore them.
We need to provide our callbacks in the *indigo_device* structure. There is an initializer macro, where we also provide the device name:

```C
static indigo_device wheel_template = INDIGO_DEVICE_INITIALIZER(
	"ATIK Filter Wheel",
	atik_wheel_attach,
	indigo_wheel_enumerate_properties,
	atik_wheel_change_property,
	NULL,
	atik_wheel_detach
);
```

Now as we have everything set up we need to attach our device. Here is an example code to do this:

```C
device = malloc(sizeof(indigo_device));
assert(device != NULL);
memcpy(device, &wheel_template, sizeof(indigo_device));

... /* if the driver has private data here
       device->private_data should be initialized too
    */
indigo_attach_device(device);
```

And once we are done with the device we need release all the resources:

```C
indigo_detach_device(device);
... /* release private data if any with free(device->private_data); */
free(device);
device = NULL;
```

Attaching and detaching of the devices can be done either in the driver entry point for not hot-plug devices or in the hot-plug callback for hot-plug devices.
There are many examples for that in the available INDIGO drivers.

Please note, function *indigo_property_match()* is used to match properties against the requests. This function will match read only (RO), read/write (RW) and write only (WO) properties. However if the property changes its permissions, like in the case when two cameras are handled by the same driver and one has temperature control and second has only temperature sensor for the second camera CCD_TEMPERATURE property should be RO and for the first RW. It is driver's responsibility to enforce property permissions and for that case INDIGO 2.0-136 provides a second function that matches properties if they are not RO - *indigo_property_match_changeable()*. Since INDIGO 2.0-180 there is also *indigo_property_match_writable()* which matches only writable properties changed since INDIGO 2.0-179 to *indigo_property_match_changeable()* which matches defined and writable properties.

There is one important note, in order to use the property macros like *CONNECTION_PROPERTY*, *WHEEL_SLOT_PROPERTY* or items like *CONNECTION_CONNECTED_ITEM* the parameter names of the callbacks must be *device*, *client* and *property*. These macros are defined in the header files of the base classes for convenience.

In case your device needs custom properties there are many device drivers that use such. A good and simple example for this is [indigo_aux_rts](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/aux_rts) driver.

### Timers, Handler Queues and Prolonged Operations

Timers in INDIGO are managed with several calls:

- *indigo_set_timer()* - schedule callback to be called after a certain amount of time. The callback will be executed in a separate thread (prototype changed in INDIGO 2.0-122).
- *indigo_reschedule_timer()* - reschedule already scheduled timer, can be used for recurring operations.
- *indigo_cancel_timer()* - request cancellation of a scheduled timer and return. It returns true if a pending timer was prevented from running and false if the timer was already running or the reference did not identify a live timer.
- *indigo_cancel_timer_sync()* - request cancellation of a scheduled timer and wait until it is safe to release resources used by the callback (introduced in INDIGO 2.0-122). It returns true when a live timer was canceled or waited for, and false when the reference did not identify a live timer.

If a non-NULL timer reference is passed to *indigo_set_timer()*, the pointed-to value must be NULL. Passing a reference that already contains a live timer handle fails instead of waiting for the old timer to complete.

The timer callback should be a void function that accepts pointer to *indigo_device*. The following function illustrates how to poll the Atik filter wheel until the desired filter is set:

```C
static void wheel_timer_callback(indigo_device *device) {
	libatik_wheel_query(
		PRIVATE_DATA->handle,
		&PRIVATE_DATA->slot_count,
		&PRIVATE_DATA->current_slot
	);

	WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->current_slot;
	if (WHEEL_SLOT_ITEM->number.value == WHEEL_SLOT_ITEM->number.target) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		indigo_set_timer(device, 0.5, wheel_timer_callback, NULL);
	}
	indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
}
```

When the filter change request is sent, the timer can be scheduled to fire after 0.5 seconds by calling *indigo_set_timer()* and start polling:

```C
indigo_set_timer(device, 0.5, wheel_timer_callback, NULL);
```

However there is a better way to use timers that gives more flexibility (like rescheduling and canceling the timer). Preserving the timer object gives this flexibility:

```C
indigo_timer *wheel_timer;
...
	indigo_set_timer(device, 0.5, wheel_timer_callback, &wheel_timer);
```

Using the timer object the above callback can be rewritten by using *indigo_reschedule_timer()*:

```C
static void wheel_timer_callback(indigo_device *device) {
	libatik_wheel_query(
		PRIVATE_DATA->handle,
		&PRIVATE_DATA->slot_count,
		&PRIVATE_DATA->current_slot
	);

	WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->current_slot;
	if (WHEEL_SLOT_ITEM->number.value == WHEEL_SLOT_ITEM->number.target) {
		WHEEL_SLOT_PROPERTY->state = INDIGO_OK_STATE;
	} else {
		indigo_reschedule_timer(device, 0.5, &wheel_timer);
	}
	indigo_update_property(device, WHEEL_SLOT_PROPERTY, NULL);
}
```

And finally the scheduled timer can be canceled by calling:

```C
indigo_cancel_timer(device, &wheel_timer);
```

Rather than using a global timer objects, as shown above, it is a good idea to store them in the device private data. Good example for this is [indigo_wheel_asi.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/wheel_asi/indigo_wheel_asi.c).

As of INDIGO 2.0-122 new call is introduced -  *indigo_cancel_timer_sync()*. This call is useful in an event of device disconnect and device detach to prevent releasing of the device resources before the timer is canceled. The call is safe when invoked from the timer's own callback; in that case it cancels any future reschedule of the same timer but does not wait for the current callback to return. It can still block when called from another thread while the timer callback is running, so drivers should continue to handle disconnect and other prolonged property changes asynchronously with *indigo_async()*, *indigo_handle_property_async()* or *indigo_set_timer()* (with 0 time delay). There are examples of this in almost every driver.

Blocking or prolonged operations executed in the driver main thread may block the whole INDIGO framework. Because of this they should be executed asynchronously in a separate thread. Asynchronous operations can be executed with:

- *indigo_async()* - execute a function asynchronously in a separate thread.
- *indigo_handle_property_async()* - utility function that provides a convenient way to execute prolonged or blocking property change operations in a separate thread. The callback function accepts the same parameters as the driver's **change property** callback.

#### Asynchronous Handler Queues (INDIGO 3.0)

Spawning a fresh thread (with *indigo_async()*) for every property change works, but it has two drawbacks: threads for the same device may run concurrently and step on each other's hardware access, and there is no ordering or prioritization between requests. INDIGO 3.0 solves this with a **per device handler queue**. Every *indigo_device* owns a serialized queue (the *device->queue* field) served by a single worker thread. Handlers scheduled on that queue run **one at a time, in the background**, in the order they were submitted - so a driver no longer needs its own mutex to serialize hardware access between change handlers, and the bus thread is never blocked.

Handlers are scheduled with the *indigo_execute_handler()* family declared in [indigo_driver.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_driver.h). A handler is an ordinary *indigo_timer_callback* - a `void` function taking an *indigo_device \**:

- *indigo_execute_handler()* - run the handler on the device queue as soon as the worker is free (ASAP).
- *indigo_execute_handler_with_data()* - same, passing an arbitrary `void *` payload to the handler.
- *indigo_execute_handler_in()* - run the handler after a delay (in seconds). This is the idiomatic way to poll: a handler reschedules itself with a small delay until the operation completes.
- *indigo_execute_handler_with_data_in()* - delayed variant carrying a data payload.
- *indigo_cancel_pending_handlers()* - drop all not yet started tasks queued for the device (typically called on disconnect).
- *indigo_cancel_pending_handler()* - drop only the pending tasks bound to a specific handler function.

A typical 3.0 style **change property** callback does no hardware work itself. It validates and copies the request, flips the property to <span style="color:orange">**BUSY**</span>, and defers the actual work to a handler running on the queue. The *INDIGO_COPY_VALUES_PROCESS_CHANGE()* macro introduced earlier encapsulates exactly this pattern:

```C
static void wheel_slot_handler(indigo_device *device) {
	WHEEL_SLOT_PROPERTY->state = INDIGO_BUSY_STATE;
	int slot = (int)WHEEL_SLOT_ITEM->number.target;
	if (slot == PRIVATE_DATA->slot) {
		INDIGO_UPDATE_PROPERTY_STATE(WHEEL_SLOT_PROPERTY, INDIGO_OK_STATE, NULL);
	} else {
		/* talk to the hardware here - we are on the device queue,
		   so this cannot race with any other handler for this device */
		if (move_to_slot(device, slot)) {
			/* poll for completion by rescheduling on the queue after 0.5 s */
			indigo_execute_handler_in(device, 0.5, wheel_move_finalizer);
		} else {
			INDIGO_UPDATE_PROPERTY_STATE(WHEEL_SLOT_PROPERTY, INDIGO_ALERT_STATE, NULL);
		}
	}
}

static indigo_result wheel_change_property(indigo_device *device,
	indigo_client *client, indigo_property *property) {
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		if (!indigo_ignore_connection_change(device, property)) {
			indigo_property_copy_values(CONNECTION_PROPERTY, property, false);
			INDIGO_UPDATE_PROPERTY_STATE(CONNECTION_PROPERTY, INDIGO_BUSY_STATE, NULL);
			indigo_execute_handler(device, wheel_connection_handler);
		}
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(WHEEL_SLOT_PROPERTY, property)) {
		/* copy values, set BUSY, notify clients and queue wheel_slot_handler */
		INDIGO_COPY_VALUES_PROCESS_CHANGE(WHEEL_SLOT_PROPERTY, wheel_slot_handler);
		return INDIGO_OK;
	}
	return indigo_wheel_change_property(device, client, property);
}
```

This is the recommended pattern for all new drivers and is exactly what the driver code generator emits. Because everything for one device runs on a single queue, the connection handler can safely call *indigo_cancel_pending_handlers()* on disconnect to discard any still queued polling before it closes the hardware.

#### Shared background work

`indigo_execute_background_handler_in(device, delay, callback)` schedules short, non-I/O work on the shared framework background queue. It returns false when the queue is unavailable. The queue is defined in `indigo_bus.c` and created/destroyed by `indigo_start()`/`indigo_stop()`. Tasks retain their original logical device and do not acquire the device/master mutex. Callbacks must not block or perform hardware I/O: one slow callback delays every user of this queue. Use the ordinary device queue for hardware work.

Call `indigo_cancel_background_handler(device, callback)` after stopping a recurring producer; pass NULL to cancel all background callbacks for the device. Cancellation waits for matching running work except when invoked by that worker itself. Derived detach handlers must cancel before freeing callback-owned resources. Base detach also cancels remaining background tasks before freeing the base context. Submit only while the bus is running and the device/callback resources remain valid.

CCD countdown uses this queue without additional mutexes or device locks. It keeps the existing exposure property updates and suspend/resume model, calculates elapsed time with `indigo_monotonic_time()`, and terminates at zero even if its callback arrives after the deadline. A driver-supplied zero also terminates countdown. Countdown never changes the exposure state to OK; readout completion remains the driver's responsibility.

#### Handler Priorities

Because the queue is serialized, an ordinary long running task would delay everything queued after it. That is unacceptable for operations that are time critical - a guiding pulse must fire on time, an **abort** must be honored immediately even while a slew handler is queued. INDIGO 3.0 therefore lets a task be submitted with a **priority**: higher priority tasks are pulled from the queue ahead of lower priority ones. The predefined levels are defined in [indigo_timer.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_timer.h):

| Constant | Value | Intended use |
|---|---|---|
| *INDIGO_TASK_PRIORITY_NORMAL* | 0 | ordinary property changes (the default used by *indigo_execute_handler()*) |
| *INDIGO_TASK_PRIORITY_HIGH* | 5 | tasks that should overtake ordinary work |
| *INDIGO_TASK_PRIORITY_TIME* | 10 | time critical tasks, e.g. guiding pulses |
| *INDIGO_TASK_PRIORITY_URGENT* | 20 | urgent tasks, more urgent than time critical, e.g. abort/stop |

The priority aware variants take the priority as their second argument:

- *indigo_execute_priority_handler()* - run ASAP with the given priority.
- *indigo_execute_priority_handler_with_data()* - same, with a data payload.
- *indigo_execute_priority_handler_in()* - run after a delay with the given priority.
- *indigo_execute_priority_handler_with_data_in()* - delayed variant with a data payload.

Note that a numeric priority may be passed directly. For example the guider on a mount uses an urgent priority so that a pulse guide command and its "stop after N milliseconds" finalizer are never delayed by a queued slew or a property poll:

```C
/* abort must jump the queue ahead of any pending slew handler */
indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, mount_abort_callback);
...
/* start the pulse now, and schedule its stop exactly after `north` ms,
   both at urgent priority so guiding stays accurate */
indigo_execute_priority_handler(device, INDIGO_TASK_PRIORITY_URGENT, guider_guide_dec_callback);
indigo_execute_priority_handler_in(device, INDIGO_TASK_PRIORITY_URGENT,
	((double)north) / 1000.0, guider_guide_dec_finish_callback);
```

A driver that needs a queue outside of the standard device queue (for example an auxiliary control channel) can create and manage one directly with *indigo_queue_create()*, *indigo_queue_add()* / *indigo_queue_add_with_data()*, *indigo_queue_remove()*, *indigo_queue_drain()* and *indigo_queue_delete()*, all declared in [indigo_timer.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_timer.h). Most drivers never need this - the device queue reached through the *indigo_execute_handler()* family is sufficient.

After stopping task producers (for example by deregistering USB hot-plug), call `indigo_queue_drain(queue)` to wait synchronously until both pending and running tasks finish. Delayed tasks retain their deadlines, and callback-enqueued follow-up work is included. Stop recurring polling first; do not hold a task mutex or delete the queue concurrently. Calling from the queue's own worker returns `false` instead of deadlocking. Draining leaves the queue usable; `indigo_queue_delete()` cancels pending tasks and destroys it.

Generated hot-plug drivers use this shutdown sequence for libusb, SDK and HID: verify that devices are disconnected under the driver task mutex; on success stop SDK discovery retries, deregister hot-plug, cancel pending retries, drain the queue without holding the task mutex, and only then detach devices and delete the queue. A rejected shutdown leaves hot-plug and discovery active.


### Configuration completion and filter readiness

The base `CONFIG.LOAD` handler parses the selected configuration and applies its saved property requests in order. CONFIG stays BUSY until these requests complete. A property handler must publish BUSY when accepting asynchronous work and publish its final OK or ALERT only when the operation is finished, including any delayed finalizer. This contract applies equally to `indigo_set_timer()` handlers and handler queues. An unrelated periodic update must not falsely report OK while the requested operation is still pending. A queue-tail callback alone cannot establish completion because an earlier handler may have scheduled a later finalizer.

A driver that rewrites its whole configuration file whenever one of its settings changes, as the Mount, Imager, Guider, Alpaca, Configuration, Scripting and Scheduler agents do, must not save the settings a configuration load replays, which arrive from the `CONFIG_READER` client, also not from work it defers to a handler or timer for such a request. The load replays the saved files property by property, the `.common` file first, so such a save writes a partly restored state, and the settings of an older `.common` file, over the configuration file being loaded. Saves requested by other clients while the load runs are written as usual and leave CONFIG BUSY until the load ends, as in the Mount, Imager, Guider, Alpaca, Configuration and Scripting agents, or are deferred until the load ends, as in the Scheduler Agent. Such a driver also enables the LOAD and REMOVE items of CONFIG after its first successful save, as the base `CONFIG.SAVE` handler does, otherwise a later `CONFIG.LOAD` of the same session ignores the new file.

The configuration observer waits only for properties requested by that restore. It does not wait for unrelated BUSY properties. Missing, hidden or read-only saved properties are skipped; a requested operation's ALERT, deletion, device disconnection or restore timeout fails CONFIG. The synchronous `indigo_load_properties()` helper used by existing driver initialization code still dispatches requests without waiting; a driver must finish its connection initialization before reporting CONNECTION/OK. The restore waits for each requested property to be answered and leave BUSY, checking every 1 ms (`CONFIG_RESTORE_POLL_INTERVAL`); a property the driver does not answer within the 5 s acknowledgement timeout (`CONFIG_RESTORE_ACK_TIMEOUT`) is skipped, the restore continues with the next one, and CONFIG ends in ALERT naming it.

The shared filter keeps a device selection BUSY until connection, configuration restore and final enumeration finish. Device-specific enumerators must emit their definitions before calling the base enumerator, which emits CONNECTION last. The filter then exposes the completed cache and signals selection/OK. Agents can safely apply their initial device policy at that point. A remote server must also implement the completion-aware CONFIG handler; a server that acknowledges only parsing does not provide the same guarantee.

### Communication with the Hardware

Most of the devices use USB connection, for communicating with them the standard libusb library is used. Lubusb is well documented and will not be covered in this document.

Other devices use serial communication over RS-232 port or over TCP or UDP network protocols. Since INDIGO 3.0 all of these are handled through the **Unified I/O** layer defined in [indigo_uni_io.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_uni_io.h). This layer abstracts serial ports, TCP and UDP sockets, plain files and even HID devices behind a single opaque handle, so that the very same driver source compiles and runs unchanged on Linux, macOS and Windows. New drivers should always use the uni I/O functions rather than raw POSIX/Winsock calls.

> The older *indigo_io.h* functions (*indigo_open_serial()*, *indigo_open_tcp()*, *indigo_read()*, *indigo_write()* ...) still exist for source compatibility, but they are not portable to Windows and should not be used in new code. The uni I/O functions are their portable replacements.

#### The uni I/O handle

Every open connection is represented by an *indigo_uni_handle \** (an opaque pointer), not a raw file descriptor. It internally knows whether it wraps a file, serial port, TCP socket, UDP socket or HID device, and it carries its own logging level and last error. Instead of the traditional integer handle, a driver typically stores this pointer in its private data:

```C
typedef struct {
	indigo_uni_handle *handle;
	...
} device_private_data;
```

When opening a handle you pass a **log level** (one of *INDIGO_LOG_ERROR*, *INDIGO_LOG_INFO*, *INDIGO_LOG_DEBUG*, ...) which controls how the traffic on that handle is logged. For devices that exchange binary (non text) data, OR the level with the *BINARY_LOG* flag so that the log is rendered as a hex dump instead of text.

Serial open functions request exclusive access to the port. Windows opens with sharing disabled; Linux and macOS set the terminal's exclusive mode with `TIOCEXCL`. On Linux, a process with `CAP_SYS_ADMIN` can bypass terminal exclusive mode.

The error-reporting variants *indigo_uni_open_serial2()*, *indigo_uni_open_serial_with_speed2()* and *indigo_uni_open_serial_with_config2()* take an additional optional `const char **error_message` argument. It receives `NULL` on success or a pointer to a static, human readable message on failure, suitable for showing to the user (for example in the connection property message). The message is tailored to the platform: on Windows an access denied failure notes that the COM port may already be in use, because Windows reports both cases the same way. The string must not be freed or modified. Native error details remain in the log. Existing serial open functions retain their signatures.

Open functions:

- *indigo_uni_open_serial()* - open serial communication at 9600-8N1
- *indigo_uni_open_serial_with_speed()* - open serial at a given speed (`XXXX`-8N1)
- *indigo_uni_open_serial_with_config()* - open serial with a configuration string of the form "9600-8N1"
- *indigo_uni_open_client_socket()* / *indigo_uni_client_tcp_socket()* / *indigo_uni_client_udp_socket()* - open a TCP or UDP client socket
- *indigo_uni_open_url()* - open a TCP or UDP connection from a URL (see below)
- *indigo_uni_open_file()* / *indigo_uni_create_file()* / *indigo_uni_append_file()* - open, create or append to a file
- *indigo_uni_open_hid()* - open a HID device by vendor/product id

Input functions:

- *indigo_uni_read()* - read a fixed number of bytes into a buffer
- *indigo_uni_read_available()* / *indigo_uni_peek_available()* - read (or peek without consuming) whatever is currently available
- *indigo_uni_read_section()* / *indigo_uni_read_section2()* - read up to a terminator character, optionally ignoring some characters, with a timeout
- *indigo_uni_read_line()* - convenience macro reading a line (terminated by `\n`, ignoring `\r\n`)
- *indigo_uni_scanf_line()* - read a formatted line
- *indigo_uni_wait_for_data()* - wait (with a microsecond timeout) until data is available
- *indigo_uni_discard()* - discard all pending input

Output functions:

- *indigo_uni_write()* - write a buffer
- *indigo_uni_printf()* / *indigo_uni_vprintf()* - write a formatted string

Serial line control (*indigo_uni_set_dtr()*, *indigo_uni_set_rts()*, *indigo_uni_set_cts()*), socket options (*indigo_uni_set_socket_read_timeout()*, *indigo_uni_set_socket_write_timeout()*, *indigo_uni_set_socket_nodelay_option()*) and helpers for files, folders, host resolution and gzip (de)compression are also provided - see [indigo_uni_io.h](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo/indigo_uni_io.h) for the full list.

Unlike the legacy layer, uni I/O handles **must be closed** with *indigo_uni_close()*, which takes the address of the handle pointer and sets it to `NULL` after closing - so the plain POSIX `close()`/`shutdown()` calls must **not** be used on them:

```C
indigo_uni_close(&PRIVATE_DATA->handle);   /* PRIVATE_DATA->handle becomes NULL */
```

Here is how a small serial driver reads and writes a binary packet using uni I/O (from *indigo_wheel_trutek*):

```C
PRIVATE_DATA->handle = indigo_uni_open_serial(name, INDIGO_LOG_DEBUG | BINARY_LOG);
if (PRIVATE_DATA->handle != NULL) {
	unsigned char buffer[4] = { 0xA5, 0x03, 0x20, 0xA5 + 0x03 + 0x20 };
	if (indigo_uni_write(PRIVATE_DATA->handle, (char *)buffer, 4) == 4 &&
	    indigo_uni_read(PRIVATE_DATA->handle, (char *)buffer, 4) == 4 &&
	    buffer[0] == 0xA5 && buffer[1] == 0x83) {
		/* handshake ok */
	}
}
```

#### Opening serial, TCP and UDP transparently

Some devices can be accessed over a serial port, TCP or UDP. INDIGO follows a URL convention: port names can be prefixed with **tcp://** for TCP connections or **udp://** for UDP connections, or with any other string of the form **xxx://** for a specific protocol; anything without a prefix is considered a serial port. For example drivers like lx200 and nexstar accept **lx200://** and **nexstar://** respectively to indicate a TCP connection. The TCP or UDP port can be specified by a **:port** suffix; if omitted the default port for the device is assumed.

The uni I/O layer resolves all of this for you:
- *indigo_uni_is_url()* - returns true if the name starts with **tcp://**, **udp://** or the given custom prefix
- *indigo_uni_open_url()* - opens the URL as a TCP or UDP connection, applying a default port and a protocol hint

```C
char *name = DEVICE_PORT_ITEM->text.value;
if (!indigo_uni_is_url(name, "nexdome")) {
	/* no known prefix -> treat as a local serial port */
	PRIVATE_DATA->handle = indigo_uni_open_serial(name, INDIGO_LOG_DEBUG);
} else {
	/* tcp://, udp:// or nexdome:// -> network device, default port 8080,
	   TCP unless the URL explicitly uses udp:// */
	PRIVATE_DATA->handle = indigo_uni_open_url(name, 8080, INDIGO_TCP_HANDLE, INDIGO_LOG_DEBUG);
}
```

The above considers **tcp://**, **udp://** and **nexdome://** prefixes as network hosts. If the custom prefix argument is `NULL`, only **tcp://** and **udp://** are treated as network devices and anything else is a local serial device. If no port is present in the URL the supplied default (*8080* here) is used. The *protocol_hint* argument (*INDIGO_TCP_HANDLE* or *INDIGO_UDP_HANDLE*) selects the protocol for custom prefixes, while an explicit **udp://** in the URL always forces UDP.

Many hardware vendors provide their own Software Development Kit (SDK) for their products in this case the communication with the devices can be done using the SDK provided by the hardware vendor.

Examples for all types of communication are available in the [INDIGO driver base](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/).

#### Serial port list and hot-plug

A serial device shows `DEVICE_PORT` and `DEVICE_PORTS` and fills the list once, in its attach function:

```C
DEVICE_PORT_PROPERTY->hidden = false;
DEVICE_PORTS_PROPERTY->hidden = false;
indigo_enumerate_serial_ports(device, DEVICE_PORTS_PROPERTY);
```

Everything else is done by the framework, the driver must not enumerate the ports again:
- The ports are enumerated once per process and the list is shared by all devices. Attaching many serial drivers costs one scan, not one per device.
- *indigo_enumerate_serial_ports()* also registers the device for updates and *indigo_device_detach()* unregisters it.
- On every USB hot-plug event the framework rescans the ports after a short delay (1 s, and once more after 2 s if nothing changed yet). Only when the list really changed, `DEVICE_PORTS` of every registered device is rebuilt from the new list. A USB event of a device that is not a serial port, e.g. a camera, costs one or two scans and no property traffic. The event comes from the shared USB hot-plug polling, so ports appear and disappear within about 3 to 6 seconds on Linux, macOS and Windows.
- A *Refresh* request on `DEVICE_PORTS` rescans the ports too and, if they changed, updates the other devices as well. Use it for ports without a USB event, e.g. Bluetooth serial ports on macOS or a link created in */dev* by hand.
- A disconnected device with an `auto://` port re-runs the auto-selection when the list changes, so it picks up its device as soon as it is plugged in. The port of a connected or connecting device is never changed.
- On Linux the ports are taken from udev's `tty` devices: a USB-serial port (`ttyUSB*`, `ttyACM*`) is listed by its USB device, a UART of the kernel serial core (`ttyS*`, `ttyAMA*`, ...) when its `type` attribute is not 0 (`PORT_UNKNOWN`). Symbolic links directly in */dev* to a listed port are listed as links, both the ones udev created, e.g. */dev/serial0* or one from a user rule, and the ones made by hand; links into */proc* like */dev/stdin* and links in subdirectories like */dev/serial/by-id* are not. No device node is opened during the scan, so the scan does not toggle DTR or reset Arduino-based devices.
- Not listed on Linux: Bluetooth `rfcomm*` ports, pseudo-terminals (e.g. a socat virtual port) and USB gadget ports (`ttyGS*`), as before, and multiport cards whose driver does not use the serial core, which the earlier scan could find by opening them. Their path can be typed into `DEVICE_PORT`.
- The list holds up to 19 ports.

A driver that finds devices of its own, e.g. over the network, must not add items to `DEVICE_PORTS` directly, as the next rebuild drops them and the rebuild may run concurrently on the hot-plug thread. It passes them to *indigo_set_additional_ports()* instead:

```C
const char *names[] = { "askar://192.168.1.20:8080" };
const char *labels[] = { "Askar-WAF (192.168.1.20:8080)" };
indigo_set_additional_ports(device, 1, names, labels);
```

- The items belong to the driver, not to the device: they are appended to `DEVICE_PORTS` of every device of the same driver (same `INFO.DEVICE_DRIVER`), so additional instances share them and the driver runs its discovery once. Other drivers never see them.
- Every call replaces the previous items of the driver and redefines `DEVICE_PORTS` of all its devices, even with no items, so it also completes a BUSY refresh. A count of 0 removes the items.
- The items are kept when the serial ports change and released with the last device of the driver.
- Run the discovery itself without holding any lock, e.g. in a handler, and call *indigo_set_additional_ports()* with the result. See *scan_ports_finalizer()* in *indigo_focuser_askar.driver*.
- A refresh that takes longer than the serial rescan, like such a discovery, keeps `DEVICE_PORTS` BUSY until it is done: set the property BUSY before passing the request to the base class, which then rescans the serial ports but leaves the state alone, queue the discovery, and set it OK in the handler before calling *indigo_set_additional_ports()*. Reject `DEVICE_PORTS` changes while it is BUSY (`reject_change` in a generated driver), so repeated refresh requests do not queue repeated discoveries. Decide whether the request is a refresh from the request itself in the change branch, not from the property in the handler, as the base class resets the REFRESH item meanwhile.

The list, the additional items and the registered devices are guarded by the bus lock, so the updates are serialized with the change requests dispatched by the bus. *indigo_enumerate_usbserial_devices()* is still available for drivers that need the raw USB-serial information, but it always scans and does not update `DEVICE_PORTS`.

#### Ports in use

Auto-selection prefers serial ports that no other device has open or is opening, so devices get different ports while free ports remain:
- VID/PID and other match patterns are preferences, not restrictions. A free matching port is preferred; if none is available, an existing free auto-selected port is kept, or the first free USB-serial port is selected. An occupied matching port never takes precedence over a free nonmatching port, so drivers supporting both uniquely identified devices and generic adapters can use both.
- When a valid connect request passes *indigo_ignore_connection_change()*, the base class resolves the port (a plain `auto://`, or an `auto://` port used by another device, is selected again) and claims it in the same bus lock section. Two devices connected at the same moment therefore never get the same port.
- A disconnected device whose `auto://` port was just claimed selects a port again at once and publishes `DEVICE_PORT`. A port set without `auto://` is claimed too, so auto-selection avoids it, but it is never changed.
- The claim becomes the recorded port of the connection (see below) when CONNECTION ends OK, and is released when it ends in any other state, and when the device is detached. It also expires 5 s after the request once CONNECTION is no longer BUSY, so a driver that does not report the end of its connection through the base class cannot leave a port blocked.
- Devices sharing a master device never block each other.
- If every port is in use, the selection is the same as before, and the connection fails when the driver opens the port.

#### Lost connections

The framework disconnects a device whose USB-serial port disappears, without any code in the driver:
- When a device connects, the base class records the port it connected on: `DEVICE_PORT` with `auto://` removed and a link resolved (on Windows the COM name without `\\.\` and `:`). A network URL is not recorded.
- When the serial port list changes (a USB hot-plug event or a *Refresh*) and a recorded port was in the previous list and is missing from the new one, the device and every connected device that shares the port through it as its master device get a regular disconnection request.
- The base class publishes the end of that disconnection ALERT with "Connection to <port> lost" instead of OK.
- Only a port the list knew is acted on, so native ports without a USB event, Bluetooth and network connections, and ports the scan does not list are not covered; that is what the driver check below is for.
- A driver must disconnect its devices before it detaches them. A device detached while still connected over a serial port is a driver bug: the framework logs "Driver <name> misbehaves: device '<device>' was detached while still connected, its serial port <port> is probably left open" and then fails an assertion, so the driver crashes in development and has to be fixed. A build with `NDEBUG`, e.g. the Windows release build, only logs it. The port is not closed: the open handle belongs to the driver, so closing it behind the driver's back could free it twice.

This takes 1 to 6 seconds after the unplug and works for every driver that uses `DEVICE_PORT`. A driver that checks the port itself notices the loss at its next command, also for a network connection, and whichever comes first disconnects; the second request is ignored.

A serial adapter can be unplugged and a network controller can drop its connection. A driver that disconnects in that case uses *indigo_uni_is_connection_lost()*. It reports a lost connection, and only that:
- an error left on the handle by a read or write, which fails every later one;
- a serial device that is gone or a TCP connection that was reset (*indigo_uni_is_valid()*);
- a TCP connection the peer closed (readable, and a peek finds the end of the stream).

A missing or garbled reply is never a lost connection. It fails its command, the property shows ALERT and the next command starts clean after *indigo_uni_discard()*. During the connect handshake a bad reply still refuses the connection, through the failed open or `on_connect`.

The pattern, see *askar_port_valid()* in *indigo_focuser_askar.driver*:

```C
static bool device_port_valid(indigo_device *device) {
	if (PRIVATE_DATA->handle == NULL || PRIVATE_DATA->lost) {
		return false;
	}
	if (!indigo_uni_is_connection_lost(PRIVATE_DATA->handle)) {
		return true;
	}
	if (IS_CONNECTED) {
		PRIVATE_DATA->lost = true;
		indigo_execute_handler(device, device_connection_lost);
	}
	return false;
}
```

- Call it before every command and again after a failed discard, write or read.
- Queue the disconnection once; the flag keeps the commands that fail meanwhile from queueing it again.
- `device_connection_lost()` runs the regular disconnection first and then publishes `CONNECTION` ALERT with a message. The regular disconnection ends OK, so setting ALERT before it would be overwritten.
- Clear the flag when the port is opened again, before the first handshake command. Clearing it in `on_connect` is too late: the commands of the open itself would fail and the device could not reconnect without a restart.
- Devices that share a port (a mount and its guider, focuser and aux) close the port and queue the lost handler for the master and every slave from *indigo_query_slave_devices()*; each one runs the regular disconnection of its own device and then publishes ALERT, see *meade_validate_handle()* in *indigo_mount_lx200.driver*. *indigo_disconnect_slave_devices()* only requests the regular disconnection, which ends OK. The handlers run on the shared queue of the master, so a handler queued behind the disconnection would be cancelled by it (*indigo_cancel_pending_handlers()*); the lost handler calls the connection handler itself instead.

### Conflicting Drivers

In some situations some drivers may interfere with each other like different implementations of the driver for the same hardware. Loading both drivers may result in erratic behavior and both drivers should not be loaded. For that reason INDIGO version 2.0-114 introduces a function that can be used to check if certain drivers are already initialized:

 - *indigo_driver_initialized()* - checks if the specified driver is initialized and returns true if it is.

In the following example the usage of *indigo_driver_initialized()* is illustrated, here *indigo_rotator_lunatico* driver will not load if *indigo_focuser_lunatico* is already loaded. However this will not prevent *indigo_focuser_lunatico* from loading if *indigo_rotator_lunatico* is loaded. For that reason reciprocal actions must be taken in *indigo_focuser_lunatico*.

 ```C
#include <indigo/indigo_client.h>
...
indigo_result indigo_rotator_lunatico(indigo_driver_action action, indigo_driver_info *info) {
	...
	switch (action) {
	case INDIGO_DRIVER_INIT:
		last_action = action;
		if (indigo_driver_initialized("indigo_focuser_lunatico")) {
			INDIGO_DRIVER_LOG(
				DRIVER_NAME,
				"Conflicting driver %s is already loaded", "indigo_focuser_lunatico"
			);
			last_action = INDIGO_DRIVER_SHUTDOWN;
			return INDIGO_FAILED;
		}
		...
		break;
	case INDIGO_DRIVER_SHUTDOWN:
		...
		break;
	case INDIGO_DRIVER_INFO:
		break;
	}
	return INDIGO_OK;
}
 ```

In order to use *indigo_driver_initialized()* the driver must include **indigo_client.h**.

## INDIGO Driver - Example

This example is a working device driver handling Atik Filer Wheels. They are hot-plug devices, therefore the driver attaches and detaches the device in the hot-plug callback function. This driver is chosen as the device is really simple yet supports hot-plug, this way the more complex hot-plug support is illustrated with a simpler code. Another simple driver without a hot-plug is the mentioned above [indigo_aux_rts](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/aux_rts) driver.

The example below is written against the **INDIGO 3.0 API**: it opens the device through the [Unified I/O](#communication-with-the-hardware) layer (*indigo_uni_open_hid()* / *indigo_uni_close()*) and performs every connect, disconnect and filter move on the [device handler queue](#asynchronous-handler-queues-indigo-30) instead of blocking the bus thread. The **change property** callback only validates and copies the request and then defers the real work to a handler. Note that the actual [indigo_wheel_atik.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_drivers/wheel_atik/indigo_wheel_atik.c) in the driver base is produced by the driver code generator (see [DRIVER_GENERATOR_MIGRATION.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/DRIVER_GENERATOR_MIGRATION.md)) and therefore contains extra generator markers; the hand written equivalent shown here is functionally identical but easier to read.

### The Atik Filter Wheel driver

Driver header file **indigo_wheel_atik.h**:

```C
/** INDIGO Atik filter wheel driver
 \file indigo_wheel_atik.h
 */

#ifndef wheel_atik_h
#define wheel_atik_h

#include <indigo/indigo_driver.h>
#include <indigo/indigo_wheel_driver.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Register Atik filter wheel hot-plug callback
 */

extern indigo_result indigo_wheel_atik(indigo_driver_action action,
	indigo_driver_info *info);

#ifdef __cplusplus
}
#endif

#endif /* wheel_atik_h */
```

Main driver source file **indigo_wheel_atik.c**:

```C
/** INDIGO Atik filter wheel driver
 \file indigo_wheel_atik.c
 */

#define DRIVER_VERSION 0x03000004
#define DRIVER_NAME "indigo_wheel_atik"

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>

#include <libatik.h>

#include <indigo/indigo_driver_xml.h>
#include <indigo/indigo_wheel_driver.h>
#include <indigo/indigo_uni_io.h>
#include <indigo/indigo_usb_utils.h>

#include "indigo_wheel_atik.h"

// ------------------------------------------- ATIK USB interface implementation

#define ATIK_VENDOR_ID                  0x04D8
#define ATIK_PRODUC_ID                  0x003F

#define PRIVATE_DATA        ((atik_private_data *)device->private_data)

typedef struct {
	indigo_uni_handle *handle;             // unified I/O handle (wraps the HID device)
	int slot_count, current_slot, target_slot;
} atik_private_data;

// ------------------------------------------ low level (unified I/O) helpers

static bool atik_open(indigo_device *device) {
	// open the HID device through the portable unified I/O layer;
	// BINARY_LOG makes the traffic show up as a hex dump in the log
	PRIVATE_DATA->handle = indigo_uni_open_hid(ATIK_VENDOR_ID, ATIK_PRODUC_ID, INDIGO_LOG_DEBUG | BINARY_LOG);
	return PRIVATE_DATA->handle != NULL;
}

static void atik_close(indigo_device *device) {
	indigo_uni_close(&PRIVATE_DATA->handle);   // closes and sets the handle to NULL
}

// ------------------------------------------ INDIGO Wheel device implementation

// Polling handler: reschedules itself on the device queue until the wheel
// reaches the requested slot, then flips the property to OK.
static void wheel_move_finalizer(indigo_device *device) {
	libatik_wheel_query((hid_device *)PRIVATE_DATA->handle->hid_device, &PRIVATE_DATA->slot_count, &PRIVATE_DATA->current_slot);
	WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->current_slot;
	if (PRIVATE_DATA->current_slot == PRIVATE_DATA->target_slot) {
		INDIGO_UPDATE_PROPERTY_STATE(WHEEL_SLOT_PROPERTY, INDIGO_OK_STATE, NULL);
	} else {
		indigo_execute_handler_in(device, 0.5, wheel_move_finalizer);
	}
}

// Connection handler - runs on the device queue, so it may block on I/O.
static void wheel_connection_handler(indigo_device *device) {
	if (CONNECTION_CONNECTED_ITEM->sw.value) {
		bool connection_result = atik_open(device);
		if (connection_result) {
			connection_result = false;
			for (int i = 0; i < 10; i++) {
				libatik_wheel_query((hid_device *)PRIVATE_DATA->handle->hid_device, &PRIVATE_DATA->slot_count, &PRIVATE_DATA->current_slot);
				if (PRIVATE_DATA->slot_count > 0 && PRIVATE_DATA->slot_count <= 9) {
					connection_result = true;
					break;
				}
				indigo_sleep(1);
			}
			if (connection_result) {
				WHEEL_SLOT_ITEM->number.max = WHEEL_SLOT_NAME_PROPERTY->count = WHEEL_SLOT_OFFSET_PROPERTY->count = PRIVATE_DATA->slot_count;
				WHEEL_SLOT_ITEM->number.value = WHEEL_SLOT_ITEM->number.target = PRIVATE_DATA->current_slot;
			}
		}
		if (connection_result) {
			CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
			indigo_send_message(device, OK_PROPERTY, "Connected to %s", device->name);
		} else {
			indigo_send_message(device, ALERT_PROPERTY, "Failed to connect to %s", device->name);
			CONNECTION_PROPERTY->state = INDIGO_ALERT_STATE;
			indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		}
	} else {
		indigo_cancel_pending_handlers(device);   // drop any queued move polling
		atik_close(device);
		indigo_send_message(device, OK_PROPERTY, "Disconnected from %s", device->name);
		CONNECTION_PROPERTY->state = INDIGO_OK_STATE;
	}
	// let the base class finish handling CONNECTION and notify the clients
	indigo_wheel_change_property(device, NULL, CONNECTION_PROPERTY);
}

// Filter change handler - runs on the device queue.
static void wheel_slot_handler(indigo_device *device) {
	if (WHEEL_SLOT_ITEM->number.value == PRIVATE_DATA->current_slot) {
		INDIGO_UPDATE_PROPERTY_STATE(WHEEL_SLOT_PROPERTY, INDIGO_OK_STATE, NULL);
	} else {
		PRIVATE_DATA->target_slot = WHEEL_SLOT_ITEM->number.value;
		libatik_wheel_set((hid_device *)PRIVATE_DATA->handle->hid_device, PRIVATE_DATA->target_slot);
		libatik_wheel_query((hid_device *)PRIVATE_DATA->handle->hid_device, &PRIVATE_DATA->slot_count, &PRIVATE_DATA->current_slot);
		WHEEL_SLOT_ITEM->number.value = PRIVATE_DATA->current_slot;
		indigo_execute_handler_in(device, 0.5, wheel_move_finalizer);   // start polling
	}
}

static indigo_result wheel_enumerate_properties(indigo_device *device, indigo_client *client, indigo_property *property) {
	return indigo_wheel_enumerate_properties(device, client, property);
}

static indigo_result wheel_attach(indigo_device *device) {
	assert(device != NULL);
	assert(PRIVATE_DATA != NULL);
	if (indigo_wheel_attach(device, DRIVER_NAME, DRIVER_VERSION) == INDIGO_OK) {
		WHEEL_SLOT_PROPERTY->hidden = false;
		INDIGO_DEVICE_ATTACH_LOG(DRIVER_NAME, device->name);
		return wheel_enumerate_properties(device, NULL, NULL);
	}
	return INDIGO_FAILED;
}

// The change property callback only validates/copies the request and defers
// the actual (blocking) work to a handler running on the device queue.
static indigo_result wheel_change_property(indigo_device *device,
	indigo_client *client, indigo_property *property) {

	assert(device != NULL);
	assert(property != NULL);
	if (indigo_property_match_changeable(CONNECTION_PROPERTY, property)) {
		// ---------------------------------------------------------- CONNECTION
		if (!indigo_ignore_connection_change(device, property)) {
			indigo_property_copy_values(CONNECTION_PROPERTY, property, false);
			INDIGO_UPDATE_PROPERTY_STATE(CONNECTION_PROPERTY, INDIGO_BUSY_STATE, NULL);
			indigo_execute_handler(device, wheel_connection_handler);
		}
		return INDIGO_OK;
	} else if (indigo_property_match_changeable(WHEEL_SLOT_PROPERTY, property)) {
		// ---------------------------------------------------------- WHEEL_SLOT
		// copy values, set BUSY, notify the clients and queue wheel_slot_handler
		INDIGO_COPY_VALUES_PROCESS_CHANGE(WHEEL_SLOT_PROPERTY, wheel_slot_handler);
		return INDIGO_OK;
	}
	return indigo_wheel_change_property(device, client, property);
}

static indigo_result wheel_detach(indigo_device *device) {
	assert(device != NULL);
	if (IS_CONNECTED) {
		indigo_set_switch(CONNECTION_PROPERTY, CONNECTION_DISCONNECTED_ITEM, true);
		wheel_connection_handler(device);   // synchronous disconnect on detach
	}
	INDIGO_DEVICE_DETACH_LOG(DRIVER_NAME, device->name);
	return indigo_wheel_detach(device);
}

// --------------------------------------------------------- hot-plug support

static pthread_mutex_t hotplug_mutex = PTHREAD_MUTEX_INITIALIZER;
static indigo_device *wheel = NULL;

static indigo_device wheel_template = INDIGO_DEVICE_INITIALIZER(
	"Atik Filter Wheel",
	wheel_attach,
	wheel_enumerate_properties,
	wheel_change_property,
	NULL,
	wheel_detach
);

static void process_plug_event(libusb_device *dev) {
	pthread_mutex_lock(&hotplug_mutex);
	if (wheel == NULL) {
		char usb_path[INDIGO_NAME_SIZE];
		indigo_get_usb_path(dev, usb_path);
		atik_private_data *private_data = indigo_safe_malloc(sizeof(atik_private_data));
		wheel = indigo_safe_malloc_copy(sizeof(indigo_device), &wheel_template);
		snprintf(wheel->name, INDIGO_NAME_SIZE, "%s #%s", "Atik Filter Wheel", usb_path);
		wheel->private_data = private_data;
		indigo_attach_device(wheel);
	}
	pthread_mutex_unlock(&hotplug_mutex);
}

static void process_unplug_event(libusb_device *dev) {
	pthread_mutex_lock(&hotplug_mutex);
	if (wheel != NULL) {
		indigo_detach_device(wheel);
		free(wheel->private_data);
		free(wheel);
		wheel = NULL;
	}
	pthread_mutex_unlock(&hotplug_mutex);
}

static int hotplug_callback(libusb_context *ctx, libusb_device *dev,
	libusb_hotplug_event event, void *user_data) {

	switch (event) {
		case LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED: {
			// attach asynchronously so we do not block the USB event thread
			INDIGO_ASYNC(process_plug_event, dev);
			break;
		}
		case LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT: {
			process_unplug_event(dev);
			break;
		}
	}
	return 0;
}

static libusb_hotplug_callback_handle callback_handle;

indigo_result indigo_wheel_atik(indigo_driver_action action,
	indigo_driver_info *info) {

	static indigo_driver_action last_action = INDIGO_DRIVER_SHUTDOWN;

	SET_DRIVER_INFO(info, "Atik Filter Wheel", __FUNCTION__, DRIVER_VERSION, false, last_action);

	if (action == last_action)
		return INDIGO_OK;

	switch (action) {
	case INDIGO_DRIVER_INIT:
		last_action = action;
		wheel = NULL;
		indigo_start_usb_event_handler();
		int rc = libusb_hotplug_register_callback(
			NULL,
			LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED|LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT,
			LIBUSB_HOTPLUG_ENUMERATE,
			ATIK_VENDOR_ID,
			ATIK_PRODUC_ID,
			LIBUSB_HOTPLUG_MATCH_ANY,
			hotplug_callback,
			NULL,
			&callback_handle
		);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "libusb_hotplug_register_callback ->  %s", rc < 0 ? libusb_error_name(rc) : "OK");
		break;

	case INDIGO_DRIVER_SHUTDOWN:
		VERIFY_NOT_CONNECTED(wheel);   // refuse to unload while still connected
		last_action = action;
		libusb_hotplug_deregister_callback(NULL, callback_handle);
		INDIGO_DRIVER_DEBUG(DRIVER_NAME, "libusb_hotplug_deregister_callback");
		process_unplug_event(NULL);
		break;

	case INDIGO_DRIVER_INFO:
		break;
	}

	return INDIGO_OK;
}
```

File containg main fuction needed only for the executable driver  **indigo_wheel_atik_main.c**:

```C
/** INDIGO Atik filter wheel driver main
 \file indigo_wheel_atik_main.c
 */

#include <stdio.h>
#include <string.h>

#include <indigo/indigo_driver_xml.h>
#include "indigo_wheel_atik.h"

int main(int argc, const char * argv[]) {
	indigo_main_argc = argc;
	indigo_main_argv = argv;
	indigo_client *protocol_adapter = indigo_xml_device_adapter(indigo_stdin_handle, indigo_stdout_handle);
	indigo_start();
	indigo_wheel_atik(INDIGO_DRIVER_INIT, NULL);
	indigo_attach_client(protocol_adapter);
	indigo_xml_parse(NULL, protocol_adapter);
	indigo_wheel_atik(INDIGO_DRIVER_SHUTDOWN, NULL);
	indigo_stop();
	return 0;
}
```

## More Driver Examples

An open source examples of driver API usage can be found in INDIGO driver libraries:

1. [INDIGO common drivers](https://github.com/indigo-astronomy/indigo/tree/master/indigo_drivers)
1. [INDIGO Linux specific drivers](https://github.com/indigo-astronomy/indigo/tree/master/indigo_linux_drivers)
1. [INDIGO MacOS specific drivers](https://github.com/indigo-astronomy/indigo/tree/master/indigo_mac_drivers)
1. [INDIGO optional drivers](https://github.com/indigo-astronomy/indigo/tree/master/indigo_optional_drivers)

### Acquisition binning in image metadata

Drivers that accept new `CCD_BIN` or `CCD_MODE` settings during an exposure must
retain the acquisition bin factors alongside its frame geometry. Pass that
snapshot to `indigo_process_image_with_binning()` so FITS, XISF and TIFF binning
and pixel-size metadata describe the captured image. This call leaves the live
settings available for the next exposure. `indigo_process_image()` remains
available with its existing ABI and uses the live CCD binning values.
