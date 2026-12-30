/** @file @brief CPUs that no host has to provide. The bit positions are literals and do not come from the library. */
#pragma once

#include <cstdint>
#include <cstring>
#include <string_view>
#include <uarch/detect/cpuid.hpp>

namespace qualification {
inline constexpr std::uint32_t kHypervisorBit = 1U << 31;

/// CPUID leaf 1 EAX for a family and a model, including the extended fields.
constexpr std::uint32_t signature_of(std::uint32_t family, std::uint32_t model) noexcept {
  const auto base = family < 15 ? family : 15U;
  return (family - base) << 20 | (model >> 4) << 16 | base << 8 | (model & 15U) << 4;
}

/// A CPU with every v3 and v4 feature, whose operating system enables all vector state.
inline uarch::detect::Snapshot synthetic_cpu(std::string_view vendor, std::uint32_t family, std::uint32_t model) noexcept {
  std::uint32_t name[3]{};
  if (vendor.size() == sizeof(name)) std::memcpy(name, vendor.data(), sizeof(name));
  uarch::detect::Snapshot cpu;
  // The vendor name is in EBX, EDX, ECX.
  cpu.basic = {16, name[0], name[2], name[1]};
  cpu.signature.eax = signature_of(family, model);
  // SSE3, SSSE3, FMA, CMPXCHG16B, SSE4.1, SSE4.2, MOVBE, POPCNT, XSAVE, OSXSAVE, AVX, F16C.
  for (const auto bit : {0, 9, 12, 13, 19, 20, 22, 23, 26, 27, 28, 29}) cpu.signature.ecx |= 1U << bit;
  // BMI1, AVX2, BMI2, AVX-512 F, DQ, CD, BW, VL.
  for (const auto bit : {3, 5, 8, 16, 17, 28, 30, 31}) cpu.structured.ebx |= 1U << bit;
  cpu.extended.eax = 0x80000007;
  // LAHF, LZCNT, PREFETCHW.
  for (const auto bit : {0, 5, 8}) cpu.extended_features.ecx |= 1U << bit;
  cpu.invariant.edx = 1U << 8;
  cpu.xcr0_value = 0xe6;
  return cpu;
}
}  // namespace qualification
