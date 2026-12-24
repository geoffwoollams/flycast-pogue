// What arena.cpp puts into the game: code for the console's processor, run by the game itself. scripts/build.sh compiles it to
// build/arena.bin, which starts with the addresses of the functions that are called in place of the game's own.
// What it tells the others follows the game's server: Copyright (C) 1999-2005 Id Software, Inc., GNU General Public License 2 or later.

struct Address { int kind; unsigned ip; unsigned short port; };
struct Message { int flags[2]; unsigned char *data; int most, size, read, bit; };
struct Variable { char *text[7]; float value; int number; };
struct Frame { int area_size; unsigned char area[32], player[0x1BC]; int entities, first, sent, heard, size; }; // what a player was told last
struct Server { int known, time, flags; char *clients; int entity_places, next_entity; };

enum { FREE, ZOMBIE, CONNECTED, PRIMED, ACTIVE }; // a client
enum { NETWORK = 3 };                             // an address
enum { ONLINE = 8 };                              // the connection
enum { SIZE = 0x18330, FRAMES = 32, COMMANDS = 64, LARGEST = 16384, BOT = 8, MOST = 4 };

#define AT(type, address) (*(type volatile *)(address))
#define CONNECTION AT(int, 0x8C2E1310)
#define RUNNING AT(struct Variable *, 0x8C3E9E20)
#define PLACES AT(struct Variable *, 0x8C51E51C)
#define SERVER (*(struct Server volatile *)0x8C4D30BC)
#define LOCALHOST AT(char, 0x8C0F39C0)

// In a client
#define STATE(c) AT(int, c)
#define COMMAND(c, n) ((c) + 0x404 + ((n) & (COMMANDS - 1)) * 1024)
#define LAST_COMMAND(c) AT(int, (c) + 0x10404)
#define KNOWN_COMMAND(c) AT(int, (c) + 0x10408)
#define ITS_COMMAND(c) AT(int, (c) + 0x10430)
#define ENTITY(c) AT(char *, (c) + 0x10434)
#define KNOWN_FRAME(c) AT(int, (c) + 0x10464)
#define HEARD(c) AT(int, (c) + 0x1046C)
#define DELAYED(c) AT(int, (c) + 0x10474)
#define FRAME(c, n) ((struct Frame *)((c) + 0x1047C) + ((n) & (FRAMES - 1)))
#define EVERY(c) AT(int, (c) + 0x14304) // milliseconds between two frames
#define CHANNEL(c) ((c) + 0x14308)
#define ADDRESS(c) ((struct Address *)((c) + 0x14310))
#define SENT(c) AT(int, (c) + 0x14324)

// The game's own
#define KeepConnecting ((void (*)(void))0x8C0522F2)
#define Bots ((void (*)(int))0x8C091DB0)
#define ToClient ((void (*)(struct Address *, struct Message *))0x8C04E8B0)
#define Request ((void (*)(struct Address *, struct Message *))0x8C094398)
#define Unpack ((int (*)(void *, struct Message *))0x8C078584)
#define Execute ((void (*)(char *, struct Message *))0x8C0930C0)
#define FrameOfBot ((void (*)(char *))0x8C094D3C)
#define MakeFrame ((void (*)(char **, int))0x8C094F04)
#define SendFrame ((void (*)(char **, int))0x8C0950EC)
#define PlayerOf ((const void *(*)(int))0x8C093252)
#define Copy ((void (*)(void *, const void *, int))0x8C055D78)
#define Start ((void (*)(struct Message *, void *, int))0x8C07673C)
#define Byte ((void (*)(struct Message *, int))0x8C0769DC)
#define Long ((void (*)(struct Message *, int))0x8C0769E4)
#define String ((void (*)(struct Message *, const char *))0x8C0769FC)
#define Data ((void (*)(struct Message *, const void *, int))0x8C07682C)
#define Player ((void (*)(struct Message *, const void *, const void *))0x8C077418)
#define Entities ((void (*)(const struct Frame *, const struct Frame *, struct Message *))0x8C094854)
#define Send ((void (*)(struct Message *, char *))0x8C0947F4)

