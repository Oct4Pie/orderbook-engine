#include "ob/match.hpp"
#include "ob/ring.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdlib>
#include <new>

namespace {

thread_local std::size_t allocations{};
thread_local bool track{};

void *try_allocate(std::size_t size, std::size_t alignment = 0) noexcept {
  if (track)
    ++allocations;
  void *result = nullptr;
  size = size ? size : 1;
  if (alignment) {
    if (posix_memalign(&result, alignment, size) != 0)
      return nullptr;
  } else {
    result = std::malloc(size);
  }
  return result;
}

void *allocate(std::size_t size, std::size_t alignment = 0) {
  if (auto *result = try_allocate(size, alignment))
    return result;
  throw std::bad_alloc();
}

} // namespace

void *operator new(std::size_t size) { return allocate(size); }
void *operator new[](std::size_t size) { return allocate(size); }
void *operator new(std::size_t size, std::align_val_t align) {
  return allocate(size, static_cast<std::size_t>(align));
}
void *operator new[](std::size_t size, std::align_val_t align) {
  return allocate(size, static_cast<std::size_t>(align));
}
void *operator new(std::size_t size, const std::nothrow_t &) noexcept {
  return try_allocate(size);
}
void *operator new[](std::size_t size, const std::nothrow_t &) noexcept {
  return try_allocate(size);
}
void *operator new(std::size_t size, std::align_val_t align,
                   const std::nothrow_t &) noexcept {
  return try_allocate(size, static_cast<std::size_t>(align));
}
void *operator new[](std::size_t size, std::align_val_t align,
                     const std::nothrow_t &) noexcept {
  return try_allocate(size, static_cast<std::size_t>(align));
}
void operator delete(void *ptr) noexcept { std::free(ptr); }
void operator delete[](void *ptr) noexcept { std::free(ptr); }
void operator delete(void *ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete[](void *ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete(void *ptr, std::align_val_t) noexcept { std::free(ptr); }
void operator delete[](void *ptr, std::align_val_t) noexcept { std::free(ptr); }
void operator delete(void *ptr, std::size_t, std::align_val_t) noexcept {
  std::free(ptr);
}
void operator delete[](void *ptr, std::size_t, std::align_val_t) noexcept {
  std::free(ptr);
}
void operator delete(void *ptr, const std::nothrow_t &) noexcept {
  std::free(ptr);
}
void operator delete[](void *ptr, const std::nothrow_t &) noexcept {
  std::free(ptr);
}
void operator delete(void *ptr, std::align_val_t,
                     const std::nothrow_t &) noexcept {
  std::free(ptr);
}
void operator delete[](void *ptr, std::align_val_t,
                       const std::nothrow_t &) noexcept {
  std::free(ptr);
}

TEST(Allocation, ParserRingBooksAndMatching) {
  using namespace ob;
  // Direct calls exercise the test hooks even in optimized builds.
  track = true;
  auto *ordinary = ::operator new(16);
  auto *aligned = ::operator new[](128, std::align_val_t{128});
  auto *nothrow = ::operator new(16, std::nothrow);
  track = false;
  ::operator delete(ordinary);
  ::operator delete[](aligned, std::align_val_t{128});
  ::operator delete(nothrow);
  ASSERT_EQ(allocations, 3U);

  for (const auto layout : {Layout::array, Layout::tree}) {
    Book book(layout, {128, 128, 1, 128});
    Matcher matcher(layout, {128, 128, 1, 128});
    Ring<Event, 4> ring;
    std::array<std::byte, 38> frame{};
    frame[1] = std::byte{36};
    frame[2] = std::byte{'A'};
    frame[21] = std::byte{'B'};
    frame[25] = std::byte{10};
    frame[37] = std::byte{50};
    std::size_t trades = 0;
    const auto emit = [&](const Trade &) noexcept { ++trades; };

    allocations = 0;
    track = true;
    bool ok = true;
    for (std::uint64_t i = 1; i <= 1000; ++i) {
      Event event;
      std::span<const std::byte> cursor(frame);
      ok &= next_frame(cursor, event) == Decode::ok;
      event.id = i;
      ok &= ring.push(event) && ring.pop(event) &&
            book.apply(event) == Status::ok;
      ok &= book.reduce(0, i, 5) == Status::ok;
      ok &= book.replace(
                {.id = i, .replacement = i + 1, .price = 75, .quantity = 20}) ==
            Status::ok;
      ok &= book.remove(0, i + 1) == Status::ok;
      ok &= matcher.submit({i, 1, 100, 10, Side::sell, Kind::limit}, emit)
                .outcome == Outcome::resting;
      ok &= matcher.submit({i + 1, 2, 100, 10, Side::buy, Kind::fok}, emit)
                .outcome == Outcome::filled;
    }
    track = false;
    EXPECT_TRUE(ok);
    EXPECT_EQ(trades, 1000U);
    EXPECT_EQ(allocations, 0U);
  }
}
