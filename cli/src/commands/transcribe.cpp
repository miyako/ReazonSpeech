#include <algorithm>
#include <cstdio>

#include "app/options.hpp"
#include "app/output.hpp"
#include "audio/decode.hpp"
#include "commands/commands.hpp"
#include "common/logger.hpp"
#include "common/utils.hpp"
#include "engine/engine.hpp"
#include "generated.hpp"
#include "vad/segmenter.hpp"

namespace rsn {
namespace {

std::string join_transcript(const std::vector<std::string>& parts, const std::string& language) {
  std::string text;
  const bool space = language == "en";
  for (const auto& part : parts) {
    if (part.empty()) {
      continue;
    }
    if (!text.empty() && space) {
      text.push_back(' ');
    }
    text += part;
  }
  return text;
}

}  // namespace

int command_transcribe(const std::vector<std::string>& arguments) {
  std::vector<std::string> value_options = common_value_options();
  value_options.insert(value_options.end(),
                       {"input", "wav", "format", "output", "request-id"});
  std::vector<std::string> flag_options = common_flag_options();
  flag_options.push_back("overwrite");

  ArgParser parser(value_options, flag_options);
  Failure failure;
  if (!parser.parse(arguments, failure)) {
    return report_failure(failure);
  }
  if (parser.has("input") && parser.has("wav")) {
    return report_failure(fail(errors::kInvalidArgument,
                               "--input and --wav are aliases; specify only one of them",
                               {{"options", nlohmann::json::array({"input", "wav"})}}));
  }
  const std::string input = parser.has("input") ? parser.get("input") : parser.get("wav");
  if (input.empty()) {
    return report_failure(fail(errors::kInvalidArgument, "transcribe requires --input FILE.wav"));
  }
  OutputFormat format = OutputFormat::json;
  if (!parse_output_format(parser.get("format", "json"), format)) {
    return report_failure(fail(errors::kInvalidArgument,
                               "unsupported --format value: " + parser.get("format"),
                               {{"format", parser.get("format")},
                                {"allowed", nlohmann::json::array({"text", "json", "jsonl",
                                                                   "srt", "vtt"})}}));
  }

  CommonOptions options;
  if (!parse_common_options(parser, options, failure)) {
    return report_failure(failure);
  }
  options.threads = resolve_threads(options.threads);
  if (options.verbose) {
    set_log_level(LogLevel::debug);
  }

  // Arguments are validated before the input file is opened (DESIGN 15).
  if (!is_file(input)) {
    return report_failure(
        fail(errors::kAudioReadFailed, "input file not found: " + input, {{"path", input}}));
  }

  ModelSelection selection;
  if (!resolve_model(parser, selection, failure)) {
    return report_failure(failure);
  }
  std::string language;
  if (!resolve_language(selection.manifest, options.language, language, failure)) {
    return report_failure(failure);
  }

  AudioBuffer audio;
  if (!read_audio_mono(input, options.sample_rate, audio, failure)) {
    return report_failure(failure);
  }
  if (audio.samples.empty()) {
    return report_failure(fail(errors::kAudioReadFailed, "the input file contains no audio",
                               {{"path", input}}));
  }

  // The model decodes one utterance at a time: given a whole recording it
  // returns the first sentence and drops the rest without an error. The audio
  // is therefore always split, at pauses unless the caller turned that off.
  const bool use_vad = options.strategy == "vad-utterance" ||
                       (options.strategy == "auto" && options.vad_enabled);
  std::string vad_model;
  if (use_vad && !resolve_vad_asset(true, vad_model, failure)) {
    return report_failure(failure);
  }

  EngineOptions engine_options;
  engine_options.threads = options.threads;
  engine_options.provider = options.backend == "auto" ? "cpu" : options.backend;
  engine_options.language = language;
  engine_options.decoding_method = options.decoding_method;
  engine_options.debug = options.verbose;

  auto engine = create_sherpa_engine();
  if (!engine->load(selection.manifest, selection.directory, engine_options, failure)) {
    return report_failure(failure);
  }

  TranscriptionDocument document;
  document.request_id = parser.get("request-id", uuid_v4());
  document.engine_version = engine->engine_version();
  document.model_id = selection.manifest.id;
  document.architecture = selection.manifest.architecture;
  document.language = language;
  document.sample_rate = audio.sample_rate;
  document.channels = 1;
  document.duration_ms = static_cast<int64_t>(audio.duration_seconds() * 1000.0);

  const int64_t started = monotonic_ms();

  std::vector<std::string> parts;
  const auto decode = [&](const float* samples, size_t count, int64_t start_ms, int64_t end_ms) {
    EngineResult result;
    if (!engine->transcribe(samples, count, audio.sample_rate, result, failure)) {
      return false;
    }
    if (!result.language.empty()) {
      document.language = result.language;
    }
    if (!result.text.empty()) {
      parts.push_back(result.text);
      OutputSegment segment;
      segment.start_ms = start_ms;
      segment.end_ms = end_ms;
      segment.text = result.text;
      document.segments.push_back(segment);
    }
    return true;
  };

  if (use_vad) {
    Segmenter segmenter;
    if (!segmenter.load(options.segmenter_config(vad_model), failure)) {
      return report_failure(failure);
    }
    std::vector<SegmenterEvents> events;
    std::vector<Utterance> utterances;
    int64_t decoded = 0;
    // Utterances are decoded as they close, so memory does not grow with the
    // amount of speech in the recording.
    const auto decode_closed = [&]() {
      for (const auto& utterance : utterances) {
        if (utterance.dropped || utterance.samples.empty()) {
          continue;
        }
        if (!decode(utterance.samples.data(), utterance.samples.size(), utterance.start_ms,
                    utterance.end_ms)) {
          return false;
        }
        ++decoded;
      }
      events.clear();
      utterances.clear();
      return true;
    };
    const size_t block = 1600;
    for (size_t offset = 0; offset < audio.samples.size(); offset += block) {
      const size_t count = std::min(block, audio.samples.size() - offset);
      segmenter.accept(audio.samples.data() + offset, count, events, utterances);
      if (!decode_closed()) {
        return report_failure(failure);
      }
    }
    segmenter.flush(events, utterances);
    if (!decode_closed()) {
      return report_failure(failure);
    }
    if (decoded == 0) {
      log_warn("no speech segments were detected in the input audio");
    }
  } else {
    for (const auto& chunk :
         fixed_chunks(audio.samples.size(), audio.sample_rate, options.max_utterance_ms)) {
      if (!decode(audio.samples.data() + chunk.offset, chunk.count,
                  static_cast<int64_t>(chunk.offset) * 1000 / audio.sample_rate,
                  static_cast<int64_t>(chunk.offset + chunk.count) * 1000 / audio.sample_rate)) {
        return report_failure(failure);
      }
    }
  }
  document.text = join_transcript(parts, document.language);
  if (options.timestamps != "segments") {
    document.segments.clear();
  }

  document.processing_seconds = static_cast<double>(monotonic_ms() - started) / 1000.0;
  document.audio_seconds = audio.duration_seconds();
  document.rtf = document.audio_seconds > 0.0 ? document.processing_seconds / document.audio_seconds
                                              : 0.0;

  const std::string content = format_output(document, format);
  if (!write_output(parser.get("output"), content, parser.has("overwrite"), failure)) {
    return report_failure(failure);
  }
  return 0;
}

}  // namespace rsn
