# INDIGO protocols

## Introduction

INDIGO client/driver communication is based on the abstraction of INDI messages. As far as software bus and function calls are used
instead of named pipes, it is generally protocol independent. Nevertheless different bus instances can be connected over the network
or pipes and in this case INDIGO protocols are used.

To achieve an interoperability with existing infrastructure and to support new features INDIGO protocol adapters do understand 2 different
protocols:

* INDIGO XML protocol
* INDIGO JSON protocol

## INDIGO XML protocol

INDIGO XML is a backward compatible extension of legacy INDI protocol 1.7 as described by Elwood C. Downey in
<http://docs.indilib.org/protocol/INDI.pdf> and implemented by INDI framework version 0.7 and later.

Extensions are enabled only in case of succesfull handshake with two possible variants:

1. client request INDIGO protocol:

```
→ <getProperties client='My Client' version='2.0'/>
```
2. client offers INDIGO protocol and server accept it:

```
→ <getProperties version='1.7' client='My Client' switch='2.0'>
← <switchProtocol version='2.0'/>
```
The offer can also come with a request for one device or property, as INDIGO clients send it when they start with such
a request. `version` and `switch` precede `device` and `name`, because the server switches before it reads the name,
which is therefore in INDIGO form:

```
→ <getProperties version='1.7' switch='2.0' device='CCD Simulator' name='CCD_EXPOSURE'/>
← <switchProtocol version='2.0'/>
```
In case of successful handshake for version 2.0 the following extensions can be used:

1. BLOBs in BASE64 representation can use any line length instead of fixed 74 characters for much faster encoding/decoding.

2. Read-only BLOBs can be referenced by URL instead of inline BASE64 encoding with url parameter in oneBLOB tag, e.g.

```
→ <enableBLOB>URL</enableBLOB>
...
← <setBLOBVector device='CCD Simulator' name='CCD_IMAGE' state='Ok'>
    <oneBLOB name='IMAGE' url='http://localhost:7624/blob/0x10381d798.fits?1534933649001'/>
  </setBLOBVector>
```

   Data available on given URL are pure binary image in selected format. Data are available only while the property is in 'Ok' state.

3. Write-only BLOBS can be uploaded to URL, defined by url parameter in defBLOB tag, e.g.

```
← <defBLOBVector device='Astrometry Agent' name='CCD_IMAGE' perm='wo' state='Ok'>
    <defBLOB name='IMAGE' url='http://localhost:7624/blob/0x10381d798/>
  </defBLOBVector>
...
upload the data to http://localhost:7624/blob/0x10381d798 with PUT method
...
→ <newBLOBVector device='Astrometry Agent' name='CCD_IMAGE'>
    <oneBLOB name='IMAGE' format='.fits'/>
  </newBLOBVector>
```

For the native backend that accepts images for solving, see the [native INDIGO solver reference](../indigo_drivers/agent_platesolver/doc/PLATESOLVER.md).

INDI style BLOB uploads are not supported by INDIGO for performance reasons.

Files saved on the server host, such as captured images and guiding logs, are available through the `/files` HTTP resource, see [Downloading saved files over HTTP](SERVER_FILE_ACCESS.md).

HTTP BLOB PUT requests require one decimal `Content-Length` header; duplicate lengths, transfer encodings, malformed or incomplete headers and invalid sizes are rejected. The default maximum upload is 64 MiB. Pending uploads and retained uploaded cache content share a 256 MiB budget; exceeding it fails without replacing the previous BLOB. Builds may override `INDIGO_BLOB_UPLOAD_LIMIT` and `INDIGO_BLOB_UPLOAD_BUDGET` consistently for the library and its consumers. Empty uploads are allowed. A complete body is received privately before atomic publication; failed or incomplete uploads leave the prior cache unchanged. Uploads allow at most 5 seconds without progress and 60 seconds in total, including headers, and close the HTTP connection after their response. These defaults can be changed at build time with `INDIGO_BLOB_UPLOAD_PROGRESS_TIMEOUT` and `INDIGO_BLOB_UPLOAD_TOTAL_TIMEOUT` in seconds.

Inline XML BLOBs received from an upstream device are limited to 256 MiB per item. Their declared size must match the decoded BASE64 bytes exactly; malformed padding and incomplete data terminate parsing. Each item retains its own decoded data until dispatch. This is a per-item limit, not a total session allocation budget.


4. Number property items has 'target' attribute to distinguish between current and target item value for properties like CCD_EXPOSURE.

