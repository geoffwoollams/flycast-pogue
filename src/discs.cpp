#include "discs.h"

#include "types.h"
#include "imgread/common.h"
#include "imgread/isofs.h"
#include "reios/reios.h"

#include <xxhash.h>

#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <vector>

extern "C" const char flycast_pogue_names[], flycast_pogue_names_end[];

namespace pogue {

namespace {

constexpr int MOST_SECONDS = 20;  // for one image
constexpr size_t MOST_FILES = 20000;
constexpr size_t MOST_DISCS = 32; // in a playlist

const Problem NOT_DREAMCAST{"not-dreamcast", "it is not a Dreamcast disc"};
const Problem DAMAGED{"damaged", "the disc image is damaged or incomplete"};

// ---- what is on a disc

struct Contents
{
  std::string problem, serial, title, region, id;
  int number = 0, count = 0;
  bool music = false; // a music CD with a program on it, which only the console's own system software starts
};

std::string Trim(std::string text)
{
  text = text.substr(0, text.find('\0'));
  text.erase(0, text.find_first_not_of(' '));
  text.erase(text.find_last_not_of(' ') + 1);
  return text;
}

Contents ReadContents(const fs::path& path)
{
  Contents contents;
  const auto bad = [&](const Problem& problem) {
    contents.problem = problem.code;
    return contents;
  };
  if (discFormat(path.string()).empty()) return bad(NOT_DREAMCAST);
  const std::unique_ptr<::Disc> image(OpenDisc(path.string()));
  // Each disc for this console starts with a page about itself
  static_assert(sizeof(ip_meta_t) == 256);
  uint8_t sector[2048] = {};
  const uint32_t start = image->GetBaseFAD();
  image->ReadSectors(start, 1, sector, sizeof sector);
  ip_meta_t about;
  std::memcpy(&about, sector, sizeof about);
  if (std::memcmp(about.hardware_id, "SEGA SEGAKATANA ", 16))
  {
    // Nothing at all where it should be: a part is missing
    return bad(image->type == GdRom && std::all_of(sector, std::end(sector), [](uint8_t byte) { return !byte; }) ? DAMAGED : NOT_DREAMCAST);
  }
  const auto text = [](const char* at, size_t size) { return Trim(std::string(at, size)); };
  contents.serial = text(about.product_number, sizeof about.product_number);
  contents.title = text(about.software_name, sizeof about.software_name);
  // "GD-ROM1/3"
  if (about.disk_num[1] == '/' && about.disk_num[0] >= '1' && about.disk_num[0] <= '9' && about.disk_num[2] >= about.disk_num[0] && about.disk_num[2] <= '9')
    contents.number = about.disk_num[0] - '0', contents.count = about.disk_num[2] - '0';
  const std::string areas(about.area_symbols, sizeof about.area_symbols);
  const bool japan = areas.find('J') != areas.npos, america = areas.find('U') != areas.npos, europe = areas.find('E') != areas.npos;
  contents.region = japan + america + europe > 1 ? "World" : japan ? "Japan" : america ? "America" : europe ? "Europe" : "";
  contents.music = about.isMILCD();
  char id[24];
  std::memcpy(about.disk_num, "     ", sizeof about.disk_num);
  std::snprintf(id, sizeof id, "DISC-%016llX", static_cast<unsigned long long>(XXH64(&about, sizeof about, 0)));
  contents.id = id;

  // Its program, whole. It is somewhere near the end of most discs, so one that was cut off is found out here
  IsoFs files(image.get());
  const std::unique_ptr<IsoFs::Directory> root(files.getRoot());
  if (!root) return bad(DAMAGED);
  const std::unique_ptr<IsoFs::Entry> program(root->getEntry(text(about.boot_filename, sizeof about.boot_filename)));
  if (!program || program->isDirectory() || !program->getLength()) return bad(DAMAGED);
  const uint32_t last = program->getStartFAD() + (program->getLength() - 1) / 2048;
  const auto has = [&](uint32_t where) {
    uint8_t raw[2448];
    uint8_t sub[96];
    SectorFormat format;
    SubcodeFormat sub_format;
    return std::any_of(image->tracks.begin(), image->tracks.end(), [&](Track& track) { return track.Read(where, raw, &format, sub, &sub_format); });
  };
  if (!has(program->getStartFAD()) || !has(last)) return bad(DAMAGED);
  return contents;
}

// In a process of its own, as these files can be anything: one that breaks the reading takes only that down
Contents ReadSafely(const fs::path& path)
{
  Contents contents;
  contents.problem = DAMAGED.code;
  int ends[2];
  if (pipe2(ends, O_CLOEXEC)) return contents;
  std::fflush(nullptr);
  const pid_t child = fork();
  if (!child)
  {
    close(ends[0]);
    const rlimit memory{rlim_t(4) << 30, rlim_t(4) << 30}, none{0, 0};
    setrlimit(RLIMIT_AS, &memory);
    setrlimit(RLIMIT_CORE, &none);
    const int nowhere = open("/dev/null", O_WRONLY);
    dup2(nowhere, STDERR_FILENO), dup2(nowhere, STDOUT_FILENO);
    alarm(MOST_SECONDS);
    try
    {
      const Contents read = ReadContents(path);
      std::string all;
      for (const std::string& part : {read.problem, read.serial, read.title, read.region, read.id, std::to_string(read.number), std::to_string(read.count)})
      {
        all += part.substr(0, 1000);
        all += '\0';
      }
      all += read.music ? '1' : '0';
      [[maybe_unused]] const ssize_t wrote = write(ends[1], all.data(), all.size());
    }
    catch (...)
    {
    }
    _exit(0);
  }
  close(ends[1]);
  std::string all;
  if (child > 0)
  {
    // The child's own alarm ends it; this is for one stuck in the kernel, on a share that is gone
    char part[4096];
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(MOST_SECONDS + 2);
    while (true)
    {
      const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()).count();
      pollfd ready{ends[0], POLLIN, 0};
      const int any = left > 0 ? poll(&ready, 1, int(left)) : 0;
      if (any < 0 && errno == EINTR) continue;
      if (any <= 0)
      {
        kill(child, SIGKILL);
        break;
      }
      const ssize_t got = read(ends[0], part, sizeof part);
      if (got <= 0) break;
      all.append(part, size_t(got));
    }
    if (all.empty() && waitpid(child, nullptr, WNOHANG) == 0) kill(child, SIGKILL);
    while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
  }
  close(ends[0]);
  std::vector<std::string> parts(1);
  for (const char c : all)
  {
    if (c) parts.back() += c;
    else parts.emplace_back();
  }
  if (parts.size() == 8 && parts[7].size() == 1)
    contents = {parts[0], parts[1], parts[2], parts[3], parts[4], std::atoi(parts[5].c_str()), std::atoi(parts[6].c_str()), parts[7] == "1"};
  return contents;
}

// ---- names

// T40202D 50 or MK-51061 -> T40202D50, MK51061
std::string Plain(const std::string& serial)
{
  std::string plain;
  for (const char c : serial)
    if (std::isalnum(uint8_t(c))) plain += char(std::toupper(uint8_t(c)));
  return plain;
}

struct Known
{
  int count = 1;
  std::string name;
};

std::optional<Known> LookUp(const std::string& number)
{
  const std::string_view all(flycast_pogue_names, size_t(flycast_pogue_names_end - flycast_pogue_names));
  const std::string start = number + "\t";
  size_t at = all.compare(0, start.size(), start) == 0 ? 0 : all.find("\n" + start);
  if (number.empty() || at == all.npos) return {};
  if (at) ++at;
  const std::string line(all.substr(at, all.find('\n', at) - at));
  const size_t count = line.find('\t') + 1, name = line.find('\t', count) + 1;
  if (!count || !name) return {};
  return Known{std::atoi(line.c_str() + count), line.substr(name)};
}

// The console's own system software has what these need, and the free one in its place doesn't
bool NeedsBios(const std::string& number)
{
  static const char* const all[] = {"T7001D50", "T40505D50", "T18702M", "T0019M", "T0020M", "HDR0187", "T15104D50", "MK51152"};
  return std::any_of(std::begin(all), std::end(all), [&](const char* each) { return number == each; });
}

// "Name (Europe) (Disc 2) (NOD)" -> "Name (Europe)" and 2
std::pair<std::string, int> SplitName(const std::string& file)
{
  const std::string lower = Lower(file);
  for (const char* word : {"disc", "disk", "cd"})
  {
    const size_t size = std::strlen(word);
    for (size_t at = lower.find(word); at != lower.npos; at = lower.find(word, at + 1))
    {
      size_t digit = at + size;
      while (digit < lower.size() && (lower[digit] == ' ' || lower[digit] == '_' || lower[digit] == '-')) ++digit;
      const size_t after = digit + 1;
      if (at == 0 || std::isalnum(uint8_t(lower[at - 1])) || digit >= lower.size() || lower[digit] < '1' || lower[digit] > '9' ||
          (after < lower.size() && std::isalnum(uint8_t(lower[after]))))
        continue;
      std::string base = file.substr(0, at);
      base.erase(base.find_last_not_of(" -_([,") + 1);
      return {base, lower[digit] - '0'};
    }
  }
  return {file, 0};
}

// A file's name without what Redump and others add to it
std::string Tidy(const std::string& file)
{
  std::string name;
  int depth = 0;
  for (const char c : SplitName(file).first)
  {
    if (c == '(' || c == '[') ++depth;
    if (!depth) name += c == '_' ? ' ' : c;
    if ((c == ')' || c == ']') && depth) --depth;
  }
  while (name.find("  ") != name.npos) name.erase(name.find("  "), 1);
  name.erase(0, name.find_first_not_of(' '));
  name.erase(name.find_last_not_of(' ') + 1);
  return name.empty() ? file : name;
}

Disc Describe(const fs::path& path, const Contents& contents)
{
  Disc disc;
  disc.path = path;
  disc.region = contents.region;
  disc.serial = contents.serial;
  const std::string number = Plain(contents.serial), file = path.stem().string();
  if (const std::optional<Known> known = LookUp(number))
  {
    disc.name = known->name;
    disc.id = number;
    disc.count = std::max(known->count, contents.count);
  }
  else
  {
    // Made at home, and many of those have the same number
    disc.name = contents.title.size() > 1 && ValidUtf8(contents.title) ? contents.title : Tidy(file);
    disc.id = contents.id;
    disc.count = std::max(contents.count, 1);
  }
  disc.set = disc.id;
  disc.number = disc.count > 1 ? contents.number : 0;
  // A few sets have the same on each of their discs
  if (const int named = SplitName(file).second; disc.count > 1 && named && contents.count < 2) disc.number = named;
  disc.needs_bios = contents.music || NeedsBios(number);
  return disc;
}

// ---- finding the images

bool IsFile(const fs::path& path)
{
  std::error_code error;
  return fs::is_regular_file(path, error);
}

// The files a cue sheet or a .gdi names: they are its tracks, not games of their own
std::set<fs::path> TracksOf(const fs::path& list)
{
  std::set<fs::path> tracks;
  const auto text = ReadFile(list, 1 << 20);
  if (!text) return tracks;
  const std::string all(text->begin(), text->end());
  for (size_t at = 0; at < all.size();)
  {
    const size_t end = std::min(all.find_first_of("\r\n", at), all.size());
    const std::string line = all.substr(at, end - at);
    at = end + 1;
    const size_t open = line.find('"'), close = line.rfind('"');
    if (open == line.npos || close <= open) continue;
    tracks.insert(Lower(fs::path(line.substr(open + 1, close - open - 1)).filename().string()));
  }
  return tracks;
}

std::vector<fs::path> ReadPlaylist(const fs::path& path)
{
  std::vector<fs::path> discs;
  const auto text = ReadFile(path, 1 << 16);
  if (!text) return discs;
  std::string all(text->begin(), text->end());
  if (all.compare(0, 3, "\xEF\xBB\xBF") == 0) all.erase(0, 3);
  for (size_t at = 0; at < all.size();)
  {
    const size_t end = std::min(all.find_first_of("\r\n", at), all.size());
    std::string line = all.substr(at, end - at);
    at = end + 1;
    line.erase(0, line.find_first_not_of(" \t"));
    line.erase(line.find_last_not_of(" \t") + 1);
    if (line.empty() || line[0] == '#') continue;
    if (discs.size() < MOST_DISCS) discs.push_back((path.parent_path() / line).lexically_normal());
  }
  return discs;
}

struct Search
{
  std::vector<Disc> discs;
  std::vector<std::vector<Disc>> playlists;
  std::set<fs::path> seen;
  Problem problem;
  size_t files = 0;

