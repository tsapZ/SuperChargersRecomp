// Swinging doors at any frame rate.
//
// The swinging doors of BattleBrawl Island are held shut by a stiff spring: a constraint of Havok, the physics library in
// the game, that pulls two points to a fixed distance. In each of its 4 rounds a physics step the solver gives an impulse of
//   pull * mass * (what is missing in the length after the look ahead)
// with a pull of 0.6 * rounds a second and a look ahead of one round's time. The game does one step per frame, so above 30
// FPS the pull is larger and the impulses come more often: the force of a stretched spring grows with the square of the
// frame rate, while the look ahead, which damps it, shrinks. The same push opened a door by 57, 31 and 17 degrees at 30, 60
// and 144 FPS (measured 2026-12-30), and from 144 on nobody got through (SuperChargersRecomp #31).
//
// Here a spring does what it did at 30 frames a second. With s = the frame's length / (1/30 s): the pull times s squared and
// the look ahead divided by s make every impulse the console's times s, and there are 1/s times as many of them. The frame's
// length is the game's own (CClock), as in physics_rest_hook.cpp. At 30 FPS and below nothing changes. Only stiff springs
// (and the soft one that tows the umbrella in Nat1, the same case of the solver) come through here; all the other constraints
// keep their full correction, which holds things together and is right at every frame rate.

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

// This frame's length as a part of the console's, 1 when there is nothing to correct.
float PartOfConsoleFrame(const uint8_t* base) {
  if (!REXCVAR_GET(fix_physics_springs)) return 1.0f;
  const uint32_t clock = rex::memory::load_and_swap<uint32_t>(base + kClockPointer);
  if (!clock) return 1.0f;
  const float part = rex::memory::load_and_swap<float>(base + clock + kFrameSeconds) * 30.0f;
  // Nearly the console's frame or a longer one: as the game does it. Nonsense isn't ours to correct.
  return part > 0.001f && part < 0.95f ? part : 1.0f;
}

}  // namespace

// In sub_83515CF8 at 0x83517508, where the solver's entry of a stiff spring (r11) has just got all its numbers.
void PhysicsSpringHook(PPCRegister& r11) {
  uint8_t* base = rex::system::kernel_state()->memory()->virtual_membase();
  const float part = PartOfConsoleFrame(base);
  if (part == 1.0f) return;
  uint8_t* pull = base + r11.u32 + kPull;
  rex::memory::store_and_swap<float>(pull, rex::memory::load_and_swap<float>(pull) * part * part);
}

// In sub_8352C550 at 0x8352D0F8, the solver's case of such an entry: v10 has just got the look ahead, the same in all four.
void PhysicsSpringLookAheadHook(PPCVRegister& v10) {
  const float part = PartOfConsoleFrame(rex::system::kernel_state()->memory()->virtual_membase());
  if (part == 1.0f) return;
  for (float& seconds : v10.f32) seconds /= part;
}
