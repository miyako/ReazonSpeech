#include "session/session.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "common/logger.hpp"
#include "common/memory.hpp"
#include "common/utils.hpp"
#include "generated.hpp"
#include "protocol/events.hpp"

namespace rsn {
namespace {

constexpr size_t kBlockSamples = 1600;  // 100 ms at 16 kHz
constexpr int kDrainTimeoutMs = 60000;
// How long a file source waits for the inference worker before dropping audio.
constexpr int kBackpressureTimeoutMs = 30000;
constexpr int kMicrophoneTimeoutMs = 40;

nlohmann::json capabilities_json(const Capabilities& capabilities) {
  nlohmann::json timestamps = nlohmann::json::array();
  timestamps.push_back("none");
  if (capabilities.sentence_timestamps) {
    timestamps.push_back("segments");
  }
  return {{"offline", capabilities.offline},
          {"native_streaming", capabilities.native_streaming},
          {"partial_hypotheses", capabilities.partial_hypotheses},
          {"timestamps", timestamps},
          {"diarization", capabilities.speaker_diarization}};
}

}  // namespace

Session::Session(SessionConfig config, ProtocolWriter& writer, ControlReader& control)
    : config_(std::move(config)), writer_(writer), control_(control) {
  segmenter_.reset(new Segmenter());
}

Session::~Session() {
  stop_worker();
  close_audio();
}

bool Session::start(Failure& failure) {
  started_ms_ = monotonic_ms();
  engine_ = create_sherpa_engine();
  if (!engine_->load(config_.manifest, config_.directory, config_.engine, failure)) {
    return false;
  }
  if (config_.vad_enabled) {
    SegmenterConfig segmenter_config = config_.segmenter;
    segmenter_config.sample_rate = config_.sample_rate;
    if (!segmenter_->load(segmenter_config, failure)) {
      return false;
    }
  }
  if (!open_audio(failure)) {
    return false;
  }
  start_worker();
  emit_ready();
  state_ = "listening";
  writer_.emit_status("listening");
  if (config_.partial_interval_ms > 0) {
    next_partial_ms_ = monotonic_ms() + config_.partial_interval_ms;
  }
  if (config_.stats_interval_ms > 0) {
    next_stats_ms_ = monotonic_ms() + config_.stats_interval_ms;
  }
  return true;
}

bool Session::open_audio(Failure& failure) {
  if (config_.source == "file") {
    WavInfo info;
    if (!read_wav_mono(config_.input_path, config_.sample_rate, file_audio_, info, failure)) {
      return false;
    }
    file_offset_ = 0;
    audio_open_ = true;
    log_info("streaming audio file", {{"path", config_.input_path},
                                      {"seconds", file_audio_.duration_seconds()}});
    return true;
  }

  capture_.reset(new MicrophoneCapture());
  int device_index = -1;
  if (!config_.device.empty() && config_.device != "default") {
    char* end = nullptr;
    const long parsed = std::strtol(config_.device.c_str(), &end, 10);
    if (end != nullptr && *end == '\0') {
      device_index = static_cast<int>(parsed);
    } else {
      // Match a device by name prefix.
      std::string error;
      const auto devices = list_input_devices(error);
      for (const auto& device : devices) {
        if (device.name == config_.device) {
          device_index = device.index;
          break;
        }
      }
      if (device_index < 0) {
        failure = fail(errors::kAudioDeviceNotFound,
                       "no audio input device matches \"" + config_.device + "\"",
                       {{"device", config_.device}});
        return false;
      }
    }
  }
  if (!capture_->start(device_index, config_.sample_rate, failure)) {
    return false;
  }
  audio_open_ = true;
  return true;
}

void Session::close_audio() {
  if (capture_) {
    capture_->stop();
  }
  audio_open_ = false;
}

bool Session::next_block(std::vector<float>& block) {
  block.clear();
  if (config_.source == "file") {
    if (file_offset_ >= file_audio_.samples.size()) {
      return false;
    }
    const size_t remaining = file_audio_.samples.size() - file_offset_;
    const size_t count = std::min(kBlockSamples, remaining);
    block.assign(file_audio_.samples.begin() + static_cast<std::ptrdiff_t>(file_offset_),
                 file_audio_.samples.begin() + static_cast<std::ptrdiff_t>(file_offset_ + count));
    file_offset_ += count;
    if (config_.realtime_file) {
      const double target = static_cast<double>(file_offset_) / config_.sample_rate * 1000.0;
      const int64_t elapsed = monotonic_ms() - started_ms_;
      if (target > static_cast<double>(elapsed)) {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(static_cast<int64_t>(target - elapsed)));
      }
    }
    return true;
  }
  if (!capture_) {
    return false;
  }
  if (capture_->overflowed()) {
    dropped_samples_ += kBlockSamples;
  }
  block.resize(kBlockSamples);
  const size_t count = capture_->read(block.data(), block.size(), kMicrophoneTimeoutMs);
  block.resize(count);
  return true;
}

