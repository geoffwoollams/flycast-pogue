#include "input.h"

#include "types.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <tuple>
#include <vector>

// What the console's keyboards hold: the core looks at these
extern u8 kb_key[4][6];
extern u8 kb_shift[4];

namespace pogue {

namespace {

constexpr int PORTS = Pads::PORTS;

struct Key
{
  SDL_Scancode code;
  int button;       // of the console, or -1
  int axis, toward; // of the sticks
};

// By a key's place, so that WASD stays together on every keyboard
const Key KEYS[] = {
  {SDL_SCANCODE_UP, RETRO_DEVICE_ID_JOYPAD_UP, 0, 0},        {SDL_SCANCODE_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN, 0, 0},
  {SDL_SCANCODE_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT, 0, 0},    {SDL_SCANCODE_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT, 0, 0},
  {SDL_SCANCODE_SPACE, RETRO_DEVICE_ID_JOYPAD_B, 0, 0},      {SDL_SCANCODE_C, RETRO_DEVICE_ID_JOYPAD_A, 0, 0},
  {SDL_SCANCODE_R, RETRO_DEVICE_ID_JOYPAD_Y, 0, 0},          {SDL_SCANCODE_F, RETRO_DEVICE_ID_JOYPAD_X, 0, 0},
  {SDL_SCANCODE_Q, RETRO_DEVICE_ID_JOYPAD_L2, 0, 0},         {SDL_SCANCODE_E, RETRO_DEVICE_ID_JOYPAD_R2, 0, 0},
  {SDL_SCANCODE_Z, RETRO_DEVICE_ID_JOYPAD_L2, 0, 0},         {SDL_SCANCODE_X, RETRO_DEVICE_ID_JOYPAD_R2, 0, 0},
  {SDL_SCANCODE_RETURN, RETRO_DEVICE_ID_JOYPAD_START, 0, 0}, {SDL_SCANCODE_ESCAPE, RETRO_DEVICE_ID_JOYPAD_START, 0, 0},
  {SDL_SCANCODE_A, -1, SDL_GAMEPAD_AXIS_LEFTX, -1},          {SDL_SCANCODE_D, -1, SDL_GAMEPAD_AXIS_LEFTX, 1},
  {SDL_SCANCODE_W, -1, SDL_GAMEPAD_AXIS_LEFTY, -1},          {SDL_SCANCODE_S, -1, SDL_GAMEPAD_AXIS_LEFTY, 1},
  {SDL_SCANCODE_J, -1, SDL_GAMEPAD_AXIS_RIGHTX, -1},         {SDL_SCANCODE_L, -1, SDL_GAMEPAD_AXIS_RIGHTX, 1},
  {SDL_SCANCODE_I, -1, SDL_GAMEPAD_AXIS_RIGHTY, -1},         {SDL_SCANCODE_K, -1, SDL_GAMEPAD_AXIS_RIGHTY, 1},
};

// By its place too: the lowest of the four is A, whatever it is called on this controller. The console has two triggers and no
// shoulder buttons, so those are the triggers all the way in
int ButtonFor(int button)
{
  switch (button)
  {
    case SDL_GAMEPAD_BUTTON_SOUTH: return RETRO_DEVICE_ID_JOYPAD_B;
    case SDL_GAMEPAD_BUTTON_EAST: return RETRO_DEVICE_ID_JOYPAD_A;
    case SDL_GAMEPAD_BUTTON_WEST: return RETRO_DEVICE_ID_JOYPAD_Y;
    case SDL_GAMEPAD_BUTTON_NORTH: return RETRO_DEVICE_ID_JOYPAD_X;
    case SDL_GAMEPAD_BUTTON_START: return RETRO_DEVICE_ID_JOYPAD_START;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return RETRO_DEVICE_ID_JOYPAD_L2;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return RETRO_DEVICE_ID_JOYPAD_R2;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return RETRO_DEVICE_ID_JOYPAD_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return RETRO_DEVICE_ID_JOYPAD_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return RETRO_DEVICE_ID_JOYPAD_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return RETRO_DEVICE_ID_JOYPAD_RIGHT;
    default: return -1;
  }
}

struct Device
{
  SDL_Gamepad* gamepad = nullptr; // null: the keyboard
  std::string id;
  int port = 0;
  uint32_t buttons = 0;
  int axes[SDL_GAMEPAD_AXIS_COUNT] = {};
  uint16_t shake[2] = {};
  uint64_t shaken_at = 0;
};

std::map<std::string, int> s_players; // a device's id: its port
std::map<SDL_JoystickID, Device> s_devices; // 0: the keyboard
bool s_only; // the devices of s_players, and no others
PogueOverlaySDL3* s_helper;

// The console's own keyboard and mouse, in these ports; -1: it has none
int s_keyboard = -1, s_mouse = -1;
std::vector<int> s_keys; // held, the last one last
float s_moved[2], s_turned;
unsigned s_mouse_buttons;

void TellKeyboard()
{
  if (s_keyboard < 0) return;
  // Its numbers for keys are those of USB, as SDL's are
  uint8_t shift = 0;
  std::vector<int> plain;
  for (const int key : s_keys)
    if (key >= SDL_SCANCODE_LCTRL && key <= SDL_SCANCODE_RGUI) shift |= uint8_t(1 << (key - SDL_SCANCODE_LCTRL));
    else plain.push_back(key);
  kb_shift[s_keyboard] = shift;
  for (size_t i = 0; i < 6; ++i) kb_key[s_keyboard][i] = i < plain.size() ? uint8_t(plain[i]) : 0;
}

int PortOf(const std::string& id)
{
  const auto it = s_players.find(id);
  return it == s_players.end() ? 0 : it->second;
}

// Every controller seen since the start, also one that is unplugged now: its id waits for it
struct Known
{
  std::string id, model;
  std::string serial; // empty: it has none
  std::string place;  // where it is plugged in; empty: the system doesn't say
  SDL_JoystickID joystick = 0; // 0: unplugged
  bool gone = false; // unplugged, and SDL will only say so later
};
std::vector<Known> s_known;
std::vector<Known> s_unsure; // plugged in, and it can't be told yet which of several that are away each is

// The line that starts with `name`, without it
std::string Line(const fs::path& path, const std::string& name = "")
{
  std::ifstream file(path);
  for (std::string line; std::getline(file, line);)
    if (line.compare(0, name.size(), name) == 0) return line.substr(name.size());
  return {};
}

// What the system says of a controller without opening it. Its number there changes each time it is plugged in, and the order
// SDL finds them in can too, but not these
Known Look(SDL_JoystickID joystick)
{
  Known known;
  known.joystick = joystick;
  const SDL_GUID model = SDL_GetJoystickGUIDForID(joystick);
  if (known.gone = std::all_of(std::begin(model.data), std::end(model.data), [](Uint8 byte) { return !byte; }); known.gone) return known;
  char guid[33];
  SDL_GUIDToString(model, guid, sizeof guid);
  known.model = guid;
  const char* path = SDL_GetJoystickPathForID(joystick);
  const std::string node = path ? fs::path(path).filename().string() : "";
  fs::path device;
  if (node.compare(0, 5, "event") == 0)
  {
    device = fs::path("/sys/class/input") / node / "device";
    known.serial = Line(device / "uniq");
    known.place = Line(device / "phys");
  }
  else if (node.compare(0, 6, "hidraw") == 0)
  {
    device = fs::path("/sys/class/hidraw") / node / "device";
    known.serial = Line(device / "uevent", "HID_UNIQ=");
    known.place = Line(device / "uevent", "HID_PHYS=");
  }
  if (known.serial.find_first_not_of("0:-. ") == known.serial.npos) known.serial.clear(); // it has none, and says 000000
  if (device.empty()) return known;
  // Else it would take a number here and not in another copy
  std::error_code error;
  known.gone = fs::exists(device.parent_path().parent_path(), error) && !fs::exists(device, error);
  // Several on one receiver have the same place, and an interface each: 1-2:1.0
  for (const fs::path& part : fs::canonical(device, error))
  {
    const std::string name = part.string();
    if (std::isdigit(uint8_t(name[0])) && name.find('-') != name.npos && name.find(':') != name.npos) known.place += " " + name;
  }
  return known;
}

// Which of the controllers that were unplugged this one is, or null
Known* Returned(const Known& now)
{
  const auto only = [&](auto fits) {
    Known* found = nullptr;
    int count = 0;
    for (Known& each : s_known)
      if (!each.joystick && each.model == now.model && fits(each)) found = &each, ++count;
    return count == 1 ? found : nullptr;
  };
  if (Known* same = only([&](const Known& k) { return k.serial == now.serial && k.place == now.place && !(k.serial + k.place).empty(); })) return same;
  if (!now.serial.empty())
    if (Known* moved = only([&](const Known& k) { return k.serial == now.serial; })) return moved;
  // In another socket. With two of them away there is no telling which it is
  if (Known* moved = now.serial.empty() ? only([](const Known&) { return true; }) : nullptr; moved && moved->serial.empty()) return moved;
  if (s_only) return nullptr;
  const auto any = std::find_if(s_known.begin(), s_known.end(), [&](const Known& k) { return !k.joystick && k.model == now.model; });
  return any == s_known.end() ? nullptr : &*any;
}

// The controller's model, and which of several alike it is
const Known& Name(const Known& now)
{
  if (Known* before = Returned(now))
  {
    const std::string id = before->id;
    *before = now;
    before->id = id;
    return *before;
  }
  Known known = now;
  known.id = now.model;
  for (int count = 2; std::any_of(s_known.begin(), s_known.end(), [&](const Known& k) { return k.id == known.id; }); ++count)
    known.id = now.model + "#" + std::to_string(count);
  s_known.push_back(known);
  return s_known.back();
}

// An order that is the same in every program that looks now
bool Before(const Known& a, const Known& b) { return std::tie(a.model, a.serial, a.place) < std::tie(b.model, b.serial, b.place); }

// The ones that are away and could be this one, as far as can be told
std::vector<Known*> Away(const Known& now)
{
  std::vector<Known*> away;
  for (Known& k : s_known)
    if (!k.joystick && k.model == now.model && k.serial == now.serial) away.push_back(&k);
  return away;
}

// All that are plugged in, in that order
std::vector<Known> LookAtAll()
{
  std::vector<Known> all;
  int count = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&count);
  for (int i = 0; i < count; ++i)
    if (const Known now = Look(ids[i]); !now.gone) all.push_back(now);
  SDL_free(ids);
  std::stable_sort(all.begin(), all.end(), Before);
  return all;
}

// Opens it, if it is for this copy
void Use(const Known& now, const std::string& id)
{
  const char* name = SDL_GetGamepadNameForID(now.joystick);
  // Of a Bluetooth one, which has a serial number, it is this computer's address: not for a log
  const std::string at = now.serial.empty() && !now.place.empty() ? "; at " + now.place : "";
  if (s_only && !s_players.count(id))
  {
    // Not opened, so nothing comes from it and nothing goes to it
    Log("controller: %s, %s, not for this copy%s", id.c_str(), name ? name : "", at.c_str());
    return;
  }
  Device device;
  device.gamepad = SDL_OpenGamepad(now.joystick);
  if (!device.gamepad)
  {
    Log("warning controller: %s can't be opened: %s", id.c_str(), SDL_GetError());
    return;
  }
  device.id = id;
  device.port = PortOf(id);
  Log("controller: %s, %s, player %d%s", id.c_str(), name ? name : "", device.port + 1, at.c_str());
  s_devices[now.joystick] = device;
}

// Once as many are back as were away they are what they were, in the same order
void Settle(const Known& last)
{
  std::vector<Known*> away = Away(last);
  std::vector<Known> back;
  for (const Known& k : s_unsure)
    if (k.model == last.model && k.serial == last.serial) back.push_back(k);
  if (back.empty() || back.size() < away.size()) return;
  s_unsure.erase(std::remove_if(s_unsure.begin(), s_unsure.end(), [&](const Known& k) { return k.model == last.model && k.serial == last.serial; }), s_unsure.end());
  std::stable_sort(away.begin(), away.end(), [](const Known* a, const Known* b) { return Before(*a, *b); });
  std::stable_sort(back.begin(), back.end(), Before);
  std::vector<std::string> ids;
  for (size_t i = 0; i < away.size(); ++i)
  {
    ids.push_back(away[i]->id);
    *away[i] = back[i];
    away[i]->id = ids[i];
  }
  for (size_t i = 0; i < back.size(); ++i)
  {
    Use(back[i], i < ids.size() ? ids[i] : std::string(Name(back[i]).id));
    // The menu wasn't told of it before
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_ADDED;
    event.gdevice.which = back[i].joystick;
    if (s_devices.count(back[i].joystick)) SDL_PushEvent(&event);
  }
}

void Add(const Known& now)
{
  const auto same = [&](const Known& k) { return k.joystick == now.joystick; };
  if (now.gone || std::any_of(s_known.begin(), s_known.end(), same) || std::any_of(s_unsure.begin(), s_unsure.end(), same)) return;
  if (s_only && !Returned(now) && !Away(now).empty())
  {
    Log("controller: %s, which of those that are away isn't known yet", now.model.c_str());
    s_unsure.push_back(now);
  }
  else Use(now, std::string(Name(now).id));
  Settle(now);
}

void Shake(Device& device, uint16_t strong, uint16_t weak)
{
  // (one that another program has now is that one's to shake)
  if (device.gamepad && !pogue_overlay_sdl3_hears(s_helper, SDL_GetGamepadID(device.gamepad))) strong = weak = 0;
  // The controller stops by itself after a while, should this program be gone
  const uint64_t now = SDL_GetTicks();
  if (strong == device.shake[0] && weak == device.shake[1] && (!(strong | weak) || now - device.shaken_at < 1000)) return;
  device.shake[0] = strong, device.shake[1] = weak;
  device.shaken_at = now;
  if (device.gamepad) SDL_RumbleGamepad(device.gamepad, strong, weak, strong | weak ? 2000 : 0);
}

} // namespace

