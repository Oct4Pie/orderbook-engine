#pragma once

#include <limits>
#include <string_view>

#ifdef __linux__
#include <pthread.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#endif

namespace ob {

inline std::string_view affinity(int cpu) noexcept {
  if (cpu < 0)
    return "disabled";
#ifdef __linux__
  if (cpu >= CPU_SETSIZE)
    return "failed";
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(cpu, &set);
  return pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0
             ? "pinned"
             : "failed";
#elif defined(__APPLE__)
  if (cpu == std::numeric_limits<int>::max())
    return "failed";
  thread_affinity_policy_data_t policy{cpu + 1};
  return thread_policy_set(pthread_mach_thread_np(pthread_self()),
                           THREAD_AFFINITY_POLICY,
                           reinterpret_cast<thread_policy_t>(&policy),
                           THREAD_AFFINITY_POLICY_COUNT) == KERN_SUCCESS
             ? "advisory"
             : "failed";
#else
  return "unsupported";
#endif
}

} // namespace ob
