/** @file @brief Real-evidence capability issuance; pure classification cannot issue permits. */
#pragma once
#include <expected>
#include <uarch/arch/tier.hpp>
#include <uarch/detect/error.hpp>
#include <uarch/detect/host.hpp>
#include <uarch/detect/policy.hpp>

namespace uarch::detect {
struct DetectOutcome {
  arch::Tier tier;
  DomainEvidence evidence;
  bool degraded_to_scalar{evidence == DomainEvidence::UnverifiedFallback};
};
namespace detail {
// Synthetic observations may exercise fallback policy but must never mint a tier.
struct DomainDecision {
  tiers::TierId id;
  DomainEvidence evidence;
};
[[nodiscard]] std::expected<DomainDecision, DetectError> decide_x86_domain(
    const std::expected<ExecutionDomain, AuditError>& domain, DetectPolicy policy) noexcept;
}  // namespace detail
/** @brief Audit the full caller affinity domain before minting a tier.
 * Preserve the audited domain and OS ISA state while the permit is live, including on receiving threads.
 * Multi-CPU x86 Linux uses per-CPU devices or locally cross-checked /proc/cpuinfo records.
 * Unknown evidence falls back to Scalar only with CommonSubset; this function never changes affinity.
 */
[[nodiscard]] std::expected<DetectOutcome, DetectError> detect_with_evidence(DetectPolicy policy = {}) noexcept;
/** @brief Return only the selected tier, with the same execution-domain lifetime requirements. */
[[nodiscard]] std::expected<arch::Tier, DetectError> detect(DetectPolicy policy = {}) noexcept;
/** @brief Verify PREFETCHW on every allowed x86 CPU; missing evidence has no scalar fallback. */
[[nodiscard]] std::expected<arch::PrefetchWrite, DetectError> detect_prefetch_write() noexcept;
}  // namespace uarch::detect
