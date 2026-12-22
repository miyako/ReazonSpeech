#pragma once

#include <string>

#include "audio/wav.hpp"
#include "common/errors.hpp"

namespace rsn {

// Longest recording one invocation accepts. The decoded audio stays in memory
// (about 230 MB per hour at 16 kHz), so the bound is explicit and reported.
inline constexpr double kMaxAudioSeconds = 3600.0;

// Decodes a WAV, FLAC or MP3 file to mono float32 at `target_rate`. The
// container is identified by its content, never by the file name.
bool read_audio_mono(const std::string& path, int target_rate, AudioBuffer& output,
                     Failure& failure, double max_seconds = kMaxAudioSeconds);

}  // namespace rsn
