// expected-error: unnamed bitfield
#include <uarch/core/layout/no_padding.hpp>
struct Hidden {
  unsigned : 0;
  int value;
};
static_assert((uarch::layout::assert_no_padding<Hidden>(), true));
