/** @file @brief Invariant divisors compared with hardware division. */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <uarch/core/arithmetic/fast_divisor_u64.hpp>
#include <utility>

#include "check.hpp"

namespace qualification {
inline void check_divisor_u32(Report& report, std::uint32_t d, std::uint32_t n) noexcept {
  const auto divisor = uarch::arithmetic::FastDivisorU32::try_new(d);
  report.expect(divisor.has_value() == (d != 0), "u32 try_new", d);
  if (!divisor || d == 0) return;
  const auto q = n / d, r = n % d;
  report.expect(divisor->divisor() == d, "u32 divisor", d);
  report.expect(divisor->is_power_of_two() == ((d & (d - 1)) == 0), "u32 is_power_of_two", d);
  report.expect(divisor->div(n) == q, "u32 div", d, n);
  report.expect(divisor->rem(n) == r, "u32 rem", d, n);
  report.expect(divisor->div_rem(n) == std::pair{q, r}, "u32 div_rem", d, n);
  report.expect(divisor->is_multiple_of(n) == (r == 0), "u32 is_multiple_of", d, n);
}

/// The defect is xored into the reference quotient. Only the negative control passes a value other than zero.
inline void check_divisor_u64(Report& report, std::uint64_t d, std::uint64_t n, std::uint64_t defect = 0) noexcept {
  const auto divisor = uarch::arithmetic::FastDivisorU64::try_new(d);
  report.expect(divisor.has_value() == (d != 0), "u64 try_new", d);
  if (!divisor || d == 0) return;
  const auto q = (n / d) ^ defect, r = n % d;
  report.expect(divisor->divisor() == d, "u64 divisor", d);
  report.expect(divisor->is_power_of_two() == ((d & (d - 1)) == 0), "u64 is_power_of_two", d);
  report.expect(divisor->div(n) == q, "u64 div", d, n);
  report.expect(divisor->rem(n) == r, "u64 rem", d, n);
  report.expect(divisor->div_rem(n) == std::pair{q, r}, "u64 div_rem", d, n);
  report.expect(divisor->is_multiple_of(n) == (r == 0), "u64 is_multiple_of", d, n);
  report.expect(divisor->div_branchless(n) == q, "u64 div_branchless", d, n);
  report.expect(divisor->rem_branchless(n) == r, "u64 rem_branchless", d, n);
  report.expect(divisor->div_rem_branchless(n) == std::pair{q, r}, "u64 div_rem_branchless", d, n);
}

/// A wrong reciprocal first fails next to a multiple of the divisor, which independent random values rarely hit.
inline void check_divisors_near(Report& report, std::uint64_t d, std::uint64_t n) noexcept {
  const auto narrow_d = static_cast<std::uint32_t>(d), narrow_n = static_cast<std::uint32_t>(n);
  check_divisor_u32(report, narrow_d, narrow_n);
  check_divisor_u64(report, d, n);
  if (narrow_d != 0) {
    const auto multiple = narrow_n - narrow_n % narrow_d;
    check_divisor_u32(report, narrow_d, multiple);
    check_divisor_u32(report, narrow_d, multiple - 1);
  }
  if (d != 0) {
    const auto multiple = n - n % d;
    check_divisor_u64(report, d, multiple);
    check_divisor_u64(report, d, multiple - 1);
  }
}

/// Zero, the neighbors of every power of two, and the ends of the range.
template <class T>
consteval auto edge_values() {
  constexpr auto kBits = static_cast<std::size_t>(std::numeric_limits<T>::digits);
  std::array<T, kBits * 3 + 2> edges{};
  std::size_t count = 0;
  for (std::size_t bit = 0; bit < kBits; ++bit) {
    const auto power = static_cast<T>(T{1} << bit);
    edges[count++] = power - 1;
    edges[count++] = power;
    edges[count++] = power + 1;
  }
  edges[count++] = std::numeric_limits<T>::max() - 1;
  edges[count++] = std::numeric_limits<T>::max();
  return edges;
}

inline void check_divisor_edges(Report& report) noexcept {
  static constexpr auto kNarrow = edge_values<std::uint32_t>();
  static constexpr auto kWide = edge_values<std::uint64_t>();
  for (const auto d : kNarrow)
    for (const auto n : kNarrow) check_divisor_u32(report, d, n);
  for (const auto d : kWide)
    for (const auto n : kWide) check_divisors_near(report, d, n);
  for (std::uint32_t d = 0; d < 256; ++d)
    for (std::uint32_t n = 0; n < 1024; ++n) {
      check_divisor_u32(report, d, n);
      check_divisor_u64(report, d, n);
    }
}
}  // namespace qualification
