/**
 * @file arguments.h
 * @brief Provides a borrowed view of positional and named arguments for dynamic callbacks.
 */

#ifndef COMPONENTS_INTERPRETER_PY_ARGUMENTS_H
#define COMPONENTS_INTERPRETER_PY_ARGUMENTS_H

#include "conversion.h"

namespace XOS::Python {
namespace Detail {

/**
 * @brief Dispatch a callable whose last parameter receives the remaining arguments.
 * @param self Native function owner.
 * @param args Borrowed positional tuple.
 * @param keywords Borrowed keyword dictionary or null for no keywords.
 * @return New Python reference or null with an exception pending.
 */
template <auto Resolve, class... Args>
Handle DispatchDynamic(Handle self, Handle args, Handle keywords) noexcept;

}

/**
 * @brief Accept const Arguments& as the last parameter to opt into dynamic Python calls.
 * @details Fixed parameters consume positional inputs first. This view is valid only within
 *          the current callback. Values returned by its accessors have independent ownership.
 */
class Arguments final {
public:

    /**
     * @brief Prevent copying a borrowed call frame.
     * @param other Existing frame.
     */
    Arguments(const Arguments& other) = delete;

    /**
     * @brief Prevent replacing a borrowed call frame.
     * @param other Existing frame.
     * @return Unavailable assignment result.
     */
    Arguments& operator=(const Arguments& other) = delete;

    /**
     * @brief Count remaining positional inputs.
     * @return Number of valid zero-based indices.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return size_;
    }

    /**
     * @brief Read one required positional input with an optional keyword spelling.
     * @param index Position relative to the first unconsumed argument.
     * @param name Alternative keyword, empty for a positional-only input.
     * @return Converted input.
     * @throws std::exception For missing, duplicate or incompatible values.
     */
    template <class T = Object>
    [[nodiscard]] T Get(std::size_t index, std::string_view name = {}) const {
        auto value = Find(index, name);
        if (!value) {
            throw std::invalid_argument("missing required Python argument");
        }
        return Detail::Read<T>(value);
    }

    /**
     * @brief Read a positional or named argument with a default for omission.
     * @param index Position relative to the first unconsumed argument.
     * @param name Alternative keyword, empty for positional-only input.
     * @param fallback Value copied when neither form was supplied.
     * @return Converted argument or the default.
     * @throws std::exception For duplicate or incompatible values.
     */
    template <class T>
    [[nodiscard]] T GetOr(std::size_t index, std::string_view name, const T& fallback) const {
        auto value = Find(index, name);
        return value ? Detail::Read<T>(value) : fallback;
    }

    /**
     * @brief Retrieve all named inputs without consuming any of them.
     * @return Retained dictionary or a converted host mapping.
     * @throws std::exception On allocation or conversion failure.
     */
    template <class T = Object>
    [[nodiscard]] T Keywords() const {
        return Detail::Read<T>(keywords_ ? keywords_ : Detail::Dictionary().Get());
    }

private:

    template <auto Resolve, class... Args>
    friend Detail::Handle Detail::DispatchDynamic(
        Detail::Handle self,
        Detail::Handle args,
        Detail::Handle keywords) noexcept;

    /**
     * @brief Borrow the portion of a call after its statically typed prefix.
     * @param args Positional tuple.
     * @param keywords Keyword dictionary, null when omitted.
     * @param offset Number of fixed positional inputs already converted.
     * @param size Remaining positional count.
     */
    Arguments(
        Detail::Handle args,
        Detail::Handle keywords,
        std::size_t    offset,
        std::size_t    size) noexcept
        : args_(args), keywords_(keywords), offset_(offset), size_(size) {
    }

    /**
     * @brief Resolve either spelling and reject ambiguous assignments.
     * @param index Relative positional index.
     * @param name Optional keyword.
     * @return Borrowed value or null for a missing input.
     * @throws std::exception For a duplicate input or a lookup failure.
     */
    [[nodiscard]] Detail::Handle Find(std::size_t index, std::string_view name) const;

    /**
     * @brief Borrowed positional tuple and optional keyword dictionary.
     */
    Detail::Handle args_;
    Detail::Handle keywords_;

    /**
     * @brief Fixed prefix length and remaining positional count.
     */
    std::size_t offset_;
    std::size_t size_;
};

}

#endif
