#pragma once

#include <cstdio>
#include <mutex>
#include <string>

#include "common/errors.hpp"
#include "json.hpp"

namespace rsn {

// Single serialized NDJSON writer. Every event from every thread goes through
// this object, so lines can never interleave (DESIGN.md 20.4).
class ProtocolWriter {
 public:
  ProtocolWriter(std::FILE* stream, std::string session);

  nlohmann::json emit(const std::string& kind, nlohmann::json fields = nlohmann::json::object());
  nlohmann::json emit_status(const std::string& state, const std::string& message = "");
  nlohmann::json emit_error(const Failure& failure, bool fatal);
  nlohmann::json emit_warning(const std::string& code, const std::string& message);

  int64_t sequence() const;
  const std::string& session() const;
  bool failed() const;

 private:
  mutable std::mutex mutex_;
  std::FILE* stream_;
  std::string session_;
  int64_t sequence_ = 0;
  bool failed_ = false;
};

}  // namespace rsn
