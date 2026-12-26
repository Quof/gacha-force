#include "settings.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <type_traits>

namespace gatcha {
namespace {
std::filesystem::path fs_path(const std::string& s) { return reinterpret_cast<const char8_t*>(s.c_str()); }
}  // namespace

template <typename F>
void Settings::each(F&& f) {
  f("text_language", text_language, 0, 0);  // the launcher looks for it: keep the name
  f("voice_language", voice_language, 0, 0);
  f("fullscreen", fullscreen, 0, 1);
  f("widescreen", widescreen, 0, 1);
  f("window_height", window_height, 240, 4320);
  f("resolution", resolution, 0, 8);
  f("antialiasing", antialiasing, 1, 4);
  f("anisotropy", anisotropy, 1, 16);
  f("filter", filter, 0, 1);
  f("vsync", vsync, 0, 1);
  f("frame_rate", frame_rate, 0, 360);
  f("show_fps", show_fps, 0, 1);
  f("volume", volume, 0, 100);
  f("music", music, 0, 100);
  f("effects", effects, 0, 100);
  f("mute_unfocused", mute_unfocused, 0, 1);
  f("skip_logos", skip_logos, 0, 1);
  f("pause_in_menu", pause_in_menu, 0, 1);
  f("pause_unfocused", pause_unfocused, 0, 1);
  f("speed", speed, 25, 400);
  f("fast_forward", fast_forward, 150, 800);
  f("fast_forward_key", fast_forward_key, 0, 511);
  f("rumble", rumble, 0, 1);
  f("rumble_strength", rumble_strength, 0, 100);
  f("keyboard_player", keyboard_player, 0, 4);
  f("disc", disc, 0, 0);
  f("restore_card", restore_card, 0, 0);
}

bool Settings::load(const std::string& path) {
  path_ = path;
  std::ifstream in(fs_path(path));
  if (!in)
    return false;
  std::map<std::string, std::string> values;
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (const size_t eq = line.find('='); eq != std::string::npos)
      values[line.substr(0, eq)] = line.substr(eq + 1);
  }
  each([&](const char* key, auto& value, int low, int high) {
    const auto it = values.find(key);
    if (it == values.end())
      return;
    using T = std::remove_reference_t<decltype(value)>;
    if constexpr (std::is_same_v<T, std::string>)
      value = it->second;
    else if (char* end = nullptr; !it->second.empty()) {
      const long n = std::strtol(it->second.c_str(), &end, 10);
      if (*end == '\0')
        value = T(std::clamp(n, long(low), long(high)));
    }
  });
  if (antialiasing != 4)
    antialiasing = 1;
  return true;
}

bool Settings::save() const {
  if (path_.empty())
    return false;
  // Written aside and renamed, so a crash cannot leave half a file.
  const auto file = fs_path(path_), temporary = fs_path(path_ + ".tmp");
  const auto write = [this](const std::filesystem::path& to) {
    std::ofstream out(to);
    const_cast<Settings*>(this)->each([&](const char* key, auto& value, int, int) { out << key << '=' << value << '\n'; });
    return bool(out.flush());
  };
  if (!write(temporary))
    return false;
  std::error_code ec;
  std::filesystem::rename(temporary, file, ec);
  if (!ec)
    return true;
  // Someone has it open: written in place.
  const bool ok = write(file);
  std::filesystem::remove(temporary, ec);
  return ok;
}

}  // namespace gatcha
