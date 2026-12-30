/** @file @brief Algebraic laws of words, patterns, patches and bitmaps, checked against per-bit references. */
#pragma once

#include <bit>
#include <cstdint>
#include <meta>
#include <optional>
#include <uarch/core/bits/bit_pattern.hpp>
#include <uarch/core/bits/bit_word.hpp>
#include <uarch/core/bits/bitmap64.hpp>

#include "check.hpp"

namespace qualification {
namespace bits = uarch::bits;

struct PacketSpec {
  using Word = std::uint64_t;
  [[= bits::Flag{0}]] bool active;
  [[= bits::Flag{31}]] bool urgent;
  [[= bits::Field{8, 4}]] std::uint8_t status;
  [[= bits::Field{12, 12}]] std::uint16_t size;
  [[= bits::Field{32, 32}]] std::uint32_t sequence;
};
struct NarrowSpec {
  using Word = std::uint8_t;
  [[= bits::Flag{0}]] bool active;
  [[= bits::Flag{3}]] bool urgent;
  [[= bits::Field{1, 2}]] std::uint8_t status;
  [[= bits::Field{4, 1}]] std::uint8_t size;
  [[= bits::Field{5, 3}]] std::uint8_t sequence;
};

struct BitSpan {
  unsigned low, width;
};
/// The positions repeat the annotations on purpose: the reference must not read them through the library.
struct WordLayout {
  unsigned active, urgent;
  BitSpan status, size, sequence;
};
inline constexpr WordLayout kPacket{0, 31, {8, 4}, {12, 12}, {32, 32}};
inline constexpr WordLayout kNarrow{0, 3, {1, 2}, {4, 1}, {5, 3}};

constexpr std::uint64_t slice(std::uint64_t word, BitSpan span) noexcept {
  std::uint64_t value = 0;
  for (unsigned bit = 0; bit < span.width; ++bit) value |= ((word >> (span.low + bit)) & 1U) << bit;
  return value;
}
constexpr std::uint64_t splice(std::uint64_t word, BitSpan span, std::uint64_t value) noexcept {
  for (unsigned bit = 0; bit < span.width; ++bit) {
    const auto position = std::uint64_t{1} << (span.low + bit);
    word = ((value >> bit) & 1U) != 0 ? word | position : word & ~position;
  }
  return word;
}
constexpr bool fits(std::uint64_t value, BitSpan span) noexcept {
  return std::bit_width(value) <= static_cast<int>(span.width);
}

/// Optional requirements or writes for each member. Two selections can agree, conflict or not overlap.
struct Selection {
  std::optional<bool> active, urgent;
  std::optional<std::uint64_t> status, size;

