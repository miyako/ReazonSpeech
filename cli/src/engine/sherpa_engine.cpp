#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "common/logger.hpp"
#include "common/utils.hpp"
#include "engine/engine.hpp"
#include "sherpa-onnx/c-api/cxx-api.h"

namespace rsn {
namespace {

namespace cxx = sherpa_onnx::cxx;

// Silence placed around the audio of every decode. Without about a second of
// it the model silently drops whole sentences: a clip of two sentences comes
// back as one. The reported times are corrected for it.
constexpr double kPadSeconds = 0.9;

class SherpaEngine final : public SpeechEngine {
 public:
  bool load(const ModelManifest& manifest, const std::string& directory,
            const EngineOptions& options, Failure& failure) override {
    const ManifestFile* encoder = manifest.file("encoder");
    const ManifestFile* decoder = manifest.file("decoder");
    const ManifestFile* joiner = manifest.file("joiner");
    const ManifestFile* tokens = manifest.file("tokens");
    if (encoder == nullptr || decoder == nullptr || joiner == nullptr || tokens == nullptr) {
      failure = fail(errors::kManifestInvalid,
                     "the manifest does not describe a transducer model",
                     {{"id", manifest.id}});
      return false;
    }

    cxx::OfflineRecognizerConfig config;
    config.model_config.transducer.encoder = join_path(directory, encoder->path);
    config.model_config.transducer.decoder = join_path(directory, decoder->path);
    config.model_config.transducer.joiner = join_path(directory, joiner->path);
    config.model_config.tokens = join_path(directory, tokens->path);
    config.model_config.num_threads = std::max(1, options.threads);
    config.model_config.provider = options.provider.empty() ? "cpu" : options.provider;
    config.model_config.debug = options.debug;
    config.model_config.modeling_unit =
        manifest.language.default_language == "en" ? "bpe" : "cjkchar";
    // Offline transducers are dispatched by the generic `transducer` type; the
    // manifest records the acoustic architecture (`zipformer-transducer`).
    config.model_config.model_type = manifest.recognizer.model_type;
    config.decoding_method = options.decoding_method.empty()
                                 ? manifest.recognizer.decoding_method
                                 : options.decoding_method;
    config.max_active_paths = 4;

    if (config.decoding_method != "greedy_search" &&
        config.decoding_method != "modified_beam_search") {
      failure = fail(errors::kInvalidConfiguration,
                     "unsupported decoding method: " + config.decoding_method,
                     {{"decoding_method", config.decoding_method}});
      return false;
    }

    try {
      recognizer_.emplace(cxx::OfflineRecognizer::Create(config));
    } catch (const std::exception& error) {
      failure = fail(errors::kModelLoadFailed,
                     std::string("cannot create the recognizer: ") + error.what(),
                     {{"id", manifest.id}});
      return false;
    }
    if (!recognizer_.has_value() || recognizer_->Get() == nullptr) {
      failure = fail(errors::kModelLoadFailed,
                     "the recognizer rejected the model files; check that the pinned "
                     "sherpa-onnx build supports " + manifest.architecture,
                     {{"id", manifest.id}, {"directory", directory}});
      return false;
    }
    manifest_ = manifest;
    decoding_method_ = config.decoding_method;
    return true;
  }

  Capabilities capabilities() const override { return manifest_.capabilities; }

  std::string engine_version() const override { return cxx::GetVersionStr(); }

  bool transcribe(const float* samples, size_t count, int sample_rate,
                  EngineResult& result, Failure& failure) override {
    result = EngineResult();
    if (!recognizer_.has_value() || recognizer_->Get() == nullptr || count == 0) {
      failure = fail(errors::kInferenceFailed, "the recognizer is not ready");
      return false;
    }
    try {
      cxx::OfflineStream stream = recognizer_->CreateStream();
      const size_t pad = static_cast<size_t>(kPadSeconds * sample_rate);
      std::vector<float> padded(count + 2 * pad, 0.0f);
      std::copy(samples, samples + count, padded.begin() + static_cast<std::ptrdiff_t>(pad));
      stream.AcceptWaveform(sample_rate, padded.data(), static_cast<int32_t>(padded.size()));
      recognizer_->Decode(&stream);
      cxx::OfflineRecognizerResult decoded = recognizer_->GetResult(&stream);
      result.text = trim(decoded.text);
      result.tokens = decoded.tokens;
      for (float& timestamp : decoded.timestamps) {
        timestamp = std::max(0.0f, timestamp - static_cast<float>(kPadSeconds));
      }
      result.token_timestamps = decoded.timestamps;
      result.language = decoded.lang.empty() ? manifest_.language.default_language : decoded.lang;
      if (!decoded.timestamps.empty()) {
        const float start = decoded.timestamps.front();
        const float end = decoded.timestamps.back();
        TranscriptSegment segment;
        segment.start_ms = static_cast<int64_t>(std::llround(static_cast<double>(start) * 1000.0));
        segment.end_ms = static_cast<int64_t>(std::llround(static_cast<double>(end) * 1000.0));
        segment.text = result.text;
        if (segment.end_ms > segment.start_ms) {
          result.segments.push_back(segment);
        }
      }
    } catch (const std::exception& error) {
      failure = fail(errors::kInferenceFailed,
                     std::string("decoding failed: ") + error.what(),
                     {{"id", manifest_.id}});
      return false;
    }
    return true;
  }

 private:
  std::optional<cxx::OfflineRecognizer> recognizer_;
  ModelManifest manifest_;
  std::string decoding_method_;
};

}  // namespace

std::unique_ptr<SpeechEngine> create_sherpa_engine() {
  return std::unique_ptr<SpeechEngine>(new SherpaEngine());
}

std::string sherpa_onnx_version() { return cxx::GetVersionStr(); }

std::string onnxruntime_version() { return cxx::GetOnnxruntimeVersionStr(); }

}  // namespace rsn
