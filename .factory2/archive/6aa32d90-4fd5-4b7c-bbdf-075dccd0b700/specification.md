# Specification: ccd_sbig migration to a generated INDIGO 3.0 driver

Ticket: 6aa32d90-4fd5-4b7c-bbdf-075dccd0b700.

The specification of this migration is the owner-approved design in `design.md` (approved
2026-11-28), together with the owner's notes recorded on the ticket, which answer the design's open
questions and take precedence over the design text where they differ:

- Q1 no generator change; `on_shutdown` disconnects and detaches a connected network camera,
  SHUTDOWN is not refused for it (intentional difference).
- Q2 USB identity stays the CC_QUERY_USB2 index (no serial-number matching).
- Q3 wheel device name `SBIG <model> (wheel)`.
- Q4 nothing is sent at AO connect; centring only through AO_RESET.
- Q5 an X_SBIG_WHEEL_MODEL change while the wheel is connected is rejected with ALERT.
- Q6 wheel move timeout 60 s (ALERT) and a BUSY message for a slot request during a move.
- Q7 the fake-SDK suite builds natively on arm64 (the architecture restriction is hidden only around
  the driver source).
- Q8 README record type `EthSim2`, suite `test_ccd_sbig_ethsim` / target `test-ccd-sbig-ethsim`,
  `run_driver_test.py` architecture change, EthSim paragraph in `indigo_drivers/AGENTS.md`.
- Q9 reference traces are committed test fixtures compared automatically.
- Q10 a ticket note lists the user-visible changes; CHANGELOG.md is not edited in this ticket.
- Q11 EthSim2 address given later by the owner (passed at run time only, never committed).
- Q12 items `X_SBIG_WHEEL_MODEL_AUTO`, `_CFW6A`, `_CFW8`; driver version 20 (3.0.0.20).

Owner instruction of 2026-11-28: all runs are non-interactive (fix every defect, rerun the full
scope). README.md notes text, generator changes and the off-limits drivers stay reserved for the
owner.

Hardware-test decision: no physical SBIG hardware is available (owner decision); no hardware
validation is claimed. Simulator evidence comes from the fake SDK (hardware-free) and from the
vendor's EthSim2 Ethernet camera simulator, which is a simulator run, not hardware.

Audit: section 1 (facts), section 8 (defects D1-D24) and section 12 (gaps and risks) of `design.md`.
