/**
 * @file value.h
 * @brief Defines compact values and guarded container writes for in-process module handoff.
 */

#ifndef COMPONENTS_VAL_VALUE_H
#define COMPONENTS_VAL_VALUE_H

#include "system-support.h"
#include "type.h"

#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// Windows GDI defines GetObject as an A/W selection macro.
#ifdef GetObject
#pragma push_macro("GetObject")
#undef GetObject
#define XOS_VAL_RESTORE_GET_OBJECT
#endif

namespace XOS::Val {

struct Member;

namespace Detail {

struct Payload;
class Decoder;

}  // namespace Detail

/**
 * @brief Owns a scalar, text, array or object with cheap, non-throwing copies.
 * @details A write updates uniquely owned storage or detaches a shared payload.
 *          Distinct handles can be used concurrently after thread-safe publication.
 *          Changing a handle requires exclusive access to that handle and its borrows.
 */
class Value final {
public:

    /**
     * @brief Construct a null value.
     */
    Value() noexcept = default;

    /**
     * @brief Construct a null value from nullptr.
     */
    Value(std::nullptr_t) noexcept {
    }

    /**
     * @brief Store a flag inline.
     * @param flag Value to store.
     */
    Value(bool flag) noexcept : type_(Type::BOOL) {
        data_.boolean_ = flag;
    }

    /**
     * @brief Store an integer inline with its original signedness.
     * @param number Integer up to 64 bits.
     */
    template <std::integral T>
        requires(!std::same_as<T, bool> && sizeof(T) <= sizeof(std::uint64_t))
    Value(T number) noexcept {
        if constexpr (std::is_signed_v<T>) {
            type_         = Type::INT64;
            data_.signed_ = static_cast<std::int64_t>(number);
        } else {
            type_           = Type::UINT64;
            data_.unsigned_ = static_cast<std::uint64_t>(number);
        }
    }

    /**
     * @brief Store a finite number inline.
     * @param number Number to store.
     * @throws std::invalid_argument If the number is infinite or NaN.
     */
    Value(double number);

    /**
     * @brief Own a copy of a byte string, including any embedded zeros.
     * @param text Text borrowed for the duration of construction.
     * @throws std::bad_alloc If long text cannot be allocated.
     */
    Value(std::string_view text);

    /**
     * @brief Own a copy of a byte string.
     * @param text Text borrowed for the duration of construction.
     * @throws std::bad_alloc If long text cannot be allocated.
     */
    Value(const std::string& text) : Value(std::string_view(text)) {
    }

    /**
     * @brief Take ownership of a large string's buffer or pack a small string directly.
     * @param text String whose existing allocation can be transferred.
     * @throws std::bad_alloc If allocating the ownership header fails.
     */
    Value(std::string&& text);

    /**
     * @brief Own a copy of a null-terminated string or store null.
     * @param text Null pointer or borrowed null-terminated bytes.
     * @throws std::bad_alloc If long text cannot be allocated.
     */
    Value(const char* text);

    /**
     * @brief Own a copy of arbitrary memory bytes.
     * @param bytes Borrowed source, copied before the call returns.
     * @return Buffer value that owns its bytes.
     * @throws std::bad_alloc If packed storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Value Buffer(std::span<const std::byte> bytes);

    /**
     * @brief Copy a byte span into owned buffer storage.
     * @param bytes Borrowed source.
     * @return Buffer value that owns its bytes.
     * @throws std::bad_alloc If packed storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Value Buffer(std::span<const std::uint8_t> bytes) {
        return Buffer(std::as_bytes(bytes));
    }

    /**
     * @brief Copy a list of byte literals into a buffer.
     * @param bytes Bytes copied in list order.
     * @return Buffer value that owns its bytes.
     * @throws std::bad_alloc If packed storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Value Buffer(std::initializer_list<std::uint8_t> bytes) {
        return Buffer(std::span<const std::uint8_t>(bytes.begin(), bytes.size()));
    }

    /**
     * @brief Consume an owned byte vector, adopting its allocation for payloads above eight bytes.
     * @param bytes Source emptied on success. Existing mutable aliases must no longer be used.
     * @return Buffer with the source bytes.
     * @throws std::bad_alloc If the ownership header cannot be allocated.
     */
    [[nodiscard]] static Value TakeBuffer(std::vector<std::uint8_t>&& bytes);

