#pragma once

// The Boom 5000's packs without Xbox Live (issue #27): which cards a pack gives, and the small file with the cards a save slot owns.
// Plain C++ without the game or ReXGlue, so tests/boom_packs_test.cpp can check it alone; hooks/boom5000_hook.cpp is the game's side.
//
// The guaranteed rarities, the card counts and the periods ("one card of this rarity every min to max cards") are the game's own
// data. How its server drew the cards is not in the game, so the rule here is ours: the guaranteed cards first, then for every other
// card the rarest one that is due, each rarity coming back after a random number of cards within its period.

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace superchargersrecomp::packs {

// An item is its place in the game's marketplace list; the amount is 1 for a vehicle part, 3, 5 or 10 for a boost.
struct Product {
  uint32_t item = 0;
  uint32_t amount = 1;
  int rarity = 0;
  bool boost = false;
};

struct Pack {
  int cards = 0;
  bool boosts_only = false;
  std::vector<int> guaranteed;
};

struct Period {
  int rarity = 0;
  bool is_default = false;
  int min = 0, max = 0;
};

struct Card {
  uint32_t item = 0;
  uint32_t amount = 1;
  int rarity = 0;
  bool duplicate = false;  // a vehicle part that was owned already; the game pays Gearbits for it
};

// What one save slot owns.
struct Shelf {
  static constexpr uint32_t kMost = 9999;  // of one item

  std::map<uint32_t, uint32_t> items;  // item -> amount, never 0
  std::map<int, int> waits;            // rarity -> cards without it since the last one

  void Add(uint32_t item, uint32_t amount);
  // Up to `amount` of it; how many went.
  uint32_t Remove(uint32_t item, uint32_t amount);
  uint32_t Amount(uint32_t item) const;
  // Boosts by their amount, a vehicle part once.
  void Take(const std::vector<Card>& cards, const std::vector<Product>& products);

  bool operator==(const Shelf&) const = default;
};

// The cards of one pack, the rarest last. Changes only shelf.waits. Empty when nothing fits. The packs' own text promises vehicle
// parts ("Guarantees: 3 Rare Parts") while the data only has rarities, which boosts have too: so a guaranteed card is a part wherever
// the pack may hold parts and there is one of that rarity.
std::vector<Card> Draw(const Pack& pack, const std::vector<Product>& products, const std::vector<Period>& periods, Shelf& shelf,
                       std::mt19937& random);

// The file's text and back. `item_count` is the length of the game's list: with another list the numbers would mean other items.
// Nothing for a cut-off, changed, empty or foreign text.
std::string ToText(const Shelf& shelf, uint32_t item_count);
std::optional<Shelf> FromText(std::string_view text, uint32_t item_count);

enum class Loaded { kRead, kFromBackup, kNew, kDamaged, kUnreadable, kOtherList };

// Reads `file`, or the version before it (<file>.bak) when it is missing or damaged. A file nobody can read as ours is moved to
// <file>.damaged (.damaged.2 and so on when there is one already), never overwritten. The caller must not write after these two:
//   kUnreadable: it is there but can't be opened now.
//   kOtherList: it is whole, but of a game with another number of items or of another version of this file. It stays as it is.
Loaded Load(const std::filesystem::path& file, uint32_t item_count, Shelf& shelf);
// Writes <file>.tmp through to the disk, keeps the old one as <file>.bak and moves the new one there. False when it did not get there.
bool Save(const std::filesystem::path& file, const Shelf& shelf, uint32_t item_count);
// Would Save get there? False for a write-protected file or folder and a full disk. Changes nothing (it writes <file>.tmp and removes it).
bool CanWrite(const std::filesystem::path& file);
// For a new game in a slot whose old game was deleted: the old parts go to <file>.old (.old.2 and so on when there is one already).
// False when one of them could not be moved: it still belongs to the old game then.
bool SetAside(const std::filesystem::path& file);

}  // namespace superchargersrecomp::packs
