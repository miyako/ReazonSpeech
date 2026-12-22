#include "audio/decode.hpp"

#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

#include "audio/resampler.hpp"
#include "miniaudio.h"

namespace rsn {
namespace {

enum class Container { wav, flac, mp3, unknown };

Container identify(const unsigned char* data, size_t size) {
  if (size >= 12 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WAVE", 4) == 0) {
    return Container::wav;
  }
  if (size >= 4 && std::memcmp(data, "fLaC", 4) == 0) {
    return Container::flac;
  }
  if (size >= 3 && std::memcmp(data, "ID3", 3) == 0) {
    return Container::mp3;
  }
  // MPEG audio frame sync with layer III. ADTS AAC shares the sync word but
  // always has layer bits 00, so it is not mistaken for MP3.
  if (size >= 2 && data[0] == 0xFF && (data[1] & 0xE0) == 0xE0 && (data[1] & 0x06) == 0x02) {
    return Container::mp3;
  }
  return Container::unknown;
}

ma_result read_stream(ma_decoder* decoder, void* buffer, size_t wanted, size_t* got) {
  auto* stream = static_cast<std::ifstream*>(decoder->pUserData);
  stream->read(static_cast<char*>(buffer), static_cast<std::streamsize>(wanted));
  const size_t count = static_cast<size_t>(stream->gcount());
  if (got != nullptr) {
    *got = count;
  }
  return count == 0 && wanted > 0 ? MA_AT_END : MA_SUCCESS;
}

ma_result seek_stream(ma_decoder* decoder, ma_int64 offset, ma_seek_origin origin) {
  auto* stream = static_cast<std::ifstream*>(decoder->pUserData);
  stream->clear();  // a previous read may have reached the end
  stream->seekg(static_cast<std::streamoff>(offset),
                origin == ma_seek_origin_start     ? std::ios::beg
                : origin == ma_seek_origin_current ? std::ios::cur
                                                   : std::ios::end);
  return stream->good() ? MA_SUCCESS : MA_BAD_SEEK;
}

struct DecoderGuard {
  ma_decoder decoder{};
  bool ready = false;
  ~DecoderGuard() {
    if (ready) {
      ma_decoder_uninit(&decoder);
    }
  }
};

bool read_compressed(const std::string& path, std::ifstream& stream, Container container,
                     int target_rate, AudioBuffer& output, Failure& failure,
                     double max_seconds) {
  const std::string name = container == Container::flac ? "FLAC" : "MP3";
  // Native sample rate, mono float32: resampling uses the same band-limited
  // resampler as WAV input.
  ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, 0);
  config.encodingFormat =
      container == Container::flac ? ma_encoding_format_flac : ma_encoding_format_mp3;
  DecoderGuard guard;
  if (ma_decoder_init(read_stream, seek_stream, &stream, &config, &guard.decoder) != MA_SUCCESS) {
    failure = fail(errors::kAudioFormatUnsupported, "cannot decode the " + name + " file: " + path,
                   {{"path", path}, {"format", name}});
    return false;
  }
  guard.ready = true;
  const int rate = static_cast<int>(guard.decoder.outputSampleRate);
  std::unique_ptr<Resampler> resampler;
  if (rate != target_rate) {
    resampler = std::make_unique<Resampler>(rate, target_rate);
  }

  const double max_frames = max_seconds * rate;
  std::vector<float> block(4096);
  std::vector<float> converted;
  double total = 0.0;
  while (true) {
    ma_uint64 frames = 0;
    const ma_result result =
        ma_decoder_read_pcm_frames(&guard.decoder, block.data(), block.size(), &frames);
    if (result != MA_SUCCESS && result != MA_AT_END) {
      failure = fail(errors::kAudioReadFailed, "cannot read the " + name + " file: " + path,
                     {{"path", path}, {"format", name}});
      return false;
    }
    if (frames == 0) {
      break;
    }
    total += static_cast<double>(frames);
    if (total > max_frames) {
      failure = audio_too_long(path, max_seconds);
      return false;
    }
    const size_t count = static_cast<size_t>(frames);
    if (resampler) {
      converted.clear();
      resampler->process(block.data(), count, converted);
      output.samples.insert(output.samples.end(), converted.begin(), converted.end());
    } else {
      output.samples.insert(output.samples.end(), block.begin(),
                            block.begin() + static_cast<std::ptrdiff_t>(count));
    }
  }
  if (resampler) {
    converted.clear();
    resampler->flush(converted);
    output.samples.insert(output.samples.end(), converted.begin(), converted.end());
  }
  if (output.samples.empty()) {
    failure = fail(errors::kAudioReadFailed, name + " file contains no audio frames: " + path,
                   {{"path", path}, {"format", name}});
    return false;
  }
  return true;
}

}  // namespace

bool read_audio_mono(const std::string& path, int target_rate, AudioBuffer& output,
                     Failure& failure, double max_seconds) {
  output.samples.clear();
  output.sample_rate = target_rate;
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    failure = fail(errors::kAudioOpenFailed, "cannot open audio file: " + path, {{"path", path}});
    return false;
  }
  unsigned char head[12] = {};
  stream.read(reinterpret_cast<char*>(head), sizeof(head));
  const Container container = identify(head, static_cast<size_t>(stream.gcount()));
  if (container == Container::unknown) {
    failure = fail(errors::kAudioFormatUnsupported,
                   "unsupported audio format (use WAV, FLAC or MP3): " + path,
                   {{"path", path}, {"supported", nlohmann::json::array({"wav", "flac", "mp3"})}});
    return false;
  }
  if (container == Container::wav) {
    WavInfo info;
    return read_wav_mono(path, target_rate, output, info, failure, max_seconds);
  }
  stream.clear();
  stream.seekg(0, std::ios::beg);
  return read_compressed(path, stream, container, target_rate, output, failure, max_seconds);
}

}  // namespace rsn
