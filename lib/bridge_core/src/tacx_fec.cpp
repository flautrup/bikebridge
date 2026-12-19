#include "bridge_core/tacx_fec.h"

namespace bikebridge::core {
namespace {

constexpr uint8_t kAntSync = 0xA4;
constexpr uint8_t kAntPayloadLen = 0x09;
constexpr uint8_t kAntMsgBroadcast = 0x4E;
constexpr uint8_t kAntChannelFec = 0x05;

constexpr uint8_t kFecPageGeneral = 0x10;
constexpr uint8_t kFecPageTrainer = 0x19;
constexpr uint8_t kFecPageBasicResistance = 0x30;
constexpr uint8_t kFecPageTargetPower = 0x31;
constexpr uint8_t kFecPageTrackResistance = 0x33;

constexpr uint16_t kFecZeroGradeOffset = 0x4E20;  // 20000 = 0.00% (-200.00%..+200.00%)

constexpr uint8_t kFtmsOpRequestControl = 0x00;
constexpr uint8_t kFtmsOpReset = 0x01;
constexpr uint8_t kFtmsOpSetTargetResistance = 0x04;
constexpr uint8_t kFtmsOpSetTargetPower = 0x05;
constexpr uint8_t kFtmsOpStartOrResume = 0x07;
constexpr uint8_t kFtmsOpStopOrPause = 0x08;
constexpr uint8_t kFtmsOpSetIndoorBikeSim = 0x11;
constexpr uint8_t kFtmsOpResponseCode = 0x80;

constexpr uint8_t kFtmsResultSuccess = 0x01;
constexpr uint8_t kFtmsResultNotSupported = 0x02;
constexpr uint8_t kFtmsResultInvalidParam = 0x03;

uint16_t ReadLeUint16(const uint8_t* p) {
  return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                               (static_cast<uint16_t>(p[1]) << 8));
}

int16_t ReadLeInt16(const uint8_t* p) { return static_cast<int16_t>(ReadLeUint16(p)); }

}  // namespace

uint8_t ComputeAntXorChecksum(const uint8_t* data, std::size_t len) {
  uint8_t checksum = 0;
  for (std::size_t i = 0; i < len; ++i) {
    checksum ^= data[i];
  }
  return checksum;
}

bool ValidateTacxFecFrame(dircon::ConstByteSpan frame) {
  if (frame.data == nullptr || frame.size != kTacxFecFrameBytes) {
    return false;
  }
  if (frame.data[0] != kAntSync || frame.data[1] != kAntPayloadLen) {
    return false;
  }
  const uint8_t expected = ComputeAntXorChecksum(frame.data, kTacxFecFrameBytes - 1);
  return frame.data[kTacxFecFrameBytes - 1] == expected;
}

std::size_t EncodeTacxFecTargetPower(uint16_t quarter_watts, dircon::ByteSpan out) {
  if (out.data == nullptr || out.size < kTacxFecFrameBytes) {
    return 0;
  }
  out.data[0] = kAntSync;
  out.data[1] = kAntPayloadLen;
  out.data[2] = kAntMsgBroadcast;
  out.data[3] = kAntChannelFec;
  out.data[4] = kFecPageTargetPower;
  out.data[5] = 0xFF;
  out.data[6] = 0xFF;
  out.data[7] = 0xFF;
  out.data[8] = 0xFF;
  out.data[9] = 0xFF;
  out.data[10] = static_cast<uint8_t>(quarter_watts & 0xFFU);
  out.data[11] = static_cast<uint8_t>((quarter_watts >> 8) & 0xFFU);
  out.data[12] = ComputeAntXorChecksum(out.data, 12);
  return kTacxFecFrameBytes;
}

