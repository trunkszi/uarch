#include <cstdio>
#include <limits>
#include <uarch/detect/hwcap.hpp>
namespace caps = uarch::detect::hwcap;
static_assert(caps::neon_supported(2) && !caps::neon_supported(1));
static_assert(caps::sve_supported(1U << 22) && !caps::sve_supported(2));
static_assert(caps::sve2_supported(1U << 22, 2) && !caps::sve2_supported(0, 2) && !caps::sve2_supported(1U << 22, 1));
#include <uarch/arch/entry.hpp>
#include <uarch/detect/detect.hpp>

struct Check {
  [[gnu::always_inline]] bool operator()(uarch::arch::Scalar token, const std::int64_t* keys,
                                         const std::int64_t* values) const noexcept {
    for (auto value : std::array<std::uint64_t, 4>{0, 1, ~std::uint64_t{0}, 0x123456789abcdefULL})
      for (auto mask : std::array<std::uint64_t, 4>{0, 1ULL << 63, 0x5555555555555555ULL, ~std::uint64_t{0}})
        if (token.bit_scatter(token.bit_gather(value, mask), mask) != (value & mask)) return false;
    return token.masked_sum_lt_i64x4(std::span<const std::int64_t, 4>{keys, 4}, std::span<const std::int64_t, 4>{values, 4},
                                     0) == std::numeric_limits<std::int64_t>::min() &&
           token.find_first_ge_i64x4(std::span<const std::int64_t, 4>{keys, 4}, 0) == 2;
  }
#if defined(__x86_64__)
  [[gnu::target("avx,avx2,bmi,bmi2,f16c,fma,lzcnt,movbe,popcnt,sse3,ssse3,sse4.1,sse4.2"),
    gnu::always_inline]] bool operator()(uarch::arch::X86V3 token, const std::int64_t* keys,
                                         const std::int64_t* values) const noexcept {
    for (auto value : std::array<std::uint64_t, 4>{0, 1, ~std::uint64_t{0}, 0x123456789abcdefULL})
      for (auto mask : std::array<std::uint64_t, 4>{0, 1ULL << 63, 0x5555555555555555ULL, ~std::uint64_t{0}})
        if (token.bit_scatter(token.bit_gather(value, mask), mask) != (value & mask)) return false;
    return token.masked_sum_lt_i64x4(std::span<const std::int64_t, 4>{keys, 4}, std::span<const std::int64_t, 4>{values, 4},
                                     0) == std::numeric_limits<std::int64_t>::min() &&
           token.find_first_ge_i64x4(std::span<const std::int64_t, 4>{keys, 4}, 0) == 2;
  }
#endif
#if defined(__x86_64__)
  [[gnu::target("avx,avx2,bmi,bmi2,f16c,fma,lzcnt,movbe,popcnt,sse3,ssse3,sse4.1,sse4.2"),
    gnu::always_inline]] bool operator()(uarch::arch::X86V3SlowPdep token, const std::int64_t* keys,
                                         const std::int64_t* values) const noexcept {
    for (auto value : std::array<std::uint64_t, 4>{0, 1, ~std::uint64_t{0}, 0x123456789abcdefULL})
      for (auto mask : std::array<std::uint64_t, 4>{0, 1ULL << 63, 0x5555555555555555ULL, ~std::uint64_t{0}})
        if (token.bit_scatter(token.bit_gather(value, mask), mask) != (value & mask)) return false;
    return token.masked_sum_lt_i64x4(std::span<const std::int64_t, 4>{keys, 4}, std::span<const std::int64_t, 4>{values, 4},
                                     0) == std::numeric_limits<std::int64_t>::min() &&
           token.find_first_ge_i64x4(std::span<const std::int64_t, 4>{keys, 4}, 0) == 2;
  }
#endif
#if defined(__x86_64__)
  [[gnu::target(
        "avx,avx2,avx512f,avx512bw,avx512cd,avx512dq,avx512vl,bmi,bmi2,f16c,fma,lzcnt,movbe,popcnt,sse3,ssse3,sse4.1,sse4.2"),
    gnu::always_inline]] bool operator()(uarch::arch::X86V4 token, const std::int64_t* keys,
                                         const std::int64_t* values) const noexcept {
    for (auto value : std::array<std::uint64_t, 4>{0, 1, ~std::uint64_t{0}, 0x123456789abcdefULL})
      for (auto mask : std::array<std::uint64_t, 4>{0, 1ULL << 63, 0x5555555555555555ULL, ~std::uint64_t{0}})
        if (token.bit_scatter(token.bit_gather(value, mask), mask) != (value & mask)) return false;
    return token.masked_sum_lt_i64x4(std::span<const std::int64_t, 4>{keys, 4}, std::span<const std::int64_t, 4>{values, 4},
                                     0) == std::numeric_limits<std::int64_t>::min() &&
           token.find_first_ge_i64x4(std::span<const std::int64_t, 4>{keys, 4}, 0) == 2;
  }
#endif
#if defined(__aarch64__)
  [[gnu::always_inline]] bool operator()(uarch::arch::Aarch64Neon token, const std::int64_t* keys,
                                         const std::int64_t* values) const noexcept {
    for (auto value : std::array<std::uint64_t, 4>{0, 1, ~std::uint64_t{0}, 0x123456789abcdefULL})
      for (auto mask : std::array<std::uint64_t, 4>{0, 1ULL << 63, 0x5555555555555555ULL, ~std::uint64_t{0}})
        if (token.bit_scatter(token.bit_gather(value, mask), mask) != (value & mask)) return false;
    return token.masked_sum_lt_i64x4(std::span<const std::int64_t, 4>{keys, 4}, std::span<const std::int64_t, 4>{values, 4},
                                     0) == std::numeric_limits<std::int64_t>::min() &&
           token.find_first_ge_i64x4(std::span<const std::int64_t, 4>{keys, 4}, 0) == 2;
  }
#endif
};

