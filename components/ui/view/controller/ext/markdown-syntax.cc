/**
 * @file markdown-syntax.cc
 * @brief Reads Markdown block structure and defers inline parsing until references are known.
 */

#include "markdown-syntax.h"
#include "markdown-inline.h"
#include "markdown-list-marker.h"

#include "common/strings/ascii.h"

#include <algorithm>
#include <charconv>
#include <deque>
#include <span>
#include <vector>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kHorizontalWhitespace[]   = " \t";
constexpr char kThematicBreakMarkers[]   = "-_*";
constexpr char kUnorderedListMarkers[]   = "-+*";
constexpr char kDecimalDigits[]          = "0123456789";
constexpr char kCrLf[]                   = "\r\n";
constexpr char kNewline[]                = "\n";
constexpr char kReferenceLabelEnd[]      = "]:";
constexpr char kReferenceLabelBrackets[] = "[]";
constexpr char kTableEscapeCharacters[]  = "\\|";
constexpr char kReplacementCharacter[]   = "\uFFFD";

/**
 * @brief Remove only leading whitespace, preserving hard-break markers at line ends.
 * @param line Borrowed source line without a line ending.
 * @return Remaining text or an empty line.
 */
std::string_view TrimLeft(std::string_view line) noexcept {
    const auto first = line.find_first_not_of(kHorizontalWhitespace);
    return first == std::string_view::npos ? line.substr(line.size()) : line.substr(first);
}

/**
 * @brief Measure leading Markdown indentation with four-column tab stops.
 * @param line Borrowed physical line.
 * @return Columns consumed by leading spaces and tabs.
 */
std::size_t Indent(std::string_view line) noexcept {
    std::size_t column = 0;
    for (const char byte : line) {
        if (byte == ' ') {
            ++column;
        } else if (byte == '\t') {
            column += 4 - column % 4;
        } else {
            break;
        }
    }
    return column;
}

/**
 * @brief Find the content following a required indentation prefix.
 * @param line Borrowed source.
 * @param columns Indentation columns to remove.
 * @return Remaining line after consuming the prefix.
 */
std::string_view StripIndent(std::string_view line, std::size_t columns) noexcept {
    std::size_t column = 0;
    while (!line.empty() && column < columns) {
        if (line.front() == ' ') {
            ++column;
        } else if (line.front() == '\t') {
            column += 4 - column % 4;
        } else {
            break;
        }
        line.remove_prefix(1);
    }
    return line;
}

/**
 * @brief Recognize a quote prefix indented no more than three columns.
 * @param line Physical source line.
 * @return Nested source after the quote marker, or no value.
 */
std::optional<std::string_view> QuoteContent(std::string_view line) noexcept {
    if (Indent(line) > 3) {
        return {};
    }
    line = TrimLeft(line);
    if (!line.starts_with('>')) {
        return {};
    }
    line.remove_prefix(1);
    if (line.starts_with(' ') || line.starts_with('\t')) {
        line.remove_prefix(1);
    }
    return line;
}

/**
 * @brief Read an ATX heading and discard its optional closing delimiter.
 * @param line Physical source line.
 * @return Heading level and content when present.
 */
std::optional<std::pair<unsigned, std::string_view>> Heading(std::string_view line) noexcept {
    if (Indent(line) > 3) {
        return {};
    }
    line             = Common::TrimAsciiWhitespace(line);
    const auto level = line.find_first_not_of('#');
    const auto count = level == std::string_view::npos ? line.size() : level;
    if (count == 0 || count > 6 ||
        (level != std::string_view::npos && !Common::IsAsciiWhitespace(line[level]))) {
        return {};
    }
    const auto rest   = line.substr(count);
    auto       text   = TrimLeft(rest);
    const auto suffix = text.find_last_not_of('#');
    if (suffix == std::string_view::npos) {
        text = text.substr(text.size());
    } else if (suffix + 1 < text.size() && Common::IsAsciiWhitespace(text[suffix])) {
        text = Common::TrimAsciiWhitespace(text.substr(0, suffix));
    }
    return std::pair(static_cast<unsigned>(count), text);
}

/**
 * @brief Detect the underline of a Setext heading.
 * @param line Candidate physical source.
 * @return Level one or two, or zero for ordinary text.
 */
