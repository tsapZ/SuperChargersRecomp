#include "game/boom_packs.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <system_error>
#include <tuple>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace superchargersrecomp::packs {
namespace {

constexpr std::string_view kAnyHeader = "SuperChargers packs ";  // then the version of the file
constexpr std::string_view kHeader = "SuperChargers packs 1";
constexpr size_t kMostText = 64 * 1024;

uint32_t Crc32(std::string_view text) {
  uint32_t crc = 0xFFFFFFFF;
  for (const unsigned char c : text) {
    crc ^= c;
    for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (crc & 1 ? 0xEDB88320u : 0u);
  }
  return ~crc;
}

std::string SumLine(std::string_view text) {
  char line[24];
  std::snprintf(line, sizeof(line), "sum %08X\n", unsigned(Crc32(text)));
  return line;
}

// The text without its last line, when that is the right sum of it.
std::optional<std::string_view> Body(std::string_view text) {
  if (text.size() < 2 || text.size() > kMostText || text.back() != '\n') return std::nullopt;
  const size_t cut = text.rfind('\n', text.size() - 2);
  if (cut == std::string_view::npos) return std::nullopt;
  const std::string_view body = text.substr(0, cut + 1);
  if (text.substr(cut + 1) != SumLine(body)) return std::nullopt;
  return body;
}

// Whole and written by us, whatever list or version it is of.
bool Ours(std::string_view text) {
  const auto body = Body(text);
  return body && body->starts_with(kAnyHeader);
}

// "<word> <number> <number>": the numbers behind the word, all of the line used.
template <size_t N>
bool Numbers(std::string_view line, std::string_view word, uint32_t (&out)[N]) {
  if (!line.starts_with(word)) return false;
  line.remove_prefix(word.size());
  for (uint32_t& value : out) {
    if (!line.starts_with(' ')) return false;
    line.remove_prefix(1);
    const auto [end, error] = std::from_chars(line.data(), line.data() + line.size(), value);
    if (error != std::errc()) return false;
    line.remove_prefix(size_t(end - line.data()));
  }
  return line.empty();
}

size_t Pick(size_t count, std::mt19937& random) { return std::uniform_int_distribution<size_t>(0, count - 1)(random); }

std::filesystem::path With(const std::filesystem::path& file, const char* ending) {
  std::filesystem::path out = file;
  out += ending;
  return out;
}

enum class Found { kMissing, kClosed, kText };

Found ReadAll(const std::filesystem::path& file, std::string& text) {
  std::error_code ec;
  const auto status = std::filesystem::status(file, ec);
  if (status.type() == std::filesystem::file_type::not_found) return Found::kMissing;
  if (ec || !std::filesystem::is_regular_file(status)) return Found::kClosed;
  std::ifstream in(file, std::ios::binary);
  if (!in) return Found::kClosed;
  text.assign(kMostText + 1, '\0');
  in.read(text.data(), std::streamsize(text.size()));
  if (in.bad()) return Found::kClosed;
  text.resize(size_t(in.gcount()));
  return Found::kText;
}

// To the disk and not only to the system's memory, so that a power cut after the rename can't leave a file of zeros. The same as
// the shared library's portal/flush_to_disk.h; written here so that this file and its test need nothing else.
bool WriteThrough(const std::filesystem::path& file, std::string_view text) {
#ifdef _WIN32
  std::FILE* out = nullptr;
  if (_wfopen_s(&out, file.c_str(), L"wb") != 0) out = nullptr;
#else
  std::FILE* out = std::fopen(file.c_str(), "wb");
#endif
  if (!out) return false;
  bool good = std::fwrite(text.data(), 1, text.size(), out) == text.size() && std::fflush(out) == 0;
#ifdef _WIN32
  good = good && _commit(_fileno(out)) == 0;
#else
  good = good && fsync(fileno(out)) == 0;
#endif
  return std::fclose(out) == 0 && good;
}

// Moves `from` to the first free one of <file><ending>, <file><ending>.2, .3 and so on. True as well when there is no `from`.
bool MoveAside(const std::filesystem::path& from, const std::filesystem::path& file, const std::string& ending) {
  std::error_code ec;
  if (std::filesystem::symlink_status(from, ec).type() == std::filesystem::file_type::not_found) return true;
  for (int number = 1; number < 1000; ++number) {
    const auto to = With(file, (number == 1 ? ending : ending + "." + std::to_string(number)).c_str());
    if (std::filesystem::symlink_status(to, ec).type() != std::filesystem::file_type::not_found) continue;
    std::filesystem::rename(from, to, ec);
    return !ec;
  }
  return false;
}

// Missing, or a file with the owner's right to write.
bool MayChange(const std::filesystem::path& file) {
  std::error_code ec;
  const auto status = std::filesystem::status(file, ec);
  if (status.type() == std::filesystem::file_type::not_found) return true;
  return !ec && std::filesystem::is_regular_file(status) &&
         (status.permissions() & std::filesystem::perms::owner_write) != std::filesystem::perms::none;
}

}  // namespace

