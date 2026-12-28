// Characters and vehicles from files made for the disc's game, played with the title update.
//
// Title update 5 put a field into the game's CActor: _progressionComponentHandle at +0x194. The five fields after it moved
// by four bytes and the class grew from 0x1A8 to 0x1AC. The .igz files hold their objects as they lie in memory, so the
// update brings its own copy of every character's <Name>_CharacterData.igz (675 of them in its update.pak). A character it
// doesn't know has none: the ones converted from the Wii U game, or a mod made from the disc's files. Their actor has the
// disc's layout, and the update's game takes the list pointers in it for handles and the flag at +0x1A4 for a handle too:
//
//            the disc's game                 title update 5
//   +0x194   _combatTargets                  _progressionComponentHandle
//   +0x198   _combatTargetProxy              _combatTargets
//   +0x19C   _collectiblesFilters            _combatTargetProxy
//   +0x1A0   _enabledBaseVehicleController   _collectiblesFilters
//   +0x1A4   _canCollectCollectibles         _enabledBaseVehicleController
//   +0x1A8   (the next object)               _canCollectCollectibles
//
// Found 2026-12-28 from a player's two crashes in the Academy (title update, a Wii U character and vehicle): reading guest
// 0x01000000 (the flag) in sub_824639B8, which lets a handle go, as the character's file was unloaded some seconds after
// another figure or vehicle came. The registers name the file (its directory's name hash) and show the field before, a
// list, already let go as a handle. Every unload of such a file ends so; the timing of the figures doesn't matter.
//
// sub_824F1648 (r3 the loader, r4 a record of the file, r5 the record's data) is the loader's second pass over a file: all
// pointers are in place, and no object has been told yet that it is loaded, which this pass does at the RVTB record (the
// objects' places). The file's own MTSZ record says how large its classes were when it was made. The game steps over it;
// the hook reads it, and when the file's CActor is the disc's, the fields move to where the update has them before the
// pass goes on. The new handle is empty, as in all 681 actors the update ships. The flag needs no place: +0x1A8 is the next
// object's first word, its vtable (0x82......), and the game only asks whether that byte is zero; the update's actors
// all have the flag set. Safe: only words inside the object change, only in the title update's exe, and only in files with
// the disc's CActor.
//
// Not covered: the update changed eight more classes that a figure's files hold (compared on the disc's own figures), all with
// numbers and switches in the changed places, no pointers. A few settings for online play, the horn and the wrong-way sign
// of a race are read from the wrong place for such a character.

#include <cstdint>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

#include "game/old_actor.h"
#include "xex/title_update.h"

namespace {

// The loader's fields and the records' tags, as the game's own loader (the recompiled code) reads them.
constexpr uint32_t kRecords = 0x0C;     // the first record
constexpr uint32_t kHeader = 0x10;      // the file's header: the version at +4, the number of records at +0x10
constexpr uint32_t kSections = 0x58;    // the list of the sections' addresses, its data at +0x14
constexpr uint32_t kListData = 0x14;
constexpr uint32_t kTagObjects = 0x42545652;  // "RVTB", the tags lie backwards in the file
constexpr uint32_t kActorVtable = 0x821171C8;

uint32_t Load(const uint8_t* at) { return rex::memory::load_and_swap<uint32_t>(at); }

}  // namespace

extern "C" void __imp__sub_824F1648(PPCContext& __restrict ctx, uint8_t* base);

REX_HOOK_RAW(sub_824F1648) {
  using namespace superchargersrecomp;
  static const bool update = !skylanders::xex::OwnTitleUpdate(SKYLANDERS_XEX_SHA256).empty();
  if (update && Load(base + ctx.r4.u32) == kTagObjects) {
    const uint32_t header = Load(base + ctx.r3.u32 + kHeader);
    const uint8_t* const records = base + Load(base + ctx.r3.u32 + kRecords);
    if (Load(base + header + 4) == 9 && FileClassSize(records, Load(base + header + 0x10), "CActor") == kDiscActorSize) {
      const uint32_t sections = Load(base + Load(base + ctx.r3.u32 + kSections) + kListData);
      ObjectPlaces places(base + ctx.r5.u32, Load(base + ctx.r4.u32 + 4));
      uint32_t place = 0;
      int moved = 0;
      while (places.Next(&place)) {
        uint8_t* const object = base + Load(base + sections + (place >> 27) * 4) + (place & 0x07FFFFFF);
        if (Load(object) != kActorVtable) continue;
        MoveActorFields(object);
        ++moved;
      }
      if (moved) REXLOG_INFO("Mods: a file made for the disc's game, {} character(s) in it fitted to the title update", moved);
    }
  }
  __imp__sub_824F1648(ctx, base);
}
