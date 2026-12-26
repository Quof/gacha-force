// Memory card in slot A, backed by a raw image file on the host (the same layout as Dolphin's
// MemoryCardA.USA.raw).
//
// Only the five functions of the CARD library that reach the hardware are replaced: probe, mount,
// and the three media operations. Files, directory, allocation table, checksums and formatting stay
// in the game's own translated code, so what ends up in the image is what a real card would hold.
//
// Completion works as on the console: the operation returns at once and its callback(chan, result)
// arrives later as an interrupt, at the next safe point (Guest::card_event).
//
// Offsets of the per-slot control block (0x110 bytes, 803F50E0) come from the replaced functions
// themselves; the instruction that uses each one is cited next to it.
#include "../region.hpp"
#include "sdk.hpp"

#include "../guest.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace gatcha {

namespace {

constexpr uint32_t kSectorSize = 0x2000;
constexpr uint32_t kSegmentSize = 0x200;  // one read (8021DD48)
constexpr uint32_t kPageSize = 0x80;      // one write (8021DE64)
constexpr uint32_t kSystemBlocks = 5;     // header, two directories, two allocation tables

void put16(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 8);
  p[1] = uint8_t(v);
}

// __CARDCheckSum (8021FF50): sum of the 16-bit words and of their complements; 0xFFFF counts as 0.
void checksum(const uint8_t* p, size_t bytes, uint8_t* sum_out, uint8_t* inverse_out) {
  uint16_t sum = 0, inverse = 0;
  for (size_t i = 0; i < bytes; i += 2) {
    const uint16_t w = uint16_t(p[i] << 8 | p[i + 1]);
    sum = uint16_t(sum + w);
    inverse = uint16_t(inverse + uint16_t(~w));
  }
  put16(sum_out, sum == 0xFFFF ? 0 : sum);
  put16(inverse_out, inverse == 0xFFFF ? 0 : inverse);
}

// The random sequence that hides the card's flash ID in the header (VerifyID, 80220294-80220340).
// `header` + 0x0C is the 64-bit format time that seeds it.
template <typename F>
void for_each_serial_byte(const uint8_t* header, F&& f) {
  uint64_t rand = 0;
  for (int i = 0; i < 8; ++i)
    rand = rand << 8 | header[0x0C + i];
  const auto next = [&] { rand = uint64_t(int64_t(rand * 1103515245u + 12345u) >> 16); };
  for (int i = 0; i < 12; ++i) {
    next();
    f(i, uint8_t(rand));
    next();
    rand &= 0x7FFF;
  }
}

}  // namespace

bool MemoryCard::valid_size(uint64_t bytes) {
  // 4 to 128 Mbit, the sizes the CARD library accepts (80220EC4-80220F0C).
  for (uint64_t mbit = 4; mbit <= 128; mbit *= 2)
    if (bytes == mbit << 17)
      return true;
  return false;
}

std::vector<uint8_t> MemoryCard::formatted(uint32_t mbit) {
  const uint32_t bytes = mbit << 17;
  std::vector<uint8_t> image(bytes, 0xFF);
  uint8_t* header = image.data();
  // Serial for an all-zero flash ID, format time 0, and SRAM bias, language and video flags at 0.
  std::memset(header, 0, 0x26);
  for_each_serial_byte(header, [&](int i, uint8_t r) { header[i] = r; });
  put16(header + 0x22, mbit);
  checksum(header, 0x1FC, header + 0x1FC, header + 0x1FE);
  for (uint32_t copy = 0; copy < 2; ++copy) {
    uint8_t* dir = image.data() + (1 + copy) * kSectorSize;
    put16(dir + 0x1FFA, copy);  // update counter: the higher one is current
    checksum(dir, 0x1FFC, dir + 0x1FFC, dir + 0x1FFE);
    uint8_t* fat = image.data() + (3 + copy) * kSectorSize;
    std::memset(fat, 0, kSectorSize);
    put16(fat + 4, copy);
    put16(fat + 6, bytes / kSectorSize - kSystemBlocks);  // free blocks
    put16(fat + 8, kSystemBlocks - 1);                    // last block allocated
    checksum(fat + 4, kSectorSize - 4, fat, fat + 2);
  }
  return image;
}