unsigned Setext(std::string_view line) noexcept {
    if (Indent(line) > 3) {
        return 0;
    }
    line = Common::TrimAsciiWhitespace(line);
    if (!line.empty() && (line.front() == '=' || line.front() == '-') &&
        line.find_first_not_of(line.front()) == std::string_view::npos) {
        return line.front() == '=' ? 1u : 2u;
    }
    return 0;
}

/**
 * @brief Check for a thematic break with at least three equal marker characters.
 * @param line Physical source line.
 * @return True when the whole line is a break.
 */
bool IsRule(std::string_view line) noexcept {
    if (Indent(line) > 3) {
        return false;
    }
    line = TrimLeft(line);
    if (line.empty() ||
        std::string_view(kThematicBreakMarkers).find(line.front()) == std::string_view::npos) {
        return false;
    }
    const auto marker = line.front();
    unsigned   count  = 0;
    for (const char byte : line) {
        if (byte == marker) {
            ++count;
        } else if (byte != ' ' && byte != '\t') {
            return false;
        }
    }
    return count >= 3;
}

/**
 * @brief Read a fence marker and its width, allowing a following info string for opening fences.
 * @param line Candidate line.
 * @param closing True to allow only whitespace after the marker.
 * @return The contiguous fence run or an empty view.
 */
std::string_view Fence(std::string_view line, bool closing = false) noexcept {
    if (Indent(line) > 3) {
        return {};
    }
    line = TrimLeft(line);
    if (line.empty() || (line.front() != '\x60' && line.front() != '~')) {
        return {};
    }
    const auto end   = line.find_first_not_of(line.front());
    const auto count = end == std::string_view::npos ? line.size() : end;
    const auto rest  = line.substr(count);
    if (count < 3 ||
        (closing ? !Common::TrimAsciiWhitespace(rest).empty()
                 : line.front() == '\x60' && rest.find('\x60') != std::string_view::npos)) {
        return {};
    }
    return line.substr(0, count);
}

/**
 * @brief Recognize a fence that closes the current verbatim block.
 * @param line Candidate physical line.
 * @param opening Borrowed opening marker.
 * @return True when the length and marker match the opening fence.
 */
bool ClosesFence(std::string_view line, std::string_view opening) noexcept {
    const auto close = Fence(line, true);
    return close.size() >= opening.size() && close.starts_with(opening.front());
}

/**
 * @brief Maximum number of columns rendered in a compact GFM table.
 */
constexpr std::size_t kTableColumns = 128;

/**
 * @brief Cap synthesized empty cells so sparse rows cannot amplify the input indefinitely.
 */
constexpr std::size_t kTableEmptyCells = 65536;

/**
 * @brief Parse one list marker without consuming a thematic break.
 * @param line Physical source line.
 * @return Borrowed item metadata for a valid marker.
 */
std::optional<MarkdownListMarker> ReadListMarker(std::string_view line) noexcept {
    const auto indent = Indent(line);
    if (indent > 3) {
        return {};
    }
    line = TrimLeft(line);
    if (line.empty()) {
        return {};
    }
    std::size_t             marker = 0;
    std::optional<unsigned> number;
    if (std::string_view(kUnorderedListMarkers).find(line.front()) == std::string_view::npos) {
        const auto digits = line.find_first_not_of(kDecimalDigits);
        if (digits == 0 || digits > 9 || (line[digits] != '.' && line[digits] != ')')) {
            return {};
        }
        unsigned   ordinal = 0;
        const auto parsed  = std::from_chars(line.data(), line.data() + digits, ordinal);
        if (parsed.ec != std::errc{}) {
            return {};
        }
        number = ordinal;
        marker = digits;
    }
    auto remainder = line.substr(marker + 1);
    if (!remainder.empty() && remainder.front() != ' ' && remainder.front() != '\t') {
        return {};
    }
    const auto  fullWidth = indent + marker + 1;
    std::size_t column    = fullWidth;
    for (char byte : remainder) {
        if (byte == ' ') {
            ++column;
        } else if (byte == '\t') {
            column += 4 - column % 4;
        } else {
            break;
        }
    }
    const auto spacing = column - fullWidth;
    if (spacing == 0 || TrimLeft(remainder).empty()) {
        return MarkdownListMarker{line[marker], number, fullWidth + 1, {}};
    }
    if (spacing > 4) {
        remainder.remove_prefix(1);
        return MarkdownListMarker{line[marker], number, fullWidth + 1, remainder};
    }
    return MarkdownListMarker{line[marker], number, column, TrimLeft(remainder)};
}

