/// Laws of BitWord, BitPattern, BitPatch and Bitmap64.
#include <string>

#include "input.hpp"
#include "oracle_detail/bit_laws.hpp"

namespace {
using namespace qualification;

void check_bitmap_text(Report& report, std::string_view text) {
  std::uint64_t value = 0;
  bool valid = text.size() <= 64;
  for (const char digit : text) {
    valid = valid && (digit == '0' || digit == '1');
    value = value << 1 | static_cast<std::uint64_t>(digit == '1');
  }
  const auto parsed = bits::Bitmap64::try_from_string(text);
  report.expect(parsed.has_value() == valid && (!parsed || parsed->raw() == value), "bitmap text", text.size());
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  Input input{{data, size}};
  Report report;
  check_bitmap_text(report, input.text());
  do {
    const auto random = input.word(), x = input.word(), y = input.word(), choices = input.raw<std::uint64_t>();
    check_bit_laws(report, random, x, y, choices);
  } while (!input.empty());
  finish(report);
  return 0;
}
