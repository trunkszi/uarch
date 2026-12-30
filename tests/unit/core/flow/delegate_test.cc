#include <array>
#include <expected>
#include <optional>
#include <span>
#include <uarch/core/flow/delegate.hpp>
#include <variant>
using uarch::flow::Callback;
namespace {
struct Receiver {
  int total{0};
  int bias{0};
  constexpr void add(int x) noexcept { total += x; }
  int& reference() noexcept { return total; }
  [[nodiscard]] int boolean(bool value) const noexcept { return (value ? 1 : -1) + bias; }
  [[nodiscard]] int optional(std::optional<int> value) const noexcept { return value.value_or(-1) + bias; }
  [[nodiscard]] int expected(std::expected<int, int> value) const noexcept { return (value ? *value : -1) + bias; }
  [[nodiscard]] int variant(std::variant<int, long> value) const noexcept {
    if (const auto* number = std::get_if<int>(&value)) return *number + bias;
    return static_cast<int>(*std::get_if<long>(&value)) + bias;
  }
  void batch(std::span<const int> values) noexcept {
    for (int value : values) total += value;
  }
};
int raw(void* context, int value) noexcept { return *static_cast<int*>(context) + value; }
struct SelfReset {
  Callback<int(int)> callback;
  int calls{0};
  int invoke(int x) noexcept {
    callback.reset();
    ++calls;
    return x;
  }
};
extern "C" int c_first(void* p, int value) noexcept { return raw(p, value); }
extern "C" int c_last(int value, void* p) noexcept { return raw(p, value); }
}  // namespace
int main() {
  Receiver receiver{.bias = 2};
  auto bound = uarch::flow::bind<[](Receiver& target, int n) noexcept { target.add(n); }>(receiver);
  bound(7);
  if (receiver.total != 7) return 11;
  receiver.total = 0;
  auto boolean = Callback<int(bool)>::bind<&Receiver::boolean>(receiver);
  auto optional = Callback<int(std::optional<int>)>::bind<&Receiver::optional>(receiver);
  auto expected = Callback<int(std::expected<int, int>)>::bind<&Receiver::expected>(receiver);
  auto variant = Callback<int(std::variant<int, long>)>::bind<&Receiver::variant>(receiver);
  if (boolean(true) != 3 || boolean(false) != 1 || optional(std::optional{7}) != 9 || optional(std::nullopt) != 1 ||
      expected(std::expected<int, int>{9}) != 11 || expected(std::expected<int, int>{std::unexpected(3)}) != 1 ||
      variant(std::variant<int, long>{11L}) != 13 || variant(std::variant<int, long>{13}) != 15)
    return 7;
  const auto add = Callback<void(int)>::bind<&Receiver::add>(receiver);
  add(3);
  const auto reference = Callback<int&()>::bind<&Receiver::reference>(receiver);
  if (&reference() != &receiver.total) return 1;
  reference() = 7;
  const std::array values{1, 2, 3};
  const auto batch = Callback<void(std::span<const int>)>::bind<&Receiver::batch>(receiver);
  batch(values);
  if (receiver.total != 13) return 2;
  int offset = 5;
  auto callback = Callback<int(int)>::from_raw(&raw, &offset);
  if (callback(4) != 9 || c_first(callback.context(), 4) != 9 || c_last(4, callback.context()) != 9) return 3;
  auto copied = callback;
  if (copied != callback) return 4;
  copied.reset();
  if (copied || !callback || callback.stub()(callback.context(), 2) != 7) return 5;
  SelfReset self;
  self.callback = Callback<int(int)>::bind<&SelfReset::invoke>(self);
  auto snapshot = self.callback;
  if (snapshot(11) != 11 || self.callback || self.calls != 1) return 6;
  return 0;
}

union BitUnion {
  unsigned long long value : 64;
};
struct [[gnu::packed]] Misaligned {
  char lead;
  BitUnion bits;
};
union HiddenUnion {
  unsigned : 2;
  int value;
};
static_assert(std::same_as<uarch::flow::CallArg<Misaligned>, Misaligned&&>);
static_assert(std::same_as<uarch::flow::CallArg<HiddenUnion>, HiddenUnion&&>);

union NarrowField {
  unsigned value : 1;
};
struct [[gnu::packed]] MisalignedNarrow {
  char lead;
  NarrowField bits;
};
static_assert(std::same_as<uarch::flow::CallArg<NarrowField>, NarrowField>);
static_assert(std::same_as<uarch::flow::CallArg<MisalignedNarrow>, MisalignedNarrow&&>);
