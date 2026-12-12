/**
 * @file svg-tree.cc
 * @brief Compiles SVG shape, group, clipping and reference elements.
 */

#include "svg-tree.h"

#include "coordinates.h"
#include "gradient-source.h"
#include "number-list.h"
#include "shapes.h"
#include "style.h"
#include "xml-node.h"
#include "../geometry/path-bounds.h"
#include "../geometry/path-operation.h"

#include <algorithm>
#include <map>
#include <utility>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Canonical default namespace URI for SVG.
 */
constexpr std::string_view kSvgNamespace = "http://www.w3.org/2000/svg";

/**
 * @brief Reads a local reference, rejecting nonlocal resource use.
 * @param value Value in the form #id or url(#id).
 * @param url Whether a URL wrapper is required.
 * @return Borrowed identifier without its leading hash.
 */
std::string_view ReadReference(std::string_view value, bool url) {
    value = TrimSvg(value);
    if (url) {
        if (!value.starts_with("url(") || !value.ends_with(')')) {
            InvalidSvg("SVG expected a local url(#id) reference");
        }
        value = TrimSvg(value.substr(4, value.size() - 5));
        if (value.size() >= 2 && (value.front() == '\'' || value.front() == '"') &&
            value.back() == value.front()) {
            value = TrimSvg(value.substr(1, value.size() - 2));
        }
    }
    if (!value.starts_with('#') || value.size() == 1) {
        InvalidSvg("SVG references must resolve within the current document");
    }
    return value.substr(1);
}

/**
 * @brief Tests whether a non-rendering element can be skipped with its entire subtree.
 * @param kind Local SVG element name.
 * @return True for definitions and descriptive metadata.
 */
bool IsDefinition(std::string_view kind) noexcept {
    return kind.empty() || kind == "defs" || kind == "desc" || kind == "title" ||
           kind == "metadata" || kind == "clipPath" || kind == "linearGradient" ||
           kind == "radialGradient" || kind == "symbol" || kind == "mask" || kind == "pattern" ||
           kind == "filter" || kind == "marker";
}

/**
 * @brief Converts a rectangle into the path used for viewport clipping.
 * @param rect Rectangle in the element's local coordinates.
 * @return Closed path, empty if the rectangle has no interior.
 */
Path MakeViewportClip(Rect rect) {
    Path path;
    if (rect.width_ > 0.0 && rect.height_ > 0.0) {
        path.AddRectangle({rect.x_, rect.y_}, rect.width_, rect.height_);
    }
    return path;
}

/**
 * @brief Combines two clipping shapes with independent winding rules.
 * @param destination Accumulated winding path after the operation.
 * @param destinationRule Winding rule of the accumulated path, updated to nonzero.
 * @param source Incoming geometry.
 * @param sourceRule Winding rule for the incoming geometry.
 * @param operation Set operation used for the clip region.
 */
void CombineClip(
    Path&         destination,
    FillRule&     destinationRule,
    const Path&   source,
    FillRule      sourceRule,
    PathOperation operation) {
    destination     = CombinePaths(destination, source, operation, destinationRule, sourceRule);
    destinationRule = destination.ResolveFillRule();
}

/**
 * @brief Resolves one parsed XML document into immutable Canvas operations.
 */
class SvgCompiler {
public:

    /**
     * @brief Captures a document's namespace and indexes its reusable definitions.
     * @param root XML root that outlives compilation.
     */
    explicit SvgCompiler(const XmlNode& root) {
        const auto colon = root.name_.find(':');
        if (colon != std::string::npos) {
            prefix_         = std::string_view(root.name_).substr(0, colon + 1);
            const auto name = std::string("xmlns:") + root.name_.substr(0, colon);
            if (root.Attribute(name) != kSvgNamespace) {
                InvalidSvg("SVG XML root uses an unresolved namespace prefix");
            }
        }
        if (Kind(root) != "svg") {
            InvalidSvg("SVG XML must have an svg document element");
        }
        IndexDefinitions(root);
    }

