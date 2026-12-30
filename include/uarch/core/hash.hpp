/** @file @brief Unsigned-byte FNV-1a hashing with constant-evaluated literals. */
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
namespace uarch::hash {
inline constexpr std::uint64_t kFnv1a64OffsetBasis = 0xcbf29ce484222325ULL;
inline constexpr std::uint64_t kFnv1a64Prime = 0x100000001b3ULL;

namespace detail {
[[nodiscard, gnu::always_inline]] inline std::uint64_t fnv1a64_word_le(std::uint64_t hash, std::uint64_t word) noexcept {
#if defined(__clang__)
// Unrolled byte extractions keep too many BMI control operands live on Zen.
#pragma clang loop unroll(disable)
#endif
  for (unsigned i = 0; i < 8; ++i) {
    hash ^= word & 0xffULL;
    hash *= kFnv1a64Prime;
    word >>= 8;
  }
  return hash;
}

template <class View>
[[nodiscard, gnu::always_inline]] constexpr std::uint64_t extend(std::uint64_t hash, View bytes) noexcept {
  std::size_t i = 0;
  if !consteval {
    if constexpr (std::endian::native == std::endian::little) {
      while (bytes.size() - i >= sizeof(std::uint64_t)) {
        std::uint64_t word;
        std::memcpy(&word, bytes.data() + i, sizeof(word));
        hash = fnv1a64_word_le(hash, word);
        i += sizeof(word);
      }
    }
  }
  for (; i < bytes.size(); ++i) {
    hash ^= static_cast<std::uint8_t>(bytes[i]);
    hash *= kFnv1a64Prime;
  }
  return hash;
}
}  // namespace detail

[[nodiscard, gnu::always_inline]] constexpr std::uint64_t fnv1a64_extend(std::uint64_t hash,
                                                                         std::span<const std::uint8_t> bytes) noexcept {
  return detail::extend(hash, bytes);
}
[[nodiscard, gnu::always_inline]] constexpr std::uint64_t fnv1a64(std::span<const std::uint8_t> bytes) noexcept {
  return fnv1a64_extend(kFnv1a64OffsetBasis, bytes);
}
[[nodiscard, gnu::always_inline]] constexpr std::uint64_t fnv1a64_extend(std::uint64_t hash,
                                                                         std::span<const std::byte> bytes) noexcept {
  return detail::extend(hash, bytes);
}
[[nodiscard, gnu::always_inline]] constexpr std::uint64_t fnv1a64(std::span<const std::byte> bytes) noexcept {
  return fnv1a64_extend(kFnv1a64OffsetBasis, bytes);
}
[[nodiscard, gnu::always_inline]] constexpr std::uint64_t fnv1a64_extend(std::uint64_t hash, std::string_view bytes) noexcept {
  return detail::extend(hash, bytes);
}
[[nodiscard, gnu::always_inline]] constexpr std::uint64_t fnv1a64(std::string_view bytes) noexcept {
  return fnv1a64_extend(kFnv1a64OffsetBasis, bytes);
}
template <std::size_t N>
  requires(N > 0)
[[nodiscard]] consteval std::uint64_t fnv1a64_literal(const char (&literal)[N]) noexcept {
  return fnv1a64(std::string_view{literal, N - 1});
}
}  // namespace uarch::hash
