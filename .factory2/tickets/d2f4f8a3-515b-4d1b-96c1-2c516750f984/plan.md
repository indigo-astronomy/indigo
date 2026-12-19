# Plan

1. Run existing 49-case baseline and add focused non-Infinity regression before production changes. Completed: 49 baseline cases pass; new serial-probe assertion fails as expected.
2. Generalize identity and physical-event association, add topology suffix for stable reconnect, preserve fallback; version 53 and regenerate. Completed: generic mapping and topology suffix implemented; focused reconnect/mixed-model regression passes.
3. Run focused and complete fake-SDK suite via recorder, inspect generated changes and platform guards, update documentation/status, Factory checks. Completed: 51/51 recorded fake-SDK pass, reproducible generation, universal native build, docs/status updated; Factory check follows.

4. Review correction: reproduce mixed delayed USB enumeration, preserve existing retry window before serial fallback, add Infinity/non-Infinity and legacy-only duplicate-event regressions; regenerate and repeat final verification. Completed: both pre-fix reproductions fail as expected, all three focused corrections pass, final recorder passes 54/54 with reproducible generation.
