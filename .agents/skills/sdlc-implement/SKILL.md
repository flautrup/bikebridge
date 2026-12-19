---
name: sdlc-implement
description: >-
  Run the Implementation Phase of the BikeBridge AI SDLC. Use when executing an
  approved plan from docs/plans/ to implement firmware or library code, write
  unit tests, verify builds, and record progress.
---

# SDLC Implementation Phase

Follow this procedure to execute an approved plan cleanly, safely, and with verifiable test/build evidence.

## Pre-Flight Check

1. Locate the target plan in `docs/plans/`.
2. Confirm its status is `Approved` (or `In Progress`), or that the user just explicitly approved it.
   - If no approved plan exists for the requested feature, stop and switch to the `sdlc-plan` skill first.
3. Update the plan's `Status` to `In Progress` when starting work.

## Execution Loop (Per Task)

For each unchecked task in the plan:

1. **Respect Architecture Boundaries**
   - Put hardware-independent protocol, parsing, and state logic in `lib/` (no `Arduino.h` or ESP-IDF headers).
   - Put ESP32 Wi-Fi, mDNS, TCP, NimBLE, GC9A01, and CST816S code in `src/`.
   - Use pin constants from `include/board_esp32_2424s012c.h`.
2. **Test-First / Test-Alongside**
   - Add or update Unity tests in `test/test_native/` for any changes in `lib/`.
   - Run host unit tests:
     ```bash
     pio test -e native
     ```
     (Use `~/.platformio/penv/bin/pio` if system `pio` is unavailable or outdated.)
3. **Compile Firmware**
   - Verify the ESP32-C3 target builds cleanly and inspect RAM/Flash usage:
     ```bash
     pio run -e esp32-2424s012c
     ```
4. **Track Progress**
   - Mark the completed task `[x]` in `docs/plans/NNN-<slug>.md`.
   - If you discover a blocker or need to deviate from the approved plan, pause, document the reason, and confirm with the user before making unapproved architectural changes.

## Completion Gate

Before concluding the implementation phase:

1. Run full verification:
   - `pio test -e native` passes with 0 failures.
   - `pio run -e esp32-2424s012c` succeeds with 0 errors and acceptable RAM/Flash usage.
2. Fill in the **Verification Log** section at the bottom of the plan file with commands run, pass/fail counts, RAM/Flash footprint, and any manual on-device tests remaining.
3. Update the plan `Status` to `Done` (or `Ready for Hardware QA` if on-device testing is pending).
4. Provide a concise summary of changes, verification results, and any manual hardware checks needed on the `esp32-2424S012C`.