    /**
     * @brief Builds a retained render tree starting at the document element.
     * @param root XML root of the document.
     * @return Compiled tree.
     */
    [[nodiscard]] std::unique_ptr<SvgTree> Compile(const XmlNode& root) {
        auto tree = std::make_unique<SvgTree>();
        if (const auto viewBox = root.Attribute("viewBox")) {
            tree->box_          = ReadSvgViewBox(*viewBox);
            tree->has_view_box_ = true;
            tree->aspect_       = root.Attribute("preserveAspectRatio").value_or("");
        } else {
            tree->box_.width_  = ReadSvgLength(root, "width", 300.0, 300.0);
            tree->box_.height_ = ReadSvgLength(root, "height", 150.0, 150.0);
        }
        const Point size = {tree->box_.width_, tree->box_.height_};
        if (size.x_ < 0.0 || size.y_ < 0.0) {
            InvalidSvg("SVG viewport dimensions must be nonnegative");
        }
        if (size.x_ != 0.0 && size.y_ != 0.0) {
            if (tree->has_view_box_) {
                static_cast<void>(FitSvgViewport(tree->box_, tree->box_, tree->aspect_));
            }
            tree->root_ = CompileNode(root, {}, size, 0, true);
        }
        return tree;
    }

private:

    /**
     * @brief Resolves an element name in the SVG namespace used by the root.
     * @param element XML element to classify.
     * @return Local name, or an empty view for another namespace.
     */
    [[nodiscard]] std::string_view Kind(const XmlNode& element) const noexcept {
        std::string_view name = element.name_;
        if (name.find(':') != std::string_view::npos) {
            return !prefix_.empty() && name.starts_with(prefix_) ? name.substr(prefix_.size())
                                                                 : std::string_view{};
        }
        if (const auto nameSpace = element.Attribute("xmlns");
            nameSpace && *nameSpace != kSvgNamespace) {
            return {};
        }
        return name;
    }

    /**
     * @brief Indexes document-local references independently of element order.
     * @param element Node to index recursively.
     */
    void IndexDefinitions(const XmlNode& element) {
        if (const auto name = element.Attribute("id"); name && !name->empty()) {
            if (!definitions_.try_emplace(*name, &element).second) {
                InvalidSvg("SVG document contains a duplicate id");
            }
        }
        for (const auto& child : element.children_) {
            IndexDefinitions(child);
        }
    }

    /**
     * @brief Resolves a referenced SVG element by its ID.
     * @param id Document-local identifier.
     * @return Referenced XML element.
     */
    [[nodiscard]] const XmlNode& Definition(std::string_view id) const {
        if (const auto found = definitions_.find(id); found != definitions_.end()) {
            return *found->second;
        }
        InvalidSvg("SVG document contains an unresolved local reference");
    }

    /**
     * @brief Bounds render-tree expansion and rejects circular references.
     * @param depth Current nesting including followed references.
     */
    void LimitExpansion(std::size_t depth) {
        constexpr std::size_t kMaxDepth            = 128;
        constexpr std::size_t kMaxExpandedElements = 100000;
        if (depth >= kMaxDepth || ++expanded_ > kMaxExpandedElements) {
            InvalidSvg("SVG exceeds the nesting or reference expansion limit");
        }
    }

    /**
     * @brief Reads the element referenced by an SVG use element.
     * @param element SVG use XML node.
     * @return Referenced local element.
     */
    [[nodiscard]] const XmlNode& UseTarget(const XmlNode& element) const {
        const auto href =
            element.Attribute("href").value_or(element.Attribute("xlink:href").value_or(""));
        return Definition(ReadReference(href, false));
    }

