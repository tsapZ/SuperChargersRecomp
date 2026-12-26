// Skip talks (F4 > Game): B or Y skips every cutscene, also those the game only lets you skip on a replay (the owner's
// wish 2026-11-16, "die labern zu viel", and 2026-11-17 "mach B einfach fest").
//
// Vicarious Visions' developer switch "auto skip cutscenes": sub_8298E780 answers true when byte +74 of the object
// behind the word 0x83741600 is set (or 0x8373EA5C is set and a timer test passes). Found 2026-11-17 from the scripts'
// native AutoSkipCutscenes_Internal (sub_82D2CF38, by scanning the running game for its name 0x8216F158: the
// registered entry is the name followed by the native), the twin of Imaginators' sub_829AEFF8, whose switch ended a
// running scene within 3 s (im_autoskip_test.ps1). Its callers: the native, the scene update sub_82A10478 (true and the
// scene in state 3, +60: the scene is ended) and sub_82E7C950; the update asks about 120 times a second, in the hubs
// too. With skip_talks on, sub_8298E780 also says yes for 100 ms after a new press of B or Y: that ends a playing scene
// and does nothing without one. Tested 2026-11-17 22:56: nat1's opening, which the game alone doesn't let you skip,
// ended at the first B. The presses come from the lib's own collector for this (TakeNewSkipPresses), so the movie
// skip keeps its presses.
//
// Talks (the text box lines) go another way: on a press in a talk the game asks sub_829E2CD8 whether the talk may
// be skipped, and it says yes only when the pause menu's "Skip dialogue" is "Always" (game state key 32 == 2; the
// default "Only replays" is 1; found 2026-11-18 with kit sc_gsk_key.ps1 and a TEMP DIAG on the state's 18
// accessors: the talk reads the entry inline, entry +1024). With yes the game shows "press Y to skip" and Y ends
// the talk (sc_dialog_test.ps1: 1 with Always, 0 without, called from the talk at 0x82EF1468). With skip_talks on,
// the check answers yes for every talk, and a B press that made the talk ask taps Y, so B ends the talk at once.
// Nothing is written to the game there (the option keeps its value).
//
// A third kind (SuperChargers #26, found 2026-12-26): lines a level script plays one after the other in the
// conversation window (CGuiBehaviorConversation), often without a scene around them, e.g. the Academy's quest talks.
// The game has no skip for them, neither B nor Start. sub_82EEA470 takes a new line (its event has the text, the
// speaker, the pause after it at +24, here kept at +144, and the script's delegate, kept at +148); sub_82F0E420 is the
// window's update: with the text written and the voice done it calls sub_82F01220 (stops the speaker, starts the
// timer at +140), and once the timer is over the pause it sets +156 and calls the delegate, which goes on with the
// script. A B ends the line on that same way: sub_82F01220 at once and a pause that is over. The script sees a line
// that was short, nothing is left out.

#include <chrono>
#include <cstdint>
#include <mutex>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

#include "portal_rex/portal_menu_input.h"

REXCVAR_DEFINE_BOOL(skip_talks, false, "Game",
                    "B or Y skips every cutscene, also those the game only lets you skip on a replay; B ends "
                    "every talk");

REX_EXTERN(__imp__sub_8298E780);  // the auto skip switch (original)
REX_EXTERN(__imp__sub_829E2CD8);  // a talk's "may it be skipped" check (original)
REX_EXTERN(__imp__sub_82EF12D0);  // the talk box's press handler, which asks it (original)
REX_EXTERN(__imp__sub_82EEA470);  // the conversation window takes a new line (original)
REX_EXTERN(__imp__sub_82F0E420);  // the conversation window's update (original)
REX_EXTERN(sub_82F01220);         // the line is said: the speaker stops, the pause after it begins
REX_EXTERN(sub_82EDD488);         // the text being typed is complete (_writingText, a CGuiWritingText)

namespace {

constexpr uint16_t kSkipButtons = 0x2000 | 0x8000;  // X_INPUT_GAMEPAD_B | X_INPUT_GAMEPAD_Y
using Clock = std::chrono::steady_clock;

std::mutex g_mutex;
Clock::time_point g_last_ask{};
Clock::time_point g_skip_until{};
Clock::time_point g_b_at{};       // the last B nobody has used yet
Clock::time_point g_line_since{};  // the conversation window's line began
Clock::time_point g_more_until{};  // a line that begins until then is ended too: one B for a whole talk

// All new presses; a B is kept for the conversation window, whichever hook took it. g_mutex is held.
uint16_t TakePresses(Clock::time_point now) {
  const uint16_t presses = skylanders::menu_input::TakeNewSkipPresses();
  if (presses & 0x2000) g_b_at = now;
  return presses;
}

uint32_t Load(uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<uint32_t>(base + address); }
// The talk's call of the skip check. Its other callers (sub_82E7C950, sub_829E3B18) take a yes as "skip the scene"
// without a press (code review 2026-11-18), so only this one is answered.
constexpr uint32_t kFromTalk = 0x82EF1468;

}  // namespace

