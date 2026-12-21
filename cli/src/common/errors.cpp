#include "common/errors.hpp"

#include <string>

namespace rsn {
namespace {

struct Entry {
  const char* code;
  ExitCode exit;
};

// DESIGN.md 37: stable error codes with a deterministic process status.
constexpr Entry kTable[] = {
    {errors::kInvalidArgument, ExitCode::invalid_arguments},
    {errors::kInvalidConfiguration, ExitCode::invalid_arguments},
    {errors::kUnsupportedLanguage, ExitCode::model},
    {errors::kUnsupportedPlatform, ExitCode::runtime},
    {errors::kModelNotFound, ExitCode::model},
    {errors::kManifestMissing, ExitCode::model},
    {errors::kManifestInvalid, ExitCode::model},
    {errors::kModelIncompatible, ExitCode::model},
    {errors::kModelLoadFailed, ExitCode::model},
    {errors::kModelHashMismatch, ExitCode::model},
    {errors::kEngineInitFailed, ExitCode::model},
    {errors::kAudioDeviceNotFound, ExitCode::audio},
    {errors::kAudioOpenFailed, ExitCode::audio},
    {errors::kAudioFormatUnsupported, ExitCode::audio},
    {errors::kAudioReadFailed, ExitCode::audio},
    {errors::kMicrophonePermissionDenied, ExitCode::audio},
    {errors::kInferenceFailed, ExitCode::runtime},
    {errors::kQueueOverflow, ExitCode::runtime},
    {errors::kTimeout, ExitCode::runtime},
    {errors::kProcessTerminated, ExitCode::runtime},
    {errors::kVadLoadFailed, ExitCode::model},
    {errors::kDownloadFailed, ExitCode::download},
    {errors::kOutputWriteFailed, ExitCode::output},
    {errors::kDependencyMissing, ExitCode::dependency},
    {errors::kProtocolMalformedInput, ExitCode::invalid_arguments},
    {errors::kProtocolUnknownCommand, ExitCode::invalid_arguments},
    {errors::kInternalError, ExitCode::runtime},
};

}  // namespace

ExitCode exit_for_code(const std::string& code) {
  for (const auto& entry : kTable) {
    if (code == entry.code) {
      return entry.exit;
    }
  }
  return ExitCode::runtime;
}

Failure fail(std::string code, std::string message, nlohmann::json details) {
  Failure failure;
  failure.exit = exit_for_code(code);
  failure.code = std::move(code);
  failure.message = std::move(message);
  failure.details = std::move(details);
  if (!failure.details.is_object()) {
    failure.details = nlohmann::json::object();
  }
  return failure;
}

nlohmann::json Failure::to_json() const {
  nlohmann::json value = {{"code", code}, {"message", message}};
  if (!details.empty()) {
    value["details"] = details;
  }
  return value;
}

}  // namespace rsn
