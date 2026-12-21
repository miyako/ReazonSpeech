#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace rsn {

// Streaming SHA-256 (FIPS 180-4), used for model verification only.
class Sha256 {
 public:
  Sha256();

  void update(const void* data, size_t size);
  std::string hex_digest();

  // Convenience helper: hex digest of an in-memory buffer.
  static std::string digest(const void* data, size_t size);

  // Convenience helper: hex digest of a file on disk.
  static bool file_digest(const std::string& path, std::string& hex, std::string& error);

 private:
  void transform(const uint8_t block[64]);

  std::array<uint32_t, 8> state_;
  std::array<uint8_t, 64> buffer_{};
  size_t buffer_size_ = 0;
  uint64_t total_size_ = 0;
};

}  // namespace rsn
