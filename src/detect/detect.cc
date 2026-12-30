#include <string>
#include <uarch/detect/detect.hpp>
#include <uarch/detect/hwcap.hpp>
namespace uarch::detect {
namespace {
class DetectCategory final : public std::error_category {
 public:
  [[nodiscard]] const char* name() const noexcept override { return "uarch.detect"; }
  [[nodiscard]] std::string message(int value) const override {
    switch (value) {
      case 1:
        return "the current execution domain could not be verified";
      case 2:
        return "the requested instruction is unsupported";
      default:
        return "unknown detection error";
    }
  }
};
class AuditCategory final : public std::error_category {
 public:
  [[nodiscard]] const char* name() const noexcept override { return "uarch.audit"; }
  [[nodiscard]] std::string message(int value) const override {
    switch (value) {
      case 1:
        return "host evidence is unavailable";
      case 2:
        return "host evidence is malformed";
      default:
        return "unknown host audit error";
    }
  }
};
}  // namespace
std::error_code make_error_code(DetectError error) noexcept {
  static const DetectCategory category;
  return {static_cast<int>(error) + 1, category};
}
std::error_code make_error_code(AuditError error) noexcept {
  static const AuditCategory category;
  return {static_cast<int>(error) + 1, category};
}
std::expected<detail::DomainDecision, DetectError> detail::decide_x86_domain(
    const std::expected<ExecutionDomain, AuditError>& domain, DetectPolicy policy) noexcept {
  const bool strict = policy.domain == ExecutionDomainPolicy::RequireHomogeneous;
  if (!domain || domain->sources.empty() || domain->sources.size() != domain->cpus.size() ||
      domain->evidence == DomainEvidence::UnverifiedFallback) {
    if (strict) return std::unexpected(DetectError::UnverifiedExecutionDomain);
    return DomainDecision{tiers::TierId::Scalar, DomainEvidence::UnverifiedFallback};
  }
  if (strict) {
    for (const auto& source : domain->sources)
      if (!same_isa(domain->sources.front(), source)) return std::unexpected(DetectError::UnverifiedExecutionDomain);
  }
  return DomainDecision{classify_domain<Snapshot>(domain->sources, policy), domain->evidence};
}
std::expected<DetectOutcome, DetectError> detect_with_evidence(DetectPolicy policy) noexcept {
  auto evidence = DomainEvidence::UnverifiedFallback;
  auto id = tiers::TierId::Scalar;
#if defined(__x86_64__)
  auto decision = detail::decide_x86_domain(execution_domain(), policy);
  if (!decision) return std::unexpected(decision.error());
  evidence = decision->evidence;
  id = decision->id;
#elif defined(__linux__) && defined(__aarch64__)
  if (hwcap::neon_supported()) {
    evidence = DomainEvidence::LinuxHwcap;
    id = tiers::TierId::Aarch64Neon;
  } else if (policy.domain == ExecutionDomainPolicy::RequireHomogeneous)
    return std::unexpected(DetectError::UnverifiedExecutionDomain);
#else
  if (policy.domain == ExecutionDomainPolicy::RequireHomogeneous)
    return std::unexpected(DetectError::UnverifiedExecutionDomain);
#endif
  // Only complete real evidence can choose a non-scalar ID on this issuance path.
  return DetectOutcome{arch::detail::TokenFactory::make_tier(id), evidence};
}
std::expected<arch::Tier, DetectError> detect(DetectPolicy policy) noexcept {
  auto outcome = detect_with_evidence(policy);
  if (!outcome) return std::unexpected(outcome.error());
  return outcome->tier;
}
std::expected<arch::PrefetchWrite, DetectError> detect_prefetch_write() noexcept {
#if defined(__x86_64__)
  auto domain = execution_domain();
  if (!domain || domain->sources.empty()) return std::unexpected(DetectError::UnverifiedExecutionDomain);
  for (const auto& source : domain->sources)
    if (!prefetch_write_supported(source)) return std::unexpected(DetectError::Unsupported);
  return arch::PrefetchWrite::assume_supported();
#elif defined(__aarch64__)
  return arch::PrefetchWrite::assume_supported();
#else
  return std::unexpected(DetectError::Unsupported);
#endif
}
}  // namespace uarch::detect
