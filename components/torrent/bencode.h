/**
 * @file bencode.h
 * @brief Parses bounded bencoded messages and retains their exact wire representation.
 */

#ifndef XOS_TORRENT_BENCODE_H
#define XOS_TORRENT_BENCODE_H

#include <cstdint>
#include <string_view>
#include <vector>

namespace XOS::Torrent::Detail {

/**
 * @brief Bencoded value or missing lookup result.
 */
enum class Kind {
    /**
     * @brief Missing dictionary key.
     */
    NONE,
    /**
     * @brief Length-prefixed byte sequence.
     */
    STRING,
    /**
     * @brief Decimal signed integer.
     */
    INTEGER,
    /**
     * @brief Ordered list of values.
     */
    LIST,
    /**
     * @brief Sequence of key/value pairs.
     */
    DICTIONARY
};

/**
 * @brief One entry in the parser's flat preorder tree.
 */
struct Node {
    /**
     * @brief Value type.
     */
    Kind kind_ = Kind::NONE;
    /**
     * @brief String contents without length prefix.
     */
    std::string_view text_;
    /**
     * @brief Decoded integer.
     */
    std::int64_t integer_ = 0;
    /**
     * @brief Index of the following entry outside this subtree.
     */
    std::size_t next_ = 0;
    /**
     * @brief Complete wire representation, including any delimiters.
     */
    std::string_view encoded_;
};

/**
 * @brief A bounded preorder view of a bencoded buffer. The input must outlive this object.
 */
class Bencode {
public:

    /**
     * @brief Parses the first value, allowing metadata messages to append binary data.
     * @param input Borrowed source bytes.
     */
    explicit Bencode(std::string_view input);

    /**
     * @brief Looks up a dictionary key.
     * @param entry Dictionary index.
     * @param name Exact binary key.
     * @return Value index, or zero when absent.
     */
    [[nodiscard]] std::size_t Find(std::size_t entry, std::string_view name) const;

    /**
     * @brief Reads one parsed entry.
     * @param entry Index, with zero representing a missing entry.
     * @return Borrowed entry.
     */
    [[nodiscard]] const Node& At(std::size_t entry) const;

private:

    /**
     * @brief Parses a subtree and advances the input to the next sibling.
     * @param input Remaining input.
     * @param depth Current nesting depth.
     */
    void Parse(std::string_view& input, unsigned depth);

    /**
     * @brief Entries indexed from one. Zero is a sentinel for missing values.
     */
    std::vector<Node> nodes_;
};

}

#endif