    /**
     * @brief Retains the union of the shapes drawn into a clipPath.
     * @param element Clip or its child element.
     * @param parent Inherited styling, including clip-rule.
     * @param viewport Local width and height for percentages.
     * @param depth Current clipping and reference depth.
     * @param rule Output interior rule for the combined clip.
     * @return Path in the element's parent coordinates.
     */
    Path CompileClip(
        const XmlNode&  element,
        const SvgStyle& parent,
        Point           viewport,
        std::size_t     depth,
        FillRule&       rule) {
        LimitExpansion(depth);
        const auto kind  = Kind(element);
        auto       style = ReadSvgStyle(element, parent, viewport);
        rule             = style.clip_rule_;
        if (!style.displayed_) {
            return {};
        }
        Path   outline;
        bool   initialized = false;
        Affine transform   = ReadSvgTransform(element.Attribute("transform").value_or(""));
        if (auto shape = ReadSvgShape(kind, element, viewport)) {
            if (style.visible_) {
                outline = std::move(*shape);
            }
        } else if (kind == "clipPath" || kind == "g") {
            for (const auto& child : element.children_) {
                if (Kind(child) != "clipPath" && IsDefinition(Kind(child))) {
                    continue;
                }
                FillRule childRule;
                auto     childPath = CompileClip(child, style, viewport, depth + 1, childRule);
                if (childPath.Commands().empty()) {
                    continue;
                }
                if (!initialized) {
                    outline     = std::move(childPath);
                    rule        = childRule;
                    initialized = true;
                } else {
                    CombineClip(outline, rule, childPath, childRule, PathOperation::UNION);
                }
            }
        } else if (kind == "use") {
            const Point origin = {
                ReadSvgLength(element, "x", viewport.x_),
                ReadSvgLength(element, "y", viewport.y_),
            };
            transform = Affine{.tx_ = origin.x_, .ty_ = origin.y_}.FollowedBy(transform);
            outline   = CompileClip(UseTarget(element), style, viewport, depth + 1, rule);
        } else {
            InvalidSvg("SVG clipPath contains an unsupported element");
        }
        if (!style.clip_.empty()) {
            FillRule clipRule;
            /**
             * @brief Bounds the geometry before applying its nested clip.
             * @return Tight local bounds.
             */
            const auto bounds = [&] { return PathBounds(outline); };
            const auto clip   = ResolveClip(style.clip_, viewport, depth + 1, clipRule, bounds);
            CombineClip(outline, rule, clip, clipRule, PathOperation::INTERSECTION);
        }
        return transform.IsIdentity() ? std::move(outline) : TransformPath(outline, transform);
    }

    /**
     * @brief Resolves a local clip path into the referencing element's user coordinate system.
     * @param reference CSS local URL.
     * @param viewport Local width and height.
     * @param depth Current clipping and reference depth.
     * @param rule Resolved interior rule.
     * @param boundsForClip Callable that computes bounds when object coordinates are needed.
     * @return Path for the clipping region.
     */
    Path ResolveClip(
        std::string_view reference,
        Point            viewport,
        std::size_t      depth,
        FillRule&        rule,
        const auto&      boundsForClip) {
        const auto& clip = Definition(ReadReference(reference, true));
        if (Kind(clip) != "clipPath") {
            InvalidSvg("SVG clip-path reference must point to a clipPath");
        }
        const auto units = clip.Attribute("clipPathUnits").value_or("userSpaceOnUse");
        if (units == "userSpaceOnUse") {
            return CompileClip(clip, {}, viewport, depth, rule);
        }
        if (units != "objectBoundingBox") {
            InvalidSvg("SVG clipPathUnits is unsupported");
        }
        const auto bounds = boundsForClip();
        if (!bounds || bounds->width_ == 0.0 || bounds->height_ == 0.0) {
            rule = FillRule::WINDING;
            return {};
        }
        const auto path = CompileClip(clip, {}, {1, 1}, depth, rule);
        return TransformPath(
            path,
            {
                bounds->width_,
                0,
                0,
                bounds->height_,
                bounds->x_,
                bounds->y_,
            });
    }

    /**
     * @brief Accumulates descendant paths in a clipped ancestor's coordinates.
     * @param node Current compiled node.
     * @param transform Mapping from the node to the ancestor.
     * @param geometry Native path accumulating transformed descendant geometry.
     */
    static void AppendNodeGeometry(const SvgNode& node, const Affine& transform, Path& geometry) {
        if (!node.path_.Commands().empty()) {
            if (transform.IsIdentity()) {
                geometry.Append(node.path_);
            } else {
                geometry.Append(TransformPath(node.path_, transform));
            }
        }
        for (const auto& child : node.children_) {
            AppendNodeGeometry(child, child.transform_.FollowedBy(transform), geometry);
        }
    }

