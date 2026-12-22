#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "audio/capture.hpp"
#include "audio/decode.hpp"
#include "common/errors.hpp"
#include "engine/engine.hpp"
#include "json.hpp"
#include "model/manifest.hpp"
#include "protocol/control.hpp"
#include "protocol/writer.hpp"
#include "vad/segmenter.hpp"

namespace rsn {

struct SessionConfig {
  ModelManifest manifest;
  std::string directory;
  EngineOptions engine;

  std::string source = "mic";  // mic | file (file is a documented test facility)
  std::string device;
  bool realtime_file = false;
  std::string input_path;

  std::string strategy = "vad-utterance";
  std::string language = "ja";
  bool vad_enabled = true;
  SegmenterConfig segmenter;
  int partial_interval_ms = 0;
  int max_queue_ms = 5000;
  int stats_interval_ms = 0;
  int sample_rate = 16000;

  // Set by the SIGINT/SIGTERM handler through serve.cpp.
  std::atomic<bool>* signal_flag = nullptr;
};

struct SessionOutcome {
  int exit_code = 0;
  std::string reason = "requested";
  Failure failure;
  bool has_failure = false;
};

// Microphone (or file) transcription session speaking the NDJSON protocol.
class Session {
 public:
  Session(SessionConfig config, ProtocolWriter& writer, ControlReader& control);
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  bool start(Failure& failure);
  SessionOutcome run();

 private:
  struct Job {
    bool partial = false;
    std::string id;
    int64_t t0 = 0;
    int64_t t1 = 0;
    int64_t revision = 0;
    std::vector<float> samples;
  };

  // audio
  bool open_audio(Failure& failure);
  void close_audio();
  bool next_block(std::vector<float>& block);

  // inference
  void start_worker();
  void stop_worker();
  void worker_loop();
  bool submit_final(const Utterance& utterance, const std::string& id);
  void submit_partial();
  bool wait_for_idle(int timeout_ms);
  bool queue_busy() const;

  // control
  bool handle_control(ControlMessage& message);
  void handle_command(const nlohmann::json& command);

  // protocol helpers
  void emit_ready();
  nlohmann::json stats_fields() const;
  void emit_stats();
  void emit_stopped(const std::string& reason);

  SessionConfig config_;
  ProtocolWriter& writer_;
  ControlReader& control_;

  std::unique_ptr<SpeechEngine> engine_;
  std::unique_ptr<Segmenter> segmenter_;
  std::unique_ptr<MicrophoneCapture> capture_;
  AudioBuffer file_audio_;
  size_t file_offset_ = 0;

  std::thread worker_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::condition_variable idle_;
  std::deque<Job> queue_;
  std::optional<Job> partial_job_;
  bool worker_stop_ = false;
  bool busy_ = false;

  std::atomic<bool> stop_requested_{false};
  std::atomic<bool> cancel_requested_{false};
  std::atomic<bool> paused_{false};
  std::atomic<bool> flush_requested_{false};
  std::atomic<bool> stats_requested_{false};

  int64_t utterance_index_ = 0;
  std::atomic<int64_t> utterance_count_{0};
  std::atomic<int64_t> partial_count_{0};
  std::atomic<int64_t> dropped_samples_{0};
  std::atomic<int64_t> audio_samples_{0};
  std::atomic<double> processed_seconds_{0.0};
  int64_t next_partial_ms_ = 0;
  int64_t next_stats_ms_ = 0;
  int64_t started_ms_ = 0;
  std::string state_ = "initializing";
  bool audio_open_ = false;

  // utterance currently open in the segmenter
  std::string active_id_;
  int64_t active_t0_ = 0;
  int64_t partial_revision_ = 0;
};

}  // namespace rsn
