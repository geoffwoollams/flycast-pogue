#include "game.h"

#include "arena.h"
#include "audio.h"
#include "cards.h"
#include "core.h"
#include "crash.h"
#include "discs.h"
#include "graphics.h"
#include "input.h"
#include "lan.h"
#include "script.h"
#include "settings.h"
#include "states.h"
#include "video.h"
#include "watch.h"
#include "version.h" // (the core's, which src/CMakeLists.txt writes)

#include <pogue_overlay_gl.h>
#include <pogue_overlay_sdl3.h>

#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>

namespace pogue {

namespace {

constexpr uint64_t SECOND = 1'000'000'000;
constexpr uint64_t MOUSE_IDLE = 3000; // milliseconds
constexpr int TRAY_OPEN = 60;         // frames: games look for a tray that was open for a while
constexpr uint32_t DISC_ITEM = 1;

std::string s_hang; // for tests: where the main thread gets stuck, as by a mistake in the core or a driver
int s_hang_seconds; // 0: for ever

struct Runner
{
  PogueOverlay* overlay = nullptr;
  PogueOverlaySDL3* helper = nullptr;
  PogueOverlayGL* gl = nullptr;
  std::string name; // for screenshots
  Game game;
  bool running = true, paused = false;
  bool wants_pause = false; // the menu does
  bool menu = true; // there is one
  bool fast = false; // as fast as it goes, without sound: for tests
  int saving = -1, saving_held = 0; // the slot whose state is being written, and how long the game waited for it
  bool menu_saves = false;
  uint64_t saving_since = 0;
  int next_disc = -1, tray = 0; // the disc to put in, once the tray has been open that many frames
  uint64_t mouse_at = 0;
  bool mouse_hidden = false, mouse_taken = false; // taken: it is the console's, and moves nothing else