    /**
     * @brief Prevent implicit conversion of arbitrary pointers to boolean payloads.
     * @param pointer Unsupported pointer.
     */
    template <class T>
        requires(!std::same_as<T, char> && !std::same_as<T, const char>)
    Value(T* pointer) = delete;

    /**
     * @brief Copy a scalar or retain a shared payload.
     * @param other Handle to copy.
     */
    Value(const Value& other) noexcept
        : data_(other.data_),
          type_(other.type_),
          text_size_(other.text_size_),
          read_only_(other.read_only_) {
        if (HasPayload()) {
            Retain();
        }
    }

    /**
     * @brief Transfer the handle and leave the source null.
     * @param other Handle to move from.
     */
    Value(Value&& other) noexcept
        : data_(other.data_),
          type_(other.type_),
          text_size_(other.text_size_),
          read_only_(other.read_only_) {
        other.Clear();
    }

    /**
     * @brief Release any owned payload.
     */
    ~Value() {
        if (HasPayload()) {
            Release();
        }
    }

    /**
     * @brief Replace this handle with a copy.
     * @param other Handle to copy, possibly a child of this value.
     * @return This handle.
     */
    Value& operator=(const Value& other) noexcept {
        if (this == &other) {
            return *this;
        }
        return *this = Value(other);
    }

    /**
     * @brief Transfer a distinct handle and leave its source null.
     * @param other Handle to move from.
     * @return This handle.
     */
    Value& operator=(Value&& other) noexcept {
        if (this != &other) {
            // The source can be an element of the allocation this handle owns.
            const Storage incomingData     = other.data_;
            const Type    incomingType     = other.type_;
            const auto    incomingSize     = other.text_size_;
            const bool    incomingReadOnly = other.read_only_;
            other.Clear();
            if (HasPayload()) {
                Release();
            }
            data_      = incomingData;
            type_      = incomingType;
            text_size_ = incomingSize;
            read_only_ = incomingReadOnly;
        }
        return *this;
    }

    /**
     * @brief Pack a sequence into contiguous storage.
     * @param items Items borrowed for construction. Their heap payloads are retained.
     * @return Owned array in input order.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Value Array(std::span<const Value> items);

    /**
     * @brief Consume an owned sequence, adopting its buffer when suitably sized.
     * @param items Sequence to empty after a successful transfer. Once published, access elements
     *              through Val so that snapshots and write guards apply to every edit.
     * @return Array in the original order.
     * @throws std::bad_alloc If the ownership header or a compact allocation cannot be allocated.
     */
    [[nodiscard]] static Value TakeArray(std::vector<Value>&& items);

    /**
     * @brief Pack a sequence from an initializer list.
     * @param items Items borrowed for construction.
     * @return Owned array in input order.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Value Array(std::initializer_list<Value> items) {
        return Array(std::span<const Value>(items.begin(), items.size()));
    }

    /**
     * @brief Pack members and their key bytes into contiguous storage.
     * @param members Input members and keys borrowed for construction.
     * @return Owned object. A duplicate updates the value at its first position.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Value Object(std::span<const Member> members);

    /**
     * @brief Consume prepared members and move the values selected by their keys.
     * @param members Sequence cleared after success, keeping its storage available for reuse.
     *                Keys are copied before any input value is moved.
     * @return Owned object. A duplicate updates the value at its first position.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Value TakeObject(std::vector<Member>&& members);

    /**
     * @brief Pack members from an initializer list.
     * @param members Input members and keys borrowed for construction.
     * @return Owned object. A duplicate updates the value at its first position.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::length_error If the packed size cannot be represented.
     */
    [[nodiscard]] static Value Object(std::initializer_list<Member> members);

