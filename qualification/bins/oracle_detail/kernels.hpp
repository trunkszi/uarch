/** @file @brief Tier kernels and fixed-width vectors compared with scalar references on every x86 tier. */
#pragma once

#if !defined(__x86_64__)
#error "The oracle compares the x86 tiers and needs an x86-64 target"
#endif

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <type_traits>
#include <uarch/arch/entry.hpp>
#include <uarch/core/simd/vec.hpp>
#include <uarch/detect/cpuid.hpp>

#include "check.hpp"

namespace qualification {
namespace arch = uarch::arch;
namespace simd = uarch::simd;

template <class Token>
concept V3Token = std::same_as<Token, arch::X86V3> || std::same_as<Token, arch::X86V3SlowPdep>;

/// The tiers that this host can execute. A missing tier lowers count(), so the caller cannot overlook it.
struct Tiers {
  bool v3{}, v4{};
  [[nodiscard]] static Tiers of_host() noexcept {
    const uarch::detect::HardwareCpuid cpu;
    return {uarch::detect::v3_supported(cpu), uarch::detect::v4_supported(cpu)};
  }
  [[nodiscard]] int count() const noexcept { return 1 + (v3 ? 2 : 0) + (v4 ? 1 : 0); }

  template <auto Body, class... Args>
  void run(Args... args) const noexcept {
    arch::run<Body>(arch::Scalar{}, args...);
    if (v3) {
      arch::run<Body>(arch::X86V3::assume_supported(arch::unchecked_tag), args...);
      arch::run<Body>(arch::X86V3SlowPdep::assume_supported(arch::unchecked_tag), args...);
    }
    if (v4) arch::run<Body>(arch::X86V4::assume_supported(arch::unchecked_tag), args...);
  }
};

struct KernelInput {
  std::uint64_t value{}, mask{};
  std::array<std::int64_t, 4> keys{}, values{};
  std::int64_t limit{};
};
struct KernelOutput {
  std::uint64_t gathered{}, scattered{};
  std::int64_t sum{};
  std::optional<std::uint32_t> first{};
  bool operator==(const KernelOutput&) const noexcept = default;
};

inline KernelOutput kernel_reference(const KernelInput& in) noexcept {
  KernelOutput out;
  unsigned packed = 0;
  for (unsigned bit = 0; bit < 64; ++bit) {
    if (((in.mask >> bit) & 1U) == 0) continue;
    out.gathered |= ((in.value >> bit) & 1U) << packed;
    out.scattered |= ((in.value >> packed) & 1U) << bit;
    ++packed;
  }
  std::uint64_t sum = 0;
  for (std::uint32_t lane = 0; lane < 4; ++lane) {
    if (in.keys[lane] < in.limit) sum += static_cast<std::uint64_t>(in.values[lane]);
    if (!out.first && in.keys[lane] >= in.limit) out.first = lane;
  }
  out.sum = static_cast<std::int64_t>(sum);
  return out;
}

// A kernel can only be inlined into a function with the same literal target, so each target repeats the calls.
struct KernelBody {
  [[gnu::always_inline]] void operator()(arch::Scalar token, const KernelInput* in, const KernelOutput* expected,
                                         Report* report) const noexcept {
    const KernelOutput actual{token.bit_gather(in->value, in->mask), token.bit_scatter(in->value, in->mask),
                              token.masked_sum_lt_i64x4(in->keys, in->values, in->limit),
                              token.find_first_ge_i64x4(in->keys, in->limit)};
    report->expect(actual == *expected, "scalar kernels", in->value, in->mask);
  }
  template <V3Token Token>
  [[gnu::target("arch=x86-64-v3"), gnu::always_inline]] void operator()(Token token, const KernelInput* in,
                                                                        const KernelOutput* expected,
                                                                        Report* report) const noexcept {
    const KernelOutput actual{token.bit_gather(in->value, in->mask), token.bit_scatter(in->value, in->mask),
                              token.masked_sum_lt_i64x4(in->keys, in->values, in->limit),
                              token.find_first_ge_i64x4(in->keys, in->limit)};
    report->expect(actual == *expected, Token::fast_pdep ? "v3 kernels" : "v3 slow-pdep kernels", in->value, in->mask);
  }
  [[gnu::target("arch=x86-64-v4"), gnu::always_inline]] void operator()(arch::X86V4 token, const KernelInput* in,
                                                                        const KernelOutput* expected,
                                                                        Report* report) const noexcept {
    const KernelOutput actual{token.bit_gather(in->value, in->mask), token.bit_scatter(in->value, in->mask),
                              token.masked_sum_lt_i64x4(in->keys, in->values, in->limit),
                              token.find_first_ge_i64x4(in->keys, in->limit)};
    report->expect(actual == *expected, "v4 kernels", in->value, in->mask);
  }
};

inline void check_kernels(Report& report, Tiers tiers, const KernelInput& in) noexcept {
  const auto expected = kernel_reference(in);
  tiers.run<KernelBody{}, const KernelInput*, const KernelOutput*, Report*>(&in, &expected, &report);
}

template <class T, int N>
using Lanes = std::array<T, static_cast<std::size_t>(N)>;

template <class T, int N>
struct VectorInput {
  Lanes<T, N> a{}, b{};
};
/// The masks hold ==, !=, <, <=, >, >= and then the and, or, xor, not of (a < b) and (a == b).
template <class T, int N>
struct VectorOutput {
  Lanes<T, N> sum{}, difference{}, product{}, selected{}, conjunction{}, disjunction{}, exclusive{}, inverted{};
  std::array<std::uint64_t, 10> masks{};
  T total{}, least{}, greatest{}, any_bits{}, all_bits{};
  std::uint32_t count{};
  std::optional<std::uint32_t> first{};
  bool all{}, any{}, none{};
};

template <class T, int N>
[[gnu::always_inline]] inline void vector_ops(const VectorInput<T, N>& in, VectorOutput<T, N>& out) noexcept {
  using V = simd::vec<T, N>;
  const auto a = simd::unchecked_load<V>(in.a.data());
  const auto b = V::from_array(in.b);
  const auto less = a < b, equal = a == b;
  out.sum = (a + b).to_array();
  out.difference = (a - b).to_array();
  out.product = (a * b).to_array();
  out.selected = simd::select(less, a, b).to_array();
  out.masks = {equal.to_bitmask(),          (a != b).to_bitmask(), less.to_bitmask(),           (a <= b).to_bitmask(),
               (a > b).to_bitmask(),        (a >= b).to_bitmask(), (less & equal).to_bitmask(), (less | equal).to_bitmask(),
               (less ^ equal).to_bitmask(), (~less).to_bitmask()};
  out.total = simd::reduce(a);
  out.least = simd::reduce_min(a);
  out.greatest = simd::reduce_max(a);
  if constexpr (std::integral<T>) {
    out.conjunction = (a & b).to_array();
    out.disjunction = (a | b).to_array();
    out.exclusive = (a ^ b).to_array();
    out.inverted = (~a).to_array();
    out.any_bits = simd::reduce_or(a);
    out.all_bits = simd::reduce_and(a);
  }
  out.count = simd::reduce_count(less);
  out.first = simd::find_first_set(less);
  out.all = simd::all_of(less);
  out.any = simd::any_of(less);
  out.none = simd::none_of(less);
}

/// Integer lanes wrap. Floating reductions combine adjacent pairs, as reduce() documents.
template <class T, int N>
VectorOutput<T, N> vector_reference(const VectorInput<T, N>& in) noexcept {
  VectorOutput<T, N> out;
  const auto wrap = [](std::uint64_t value) { return static_cast<T>(value); };
  std::array<bool, static_cast<std::size_t>(N)> less{};
  for (std::size_t i = 0; i < static_cast<std::size_t>(N); ++i) {
    const T x = in.a[i], y = in.b[i];
    less[i] = x < y;
    out.selected[i] = less[i] ? x : y;
    const std::array<bool, 10> tests{x == y,          x != y,          x<y, x <= y, x> y,   x >= y,
                                     x < y && x == y, x < y || x == y, (x < y) != (x == y), !(x < y)};
    for (std::size_t test = 0; test < tests.size(); ++test) out.masks[test] |= static_cast<std::uint64_t>(tests[test]) << i;
    if constexpr (std::integral<T>) {
      const auto wide_x = static_cast<std::uint64_t>(x), wide_y = static_cast<std::uint64_t>(y);
      out.sum[i] = wrap(wide_x + wide_y);
      out.difference[i] = wrap(wide_x - wide_y);
      out.product[i] = wrap(wide_x * wide_y);
      out.conjunction[i] = wrap(wide_x & wide_y);
      out.disjunction[i] = wrap(wide_x | wide_y);
      out.exclusive[i] = wrap(wide_x ^ wide_y);
      out.inverted[i] = wrap(~wide_x);
    } else {
      out.sum[i] = x + y;
      out.difference[i] = x - y;
      out.product[i] = x * y;
    }
  }
  if constexpr (std::integral<T>) {
    std::uint64_t total = 0, any_bits = 0, all_bits = ~std::uint64_t{0};
    out.least = out.greatest = in.a[0];
    for (const T lane : in.a) {
      total += static_cast<std::uint64_t>(lane);
      any_bits |= static_cast<std::uint64_t>(lane);
      all_bits &= static_cast<std::uint64_t>(lane);
      if (lane < out.least) out.least = lane;
      if (lane > out.greatest) out.greatest = lane;
    }
    out.total = wrap(total);
    out.any_bits = wrap(any_bits);
    out.all_bits = wrap(all_bits);
  } else {
    auto total = in.a, least = in.a, greatest = in.a;
    for (auto width = static_cast<std::size_t>(N); width > 1; width /= 2)
      for (std::size_t i = 0; i < width / 2; ++i) {
        total[i] = total[2 * i] + total[2 * i + 1];
        least[i] = least[2 * i + 1] < least[2 * i] ? least[2 * i + 1] : least[2 * i];
        greatest[i] = greatest[2 * i] < greatest[2 * i + 1] ? greatest[2 * i + 1] : greatest[2 * i];
      }
    out.total = total[0];
    out.least = least[0];
    out.greatest = greatest[0];
  }
  for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(N); ++i) {
    if (!less[i]) continue;
    ++out.count;
    if (!out.first) out.first = i;
  }
  out.all = out.count == static_cast<std::uint32_t>(N);
  out.any = out.count != 0;
  out.none = out.count == 0;
  return out;
}

