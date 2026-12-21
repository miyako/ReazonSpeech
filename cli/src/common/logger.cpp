#include "common/logger.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>

#include "common/utils.hpp"

namespace rsn {
namespace {

std::atomic<int> g_level{static_cast<int>(LogLevel::warn)};
std::mutex g_mutex;

}  // namespace

bool parse_log_level(const std::string& text, LogLevel& level) {
  if (text == "trace") {
    level = LogLevel::trace;
  } else if (text == "debug") {
    level = LogLevel::debug;
  } else if (text == "info") {
    level = LogLevel::info;
  } else if (text == "warn") {
    level = LogLevel::warn;
  } else if (text == "error") {
    level = LogLevel::error;
  } else if (text == "off") {
    level = LogLevel::off;
  } else {
    return false;
  }
  return true;
}

const char* log_level_name(LogLevel level) {
  switch (level) {
    case LogLevel::trace:
      return "trace";
    case LogLevel::debug:
      return "debug";
    case LogLevel::info:
      return "info";
    case LogLevel::warn:
      return "warn";
    case LogLevel::error:
      return "error";
    case LogLevel::off:
      return "off";
  }
  return "warn";
}

void set_log_level(LogLevel level) { g_level.store(static_cast<int>(level)); }

LogLevel log_level() { return static_cast<LogLevel>(g_level.load()); }

void log_message(LogLevel level, const std::string& message, nlohmann::json details) {
  if (static_cast<int>(level) < g_level.load(std::memory_order_acquire) ||
      level == LogLevel::off) {
    return;
  }
  nlohmann::json line = {{"level", log_level_name(level)},
                         {"time", iso8601_now()},
                         {"message", message}};
  if (details.is_object()) {
    for (auto it = details.begin(); it != details.end(); ++it) {
      line[it.key()] = it.value();
    }
  } else if (!details.is_null()) {
    line["details"] = std::move(details);
  }
  const std::string text = line.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
  std::lock_guard<std::mutex> guard(g_mutex);
  std::fwrite(text.data(), 1, text.size(), stderr);
  std::fflush(stderr);
}

void log_trace(const std::string& message, nlohmann::json details) {
  log_message(LogLevel::trace, message, std::move(details));
}
void log_debug(const std::string& message, nlohmann::json details) {
  log_message(LogLevel::debug, message, std::move(details));
}
void log_info(const std::string& message, nlohmann::json details) {
  log_message(LogLevel::info, message, std::move(details));
}
void log_warn(const std::string& message, nlohmann::json details) {
  log_message(LogLevel::warn, message, std::move(details));
}
void log_error(const std::string& message, nlohmann::json details) {
  log_message(LogLevel::error, message, std::move(details));
}

}  // namespace rsn
