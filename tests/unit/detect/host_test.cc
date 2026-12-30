#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <regex>
#include <set>
#include <uarch/detect/host.hpp>
namespace detect_fixture {
uarch::detect::Snapshot IntelV4();
}
using namespace uarch::detect;
namespace {
bool ArchHasNoOsAcquisition() {
  namespace fs = std::filesystem;
  const auto include = fs::path(__FILE__).parent_path().parent_path().parent_path().parent_path() / "include";
  const std::regex directive(R"inc(^\s*#\s*include\s*([<"])([^>"]+)[>"])inc");
  constexpr std::array<std::string_view, 22> allowed_system_headers{
      "arm_neon.h", "array",      "bit",         "climits",     "concepts", "cstddef", "cstdint", "cstdlib",
      "expected",   "functional", "immintrin.h", "limits",      "memory",   "meta",    "new",     "optional",
      "span",       "string",     "string_view", "type_traits", "utility",  "version"};
  std::vector<fs::path> pending;
  for (const auto& item : fs::recursive_directory_iterator(include / "uarch/arch"))
    if (item.is_regular_file() && item.path().extension() == ".hpp") pending.push_back(item.path());
  if (pending.empty()) return false;
  std::set<fs::path> visited;
  while (!pending.empty()) {
    auto path = std::move(pending.back());
    pending.pop_back();
    if (!visited.insert(path).second) continue;
    std::ifstream file(path);
    if (!file) return false;
    std::string line;
    while (std::getline(file, line)) {
      std::smatch match;
      if (!std::regex_search(line, match, directive)) continue;
      const auto name = match[2].str();
      auto target = fs::path{};
      if (name.starts_with("uarch/"))
        target = include / name;
      else if (match[1] == "\"")
        target = path.parent_path() / name;
      if (!target.empty()) {
        target = target.lexically_normal();
        const auto relative = target.lexically_relative(include).generic_string();
        if ((relative.starts_with("uarch/arch/") || relative.starts_with("uarch/core/") ||
             relative.starts_with("uarch/tiers/")) &&
            fs::is_regular_file(target)) {
          pending.push_back(std::move(target));
          continue;
        }
      } else if (std::ranges::find(allowed_system_headers, name) != allowed_system_headers.end()) {
        continue;
      }
      std::fprintf(stderr, "%s pulls in %s across the architecture boundary\n", path.c_str(), name.c_str());
      return false;
    }
  }
  return true;
}
struct FakeBackend {
  CpuList before{3, 2048}, after{3, 2048};
  unsigned affinity_reads = 0, local_reads = 0, remote_reads = 0, xcr_reads = 0;
  bool remote_failure = false, malformed_second_remote = false, missing_xsave = false;
  auto affinity_cpus() noexcept -> std::expected<CpuList, AuditError> { return affinity_reads++ == 0 ? before : after; }
  auto local_snapshot() noexcept -> std::expected<Snapshot, AuditError> {
    ++local_reads;
    return detect_fixture::IntelV4();
  }
  auto remote_snapshot(std::uint32_t) noexcept -> std::expected<Snapshot, AuditError> {
    ++remote_reads;
    if (remote_failure) return std::unexpected(AuditError::Unavailable);
    if (malformed_second_remote && remote_reads == 2) return std::unexpected(AuditError::Malformed);
    auto source = detect_fixture::IntelV4();
    if (missing_xsave) source.signature.ecx &= ~(1U << 27);
    return source;
  }
  auto thread_xcr0() noexcept -> std::optional<std::uint64_t> {
    ++xcr_reads;
    return 0xe6;
  }
};
struct ProcBackend : FakeBackend {
  unsigned proc_reads{};
  bool different_state{};
  std::string text;
  auto cpuinfo() noexcept -> std::expected<std::string_view, AuditError> {
    ++proc_reads;
    return text;
  }
  [[nodiscard]] auto thread_xcr0() const noexcept -> std::optional<std::uint64_t> { return different_state ? 6 : 0xe6; }
};
bool CheckProc() {
  const std::string first =
      "processor : 3\nvendor_id : GenuineIntel\ncpu family : 6\nmodel : 158\ncpuid level : 7\n"
      "flags : pni ssse3 fma cx16 sse4_1 sse4_2 movbe popcnt xsave avx f16c bmi1 avx2 bmi2 abm lahf_lm "
      "3dnowprefetch nonstop_tsc avx512f avx512dq avx512cd avx512bw avx512vl";
  auto replace = [](std::string text, std::string_view from, std::string_view to) {
    return text.replace(text.find(from), from.size(), to);
  };
  const auto second = replace(first, "processor : 3", "processor : 2048");
  const auto local = detect_fixture::IntelV4();
  auto parse = [&](const std::string& text, const CpuList& cpus) { return detail::parse_proc_cpuinfo(text, cpus, local); };
  if (parse(first, {}) || parse(first, {3, 2048}) || parse(first, {3, 3}) || parse(first + "\n\n" + first, {3})) return false;
  for (const auto& [from, to] :
       std::initializer_list<std::pair<std::string_view, std::string_view>>{{"cpuid level : 7", "cpuid level : 6"},
                                                                            {"158", "256"},
                                                                            {"158", "+158"},
                                                                            {"family : 6", "family : 5"},
                                                                            {"pni", "pni !"},
                                                                            {"GenuineIntel", "Unknown"},
                                                                            {"flags :", "features :"},
                                                                            {"processor : 3", "processor : 3\nprocessor : 3"}})
    if (parse(replace(first, from, to) + "\n\n" + second, {3, 2048})) return false;
  for (const auto& [from, to] :
       std::initializer_list<std::pair<std::string_view, std::string_view>>{{"GenuineIntel", "AuthenticAMD"},
                                                                            {"158", "159"},
                                                                            {"pni", "sse3"},
                                                                            {"cx16", "cmpxchg16b"},
                                                                            {"abm", "lzcnt"},
                                                                            {"sse4_1", "sse4.1"},
                                                                            {"sse4_2", "sse4.2"},
                                                                            {"avx2", "avx20"},
                                                                            {"3dnowprefetch", "prefetchw"},
                                                                            {"nonstop_tsc", "constant_tsc"},
                                                                            {"xsave", "osxsave"},
                                                                            {"avx512vl", "avx512vl hypervisor"}})
    if (parse(first + "\n\n" + replace(second, from, to), {2048})) return false;
  ProcBackend backend;
  backend.text = replace(second, "avx512vl", "unknown") + "\n\n" + first;
  auto device = detail::audit_execution_domain(backend);
  if (!device || device->evidence != DomainEvidence::PerCpuCpuidDevice || backend.proc_reads != 0) return false;
  backend.remote_failure = true;
  backend.affinity_reads = 0;
  auto result = detail::audit_execution_domain(backend);
  if (!result || result->evidence != DomainEvidence::ProcCpuinfoCrossChecked || result->sources.size() != 2 ||
      result->sources.front() != local || v4_supported(result->sources.back()) || !v3_supported(result->sources.back()) ||
      backend.proc_reads != 1 || backend.affinity_reads != 2)
    return false;
  backend.affinity_reads = 0;
  backend.different_state = true;
  if (detail::audit_execution_domain(backend)) return false;
  backend.affinity_reads = 0;
  backend.different_state = false;
  backend.after = {3};
  return !detail::audit_execution_domain(backend) && backend.affinity_reads == 2;
}
}  // namespace
int main() {
  static_assert(Observed<int>::known(9).is_known() && Observed<int>::known(9).value_or(0) == 9);
  static_assert(Observed<int>::unknown().is_unknown() && Observed<int>::unsupported().is_unsupported());
  auto unknown = Observed<int>::unknown();
  if (unknown.get() != nullptr || unknown.value_or(3) != 3) return 1;
  auto known = Observed<int>::known(7);
  if (!known.get() || *known.get() != 7) return 2;
  for (auto text : std::array<std::string_view, 8>{"", "2-1", "1-2-3", "65536", "-1", "1,", "a", "0-999999999999999999999999"})
    if (detail::parse_cpu_list(text)) return 3;
  auto list = detail::parse_cpu_list("1,3-5,3\n");
  if (!list || *list != CpuList{1, 3, 4, 5}) return 4;
  std::vector<unsigned long> words(8192 / sizeof(unsigned long), 0);
  words[0] = 1UL << 3;
  words.back() = 1UL << (sizeof(unsigned long) * 8 - 1);
  auto sparse = detail::parse_affinity_mask(words);
  if (!sparse || *sparse != CpuList{3, 65535}) return 5;
  words.push_back(0);
  if (detail::parse_affinity_mask(words)) return 6;
  auto huge = detail::parse_huge_pages("HugePages_Total: 4\nHugePages_Free: 3\nHugepagesize: 2048 kB\n");
  if (!huge || huge->size_kib != 2048 || huge->total != 4 || huge->free != 3 ||
      detail::parse_huge_pages("HugePages_Free: -1\n"))
    return 7;
  for (auto bad :
       {"Hugepagesize: 2\nHugePages_Free: 0\nHugePages_Total: 1", "Hugepagesize: 2 MB\nHugePages_Free: 0\nHugePages_Total: 1",
        "Hugepagesize: 2 kB extra\nHugePages_Free: 0\nHugePages_Total: 1",
        "Hugepagesize: 2 kB\nHugePages_Free: 0 x\nHugePages_Total: 1",
        "Hugepagesize: 2 kB\nHugePages_Free: 0\nHugePages_Total: 1 x"})
    if (detail::parse_huge_pages(bad)) return 18;
  FakeBackend backend;
  auto domain = detail::audit_execution_domain(backend);
  if (!domain || domain->cpus != backend.before || backend.affinity_reads != 2 || backend.remote_reads != 2 ||
      backend.local_reads != 0 || backend.xcr_reads != 1)
    return 8;
  backend = FakeBackend{};
  backend.after = {3};
  if (detail::audit_execution_domain(backend) || backend.affinity_reads != 2) return 9;
  backend = FakeBackend{};
  backend.remote_failure = true;
  if (detail::audit_execution_domain(backend) || backend.affinity_reads != 2 || backend.xcr_reads != 0) return 10;
  backend = FakeBackend{};
  backend.before = backend.after = {3};
  domain = detail::audit_execution_domain(backend);
  if (!domain || domain->evidence != DomainEvidence::DirectSingleton || backend.local_reads != 1 || backend.remote_reads != 0)
    return 11;
  backend = FakeBackend{};
  backend.missing_xsave = true;
  domain = detail::audit_execution_domain(backend);
  if (!domain || backend.xcr_reads != 0 || domain->sources[0].xcr0_value) return 12;
  backend = FakeBackend{};
  backend.malformed_second_remote = true;
  domain = detail::audit_execution_domain(backend);
  if (domain || domain.error() != AuditError::Malformed || backend.affinity_reads != 2 || backend.remote_reads != 2 ||
      backend.xcr_reads != 0)
    return 16;
  if (!CheckProc()) return 19;
  if (!ArchHasNoOsAcquisition()) return 17;
  auto before = affinity_cpus();
  auto report = HostHardwareAudit::probe();
#if defined(__linux__) && defined(__aarch64__)
  if (!report.isa_homogeneous.is_unknown()) return 20;
#endif
  auto after = affinity_cpus();
  if (before.has_value() != after.has_value() || (before && *before != *after)) return 13;
  if (auto lines = report.cache_lines.get())
    for (auto line : *lines)
      if (line.level == 0 || line.bytes == 0) return 14;
  if (auto siblings = report.smt_siblings.get())
    for (const auto& item : *siblings)
      if (item.siblings.empty() || !std::ranges::is_sorted(item.siblings)) return 15;
  return 0;
}
