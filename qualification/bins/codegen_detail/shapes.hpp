#pragma once
#include <uarch/core/arithmetic/fast_divisor_u64.hpp>
#include <uarch/core/flow/delegate.hpp>
#include <uarch/probes/gate.hpp>
namespace cross {
using namespace uarch::probes;
using Delegate = uarch::flow::Delegate<int(int) noexcept>;
using uarch::arithmetic::FastDivisorU64;
struct Empty {};
struct NonTrivialCopy {
  int value;
  explicit NonTrivialCopy(int x) : value(x) {}
  NonTrivialCopy(const NonTrivialCopy& other) : value(other.value) {}
};
RegisterPair transform(RegisterPair);
RegisterSmall transform(RegisterSmall);
extern "C" RegisterCAbi transform_c(RegisterCAbi);
HfaPair transform(HfaPair);
int invoke(Delegate, int);
std::uint64_t quotient(FastDivisorU64, std::uint64_t);
int forward_value(Empty, int);
NonTrivialCopy increment(NonTrivialCopy);
}  // namespace cross
