/**
 * @file mode.cc
 * @brief Parses single-action open modes before any native file is touched.
 */

#include "mode.h"

namespace XOS::IO {

/**
 * @brief Validate each mode flag and require one primary action.
 * @param mode Borrowed file mode.
 * @return Parsed mode or invalid_argument.
 */
Result<Mode> ParseMode(std::string_view mode) noexcept {
    const auto invalid = std::make_error_code(std::errc::invalid_argument);
    Mode       parsed{.action_ = '\0'};
    char       format = '\0';
    for (const auto flag : mode) {
        switch (flag) {
        case 'r':
        case 'w':
        case 'a':
        case 'x':
            if (parsed.action_) {
                return Result<Mode>::Failure(invalid);
            }
            parsed.action_ = flag;
            break;
        case '+':
            if (parsed.update_) {
                return Result<Mode>::Failure(invalid);
            }
            parsed.update_ = true;
            break;
        case 'b':
        case 't':
            if (format) {
                return Result<Mode>::Failure(invalid);
            }
            format = flag;
            break;
        default: return Result<Mode>::Failure(invalid);
        }
    }
    parsed.binary_ = format == 'b';
    return parsed.action_ ? Result<Mode>::Success(parsed) : Result<Mode>::Failure(invalid);
}

}  // namespace XOS::IO
