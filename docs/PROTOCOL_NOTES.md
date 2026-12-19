# Protocol Reference — Wahoo Direct Connect (DIRCON) & Cycling BLE

> **Note:** Wahoo has not published an official public specification for Direct Connect (DIRCON / WFTNP). The wire contract below is cross-checked against community reverse-engineered specs (`wahoo-fitness-tnp`) and Zwift-proven implementations (`qdomyos-zwift`), implemented in `lib/dircon/`, and validated by unit tests in `test/test_native/`. On-device validation against **Zwift** with a **Tacx Neo 2T** and **Wahoo** HR strap is planned in M2–M3.

## 1. Wahoo Direct Connect (DIRCON / WFTNP)

DIRCON encapsulates Bluetooth Low Energy (BLE) GATT operations over a local TCP/IP connection, allowing training applications to communicate with cycling equipment over Wi-Fi/Ethernet without local BLE radio interference.

### Discovery (mDNS / DNS-SD)

- **Service Type:** `_wahoo-fitness-tnp._tcp`
- **Transport & Port:** TCP port `36866` (`TCP_NODELAY` and `TCP_KEEPALIVE` recommended)
- **TXT Records:**
  - `ble-service-uuids`: Comma-separated list of advertised BLE GATT Service UUIDs (e.g., `1826,180d` or full 128-bit `00001826-0000-1000-8000-00805F9B34FB,...`; see `lib/dircon/include/dircon/mdns_format.h`).
  - `mac-address`: Uppercase hyphen-separated MAC address (`AA-BB-CC-DD-EE-FF`).
  - `serial-number`: Device serial identifier string.

### Transport & Framing

- **Packet header (6 bytes, big-endian payload length):**
  - Byte `0`: **Version** (`0x01`)
  - Byte `1`: **Message Identifier** (`0x01`..`0x06`)
  - Byte `2`: **Sequence Number** (`uint8_t`, echoed from request to response; `0x00` for unsolicited `0x06` notifications)
  - Byte `3`: **Response Code** (`0x00` in requests; `ResponseCode` in responses)
  - Bytes `4..5`: **Payload Length** (`uint16_t`, big-endian / network byte order)
  - Bytes `6..(6 + length - 1)`: **Payload** (always `0` bytes when `response_code != 0x00`)

### Message Identifiers & Payload Layouts

| Message ID | Operation | Request Payload | Success Response Payload |
| :---: | :--- | :--- | :--- |
| `0x01` | Discover Services | *(0 bytes)* | `16 * N` bytes (`N` × 128-bit Service UUID) |
| `0x02` | Discover Characteristics | `Service UUID (16B)` | `Service UUID (16B)` + `N` × `[Char UUID (16B) + Props (1B)]` |
| `0x03` | Read Characteristic | `Char UUID (16B)` | `Char UUID (16B)` + `Value (M bytes)` |
| `0x04` | Write Characteristic | `Char UUID (16B)` + `Value (M bytes)` | `Char UUID (16B)` + optional response bytes (`0` bytes default) |
| `0x05` | Enable / Disable Notifications | `Char UUID (16B)` + `Enable (1B: 0/1)` | `Char UUID (16B)` |
| `0x06` | Unsolicited Notification *(Server → Client)* | *(N/A)* | `seq = 0`, `resp = 0`, `Char UUID (16B)` + `Value (M bytes)` |

### Response Codes (`Byte 3`)

| Code | Name | Meaning |
| :---: | :--- | :--- |
| `0x00` | `kSuccess` | Success (also sent in all client requests) |
| `0x01` | `kUnknownMessageType` | Unsupported message identifier |
| `0x02` | `kUnexpectedError` | Malformed payload or internal failure |
| `0x03` | `kServiceNotFound` | Requested Service UUID is not registered |
| `0x04` | `kCharacteristicNotFound` | Requested Characteristic UUID is not registered |
| `0x05` | `kCharacteristicOperationNotSupported` | Read/Write/Notify attempted without required DIRCON property flag |
| `0x06` | `kCharacteristicWriteFailed` | Downstream write handler rejected or failed the write |
| `0x07` | `kUnknownProtocol` | Unsupported DIRCON protocol version (`version != 0x01`) |

### UUID Byte Order & Characteristic Properties

- **128-bit UUID Wire Order:** DIRCON transmits 128-bit UUIDs as 16 raw bytes in standard **left-to-right (big-endian)** order (unlike BLE ATT little-endian). Standard 16-bit Bluetooth SIG UUIDs (`0xXXXX`) expand into `00 00 XX XX 00 00 10 00 80 00 00 80 5F 9B 34 FB`.
- **Characteristic Values:** Multi-byte GATT characteristic values inside Read/Write/Notification payloads remain in **BLE little-endian** format.
- **DIRCON Property Flags (Distinct from BLE GATT!):**

| DIRCON Flag | Operation | Corresponding BLE GATT Flag(s) |
| :---: | :--- | :--- |
| `0x01` | `READ` | `0x02` (Read) |
| `0x02` | `WRITE` | `0x04` (Write Without Response) \| `0x08` (Write) |
| `0x04` | `NOTIFY` | `0x10` (Notify) |
| `0x08` | `INDICATE` | `0x20` (Indicate — accepted by `0x05` Enable Notifications; delivered over TCP as `0x06`) |

Use `bikebridge::dircon::char_prop::FromBleGattProperties()` when populating `GattTable` from NimBLE in M3.

