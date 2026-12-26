#include "gamedata.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace gatcha {
namespace {

constexpr uint32_t kNamesPointer = 0x7FFF8;  // in an AFS archive: position and size of its name table
constexpr uint32_t kFirstEntry = 0x80000;
constexpr const char* kLanguageCode[] = {"en", "ja"};
constexpr const char* kArchives[2][2] = {{"afs_data.afs", "poq_adx_usa.afs"}, {"afs_data.afs", "poq_adx.afs"}};

uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
uint64_t le64(const uint8_t* p) { return le32(p) | uint64_t(le32(p + 4)) << 32; }
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
void put_le32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i)
    p[i] = uint8_t(v >> (8 * i));
}
void put_be32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i)
    p[i] = uint8_t(v >> (24 - 8 * i));
}

}  // namespace

bool GameData::load_pack(const std::string& path, Language l, std::string& error) {
  auto pack = std::make_unique<Pack>();
  const std::filesystem::path file(reinterpret_cast<const char8_t*>(path.c_str()));
  std::error_code ec;
  const uint64_t length = std::filesystem::file_size(file, ec);
  if (ec)
    return true;  // no pack: not an error
  pack->file.open(file, std::ios::binary);
  uint8_t head[16];
  if (!pack->file.read(reinterpret_cast<char*>(head), 16) || std::memcmp(head, "GFPACK01", 8) != 0) {
    error = "not a language pack: " + path;
    return false;
  }
  std::vector<uint8_t> table(size_t(std::min(le32(head + 8), 64u)) * 32);
  pack->file.read(reinterpret_cast<char*>(table.data()), std::streamsize(table.size()));
  const auto chunk = [&](const std::string& name, std::vector<uint8_t>& out) {
    for (size_t i = 0; i + 32 <= table.size(); i += 32) {
      if (std::strncmp(reinterpret_cast<const char*>(&table[i]), name.c_str(), 16) != 0)
        continue;
      const uint64_t at = le64(&table[i + 16]), size = le64(&table[i + 24]);
      if (at > length || size > length - at || size > (64u << 20))
        return false;
      out.resize(size);
      pack->file.seekg(std::streamoff(at));
      return bool(pack->file.read(reinterpret_cast<char*>(out.data()), std::streamsize(size)));
    }
    return false;
  };
  bool ok = chunk("boot", pack->boot) && chunk("bi2", pack->bi2) && chunk("dol", pack->dol) && chunk("fst", pack->fst);
  for (int a = 0; a < 2 && ok; ++a) {
    const std::string n = std::to_string(a);
    ok = chunk("toc" + n, pack->archive[a].toc) && chunk("names" + n, pack->archive[a].names) &&
         chunk("files" + n, pack->archive[a].files);
    const auto& files = pack->archive[a].files;
    for (size_t i = 0; ok && i + 16 <= files.size(); i += 16)
      ok = le64(&files[i + 8]) + le32(&files[i + 4]) <= length;
  }
  if (!ok || pack->boot.size() < 0x440 || pack->bi2.size() < 0x2000) {
    error = "the language pack is damaged or incomplete: " + path;
    return false;
  }
  packs_[l] = std::move(pack);
  return true;
}

// The files of one archive in language `l`: from its pack, or from the image if it is of that language.
bool GameData::archive_of(Language l, int which, Archive& out, std::string& error) {
  Archive image;
  const Disc::FstFile* file = disc_.file(kArchives[disc_language_][which]);
  if (!file) {
    error = std::string("the disc image has no ") + kArchives[disc_language_][which];
    return false;
  }
  std::vector<uint8_t> head(8);
  if (!disc_.read(file->start, head, error))
    return false;
  const uint32_t count = le32(&head[4]);
  if (std::memcmp(head.data(), "AFS", 3) != 0 || count > 65535) {
    error = file->name + ": not an AFS archive";
    return false;
  }
  std::vector<uint8_t> toc(size_t(count) * 8), pointer(8);
  if (!disc_.read(file->start + 8, toc, error) || !disc_.read(file->start + kNamesPointer, pointer, error))
    return false;
  image.entries.resize(count);
  for (uint32_t i = 0; i < count; ++i) {
    Entry& e = image.entries[i];
    e.offset = le32(&toc[i * 8]);
    e.size = le32(&toc[i * 8 + 4]);
    e.source = {Source::kImage, 0, uint64_t(file->start) + e.offset, e.size};
  }
  image.names.resize(std::min(le32(&pointer[4]), 1u << 20));
  if (!disc_.read(file->start + le32(&pointer[0]), image.names, error))
    return false;
  image.present = true;
  if (l == disc_language_) {
    out = std::move(image);
    return true;
  }
  if (!packs_[l])
    return true;  // not available
  const auto& p = packs_[l]->archive[which];
  if (p.toc.size() != size_t(count) * 8) {
    error = "the language pack does not match the disc image";
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    Entry& e = image.entries[i];
    e.offset = le32(&p.toc[i * 8]);
    e.size = le32(&p.toc[i * 8 + 4]);
  }
  for (size_t i = 0; i + 16 <= p.files.size(); i += 16)
    if (const uint32_t n = le32(&p.files[i]); n < count)
      image.entries[n].source = {Source::kPack, uint8_t(l), le64(&p.files[i + 8]), le32(&p.files[i + 4])};
  for (const Entry& e : image.entries)
    if (e.source.size != e.size) {
      error = "the language pack does not match the disc image";
      return false;
    }
  image.names = p.names;
  out = std::move(image);
  return true;
}

