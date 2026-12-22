#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common/errors.hpp"

namespace rsn {

struct WavInfo {
  int sample_rate = 0;
  int channels = 0;
  int bits_per_sample = 0;
  int format_tag = 0;  // 1 = PCM, 3 = IEEE float, 0xFFFE = extensible
  bool is_float = false;
  int64_t frames = 0;
  double duration_seconds = 0.0;
  std::string codec_name() const;
};

struct AudioBuffer {
  std::vector<float> samples;  // mono float32 at sample_rate
  int sample_rate = 16000;

  int64_t frames() const { return static_cast<int64_t>(samples.size()); }
  double duration_seconds() const {
    return sample_rate > 0 ? static_cast<double>(samples.size()) / sample_rate : 0.0;
  }
};

// The error for a recording longer than `max_seconds`.
Failure audio_too_long(const std::string& path, double max_seconds);

// Decodes a RIFF/WAVE file to mono float32 at `target_rate`. Multi-channel input
// is averaged down and other sample rates are band-limited resampled. Memory is
// bounded by `max_seconds` (an explicit, reported limit rather than silent
// truncation).
bool read_wav_mono(const std::string& path, int target_rate, AudioBuffer& output,
                   WavInfo& info, Failure& failure, double max_seconds = 3600.0);

}  // namespace rsn
