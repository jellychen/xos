/**
 * @file command-line.cc
 * @brief Implements explicit, portable argv switch parsing.
 */

#include "command-line.h"

namespace XOS::Common {

/**
 * @brief Separate switches from positional tokens without reparsing shell syntax.
 * @param argv Program name and already-separated arguments.
 * @throws std::bad_alloc If copied argument storage cannot be allocated.
 */
CommandLine::CommandLine(std::span<const std::string_view> argv) {
    if (argv.empty()) {
        return;
    }
    program_ = argv.front();

    // The end-of-switch marker applies to the remaining tokens, including further markers.
    bool acceptSwitches = true;
    for (const auto token : argv.subspan(1)) {
        if (acceptSwitches && token == "--") {
            acceptSwitches = false;
            continue;
        }
        if (acceptSwitches && token.starts_with("--") && token[2] != '=') {
            // Split only the first equals sign so the entire value survives.
            const auto switchText = token.substr(2);
            const auto separator  = switchText.find('=');
            const auto value      = separator == std::string_view::npos
                                        ? std::string_view{}
                                        : switchText.substr(separator + 1);
            switches_.insert_or_assign(std::string(switchText.substr(0, separator)), value);
        } else {
            arguments_.emplace_back(token);
        }
    }
}

/**
 * @brief Borrow the copied executable name.
 * @return Executable name, possibly empty.
 */
std::string_view CommandLine::GetProgram() const noexcept {
    return program_;
}

/**
 * @brief Look up a switch without allocating a temporary key.
 * @param name Case-sensitive switch name.
 * @return Borrowed value when present.
 */
std::optional<std::string_view> CommandLine::FindSwitch(std::string_view name) const {
    const auto found = switches_.find(name);
    if (found == switches_.end()) {
        return std::nullopt;
    }
    return found->second;
}

/**
 * @brief Borrow positional tokens.
 * @return Positional arguments in the order supplied to the parser.
 */
std::span<const std::string> CommandLine::GetArguments() const noexcept {
    return arguments_;
}

}  // namespace XOS::Common
