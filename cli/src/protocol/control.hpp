#pragma once

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "json.hpp"

namespace rsn {

struct ControlMessage {
  nlohmann::json value = nullptr;
  std::string raw;
  bool malformed = false;
  bool eof = false;
};

// Reads NDJSON control commands from stdin on a dedicated thread so the audio
// and inference threads never block on the control channel.
class ControlReader {
 public:
  ControlReader();
  ~ControlReader();
  ControlReader(const ControlReader&) = delete;
  ControlReader& operator=(const ControlReader&) = delete;

  void start();
  void stop();

  // Waits up to `timeout_ms` for the next message. Returns false on timeout.
  bool poll(ControlMessage& message, int timeout_ms);

  // True once stdin reached EOF and the queue has been drained.
  bool drained() const;

 private:
  void read_loop();
  void push(ControlMessage message);

  std::thread thread_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::deque<ControlMessage> queue_;
  bool eof_ = false;
  bool stopped_ = false;
};

}  // namespace rsn