  // How the game keeps to the console's own speed
  uint64_t due = 0;
  bool vsync = false, vsync_failed = false;
  int off = 0; // seconds in a row that weren't at the display's rate
  uint64_t measured_at = 0;
  int measured = 0;
  double fps = 0;
  bool longest_reset = true;
  uint64_t longest = 0;
};
Runner r;

void Crashed(int number, siginfo_t* info, void* context)
{
  crashed::Where(number, info, context);
  if (!watch::Ending()) graphics::TryAnother("its driver crashed");
  cards::WriteInCrash();
  static const char log[] = "error crashed: the game's program stopped by mistake\n";
  static const char json[] = "{\"error\": {\"code\": \"crashed\", \"message\": \"the emulator stopped by mistake\"}}\n";
  [[maybe_unused]] ssize_t wrote = write(LogFile(), log, sizeof log - 1);
  wrote = write(STDOUT_FILENO, json, sizeof json - 1);
  crashed::Callers();
  std::signal(number, SIG_DFL);
  raise(number);
}

void HandleSignals()
{
  struct sigaction end{};
  end.sa_handler = [](int) { watch::End(); };
  for (const int number : {SIGTERM, SIGINT, SIGHUP}) sigaction(number, &end, nullptr);
  struct sigaction late{};
  late.sa_handler = [](int) { if (!watch::Ending()) graphics::TryAnother("its driver doesn't answer"); };
  sigaction(SIGALRM, &late, nullptr);
  static uint8_t stack[1 << 16];
  const stack_t alternate{stack, 0, sizeof stack};
  sigaltstack(&alternate, nullptr);
  crashed::Ready();
  // The core puts one of its own before that for SIGSEGV, and passes on what isn't its
  struct sigaction crash{};
  crash.sa_sigaction = Crashed;
  crash.sa_flags = SA_ONSTACK | SA_NODEFER | SA_SIGINFO;
  for (const int number : {SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL}) sigaction(number, &crash, nullptr);
}

std::string FullPath(const std::string& path)
{
  std::error_code error;
  return fs::absolute(path, error).lexically_normal().string();
}

// The set to play, and which of its discs is first
bool ChooseDiscs(const Launch& launch, int* first, Problem* problem)
{
  const std::string wanted = FullPath(launch.path);
  std::vector<Game> games = FindGames(launch.path, problem);
  if (games.empty()) return false;
  if (games.size() > 1)
  {
    *problem = {"several-games", "there are several games in " + wanted + ": info gives the path of each"};
    return false;
  }
  r.game = games[0];
  if (!launch.discs.empty())
  {
    const Disc one = games[0].discs[0];
    r.game.discs.clear();
    for (const std::string& path : launch.discs)
    {
      const std::vector<Game> found = FindGames(path, problem);
      if (found.empty()) return false;
      const std::string full = FullPath(path);
      const auto& discs = found[0].discs;
      const auto it = std::find_if(discs.begin(), discs.end(), [&](const Disc& disc) { return disc.path == full; });
      r.game.discs.push_back(it == discs.end() ? discs[0] : *it);
    }
    const auto& discs = r.game.discs;
    // Not one of the discs named, so it comes before them
    if (std::none_of(discs.begin(), discs.end(), [&](const Disc& disc) { return disc.path == one.path || disc.path == wanted; }))
      r.game.discs.insert(r.game.discs.begin(), one);
  }
  *first = 0;
  for (size_t i = 0; i < r.game.discs.size(); ++i)
    if (r.game.discs[i].path == wanted) *first = int(i);
  return true;
}

// The core takes a set as a playlist
bool WritePlaylist(const fs::path& path)
{
  std::string text;
  for (const Disc& disc : r.game.discs)
  {
    if (disc.path.string().find_first_of("\r\n") != std::string::npos) return false;
    text += disc.path.string() + "\n";
  }
  return WriteFile(path, text.data(), text.size());
}

// The only BIOS in the core's folder is the one given. It is linked to, not copied
bool PlaceBios(const std::string& given, const fs::path& folder)
{
  constexpr size_t SIZE = 2 << 20;
  std::error_code error;
  const fs::path place = folder / "dc" / "dc_boot.bin";
  fs::remove(place, error);
  if (given.empty()) return true;
  const auto image = ReadFile(given, SIZE);
  if (!image || image->size() != SIZE) return false;
  fs::create_symlink(FullPath(given), place, error);
  return !error;
}

// Games with a mode for the broadband adapter
bool KnowsBroadband(const std::string& id)
{
  static const char* const all[] = {
    "MK51061", "MK5106150",                                                   // Quake III Arena
    "T15125N", "T15113D05", "T15113D09",                                      // Unreal Tournament
    "T17713N",                                                                // POD SpeedZone
    "MK5114950",                                                              // Toy Racer
    "HDR0129", "HDR0163", "MK51100", "MK5110050", "MK51193", "MK5119350",     // Phantasy Star Online
    "MK51102", "MK5110250", "HDR0118",                                        // Outtrigger
    "MK51065",                                                                // Bomberman Online
  };
  return std::any_of(std::begin(all), std::end(all), [&](const char* each) { return id == each; });
}

// Games that are played with a keyboard and a mouse where the console has them
bool KnowsMouse(const std::string& id)
{
  static const char* const all[] = {
    "MK51061", "MK5106150",              // Quake III Arena
    "T15125N", "T15113D05", "T15113D09", // Unreal Tournament
    "T40212N", "T17726D50",              // Soldier of Fortune
    "MK51102", "MK5110250", "HDR0118",   // Outtrigger
    "MK51144", "HDR0067", "HDR0085",     // The Typing of the Dead
  };
  return std::any_of(std::begin(all), std::end(all), [&](const char* each) { return id == each; });
}

int StoredVolume()
{
  const std::string& chosen = Get("volume");
  if (chosen != "last") return std::atoi(chosen.c_str());
  const auto text = ReadFile(DataFolder() / "volume", 8);
  return text && !text->empty() ? std::clamp(std::atoi(std::string(text->begin(), text->end()).c_str()), 0, 100) : 100;
}

void SetVolume(int percent)
{
  audio::SetVolume(percent);
  if (Get("volume") != "last") return;
  const std::string text = std::to_string(percent);
  WriteFile(DataFolder() / "volume", text.data(), text.size());
}

std::string OverlayText(const char* english, int number)
{
  char text[256];
  pogue_overlay_text(r.overlay, english, number, text, sizeof text);
  return text;
}

void ShowDiscs()
{
  const int count = core::Discs();
  if (count < 2) return;
  std::vector<std::string> names;
  std::vector<const char*> choices;
  for (int i = 0; i < count; ++i)
  {
    const int number = count == int(r.game.discs.size()) ? r.game.discs[size_t(i)].number : 0;
    names.push_back(OverlayText("Disc {number}", number ? number : i + 1));
  }
  for (const std::string& each : names) choices.push_back(each.c_str());
  const std::string text = OverlayText("Change Disc", 0);
  PogueOverlayItem item{};
  item.id = DISC_ITEM;
  item.text = text.c_str();
  item.choices = choices.data();
  item.choice_count = int32_t(choices.size());
  item.chosen = r.next_disc >= 0 ? r.next_disc : core::CurrentDisc();
  pogue_overlay_set_item(r.overlay, &item);
}

void ChangeDisc(int disc)
{
  if (lan::Linked())
  {
    Log("disc: not while others are in the network");
    ShowDiscs();
    return;
  }
  if (disc < 0 || disc >= core::Discs() || (r.next_disc < 0 && disc == core::CurrentDisc())) return;
  Log("disc: %d of %d", disc + 1, core::Discs());
  if (r.next_disc < 0 && !core::OpenTray()) return;
  r.next_disc = disc;
  r.tray = TRAY_OPEN;
  ShowDiscs();
}

void UpdateTray()
{
  if (r.next_disc < 0 || --r.tray > 0) return;
  if (!core::CloseTray(r.next_disc)) Log("error the disc %d can't be read", r.next_disc + 1);
  r.next_disc = -1;
  ShowDiscs();
}

void ShowSlot(int slot) { pogue_overlay_set_slot(r.overlay, slot, states::Time(slot)); }

void StateIsSaved(bool worked)
{
  const int slot = r.saving;
  Log("state %d: %s in %d ms, %d of them the game's", slot + 1, worked ? "saved" : "error not saved", int(SDL_GetTicks() - r.saving_since), r.saving_held);
  ShowSlot(slot);
  if (r.menu_saves) pogue_overlay_state_result(r.overlay, worked);
  r.saving = -1;
}

// The state that is being written
void FinishState(bool wait)
{
  if (r.saving < 0 || (!wait && !states::Written())) return;
  bool worked;
  {
    const watch::Away away;
    worked = states::Result();
  }
  StateIsSaved(worked);
}

void SaveState(int slot, bool menu)
{
  FinishState(true);
  r.saving = slot;
  r.menu_saves = menu;
  r.saving_since = SDL_GetTicks();
  const bool taken = states::Save(slot);
  r.saving_held = int(SDL_GetTicks() - r.saving_since);
  r.measured_at = 0, r.off = 0; // the second in which this held the game up says nothing about the display's rhythm
  if (!taken) StateIsSaved(false);
}

bool LoadState(int slot)
{
  FinishState(true);
  if (lan::Linked())
  {
    Log("state %d: not loaded while others are in the network", slot + 1);
    return false;
  }
  const uint64_t start = SDL_GetTicks();
  const bool worked = states::Load(slot);
  Log("state %d: %s in %d ms", slot + 1, worked ? "loaded" : "error not loaded", int(SDL_GetTicks() - start));
  r.measured_at = 0, r.off = 0; // the second in which this held the game up says nothing about the display's rhythm
  if (worked) r.next_disc = -1;
  lan::Again();
  ShowDiscs();
  return worked;
}

video::Rect PictureArea()
{
  video::Rect area{};
  pogue_overlay_picture_rect(r.overlay, &area.x, &area.y, &area.width, &area.height);
  return area;
}

bool Screenshot()
{
  const char* folder = SDL_GetUserFolder(SDL_FOLDER_SCREENSHOTS);
  if (!folder) folder = SDL_GetUserFolder(SDL_FOLDER_PICTURES);
  const fs::path in = folder ? fs::path(folder) : DataFolder() / "screenshots";
  std::error_code error;
  fs::create_directories(in, error);
  char time[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(time, sizeof time, " %Y-%m-%d %H-%M-%S", std::localtime(&now));
  std::string name = r.name.substr(0, 200);
  while (!ValidUtf8(name)) name.pop_back();
  for (char& c : name)
    if (c == '/' || uint8_t(c) < ' ') c = '_';
  if (name.empty() || name[0] == '.') name = "Dreamcast" + name;
  fs::path path = in / (name + time + ".png");
  for (int i = 2; fs::exists(path, error); ++i) path = in / (name + time + " " + std::to_string(i) + ".png");
  return video::SaveScreenshot(PictureArea(), core::Aspect(), path);
}

void DoActions()
{
  PogueOverlayAction action;
  while (pogue_overlay_sdl3_next_action(r.helper, &action))
  {
    switch (action.type)
    {
      case POGUE_OVERLAY_MENU_OPENED:
        input::LetGo();
        cards::Flush();
        break;
      case POGUE_OVERLAY_MENU_CLOSED: input::TakeUp(); break;
      case POGUE_OVERLAY_SET_PAUSED:
        r.wants_pause = action.a;
        break;
      case POGUE_OVERLAY_SAVE_STATE: SaveState(action.a, true); break;
      case POGUE_OVERLAY_LOAD_STATE: pogue_overlay_state_result(r.overlay, LoadState(action.a)); break;
      case POGUE_OVERLAY_SET_VOLUME: SetVolume(action.a); break;
      case POGUE_OVERLAY_SCREENSHOT: pogue_overlay_screenshot_result(r.overlay, Screenshot()); break;
      case POGUE_OVERLAY_HOST_ITEM:
        if (uint32_t(action.a) != DISC_ITEM) break;
        ChangeDisc(action.b);
        pogue_overlay_close(r.overlay);
        break;
      case POGUE_OVERLAY_QUIT: r.running = false; break;
      default: break;
    }
  }
}

// The console's own mouse is the player's as long as the game is played: in a window once they click into it
void TakeMouse(bool take)
{
  take = take && input::HasMouse() && !pogue_overlay_has_input(r.overlay) && SDL_GetKeyboardFocus() == video::Window();
  if (take == r.mouse_taken) return;
  r.mouse_taken = take;
  SDL_SetWindowRelativeMouseMode(video::Window(), take);
}

void DoEvent(const SDL_Event& event)
{
  // Controllers come and go whether or not the menu is open
  if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED) input::Event(event);
  if (!input::Ours(event)) return;
  if (event.type == SDL_EVENT_MOUSE_MOTION)
  {
    r.mouse_at = SDL_GetTicks();
    if (r.mouse_hidden) SDL_ShowCursor(), r.mouse_hidden = false;
  }
  // Another display can have another rate
  if (event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || event.type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
      event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN)
    r.vsync_failed = false, r.due = 0, r.measured_at = 0;
  if (event.type == SDL_EVENT_KEY_DOWN && (event.key.scancode == SDL_SCANCODE_F11 ||
                                           (event.key.scancode == SDL_SCANCODE_RETURN && event.key.mod & SDL_KMOD_ALT)))
  {
    if (!event.key.repeat && !video::Inside()) SDL_SetWindowFullscreen(video::Window(), !(SDL_GetWindowFlags(video::Window()) & SDL_WINDOW_FULLSCREEN));
    return;
  }
  if (pogue_overlay_sdl3_event(r.helper, &event)) return;
  if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && input::HasMouse() && !r.mouse_taken && !script::Active())
  {
    // The click that takes the mouse isn't the game's
    TakeMouse(true);
    return;
  }
  if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) r.running = false;
  if (event.type != SDL_EVENT_GAMEPAD_ADDED && event.type != SDL_EVENT_GAMEPAD_REMOVED) input::Event(event);
}

