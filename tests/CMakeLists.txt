# Tests CMakeLists.txt

# Fetch Google Test
include(FetchContent)
FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.18.0
)
# For Windows: Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# Enable testing
enable_testing()

# Include Google Test module
include(GoogleTest)

# Common test utilities
set(TEST_COMMON_SOURCES
  common/test_helpers.cpp
  common/test_case.cpp
  common/json_loader_test.cpp
)

# CLI source files needed for CLI tests
set(CLI_SOURCES_FOR_TESTS
  ${CMAKE_SOURCE_DIR}/tools/cli/dict_compiler.cpp
  ${CMAKE_SOURCE_DIR}/tools/cli/tsv_parser.cpp
  ${CMAKE_SOURCE_DIR}/tools/cli/cli_common.cpp
  ${CMAKE_SOURCE_DIR}/tools/cli/cli_args.cpp
  ${CMAKE_SOURCE_DIR}/tools/cli/cli_help.cpp
  ${CMAKE_SOURCE_DIR}/tools/cli/interactive_utils.cpp
  ${CMAKE_SOURCE_DIR}/tools/cli/conjugator.cpp
)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
include(${CMAKE_SOURCE_DIR}/src/dictionary/entries/packed_core_entries_sources.cmake)
set(PACKED_CORE_ENTRIES_TEST_CPP ${CMAKE_CURRENT_BINARY_DIR}/packed_core_entries.cpp)
add_custom_command(
  OUTPUT ${PACKED_CORE_ENTRIES_TEST_CPP}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/generate_packed_core_entries.py
          --output ${PACKED_CORE_ENTRIES_TEST_CPP} ${SUZUME_PACKED_CORE_ENTRY_SOURCES}
  DEPENDS ${CMAKE_SOURCE_DIR}/scripts/generate_packed_core_entries.py ${SUZUME_PACKED_CORE_ENTRY_SOURCES}
  VERBATIM
)

# Test source files
set(TEST_SOURCES
  ${CMAKE_SOURCE_DIR}/src/suzume_c.cpp
  ${TEST_COMMON_SOURCES}
  ${CLI_SOURCES_FOR_TESTS}
  cli/cli_common_test.cpp
  cli/conjugator_test.cpp
  cli/dict_compiler_test.cpp
  cli/interactive_utils_test.cpp
  cli/tsv_parser_test.cpp
  core/types_test.cpp
  core/types_extended_test.cpp
  core/error_test.cpp
  core/viterbi_test.cpp
  core/lattice_test.cpp
  core/utf8_constants_test.cpp
  normalize/utf8_test.cpp
  normalize/char_type_test.cpp
  normalize/normalizer_test.cpp
  dictionary/trie_test.cpp
  dictionary/double_array_test.cpp
  dictionary/binary_dict_test.cpp
  dictionary/core_dict_test.cpp
  dictionary/packed_core_entries_test.cpp
  ${PACKED_CORE_ENTRIES_TEST_CPP}
  dictionary/source_parser_test.cpp
  dictionary/user_dict_test.cpp
  dictionary/conj_type_test.cpp
  grammar/conjugation_test.cpp
  grammar/dictionary_expansion_test.cpp
  grammar/inflection_basic_test.cpp
  grammar/inflection_potential_test.cpp
  grammar/inflection_compound_test.cpp
  grammar/inflection_complex_test.cpp
  grammar/inflection_imperative_test.cpp
  grammar/inflection_cache_lifetime_test.cpp
  grammar/auxiliary_generator_test.cpp
  grammar/patterns_test.cpp
  pretokenizer/pretokenizer_url_test.cpp
  pretokenizer/pretokenizer_number_test.cpp
  pretokenizer/pretokenizer_text_test.cpp
  analysis/scorer_options_loader_test.cpp
  analysis/bigram_table_test.cpp
  analysis/candidate_generation_efficiency_test.cpp
  analysis/contracted_completive_boundary_test.cpp
  analysis/dependent_grammar_roles_test.cpp
  analysis/destination_suffix_test.cpp
  analysis/deverbal_noun_naku_test.cpp
  analysis/hiragana_godan_terminal_test.cpp
  analysis/kana_u_onbin_adjective_test.cpp
  analysis/kanji_verb_acceptance_threshold_test.cpp
  analysis/unknown_bracketed_noun_test.cpp
  analysis/short_ichidan_relative_clause_test.cpp
  analysis/listed_ichidan_irrealis_test.cpp
  analysis/interjection_quotative_test.cpp
  analysis/noun_nagara_ni_test.cpp
  analysis/scorer_character_count_test.cpp
  analysis/scorer_word_cost_test.cpp
  analysis/tokenizer_utils_test.cpp
  analysis/suffix_candidates_counter_test.cpp
  analysis/tokenizer_existential_noun_test.cpp
  analysis/user_dict_precedence_test.cpp
  analysis/verb_guard_family_test.cpp
  analysis/compound_verb_lexicon_test.cpp
  output/japanese_format_test.cpp
  postprocess/tag_generator_test.cpp
  postprocess/postprocessor_test.cpp
  postprocess/copular_quote_test.cpp
  postprocess/renyokei_suru_nominalization_test.cpp
  integration/suzume_api_test.cpp
  integration/suzume_abi_contract_test.cpp
  integration/suzume_c_api_test.cpp
  integration/suzume_hpp_test.cpp
  integration/source_dictionary_parity_test.cpp
  # Universal test: auto-discovers all JSON files and cases in tests/data/tokenization/.
  # New regression cases are picked up without creating dedicated C++ files.
  integration/universal_tokenization_test.cpp
)

