#ifdef HOSTED
#include <uarch/uarch.hpp>
#else
#include <uarch/primitives.hpp>
#endif
int main(int argc, char**) {
#ifdef HOSTED
  auto* volatile entry = &uarch::detect::detect;
  if (!entry) return 1;
#endif
  return uarch::arithmetic::divisor_u64<3>().div_branchless(static_cast<unsigned>(argc) + 2) != 1;
}
