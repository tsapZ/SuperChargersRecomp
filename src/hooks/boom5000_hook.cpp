// The Boom 5000 of title update 1.06 without Xbox Live (issue #27). The machine and the vehicle customization ask whether the player
// is online and close when not; with boom_5000 on they get "yes", and the four things the game's server did are done here: keeping
// the packs and cards, drawing the cards of a pack (game/boom_packs.h), selling a pack and taking a used boost away. Pages, prices,
// the paying with Gearbits, the reveal and the refund for a duplicate part are the game's own.
//
// Only in the title update's own exe (CMakeLists.txt): the disc's code has none of this. The addresses here are the update's
// already, so config/title_update_addresses.txt keeps every one of them as it is.
//
// Read in the update's recompiled code (2026-12-26); a run on 2026-12-27 bought and opened all three packs. CMarketplace (the object
// at 837C0ACC) keeps the server's inventory at +0x18 and its balances at +0x1C, only in memory. Without the game's own server ("the
// lobby service", sub_829508B8 gives it, 0 for none) it asks for nothing and refuses everything. Each function hooked here runs
// unchanged when that server is there. No server is contacted and the game's own sign-in state is not touched.
//
// What a slot owns is in <user data>/boom5000/slot_<n>.txt, never in the game's save and never on a figure: the save stays as the
// disc's game and a console know it. The Gearbits are the vehicle's, and the game writes them itself.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

#include "dev/where.h"
#include "game/boom_packs.h"
#include "hooks/where_hook.h"

// Defined in settings_pages.cpp: the exe without the update has it too, it tells the launcher the settings.
REXCVAR_DECLARE(bool, boom_5000);

