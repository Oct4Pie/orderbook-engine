#include <atomic>
#include <cerrno>
#include <pthread.h>

namespace {

int fail_second_launch(pthread_t* thread, const pthread_attr_t* attributes,
                       void* (*start)(void*), void* argument) noexcept {
    static std::atomic<unsigned> launches{};
    if (launches.fetch_add(1, std::memory_order_relaxed) == 1) return EAGAIN;
    return pthread_create(thread, attributes, start, argument);
}

// Test-only dyld interposer. The benchmark must handle a failed thread launch.
[[gnu::used, gnu::section("__DATA,__interpose")]]
const struct {
    decltype(&pthread_create) replacement;
    decltype(&pthread_create) original;
} thread_override{fail_second_launch, pthread_create};

} // namespace
