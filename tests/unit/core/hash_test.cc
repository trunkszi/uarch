#include <array>
#include <uarch/core/hash.hpp>
using namespace uarch::hash;
static_assert(fnv1a64("") == kFnv1a64OffsetBasis);
static_assert(fnv1a64_literal("hello") == 0xa430d84680aabd0bULL);
static_assert(fnv1a64_extend(fnv1a64("he"), "llo") == fnv1a64("hello"));
constexpr std::array<std::uint8_t, 3> kHigh{0, 128, 255};
constexpr std::array<std::byte, 3> kBytes{std::byte{0}, std::byte{128}, std::byte{255}};
static_assert(fnv1a64(kHigh) == fnv1a64(kBytes));
static_assert(fnv1a64_literal("a\0b") == fnv1a64(std::string_view{"a\0b", 3}));
namespace {
constexpr auto input = [] {
  std::array<std::uint8_t, 32> bytes{};
  for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::uint8_t>(i * 131 + 255);
  bytes[6] = 0;
  return bytes;
}();
constexpr auto oracle = []() consteval {
  std::array<std::uint64_t, input.size() + 1> hashes{};
  for (std::size_t i = 0; i < hashes.size(); ++i) hashes[i] = fnv1a64(std::span{input}.first(i));
  return hashes;
}();

template <class View>
bool check(View bytes, std::uint64_t expected) {
  if (fnv1a64(bytes) != expected) return false;
  for (std::size_t split = 0; split <= bytes.size(); ++split) {
    auto prefix = fnv1a64(View{bytes.data(), split});
    if (fnv1a64_extend(prefix, View{bytes.data() + split, bytes.size() - split}) != expected) return false;
  }
  return true;
}
}  // namespace
int main() {
  if (fnv1a64("hello") != 0xa430d84680aabd0bULL) return 1;
  std::array<std::uint8_t, input.size()> bytes{};
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    volatile auto value = input[i];
    bytes[i] = value;
  }
  for (std::size_t n = 0; n <= bytes.size(); ++n) {
    const std::span<const std::uint8_t> view{bytes.data(), n};
    if (!check(view, oracle[n]) || !check(std::as_bytes(view), oracle[n]) ||
        !check(std::string_view{reinterpret_cast<const char*>(bytes.data()), n}, oracle[n]))
      return 1;
  }
}
