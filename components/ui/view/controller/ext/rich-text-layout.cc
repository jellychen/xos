/**
 * @file rich-text-layout.cc
 * @brief Shapes rich text in reusable blocks and restricts geometry queries to the viewport.
 */

#include "rich-text-layout.h"

#include "rich-delta.h"
#include "rich-strings.h"

#include "../../../backend/unicode.h"
#include "../../../backend/system-fonts.h"

#if defined(XOS_UI_HAS_ONETBB)
#include "common/threading/parallel.h"
#endif
#include "../../../renderer/text/text-layout.h"
#include "../../../renderer/text/text-paragraph.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode.h"
#include "modules/skunicode/include/SkUnicode_icu.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <array>
#include <unordered_map>

namespace XOS::UI::Detail {
namespace {

using namespace skia::textlayout;

/**
 * @brief Target UTF-16 span size between natural hard paragraph boundaries.
 */
constexpr std::size_t kBlockLength = 768;

#if defined(XOS_UI_HAS_ONETBB)
/**
 * @brief Shape enough independent blocks to amortize oneTBB scheduling.
 */
constexpr std::size_t kParallelRichBlocks = 16;

/**
 * @brief Bound CPU usage so an expensive resize leaves other UI work capacity.
 */
constexpr Common::Threading::ParallelOptions kRichLayoutWorkers{
    .grain_size_      = 1,
    .max_concurrency_ = 6,
};

/**
 * @brief Mutable Skia resources used by one independent set of paragraph blocks.
 */
using RichLayoutResources = std::pair<sk_sp<FontCollection>, sk_sp<SkUnicode>>;
#endif

/**
 * @brief Test whether an interval endpoint can be reused after changing adjacent runs.
 * @param text Current UTF-16 document.
 * @param offset Candidate boundary, including either document end.
 * @return True at an endpoint or after a complete Unicode paragraph separator.
 */
bool IsBlockBoundary(std::u16string_view text, std::size_t offset) noexcept {
    if (offset == 0 || offset == text.size()) {
        return true;
    }
    const auto previous = text[offset - 1];
    return previous == u'\n' || previous == u'\u2029' ||
           (previous == u'\r' && text[offset] != u'\n');
}

/**
 * @brief Find a nearby paragraph boundary without splitting a CRLF or a bidi paragraph.
 * @param text Entire UTF-16 document.
 * @param first Inclusive start of the new block.
 * @return Exclusive end of the block, including the separator if one was found.
 */
std::size_t FindBlockEnd(std::u16string_view text, std::size_t first) {
    const auto remaining = text.size() - first;
    if (remaining <= 2 * kBlockLength) {
        return text.size();
    }
    const auto separator =
        text.find_first_of(RichStrings::kParagraphSeparators, first + kBlockLength - 1);
    if (separator == std::u16string_view::npos) {
        return text.size();
    }
    const bool crlf =
        text[separator] == u'\r' && separator + 1 < text.size() && text[separator + 1] == u'\n';
    return separator + (crlf ? 2 : 1);
}

/**
 * @brief Find the end of one hard line, including its addressable separator.
 * @param text Complete logical text.
 * @param first First UTF-16 unit of the paragraph.
 * @return Exclusive range end.
 */
std::size_t FindRichLineEnd(std::u16string_view text, std::size_t first) {
    const auto end = text.find_first_of(RichStrings::kParagraphSeparators, first);
    if (end == std::u16string_view::npos) {
        return text.size();
    }
    return end + (text[end] == u'\r' && end + 1 < text.size() && text[end + 1] == u'\n' ? 2 : 1);
}

/**
 * @brief Skip the separator when shaping a paragraph that already has its own block.
 * @param text Complete logical text.
 * @param first Beginning of the hard line.
 * @param last Exclusive range end including the separator.
 * @return Exclusive end of the text rendered by Skia.
 */
std::size_t
ExcludeRichLineSeparator(std::u16string_view text, std::size_t first, std::size_t last) {
    if (first < last &&
        RichStrings::kParagraphSeparators.find(text[last - 1]) != std::u16string_view::npos) {
        --last;
        if (first < last && text[last] == u'\n' && text[last - 1] == u'\r') {
            --last;
        }
    }
    return last;
}

/**
 * @brief Bound image lookup in a long hard paragraph to the viewport's wrapped lines.
 * @param paragraph Laid-out paragraph.
 * @param top Top of the viewport relative to the paragraph origin.
 * @param bottom Bottom of the viewport relative to the paragraph origin.
 * @return Half-open UTF-8 range, including a neighboring line for rounding and overhang.
 */
TextRange FindVisibleImageRange(Paragraph& paragraph, float top, float bottom) {
    const auto lines    = static_cast<int>(paragraph.lineNumber());
    const auto findLine = [&](float y) {
        int first = 0;
        int last  = lines;
        while (first < last) {
            const auto  line = first + (last - first) / 2;
            LineMetrics metrics;
            if (!paragraph.getLineMetricsAt(line, &metrics) || !std::isfinite(metrics.fBaseline)) {
                return -1;
            }
            if (metrics.fBaseline < y) {
                first = line + 1;
            } else {
                last = line;
            }
        }
        return first;
    };
    const auto first = findLine(top);
    const auto last  = findLine(bottom);
    if (lines == 0 || first < 0 || last < 0) {
        return {0, std::numeric_limits<std::size_t>::max()};
    }
    return {
        paragraph.getActualTextRange(std::max(0, first - 1), true).start,
        paragraph.getActualTextRange(std::min(lines - 1, last), true).end};
}

}

/**
 * @brief Stores the layout and image positions for one logical document range.
 */
struct RichTextLayout::Block {
    /**
     * @brief Inclusive UTF-16 document offset.
     */
    std::size_t first_;