    /**
     * @brief Copy all descendants, text and keys into independent owned storage.
     * @return Owned tree with the same values and member order.
     * @throws std::bad_alloc If any copy or traversal storage cannot be allocated.
     */
    [[nodiscard]] Value Clone() const;

    /**
     * @brief Enable or disable container edits through this handle.
     * @param readOnly Whether Set and Append should reject writes.
     */
    void SetReadOnly(bool readOnly = true) noexcept {
        read_only_ = readOnly;
    }

    /**
     * @brief Check whether edits are disabled through this handle.
     * @return True when Set and Append reject writes.
     */
    [[nodiscard]] bool IsReadOnly() const noexcept {
        return read_only_;
    }

    /**
     * @brief Add or replace an object entry using an exact key.
     * @param key Borrowed key bytes.
     * @param value New entry value.
     * @return True on success, false for a read-only handle or non-object value.
     * @throws std::bad_alloc If packed storage must grow or detach and allocation fails.
     * @throws std::length_error If the new packed size cannot be represented.
     */
    [[nodiscard]] bool Set(std::string_view key, Value value);

    /**
     * @brief Replace an existing array element.
     * @param index Zero-based offset of an existing element.
     * @param value New element value.
     * @return True on success, false on a read-only handle, wrong type, or missing index.
     * @throws std::bad_alloc If detaching a shared array fails.
     */
    [[nodiscard]] bool Set(std::size_t index, Value value);

    /**
     * @brief Add an element to the end of an array.
     * @param value New element value.
     * @return True on success, false for a read-only handle or non-array value.
     * @throws std::bad_alloc If allocating packed storage fails.
     * @throws std::length_error If the new packed size cannot be represented.
     */
    [[nodiscard]] bool Append(Value value);

    /**
     * @brief Read the exact runtime type.
     * @return Stored type before conversion.
     */
    [[nodiscard]] Type GetType() const noexcept {
        return type_;
    }

    /**
     * @brief Read a stable name for the stored type without converting the payload.
     * @return Lowercase type name with static storage duration.
     */
    [[nodiscard]] std::string_view GetTypeName() const noexcept {
        switch (type_) {
        case Type::NULL_VALUE: return "null";
        case Type::BOOL:       return "bool";
        case Type::INT64:      return "int64";
        case Type::UINT64:     return "uint64";
        case Type::DOUBLE:     return "double";
        case Type::STRING:     return "string";
        case Type::ARRAY:      return "array";
        case Type::OBJECT:     return "object";
        case Type::BUFFER:     return "buffer";
        }
        return "unknown";
    }

    /**
     * @brief Compare the stored type without attempting a conversion.
     * @param type Exact type to test.
     * @return True only for the specified representation.
     */
    [[nodiscard]] bool Is(Type type) const noexcept {
        return type_ == type;
    }

    /**
     * @brief Test for a numeric payload without coercing strings or booleans.
     * @return True for signed integers, unsigned integers and doubles.
     */
    [[nodiscard]] bool IsNumber() const noexcept {
        return Is(Type::INT64) || Is(Type::UINT64) || Is(Type::DOUBLE);
    }

    /**
     * @brief Check for a boolean flag.
     * @return True only when the stored type is BOOL.
     */
    [[nodiscard]] bool IsBool() const noexcept {
        return Is(Type::BOOL);
    }

    /**
     * @brief Check for a string, including empty text.
     * @return True only when the stored type is STRING.
     */
    [[nodiscard]] bool IsString() const noexcept {
        return Is(Type::STRING);
    }

    /**
     * @brief Check for an array, including an empty one.
     * @return True only when the stored type is ARRAY.
     */
    [[nodiscard]] bool IsArray() const noexcept {
        return Is(Type::ARRAY);
    }

    /**
     * @brief Check for a keyed object.
     * @return True only when the stored type is OBJECT.
     */
    [[nodiscard]] bool IsObject() const noexcept {
        return Is(Type::OBJECT);
    }

    /**
     * @brief Check for a binary buffer, including a zero-length one.
     * @return True only when the stored type is BUFFER.
     */
    [[nodiscard]] bool IsBuffer() const noexcept {
        return Is(Type::BUFFER);
    }

