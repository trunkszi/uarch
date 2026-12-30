/** @file @brief Reproducible inputs and mismatch accounting shared by the oracle and the fuzz targets. */
#pragma once

#include <cinttypes>
#include <cstdint>
#include <cstdio>

namespace qualification {
class SplitMix64 {
  std::uint64_t state_;

 public:
  explicit constexpr SplitMix64(std::uint64_t seed) noexcept : state_(seed) {}
  constexpr std::uint64_t next() noexcept {
    state_ += 0x9e3779b97f4a7c15ULL;
    auto z = state_;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
  }
  /// Every bit width is equally likely, so small divisors and values are not rare.
  constexpr std::uint64_t next_scaled() noexcept {
    const auto value = next();
    return value >> (next() & 63U);
  }
};

/// Counts violated laws and prints the first ones with their inputs.
class Report {
  static constexpr std::uint64_t kPrinted = 10;
  std::uint64_t mismatches_{};

  [[gnu::cold, gnu::noinline]] void fail(const char* law, std::uint64_t a, std::uint64_t b) noexcept {
    if (++mismatches_ <= kPrinted) std::fprintf(stderr, "mismatch: %s (0x%" PRIx64 ", 0x%" PRIx64 ")\n", law, a, b);
  }

 public:
  [[gnu::always_inline]] void expect(bool holds, const char* law, std::uint64_t a = 0, std::uint64_t b = 0) noexcept {
    if (!holds) [[unlikely]]
      fail(law, a, b);
  }
  [[nodiscard]] std::uint64_t mismatches() const noexcept { return mismatches_; }
};
}  // namespace qualification
