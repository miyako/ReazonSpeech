#include "app/output.hpp"

#include <algorithm>

#include <cmath>
#include <cstdio>

#include "common/utils.hpp"
#include "generated.hpp"
#include "protocol/events.hpp"

namespace rsn {
namespace {

std::string timestamp(int64_t milliseconds, bool comma) {
  if (milliseconds < 0) {
    milliseconds = 0;
  }
  const int64_t hours = milliseconds / 3600000;
  const int64_t minutes = (milliseconds % 3600000) / 60000;
  const int64_t seconds = (milliseconds % 60000) / 1000;
  const int64_t millis = milliseconds % 1000;
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%02lld:%02lld:%02lld%c%03lld",
                static_cast<long long>(hours), static_cast<long long>(minutes),
                static_cast<long long>(seconds), comma ? ',' : '.',
                static_cast<long long>(millis));
  return buffer;
}

nlohmann::json document_json(const TranscriptionDocument& document) {
  nlohmann::json segments = nlohmann::json::array();
  int index = 0;
  for (const auto& segment : document.segments) {
    segments.push_back({{"id", index++},
                        {"start_ms", segment.start_ms},
                        {"end_ms", segment.end_ms},
                        {"text", segment.text},
                        {"speaker_id", nullptr}});
  }
  return {{"schema_version", 1},
          {"request_id", document.request_id},
          {"engine", {{"name", document.engine_name}, {"version", document.engine_version}}},
          {"model",
           {{"id", document.model_id},
            {"architecture", document.architecture},
            {"language", document.language}}},
          {"audio",
           {{"duration_ms", document.duration_ms},
            {"sample_rate", document.sample_rate},
            {"channels", document.channels}}},
          {"transcription", {{"text", document.text}, {"language", document.language}}},
          {"segments", segments},
          {"statistics",
           {{"processing_seconds", document.processing_seconds},
            {"audio_seconds", document.audio_seconds},
            {"rtf", document.rtf}}}};
}

}  // namespace

bool parse_output_format(const std::string& text, OutputFormat& format) {
  if (text == "text") {
    format = OutputFormat::text;
  } else if (text == "json") {
    format = OutputFormat::json;
  } else if (text == "jsonl") {
    format = OutputFormat::jsonl;
  } else if (text == "srt") {
    format = OutputFormat::srt;
  } else if (text == "vtt") {
    format = OutputFormat::vtt;
  } else {
    return false;
  }
  return true;
}

const char* output_format_name(OutputFormat format) {
  switch (format) {
    case OutputFormat::text:
      return "text";
    case OutputFormat::json:
      return "json";
    case OutputFormat::jsonl:
      return "jsonl";
    case OutputFormat::srt:
      return "srt";
    case OutputFormat::vtt:
      return "vtt";
  }
  return "json";
}

namespace {

// srt/vtt need cue timings: fall back to a single cue covering the whole input
// when the transcription carries no segment timestamps.
std::vector<OutputSegment> timed_segments(const TranscriptionDocument& document) {
  if (!document.segments.empty() || document.text.empty()) {
    return document.segments;
  }
  OutputSegment segment;
  segment.start_ms = 0;
  segment.end_ms = std::max<int64_t>(document.duration_ms, 1);
  segment.text = document.text;
  return {segment};
}

}  // namespace

std::string format_output(const TranscriptionDocument& document, OutputFormat format) {
  std::string output;
  switch (format) {
    case OutputFormat::text: {
      if (!document.text.empty()) {
        output += document.text;
        output += "\n";
      }
      break;
    }
    case OutputFormat::json: {
      output = document_json(document).dump(2, ' ', false,
                                            nlohmann::json::error_handler_t::replace);
      output += "\n";
      break;
    }
    case OutputFormat::jsonl: {
      int64_t index = 1;
      for (const auto& segment : document.segments) {
        nlohmann::json fields = {{"id", utterance_id(index++)},
                                 {"t0", segment.start_ms},
                                 {"t1", segment.end_ms},
                                 {"text", segment.text},
                                 {"language", document.language},
                                 {"isFinal", true},
                                 {"durationMs", segment.end_ms - segment.start_ms},
                                 {"speakerId", nullptr},
                                 {"tokens", nlohmann::json::array()}};
        output += serialize_event(
            make_event("final", index, document.request_id, iso8601_now(), fields));
      }
      nlohmann::json stats = {
          {"audioSeconds", document.audio_seconds},
          {"processedSeconds", document.processing_seconds},
          {"rtf", document.rtf},
          {"utterances", static_cast<int64_t>(document.segments.size())},
          {"partials", 0},
          {"droppedSamples", 0},
          {"queueMilliseconds", 0}};
      output += serialize_event(make_event("stats", ++index, document.request_id,
                                           iso8601_now(), stats));
      break;
    }
    case OutputFormat::srt: {
      int64_t index = 1;
      // Without segment timestamps the whole file is one cue.
      const auto segments = timed_segments(document);
      for (const auto& segment : segments) {
        output += std::to_string(index++) + "\n";
        output += timestamp(segment.start_ms, true) + " --> " +
                  timestamp(segment.end_ms, true) + "\n";
        output += segment.text + "\n\n";
      }
      break;
    }
    case OutputFormat::vtt: {
      output += "WEBVTT\n\n";
      for (const auto& segment : timed_segments(document)) {
        output += timestamp(segment.start_ms, false) + " --> " +
                  timestamp(segment.end_ms, false) + "\n";
        output += segment.text + "\n\n";
      }
      break;
    }
  }
  return output;
}

bool write_output(const std::string& path, const std::string& content, bool overwrite,
                  Failure& failure) {
  if (path.empty()) {
    const size_t written = std::fwrite(content.data(), 1, content.size(), stdout);
    std::fflush(stdout);
    if (written != content.size()) {
      failure = fail(errors::kOutputWriteFailed, "cannot write to stdout");
      return false;
    }
    return true;
  }
  if (!overwrite && file_exists(path)) {
    failure = fail(errors::kOutputWriteFailed,
                   "output file already exists (use --overwrite): " + path, {{"path", path}});
    return false;
  }
  return write_file_atomic(path, content, failure);
}

}  // namespace rsn
