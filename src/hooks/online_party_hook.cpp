// The story with a friend, each on their own PC with their own copy: SuperChargers' own online co-op, without Activision's servers
// (Core of Light #52's idea, found 2026-12-17, research by reading and by runs with two copies).
//
// On the console a story party was a session of Demonware's lobby: the host's game published it there, the friend's game asked for it when
// an invitation was accepted, and from then on both consoles talked to each other directly. All of that is still in the program, also the
// developers' switch for playing over a LAN (the game's own option --lanmatchmaking). With that switch the network starts without a server
// and a session is published in the game itself, but when a player signs in only the racing lobbies are switched on, not the story party.
// What is missing, and done here when online_party_folder is set (the launcher's command line; off otherwise, nothing is changed then):
//
// - sub_82AE9FD8 (a player has signed in; r3 = the network manager: +22 the LAN switch, +60 the party manager, +64 the racing lobbies):
//   after the original the party manager is switched on too, by the game's own CPartyManager::setEnabled (sub_82ADEDC0, +12 = on).
// - sub_82B16170 (may the own party be made now?): the original also wants to be signed in to Demonware's lobby. Its other conditions are
//   asked again and the lobby left out: an own address (0x8377AC14 +328), no session yet (party state +296, +349), a game being played
//   (+320, set by the title screen's A) and no loading (0x837665A0: +8, [+12] +16, +20).
// - sub_8316ADE0 (the LAN matchmaker publishes a session): the 332 bytes that describe it (number, key, address; record +48, found by its
//   number in the table at +36, sub_831699F0) are written to <folder>/party_<own address>.bin. The co-op add-on carries them to the friend.
// - sub_82B16268 (the party manager's update, once a frame): the guest (online_party_join) reads the host's file and does what accepting an
//   invitation does after the server's answer: the description goes into the game's own table of friends (sub_82AEAA08) and the game joins
//   (sub_82B29EB8: party manager, the friend's player id, 1, where the reason of a refusal goes). Refused (15: the own party is still
//   being made; 18: no party of its own yet) = again two seconds later. One description is joined once: who leaves stays out.
//
// The guest joins only once its own Skylander stands in a level (dev/where.h HasPlayer: not the title, its menus or a load), as a player
// who accepts an invitation on the console stands in the hub. Without that (2026-12-18, three runs) the guest joined while both saves
// loaded, neither reached the hub, and the guest crashed when the kit moved them on. The parties themselves are made as before, while
// the save loads: a host whose party was made only in the hub turned the guest down (ConnectionStatus=1 after five packets each way).
//
// The packets themselves go through the kernel's sockets (rexglue-sdk, system_link_address and system_link_peers).

#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/system/system_link.h>

#include "dev/where.h"

REXCVAR_DEFINE_STRING(online_party_folder, "", "Online",
                      "The story with a friend over the internet: the folder where the co-op add-on takes and puts the party's "
                      "description; empty: off. Set by the launcher");
REXCVAR_DEFINE_BOOL(online_party_join, false, "Online", "With online_party_folder: this copy joins the friend's party. Set by the launcher");

REX_EXTERN(__imp__sub_82AE9FD8);  // a player has signed in (original)
REX_EXTERN(__imp__sub_82B16170);  // may the own party be made (original)
REX_EXTERN(__imp__sub_8316ADE0);  // the LAN matchmaker publishes (original)
REX_EXTERN(__imp__sub_82B16268);  // the party manager's update (original)
REX_EXTERN(sub_82ADEDC0);         // CPartyManager::setEnabled
REX_EXTERN(sub_831699F0);         // a published session's record by its number
REX_EXTERN(sub_82AEAA08);         // a friend's description into the table
REX_EXTERN(sub_82B29EB8);         // join a friend's party

