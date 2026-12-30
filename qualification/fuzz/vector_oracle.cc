/// Vector operations in a translation unit that is compiled for a tier. The vector headers select some instructions with
/// the macros of the translation unit, so the function targets of the main oracle never reach these paths.
#include <charconv>
#include <cstdio>
#include <string_view>
#include <uarch/tiers/compiled.hpp>
#include <uarch/tiers/tier_id.hpp>

#include "oracle_detail/kernels.hpp"

namespace {
/// The entry without a function target, which leaves the instruction set of the translation unit in force.
struct CompiledUnit {
  template <auto Body, class... Args>
  void run(Args... args) const noexcept {
    uarch::arch::run<Body>(uarch::arch::Scalar{}, args...);
  }
};
}  // namespace

int main(int argc, char** argv) {
  using namespace qualification;
  std::uint64_t count{};
  const std::string_view text{argc == 2 ? argv[1] : ""};
  if (std::from_chars(text.data(), text.data() + text.size(), count).ec != std::errc{} || count == 0) return 2;
  const auto host = Tiers::of_host();
  constexpr auto kTier = uarch::tiers::compiled_tier();
  constexpr auto kName = uarch::tiers::as_str(kTier).value();
  static_assert(kTier != uarch::tiers::TierId::Scalar);
  if (kTier == uarch::tiers::TierId::X86V4 ? !host.v4 : !host.v3) {
    std::fputs("the host cannot execute this binary\n", stderr);
    return 3;
  }
  Report report;
  check_vector_edges(report, CompiledUnit{});
  SplitMix64 random{0x5eed};
  for (std::uint64_t i = 0; i < count; ++i) check_random_vectors(report, CompiledUnit{}, random);
  std::printf(R"({"compiled_tier": "%.*s", "random_inputs": %)" PRIu64 R"(, "mismatches": %)" PRIu64 "}\n",
              static_cast<int>(kName.size()), kName.data(), count, report.mismatches());
  return report.mismatches() == 0 ? 0 : 1;
}
