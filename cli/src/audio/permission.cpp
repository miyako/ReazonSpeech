#include "audio/capture.hpp"

#if defined(__APPLE__)
#include <string>
namespace rsn {
// Implemented in permission_mac.mm.
std::string macos_microphone_permission(bool request, std::string& detail);
}  // namespace rsn
#endif

namespace rsn {

PermissionState microphone_permission(bool request) {
  PermissionState state;
#if defined(__APPLE__)
  state.platform = "macos";
  // The 4D host application owns the NSMicrophoneUsageDescription string; a
  // process launched without it can only report that consent is required.
  state.requires_host_entitlement = true;
  state.status = macos_microphone_permission(request, state.detail);
#elif defined(_WIN32)
  state.platform = "windows";
  state.status = "unknown";
  state.detail =
      "Windows exposes microphone consent through Settings > Privacy > Microphone; "
      "the CLI cannot query it without the Windows Runtime.";
  (void)request;
#else
  state.platform = "unknown";
  state.status = "unsupported";
  state.detail = "microphone permission is not modelled on this platform";
  (void)request;
#endif
  return state;
}

}  // namespace rsn
