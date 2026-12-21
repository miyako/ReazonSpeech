#include "protocol/writer.hpp"

#include "common/utils.hpp"
#include "protocol/events.hpp"

namespace rsn {

ProtocolWriter::ProtocolWriter(std::FILE* stream, std::string session)
    : stream_(stream), session_(std::move(session)) {}

nlohmann::json ProtocolWriter::emit(const std::string& kind, nlohmann::json fields) {
  std::lock_guard<std::mutex> guard(mutex_);
  const int64_t sequence = ++sequence_;
  const nlohmann::json event =
      make_event(kind, sequence, session_, iso8601_now(), std::move(fields));
  const std::string line = serialize_event(event);
  if (stream_ != nullptr) {
    const size_t written = std::fwrite(line.data(), 1, line.size(), stream_);
    if (written != line.size() || std::fflush(stream_) != 0) {
      failed_ = true;
    }
  }
  return event;
}

nlohmann::json ProtocolWriter::emit_status(const std::string& state, const std::string& message) {
  nlohmann::json fields = {{"state", state}};
  fields["message"] = message.empty() ? nlohmann::json(nullptr) : nlohmann::json(message);
  return emit("status", std::move(fields));
}

nlohmann::json ProtocolWriter::emit_error(const Failure& failure, bool fatal) {
  nlohmann::json fields = {{"code", failure.code},
                           {"message", failure.message},
                           {"fatal", fatal}};
  if (!failure.details.empty()) {
    fields["details"] = failure.details;
  }
  return emit("error", std::move(fields));
}

nlohmann::json ProtocolWriter::emit_warning(const std::string& code,
                                            const std::string& message) {
  return emit("warning", {{"code", code}, {"message", message}});
}

int64_t ProtocolWriter::sequence() const {
  std::lock_guard<std::mutex> guard(mutex_);
  return sequence_;
}

const std::string& ProtocolWriter::session() const { return session_; }

bool ProtocolWriter::failed() const {
  std::lock_guard<std::mutex> guard(mutex_);
  return failed_;
}

}  // namespace rsn
