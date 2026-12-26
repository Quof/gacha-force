// Native runtime of Gatcha Force (docs/RUNTIME-NATIVO.md, 17): main loop.
//
// The launcher (runtime/launcher) loads this library, one per version of the game. It opens the
// player's disc with the language packs (gamedata.hpp), prepares the memory as the IPL and the
// apploader do and runs the translated code in its own thread. The window, aurora, the controllers and
// the F1 menu stay in this one.
//
// Usage: "Gotcha Force" [disc image] [options]
//   --iso FILE        disc image, USA or Japan (default: found next to the program, or asked for)
//   --language en|ja  version to run (default: the one chosen in the menu)
//   --packs FOLDER    language packs (default: lang/ next to the program)
//   --user FOLDER     settings and shader cache (default: user/ next to the program)
//   --card FILE       memory card image for slot A (default: saves/MemoryCardA.USA.raw)
//   --no-card         no memory card
//   --fullscreen
// For tests:
//   --frames N        closes after N frames
//   --guion TEXT      presses: N:BUTTONS[:LENGTH],... (in calls to PADRead, one per frame)
//   --semilla N       fixes the game's randomness, to repeat a demo
//   --avance N        no waits nor vsync until frame N
//   --clock-start N   as if the console had been on for N seconds, to test long sessions
//   --test-background takes keys and gamepads without being the active window
//   --step-at N       from frame N, picture by picture (with --test-background: see F9 and F10)
//   --test-pad ID     a simulated gamepad (vendor:product in hexadecimal, or 0:0) that uses every control in turns
//   --only-between    shows the added frames and not the game's, to look for mistakes
//   --congelar N      stops asking for frames after number N
//   --prueba-parada N MS   stops the main thread for MS milliseconds at frame N
//   --volcado-gx DIR N     keeps the captured and translated FIFO of the first N frames
//   --sin-sonido, --volcado-audio FILE (s16 stereo, 32 kHz)
//   --prueba-alarmas, --prueba-disco, --prueba-fpu, --sin-espera, --console devkit|retail|0xVALUE
#include "app.hpp"
#include "codebuild.hpp"
#include "disc.hpp"
#include "region.hpp"

#include <aurora/aurora.h>
#include <aurora/event.h>
#include <aurora/gfx.h>
#include <aurora/pad.hpp>
#include <dolphin/gx.h>
#include <dolphin/gx/GXAurora.h>
#include <dolphin/pad.h>
#include <dolphin/vi.h>

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <commdlg.h>
#define GATCHA_EXPORT extern "C" __declspec(dllexport)
#else
#define GATCHA_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace fs = std::filesystem;

