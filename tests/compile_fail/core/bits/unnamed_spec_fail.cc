// expected-error: unnamed bitfield
#include <uarch/core/bits/bit_word.hpp>
struct Spec {
  using Word = unsigned;
  unsigned : 1;
  [[= uarch::bits::Flag{0}]] bool flag;
};
static_assert(sizeof(uarch::bits::BitWord<Spec>) == sizeof(unsigned));