void Draw()
{
  int width, height;
  SDL_GetWindowSizeInPixels(video::Window(), &width, &height);
  const video::Rect area = PictureArea();
  video::Draw(area, core::Aspect());
  if (On("show_fps")) video::DrawNumber(area, int(std::lround(r.fps)));
  pogue_overlay_gl_draw(r.gl, r.overlay, width, height);
}

// The display's own rhythm is the smoothest, where it is the console's too
void ChooseVsync()
{
  static const bool x11 = std::string_view(SDL_GetCurrentVideoDriver()) == "x11";
  const double display = video::DisplayRate(), times = std::round(display / core::Rate());
  const bool same = times >= 1 && std::abs(display / times / core::Rate() - 1) < 0.007;
  r.vsync = same && !r.vsync_failed && !r.fast && !lan::Linked();
  // Else the clock decides. X11 without a compositor would show parts of two pictures, and there a hidden window doesn't
  // wait, as it can on Wayland, which never shows parts
  video::SetVsync(r.vsync ? int(times) : x11 && !r.fast);
  Log("pace: %.3f frames a second, the display %.3f, %s", core::Rate(), display, r.vsync ? "with the display" : "by the clock");
}

void Pace()
{
  const uint64_t period = uint64_t(double(SECOND) / core::Rate()), now = SDL_GetTicksNS();
  if (!r.due)
  {
    ChooseVsync();
    r.due = now;
  }
  r.due += period;
  // Never faster than the others in the network, who can't follow
  if (r.fast && !lan::Linked())
  {
    r.due = now; // or it would wait for all that time at once when it finds one
    return;
  }
  // Held up for long: go on from here rather than hurry after it
  if (now > r.due + 4 * period) r.due = now;
  if (r.vsync) return;
  if (now < r.due) SDL_DelayPrecise(r.due - now);
}

