/// inplace_vector compared with std::vector, and FixedAscii compared with std::string.
#include <algorithm>
#include <memory>
#include <string>
#include <uarch/core/container/inplace_vector.hpp>
#include <uarch/core/text.hpp>
#include <utility>
#include <vector>

#include "input.hpp"

namespace {
using qualification::Input;
using qualification::Report;

/// Owns heap memory, so AddressSanitizer sees every missing, repeated or early destruction.
class Owner {
  std::unique_ptr<int> value_;

 public:
  Owner() noexcept : Owner(0) {}
  Owner(int value) noexcept : value_(std::make_unique<int>(value)) {}
  Owner(const Owner& other) noexcept : Owner(other.get()) {}
  Owner(Owner&& other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
  Owner& operator=(const Owner& other) noexcept {
    if (this != &other) value_ = std::make_unique<int>(other.get());
    return *this;
  }
  Owner& operator=(Owner&& other) noexcept {
    if (this != &other) value_ = std::exchange(other.value_, nullptr);
    return *this;
  }
  ~Owner() noexcept = default;
  [[nodiscard]] int get() const noexcept { return value_ ? *value_ : -1; }
  friend bool operator==(const Owner& a, const Owner& b) noexcept { return a.get() == b.get(); }
  friend auto operator<=>(const Owner& a, const Owner& b) noexcept { return a.get() <=> b.get(); }
};

constexpr std::size_t kCapacity = 7;
template <class T>
using Model = std::vector<T>;

template <class Vector, class T>
bool same(const Vector& actual, const Model<T>& model) {
  return actual.size() == model.size() && std::ranges::equal(actual, model) && actual.empty() == model.empty() &&
         actual.full() == (model.size() == kCapacity) &&
         std::equal(actual.rbegin(), actual.rend(), model.rbegin(), model.rend());
}

/// Operations that both the full and the freestanding container offer. They must refuse an overflow without a change.
template <class Vector, class T>
void step_shared(Report& report, Vector& actual, Model<T>& model, std::uint8_t operation, Input& input) {
  const auto argument = input.byte();
  const T value{static_cast<int>(argument)};
  const std::size_t count = argument % (kCapacity + 3);
  const bool room = model.size() < kCapacity;
  switch (operation % 8) {
    case 0:
      report.expect((actual.try_push_back(value) != nullptr) == room, "try_push_back", argument);
      if (room) model.push_back(value);
      break;
    case 1:
      report.expect((actual.try_emplace_back(static_cast<int>(argument)) != nullptr) == room, "try_emplace_back", argument);
      if (room) model.push_back(value);
      break;
    case 2:
      if (room) {
        actual.unchecked_emplace_back(static_cast<int>(argument));
        model.push_back(value);
      }
      break;
    case 3:
      report.expect(actual.try_resize(count) == (count <= kCapacity), "try_resize", count);
      if (count <= kCapacity) model.resize(count);
      break;
    case 4:
      // The source is an element of the container that grows.
      if (!model.empty()) {
        report.expect(actual.try_resize(count, *actual.begin()) == (count <= kCapacity), "try_resize with a value", count);
        const T first = model.front();
        if (count <= kCapacity) model.resize(count, first);
      }
      break;
    case 5: {
      const Model<T> source(count, value);
      const auto taken = std::min(count, kCapacity - model.size());
      const auto next = actual.try_append_range(source);
      report.expect(static_cast<std::size_t>(next - source.begin()) == taken, "try_append_range", count, taken);
      model.insert(model.end(), source.begin(), next);
      break;
    }
    case 6:
      actual.clear();
      model.clear();
      break;
    default: {
      // A copy must be independent, and swap must exchange sequences of different lengths.
      auto copy = actual;
      Model<T> copied = model;
      if (copied.size() < kCapacity) {
        copy.unchecked_push_back(value);
        copied.push_back(value);
      }
      report.expect((copy <=> actual) == (copied <=> model) && (copy == actual) == (copied == model), "comparison");
      actual.swap(copy);
      report.expect(same(copy, model), "swap", argument);
      model.swap(copied);
      if ((argument & 1U) != 0) {
        actual = std::move(copy);
        model = copied;
      }
    }
  }
}

/// The checked operations abort on a violated precondition, so only valid arguments reach them.
template <class T>
void step_full(Report& report, uarch::container::inplace_vector<T, kCapacity>& actual, Model<T>& model, std::uint8_t operation,
               Input& input) {
  const auto argument = input.byte();
  const T value{static_cast<int>(argument)};
  const std::size_t position = argument % (model.size() + 1);
  const auto at = [&](auto& sequence, std::size_t index) { return sequence.begin() + static_cast<std::ptrdiff_t>(index); };
  const std::size_t room = kCapacity - model.size();
  switch (operation % 8) {
    case 0:
      if (room != 0) {
        const auto inserted = actual.insert(actual.cbegin() + position, value);
        report.expect(static_cast<std::size_t>(inserted - actual.begin()) == position, "insert position", position);
        model.insert(at(model, position), value);
      }
      break;
    case 1:
      if (room != 0 && !model.empty()) {
        // The inserted value is an element that the insertion moves.
        actual.insert(actual.cbegin() + position, actual.back());
        const T last = model.back();
        model.insert(at(model, position), last);
      }
      break;
    case 2: {
      const auto count = std::min<std::size_t>(input.byte() % 4, room);
      actual.insert(actual.cbegin() + position, count, value);
      model.insert(at(model, position), count, value);
      break;
    }
    case 3: {
      const Model<T> source(std::min<std::size_t>(input.byte() % 4, room), value);
      actual.insert_range(actual.cbegin() + position, source);
      model.insert(at(model, position), source.begin(), source.end());
      break;
    }
    case 4:
      if (position < model.size()) {
        actual.erase(actual.cbegin() + position);
        model.erase(at(model, position));
      }
      break;
    case 5: {
      const auto last = position + input.byte() % (model.size() - position + 1);
      actual.erase(actual.cbegin() + position, actual.cbegin() + last);
      model.erase(at(model, position), at(model, last));
      break;
    }
    case 6:
      if (!model.empty()) {
        const std::size_t count = argument % (kCapacity + 1);
        actual.assign(count, actual.front());
        const T first = model.front();
        model.assign(count, first);
      }
      break;
    default:
      report.expect(erase(actual, value) == std::erase(model, value), "erase by value", argument);
      if (!model.empty()) {
        report.expect(actual.front() == model.front() && actual.back() == model.back() &&
                          actual[position % model.size()] == model[position % model.size()],
                      "element access", position);
        actual.pop_back();
        model.pop_back();
      }
  }
}

template <class T>
void check_vectors(Report& report, Input input) {
  uarch::container::inplace_vector<T, kCapacity> full;
  uarch::container::freestanding::inplace_vector<T, kCapacity> freestanding;
  Model<T> full_model, freestanding_model;
  while (!input.empty()) {
    const auto operation = input.byte();
    if ((operation & 8U) != 0) {
      step_full(report, full, full_model, operation, input);
    } else {
      auto same_arguments = input;
      step_shared(report, full, full_model, operation, same_arguments);
      step_shared(report, freestanding, freestanding_model, operation, input);
    }
    report.expect(same(full, full_model), "inplace_vector state", operation, full.size());
    report.expect(same(freestanding, freestanding_model), "freestanding inplace_vector state", operation, freestanding.size());
  }
}

template <std::size_t N>
void check_ascii(Report& report, std::string_view first, std::string_view second) {
  using Text = uarch::text::FixedAscii<N>;
  const auto is_text = [](char c) { return c > 0; };
  const auto expected = [&](std::string_view text) {
    const auto kept = std::ranges::find_if_not(text.substr(0, N), is_text);
    return std::string{text.begin(), kept};
  };
  const auto a = Text::from_truncating(first), b = Text::from_truncating(second);
  const auto x = expected(first), y = expected(second);
  report.expect(a.as_string_view() == x && a.size() == x.size() && a.is_empty() == x.empty(), "ascii truncation", N,
                first.size());
  report.expect((a == b) == (x == y) && (a <=> b) == (x <=> y), "ascii order", N);
  report.expect(a.fnv1a64() == b.fnv1a64() || x != y, "ascii hash", N);
  const auto strict = Text::try_from(first);
  const bool valid = first.size() <= N && std::ranges::all_of(first, is_text);
  report.expect(strict.has_value() == valid && (!strict || *strict == a), "ascii try_from", N, first.size());
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  Report report;
  const Input input{{data, size}};
  check_vectors<int>(report, input);
  check_vectors<Owner>(report, input);
  // A line break separates two texts. Similar texts reach the comparisons behind an equal first word.
  const auto text = input.text();
  const auto split = std::min(text.find('\n'), text.size());
  const auto first = text.substr(0, split), second = text.substr(std::min(split + 1, text.size()));
  check_ascii<1>(report, first, second);
  check_ascii<7>(report, first, second);
  check_ascii<8>(report, first, second);
  check_ascii<12>(report, first, second);
  check_ascii<16>(report, first, second);
  check_ascii<24>(report, first, second);
  finish(report);
  return 0;
}
