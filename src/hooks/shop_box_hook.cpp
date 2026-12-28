// The run's shop on the Academy's own shop stands (Core of Light #284): three of them hold the Soul Gems the run's seller
// has, the game's own box sells them, for the run's coins. Nothing of it reaches the figure or the save.
//
// The stands, read in the recompiled code (2026-12-25), CCollectibleShopPedestalComponent {+0x0C its data, +0x10 its
// entity, +0x1C its reward, +0x20 what stands on it, +0x24 the player}:
// - sub_8303F7A8(stand), from its start sub_83048108, fills it: sub_8303F630 first throws a sale item out that is over,
//   sub_83032950 finds the stand's CCollectibleShopSaleItem {+0x08 stand, +0x0C a handle to what it sells, +0x2C bought}
//   in the game's list, and the reward becomes a copy of the data's with that one in it. That list is in the save.
// - sub_830459C0(stand, …) answers the button with the box: sub_82EA29F0 makes its CGuiEventCollectibleShop.
// - sub_8303F358(stand, …, answer) hears how the box ended. For "buy" it asks the tracker to sell itself (vtable +0x84,
//   sub_829E88A0: 0 = done; the gold, the collection and the save are in there), plays the stand's animation and marks the
//   sale item as bought.
// - sub_8298F098 (vtable +0x50): whether a tracker is collected already; such a one isn't put up and can't be bought.
//   sub_82999608(…, 13, player) is the player's gold, sub_82EEDE40 the shop's discount.
// - The purse beside the box is a CGuiBehaviorAbilityShopMoney {+0x08 what it counts, 0 = gold}. It asks for the gold when
//   the Academy's menus are made, long before a box opens, and sub_830AF560(purse, gold) writes its text.
//
// So a stand of ours gets a sale item of our own that is in no list, "collected" is no for its tracker while the stand is
// filled and its box is open, buying goes to the run, and the gold is the run's coins as long as the box is up. The game
// fills the stands each time the Academy loads, which is after every level.
//
// The other stands sell the game's own Soul Gems, and with random ones (run_gem_random) somebody else joins. The window gets
// the stand's tracker (reward +0x18, a handle) and shows its names and texts, so from the window's opening until its answer the
// tracker's seven shown fields are the joiner's (GemJoinerTracker) and then its own again, before the game sells it: what is
// bought and saved stays the gem on the stand. The window's script (UI_ShopPopUp_2015, read 2026-12-28) asks the event's tracker for
// its name and its description once, when the event of the opening comes, and that event is sent right after sub_82EA29F0 made it.
// A tracker answers such questions with its title and description (vtable +0x64 and +0x68, the fields +0x94 and +0x98), two of the
// seven. No run has shown the window yet.
//
// Not with the title update's own exe: its trackers have other offsets. The page (portal_rex/run_shop.h) stays there.

#include "hooks/shop_box_hook.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>

#include "dev/where.h"
#include "hooks/gem_mark_hook.h"
#include "hooks/seller_hook.h"
#include "portal/run_logic.h"
#include "portal_rex/run_rules.h"
#include "xex/title_update.h"

