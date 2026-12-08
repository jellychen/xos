/**
 * @file subprocess-options.h
 * @brief Defines child environment, working directory, and standard stream selection.
 */

#ifndef COMMON_PROCESS_SUBPROCESS_OPTIONS_H
#define COMMON_PROCESS_SUBPROCESS_OPTIONS_H

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace XOS::Common::Subprocess {

/**
 * @brief Specifies how a child standard stream is connected.
 */
enum class Redirect {
    /**
     * @brief Use the corresponding standard stream of the parent.
     */
    INHERIT,
    /**
     * @brief Create a pipe with an endpoint accessible from Popen.
     */
    PIPE,
    /**
     * @brief Read EOF on input or discard writes on output.
     */
    DEVNULL,
    /**
     * @brief Connect standard error to the child's standard output.
     */
    STDOUT,
    /**
     * @brief Borrow the corresponding native handle supplied in Options.
     */
    FILE,
};

/**
 * @brief Complete replacement child environment, with UTF-8 names and values.
 */
using Environment = std::map<std::string, std::string, std::less<>>;

/**
 * @brief Configuration borrowed for the duration of child creation.
 */
struct Options {
    /**
     * @brief Working directory for the child, empty to inherit the current directory.
     */
    std::filesystem::path directory_;
    /**
     * @brief Replacement environment, or null to inherit. An empty mapping clears it.
     */
    const Environment* environment_ = nullptr;
    /**
     * @brief Standard input connection.
     */
    Redirect stdin_ = Redirect::INHERIT;
    /**
     * @brief Standard output connection.
     */
    Redirect stdout_ = Redirect::INHERIT;
    /**
     * @brief Standard error connection, optionally merged with standard output.
     */
    Redirect stderr_ = Redirect::INHERIT;
    /**
     * @brief Borrowed native handles in stdin, stdout, and stderr order.
     * @details Supply an entry only with FILE. The source must stay open until launch returns.
     *          Redirection uses the native file position shared by duplicated handles.
     */
    std::array<std::optional<std::intptr_t>, 3> file_handles_{};
};

}  // namespace XOS::Common::Subprocess

#endif  // COMMON_PROCESS_SUBPROCESS_OPTIONS_H
