# Plan

1. Build original driver and run existing fake-SDK baseline; extend fake with Infinity PID/USB identity and count serial probes, reproduce failure. Completed: 47 original cases passed; Infinity wrong-device and serial-probe failure reproduced.
2. Add Infinity USB identity and event matching during discovery/open/removal, retain shared lifecycle, bump version and regenerate. Completed: version 52 regenerated; focused Infinity test passes.
3. Run focused regression and complete fake-SDK suite; record through tools/run_driver_test.py, review diff/docs and run Factory checks. Completed: recorded 49/49 fake-SDK pass, universal native build, reproducible generation; Factory check follows.
