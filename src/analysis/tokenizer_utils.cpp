/**
 * @file tokenizer_utils.cpp
 * @brief Utility functions for tokenizer
 */

#include "tokenizer_utils.h"

#include <algorithm>

#include "analysis/dictionary_probe.h"
#include "candidate_constants.h"
#include "core/kana_constants.h"
#include "core/utf8_constants.h"
#include "dictionary/dictionary.h"
#include "grammar/char_patterns.h"
#include "grammar/inflection.h"
#include "normalize/exceptions.h"
#include "normalize/utf8.h"
#include "verb_candidates_auxiliary_patterns.h"
#include "verb_candidates_dictionary_probes.h"
#include "verb_candidates_verb_stems.h"

namespace suzume::analysis {

size_t findCharRegionEnd(const std::vector<normalize::CharType>& char_types, size_t start_pos, size_t max_len,
                         normalize::CharType target_type) {
  size_t end = start_pos;
  while (end < char_types.size() && end - start_pos < max_len && char_types[end] == target_type) {
    ++end;
  }
  return end;
}

size_t findCharRegionEndBeforeHiragana(const std::vector<normalize::CharType>& char_types, size_t start_pos,
                                       size_t max_len, normalize::CharType target_type) {
  const size_t end = findCharRegionEnd(char_types, start_pos, max_len, target_type);
  if (end == start_pos || end >= char_types.size() || char_types[end] != normalize::CharType::Hiragana) {
    return start_pos;
  }
  return end;
}

namespace {

size_t kanjiPredicateEnd(const std::vector<normalize::CharType>& char_types, size_t start_pos) {
  return findCharRegionEnd(char_types, start_pos, char_types.size(), normalize::CharType::Kanji);
}

bool kanjiRunEndsWithSuru(const std::vector<char32_t>& codepoints, size_t start_pos, size_t predicate_end,
                          size_t minimum_kanji_count) {
  return predicate_end - start_pos >= minimum_kanji_count && predicate_end + 1 < codepoints.size() &&
         codepoints[predicate_end] == U'す' && codepoints[predicate_end + 1] == U'る';
}

// The aspect いる and the volitional stand only on an inflected verb cell, so
// neither opens a span with nothing in front of it. Other auxiliaries are left
// out: their one-mora cells also spell the continuative of する or the copula,
// which do open a clause (し+たい, with し the literary past き).
bool selectsInflectedStem(core::ExtendedPOS epos) {
  return epos == core::ExtendedPOS::AuxAspectIru || epos == core::ExtendedPOS::AuxVolitional;
}

// Whether [head_start, continuative_end) spells a dictionary verb ending in the
// godan i-row continuative or an e-row continuative of an Ichidan verb.
bool isDictionaryVerbContinuative(const dictionary::DictionaryManager* dict_manager,
                                  const std::vector<char32_t>& codepoints, size_t head_start, size_t continuative_end,
                                  char32_t ending, std::string_view godan_ending) {
  return (!godan_ending.empty() &&
          verb_helpers::isVerbInDictionary(dict_manager, codepoints, head_start, continuative_end - 1, godan_ending)) ||
         (kana::isERowCodepoint(ending) &&
          verb_helpers::isVerbInDictionary(dict_manager, codepoints, head_start, continuative_end, "る"));
}

constexpr size_t kMaximumAuxiliarySurfaceLength = 6;
constexpr size_t kNoMasuAuxiliary = static_cast<size_t>(-1);

bool isAuxiliaryMatch(const dictionary::LookupResult& match, core::ExtendedPOS epos) {
  return match.entry != nullptr && match.entry->pos == core::PartOfSpeech::Auxiliary &&
         match.entry->extended_pos == epos;
}

// Whether a dictionary AuxNegativeNu ends exactly at @p chain_end and starts
// no earlier than @p masu_end, the end of the preceding AuxTenseMasu.
bool endsInNegativeAuxiliaryAfter(const dictionary::DictionaryManager& dict_manager,
                                  const std::vector<char32_t>& codepoints, size_t masu_end, size_t chain_end) {
  if (masu_end >= chain_end) {
    return false;
  }
  const size_t probe_start = std::max(masu_end, lookbehindStart(chain_end, kMaximumAuxiliarySurfaceLength));
  for (size_t negative_start = probe_start; negative_start < chain_end; ++negative_start) {
    for (const auto& match : lookupResultsInRange(dict_manager, codepoints, negative_start, chain_end)) {
      if (isAuxiliaryMatch(match, core::ExtendedPOS::AuxNegativeNu) && negative_start + match.length == chain_end) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

bool hasFiniteExistentialContinuation(const dictionary::DictionaryManager& dict_manager,
                                      const grammar::Inflection& inflection, const std::vector<char32_t>& codepoints,
                                      size_t verb_start) {
  if (verb_start >= codepoints.size()) {
    return false;
  }

  const auto* existential =
      lookupEntryInRange(dict_manager, codepoints, verb_start, verb_start + 1, core::PartOfSpeech::Verb);
  if (existential == nullptr || existential->extended_pos != core::ExtendedPOS::VerbRenyokei ||
      lemmaOrSurface(*existential) != "いる") {
    return false;
  }

  const size_t auxiliary_start = verb_start + 1;
  const size_t auxiliary_probe_end = lookaheadEnd(codepoints.size(), auxiliary_start, kMaximumAuxiliarySurfaceLength);
  bool has_finite_dictionary_auxiliary = false;
  size_t first_masu_end = kNoMasuAuxiliary;
  for (const auto& match : lookupResultsInRange(dict_manager, codepoints, auxiliary_start, auxiliary_probe_end)) {
    if (isAuxiliaryMatch(match, core::ExtendedPOS::AuxTenseMasu)) {
      has_finite_dictionary_auxiliary = true;
      first_masu_end = std::min(first_masu_end, auxiliary_start + match.length);
    } else if (isAuxiliaryMatch(match, core::ExtendedPOS::AuxTenseTa)) {
      has_finite_dictionary_auxiliary = true;
    }
  }
  if (!has_finite_dictionary_auxiliary) {
    return false;
  }

  constexpr size_t kMaximumExistentialPrefixLength = 8;
  constexpr size_t kMaximumFinalParticleLength = 3;
  const size_t prefix_probe_end = lookaheadEnd(codepoints.size(), verb_start, kMaximumExistentialPrefixLength);
  for (size_t prefix_end = verb_start + 1; prefix_end <= prefix_probe_end; ++prefix_end) {
    if (!kana::isHiraganaCodepoint(codepoints[prefix_end - 1])) {
      break;
    }
    const bool closes_clause = verb_helpers::clauseEndsAt(codepoints, prefix_end);
    bool closes_after_final_particle = false;
    const size_t particle_probe_end = lookaheadEnd(codepoints.size(), prefix_end, kMaximumFinalParticleLength);
    for (const auto& match : lookupResultsInRange(dict_manager, codepoints, prefix_end, particle_probe_end)) {
      if (match.entry != nullptr && match.entry->pos == core::PartOfSpeech::Particle &&
          match.entry->extended_pos == core::ExtendedPOS::ParticleFinal &&
          match.length <= kMaximumFinalParticleLength &&
          verb_helpers::clauseEndsAt(codepoints, prefix_end + match.length)) {
        closes_after_final_particle = true;
        break;
      }
    }
    if (!closes_clause && !closes_after_final_particle) {
      continue;
    }

    const std::string prefix = extractSubstring(codepoints, verb_start, prefix_end);
    for (const auto& analysis : inflection.analyze(prefix)) {
      if (analysis.base_form != "いる" || analysis.verb_type != grammar::VerbType::Ichidan ||
          analysis.has_explanatory_suffix || analysis.morphemes.empty()) {
        continue;
      }

      const auto& outer_auxiliary = analysis.morphemes.front();
      if (inflection.auxiliaryProvidesConnection(outer_auxiliary, grammar::conn::kAuxOutTa) ||
          inflection.auxiliaryProvidesConnection(outer_auxiliary, grammar::conn::kAuxOutMasu)) {
        return true;
      }

      // The base-output auxiliary ん licenses finite ません only as the end
      // of a dictionary-proven AuxTenseMasu + AuxNegativeNu chain. This keeps
      // other base-output forms such as ましょう outside the exemption.
      if (inflection.auxiliaryProvidesConnection(outer_auxiliary, grammar::conn::kAuxOutBase) &&
          endsInNegativeAuxiliaryAfter(dict_manager, codepoints, first_masu_end, prefix_end)) {
        return true;
      }
    }
  }
  return false;
}

bool hasKanjiSuruPredicateAt(const std::vector<char32_t>& codepoints,
                             const std::vector<normalize::CharType>& char_types, size_t start_pos,
                             size_t minimum_kanji_count) {
  return kanjiRunEndsWithSuru(codepoints, start_pos, kanjiPredicateEnd(char_types, start_pos), minimum_kanji_count);
}

bool headsKanjiSuruPredicateAt(const dictionary::DictionaryManager& dict_manager,
                               const std::vector<char32_t>& codepoints,
                               const std::vector<normalize::CharType>& char_types, size_t start_pos,
                               size_t minimum_kanji_count) {
  const size_t predicate_end = kanjiPredicateEnd(char_types, start_pos);
  if (kanjiRunEndsWithSuru(codepoints, start_pos, predicate_end, minimum_kanji_count)) {
    return true;
  }
  if (predicate_end - start_pos < minimum_kanji_count || predicate_end + 1 >= codepoints.size() ||
      !grammar::isSuruRenyokeiSurface(extractSubstring(codepoints, predicate_end, predicate_end + 1))) {
    return false;
  }
  if (char_types[predicate_end + 1] != normalize::CharType::Hiragana) {
    return false;
  }
  // A particle opening with し follows a complete nominal, so it is evidence
  // against the predicate reading rather than for it (五人組しか, 一番星しも).
  return !hasExactPartOfSpeech(dict_manager, codepoints, predicate_end, predicate_end + 2,
                               partOfSpeechMask(core::PartOfSpeech::Particle));
}

size_t longestNominalVerbContinuativeStart(const std::vector<char32_t>& codepoints,
                                           const std::vector<normalize::CharType>& char_types, size_t kanji_start,
                                           size_t kanji_end, const grammar::Inflection& inflection,
                                           const dictionary::DictionaryManager* dict_manager) {
  if (dict_manager == nullptr || kanji_start >= kanji_end || kanji_end >= codepoints.size()) {
    return kanji_end;
  }

  constexpr size_t kMaximumOkuriganaLength = 2;
  size_t longest_start = kanji_end;
  size_t continuative_end = kanji_end;
  while (continuative_end < codepoints.size() && continuative_end - kanji_end < kMaximumOkuriganaLength &&
         char_types[continuative_end] == normalize::CharType::Hiragana) {
    ++continuative_end;
    const char32_t ending = codepoints[continuative_end - 1];
    const std::string_view godan_ending = grammar::godanBaseSuffixFromIRow(ending);
    const size_t okurigana_length = continuative_end - kanji_end;
    const bool is_single_mora_continuative = !godan_ending.empty() || kana::isERowCodepoint(ending);
    const bool is_supported_two_mora_continuative =
        okurigana_length == 2 && (ending == U'げ' || ending == U'け' || ending == U'り' || ending == U'え' ||
                                  ending == U'し' || ending == U'み');
    if ((okurigana_length == 1 && !is_single_mora_continuative) ||
        (okurigana_length == 2 && !is_supported_two_mora_continuative)) {
      continue;
    }
    // The i-row spelling い is also the terminal of productive compound
    // i-adjectives (間近い). Require a dictionary-backed final godan verb for
    // this otherwise ambiguous nominalization (払い→払う, 洗い→洗う).
    if (okurigana_length == 1 && ending == U'い' &&
        !verb_helpers::isVerbInDictionary(
            dict_manager, normalize::concat(normalize::encodeUtf8(codepoints[kanji_end - 1]), godan_ending))) {
      continue;
    }
    // An e-row mora that is also a case particle (者+へ, 者+で) is the
    // particle unless a dictionary Ichidan verb spells the stem (経て).
    if (okurigana_length == 1 && normalize::isParticleCodepoint(ending) && kana::isERowCodepoint(ending) &&
        !verb_helpers::isVerbInDictionary(
            dict_manager,
            normalize::concat(normalize::encodeUtf8(codepoints[kanji_end - 1]), normalize::encodeUtf8(ending), "る"))) {
      continue;
    }
    const std::string continuation =
        extractSubstring(codepoints, continuative_end, lookaheadEnd(codepoints.size(), continuative_end, 3));
    if (okurigana_length == 2) {
      const std::string okurigana = extractSubstring(codepoints, kanji_end, continuative_end);
      const bool is_auxiliary = dict_manager->lookupExact(okurigana, core::PartOfSpeech::Auxiliary) != nullptr;
      const bool is_closed_grammar_surface =
          dict_manager->lookupExact(okurigana, core::PartOfSpeech::Particle) != nullptr ||
          (is_auxiliary && !grammar::startsPredicativeCopula(continuation)) ||
          dict_manager->lookupExact(okurigana, core::PartOfSpeech::Adjective) != nullptr ||
          dict_manager->lookupExact(okurigana, core::PartOfSpeech::Suffix) != nullptr;
      if (is_closed_grammar_surface) {
        continue;
      }
    }

    // A continuative-derived noun can close only where a nominal is selected.
    // This excludes finite predicates and auxiliary chains such as 到着します,
    // 子供らしくない, while retaining 見直し, 見知りです and 暮らしだ.
    const bool starts_light_verb =
        continuative_end + 1 < codepoints.size() &&
        (grammar::isSuruBaseForm(extractSubstring(codepoints, continuative_end, continuative_end + 2)) ||
         (grammar::isSuruRenyokeiSurface(extractSubstring(codepoints, continuative_end, continuative_end + 1)) &&
          verb_helpers::isSuruAuxiliaryStarter(codepoints[continuative_end + 1])));
    const bool nominal_position = continuative_end >= codepoints.size() ||
                                  char_types[continuative_end] == normalize::CharType::Symbol ||
                                  startsNominalForcingParticle(codepoints, continuative_end) ||
                                  grammar::startsPredicativeCopula(continuation) || starts_light_verb;
    if (!nominal_position) {
      continue;
    }

    // A closed suffix owns its own boundary even when the preceding noun plus
    // suffix resembles a constructed Ichidan stem (家庭|向け, not 家|庭向け).
    size_t closed_suffix_start = kanji_end;
    const bool ends_in_dictionary_verb_continuative =
        isDictionaryVerbContinuative(dict_manager, codepoints, kanji_end - 1, continuative_end, ending, godan_ending);
    for (size_t suffix_start = kanji_start + 1; suffix_start < kanji_end; ++suffix_start) {
      if (lookupEntryInRange(*dict_manager, codepoints, suffix_start, continuative_end, core::PartOfSpeech::Suffix) !=
          nullptr) {
        if (ends_in_dictionary_verb_continuative && suffix_start + 2 >= continuative_end) {
          continue;
        }
        closed_suffix_start = suffix_start;
        break;
      }
    }
    if (closed_suffix_start < kanji_end) {
      longest_start = std::min(longest_start, closed_suffix_start);
      continue;
    }

    for (size_t verb_start = kanji_start; verb_start < kanji_end; ++verb_start) {
      const auto& inflections = analysesInRange(inflection, codepoints, verb_start, continuative_end);
      const bool names_adjective = std::any_of(
          inflections.begin(), inflections.end(), [](const grammar::InflectionCandidate& inflection_candidate) {
            return inflection_candidate.verb_type == grammar::VerbType::IAdjective &&
                   inflection_candidate.confidence >= candidate::verb_cost::kConstructedVerbMinConfidence;
          });
      bool names_verb =
          !names_adjective &&
          std::any_of(inflections.begin(), inflections.end(),
                      [](const grammar::InflectionCandidate& inflection_candidate) {
                        return inflection_candidate.verb_type != grammar::VerbType::Unknown &&
                               inflection_candidate.verb_type != grammar::VerbType::IAdjective &&
                               inflection_candidate.verb_type != grammar::VerbType::Suru &&
                               inflection_candidate.confidence >= candidate::verb_cost::kConstructedVerbMinConfidence;
                      });
      // Adjacent-kanji compounds such as 見直す and 見知る have a low full-form
      // inflection confidence because the productive V1/V2 boundary is not
      // written. Verify the same closed single-kanji Ichidan V1 used by the
      // compound-verb joiner, plus the dictionary-backed visible V2.
      if (!names_verb && kanji_end - verb_start == 2) {
        const bool left_ichidan = verb_helpers::isSingleKanjiIchidan(codepoints[verb_start]);
        names_verb = left_ichidan && isDictionaryVerbContinuative(dict_manager, codepoints, verb_start + 1,
                                                                  continuative_end, ending, godan_ending);
      }
      // A one-kanji Godan-sa head inside a longer run is no verb where the run
      // reads as a verbal noun, or where an argument on the left chains the
      // clause through し before a comma (強化を+発表+し、).
      if (names_verb && okurigana_length == 1 && verb_start + 1 == kanji_end && verb_start > kanji_start) {
        const auto reading = verb_helpers::readKanjiRunBeforeGodanSaHead(dict_manager, codepoints, verb_start);
        names_verb =
            reading != verb_helpers::GodanSaHeadReading::kVerbalNoun &&
            !(reading == verb_helpers::GodanSaHeadReading::kUndecided &&
              verb_helpers::isCommaClauseChainingRenyokei(codepoints, kanji_start, continuative_end, dict_manager));
      }
      if (names_verb) {
        longest_start = std::min(longest_start, verb_start);
        break;
      }
    }
  }
  return longest_start;
}

ByteOffsets buildByteOffsets(const std::vector<char32_t>& codepoints) {
  ByteOffsets byte_offsets;
  byte_offsets.reserve(codepoints.size() + 1);
  byte_offsets.push_back(0);
  for (char32_t codepoint : codepoints) {
    byte_offsets.push_back(byte_offsets.back() + core::utf8ByteLength(codepoint));
  }
  return byte_offsets;
}

std::string_view textRange(std::string_view text, const ByteOffsets& byte_offsets, size_t start, size_t end) {
  if (start >= end || end >= byte_offsets.size()) {
    return {};
  }
  const size_t byte_start = byte_offsets[start];
  const size_t byte_end = byte_offsets[end];
  if (byte_start > byte_end || byte_end > text.size()) {
    return {};
  }
  return text.substr(byte_start, byte_end - byte_start);
}

size_t advanceCharsToBytePos(const std::vector<char32_t>& codepoints, size_t start_char, size_t start_byte,
                             size_t target_byte) {
  size_t char_pos = start_char;
  size_t byte_count = start_byte;
  while (char_pos < codepoints.size() && byte_count < target_byte) {
    byte_count += core::utf8ByteLength(codepoints[char_pos]);
    ++char_pos;
  }
  return char_pos;
}

std::string extractSubstring(const std::vector<char32_t>& codepoints, size_t start, size_t end) {
  return normalize::encodeRange(codepoints, start, end);
}

bool textMatchesAt(const std::vector<char32_t>& codepoints, size_t pos, std::string_view text) {
  size_t byte_pos = 0;
  for (size_t idx = pos; byte_pos < text.size(); ++idx) {
    if (idx >= codepoints.size() || normalize::decodeUtf8(text, byte_pos) != codepoints[idx]) {
      return false;
    }
  }
  return true;
}

std::string extractClosedClassProbe(const std::vector<char32_t>& codepoints, size_t start) {
  return extractSubstring(codepoints, start, lookaheadEnd(codepoints.size(), start, kClosedClassProbeChars));
}

const std::vector<grammar::InflectionCandidate>& analysesInRange(const grammar::Inflection& inflection,
                                                                 const std::vector<char32_t>& codepoints, size_t start,
                                                                 size_t end) {
  return inflection.analyze(extractSubstring(codepoints, start, end));
}

bool startsNominalForcingParticle(const std::vector<char32_t>& codepoints, size_t pos) {
  if (pos >= codepoints.size()) {
    return false;
  }
  switch (codepoints[pos]) {
    case U'を':
    case U'が':
    case U'に':
    case U'で':
    case U'と':
    case U'へ':
    case U'は':
    case U'も':
    case U'の':
      return true;
    case U'か':
      return pos + 1 < codepoints.size() && codepoints[pos + 1] == U'ら';
    case U'ま':
      return pos + 1 < codepoints.size() && codepoints[pos + 1] == U'で';
    case U'よ':
      return pos + 1 < codepoints.size() && codepoints[pos + 1] == U'り';
    default:
      return false;
  }
}

// A non-particle entry whose own surface is also a listed particle claims the
// span no more strongly than the particle does, so it is not evidence that the
// position is non-particle (より is both the case particle and the continuative
// of a kana-spelled verb).
static bool isParticleHomograph(const dictionary::DictionaryManager& dict_manager,
                                const dictionary::DictionaryEntry& entry) {
  return entry.pos != core::PartOfSpeech::Particle &&
         dict_manager.lookupExact(entry.surface, core::PartOfSpeech::Particle) != nullptr;
}

bool isTopicCaseOrNoParticle(core::ExtendedPOS extended_pos) {
  return extended_pos == core::ExtendedPOS::ParticleTopic || extended_pos == core::ExtendedPOS::ParticleCase ||
         extended_pos == core::ExtendedPOS::ParticleNo;
}

bool isNominalForcingParticle(core::ExtendedPOS extended_pos) {
  switch (extended_pos) {
    case core::ExtendedPOS::ParticleCase:
    case core::ExtendedPOS::ParticleTopic:
    case core::ExtendedPOS::ParticleAdverbial:
    case core::ExtendedPOS::ParticleListing:
    case core::ExtendedPOS::ParticleNo:
    case core::ExtendedPOS::ParticleBinding:
      return true;
    default:
      return false;
  }
}

bool hasNominalForcingParticleContinuation(const std::vector<char32_t>& codepoints, size_t pos,
                                           const dictionary::DictionaryManager* dict_manager) {
  if (dict_manager == nullptr || pos >= codepoints.size()) {
    return false;
  }

  const size_t probe_end = lookaheadEnd(codepoints.size(), pos, 4);
  bool has_particle = false;
  for (const auto& match : lookupResultsInRange(*dict_manager, codepoints, pos, probe_end)) {
    if (match.entry == nullptr) {
      continue;
    }
    if (match.entry->pos == core::PartOfSpeech::Particle && isNominalForcingParticle(match.entry->extended_pos)) {
      has_particle = true;
    } else if (normalize::utf8Length(match.entry->surface) > 1 && !isParticleHomograph(*dict_manager, *match.entry)) {
      return false;
    }
  }
  return has_particle;
}

bool startsLongerNonParticleEntry(const std::vector<char32_t>& codepoints, size_t start_pos,
                                  const dictionary::DictionaryManager* dict_manager) {
  if (dict_manager == nullptr || start_pos >= codepoints.size()) {
    return false;
  }
  const size_t probe_end = lookaheadEnd(codepoints.size(), start_pos, 4);
  for (const auto& match : lookupResultsInRange(*dict_manager, codepoints, start_pos, probe_end)) {
    if (match.entry != nullptr && match.entry->pos != core::PartOfSpeech::Particle &&
        normalize::utf8Length(match.entry->surface) > 1 && !isParticleHomograph(*dict_manager, *match.entry)) {
      return true;
    }
  }
  return false;
}

bool hasExactPartOfSpeech(const dictionary::DictionaryManager& dict_manager, std::string_view surface,
                          PartOfSpeechMask pos_mask) {
  // An Unknown lookup matches an entry of any POS, so it alone decides a mask that includes it.
  if ((pos_mask & partOfSpeechMask(core::PartOfSpeech::Unknown)) != 0) {
    return dict_manager.lookupExact(surface, core::PartOfSpeech::Unknown) != nullptr;
  }
  for (uint8_t pos_value = 0; pos_mask != 0; ++pos_value, pos_mask >>= 1) {
    if ((pos_mask & 1U) != 0 &&
        dict_manager.lookupExact(surface, static_cast<core::PartOfSpeech>(pos_value)) != nullptr) {
      return true;
    }
  }
  return false;
}

bool hasExactPartOfSpeech(const dictionary::DictionaryManager& dict_manager, const std::vector<char32_t>& codepoints,
                          size_t start, size_t end, PartOfSpeechMask pos_mask) {
  const dictionary::DictionaryEntry* entry = nullptr;
  if (lookupBoundEntry(dict_manager, codepoints, start, end, pos_mask, entry)) {
    return entry != nullptr;
  }
  return hasExactPartOfSpeech(dict_manager, extractSubstring(codepoints, start, end), pos_mask);
}

bool lookupResultsHavePartOfSpeech(const std::vector<dictionary::LookupResult>& results, PartOfSpeechMask pos_mask,
                                   size_t length) {
  return std::any_of(results.begin(), results.end(), [=](const auto& result) {
    return result.entry != nullptr && (length == 0 || result.length == length) &&
           (pos_mask & partOfSpeechMask(result.entry->pos)) != 0;
  });
}

bool lookupResultsHaveLongerPartOfSpeech(const std::vector<dictionary::LookupResult>& results,
                                         PartOfSpeechMask pos_mask, size_t min_length_exclusive) {
  return std::any_of(results.begin(), results.end(), [=](const auto& result) {
    return result.entry != nullptr && result.length > min_length_exclusive &&
           (pos_mask & partOfSpeechMask(result.entry->pos)) != 0;
  });
}

bool lookupResultsHaveExtendedPOS(const std::vector<dictionary::LookupResult>& results, core::ExtendedPOS extended_pos,
                                  size_t length) {
  return std::any_of(results.begin(), results.end(), [=](const auto& result) {
    return result.entry != nullptr && (length == 0 || result.length == length) &&
           result.entry->extended_pos == extended_pos;
  });
}

bool lookupResultsHaveExtendedPOS(const std::vector<dictionary::LookupResult>& results,
                                  bool (*in_class)(core::ExtendedPOS), size_t length) {
  return std::any_of(results.begin(), results.end(), [=](const auto& result) {
    return result.entry != nullptr && (length == 0 || result.length == length) && in_class(result.entry->extended_pos);
  });
}

bool hasLeftHost(const std::vector<char32_t>& codepoints, size_t start_pos) {
  return start_pos > 0 && normalize::classifyChar(codepoints[start_pos - 1]) != normalize::CharType::Symbol;
}

bool spellsRiMimeticShape(const std::vector<char32_t>& codepoints, size_t start_pos, size_t end_pos) {
  constexpr size_t kShortLength = 3;
  constexpr size_t kGeminateLength = 4;
  if (end_pos > codepoints.size() || end_pos <= start_pos || codepoints[end_pos - 1] != U'り') {
    return false;
  }
  const size_t length = end_pos - start_pos;
  return length == kShortLength ||
         (length == kGeminateLength && codepoints[start_pos + 1] == core::hiragana::kSmallTsu);
}

bool particleMoraLacksHost(const std::vector<char32_t>& codepoints, size_t start_pos) {
  if (!hasLeftHost(codepoints, start_pos)) {
    return true;
  }
  if (start_pos < 2) {
    return false;
  }
  const char32_t previous = codepoints[start_pos - 1];
  const bool closes_without_stacking = previous == U'が' || previous == U'を' || previous == U'は' || previous == U'も';
  const auto host_type = normalize::classifyChar(codepoints[start_pos - 2]);
  return closes_without_stacking && host_type != normalize::CharType::Hiragana &&
         host_type != normalize::CharType::Symbol;
}

int maximalSegmentCount(const dictionary::DictionaryManager& dict_manager, const std::vector<char32_t>& codepoints,
                        size_t start_pos, size_t end_pos, core::PartOfSpeech pos, core::ExtendedPOS excluded,
                        bool host_in_front) {
  if (start_pos >= end_pos) {
    return -1;
  }
  const size_t span = end_pos - start_pos;
  std::vector<int> part_count(span + 1, -1);
  part_count[0] = 0;
  for (size_t relative_start = 0; relative_start < span; ++relative_start) {
    if (part_count[relative_start] < 0) {
      continue;
    }
    for (size_t relative_end = relative_start + 1; relative_end <= span; ++relative_end) {
      const auto* entry =
          lookupEntryInRange(dict_manager, codepoints, start_pos + relative_start, start_pos + relative_end, pos);
      if (entry != nullptr && entry->extended_pos != excluded &&
          (host_in_front || relative_start > 0 || !selectsInflectedStem(entry->extended_pos))) {
        part_count[relative_end] = std::max(part_count[relative_end], part_count[relative_start] + 1);
      }
    }
  }
  return part_count.back();
}

bool hasDictionaryEntryEndingAt(const dictionary::DictionaryManager& dict_manager,
                                const std::vector<char32_t>& codepoints, size_t scan_start, size_t end_pos,
                                PartOfSpeechMask pos_mask) {
  if (end_pos > codepoints.size()) {
    return false;
  }
  for (size_t start = scan_start; start < end_pos; ++start) {
    if (hasExactPartOfSpeech(dict_manager, codepoints, start, end_pos, pos_mask)) {
      return true;
    }
  }
  return false;
}

bool hasDictionarySplit(const dictionary::DictionaryManager& dict_manager, const std::vector<char32_t>& codepoints,
                        size_t start_pos, size_t end_pos, PartOfSpeechMask left_mask, PartOfSpeechMask right_mask) {
  if (end_pos > codepoints.size()) {
    return false;
  }
  for (size_t split = start_pos + 1; split < end_pos; ++split) {
    if (hasExactPartOfSpeech(dict_manager, codepoints, start_pos, split, left_mask) &&
        hasExactPartOfSpeech(dict_manager, codepoints, split, end_pos, right_mask)) {
      return true;
    }
  }
  return false;
}

bool hasCompleteVerbLemma(const dictionary::DictionaryManager& dict_manager, std::string_view surface,
                          size_t char_length, std::string_view lemma) {
  for (const auto& match : dict_manager.lookup(surface, 0)) {
    if (match.entry != nullptr && match.length == char_length && match.entry->pos == core::PartOfSpeech::Verb &&
        match.entry->lemma == lemma) {
      return true;
    }
  }
  return false;
}

bool startsInsideRegisteredNoun(const dictionary::DictionaryManager& dict_manager, std::string_view text,
                                const ByteOffsets& byte_offsets, size_t start_pos) {
  if (start_pos == 0) {
    return false;
  }
  const size_t scan_start = dictionaryLookbehindStart(start_pos);
  for (size_t noun_start = scan_start; noun_start < start_pos; ++noun_start) {
    for (const auto& result : dict_manager.lookup(text, byteOffsetAt(byte_offsets, noun_start))) {
      if (result.entry != nullptr && result.entry->pos == core::PartOfSpeech::Noun &&
          noun_start + result.length > start_pos) {
        return true;
      }
    }
  }
  return false;
}

bool hasPrecedingPartOfSpeech(const core::Lattice& lattice, size_t end_pos, PartOfSpeechMask pos_mask) {
  return core::anyEdgeEndingAt(lattice, end_pos, [pos_mask](const core::LatticeEdge& edge) {
    return (pos_mask & partOfSpeechMask(edge.pos)) != 0;
  });
}

bool hasPrecedingExtendedPOS(const core::Lattice& lattice, size_t end_pos, core::ExtendedPOS extended_pos) {
  return core::anyEdgeEndingAt(
      lattice, end_pos, [extended_pos](const core::LatticeEdge& edge) { return edge.extended_pos == extended_pos; });
}

bool hasPrecedingExtendedPOS(const core::Lattice& lattice, size_t end_pos,
                             std::initializer_list<core::ExtendedPOS> extended_pos_list) {
  return core::anyEdgeEndingAt(lattice, end_pos, [extended_pos_list](const core::LatticeEdge& edge) {
    for (const core::ExtendedPOS candidate : extended_pos_list) {
      if (edge.extended_pos == candidate) {
        return true;
      }
    }
    return false;
  });
}

namespace {

// Furthest end of an edge that starts within the lookbehind window and
// straddles pos while satisfying pred.
template <typename Pred>
size_t maxEndCovering(const core::Lattice& lattice, size_t pos, Pred pred) {
  size_t covering_end = 0;
  const size_t scan_start = dictionaryLookbehindStart(pos);
  for (size_t edge_start = scan_start; edge_start < pos; ++edge_start) {
    for (const uint32_t edge_id : lattice.edgeIdsAt(edge_start)) {
      const auto& edge = lattice.getEdge(edge_id);
      if (edge.start < pos && edge.end > pos && pred(edge)) {
        covering_end = std::max(covering_end, static_cast<size_t>(edge.end));
      }
    }
  }
  return covering_end;
}

size_t compoundEndCovering(const core::Lattice& lattice, size_t pos, bool require_lexical_evidence) {
  return maxEndCovering(lattice, pos, [require_lexical_evidence](const core::LatticeEdge& edge) {
    const bool is_open_compound_stem =
        edge.extended_pos == core::ExtendedPOS::VerbRenyokei || edge.extended_pos == core::ExtendedPOS::VerbMizenkei;
    return edge.origin == core::CandidateOrigin::VerbCompound && is_open_compound_stem &&
           (!require_lexical_evidence || core::hasFlag(edge.flags, core::EdgeFlags::LemmaVerified));
  });
}

}  // namespace

size_t verifiedCompoundEndCovering(const core::Lattice& lattice, size_t pos) {
  return compoundEndCovering(lattice, pos, true);
}

size_t dictionarySokuonbinEndCovering(const core::Lattice& lattice, size_t pos) {
  return maxEndCovering(lattice, pos, [](const core::LatticeEdge& edge) {
    return edge.origin == core::CandidateOrigin::Dictionary && edge.pos == core::PartOfSpeech::Verb &&
           edge.extended_pos == core::ExtendedPOS::VerbOnbinkei && utf8::endsWith(edge.surface, "っ");
  });
}

bool isClosedByDictionarySokuonbin(const core::Lattice& lattice, const std::vector<char32_t>& codepoints, size_t start,
                                   size_t end) {
  const size_t onbinkei_end = dictionarySokuonbinEndCovering(lattice, start);
  return onbinkei_end != 0 && end <= onbinkei_end && onbinkei_end < codepoints.size() &&
         (codepoints[onbinkei_end] == U'た' || codepoints[onbinkei_end] == U'て');
}

bool splitsLexicalSuffix(const std::vector<char32_t>& codepoints, size_t start, size_t end) {
  return verb_helpers::startsInsideGaMashiiSuffix(codepoints, start) ||
         verb_helpers::crossesKkoNominalizer(codepoints, start, end);
}

size_t compoundVerbEndCovering(const core::Lattice& lattice, size_t pos) {
  return compoundEndCovering(lattice, pos, false);
}

bool joinsParticleToDictionaryAdverb(const core::Lattice& lattice, const dictionary::DictionaryManager& dict_manager,
                                     std::string_view text, const ByteOffsets& byte_offsets, size_t candidate_start,
                                     size_t candidate_end, core::ExtendedPOS candidate_extended_pos) {
  if (candidate_start == 0 || candidate_start + 1 >= candidate_end || byte_offsets.empty()) {
    return false;
  }

  constexpr PartOfSpeechMask kLeftContextMask =
      partOfSpeechMask(core::PartOfSpeech::Noun) | partOfSpeechMask(core::PartOfSpeech::Pronoun) |
      partOfSpeechMask(core::PartOfSpeech::Verb) | partOfSpeechMask(core::PartOfSpeech::Adjective) |
      partOfSpeechMask(core::PartOfSpeech::Auxiliary);
  if (!hasPrecedingPartOfSpeech(lattice, candidate_start, kLeftContextMask)) {
    return false;
  }

  // The mizenkei of the contracted preparative auxiliary selects the
  // volitional う after a verb onbin form (買っ+とこ+う).  Its first mora is
  // homographic with the quotation particle, but this closed inflectional
  // chain is not a particle followed by the dictionary adverb こう.
  // The contraction is て + おく, so the cell it attaches to is whichever one
  // that て selects: the onbin form for a Godan verb, the plain continuative
  // for an Ichidan or サ変 one (見+とこ+う, 作成し+とこ+う).
  if (candidate_extended_pos == core::ExtendedPOS::AuxAspectOku &&
      hasPrecedingExtendedPOS(lattice, candidate_start,
                              {core::ExtendedPOS::VerbOnbinkei, core::ExtendedPOS::VerbRenyokei}) &&
      lookupResultsHaveExtendedPOS(dict_manager.lookup(text, byteOffsetAt(byte_offsets, candidate_end)),
                                   core::ExtendedPOS::AuxVolitional, 1)) {
    return false;
  }

  for (size_t split_pos = candidate_start + 1; split_pos < candidate_end; ++split_pos) {
    const size_t prefix_byte_end = byteOffsetAt(byte_offsets, split_pos);
    const std::string_view particle = textRange(text, byte_offsets, candidate_start, split_pos);
    const auto* particle_entry = dict_manager.lookupExact(particle, core::PartOfSpeech::Particle);
    if (particle_entry == nullptr || (particle_entry->extended_pos != core::ExtendedPOS::ParticleCase &&
                                      particle_entry->extended_pos != core::ExtendedPOS::ParticleTopic &&
                                      particle_entry->extended_pos != core::ExtendedPOS::ParticleConj)) {
      continue;
    }
    for (const auto& result : dict_manager.lookup(text, prefix_byte_end)) {
      if (result.entry == nullptr || result.entry->pos != core::PartOfSpeech::Adverb || result.length < 2) {
        continue;
      }
      if (candidate_end < split_pos + result.length) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace suzume::analysis
