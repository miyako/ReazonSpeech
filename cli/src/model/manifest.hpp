#pragma once

#include <map>
#include <string>
#include <vector>

#include "common/errors.hpp"
#include "json.hpp"

namespace rsn {

struct ManifestFile {
  std::string path;
  std::string sha256;
  int64_t size = 0;

  bool has_real_hash() const;
  bool valid_hash_format() const;
  nlohmann::json to_json() const;
};

struct LanguageInfo {
  std::vector<std::string> supported;
  std::string default_language;
};

struct EngineInfo {
  std::string name;
  std::string version;
  std::string api;
};

struct SourceInfo {
  std::string type;
  std::string repository;
  std::string revision;
  std::string license;
  std::string license_url;
};

struct AudioInfo {
  int sample_rate = 16000;
  int channels = 1;
  std::string sample_type = "float32";
  int feature_dimension = 80;
};

struct RecognizerInfo {
  std::string model_type;
  std::string decoding_method = "greedy_search";
  bool timestamps = false;
};

struct Capabilities {
  bool offline = true;
  bool native_streaming = false;
  bool vad = false;
  bool partial_hypotheses = false;
  bool sentence_timestamps = false;
  bool word_timestamps = false;
  bool speaker_diarization = false;
  std::vector<std::string> languages;

  nlohmann::json to_json() const;
};

struct ModelManifest {
  int schema_version = 0;
  std::string id;
  std::string name;
  std::string architecture;
  std::string status;
  LanguageInfo language;
  EngineInfo engine;
  SourceInfo source;
  AudioInfo audio;
  RecognizerInfo recognizer;
  Capabilities capabilities;
  std::map<std::string, ManifestFile> files;
  nlohmann::json quantization = nlohmann::json::object();
  nlohmann::json raw;

  const ManifestFile* file(const std::string& key) const;
  bool language_supported(const std::string& code) const;
};

// Parses and structurally validates a manifest object.
bool parse_manifest(const nlohmann::json& value, ModelManifest& manifest, Failure& failure);

bool load_manifest_file(const std::string& path, ModelManifest& manifest, Failure& failure);

// Verifies the manifest against its directory. With `deep`, every file size and
// SHA-256 is checked; the report lists one entry per check.
bool validate_manifest_files(const ModelManifest& manifest, const std::string& directory,
                             bool deep, nlohmann::json& report, Failure& failure);

constexpr const char* kManifestFilename = "manifest.json";

}  // namespace rsn
