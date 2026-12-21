#include "model/manifest.hpp"

#include <algorithm>
#include <cctype>

#include "common/sha256.hpp"
#include "common/utils.hpp"

namespace rsn {
namespace {

bool is_hex_sha256(const std::string& text) {
  if (text.size() != 64) {
    return false;
  }
  return std::all_of(text.begin(), text.end(),
                     [](unsigned char c) { return std::isxdigit(c) != 0; });
}

bool is_placeable_relative_path(const std::string& path) {
  if (path.empty() || path.find('\\') != std::string::npos || path[0] == '/') {
    return false;
  }
  if (path.size() > 1 && path[1] == ':') {
    return false;
  }
  size_t start = 0;
  while (start <= path.size()) {
    const size_t end = path.find('/', start);
    const std::string token =
        path.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (token.empty() || token == "." || token == "..") {
      return false;
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return true;
}

const char* kRequiredFiles[] = {"encoder", "decoder", "joiner", "tokens"};

}  // namespace

bool ManifestFile::has_real_hash() const {
  return valid_hash_format() && sha256.find("REQUIRED") == std::string::npos &&
         sha256.find("TODO") == std::string::npos;
}

bool ManifestFile::valid_hash_format() const { return is_hex_sha256(sha256); }

nlohmann::json ManifestFile::to_json() const {
  return {{"path", path}, {"sha256", sha256}, {"size", size}};
}

nlohmann::json Capabilities::to_json() const {
  return {{"offline", offline},
          {"native_streaming", native_streaming},
          {"vad", vad},
          {"partial_hypotheses", partial_hypotheses},
          {"sentence_timestamps", sentence_timestamps},
          {"word_timestamps", word_timestamps},
          {"speaker_diarization", speaker_diarization},
          {"languages", languages}};
}

const ManifestFile* ModelManifest::file(const std::string& key) const {
  const auto it = files.find(key);
  return it == files.end() ? nullptr : &it->second;
}

bool ModelManifest::language_supported(const std::string& code) const {
  return std::find(language.supported.begin(), language.supported.end(), code) !=
         language.supported.end();
}

bool parse_manifest(const nlohmann::json& value, ModelManifest& manifest, Failure& failure) {
  manifest = ModelManifest();
  manifest.raw = value;
  const auto invalid = [&](const std::string& message) {
    failure = fail(errors::kManifestInvalid, message);
    return false;
  };
  if (!value.is_object()) {
    return invalid("manifest must be a JSON object");
  }
  if (!value.contains("schema_version") || !value["schema_version"].is_number_integer()) {
    return invalid("manifest.schema_version must be an integer");
  }
  manifest.schema_version = value["schema_version"].get<int>();
  if (manifest.schema_version != 1) {
    return invalid("unsupported manifest.schema_version: " +
                   std::to_string(manifest.schema_version));
  }
  const auto require_string = [&](const nlohmann::json& parent, const char* key,
                                  std::string& out, const std::string& prefix) {
    if (!parent.contains(key) || !parent[key].is_string()) {
      failure = fail(errors::kManifestInvalid, prefix + "." + key + " must be a string");
      return false;
    }
    out = parent[key].get<std::string>();
    if (out.empty()) {
      failure = fail(errors::kManifestInvalid, prefix + "." + key + " must not be empty");
      return false;
    }
    return true;
  };

  if (!require_string(value, "id", manifest.id, "manifest")) {
    return false;
  }
  if (!require_string(value, "name", manifest.name, "manifest")) {
    return false;
  }
  require_string(value, "architecture", manifest.architecture, "manifest");
  require_string(value, "status", manifest.status, "manifest");

  if (value.contains("language") && value["language"].is_object()) {
    const auto& language = value["language"];
    if (language.contains("supported") && language["supported"].is_array()) {
      for (const auto& code : language["supported"]) {
        if (code.is_string()) {
          manifest.language.supported.push_back(code.get<std::string>());
        }
      }
    }
    if (language.contains("default") && language["default"].is_string()) {
      manifest.language.default_language = language["default"].get<std::string>();
    }
  }
  if (manifest.language.supported.empty()) {
    return invalid("manifest.language.supported must list at least one language");
  }
  if (manifest.language.default_language.empty()) {
    manifest.language.default_language = manifest.language.supported.front();
  }
  if (!manifest.language_supported(manifest.language.default_language)) {
    return invalid("manifest.language.default is not listed in language.supported");
  }

  if (!value.contains("engine") || !value["engine"].is_object()) {
    return invalid("manifest.engine must be an object");
  }
  if (!require_string(value["engine"], "name", manifest.engine.name, "manifest.engine")) {
    return false;
  }
  require_string(value["engine"], "version", manifest.engine.version, "manifest.engine");
  require_string(value["engine"], "api", manifest.engine.api, "manifest.engine");
  if (manifest.engine.name != "sherpa-onnx") {
    return invalid("unsupported engine: " + manifest.engine.name);
  }

  if (value.contains("source") && value["source"].is_object()) {
    const auto& source = value["source"];
    require_string(source, "type", manifest.source.type, "manifest.source");
    require_string(source, "repository", manifest.source.repository, "manifest.source");
    require_string(source, "revision", manifest.source.revision, "manifest.source");
    require_string(source, "license", manifest.source.license, "manifest.source");
    if (source.contains("license_url") && source["license_url"].is_string()) {
      manifest.source.license_url = source["license_url"].get<std::string>();
    }
  }

  if (value.contains("audio") && value["audio"].is_object()) {
    const auto& audio = value["audio"];
    if (audio.contains("sample_rate") && audio["sample_rate"].is_number_integer()) {
      manifest.audio.sample_rate = audio["sample_rate"].get<int>();
    }
    if (audio.contains("channels") && audio["channels"].is_number_integer()) {
      manifest.audio.channels = audio["channels"].get<int>();
    }
    if (audio.contains("sample_type") && audio["sample_type"].is_string()) {
      manifest.audio.sample_type = audio["sample_type"].get<std::string>();
    }
    if (audio.contains("feature_dimension") && audio["feature_dimension"].is_number_integer()) {
      manifest.audio.feature_dimension = audio["feature_dimension"].get<int>();
    }
  }
  if (manifest.audio.channels != 1) {
    return invalid("manifest.audio.channels must be 1");
  }

  if (!value.contains("recognizer") || !value["recognizer"].is_object()) {
    return invalid("manifest.recognizer must be an object");
  }
  if (!require_string(value["recognizer"], "model_type", manifest.recognizer.model_type,
                      "manifest.recognizer")) {
    return false;
  }
  if (value["recognizer"].contains("decoding_method") &&
      value["recognizer"]["decoding_method"].is_string()) {
    manifest.recognizer.decoding_method =
        value["recognizer"]["decoding_method"].get<std::string>();
  }
  if (value["recognizer"].contains("timestamps") &&
      value["recognizer"]["timestamps"].is_boolean()) {
    manifest.recognizer.timestamps = value["recognizer"]["timestamps"].get<bool>();
  }

  if (value.contains("capabilities") && value["capabilities"].is_object()) {
    const auto& capabilities = value["capabilities"];
    const auto flag = [&](const char* key, bool& target) {
      if (capabilities.contains(key) && capabilities[key].is_boolean()) {
        target = capabilities[key].get<bool>();
      }
    };
    flag("offline", manifest.capabilities.offline);
    flag("native_streaming", manifest.capabilities.native_streaming);
    flag("vad", manifest.capabilities.vad);
    flag("partial_hypotheses", manifest.capabilities.partial_hypotheses);
    flag("sentence_timestamps", manifest.capabilities.sentence_timestamps);
    flag("word_timestamps", manifest.capabilities.word_timestamps);
    flag("speaker_diarization", manifest.capabilities.speaker_diarization);
    if (capabilities.contains("languages") && capabilities["languages"].is_array()) {
      for (const auto& code : capabilities["languages"]) {
        if (code.is_string()) {
          manifest.capabilities.languages.push_back(code.get<std::string>());
        }
      }
    }
  }
  if (manifest.capabilities.languages.empty()) {
    manifest.capabilities.languages = manifest.language.supported;
  }

  if (value.contains("quantization") && value["quantization"].is_object()) {
    manifest.quantization = value["quantization"];
  }

  if (!value.contains("files") || !value["files"].is_object()) {
    return invalid("manifest.files must be an object");
  }
  const auto& files = value["files"];
  for (auto it = files.begin(); it != files.end(); ++it) {
    if (!it.value().is_object()) {
      return invalid("manifest.files." + it.key() + " must be an object");
    }
  }
  for (const char* key : kRequiredFiles) {
    if (!files.contains(key)) {
      return invalid(std::string("manifest.files is missing \"") + key + "\"");
    }
    ManifestFile entry;
    if (!require_string(files[key], "path", entry.path, std::string("manifest.files.") + key)) {
      return false;
    }
    if (!is_placeable_relative_path(entry.path)) {
      return invalid(std::string("manifest.files.") + key +
                     ".path must be a plain relative file name");
    }
    if (!files[key].contains("sha256") || !files[key]["sha256"].is_string()) {
      return invalid(std::string("manifest.files.") + key + ".sha256 must be a string");
    }
    entry.sha256 = files[key]["sha256"].get<std::string>();
    if (!is_hex_sha256(entry.sha256)) {
      return invalid(std::string("manifest.files.") + key +
                     ".sha256 must be 64 hexadecimal characters");
    }
    if (files[key].contains("size") && files[key]["size"].is_number_integer()) {
      entry.size = files[key]["size"].get<int64_t>();
    }
    if (entry.size < 0) {
      return invalid(std::string("manifest.files.") + key + ".size must not be negative");
    }
    manifest.files[key] = entry;
  }

  if (files.contains("vad")) {
    ManifestFile entry;
    if (!require_string(files["vad"], "path", entry.path, "manifest.files.vad")) {
      return false;
    }
    if (!is_placeable_relative_path(entry.path)) {
      return invalid("manifest.files.vad.path must be a plain relative file name");
    }
    if (files["vad"].contains("sha256") && files["vad"]["sha256"].is_string()) {
      entry.sha256 = files["vad"]["sha256"].get<std::string>();
    }
    if (files["vad"].contains("size") && files["vad"]["size"].is_number_integer()) {
      entry.size = files["vad"]["size"].get<int64_t>();
    }
    manifest.files["vad"] = entry;
    manifest.capabilities.vad = true;
  }

  return true;
}

bool load_manifest_file(const std::string& path, ModelManifest& manifest, Failure& failure) {
  std::string text;
  if (!read_file(path, text, failure)) {
    if (failure.code == errors::kModelNotFound) {
      failure = fail(errors::kManifestMissing, "manifest not found: " + path, {{"path", path}});
    }
    return false;
  }
  nlohmann::json value;
  try {
    value = nlohmann::json::parse(text);
  } catch (const std::exception& error) {
    failure = fail(errors::kManifestInvalid,
                   std::string("manifest is not valid JSON: ") + error.what(), {{"path", path}});
    return false;
  }
  if (!parse_manifest(value, manifest, failure)) {
    if (failure.details.is_object()) {
      failure.details["path"] = path;
    }
    return false;
  }
  return true;
}

bool validate_manifest_files(const ModelManifest& manifest, const std::string& directory,
                             bool deep, nlohmann::json& report, Failure& failure) {
  nlohmann::json checks = nlohmann::json::array();
  bool ok = true;
  const auto add = [&](const std::string& name, bool passed, const std::string& detail) {
    nlohmann::json entry = {{"check", name}, {"status", passed ? "passed" : "failed"}};
    if (!detail.empty()) {
      entry["detail"] = detail;
    }
    checks.push_back(entry);
    if (!passed) {
      ok = false;
    }
  };

  for (const char* key : kRequiredFiles) {
    const ManifestFile* entry = manifest.file(key);
    if (entry == nullptr) {
      add(std::string("file.") + key, false, "manifest does not declare this file");
      continue;
    }
    const std::string path = join_path(directory, entry->path);
    if (!is_file(path)) {
      add(std::string("file.") + key, false, "missing file: " + entry->path);
      continue;
    }
    const int64_t size = file_size(path);
    if (entry->size > 0 && size != entry->size) {
      add(std::string("file.") + key, false,
          "size mismatch: expected " + std::to_string(entry->size) + " bytes, found " +
              std::to_string(size));
      continue;
    }
    if (!deep) {
      add(std::string("file.") + key, true, "present");
      continue;
    }
    std::string digest;
    std::string error;
    if (!Sha256::file_digest(path, digest, error)) {
      add(std::string("file.") + key, false, error);
      continue;
    }
    if (digest != entry->sha256) {
      add(std::string("file.") + key, false,
          "sha256 mismatch: expected " + entry->sha256 + ", found " + digest);
      continue;
    }
    add(std::string("file.") + key, true, "sha256 verified");
  }

  if (const ManifestFile* vad = manifest.file("vad")) {
    const std::string path = join_path(directory, vad->path);
    if (!is_file(path)) {
      add("file.vad", false, "missing file: " + vad->path);
    } else if (deep && vad->valid_hash_format()) {
      std::string digest;
      std::string error;
      if (!Sha256::file_digest(path, digest, error) || digest != vad->sha256) {
        add("file.vad", false, error.empty() ? "sha256 mismatch" : error);
      } else {
        add("file.vad", true, "sha256 verified");
      }
    } else {
      add("file.vad", true, "present");
    }
  }

  report = {{"manifest", manifest.id}, {"directory", directory}, {"deep", deep},
            {"checks", checks}, {"ok", ok}};
  if (!ok) {
    failure = fail(errors::kManifestInvalid,
                   "model files failed validation: " + manifest.id,
                   {{"directory", directory}, {"checks", checks}});
  }
  return ok;
}

}  // namespace rsn
