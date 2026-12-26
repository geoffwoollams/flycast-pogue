// The program on tests/run.sh's discs. It fills the screen with a colour that changes, saves to the memory unit when B is
// pressed, shakes the controller with X, on the disc for networks speaks to the others that run it, and on the one for the
// graphics chip has that draw.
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

// ---- the graphics chip

static void give(const u32* words) // 32 bytes of what is to be drawn
{
  volatile u32* const queue = (volatile u32*)0xE0000000;
  for (int i = 0; i < 8; ++i) queue[i] = words[i];
  __asm__ volatile("pref @%0" : : "r"(queue));
}

static void rectangle(int left, int top, int right, int bottom, u32 colour, int fog)
{
  // whole numbers up to 512 as floats
  #define FLOAT(n) ({ u32 v = (u32)(n), e = 0; if (v) { while (v >> e > 1) ++e; v = (e + 127) << 23 | (v << (23 - e) & 0x7FFFFF); } v; })
  const u32 kind[8] = {0x80000000, 6u << 29, 1u << 29 | (fog ? 0 : 2u << 22), 0, 0, 0, 0, 0};
  give(kind);
  for (int i = 0; i < 4; ++i)
  {
    const u32 corner[8] = {0xE0000000 | (i == 3) << 28, FLOAT(i & 2 ? right : left), FLOAT(i & 1 ? bottom : top), 0x3F800000, 0, 0, colour, 0};
    give(corner);
  }
}

static void draws(void)
{
  volatile u32* const memory = (volatile u32*)0xA5000000;
  static const u32 none[8];
  static const u32 background[15] = {7u << 29, 1u << 29 | 2u << 22, 0, 0, 0, 0x3F000000, 0xFF000000, 0, 0, 0x3F000000, 0xFF000000, 0, 0, 0x3F000000, 0xFF000000};
  for (u32 i = 0; i < 80; ++i) // ten tiles by eight: only opaque things
  {
    volatile u32* const tile = memory + 0x380000 / 4 + i * 6;
    tile[0] = (i == 79 ? 0x80000000 : 0) | (i / 10) << 8 | (i % 10) << 2, tile[1] = 0x300000 + i * 32;
    for (int each = 2; each < 6; ++each) tile[each] = 0x80000000;
  }
  for (int i = 0; i < 15; ++i) memory[0x280000 / 4 + i] = background[i];
  PVR(0xEC) = 0xA4, PVR(0xF0) = 0x110011; // the picture is where a television shows it
  REG(0xFF000038) = 0x10;
  PVR(0x20) = 0x200000, PVR(0x2C) = 0x380000;
  PVR(0x48) = 1, PVR(0x4C) = 80;
  PVR(0x68) = 319 << 16, PVR(0x6C) = 239 << 16;
  PVR(0x7C) = 0x27DF77;
  PVR(0x88) = 0x3F000000, PVR(0x8C) = 1 << 24 | 0x80000 / 4 << 3;
  PVR(0xB8) = 0xFF07, PVR(0xF4) = 0x400;
  PVR(0x124) = 0x300000, PVR(0x12C) = 0x340000, PVR(0x128) = 0x200000, PVR(0x130) = 0x280000;
  PVR(0x13C) = 7 << 16 | 9, PVR(0x140) = 1, PVR(0x164) = 0x310000;
  for (int i = 0; i < 128; ++i) PVR(0x200 + 4 * i) = 0xFFFF; // nothing is seen through this fog
  for (int turn = 0;; ++turn)
  {
    // Red fog, then none for a while, and as it is back it is green
    const int fog = turn < 100 || turn >= 200;
    PVR(0xB0) = turn < 100 ? 0xFF0000 : 0x00FF00;
    PVR(0x144) = 0x80000000;
    (void)PVR(0x144);
    rectangle(60, 40, 260, 200, 0xFF0000FF, fog);
    rectangle(280, 10, 310, 30, 0xFFFFFFFF, 0);
    give(none);
    PVR(0x60) = turn & 1 ? 0x100000 : 0;
    REG(0xA05F6900) = 4;
    PVR(0x14) = 1;
    while (!(REG(0xA05F6900) & 4)) {}
    PVR(0x50) = turn & 1 ? 0x100000 : 0;
    wait_frame();
  }
}

// ---- what no game should ask for: the console stays whole

typedef int call(u32 r4, u32 r5, u32 r6, u32 r7);
#define DRIVE8(at) (*(volatile u8*)(0xA05F7000 + (at)))
#define DRIVE16(at) (*(volatile u16*)(0xA05F7000 + (at)))

static void ask_drive(const u16* packet)
{
  DRIVE8(0x9C) = 0xA0;
  while ((DRIVE8(0x18) & 0x88) != 8) {}
  DRIVE8(0x9C) = 0xEF; // it is busy with the first
  for (int i = 0; i < 6; ++i) DRIVE16(0x80) = packet[i];
}

static int drive(int command, int offset, int size) // how many bytes it gives or waits for, which are then in `frame`
{
  const u16 packet[6] = {(u16)command, (u16)offset, (u16)size, 0, 0, 0};
  ask_drive(packet);
  while (DRIVE8(0x18) & 0x80) {}
  if (!(DRIVE8(0x18) & 8)) return 0;
  const int count = DRIVE8(0x90) | DRIVE8(0x94) << 8;
  for (int i = 0; i < count / 2; ++i)
    if (command == 0x12) DRIVE16(0x80) = 0;
    else
    {
      const u16 both = DRIVE16(0x80);
      frame[2 * i] = (u8)both, frame[2 * i + 1] = (u8)(both >> 8);
    }
  return count;
}

