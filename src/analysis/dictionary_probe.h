/**
 * @file dictionary_probe.h
 * @brief Bounded dictionary lookups over a codepoint window
 */

#ifndef SUZUME_ANALYSIS_DICTIONARY_PROBE_H_
#define SUZUME_ANALYSIS_DICTIONARY_PROBE_H_

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "core/types.h"
#include "dictionary/dictionary.h"

namespace suzume::analysis {

/** The entry's lemma, or its surface when the lemma is empty. */
inline std::string_view lemmaOrSurface(const dictionary::DictionaryEntry& entry) {
  return entry.lemma.empty() ? std::string_view(entry.surface) : std::string_view(entry.lemma);
}

/**
 * @brief Selects which dictionary entry a probe takes; nullptr takes any entry
 *
 * A plain function pointer rather than a template parameter: the scan body
 * allocates a span string per step, so one instantiation per predicate put a
 * copy of that loop in every caller.
 */
using EntryAccept = bool (*)(const dictionary::DictionaryEntry&);

/**
 * @brief Binds a text to the dictionary's span memo for the enclosing scope
 *
 * The bound vector is identified by address, so it must outlive the scope
 * unchanged; no other live vector can share that address meanwhile.
 */
class BoundDictionaryText {
 public:
  BoundDictionaryText(const dictionary::DictionaryManager& dict_manager, const std::vector<char32_t>& codepoints)
      : dict_manager_(dict_manager) {
    dict_manager_.bindText(&codepoints);
  }
  ~BoundDictionaryText() { dict_manager_.bindText(nullptr); }
  BoundDictionaryText(const BoundDictionaryText&) = delete;
  BoundDictionaryText& operator=(const BoundDictionaryText&) = delete;

 private:
  const dictionary::DictionaryManager& dict_manager_;
};

/**
 * @brief Answers an exact span lookup from the bound-text memo
 *
 * @param pos_mask Bit set of admitted PartOfSpeech values; the Unknown bit admits any
 * @param entry Set to the first admitted entry spelling codepoints[start, end), or nullptr
 * @return false when @p codepoints is not the bound text, so the caller must encode the span
 */
bool lookupBoundEntry(const dictionary::DictionaryManager& dict_manager, const std::vector<char32_t>& codepoints,
                      size_t start, size_t end, uint32_t pos_mask, const dictionary::DictionaryEntry*& entry);

/**
 * @brief Length of the accepted dictionary entry spanning @p start
 *
 * Scans the spans [start, start + len] for len in [min_len, max_len], and
 * returns the first length whose entry @p accept takes. @p max_len is clamped
 * to the end of @p codepoints, so callers state the closed class's longest
 * member rather than repeating the bounds arithmetic.
 *
 * @param pos Restricts the lookup to one part of speech; Unknown accepts any
 * @param accept Called with each candidate entry; the first it takes wins
 * @param longest_first Scans longest span first instead of shortest first
 * @return the accepted length, or 0 when no span in range has one
 */
size_t acceptedDictionaryEntryLength(const dictionary::DictionaryManager* dict_manager,
                                     const std::vector<char32_t>& codepoints, size_t start, size_t min_len,
                                     size_t max_len, core::PartOfSpeech pos, EntryAccept accept, bool longest_first);

/**
 * @brief The dictionary entry whose surface is exactly codepoints[start, end)
 *
 * The single owner of the span-to-surface conversion the exact lookups share.
 * Encoding the span at the call site inlines the UTF-8 encode loop and the
 * temporary's teardown into every caller.
 *
 * @param pos Restricts the lookup to one part of speech; Unknown accepts any
 * @return the matching entry, or nullptr if the span names none
 */
const dictionary::DictionaryEntry* lookupEntryInRange(const dictionary::DictionaryManager& dict_manager,
                                                      const std::vector<char32_t>& codepoints, size_t start, size_t end,
                                                      core::PartOfSpeech pos = core::PartOfSpeech::Unknown);

/**
 * @brief The interjection that codepoints[start, end) spells with its final う
 *        clipped (ありがと, おはよ, おめでと)
 *
 * The listed greeting ends on an o-row mora plus う, so a span closing on that
 * mora is looked up with the う put back.
 *
 * @return the interjection entry, or nullptr if the span clips none
 */
const dictionary::DictionaryEntry* lookupClippedInterjection(const dictionary::DictionaryManager& dict_manager,
                                                             const std::vector<char32_t>& codepoints, size_t start,
                                                             size_t end);

/**
 * @brief Every dictionary entry whose surface opens codepoints[start, end)
 *
 * The prefix-lookup counterpart of lookupEntryInRange, for the callers that walk
 * all the matches a span opens rather than the one that spells it exactly. It
 * owns the same span-to-surface conversion, which otherwise inlines the UTF-8
 * encode loop and the temporary's teardown into every caller.
 */
std::vector<dictionary::LookupResult> lookupResultsInRange(const dictionary::DictionaryManager& dict_manager,
                                                           const std::vector<char32_t>& codepoints, size_t start,
                                                           size_t end);

/** @brief Whether any dictionary entry spanning @p start is accepted */
inline bool hasDictionaryEntryFrom(const dictionary::DictionaryManager* dict_manager,
                                   const std::vector<char32_t>& codepoints, size_t start, size_t min_len,
                                   size_t max_len, core::PartOfSpeech pos, EntryAccept accept) {
  return acceptedDictionaryEntryLength(dict_manager, codepoints, start, min_len, max_len, pos, accept, false) != 0;
}

/**
 * @brief Length of the longest accepted dictionary entry spanning @p start
 *
 * The mirror of hasDictionaryEntryFrom for the callers that need the longest
 * match rather than the shortest, and the span length rather than the verdict.
 *
 * @return the accepted length, or 0 when no span in range has one
 */
inline size_t longestDictionaryEntryLengthFrom(const dictionary::DictionaryManager* dict_manager,
                                               const std::vector<char32_t>& codepoints, size_t start, size_t min_len,
                                               size_t max_len, core::PartOfSpeech pos, EntryAccept accept) {
  return acceptedDictionaryEntryLength(dict_manager, codepoints, start, min_len, max_len, pos, accept, true);
}

/**
 * @brief Whether a cell of the standard copula opens at @p pos
 *
 * Every cell of the standard copula (だ, だっ, だろ, で, です, でし, でしょ)
 * opens on だ or で; regional and clipped copulas (や, す) also open other
 * words (やる, する), so they are not admitted.
 */
bool opensStandardCopulaCell(const dictionary::DictionaryManager* dict_manager, const std::vector<char32_t>& codepoints,
                             size_t pos);

}  // namespace suzume::analysis

#endif  // SUZUME_ANALYSIS_DICTIONARY_PROBE_H_
