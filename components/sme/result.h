/**
 * @file result.h
 * @brief Keep results independent of external libraries.
 */

#ifndef XOS_SME_RESULT_H
#define XOS_SME_RESULT_H

#include <system_error>
#include <utility>
#include <variant>

namespace XOS::Sme {

/**
 * @brief Hold a successful value or a system error. Check before accessing the value.
 * @tparam T Owned success type.
 */
template <class T>
class [[nodiscard]] Result final {
public:

    /**
     * @brief Adopt a successful nonthrowing movable value.
     * @param value Object moved into this result.
     */
    Result(T&& value) noexcept : storage_(std::move(value)) {
    }

    /**
     * @brief Capture an operating system error.
     * @param error Cause of failure.
     */
    Result(std::error_code error) noexcept : storage_(error) {
    }

    /**
     * @brief Capture a portable failure.
     * @param error Cause of failure.
     */
    Result(std::errc error) noexcept : storage_(std::make_error_code(error)) {
    }

    /**
     * @brief Test the active alternative.
     * @return True on success.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return storage_.index() == 0;
    }

    /**
     * @brief Inspect the failure without throwing.
     * @return Empty code on success.
     */
    [[nodiscard]] std::error_code GetError() const noexcept {
        return *this ? std::error_code{} : std::get<1>(storage_);
    }

    /**
     * @brief Borrow the owned result.
     * @return Value valid for the lifetime of this result.
     * @throws std::bad_variant_access On failure.
     */
    [[nodiscard]] T& GetValue() & {
        return std::get<0>(storage_);
    }

    /**
     * @brief Borrow the immutable result.
     * @return Value valid for the lifetime of this result.
     * @throws std::bad_variant_access On failure.
     */
    [[nodiscard]] const T& GetValue() const& {
        return std::get<0>(storage_);
    }

    /**
     * @brief Extract the successful object.
     * @return Owned value ready to move.
     * @throws std::bad_variant_access On failure.
     */
    [[nodiscard]] T&& GetValue() && {
        return std::get<0>(std::move(storage_));
    }

    /**
     * @brief Access a checked successful result.
     * @return Pointer to the value or null on failure.
     */
    [[nodiscard]] T* operator->() noexcept {
        return std::get_if<0>(&storage_);
    }

    /**
     * @brief Access a checked immutable result.
     * @return Pointer to the value or null on failure.
     */
    [[nodiscard]] const T* operator->() const noexcept {
        return std::get_if<0>(&storage_);
    }

private:

    /**
     * @brief Active result alternative.
     */
    std::variant<T, std::error_code> storage_;
};

}  // namespace XOS::Sme

#endif  // XOS_SME_RESULT_H
