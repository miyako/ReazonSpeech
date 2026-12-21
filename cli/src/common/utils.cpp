#include "common/utils.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

namespace fs = std::filesystem;

namespace rsn {
namespace {

std::string current_directory_string() {
  std::error_code ec;
  const auto path = fs::current_path(ec);
  return ec ? std::string(".") : path.string();
}

bool ascii_space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

}  // namespace

std::string uuid_v4() {
  static thread_local std::mt19937_64 engine([] {
    std::random_device device;
    std::seed_seq seed{device(), device(), device(), device()};
    return std::mt19937_64(seed);
  }());
  uint8_t bytes[16];
  for (int i = 0; i < 16; i += 8) {
    const uint64_t value = engine();
    std::memcpy(bytes + i, &value, 8);
  }
  bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x40);
  bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);
  static const char* digits = "0123456789abcdef";
  std::string text;
  text.reserve(36);
  for (int i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      text.push_back('-');
    }
    text.push_back(digits[bytes[i] >> 4]);
    text.push_back(digits[bytes[i] & 0x0f]);
  }
  return text;
}

int64_t wall_clock_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

int64_t monotonic_ms() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string iso8601_from_ms(int64_t ms) {
  const std::time_t seconds = static_cast<std::time_t>(ms / 1000);
  const int millis = static_cast<int>(ms % 1000 < 0 ? ms % 1000 + 1000 : ms % 1000);
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &seconds);
#else
  localtime_r(&seconds, &local);
#endif
  int offset_minutes = 0;
#ifdef _WIN32
  {
    std::tm utc{};
    gmtime_s(&utc, &seconds);
    const int local_seconds = local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec;
    const int utc_seconds = utc.tm_hour * 3600 + utc.tm_min * 60 + utc.tm_sec;
    int difference = local_seconds - utc_seconds;
    if (difference > 12 * 3600) {
      difference -= 24 * 3600;
    } else if (difference < -12 * 3600) {
      difference += 24 * 3600;
    }
    offset_minutes = difference / 60;
  }
#else
  offset_minutes = static_cast<int>(local.tm_gmtoff / 60);
#endif
  char buffer[64];
  char sign = offset_minutes < 0 ? '-' : '+';
  int absolute = offset_minutes < 0 ? -offset_minutes : offset_minutes;
  std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02d.%03d%c%02d:%02d",
                local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour,
                local.tm_min, local.tm_sec, millis, sign, absolute / 60, absolute % 60);
  return buffer;
}

std::string iso8601_now() { return iso8601_from_ms(wall_clock_ms()); }

std::string to_lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

std::string trim(const std::string& value) {
  size_t begin = 0;
  size_t end = value.size();
  while (begin < end && ascii_space(value[begin])) {
    ++begin;
  }
  while (end > begin && ascii_space(value[end - 1])) {
    --end;
  }
  return value.substr(begin, end - begin);
}

bool starts_with(const std::string& value, const std::string& prefix) {
  return value.size() >= prefix.size() && value.compare(0, prefix.size(), prefix) == 0;
}