    /**
     * @brief Exclusive UTF-16 document offset.
     */
    std::size_t last_;

    /**
     * @brief Layout top in document coordinates.
     */
    float top_ = 0;

    /**
     * @brief Layout bottom in document coordinates.
     */
    float bottom_ = 0;

    /**
     * @brief Width of this block's active wrap layout, or zero before the first measurement.
     */
    float width_ = 0;

    /**
     * @brief Exact height at the current wrap width, including any empty terminal line.
     */
    float height_ = 0;

    /**
     * @brief Height of Skia's terminal empty line, shared with the next block.
     */
    float trailing_height_ = 0;

    /**
     * @brief Longest visual line at the current wrap width.
     */
    float longest_line_ = 0;

    /**
     * @brief Presentation of a formatted hard line.
     */
    RichLineStyle line_;

    /**
     * @brief Reserved width for indentation and the leading marker.
     */
    float inset_ = 0;

    /**
     * @brief Ordinal of an ordered list item in its contiguous list.
     */
    std::size_t ordinal_ = 0;

    /**
     * @brief True when indentation is applied on the right.
     */
    bool rtl_ = false;

    /**
     * @brief Paragraph and its retained paint commands.
     */
    std::unique_ptr<TextParagraph> paragraph_;

#if defined(XOS_UI_HAS_ONETBB)
    /**
     * @brief Shared font and ICU caches accessed by one worker at a time.
     */
    std::shared_ptr<const RichLayoutResources> resources_;
#endif

    /**
     * @brief Image positions as paragraph-local UTF-8 offsets and source run indices.
     */
    std::vector<std::pair<std::size_t, std::size_t>> image_sources_;