void Shelf::Add(uint32_t item, uint32_t amount) {
  if (!amount) return;
  uint32_t& now = items[item];
  now = std::min(kMost, now + std::min(kMost, amount));
}

uint32_t Shelf::Remove(uint32_t item, uint32_t amount) {
  const auto it = items.find(item);
  if (it == items.end()) return 0;
  const uint32_t gone = std::min(it->second, amount);
  it->second -= gone;
  if (!it->second) items.erase(it);
  return gone;
}

uint32_t Shelf::Amount(uint32_t item) const {
  const auto it = items.find(item);
  return it == items.end() ? 0 : it->second;
}

void Shelf::Take(const std::vector<Card>& cards, const std::vector<Product>& products) {
  for (const Card& card : cards) {
    const bool boost = std::any_of(products.begin(), products.end(), [&](const Product& p) { return p.item == card.item && p.boost; });
    if (boost) {
      Add(card.item, card.amount);
    } else if (!Amount(card.item)) {
      Add(card.item, 1);
    }
  }
}

std::vector<Card> Draw(const Pack& pack, const std::vector<Product>& products, const std::vector<Period>& periods, Shelf& shelf,
                       std::mt19937& random) {
  std::vector<const Product*> fits;
  for (const Product& product : products) {
    if (product.amount && (product.boost || !pack.boosts_only)) fits.push_back(&product);
  }
  std::vector<Card> cards;
  if (fits.empty() || pack.cards <= 0) return cards;

  const auto draw = [&](int rarity, bool part) {
    // The rarity asked for, else the next lower one that has something, else the lowest there is.
    int best = -1, lowest = fits.front()->rarity;
    for (const Product* p : fits) {
      if (p->rarity <= rarity) best = std::max(best, p->rarity);
      lowest = std::min(lowest, p->rarity);
    }
    if (best < 0) best = lowest;
    part = part && std::any_of(fits.begin(), fits.end(), [&](const Product* p) { return p->rarity == best && !p->boost; });
    std::vector<const Product*> all, other;
    for (const Product* p : fits) {
      if (p->rarity != best || (part && p->boost)) continue;
      all.push_back(p);
      // No card twice in one pack while there is another one of this rarity.
      if (std::none_of(cards.begin(), cards.end(), [&](const Card& c) { return c.item == p->item; })) other.push_back(p);
    }
    const auto& from = other.empty() ? all : other;
    const Product& p = *from[Pick(from.size(), random)];
    const bool had = shelf.Amount(p.item) || std::any_of(cards.begin(), cards.end(), [&](const Card& c) { return c.item == p.item; });
    cards.push_back({p.item, p.amount, p.rarity, !p.boost && had});
  };

  for (const int rarity : pack.guaranteed) {
    if (int(cards.size()) < pack.cards) draw(rarity, true);
  }
  int usual = 0;
  std::vector<Period> due;
  for (const Period& period : periods) {
    if (period.is_default) {
      usual = period.rarity;
    } else if (period.max > 0) {
      due.push_back(period);
    }
  }
  std::sort(due.begin(), due.end(), [](const Period& a, const Period& b) { return a.rarity > b.rarity; });
  while (int(cards.size()) < pack.cards) {
    int rarity = usual;
    bool found = false;
    for (const Period& period : due) {
      // `wait` counts this card too. Between min and max every place is as likely as the others: 1 of what is left.
      const int wait = ++shelf.waits[period.rarity];
      if (found || wait < period.min) continue;
      const int left = std::max(1, period.max - wait + 1);
      if (Pick(size_t(left), random) != 0) continue;
      rarity = period.rarity;
      shelf.waits[period.rarity] = 0;
      found = true;
    }
    draw(rarity, false);
  }
  std::stable_sort(cards.begin(), cards.end(), [](const Card& a, const Card& b) { return a.rarity < b.rarity; });
  return cards;
}

