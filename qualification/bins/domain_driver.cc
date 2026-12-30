/// Execution-domain proofs with recorded evidence, and observations of the live host. Every command prints JSON.
#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <uarch/detect/detect.hpp>
#include <uarch/detect/hwcap.hpp>
#include <utility>
#include <vector>

#include "oracle_detail/check.hpp"
#include "oracle_detail/synthetic_cpu.hpp"

namespace {
using namespace uarch::detect;
using qualification::Report;
using qualification::synthetic_cpu;
using uarch::tiers::TierId;
using Domain = std::expected<ExecutionDomain, AuditError>;

constexpr DetectPolicy kStrict{
    .wide = WidePolicy::Max256, .unknown_pdep = UnknownPdep::Conservative, .domain = ExecutionDomainPolicy::RequireHomogeneous};

std::string replaced(std::string text, std::string_view from, std::string_view to) {
  const auto position = text.find(from);
  // A wrong literal in this file must not turn a negative check into a success.
  if (position == std::string::npos) std::abort();
  return text.replace(position, from.size(), to);
}

/// The kernel text for the CPU that Host reports as local.
std::string cpuinfo_record(std::uint32_t cpu) {
  return "processor\t: " + std::to_string(cpu) +
         "\nvendor_id\t: GenuineIntel\ncpu family\t: 6\nmodel\t\t: 143\ncpuid level\t: 16\n"
         "flags\t\t: pni ssse3 fma cx16 sse4_1 sse4_2 movbe popcnt xsave avx f16c bmi1 avx2 bmi2 avx512f avx512dq avx512cd "
         "avx512bw avx512vl abm lahf_lm 3dnowprefetch nonstop_tsc\n";
}
Snapshot local_cpu() { return synthetic_cpu("GenuineIntel", 6, 143); }

/// Replaces the operating system behind the audit. It also counts which evidence the audit asks for.
struct Host {
  CpuList before{0, 1}, after{0, 1};
  bool devices{true}, affinity_lost{}, other_state{};
  std::string text{cpuinfo_record(0) + "\n" + cpuinfo_record(1)};
  int affinity_reads{}, device_reads{}, text_reads{};

