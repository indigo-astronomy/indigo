# Atomic implementation plan

1. Complete: establish isolated build and version-20 fake-SDK baseline/reference trace; add safe ownership and functional regressions before production changes.
2. Complete: add SDK-only on_init_failure parsing/emission/extraction with omission compatibility and generator regressions; implement SBIG detach and shared rollback; regenerate and verify lifecycle cases.
3. Complete: transactional pulse replacement and status-before-timeout; verify SDK edges, public results and late completion.
4. Complete: explicit-bin CCD API and snapshot SDK mode/image call; test FITS acquisition/client contract and shared FITS/XISF/TIFF/wrapper compatibility.
5. Scoped work complete; configured gate blocked by unrelated baseline: version bump, reproducible generation, full fake-SDK and sanitizers, configured checks, final recorded driver runner, status/docs/evidence; independent review by coordinator.

Step evidence: version-20 101/101 baseline; lifecycle 8/8, guider replacements 18/18, FITS 4/4, expanded regressions 35/35; shared image cases 3/3 and generator architecture 21/21 plus tokens 5/5. Full final checks remain pending.

Step 5 result: 138/138 normal recorded and 138/138 ASan/UBSan; generator 21/21 plus 6/6; shared image 3/3; regeneration/export/property/version audits complete. README/TEST_SUMMARY and MIGRATION_STATUS (138 / 0, manual Comment preserved) updated. Configured whitespace passed; configured unit failed in unchanged scheduler test and was reproduced with primary pre-ticket binaries. This is not a passing gate or closure authorization. Candidate handed to coordinator for independent review while that baseline is resolved separately.
