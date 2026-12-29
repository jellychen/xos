/**
 * @file markdown-view.cc
 * @brief Installs Markdown content and applies the UI framework's theme properties.
 */

#include "markdown-view.h"

#include "../../../assets/assets.h"

#include "markdown-parser.h"
#include "markdown-preview-job.h"
#include "rich-text-layout-request.h"
#include "../../attr/attributes.h"
#include "common/functional/scope-exit.h"

#include "include/core/SkString.h"

#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kMarkdownAttribute[]               = "markdown";
constexpr char kTextAttribute[]                   = "text";
constexpr char kSrcAttribute[]                    = "src";
constexpr char kMarkdownLinkColorAttribute[]      = "markdown-link-color";
constexpr char kMarkdownCodeColorAttribute[]      = "markdown-code-color";
constexpr char kMarkdownCodeBackgroundAttribute[] = "markdown-code-background";
constexpr char kMarkdownMarkerColorAttribute[]    = "markdown-marker-color";
constexpr char kMarkdownRuleColorAttribute[]      = "markdown-rule-color";
constexpr char kMarkdownParagraphGapAttribute[]   = "markdown-paragraph-gap";
constexpr char kMarkdownCodeFontAttribute[]       = "markdown-code-font";

/**
 * @brief Overlay package typography onto the view's inherited paragraph style.
 * @param request Snapshot with inherited style and direction.
 * @param style Body roles selected for this snapshot.
 * @return Independent layout request for the corresponding preview generation.
 */
Detail::RichTextLayoutRequest ApplyBodyStyle(
    Detail::RichTextLayoutRequest request,
    const MarkdownStyle&          style) {
    auto body = request.style_.getTextStyle();
    if (style.body_color_) {
        body.setColor(*style.body_color_);
    }
    if (style.body_size_) {
        body.setFontSize(*style.body_size_);
    }
    if (!style.body_font_.empty()) {
        body.setTypeface(nullptr);
        body.setFontFamilies({SkString(style.body_font_.c_str())});
    }
    request.style_.setTextStyle(body);
    return request;
}

}

/**
 * @brief Apply source and semantic content colors through the declarative property interface.
 * @param name XML attribute identifier.
 * @param value Source, path or appearance value.
 * @return True when the value was recognized and valid.
 */
bool MarkdownView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kMarkdownAttribute || name == kTextAttribute) {
        return SetMarkdown(value);
    }
    if (name == kSrcAttribute) {
        return LoadFile(
            std::filesystem::path(
                std::u8string_view(reinterpret_cast<const char8_t*>(value.data()), value.size())));
    }
    constexpr std::pair<std::string_view, SkColor MarkdownStyle::*> colors[]{
        {     kMarkdownLinkColorAttribute,      &MarkdownStyle::link_color_},
        {     kMarkdownCodeColorAttribute,      &MarkdownStyle::code_color_},
        {kMarkdownCodeBackgroundAttribute, &MarkdownStyle::code_background_},
        {   kMarkdownMarkerColorAttribute,    &MarkdownStyle::marker_color_},
        {     kMarkdownRuleColorAttribute,      &MarkdownStyle::rule_color_},
    };
    for (const auto& [property, field] : colors) {
        if (name == property) {
            auto       style = style_;
            const auto color = Detail::ParseColor(value);
            if (!color) {
                return false;
            }
            if (style.*field == *color) {
                return true;
            }
            style.*field = *color;
            return SetMarkdownStyle(std::move(style));
        }
    }
    if (name == kMarkdownParagraphGapAttribute) {
        const auto gap = Detail::ParseNumber(value);
        if (!gap) {
            return false;
        }
        auto style           = style_;
        style.paragraph_gap_ = *gap;
        return SetMarkdownStyle(std::move(style));
    }
    if (name == kMarkdownCodeFontAttribute) {
        auto style       = style_;
        style.code_font_ = value;
        return SetMarkdownStyle(std::move(style));
    }
    return RichText::SetAttribute(name, value);
}

/**
 * @brief Publish a fully translated document when its source changes.
 * @param markdown UTF-8 source borrowed for this call.
 * @return True on success.
 */
bool MarkdownView::SetMarkdown(std::string_view markdown) {
    return (asset_directory_.empty() && IsPreviewCurrent(markdown, style_)) ||
           Update(std::string(markdown), style_, images_);
}

/**
 * @brief Retrieve the source used to generate the current display.
 * @return Borrowed UTF-8 Markdown.
 */
std::string_view MarkdownView::GetMarkdown() const noexcept {
    return markdown_;
}

/**
 * @brief Open a local UTF-8 Markdown document.
 * @param path Local filesystem path.
 * @return True when read and published.
 */
