/** @file @brief Fixed-width GNU-vector SIMD with one representation in constant and runtime evaluation. */
#pragma once

#if defined(__x86_64__)
#include <immintrin.h>
#elif defined(__aarch64__)
#include <arm_neon.h>
#endif
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>

namespace uarch::simd {
/** @brief Exactly fixed-width integer lanes and IEEE-sized float/double lanes. */
template <class T>
concept SimdElement =
    std::same_as<T, std::int8_t> || std::same_as<T, std::uint8_t> || std::same_as<T, std::int16_t> ||
    std::same_as<T, std::uint16_t> || std::same_as<T, std::int32_t> || std::same_as<T, std::uint32_t> ||
    std::same_as<T, std::int64_t> || std::same_as<T, std::uint64_t> || std::same_as<T, float> || std::same_as<T, double>;
namespace detail {
template <class T, int N>
concept ValidLanes = SimdElement<T> && N > 0 && std::has_single_bit(static_cast<unsigned>(N)) &&
                     sizeof(T) * static_cast<std::size_t>(N) >= 16 && sizeof(T) * static_cast<std::size_t>(N) <= 64;
/** @brief A nested typedef preserves dependent vector_size on GCC as well as Clang. */
template <SimdElement T, int N>
  requires ValidLanes<T, N>
struct storage {
  using signed_int_t = std::conditional_t<
      sizeof(T) == 1, std::int8_t,
      std::conditional_t<sizeof(T) == 2, std::int16_t, std::conditional_t<sizeof(T) == 4, std::int32_t, std::int64_t>>>;
  typedef T value_vector_type __attribute__((vector_size(sizeof(T) * static_cast<std::size_t>(N))));
  typedef signed_int_t mask_vector_type __attribute__((vector_size(sizeof(T) * static_cast<std::size_t>(N))));
};
template <SimdElement T>
constexpr T Add(T a, T b) noexcept {
  if constexpr (std::integral<T>) {
    using U = std::make_unsigned_t<T>;
    return std::bit_cast<T>(static_cast<U>(static_cast<std::uint64_t>(static_cast<U>(a)) + static_cast<U>(b)));
  } else
    return a + b;
}
template <SimdElement T>
struct AddOp {
  static constexpr T operator()(T a, T b) noexcept { return Add(a, b); }
};
}  // namespace detail

template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
class vec;
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
class mask;
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr vec<T, N> select(mask<T, N> m, vec<T, N> yes, vec<T, N> no) noexcept;

/** @brief Canonical all-one/zero signed mask lanes, with boolean accessors.
 * Wrappers wider than 16 bytes have target-dependent vector calling conventions (-Wpsabi).
 * Across differing raw TU/target ISA flags, use arch::run/dispatch_kernel or references/spans.
 */
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
class mask {
  using S = detail::storage<T, N>;
  typename S::mask_vector_type raw_{};
  friend class vec<T, N>;
  friend constexpr vec<T, N> select<T, N>(mask, vec<T, N>, vec<T, N>) noexcept;