extern "C" void __imp__sub_8303F7A8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8303F630(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_83032950(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_830459C0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82EA29F0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8303F358(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8298F098(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_829E88A0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82999608(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82EEDE40(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_830AF560(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_825E6080(PPCContext& __restrict ctx, uint8_t* base);  // to r3 where the entity r4 stands
extern "C" void sub_824AD190(PPCContext& __restrict ctx, uint8_t* base);  // a handle at r3 to the object r4

namespace {

namespace run = skylanders::run;

// Three stands side by side, left of the shop keeper: shopPedestalSoulGem, shopPedestalLegendaryTreasure and
// shopPedestalSkystone of the Academy, by their place (x, y; the running game has no names for them). The others keep
// selling what the game has.
struct Spot {
  float x, y;
};
constexpr std::array<Spot, 3> kStands = {{{-47375.0f, 42408.0f}, {-47384.0f, 41957.0f}, {-47086.0f, 42748.0f}}};
constexpr float kNear = 60.0f;
constexpr uint32_t kItem = 0x40, kItemThing = 0x0C;        // a sale item of our own
constexpr uint32_t kStandEntity = 0x10, kStandReward = 0x1C, kRewardTracker = 0x18;
// Of a Soul Gem's tracker: the ability's pictures, its names, the title, the description, the toy's data.
constexpr std::array<uint32_t, 7> kShown = {0x78, 0x7C, 0x80, 0x84, 0x94, 0x98, 0x9C};
constexpr uint32_t kTrackerFlags = 0x40, kTrackerPrice = 0x50;
constexpr uint32_t kGold = 13;
constexpr uint32_t kPurse = 0x821A8960, kPurseCounts = 0x08, kPursePlace = 0x0C;

struct Stand {
  uint32_t object = 0;   // the stand, 0: not filled by us
  uint32_t tracker = 0;  // the Soul Gem's
  std::string skylander;
};

// The game's thread writes these. The hooks that everything passes through only ask g_tracker.
std::array<Stand, kStands.size()> g_stands;
uint32_t g_items = 0;                  // the sale items
std::atomic<uint32_t> g_tracker{0};    // the one that is put up or sold right now
std::atomic<uint32_t> g_coins{0};      // the run's, while a box of ours is up
std::atomic<bool> g_box{false};
const Stand* g_filling = nullptr;
const Stand* g_pressed = nullptr;
bool g_answer = false;                 // in sub_8303F358 of a stand of ours
uint32_t g_at_stand = 0;               // the stand sub_830459C0 runs for
uint32_t g_lent = 0;                   // the Soul Gem whose shown fields are the joiner's right now
std::array<uint32_t, kShown.size()> g_lent_own, g_lent_shown;  // what it had, and what stands there now
std::string g_lent_level;

struct Purse {
  uint32_t object = 0, gold = 0;  // the gold: what the game last wrote on it
};
std::array<Purse, 4> g_purses;  // the last ones the game wrote on
size_t g_next_purse = 0;

uint32_t Load(const uint8_t* base, uint32_t at) { return rex::memory::load_and_swap<uint32_t>(base + at); }
void Store(uint8_t* base, uint32_t at, uint32_t v) { rex::memory::store_and_swap<uint32_t>(base + at, v); }
bool GuestPointer(uint32_t v) { return v >= 0x40000000 && v < 0xC0000000 && !(v & 3); }

bool DiscExe() {
  static const bool disc = skylanders::xex::OwnTitleUpdate(SKYLANDERS_XEX_SHA256).empty();
  return disc;
}
bool Offered() { return DiscExe() && superchargersrecomp::SellerWanted(); }

// The gem's own fields again, each only where ours still stands: after a level change its memory may be something else's.
void TakeBack(uint8_t* base) {
  if (!g_lent) return;
  for (size_t i = 0; i < kShown.size(); ++i) {
    if (Load(base, g_lent + kShown[i]) == g_lent_shown[i]) Store(base, g_lent + kShown[i], g_lent_own[i]);
  }
  g_lent = 0;
}

// The window of a stand of the game's opens: for a random Soul Gem it shows who joins.
void Lend(uint8_t* base, uint32_t stand) {
  TakeBack(base);
  if (!DiscExe() || !run::GemsAreRandom()) return;
  const uint32_t reward = Load(base, stand + kStandReward);
  const uint32_t handle = GuestPointer(reward) ? Load(base, reward + kRewardTracker) : 0;
  const uint32_t gem = GuestPointer(handle) ? Load(base, handle + 0x14) : 0;
  const uint32_t joiner = superchargersrecomp::GemJoinerTracker(base, gem);
  if (!joiner) return;
  for (size_t i = 0; i < kShown.size(); ++i) {
    g_lent_own[i] = Load(base, gem + kShown[i]);
    g_lent_shown[i] = Load(base, joiner + kShown[i]);
    Store(base, gem + kShown[i], g_lent_shown[i]);
  }
  g_lent = gem;
  g_lent_level = skylanders::dev::ArchiveLevel();
}

// The run's coins on the purses, or the gold again.
void WritePurses(PPCContext& ctx, uint8_t* base, bool coins) {
  for (const Purse& purse : g_purses) {
    if (!GuestPointer(purse.object) || Load(base, purse.object) != kPurse || Load(base, purse.object + kPurseCounts) ||
        !GuestPointer(Load(base, purse.object + kPursePlace))) {
      continue;  // its menu is gone
    }
    const PPCContext saved = ctx;
    ctx.r1.u64 = saved.r1.u64 - 512;
    ctx.r3.u64 = purse.object;
    ctx.r4.u64 = coins ? g_coins.load() : purse.gold;
    __imp__sub_830AF560(ctx, base);
    ctx = saved;
    ctx.fpscr.restoreGuestBits(saved.fpscr.csr);
  }
}

Spot PlaceOf(PPCContext& ctx, uint8_t* base, uint32_t stand) {
  const uint32_t entity = Load(base, stand + kStandEntity);
  if (!GuestPointer(entity)) return {};
  const PPCContext saved = ctx;
  ctx.r1.u64 = saved.r1.u64 - 512;
  const uint32_t place = ctx.r1.u32 + 256;
  ctx.r3.u64 = place;
  ctx.r4.u64 = entity;
  sub_825E6080(ctx, base);
  ctx = saved;
  ctx.fpscr.restoreGuestBits(saved.fpscr.csr);
  return {rex::memory::load_and_swap<float>(base + place), rex::memory::load_and_swap<float>(base + place + 4)};
}

uint32_t ItemAt(size_t place) { return g_items + uint32_t(place) * kItem; }

Stand* StandOf(uint32_t object) {
  for (Stand& stand : g_stands) {
    if (object && stand.object == object) return &stand;
  }
  return nullptr;
}

// The run's Soul Gem for a stand, nullptr when the game fills it.
Stand* Take(PPCContext& ctx, uint8_t* base, uint32_t object) {
  if (!Offered()) return nullptr;
  const Spot at = PlaceOf(ctx, base, object);
  size_t place = 0;
  while (place < kStands.size() && std::hypot(at.x - kStands[place].x, at.y - kStands[place].y) > kNear) ++place;
  REXLOG_INFO("Shop: the stand at {:.0f} {:.0f} is filled{}", at.x, at.y, place < kStands.size() ? ", one of the run's" : "");
  if (place == kStands.size()) return nullptr;
  Stand& stand = g_stands[place];
  stand = {};
  const std::vector<run::SellerWare> wares = run::SellerWares();
  if (place >= wares.size()) return nullptr;
  const uint32_t tracker = superchargersrecomp::GemTrackerOf(base, wares[place].skylander);
  if (!tracker) {
    REXLOG_WARN("Shop: no Soul Gem of {} in the game, the stand keeps its own", wares[place].skylander);
    return nullptr;
  }
  if (!g_items) {
    g_items = rex::system::kernel_state()->memory()->SystemHeapAlloc(uint32_t(kStands.size()) * kItem);
    if (!g_items) return nullptr;
    std::memset(base + g_items, 0, kStands.size() * kItem);
  }
  {
    const PPCContext saved = ctx;
    ctx.r1.u64 = saved.r1.u64 - 512;
    ctx.r3.u64 = ItemAt(place) + kItemThing;
    ctx.r4.u64 = tracker;
    sub_824AD190(ctx, base);
    ctx = saved;
    ctx.fpscr.restoreGuestBits(saved.fpscr.csr);
  }
  stand = {object, tracker, wares[place].skylander};
  REXLOG_INFO("Shop: {} on it, tracker {:08X}, its price in the game {}", stand.skylander, tracker, Load(base, tracker + kTrackerPrice));
  return &stand;
}

void BoxGone() {
  g_box = false;
  g_tracker = 0;
  g_pressed = nullptr;
}

}  // namespace

namespace superchargersrecomp {

bool ShopOnStands() {
  for (const Stand& stand : g_stands) {
    if (stand.object) return true;
  }
  return false;
}

void ShopStandsGone() {
  if (!ShopOnStands() && !g_box) return;
  g_stands = {};
  BoxGone();
}

void ShopWindowFrame(uint8_t* base) {
  if (g_lent && skylanders::dev::ArchiveLevel() != g_lent_level) TakeBack(base);
}

}  // namespace superchargersrecomp

REX_HOOK_RAW(sub_8303F7A8) {
  Stand* const stand = Take(ctx, base, ctx.r3.u32);
  if (!stand) return __imp__sub_8303F7A8(ctx, base);
  // The game marks a tracker it puts up (+0x40, a byte); the gem's own flags stay as they are.
  const uint32_t flags = Load(base, stand->tracker + kTrackerFlags);
  g_filling = stand;
  g_tracker = stand->tracker;
  __imp__sub_8303F7A8(ctx, base);
  g_tracker = 0;
  g_filling = nullptr;
  Store(base, stand->tracker + kTrackerFlags, flags);
}

// Ours are never over, and the game's sale item for the stand stays as it is.
REX_HOOK_RAW(sub_8303F630) {
  if (g_filling) return;
  __imp__sub_8303F630(ctx, base);
}

REX_HOOK_RAW(sub_83032950) {
  if (g_filling) {
    ctx.r3.u64 = ItemAt(size_t(g_filling - g_stands.data()));
    return;
  }
  if (g_answer) {  // nothing in the game's list to mark as bought
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_83032950(ctx, base);
}

REX_HOOK_RAW(sub_830459C0) {
  g_pressed = StandOf(ctx.r3.u32);
  g_at_stand = ctx.r3.u32;
  __imp__sub_830459C0(ctx, base);
  g_at_stand = 0;
  g_pressed = nullptr;
}

// The box is made: from here on it is up.
REX_HOOK_RAW(sub_82EA29F0) {
  if (g_pressed) {
    g_coins = run::CurrentChoices().coins;
    g_tracker = g_pressed->tracker;
    g_box = true;
    REXLOG_INFO("Shop: the box for {} opens, {} coins", g_pressed->skylander, g_coins.load());
    WritePurses(ctx, base, true);
  } else if (g_at_stand) {
    Lend(base, g_at_stand);
  }
  __imp__sub_82EA29F0(ctx, base);
}

REX_HOOK_RAW(sub_8303F358) {
  TakeBack(base);
  const Stand* const stand = StandOf(ctx.r3.u32);
  if (!stand) return __imp__sub_8303F358(ctx, base);
  const uint32_t tracker = stand->tracker, flags = Load(base, tracker + kTrackerFlags + 8);  // +0x48, set for one just bought
  g_tracker = tracker;
  g_answer = true;
  __imp__sub_8303F358(ctx, base);
  g_answer = false;
  Store(base, tracker + kTrackerFlags + 8, flags);
  REXLOG_INFO("Shop: the box for {} is closed", stand->skylander);
  BoxGone();
  WritePurses(ctx, base, false);
}

REX_HOOK_RAW(sub_8298F098) {
  if (const uint32_t ours = g_tracker.load(std::memory_order_relaxed); ours && ctx.r3.u32 == ours) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_8298F098(ctx, base);
}

REX_HOOK_RAW(sub_829E88A0) {
  const uint32_t ours = g_tracker.load(std::memory_order_relaxed);
  if (!g_answer || !ours || ctx.r3.u32 != ours) return __imp__sub_829E88A0(ctx, base);
  std::string name;
  for (const Stand& stand : g_stands) {
    if (stand.tracker == ours) name = stand.skylander;
  }
  const bool bought = !name.empty() && run::Buy(name);
  REXLOG_INFO("Shop: {} {}", name, bought ? "bought" : "not bought");
  ctx.r3.u64 = bought ? 0 : 1;
}

// Only for the menu's purse (sub_830B8CF8) and the scripts' question for a value (sub_82EA3128), told by where the call returns to:
// the toy's save asks here too (sub_82DE1438 whether to write, sub_82DDB018 what), and would put the coins on the
// figure as its gold.
static bool ForTheMenu(uint32_t returns_to) {
  return (returns_to > 0x830B8CF8 && returns_to < 0x830B8CF8 + 165 * 4) ||
         (returns_to > 0x82EA3128 && returns_to < 0x82EA3128 + 38 * 4);
}

REX_HOOK_RAW(sub_82999608) {
  if (g_box.load(std::memory_order_relaxed) && ctx.r4.u32 == kGold && ForTheMenu(uint32_t(ctx.lr))) {
    ctx.f1.f64 = double(g_coins.load());
    return;
  }
  __imp__sub_82999608(ctx, base);
}

REX_HOOK_RAW(sub_830AF560) {
  const uint32_t object = ctx.r3.u32;
  if (Offered() && GuestPointer(object) && Load(base, object) == kPurse && !Load(base, object + kPurseCounts)) {
    Purse* known = nullptr;
    for (Purse& purse : g_purses) {
      if (purse.object == object) known = &purse;
    }
    if (!known) {
      known = &g_purses[g_next_purse++ % g_purses.size()];
      known->object = object;
      REXLOG_INFO("Shop: a purse with {} gold", ctx.r4.u32);
    }
    known->gold = ctx.r4.u32;
    if (g_box) ctx.r4.u64 = g_coins.load();
  }
  __imp__sub_830AF560(ctx, base);
}

REX_HOOK_RAW(sub_82EEDE40) {
  if (g_box.load(std::memory_order_relaxed)) {
    ctx.f1.f64 = 0.0;
    return;
  }
  __imp__sub_82EEDE40(ctx, base);
}
