/**
 * @file layout-builder.cc
 * @brief Applies declarative styles and attaches XML components to a view tree.
 */

#include "layout-builder.h"

#include "../assets/assets.h"
#include "../view/model/bindings.h"

#include "../view/attr/layout-attributes.h"
#include "../view/attr/theme-bindings.h"
#include "../view/attr/theme-session.h"

#include "view-factory.h"
#include "layout-paint.h"
#include "../view/base/element-group.h"
#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR) || !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
#include "../view/controller/basic/command-bar.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MARKDOWN_VIEW)
#include "../view/controller/ext/markdown-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_RICH_TEXT)
#include "rich-text-xml.h"
#include "../view/controller/ext/rich-text.h"
#endif
#include "xml/xml-element.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
#include <utility>
#include <vector>

namespace XOS::UI {
namespace {

using Detail::XmlElement;

constexpr std::string_view kBindController = "bind-controller";

/**
 * @brief Controller initialization deferred until the view tree is complete.
 */
struct PendingController {
    /**
     * @brief Source of the binding name and diagnostic.
     */
    const XmlElement& source_;

    /**
     * @brief Keeps the target alive if another controller changes the tree during binding.
     */
    std::shared_ptr<Element> target_;
};

/**
 * @brief Format a builder error with the originating XML element.
 * @param element Element carrying the source line and name.
 * @param message Issue to report.
 * @return Source diagnostic.
 */
std::string Error(const XmlElement& element, std::string message) {
    auto prefix = element.line_ ? "line " + std::to_string(element.line_) + " " : std::string{};
    prefix += "<" + element.name_;
    if (const auto id = element.attributes_.find("id"); id != element.attributes_.end()) {
        prefix += " id='" + id->second + "'";
    }
    return prefix + ">: " + message;
}

/**
 * @brief Read an element attribute without allocating.
 * @param element Parsed element.
 * @param name Attribute name.
 * @return Attribute view or empty when absent.
 */
std::string_view Attribute(const XmlElement& element, std::string_view name) {
    const auto found = element.attributes_.find(name);
    return found == element.attributes_.end() ? std::string_view{} : found->second;
}

/**
 * @brief Verify attributes accepted by a theme grammar element.
 * @param element Parsed theme element.
 * @param names Allowed attribute names.
 * @return True when each attribute is known.
 */
bool HasOnly(const XmlElement& element, std::initializer_list<std::string_view> names) {
    return std::all_of(
        element.attributes_.begin(), element.attributes_.end(), [&](const auto& entry) {
            return std::find(names.begin(), names.end(), entry.first) != names.end();
        });
}

/**
 * @brief Read an entire UTF-8 document from a local file.
 * @param file Local file path.
 * @param error Output diagnostic when reading fails.
 * @return File text or no value.
 */
std::optional<std::string> ReadDocument(const std::filesystem::path& file, std::string& error) {
    if (Assets::IsAsset(file)) {
        auto text = Assets::ReadText(file);
        if (text) {
            return std::move(text).GetValue();
        }
        error = text.GetError().message();
        return {};
    }
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        error = "could not open file";
        return {};
    }
    std::string text(std::istreambuf_iterator<char>(input), {});
    if (input.bad()) {
        error = "could not read file";
        return {};
    }
    return text;
}

/**
 * @brief Prefix a file error with the original path in UTF-8.
 * @param file Local theme or layout document.
 * @param error Existing error, including XML line and column when available.
 */
void AddSourcePath(const std::filesystem::path& file, std::string& error) {
    const auto path = file.u8string();
    error.insert(0, std::string(path.begin(), path.end()) + ": ");
}

/**
 * @brief Resolve either a localized string or a themed layout value.
 * @param value Literal, localization key or theme reference.
 * @param options Build options.
 * @return Resolved value, or no value when the reference is invalid.
 */
std::optional<std::string> ResolveLayoutValue(
    std::string_view     value,
    const LayoutOptions& options) {
    if (value.starts_with("@string/")) {
        const auto  id           = value.substr(8);
        const auto& localization = LocalizationManager::GetInstance();
        return options.string_arguments_ ? localization.Format(id, *options.string_arguments_)
                                         : localization.Format(id);
    }
    return options.theme_ ? options.theme_->Resolve(value) : Theme{}.Resolve(value);
}

/**
 * @brief All event forms are installed at the registration's normal attribute stage.
 * Resolve named actions once, before any input can reach the new window.
 * @param view View involved in this operation.
 * @param source Source of the operation.
 * @param key Lookup key.
 * @param action Action to perform.
 * @param options Configuration for this request.
 * @return True if the operation succeeds.
 */
bool BindEvent(
    Element&             view,
    const LayoutNode&    source,
    std::string_view     key,
    std::string_view     action,
    const LayoutOptions& options) {
    auto name  = key.substr(3);
    auto phase = EventPhase::TARGET;
    if (name.starts_with("capture-")) {
        name.remove_prefix(8);
        phase = EventPhase::CAPTURE;
    } else if (name.starts_with("bubble-")) {
        name.remove_prefix(7);
        phase = EventPhase::BUBBLE;
    }
    if (name.empty()) {
        return false;
    }
    const auto* actions = action.empty() ? source.callbacks_.get() : options.actions_;
    if (actions) {
        const auto found = actions->find(action.empty() ? key : action);
        if (found != actions->end()) {
            return found->second && view.AddEventListener(std::string(name), phase, found->second);
        }
    }
    if (action.empty() || !options.on_event_) {
        return false;
    }
    return view.AddEventListener(
               std::string(name),
               phase,
               [dispatch = options.on_event_, id = std::string(action)](ViewEvent& event) {
                   dispatch(id, event);
               }) != 0;
}

/**
 * @brief Resolve and apply one effective attribute or named event binding.
 * @param view Component receiving the property.
 * @param name XML attribute name.
 * @param value Literal attribute or theme reference.
 * @param options Build options.
 * @param definition Registration supplying custom file attributes.
 * @param installed Receives the resolved value when the caller records a live binding.
 * @return True for valid properties and bindings.
 */
bool Apply(
    Element&              view,
    std::string_view      name,
    std::string_view      value,
    const LayoutOptions&  options,
    const ViewDefinition& definition,
    std::string*          installed) {
    if (name == "id" && (value.starts_with("@+id/") || value.starts_with("@id/"))) {
        value.remove_prefix(value.starts_with("@+id/") ? 5 : 4);
        return !value.empty() && view.SetAttribute(name, value);
    }

    /*
     * Literal attributes already own their bytes. Only references require resolution.
     */
    std::optional<std::string> resolved;
    if (value.starts_with('@')) {
        resolved = ResolveLayoutValue(value, options);
        if (!resolved) {
            return false;
        }
    }
    const auto token = resolved ? std::string_view(*resolved) : value;
    if (installed) {
        *installed = token;
    }
    if (name == "cursor") {
        return view.SetCursorStyle(token, options.directory_);
    }
    if (name == "src" && definition.src_accepts_http_ &&
        (token.starts_with("http://") || token.starts_with("https://"))) {
        return view.SetAttribute(name, token);
    }
    if ((name == "src" && definition.src_is_file_) || name == "icon-src" ||
        name == "svg-icon-src" ||
        std::ranges::find(definition.file_attributes_, name) != definition.file_attributes_.end()) {
        if (token.empty()) {
            return false;
        }
        const auto path = Assets::Resolve(options.directory_, Assets::FromUtf8(token));
        return view.SetAttribute(name, Assets::ToUtf8(path));
    }
    return view.SetAttribute(name, token);
}

/**
 * @brief Build a detached subtree using the registered component's property stages.
 * @param element Source element.
 * @param options Build options.
 * @param factory Component registry in effect.
 * @param ids Output set of assigned layout identifiers.
 * @param controllers Deferred application bindings in document order.
 * @param error Output diagnostic on failure.
 * @param depth Depth.
 * @return Owned detached subtree or null.
 */
std::shared_ptr<Element> Build(
    const XmlElement&                   element,
    const LayoutOptions&                options,
    const ViewFactory&                  factory,
    std::set<std::string, std::less<>>& ids,
    std::vector<PendingController>&     controllers,
    std::string&                        error,
    std::size_t                         depth) {
    if (depth > 128) {
        error = Error(element, "layout nesting exceeds 128 elements");
        return {};
    }
    const auto definition = factory.FindDefinition(element.name_);
    auto       view       = definition ? definition->create_() : nullptr;
    if (!view) {
        error = Error(element, "unknown or unavailable component");
        return {};
    }
    const auto style = Attribute(element, "style");
    auto       inherited =
        options.theme_
                  ? options.theme_->GetAttributes(element.name_, style)
                  : (style.empty() ? std::optional<Theme::Attributes>(std::in_place) : std::nullopt);
    if (!inherited) {
        error = Error(element, "unknown or cyclic style");
        return {};
    }
    if (const auto it = element.attributes_.find(kBindController);
        it != element.attributes_.end()) {
        if (!options.bind_controller_ || it->second.empty()) {
            error = Error(element, "bind-controller requires a name and a controller resolver");
            return {};
        }
        controllers.push_back({element, view});
    }

    /*
     * Borrow unstyled properties directly. Reuse the theme's existing map when merging.
     */
    if (!inherited->empty()) {
        for (const auto& [name, value] : element.attributes_) {
            inherited->insert_or_assign(name, value);
        }
    }
    const auto& effective = inherited->empty() ? element.attributes_ : *inherited;

    const auto deferred = [&](std::string_view name) {
        return std::ranges::find(definition->after_children_, name) !=
                   definition->after_children_.end() ||
               std::ranges::find(definition->after_configuration_, name) !=
                   definition->after_configuration_.end();
    };

    /*
     * By default assets load before properties such as animation progress that depend on them.
     */
    for (const auto name : {"src", "svg", "json"}) {
        if (const auto asset = effective.find(name); asset != effective.end() && !deferred(name)) {
            if (!Apply(*view, asset->first, asset->second, options, *definition, nullptr)) {
                error = Error(element, "could not load attribute '" + asset->first + "'");
                return {};
            }
        }
    }
    const auto applyProperty = [&](const std::string& name, const std::string& value) {
        if (name == "window-backdrop" && depth != 1) {
            error = Error(element, "window-backdrop is only valid on the root element");
            return false;
        }
        if (name.starts_with("on-")) {
            if (BindEvent(*view, element, name, value, options)) {
                return true;
            }
            error = Error(
                element,
                "invalid or unbound event '" + name + "'" +
                    (value.empty() ? "" : " for action '" + value + "'"));
            return false;
        }
        std::string installed;
        const bool  bind = options.theme_bindings_ && value.starts_with("@color/");
        if (Apply(*view, name, value, options, *definition, bind ? &installed : nullptr)) {
            if (bind) {
                options.theme_bindings_->Add(view, name, value, installed);
            }
            return true;
        }
        error = Error(element, "unknown or invalid attribute '" + name + "'");
        if (const auto hint = Detail::AttributeHint(name); !hint.empty()) {
            error += " ";
            error += hint;
        }
        return false;
    };
    bool hasBindings = false;
    for (const auto& [name, value] : effective) {
        if (name == "item-template") {
            if (value.empty() || !effective.contains("bind-model")) {
                error = Error(element, "item-template requires a name and bind-model");
                return {};
            }
            continue;
        }
        if (name.starts_with("bind-") &&
            (name == "bind-model" || name == "bind-selection" || name == "bind-command" ||
             name == "bind-commands" || name == "bind-menus" || name == "bind-drag")) {
            hasBindings = true;
            continue;
        }
        if (name == "style" || name == kBindController || name == "src" || name == "svg" ||
            name == "json") {
            continue;
        }
        if (name != "animate" && !deferred(name) && !applyProperty(name, value)) {
            return {};
        }
    }
    const auto id = view->GetId();
    if (!id.empty() && !ids.emplace(id).second) {
        error = Error(element, "duplicate id '" + std::string(id) + "'");
        return {};
    }

    auto children = std::span(element.children_);
    if (!children.empty() && children.front().name_ == "Paint" &&
        !factory.FindDefinition("Paint")) {
        if (!Detail::ApplyLayoutPaint(*view, children.front(), options.theme_, error)) {
            return {};
        }
        children = children.subspan(1);
    }
    if (!children.empty()) {
        bool inlineContent = false;
#if !defined(XOS_UI_DISABLE_VIEW_RICH_TEXT)
        auto* rich = dynamic_cast<RichText*>(view.get());
#if !defined(XOS_UI_DISABLE_VIEW_MARKDOWN_VIEW)
        if (dynamic_cast<MarkdownView*>(view.get())) {
            rich = nullptr;
        }
#endif
        if (rich) {
            const auto resolve = [&](std::string_view value) {
                return ResolveLayoutValue(value, options);
            };
            if (!Detail::ApplyRichTextXml(
                    *rich, element, children, options.directory_, resolve, error)) {
                return {};
            }
            inlineContent = true;
        }
#endif
        if (!inlineContent) {
            auto* group = dynamic_cast<ElementGroup*>(view.get());
            if (!group || !definition->accepts_children_) {
                error = Error(element, "this component cannot have child views");
                return {};
            }
            for (const auto& child : children) {
                auto descendant =
                    Build(child, options, factory, ids, controllers, error, depth + 1);
                if (!descendant) {
                    return {};
                }
                if (!group->AddChild(std::move(descendant))) {
                    error = Error(child, "could not attach the child view");
                    return {};
                }
            }
        }
    }
    const auto applyStage = [&](const std::vector<std::string>& names) {
        for (const auto& name : names) {
            if (const auto found = effective.find(name);
                found != effective.end() && !applyProperty(found->first, found->second)) {
                return false;
            }
        }
        return true;
    };
    if (!applyStage(definition->after_children_) || !applyStage(definition->after_configuration_)) {
        return {};
    }

    /*
     * Bind after presentation properties and before OnCreate. A drag target needs
     * its data source even when the XML attributes were specified in reverse order.
     */
    if (hasBindings) {
        for (const auto name :
             {"bind-model",
              "bind-selection",
              "bind-command",
              "bind-commands",
              "bind-menus",
              "bind-drag"}) {
            const auto binding = effective.find(name);
            if (binding == effective.end()) {
                continue;
            }
            if (binding->first == "bind-commands" || binding->first == "bind-menus") {
                std::string reason;
                if (options.bindings_) {
#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR)
                    if (auto* bar = dynamic_cast<ToolBar*>(view.get());
                        bar && binding->first == "bind-commands" &&
                        bar->SetCommands(*options.bindings_, binding->second, &reason)) {
                        continue;
                    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
                    if (auto* bar = dynamic_cast<MenuBar*>(view.get());
                        bar && binding->first == "bind-menus" &&
                        bar->SetMenus(*options.bindings_, binding->second, &reason)) {
                        continue;
                    }
#endif
                }
                error = Error(
                    element,
                    std::string(name) + " " +
                        (reason.empty() ? "requires a compatible bar and bindings" : reason));
                return {};
            }
            if (binding->first == "bind-model") {
                const auto item = effective.find("item-template");
                if (item != effective.end()) {
                    if (!options.bindings_ ||
                        !options.bindings_->BindItems(*view, binding->second, item->second)) {
                        error = Error(
                            element,
                            "unknown or incompatible item-template '" + item->second +
                                "' for bind-model '" + binding->second + "'");
                        return {};
                    }
                    continue;
                }
            }
            if (!options.bindings_ || !options.bindings_->Bind(*view, name, binding->second)) {
                error = Error(
                    element,
                    "unknown or incompatible " + std::string(name) + " '" + binding->second + "'");
                return {};
            }
        }
    }
    if (element.initialize_ && !(*element.initialize_)(*view)) {
        error = Error(element, "OnCreate target type does not match this component");
        return {};
    }

    /*
     * Capture the configured starting pose only after all properties have been applied.
     */
    if (const auto motion = effective.find("animate");
        motion != effective.end() && !deferred("animate") &&
        !applyProperty(motion->first, motion->second)) {
        return {};
    }
    if (options.inspect_) {
        options.inspect_(element, *view);
    }
    return view;
}

}

/**
 * @brief Load theme resource, style and default component declarations.
 * @param xml Source UTF-8 theme.
 * @param error Output source diagnostic on failure.
 * @return Loaded theme or no value.
 */
std::optional<Theme> LoadThemeXml(std::string_view xml, std::string& error) {
    XmlElement root;
    if (!Detail::ParseXml(xml, root, error)) {
        return {};
    }
    if (root.name_ != "Theme" || !root.attributes_.empty()) {
        error = Error(root, "expected a Theme root with no attributes");
        return {};
    }

    Theme                              theme;
    std::set<std::string, std::less<>> resources;
    std::set<std::string, std::less<>> styles;
    std::set<std::string, std::less<>> defaults;
    for (const auto& element : root.children_) {
        const auto name = Attribute(element, "name");
        if (element.name_ == "Resource" && HasOnly(element, {"name", "value"}) && !name.empty() &&
            element.attributes_.contains("value") && element.children_.empty() &&
            resources.emplace(name).second) {
            theme.SetResource(std::string(name), std::string(Attribute(element, "value")));
            continue;
        }
        if (element.name_ == "Style" && HasOnly(element, {"name", "parent", "component"}) &&
            !name.empty() && styles.emplace(name).second) {
            Theme::Attributes attributes;
            for (const auto& item : element.children_) {
                const auto key = Attribute(item, "name");
                if (item.name_ != "Item" || !HasOnly(item, {"name", "value"}) || key.empty() ||
                    !item.attributes_.contains("value") || !item.children_.empty() ||
                    !attributes.emplace(key, Attribute(item, "value")).second) {
                    error = Error(item, "invalid or duplicate style item");
                    return {};
                }
            }
            theme.SetStyle(
                std::string(name),
                std::move(attributes),
                std::string(Attribute(element, "parent")));
            if (const auto component = Attribute(element, "component"); !component.empty()) {
                if (!defaults.emplace(component).second) {
                    error = Error(element, "duplicate component default");
                    return {};
                }
                theme.SetDefault(std::string(component), std::string(name));
            }
            continue;
        }
        error = Error(element, "invalid or duplicate theme declaration");
        return {};
    }

    for (const auto& style : styles) {
        if (!theme.GetAttributes({}, style)) {
            error = "theme style '" + style + "' has an unknown or cyclic parent";
            return {};
        }
    }
    for (const auto& resource : resources) {
        if (!theme.Resolve("@" + resource)) {
            error = "theme resource '" + resource + "' has an unknown or cyclic reference";
            return {};
        }
    }
    return theme;
}

/**
 * @brief Load a theme directly from a UTF-8 file.
 * @param file Local theme path.
 * @param error Output diagnostic on failure.
 * @return Loaded theme or no value.
 */
std::optional<Theme> LoadThemeFile(const std::filesystem::path& file, std::string& error) {
    const auto text  = ReadDocument(file, error);
    auto       theme = text ? LoadThemeXml(*text, error) : std::nullopt;
    if (!theme) {
        AddSourcePath(file, error);
    }
    return theme;
}

/**
 * @brief Parse UTF-8 once for reuse. Components, attributes and bindings are checked by
 * BuildLayout.
 * @param xml XML text containing the declaration.
 * @param error Receives diagnostic text on failure.
 * @return The matching value, or no value if unavailable.
 */
std::optional<LayoutNode> ParseLayoutXml(std::string_view xml, std::string& error) {
    LayoutNode root;
    if (!Detail::ParseXml(xml, root, error)) {
        return std::nullopt;
    }
    return root;
}

/**
 * @brief Parse the layout and assemble an owned tree with theme resolution.
 * @param xml Source UTF-8 layout.
 * @param options Optional theme, registry and event routing.
 * @param error Output source diagnostic.
 * @return Detached root or null on failure.
 */
std::shared_ptr<Element>
BuildLayoutXml(std::string_view xml, const LayoutOptions& options, std::string& error) {
    const auto root = ParseLayoutXml(xml, error);
    return root ? BuildLayout(*root, options, error) : nullptr;
}

namespace {
/**
 * @brief Expand before creating views. Controller diagnostics retain references to the expanded
 * tree until the entire build commits. Plain layouts never allocate a second tree.
 */
class Expansion {
public:

