<p align="center">
  <img src="docs/assets/bikebridge-logo.svg" alt="BikeBridge Logo" width="180" />
</p>

# BikeBridge

An **ESP32-C3** microcontroller bridge that connects Bluetooth Low Energy (BLE) cycling equipment (smart trainers, power meters, heart rate monitors, speed/cadence sensors) to **Wahoo Direct Connect (DIRCON)** over Wi-Fi, with a local touchscreen UI on a 1.28" round display.

## Target Hardware

- **Board:** `esp32-2424S012C`
- **Microcontroller:** ESP32-C3 (RISC-V single-core, 4 MB Flash, Wi-Fi + BLE 5)
- **Display:** GC9A01 1.28" Round 240×240 IPS LCD (SPI)
- **Touch:** CST816S Capacitive Touch Controller (I2C)

See [docs/HARDWARE.md](docs/HARDWARE.md) for the GPIO pinout and memory constraints.

## AI SDLC Workflow

This repository is set up for a structured two-phase **AI SDLC** ([docs/SDLC.md](docs/SDLC.md)):

1. **Planning Phase** (`.agents/skills/sdlc-plan`): Scope requirements, write a spec (`docs/specs/`) and/or ADR (`docs/adr/`), produce an implementation plan (`docs/plans/`), and pause for human approval.
2. **Implementation Phase** (`.agents/skills/sdlc-implement`): Execute the approved plan task-by-task with host-side unit tests (`lib/` + `test/test_native/`) and ESP32-C3 firmware compilation checks.

Agent instructions live in [AGENTS.md](AGENTS.md) and `.agents/`.

## Quick Start

Requires [PlatformIO Core](https://platformio.org/) (use `~/.platformio/penv/bin/pio` if your system `pio` package is outdated):

### 1. Test, Build & Flash

```bash
# 1. Run fast host-side unit tests (no ESP32 hardware required)
pio test -e native

# 2. Compile firmware for esp32-2424S012C
pio run -e esp32-2424s012c

# 3. Upload & monitor over USB-CDC
pio run -e esp32-2424s012c -t upload && pio device monitor -e esp32-2424s012c
```

### 2. First-Boot Wi-Fi Setup (Captive Portal)

No Wi-Fi credentials are compiled into the firmware. On first boot (or anytime you tap **Wi-Fi** on the Bridge Status screen):

1. Join the **`BikeBridge-Setup`** Wi-Fi network from your phone or laptop.
2. Open the captive portal popup (or navigate to `http://192.168.4.1`).
3. Pick your 2.4 GHz Wi-Fi network, enter the password, and tap **Save & Connect**. Credentials are saved securely to ESP32 NVS flash and persist across reboots and firmware updates.

## Project Layout

```text
bikebridge/
├── AGENTS.md                       # Root AI agent instructions
├── .agents/
│   ├── rules/                      # Workspace SDLC & ESP32-C3 constraints
│   └── skills/                     # sdlc-plan and sdlc-implement runbooks
├── boards/
│   └── esp32-2424S012C.json        # Custom PlatformIO board definition
├── docs/
│   ├── SDLC.md                     # Two-phase AI SDLC process guide
│   ├── HARDWARE.md                 # esp32-2424S012C pinout & RAM/RF notes
│   ├── PROTOCOL_NOTES.md           # Wahoo DIRCON & BLE GATT reference
│   ├── specs/                      # Feature & milestone specifications
│   ├── plans/                      # Approved implementation plans
│   ├── adr/                        # Architectural Decision Records
│   └── templates/                  # Spec, Plan, and ADR templates
├── include/
│   └── board_esp32_2424s012c.h     # Hardware pin constants
├── lib/
│   ├── dircon/                     # Pure C++ DIRCON protocol logic (host-testable)
│   └── bridge_core/                # Pure C++ routing & state machine (host-testable)
├── src/
│   └── main.cpp                    # ESP32-C3 firmware entrypoint & hardware adapters
├── test/
│   └── test_native/                # Host-side Unity unit tests
└── platformio.ini                  # PlatformIO environments (esp32-2424s012c & native)
```

## License

MIT — see [LICENSE](LICENSE).
