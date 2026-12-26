// The photo camera stops at walls and the ground (skylanders-portal portal/photo_walls.h does the way, this file only answers
// what is between two places).
//
// The game's own question, read from the recompiled code (2026-12-26): sub_828CE678 sends the ray of a CHavokQuery through the
// physics world, [[0x83765050] + 28]: r3 the query, r4 what collects the hits, v1 from and v2 to, in metres (0.0254 for one of the
// game's units, the same axes). It is the function behind every ray of the game's, also the one its camera sends each frame
// (sub_83024138, from the camera's update photo_mode_hook.cpp sits on: the same place in the frame, the same thread).
//   - The game takes its queries from a pool and gives them back later. This one is built on the guest's stack instead, all 0 but
//     its _collisionFilterInfo (+148): sub_828CE678 only reads it, and nothing is left to give back.
//   - The filter word: the low 4 bits a layer, bits 4 to 15 what the ray is, bits 16 to 27 what it meets (EHavokCollisionFlags,
//     World = 0x100), 0x40000000 only that second half counts (sub_828947E0 makes it so), 0x80000000 not the bodies marked as not
//     to be collided with. sub_8339BE38 says yes or no with it: with World alone the ray meets the level and no
//     Skylander, enemy, loose or breakable thing. The game's camera asks for the same one.
//   - The collector for the nearest hit, 48 bytes with its functions at 0x820034B0, and the hit's 96 bytes are laid out as
//     sub_828D9BC8 does it.
//   - It only reads the world, takes no lock and no memory, and the game does the same for its camera at this very place.
// Not read: whether a surface's normal is turned to the ray when it is met from behind. So it is turned here, and the log says so
// the first time it was needed.

#include "hooks/photo_walls_hook.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>

#include "dev/where.h"

extern "C" void __imp__sub_828CE678(PPCContext& __restrict ctx, uint8_t* base);

