#include "langpack.hpp"

#include "disc.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace gatcha {
namespace {

using Bytes = std::vector<uint8_t>;
constexpr const char* kNames[2][2] = {{"afs_data.afs", "poq_adx_usa.afs"}, {"afs_data.afs", "poq_adx.afs"}};
constexpr uint32_t kNamesPointer = 0x7FFF8;

uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
template <typename T>
void put(Bytes& out, T v) {
  for (size_t i = 0; i < sizeof v; ++i)
    out.push_back(uint8_t(v >> (8 * i)));
}

struct Archive {
  uint64_t start = 0;
  Bytes toc, names;
  uint32_t count() const { return uint32_t(toc.size() / 8); }
  uint32_t offset(uint32_t i) const { return le32(&toc[i * 8]); }
  uint32_t size(uint32_t i) const { return le32(&toc[i * 8 + 4]); }
};

}  // namespace

void make_language_packs(const std::string& one, const std::string& other, const std::string& folder, Progress& progress) {
  Disc discs[2];
  std::string error;
  const fs::path out_folder(reinterpret_cast<const char8_t*>(folder.c_str()));
  std::error_code ec;
  const auto finish = [&](bool ok, const std::string& why = {}) {
    if (!ok)
      progress.fail(why);
    for (const char* l : {"en", "ja"})
      fs::remove(out_folder / (std::string(l) + ".tmp"), ec);
    progress.ok = ok;
    progress.finished = true;
  };
  if (!discs[0].open(one, error) || !discs[1].open(other, error))
    return finish(false, error);
  const auto japanese = [](const Disc& d) { return std::memcmp(d.boot().data(), "GG4J08", 6) == 0; };
  if (japanese(discs[0]) == japanese(discs[1]))
    return finish(false, japanese(discs[0]) ? "Both discs are the Japanese version. The USA one is needed too."
                                            : "Both discs are the USA version. The Japanese one is needed too.");
  const Disc* disc[2] = {&discs[japanese(discs[0]) ? 1 : 0], &discs[japanese(discs[0]) ? 0 : 1]};  // USA, Japan

  Archive archive[2][2];
  for (int l = 0; l < 2; ++l)
    for (int a = 0; a < 2; ++a) {
      const Disc::FstFile* f = disc[l]->file(kNames[l][a]);
      Archive& x = archive[l][a];
      Bytes head(8), pointer(8);
      if (!f)
        return finish(false, std::string("The disc has no ") + kNames[l][a]);
      x.start = f->start;
      if (!disc[l]->read(x.start, head, error) || std::memcmp(head.data(), "AFS", 3) != 0 || le32(&head[4]) > 65535)
        return finish(false, std::string(kNames[l][a]) + " is damaged. " + error);
      x.toc.resize(size_t(le32(&head[4])) * 8);
      if (!disc[l]->read(x.start + 8, x.toc, error) || !disc[l]->read(x.start + kNamesPointer, pointer, error))
        return finish(false, error);
      x.names.resize(std::min(le32(&pointer[4]), 1u << 20));
      if (!disc[l]->read(x.start + le32(&pointer[0]), x.names, error))
        return finish(false, error);
    }
  for (int a = 0; a < 2; ++a)
    if (archive[0][a].count() != archive[1][a].count())
      return finish(false, "The two discs do not have the same files.");

  // Compared and copied in one pass: the files that differ go at once to a temporary of each language.
  fs::create_directories(out_folder, ec);
  std::ofstream data[2];
  for (int l = 0; l < 2; ++l) {
    data[l].open(out_folder / (std::string(l ? "ja" : "en") + ".tmp"), std::ios::binary);
    if (!data[l])
      return finish(false, "Cannot write in " + folder);
  }
  struct Entry {
    uint32_t index, size;
    uint64_t at;
  };
  std::vector<Entry> files[2][2];
  uint64_t length[2] = {0, 0};
  progress.total = int(archive[0][0].count() + archive[0][1].count()) + 200;
  Bytes bytes[2];
  for (int a = 0; a < 2; ++a)
    for (uint32_t i = 0; i < archive[0][a].count(); ++i) {
      if (progress.cancel)
        return finish(false, "Cancelled");
      for (int l = 0; l < 2; ++l) {
        bytes[l].resize(archive[l][a].size(i));
        if (!disc[l]->read(archive[l][a].start + archive[l][a].offset(i), bytes[l], error))
          return finish(false, error);
      }
      if (bytes[0] != bytes[1])
        for (int l = 0; l < 2; ++l) {
          static constexpr char kZeros[32] = {};
          files[l][a].push_back({i, uint32_t(bytes[l].size()), length[l]});
          data[l].write(reinterpret_cast<const char*>(bytes[l].data()), std::streamsize(bytes[l].size()));
          const uint64_t padding = (32 - bytes[l].size() % 32) % 32;
          data[l].write(kZeros, std::streamsize(padding));
          length[l] += bytes[l].size() + padding;
        }
      ++progress.done;
    }

  for (int l = 0; l < 2; ++l) {
    data[l].close();
    const std::string name = l ? "ja" : "en";
    if (!data[l])
      return finish(false, "Not enough disk space for the language packs (400 MB).");
    std::vector<std::pair<std::string, Bytes>> chunks;
    const auto add = [&](const std::string& n, std::span<const uint8_t> s) { chunks.emplace_back(n, Bytes(s.begin(), s.end())); };
    add("boot", disc[l]->boot());
    add("bi2", disc[l]->bi2());
    add("dol", disc[l]->dol());
    add("fst", disc[l]->fst());
    size_t total = 0;
    for (int a = 0; a < 2; ++a) {
      add("toc" + std::to_string(a), archive[l][a].toc);
      add("names" + std::to_string(a), archive[l][a].names);
    }
    for (const auto& c : chunks)
      total += c.second.size();
    const uint64_t index = 16 + 32 * (chunks.size() + 2) + total;
    const uint64_t body = (index + 16 * (files[l][0].size() + files[l][1].size()) + 2047) & ~2047ull;
    for (int a = 0; a < 2; ++a) {
      Bytes rows;
      for (const Entry& e : files[l][a])
        put(rows, e.index), put(rows, e.size), put(rows, body + e.at);
      chunks.emplace_back("files" + std::to_string(a), std::move(rows));
    }
    Bytes head;
    for (const char c : std::string("GFPACK01"))
      head.push_back(uint8_t(c));
    put(head, uint32_t(chunks.size()));
    put(head, uint32_t(0));
    uint64_t at = 16 + 32 * chunks.size();
    for (const auto& [n, b] : chunks) {
      for (size_t i = 0; i < 16; ++i)
        head.push_back(i < n.size() ? uint8_t(n[i]) : 0);
      put(head, at);
      put(head, uint64_t(b.size()));
      at += b.size();
    }
    for (const auto& c : chunks)
      head.insert(head.end(), c.second.begin(), c.second.end());
    head.resize(body);
    const fs::path partial = out_folder / (name + ".gfpack.tmp");
    {
      std::ofstream out(partial, std::ios::binary);
      out.write(reinterpret_cast<const char*>(head.data()), std::streamsize(head.size()));
      std::ifstream in(out_folder / (name + ".tmp"), std::ios::binary);
      out << in.rdbuf();
      if (!out.flush())
        return finish(false, "Not enough disk space for the language packs (400 MB).");
    }
    fs::rename(partial, out_folder / (name + ".gfpack"), ec);
    if (ec)
      return finish(false, "Cannot write the language pack: " + ec.message());
    progress.done += 100;
  }
  finish(true);
}

}  // namespace gatcha
