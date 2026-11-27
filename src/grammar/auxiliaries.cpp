/**
 * @file auxiliaries.cpp
 * @brief Auxiliary verb entries for inflection analysis
 */

#include "auxiliaries.h"

#include <algorithm>
#include <utility>

#include "auxiliary_generator.h"
#include "core/utf8_constants.h"

namespace suzume::grammar {

const std::vector<AuxiliaryEntry>& getAuxiliaries() {
  static const std::vector<AuxiliaryEntry> kAuxiliaries = generateAllAuxiliaries();
  return kAuxiliaries;
}

namespace {

// Entries grouped by final codepoint, each group in table order.
struct AuxiliaryIndex {
  std::vector<char32_t> last_chars;
  std::vector<const AuxiliaryEntry*> entries;
};

const AuxiliaryIndex& auxiliaryIndex() {
  static const AuxiliaryIndex kIndex = [] {
    std::vector<std::pair<char32_t, const AuxiliaryEntry*>> keyed;
    for (const auto& entry : getAuxiliaries()) {
      keyed.emplace_back(utf8::decodeLastChar(entry.surface), &entry);
    }
    std::stable_sort(keyed.begin(), keyed.end(),
                     [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });
    AuxiliaryIndex index;
    for (const auto& [last_char, entry] : keyed) {
      index.last_chars.push_back(last_char);
      index.entries.push_back(entry);
    }
    return index;
  }();
  return kIndex;
}

}  // namespace

AuxiliaryRange getAuxiliariesEndingWith(char32_t last_char) {
  const auto& index = auxiliaryIndex();
  const auto [first, last] = std::equal_range(index.last_chars.begin(), index.last_chars.end(), last_char);
  return {index.entries.data() + (first - index.last_chars.begin()), static_cast<size_t>(last - first)};
}

}  // namespace suzume::grammar
