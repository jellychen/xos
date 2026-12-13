/**
 * @file pp-compatibility-policy.h
 * @brief Declares optional pinned glslang capability and macro compatibility.
 */

#ifndef TSCC_PP_COMPATIBILITY_POLICY_H
#define TSCC_PP_COMPATIBILITY_POLICY_H

#include <cstddef>
#include <string_view>

#include "pp-common.h"

namespace XOS::TSCC::PP {

class TParseContextBase;

/**
 * @brief Tests a pinned reference-supported extension without allocating names.
 * @param name Case-sensitive extension name.
 * @return Whether the reference recognizes it.
 */
bool PpGlslangExtensionSupported(std::string_view name) noexcept;

/**
 * @brief Appends the reference's extension macros for an explicit language version.
 * @param preamble Owned setup text receiving macro definitions.
 * @param version Numeric GLSL or ESSL version.
 * @param es Whether to use ESSL capabilities.
 */
void PpAppendGlslangPredefines(TString& preamble, int version, bool es);

/**
 * @brief Checks an extension macro without constructing a directive or interning its name.
 * @param name Exact macro name.
 * @param version Effective initial GLSL or ESSL version.
 * @param es Whether to select ESSL rules.
 * @return Whether the initial replacement list is the single integer token 1.
 */
bool PpGlslangPredefinedMacro(std::string_view name, int version, bool es) noexcept;

/**
 * @brief Counts statically recognized reference extension identities.
 * @return Number of immutable names.
 */
std::size_t PpGlslangExtensionCount() noexcept;

/**
 * @brief Returns one immutable reference extension identity.
 * @param index Index smaller than PpGlslangExtensionCount.
 * @return Borrowed name, or empty for an invalid index.
 */
std::string_view PpGlslangExtensionName(std::size_t index) noexcept;

/**
 * @brief Propagates the reference's explicit extension aliases and dependencies.
 * @param context Active request context receiving only behavior-state updates.
 * @param line Directive line used by any dependency diagnostics.
 * @param name Parent extension identity.
 * @param behavior Borrowed validated enable/require/warn/disable spelling.
 */
void PpPropagateCompatibilityExtensions(
    TParseContextBase& context,
    int                line,
    std::string_view   name,
    const char*        behavior);
}

#endif
