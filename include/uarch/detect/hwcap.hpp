/** @file @brief Linux AArch64 process capabilities do not establish CPU homogeneity. */
#pragma once
#include <cstdint>
#if defined(__linux__) && defined(__aarch64__)
#include <sys/auxv.h>
#endif
namespace uarch::detect::hwcap {
[[nodiscard]] constexpr bool neon_supported(std::uint64_t caps) noexcept { return (caps & (1ULL << 1)) != 0; }
[[nodiscard]] constexpr bool sve_supported(std::uint64_t caps) noexcept { return (caps & (1ULL << 22)) != 0; }
[[nodiscard]] constexpr bool sve2_supported(std::uint64_t caps, std::uint64_t caps2) noexcept {
  return sve_supported(caps) && (caps2 & (1ULL << 1)) != 0;
}
#if defined(__linux__) && defined(__aarch64__)
[[nodiscard]] inline bool neon_supported() noexcept { return neon_supported(::getauxval(AT_HWCAP)); }
[[nodiscard]] inline bool sve_supported() noexcept { return sve_supported(::getauxval(AT_HWCAP)); }
[[nodiscard]] inline bool sve2_supported() noexcept { return sve2_supported(::getauxval(AT_HWCAP), ::getauxval(AT_HWCAP2)); }
#endif
}  // namespace uarch::detect::hwcap
