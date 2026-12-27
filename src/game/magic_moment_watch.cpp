// Opens the portal menu when the game asks a player for a Skylander or a vehicle.
//
// As in Swap Force (SwapForceRecomp src/game/magic_moment_watch.cpp), the game runs everything
// around "place a Skylander on the Portal of Power" through one engine object, the CMagicMoment
// singleton, with more fields and states for the vehicles. Found 2026-10-21: the class's field
// names (pointer array at 0x820B5FF8, 178 fields) and its u16 field offsets right after them
// (0x820B62C0), the enum names (eMMS_ states from 0x820976A0, eMMR_ reasons from 0x820974F0,
// eMMET_ error types from 0x820979DC) from the executable, and the instance pointer from two guest
// memory snapshots (input script `save` of .data and the physical heap at the prompt and in
// play): the only global whose object was in state 5 with player 0 at the prompt and in state 0
// with player -1 in play.
//   0x83764ED0  global pointer to the instance (seen at 0xB5A6A590)
//   +0x2C       _magicMomentState (EMagicMomentState): 0 = Inactive, 3 = TransitionIn (the camera
//               zooms out to the portal), 5 = Idle (the prompt is up, waiting for a figure),
//               6 ConfirmRegister, 7 FirstVehicleSequence, 8 IdleOutro, 9 Load,
//               10 SpawnShapeshifter, 11 PlayIntro, 12 TransitionOut, 13 SpawnInLevel, 14 Dead,
//               15 PvPDead, 16 PvPVictory, 17 = Error (a "too many ... on the portal" screen),
//               18-21 the online states
//   +0x168      _reason (EMagicMomentReason): 0 ToyRemoved, 1 TooManyCharacterToys, 2 InvalidToy,
//               3 ErrorOnToy, 4 PlayerDeath, 5 ManualRequest, 6 MapStart, ..., 11
//               TooManyVehicleToys, 12 VehicleAdded, 13 VehicleRequired, 14 TooManyTrapToys
//   +0x1F8      _errorType (EMagicMomentErrorType): 0 None, 1 TooManyCharacterToys,
//               2 TooManyCharacterToysForPlayer, ..., 9 TooManyVehicleToys, 12 TooManyTrapToys
//   +0x1FC      _currentPlayerId: 0 = player 1, 1 = player 2, -1 = none
// The error screen opens the portal check instead, so the player can take off what is too much.
//
// The vehicle the game wants (the owner, 2026-10-25: at a gate "you need a land vehicle" the menu
// should open on that terrain): the CVehicleManager singleton keeps it. Found 2026-10-25 from the
// class's field registration (sub_824A8958 with names, types and u16 offsets, the same way as the
// CMagicMoment fields above) and the code around it:
//   0x83771990  global pointer to the instance (set by sub_82CECE70)
//   +0x50       _requiredVehicleElement: 1 Earth, 2 Water, 3 Air, 4 Fire, 5 Life, 6 Death (Undead),
//               7 Magic, 8 Tech, 9 Light, 10 Dark; 0 none
//   +0x54       _requiredVehicleType (EVehicleType): 1 Driving (land), 2 Flying (sky), 3 Hover
//               (sea), 0 none; the same numbers as the vehicle toy data's terrain
// A gate's section start (sub_82E4A180) and the level scripts (setRequiredVehicleType) set them,
// the section's end clears them. CMagicMoment's portal check (sub_82A289D8) compares the vehicle on
// the portal with them: none there is the vehicle request (Idle, no player, reason 13); a wrong one
// is the error screen with _errorType 10 (VehicleWrongElement) or 11 (VehicleWrongType), whose
// prompt names the terrain from +0x54 ("LAND-FAHRZEUG"). Both open the menu on that terrain's
// vehicles now; the wrong-vehicle screen no longer opens the portal check.
//
// One vehicle or one for each player (2026-12-27, two players with one each saw "too many vehicles on the portal" in the
// Academy): the check's own test, sub_829D80A0 (it leads to _errorType 9), allows as many vehicles as there are players,
// and at most one while CClient's _gameMode is 1, the story, four in mode 2 (a race) and eight in mode 4 (vehicle testing). The portal menu
// follows the same rule (skylanders::SetOneVehicleForAll).
//   0x83742E6C  global pointer to the CClient (its getter is sub_82892B90)
//   +0xB0       _gameMode, +0xB4 in the title update's exe, whose CClient is 12 bytes bigger
//
// Polling instead of a mid-asm hook keeps the generated code untouched and costs three guest
// reads every 30 ms. It only reads: every address is checked to be committed guest memory before
// it is touched, and implausible values are ignored, so a stale pointer can't do harm.

