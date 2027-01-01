// The free camera's place in this game (free_camera_hook.cpp).
#pragma once

#include <cstdint>

#include <rex/ppc/context.h>

namespace superchargersrecomp {

// Player 1's Skylander, at its feet (where_hook.cpp, on the game's thread).
void NoteCameraPlayer(float x, float y, float z);

// Turns the camera the game has just made, its CCameraSystemInstance at `at`, while the free camera is on (photo_mode_hook.cpp,
// which has the hook on the game's camera, right after the game's own code).
void TurnFreeCamera(PPCContext& ctx, uint8_t* base, uint32_t at);

// The angle across that camera's picture has now, in radians: the free camera's, or `game`, the game's own.
float FreeCameraAngle(uint32_t at, float game);

}  // namespace superchargersrecomp
