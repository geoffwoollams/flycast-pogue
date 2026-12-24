// The program on tests/run.sh's discs. It fills the screen with a colour that changes, saves to the memory unit when B is
// pressed, shakes the controller with X, and on the disc for networks speaks to the others that run it.
__asm__(".section .start,\"ax\"\n mov.l 1f,r15\n mov.l 2f,r0\n jmp @r0\n nop\n .align 2\n1: .long 0x8cf00000\n2: .long main\n.text\n");
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned u32;
#define REG(at) (*(volatile u32*)(at))
#define PVR(at) REG(0xA05F8000 + (at))

static volatile u32 *const out = (volatile u32*)0xAC200000, *const in = (volatile u32*)0xAC201000;

// ---- controllers and what is in them

static u32 swap(u32 v) { return v << 24 | (v & 0xFF00) << 8 | (v >> 8 & 0xFF00) | v >> 24; }

// One command to a device of the first controller port, and the answer's kind
static int maple(int command, int device, int words)
{
  out[0] = 0x80000000 | (words);
  out[1] = 0x0C201000;
  out[2] = (u32)command | (u32)device << 8 | (u32)words << 24;
  in[0] = 0xFFFFFFFF;
  REG(0xA05F6C04) = 0x0C200000;
  REG(0xA05F6C10) = 0;
  REG(0xA05F6C14) = 1;
  REG(0xA05F6C18) = 1;
  while (REG(0xA05F6C18) & 1) {}
  // (the answer comes with an interrupt a little later)
  for (int i = 0; i < 100000 && in[0] == 0xFFFFFFFF; ++i) {}
  return (signed char)in[0];
}

static u32 buttons(void) // those that are down
{
  out[3] = 0x01000000;
  if (maple(9, 0x20, 1) != 8) return 0;
  return ~in[2] & 0xFFFF;
}

static void save(u32 value)
{
  for (u32 phase = 0; phase < 4; ++phase)
  {
    out[3] = 0x02000000;
    out[4] = swap(phase << 16 | 10);
    for (int i = 0; i < 32; ++i) out[5 + i] = value;
    maple(12, 1, 34);
  }
  out[3] = 0x02000000;
  out[4] = swap(4 << 16 | 10);
  maple(13, 1, 2);
}

static void show_on_unit(void)
{
  out[3] = 0x04000000;
  out[4] = 0;
  for (int i = 0; i < 48; ++i) out[5 + i] = i / 8 & 1 ? 0xF0F0F0F0 : 0x0F0F0F0F;
  maple(12, 1, 50);
}

static void shake(void)
{
  out[3] = 0x00010000;
  out[4] = 0x10700020;
  maple(14, 2, 2);
}

// ---- the picture

static void fill(u32 colour)
{
  volatile u32* at = (volatile u32*)0xA5000000;
  colour |= colour << 16;
  for (int i = 0; i < 320 * 240 / 2; ++i) at[i] = colour;
}

static void wait_frame(void)
{
  REG(0xA05F6900) = 8;
  while (!(REG(0xA05F6900) & 8)) {}
}

// ---- the broadband adapter

#define NIC8(at) (*(volatile u8*)(0xA1001700 + (at)))
#define NIC16(at) (*(volatile u16*)(0xA1001700 + (at)))
#define NIC32(at) REG(0xA1001700 + (at))
#define NIC_RAM ((volatile u8*)0xA1840000)
enum { RING = 16384, SEND_AT = 0x6000, BIG = 1514 };
static u8 frame[1600], mine[6], other[6];
static u32 my_ip, ring_at, sent_with;

static int nic_open(void)
{
  if (REG(0xA1001400) != 0x53504147) return 0; // "GAPS"
  REG(0xA1001418) = 0x5A14A501;
  NIC8(0x37) = 0x10;
  while (NIC8(0x37) & 0x10) {}
  for (int i = 0; i < 6; ++i) mine[i] = NIC8(i);
  NIC32(0x30) = 0x01840000;
  NIC8(0x37) = 0x0C;
  NIC32(0x44) = 0x0000080E;
  NIC32(0x40) = 0x03000700;
  return 1;
}

