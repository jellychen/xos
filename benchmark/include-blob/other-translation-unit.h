/**
 * @file other-translation-unit.h
 * @brief Declares a second consumer of the binary fixture.
 */

#ifndef XOS_BENCHMARK_INCLUDE_BLOB_OTHER_TRANSLATION_UNIT_H
#define XOS_BENCHMARK_INCLUDE_BLOB_OTHER_TRANSLATION_UNIT_H

namespace XOS::IncludeBlob::Test {

/**
 * @brief Retrieves the address of the binary fixture from another translation unit.
 * @return Pointer to the same static storage that the main test uses.
 */
[[nodiscard]] const char* OtherAddress() noexcept;

}

#endif  // XOS_BENCHMARK_INCLUDE_BLOB_OTHER_TRANSLATION_UNIT_H
