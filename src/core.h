// The host side of Flycast's libretro interface. The core is linked in: there is one, and it runs on the main thread.
#pragma once

#include "common.h"

#include <libretro.h>

#include <map>

namespace pogue::core {

struct Start
{
  fs::path game;                  // an image, or a playlist of the set
  int disc = 0;                   // of the playlist
  std::string first;              // that disc's path, as the playlist has it
  fs::path folder;                // for the console's own settings, in dc/
  std::map<std::string, std::string> options;
  std::vector<unsigned> ports;    // the kind of device in each of the four: RETRO_DEVICE_JOYPAD, _KEYBOARD, _MOUSE or _NONE
  // Fills in what is on the memory unit of a port as it is plugged in; false: it is a new one
  bool (*card)(int port, uint8_t* data, size_t size) = nullptr;
};

// Whether the game is running
bool Load(const Start& start);
void RunFrame();
// The core gave up, or the game switched the console off
bool Ended();
void Unload();

double Rate();                    // frames a second
double Aspect();                  // width to height
double Clock();                   // seconds of the console's own time

bool SaveState(std::vector<uint8_t>* state);
bool LoadState(const std::vector<uint8_t>& state);

// The texture the last picture was drawn into, top row first, or 0 if it is in the target
unsigned PictureTexture();
// What is on a port's memory unit now, or null
uint8_t* Card(int port, size_t* size);
// The first pixel of the video memory, as 5, 6 and 5 bits: for tests, as it is there whoever draws, and if nobody does
uint16_t Pixel();

// The tray: open it, change what is in it, and close it a moment later, as games look for that
bool OpenTray();
bool CloseTray(int disc);
int CurrentDisc();
int Discs();                      // that it knows of

} // namespace pogue::core