namespace gatcha {
namespace {

using Clock = std::chrono::steady_clock;

fs::path to_path(const std::string& s) { return reinterpret_cast<const char8_t*>(s.c_str()); }
std::string to_string(const fs::path& p) {
  const std::u8string s = p.u8string();
  return {s.begin(), s.end()};
}

void log_callback(AuroraLogLevel level, const char* module, const char* message, unsigned int len) {
  static constexpr const char* kNames[] = {"DEBUG", "INFO", "WARNING", "ERROR", "FATAL"};
  if (level == LOG_DEBUG)
    return;
  std::fprintf(level >= LOG_ERROR ? stderr : stdout, "[%s %s] %.*s\n",
               size_t(level) < std::size(kNames) ? kNames[level] : "?", module, int(len), message);
  if (level == LOG_FATAL) {
    std::fflush(nullptr);
    std::abort();
  }
}

const char* backend_name(AuroraBackend backend) {
  switch (backend) {
  case BACKEND_D3D11: return "D3D11";
  case BACKEND_D3D12: return "D3D12";
  case BACKEND_METAL: return "Metal";
  case BACKEND_VULKAN: return "Vulkan";
  case BACKEND_OPENGL: return "OpenGL";
  case BACKEND_OPENGLES: return "OpenGL ES";
  case BACKEND_WEBGPU: return "WebGPU";
  case BACKEND_NULL: return "null";
  default: return "auto";
  }
}

// Without a console or a redirection (double click), what would be printed goes to log.txt.
bool log_to_file(const std::string& base) {
#if defined(_WIN32)
  const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  if (out != nullptr && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN)
    return false;
  const fs::path file = to_path(base + "log.txt");
  if (_wfreopen(file.c_str(), L"w", stdout) == nullptr)
    return false;
  _wfreopen(file.c_str(), L"a", stderr);
  return true;
#else
  (void)base;
  return false;
#endif
}

void message(const std::string& text) {
  std::fprintf(stderr, "%s\n", text.c_str());
  std::fflush(stderr);
  SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Gotcha Force", text.c_str(), nullptr);
}

// ---- Disc image ----

// Images of the game in the usual places: next to the program, in its iso folder, and the same one
// folder up. Any name will do; what counts is what is inside.
std::vector<std::string> disc_candidates(const std::string& base) {
  std::vector<std::string> found;
  for (const char* folder : {"", "iso/", "../", "../iso/"}) {
    std::error_code ec;
    std::vector<std::string> here;
    for (const auto& e : fs::directory_iterator(to_path(base + folder), ec)) {
      std::string ext = to_string(e.path().extension());
      std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
      if (ext == ".iso" || ext == ".rvz" || ext == ".gcm" || ext == ".gcz" || ext == ".ciso" || ext == ".wia")
        here.push_back(to_string(e.path()));
    }
    std::sort(here.begin(), here.end());
    found.insert(found.end(), here.begin(), here.end());
  }
  return found;
}

}  // namespace

std::string App::ask_for_disc() {
#if defined(_WIN32)
  wchar_t file[4096] = L"";
  OPENFILENAMEW o{};
  o.lStructSize = sizeof o;
  o.lpstrFilter = L"Gotcha Force disc image (*.iso, *.rvz)\0*.iso;*.rvz;*.gcm;*.gcz;*.ciso;*.wia\0All files\0*.*\0";
  o.lpstrFile = file;
  o.nMaxFile = DWORD(std::size(file));
  o.lpstrTitle = L"Choose your Gotcha Force disc image (USA or Japan, .iso or .rvz)";
  o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
  if (GetOpenFileNameW(&o))
    return to_string(fs::path(file));
#endif
  return {};
}

namespace {

// Opens the first image that works; if there is none, asks. Remembers what was chosen. `other_version`:
// there is one that works, but only with the other language.
bool open_disc(App& app, const std::string& given, bool interactive, bool& other_version) {
  const auto language = GATCHA_JAPAN ? GameData::kJapanese : GameData::kEnglish;
  std::string reason, error;
  const auto attempt = [&](const std::string& image) {
    static GameData* data = nullptr;
    delete data;
    data = new GameData;
    if (!data->open(image, app.packs, language, error)) {
      other_version |= data->other_version();
      return false;
    }
    app.data = data;
    app.disc_path = image;
    std::printf("[disc] %s\n", image.c_str());
    return true;
  };
  std::vector<std::string> images;
  if (!given.empty()) {
    images = {given};
  } else {
    if (!app.settings.disc.empty())
      images.push_back(app.settings.disc);
    const auto more = disc_candidates(app.base);
    images.insert(images.end(), more.begin(), more.end());
  }
  for (const auto& i : images) {
    if (attempt(i))
      return true;
    std::fprintf(stderr, "[disc] %s: %s\n", i.c_str(), error.c_str());
    // Other games in the same folder are not worth a message.
    if (reason.empty() && error.find("another game") == std::string::npos)
      reason = to_string(to_path(i).filename()) + ": " + error;
  }
  if (other_version)
    return false;
  if (!interactive) {
    std::fprintf(stderr, "no usable disc image. %s\n", reason.c_str());
    return false;
  }
  message("Gotcha Force needs your disc image, as an .iso or .rvz file. Either the USA or the Japanese version will do, "
          "and any file name.\n\nIf you have a .7z or .zip, extract it first.\n\nChoose the file in the next window." +
          (reason.empty() ? std::string() : "\n\nWhat was found did not work:\n" + reason));
  for (;;) {
    const std::string chosen = App::ask_for_disc();
    if (chosen.empty())
      return false;
    const bool ok = attempt(chosen);
    if (ok || other_version) {
      app.settings.disc = chosen;
      app.settings.save();
      return ok;
    }
    message("That file cannot be used:\n" + error);
  }
}

// ---- Code of the game ----

// The library with the translated code (codebuild.hpp). The first time it has to be made, which takes some
// minutes: a window of its own shows how it goes. Null if it could not be made or the player closed it.
const GatchaCode* prepare_code(App& app) {
  if (const GatchaCode* code = load_code(app.base, region::kLanguage, app.data->dol()))
    return code;
  std::printf("[code] making code-%s from the disc\n", region::kLanguage);
  std::fflush(stdout);
  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  constexpr int kWidth = 760, kHeight = 260;
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO) ||
      !SDL_CreateWindowAndRenderer(GATCHA_JAPAN ? "ガチャフォース - 初回の準備中" : "Gotcha Force - preparing the game", kWidth, kHeight, 0,
                                   &window, &renderer)) {
    message(std::string("Cannot open a window: ") + SDL_GetError());
    return nullptr;
  }
  SDL_SetRenderVSync(renderer, 1);
  Progress progress;
  const auto t0 = Clock::now();
  std::thread worker([&] { build_code(app.base, region::kLanguage, app.data->dol(), progress); });
  const auto line = [&](float y, const std::string& text) {
    SDL_SetRenderScale(renderer, 2, 2);
    SDL_RenderDebugText(renderer, 16, y / 2, text.c_str());
    SDL_SetRenderScale(renderer, 1, 1);
  };
  while (!progress.finished) {
    for (SDL_Event e; SDL_PollEvent(&e);)
      if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
        progress.cancel = true;
    const int done = progress.done, total = progress.total;
    const double part = total > 1 ? double(done) / total : 0;
    const double seconds = std::chrono::duration<double>(Clock::now() - t0).count();
    SDL_SetRenderDrawColor(renderer, 24, 28, 44, 255);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    line(28, "Preparing Gotcha Force from your disc");
    SDL_SetRenderDrawColor(renderer, 170, 178, 200, 255);
    line(62, "This is only done once.");
    std::string left = "Reading the disc...";
    if (progress.cancel)
      left = "Stopping...";
    else if (part >= 1)
      left = "Almost done...";
    else if (part > 0.04)
      left = "About " + (seconds / part * (1 - part) > 90 ? std::to_string(int(seconds / part * (1 - part) / 60 + 0.5)) + " minutes left"
                                                          : std::to_string(int(seconds / part * (1 - part) / 10 + 1) * 10) + " seconds left");
    else if (part > 0)
      left = "Building...";
    line(186, left);
    line(216, "Close this window to stop.");
    const SDL_FRect frame{32, 112, kWidth - 64, 44}, bar{36, 116, float((kWidth - 72) * std::min(part, 1.0)), 36};
    SDL_SetRenderDrawColor(renderer, 90, 98, 128, 255);
    SDL_RenderRect(renderer, &frame);
    SDL_SetRenderDrawColor(renderer, 240, 170, 40, 255);
    SDL_RenderFillRect(renderer, &bar);
    SDL_RenderPresent(renderer);
    SDL_Delay(15);
  }
  worker.join();
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(window);
  SDL_QuitSubSystem(SDL_INIT_VIDEO);
  std::printf("[code] %s after %.1f s\n", progress.ok ? "made" : "not made",
              std::chrono::duration<double>(Clock::now() - t0).count());
  if (progress.cancel && !progress.ok)
    return nullptr;
  const GatchaCode* const code = progress.ok ? load_code(app.base, region::kLanguage, app.data->dol()) : nullptr;
  if (!code)
    message("The game could not be prepared.\n\n" + (progress.ok ? std::string("The new library does not load: ") + SDL_GetError() : progress.error()));
  return code;
}