5. Every property and every item may have optional attribute 'hints' containing presentation hints in CSS declaration syntax (see below for the list of defined properties and values).

6. Every newXXXVector request may contain 'token' attribute containing client token used to allow write access to the protected or locked device. Please see: [INDIGO_DEVICE_ACCESS_CONTROL_AND_LOCKING.md](https://github.com/indigo-astronomy/indigo/blob/master/indigo_docs/INDIGO_DEVICE_ACCESS_CONTROL_AND_LOCKING.md)

Protocol version 2.0 uses INDIGO property and item names, while version 1.7 maps commonly used names to their INDI counterparts.
When receiving property states over legacy XML protocol version 1.7, INDIGO maps "Idle" to "Ok" for compatibility.
XML protocol version 2.0 preserves "Idle". Light item values preserve "Idle" in both versions.
INDIGO uses "Idle" both as a property state and as a light item value.

## INDIGO JSON protocol

JSON protocol offers the same features as XML version 2.0 protocol, but can be more confortable for a particular purpose,
e.g. javascript client used by web applications or .net client used by ASCOM drivers. Messages can be exchanged either
over TCP or WEB-cocket stream.

JSON protocol offers just BLOBs referenced by URL, no inline data.

WebSocket clients send masked text frames. Text fragmentation and ping/pong/close control frames are supported; invalid lengths, incomplete frames, binary frames and unsupported flags/opcodes terminate parsing. A text message, including all continuation frames, is limited to 256 KiB.

The mapping of XML to JSON messages demonstrated on a few examples is as follows:

XML message
```
→ <getProperties client='My Client' device='Server' name='LOAD' version='2.0'/>
```
is mapped to JSON message
```
→ { "getProperties": { "version": 512, "client": "My Client", "device": "Server", "name": "LOAD" } }
```
XML message
```
← <defTextVector device='Server' name='LOAD' group='Main' label='Load driver' state='Idle' perm='rw'>
    <defText name='DRIVER' label='Load driver'></defText>
  </defTextVector>
```
is mapped to JSON message
```
← { "defTextVector": { "version": 512, "device": "Server", "name": "LOAD", "group": "Main", "label": "Load driver", "perm": "rw", "state": "Idle", "items": [  { "name": "DRIVER", "label": "Load driver", "value": "" } ] } }
```
XML message
```
← <defSwitchVector device='Server' name='RESTART' group='Main' label='Restart' rule='AnyOfMany' state='Idle' perm='rw'>
    <defSwitch name='RESTART' label='Restart server'>false</defSwitch>
  </defSwitchVector>
```
is mapped to JSON message
```
← { "defSwitchVector": { "version": 512, "device": "Server", "name": "RESTART", "group": "Main", "label": "Restart", "perm": "rw", "state": "Idle", "rule": "AnyOfMany", "hints": "order: 10; widget: button", "items": [  { "name": "RESTART", "label": "Restart server", "value": false } ] } }
```
XML message
```
← <defNumberVector device='CCD Imager Simulator' name='CCD_EXPOSURE' group='Camera' label='Start exposure' state='Idle' perm='rw'>
    <defNumber name='EXPOSURE' label='Start exposure' min='0' max='10000'step='1' format='%g' target='0'>0</defNumber>
  </defNumberVector>
```
is mapped to JSON message
```
← { "defNumberVector": { "version": 512, "device": "CCD Imager Simulator", "name": "CCD_EXPOSURE", "group": "Camera", "label": "Start exposure", "perm": "rw", "state": "Idle", "hints": "order: 10; target: show", "items": [  { "name": "EXPOSURE", "label": "Start exposure", "min": 0, "max": 10000, "step": 1, "format": "%g", "target": 0, "value": 0 } ] } }
```
XML message
```
← <setSwitchVector device='CCD Imager Simulator' name='CONNECTION' state='Ok'>
    <oneSwitch name='CONNECTED'>On</oneSwitch>
    <oneSwitch name='DISCONNECTED'>Off</oneSwitch>
  </setSwitchVector>
```
is mapped to JSON message
```
← { "setSwitchVector": { "device": "CCD Imager Simulator", "name": "CONNECTION", "state": "Ok", "items": [  { "name": "CONNECTED", "value": true }, { "name": "DISCONNECTED", "value": false } ] } }
```
XML message
```
← <setBLOBVector device='CCD Imager Simulator' name='CCD_IMAGE' state='Ok'>
	  <oneBLOB name='IMAGE'>/blob/0x10381d798.fits</oneSwitch>
  </setBLOBVector>
```
is mapped to JSON message
```
← { "setBLOBVector": { "device": "CCD Imager Simulator", "name": "CCD_IMAGE", "state": "Ok", "items": [  { "name": "IMAGE", "value": "/blob/0x10381d798.fits" } ] } }
```
XML message
```
→ <newNumberVector device='CCD Imager Simulator' name='CCD_EXPOSURE' token='FA0012'>
  	<oneNumber name='EXPOSURE'>1</defNumber>
  </newNumberVector>
```
is mapped to JSON message
```
→ {"newNumberVector":{"device":"CCD Imager Simulator","name":"CCD_EXPOSURE","token": "FA0012", "items":[{"name":"EXPOSURE","value":1}]}}
```
XML message
```
← <deleteProperty device='Mount IEQ (guider)'/>
```
is mapped to JSON message
```
← { "deleteProperty": { "device": "Mount IEQ (guider)" } }
```

## Defined presentation hints

The following properties and values can be used separated by semi-colons. The default value for hints for items are hints of their parent properties.

```
order: value;
```

Order in which properties or items should be presented on client side, value is integer number

```
target: value;
```

Show or hide target value on client side, value is show or hide; makes a sense only for numeric items

```
widget: list;
```


GUI widget(s) to use for the items on client side, the list can consist of values edit-box, multiline-edit-box, combo-box, push, radio-button, check-box, slider or stepper

```
warn_on_change: "Warning text";
```

Show yes/no warning with the hint text when the client is going to send property chanage request. The change request should be sent only if the answer is "yes". This hint is applicable to all changeable proeprties.

```
warn_on_set: "Warning text";
```

Show yes/no warning with the hint text when the client is going to send switch item set request. The change request should be sent only if the answer is "yes". This hint is applicable only to swith items.

```
warn_on_clear: "Warning text";
```

Show yes/no warning with the hint text when the client is going to send switch item unset (clear) request. The change request should be sent only if the answer is "yes". This hint is applicable only to swith items.

```
tip: "Information text"
```
The hint text can be used as a tool tip for the property or the item witget in the UI. It should contain a short description of the proeprty or the item.



## Server resource limits and BLOB upload ownership

Client XML and JSON property requests are limited to 4096 items and 16 MiB of parsed wire input per request by default (`INDIGO_PROTOCOL_ITEM_LIMIT` and `INDIGO_PROTOCOL_REQUEST_LIMIT`). The parsers close an over-limit input without dispatching its partial property. Limits reset between requests; JSON rejects a second nonempty `items` array in the same vector. Upstream XML property updates retain their separate image limits, including the 256 MiB inline BLOB item limit.

HTTP BLOB PUT accepts only write-only upload entries; read-only image snapshots cannot be replaced through PUT (HTTP 403). Uploads are staged for their published device/property/item and consumed once by the matching XML BLOB change. A change without fresh staging is rejected, so a repeated request cannot reuse an earlier upload. Each upload retains the 64 MiB limit and the shared pending/published staging budget is 256 MiB; the same budget bounds staging copied into one XML change. Compile-time settings are declared in [indigo_bus.h](../indigo_libs/indigo/indigo_bus.h). Existing BLOB identifiers select an item and do not authenticate a client; this does not introduce client authentication or isolation between clients addressing the same item.

The portable TCP listener helper admits at most 128 active worker callbacks across its listeners (`INDIGO_TCP_WORKER_LIMIT`). Excess accepted connections close without starting a worker. Failed worker creation closes its socket and releases admission. INDIGO server connections must supply their initial protocol byte within five seconds (`INDIGO_SERVER_INITIAL_TIMEOUT`, microseconds). Established XML/JSON sessions retain their existing idle behavior. The deadline covers initial protocol detection, not every subsequent request; the admission bound also covers workers waiting on partial requests.

## References

XML parser is implemented in [indigo_xml.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_xml.c).

Driver side protocol adapter is implemented in [indigo_driver_xml.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_driver_xml.c).

Client side protocol adapter is implemented in [indigo_client_xml.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_client_xml.c).

BASE64 encoding/decoding is implemented in [indigo_base64.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_base64.c).

JSON parser is implemented in [indigo_json.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_json.c).

Driver side protocol adapter is implemented in [indigo_driver_json.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_driver_json.c).

Client side protocol adapter is implemented in [indigo_client_json.c](https://github.com/indigo-astronomy/indigo/blob/master/indigo_libs/indigo_client_json.c).
