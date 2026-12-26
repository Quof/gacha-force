// State shared by the main loop (main.cpp) and the F1 menu (menu.cpp). Main thread only.
#pragma once

#include "gamedata.hpp"
#include "guest.hpp"
#include "settings.hpp"

#include <string>
#include <vector>

struct SDL_Window;

namespace gatcha {

constexpr float kTriggerPoint = 0.4f;  // how far a trigger goes to count as pressed

struct App {
  Settings settings;
  Guest* guest = nullptr;
  GameData* data = nullptr;
  SDL_Window* window = nullptr;
  std::string base;          // folder of the program, with a trailing separator
  std::string card_path;
  std::string disc_path;     // image in use
  std::string packs;         // folder of the language packs, with a trailing separator
  std::string backend;
  bool menu_open = false;
  bool focused = true;
  bool fast_forward = false;  // its key is held
  bool restart = false, quit = false;
  int refresh = 0;            // frames to let through although the game is paused, to see a change
  double fps = 0;             // of the game
  double shown_fps = 0;       // on screen, with the added frames

  // Main loop: put the settings into effect.
  void apply_display();       // window, scaling, vsync
  void apply_sound();
  void apply_speed();
  void apply_controls();
  double display_rate() const;  // images per second to show: 60, or more with added frames
  void apply_voice();
  static std::string ask_for_disc();  // the system's window to choose a file; empty if cancelled
  std::vector<std::string> card_backups() const;  // newest first, file names
  std::string backup_card() const;                // empty if there was nothing to do
};

void menu_initialize(App& app);  // style and fonts, once aurora has its ImGui context
void menu_draw(App& app);        // every frame, between aurora_begin_frame and aurora_end_frame
void menu_toggle(App& app, bool open);
void menu_notice(const std::string& text, double seconds = 4.0);

}  // namespace gatcha
