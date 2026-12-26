// The Boom 5000 of title update 1.06 without Xbox Live (issue #27): step 1, a look. The machine and the vehicle customization ask
// whether the player is online and close when not; with boom_5000 on they get "yes", and every function of the machine's way through
// the game writes a line to the log when it runs. No packs, no cards: the inventory is an empty list.
//
// Only in the title update's own exe (CMakeLists.txt): the disc's code has none of this. The addresses here are the update's
// already, so config/title_update_addresses.txt keeps every one of them as it is.
//
// Read in the update's recompiled code (2026-12-26), not run yet. CMarketplace (the object at 837C0ACC) keeps the server's inventory
// at +0x18 and its balances at +0x1C, only in memory. Without the game's own server ("the lobby service", sub_829508B8 gives it, 0
// for none) it asks for nothing and refuses everything. No server is contacted and the game's own sign-in state is not touched.

#include <chrono>
#include <cstdint>
#include <string>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

#include "dev/where.h"

REXCVAR_DEFINE_BOOL(boom_5000, false, "Game",
                    "A test for the Boom 5000 of the title update: the machine and the vehicle customization open without Xbox Live. "
                    "They are empty so far, and the log says what they ask for");

// The heap for a new object, as the game's own callers ask for it: r3 the word at 8375262C.
extern "C" void sub_82470750(PPCContext& __restrict ctx, uint8_t* base);
// The game's server connection, 0 for none.
extern "C" void sub_829508B8(PPCContext& __restrict ctx, uint8_t* base);
// A new, empty CMarketplaceInventoryItemList and a new list of balances: r3 the heap.
extern "C" void sub_82AD21B8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82AD1B88(PPCContext& __restrict ctx, uint8_t* base);

namespace superchargersrecomp {
namespace {

constexpr uint32_t kMarketplace = 0x837C0ACC;  // the static word with the CMarketplace
constexpr uint32_t kHeapClass = 0x8375262C;    // what sub_82470750 is asked with
// CMarketplace's fields.
constexpr uint32_t kData = 0x08, kInventory = 0x18, kBalances = 0x1C, kDirty = 0x28;
// The three pages with a check of their own, by their vtables: KitSale (the shop), Boost, VehiclePersonalization.
constexpr uint32_t kPageKitSale = 0x821BAA28, kPageBoost = 0x821BA948, kPagePersonalization = 0x821A4D28;

// More than 0 while one of the machine's or the customization's own functions runs: only then the online check is answered here.
thread_local int t_pages = 0;

uint32_t Load(uint8_t* base, uint32_t at) { return rex::memory::load_and_swap<uint32_t>(base + at); }
bool GuestPointer(uint32_t v) { return v >= 0x40000000 && v < 0xC0000000; }
bool On() { return REXCVAR_GET(boom_5000); }

// Calls into the game from a hook, on a frame below the caller's; every register and the floating-point mode are as before
// afterwards (as in seller_hook.cpp).
class GuestCall {
 public:
  explicit GuestCall(PPCContext& ctx) : ctx_(ctx), saved_(ctx) { ctx_.r1.u64 = saved_.r1.u64 - 512; }
  ~GuestCall() {
    ctx_ = saved_;
    ctx_.fpscr.restoreGuestBits(saved_.fpscr.csr);
  }
  GuestCall(const GuestCall&) = delete;
  GuestCall& operator=(const GuestCall&) = delete;

 private:
  PPCContext& ctx_;
  PPCContext saved_;
};

class PageScope {
 public:
  explicit PageScope(bool on) : on_(on) { t_pages += on_; }
  ~PageScope() { t_pages -= on_; }
  PageScope(const PageScope&) = delete;
  PageScope& operator=(const PageScope&) = delete;

