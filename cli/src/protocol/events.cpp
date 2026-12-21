#include "protocol/events.hpp"

#include <cstdio>

#include "generated.hpp"

namespace rsn {

nlohmann::json make_event(const std::string& kind, int64_t sequence, const std::string& session,
                          const std::string& timestamp, nlohmann::json fields) {
  nlohmann::json event = {{"protocol", kProtocolVersion},
                          {"kind", kind},
                          {"seq", sequence},
                          {"session", session},
                          {"timestamp", timestamp}};
  if (fields.is_object()) {
    for (auto it = fields.begin(); it != fields.end(); ++it) {
      event[it.key()] = it.value();
    }
  }
  return event;
}

std::string utterance_id(int64_t index) {
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "utt-%06lld", static_cast<long long>(index));
  return buffer;
}

std::string serialize_event(const nlohmann::json& event) {
  std::string line =
      event.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
  line.push_back('\n');
  return line;
}

}  // namespace rsn
