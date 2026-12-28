/**
 * @file stored-stream.h
 * @brief Bounds every tag and length of a shape-only SCBREP05 record.
 * @details C++20 adaptation of SolidCraft loopback and SolidCore native records. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_STORED_STREAM_H
#define TS_SOLID_HELD_STORED_STREAM_H

#include <bit>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Checks native shape constraints before work can escape the cache adapter.
 * @param condition Constraint required by the current field.
 * @details Failure is caught at the public cache boundary.
 * @throws std::invalid_argument When a required field or bound is invalid.
 */
inline void RequireStored(bool condition) {
    if (!condition) {
        throw std::invalid_argument("Invalid stored B-rep");
    }
}

/**
 * @brief Reads or writes the exact serialized field order with fixed schema nesting.
 * @details Reading consumes a bounded view. Writing appends to a new private string.
 */
class StoredStream {
public:

    /**
     * @brief Opens a native file for decoding.
     * @param bytes Complete source retained by the caller during decoding.
     */
    explicit StoredStream(std::string_view bytes) : input_(bytes) {
        RequireStored(bytes.size() <= max_bytes_);
        Literal("SCBREP05");
    }

    /**
     * @brief Opens a private output buffer.
     * @param bytes Empty destination that outlives this stream.
     */
    explicit StoredStream(std::string& bytes) : output_(&bytes) {
        Literal("SCBREP05");
    }

    /**
     * @brief Requires a complete file with no trailing data.
     */
    void Finish() const {
        RequireStored(input_.empty());
    }

    /**
     * @brief Parses or publishes an object of known shape.
     * @param fields Exact number of named values.
     */
    void Object(unsigned fields) {
        RequireStored(Collection(8, fields) == fields);
    }

    /**
     * @brief Parses or publishes an array of known length.
     * @param count Exact array length.
     */
    void Array(std::size_t count) {
        RequireStored(Collection(7, count) == count);
    }

    /**
     * @brief Checks the serialized byte budget before allocating a variable sequence.
     * @param minimum Minimum encoded bytes per item.
     * @return Declared item count.
     */
    [[nodiscard]] std::uint32_t Count(std::size_t minimum) {
        const auto count = Collection(7, 0);
        RequireStored(count <= input_.size() / minimum);
        return count;
    }

    /**
     * @brief Matches a field name, including its length.
     * @param name Fixed schema spelling.
     */
    void Field(std::string_view name) {
        RequireStored(Word(name.size(), 4) == name.size());
        Literal(name);
    }

    /**
     * @brief Reads or writes a fixed variant discriminator.
     * @param name Supported variant name.
     */
    void Kind(std::string_view name) {
        Field("kind");
        Tag(6);
        Field(name);
    }

    /**
     * @brief Consumes a null optional field.
     * @param name Field omitted from the loopback body.
     */
    void Absent(std::string_view name) {
        Field(name);
        Tag(0);
    }

    /**
     * @brief Transfers an unsigned index without accepting a narrowing conversion.
     * @param value Writer value.
     * @return 32-bit record index.
     */
    std::uint32_t Index(std::size_t value = 0) {
        Tag(4);
        const auto index = Word(value, 8);
        RequireStored(index <= UINT32_MAX);
        return static_cast<std::uint32_t>(index);
    }

    /**
     * @brief Transfers a Boolean value using the two dedicated tags.
     * @param value Writer value.
     * @return Boolean from the file or the caller.
     */
    bool Flag(bool value = false) {
        Value();
        const auto bit = Word(value ? 2 : 1, 1);
        RequireStored(bit == 1 || bit == 2);
        return bit == 2;
    }

    /**
     * @brief Transfers a finite IEEE-754 binary64 value without decimal conversion.
     * @param value Writer value.
     * @return Finite value preserving the sign of zero.
     */
    double Number(double value = 0.) {
        Tag(5);
        const auto result = std::bit_cast<double>(Word(std::bit_cast<std::uint64_t>(value), 8));
        RequireStored(std::isfinite(result));
        return result;
    }

    /**
     * @brief Transfers a two-dimensional parameter.
     * @param p Writer coordinates.
     * @return Coordinates in the face chart.
     */
    glm::dvec2 UV(glm::dvec2 p = {}) {
        Array(2);
        return {Number(p.x), Number(p.y)};
    }