/**
 * @brief Identify a block that interrupts an already open paragraph.
 * @param line Next physical line in the current container.
 * @return True when paragraph continuation is forbidden.
 */
bool Interrupts(std::string_view line) noexcept {
    if (QuoteContent(line) || Heading(line) || IsRule(line) || !Fence(line).empty()) {
        return true;
    }
    const auto marker = ReadListMarker(line);
    return marker && !marker->first_line_.empty() && (!marker->number_ || *marker->number_ == 1);
}

/**
 * @brief Determine whether the next unprefixed line can continue a container paragraph.
 * @param line Most recent line inside the container.
 * @param fence Active literal fence, updated from this line.
 * @return True when this line can open or continue an ordinary paragraph.
 */
bool AllowLazyContinuation(std::string_view line, std::string_view& fence) noexcept {
    if (!fence.empty()) {
        if (ClosesFence(line, fence)) {
            fence = {};
        }
        return false;
    }
    fence = Fence(line);
    return fence.empty() && !TrimLeft(line).empty() && !Interrupts(line) && Indent(line) < 4;
}

/**
 * @brief Split a GFM table row, recognizing escaped pipe characters inside a cell.
 * @param line Candidate row.
 * @param limit Maximum number of cells to read.
 * @return Cell text excluding surrounding pipes and whitespace.
 */
std::vector<std::string_view> SplitTableRow(std::string_view line, std::size_t limit) {
    std::vector<std::string_view> cells;
    line = Common::TrimAsciiWhitespace(line);
    if (line.starts_with('|')) {
        line.remove_prefix(1);
    }
    std::size_t start = 0;
    for (std::size_t offset = 0; offset < line.size(); ++offset) {
        if (line[offset] == '\\' && offset + 1 < line.size() &&
            (line[offset + 1] == '|' || line[offset + 1] == '\\')) {
            ++offset;
        } else if (line[offset] == '|') {
            cells.push_back(Common::TrimAsciiWhitespace(line.substr(start, offset - start)));
            if (cells.size() == limit) {
                return cells;
            }
            start = offset + 1;
        }
    }
    if (start < line.size() || cells.empty()) {
        cells.push_back(Common::TrimAsciiWhitespace(line.substr(start)));
    }
    return cells;
}

/**
 * @brief Validate a GFM delimiter row and extract one alignment per column.
 * @param line Physical line following a possible table heading.
 * @return Nonempty column alignments on success.
 */
std::vector<MarkdownColumnAlignment> TableAlignments(std::string_view line) {
    if (line.find('-') == std::string_view::npos || Indent(line) > 3) {
        return {};
    }
    std::vector<MarkdownColumnAlignment> alignments;
    const auto                           cells = SplitTableRow(line, kTableColumns + 1);
    if (cells.size() > kTableColumns) {
        return {};
    }
    alignments.reserve(cells.size());
    for (auto cell : cells) {
        const bool left  = cell.starts_with(':');
        const bool right = cell.ends_with(':');
        if (left) {
            cell.remove_prefix(1);
        }
        if (right && !cell.empty()) {
            cell.remove_suffix(1);
        }
        if (cell.empty() || cell.find_first_not_of('-') != std::string_view::npos) {
            return {};
        }
        alignments.push_back(
            right ? (left ? MarkdownColumnAlignment::CENTER : MarkdownColumnAlignment::RIGHT)
                  : MarkdownColumnAlignment::LEFT);
    }
    return alignments;
}

/**
 * @brief Build balanced block events before resolving inline text.
 */
class BlockParser final {
public:

    /**
     * @brief Bind cancellation for the lifetime of this parse.
     * @param stop Borrowed token that outlives this parser.
     */
    explicit BlockParser(const Common::StopToken& stop) noexcept : stop_(stop) {
    }

