#pragma once

// The parts of src/hooks/old_actor_hook.cpp that only read and move bytes, for the tests: the records of the game's .igz
// files (version 9, big-endian; each record: tag, count, length, start of its data) and the actor's fields.

#include <cstdint>
#include <cstring>

namespace superchargersrecomp {

constexpr uint32_t kDiscActorSize = 0x1A8;  // CActor in the disc's game; 0x1AC in title update 5

inline uint32_t FileWord(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

// How large the class `name` was for the program that wrote the file: the name's place in the TMET record (the class
// names, each from an even offset) is its place in MTSZ (the sizes). 0 when the file doesn't have it.
inline uint32_t FileClassSize(const uint8_t* records, uint32_t count, const char* name) {
  constexpr uint32_t kNames = 0x54454D54, kSizes = 0x5A53544D;  // "TMET", "MTSZ", backwards in the file
  const uint8_t* names = nullptr;
  const uint8_t* sizes = nullptr;
  uint32_t names_count = 0, sizes_count = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t tag = FileWord(records), data = FileWord(records + 12);
    if (tag == kNames) {
      names = records + data;
      names_count = FileWord(records + 4);
    } else if (tag == kSizes) {
      sizes = records + data;
      sizes_count = FileWord(records + 4);
    }
    records += FileWord(records + 8);
  }
  if (!names || !sizes) return 0;
  for (uint32_t i = 0; i < names_count && i < sizes_count; ++i) {
    const char* const text = reinterpret_cast<const char*>(names);
    if (std::strcmp(text, name) == 0) return FileWord(sizes + 4 * i);
    names += (std::strlen(text) + 2) & ~size_t(1);  // its zero, and on to the next even offset
  }
  return 0;
}

// The places in an RVTB record: the steps between them in words, as groups of three bits, the lower half of each byte
// first, the fourth bit when the number goes on (the game's sub_824EEEE8). A place: the section in the top five bits.
class ObjectPlaces {
 public:
  ObjectPlaces(const uint8_t* data, uint32_t count) : data_(data), left_(count) {}
  bool Next(uint32_t* place) {
    if (!left_) return false;
    --left_;
    uint32_t step = 0;
    for (int shift = 0;; shift += 3) {
      const uint32_t part = high_ ? *data_++ >> 4 : *data_ & 0xFu;
      high_ = !high_;
      step |= (part & 7) << shift;
      if (!(part & 8)) break;
    }
    *place = last_ += step * 4;
    return true;
  }

 private:
  const uint8_t* data_;
  uint32_t left_;
  uint32_t last_ = 0;
  bool high_ = false;
};

// The disc's four words from +0x194 one word on, an empty _progressionComponentHandle before them (old_actor_hook.cpp).
inline void MoveActorFields(uint8_t* actor) {
  std::memmove(actor + 0x198, actor + 0x194, 0x10);
  std::memset(actor + 0x194, 0, 4);
}

}  // namespace superchargersrecomp