namespace {

constexpr uint32_t kPartySize = 332;
constexpr uint32_t kOwnAddress = 0x8377AC14;
constexpr uint32_t kLoading = 0x837665A0;
constexpr uint32_t kPartyManager = 0x83760004;

using Party = std::array<char, kPartySize>;

uint32_t Load(const uint8_t* base, uint32_t address) { return address ? rex::memory::load_and_swap<uint32_t>(base + address) : 0; }

std::filesystem::path PartyFile(uint32_t address) {
  static const std::string folder = REXCVAR_GET(online_party_folder);
  char name[32];
  std::snprintf(name, sizeof(name), "party_%08X.bin", address);
  return std::filesystem::path(std::u8string(folder.begin(), folder.end())) / name;
}

// Read once, at the first call: it comes from the command line. An own description left from an earlier session goes.
bool Enabled() {
  static const bool enabled = [] {
    if (REXCVAR_GET(online_party_folder).empty() || !rex::system::system_link::enabled()) return false;
    std::error_code error;
    std::filesystem::remove(PartyFile(rex::system::system_link::address()), error);
    return true;
  }();
  return enabled;
}

// The guest: the host's description, once it is there and this copy has a party of its own (the game leaves it for the friend's).
void JoinFriend(PPCContext& __restrict ctx, uint8_t* base, uint32_t party) {
  static const bool join = REXCVAR_GET(online_party_join) && !rex::system::system_link::peers().empty();
  if (!join || !skylanders::dev::HasPlayer()) return;
  using Clock = std::chrono::steady_clock;
  static Clock::time_point next{};
  static Party joined{};
  static uint32_t last_refusal = 0;
  const uint32_t state = Load(base, party + 8);
  if (!state || !Load(base, state + 296)) return;  // no session of its own yet: it gets one when the first level loads
  const Clock::time_point now = Clock::now();
  if (now < next) return;
  next = now + std::chrono::seconds(2);

  const uint32_t address = rex::system::system_link::peers().front();
  Party description{};
  std::ifstream in(PartyFile(address), std::ios::binary);
  if (!in.read(description.data(), description.size()) || description == joined) return;

  const uint64_t player = rex::system::system_link::player_id(address);
  const PPCContext before = ctx;
  ctx.r1.u32 -= 0x200;  // 0x70: the reason of a refusal; from 0x80: the description
  const uint32_t why = ctx.r1.u32 + 0x70, at = ctx.r1.u32 + 0x80;
  std::memcpy(base + at, description.data(), description.size());
  rex::memory::store_and_swap<uint32_t>(base + why, 0);
  ctx.r3.u64 = party;
  ctx.r4.u64 = player;
  ctx.r5.u64 = at;
  sub_82AEAA08(ctx, base);
  ctx.r3.u64 = party;
  ctx.r4.u64 = player;
  ctx.r5.u64 = 1;
  ctx.r6.u64 = why;
  sub_82B29EB8(ctx, base);
  const bool joining = (ctx.r3.u32 & 0xFF) != 0;
  const uint32_t refusal = Load(base, why);
  ctx = before;
  if (joining) {
    joined = description;
    last_refusal = 0;
    REXLOG_INFO("Online party: joining the friend's game");
  } else if (refusal != last_refusal) {
    last_refusal = refusal;
    REXLOG_INFO("Online party: the game does not join yet (reason {})", refusal);
  }
}

}  // namespace

REX_HOOK_RAW(sub_82AE9FD8) {
  const uint32_t manager = ctx.r3.u32;
  __imp__sub_82AE9FD8(ctx, base);
  if (!Enabled() || !manager) return;
  const uint32_t party = Load(base, manager + 60), racing = Load(base, manager + 64);
  if (!base[manager + 22]) {
    REXLOG_WARN("Online party: the game was started without its LAN switch (--cl=--lanmatchmaking)");
    return;
  }
  if (!racing || !base[racing + 12] || !party || base[party + 12]) return;  // nobody has signed in, or it is on already
  ctx.r3.u64 = party;
  ctx.r4.u64 = 1;
  sub_82ADEDC0(ctx, base);
  REXLOG_INFO("Online party: {}", base[party + 12] ? "on" : "the game did not switch it on");
}

REX_HOOK_RAW(sub_82B16170) {
  const uint32_t party = ctx.r3.u32;
  __imp__sub_82B16170(ctx, base);
  if (!Enabled() || ctx.r3.u32 || !party) return;
  const uint32_t state = Load(base, party + 8), own = Load(base, kOwnAddress), loading = Load(base, kLoading);
  const uint32_t level = Load(base, loading + 12);
  if (!state || !own || !loading || !Load(base, own + 328) || Load(base, state + 296) || base[state + 349] || !Load(base, state + 320) ||
      Load(base, loading + 8) || !level || Load(base, level + 16) || base[loading + 20]) {
    return;
  }
  ctx.r3.u64 = 1;
}

REX_HOOK_RAW(sub_8316ADE0) {
  const uint32_t matchmaker = ctx.r3.u32;
  __imp__sub_8316ADE0(ctx, base);
  const uint64_t result = ctx.r3.u64;
  const uint32_t table = Load(base, matchmaker + 36);
  if (!Enabled() || !(result & 0xFF) || !table) return;
  ctx.r1.u32 -= 0x80;
  const uint32_t number = ctx.r1.u32 + 0x60;
  rex::memory::store_and_swap<uint32_t>(base + number, Load(base, matchmaker + 4) - 1);  // the number this session just got
  ctx.r3.u64 = table + 4;
  ctx.r4.u64 = number;
  sub_831699F0(ctx, base);
  const uint32_t record = ctx.r3.u32;
  ctx.r1.u32 += 0x80;
  ctx.r3.u64 = result;
  if (!record) return;
  const std::filesystem::path file = PartyFile(rex::system::system_link::address());
  std::filesystem::path part = file;
  part += ".part";
  std::error_code error;
  std::filesystem::create_directories(file.parent_path(), error);
  std::ofstream(part, std::ios::binary).write(reinterpret_cast<const char*>(base + record + 48), kPartySize);
  std::filesystem::rename(part, file, error);
  if (error) {
    REXLOG_WARN("Online party: its description can't be written: {}", error.message());
  } else {
    REXLOG_INFO("Online party: made, a friend can join");
  }
}

REX_HOOK_RAW(sub_82B16268) {
  __imp__sub_82B16268(ctx, base);
  if (!Enabled()) return;
  if (const uint32_t party = Load(base, kPartyManager)) JoinFriend(ctx, base, party);
}