    /**
     * @brief Check for explicit null.
     * @return True if this handle is null.
     */
    [[nodiscard]] bool IsNull() const noexcept {
        return type_ == Type::NULL_VALUE;
    }

    /**
     * @brief Borrow the exact string without allocation or conversion.
     * @return View valid while this handle stays alive and unchanged, or no value on mismatch.
     */
    [[nodiscard]] std::optional<std::string_view> GetString() const& noexcept;

    /** @brief Prevent borrowing text from a temporary. */
    std::optional<std::string_view> GetString() const&& = delete;

    /**
     * @brief Borrow raw bytes without allocating or converting.
     * @return View valid while the value stays unchanged and alive, or no value on mismatch.
     *         An empty buffer returns an engaged, zero-length view.
     */
    [[nodiscard]] std::optional<std::span<const std::uint8_t>> GetBuffer() const& noexcept;

    /** @brief Prevent borrowing bytes from a temporary. */
    std::optional<std::span<const std::uint8_t>> GetBuffer() const&& = delete;

    /**
     * @brief Borrow array items in order.
     * @return Items valid while this handle stays alive and unchanged, or an empty span on
     * mismatch.
     */
    [[nodiscard]] std::span<const Value> GetArray() const& noexcept;

    /** @brief Prevent borrowing items from a temporary. */
    std::span<const Value> GetArray() const&& = delete;

    /**
     * @brief Borrow object members in first insertion order.
     * @return Members valid while this handle stays alive and unchanged, or an empty span on
     * mismatch.
     */
    [[nodiscard]] std::span<const Member> GetMembers() const& noexcept;

    /** @brief Prevent borrowing members from a temporary. */
    std::span<const Member> GetMembers() const&& = delete;

    /**
     * @brief Compatibility name for GetMembers. Prefer GetMembers with Windows GDI headers.
     * @return Borrowed members or an empty span on mismatch.
     */
    [[nodiscard]] std::span<const Member> GetObject() const& noexcept;

    /** @brief Prevent borrowing members from a temporary. */
    std::span<const Member> GetObject() const&& = delete;

    /**
     * @brief Look up an array element without allocation.
     * @param index Zero-based array offset.
     * @return Borrowed value or nullptr on mismatch or missing index.
     */
    [[nodiscard]] const Value* At(std::size_t index) const& noexcept;

    /** @brief Prevent borrowing an element from a temporary. */
    const Value* At(std::size_t index) const&& = delete;

    /**
     * @brief Look up an object key or decimal array index without allocation.
     * @param key Exact key bytes for an object, or unsigned decimal digits for an array.
     * @return Borrowed value or nullptr on mismatch, invalid index, or missing key.
     */
    [[nodiscard]] const Value* Find(std::string_view key) const& noexcept;

    /** @brief Prevent borrowing a member from a temporary. */
    const Value* Find(std::string_view key) const&& = delete;

    /**
     * @brief Borrow the child selected by name or decimal array index.
     * @param key Object key or unsigned decimal array index.
     * @return Borrowed value or nullptr when not found.
     */
    [[nodiscard]] const Value* operator[](std::string_view key) const& noexcept {
        return Find(key);
    }

    /** @brief Prevent borrowing a child from a temporary. */
    const Value* operator[](std::string_view key) const&& = delete;

    /**
     * @brief Borrow an indexed array element.
     * @param index Zero-based array offset.
     * @return Borrowed value or nullptr when not found.
     */
    [[nodiscard]] const Value* operator[](std::size_t index) const& noexcept {
        return At(index);
    }

    /** @brief Prevent borrowing an element from a temporary. */
    const Value* operator[](std::size_t index) const&& = delete;

