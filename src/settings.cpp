#include "settings.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace pogue {

namespace {

struct Setting
{
  const char* name;
  const char* fallback;
  std::vector<const char*> values; // empty: a number from `least` to `most`, or any text if those are both 0
  int least, most;
  const char* about;
};

const std::vector<const char*> SWITCH = {"on", "off"};

const Setting SETTINGS[] = {
  {"resolution", "auto", {"auto", "1", "2", "3", "4", "5", "6", "7", "8"}, 0, 0,
   "Times the console's resolution 3D is drawn at; auto fits the display"},
  {"widescreen", "off", SWITCH, 0, 0, "3D scenes fill a 16:9 picture; menus and flat pictures are stretched"},
  {"texture_filter", "off", {"off", "sharp", "smooth", "xbrz"}, 0, 0,
   "off: as each game wants it; sharp or smooth: all textures; xbrz: they are drawn anew with more detail"},
  {"transparency", "auto", {"auto", "fast", "exact"}, 0, 0,
   "How see-through things are sorted; exact is right everywhere, and needs a fast graphics card with OpenGL 4.3; auto is fast"},
  {"screen", "smooth", {"smooth", "sharp", "scanlines"}, 0, 0, "How the picture is made larger; scanlines look like an old television"},
  {"cable", "vga", {"vga", "rgb", "composite"}, 0, 0, "What the console thinks it is connected with; games that can't use vga get composite"},
  {"language", "auto", {"auto", "english", "german", "french", "spanish", "italian", "japanese"}, 0, 0,
   "The console's own language, which many games go by; auto: the desktop's, if the console has it"},
  {"region", "auto", {"auto", "america", "europe", "japan"}, 0, 0, "Where the console is from; auto: where the disc is from"},
  {"fast_loading", "off", SWITCH, 0, 0, "The disc is read faster; a few games have trouble with it"},
  {"rumble", "on", SWITCH, 0, 0, "The controller shakes"},
  {"memory_cards", "game", {"game", "shared"}, 0, 0, "A memory unit for each game, or one for all"},
  {"vmu_screen", "on", SWITCH, 0, 0, "The small screen of the memory unit, in a corner of the picture, in games that draw on it"},
  {"keyboard_mouse", "auto", {"auto", "on", "off"}, 0, 0,
   "The console has a keyboard and a mouse too, and yours are those; auto: in games that are played with them"},
  {"network", "auto", {"auto", "broadband", "off"}, 0, 0,
   "Games for the console's network adapters find each other on the local network and over a VPN; auto: the adapter the game knows"},
  {"lan_peers", "", {}, 0, 0, "Other computers with the game that aren't found by themselves: addresses or names, with commas between"},
  {"bios", "", {}, 0, 0, "The BIOS of a console you own, two megabytes, for the few games that need it. --bios goes before it"},
  {"show_fps", "off", SWITCH, 0, 0, "Frames a second in a corner of the picture"},
  {"volume", "last", {}, 0, 100, "0 to 100; without it, as it was last time"},
  {"graphics_card", "auto", {"auto", "fast", "saving"}, 0, 0, "With two of them: the fast one, or the one that saves power; auto: the fast one"},
};

std::map<std::string, std::string> g_set;

const Setting* Find(const std::string& name)
{
  for (const Setting& setting : SETTINGS)
    if (name == setting.name) return &setting;
  return nullptr;
}

} // namespace

std::string Set(const std::string& text)
{
  const size_t equals = text.find('=');
  if (equals == text.npos) return "--set takes NAME=VALUE, not " + text;
  const std::string name = text.substr(0, equals), value = text.substr(equals + 1);
  if (name.compare(0, 5, "core.") != 0)
  {
    const Setting* setting = Find(name);
    if (!setting) return "there is no setting " + name;
    if (!setting->values.empty())
    {
      if (std::none_of(setting->values.begin(), setting->values.end(), [&](const char* v) { return value == v; }))
        return name + " can't be " + value;
    }
    else if (!setting->most)
    {
      if (value.size() > 2000 || std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < ' ' || c == 127; }) || !ValidUtf8(value)) return name + " can't be that";
    }
    else if (value.empty() || value.size() > 3 || value.find_first_not_of("0123456789") != value.npos ||
             std::atoi(value.c_str()) < setting->least || std::atoi(value.c_str()) > setting->most)
      return name + " can't be " + value;
  }
  g_set[name] = value;
  return {};
}

const std::string& Get(const std::string& name)
{
  const auto it = g_set.find(name);
  if (it == g_set.end()) return g_set[name] = Find(name)->fallback;
  return it->second;
}

bool On(const std::string& name) { return Get(name) == "on"; }

std::vector<std::string> GivenToCore()
{
  std::vector<std::string> all;
  for (const auto& [name, value] : g_set)
    if (name.compare(0, 5, "core.") == 0) all.push_back(name + "=" + value);
  return all;
}

