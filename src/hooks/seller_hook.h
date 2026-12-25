// The shop character in the Academy (seller_hook.cpp): only in a Soul Gem run with the shop, behind run_seller, off by default.
// On the game's thread.

#pragma once

#include <cstdint>
#include <string>

namespace superchargersrecomp {

// Once a frame for every player (where_hook.cpp, sub_82F949B8): the level and the player's number, 0 for player 1.
void SellerFrame(const std::string& level, uint32_t player);

// Whether there is a run that has him (three settings, nothing else).
bool SellerWanted();

}  // namespace superchargersrecomp
