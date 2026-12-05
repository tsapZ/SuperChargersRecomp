// A clear log line when one of the game's memory pools is full (Core of Light #187).
//
// The game's allocator sub_8245F4D0(pool, size, alignment) asks the pool (vtable +140) for the
// memory; when that gives 0 and the pool's byte +42 is set, it calls the out-of-memory handler at
// [0x837DF7EC] (sub_828BFDA0: on the console it clears the screen green forever once its renderer
// check passes, else it returns and the caller gets no memory). Here the game crashed in it, with
// nothing in the log that said why: Donkey Kong, Bowser and Barrel Blaster at once fill the VRAM
// pool (252 MB, already about 200 MB in use in the town with one Skylander and one vehicle).
//
// At 0x8245F6FC, the start of that failure path (r31 the pool, r29 the size asked), at the same path
// in sub_8245ECE0 / sub_8245F838 / sub_8245FA90, and in the realloc sub_8245FD00 right after its
// pool alloc when that gave 0 (OutOfMemoryOnNullHook; its failure path is also taken without an
// alloc; its size is the new block's whole size) (config/default.toml), this logs the pool's name
// and numbers once per pool: an error when the game's handler runs next, a warning
// when it doesn't (the caller gets no memory and may crash later). Only reads guest memory; the
// game goes on as before. No message box: it would block this guest thread while the allocator
// holds the pool's lock, hang scripted runs, and can't be closed from a controller (code review
// 2026-12-05); a message for players would come from a place that doesn't block.
//
// Found 2026-12-05 from a player's crash logs (the handler in the call chain) and a live pointer
// chase in a kit run from the handler's caller to the pool objects: name pointer +0x4C ("VRAM" at
// 0x8230C5A0, "Audio", "Default", ...), size +0x14, in use +0x38, limit +0x54; the VRAM pool
// itself sits in physical memory (0xBF67E2FC), its byte +42 is 1.

#include <cstdint>
#include <mutex>
#include <set>
#include <string>

#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>

namespace {

constexpr uint32_t kOutOfMemoryHandler = 0x837DF7EC;  // the handler's pointer, read by the failure path

uint8_t* GuestBase() {
  return rex::system::kernel_state()->memory()->virtual_membase();
}

uint32_t LoadWord(uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(GuestBase() + address);
}

// The pool's name, a short ASCII string in the game's image; "?" when it doesn't look like one.
std::string PoolName(uint32_t pool) {
  const uint32_t at = LoadWord(pool + 0x4C);
  if (at < 0x82000000u || at >= 0x84000000u) return "?";
  std::string name;
  for (uint32_t i = 0; i < 24; ++i) {
    const char c = static_cast<char>(GuestBase()[at + i]);
    if (c == 0) break;
    if (c < 0x20 || c > 0x7E) return "?";
    name += c;
  }
  return name.empty() ? "?" : name;
}

double Megabytes(uint32_t bytes) {
  return bytes / (1024.0 * 1024.0);
}

std::mutex g_mutex;
std::set<uint32_t> g_reported;  // pools already logged

}  // namespace

void OutOfMemoryHook(PPCRegister& size, PPCRegister& pool) {
  const uint32_t p = pool.u32;
  if (p == 0) return;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_reported.insert(p).second) return;
  }
  // No address range for the pool: the VRAM pool lives in physical memory (a first check for 0x40000000-0xA0000000
  // would have skipped exactly it). The code after 0x8245F6FC reads byte +42 of r31 itself.
  const bool handler = GuestBase()[p + 42] != 0 && LoadWord(kOutOfMemoryHandler) != 0;
  const std::string name = PoolName(p);
  const uint32_t pool_size = LoadWord(p + 0x14), used = LoadWord(p + 0x38), limit = LoadWord(p + 0x54);
  if (handler) {
    REXLOG_ERROR(
        "Out of memory: the game's {} pool is full ({:.1f} MB in use, size {:.1f} MB, limit {:.1f} MB; a block of "
        "{:.2f} MB asked). The game's out-of-memory handler runs next; the game may stop or crash (Core of Light #187).",
        name, Megabytes(used), Megabytes(pool_size), Megabytes(limit), Megabytes(size.u32));
  } else {
    REXLOG_WARN(
        "Out of memory: the game's {} pool has no room for {:.2f} MB ({:.1f} MB in use, size {:.1f} MB); the caller "
        "gets no memory (Core of Light #187).",
        name, Megabytes(size.u32), Megabytes(used), Megabytes(pool_size));
  }
}

// sub_8245FD00 (the realloc): after its pool alloc, every call passes here; only a 0 result is a full pool.
void OutOfMemoryOnNullHook(PPCRegister& result, PPCRegister& size, PPCRegister& pool) {
  if (result.u32 != 0) return;
  OutOfMemoryHook(size, pool);
}