bool AddPlayer(const std::string& value)
{
  const size_t equals = value.rfind('=');
  if (equals == value.npos || !equals || equals + 2 != value.size()) return false;
  const int player = value[equals + 1] - '0';
  if (player < 1 || player > PORTS) return false;
  s_players[value.substr(0, equals)] = player - 1;
  return true;
}

void OnlyPlayers() { s_only = true; }

int PrintControllers()
{
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  if (!SDL_Init(SDL_INIT_GAMEPAD)) return Fail("controllers-failed", std::string("the controllers can't be read: ") + SDL_GetError());
  Json json;
  json.Open('[');
  for (const Known& each : LookAtAll())
  {
    const char* name = SDL_GetGamepadNameForID(each.joystick);
    json.Open('{').Key("id").Text(Name(each).id).Key("name").Text(name ? name : "").Close('}');
  }
  json.Close(']').Print();
  SDL_Quit();
  return 0;
}

namespace input {

int Players()
{
  int most = 1;
  for (const auto& [id, port] : s_players) most = std::max(most, port + 1);
  return most;
}

void Prepare()
{
  // The window of another copy may be the one in front
  if (s_only) SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1", SDL_HINT_OVERRIDE);
}

void Share(PogueOverlaySDL3* helper)
{
  s_helper = helper;
  if (!s_only) return;
  std::vector<const char*> ids;
  for (const auto& [id, port] : s_players) ids.push_back(id.c_str());
  static const char* none;
  pogue_overlay_sdl3_give(helper, ids.empty() ? &none : ids.data(), int(ids.size()));
}

void Open(int keyboard, int mouse)
{
  s_keyboard = keyboard, s_mouse = mouse;
  if (HasKeyboard())
  {
    s_devices[0].id = "keyboard";
    s_devices[0].port = PortOf("keyboard");
  }
  for (const Known& each : LookAtAll()) Add(each);
}

void Close()
{
  LetGo();
  for (auto& [id, device] : s_devices)
    if (device.gamepad) SDL_CloseGamepad(device.gamepad);
  s_devices.clear();
}

bool HasKeyboard() { return !s_only || s_players.count("keyboard"); }

bool Ours(const SDL_Event& event)
{
  if (!s_only) return true;
  if ((event.type >= SDL_EVENT_KEY_DOWN && event.type < SDL_EVENT_JOYSTICK_AXIS_MOTION) ||
      (event.type >= SDL_EVENT_FINGER_DOWN && event.type <= SDL_EVENT_FINGER_CANCELED) ||
      (event.type >= SDL_EVENT_PEN_PROXIMITY_IN && event.type <= SDL_EVENT_PEN_AXIS) || event.type == SDL_EVENT_WINDOW_HIT_TEST)
    return HasKeyboard();
  // `which` is at the same place in all of them
  if (event.type >= SDL_EVENT_JOYSTICK_AXIS_MOTION && event.type < SDL_EVENT_FINGER_DOWN)
    return event.type == SDL_EVENT_GAMEPAD_REMOVED || s_devices.count(event.gdevice.which);
  return true;
}

void Event(const SDL_Event& event)
{
  switch (event.type)
  {
    case SDL_EVENT_GAMEPAD_ADDED:
      if (SDL_IsGamepad(event.gdevice.which)) Add(Look(event.gdevice.which));
      break;
    case SDL_EVENT_GAMEPAD_REMOVED:
      for (Known& each : s_known)
        if (each.joystick == event.gdevice.which) each.joystick = 0;
      s_unsure.erase(std::remove_if(s_unsure.begin(), s_unsure.end(), [&](const Known& k) { return k.joystick == event.gdevice.which; }), s_unsure.end());
      if (const auto it = s_devices.find(event.gdevice.which); it != s_devices.end())
      {
        SDL_CloseGamepad(it->second.gamepad);
        s_devices.erase(it);
      }
      break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
      if (const auto it = s_devices.find(event.gbutton.which); it != s_devices.end())
        if (const int button = ButtonFor(event.gbutton.button); button >= 0)
        {
          if (event.gbutton.down) it->second.buttons |= 1u << button;
          else it->second.buttons &= ~(1u << button);
        }
      break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
      if (const auto it = s_devices.find(event.gaxis.which); it != s_devices.end() && event.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT)
        it->second.axes[event.gaxis.axis] = event.gaxis.value;
      break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    {
      if (event.key.repeat) break;
      if (s_keyboard >= 0)
      {
        const int code = int(event.key.scancode);
        s_keys.erase(std::remove(s_keys.begin(), s_keys.end(), code), s_keys.end());
        if (event.key.down && code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_RGUI) s_keys.push_back(code);
        TellKeyboard();
        break;
      }
      Device& keyboard = s_devices[0];
      for (const Key& key : KEYS)
      {
        if (key.code != event.key.scancode) continue;
        if (key.button >= 0)
        {
          if (event.key.down) keyboard.buttons |= 1u << key.button;
          else keyboard.buttons &= ~(1u << key.button);
        }
        // The key pressed last counts, and letting go of the other one changes nothing
        else if (event.key.down) keyboard.axes[key.axis] = key.toward * 32767;
        else if (keyboard.axes[key.axis] == key.toward * 32767) keyboard.axes[key.axis] = 0;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: s_moved[0] += event.motion.xrel, s_moved[1] += event.motion.yrel; break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: s_mouse_buttons |= 1u << event.button.button; break;
    case SDL_EVENT_MOUSE_BUTTON_UP: s_mouse_buttons &= ~(1u << event.button.button); break;
    case SDL_EVENT_MOUSE_WHEEL: s_turned += event.wheel.y; break;
    default: break;
  }
}

bool HasMouse() { return s_mouse >= 0; }

void LetGo()
{
  s_keys.clear();
  TellKeyboard();
  s_moved[0] = s_moved[1] = s_turned = 0;
  s_mouse_buttons = 0;
  for (auto& [id, device] : s_devices)
  {
    device.buttons = 0;
    std::fill(std::begin(device.axes), std::end(device.axes), 0);
    Shake(device, 0, 0);
  }
}

void TakeUp()
{
  for (auto& [id, device] : s_devices)
    for (int axis = 0; device.gamepad && axis < SDL_GAMEPAD_AXIS_COUNT; ++axis)
      device.axes[axis] = SDL_GetGamepadAxis(device.gamepad, SDL_GamepadAxis(axis));
}

int16_t State(unsigned port, unsigned device, unsigned index, unsigned id)
{
  if (device == RETRO_DEVICE_MOUSE)
  {
    if (int(port) != s_mouse) return 0;
    switch (id)
    {
      case RETRO_DEVICE_ID_MOUSE_X:
      case RETRO_DEVICE_ID_MOUSE_Y:
      {
        // What is told is gone; what is left of a whole step stays for the next
        float& moved = s_moved[id == RETRO_DEVICE_ID_MOUSE_Y];
        const float whole = std::trunc(moved);
        moved -= whole;
        return int16_t(std::clamp(whole, -32767.0f, 32767.0f));
      }
      case RETRO_DEVICE_ID_MOUSE_LEFT: return s_mouse_buttons >> SDL_BUTTON_LEFT & 1;
      case RETRO_DEVICE_ID_MOUSE_RIGHT: return s_mouse_buttons >> SDL_BUTTON_RIGHT & 1;
      case RETRO_DEVICE_ID_MOUSE_MIDDLE: return s_mouse_buttons >> SDL_BUTTON_MIDDLE & 1;
      case RETRO_DEVICE_ID_MOUSE_WHEELUP: return s_turned >= 1 ? --s_turned, 1 : 0;
      case RETRO_DEVICE_ID_MOUSE_WHEELDOWN: return s_turned <= -1 ? ++s_turned, 1 : 0;
      default: return 0;
    }
  }
  if (device == RETRO_DEVICE_ANALOG)
  {
    int axis;
    if (index == RETRO_DEVICE_INDEX_ANALOG_BUTTON && id == RETRO_DEVICE_ID_JOYPAD_L2) axis = SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
    else if (index == RETRO_DEVICE_INDEX_ANALOG_BUTTON && id == RETRO_DEVICE_ID_JOYPAD_R2) axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    else if (index <= RETRO_DEVICE_INDEX_ANALOG_RIGHT && id <= RETRO_DEVICE_ID_ANALOG_Y) axis = int(index * 2 + id);
    else return 0;
    int most = 0;
    for (const auto& [joystick, each] : s_devices)
      if (each.port == int(port) && std::abs(each.axes[axis]) > std::abs(most)) most = each.axes[axis];
    return int16_t(std::clamp(most, -32767, 32767));
  }
  if (device != RETRO_DEVICE_JOYPAD) return 0;
  uint32_t buttons = 0;
  for (const auto& [joystick, each] : s_devices)
    if (each.port == int(port)) buttons |= each.buttons;
  return id == RETRO_DEVICE_ID_JOYPAD_MASK ? int16_t(buttons) : int16_t(id < 16 && buttons >> id & 1);
}

Pads Now()
{
  Pads pads;
  for (unsigned port = 0; port < unsigned(PORTS); ++port)
  {
    pads.port[port].buttons = uint16_t(State(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK));
    for (unsigned axis = 0; axis < 4; ++axis)
      pads.port[port].axes[axis] = std::max<int16_t>(State(port, RETRO_DEVICE_ANALOG, axis / 2, axis % 2), -32767);
  }
  return pads;
}

bool Rumble(unsigned port, retro_rumble_effect effect, uint16_t strength)
{
  for (auto& [joystick, device] : s_devices)
  {
    if (!device.gamepad || device.port != int(port)) continue;
    // The console's vibration pack has one motor
    if (effect == RETRO_RUMBLE_STRONG) Shake(device, strength, strength);
  }
  return true;
}

} // namespace input
} // namespace pogue
