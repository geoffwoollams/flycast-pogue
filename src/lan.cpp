#include "lan.h"
#include "arena.h"

#include "net.h"

#include "types.h"
#include "hw/bba/bba.h"
#include "hw/sh4/sh4_sched.h"
#include "network/netservice.h"

#include <SDL3/SDL_timer.h>
#include <xxhash.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <random>

namespace pogue::lan {

namespace {

using Bytes = std::vector<uint8_t>;
using Mac = std::array<uint8_t, 6>;

constexpr uint32_t MARK = 0x4C504344; // "DCPL"
constexpr uint8_t VERSION = 3;
enum Kind : uint8_t { HELLO = 1, BYE = 2, FRAME = 3 };

constexpr size_t SMALLEST = 14, LARGEST = 1518; // an Ethernet frame
constexpr size_t PART = 1200;                   // of a frame in one message: with it, a packet fits into any VPN's
constexpr size_t MOST_PEERS = 32, MOST_WAITING = 256;
constexpr int MOST_AT_ONCE = 512; // messages read in a millisecond of the console's time, or a frame
constexpr int MOST_ANSWERS = 2000; // to greetings, in HELLO_EVERY
constexpr uint64_t HELLO_EVERY = 500, LOST_AFTER = 5000; // milliseconds

// The router of this network: each console has its own, inside this program
constexpr uint32_t NETWORK = 0x0A2F0000, MASK = 0xFFFF0000, ROUTER = NETWORK | 1; // 10.47.0.0
constexpr Mac ROUTER_MAC = {0x02, 0x47, 0, 0, 0, 1}, EVERYONE = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

struct Peer
{
  uint64_t id = 0;
  net::Address at{};
  int nearness = 0;
  uint64_t word = 0;     // what it wants to hear back
  uint64_t heard = 0;    // from that address
  Mac mac{};
  uint32_t ip = 0;
  uint16_t last = 0;     // the newest frame's number, and which of the 64 before it came
  uint64_t came = 0;
  bool any = false;
  uint16_t half = 0;     // a frame of which one part is here
  int half_part = -1;
  Bytes half_data;
};

Game s_game;
uint64_t s_id, s_name; // this console, as long as it is on; and the game
uint64_t s_secret;     // nobody else knows it
int s_answers;
Mac s_mac;
uint32_t s_ip;
bool s_leased; // the game was told its address: it stays
bool s_open;
std::vector<Peer> s_peers;
std::deque<Bytes> s_waiting; // frames for the console
uint64_t s_said_hello;
uint16_t s_sent;
int s_schedule = -1;
unsigned s_in, s_out, s_dropped;

uint32_t Get32(const uint8_t* at) { return uint32_t(at[0]) << 24 | at[1] << 16 | at[2] << 8 | at[3]; }
uint16_t Get16(const uint8_t* at) { return uint16_t(at[0] << 8 | at[1]); }
void Put32(uint8_t* at, uint32_t value) { at[0] = uint8_t(value >> 24), at[1] = uint8_t(value >> 16), at[2] = uint8_t(value >> 8), at[3] = uint8_t(value); }
void Put16(uint8_t* at, uint16_t value) { at[0] = uint8_t(value >> 8), at[1] = uint8_t(value); }

net::Writer Message(Kind kind)
{
  net::Writer message;
  message.Put(MARK).Put(VERSION).Put(uint8_t(kind)).Put(s_id);
  return message;
}

// This console's number, which its network address is made of. It is random, so that no two are the same, and kept
void ReadNumber()
{
  const fs::path path = s_game.folder / "network";
  uint8_t number[8];
  if (const auto kept = ReadFile(path, sizeof number); kept && kept->size() == sizeof number) std::copy(kept->begin(), kept->end(), number);
  else
  {
    std::random_device random;
    for (uint8_t& byte : number) byte = uint8_t(random());
    WriteFile(path, number, sizeof number);
  }
  // Its first byte says that nobody was given this address by its maker
  s_mac = {0x02, number[0], number[1], number[2], number[3], number[4]};
  s_ip = NETWORK | std::clamp<uint32_t>(Get16(number + 5), 0x0100, 0xFEFE);
}

void ToConsole(Bytes frame)
{
  if (s_waiting.size() >= MOST_WAITING) ++s_dropped;
  else s_waiting.push_back(std::move(frame));
}

// ---- the router

uint16_t Sum(const uint8_t* data, size_t size, uint32_t sum = 0)
{
  for (size_t i = 0; i + 1 < size; i += 2) sum += Get16(data + i);
  if (size & 1) sum += uint32_t(data[size - 1]) << 8;
  while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
  return uint16_t(~sum);
}

Bytes Packet(const Mac& to, uint8_t protocol, uint32_t from_ip, uint32_t to_ip, const Bytes& inside)
{
  Bytes frame(34 + inside.size());
  std::copy(to.begin(), to.end(), frame.begin());
  std::copy(ROUTER_MAC.begin(), ROUTER_MAC.end(), frame.begin() + 6);
  Put16(&frame[12], 0x0800);
  uint8_t* ip = &frame[14];
  ip[0] = 0x45;
  Put16(ip + 2, uint16_t(20 + inside.size()));
  ip[8] = 64, ip[9] = protocol;
  Put32(ip + 12, from_ip), Put32(ip + 16, to_ip);
  Put16(ip + 10, Sum(ip, 20));
  std::copy(inside.begin(), inside.end(), frame.begin() + 34);
  return frame;
}

Bytes Udp(uint16_t from, uint16_t to, const Bytes& inside)
{
  Bytes udp(8 + inside.size());
  Put16(&udp[0], from), Put16(&udp[2], to), Put16(&udp[4], uint16_t(udp.size()));
  std::copy(inside.begin(), inside.end(), udp.begin() + 8);
  return udp;
}

// Hands the console its address
void Dhcp(const uint8_t* asked, size_t size)
{
  if (size < 240 || asked[0] != 1 || Get32(asked + 236) != 0x63825363) return;
  int kind = 0;
  for (size_t at = 240; at + 1 < size && asked[at] != 255;)
  {
    if (!asked[at]) { ++at; continue; }
    const size_t length = asked[at + 1];
    if (at + 2 + length > size) return;
    if (asked[at] == 53 && length == 1) kind = asked[at + 2];
    at += 2 + length;
  }
  if (kind != 1 && kind != 3 && kind != 8) return;
  Bytes answer(asked, asked + 240);
  answer[0] = 2;
  answer[3] = 0;
  std::fill(answer.begin() + 44, answer.begin() + 236, 0);
  Put32(&answer[16], s_ip), Put32(&answer[20], ROUTER);
  const auto option = [&](uint8_t code, uint32_t value) {
    const uint8_t all[] = {code, 4, uint8_t(value >> 24), uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)};
    answer.insert(answer.end(), std::begin(all), std::end(all));
  };
  answer.insert(answer.end(), {53, 1, uint8_t(kind == 1 ? 2 : 5)});
  option(54, ROUTER), option(51, 7 * 86400), option(58, 3 * 86400), option(59, 6 * 86400), option(1, MASK);
  option(28, NETWORK | ~MASK), option(3, ROUTER), option(6, ROUTER);
  answer.push_back(255);
  answer.resize(std::max<size_t>(answer.size(), 300));
  s_leased = true;
  ToConsole(Packet(EVERYONE, 17, ROUTER, 0xFFFFFFFF, Udp(67, 68, answer)));
  if (kind != 1) Log("network: the console is %u.%u.%u.%u", s_ip >> 24, s_ip >> 16 & 255, s_ip >> 8 & 255, s_ip & 255);
}

// ---- Quake III finds matches only with a server on the internet that lists them. The router is that server, and lists the
// consoles in this network: those with a match then tell about it (AskedForMatch)

constexpr const char* LISTS[] = {"master.quake3arena.com", "master.id-q3a.games.sega.net"};
constexpr uint16_t LIST_PORT = 27950, GAME_PORT = 27960;

bool IsList(const std::string& name)
{
  return std::any_of(std::begin(LISTS), std::end(LISTS), [&](const char* list) { return !SDL_strcasecmp(list, name.c_str()); });
}

void List(uint32_t ip, uint32_t from, uint16_t port, const uint8_t* asked, size_t size)
{
  static constexpr char question[] = "\xFF\xFF\xFF\xFFgetservers", start[] = "\xFF\xFF\xFF\xFFgetserversResponse", end[] = "\\EOT";
  if (size < sizeof question - 1 || std::memcmp(asked, question, sizeof question - 1)) return;
  Bytes answer(start, start + sizeof start - 1);
  for (const Peer& peer : s_peers)
  {
    uint8_t entry[7] = {'\\'};
    Put32(entry + 1, peer.ip), Put16(entry + 5, GAME_PORT);
    answer.insert(answer.end(), std::begin(entry), std::end(entry));
  }
  answer.insert(answer.end(), end, end + sizeof end - 1);
  Log("network: the game asks for others, %d of them", int(s_peers.size()));
  ToConsole(Packet(s_mac, 17, ip, from, Udp(LIST_PORT, port, answer)));
}

// The name a question to a name server is about, and where it ends; 0 if it isn't one
size_t Question(const uint8_t* asked, size_t size, std::string& name)
{
  if (Get16(asked + 4) != 1) return 0;
  size_t at = 12;
  while (at < size && asked[at])
  {
    const size_t length = asked[at];
    if (length > 63 || at + 1 + length >= size || name.size() > 250) return 0;
    if (!name.empty()) name += '.';
    for (size_t i = 1; i <= length; ++i) name += asked[at + i] > ' ' && asked[at + i] < 127 ? char(asked[at + i]) : '?';
    at += 1 + length;
  }
  return at + 5 <= size ? at + 5 : 0;
}

// What the console sends to the router itself. Other names aren't known and other networks not there: it says so at once, so
// that no game waits for them
void ToRouter(const Bytes& frame)
{
  if (frame.size() < 34 || Get16(&frame[12]) != 0x0800 || frame[14] != 0x45) return;
  const uint8_t* ip = &frame[14];
  const size_t length = Get16(ip + 2);
  if (length < 20 || 14 + length > frame.size() || Get16(ip + 6) & 0x3FFF) return;
  const uint32_t from = Get32(ip + 12), to = Get32(ip + 16);
  const uint8_t* inside = ip + 20;
  const size_t size = length - 20;
  if (ip[9] == 17 && size >= 8 && Get16(inside + 2) == 67) return Dhcp(inside + 8, size - 8);
  if (ip[9] == 17 && size >= 8 + 12 && Get16(inside + 2) == 53)
  {
    std::string name;
    const size_t question = Question(inside + 8, size - 8, name);
    if (!question) return;
    const bool known = IsList(name);
    if (static std::string last; name != last) last = name, Log("network: the game looks for %s", name.c_str());
    Bytes answer(inside + 8, inside + 8 + question);
    answer[2] = uint8_t((answer[2] & 1) | 0x80), answer[3] = known ? 0x80 : 0x83; // an answer; or no such name
    std::fill(answer.begin() + 6, answer.begin() + 12, 0);
    if (known && Get16(&answer[question - 4]) == 1)
    {
      answer[7] = 1;
      answer.insert(answer.end(), {0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 0, 0, 0, 0});
      Put32(&answer[answer.size() - 4], ROUTER);
    }
    ToConsole(Packet(s_mac, 17, to, from, Udp(53, Get16(inside), answer)));
  }
  else if (ip[9] == 17 && size >= 8 && to == ROUTER && Get16(inside + 2) == LIST_PORT)
    List(to, from, Get16(inside), inside + 8, size - 8);
  else if (ip[9] == 1 && to == ROUTER && size >= 8 && inside[0] == 8)
  {
    Bytes answer(inside, inside + size);
    answer[0] = 0, answer[2] = answer[3] = 0;
    Put16(&answer[2], Sum(answer.data(), answer.size()));
    ToConsole(Packet(s_mac, 1, to, from, answer));
  }
  else if (ip[9] == 6 && size >= 20 && inside[13] & 2)
  {
    // A connection: refused
    Bytes answer(20);
    Put16(&answer[0], Get16(inside + 2)), Put16(&answer[2], Get16(inside));
    Put32(&answer[8], Get32(inside + 4) + 1);
    answer[12] = 0x50, answer[13] = 0x14;
    uint8_t about[12];
    Put32(about, to), Put32(about + 4, from), Put16(about + 8, 6), Put16(about + 10, 20);
    uint32_t sum = 0;
    for (int i = 0; i < 12; i += 2) sum += Get16(about + i);
    Put16(&answer[16], Sum(answer.data(), answer.size(), sum));
    ToConsole(Packet(s_mac, 6, to, from, answer));
  }
}

// Who has the router's address? Whether that was the question
bool AskedForRouter(const Bytes& frame)
{
  if (frame.size() < 42 || Get16(&frame[12]) != 0x0806 || Get16(&frame[20]) != 1 || Get32(&frame[38]) != ROUTER) return false;
  Bytes answer(60);
  std::copy(s_mac.begin(), s_mac.end(), answer.begin());
  std::copy(ROUTER_MAC.begin(), ROUTER_MAC.end(), answer.begin() + 6);
  std::copy(frame.begin() + 12, frame.begin() + 20, answer.begin() + 12);
  Put16(&answer[20], 2);
  std::copy(ROUTER_MAC.begin(), ROUTER_MAC.end(), answer.begin() + 22);
  Put32(&answer[28], ROUTER);
  std::copy(frame.begin() + 22, frame.begin() + 32, answer.begin() + 32);
  ToConsole(std::move(answer));
  return true;
}

// ---- the other consoles

void SendFrame(const Peer& peer, uint16_t number, const Bytes& frame)
{
  const int parts = frame.size() > PART ? 2 : 1;
  for (int part = 0; part < parts; ++part)
  {
    net::Writer message = Message(FRAME);
    message.Put(number).Put(uint8_t(part)).Put(uint8_t(parts));
    const auto from = frame.begin() + std::ptrdiff_t(part * PART);
    message.data.insert(message.data.end(), from, part + 1 < parts ? from + std::ptrdiff_t(PART) : frame.end());
    net::Send(peer.at, message.data);
  }
}

void FromConsole(Bytes frame)
{
  ++s_out;
  // Its loader fills a frame up only to 60, and some send less
  if (frame.size() < 60) frame.resize(60);
  if (AskedForRouter(frame)) return;
  const bool all = frame[0] & 1;
  if (std::equal(ROUTER_MAC.begin(), ROUTER_MAC.end(), frame.begin())) return ToRouter(frame);
  // Asking for an address is for the router alone
  if (all && Get16(&frame[12]) == 0x0800 && frame[14] == 0x45 && frame[23] == 17 && Get16(&frame[36]) == 67) return ToRouter(frame);
  const uint16_t number = ++s_sent;
  for (const Peer& peer : s_peers)
    if (all || std::equal(peer.mac.begin(), peer.mac.end(), frame.begin())) SendFrame(peer, number, frame);
}

// What only one who gets the messages for that address can know. A console is believed once it says it back: so nobody else can take its
// place by repeating its greetings, or have frames sent to somebody who never asked for them
uint64_t Word(const net::Address& to, uint64_t id)
{
  const uint64_t about[] = {to.sin_addr.s_addr, to.sin_port, id};
  return XXH64(about, sizeof about, s_secret);
}

void SayHello(const net::Address& to, uint64_t id, uint64_t back)
{
  net::Writer hello = Message(HELLO);
  hello.Put(s_name);
  for (const uint8_t byte : s_mac) hello.Put(byte);
  hello.Put(s_ip).Put(id ? Word(to, id) : 0).Put(back).Put(to.sin_addr.s_addr).Put(to.sin_port);
  if (id) net::Send(to, hello.data);
  else net::SendToAll(hello.data);
}

std::string Text(const net::Address& at)
{
  const uint32_t ip = ntohl(at.sin_addr.s_addr);
  char text[32];
  std::snprintf(text, sizeof text, "%u.%u.%u.%u:%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255, unsigned(ntohs(at.sin_port)));
  return text;
}

void GetHello(uint64_t id, const net::Address& from, net::Reader& reader)
{
  const uint64_t name = reader.Get<uint64_t>(), now = SDL_GetTicks();
  Mac mac;
  for (uint8_t& byte : mac) byte = reader.Get<uint8_t>();
  const uint32_t ip = reader.Get<uint32_t>();
  const uint64_t word = reader.Get<uint64_t>(), back = reader.Get<uint64_t>();
  net::Address to{};
  to.sin_addr.s_addr = reader.Get<uint32_t>(), to.sin_port = reader.Get<uint16_t>();
  if (!reader.Good() || name != s_name || (ip & MASK) != NETWORK || mac[0] & 1 || mac == ROUTER_MAC) return;
  // One that was sent to another address is passed on by somebody else. (Further away a router may have changed the address)
  if (word && net::Nearness(from) && (net::Nearness(to) != 2 || ntohs(to.sin_port) != net::Port())) return;
  auto peer = std::find_if(s_peers.begin(), s_peers.end(), [&](const Peer& p) { return p.id == id; });
  if (!word || back != Word(from, id))
  {
    // It hasn't heard from here yet, at that address. (To all it says the same for ever, also to those it knows)
    if ((peer == s_peers.end() || word || !net::Same(peer->at, from)) && ++s_answers <= MOST_ANSWERS) SayHello(from, id, word);
    return;
  }
  const int nearness = net::Nearness(from);
  if (peer == s_peers.end())
  {
    if (s_peers.size() >= MOST_PEERS)
    {
      // One that only greets makes room
      const auto idle = std::find_if(s_peers.begin(), s_peers.end(), [](const Peer& p) { return !p.any; });
      if (idle == s_peers.end()) return;
      s_peers.erase(idle);
    }
    Peer fresh;
    fresh.id = id, fresh.at = from, fresh.nearness = nearness;
    s_peers.push_back(fresh);
    peer = s_peers.end() - 1;
    Log("network: another console at %s", Text(from).c_str());
    SayHello(from, id, word);
  }
  // The same one can be heard over several ways: the nearest of those that work is taken
  else if (!net::Same(peer->at, from))
  {
    if (nearness <= peer->nearness && now - peer->heard < LOST_AFTER / 2) return;
    peer->at = from, peer->nearness = nearness;
    Log("network: that console is nearer at %s", Text(from).c_str());
  }
  peer->heard = now, peer->word = word, peer->mac = mac, peer->ip = ip;
  // Two consoles have one number only if somebody copied the folder. The one with the greater id takes another
  if ((ip == s_ip || mac == s_mac) && id < s_id)
  {
    if (ip == s_ip && !s_leased) s_ip = NETWORK | std::clamp<uint32_t>((s_ip + 0x101) & 0xFFFF, 0x0100, 0xFEFE);
    static bool told;
    if ((s_leased || mac == s_mac) && !told) told = true, Log("warning network: another console has the same address as this one");
  }
}

// Whether a frame of that number is new
bool New(Peer& peer, uint16_t number)
{
  const int16_t ahead = int16_t(number - peer.last);
  if (!peer.any || ahead > 0 || ahead < -1000)
  {
    peer.came = peer.any && ahead > 0 && ahead < 64 ? peer.came << ahead | uint64_t(1) << (ahead - 1) : 0;
    peer.any = true, peer.last = number;
    return true;
  }
  if (!ahead || ahead < -64) return false;
  const uint64_t bit = uint64_t(1) << (-ahead - 1);
  if (peer.came & bit) return false;
  peer.came |= bit;
  return true;
}

// Whether another console asks what match is played here; the game itself has no answer to that
bool AskedForMatch(const Peer& peer, const Bytes& frame)
{
  static constexpr char question[] = "\xFF\xFF\xFF\xFFgetinfo ", start[] = "\xFF\xFF\xFF\xFFinfoResponse\n";
  if (frame.size() < 42 + sizeof question - 1 || Get16(&frame[12]) != 0x0800 || frame[14] != 0x45 || frame[23] != 17 || Get16(&frame[36]) != GAME_PORT ||
      std::memcmp(&frame[42], question, sizeof question - 1)) return false;
  const std::string match = arena::Match();
  if (match.empty()) return false;
  Bytes text(start, start + sizeof start - 1);
  text.insert(text.end(), match.begin(), match.end());
  Bytes answer = Packet(peer.mac, 17, Get32(&frame[30]), Get32(&frame[26]), Udp(GAME_PORT, Get16(&frame[34]), text));
  std::copy(s_mac.begin(), s_mac.end(), answer.begin() + 6);
  SendFrame(peer, ++s_sent, answer);
  return true;
}

void GetFrame(Peer& peer, net::Reader& reader)
{
  const uint16_t number = reader.Get<uint16_t>();
  const int part = reader.Get<uint8_t>(), parts = reader.Get<uint8_t>();
  const size_t size = reader.Left();
  if (!reader.Good() || parts < 1 || parts > 2 || part >= parts || !size || size > PART) return;
  Bytes data(reader.Rest(), reader.Rest() + size);
  if (parts == 2)
  {
    if (!part && size != PART) return;
    if (peer.half_part < 0 || peer.half != number || peer.half_part == part)
    {
      peer.half = number, peer.half_part = part, peer.half_data = std::move(data);
      return;
    }
    peer.half_part = -1;
    if (part) peer.half_data.insert(peer.half_data.end(), data.begin(), data.end()), data = std::move(peer.half_data);
    else data.insert(data.end(), peer.half_data.begin(), peer.half_data.end());
    peer.half_data.clear();
  }
  if (data.size() < SMALLEST || data.size() > LARGEST || !New(peer, number)) return;
  // For this console, and from that one
  if (!(data[0] & 1) && !std::equal(s_mac.begin(), s_mac.end(), data.begin())) return;
  if (!std::equal(peer.mac.begin(), peer.mac.end(), data.begin() + 6)) return;
  ++s_in;
  if (AskedForMatch(peer, data)) return;
  ToConsole(std::move(data));
}

void Listen()
{
  std::vector<uint8_t> message;
  net::Address from;
  // Not without an end, should somebody send faster than this reads
  for (int count = 0; count < MOST_AT_ONCE && net::Receive(&message, &from); ++count)
  {
    net::Reader reader(message);
    if (reader.Get<uint32_t>() != MARK || reader.Get<uint8_t>() != VERSION) continue;
    const uint8_t kind = reader.Get<uint8_t>();
    const uint64_t id = reader.Get<uint64_t>();
    if (!reader.Good() || !id || id == s_id) continue;
    if (kind == HELLO)
    {
      GetHello(id, from, reader);
      continue;
    }
    const auto peer = std::find_if(s_peers.begin(), s_peers.end(), [&](const Peer& p) { return p.id == id && net::Same(p.at, from); });
    if (peer == s_peers.end()) continue;
    if (kind == FRAME) GetFrame(*peer, reader);
    else if (kind == BYE)
    {
      Log("network: the console at %s is gone", Text(from).c_str());
      s_peers.erase(peer);
    }
  }
}

// Every millisecond of the console's time
int Deliver(int, int, int, void*)
{
  if (!s_open) return 0;
  Listen();
  // A few at a time, as from a real cable
  for (int count = 0; count < 4 && !s_waiting.empty() && bba_recv_frame(s_waiting.front().data(), u32(s_waiting.front().size())); ++count) s_waiting.pop_front();
  return SH4_MAIN_CLOCK / 1000;
}

bool Start()
{
  if (s_open) return true;
  if (!net::Open(s_game.peers)) return false;
  std::random_device random;
  s_id = (uint64_t(random()) << 32 | random()) | 1; // never 0
  s_secret = uint64_t(random()) << 32 | random();
  s_open = true;
  s_said_hello = 0;
  Log("network: on");
  return true;
}

void Stop()
{
  if (!s_open) return;
  for (const Peer& peer : s_peers) net::Send(peer.at, Message(BYE).data);
  net::Close();
  s_peers.clear(), s_waiting.clear();
  s_open = s_leased = false;
  Log("network: off");
}

} // namespace

void Prepare(const Game& game)
{
  s_game = game;
  s_name = XXH64(game.name.data(), game.name.size(), 0);
  ReadNumber();
}

void Close()
{
  Stop();
  if (s_schedule >= 0) sh4_sched_unregister(s_schedule);
  s_schedule = -1;
}

void Update()
{
  if (!s_open) return;
  Listen();
  const uint64_t now = SDL_GetTicks();
  s_peers.erase(std::remove_if(s_peers.begin(), s_peers.end(), [&](const Peer& peer) {
    if (now - peer.heard < LOST_AFTER) return false;
    Log("network: nothing from the console at %s any more", Text(peer.at).c_str());
    return true;
  }), s_peers.end());
  if (s_said_hello && now - s_said_hello < HELLO_EVERY) return;
  s_said_hello = now;
  s_answers = 0;
  SayHello({}, 0, 0);
  for (const Peer& peer : s_peers) SayHello(peer.at, peer.id, peer.word);
}

void Begin()
{
  if (!s_open) return;
  if (s_schedule < 0) s_schedule = sh4_sched_register(0, Deliver);
  if (!sh4_sched_is_scheduled(s_schedule)) sh4_sched_request(s_schedule, 1000);
}

void Again()
{
  if (s_schedule >= 0) sh4_sched_request(s_schedule, 1000);
}

bool Linked() { return s_open && !s_peers.empty(); }
int Others() { return s_open ? int(s_peers.size()) : 0; }

void Report()
{
  Log("network: %d other console(s), %u frames in, %u out, %u lost here", int(s_peers.size()), s_in, s_out, s_dropped);
  s_in = s_out = s_dropped = 0;
}

} // namespace pogue::lan

// ---- what the console's adapters call

namespace net::modbba {

using namespace pogue;

bool start() { return lan::Start(); }
void stop() { lan::Stop(); }

void macAddress(u8* address) { std::copy(lan::s_mac.begin(), lan::s_mac.end(), address); }

void receiveEthFrame(const u8* frame, u32 size)
{
  if (size >= lan::SMALLEST && size <= lan::LARGEST && lan::Start()) lan::FromConsole({frame, frame + size});
}

void writeModem(u8) {}
int readModem() { return -1; }
int modemAvailable() { return 0; }

} // namespace net::modbba
