#include "analysis/tokenizer_utils.h"

#include <gtest/gtest.h>

#include <memory>
#include <string_view>
#include <vector>

#include "analysis/dictionary_probe.h"
#include "dictionary/dictionary.h"
#include "dictionary/user_dict.h"
#include "normalize/utf8.h"

namespace suzume::analysis {
namespace {

bool spellsShape(std::string_view text) {
  const std::vector<char32_t> codepoints = normalize::toCodepoints(text);
  return spellsRiMimeticShape(codepoints, 0, codepoints.size());
}

TEST(SpellsRiMimeticShapeTest, AcceptsShortAndSokuonManner) {
  EXPECT_TRUE(spellsShape("どさり"));
  EXPECT_TRUE(spellsShape("しっかり"));
  EXPECT_TRUE(spellsShape("ぐったり"));
  EXPECT_TRUE(spellsShape("うっとり"));
}

TEST(SpellsRiMimeticShapeTest, ReadsAYoonDigraphAsOneMora) {
  // しゃ is one mora, so しゃべり is AB+り spelled in four codepoints, not Aっ+B+り.
  EXPECT_FALSE(spellsShape("しゃべり"));
  EXPECT_FALSE(spellsShape("ちょびり"));
}

TEST(SpellsRiMimeticShapeTest, RequiresTheRiEnding) {
  EXPECT_FALSE(spellsShape("しっかと"));
  EXPECT_FALSE(spellsShape("どさ"));
}

struct SpanProbeAnswers {
  std::vector<const dictionary::DictionaryEntry*> exact;
  std::vector<bool> has_pos;
  std::vector<const dictionary::DictionaryEntry*> prefix_entries;
  std::vector<size_t> prefix_lengths;
  std::vector<bool> prefix_from_user;
};

SpanProbeAnswers probeEverySpan(const dictionary::DictionaryManager& manager, const std::vector<char32_t>& codepoints) {
  SpanProbeAnswers answers;
  for (size_t start = 0; start <= codepoints.size(); ++start) {
    for (size_t end = 0; end <= codepoints.size() + 1; ++end) {
      for (uint8_t pos = 0; pos < static_cast<uint8_t>(core::PartOfSpeech::Count_); ++pos) {
        const auto part_of_speech = static_cast<core::PartOfSpeech>(pos);
        answers.exact.push_back(lookupEntryInRange(manager, codepoints, start, end, part_of_speech));
        answers.has_pos.push_back(
            hasExactPartOfSpeech(manager, codepoints, start, end, partOfSpeechMask(part_of_speech)));
      }
      answers.has_pos.push_back(hasExactPartOfSpeech(manager, codepoints, start, end, kNounPronounMask));
      for (const auto& match : lookupResultsInRange(manager, codepoints, start, end)) {
        answers.prefix_entries.push_back(match.entry);
        answers.prefix_lengths.push_back(match.length);
        answers.prefix_from_user.push_back(match.from_user_dict);
      }
    }
  }
  return answers;
}

TEST(BoundDictionaryTextTest, AnswersSpanProbesLikeTheUnboundLookups) {
  dictionary::DictionaryManager manager;
  auto user_dict = std::make_shared<dictionary::UserDictionary>();
  // A user entry sharing a built-in surface checks that the built-in one still wins.
  ASSERT_TRUE(user_dict->addEntry({"です", core::PartOfSpeech::Noun, core::ExtendedPOS::Noun, ""}));
  ASSERT_TRUE(user_dict->addEntry({"テストです", core::PartOfSpeech::Noun, core::ExtendedPOS::Noun, ""}));
  manager.addUserDictionary(user_dict);

  std::vector<char32_t> codepoints = normalize::toCodepoints("これはテストですから、そこで食べている");
  codepoints.push_back(0xD800);  // encodes as U+FFFD
  codepoints.push_back(0);
  codepoints.push_back(U'だ');

  const SpanProbeAnswers unbound = probeEverySpan(manager, codepoints);
  ASSERT_NE(lookupEntryInRange(manager, codepoints, 6, 8), nullptr);
  {
    const BoundDictionaryText bound_text(manager, codepoints);
    ASSERT_NE(manager.boundMatchesAt(codepoints, 0), nullptr);
    const SpanProbeAnswers bound = probeEverySpan(manager, codepoints);
    EXPECT_EQ(bound.exact, unbound.exact);
    EXPECT_EQ(bound.has_pos, unbound.has_pos);
    EXPECT_EQ(bound.prefix_entries, unbound.prefix_entries);
    EXPECT_EQ(bound.prefix_lengths, unbound.prefix_lengths);
    EXPECT_EQ(bound.prefix_from_user, unbound.prefix_from_user);

    // Only the bound vector object is answered from the memo, not an equal copy.
    const std::vector<char32_t> copy = codepoints;
    EXPECT_EQ(manager.boundMatchesAt(copy, 0), nullptr);
  }
  EXPECT_EQ(manager.boundMatchesAt(codepoints, 0), nullptr);
}

}  // namespace
}  // namespace suzume::analysis
