// The photo mode's side of this game (skylanders-portal portal_rex/photo_mode.h): photo_mode_hook.cpp.

#pragma once

namespace superchargersrecomp {

// Whether the photo mode can open now: a level or the hub plays with a player in it, its time runs and its display is on
// (no pause menu, cutscene or load). UI thread; only reads.
bool PhotoModeCanOpen();

}  // namespace superchargersrecomp
