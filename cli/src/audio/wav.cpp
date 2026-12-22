#include "audio/wav.hpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

#include "audio/resampler.hpp"

namespace rsn {
namespace {

uint16_t read_u16(const unsigned char* data) {
  return static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
}

uint32_t read_u32(const unsigned char* data) {
  return static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
         (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
}

constexpr int kFormatPcm = 1;
constexpr int kFormatFloat = 3;
constexpr int kFormatExtensible = 0xFFFE;

struct Conversion {
  bool supported = false;
  std::string describe;
};

Conversion describe_format(const WavInfo& info) {
  Conversion conversion;
  if (info.bits_per_sample == 8) {
    conversion.supported = !info.is_float;
    conversion.describe = "8-bit PCM";
  } else if (info.bits_per_sample == 16) {
    conversion.supported = !info.is_float;
    conversion.describe = "16-bit PCM";
  } else if (info.bits_per_sample == 24) {
    conversion.supported = !info.is_float;
    conversion.describe = "24-bit PCM";
  } else if (info.bits_per_sample == 32) {
    conversion.supported = true;
    conversion.describe = info.is_float ? "32-bit float" : "32-bit PCM";
  } else {
    conversion.supported = false;
    conversion.describe = std::to_string(info.bits_per_sample) + "-bit";
  }
  return conversion;
}

}  // namespace

Failure audio_too_long(const std::string& path, double max_seconds) {
  return fail(errors::kAudioFormatUnsupported,
              "audio is longer than the configured limit of " +
                  std::to_string(static_cast<int>(max_seconds)) + " s",
              {{"path", path}, {"limit_seconds", max_seconds}});
}

std::string WavInfo::codec_name() const {
  if (is_float) {
    return "float" + std::to_string(bits_per_sample);
  }
  return "pcm" + std::to_string(bits_per_sample);
}

bool read_wav_mono(const std::string& path, int target_rate, AudioBuffer& output,
                   WavInfo& info, Failure& failure, double max_seconds) {
  output.samples.clear();
  output.sample_rate = target_rate;
  info = WavInfo();

  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    failure = fail(errors::kAudioOpenFailed, "cannot open audio file: " + path,
                   {{"path", path}});
    return false;
  }

  unsigned char riff[12];
  if (!stream.read(reinterpret_cast<char*>(riff), 12) || std::memcmp(riff, "RIFF", 4) != 0 ||
      std::memcmp(riff + 8, "WAVE", 4) != 0) {
    failure = fail(errors::kAudioFormatUnsupported,
                   "not a RIFF/WAVE file (only RIFF/WAVE is supported): " + path,
                   {{"path", path}});
    return false;
  }

  bool have_format = false;
  bool have_data = false;
  std::unique_ptr<Resampler> resampler;

  auto decode_chunk = [&](int64_t data_bytes) -> bool {
    const int bytes_per_frame = info.channels * (info.bits_per_sample / 8);
    if (bytes_per_frame <= 0) {
      failure = fail(errors::kAudioFormatUnsupported, "invalid WAVE frame size", {{"path", path}});
      return false;
    }
    // The limit is a duration, so it counts frames at the file's own rate.
    const int64_t max_frames = static_cast<int64_t>(max_seconds * info.sample_rate);
    const size_t frames_per_block = 4096;
    std::vector<unsigned char> buffer(frames_per_block * static_cast<size_t>(bytes_per_frame));
    std::vector<float> mono(frames_per_block);
    std::vector<float> resampled;
    int64_t remaining = data_bytes;  // < 0 => until EOF
    int64_t total_frames = 0;
    while (remaining != 0) {
      size_t wanted = buffer.size();
      if (remaining > 0 && static_cast<int64_t>(wanted) > remaining) {
        wanted = static_cast<size_t>(remaining);
      }
      stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(wanted));
      const size_t got = static_cast<size_t>(stream.gcount());
      if (got == 0) {
        break;
      }
      const size_t frames = got / static_cast<size_t>(bytes_per_frame);
      if (frames == 0) {
        break;
      }
      for (size_t frame = 0; frame < frames; ++frame) {
        double sum = 0.0;
        for (int channel = 0; channel < info.channels; ++channel) {
          const unsigned char* sample =
              buffer.data() + (frame * static_cast<size_t>(info.channels) +
                               static_cast<size_t>(channel)) *
                                  static_cast<size_t>(info.bits_per_sample / 8);
          double value = 0.0;
          if (info.is_float) {
            float raw = 0.0f;
            std::memcpy(&raw, sample, sizeof(float));
            value = raw;
          } else if (info.bits_per_sample == 8) {
            value = (static_cast<double>(sample[0]) - 128.0) / 128.0;
          } else if (info.bits_per_sample == 16) {
            int16_t raw = 0;
            std::memcpy(&raw, sample, sizeof(int16_t));
            value = static_cast<double>(raw) / 32768.0;
          } else if (info.bits_per_sample == 24) {
            int32_t raw = static_cast<int32_t>(sample[0]) |
                          (static_cast<int32_t>(sample[1]) << 8) |
                          (static_cast<int32_t>(sample[2]) << 16);
            if ((raw & 0x800000) != 0) {
              raw |= ~0xFFFFFF;
            }
            value = static_cast<double>(raw) / 8388608.0;
          } else {
            int32_t raw = 0;
            std::memcpy(&raw, sample, sizeof(int32_t));
            value = static_cast<double>(raw) / 2147483648.0;
          }
          sum += value;
        }
        mono[frame] = static_cast<float>(sum / info.channels);
      }
      total_frames += static_cast<int64_t>(frames);
      if (total_frames > max_frames) {
        failure = audio_too_long(path, max_seconds);
        return false;
      }
      if (resampler) {
        resampled.clear();
        resampler->process(mono.data(), frames, resampled);
        output.samples.insert(output.samples.end(), resampled.begin(), resampled.end());
      } else {
        output.samples.insert(output.samples.end(), mono.begin(), mono.begin() + static_cast<std::ptrdiff_t>(frames));
      }
      if (remaining > 0) {
        remaining -= static_cast<int64_t>(got);
      }
    }
    info.frames = total_frames;
    return true;
  };

