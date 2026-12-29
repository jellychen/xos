/**
 * @file markdown-parser.cc
 * @brief Projects our Markdown parser events into selectable, styled Skia text.
 */

#include "markdown-parser.h"

#include "../../../assets/assets.h"
#include "markdown-syntax.h"
#include "markdown-table-cell.h"

#include "../../../renderer/image-asset.h"
#include "common/strings/utf8.h"

#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kUtf8Bom[]           = "\xEF\xBB\xBF";
constexpr char kNewline[]           = "\n";
constexpr char kQuoteIndentMarker[] = "  \u2502  ";
constexpr char kSpace[]             = " ";

/**
 * @brief UTF-8 budget shared by file reads and in-memory parsing.
 */
constexpr std::size_t kMaxMarkdownBytes = 32 * 1024 * 1024;

/**
 * @brief Skip a UTF-8 signature before parsing an imported document or pasted text.
 * @param text Borrowed source, possibly beginning with a byte-order mark.
 * @return Source view beginning at the first Markdown token.
 */
std::string_view SkipUtf8Bom(std::string_view text) noexcept {
    constexpr std::string_view kBom = kUtf8Bom;
    if (text.starts_with(kBom)) {
        text.remove_prefix(kBom.size());
    }
    return text;
}

/**
 * @brief Convert ordered parser callbacks to native paragraphs and inline styles.
 */
class MarkdownParser final : public MarkdownSyntaxSink {
public:

    /**
     * @brief Set the retained theme and resolver for one parse.
     * @param style Borrowed appearance snapshot.
     * @param images Optional image resolver.
     */
    MarkdownParser(const MarkdownStyle& style, const MarkdownImageResolver& images)
        : style_(style), images_(images) {
    }

    /**
     * @brief Run the parser and publish complete native runs only after success.
     * @param source Borrowed source bytes.
     * @param stop Cancellation request to discard incomplete output.
     * @return Parsed runs, or no value on failure.
     */
    std::optional<std::vector<RichTextRun>> Parse(std::string_view source, Common::StopToken stop) {
        try {
            ParseMarkdownSyntax(source, *this, stop);
            if (stop.stop_requested()) {
                return {};
            }
            FinishLine();
        } catch (...) {
            return {};
        }
        return std::move(runs_);
    }

private:

    /**
     * @brief List state belonging to the current nesting level.
     */
    struct List {
        /**
         * @brief Unconsumed marker of the current item.
         */
        RichListMarker pending_ = RichListMarker::NONE;

        /**
         * @brief Number of the next ordered item, absent for bullets.
         */
        std::optional<std::uint32_t> next_;

        /**
         * @brief Whether the preceding and following items are visually tight.
         */
        bool tight_ = false;
    };

    /**
     * @brief Set native paragraph properties when its first run arrives.
     */
    void StartLine() {
        if (line_open_) {
            return;
        }
        line_open_ = true;
        line_      = {
                 .heading_      = heading_,
                 .indent_       = static_cast<std::uint8_t>(std::min<std::size_t>(
                8, (lists_.empty() ? 0 : lists_.size() - 1) + (quotes_ == 0 ? 0 : quotes_ - 1))),
                 .quote_        = quotes_ != 0,
                 .marker_color_ = style_.marker_color_,
        };
        if (!lists_.empty()) {
            auto& list  = lists_.back();
            line_.list_ = std::exchange(list.pending_, RichListMarker::NONE);
            if (line_.list_ == RichListMarker::ORDERED) {
                line_.ordinal_ = (*list.next_)++;
            } else if (line_.list_ == RichListMarker::NONE) {
                ++line_.indent_;
            }
        }
    }

    /**
     * @brief Commit a pending line with its terminating newline and optional block spacing.
     * @param gap Logical space after the line.
     */
    void FinishLine(float gap = 0) {
        if (line_open_) {
            line_.spacing_after_ = gap;
            runs_.push_back({.text_ = kNewline, .line_ = line_});
            line_open_ = false;
        }
    }