// ---- Controls ----

using aurora::binding::Binding;
using aurora::binding::PhysicalInput;

std::vector<Binding> default_keys() {
  const auto& c = aurora::pad::controls();
  std::vector<Binding> list;
  const auto key = [&](SDL_Scancode code, aurora::binding::ControlId id, float scale = 1.f) {
    list.push_back({.input = {.control = PhysicalInput::Key{code}}, .target = id, .held = {}, .scale = scale});
  };
  key(SDL_SCANCODE_K, c.a), key(SDL_SCANCODE_SPACE, c.a), key(SDL_SCANCODE_J, c.b), key(SDL_SCANCODE_L, c.x);
  key(SDL_SCANCODE_I, c.y), key(SDL_SCANCODE_U, c.z), key(SDL_SCANCODE_RETURN, c.start);
  key(SDL_SCANCODE_Q, c.l), key(SDL_SCANCODE_Q, c.triggerL), key(SDL_SCANCODE_E, c.r), key(SDL_SCANCODE_E, c.triggerR);
  key(SDL_SCANCODE_UP, c.up), key(SDL_SCANCODE_DOWN, c.down), key(SDL_SCANCODE_LEFT, c.left), key(SDL_SCANCODE_RIGHT, c.right);
  key(SDL_SCANCODE_W, c.leftY), key(SDL_SCANCODE_S, c.leftY, -1.f), key(SDL_SCANCODE_D, c.leftX), key(SDL_SCANCODE_A, c.leftX, -1.f);
  key(SDL_SCANCODE_KP_8, c.rightY), key(SDL_SCANCODE_KP_5, c.rightY, -1.f), key(SDL_SCANCODE_KP_6, c.rightX),
      key(SDL_SCANCODE_KP_4, c.rightX, -1.f);
  return list;
}

// aurora only takes L and R from the triggers when they are pulled to the end, and the menu showed them as
// not used. Half way is enough here. The two buttons are the click at the end of the GameCube triggers.
std::vector<Binding> default_triggers() {
  const auto& c = aurora::pad::controls();
  using Axis = PhysicalInput::GamepadAxis;
  using Button = PhysicalInput::GamepadButton;
  return {{.input = {.control = Axis{SDL_GAMEPAD_AXIS_LEFT_TRIGGER, Axis::Direction::Positive}}, .target = c.l, .held = {}, .threshold = kTriggerPoint},
          {.input = {.control = Axis{SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, Axis::Direction::Positive}}, .target = c.r, .held = {}, .threshold = kTriggerPoint},
          {.input = {.control = Button{SDL_GAMEPAD_BUTTON_MISC3}}, .target = c.l, .held = {}},
          {.input = {.control = Button{SDL_GAMEPAD_BUTTON_MISC4}}, .target = c.r, .held = {}}};
}

// Controllers of aurora (SDL3) → the copy that the native PADRead gives the game.
void update_pads(App& app) {
  PADStatus status[PAD_CHANMAX];
  PADRead(status);
  Guest::Pads pads;
  for (size_t i = 0; i < pads.size(); ++i) {
    const PADStatus& s = status[i];
    pads[i] = {.button = s.button, .stick_x = s.stickX, .stick_y = s.stickY, .substick_x = s.substickX,
               .substick_y = s.substickY, .trigger_l = s.triggerLeft, .trigger_r = s.triggerRight,
               .analog_a = s.analogA, .analog_b = s.analogB, .err = s.err};
  }
  // The game always sees a controller on the port of the keyboard.
  if (const int k = app.settings.keyboard_player; k > 0 && pads[size_t(k - 1)].err != 0)
    pads[size_t(k - 1)].err = 0;
  app.guest->set_pads(pads);
  static uint32_t motor[PAD_CHANMAX]{};
  const bool allowed = app.settings.rumble && !app.guest->paused.load(std::memory_order_relaxed);
  for (uint32_t i = 0; i < PAD_CHANMAX; ++i)
    if (const uint32_t m = allowed ? app.guest->motor[i].load(std::memory_order_relaxed) : uint32_t(PAD_MOTOR_STOP);
        m != motor[i])
      PADControlMotor(i, motor[i] = m);
}