void MeasurePace()
{
  const uint64_t now = SDL_GetTicksNS();
  static uint64_t last;
  if (!r.longest_reset) r.longest = std::max(r.longest, now - last);
  r.longest_reset = false;
  last = now;
  if (!r.measured_at) r.measured_at = now, r.measured = 0;
  else if (++r.measured, now - r.measured_at >= SECOND)
  {
    r.fps = double(r.measured) * SECOND / double(now - r.measured_at);
    // The display doesn't keep the rate it said, or a hidden window is held back. One second says nothing about it: the first
    // frames don't wait, and loading a state holds one up
    r.off = r.vsync && std::abs(r.fps / core::Rate() - 1) > 0.02 ? r.off + 1 : 0;
    if (r.off >= 2)
    {
      Log("warning pace: %.2f frames a second with the display", r.fps);
      r.vsync_failed = true;
      r.due = 0, r.off = 0;
    }
    r.measured_at = now, r.measured = 0;
  }
}

void HangHere(const char* place)
{
  if (s_hang != place) return;
  s_hang.clear();
  Log("hang: %s", place);
  const uint64_t until = SDL_GetTicks() + uint64_t(s_hang_seconds) * 1000;
  while (SDL_GetTicks() < until || !s_hang_seconds) {}
}

// For tests: what the player does while the main thread is stuck, and so can't run the script
void DoLater(const std::string& what, double seconds)
{
  static std::string action;
  action = what;
  SDL_AddTimer(Uint32(seconds * 1000), [](void*, SDL_TimerID, Uint32) -> Uint32 {
    SDL_Event event{};
    const SDL_WindowID window = SDL_GetWindowID(video::Window());
    if (action == "close")
    {
      event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
      event.window.windowID = window;
      SDL_PushEvent(&event);
    }
    else if (action == "button")
    {
      int width, height;
      SDL_GetWindowSize(video::Window(), &width, &height);
      for (const bool down : {true, false})
      {
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.windowID = window;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = float(width - 10), event.button.y = 10;
        SDL_PushEvent(&event);
      }
    }
    else if (action == "keys")
      for (const SDL_Scancode code : {SDL_SCANCODE_LSHIFT, SDL_SCANCODE_ESCAPE})
      {
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = window;
        event.key.scancode = code;
        event.key.mod = SDL_KMOD_LSHIFT;
        event.key.down = true;
        SDL_PushEvent(&event);
      }
    return 0;
  }, nullptr);
}

