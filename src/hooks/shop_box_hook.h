// The run's shop on the Academy's own shop stands (shop_box_hook.cpp). On the game's thread.

#pragma once

#include <cstdint>

namespace superchargersrecomp {

// Whether at least one stand sells for the run: the shop keeper needs no page of his own then.
bool ShopOnStands();

// The hub is gone.
void ShopStandsGone();

// Once a frame: a buy window of the game's that never got its answer doesn't outlive the hub.
void ShopWindowFrame(uint8_t* base);

}  // namespace superchargersrecomp
