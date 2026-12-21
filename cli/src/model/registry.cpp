#include "model/registry.hpp"

#include <mutex>

#include "common/logger.hpp"
#include "common/utils.hpp"
#include "generated.hpp"
#include "model/manifest.hpp"
#include "model/paths.hpp"

namespace rsn {
namespace {

bool parse_entry(const nlohmann::json& value, RegistryEntry& entry, bool is_asset,
                 Failure& failure) {
  const auto invalid = [&](const std::string& message) {
    failure = fail(errors::kManifestInvalid, "registry entry is invalid: " + message);
    return false;
  };
  if (!value.is_object()) {
    return invalid("entry must be an object");
  }
  if (!value.contains("id") || !value["id"].is_string()) {
    return invalid("missing id");
  }
  entry.id = value["id"].get<std::string>();
  if (!is_valid_model_id(entry.id)) {
    return invalid("invalid id: " + entry.id);
  }
  if (value.contains("name") && value["name"].is_string()) {
    entry.name = value["name"].get<std::string>();
  }
  if (entry.name.empty()) {
    entry.name = entry.id;
  }
  if (value.contains("status") && value["status"].is_string()) {
    entry.status = value["status"].get<std::string>();
  }
  if (entry.status.empty()) {
    entry.status = "experimental";
  }
  if (value.contains("description") && value["description"].is_string()) {
    entry.description = value["description"].get<std::string>();
  }
  if (value.contains("quantization") && value["quantization"].is_string()) {
    entry.quantization = value["quantization"].get<std::string>();
  }
  if (value.contains("available") && value["available"].is_boolean()) {
    entry.available = value["available"].get<bool>();
  }
  if (value.contains("unavailable_reason") && value["unavailable_reason"].is_string()) {
    entry.unavailable_reason = value["unavailable_reason"].get<std::string>();
  }
  if (value.contains("manifest") && value["manifest"].is_object()) {
    entry.manifest = value["manifest"];
  }
  // Asset manifest objects (the Silero VAD model) describe a single file rather
  // than a full ASR model, so only model entries are validated as manifests.
  if (!is_asset && entry.manifest.is_object()) {
    ModelManifest parsed;
    Failure manifest_failure;
    if (!parse_manifest(entry.manifest, parsed, manifest_failure)) {
      return invalid("manifest: " + manifest_failure.message);
    }
  }
  if (value.contains("downloads") && value["downloads"].is_array()) {
    for (const auto& item : value["downloads"]) {
      if (!item.is_object() || !item.contains("path") || !item["path"].is_string() ||
          !item.contains("url") || !item["url"].is_string()) {
        return invalid("download entries require path and url");
      }
      RegistryDownload download;
      download.path = item["path"].get<std::string>();
      download.url = item["url"].get<std::string>();
      if (item.contains("sha256") && item["sha256"].is_string()) {
        download.sha256 = item["sha256"].get<std::string>();
      }
      if (item.contains("size") && item["size"].is_number_integer()) {
        download.size = item["size"].get<int64_t>();
      }
      if (download.sha256.size() != 64) {
        return invalid("download for " + download.path + " needs a pinned sha256");
      }
      if (!starts_with(download.url, "https://")) {
        return invalid("download for " + download.path + " must use HTTPS");
      }
      entry.downloads.push_back(download);
    }
  }
  if (!is_asset && entry.available) {
    if (!entry.manifest.is_object()) {
      return invalid("available model " + entry.id + " needs a manifest");
    }
    if (entry.downloads.empty()) {
      return invalid("available model " + entry.id + " needs download entries");
    }
  }
  return true;
}

Registry parse_builtin() {
  Registry registry;
  Failure failure;
  nlohmann::json value;
  try {
    value = nlohmann::json::parse(kRegistryJson);
  } catch (const std::exception& error) {
    log_error("the built-in registry is not valid JSON",
              {{"detail", std::string(error.what())}});
    return registry;
  }
  if (!parse_registry(value, registry, failure)) {
    log_error("the built-in registry failed validation", {{"detail", failure.message}});
  }
  return registry;
}

}  // namespace

nlohmann::json RegistryDownload::to_json() const {
  return {{"path", path}, {"url", url}, {"sha256", sha256}, {"size", size}};
}

nlohmann::json RegistryEntry::to_json(bool detailed) const {
  nlohmann::json value = {{"id", id},       {"name", name},
                          {"status", status}, {"available", available}};
  if (!description.empty()) {
    value["description"] = description;
  }
  if (!quantization.empty()) {
    value["quantization"] = quantization;
  }
  if (!unavailable_reason.empty()) {
    value["unavailable_reason"] = unavailable_reason;
  }
  if (manifest.is_object()) {
    if (manifest.contains("language")) {
      value["language"] = manifest["language"];
    }
    if (manifest.contains("capabilities")) {
      value["capabilities"] = manifest["capabilities"];
    }
    if (manifest.contains("architecture")) {
      value["architecture"] = manifest["architecture"];
    }
    if (detailed && manifest.contains("files")) {
      value["files"] = manifest["files"];
    }
    if (detailed && manifest.contains("source")) {
      value["source"] = manifest["source"];
    }
    if (detailed && manifest.contains("engine")) {
      value["engine"] = manifest["engine"];
    }
  }
  return value;
}

bool parse_registry(const nlohmann::json& value, Registry& registry, Failure& failure) {
  registry = Registry();
  if (!value.is_object()) {
    failure = fail(errors::kManifestInvalid, "registry must be a JSON object");
    return false;
  }
  if (!value.contains("schema_version") || !value["schema_version"].is_number_integer() ||
      value["schema_version"].get<int>() != 1) {
    failure = fail(errors::kManifestInvalid, "registry.schema_version must be 1");
    return false;
  }
  registry.schema_version = 1;
  if (value.contains("updated") && value["updated"].is_string()) {
    registry.updated = value["updated"].get<std::string>();
  }
  const auto collect = [&](const char* key, std::vector<RegistryEntry>& target, bool is_asset) {
    if (!value.contains(key)) {
      return true;
    }
    if (!value[key].is_array()) {
      failure = fail(errors::kManifestInvalid, std::string("registry.") + key + " must be an array");
      return false;
    }
    for (const auto& item : value[key]) {
      RegistryEntry entry;
      if (!parse_entry(item, entry, is_asset, failure)) {
        return false;
      }
      for (const auto& existing : target) {
        if (existing.id == entry.id) {
          failure = fail(errors::kManifestInvalid, "duplicate registry id: " + entry.id);
          return false;
        }
      }
      target.push_back(entry);
    }
    return true;
  };
  if (!collect("models", registry.models, false)) {
    return false;
  }
  if (!collect("assets", registry.assets, true)) {
    return false;
  }
  if (registry.models.empty()) {
    failure = fail(errors::kManifestInvalid, "registry.models must not be empty");
    return false;
  }
  return true;
}

bool load_registry_file(const std::string& path, Registry& registry, Failure& failure) {
  std::string text;
  if (!read_file(path, text, failure)) {
    failure = fail(errors::kManifestInvalid, "cannot read registry: " + path, {{"path", path}});
    return false;
  }
  nlohmann::json value;
  try {
    value = nlohmann::json::parse(text);
  } catch (const std::exception& error) {
    failure = fail(errors::kManifestInvalid,
                   std::string("registry is not valid JSON: ") + error.what(), {{"path", path}});
    return false;
  }
  if (!parse_registry(value, registry, failure)) {
    if (failure.details.is_object()) {
      failure.details["path"] = path;
    }
    return false;
  }
  return true;
}

const Registry& builtin_registry() {
  static const Registry registry = parse_builtin();
  return registry;
}

const Registry& active_registry(bool& from_file) {
  const std::string override_path = registry_override_path();
  if (override_path.empty()) {
    from_file = false;
    return builtin_registry();
  }
  static std::mutex mutex;
  static Registry loaded;
  static bool loaded_ok = false;
  static std::string loaded_path;
  std::lock_guard<std::mutex> guard(mutex);
  if (loaded_path != override_path) {
    loaded_path = override_path;
    Failure failure;
    loaded_ok = load_registry_file(override_path, loaded, failure);
    if (!loaded_ok) {
      log_error("cannot load the registry override; using the built-in registry",
                {{"path", override_path}, {"detail", failure.message}});
      loaded = Registry();
    }
  }
  if (!loaded_ok) {
    from_file = false;
    return builtin_registry();
  }
  from_file = true;
  return loaded;
}

const RegistryEntry* find_entry(const Registry& registry, const std::string& id) {
  for (const auto& entry : registry.models) {
    if (entry.id == id) {
      return &entry;
    }
  }
  for (const auto& entry : registry.assets) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

const RegistryEntry* find_model(const Registry& registry, const std::string& id) {
  for (const auto& entry : registry.models) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

const RegistryEntry* find_asset(const Registry& registry, const std::string& id) {
  for (const auto& entry : registry.assets) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

}  // namespace rsn
