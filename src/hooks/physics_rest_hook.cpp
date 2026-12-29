// Slowly turning and moving things at any frame rate.
//
// Havok, the physics library in the game, puts a body to rest that hardly moves any more. sub_833CE880 keeps 14 bytes per
// body for it: where the body was (+0 to +7), how long its way was (+8), a step counter (+10), how many checks in a row
// said "at rest" (+11, 255: this body never rests) and two counts of turns (+12, +13). It looks at every 4th physics step
// how far the body got, and once there were more than 4 times the passes its kind of motion allows (the motion's
// properties, 64 bytes each, +56) it answers -1: the body stands still until something wakes it. All of it counts steps,
// not time, and the game does one step per frame: at 120 FPS a body gets a quarter as far between two checks as at the
// console's 30, and is put to rest four times as soon. The older Havok in Swap Force did the same, where a slow wheel of
// Motleyville stood still at 60 FPS and nobody got on (Core of Light #256).
//
// Here the checks run 30 times a second, as on the console: in every other step a body's 14 bytes stay as they are, and
// the answer is the one they stand for. Which steps count comes from the game's clock alone (CClock, set once at the
// start of every frame by sub_828A6288), so all bodies of a step get the same answer on every thread. It is the real
// time: the console counted its frames in slow motion too. At 30 FPS and below nothing changes.

#include <atomic>
#include <chrono>
#include <cstdint>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>

REXCVAR_DEFINE_BOOL(fix_physics_rest, true, "Game",
                    "Above 30 FPS, keep the physics from stopping things that turn or move slowly (it counts frames "
                    "until something is at rest, tuned for 30 FPS)");
REXCVAR_DEFINE_BOOL(log_physics_rest, false, "Debug",
                    "Log every second how often the physics checks for things at rest, and how many are (developer tool)");

namespace {

// The CClock object's pointer; in it the frames so far, the real time in ticks of 1/8192 s and the last frame's length in
// seconds, all three set by the clock's update.
constexpr uint32_t kClockPointer = 0x83742928;
constexpr uint32_t kFrames = 0x0C;
constexpr uint32_t kTicks = 0x10;
constexpr uint32_t kFrameSeconds = 0x14;

constexpr uint32_t kChecksAtRest = 11;  // in a body's 14 bytes
constexpr uint32_t kNeverRests = 255;

// log_physics_rest: what the checks did, once a second. A body at rest is left out of the steps, so the number to compare is
// how many bodies a step has left, second by second after a level starts: about the same at every frame rate.
struct Report {
  std::atomic<uint32_t> last_step{0};
  std::atomic<uint32_t> steps{0}, bodies{0}, counted{0}, resting{0};
  std::atomic<int64_t> since{0};
};
Report g_report;

// `step` names the physics step, `counted` whether it takes part in the checks, `resting` whether this body's last checks
// said "at rest".
void Note(uint32_t step, bool counted, bool resting) {
  constexpr auto kRelaxed = std::memory_order_relaxed;
  if (g_report.last_step.exchange(step, kRelaxed) != step) g_report.steps.fetch_add(1, kRelaxed);
  g_report.bodies.fetch_add(1, kRelaxed);
  if (counted) g_report.counted.fetch_add(1, kRelaxed);
  if (resting) g_report.resting.fetch_add(1, kRelaxed);
  using namespace std::chrono;
  const int64_t now = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
  int64_t since = g_report.since.load(kRelaxed);
  if (now - since < 1000 || !g_report.since.compare_exchange_strong(since, now, kRelaxed)) return;
  const double seconds = double(now - since) / 1000.0;
  const double steps = g_report.steps.exchange(0, kRelaxed);
  const double bodies = g_report.bodies.exchange(0, kRelaxed);
  const double counted_bodies = g_report.counted.exchange(0, kRelaxed);
  const double resting_bodies = g_report.resting.exchange(0, kRelaxed);
  if (since == 0 || bodies == 0 || steps == 0) return;  // the first report only starts the clock
  REXLOG_INFO("Physics rest: {:.0f} steps a second, {:.1f} counted, {:.1f} bodies a step, {:.1f} % of them resting",
              steps / seconds, steps / seconds * counted_bodies / bodies, bodies / steps, 100.0 * resting_bodies / bodies);
}

uint32_t Load(const uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<uint32_t>(base + address); }

// Whether this frame's physics step is one of the console's 30 a second.
bool ConsoleStep(const uint8_t* base, uint32_t clock) {
  if (!clock) return true;
  const float seconds = rex::memory::load_and_swap<float>(base + clock + kFrameSeconds);
  // Nearly the console's frame or a longer one: every step, as the game does it. Nonsense isn't ours to correct.
  if (!(seconds > 0.0f) || seconds * 30.0f > 0.95f) return true;
  const uint64_t end = Load(base, clock + kTicks);
  const uint64_t length = uint64_t(seconds * 8192.0f);  // cut, as the clock does it: the frames join without a gap
  if (length > end) return true;
  return (end - length) * 30 / 8192 != end * 30 / 8192;
}

}  // namespace

extern "C" void __imp__sub_833CE880(PPCContext& __restrict ctx, uint8_t* base);

// r3 = the body's 14 bytes, r4 = its motion (+56 which properties), r5 = the motions' properties. Its answer: -1 when the
// body has rested long enough, else 0.
REX_HOOK_RAW(sub_833CE880) {
  const uint32_t clock = Load(base, kClockPointer);
  const bool count = !REXCVAR_GET(fix_physics_rest) || ConsoleStep(base, clock);
  const uint32_t checks = base[ctx.r3.u32 + kChecksAtRest];
  if (REXCVAR_GET(log_physics_rest) && checks != kNeverRests) {
    Note(clock ? Load(base, clock + kFrames) : 0, count, checks != 0);
  }
  if (count) {
    __imp__sub_833CE880(ctx, base);
    return;
  }
  const uint32_t kind = rex::memory::load_and_swap<uint16_t>(base + ctx.r4.u32 + 56);
  const uint32_t passes = base[ctx.r5.u32 + 64 * kind + 56];
  ctx.r3.s64 = checks != kNeverRests && checks > 4 * passes ? -1 : 0;
}
