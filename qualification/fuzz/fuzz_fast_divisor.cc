/// Invariant divisors, including the branchless forms, compared with hardware division.
#include "input.hpp"
#include "oracle_detail/arithmetic.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  qualification::Input input{{data, size}};
  qualification::Report report;
  const auto divisor = input.word();
  // One divisor with many dividends, as in real use.
  do {
    qualification::check_divisors_near(report, divisor, input.word());
  } while (!input.empty());
  finish(report);
  return 0;
}
