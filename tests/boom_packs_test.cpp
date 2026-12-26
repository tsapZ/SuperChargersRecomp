// Tests for game/boom_packs.cpp, without the game: the draw's counts, guarantees and periods, and what happens with a cut-off, an
// empty, a changed or a foreign file. Not part of the game's build. From a developer prompt in the repository's folder:
//   cl /std:c++20 /EHsc /W4 /Isrc tests\boom_packs_test.cpp src\game\boom_packs.cpp && boom_packs_test

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "game/boom_packs.h"

using namespace superchargersrecomp::packs;

namespace {

int g_failed = 0;

#define CHECK(what)                                             \
  do {                                                          \
    if (!(what)) {                                              \
      std::printf("FAILED line %d: %s\n", __LINE__, #what);     \
      ++g_failed;                                               \
    }                                                           \
  } while (0)

constexpr uint32_t kItems = 60;

// Made up, in the shape of the game's: boosts of every rarity, parts from 3 up.
std::vector<Product> Products() {
  std::vector<Product> out;
  for (uint32_t k = 0; k < 6; ++k) {
    for (int rarity = 0; rarity < 6; ++rarity) out.push_back({k, rarity % 3 == 2 ? 10u : 5u, rarity, true});
  }
  for (uint32_t item = 10; item < kItems; ++item) out.push_back({item, 1, 3 + int(item % 3), false});
  return out;
}

const std::vector<Period> kPeriods = {{0, true, 0, 0}, {1, false, 1, 5}, {2, false, 10, 30}, {3, false, 5, 10}, {4, false, 8, 15}, {5, false, 50, 100}};
const Pack kSmall{3, true, {1}};
const Pack kMiddle{8, false, {3, 3, 4, 4, 5}};
const Pack kBig{17, false, {2, 3, 3, 3, 3, 4, 4, 4, 5, 5}};

void DrawTest() {
  const auto products = Products();
  std::mt19937 random(5000);
  for (const Pack* pack : {&kSmall, &kMiddle, &kBig}) {
    Shelf shelf;
    for (int round = 0; round < 500; ++round) {
      const Shelf before = shelf;
      const auto cards = Draw(*pack, products, kPeriods, shelf, random);
      CHECK(int(cards.size()) == pack->cards);
      CHECK(shelf.items == before.items);  // only Take puts cards in
      for (int rarity = 0; rarity < 6; ++rarity) {
        const auto wanted = std::count(pack->guaranteed.begin(), pack->guaranteed.end(), rarity);
        CHECK(std::count_if(cards.begin(), cards.end(), [&](const Card& c) { return c.rarity == rarity; }) >= wanted);
      }
      for (size_t k = 0; k < cards.size(); ++k) {
        const bool boost = cards[k].item < 10;
        CHECK(boost || !pack->boosts_only);
        const bool twice = std::any_of(cards.begin(), cards.begin() + ptrdiff_t(k), [&](const Card& c) { return c.item == cards[k].item; });
        CHECK(cards[k].duplicate == (!boost && (before.Amount(cards[k].item) || twice)));
        CHECK(!k || cards[k - 1].rarity <= cards[k].rarity);
      }
      shelf.Take(cards, products);
      for (const auto& [item, amount] : shelf.items) CHECK(item < 10 || amount == 1);
    }
  }
}

// The free cards keep to the periods: after one of a rarity the next comes min to max cards later at the latest; a rarer card may
// take its place, so only the rarest has to be exact.
void PeriodTest() {
  const auto products = Products();
  const Pack one{1, false, {}};
  std::mt19937 random(7);
  Shelf shelf;
  int since = 0, seen = 0;
  for (int card = 0; card < 20000; ++card) {
    ++since;
    const auto cards = Draw(one, products, kPeriods, shelf, random);
    if (cards.size() != 1 || cards[0].rarity != 5) continue;
    CHECK(since >= 50 && since <= 100);
    since = 0;
    ++seen;
  }
  CHECK(seen > 220 && seen < 320);  // 20000 / 75 = 267
}

void OddDataTest() {
  std::mt19937 random(1);
  Shelf shelf;
  CHECK(Draw(kBig, {}, kPeriods, shelf, random).empty());
  // Only one part in the game's data: the pack is full anyway, the first is new and the others are duplicates.
  const auto cards = Draw(kMiddle, {{3, 1, 2, false}}, {}, shelf, random);
  CHECK(cards.size() == 8);
  CHECK(std::count_if(cards.begin(), cards.end(), [](const Card& c) { return c.duplicate; }) == 7);
  CHECK(Draw(kSmall, {{3, 1, 2, false}}, kPeriods, shelf, random).empty());  // boosts only, and there is none
}

Shelf Sample() {
  Shelf shelf;
  shelf.Add(3, 15);
  shelf.Add(20, 1);
  shelf.waits = {{1, 2}, {5, 49}};
  return shelf;
}

void TextTest() {
  const std::string text = ToText(Sample(), kItems);
  const auto back = FromText(text, kItems);
  CHECK(back && *back == Sample());
  CHECK(FromText(ToText({}, kItems), kItems) == Shelf{});
  for (size_t length = 0; length < text.size(); ++length) CHECK(!FromText(text.substr(0, length), kItems));  // cut off anywhere
  for (size_t at = 0; at < text.size(); ++at) {
    std::string other = text;
    other[at] ^= 1;
    CHECK(!FromText(other, kItems));
  }
  CHECK(!FromText(text, kItems + 1));                 // another version of the game's list
  CHECK(!FromText(text + "item 4 1\n", kItems));
  CHECK(!FromText(std::string(3000, '\0'), kItems));  // a file of zeros after a power cut
  CHECK(!FromText("\n", kItems));
  CHECK(!FromText("[Settings]\nvolume=3\n", kItems));
}

void Put(const std::filesystem::path& file, const std::string& text) {
  std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

std::string Get(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

void FileTest() {
  namespace fs = std::filesystem;
  const fs::path folder = fs::temp_directory_path() / "boom_packs_test";
  fs::remove_all(folder);
  const fs::path file = folder / "boom5000" / "slot_0.txt";
  const fs::path backup = folder / "boom5000" / "slot_0.txt.bak", damaged = folder / "boom5000" / "slot_0.txt.damaged";
  Shelf shelf;
  CHECK(Load(file, kItems, shelf) == Loaded::kNew);
  CHECK(shelf == Shelf{});

  const Shelf first = Sample();
  Shelf second = first;
  CHECK(second.Remove(3, 4) == 4);
  CHECK(second.Remove(20, 9) == 1);
  CHECK(second.Amount(20) == 0 && second.Amount(3) == 11);
  CHECK(Save(file, first, kItems));
  CHECK(Load(file, kItems, shelf) == Loaded::kRead && shelf == first);
  CHECK(Save(file, second, kItems));
  CHECK(Load(file, kItems, shelf) == Loaded::kRead && shelf == second);

  // Cut off, empty and foreign: the version before it counts, and the file is kept aside.
  const std::string whole = Get(file);
  for (const std::string& bad : {whole.substr(0, whole.size() / 2), std::string(), std::string("not ours\n")}) {
    Put(file, bad);
    CHECK(Load(file, kItems, shelf) == Loaded::kFromBackup && shelf == first);
    CHECK(Get(damaged) == bad);
    CHECK(!fs::exists(file));
  }
  Put(file, "");
  Put(backup, "x");
  CHECK(Load(file, kItems, shelf) == Loaded::kDamaged && shelf == Shelf{});

  // Something in the way that can't be opened: say so, change nothing.
  fs::remove_all(folder);
  fs::create_directories(file);
  CHECK(Load(file, kItems, shelf) == Loaded::kUnreadable);
  CHECK(fs::is_directory(file));

  // A new game in the slot.
  fs::remove_all(folder);
  CHECK(Save(file, first, kItems) && Save(file, second, kItems));
  SetAside(file);
  CHECK(Load(file, kItems, shelf) == Loaded::kNew);
  CHECK(FromText(Get(folder / "boom5000" / "slot_0.txt.old"), kItems) == second);
  fs::remove_all(folder);
}

}  // namespace

int main() {
  DrawTest();
  PeriodTest();
  OddDataTest();
  TextTest();
  FileTest();
  std::printf(g_failed ? "%d checks failed\n" : "all good\n", g_failed);
  return g_failed ? 1 : 0;
}