// --test-pad: a gamepad for SDL that does not exist. For each control of the GameCube, pushes what is bound
// to it (the triggers, just past the point where they count) and looks at what the game would get.
void push_test_pad(long frame, const std::string& id) {
  static SDL_Joystick* joystick = nullptr;
  static bool tried = false;
  static long start = 0;
  if (!tried && frame > 30) {
    tried = true;
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = Uint16(std::strtoul(id.c_str(), nullptr, 16));
    desc.product_id = Uint16(std::strtoul(id.substr(std::min(id.find(':') + 1, id.size())).c_str(), nullptr, 16));
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Test gamepad";
    desc.Rumble = [](void*, Uint16 low, Uint16 high) {
      std::printf("[test-pad] rumble %u %u\n", low, high);
      return true;
    };
    if (const SDL_JoystickID j = SDL_AttachVirtualJoystick(&desc))
      joystick = SDL_OpenJoystick(j);
    start = frame + 30;
    for (uint32_t p = 0; p < PAD_CHANMAX; ++p)
      aurora::pad::set_port_auto(p);
    std::printf("[test-pad] %s\n", joystick ? "attached" : SDL_GetError());
  }
  if (!joystick || frame < start)
    return;
  const auto& c = aurora::pad::controls();
  const struct {
    const char* name;
    aurora::binding::ControlId id;
    uint16_t button;
    s8 PADStatus::*stick;
    int direction;
  } kTests[] = {{"A", c.a, PAD_BUTTON_A, nullptr, 0},         {"B", c.b, PAD_BUTTON_B, nullptr, 0},
                {"X", c.x, PAD_BUTTON_X, nullptr, 0},         {"Y", c.y, PAD_BUTTON_Y, nullptr, 0},
                {"L", c.l, PAD_TRIGGER_L, nullptr, 0},        {"R", c.r, PAD_TRIGGER_R, nullptr, 0},
                {"Z", c.z, PAD_TRIGGER_Z, nullptr, 0},        {"START", c.start, PAD_BUTTON_START, nullptr, 0},
                {"up", c.up, PAD_BUTTON_UP, nullptr, 0},      {"down", c.down, PAD_BUTTON_DOWN, nullptr, 0},
                {"left", c.left, PAD_BUTTON_LEFT, nullptr, 0}, {"right", c.right, PAD_BUTTON_RIGHT, nullptr, 0},
                {"stick up", c.leftY, 0, &PADStatus::stickY, 1},      {"stick down", c.leftY, 0, &PADStatus::stickY, -1},
                {"stick right", c.leftX, 0, &PADStatus::stickX, 1},   {"stick left", c.leftX, 0, &PADStatus::stickX, -1},
                {"C up", c.rightY, 0, &PADStatus::substickY, 1},      {"C down", c.rightY, 0, &PADStatus::substickY, -1},
                {"C right", c.rightX, 0, &PADStatus::substickX, 1},   {"C left", c.rightX, 0, &PADStatus::substickX, -1}};
  const size_t n = size_t(frame - start) / 12;
  if (n >= std::size(kTests))
    return;
  const auto& t = kTests[n];
  uint32_t port = 0;
  const auto is_test = [&](uint32_t p) {
    const int32_t i = PADGetIndexForPort(p);
    SDL_Gamepad* const g = i < 0 ? nullptr : PADGetSDLGamepadForIndex(uint32_t(i));
    return g && SDL_GetGamepadID(g) == SDL_GetJoystickID(joystick);
  };
  while (port < 4 && !is_test(port))
    ++port;
  if (port == 4)
    return;
  const auto trigger = [](int axis) { return axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER; };
  for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i)
    SDL_SetJoystickVirtualButton(joystick, i, false);
  for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i)
    SDL_SetJoystickVirtualAxis(joystick, i, trigger(i) ? -32768 : 0);
  const auto target = aurora::pad::ProfileTarget::controller(aurora::pad::port_controller(port));
  std::string label;
  for (const Binding& b : aurora::pad::bindings_for_control(target, t.id)) {
    if (t.direction != 0 && (b.scale > 0) != (t.direction > 0))
      continue;
    label = aurora::binding::input_label(b.input, PADGetSDLGamepadForIndex(uint32_t(std::max(PADGetIndexForPort(port), 0))));
    if ((frame - start) % 12 < 8) {
      if (const auto* button = b.input.control.get_if<PhysicalInput::GamepadButton>())
        SDL_SetJoystickVirtualButton(joystick, button->button, true);
      else if (const auto* axis = b.input.control.get_if<PhysicalInput::GamepadAxis>())
        SDL_SetJoystickVirtualAxis(joystick, axis->axis,
                                   trigger(axis->axis) ? Sint16(-32768 + 65535 * std::min(b.threshold + 0.03f, 1.f))
                                   : axis->direction == PhysicalInput::GamepadAxis::Direction::Negative ? -32768
                                                                                                        : 32767);
    }
    break;
  }
  if ((frame - start) % 12 == 7) {
    PADStatus status[PAD_CHANMAX];
    PADRead(status);
    const PADStatus& s = status[port];
    const bool ok = t.stick ? s.*t.stick * t.direction > 40 && s.button == 0 : (s.button & 0x1FFF) == t.button;
    std::printf("[test-pad] %-11s <- %-22s %s (buttons %04X, stick %d,%d, C %d,%d, triggers %u,%u)\n", t.name,
                label.empty() ? "NOT BOUND" : label.c_str(), ok ? "ok" : "WRONG", s.button, s.stickX, s.stickY, s.substickX,
                s.substickY, s.triggerLeft, s.triggerRight);
    std::fflush(stdout);
  }
}

// Starts the program again, without --language (the menu's choice decides) nor the disc to restore.
void start_again(int argc, char* argv[]) {
#if defined(_WIN32)
  wchar_t exe[4096];
  GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
  std::vector<std::string> args{to_string(fs::path(exe))};
#else
  std::vector<std::string> args{argv[0]};
#endif
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--language") == 0)
      ++i;
    else if (std::strcmp(argv[i], "--restarted") != 0)
      args.emplace_back(argv[i]);
  }
  args.emplace_back("--restarted");
  std::vector<const char*> list;
  for (const auto& a : args)
    list.push_back(a.c_str());
  list.push_back(nullptr);
  if (!SDL_CreateProcess(list.data(), false))
    message(std::string("The game could not start again: ") + SDL_GetError());
}

App g_app;

