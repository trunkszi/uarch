/// The parsers of kernel text and affinity masks. Accepted results must satisfy their contracts.
#include <algorithm>
#include <bit>
#include <cstring>
#include <string>
#include <uarch/detect/host.hpp>
#include <uarch/detect/policy.hpp>
#include <vector>

#include "input.hpp"
#include "oracle_detail/synthetic_cpu.hpp"

namespace {
using namespace uarch::detect;
using qualification::Report;

bool strictly_ascending(const CpuList& cpus) {
  return std::ranges::adjacent_find(cpus, std::ranges::greater_equal{}) == cpus.end();
}

void check_cpu_list(Report& report, std::string_view text) {
  const auto cpus = detail::parse_cpu_list(text);
  if (!cpus) return;
  report.expect(!cpus->empty() && strictly_ascending(*cpus) && cpus->back() <= 65535, "cpu list is a set", cpus->size());
  std::string printed;
  for (const auto cpu : *cpus) printed += (printed.empty() ? "" : ",") + std::to_string(cpu);
  report.expect(detail::parse_cpu_list(printed) == cpus, "cpu list round trip", cpus->size());
}

void check_affinity_mask(Report& report, std::string_view bytes) {
  std::vector<unsigned long> mask(bytes.size() / sizeof(unsigned long));
  if (!mask.empty()) std::memcpy(mask.data(), bytes.data(), mask.size() * sizeof(unsigned long));
  const auto cpus = detail::parse_affinity_mask(mask);
  std::size_t count = 0;
  for (const auto word : mask) count += static_cast<std::size_t>(std::popcount(word));
  const bool valid = count != 0 && mask.size() * sizeof(unsigned long) <= 8192;
  report.expect(cpus.has_value() == valid, "affinity mask acceptance", mask.size(), count);
  if (!cpus) return;
  constexpr std::size_t kBits = sizeof(unsigned long) * 8;
  report.expect(cpus->size() == count && strictly_ascending(*cpus) &&
                    std::ranges::all_of(*cpus,
                                        [&](std::uint32_t cpu) {
                                          return cpu / kBits < mask.size() && ((mask[cpu / kBits] >> (cpu % kBits)) & 1U) != 0;
                                        }),
                "affinity mask bits", count);
}

void check_huge_pages(Report& report, std::string_view text) {
  const auto pages = detail::parse_huge_pages(text);
  if (pages) report.expect(pages->size_kib != 0 && pages->free <= pages->total, "huge page counts", pages->total, pages->free);
}

void check_cpuinfo(Report& report, std::string_view text) {
  const CpuList first{0}, both{0, 1}, repeated{0, 0};
  // The seeds describe these CPUs, which reaches the checks behind the acceptance. Two records of a CPU without features
  // still fit into one small seed.
  auto featureless = qualification::synthetic_cpu("GenuineIntel", 6, 15);
  featureless.signature.ecx = featureless.structured.ebx = featureless.extended_features.ecx = featureless.invariant.edx = 0;
  featureless.xcr0_value.reset();
  for (const auto& local : {qualification::synthetic_cpu("GenuineIntel", 6, 0x8f),
                            qualification::synthetic_cpu("AuthenticAMD", 26, 16), featureless}) {
    report.expect(!detail::parse_proc_cpuinfo(text, {}, local) && !detail::parse_proc_cpuinfo(text, repeated, local),
                  "cpuinfo needs distinct CPUs");
    for (const auto* cpus : {&first, &both}) {
      const auto sources = detail::parse_proc_cpuinfo(text, *cpus, local);
      if (!sources) continue;
      report.expect(sources->size() == cpus->size(), "cpuinfo covers every CPU", sources->size());
      report.expect(std::ranges::any_of(*sources, [&](const Snapshot& source) { return same_isa(source, local); }),
                    "cpuinfo contains the local CPU");
      const auto tier = classify_domain<Snapshot>(*sources, {.wide = WidePolicy::Allow512});
      for (const auto& source : *sources)
        report.expect(v3_supported(source) || tier == uarch::tiers::TierId::Scalar, "cpuinfo tier is common");
    }
  }
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  Report report;
  const auto text = qualification::Input{{data, size}}.text();
  check_cpu_list(report, text);
  check_affinity_mask(report, text);
  check_huge_pages(report, text);
  check_cpuinfo(report, text);
  finish(report);
  return 0;
}
