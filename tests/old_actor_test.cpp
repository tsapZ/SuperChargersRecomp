// Tests for game/old_actor.h, without the game: a class's size from a file's records, the packed places, the moved fields. Not part of
// the game's build. From a developer prompt in the repository's folder:
//   cl /std:c++20 /EHsc /W4 /Isrc tests\old_actor_test.cpp && old_actor_test
// With <file.igz> it prints what the hook would find in a real file: the actors' places and their last words after the move (the games'
// files stay out of the repository).

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "game/old_actor.h"

using namespace superchargersrecomp;

namespace {

int g_failed = 0;

#define CHECK(what)                                         \
  do {                                                      \
    if (!(what)) {                                          \
      std::printf("FAILED line %d: %s\n", __LINE__, #what); \
      ++g_failed;                                           \
    }                                                       \
  } while (0)

void Add32(std::vector<uint8_t>& d, uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) d.push_back(uint8_t(v >> s));
}

void AddRecord(std::vector<uint8_t>& d, const char* tag, uint32_t count, std::vector<uint8_t> data) {
  while (data.size() % 4) data.push_back(0);
  for (int i = 3; i >= 0; --i) d.push_back(uint8_t(tag[i]));
  Add32(d, count);
  Add32(d, uint32_t(16 + data.size()));
  Add32(d, 16);
  d.insert(d.end(), data.begin(), data.end());
}

std::vector<uint8_t> Records(uint32_t actor_size) {
  std::vector<uint8_t> d, sizes;
  // "igName" ends on an odd offset with its zero and gets one more; "CEntity" doesn't.
  const char names[] = "igName\0\0CEntity\0CActor\0";
  AddRecord(d, "TMET", 3, std::vector<uint8_t>(names, names + sizeof(names)));
  Add32(sizes, 8);
  Add32(sizes, 0x70);
  Add32(sizes, actor_size);
  AddRecord(d, "MTSZ", 3, sizes);
  return d;
}

int ShowFile(const char* path) {
  std::ifstream f(path, std::ios::binary);
  const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
  if (d.size() < 0x800 || FileWord(d.data() + 4) != 9) return 1;
  const uint32_t count = FileWord(d.data() + 0x10), records = FileWord(d.data() + 0x18);
  const uint32_t size = FileClassSize(d.data() + records, count, "CActor");
  std::printf("CActor 0x%X\n", size);
  // The class's place in TMET: an object's first word in the file.
  uint32_t actor = ~0u;
  const uint8_t *r = d.data() + records, *objects = nullptr;
  for (uint32_t i = 0; i < count; ++i, r += FileWord(r + 8)) {
    if (FileWord(r) == 0x42545652) objects = r;
    if (FileWord(r) != 0x54454D54) continue;
    const char* name = reinterpret_cast<const char*>(r + FileWord(r + 12));
    for (uint32_t k = 0; k < FileWord(r + 4); ++k, name += (std::strlen(name) + 2) & ~size_t(1)) {
      if (!std::strcmp(name, "CActor")) actor = k;
    }
  }
  if (!objects) return 1;
  ObjectPlaces places(objects + FileWord(objects + 12), FileWord(objects + 4));
  for (uint32_t place = 0; places.Next(&place);) {
    const uint32_t section = FileWord(d.data() + 0x14 + 16 * (1 + (place >> 27)) + 4);
    std::vector<uint8_t> o(d.begin() + section + (place & 0x07FFFFFF), d.end());
    if (FileWord(o.data()) != actor) continue;
    if (size == kDiscActorSize) MoveActorFields(o.data());
    std::printf("at %X:", place);
    for (uint32_t at = 0x190; at < 0x1AC; at += 4) std::printf(" %08X", FileWord(o.data() + at));
    std::printf("\n");
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1) return ShowFile(argv[1]);
  const auto disc = Records(kDiscActorSize), update = Records(0x1AC);
  CHECK(FileClassSize(disc.data(), 2, "CActor") == kDiscActorSize);
  CHECK(FileClassSize(update.data(), 2, "CActor") == 0x1AC);
  CHECK(FileClassSize(disc.data(), 2, "igName") == 8);
  CHECK(FileClassSize(disc.data(), 2, "CActorData") == 0);
  CHECK(FileClassSize(disc.data(), 1, "CActor") == 0);  // no sizes in the file

  // 0, 0x1C (7 words), 0x3C (8 more: two groups), and one in the second section.
  const uint8_t packed[] = {0x70, 0x18};
  ObjectPlaces places(packed, 3);
  uint32_t place = 1;
  CHECK(places.Next(&place) && place == 0);
  CHECK(places.Next(&place) && place == 0x1C);
  CHECK(places.Next(&place) && place == 0x3C);
  CHECK(!places.Next(&place));

  // The disc's actor: a list, no handle, a list, no handle, the flag; then the next object.
  std::vector<uint8_t> actor(0x194, 0xEE);
  for (uint32_t v : {0xB0000100u, 0u, 0xB0000200u, 0u, 0x01000000u, 0x8234F718u}) Add32(actor, v);
  MoveActorFields(actor.data());
  const uint32_t want[] = {0, 0xB0000100u, 0, 0xB0000200u, 0, 0x8234F718u};
  for (uint32_t i = 0; i < 6; ++i) CHECK(FileWord(actor.data() + 0x194 + 4 * i) == want[i]);
  CHECK(actor[0x193] == 0xEE);

  std::printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
  return g_failed != 0;
}
