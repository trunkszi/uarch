/// Classification of arbitrary CPUID evidence. No evidence may lead to a tier that it does not prove.
#include <algorithm>
#include <array>
#include <uarch/detect/detect.hpp>
#include <vector>

#include "input.hpp"
#include "oracle_detail/synthetic_cpu.hpp"

namespace {
using namespace uarch::detect;
using qualification::Input;
using qualification::Report;
using uarch::tiers::TierId;

/// A complete CPU with a few changed bits, or arbitrary registers.
Snapshot decode_cpu(Input& input) {
  constexpr std::array<std::uint32_t, 13> kIntelModels{0x55, 0x6a, 0x6c, 0x7d, 0x7e, 0x8c, 0x8d,
                                                       0xa7, 0x8f, 0xcf, 0xad, 0xae, 0x9e};
  constexpr std::array<std::uint32_t, 6> kAmdFamilies{0x15, 0x17, 0x18, 0x19, 0x1a, 0x10};
  const auto form = input.byte();
  const auto index = input.byte();
  Snapshot cpu;
  switch (form & 3U) {
    case 0:
      cpu = qualification::synthetic_cpu("GenuineIntel", 6, kIntelModels[index % kIntelModels.size()]);
      break;
    case 1:
      cpu = qualification::synthetic_cpu("AuthenticAMD", kAmdFamilies[index % kAmdFamilies.size()], index & 15U);
      break;
    case 2:
      cpu = qualification::synthetic_cpu("HygonGenuine", 0x18, index & 15U);
      break;
    default:
      for (auto* leaf : {&cpu.basic, &cpu.signature, &cpu.structured, &cpu.extended, &cpu.extended_features, &cpu.invariant})
        *leaf = {input.raw<std::uint32_t>(), input.raw<std::uint32_t>(), input.raw<std::uint32_t>(),
                 input.raw<std::uint32_t>()};
      if ((form & 4U) != 0) cpu.xcr0_value = input.word();
  }
  if ((form & 8U) != 0) cpu.signature.ecx |= 1U << 31;
  const std::array leaves{&cpu.signature.ecx, &cpu.structured.ebx, &cpu.extended_features.ecx, &cpu.invariant.edx};
  for (auto flips = (form >> 4) & 3U; flips != 0; --flips) {
    const auto bit = input.byte();
    *leaves[bit >> 6] ^= 1U << (bit & 31U);
  }
  if ((form & 64U) != 0) cpu.xcr0_value = std::nullopt;
  return cpu;
}

/// An independent statement of the documented policy.
TierId expected_tier(const Snapshot& cpu, DetectPolicy policy) {
  if (!v3_supported(cpu)) return TierId::Scalar;
  const auto name = vendor(cpu);
  const std::string_view vendor_name{name.data(), name.size()};
  const auto [family, model] = family_model(cpu.signature.eax);
  const bool intel = vendor_name == "GenuineIntel", amd = vendor_name == "AuthenticAMD";
  const bool guest = (cpu.signature.ecx >> 31) != 0;
  const bool slow = (amd && (family == 0x15 || family == 0x17)) || (vendor_name == "HygonGenuine" && family == 0x18);
  const bool fast = !guest && ((intel && family >= 6) || (amd && family >= 0x19));
  if (slow || (!fast && policy.unknown_pdep == UnknownPdep::Conservative)) return TierId::X86V3SlowPdep;
  const auto one_of = [&](auto... models) { return ((model == models) || ...); };
  const bool avoid = intel && family == 6 && one_of(0x55, 0x6a, 0x6c, 0x7d, 0x7e, 0x8c, 0x8d, 0xa7);
  const bool prefer = !guest && ((amd && family >= 0x19) || (intel && family == 6 && one_of(0x8f, 0xcf, 0xad, 0xae)));
  const bool wide = policy.wide == WidePolicy::Allow512 || (policy.wide == WidePolicy::Auto && prefer);
  return wide && !avoid && v4_supported(cpu) ? TierId::X86V4 : TierId::X86V3;
}

void check_cpu(Report& report, const Snapshot& cpu, DetectPolicy policy) {
  report.expect(Snapshot::from_source(cpu) == Snapshot::from_source(Snapshot::from_source(cpu)), "snapshot is stable");
  const auto tier = classify(cpu, policy);
  report.expect(tier == expected_tier(cpu, policy), "classify", cpu.signature.eax, static_cast<std::uint64_t>(tier));
  report.expect(tier != TierId::X86V4 || (v4_supported(cpu) && v3_supported(cpu)), "wide tier is proved", cpu.signature.eax);
  report.expect(same_isa(cpu, cpu), "same_isa is reflexive");
  const auto [family, model] = family_model(cpu.signature.eax);
  if (const auto encoded = encode_family_model(family, model))
    report.expect(family_model(*encoded) == family_model(cpu.signature.eax), "family and model round trip", family, model);
}

void check_domain(Report& report, const std::vector<Snapshot>& cpus, DetectPolicy policy) {
  const auto tier = classify_domain<Snapshot>(cpus, policy);
  const bool same = std::ranges::all_of(cpus, [&](const Snapshot& cpu) { return same_isa(cpus.front(), cpu); });
  const bool strict = policy.domain == ExecutionDomainPolicy::RequireHomogeneous;
  auto common = expected_tier(cpus.front(), policy);
  for (const auto& cpu : cpus) {
    const auto next = expected_tier(cpu, policy);
    report.expect(intersect(common, next) == intersect(next, common), "intersect is commutative");
    report.expect(intersect(next, next) == next, "intersect is idempotent");
    common = intersect(common, next);
  }
  report.expect(tier == (strict && !same ? TierId::Scalar : common), "classify_domain", static_cast<std::uint64_t>(tier));
  for (const auto& cpu : cpus)
    report.expect(tier == TierId::Scalar || (v3_supported(cpu) && (tier != TierId::X86V4 || v4_supported(cpu))),
                  "domain tier runs on every CPU", static_cast<std::uint64_t>(tier));

  ExecutionDomain domain;
  for (std::uint32_t cpu = 0; cpu < cpus.size(); ++cpu) domain.cpus.push_back(cpu);
  domain.sources = cpus;
  domain.evidence = cpus.size() == 1 ? DomainEvidence::DirectSingleton : DomainEvidence::PerCpuCpuidDevice;
  const auto decision = detail::decide_x86_domain(domain, policy);
  report.expect(decision.has_value() == (!strict || same) && (!decision || decision->id == tier), "domain decision");
  domain.evidence = DomainEvidence::UnverifiedFallback;
  const auto unverified = detail::decide_x86_domain(domain, policy);
  report.expect(strict ? !unverified : unverified && unverified->id == TierId::Scalar, "unverified domain");
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  Input input{{data, size}};
  Report report;
  const auto choice = input.byte();
  const DetectPolicy policy{static_cast<WidePolicy>(choice % 3), static_cast<UnknownPdep>((choice >> 2) & 1U),
                            static_cast<ExecutionDomainPolicy>((choice >> 3) & 1U)};
  std::vector<Snapshot> cpus;
  do {
    cpus.push_back(decode_cpu(input));
    check_cpu(report, cpus.back(), policy);
  } while (!input.empty() && cpus.size() < 8);
  check_domain(report, cpus, policy);
  finish(report);
  return 0;
}