std::size_t EncodeTacxFecTrackResistance(uint16_t fec_grade, uint8_t rolling_resistance,
                                         dircon::ByteSpan out) {
  if (out.data == nullptr || out.size < kTacxFecFrameBytes) {
    return 0;
  }
  out.data[0] = kAntSync;
  out.data[1] = kAntPayloadLen;
  out.data[2] = kAntMsgBroadcast;
  out.data[3] = kAntChannelFec;
  out.data[4] = kFecPageTrackResistance;
  out.data[5] = 0xFF;
  out.data[6] = 0xFF;
  out.data[7] = 0xFF;
  out.data[8] = 0xFF;
  out.data[9] = static_cast<uint8_t>(fec_grade & 0xFFU);
  out.data[10] = static_cast<uint8_t>((fec_grade >> 8) & 0xFFU);
  out.data[11] = rolling_resistance;
  out.data[12] = ComputeAntXorChecksum(out.data, 12);
  return kTacxFecFrameBytes;
}

std::size_t EncodeTacxFecBasicResistance(uint8_t half_percent, dircon::ByteSpan out) {
  if (out.data == nullptr || out.size < kTacxFecFrameBytes) {
    return 0;
  }
  out.data[0] = kAntSync;
  out.data[1] = kAntPayloadLen;
  out.data[2] = kAntMsgBroadcast;
  out.data[3] = kAntChannelFec;
  out.data[4] = kFecPageBasicResistance;
  out.data[5] = 0xFF;
  out.data[6] = 0xFF;
  out.data[7] = 0xFF;
  out.data[8] = 0xFF;
  out.data[9] = 0xFF;
  out.data[10] = 0xFF;
  out.data[11] = half_percent;
  out.data[12] = ComputeAntXorChecksum(out.data, 12);
  return kTacxFecFrameBytes;
}

void TacxFecBridge::Reset() {
  speed_kmh_x100_ = 0;
  cadence_rpm_x2_ = 0;
  power_watts_ = 0;
}

std::size_t TacxFecBridge::HandleFecNotification(dircon::ConstByteSpan fec_frame,
                                                 dircon::ByteSpan ftms_ibd_out) {
  if (!ValidateTacxFecFrame(fec_frame)) {
    return 0;
  }

  const uint8_t page = fec_frame.data[4];
  if (page == kFecPageGeneral) {
    // Bytes 8..9: speed in 0.001 m/s (0xFFFF = invalid). Convert to 0.01 km/h (* 36 / 100).
    const uint16_t raw_speed_mm_s = ReadLeUint16(fec_frame.data + 8);
    if (raw_speed_mm_s != 0xFFFFU) {
      const uint32_t kmh_x100 = (static_cast<uint32_t>(raw_speed_mm_s) * 36U) / 100U;
      speed_kmh_x100_ = kmh_x100 > 0xFFFFU ? 0xFFFFU : static_cast<uint16_t>(kmh_x100);
    }
    return 0;
  }

  if (page == kFecPageTrainer) {
    // Byte 6: instantaneous cadence in 1 rpm (0xFF = invalid).
    const uint8_t raw_cadence = fec_frame.data[6];
    cadence_rpm_x2_ = (raw_cadence == 0xFFU) ? 0U : static_cast<uint16_t>(raw_cadence * 2U);

    // Byte 9 + low nibble of byte 10: 12-bit instantaneous power in 1 W (0xFFF = invalid).
    const uint16_t raw_power =
        static_cast<uint16_t>(static_cast<uint16_t>(fec_frame.data[9]) |
                              (static_cast<uint16_t>(fec_frame.data[10] & 0x0FU) << 8));
    power_watts_ = (raw_power == 0x0FFFU) ? 0 : static_cast<int16_t>(raw_power);

    return EncodeIndoorBikeData(speed_kmh_x100_, cadence_rpm_x2_, power_watts_, ftms_ibd_out);
  }

  return 0;
}

