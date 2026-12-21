#include "audio/resampler.hpp"

#include <algorithm>
#include <cmath>

namespace rsn {
namespace {

constexpr int kPhases = 256;
constexpr double kPi = 3.14159265358979323846;

double sinc(double value) {
  if (std::fabs(value) < 1e-9) {
    return 1.0;
  }
  const double angle = kPi * value;
  return std::sin(angle) / angle;
}

}  // namespace

Resampler::Resampler(int input_rate, int output_rate)
    : input_rate_(input_rate),
      output_rate_(output_rate),
      identity_(input_rate == output_rate || input_rate <= 0 || output_rate <= 0),
      taps_(32),
      ratio_(input_rate <= 0 || output_rate <= 0
                 ? 1.0
                 : static_cast<double>(input_rate) / static_cast<double>(output_rate)) {
  if (identity_) {
    return;
  }
  const double cutoff = std::min(1.0, 1.0 / ratio_);
  kernel_table_.assign(static_cast<size_t>(kPhases) * static_cast<size_t>(taps_), 0.0f);
  const int half = taps_ / 2;
  for (int phase = 0; phase < kPhases; ++phase) {
    const double fraction = static_cast<double>(phase) / kPhases;
    double sum = 0.0;
    for (int tap = 0; tap < taps_; ++tap) {
      // Tap `tap` reads input index base + tap - (half - 1), so the interpolation
      // point base + fraction sits at distance zero.
      const double distance = static_cast<double>(tap - (half - 1)) - fraction;
      const double window = 0.5 + 0.5 * std::cos(kPi * distance / static_cast<double>(half));
      const double value = cutoff * sinc(cutoff * distance) * window;
      kernel_table_[static_cast<size_t>(phase) * taps_ + tap] = static_cast<float>(value);
      sum += value;
    }
    if (std::fabs(sum) > 1e-9) {
      const float scale = static_cast<float>(1.0 / sum);
      for (int tap = 0; tap < taps_; ++tap) {
        kernel_table_[static_cast<size_t>(phase) * taps_ + tap] *= scale;
      }
    }
  }
}

void Resampler::reset() {
  history_.clear();
  history_start_ = 0;
  next_output_ = 0;
  finished_ = false;
}

void Resampler::process(const float* input, size_t count, std::vector<float>& output) {
  if (count == 0) {
    return;
  }
  if (identity_) {
    output.insert(output.end(), input, input + count);
    return;
  }
  if (finished_) {
    return;
  }
  history_.insert(history_.end(), input, input + count);
  drain(output, false);
}

void Resampler::flush(std::vector<float>& output) {
  if (identity_ || finished_) {
    return;
  }
  finished_ = true;
  const size_t real_count = history_.size();
  history_.insert(history_.end(), static_cast<size_t>(taps_), 0.0f);
  const int64_t real_end = history_start_ + static_cast<int64_t>(real_count);
  const int half = taps_ / 2;
  while (true) {
    const double position = static_cast<double>(next_output_) * ratio_;
    const int64_t base = static_cast<int64_t>(std::floor(position));
    if (base > real_end - 1) {
      break;
    }
    const double fraction = position - static_cast<double>(base);
    const int phase = std::min(kPhases - 1, static_cast<int>(fraction * kPhases));
    const float* kernel = kernel_table_.data() + static_cast<size_t>(phase) * taps_;
    double accumulator = 0.0;
    for (int tap = 0; tap < taps_; ++tap) {
      const int64_t index = base - half + tap;
      if (index < 0 || index >= real_end) {
        continue;
      }
      const int64_t offset = index - history_start_;
      if (offset < 0 || offset >= static_cast<int64_t>(history_.size())) {
        continue;
      }
      accumulator += static_cast<double>(kernel[tap]) *
                     static_cast<double>(history_[static_cast<size_t>(offset)]);
    }
    output.push_back(static_cast<float>(accumulator));
    ++next_output_;
  }
  history_.clear();
  history_start_ = real_end;
}

void Resampler::drain(std::vector<float>& output, bool flushing) {
  (void)flushing;
  const int half = taps_ / 2;
  const int64_t available_last =
      history_start_ + static_cast<int64_t>(history_.size()) - 1;
  while (true) {
    const double position = static_cast<double>(next_output_) * ratio_;
    const int64_t base = static_cast<int64_t>(std::floor(position));
    if (base + half > available_last) {
      break;
    }
    if (base - half + 1 < history_start_) {
      ++next_output_;
      continue;
    }
    const double fraction = position - static_cast<double>(base);
    const int phase = std::min(kPhases - 1, static_cast<int>(fraction * kPhases));
    const float* kernel = kernel_table_.data() + static_cast<size_t>(phase) * taps_;
    const float* source = history_.data() + static_cast<size_t>(base - half + 1 - history_start_);
    double accumulator = 0.0;
    for (int tap = 0; tap < taps_; ++tap) {
      accumulator += static_cast<double>(kernel[tap]) * static_cast<double>(source[tap]);
    }
    output.push_back(static_cast<float>(accumulator));
    ++next_output_;
  }

  // Drop history that later output samples can no longer reference.
  if (!history_.empty()) {
    const int64_t next_base =
        static_cast<int64_t>(std::floor(static_cast<double>(next_output_) * ratio_));
    const int64_t keep_from = std::max(history_start_, next_base - half + 1);
    const int64_t drop = keep_from - history_start_;
    if (drop > 0 && drop <= static_cast<int64_t>(history_.size())) {
      history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(drop));
      history_start_ = keep_from;
    }
  }
}

}  // namespace rsn
