/**
 * @file rich-text-xml.cc
 * @brief Validates and decodes the inline nodes of a RichText XML element.
 */

#include "rich-text-xml.h"

#include "../assets/assets.h"
#include "../view/controller/ext/rich-strings.h"

#include "../view/attr/attributes.h"
#include "../renderer/image-asset.h"
#include "../view/controller/ext/rich-text.h"
#include "xml/xml-element.h"

#include <utility>
#include <vector>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Apply one UTF-8 span attribute using the same value rules as views.
 * @param run Span being populated.
 * @param name RichText Run property.
 * @param value Resolved property value.
 * @return True for a recognized valid property.
 */
bool ReadRunAttribute(RichTextRun& run, std::string_view name, const std::string& value) {
    if (name == RichStrings::kText) {
        run.text_ = value;
    } else if (name == RichStrings::kLink) {
        run.link_ = value;
    } else if (name == RichStrings::kBackground) {
        run.highlight_ = ParseColor(value);
        return run.highlight_.has_value();
    } else if (name == RichStrings::kFontFamily) {
        run.font_family_ = value;
    } else if (name == RichStrings::kFontSize) {
        run.font_size_ = ParseNumber(value);
        return run.font_size_ && *run.font_size_ > 0;
    } else if (name == RichStrings::kColor) {
        run.color_ = ParseColor(value);
        return run.color_.has_value();
    } else {
        const auto flag = ParseBoolean(value);
        if (!flag) {
            return false;
        }
        if (name == RichStrings::kBold) {
            run.bold_ = *flag;
        } else if (name == RichStrings::kItalic) {
            run.italic_ = *flag;
        } else if (name == RichStrings::kUnderline) {
            run.underline_ = *flag;
        } else if (name == RichStrings::kStrikethrough) {
            run.strikethrough_ = *flag;
        } else {
            return false;
        }
    }
    return true;
}

/**
 * @brief Apply one alternate-text or sizing attribute to an image run.
 * @param run Inline image being populated.
 * @param name RichText Image property other than src.
 * @param value Resolved property value.
 * @return True for a supported property.
 */
bool ReadImageAttribute(RichTextRun& run, std::string_view name, const std::string& value) {
    if (name == RichStrings::kAlt) {
        run.text_ = value;
        return true;
    }
    const auto size = ParseNumber(value);
    if (!size || *size <= 0) {
        return false;
    }
    if (name == RichStrings::kWidth) {
        run.image_size_.set(*size, run.image_size_.height());
    } else if (name == RichStrings::kHeight) {
        run.image_size_.set(run.image_size_.width(), *size);
    } else {
        return false;
    }
    return true;
}

/**
 * @brief Resolve an image path relative to the layout's resource directory.
 * @param source UTF-8 source attribute.
 * @param directory Base directory.
 * @return Deferred raster image, or null on invalid source.
 */
sk_sp<SkImage> LoadImage(const std::string& source, const std::filesystem::path& directory) {
    if (source.empty() || source.find('\0') != std::string::npos) {
        return nullptr;
    }
    const auto path = Assets::Resolve(directory, Assets::FromUtf8(source));
    return LoadRasterImage(Assets::ToUtf8(path));
}

/**
 * @brief Attach a diagnostic to the offending XML node.
 * @param element Parsed element carrying the location.
 * @param message Explanation of the invalid content.
 * @param error Output diagnostic.
 * @return False for propagating the failure.
 */
bool Fail(const XmlElement& element, std::string message, std::string& error) {
    error = RichStrings::kErrorLine + std::to_string(element.line_) + RichStrings::kErrorTagStart +
            element.name_ + RichStrings::kErrorTagEnd + message;
    return false;
}

}

/**
 * @brief Read inline markup in document order without creating additional Yoga nodes.
 * @param view Target rich text view.
 * @param element Parsed RichText node.
 * @param children Child declarations in display order.
 * @param directory Base directory of image assets.
 * @param resolve Theme and localization resolver.
 * @param error Output parse or layout diagnostic.
 * @return True when the document was installed.
 */
bool ApplyRichTextXml(
    RichText&                                                          view,
    const XmlElement&                                                  element,
    std::span<const XmlElement>                                        children,
    const std::filesystem::path&                                       directory,
    const std::function<std::optional<std::string>(std::string_view)>& resolve,
    std::string&                                                       error) {
    if (element.attributes_.contains(RichStrings::kText) ||
        element.attributes_.contains(RichStrings::kDelta)) {
        return Fail(element, RichStrings::kErrorMixedContent, error);
    }
    std::vector<RichTextRun> runs;
    runs.reserve(children.size());
    for (const auto& child : children) {
        if (!child.children_.empty()) {
            return Fail(child, RichStrings::kErrorNestedInline, error);
        }
        if (child.name_ == RichStrings::kBreakTag && child.attributes_.empty()) {
            runs.push_back({.text_ = RichStrings::kNewline});
            continue;
        }
        const bool image = child.name_ == RichStrings::kImageTag;
        if (!image && child.name_ != RichStrings::kRunTag) {
            return Fail(child, RichStrings::kErrorInlineTag, error);
        }
        if (!child.attributes_.contains(image ? RichStrings::kSource : RichStrings::kText)) {
            return Fail(
                child, image ? RichStrings::kErrorImageSource : RichStrings::kErrorRunText, error);
        }
        RichTextRun run;
        for (const auto& [name, raw] : child.attributes_) {
            const auto value = resolve(raw);
            if (!value) {
                return Fail(
                    child,
                    RichStrings::kErrorUnresolved + name + RichStrings::kDiagnosticQuote,
                    error);
            }
            if (image && name == RichStrings::kSource) {
                run.image_ = LoadImage(*value, directory);
                if (!run.image_) {
                    return Fail(
                        child,
                        RichStrings::kErrorOpenRaster + *value + RichStrings::kDiagnosticQuote,
                        error);
                }
            } else if (!(image ? ReadImageAttribute(run, name, *value)
                               : ReadRunAttribute(run, name, *value))) {
                return Fail(
                    child,
                    RichStrings::kErrorInvalidAttribute + name + RichStrings::kDiagnosticQuote,
                    error);
            }
        }
        runs.push_back(std::move(run));
    }
    return view.SetRuns(std::move(runs)) || Fail(element, RichStrings::kErrorDocument, error);
}

}
