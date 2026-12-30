// expected-error: nontrivial mutable copy
#include <uarch/core/layout/register_passable.hpp>
struct Nontrivial {
  int value;
  Nontrivial(const Nontrivial&) = default;
  Nontrivial(Nontrivial&) {}
};
static_assert(uarch::layout::RegisterPassable<Nontrivial>, "nontrivial mutable copy");