    /**
     * @brief Convert a scalar with range checking and locale-independent text parsing.
     * @tparam T Boolean, integral type up to 64 bits, float, double, or std::string.
     * @return Converted value or no value for an invalid conversion.
     * @throws std::bad_alloc If a requested string cannot be allocated.
     */
    template <class T>
        requires(
            std::same_as<T, std::remove_cv_t<T>> &&
            ((std::integral<T> && sizeof(T) <= sizeof(std::uint64_t)) || std::same_as<T, float> ||
             std::same_as<T, double> || std::same_as<T, std::string>))
    [[nodiscard]] std::optional<T> As() const noexcept(!std::same_as<T, std::string>) {
        if constexpr (std::same_as<T, bool>) {
            return type_ == Type::BOOL ? std::optional<bool>(data_.boolean_) : ConvertBool();
        } else if constexpr (std::signed_integral<T>) {
            return NarrowInteger<T>(
                type_ == Type::INT64 ? std::optional(data_.signed_) : ConvertInt64());
        } else if constexpr (std::unsigned_integral<T>) {
            return NarrowInteger<T>(
                type_ == Type::UINT64 ? std::optional(data_.unsigned_) : ConvertUInt64());
        } else if constexpr (std::same_as<T, double>) {
            return type_ == Type::DOUBLE ? std::optional(data_.number_) : ConvertDouble();
        } else if constexpr (std::same_as<T, float>) {
            return ConvertFloat();
        } else {
            return ConvertString();
        }
    }

private:

    /** @brief Allows packed clone construction to distinguish inline and owned child data. */
    friend struct Detail::Payload;
    /** @brief Lets the decoder initialize validated packed storage fallibly. */
    friend class Detail::Decoder;

    /**
     * @brief Holds one inline alternative or points to a packed allocation.
     */
    union Storage {
        /** @brief Active for BOOL. */
        bool boolean_;
        /** @brief Active for INT64. */
        std::int64_t signed_;
        /** @brief Active for UINT64 and initially null. */
        std::uint64_t unsigned_ = 0;
        /** @brief Active for DOUBLE. */
        double number_;
        /** @brief Active for STRING when the text is stored inline. */
        char text_[8];
        /** @brief Active for BUFFER when the bytes are stored inline. */
        std::uint8_t bytes_[8];
        /** @brief Active for packed text and containers. */
        Detail::Payload* payload_;
    };

    /** @brief Text size marker for a heap-backed handle. */
    static constexpr std::uint8_t heap_marker_ = 255;
    /** @brief Heap marker for an array that owns an existing vector. */
    static constexpr std::uint8_t adopted_array_marker_ = 254;

    /** @brief Inline data or packed storage pointer. */
    Storage data_;
    /** @brief Active type for the handle. */
    Type type_ = Type::NULL_VALUE;
    /** @brief Inline string length, zero for scalars, or a heap layout marker. */
    std::uint8_t text_size_ = 0;
    /** @brief Per-handle write gate copied with the handle. */
    bool read_only_ = false;

    /**
     * @brief Adopt an already-owned packed allocation or represent an empty container.
     * @param type Exact type of the new value.
     * @param payload Allocation with one reference, or nullptr for an empty container.
     */
    Value(Type type, Detail::Payload* payload) noexcept;

    /**
     * @brief Adopt a validated byte range within a consumed allocation.
     * @param bytes Source vector.
     * @param offset Beginning of the payload.
     * @param size Length of the payload.
     * @return Owned binary value.
     * @throws std::bad_alloc If the ownership header cannot be allocated.
     */
    [[nodiscard]] static Value
    TakeBufferRange(std::vector<std::uint8_t>&& bytes, std::size_t offset, std::size_t size);

    /**
     * @brief Identify handles with a reference to release.
     * @return True for a packed payload.
     */
    [[nodiscard]] bool HasPayload() const noexcept {
        return text_size_ >= adopted_array_marker_;
    }

    /**
     * @brief Resolve contiguous array elements using the layout recorded in the handle.
     * @return Beginning of the array elements. The caller must hold a nonempty array.
     */
    [[nodiscard]] const Value* ArrayElements() const noexcept;

    /**
     * @brief Clear a moved or detached handle without releasing its former payload.
     */
    void Clear() noexcept {
        data_.unsigned_ = 0;
        type_           = Type::NULL_VALUE;
        text_size_      = 0;
        read_only_      = false;
    }

