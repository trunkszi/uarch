#include <cstdio>
#include <cstdlib>

#ifdef __linux__
#include <sched.h>
#endif

#include "verify.hpp"
using namespace uarch::verify;
using namespace uarch::probes;
int main() {
  if (!stack_parameter(Function{"f", "", {{"ldr", "x0, [sp, #16]"}}}) ||
      !stack_parameter(Function{"f", "", {{"vaddps", "%ymm1, 8(%rsp,%rax,4), %ymm0"}}}) ||
      !stack_parameter(Function{"f", "", {{"cmpq", "$1, 8(%rsp)"}}}))
    return 1;
  for (int n = 0; n <= 8; ++n)
    if (!indirect_parameter(Function{"f", "", {{"ldr", "x1, [x" + std::to_string(n) + ", #8]"}}})) return 2;
  if (check_signature("define i64 @f(i64)", static_cast<AbiRule>(99))) return 3;
  if (!(classify({"csel", ""}) & Csel) || !(classify({"prfm", ""}) & Prfm) || !(classify({"setb", ""}) & Setb) ||
      !(classify({"testq", ""}) & Test) || !(classify({"imulq", ""}) & Mul) || !(classify({"rep", "stosq"}) & Memset) ||
      !(classify({"callq", "abort@PLT"}) & TrapOrAbort))
    return 4;
#ifdef __x86_64__
  std::printf("gates=%zu\n", uarch::probes::gates.size());
#endif
  constexpr auto ir =
      "define i32 @probe(i1 %x) {\n br i1 %x, label %a, label %b, !prof !42\n}\n!42 = !{!\"branch_weights\", i32 99, i32 1}\n";
  if (!check_branch_weight(ir, "probe", BranchWeight::TrueHot) || check_branch_weight(ir, "probe", BranchWeight::FalseHot) ||
      check_branch_weight("define i32 @probe(i1 %x) {\n br i1 %x, label %a, label %b\n}\n", "probe", BranchWeight::TrueHot))
    return 5;
  constexpr auto expected =
      "define i32 @probe(i1 %x) {\n br i1 %x, label %a, label %b, !prof !7\n}\n"
      "!7 = !{!\"branch_weights\", !\"expected\", i32 1, i32 2000}\n";
  if (!check_branch_weight(expected, "probe", BranchWeight::FalseHot) ||
      check_branch_weight(expected, "probe", BranchWeight::TrueHot))
    return 5;
  Context context{};
  const auto baseline = gem5_probe_names(context);
  if (baseline.size() != 12) return 9;
  Gem5Counters sample;
  const Command decoder{false, "panic: Unrecognized/invalid instruction executed:"};
  for (const auto& name : baseline)
    if (check_gem5_sample(decoder, name, 512, "", sample).status != Status::Fail) return 10;
#ifdef __x86_64__
  context.gem5_probes = {"bit_ones_sum,x86_v3_gather,x86_v3_slow_pdep_gather,uarch_arch_masked_sum,uarch_arch_first_ge"};
  const auto extended = gem5_probe_names(context);
  if (extended.size() != 5) return 11;
  for (const auto& name : extended)
    if (check_gem5_sample(decoder, name, 512, "", sample).status != Status::Unsupported) return 12;
#endif
  Gem5Counters low{}, high{};
  low.idle_cycles = 4;
  low.rob_full_events = 6;
  high.rob_full_events = 5;
  low.mem_order_violations = 2;
  auto delta = diff_gem5_counters(high, low);
  if (!delta || delta->idle_cycles != 0 || delta->rob_full_events != 0 || delta->mem_order_violations != 0) return 13;
  high.rob_full_events = 3;
  if (diff_gem5_counters(high, low)) return 14;
  high.rob_full_events = 6;
  low.mem_order_violations = 3;
  if (diff_gem5_counters(high, low)) return 15;
  high.mem_order_violations = 4;
  delta = diff_gem5_counters(high, low);
  if (!delta || delta->mem_order_violations != 1) return 16;
  Gem5Counters first{}, second{}, third{};
  second.committed_ops = second.num_cycles = 1;
  third.committed_ops = third.num_cycles = 2;
  second.mem_order_violations = third.mem_order_violations = 1;
  if (check_gem5_linearity(first, 1, second, 2, third, 3)) return 18;
  low.committed_ops = 1;
  if (diff_gem5_counters(high, low)) return 17;
  const auto crash = check_gem5_sample({false, "crash"}, "bit_ones_sum", 512, "", sample);
  const auto mismatch =
      check_gem5_sample({true, "UARCH_GEM5 probe=bit_ones_sum n=512 checksum=0"}, "bit_ones_sum", 512, "", sample);
  if (crash.status != Status::Fail || !crash.detail.contains("execution failed") || mismatch.status != Status::Fail ||
      !mismatch.detail.contains("checksum mismatch"))
    return 6;
#ifdef __linux__
  for (auto invalid : {"", "-1", "1x", "99999999", " 1"}) {
    ::setenv("UARCH_PMU_CORE", invalid, 1);
    if (run_pmu_probe("delegate_dispatch", 64).status != Status::Fail) return 7;
  }
  ::setenv("UARCH_PMU_CORE", std::to_string(::sched_getcpu()).c_str(), 1);
  if (run_pmu_probe("delegate_dispatch", 64).status != Status::Pass) return 8;
  ::unsetenv("UARCH_PMU_CORE");
  if (run_pmu_probe("delegate_dispatch", 64).status != Status::Pass) return 8;
#endif
  return 0;
}