int main() {
  using namespace uarch::detect;
  const DetectPolicy require{.domain = ExecutionDomainPolicy::RequireHomogeneous};
  constexpr uarch::arch::Tier scalar_tier{uarch::arch::Scalar{}};
  for (auto error : {AuditError::Malformed, AuditError::Unavailable}) {
    auto fallback = detail::decide_x86_domain(std::unexpected(error), {});
    auto rejected = detail::decide_x86_domain(std::unexpected(error), require);
    if (!fallback || fallback->id != uarch::tiers::TierId::Scalar || fallback->evidence != DomainEvidence::UnverifiedFallback ||
        rejected || rejected.error() != DetectError::UnverifiedExecutionDomain)
      return 9;
    const DetectOutcome degraded{scalar_tier, fallback->evidence};
    if (!degraded.degraded_to_scalar) return 12;
  }
  ExecutionDomain scalar{{1, 2}, {Snapshot{}, Snapshot{}}, DomainEvidence::PerCpuCpuidDevice};
  auto verified = detail::decide_x86_domain(scalar, require);
  if (!verified || verified->id != uarch::tiers::TierId::Scalar || verified->evidence != scalar.evidence) return 10;
  const DetectOutcome baseline{scalar_tier, verified->evidence};
  if (baseline.degraded_to_scalar) return 13;
  scalar.sources.back().xcr0_value = 6;
  if (detail::decide_x86_domain(scalar, require)) return 11;
  auto before = affinity_cpus();
  auto tier = detect({WidePolicy::Allow512});
  if (!tier) return 1;
  const std::array<std::int64_t, 4> keys{std::numeric_limits<std::int64_t>::min(), -1, 0,
                                         std::numeric_limits<std::int64_t>::max()};
  const std::array<std::int64_t, 4> values{std::numeric_limits<std::int64_t>::max(), 1, 9, 37};
  bool valid = uarch::arch::dispatch_kernel<Check{}>(*tier, keys.data(), values.data());
  if (!valid) return 2;
  auto strict = detect({WidePolicy::Max256, UnknownPdep::Conservative, ExecutionDomainPolicy::RequireHomogeneous});
  auto domain = execution_domain();
#if defined(__x86_64__)
  auto outcome = detect_with_evidence({WidePolicy::Allow512});
  if (!outcome || outcome->tier.id() != tier->id() || outcome->degraded_to_scalar != !domain ||
      outcome->evidence != (domain ? domain->evidence : DomainEvidence::UnverifiedFallback))
    return 7;
  if (!domain && outcome->tier.id() != uarch::tiers::TierId::Scalar) return 8;
  constexpr std::array names{"DirectSingleton", "PerCpuCpuidDevice", "ProcCpuinfoCrossChecked", "LinuxHwcap",
                             "UnverifiedFallback"};
  std::printf("evidence=%s degraded_to_scalar=%s\n", names[std::to_underlying(outcome->evidence)],
              outcome->degraded_to_scalar ? "true" : "false");
  bool homogeneous = domain && !domain->sources.empty();
  if (domain)
    for (const auto& source : domain->sources) homogeneous &= same_isa(domain->sources.front(), source);
  if (strict.has_value() != homogeneous) return 3;
#endif
  auto prefetch = detect_prefetch_write();
  if (prefetch) {
    alignas(128) std::array<char, 128> owned{};
    uarch::arch::prefetch_write(*prefetch, owned);
  } else if (prefetch.error() != DetectError::Unsupported && prefetch.error() != DetectError::UnverifiedExecutionDomain)
    return 4;
  std::error_code first = DetectError::UnverifiedExecutionDomain, second = AuditError::Malformed;
  if (!first || !second || first.category().name() != std::string_view{"uarch.detect"}) return 5;
  auto after = affinity_cpus();
  if (before.has_value() != after.has_value() || (before && *before != *after)) return 6;
  return 0;
}