# Create test executable
add_executable(suzume_test ${TEST_SOURCES})
target_compile_definitions(suzume_test PRIVATE SUZUME_VERSION="${PROJECT_VERSION}")
if(BUILD_CLI)
  # Keep the Python CLI contract test reliable even when callers build only the
  # main test target before invoking CTest.
  add_dependencies(suzume_test suzume-cli)
endif()

# Include directories
target_include_directories(suzume_test PRIVATE
  ${CMAKE_SOURCE_DIR}/src
  ${CMAKE_SOURCE_DIR}/tools/cli
  ${CMAKE_CURRENT_SOURCE_DIR}/common
)

# Link libraries
target_link_libraries(suzume_test PRIVATE
  suzume
  GTest::gtest_main
)

# Register tests with working directory set to project root
# This allows tests to access data files via relative paths (e.g., "data/core/verbs.tsv")
#
# Tokenization cases are discovered from tests/data/tokenization/*.json when the
# binary runs, and those files change without relinking it (they are added through
# the MCP test tools). The default POST_BUILD discovery would therefore freeze the
# ctest list at the last link: newly added cases go unrun, and a renamed or removed
# case leaves ctest invoking a filter that matches nothing. Discover at test time
# instead so the list always matches the corpus on disk.
set(SUZUME_TEST_DISCOVERY_ARGS "")
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.18)
  list(APPEND SUZUME_TEST_DISCOVERY_ARGS DISCOVERY_MODE PRE_TEST)
endif()

# Discovery parses one name per tokenization case; at ~9000 cases it takes ~55 s,
# far past the 5 s default.
gtest_discover_tests(suzume_test
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  DISCOVERY_TIMEOUT 300
  ${SUZUME_TEST_DISCOVERY_ARGS}
)

if(BUILD_CLI)
  add_test(
    NAME native_cli_contract
    COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/cli/native_cli_contract_test.py
            $<TARGET_FILE:suzume-cli>
  )
  set_tests_properties(native_cli_contract PROPERTIES
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  )
endif()

# Removed suzume.hpp names: each source must fail to compile. The control source
# uses every replacement and must build, so a failure proves the name is gone
# rather than that the setup is broken.
set(SUZUME_HPP_REMOVED_NAMES
  morpheme_lemma
  last_error
  last_error_code
  load_user_dictionary_count
  tokenizer_version
  valid
  load_binary_dictionary_pointer
  tag_options_use_lemma
  options_skip_user_dictionary
  options_scorer_options_json
  default_constructor
  options_constructor
)
foreach(removed_name IN LISTS SUZUME_HPP_REMOVED_NAMES ITEMS control)
  set(removed_target suzume_hpp_removed_${removed_name})
  add_executable(${removed_target} EXCLUDE_FROM_ALL cpp_removed/${removed_name}.cpp)
  target_link_libraries(${removed_target} PRIVATE suzume)
  if(NOT MSVC)
    # The wrapper promises to build without exceptions; the control target proves it.
    target_compile_options(${removed_target} PRIVATE -fno-exceptions)
  endif()
  add_test(
    NAME ${removed_target}
    COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target ${removed_target}
  )
  if(NOT removed_name STREQUAL "control")
    set_tests_properties(${removed_target} PROPERTIES WILL_FAIL TRUE)
  endif()
endforeach()
