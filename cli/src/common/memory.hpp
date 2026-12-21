#pragma once

#include <cstdint>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/task.h>
#include <unistd.h>
#endif

namespace rsn {

// Resident memory of this process in bytes; 0 when unavailable.
inline int64_t process_memory_bytes() {
#if defined(_WIN32)
  PROCESS_MEMORY_COUNTERS counters{};
  if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0) {
    return static_cast<int64_t>(counters.WorkingSetSize);
  }
  return 0;
#elif defined(__APPLE__)
  mach_task_basic_info info{};
  mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
  if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info),
                &count) == KERN_SUCCESS) {
    return static_cast<int64_t>(info.resident_size);
  }
  return 0;
#else
  return 0;
#endif
}

// Number of hardware threads usable for inference defaults.
inline int hardware_threads() {
  const unsigned count = [] {
#if defined(_WIN32)
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwNumberOfProcessors;
#else
    long value = sysconf(_SC_NPROCESSORS_ONLN);
    return value > 0 ? static_cast<unsigned>(value) : 1u;
#endif
  }();
  return count > 0 ? static_cast<int>(count) : 1;
}

}  // namespace rsn