  std::expected<CpuList, AuditError> affinity_cpus() noexcept {
    if (affinity_reads++ == 0) return before;
    if (affinity_lost) return std::unexpected(AuditError::Unavailable);
    return after;
  }
  std::expected<Snapshot, AuditError> local_snapshot() noexcept { return local_cpu(); }
  std::expected<Snapshot, AuditError> remote_snapshot(std::uint32_t) noexcept {
    ++device_reads;
    if (!devices) return std::unexpected(AuditError::Unavailable);
    return local_cpu();
  }
  std::optional<std::uint64_t> thread_xcr0() noexcept { return other_state ? 0x6U : 0xe6U; }
  std::expected<std::string_view, AuditError> cpuinfo() noexcept {
    ++text_reads;
    return text;
  }
};
Domain audit(Host host) { return detail::audit_execution_domain(host); }

Host singleton_host() {
  Host host;
  host.before = host.after = {5};
  return host;
}
Host text_host(std::string text) {
  Host host;
  host.devices = false;
  host.text = std::move(text);
  return host;
}

/// Without evidence the strict policy fails, and the default policy grants no more than Scalar and says so.
bool fails_closed(const Domain& domain) {
  const auto strict = detail::decide_x86_domain(domain, kStrict);
  const auto common = detail::decide_x86_domain(domain, {});
  if (strict || strict.error() != DetectError::UnverifiedExecutionDomain || !common) return false;
  const DetectOutcome outcome{uarch::arch::Tier{uarch::arch::Scalar{}}, common->evidence};
  return common->id == TierId::Scalar && common->evidence == DomainEvidence::UnverifiedFallback && outcome.degraded_to_scalar;
}
bool mints(const Domain& domain, DomainEvidence evidence) {
  const auto strict = detail::decide_x86_domain(domain, kStrict);
  return strict && strict->id == TierId::X86V3 && strict->evidence == evidence &&
         !DetectOutcome{uarch::arch::Tier{uarch::arch::Scalar{}}, strict->evidence}.degraded_to_scalar;
}

struct Alias {
  const char* linux_name;
  const char* architecture_name;
  CpuidRegisters Snapshot::* leaf;
  std::uint32_t CpuidRegisters::* reg;
  int bit;
};
constexpr std::array kAliases{Alias{"pni", "sse3", &Snapshot::signature, &CpuidRegisters::ecx, 0},
                              Alias{"cx16", "cmpxchg16b", &Snapshot::signature, &CpuidRegisters::ecx, 13},
                              Alias{"abm", "lzcnt", &Snapshot::extended_features, &CpuidRegisters::ecx, 5},
                              Alias{"3dnowprefetch", "prefetchw", &Snapshot::extended_features, &CpuidRegisters::ecx, 8},
                              Alias{"nonstop_tsc", "invariant_tsc", &Snapshot::invariant, &CpuidRegisters::edx, 8}};

/// The kernel name sets the CPUID bit. The architecture name means nothing in kernel text.
int check_aliases(Report& report) {
  int proved = 0;
  const auto complete = audit(text_host(cpuinfo_record(0) + "\n" + cpuinfo_record(1)));
  for (const auto& alias : kAliases) {
    const auto set = [&](const Domain& domain) {
      return domain && domain->sources.size() == 2 && ((domain->sources[1].*alias.leaf.*alias.reg >> alias.bit) & 1U) != 0;
    };
    const auto renamed =
        replaced(cpuinfo_record(1), std::string{" "} + alias.linux_name, std::string{" "} + alias.architecture_name);
    const auto other = audit(text_host(cpuinfo_record(0) + "\n" + renamed));
    const bool holds = set(complete) && other && !set(other);
    report.expect(holds, alias.linux_name);
    proved += holds ? 1 : 0;
  }
  return proved;
}

int check_rejected_records(Report& report) {
  constexpr std::pair<std::string_view, std::string_view> kMalformed[]{{"cpuid level\t: 16", "cpuid level\t: 6"},
                                                                       {"model\t\t: 143", "model\t\t: 256"},
                                                                       {"model\t\t: 143", "model\t\t: +143"},
                                                                       {"model\t\t: 143", "model\t\t:"},
                                                                       {"model\t\t: 143\n", ""},
                                                                       {"cpu family\t: 6", "cpu family\t: 5"},
                                                                       {"GenuineIntel", "Intel"},
                                                                       {"flags\t\t:", "features\t:"},
                                                                       {"vendor_id\t:", "vendor_id\t"},
                                                                       {"processor\t: 1", "processor\t: 1\nprocessor\t: 1"},
                                                                       {"processor\t: 1", "processor\t: 0"},
                                                                       {"processor\t: 1", "processor\t: 7"}};
  // These records are valid, but they do not describe the CPU that runs the audit.
  constexpr std::pair<std::string_view, std::string_view> kMismatched[]{{"GenuineIntel", "AuthenticAMD"},
                                                                        {"model\t\t: 143", "model\t\t: 142"},
                                                                        {"cpuid level\t: 16", "cpuid level\t: 22"},
                                                                        {" avx2", " avx20"},
                                                                        {" xsave", " osxsave"},
                                                                        {"nonstop_tsc", "constant_tsc"},
                                                                        {"nonstop_tsc", "nonstop_tsc hypervisor"}};
  int rejected = 0;
  const auto reject = [&](std::string text, std::string_view law) {
    const auto domain = audit(text_host(std::move(text)));
    const bool holds = !domain && fails_closed(domain);
    report.expect(holds, law.data());
    rejected += holds ? 1 : 0;
  };
  for (const auto& [from, to] : kMalformed)
    reject(cpuinfo_record(0) + "\n" + replaced(cpuinfo_record(1), from, to), "malformed record");
  for (const auto& [from, to] : kMismatched)
    reject(replaced(cpuinfo_record(0), from, to) + "\n" + replaced(cpuinfo_record(1), from, to), "mismatched record");
  reject("", "empty cpuinfo");
  reject(cpuinfo_record(0), "missing CPU");
  return rejected;
}

/// The affinity can change while the audit reads any kind of evidence.
int check_affinity_changes(Report& report) {
  int rejected = 0;
  for (auto host : {singleton_host(), Host{}, text_host(Host{}.text)}) {
    report.expect(audit(host).has_value(), "stable affinity");
    auto changed = host, lost = host;
    changed.after.push_back(9);
    lost.affinity_lost = true;
    for (const auto& moved : {changed, lost}) {
      const auto domain = audit(moved);
      const bool holds = !domain && fails_closed(domain);
      report.expect(holds, "changed affinity");
      rejected += holds ? 1 : 0;
    }
  }
  auto migrated = text_host(Host{}.text);
  migrated.other_state = true;
  report.expect(fails_closed(audit(migrated)), "changed vector state");
  return rejected;
}

int run_fsm() {
  Report report;
  std::set<DomainEvidence> kinds;
  const auto observe = [&](const Domain& domain, DomainEvidence expected) {
    const auto decision = detail::decide_x86_domain(domain, {});
    const bool verified = expected != DomainEvidence::UnverifiedFallback;
    report.expect(decision && decision->evidence == expected && (verified ? mints(domain, expected) : fails_closed(domain)),
                  "evidence kind", static_cast<std::uint64_t>(expected));
    if (decision) kinds.insert(decision->evidence);
  };
  auto single = singleton_host();
  observe(detail::audit_execution_domain(single), DomainEvidence::DirectSingleton);
  report.expect(single.device_reads == 0 && single.text_reads == 0, "a single CPU needs no remote evidence");
  Host devices;
  observe(detail::audit_execution_domain(devices), DomainEvidence::PerCpuCpuidDevice);
  report.expect(devices.device_reads == 2 && devices.text_reads == 0, "devices take precedence over kernel text");
  auto text = text_host(Host{}.text);
  observe(detail::audit_execution_domain(text), DomainEvidence::ProcCpuinfoCrossChecked);
  report.expect(text.text_reads == 1, "kernel text replaces missing devices");
  observe(audit(text_host("")), DomainEvidence::UnverifiedFallback);

  const int aliases = check_aliases(report);
  const int records = check_rejected_records(report);
  const int changes = check_affinity_changes(report);
  std::printf(R"({"evidence_kinds": %zu, "flag_aliases": %d, "rejected_records": %d, "affinity_changes_rejected": %d, )"
              R"("failures": %)" PRIu64 "}\n",
              kinds.size(), aliases, records, changes, report.mismatches());
  return report.mismatches() == 0 ? 0 : 1;
}

int run_wide_quirks() {
  constexpr std::array<std::uint32_t, 8> kDownclocking{0x55, 0x6a, 0x6c, 0x7d, 0x7e, 0x8c, 0x8d, 0xa7};
  constexpr std::array kWide{WidePolicy::Max256, WidePolicy::Auto, WidePolicy::Allow512};
  Report report;
  int combinations = 0, models = 0;
  const auto expect = [&](std::vector<Snapshot> cpus, DetectPolicy policy, TierId tier, const char* law) {
    ++combinations;
    report.expect(classify_domain<Snapshot>(cpus, policy) == tier, law, cpus.front().signature.eax,
                  static_cast<std::uint64_t>(policy.wide));
  };
  const auto guest = [](Snapshot cpu) {
    cpu.signature.ecx |= qualification::kHypervisorBit;
    return cpu;
  };
  const auto wide_host = synthetic_cpu("GenuineIntel", 6, 0x8f);
  const auto zen5 = synthetic_cpu("AuthenticAMD", 26, 16);
  for (const auto model : kDownclocking) {
    const auto cpu = synthetic_cpu("GenuineIntel", 6, model);
    // The CPU has the wide instructions. Only the policy withholds them.
    const bool avoided = v4_supported(cpu) && quirks::avoid_wide(cpu) && quirks::avoid_wide(guest(cpu));
    report.expect(avoided, "downclocking model", model);
    models += avoided ? 1 : 0;
    for (const auto wide : kWide) {
      expect({cpu}, {.wide = wide}, TierId::X86V3, "bare metal");
      // A hypervisor hides the cost of PDEP, so the conservative tier does without it.
      expect({guest(cpu)}, {.wide = wide}, TierId::X86V3SlowPdep, "hypervisor");
      expect({cpu, wide_host}, {.wide = wide}, TierId::X86V3, "mixed with a wide CPU");
      expect({zen5, cpu}, {.wide = wide}, TierId::X86V3, "mixed with another vendor");
    }
  }
  // The same evidence on other CPUs must reach the wide tier. Otherwise the table above proves nothing.
  for (const auto wide : kWide) {
    const bool narrow = wide == WidePolicy::Max256;
    for (const auto& cpu : {wide_host, zen5}) {
      expect({cpu}, {.wide = wide}, narrow ? TierId::X86V3 : TierId::X86V4, "wide CPU");
      expect({guest(cpu)}, {.wide = wide, .unknown_pdep = UnknownPdep::AssumeFast},
             wide == WidePolicy::Allow512 ? TierId::X86V4 : TierId::X86V3, "wide CPU in a guest");
    }
    expect({wide_host, zen5}, {.wide = wide}, narrow ? TierId::X86V3 : TierId::X86V4, "two wide CPUs");
    const auto zen1 = synthetic_cpu("AuthenticAMD", 23, 1);
    expect({zen5, zen1}, {.wide = wide}, TierId::X86V3SlowPdep, "mixed with slow PDEP");
    auto old = wide_host;
    old.structured.ebx &= ~(1U << 5);
    expect({wide_host, old}, {.wide = wide}, TierId::Scalar, "mixed with a CPU without AVX2");
    auto narrow_cpu = wide_host;
    narrow_cpu.structured.ebx &= ~(1U << 31);
    expect({wide_host, narrow_cpu}, {.wide = wide}, TierId::X86V3, "mixed with a CPU without AVX-512VL");
    expect({wide_host, narrow_cpu}, {.wide = wide, .domain = ExecutionDomainPolicy::RequireHomogeneous}, TierId::Scalar,
           "strict policy on a mixed domain");
  }
  std::printf(R"({"downclocking_models": %d, "combinations": %d, "mismatches": %)" PRIu64 "}\n", models, combinations,
              report.mismatches());
  return report.mismatches() == 0 ? 0 : 1;
}

constexpr const char* name_of(DomainEvidence evidence) {
  switch (evidence) {
    case DomainEvidence::DirectSingleton:
      return "DirectSingleton";
    case DomainEvidence::PerCpuCpuidDevice:
      return "PerCpuCpuidDevice";
    case DomainEvidence::ProcCpuinfoCrossChecked:
      return "ProcCpuinfoCrossChecked";
    case DomainEvidence::LinuxHwcap:
      return "LinuxHwcap";
    case DomainEvidence::UnverifiedFallback:
      return "UnverifiedFallback";
  }
  std::abort();
}

int run_live() {
  Report report;
  const auto cpus = affinity_cpus();
  const auto outcome = detect_with_evidence();
  const auto host = HostHardwareAudit::probe();
  if (!cpus || !outcome) {
    std::fputs("the live execution domain could not be read\n", stderr);
    return 1;
  }
  const auto tier = detect();
  report.expect(tier && tier->id() == outcome->tier.id(), "detect() agrees with detect_with_evidence()");
  report.expect(host.affinity_cpus.is_known() && *host.affinity_cpus.get() == *cpus, "probe() reports the same CPUs");
  // The permission covers the whole domain, so it cannot exceed what this CPU supports.
  const HardwareCpuid cpu;
  const auto prefetch = detect_prefetch_write();
  report.expect(!prefetch || prefetch_write_supported(cpu), "prefetch permission");
  report.expect(outcome->tier.id() == TierId::Scalar || v3_supported(cpu), "tier runs on this CPU");
  const auto tier_name = uarch::tiers::as_str(outcome->tier.id()).value();
  std::printf(R"({"cpus": %zu, "evidence": "%s", "degraded": %s, "tier": "%.*s", "prefetch_write": %s, "failures": %)" PRIu64
              "}\n",
              cpus->size(), name_of(outcome->evidence), outcome->degraded_to_scalar ? "true" : "false",
              static_cast<int>(tier_name.size()), tier_name.data(), prefetch ? "true" : "false", report.mismatches());
  return report.mismatches() == 0 ? 0 : 1;
}

int run_hwcap() {
  constexpr std::uint64_t kNeon = 1ULL << 1, kSve = 1ULL << 22, kSve2 = 1ULL << 1;
  Report report;
  int combinations = 0;
  // The unrelated bits must not change an answer.
  for (const std::uint64_t noise : {std::uint64_t{0}, ~(kNeon | kSve)})
    for (unsigned set = 0; set < 8; ++set) {
      const bool neon = (set & 1U) != 0, sve = (set & 2U) != 0, sve2 = (set & 4U) != 0;
      const auto caps = noise | (neon ? kNeon : 0) | (sve ? kSve : 0);
      const auto caps2 = (noise & ~kSve2) | (sve2 ? kSve2 : 0);
      ++combinations;
      // SVE2 extends SVE. The kernel bit alone is not enough.
      report.expect(hwcap::neon_supported(caps) == neon && hwcap::sve_supported(caps) == sve &&
                        hwcap::sve2_supported(caps, caps2) == (sve && sve2),
                    "hwcap", caps, caps2);
    }
  std::printf(R"({"combinations": %d, "mismatches": %)" PRIu64 "}\n", combinations, report.mismatches());
  return report.mismatches() == 0 ? 0 : 1;
}

/// The control: one gate accepts verified domains and rejects each way to lose the evidence.
int run_unverified() {
  const auto accepted = [](const Domain& domain) {
    return domain && mints(domain, domain->evidence) && domain->evidence != DomainEvidence::UnverifiedFallback;
  };
  const bool baseline = accepted(audit(singleton_host())) && accepted(audit(Host{})) && accepted(audit(text_host(Host{}.text)));
  auto unreadable = audit(text_host(""));
  auto moved = Host{};
  moved.after = {0};
  auto unlabeled = audit(Host{});
  auto incomplete = audit(Host{});
  if (!unlabeled || !incomplete) return 1;
  unlabeled->evidence = DomainEvidence::UnverifiedFallback;
  incomplete->sources.pop_back();
  int rejected = 0;
  const std::array mutants{unreadable, audit(moved), unlabeled, incomplete};
  for (const auto& mutant : mutants) rejected += !accepted(mutant) && fails_closed(mutant) ? 1 : 0;
  std::printf(R"({"baseline_accepted": %d, "mutants": %zu, "mutants_rejected": %d})"
              "\n",
              baseline ? 1 : 0, mutants.size(), rejected);
  return baseline && rejected == static_cast<int>(mutants.size()) ? 0 : 1;
}
}  // namespace

int main(int argc, char** argv) {
  constexpr std::pair<std::string_view, int (*)()> kCommands[]{{"--cpuinfo-fsm", run_fsm},
                                                               {"--wide-quirks", run_wide_quirks},
                                                               {"--live-affinity", run_live},
                                                               {"--aarch64-hwcap", run_hwcap},
                                                               {"--neg-unverified", run_unverified}};
  for (const auto& [name, run] : kCommands)
    if (argc == 2 && name == argv[1]) return run();
  std::fputs("usage: domain_driver --cpuinfo-fsm | --wide-quirks | --live-affinity | --aarch64-hwcap | --neg-unverified\n",
             stderr);
  return 2;
}
