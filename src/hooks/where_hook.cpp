// Where the player is, for problem reports (skylanders-portal dev/where.h).
//
// The level: the level archive the game opened last (rom\archives: Academy, the hub; Intro1,
// Nat1-3, Sky1-3, Quest1-3, Dark1, Mag1, Final1-2; the adventure packs APA1-4, APL1-4, APS1-4; their
// sound banks, cutscenes and figure parts are other archives).
//
// The player: CPlayerJumpComponent's stuck-falling check, sub_82F949B8, runs once a frame for every
// player (from the component's update sub_82F96310; stuck_falling_hook.cpp has a midasm hook inside
// it). The component's +16 is its entity, and the entity's +16, +20, +24 its position as the game
// reads it (sub_825E6080), relative to the entity's parent at +8 when it has one (in a vehicle: the
// vehicle). Found 2026-10-29; the first player checked of those seen in the last half second is
// player 1 (ReportPlayerFrame).

#include "hooks/where_hook.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <regex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

#include "dev/where.h"
#include "hooks/free_camera_hook.h"
#include "hooks/seller_hook.h"
#include "hooks/gem_mark_hook.h"
#include "hooks/shop_box_hook.h"
#include "portal_rex/free_camera.h"
#include "portal_rex/player_places.h"
#include "portal/vv_save.h"
#include "portal_rex/portal_menu.h"
#include "portal_rex/run_rules.h"
#include "portal/save_stars.h"
#include "portal_rex/soul_gems.h"

