#pragma once

#include <string>

#include "json.hpp"

namespace rsn {

// Exit codes are a stable part of the CLI contract (DESIGN.md 37).
enum class ExitCode : int {
  ok = 0,
  invalid_arguments = 2,
  model = 3,
  audio = 4,
  runtime = 5,
  download = 6,
  output = 7,
  dependency = 8,
  interrupted = 130,
};

struct Failure {
  std::string code;
  std::string message;
  nlohmann::json details = nlohmann::json::object();
  ExitCode exit = ExitCode::runtime;

  bool valid() const { return !code.empty(); }
  void clear() {
    code.clear();
    message.clear();
    details = nlohmann::json::object();
    exit = ExitCode::runtime;
  }
  nlohmann::json to_json() const;
};

// Builds a Failure whose exit code is derived from the stable error code.
Failure fail(std::string code, std::string message,
             nlohmann::json details = nlohmann::json::object());

ExitCode exit_for_code(const std::string& code);

// Stable error codes (DESIGN.md 37).
namespace errors {
inline constexpr const char* kInvalidArgument = "INVALID_ARGUMENT";
inline constexpr const char* kInvalidConfiguration = "INVALID_CONFIGURATION";
inline constexpr const char* kUnsupportedLanguage = "UNSUPPORTED_LANGUAGE";
inline constexpr const char* kUnsupportedPlatform = "UNSUPPORTED_PLATFORM";
inline constexpr const char* kModelNotFound = "MODEL_NOT_FOUND";
inline constexpr const char* kManifestMissing = "MANIFEST_MISSING";
inline constexpr const char* kManifestInvalid = "MANIFEST_INVALID";
inline constexpr const char* kModelIncompatible = "MODEL_INCOMPATIBLE";
inline constexpr const char* kModelLoadFailed = "MODEL_LOAD_FAILED";
inline constexpr const char* kModelHashMismatch = "MODEL_HASH_MISMATCH";
inline constexpr const char* kEngineInitFailed = "ENGINE_INIT_FAILED";
inline constexpr const char* kAudioDeviceNotFound = "AUDIO_DEVICE_NOT_FOUND";
inline constexpr const char* kAudioOpenFailed = "AUDIO_OPEN_FAILED";
inline constexpr const char* kAudioFormatUnsupported = "AUDIO_FORMAT_UNSUPPORTED";
inline constexpr const char* kAudioReadFailed = "AUDIO_READ_FAILED";
inline constexpr const char* kMicrophonePermissionDenied = "MICROPHONE_PERMISSION_DENIED";
inline constexpr const char* kInferenceFailed = "INFERENCE_FAILED";
inline constexpr const char* kQueueOverflow = "QUEUE_OVERFLOW";
inline constexpr const char* kTimeout = "TIMEOUT";
inline constexpr const char* kProcessTerminated = "PROCESS_TERMINATED";
inline constexpr const char* kVadLoadFailed = "VAD_LOAD_FAILED";
inline constexpr const char* kDownloadFailed = "DOWNLOAD_FAILED";
inline constexpr const char* kOutputWriteFailed = "OUTPUT_WRITE_FAILED";
inline constexpr const char* kDependencyMissing = "DEPENDENCY_MISSING";
inline constexpr const char* kProtocolMalformedInput = "PROTOCOL_MALFORMED_INPUT";
inline constexpr const char* kProtocolUnknownCommand = "PROTOCOL_UNKNOWN_COMMAND";
inline constexpr const char* kInternalError = "INTERNAL_ERROR";
}  // namespace errors

}  // namespace rsn