bool MemoryCard::open(const std::string& path, std::string& error) {
  namespace fs = std::filesystem;
  const fs::path file(reinterpret_cast<const char8_t*>(path.c_str()));
  std::error_code ec;
  if (!fs::exists(file, ec)) {
    if (file.has_parent_path())
      fs::create_directories(file.parent_path(), ec);
    const std::vector<uint8_t> blank = formatted(16);  // 251 blocks
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(blank.data()), std::streamsize(blank.size()));
    if (!out.flush()) {
      error = "cannot create the memory card " + path;
      return false;
    }
    std::printf("[card] new memory card: %s\n", path.c_str());
  }
  std::ifstream in(file, std::ios::binary);
  image_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  if (!valid_size(image_.size())) {
    // Never overwritten: it may be someone's save in another format.
    error = "not a raw memory card image (" + std::to_string(image_.size()) + " bytes): " + path;
    image_.clear();
    return false;
  }
  file_.open(file, std::ios::binary | std::ios::in | std::ios::out);
  if (!file_) {
    error = "cannot write to the memory card " + path;
    image_.clear();
    return false;
  }
  return true;
}

bool MemoryCard::read(uint32_t address, uint8_t* out, uint32_t size) const {
  if (address > image_.size() || size > image_.size() - address)
    return false;
  std::memcpy(out, image_.data() + address, size);
  return true;
}

bool MemoryCard::write(uint32_t address, const uint8_t* data, uint32_t size) {
  if (address > image_.size() || size > image_.size() - address)
    return false;
  std::memcpy(image_.data() + address, data, size);
  return store(address, size);
}

bool MemoryCard::erase(uint32_t address) {
  address &= ~(kSectorSize - 1);
  if (address >= image_.size())
    return false;
  std::memset(image_.data() + address, 0xFF, kSectorSize);
  return store(address, kSectorSize);
}

// Straight to the file: the game may be closed at any moment.
bool MemoryCard::store(uint32_t address, uint32_t size) {
  file_.clear();
  file_.seekp(std::streamoff(address));
  file_.write(reinterpret_cast<const char*>(image_.data() + address), std::streamsize(size));
  return bool(file_.flush());
}

