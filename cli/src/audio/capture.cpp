#include "audio/capture.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

namespace rsn {
namespace {

size_t next_power_of_two(size_t value) {
  size_t result = 1;
  while (result < value) {
    result <<= 1;
  }
  return result;
}

struct ContextGuard {
  ma_context context{};
  bool ready = false;

  bool init() {
    const ma_context_config config = ma_context_config_init();
    if (ma_context_init(nullptr, 0, &config, &context) != MA_SUCCESS) {
      return false;
    }
    ready = true;
    return true;
  }

  ~ContextGuard() {
    if (ready) {
      ma_context_uninit(&context);
    }
  }
};

}  // namespace

AudioRing::AudioRing(size_t capacity) {
  const size_t power = next_power_of_two(std::max<size_t>(capacity, 1024));
  data_.assign(power, 0.0f);
  mask_ = power - 1;
}

void AudioRing::reset() {
  write_.store(0, std::memory_order_relaxed);
  read_.store(0, std::memory_order_relaxed);
  overflowed_.store(false, std::memory_order_relaxed);
}

void AudioRing::write(const float* samples, size_t count) {
  uint64_t read_index = read_.load(std::memory_order_acquire);
  uint64_t write_index = write_.load(std::memory_order_relaxed);
  const size_t capacity = data_.size();
  for (size_t i = 0; i < count; ++i) {
    if (write_index - read_index >= capacity) {
      // The consumer stalled: drop the oldest frame instead of blocking the
      // realtime callback, and report the overflow to the session.
      read_index = write_index - capacity + 1;
      read_.store(read_index, std::memory_order_release);
      overflowed_.store(true, std::memory_order_relaxed);
    }
    data_[static_cast<size_t>(write_index) & mask_] = samples[i];
    ++write_index;
  }
  write_.store(write_index, std::memory_order_release);
}

size_t AudioRing::read(float* output, size_t max_count) {
  const uint64_t write_index = write_.load(std::memory_order_acquire);
  uint64_t read_index = read_.load(std::memory_order_relaxed);
  size_t count = 0;
  while (read_index != write_index && count < max_count) {
    output[count++] = data_[static_cast<size_t>(read_index) & mask_];
    ++read_index;
  }
  read_.store(read_index, std::memory_order_release);
  return count;
}

size_t AudioRing::available() const {
  const uint64_t write_index = write_.load(std::memory_order_acquire);
  const uint64_t read_index = read_.load(std::memory_order_acquire);
  return static_cast<size_t>(write_index - read_index);
}

struct MicrophoneCapture::Impl {
  ContextGuard guard;
  ma_device device{};
  bool device_ready = false;
  bool running = false;
  AudioRing ring{16000 * 8};
  std::string device_name;
  std::mutex mutex;
  std::condition_variable condition;