int PrintSettings()
{
  Json json;
  json.Open('[');
  for (const Setting& setting : SETTINGS)
  {
    json.Open('{').Key("name").Text(setting.name).Key("default").Text(setting.fallback);
    if (setting.values.empty() && !setting.most) json.Key("text").Bool(true);
    else if (setting.values.empty()) json.Key("least").Number(setting.least).Key("most").Number(setting.most);
    else
    {
      json.Key("values").Open('[');
      for (const char* value : setting.values) json.Text(value);
      json.Close(']');
    }
    json.Key("about").Text(setting.about).Close('}');
  }
  // Not for --set: a program that lists it takes this option of launch
  json.Open('{').Key("name").Text("--only-players").Key("default").Text("off").Key("option").Bool(true);
  json.Key("about").Text("Devices that --player doesn't name are ignored, the keyboard and mouse included").Close('}');
  json.Close(']').Print();
  return 0;
}

int ResolutionScale(int picture_height)
{
  const std::string& chosen = Get("resolution");
  if (chosen != "auto") return std::atoi(chosen.c_str());
  // The console's picture has 480 lines
  return std::clamp((picture_height + 479) / 480, 2, 5);
}

// The desktop's, as gettext finds it, if the console has it
static std::string Language()
{
  const std::string& chosen = Get("language");
  if (chosen != "auto") return chosen;
  static const std::pair<const char*, const char*> all[] = {{"en", "english"}, {"de", "german"}, {"fr", "french"}, {"es", "spanish"}, {"it", "italian"}, {"ja", "japanese"}};
  for (const char* name : {"LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"})
  {
    const char* value = std::getenv(name);
    if (!value || !*value) continue;
    const std::string list = std::string(value) + ":";
    for (size_t at = 0, end; (end = list.find(':', at)) != list.npos; at = end + 1)
      for (const auto& [code, language] : all)
        if (list.compare(at, 2, code) == 0 && !std::isalpha(uint8_t(list[at + 2]))) return language;
    if (std::string_view(name) != "LANGUAGE") break;
  }
  return "english";
}

std::map<std::string, std::string> CoreOptions(int picture_height, bool exact, bool broadband)
{
  const auto yes = [](bool on) { return on ? "enabled" : "disabled"; };
  const auto title = [](std::string word) {
    word[0] = char(std::toupper(uint8_t(word[0])));
    return word;
  };
  const std::string height = std::to_string(ResolutionScale(picture_height) * 480), width = std::to_string(ResolutionScale(picture_height) * 640);
  const std::string &region = Get("region"), &filter = Get("texture_filter"), &cable = Get("cable");
  std::map<std::string, std::string> core = {
    // A frame of the console for each of ours, and nothing on other threads that would change when
    {"threaded_rendering", "disabled"},
    {"auto_skip_frame", "disabled"},
    {"detect_vsync_swap_interval", "disabled"},
    {"internal_resolution", width + "x" + height},
    {"alpha_sorting", Get("transparency") == "exact" && exact ? "per-pixel (accurate)" : "per-triangle (normal)"},
    {"widescreen_hack", yes(On("widescreen"))},
    {"widescreen_cheats", "disabled"},
    {"texture_filtering", filter == "sharp" ? "1" : filter == "smooth" ? "2" : "0"},
    {"texupscale", filter == "xbrz" ? "4" : "1"},
    {"anisotropic_filtering", "4"},
    {"enable_dsp", "enabled"},
    {"cable_type", cable == "vga" ? "VGA" : cable == "rgb" ? "TV (RGB)" : "TV (Composite)"},
    {"region", region == "auto" ? "Default" : region == "america" ? "USA" : title(region)},
    {"broadcast", region == "auto" ? "Default" : region == "europe" ? "PAL" : "NTSC"},
    {"language", title(Language())},
    {"gdrom_fast_loading", yes(On("fast_loading"))},
    {"hle_bios", "disabled"}, // the player's own is used where there is one (game.cpp)
    {"emulate_bba", yes(broadband)},
    {"upnp", "disabled"},
    {"dcnet", "disabled"},
    {"digital_triggers", "disabled"},
    {"analog_stick_deadzone", "10%"},
    {"trigger_deadzone", "0%"},
  };
  // Small, above the picture's own corner
  for (int i = 1; i <= 4; ++i)
  {
    const std::string vmu = "vmu" + std::to_string(i) + "_screen_", port = "device_port" + std::to_string(i) + "_slot";
    core[vmu + "display"] = yes(On("vmu_screen"));
    core[vmu + "position"] = i == 1 ? "Upper Left" : i == 2 ? "Upper Right" : i == 3 ? "Lower Left" : "Lower Right";
    core[vmu + "size_mult"] = "1x";
    core[vmu + "opacity"] = "70%";
    core[port + "1"] = "VMU";
    core[port + "2"] = On("rumble") ? "Purupuru" : "None";
  }
  for (const auto& [name, value] : g_set)
    if (name.compare(0, 5, "core.") == 0) core[name.substr(5)] = value;
  return core;
}

} // namespace pogue