    /**
     * @brief Visual rectangles parallel to the image sources, resolved on demand at this width.
     */
    std::vector<std::optional<SkRect>> image_rects_;
};

/**
 * @brief Start without any retained paragraphs.
 */
RichTextLayout::RichTextLayout() = default;

/**
 * @brief Destroy block state and its Skia resources.
 */
RichTextLayout::~RichTextLayout() = default;

/**
 * @brief Move an independently shaped document and its indexes into the live view.
 * @param other Layout to adopt.
 * @return This layout.
 */
RichTextLayout& RichTextLayout::operator=(RichTextLayout&& other) noexcept = default;

/**
 * @brief Build runs without breaking shaping across soft wraps or within a bidi paragraph.
 * @param text UTF-16 document.
 * @param runs Source text and image spans.
 * @param runEnds Exclusive UTF-16 end of each source span.
 * @param style Default paragraph style.
 * @param independent True when the current thread must avoid the UI's caches.
 * @param stop Optional cancellation for unpublished shapes.
 */
void RichTextLayout::Build(
    std::u16string_view          text,
    std::span<const RichTextRun> runs,
    std::span<const std::size_t> runEnds,
    const ParagraphStyle&        style,
    bool                         independent,
    Common::StopToken            stop) {
    const auto hasFormattedLines =
        std::ranges::any_of(runs, [](const auto& run) { return run.line_ != RichLineStyle{}; });
    if (hard_lines_ != hasFormattedLines) {
        blocks_.clear();
        hard_lines_ = hasFormattedLines;
    }
    auto retained = std::move(blocks_);
    blocks_.clear();
    blocks_.reserve(retained.size());
    width_.reset();
    auto        reuse     = retained.begin();
    std::size_t newBlocks = 0;
    for (std::size_t first = 0; first < text.size();) {
        if (stop.stop_requested()) {
            Reset();
            return;
        }

        /*
         * An adjacent edit can turn an old CR boundary into the middle of a new CRLF.
         */
        while (reuse != retained.end() &&
               (reuse->first_ < first || !IsBlockBoundary(text, reuse->first_) ||
                !IsBlockBoundary(text, reuse->last_))) {
            ++reuse;
        }
        if (reuse != retained.end() && reuse->first_ == first) {
            first = reuse->last_;
            blocks_.push_back(std::move(*reuse++));
            continue;
        }
        auto last = hard_lines_ ? FindRichLineEnd(text, first) : FindBlockEnd(text, first);
        if (reuse != retained.end()) {
            /*
             * End the rebuilt interval at the next retained paragraph even after an insertion.
             */
            last = std::min(last, reuse->first_);
        }
        blocks_.push_back(Block{.first_ = first, .last_ = last});
        ++newBlocks;
        first = last;
    }

    if (hard_lines_) {
        std::size_t ordinal = 0;
        for (auto& block : blocks_) {
            if (stop.stop_requested()) {
                Reset();
                return;
            }
            const auto paintEnd = ExcludeRichLineSeparator(text, block.first_, block.last_);
            if (paintEnd < block.last_) {
                const auto run = std::ranges::upper_bound(runEnds, block.last_ - 1);
                if (run != runEnds.end()) {
                    block.line_ = runs[static_cast<std::size_t>(run - runEnds.begin())].line_;
                }
            }
            ordinal        = block.line_.list_ == RichListMarker::ORDERED
                                 ? (block.line_.ordinal_ ? *block.line_.ordinal_ : ordinal + 1)
                                 : 0;
            block.ordinal_ = ordinal;
        }
    }
#if defined(XOS_UI_HAS_ONETBB)
    const bool parallel = !independent && newBlocks >= kParallelRichBlocks;
#else
    static_cast<void>(newBlocks);
#endif
    const auto buildBlock = [&](Block&                block,
                                sk_sp<FontCollection> fonts,
                                sk_sp<SkUnicode>      unicode) {
        const auto first = block.first_;
        const auto last =
            hard_lines_ ? ExcludeRichLineSeparator(text, first, block.last_) : block.last_;
        auto effective      = style;
        block.inset_        = hard_lines_ ? ApplyRichLineStyle(effective, block.line_) : 0;
        block.rtl_          = effective.getTextDirection() == TextDirection::kRtl;
        const auto defaults = effective.getTextStyle();
        auto builder = ParagraphBuilder::make(effective, std::move(fonts), std::move(unicode));
        if (!builder) {
            return;
        }
        auto index =
            static_cast<std::size_t>(std::ranges::upper_bound(runEnds, first) - runEnds.begin());
        std::size_t bytes = 0;
        for (auto cursor = first; cursor < last; ++index) {
            const auto end = std::min(last, runEnds[index]);
            if (cursor == end) {
                continue;
            }
            const auto& run = runs[index];
            if (run.image_) {
                block.image_sources_.emplace_back(bytes, index);
                builder->addPlaceholder(
                    {run.image_size_.width(),
                     run.image_size_.height(),
                     PlaceholderAlignment::kAboveBaseline,
                     TextBaseline::kAlphabetic,
                     0});
                bytes += 3;  // UTF-8 width of the builder's U+FFFC placeholder.
            } else {
                builder->pushStyle(MakeRichSpanStyle(run, defaults));
                const auto runFirst = index == 0 ? 0 : runEnds[index - 1];

                /*
                 * Re-encode only the spans intersected by a block boundary.
                 */
                const auto partial = cursor != runFirst || end != runEnds[index];
                const auto slice =
                    partial ? ToUtf8(text.substr(cursor, end - cursor)) : std::string{};
                const std::string_view utf8 = partial ? slice : run.text_;
                builder->addText(utf8.data(), utf8.size());
                bytes += utf8.size();
                builder->pop();
            }
            cursor = end;
        }
        block.paragraph_ = std::make_unique<TextParagraph>(builder->Build());
    };
#if defined(XOS_UI_HAS_ONETBB)
    if (parallel) {
        constexpr auto                         lanes = kRichLayoutWorkers.max_concurrency_;
        std::array<std::vector<Block*>, lanes> jobs;
        std::size_t                            index = 0;
        for (auto& block : blocks_) {
            if (!block.paragraph_) {
                jobs[index++ % lanes].push_back(&block);
            }
        }
        const auto manager = GetSystemFontManager();
        Common::Threading::ParallelForEach(
            jobs,
            [&](const auto& lane) {
                auto fonts = sk_make_sp<FontCollection>();
                fonts->setDefaultFontManager(manager);
                auto resources = std::make_shared<RichLayoutResources>(
                    std::move(fonts), SkUnicodes::ICU::Make());

                /*
                 * A lane owns these mutable caches until all of its paragraphs have been built.
                 */
                for (auto* block : lane) {
                    if (stop.stop_requested()) {
                        return;
                    }
                    buildBlock(*block, resources->first, resources->second);
                    block->resources_ = resources;
                }
            },
            kRichLayoutWorkers);
    } else
#endif
    {
        sk_sp<FontCollection> shortFonts;
        sk_sp<FontCollection> longFonts;
        const auto            unicode = independent ? SkUnicodes::ICU::Make() : GetTextUnicode();
        for (auto& block : blocks_) {
            if (stop.stop_requested()) {
                Reset();
                return;
            }
            if (!block.paragraph_) {
                const bool cacheable = block.last_ - block.first_ <= 2 * kBlockLength;
                if (!independent) {
                    buildBlock(block, GetTextFonts(cacheable), unicode);
                    continue;
                }

                /*
                 * Repeated short paragraphs can share shaping in a worker-local bounded cache.
                 */
                auto& fonts = cacheable ? shortFonts : longFonts;
                if (!fonts) {
                    fonts = sk_make_sp<FontCollection>();
                    fonts->setDefaultFontManager(GetSystemFontManager());
                    fonts->getParagraphCache()->turnOn(cacheable);
                }
                buildBlock(block, fonts, unicode);
            }
        }
    }
    if (std::ranges::any_of(blocks_, [](const Block& block) { return !block.paragraph_; })) {
        Reset();
        return;
    }
    needs_build_ = false;
}

/**
 * @brief Drop blocks affected by a source edit and rebase the preserved suffix.
 * @param first First changed UTF-16 unit.
 * @param oldLast Beginning of the old suffix.
 * @param newLast Beginning of the retained suffix after the edit.
 * @param oldSuffixRun Index of the old trailing range.
 * @param newSuffixRun Index of the new trailing range.
 */
void RichTextLayout::RetainOutsideChange(
    std::size_t first,
    std::size_t oldLast,
    std::size_t newLast,
    std::size_t oldSuffixRun,
    std::size_t newSuffixRun) noexcept {
    std::erase_if(
        blocks_, [&](const Block& block) { return block.last_ > first && block.first_ < oldLast; });
    for (auto& block : blocks_) {
        if (block.last_ <= first) {
            continue;
        }
        block.first_ = newLast + (block.first_ - oldLast);
        block.last_  = newLast + (block.last_ - oldLast);
        for (auto& source : block.image_sources_) {
            source.second = newSuffixRun + (source.second - oldSuffixRun);
        }
    }
    width_.reset();
    needs_build_ = true;
}

/**
 * @brief Release shaping and stale measurement data.
 */
void RichTextLayout::Reset() noexcept {
    blocks_.clear();
    width_.reset();
    size_        = SkSize::Make(0, 0);
    needs_build_ = true;
    hard_lines_  = false;
}

/**
 * @brief Check whether blocks need to be reconciled before measuring them.
 * @return True when the current inputs have not been built.
 */
bool RichTextLayout::NeedsBuild() const noexcept {
    return needs_build_;
}

/**
 * @brief Reuse shaping while accumulating the exact wrapped height of the document.
 * @param width Logical paragraph width.
 * @param stop Optional cancellation for unpublished geometry.
 * @return Measured content extent.
 */
SkSize RichTextLayout::Layout(float width, Common::StopToken stop) {
    if (width_ == width) {
        return size_;
    }
    const auto wrapBlock = [width, hardLines = hard_lines_](Block& block) {
        if (block.width_ != width) {
            block.paragraph_->Layout(std::max(1.f, width - block.inset_));
            block.width_ = width;
            block.image_rects_.clear();
            auto* paragraph        = block.paragraph_->Get();
            block.height_          = paragraph->getHeight() + block.line_.spacing_after_;
            block.longest_line_    = paragraph->getLongestLine() + block.inset_;
            block.trailing_height_ = 0;
            if (!hardLines && paragraph->lineNumber() > 1) {
                LineMetrics trailing;
                if (paragraph->getLineMetricsAt(
                        static_cast<int>(paragraph->lineNumber() - 1), &trailing)) {
                    block.trailing_height_ = static_cast<float>(trailing.fHeight);
                }
            }
        }
    };
#if defined(XOS_UI_HAS_ONETBB)
    std::size_t pending = 0;
    for (const auto& block : blocks_) {
        pending += block.resources_ && block.width_ != width;
    }
    if (pending >= kParallelRichBlocks) {
        std::unordered_map<const RichLayoutResources*, std::size_t> lanes;
        std::vector<std::vector<Block*>>                            jobs;
        for (auto& block : blocks_) {
            if (block.resources_ && block.width_ != width) {
                const auto [lane, fresh] = lanes.try_emplace(block.resources_.get(), jobs.size());
                if (fresh) {
                    jobs.emplace_back();
                }
                jobs[lane->second].push_back(&block);
            }
        }
        Common::Threading::ParallelForEach(
            jobs,
            [&](const auto& lane) {
                /*
                 * Preserved and newly built blocks can interleave. Group by cache ownership.
                 */
                for (auto* block : lane) {
                    if (stop.stop_requested()) {
                        return;
                    }
                    wrapBlock(*block);
                }
            },
            kRichLayoutWorkers);
    }
#endif
    float bottom = 0;
    float widest = 0;
    for (auto& block : blocks_) {
        if (stop.stop_requested()) {
            width_.reset();
            return size_;
        }
        wrapBlock(block);

        /*
         * The next block owns the empty trailing line after the shared hard break.
         */
        const auto height =
            &block == &blocks_.back() ? block.height_ : block.height_ - block.trailing_height_;
        block.top_ = bottom;
        bottom += height;
        block.bottom_ = bottom;
        widest        = std::max(widest, block.longest_line_);
    }
    width_ = width;
    size_  = SkSize::Make(widest, bottom);
    return size_;
}

/**
 * @brief Paint only the blocks intersecting the viewport and resolve their visible image geometry.
 * @param canvas Borrowed viewport with the rich text origin applied.
 * @param runs Source text and image assets.
 * @param selection Document selection to intersect with each visible block.
 * @param color Overlay color.
 */
void RichTextLayout::Paint(
    SkCanvas&                           canvas,
    std::span<const RichTextRun>        runs,
    std::pair<std::size_t, std::size_t> selection,
    SkColor                             color) {
    SkRect clip;
    if (!canvas.getLocalClipBounds(&clip)) {
        return;
    }
    auto    block = std::ranges::upper_bound(blocks_, clip.top(), {}, &Block::bottom_);
    SkPaint highlight;
    highlight.setColor(color);
    for (; block != blocks_.end() && block->top_ < clip.bottom(); ++block) {
        const auto top = block->top_;
        const auto left =
            block->rtl_ ? 0.f : std::min(block->inset_, std::max(0.f, block->width_ - 1.f));
        auto* paragraph = block->paragraph_->Get();
        PaintRichLineMarker(
            canvas,
            block->line_,
            *paragraph,
            SkPoint::Make(left, top),
            block->ordinal_,
            block->rtl_);
        block->paragraph_->Paint(canvas, left, top);
        const auto& sources    = block->image_sources_;
        auto        firstImage = sources.begin();
        auto        lastImage  = sources.end();
        if (sources.size() > 64) {
            const auto range =
                FindVisibleImageRange(*paragraph, clip.top() - top, clip.bottom() - top);
            const auto offsetOf = [](const auto& image) { return image.first; };
            firstImage          = std::ranges::lower_bound(sources, range.start, {}, offsetOf);
            lastImage           = std::lower_bound(
                firstImage, sources.end(), range.end, [](const auto& image, std::size_t end) {
                    return image.first < end;
                });
        }
        if (block->image_rects_.empty()) {
            block->image_rects_.resize(sources.size());
        }
        for (auto image = firstImage; image != lastImage; ++image) {
            const auto& [offset, run] = *image;
            auto& rectangle           = block->image_rects_[image - sources.begin()];
            if (!rectangle) {
                /*
                 * Ask for the actual byte offset so visual bidi order cannot swap the assets.
                 */
                Paragraph::GlyphClusterInfo glyph;
                rectangle = paragraph->getGlyphClusterAt(offset, &glyph) ? glyph.fBounds
                                                                         : SkRect::MakeEmpty();
            }
            const auto box = rectangle->makeOffset(left, top);
            if (SkRect::Intersects(clip, box)) {
                canvas.drawImageRect(
                    runs[run].image_, box, SkSamplingOptions(SkFilterMode::kLinear));
            }
        }
        const auto first = std::max(selection.first, block->first_);
        const auto last  = std::min(selection.second, block->last_);
        if (first < last) {
            const auto [begin, end] = GetVisibleSelectionRange(
                *paragraph,
                first - block->first_,
                last - block->first_,
                clip.top() - top,
                clip.bottom() - top);
            for (const auto& box : paragraph->getRectsForRange(
                     static_cast<unsigned>(begin),
                     static_cast<unsigned>(end),
                     RectHeightStyle::kMax,
                     RectWidthStyle::kTight)) {
                canvas.drawRect(box.rect.makeOffset(left, top), highlight);
            }
        }
    }
}

/**
 * @brief Find the input block by height, then resolve the point inside its shaped text.
 * @param point Position in logical document coordinates.
 * @return Document offset and whether to prefer a later grapheme boundary.
 */
std::pair<std::size_t, bool> RichTextLayout::HitIndex(SkPoint point) const {
    if (blocks_.empty() || point.y() < 0) {
        return {0, false};
    }
    const auto block = std::ranges::upper_bound(blocks_, point.y(), {}, &Block::bottom_);
    if (block == blocks_.end()) {
        return {blocks_.back().last_, true};
    }
    const auto hit = block->paragraph_->Get()->getGlyphPositionAtCoordinate(
        point.x() -
            (block->rtl_ ? 0.f : std::min(block->inset_, std::max(0.f, block->width_ - 1.f))),
        point.y() - block->top_);
    return {
        std::min(block->last_, block->first_ + static_cast<std::size_t>(std::max(0, hit.position))),
        hit.affinity == Affinity::kUpstream};
}

/**
 * @brief Return a glyph index only if the pointer intersects its laid-out cluster.
 * @param point Position in logical document coordinates.
 * @return UTF-16 start offset, or empty outside the text.
 */
std::optional<std::size_t> RichTextLayout::HitGlyph(SkPoint point) const noexcept {
    if (!width_ || point.y() < 0) {
        return {};
    }
    const auto block = std::ranges::upper_bound(blocks_, point.y(), {}, &Block::bottom_);
    if (block == blocks_.end() || !block->paragraph_) {
        return {};
    }
    const auto left = block->rtl_ ? 0.f : std::min(block->inset_, std::max(0.f, block->width_ - 1));
    const auto x    = point.x() - left;
    const auto y    = point.y() - block->top_;
    Paragraph::GlyphInfo glyph;
    if (block->paragraph_->Get()->getClosestUTF16GlyphInfoAt(x, y, &glyph) &&
        glyph.fGraphemeLayoutBounds.contains(x, y)) {
        return block->first_ + glyph.fGraphemeClusterTextRange.start;
    }
    return {};
}

}