void Session::start_worker() {
  worker_stop_ = false;
  worker_ = std::thread([this] { worker_loop(); });
}

void Session::stop_worker() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    worker_stop_ = true;
    queue_.clear();
    partial_job_.reset();
  }
  condition_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
}

bool Session::queue_busy() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return busy_ || !queue_.empty() || partial_job_.has_value();
}

bool Session::submit_final(const Utterance& utterance, const std::string& id) {
  Job job;
  job.partial = false;
  job.id = id;
  job.t0 = utterance.start_ms;
  job.t1 = utterance.end_ms;
  job.samples = utterance.samples;

  const int64_t max_samples =
      static_cast<int64_t>(config_.max_queue_ms) * config_.sample_rate / 1000;
  const auto queued_samples = [this]() {
    int64_t pending = 0;
    for (const auto& queued : queue_) {
      pending += static_cast<int64_t>(queued.samples.size());
    }
    return pending;
  };
  const int64_t job_samples = static_cast<int64_t>(job.samples.size());
  {
    std::unique_lock<std::mutex> lock(mutex_);
    // A single utterance is always admissible: the queue limit bounds the audio
    // that is already waiting behind it, it does not reject what was spoken.
    const auto overflowed = [&] { return queued_samples() > 0 && queued_samples() + job_samples > max_samples; };
    if (max_samples > 0 && overflowed()) {
      if (config_.source == "file") {
        // A file source can be paced: wait for the worker to catch up instead of
        // discarding audio that the speaker actually said.
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(kBackpressureTimeoutMs);
        idle_.wait_until(lock, deadline, [&] { return !overflowed(); });
      }
      if (overflowed()) {
        dropped_samples_ += job_samples;
        return false;
      }
    }
    queue_.push_back(std::move(job));
  }
  condition_.notify_one();
  return true;
}

void Session::submit_partial() {
  if (!segmenter_->speech_active()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (busy_ || !queue_.empty() || partial_job_.has_value()) {
      writer_.emit_warning("PARTIAL_SKIPPED",
                           "Partial inference was skipped because the inference queue was busy.");
      return;
    }
  }
  Job job;
  job.partial = true;
  job.id = active_id_;
  job.samples = segmenter_->current_samples();
  if (job.samples.empty()) {
    return;
  }
  job.t0 = active_t0_;
  job.t1 = job.t0 + static_cast<int64_t>(job.samples.size()) * 1000 / config_.sample_rate;
  job.revision = ++partial_revision_;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    partial_job_ = std::move(job);
  }
  condition_.notify_one();
}

bool Session::wait_for_idle(int timeout_ms) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  std::unique_lock<std::mutex> lock(mutex_);
  return idle_.wait_until(lock, deadline,
                          [this] { return queue_.empty() && !partial_job_.has_value() && !busy_; });
}

