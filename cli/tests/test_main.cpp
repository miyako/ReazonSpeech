// Native unit tests for the pure components of the CLI: hashing, audio
// decoding, resampling, manifests, the registry, the argument parser, the
// protocol writer and output formatting. Model inference itself is exercised by
// the CLI contract vectors in tests/cli-contract.json.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "app/args.hpp"
#include "app/output.hpp"
#include "audio/decode.hpp"
#include "audio/resampler.hpp"
#include "audio/wav.hpp"
#include "common/errors.hpp"
#include "common/sha256.hpp"
#include "common/utils.hpp"
#include "generated.hpp"
#include "model/manifest.hpp"
#include "model/paths.hpp"
#include "model/registry.hpp"
#include "protocol/writer.hpp"
#include "vad/segmenter.hpp"

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool condition, const std::string& what) {
  ++g_checks;
  if (!condition) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

template <typename T>
void check_equal(const T& actual, const T& expected, const std::string& what) {
  ++g_checks;
  if (!(actual == expected)) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

std::string resource_path(const std::string& relative) {
  return std::string(REAZONSPEECH_TEST_RESOURCES) + "/" + relative;
}

std::string temp_path(const std::string& name) {
  return (std::string(REAZONSPEECH_TEST_TMP) + "/" + name);
}

void write_wav(const std::string& path, int sample_rate, int channels,
               const std::vector<int16_t>& samples) {
  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    return;
  }
  const int32_t data_bytes = static_cast<int32_t>(samples.size() * sizeof(int16_t));
  const int32_t byte_rate = sample_rate * channels * 2;
  const int16_t block_align = static_cast<int16_t>(channels * 2);
  std::fwrite("RIFF", 1, 4, file);
  const int32_t riff_size = 36 + data_bytes;
  std::fwrite(&riff_size, 4, 1, file);
  std::fwrite("WAVEfmt ", 1, 8, file);
  const int32_t fmt_size = 16;
  std::fwrite(&fmt_size, 4, 1, file);
  const int16_t audio_format = 1;
  std::fwrite(&audio_format, 2, 1, file);
  const int16_t channel_count = static_cast<int16_t>(channels);
  std::fwrite(&channel_count, 2, 1, file);
  std::fwrite(&sample_rate, 4, 1, file);
  std::fwrite(&byte_rate, 4, 1, file);
  std::fwrite(&block_align, 2, 1, file);
  const int16_t bits = 16;
  std::fwrite(&bits, 2, 1, file);
  std::fwrite("data", 1, 4, file);
  std::fwrite(&data_bytes, 4, 1, file);
  std::fwrite(samples.data(), sizeof(int16_t), samples.size(), file);
  std::fclose(file);
}

void test_sha256() {
  const std::string digest = rsn::Sha256::digest("abc", 3);
  check_equal(digest,
              std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
              "sha256 matches the published test vector");
}

void test_resampler() {
  rsn::Resampler resampler(48000, 16000);
  std::vector<float> input(48000);
  for (size_t i = 0; i < input.size(); ++i) {
    input[i] = static_cast<float>(std::sin(2.0 * 3.14159265358979 * 440.0 *
                                           static_cast<double>(i) / 48000.0));
  }
  std::vector<float> output;
  resampler.process(input.data(), input.size(), output);
  std::vector<float> tail;
  resampler.flush(tail);
  output.insert(output.end(), tail.begin(), tail.end());
  check(output.size() >= 15800 && output.size() <= 16200,
        "48 kHz to 16 kHz resampling keeps the expected duration");
  double energy = 0.0;
  for (float value : output) {
    energy += static_cast<double>(value) * value;
  }
  check(energy > 0.0, "resampled audio is not silent");
}

void test_wav_reader() {
  const std::string path = temp_path("stereo-48k.wav");
  std::vector<int16_t> samples(48000 * 2);
  for (size_t i = 0; i < samples.size(); i += 2) {
    samples[i] = 8000;
    samples[i + 1] = -8000;
  }
  write_wav(path, 48000, 2, samples);

  rsn::AudioBuffer buffer;
  rsn::WavInfo info;
  rsn::Failure failure;
  check(rsn::read_wav_mono(path, 16000, buffer, info, failure), "a stereo 48 kHz wav is decoded");
  check_equal(info.channels, 2, "wav header reports two channels");
  check_equal(info.sample_rate, 48000, "wav header reports the file sample rate");
  check_equal(buffer.sample_rate, 16000, "decoded audio uses the target sample rate");
  check(std::abs(static_cast<int>(buffer.samples.size()) - 16000) < 200,
        "downsampled length is about one second");
  check(!buffer.samples.empty() && std::fabs(buffer.samples[100]) < 0.01f,
        "opposite channels cancel in the mono downmix");

  rsn::Failure missing;
  check(!rsn::read_wav_mono(temp_path("does-not-exist.wav"), 16000, buffer, info, missing),
        "a missing input file is rejected");
  check_equal(missing.code, std::string(rsn::errors::kAudioOpenFailed),
              "a missing input file reports AUDIO_OPEN_FAILED");
}

void write_bytes(const std::string& path, const std::string& bytes) {
  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    return;
  }
  std::fwrite(bytes.data(), 1, bytes.size(), file);
  std::fclose(file);
}

