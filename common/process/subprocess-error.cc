/**
 * @file subprocess-error.cc
 * @brief Defines the error category for child exit failures.
 */

#include "subprocess-error.h"

namespace XOS::Common::Subprocess {
namespace {

/**
 * @brief Distinguishes child return codes from operating system errors.
 */
class SubprocessCategory final : public std::error_category {
public:

    /**
     * @brief Identify this category across calls.
     * @return Static category name.
     */
    const char* name() const noexcept override {
        return "subprocess";
    }

    /**
     * @brief Describe a code in this category.
     * @param value Integer error selector.
     * @return Human-readable child error message.
     */
    std::string message(int value) const override {
        return value == static_cast<int>(Errc::CHILD_FAILED) ? "Child exited unsuccessfully"
                                                             : "Unknown subprocess error";
    }
};

}  // namespace

/**
 * @brief Construct a typed subprocess error.
 * @param error Subprocess error selector.
 * @return Error code in the subprocess category.
 */
std::error_code MakeError(Errc error) noexcept {
    static const SubprocessCategory category;
    return {static_cast<int>(error), category};
}

}  // namespace XOS::Common::Subprocess