  // The most telling problem is the one to report
  void Report(const std::string& code)
  {
    const Problem* all[] = {&DAMAGED, &NOT_DREAMCAST};
    for (const Problem* p : all)
    {
      if (problem.code == p->code) return;
      if (code == p->code)
      {
        problem = *p;
        return;
      }
    }
  }

  std::optional<Disc> Read(const fs::path& path)
  {
    if (!IsFile(path))
    {
      Report(DAMAGED.code);
      return {};
    }
    // Each disc of a set is asked for by itself, and finds the others: no image is read twice for that
    static std::map<fs::path, Contents> all;
    auto known = all.find(path);
    if (known == all.end()) known = all.emplace(path, ReadSafely(path)).first;
    if (!known->second.problem.empty())
    {
      Report(known->second.problem);
      return {};
    }
    return Describe(path, known->second);
  }

  void Add(const fs::path& path)
  {
    const std::string extension = Lower(path.extension().string());
    std::error_code error;
    if (!seen.insert(fs::weakly_canonical(path, error)).second) return;
    if (extension == ".m3u")
    {
      std::vector<Disc> set;
      for (const fs::path& entry : ReadPlaylist(path))
      {
        if (Lower(entry.extension().string()) == ".m3u") continue;
        seen.insert(fs::weakly_canonical(entry, error));
        if (auto disc = Read(entry)) set.push_back(std::move(*disc));
      }
      if (!set.empty()) playlists.push_back(std::move(set));
      else Report(DAMAGED.code);
    }
    else if (auto disc = Read(path)) discs.push_back(std::move(*disc));
  }