void DoScript(const std::vector<std::string>& words)
{
  const std::string &what = words[0], &value = words.size() > 1 ? words[1] : what;
  const int number = std::atoi(value.c_str());
  if (what == "quit") r.running = false;
  else if (what == "shot") video::SaveScreenshot(PictureArea(), core::Aspect(), value);
  else if (what == "window")
  {
    Draw();
    video::SaveWindow(value);
  }
  else if (what == "save") SaveState(number - 1, false);
  else if (what == "load") LoadState(number - 1);
  else if (what == "disc") ChangeDisc(number - 1);
  else if (what == "fast") r.fast = value == "on", r.due = 0;
  else if (what == "menu") pogue_overlay_open(r.overlay);
  else if (what == "crash") *static_cast<volatile int*>(nullptr) = 0;
  else if (what == "term") raise(SIGTERM);
  else if (what == "hang")
  {
    if (value == "sound") audio::Hang(), Log("hang: sound");
    else if (value == "disk") cards::Hang(), Log("hang: disk");
    else s_hang = value, s_hang_seconds = words.size() > 2 ? std::atoi(words[2].c_str()) : 0;
  }
  else if (what == "later" && words.size() > 2) DoLater(words[2], std::atof(value.c_str()));
  else if (what == "card") cards::Change();
  else if (what == "held")
  {
    const Pads pads = input::Now();
    Log("held: %x %x, %s%s", unsigned(pads.port[0].buttons), unsigned(pads.port[1].buttons), pogue_overlay_has_input(r.overlay) ? "menu" : "game",
        SDL_GetKeyboardFocus() ? "" : ", not in front");
  }
  else if (what == "shake") input::Rumble(unsigned(number - 1), RETRO_RUMBLE_STRONG, 0x8000);
  else if (what == "report")
  {
    const audio::Report sound = audio::Measure();
    Log("report: %.2f frames a second, longest %.1f ms; sound waiting %.1f/%.1f/%.1f ms, ran out %d times", r.fps, double(r.longest) / 1e6,
        sound.lowest, sound.average, sound.highest, sound.ran_out);
    r.longest = 0;
    if (lan::Linked()) lan::Report();
  }
  else Log("error script: %s?", what.c_str());
}

