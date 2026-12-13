/**
 * @file pp-include-result.h
 * @brief Describes borrowed include text and its logical source name.
 */

#ifndef TSCC_PP_INCLUDE_RESULT_H
#define TSCC_PP_INCLUDE_RESULT_H

#include "pp-common.h"

namespace XOS::TSCC::PP {

/**
 * @brief Describes borrowed include text and its logical source name.
 */
struct IncludeResult {
    /**
     * @brief Logical include filename. An empty name indicates failed resolution.
     */
    std::string header_name_;

    /**
     * @brief Borrowed include bytes; must remain valid until the include result is released.
     */
    const char* header_data_;

    /**
     * @brief Number of readable bytes in header_data_; the bytes need not end with NUL.
     */
    size_t header_length_;

    /**
     * @brief Pool-owned include source or failure message backing header_data_.
     */
    TString text_;
};

}  // namespace XOS::TSCC::PP

#endif