// The same height in both shapes: the wide window is only wider. Smaller if it would not fit the screen.
std::pair<uint32_t, uint32_t> window_size(const Settings& s) {
  const double shape = s.widescreen ? 16.0 / 9.0 : 4.0 / 3.0;
  double height = s.window_height;
  SDL_Rect room{};
  if (SDL_WasInit(SDL_INIT_VIDEO) || SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    const SDL_DisplayID display = g_app.window ? SDL_GetDisplayForWindow(g_app.window) : SDL_GetPrimaryDisplay();
    if (SDL_GetDisplayUsableBounds(display, &room) && room.w > 0 && room.h > 0)
      height = std::min({height, double(room.h - 80), (room.w - 16) / shape});
  }
  return {uint32_t(height * shape + 0.5), uint32_t(height + 0.5)};
}

constexpr const char* kBackupFolder = "backups/";
constexpr size_t kBackupsKept = 10;

}  // namespace

// ---- Settings into effect ----

void App::apply_display() {
  static bool was_fullscreen = false;
  static int last_height = 0;
  static bool last_wide = false;
  if (settings.fullscreen != was_fullscreen) {
    VISetWindowFullscreen(settings.fullscreen);
    was_fullscreen = settings.fullscreen;
    if (!menu_open)
      settings.fullscreen ? SDL_HideCursor() : SDL_ShowCursor();
  }
  if (!settings.fullscreen && (settings.window_height != last_height || settings.widescreen != last_wide)) {
    if (last_height != 0)
      SDL_RestoreWindow(window);
    const auto [width, height] = window_size(settings);
    VISetWindowSize(width, height);
    VICenterWindow();  // growing from where it was could leave the title bar off the screen
    last_height = settings.window_height;
  }
  last_wide = settings.widescreen;
  VISetFrameBufferScale(float(settings.resolution));
  AuroraSetViewportPolicy(settings.widescreen ? AURORA_VIEWPORT_STRETCH : AURORA_VIEWPORT_FIT);
  aurora_set_resampler(settings.filter == 1 ? SAMPLER_AREA : SAMPLER_BILINEAR);
  refresh = 6;
  apply_speed();
}

void App::apply_sound() {
  auto& out = guest->audio_out();
  const bool quiet = settings.mute_unfocused && !focused;
  out.volume = quiet ? 0.f : float(settings.volume) / 100.f;
  out.music = settings.music * 0x8000 / 100;
  out.effects = settings.effects * 0x8000 / 100;
}

void App::apply_speed() {
  const float speed = float(fast_forward ? settings.fast_forward : settings.speed) / 100.f;
  guest->speed = speed;
  guest->audio_out().speed = speed;
  // Above the original speed the display's rhythm would hold the game back; added frames need it.
  aurora_enable_vsync((settings.vsync || display_rate() > 61) && speed <= 1.f);
}

double App::display_rate() const {
  if (settings.frame_rate == 60 || fast_forward || settings.speed != 100)
    return 60;
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
  const double display = mode && mode->refresh_rate > 0 ? mode->refresh_rate : 60;
  return settings.frame_rate == 0 ? display : std::min(display, double(settings.frame_rate));
}

void App::apply_controls() {
  for (uint32_t p = 0; p < 4; ++p)
    aurora::pad::set_default_keyboard_bindings(p, int(p) == settings.keyboard_player - 1 ? default_keys()
                                                                                         : std::vector<Binding>{});
  aurora::pad::set_default_controller_bindings(default_triggers());
  const u16 strength = u16(settings.rumble_strength * 65535 / 100);
  for (uint32_t p = 0; p < 4; ++p)
    if (PADSupportsRumbleIntensity(p))
      PADSetRumbleIntensity(p, strength, strength);
}

void App::apply_voice() {
  const std::string l = settings.voice_language.empty() ? region::kLanguage : settings.voice_language;
  data->set_voice(l == "ja" ? GameData::kJapanese : GameData::kEnglish);
}

std::vector<std::string> App::card_backups() const {
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(to_path(card_path).parent_path() / kBackupFolder, ec))
    if (e.path().extension() == ".raw")
      names.push_back(to_string(e.path().filename()));
  std::sort(names.rbegin(), names.rend());
  return names;
}

std::string App::backup_card() const {
  const auto read = [](const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
  };
  const std::string card = read(to_path(card_path));
  const fs::path folder = to_path(card_path).parent_path() / kBackupFolder;
  auto names = card_backups();
  if (card.empty() || (!names.empty() && read(folder / to_path(names.front())) == card))
    return {};
  std::error_code ec;
  fs::create_directories(folder, ec);
  char name[64];
  const std::time_t now = std::time(nullptr);
  std::strftime(name, sizeof name, "%Y-%m-%d %H-%M-%S.raw", std::localtime(&now));
  std::ofstream out(folder / name, std::ios::binary);
  out.write(card.data(), std::streamsize(card.size()));
  if (!out.flush())
    return {};
  names.insert(names.begin(), name);
  for (size_t i = kBackupsKept; i < names.size(); ++i)
    fs::remove(folder / to_path(names[i]), ec);
  return name;
}

