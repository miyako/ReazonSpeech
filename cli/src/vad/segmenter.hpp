#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "common/errors.hpp"

namespace rsn {

struct SegmenterConfig {
  std::string vad_model;
  int sample_rate = 16000;
  int window_size = 512;
  float threshold = 0.5f;
  int min_silence_ms = 500;   // trailing silence that closes an utterance
  int pre_roll_ms = 300;      // audio kept before the detected speech onset
  int post_roll_ms = 300;     // audio kept after the detected speech offset
  int min_utterance_ms = 250; // shorter utterances are discarded
  int max_utterance_ms = 30000;
  float min_speech_duration = 0.25f;
};

struct SegmenterEvents {
  bool speech_started = false;
  bool speech_ended = false;
  int64_t speech_start_ms = 0;
  int64_t speech_end_ms = 0;
};

struct Utterance {
  int64_t start_ms = 0;
  int64_t end_ms = 0;
  std::vector<float> samples;
  bool truncated = false;  // forced split at max_utterance_ms
  bool dropped = false;    // shorter than min_utterance_ms; no inference
};

// Splits a mono 16 kHz stream into utterances with Silero VAD. Timestamps come
// from VAD boundaries only; no audio is decoded between them.
class Segmenter {
 public:
  Segmenter();
  ~Segmenter();
  Segmenter(const Segmenter&) = delete;
  Segmenter& operator=(const Segmenter&) = delete;

  bool load(const SegmenterConfig& config, Failure& failure);

  void accept(const float* samples, size_t count, std::vector<SegmenterEvents>& events,
              std::vector<Utterance>& utterances);

  // Emits the utterance that is still open, if any.
  void flush(std::vector<SegmenterEvents>& events, std::vector<Utterance>& utterances);

  bool speech_active() const;
  int64_t current_start_ms() const;
  size_t current_sample_count() const;
  std::vector<float> current_samples() const;
  const SegmenterConfig& config() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace rsn
