// expected-error: misaligned union bitfield
#include <uarch/core/flow/delegate.hpp>
union Bits {
  unsigned long long value : 64;
};
struct [[gnu::packed]] Record {
  char head;
  Bits bits;
};
static_assert(std::is_same_v<uarch::flow::CallArg<Record>, Record>, "misaligned union bitfield");
