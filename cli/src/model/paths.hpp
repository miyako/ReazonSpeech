#pragma once

#include <string>

namespace rsn {

// Model ids become directory names, so they are restricted to a safe alphabet.
bool is_valid_model_id(const std::string& id);

std::string cache_root();

// <root>/<id>
std::string model_directory(const std::string& root, const std::string& id);

std::string installed_manifest_path(const std::string& model_dir);

// Voice activity detection assets live in <root>/_assets/silero-vad.
std::string assets_directory(const std::string& root);
std::string vad_directory(const std::string& root);
std::string vad_model_path(const std::string& root);

// Optional registry override for offline/air-gapped installs.
std::string registry_override_path();

}  // namespace rsn
