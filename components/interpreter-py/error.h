/**
 * @file error.h
 * @brief Preserves a Python exception and a printable traceback across the C++ boundary.
 */

#ifndef COMPONENTS_INTERPRETER_PY_ERROR_H
#define COMPONENTS_INTERPRETER_PY_ERROR_H

#include "object.h"

#include <stdexcept>
#include <string>

namespace XOS::Python {

/*
 * Keep one exception type identity across independently compiled hosts and shared libraries.
 */
#if __has_cpp_attribute(gnu::visibility)
#define XOS_PYTHON_EXCEPTION_API [[gnu::visibility("default")]]
#else
#define XOS_PYTHON_EXCEPTION_API
#endif

/**
 * @brief A Python exception caught during execution, lookup or conversion.
 * @details what() contains the formatted traceback. A nested callback that propagates this
 *          exception restores the original Python exception object and its traceback.
 */
class XOS_PYTHON_EXCEPTION_API Error final : public std::runtime_error {
public:

    /**
     * @brief Read the original Python exception class name.
     * @return Name borrowed for the lifetime of this diagnostic.
     */
    [[nodiscard]] std::string_view Type() const noexcept {
        return type_;
    }

private:

    friend void           Detail::Raise();
    friend Detail::Handle Detail::TranslateException() noexcept;

    /**
     * @brief Capture a normalized exception while the Python lock is held.
     * @param value Owned exception instance.
     * @param diagnostic Formatted traceback copied into the standard exception.
     */
    Error(Detail::Owned value, const std::string& diagnostic);

    /**
     * @brief Restore the original instance as the pending Python exception.
     */
    void Restore() const noexcept;

    /**
     * @brief Strong reference keeping the exception and traceback alive.
     */
    Object value_;

    /**
     * @brief Exception type name copied while the lock is held.
     */
    std::string type_;
};

#undef XOS_PYTHON_EXCEPTION_API

}

#endif
