#include <algorithm>
#include <cstdio>

#include "app/options.hpp"
#include "audio/capture.hpp"
#include "commands/commands.hpp"
#include "common/logger.hpp"
#include "common/memory.hpp"
#include "common/utils.hpp"
#include "engine/engine.hpp"
#include "generated.hpp"
#include "model/paths.hpp"
#include "model/registry.hpp"

namespace rsn {
namespace {

std::string platform_name() {
#if defined(_WIN32)
  return "windows";
#elif defined(__APPLE__)
  return "macos";
#elif defined(__linux__)
  return "linux";
#else
  return "unknown";
#endif
}

std::string architecture_name() {
#if defined(__aarch64__) || defined(_M_ARM64)
  return "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
  return "x64";
#else
  return "unknown";
#endif
}

void print_json(const nlohmann::json& value) {
  std::printf("%s\n", value.dump(2, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
  std::fflush(stdout);
}

nlohmann::json installed_models() {
  bool from_file = false;
  const Registry& registry = active_registry(from_file);
  nlohmann::json models = nlohmann::json::array();
  for (const auto& entry : registry.models) {
    const std::string directory = model_directory(cache_root(), entry.id);
    if (is_file(installed_manifest_path(directory))) {
      models.push_back({{"id", entry.id}, {"directory", directory}});
    }
  }
  return models;
}

}  // namespace

int command_devices(const std::vector<std::string>& arguments) {
  ArgParser parser({}, {"json", "verbose"});
  Failure failure;
  if (!parser.parse(arguments, failure)) {
    return report_failure(failure);
  }
  std::string error;
  const auto devices = list_input_devices(error);
  nlohmann::json list = nlohmann::json::array();
  for (const auto& device : devices) {
    nlohmann::json entry = {
        {"index", device.index}, {"name", device.name}, {"isDefault", device.is_default}};
    if (device.max_channels > 0) {
      entry["maxChannels"] = device.max_channels;
    }
    list.push_back(std::move(entry));
  }
  nlohmann::json document = {{"protocol", kProtocolVersion},
                             {"ok", error.empty()},
                             {"platform", platform_name()},
                             {"backend", "miniaudio"},
                             {"devices", list}};
  if (!error.empty()) {
    document["error"] = {{"code", errors::kAudioDeviceNotFound}, {"message", error}};
  }
  print_json(document);
  return error.empty() ? 0 : static_cast<int>(ExitCode::audio);
}

int command_permission(const std::vector<std::string>& arguments) {
  ArgParser parser({}, {"request", "json", "verbose"});
  Failure failure;
  if (!parser.parse(arguments, failure)) {
    return report_failure(failure);
  }
  const PermissionState state = microphone_permission(parser.has("request"));
  const bool granted = state.status == "granted" || state.status == "unsupported";
  nlohmann::json document = {{"protocol", kProtocolVersion},
                             {"ok", granted},
                             {"platform", state.platform},
                             {"status", state.status},
                             {"requiresHostEntitlement", state.requires_host_entitlement},
                             {"detail", state.detail}};
  if (!granted) {
    document["error"] = {
        {"code", errors::kMicrophonePermissionDenied},
        {"message", state.status == "denied"
                        ? "microphone access was denied; allow it in the system privacy settings"
                        : "microphone access has not been granted yet"}};
  }
  print_json(document);
  return granted ? 0 : static_cast<int>(ExitCode::audio);
}

int command_backends(const std::vector<std::string>& arguments) {
  ArgParser parser({}, {"json", "verbose"});
  Failure failure;
  if (!parser.parse(arguments, failure)) {
    return report_failure(failure);
  }
  nlohmann::json document = {
      {"protocol", kProtocolVersion},
      {"ok", true},
      {"platform", platform_name()},
      {"architecture", architecture_name()},
      {"engine", {{"name", "sherpa-onnx"}, {"version", sherpa_onnx_version()}}},
      {"runtime", {{"name", "onnxruntime"}, {"version", onnxruntime_version()}}},
      {"backends",
       nlohmann::json::array({{{"name", "cpu"}, {"available", true}, {"isDefault", true}}})}};
  print_json(document);
  return 0;
}

int command_check(const std::vector<std::string>& arguments) {
  std::vector<std::string> value_options = common_value_options();
  ArgParser parser(value_options, common_flag_options());
  Failure failure;
  if (!parser.parse(arguments, failure)) {
    return report_failure(failure);
  }
  CommonOptions options;
  if (!parse_common_options(parser, options, failure)) {
    return report_failure(failure);
  }
  ModelSelection selection;
  if (!resolve_model(parser, selection, failure)) {
    return report_failure(failure);
  }
  std::string language;
  if (!resolve_language(selection.manifest, options.language, language, failure)) {
    return report_failure(failure);
  }

  nlohmann::json checks = nlohmann::json::array();
  nlohmann::json files;
  bool ok = true;
  const bool files_ok =
      validate_manifest_files(selection.manifest, selection.directory, true, files, failure);
  if (files_ok) {
    checks.push_back({{"name", "files"}, {"status", "passed"}});
  } else {
    checks.push_back(
        {{"name", "files"}, {"status", "failed"}, {"message", failure.message}});
    ok = false;
  }

  EngineOptions engine_options;
  engine_options.threads = resolve_threads(options.threads);
  engine_options.provider = "cpu";
  engine_options.language = language;
  engine_options.decoding_method = options.decoding_method;
  auto engine = create_sherpa_engine();
  Failure load_failure;
  if (ok && !engine->load(selection.manifest, selection.directory, engine_options, load_failure)) {
    checks.push_back({{"name", "engine"}, {"status", "failed"}, {"message", load_failure.message}});
    ok = false;
  } else if (ok) {
    checks.push_back({{"name", "engine"}, {"status", "passed"}});
  }

  std::string vad_model;
  Failure vad_failure;
  const std::string vad_path = vad_model_path(cache_root());
  if (is_file(vad_path)) {
    checks.push_back({{"name", "vadAsset"}, {"status", "passed"}, {"path", vad_path}});
  } else {
    checks.push_back({{"name", "vadAsset"},
                      {"status", "skipped"},
                      {"message", "run: reazonspeech-cli models download --id silero-vad"}});
  }

  print_json({{"protocol", kProtocolVersion},
              {"ok", ok},
              {"model",
               {{"id", selection.manifest.id},
                {"architecture", selection.manifest.architecture},
                {"language", language}}},
              {"directory", selection.directory},
              {"engine",
               {{"name", "sherpa-onnx"}, {"version", sherpa_onnx_version()}}},
              {"files", files},
              {"checks", checks}});
  return ok ? 0 : static_cast<int>(ExitCode::model);
}

int command_doctor(const std::vector<std::string>& arguments) {
  ArgParser parser({}, {"json", "verbose"});
  Failure failure;
  if (!parser.parse(arguments, failure)) {
    return report_failure(failure);
  }
  std::string device_error;
  const auto devices = list_input_devices(device_error);
  const PermissionState permission = microphone_permission(false);

  print_json(
      {{"protocol", kProtocolVersion},
       {"ok", true},
       {"cliVersion", kCliVersion},
       {"platform", platform_name()},
       {"architecture", architecture_name()},
       {"engine", {{"name", "sherpa-onnx"}, {"version", sherpa_onnx_version()}}},
       {"runtime", {{"name", "onnxruntime"}, {"version", onnxruntime_version()}}},
       {"cacheDir", cache_root()},
       {"models", installed_models()},
       {"vadAsset",
        {{"path", vad_model_path(cache_root())},
         {"installed", is_file(vad_model_path(cache_root()))}}},
       {"microphone",
        {{"status", permission.status},
         {"requiresHostEntitlement", permission.requires_host_entitlement},
         {"detail", permission.detail},
         {"devices", static_cast<int>(devices.size())}}},
       {"cpuThreads", hardware_threads()},
       {"memoryBytes", process_memory_bytes()}});
  return 0;
}

}  // namespace rsn
