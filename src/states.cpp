#include "states.h"

#include "cards.h"
#include "core.h"

#include <sys/stat.h>
#include <xxhash.h>
#include <zstd.h>

#include <chrono>
#include <cstring>
#include <future>
#include <memory>
#include <system_error>

namespace pogue::states {

namespace {

// Ahead of the core's own state, compressed
struct Header
{
  char mark[8] = {'D', 'C', '-', 'P', 'O', 'G', 'U', 'E'};
  uint32_t version = 1;
  uint32_t size = 0;
  uint64_t sum = 0; // of the state: the core believes all it reads
};
constexpr size_t MOST = 256u << 20;

fs::path s_folder;
std::future<bool> s_writing;
fs::path File(int slot) { return s_folder / ("slot" + std::to_string(slot + 1) + ".state"); }

bool Write(const fs::path& path, const std::vector<uint8_t>& state)
{
  Header header;
  header.size = uint32_t(state.size());
  header.sum = XXH64(state.data(), state.size(), 0);
  std::vector<uint8_t> file(sizeof header + ZSTD_compressBound(state.size()));
  const size_t size = ZSTD_compress(file.data() + sizeof header, file.size() - sizeof header, state.data(), state.size(), 1);
  if (ZSTD_isError(size)) return false;
  std::memcpy(file.data(), &header, sizeof header);
  return WriteFile(path, file.data(), sizeof header + size);
}

} // namespace

void Open(const fs::path& folder) { s_folder = folder; }

bool Save(int slot)
{
  const auto state = std::make_shared<std::vector<uint8_t>>();
  if (!core::SaveState(state.get())) return false;
  const fs::path path = File(slot);
  try
  {
    s_writing = std::async(std::launch::async, [=] { return Write(path, *state); });
  }
  catch (const std::system_error&) // no thread to be had
  {
    std::promise<bool> result;
    result.set_value(Write(path, *state));
    s_writing = result.get_future();
  }
  return true;
}

bool Written() { return s_writing.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }

bool Result()
{
  try
  {
    return s_writing.get();
  }
  catch (const std::exception&) // no memory
  {
    return false;
  }
}

bool Load(int slot)
{
  const auto file = ReadFile(File(slot), MOST);
  Header header;
  const Header right;
  if (!file || file->size() < sizeof header) return false;
  std::memcpy(&header, file->data(), sizeof header);
  if (std::memcmp(header.mark, right.mark, sizeof header.mark) || header.version != right.version || header.size > MOST) return false;
  std::vector<uint8_t> state(header.size);
  if (ZSTD_decompress(state.data(), state.size(), file->data() + sizeof header, file->size() - sizeof header) != state.size() ||
      XXH64(state.data(), state.size(), 0) != header.sum)
    return false;
  // Should the core stop half way, the game goes on from where it was
  std::vector<uint8_t> now;
  if (!cards::Flush() || !core::SaveState(&now)) return false;
  const bool worked = core::LoadState(state);
  if (!worked && !core::LoadState(now)) Log("error the state from before can't be loaded either");
  cards::Restore();
  return worked;
}

int64_t Time(int slot)
{
  struct stat info;
  return stat(File(slot).c_str(), &info) == 0 ? int64_t(info.st_mtime) : 0;
}

} // namespace pogue::states
