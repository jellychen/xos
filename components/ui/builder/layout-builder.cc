/**
 * @file layout-builder.cc
 * @brief Applies declarative styles and attaches XML components to a view tree.
 */

#include "layout-builder.h"

#include "attr/theme-bindings.h"
#include "attr/theme-session.h"

#include "view-factory.h"
#include "view/base/element-group.h"
#if !defined(XOS_UI_DISABLE_VIEW_MARKDOWN_VIEW)
#include "view/controller/ext/markdown-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_RICH_TEXT)
#include "rich-text-xml.h"
#include "view/controller/ext/rich-text.h"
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

struct PendingController {
    /** @brief Source of the binding name and diagnostic. */
    const XmlElement& source_;

    /** @brief Keeps the target alive if another controller changes the tree during binding. */
    std::shared_ptr<Element> target_;
};

/**
 * @brief Format a builder error with the originating XML element.
 * @param element Element carrying the source line and name.
 * @param message Issue to report.
 * @return Source diagnostic.
 */
std::string Error(const XmlElement& element, std::string message) {
    return "line " + std::to_string(element.line_) + " <" + element.name_ + ">: " + message;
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
    std::string_view value, const LayoutOptions& options) {
    if (value.starts_with("@string/")) {
        const auto id = value.substr(8);
        const auto& localization = LocalizationManager::GetInstance();
        return options.string_arguments_ ? localization.Format(id, *options.string_arguments_)
                                         : localization.Format(id);
    }
    return options.theme_ ? options.theme_->Resolve(value) : Theme{}.Resolve(value);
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
    std::string* installed) {
    if (name.starts_with("on-")) {
        name.remove_prefix(3);
        auto phase = EventPhase::TARGET;
        if (name.starts_with("capture-")) {
            name.remove_prefix(8);
            phase = EventPhase::CAPTURE;
        } else if (name.starts_with("bubble-")) {
            name.remove_prefix(7);
            phase = EventPhase::BUBBLE;
        }
        if (!options.on_event_ || value.empty() || name.empty()) {
            return false;
        }
        const std::string action(value);
        return view.AddEventListener(
                   std::string(name),
                   phase,
                   [dispatch = options.on_event_, action](ViewEvent& event) {
                       dispatch(action, event);
                   }) != 0;
    }

    if (name == "id" && (value.starts_with("@+id/") || value.starts_with("@id/"))) {
        value.remove_prefix(value.starts_with("@+id/") ? 5 : 4);
        return !value.empty() && view.SetAttribute(name, value);
    }

    const auto resolved = ResolveLayoutValue(value, options);
    if (!resolved) {
        return false;
    }
    if (installed) {
        *installed = *resolved;
    }
    if (name == "cursor") {
        return view.SetCursorStyle(*resolved, options.directory_);
    }
    if (name == "src" && definition.src_accepts_http_ &&
        (resolved->starts_with("http://") || resolved->starts_with("https://"))) {
        return view.SetAttribute(name, *resolved);
    }
    if ((name == "src" && definition.src_is_file_) || name == "icon-src" || name == "svg-icon-src" ||
        std::ranges::find(definition.file_attributes_, name) != definition.file_attributes_.end()) {
        if (resolved->empty()) {
            return false;
        }
        const auto* utf8 = reinterpret_cast<const char8_t*>(resolved->data());
        auto        path = std::filesystem::path(std::u8string_view(utf8, resolved->size()));
        if (path.is_relative() && !options.directory_.empty()) {
            path = options.directory_ / path;
        }
        const auto encoded = path.u8string();
        return view.SetAttribute(
            name, std::string_view(reinterpret_cast<const char*>(encoded.data()), encoded.size()));
    }
    return view.SetAttribute(name, *resolved);
}

/**
 * @brief Build a detached subtree using the registered component's property stages.
 * @param element Source element.
 * @param options Build options.
 * @param factory Component registry in effect.
 * @param ids Output set of assigned layout identifiers.
 * @param controllers Deferred application bindings in document order.
 * @param error Output diagnostic on failure.
 * @return Owned detached subtree or null.
 */
