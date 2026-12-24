// Flycast's core calls parts of it that aren't here: the arcade boards, its menus, its cheats and its ways to play over the
// internet. These answer in their place, as those do for a Dreamcast game that uses none of them.
#include "types.h"

#include "achievements/achievements.h"
#include "cheats.h"
#include "emulator.h"
#include "hw/maple/maple_cfg.h"
#include "hw/maple/maple_devs.h"
#include "hw/naomi/atomiswave.h"
#include "hw/naomi/card_reader.h"
#include "hw/naomi/naomi.h"
#include "hw/naomi/naomi_cart.h"
#include "hw/naomi/systemsp.h"
#include "input/dreampotato.h"
#include "input/maplelink.h"
#include "network/ggpo.h"
#include "network/net_handshake.h"
#include "oslib/i18n.h"
#include "oslib/oslib.h"
#include "oslib/resources.h"

#include <cmath>

// ---- the arcade boards

Cartridge* CurrentCartridge;
u8* EEPROM;
u8* naomi_default_eeprom;
InputDescriptors* NaomiGameInputs;
bool atomiswaveForceFeedback;
bool bios_loaded;

std::shared_ptr<maple_device> MIE::Create() { return {}; }
std::shared_ptr<maple_device> RFIDReaderWriter::Create() { return {}; }
void insertRfidCard(int) {}

void naomi_reg_Init() {}
void naomi_reg_Term() {}
void naomi_reg_Reset(bool) {}
u32 ReadMem_naomi(u32, u32) { return 0xFFFFFFFF; }
void WriteMem_naomi(u32, u32, u32) {}
u32 g2ext_readMem(u32, u32) { return 0xFFFFFFFF; }
void g2ext_writeMem(u32, u32, u32) {}
void NaomiBoardIDWrite(u16) {}
u16 NaomiBoardIDRead() { return 0; }

int naomi_cart_GetPlatform(const char*) { return DC_PLATFORM_DREAMCAST; }
void naomi_cart_LoadRom(const std::string&, const std::string&, LoadProgress*) { throw FlycastException("not a Dreamcast disc"); }
void naomi_cart_LoadBios(const char*) {}
void naomi_cart_ConfigureEEPROM() {}
void naomi_cart_Close() {}
void naomi_Serialize(Serializer&) {}
void naomi_Deserialize(Deserializer&) {}
void naomi_cart_serialize(Serializer&) {}
void naomi_cart_deserialize(Deserializer&) {}

namespace atomiswave {
u32 readMem_A0_006(u32, u32) { return 0xFFFFFFFF; }
void writeMem_A0_006(u32, u32, u32) {}
} // namespace atomiswave

namespace systemsp {
template <typename T> T readMemArea0(u32) { return T(-1); }
template u8 readMemArea0<u8>(u32);
template u16 readMemArea0<u16>(u32);
template u32 readMemArea0<u32>(u32);
template <typename T> void writeMemArea0(u32, T) {}
template void writeMemArea0<u8>(u32, u8);
template void writeMemArea0<u16>(u32, u16);
template void writeMemArea0<u32>(u32, u32);
} // namespace systemsp

namespace card_reader {
void insertCard(int) {}
bool readerAvailable() { return false; }
void derbyInit() {}
} // namespace card_reader

// ---- cheats and achievements

void achievements::serialize(Serializer&) {}
void achievements::deserialize(Deserializer&) {}

CheatManager cheatManager;
void CheatManager::reset(const std::string&) {}
void CheatManager::apply() {}

// ---- a memory unit in another program

namespace dreampotato {
void update() {}
void term() {}
} // namespace dreampotato
std::mutex MapleLink::Mutex;
std::array<std::array<std::list<MapleLink::Ptr>, 2>, 4> MapleLink::Links;
bool MapleLink::StorageEnabled() { return false; }

// ---- playing over the internet. What it does with the controllers for one computer stays (Flycast's network/ggpo.cpp)

extern u32 kcode[4];
extern u16 rt[4], lt[4], rt2[4], lt2[4];
extern s16 joyx[4], joyy[4], joyrx[4], joyry[4], joy3x[4], joy3y[4];
extern u8 kb_key[4][6], kb_shift[4], mo_buttons[4];
extern float mo_x_delta[4], mo_y_delta[4], mo_wheel_delta[4];
extern s32 mo_x_abs[4], mo_y_abs[4];

namespace ggpo {
bool inRollback;
bool active() { return false; }
bool nextFrame() { return true; }
void endOfFrame() {}
void getInput(MapleInputState states[4])
{
  os_UpdateInputState();
  const auto whole = [](float* moved) {
    const float part = std::round(*moved);
    *moved -= part;
    return int16_t(part);
  };
  for (int player = 0; player < 4; ++player)
  {
    MapleInputState& state = states[player];
    state.kcode = kcode[player];
    state.halfAxes[PJTI_L] = lt[player], state.halfAxes[PJTI_R] = rt[player];
    state.halfAxes[PJTI_L2] = lt2[player], state.halfAxes[PJTI_R2] = rt2[player];
    state.fullAxes[PJAI_X1] = joyx[player], state.fullAxes[PJAI_Y1] = joyy[player];
    state.fullAxes[PJAI_X2] = joyrx[player], state.fullAxes[PJAI_Y2] = joyry[player];
    state.fullAxes[PJAI_X3] = joy3x[player], state.fullAxes[PJAI_Y3] = joy3y[player];
    state.mouseButtons = mo_buttons[player];
    state.absPos.x = mo_x_abs[player], state.absPos.y = mo_y_abs[player];
    state.keyboard.shift = kb_shift[player];
    std::copy(std::begin(kb_key[player]), std::end(kb_key[player]), state.keyboard.key);
    state.relPos.x += whole(&mo_x_delta[player]);
    state.relPos.y += whole(&mo_y_delta[player]);
    state.relPos.wheel += whole(&mo_wheel_delta[player]);
  }
}
} // namespace ggpo

NetworkHandshake* NetworkHandshake::instance;
void NetworkHandshake::init() {}
void NetworkHandshake::term() {}
bool naomiNetworkSupported() { return false; }

// ---- its texts: they only go into the log, which is English

namespace i18n {
void init() {}
std::string Ts(const std::string& text) { return text; }
const char* T(const char* text) { return text; }
const char* translateCtx(const std::string&, const char* text) { return text; }
} // namespace i18n

// ---- its files

extern "C" const char flycast_pogue_letters[], flycast_pogue_letters_end[];
namespace resource {
std::unique_ptr<u8[]> load(const std::string& path, size_t& size)
{
  size = path == "fonts/biosfont.bin" ? size_t(flycast_pogue_letters_end - flycast_pogue_letters) : 0;
  if (!size) return nullptr;
  auto data = std::make_unique<u8[]>(size);
  std::copy(flycast_pogue_letters, flycast_pogue_letters_end, reinterpret_cast<char*>(data.get()));
  return data;
}
std::vector<std::string> listDirectory(const std::string&) { return {}; }
} // namespace resource