void test_audio_limit() {
  // The limit is a duration: a 48 kHz file must not hit it three times early.
  const std::string path = temp_path("limit-48k.wav");
  write_wav(path, 48000, 1, std::vector<int16_t>(48000 * 2, 100));
  rsn::AudioBuffer buffer;
  rsn::Failure failure;
  check(rsn::read_audio_mono(path, 16000, buffer, failure, 2.0),
        "a two second 48 kHz file fits a two second limit");
  check(!rsn::read_audio_mono(path, 16000, buffer, failure, 1.0),
        "a two second file exceeds a one second limit");
  check_equal(failure.code, std::string(rsn::errors::kAudioFormatUnsupported),
              "an over-long file reports AUDIO_FORMAT_UNSUPPORTED");
}

void test_compressed_audio() {
  rsn::AudioBuffer buffer;
  rsn::Failure failure;

  // Forty silent MPEG-1 layer III frames: 128 kbit/s, 44.1 kHz, stereo. A zeroed
  // side information block is a valid frame without coefficients.
  std::string mp3;
  for (int frame = 0; frame < 40; ++frame) {
    std::string bytes(417, '\0');
    bytes[0] = static_cast<char>(0xFF);
    bytes[1] = static_cast<char>(0xFB);
    bytes[2] = static_cast<char>(0x90);
    mp3 += bytes;
  }
  write_bytes(temp_path("silence.mp3"), mp3);
  check(rsn::read_audio_mono(temp_path("silence.mp3"), 16000, buffer, failure),
        "an mp3 file is decoded");
  check(buffer.duration_seconds() > 0.95 && buffer.duration_seconds() < 1.1,
        "mp3 frames keep their duration after resampling");

  // tone.flac: 0.5 s of a 440 Hz sine at half scale, 44.1 kHz stereo.
  const std::string flac = std::string(REAZONSPEECH_TEST_ASSETS) + "/tone.flac";
  check(rsn::read_audio_mono(flac, 16000, buffer, failure), "a flac file is decoded");
  check(std::abs(static_cast<int>(buffer.samples.size()) - 8000) < 100,
        "flac audio keeps its duration after resampling");
  float peak = 0.0f;
  for (float value : buffer.samples) {
    peak = std::max(peak, std::fabs(value));
  }
  check(peak > 0.45f && peak < 0.55f, "flac audio keeps its amplitude");

  write_bytes(temp_path("notes.mp3"), "OggS is not a supported container");
  check(!rsn::read_audio_mono(temp_path("notes.mp3"), 16000, buffer, failure),
        "an unsupported container is rejected whatever its extension");
  check_equal(failure.code, std::string(rsn::errors::kAudioFormatUnsupported),
              "an unsupported container reports AUDIO_FORMAT_UNSUPPORTED");
}

void test_fixed_chunks() {
  const auto chunks = rsn::fixed_chunks(16000 * 45, 16000, 20000);
  check_equal(chunks.size(), static_cast<size_t>(3), "45 s is three chunks of at most 20 s");
  check_equal(chunks.back().offset + chunks.back().count, static_cast<size_t>(16000 * 45),
              "chunks cover the whole recording");
  const auto tail = rsn::fixed_chunks(16000 * 40 + 800, 16000, 20000);
  check_equal(tail.size(), static_cast<size_t>(2), "a tail under one second joins the last chunk");
  check_equal(tail.back().count, static_cast<size_t>(16000 * 20 + 800),
              "the joined tail is not lost");
  check(rsn::fixed_chunks(0, 16000, 20000).empty(), "no audio has no chunks");
}

