#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "common/errors.hpp"
#include "json.hpp"
#include "model/registry.hpp"

namespace rsn {

struct InstallProgress {
  std::string id;
  std::string file;
  int64_t received = 0;
  int64_t total = 0;
};

struct InstallOptions {
  bool force = false;      // re-download even when a valid copy exists
  bool verify_only = false;  // hash existing files, never download
  std::function<void(const InstallProgress&)> progress;
};

// Installs one registry entry into the cache. Files are hash-verified before
// they are moved into place and manifest.json is written last, so a partially
// downloaded model is never usable.
bool install_entry(const RegistryEntry& entry, const std::string& root, bool is_asset,
                   const InstallOptions& options, nlohmann::json& report, Failure& failure);

bool remove_installed(const std::string& directory, Failure& failure);

// Directory the entry installs into.
std::string entry_directory(const std::string& root, const RegistryEntry& entry, bool is_asset);

}  // namespace rsn