    /**
     * @brief Start or finish a logical native paragraph as Markdown block state changes.
     * @param block Incoming block kind and presentation metadata.
     */
    void EnterBlock(MarkdownBlock block) override {
        const auto type = block.kind_;
        switch (type) {
        case MarkdownBlockKind::QUOTE:
            FinishLine();
            ++quotes_;
            break;
        case MarkdownBlockKind::BULLET_LIST:
        case MarkdownBlockKind::ORDERED_LIST:
            if (!lists_.empty() && lists_.back().pending_ != RichListMarker::NONE) {
                StartLine();
            }
            FinishLine();
            lists_.push_back({
                .next_  = type == MarkdownBlockKind::ORDERED_LIST ? std::optional(block.number_)
                                                                  : std::nullopt,
                .tight_ = block.tight_,
            });
            break;
        case MarkdownBlockKind::ITEM: {
            auto& list    = lists_.back();
            list.pending_ = block.task_  ? (block.task_ == ' ' ? RichListMarker::UNCHECKED
                                                               : RichListMarker::CHECKED)
                            : list.next_ ? RichListMarker::ORDERED
                                         : RichListMarker::BULLET;
            break;
        }
        case MarkdownBlockKind::HEADING:
            FinishLine();
            heading_ = static_cast<std::uint8_t>(block.number_);
            break;
        case MarkdownBlockKind::CODE:
            FinishLine();
            code_block_ = runs_.size();
            break;
        case MarkdownBlockKind::PARAGRAPH: FinishLine(); break;
        case MarkdownBlockKind::TABLE:
            FinishLine();
            table_start_ = runs_.size();
            break;
        case MarkdownBlockKind::RULE:
            FinishLine();
            StartLine();
            line_.rule_color_ = style_.rule_color_;
            FinishLine(style_.paragraph_gap_);
            break;
        case MarkdownBlockKind::ROW:         table_columns_ = 0; break;
        case MarkdownBlockKind::HEADER_CELL:
        case MarkdownBlockKind::CELL:        {
            if (table_columns_++ != 0) {
                Append(kQuoteIndentMarker, style_.marker_color_, false);
            }
            const auto alignment = block.alignment_;
            table_cells_.push_back(
                {.first_          = runs_.size(),
                 .column_         = table_columns_ - 1,
                 .leading_halves_ = alignment == MarkdownColumnAlignment::RIGHT    ? 2u
                                    : alignment == MarkdownColumnAlignment::CENTER ? 1u
                                                                                   : 0u});
            header_cell_ = type == MarkdownBlockKind::HEADER_CELL;
            break;
        }
        default: break;
        }
    }

    /**
     * @brief Keep only block-level spacing and restore enclosing list and quote state.
     * @param type Completed block.
     */
    void LeaveBlock(MarkdownBlockKind type) override {
        switch (type) {
        case MarkdownBlockKind::QUOTE:
            FinishLine();
            --quotes_;
            break;
        case MarkdownBlockKind::BULLET_LIST:
        case MarkdownBlockKind::ORDERED_LIST:
            FinishLine();
            lists_.pop_back();
            break;
        case MarkdownBlockKind::ITEM:
            if (lists_.back().pending_ != RichListMarker::NONE) {
                StartLine();
            }
            FinishLine(lists_.back().tight_ ? 2.f : style_.paragraph_gap_);
            break;
        case MarkdownBlockKind::HEADING:
            FinishLine(style_.paragraph_gap_);
            heading_ = 0;
            break;
        case MarkdownBlockKind::CODE:
            FinishLine();
            if (runs_.size() > *code_block_) {
                runs_.back().line_.spacing_after_ = style_.paragraph_gap_;
            }
            code_block_.reset();
            break;
        case MarkdownBlockKind::PARAGRAPH:
            FinishLine(!lists_.empty() && lists_.back().tight_ ? 2.f : style_.paragraph_gap_);
            break;
        case MarkdownBlockKind::HEADER_CELL:
        case MarkdownBlockKind::CELL:
            table_cells_.back().last_ = runs_.size();
            header_cell_              = false;
            break;
        case MarkdownBlockKind::ROW:
            StartLine();
            FinishLine(3);
            break;
        case MarkdownBlockKind::TABLE:
            AlignTable();
            table_cells_.clear();
            if (runs_.size() > table_start_) {
                runs_.back().line_.spacing_after_ = style_.paragraph_gap_;
            }
            break;
        default: break;
        }
    }

