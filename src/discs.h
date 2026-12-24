// What a disc image is: read from its contents, never from its name.
#pragma once

#include "common.h"

namespace pogue {

struct Disc
{
  fs::path path;
  std::string serial; // as the disc has it: MK-51000, T40202D 50; can be empty
  std::string id;     // the serial without spaces and dashes, or made from the disc
  std::string region; // America, Europe, Japan or World; can be empty
  std::string name;
  int number = 0;        // in its set; 0 if it isn't known
  int count = 1;         // of the set
  std::string set;       // the id of the set's first disc
  bool needs_bios = false; // it only runs with the system software of a console
};

struct Problem
{
  std::string code;
  std::string message;
};

struct Game
{
  std::vector<Disc> discs; // in order
};

// The games at a path: an image, a playlist, or a folder with any of them somewhere inside
std::vector<Game> FindGames(const fs::path& path, Problem* problem);
int PrintGames(const std::string& path);

} // namespace pogue
