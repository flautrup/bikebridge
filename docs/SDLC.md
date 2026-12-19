# BikeBridge AI SDLC Process

BikeBridge is developed using a structured **two-phase AI Software Development Life Cycle (SDLC)** designed to keep embedded firmware small, testable, and predictable on the resource-constrained ESP32-C3.

## Lifecycle Overview

```mermaid
flowchart LR
    A["Idea / Feature Request"] --> B["Phase 1: Planning (sdlc-plan)"]
    B --> C["Spec + ADR + Implementation Plan"]
    C --> D{"Human Approval Gate"}
    D -- "Revise" --> B
    D -- "Approved" --> E["Phase 2: Implementation (sdlc-implement)"]
    E --> F["Host Unit Tests + ESP32-C3 Build"]
    F --> G{"Verification Gate"}
    G -- "Fix" --> E
    G -- "Pass" --> H["Hardware QA & Merge"]
```

## Phase 1: Planning (`sdlc-plan`)

**Goal:** Align on *what* to build and *how* to build it before touching firmware code.

- **Artifacts produced:**
  - `docs/specs/NNN-<slug>.md` — User-facing behavior, protocol contracts, edge cases, acceptance criteria (from [SPEC_TEMPLATE.md](templates/SPEC_TEMPLATE.md)).
  - `docs/adr/NNNN-<slug>.md` — Architectural Decision Record when selecting libraries, memory budgets, concurrency patterns, or protocol strategies (from [ADR_TEMPLATE.md](templates/ADR_TEMPLATE.md)).
  - `docs/plans/NNN-<slug>.md` — Step-by-step implementation checklist with exact file paths, unit tests, and verification criteria (from [PLAN_TEMPLATE.md](templates/PLAN_TEMPLATE.md)).
- **Rule:** No production files in `src/`, `lib/`, or `include/` are edited during Planning.
- **Exit Gate:** Explicit human approval (plan `Status` transitions from `Proposed` to `Approved`).

## Phase 2: Implementation (`sdlc-implement`)

**Goal:** Execute an approved plan in small, verified increments.

- **Practices:**
  - Place hardware-independent protocol/routing/state logic in `lib/` and cover it with Unity tests in `test/test_native/`.
  - Place ESP32-C3 hardware drivers and networking glue in `src/`.
  - Update checkboxes in `docs/plans/NNN-<slug>.md` as each task finishes.
  - Stop and ask before deviating from the approved plan.
- **Exit Gate:**
  1. `pio test -e native` passes with zero failures.
  2. `pio run -e esp32-2424s012c` builds cleanly and reports RAM/Flash usage.
  3. Verification Log in the plan file is updated, and any on-device QA checks are listed.

## Suggested Milestones

To build BikeBridge incrementally with manageable risk:

1. **M1 — DIRCON Protocol Core (`lib/dircon`)**: Pure C++ DIRCON frame parser/serializer, service discovery response builder, and host unit tests.
2. **M2 — Wi-Fi + mDNS + DIRCON TCP Server (`src/`)**: Connect ESP32-C3 to Wi-Fi, advertise `_wahoo-fitness-tnp._tcp`, accept client TCP connections on port `36866`, and respond to DIRCON discovery with a simulated trainer.
3. **M3 — NimBLE Cycling Client & Bridge Core (`lib/bridge_core` + `src/`)**: Scan/connect to BLE cycling equipment (FTMS / CPS / HRS / CSCS) and bridge GATT read/write/notify traffic to DIRCON.
4. **M4 — Round Display & Touch UI (GC9A01 + CST816S)**: Live status gauge/screen, Wi-Fi/BLE connection status, touch navigation, and device selection/pairing UX.
5. **M5 — Persistence, Provisioning & Polish**: NVS settings (Wi-Fi credentials, remembered BLE devices), reconnection resilience, backlight dimming, and OTA updates.
