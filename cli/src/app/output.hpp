#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common/errors.hpp"
#include "json.hpp"

namespace rsn {

struct OutputSegment {
  int64_t start_ms = 0;
  int64_t end_ms = 0;
  std::string text;
};

struct TranscriptionDocument {
  std::string request_id;
  std::string engine_name = "sherpa-onnx";
  std::string engine_version;
  std::string model_id;
  std::string architecture;
  std::string language;
  std::string text;
  int sample_rate = 16000;
  int channels = 1;
  int64_t duration_ms = 0;
  std::vector<OutputSegment> segments;
  double processing_seconds = 0.0;
  double audio_seconds = 0.0;
  double rtf = 0.0;
};

enum class OutputFormat { text, json, jsonl, srt, vtt };

bool parse_output_format(const std::string& text, OutputFormat& format);
const char* output_format_name(OutputFormat format);

std::string format_output(const TranscriptionDocument& document, OutputFormat format);

// Writes to `path` atomically; refuses to replace an existing file unless
// `overwrite` is set. An empty path writes to stdout.
bool write_output(const std::string& path, const std::string& content, bool overwrite,
                  Failure& failure);

}  // namespace rsn
