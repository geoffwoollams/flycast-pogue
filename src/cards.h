// The memory units (VMUs): in the core while a game runs, and in files that always hold a whole one.
#pragma once

#include "common.h"

namespace pogue::cards {

// The folder they are in, for this program alone: false if another one has it. One that is ending may still write what was
// saved last, and is waited for
bool Lock(const fs::path& folder);
// This program is ending: another start waits for it, rather than say that the game is running. For signal handlers too
void Ending();
// Reads the files, before the game is loaded. False if there is one that can't be read or put aside
bool Open(int ports);
// For the core: what is on the unit it plugs in
bool Give(int port, uint8_t* data, size_t size);
// Once a frame: writes a unit once the game has stopped writing to it
void Update();
// Now, and waits for it. False if one couldn't be written
bool Flush();
// A state has the units as they were then. They stay as they are now: a state must not take a save away
void Restore();
// All that is safe in a signal handler
void WriteInCrash();

// What keeps the folder this program's
int LockFile();

// For tests: a byte of the first unit is another, as when a game saves; and a disk that no longer answers
void Change();
void Hang();

} // namespace pogue::cards