    /**
     * @brief Components used by the layout builder.
     */
    const LayoutComponents& components_;

    /**
     * @brief Diagnostic text retained after an unsuccessful operation.
     */
    std::string& error_;

    /**
     * @brief Remaining expansion budget for nested component declarations.
     */
    std::size_t remaining_ = 65536;
    using Slots            = std::map<std::string, std::vector<LayoutNode>, std::less<>>;

    /**
     * @brief Resolve reusable component declarations and slot content.
     * @param source Source of the operation.
     * @param out Receives the requested result on success.
     * @param slots Slots.
     * @param depth Depth.
     * @return True if the operation succeeds.
     */
    bool Expand(const LayoutNode& source, LayoutNode& out, Slots* slots, unsigned depth) {
        if (depth >= 128 || !remaining_) {
            error_ = Error(source, "component expansion limit reached (check recursive templates)");
            return false;
        }
        --remaining_;
        const auto component = components_.find(source.name_);
        if (source.name_ == "Slot") {
            error_ = Error(source, "Slot must be a child inside a component template");
            return false;
        }
        std::vector<LayoutNode> children;
        for (const auto& child : source.children_) {
            if (child.name_ == "Slot") {
                if (!slots || !child.children_.empty() ||
                    child.attributes_.size() != child.attributes_.count("name")) {
                    error_ = Error(child, "expected an empty template Slot with optional name");
                    return false;
                }
                const auto name = Attribute(child, "name");
                if (auto it = slots->find(name); it != slots->end()) {
                    for (auto& item : it->second) {
                        children.push_back(std::move(item));
                    }
                    slots->erase(it);
                }
            } else if (!Expand(child, children.emplace_back(), slots, depth + 1)) {
                return false;
            }
        }
        if (component == components_.end()) {
            out = {
                .name_       = source.name_,
                .attributes_ = source.attributes_,
                .children_   = std::move(children),
                .line_       = source.line_,
                .callbacks_  = source.callbacks_,
                .initialize_ = source.initialize_};
            return true;
        }
        Slots supplied;
        for (auto& child : children) {
            const std::string name(Attribute(child, "slot"));
            child.attributes_.erase("slot");
            supplied[name].push_back(std::move(child));
        }
        if (!Expand(component->second, out, &supplied, depth + 1)) {
            return false;
        }
        if (!supplied.empty()) {
            error_ = Error(
                source, "no matching Slot for child content '" + supplied.begin()->first + "'");
            return false;
        }
        if (source.line_) {
            out.line_ = source.line_;
        }
        if (source.initialize_) {
            out.AddInitializer(*source.initialize_);
        }
        for (const auto& [name, value] : source.attributes_) {
            if (source.callbacks_ && source.callbacks_->contains(name)) {
                out.On(std::string_view(name).substr(3), source.callbacks_->at(name));
            } else {
                out.Attr(name, value);
            }
        }
        return true;
    }
};
}

/**
 * @brief Resolve the declarative tree into a live hierarchy of UI elements.
 * @param declaration Layout declaration to instantiate.
 * @param options Configuration for this request.
 * @param error Receives diagnostic text on failure.
 * @return Shared element, or null if unavailable.
 */
std::shared_ptr<Element>
BuildLayout(const LayoutNode& declaration, const LayoutOptions& options, std::string& error) {
    error.clear();
    std::optional<LayoutNode> expanded;
    if (options.components_ && !options.components_->empty()) {
        Expansion expansion{*options.components_, error};
        if (!expansion.Expand(declaration, expanded.emplace(), nullptr, 0)) {
            return {};
        }
    }
    const auto&                        root = expanded ? *expanded : declaration;
    static const ViewFactory           kBuiltins;
    std::set<std::string, std::less<>> ids;
    auto                               effective = options;
    if (effective.theme_session_) {
        effective.theme_          = &effective.theme_session_->GetTheme();
        effective.theme_bindings_ = &effective.theme_session_->GetBindings();
    }
    std::vector<PendingController> controllers;
    auto                           layout = Build(
        root,
        effective,
        effective.factory_ ? *effective.factory_ : kBuiltins,
        ids,
        controllers,
        error,
        1);
    if (layout && !root.attributes_.contains("direction")) {
        if (const auto direction = LocalizationManager::GetInstance().GetDirection()) {
            static_cast<void>(layout->SetAttribute("direction", *direction));
        }
    }
    if (!layout) {
        return {};
    }
    for (const auto& binding : controllers) {
        const auto name = Attribute(binding.source_, kBindController);
        if (!effective.bind_controller_(name, *binding.target_)) {
            error = Error(binding.source_, "rejected controller '" + std::string(name) + "'");
            return {};
        }
    }
    if (effective.theme_session_) {
        effective.theme_session_->TrackRoot(layout);
    }
    return layout;
}

/**
 * @brief Load a layout file and use its parent directory for relative assets.
 * @param file Local layout file path.
 * @param options Optional build settings.
 * @param error Output diagnostic on failure.
 * @return Detached root or null on failure.
 */
std::shared_ptr<Element> BuildLayoutFile(
    const std::filesystem::path& file,
    const LayoutOptions&         options,
    std::string&                 error) {
    const auto text = ReadDocument(file, error);
    if (!text) {
        AddSourcePath(file, error);
        return {};
    }
    auto local = options;
    if (local.directory_.empty()) {
        local.directory_ = Assets::Parent(file);
    }
    auto root = BuildLayoutXml(*text, local, error);
    if (!root) {
        AddSourcePath(file, error);
    }
    return root;
}

}