  // `like` is for finding the rest of a set: only files whose name starts like that
  void Folder(const fs::path& folder, int depth, const std::string& like = {})
  {
    std::vector<fs::path> files_here, folders;
    std::error_code error;
    fs::directory_iterator entries(folder, fs::directory_options::skip_permission_denied, error);
    for (; !error && entries != fs::directory_iterator(); entries.increment(error))
    {
      std::error_code no;
      if (++files > MOST_FILES) break;
      // A path that isn't UTF-8 couldn't be given as JSON
      if (!ValidUtf8(entries->path().string())) continue;
      if (entries->is_directory(no))
      {
        // A link can lead anywhere, such as a Wine prefix's z: to the whole disk
        if (!entries->is_symlink(no)) folders.push_back(entries->path());
      }
      else if (entries->is_regular_file(no)) files_here.push_back(entries->path());
    }
    std::sort(files_here.begin(), files_here.end());
    std::sort(folders.begin(), folders.end());
    std::set<fs::path> tracks;
    const auto starts_alike = [&](const fs::path& path) {
      return like.empty() || SplitName(path.stem().string()).first == like;
    };
    // Playlists first, then the discs
    for (const std::vector<std::string>& kinds : {std::vector<std::string>{".m3u"}, {".gdi", ".cue", ".chd", ".cdi"}})
    {
      for (const fs::path& file : files_here)
      {
        const std::string extension = Lower(file.extension().string());
        if (std::find(kinds.begin(), kinds.end(), extension) == kinds.end()) continue;
        if (extension == ".cue" || extension == ".gdi") tracks.merge(TracksOf(file));
        if (extension == ".m3u" && !like.empty()) continue;
        if (tracks.count(Lower(file.filename().string())) || !starts_alike(file)) continue;
        Add(file);
      }
    }
    if (depth > 0)
      for (const fs::path& next : folders)
        if (like.empty() || SplitName(next.filename().string()).first == like) Folder(next, depth - 1, like);
  }
};

// The discs of a set are one game, wherever they are
std::vector<Game> Group(std::vector<Disc>& discs)
{
  std::vector<Game> games;
  for (Disc& disc : discs)
  {
    const auto base = [](const Disc& d) { return SplitName(d.path.stem().string()).first; };
    auto same = std::find_if(games.begin(), games.end(), [&](const Game& game) {
      const Disc& first = game.discs[0];
      const bool set = disc.number && first.number &&
                       (disc.set == first.set || (disc.region == first.region && base(disc) == base(first)));
      return set && std::none_of(game.discs.begin(), game.discs.end(), [&](const Disc& d) { return d.number == disc.number; });
    });
    if (same == games.end()) games.push_back({{std::move(disc)}});
    else same->discs.push_back(std::move(disc));
  }
  for (Game& game : games)
  {
    std::stable_sort(game.discs.begin(), game.discs.end(), [](const Disc& a, const Disc& b) { return a.number < b.number; });
    int count = int(game.discs.size());
    for (const Disc& disc : game.discs) count = std::max(count, disc.count);
    for (Disc& disc : game.discs) disc.count = count;
  }
  return games;
}

} // namespace