nlohmann::json base_manifest() {
  const std::string hash(64, 'a');
  return {
      {"schema_version", 1},
      {"id", "reazonspeech-k2-v2-ja"},
      {"name", "ReazonSpeech K2 v2 (ja)"},
      {"architecture", "zipformer-transducer"},
      {"language", {{"supported", nlohmann::json::array({"ja"})}, {"default", "ja"}}},
      {"engine", {{"name", "sherpa-onnx"}, {"api", "cxx"}}},
      {"audio",
       {{"sample_rate", 16000}, {"channels", 1}, {"sample_type", "float32"}}},
      {"recognizer", {{"model_type", "transducer"}}},
      {"files",
       {{"encoder", {{"path", "encoder.int8.onnx"}, {"sha256", hash}, {"size", 10}}},
        {"decoder", {{"path", "decoder.int8.onnx"}, {"sha256", hash}, {"size", 10}}},
        {"joiner", {{"path", "joiner.int8.onnx"}, {"sha256", hash}, {"size", 10}}},
        {"tokens", {{"path", "tokens.txt"}, {"sha256", hash}, {"size", 10}}}}}};
}

void test_manifest() {
  rsn::ModelManifest manifest;
  rsn::Failure failure;
  check(rsn::parse_manifest(base_manifest(), manifest, failure),
        "a complete manifest is accepted");
  check_equal(manifest.id, std::string("reazonspeech-k2-v2-ja"), "manifest id is parsed");
  check_equal(manifest.language.default_language, std::string("ja"),
              "manifest default language is parsed");
  check(manifest.language_supported("ja"), "manifest reports the supported language");
  check(!manifest.language_supported("en"), "manifest refuses an unsupported language");
  check(manifest.file("encoder") != nullptr, "manifest exposes the encoder file");

  nlohmann::json without_files = base_manifest();
  without_files.erase("files");
  rsn::ModelManifest rejected;
  rsn::Failure reject_failure;
  check(!rsn::parse_manifest(without_files, rejected, reject_failure),
        "a manifest without model files is rejected");
  check_equal(reject_failure.code, std::string(rsn::errors::kManifestInvalid),
              "an invalid manifest reports MANIFEST_INVALID");

  nlohmann::json bad_hash = base_manifest();
  bad_hash["files"]["encoder"]["sha256"] = "not-a-hash";
  rsn::ModelManifest bad_hash_manifest;
  rsn::Failure bad_hash_failure;
  check(!rsn::parse_manifest(bad_hash, bad_hash_manifest, bad_hash_failure),
        "a manifest with a malformed sha256 is rejected");
}

void test_registry() {
  const std::string path = resource_path("models/registry.json");
  std::string content;
  rsn::Failure failure;
  check(rsn::read_file(path, content, failure), "the bundled registry is readable");
  rsn::Registry registry;
  check(rsn::parse_registry(nlohmann::json::parse(content), registry, failure),
        "the bundled registry parses");
  check(!registry.models.empty(), "the registry lists at least one model");
  const rsn::RegistryEntry* entry = rsn::find_model(registry, "reazonspeech-k2-v2-ja");
  check(entry != nullptr, "the supported model is registered");
  if (entry != nullptr) {
    check(entry->available, "the supported model is marked available");
    check_equal(entry->downloads.size(), static_cast<size_t>(4),
                "the supported model lists four downloads");
    check(entry->manifest.is_object(), "the supported model carries a full manifest");
    for (const auto& download : entry->downloads) {
      check_equal(download.sha256.size(), static_cast<size_t>(64),
                  "every download is pinned to a sha256");
      check(download.url.rfind("https://", 0) == 0, "every download uses https");
    }
  }
  const rsn::RegistryEntry* asset = rsn::find_asset(registry, "silero-vad");
  check(asset != nullptr, "the silero voice activity model is registered as an asset");
}