REX_HOOK_RAW(sub_8298E780) {
  __imp__sub_8298E780(ctx, base);
  if (!REXCVAR_GET(skip_talks)) return;
  const Clock::time_point now = Clock::now();
  std::lock_guard lock(g_mutex);
  // Presses from before a run of asks (a load, a menu) are dropped.
  const bool new_run = now - g_last_ask > std::chrono::milliseconds(250);
  g_last_ask = now;
  const uint16_t presses = TakePresses(now);
  if (!new_run && (presses & kSkipButtons) && !skylanders::menu_input::MenuOpen()) {
    g_skip_until = now + std::chrono::milliseconds(100);  // the update asks every frame
    REXLOG_INFO("Skip talks: {} skips the scene", (presses & 0x2000) ? "B" : "Y");
  }
  if (now < g_skip_until) ctx.r3.u64 = 1;
}

REX_HOOK_RAW(sub_829E2CD8) {
  const bool from_talk = uint32_t(ctx.lr) == kFromTalk;
  __imp__sub_829E2CD8(ctx, base);
  if (from_talk && REXCVAR_GET(skip_talks)) ctx.r3.u64 = 1;
}

// A press in a talk (about 200 ms after it, also while "press Y to skip" shows): after a new B, Y is tapped.
REX_HOOK_RAW(sub_82EF12D0) {
  __imp__sub_82EF12D0(ctx, base);
  if (!REXCVAR_GET(skip_talks)) return;
  bool tap = false;
  {
    std::lock_guard lock(g_mutex);
    // The scene hook isn't asked during a talk (2026-11-18): the handler takes the new presses itself, and only
    // its own (a B from before the talk, an attack, doesn't count). The conversation window may have taken it.
    const Clock::time_point now = Clock::now();
    TakePresses(now);
    tap = now - g_b_at < std::chrono::milliseconds(500);
    g_b_at = {};
  }
  if (tap && !skylanders::menu_input::MenuOpen()) {
    // Y for every player: the presses don't say whose B it was, and a talk is everyone's.
    for (uint32_t user = 0; user < 4; ++user) skylanders::menu_input::TapButton(user, 0x8000);
    REXLOG_INFO("Skip talks: B skips the talk");
  }
}

REX_HOOK_RAW(sub_82EEA470) {
  __imp__sub_82EEA470(ctx, base);
  std::lock_guard lock(g_mutex);
  g_line_since = Clock::now();
#ifdef SKYLANDERS_DEVKIT
  REXLOG_INFO("Skip talks: a line in the conversation window begins");
#endif
}

REX_HOOK_RAW(sub_82F0E420) {
  const uint32_t window = ctx.r3.u32;
  constexpr uint32_t kText = 96, kPause = 144, kDelegate = 148, kEnded = 156;
  if (REXCVAR_GET(skip_talks) && window && !base[window + kEnded] && Load(base, window + kDelegate)) {
    bool end = false;
    {
      std::lock_guard lock(g_mutex);
      const Clock::time_point now = Clock::now();
      TakePresses(now);
      // 300 ms for the talk box's press handler, which comes about 200 ms after the press and has a skip of its own.
      const bool pressed = g_b_at > g_line_since && now - g_b_at >= std::chrono::milliseconds(300);
      if (skylanders::menu_input::MenuOpen()) {
        g_b_at = {};
      } else if (now - g_line_since < std::chrono::milliseconds(100)) {
        // The text being typed takes over a new line in its own update. A line that is ended before that would come later.
      } else if (pressed || g_line_since < g_more_until) {
        end = true;
        g_b_at = {};
        g_more_until = now + std::chrono::milliseconds(1000);
      }
    }
    if (end) {
      // The window keeps its text and adds the next line to it (sub_82EDE040); the typing goes on after the letters it has
      // done, and it counts those only once a line is complete. So the line is completed first, as the typing does it at
      // its end. Without it the old line was typed all over again before the next one (laptop run, 2026-12-26).
      ctx.r3.u64 = Load(base, window + kText);
      if (ctx.r3.u32) sub_82EDD488(ctx, base);
      ctx.r3.u64 = window;
      sub_82F01220(ctx, base);
      ctx.r3.u64 = window;
      rex::memory::store_and_swap<float>(base + window + kPause, -1.0f);
      REXLOG_INFO("Skip talks: B ends a line of a talk");
    }
  }
  __imp__sub_82F0E420(ctx, base);
}