## 2. Target BLE Cycling GATT Profiles (Tacx Neo 2T + Wahoo HR Strap)

| Profile | Service UUID | Typical Characteristics | Role in Bridge |
| :--- | :---: | :--- | :--- |
| **Fitness Machine Service (FTMS)** | `0x1826` | Feature (`0x2ACC`), Indoor Bike Data (`0x2AD2`), Training Status (`0x2AD3`), Resistance Range (`0x2AD6`), Power Range (`0x2AD8`), Control Point (`0x2AD9`, Write + Indicate), Status (`0x2ADA`) | Primary Tacx Neo 2T telemetry + Zwift ERG/SIM resistance control |
| **Cycling Power Service (CPS)** | `0x1818` | Measurement (`0x2A63`), Feature (`0x2A65`), Sensor Location (`0x2A5D`), Control Point (`0x2A66`) | Optional power & crank/wheel revolutions |
| **Heart Rate Service (HRS)** | `0x180D` | Measurement (`0x2A37`), Body Sensor Location (`0x2A38`) | Wahoo HR strap BPM & RR-intervals (combined on the same DIRCON server) |
| **Cycling Speed & Cadence (CSCS)** | `0x1816` | Measurement (`0x2A5B`), Feature (`0x2A5C`) | Optional wheel & crank revolutions |
| **Device Information (DIS)** | `0x180A` | Manufacturer (`0x2A29`), Model (`0x2A24`), Serial (`0x2A25`), Firmware (`0x2A26`), Hardware (`0x2A27`) | Read-only device metadata |
| **Battery Service (BAS)** | `0x180F` | Battery Level (`0x2A19`) | Optional sensor battery telemetry |
| **Tacx FE-C over BLE** | `6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E` | TX Notify (`6E40FEC2-...`), RX Write (`6E40FEC3-...`) | **Confirmed on Tacx Neo 2T** (no `0x1826` FTMS in Neo 2T GATT table); BikeBridge translates ANT+ FE-C Pages `0x10`/`0x19` ↔ FTMS `0x2AD2` and FTMS `0x2AD9` ↔ FE-C Pages `0x30`/`0x31`/`0x33` |

### Verified Tacx Neo 2T GATT Table & FE-C ↔ FTMS Translation

Observed directly on hardware: the **Tacx Neo 2T** exposes `0x1816` (CSCS), `0x1818` (CPS), `6E40FEC1-...` (Tacx FE-C over BLE), and `0x180A` (DIS), without `0x1826` (FTMS).

- **13-byte ANT+ Serial Frame:** `{0xA4, 0x09, 0x4E, 0x05, page[0..7], xor_checksum}` (`xor_checksum = XOR(bytes[0..11])`).
- **Telemetry (`6E40FEC2` Notify → FTMS `0x2AD2`):**
  - Page `0x10` (General FE): `speed_mm_s = LE16(bytes[8..9])` → `speed_kmh_x100 = speed_mm_s * 36 / 100`.
  - Page `0x19` (Specific Trainer): `cadence_rpm = bytes[6]`, `power_w = bytes[9] | ((bytes[10] & 0x0F) << 8)` → emits 8-byte FTMS Indoor Bike Data (`flags = 0x0044`).
- **Control (`0x2AD9` Write → `6E40FEC3` Write Without Response):**
  - `0x05` Target Power (ERG) → Page `0x31` (`watts * 4` LE at bytes `10..11`).
  - `0x11` Indoor Bike Sim (SIM) → Page `0x33` (`0x4E20 + grade_x100` LE at bytes `9..10`, `crr` at byte `11`).
  - `0x04` Target Resistance → Page `0x30` (`0.5%` steps at byte `11`).
  - Client disconnect / Reset (`0x01`) → Page `0x33` flat `0.00%` (`0x4E20`, `crr = 0xFF`).

### 1:1 Raw BLE-to-DIRCON Pass-Through & Zwift Virtual Shifting (`0xFC82`)

In M5 default **`RAW 1:1`** mode (`core::BridgeMode::kRawPassthrough`), BikeBridge mirrors the connected trainer's real BLE GATT table (excluding `0x1800` GAP / `0x1801` GATT) merged with the HR strap's `0x180D` HRS directly into `dircon::GattTable` and re-announces mDNS `ble-service-uuids` dynamically (e.g., `1816,1818,6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E,fc82,180d`):

- **Zwift Virtual Shifting (`0xFC82`):**
  - `00000002-19CA-4651-86E5-FA29DCDD09D1` — Async RX (`Notify`, proxied via BLE `subscribe(true)`)
  - `00000003-19CA-4651-86E5-FA29DCDD09D1` — Sync RX (`Write Without Response`, proxied via `writeValue(..., false)`)
  - `00000004-19CA-4651-86E5-FA29DCDD09D1` — Sync TX (BLE `Indicate` via `subscribe(false)`, **advertised as DIRCON `0x04` NOTIFY** because Zwift's DIRCON client only recognizes `0x01`/`0x02`/`0x04` property flags)
  - Payloads up to `128` bytes are forwarded raw in `NotificationQueue` and `dircon::Session`.
- **Fallback Mode (`FTMS`):** Toggling `Mode: RAW` → `Mode: FTMS` on Screen 1 persists `kFtmsTranslated` in NVS (`"bb_cfg"`) and reverts to the M3.1 synthetic `0x1826` FTMS translation table.
