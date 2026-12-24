#include "script.h"

#include "core.h"
#include "lan.h"
#include "video.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

namespace pogue::script {

namespace {

std::multimap<long, std::vector<std::string>> s_commands; // by turn
bool s_active;
long s_turn;
SDL_Joystick* s_pads[4];
int s_count = 1;
bool s_alike; // all of one model
std::string s_colour;
bool s_colours; // the script asks for them

const std::map<std::string, int> BUTTONS = {
  {"a", SDL_GAMEPAD_BUTTON_SOUTH}, {"b", SDL_GAMEPAD_BUTTON_EAST}, {"x", SDL_GAMEPAD_BUTTON_WEST}, {"y", SDL_GAMEPAD_BUTTON_NORTH},
  {"back", SDL_GAMEPAD_BUTTON_BACK}, {"guide", SDL_GAMEPAD_BUTTON_GUIDE}, {"start", SDL_GAMEPAD_BUTTON_START},
  {"l1", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {"r1", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}, {"up", SDL_GAMEPAD_BUTTON_DPAD_UP},
  {"down", SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {"left", SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {"right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT}};
const std::map<std::string, int> AXES = {
  {"lx", SDL_GAMEPAD_AXIS_LEFTX}, {"ly", SDL_GAMEPAD_AXIS_LEFTY}, {"rx", SDL_GAMEPAD_AXIS_RIGHTX},
  {"ry", SDL_GAMEPAD_AXIS_RIGHTY}, {"l", SDL_GAMEPAD_AXIS_LEFT_TRIGGER}, {"r", SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}};

SDL_Joystick* AddPad(int number)
{
  static const std::string names[] = {"Script 1", "Script 2", "Script 3", "Script 4"};
  SDL_VirtualJoystickDesc pad;
  SDL_INIT_INTERFACE(&pad);
  pad.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  pad.vendor_id = 0xFFFF, pad.product_id = 0xFFFF;
  pad.naxes = SDL_GAMEPAD_AXIS_COUNT;
  pad.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  pad.name = names[s_alike ? 0 : number].c_str();
  pad.userdata = reinterpret_cast<void*>(intptr_t(number + 1));
  pad.Rumble = [](void* data, Uint16 strong, Uint16 weak) {
    Log("script: rumble %u %u at turn %ld of %d", strong, weak, s_turn, int(reinterpret_cast<intptr_t>(data)));
    return true;
  };
  return SDL_OpenJoystick(SDL_AttachVirtualJoystick(&pad));
}

void Key(const std::string& name, bool down)
{
  SDL_Event event{};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.windowID = SDL_GetWindowID(video::Window());
  event.key.scancode = SDL_GetScancodeFromName(name.c_str());
  event.key.down = down;
  SDL_PushEvent(&event);
}

// A button as [PAD:]NAME
void Set(std::string name, float value)
{
  SDL_Joystick* pad = s_pads[0];
  if (name.size() > 2 && name[1] == ':') pad = s_pads[std::clamp(name[0] - '1', 0, 3)], name.erase(0, 2);
  if (const auto it = BUTTONS.find(name); it != BUTTONS.end()) SDL_SetJoystickVirtualButton(pad, it->second, value != 0);
  else if (const auto at = AXES.find(name); at != AXES.end())
  {
    // A trigger at rest is at the least end of its axis
    if (at->second >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER) value = value * 2 - 1;
    SDL_SetJoystickVirtualAxis(pad, at->second, Sint16(std::clamp(value, -1.0f, 1.0f) * 32767));
  }
  else Log("error script: no button %s", name.c_str());
}

// What the test disc for networks shows, and since when: the clock is the same for all copies on a computer
void Colour()
{
  static const std::map<uint16_t, std::string> COLOURS = {{0xF800, "red"}, {0xFFE0, "yellow"}, {0x07E0, "green"}, {0x001F, "blue"}};
  const auto it = COLOURS.find(core::Pixel());
  const std::string now = it == COLOURS.end() ? "" : it->second;
  if (now == s_colour) return;
  s_colour = now;
  SDL_Time time = 0;
  SDL_GetCurrentTime(&time);
  Log("script: %s at turn %ld, %lld ms", now.empty() ? "no colour" : now.c_str(), s_turn, static_cast<long long>(time / 1'000'000 % 1'000'000));
}

// Whether a command still has to wait; -1 if it isn't one that does. Several copies come to the same point with them, however
// fast each of them is:
//   linked [N]     N other consoles are in the network, or at least one
//   alone          none is any more
//   colour NAME    the test disc shows it
//   until PATH...  all of these are there: what `mark PATH` makes
int Waits(const std::vector<std::string>& words)
{
  if (words[0] == "linked") return lan::Others() < (words.size() > 1 ? std::atoi(words[1].c_str()) : 1);
  if (words[0] == "alone") return lan::Linked();
  if (words[0] == "colour" && words.size() > 1) return s_colour != words[1];
  std::error_code error;
  if (words[0] == "until") return !std::all_of(words.begin() + 1, words.end(), [&](const std::string& path) { return fs::exists(path, error); });
  return -1;
}

} // namespace

bool Active() { return s_active; }

bool Read()
{
  const char* path = std::getenv("FLYCAST_POGUE_SCRIPT");
  if (!path || !*path) return true;
  std::ifstream file(path);
  if (!file) return false;
  s_active = true;
  bool background = true;
  long turn = 0;
  for (std::string line; std::getline(file, line);)
  {
    std::istringstream text(line);
    std::vector<std::string> words;
    for (std::string word; text >> word;) words.push_back(word);
    if (words.empty() || words[0][0] == '#') continue;
    // A number is a turn, +NUMBER that long after the line before; without either it is at the same time
    if (words[0][0] == '+' || (words[0][0] >= '0' && words[0][0] <= '9'))
    {
      const long number = std::atol(words[0].c_str() + (words[0][0] == '+'));
      turn = words[0][0] == '+' ? turn + number : number;
      words.erase(words.begin());
    }
    if (words.empty()) continue;
    if (words[0] == "background" && words.size() > 1) background = words[1] == "on";
    else if (words[0] == "pads" && words.size() > 1) s_count = std::clamp(std::atoi(words[1].c_str()), 0, 4), s_alike = words.size() > 2;
    else if ((words[0] == "press" || words[0] == "key") && words.size() > 1)
    {
      const long time = words.size() > 2 ? std::atol(words[2].c_str()) : 6;
      const bool key = words[0] == "key";
      s_commands.emplace(turn, std::vector<std::string>{key ? "keydown" : "hold", words[1]});
      s_commands.emplace(turn + time, std::vector<std::string>{key ? "keyup" : "release", words[1]});
    }
    // repeat BUTTON EVERY TIMES
    else if (words[0] == "repeat" && words.size() > 3)
      for (int i = 0; i < std::atoi(words[3].c_str()); ++i)
      {
        s_commands.emplace(turn + i * std::atol(words[2].c_str()), std::vector<std::string>{"hold", words[1]});
        s_commands.emplace(turn + i * std::atol(words[2].c_str()) + 6, std::vector<std::string>{"release", words[1]});
      }
    else
    {
      s_colours |= words[0] == "colour";
      s_commands.emplace(turn, words);
    }
  }
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, background ? "1" : "0");
  return true;
}

void Start()
{
  if (!s_active) return;
  for (int i = 0; i < s_count; ++i) s_pads[i] = AddPad(i);
  for (int i = 0; i < s_count; ++i)
    for (const char* trigger : {"l", "r"}) Set(std::to_string(i + 1) + ":" + trigger, 0);
  SDL_UpdateJoysticks();
}

void Run(void (*other)(const std::vector<std::string>& words))
{
  if (!s_active) return;
  if (s_colours) Colour();
  static uint64_t waiting_since;
  for (auto it = s_commands.begin(); it != s_commands.end() && it->first <= s_turn; it = s_commands.erase(it))
  {
    const std::vector<std::string>& words = it->second;
    // The turns stop until it is so
    if (const int waits = Waits(words); waits >= 0)
    {
      if (!waiting_since) waiting_since = SDL_GetTicks();
      if (waits) return;
      std::string all;
      for (const std::string& word : words) all += (all.empty() ? "" : " ") + word;
      Log("script: %s after %d ms", all.c_str(), int(SDL_GetTicks() - waiting_since));
      waiting_since = 0;
      continue;
    }
    if (words[0] == "hold" && words.size() > 1) Set(words[1], words.size() > 2 ? std::strtof(words[2].c_str(), nullptr) : 1);
    else if (words[0] == "release" && words.size() > 1) Set(words[1], 0);
    else if (words[0] == "keydown" && words.size() > 1) Key(words[1], true);
    else if (words[0] == "keyup" && words.size() > 1) Key(words[1], false);
    // mouse X Y, or mouse BUTTON on|off
    else if (words[0] == "mouse" && words.size() > 2)
    {
      SDL_Event event{};
      const bool button = words[2] == "on" || words[2] == "off";
      event.type = !button ? SDL_EVENT_MOUSE_MOTION : words[2] == "on" ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
      event.motion.windowID = SDL_GetWindowID(video::Window());
      if (button) event.button.button = Uint8(std::atoi(words[1].c_str())), event.button.down = words[2] == "on", event.button.x = 200, event.button.y = 200;
      else event.motion.x = event.motion.y = 200, event.motion.xrel = std::strtof(words[1].c_str(), nullptr), event.motion.yrel = std::strtof(words[2].c_str(), nullptr);
      SDL_PushEvent(&event);
    }
    else if (words[0] == "unplug" || words[0] == "plug")
    {
      const int pad = words.size() > 1 ? std::clamp(std::atoi(words[1].c_str()), 1, 4) - 1 : 0;
      if (words[0] == "unplug") SDL_DetachVirtualJoystick(SDL_GetJoystickID(s_pads[pad]));
      else
      {
        s_pads[pad] = AddPad(pad);
        for (const char* trigger : {"l", "r"}) Set(std::to_string(pad + 1) + ":" + trigger, 0);
      }
    }
    else if (words[0] == "mark" && words.size() > 1) std::ofstream(words[1]) << s_turn;
    else other(words);
  }
  ++s_turn;
}

} // namespace pogue::script
