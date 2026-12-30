#include <uarch/arch/tier.hpp>
using namespace uarch::arch;
static_assert(uarch::layout::RegisterPassable<Tier>);
static_assert(!std::is_default_constructible_v<Tier> && !std::is_trivially_copyable_v<Tier>);
constexpr uarch::arch::Tier mint(uarch::tiers::TierId id) {
  using namespace uarch::arch;
  switch (id) {
    case uarch::tiers::TierId::Scalar:
      return Tier(Scalar{});
    case uarch::tiers::TierId::X86V3:
      return Tier(X86V3::assume_supported(unchecked_tag));
    case uarch::tiers::TierId::X86V3SlowPdep:
      return Tier(X86V3SlowPdep::assume_supported(unchecked_tag));
    case uarch::tiers::TierId::X86V4:
      return Tier(X86V4::assume_supported(unchecked_tag));
    case uarch::tiers::TierId::Aarch64Neon:
      return Tier(Aarch64Neon::assume_supported(unchecked_tag));
  }
  std::abort();
}
constexpr bool check() {
  for (auto id : uarch::tiers::detail::kTierIds) {
    auto tier = mint(id);
    auto found = tier.dispatch([]<Arch A>(A) { return A::tier; });
    if (found != id) return false;
  }
  return true;
}
constexpr bool pruned() {
  using enum uarch::tiers::TierId;
  constexpr auto base = uarch::tiers::compiled_tier();
  auto visitor = []<Arch A>(A) {
#if defined(__x86_64__)
    static_assert(A::tier != Aarch64Neon);
    static_assert(base != X86V4 || A::tier == X86V4);
    static_assert(base != X86V3 || A::tier != Scalar);
#else
    static_assert(A::tier == Aarch64Neon || base == Scalar);
#endif
    return A::tier;
  };
#if defined(__x86_64__)
  // A znver5 build promotes even a runtime V3 token to V4.
  return mint(Scalar).dispatch_pruned(visitor) == base &&
         mint(X86V3).dispatch_pruned(visitor) == (base == X86V4 ? X86V4 : X86V3) &&
         mint(X86V3SlowPdep).dispatch_pruned(visitor) == (base == X86V4 ? X86V4 : X86V3SlowPdep) &&
         mint(X86V4).dispatch_pruned(visitor) == X86V4;
#else
  return mint(Scalar).dispatch_pruned(visitor) == base;
#endif
}
static_assert(pruned());
static_assert(check());
int main() { return !check(); }
