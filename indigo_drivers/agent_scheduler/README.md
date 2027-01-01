# Scheduler agent

Selects and runs imaging tasks by sky constraints and priority, and lets urgent tasks interrupt the running one. Each task is a text with a `// @key value` header followed by a `Sequencer.js` body, which the agent runs in the Scripting Agent. The design is described in [SCHEDULER.md](doc/SCHEDULER.md) and the properties in [PROPERTIES.md](../../indigo_docs/PROPERTIES.md).

## Supported devices

N/A

## Supported platforms

This driver is platform independent.

## License

INDIGO Astronomy open-source license.

## Use

indigo_server indigo_agent_scripting indigo_agent_scheduler ...

## Status: Under development

## Notes

- The agent needs the Scripting Agent. When the library is not loaded yet, it loads the `Sequencer.js` embedded in the Scripting Agent; a Scripting Agent without an embedded copy (an older INDIGO on a remote host) is reported once, and a client can load the library instead.
- The agents the scheduler works with are configured in `AGENT_SCHEDULER_AGENTS` or selected in the `AGENT_SCHEDULER_<role>_AGENT_LIST` properties; the defaults are "Scripting Agent", "Imager Agent", "Mount Agent", "Guider Agent", "Auxiliary Agent" and an automatic plate solver. The site coordinates for the sky constraints come from the Mount Agent.
- Weather and safety come from the Auxiliary Agent's `AGENT_AUX_SAFETY`: unsafe conditions put the scheduler into an unsafe hold with `UNSAFE` and `SAFE` hooks, see [SCHEDULER.md](doc/SCHEDULER.md#unsafe-hold).

## Testing

- 2026-11-13 02:27 3.0.0.5 linux arm64 simulator 43/43 OK
- 2027-01-01 02:21 3.0.0.113 linux x64 simulator 447/447 OK