    /**
     * @brief Compiles a gradient definition and follows its href inheritance chain.
     * @param id Local identifier of the initial paint server.
     * @param viewport Local width and height for percentage coordinates.
     * @param path Shape whose tight bounds establish object-relative coordinates.
     * @return Gradient source, or no paint for a missing or empty server.
     */
    std::optional<Gradient> MakeGradient(std::string_view id, Point viewport, const Path& path) {
        const auto root = definitions_.find(id);
        if (root == definitions_.end()) {
            return std::nullopt;
        }
        const auto kind = Kind(*root->second);
        if (kind != "linearGradient" && kind != "radialGradient") {
            InvalidSvg("SVG paint reference requires a supported gradient definition");
        }
        std::vector<const XmlNode*> chain;
        const XmlNode*              current = root->second;
        while (current != nullptr) {
            if (chain.size() >= 128 || std::ranges::find(chain, current) != chain.end()) {
                InvalidSvg("SVG gradient contains a circular or excessive reference chain");
            }
            if (Kind(*current) != "linearGradient" && Kind(*current) != "radialGradient") {
                InvalidSvg("SVG gradient href must reference a gradient");
            }
            chain.push_back(current);
            const auto href =
                current->Attribute("href").value_or(current->Attribute("xlink:href").value_or(""));
            current = href.empty() ? nullptr : &Definition(ReadReference(href, false));
        }
        return ReadSvgGradient(chain, kind == "radialGradient", viewport, PathBounds(path));
    }

    /**
     * @brief Configures a visible SVG fill or stroke and resolves its gradient if supplied.
     * @param source Paint keyword, solid color or an SVG paint server URL.
     * @param style Computed SVG presentation properties.
     * @param stroke Whether this operation draws the outline.
     * @param viewport Current viewport in local units.
     * @param path Geometry used for object-bounding-box gradients.
     * @return Native paint, or no value for a transparent or unresolved paint.
     */
    std::optional<Paint> MakePaint(
        std::string_view source,
        const SvgStyle&  style,
        bool             stroke,
        Point            viewport,
        const Path&      path) {
        Paint paint;
        if (source.starts_with("url(")) {
            const auto close = source.find(')');
            if (close == std::string_view::npos) {
                InvalidSvg("SVG paint contains an unterminated URL");
            }
            const auto id = ReadReference(source.substr(0, close + 1), true);
            if (const auto gradient = MakeGradient(id, viewport, path)) {
                paint.SetGradient(*gradient);
                ConfigureSvgPaint(paint, style, stroke);
                return paint;
            }
            source = TrimSvg(source.substr(close + 1));
        }
        if (source.empty() || source == "none") {
            return std::nullopt;
        }
        ConfigureSvgSolidPaint(paint, source, style, stroke);
        return paint;
    }

    /**
     * @brief Compiles child elements in document order.
     * @param element XML parent with children in source order.
     * @param parent Computed parent style.
     * @param viewport Local width and height for percentages.
     * @param depth Nesting used to limit recursion.
     * @param node Parent operation whose child list is written.
     */
    void CompileChildren(
        const XmlNode&  element,
        const SvgStyle& parent,
        Point           viewport,
        std::size_t     depth,
        SvgNode&        node) {
        for (const auto& child : element.children_) {
            if (!IsDefinition(Kind(child))) {
                node.children_.push_back(CompileNode(child, parent, viewport, depth + 1));
            }
        }
    }

    /**
     * @brief Compiles a nested SVG viewport with a clipped local coordinate system.
     * @param element XML viewport element.
     * @param style Presentation properties of the viewport.
     * @param outer Parent user-space width and height.
     * @param depth Current recursion depth.
     * @param node Retained nested viewport.
     */
    void CompileViewport(
        const XmlNode&  element,
        const SvgStyle& style,
        Point           outer,
        std::size_t     depth,
        SvgNode&        node) {
        const Rect viewport = {
            ReadSvgLength(element, "x", outer.x_),
            ReadSvgLength(element, "y", outer.y_),
            ReadSvgLength(element, "width", outer.x_, outer.x_),
            ReadSvgLength(element, "height", outer.y_, outer.y_),
        };
        if (viewport.width_ < 0.0 || viewport.height_ < 0.0) {
            InvalidSvg("SVG viewport dimensions must be nonnegative");
        }
        if (viewport.width_ == 0.0 || viewport.height_ == 0.0) {
            return;
        }
        node.clip_ = MakeViewportClip(viewport);
        SvgNode    content;
        const auto viewBox = element.Attribute("viewBox");
        const Rect box =
            viewBox ? ReadSvgViewBox(*viewBox) : Rect{0, 0, viewport.width_, viewport.height_};
        if (box.width_ == 0.0 || box.height_ == 0.0) {
            return;
        }
        content.transform_ = FitSvgViewport(
            box,
            viewport,
            viewBox ? element.Attribute("preserveAspectRatio").value_or("") : "none");
        CompileChildren(element, style, {box.width_, box.height_}, depth, content);
        node.children_.push_back(std::move(content));
    }

