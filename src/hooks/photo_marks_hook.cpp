// The photo mode's pictures without the symbols that float over characters and things: the speech bubbles, books, coins and
// exclamation marks over whom to talk to, the button to press at a chest or a jump pad, the arrows that point something out.
// (The same file with other addresses in Swap Force, SuperChargers and Imaginators.)
//
// They are no part of the display the photo mode puts away, but effects like any flame or glow, put into the level by an
// interaction (CInteractionData _alertPromptUI) or by a level's script. What tells them from the others is where they come
// from: the game keeps the effects that say something to the player in files of their own, vfx/ui/... and .../notify/...
// (found 2026-12-26 in the names of the disc's files).
//
// Every effect that runs is brought up to date once a frame by sub_82746C80 (igVfxSpawnedEffect: r3 the effect, r4 the
// igVfxManager; read to the end), also while the game's time stands still, as they have to follow the camera. It asks the
// effect's place whether it can be seen, and its own bit _isPriorityPaused (0x4000 of the word at +0x30, set
// when there are too many effects).
// If not, the effect stays as it is and nothing of it is drawn: what the game does with every effect that is far off or whose
// thing is hidden. So this hook sets that bit for the symbols, for this one call only, and takes it back right after. Nothing
// stays changed: the first frame after the mode has closed, in whatever way, draws them again.
//
// Which effects are symbols is looked up once, when the mode opens, in the igObjectStreamManager at [0x837E83D4]: its table
// of paths (+0x0C, igHashTable: values +0x0C, the keys' size +0x10, keys +0x14) has every loaded file by its path, and a file's
// igObjectDirectory has its objects (_objectList +0x14). The classes are those of the other two games, where
// this was tried on a picture of the game's memory (2026-12-26).
// Other threads may load something meanwhile, so every address is checked to be there before it is read.

#include "hooks/photo_marks_hook.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <string_view>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "portal_rex/photo_mode.h"

extern "C" void __imp__sub_82746C80(PPCContext& __restrict ctx, uint8_t* base);

namespace {

constexpr uint32_t kStreamManager = 0x837E83D4, kPaths = 0x0C;
constexpr uint32_t kValues = 0x0C, kKeysSize = 0x10, kKeys = 0x14;  // in the table
constexpr uint32_t kObjects = 0x14;                                 // in a directory
constexpr uint32_t kCount = 8, kData = 0x14;                        // in a list
constexpr uint32_t kDirectoryClass = 0x8231A1F8, kEffectClass = 0x82388938;  // the first word of their objects
constexpr uint32_t kSource = 8, kFlags = 0x30, kHidden = 0x4000;  // in a running effect
constexpr uint32_t kMostFiles = 0x10000, kMostObjects = 0x4000;  // more than that is no such table or list

// The effects that are symbols, in order; the count is 0 while the photo mode is closed.
std::array<uint32_t, 512> g_symbols;
std::atomic<uint32_t> g_count{0};

// Reads the game's memory where there is some, 0 elsewhere. Asking what is there is slow, so the answers are kept.
class Reader {
 public:
  Reader(rex::memory::Memory* memory, uint8_t* base) : memory_(memory), base_(base) {}

  uint32_t Word(uint32_t address) {
    return address % 4 == 0 && End(address, 4) ? rex::memory::load_and_swap<uint32_t>(base_ + address) : 0;
  }

  // In lower case, empty when it is none or longer than any path.
  std::string_view Text(uint32_t address) {
    const uint64_t end = End(address, 1);
    for (size_t length = 0; length < text_.size() && address + length < end; ++length) {
      const char c = char(base_[address + length]);
      if (!c) return {text_.data(), length};
      text_[length] = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    }
    return {};
  }

 private:
  struct Region {
    uint64_t from = 0, to = 0;
  };

  // Where the memory around `address` ends, 0 if `size` bytes aren't there.
  uint64_t End(uint32_t address, uint32_t size) {
    if (address < 0x40000000 || address >= 0xC0000000) return 0;
    for (const Region& r : regions_)
      if (address >= r.from && uint64_t(address) + size <= r.to) return r.to;
    rex::memory::BaseHeap* heap = memory_->LookupHeap(address);
    rex::memory::HeapAllocationInfo info{};
    if (!heap || !heap->QueryRegionInfo(address, &info) || !(info.state & rex::memory::kMemoryAllocationCommit) ||
        !(info.protect & rex::memory::kMemoryProtectRead)) {
      return 0;
    }
    const uint64_t to = uint64_t(address) - address % heap->page_size() + info.region_size;  // whole pages
    if (uint64_t(address) + size > to) return 0;
    for (Region& r : regions_) {
      if (r.to != to) continue;
      r.from = std::min<uint64_t>(r.from, address);
      return to;
    }
    regions_[next_++ % regions_.size()] = {address, to};
    return to;
  }

