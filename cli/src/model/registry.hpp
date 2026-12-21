#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common/errors.hpp"
#include "json.hpp"

namespace rsn {

struct RegistryDownload {
  std::string path;
  std::string url;
  std::string sha256;
  int64_t size = 0;

  nlohmann::json to_json() const;
};

struct RegistryEntry {
  std::string id;
  std::string name;
  std::string status;
  std::string description;
  std::string quantization;
  bool available = true;
  std::string unavailable_reason;
  std::vector<RegistryDownload> downloads;
  nlohmann::json manifest = nullptr;  // complete manifest.json for the model

  nlohmann::json to_json(bool detailed) const;
};

struct Registry {
  int schema_version = 0;
  std::string updated;
  std::vector<RegistryEntry> models;
  std::vector<RegistryEntry> assets;
};

bool parse_registry(const nlohmann::json& value, Registry& registry, Failure& failure);
bool load_registry_file(const std::string& path, Registry& registry, Failure& failure);

// Registry embedded in the executable at build time.
const Registry& builtin_registry();
const Registry& active_registry(bool& from_file);

const RegistryEntry* find_entry(const Registry& registry, const std::string& id);
const RegistryEntry* find_model(const Registry& registry, const std::string& id);
const RegistryEntry* find_asset(const Registry& registry, const std::string& id);

}  // namespace rsn
