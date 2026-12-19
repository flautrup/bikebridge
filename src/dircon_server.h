#pragma once

#include <WiFi.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "dircon/protocol.h"
#include "dircon/session.h"
#include "dircon/uuid.h"

namespace bikebridge::net {

using AfterFrameCallback = void (*)(void* ctx);

// Non-blocking TCP server bridging a single active DIRCON client to dircon::Session.
class DirconServer {
 public:
  explicit DirconServer(dircon::Session& session, AfterFrameCallback on_after_frame = nullptr,
                        void* after_frame_ctx = nullptr);

  void Begin(uint16_t port = dircon::kDefaultTcpPort);
  void Stop();

  // Accepts new connections, drains incoming bytes, dispatches DIRCON frames, and cleans up
  // disconnected clients without blocking.
  void Poll();

  // Sends an unsolicited 0x06 notification if a client is connected and subscribed to char_uuid.
  bool SendNotification(const dircon::Uuid128& char_uuid, dircon::ConstByteSpan value);

  // Cleanly disconnects the active DIRCON client (if any) and resets session subscriptions.
  void DisconnectClient(const char* reason = "gatt changed");

  bool IsListening() const { return listening_; }
  bool IsClientConnected();
  uint32_t RxFrameCount() const { return rx_frames_; }
  uint32_t TxFrameCount() const { return tx_frames_; }

 private:
  void ProcessDecodedFrames();

  dircon::Session& session_;
  AfterFrameCallback on_after_frame_ = nullptr;
  void* after_frame_ctx_ = nullptr;

  WiFiServer server_;
  WiFiClient client_;
  bool listening_ = false;
  bool client_active_ = false;

  dircon::FrameDecoder decoder_{};
  std::array<uint8_t, dircon::kMaxFrameBytes> tx_buf_{};
  uint32_t rx_frames_ = 0;
  uint32_t tx_frames_ = 0;
};

}  // namespace bikebridge::net