uint32_t GameData::add_memory(const std::vector<uint8_t>& bytes) {
  const uint32_t at = uint32_t(memory_.size());
  memory_.insert(memory_.end(), bytes.begin(), bytes.end());
  return at;
}

bool GameData::open(const std::string& image, const std::string& pack_folder, Language text, std::string& error) {
  if (!disc_.open(image, error))
    return false;
  disc_language_ = std::memcmp(disc_.boot().data(), "GG4J08", 6) == 0 ? kJapanese : kEnglish;
  for (int l = 0; l < kLanguages; ++l)
    if (!load_pack(pack_folder + kLanguageCode[l] + ".gfpack", Language(l), error))
      return false;
  Archive archive[2][kLanguages];
  for (int a = 0; a < 2; ++a)
    for (int l = 0; l < kLanguages; ++l)
      if (!archive_of(Language(l), a, archive[a][l], error))
        return false;
  for (int l = 0; l < kLanguages; ++l)
    texts_[l] = voices_[l] = archive[0][l].present;
  if (!texts_[text]) {
    other_version_ = true;
    error = std::string("this disc image is the ") + (disc_language_ == kEnglish ? "USA" : "Japanese") +
            " version and the language pack lang/" + kLanguageCode[text] + ".gfpack is missing";
    return false;
  }
  voice_ = text;
  const auto copy = [](std::span<const uint8_t> s) { return std::vector<uint8_t>(s.begin(), s.end()); };
  if (const Pack* p = packs_[text].get()) {
    boot_ = p->boot, bi2_ = p->bi2, dol_ = p->dol, fst_ = p->fst;
  } else {
    boot_ = copy(disc_.boot()), bi2_ = copy(disc_.bi2()), dol_ = copy(disc_.dol()), fst_ = copy(disc_.fst());
  }

  // Files of the version being run: its file table, with the size of the rebuilt voice archive.
  const uint32_t count = fst_.size() >= 12 ? be32(&fst_[8]) : 0;
  uint32_t start[2] = {0, 0}, voice_entry = 0;
  for (uint32_t i = 1; i < count && size_t(i + 1) * 12 <= fst_.size(); ++i) {
    File f{be32(&fst_[i * 12 + 4]), be32(&fst_[i * 12 + 8]), {}};
    for (size_t c = size_t(count) * 12 + (be32(&fst_[i * 12]) & 0xFFFFFF); c < fst_.size() && fst_[c]; ++c)
      f.name += char(fst_[c]);
    for (int a = 0; a < 2; ++a)
      if (f.name == kArchives[text][a]) {
        start[a] = uint32_t(f.start);
        if (a == 1)
          voice_entry = i;
      }
    files_.push_back(std::move(f));
  }
  if (!start[0] || !start[1]) {
    error = "the file table does not have the two archives of the game";
    return false;
  }

  const auto add = [&](uint64_t at, Source s) {
    if (s.size)
      segments_.push_back({at, s.size, {s, s}, false, 0});
  };
  // Header of an archive: table of files and position of the names.
  const auto add_header = [&](int a, const std::vector<Entry>& entries, uint32_t names_at, const std::vector<uint8_t>& names) {
    std::vector<uint8_t> head(8 + entries.size() * 8), pointer(8);
    std::memcpy(head.data(), "AFS\0", 4);
    put_le32(&head[4], uint32_t(entries.size()));
    for (size_t i = 0; i < entries.size(); ++i) {
      put_le32(&head[8 + i * 8], entries[i].offset);
      put_le32(&head[12 + i * 8], entries[i].size);
    }
    put_le32(&pointer[0], names_at);
    put_le32(&pointer[4], uint32_t(names.size()));
    add(start[a], {Source::kMemory, 0, add_memory(head), uint32_t(head.size())});
    add(start[a] + kNamesPointer, {Source::kMemory, 0, add_memory(pointer), 8});
    add(start[a] + names_at, {Source::kMemory, 0, add_memory(names), uint32_t(names.size())});
  };
  const auto align = [](uint32_t v) { return (v + 2047) & ~2047u; };

  {  // Data: as on the disc of this version.
    const Archive& t = archive[0][text];
    uint32_t end = kFirstEntry;
    for (const Entry& e : t.entries) {
      add(uint64_t(start[0]) + e.offset, e.source);
      end = std::max(end, align(e.offset + e.size));
    }
    add_header(0, t.entries, end, t.names);
  }
  {  // Voices, music and the opening.
    const Archive& t = archive[1][text];
    std::vector<Entry> entries = t.entries;
    // It ends where the data archive begins, so the larger one starts before its place on the disc.
    uint64_t total = kFirstEntry + align(uint32_t(t.names.size()));
    for (size_t i = 0; i < entries.size(); ++i)
      total += align(std::max(archive[1][kEnglish].present ? archive[1][kEnglish].entries[i].size : 0,
                              archive[1][kJapanese].present ? archive[1][kJapanese].entries[i].size : 0));
    if (start[1] < start[0] && start[1] + total > start[0]) {
      start[1] = uint32_t(start[0] - total) & ~0x7FFFu;
      put_be32(&fst_[voice_entry * 12 + 4], start[1]);
      files_[voice_entry - 1].start = start[1];
    }
    uint32_t at = kFirstEntry;
    for (size_t i = 0; i < entries.size(); ++i) {
      Segment s{uint64_t(start[1]) + at, t.entries[i].size, {}, false, uint8_t(text)};
      const bool both = archive[1][kEnglish].present && archive[1][kJapanese].present;
      const Source& mine = t.entries[i].source;
      const Source& other = archive[1][both ? 1 - text : text].entries[i].source;
      const bool movie = std::string(reinterpret_cast<const char*>(&t.names[i * 48])).ends_with(".sfd");
      const bool voice = !movie && (mine.kind == Source::kPack || other.kind == Source::kPack);
      for (int l = 0; l < kLanguages; ++l)
        s.source[l] = voice && l != text ? other : mine;
      s.voice = voice;
      s.size = voice ? std::max(mine.size, other.size) : mine.size;
      entries[i].offset = at;
      entries[i].size = s.size;
      at = align(at + s.size);
      if (s.size)
        segments_.push_back(s);
    }
    add_header(1, entries, at, t.names);
    const uint32_t size = align(at + uint32_t(t.names.size()));
    put_be32(&fst_[voice_entry * 12 + 8], size);
    files_[voice_entry - 1].size = size;
  }
  // The other files (banner) are not read by the game; the image has them if it is of this version.
  if (disc_language_ == text)
    for (const File& f : files_)
      if (f.start != start[0] && f.start != start[1])
        add(f.start, {Source::kImage, 0, f.start, uint32_t(f.size)});
  std::sort(segments_.begin(), segments_.end(), [](const Segment& a, const Segment& b) { return a.start < b.start; });
  for (size_t i = 1; i < segments_.size(); ++i)
    if (segments_[i - 1].start + segments_[i - 1].size > segments_[i].start) {
      error = "the files of the game overlap (damaged image or pack)";
      return false;
    }
  return true;
}