 private:
  const bool on_;
};

// One place's log lines: the first six, then one every ten seconds with the number of calls so far.
struct Told {
  uint32_t calls = 0;
  std::chrono::steady_clock::time_point last{};
  bool Now() {
    ++calls;
    const auto now = std::chrono::steady_clock::now();
    if (calls > 6 && now - last < std::chrono::seconds(10)) return false;
    last = now;
    return true;
  }
};

bool Connected(PPCContext& ctx, uint8_t* base) {
  GuestCall call(ctx);
  sub_829508B8(ctx, base);
  return ctx.r3.u32 != 0;
}

bool InHub() {
  std::string level = skylanders::dev::ArchiveLevel();
  for (char& c : level) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
  return level.starts_with("academy");
}

// A list's length, -1 for no list (+8 of the engine's lists).
int32_t Count(uint8_t* base, uint32_t object, uint32_t field) {
  const uint32_t list = GuestPointer(object) ? Load(base, object + field) : 0;
  return GuestPointer(list) ? int32_t(Load(base, list + 8)) : -1;
}

void Describe(uint8_t* base, uint32_t marketplace) {
  const uint32_t data = Load(base, marketplace + kData);
  REXLOG_INFO("Boom 5000: marketplace {:08X}: data {:08X} (items {}, currencies {}, products {}, prices {}, packs {}, rarities {}), "
              "inventory {}, balances {}, dirty {:X}",
              marketplace, data, Count(base, data, 0x18), Count(base, data, 0x1C), Count(base, data, 0x20), Count(base, data, 0x24),
              Count(base, data, 0x2C), Count(base, data, 0x30), Count(base, marketplace, kInventory),
              Count(base, marketplace, kBalances), Load(base, marketplace + kDirty));
}

// Empty lists where the game has none: its shop counter reads the balances' length without a look whether there is a list. A list
// comes with one reference, which the marketplace's field then owns, as when the game itself puts one there.
void EmptyLists(PPCContext& ctx, uint8_t* base) {
  const uint32_t marketplace = Load(base, kMarketplace);
  if (!GuestPointer(marketplace)) return;
  const bool inventory = !Load(base, marketplace + kInventory), balances = !Load(base, marketplace + kBalances);
  if (!inventory && !balances) return;
  Describe(base, marketplace);
  const auto make = [&](void (*create)(PPCContext&, uint8_t*), uint32_t field) {
    GuestCall call(ctx);
    ctx.r3.u64 = Load(base, kHeapClass);
    sub_82470750(ctx, base);
    create(ctx, base);
    if (GuestPointer(ctx.r3.u32)) rex::memory::store_and_swap<uint32_t>(base + marketplace + field, ctx.r3.u32);
    REXLOG_INFO("Boom 5000: an empty list {:08X} at +{:X}", ctx.r3.u32, field);
  };
  if (inventory) make([](PPCContext& c, uint8_t* b) { sub_82AD21B8(c, b); }, kInventory);
  if (balances) make([](PPCContext& c, uint8_t* b) { sub_82AD1B88(c, b); }, kBalances);
  Describe(base, marketplace);
}

const char* PageName(uint8_t* base, uint32_t page) {
  switch (GuestPointer(page) ? Load(base, page) : 0) {
    case kPageKitSale: return "shop";
    case kPageBoost: return "boosts";
    case kPagePersonalization: return "customization";
    default: return nullptr;
  }
}

}  // namespace
}  // namespace superchargersrecomp

using namespace superchargersrecomp;

// A function that only says that it ran, with what it got and what it gave back.
#define BOOM_TOLD(function, what)                                                                                           \
  extern "C" void __imp__##function(PPCContext& __restrict ctx, uint8_t* base);                                             \
  REX_HOOK_RAW(function) {                                                                                                  \
    static Told told;                                                                                                       \
    if (!On()) {                                                                                                            \
      __imp__##function(ctx, base);                                                                                         \
      return;                                                                                                               \
    }                                                                                                                       \
    const uint32_t r3 = ctx.r3.u32, r4 = ctx.r4.u32, r5 = ctx.r5.u32, lr = uint32_t(ctx.lr);                                \
    __imp__##function(ctx, base);                                                                                           \
    if (told.Now()) {                                                                                                       \
      REXLOG_INFO("Boom 5000: " what " ({:08X} {:08X} {:08X}, from {:08X}) gave {:08X}, call {}", r3, r4, r5, lr, ctx.r3.u32, \
                  told.calls);                                                                                              \
    }                                                                                                                       \
  }

// A page of the machine or the customization: the online check is answered while it runs. Its first update asks once.
#define BOOM_PAGE(function, what)                                                                 \
  extern "C" void __imp__##function(PPCContext& __restrict ctx, uint8_t* base);                   \
  REX_HOOK_RAW(function) {                                                                        \
    static Told told;                                                                             \
    if (On()) {                                                                                   \
      if (told.Now()) REXLOG_INFO("Boom 5000: " what " {:08X}, call {}", ctx.r3.u32, told.calls); \
      EmptyLists(ctx, base);                                                                      \
    }                                                                                             \
    PageScope scope(On());                                                                        \
    __imp__##function(ctx, base);                                                                 \
  }

// CGuiBehaviorLiveOpsKitSale's update, the pack shop (vtable 821BAA28, slot 25).
BOOM_PAGE(sub_83117B58, "shop page updates")
// CGuiBehaviorLiveOpsBoost's update (vtable 821BA948, slot 25).
BOOM_PAGE(sub_83105918, "boost page updates")
// CGuiBehaviorVehiclePersonalization's update, the vehicle customization (vtable 821A4D28, slot 25).
BOOM_PAGE(sub_82E1C170, "customization page updates")
// The part of CGuiBehaviorLiveOpsCardReveal that opens the page with the cards; a failed check makes its next update close it.
BOOM_PAGE(sub_83106440, "card page opens")

