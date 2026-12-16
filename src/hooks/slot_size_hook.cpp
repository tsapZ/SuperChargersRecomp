// The hero data and vehicle slot sizes as settings, for mods with bigger characters (Core of Light #56, 2026-11-18:
// SkyP4tcher's superpatcher turns the files of the player's own Wii U SuperChargers into Bowser, Donkey Kong and their
// vehicles for this game; their data doesn't fit the slots the game reserves, and the game crashed loading them until
// the tool patched two constants in the exe, which every update replaced again).
//
// Two of the game's static initializers set the sizes once at startup: sub_836C38A0 writes 0x179800 to 0x8373D548 and
// 0x8373D54C (the hero data slot), sub_836C3938 writes 0x1C2000 to 0x8373D478 and 0x8373D47C (the vehicle slot), and
// sub_836C3B70 then copies both pairs into the game's memory budget table (its +112 and +96), which the allocations
// follow later. Found from the tool's exe patch: its two byte signatures land in exactly these initializers (checked
// against the release build 2026-11-18). A setting above the game's size is written over both words right after the
// initializer ran; 0 (the default) and anything not above the game's size leave the game as it is.
//
// All slots together are one block of the game's Default pool: sub_828BD498 adds up (heroes x 9 sizes) + (vehicles x 3
// sizes), hero data and vehicle one of them each, and with two players sub_8298DF00 and sub_8298DF68 count 4 heroes and
// 4 vehicles. +1 MB each (0x279800 and 0x2C2000, what the tool's author played with) is 8 MB more. The pool has room
// for that in the disc's game (153.2 MB), but title update 5 made it 140.9 MB: 4.4 MB short, and the game crashed as it
// started (SuperChargersRecomp #19, 2026-12-16). So SlotPoolSizeHook gives the pool what the slots add.

#include <cstdint>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

// At most 16 MB a slot (code review 2026-11-18: a typo like 0x2798000, 40 MB, would make the game's allocations fail at
// load); read once at the start. Hex works in the settings file (TOML numbers); on the command line give it in decimal
// (2594816 for 0x279800).
REXCVAR_DEFINE_INT32(hero_data_slot_size, 0, "Mods",
                     "Bytes for a hero's data slot, for mods with bigger characters (Bowser and Donkey Kong from "
                     "the Wii U game: 0x279800); 0 = the game's own 0x179800")
    .range(0, 0x1000000)
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_INT32(vehicle_slot_size, 0, "Mods",
                     "Bytes for a vehicle's slot, for mods with bigger vehicles (the Clown Cruiser and the Barrel "
                     "Blaster: 0x2C2000); 0 = the game's own 0x1C2000")
    .range(0, 0x1000000)
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace {

constexpr uint32_t kHeroSlot = 0x8373D548;
constexpr uint32_t kVehicleSlot = 0x8373D478;
constexpr uint32_t kSlotsOfAKind = 4;  // heroes, and vehicles, with two players (sub_8298DF00, sub_8298DF68)

uint32_t g_slots_add = 0;  // bytes all enlarged slots together add; set by the initializers, before any pool exists

// Both words of a size pair, when the setting asks for more than the game wrote.
void Enlarge(uint8_t* base, uint32_t at, int32_t wanted, const char* what) {
  const uint32_t game = rex::memory::load_and_swap<uint32_t>(base + at);
  if (wanted <= 0 || uint32_t(wanted) <= game) return;
  rex::memory::store_and_swap<uint32_t>(base + at, uint32_t(wanted));
  rex::memory::store_and_swap<uint32_t>(base + at + 4, uint32_t(wanted));
  g_slots_add += (uint32_t(wanted) - game) * kSlotsOfAKind;
  REXLOG_INFO("Mods: {} slot {:#x} bytes (the game's {:#x})", what, uint32_t(wanted), game);
}

}  // namespace

extern "C" void __imp__sub_836C38A0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_836C3938(PPCContext& __restrict ctx, uint8_t* base);

REX_HOOK_RAW(sub_836C38A0) {
  __imp__sub_836C38A0(ctx, base);
  Enlarge(base, kHeroSlot, REXCVAR_GET(hero_data_slot_size), "hero data");
}

REX_HOOK_RAW(sub_836C3938) {
  __imp__sub_836C3938(ctx, base);
  Enlarge(base, kVehicleSlot, REXCVAR_GET(vehicle_slot_size), "vehicle");
}

// 0x8245CF58 in sub_8245CE48, which makes the Default pool: r30 is its size, just read. Nothing to do without bigger
// slots. Rounded up to 64 KB, the game's own sizes are whole KB.
void SlotPoolSizeHook(PPCRegister& size) {
  if (g_slots_add == 0) return;
  const uint32_t add = (g_slots_add + 0xFFFFu) & ~0xFFFFu;
  REXLOG_INFO("Mods: the game's Default pool {:#x} bytes (the game's {:#x}) for the bigger slots", size.u32 + add,
              size.u32);
  size.u64 = uint64_t(size.u32) + add;
}
