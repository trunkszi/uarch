#pragma once
#include <cstddef>
#include <cstdint>
namespace uarch::verify {
// Indexing SplitMix64 keeps every measurement prefix reproducible.
constexpr std::uint64_t probe_input(std::uint64_t i) noexcept {
  auto x = (i + 1) * 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

// Balance equality predicates without reducing entropy for arithmetic probes.
constexpr std::uint64_t gem5_input(std::size_t probe, std::uint64_t i) noexcept {
  const auto x = probe_input(i);
  if (probe == 0) return (x & ~15ULL) | 4 | ((x >> 32) & 1);
  if (probe == 1) return (x & (UINT64_MAX >> 4)) | ((4 | ((x >> 32) & 1)) << 60);
  if (probe == 8) return (x | 136);
  return x;
}
}  // namespace uarch::verify