namespace {

std::atomic<bool> g_on_title{true};  // the title's map was the last one loaded (NoteMapLoad)

uint32_t Load32(uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<uint32_t>(base + address); }
float LoadFloat(uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<float>(base + address); }
bool GuestPointer(uint32_t v) { return v >= 0x40000000 && v < 0xC0000000; }

// "D:\archives\Nat2.pak" -> "Nat2"; "" for any other file.
std::string LevelOfArchive(std::string_view path) {
  static const std::regex level(
      R"((?:^|[\\/])((?:Academy|Intro1|Nat\d|Sky\d|Quest\d|Dark\d|Mag\d|Final\d|AP[ALS]\d))\.pak$)", std::regex::icase);
  std::cmatch m;
  if (!std::regex_search(path.data(), path.data() + path.size(), m, level)) return {};
  return m[1].str();
}

// The Soul Gem movies (skylanders-portal soul_gems.h): archives\SG_<name>.bk2, one per Skylander
// and vehicle (SG_Spitfire, SG_HotStreak).
std::string SoulGemOf(std::string_view path) {
  const std::string_view name = skylanders::AfterPrefix(skylanders::FileStem(path, ".bk2"), "SG_");
  if (name.empty()) return {};
  const std::string skylander = skylanders::SkylanderNamed(name);
  return skylander.empty() ? std::string(name) : skylander;
}

// Story levels finished the first time, from the slot saves (Core of Light #71, portal/vv_save.h): a
// zone's _storyModeHighestDifficulty goes from -1 to the difficulty when its level is finished the
// first time. SuperChargers keeps it in the CZoneInfoUserSession the zone points to (field 2).
// Found 2026-11-17 in copies of the owner's saves before and after their first levels; the field names
// from the game's meta objects (debug kit). Reads only.
constexpr size_t kFinishedField = 2;
// The same state's _storyModeLevelCompletions, how often the level was finished: a run on a save that has the level already
// gets its reward too. Seen in the owner's saves: 1 in every finished level, 2 in the ones finished twice.
constexpr size_t kCountField = 17;
// The story levels the run spreads the locked Skylanders over (the zones' last path part).
const std::vector<std::string> kStoryLevels = {
    "intro", "intro1", "nat1", "nat2", "nat3", "sky1", "sky2", "sky3", "quest1", "quest2", "quest3", "dark1",
    "mag1", "final2",
};
// Zones that count when finished but aren't in that list: final1 leads into final2
// without an outro movie of its own, so it may never be finished on its own; a listed level that
// never finishes would keep Skylanders locked at the end.
const std::vector<std::string> kAlsoLevels = {"final1"};

std::filesystem::path g_user_data;  // set before the game runs

// The saves the run reads: the slot saves <user data>\<profile>\4156091F\00000001\<slot>\<slot>.xsg for the
// levels, and the options file (SUPERCHARGERS_OPTIONS) for the Soul Gems.
// Runs on the lib's watcher thread: nothing here may throw (a range-for's ++ on a directory_iterator does when the
// walk fails), so increment(ec).
std::vector<std::filesystem::path> SlotFiles() {
  std::vector<std::filesystem::path> out;
  std::error_code ec;
  for (std::filesystem::directory_iterator profile(g_user_data, ec), end; !ec && profile != end;
       profile.increment(ec)) {
    std::error_code ec2;
    for (std::filesystem::directory_iterator slot(profile->path() / "4156091F" / "00000001", ec2), send;
         !ec2 && slot != send; slot.increment(ec2)) {
      const std::string name = slot->path().filename().string();
      const auto file = slot->path() / (name + ".xsg");
      std::error_code ec3;
      if (std::filesystem::is_regular_file(file, ec3)) out.push_back(file);
    }
  }
  return out;
}

// Soul Gems from the options save (2026-11-18): this game sells them in the Academy's shop, and a bought one
// counts as found (the owner on #27). The purchase goes through the collectible trackers' collect
// (sub_829CBCC0, the script native collect_Internal's), and Soul Gem k of the game's SoulGems tracker list
// (permanent.pak, LooseData\CollectibleTrackers.igz) is bit 372 + k of the options file's first tracker mask
// (portal/vv_save.h ReadVvTrackerBits; in the options file its object is CCollectibleTrackerSystemGlobalSaveData).
// Found with the developer kit's collect on copies of the owner's save: place 81 set bit 453, place 99 bit 469;
// the owner's own options file has place 83 = bit 455. Places 81-100 are this game's 20 Skylanders with a Soul
// Gem, but Bowser's and Donkey Kong's (84, 86: Nintendo-only figures, another flag in the collectible's +28) get
// no bit, so the other 18 are bits 453-470 in the list's order. The tracker data names their Soul Gem movies in
// that order (internal names: 82 Nitro is Spitfire, 83 Airlock Dive-Clops, 94 InkWell Splat, 95 Koala Smash
// Hit, 99 Peacock Stormblade, 100 SoulJam Fiesta), kept here as the movie names so the run names them as the
// movies do. The slot saves have no tracker masks; the list's other places (the older games') are left out.
// Reads only.
constexpr std::string_view kGemTracker = "CCollectibleTrackerSystemGlobalSaveData";
constexpr uint32_t kGemFirstBit = 453;
const std::vector<std::string_view> kGemMovies = {
    "TriggerHappy", "Spitfire", "DiveClops", "NightFall",  "Eruptor",  "GillGrunt", "JetVac",
    "PopFizz",      "RollerBrawl", "StealthElf", "TerraFin", "Splat",   "SmashHit",  "Thrillipede",
    "HighVolt",     "AstroBlast", "StormBlade", "Fiesta",
};

// The story levels finished between two versions of a slot save, told to the run, and the Soul Gems found
// between two versions of the options file (the run's names, as the Soul Gem movies give them). Each reader
// finds nothing in the other file.
std::vector<std::string> SaveFinds(std::span<const uint8_t> before, std::span<const uint8_t> after) {
  std::vector<std::string> zones = skylanders::portal::VvZonesFinished(before, after, kFinishedField);
  for (std::string& zone : skylanders::portal::VvZonesFinishedAgain(before, after, kCountField)) {
    if (std::find(zones.begin(), zones.end(), zone) == zones.end()) zones.push_back(std::move(zone));
  }
  for (const std::string& zone : zones) {
    const bool story = std::find(kStoryLevels.begin(), kStoryLevels.end(), zone) != kStoryLevels.end() ||
                       std::find(kAlsoLevels.begin(), kAlsoLevels.end(), zone) != kAlsoLevels.end();
    REXLOG_INFO("Level finished (the save): {}{}", zone, story ? "" : " (not a story level)");
    if (story) skylanders::LevelFinished(zone);
  }
  std::vector<std::string> gems;
  for (const uint32_t place :
       skylanders::portal::VvTrackerBitsNew(before, after, kGemFirstBit, uint32_t(kGemMovies.size()), kGemTracker)) {
    std::string name = SoulGemOf("SG_" + std::string(kGemMovies[place]) + ".bk2");
    REXLOG_INFO("Soul Gem found (the save): {}", name);
    gems.push_back(std::move(name));
  }
  return gems;
}

// The game's Soul Gem Skylanders and the ones a slot holds, with no side effects, for Core of Light's overview
// (skylanders-portal CacheSoulGems, CoL #214): the same bits as SaveFinds, against nothing. Only the options file
// keeps them (shared by every slot, see above); the slots are watched for finished levels only and stay out of the
// cache.
std::string GemName(size_t place) { return SoulGemOf("SG_" + std::string(kGemMovies[place]) + ".bk2"); }
std::vector<std::string> AllGems() {
  std::vector<std::string> out;
  for (size_t place = 0; place < kGemMovies.size(); ++place) out.push_back(GemName(place));
  return out;
}
std::optional<std::vector<std::string>> GemsInSave(const std::filesystem::path& file, std::span<const uint8_t> slot) {
  if (file.parent_path().filename().string().find("OPTIONS") == std::string::npos) return std::nullopt;
  std::vector<std::string> out;
  for (const uint32_t place :
       skylanders::portal::VvTrackerBitsNew({}, slot, kGemFirstBit, uint32_t(kGemMovies.size()), kGemTracker)) {
    out.push_back(GemName(place));
  }
  return out;
}

}  // namespace