 public:
  using lane_type = typename S::signed_int_t;
  static constexpr int size() noexcept { return N; }
  constexpr mask() noexcept = default;
  [[gnu::always_inline]] constexpr explicit mask(bool value) noexcept {
    std::array<lane_type, static_cast<std::size_t>(N)> lanes{};
    for (auto& lane : lanes) lane = value ? static_cast<lane_type>(-1) : 0;
    if consteval {
      raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      __builtin_memcpy(&raw_, lanes.data(), sizeof(raw_));
    }
  }
  [[gnu::always_inline]] constexpr bool operator[](int i) const noexcept {
    if (i < 0 || i >= N) std::abort();
    return unchecked_get(i);
  }
  template <int I>
  [[nodiscard, gnu::always_inline]] constexpr bool get() const noexcept {
    static_assert(0 <= I && I < N);
    return unchecked_get(I);
  }
  [[nodiscard, gnu::always_inline]] constexpr bool unchecked_get(int i) const noexcept {
    if consteval {
      return std::bit_cast<std::array<lane_type, static_cast<std::size_t>(N)>>(raw_)[static_cast<std::size_t>(i)] != 0;
    } else {
      return raw_[i] != 0;
    }
  }
  /// Bit i represents lane i, with all unused high bits clear.
  [[nodiscard, gnu::always_inline]] constexpr std::uint64_t to_bitmask() const noexcept {
    if consteval {
      std::uint64_t bits = 0;
      for (int i = 0; i < N; ++i) bits |= static_cast<std::uint64_t>(unchecked_get(i)) << i;
      return bits;
    } else {
#if defined(__AVX512BW__) && defined(__AVX512DQ__)
      if constexpr (sizeof(raw_) == 64) {
        __m512i part;
        __builtin_memcpy(&part, &raw_, 64);
        if constexpr (sizeof(T) == 1) return _mm512_movepi8_mask(part);
        if constexpr (sizeof(T) == 2) return _mm512_movepi16_mask(part);
        if constexpr (sizeof(T) == 4) return _mm512_movepi32_mask(part);
        return _mm512_movepi64_mask(part);
      }
#endif
#if defined(__AVX2__)
      if constexpr (sizeof(raw_) >= 32 && sizeof(T) != 2) {
        if constexpr (sizeof(raw_) == 32)
          return wide_bits<0>();
        else
          return wide_bits<0>() | (wide_bits<1>() << (32 / sizeof(T)));
      }
#endif
      // Canonical lanes let each native group contribute exactly one sign bit per lane.
      return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return ((group_bits<I>() << (I * 16 / sizeof(T))) | ...);
      }(std::make_index_sequence<sizeof(raw_) / 16>{});
    }
  }

 private:
#if defined(__AVX2__)
  template <std::size_t I>
  [[gnu::always_inline]] std::uint64_t wide_bits() const noexcept {
    __m256i part;
    __builtin_memcpy(&part, reinterpret_cast<const std::byte*>(&raw_) + I * 32, 32);
    if constexpr (sizeof(T) == 1) return static_cast<unsigned>(_mm256_movemask_epi8(part));
    if constexpr (sizeof(T) == 4) return static_cast<unsigned>(_mm256_movemask_ps(_mm256_castsi256_ps(part)));
    return static_cast<unsigned>(_mm256_movemask_pd(_mm256_castsi256_pd(part)));
  }
#endif
  template <std::size_t I>
  [[gnu::always_inline]] std::uint64_t group_bits() const noexcept {
#if defined(__x86_64__)
    __m128i part;
    __builtin_memcpy(&part, reinterpret_cast<const std::byte*>(&raw_) + I * 16, 16);
    if constexpr (sizeof(T) == 1) return static_cast<unsigned>(_mm_movemask_epi8(part));
    if constexpr (sizeof(T) == 2) return static_cast<unsigned>(_mm_movemask_epi8(_mm_packs_epi16(part, _mm_setzero_si128())));
    if constexpr (sizeof(T) == 4) return static_cast<unsigned>(_mm_movemask_ps(_mm_castsi128_ps(part)));
    return static_cast<unsigned>(_mm_movemask_pd(_mm_castsi128_pd(part)));
#elif defined(__aarch64__)
    constexpr uint8x8_t weights{1, 2, 4, 8, 16, 32, 64, 128};
    uint8x16_t part;
    __builtin_memcpy(&part, reinterpret_cast<const std::byte*>(&raw_) + I * 16, 16);
    if constexpr (sizeof(T) == 1)
      return vaddv_u8(vand_u8(vget_low_u8(part), weights)) |
             (static_cast<unsigned>(vaddv_u8(vand_u8(vget_high_u8(part), weights))) << 8);
    auto bytes = vmovn_u16(vreinterpretq_u16_u8(part));
    if constexpr (sizeof(T) >= 4) bytes = vuzp1_u8(bytes, vdup_n_u8(0));
    if constexpr (sizeof(T) == 8) bytes = vuzp1_u8(bytes, vdup_n_u8(0));
    return vaddv_u8(vand_u8(bytes, weights));
#endif
  }

