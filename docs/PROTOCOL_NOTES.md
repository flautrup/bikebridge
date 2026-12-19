# Protocol Reference — Wahoo Direct Connect (DIRCON) & Cycling BLE

> **Note:** Wahoo has not published an official public specification for Direct Connect (DIRCON / WFTNP). The notes below reflect community-documented protocol behavior and should be validated against real training apps (e.g., Zwift, TrainerRoad, Wahoo SYSTM, Rouvy) during Planning and Integration QA.

## 1. Wahoo Direct Connect (DIRCON / WFTNP)

DIRCON encapsulates Bluetooth Low Energy (BLE) GATT operations over a local TCP/IP connection, allowing training applications to communicate with cycling equipment over Wi-Fi/Ethernet without local BLE radio interference.

### Discovery (mDNS / DNS-SD)

- **Service Type:** `_wahoo-fitness-tnp._tcp`
- **Transport & Port:** TCP port `36866`
- **TXT Records:**
  - `ble-service-uuids`: Comma-separated list of advertised 16-bit BLE GATT Service UUIDs (e.g., `1826,1818,180d,1816`).
  - `mac-address`: Device identifier formatted as a MAC address (e.g., `AA-BB-CC-DD-EE-FF`).
  - `serial-number`: Device serial identifier string.

### Transport & Framing

- **Connection model:** Typically 1 active training-app TCP client per bridged virtual device (or per TCP server port).
- **Packet header (6 bytes, big-endian length):**
  - Byte `0`: **Version** (`0x01`)
  - Byte `1`: **Message Identifier** (request / response / notification type)
  - Byte `2`: **Sequence Number** (echoed from request to response; `0x00` for unsolicited notifications)
  - Byte `3`: **Response Code** (`0x00` in requests; status/error code in responses)
  - Bytes `4..5`: **Payload Length** (`uint16_t`, big-endian)
  - Bytes `6..(6 + length - 1)`: **Payload** (UUIDs, characteristic flags, GATT values)

### Core DIRCON Message Identifiers (to verify in M1 spec)

| Message ID | Operation |
| :---: | :--- |
| `0x01` | Discover Services |
| `0x02` | Discover Characteristics |
| `0x03` | Read Characteristic |
| `0x04` | Write Characteristic |
| `0x05` | Enable / Disable Characteristic Notifications |
| `0x06` | Unsolicited Characteristic Notification |

UUIDs inside DIRCON payloads use full 128-bit UUID representations (Bluetooth Base UUID `0000XXXX-0000-1000-8000-00805F9B34FB` for standard 16-bit SIG services/characteristics). Exact byte ordering and response code mappings should be locked down and unit-tested in Milestone 1 (`docs/specs/001-dircon-protocol.md`).

## 2. Target BLE Cycling GATT Profiles

| Profile | Service UUID | Typical Characteristics | Role in Bridge |
| :--- | :---: | :--- | :--- |
| **Fitness Machine Service (FTMS)** | `0x1826` | Feature (`0x2ACC`), Indoor Bike Data (`0x2AD2`), Control Point (`0x2AD9`), Status (`0x2ADA`), Supported Resistance/Power Ranges | Bidirectional telemetry + ERG/SIM resistance control |
| **Cycling Power Service (CPS)** | `0x1818` | Measurement (`0x2A63`), Feature (`0x2A65`), Sensor Location (`0x2A5D`) | Notify power & crank/wheel revolutions |
| **Heart Rate Service (HRS)** | `0x180D` | Measurement (`0x2A37`), Body Sensor Location (`0x2A38`) | Notify BPM & RR-intervals |
| **Cycling Speed & Cadence (CSCS)** | `0x1816` | Measurement (`0x2A5B`), Feature (`0x2A5C`) | Notify wheel & crank revolutions |
| **Device Information (DIS)** | `0x180A` | Manufacturer, Model, Serial, Firmware Rev | Read-only device metadata |
| **Battery Service (BAS)** | `0x180F` | Battery Level (`0x2A19`) | Optional telemetry |
