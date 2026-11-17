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
#include <cstdint>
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
#include "portal/vv_save.h"
#include "portal_rex/portal_menu.h"
#include "portal_rex/run_rules.h"
#include "portal_rex/soul_gems.h"

namespace {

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

// The slot saves: <user data>\<profile>\4156091F\00000001\<slot>\<slot>.xsg (not the options file).
std::vector<std::filesystem::path> SlotFiles() {
  std::vector<std::filesystem::path> out;
  std::error_code ec;
  for (const auto& profile : std::filesystem::directory_iterator(g_user_data, ec)) {
    std::error_code ec2;
    for (const auto& slot : std::filesystem::directory_iterator(profile.path() / "4156091F" / "00000001", ec2)) {
      const std::string name = slot.path().filename().string();
      if (name.find("OPTIONS") != std::string::npos) continue;
      const auto file = slot.path() / (name + ".xsg");
      if (std::filesystem::is_regular_file(file, ec2)) out.push_back(file);
    }
  }
  return out;
}

// The story levels finished between two versions of a slot save, told to the run. No Soul Gems from the
// save yet (the run gets them from the Soul Gem movies).
std::vector<std::string> SaveFinds(std::span<const uint8_t> before, std::span<const uint8_t> after) {
  for (const std::string& zone : skylanders::portal::VvZonesFinished(before, after, kFinishedField)) {
    const bool story = std::find(kStoryLevels.begin(), kStoryLevels.end(), zone) != kStoryLevels.end() ||
                       std::find(kAlsoLevels.begin(), kAlsoLevels.end(), zone) != kAlsoLevels.end();
    REXLOG_INFO("Level finished (the save): {}{}", zone, story ? "" : " (not a story level)");
    if (story) skylanders::LevelFinished(zone);
  }
  return {};
}

}  // namespace

namespace superchargersrecomp {

void InstallWhere(const std::filesystem::path& user_data_root) {
  skylanders::dev::WatchLevelArchives(&LevelOfArchive);
  skylanders::WatchSoulGems(&SoulGemOf);
  g_user_data = user_data_root;
  skylanders::run::SetStoryLevels(kStoryLevels);
  skylanders::WatchSoulGemSaves(&SlotFiles, &SaveFinds);
}

}  // namespace superchargersrecomp

extern "C" void __imp__sub_82F949B8(PPCContext& __restrict ctx, uint8_t* base);

REX_HOOK_RAW(sub_82F949B8) {
  const uint32_t component = ctx.r3.u32;
  const uint32_t entity = GuestPointer(component) ? Load32(base, component + 16) : 0;
  if (GuestPointer(entity)) {
    skylanders::dev::ReportPlayerFrame(component, LoadFloat(base, entity + 16), LoadFloat(base, entity + 20),
                                       LoadFloat(base, entity + 24), Load32(base, entity + 8) != 0);
  }
#if defined(SKYLANDERS_DEVKIT)
  // The developer kit (a private test build only) does its per-player work here as well.
  DevKitPlayerCheck(ctx, base);
#endif
  __imp__sub_82F949B8(ctx, base);
}