    /**
     * @brief Parse physical lines, then emit them with the complete reference map.
     * @param source Validated UTF-8 Markdown input.
     * @param sink Native text receiver.
     */
    void Parse(std::string_view source, MarkdownSyntaxSink& sink) {
        std::vector<std::string_view> lines;
        while (!source.empty() && !stop_.stop_requested()) {
            const auto end = source.find_first_of(kCrLf);
            lines.push_back(source.substr(0, end));
            if (end == std::string_view::npos) {
                break;
            }
            const auto separator = source.substr(end).starts_with(kCrLf) ? 2u : 1u;
            source.remove_prefix(end + separator);
        }
        ReadBlocks(lines, 0);
        for (const auto& event : events_) {
            if (stop_.stop_requested()) {
                return;
            }
            switch (event.action_) {
            case Action::ENTER:  sink.EnterBlock(event.block_); break;
            case Action::LEAVE:  sink.LeaveBlock(event.block_.kind_); break;
            case Action::INLINE: ParseMarkdownInline(event.source_, references_, sink); break;
            case Action::CODE:   sink.Text(MarkdownTextKind::CODE, event.source_); break;
            }
        }
    }

private:

    /**
     * @brief Operations deferred until the document reference map is complete.
     */
    enum class Action {
        /**
         * @brief Enter action for the markdown syntax.
         */
        ENTER,

        /**
         * @brief Leave action for the markdown syntax.
         */
        LEAVE,

        /**
         * @brief Inline action for the markdown syntax.
         */
        INLINE,

        /**
         * @brief Code action for the markdown syntax.
         */
        CODE
    };

    /**
     * @brief One block edge or borrowed fragment to parse after block discovery.
     */
    struct Event {
        /**
         * @brief Role of the deferred event.
         */
        Action action_;

        /**
         * @brief Metadata for entering or leaving a block, when present.
         */
        MarkdownBlock block_{MarkdownBlockKind::PARAGRAPH};

        /**
         * @brief Borrowed source held by the original input or the paragraph buffer.
         */
        std::string_view source_{};
    };

    /**
     * @brief Append a matched block opener to the pending document.
     * @param block Block type and metadata.
     */
    void Enter(MarkdownBlock block) {
        events_.push_back({Action::ENTER, block});
    }

    /**
     * @brief Append a matched block closer.
     * @param kind Kind of active block to close.
     */
    void Leave(MarkdownBlockKind kind) {
        events_.push_back({Action::LEAVE, {kind}});
    }

    /**
     * @brief Queue inline text with normalized line separators.
     * @param lines Content lines inside a single block.
     * @return Borrowed view of the prepared inline block.
     */
    std::string_view Join(std::span<const std::string_view> lines) {
        if (lines.empty()) {
            return {};
        }
        if (lines.size() == 1) {
            return TrimLeft(lines.front());
        }
        auto&       paragraph = paragraphs_.emplace_back();
        std::size_t length    = lines.size() - 1;
        for (const auto text : lines) {
            length += text.size();
        }
        paragraph.reserve(length);
        paragraph.append(TrimLeft(lines.front()));
        for (const auto text : lines.subspan(1)) {
            paragraph.push_back('\n');
            paragraph.append(TrimLeft(text));
        }
        return paragraph;
    }

    /**
     * @brief Queue paragraphs and headings through the same inline path.
     * @param block Visual kind and optional heading level.
     * @param text Borrowed inline source.
     */
    void InlineBlock(MarkdownBlock block, std::string_view text) {
        Enter(block);
        events_.push_back({.action_ = Action::INLINE, .source_ = text});
        Leave(block.kind_);
    }

    /**
     * @brief Preserve one literal code line and its own separator.
     * @param line Borrowed content without its physical separator.
     */
    void CodeLine(std::string_view line) {
        if (!line.empty()) {
            events_.push_back({.action_ = Action::CODE, .source_ = line});
        }
        events_.push_back({.action_ = Action::CODE, .source_ = kNewline});
    }

