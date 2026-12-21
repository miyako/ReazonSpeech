#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rsn {

// Streaming band-limited resampler (windowed-sinc, 32 taps). Input is mono
// float32. The default tap count favours quality at 44.1/48 kHz sources while
// remaining cheap enough for real-time microphone use.
class Resampler {
 public:
  Resampler(int input_rate, int output_rate);

  bool identity() const { return identity_; }
  int input_rate() const { return input_rate_; }
  int output_rate() const { return output_rate_; }

  void process(const float* input, size_t count, std::vector<float>& output);
  // Emits the remaining tail; the resampler must not be reused afterwards
  // unless reset() is called.
  void flush(std::vector<float>& output);
  void reset();

 private:
  void drain(std::vector<float>& output, bool flushing);

  int input_rate_;
  int output_rate_;
  bool identity_;
  int taps_;
  double ratio_;
  std::vector<float> kernel_table_;  // taps_ * kPhases coefficients
  std::vector<float> history_;
  int64_t history_start_ = 0;  // input index of history_[0]
  int64_t next_output_ = 0;    // next output sample index
  bool finished_ = false;
};

}  // namespace rsn