  static void on_data(ma_device* device, void* output, const void* input, ma_uint32 frames) {
    Impl* self = static_cast<Impl*>(device->pUserData);
    if (self == nullptr || input == nullptr || frames == 0) {
      return;
    }
    self->ring.write(static_cast<const float*>(input), frames);
    {
      std::lock_guard<std::mutex> guard(self->mutex);
    }
    self->condition.notify_one();
  }
};

MicrophoneCapture::MicrophoneCapture() : impl_(new Impl()) {}

MicrophoneCapture::~MicrophoneCapture() { stop(); }

std::vector<AudioDeviceInfo> list_input_devices(std::string& error) {
  std::vector<AudioDeviceInfo> devices;
  ContextGuard guard;
  if (!guard.init()) {
    error = "cannot initialize the audio backend";
    return devices;
  }
  ma_device_info* capture_devices = nullptr;
  ma_uint32 capture_count = 0;
  ma_device_info* playback_devices = nullptr;
  ma_uint32 playback_count = 0;
  if (ma_context_get_devices(&guard.context, &playback_devices, &playback_count,
                             &capture_devices, &capture_count) != MA_SUCCESS) {
    error = "cannot enumerate audio devices";
    return devices;
  }
  for (ma_uint32 i = 0; i < capture_count; ++i) {
    AudioDeviceInfo info;
    info.index = static_cast<int>(i);
    info.name = capture_devices[i].name;
    info.is_default = capture_devices[i].isDefault != 0;
    info.max_channels = capture_devices[i].nativeDataFormatCount > 0
                            ? static_cast<int>(capture_devices[i].nativeDataFormats[0].channels)
                            : 0;
    devices.push_back(info);
  }
  return devices;
}

bool MicrophoneCapture::start(int device_index, int sample_rate, Failure& failure) {
  stop();
  impl_->ring.reset();
  if (!impl_->guard.ready && !impl_->guard.init()) {
    failure = fail(errors::kAudioOpenFailed, "cannot initialize the audio backend");
    return false;
  }

  ma_device_config config = ma_device_config_init(ma_device_type_capture);
  config.capture.format = ma_format_f32;
  config.capture.channels = 1;
  config.sampleRate = static_cast<ma_uint32>(sample_rate);
  config.periodSizeInFrames = 480;
  config.performanceProfile = ma_performance_profile_low_latency;
  config.dataCallback = &Impl::on_data;
  config.pUserData = impl_.get();

  ma_device_info* capture_devices = nullptr;
  ma_uint32 capture_count = 0;
  ma_device_info* playback_devices = nullptr;
  ma_uint32 playback_count = 0;
  ma_context_get_devices(&impl_->guard.context, &playback_devices, &playback_count,
                         &capture_devices, &capture_count);

  if (device_index >= 0) {
    if (capture_devices == nullptr || static_cast<ma_uint32>(device_index) >= capture_count) {
      failure = fail(errors::kAudioDeviceNotFound,
                     "no input device with index " + std::to_string(device_index),
                     {{"device_index", device_index}});
      return false;
    }
    config.capture.pDeviceID = &capture_devices[device_index].id;
    impl_->device_name = capture_devices[device_index].name;
  } else {
    const char* default_name = ma_get_backend_name(impl_->guard.context.backend);
    impl_->device_name = default_name != nullptr ? default_name : "default";
    for (ma_uint32 i = 0; i < capture_count; ++i) {
      if (capture_devices[i].isDefault != 0) {
        impl_->device_name = capture_devices[i].name;
        break;
      }
    }
  }

  const ma_result init_result = ma_device_init(&impl_->guard.context, &config, &impl_->device);
  if (init_result != MA_SUCCESS) {
    failure = fail(errors::kAudioOpenFailed,
                   std::string("cannot open the microphone: ") + ma_result_description(init_result),
                   {{"backend", ma_get_backend_name(impl_->guard.context.backend)}});
    return false;
  }
  impl_->device_ready = true;
  const ma_result start_result = ma_device_start(&impl_->device);
  if (start_result != MA_SUCCESS) {
    failure = fail(errors::kAudioOpenFailed,
                   std::string("cannot start the microphone: ") +
                       ma_result_description(start_result),
                   {{"backend", ma_get_backend_name(impl_->guard.context.backend)}});
    ma_device_uninit(&impl_->device);
    impl_->device_ready = false;
    return false;
  }
  impl_->running = true;
  return true;
}

void MicrophoneCapture::stop() {
  if (impl_->device_ready) {
    ma_device_stop(&impl_->device);
    ma_device_uninit(&impl_->device);
    impl_->device_ready = false;
  }
  impl_->running = false;
  impl_->condition.notify_all();
}

bool MicrophoneCapture::running() const { return impl_->running; }

std::string MicrophoneCapture::device_name() const { return impl_->device_name; }

size_t MicrophoneCapture::read(float* output, size_t max_count, int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (true) {
    const size_t count = impl_->ring.read(output, max_count);
    if (count > 0) {
      return count;
    }
    std::unique_lock<std::mutex> lock(impl_->mutex);
    impl_->condition.wait_until(lock, deadline, [this] { return impl_->ring.available() > 0; });
    if (std::chrono::steady_clock::now() >= deadline) {
      return impl_->ring.read(output, max_count);
    }
  }
}

bool MicrophoneCapture::overflowed() const { return impl_->ring.overflowed(); }

}  // namespace rsn