namespace superchargersrecomp {

// The game's list of Soul Gems has this game's 20 at 81, Bowser's (84) and Donkey Kong's (86) among them (see kGemMovies).
std::string SoulGemAt(size_t place) {
  if (place < 81 || place > 100 || place == 84 || place == 86) return {};
  return GemName(place - 81 - (place > 84) - (place > 86));
}

const std::filesystem::path& UserDataRoot() { return g_user_data; }

bool OnTitle() { return g_on_title.load(); }

void InstallWhere(const std::filesystem::path& user_data_root) {
  skylanders::dev::WatchLevelArchives(&LevelOfArchive);
  skylanders::WatchSoulGems(&SoulGemOf);
  g_user_data = user_data_root;
  skylanders::run::SetStoryLevels(kStoryLevels);
  // Core of Light's Soul Gem overview reads this file beside the SDK's achievements\ (CoL #214).
  skylanders::CacheSoulGems(user_data_root / "soul_gems" / "4156091F.txt", AllGems(), &GemsInSave);
  // The stars of a run's levels come from the save (portal/save_stars.h).
  skylanders::WatchStarSaves([](std::span<const uint8_t> slot) { return skylanders::portal::ZoneStars(slot, 0); });
  skylanders::WatchSoulGemSaves(&SlotFiles, &SaveFinds);
}

}  // namespace superchargersrecomp

// The swap wheel over the Skylander (player_place_hook.cpp, Core of Light #280): a point over his head, about his height above
// the place at his feet.
constexpr float kOverHead = 150.0f;

namespace {
// The number of the player this Skylander belongs to, 0 for player 1, 4 for nobody's: the entity's handle at +248 leads to
// their CPlayer (sub_829C7E98 takes the same way), whose _playerId is at +56. A handle's object is at its +20 when none of
// the bits 0x03000000 is set in its first word (else it goes through a lock, and that frame is left out).
uint32_t PlayerOf(uint8_t* base, uint32_t entity) {
  const uint32_t handle = Load32(base, entity + 248);
  if (!GuestPointer(handle) || (Load32(base, handle) & 0x03000000)) return 4;
  const uint32_t player = Load32(base, handle + 20);
  return GuestPointer(player) ? Load32(base, player + 56) : 4;
}

}  // namespace

extern "C" void __imp__sub_82F949B8(PPCContext& __restrict ctx, uint8_t* base);