// The main thread is stuck, and a second one looks at what the player does. All of it is dealt with as ever if the main
// thread comes back, so this only looks for the wish to end
bool WantsOut(uint64_t stuck)
{
  constexpr uint64_t FROZEN = 10'000; // no disk or driver takes that long, so the menu won't open any more
  constexpr uint64_t FOR_MENU = 2'500;
  constexpr float BAR = 32, BUTTON = 46; // the title bar's, before its scale
  static SDL_Event events[256];
  if (SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED)) return true;
  const bool keyboard = input::HasKeyboard();
  int count = !keyboard ? 0 : SDL_PeepEvents(events, int(std::size(events)), SDL_PEEKEVENT, SDL_EVENT_MOUSE_BUTTON_UP, SDL_EVENT_MOUSE_BUTTON_UP);
  int width, height;
  SDL_GetWindowSizeInPixels(video::Window(), &width, &height);
  const float density = SDL_GetWindowPixelDensity(video::Window()), bar = float(pogue_overlay_bar_height(r.overlay));
  for (int i = 0; i < count; ++i)
  {
    const SDL_MouseButtonEvent& button = events[i].button;
    const float x = button.x * density, y = button.y * density;
    if (button.button == SDL_BUTTON_LEFT && x >= float(width) - bar * BUTTON / BAR &&
        pogue_overlay_spot(r.overlay, x, y) == POGUE_OVERLAY_SPOT_BUTTON)
      return true;
  }
  if (!r.menu || stuck < FROZEN) return false;
  // What opens the menu, where quitting is
  const uint64_t now = SDL_GetTicksNS();
  const auto waited = [now](uint64_t at) { return now >= at + FOR_MENU * 1'000'000; };
  count = !keyboard ? 0 : SDL_PeepEvents(events, int(std::size(events)), SDL_PEEKEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_DOWN);
  for (int i = 0; i < count; ++i)
    if (events[i].key.scancode == SDL_SCANCODE_ESCAPE && events[i].key.mod & SDL_KMOD_SHIFT && waited(events[i].key.timestamp)) return true;
  count = SDL_PeepEvents(events, int(std::size(events)), SDL_PEEKEVENT, SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP);
  std::map<SDL_JoystickID, unsigned> held;
  for (int i = 0; i < count; ++i)
  {
    const SDL_GamepadButtonEvent& button = events[i].gbutton;
    const unsigned bit = button.button == SDL_GAMEPAD_BUTTON_BACK ? 1 : button.button == SDL_GAMEPAD_BUTTON_EAST ? 2 : 0;
    unsigned& now_held = held[button.which];
    now_held = button.down ? now_held | bit : now_held & ~bit;
    if (now_held == 3 && waited(button.timestamp)) return true;
  }
  return false;
}

void Loop()
{
  while (r.running && !watch::Ending())
  {
    script::Run(DoScript);
    if (!r.running) break;
    SDL_Event event;
    if (r.paused && !r.fast)
    {
      // Nothing moves but the menu
      const int32_t change = pogue_overlay_next_change(r.overlay);
      if (SDL_WaitEventTimeout(&event, script::Active() ? 15 : change < 0 ? 100 : std::clamp(change, 8, 100))) DoEvent(event);
    }
    while (SDL_PollEvent(&event)) DoEvent(event);
    pogue_overlay_sdl3_update(r.helper);
    DoActions();
    FinishState(false);
    if (!r.running) break;
    TakeMouse(r.mouse_taken || (!video::Inside() && SDL_GetWindowFlags(video::Window()) & SDL_WINDOW_FULLSCREEN));
    lan::Update();
    if (const bool pause = r.wants_pause && !lan::Linked(); pause != r.paused)
    {
      r.paused = pause;
      audio::SetPaused(pause);
    }
    if (static bool was; was != lan::Linked()) was = !was, r.due = 0;
    if (!r.mouse_hidden && !pogue_overlay_has_input(r.overlay) && SDL_GetTicks() - r.mouse_at > MOUSE_IDLE)
      SDL_HideCursor(), r.mouse_hidden = true;
    if (!r.paused)
    {
      arena::Update();
      lan::Begin();
      {
        const watch::Away away;
        HangHere("frame");
        core::RunFrame();
      }
      if (core::Ended())
      {
        Log("the console is off");
        r.running = false;
      }
      UpdateTray();
      cards::Update();
    }
    Draw();
    {
      const watch::Away away;
      HangHere("picture");
      video::Show();
    }
    graphics::Works();
    if (r.paused)
    {
      r.due = 0, r.measured_at = 0, r.longest_reset = true;
      continue;
    }
    MeasurePace();
    Pace();
  }
}

