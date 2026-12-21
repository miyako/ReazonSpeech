#pragma once

#include <string>
#include <vector>

#include "app/args.hpp"
#include "common/errors.hpp"
#include "model/manifest.hpp"

namespace rsn {

struct ModelSelection {
  std::string directory;
  ModelManifest manifest;
};

// Entry point used by main().
int run_cli(const std::vector<std::string>& arguments);

int command_devices(const std::vector<std::string>& arguments);
int command_permission(const std::vector<std::string>& arguments);
int command_backends(const std::vector<std::string>& arguments);
int command_models(const std::vector<std::string>& arguments);
int command_check(const std::vector<std::string>& arguments);
int command_transcribe(const std::vector<std::string>& arguments);
int command_serve(const std::vector<std::string>& arguments);
int command_doctor(const std::vector<std::string>& arguments);

// Resolves --model / --model-id into a validated model directory + manifest.
bool resolve_model(const ArgParser& parser, ModelSelection& selection, Failure& failure);

// Locates the Silero VAD asset in the cache, installing it when the registry
// lists a download and `allow_download` is set.
bool resolve_vad_asset(bool allow_download, std::string& path, Failure& failure);

// Resolves the requested language against the manifest capabilities.
bool resolve_language(const ModelManifest& manifest, const std::string& requested,
                      std::string& resolved, Failure& failure);

// Prints a failure as a single JSON object on stderr and returns the exit code.
int report_failure(const Failure& failure);

std::string help_text();

}  // namespace rsn
