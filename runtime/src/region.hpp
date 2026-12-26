// The runtime is built once per version of the game: USA (GG4E08) and Japan (GG4J08, GATCHA_JAPAN).
// Sources name addresses of the USA executable; GA() and SO() give the ones of the version being
// built, from the map that tools/region/regionmap.py makes by aligning the two executables. An address
// without an equivalent is a compile error.
#pragma once

#include <cstdint>
#include <iterator>

namespace gatcha::region {

struct Segment {
  uint32_t first, last;
  int32_t difference;
};

#if GATCHA_JAPAN
inline constexpr Segment kMap[] = {
#include "../region/gg4j08_map.inc"
};
inline constexpr char kDiscId[] = "GG4J08";
inline constexpr char kLanguage[] = "ja";
inline constexpr uint32_t kSmallData = 0x8043A6E0u;  // r13

constexpr uint32_t game(uint32_t usa) {
  size_t low = 0, high = std::size(kMap);
  while (low < high) {
    const size_t mid = (low + high) / 2;
    if (kMap[mid].last < usa)
      low = mid + 1;
    else
      high = mid;
  }
  if (low == std::size(kMap) || usa < kMap[low].first)
    throw "address without an equivalent in the Japanese version";
  return usa + uint32_t(kMap[low].difference);
}
#else
inline constexpr char kDiscId[] = "GG4E08";
inline constexpr char kLanguage[] = "en";
inline constexpr uint32_t kSmallData = 0x8043B5A0u;
constexpr uint32_t game(uint32_t usa) { return usa; }
#endif

// Offset from r13 (small data area) of a USA offset.
constexpr int32_t small(int32_t usa) { return int32_t(game(0x8043B5A0u + uint32_t(usa)) - kSmallData); }
consteval uint32_t game_address(uint32_t usa) { return game(usa); }
consteval int32_t small_offset(int32_t usa) { return small(usa); }

}  // namespace gatcha::region

#define GA(usa) (::gatcha::region::game_address(usa))
#define SO(usa) (::gatcha::region::small_offset(usa))