 public:
  [[gnu::always_inline]] friend constexpr mask operator&(const mask& a, const mask& b) noexcept {
    mask result;
    if consteval {
      auto lanes = std::bit_cast<std::array<lane_type, static_cast<std::size_t>(N)>>(a.raw_);
      auto other = std::bit_cast<std::array<lane_type, static_cast<std::size_t>(N)>>(b.raw_);
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] =
            static_cast<lane_type>(lanes[static_cast<std::size_t>(i)] & other[static_cast<std::size_t>(i)]);
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = a.raw_ & b.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr mask operator|(const mask& a, const mask& b) noexcept {
    mask result;
    if consteval {
      auto lanes = std::bit_cast<std::array<lane_type, static_cast<std::size_t>(N)>>(a.raw_);
      auto other = std::bit_cast<std::array<lane_type, static_cast<std::size_t>(N)>>(b.raw_);
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] =
            static_cast<lane_type>(lanes[static_cast<std::size_t>(i)] | other[static_cast<std::size_t>(i)]);
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = a.raw_ | b.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr mask operator^(const mask& a, const mask& b) noexcept {
    mask result;
    if consteval {
      auto lanes = std::bit_cast<std::array<lane_type, static_cast<std::size_t>(N)>>(a.raw_);
      auto other = std::bit_cast<std::array<lane_type, static_cast<std::size_t>(N)>>(b.raw_);
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] =
            static_cast<lane_type>(lanes[static_cast<std::size_t>(i)] ^ other[static_cast<std::size_t>(i)]);
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = a.raw_ ^ b.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr mask operator~(const mask& input) noexcept {
    mask result;
    if consteval {
      auto lanes = std::bit_cast<std::array<lane_type, static_cast<std::size_t>(N)>>(input.raw_);
      for (auto& lane : lanes) lane = static_cast<lane_type>(~lane);
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = ~input.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr mask operator!(const mask& input) noexcept { return ~input; }
};

/** @brief Fixed lane count independent of translation-unit ISA flags.
 * Wrappers wider than 16 bytes have target-dependent vector calling conventions (-Wpsabi).
 * Raw by-value cross-TU calls compiled with different -m flags are not ABI-compatible; cross target
 * boundaries through arch::run/dispatch_kernel or references/spans.
 */
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
class vec {
  using S = detail::storage<T, N>;
  typename S::value_vector_type raw_{};
  friend constexpr vec select<T, N>(mask<T, N>, vec, vec) noexcept;

 public:
  using value_type = T;
  using mask_type = mask<T, N>;
  static constexpr int size() noexcept { return N; }
  constexpr vec() noexcept = default;
  [[gnu::always_inline]] constexpr explicit vec(T value) noexcept {
    std::array<T, static_cast<std::size_t>(N)> lanes{};
    for (auto& lane : lanes) lane = value;
    *this = from_array(lanes);
  }
  [[nodiscard, gnu::always_inline]] static constexpr vec from_array(
      const std::array<T, static_cast<std::size_t>(N)>& lanes) noexcept {
    vec result;
    if consteval {
      result.raw_ = std::bit_cast<typename S::value_vector_type>(lanes);
    } else {
      __builtin_memcpy(&result.raw_, lanes.data(), sizeof(result.raw_));
    }
    return result;
  }
  [[nodiscard, gnu::always_inline]] constexpr std::array<T, static_cast<std::size_t>(N)> to_array() const noexcept {
    if consteval {
      return std::bit_cast<std::array<T, static_cast<std::size_t>(N)>>(raw_);
    } else {
      std::array<T, static_cast<std::size_t>(N)> result{};
      __builtin_memcpy(result.data(), &raw_, sizeof(raw_));
      return result;
    }
  }
  [[nodiscard, gnu::always_inline]] constexpr T operator[](int i) const noexcept {
    if (i < 0 || i >= N) std::abort();
    return unchecked_get(i);
  }
  template <int I>
  [[nodiscard, gnu::always_inline]] constexpr T get() const noexcept {
    static_assert(0 <= I && I < N);
    return unchecked_get(I);
  }
  [[nodiscard, gnu::always_inline]] constexpr T unchecked_get(int i) const noexcept {
    if consteval {
      return to_array()[static_cast<std::size_t>(i)];
    } else {
      return raw_[i];
    }
  }
  [[gnu::always_inline]] friend constexpr vec operator+(const vec& a, const vec& b) noexcept {
    vec result;
    if consteval {
      auto lanes = a.to_array();
      auto other = b.to_array();
      for (int i = 0; i < N; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if constexpr (std::integral<T>) {
          using U = std::make_unsigned_t<T>;
          lanes[index] = std::bit_cast<T>(
              static_cast<U>(static_cast<std::uint64_t>(static_cast<U>(lanes[index])) + static_cast<U>(other[index])));
        } else {
          lanes[index] = lanes[index] + other[index];
        }
      }
      result = from_array(lanes);
    } else {
      if constexpr (std::integral<T>) {
        using U = std::make_unsigned_t<T>;
        using UV = typename detail::storage<U, N>::value_vector_type;
        UV left, right, output;
        __builtin_memcpy(&left, &a.raw_, sizeof(left));
        __builtin_memcpy(&right, &b.raw_, sizeof(right));
        output = left + right;
        __builtin_memcpy(&result.raw_, &output, sizeof(output));
      } else {
        result.raw_ = a.raw_ + b.raw_;
      }
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr vec operator+(const vec& a, T b) noexcept { return a + vec{b}; }
  [[gnu::always_inline]] friend constexpr vec operator+(T a, const vec& b) noexcept { return vec{a} + b; }
  [[gnu::always_inline]] friend constexpr vec operator-(const vec& a, const vec& b) noexcept {
    vec result;
    if consteval {
      auto lanes = a.to_array();
      auto other = b.to_array();
      for (int i = 0; i < N; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if constexpr (std::integral<T>) {
          using U = std::make_unsigned_t<T>;
          lanes[index] = std::bit_cast<T>(
              static_cast<U>(static_cast<std::uint64_t>(static_cast<U>(lanes[index])) - static_cast<U>(other[index])));
        } else {
          lanes[index] = lanes[index] - other[index];
        }
      }
      result = from_array(lanes);
    } else {
      if constexpr (std::integral<T>) {
        using U = std::make_unsigned_t<T>;
        using UV = typename detail::storage<U, N>::value_vector_type;
        UV left, right, output;
        __builtin_memcpy(&left, &a.raw_, sizeof(left));
        __builtin_memcpy(&right, &b.raw_, sizeof(right));
        output = left - right;
        __builtin_memcpy(&result.raw_, &output, sizeof(output));
      } else {
        result.raw_ = a.raw_ - b.raw_;
      }
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr vec operator-(const vec& a, T b) noexcept { return a - vec{b}; }
  [[gnu::always_inline]] friend constexpr vec operator-(T a, const vec& b) noexcept { return vec{a} - b; }
  [[gnu::always_inline]] friend constexpr vec operator*(const vec& a, const vec& b) noexcept {
    vec result;
    if consteval {
      auto lanes = a.to_array();
      auto other = b.to_array();
      for (int i = 0; i < N; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if constexpr (std::integral<T>) {
          using U = std::make_unsigned_t<T>;
          lanes[index] = std::bit_cast<T>(
              static_cast<U>(static_cast<std::uint64_t>(static_cast<U>(lanes[index])) * static_cast<U>(other[index])));
        } else {
          lanes[index] = lanes[index] * other[index];
        }
      }
      result = from_array(lanes);
    } else {
      if constexpr (std::integral<T>) {
        using U = std::make_unsigned_t<T>;
        using UV = typename detail::storage<U, N>::value_vector_type;
        UV left, right, output;
        __builtin_memcpy(&left, &a.raw_, sizeof(left));
        __builtin_memcpy(&right, &b.raw_, sizeof(right));
        output = left * right;
        __builtin_memcpy(&result.raw_, &output, sizeof(output));
      } else {
        result.raw_ = a.raw_ * b.raw_;
      }
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr vec operator*(const vec& a, T b) noexcept { return a * vec{b}; }
  [[gnu::always_inline]] friend constexpr vec operator*(T a, const vec& b) noexcept { return vec{a} * b; }
  [[gnu::always_inline]] friend constexpr vec operator&(const vec& a, const vec& b) noexcept
    requires std::integral<T>
  {
    vec result;
    if consteval {
      auto lanes = a.to_array();
      auto other = b.to_array();
      for (int i = 0; i < N; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if constexpr (std::integral<T>) {
          using U = std::make_unsigned_t<T>;
          lanes[index] = std::bit_cast<T>(
              static_cast<U>(static_cast<std::uint64_t>(static_cast<U>(lanes[index])) & static_cast<U>(other[index])));
        }
      }
      result = from_array(lanes);
    } else {
      result.raw_ = a.raw_ & b.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr vec operator&(const vec& a, T b) noexcept
    requires std::integral<T>
  {
    return a & vec{b};
  }
  [[gnu::always_inline]] friend constexpr vec operator&(T a, const vec& b) noexcept
    requires std::integral<T>
  {
    return vec{a} & b;
  }
  [[gnu::always_inline]] friend constexpr vec operator|(const vec& a, const vec& b) noexcept
    requires std::integral<T>
  {
    vec result;
    if consteval {
      auto lanes = a.to_array();
      auto other = b.to_array();
      for (int i = 0; i < N; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if constexpr (std::integral<T>) {
          using U = std::make_unsigned_t<T>;
          lanes[index] = std::bit_cast<T>(
              static_cast<U>(static_cast<std::uint64_t>(static_cast<U>(lanes[index])) | static_cast<U>(other[index])));
        }
      }
      result = from_array(lanes);
    } else {
      result.raw_ = a.raw_ | b.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr vec operator|(const vec& a, T b) noexcept
    requires std::integral<T>
  {
    return a | vec{b};
  }
  [[gnu::always_inline]] friend constexpr vec operator|(T a, const vec& b) noexcept
    requires std::integral<T>
  {
    return vec{a} | b;
  }
  [[gnu::always_inline]] friend constexpr vec operator^(const vec& a, const vec& b) noexcept
    requires std::integral<T>
  {
    vec result;
    if consteval {
      auto lanes = a.to_array();
      auto other = b.to_array();
      for (int i = 0; i < N; ++i) {
        const auto index = static_cast<std::size_t>(i);
        if constexpr (std::integral<T>) {
          using U = std::make_unsigned_t<T>;
          lanes[index] = std::bit_cast<T>(
              static_cast<U>(static_cast<std::uint64_t>(static_cast<U>(lanes[index])) ^ static_cast<U>(other[index])));
        }
      }
      result = from_array(lanes);
    } else {
      result.raw_ = a.raw_ ^ b.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] friend constexpr vec operator^(const vec& a, T b) noexcept
    requires std::integral<T>
  {
    return a ^ vec{b};
  }
  [[gnu::always_inline]] friend constexpr vec operator^(T a, const vec& b) noexcept
    requires std::integral<T>
  {
    return vec{a} ^ b;
  }
  [[gnu::always_inline]] friend constexpr vec operator~(const vec& a) noexcept
    requires std::integral<T>
  {
    vec result;
    if consteval {
      auto lanes = a.to_array();
      for (auto& lane : lanes) lane = static_cast<T>(~lane);
      result = from_array(lanes);
    } else {
      result.raw_ = ~a.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] constexpr mask_type operator==(const vec& other) const noexcept {
    mask_type result;
    if consteval {
      std::array<typename S::signed_int_t, static_cast<std::size_t>(N)> lanes{};
      auto left = to_array();
      auto right = other.to_array();
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] = left[static_cast<std::size_t>(i)] == right[static_cast<std::size_t>(i)]
                                                 ? static_cast<typename S::signed_int_t>(-1)
                                                 : 0;
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = raw_ == other.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] constexpr mask_type operator==(T other) const noexcept { return *this == vec{other}; }
  [[gnu::always_inline]] friend constexpr mask_type operator==(T a, const vec& b) noexcept { return vec{a} == b; }
  [[gnu::always_inline]] constexpr mask_type operator!=(const vec& other) const noexcept {
    mask_type result;
    if consteval {
      std::array<typename S::signed_int_t, static_cast<std::size_t>(N)> lanes{};
      auto left = to_array();
      auto right = other.to_array();
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] = left[static_cast<std::size_t>(i)] != right[static_cast<std::size_t>(i)]
                                                 ? static_cast<typename S::signed_int_t>(-1)
                                                 : 0;
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = raw_ != other.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] constexpr mask_type operator!=(T other) const noexcept { return *this != vec{other}; }
  [[gnu::always_inline]] friend constexpr mask_type operator!=(T a, const vec& b) noexcept { return vec{a} != b; }
  [[gnu::always_inline]] constexpr mask_type operator<(const vec& other) const noexcept {
    mask_type result;
    if consteval {
      std::array<typename S::signed_int_t, static_cast<std::size_t>(N)> lanes{};
      auto left = to_array();
      auto right = other.to_array();
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] = left[static_cast<std::size_t>(i)] < right[static_cast<std::size_t>(i)]
                                                 ? static_cast<typename S::signed_int_t>(-1)
                                                 : 0;
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = raw_ < other.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] constexpr mask_type operator<(T other) const noexcept { return *this < vec{other}; }
  [[gnu::always_inline]] friend constexpr mask_type operator<(T a, const vec& b) noexcept { return vec{a} < b; }
  [[gnu::always_inline]] constexpr mask_type operator<=(const vec& other) const noexcept {
    mask_type result;
    if consteval {
      std::array<typename S::signed_int_t, static_cast<std::size_t>(N)> lanes{};
      auto left = to_array();
      auto right = other.to_array();
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] = left[static_cast<std::size_t>(i)] <= right[static_cast<std::size_t>(i)]
                                                 ? static_cast<typename S::signed_int_t>(-1)
                                                 : 0;
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = raw_ <= other.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] constexpr mask_type operator<=(T other) const noexcept { return *this <= vec{other}; }
  [[gnu::always_inline]] friend constexpr mask_type operator<=(T a, const vec& b) noexcept { return vec{a} <= b; }
  [[gnu::always_inline]] constexpr mask_type operator>(const vec& other) const noexcept {
    mask_type result;
    if consteval {
      std::array<typename S::signed_int_t, static_cast<std::size_t>(N)> lanes{};
      auto left = to_array();
      auto right = other.to_array();
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] = left[static_cast<std::size_t>(i)] > right[static_cast<std::size_t>(i)]
                                                 ? static_cast<typename S::signed_int_t>(-1)
                                                 : 0;
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = raw_ > other.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] constexpr mask_type operator>(T other) const noexcept { return *this > vec{other}; }
  [[gnu::always_inline]] friend constexpr mask_type operator>(T a, const vec& b) noexcept { return vec{a} > b; }
  [[gnu::always_inline]] constexpr mask_type operator>=(const vec& other) const noexcept {
    mask_type result;
    if consteval {
      std::array<typename S::signed_int_t, static_cast<std::size_t>(N)> lanes{};
      auto left = to_array();
      auto right = other.to_array();
      for (int i = 0; i < N; ++i)
        lanes[static_cast<std::size_t>(i)] = left[static_cast<std::size_t>(i)] >= right[static_cast<std::size_t>(i)]
                                                 ? static_cast<typename S::signed_int_t>(-1)
                                                 : 0;
      result.raw_ = std::bit_cast<typename S::mask_vector_type>(lanes);
    } else {
      result.raw_ = raw_ >= other.raw_;
    }
    return result;
  }
  [[gnu::always_inline]] constexpr mask_type operator>=(T other) const noexcept { return *this >= vec{other}; }
  [[gnu::always_inline]] friend constexpr mask_type operator>=(T a, const vec& b) noexcept { return vec{a} >= b; }
};

/** @brief Load N initialized readable elements; no additional pointer alignment requirement. */
template <class V>
[[nodiscard, gnu::always_inline]] constexpr V unchecked_load(const typename V::value_type* pointer) noexcept {
  std::array<typename V::value_type, static_cast<std::size_t>(V::size())> lanes{};
  if consteval {
    for (int i = 0; i < V::size(); ++i) lanes[static_cast<std::size_t>(i)] = pointer[i];
  } else {
    __builtin_memcpy(lanes.data(), pointer, sizeof(lanes));
  }
  return V::from_array(lanes);
}
template <class V>
[[nodiscard, gnu::always_inline]] constexpr V unchecked_load(
    std::span<const typename V::value_type, static_cast<std::size_t>(V::size())> source) noexcept {
  return unchecked_load<V>(source.data());
}
/** @brief Select entire lanes; the mask never aliases the lane representation. */
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr vec<T, N> select(mask<T, N> m, vec<T, N> yes, vec<T, N> no) noexcept {
  vec<T, N> result;
  if consteval {
    auto a = yes.to_array();
    auto b = no.to_array();
    for (int i = 0; i < N; ++i)
      if (!m[i]) a[static_cast<std::size_t>(i)] = b[static_cast<std::size_t>(i)];
    result = vec<T, N>::from_array(a);
  } else {
    result.raw_ = m.raw_ ? yes.raw_ : no.raw_;
  }
  return result;
}
template <SimdElement T, int N, class Op = detail::AddOp<T>>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr T reduce(vec<T, N> input, Op op = {}) noexcept;
namespace detail {
template <class T>
using BitOrOp = std::bit_or<T>;
template <class T>
using BitAndOp = std::bit_and<T>;
template <class T>
using BitXorOp = std::bit_xor<T>;
template <class T>
struct MinOp {
  static constexpr T operator()(T a, T b) noexcept { return b < a ? b : a; }
};
template <class T>
struct MaxOp {
  static constexpr T operator()(T a, T b) noexcept { return a < b ? b : a; }
};
template <class T, class Op, class Raw>
[[gnu::always_inline]] inline void FoldPair(const Raw& a, const Raw& b, Raw& folded) noexcept {
  if constexpr (std::same_as<Op, AddOp<T>>)
    folded = a + b;
  else if constexpr (std::same_as<Op, MinOp<T>>)
    folded = b < a ? b : a;
  else if constexpr (std::same_as<Op, MaxOp<T>>)
    folded = a < b ? b : a;
  else if constexpr (std::same_as<Op, BitOrOp<T>>)
    folded = a | b;
  else if constexpr (std::same_as<Op, BitAndOp<T>>)
    folded = a & b;
  else
    folded = a ^ b;
}
template <class T, class Op, class Raw, std::size_t... I>
[[gnu::always_inline]] inline T FoldHalves(const Raw& raw, std::index_sequence<I...>) noexcept {
  constexpr auto half = sizeof...(I);
  if constexpr (half == 1) {
    // A one-lane shuffle scalarizes both inputs before the final addition.
    Raw swapped;
    if constexpr (sizeof(T) == 8 && std::integral<T>) {
      // Swap the same two lanes as word pairs so GCC uses the integer shuffle ports.
      using Words = typename storage<std::uint32_t, 4>::value_vector_type;
      const auto words = std::bit_cast<Words>(raw);
      swapped = std::bit_cast<Raw>(__builtin_shufflevector(words, words, 2, 3, 0, 1));
    } else {
      swapped = __builtin_shufflevector(raw, raw, 1, 0);
    }
    Raw folded;
    FoldPair<T, Op>(raw, swapped, folded);
    return std::bit_cast<T>(folded[0]);
  } else {
    // Adjacent pairs preserve rounding, NaN selection and signed-zero ties.
    constexpr bool adjacent = std::floating_point<T>;
    const auto a = __builtin_shufflevector(raw, raw, static_cast<int>(adjacent ? 2 * I : I)...);
    const auto b = __builtin_shufflevector(raw, raw, static_cast<int>(adjacent ? 2 * I + 1 : I + half)...);
    std::remove_const_t<decltype(a)> folded;
    FoldPair<T, Op>(a, b, folded);
    return FoldHalves<T, Op>(folded, std::make_index_sequence<half / 2>{});
  }
}
}  // namespace detail
/** @brief Balanced pairwise reduction; signed integer default addition wraps modulo the lane width. */
template <SimdElement T, int N, class Op>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr T reduce(vec<T, N> input, Op op) noexcept {
  if !consteval {
    if constexpr (std::same_as<Op, detail::AddOp<T>> && std::integral<T>) {
      using Raw = typename detail::storage<std::make_unsigned_t<T>, N>::value_vector_type;
      Raw raw{};
      __builtin_memcpy(&raw, &input, sizeof(raw));
      return detail::FoldHalves<T, Op>(raw, std::make_index_sequence<N / 2>{});
    } else if constexpr (std::same_as<Op, detail::AddOp<T>> || std::same_as<Op, detail::MinOp<T>> ||
                         std::same_as<Op, detail::MaxOp<T>> || std::same_as<Op, detail::BitOrOp<T>> ||
                         std::same_as<Op, detail::BitAndOp<T>> || std::same_as<Op, detail::BitXorOp<T>>) {
      typename detail::storage<T, N>::value_vector_type raw{};
      __builtin_memcpy(&raw, &input, sizeof(raw));
      return detail::FoldHalves<T, Op>(raw, std::make_index_sequence<N / 2>{});
    }
  }
  auto lanes = input.to_array();
  for (int width = N; width > 1; width /= 2)
    for (int i = 0; i < width / 2; ++i)
      lanes[static_cast<std::size_t>(i)] =
          op(lanes[(static_cast<std::size_t>(i) * 2)], lanes[(static_cast<std::size_t>(i) * 2 + 1)]);
  return lanes[0];
}
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr T reduce_min(vec<T, N> input) noexcept {
  return reduce(input, detail::MinOp<T>{});
}
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr T reduce_max(vec<T, N> input) noexcept {
  return reduce(input, detail::MaxOp<T>{});
}
template <std::integral T, int N>
[[nodiscard, gnu::always_inline]] constexpr T reduce_or(vec<T, N> input) noexcept {
  return reduce(input, detail::BitOrOp<T>{});
}
template <std::integral T, int N>
[[nodiscard, gnu::always_inline]] constexpr T reduce_and(vec<T, N> input) noexcept {
  return reduce(input, detail::BitAndOp<T>{});
}
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr std::uint32_t reduce_count(const mask<T, N>& input) noexcept {
  return static_cast<std::uint32_t>(std::popcount(input.to_bitmask()));
}
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr bool all_of(const mask<T, N>& input) noexcept {
  return input.to_bitmask() == (UINT64_MAX >> (64 - N));
}
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr bool any_of(const mask<T, N>& input) noexcept {
  return input.to_bitmask() != 0;
}
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr bool none_of(const mask<T, N>& input) noexcept {
  return input.to_bitmask() == 0;
}
template <SimdElement T, int N>
  requires detail::ValidLanes<T, N>
[[nodiscard, gnu::always_inline]] constexpr std::optional<std::uint32_t> find_first_set(const mask<T, N>& input) noexcept {
  const auto lane_bits = input.to_bitmask();
  if (lane_bits == 0) return std::nullopt;
  return static_cast<std::uint32_t>(std::countr_zero(lane_bits));
}
/** @brief Token-selected width, with a 16-byte software lane group for scalar tokens. */
template <SimdElement T, class Arch>
using native_vec = vec<T, static_cast<int>((Arch::vector_bytes < 16 ? 16 : Arch::vector_bytes) / sizeof(T))>;
}  // namespace uarch::simd
