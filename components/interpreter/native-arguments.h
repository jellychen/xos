/**
 * @file native-arguments.h
 * @brief Borrows JavaScript arguments and materializes data or object handles on demand.
 */

#ifndef COMPONENTS_INTERPRETER_NATIVE_ARGUMENTS_H
#define COMPONENTS_INTERPRETER_NATIVE_ARGUMENTS_H

#include "array-buffer.h"
#include "data-conversion.h"
#include "native-object.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace XOS::Interpreter {

/**
 * @brief Send JavaScript undefined as a binding, call argument or native callback result.
 * @details Data snapshots still represent both undefined and null with a null Value.
 */
struct Undefined final {};

namespace Detail {

class ObjectHandle;
class Runtime;

/**
 * @brief Owned data or handles, with borrowed text and bytes for synchronous operations only.
 */
using NativeValue = std::variant<
    Value,
    std::shared_ptr<ObjectHandle>,
    std::span<const std::byte>,
    NativeObject,
    std::string_view,
    ArrayBuffer,
    Undefined>;

/**
 * @brief Borrows one engine callback's arguments and their native data scratch space.
 */
class NativeArguments final {
public:

    /**
     * @brief Count the arguments without converting them.
     * @return Number of actual JavaScript arguments.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return count_;
    }

    /**
     * @brief Test for null or undefined without copying an object or invoking getters.
     * @param index Argument position, already validated against Size.
     * @return True for either nullish value.
     */
    [[nodiscard]] bool IsNullish(std::size_t index) const noexcept;

    /**
     * @brief Inspect a primitive string without invoking user conversion hooks.
     * @param index Zero-based position in the active call.
     * @return False for missing or non-string arguments.
     */
    [[nodiscard]] bool IsString(std::size_t index) const noexcept;

    /**
     * @brief Read a JavaScript Number with an exact signed 32-bit integer representation.
     * @param index Argument position, already validated against Size.
     * @return Integer, or nullopt for arguments that need the general converter.
     */
    [[nodiscard]] std::optional<std::int32_t> ReadInt32(std::size_t index) const;

    /**
     * @brief Read a finite JavaScript Number directly, without coercion or scratch storage.
     * @param index Argument position, already validated against Size.
     * @return Number or nullopt when the general converter must handle the value.
     */
    [[nodiscard]] std::optional<double> ReadDouble(std::size_t index) const;

    /**
     * @brief Read a Boolean without applying JavaScript truthiness.
     * @param index Argument position, already validated against Size.
     * @return Boolean or nullopt for other argument types.
     */
    [[nodiscard]] std::optional<bool> ReadBool(std::size_t index) const;

    /**
     * @brief Pin the original ArrayBuffer without allocating a persistent JS handle.
     * @param index Argument position, already validated against Size.
     * @return Shared access to the original fixed byte range.
     * @throws std::exception If the input is not a supported writable ArrayBuffer.
     */
    [[nodiscard]] ArrayBuffer ReadBuffer(std::size_t index) const;

    /**
     * @brief Convert one argument into owned data.
     * @param index Argument position, already validated against Size.
     * @param fields Optional selection of top-level record properties.
     * @return Transferred value.
     */
    [[nodiscard]] Value ReadValue(std::size_t index, FieldSelection fields = nullptr) const;

    /**
     * @brief Convert one argument and keep its data available to native views.
     * @param index Argument position, already validated against Size.
     * @param fields Optional selection of top-level record properties.
     * @return Value available until the native call returns.
     */
    [[nodiscard]] const Value& BorrowValue(std::size_t index, FieldSelection fields = nullptr)
        const;

    /**
     * @brief Retain one argument by JavaScript object identity.
     * @param index Argument position, already validated against Size.
     * @return Persistent handle that can outlive the native call.
     */
    [[nodiscard]] std::shared_ptr<ObjectHandle> ReadHandle(std::size_t index) const;

    /**
     * @brief Share ownership of the C++ instance wrapped by this argument.
     * @param index Argument position, already validated against Size.
     * @param nativeType Exact registered C++ type expected by the callback.
     * @return Shared native ownership or an empty pointer for a nullish argument.
     */
    [[nodiscard]] std::shared_ptr<void> ReadNativeObject(std::size_t index, const void* nativeType)
        const;

    /**
     * @brief Convert every argument into data in JavaScript order.
     * @return Span borrowed until the native call returns.
     */
    [[nodiscard]] std::span<const Value> ReadValues() const;

private:

    /**
     * @brief Allows the active runtime to create an adapter for its callback.
     */
    friend class Runtime;

    /**
     * @brief Bind the current callback information without converting its arguments.
     * @param runtime Entered runtime that owns the arguments.
     * @param info Engine callback information valid until the synchronous native call returns.
     * @param count Number of arguments passed from JavaScript.
     */
    NativeArguments(Runtime& runtime, const void* info, std::size_t count)
        : runtime_(runtime), info_(info), count_(count) {
    }

    /**
     * @brief Initialize storage on first use and keep its address stable for the call.
     * @return Scratch value slots, one per argument.
     */
    [[nodiscard]] std::span<Value> GetScratch() const;

    /**
     * @brief Runtime borrowed until the call completes.
     */
    Runtime& runtime_;

    /**
     * @brief Borrowed callback information whose type is private to the selected backend.
     */
    const void* info_;

    /**
     * @brief Number of arguments available from the active callback.
     */
    std::size_t count_;

    /**
     * @brief Inline storage for typical calls that borrow transferred data.
     */
    using InlineValues = std::array<Value, 8>;

    /**
     * @brief Slots created only for borrowed views and dynamic argument lists.
     */
    mutable std::variant<std::monostate, InlineValues, std::vector<Value>> scratch_;
};

}  // namespace Detail
}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_NATIVE_ARGUMENTS_H