void test_args() {
  rsn::ArgParser parser({"model", "threads"}, {"verbose", "json"});
  rsn::Failure failure;
  const std::vector<std::string> arguments = {"--model", "/tmp/model", "--threads=4", "--verbose"};
  check(parser.parse(arguments, failure), "a valid argument list is accepted");
  check_equal(parser.get("model"), std::string("/tmp/model"), "--model value is captured");
  int threads = 0;
  check(parser.get_int("threads", 0, 0, 256, threads, failure) && threads == 4,
        "--threads=N form is captured");
  check(parser.has("verbose"), "a boolean flag is captured");

  rsn::ArgParser strict({"model"}, {});
  rsn::Failure unknown;
  check(!strict.parse({"--bogus", "1"}, unknown), "an unknown option is rejected");
  check_equal(unknown.code, std::string(rsn::errors::kInvalidArgument),
              "an unknown option reports INVALID_ARGUMENT");

  rsn::ArgParser ranged({"threads"}, {});
  rsn::Failure out_of_range;
  int value = 0;
  check(!ranged.parse({"--threads", "9999"}, out_of_range) ||
            !ranged.get_int("threads", 0, 0, 256, value, out_of_range),
        "an out-of-range integer is rejected");

  rsn::ArgParser missing({"model"}, {});
  rsn::Failure no_value;
  check(!missing.parse({"--model"}, no_value), "an option without its value is rejected");
}

void test_protocol_writer() {
  std::FILE* stream = std::tmpfile();
  check(stream != nullptr, "a temporary stream is available");
  if (stream == nullptr) {
    return;
  }
  rsn::ProtocolWriter writer(stream, "550e8400-e29b-41d4-a716-446655440000");
  writer.emit("ready", {{"version", "0.1.0"}});
  writer.emit_status("listening");
  writer.emit_error(rsn::fail(rsn::errors::kInvalidArgument, "boom"), true);
  std::fflush(stream);
  std::rewind(stream);
  std::string text;
  char buffer[512];
  size_t read = 0;
  while ((read = std::fread(buffer, 1, sizeof(buffer), stream)) > 0) {
    text.append(buffer, read);
  }
  std::fclose(stream);

  check_equal(writer.sequence(), static_cast<int64_t>(3), "the writer increments seq per event");
  const size_t lines = static_cast<size_t>(std::count(text.begin(), text.end(), '\n'));
  check_equal(lines, static_cast<size_t>(3), "each event is one LF terminated line");
  check(text.find("\"protocol\":1") != std::string::npos, "events carry the protocol version");
  check(text.find("\"kind\":\"status\"") != std::string::npos, "events carry the kind");
  check(text.find("\"code\":\"INVALID_ARGUMENT\"") != std::string::npos,
        "error events carry the stable error code");
  check(text.find("\"fatal\":true") != std::string::npos, "error events carry the fatal flag");

  const std::string first = text.substr(0, text.find('\n'));
  const nlohmann::json parsed = nlohmann::json::parse(first);
  check_equal(parsed["seq"].get<int>(), 1, "seq starts at one");
  check_equal(parsed["session"].get<std::string>(),
              std::string("550e8400-e29b-41d4-a716-446655440000"), "events carry the session id");
  check(parsed.contains("timestamp"), "events carry a timestamp");
}