// CNetworkNodes::showNetworkErrorStatus, the scripts' check (r3 the player or -1, r4 whether to show the page, r5 and r6 where the
// answers go). In the update's scripts only the machine and the customization station ask, both in the Academy; anywhere else the
// check stays as it is. Its body asks sub_82983C40 like the pages.
extern "C" void __imp__sub_82E33CA0(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_82E33CA0) {
  static Told told;
  const bool on = On() && InHub();
  const uint32_t player = ctx.r3.u32, show = ctx.r4.u32, error = ctx.r5.u32, fine = ctx.r6.u32;
  {
    PageScope scope(on);
    __imp__sub_82E33CA0(ctx, base);
  }
  if (On() && told.Now()) {
    REXLOG_INFO("Boom 5000: a script asks for the connection (player {}, show {}, hub {}): error {}, fine {}, call {}", int32_t(player),
                show, on, GuestPointer(error) ? base[error] : 0xFF, GuestPointer(fine) ? base[fine] : 0xFF, told.calls);
  }
}

// "Is this player online?" (r3 the player, r5 whether to show the error page): 0 for yes, 1 after an error. 13 more functions ask it
// (lobbies, matches, friends); they keep the game's answer. With a real connection everybody does.
extern "C" void __imp__sub_82983C40(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_82983C40) {
  static Told told;
  if (t_pages > 0 && On()) {
    const bool connected = Connected(ctx, base);
    if (told.Now()) {
      REXLOG_INFO("Boom 5000: online check of player {} from {:08X}: {}, call {}", int32_t(ctx.r3.u32), uint32_t(ctx.lr),
                  connected ? "connected, the game answers" : "answered with yes", told.calls);
    }
    if (!connected) {
      ctx.r3.u64 = 0;
      return;
    }
  }
  __imp__sub_82983C40(ctx, base);
}

// After a good check a page has the player's sign-in watched, to show the error page when it ends. Nobody is signed in here, so
// there is nothing to watch.
extern "C" void __imp__sub_82E081E8(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_82E081E8) {
  static Told told;
  if (t_pages > 0 && On() && !Connected(ctx, base)) {
    if (told.Now()) REXLOG_INFO("Boom 5000: the watch on the sign-in is left out, call {}", told.calls);
    return;
  }
  __imp__sub_82E081E8(ctx, base);
}

// The update all of the game's pages share (_usesNetworkFeatures, +0x30: ask on the first update, +0x58). Only told, for the three
// pages above, which call it themselves.
extern "C" void __imp__sub_82E17438(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_82E17438) {
  static Told told;
  if (On()) {
    const char* name = PageName(base, ctx.r3.u32);
    if (name && told.Now()) {
      REXLOG_INFO("Boom 5000: shared update of the {} page, network {}, updated {}, call {}", name, base[ctx.r3.u32 + 0x30],
                  base[ctx.r3.u32 + 0x58], told.calls);
    }
  }
  __imp__sub_82E17438(ctx, base);
}

// The marketplace's update (vtable slot 22): asks the server for what is dirty. Here the empty lists come in before the first page.
extern "C" void __imp__sub_82992338(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_82992338) {
  static Told told;
  if (On()) {
    if (told.Now()) {
      REXLOG_INFO("Boom 5000: marketplace update, connected {}, dirty {:X}, call {}", Connected(ctx, base),
                  Load(base, ctx.r3.u32 + kDirty), told.calls);
    }
    EmptyLists(ctx, base);
  }
  __imp__sub_82992338(ctx, base);
}

// Somebody closes a page while one of ours runs: which one says the address it comes from.
extern "C" void __imp__sub_82E15B88(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_82E15B88) {
  static Told told;
  if (t_pages > 0 && On() && told.Now()) REXLOG_INFO("Boom 5000: a page closes itself, from {:08X}, call {}", uint32_t(ctx.lr), told.calls);
  __imp__sub_82E15B88(ctx, base);
}

// CMarketplaceNodes' own functions behind the scripts: is there a pack, open one, get one as a gift.
BOOM_TOLD(sub_82987718, "is there a pack")
BOOM_TOLD(sub_829877E8, "a script opens a pack")
BOOM_TOLD(sub_829878F0, "a script gives a pack")
// CMarketplace: buy with gearbits (0 started, 1 refused), open a pack, give a pack, use a boost up, buy with money.
BOOM_TOLD(sub_82997630, "buy a pack")
BOOM_TOLD(sub_829871E0, "open a pack")
BOOM_TOLD(sub_829872F0, "give a pack")
BOOM_TOLD(sub_8297B160, "use a boost up")
BOOM_TOLD(sub_829978C0, "buy with money")
// A sign-out (r4 the player): empties the lists when it is the marketplace's player.
BOOM_TOLD(sub_82954FB0, "sign-out")
// The server's answers: inventory, balances, a pack opened, a pack given, a purchase. None may come here.
BOOM_TOLD(sub_8297AFF0, "answer: inventory")
BOOM_TOLD(sub_8297B088, "answer: balances")
BOOM_TOLD(sub_8297B2C0, "answer: pack opened")
BOOM_TOLD(sub_8297B400, "answer: pack given")
BOOM_TOLD(sub_82995C28, "answer: purchase")
