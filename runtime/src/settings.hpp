// What the F1 menu changes, kept in user/settings.ini (key=value). Bindings are kept by aurora
// (user/input.json).
#pragma once

#include <string>

namespace gatcha {

struct Settings {
  // Display
  bool fullscreen = false;
  bool widescreen = false;    // fill the window, with a wider view
  int window_height = 960;
  int resolution = 0;         // internal, times the original (640x448); 0 = that of the window
  int antialiasing = 1;       // 1 or 4 samples; next start
  int anisotropy = 16;        // next start
  int filter = 0;             // when scaling to the window: 0 smooth, 1 area
  bool vsync = true;
  int frame_rate = 60;        // above 60, frames are added between those of the game; 0 = the display's
  bool show_fps = false;
  // Sound, in percent
  int volume = 100, music = 100, effects = 100;
  bool mute_unfocused = false;
  // Game
  std::string text_language = "en";  // read by the launcher; next start
  std::string voice_language;        // "en", "ja" or empty: as the texts
  bool skip_logos = false;
  bool pause_in_menu = true;
  bool pause_unfocused = false;
  int speed = 100;            // percent
  int fast_forward = 300;     // percent, while its key is held
  int fast_forward_key = 43;  // SDL scancode: Tab
  // Controls
  bool rumble = true;
  int rumble_strength = 50;
  int keyboard_player = 1;    // 1 to 4, 0 = none
  // Files
  std::string disc;           // last disc image chosen by hand
  std::string restore_card;   // backup to put back at the next start

  bool load(const std::string& path);
  bool save() const;

private:
  template <typename F>
  void each(F&& f);
  std::string path_;
};

}  // namespace gatcha
