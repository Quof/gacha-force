// The F1 menu (Dear ImGui, drawn by aurora over the game). In the language of the texts.
#include "app.hpp"
#include "langpack.hpp"
#include "region.hpp"

#include <aurora/aurora.h>
#include <aurora/binding.hpp>
#include <aurora/pad.hpp>
#include <dolphin/pad.h>

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <thread>

namespace gatcha {
namespace {

namespace binding = aurora::binding;
namespace pad = aurora::pad;

constexpr bool kJapaneseText = GATCHA_JAPAN != 0;
const char* T(const char* english, const char* japanese) { return kJapaneseText ? japanese : english; }

std::string g_notice;
double g_notice_until = 0;
bool g_has_japanese = false;
bool g_focus = false;               // put the gamepad cursor on the first item
int g_player = 0;                   // tab of the controls page
bool g_keyboard_page = true;
std::optional<binding::ControlId> g_waiting;  // control being changed
bool g_waiting_forward = false;
double g_ignore_until = 0;          // the press that ends a capture must not also use the menu
std::string g_text_choice;

void note(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", text);
  ImGui::PopStyleColor();
}

void label(const char* text) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(text);
  ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.42f);
  ImGui::SetNextItemWidth(-1);
}

template <typename V>
struct Choice {
  V value;
  const char* name;
};

