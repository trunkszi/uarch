#include <cstdio>

#include "shapes.hpp"
int twice(int n) noexcept { return n * 2; }
int main() {
  using namespace cross;
  const auto pair = transform(RegisterPair{UINT64_MAX, 1ULL << 44});
  const auto c = transform_c({17, 21});
  const auto h = transform(HfaPair{1.5, 3.25});
  if (pair.a != (1ULL << 44) + 2 || pair.b != UINT64_MAX - 1 || transform(RegisterSmall{36}).value != 39 || c.a != 21 ||
      c.b != 17 || h.a != 6.5 || h.b != 2.5 || invoke(Delegate::bind<twice>(), 31) != 62 ||
      quotient(uarch::arithmetic::divisor_u64<7>(), UINT64_MAX) != UINT64_MAX / 7 || forward_value({}, 51) != 51 ||
      increment(NonTrivialCopy{4}).value != 5)
    return 1;
  std::puts("RegisterPair\nRegisterSmall\nRegisterCAbi\nHfaPair\nDelegate\nFastDivisorU64\nEmpty\nNonTrivialCopy");
}
