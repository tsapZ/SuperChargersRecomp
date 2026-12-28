// A question mark in the Soul Gems while they bring random Skylanders (skylanders-portal's run_gem_random), and the
// message after buying one shows the one who joins. Built like SwapForceRecomp's, the engine is the same.
//
// The picture. A gem shows "ColorMap,textures@!ui!Collections!ToyInventoryIcons!2015Characters!<Name>`tga,111", a round
// 128 x 128 DXT5 portrait with six levels, see-through at the corners, upside down (CollectibleTrackerIcons.pak, all 20
// read 2026-12-24; the menus have 88 x 88 copies of their own). Every texture the game loads is an igImage2 (vtable
// 823494F8): its name at +8 ("Nitro"), the size at +0x34 and +0x36, the levels at +0x3A, its GPU texture's handle at +0x54,
// -1 until the first draw makes it, which sub_82681C78 does (r4 the visual context, r5 the igImage2; its only caller is
// sub_82681E90). sub_825FD098 (r3 the context, r4 the handle; a leaf that only walks the pool's blocks) gives the texture's
// record: a D3D texture object at +8, whose fetch constant is at record +0x24, where SetTexture (sub_828774C8, called by
// sub_82606398 with record +8) reads the six words at every draw. Those words are all that changes (skylanders-portal
// gem_mark.h).
//
// Pictures of the levels' own files don't wait for a draw: while the file is loaded, sub_82670758 (r3 the graphics device,
// one of its virtual functions, r5 the igImage2; through sub_82673200) makes the texture and returns its
// record, kept by the image's _graphicsHelper (+0x30, an igGraphicsTextureHelper), and the handle at +0x54 stays -1 (memory of
// Imaginators' level_501, 2026-12-25). That record has the D3D texture object at +4, the fetch constant at +0x20.
//
// The question mark is the game's own, "textures@!Particles!textures!VVtextures!misc!QuestionMark`tif,111" of Quest1.pak
// (256 x 256, blue, see-through around), on a plate of the portraits' brown. Read from the player's disc folder the first
// time random Soul Gems are on, on a thread of its own.
//
// The message. CGuiBehaviorMajorCollectible fills its texts in sub_830C1518 (r3 the behaviour, r4 the message, whose data
// at +0x14 holds the collectible's tracker at +0x64; its only caller is sub_830CD170, the class's own handler). For a
// CSoulGemCollectibleTracker (vtable 820334B8, type 10 at +8) it takes from the tracker: +0x9C the toy's data (the title),
// +0x80 and +0x84 the ability's names, +0x78 and +0x7C the ability's pictures. While random Soul Gems are on, those five
// are the joining Skylander's own tracker's for the time of that call and the found one's again right after it, so the
// game writes the whole message for the one who joins, in its own language, and nothing else changes: the gem that is
// collected, saved and shown again later is the found one. (A copied pointer lives on: the other tracker stays loaded as
// long as the game runs, and the game counts its own references when it copies one.)
//
// The preview after a buy. When the message has gone, the behaviour's handler sub_830CC320 asks "Would you like to preview
// <toy>?" for a Soul Gem whose tracker names a film (_movieName, +0xA0) and closes the page for one without. After buying a
// random gem at the Academy's stand that question named the gem's own Skylander, who doesn't join (seen in a run, 2026-12-28).
// The stand's answer sub_8303F358 marks what it sold in the tracker itself (_openedFromShop, +0x48), so for such a gem
// RandomGemPreviewHook (config/default.toml) takes the way of a gem without a film. The answer "No" (sub_830C7C98) closes the
// page with the same call, so nothing is left open. A gem found in a level still asks.
//
// The trackers: CMetaGameFramework at 0x83765F10, +0x20 its CCollectibleTrackerSystem, +0x0C a list per type (12 bytes:
// count, room, the items' pointers), type 10 the 153 Soul Gems (seen in a running game 2026-11-18, the developer kit's docs),
// this game's at 81 to 100 (where_hook.cpp SoulGemAt), the older games' around them. Whose an older one is says its toy's
// data (CToyData: the toy id at +8). Every step is checked, and with any doubt the game's own message stays.
//
// From the code and the disc's files, not seen in a running game yet: the message part, and that the images keep their
// files' names. The Academy's shop shows a gem's name and power before it is bought: shop_box_hook.cpp.

#include "hooks/gem_mark_hook.h"

#include <array>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>

#include "alchemy/iga_archive.h"
#include "alchemy/igz_file.h"
#include "hooks/where_hook.h"
#include "portal/figure_catalog.h"
#include "portal/figure_info.h"
#include "portal/gem_picture.h"
#include "portal/run_logic.h"
#include "portal_rex/gem_mark.h"
#include "portal_rex/portal_menu.h"
#include "portal_rex/run_rules.h"
#include "xex/title_update.h"

