/**
 * @file markdown-parser.cc
 * @brief Projects MD4C's parser callbacks into selectable, styled Skia text.
 */

#include "markdown-parser.h"
#include "markdown-table-cell.h"

#include "md4c/md4c.h"

extern "C" {
#include "md4c/entity.h"
}

#include "common/files/util.h"
#include "common/strings/utf8.h"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief UTF-8 budget shared by file reads and in-memory parsing.
 */
constexpr std::size_t kMaxMarkdownBytes = 32 * 1024 * 1024;

/**
 * @brief Decode a single entity emitted by the parser while preserving unknown names.
 * @param target Destination UTF-8 buffer.
 * @param entity Entity including its ampersand and semicolon.
 */
void AppendEntity(std::string& target, std::string_view entity) {
    if (entity.starts_with("&#") && entity.ends_with(';')) {
        auto       digits = entity.substr(2, entity.size() - 3);
        const bool hex    = digits.starts_with('x') || digits.starts_with('X');
        if (hex) {
            digits.remove_prefix(1);
        }
        unsigned   scalar = 0;
        const auto result =
            std::from_chars(digits.data(), digits.data() + digits.size(), scalar, hex ? 16 : 10);
        if (result.ec != std::errc{} || result.ptr != digits.data() + digits.size() ||
            scalar == 0 || !Common::AppendUtf8(target, static_cast<char32_t>(scalar))) {
            target.append("\uFFFD");
        }
    } else if (const auto* named = entity_lookup(entity.data(), entity.size())) {
        for (const auto scalar : named->codepoints) {
            if (scalar) {
                static_cast<void>(Common::AppendUtf8(target, static_cast<char32_t>(scalar)));
            }
        }
    } else {
        target.append(entity);
    }
}

/**
 * @brief Decode a parser-provided destination attribute without reading past its size.
 * @param source Parser-provided segmented attribute.
 * @return UTF-8 destination.
 */
std::string DecodeAttribute(const MD_ATTRIBUTE& source) {
    std::string output;
    for (std::size_t index = 0; source.size && source.substr_offsets[index] < source.size;
         ++index) {
        const auto first = source.substr_offsets[index];
        const auto part =
            std::string_view(source.text + first, source.substr_offsets[index + 1] - first);
        if (source.substr_types[index] == MD_TEXT_ENTITY) {
            AppendEntity(output, part);
        } else if (source.substr_types[index] == MD_TEXT_NULLCHAR) {
            output.append("\uFFFD");
        } else {
            output.append(part);
        }
    }
    return output;
}

/**
 * @brief Convert ordered parser callbacks to native paragraphs and inline styles.
 */
class MarkdownParser final {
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
     * @return Parsed runs, or no value on failure.
     */
    std::optional<std::vector<RichTextRun>> Parse(std::string_view source) {
        const MD_PARSER parser{
            .abi_version = 0,
            .flags       = MD_DIALECT_GITHUB | MD_FLAG_NOHTML,
            .enter_block =
                [](MD_BLOCKTYPE type, void* detail, void* state) {
                    return Invoke(state, [&](auto& self) { self.EnterBlock(type, detail); });
                },
            .leave_block =
                [](MD_BLOCKTYPE type, void*, void* state) {
                    return Invoke(state, [&](auto& self) { self.LeaveBlock(type); });
                },
            .enter_span =
                [](MD_SPANTYPE type, void* detail, void* state) {
                    return Invoke(state, [&](auto& self) { self.EnterSpan(type, detail); });
                },
            .leave_span =
                [](MD_SPANTYPE type, void*, void* state) {
                    return Invoke(state, [&](auto& self) { self.LeaveSpan(type); });
                },
            .text =
                [](MD_TEXTTYPE type, const MD_CHAR* value, MD_SIZE size, void* state) {
                    return Invoke(state, [&](auto& self) { self.Text(type, {value, size}); });
                },
            .debug_log = nullptr,
            .syntax    = nullptr,
        };
        if (md_parse(
                source.empty() ? "" : source.data(),
                static_cast<MD_SIZE>(source.size()),
                &parser,
                this) != 0) {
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
     * @brief Run a callback with C-compatible failure handling.
     * @param state Parser address stored in the MD4C user data.
     * @param callback Replacement for one parser callback.
     * @return Zero to continue, or a negative value to abort.
     */
    static int Invoke(void* state, const auto& callback) noexcept {
        try {
            callback(*static_cast<MarkdownParser*>(state));
            return 0;
        } catch (...) {
            return -1;
        }
    }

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
            runs_.push_back({.text_ = "\n", .line_ = line_});
            line_open_ = false;
        }
    }

