#include <atomic>
#include <csignal>
#include <cstdio>

#include "app/options.hpp"
#include "commands/commands.hpp"
#include "common/logger.hpp"
#include "common/utils.hpp"
#include "generated.hpp"
#include "protocol/control.hpp"
#include "protocol/writer.hpp"
#include "session/session.hpp"

namespace rsn {
namespace {

std::atomic<bool> g_signal_received{false};

extern "C" void handle_signal(int) { g_signal_received.store(true); }

}  // namespace

int command_serve(const std::vector<std::string>& arguments) {
  std::vector<std::string> value_options = common_value_options();
  value_options.insert(value_options.end(), {"source", "input", "wav"});
  std::vector<std::string> flag_options = common_flag_options();
  flag_options.push_back("realtime");

  ArgParser parser(value_options, flag_options);
  Failure failure;
  if (!parser.parse(arguments, failure)) {
    return report_failure(failure);
  }
  if (parser.has("input") && parser.has("wav")) {
    return report_failure(fail(errors::kInvalidArgument,
                               "--input and --wav are aliases; specify only one of them",
                               {{"options", nlohmann::json::array({"input", "wav"})}}));
  }

  const std::string source = parser.get("source", "mic");
  std::string input;
  if (source != "mic" && source != "file") {
    return report_failure(fail(errors::kInvalidArgument,
                               "unsupported --source value: " + source,
                               {{"source", source},
                                {"allowed", nlohmann::json::array({"mic", "file"})}}));
  }
  if (source == "file") {
    input = parser.has("input") ? parser.get("input") : parser.get("wav");
    if (input.empty()) {
      return report_failure(
          fail(errors::kInvalidArgument, "--source file requires --input FILE.wav"));
    }
  }

  CommonOptions options;
  if (!parse_common_options(parser, options, failure)) {
    return report_failure(failure);
  }
  options.threads = resolve_threads(options.threads);
  if (options.verbose) {
    set_log_level(LogLevel::debug);
  }
  if (source == "file" && !is_file(input)) {
    return report_failure(
        fail(errors::kAudioReadFailed, "input file not found: " + input, {{"path", input}}));
  }
  if (!options.vad_enabled) {
    return report_failure(fail(errors::kInvalidConfiguration,
                               "serve requires voice activity detection; --vad none is not "
                               "supported for streaming sessions",
                               {{"vad", "none"}}));
  }

  ModelSelection selection;
  if (!resolve_model(parser, selection, failure)) {
    return report_failure(failure);
  }
  std::string language;
  if (!resolve_language(selection.manifest, options.language, language, failure)) {
    return report_failure(failure);
  }

  std::string vad_model;
  if (!resolve_vad_asset(true, vad_model, failure)) {
    return report_failure(failure);
  }

  const std::string strategy =
      options.strategy == "auto" ? "vad-utterance" : options.strategy;

  SessionConfig config;
  config.manifest = selection.manifest;
  config.directory = selection.directory;
  config.engine.threads = options.threads;
  config.engine.provider = options.backend == "auto" ? "cpu" : options.backend;
  config.engine.language = language;
  config.engine.decoding_method = options.decoding_method;
  config.engine.debug = options.verbose;
  config.source = source;
  config.device = parser.get("device", "default");
  config.input_path = input;
  config.realtime_file = parser.has("realtime");
  config.strategy = strategy;
  config.language = language;
  config.vad_enabled = true;
  config.segmenter = options.segmenter_config(vad_model);
  config.partial_interval_ms = options.partial_interval_ms;
  config.max_queue_ms = options.max_queue_ms;
  config.stats_interval_ms = options.stats_interval_ms;
  config.sample_rate = options.sample_rate;
  config.signal_flag = &g_signal_received;

  std::signal(SIGINT, handle_signal);
  std::signal(SIGTERM, handle_signal);

  ProtocolWriter writer(stdout, uuid_v4());
  ControlReader control;
  control.start();

  Session session(config, writer, control);
  if (!session.start(failure)) {
    writer.emit_error(failure, true);
    // The protocol has already been opened, so keep the exit code contract but
    // leave a machine-readable diagnostic on stderr as well.
    report_failure(failure);
    return static_cast<int>(failure.exit);
  }

  const SessionOutcome outcome = session.run();
  control.stop();
  if (writer.failed()) {
    return static_cast<int>(ExitCode::output);
  }
  return outcome.exit_code;
}

}  // namespace rsn
