#include <algorithm>
#include <cstdio>

#include "commands/commands.hpp"
#include "common/logger.hpp"
#include "common/utils.hpp"
#include "generated.hpp"
#include "model/installer.hpp"
#include "model/paths.hpp"
#include "model/registry.hpp"

namespace rsn {
namespace {

void print_json(const nlohmann::json& value) {
  std::printf("%s\n", value.dump(2, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
  std::fflush(stdout);
}

const Registry& current_registry() {
  bool from_file = false;
  return active_registry(from_file);
}

}  // namespace

int report_failure(const Failure& failure) {
  nlohmann::json payload = {{"protocol", kProtocolVersion},
                            {"ok", false},
                            {"error",
                             {{"code", failure.code},
                              {"message", failure.message},
                              {"details", failure.details}}}};
  std::fprintf(stderr, "%s\n",
               payload.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
  std::fflush(stderr);
  return static_cast<int>(failure.exit);
}

bool resolve_model(const ArgParser& parser, ModelSelection& selection, Failure& failure) {
  const bool has_path = parser.has("model");
  const bool has_id = parser.has("model-id");
  if (has_path == has_id) {
    failure = fail(errors::kInvalidArgument,
                   "exactly one of --model or --model-id is required",
                   {{"options", nlohmann::json::array({"model", "model-id"})}});
    return false;
  }

  std::string directory;
  if (has_path) {
    directory = parser.get("model");
    if (!is_directory(directory)) {
      failure = fail(errors::kModelNotFound, "model directory not found: " + directory,
                     {{"path", directory}});
      return false;
    }
  } else {
    const std::string id = parser.get("model-id");
    if (!is_valid_model_id(id)) {
      failure = fail(errors::kInvalidArgument, "invalid model id: " + id, {{"id", id}});
      return false;
    }
    directory = model_directory(cache_root(), id);
    if (!is_file(installed_manifest_path(directory))) {
      failure = fail(errors::kModelNotFound, "model is not installed: " + id,
                     {{"id", id},
                      {"directory", directory},
                      {"hint", "run: reazonspeech-cli models download --id " + id}});
      return false;
    }
  }

  if (!load_manifest_file(installed_manifest_path(directory), selection.manifest, failure)) {
    return false;
  }

  const std::string requested_type = parser.get("model-type", "auto");
  if (requested_type != "auto" && requested_type != selection.manifest.architecture) {
    failure = fail(errors::kModelIncompatible,
                   "model type mismatch: the manifest declares " +
                       selection.manifest.architecture + " but " + requested_type +
                       " was requested",
                   {{"model_type", requested_type}, {"manifest", selection.manifest.architecture}});
    return false;
  }
  selection.directory = directory;
  return true;
}

bool resolve_vad_asset(bool allow_download, std::string& path, Failure& failure) {
  const std::string root = cache_root();
  const std::string existing = vad_model_path(root);
  if (is_file(existing)) {
    path = existing;
    return true;
  }
  const Registry& registry = current_registry();
  const RegistryEntry* entry = find_asset(registry, "silero-vad");
  if (entry == nullptr) {
    failure = fail(errors::kVadLoadFailed,
                   "the silero-vad asset is not listed in the bundled registry");
    return false;
  }
  if (!allow_download) {
    failure = fail(errors::kVadLoadFailed,
                   "voice activity detection model is not installed: " + existing,
                   {{"path", existing},
                    {"hint", "run: reazonspeech-cli models download --id silero-vad"}});
    return false;
  }
  InstallOptions options;
  nlohmann::json report;
  Failure install_failure;
  if (!install_entry(*entry, root, true, options, report, install_failure)) {
    failure = install_failure;
    return false;
  }
  path = vad_model_path(root);
  if (!is_file(path)) {
    failure = fail(errors::kVadLoadFailed,
                   "voice activity detection model installation did not produce " + path);
    return false;
  }
  return true;
}

bool resolve_language(const ModelManifest& manifest, const std::string& requested,
                      std::string& resolved, Failure& failure) {
  const std::string value = requested.empty() ? "auto" : requested;
  if (value != "auto" && value != "ja" && value != "en" && value != "ja-en") {
    failure = fail(errors::kInvalidArgument, "unsupported --language value: " + value,
                   {{"language", value},
                    {"allowed", nlohmann::json::array({"auto", "ja", "en", "ja-en"})}});
    return false;
  }
  if (value == "auto") {
    resolved = manifest.language.default_language.empty() ? "ja"
                                                         : manifest.language.default_language;
    return true;
  }
  if (manifest.language_supported(value)) {
    resolved = value;
    return true;
  }
  failure = fail(errors::kUnsupportedLanguage,
                 "model " + manifest.id + " does not support language " + value,
                 {{"model", manifest.id},
                  {"language", value},
                  {"supported", manifest.language.supported}});
  return false;
}

namespace {

int list_models() {
  const Registry& registry = current_registry();
  const std::string root = cache_root();
  nlohmann::json models = nlohmann::json::array();
  for (const auto& entry : registry.models) {
    nlohmann::json value = entry.to_json(true);
    value["installed"] = is_file(installed_manifest_path(model_directory(root, entry.id)));
    value["directory"] = model_directory(root, entry.id);
    models.push_back(value);
  }
  nlohmann::json assets = nlohmann::json::array();
  for (const auto& entry : registry.assets) {
    nlohmann::json value = entry.to_json(true);
    value["installed"] = is_file(join_path(entry_directory(root, entry, true),
                                           entry.downloads.empty() ? std::string()
                                                                   : entry.downloads.front().path));
    value["directory"] = entry_directory(root, entry, true);
    assets.push_back(value);
  }
  print_json({{"protocol", kProtocolVersion},
              {"ok", true},
              {"cliVersion", kCliVersion},
              {"cacheDir", root},
              {"models", models},
              {"assets", assets}});
  return 0;
}

int model_info(const std::vector<std::string>& arguments, bool validate) {
  ArgParser parser({"model", "model-id", "model-type", "cache-dir"}, {"json"});
  Failure failure;
  if (!parser.parse(arguments, failure)) {
    return report_failure(failure);
  }
  ModelSelection selection;
  if (!resolve_model(parser, selection, failure)) {
    return report_failure(failure);
  }
  nlohmann::json document = {{"protocol", kProtocolVersion},
                             {"ok", true},
                             {"directory", selection.directory},
                             {"manifest", selection.manifest.raw}};
  if (validate) {
    nlohmann::json report;
    if (!validate_manifest_files(selection.manifest, selection.directory, true, report, failure)) {
      document["ok"] = false;
      document["validation"] = report;
      print_json(document);
      return report_failure(failure);
    }
    document["validation"] = report;
  }
  print_json(document);
  return 0;
}

bool lookup_entry(const std::string& id, const RegistryEntry*& entry, bool& is_asset) {
  const Registry& registry = current_registry();
  entry = find_model(registry, id);
  is_asset = false;
  if (entry == nullptr) {
    entry = find_asset(registry, id);
    is_asset = entry != nullptr;
  }
  return entry != nullptr;
}

int download_model(const ArgParser& parser) {
  const std::string id = parser.get("id");
  if (id.empty()) {
    return report_failure(fail(errors::kInvalidArgument, "models download requires --id"));
  }
  const RegistryEntry* entry = nullptr;
  bool is_asset = false;
  if (!lookup_entry(id, entry, is_asset)) {
    return report_failure(fail(errors::kModelNotFound, "unknown model id: " + id, {{"id", id}}));
  }
  InstallOptions options;
  options.force = parser.has("force");
  options.progress = [](const InstallProgress& progress) {
    log_info("downloading", {{"file", progress.file},
                             {"received", progress.received},
                             {"total", progress.total}});
  };
  nlohmann::json report;
  Failure failure;
  if (!install_entry(*entry, cache_root(), is_asset, options, report, failure)) {
    return report_failure(failure);
  }
  if (!is_asset) {
    // Transcription splits recordings with the voice activity model, so an
    // installed speech model must not need the network again on first use.
    std::string vad_model;
    if (!resolve_vad_asset(true, vad_model, failure)) {
      return report_failure(failure);
    }
    report["vad_asset"] = vad_model;
  }
  report["protocol"] = kProtocolVersion;
  report["ok"] = true;
  print_json(report);
  return 0;
}

int remove_model(const ArgParser& parser) {
  const std::string id = parser.get("id");
  if (id.empty()) {
    return report_failure(fail(errors::kInvalidArgument, "models remove requires --id"));
  }
  if (!is_valid_model_id(id)) {
    return report_failure(fail(errors::kInvalidArgument, "invalid model id: " + id, {{"id", id}}));
  }
  const RegistryEntry* entry = nullptr;
  bool is_asset = false;
  std::string directory;
  if (lookup_entry(id, entry, is_asset)) {
    directory = entry_directory(cache_root(), *entry, is_asset);
  } else {
    directory = model_directory(cache_root(), id);
  }
  Failure failure;
  const bool removed = remove_installed(directory, failure);
  if (!removed) {
    return report_failure(failure);
  }
  print_json({{"protocol", kProtocolVersion}, {"ok", true}, {"id", id}, {"removed", removed}});
  return 0;
}

}  // namespace

int command_models(const std::vector<std::string>& arguments) {
  if (arguments.empty()) {
    return report_failure(
        fail(errors::kInvalidArgument,
             "models requires a subcommand: list, info, validate, download, remove"));
  }
  const std::string subcommand = arguments.front();
  const std::vector<std::string> rest(arguments.begin() + 1, arguments.end());

  if (subcommand == "list") {
    ArgParser parser({"cache-dir"}, {"json", "verbose"});
    Failure failure;
    if (!parser.parse(rest, failure)) {
      return report_failure(failure);
    }
    return list_models();
  }
  if (subcommand == "info") {
    return model_info(rest, false);
  }
  if (subcommand == "validate") {
    return model_info(rest, true);
  }
  if (subcommand == "download") {
    ArgParser parser({"id", "cache-dir"}, {"force", "verbose"});
    Failure failure;
    if (!parser.parse(rest, failure)) {
      return report_failure(failure);
    }
    return download_model(parser);
  }
  if (subcommand == "remove") {
    ArgParser parser({"id", "cache-dir"}, {"verbose"});
    Failure failure;
    if (!parser.parse(rest, failure)) {
      return report_failure(failure);
    }
    return remove_model(parser);
  }
  return report_failure(fail(errors::kInvalidArgument,
                             "unknown models subcommand: " + subcommand,
                             {{"subcommand", subcommand}}));
}

}  // namespace rsn
