// The symbols that float over characters and things are left out while the photo mode is open: photo_marks_hook.cpp.

#pragma once

#include <cstdint>

namespace superchargersrecomp {

// The mode has just opened: finds the symbols' effects among the files the game has loaded. Reads only, a few milliseconds.
void BeginPhotoMarks(uint8_t* base);

// It has closed.
void EndPhotoMarks();

}  // namespace superchargersrecomp