extern "C" void __imp__sub_82681C78(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_82670758(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void __imp__sub_830C1518(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_825FD098(PPCContext& __restrict ctx, uint8_t* base);

namespace {

// The gems' textures by their images' names (seen in the running game without the underscore their files have in front).
constexpr std::string_view kGems[] = {
    "AirLock", "DarkDriver", "DonkeyKong", "Bowser", "DriverEruptor", "DriverGillGrunt", "DriverJetVac",
    "DriverPopFizz", "DriverRollerBrawl", "DriverStealthElf", "DriverTerrafin", "DriverTriggerHappy", "Inkwell",
    "Koala", "LifeBug", "LightBulb", "LightDriver", "Nitro", "Peacock", "SoulJam"};
constexpr uint32_t kSide = 128;
constexpr uint32_t kLevels = 6;

constexpr uint32_t kImageName = 0x08;   // in an igImage2
constexpr uint32_t kImageWidth = 0x34;  // 16 bits each
constexpr uint32_t kImageHeight = 0x36;
constexpr uint32_t kImageLevels = 0x3A;
constexpr uint32_t kImageHandle = 0x54;
constexpr uint32_t kRecordFetch = 0x24;  // the fetch constant in a texture's record

constexpr char kMarkArchive[] = "Quest1.pak";
constexpr std::string_view kMarkName = "misc!QuestionMark`tif,111.igz";
constexpr std::array<uint8_t, 3> kPlate = {96, 86, 50};

constexpr uint32_t kGemTracker = 0x820334B8;  // vtable
constexpr uint32_t kGemType = 10;
constexpr uint32_t kFramework = 0x83765F10;   // the pointer to the CMetaGameFramework
constexpr uint32_t kMessageTracker = 0x64;    // in the message's data
constexpr uint32_t kUnresolved = 0x03000000;  // a handle that has no object at +0x14 (yet)

// The tracker's fields: its type, whether a shop stand sold it, its toy's data, and all the message shows. The title update's exe has them 8 bytes
// further on (sub_830C1518 beside the update's 831197C0, 2026-12-24: the same 1046 lines but for these offsets), and the
// address map moves addresses only, so they are picked per build as in magic_moment_watch.cpp.
struct TrackerFields {
  uint32_t type;
  uint32_t from_shop;
  uint32_t toy;
  std::array<uint32_t, 5> shown;
};
const TrackerFields& Fields() {
  static const TrackerFields fields = skylanders::xex::OwnTitleUpdate(SKYLANDERS_XEX_SHA256).empty()
                                          ? TrackerFields{0x08, 0x48, 0x9C, {0x78, 0x7C, 0x80, 0x84, 0x9C}}
                                          : TrackerFields{0x08, 0x50, 0xA4, {0x80, 0x84, 0x88, 0x8C, 0xA4}};
  return fields;
}

std::filesystem::path g_rom;

uint32_t Word(const uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<uint32_t>(base + address); }
void PutWord(uint8_t* base, uint32_t address, uint32_t value) {
  rex::memory::store_and_swap<uint32_t>(base + address, value);
}
bool GuestPointer(uint32_t v) { return v >= 0x40000000 && v < 0xC0000000 && !(v & 3); }

void LoadQuestionMark(const std::filesystem::path& rom) {
  namespace alchemy = skylanders::alchemy;
  const auto archive = alchemy::IgaArchive::Open(rom / "archives" / kMarkArchive);
  for (size_t i = 0; archive && i < archive->size(); ++i) {
    if (!std::string_view(archive->name(i)).ends_with(kMarkName)) continue;
    auto data = archive->Read(i);
    const auto file = data ? alchemy::IgzFile::Parse(std::move(*data)) : std::nullopt;
    auto rgba = file ? file->DecodeFirstImage() : std::nullopt;
    if (!rgba) break;
    skylanders::portal::FlipRows(rgba->pixels, rgba->width);  // stored upside down, as all of them
    REXLOG_INFO("Soul Gem mark: the game's question mark, {} x {}", rgba->width, rgba->height);
    skylanders::SetGemQuestionMark(int(kSide), int(kSide),
                                   skylanders::portal::PlatePicture(rgba->pixels, rgba->width, rgba->height, int(kSide),
                                                                    0.72f, kPlate));
    return;
  }
  REXLOG_WARN("Soul Gem mark: no question mark in {}, the gems keep their portraits", kMarkArchive);
}

// The game's list of the trackers of a type.
struct Trackers {
  uint32_t count = 0;
  uint32_t items = 0;  // the address of their pointers, 0: not there as expected
};
Trackers TrackersOf(const uint8_t* base, uint32_t type) {
  uint32_t at = Word(base, kFramework);
  for (const uint32_t field : {0x20u, 0x0Cu}) {
    if (!GuestPointer(at)) return {};
    at = Word(base, at + field);
  }
  if (!GuestPointer(at) || type >= 64) return {};
  const Trackers out{Word(base, at + 12 * type), Word(base, at + 12 * type + 8)};
  return out.count > 0 && out.count <= 512 && GuestPointer(out.items) ? out : Trackers{};
}

// The Skylander of a tracker by its toy's data, "" when that isn't loaded.
std::string ToyOf(const uint8_t* base, uint32_t tracker) {
  const uint32_t handle = Word(base, tracker + Fields().toy);
  if (!GuestPointer(handle) || (Word(base, handle) & kUnresolved)) return {};
  const uint32_t toy = Word(base, handle + 0x14);
  const uint32_t id = GuestPointer(toy) ? Word(base, toy + 8) : 0;
  if (id > 0xFFFF) return {};
  const auto* sky = skylanders::portal::FindSkylander(uint16_t(id), 0);
  return sky ? std::string(skylanders::portal::CharacterName(*sky)) : std::string();
}

// This game's own gems first: somebody who came back has an older one too.
uint32_t TrackerNamed(const uint8_t* base, const Trackers& all, const std::string& key) {
  for (const bool own : {true, false}) {
    for (uint32_t i = 0; i < all.count; ++i) {
      const std::string name = superchargersrecomp::SoulGemAt(i);
      if (name.empty() == own) continue;
      const uint32_t tracker = Word(base, all.items + 4 * i);
      if (!GuestPointer(tracker) || Word(base, tracker) != kGemTracker) continue;
      const std::string toy = ToyOf(base, tracker);
      if (!toy.empty() && skylanders::portal::run::NameKey(own ? name : toy) == key) return tracker;
    }
  }
  return 0;
}

// Who joins from the gem of `found` in place of its own Skylander, "" when that one does or nobody. `gem`: whose gem it is.
std::string OtherJoiner(const uint8_t* base, const Trackers& all, uint32_t found, std::string& gem) {
  uint32_t place = 0;
  while (place < all.count && Word(base, all.items + 4 * place) != found) ++place;
  gem = superchargersrecomp::SoulGemAt(place);
  if (gem.empty()) return {};
  std::string joins = skylanders::GemJoiner(gem);
  return skylanders::portal::run::NameKey(joins) == skylanders::portal::run::NameKey(gem) ? std::string() : joins;
}

// The tracker of the one who joins from the gem of `found`, 0 to leave the texts as they are. `where`: which texts.
uint32_t JoinerTracker(const uint8_t* base, uint32_t found, const char* where, std::string& joins) {
  const Trackers all = TrackersOf(base, Word(base, found + Fields().type));
  if (!all.items) {
    REXLOG_WARN("Soul Gem mark: the game's list of Soul Gems isn't as expected, its {} stays", where);
    return 0;
  }
  std::string gem;
  joins = OtherJoiner(base, all, found, gem);
  const std::string key = skylanders::portal::run::NameKey(joins);
  if (key.empty()) return 0;
  if (const uint32_t tracker = TrackerNamed(base, all, key)) {
    REXLOG_INFO("Soul Gem mark: the {} for {}'s gem shows {}", where, gem, joins);
    return tracker;
  }
  REXLOG_WARN("Soul Gem mark: no Soul Gem of {} loaded, the {} for {}'s gem stays", joins, where, gem);
  return 0;
}

}  // namespace

namespace superchargersrecomp {

void InstallGemMark(const std::filesystem::path& rom_dir) { g_rom = rom_dir; }

uint32_t GemTrackerOf(const uint8_t* base, std::string_view skylander) {
  const Trackers all = TrackersOf(base, kGemType);
  return all.items ? TrackerNamed(base, all, skylanders::portal::run::NameKey(skylander)) : 0;
}

uint32_t GemJoinerTracker(const uint8_t* base, uint32_t gem) {
  if (!skylanders::run::GemsAreRandom() || !GuestPointer(gem) || Word(base, gem) != kGemTracker) return 0;
  std::string joins;
  return JoinerTracker(base, gem, "shop's window", joins);
}

void GemMarkFrame(uint8_t* base) {
  static bool loading = false;
  const bool random = skylanders::run::GemsAreRandom();
  if (random && !loading && !g_rom.empty()) {
    loading = true;
    std::thread(LoadQuestionMark, g_rom).detach();
  }
  skylanders::GemMarkFrame(base);
  // Asked all the time while the switch is on, so the answer is there when a gem is taken.
  if (random) skylanders::GemJoiner({});
}

}  // namespace superchargersrecomp

namespace {

// The gem portrait's name an igImage2 has, empty for every other picture.
std::string_view GemPortrait(const uint8_t* base, uint32_t image) {
  const auto half = [&](uint32_t field) { return rex::memory::load_and_swap<uint16_t>(base + image + field); };
  if (half(kImageWidth) != kSide || half(kImageHeight) != kSide || half(kImageLevels) != kLevels) return {};
  const uint32_t text = Word(base, image + kImageName) & ~1u;  // the lowest bit may be a tag
  if (text < 0x40000000 || text >= 0xC0000000) return {};
  const char* chars = reinterpret_cast<const char*>(base + text);
  std::string_view name(chars, strnlen(chars, 64));
  if (name.starts_with('_')) name.remove_prefix(1);
  for (const std::string_view portrait : kGems) {
    if (name == portrait) return name;
  }
  return {};
}

}  // namespace

// The game makes the GPU texture of a picture while its file is loaded.
REX_HOOK_RAW(sub_82670758) {
  const uint32_t image = ctx.r5.u32;
  __imp__sub_82670758(ctx, base);
  const uint32_t record = ctx.r3.u32;
  if (!record || image < 0x40000000 || image >= 0xC0000000) return;
  const std::string_view name = GemPortrait(base, image);
  if (!name.empty()) skylanders::GemTextureMade(base, record + 0x20, kSide, kSide, std::string(name));
}

// The same at its first draw, for the pictures that wait for it.
REX_HOOK_RAW(sub_82681C78) {
  const uint32_t context = ctx.r4.u32, image = ctx.r5.u32;
  const bool made_before = Word(base, image + kImageHandle) != 0xFFFFFFFF;
  __imp__sub_82681C78(ctx, base);
  const uint32_t handle = Word(base, image + kImageHandle);
  if (made_before || handle == 0xFFFFFFFF) return;
  const std::string_view name = GemPortrait(base, image);
  if (name.empty()) return;
  PPCContext call = ctx;  // its own registers: the game's code goes on with what sub_82681C78 left
  call.r3.u64 = context;
  call.r4.u64 = handle;
  sub_825FD098(call, base);
  if (const uint32_t record = call.r3.u32) {
    skylanders::GemTextureMade(base, record + kRecordFetch, kSide, kSide, std::string(name));
  }
}

// Before the game asks for the preview of the Soul Gem whose tracker is in r30; true leaves the question out.
bool RandomGemPreviewHook(PPCRegister& r30) {
  if (!skylanders::run::GemsAreRandom() || !GuestPointer(r30.u32)) return false;
  const uint8_t* base = rex::system::kernel_state()->memory()->virtual_membase();
  if (Word(base, r30.u32) != kGemTracker || !base[r30.u32 + Fields().from_shop]) return false;
  const Trackers all = TrackersOf(base, kGemType);
  std::string gem;
  const std::string joins = all.items ? OtherJoiner(base, all, r30.u32, gem) : std::string();
  if (joins.empty()) return false;
  REXLOG_INFO("Soul Gem mark: no preview question for {}'s bought gem, {} joined", gem, joins);
  return true;
}

// The game fills the message for a collectible.
REX_HOOK_RAW(sub_830C1518) {
  uint32_t found = 0, joiner = 0;
  if (skylanders::run::GemsAreRandom()) {
    const uint32_t data = GuestPointer(ctx.r4.u32) ? Word(base, ctx.r4.u32 + 0x14) : 0;
    found = GuestPointer(data) ? Word(base, data + kMessageTracker) : 0;
    std::string joins;
    if (GuestPointer(found) && Word(base, found) == kGemTracker) joiner = JoinerTracker(base, found, "message", joins);
    if (joiner) skylanders::GemBoxNames(joins);  // the menu's own line would only cover it
  }
  if (!joiner) {
    __imp__sub_830C1518(ctx, base);
    return;
  }
  const auto& shown = Fields().shown;
  std::array<uint32_t, 5> own;
  for (size_t i = 0; i < shown.size(); ++i) {
    own[i] = Word(base, found + shown[i]);
    PutWord(base, found + shown[i], Word(base, joiner + shown[i]));
  }
  __imp__sub_830C1518(ctx, base);
  for (size_t i = 0; i < shown.size(); ++i) PutWord(base, found + shown[i], own[i]);
}
