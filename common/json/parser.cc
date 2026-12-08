/**
 * @file parser.cc
 * @brief Adapts nlohmann/json parser events to an owned Common value tree.
 */

#include "codec.h"
#include "limit.h"
#include "parser-input.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <limits>
#include <utility>
#include <variant>

namespace XOS::Common {
namespace {

using Json   = nlohmann::json;
using Parsed = Result<Value, JsonError>;

/**
 * @brief Owns an incomplete array or object and tracks its next property slot.
 */
struct JsonFrame {
    /**
     * @brief Values read between the opening and closing delimiters.
     */
    std::variant<Value::Array, Value::Object> contents_;

    /**
     * @brief Slot reserved by the most recent key in an object.
     */
    Value* property_ = nullptr;
};

/**
 * @brief Builds Common values directly from nlohmann/json SAX events.
 */
class JsonReader final {
public:

    /**
     * @brief Track the source cursor for errors raised by this adapter.
     * @param offset Live byte offset updated by the input iterator.
     */
    explicit JsonReader(const std::size_t& offset) noexcept : offset_(offset) {
    }

    /**
     * @brief Store a null value.
     * @return True to continue parsing.
     */
    bool null() {
        return Append(Value{});
    }

    /**
     * @brief Store a boolean flag.
     * @param value Decoded boolean.
     * @return True to continue parsing.
     */
    bool boolean(bool value) {
        return Append(Value(value));
    }

    /**
     * @brief Preserve a signed integer exactly.
     * @param value Decoded integer.
     * @return True to continue parsing.
     */
    bool number_integer(Json::number_integer_t value) {
        return Append(Value(value));
    }

    /**
     * @brief Preserve positive integers in the signed range and convert larger values to double.
     * @param value Decoded unsigned integer.
     * @return True to continue parsing.
     */
    bool number_unsigned(Json::number_unsigned_t value) {
        if (value <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return Append(Value(static_cast<std::int64_t>(value)));
        }
        return Append(Value(static_cast<double>(value)));
    }

    /**
     * @brief Accept finite decimals and reject nonzero values that underflow to zero.
     * @param value Decoded number.
     * @param token Original numeric token used to distinguish underflow from literal zero.
     * @return True to continue or false on an unrepresentable number.
     */
    bool number_float(Json::number_float_t value, const Json::string_t& token) {
        if (value == 0.0) {
            const auto mantissa = std::string_view(token).substr(0, token.find_first_of("eE"));
            if (mantissa.find_first_of("123456789") != std::string_view::npos) {
                return Fail("JSON number is out of range");
            }
        }
        return Append(Value(value));
    }

    /**
     * @brief Transfer a decoded UTF-8 string into its final node.
     * @param text Lexer's string buffer, which the SAX interface permits moving from.
     * @return True to continue parsing.
     */
    bool string(Json::string_t& text) {
        return Append(Value(std::move(text)));
    }

    /**
     * @brief Reject binary values in the text JSON decoder.
     * @return False to stop parsing.
     */
    bool binary(Json::binary_t&) noexcept {
        return Fail("Binary data is not a JSON value");
    }

    /**
     * @brief Start an array with unknown length in the text format.
     * @return True to continue or false when the nesting limit is reached.
     */
    bool start_array(std::size_t) {
        return Open<Value::Array>();
    }

    /**
     * @brief Move a completed array into its parent or the output root.
     * @return True to continue parsing.
     */
    bool end_array() {
        return Close<Value::Array>();
    }

    /**
     * @brief Start an object with unknown length in the text format.
     * @return True to continue or false when the nesting limit is reached.
     */
    bool start_object(std::size_t) {
        return Open<Value::Object>();
    }

    /**
     * @brief Reserve a unique property slot before parsing the property's value.
     * @param name Decoded key, which may be moved into the object.
     * @return True to continue or false when a decoded key already exists.
     */
    bool key(Json::string_t& name) {
        auto& frame                  = frames_.back();
        auto& entries                = std::get<Value::Object>(frame.contents_).entries_;
        const auto [entry, inserted] = entries.try_emplace(std::move(name));
        if (!inserted) {
            return Fail("Duplicate JSON object key");
        }
        frame.property_ = &entry->second;
        return true;
    }

