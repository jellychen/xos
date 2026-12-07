/**
 * @file command-line.h
 * @brief Parses an already-tokenized command line into switches and arguments.
 */

#ifndef COMMON_PROCESS_COMMAND_LINE_H
#define COMMON_PROCESS_COMMAND_LINE_H

#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Common {

/**
 * @brief Owns a parsed executable name, named switches and positional arguments.
 * @details Parse an argv-style list including the program name. Switches use
 *          --name or --name=value. After --, every token is positional.
 *          The value from the last occurrence of a switch wins.
 */
class CommandLine final {
public:

    /**
     * @brief Parse and copy the supplied arguments.
     * @param argv Tokenized arguments beginning with the executable name, or an empty span.
     * @throws std::bad_alloc If arguments or switches cannot be stored.
     */
    explicit CommandLine(std::span<const std::string_view> argv);

    /**
     * @brief Read the executable name from the first token.
     * @return View valid while this command line is unchanged. Empty if no name was supplied.
     */
    [[nodiscard]] std::string_view GetProgram() const noexcept;

    /**
     * @brief Find a switch by its case-sensitive name.
     * @param name Switch name excluding the leading dashes.
     * @return Stored value or an empty optional when the switch is absent. A bare switch yields
     *         an empty string view. A returned view is valid while this command line is unchanged.
     */
    [[nodiscard]] std::optional<std::string_view> FindSwitch(std::string_view name) const;

    /**
     * @brief Read positional arguments in input order.
     * @return Borrowed arguments valid while this command line is unchanged.
     */
    [[nodiscard]] std::span<const std::string> GetArguments() const noexcept;

private:

    /**
     * @brief Executable name copied from argv zero.
     */
    std::string program_;

    /**
     * @brief Last value for each switch, with transparent lookup by string view.
     */
    std::map<std::string, std::string, std::less<>> switches_;

    /**
     * @brief Positional arguments in input order.
     */
    std::vector<std::string> arguments_;
};

}  // namespace XOS::Common

#endif  // COMMON_PROCESS_COMMAND_LINE_H
