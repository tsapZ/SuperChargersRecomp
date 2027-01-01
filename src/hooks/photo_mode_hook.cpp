// The photo mode: the game stands still without its display, and the camera flies (skylanders-portal portal_rex/photo_mode.h
// has the menu, the controls and the pictures; the same file with other addresses in SuperChargers and Imaginators).
//
// All of it is the game's own, found in the recompiled code and its class lists (2026-12-24/25):
//   - Its clock, the CClock at [0x83742928], is set once at the start of every frame by sub_828A6288: the game's time of the frame
//     (+0x20) and the ticks so far (+0x1C). The pause menu's byte _gamePaused (+0x24) can't be used, as the game's main loop
//     (sub_82A0F628) clears it every frame (sub_82895888) as long as no pause of its own is on; the mode doesn't open while it is
//     set. And the clock gives no frame less than 0.001 s: flames and floating books crept on (measured in a laptop run,
//     2026-12-25). So while the mode is open the frame's time is a millionth of a second (not 0, in case something divides by
//     it) and the ticks stay where they are, set right after the clock's own update.
//   - sub_82E64368 and sub_82E64998 put the display away and bring it back, for cutscenes: the screen object at [0x8376BD04] keeps a stack
//     of who hid it (its count at [+68]+8, a lock at +52); one call of the one for each of the other.
//   - Animations, flames and the like go by the other time in it, the system's, which runs on in a pause. Its _frameStep
//     (+0x30, the developers' stepping from frame to frame) is taken as every frame's time instead of the real one when it
//     isn't 0: a millionth of a second here. Only then _lastTime (+8) isn't kept, so it is set to now (sub_82450258) at the end;
//     else the first frame would be as long as the mode was open.
//   - Objects that may move in a pause take that time themselves in sub_8305D448, but never less than 0.001 s: flames and floating
//     books crept on and the fires went out after half a minute (laptop run, 2026-12-25). While the mode is open they get 0, as
//     that function gives every other object in a pause (PhotoModeObjectTimeHook).
//   - The camera, CCameraSystemInstance, is brought up to date once a frame by sub_82E10C98: it moves _cameraModel (+0x40:
//     place, turn, +0x74 the picture's horizontal angle in radians) and builds from it _viewMatrix, _projectionMatrix,
//     their product and its inverse (+0x120 and on). The renderer's set-up sub_82B0BC00 takes the view matrix and the angle
//     from there every frame. While the mode is open that update is left out, so the game's camera stays where it was,
//     and the four matrices are the photo camera's, built with the game's own functions. The first update afterwards
//     makes them all new.

#include "hooks/free_camera_hook.h"
#include "hooks/photo_marks_hook.h"
#include "hooks/photo_mode_hook.h"
#include "hooks/photo_walls_hook.h"

#include <cstdint>
#include <cstring>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>

#include "dev/where.h"
#include "portal/photo_view.h"
#include "portal_rex/photo_mode.h"