static void nic_send(int size)
{
  volatile u8* to = NIC_RAM + SEND_AT;
  for (int i = 0; i < size; ++i) to[i] = frame[i];
  NIC32(0x20 + 4 * sent_with) = 0x01840000 + SEND_AT;
  NIC32(0x10 + 4 * sent_with) = (u32)size;
  while (!(NIC32(0x10 + 4 * sent_with) & 0x2000)) {}
  sent_with = (sent_with + 1) & 3;
}

static int nic_receive(void) // the size of what is in `frame`, or 0
{
  if (NIC8(0x37) & 1) return 0;
  const u32 size = (u32)NIC_RAM[(ring_at + 2) % RING] | (u32)NIC_RAM[(ring_at + 3) % RING] << 8;
  for (u32 i = 0; i < size && i < sizeof frame; ++i) frame[i] = NIC_RAM[(ring_at + 4 + i) % RING];
  ring_at = ((ring_at + size + 7) & ~3u) % RING;
  NIC16(0x38) = (u16)(ring_at - 16);
  return (int)size - 4;
}

static void put16(u8* at, u32 v) { at[0] = (u8)(v >> 8), at[1] = (u8)v; }
static void put32(u8* at, u32 v) { put16(at, v >> 16), put16(at + 2, v); }
static u32 get32(const u8* at) { return (u32)at[0] << 24 | (u32)at[1] << 16 | (u32)at[2] << 8 | at[3]; }
static void clear(u8* at, int size) { while (size--) *at++ = 0; }

static void begin_frame(const u8* to, u32 from_ip, u32 to_ip, int from_port, int to_port, int size)
{
  for (int i = 0; i < 6; ++i) frame[i] = to ? to[i] : 0xFF, frame[6 + i] = mine[i];
  put16(frame + 12, 0x0800);
  u8* ip = frame + 14;
  clear(ip, 28);
  ip[0] = 0x45, ip[8] = 64, ip[9] = 17;
  put16(ip + 2, (u32)size + 28), put32(ip + 12, from_ip), put32(ip + 16, to_ip);
  u32 sum = 0;
  for (int i = 0; i < 20; i += 2) sum += (u32)ip[i] << 8 | ip[i + 1];
  sum = (sum & 0xFFFF) + (sum >> 16), sum = (sum & 0xFFFF) + (sum >> 16);
  put16(ip + 10, ~sum);
  put16(ip + 20, (u32)from_port), put16(ip + 22, (u32)to_port), put16(ip + 24, (u32)size + 8);
}

static void ask_address(int kind)
{
  u8* at = frame + 42;
  clear(at, 300);
  at[0] = 1, at[1] = 1, at[2] = 6, at[7] = 7;
  for (int i = 0; i < 6; ++i) at[28 + i] = mine[i];
  put32(at + 236, 0x63825363);
  at[240] = 53, at[241] = 1, at[242] = (u8)kind, at[243] = 255;
  begin_frame(0, 0, 0xFFFFFFFF, 68, 67, 300);
  nic_send(342);
}

static int answer(int kind) // whether the router said that
{
  for (int size; (size = nic_receive());)
    if (size >= 42 + 243 && frame[23] == 17 && frame[37] == 68 && frame[42] == 2 && frame[42 + 242] == kind)
    {
      my_ip = get32(frame + 42 + 16);
      return 1;
    }
  return 0;
}

static int same(const u8* a, const char* b, int size)
{
  while (size--) if (*a++ != (u8)*b++) return 0;
  return 1;
}

// A game that has its list of others from a server on the internet: the router stands in for that server
static const char question[] = "\0\7\1\0\0\1\0\0\0\0\0\0\6master\13quake3arena\3com\0\0\1\0\1", wanted[] = "\377\377\377\377getservers 43 empty full";
static const char listed[] = "\377\377\377\377getserversResponse";

