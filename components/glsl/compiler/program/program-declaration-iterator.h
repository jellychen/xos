/**
 * @file program-declaration-iterator.h
 * @brief Walks source-ordered top-level declarations without materializing a list.
 */

#ifndef GLSL_PROGRAM_DECLARATION_ITERATOR_H
#define GLSL_PROGRAM_DECLARATION_ITERATOR_H

#include "program-declaration.h"
#include <cstddef>
#include <iterator>

namespace GLSL {

class IrNode;

/**
 * @brief Value iterator over declarations, with one result per declarator and function overload.
 */
class DeclarationIterator final {
public:

    using iterator_category = std::input_iterator_tag;
    using value_type        = Declaration;
    using difference_type   = std::ptrdiff_t;
    using pointer           = void;
    using reference         = Declaration;

    /**
     * @brief Creates the end iterator.
     */
    DeclarationIterator() noexcept = default;

    /**
     * @brief Creates an iterator from a translation unit's first child.
     * @param first First top-level syntax entry.
     */
    explicit DeclarationIterator(const IrNode* first) noexcept;

    /**
     * @return Borrowed declaration view at this position.
     */
    Declaration operator*() const noexcept {
        return current_;
    }

    /**
     * @return Iterator advanced to the next declaration.
     */
    DeclarationIterator& operator++() noexcept;

    /**
     * @return Copy of the iterator before advancement.
     */
    DeclarationIterator operator++(int) noexcept;

    /**
     * @brief Compares positions in the same translation unit.
     * @param other Position to compare.
     * @return True if they identify the same entry or both mark end.
     */
    bool operator==(const DeclarationIterator& other) const noexcept {
        return current_.GetNode() == other.current_.GetNode() && position_ == other.position_;
    }

    /**
     * @brief Compares two iterator positions for inequality.
     * @param other Position to compare.
     * @return True if they identify different entries.
     */
    bool operator!=(const DeclarationIterator& other) const noexcept {
        return !(*this == other);
    }

private:

    /**
     * @brief Scans until reaching a declaration exposed by the view or the end.
     */
    void Advance() noexcept;

    /**
     * @brief Declaration returned at the current position.
     */
    Declaration current_;

    /**
     * @brief Next direct entry of the translation unit.
     */
    const IrNode* next_top_ = nullptr;

    /**
     * @brief Next declarator or inline type in a grouped variable declaration.
     */
    const IrNode* next_part_ = nullptr;

    /**
     * @brief Actual child-list entry, distinguishing repeated occurrences of a shared target.
     */
    const IrNode* position_ = nullptr;
};

}

#endif
