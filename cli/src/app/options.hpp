#pragma once

#include <string>
#include <vector>

#include "app/args.hpp"
#include "common/errors.hpp"
#include "common/memory.hpp"
#include "vad/segmenter.hpp"

namespace rsn {

// Options shared by `transcribe`, `serve` and `check` (DESIGN.md 15).
struct CommonOptions {
  int threads = 0;
  std::string backend = "cpu";
  std::string language = "auto";
  std::string strategy = "auto";
  std::string decoding_method = "greedy_search";
  std::string timestamps = "segments";
  bool vad_enabled = true;
  double vad_threshold = 0.5;
  int vad_hangover_ms = 600;
  int pre_roll_ms = 300;
  int post_roll_ms = 100;
  int min_utterance_ms = 200;
  int max_utterance_ms = 20000;
  int partial_interval_ms = 0;
  int max_queue_ms = 5000;
  int stats_interval_ms = 0;
  int sample_rate = 16000;
  bool verbose = false;

  SegmenterConfig segmenter_config(const std::string& vad_model) const {
    SegmenterConfig config;
    config.vad_model = vad_model;
    config.sample_rate = sample_rate;
    config.threshold = static_cast<float>(vad_threshold);
    config.min_silence_ms = vad_hangover_ms;
    config.pre_roll_ms = pre_roll_ms;
    config.post_roll_ms = post_roll_ms;
    config.min_utterance_ms = min_utterance_ms;
    config.max_utterance_ms = max_utterance_ms;
    return config;
  }
};

inline std::vector<std::string> common_value_options() {
  return {"model",           "model-id",        "model-type",       "cache-dir",
          "language",        "backend",         "threads",          "strategy",
          "decoding-method", "vad",             "vad-threshold",    "vad-hangover-ms",
          "pre-roll-ms",     "post-roll-ms",    "min-utterance-ms", "max-utterance-ms",
          "partial-interval-ms", "max-queue-ms", "overflow-policy",  "timestamps",
          "sample-rate",     "channels",        "stats-interval-ms", "device"};
}

inline std::vector<std::string> common_flag_options() {
  return {"offline", "verbose", "json"};
}

// Parses and range-checks the shared inference/VAD options.
inline bool parse_common_options(const ArgParser& parser, CommonOptions& options,
                                 Failure& failure) {
  if (!parser.get_int("threads", 0, 0, 256, options.threads, failure)) {
    return false;
  }
  options.backend = parser.get("backend", "auto");
  if (options.backend != "auto" && options.backend != "cpu") {
    failure = fail(errors::kInvalidArgument,
                   "unsupported --backend value: " + options.backend,
                   {{"backend", options.backend},
                    {"allowed", nlohmann::json::array({"auto", "cpu"})}});
    return false;
  }
  options.language = parser.get("language", "auto");
  options.strategy = parser.get("strategy", "auto");
  if (options.strategy != "auto" && options.strategy != "vad-utterance" &&
      options.strategy != "offline-chunked") {
    failure = fail(errors::kInvalidArgument,
                   options.strategy == "native-stream"
                       ? "native-stream is not supported in protocol version 1"
                       : "unsupported --strategy value: " + options.strategy,
                   {{"strategy", options.strategy},
                    {"allowed",
                     nlohmann::json::array({"auto", "vad-utterance", "offline-chunked"})}});
    return false;
  }
  options.decoding_method = parser.get("decoding-method", "greedy_search");
  if (options.decoding_method != "greedy_search" &&
      options.decoding_method != "modified_beam_search") {
    failure = fail(errors::kInvalidArgument,
                   "unsupported --decoding-method value: " + options.decoding_method,
                   {{"decoding_method", options.decoding_method}});
    return false;
  }

  const std::string vad = parser.get("vad", "auto");
  if (vad == "none") {
    options.vad_enabled = false;
  } else if (vad == "auto" || vad == "silero") {
    options.vad_enabled = true;
  } else {
    failure = fail(errors::kInvalidArgument, "unsupported --vad value: " + vad,
                   {{"vad", vad},
                    {"allowed", nlohmann::json::array({"auto", "silero", "none"})}});
    return false;
  }

  if (!parser.get_double("vad-threshold", 0.5, 0.0, 1.0, options.vad_threshold, failure)) {
    return false;
  }
  if (!parser.get_int("vad-hangover-ms", 600, 0, 10000, options.vad_hangover_ms, failure) ||
      !parser.get_int("pre-roll-ms", 300, 0, 5000, options.pre_roll_ms, failure) ||
      !parser.get_int("post-roll-ms", 100, 0, 5000, options.post_roll_ms, failure) ||
      !parser.get_int("min-utterance-ms", 200, 50, 10000, options.min_utterance_ms, failure) ||
      !parser.get_int("max-utterance-ms", 20000, 1000, 120000, options.max_utterance_ms,
                      failure) ||
      !parser.get_int("partial-interval-ms", 0, 0, 10000, options.partial_interval_ms, failure) ||
      !parser.get_int("max-queue-ms", 5000, 500, 60000, options.max_queue_ms, failure) ||
      !parser.get_int("stats-interval-ms", 0, 0, 60000, options.stats_interval_ms, failure) ||
      !parser.get_int("sample-rate", 16000, 8000, 48000, options.sample_rate, failure)) {
    return false;
  }
  if (options.min_utterance_ms >= options.max_utterance_ms) {
    failure = fail(errors::kInvalidConfiguration,
                   "--min-utterance-ms must be smaller than --max-utterance-ms",
                   {{"min_utterance_ms", options.min_utterance_ms},
                    {"max_utterance_ms", options.max_utterance_ms}});
    return false;
  }

  const std::string overflow = parser.get("overflow-policy", "error");
  if (overflow != "error") {
    failure = fail(errors::kInvalidArgument,
                   "unsupported --overflow-policy value: " + overflow,
                   {{"overflow_policy", overflow},
                    {"allowed", nlohmann::json::array({"error"})}});
    return false;
  }

  options.timestamps = parser.get("timestamps", "segments");
  if (options.timestamps == "words") {
    failure = fail(errors::kInvalidConfiguration,
                   "--timestamps words is not supported in protocol version 1",
                   {{"timestamps", options.timestamps},
                    {"allowed", nlohmann::json::array({"none", "segments"})}});
    return false;
  }
  if (options.timestamps != "none" && options.timestamps != "segments") {
    failure = fail(errors::kInvalidArgument,
                   "unsupported --timestamps value: " + options.timestamps,
                   {{"timestamps", options.timestamps},
                    {"allowed", nlohmann::json::array({"none", "segments"})}});
    return false;
  }
  options.verbose = parser.has("verbose");
  return true;
}

inline int resolve_threads(int requested) {
  if (requested <= 0) {
    const int detected = hardware_threads();
    return detected > 4 ? 4 : detected;
  }
  return requested;
}

}  // namespace rsn
