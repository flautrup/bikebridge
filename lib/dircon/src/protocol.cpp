#include "dircon/protocol.h"

namespace bikebridge::dircon {

bool IsSupportedVersion(uint8_t version) {
  return version == kProtocolVersion;
}

}  // namespace bikebridge::dircon
