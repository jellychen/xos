/**
 * @file text-word-navigation.cc
 * @brief Segments the word run needed by a native editing command.
 */

#include "text-word-navigation.h"

#include "../../../renderer/text/text-layout.h"

#include "modules/skunicode/include/SkUnicode.h"

#include <algorithm>
#include <iterator>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Detect whitespace, which bounds the text needed for word navigation.
 * @param unit UTF-16 code unit at the current edge.
 * @param unicode Optional ICU-backed character properties.
 * @return True for a Unicode space or an ASCII spacing control.
 */
bool IsSpace(char16_t unit, SkUnicode* unicode) {
    if (unit <= u' ') {
        return unit == u' ' || (unit >= u'\t' && unit <= u'\r');
    }
    return unit >= 0x80 && unicode && unicode->isSpace(unit);
}

}

/**
 * @brief Resolve a previous start, following start or following end in the committed document.
 * @param text Text to navigate.
 * @param revision Committed document revision.
 * @param offset Moving selection endpoint in UTF-16 units.
 * @param motion Type of movement requested by the native shortcut.
 * @return New endpoint in UTF-16 units.
 */
std::size_t TextWordNavigation::Move(
    std::u16string_view text,
    std::uint64_t       revision,
    std::size_t         offset,
    Motion              motion) {
    offset             = std::min(offset, text.size());
    const auto unicode = GetTextUnicode();
    if (motion == Motion::PREVIOUS_START) {
        while (offset != 0 && IsSpace(text[offset - 1], unicode.get())) {
            --offset;
        }
        if (offset == 0) {
            return 0;
        }
        IndexRun(text, revision, offset - 1, unicode.get());
        const auto edge = std::ranges::lower_bound(boundaries_, offset - first_);
        return first_ + *std::prev(edge);
    }

    const auto skipSpaces = [&] {
        while (offset < text.size() && IsSpace(text[offset], unicode.get())) {
            ++offset;
        }
    };
    const auto origin = offset;
    skipSpaces();
    if (offset == text.size() || (motion == Motion::NEXT_START && offset != origin)) {
        return offset;
    }
    IndexRun(text, revision, offset, unicode.get());
    offset = first_ + *std::ranges::upper_bound(boundaries_, offset - first_);
    if (motion == Motion::NEXT_START) {
        skipSpaces();
    }
    return offset;
}

/**
 * @brief Segment one run and keep its offsets for successive navigation.
 * @param text Text that owns the run.
 * @param revision Current committed editor revision.
 * @param position Non-space code unit inside the run.
 * @param unicode Optional ICU-backed word iterator factory.
 */
void TextWordNavigation::IndexRun(
    std::u16string_view text,
    std::uint64_t       revision,
    std::size_t         position,
    SkUnicode*          unicode) {
    if (revision_ == revision && position >= first_ && position < last_) {
        return;
    }

    auto first = position;
    auto last  = position + 1;
    while (first != 0 && !IsSpace(text[first - 1], unicode)) {
        --first;
    }
    while (last < text.size() && !IsSpace(text[last], unicode)) {
        ++last;
    }

    /*
     * An allocation failure must leave the previous coordinates ineligible for reuse.
     */
    first_ = last_ = 0;
    boundaries_.clear();
    boundaries_.push_back(0);
    const auto length = last - first;
    if (unicode) {
        auto iterator = unicode->makeBreakIterator(SkUnicode::BreakType::kWords);
        if (iterator && iterator->setText(text.data() + first, static_cast<int>(length))) {
            for (auto edge = iterator->first(); !iterator->isDone(); edge = iterator->next()) {
                if (edge > 0 && static_cast<std::size_t>(edge) < length) {
                    boundaries_.push_back(static_cast<std::uint32_t>(edge));
                }
            }
        }
    }
    boundaries_.push_back(static_cast<std::uint32_t>(length));
    first_    = first;
    last_     = last;
    revision_ = revision;
}

}
