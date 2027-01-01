// The free camera's place in this game (skylanders-portal portal_rex/free_camera.h; Core of Light #328).
//
// The camera: sub_82E10C98 updates it once a frame (r3 the camera): its place and turn at +0x40, its angle across at +0x74
// (radians), and from them the view at 0x120, the projection at 0x160, both multiplied at 0x1A0 and the inverse
// of that at 0x1E0. The four are replaced right after it, so what the level leaves out follows too; the place at
// +0x40 stays the game's, and its next update starts from there.
//
// The player: CPlayerJumpComponent's check in where_hook.cpp, once a frame for every player, tells the place at the feet;
// none in a vehicle, whose camera stays the game's.
//
// The ray: sub_828CE678 is the game's cast through Havok's world: r3 its query (+148 the filter; a zeroed one asks for
// everything the filter lets through), r4 a collector, v1 from, v2 to, in metres, 0.0254 to a game unit. The collector as
// sub_828D9BC8 builds it for the closest hit: its class's table, a kind of 1, a place for the hits (96 bytes each: the
// normal at +16, the share of the way at +32), the count at +40.
//
// The pad: sub_83567488 is XInputGetState (r3 the player, r4 the X_INPUT_STATE).

#include "hooks/free_camera_hook.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <rex/hook.h>

#include "game/magic_moment_watch.h"
#include "portal_rex/free_camera.h"
#include "portal_rex/free_camera_guest.h"

namespace camera = skylanders::free_camera;

extern "C" void __imp__sub_828CE678(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_83567488(PPCContext& __restrict ctx, uint8_t* base);

namespace {

constexpr float kUnit = 70.0f;
constexpr camera::Space kSpace{false, true, kUnit};
constexpr uint32_t kAcross = 0x74, kView = 0x120, kProjection = 0x160, kBoth = 0x1A0, kInverse = 0x1E0;

// The filter the game asks for the ground under a Skylander's feet with, and its collector's table.
constexpr uint32_t kFilter = 0x41000004, kCollectorClass = 0x820034B0;

using Clock = std::chrono::steady_clock;

bool g_have_player = false;
camera::Vec3 g_player;
Clock::time_point g_player_at;
// What was written last, and the game's own under it: an update that leaves the matrices alone finds ours there.
uint32_t g_camera = 0;
camera::Matrix g_view, g_projection, g_own_view, g_own_projection;
float g_across = 0;  // radians, 0 while the picture is the game's

}  // namespace

namespace superchargersrecomp {

void NoteCameraPlayer(float x, float y, float z) {
  g_player = kSpace.ToWorld({x, y, z});
  g_player_at = Clock::now();
  g_have_player = true;
}

void TurnFreeCamera(PPCContext& ctx, uint8_t* base, uint32_t at) {
  g_across = 0;
  if (!camera::HeapPointer(at) || !camera::Wanted()) return;
  camera::Matrix view = camera::LoadMatrix(base, at + kView), projection = camera::LoadMatrix(base, at + kProjection);
  const bool stale = at == g_camera && std::memcmp(&view, &g_view, sizeof(view)) == 0;
  if (stale) view = g_own_view, projection = g_own_projection;
  camera::Frame frame;
  frame.game = camera::CameraOf(view, kSpace);
  frame.game.across = camera::LoadFloat(base, at + kAcross) / camera::kDegrees;
  frame.have_player = g_have_player && Clock::now() - g_player_at < std::chrono::milliseconds(300);
  frame.player = g_player;
  frame.ray = [&](const camera::Vec3& from, const camera::Vec3& to) {
    return camera::CastHavokRay(ctx, base, kSpace, from, to, &__imp__sub_828CE678, kCollectorClass, kFilter);
  };
  frame.held = superchargersrecomp::MagicMomentActive();
  camera::View mine;
  const bool turned = camera::Update(frame, mine);
  g_camera = at;
  g_own_view = view, g_own_projection = projection;
  g_view = turned ? camera::ViewOf(mine, kSpace) : view;
  g_projection = turned ? camera::Widened(projection, camera::ZoomBetween(frame.game.across, mine.across)) : projection;
  if (!turned && !stale) return;  // the game's own is there already
  camera::StoreMatrix(base, at + kView, g_view);
  camera::StoreMatrix(base, at + kProjection, g_projection);
  const camera::Matrix both = camera::Multiply(g_view, g_projection);
  camera::StoreMatrix(base, at + kBoth, both);
  camera::StoreMatrix(base, at + kInverse, camera::Inverse(both));
  if (turned) g_across = mine.across * camera::kDegrees;
}

float FreeCameraAngle(uint32_t at, float game) { return g_across > 0 && at == g_camera ? g_across : game; }

}  // namespace superchargersrecomp

REX_HOOK_RAW(sub_83567488) {
  const uint32_t player = ctx.r3.u32, state = ctx.r4.u32;
  __imp__sub_83567488(ctx, base);
  if (ctx.r3.u32 == 0 && player == 0 && state) camera::FilterPad(base + state + 4);
}
