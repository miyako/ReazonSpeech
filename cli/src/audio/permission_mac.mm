// macOS microphone consent query/request. Compiled as Objective-C++ and only
// linked into the macOS build.
#import <AVFoundation/AVFoundation.h>

#include <dispatch/dispatch.h>

#include <string>

namespace rsn {

std::string macos_microphone_permission(bool request, std::string& detail) {
  @autoreleasepool {
    const AVAuthorizationStatus status =
        [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
    switch (status) {
      case AVAuthorizationStatusAuthorized:
        detail = "microphone access granted";
        return "granted";
      case AVAuthorizationStatusDenied:
        detail =
            "microphone access denied; enable it in System Settings > Privacy & Security > "
            "Microphone";
        return "denied";
      case AVAuthorizationStatusRestricted:
        detail = "microphone access is restricted by a system policy";
        return "denied";
      case AVAuthorizationStatusNotDetermined:
        break;
    }
    if (!request) {
      detail = "microphone access has not been requested yet";
      return "undetermined";
    }
    dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);
    __block bool granted = false;
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio
                             completionHandler:^(BOOL allowed) {
                               granted = allowed != NO;
                               dispatch_semaphore_signal(semaphore);
                             }];
    const dispatch_time_t timeout = dispatch_time(DISPATCH_TIME_NOW, 25 * NSEC_PER_SEC);
    if (dispatch_semaphore_wait(semaphore, timeout) != 0) {
      detail = "the microphone permission request timed out";
      return "undetermined";
    }
    detail = granted ? "microphone access granted"
                     : "microphone access denied by the user or the host application";
    return granted ? "granted" : "denied";
  }
}

}  // namespace rsn
