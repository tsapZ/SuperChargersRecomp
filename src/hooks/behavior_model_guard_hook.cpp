// A missing null check in the game's model update, met in a two-player LAN party.
//
// sub_828B5930 takes a CBehaviorModelInstance (r3, kept in r31), gets its CBehaviorCharacter through the
// mBehaviorCharacter handle (+0x44, sub_82463A08 then sub_828EA448, kept in r30) and leaves early, through
// loc_828B5990 (which hands the character back with sub_824ABAB0), when the character, the model's
// mCombiner (+0x1C) or the combiner's skeleton (+0xC) is null. It does not check the character's
// _havokBehaviorCharacter (+0x14), whose +0x40 it reads next (lwz r11,20(r30); lwz r10,64(r11)).
//
// Found 2026-12-18 in a LAN party test between two copies of the game: the guest crashed reading guest
// 0x40 at 0x828B5984 0.1 s after the party's channels opened for the first story level, with r30 a
// CBehaviorCharacter (vtable 0x8212D8E8) and r11 = 0. A character whose Havok behaviour isn't made yet
// has nothing to update, so the hook (on the first of those loads, 0x828B597C) leaves the way the
// function's own three checks do. Safe: it only acts where the game would read address 0x40 or 0x14,
// and loc_828B5990 is where every other early exit goes.

#include <cstdint>

#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>

namespace {

uint32_t LoadU32(uint32_t guest_address) {
  return rex::memory::load_and_swap<uint32_t>(
      rex::system::kernel_state()->memory()->virtual_membase() + guest_address);
}

}  // namespace

bool BehaviorModelGuardHook(PPCRegister& r30) {
  const uint32_t havok = LoadU32(r30.u32 + 0x14);
  return havok == 0 || LoadU32(havok + 0x40) == 0;
}