    /**
     * @brief Access the active reference counter of a live payload.
     * @return Counter pointer-interconvertible with the packed header.
     */
    [[nodiscard]] std::atomic<std::size_t>& References() const noexcept {
        return *reinterpret_cast<std::atomic<std::size_t>*>(data_.payload_);
    }

    /**
     * @brief Retain this handle's packed payload.
     */
    void Retain() const noexcept {
        References().fetch_add(1, std::memory_order_relaxed);
    }

    /**
     * @brief Release this handle's packed payload, destroying its tree after the final release.
     */
    void Release() noexcept {
        if (References().fetch_sub(1, std::memory_order_acq_rel) == 1) {
            DestroyPayload();
        }
    }

    /**
     * @brief Destroy the packed payload after this handle has dropped its final reference.
     */
    void DestroyPayload() noexcept;

    /**
     * @brief Copy text and inline children, leaving heap-backed children for traversal.
     * @param deferred Set to true if any child still needs to be copied.
     * @return Independent allocation or a copy of the inline handle.
     */
    [[nodiscard]] Value CloneNode(bool& deferred) const;

    /**
     * @brief Pack array handles and optionally add one trailing element.
     * @param items Existing elements to copy.
     * @param extra Element to move into the last slot, or nullptr.
     * @param movable When non-null, the uniquely owned input elements to move.
     * @return Packed array.
     * @throws std::bad_alloc If allocating packed storage fails.
     * @throws std::length_error If the new packed size cannot be represented.
     */
    [[nodiscard]] static Value
    PackArray(std::span<const Value> items, Value* extra, Value* movable = nullptr);

    /**
     * @brief Convert an integer within the target type's bounds.
     * @tparam T Destination integer type.
     * @tparam Wide Full-width integer with the same signedness.
     * @param value Candidate from the exact value or a dynamic conversion.
     * @return Destination value or no value on overflow or conversion failure.
     */
    template <class T, class Wide>
    [[nodiscard]] static std::optional<T> NarrowInteger(std::optional<Wide> value) noexcept {
        if constexpr (std::numeric_limits<T>::digits == std::numeric_limits<Wide>::digits) {
            return value;
        } else if (
            value && *value >= std::numeric_limits<T>::lowest() &&
            *value <= (std::numeric_limits<T>::max)()) {
            return static_cast<T>(*value);
        }
        return std::nullopt;
    }

    /** @brief Convert another scalar to a flag or return no value. */
    [[nodiscard]] std::optional<bool> ConvertBool() const noexcept;
    /** @brief Convert another scalar to a signed integer or return no value. */
    [[nodiscard]] std::optional<std::int64_t> ConvertInt64() const noexcept;
    /** @brief Convert another scalar to an unsigned integer or return no value. */
    [[nodiscard]] std::optional<std::uint64_t> ConvertUInt64() const noexcept;
    /** @brief Convert another scalar to double or return no value. */
    [[nodiscard]] std::optional<double> ConvertDouble() const noexcept;
    /** @brief Convert a scalar to float or return no value. */
    [[nodiscard]] std::optional<float> ConvertFloat() const noexcept;
    /** @brief Format a scalar as owned text or return no value. */
    [[nodiscard]] std::optional<std::string> ConvertString() const;
};

/**
 * @brief Object property used for construction and immutable iteration.
 */
struct Member {
    /** @brief Input key borrowed during construction, or output view into the owned object. */
    std::string_view key_;
    /** @brief Property value, copied by Object and borrowed during iteration. */
    Value value_;
};

/**
 * @brief Return the borrowed member view through the original accessor name.
 * @return Members or an empty span on mismatch.
 */
inline std::span<const Member> Value::GetObject() const& noexcept {
    return GetMembers();
}

}  // namespace XOS::Val

#ifdef XOS_VAL_RESTORE_GET_OBJECT
#pragma pop_macro("GetObject")
#undef XOS_VAL_RESTORE_GET_OBJECT
#endif

#endif  // COMPONENTS_VAL_VALUE_H
