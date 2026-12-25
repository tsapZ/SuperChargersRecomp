// The shop character in the Academy, only in a Soul Gem run with the shop (run_soul_gems, run_shop and run_seller, all off by
// default). Who he is: kSeller below, one line. Who has the shop is the library's (portal_rex/run_seller.h), the page too
// (run_shop.h). Without such a run the hook here goes straight on to the game's own function.
//
// Read in the recompiled code and in the Academy's files (Academy.pak, 2026-12-24). Not run yet; what the first run has to show
// is in the route sc_seller_page.txt.
//
// The Academy has a shop keeper of its own: the entity "Ari", a Mabu, in the shop's tower at -46718 42222 7162, between the
// pedestals (academy.igz; his script is Academy_IdleConvo_ShopOwner). So nobody is made and nobody is taken away: he stands
// where he always does, and only the press on him opens our page instead of his chat. The story's script
// (Academy_NPC_ShopOwner) keeps him switched off until one of its objectives is done; before that nobody sells here, and the
// shop's tab in the portal menu does.
//
// The press: everything one can talk to or use has a CInteraction (vtable 8209D580): +0x10 a handle to its entity, +0x38 the
// state, +0x3C a handle to the player (CPlayer, _playerId at +0x38). A press that got through (sub_82F30810) notes the player and sets
// the state to 5, "interacted" (sub_830436A8), which calls sub_8303C1C8: the sound, the event and the message to the entity.
// state 4 is somebody who is still holding the button and has a function of its own; a run with a log of both showed a short press on
// Ari in SuperChargers go from 3 (the button shows) straight to 5. For the shop character in such a run
// that call is left out: his script hears nothing of the press, so no talk starts, and the state goes back by itself. He is
// muted the same way while a player has the shop: a press then does nothing. Nothing is written into the game.

#include "hooks/seller_hook.h"

#include <algorithm>
#include <array>
#include <string_view>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

#include "dev/where.h"
#include "hooks/shop_box_hook.h"
#include "portal_rex/run_seller.h"
#include "portal_rex/run_shop.h"

// The library's (portal_rex/run_rules.cpp).
REXCVAR_DECLARE(bool, run_soul_gems);
REXCVAR_DECLARE(bool, run_shop);
REXCVAR_DECLARE(bool, run_seller);