  unsigned char chunk[8];
  while (stream.read(reinterpret_cast<char*>(chunk), 8)) {
    const uint32_t size = read_u32(chunk + 4);
    if (std::memcmp(chunk, "fmt ", 4) == 0) {
      if (size < 16 || size > 4096) {
        failure = fail(errors::kAudioFormatUnsupported, "invalid WAVE fmt chunk", {{"path", path}});
        return false;
      }
      std::vector<unsigned char> fmt(size);
      if (!stream.read(reinterpret_cast<char*>(fmt.data()), static_cast<std::streamsize>(size))) {
        failure = fail(errors::kAudioReadFailed, "truncated WAVE fmt chunk", {{"path", path}});
        return false;
      }
      info.format_tag = read_u16(fmt.data());
      info.channels = read_u16(fmt.data() + 2);
      info.sample_rate = static_cast<int>(read_u32(fmt.data() + 4));
      info.bits_per_sample = read_u16(fmt.data() + 14);
      info.is_float = info.format_tag == kFormatFloat;
      if (info.format_tag == kFormatExtensible && size >= 40) {
        const uint16_t subformat = read_u16(fmt.data() + 24);
        info.is_float = subformat == kFormatFloat;
        if (subformat != kFormatPcm && subformat != kFormatFloat) {
          info.format_tag = subformat;
        } else {
          info.format_tag = subformat;
        }
      }
      if (info.sample_rate < 4000 || info.sample_rate > 384000) {
        failure = fail(errors::kAudioFormatUnsupported,
                       "unsupported sample rate: " + std::to_string(info.sample_rate),
                       {{"path", path}, {"sample_rate", info.sample_rate}});
        return false;
      }
      if (info.channels < 1 || info.channels > 64) {
        failure = fail(errors::kAudioFormatUnsupported,
                       "unsupported channel count: " + std::to_string(info.channels),
                       {{"path", path}, {"channels", info.channels}});
        return false;
      }
      const Conversion conversion = describe_format(info);
      if (!conversion.supported) {
        failure = fail(errors::kAudioFormatUnsupported,
                       "unsupported WAVE sample format: " + conversion.describe,
                       {{"path", path}, {"bits_per_sample", info.bits_per_sample}});
        return false;
      }
      have_format = true;
      if (info.sample_rate != target_rate) {
        resampler = std::make_unique<Resampler>(info.sample_rate, target_rate);
      }
      if (size & 1) {
        stream.seekg(1, std::ios::cur);
      }
    } else if (std::memcmp(chunk, "data", 4) == 0) {
      if (!have_format) {
        failure = fail(errors::kAudioFormatUnsupported, "WAVE data chunk precedes fmt chunk",
                       {{"path", path}});
        return false;
      }
      const int64_t declared = size == 0 || size == 0xFFFFFFFFu ? -1 : static_cast<int64_t>(size);
      if (!decode_chunk(declared)) {
        return false;
      }
      have_data = true;
      if (declared < 0) {
        break;
      }
      if (declared & 1) {
        stream.seekg(1, std::ios::cur);
      }
    } else {
      if (!stream.seekg(static_cast<std::streamoff>(size + (size & 1)), std::ios::cur)) {
        break;
      }
    }
  }

  if (!have_format) {
    failure = fail(errors::kAudioFormatUnsupported, "WAVE file has no fmt chunk: " + path,
                   {{"path", path}});
    return false;
  }
  if (!have_data) {
    failure = fail(errors::kAudioReadFailed, "WAVE file has no data chunk: " + path,
                   {{"path", path}});
    return false;
  }
  if (resampler) {
    std::vector<float> tail;
    resampler->flush(tail);
    output.samples.insert(output.samples.end(), tail.begin(), tail.end());
  }
  if (output.samples.empty()) {
    failure = fail(errors::kAudioReadFailed, "WAVE file contains no audio frames: " + path,
                   {{"path", path}});
    return false;
  }
  info.duration_seconds =
      info.sample_rate > 0 ? static_cast<double>(info.frames) / info.sample_rate : 0.0;
  return true;
}

}  // namespace rsn
