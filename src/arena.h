// Quake III Arena, played together. On the console it only joins matches that are on servers: one that is started on a console
// is for those in front of it. Here others in the network can join that as well.
//
// The game's server has all it takes. What it lacks is done here, in the console's memory while the game runs: going online
// when a match starts, places for others, and telling those who look for a match about it.
#pragma once

#include "common.h"

namespace pogue::arena {

// Only for the release it knows; nothing happens in another
void Prepare(const std::string& id);
// Before each frame of the console
void Update();
// What the match here is, as the game's servers tell it; empty if there is none
std::string Match();

} // namespace pogue::arena