std::string ToText(const Shelf& shelf, uint32_t item_count) {
  std::string text(kHeader);
  text += "\nlist " + std::to_string(item_count) + "\n";
  for (const auto& [rarity, cards] : shelf.waits) text += "wait " + std::to_string(rarity) + " " + std::to_string(cards) + "\n";
  for (const auto& [item, amount] : shelf.items) text += "item " + std::to_string(item) + " " + std::to_string(amount) + "\n";
  return text + SumLine(text);
}

std::optional<Shelf> FromText(std::string_view text, uint32_t item_count) {
  const auto body = Body(text);
  if (!body) return std::nullopt;
  Shelf shelf;
  size_t number = 0;
  for (std::string_view rest = *body; !rest.empty(); ++number) {
    const size_t end = rest.find('\n');
    const std::string_view line = rest.substr(0, end);
    rest.remove_prefix(end + 1);
    uint32_t one[1], two[2];
    if (number == 0) {
      if (line != kHeader) return std::nullopt;
    } else if (number == 1) {
      if (!Numbers(line, "list", one) || one[0] != item_count) return std::nullopt;
    } else if (Numbers(line, "wait", two)) {
      if (two[0] > 255 || two[1] > 1000000 || !shelf.waits.emplace(int(two[0]), int(two[1])).second) return std::nullopt;
    } else if (Numbers(line, "item", two)) {
      if (two[0] >= item_count || !two[1] || two[1] > Shelf::kMost || !shelf.items.emplace(two[0], two[1]).second) return std::nullopt;
    } else {
      return std::nullopt;
    }
  }
  if (number < 2) return std::nullopt;
  return shelf;
}

Loaded Load(const std::filesystem::path& file, uint32_t item_count, Shelf& shelf) {
  shelf = {};
  std::string text;
  const Found found = ReadAll(file, text);
  if (found == Found::kClosed) return Loaded::kUnreadable;
  if (found == Found::kText) {
    if (auto read = FromText(text, item_count)) {
      shelf = std::move(*read);
      return Loaded::kRead;
    }
    if (Ours(text)) return Loaded::kOtherList;
    if (!MoveAside(file, file, ".damaged")) return Loaded::kUnreadable;
  }
  const Found before = ReadAll(With(file, ".bak"), text);
  if (before == Found::kClosed) return Loaded::kUnreadable;
  if (before == Found::kText) {
    if (auto read = FromText(text, item_count)) {
      shelf = std::move(*read);
      return Loaded::kFromBackup;
    }
    if (Ours(text)) return Loaded::kOtherList;
  }
  return found == Found::kMissing && before == Found::kMissing ? Loaded::kNew : Loaded::kDamaged;
}

bool Save(const std::filesystem::path& file, const Shelf& shelf, uint32_t item_count) {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  const std::filesystem::path fresh = With(file, ".tmp");
  if (!WriteThrough(fresh, ToText(shelf, item_count))) return false;
  // The old version moves away first, so one of the two is always whole. Without an old one there is nothing to keep.
  std::error_code kept;
  if (std::filesystem::exists(file, ec)) std::filesystem::rename(file, With(file, ".bak"), kept);
  if (kept) return false;
  std::error_code moved;
  std::filesystem::rename(fresh, file, moved);
  if (!moved) return true;
  std::filesystem::rename(With(file, ".bak"), file, ec);
  return false;
}

bool CanWrite(const std::filesystem::path& file) {
  // A write-protected file could still be moved to .bak once, but the .bak could not be replaced the next time.
  if (!MayChange(file) || !MayChange(With(file, ".bak"))) return false;
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  const std::filesystem::path fresh = With(file, ".tmp");
  if (!WriteThrough(fresh, kHeader)) return false;
  return std::filesystem::remove(fresh, ec);
}

bool SetAside(const std::filesystem::path& file) {
  // The newer of the two first, so that it gets the lower number.
  return MoveAside(file, file, ".old") && MoveAside(With(file, ".bak"), file, ".old");
}

}  // namespace superchargersrecomp::packs
