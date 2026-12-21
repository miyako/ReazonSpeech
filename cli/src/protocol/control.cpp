#include "protocol/control.hpp"

#include <chrono>
#include <cstdio>
#include <iostream>

#include "common/utils.hpp"

namespace rsn {

ControlReader::ControlReader() = default;

ControlReader::~ControlReader() { stop(); }

void ControlReader::start() {
  if (thread_.joinable()) {
    return;
  }
  thread_ = std::thread([this] { read_loop(); });
}

void ControlReader::stop() {
  {
    std::lock_guard<std::mutex> guard(mutex_);
    stopped_ = true;
  }
  condition_.notify_all();
  if (thread_.joinable()) {
    // The reader thread may still be blocked on stdin; detaching keeps shutdown
    // bounded. Process exit closes the descriptor.
    thread_.detach();
  }
}

void ControlReader::push(ControlMessage message) {
  {
    std::lock_guard<std::mutex> guard(mutex_);
    queue_.push_back(std::move(message));
  }
  condition_.notify_one();
}

void ControlReader::read_loop() {
  std::string line;
  while (true) {
    {
      std::lock_guard<std::mutex> guard(mutex_);
      if (stopped_) {
        return;
      }
    }
    if (!std::getline(std::cin, line)) {
      {
        std::lock_guard<std::mutex> guard(mutex_);
        eof_ = true;
      }
      ControlMessage message;
      message.eof = true;
      push(std::move(message));
      return;
    }
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (trim(line).empty()) {
      continue;
    }
    ControlMessage message;
    message.raw = line;
    try {
      message.value = nlohmann::json::parse(line);
      if (!message.value.is_object()) {
        message.malformed = true;
      }
    } catch (const std::exception&) {
      message.malformed = true;
    }
    push(std::move(message));
  }
}

bool ControlReader::poll(ControlMessage& message, int timeout_ms) {
  std::unique_lock<std::mutex> lock(mutex_);
  if (queue_.empty()) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    if (!condition_.wait_until(lock, deadline, [this] { return !queue_.empty(); })) {
      return false;
    }
  }
  message = std::move(queue_.front());
  queue_.pop_front();
  return true;
}

bool ControlReader::drained() const {
  std::lock_guard<std::mutex> guard(mutex_);
  return eof_ && queue_.empty();
}

}  // namespace rsn
