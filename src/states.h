// Saved states: a file for each slot.
#pragma once

#include "common.h"

namespace pogue::states {

constexpr int SLOTS = 10;

void Open(const fs::path& folder);
// Takes the state now; packing and writing it takes a thread of its own, one at a time. False: there is nothing to write
bool Save(int slot);
// Whether that thread is done, and then how it went, which is asked once. It waits for the thread
bool Written();
bool Result();
bool Load(int slot);
// When it was saved, in seconds since 1970; 0: never
int64_t Time(int slot);

} // namespace pogue::states