bool MarkdownView::LoadFile(const std::filesystem::path& path) {
    auto       source    = Detail::ReadMarkdownFile(path);
    const auto directory = Assets::IsAsset(path) ? Assets::Parent(path) : std::filesystem::path{};
    return source && Update(std::move(*source), style_, images_, directory);
}

/**
 * @brief Reapply the Markdown-specific roles to existing source.
 * @param style Desired appearance snapshot.
 * @return True when installed.
 */
bool MarkdownView::SetMarkdownStyle(MarkdownStyle style) {
    if (!std::isfinite(style.paragraph_gap_) || style.paragraph_gap_ < 0 ||
        style.paragraph_gap_ > 128 || style.code_font_.empty() ||
        (style.body_size_ && (!std::isfinite(*style.body_size_) || *style.body_size_ <= 0 ||
                              *style.body_size_ > 512))) {
        return false;
    }
    if (rendered_style_ == style || (markdown_.empty() && !updating_)) {
        rendered_style_ = style;
        style_          = std::move(style);
        return true;
    }
    return Update(markdown_, std::move(style), images_, asset_directory_);
}

/**
 * @brief Keep the current document's typography until the next preview is ready.
 * @return Layout request for the published document.
 */
Detail::RichTextLayoutRequest MarkdownView::GetLayoutRequest() const {
    return ApplyBodyStyle(RichText::GetLayoutRequest(), rendered_style_);
}

/**
 * @brief Build a matching worker request for the selected variant.
 * @return Layout request with the pending theme's body roles.
 */
Detail::RichTextLayoutRequest MarkdownView::GetPreviewLayoutRequest() const {
    return ApplyBodyStyle(RichText::GetLayoutRequest(), style_);
}

/**
 * @brief Offer the next wrap width directly from Yoga layout on the UI thread.
 */
void MarkdownView::OnLayout() {
    RichText::OnLayout();
    if (const auto job = preview_job_.lock()) {
        if (const auto width = GetLayoutContentBounds().width(); width > 0) {
            job->wrap_width_.store(width, std::memory_order_relaxed);
        }
    }
}

/**
 * @brief Compare the desired source and appearance to what is visible.
 * @param source Candidate source snapshot.
 * @param style Candidate appearance snapshot.
 * @return True when the displayed preview already matches both.
 */
bool MarkdownView::IsPreviewCurrent(std::string_view source, const MarkdownStyle& style) const {
    return markdown_ == source && rendered_style_ == style;
}

/**
 * @brief Rebuild any inline attachments using a new resolver.
 * @param resolver New application-provided lookup.
 * @return True when applied.
 */
bool MarkdownView::SetImageResolver(MarkdownImageResolver resolver) {
    return Update(markdown_, style_, std::move(resolver), asset_directory_);
}

/**
 * @brief Install source and display as a single UI-thread operation.
 * @param source Owned source.
 * @param style Owned Markdown presentation settings.
 * @param images Image resolver for this document.
 * @param directory Base for document-relative images.
 * @param prepared Parsed native runs from an immutable worker snapshot, when available.
 * @param layout Matching worker shaping for the live view's current style.
 * @return True if native rich display accepted the parsed document.
 */
bool MarkdownView::Update(
    std::string                             source,
    MarkdownStyle                           style,
    MarkdownImageResolver                   images,
    std::filesystem::path                   directory,
    std::optional<std::vector<RichTextRun>> prepared,
    std::unique_ptr<Detail::RichTextLayout> layout) {
    if (updating_) {
        return false;
    }
    const auto keepAlive = weak_from_this().lock();
    updating_            = true;
    const XOS::Common::ScopeExit finish([&]() noexcept { updating_ = false; });
    auto                         runs = prepared && !images ? std::move(prepared)
                                                            : Detail::ParseMarkdown(source, style, images, {}, directory);
    if (!runs) {
        return false;
    }
    const bool sameSource     = source == markdown_;
    const auto previousLayout = GetLayoutRequest();
    auto       previousStyle  = std::exchange(rendered_style_, style);
    if ((!layout || layout->NeedsBuild() || images) && previousLayout != GetLayoutRequest()) {
        ResetLayout();
    }
    auto previous = std::exchange(markdown_, std::move(source));
    if (!InstallRuns(std::move(*runs), images ? nullptr : std::move(layout), sameSource)) {
        markdown_       = std::move(previous);
        rendered_style_ = std::move(previousStyle);
        return false;
    }
    style_           = std::move(style);
    images_          = std::move(images);
    asset_directory_ = std::move(directory);
    return true;
}

}
