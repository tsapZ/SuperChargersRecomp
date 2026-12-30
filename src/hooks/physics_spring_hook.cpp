// Swinging doors at any frame rate.
//
// The swinging doors of BattleBrawl Island are held shut by a stiff spring: a constraint of Havok, the physics library in
// the game, that pulls two points to a fixed distance. Its solver takes a fixed part (0.6) of what is missing in each of
// its 4 rounds a physics step, so the pull it writes into the solver's list is 0.6 * 4 * steps a second, and the game does
// one step per frame: 72 at the console's 30 FPS, 144 at 60, 346 at 144. The same push opened a door by 57, 31 and 17
// degrees (measured 2026-12-30), and at high frame rates nobody got through (SuperChargersRecomp #31).
//
// Here the pull is what it was at 30 frames a second, whatever the frame rate: the spring still gets where it wants to, it
// only doesn't get stronger with every frame more. The frame's length is the game's own (CClock), as in physics_rest_hook.cpp.
// At 30 FPS and below nothing changes. Only stiff springs come through here; all the other constraints keep their full
// correction, which holds things together and is right at every frame rate.

#include <cstdint>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>

REXCVAR_DEFINE_BOOL(fix_physics_springs, true, "Game",
                    "Above 30 FPS, keep the springs of swinging doors as strong as on the console (they pull once a "
                    "frame, so at a high frame rate the doors shut too hard to get through)");

namespace {

constexpr uint32_t kClockPointer = 0x83742928;  // the CClock object's pointer
constexpr uint32_t kFrameSeconds = 0x14;        // in it: the last frame's length in seconds
constexpr uint32_t kPull = 0x0C;                // in the solver's entry of a stiff spring: the pull, after its kind and two lengths

}  // namespace

// In sub_83515CF8 at 0x83517508, where the solver's entry of a stiff spring (r11) has just got all its numbers.
void PhysicsSpringHook(PPCRegister& r11) {
  if (!REXCVAR_GET(fix_physics_springs)) return;
  uint8_t* base = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t clock = rex::memory::load_and_swap<uint32_t>(base + kClockPointer);
  if (!clock) return;
  const float seconds = rex::memory::load_and_swap<float>(base + clock + kFrameSeconds);
  if (!(seconds > 0.0f) || seconds * 30.0f > 0.95f) return;  // the console's frame or a longer one; nonsense isn't ours
  uint8_t* pull = base + r11.u32 + kPull;
  rex::memory::store_and_swap<float>(pull, rex::memory::load_and_swap<float>(pull) * seconds * 30.0f);
}