    /**
     * @brief Consume indented or fenced literal code up to its closing boundary.
     * @param lines Remaining physical lines, beginning at the code block.
     * @param fence Opening fence or empty for indented code.
     * @return Number of lines consumed.
     */
    std::size_t ReadCode(std::span<const std::string_view> lines, std::string_view fence) {
        Enter({MarkdownBlockKind::CODE});
        std::size_t index = 0;
        if (!fence.empty()) {
            const auto indent = Indent(lines.front());
            index             = 1;
            for (; index < lines.size(); ++index) {
                if (ClosesFence(lines[index], fence)) {
                    ++index;
                    break;
                }
                CodeLine(StripIndent(lines[index], indent));
            }
        } else {
            auto end = index;
            while (index < lines.size() &&
                   (Indent(lines[index]) >= 4 || TrimLeft(lines[index]).empty())) {
                if (!TrimLeft(lines[index]).empty()) {
                    end = index + 1;
                }
                ++index;
            }
            for (const auto line : lines.first(end)) {
                CodeLine(StripIndent(line, 4));
            }
        }
        Leave(MarkdownBlockKind::CODE);
        return index;
    }

    /**
     * @brief Read quoted physical lines and any lazy paragraph continuation inside them.
     * @param lines Remaining source beginning with a quote.
     * @param depth Current container depth.
     * @return Lines consumed by the quote.
     */
    std::size_t ReadQuote(std::span<const std::string_view> lines, unsigned depth) {
        std::vector<std::string_view> nested;
        std::string_view              fence;
        bool                          lazy  = false;
        std::size_t                   index = 0;
        for (; index < lines.size(); ++index) {
            const auto line = lines[index];
            if (const auto content = QuoteContent(line)) {
                nested.push_back(*content);
                lazy = AllowLazyContinuation(*content, fence);
            } else if (lazy && !TrimLeft(line).empty() && !Interrupts(line) && !Setext(line)) {
                nested.push_back(line);
            } else {
                break;
            }
        }
        Enter({MarkdownBlockKind::QUOTE});
        ReadBlocks(nested, depth + 1);
        Leave(MarkdownBlockKind::QUOTE);
        return index;
    }

    /**
     * @brief Parse all consecutive items that share a marker type.
     * @param lines Remaining source starting at the list marker.
     * @param first Initial marker including the ordered starting number.
     * @param depth Current container depth.
     * @return Lines belonging to this list.
     */
    std::size_t
    ReadList(std::span<const std::string_view> lines, MarkdownListMarker first, unsigned depth) {
        const auto type =
            first.number_ ? MarkdownBlockKind::ORDERED_LIST : MarkdownBlockKind::BULLET_LIST;
        const auto list = events_.size();
        Enter({.kind_ = type, .number_ = first.number_.value_or(0), .tight_ = true});
        const auto same = [&](const std::optional<MarkdownListMarker>& marker) {
            return marker && marker->delimiter_ == first.delimiter_;
        };
        std::size_t index = 0;
        bool        loose = false;
        for (;;) {
            auto marker = ReadListMarker(lines[index]);
            if (!same(marker) || IsRule(lines[index])) {
                break;
            }
            auto firstLine = marker->first_line_;
            char task      = 0;
            if (firstLine.size() >= 4 && firstLine[0] == '[' && firstLine[2] == ']' &&
                (firstLine[1] == 'x' || firstLine[1] == 'X' || firstLine[1] == ' ') &&
                Common::IsAsciiWhitespace(firstLine[3])) {
                task      = firstLine[1];
                firstLine = TrimLeft(firstLine.substr(4));
            }
            std::vector<std::string_view> item{firstLine};
            std::string_view              fence;
            bool                          lazy  = AllowLazyContinuation(firstLine, fence);
            bool                          blank = false;
            for (++index; index < lines.size(); ++index) {
                const auto line = lines[index];
                if (TrimLeft(line).empty()) {
                    item.push_back({});
                    blank = true;
                    lazy  = false;
                } else if (Indent(line) >= marker->width_) {
                    const auto nested = StripIndent(line, marker->width_);
                    loose |= blank;
                    blank = false;
                    item.push_back(nested);
                    lazy = AllowLazyContinuation(nested, fence);
                } else if (lazy && !Interrupts(line) && !ReadListMarker(line) && !Setext(line)) {
                    item.push_back(line);
                } else {
                    break;
                }
            }
            while (!item.empty() && TrimLeft(item.back()).empty()) {
                item.pop_back();
            }
            Enter({.kind_ = MarkdownBlockKind::ITEM, .task_ = task});
            ReadBlocks(item, depth + 1);
            Leave(MarkdownBlockKind::ITEM);

            if (index == lines.size() || !same(ReadListMarker(lines[index])) ||
                IsRule(lines[index])) {
                break;
            }
            loose |= blank;
        }
        events_[list].block_.tight_ = !loose;
        Leave(type);
        return index;
    }

