#include <cstdio>
#include <uarch/primitives.hpp>

namespace {
using namespace uarch;
struct Fields {
  using Word = std::uint64_t;
  [[= Field{0, 4}]] std::uint8_t low;
};
constexpr auto evaluate(std::uint64_t n) {
  auto x = static_cast<std::uint32_t>(n);
  auto word = BitWord<Fields>::from_raw(n);
  auto v = simd::vec<std::uint32_t, 4>::from_array({x, 7, 2, 11});
  auto d = *FastDivisorU64::try_new((n % 13) + 1);
  char chars[]{'a', static_cast<char>('A' + n % 26)};
  auto ascii = *text::FixedAscii<8>::try_from(std::string_view(chars, 2));
  return std::to_array<std::uint64_t>({divisor_u32<7>().div(x), d.div(n), d.div_branchless(n), d.rem_branchless(n),
                                       word.get<^^Fields::low>(), BitPattern<Fields>{}.field_eq<^^Fields::low>(5).matches(word),
                                       BitPatch<Fields>{}.set_field<^^Fields::low>(9).apply(word).raw(),
                                       Bitmap64::from_raw(n).pop_lowest_one().value_or(64U), (v > 5U).to_bitmask(),
                                       reduce_or(v), reduce_and(v), reduce_min(v), reduce_max(v), ascii.fnv1a64(),
                                       PowerOfTwo<6>::align_down(n), saturating_add(n, std::uint64_t{7})});
}
constexpr std::uint64_t inputs[]{0, 1, 5, 7, 63, 64, UINT32_MAX, UINT64_MAX - 1, UINT64_MAX};
constexpr auto expected = []() consteval {
  std::array<decltype(evaluate(0)), std::size(inputs)> results{};
  for (std::size_t i = 0; i < results.size(); ++i) results[i] = evaluate(inputs[i]);
  return results;
}();
}  // namespace
int main() {
  for (std::size_t i = 0; i < expected.size(); ++i) {
    volatile auto input = inputs[i];
    if (evaluate(input) != expected[i]) return 1;
  }
  std::puts(
      "FastDivisorU32\nFastDivisorU64\nBitWord\nBitPattern\nBitPatch\nBitmap64\nsimd::vec\nFixedAscii\nPowerOfTwo\nsaturating");
}
