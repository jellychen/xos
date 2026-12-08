/**
 * @file value.h
 * @brief Defines an owned tree of configuration values.
 */

#ifndef COMMON_TYPES_VALUE_H
#define COMMON_TYPES_VALUE_H

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace XOS::Common {

struct ValueObject;

/**
 * @brief Holds a null, boolean, integer, floating-point number, string, array or object.
 * @details Container payloads are immutable and may share ownership between copies. Scalar
 *          payloads are owned by the containing value. Moving a value leaves its source null.
 */
class Value final {
public:

    /**
     * @brief Ordered tree values owned by an array node.
     */
    using Array = std::vector<Value>;

    /**
     * @brief Named tree values owned by an object node.
     */
    using Object = ValueObject;

    /**
     * @brief Construct a null value.
     */
    Value() noexcept = default;

    /**
     * @brief Construct a boolean value.
     * @param boolean Stored flag.
     */
    explicit Value(bool boolean) noexcept;

    /**
     * @brief Construct a signed integer value.
     * @param integer Stored 64-bit integer.
     */
    explicit Value(std::int64_t integer) noexcept;

    /**
     * @brief Construct a finite decimal value.
     * @param number Stored floating-point number.
     * @throws std::invalid_argument If the number is infinite or NaN.
     */
    explicit Value(double number);

    /**
     * @brief Own a text payload.
     * @param text Owned bytes. Text serializers may impose encoding constraints.
     */
    explicit Value(std::string text) noexcept;

    /**
     * @brief Own a copy of a string literal or a null-terminated string.
     * @param text Borrowed null-terminated text.
     * @throws std::invalid_argument If text is null.
     * @throws std::bad_alloc If copying the text cannot allocate storage.
     */
    explicit Value(const char* text);

    /**
     * @brief Own an array of values.
     * @param items Contents to move into immutable storage.
     * @throws std::bad_alloc If allocating the array owner fails.
     */
    explicit Value(Array items);

    /**
     * @brief Own a dictionary of values.
     * @param object Contents to move into immutable storage.
     * @throws std::bad_alloc If allocating the object owner fails.
     */
    explicit Value(Object object);

    /**
     * @brief Copy scalar data and share immutable container storage.
     * @param other Value to copy.
     * @throws std::bad_alloc If copying a string cannot allocate storage.
     */
    Value(const Value& other) = default;

    /**
     * @brief Copy a value with replacement after successful allocation.
     * @param other Value to copy.
     * @return This instance.
     * @throws std::bad_alloc If copying a string cannot allocate storage.
     */
    Value& operator=(const Value& other);

    /**
     * @brief Transfer the current payload and leave the source null.
     * @param other Value to move from.
     */
    Value(Value&& other) noexcept;

    /**
     * @brief Replace the payload and leave a distinct source null.
     * @param other Value to move from.
     * @return This instance.
     */
    Value& operator=(Value&& other) noexcept;

    /**
     * @brief Check whether the current node represents null.
     * @return True when no payload is stored.
     */
    [[nodiscard]] bool IsNull() const noexcept;

    /**
     * @brief Borrow a scalar if it has the requested type.
     * @tparam T One of bool, std::int64_t, double or std::string.
     * @return Pointer to the payload or nullptr. A pointer is valid while the value is unchanged.
     */
    template <class T>
    [[nodiscard]] const T* GetScalar() const noexcept {
        return std::get_if<T>(&data_);
    }

    /**
     * @brief Borrow this node's immutable array, if present.
     * @return Items or nullptr when the node has another type.
     */
    [[nodiscard]] const Array* GetArray() const noexcept;

    /**
     * @brief Borrow this node's immutable object, if present.
     * @return Object or nullptr when the node has another type.
     */
    [[nodiscard]] const Object* GetObject() const noexcept;

    /**
     * @brief Look up a property in an object value.
     * @param name Case-sensitive property name.
     * @return Borrowed property value or nullptr when absent or when the node is not an object.
     */
    [[nodiscard]] const Value* Find(std::string_view name) const;

    /**
     * @brief Borrows a scalar property with the requested type.
     * @param name Case-sensitive property name.
     * @return Borrowed property, or nullptr when missing or of a different type.
     */
    template <class T>
    [[nodiscard]] const T* FindScalar(std::string_view name) const& {
        const auto* property = Find(name);
        return property ? property->GetScalar<T>() : nullptr;
    }

    /**
     * @brief Disallow borrowing a scalar property from an expiring value.
     * @param name Case-sensitive property name.
     * @return Deleted overload. Use a value whose lifetime covers the borrow.
     */
    template <class T>
    const T* FindScalar(std::string_view name) const&& = delete;

private:

    /**
     * @brief Fixed scalar alternatives and shared owners for recursively immutable containers.
     */
    using Storage = std::variant<
        std::monostate,
        bool,
        std::int64_t,
        double,
        std::string,
        std::shared_ptr<const Array>,
        std::shared_ptr<const Object>>;

    /**
     * @brief Current payload, initialized to the null alternative.
     */
    Storage data_;
};

/**
 * @brief Owns the property names and values used to construct an object node.
 */
struct ValueObject {
    /**
     * @brief Unique property names in bytewise order, with transparent lookup by string view.
     */
    std::map<std::string, Value, std::less<>> entries_;
};

}  // namespace XOS::Common

#endif  // COMMON_TYPES_VALUE_H