REX_HOOK_RAW(sub_82F949B8) {
  // Random Soul Gems (run_gem_random): the question mark in the gems (gem_mark_hook.cpp).
  superchargersrecomp::GemMarkFrame(base);
  superchargersrecomp::ShopWindowFrame(base);
  const uint32_t component = ctx.r3.u32;
  const uint32_t entity = GuestPointer(component) ? Load32(base, component + 16) : 0;
  if (GuestPointer(entity)) {
    const float x = LoadFloat(base, entity + 16), y = LoadFloat(base, entity + 20);
    skylanders::dev::ReportPlayerFrame(component, x, y, LoadFloat(base, entity + 24), Load32(base, entity + 8) != 0);
    // The shop character in the Academy (seller_hook.cpp), only in a run that has him; the first call without one tells it so.
    static bool seller = false;
    if (superchargersrecomp::SellerWanted() || seller) {
      seller = superchargersrecomp::SellerWanted();
      superchargersrecomp::SellerFrame(skylanders::dev::ArchiveLevel(), PlayerOf(base, entity));
    }
    // Driving, the vehicle is at the entity's +408 and its +200 is 1 (both 0 on foot, also in jumps and
    // attacks; seen in the opening's tunnels, where the entity has no parent): the game's camera then.
    const bool aboard = Load32(base, entity + 8) || Load32(base, entity + 408) || Load32(base, entity + 200);
    if (skylanders::free_camera::Wanted() && !aboard && PlayerOf(base, entity) == 0) {
      superchargersrecomp::NoteCameraPlayer(x, y, LoadFloat(base, entity + 24));
    }
    if (skylanders::PlayerPlacesWanted()) {
      const uint32_t player = PlayerOf(base, entity);
      // In a vehicle the place is the seat's, in the vehicle: none for the wheel then.
      if (Load32(base, entity + 8)) {
        skylanders::NotePlayerAboard(player);
      } else {
        skylanders::NotePlayerPlace(player, x, y, LoadFloat(base, entity + 24) + kOverHead);
      }
    }
  }
#if defined(SKYLANDERS_DEVKIT)
  // The developer kit (a private test build only) does its per-player work here as well.
  DevKitPlayerCheck(ctx, base);
#endif
  __imp__sub_82F949B8(ctx, base);
}

// The same level once more, for what a run counts per level.
//
// sub_82A229F0 (r3 the level manager) takes the old map down. Its callers are the map load sub_82A23420 and three others that load
// nothing after it; the return address 82A234EC is the load's call, once for every map. The manager's +40 is the path of the map
// being left, +44 the new one's, both put there just before (sub_82A26598), so the same path twice is the same map again. The
// pause menu's restart and the one after everybody fell come here, as a level's end and the way to the title do. A respawn at
// a checkpoint, a swap, a join and a fall load no map. Found 2026-12-26 from the callers of sub_829DFEA0, where the game
// forgets which toys were used. Only looks; it counts once the old level is gone, so a fall of its last moment stays in it.
namespace {

constexpr uint32_t kMapLoadCall = 0x82A234EC;

// The path at one of the manager's two words: a pooled text, whose lowest bit is a mark unless it lies in the game's own image.
std::string MapPath(uint8_t* base, uint32_t word) {
  uint32_t at = Load32(base, word);
  if (at >> 24 != 0x82 && at >> 24 != 0x83) at &= ~1u;
  if (!GuestPointer(at)) return {};
  const char* text = reinterpret_cast<const char*>(base + at);
  return std::string(text, strnlen(text, 260));
}

// "wildwoods/ww1/ww1" -> "ww1", in lower case.
std::string LastPart(std::string_view map) {
  const size_t cut = map.find_last_of("/\\");
  std::string out(cut == std::string_view::npos ? map : map.substr(cut + 1));
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = char(c + 32);
  }
  return out;
}

// A map was loaded. Two loads count as a new start: the level's own map once more, and the main menu's (the title reports no
// level, so the same level after it wouldn't be a new one by name). Not another map: the library sees a new level by its name.
// A part of a level with a map of its own is no new start.
void NoteMapLoad(std::string_view map, bool same) {
  const std::string name = LastPart(map);
  if (name.empty()) return;
  g_on_title.store(name == "mainmenubackground");
  const std::string level = skylanders::dev::CurrentLevel();
  REXLOG_INFO("Level start: map {} loaded{}, the level was {}", name, same ? " again" : "", level.empty() ? "none" : level);
  if (name == "mainmenubackground") {
    skylanders::dev::LevelStartedAgain("left for the title");
  } else if (same && name == LastPart(level)) {
    skylanders::dev::LevelStartedAgain("the same map once more");
  }
}

}  // namespace

extern "C" void __imp__sub_82A229F0(PPCContext& __restrict ctx, uint8_t* base);

REX_HOOK_RAW(sub_82A229F0) {
  const bool load = uint32_t(ctx.lr) == kMapLoadCall;
  const std::string old_map = load ? MapPath(base, ctx.r3.u32 + 40) : std::string();
  const std::string new_map = load ? MapPath(base, ctx.r3.u32 + 44) : std::string();
  __imp__sub_82A229F0(ctx, base);
  if (load) NoteMapLoad(new_map, !new_map.empty() && old_map == new_map);
}