FtmsToTacxResult TacxFecBridge::TranslateFtmsControlPoint(dircon::ConstByteSpan ftms_write) const {
  FtmsToTacxResult res{};
  if (ftms_write.data == nullptr || ftms_write.size == 0) {
    return res;
  }

  const uint8_t opcode = ftms_write.data[0];
  res.has_ftms_response = true;
  res.ftms_response[0] = kFtmsOpResponseCode;
  res.ftms_response[1] = opcode;
  res.ftms_response[2] = kFtmsResultNotSupported;

  switch (opcode) {
    case kFtmsOpRequestControl:
    case kFtmsOpStartOrResume:
    case kFtmsOpStopOrPause:
      res.ftms_response[2] = kFtmsResultSuccess;
      break;

    case kFtmsOpReset:
      res.has_fec_command =
          (BuildFlatGradeReset({res.fec_frame.data(), res.fec_frame.size()}) == kTacxFecFrameBytes);
      res.ftms_response[2] = kFtmsResultSuccess;
      break;

    case kFtmsOpSetTargetResistance: {
      if (ftms_write.size < 3) {
        res.ftms_response[2] = kFtmsResultInvalidParam;
        break;
      }
      // FTMS target resistance: int16 in 0.1% units (0..1000) -> FE-C 0.5% units (0..200).
      int16_t tenths_pct = ReadLeInt16(ftms_write.data + 1);
      if (tenths_pct < 0) {
        tenths_pct = 0;
      } else if (tenths_pct > 1000) {
        tenths_pct = 1000;
      }
      const uint8_t half_pct = static_cast<uint8_t>(tenths_pct / 5);
      res.has_fec_command =
          (EncodeTacxFecBasicResistance(half_pct, {res.fec_frame.data(), res.fec_frame.size()}) ==
           kTacxFecFrameBytes);
      res.ftms_response[2] = kFtmsResultSuccess;
      break;
    }

    case kFtmsOpSetTargetPower: {
      if (ftms_write.size < 3) {
        res.ftms_response[2] = kFtmsResultInvalidParam;
        break;
      }
      int16_t watts = ReadLeInt16(ftms_write.data + 1);
      if (watts < 0) {
        watts = 0;
      } else if (watts > 2000) {
        watts = 2000;
      }
      const uint16_t quarter_watts = static_cast<uint16_t>(watts * 4);
      res.has_fec_command =
          (EncodeTacxFecTargetPower(quarter_watts, {res.fec_frame.data(), res.fec_frame.size()}) ==
           kTacxFecFrameBytes);
      res.ftms_response[2] = kFtmsResultSuccess;
      break;
    }

    case kFtmsOpSetIndoorBikeSim: {
      if (ftms_write.size < 7) {
        res.ftms_response[2] = kFtmsResultInvalidParam;
        break;
      }
      // FTMS grade: sint16 in 0.01% units; FE-C grade: uint16 offset by +200.00% (0x4E20).
      int32_t grade_x100 = ReadLeInt16(ftms_write.data + 3);
      if (grade_x100 < -20000) {
        grade_x100 = -20000;
      } else if (grade_x100 > 20000) {
        grade_x100 = 20000;
      }
      const uint16_t fec_grade =
          static_cast<uint16_t>(static_cast<int32_t>(kFecZeroGradeOffset) + grade_x100);
      const uint8_t ftms_crr = ftms_write.data[5];
      const uint8_t fec_crr = (ftms_crr == 0U) ? 0xFFU : ftms_crr;
      res.has_fec_command =
          (EncodeTacxFecTrackResistance(fec_grade, fec_crr,
                                         {res.fec_frame.data(), res.fec_frame.size()}) ==
           kTacxFecFrameBytes);
      res.ftms_response[2] = kFtmsResultSuccess;
      break;
    }

    default:
      res.ftms_response[2] = kFtmsResultNotSupported;
      break;
  }

  return res;
}

std::size_t TacxFecBridge::BuildFlatGradeReset(dircon::ByteSpan out) {
  return EncodeTacxFecTrackResistance(kFecZeroGradeOffset, 0xFF, out);
}

}  // namespace bikebridge::core
