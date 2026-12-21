#pragma once

#include <cstdint>
#include <string>

#include "json.hpp"

namespace rsn {

// Builds one protocol event with the mandatory envelope fields first
// (DESIGN.md 17.2). Field order is stable so transcripts are diffable.
nlohmann::json make_event(const std::string& kind, int64_t sequence, const std::string& session,
                          const std::string& timestamp, nlohmann::json fields);

// utt-000001
std::string utterance_id(int64_t index);

// Serializes one event as a single UTF-8 line terminated by LF.
std::string serialize_event(const nlohmann::json& event);

}  // namespace rsn
