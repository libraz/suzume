/**
 * @file compound_verb_lexicon_test.cpp
 * @brief Invariants of the closed V2 lexicon that the compound matcher relies on
 */

#include <gtest/gtest.h>

#include <string_view>

#include "analysis/join_compound_verb_internal.h"
#include "normalize/utf8.h"

namespace suzume::analysis::compound_verb_detail {
namespace {

// findCompoundVerbMatch skips a V2 whose surface and reading both start on a
// different character from the text. That holds only while every cell keeps
// the first character, i.e. every spelling has two or more characters.
TEST(CompoundVerbLexicon, EverySpellingKeepsItsFirstCharacterAcrossCells) {
  for (const auto& v2_verb : subsidiaryVerbs()) {
    EXPECT_GE(normalize::utf8Length(v2_verb.surface), 2U) << v2_verb.surface;
    if (v2_verb.reading != nullptr) {
      EXPECT_GE(normalize::utf8Length(v2_verb.reading), 2U) << v2_verb.reading;
    }
  }
}

}  // namespace
}  // namespace suzume::analysis::compound_verb_detail
