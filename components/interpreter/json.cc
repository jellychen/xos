/**
 * @file json.cc
 * @brief Builds packed interpreter values from streaming JSON parser events.
 */

#include "json.h"

#include "common/json/nlohmann/json.hpp"
#include "common/json/parser-input.h"

#include <algorithm>
#include <cmath>
#include <variant>

namespace XOS::Interpreter {
namespace {

using Json = nlohmann::json;

/**
 * @brief Builds Val containers directly from SAX events without retaining a second document tree.
 */
class JsonReader final {
public:

    /**
     * @brief Store a JSON null.
     * @return True to continue parsing.
     */
    bool null() {
        return Append(Value{});
    }

    /**
     * @brief Store a JSON boolean.
     * @param value Decoded flag.
     * @return True to continue parsing.
     */
    bool boolean(bool value) {
        return Append(value);
    }

    /**
     * @brief Preserve an integer in the signed 64-bit range.
     * @param value Decoded signed integer.
     * @return True to continue parsing.
     */
    bool number_integer(Json::number_integer_t value) {
        return Append(value);
    }

    /**
     * @brief Preserve an integer in the unsigned 64-bit range.
     * @param value Decoded unsigned integer.
     * @return True to continue parsing.
     */
    bool number_unsigned(Json::number_unsigned_t value) {
        return Append(value);
    }

    /**
     * @brief Store a finite decimal or exponent value and reject overflow or underflow.
     * @param value Converted floating-point number.
     * @param token Source number, including its decimal point or exponent if present.
     * @return True to continue parsing.
     */
    bool number_float(Json::number_float_t value, const Json::string_t& token) {
        if (!std::isfinite(value) || token.find_first_of(".eE") == std::string::npos) {
            Fail(offset_, "number is out of range");
        }
        if (value == 0.0 && std::string_view(token)
                                    .substr(0, token.find_first_of("eE"))
                                    .find_first_of("123456789") != std::string_view::npos) {
            Fail(offset_, "number is out of range");
        }
        return Append(value);
    }

    /**
     * @brief Move a decoded UTF-8 string into its value.
     * @param text String storage owned by the lexer and available to move.
     * @return True to continue parsing.
     */
    bool string(Json::string_t& text) {
        return Append(std::move(text));
    }

    /**
     * @brief Reject binary tokens, which are outside the JSON document format.
     * @param value Binary payload from the parser.
     * @return Never returns.
     */
    bool binary(Json::binary_t& value) {
        static_cast<void>(value);
        Fail(offset_, "binary data is not JSON");
    }

    /**
     * @brief Start an array after checking transfer limits.
     * @param count Element count if provided by the parser.
     * @return True to continue parsing.
     */
    bool start_array(std::size_t count) {
        static_cast<void>(count);
        return Open<Array>();
    }

    /**
     * @brief Transfer a completed array to its parent or to the document root.
     * @return True to continue parsing.
     */
    bool end_array() {
        auto array = Value::TakeArray(std::move(std::get<Array>(frames_.back())));
        frames_.pop_back();
        return Append(std::move(array));
    }

    /**
     * @brief Start an object after checking transfer limits.
     * @param count Property count if provided by the parser.
     * @return True to continue parsing.
     */
    bool start_object(std::size_t count) {
        static_cast<void>(count);
        return Open<Members>();
    }

    /**
     * @brief Reserve a property for the next decoded value.
     * @param name Decoded property name, available to move from the lexer.
     * @return True to continue parsing.
     */
    bool key(Json::string_t& name) {
        std::get<Members>(frames_.back()).emplace_back(std::move(name), Value{});
        return true;
    }

    /**
     * @brief Pack a completed object before releasing the source key storage.
     * @return True to continue parsing.
     */
    bool end_object() {
        /**
         * @brief Prepared values and views of keys owned by the current frame.
         */
        auto&                    fields = std::get<Members>(frames_.back());
        std::vector<Val::Member> members;
        members.reserve(fields.size());
        for (auto& [name, value] : fields) {
            members.push_back({name, std::move(value)});
        }
        auto object = Value::TakeObject(std::move(members));
        frames_.pop_back();
        return Append(std::move(object));
    }

    /**
     * @brief Report a parse failure without including source text in its diagnostic.
     * @param position One-based byte position reported by the lexer.
     * @param token Most recent token, deliberately kept out of diagnostics.
     * @param error Error category reported by the lexer.
     * @return Never returns.
     */
    bool parse_error(std::size_t position, const std::string& token, const Json::exception& error) {
        static_cast<void>(token);
        Fail(
            std::min(position == 0 ? 0 : position - 1, offset_),
            error.id == 406 ? "number is out of range" : "invalid syntax or UTF-8");
    }

    /**
     * @brief Parse a complete document into Val storage.
     * @param text UTF-8 document borrowed until parsing finishes.
     * @return Owned document root.
     */
    [[nodiscard]] Value Parse(std::string_view text) {
        using Common::Detail::JsonInputIterator;
        if (text.starts_with("\xef\xbb\xbf")) {
            Fail(0, "unexpected UTF-8 byte order mark");
        }
        if (!Json::sax_parse(
                JsonInputIterator{text.begin(), &offset_},
                JsonInputIterator{text.end(), &offset_},
                this)) {
            Fail(offset_, "invalid document");
        }
        return std::move(root_);
    }

private:

    using Array   = std::vector<Value>;
    using Members = std::vector<std::pair<std::string, Value>>;

    /**
     * @brief Start a frame for a container.
     * @tparam Container Array elements or object properties.
     * @return True to continue parsing.
     */
    template <class Container>
    bool Open() {
        if (frames_.size() == Detail::kMaxTransferDepth) {
            Fail(offset_, "nesting limit exceeded");
        }
        frames_.emplace_back(std::in_place_type<Container>);
        return true;
    }

    /**
     * @brief Move one completed node into its containing frame.
     * @param value Scalar or completed container.
     * @return True to continue parsing.
     */
    bool Append(Value value) {
        if (nodes_ == Detail::kMaxTransferNodes) {
            Fail(offset_, "size limit exceeded");
        }
        ++nodes_;
        if (frames_.empty()) {
            root_ = std::move(value);
        } else if (auto* array = std::get_if<Array>(&frames_.back())) {
            array->push_back(std::move(value));
        } else {
            std::get<Members>(frames_.back()).back().second = std::move(value);
        }
        return true;
    }

    /**
     * @brief Report a malformed or unrepresentable document.
     * @param offset Zero-based byte position in the source.
     * @param reason Static diagnostic for the failure.
     */
    [[noreturn]] static void Fail(std::size_t offset, std::string_view reason) {
        throw std::invalid_argument(
            "JSON at byte " + std::to_string(offset) + ": " + std::string(reason));
    }

    /**
     * @brief Containers awaiting their closing delimiter, from root to innermost.
     */
    std::vector<std::variant<Array, Members>> frames_;

    /**
     * @brief Completed root and byte and node counts used for validation.
     */
    Value       root_;
    std::size_t offset_ = 0;
    std::size_t nodes_  = 0;
};

}  // namespace

/**
 * @brief Parse JSON into an owned transfer value with no active JavaScript context.
 * @param text Complete UTF-8 document.
 * @return Parsed document.
 * @throws std::invalid_argument If parsing or numeric validation fails.
 */
Value ParseJson(std::string_view text) {
    return JsonReader{}.Parse(text);
}

}  // namespace XOS::Interpreter