namespace sdk {
namespace {

enum : uint32_t { kReady = 0, kBusy = 0xFFFFFFFFu, kNoCard = 0xFFFFFFFDu, kIoError = 0xFFFFFFFBu, kFatal = 0xFFFFFF80u };

uint32_t block_of(uint32_t chan) { return GA(0x803F50E0u) + chan * 0x110u; }  // 80221668-80221674

bool present(Guest& g, uint32_t chan) { return chan == 0 && g.card().present(); }

// s32 CARDProbeEx(s32 chan, s32* memSize, s32* sectorSize) — 80220F58.
void CARDProbeEx(Guest& g) {
  auto& c = g.cpu();
  const uint32_t chan = c.gpr[3], size_ptr = c.gpr[4], sector_ptr = c.gpr[5];
  if (chan >= 2) {
    c.gpr[3] = kFatal;
    return;
  }
  if (!present(g, chan)) {
    c.gpr[3] = kNoCard;
    return;
  }
  if (size_ptr)
    g.write32(size_ptr, g.card().megabits());  // 80221008-8022100C
  if (sector_ptr)
    g.write32(sector_ptr, kSectorSize);
  c.gpr[3] = kReady;
}

// The library checks the header's serial against the flash ID that SRAM remembers for the slot
// (VerifyID, 802202D8-802202FC). On the console the mount stores the inserted card's ID there
// (8022121C-8022130C); here the ID is recovered from the image, so any valid image is accepted.
void store_flash_id(Guest& g, uint32_t chan) {
  uint8_t header[0x20];
  g.card().read(0, header, sizeof header);
  const uint32_t sram = g.call(GA(0x8020523Cu));  // __OSLockSramEx
  uint8_t sum = 0;
  for_each_serial_byte(header, [&](int i, uint8_t r) {
    const uint8_t id = uint8_t(header[i] - r);
    g.write8(block_of(chan) + 0x18u + uint32_t(i), id);  // 8022120C
    g.write8(sram + chan * 12u + uint32_t(i), id);
    sum = uint8_t(sum + id);
  });
  g.write8(sram + 0x26u + chan, uint8_t(~sum));  // 802212FC-80221304
  g.call(GA(0x802055F8u), {1});                      // __OSUnlockSramEx(TRUE)
}

// s32 CARDMountAsync(s32 chan, void* workArea, CARDCallback detach, CARDCallback attach) — 8022161C.
// The original goes through EXI attach, ID, unlock and five asynchronous reads (802210D4). Here the
// block is left as after the last read and __CARDMountCallback (802214E4) verifies the contents and
// calls the game back.
void CARDMountAsync(Guest& g) {
  auto& c = g.cpu();
  const uint32_t chan = c.gpr[3], work = c.gpr[4], detach = c.gpr[5], attach = c.gpr[6];
  if (chan >= 2) {
    c.gpr[3] = kFatal;
    return;
  }
  const uint32_t b = block_of(chan);
  if (g.read32(b + 0x04) == kBusy) {  // 8022167C-80221698
    c.gpr[3] = kBusy;
    return;
  }
  if (!present(g, chan)) {
    g.write32(b + 0x04, kNoCard);  // 80221720-80221730
    c.gpr[3] = kNoCard;
    return;
  }
  uint8_t* dst = g.ptr(work, kSystemBlocks * kSectorSize);
  if (!dst) {
    c.gpr[3] = kFatal;
    return;
  }
  const uint32_t mbit = g.card().megabits();
  g.write32(b + 0x04, kBusy);                              // 802216C8-802216CC
  g.write32(b + 0x80, work);                               // 802216D4
  g.write32(b + 0xC4, detach);                             // 802216D8
  g.write32(b + 0xD0, attach ? attach : GA(0x8021D150u));      // 802216DC-802216F0
  g.write32(b + 0xCC, 0);                                  // 802216F8
  g.write32(b + 0x00, 1);                                  // attached (80221748)
  g.write32(b + 0x84, 0);                                  // 8022175C
  g.write32(b + 0x88, 0);                                  // 80221764
  g.write32(b + 0xDC, 0);                                  // 8022179C
  g.write32(b + 0x108, mbit);                              // EXI ID (80221164)
  g.write16(b + 0x08, uint16_t(mbit));                     // 8022117C
  g.write32(b + 0x0C, kSectorSize);                        // 80221190
  g.write16(b + 0x10, uint16_t((mbit << 17) / kSectorSize));  // 802211AC
  g.write32(b + 0x14, g.read32(GA(0x803AA4E0u)));              // latency (802211B0-802211C0)
  store_flash_id(g, chan);
  g.card().read(0, dst, kSystemBlocks * kSectorSize);
  g.write32(b + 0x24, 6);  // mount step: the callback's increment to 7 means "all read" (8022154C)
  g.card_event(GA(0x802214E4u), chan, kReady);
  c.gpr[3] = kReady;
}

// s32 __CARDReadSegment(s32 chan, CARDCallback callback) — 8021DC60: 512 bytes from the block's
// address (0xB0) to its buffer (0xB4).
void CARDReadSegment(Guest& g) {
  auto& c = g.cpu();
  const uint32_t chan = c.gpr[3], callback = c.gpr[4], b = block_of(chan);
  if (!present(g, chan)) {
    c.gpr[3] = kNoCard;
    return;
  }
  uint8_t* dst = g.ptr(g.read32(b + 0xB4), kSegmentSize);
  const bool ok = dst && g.card().read(g.read32(b + 0xB0), dst, kSegmentSize);
  g.card_event(callback, chan, ok ? kReady : kIoError);
  c.gpr[3] = kReady;
}

// s32 __CARDWritePage(s32 chan, CARDCallback callback) — 8021DD94: 128 bytes from the buffer.
void CARDWritePage(Guest& g) {
  auto& c = g.cpu();
  const uint32_t chan = c.gpr[3], callback = c.gpr[4], b = block_of(chan);
  if (!present(g, chan)) {
    c.gpr[3] = kNoCard;
    return;
  }
  const uint8_t* src = g.ptr(g.read32(b + 0xB4), kPageSize);
  const bool ok = src && g.card().write(g.read32(b + 0xB0), src, kPageSize);
  g.card_event(callback, chan, ok ? kReady : kIoError);
  c.gpr[3] = kReady;
}

// s32 __CARDEraseSector(s32 chan, u32 addr, CARDCallback callback) — 8021DEB0.
void CARDEraseSector(Guest& g) {
  auto& c = g.cpu();
  const uint32_t chan = c.gpr[3], address = c.gpr[4], callback = c.gpr[5];
  if (!present(g, chan)) {
    c.gpr[3] = kNoCard;
    return;
  }
  g.card_event(callback, chan, g.card().erase(address) ? kReady : kIoError);
  c.gpr[3] = kReady;
}

constexpr Native kNatives[] = {
    {"CARDProbeEx", &CARDProbeEx},
    {"CARDMountAsync", &CARDMountAsync},
    {"__CARDReadSegment", &CARDReadSegment},
    {"__CARDWritePage", &CARDWritePage},
    {"__CARDEraseSector", &CARDEraseSector},
};

}  // namespace

std::span<const Native> card_natives() { return kNatives; }

}  // namespace sdk
}  // namespace gatcha
