#include "cards.h"

#include "core.h"

#include "types.h"
#include "hw/maple/maple_if.h"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <future>
#include <thread>

namespace pogue::cards {

namespace {

constexpr int PORTS = 4;
constexpr int QUIET = 30; // frames without a write: the game is done, half a second after
constexpr int AGAIN = 600; // frames until a write that failed is tried again
constexpr int LONGEST_END = 30'000; // milliseconds: a slow disk has that long to take what an ending game writes
constexpr size_t SIZE = 128 * 1024, ROOT = 255 * 512;
using Data = std::array<uint8_t, SIZE>;

struct Card
{
  bool used = false, filled = false;
  std::string path, draft;
  Data seen, written; // as of the last look, and in the file
  int quiet = 0, wait = 0;
  std::future<bool> writing;
  Data being_written;
};

Card s_cards[PORTS];
fs::path s_folder;
int s_lock = -1;
bool s_flushing;
std::atomic<bool> s_hang;

// The first bytes of its last block say that it is formatted
bool Formatted(const uint8_t* data) { return std::all_of(data + ROOT, data + ROOT + 16, [](uint8_t byte) { return byte == 0x55; }); }

const uint8_t* InConsole(int port)
{
  size_t size = 0;
  const uint8_t* data = s_cards[port].used ? core::Card(port, &size) : nullptr;
  return size == SIZE ? data : nullptr;
}

bool Finish(Card& card)
{
  if (!card.writing.valid()) return true;
  if (card.writing.get())
  {
    card.written = card.being_written;
    card.wait = 0;
    return true;
  }
  Log("error the memory unit %s can't be written", card.path.c_str());
  card.wait = AGAIN;
  return false;
}

// On a thread of its own, as a disk can take longer than a frame
void Write(Card& card)
{
  Finish(card);
  card.being_written = card.seen;
  card.writing = std::async(std::launch::async, [&card] {
    while (s_hang) sleep(1);
    return WriteFile(card.path, card.being_written.data(), card.being_written.size());
  });
}

} // namespace

bool Lock(const fs::path& folder)
{
  s_folder = folder;
  // Held until the program ends
  s_lock = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (s_lock < 0) return false;
  // Alone it is a game that runs; shared, one that ends
  for (int waited = 0; flock(s_lock, LOCK_EX | LOCK_NB); waited += 20)
  {
    if (errno != EWOULDBLOCK || waited >= LONGEST_END || flock(s_lock, LOCK_SH | LOCK_NB)) return false;
    if (!waited) Log("the game is still ending: waiting for it");
    flock(s_lock, LOCK_UN);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return true;
}

void Ending()
{
  const int error = errno;
  if (s_lock >= 0) flock(s_lock, LOCK_SH | LOCK_NB);
  errno = error;
}

int LockFile() { return s_lock; }

bool Open(int ports)
{
  for (int port = 0; port < std::min(ports, PORTS); ++port)
  {
    Card& card = s_cards[port];
    card.path = (s_folder / ("vmu" + std::to_string(port + 1) + ".bin")).string();
    card.draft = card.path + ".crash";
    card.used = true;
    std::error_code error;
    if (!fs::exists(card.path, error)) continue;
    const auto data = ReadFile(card.path, SIZE);
    if (data && data->size() == SIZE && Formatted(data->data()))
    {
      std::copy(data->begin(), data->end(), card.seen.begin());
      card.written = card.seen;
      card.filled = true;
      continue;
    }
    // Not a memory unit's: keep it, and start with a new one
    Log("error %s isn't from a memory unit", card.path.c_str());
    fs::rename(card.path, card.path + ".damaged", error);
    if (error) return false;
  }
  return true;
}

bool Give(int port, uint8_t* data, size_t size)
{
  if (port < 0 || port >= PORTS || size != SIZE || !s_cards[port].filled) return false;
  std::memcpy(data, s_cards[port].seen.data(), size);
  return true;
}

void Update()
{
  for (int port = 0; port < PORTS; ++port)
  {
    Card& card = s_cards[port];
    if (card.writing.valid() && card.writing.wait_for(std::chrono::seconds(0)) == std::future_status::ready) Finish(card);
    const uint8_t* now = InConsole(port);
    if (!now) continue;
    if (!card.filled)
    {
      // A new one gets a file when a game first writes to it
      std::memcpy(card.seen.data(), now, SIZE);
      card.written = card.seen;
      card.filled = true;
    }
    else if (std::memcmp(now, card.seen.data(), SIZE))
    {
      std::memcpy(card.seen.data(), now, SIZE);
      card.quiet = 0;
    }
    else if (card.quiet <= QUIET && ++card.quiet == QUIET && !card.writing.valid() && card.seen != card.written) Write(card);
    // The one before it took longer than that, or failed
    else if (card.quiet > QUIET && !card.writing.valid() && card.seen != card.written && (!card.wait || !--card.wait)) card.quiet = 0;
  }
}

bool Flush()
{
  bool good = true;
  s_flushing = true;
  for (int port = 0; port < PORTS; ++port)
  {
    Card& card = s_cards[port];
    if (!card.used) continue;
    Finish(card);
    if (const uint8_t* now = InConsole(port); now && card.filled) std::memcpy(card.seen.data(), now, SIZE);
    if (!card.filled || card.seen == card.written) continue;
    Write(card);
    good = Finish(card) && good;
  }
  s_flushing = false;
  return good;
}

void Restore()
{
  for (int port = 0; port < PORTS; ++port)
  {
    const uint8_t* now = InConsole(port);
    // To the game it is unplugged for a moment, and so it reads what is on it anew
    if (now && s_cards[port].filled && std::memcmp(now, s_cards[port].seen.data(), SIZE)) maple_ReconnectDevice(port, 0);
  }
}

void WriteInCrash()
{
  for (int port = 0; port < PORTS; ++port)
  {
    Card& card = s_cards[port];
    const uint8_t* data = card.filled ? InConsole(port) : nullptr;
    // Nothing new, or no memory unit any more
    if (!data || !std::memcmp(data, card.written.data(), SIZE) || !Formatted(data)) continue;
    // In the middle of the game's saving: the file stays as it was before, which is whole
    if ((card.quiet < QUIET && !s_flushing) || std::memcmp(data, card.seen.data(), SIZE)) continue;
    const int file = open(card.draft.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (file < 0) continue;
    size_t at = 0;
    while (at < SIZE)
    {
      const ssize_t wrote = write(file, data + at, SIZE - at);
      if (wrote <= 0) break;
      at += size_t(wrote);
    }
    if (at == SIZE && fsync(file) == 0) std::rename(card.draft.c_str(), card.path.c_str());
    close(file);
  }
}

void Change()
{
  size_t size;
  if (uint8_t* data = core::Card(0, &size)) data[0] ^= 0xFF;
}

void Hang() { s_hang = true; }

} // namespace pogue::cards