    /**
     * @brief Align compact text tables without introducing separate selection trees.
     */
    void AlignTable() {
        constexpr std::size_t    kMaxColumnWidth = 32;
        std::vector<std::size_t> widths;
        for (auto& cell : table_cells_) {
            for (auto index = cell.first_; index < cell.last_; ++index) {
                const auto& run = runs_[index];
                if (run.image_ || std::ranges::any_of(run.text_, [](unsigned char unit) {
                        return unit < ' ' || unit > '~';
                    })) {
                    /*
                     * Mixed-width text and attachments retain their natural rich-text layout.
                     */
                    return;
                }
                cell.width_ += run.text_.size();
            }
            if (cell.width_ > kMaxColumnWidth || cell.column_ >= 16) {
                return;
            }
            if (widths.size() <= cell.column_) {
                widths.resize(cell.column_ + 1);
            }
            widths[cell.column_] = std::max(widths[cell.column_], cell.width_);
        }
        std::size_t padding = 0;
        for (const auto& cell : table_cells_) {
            padding += widths[cell.column_] - cell.width_;
        }
        if (padding > 1024 * 1024) {
            return;
        }
        for (auto index = table_start_; index < runs_.size(); ++index) {
            runs_[index].font_family_ = style_.code_font_;
        }
        if (padding == 0) {
            return;
        }
        std::vector<RichTextRun> table;
        table.reserve(runs_.size() - table_start_ + 2 * table_cells_.size());
        auto       next          = table_start_;
        const auto appendThrough = [&](std::size_t end) {
            for (; next < end; ++next) {
                table.push_back(std::move(runs_[next]));
            }
        };
        const auto appendSpace = [&](std::size_t count) {
            if (count != 0) {
                table.push_back(
                    {.text_ = std::string(count, ' '), .font_family_ = style_.code_font_});
            }
        };
        for (const auto& cell : table_cells_) {
            const auto extra   = widths[cell.column_] - cell.width_;
            const auto leading = extra * cell.leading_halves_ / 2;
            appendThrough(cell.first_);
            appendSpace(leading);
            appendThrough(cell.last_);
            appendSpace(extra - leading);
        }
        appendThrough(runs_.size());
        runs_.resize(table_start_);
        runs_.insert(
            runs_.end(),
            std::make_move_iterator(table.begin()),
            std::make_move_iterator(table.end()));
    }

    /**
     * @brief Compose nested inline formatting without losing the prior run style.
     * @param type Incoming span.
     * @param destination Decoded link or image destination when present.
     */
    void EnterSpan(MarkdownSpanKind type, std::string_view destination) override {
        if (image_depth_) {
            if (type == MarkdownSpanKind::IMAGE) {
                ++image_depth_;
            }
            return;
        }
        if (type == MarkdownSpanKind::IMAGE) {
            image_depth_       = 1;
            image_destination_ = destination;
            return;
        }
        span_stack_.push_back(inline_);
        switch (type) {
        case MarkdownSpanKind::EMPHASIS: inline_.italic_ = true; break;
        case MarkdownSpanKind::STRONG:   inline_.bold_ = true; break;
        case MarkdownSpanKind::STRIKE:   inline_.strikethrough_ = true; break;
        case MarkdownSpanKind::CODE:
            inline_.font_family_ = style_.code_font_;
            inline_.color_       = style_.code_color_;
            inline_.highlight_   = style_.code_background_;
            break;
        case MarkdownSpanKind::LINK:
            inline_.link_      = destination;
            inline_.color_     = style_.link_color_;
            inline_.underline_ = true;
            break;
        default: break;
        }
    }

