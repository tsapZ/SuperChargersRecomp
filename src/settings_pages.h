#pragma once

// The pages of the settings menu (F4 / Back + RB, skylanders-portal's settings_menu): graphics with
// presets, frame rate, game, portal, controls, and the full developer list.

#include <functional>
#include <vector>

#include "portal_rex/settings_menu.h"

namespace superchargersrecomp {

// `open_all_settings` opens the SDK's list of every setting (the former F4 overlay). `title_update`: the game plays with its
// title update, so what only the update has gets its row (Extras > Boom 5000 packs).
std::vector<skylanders::SettingsPage> BuildSettingsPages(std::function<void()> open_all_settings, bool title_update);

}  // namespace superchargersrecomp
