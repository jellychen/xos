/**
 * @file label.cc
 * @brief Implements Skia text glyph painting and Yoga text measurement.
 */

#include "label.h"

#include "../../attr/attributes.h"
#include "../../../backend/external-link.h"
#include "../../../renderer/text/text-layout.h"

#include "common/strings/ascii.h"
#include "common/strings/utf8.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkPaint.h"
#include "include/core/SkString.h"
#include "include/core/SkTypeface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>
#include <typeinfo>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kTextAttribute[]              = "text";
constexpr char kWrapAttribute[]              = "wrap";
constexpr char kTextOverflowAttribute[]      = "text-overflow";
constexpr char kTextColorAttribute[]         = "text-color";
constexpr char kDisabledTextColorAttribute[] = "disabled-text-color";
constexpr char kFontSizeAttribute[]          = "font-size";
constexpr char kTextAlignAttribute[]         = "text-align";
constexpr char kModeAttribute[]              = "mode";
constexpr char kLinkTargetAttribute[]        = "link-target";
constexpr char kLinkColorAttribute[]         = "link-color";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kClip[]         = "clip";
constexpr char kEllipsis[]     = "ellipsis";
constexpr char kFilename[]     = "filename";
constexpr char kLeftText[]     = "left";
constexpr char kCenter[]       = "center";
constexpr char kRightText[]    = "right";
constexpr char kAuto[]         = "auto";
constexpr char kEllipsisText[] = "\u2026";
constexpr char kTextMode[]     = "text";
constexpr char kUrlMode[]      = "url";
constexpr char kEmailMode[]    = "email";

/**
 * @brief Link event names and URI syntax shared by the activation paths.
 */