  rex::memory::Memory* memory_;
  uint8_t* base_;
  std::array<Region, 4> regions_{};
  uint32_t next_ = 0;
  std::array<char, 200> text_;
};

bool IsSymbolsFile(std::string_view path) {
  constexpr std::string_view kFolders[] = {"vfx:/", "disc:/vfx/"};
  for (const std::string_view folder : kFolders) {
    if (!path.starts_with(folder)) continue;
    path.remove_prefix(folder.size());
    // The rings under two players' feet are in there too: they lie on the ground and tell who is who, so they stay.
    if (path.starts_with("ui/")) return !path.starts_with("ui/playerring/");
    return path.find("/notify") != path.npos || path.find("objectivearrow") != path.npos;
  }
  return false;
}

bool IsSymbol(uint32_t source) {
  const uint32_t count = g_count.load(std::memory_order_acquire);
  return std::binary_search(g_symbols.begin(), g_symbols.begin() + count, source);
}

}  // namespace

namespace superchargersrecomp {

void BeginPhotoMarks(uint8_t* base) {
  g_count = 0;
  auto* kernel = rex::system::kernel_state();
  if (!kernel || !kernel->memory()) return;
  Reader read(kernel->memory(), base);
  const uint32_t manager = rex::memory::load_and_swap<uint32_t>(base + kStreamManager);
  const uint32_t table = manager ? read.Word(manager + kPaths) : 0;
  const uint32_t values = read.Word(table + kValues), keys = read.Word(table + kKeys);
  const uint32_t files = values && keys ? std::min(read.Word(table + kKeysSize) / 4, kMostFiles) : 0;
  uint32_t loaded = 0, count = 0;
  const auto add = [&](uint32_t directory) {
    if (read.Word(directory) != kDirectoryClass) return;
    const uint32_t objects = read.Word(directory + kObjects), data = read.Word(objects + kData);
    const uint32_t most = std::min(read.Word(objects + kCount), kMostObjects);
    for (uint32_t i = 0; i < most && count < g_symbols.size(); ++i) {
      const uint32_t object = read.Word(data + 4 * i);
      if (read.Word(object) == kEffectClass) g_symbols[count++] = object;
    }
  };
  for (uint32_t i = 0; i < files; ++i) {
    const uint32_t key = read.Word(keys + 4 * i);
    if (!key) continue;
    ++loaded;
    if (!IsSymbolsFile(read.Text(key))) continue;
    // Imaginators can have a file more than once: a list there.
    const uint32_t value = read.Word(values + 4 * i);
    if (read.Word(value) == kDirectoryClass) {
      add(value);
    } else {
      const uint32_t data = read.Word(value + kData), copies = std::min(read.Word(value + kCount), 16u);
      for (uint32_t k = 0; k < copies; ++k) add(read.Word(data + 4 * k));
    }
  }
  std::sort(g_symbols.begin(), g_symbols.begin() + count);
  g_count.store(count, std::memory_order_release);
  REXLOG_INFO("Photo mode: {} effects are symbols, of {} files", count, loaded);
}

void EndPhotoMarks() { g_count = 0; }

}  // namespace superchargersrecomp

REX_HOOK_RAW(sub_82746C80) {
  const uint32_t effect = ctx.r3.u32;
  if (g_count.load(std::memory_order_relaxed) == 0 || !skylanders::PhotoModeOpen() ||
      !IsSymbol(rex::memory::load_and_swap<uint32_t>(base + effect + kSource))) {
    return __imp__sub_82746C80(ctx, base);
  }
  const auto flags = [&] { return rex::memory::load_and_swap<uint32_t>(base + effect + kFlags); };
  const uint32_t was = flags() & kHidden;
  rex::memory::store_and_swap<uint32_t>(base + effect + kFlags, flags() | kHidden);
  __imp__sub_82746C80(ctx, base);
  if (!was) rex::memory::store_and_swap<uint32_t>(base + effect + kFlags, flags() & ~kHidden);
}