static int zeros(int from, int to)
{
  while (from < to) if (frame[from++]) return 0;
  return 1;
}

static void asks_too_much(void)
{
  call* const flash = *(call**)0x8C0000B8;
  call* const discs = *(call**)0x8C0000BC;
  static const u32 ones = 0xFFFFFFFF;
  int right = 0;
  // the settings' memory is 128 KB
  right |= (flash(0x10000, (u32)&ones, 4, 2) == 4) << 0;
  right |= (flash(0x1FFFE, (u32)&ones, 4, 2) == -1) << 1;
  right |= (flash(0x4000000, (u32)&ones, 4, 2) == -1) << 2;
  right |= (flash(0x1FFFE, (u32)&ones, 0xFFFFFFFF, 2) == -1) << 3;
  // what the drive tells about itself, and what of that can be set
  right |= (drive(0x12, 0, 10) == 10) << 4;
  right |= (drive(0x12, 200, 20) == 0) << 5;
  right |= (drive(0x11, 0, 32) == 32 && frame[10] == 'S') << 6;
  right |= (drive(0x11, 32, 200) == 200 && zeros(0, 200)) << 7;
  right |= (drive(0x13, 0, 200) == 200 && frame[0] == 0xF0 && zeros(10, 200)) << 8;
  right |= (drive(0x15, 0, 200) == 200 && frame[2] == 2 && zeros(6, 200)) << 9;
  // two sectors to where there is room for one: the second is at the start of the memory, which is there a second time
  static u32 what[4] = {45150, 2, 0x8CFFF800, 0};
  const u32 last = *(volatile u32*)0xAC0000B8;
  const int asked = discs(16, (u32)what, 0, 0);
  discs(0, 0, 0, 2);
  right |= (*(volatile u32*)0xACFFF800 == 0x41474553 && last != *(volatile u32*)0xAC0088B8 && *(volatile u32*)0xAC0000B8 == *(volatile u32*)0xAC0088B8) << 10;
  // the drive's state, which is 10 bytes long, and where it reads, which is 14
  right |= (drive(0x10, 8, 40) == 40 && zeros(0, 40)) << 11;
  discs(asked, (u32)what, 0, 1); // it takes no other request before that
  what[0] = 1, what[1] = 200, what[2] = (u32)frame;
  for (int i = 0; i < 200; ++i) frame[i] = 0xAA;
  discs(34, (u32)what, 0, 0);
  discs(0, 0, 0, 2);
  right |= (frame[3] == 14 && frame[13] != 0xAA && frame[14] == 0xAA && frame[199] == 0xAA) << 12;
  // more of the settings' memory than there is
  right |= (flash(0, (u32)frame, 0xFFFFFFFF, 1) == -1) << 13;
  // to play and to seek in ways there aren't: refused, and it says why
  right |= (drive(0x0520, 0, 0) == 0 && drive(0x13, 0, 10) == 10 && frame[2] == 5 && frame[8] == 0x24) << 14;
  right |= (drive(0x0621, 0, 0) == 0 && drive(0x13, 0, 10) == 10 && frame[2] == 5 && frame[8] == 0x24) << 15;
  // no sectors, straight to the memory
  DRIVE8(0x84) = 1;
  right |= (drive(0x2030, 0, 0) == 0) << 16;
  // 17 sectors (more than it reads at once) to a place for more, whose size isn't a multiple of 32
  static const u16 read[6] = {0x2030, 0xB000, 0x005E, 0, 0, 17}; // from 45150 on
  for (int i = 0; i < 40960; i += 4) *(volatile u32*)(0xAC800000 + i) = 0xAAAAAAAA;
  ask_drive(read);
  REG(0xA05F7414) = 0;
  REG(0xA05F7404) = 0x0C800000, REG(0xA05F7408) = 40960 + 31, REG(0xA05F740C) = 1;
  REG(0xA05F7414) = 1, REG(0xA05F7418) = 1;
  while (DRIVE8(0x18) & 0x80) {}
  right |= (*(volatile u32*)0xAC800000 == 0x41474553 && *(volatile u32*)(0xAC800000 + 34812) != 0xAAAAAAAA) << 17;
  right |= (*(volatile u32*)(0xAC800000 + 34816) == 0xAAAAAAAA) << 18;
  DRIVE8(0x84) = 0;
  fill(right == 0x7FFFF ? 0x07E0 : 0x001F);
  // else what went wrong, for who looks: a black square for each that is right
  for (int each = 0; each < 19; ++each)
    for (int y = 0; y < 8; ++y)
      for (int x = 0; x < 8; ++x) if (right >> each & 1) ((volatile u16*)0xA5000000)[(20 + y) * 320 + 20 + each * 16 + x] = 0;
  for (;;) {}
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
  if (*(volatile u8*)0xAC008046 == 'P') draws(); // T-9990P
  if (*(volatile u8*)0xAC008046 == 'B') asks_too_much(); // T-9990B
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