namespace {

constexpr uint32_t kWorld = 0x83765050, kHavokWorld = 28, kBroadPhase = 248;
constexpr uint32_t kCollector = 0x820034B0;
constexpr uint32_t kQueryFilter = 148;
constexpr uint32_t kLevelOnly = 0xC1000000;
constexpr float kUnits = 70;       // the game's units for one of the photo camera's, as in photo_mode_hook.cpp
constexpr float kMetres = 0.0254f;  // of one of the game's units
constexpr float kAhead = 15;       // without a player the camera stays around the point this far in front of it
constexpr float kFarthest = 45;    // a player further from the game's camera isn't in the picture
constexpr float kClearance = 0.5f;
constexpr int kLogged = 12;        // surfaces named in the log after opening

using skylanders::portal::PhotoHit;
using skylanders::portal::PhotoVec;

float LoadFloat(uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<float>(base + address); }
void StoreFloat(uint8_t* base, uint32_t address, float v) { rex::memory::store_and_swap<float>(base + address, v); }
uint32_t Load32(uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<uint32_t>(base + address); }
void Store32(uint8_t* base, uint32_t address, uint32_t v) { rex::memory::store_and_swap<uint32_t>(base + address, v); }
bool GuestPointer(uint32_t v) { return v >= 0x40000000 && v < 0xC0000000; }

PhotoVec Minus(PhotoVec a, PhotoVec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float Dot(PhotoVec a, PhotoVec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(PhotoVec a) { return std::sqrt(Dot(a, a)); }

// The game's thread only.
PhotoVec g_middle;
bool g_player = false;  // the middle is player 1
bool g_started = false;
bool g_turned = false;  // a normal had to be turned to the ray, logged once
int g_log = 0;
uint32_t g_logged_object = 0;
PhotoVec g_logged_normal;

// Player 1's feet, from the place for problem reports ("<level> at x y z", the game's units). Not on something that moves: the
// place is relative to it then, and the text says so in brackets.
bool PlayerFeet(PhotoVec& feet) {
  if (!skylanders::dev::HasPlayer()) return false;
  const std::string text = skylanders::dev::PlaceText();
  const size_t at = text.rfind(" at ");
  if (at == std::string::npos || text.find('(', at) != std::string::npos) return false;
  const char* next = text.c_str() + at + 4;
  float place[3];
  for (float& v : place) {
    char* end = nullptr;
    v = std::strtof(next, &end);
    if (end == next) return false;
    next = end;
  }
  feet = {place[0] / kUnits, place[1] / kUnits, place[2] / kUnits};
  return true;
}

void StorePlace(uint8_t* base, uint32_t at, PhotoVec v) {
  constexpr float kScale = kUnits * kMetres;
  StoreFloat(base, at, v.x * kScale), StoreFloat(base, at + 4, v.y * kScale), StoreFloat(base, at + 8, v.z * kScale);
  StoreFloat(base, at + 12, 0);
}

// A vector register from the guest's memory, as lvx loads it: the first byte is the highest one.
void LoadVector(uint8_t* base, uint32_t at, PPCVRegister& v) {
  for (uint32_t i = 0; i < 16; ++i) v.u8[15 - i] = base[at + i];
}

// The nearest surface: its place as a part of the way, its normal, its body.
bool Nearest(PPCContext& ctx, uint8_t* base, PhotoVec from, PhotoVec to, float& part, PhotoVec& normal, uint32_t& object) {
  const uint32_t holder = Load32(base, kWorld);
  const uint32_t world = GuestPointer(holder) ? Load32(base, holder + kHavokWorld) : 0;
  if (!GuestPointer(world) || !GuestPointer(Load32(base, world + kBroadPhase))) return false;
  PPCContext call = ctx;
  const uint32_t sp = (ctx.r1.u32 - 0x240) & ~0xFu;
  Store32(base, sp, ctx.r1.u32);  // the back chain, as stwu leaves it
  const uint32_t start = sp + 0x60, end = start + 0x10, query = start + 0x20, collector = query + 0xF0, hit = collector + 0x30;
  std::memset(base + start, 0, 0x20 + 0xF0 + 0x30 + 0x60);
  StorePlace(base, start, from);
  StorePlace(base, end, to);
  Store32(base, query + kQueryFilter, kLevelOnly);
  Store32(base, collector, kCollector);
  for (uint32_t i = 0; i < 4; ++i) Store32(base, collector + 16 + 4 * i, 0x5F7FFFF0);  // a hit further than this is none yet
  Store32(base, collector + 32, hit);
  Store32(base, collector + 36, 1u << 16 | 2);  // room for one hit, the nearest
  StoreFloat(base, hit + 32, 3.4028235e38f);
  for (const uint32_t id : {40u, 64u}) {
    Store32(base, hit + id, 0x7FFFFFFF);
    Store32(base, hit + id + 4, 0xFFFF0000);
    Store32(base, hit + id + 8, 0xFFFFFFFF);
  }
  call.r1.u64 = sp;
  call.r3.u64 = query, call.r4.u64 = collector;
  LoadVector(base, start, call.v1);
  LoadVector(base, end, call.v2);
  __imp__sub_828CE678(call, base);
  ctx.fpscr.restoreGuestBits(ctx.fpscr.csr);
  if (!(Load32(base, collector + 40) >> 16)) return false;  // how many hits
  normal = {LoadFloat(base, hit + 16), LoadFloat(base, hit + 20), LoadFloat(base, hit + 24)};
  part = LoadFloat(base, hit + 32);
  object = Load32(base, hit + 64);
  return true;
}

bool Ray(PPCContext& ctx, uint8_t* base, PhotoVec from, PhotoVec to, PhotoHit& hit, uint32_t& object) {
  const PhotoVec way = Minus(to, from);
  if (!(Length(way) > 1e-4f)) return false;
  float part = 0;
  PhotoVec normal;
  if (!Nearest(ctx, base, from, to, part, normal, object) || !(part >= 0 && part <= 1)) return false;
  if (Dot(normal, way) > 0) {
    normal = {-normal.x, -normal.y, -normal.z};
    if (!g_turned) {
      g_turned = true;
      REXLOG_INFO("Photo mode: a surface was met from behind, its normal is turned to the camera");
    }
  }
  hit.point = {from.x + way.x * part, from.y + way.y * part, from.z + way.z * part};
  hit.normal = normal;
  return true;
}

// Kept to every surface: the corners of the picture's near plane stay in front of it, also zoomed out (90 degrees up and down).
float Clearance(float near_plane) {
  if (!(near_plane > 0 && near_plane < 10)) return kClearance;
  return std::clamp(near_plane * std::sqrt(2 + 16.0f / 9 * 16 / 9) * 1.15f, kClearance, 1.5f);
}

}  // namespace

namespace superchargersrecomp {

void BeginPhotoWalls(const skylanders::portal::PhotoPose& first) {
  g_middle = {first.eye.x + first.forward.x * kAhead, first.eye.y + first.forward.y * kAhead,
              first.eye.z + first.forward.z * kAhead};
  PhotoVec feet;
  g_player = PlayerFeet(feet) && Length(Minus(feet, first.eye)) < kFarthest;
  if (g_player) g_middle = feet;
  g_started = true;
}

PhotoSurroundings PhotoWallsNow(PPCContext& ctx, uint8_t* base, float near_plane) {
  PhotoSurroundings now;
  now.middle = g_middle;
  now.walls.clearance = Clearance(near_plane);
  // Behind a wall when the mode opens, the camera may go towards the player until it sees him. That needs his real place: a
  // point in front of the camera can lie in the ground.
  now.walls.two_sided = g_player;
  if (g_started) {
    g_started = false;
    g_turned = false;
    g_log = kLogged;
    g_logged_object = 0;
    REXLOG_INFO("Photo mode: the picture starts {:.3f} in front of the camera, which keeps {:.2f} to the level", near_plane,
                now.walls.clearance);
    REXLOG_INFO("Photo mode: it stays around ({:.2f}, {:.2f}, {:.2f}), {}", g_middle.x, g_middle.y, g_middle.z,
                g_player ? "player 1" : "no player found");
  }
  now.walls.ray = [&ctx, base](PhotoVec from, PhotoVec to, PhotoHit& hit) {
    uint32_t object = 0;
    if (!Ray(ctx, base, from, to, hit, object)) return false;
    if (g_log > 0 && (object != g_logged_object || Dot(g_logged_normal, hit.normal) < 0.9f)) {
      --g_log;
      g_logged_object = object;
      g_logged_normal = hit.normal;
      REXLOG_INFO("Photo mode: a surface at ({:.2f}, {:.2f}, {:.2f}), normal ({:.2f}, {:.2f}, {:.2f}), object {:08X}, seen from "
                  "({:.2f}, {:.2f}, {:.2f})",
                  hit.point.x, hit.point.y, hit.point.z, hit.normal.x, hit.normal.y, hit.normal.z, object, from.x, from.y, from.z);
    }
    return true;
  };
  return now;
}

}  // namespace superchargersrecomp
