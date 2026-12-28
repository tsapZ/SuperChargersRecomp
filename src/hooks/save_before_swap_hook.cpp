// Gold and experience gained right before a change of Skylander aren't lost.
//
// The game keeps a CPortalTag for every place on the portal. A changed value sets its _pendingWrite, and sub_82DE1438 decides
// when that is written: at once for a few (a level, gold spent), else 3 s after the last save with 100 gold or more, or after
// 30 s. Our portal menu and the quick swap take the figure off faster than that, and the removal
// clears the flags without a write, as it does for a toy lifted by hand.
//
// sub_82DE4500 is the tag's update, called every frame for every tag (r3); it calls the decision while the tag is idle and
// _pendingWrite is set. Before it runs, the menu (skylanders-portal portal/save_wait.h) hears whether the figure has something
// that isn't written yet, a write under way (_isWriting) included. When the menu waits to take that figure off, the tag's own
// _forceInstantNextWrite is set: the decision then writes at once, by the game's own path. Nothing else is written here, and in
// ordinary play nothing is written earlier than before.
//
// Read in the recompiled code and the class's field table on 2026-12-26. Safe: the update reads these very fields of the same
// object right after. _forceInstantNextWrite is only read by the decision and cleared with the write or when the figure goes.
// _isWriting only stands until the tag's state machine has begun the write; from then until the last block is
// on the figure and read back the tag waits (_state 1) to go idle (_nextState 18). Both together leave no gap, so the menu can
// take the figure off with that word (2026-12-28). The last read of a figure that just went on looks the same: a moment longer.
// A blocked tag (_blockWrite) can't be written now, so nobody waits for it.

#include <cstdint>

#include <rex/hook.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

#include "portal/save_wait.h"
#include "xex/title_update.h"

namespace {

// CPortalTag
constexpr uint32_t kHeaderReady = 0x08;   // _headerDataReady: it knows the figure that stands there
constexpr uint32_t kSerial = 0x0C;        // _serialNumber: the first four bytes of the figure, the lowest first
constexpr uint32_t kState = 0x90;        // _state
constexpr uint32_t kNextState = 0x94;    // _nextState, after a wait
constexpr uint32_t kWaits = 1, kIdle = 18;
constexpr uint32_t kReadAgain = 2, kResetOwner = 15;  // after a reset or a recovery; a reset's last block
constexpr uint32_t kPending = 0x8C9;     // _pendingWrite
constexpr uint32_t kBlocked = 0x90C;     // _blockWrite
constexpr uint32_t kWriteAtOnce = 0x90F; // _forceInstantNextWrite
constexpr uint32_t kWriteOnIdle = 0x911; // _forceWriteOnIdle in the title update's exe; the disc's has _isWriting here
// _isWriting: one byte further on in the title update's exe, whose class has a _forceWriteOnIdle before it (both builds'
// tag updates compared 2026-12-26). The address map moves addresses, never offsets.
uint32_t Writing() {
  static const uint32_t at = skylanders::xex::OwnTitleUpdate(SKYLANDERS_XEX_SHA256).empty() ? 0x911 : 0x912;
  return at;
}

}  // namespace

extern "C" void __imp__sub_82DE4500(PPCContext& __restrict ctx, uint8_t* base);

REX_HOOK_RAW(sub_82DE4500) {
  uint8_t* const tag = base + ctx.r3.u32;
  const uint32_t state = rex::memory::load_and_swap<uint32_t>(tag + kState);
  const uint32_t next = rex::memory::load_and_swap<uint32_t>(tag + kNextState);
  // Not only a save goes on after _isWriting: a reset writes its blocks, then the owner's, and reads all again. The step that
  // starts it clears _headerDataReady (a recovery's too), so these states are looked at without that flag: only a reset or a
  // recovery sets them, and the serial number is still that figure's.
  const bool resets = state == kResetOwner || (state == kWaits && (next == kResetOwner || next == kReadAgain));
  // A write asked for while the last one still goes on (gearbits spent twice) waits in _forceWriteOnIdle, not in _pendingWrite: the
  // tag's update begins it in the first idle frame, after this hook. Without it that frame would say that nothing is left.
  if (tag[kHeaderReady] || resets) {
    const bool pending = tag[kHeaderReady] && tag[kPending] && !tag[kBlocked];
    const uint32_t serial = rex::memory::load_and_swap<uint32_t>(tag + kSerial);
    const bool writes = tag[Writing()] || tag[kWriteOnIdle] || resets || (state == kWaits && next == kIdle);
    const bool now = skylanders::portal::GameFigureSaves().Report(serial, pending || writes, true);
    if (now && pending) tag[kWriteAtOnce] = 1;
  }
  __imp__sub_82DE4500(ctx, base);
}

// The game's portal library leaves 200 ms between two commands to an Xbox 360 portal (+36, on while the byte +40 is set), so
// each block of a save, written and read back, takes half a second and a whole save over five (2026-12-28). The software portal
// answers at once and needs no pause. sub_831204A8 asks for the next command (r3: the portal); while the menu waits for a figure
// to be written, it does so without the pause, as the library itself does for other portals. Only then: everything else keeps
// its timing, and the menu never waits for a toy on a real portal. The library's own order of write, read back and compare stays.
extern "C" void __imp__sub_831204A8(PPCContext& __restrict ctx, uint8_t* base);

REX_HOOK_RAW(sub_831204A8) {
  uint8_t* const paced = base + ctx.r3.u32 + 40;
  const uint8_t before = *paced;
  if (!before || !skylanders::portal::GameFigureSaves().AnyAsked()) {
    __imp__sub_831204A8(ctx, base);
    return;
  }
  *paced = 0;
  __imp__sub_831204A8(ctx, base);
  *paced = before;
}