// Each turn of the server. Going online takes a few steps, which otherwise only the game's page for it does
static void Turn(int time)
{
  if (CONNECTION != ONLINE) KeepConnecting();
  Bots(time);
}

// Each message from the network. The game takes them all for its client's, as if a server were always elsewhere
static void Packet(struct Address *from, struct Message *message)
{
  if (!RUNNING->number) { ToClient(from, message); return; }
  if (message->size < 4) return;
  const unsigned char *data = message->data;
  if ((data[0] & data[1] & data[2] & data[3]) == 0xFF)
  {
    // The server says of everyone who joins that they are at this console
    const char first = LOCALHOST;
    LOCALHOST = '-';
    Request(from, message);
    LOCALHOST = first;
    return;
  }
  char *client = SERVER.clients;
  for (int i = 0; i < PLACES->number; ++i, client += SIZE)
  {
    const struct Address *there = ADDRESS(client);
    if (STATE(client) == FREE || there->kind != from->kind || there->ip != from->ip || there->port != from->port) continue;
    if (Unpack(CHANNEL(client), message) && STATE(client) != ZOMBIE)
    {
      HEARD(client) = SERVER.time;
      Execute(client, message);
    }
    return;
  }
}

// What one at another console is told, in the way of the game's servers elsewhere: the commands it doesn't have yet, and what is
// different from the last frame it has. The game only knows how to tell those at this console, all at once
static void Tell(char *client)
{
  unsigned char data[LARGEST];
  struct Message message;
  Start(&message, data, sizeof data);
  for (int i = KNOWN_COMMAND(client) + 1; i <= LAST_COMMAND(client); ++i)
  {
    Byte(&message, 5);
    Long(&message, i);
    String(&message, COMMAND(client, i));
  }
  // The game leaves the player out of a frame, as it takes that from the match itself for those here
  MakeFrame(&client, 1);
  const int now = SENT(client);
  struct Frame *frame = FRAME(client, now);
  const struct Frame *before = 0;
  Copy(frame->player, PlayerOf((client - SERVER.clients) / SIZE), sizeof frame->player);
  int ago = now - KNOWN_FRAME(client);
  if (STATE(client) == ACTIVE && KNOWN_FRAME(client) > 0 && ago > 0 && ago < FRAMES - 3) before = FRAME(client, KNOWN_FRAME(client));
  if (before && before->first <= SERVER.next_entity - SERVER.entity_places) before = 0;
  if (!before) ago = 0;
  Byte(&message, 7);
  Long(&message, ITS_COMMAND(client));
  Long(&message, SERVER.time);
  Byte(&message, ago);
  Byte(&message, SERVER.flags | (DELAYED(client) ? 1 : 0) | (STATE(client) != ACTIVE ? 2 : 0));
  Byte(&message, frame->area_size);
  Data(&message, frame->area, frame->area_size);
  Player(&message, before ? before->player : 0, frame->player);
  Entities(before, frame, &message);
  Send(&message, client);
}

// At the end of each turn: everyone is told what they see
static void TellAll(void)
{
  static int last[MOST];
  char *here[MOST], *client = SERVER.clients;
  int count = 0;
  for (int i = 0; i < PLACES->number && i < MOST; ++i, client += SIZE)
  {
    if (STATE(client) == FREE) continue;
    const char *entity = ENTITY(client);
    if (entity && AT(int, entity + 0x1A0) & BOT) FrameOfBot(client);
    else if (ADDRESS(client)->kind != NETWORK) here[count++] = client;
    else if (STATE(client) != ZOMBIE)
    {
      const int since = SERVER.time - last[i];
      if (since >= 0 && since < EVERY(client)) continue;
      last[i] = SERVER.time;
      Tell(client);
    }
  }
  if (!count) return;
  MakeFrame(here, count);
  SendFrame(here, count);
}

// The last words of a server
static void Goodbye(char **clients, int number)
{
  char *here[MOST];
  int count = 0;
  for (int i = 0; i < number && i < MOST; ++i)
    if (ADDRESS(clients[i])->kind == NETWORK) Tell(clients[i]);
    else here[count++] = clients[i];
  if (count) SendFrame(here, count);
}

__attribute__((section(".start"), used)) static void *const start[] = {Turn, Packet, TellAll, Goodbye};
