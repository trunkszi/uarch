#include <linux/perf_event.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string_view>
#include <thread>
#include <uarch/core/arithmetic/fast_divisor_u64.hpp>
#include <uarch/core/layout/cache_aligned.hpp>
#include <uarch/core/layout/isolated.hpp>
#include <uarch/detect/cpuid.hpp>

using Word = std::uint64_t;
using Counter = std::atomic<Word>;
using namespace std::string_view_literals;
using uarch::arithmetic::divisor_u64;
using uarch::arithmetic::FastDivisorU64;
extern "C" Word flow_select_register_cmp_u64(Word, Word, Word, Word);
extern "C" Word fast_divisor_u64_div_branchless(FastDivisorU64, Word);
extern "C" Word fast_divisor_u64_div(FastDivisorU64, Word);

namespace {
thread_local bool tracking = false;
thread_local Word allocations = 0;
void* Allocate(std::size_t n, std::size_t align = alignof(std::max_align_t)) {
  if (tracking) ++allocations;
  void* p = nullptr;
  if (posix_memalign(&p, align, n ? n : 1) != 0) std::abort();
  return p;
}
}  // namespace
void* operator new(std::size_t n) { return Allocate(n); }
void* operator new[](std::size_t n) { return Allocate(n); }
void* operator new(std::size_t n, std::align_val_t a) { return Allocate(n, static_cast<std::size_t>(a)); }
void* operator new[](std::size_t n, std::align_val_t a) { return Allocate(n, static_cast<std::size_t>(a)); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

namespace {
[[noreturn]] void Fail(const char* why) {
  std::perror(why);
  std::exit(1);
}
Word Number(std::string_view s) {
  Word n{};
  auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
  if (ec != std::errc{} || end != s.data() + s.size()) std::exit(2);
  return n;
}
void Pin(Word cpu) {
  if (cpu >= CPU_SETSIZE) std::exit(2);
  cpu_set_t mask;
  CPU_ZERO(&mask);
  CPU_SET(cpu, &mask);
  if (sched_setaffinity(0, sizeof(mask), &mask)) Fail("affinity");
}
Word Now() {
  return static_cast<Word>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct Packed {
  Counter value{};
};
static_assert(sizeof(Packed) == 8);
template <class Slot>
void Sharing(Word n, Word a, Word b) {
  alignas(128) std::array<Slot, 2> counters{};
  alignas(128) Counter ready{};
  alignas(128) std::atomic<bool> go{};
  auto run = [&](Word cpu, Counter& cell) {
    Pin(cpu);
    ready.fetch_add(1);
    while (!go.load(std::memory_order_acquire)) {
    }
    for (Word i = 0; i < n; ++i) cell.fetch_add(1, std::memory_order_relaxed);
  };
  std::thread first(run, a, std::ref(counters[0].value)), second(run, b, std::ref(counters[1].value));
  while (ready.load() != 2) {
  }
  auto start = Now();
  go.store(true, std::memory_order_release);
  first.join();
  second.join();
  auto elapsed = Now() - start;
  auto sum = counters[0].value.load() + counters[1].value.load();
  if (sum != n * 2 || !elapsed) std::exit(1);
  std::printf(R"({"wall_ns":%lu,"ops_per_sec":%.4f,"checksum":%lu,"spacing":%zu})"
              "\n",
              elapsed, static_cast<double>(sum) * 1e9 / static_cast<double>(elapsed), sum, sizeof(Slot));
}

Word SlotWidth() {
  uarch::detect::HardwareCpuid source;
  const auto vendor = uarch::detect::vendor(source);
  const auto [family, model] = uarch::detect::family_model(source.cpuid(1, 0).eax);
  if (std::string_view(vendor.data(), vendor.size()) == "AuthenticAMD") {
    if (family == 0x1a) return 8;
    if (family == 0x19 && ((model >= 0x10 && model <= 0x1f) || (model >= 0x60 && model <= 0x7f))) return 6;
  }
  std::fputs("Raw pipeline slots require an AMD Zen 4 or Zen 5 CPU.\n", stderr);
  std::exit(1);
}

struct Reading {
  Word value, enabled, running;
};
struct Group {
  std::array<int, 5> fds{};
  explicit Group(bool raw) {
    // Zen has fewer programmable counters than the combined event set.
    constexpr std::array<Word, 5> zen{0x000000076ULL, 0x0000007aaULL, 0x1000001a0ULL, 0x100001ea0ULL, 0x1000060a0ULL};
    constexpr std::array<Word, 5> generic{PERF_COUNT_HW_CPU_CYCLES, PERF_COUNT_HW_INSTRUCTIONS,
                                          PERF_COUNT_HW_BRANCH_INSTRUCTIONS, PERF_COUNT_HW_BRANCH_MISSES, 0x0000000c1ULL};
    for (std::size_t i = 0; i < fds.size(); ++i) {
      perf_event_attr attr{};
      attr.size = sizeof(attr);
      attr.type = raw || i == 4 ? PERF_TYPE_RAW : PERF_TYPE_HARDWARE;
      attr.config = raw ? zen[i] : generic[i];
      attr.disabled = i == 0;
      attr.exclude_kernel = 1;
      attr.exclude_hv = 1;
      attr.read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING;
      fds[i] = static_cast<int>(syscall(SYS_perf_event_open, &attr, 0, -1, i == 0 ? -1 : fds[0], PERF_FLAG_FD_CLOEXEC));
      if (fds[i] < 0) Fail("perf_event_open");
    }
  }
  ~Group() {
    for (auto fd : fds) close(fd);
  }
  void Control(unsigned long request) const {
    if (ioctl(fds[0], request, PERF_IOC_FLAG_GROUP)) Fail("perf ioctl");
  }
};
enum class Kernel { Select, Div, Branch, Legacy };
[[gnu::noinline]] Word Branch(Word x, Word y, Word a, Word b) {
  if (x < y) {
    asm volatile("" : "+r"(a));
    return a;
  }
  asm volatile("" : "+r"(b));
  return b;
}
constexpr Word Mix(Word i) {
  auto x = (i + 1) * 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}
template <Kernel K>
Word Loop(Word n, Word offset) {
  constexpr std::array table{divisor_u64<8>(), divisor_u64<7>(), divisor_u64<97>(), divisor_u64<64>()};
  Word sum = 0;
  for (Word i = 0; i < n; ++i) {
    Word x = Mix(i + offset);
    if constexpr (K == Kernel::Select) sum += flow_select_register_cmp_u64(x, ~x, x, ~x);
    if constexpr (K == Kernel::Branch) sum += Branch(x, ~x, x, ~x);
    if constexpr (K == Kernel::Div) sum += fast_divisor_u64_div_branchless(table[x & 3], x);
    if constexpr (K == Kernel::Legacy) sum += fast_divisor_u64_div(table[x & 3], x);
  }
  return sum;
}
struct Sample {
  Word elapsed{}, sum{}, allocs{};
  double active = 1;
  std::array<double, 5> counts{};
};
template <Kernel K>
Sample Measure(Word n, bool raw = false, Word offset = 0) {
  Group group(raw);
  Sample sample;
  allocations = 0;
  group.Control(PERF_EVENT_IOC_ENABLE);
  auto start = Now();
  tracking = true;
  sample.sum = Loop<K>(n, offset);
  tracking = false;
  sample.elapsed = Now() - start;
  group.Control(PERF_EVENT_IOC_DISABLE);
  sample.allocs = allocations;
  for (std::size_t i = 0; i < group.fds.size(); ++i) {
    Reading r{};
    if (read(group.fds[i], &r, sizeof(r)) != sizeof(r) || !r.running || !r.enabled) Fail("perf read");
    auto ratio = static_cast<double>(r.running) / static_cast<double>(r.enabled);
    sample.active = std::min(sample.active, ratio);
    sample.counts[i] = static_cast<double>(r.value) / ratio;
  }
  return sample;
}
template <Kernel K>
void Points(Word n, Word width) {
  for (Word scale : {1UL, 5UL, 9UL}) {
    auto g = Measure<K>(scale * n);
    auto t = Measure<K>(scale * n, true);
    if (g.sum != t.sum) std::exit(1);
    std::printf(
        R"({"n":%lu,"checksum":%lu,"allocs":%lu,"active":%.9f,"cycles":%.4f,"instructions":%.4f,"branches":%.4f,"misses":%.4f,"retired":%.4f,"slot_width":%lu,"raw_cycles":%.4f,"dispatched":%.4f,"frontend":%.4f,"backend":%.4f,"smt":%.4f})"
        "\n",
        scale * n, g.sum, g.allocs + t.allocs, std::min(g.active, t.active), g.counts[0], g.counts[1], g.counts[2], g.counts[3],
        g.counts[4], width, t.counts[0], t.counts[1], t.counts[2], t.counts[3], t.counts[4]);
  }
}
template <Kernel A, Kernel B>
void Abba(Word n) {
  constexpr std::size_t rounds = 512;
  Word block = n / (4 * rounds);
  if (block == 0) std::exit(2);
  std::array<std::array<double, rounds * 2>, 2> times{};
  std::array<double, 2> misses{};
  for (std::size_t i = 0; i < rounds; ++i) {
    Word expected = 0;
    for (unsigned j = 0; j < 4; ++j) {
      bool b = j == 1 || j == 2;
      auto s = b ? Measure<B>(block, false, i * block) : Measure<A>(block, false, i * block);
      if (j == 0) expected = s.sum;
      if (s.sum != expected || s.allocs || s.active < .99) std::exit(1);
      times[b][2 * i + j / 2] = static_cast<double>(s.elapsed) / static_cast<double>(block);
      misses[b] += s.counts[3];
    }
  }
  for (std::size_t index = 0; index < 2; ++index) {
    auto& t = times[index];
    std::ranges::sort(t);
    std::printf(R"({"median":%.8f,"p99":%.8f,"p999":%.8f,"branch_misses_per_op":%.9f})"
                "\n",
                (t[511] + t[512]) / 2, t[1013], t[1022], misses[index] / static_cast<double>(block * t.size()));
  }
}
}  // namespace
int main(int argc, char** argv) {
  if (argc < 2) return 2;
  const auto width = SlotWidth();
  std::string_view cmd = argv[1];
  auto arg = [&](std::string_view name) -> Word {
    for (int i = 2; i + 1 < argc; ++i)
      if (name == argv[i]) return Number(argv[i + 1]);
    std::exit(2);
  };
  if (cmd == "--c2c") {
    auto a = arg("--core0"), b = arg("--core1"), n = arg("--iters");
    if (a == b || !n) return 2;
    std::string_view layout = argv[2];
    if (layout == "packed_8")
      Sharing<Packed>(n, a, b);
    else if (layout == "isolated_128")
      Sharing<uarch::layout::Isolated<Counter>>(n, a, b);
    else if (layout == "cache_aligned_64")
      Sharing<uarch::layout::CacheAligned<Counter>>(n, a, b);
    else
      return 2;
  } else {
    Pin(arg("--core"));
    if (cmd == "--profile") {
      auto n = arg("--iters");
      std::printf("%lu %lu\n", Loop<Kernel::Select>(n, 0), Loop<Kernel::Div>(n, 0));
      return 0;
    }
    if (cmd == "--pmu-3pt") {
      auto n = arg("--base-n");
      std::string_view probe = argv[2];
      if (!n) return 2;
      if (probe == "flow_select_register_cmp_u64")
        Points<Kernel::Select>(n, width);
      else if (probe == "fast_divisor_u64_div_branchless")
        Points<Kernel::Div>(n, width);
      else if (probe == "branchy_select_mutant")
        Points<Kernel::Branch>(n, width);
      else
        return 2;
    } else if (cmd == "--abba-select")
      Abba<Kernel::Select, Kernel::Branch>(arg("--iters"));
    else if (cmd == "--abba-divisor")
      Abba<Kernel::Div, Kernel::Legacy>(arg("--iters"));
    else
      return 2;
  }
}
