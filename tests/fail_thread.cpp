#include <cerrno>
#include <pthread.h>

namespace {

int unavailable(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*) noexcept {
    return EAGAIN;
}

// Test-only dyld interposer. The benchmark must handle a failed thread launch.
[[gnu::used, gnu::section("__DATA,__interpose")]]
const struct {
    decltype(&pthread_create) replacement;
    decltype(&pthread_create) original;
} thread_override{unavailable, pthread_create};

} // namespace