void MakeOverlay(const Launch& launch)
{
  PogueOverlaySettings settings;
  pogue_overlay_settings_init(&settings);
  if (!launch.title.empty() || !settings.title) settings.title = r.name.c_str();
  else r.name = settings.title;
  r.menu = settings.menu;
  if (video::Inside()) settings.bar = false;
  settings.log = [](void*, const char* line) { Log("menu: %s", line); };
  r.overlay = pogue_overlay_new(&settings);
}

// What the desktop knows the window by: POGUE_OVERLAY_APP_ID, the name of the game's own desktop entry, else "pogue-game".
// Not Pogue's own, as its entry's picture would then stand for every game
const char* AppId()
{
  const char* given = std::getenv("POGUE_OVERLAY_APP_ID");
  const size_t length = given ? std::strlen(given) : 0;
  const auto fine = [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-' || c == '_'; };
  const bool fits = length && length <= 200 && std::all_of(given, given + length, fine);
  return fits ? given : "pogue-game";
}

void SetIcon()
{
  const char* path = std::getenv("POGUE_OVERLAY_ICON");
  if (SDL_Surface* icon = path && *path ? SDL_LoadPNG(path) : nullptr)
  {
    SDL_SetWindowIcon(video::Window(), icon);
    SDL_DestroySurface(icon);
  }
}

int End(int status)
{
  watch::End(status);
  HangHere("end");
  input::Close();
  audio::Close();
  if (r.gl) pogue_overlay_gl_free(r.gl);
  if (r.helper) pogue_overlay_sdl3_detach(r.helper);
  if (r.overlay) pogue_overlay_free(r.overlay);
  video::Close();
  if (!video::Gone()) SDL_Quit();
  return status;
}

} // namespace

