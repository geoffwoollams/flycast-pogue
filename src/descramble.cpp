// The program of a disc that isn't a GD-ROM is stored with its pieces of 32 bytes in another order, which the console puts right as it
// loads it. The disc holds blocks of 2 MB, then of half that and so on, as they fit, and each block is shuffled by itself, with random
// numbers that start from the program's size. What is left at the end, less than a piece, is as it is.
// Copyright (C) 2026 Geoff Woollams. GNU General Public License 3 or later.

#include "reios/descrambl.h"

#include <cstring>
#include <numeric>
#include <utility>
#include <vector>

void descrambl_buffer(const u8* from, u8* to, u32 size)
{
  constexpr u32 PIECE = 32, LARGEST = 2 << 20;
  std::vector<u32> places(LARGEST / PIECE);
  u32 random = size, at = 0;
  for (u32 block = LARGEST; block >= PIECE; block /= 2)
    for (; size - at >= block; at += block)
    {
      const u32 pieces = block / PIECE;
      std::iota(places.begin(), places.begin() + pieces, 0);
      for (u32 left = pieces; left-- > 0; from += PIECE)
      {
        random = (random * 2109 + 9273) % 0x8000;
        std::swap(places[left], places[(random + 0xC000) % 0x10000 * left >> 16]);
        std::memcpy(to + at + places[left] * PIECE, from, PIECE);
      }
    }
  if (at < size) std::memcpy(to + at, from, size - at);
}