    /**
     * @brief Restore inline state or attach an approved image with its accessible fallback.
     * @param type Completed span.
     */
    void LeaveSpan(MarkdownSpanKind type) override {
        if (image_depth_) {
            if (type != MarkdownSpanKind::IMAGE || --image_depth_ != 0) {
                return;
            }
            sk_sp<SkImage> asset;
            if (Assets::IsUrl(image_destination_)) {
                asset = LoadRasterImage(image_destination_);
            } else if (images_ && !image_destination_.empty()) {
                asset = images_(image_destination_);
            }
            if (asset) {
                StartLine();
                auto image               = inline_;
                image.image_size_.fWidth = static_cast<float>(std::min(480, asset->width()));
                image.image_             = std::move(asset);
                image.text_              = std::move(image_alt_);
                runs_.push_back(std::move(image));
            } else {
                Append(image_alt_, style_.marker_color_);
            }
            image_alt_.clear();
            image_destination_.clear();
            return;
        }
        inline_ = std::move(span_stack_.back());
        span_stack_.pop_back();
    }

    /**
     * @brief Collect one formatted fragment, wrapping run styling around content only.
     * @param value Borrowed UTF-8 fragment.
     * @param color Optional marker or fallback override.
     * @param coalesce True when this fragment may extend an existing run.
     */
    void Append(std::string_view value, std::optional<SkColor> color = {}, bool coalesce = true) {
        if (value.empty()) {
            return;
        }
        StartLine();
        auto run = inline_;
        if (code_block_) {
            run.font_family_ = style_.code_font_;
            run.color_       = style_.code_color_;
            run.highlight_   = style_.code_background_;
        } else if (header_cell_) {
            run.bold_      = true;
            run.highlight_ = style_.code_background_;
        }
        if (color) {
            run.color_ = color;
        }
        const auto typography = [](const RichTextRun& span) {
            return std::tie(
                span.font_family_,
                span.link_,
                span.font_size_,
                span.color_,
                span.highlight_,
                span.baseline_shift_,
                span.bold_,
                span.italic_,
                span.underline_,
                span.strikethrough_,
                span.line_);
        };

        /*
         * Entity callbacks and source wrapping can split a single shaped style into many spans.
         */
        const bool firstInCell =
            !table_cells_.empty() && table_cells_.back().first_ == runs_.size();
        if (coalesce && !firstInCell && !runs_.empty() && !runs_.back().image_ &&
            !runs_.back().text_.ends_with('\n') && typography(runs_.back()) == typography(run)) {
            runs_.back().text_.append(value);
            return;
        }
        run.text_ = value;
        runs_.push_back(std::move(run));
    }

    /**
     * @brief Distinguish source wrapping from a published hard line or literal code newline.
     * @param type Parser text interpretation.
     * @param value Original parser span.
     */
    void Text(MarkdownTextKind type, std::string_view value) override {
        if (image_depth_) {
            image_alt_.append(
                type == MarkdownTextKind::HARD_BREAK || type == MarkdownTextKind::SOFT_BREAK
                    ? kSpace
                    : value);
        } else if (type == MarkdownTextKind::SOFT_BREAK) {
            Append(kSpace);
        } else if (type == MarkdownTextKind::HARD_BREAK) {
            StartLine();
            FinishLine();
        } else if (type == MarkdownTextKind::CODE && code_block_) {
            for (auto lineEnd = value.find('\n'); lineEnd != std::string_view::npos;
                 lineEnd      = value.find('\n')) {
                StartLine();
                Append(value.substr(0, lineEnd));
                FinishLine();
                value.remove_prefix(lineEnd + 1);
            }
            Append(value);
        } else {
            Append(value);
        }
    }