static void ask_router(const char* text, int size, int from_port, int to_port)
{
  static const u8 router[] = {2, 0x47, 0, 0, 0, 1};
  for (int i = 0; i < size; ++i) frame[42 + i] = (u8)text[i];
  begin_frame(router, my_ip, 0x0A2F0001, from_port, to_port, size);
  nic_send(42 + size < 60 ? 60 : 42 + size);
}

static void network(void)
{
  int list = 0; // 1: the server's address is known; 2: the other one is in its list
  u32 other_ip = 0;
  int asked = 0, turn = 0, to_all = 1000, to_me = 1000, there = 0, blue = 0, shown = -1;
  const int opened = nic_open();
  int wrong = !opened;
  for (;; ++turn)
  {
    wait_frame();
    const u32 down = buttons();
    if (opened && asked < 2)
    {
      if (answer(asked ? 5 : 2)) ++asked;
      else if (turn % 30 == 0) ask_address(asked ? 3 : 1);
    }
    else if (opened)
    {
      // Odd turns to all, even ones to the other alone; each as long as a frame can be
      if (turn & 1 || there)
      {
        u8* at = frame + 42;
        put32(at, 0x504F4755), put32(at + 4, down);
        for (int i = 8; i < BIG - 42; ++i) at[i] = (u8)(i * 7);
        begin_frame(turn & 1 ? 0 : other, my_ip, turn & 1 ? 0x0A2FFFFF : my_ip, 5000, 5000, BIG - 42);
        nic_send(BIG);
      }
      if (turn % 20 == 0 && list == 0) ask_router(question, sizeof question - 1, 5353, 53);
      if (turn % 20 == 0 && list == 1 && there) ask_router(wanted, sizeof wanted, 27960, 27950);
      ++to_all, ++to_me;
      for (int size; (size = nic_receive());)
      {
        const u8* at = frame + 42;
        const int from = frame[34] << 8 | frame[35], names = 42 + (int)sizeof question - 1;
        if (from == 53 && list == 0 && size >= names + 16 && frame[49] == 1 && get32(frame + names + 12) == 0x0A2F0001) list = 1;
        if (from == 27950 && list == 1 && same(at, listed, sizeof listed - 1))
          for (int i = 42 + (int)sizeof listed - 1; i + 7 <= size && frame[i] == '\\'; i += 7)
            if (get32(frame + i + 1) == other_ip && frame[i + 5] == 0x6D && frame[i + 6] == 0x38) list = 2;
        if (size < BIG || get32(at) != 0x504F4755) continue;
        for (int i = 8; i < BIG - 42; ++i) wrong |= at[i] != (u8)(i * 7);
        for (int i = 0; i < 6; ++i) other[i] = frame[6 + i];
        wrong |= get32(frame + 26) == my_ip, other_ip = get32(frame + 26);
        there = 1, blue = (get32(at + 4) & 4) != 0;
        if (frame[0] == 0xFF) to_all = 0;
        else to_me = 0;
      }
    }
    const int now = wrong ? 0xF800 : to_all > 60 || to_me > 60 || list < 2 ? 0xFFE0 : blue ? 0x001F : 0x07E0;
    if (now != shown) fill((u32)(shown = now));
  }
}

void main(void)
{
  PVR(0x50) = 0, PVR(0x54) = 0;
  PVR(0x5C) = 1 << 20 | 239 << 10 | 159;
  PVR(0x44) = 1 << 2 | 1;
  PVR(0xE8) = 0x100; // it starts blank, and each pixel is two wide
  REG(0xA05F6C80) = 0x3A980000;
  REG(0xA05F6C8C) = 0x6155407F;
  fill(0xF800);
  show_on_unit();
  if (*(volatile u8*)0xAC008046 == 'N') network(); // T-9990N
  u32 before = 0;
  for (int turn = 0;; ++turn)
  {
    wait_frame();
    if (turn % 16 == 0) fill(0xF800 | (u32)(turn / 16 % 32) << 6);
    const u32 down = buttons(), fresh = down & ~before;
    before = down;
    if (fresh & 2) save(0x01010101u * ((u32)turn & 0x7F));
    if (fresh & 0x400) shake();
  }
}
