#include "vad/segmenter.hpp"

#include <algorithm>
#include <optional>

#include "common/logger.hpp"
#include "common/utils.hpp"
#include "sherpa-onnx/c-api/cxx-api.h"

namespace rsn {
namespace {

namespace cxx = sherpa_onnx::cxx;

// Silence added around a closed utterance before inference.
constexpr int kLeadPadMs = 300;
constexpr int kTailPadMs = 200;

int64_t samples_for(int milliseconds, int sample_rate) {
  if (milliseconds <= 0) {
    return 0;
  }
  return (static_cast<int64_t>(milliseconds) * sample_rate) / 1000;
}

int64_t to_ms(int64_t sample, int sample_rate) {
  if (sample_rate <= 0) {
    return 0;
  }
  return (sample * 1000) / sample_rate;
}

}  // namespace

struct Segmenter::Impl {
  SegmenterConfig config;
  std::optional<cxx::VoiceActivityDetector> vad;

  std::vector<float> history;   // audio timeline window
  int64_t history_start = 0;    // absolute index of history.front()
  std::vector<float> pending;   // samples not yet forming a full window
  int64_t processed = 0;        // absolute index of the next unprocessed sample

  bool speech = false;
  int64_t utterance_start = -1;  // absolute index, includes pre-roll
  int64_t last_speech_end = 0;
  int64_t silence_samples = 0;

  int64_t preroll_samples() const { return samples_for(config.pre_roll_ms, config.sample_rate); }
  int64_t postroll_samples() const { return samples_for(config.post_roll_ms, config.sample_rate); }
  int64_t min_silence_samples() const {
    return samples_for(config.min_silence_ms, config.sample_rate);
  }
  int64_t min_utterance_samples() const {
    return samples_for(config.min_utterance_ms, config.sample_rate);
  }
  int64_t max_utterance_samples() const {
    return samples_for(config.max_utterance_ms, config.sample_rate);
  }

  void prune() {
    if (!speech) {
      const int64_t keep_from = std::max<int64_t>(history_start, processed - preroll_samples());
      if (keep_from > history_start) {
        const int64_t drop = std::min<int64_t>(keep_from - history_start,
                                               static_cast<int64_t>(history.size()));
        history.erase(history.begin(), history.begin() + static_cast<std::ptrdiff_t>(drop));
        history_start += drop;
      }
    }
  }