extern "C" void __imp__sub_8303C1C8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_825F4128(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_82463A08(PPCContext& __restrict ctx, uint8_t* base);  // the object of the handle at r3, 0 for none

namespace superchargersrecomp {
namespace {

// Who sells: the Academy's entity of this name. "Kaos" (his study, -41385 42344 7233) would work the same way.
constexpr std::string_view kSeller = "Ari";
// The hub as the game names its archive, "academy" in every log; "Academy" in level_names.cpp's table: either way is it.
constexpr std::string_view kHub = "academy";
bool IsHub(std::string_view level) {
  return std::equal(level.begin(), level.end(), kHub.begin(), kHub.end(),
                    [](char a, char b) { return (a >= 'A' && a <= 'Z' ? char(a + 32) : a) == b; });
}

constexpr uint32_t kEntityHandle = 0x10, kPlayerHandle = 0x3C;  // of a CInteraction
constexpr uint32_t kEntityName = 0x64;                          // CEntity _name
constexpr uint32_t kPlayerId = 0x38;                            // CPlayer _playerId

bool g_in_hub = false;            // the library was told so
constexpr uint32_t kEnabledByScript = 0x80;  // of an entity's flags at +0x20
bool g_there = false;             // it asked for him in this visit of the hub
std::array<uint32_t, 2> g_age{};  // frames of player 1 since each player was last seen
constexpr uint32_t kGoneAfter = 30;

uint32_t Load(uint8_t* base, uint32_t at) { return rex::memory::load_and_swap<uint32_t>(base + at); }
bool GuestPointer(uint32_t v) { return v >= 0x40000000 && v < 0xC0000000; }

// Calls into the game from the hook, on a frame below the caller's; every register and the floating-point mode are as before
// afterwards.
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

// The object behind the handle at `at`, the way sub_8303C1C8 itself asks for the entity and the player.
uint32_t Behind(PPCContext& ctx, uint8_t* base, uint32_t at) {
  GuestCall call(ctx);
  ctx.r3.u64 = at;
  sub_82463A08(ctx, base);
  return GuestPointer(ctx.r3.u32) ? ctx.r3.u32 : 0;
}

// An entity's name without the level in front ("Academy.Ari" and "Ari" are both his). Bit 0 of a text's address is a tag.
std::string NameOf(uint8_t* base, uint32_t entity) {
  const uint32_t text = Load(base, entity + kEntityName) & ~1u;
  std::string name;
  if (!GuestPointer(text)) return name;
  for (uint32_t k = 0; k < 80 && base[text + k]; ++k) name += char(base[text + k]);
  if (const size_t dot = name.rfind('.'); dot != std::string::npos) name.erase(0, dot + 1);
  return name;
}

// True when the press was the shop keeper's: the game's part of it is left out then.
bool Pressed(PPCContext& ctx, uint8_t* base, uint32_t interaction) {
  const uint32_t entity = Behind(ctx, base, interaction + kEntityHandle);
  if (!entity) return false;
  const std::string name = NameOf(base, entity);
  if (name != kSeller) {
    REXLOG_INFO("Seller: a press on \"{}\", not the shop keeper", name);
    return false;
  }
  if (ShopOnStands()) return false;  // the run's Soul Gems are on the stands around him, he has his own chat
  const uint32_t player_object = Behind(ctx, base, interaction + kPlayerHandle);
  const uint32_t player = player_object ? Load(base, player_object + kPlayerId) : 4;
  if (player >= g_age.size()) {
    REXLOG_WARN("Seller: talked to by nobody who plays ({})", player);
    return false;
  }
  const auto answer = skylanders::run::SellerTalkedTo(player);
  if (answer.open) skylanders::run::OpenShopPage(player, answer.visit);
  return true;
}

}  // namespace

// The scripts' igEntity::set_EnabledVScript (sub_825F4128, found through the names the game registers in sub_825F1680): its arguments
// at +0xC, the entity at +0 and the new value at +0x18. Academy_NPC_ShopOwner calls it once when the Academy starts, with false, as long
// as one objective of the story is open: Ari is gone then. With the seller wanted that call is left out, he stays as the level has him.
bool KeepsSeller(uint8_t* base, uint32_t call) {
  const uint32_t arguments = GuestPointer(call) ? Load(base, call + 0xC) : 0;
  const uint32_t entity = GuestPointer(arguments) ? Load(base, arguments) : 0;
  if (!GuestPointer(entity) || NameOf(base, entity) != kSeller) return false;
  const bool on = Load(base, arguments + 0x18) != 0;
  REXLOG_INFO("Seller: the game switches {} {} (he is {})", kSeller, on ? "on" : "off",
              Load(base, entity + 0x20) & kEnabledByScript ? "on" : "off");
  return !on;
}

bool SellerWanted() { return REXCVAR_GET(run_seller) && REXCVAR_GET(run_shop) && REXCVAR_GET(run_soul_gems); }

void SellerFrame(const std::string& level, uint32_t player) {
  if (!SellerWanted() || !IsHub(level)) {
    if (g_in_hub) {
      skylanders::run::SellerFrame({});
      ShopStandsGone();
    }
    g_in_hub = g_there = false;
    return;
  }
  if (player < g_age.size()) g_age[player] = 0;
  if (player != 0) return;
  g_in_hub = true;
  ++g_age[1];
  // The game's own state only, no clock of the PC's. A talk or a scene lets no press through by itself.
  skylanders::run::SellerSight sight;
  sight.in_hub = sight.calm = sight.may_open = true;
  sight.there = g_there;
  sight.players = 1u | (g_age[1] < kGoneAfter ? 2u : 0u);
  if (skylanders::run::SellerFrame(sight).make) {
    g_there = true;  // nothing to make
    REXLOG_INFO("Seller: placed at -46718 42222 7162 (Ari, the Academy's own, once the story has him there)");
  }
}

}  // namespace superchargersrecomp

// What a press on somebody or something does (see the top). Left out only for the shop keeper in a run with the shop; for
// everything else the game's own function runs as it is.
REX_HOOK_RAW(sub_8303C1C8) {
  using namespace superchargersrecomp;
  if (SellerWanted() && IsHub(skylanders::dev::ArchiveLevel()) && Pressed(ctx, base, ctx.r3.u32)) return;
  __imp__sub_8303C1C8(ctx, base);
}

// See KeepsSeller. The answer 3 is the game's own for a call that is done.
REX_HOOK_RAW(sub_825F4128) {
  using namespace superchargersrecomp;
  if (SellerWanted() && KeepsSeller(base, ctx.r3.u32)) {
    ctx.r3.u64 = 3;
    return;
  }
  __imp__sub_825F4128(ctx, base);
}
