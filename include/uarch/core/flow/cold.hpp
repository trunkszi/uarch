/** @file @brief Cold call boundaries preserving audited argument passing. */
#pragma once
#include <uarch/core/flow/select.hpp>
#include <uarch/core/layout/register_passable.hpp>
namespace uarch::flow {
[[gnu::cold, gnu::noinline]] inline constexpr void cold_path() noexcept {}
// Clang 21 drops branch weights across bool-returning wrappers. Keep these
// for compatibility and put the hints on the branches in the lazy forms.
constexpr bool likely(bool b) noexcept { return __builtin_expect(b, true); }
constexpr bool unlikely(bool b) noexcept { return __builtin_expect(b, false); }
template <class OnTrue, class OnFalse>
[[gnu::always_inline]] constexpr decltype(auto) branch_likely(bool cond, OnTrue&& on_true, OnFalse&& on_false) noexcept(
    noexcept(cond ? static_cast<OnTrue&&>(on_true)() : static_cast<OnFalse&&>(on_false)())) {
  if (cond) [[likely]]
    return static_cast<OnTrue&&>(on_true)();
  return static_cast<OnFalse&&>(on_false)();
}
template <class OnTrue, class OnFalse>
[[gnu::always_inline]] constexpr decltype(auto) branch_unlikely(bool cond, OnTrue&& on_true, OnFalse&& on_false) noexcept(
    noexcept(cond ? static_cast<OnTrue&&>(on_true)() : static_cast<OnFalse&&>(on_false)())) {
  if (cond) [[unlikely]]
    return static_cast<OnTrue&&>(on_true)();
  return static_cast<OnFalse&&>(on_false)();
}
template <auto Fn, RegisterSelectable... Args>
[[gnu::cold, gnu::noinline]] constexpr decltype(auto) cold_call(Args... args) noexcept(noexcept(Fn(args...))) {
  return Fn(args...);
}
template <class T>
  requires std::is_object_v<std::remove_cvref_t<T>>
using ColdArg = std::conditional_t<layout::RegisterPassable<std::remove_cvref_t<T>> ||
                                       layout::ZeroRegisterCapability<std::remove_cvref_t<T>>,
                                   std::remove_cvref_t<T>, const std::remove_cvref_t<T>&>;
namespace detail {
template <auto Fn, class... Params>
[[gnu::cold, gnu::noinline]] constexpr decltype(auto) cold_trampoline(Params... params) noexcept(noexcept(Fn(params...))) {
  return Fn(params...);
}
// Test one argument at a time so a mutable reference does not force
// unrelated register arguments onto the stack.
template <auto Fn, class... Args>
struct ColdCall {
  template <std::size_t I, std::size_t... J>
  static consteval bool needs_reference(std::index_sequence<J...>) {
    return std::is_lvalue_reference_v<Args...[I]> &&
           !std::is_invocable_v<decltype(Fn), std::conditional_t<I == J, std::remove_cvref_t<Args>, Args&>...>;
  }
  template <std::size_t I>
  using Param = std::conditional_t<needs_reference<I>(std::index_sequence_for<Args...>{}), Args...[I], ColdArg<Args...[I]>>;
  template <std::size_t... I>
  static constexpr auto target(std::index_sequence<I...>) noexcept {
    return &cold_trampoline<Fn, Param<I>...>;
  }
  static constexpr auto invoke = target(std::index_sequence_for<Args...>{});
};
}  // namespace detail
// Register arguments are copied when the target accepts both lvalues and
// rvalues (e.g. auto&& or overloads for int& and const int&).
template <auto Fn, class... Args>
[[gnu::always_inline]] constexpr decltype(auto) cold_invoke(Args&&... args) noexcept(
    noexcept(detail::ColdCall<Fn, Args...>::invoke(args...))) {
  return detail::ColdCall<Fn, Args...>::invoke(args...);
}
}  // namespace uarch::flow
