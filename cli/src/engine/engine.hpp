#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "audio/wav.hpp"
#include "common/errors.hpp"
#include "model/manifest.hpp"

namespace rsn {

struct EngineOptions {
  int threads = 1;
  std::string provider = "cpu";
  std::string language;
  std::string decoding_method;  // overrides the manifest when non-empty
  bool debug = false;
};

struct TranscriptSegment {
  int64_t start_ms = 0;
  int64_t end_ms = 0;
  std::string text;
};

struct EngineResult {
  std::string text;
  std::string language;
  std::vector<TranscriptSegment> segments;
  std::vector<std::string> tokens;
  std::vector<float> token_timestamps;  // seconds, relative to the utterance
};

class SpeechEngine {
 public:
  virtual ~SpeechEngine() = default;

  virtual bool load(const ModelManifest& manifest, const std::string& directory,
                    const EngineOptions& options, Failure& failure) = 0;
  virtual Capabilities capabilities() const = 0;
  virtual bool transcribe(const float* samples, size_t count, int sample_rate,
                          EngineResult& result, Failure& failure) = 0;
  virtual std::string engine_version() const = 0;
};

std::unique_ptr<SpeechEngine> create_sherpa_engine();

std::string sherpa_onnx_version();
std::string onnxruntime_version();

}  // namespace rsn
