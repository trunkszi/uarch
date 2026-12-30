#include <uarch/core/flow/cold.hpp>
#include <uarch/core/mem/prefetch.hpp>
constexpr int increment(int n) noexcept { return n + 1; }
static_assert(uarch::flow::cold_call<increment>(4) == 5);
void RuntimeAdapters();
int main() {
  RuntimeAdapters();
  using namespace uarch::flow;
  cold_path();
  return cold_call<increment>(4) != 5 || !likely(true) || unlikely(false);
}

static_assert(uarch::flow::cold_invoke<increment>(4) == 5);
static_assert(std::is_same_v<uarch::flow::ColdArg<int>, int>);
struct Large {
  std::uint64_t words[8];
};
static_assert(std::is_same_v<uarch::flow::ColdArg<Large>, const Large&>);

static_assert(std::is_same_v<uarch::flow::ColdArg<uarch::mem::PrefetchWrite>, uarch::mem::PrefetchWrite>);
constexpr int large_first(const Large& value) noexcept { return static_cast<int>(value.words[0]); }
static_assert(uarch::flow::cold_invoke<large_first>(Large{{9}}) == 9);
static_assert(noexcept(uarch::flow::cold_invoke<increment>(1)));

void RuntimeAdapters() {
  Large large{{9}};
  if (uarch::flow::cold_invoke<large_first>(large) != 9) std::abort();
}

constexpr void mutate(int& n, Large& large, int delta) noexcept {
  n += delta;
  large.words[0] = static_cast<std::uint64_t>(n);
}
static_assert([] {
  Large large{};
  int n = 1;
  uarch::flow::cold_invoke<mutate>(n, large, 2);
  return n == 3 && large.words[0] == 3;
}());
struct Conversion {
  Large payload;
  operator int() & noexcept { return 0; }
  operator int() const& { return 1; }
};
static_assert(!noexcept(uarch::flow::cold_invoke<increment>(std::declval<Conversion&>())));

static_assert([] {
  int n = 1;
  uarch::flow::cold_invoke<[](auto& x) noexcept -> void {
    if constexpr (!std::is_const_v<std::remove_reference_t<decltype(x)>>) x += 5;
  }>(n);
  return n == 6;
}());
static_assert([] {
  int n = 1;
  uarch::flow::cold_invoke<[](auto& x) noexcept { x += 5; }>(n);
  return n == 6;
}());

static_assert([] {
  int a = 0, b = 0;
  auto yes = [&]() noexcept -> int& { return ++a; };
  auto no = [&]() noexcept -> int& { return ++b; };
  static_assert(noexcept(uarch::flow::branch_likely(true, yes, no)));
  if (&uarch::flow::branch_likely(true, yes, no) != &a || b) return false;
  if (&uarch::flow::branch_unlikely(false, yes, no) != &b || a != 1) return false;
  return uarch::flow::branch_likely(false, yes, no) == 2 && uarch::flow::branch_unlikely(true, yes, no) == 2;
}());