    /**
     * @brief Move a completed object into its parent or the output root.
     * @return True to continue parsing.
     */
    bool end_object() {
        return Close<Value::Object>();
    }

    /**
     * @brief Keep a stable diagnostic and convert the library's one-based position.
     * @param position Byte position reported by nlohmann/json.
     * @param error Library error containing a reason ID.
     * @return False to stop parsing.
     */
    bool
    parse_error(std::size_t position, const std::string&, const Json::exception& error) noexcept {
        const auto byte = position == 0 ? 0 : position - 1;
        error_          = {
            std::min(byte, offset_),
            error.id == 406 ? "JSON number is out of range" : "Invalid JSON syntax or UTF-8"};
        return false;
    }

    /**
     * @brief Return the completed document or the recorded error.
     * @param accepted Result returned by the SAX parser.
     * @return Owned value tree or static diagnostic with source position.
     */
    [[nodiscard]] Parsed Finish(bool accepted) {
        return accepted ? Parsed::Success(std::move(root_)) : Parsed::Failure(error_);
    }

private:

    /**
     * @brief Start one typed container after enforcing the nesting limit.
     * @tparam Container Common array or object.
     * @return True to continue or false at the first excess opening delimiter.
     */
    template <class Container>
    bool Open() {
        if (frames_.size() == Detail::kJsonMaxDepth) {
            return Fail("JSON nesting limit exceeded");
        }
        frames_.emplace_back().contents_.emplace<Container>();
        return true;
    }

    /**
     * @brief Finalize an immutable Common container and hand it to its parent.
     * @tparam Container Common array or object.
     * @return True to continue parsing.
     */
    template <class Container>
    bool Close() {
        Value value(std::move(std::get<Container>(frames_.back().contents_)));
        frames_.pop_back();
        return Append(std::move(value));
    }

    /**
     * @brief Move a complete value into its awaiting slot.
     * @param value Owned scalar or completed container.
     * @return True to continue parsing.
     */
    bool Append(Value&& value) {
        if (frames_.empty()) {
            root_ = std::move(value);
        } else if (auto& frame = frames_.back(); frame.property_) {
            *std::exchange(frame.property_, nullptr) = std::move(value);
        } else {
            std::get<Value::Array>(frame.contents_).push_back(std::move(value));
        }
        return true;
    }

    /**
     * @brief Save an adapter-level validation error at the live input cursor.
     * @param message Static error text.
     * @return False to stop parsing.
     */
    bool Fail(std::string_view message) noexcept {
        error_ = {offset_, message};
        return false;
    }

    /**
     * @brief Input cursor shared with the parser iterator.
     */
    const std::size_t& offset_;

    /**
     * @brief Open containers, kept at stable addresses while descendants are added.
     */
    std::deque<JsonFrame> frames_;

    /**
     * @brief Parsed root and the diagnostic used if parsing stops early.
     */
    Value root_;

    /**
     * @brief Diagnostic returned if parsing stops before a complete value is produced.
     */
    JsonError error_{0, "Invalid JSON document"};
};

}  // namespace

/**
 * @brief Parse one complete UTF-8 JSON document into Common's value tree.
 * @param text Complete document borrowed for parsing.
 * @return Owned root or a diagnostic identifying the rejected input.
 * @throws std::bad_alloc If parser or value storage allocation fails.
 */
Result<Value, JsonError> ParseJson(std::string_view text) {
    if (text.starts_with("\xef\xbb\xbf")) {
        return Parsed::Failure(JsonError{0, "Unexpected UTF-8 byte order mark"});
    }
    std::size_t offset = 0;
    JsonReader  reader(offset);
    const auto  accepted = Json::sax_parse(
        Detail::JsonInputIterator{text.begin(), &offset},
        Detail::JsonInputIterator{text.end(), &offset},
        &reader);
    return reader.Finish(accepted);
}

}  // namespace XOS::Common
