---
name: sdlc-plan
description: >-
  Run the Planning Phase of the BikeBridge AI SDLC. Use when the user wants to
  scope a new feature, design a subsystem, plan the next milestone, create a
  spec/ADR, or break down work before implementation.
---

# SDLC Planning Phase

Follow this procedure to move a requirement from idea to an approved, implementation-ready plan. Do **not** write production code during this phase.

## Steps

1. **Gather Context**
   - Read [docs/SDLC.md](../../../docs/SDLC.md), [docs/HARDWARE.md](../../../docs/HARDWARE.md), and [docs/PROTOCOL_NOTES.md](../../../docs/PROTOCOL_NOTES.md) as relevant.
   - Check existing specs in `docs/specs/`, ADRs in `docs/adr/`, and plans in `docs/plans/` to avoid duplicating or contradicting prior decisions.
2. **Clarify Ambiguities**
   - Identify open product, protocol, UI, or hardware questions (e.g., BLE device pairing UX, Wi-Fi provisioning method, multi-sensor aggregation rules).
   - Ask concise, targeted questions if requirements are ambiguous rather than guessing.
3. **Author or Update Specification & ADRs**
   - For a new capability or milestone, create/update `docs/specs/NNN-<slug>.md` using [docs/templates/SPEC_TEMPLATE.md](../../../docs/templates/SPEC_TEMPLATE.md).
   - If making a significant technical choice (e.g., display library choice, Wi-Fi provisioning mechanism, NimBLE concurrency model), record it in `docs/adr/NNNN-<slug>.md` using [docs/templates/ADR_TEMPLATE.md](../../../docs/templates/ADR_TEMPLATE.md).
4. **Author Implementation Plan**
   - Create `docs/plans/NNN-<slug>.md` using [docs/templates/PLAN_TEMPLATE.md](../../../docs/templates/PLAN_TEMPLATE.md).
   - Set `Status: Proposed`.
   - Break work into small, ordered tasks with:
     - Exact target files (`lib/` pure logic vs `src/` ESP32 adapter)
     - Host unit test cases (`test/test_native/`)
     - Firmware / hardware verification steps
     - Estimated ESP32-C3 RAM/Flash impact if adding libraries or buffers
5. **Present for Approval (Gate)**
   - Summarize the spec/plan, highlight key trade-offs and open questions, and explicitly ask the user to review and approve the plan before moving to the Implementation Phase (`sdlc-implement`).

## Exit Criteria

- Spec (if needed) and Plan exist in `docs/specs/` and `docs/plans/`.
- Every task in the plan has clear file boundaries and verification criteria.
- Zero production code files were modified during this phase.
