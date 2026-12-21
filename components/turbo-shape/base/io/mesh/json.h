/**
 * @file json.h
 * @brief Bounded scene metadata parser for embedded glTF geometry.
 */

#ifndef TS_BASE_IO_MESH_JSON_H
#define TS_BASE_IO_MESH_JSON_H

#include "codec.h"

namespace XOS::TS::Detail::Model {

/**
 * @brief Stores borrowed keys and values while retaining child order for arrays.
 */
struct Json {
    /**
     * @brief Source key, scalar token, and collection kind in the borrowed document.
     */
    Text key_, value_;
    char kind_ = 0;

    /**
     * @brief Direct children, with a bounded nesting depth.
     */
    std::vector<Json> children_;

    /**
     * @brief Searches direct object members.
     * @param name Property name.
     * @return Borrowed member or null.
     */
    const Json* Find(Text name) const {
        for (const auto& child : children_) {
            if (child.key_ == name) {
                return &child;
            }
        }
        return nullptr;
    }

    /**
     * @brief Retrieves a required property.
     * @param name Property name.
     * @return Borrowed member.
     */
    const Json& Get(Text name) const {
        const auto child = Find(name);
        Check(child, "Missing glTF field");
        return *child;
    }

    /**
     * @brief Reads a nonnegative integer with a default for absent optional fields.
     * @param key Property name.
     * @param fallback Value for absent members.
     * @return Decoded unsigned field.
     */
    uint32_t Index(Text key, uint32_t fallback = 0) const {
        const auto child = Find(key);
        return child ? Number<uint32_t>(child->value_) : fallback;
    }

    /**
     * @brief Validates punctuation and builds an array or object hierarchy.
     * @param input Remaining borrowed document.
     * @param depth Recursion depth for nested collections.
     * @return Parsed node without the following siblings.
     */
    static Json Parse(Text& input, unsigned depth = 0) {
        const auto skip = [&]() {
            input.remove_prefix(std::min(input.find_first_not_of(" \t\r\n"), input.size()));
        };
        const auto take = [&](char c) {
            skip();
            Check(input.starts_with(c), "Malformed glTF JSON");
            input.remove_prefix(1);
        };
        const auto string = [&]() {
            take('"');
            size_t n = 0;
            while (n < input.size() && input[n] != '"') {
                Check(static_cast<unsigned char>(input[n]) >= 32);
                n += input[n] == '\\' ? 2 : 1;
            }
            Check(n < input.size());
            const auto value = input.substr(0, n);
            input.remove_prefix(n + 1);
            return value;
        };
        skip();
        Check(depth < 64 && !input.empty(), "Malformed or too deeply nested JSON");
        Json result;
        result.kind_ = input.front();
        if (result.kind_ == '{' || result.kind_ == '[') {
            const bool object = result.kind_ == '{';
            const char end    = object ? '}' : ']';
            input.remove_prefix(1);
            skip();
            while (!input.starts_with(end)) {
                if (!result.children_.empty()) {
                    take(',');
                }
                Text key;
                if (object) {
                    key = string();
                    take(':');
                }
                auto child = Parse(input, depth + 1);
                child.key_ = key;
                result.children_.push_back(std::move(child));
                skip();
            }
            take(end);
        } else if (result.kind_ == '"') {
            result.value_ = string();
        } else {
            result.value_ = input.substr(0, input.find_first_of(" \r\n\t,]}"));
            Check(!result.value_.empty());
            input.remove_prefix(result.value_.size());
            if (result.value_ != "false" && result.value_ != "true" && result.value_ != "null") {
                Number<double>(result.value_);
            }
        }
        return result;
    }
};

}

#endif
