// The settings --set takes. A few have names of their own, for players; core.NAME is any of Flycast's.
#pragma once

#include "common.h"

#include <map>

namespace pogue {

// Takes NAME=VALUE; returns what is wrong with it, or nothing
std::string Set(const std::string& text);
const std::string& Get(const std::string& name);
bool On(const std::string& name);
// The core's own settings that were given, as NAME=VALUE
std::vector<std::string> GivenToCore();
int PrintSettings();

// What the core is told, by the names in libretro_core_options.h without "reicast_". `picture_height` is of the display, in
// pixels; `exact` whether the graphics card can sort by pixels; `broadband` which of the network adapters is in the console.
std::map<std::string, std::string> CoreOptions(int picture_height, bool exact, bool broadband);
int ResolutionScale(int picture_height);

} // namespace pogue