    /**
     * @brief Collect one reference definition, including a destination on a continuation line.
     * @param lines Source at the candidate definition.
     * @return Consumed lines, or zero for ordinary paragraph content.
     */
    std::size_t ReadReference(std::span<const std::string_view> lines) {
        auto line = TrimLeft(lines.front());
        if (!line.starts_with('[') || Indent(lines.front()) > 3) {
            return 0;
        }
        const auto labelEnd = line.find(kReferenceLabelEnd);
        if (labelEnd > 1000 || labelEnd <= 1) {
            return 0;
        }
        const auto label = line.substr(1, labelEnd - 1);
        if (label.find_first_of(kReferenceLabelBrackets) != std::string_view::npos) {
            return 0;
        }
        auto key = NormalizeMarkdownReference(label);
        if (key.empty()) {
            return 0;
        }
        line                 = TrimLeft(line.substr(labelEnd + 2));
        std::size_t consumed = 1;
        if (line.empty() && lines.size() > 1 && Indent(lines[1]) <= 3) {
            line = TrimLeft(lines[1]);
            ++consumed;
        }
        const auto destination = ReadMarkdownDestination(line);
        if (!destination) {
            return 0;
        }
        const auto trailing  = line.substr(destination->second);
        const auto remainder = TrimLeft(trailing);
        if (!remainder.empty()) {
            if (remainder.size() == trailing.size()) {
                return 0;
            }
            const auto title = ReadMarkdownLinkTitle(remainder);
            if (!title || !TrimLeft(remainder.substr(*title)).empty()) {
                return 0;
            }
        } else if (lines.size() > consumed && Indent(lines[consumed]) <= 3) {
            const auto next = TrimLeft(lines[consumed]);
            if (const auto title = ReadMarkdownLinkTitle(next);
                title && TrimLeft(next.substr(*title)).empty()) {
                ++consumed;
            }
        }
        references_.try_emplace(std::move(key), destination->first);
        return consumed;
    }

    /**
     * @brief Queue one table row and fill any missing trailing cells.
     * @param row Borrowed cell text.
     * @param alignments Borrowed per-column alignment.
     * @param header True for the table's heading row.
     */
    void TableRow(
        std::span<const std::string_view>        row,
        std::span<const MarkdownColumnAlignment> alignments,
        bool                                     header) {
        Enter({MarkdownBlockKind::ROW});
        const auto kind = header ? MarkdownBlockKind::HEADER_CELL : MarkdownBlockKind::CELL;
        for (std::size_t column = 0; column < alignments.size(); ++column) {
            Enter({.kind_ = kind, .alignment_ = alignments[column]});
            if (column < row.size()) {
                auto value = row[column];
                if (value.find(kTableEscapeCharacters) != std::string_view::npos) {
                    auto& unescaped = paragraphs_.emplace_back();
                    for (std::size_t index = 0; index < value.size(); ++index) {
                        if (value[index] == '\\' && index + 1 < value.size() &&
                            value[index + 1] == '|') {
                            ++index;
                        }
                        unescaped.push_back(value[index]);
                    }
                    value = unescaped;
                }
                events_.push_back({.action_ = Action::INLINE, .source_ = value});
            }
            Leave(kind);
        }
        Leave(MarkdownBlockKind::ROW);
    }

    /**
     * @brief Recognize a header/delimiter pair and consume its GFM body rows.
     * @param lines Source beginning at a possible table header.
     * @return Lines consumed, or zero if no table begins here.
     */
    std::size_t ReadTable(std::span<const std::string_view> lines) {
        if (lines.size() < 2 || Setext(lines[1]) ||
            (lines[0].find('|') == std::string_view::npos &&
             lines[1].find('|') == std::string_view::npos)) {
            return 0;
        }
        const auto alignments = TableAlignments(lines[1]);
        if (alignments.empty()) {
            return 0;
        }
        const auto header = SplitTableRow(lines[0], alignments.size() + 1);
        if (header.size() != alignments.size()) {
            return 0;
        }
        Enter({MarkdownBlockKind::TABLE});
        TableRow(header, alignments, true);
        std::size_t index      = 2;
        std::size_t emptyCells = 0;
        while (index < lines.size() && !TrimLeft(lines[index]).empty() &&
               !Interrupts(lines[index])) {
            const auto row = SplitTableRow(lines[index], alignments.size());
            emptyCells += alignments.size() - row.size();
            if (emptyCells > kTableEmptyCells) {
                break;
            }
            TableRow(row, alignments, false);
            ++index;
        }
        Leave(MarkdownBlockKind::TABLE);
        return index;
    }

