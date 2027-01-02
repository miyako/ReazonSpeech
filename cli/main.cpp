#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "commands/commands.hpp"
#include "common/logger.hpp"

#if defined(_WIN32)
#define NOMINMAX
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

namespace {

// Machine-readable build identity. `--version` prints exactly this object; the
// release tooling keeps it in sync with the CMake project version.
constexpr std::string_view version_json = R"({"protocol":1,"version":"21.0.2"})";

bool valid_utf8(std::string_view value) {
    for (std::size_t i = 0; i < value.size();) {
        const auto first = static_cast<unsigned char>(value[i++]);
        if (first <= 0x7f) {
            continue;
        }
        unsigned int remaining;
        unsigned int codepoint;
        unsigned int minimum;
        if (first >= 0xc2 && first <= 0xdf) {
            remaining = 1;
            codepoint = first & 0x1f;
            minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            remaining = 2;
            codepoint = first & 0x0f;
            minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            remaining = 3;
            codepoint = first & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (remaining > value.size() - i) {
            return false;
        }
        while (remaining-- > 0) {
            const auto next = static_cast<unsigned char>(value[i++]);
            if ((next & 0xc0) != 0x80) {
                return false;
            }
            codepoint = (codepoint << 6) | (next & 0x3f);
        }
        // Reject overlong encodings, surrogate code points, and out-of-range values.
        if (codepoint < minimum || codepoint > 0x10ffff ||
            (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace rsn {

std::string help_text() {
  return
      "reazonspeech-cli - ReazonSpeech speech-to-text command line tool\n"
      "\n"
      "Usage:\n"
      "  reazonspeech-cli <command> [options]\n"
      "\n"
      "Commands:\n"
      "  devices                      List audio input devices\n"
      "  permission [--request]       Report or request microphone permission\n"
      "  backends                     List inference backends and versions\n"
      "  models list                  List registered and installed models\n"
      "  models info --model PATH     Show model metadata\n"
      "  models validate --model PATH Verify model files and hashes\n"
      "  models download --id ID      Download and install a model\n"
      "  models remove --id ID        Remove an installed model\n"
      "  check --model PATH           Validate model and runtime compatibility\n"
      "  transcribe --input FILE      Transcribe one WAV, FLAC or MP3 file\n"
      "  serve                        Stream NDJSON events from the microphone\n"
      "  doctor                       Report environment diagnostics\n"
      "\n"
      "Common options:\n"
      "  --model PATH | --model-id ID   Model directory or registered id\n"
      "  --model-type TYPE              auto | zipformer-transducer\n"
      "  --language LANG                auto | ja | en | ja-en\n"
      "  --backend NAME                 auto | cpu\n"
      "  --threads N                    Inference threads (0 = auto)\n"
      "  --decoding-method NAME         greedy_search | modified_beam_search\n"
      "  --timestamps MODE              segments | none\n"
      "  --vad MODE                     auto | silero | none\n"
      "  --vad-threshold F              Voice activity threshold (0.0 - 1.0)\n"
      "  --vad-hangover-ms N            Trailing silence that closes an utterance\n"
      "                                 (at most 200 ms once it lasts 4 seconds)\n"
      "  --pre-roll-ms N                Audio kept before speech onset\n"
      "  --post-roll-ms N               Audio kept after speech offset\n"
      "  --min-utterance-ms N           Utterances shorter than this are dropped\n"
      "  --max-utterance-ms N           Longest utterance before a forced split\n"
      "  --partial-interval-ms N        Partial hypothesis interval (0 = off)\n"
      "  --max-queue-ms N               Inference queue limit\n"
      "  --stats-interval-ms N          Periodic statistics interval\n"
      "  --format FMT                   text | json | jsonl | srt | vtt\n"
      "  --output PATH                  Output file (default: stdout)\n"
      "  --overwrite                    Replace an existing output file\n"
      "  --verbose                      Verbose diagnostics on stderr\n"
      "  --version                      Print the machine-readable version\n"
      "  --help                         Print this help\n"
      "\n"
      "serve options:\n"
      "  --source mic|file              Audio source (file is a test facility)\n"
      "  --input FILE                   Audio file for --source file\n"
      "  --realtime                     Pace a file source in real time\n"
      "  --device NAME|INDEX            Capture device (default: system default)\n"
      "\n"
      "serve reads JSON control commands from stdin:\n"
      "  {\"cmd\":\"pause\"} {\"cmd\":\"resume\"} {\"cmd\":\"flush\"}\n"
      "  {\"cmd\":\"get_stats\"} {\"cmd\":\"stop\"} {\"cmd\":\"cancel\"}\n";
}

int run_cli(const std::vector<std::string>& arguments) {
  set_log_level(LogLevel::warn);
  if (arguments.empty()) {
    std::fputs(help_text().c_str(), stdout);
    std::fflush(stdout);
    return 0;
  }
  const std::string command = arguments.front();
  const std::vector<std::string> rest(arguments.begin() + 1, arguments.end());

  if (command == "--version" || command == "version") {
    std::fwrite(version_json.data(), 1, version_json.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
    return 0;
  }
  if (command == "--help" || command == "-h" || command == "help") {
    std::fputs(help_text().c_str(), stdout);
    std::fflush(stdout);
    return 0;
  }
  if (command == "devices") {
    return command_devices(rest);
  }
  if (command == "permission") {
    return command_permission(rest);
  }
  if (command == "backends") {
    return command_backends(rest);
  }
  if (command == "models") {
    return command_models(rest);
  }
  if (command == "check") {
    return command_check(rest);
  }
  if (command == "transcribe") {
    return command_transcribe(rest);
  }
  if (command == "serve") {
    return command_serve(rest);
  }
  if (command == "doctor") {
    return command_doctor(rest);
  }
  return report_failure(fail(errors::kInvalidArgument, "unknown command: " + command,
                             {{"command", command},
                              {"hint", "run reazonspeech-cli --help"}}));
}

} // namespace rsn

namespace {

int run(int argc, char* argv[]) {
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<std::size_t>(argc > 0 ? argc - 1 : 0));
    for (int i = 1; i < argc; ++i) {
        if (!valid_utf8(argv[i])) {
            rsn::Failure failure = rsn::fail(rsn::errors::kInvalidArgument,
                                             "command line arguments must be valid UTF-8");
            return rsn::report_failure(failure);
        }
        arguments.emplace_back(argv[i]);
    }
    return rsn::run_cli(arguments);
}

} // namespace

#if defined(_WIN32)
int wmain(int argc, wchar_t* argv[]) {
    if (_setmode(_fileno(stdout), _O_BINARY) == -1 ||
        _setmode(_fileno(stdin), _O_BINARY) == -1 ||
        _setmode(_fileno(stderr), _O_BINARY) == -1) {
        std::fprintf(stderr, "failed to configure standard streams\n");
        return 1;
    }
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            argv[i], -1, nullptr, 0, nullptr, nullptr);
        if (size == 0) {
            rsn::Failure failure = rsn::fail(rsn::errors::kInvalidArgument,
                                             "command line arguments must be valid UTF-8");
            return rsn::report_failure(failure);
        }
        std::string argument(static_cast<std::size_t>(size), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            argv[i], -1, argument.data(), size, nullptr, nullptr) != size) {
            rsn::Failure failure = rsn::fail(rsn::errors::kInvalidArgument,
                                             "command line arguments must be valid UTF-8");
            return rsn::report_failure(failure);
        }
        argument.pop_back();
        arguments.push_back(std::move(argument));
    }
    std::vector<char*> pointers;
    pointers.reserve(arguments.size() + 1);
    for (auto& argument : arguments) {
        pointers.push_back(argument.data());
    }
    return run(argc, pointers.data());
}
#else
int main(int argc, char* argv[]) {
    return run(argc, argv);
}
#endif