    /**
     * @brief Start or finish a logical native paragraph as Markdown block state changes.
     * @param type Incoming block.
     * @param detail Borrowed block-specific attributes.
     */
    void EnterBlock(MD_BLOCKTYPE type, const void* detail) {
        switch (type) {
        case MD_BLOCK_QUOTE:
            FinishLine();
            ++quotes_;
            break;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            if (!lists_.empty() && lists_.back().pending_ != RichListMarker::NONE) {
                StartLine();
            }
            FinishLine();
            if (type == MD_BLOCK_OL) {
                const auto& ordered = *static_cast<const MD_BLOCK_OL_DETAIL*>(detail);
                lists_.push_back({.next_ = ordered.start, .tight_ = ordered.is_tight != 0});
            } else {
                lists_.push_back(
                    {.tight_ = static_cast<const MD_BLOCK_UL_DETAIL*>(detail)->is_tight != 0});
            }
            break;
        case MD_BLOCK_LI: {
            const auto& item = *static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
            auto&       list = lists_.back();
            list.pending_    = item.is_task ? (item.task_mark == ' ' ? RichListMarker::UNCHECKED
                                                                     : RichListMarker::CHECKED)
                               : list.next_ ? RichListMarker::ORDERED
                                            : RichListMarker::BULLET;
            break;
        }
        case MD_BLOCK_H:
            FinishLine();
            heading_ =
                static_cast<std::uint8_t>(static_cast<const MD_BLOCK_H_DETAIL*>(detail)->level);
            break;
        case MD_BLOCK_CODE:
            FinishLine();
            code_block_ = runs_.size();
            break;
        case MD_BLOCK_P: FinishLine(); break;
        case MD_BLOCK_TABLE:
            FinishLine();
            table_start_ = runs_.size();
            break;
        case MD_BLOCK_HR:
            FinishLine();
            StartLine();
            line_.rule_color_ = style_.rule_color_;
            FinishLine(style_.paragraph_gap_);
            break;
        case MD_BLOCK_TR: table_columns_ = 0; break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            if (table_columns_++ != 0) {
                Append("  \u2502  ", style_.marker_color_);
            }
            const auto alignment = static_cast<const MD_BLOCK_TD_DETAIL*>(detail)->align;
            table_cells_.push_back(
                {.first_          = runs_.size(),
                 .column_         = table_columns_ - 1,
                 .leading_halves_ = alignment == MD_ALIGN_RIGHT    ? 2u
                                    : alignment == MD_ALIGN_CENTER ? 1u
                                                                   : 0u});
            header_cell_ = type == MD_BLOCK_TH;
            break;
        }
        default: break;
        }
    }

    /**
     * @brief Keep only block-level spacing and restore enclosing list and quote state.
     * @param type Completed block.
     */
    void LeaveBlock(MD_BLOCKTYPE type) {
        switch (type) {
        case MD_BLOCK_QUOTE:
            FinishLine();
            --quotes_;
            break;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            FinishLine();
            lists_.pop_back();
            break;
        case MD_BLOCK_LI:
            if (lists_.back().pending_ != RichListMarker::NONE) {
                StartLine();
            }
            FinishLine(lists_.back().tight_ ? 2.f : style_.paragraph_gap_);
            break;
        case MD_BLOCK_H:
            FinishLine(style_.paragraph_gap_);
            heading_ = 0;
            break;
        case MD_BLOCK_CODE:
            FinishLine();
            if (runs_.size() > *code_block_) {
                runs_.back().line_.spacing_after_ = style_.paragraph_gap_;
            }
            code_block_.reset();
            break;
        case MD_BLOCK_P:
            FinishLine(!lists_.empty() && lists_.back().tight_ ? 2.f : style_.paragraph_gap_);
            break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD:
            table_cells_.back().last_ = runs_.size();
            header_cell_              = false;
            break;
        case MD_BLOCK_TR:
            StartLine();
            FinishLine(3);
            break;
        case MD_BLOCK_TABLE:
            AlignTable();
            table_cells_.clear();
            if (runs_.size() > table_start_) {
                runs_.back().line_.spacing_after_ = style_.paragraph_gap_;
            }
            break;
        case MD_BLOCK_DOC: FinishLine(); break;
        default:           break;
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
                    // Mixed-width text and attachments retain their natural rich-text layout.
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
     * @param detail Borrowed link or image destination when present.
     */
    void EnterSpan(MD_SPANTYPE type, const void* detail) {
        if (image_depth_) {
            if (type == MD_SPAN_IMG) {
                ++image_depth_;
            }
            return;
        }
        if (type == MD_SPAN_IMG) {
            image_depth_ = 1;
            image_destination_ =
                DecodeAttribute(static_cast<const MD_SPAN_IMG_DETAIL*>(detail)->src);
            return;
        }
        span_stack_.push_back(inline_);
        switch (type) {
        case MD_SPAN_EM:     inline_.italic_ = true; break;
        case MD_SPAN_STRONG: inline_.bold_ = true; break;
        case MD_SPAN_DEL:    inline_.strikethrough_ = true; break;
        case MD_SPAN_CODE:
            inline_.font_family_ = style_.code_font_;
            inline_.color_       = style_.code_color_;
            inline_.highlight_   = style_.code_background_;
            break;
        case MD_SPAN_A:
            inline_.link_  = DecodeAttribute(static_cast<const MD_SPAN_A_DETAIL*>(detail)->href);
            inline_.color_ = style_.link_color_;
            inline_.underline_ = true;
            break;
        default: break;
        }
    }

    /**
     * @brief Restore inline state or attach an approved image with its accessible fallback.
     * @param type Completed span.
     */
    void LeaveSpan(MD_SPANTYPE type) {
        if (image_depth_) {
            if (type != MD_SPAN_IMG || --image_depth_ != 0) {
                return;
            }
            auto asset =
                images_ && !image_destination_.empty() ? images_(image_destination_) : nullptr;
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
     */
    void Append(std::string_view value, std::optional<SkColor> color = {}) {
        if (value.empty()) {
            return;
        }
        StartLine();
        auto run  = inline_;
        run.text_ = value;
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
        runs_.push_back(std::move(run));
    }

    /**
     * @brief Distinguish source wrapping from a published hard line or literal code newline.
     * @param type Parser text interpretation.
     * @param value Original parser span.
     */
    void Text(MD_TEXTTYPE type, std::string_view value) {
        std::string decoded;
        if (type == MD_TEXT_ENTITY) {
            AppendEntity(decoded, value);
            value = decoded;
        } else if (type == MD_TEXT_NULLCHAR) {
            value = "\uFFFD";
        }
        if (image_depth_) {
            image_alt_.append(type == MD_TEXT_BR || type == MD_TEXT_SOFTBR ? " " : value);
        } else if (type == MD_TEXT_SOFTBR) {
            Append(" ");
        } else if (type == MD_TEXT_BR) {
            StartLine();
            FinishLine();
        } else if (type == MD_TEXT_CODE && code_block_) {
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
    const auto bytes = Common::ReadFile(path, kMaxMarkdownBytes);
    if (!bytes) {
        return {};
    }
    const auto& contents = bytes.GetValue();
    auto        text     = std::string(contents.begin(), contents.end());
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.erase(0, 3);
    }
    return text;
}

/**
 * @brief Translate Markdown to native display runs without passing HTML to a browser.
 * @param markdown Borrowed UTF-8 source bytes.
 * @param style Markdown presentation roles.
 * @param images Optional resolver for embedded images.
 * @return Owned render runs, or no value when parsing failed.
 */
std::optional<std::vector<RichTextRun>> ParseMarkdown(
    std::string_view             markdown,
    const MarkdownStyle&         style,
    const MarkdownImageResolver& images) {
    if (markdown.size() > kMaxMarkdownBytes || !Common::IsValidUtf8(markdown)) {
        return {};
    }
    return MarkdownParser(style, images).Parse(markdown);
}

}
