# Planner agent

Plans tasks written as `Sequencer.js` programs into timed executions and executes the plan through the Scripting Agent over one or more nights, with urgent tasks, hooks for the observatory routine and a hold for unsafe conditions. Each task is a text with a `// @key value` header followed by a `Sequencer.js` body; every execution of a task has its own UUID and record in the task. The use of the agent is described in the [Planner User Guide](../../indigo_docs/INDIGO_PLANNER_GUIDE.md), the implementation in [DESIGN.md](doc/DESIGN.md) and the properties in [PROPERTIES.md](../../indigo_docs/PROPERTIES.md#planner-agent).

## Supported devices

N/A

## Supported platforms

This driver is platform independent.

## License

INDIGO Astronomy open-source license.

## Use

indigo_server indigo_agent_scripting indigo_agent_mount indigo_agent_imager indigo_agent_guider indigo_agent_astrometry indigo_agent_auxiliary indigo_agent_planner ...

## Status: Under development

## Notes

- Relate the agents in `FILTER_RELATED_AGENT_LIST`, at most one per role. The Scripting Agent is required for `EXECUTE_PLAN` and duration estimates and must embed `Sequencer.js` (`indigo_sequencer_source`); the Mount Agent gives the site and is required for planning; the Auxiliary Agent is the optional safety source. The selection is not saved.
- `AGENT_START_PROCESS.RESCHEDULE_PLAN` plans, `AGENT_START_PROCESS.EXECUTE_PLAN` plans when needed and runs the plan; `AGENT_ABORT_PROCESS.STOP` ends gracefully without any hook, `AGENT_ABORT_PROCESS.ABORT` ends at once.
- The planner sets nothing on the Imager Agent; task and hook bodies label their data themselves, using the global `planner_task`.
- Features, settings and all tasks with their records are saved in the agent's standard configuration file after every change. After a server restart `EXECUTE_PLAN` must be started again. `AGENT_START_PROCESS.RESET` returns features and settings to their defaults and saves them; tasks and the related-agent selection are kept.

## Testing

- 2026-12-11 23:19 3.0.0.19 mac arm64 simulator 113/113 OK