void test_output_formats() {
  rsn::TranscriptionDocument document;
  document.request_id = "request-001";
  document.engine_version = "2.0.4";
  document.model_id = "reazonspeech-k2-v2-ja";
  document.architecture = "zipformer-transducer";
  document.language = "ja";
  document.text = "こんにちは";
  document.duration_ms = 4600;
  document.processing_seconds = 0.42;
  document.audio_seconds = 4.6;
  document.rtf = 0.091;
  document.segments.push_back({1200, 5800, "こんにちは"});

  const std::string json = rsn::format_output(document, rsn::OutputFormat::json);
  const nlohmann::json parsed = nlohmann::json::parse(json);
  check_equal(parsed["schema_version"].get<int>(), 1, "json output carries schema_version");
  check_equal(parsed["transcription"]["text"].get<std::string>(), std::string("こんにちは"),
              "json output carries the transcript");
  check_equal(parsed["segments"].size(), static_cast<size_t>(1), "json output carries segments");
  check_equal(parsed["segments"][0]["start_ms"].get<int64_t>(), static_cast<int64_t>(1200),
              "json segments carry start_ms");
  check(parsed["audio"].contains("duration_ms"), "json output carries the audio duration");

  const std::string text = rsn::format_output(document, rsn::OutputFormat::text);
  check_equal(text, std::string("こんにちは\n"), "text output is the bare transcript plus LF");

  const std::string srt = rsn::format_output(document, rsn::OutputFormat::srt);
  check(srt.find("00:00:01,200 --> 00:00:05,800") != std::string::npos,
        "srt output uses comma separated millisecond timestamps");

  const std::string vtt = rsn::format_output(document, rsn::OutputFormat::vtt);
  check(vtt.rfind("WEBVTT", 0) == 0, "vtt output starts with the WEBVTT header");
  check(vtt.find("00:00:01.200 --> 00:00:05.800") != std::string::npos,
        "vtt output uses dot separated millisecond timestamps");

  const std::string jsonl = rsn::format_output(document, rsn::OutputFormat::jsonl);
  const size_t first_newline = jsonl.find('\n');
  const nlohmann::json event = nlohmann::json::parse(jsonl.substr(0, first_newline));
  check_equal(event["kind"].get<std::string>(), std::string("final"),
              "jsonl output emits protocol final events");
  check_equal(event["id"].get<std::string>(), std::string("utt-000001"),
              "jsonl final events use utterance identifiers");
  check(event["isFinal"].get<bool>(), "jsonl final events are marked final");

  rsn::OutputFormat parsed_format = rsn::OutputFormat::json;
  check(rsn::parse_output_format("srt", parsed_format) &&
            parsed_format == rsn::OutputFormat::srt,
        "output format names are parsed");
  check(!rsn::parse_output_format("docx", parsed_format), "unknown output formats are rejected");
}

void test_errors() {
  check(rsn::exit_for_code(rsn::errors::kInvalidArgument) == rsn::ExitCode::invalid_arguments,
        "INVALID_ARGUMENT maps to exit code 2");
  check(rsn::exit_for_code(rsn::errors::kModelNotFound) == rsn::ExitCode::model,
        "MODEL_NOT_FOUND maps to exit code 3");
  check(rsn::exit_for_code(rsn::errors::kAudioOpenFailed) == rsn::ExitCode::audio,
        "AUDIO_OPEN_FAILED maps to exit code 4");
  check(rsn::exit_for_code(rsn::errors::kDownloadFailed) == rsn::ExitCode::download,
        "DOWNLOAD_FAILED maps to exit code 6");
  check(rsn::exit_for_code(rsn::errors::kOutputWriteFailed) == rsn::ExitCode::output,
        "OUTPUT_WRITE_FAILED maps to exit code 7");
  check(rsn::exit_for_code(rsn::errors::kDependencyMissing) == rsn::ExitCode::dependency,
        "DEPENDENCY_MISSING maps to exit code 8");
  const rsn::Failure failure = rsn::fail(rsn::errors::kInferenceFailed, "boom");
  check_equal(failure.code, std::string("INFERENCE_FAILED"), "fail() keeps the error code");
  check_equal(static_cast<int>(failure.exit), 5, "INFERENCE_FAILED maps to exit code 5");
}

void test_utils() {
  check_equal(rsn::join_path("/tmp", "model"), std::string("/tmp/model"),
              "join_path keeps a single separator");
  check_equal(rsn::trim("  x  "), std::string("x"), "trim removes surrounding whitespace");
  const std::string uuid = rsn::uuid_v4();
  check_equal(uuid.size(), static_cast<size_t>(36), "uuid_v4 produces canonical length");
  check_equal(uuid[8], '-', "uuid_v4 places a dash after the version octet");
  check(rsn::is_valid_model_id("reazonspeech-k2-v2-ja"), "model ids accept lowercase hyphens");
  check(!rsn::is_valid_model_id("../escape"), "model ids reject path traversal");
}

}  // namespace

int main() {
  test_sha256();
  test_resampler();
  test_wav_reader();
  test_audio_limit();
  test_compressed_audio();
  test_fixed_chunks();
  test_manifest();
  test_registry();
  test_args();
  test_protocol_writer();
  test_output_formats();
  test_errors();
  test_utils();

  if (g_failures == 0) {
    std::printf("all %d checks passed\n", g_checks);
    return 0;
  }
  std::printf("%d of %d checks failed\n", g_failures, g_checks);
  return 1;
}
