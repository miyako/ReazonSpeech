#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "common/errors.hpp"

namespace rsn {

struct AudioDeviceInfo {
  int index = -1;
  std::string name;
  bool is_default = false;
  int max_channels = 0;
};

// Enumerates capture devices of the default backend. Never opens the device.
std::vector<AudioDeviceInfo> list_input_devices(std::string& error);

// Microphone permission state on the current platform.
struct PermissionState {
  std::string status;  // granted | denied | undetermined | unknown | unsupported
  std::string platform;
  std::string detail;
  bool requires_host_entitlement = false;
};

PermissionState microphone_permission(bool request);

// Single-producer/single-consumer float ring buffer between the audio callback
// and the recognition thread.
class AudioRing {
 public:
  explicit AudioRing(size_t capacity);

  void write(const float* samples, size_t count);
  size_t read(float* output, size_t max_count);
  size_t available() const;
  bool overflowed() const { return overflowed_.load(std::memory_order_relaxed); }
  void reset();

 private:
  std::vector<float> data_;
  size_t mask_ = 0;
  std::atomic<uint64_t> write_{0};
  std::atomic<uint64_t> read_{0};
  std::atomic<bool> overflowed_{false};
};

class MicrophoneCapture {
 public:
  MicrophoneCapture();
  ~MicrophoneCapture();

  MicrophoneCapture(const MicrophoneCapture&) = delete;
  MicrophoneCapture& operator=(const MicrophoneCapture&) = delete;

  // Starts a 16 kHz mono float32 capture stream. `device_index` < 0 selects the
  // system default device.
  bool start(int device_index, int sample_rate, Failure& failure);
  void stop();
  bool running() const;
  std::string device_name() const;

  // Blocks up to `timeout_ms` for captured frames. Returns 0 on timeout.
  size_t read(float* output, size_t max_count, int timeout_ms);
  bool overflowed() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace rsn
