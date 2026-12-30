/// Differential oracle and concurrency stress. The last line of the output is a JSON object with the measured counts.
#include <array>
#include <atomic>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <latch>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <uarch/arch/entry.hpp>
#include <uarch/detect/detect.hpp>
#include <vector>

#include "oracle_detail/arithmetic.hpp"
#include "oracle_detail/bit_laws.hpp"
#include "oracle_detail/check.hpp"
#include "oracle_detail/kernels.hpp"

namespace {
using namespace qualification;

#if defined(__SANITIZE_ADDRESS__)
constexpr const char* kSanitizer = "address";
#elif defined(__SANITIZE_THREAD__)
constexpr const char* kSanitizer = "thread";
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
constexpr const char* kSanitizer = "address";
#elif __has_feature(thread_sanitizer)
constexpr const char* kSanitizer = "thread";
#else
constexpr const char* kSanitizer = "none";
#endif
#else
constexpr const char* kSanitizer = "none";
#endif

KernelInput kernel_input(SplitMix64& random) {
  KernelInput in;
  in.value = random.next();
  in.mask = random.next();
  // Sparse and dense masks reach the ends of the bit loops.
  if ((in.value & 3U) == 0) in.mask &= random.next() & random.next();
  if ((in.value & 3U) == 1) in.mask |= random.next() | random.next();
  for (std::size_t lane = 0; lane < 4; ++lane) {
    in.keys[lane] = static_cast<std::int64_t>(random.next());
    in.values[lane] = static_cast<std::int64_t>(random.next());
  }
  // Equality with a key separates < from <=.
  in.limit = (in.value & 4U) != 0 ? in.keys[(in.value >> 3) & 3U] : static_cast<std::int64_t>(random.next());
  return in;
}

void check_edges(Report& report, Tiers tiers) {
  check_divisor_edges(report);
  static constexpr auto kEdges = edge_values<std::uint64_t>();
  for (const auto x : kEdges)
    for (const auto y : kEdges) {
      check_bit_laws(report, x, y, x ^ y, x * 0x9e3779b97f4a7c15ULL ^ y);
      const auto a = static_cast<std::int64_t>(x), b = static_cast<std::int64_t>(y);
      check_kernels(report, tiers, {x, y, {a, b, -1, 0}, {b, a, INT64_MAX, INT64_MIN}, b});
    }
  // Every value of the narrow word, each with every value of a field and a carry.
  for (std::uint64_t word = 0; word < 256; ++word)
    for (std::uint64_t x = 0; x < 16; ++x) check_word<NarrowSpec>(report, kNarrow, word, x, word);
  check_vector_edges(report, tiers);
}

void check_random(Report& report, Tiers tiers, std::uint64_t count) {
  SplitMix64 random{0x5eed};
  for (std::uint64_t i = 0; i < count; ++i) {
    check_divisors_near(report, random.next_scaled(), random.next_scaled());
    check_kernels(report, tiers, kernel_input(random));
    check_bit_laws(report, random.next(), random.next_scaled(), random.next(), random.next());
    check_random_vectors(report, tiers, random);
  }
}

int run_oracle(std::uint64_t count, bool inject_defect) {
  Report report;
  const auto tiers = Tiers::of_host();
  check_edges(report, tiers);
  check_random(report, tiers, count);
  // The control passes one wrong reference through the same comparison.
  if (inject_defect) check_divisor_u64(report, 7, 100, 1);
  std::printf(R"({"random_inputs": %)" PRIu64 R"(, "x86_tiers": %d, "mismatches": %)" PRIu64 R"(, "sanitizer": "%s"})"
              "\n",
              count, tiers.count(), report.mismatches(), kSanitizer);
  return report.mismatches() == 0 ? 0 : 1;
}

struct GatherBody {
  [[gnu::always_inline]] std::uint64_t operator()(arch::Scalar token, std::uint64_t v, std::uint64_t m) const noexcept {
    return token.bit_gather(v, m);
  }
  template <V3Token Token>
  [[gnu::target("arch=x86-64-v3"), gnu::always_inline]] std::uint64_t operator()(Token token, std::uint64_t v,
                                                                                 std::uint64_t m) const noexcept {
    return token.bit_gather(v, m);
  }
  [[gnu::target("arch=x86-64-v4"), gnu::always_inline]] std::uint64_t operator()(arch::X86V4 token, std::uint64_t v,
                                                                                 std::uint64_t m) const noexcept {
    return token.bit_gather(v, m);
  }
  // Dispatch instantiates every tier. This one never runs on x86.
  [[gnu::always_inline]] std::uint64_t operator()(arch::Aarch64Neon, std::uint64_t, std::uint64_t) const noexcept { return 0; }
};

int run_threads(std::uint64_t threads, std::uint64_t iterations) {
  namespace detect = uarch::detect;
  const auto baseline = detect::detect_with_evidence();
  if (!baseline) return 1;
  std::array<std::atomic<std::uint64_t>, 4> calls{};
  std::atomic<std::uint64_t> failures{0};
  std::latch start{static_cast<std::ptrdiff_t>(threads)};
  const auto worker = [&](std::uint64_t seed) {
    SplitMix64 random{seed};
    start.arrive_and_wait();
    const auto expect = [&](std::size_t entry, bool holds) {
      calls[entry].fetch_add(1, std::memory_order_relaxed);
      if (!holds) failures.fetch_add(1, std::memory_order_relaxed);
    };
    for (std::uint64_t i = 0; i < iterations; ++i) {
      // The error categories are the only state that the threads initialize together.
      if (detect::make_error_code(detect::DetectError::Unsupported).message().empty() ||
          detect::make_error_code(detect::AuditError::Malformed).message().empty())
        failures.fetch_add(1, std::memory_order_relaxed);
      const auto tier = detect::detect();
      expect(0, tier && tier->id() == baseline->tier.id());
      const auto outcome = detect::detect_with_evidence();
      expect(1, outcome && outcome->tier.id() == baseline->tier.id() && outcome->evidence == baseline->evidence);
      const auto host = detect::HostHardwareAudit::probe();
      expect(2, host.affinity_cpus.is_known() && !host.affinity_cpus.get()->empty());
      const auto in = kernel_input(random);
      expect(3, tier && arch::dispatch_kernel<GatherBody{}>(*tier, in.value, in.mask) == kernel_reference(in).gathered);
    }
  };
  std::vector<std::thread> pool;
  pool.reserve(threads);
  for (std::uint64_t i = 0; i < threads; ++i) pool.emplace_back(worker, i);
  for (auto& thread : pool) thread.join();
  std::printf(R"({"threads": %)" PRIu64 R"(, "iterations": %)" PRIu64 R"(, "calls": {"detect": %)" PRIu64
              R"(, "detect_with_evidence": %)" PRIu64 R"(, "HostHardwareAudit::probe": %)" PRIu64
              R"(, "dispatch_kernel": %)" PRIu64 R"(}, "failures": %)" PRIu64 R"(, "sanitizer": "%s"})"
              "\n",
              threads, iterations, calls[0].load(), calls[1].load(), calls[2].load(), calls[3].load(), failures.load(),
              kSanitizer);
  return failures.load() == 0 ? 0 : 1;
}

std::optional<std::uint64_t> number(std::string_view text) {
  std::uint64_t value{};
  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
  if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value == 0) return std::nullopt;
  return value;
}

int usage() {
  std::fputs(
      "usage: oracle_driver --oracle --count N\n"
      "       oracle_driver --inject-oracle-bug --count N\n"
      "       oracle_driver --tsan --threads T --iters K\n",
      stderr);
  return 2;
}
}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string_view> args(argv + 1, argv + argc);
  if (args.size() == 3 && (args[0] == "--oracle" || args[0] == "--inject-oracle-bug") && args[1] == "--count") {
    if (const auto count = number(args[2])) return run_oracle(*count, args[0] == "--inject-oracle-bug");
  }
  if (args.size() == 5 && args[0] == "--tsan" && args[1] == "--threads" && args[3] == "--iters") {
    const auto threads = number(args[2]), iterations = number(args[4]);
    if (threads && *threads <= 256 && iterations) return run_threads(*threads, *iterations);
  }
  return usage();
}
