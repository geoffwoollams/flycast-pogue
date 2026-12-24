// The console's network adapter, in a network of its own that all copies of this program with the same game share: on this
// computer, on the local network, and wherever else they can reach each other.
//
// To the game it is a plain Ethernet with a router that hands out addresses and leads nowhere. Between computers each of its
// frames is a UDP message.
#pragma once

#include "common.h"

namespace pogue::lan {

struct Game
{
  std::string name;  // the same for all of its releases, so that those can meet
  fs::path folder;   // where what this console is called is kept
  std::string peers; // the setting lan_peers
};

// Before the core is loaded. Nothing is open until a game switches the adapter on
void Prepare(const Game& game);
void Close();
// Once for each turn of the main loop, whether the game runs or not
void Update();
// Before each frame of the console
void Begin();
// After a state was loaded, in which the time is another
void Again();

// Another console is in the network: the game goes on while the menu is open, as it does there
bool Linked();
int Others(); // how many
void Report();

} // namespace pogue::lan
