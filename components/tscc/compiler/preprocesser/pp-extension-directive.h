/**
 * @file pp-extension-directive.h
 * @brief Public C++ value record for an active extension directive.
 */

#ifndef TSCC_PP_EXTENSION_DIRECTIVE_H
#define TSCC_PP_EXTENSION_DIRECTIVE_H

#include <cstdint>
#include <string>

namespace XOS::TSCC::PP {

/**
 * @brief Preserves one active #extension directive in its original processing order.
 */
struct ExtensionDirective {
    /**
     * @brief Extension name, including all for a directive affecting every supported extension.
     */
    std::string name_;

    /**
     * @brief Requested require, enable, warn or disable behavior.
     */
    std::string behavior_;

    /**
     * @brief Logical filename or numeric source-string identifier at the directive.
     */
    std::string source_;

    /**
     * @brief Logical source line containing the directive.
     */
    std::int64_t line_ = 0;
};
}  // namespace XOS::TSCC::PP

#endif