// The heap for a new object, as the game's own callers ask for it: r3 the word at 8375262C.
extern "C" void sub_82470750(PPCContext& __restrict ctx, uint8_t* base);
// The game's server connection, 0 for none.
extern "C" void sub_829508B8(PPCContext& __restrict ctx, uint8_t* base);
// New objects, r3 the heap, each with one reference: CMarketplaceInventoryItemList, the list of balances, CMarketplaceInventoryItem,
// CMarketplaceUnboxedLootItemList (the cards of an opened pack) and CMarketplaceUnboxedLootItem.
extern "C" void sub_82AD21B8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82AD1B88(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82AD1318(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82AD1CA0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82AD09B8(PPCContext& __restrict ctx, uint8_t* base);
// The engine's lists and references: append r4 to the list r3 (takes a reference); remove from the list r3 the object named at r4;
// hold r3; let r3 go.
extern "C" void sub_824C4250(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82A0B2E8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_824BCB10(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_824BCB40(PPCContext& __restrict ctx, uint8_t* base);
// The object behind the igHandle at r3, 0 when it is not loaded.
extern "C" void sub_82473AF0(PPCContext& __restrict ctx, uint8_t* base);
// The Gearbits as sub_82997630, the purchase, reads and takes them. Alone: r3 the game state, r4 1 (Gearbits), r5 0 (the first
// player's vehicle), the count in f1; then the same with the change in f1 and r7 0; and the counter of all Gearbits spent, r4 230,
// r5 the amount, r6 0. With the network manager there: r3 the vehicle, r4 the new count.
extern "C" void sub_829F5EE0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82A2DD38(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_829F6330(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82C5BA18(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82C5BA88(PPCContext& __restrict ctx, uint8_t* base);
// The purchase's two questions about that vehicle (r3) before it takes something from it.
extern "C" void sub_828A4EF0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82C4F858(PPCContext& __restrict ctx, uint8_t* base);
// What the marketplace does with its server's answers (sub_82995C28 a purchase, sub_8297B2C0 opened, sub_8297B400 given): the
// purchase's own counters (r3 the marketplace, r4 the product, r5 0, r6 the result); its listeners (r3 their list, r4 the result, for
// cards r5 where their list is named); the scripts' delegate (r3, r4 1 for good, r5 as before). The two with cards let one reference go.
extern "C" void sub_82992478(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82A19148(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_829699A0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82582A70(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82AA4830(PPCContext& __restrict ctx, uint8_t* base);

namespace superchargersrecomp {
namespace {

constexpr uint32_t kMarketplace = 0x837C0ACC;  // the static word with the CMarketplace
constexpr uint32_t kHeapClass = 0x8375262C;    // what sub_82470750 is asked with
// CMarketplace's fields: the data, the inventory, the balances; the listeners for a new inventory, a purchase, an opened pack, a gift.
constexpr uint32_t kData = 0x08, kInventory = 0x18, kBalances = 0x1C;
constexpr uint32_t kOnInventory = 0x30, kOnPurchase = 0x38, kOnOpened = 0x3C, kOnGiven = 0x40;
// The static words with the scripts' delegates for the same four.
constexpr uint32_t kScriptInventory = 0x837C1C1C, kScriptPurchase = 0x837C1C0C, kScriptOpened = 0x837C1C14, kScriptGiven = 0x837C1C04;
// The static word with CMetaGameFramework, its CGameState at +0x10; the static word with the network manager, 0 for none.
constexpr uint32_t kMetaGame = 0x837C1440, kState = 0x10, kNetwork = 0x837C2EC4;
// The save manager (sub_83082820 gives it, a static object) and the slot that is played, -1 for none: sub_829ED8F8 takes the slot's
// data by it.
constexpr uint32_t kSaves = 0x837DA084, kSlot = 0x18;
// CMarketplaceData: the number of the first item; the lists of items (handles), products, packs and rarities.
constexpr uint32_t kFirstItem = 0x08, kItems = 0x18, kProducts = 0x20, kPacks = 0x2C, kRarities = 0x30;

// More than 0 while one of the machine's or the customization's own functions runs: only then the online check is answered here.
thread_local int t_pages = 0;

uint32_t Load(uint8_t* base, uint32_t at) { return rex::memory::load_and_swap<uint32_t>(base + at); }
void Store(uint8_t* base, uint32_t at, uint32_t value) { rex::memory::store_and_swap<uint32_t>(base + at, value); }
bool GuestPointer(uint32_t v) { return v >= 0x40000000 && v < 0xC0000000; }
// From the start on and for the whole run: switched off in the menu while a pack opens, the card page would wait for its answer for ever.
bool On() {
  static const bool on = REXCVAR_GET(boom_5000);
  return on;
}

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

// One call into the game.
template <typename Function>
uint32_t Call(PPCContext& ctx, uint8_t* base, Function function, uint32_t r3, uint32_t r4 = 0, uint32_t r5 = 0, uint32_t r6 = 0) {
  GuestCall call(ctx);
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  ctx.r6.u64 = r6;
  function(ctx, base);
  return ctx.r3.u32;
}
#define GAME(function) [](PPCContext& c, uint8_t* b) { function(c, b); }

// A call whose last argument is where an object is named, in a word on our own frame: r4, or r5 behind a result in r4.
template <typename Function>
void CallNaming(PPCContext& ctx, uint8_t* base, Function function, uint32_t r3, uint32_t named) {
  GuestCall call(ctx);
  const uint32_t at = ctx.r1.u32 + 0x100;
  Store(base, at, named);
  ctx.r3.u64 = r3;
  ctx.r4.u64 = at;
  function(ctx, base);
}
template <typename Function>
void CallNaming(PPCContext& ctx, uint8_t* base, Function function, uint32_t r3, uint32_t result, uint32_t named) {
  GuestCall call(ctx);
  const uint32_t at = ctx.r1.u32 + 0x100;
  Store(base, at, named);
  ctx.r3.u64 = r3;
  ctx.r4.u64 = result;
  ctx.r5.u64 = at;
  function(ctx, base);
}

template <typename Function>
uint32_t New(PPCContext& ctx, uint8_t* base, Function create) {
  const uint32_t made = Call(ctx, base, create, Call(ctx, base, GAME(sub_82470750), Load(base, kHeapClass)));
  return GuestPointer(made) ? made : 0;
}

void Hold(PPCContext& ctx, uint8_t* base, uint32_t object) {
  if (GuestPointer(object)) Call(ctx, base, GAME(sub_824BCB10), object);
}

void LetGo(PPCContext& ctx, uint8_t* base, uint32_t object) {
  if (GuestPointer(object)) Call(ctx, base, GAME(sub_824BCB40), object);
}

uint32_t Behind(PPCContext& ctx, uint8_t* base, uint32_t handle_at) {
  const uint32_t object = Call(ctx, base, GAME(sub_82473AF0), handle_at);
  return GuestPointer(object) ? object : 0;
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

// Where the words of one of the engine's lists are (+8 the count, +0x14 the data): objects, handles or numbers.
std::vector<uint32_t> Places(uint8_t* base, uint32_t object, uint32_t field) {
  std::vector<uint32_t> out;
  const int32_t count = Count(base, object, field);
  if (count <= 0 || count > 4096) return out;
  const uint32_t data = Load(base, Load(base, object + field) + 0x14);
  if (!GuestPointer(data)) return out;
  for (int32_t k = 0; k < count; ++k) out.push_back(data + 4 * uint32_t(k));
  return out;
}

constexpr uint32_t kNowhere = ~0u;

// The game's own pack data, read when it is needed: a handful of times in a session.
struct Shop {
  uint32_t first = 0;           // the first item's number; an item's number is the low 14 bits of its +8
  std::vector<uint32_t> items;  // the objects by place, 0 when not loaded
  std::vector<packs::Product> products;
  std::vector<packs::Period> periods;
  std::vector<std::pair<uint32_t, packs::Pack>> kits;  // by the pack's place among the items

  uint32_t PlaceOf(uint8_t* base, uint32_t item) const {
    if (!GuestPointer(item)) return kNowhere;
    const uint32_t place = (Load(base, item + 8) & 0x3FFF) - first;
    return place < items.size() && items[place] == item ? place : kNowhere;
  }
  const packs::Pack* PackAt(uint32_t place) const {
    for (const auto& [own, pack] : kits) {
      if (own == place) return &pack;
    }
    return nullptr;
  }
};

Shop ReadShop(PPCContext& ctx, uint8_t* base, uint32_t marketplace) {
  Shop shop;
  const uint32_t data = Load(base, marketplace + kData);
  if (!GuestPointer(data)) return shop;
  shop.first = Load(base, data + kFirstItem);
  for (const uint32_t at : Places(base, data, kItems)) shop.items.push_back(Behind(ctx, base, at));
  // CMarketplaceLootBoxData: the pack's item, its guaranteed rarities, how many cards (16 bits), boosts only.
  for (const uint32_t at : Places(base, data, kPacks)) {
    const uint32_t from = Load(base, at);
    if (!GuestPointer(from)) continue;
    packs::Pack pack;
    for (const uint32_t rarity : Places(base, from, 0x0C)) pack.guaranteed.push_back(int(Load(base, rarity)));
    pack.cards = int(Load(base, from + 0x10) >> 16);
    pack.boosts_only = base[from + 0x12] != 0;
    const uint32_t place = shop.PlaceOf(base, Behind(ctx, base, from + 8));
    if (place != kNowhere && pack.cards > 0 && pack.cards <= 32) shop.kits.emplace_back(place, std::move(pack));
  }
  for (const uint32_t at : Places(base, data, kRarities)) {
    const uint32_t from = Load(base, at);
    if (!GuestPointer(from)) continue;
    shop.periods.push_back({int(Load(base, from + 8)), base[from + 0x0C] != 0, int(Load(base, from + 0x10)), int(Load(base, from + 0x14))});
  }
  // CMarketplaceProduct: bits 14 to 21 of +8 are its rarity, 255 for none, then it is the item's (+9). Each has one item and an amount.
  // An item that is not loaded can't be shown and is left out. Nothing in the data ties an item to one kind of vehicle.
  for (const uint32_t at : Places(base, data, kProducts)) {
    const uint32_t product = Load(base, at);
    if (!GuestPointer(product)) continue;
    const auto parts = Places(base, product, 0x14);
    const uint32_t part = parts.size() == 1 ? Load(base, parts[0]) : 0;
    if (!GuestPointer(part)) continue;
    const uint32_t item = Behind(ctx, base, part + 8), place = shop.PlaceOf(base, item);
    if (place == kNowhere || shop.PackAt(place)) continue;
    const uint32_t own = (Load(base, product + 8) >> 14) & 0xFF, rarity = own != 255 ? own : base[item + 9];
    if (rarity > 5) continue;
    const bool boost = (Load(base, item + 8) & 0x4000) != 0;  // _isGameConsumable: used up in the game
    shop.products.push_back({place, Load(base, part + 0x0C) & 0xFF, int(rarity), boost});
  }
  return shop;
}

// Empty lists where the game has none: its shop counter reads the balances' length without a look whether there is a list. A list
// comes with one reference, which the marketplace's field then owns, as when the game itself puts one there.
void EmptyLists(PPCContext& ctx, uint8_t* base, uint32_t marketplace) {
  if (!Load(base, marketplace + kInventory)) Store(base, marketplace + kInventory, New(ctx, base, GAME(sub_82AD21B8)));
  if (!Load(base, marketplace + kBalances)) Store(base, marketplace + kBalances, New(ctx, base, GAME(sub_82AD1B88)));
}

// What the played slot owns. All of this is only touched in the marketplace's update and by the pages, which run in the same one of
// the game's main loop; a used boost, which a vehicle in the level reports, waits in g_uses for the next update.
int g_slot = -1;           // the slot g_shelf is of
bool g_usable = false;     // its file could be read, so it may be written
bool g_writable = true;    // and it can be: otherwise the packs stay hidden, see PutInventory
bool g_old_game = false;   // the file is still a deleted game's: it goes aside before anything else
bool g_again = false;      // the game emptied its lists: put ours back in
size_t g_not_loaded = 0;   // our items the game had not loaded at the last PutInventory
std::chrono::steady_clock::time_point g_next_try{};
packs::Shelf g_shelf;

struct Use {
  uint32_t item = 0;  // the game's object of the boost
  uint32_t count = 0;
};
std::mutex g_uses_lock;
std::vector<Use> g_uses;
std::atomic<std::thread::id> g_update_thread{};  // for the log: does a use come from the same one?

// The server's answers came later than the question: a page only starts to listen after the marketplace said "started". So the
// marketplace's next update gives them.
struct Answer {
  enum Kind { kBought, kOpened, kGiven } kind;
  uint32_t object = 0;  // kBought: the product; kOpened: the cards, with our reference
};
std::vector<Answer> g_answers;

int PlayedSlot(uint8_t* base) {
  const int slot = Load(base, kSaves) ? int(Load(base, kSaves + kSlot)) : -1;  // no class pointer: not made yet
  return slot >= 0 && slot < 4 ? slot : -1;
}

std::filesystem::path ShelfFile(int slot) { return UserDataRoot() / "boom5000" / ("slot_" + std::to_string(slot) + ".txt"); }

// Is there a save of this slot? <user data>/<profile>/4156091F/00000001/SUPERCHARGERS_<slot>, or the version the content code keeps
// while a new one is written. "No" moves the slot's parts aside, so whatever can't be read counts as yes.
bool SlotHasSave(int slot) {
  const std::string name = "SUPERCHARGERS_" + std::to_string(slot);
  std::error_code ec;
  for (std::filesystem::directory_iterator it(UserDataRoot(), ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code look;
    if (std::filesystem::exists(it->path() / "4156091F" / "00000001" / name, look) || look) return true;
  }
  if (ec) return true;
  const std::filesystem::path pending = UserDataRoot() / "save-backup" / "pending";
  const auto there = std::filesystem::status(pending, ec).type();
  if (there == std::filesystem::file_type::not_found) return false;
  if (ec) return true;
  for (std::filesystem::directory_iterator it(pending, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().filename().u8string().ends_with(std::u8string(u8"_4156091F_00000001_SUPERCHARGERS_") + char8_t(u8'0' + slot))) return true;
  }
  return bool(ec);
}

size_t NotLoaded(const Shop& shop) {
  size_t count = 0;
  for (const auto& [place, amount] : g_shelf.items) count += place >= shop.items.size() || !shop.items[place];
  return count;
}

// Our shelf as the game's inventory. The list the game had goes; a page that still uses it holds it itself, as with the server.
void PutInventory(PPCContext& ctx, uint8_t* base, uint32_t marketplace, const Shop& shop) {
  const uint32_t list = New(ctx, base, GAME(sub_82AD21B8));
  if (!list) return;
  const size_t not_loaded = NotLoaded(shop);
  if (not_loaded != g_not_loaded) REXLOG_INFO("Boom 5000: {} of the {} items owned are not loaded now", not_loaded, g_shelf.items.size());
  g_not_loaded = not_loaded;
  for (const auto& [place, amount] : g_shelf.items) {
    // The machine brings every pack out that it finds here, and again when it could not be opened: without a file to write that would
    // never end. The packs come back with the next good try.
    if (!g_writable && shop.PackAt(place)) continue;
    const uint32_t item = place < shop.items.size() ? shop.items[place] : 0;
    const uint32_t entry = item ? New(ctx, base, GAME(sub_82AD1318)) : 0;
    if (!entry) continue;
    Store(base, entry + 0x08, item);  // the game's own builder of this list (sub_82965E30) takes no reference here either
    Store(base, entry + 0x0C, amount);
    Call(ctx, base, GAME(sub_824C4250), list, entry);
    LetGo(ctx, base, entry);
  }
  const uint32_t before = Load(base, marketplace + kInventory);
  Store(base, marketplace + kInventory, list);
  LetGo(ctx, base, before);
}

// A result without anything more, for the listeners at `field` and the scripts.
void Tell(PPCContext& ctx, uint8_t* base, uint32_t marketplace, uint32_t field, uint32_t result, uint32_t script) {
  const uint32_t listeners = Load(base, marketplace + field);
  if (GuestPointer(listeners)) {
    Hold(ctx, base, listeners);
    Call(ctx, base, GAME(sub_82A19148), listeners, result);
    LetGo(ctx, base, listeners);
  }
  const uint32_t delegate = Load(base, script);
  if (GuestPointer(delegate)) Call(ctx, base, GAME(sub_82582A70), delegate, 1);
}

// Reads the slot's file into g_shelf. An unusable one gives an empty shelf, and nothing is written over it.
void ReadShelf(int slot, bool other, const Shop& shop) {
  const auto file = ShelfFile(slot);
  // A new game where a deleted one was: the old parts are not the new game's.
  if (other) g_old_game = !SlotHasSave(slot);
  if (g_old_game) g_old_game = !packs::SetAside(file);
  packs::Loaded how = packs::Loaded::kUnreadable;
  g_shelf = {};
  if (!g_old_game) how = packs::Load(file, uint32_t(shop.items.size()), g_shelf);
  static packs::Loaded told = how;
  static constexpr const char* kHow[] = {"read",
                                         "read, the version before",
                                         "new",
                                         "damaged, starts empty",
                                         "can't be opened, nothing is sold or used up",
                                         "of a game with another list of items or of a later version, kept as it is; nothing is sold or used up"};
  g_slot = slot;
  g_usable = how != packs::Loaded::kUnreadable && how != packs::Loaded::kOtherList;
  g_writable = g_usable && packs::CanWrite(file);
  if (!other && how == told) return;  // a try every 30 seconds
  told = how;
  uint32_t boosts = 0, kits = 0;
  for (const auto& [place, amount] : g_shelf.items) {
    if (shop.PackAt(place)) {
      kits += amount;
    } else if (std::any_of(shop.products.begin(), shop.products.end(), [place = place](const auto& p) { return p.item == place && p.boost; })) {
      boosts += amount;
    }
  }
  REXLOG_INFO("Boom 5000: slot {}, its file: {}; {} kinds of items owned, of them {} boosts and {} closed packs in all", slot, kHow[size_t(how)],
              g_shelf.items.size(), boosts, kits);
  REXLOG_INFO("Boom 5000: the game has {} items, {} products, {} packs, {} rarities", shop.items.size(), shop.products.size(), shop.kits.size(),
              shop.periods.size());
  if (g_usable && !g_writable) {
    REXLOG_WARN("Boom 5000: the file of slot {} can't be written (write-protected, or the disk is full): no packs until it can", slot);
  }
}

// Was there a save of the played slot, and is it gone now? Deleting one in the game's menu leaves the slot's number as it is
// (sub_82E2B4E8 picks the slot and asks for the deletion; nothing found sets it back to -1), so a new game in the same slot would
// look like the old one. Only a save seen before counts: a new game has none until its first save. Two looks, two seconds apart,
// so a save that is just being replaced is never taken for a deleted one.
bool SaveDeleted(int slot, bool other) {
  static std::chrono::steady_clock::time_point next{};
  static bool seen = false;
  static int misses = 0;
  if (other) seen = false, misses = 0, next = {};
  if (other || (g_shelf.items.empty() && g_shelf.waits.empty())) return false;  // nothing to put aside
  const auto now = std::chrono::steady_clock::now();
  if (now < next) return false;
  next = now + std::chrono::seconds(2);
  if (SlotHasSave(slot)) {
    seen = true;
    misses = 0;
    return false;
  }
  return seen && ++misses >= 2;
}

// Follows the played slot: another one, or the same after the menu, reads its file. Without a slot the last list stays.
void FollowSlot(PPCContext& ctx, uint8_t* base, uint32_t marketplace) {
  static int looked = -1;  // the slot g_next_try is for
  const int slot = PlayedSlot(base);
  if (slot != looked) g_next_try = {};
  looked = slot;
  if (slot < 0) {
    g_slot = -1;
    return;
  }
  if (SaveDeleted(slot, slot != g_slot)) {
    REXLOG_INFO("Boom 5000: the save of slot {} was deleted, its parts go aside", slot);
    g_slot = -1;  // as another slot from here on: ReadShelf looks once more whether there is a save
    g_next_try = {};
  }
  const bool other = slot != g_slot;
  if (!other && !g_again && g_usable && g_writable && !g_not_loaded) return;
  const auto now = std::chrono::steady_clock::now();
  if (now < g_next_try) return;
  g_next_try = now + std::chrono::seconds(1);
  const Shop shop = ReadShop(ctx, base, marketplace);
  if (shop.items.empty() || shop.kits.empty()) return;
  bool put = other || g_again;
  if (other || !g_usable) {
    ReadShelf(slot, other, shop);
    put = put || g_usable;
  } else if (!g_writable && packs::CanWrite(ShelfFile(slot))) {
    REXLOG_INFO("Boom 5000: the file of slot {} can be written again", slot);
    g_writable = put = true;
  }
  if (NotLoaded(shop) < g_not_loaded) put = true;
  // Until then: a file that can't be used, and items that are not loaded, a look every now and then.
  if (!g_usable || !g_writable) {
    g_next_try = now + std::chrono::seconds(30);
  } else if (g_not_loaded) {
    g_next_try = now + std::chrono::seconds(10);
  }
  if (!put) return;
  g_again = false;
  PutInventory(ctx, base, marketplace, shop);
  Tell(ctx, base, marketplace, kOnInventory, 1, kScriptInventory);  // this one gets 1 for good, as from sub_8297AFF0
}

// A change of the shelf, only true when the file has it.
template <typename Change>
bool Keep(uint8_t* base, const Shop& shop, Change change) {
  if (g_slot < 0 || PlayedSlot(base) != g_slot || !g_usable || !g_writable) return false;
  packs::Shelf next = g_shelf;
  if (!change(next)) return false;
  if (!packs::Save(ShelfFile(g_slot), next, uint32_t(shop.items.size()))) {
    REXLOG_WARN("Boom 5000: the file of slot {} can't be written, nothing is changed; no packs until it can", g_slot);
    g_writable = false;
    g_again = true;  // the next update takes the packs out of the game's list, before the machine looks for one again
    g_next_try = {};
    return false;
  }
  g_shelf = std::move(next);
  return true;
}

// The Gearbits a purchase is paid from, found and changed as sub_82997630 does it.
struct Purse {
  uint32_t vehicle = 0;  // with the network manager there: this vehicle
  uint32_t state = 0;    // alone: the game state, its first player's vehicle
  uint32_t gearbits = 0;
};

Purse OpenPurse(PPCContext& ctx, uint8_t* base, uint32_t toy) {
  Purse purse;
  if (Load(base, kNetwork)) {
    const uint32_t vehicle = Load(base, toy + 0x0C);
    if (GuestPointer(vehicle) && (Call(ctx, base, GAME(sub_828A4EF0), vehicle) & 0xFF) &&
        (Call(ctx, base, GAME(sub_82C4F858), vehicle) & 0xFF) && base[vehicle + 0x34]) {
      purse.vehicle = vehicle;
      purse.gearbits = Call(ctx, base, GAME(sub_82C5BA18), vehicle) & 0xFFFF;
    }
    return purse;
  }
  const uint32_t meta = Load(base, kMetaGame);
  purse.state = GuestPointer(meta) ? Load(base, meta + kState) : 0;
  if (!GuestPointer(purse.state)) return {};
  GuestCall call(ctx);
  ctx.r3.u64 = purse.state;
  ctx.r4.u64 = 1;
  ctx.r5.u64 = 0;
  sub_829F5EE0(ctx, base);
  const double count = ctx.f1.f64;
  if (std::isfinite(count) && count > 0 && count < 1e9) purse.gearbits = uint32_t(count);
  return purse;
}

void Pay(PPCContext& ctx, uint8_t* base, const Purse& purse, uint32_t price) {
  if (purse.vehicle) {
    Call(ctx, base, GAME(sub_82C5BA88), purse.vehicle, purse.gearbits - price);
    return;
  }
  Call(ctx, base, GAME(sub_829F6330), purse.state, 230, price, 0);
  GuestCall call(ctx);
  ctx.r3.u64 = purse.state;
  ctx.r4.u64 = 1;
  ctx.r5.u64 = 0;
  ctx.r7.u64 = 0;
  ctx.f1.f64 = -double(price);
  sub_82A2DD38(ctx, base);
}

// CMarketplaceSku: +0xC the product, +0x10 the prices, the amount at +0xC of the first (there is only the one in Gearbits).
bool Buy(PPCContext& ctx, uint8_t* base, uint32_t marketplace, uint32_t sku, uint32_t toy) {
  if (!GuestPointer(sku) || !GuestPointer(toy)) return false;
  const Shop shop = ReadShop(ctx, base, marketplace);
  const uint32_t product = Behind(ctx, base, sku + 0x0C);
  if (!product) return false;
  const auto parts = Places(base, product, 0x14), prices = Places(base, sku, 0x10);
  const uint32_t part = parts.size() == 1 ? Load(base, parts[0]) : 0, cost = prices.empty() ? 0 : Load(base, prices[0]);
  if (!GuestPointer(part) || !GuestPointer(cost)) return false;
  const uint32_t place = shop.PlaceOf(base, Behind(ctx, base, part + 8)), amount = Load(base, part + 0x0C), price = Load(base, cost + 0x0C);
  const Purse purse = OpenPurse(ctx, base, toy);
  REXLOG_INFO("Boom 5000: buy item {} for {}, {} Gearbits there ({})", int32_t(place), price, purse.gearbits,
              purse.vehicle ? "the vehicle's" : purse.state ? "the first player's" : "no vehicle to pay from");
  if (!shop.PackAt(place) || !price || price > purse.gearbits) return false;
  const auto add = [&](packs::Shelf& shelf) {
    shelf.Add(place, amount);
    return true;
  };
  if (!Keep(base, shop, add)) return false;
  Pay(ctx, base, purse, price);
  g_answers.push_back({Answer::kBought, product});
  return true;
}

bool Open(PPCContext& ctx, uint8_t* base, uint32_t marketplace, uint32_t entry) {
  if (!GuestPointer(entry)) return false;
  const Shop shop = ReadShop(ctx, base, marketplace);
  const uint32_t place = shop.PlaceOf(base, Load(base, entry + 0x08));
  const packs::Pack* pack = shop.PackAt(place);
  if (!pack) return false;
  static std::mt19937 random{std::random_device{}()};
  std::vector<packs::Card> cards;
  const auto open = [&](packs::Shelf& shelf) {
    if (!shelf.Remove(place, 1)) return false;
    cards = packs::Draw(*pack, shop.products, shop.periods, shelf, random);
    shelf.Take(cards, shop.products);
    return !cards.empty();
  };
  if (!Keep(base, shop, open)) return false;
  // From here the cards are owned, whatever the page shows.
  const uint32_t list = New(ctx, base, GAME(sub_82AD1CA0));
  for (const packs::Card& card : cards) {
    REXLOG_INFO("Boom 5000: card: item {} x{}, rarity {}{}", card.item, card.amount, card.rarity, card.duplicate ? ", a duplicate" : "");
    const uint32_t shown = list ? New(ctx, base, GAME(sub_82AD09B8)) : 0;
    if (!shown) continue;
    // CMarketplaceUnboxedLootItem: the item (no reference, as in sub_8297B950), then the amount in 8 bits and "duplicate" above them.
    Store(base, shown + 0x08, shop.items[card.item]);
    Store(base, shown + 0x0C, (card.duplicate ? 0x100u : 0u) | (card.amount & 0xFF));
    Call(ctx, base, GAME(sub_824C4250), list, shown);
    LetGo(ctx, base, shown);
  }
  g_answers.push_back({Answer::kOpened, list});
  return true;
}

bool Give(PPCContext& ctx, uint8_t* base, uint32_t marketplace, uint32_t item) {
  const Shop shop = ReadShop(ctx, base, marketplace);
  const uint32_t place = shop.PlaceOf(base, item);
  const auto add = [&](packs::Shelf& shelf) {
    shelf.Add(place, 1);
    return true;
  };
  if (!shop.PackAt(place) || !Keep(base, shop, add)) return false;
  REXLOG_INFO("Boom 5000: item {} as a gift", place);
  g_answers.push_back({Answer::kGiven});
  return true;
}

// A used boost, from the start of a vehicle in a race (82E44190). Only noted: the file, the shelf and the game's entry are changed
// in the marketplace's next update, so nothing goes under the caller's feet, whatever thread it is on, and two at once both count.
void NoteUse(uint8_t* base, uint32_t entry, int32_t count) {
  if (!GuestPointer(entry) || count <= 0) return;
  const uint32_t item = Load(base, entry + 0x08);
  const bool same = std::this_thread::get_id() == g_update_thread.load();
  REXLOG_INFO("Boom 5000: the game uses {} of item {:08X} up, on {} thread", count, item, same ? "the update's" : "another");
  const std::lock_guard lock(g_uses_lock);
  if (g_uses.size() < 64) g_uses.push_back({item, uint32_t(count)});
}

// Takes the used boosts away, from the file and from the game's entry, which goes at 0.
void UseUp(PPCContext& ctx, uint8_t* base, uint32_t marketplace) {
  std::vector<Use> uses;
  {
    const std::lock_guard lock(g_uses_lock);
    if (g_uses.empty()) return;
    uses.swap(g_uses);
  }
  const Shop shop = ReadShop(ctx, base, marketplace);
  for (const Use& one : uses) {
    const uint32_t place = shop.PlaceOf(base, one.item);
    const auto use = [&](packs::Shelf& shelf) { return shelf.Remove(place, one.count) > 0; };
    if (place == kNowhere || !Keep(base, shop, use)) {
      REXLOG_WARN("Boom 5000: item {} was used and not taken away", int32_t(place));
      continue;
    }
    const uint32_t left = g_shelf.Amount(place);
    REXLOG_INFO("Boom 5000: item {} used, {} left", place, left);
    for (const uint32_t at : Places(base, marketplace, kInventory)) {
      const uint32_t own = Load(base, at);
      if (!GuestPointer(own) || Load(base, own + 0x08) != one.item) continue;
      Store(base, own + 0x0C, left);
      if (!left) CallNaming(ctx, base, GAME(sub_82A0B2E8), Load(base, marketplace + kInventory), own);
      break;
    }
  }
}

void GiveAnswers(PPCContext& ctx, uint8_t* base, uint32_t marketplace) {
  if (g_answers.empty()) return;
  const std::vector<Answer> answers = std::exchange(g_answers, {});  // a listener may ask for the next thing
  PutInventory(ctx, base, marketplace, ReadShop(ctx, base, marketplace));
  for (const Answer& answer : answers) {
    switch (answer.kind) {
      case Answer::kBought:
        Call(ctx, base, GAME(sub_82992478), marketplace, answer.object, 0, 0);
        Tell(ctx, base, marketplace, kOnPurchase, 0, kScriptPurchase);
        break;
      case Answer::kGiven:
        Tell(ctx, base, marketplace, kOnGiven, 0, kScriptGiven);
        break;
      case Answer::kOpened: {
        const uint32_t cards = answer.object, failed = cards ? 0 : 1, listeners = Load(base, marketplace + kOnOpened);
        if (GuestPointer(listeners)) {
          Hold(ctx, base, listeners);
          Hold(ctx, base, cards);
          CallNaming(ctx, base, GAME(sub_829699A0), listeners, failed, cards);
          LetGo(ctx, base, listeners);
        }
        const uint32_t delegate = Load(base, kScriptOpened);
        if (GuestPointer(delegate)) {
          Hold(ctx, base, cards);
          CallNaming(ctx, base, GAME(sub_82AA4830), delegate, failed ^ 1, cards);
        }
        LetGo(ctx, base, cards);
        break;
      }
    }
    REXLOG_INFO("Boom 5000: the game was told: {}", answer.kind == Answer::kBought ? "bought" : answer.kind == Answer::kOpened ? "opened" : "given");
  }
}

}  // namespace
}  // namespace superchargersrecomp

using namespace superchargersrecomp;

// A page of the machine or the customization: the online check is answered while it runs. Its first update asks once.
#define BOOM_PAGE(function, what)                                                                 \
  extern "C" void __imp__##function(PPCContext& __restrict ctx, uint8_t* base);                   \
  REX_HOOK_RAW(function) {                                                                        \
    static Told told;                                                                             \
    if (On()) {                                                                                   \
      if (told.Now()) REXLOG_INFO("Boom 5000: " what " {:08X}, call {}", ctx.r3.u32, told.calls); \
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

// The buttons on the vehicle's card in the race menu (CGuiBehaviorRacingTeamCard, "Choose a vehicle"; vtable 821A45D8, slot 23 calls it
// with the pressed button). "Equip Boost" is input 17: it asks the online check once and only then opens the boost page. The other
// inputs (confirm, back, the blueprint) don't ask it, so answering it here changes nothing else.
BOOM_PAGE(sub_828E2468, "race menu, a button on the vehicle's card")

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

// The marketplace's update (vtable slot 22), once a frame: asks the server for what is dirty. Here the played slot's things come in,
// and the answers to what was asked since the last one.
extern "C" void __imp__sub_82992338(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_82992338) {
  const uint32_t marketplace = ctx.r3.u32;
  __imp__sub_82992338(ctx, base);
  if (!On() || !GuestPointer(marketplace) || Connected(ctx, base)) return;
  g_update_thread = std::this_thread::get_id();
  EmptyLists(ctx, base, marketplace);
  UseUp(ctx, base, marketplace);  // first, while the slot is still the one of the race
  FollowSlot(ctx, base, marketplace);
  GiveAnswers(ctx, base, marketplace);
}

// The marketplace's own ways to its server: 0 for "started", 1 for "refused". Without the server the game refuses, and that stays so
// for everything ours can't do (too few Gearbits: the shop says so itself).
#define BOOM_SERVED(function, serve)                                                            \
  extern "C" void __imp__##function(PPCContext& __restrict ctx, uint8_t* base);                 \
  REX_HOOK_RAW(function) {                                                                      \
    if (On() && GuestPointer(ctx.r3.u32) && !Connected(ctx, base) && (serve)) {                 \
      ctx.r3.u64 = 0;                                                                           \
      return;                                                                                   \
    }                                                                                           \
    __imp__##function(ctx, base);                                                               \
  }

// Buy with Gearbits: r4 the CMarketplaceSku, r5 the page's vehicle.
BOOM_SERVED(sub_82997630, Buy(ctx, base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32))
// Open a pack: r4 its inventory entry.
BOOM_SERVED(sub_829871E0, Open(ctx, base, ctx.r3.u32, ctx.r4.u32))
// A pack as a gift from the story: r4 the pack's item.
BOOM_SERVED(sub_829872F0, Give(ctx, base, ctx.r3.u32, ctx.r4.u32))

// A boost is used up: r4 its inventory entry, r5 how many. It always returns -1, and without the server that is all it does. Its only
// caller is the start of the first local player's vehicle in an Action Pack race, once per start.
extern "C" void __imp__sub_8297B160(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_8297B160) {
  if (On() && GuestPointer(ctx.r3.u32) && !Connected(ctx, base)) NoteUse(base, ctx.r4.u32, ctx.r5.s32);
  __imp__sub_8297B160(ctx, base);
}

// A sign-out (r4 the player) empties the lists when it is the marketplace's player. Ours don't belong to a sign-in: the next update
// puts them back.
extern "C" void __imp__sub_82954FB0(PPCContext& __restrict ctx, uint8_t* base);
REX_HOOK_RAW(sub_82954FB0) {
  __imp__sub_82954FB0(ctx, base);
  if (On()) g_again = true;
}
