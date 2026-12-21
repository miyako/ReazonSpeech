#include "model/installer.hpp"

#include <filesystem>
#include <vector>

#include "common/http.hpp"
#include "common/logger.hpp"
#include "common/sha256.hpp"
#include "common/utils.hpp"
#include "model/manifest.hpp"
#include "model/paths.hpp"

namespace fs = std::filesystem;

namespace rsn {
namespace {

bool file_matches(const std::string& path, const RegistryDownload& download, bool& matched,
                  Failure& failure) {
  matched = false;
  if (!is_file(path)) {
    return true;
  }
  if (download.size > 0 && file_size(path) != download.size) {
    return true;
  }
  std::string digest;
  std::string error;
  if (!Sha256::file_digest(path, digest, error)) {
    failure = fail(errors::kAudioReadFailed, error, {{"path", path}});
    return false;
  }
  matched = digest == download.sha256;
  return true;
}

}  // namespace

std::string entry_directory(const std::string& root, const RegistryEntry& entry, bool is_asset) {
  return is_asset ? join_path(assets_directory(root), entry.id)
                  : model_directory(root, entry.id);
}

bool install_entry(const RegistryEntry& entry, const std::string& root, bool is_asset,
                   const InstallOptions& options, nlohmann::json& report, Failure& failure) {
  if (!entry.available) {
    failure = fail(errors::kModelNotFound,
                   "model is not available: " + entry.id +
                       (entry.unavailable_reason.empty()
                            ? std::string()
                            : " (" + entry.unavailable_reason + ")"),
                   {{"id", entry.id}});
    return false;
  }
  if (entry.downloads.empty()) {
    failure = fail(errors::kModelNotFound, "model has no downloads registered: " + entry.id,
                   {{"id", entry.id}});
    return false;
  }

  const std::string directory = entry_directory(root, entry, is_asset);
  if (!make_directories(directory, failure)) {
    return false;
  }

  nlohmann::json files = nlohmann::json::array();
  int64_t downloaded_bytes = 0;
  int64_t cached_bytes = 0;

  for (const auto& download : entry.downloads) {
    const std::string destination = join_path(directory, download.path);
    bool matched = false;
    if (!file_matches(destination, download, matched, failure)) {
      return false;
    }
    if (matched && !options.force) {
      cached_bytes += download.size;
      files.push_back({{"path", download.path},
                       {"size", download.size},
                       {"sha256", download.sha256},
                       {"status", "cached"}});
      continue;
    }
    if (options.verify_only) {
      failure = fail(errors::kModelNotFound,
                     "file is missing or does not match the registry: " + download.path,
                     {{"id", entry.id}, {"path", destination}});
      return false;
    }

    const std::string partial = destination + ".part";
    if (is_file(partial)) {
      std::error_code ignored;
      fs::remove(fs::path(partial), ignored);
    }
    log_info("downloading model file",
             {{"id", entry.id}, {"file", download.path}, {"url", download.url}});
    const HttpResult result = http_download(
        download.url, partial, [&](const HttpProgress& progress_update) {
          if (options.progress) {
            InstallProgress update;
            update.id = entry.id;
            update.file = download.path;
            update.received = progress_update.received;
            update.total = progress_update.total;
            options.progress(update);
          }
        });
    if (!result.ok) {
      std::error_code ignored;
      fs::remove(fs::path(partial), ignored);
      failure = fail(errors::kDownloadFailed,
                     "download failed for " + download.path + ": " + result.error,
                     {{"id", entry.id}, {"url", download.url}, {"status", result.status}});
      return false;
    }
    std::string digest;
    std::string error;
    if (!Sha256::file_digest(partial, digest, error)) {
      std::error_code ignored;
      fs::remove(fs::path(partial), ignored);
      failure = fail(errors::kDownloadFailed, "cannot hash the downloaded file: " + error,
                     {{"id", entry.id}, {"file", download.path}});
      return false;
    }
    if (digest != download.sha256) {
      std::error_code ignored;
      fs::remove(fs::path(partial), ignored);
      failure = fail(errors::kModelHashMismatch,
                     "downloaded file does not match the pinned sha256: " + download.path,
                     {{"id", entry.id},
                      {"expected", download.sha256},
                      {"actual", digest},
                      {"url", download.url}});
      return false;
    }
    if (download.size > 0 && file_size(partial) != download.size) {
      const int64_t actual = file_size(partial);
      std::error_code ignored;
      fs::remove(fs::path(partial), ignored);
      failure = fail(errors::kModelHashMismatch,
                     "downloaded file does not match the pinned size: " + download.path,
                     {{"id", entry.id}, {"expected", download.size}, {"actual", actual}});
      return false;
    }
    std::error_code ec;
    fs::rename(fs::path(partial), fs::path(destination), ec);
    if (ec) {
      failure = fail(errors::kDownloadFailed,
                     "cannot move the downloaded file into place: " + download.path,
                     {{"id", entry.id}, {"detail", ec.message()}});
      return false;
    }
    downloaded_bytes += download.size;
    files.push_back({{"path", download.path},
                     {"size", download.size},
                     {"sha256", download.sha256},
                     {"status", "downloaded"}});
  }

  // manifest.json is written last: its presence marks a complete installation.
  nlohmann::json manifest = entry.manifest.is_object() ? entry.manifest : nlohmann::json::object();
  if (manifest.is_object()) {
    const std::string manifest_text = manifest.dump(2) + "\n";
    if (!write_file_atomic(installed_manifest_path(directory), manifest_text, failure)) {
      return false;
    }
  }

  report = {{"id", entry.id},
            {"directory", directory},
            {"files", files},
            {"bytes_downloaded", downloaded_bytes},
            {"bytes_cached", cached_bytes},
            {"manifest", installed_manifest_path(directory)}};
  return true;
}

bool remove_installed(const std::string& directory, Failure& failure) {
  if (!file_exists(directory)) {
    return true;
  }
  return remove_tree(directory, failure);
}

}  // namespace rsn