void Session::worker_loop() {
  while (true) {
    Job job;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      condition_.wait(lock, [this] {
        return worker_stop_ || !queue_.empty() || partial_job_.has_value();
      });
      if (queue_.empty() && !partial_job_.has_value()) {
        if (worker_stop_) {
          return;
        }
        continue;
      }
      if (!queue_.empty()) {
        job = std::move(queue_.front());
        queue_.pop_front();
      } else {
        job = std::move(*partial_job_);
        partial_job_.reset();
      }
      busy_ = true;
    }

    EngineResult result;
    Failure failure;
    const int64_t started = monotonic_ms();
    const bool ok = engine_ != nullptr &&
                    engine_->transcribe(job.samples.data(), job.samples.size(),
                                        config_.sample_rate, result, failure);
    const int64_t elapsed = monotonic_ms() - started;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      processed_seconds_.store(processed_seconds_.load() + static_cast<double>(elapsed) / 1000.0);
      busy_ = false;
    }
    idle_.notify_all();

    if (!ok) {
      if (!job.partial) {
        writer_.emit_error(failure, false);
      }
      continue;
    }

    if (job.partial) {
      partial_count_.fetch_add(1);
      nlohmann::json fields = {{"id", job.id},
                               {"revision", job.revision},
                               {"t0", job.t0},
                               {"t1", job.t1},
                               {"text", result.text},
                               {"language", result.language.empty() ? config_.language
                                                                   : result.language},
                               {"isFinal", false}};
      writer_.emit("partial", std::move(fields));
    } else {
      utterance_count_.fetch_add(1);
      nlohmann::json fields = {{"id", job.id},
                               {"t0", job.t0},
                               {"t1", job.t1},
                               {"text", result.text},
                               {"language", result.language.empty() ? config_.language
                                                                   : result.language},
                               {"isFinal", true},
                               {"durationMs", std::max<int64_t>(0, job.t1 - job.t0)},
                               {"speakerId", nullptr},
                               {"tokens", nlohmann::json::array()}};
      writer_.emit("final", std::move(fields));
      log_info("final", {{"id", job.id}, {"t0", job.t0}, {"t1", job.t1}});
    }
  }
}

void Session::emit_ready() {
  nlohmann::json languages = nlohmann::json::array();
  for (const auto& code : config_.manifest.language.supported) {
    languages.push_back(code);
  }
  if (languages.empty()) {
    languages.push_back(config_.language);
  }
  nlohmann::json fields = {
      {"version", kCliVersion},
      {"engine", {{"name", config_.manifest.engine.name.empty() ? "sherpa-onnx"
                                                                : config_.manifest.engine.name},
                  {"version", engine_ != nullptr ? engine_->engine_version() : std::string()}}},
      {"model",
       {{"id", config_.manifest.id},
        {"family", config_.manifest.architecture},
        {"language", languages}}},
      {"source", config_.source == "file" ? "file" : "mic"},
      {"language", config_.language},
      {"backend", config_.engine.provider},
      {"threads", config_.engine.threads},
      {"strategy", config_.strategy},
      {"audio",
       {{"sample_rate", config_.sample_rate}, {"channels", 1}, {"sample_type", "float32"}}},
      {"capabilities", capabilities_json(config_.manifest.capabilities)},
      {"effective_options",
       {{"vad", config_.vad_enabled ? "silero" : "none"},
        {"vad_threshold", config_.segmenter.threshold},
        {"vad_hangover_ms", config_.segmenter.min_silence_ms},
        {"pre_roll_ms", config_.segmenter.pre_roll_ms},
        {"post_roll_ms", config_.segmenter.post_roll_ms},
        {"partial_interval_ms", config_.partial_interval_ms}}}};
  writer_.emit("ready", std::move(fields));
}

