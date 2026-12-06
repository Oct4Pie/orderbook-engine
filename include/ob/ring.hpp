#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

namespace ob {

// Exactly one producer and one consumer. Each cursor is written by its owner.
// CursorAlignment can be lowered by the benchmark to put both cursors on one cache line.
template <class T, std::size_t Capacity, std::size_t CursorAlignment = 128>
class Ring {
    static_assert(Capacity > 0 && (Capacity & (Capacity - 1)) == 0);
    static_assert(std::atomic<std::size_t>::is_always_lock_free);
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_copy_assignable_v<T>);

public:
    bool push(const T& item) noexcept {
        const auto write = write_.load(std::memory_order_relaxed);
        if (write - read_.load(std::memory_order_acquire) == Capacity) return false;
        slots_[write & (Capacity - 1)] = item;
        write_.store(write + 1, std::memory_order_release);
        return true;
    }

    bool pop(T& item) noexcept {
        const auto read = read_.load(std::memory_order_relaxed);
        if (read == write_.load(std::memory_order_acquire)) return false;
        item = slots_[read & (Capacity - 1)];
        read_.store(read + 1, std::memory_order_release);
        return true;
    }

private:
    alignas(CursorAlignment) std::atomic<std::size_t> write_{0};
    alignas(CursorAlignment) std::atomic<std::size_t> read_{0};
    alignas(128) std::array<T, Capacity> slots_{};
};

} // namespace ob