bool ends_with(const std::string& value, const std::string& suffix) {
  return value.size() >= suffix.size() &&
         value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string format_double(double value, int precision) {
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.*f", precision, value);
  return buffer;
}

std::string hex_encode(const uint8_t* data, size_t size) {
  static const char* digits = "0123456789abcdef";
  std::string text;
  text.reserve(size * 2);
  for (size_t i = 0; i < size; ++i) {
    text.push_back(digits[data[i] >> 4]);
    text.push_back(digits[data[i] & 0x0f]);
  }
  return text;
}

std::string join_path(const std::string& a, const std::string& b) {
  if (a.empty()) {
    return b;
  }
  if (b.empty()) {
    return a;
  }
  const char last = a.back();
  if (last == '/' || last == '\\') {
    return a + b;
  }
  return a + "/" + b;
}

std::string parent_path(const std::string& path) {
  return fs::path(path).parent_path().string();
}

std::string absolute_path(const std::string& path) {
  std::error_code ec;
  const auto absolute = fs::absolute(fs::path(path), ec);
  if (ec) {
    return path;
  }
  return absolute.lexically_normal().string();
}

bool is_directory(const std::string& path) {
  std::error_code ec;
  return fs::is_directory(fs::path(path), ec);
}

bool is_file(const std::string& path) {
  std::error_code ec;
  return fs::is_regular_file(fs::path(path), ec);
}

bool file_exists(const std::string& path) {
  std::error_code ec;
  return fs::exists(fs::path(path), ec);
}

int64_t file_size(const std::string& path) {
  std::error_code ec;
  const auto size = fs::file_size(fs::path(path), ec);
  return ec ? -1 : static_cast<int64_t>(size);
}

std::string default_cache_dir() {
  if (const char* override_path = std::getenv("REAZONSPEECH_CACHE_DIR")) {
    if (*override_path) {
      return absolute_path(override_path);
    }
  }
#ifdef _WIN32
  if (const char* local = std::getenv("LOCALAPPDATA")) {
    if (*local) {
      return join_path(join_path(local, "ReazonSpeech"), "Models");
    }
  }
  return join_path(current_directory_string(), "ReazonSpeech-Models");
#else
  if (const char* home = std::getenv("HOME")) {
    if (*home) {
      return join_path(home, "Library/Application Support/ReazonSpeech/Models");
    }
  }
  return join_path(current_directory_string(), "ReazonSpeech-Models");
#endif
}

bool read_file(const std::string& path, std::string& content, Failure& failure) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    failure = fail(errors::kModelNotFound, "cannot open file: " + path, {{"path", path}});
    return false;
  }
  std::ostringstream buffer;
  buffer << stream.rdbuf();
  content = buffer.str();
  return true;
}

bool write_file_atomic(const std::string& path, const std::string& content, Failure& failure) {
  const std::string temporary = path + ".tmp-" + uuid_v4();
  {
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    if (!stream) {
      failure = fail(errors::kOutputWriteFailed, "cannot create output file: " + path,
                     {{"path", path}});
      return false;
    }
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    stream.flush();
    if (!stream) {
      failure = fail(errors::kOutputWriteFailed, "cannot write output file: " + path,
                     {{"path", path}});
      std::error_code ignored;
      fs::remove(fs::path(temporary), ignored);
      return false;
    }
  }
  std::error_code ec;
  fs::rename(fs::path(temporary), fs::path(path), ec);
  if (ec) {
    fs::remove(fs::path(path), ec);
    ec.clear();
    fs::rename(fs::path(temporary), fs::path(path), ec);
  }
  if (ec) {
    failure = fail(errors::kOutputWriteFailed, "cannot replace output file: " + path,
                   {{"path", path}});
    std::error_code ignored;
    fs::remove(fs::path(temporary), ignored);
    return false;
  }
  return true;
}

bool make_directories(const std::string& path, Failure& failure) {
  std::error_code ec;
  fs::create_directories(fs::path(path), ec);
  if (ec && !fs::is_directory(fs::path(path))) {
    failure = fail(errors::kOutputWriteFailed, "cannot create directory: " + path,
                   {{"path", path}});
    return false;
  }
  return true;
}

bool remove_tree(const std::string& path, Failure& failure) {
  std::error_code ec;
  fs::remove_all(fs::path(path), ec);
  if (ec) {
    failure = fail(errors::kOutputWriteFailed, "cannot remove: " + path, {{"path", path}});
    return false;
  }
  return true;
}

bool read_lines(const std::string& path, std::vector<std::string>& lines, Failure& failure) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    failure = fail(errors::kModelNotFound, "cannot open file: " + path, {{"path", path}});
    return false;
  }
  std::string line;
  while (std::getline(stream, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    lines.push_back(line);
  }
  return true;
}

}  // namespace rsn
