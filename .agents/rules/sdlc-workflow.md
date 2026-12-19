---
description: Enforce the two-phase AI SDLC (Planning before Implementation) across BikeBridge.
---

# BikeBridge AI SDLC Rule

1. **Plan before coding:** Do not create or modify production code in `src/`, `lib/`, or `include/` for a new feature, protocol behavior, or architectural change unless an approved plan exists in `docs/plans/`.
2. **Use the phase skills:**
   - When scoping requirements, designing architecture, or preparing work, activate the `sdlc-plan` skill.
   - When implementing an approved plan, activate the `sdlc-implement` skill.
3. **Respect the human approval gate:** A plan marked `Status: Draft` or `Status: Proposed` is NOT approved for implementation. Wait for explicit user approval (or for the plan status to be updated to `Approved`) before implementing.
4. **Verify every implementation change:**
   - Pure logic in `lib/` must have host unit tests under `test/test_native/` passing via `pio test -e native`.
   - Firmware changes must compile cleanly via `pio run -e esp32-2424s012c`.
5. **Keep docs synchronized:** When implementation reveals a hardware quirk, protocol detail, or design deviation, update the relevant plan, `docs/HARDWARE.md`, `docs/PROTOCOL_NOTES.md`, or add an ADR in `docs/adr/`.