int Play(const Launch& launch)
{
  const uint64_t started = SDL_GetTicks();
  std::error_code error;
  const fs::path data = DataFolder();
  Problem problem;
  int first = 0;
  if (!ChooseDiscs(launch, &first, &problem)) return Fail(problem.code.c_str(), problem.message);
  if (!script::Read()) return Fail("bad-script", "FLYCAST_POGUE_SCRIPT can't be read");
  const std::string id = r.game.discs[0].set;
  const fs::path core_folder = data / "core" / id, states_folder = data / "states" / id,
                 cards_folder = data / "cards" / (Get("memory_cards") == "shared" ? "shared" : id);
  for (const fs::path& folder : {core_folder / "dc", states_folder, cards_folder}) fs::create_directories(folder, error);
  if (error || access(core_folder.c_str(), W_OK) || access(states_folder.c_str(), W_OK) || access(cards_folder.c_str(), W_OK))
    return Fail("data-folder", "can't write to " + data.string());
  const uint64_t asked = SDL_GetTicks();
  if (!cards::Lock(cards_folder)) return Fail("already-running", "the game is running already");
  const int waited = int(SDL_GetTicks() - asked);
  StartLog(graphics::AnotherTry());
  Log("flycast-pogue %s, core %s", FLYCAST_POGUE_VERSION, GIT_VERSION);
  if (waited > 10) Log("the game was still ending: waited %d ms for it", waited);
  const std::string& bios = launch.bios.empty() ? Get("bios") : launch.bios;
  if (!PlaceBios(bios, core_folder)) return Fail("bad-bios", "not a Dreamcast BIOS: " + bios);
  if (bios.empty() && r.game.discs[0].needs_bios)
    return Fail("needs-bios", "this game only runs with the BIOS of a console you own: --bios names it");

  core::Start start;
  start.game = r.game.discs[size_t(first)].path;
  start.first = start.game.string();
  if (r.game.discs.size() > 1)
  {
    start.game = states_folder / "discs.m3u";
    start.disc = first;
    if (!WritePlaylist(start.game)) return Fail("data-folder", "can't write to " + data.string());
  }
  r.name = !launch.title.empty() ? launch.title : r.game.discs[0].name;

  watch::Start();
  HandleSignals();
  graphics::Choose();
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  SDL_SetAppMetadata(r.name.c_str(), nullptr, AppId());
  input::Prepare();
  if (!SDL_Init(SDL_INIT_VIDEO)) return Fail("no-window", std::string("no window can be shown: ") + SDL_GetError());
  MakeOverlay(launch);
  const bool wide = On("widescreen");
  if (!video::Open(r.name, launch.windowed, wide, pogue_overlay_sdl3_window_flags(r.overlay)))
  {
    const std::string reason = SDL_GetError();
    graphics::TryAnother(reason.c_str());
    return Fail("no-window", "no window with OpenGL 3.3 can be shown: " + reason), End(1);
  }
  SetIcon();
  r.helper = pogue_overlay_sdl3_attach(r.overlay, video::Window());
  input::Share(r.helper);
  r.gl = pogue_overlay_gl_new(reinterpret_cast<PogueOverlayGLFunction (*)(const char*)>(SDL_GL_GetProcAddress));
  video::Show();
  graphics::Opened();
  if (!video::Accelerated()) graphics::TryAnother("the processor draws in its place");

  // After the menu, which opens all it finds as it starts, and from here on those it is told of
  if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) Log("warning controllers: %s", SDL_GetError());
  script::Start();
  start.folder = core_folder;
  start.card = cards::Give;
  // Controllers first, then a keyboard and a mouse where there is room for both
  const int players = input::Players();
  const std::string& typing = Get("keyboard_mouse");
  const bool desk = players <= 2 && input::HasKeyboard() && (typing == "on" || (typing == "auto" && KnowsMouse(id)));
  start.ports.assign(4, RETRO_DEVICE_NONE);
  std::fill(start.ports.begin(), start.ports.begin() + players, unsigned(RETRO_DEVICE_JOYPAD));
  if (desk) start.ports[size_t(players)] = RETRO_DEVICE_KEYBOARD, start.ports[size_t(players) + 1] = RETRO_DEVICE_MOUSE;
  input::Open(desk ? players : -1, desk ? players + 1 : -1);
  const std::string& network = Get("network");
  const bool broadband = network == "broadband" || (network == "auto" && KnowsBroadband(id));
  if (broadband) arena::Prepare(id);
  if (network != "off") lan::Prepare({r.game.discs[0].name, core_folder, Get("lan_peers")});
  const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(video::Window()));
  int lines = mode ? int(float(mode->h) * mode->pixel_density) : 1080;
  if (video::Inside())
  {
    // As high as the picture is in a part of the screen, which can be narrower than it
    int width;
    SDL_GetWindowSizeInPixels(video::Window(), &width, &lines);
    lines = std::min(lines, wide ? width * 9 / 16 : width * 3 / 4);
  }
  start.options = CoreOptions(lines, video::Newer(), broadband);
  if (!cards::Open(players) || !core::Load(start))
  {
    graphics::TryAnother("the game doesn't start with it");
    Fail("core-failed", "the game can't be started: log.txt says why");
    core::Unload();
    return End(1);
  }
  Log("game: %s, %s, %d disc(s), %d times the resolution%s%s", id.c_str(), r.game.discs[0].name.c_str(), int(r.game.discs.size()),
      ResolutionScale(lines), desk ? ", with a keyboard and a mouse" : "", broadband ? ", with a broadband adapter" : "");
  audio::Open();
  const int volume = StoredVolume();
  audio::SetVolume(volume);
  states::Open(states_folder);
  pogue_overlay_set_state_slots(r.overlay, states::SLOTS);
  for (int slot = 0; slot < states::SLOTS; ++slot) ShowSlot(slot);
  pogue_overlay_set_volume(r.overlay, volume);
  pogue_overlay_set_screenshot(r.overlay, true);
  ShowDiscs();
  r.mouse_at = SDL_GetTicks();
  Log("started in %d ms", int(SDL_GetTicks() - started));

  watch::Look(WantsOut);
  Loop();
  Log(watch::Ending() ? "told to end" : "ended");
  FinishState(true);
  watch::End();
  lan::Close();
  const bool saved = cards::Flush();
  core::Unload();
  if (!saved) return Fail("card-not-saved", "a memory card can't be written to " + cards_folder.string()), End(1);
  return End(0);
}

int PrintSaves(const std::string& path)
{
  Problem problem;
  const std::vector<Game> games = FindGames(path, &problem);
  if (games.empty()) return Fail(problem.code.c_str(), problem.message);
  if (games.size() > 1) return Fail("several-games", "there are several games in " + path + ": info gives the path of each");
  const bool shared = Get("memory_cards") == "shared";
  Json().Open('{').Key("saves").Open('[').Text("cards/" + (shared ? "shared" : games[0].discs[0].set)).Close(']').Key("shared").Bool(shared).Close('}').Print();
  return 0;
}

} // namespace pogue