    /**
     * @brief Compiles a drawing item and inherited state.
     * @param element XML shape or group.
     * @param parent Inherited presentation attributes.
     * @param viewport User-space size for percentage lengths.
     * @param depth Recursion depth including local references.
     * @param root Whether the caller owns the viewport mapping.
     * @return Retained drawing node.
     */
    SvgNode CompileNode(
        const XmlNode&  element,
        const SvgStyle& parent,
        Point           viewport,
        std::size_t     depth,
        bool            root = false) {
        LimitExpansion(depth);
        const auto kind = Kind(element);
        if (IsDefinition(kind)) {
            return {};
        }
        const auto style = ReadSvgStyle(element, parent, viewport);
        SvgNode    node;
        node.opacity_ = SvgOpacityByte(style.opacity_);
        if (!style.displayed_ || node.opacity_ == 0) {
            return node;
        }
        if (element.has_text_) {
            InvalidSvg("SVG vector elements do not accept direct text");
        }
        node.transform_ = ReadSvgTransform(element.Attribute("transform").value_or(""));
        if (auto path = ReadSvgShape(kind, element, viewport)) {
            if (style.visible_) {
                node.path_ = std::move(*path);
                if (!node.path_.Commands().empty()) {
                    node.fill_ = MakePaint(style.fill_, style, false, viewport, node.path_);
                    if (style.line_.width_ > 0.0) {
                        node.stroke_ = MakePaint(style.stroke_, style, true, viewport, node.path_);
                    }
                }
            }
        } else if (kind == "g" || kind == "a" || root) {
            CompileChildren(element, style, viewport, depth, node);
        } else if (kind == "svg") {
            CompileViewport(element, style, viewport, depth, node);
        } else if (kind == "use") {
            const auto& target = UseTarget(element);
            if (Kind(target) == "symbol") {
                InvalidSvg("SVG use of symbol viewports is unsupported");
            }
            auto        instance = CompileNode(target, style, viewport, depth + 1);
            const Point origin   = {
                ReadSvgLength(element, "x", viewport.x_),
                ReadSvgLength(element, "y", viewport.y_),
            };
            instance.transform_ =
                instance.transform_.FollowedBy({.tx_ = origin.x_, .ty_ = origin.y_});
            node.children_.push_back(std::move(instance));
        } else {
            InvalidSvg("SVG document contains an unsupported rendering element");
        }
        if (!style.clip_.empty()) {
            FillRule rule;
            /**
             * @brief Bounds this operation before applying its local clip.
             * @return Tight local bounds.
             */
            const auto bounds = [&] {
                if (node.children_.empty()) {
                    return PathBounds(node.path_);
                }
                Path geometry;
                AppendNodeGeometry(node, {}, geometry);
                return PathBounds(geometry);
            };
            auto clip = ResolveClip(style.clip_, viewport, depth, rule, bounds);
            if (node.clip_) {
                CombineClip(*node.clip_, node.clip_rule_, clip, rule, PathOperation::INTERSECTION);
            } else {
                node.clip_      = std::move(clip);
                node.clip_rule_ = rule;
            }
        }
        return node;
    }

    /**
     * @brief Root SVG namespace prefix including its colon, if supplied.
     */
    std::string_view prefix_;

    /**
     * @brief Borrowed XML definitions mapped by case-sensitive id.
     */
    std::map<std::string_view, const XmlNode*, std::less<>> definitions_;

    /**
     * @brief Number of expanded XML nodes, including repeated references.
     */
    std::size_t expanded_ = 0;
};

}

/**
 * @brief Parses UTF-8 XML and compiles paths, styles, references, and clips.
 * @param source SVG document held by the caller.
 * @return Render tree containing no borrowed markup.
 */
std::unique_ptr<SvgTree> CompileSvg(std::string_view source) {
    const XmlNode root = ParseSvgXml(source);
    return SvgCompiler(root).Compile(root);
}

}