/// The sign and payload of a NaN result depend on operand order, which the interface does not promise.
template <class T>
bool same_lane(T x, T y) noexcept {
  if constexpr (std::floating_point<T>)
    if (x != x && y != y) return true;
  return std::memcmp(&x, &y, sizeof(T)) == 0;
}
template <class T, std::size_t N>
bool same_lanes(const std::array<T, N>& x, const std::array<T, N>& y) noexcept {
  for (std::size_t i = 0; i < N; ++i)
    if (!same_lane(x[i], y[i])) return false;
  return true;
}

template <class T, int N>
void compare_vectors(const VectorInput<T, N>& in, const VectorOutput<T, N>& x, const VectorOutput<T, N>& y,
                     Report& report) noexcept {
  std::uint64_t a = 0, b = 0;
  std::memcpy(&a, in.a.data(), sizeof(a));
  std::memcpy(&b, in.b.data(), sizeof(b));
  report.expect(same_lanes(x.sum, y.sum) && same_lanes(x.difference, y.difference) && same_lanes(x.product, y.product),
                "vec arithmetic", a, b);
  report.expect(same_lanes(x.conjunction, y.conjunction) && same_lanes(x.disjunction, y.disjunction) &&
                    same_lanes(x.exclusive, y.exclusive) && same_lanes(x.inverted, y.inverted),
                "vec bit operations", a, b);
  report.expect(same_lanes(x.selected, y.selected), "vec select", a, b);
  report.expect(x.masks == y.masks, "mask to_bitmask", a, b);
  report.expect(same_lane(x.total, y.total), "vec reduce", a, b);
  report.expect(same_lane(x.least, y.least) && same_lane(x.greatest, y.greatest), "vec reduce_min and reduce_max", a, b);
  report.expect(same_lane(x.any_bits, y.any_bits) && same_lane(x.all_bits, y.all_bits), "vec reduce_or and reduce_and", a, b);
  report.expect(x.count == y.count && x.first == y.first && x.all == y.all && x.any == y.any && x.none == y.none,
                "mask queries", a, b);
}

