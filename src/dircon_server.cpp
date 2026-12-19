#include "dircon_server.h"

#include <Arduino.h>

namespace bikebridge::net {
namespace {

constexpr std::size_t kSocketReadChunkBytes = 128;

}  // namespace

DirconServer::DirconServer(dircon::Session& session, AfterFrameCallback on_after_frame,
                           void* after_frame_ctx)
    : session_(session),
      on_after_frame_(on_after_frame),
      after_frame_ctx_(after_frame_ctx),
      server_(dircon::kDefaultTcpPort, 2) {}

void DirconServer::Begin(uint16_t port) {
  if (listening_) {
    return;
  }
  server_.begin(port, 1);
  server_.setNoDelay(true);
  listening_ = true;
  Serial.printf("[dircon] TCP server listening on port %u\n", port);
}

void DirconServer::Stop() {
  DisconnectClient("server stopped");
  if (listening_) {
    server_.stop();
    listening_ = false;
    Serial.println("[dircon] TCP server stopped");
  }
}

bool DirconServer::IsClientConnected() {
  if (client_active_ && !client_.connected()) {
    DisconnectClient("peer closed");
  }
  return client_active_;
}

void DirconServer::DisconnectClient(const char* reason) {
  if (client_active_ || client_) {
    Serial.printf("[dircon] Client disconnected (%s)\n", reason);
    client_.stop();
  }
  client_active_ = false;
  decoder_.Reset();
  session_.Reset();
}

void DirconServer::Poll() {
  if (!listening_) {
    return;
  }

  // Replace stale/previous client if a new DIRCON client connects.
  if (server_.hasClient()) {
    WiFiClient incoming = server_.accept();
    if (incoming) {
      if (client_active_) {
        DisconnectClient("replaced by new connection");
      }
      client_ = incoming;
      client_.setNoDelay(true);
      client_active_ = true;
      decoder_.Reset();
      session_.Reset();
      Serial.printf("[dircon] Client connected from %s:%u\n",
                    client_.remoteIP().toString().c_str(), client_.remotePort());
    }
  }

  if (!client_active_) {
    return;
  }

  if (!client_.connected()) {
    DisconnectClient("peer closed");
    return;
  }

  std::array<uint8_t, kSocketReadChunkBytes> rx_chunk{};
  while (client_active_ && client_.available() > 0) {
    const int avail = client_.available();
    const std::size_t to_read =
        static_cast<std::size_t>(avail) < rx_chunk.size() ? static_cast<std::size_t>(avail)
                                                          : rx_chunk.size();
    const int n = client_.read(rx_chunk.data(), to_read);
    if (n <= 0) {
      break;
    }

    std::size_t offset = 0;
    const std::size_t read_len = static_cast<std::size_t>(n);
    while (client_active_ && offset < read_len) {
      const std::size_t pushed = decoder_.Push({rx_chunk.data() + offset, read_len - offset});
      if (pushed == 0) {
        DisconnectClient("rx buffer full");
        return;
      }
      offset += pushed;
      ProcessDecodedFrames();
    }
  }
}

void DirconServer::ProcessDecodedFrames() {
  dircon::DecodedFrame frame{};
  while (client_active_) {
    const dircon::DecodeStatus status = decoder_.NextFrame(frame);
    if (status == dircon::DecodeStatus::kIncomplete) {
      return;
    }
    if (status == dircon::DecodeStatus::kPayloadTooLarge) {
      DisconnectClient("oversized frame");
      return;
    }

    ++rx_frames_;
    const std::size_t resp_len = session_.HandleFrame(frame, {tx_buf_.data(), tx_buf_.size()});
    if (resp_len > 0) {
      const std::size_t written = client_.write(tx_buf_.data(), resp_len);
      if (written != resp_len) {
        DisconnectClient("tx write failed");
        return;
      }
      ++tx_frames_;
    }

    if (on_after_frame_ != nullptr) {
      on_after_frame_(after_frame_ctx_);
    }
  }
}

bool DirconServer::SendNotification(const dircon::Uuid128& char_uuid,
                                    dircon::ConstByteSpan value) {
  if (!IsClientConnected()) {
    return false;
  }
  const std::size_t n =
      session_.BuildNotification(char_uuid, value, {tx_buf_.data(), tx_buf_.size()});
  if (n == 0) {
    return false;
  }
  const std::size_t written = client_.write(tx_buf_.data(), n);
  if (written != n) {
    DisconnectClient("notification tx failed");
    return false;
  }
  ++tx_frames_;
  return true;
}

}  // namespace bikebridge::net