extern "C" void __imp__sub_828A6288(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82E10C98(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82E64368(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82E64998(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82450258(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8250E610(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8250BDF8(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_8250F018(PPCContext& __restrict ctx, uint8_t* base);

namespace {

constexpr uint32_t kClock = 0x83742928, kLastTime = 8, kGameTicks = 0x1C, kGameFrameTime = 0x20, kGamePaused = 0x24, kFrameStep = 0x30;
constexpr float kStill = 1e-6f;  // the game takes less than 5e-7 for "not stepping"
constexpr uint32_t kScreen = 0x8376BD04, kHiders = 68, kScreenLock = 52;
constexpr uint32_t kInitialized = 0x114;
constexpr uint32_t kModel = 0x40, kAngle = kModel + 0x34;
constexpr uint32_t kView = 0x120, kProjection = 0x160, kViewProjection = 0x1A0, kInverse = 0x1E0, kAspect = 0x250;
constexpr uint32_t kNear = kModel + 0x94, kFar = kModel + 0x98;
constexpr float kUnits = 70;  // the game's units for one of the photo camera's (a Skylander is about 150 high)

uint32_t Load32(uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<uint32_t>(base + address); }
void Store32(uint8_t* base, uint32_t address, uint32_t v) { rex::memory::store_and_swap<uint32_t>(base + address, v); }
float LoadFloat(uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<float>(base + address); }
void StoreFloat(uint8_t* base, uint32_t address, float v) { rex::memory::store_and_swap<float>(base + address, v); }
bool GuestPointer(uint32_t v) { return v >= 0x40000000 && v < 0xC0000000; }

// The game's thread only.
bool g_active = false;      // the mode is on: time stopped, display away
uint32_t g_screen = 0;      // whose display we put away
uint32_t g_camera = 0;      // the camera it moves: the first one brought up to date after it opened
uint32_t g_model[4] = {};   // that camera's place and angle, as the game had them
uint32_t g_ours[4] = {};    // and as we wrote them last
uint32_t g_left = 0;        // the mode is off, but this camera still has ours: it gets its own back at its next update
skylanders::portal::PhotoPose g_first;

// A function of the game's in the middle of its frame: the registers are back afterwards.
template <typename Fill>
void Call(PPCContext& ctx, uint8_t* base, void (*function)(PPCContext& __restrict, uint8_t*), Fill fill) {
  const PPCContext saved = ctx;
  const uint32_t sp = (saved.r1.u32 - 0x100) & ~0xFu;
  Store32(base, sp, saved.r1.u32);  // the back chain, as stwu leaves it
  ctx.r1.u64 = sp;
  fill(ctx);
  function(ctx, base);
  ctx = saved;
  ctx.fpscr.restoreGuestBits(saved.fpscr.csr);
}

void SetStill(PPCContext& ctx, uint8_t* base, bool still) {
  const uint32_t clock = Load32(base, kClock);
  if (!GuestPointer(clock)) return;
  StoreFloat(base, clock + kFrameStep, still ? kStill : 0.0f);
  if (!still) Call(ctx, base, __imp__sub_82450258, [&](PPCContext& c) { c.r3.u64 = clock + kLastTime; });
}

void LoadModel(uint8_t* base, uint32_t camera, uint32_t (&out)[4]) {
  for (uint32_t i = 0; i < 3; ++i) out[i] = Load32(base, camera + kModel + 4 * i);
  out[3] = Load32(base, camera + kAngle);
}

// The game's own camera to start from. False if it can't be read.
bool Begin(PPCContext& ctx, uint8_t* base, uint32_t camera) {
  float view[16];
  for (uint32_t i = 0; i < 16; ++i) view[i] = LoadFloat(base, camera + kView + 4 * i);
  const float angle = LoadFloat(base, camera + kAngle), aspect = LoadFloat(base, camera + kAspect);
  if (!skylanders::portal::PoseOfView(view, kUnits, g_first) || !(angle > 0.02f && angle < 3.1f) || !(aspect > 0.2f && aspect < 10)) {
    skylanders::EndPhotoMode("the camera can't be read");
    return false;
  }
  g_first.fov = skylanders::portal::VerticalFov(superchargersrecomp::FreeCameraAngle(camera, angle), aspect);
  g_camera = camera;
  LoadModel(base, camera, g_model);
  SetStill(ctx, base, true);
  Call(ctx, base, __imp__sub_82E64368, [](PPCContext&) {});
  g_screen = Load32(base, kScreen);
  g_active = true;
  REXLOG_INFO("Photo mode: the game's time stands still, camera {:08X} at {} {} {}, {} degrees", camera, g_first.eye.x * kUnits,
              g_first.eye.y * kUnits, g_first.eye.z * kUnits, g_first.fov);
  superchargersrecomp::BeginPhotoWalls(g_first);
  superchargersrecomp::BeginPhotoMarks(base);
  return true;
}

// The camera itself is left to GiveBack: with another level it may be gone by now.
void End(PPCContext& ctx, uint8_t* base) {
  // Another level may have made its display anew: that one we never put away.
  if (GuestPointer(g_screen) && Load32(base, kScreen) == g_screen) Call(ctx, base, __imp__sub_82E64998, [](PPCContext&) {});
  SetStill(ctx, base, false);
  g_active = false;
  g_left = g_camera;
  g_camera = 0;
  superchargersrecomp::EndPhotoMarks();
  REXLOG_INFO("Photo mode: the game's time goes on");
}

// `camera` is being updated, so it is there. Only what is still ours goes back: a new camera in the old one's memory keeps
// its own.
void GiveBack(uint8_t* base, uint32_t camera) {
  if (!g_left || camera != g_left) return;
  g_left = 0;
  uint32_t now[4];
  LoadModel(base, camera, now);
  if (std::memcmp(now, g_ours, sizeof(now)) != 0) return;
  for (uint32_t i = 0; i < 3; ++i) Store32(base, camera + kModel + 4 * i, g_model[i]);
  Store32(base, camera + kAngle, g_model[3]);
}

void Frame(PPCContext& ctx, uint8_t* base) {
  using namespace skylanders::portal;
  const auto around = superchargersrecomp::PhotoWallsNow(ctx, base, LoadFloat(base, g_camera + kNear) / kUnits);
  const PhotoPose pose = skylanders::PhotoCameraFrame(g_first, around.middle, around.walls);
  float view[16];
  ViewOfPose(pose, kUnits, view);
  for (uint32_t i = 0; i < 16; ++i) StoreFloat(base, g_camera + kView + 4 * i, view[i]);
  const float aspect = LoadFloat(base, g_camera + kAspect), angle = HorizontalFov(pose.fov, aspect);
  StoreFloat(base, g_camera + kModel, pose.eye.x * kUnits);
  StoreFloat(base, g_camera + kModel + 4, pose.eye.y * kUnits);
  StoreFloat(base, g_camera + kModel + 8, pose.eye.z * kUnits);
  StoreFloat(base, g_camera + kAngle, angle);
  LoadModel(base, g_camera, g_ours);
  // As the end of sub_82E10C98 does it.
  Call(ctx, base, __imp__sub_8250E610, [&](PPCContext& c) {
    c.r3.u64 = g_camera + kProjection;
    c.f1.f64 = angle, c.f2.f64 = -1.0, c.f3.f64 = aspect;
    c.f4.f64 = LoadFloat(base, g_camera + kNear), c.f5.f64 = LoadFloat(base, g_camera + kFar);
  });
  Call(ctx, base, __imp__sub_8250BDF8, [&](PPCContext& c) {
    c.r3.u64 = g_camera + kViewProjection, c.r4.u64 = g_camera + kView, c.r5.u64 = g_camera + kProjection;
  });
  Call(ctx, base, __imp__sub_8250F018, [&](PPCContext& c) {
    c.r3.u64 = g_camera + kInverse, c.r4.u64 = g_camera + kViewProjection;
  });
}

}  // namespace

namespace superchargersrecomp {

bool PhotoModeCanOpen() {
  auto* kernel = rex::system::kernel_state();
  if (!kernel || !kernel->memory() || !skylanders::dev::HasPlayer()) return false;
  uint8_t* base = kernel->memory()->virtual_membase();
  const uint32_t clock = Load32(base, kClock), screen = Load32(base, kScreen);
  if (!GuestPointer(clock) || base[clock + kGamePaused] || !GuestPointer(screen)) return false;
  const uint32_t hiders = Load32(base, screen + kHiders);
  return Load32(base, screen + kScreenLock) == 0 && GuestPointer(hiders) && Load32(base, hiders + 8) == 0;
}

}  // namespace superchargersrecomp

// The clock's update: r3 = the CClock. The game's time of this frame and its ticks are the last things it sets.
// And the first to see that the mode has closed: the camera's hook below may not come any more (a load began).
REX_HOOK_RAW(sub_828A6288) {
  const uint32_t clock = ctx.r3.u32;
  const bool ours = clock == Load32(base, kClock);
  if (ours && g_active && !skylanders::PhotoModeOpen()) End(ctx, base);
  const bool still = ours && g_active;
  const uint32_t ticks = still ? Load32(base, clock + kGameTicks) : 0;
  __imp__sub_828A6288(ctx, base);
  if (!still) return;
  Store32(base, clock + kGameTicks, ticks);
  StoreFloat(base, clock + kGameFrameTime, kStill);
}

// The camera's frame: r3 = the CCameraSystemInstance, f1 = the frame's time.
REX_HOOK_RAW(sub_82E10C98) {
  const uint32_t camera = ctx.r3.u32;
  const bool open = skylanders::PhotoModeOpen();
  if (g_active && !open) End(ctx, base);
  if (GuestPointer(camera)) GiveBack(base, camera);
  if (open && GuestPointer(camera) && base[camera + kInitialized] && (g_active || Begin(ctx, base, camera))) {
    // Every other camera (a second player's half of the screen) just stays as it is.
    if (camera == g_camera) Frame(ctx, base);
    return;
  }
  __imp__sub_82E10C98(ctx, base);
  superchargersrecomp::TurnFreeCamera(ctx, base, camera);
}

// 0x8305D808 in sub_8305D448: f12 is the time an object that may move in a pause gets for this frame.
void PhotoModeObjectTimeHook(PPCRegister& f12) {
  if (g_active) f12.f64 = 0;
}