  void close_utterance(bool truncated, std::vector<SegmenterEvents>& events,
                       std::vector<Utterance>& utterances) {
    const int64_t end =
        truncated ? processed
                  : std::min<int64_t>(processed, last_speech_end + postroll_samples());
    const int64_t start = std::max<int64_t>(utterance_start, history_start);
    const int64_t length = end - start;
    Utterance utterance;
    utterance.start_ms = to_ms(start, config.sample_rate);
    utterance.end_ms = to_ms(end, config.sample_rate);
    utterance.truncated = truncated;
    utterance.dropped = !(length >= min_utterance_samples() && length > 0);
    if (!utterance.dropped) {
      // A transducer keeps only a short acoustic context; cuts that start right
      // at a speech onset lose the first mora. Padding both ends with silence
      // restores that context without changing the reported t0/t1.
      const int64_t lead = samples_for(kLeadPadMs, config.sample_rate);
      const int64_t tail = samples_for(kTailPadMs, config.sample_rate);
      utterance.samples.assign(static_cast<size_t>(lead), 0.0f);
      utterance.samples.insert(utterance.samples.end(),
                               history.begin() + static_cast<std::ptrdiff_t>(start - history_start),
                               history.begin() + static_cast<std::ptrdiff_t>(end - history_start));
      utterance.samples.insert(utterance.samples.end(), static_cast<size_t>(tail), 0.0f);
    }
    // Dropped utterances are still reported so the caller can keep utterance
    // identifiers aligned with the speech events it has already emitted.
    utterances.push_back(std::move(utterance));
    SegmenterEvents update;
    update.speech_ended = true;
    update.speech_end_ms = to_ms(last_speech_end, config.sample_rate);
    events.push_back(update);
    speech = false;
    utterance_start = -1;
    silence_samples = 0;
  }
};

Segmenter::Segmenter() : impl_(new Impl()) {}

Segmenter::~Segmenter() = default;

bool Segmenter::load(const SegmenterConfig& config, Failure& failure) {
  Impl& state = *impl_;
  state.config = config;
  if (!is_file(config.vad_model)) {
    failure = fail(errors::kVadLoadFailed,
                   "voice activity detection model not found: " + config.vad_model,
                   {{"path", config.vad_model}});
    return false;
  }
  cxx::VadModelConfig vad_config;
  vad_config.silero_vad.model = config.vad_model;
  vad_config.silero_vad.threshold = config.threshold;
  // The CLI applies its own hangover, so the detector only needs a short
  // internal one to avoid closing an utterance on a single quiet frame.
  vad_config.silero_vad.min_silence_duration = 0.1f;
  vad_config.silero_vad.min_speech_duration = config.min_speech_duration;
  vad_config.silero_vad.window_size = config.window_size;
  vad_config.silero_vad.max_speech_duration =
      static_cast<float>(std::max(1, config.max_utterance_ms)) / 1000.0f;
  vad_config.sample_rate = config.sample_rate;
  vad_config.num_threads = 1;
  vad_config.provider = "cpu";
  try {
    state.vad.emplace(cxx::VoiceActivityDetector::Create(vad_config, 10.0f));
  } catch (const std::exception& error) {
    failure = fail(errors::kVadLoadFailed,
                   std::string("cannot create the voice activity detector: ") + error.what(),
                   {{"path", config.vad_model}});
    return false;
  }
  if (!state.vad) {
    failure = fail(errors::kVadLoadFailed, "the voice activity detector rejected the model",
                   {{"path", config.vad_model}});
    return false;
  }
  state.history.clear();
  state.history_start = 0;
  state.pending.clear();
  state.processed = 0;
  state.speech = false;
  state.utterance_start = -1;
  state.last_speech_end = 0;
  state.silence_samples = 0;
  return true;
}

void Segmenter::accept(const float* samples, size_t count, std::vector<SegmenterEvents>& events,
                       std::vector<Utterance>& utterances) {
  Impl& state = *impl_;
  if (count == 0) {
    return;
  }
  state.history.insert(state.history.end(), samples, samples + count);
  state.pending.insert(state.pending.end(), samples, samples + count);

  const size_t window = static_cast<size_t>(std::max(1, state.config.window_size));
  size_t offset = 0;
  while (state.pending.size() - offset >= window) {
    const float* chunk = state.pending.data() + offset;
    bool detected = false;
    try {
      state.vad->AcceptWaveform(chunk, static_cast<int32_t>(window));
      detected = state.vad->IsDetected();
      if (!state.vad->IsEmpty()) {
        state.vad->Clear();
      }
    } catch (const std::exception& error) {
      log_error("voice activity detection failed", {{"detail", std::string(error.what())}});
      detected = false;
    }
    offset += window;
    state.processed += static_cast<int64_t>(window);

    if (detected) {
      state.silence_samples = 0;
      state.last_speech_end = state.processed;
      if (!state.speech) {
        state.speech = true;
        state.utterance_start =
            std::max<int64_t>(state.history_start, state.processed - window -
                                                      state.preroll_samples());
        SegmenterEvents update;
        update.speech_started = true;
        update.speech_start_ms = to_ms(state.processed - window, state.config.sample_rate);
        events.push_back(update);
      }
    } else if (state.speech) {
      state.silence_samples += static_cast<int64_t>(window);
      if (state.silence_samples >= state.min_silence_samples()) {
        state.close_utterance(false, events, utterances);
      }
    }

    if (state.speech &&
        state.processed - state.utterance_start >= state.max_utterance_samples()) {
      state.close_utterance(true, events, utterances);
      // Speech continues: open the next utterance immediately.
      state.speech = true;
      state.utterance_start = state.processed - state.postroll_samples();
      state.last_speech_end = state.processed;
      SegmenterEvents update;
      update.speech_started = true;
      update.speech_start_ms = to_ms(state.processed, state.config.sample_rate);
      events.push_back(update);
    }
  }

  if (offset > 0) {
    state.pending.erase(state.pending.begin(),
                        state.pending.begin() + static_cast<std::ptrdiff_t>(offset));
  }
  state.prune();
}

void Segmenter::flush(std::vector<SegmenterEvents>& events, std::vector<Utterance>& utterances) {
  Impl& state = *impl_;
  if (!state.pending.empty()) {
    // Pad the final partial window so the detector sees a complete frame.
    state.pending.resize(state.pending.size() + static_cast<size_t>(state.config.window_size),
                         0.0f);
    const float* chunk = state.pending.data();
    try {
      state.vad->AcceptWaveform(chunk, static_cast<int32_t>(state.config.window_size));
      if (state.vad->IsDetected()) {
        state.last_speech_end = state.processed;
        if (!state.speech) {
          state.speech = true;
          state.utterance_start = std::max<int64_t>(state.history_start, state.processed);
        }
      }
    } catch (const std::exception&) {
      // Ignore detection failures while flushing.
    }
    state.processed += static_cast<int64_t>(state.config.window_size);
    state.pending.clear();
  }
  if (state.speech) {
    state.close_utterance(false, events, utterances);
  }
}

bool Segmenter::speech_active() const { return impl_->speech; }

int64_t Segmenter::current_start_ms() const {
  return to_ms(std::max<int64_t>(impl_->utterance_start, 0), impl_->config.sample_rate);
}

size_t Segmenter::current_sample_count() const {
  const Impl& state = *impl_;
  if (!state.speech || state.utterance_start < 0) {
    return 0;
  }
  const int64_t start = std::max<int64_t>(state.utterance_start, state.history_start);
  const int64_t available = static_cast<int64_t>(state.history.size()) - (start - state.history_start);
  return available > 0 ? static_cast<size_t>(available) : 0;
}

std::vector<float> Segmenter::current_samples() const {
  const Impl& state = *impl_;
  if (!state.speech || state.utterance_start < 0) {
    return {};
  }
  const int64_t start = std::max<int64_t>(state.utterance_start, state.history_start);
  return std::vector<float>(
      state.history.begin() + static_cast<std::ptrdiff_t>(start - state.history_start),
      state.history.end());
}

const SegmenterConfig& Segmenter::config() const { return impl_->config; }

}  // namespace rsn
