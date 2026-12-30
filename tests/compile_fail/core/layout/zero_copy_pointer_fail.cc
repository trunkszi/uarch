// expected-error: pointer storage
#include <uarch/core/layout/assertions.hpp>
struct Record {
  const char* values[2];
};
static_assert((uarch::layout::assert_zero_copy_safe<Record>(), true));
