// The disc the game sees, put together from the player's image and the language packs.
//
// The USA and Japanese discs hold the same files in the same order; about 480 data files, the voices
// and the opening differ. A pack (lang/en.gfpack, lang/ja.gfpack; tools/region/langpack.py) has one
// language's own files, executable and headers, so any of the two images is enough for both languages.
// Without packs, only the language of the image is available.
//
// - Texts and screens (afs_data.afs) are those of the version being run, laid out as on its disc.
// - The voice archive has room for the longer of the two takes of each line, so the voice language can
//   change at any time: a line that has started finishes in the language it began.
#pragma once

#include "disc.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace gatcha {

class GameData {
public:
  enum Language { kEnglish, kJapanese, kLanguages };

  // `text`: the version being run. `pack_folder` ends with a separator.
  bool open(const std::string& image, const std::string& pack_folder, Language text, std::string& error);

  bool voices_available(Language l) const { return voices_[l]; }
  bool text_available(Language l) const { return texts_[l]; }
  // After open failed: the image is good, but of the other version, whose texts are the only ones there are.
  bool other_version() const { return other_version_; }
  void set_voice(Language l) {
    if (voices_[l])
      voice_.store(l, std::memory_order_relaxed);
  }

  // As in Disc, for the version being run.
  std::span<const uint8_t> boot() const { return boot_; }
  std::span<const uint8_t> bi2() const { return bi2_; }
  std::span<const uint8_t> dol() const { return dol_; }
  std::span<const uint8_t> fst() const { return fst_; }
  bool read(uint64_t offset, std::vector<uint8_t>& out, std::string& error) const;
  std::string name_at(uint64_t offset) const;
  uint64_t file_start(uint64_t offset) const;

private:
  struct Pack {
    std::ifstream file;
    std::vector<uint8_t> boot, bi2, dol, fst;
    struct Archive {
      std::vector<uint8_t> toc, names, files;
    } archive[2];
  };
  struct Source {  // where the bytes of a file are
    enum Kind : uint8_t { kNone, kImage, kPack, kMemory } kind = kNone;
    uint8_t pack = 0;
    uint64_t offset = 0;
    uint32_t size = 0;
  };
  struct Entry {
    uint32_t offset = 0, size = 0;  // in the archive, as its table says
    Source source;
  };
  struct Archive {
    bool present = false;
    std::vector<Entry> entries;
    std::vector<uint8_t> names;
  };
  struct Segment {  // of the disc the game sees
    uint64_t start = 0;
    uint32_t size = 0;
    Source source[kLanguages];  // the same one twice, except in voices
    bool voice = false;
    mutable uint8_t playing = 0;  // language the current read of a voice began with
  };

  bool load_pack(const std::string& path, Language l, std::string& error);
  bool archive_of(Language l, int which, Archive& out, std::string& error);
  bool read_source(const Source& s, uint32_t at, uint8_t* out, uint32_t size, std::string& error) const;
  const Segment* segment_at(uint64_t offset) const;
  uint32_t add_memory(const std::vector<uint8_t>& bytes);

  Disc disc_;
  Language disc_language_ = kEnglish;
  std::unique_ptr<Pack> packs_[kLanguages];
  bool voices_[kLanguages]{}, texts_[kLanguages]{}, other_version_ = false;
  std::atomic<int> voice_{kEnglish};
  std::vector<uint8_t> boot_, bi2_, dol_, fst_, memory_;
  std::vector<Segment> segments_;
  struct File {
    uint64_t start = 0, size = 0;
    std::string name;
  };
  std::vector<File> files_;
  mutable std::mutex mutex_;
};

}  // namespace gatcha
