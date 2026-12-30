#include <uarch/arch/token.hpp>
#include <uarch/core/layout/assertions.hpp>
struct Record {
#ifdef POINTER
  const char* value;
#else
  std::uint64_t value;
#endif
};
static_assert((uarch::layout::assert_zero_copy_safe<Record>(), true));
#ifdef FORGE
uarch::arch::X86V3 permit;
#else
uarch::arch::Scalar permit;
#endif