template <class T, int N>
struct VectorBody {
  using In = VectorInput<T, N>;
  using Out = VectorOutput<T, N>;
  [[gnu::always_inline]] void operator()(arch::Scalar, const In* in, const Out* expected, Report* report) const noexcept {
    Out actual;
    vector_ops(*in, actual);
    compare_vectors(*in, actual, *expected, *report);
  }
  template <V3Token Token>
  [[gnu::target("arch=x86-64-v3"), gnu::always_inline]] void operator()(Token, const In* in, const Out* expected,
                                                                        Report* report) const noexcept {
    Out actual;
    vector_ops(*in, actual);
    compare_vectors(*in, actual, *expected, *report);
  }
  [[gnu::target("arch=x86-64-v4"), gnu::always_inline]] void operator()(arch::X86V4, const In* in, const Out* expected,
                                                                        Report* report) const noexcept {
    Out actual;
    vector_ops(*in, actual);
    compare_vectors(*in, actual, *expected, *report);
  }
};

using VectorBytes = std::array<std::uint64_t, 8>;

template <class T, int N, class Runner>
void check_shape(Report& report, Runner runner, const VectorBytes& a, const VectorBytes& b) noexcept {
  VectorInput<T, N> in;
  std::memcpy(in.a.data(), a.data(), sizeof(in.a));
  std::memcpy(in.b.data(), b.data(), sizeof(in.b));
  const auto expected = vector_reference(in);
  runner.template run<VectorBody<T, N>{}, const VectorInput<T, N>*, const VectorOutput<T, N>*, Report*>(&in, &expected,
                                                                                                        &report);
}

