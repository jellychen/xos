/**
 * @file bencode.cc
 * @brief Implements bounded bencode parsing without copying string payloads.
 */

#include "bencode.h"

#include <charconv>
#include <stdexcept>

namespace XOS::Torrent::Detail {

namespace {

/**
 * @brief Reports malformed bencoded input.
 */
[[noreturn]] void Invalid() {
    throw std::invalid_argument("Malformed bencode");
}

/**
 * @brief Parses a canonical decimal field.
 * @tparam Integer Destination integer type.
 * @param text Exact decimal bytes.
 * @return Parsed value.
 */
template <class Integer>
Integer ParseNumber(std::string_view text) {
    if (text.empty() || (text.size() > 1 && text.front() == '0') || text.starts_with("-0")) {
        Invalid();
    }
    Integer    value{};
    const auto end    = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
        Invalid();
    }
    return value;
}

}

/**
 * @brief Parses the root at index one.
 * @param input Borrowed bencoded bytes.
 */
Bencode::Bencode(std::string_view input) : nodes_(1) {
    Parse(input, 0);
}

/**
 * @brief Finds a dictionary value without allocating a key map.
 * @param entry Dictionary index.
 * @param name Key to find.
 * @return Value index or zero.
 */
std::size_t Bencode::Find(std::size_t entry, std::string_view name) const {
    const auto& node = At(entry);
    if (node.kind_ == Kind::DICTIONARY) {
        for (auto key = entry + 1; key < node.next_; key = nodes_[key + 1].next_) {
            if (nodes_[key].text_ == name) {
                return key + 1;
            }
        }
    }
    return 0;
}

/**
 * @brief Retrieves an entry from the preorder tree.
 * @param entry Parsed index.
 * @return Borrowed entry.
 */
const Node& Bencode::At(std::size_t entry) const {
    return nodes_[entry];
}

/**
 * @brief Bounds nesting, token count, and decimal field sizes before consuming input.
 * @param input Unparsed bytes, advanced by the parsed subtree.
 * @param depth Current nesting level.
 */
void Bencode::Parse(std::string_view& input, unsigned depth) {
    if (input.empty() || depth > 64 || nodes_.size() >= 262144) {
        Invalid();
    }

    const auto start = input;
    const auto index = nodes_.size();
    nodes_.emplace_back();
    const auto token = input.front();
    if (token == 'd' || token == 'l') {
        nodes_[index].kind_ = token == 'd' ? Kind::DICTIONARY : Kind::LIST;
        input.remove_prefix(1);
        while (!input.empty() && input.front() != 'e') {
            const auto item = nodes_.size();
            Parse(input, depth + 1);
            if (token == 'd') {
                if (nodes_[item].kind_ != Kind::STRING) {
                    Invalid();
                }
                Parse(input, depth + 1);
            }
        }
        if (input.empty()) {
            Invalid();
        }
        input.remove_prefix(1);
    } else if (token == 'i') {
        const auto end = input.find('e');
        if (end == std::string_view::npos || end > 21) {
            Invalid();
        }
        nodes_[index].kind_    = Kind::INTEGER;
        nodes_[index].integer_ = ParseNumber<std::int64_t>(input.substr(1, end - 1));
        input.remove_prefix(end + 1);
    } else {
        const auto colon = input.find(':');
        if (colon == std::string_view::npos || colon > 20) {
            Invalid();
        }
        const auto count = ParseNumber<std::size_t>(input.substr(0, colon));
        input.remove_prefix(colon + 1);
        if (count > input.size()) {
            Invalid();
        }
        nodes_[index].kind_ = Kind::STRING;
        nodes_[index].text_ = input.substr(0, count);
        input.remove_prefix(count);
    }
    nodes_[index].next_    = nodes_.size();
    nodes_[index].encoded_ = start.substr(0, start.size() - input.size());
}

}
