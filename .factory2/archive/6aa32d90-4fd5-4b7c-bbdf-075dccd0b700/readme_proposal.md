# Proposed README.md text for indigo_drivers/ccd_sbig (needs the owner's approval)

Ticket 6aa32d90-4fd5-4b7c-bbdf-075dccd0b700. Not applied: the owner approves README.md changes. Only
the `## Testing` record written by `tools/run_driver_test.py` is in the worktree.

Replace the current `## Notes` paragraphs on legacy filter wheels and AO-7 with:

### Legacy Filter wheels

Every camera has a filter wheel device, "SBIG <model> (wheel)". With `X_SBIG_WHEEL_MODEL` set to
Auto the wheel is detected when the wheel device connects, and the connection fails when no wheel
answers. CFW-8 and CFW-6A cannot be detected; select them in `X_SBIG_WHEEL_MODEL` before connecting
the wheel device (the selection is refused while the wheel is connected and is kept in the
configuration).

### AO-7

Every camera has an AO device, "SBIG <model> (AO)". AO-8 and later are detected by the SBIG library;
AO-7 cannot be detected, so the AO device accepts commands whether an AO is attached or not. Nothing
is sent when the AO device connects; use AO_RESET to centre it.

The `SBIG_ADD_WHEEL` and `SBIG_ADD_AO` switches of earlier versions no longer exist.
