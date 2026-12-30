#include <uarch/detect/policy.hpp>
namespace detect_fixture {
uarch::detect::Snapshot IntelV4();
void Identify(uarch::detect::Snapshot&, std::string_view, std::uint32_t);
}  // namespace detect_fixture
int main() {
  using namespace uarch::detect;
  for (auto entry : std::array<std::pair<std::string_view, std::uint32_t>, 3>{
           {{"AuthenticAMD", 0x00800f10}, {"AuthenticAMD", 0x00600f01}, {"HygonGenuine", 0x00900f10}}}) {
    auto source = detect_fixture::IntelV4();
    detect_fixture::Identify(source, entry.first, entry.second);
    if (quirks::pdep_cost(source) != quirks::PdepCost::Slow ||
        classify(source, {WidePolicy::Allow512, UnknownPdep::AssumeFast}) != uarch::tiers::TierId::X86V3SlowPdep)
      return 1;
    source.signature.ecx |= 1U << 31;
    if (quirks::pdep_cost(source) != quirks::PdepCost::Slow) return 2;
  }
  for (auto signature : std::array<std::uint32_t, 3>{0x00a00f10, 0x00b00f10, 0x00c00f10}) {
    auto source = detect_fixture::IntelV4();
    detect_fixture::Identify(source, "AuthenticAMD", signature);
    if (quirks::pdep_cost(source) != quirks::PdepCost::Fast) return 3;
  }
  auto source = detect_fixture::IntelV4();
  detect_fixture::Identify(source, "GenuineIntel", 0x00050650);
  if (!quirks::avoid_wide(source) || classify(source, {WidePolicy::Allow512}) != uarch::tiers::TierId::X86V3) return 4;
  source = detect_fixture::IntelV4();
  source.signature.ecx |= 1U << 31;
  if (quirks::pdep_cost(source) != quirks::PdepCost::Unknown || classify(source) != uarch::tiers::TierId::X86V3SlowPdep)
    return 5;
  if (classify(source, {WidePolicy::Max256, UnknownPdep::AssumeFast}) != uarch::tiers::TierId::X86V3) return 6;
  if (classify(source, {WidePolicy::Allow512, UnknownPdep::AssumeFast}) != uarch::tiers::TierId::X86V4) return 9;
  detect_fixture::Identify(source, "UnknownCPU!!", 0);
  source.signature.ecx &= ~(1U << 31);
  if (quirks::pdep_cost(source) != quirks::PdepCost::Unknown) return 7;
  for (auto signature : std::array<std::uint32_t, 2>{0x00000f10, 0x00400f00}) {
    detect_fixture::Identify(source, "GenuineIntel", signature);
    if (quirks::pdep_cost(source) != quirks::PdepCost::Fast) return 8;
  }
  for (unsigned model = 0; model <= 255; ++model) {
    auto id = encode_family_model(6, model);
    if (!id) return 10;
    detect_fixture::Identify(source, "GenuineIntel", *id);
    bool avoid = model == 0x55 || model == 0x6a || model == 0x6c || model == 0x7d || model == 0x7e || model == 0x8c ||
                 model == 0x8d || model == 0xa7;
    bool prefer = model == 0x8f || model == 0xcf || model == 0xad || model == 0xae;
    if (quirks::avoid_wide(source) != avoid || quirks::prefer_wide(source) != prefer) return 11;
    if ((classify(source, {WidePolicy::Auto}) == uarch::tiers::TierId::X86V4) != prefer ||
        (classify(source, {WidePolicy::Allow512}) == uarch::tiers::TierId::X86V4) == avoid)
      return 12;
    source.signature.ecx |= 1U << 31;
    if (quirks::prefer_wide(source) ||
        classify(source, {WidePolicy::Auto, UnknownPdep::AssumeFast}) != uarch::tiers::TierId::X86V3)
      return 13;
    source.signature.ecx &= ~(1U << 31);
  }
  for (auto family : {24U, 25U, 26U}) {
    auto id = encode_family_model(family, 0x55);
    if (!id) return 14;
    detect_fixture::Identify(source, "AuthenticAMD", *id);
    if (quirks::avoid_wide(source) || quirks::prefer_wide(source) != (family >= 25)) return 15;
    source.signature.ecx |= 1U << 31;
    if (quirks::prefer_wide(source)) return 16;
    source.signature.ecx &= ~(1U << 31);
  }
  if (quirks::prefer_wide(Snapshot{})) return 17;
  return 0;
}