nlohmann::json Session::stats_fields() const {
  const double audio_seconds = static_cast<double>(audio_samples_.load()) / config_.sample_rate;
  const double processed = processed_seconds_.load();
  int64_t queue_samples = 0;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& job : queue_) {
      queue_samples += static_cast<int64_t>(job.samples.size());
    }
    if (partial_job_.has_value()) {
      queue_samples += static_cast<int64_t>(partial_job_->samples.size());
    }
  }
  return {{"audioSeconds", audio_seconds},
          {"processedSeconds", processed},
          {"rtf", audio_seconds > 0.0 ? processed / audio_seconds : 0.0},
          {"memoryBytes", process_memory_bytes()},
          {"cpuThreads", config_.engine.threads},
          {"utterances", utterance_count_.load()},
          {"partials", partial_count_.load()},
          {"droppedSamples", dropped_samples_.load()},
          {"queueMilliseconds",
           static_cast<int64_t>(queue_samples) * 1000 / std::max(1, config_.sample_rate)}};
}

void Session::emit_stats() { writer_.emit("stats", stats_fields()); }

void Session::emit_stopped(const std::string& reason) {
  const double audio_seconds = static_cast<double>(audio_samples_.load()) / config_.sample_rate;
  const double wall_seconds = static_cast<double>(monotonic_ms() - started_ms_) / 1000.0;
  writer_.emit("stopped", {{"reason", reason},
                           {"audioSeconds", audio_seconds},
                           {"wallSeconds", wall_seconds},
                           {"utterances", utterance_count_.load()}});
}

bool Session::handle_control(ControlMessage& message) {
  if (message.eof) {
    // A closed stdin only means that no further control commands will arrive.
    // A file source still defines its own end, so it is processed to
    // completion; a microphone session has nothing left to capture and stops.
    if (config_.source != "file") {
      stop_requested_.store(true);
    }
    return true;
  }
  if (message.malformed) {
    Failure failure = fail(errors::kProtocolMalformedInput,
                           "control messages must be a single JSON object",
                           {{"raw", message.raw}});
    writer_.emit_error(failure, false);
    return true;
  }
  handle_command(message.value);
  return true;
}

void Session::handle_command(const nlohmann::json& command) {
  const std::string verb = command.value("cmd", std::string());
  if (verb.empty()) {
    writer_.emit_error(fail(errors::kProtocolMalformedInput,
                            "control message requires a \"cmd\" string", {{"raw", command.dump()}}),
                       false);
    return;
  }
  if (verb == "pause") {
    paused_.store(true);
    state_ = "paused";
    writer_.emit_status("paused");
  } else if (verb == "resume") {
    paused_.store(false);
    state_ = "listening";
    writer_.emit_status("listening");
  } else if (verb == "flush") {
    flush_requested_.store(true);
  } else if (verb == "get_stats") {
    emit_stats();
  } else if (verb == "stop") {
    stop_requested_.store(true);
  } else if (verb == "cancel") {
    cancel_requested_.store(true);
    stop_requested_.store(true);
  } else {
    writer_.emit_error(fail(errors::kProtocolUnknownCommand,
                            "unknown control command: " + verb, {{"cmd", verb}}),
                       false);
  }
}