std::shared_ptr<Element> Build(
    const XmlElement&                   element,
    const LayoutOptions&                options,
    const ViewFactory&                  factory,
    std::set<std::string, std::less<>>& ids,
    std::vector<PendingController>&     controllers,
    std::string&                        error) {
    const auto definition = factory.FindDefinition(element.name_);
    auto       view       = definition ? definition->create_() : nullptr;
    if (!view) {
        error = Error(element, "unknown or unavailable component");
        return {};
    }
    const auto style = Attribute(element, "style");
    const auto inherited =
        options.theme_
            ? options.theme_->GetAttributes(element.name_, style)
            : (style.empty() ? std::optional<Theme::Attributes>(std::in_place) : std::nullopt);
    if (!inherited) {
        error = Error(element, "unknown or cyclic style");
        return {};
    }
    auto effective = *inherited;
    for (const auto& [name, value] : element.attributes_) {
        if (name == kBindController) {
            if (!options.bind_controller_ || value.empty()) {
                error = Error(element, "bind-controller requires a name and a controller resolver");
                return {};
            }
            controllers.push_back({element, view});
        } else if (name != "style") {
            effective.insert_or_assign(name, value);
        }
    }

    const auto deferred = [&](std::string_view name) {
        return std::ranges::find(definition->after_children_, name) !=
                   definition->after_children_.end() ||
               std::ranges::find(definition->after_configuration_, name) !=
                   definition->after_configuration_.end();
    };
    // By default assets load before properties such as animation progress that depend on them.
    for (const auto name : {"src", "svg", "json"}) {
        if (const auto asset = effective.find(name); asset != effective.end() && !deferred(name)) {
            if (!Apply(*view, asset->first, asset->second, options, *definition, nullptr)) {
                error = Error(element, "could not load attribute '" + asset->first + "'");
                return {};
            }
            effective.erase(asset);
        }
    }
    const auto applyProperty = [&](const std::string& name, const std::string& value) {
        std::string installed;
        const bool bind = options.theme_bindings_ && value.starts_with("@color/");
        if (Apply(*view, name, value, options, *definition, bind ? &installed : nullptr)) {
            if (bind) {
                options.theme_bindings_->Add(view, name, value, installed);
            }
            return true;
        }
        error = Error(element, "unknown or invalid attribute '" + name + "'");
        return false;
    };
    for (const auto& [name, value] : effective) {
        if (!deferred(name) && !applyProperty(name, value)) {
            return {};
        }
    }
    const auto id = view->GetId();
    if (!id.empty() && !ids.emplace(id).second) {
        error = Error(element, "duplicate id '" + std::string(id) + "'");
        return {};
    }

    if (!element.children_.empty()) {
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
            if (!Detail::ApplyRichTextXml(*rich, element, options.directory_, resolve, error)) {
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
            for (const auto& child : element.children_) {
                auto descendant = Build(child, options, factory, ids, controllers, error);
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
    const auto text = ReadDocument(file, error);
    auto theme = text ? LoadThemeXml(*text, error) : std::nullopt;
    if (!theme) {
        AddSourcePath(file, error);
    }
    return theme;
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
    XmlElement root;
    if (!Detail::ParseXml(xml, root, error)) {
        return {};
    }
    static const ViewFactory           kBuiltins;
    std::set<std::string, std::less<>> ids;
    auto effective = options;
    if (effective.theme_session_) {
        effective.theme_ = &effective.theme_session_->GetTheme();
        effective.theme_bindings_ = &effective.theme_session_->GetBindings();
    }
    std::vector<PendingController> controllers;
    auto layout = Build(root, effective, effective.factory_ ? *effective.factory_ : kBuiltins,
                        ids, controllers, error);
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
        local.directory_ = file.parent_path();
    }
    auto root = BuildLayoutXml(*text, local, error);
    if (!root) {
        AddSourcePath(file, error);
    }
    return root;
}

}
