/** @file @brief Decoding of fuzzer bytes into typed values, with a text form for the seed files. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>

#include "oracle_detail/check.hpp"

namespace qualification {
/// The character '0' decodes to a zero byte, so seeds are plain text. An exhausted input yields zeros.
class Input {
  std::span<const std::uint8_t> rest_;

 public:
  explicit Input(std::span<const std::uint8_t> bytes) noexcept : rest_(bytes) {}
  [[nodiscard]] bool empty() const noexcept { return rest_.empty(); }
  std::uint8_t byte() noexcept {
    if (rest_.empty()) return 0;
    const auto value = static_cast<std::uint8_t>(rest_.front() ^ std::uint8_t{'0'});
    rest_ = rest_.subspan(1);
    return value;
  }
  template <class T>
  T raw() noexcept {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) value |= std::uint64_t{byte()} << (8 * i);
    return static_cast<T>(value);
  }
  /// The first byte selects raw bytes, a neighbor of a power of two, or the neighbor of the maximum.
  std::uint64_t word() noexcept {
    const auto form = byte();
    switch (form & 7U) {
      case 0:
        return raw<std::uint64_t>();
      case 1:
        return std::uint64_t{1} << (byte() & 63U);
      case 2:
        return (std::uint64_t{1} << (byte() & 63U)) - 1;
      case 3:
        return (std::uint64_t{1} << (byte() & 63U)) + 1;
      case 4:
        return ~std::uint64_t{byte()};
      case 5:
        return raw<std::uint64_t>() >> (byte() & 63U);
      default:
        return raw<std::uint16_t>();
    }
  }
  [[nodiscard]] std::string_view text() const noexcept { return {reinterpret_cast<const char*>(rest_.data()), rest_.size()}; }
};

/// libFuzzer reports an abort as a crash and keeps the input.
inline void finish(const Report& report) noexcept {
  if (report.mismatches() != 0) std::abort();
}
}  // namespace qualification