namespace {

int run(int argc, char* argv[]) {
  App& app = g_app;
  const char* b = SDL_GetBasePath();
  app.base = b ? b : "";
  const bool no_console = log_to_file(app.base);

  app.packs = app.base + "lang/";
  std::string iso, user = app.base + "user/", gx_dump_dir, pad_script, sound_dump;
  uint32_t console_type = Guest::kConsoleRetail;
  bool alarm_test = false, idle_sleep = true, dvd_test = false, fpu_test = false, sound = true, use_card = true;
  bool fullscreen = false, only_between = false, test_background = false;
  std::string test_pad;
  int gx_dump_frames = 0;
  uint16_t seed = 0;
  uint32_t clock_start = 0;
  long max_frames = -1, freeze_at = -1, stall_at = -1, stall_ms = 0, fast_until = 0, step_at = -1;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const auto more = [&](int n) { return i + n < argc; };
    const auto number = [&] { return std::strtol(argv[++i], nullptr, 0); };
    if (a == "--iso" && more(1)) iso = argv[++i];
    else if (a == "--language" && more(1)) ++i;
    else if (a == "--packs" && more(1)) app.packs = std::string(argv[++i]) + "/";
    else if (a == "--user" && more(1)) user = std::string(argv[++i]) + "/";
    else if (a == "--card" && more(1)) app.card_path = argv[++i];
    else if (a == "--no-card") use_card = false;
    else if (a == "--fullscreen") fullscreen = true;
    else if (a == "--only-between") only_between = true;
    else if (a == "--test-pad" && more(1)) test_pad = argv[++i];
    else if (a == "--clock-start" && more(1)) clock_start = uint32_t(number());
    else if (a == "--step-at" && more(1)) step_at = number();
    else if (a == "--test-background") test_background = true;
    else if (a == "--restarted") SDL_Delay(300);  // the previous one is closing
    else if (a == "--frames" && more(1)) max_frames = number();
    else if (a == "--guion" && more(1)) pad_script = argv[++i];
    else if (a == "--semilla" && more(1)) seed = uint16_t(number());
    else if (a == "--avance" && more(1)) fast_until = number();
    else if (a == "--congelar" && more(1)) freeze_at = number();
    else if (a == "--prueba-parada" && more(2)) stall_at = number(), stall_ms = number();
    else if (a == "--volcado-gx" && more(2)) gx_dump_dir = argv[++i], gx_dump_frames = int(number());
    else if (a == "--sin-sonido") sound = false;
    else if (a == "--volcado-audio" && more(1)) sound_dump = argv[++i];
    else if (a == "--prueba-alarmas") alarm_test = true;
    else if (a == "--prueba-disco") dvd_test = true;
    else if (a == "--prueba-fpu") fpu_test = true;
    else if (a == "--sin-espera") idle_sleep = false;
    else if (a == "--console" && more(1)) {
      const std::string v = argv[++i];
      console_type = v == "devkit"   ? Guest::kConsoleDevkit
                     : v == "retail" ? Guest::kConsoleRetail
                                     : uint32_t(std::strtoul(v.c_str(), nullptr, 0));
    } else if (a.rfind("--", 0) != 0) {
      iso = a;  // dropped on the program
    }
  }

  std::error_code ec;
  fs::create_directories(to_path(user), ec);
  Settings& settings = app.settings;
  const bool first_time = !settings.load(user + "settings.ini");
  if (fullscreen)
    settings.fullscreen = true;
  bool other_version = false;
  if (!open_disc(app, iso, no_console, other_version)) {
    if (!other_version)
      return 1;
    // Only a disc of the other version, without language packs: that is the one to play.
    settings.text_language = GATCHA_JAPAN ? "en" : "ja";
    settings.save();
    start_again(argc, argv);
    return 0;
  }
  const GatchaCode* const code = prepare_code(app);
  if (!code)
    return 1;

