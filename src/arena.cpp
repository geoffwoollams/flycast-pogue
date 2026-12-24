#include "arena.h"
#include "types.h"
#include "hw/mem/addrspace.h"
#include "hw/sh4/sh4_mem.h"

#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cstring>

namespace pogue::arena {

namespace {

// arena_sh4.c, compiled: it starts with the addresses of its functions. It goes where the console's own loader was, which
// has done its work by then
extern "C" const uint8_t flycast_pogue_arena[], flycast_pogue_arena_end[];
constexpr uint32_t HELPER = 0x8C00B900;

constexpr uint32_t PROGRAM = 0x8C010000, PLACES = 4;      // as many as the game knows on a server
constexpr uint32_t GO_ONLINE = 0x8C0526A0, ACCOUNT = 0x8C5267CC; // the game's own function, and what it takes
constexpr uint32_t CLIENTS = 0x8C4D30C8, CLIENT_SIZE = 0x18330;
constexpr uint32_t RUNNING = 0x8C3E9E20, MAP = 0x8C4D30B8, KIND = 0x8C51E534, MOST = 0x8C51E51C; // console variables

struct Change { uint32_t at, was, is; };

std::vector<Change> s_changes; // of 16 bits each
bool s_on;

bool InMemory(uint32_t at, uint32_t size) { return at >= PROGRAM && at < 0x8D000000 && size <= 0x8D000000 - at; }
uint16_t Get16(uint32_t at) { uint16_t value; std::memcpy(&value, &mem_b[at & 0xFFFFFF], 2); return value; }
uint32_t Get32(uint32_t at) { uint32_t value; std::memcpy(&value, &mem_b[at & 0xFFFFFF], 4); return value; }

// One of the game's console variables: its number, and its text
int Number(uint32_t variable)
{
  const uint32_t at = Get32(variable);
  return at % 4 == 0 && InMemory(at, 36) ? int(Get32(at + 32)) : 0;
}

std::string Text(uint32_t variable)
{
  const uint32_t at = Get32(variable), text = at % 4 == 0 && InMemory(at, 36) ? Get32(at + 4) : 0;
  std::string value;
  for (uint32_t i = 0; i < 64 && InMemory(text, i + 1); ++i)
  {
    const char c = char(mem_b[(text + i) & 0xFFFFFF]);
    if (!SDL_isalnum(uint8_t(c)) && c != '_') break;
    value += c;
  }
  return value;
}

} // namespace

void Prepare(const std::string& id)
{
  s_on = id == "MK51061";
  s_changes.clear();
  const auto add = [](uint32_t at, uint32_t was, uint32_t is) { s_changes.push_back({at, was & 0xFFFF, is & 0xFFFF}), s_changes.push_back({at + 2, was >> 16, is >> 16}); };
  const auto word = [](size_t at) { uint32_t value; std::memcpy(&value, flycast_pogue_arena + at, 4); return value; };
  for (size_t at = 0; at + 4 <= size_t(flycast_pogue_arena_end - flycast_pogue_arena); at += 4) add(uint32_t(HELPER + at), 0, word(at));
  add(0x8C0947BC, 0x8C091DB0, word(0)); // called at each turn of the server
  add(0x8C0747D8, 0x8C04E8B0, word(4)); // with each message from the network
  add(0x8C0947F0, 0x8C095122, word(8)); // to tell everyone what they see
  add(0x8C094170, 0x8C0950EC, word(12)); // and when the match is over
  // Fight, in Multi Player: always four places, rather than one for each who plays here (add r3,r2 -> mov #4,r2)
  s_changes.push_back({0x8C0A2566, 0x323C, 0xE200 | PLACES});
  // and it goes online, in place of leaving the server without a name, which it is anyway
  add(0x8C0A263C, 0x8C0F6A98, ACCOUNT);
  add(0x8C0A2640, 0x8C074EB6, GO_ONLINE);
}

static bool Changed() { return Get16(s_changes.back().at) == s_changes.back().is; }

void Update()
{
  // The last one is the last made: with it there, all are. A state from before them brings the game's own back
  if (!s_on || Changed()) return;
  for (const Change& change : s_changes)
    if (Get16(change.at) != change.was && Get16(change.at) != change.is) return;
  for (const Change& change : s_changes) addrspace::write16(change.at, uint16_t(change.is));
  Log("network: a match that is started here is open to others");
}

std::string Match()
{
  if (!s_on || !Changed() || !Number(RUNNING)) return {};
  const int most = std::clamp(Number(MOST), 0, int(PLACES));
  const uint32_t clients = Get32(CLIENTS);
  if (clients % 4 || !InMemory(clients, PLACES * CLIENT_SIZE)) return {};
  int here = 0;
  for (int i = 0; i < most; ++i) here += Get32(clients + uint32_t(i) * CLIENT_SIZE) >= 2; // connected, or further
  return "\\protocol\\43\\hostname\\Dreamcast\\mapname\\" + Text(MAP) + "\\clients\\" + std::to_string(here) + "\\sv_maxclients\\" + std::to_string(most) +
         "\\gametype\\" + std::to_string(Number(KIND));
}

} // namespace pogue::arena
