#pragma once

// A question mark in the Soul Gems while they bring random Skylanders (gem_mark_hook.cpp).

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace superchargersrecomp {

// The disc's files, for the question mark. Before the game runs.
void InstallGemMark(const std::filesystem::path& rom_dir);

// Once a frame on the game's thread, in a level (where_hook.cpp).
void GemMarkFrame(uint8_t* base);

// The game's tracker of a Skylander's Soul Gem (its catalog name), this game's own before an older one; 0: none loaded.
uint32_t GemTrackerOf(const uint8_t* base, std::string_view skylander);

}  // namespace superchargersrecomp
