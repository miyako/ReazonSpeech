#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common/errors.hpp"

namespace rsn {

// Random RFC 4122 version 4 identifier (lowercase canonical text).
std::string uuid_v4();

// Wall clock in milliseconds since the Unix epoch.
int64_t wall_clock_ms();

// Monotonic clock in milliseconds; used for timeouts and statistics only.
int64_t monotonic_ms();

// Local time with the UTC offset, millisecond precision:
// 2026-12-21T17:04:05.123+09:00
std::string iso8601_now();

// Local ISO-8601 text for an epoch-millisecond value.
std::string iso8601_from_ms(int64_t ms);

std::string to_lower(std::string value);
std::string trim(const std::string& value);
bool starts_with(const std::string& value, const std::string& prefix);
bool ends_with(const std::string& value, const std::string& suffix);

std::string format_double(double value, int precision = 3);

std::string hex_encode(const uint8_t* data, size_t size);

// Platform cache directory for downloaded models:
//   macOS   ~/Library/Application Support/ReazonSpeech/Models
//   Windows %LOCALAPPDATA%\ReazonSpeech\Models
std::string default_cache_dir();

bool is_directory(const std::string& path);
bool is_file(const std::string& path);
bool file_exists(const std::string& path);

int64_t file_size(const std::string& path);

std::string join_path(const std::string& a, const std::string& b);
std::string parent_path(const std::string& path);
std::string absolute_path(const std::string& path);

bool read_file(const std::string& path, std::string& content, Failure& failure);

// Writes atomically through a temporary file in the same directory.
bool write_file_atomic(const std::string& path, const std::string& content, Failure& failure);

bool make_directories(const std::string& path, Failure& failure);
bool remove_tree(const std::string& path, Failure& failure);

// Reads a text file line by line into memory (used for tokens files).
bool read_lines(const std::string& path, std::vector<std::string>& lines, Failure& failure);

}  // namespace rsn