    /**
     * @brief Theme roles borrowed during parsing.
     */
    const MarkdownStyle& style_;

    /**
     * @brief Application-approved image resolver.
     */
    const MarkdownImageResolver& images_;

    /**
     * @brief Native output runs in document order.
     */
    std::vector<RichTextRun> runs_;

    /**
     * @brief Active ordered and unordered list scopes.
     */
    std::vector<List> lists_;

    /**
     * @brief Style snapshots for nested inline marks.
     */
    std::vector<RichTextRun> span_stack_;

    /**
     * @brief Effective style of the next inline fragment.
     */
    RichTextRun inline_;

    /**
     * @brief Format recorded on the current paragraph terminator.
     */
    RichLineStyle line_;

    /**
     * @brief Decoded source of the outermost image span.
     */
    std::string image_destination_;

    /**
     * @brief Plain text of the outermost image span.
     */
    std::string image_alt_;

    /**
     * @brief Nested image count while collecting alternate text.
     */
    std::size_t image_depth_ = 0;

    /**
     * @brief Active quote nesting level.
     */
    std::size_t quotes_ = 0;

    /**
     * @brief Number of cells already started in the current table row.
     */
    std::size_t table_columns_ = 0;

    /**
     * @brief First native run belonging to the active table.
     */
    std::size_t table_start_ = 0;

    /**
     * @brief Source run intervals used to align a compact table.
     */
    std::vector<MarkdownTableCell> table_cells_;

    /**
     * @brief Active ATX or Setext heading level.
     */
    std::uint8_t heading_ = 0;

    /**
     * @brief Whether a paragraph is waiting for a terminator.
     */
    bool line_open_ = false;

    /**
     * @brief Output index at the start of the active literal code block.
     */
    std::optional<std::size_t> code_block_;

    /**
     * @brief Whether the active table cell is in its header.
     */
    bool header_cell_ = false;
};

}

/**
 * @brief Read a bounded UTF-8 source and strip an optional UTF-8 BOM.
 * @param path Local Markdown file.
 * @return Owned source text or no value on file errors.
 */
std::optional<std::string> ReadMarkdownFile(const std::filesystem::path& path) {
    const auto bytes = Assets::ReadFile(path, kMaxMarkdownBytes);
    if (!bytes) {
        return {};
    }
    const auto& contents = bytes.GetValue();
    auto        text     = std::string(contents.begin(), contents.end());
    if (text.starts_with(kUtf8Bom)) {
        text.erase(0, 3);
    }
    return text;
}

/**
 * @brief Translate Markdown to native display runs without passing HTML to a browser.
 * @param markdown Borrowed UTF-8 source bytes.
 * @param style Markdown presentation roles.
 * @param images Optional resolver for embedded images.
 * @param stop Worker cancellation, when specified.
 * @param directory Mounted directory for document-relative image references.
 * @return Owned render runs, or no value when parsing failed.
 */
std::optional<std::vector<RichTextRun>> ParseMarkdown(
    std::string_view             markdown,
    const MarkdownStyle&         style,
    const MarkdownImageResolver& images,
    Common::StopToken            stop,
    const std::filesystem::path& directory) {
    if (stop.stop_requested() || markdown.size() > kMaxMarkdownBytes ||
        !Common::IsValidUtf8(markdown)) {
        return {};
    }
    if (!images && Assets::IsAsset(directory)) {
        const MarkdownImageResolver resolve = [&](std::string_view destination) -> sk_sp<SkImage> {
            if (destination.find(':') != destination.npos) {
                return {};
            }
            const auto path = Assets::Resolve(directory, Assets::FromUtf8(destination));
            return Assets::IsAsset(path) ? LoadRasterImage(Assets::ToUtf8(path)) : nullptr;
        };
        return MarkdownParser(style, resolve).Parse(SkipUtf8Bom(markdown), std::move(stop));
    }
    return MarkdownParser(style, images).Parse(SkipUtf8Bom(markdown), std::move(stop));
}

}
