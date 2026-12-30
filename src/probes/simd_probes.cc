#include <uarch/core/simd/vec.hpp>
using namespace uarch::simd;
using Lanes = vec<std::int32_t, 4>;
extern "C" {
#if defined(__x86_64__)
[[gnu::target("avx2,popcnt")]]
#endif
std::uint32_t simd_find_first_set(const std::int32_t* p) {
  return find_first_set(unchecked_load<Lanes>(p) < 0).value_or(UINT32_MAX);
}
std::uint64_t simd_to_bitmask(const std::int32_t* p) { return (unchecked_load<Lanes>(p) < 0).to_bitmask(); }
bool simd_any_of(const std::int32_t* p) { return any_of(unchecked_load<Lanes>(p) < 0); }
bool simd_all_of(const std::int32_t* p) { return all_of(unchecked_load<Lanes>(p) < 0); }
bool simd_none_of(const std::int32_t* p) { return none_of(unchecked_load<Lanes>(p) < 0); }
#if defined(__x86_64__)
[[gnu::target("avx2,popcnt")]]
#endif
std::uint32_t simd_reduce_count(const std::int32_t* p) {
  return reduce_count(unchecked_load<Lanes>(p) < 0);
}
std::uint8_t simd_reduce_or_u8x64(const std::uint8_t* p) { return reduce_or(unchecked_load<vec<std::uint8_t, 64>>(p)); }
#if defined(__x86_64__)
[[gnu::target("avx2,popcnt")]]
#endif
std::int64_t simd_reduce_min_i64x4(const std::int64_t* p) {
  return reduce_min(unchecked_load<vec<std::int64_t, 4>>(p));
}
}
