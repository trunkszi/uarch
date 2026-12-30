#pragma once
#include <iterator>
#include <ranges>
#include <tuple>
#include <utility>
namespace uarch::views {
template <std::ranges::forward_range V>
  requires std::ranges::view<V>
class EnumerateView : public std::ranges::view_interface<EnumerateView<V>> {
  V base_{};

 public:
  EnumerateView()
    requires std::default_initializable<V>
  = default;
  constexpr explicit EnumerateView(V v) : base_(std::move(v)) {}

 private:
  template <class Base>
  class Iterator {
    std::ranges::iterator_t<Base> current_{};
    std::ranges::range_difference_t<Base> index_{0};

   public:
    using difference_type = std::ranges::range_difference_t<Base>;
    using value_type = std::tuple<difference_type, std::ranges::range_value_t<Base>>;
    using iterator_concept = std::forward_iterator_tag;
    Iterator() = default;
    constexpr Iterator(std::ranges::iterator_t<Base> it, difference_type i) : current_(it), index_(i) {}
    constexpr auto operator*() const {
      return std::tuple<difference_type, std::ranges::range_reference_t<Base>>(index_, *current_);
    }
    constexpr Iterator& operator++() {
      ++current_;
      ++index_;
      return *this;
    }
    constexpr Iterator operator++(int) {
      auto old = *this;
      ++*this;
      return old;
    }
    friend constexpr bool operator==(const Iterator& a, const Iterator& b) { return a.current_ == b.current_; }
    [[nodiscard]] constexpr const auto& base() const { return current_; }
  };
  template <class Base>
  class Sentinel {
    std::ranges::sentinel_t<Base> end_{};

   public:
    Sentinel() = default;
    constexpr explicit Sentinel(std::ranges::sentinel_t<Base> end) : end_(end) {}
    friend constexpr bool operator==(const Iterator<Base>& it, const Sentinel& s) { return it.base() == s.end_; }
  };

 public:
  using iterator = Iterator<V>;
  using sentinel = Sentinel<V>;
  constexpr auto begin() { return iterator(std::ranges::begin(base_), 0); }
  constexpr auto end() { return sentinel(std::ranges::end(base_)); }
  constexpr auto begin() const
    requires std::ranges::forward_range<const V>
  {
    return Iterator<const V>(std::ranges::begin(base_), 0);
  }
  constexpr auto end() const
    requires std::ranges::forward_range<const V>
  {
    return Sentinel<const V>(std::ranges::end(base_));
  }
};
struct EnumerateClosure : std::ranges::range_adaptor_closure<EnumerateClosure> {
  template <std::ranges::viewable_range R>
    requires std::ranges::forward_range<R>
  constexpr auto operator()(R&& r) const {
    return EnumerateView<std::views::all_t<R>>(std::views::all(std::forward<R>(r)));
  }
};
inline constexpr EnumerateClosure enumerate{};
}  // namespace uarch::views
