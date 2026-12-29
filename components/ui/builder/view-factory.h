/**
 * @file view-factory.h
 * @brief Maps declarative component tags to constructors.
 */

#ifndef NXR_UI_BUILDER_VIEW_FACTORY_H
#define NXR_UI_BUILDER_VIEW_FACTORY_H

#include <concepts>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::UI {

class Element;

/**
 * @brief Defines a component's constructor and optional XML initialization rules.
 */
struct ViewDefinition {
    /**
     * @brief Factory returning a newly created detached component.
     */
    std::function<std::shared_ptr<Element>()> create_ = {};

    /**
     * @brief Attributes applied in this order after all declarative children are attached.
     */
    std::vector<std::string> after_children_ = {};

    /**
     * @brief Attributes applied after initialization, such as bindings for initialization events.
     */
    std::vector<std::string> after_configuration_ = {};

    /**
     * @brief Additional path attributes resolved relative to the layout file.
     */
    std::vector<std::string> file_attributes_ = {};

    /**
     * @brief Whether a declarative layout may populate this component's children.
     */
    bool accepts_children_ = true;

    /**
     * @brief Resolve src relative to the layout directory when it names a local asset.
     */
    bool src_is_file_ = true;

    /**
     * @brief Preserve HTTP(S) sources for components that also load local files.
     */
    bool src_accepts_http_ = false;
};

/**
 * @brief Owns the standard XML component tags and optional application components.
 */
class ViewFactory final {
public:

    /**
     * @brief Function returning an owned detached view.
     */
    using Constructor = std::function<std::shared_ptr<Element>()>;

    /**
     * @brief Register all built-in desktop components.
     */
    ViewFactory();

    /**
     * @brief Register or replace the constructor for a tag.
     * @param name Case-sensitive tag name.
     * @param constructor Factory for a detached view.
     * @return True if registered.
     */
    bool Register(std::string name, Constructor constructor);

    /**
     * @brief Register a user component with explicit declarative initialization rules.
     * @param name Case-sensitive XML tag.
     * @param definition Constructor and optional XML rules.
     * @return True when the definition is valid and installed.
     */
    bool RegisterDefinition(std::string name, ViewDefinition definition);

    /**
     * @brief Register a default-constructible Element type by name.
     * @tparam T Publicly derived component type.
     * @param name Case-sensitive XML tag.
     * @param definition Optional XML rules. This overload supplies the constructor.
     * @return True when registered.
     */
    template <class T>
        requires std::derived_from<T, Element> && std::default_initializable<T>
    bool Register(std::string name, ViewDefinition definition = {}) {
        definition.create_ = [] { return std::make_shared<T>(); };
        return RegisterDefinition(std::move(name), std::move(definition));
    }

    /**
     * @brief Retrieve a stable definition for a complete XML construction transaction.
     * @param name Case-sensitive XML tag.
     * @return Shared immutable definition, or null for an unknown tag.
     */
    [[nodiscard]] std::shared_ptr<const ViewDefinition> FindDefinition(std::string_view name) const;

    /**
     * @brief Create a new view of a registered type.
     * @param name Case-sensitive tag name.
     * @return Owned detached view, or null for an unknown tag or failed constructor.
     */
    [[nodiscard]] std::shared_ptr<Element> Create(std::string_view name) const;

    /**
     * @brief Enumerate enabled XML tags, including aliases and application registrations.
     * @return Owned snapshot in case-sensitive alphabetical order.
     */
    [[nodiscard]] std::vector<std::string> GetRegisteredTags() const;

private:

    /**
     * @brief Registered immutable component definitions keyed by XML tag.
     */
    std::map<std::string, std::shared_ptr<const ViewDefinition>, std::less<>> definitions_;
};

}

#endif
