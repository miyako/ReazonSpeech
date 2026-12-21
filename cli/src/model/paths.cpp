#include "model/paths.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "common/utils.hpp"
#include "model/manifest.hpp"

namespace rsn {

bool is_valid_model_id(const std::string& id) {
  if (id.empty() || id.size() > 96) {
    return false;
  }
  if (!std::isalnum(static_cast<unsigned char>(id.front()))) {
    return false;
  }
  return std::all_of(id.begin(), id.end(), [](unsigned char c) {
    return std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.';
  });
}

std::string cache_root() { return default_cache_dir(); }

std::string model_directory(const std::string& root, const std::string& id) {
  return join_path(root, id);
}

std::string installed_manifest_path(const std::string& model_dir) {
  return join_path(model_dir, kManifestFilename);
}

std::string assets_directory(const std::string& root) { return join_path(root, "_assets"); }

std::string vad_directory(const std::string& root) {
  return join_path(assets_directory(root), "silero-vad");
}

std::string vad_model_path(const std::string& root) {
  return join_path(vad_directory(root), "silero_vad.onnx");
}

std::string registry_override_path() {
  if (const char* value = std::getenv("REAZONSPEECH_REGISTRY")) {
    return std::string(value);
  }
  return std::string();
}

}  // namespace rsn