constexpr char             kLinkActivated[]    = "link-activated";
constexpr char             kLinkOpenFailed[]   = "link-open-failed";
constexpr std::string_view kHttp               = "http://";
constexpr std::string_view kHttps              = "https://";
constexpr std::string_view kMailto             = "mailto:";
constexpr char             kAuthorityEnd[]     = "/?#";
constexpr char             kHostBrackets[]     = "[]";
constexpr char             kAdjacentDots[]     = "..";
constexpr char             kEmailAtomSymbols[] = "!#$%&'*+-/=?^_`{|}~.";
constexpr char kAlphanumeric[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
constexpr char kDomainCharacters[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-.";
constexpr char kHexDigits[] = "0123456789ABCDEF";

/**
 * @brief Large shaping width used for a single unwrapped line.
 */
constexpr float kNaturalTextWidth = 1048576.f;

/**
 * @brief Check the host and optional port before advertising a browser link.
 * @param authority Authority substring without the path, query or fragment.
 * @param explicitScheme True if the text explicitly names the HTTP or HTTPS scheme.
 * @return True for a usable web authority.
 */
bool IsWebAuthority(std::string_view authority, bool explicitScheme) {
    if (authority.empty() || authority.find('@') != std::string_view::npos) {
        return false;
    }
    const bool ipv6  = authority.front() == '[';
    const auto close = ipv6 ? authority.find(']') : std::string_view::npos;
    if (ipv6 && (close == std::string_view::npos || close == 1)) {
        return false;
    }
    const auto separator = ipv6 ? close + 1 : authority.find(':');
    const auto host      = authority.substr(0, separator);
    if (host.empty() || (!ipv6 && host.find_first_of(kHostBrackets) != std::string_view::npos) ||
        (!explicitScheme && !ipv6 &&
         (host.find('.') == std::string_view::npos || host.front() == '.' || host.back() == '.'))) {
        return false;
    }
    if (host.size() == authority.size()) {
        return true;
    }
    auto port = authority.substr(host.size());
    if (!port.starts_with(':')) {
        return false;
    }
    port.remove_prefix(1);
    unsigned   number = 0;
    const auto end    = port.data() + port.size();
    const auto result = std::from_chars(port.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end && number <= 65535;
}

/**
 * @brief Normalize a browser address while restricting the system handler to web schemes.
 * @param value Unpadded and validated UTF-8 target.
 * @return Browser URI or an empty string if no web destination is present.
 */
std::string MakeWebLink(std::string_view value) {
    const auto startsWith = [value](std::string_view prefix) {
        return Common::EqualsIgnoreAsciiCase(value.substr(0, prefix.size()), prefix);
    };
    const auto scheme         = startsWith(kHttp) ? kHttp : kHttps;
    const bool explicitScheme = startsWith(scheme);
    if (explicitScheme) {
        value.remove_prefix(scheme.size());
    }
    const auto authority = value.substr(0, value.find_first_of(kAuthorityEnd));
    if (!IsWebAuthority(authority, explicitScheme)) {
        return {};
    }
    return std::string(scheme).append(value);
}

/**
 * @brief Encode one email address as the recipient of a compose-only mailto URI.
 * @param value Unpadded mailbox address with an optional mailto scheme.
 * @return An escaped URI or an empty string when the address is invalid.
 */
std::string MakeEmailLink(std::string_view value) {
    if (Common::EqualsIgnoreAsciiCase(value.substr(0, kMailto.size()), kMailto)) {
        value.remove_prefix(kMailto.size());
    }
    const auto at = value.find('@');
    if (at == std::string_view::npos || at == 0 || at + 1 == value.size()) {
        return {};
    }
    const auto local  = value.substr(0, at);
    const auto domain = value.substr(at + 1);
    if (local.front() == '.' || local.back() == '.' ||
        local.find(kAdjacentDots) != std::string_view::npos || domain.front() == '.' ||
        domain.back() == '.' || domain.find(kAdjacentDots) != std::string_view::npos ||
        domain.find_first_not_of(kDomainCharacters) != std::string_view::npos) {
        return {};
    }

    std::string uri(kMailto);
    for (const auto byte : local) {
        if (std::string_view(kAlphanumeric).find(byte) != std::string_view::npos || byte == '.' ||
            byte == '-' || byte == '_' || byte == '~' || byte == '+') {
            uri += byte;
        } else if (std::string_view(kEmailAtomSymbols).find(byte) != std::string_view::npos) {
            const auto encoded = static_cast<unsigned char>(byte);
            uri += '%';
            uri += kHexDigits[encoded >> 4];
            uri += kHexDigits[encoded & 0x0f];
        } else {
            return {};
        }
    }
    return uri.append(value.substr(at));
}

}

/**
 * @brief Stores authored and resolved destinations only for labels with link configuration.
 */
struct Label::Link {
    /**
     * @brief Explicit destination, or empty to use the full caption.
     */
    std::string target_;

    /**
     * @brief URI validated for the selected system handler.
     */
    std::string uri_;
};

/**
 * @brief Initialize the text and native desktop font.
 * @param text Initial UTF-8 label.
 */
Label::Label(std::string_view text) : text_(text) {
    font_.setSize(13);
}

/**
 * @brief Release the cached paragraph and text style.
 */
Label::~Label() = default;

/**
 * @brief Apply a label-specific property or delegate to the base view.
 * @param name Property identifier.
 * @param value UTF-8 value to parse.
 * @return True if the property was accepted.
 */
bool Label::SetAttribute(std::string_view name, std::string_view value) {
    bool changed = false;
    if (const auto applied = Detail::SetTextAppearance(appearance_, name, value, &changed)) {
        if (changed) {
            InvalidateTextLayout();
        }
        return *applied;
    }
    if (name == kTextAttribute) {
        SetText(value);
        return true;
    }
    if (name == kModeAttribute) {
        if (value == kTextMode) {
            SetMode(Mode::TEXT);
        } else if (value == kUrlMode) {
            SetMode(Mode::URL);
        } else if (value == kEmailMode) {
            SetMode(Mode::EMAIL);
        } else {
            return false;
        }
        return true;
    }
    if (name == kLinkTargetAttribute) {
        SetLinkTarget(value);
        return true;
    }
    if (name == kLinkColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            if (link_color_ == *color) {
                return true;
            }
            link_color_ = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == kWrapAttribute) {
        const auto wrap = Detail::ParseBoolean(value);
        if (!wrap) {
            return false;
        }
        if (wrap_ != *wrap) {
            wrap_ = *wrap;
            InvalidateTextLayout();
        }
        return true;
    }
    if (name == kTextOverflowAttribute) {
        if (value == kClip) {
            SetTextOverflow(TextOverflow::CLIP);
        } else if (value == kEllipsis) {
            SetTextOverflow(TextOverflow::ELLIPSIS);
        } else if (value == kFilename) {
            SetTextOverflow(TextOverflow::FILENAME);
        } else {
            return false;
        }
        return true;
    }
    if (name == kTextColorAttribute || name == kDisabledTextColorAttribute) {
        if (auto color = Detail::ParseColor(value)) {
            if (name == kTextColorAttribute) {
                SetTextColor(*color);
            } else {
                SetDisabledInk(*color);
            }
            return true;
        }
        return false;
    }
    if (name == kFontSizeAttribute) {
        const auto size = Detail::ParseNumber(value);
        return size && SetFontSize(*size);
    }
    if (name == "text-vertical-align") {
        if (value != "ink-center" && value != "center") {
            return false;
        }
        ink_center_ = value == "ink-center";
        Invalidate();
        return true;
    }
    if (name == kTextAlignAttribute) {
        const auto previous = alignment_;
        if (value == kLeftText) {
            alignment_ = Alignment::LEFT;
        } else if (value == kCenter) {
            alignment_ = Alignment::CENTER;
        } else if (value == kRightText) {
            alignment_ = Alignment::RIGHT;
        } else if (value == kAuto) {
            alignment_ = Alignment::AUTOMATIC;
        } else {
            return false;
        }
        if (previous == alignment_) {
            return true;
        }
        paragraph_.reset();
        Invalidate();
        return true;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Discard stale text metrics before the next layout pass.
 */
void Label::InvalidateTextLayout() noexcept {
    paragraph_.reset();

    /*
     * Fixed labels still shape and paint new text. Preserve normal layout hooks for subclasses
     * and let Yoga invalidate its measurement cache on any subsequent size/style change.
     */
    if (typeid(*this) == typeid(Label) && HasFixedLayoutSize()) {
        const auto bounds = GetBounds();
        InvalidatePaint(SkRect::MakeWH(bounds.width(), bounds.height()));
    } else {
        InvalidateMeasurement();
    }
}

/**
 * @brief Store updated text and refresh its intrinsic size when needed.
 * @param text UTF-8 text to copy.
 */
void Label::SetText(std::string_view text) {
    if (text_ != text) {
        text_ = text;
        InvalidateTextLayout();
        if (mode_ != Mode::TEXT && (!link_ || link_->target_.empty())) {
            UpdateLink();
        }
        InvalidateAccessibilityTree();
    }
}

/**
 * @brief Return the current text for display or accessibility consumers.
 * @return Borrowed UTF-8 run.
 */
std::string_view Label::GetText() const noexcept {
    return text_;
}

/**
 * @brief Paint and measure with the supplied font.
 * @param font New Skia font.
 */
void Label::SetFont(const SkFont& font) {
    if (font_ == font) {
        return;
    }
    font_ = font;
    InvalidateTextLayout();
}

/**
 * @brief Update the font's size and invalidate shaped text only when it changes.
 * @param size Positive finite size in logical pixels.
 * @return True when the size was accepted.
 */
bool Label::SetFontSize(float size) {
    if (!std::isfinite(size) || size <= 0) {
        return false;
    }
    if (size != font_.getSize()) {
        auto font = font_;
        font.setSize(size);
        SetFont(font);
    }
    return true;
}

/**
 * @brief Read the font size used by text layout.
 * @return Logical pixels before device scaling.
 */
float Label::GetFontSize() const noexcept {
    return font_.getSize();
}

/**
 * @brief Request a repaint in the new text color.
 * @param color New glyph color.
 */
void Label::SetTextColor(SkColor color) noexcept {
    const bool changed = text_color_ != color || (!explicit_ink_ && IsContentOnly());
    explicit_ink_      = true;
    if (changed) {
        text_color_ = color;
        paragraph_.reset();
        Invalidate();
    }
}

/**
 * @brief Read the text color.
 * @return The current text color.
 */
SkColor Label::GetTextColor() const noexcept {
    if (explicit_ink_ || !IsContentOnly()) {
        return text_color_;
    }
    return GetWindowAppearance().dark_ ? 0xfff3f3f5 : 0xff1d1d21;
}

/**
 * @brief Rebuild the single-line display policy on the next paint.
 * @param enabled True to indicate truncated content with an ellipsis.
 */
void Label::SetTextEllipsis(bool enabled) noexcept {
    SetTextOverflow(enabled ? TextOverflow::ELLIPSIS : TextOverflow::CLIP);
}

/**
 * @brief Set the single-line overflow policy without changing the stored or accessible text.
 * @param overflow Overflow for text overflow.
 */
void Label::SetTextOverflow(TextOverflow overflow) noexcept {
    if (overflow_ == overflow || overflow > TextOverflow::FILENAME) {
        return;
    }
    overflow_ = overflow;
    paragraph_.reset();
    Invalidate();
}

/**
 * @brief Change the system handler and rebuild the effective link.
 * @param mode New interaction mode.
 */
void Label::SetMode(Mode mode) {
    if (mode_ != mode) {
        mode_ = mode;
        UpdateLink();
    }
}

/**
 * @brief Read the label's configured interaction mode.
 * @return Current interaction mode.
 */
Label::Mode Label::GetMode() const noexcept {
    return mode_;
}

/**
 * @brief Replace the optional explicit target and update the link affordance.
 * @param target Raw browser address or email address, possibly empty.
 */
void Label::SetLinkTarget(std::string_view target) {
    if (target == (link_ ? std::string_view(link_->target_) : std::string_view{})) {
        return;
    }
    if (!link_) {
        link_ = std::make_unique<Link>();
    }
    link_->target_ = target;
    UpdateLink();
}

/**
 * @brief Read the destination prepared for the operating system.
 * @return Borrowed URI, empty without a valid active destination.
 */
std::string_view Label::GetLinkTarget() const noexcept {
    return link_ ? std::string_view(link_->uri_) : std::string_view{};
}

/**
 * @brief Validate the effective address and refresh the label's semantic role.
 */
void Label::UpdateLink() {
    std::string uri;
    if (mode_ != Mode::TEXT) {
        const auto& target = link_ && !link_->target_.empty() ? link_->target_ : text_;
        const auto  value  = Common::TrimAsciiWhitespace(target);
        if (value.find(' ') == std::string_view::npos &&
            value.find('\\') == std::string_view::npos &&
            std::ranges::none_of(value, Common::IsAsciiControl) && Common::IsValidUtf8(value)) {
            uri = mode_ == Mode::URL ? MakeWebLink(value) : MakeEmailLink(value);
        }
    }
    if (GetLinkTarget() == uri) {
        return;
    }
    if (!link_) {
        link_ = std::make_unique<Link>();
    }
    link_->uri_   = std::move(uri);
    link_pressed_ = false;
    paragraph_.reset();
    Invalidate();
    InvalidateAccessibilityTree();
}

/**
 * @brief Route activation to the DOM event path before opening the system handler.
 * @return True when the operating system accepted the request.
 */
bool Label::OpenLink() {
    const auto target = GetLinkTarget();
    if (!IsEnabled() || target.empty()) {
        return false;
    }
    const auto        keepAlive = weak_from_this().lock();
    const std::string uri(target);
    if (!EmitEvent(kLinkActivated, uri) || !IsEnabled() || GetLinkTarget() != uri) {
        return false;
    }
    if (!Detail::OpenExternalLink(uri)) {
        static_cast<void>(EmitEvent(kLinkOpenFailed, uri));
        return false;
    }
    return true;
}

/**
 * @brief Track primary press ownership and activate only on an inside release.
 * @param event Label-local pointer event.
 * @return True when the link handles the gesture.
 */
bool Label::OnPointer(const PointerEvent& event) {
    switch (event.type_) {
    case PointerEvent::Type::DOWN:
        link_pressed_ = IsEnabled() && !GetLinkTarget().empty();
        return link_pressed_;
    case PointerEvent::Type::UP: {
        const auto pressed = std::exchange(link_pressed_, false);
        if (pressed && ContainsLocalPoint(SkPoint::Make(event.x_, event.y_))) {
            static_cast<void>(OpenLink());
        }
        return pressed;
    }
    case PointerEvent::Type::CANCEL:       return std::exchange(link_pressed_, false);
    case PointerEvent::Type::MOVE:         return link_pressed_;
    case PointerEvent::Type::CONTEXT_MENU:
    case PointerEvent::Type::SCROLL:       return false;
    }
    return false;
}

/**
 * @brief Accept standard keyboard and accessibility activation commands.
 * @param event Portable text input event.
 * @return True for an activation command on an enabled link.
 */
bool Label::OnTextInput(const TextInputEvent& event) {
    if (!IsEnabled() || GetLinkTarget().empty() || event.type_ != TextInputEvent::Type::COMMAND ||
        (event.command_ != TextCommand::ENTER && event.command_ != TextCommand::ACTIVATE)) {
        return false;
    }
    static_cast<void>(OpenLink());
    return true;
}

/**
 * @brief Include labels with a valid destination in default focus traversal.
 * @return True for a link or an explicitly focusable label.
 */
bool Label::AcceptsFocus() const noexcept {
    return !GetLinkTarget().empty() || Element::AcceptsFocus();
}

/**
 * @brief Schedule a repaint of the focus outline on focus and blur.
 * @param focused Whether the label now owns focus.
 */
void Label::OnFocusChanged(bool focused) {
    Element::OnFocusChanged(focused);
    if (!GetLinkTarget().empty()) {
        Invalidate();
    }
}

/**
 * @brief Report link pointer affordance without overriding an authored cursor.
 * @return The pointing hand for enabled links, or the inherited cursor.
 */
CursorKind Label::GetDefaultCursorKind() const noexcept {
    return IsEnabled() && !GetLinkTarget().empty() ? CursorKind::POINTER : CursorKind::AUTO;
}

/**
 * @brief Measure the full glyph advance and line height.
 * @return Logical intrinsic size.
 */
SkSize Label::MeasureContent() const {
    if (paragraph_ && paragraph_direction_ == GetWritingDirection() && natural_size_.width() >= 0) {
        return natural_size_;
    }
    EnsureParagraph(kNaturalTextWidth);
    if (!paragraph_) {
        return SkSize::Make(0, font_.getSize());
    }
    natural_size_ = SkSize::Make(paragraph_->getLongestLine(), paragraph_->getHeight());
    return natural_size_;
}

/**
 * @brief Measure wrapped text within the width offered by its Yoga parent.
 * @param width Optional line width in logical pixels.
 * @return Intrinsic width and height at the selected constraint.
 */
SkSize Label::MeasureContentForWidth(std::optional<float> width) const {
    if (!wrap_ || !width) {
        const auto natural = MeasureContent();

        /*
         * SkParagraph can reduce a fractional line constraint to a whole logical pixel.
         */
        return SkSize::Make(std::ceil(natural.width()), natural.height());
    }
    EnsureParagraph(std::max(1.f, *width));
    if (!paragraph_) {
        return SkSize::Make(0, font_.getSize());
    }
    return SkSize::Make(std::ceil(paragraph_->getLongestLine()), paragraph_->getHeight());
}

/**
 * @brief Draw the default leading-aligned label.
 * @param canvas Borrowed local canvas.
 * @param bounds Element-local bounds.
 */
void Label::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const auto content = GetLayoutContentBounds();
    if (content == bounds) {
        DrawText(canvas, content, false);
    } else if (!content.isEmpty()) {
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipRect(content);
        DrawText(canvas, content, false);
    }
    if (GetState() == ElementState::FOCUS && !GetLinkTarget().empty() && bounds.width() > 2 &&
        bounds.height() > 2) {
        SkPaint focus;
        focus.setAntiAlias(true);
        focus.setColor(link_color_);
        focus.setStyle(SkPaint::kStroke_Style);
        focus.setStrokeWidth(1);
        canvas.drawRoundRect(bounds.makeInset(0.5f, 0.5f), 3, 3, focus);
    }
}

/**
 * @brief Draw text using a baseline aligned by the font ascent and descent.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Logical content rectangle.
 * @param centerHorizontally True to center the text advance.
 */
void Label::DrawText(SkCanvas& canvas, const SkRect& bounds, bool centerHorizontally) const {
    if (bounds.isEmpty()) {
        return;
    }
    EnsureParagraph(
        wrap_ || overflow_ != TextOverflow::CLIP ? std::max(1.f, bounds.width())
                                                 : kNaturalTextWidth);
    if (!paragraph_) {
        return;
    }
    const auto width = paragraph_->getLongestLine();
    auto       x     = bounds.left();
    if (alignment_ == Alignment::RIGHT ||
        (alignment_ == Alignment::AUTOMATIC && !wrap_ && !centerHorizontally &&
         paragraph_direction_ == YGDirectionRTL)) {
        x = bounds.right() - width;
    } else if (
        alignment_ == Alignment::CENTER ||
        (alignment_ == Alignment::AUTOMATIC && centerHorizontally)) {
        x = bounds.centerX() - width / 2;
    }
    auto midpoint = paragraph_->getHeight() * .5f;
    if (ink_center_ && !wrap_) {
        /*
         * Resolve the actual shaped glyphs, including fallback fonts, once per layout.
         */
        if (!ink_midpoint_) {
            SkRect ink = SkRect::MakeEmpty();

            /*
             * Units such as px and Latin descenders must not move neighboring baselines.
             */
            const char lead      = text_.empty() ? 0 : text_.front();
            const bool capHeight = (lead >= 'A' && lead <= 'Z') || (lead >= '0' && lead <= '9');
            paragraph_->extendedVisit([&](int, const auto* run) {
                if (!run || !run->count || ink_midpoint_) {
                    return;
                }
                if (capHeight) {
                    SkFontMetrics metrics;
                    run->font.getMetrics(&metrics);
                    if (metrics.fCapHeight > 0) {
                        ink_midpoint_ =
                            run->origin.y() + run->positions[0].y() - metrics.fCapHeight * .5f;
                        return;
                    }
                }
                for (int i = 0; i < run->count; ++i) {
                    ink.join(run->bounds[i].makeOffset(0, run->origin.y() + run->positions[i].y()));
                }
            });
            if (!ink_midpoint_) {
                ink_midpoint_ = ink.isEmpty() ? midpoint : ink.centerY();
            }
        }
        midpoint = *ink_midpoint_;
    }
    paragraph_->paint(&canvas, x, std::max(bounds.top(), bounds.centerY() - midpoint));
}

/**
 * @brief Reuse shaped text across width changes and rebuild it on content or style edits.
 * @param width Logical line width.
 */
void Label::EnsureParagraph(float width) const {
    const auto direction = GetWritingDirection();
    const bool isLink    = !GetLinkTarget().empty();
    const auto ink       = GetTextColor();
    const auto color =
        IsEnabled()
            ? (isLink ? link_color_ : ink)
            : DisabledInk(IsContentOnly() ? SkColorSetA(ink, SkColorGetA(ink) * 115 / 255) : ink);

    /*
     * Fractional bounds of a centered caption can round down by a pixel in SkParagraph.
     * Reuse a fitting natural line across width and color changes instead of ellipsizing it.
     */
    if (!wrap_ && paragraph_ && paragraph_direction_ == direction && natural_size_.width() >= 0 &&
        natural_size_.width() <= width + .001f) {
        width = kNaturalTextWidth;
    }
    if (paragraph_direction_ != direction || paragraph_color_ != color) {
        paragraph_.reset();
        paragraph_direction_ = direction;
        paragraph_color_     = color;
    }
    if (paragraph_) {
        if (paragraph_width_ != width) {
            paragraph_->layout(width);
            ink_midpoint_.reset();
            paragraph_width_ = width;
        }
        return;
    }
    natural_size_ = SkSize::Make(-1, 0);
    if (text_.empty()) {
        return;
    }
    skia::textlayout::TextStyle textStyle;
    textStyle.setFontSize(font_.getSize());
    textStyle.setColor(color);
    if (isLink) {
        textStyle.setDecoration(skia::textlayout::TextDecoration::kUnderline);
    }
    if (auto face = font_.refTypeface()) {
        textStyle.setTypeface(face);
    }
    Detail::ApplyTextAppearance(textStyle, appearance_.get());
    skia::textlayout::ParagraphStyle style;
    style.setTextStyle(textStyle);
    const bool rtl = direction == YGDirectionRTL;
    style.setTextDirection(
        rtl ? skia::textlayout::TextDirection::kRtl : skia::textlayout::TextDirection::kLtr);
    style.setTextAlign(
        rtl && wrap_ && alignment_ == Alignment::AUTOMATIC ? skia::textlayout::TextAlign::kRight
                                                           : skia::textlayout::TextAlign::kLeft);
    if (!wrap_) {
        style.setMaxLines(1);
        if (overflow_ != TextOverflow::CLIP) {
            SkString marker(kEllipsisText);
            if (overflow_ == TextOverflow::FILENAME) {
                /*
                 * Let SkParagraph choose the truncation point at a shaped cluster boundary.
                 */
                const std::string_view name = text_;
                const auto             dot  = name.rfind('.');
                if (dot != name.npos && dot > 0 && name.size() - dot <= 9 &&
                    Common::IsAsciiAlnum(name.substr(dot + 1))) {
                    marker.append(" ");  // Separate the ellipsis from the extension's dot.
                    marker.append(name.data() + dot, name.size() - dot);
                }
            }
            style.setEllipsis(marker);
        }
    }
    auto builder = skia::textlayout::ParagraphBuilder::make(
        style, Detail::GetTextFonts(), Detail::GetTextUnicode());
    if (builder) {
        builder->addText(text_.data(), text_.size());
        paragraph_ = builder->Build();
        ink_midpoint_.reset();
        paragraph_->layout(width);
        paragraph_width_ = width;
    }
}

/**
 * @brief Identify Label to native accessibility clients.
 * @return The semantic role for this control.
 */
AccessibilityRole Label::GetAccessibilityRole() const noexcept {
    return GetLinkTarget().empty() ? AccessibilityRole::LABEL : AccessibilityRole::LINK;
}

/**
 * @brief Describe the control using its current displayed text or state.
 * @param node Snapshot receiving the exposed values.
 */
void Label::DescribeAccessibility(AccessibilityNode& node) const {
    node.value_ = std::string(GetText());
    if (!GetLinkTarget().empty() && node.name_.empty()) {
        node.name_ = GetText().empty() ? GetLinkTarget() : GetText();
    }
}

}