  /// Values come from a small set, so that equal and different values are both common.
  static constexpr Selection from(std::uint64_t random, const WordLayout& layout) noexcept {
    Selection result;
    if ((random & 1U) != 0) result.active = (random & 2U) != 0;
    if ((random & 4U) != 0) result.urgent = (random & 8U) != 0;
    if ((random & 16U) != 0) result.status = slice(random, {5, 2}) & ((1U << layout.status.width) - 1);
    if ((random & 128U) != 0) result.size = slice(random, {8, 1});
    return result;
  }
  [[nodiscard]] constexpr std::uint64_t mask(const WordLayout& layout) const noexcept {
    std::uint64_t result = 0;
    if (active) result = splice(result, {layout.active, 1}, 1);
    if (urgent) result = splice(result, {layout.urgent, 1}, 1);
    if (status) result = splice(result, layout.status, ~std::uint64_t{0});
    if (size) result = splice(result, layout.size, ~std::uint64_t{0});
    return result;
  }
  [[nodiscard]] constexpr std::uint64_t write(std::uint64_t word, const WordLayout& layout) const noexcept {
    if (active) word = splice(word, {layout.active, 1}, *active);
    if (urgent) word = splice(word, {layout.urgent, 1}, *urgent);
    if (status) word = splice(word, layout.status, *status);
    if (size) word = splice(word, layout.size, *size);
    return word;
  }
  [[nodiscard]] constexpr bool conflicts(const Selection& other) const noexcept {
    return (active && other.active && *active != *other.active) || (urgent && other.urgent && *urgent != *other.urgent) ||
           (status && other.status && *status != *other.status) || (size && other.size && *size != *other.size);
  }
};

template <class Spec>
bits::BitPattern<Spec> make_pattern(const Selection& s) noexcept {
  bits::BitPattern<Spec> result;
  if (s.active) result = *s.active ? result.template flag_set<^^Spec::active>() : result.template flag_clear<^^Spec::active>();
  if (s.urgent) result = *s.urgent ? result.template flag_set<^^Spec::urgent>() : result.template flag_clear<^^Spec::urgent>();
  if (s.status) result = result.template field_eq<^^Spec::status>(*s.status);
  if (s.size) result = result.template field_eq<^^Spec::size>(*s.size);
  return result;
}
template <class Spec>
bits::BitPatch<Spec> make_patch(const Selection& s) noexcept {
  bits::BitPatch<Spec> result;
  if (s.active) result = result.template set_flag<^^Spec::active>(*s.active);
  if (s.urgent) result = result.template set_flag<^^Spec::urgent>(*s.urgent);
  if (s.status) result = result.template set_field<^^Spec::status>(*s.status);
  if (s.size) result = result.template set_field<^^Spec::size>(*s.size);
  return result;
}

template <class Spec, std::meta::info Member>
void check_field(Report& report, std::uint64_t random, BitSpan span, std::uint64_t x, std::uint64_t y) noexcept {
  using Word = bits::BitWord<Spec>;
  const auto word = Word::from_raw(static_cast<typename Spec::Word>(random));
  const std::uint64_t raw = word.raw();
  const auto old = slice(raw, span);
  report.expect(word.template get<Member>() == old, "field get", raw);
  // The reference keeps every other bit, so this also proves that neighbors do not change.
  const auto changed = word.template with<Member>(x);
  report.expect(changed.raw() == splice(raw, span, x), "field with", raw, x);
  report.expect(changed.template with<Member>(x) == changed, "field with is idempotent", raw, x);
  report.expect(changed.template with<Member>(old) == word, "field with restores", raw, x);
  const auto checked = word.template try_with<Member>(x);
  report.expect(checked.has_value() == fits(x, span) && (!checked || *checked == changed), "field try_with", raw, x);
  report.expect(word.template wrapping_add_field<Member>(x).raw() == splice(raw, span, old + x), "field add", raw, x);
  report.expect(word.template wrapping_add_field<Member>(x).template wrapping_add_field<Member>(y) ==
                    word.template wrapping_add_field<Member>(x + y),
                "field add is associative", x, y);
}

template <class Spec>
void check_word(Report& report, const WordLayout& at, std::uint64_t random, std::uint64_t x, std::uint64_t y) noexcept {
  using Word = bits::BitWord<Spec>;
  const auto word = Word::from_raw(static_cast<typename Spec::Word>(random));
  const std::uint64_t raw = word.raw();
  report.expect(Word{word.to_bitset()} == word, "word bitset round trip", raw);
  check_field<Spec, ^^Spec::status>(report, raw, at.status, x, y);
  check_field<Spec, ^^Spec::size>(report, raw, at.size, x, y);
  check_field<Spec, ^^Spec::sequence>(report, raw, at.sequence, x, y);
  report.expect(
      word.template wrapping_add_top_field<^^Spec::sequence>(x) == word.template wrapping_add_field<^^Spec::sequence>(x),
      "top field add", raw, x);
  report.expect(word.template with<^^Spec::status>(x).template with<^^Spec::size>(y) ==
                    word.template with<^^Spec::size>(y).template with<^^Spec::status>(x),
                "distinct fields commute", x, y);

  const bool active = ((raw >> at.active) & 1U) != 0, urgent = ((raw >> at.urgent) & 1U) != 0;
  const auto both = splice(splice(0, {at.active, 1}, 1), {at.urgent, 1}, 1);
  report.expect(word.template test<^^Spec::active>() == active && word.template test<^^Spec::urgent>() == urgent, "flag test",
                raw);
  report.expect(word.template with_flags<^^Spec::active, ^^Spec::urgent>().raw() == (raw | both), "with_flags", raw);
  report.expect(word.template without_flags<^^Spec::active, ^^Spec::urgent>().raw() == (raw & ~both), "without_flags", raw);
  report.expect(word.template all_of<^^Spec::active, ^^Spec::urgent>() == (active && urgent) &&
                    word.template any_of<^^Spec::active, ^^Spec::urgent>() == (active || urgent) &&
                    word.template none_of<^^Spec::active, ^^Spec::urgent>() == (!active && !urgent),
                "flag queries", raw);
}

template <class Spec>
void check_pattern_and_patch(Report& report, const WordLayout& at, std::uint64_t random, std::uint64_t choices) noexcept {
  using Word = bits::BitWord<Spec>;
  const auto a = Selection::from(choices, at), b = Selection::from(choices >> 16, at), c = Selection::from(choices >> 32, at);
  // Half of the words satisfy the first selection, otherwise a match would be rare.
  const auto start = static_cast<typename Spec::Word>(random);
  const auto word = Word::from_raw((choices >> 63) != 0 ? static_cast<typename Spec::Word>(a.write(start, at)) : start);
  const std::uint64_t raw = word.raw();
  const bool ab = !a.conflicts(b), bc = !b.conflicts(c), ac = !a.conflicts(c);

  const auto p = make_pattern<Spec>(a), q = make_pattern<Spec>(b), r = make_pattern<Spec>(c);
  report.expect(p.mask() == a.mask(at) && p.expected() == a.write(0, at), "pattern bits", choices);
  report.expect(p.matches(word) == (a.write(raw, at) == raw), "pattern matches", raw, choices);
  const auto pq = p.try_and(q), qp = q.try_and(p), qr = q.try_and(r);
  report.expect(pq.has_value() == ab && qr.has_value() == bc, "pattern conflicts", choices);
  report.expect(pq == qp, "pattern and is commutative", choices);
  report.expect(p.try_and(p) == p && p.try_and(bits::BitPattern<Spec>{}) == p, "pattern and is idempotent", choices);
  if (pq) report.expect(pq->matches(word) == (p.matches(word) && q.matches(word)), "pattern and is conjunction", raw, choices);
  if (pq && qr) {
    const auto left = pq->try_and(r), right = p.try_and(*qr);
    report.expect(left == right && left.has_value() == ac, "pattern and is associative", choices);
  }

  const auto s = make_patch<Spec>(a), t = make_patch<Spec>(b), u = make_patch<Spec>(c);
  report.expect(s.clear_mask() == a.mask(at) && s.value_bits() == a.write(0, at), "patch bits", choices);
  report.expect(s.apply(word).raw() == a.write(raw, at), "patch apply", raw, choices);
  report.expect(s.apply(s.apply(word)) == s.apply(word) && s.then(s) == s, "patch is idempotent", raw, choices);
  report.expect(s.then(t).apply(word) == t.apply(s.apply(word)), "patch then is ordered", raw, choices);
  report.expect(s.then(t).then(u) == s.then(t.then(u)), "patch then is associative", choices);
  report.expect(s.then(bits::BitPatch<Spec>{}) == s && bits::BitPatch<Spec>{}.then(s) == s, "patch identity", choices);
  const auto st = s.try_and(t);
  report.expect(st.has_value() == ab && st == t.try_and(s), "patch and is commutative", choices);
  if (st) report.expect(*st == s.then(t) && *st == t.then(s), "compatible patches commute", choices);
  report.expect(p.matches(s.apply(word)), "a patched word matches the same pattern", raw, choices);
}

inline void check_bitmap(Report& report, std::uint64_t raw, std::uint64_t other, std::uint32_t index) noexcept {
  using bits::Bitmap64;
  const auto map = Bitmap64::from_raw(raw), second = Bitmap64::from_raw(other);
  std::uint32_t count = 0;
  std::optional<std::uint32_t> lowest, highest, zero, next, previous;
  for (std::uint32_t bit = 0; bit < 64; ++bit) {
    if (((raw >> bit) & 1U) == 0) {
      if (!zero) zero = bit;
      continue;
    }
    ++count;
    if (!lowest) lowest = bit;
    highest = bit;
    if (bit >= index && !next) next = bit;
    if (bit <= index) previous = bit;
  }
  report.expect(map.count() == count && map.is_empty() == (count == 0) && map.is_full() == (count == 64), "bitmap count", raw);
  report.expect(map.lowest_one() == lowest && map.highest_one() == highest && map.lowest_zero() == zero, "bitmap ends", raw);
  report.expect(map.next_one_from(index) == next && map.prev_one_from(index) == previous, "bitmap search", raw, index);
  report.expect(map.lowest_one_bit() == (lowest ? std::uint64_t{1} << *lowest : 0) &&
                    map.highest_one_bit() == (highest ? std::uint64_t{1} << *highest : 0),
                "bitmap end bits", raw);
  report.expect((map & second).raw() == (raw & other) && (map | second).raw() == (raw | other) &&
                    (map ^ second).raw() == (raw ^ other) && (map - second).raw() == (raw & ~other) && (~map).raw() == ~raw,
                "bitmap algebra", raw, other);
  report.expect(~(map & second) == (~map | ~second) && ((map - second) | (map & second)) == map, "bitmap laws", raw, other);
  auto popped = map;
  report.expect(popped.pop_lowest_one() == lowest && popped == (lowest ? map.clear(*lowest) : map), "bitmap pop lowest", raw);
  popped = map;
  report.expect(popped.pop_highest_one() == highest && popped == (highest ? map.clear(*highest) : map), "bitmap pop highest",
                raw);
  const auto bit = index % 64;
  const auto position = std::uint64_t{1} << bit;
  report.expect(map.set(bit).raw() == (raw | position) && map.clear(bit).raw() == (raw & ~position) &&
                    map.toggle(bit).raw() == (raw ^ position) && map.test(bit) == ((raw & position) != 0),
                "bitmap single bit", raw, bit);
  report.expect(Bitmap64::from_bitset(map.to_bitset()) == map, "bitmap bitset round trip", raw);
}

inline void check_bit_laws(Report& report, std::uint64_t random, std::uint64_t x, std::uint64_t y,
                           std::uint64_t choices) noexcept {
  check_word<PacketSpec>(report, kPacket, random, x, y);
  check_word<NarrowSpec>(report, kNarrow, random, x, y);
  check_pattern_and_patch<PacketSpec>(report, kPacket, random, choices);
  check_pattern_and_patch<NarrowSpec>(report, kNarrow, random, choices);
  check_bitmap(report, random, x, static_cast<std::uint32_t>(y % 70));
}
}  // namespace qualification
