/**
 * @file arguments.cc
 * @brief Resolves optional keyword spellings without converting an entire dictionary.
 */

#include "arguments.h"

#include <Python.h>

namespace XOS::Python {

/**
 * @brief Resolve one argument while distinguishing absent values from explicit None.
 * @param index Relative positional index.
 * @param name UTF-8 keyword, empty for positional-only lookup.
 * @return Borrowed object, or null if omitted.
 * @throws std::exception If the argument was supplied twice or lookup failed.
 */
Detail::Handle Arguments::Find(std::size_t index, std::string_view name) const {
    /*
     * The call frame owns both objects until the native callback returns.
     */
    auto positional = index < size_ ? PyTuple_GET_ITEM(args_, offset_ + index) : nullptr;
    if (!keywords_ || name.empty()) {
        return positional;
    }
    auto named = PyDict_GetItemWithError(keywords_, Detail::WriteText(name).Get());
    if (!named && PyErr_Occurred()) {
        Detail::Raise();
    }
    if (named && positional) {
        throw std::invalid_argument("multiple values for argument " + std::string(name));
    }
    return named ? named : positional;
}

}