bool GameData::read_source(const Source& s, uint32_t at, uint8_t* out, uint32_t size, std::string& error) const {
  const uint32_t have = at < s.size ? std::min(size, s.size - at) : 0;
  std::memset(out + have, 0, size - have);
  if (have == 0)
    return true;
  switch (s.kind) {
  case Source::kMemory:
    std::memcpy(out, memory_.data() + s.offset + at, have);
    return true;
  case Source::kPack: {
    auto& f = packs_[s.pack]->file;
    f.clear();
    f.seekg(std::streamoff(s.offset + at));
    if (f.read(reinterpret_cast<char*>(out), have))
      return true;
    error = "cannot read the language pack";
    return false;
  }
  case Source::kImage: {
    std::vector<uint8_t> buffer(have);
    if (!disc_.read(s.offset + at, buffer, error))
      return false;
    std::memcpy(out, buffer.data(), have);
    return true;
  }
  case Source::kNone: break;
  }
  return true;
}

const GameData::Segment* GameData::segment_at(uint64_t offset) const {
  auto it = std::upper_bound(segments_.begin(), segments_.end(), offset,
                             [](uint64_t o, const Segment& s) { return o < s.start; });
  return it == segments_.begin() ? nullptr : &*(it - 1);
}

bool GameData::read(uint64_t offset, std::vector<uint8_t>& out, std::string& error) const {
  std::lock_guard lock(mutex_);
  std::memset(out.data(), 0, out.size());
  const Segment* s = segment_at(offset);
  if (!s)
    s = segments_.data();
  for (const uint64_t end = offset + out.size(); s != segments_.data() + segments_.size() && s->start < end; ++s) {
    const uint64_t from = std::max(offset, s->start), to = std::min(end, s->start + s->size);
    if (from >= to)
      continue;
    if (s->voice && from == s->start)
      s->playing = uint8_t(voice_.load(std::memory_order_relaxed));
    if (!read_source(s->source[s->voice ? s->playing : 0], uint32_t(from - s->start), out.data() + (from - offset),
                     uint32_t(to - from), error))
      return false;
  }
  return true;
}

std::string GameData::name_at(uint64_t offset) const {
  for (const File& f : files_)
    if (offset >= f.start && offset < f.start + f.size)
      return f.name;
  return "?";
}

uint64_t GameData::file_start(uint64_t offset) const {
  for (const File& f : files_)
    if (offset >= f.start && offset < f.start + f.size)
      return f.start;
  return 0;
}

}  // namespace gatcha
