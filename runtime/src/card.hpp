// Memory card image on the host (runtime/src/sdk/card.cpp). Game thread only, after open().
#pragma once

#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace gatcha {

class MemoryCard {
public:
  // Opens a raw image, creating a formatted 16 Mbit one (251 blocks) if the file does not exist. An
  // existing file that is not a raw image is reported and left alone.
  bool open(const std::string& path, std::string& error);
  bool present() const { return !image_.empty(); }
  uint32_t megabits() const { return uint32_t(image_.size() >> 17); }

  bool read(uint32_t address, uint8_t* out, uint32_t size) const;
  bool write(uint32_t address, const uint8_t* data, uint32_t size);
  bool erase(uint32_t address);  // the 8 KiB sector that contains `address`

  static bool valid_size(uint64_t bytes);
  static std::vector<uint8_t> formatted(uint32_t mbit);

private:
  bool store(uint32_t address, uint32_t size);
  std::vector<uint8_t> image_;
  std::fstream file_;
};

}  // namespace gatcha
