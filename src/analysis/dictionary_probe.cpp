/**
 * @file dictionary_probe.cpp
 * @brief Bounded dictionary lookups over a codepoint window
 */

#include "analysis/dictionary_probe.h"

#include <algorithm>

#include "analysis/tokenizer_utils.h"
#include "core/kana_constants.h"

namespace suzume::analysis {

bool lookupBoundEntry(const dictionary::DictionaryManager& dict_manager, const std::vector<char32_t>& codepoints,
                      size_t start, size_t end, uint32_t pos_mask, const dictionary::DictionaryEntry*& entry) {
  const auto* matches = dict_manager.boundMatchesAt(codepoints, start);
  if (matches == nullptr) {
    return false;
  }
  entry = nullptr;
  if (end > codepoints.size()) {
    return true;
  }
  const bool any_pos = (pos_mask & partOfSpeechMask(core::PartOfSpeech::Unknown)) != 0;
  // Matches keep dictionary priority order, so the first hit is the exact lookup's.
  for (const auto& match : *matches) {
    if (start + match.length == end && (any_pos || (pos_mask & partOfSpeechMask(match.entry->pos)) != 0)) {
      entry = match.entry;
      break;
    }
  }
  return true;
}

const dictionary::DictionaryEntry* lookupEntryInRange(const dictionary::DictionaryManager& dict_manager,
                                                      const std::vector<char32_t>& codepoints, size_t start, size_t end,
                                                      core::PartOfSpeech pos) {
  const dictionary::DictionaryEntry* entry = nullptr;
  if (lookupBoundEntry(dict_manager, codepoints, start, end, partOfSpeechMask(pos), entry)) {
    return entry;
  }
  return dict_manager.lookupExact(extractSubstring(codepoints, start, end), pos);
}

const dictionary::DictionaryEntry* lookupClippedInterjection(const dictionary::DictionaryManager& dict_manager,
                                                             const std::vector<char32_t>& codepoints, size_t start,
                                                             size_t end) {
  if (end <= start || end > codepoints.size() || !kana::isORowCodepoint(codepoints[end - 1])) {
    return nullptr;
  }
  return dict_manager.lookupExact(extractSubstring(codepoints, start, end) + "う", core::PartOfSpeech::Interjection);
}

std::vector<dictionary::LookupResult> lookupResultsInRange(const dictionary::DictionaryManager& dict_manager,
                                                           const std::vector<char32_t>& codepoints, size_t start,
                                                           size_t end) {
  if (const auto* matches = dict_manager.boundMatchesAt(codepoints, start)) {
    std::vector<dictionary::LookupResult> results;
    if (end <= codepoints.size()) {
      for (const auto& match : *matches) {
        if (start + match.length <= end) {
          results.push_back(match);
        }
      }
    }
    return results;
  }
  return dict_manager.lookup(extractSubstring(codepoints, start, end), 0);
}

size_t acceptedDictionaryEntryLength(const dictionary::DictionaryManager* dict_manager,
                                     const std::vector<char32_t>& codepoints, size_t start, size_t min_len,
                                     size_t max_len, core::PartOfSpeech pos, EntryAccept accept, bool longest_first) {
  if (dict_manager == nullptr || start >= codepoints.size() || min_len == 0) {
    return 0;
  }
  const size_t longest = std::min(max_len, codepoints.size() - start);
  if (longest < min_len) {
    return 0;
  }
  for (size_t step = 0; step <= longest - min_len; ++step) {
    const size_t len = longest_first ? longest - step : min_len + step;
    const auto* entry = lookupEntryInRange(*dict_manager, codepoints, start, start + len, pos);
    if (entry != nullptr && (accept == nullptr || accept(*entry))) {
      return len;
    }
  }
  return 0;
}

bool opensStandardCopulaCell(const dictionary::DictionaryManager* dict_manager, const std::vector<char32_t>& codepoints,
                             size_t pos) {
  constexpr size_t kMaxCopulaCellLength = 3;
  if (dict_manager == nullptr || pos >= codepoints.size() || (codepoints[pos] != U'だ' && codepoints[pos] != U'で')) {
    return false;
  }
  const size_t probe_end = lookaheadEnd(codepoints.size(), pos, kMaxCopulaCellLength);
  for (const auto& match : lookupResultsInRange(*dict_manager, codepoints, pos, probe_end)) {
    if (match.entry != nullptr && core::isCopulaType(match.entry->extended_pos)) {
      return true;
    }
  }
  return false;
}

}  // namespace suzume::analysis