    /**
     * @brief Transfers three spatial coordinates.
     * @param p Writer coordinates.
     * @return Point or direction in model units.
     */
    glm::dvec3 Point(glm::dvec3 p = {}) {
        Array(3);
        return {Number(p.x), Number(p.y), Number(p.z)};
    }

    /**
     * @brief Transfers the sorted fields in the loopback shape-only envelope.
     */
    void Header() {
        Object(3);
        Field("metadata");
        Object(7);
        Absent("boundaries");
        Absent("color");
        Absent("face_sources");
        Absent("history");
        Absent("paint");
        Field("preserve_boundaries");
        RequireStored(!Flag(false));
        Field("version");
        RequireStored(Index(1) == 1);
        Field("runtime");
        Object(2);
        Absent("coarse_missing");
        Field("size");
        RequireStored(Number() == 0.);
        Field("solid");
        Object(7);
    }

    /**
     * @brief Transfers the exterior and material regions of one closed planar shell.
     * @param faces Number of faces in source order.
     */
    void Regions(std::size_t faces) {
        Field("regions");
        Array(2);
        for (unsigned i = 0; i < 2; ++i) {
            Object(2);
            Field("shells");
            Array(1);
            RequireStored(Index(0) == 0);
            Field("void");
            RequireStored(!Flag(false));
        }
        Field("shells");
        Array(1);
        Object(3);
        Field("faces");
        Array(faces);
        for (std::size_t i = 0; i < faces; ++i) {
            Object(2);
            Field("face");
            RequireStored(Index(i) == i);
            Field("forward");
            RequireStored(Flag(true));
        }
        Kind("faces");
        Field("wires");
        Array(0);
        Field("tolerance");
        RequireStored(Number(2.e-5) == 2.e-5);
        Field("version");
        RequireStored(Index(5) == 5);
    }

private:

    /**
     * @brief Upper bound of the complete native file in bytes.
     */
    static constexpr std::size_t max_bytes_ = 256u << 20;

    /**
     * @brief Consumes one value from the native per-file budget.
     */
    void Value() {
        RequireStored(++values_ <= 20000000);
    }

    /**
     * @brief Transfers a fixed single-byte type marker.
     * @param tag Native binary type.
     */
    void Tag(unsigned tag) {
        Value();
        RequireStored(Word(tag, 1) == tag);
    }

    /**
     * @brief Transfers a bounded native object or array count.
     * @param tag Collection type.
     * @param count Writer count.
     * @return Item count with the native item cap enforced.
     */
    std::uint32_t Collection(unsigned tag, std::size_t count) {
        Tag(tag);
        const auto n = Word(count, 4);
        RequireStored(n <= 1000000 && (output_ || n <= input_.size()));
        return static_cast<std::uint32_t>(n);
    }

    /**
     * @brief Transfers a fixed-length little-endian integer.
     * @param value Writer bits.
     * @param size Width in bytes, one, four or eight.
     * @return Unsigned bits from the transfer.
     */
    std::uint64_t Word(std::uint64_t value, unsigned size) {
        if (output_) {
            RequireStored(output_->size() <= max_bytes_ - size);
            for (unsigned i = 0; i < size; ++i) {
                *output_ += static_cast<char>(value >> (8 * i));
            }
            return value;
        }
        RequireStored(input_.size() >= size);
        std::uint64_t result = 0;
        for (unsigned i = 0; i < size; ++i) {
            result |= std::uint64_t(static_cast<unsigned char>(input_[i])) << (8 * i);
        }
        input_.remove_prefix(size);
        return result;
    }

    /**
     * @brief Matches exact ASCII bytes without allocating a field string.
     * @param text Known identifier.
     */
    void Literal(std::string_view text) {
        if (output_) {
            RequireStored(output_->size() <= max_bytes_ - text.size());
            output_->append(text);
        } else {
            RequireStored(input_.starts_with(text));
            input_.remove_prefix(text.size());
        }
    }

    /**
     * @brief Unread range, optional write target and number of consumed typed values.
     */
    std::string_view input_;
    std::string*     output_ = nullptr;
    std::size_t      values_ = 0;
};

}

#endif
