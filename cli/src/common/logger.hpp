#pragma once

#include <string>

#include "json.hpp"

namespace rsn {

enum class LogLevel : int { trace = 0, debug = 1, info = 2, warn = 3, error = 4, off = 5 };

bool parse_log_level(const std::string& text, LogLevel& level);
const char* log_level_name(LogLevel level);

void set_log_level(LogLevel level);
LogLevel log_level();

// Structured log line on stderr. stdout belongs to the protocol writer only.
void log_message(LogLevel level, const std::string& message,
                 nlohmann::json details = nlohmann::json::object());

void log_trace(const std::string& message, nlohmann::json details = nlohmann::json::object());
void log_debug(const std::string& message, nlohmann::json details = nlohmann::json::object());
void log_info(const std::string& message, nlohmann::json details = nlohmann::json::object());
void log_warn(const std::string& message, nlohmann::json details = nlohmann::json::object());
void log_error(const std::string& message, nlohmann::json details = nlohmann::json::object());

}  // namespace rsn