SessionOutcome Session::run() {
  SessionOutcome outcome;
  std::vector<float> block;
  std::vector<SegmenterEvents> events;
  std::vector<Utterance> utterances;
  bool eof = false;

  const auto submit_utterances = [&](const std::vector<SegmenterEvents>& updates,
                                     const std::vector<Utterance>& closed) {
    std::vector<std::string> ended_ids;
    for (const auto& event : updates) {
      if (event.speech_started) {
        active_id_ = utterance_id(++utterance_index_);
        active_t0_ = event.speech_start_ms;
        partial_revision_ = 0;
        writer_.emit("speech", {{"state", "started"}, {"id", active_id_}, {"t0", active_t0_}});
        state_ = "speech";
      }
      if (event.speech_ended) {
        const std::string id = active_id_.empty() ? utterance_id(++utterance_index_) : active_id_;
        ended_ids.push_back(id);
        writer_.emit("speech",
                     {{"state", "ended"}, {"id", id}, {"t0", event.speech_end_ms}});
        active_id_.clear();
        state_ = "listening";
      }
    }
    for (size_t index = 0; index < closed.size(); ++index) {
      const Utterance& utterance = closed[index];
      const std::string id =
          index < ended_ids.size() ? ended_ids[index] : utterance_id(++utterance_index_);
      if (utterance.dropped) {
        continue;
      }
      if (utterance.truncated) {
        writer_.emit_warning("FORCED_SEGMENTATION",
                             "The utterance reached the maximum length and was split.");
      }
      if (!submit_final(utterance, id)) {
        writer_.emit_warning("QUEUE_HIGH_WATER",
                             "An utterance was dropped because the inference queue was full.");
      }
    }
  };

  bool interrupted_by_signal = false;
  while (true) {
    if (config_.signal_flag != nullptr &&
        config_.signal_flag->load(std::memory_order_relaxed)) {
      interrupted_by_signal = true;
      break;
    }
    ControlMessage message;
    while (control_.poll(message, 0)) {
      handle_control(message);
    }
    if (stop_requested_.load() || cancel_requested_.load()) {
      break;
    }
    if (stats_requested_.exchange(false)) {
      emit_stats();
    }
    if (paused_.load()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      continue;
    }
    if (flush_requested_.exchange(false)) {
      events.clear();
      utterances.clear();
      segmenter_->flush(events, utterances);
      submit_utterances(events, utterances);
    }

    block.clear();
    if (!next_block(block)) {
      eof = true;
      break;
    }
    if (block.empty()) {
      continue;
    }
    audio_samples_.fetch_add(static_cast<int64_t>(block.size()));

    if (config_.vad_enabled) {
      events.clear();
      utterances.clear();
      segmenter_->accept(block.data(), block.size(), events, utterances);
      if (!events.empty() || !utterances.empty()) {
        submit_utterances(events, utterances);
      }
      if (config_.partial_interval_ms > 0 && segmenter_->speech_active()) {
        const int64_t now = monotonic_ms();
        if (now >= next_partial_ms_) {
          submit_partial();
          next_partial_ms_ = now + config_.partial_interval_ms;
        }
      }
    }

    if (config_.stats_interval_ms > 0) {
      const int64_t now = monotonic_ms();
      if (now >= next_stats_ms_) {
        emit_stats();
        next_stats_ms_ = now + config_.stats_interval_ms;
      }
    }
  }

  if (cancel_requested_.load()) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      queue_.clear();
      partial_job_.reset();
    }
    close_audio();
    state_ = "stopped";
    emit_stopped("cancelled");
    outcome.exit_code = 130;
    outcome.reason = "cancelled";
    return outcome;
  }

  // Graceful shutdown: finish the open utterance and drain inference.
  if (config_.vad_enabled) {
    events.clear();
    utterances.clear();
    segmenter_->flush(events, utterances);
    if (!events.empty() || !utterances.empty()) {
      submit_utterances(events, utterances);
    }
  }
  close_audio();
  if (!wait_for_idle(kDrainTimeoutMs)) {
    outcome.failure = fail(errors::kTimeout, "pending inference did not finish before shutdown");
    outcome.has_failure = true;
    writer_.emit_error(outcome.failure, false);
  }
  emit_stats();
  state_ = "stopped";
  const std::string reason = interrupted_by_signal ? "signal" : (eof ? "eof" : "requested");
  emit_stopped(reason);
  outcome.reason = reason;
  outcome.exit_code =
      outcome.has_failure ? static_cast<int>(ExitCode::output)
                          : (interrupted_by_signal ? static_cast<int>(ExitCode::interrupted)
                                                   : static_cast<int>(ExitCode::ok));
  return outcome;
}

}  // namespace rsn