    /**
     * @brief Consume an ordinary paragraph or convert it when a Setext underline follows.
     * @param lines Remaining physical lines beginning with paragraph text.
     * @return Number of lines consumed.
     */
    std::size_t ReadParagraph(std::span<const std::string_view> lines) {
        std::size_t end = 1;
        for (; end < lines.size() && !TrimLeft(lines[end]).empty(); ++end) {
            if (const auto level = Setext(lines[end])) {
                InlineBlock(
                    {.kind_ = MarkdownBlockKind::HEADING, .number_ = level},
                    Join(lines.first(end)));
                return end + 1;
            }
            if (Interrupts(lines[end])) {
                break;
            }
        }
        InlineBlock({MarkdownBlockKind::PARAGRAPH}, Join(lines.first(end)));
        return end;
    }

    /**
     * @brief Walk physical lines with block precedence in the current container.
     * @param lines Contents of the document, quote, or list item.
     * @param depth Number of enclosing containers.
     */
    void ReadBlocks(std::span<const std::string_view> lines, unsigned depth) {
        if (depth >= 64 && !lines.empty()) {
            InlineBlock({MarkdownBlockKind::PARAGRAPH}, Join(lines));
            return;
        }
        while (!lines.empty() && !stop_.stop_requested()) {
            const auto  line = lines.front();
            std::size_t used = 1;
            if (TrimLeft(line).empty()) {
                /*
                 * Blank lines separate blocks but are represented by native paragraph spacing.
                 */
            } else if (const auto fence = Fence(line); !fence.empty()) {
                used = ReadCode(lines, fence);
            } else if (const auto heading = Heading(line)) {
                InlineBlock(
                    {.kind_ = MarkdownBlockKind::HEADING, .number_ = heading->first},
                    heading->second);
            } else if (IsRule(line)) {
                Enter({MarkdownBlockKind::RULE});
                Leave(MarkdownBlockKind::RULE);
            } else if (QuoteContent(line)) {
                used = ReadQuote(lines, depth);
            } else if (const auto list = ReadListMarker(line)) {
                used = ReadList(lines, *list, depth);
            } else if (Indent(line) >= 4) {
                used = ReadCode(lines, {});
            } else if (const auto definitions = ReadReference(lines)) {
                used = definitions;
            } else if (const auto rows = ReadTable(lines)) {
                used = rows;
            } else {
                used = ReadParagraph(lines);
            }
            lines = lines.subspan(used);
        }
    }

    /**
     * @brief Source fragments and their enclosing block edges.
     */
    std::vector<Event> events_;

    /**
     * @brief Paragraphs requiring joined source, held at stable addresses through inline parsing.
     */
    std::deque<std::string> paragraphs_;

    /**
     * @brief First definition wins for every normalized label.
     */
    MarkdownReferences references_;

    /**
     * @brief Cancellation state shared with the caller for this parse.
     */
    const Common::StopToken& stop_;
};

}

/**
 * @brief Parse one independent Markdown document into renderer events.
 * @param source Validated source document.
 * @param sink Native renderer event receiver.
 * @param stop Cancellation token for the current document.
 */
void ParseMarkdownSyntax(
    std::string_view    source,
    MarkdownSyntaxSink& sink,
    Common::StopToken   stop) {
    if (stop.stop_requested()) {
        return;
    }
    if (source.find('\0') == std::string_view::npos) {
        BlockParser(stop).Parse(source, sink);
        return;
    }

    /*
     * Normalize NUL before recognizing syntax, including inside code and destinations.
     */
    std::string normalized;
    normalized.reserve(source.size());
    for (const char byte : source) {
        if (byte == '\0') {
            normalized.append(kReplacementCharacter);
        } else {
            normalized.push_back(byte);
        }
    }
    BlockParser(stop).Parse(normalized, sink);
}

}
