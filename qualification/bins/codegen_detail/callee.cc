#include "shapes.hpp"
namespace cross {
RegisterPair transform(RegisterPair x) { return {x.b + 2, x.a - 1}; }
RegisterSmall transform(RegisterSmall x) { return {x.value + 3}; }
RegisterCAbi transform_c(RegisterCAbi x) { return {x.b, x.a}; }
HfaPair transform(HfaPair x) { return {x.b * 2, x.a + 1}; }
int invoke(Delegate d, int n) { return d(n); }
std::uint64_t quotient(FastDivisorU64 d, std::uint64_t n) { return d.div_branchless(n); }
int forward_value(Empty, int n) { return n; }
NonTrivialCopy increment(NonTrivialCopy x) { return NonTrivialCopy(x.value + 1); }
}  // namespace cross