#include "magic_moment_watch.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <thread>

#include <rex/logging.h>
#include <rex/system/xmemory.h>

#include "guest_memory.h"
#include "hooks/where_hook.h"
#include "portal_rex/portal_menu.h"
#include "xex/title_update.h"

namespace superchargersrecomp {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kMagicMomentInstance = 0x83764ED0;
constexpr uint32_t kStateOffset = 0x2C;
// _reason, _errorType and _currentPlayerId: the title update's exe (superchargersrecompiled_update, the USA disc and
// the update) has a bigger CMagicMoment, with these 4, 16 and 16 bytes further on. Found 2026-12-15 by comparing the
// same functions' loads and stores in both builds' recompiled code (func_match.py pairs them; the update's names
// are written without "sub_" here, since title_update_addresses.py check reads those as hooks): sub_82A289D8 stw
// 504 / lwz 508 / lwz 360 is the update's 82A83E78 stw 520 / lwz 524 / lwz 364, sub_829D7B78 lwz 360(r3) is its
// 82A33E58 lwz 364(r3), sub_82A12CD0 lwz 508 is its 82A6C920 lwz 524; _magicMomentState at +0x2C is the same in
// both. The title update's
// address map (config/title_update_addresses.txt) moves addresses only, never offsets, so this picks them per build:
// OwnTitleUpdate is empty for every build made from a disc alone (the En/De and the Fr/Nl/Nordic exes).
struct FieldOffsets {
  uint32_t reason;
  uint32_t error_type;
  uint32_t player;
  uint32_t game_mode;  // the CClient's
};

const FieldOffsets& Fields() {
  static const FieldOffsets fields = skylanders::xex::OwnTitleUpdate(SKYLANDERS_XEX_SHA256).empty()
                                         ? FieldOffsets{0x168, 0x1F8, 0x1FC, 0xB0}
                                         : FieldOffsets{0x16C, 0x208, 0x20C, 0xB4};
  return fields;
}
constexpr uint32_t kStateZoomOut = 3;
constexpr uint32_t kStateIdle = 5;
// A player's Skylander died: the game waits for another one in this state (the state list above).
constexpr uint32_t kStateDead = 14;
constexpr uint32_t kStateError = 17;
constexpr uint32_t kLastState = 21;
// The portal check's reasons (Swap Force's EMagicMomentReason values, which the portal menu
// library uses).
constexpr uint32_t kCheckReasonOther = 0;
constexpr uint32_t kCheckReasonTooManySkylanders = 1;
constexpr uint32_t kErrorTooManyCharacterToys = 1;
constexpr uint32_t kErrorTooManyCharacterToysForPlayer = 2;
constexpr uint32_t kErrorVehicleWrongElement = 10;
constexpr uint32_t kErrorVehicleWrongType = 11;
// The vehicle the game wants (see the top of this file).
constexpr uint32_t kVehicleManagerInstance = 0x83771990;
constexpr uint32_t kRequiredElementOffset = 0x50;
// The game's mode (see the top of this file).
constexpr uint32_t kClientInstance = 0x83742E6C;
constexpr uint32_t kGameModeStory = 1;
constexpr uint32_t kRequiredTypeOffset = 0x54;
// The error screen must stay this long before the portal check opens, and if it was closed with
// the error still up, it comes back after a while.
constexpr auto kErrorDelay = std::chrono::milliseconds(400);
constexpr auto kErrorRepeat = std::chrono::seconds(8);
// How long the game must keep waiting before the menu opens, so it comes up with the prompt
// rather than during a one-frame state flicker.
constexpr auto kOpenDelay = std::chrono::milliseconds(100);

std::thread g_thread;
std::atomic<bool> g_stop{false};
std::atomic<bool> g_active{false};  // state != Inactive at the last poll
uint32_t g_last_state = 0;            // watcher thread only; for the debug log

struct Prompt {
  uint32_t player;
  uint32_t reason;
  bool vehicle = false;  // the game asks for a vehicle, not for a Skylander
};

// The player the game is waiting for, if its "place your Skylander" prompt is up.
std::optional<Prompt> CurrentPrompt(rex::memory::Memory* memory) {
  const auto instance = ReadGuest32(memory, kMagicMomentInstance);
  // The instance lives in physical memory (seen at 0xBF6B816C); ReadGuest32 checks that whatever
  // the pointer says is committed.
  if (!instance || !*instance) {
    g_active.store(false);
    return std::nullopt;
  }
  const auto state = ReadGuest32(memory, *instance + kStateOffset);
  g_active.store(state && *state != 0 && *state <= kLastState);
  const auto player = ReadGuest32(memory, *instance + Fields().player);
  if (state && *state != g_last_state) {
    // The state sequence of one figure change, e.g. to time the portal menu against it or the
    // game's speed at a higher frame rate. A few lines per figure change, so at info level.
    REXLOG_INFO("Magic moment: state {} -> {} (player {})", g_last_state, *state,
                player ? int32_t(*player) + 1 : 0);
    g_last_state = *state;
    // A menu opened with the button comes up during the zoom-out, just before the prompt.
    if (*state == kStateZoomOut && player && *player < 4) skylanders::PortalScreenComing(*player);
    // A Skylander out of health: marked in the menu until it has rested (a new level).
    if (*state == kStateDead && player && *player < 4) skylanders::PlayerSkylanderTired(*player);
  }
  const auto reason = ReadGuest32(memory, *instance + Fields().reason);
  if (!state || !player || !reason) return std::nullopt;
  // A Skylander died: the game waits for that player's next one, as at its prompt.
  if (*state == kStateDead && *player < 4) return Prompt{*player, *reason};
  if (*state != kStateIdle) return std::nullopt;
  // The vehicle request ("Bitte platziere ein Landfahrzeug auf das magische Portal"): Idle with no
  // player (_currentPlayerId -1, the owner's logs of 2026-10-25), where a Skylander prompt names one.
  if (*player == 0xFFFFFFFFu) return Prompt{0, *reason, true};
  if (*player >= 4) return std::nullopt;
  return Prompt{*player, *reason};
}

// The game's portal error screen while it is up: its _errorType.
std::optional<uint32_t> CurrentError(rex::memory::Memory* memory) {
  const auto instance = ReadGuest32(memory, kMagicMomentInstance);
  if (!instance || !*instance) return std::nullopt;
  const auto state = ReadGuest32(memory, *instance + kStateOffset);
  if (!state || *state != kStateError) return std::nullopt;
  const auto error = ReadGuest32(memory, *instance + Fields().error_type);
  if (!error || *error > 64) return std::nullopt;
  return *error;
}

// The portal check's reason for an error screen.
uint32_t CheckReason(uint32_t error) {
  return error == kErrorTooManyCharacterToys || error == kErrorTooManyCharacterToysForPlayer
             ? kCheckReasonTooManySkylanders
             : kCheckReasonOther;
}

// The vehicle the game wants: its terrain (1 land, 2 sky, 3 sea; 0 any) and element (kNone: any).
struct WantedVehicle {
  int terrain = 0;
  skylanders::portal::Element element = skylanders::portal::Element::kNone;
};
WantedVehicle CurrentWantedVehicle(rex::memory::Memory* memory) {
  using skylanders::portal::Element;
  WantedVehicle wanted;
  const auto manager = ReadGuest32(memory, kVehicleManagerInstance);
  if (!manager || !*manager) return wanted;
  if (const auto type = ReadGuest32(memory, *manager + kRequiredTypeOffset); type && *type >= 1 && *type <= 3) {
    wanted.terrain = int(*type);
  }
  static constexpr Element kElements[] = {Element::kNone,  Element::kEarth, Element::kWater, Element::kAir,
                                          Element::kFire,  Element::kLife,  Element::kUndead, Element::kMagic,
                                          Element::kTech,  Element::kLight, Element::kDark};
  if (const auto element = ReadGuest32(memory, *manager + kRequiredElementOffset); element && *element <= 10) {
    wanted.element = kElements[*element];
  }
  return wanted;
}

// The menu on the vehicles, on the wanted terrain's row (and element's card) when the game names one.
void OpenVehicleMenu(rex::memory::Memory* memory, const char* why) {
  const WantedVehicle wanted = CurrentWantedVehicle(memory);
  static constexpr const char* kTerrains[] = {"any", "land", "sky", "sea"};
  REXLOG_INFO("Magic moment: {} (terrain {}, element {}; the menu opens on the vehicles)", why,
              kTerrains[wanted.terrain], skylanders::portal::ElementName(wanted.element));
  skylanders::AutoOpenPortalMenuForVehicle(0, wanted.terrain, wanted.element);
}

// Tells the portal menu when the story begins or ends: one vehicle for all players, or one for each. The title and its race
// menus have the story's mode as well, but there each player picks a vehicle for the race.
void FollowGameMode(rex::memory::Memory* memory) {
  static uint32_t s_mode = 0;     // watcher thread only
  static bool s_on_title = true;  // the same
  const auto client = ReadGuest32(memory, kClientInstance);
  if (!client || !*client) return;
  const auto mode = ReadGuest32(memory, *client + Fields().game_mode);
  const bool on_title = superchargersrecomp::OnTitle();
  if (!mode || *mode > 16 || (*mode == s_mode && on_title == s_on_title)) return;
  s_mode = *mode;
  s_on_title = on_title;
  const bool story = *mode == kGameModeStory && !on_title;
  REXLOG_INFO("Magic moment: game mode {}{}, {}", *mode, on_title ? " on the title" : "",
              story ? "one vehicle for all players" : "a vehicle for each player");
  skylanders::SetOneVehicleForAll(story);
}

void Watch(rex::memory::Memory* memory) {
  std::optional<uint32_t> waiting_for;  // player whose prompt is up
  Clock::time_point since{};
  bool opened = false;
  bool vehicle_request = false, vehicle_opened = false;
  Clock::time_point vehicle_since{}, vehicle_next{};
  std::optional<Clock::time_point> error_since, check_shown;
  bool wrong_vehicle = false;  // the error screen is a wrong vehicle's and opened the menu
  while (!g_stop.load()) {
    FollowGameMode(memory);
    if (const auto error = CurrentError(memory)) {
      const auto now = Clock::now();
      if (!error_since) error_since = now;
      if (now - *error_since >= kErrorDelay && (!check_shown || now - *check_shown >= kErrorRepeat)) {
        if (*error == kErrorVehicleWrongType || *error == kErrorVehicleWrongElement) {
          // A wrong vehicle on the portal: the right ones to pick instead of the portal check.
          OpenVehicleMenu(memory, "the vehicle on the portal is the wrong one");
          wrong_vehicle = true;
        } else {
          REXLOG_INFO("Magic moment: the game shows its portal error (check {})", CheckReason(*error));
          skylanders::ShowPortalCheck(CheckReason(*error));
        }
        check_shown = now;
      }
    } else if (error_since) {
      if (check_shown && !wrong_vehicle) skylanders::ClosePortalCheck();
      if (wrong_vehicle) skylanders::CompanionRequestEnded();
      wrong_vehicle = false;
      error_since.reset();
      check_shown.reset();
    }
    const std::optional<Prompt> prompt = CurrentPrompt(memory);
    const std::optional<uint32_t> player =
        prompt && !prompt->vehicle ? std::optional<uint32_t>(prompt->player) : std::nullopt;
    // The vehicle request: the menu opens on the vehicles and the Skylander stays on
    // (skylanders::AutoOpenPortalMenuForCompanion; opened with the button it lifted the Skylander,
    // and the vehicle went on only after the game stopped being busy, 10 s later).
    const bool vehicle = prompt && prompt->vehicle;
    if (vehicle != vehicle_request) {
      vehicle_request = vehicle;
      vehicle_since = Clock::now();
      vehicle_opened = false;
      // At once, the menu only after kOpenDelay: a menu the player opened before that pressed Start and B as its pause
      // and held the chosen vehicle back while the game counted as busy (as Trap Team's traps, Core of Light #249).
      if (vehicle) skylanders::CompanionRequestNoticed();
      if (!vehicle) skylanders::CompanionRequestEnded();
    }
    if (vehicle_request && !vehicle_opened && Clock::now() - vehicle_since >= kOpenDelay) {
      OpenVehicleMenu(memory, "the game asks for a vehicle");
      vehicle_opened = true;
      vehicle_next = Clock::now();
    }
    // A race of two wants one from each player and names nobody: after the first one's the next is asked.
    if (vehicle_request && vehicle_opened && Clock::now() - vehicle_next >= std::chrono::seconds(1)) {
      vehicle_next = Clock::now();
      const WantedVehicle wanted = CurrentWantedVehicle(memory);
      skylanders::AskNextPlayerForVehicle(wanted.terrain, wanted.element);
    }
    if (player != waiting_for) {
      if (waiting_for && opened) skylanders::CloseAutoOpenedPortalMenu();
      waiting_for = player;
      since = Clock::now();
      opened = false;
    }
    if (waiting_for && !opened && Clock::now() - since >= kOpenDelay) {
      REXLOG_INFO("Magic moment: the game asks player {} for a Skylander (reason {})",
                  *waiting_for + 1, prompt->reason);
      skylanders::AutoOpenPortalMenu(*waiting_for);
      opened = true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
  }
}

}  // namespace

void StartMagicMomentWatch(rex::memory::Memory* memory) {
  if (!memory || g_thread.joinable()) return;
  g_stop.store(false);
  g_thread = std::thread(Watch, memory);
}

bool MagicMomentActive() { return g_active.load(); }

void StopMagicMomentWatch() {
  g_stop.store(true);
  if (g_thread.joinable()) g_thread.join();
}

}  // namespace superchargersrecomp