  static Guest guest;
  app.guest = &guest;
  std::string error;
  if (!guest.load(*app.data, *code, console_type, error)) {
    message("The game could not be loaded: " + error);
    return 1;
  }
  if (!guest.set_pad_script(pad_script, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 2;
  }
  if (fast_until == 0 && settings.skip_logos)
    fast_until = 860;  // where the opening of the title begins
  guest.show_errors = no_console;
  guest.fast_until = fast_until > 0 ? uint64_t(fast_until) : 0;
  guest.alarm_test = alarm_test;
  guest.test_seed = seed;
  guest.idle_sleep = idle_sleep;
  guest.dvd_test = dvd_test;
  guest.fpu_test = fpu_test;
  guest.clock_start = clock_start;
  guest.gx().dump_dir = gx_dump_dir;
  guest.gx().dump_frames = gx_dump_frames;

  AuroraConfig config{};
  config.appName = "Gotcha Force";
  config.logCallback = &log_callback;
  config.userPath = config.cachePath = user.c_str();
  config.msaa = uint32_t(settings.antialiasing);
  config.maxTextureAnisotropy = uint16_t(settings.anisotropy);
  config.vsync = fast_until <= 0 && settings.vsync;
  config.emulateXfb = true;  // the game shows its copy to the XFB (GXCopyDisp)
  std::tie(config.windowWidth, config.windowHeight) = window_size(settings);
  // In the middle: at 0, 0 the title bar would be above the top of the screen, out of reach.
  config.windowPosX = config.windowPosY = int32_t(SDL_WINDOWPOS_CENTERED);
  config.imGuiInitCallback = [](const AuroraWindowSize*) { menu_initialize(g_app); };
  const AuroraInfo info = aurora_initialize(argc, argv, &config);
  app.window = info.window;
  SDL_SetWindowTitle(app.window, GATCHA_JAPAN ? "ガチャフォース" : "Gotcha Force");
  app.backend = backend_name(info.backend);
  std::printf("gatcha-runtime (%s): %s, window %ux%u\n", region::kLanguage, app.backend.c_str(), info.windowSize.width,
              info.windowSize.height);
  std::fflush(stdout);

  // System font that the game reads from the IPL ROM (__OSReadROM): made by the build (gatcha-fontgen,
  // Droid Sans) next to the program. docs/RUNTIME-NATIVO.md, 17.16.
  {
    std::ifstream f(to_path(app.base + "font_ansi.bin"), std::ios::binary);
    std::vector<uint8_t> font((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (font.size() != Guest::kRomFontAnsiSize) {
      message("font_ansi.bin is missing next to the program.");
      return 1;
    }
    guest.set_rom_font_ansi(std::move(font));
  }
  if (use_card) {
    if (app.card_path.empty())
      app.card_path = app.base + "saves/MemoryCardA.USA.raw";
    app.backup_card();
    if (!settings.restore_card.empty()) {
      const fs::path card = to_path(app.card_path);
      fs::copy_file(card.parent_path() / kBackupFolder / to_path(settings.restore_card), card,
                    fs::copy_options::overwrite_existing, ec);
      std::printf("[card] restored %s: %s\n", settings.restore_card.c_str(), ec ? ec.message().c_str() : "ok");
      settings.restore_card.clear();
      settings.save();
    }
    if (std::string why; !guest.card().open(app.card_path, why)) {
      std::fprintf(stderr, "playing without a memory card: %s\n", why.c_str());
      if (no_console)
        message("The memory card could not be opened, so the game cannot save.\n\n" + why);
    }
  }
  if (!sound_dump.empty() && !guest.audio_out().dump_to(sound_dump))
    std::fprintf(stderr, "cannot write %s\n", sound_dump.c_str());
  if (std::string why; sound && !guest.audio_out().open(why))
    std::fprintf(stderr, "no sound output (%s)\n", why.c_str());
  PADInit();
  if (first_time)  // each gamepad that is connected, to the next player without one
    for (uint32_t p = 0; p < PAD_CHANMAX; ++p)
      aurora::pad::set_port_auto(p);
  app.apply_controls();
  app.apply_display();
  if (fast_until > 0)
    aurora_enable_vsync(false);
  app.apply_sound();
  app.apply_voice();
  settings.save();
  if (test_background) {
    aurora_set_background_input(true);
    SDL_Event e{};
    e.window = {.type = SDL_EVENT_WINDOW_FOCUS_GAINED, .reserved = 0, .timestamp = SDL_GetTicksNS(),
                .windowID = SDL_GetWindowID(app.window), .data1 = 0, .data2 = 0};
    SDL_PushEvent(&e);
  }
  std::thread cpu([] { g_app.guest->run(); });
  cpu.detach();  // Guest::run does not return: stopping prints the report and ends the process

  GxFrame frame;
  Interpolator interpolator;
  std::vector<uint8_t> between;
  bool hold = false, holding = false;
  long hold_step = 0, hold_shown = -1;
  double phase = 0;  // where the last image shown was, from one frame of the game to the next
  bool have_frame = false, hinted = false, away = false, exiting = false;
  long game_frames = 0, loops = 0;
  uint32_t pipelines_seen = 0;
  auto fps_start = Clock::now();
  int fps_game = 0, fps_shown = 0;
  while (!exiting) {
    for (const AuroraEvent* e = aurora_update(); e != nullptr && e->type != AURORA_NONE; ++e) {
      if (e->type == AURORA_EXIT)
        exiting = true;
      if (e->type != AURORA_SDL_EVENT)
        continue;
      const SDL_Event& s = e->sdl;
      if (test_background && s.key.windowID == 0 && (s.type == SDL_EVENT_KEY_DOWN || s.type == SDL_EVENT_KEY_UP)) {
        static constexpr std::pair<SDL_Scancode, ImGuiKey> kKeys[] = {
            {SDL_SCANCODE_UP, ImGuiKey_UpArrow}, {SDL_SCANCODE_DOWN, ImGuiKey_DownArrow}, {SDL_SCANCODE_LEFT, ImGuiKey_LeftArrow},
            {SDL_SCANCODE_RIGHT, ImGuiKey_RightArrow}, {SDL_SCANCODE_SPACE, ImGuiKey_Space}, {SDL_SCANCODE_RETURN, ImGuiKey_Enter},
            {SDL_SCANCODE_PAGEUP, ImGuiKey_PageUp}, {SDL_SCANCODE_PAGEDOWN, ImGuiKey_PageDown}};
        for (const auto& [code, key] : kKeys)
          if (code == s.key.scancode && app.menu_open)
            ImGui::GetIO().AddKeyEvent(key, s.type == SDL_EVENT_KEY_DOWN);
      }
      if (s.type == SDL_EVENT_KEY_DOWN && !s.key.repeat) {
        if (s.key.scancode == SDL_SCANCODE_F1 || (s.key.scancode == SDL_SCANCODE_ESCAPE && app.menu_open)) {
          menu_toggle(app, !app.menu_open);
        } else if (test_background && s.key.scancode == SDL_SCANCODE_F9) {
          hold = !hold;
          SDL_SetWindowTitle(app.window, GATCHA_JAPAN ? "ガチャフォース" : "Gotcha Force");
        } else if (test_background && s.key.scancode == SDL_SCANCODE_F10) {
          ++hold_step;
        } else if (s.key.scancode == SDL_SCANCODE_F11 || (s.key.scancode == SDL_SCANCODE_RETURN && (s.key.mod & SDL_KMOD_ALT))) {
          settings.fullscreen = !settings.fullscreen;
          app.apply_display();
          settings.save();
        }
      }
      if (s.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && s.gbutton.button == SDL_GAMEPAD_BUTTON_BACK)
        menu_toggle(app, !app.menu_open);
      if (s.type == SDL_EVENT_WINDOW_FOCUS_LOST || s.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
        app.focused = s.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
        if (test_background && !app.focused) {
          SDL_Event again = s;
          again.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
          SDL_PushEvent(&again);
        }
        app.apply_sound();
      }
      if (s.type == SDL_EVENT_GAMEPAD_ADDED)
        app.apply_controls();
    }
    if (app.restart || app.quit) {
      if (app.restart)
        start_again(argc, argv);
      exiting = true;
    }
    if (exiting)
      break;
    if (fast_until > 0 && game_frames >= fast_until) {
      fast_until = 0;
      app.apply_speed();
    }
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (const bool forward = app.focused && !app.menu_open && settings.fast_forward_key > 0 && keys[settings.fast_forward_key];
        forward != app.fast_forward && fast_until == 0) {
      app.fast_forward = forward;
      app.apply_speed();
    }
    if (!test_pad.empty())
      push_test_pad(game_frames, test_pad);
    away = settings.pause_unfocused && !app.focused;
    const bool paused = away || (app.menu_open && settings.pause_in_menu && app.refresh <= 0);
    guest.paused = paused;
    update_pads(app);
    {  // The wide view: how much wider the window is than the original picture (640x448).
      const AuroraWindowSize size = aurora_get_window_size();
      const float window = size.native_fb_height ? float(size.native_fb_width) / float(size.native_fb_height) : 1.f;
      guest.camera_aspect = settings.widescreen ? std::clamp(window / (640.f / 448.f), 0.5f, 3.f) : 1.f;
    }

    // GX bridge (17.13): the next frame of the game, already translated. When there is none the window
    // keeps the last one, like the XFB on the console; it is never sent twice, because aurora would read
    // again vertices and textures that the game has already changed.
    const auto now = Clock::now();
    if (const double seconds = std::chrono::duration<double>(now - fps_start).count(); seconds >= 0.5) {
      app.fps = fps_game / seconds;
      app.shown_fps = fps_shown / seconds;
      fps_start = now;
      fps_game = fps_shown = 0;
    }
    constexpr auto kFrameWait = std::chrono::milliseconds(16);
    if (step_at >= 0 && game_frames >= step_at) {
      hold = true;
      step_at = -1;
    }
    if (hold && hold_step == hold_shown) {
      SDL_Delay(2);
      continue;
    }
    if (!have_frame) {
      if ((freeze_at >= 0 && game_frames >= freeze_at) || paused)
        std::this_thread::sleep_for(kFrameWait);
      else
        have_frame = guest.gx().take_frame(frame, kFrameWait);
      if (max_frames >= 0 && ++loops >= max_frames)
        exiting = true;
      if (!have_frame && !app.menu_open)
        continue;
      if (have_frame && game_frames + 1 == stall_at)
        std::this_thread::sleep_for(std::chrono::milliseconds(stall_ms));
    }
    // One image per frame of the game or, on a faster display, several, each at its own moment.
    const auto t0 = Clock::now();
    std::vector<double> moments{1.0};
    const double rate = app.display_rate();
    if (have_frame) {
      if (!holding)
        interpolator.next(frame);
      if (only_between && game_frames % 300 == 0)
        std::printf("[between] frame %ld: %zu of %zu matrices move\n", game_frames, interpolator.moving(), interpolator.known());
      if ((rate > 61 || only_between) && fast_until == 0) {
        moments.clear();
        const double step = only_between ? 0.5 : 60.0 / rate;
        for (; phase + step <= 1 + 1e-6; phase += step)
          moments.push_back(phase + step);
        phase -= 1;
        if (moments.empty())
          moments = {1.0};
        if (only_between)
          moments = {0.5};
        // Test (--test-background): F9 goes picture by picture, half way and then as the game drew it;
        // F10 asks for the next one. The title of the window says which one is shown.
        if (hold) {
          moments = {hold_step % 2 == 0 ? 0.5 : 1.0};
          SDL_SetWindowTitle(app.window, ("step " + std::to_string(hold_step)).c_str());
          hold_shown = hold_step;
        }
        holding = hold && hold_step % 2 == 0;
      } else {
        phase = 0;
      }
    }
    if (!hinted && first_time && game_frames > 60 && fast_until == 0) {
      menu_notice("F1: settings / 設定", 8);
      hinted = true;
    }
    bool drawn = false;
    for (const double moment : moments) {
      if (!aurora_begin_frame())
        break;
      drawn = true;
      if (have_frame) {
        ++fps_shown;
        const std::vector<uint8_t>* commands = &frame.commands;
        if (moment < 1 - 1e-6) {
          between = frame.commands;
          interpolator.apply(moment, between);
          commands = &between;
        }
        // Without this, aurora leaves out what uses a shader still being compiled and things pop in later.
        AuroraSetDrawsBlocking(true);
        const uint8_t* p = commands->data();
        size_t n = commands->size();
        for (; n >= 4; p += 4, n -= 4)
          GXCmd1u32(uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]);
        for (; n > 0; ++p, --n)
          GXCmd1u8(*p);
        GXDrawDone();
      }
      menu_draw(app);
      aurora_end_frame();
    }
    if (!drawn)
      continue;  // minimised, or the window is changing: the same frame again later
    if (have_frame && !holding) {
      have_frame = false;
      ++game_frames;
      ++fps_game;
      --app.refresh;
      // aurora has read everything it needs from the game's memory: the game may go on.
      guest.gx().frame_consumed(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
    }
    // The whole frame: the wait for new shaders happens while it is encoded.
    if (const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); ms > 34.0) {
      const uint32_t created = aurora_get_stats()->createdPipelines;
      std::printf("[gx] slow frame %ld: %.1f ms (%u new shaders since the last one)\n", game_frames, ms,
                  created - pipelines_seen);
      std::fflush(stdout);
      pipelines_seen = created;
    }
  }

  settings.save();
  aurora::pad::save_profiles();
  // The game thread sees the request, prints its report and ends the process.
  guest.stop_requested = true;
  for (;;)
    std::this_thread::sleep_for(std::chrono::seconds(1));
}

}  // namespace
}  // namespace gatcha

GATCHA_EXPORT int gatcha_main(int argc, char* argv[]) { return gatcha::run(argc, argv); }