std::vector<Game> FindGames(const fs::path& given, Problem* problem)
{
  std::error_code error;
  const fs::path path = fs::absolute(given, error).lexically_normal();
  if (!fs::exists(path, error))
  {
    *problem = {"missing", "there is nothing at " + path.string()};
    return {};
  }
  Search search;
  if (fs::is_directory(path, error)) search.Folder(path, 12);
  else if (!IsFile(path) || !ValidUtf8(path.string()))
  {
    *problem = NOT_DREAMCAST;
    return {};
  }
  else
  {
    search.Add(path);
  }

  // A disc on its own can have the others beside it, or in folders beside its own
  if (search.discs.size() == 1 && search.playlists.empty() && search.discs[0].number)
  {
    const Disc disc = search.discs[0];
    const std::string like = SplitName(disc.path.stem().string()).first;
    const fs::path folder = disc.path.parent_path();
    if (SplitName(disc.path.stem().string()).second)
    {
      Search others;
      others.seen = search.seen;
      others.Folder(folder, 0, like);
      if (SplitName(folder.filename().string()).second) others.Folder(folder.parent_path(), 1, like);
      for (Disc& other : others.discs)
        if (other.number && other.number != disc.number) search.discs.push_back(std::move(other));
    }
  }
  std::vector<Game> games = Group(search.discs);
  for (std::vector<Disc>& set : search.playlists)
  {
    int number = 0;
    for (Disc& disc : set) disc.number = ++number, disc.count = std::max(disc.count, int(set.size()));
    games.push_back({std::move(set)});
  }
  if (games.empty()) *problem = search.problem.code.empty() ? NOT_DREAMCAST : search.problem;
  return games;
}

int PrintGames(const std::string& path)
{
  Problem problem;
  const std::vector<Game> games = FindGames(path, &problem);
  // A folder without games is no mistake
  std::error_code error;
  if (games.empty() && !fs::is_directory(path, error)) return Fail(problem.code.c_str(), problem.message);
  Json json;
  json.Open('[');
  for (const Game& game : games)
  {
    const Disc& first = game.discs[0];
    json.Open('{');
    json.Key("path").Text(first.path.string());
    json.Key("name").Text(first.name);
    json.Key("system").Text("dreamcast");
    json.Key("id").Text(first.set);
    json.Key("serial").Text(first.serial);
    json.Key("region").Text(first.region);
    json.Key("discs").Open('[');
    for (const Disc& disc : game.discs) json.Text(disc.path.string());
    json.Close(']');
    json.Key("disc_count").Number(first.count);
    json.Key("needs_bios").Bool(first.needs_bios);
    json.Close('}');
  }
  json.Close(']').Print();
  return 0;
}

} // namespace pogue