template <typename V, size_t N>
bool combo(const char* text, V& value, const Choice<V> (&choices)[N]) {
  label(text);
  const char* current = "?";
  for (const auto& c : choices)
    if (c.value == value)
      current = c.name;
  bool changed = false;
  if (ImGui::BeginCombo((std::string("##") + text).c_str(), current)) {
    for (const auto& c : choices) {
      if (ImGui::Selectable(c.name, c.value == value) && !(c.value == value)) {
        value = c.value;
        changed = true;
      }
      if (c.value == value)
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  return changed;
}

bool slider(const char* text, int& value, int low, int high, const char* format = "%d %%") {
  label(text);
  return ImGui::SliderInt((std::string("##") + text).c_str(), &value, low, high, format, ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
}

bool toggle(const char* text, bool& value) {
  label(text);
  return ImGui::Checkbox((std::string("##") + text).c_str(), &value);
}

void heading(const char* text) {
  ImGui::Spacing();
  ImGui::SeparatorText(text);
}

// ---- Display ----

void display_page(App& app) {
  Settings& s = app.settings;
  bool window = false, changed = false;
  heading(T("Screen", "画面"));
  window |= toggle(T("Fullscreen (F11)", "フルスクリーン (F11)"), s.fullscreen);
  if (toggle(T("Widescreen", "ワイド画面"), s.widescreen))
    window = true;
  note(T("Fills the window and shows more of the scene at the sides. The game was made for 4:3, so a few things may look "
         "unfinished at the edges.",
         "画面いっぱいに表示し、左右の視界を広げます。4:3用のゲームのため、画面の端に不自然な部分が残る場合があります。"));
  if (!s.fullscreen) {
    static constexpr Choice<int> kHeights[] = {{480, "480"}, {720, "720"}, {960, "960"}, {1080, "1080"}, {1440, "1440"}, {2160, "2160"}};
    window |= combo(T("Window height", "ウィンドウの高さ"), s.window_height, kHeights);
  }

  heading(T("Image quality", "画質"));
  const Choice<int> kResolutions[] = {{0, T("Same as the window", "ウィンドウに合わせる")}, {1, "1x  (640 x 448)"}, {2, "2x  (1280 x 896)"},
                                      {3, "3x  (1920 x 1344)"}, {4, "4x  (2560 x 1792)"}, {5, "5x  (3200 x 2240)"},
                                      {6, "6x  (3840 x 2688)"}, {8, "8x  (5120 x 3584)"}};
  changed |= combo(T("Internal resolution", "内部解像度"), s.resolution, kResolutions);
  const Choice<int> kFilters[] = {{0, T("Smooth", "なめらか")}, {1, T("Area (best when shrinking)", "エリア (縮小向き)")}};
  changed |= combo(T("Scaling filter", "拡大縮小フィルター"), s.filter, kFilters);
  const Choice<int> kSamples[] = {{1, T("Off", "オフ")}, {4, "MSAA 4x"}};
  bool restart = combo(T("Anti-aliasing *", "アンチエイリアス *"), s.antialiasing, kSamples);
  static constexpr Choice<int> kAnisotropy[] = {{1, "1x"}, {2, "2x"}, {4, "4x"}, {8, "8x"}, {16, "16x"}};
  restart |= combo(T("Texture sharpness (anisotropic) *", "異方性フィルタリング *"), s.anisotropy, kAnisotropy);
  if (restart)
    menu_notice(T("This changes the next time the game starts", "次回の起動時に反映されます"));

  heading(T("Frames", "フレーム"));
  const Choice<int> kRates[] = {{60, T("60 (original, recommended)", "60 (オリジナル・推奨)")},
                                {90, T("90 (experimental)", "90 (実験的)")}, {120, T("120 (experimental)", "120 (実験的)")},
                                {144, T("144 (experimental)", "144 (実験的)")}, {165, T("165 (experimental)", "165 (実験的)")},
                                {240, T("240 (experimental)", "240 (実験的)")},
                                {0, T("Same as the display (experimental)", "ディスプレイに合わせる (実験的)")}};
  changed |= combo(T("Frame rate limit", "フレームレート上限"), s.frame_rate, kRates);
  note(T("The game itself always runs at 60. Above that, extra frames are drawn between the originals: movement is smoother, "
         "but some effects may flicker or look slightly wrong.",
         "ゲーム自体は常に60で動作します。それ以上では中間フレームを補うため動きは滑らかになりますが、一部のエフェクトがちらついたり、わずかに乱れる場合があります。"));
  changed |= toggle(T("Vertical sync", "垂直同期"), s.vsync);
  changed |= toggle(T("Show frame rate", "フレームレートを表示"), s.show_fps);
  note(T("* needs a restart", "* 再起動が必要です"));
  if (window || changed) {
    app.apply_display();
    s.save();
  }
}

// ---- Sound ----

void sound_page(App& app) {
  Settings& s = app.settings;
  bool changed = false;
  heading(T("Volume", "音量"));
  changed |= slider(T("Everything", "全体"), s.volume, 0, 100);
  changed |= slider(T("Music and voices", "音楽と音声"), s.music, 0, 100);
  changed |= slider(T("Sound effects", "効果音"), s.effects, 0, 100);
  changed |= toggle(T("Mute when in the background", "非アクティブ時は消音"), s.mute_unfocused);
  if (changed)
    app.apply_sound();
  if (changed && !ImGui::IsAnyItemActive())
    s.save();
  static bool dirty = false;
  dirty |= changed;
  if (dirty && !ImGui::IsAnyItemActive())
    dirty = !s.save();
}

// ---- Language ----

std::unique_ptr<Progress> g_packs;  // language packs being made, or just made

// With the disc of the other version, once, both languages are in the lang folder for good.
void add_language(App& app) {
  if (g_packs && g_packs->finished && g_packs->ok) {
    note(T("Added. The new voices can be chosen after closing the game and opening it again. The first time with the texts in the other "
           "language, the game is prepared again, which takes from one to several minutes.",
           "追加しました。新しい音声はゲームを再起動すると選べます。もう一方の言語のテキストを初めて使うときは、もう一度準備が必要です (1分から数分)。"));
    return;
  }
  if (g_packs && !g_packs->finished) {
    ImGui::ProgressBar(float(g_packs->done) / float(std::max(1, g_packs->total.load())), {-1, 0},
                       T("Copying the other language...", "もう一方の言語をコピー中..."));
    return;
  }
  note(T("To add the other language, choose a disc image of the other version (Japan or USA). It is only needed once and takes 400 MB.",
         "もう一方の言語を追加するには、もう一方の版 (アメリカ版か日本版) のディスクイメージを選んでください。必要なのは一度だけで、400 MB使います。"));
  if (ImGui::Button(T("Add the other language...", "もう一方の言語を追加..."))) {
    if (const std::string other = App::ask_for_disc(); !other.empty()) {
      g_packs = std::make_unique<Progress>();
      std::thread([p = g_packs.get(), one = app.disc_path, other, folder = app.packs] {
        make_language_packs(one, other, folder, *p);
      }).detach();
    }
  }
  if (g_packs && g_packs->finished && !g_packs->ok)
    ImGui::TextWrapped("%s", g_packs->error().c_str());
}

void language_page(App& app) {
  Settings& s = app.settings;
  const bool added = g_packs && g_packs->finished && g_packs->ok;
  if (g_text_choice.empty())
    g_text_choice = region::kLanguage;
  const char* japanese = g_has_japanese ? "日本語 (Japanese)" : "Japanese";
  heading(T("Texts and menus", "テキストとメニュー"));
  const auto text = [&](const char* name, const char* code, GameData::Language l) {
    ImGui::BeginDisabled(!app.data->text_available(l) && !added);
    if (ImGui::RadioButton((std::string(name) + "##text").c_str(), g_text_choice == code))
      g_text_choice = code;
    ImGui::EndDisabled();
  };
  text("English", "en", GameData::kEnglish);
  text(japanese, "ja", GameData::kJapanese);
  if (g_text_choice != region::kLanguage) {
    ImGui::Spacing();
    ImGui::TextWrapped("%s", T("The game has to start again to change its texts. Anything since your last save is lost.",
                               "テキストの変更にはゲームの再起動が必要です。セーブしていない進行状況は失われます。"));
    if (ImGui::Button(T("Change and restart now", "変更して再起動"))) {
      s.text_language = g_text_choice;
      s.save();
      app.restart = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(T("Cancel", "キャンセル")))
      g_text_choice = region::kLanguage;
  }
  note(T("Saved games are shared: you can go on with the same one in either language.",
         "セーブデータは共通です。どちらの言語でも続きから遊べます。"));

  heading(T("Voices", "音声"));
  bool changed = false;
  const auto voice = [&](const char* name, const char* code, bool available) {
    ImGui::BeginDisabled(!available);
    if (ImGui::RadioButton((std::string(name) + "##voice").c_str(), s.voice_language == code) && s.voice_language != code) {
      s.voice_language = code;
      changed = true;
    }
    ImGui::EndDisabled();
  };
  voice(T("Same as the texts", "テキストと同じ"), "", true);
  voice("English", "en", app.data->voices_available(GameData::kEnglish));
  voice(japanese, "ja", app.data->voices_available(GameData::kJapanese));
  if (changed) {
    app.apply_voice();
    s.save();
  }
  note(T("Changes at once, from the next line spoken.", "次のセリフからすぐに切り替わります。"));
  if (!app.data->text_available(GameData::kEnglish) || !app.data->text_available(GameData::kJapanese))
    add_language(app);
}

// ---- Controls ----

struct Control {
  const char* name;
  const char* label;
  const char* japanese;
  binding::ControlId pad::Controls::*id;
  int direction;  // axes: -1 or 1
};
constexpr Control kControls[] = {
    {"a", "A  (jump, confirm)", "A  (ジャンプ・決定)", &pad::Controls::a, 0},
    {"b", "B  (attack, back)", "B  (攻撃・戻る)", &pad::Controls::b, 0},
    {"x", "X  (special)", "X  (特殊攻撃)", &pad::Controls::x, 0},
    {"y", "Y", "Y", &pad::Controls::y, 0},
    {"l", "L", "L", &pad::Controls::l, 0},
    {"r", "R", "R", &pad::Controls::r, 0},
    {"z", "Z", "Z", &pad::Controls::z, 0},
    {"start", "START", "START", &pad::Controls::start, 0},
    {"su", "Move up", "移動 上", &pad::Controls::leftY, 1},
    {"sd", "Move down", "移動 下", &pad::Controls::leftY, -1},
    {"sl", "Move left", "移動 左", &pad::Controls::leftX, -1},
    {"sr", "Move right", "移動 右", &pad::Controls::leftX, 1},
    {"up", "D-pad up", "十字ボタン 上", &pad::Controls::up, 0},
    {"down", "D-pad down", "十字ボタン 下", &pad::Controls::down, 0},
    {"left", "D-pad left", "十字ボタン 左", &pad::Controls::left, 0},
    {"right", "D-pad right", "十字ボタン 右", &pad::Controls::right, 0},
    {"cu", "C stick up", "Cスティック 上", &pad::Controls::rightY, 1},
    {"cd", "C stick down", "Cスティック 下", &pad::Controls::rightY, -1},
    {"cl", "C stick left", "Cスティック 左", &pad::Controls::rightX, -1},
    {"cr", "C stick right", "Cスティック 右", &pad::Controls::rightX, 1},
};

using Axis = binding::PhysicalInput::GamepadAxis;

// A whole stick bound to an axis moves it both ways.
bool covers(const binding::Binding& b, int direction) {
  if (direction == 0)
    return true;
  if (const auto* axis = b.input.control.get_if<Axis>(); axis && axis->direction == Axis::Direction::Full)
    return true;
  return (b.scale > 0) == (direction > 0);
}

std::string bound_to(const pad::ProfileTarget& target, const Control& c, SDL_Gamepad* gamepad) {
  std::string text;
  for (const auto& b : pad::bindings_for_control(target, pad::controls().*c.id)) {
    if (!covers(b, c.direction))
      continue;
    if (!text.empty())
      text += ", ";
    text += binding::input_label(b.input, gamepad);
  }
  return text.empty() ? "-" : text;
}

void rebind(const pad::ProfileTarget& target, const Control& c, const binding::PhysicalInput& input) {
  const binding::ControlId id = pad::controls().*c.id;
  binding::Binding fresh{.input = input, .target = id, .held = {}, .scale = c.direction < 0 ? -1.f : 1.f};
  if (const auto* axis = input.control.get_if<Axis>();
      axis && (axis->axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis->axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))
    fresh.threshold = kTriggerPoint;
  std::vector<binding::Binding> list;
  for (const auto& b : pad::bindings_for_control(target, id)) {
    const auto* axis = b.input.control.get_if<Axis>();
    if (c.direction != 0 && axis && axis->direction == Axis::Direction::Full) {
      // Split the whole stick: the other half stays.
      auto half = b;
      const bool positive = b.scale > 0;
      half.input.control = Axis{axis->axis, (c.direction > 0) != positive ? Axis::Direction::Positive : Axis::Direction::Negative};
      half.scale = c.direction > 0 ? -1.f : 1.f;
      half.deadZone = b.deadZone;
      list.push_back(half);
    } else if (!covers(b, c.direction)) {
      list.push_back(b);
    }
  }
  list.push_back(fresh);
  pad::set_binding(target, id, std::move(list));
  // Analog triggers follow their button.
  if (c.id == &pad::Controls::l || c.id == &pad::Controls::r) {
    const binding::ControlId trigger = c.id == &pad::Controls::l ? pad::controls().triggerL : pad::controls().triggerR;
    fresh.target = trigger;
    fresh.scale = 1.f;
    pad::set_binding(target, trigger, {fresh});
  }
  pad::save_profiles();
}

void controls_page(App& app) {
  Settings& s = app.settings;
  heading(T("Devices", "デバイス"));
  const Choice<int> kPlayers[] = {{0, T("Not used", "使わない")}, {1, T("Player 1", "プレイヤー1")}, {2, T("Player 2", "プレイヤー2")},
                                  {3, T("Player 3", "プレイヤー3")}, {4, T("Player 4", "プレイヤー4")}};
  if (combo(T("Keyboard plays as", "キーボードの担当"), s.keyboard_player, kPlayers)) {
    app.apply_controls();
    s.save();
  }
  for (uint32_t p = 0; p < 4; ++p) {
    char text[96];
    std::snprintf(text, sizeof text, T("Player %u gamepad", "プレイヤー%u コントローラー"), p + 1);
    label(text);
    const auto source = pad::port_controller(p);
    const auto preference = pad::port_preference(p);
    const char* name = PADGetName(p);
    const std::string current = source != aurora::input::kInvalidSourceId && name ? name
                                : preference.state == pad::PortAssignment::Auto   ? T("Automatic (none connected)", "自動 (未接続)")
                                                                                  : T("None", "なし");
    if (ImGui::BeginCombo((std::string("##pad") + char('0' + p)).c_str(), current.c_str())) {
      if (ImGui::Selectable(T("Automatic", "自動"), preference.state == pad::PortAssignment::Auto))
        pad::set_port_auto(p);
      if (ImGui::Selectable(T("None", "なし"), preference.state == pad::PortAssignment::None))
        pad::clear_port(p);
      for (uint32_t i = 0; i < PADCount(); ++i) {
        const char* n = PADGetNameForControllerIndex(i);
        ImGui::PushID(int(i));
        if (ImGui::Selectable(n ? n : "?", PADGetIndexForPort(p) == int32_t(i)))
          PADSetPortForIndex(i, p);
        ImGui::PopID();
      }
      ImGui::EndCombo();
      pad::save_profiles();
    }
  }
  bool rumble = toggle(T("Vibration", "振動"), s.rumble);
  if (s.rumble)
    rumble |= slider(T("Vibration strength", "振動の強さ"), s.rumble_strength, 0, 100);
  static bool dirty = false;
  if (rumble) {
    app.apply_controls();
    dirty = true;
  }
  if (dirty && !ImGui::IsAnyItemActive())
    dirty = !s.save();

  heading(T("Buttons", "ボタン"));
  if (ImGui::RadioButton(T("Keyboard and mouse", "キーボードとマウス"), g_keyboard_page))
    g_keyboard_page = true;
  for (int p = 0; p < 4; ++p) {
    if (pad::port_controller(uint32_t(p)) == aurora::input::kInvalidSourceId)
      continue;
    ImGui::SameLine();
    char text[96];
    std::snprintf(text, sizeof text, T("Gamepad %d", "コントローラー%d"), p + 1);
    if (ImGui::RadioButton(text, !g_keyboard_page && g_player == p)) {
      g_keyboard_page = false;
      g_player = p;
    }
  }
  if (!g_keyboard_page && pad::port_controller(uint32_t(g_player)) == aurora::input::kInvalidSourceId)
    g_keyboard_page = true;
  if (g_keyboard_page && s.keyboard_player == 0) {
    note(T("Choose a player for the keyboard first.", "先にキーボードの担当を選んでください。"));
    return;
  }
  const uint32_t keyboard_port = uint32_t(std::max(s.keyboard_player - 1, 0));
  const pad::ProfileTarget target =
      g_keyboard_page ? pad::ProfileTarget::keyboard(keyboard_port)
                      : pad::ProfileTarget::controller(pad::port_controller(uint32_t(g_player)));
  SDL_Gamepad* gamepad =
      g_keyboard_page ? nullptr : PADGetSDLGamepadForIndex(uint32_t(std::max(PADGetIndexForPort(uint32_t(g_player)), 0)));
  note(T("Choose a button and press what you want to use for it. Esc cancels.",
         "ボタンを選び、割り当てたいキーやボタンを押してください。Escでキャンセルします。"));
  if (ImGui::BeginTable("bindings", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
    for (const Control& c : kControls) {
      ImGui::TableNextColumn();
      ImGui::PushID(c.name);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(T(c.label, c.japanese));
      ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.5f);
      const bool waiting = g_waiting && *g_waiting == ImGui::GetID("w");
      const std::string text = waiting ? T("Press...", "入力待ち...") : bound_to(target, c, gamepad);
      if (ImGui::Button((text + "##b").c_str(), {-1, 0}) && !g_waiting) {
        g_waiting = ImGui::GetID("w");
        const bool keyboard = g_keyboard_page;
        const Control* control = &c;
        binding::capture_next([target, control, keyboard](const binding::PhysicalInput& input) {
          g_waiting.reset();
          g_ignore_until = ImGui::GetTime() + 0.25;
          const auto* key = input.control.get_if<binding::PhysicalInput::Key>();
          if (key && (key->scancode == SDL_SCANCODE_ESCAPE || key->scancode == SDL_SCANCODE_F1))
            return;
          const bool from_keyboard = key || input.control.is<binding::PhysicalInput::MouseButton>();
          if (from_keyboard != keyboard) {
            menu_notice(keyboard ? T("Use the keyboard or mouse on this page", "このページではキーボードかマウスを使ってください")
                                 : T("Use the gamepad on this page", "このページではコントローラーを使ってください"));
            return;
          }
          rebind(target, *control, input);
        });
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (!g_keyboard_page)
    if (const pad::Profile* profile = pad::profile(target)) {
      auto settings = profile->settings;
      int left = int(settings.leftStickDeadZone * 100 + 0.5f), right = int(settings.rightStickDeadZone * 100 + 0.5f);
      bool changed = slider(T("Stick dead zone", "スティックの遊び"), left, 0, 60);
      changed |= slider(T("C stick dead zone", "Cスティックの遊び"), right, 0, 60);
      if (changed) {
        settings.useDeadzones = true;
        settings.leftStickDeadZone = float(left) / 100;
        settings.rightStickDeadZone = float(right) / 100;
        pad::set_settings(target, settings);
        pad::save_profiles();
      }
    }
  if (ImGui::Button(T("Back to the default buttons", "初期設定に戻す"))) {
    pad::reset_to_defaults(target);
    pad::save_profiles();
  }
}

// ---- Game ----

void game_page(App& app) {
  Settings& s = app.settings;
  bool changed = false;
  heading(T("Speed", "速度"));
  changed |= slider(T("Game speed", "ゲーム速度"), s.speed, 25, 400);
  changed |= slider(T("Fast forward speed", "早送りの速度"), s.fast_forward, 150, 800);
  label(T("Fast forward key (hold)", "早送りキー (押している間)"));
  const char* key = SDL_GetScancodeName(SDL_Scancode(s.fast_forward_key));
  if (ImGui::Button((std::string(g_waiting_forward ? T("Press...", "入力待ち...") : *key ? key : "-") + "##ff").c_str(), {-1, 0}) &&
      !g_waiting_forward) {
    g_waiting_forward = true;
    binding::capture_next([&s](const binding::PhysicalInput& input) {
      g_waiting_forward = false;
      g_ignore_until = ImGui::GetTime() + 0.25;
      const auto* k = input.control.get_if<binding::PhysicalInput::Key>();
      if (k && k->scancode != SDL_SCANCODE_ESCAPE && k->scancode != SDL_SCANCODE_F1) {
        s.fast_forward_key = k->scancode;
        s.save();
      }
    });
  }
  if (s.speed != 100 && ImGui::Button(T("Back to normal speed", "通常速度に戻す"))) {
    s.speed = 100;
    changed = true;
  }

  heading(T("Convenience", "便利機能"));
  changed |= toggle(T("Skip the logos at start", "起動時のロゴを飛ばす"), s.skip_logos);
  changed |= toggle(T("Pause while this menu is open", "メニュー表示中は一時停止"), s.pause_in_menu);
  changed |= toggle(T("Pause when in the background", "非アクティブ時は一時停止"), s.pause_unfocused);
  if (changed)
    app.apply_speed();
  static bool dirty = false;
  dirty |= changed;
  if (dirty && !ImGui::IsAnyItemActive())
    dirty = !s.save();

  heading(T("Saved games", "セーブデータ"));
  note(T("The memory card is copied each time the game starts, if it changed. The last 10 copies are kept.",
         "起動時に、変更があればメモリーカードを自動でバックアップします (最新10件)。"));
  static std::vector<std::string> backups;
  static double listed = -10;
  if (ImGui::GetTime() - listed > 2) {
    backups = app.card_backups();
    listed = ImGui::GetTime();
  }
  static std::string chosen;
  label(T("Restore a copy", "バックアップの復元"));
  if (ImGui::BeginCombo("##backups", chosen.empty() ? T("Choose...", "選択...") : chosen.c_str())) {
    for (const auto& b : backups)
      if (ImGui::Selectable(b.c_str(), b == chosen))
        chosen = b;
    ImGui::EndCombo();
  }
  if (!chosen.empty()) {
    ImGui::TextWrapped("%s", T("The game will start again with this copy. Your current card is copied first.",
                               "このバックアップで再起動します。現在のカードも先にバックアップされます。"));
    if (ImGui::Button(T("Restore and restart", "復元して再起動"))) {
      s.restore_card = chosen;
      s.save();
      app.restart = true;
    }
  }
  if (ImGui::Button(T("Copy the card now", "今すぐバックアップ"))) {
    const std::string made = app.backup_card();
    menu_notice(made.empty() ? T("Nothing new to copy", "変更はありません") : std::string(T("Copied: ", "保存しました: ")) + made);
    listed = -10;
  }
  ImGui::SameLine();
  if (ImGui::Button(T("Open the folder", "フォルダーを開く"))) {
    std::string folder = app.card_path.substr(0, app.card_path.find_last_of("/\\") + 1);
    std::replace(folder.begin(), folder.end(), '\\', '/');
    SDL_OpenURL(("file:///" + folder).c_str());
  }

  heading(T("This session", "ゲームの終了"));
  static int asking = 0;
  if (asking == 0) {
    if (ImGui::Button(T("Restart the game", "ゲームを再起動")))
      asking = 1;
    ImGui::SameLine();
    if (ImGui::Button(T("Quit", "終了")))
      asking = 2;
  } else {
    ImGui::TextWrapped("%s", T("Anything since your last save is lost.", "セーブしていない進行状況は失われます。"));
    if (ImGui::Button(asking == 1 ? T("Yes, restart", "はい、再起動する") : T("Yes, quit", "はい、終了する")))
      (asking == 1 ? app.restart : app.quit) = true;
    ImGui::SameLine();
    if (ImGui::Button(T("No", "いいえ")))
      asking = 0;
  }
}

ImVec4 rgb(int hex, float a = 1.f) {
  return {float(hex >> 16 & 255) / 255.f, float(hex >> 8 & 255) / 255.f, float(hex & 255) / 255.f, a};
}

}  // namespace

void menu_initialize(App&) {
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
  // System fonts of Windows, with Japanese; otherwise the built-in one.
  const char* windows = SDL_getenv("WINDIR");
  const std::string fonts = std::string(windows ? windows : "C:\\Windows") + "\\Fonts\\";
  const auto exists = [](const std::string& p) {
    std::error_code ec;
    return std::filesystem::exists(std::filesystem::path(reinterpret_cast<const char8_t*>(p.c_str())), ec);
  };
  constexpr float kSize = 26.f;
  ImFont* font = nullptr;
  if (exists(fonts + "segoeui.ttf"))
    font = io.Fonts->AddFontFromFileTTF((fonts + "segoeui.ttf").c_str(), kSize);
  for (const char* name : {"YuGothM.ttc", "meiryo.ttc", "msgothic.ttc"}) {
    if (!exists(fonts + name))
      continue;
    ImFontConfig config;
    config.MergeMode = font != nullptr;
    config.OversampleH = 1;
    if (ImFont* f = io.Fonts->AddFontFromFileTTF((fonts + name).c_str(), kSize, &config, io.Fonts->GetGlyphRangesJapanese())) {
      font = font ? font : f;
      g_has_japanese = true;
      break;
    }
  }
  if (!font) {
    ImFontConfig config;
    config.SizePixels = kSize;
    io.Fonts->AddFontDefault(&config);
  }
  // Colours of the game's own menus: blue panels, yellow and orange highlights.
  ImGuiStyle& style = ImGui::GetStyle();
  ImGui::StyleColorsDark();
  style.WindowRounding = 16;
  style.FrameRounding = style.GrabRounding = style.PopupRounding = style.TabRounding = 8;
  style.WindowPadding = {24, 18};
  style.FramePadding = {12, 6};
  style.ItemSpacing = {12, 9};
  style.WindowBorderSize = 3;
  style.ScrollbarSize = 18;
  auto& c = style.Colors;
  c[ImGuiCol_WindowBg] = rgb(0x0E1A44, 0.95f);
  c[ImGuiCol_PopupBg] = rgb(0x14245C, 0.98f);
  c[ImGuiCol_Border] = rgb(0x4FA3F0);
  c[ImGuiCol_Text] = rgb(0xFFFFFF);
  c[ImGuiCol_TextDisabled] = rgb(0xA9BCE6);
  c[ImGuiCol_FrameBg] = c[ImGuiCol_Button] = rgb(0x24408F);
  c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_ButtonHovered] = rgb(0x3560C8);
  c[ImGuiCol_FrameBgActive] = c[ImGuiCol_ButtonActive] = rgb(0xE8741E);
  c[ImGuiCol_Header] = rgb(0x3560C8);
  c[ImGuiCol_HeaderHovered] = rgb(0x4A78E0);
  c[ImGuiCol_HeaderActive] = rgb(0xE8741E);
  c[ImGuiCol_Tab] = rgb(0x1B3278);
  c[ImGuiCol_TabHovered] = rgb(0xE8741E);
  c[ImGuiCol_TabSelected] = rgb(0xC85A10);
  c[ImGuiCol_TabSelectedOverline] = rgb(0xFFD21F);
  c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] = rgb(0xFFD21F);
  c[ImGuiCol_Separator] = rgb(0x4FA3F0, 0.6f);
  c[ImGuiCol_NavCursor] = rgb(0xFFD21F);
  c[ImGuiCol_TableRowBg] = rgb(0x000000, 0.f);
  c[ImGuiCol_TableRowBgAlt] = rgb(0xFFFFFF, 0.04f);
}

void menu_toggle(App& app, bool open) {
  if (binding::capturing()) {
    binding::cancel_capture();
    g_waiting.reset();
    g_waiting_forward = false;
    return;
  }
  app.menu_open = open;
  g_focus = open;
  g_text_choice.clear();
  ImGuiIO& io = ImGui::GetIO();
  if (open)
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  else
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
  io.ClearInputKeys();
  PADBlockInput(open);
  SDL_ShowCursor();
  if (!open && app.settings.fullscreen)
    SDL_HideCursor();
}

void menu_notice(const std::string& text, double seconds) {
  g_notice = text;
  g_notice_until = ImGui::GetTime() + seconds;
}

void menu_draw(App& app) {
  ImGuiIO& io = ImGui::GetIO();
  const float scale = std::clamp(io.DisplaySize.y / 1080.f, 0.45f, 3.f);
  io.FontGlobalScale = scale;
  const ImGuiViewport* view = ImGui::GetMainViewport();

  if (app.settings.show_fps) {
    ImGui::SetNextWindowPos({view->Pos.x + view->Size.x - 12, view->Pos.y + 12}, 0, {1, 0});
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("fps", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    if (app.shown_fps > app.fps + 3)
      ImGui::Text("%.0f FPS (%.0f)", app.shown_fps, app.fps);
    else
      ImGui::Text("%.0f FPS", app.fps);
    ImGui::End();
  }
  if (ImGui::GetTime() < g_notice_until) {
    ImGui::SetNextWindowPos({view->Pos.x + view->Size.x / 2, view->Pos.y + view->Size.y - 30 * scale}, 0, {0.5f, 1});
    ImGui::SetNextWindowBgAlpha(0.85f);
    ImGui::Begin("notice", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::TextUnformatted(g_notice.c_str());
    ImGui::End();
  }
  if (!app.menu_open)
    return;

  ImGui::GetBackgroundDrawList()->AddRectFilled(view->Pos, {view->Pos.x + view->Size.x, view->Pos.y + view->Size.y},
                                                IM_COL32(0, 0, 0, 110));
  const ImVec2 size{std::min(view->Size.x * 0.94f, 1180 * scale), std::min(view->Size.y * 0.92f, 960 * scale)};
  ImGui::SetNextWindowPos({view->Pos.x + view->Size.x / 2, view->Pos.y + view->Size.y / 2}, 0, {0.5f, 0.5f});
  ImGui::SetNextWindowSize(size);
  if (g_focus)
    ImGui::SetNextWindowFocus();
  ImGui::Begin("menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
  ImGui::BeginDisabled(ImGui::GetTime() < g_ignore_until);
  ImGui::SetWindowFontScale(1.25f);
  ImGui::TextColored(rgb(0xFFD21F), "%s", T("SETTINGS", "設定"));
  ImGui::SetWindowFontScale(1.f);
  ImGui::SameLine();
  note(T("F1 closes.  Page Up / Page Down (L / R): other pages", "F1で閉じる。Page Up / Page Down (L / R) でページ切り替え"));
  if (ImGui::BeginTabBar("pages", ImGuiTabBarFlags_FittingPolicyScroll)) {
    struct Page {
      const char* name;
      void (*draw)(App&);
    };
    const Page pages[] = {{T("Display", "画面"), &display_page}, {T("Sound", "サウンド"), &sound_page},
                          {T("Controls", "操作"), &controls_page}, {T("Language", "言語"), &language_page},
                          {T("Game", "ゲーム"), &game_page}};
    // Page Up, Page Down and the shoulder buttons change page.
    static int page = 0;
    int wanted = -1;
    if (!binding::capturing() && ImGui::GetTime() >= g_ignore_until) {  // nor with the key just bound
      const int count = int(std::size(pages));
      if (ImGui::IsKeyPressed(ImGuiKey_PageDown, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false))
        wanted = (page + 1) % count;
      if (ImGui::IsKeyPressed(ImGuiKey_PageUp, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false))
        wanted = (page + count - 1) % count;
    }
    for (int i = 0; i < int(std::size(pages)); ++i) {
      const Page& p = pages[i];
      if (ImGui::BeginTabItem(p.name, nullptr, i == wanted ? ImGuiTabItemFlags_SetSelected : 0)) {
        if (page != i) {
          page = i;
          g_focus = true;
        }
        ImGui::BeginChild("page", {0, 0}, ImGuiChildFlags_NavFlattened);
        if (g_focus) {
          ImGui::SetKeyboardFocusHere();
          g_focus = false;
        }
        p.draw(app);
        ImGui::EndChild();
        ImGui::EndTabItem();
      }
    }
    ImGui::EndTabBar();
  }
  ImGui::EndDisabled();
  ImGui::End();
}

}  // namespace gatcha
