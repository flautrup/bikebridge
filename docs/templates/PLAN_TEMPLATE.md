# Plan NNN: <Title>

- **Status:** Draft | Proposed | Approved | In Progress | Ready for Hardware QA | Done
- **Spec:** `docs/specs/NNN-<slug>.md`
- **Target Branch / Milestone:** M<N>

## 1. Summary

Short overview of the implementation approach and architectural boundaries.

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `lib/...` | Pure C++ (host-testable) | ... |
| `src/...` | ESP32-C3 adapter | ... |
| `test/test_native/...` | Unit tests | ... |

## 3. Resource Budget Check

- **New dependencies:** (none / list libraries)
- **Estimated RAM / Flash impact:** ...

## 4. Tasks

- [ ] **Task 1:** <Clear, small, verifiable step>
  - Files: ...
  - Tests: ...
- [ ] **Task 2:** <Next step>
  - Files: ...
  - Tests: ...

## 5. Test & Verification Strategy

- **Host unit tests (`pio test -e native`):** List test cases.
- **Firmware build (`pio run -e esp32-2424s012c`):** Expected clean build + memory budget check.
- **Manual Hardware QA (on `esp32-2424S012C`):** Steps to validate on device.

## 6. Verification Log

*(Filled in during the Implementation Phase before marking Done.)*

- `pio test -e native`: Pending
- `pio run -e esp32-2424s012c`: Pending
- Flash / RAM usage: Pending
- Hardware QA: Pending
