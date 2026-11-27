/**
 * @file auxiliaries.h
 * @brief Auxiliary verb entries for inflection analysis
 */

#ifndef SUZUME_GRAMMAR_AUXILIARIES_H_
#define SUZUME_GRAMMAR_AUXILIARIES_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace suzume::grammar {

/**
 * @brief Auxiliary verb entry for inflection analysis
 *
 * Represents a single auxiliary verb pattern used for reverse
 * inflection analysis. Auxiliaries are matched from the end of
 * a conjugated form to identify the base verb.
 */
struct AuxiliaryEntry {
  std::string surface;     ///< Surface form (e.g., "ています", "された")
  uint16_t right_id;       ///< What this auxiliary provides (connection output)
  uint16_t required_conn;  ///< Required connection from preceding stem
};

/**
 * @brief Get all auxiliary verb entries
 * @return Reference to static vector containing all auxiliary entries
 *
 * Entries are sorted by surface length (longest first) for greedy matching.
 *
 * Categories include:
 * - Polite forms (ます系)
 * - Past forms (た系)
 * - Te-forms (て系)
 * - Progressive (ている系)
 * - Completion (てしまう系)
 * - Preparation (ておく系)
 * - Direction (てくる/ていく系)
 * - Attempt (てみる系)
 * - Benefactive (てもらう/てくれる/てあげる系)
 * - Negation (ない系)
 * - Desire (たい系)
 * - Passive/Potential (れる/られる系)
 * - Causative (せる/させる系)
 * - Causative-passive (させられる系)
 * - Humble progressive (ておる系)
 * - Polite receiving (ていただく系)
 * - Honorific giving (てくださる系)
 * - And many more patterns...
 *
 * Total: 170+ auxiliary patterns
 */
const std::vector<AuxiliaryEntry>& getAuxiliaries();

/// A contiguous run of auxiliary entries
class AuxiliaryRange {
 public:
  AuxiliaryRange(const AuxiliaryEntry* const* data, size_t size) : data_(data), size_(size) {}

  const AuxiliaryEntry* const* begin() const { return data_; }
  const AuxiliaryEntry* const* end() const { return data_ + size_; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }

 private:
  const AuxiliaryEntry* const* data_;
  size_t size_;
};

/// The auxiliaries whose surface ends in @p last_char, in getAuxiliaries() order
AuxiliaryRange getAuxiliariesEndingWith(char32_t last_char);

}  // namespace suzume::grammar

#endif  // SUZUME_GRAMMAR_AUXILIARIES_H_