template <class... T, class Runner>
void check_shapes(Report& report, Runner runner, const VectorBytes& a, const VectorBytes& b) noexcept {
  (check_shape<T, static_cast<int>(16 / sizeof(T))>(report, runner, a, b), ...);
  (check_shape<T, static_cast<int>(32 / sizeof(T))>(report, runner, a, b), ...);
  (check_shape<T, static_cast<int>(64 / sizeof(T))>(report, runner, a, b), ...);
}

/// Every element type in every supported width.
template <class Runner>
void check_vectors(Report& report, Runner runner, const VectorBytes& a, const VectorBytes& b) noexcept {
  check_shapes<std::int8_t, std::uint8_t, std::int16_t, std::uint16_t, std::int32_t, std::uint32_t, std::int64_t, std::uint64_t,
               float, double>(report, runner, a, b);
}

/// Infinities, NaN, signed zeros, subnormals and the integer limits, in rotating lanes.
template <class Runner>
void check_vector_edges(Report& report, Runner runner) noexcept {
  constexpr VectorBytes kSpecial{0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000, 0x8000000000000000,
                                 0x7f800000ff800000, 0x7fc0000080000000, 0x7fff7fff80008000, 0x0000000000000001};
  for (std::size_t shift = 0; shift < kSpecial.size(); ++shift)
    for (std::size_t offset = 0; offset < kSpecial.size(); ++offset) {
      VectorBytes a{}, b{};
      for (std::size_t lane = 0; lane < a.size(); ++lane) {
        a[lane] = kSpecial[(lane + shift) % kSpecial.size()];
        b[lane] = kSpecial[(lane + offset) % kSpecial.size()];
      }
      check_vectors(report, runner, a, b);
    }
  check_vectors(report, runner, {}, {});
}

template <class Runner>
void check_random_vectors(Report& report, Runner runner, SplitMix64& random) noexcept {
  VectorBytes a{}, b{};
  // Shared words make equal lanes common. Independent lanes would almost never be equal.
  const auto shared = random.next();
  for (std::size_t word = 0; word < a.size(); ++word) {
    a[word] = random.next();
    b[word] = ((shared >> word) & 1U) != 0 ? a[word] : random.next();
  }
  check_vectors(report, runner, a, b);
}
}  // namespace qualification
